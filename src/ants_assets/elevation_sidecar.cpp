#include "ants_assets/elevation_sidecar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <utility>

namespace ants::assets {

namespace {

// ---- a small, strict, bounded JSON reader (RFC 8259 grammar; no comments, no trailing commas, no duplicate keys, depth and node count limited) ----
// (The game server's control library has a JSON reader too, but that library is not part of every build of the game, and the loader of a map must be.)

struct J {
    enum class T : uint8_t { Null, Bool, Num, Str, Arr, Obj };
    T t{T::Null};
    double num{0.0};
    bool b{false};
    std::string s;
    std::vector<std::string> keys;   // an object's keys, paired with `items`
    std::vector<J> items;            // an array's elements, an object's values
};

constexpr int kMaxDepth = 8;
constexpr size_t kMaxNodes = 200000;

class Reader {
public:
    explicit Reader(std::string_view text) : s_(text) {}

    bool parse(J& out, std::string& error) {
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEFu && static_cast<unsigned char>(s_[1]) == 0xBBu && static_cast<unsigned char>(s_[2]) == 0xBFu) pos_ = 3;   // a byte order mark of an editor
        skip_ws();
        if (!value(out, 0)) { error = err_; return false; }
        skip_ws();
        if (pos_ != s_.size()) { fail("unexpected data after the document"); error = err_; return false; }
        return true;
    }

private:
    std::string_view s_;
    size_t pos_{0};
    size_t nodes_{0};
    std::string err_;

    bool fail(const char* what) {
        if (err_.empty()) err_ = std::string(what) + " (byte " + std::to_string(pos_) + ")";
        return false;
    }
    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) ++pos_;
    }
    bool eat(char c) {
        if (pos_ < s_.size() && s_[pos_] == c) { ++pos_; return true; }
        return false;
    }
    bool literal(const char* word) {
        size_t i = 0;
        for (; word[i] != '\0'; ++i) {
            if (pos_ + i >= s_.size() || s_[pos_ + i] != word[i]) return false;
        }
        pos_ += i;
        return true;
    }

    bool value(J& out, int depth) {
        if (depth > kMaxDepth) return fail("nested too deeply");
        if (++nodes_ > kMaxNodes) return fail("too many values");
        if (pos_ >= s_.size()) return fail("unexpected end");
        const char c = s_[pos_];
        if (c == '{') return object(out, depth);
        if (c == '[') return array(out, depth);
        if (c == '"') { out.t = J::T::Str; return string(out.s); }
        if (c == 't') { out.t = J::T::Bool; out.b = true; return literal("true") || fail("bad literal"); }
        if (c == 'f') { out.t = J::T::Bool; out.b = false; return literal("false") || fail("bad literal"); }
        if (c == 'n') { out.t = J::T::Null; return literal("null") || fail("bad literal"); }
        if (c == '-' || (c >= '0' && c <= '9')) return number(out);
        return fail("unexpected character");
    }

    bool object(J& out, int depth) {
        out.t = J::T::Obj;
        ++pos_;
        skip_ws();
        if (eat('}')) return true;
        for (;;) {
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != '"') return fail("an object key must be a string");
            std::string key;
            if (!string(key)) return false;
            if (std::find(out.keys.begin(), out.keys.end(), key) != out.keys.end()) return fail("a key is repeated");
            skip_ws();
            if (!eat(':')) return fail("expected ':'");
            skip_ws();
            J v;
            if (!value(v, depth + 1)) return false;
            out.keys.push_back(std::move(key));
            out.items.push_back(std::move(v));
            skip_ws();
            if (eat(',')) continue;
            if (eat('}')) return true;
            return fail("expected ',' or '}'");
        }
    }

    bool array(J& out, int depth) {
        out.t = J::T::Arr;
        ++pos_;
        skip_ws();
        if (eat(']')) return true;
        for (;;) {
            skip_ws();
            J v;
            if (!value(v, depth + 1)) return false;
            out.items.push_back(std::move(v));
            skip_ws();
            if (eat(',')) continue;
            if (eat(']')) return true;
            return fail("expected ',' or ']'");
        }
    }

    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool string(std::string& out) {
        ++pos_;   // the opening quote
        out.clear();
        for (;;) {
            if (pos_ >= s_.size()) return fail("a string is not closed");
            const char c = s_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20u) return fail("a control character in a string");
            if (c != '\\') { out.push_back(c); if (out.size() > 4096u) return fail("a string is too long"); continue; }
            if (pos_ >= s_.size()) return fail("a string is not closed");
            const char e = s_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > s_.size()) return fail("a bad \\u escape");
                    int code = 0;
                    for (int i = 0; i < 4; ++i) {
                        const int h = hex(s_[pos_ + static_cast<size_t>(i)]);
                        if (h < 0) return fail("a bad \\u escape");
                        code = code * 16 + h;
                    }
                    pos_ += 4;
                    out.push_back(code > 0 && code < 0x80 ? static_cast<char>(code) : '?');   // (nothing of a sidecar needs more than ASCII; an id with anything else is refused later)
                    break;
                }
                default: return fail("a bad escape");
            }
        }
    }

    bool number(J& out) {
        out.t = J::T::Num;
        const size_t start = pos_;
        const bool neg = eat('-');
        if (pos_ >= s_.size()) return fail("a bad number");
        double mant = 0.0;
        int digits = 0;
        if (s_[pos_] == '0') {
            ++pos_;
            ++digits;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') { mant = mant * 10.0 + static_cast<double>(s_[pos_] - '0'); ++pos_; ++digits; }
        } else {
            return fail("a bad number");
        }
        int scale = 0;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            int frac = 0;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') { mant = mant * 10.0 + static_cast<double>(s_[pos_] - '0'); --scale; ++pos_; ++frac; ++digits; }
            if (frac == 0) return fail("a bad number");
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            bool eneg = false;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) { eneg = s_[pos_] == '-'; ++pos_; }
            int e = 0, ed = 0;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') { if (e < 10000) e = e * 10 + (s_[pos_] - '0'); ++pos_; ++ed; }
            if (ed == 0) return fail("a bad number");
            scale += eneg ? -e : e;
        }
        if (digits > 40 || pos_ - start > 64u) return fail("a number is too long");
        double v = mant;
        if (scale != 0) v = mant * std::pow(10.0, static_cast<double>(std::max(-400, std::min(400, scale))));
        if (!std::isfinite(v)) return fail("a number is too big");
        out.num = neg ? -v : v;
        return true;
    }
};

const J* member(const J& o, const char* key) {
    if (o.t != J::T::Obj) return nullptr;
    for (size_t i = 0; i < o.keys.size(); ++i) {
        if (o.keys[i] == key) return &o.items[i];
    }
    return nullptr;
}

/// A whole number (the Map Maker's isInt: 3 and 3.0 are the same number), within a sane range.
bool as_int(const J& v, int32_t& out) {
    if (v.t != J::T::Num || !std::isfinite(v.num) || std::floor(v.num) != v.num || std::fabs(v.num) > 1.0e9) return false;
    out = static_cast<int32_t>(v.num);
    return true;
}

bool all_ints(const J& e, size_t count, int32_t* vals) {
    if (e.t != J::T::Arr || e.items.size() != count) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!as_int(e.items[i], vals[i])) return false;
    }
    return true;
}

struct Rect { int32_t r0, r1, c0, c1; };

bool rects_meet(const Rect& x, const Rect& y) { return x.r0 <= y.r1 && y.r0 <= x.r1 && x.c0 <= y.c1 && y.c0 <= x.c1; }

int32_t depth_of(int32_t length) {
    switch (length) {
        case 2: return 2;
        case 3: return 2;
        case 4: return 3;
        case 5: return 3;
        default: return 0;
    }
}

Rect deck_rect(const SidecarPlatform& p, int32_t row, int32_t col) {
    const bool vertical = p.a_col == p.b_col && p.a_row != p.b_row;
    const int32_t h = vertical ? p.length : p.depth;     // the deck's cells high ...
    const int32_t w = vertical ? p.depth : p.length;     // ... and wide
    return Rect{row, row + h - 1, col, col + w - 1};
}

Rect path_rect(const SidecarPlatform& p) {
    const Rect x = deck_rect(p, p.a_row, p.a_col), y = deck_rect(p, p.b_row, p.b_col);
    return Rect{std::min(x.r0, y.r0), std::max(x.r1, y.r1), std::min(x.c0, y.c0), std::max(x.c1, y.c1)};
}

/// The words that say what is wrong with a platform, or nullptr (the Map Maker's checkPlatform).
const char* check_platform(const ElevationSidecar& sc, const SidecarPlatform& p, const std::vector<SidecarPlatform>& others) {
    const auto inside = [&](int32_t r, int32_t c) { return r >= 0 && c >= 0 && r < static_cast<int32_t>(sc.rows) && c < static_cast<int32_t>(sc.columns); };
    if (!inside(p.a_row, p.a_col) || !inside(p.b_row, p.b_col)) return "both docks must be on the map";
    if (depth_of(p.length) == 0 || p.depth != depth_of(p.length)) return "a deck is 2 x 2, 3 x 2, 4 x 3 or 5 x 3 cells";
    if (p.a_row != p.b_row && p.a_col != p.b_col) return "the two docks must be in the same row or the same column";
    if (p.a_row == p.b_row && p.a_col == p.b_col) return "the two docks are the same cell";
    const Rect x = deck_rect(p, p.a_row, p.a_col), y = deck_rect(p, p.b_row, p.b_col);
    const int32_t rows = static_cast<int32_t>(sc.rows), cols = static_cast<int32_t>(sc.columns);
    if (x.r1 >= rows || y.r1 >= rows || x.c1 >= cols || y.c1 >= cols) return "the deck does not fit on the map at a dock";
    if (rects_meet(x, y)) return "the decks at the two docks overlap";
    const auto span = [&](const Rect& r, int32_t& lo, int32_t& hi) {
        lo = INT32_MAX;
        hi = INT32_MIN;
        for (int32_t rr = r.r0; rr <= r.r1; ++rr) {
            for (int32_t cc = r.c0; cc <= r.c1; ++cc) {
                const int32_t h = sc.heights[static_cast<size_t>(rr) * sc.columns + static_cast<size_t>(cc)];
                lo = std::min(lo, h);
                hi = std::max(hi, h);
            }
        }
    };
    int32_t alo, ahi, blo, bhi;
    span(x, alo, ahi);
    span(y, blo, bhi);
    if (ahi - alo >= kSidecarCliffStep || bhi - blo >= kSidecarCliffStep) return "the ground under a dock is not level enough for a deck";
    if (std::abs(ahi - bhi) >= kSidecarCliffStep) return "the two docks are at very different heights";
    for (const SidecarPlatform& o : others) {
        if (o.id != p.id && rects_meet(path_rect(p), path_rect(o))) return "the path crosses the path of another platform";
    }
    return nullptr;
}

bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > 24u) return false;
    for (const char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool build(const J& doc, uint32_t rows, uint32_t columns, ElevationSidecar& out, std::string& err) {
    const auto fail = [&](const std::string& what) { err = what; return false; };
    if (doc.t != J::T::Obj) return fail("not an Ants elevation file");
    const J* format = member(doc, "format");
    if (!format || format->t != J::T::Str || format->s != "ants-elevation") return fail("not an Ants elevation file");
    int32_t version = 0;
    const J* ver = member(doc, "version");
    if (!ver || !as_int(*ver, version) || version != 1) return fail("an unknown version (this engine reads version 1)");
    int32_t drows = 0, dcols = 0;
    const J* jr = member(doc, "rows");
    const J* jc = member(doc, "columns");
    if (!jr || !jc || !as_int(*jr, drows) || !as_int(*jc, dcols)) return fail("the size of the map is missing");
    if (drows != static_cast<int32_t>(rows) || dcols != static_cast<int32_t>(columns)) {
        return fail("the file is for a map of " + std::to_string(drows) + " x " + std::to_string(dcols) + " cells, and this map is " + std::to_string(rows) + " x " + std::to_string(columns));
    }
    const J* jh = member(doc, "heights");
    const J* js = member(doc, "slate");
    const J* jp = member(doc, "platforms");
    if (!jh || !js || !jp || jh->t != J::T::Arr || js->t != J::T::Arr || jp->t != J::T::Arr) return fail("a part is missing");

    const size_t cells = static_cast<size_t>(rows) * columns;
    ElevationSidecar sc;
    sc.rows = rows;
    sc.columns = columns;
    sc.heights.assign(cells, 0);
    sc.slate.assign(cells, 0);

    for (const J& e : jh->items) {
        int32_t v[4];
        if (!all_ints(e, 4, v)) return fail("a height run is not four whole numbers");
        const int32_t r = v[0], c = v[1], n = v[2], h = v[3];
        if (n < 1 || r < 0 || r >= drows || c < 0 || static_cast<int64_t>(c) + n > dcols) return fail("a height run is outside the map");
        if (h < 0 || h > kSidecarMaxHeight) return fail("a height must be between 0 and " + std::to_string(kSidecarMaxHeight));
        for (int32_t k = 0; k < n; ++k) sc.heights[static_cast<size_t>(r) * columns + static_cast<size_t>(c + k)] = static_cast<int16_t>(h);
    }
    for (const J& e : js->items) {
        int32_t v[3];
        if (!all_ints(e, 3, v)) return fail("a slate run is not three whole numbers");
        const int32_t r = v[0], c = v[1], n = v[2];
        if (n < 1 || r < 0 || r >= drows || c < 0 || static_cast<int64_t>(c) + n > dcols) return fail("a slate run is outside the map");
        for (int32_t k = 0; k < n; ++k) sc.slate[static_cast<size_t>(r) * columns + static_cast<size_t>(c + k)] = 1;
    }
    if (jp->items.size() > kSidecarMaxPlatforms) return fail("too many platforms (at most 16)");
    for (const J& e : jp->items) {
        if (e.t != J::T::Obj) return fail("a platform is not an object");
        SidecarPlatform p;
        const J* id = member(e, "id");
        if (!id || id->t != J::T::Str || !valid_id(id->s)) return fail("a platform has no good id");
        p.id = id->s;
        for (const SidecarPlatform& o : sc.platforms) {
            if (o.id == p.id) return fail("two platforms have the id " + p.id);
        }
        const auto cell = [&](const char* key, int32_t& row, int32_t& col) {
            const J* d = member(e, key);
            const J* r = d ? member(*d, "row") : nullptr;
            const J* c = d ? member(*d, "column") : nullptr;
            return r && c && as_int(*r, row) && as_int(*c, col);
        };
        if (!cell("a", p.a_row, p.a_col) || !cell("b", p.b_row, p.b_col)) return fail("platform " + p.id + ": both docks must be on the map");
        const J* len = member(e, "length");
        const J* dep = member(e, "depth");
        const J* dwell = member(e, "dwellMs");
        const J* travel = member(e, "travelMs");
        if (!len || !dep || !dwell || !travel || !as_int(*len, p.length) || !as_int(*dep, p.depth) || !as_int(*dwell, p.dwell_ms) || !as_int(*travel, p.travel_ms)) {
            return fail("platform " + p.id + ": length, depth, dwellMs and travelMs must be whole numbers");
        }
        // The pauses and the trip are held to the Map Maker's own limits, so that a sidecar edited by hand cannot make a deck that never moves or that jumps.
        p.dwell_ms = std::max(kSidecarDwellMinMs, std::min(kSidecarDwellMaxMs, p.dwell_ms));
        p.travel_ms = std::max(kSidecarTravelMinMs, std::min(kSidecarTravelMaxMs, p.travel_ms));
        const J* food = member(e, "food");
        if (food && food->t != J::T::Null) {
            if (food->t != J::T::Str) return fail("platform " + p.id + ": that food is not one a deck can carry");
            if (food->s == "lunchbox50") p.food_points = 50;
            else if (food->s == "lunchbox100") p.food_points = 100;
            else return fail("platform " + p.id + ": that food is not one a deck can carry");
        }
        if (const char* why = check_platform(sc, p, sc.platforms)) return fail("platform " + p.id + ": " + why);
        sc.platforms.push_back(std::move(p));
    }
    out = std::move(sc);
    return true;
}

std::string lower_ext_stem(const std::string& path, bool& is_lvl) {
    is_lvl = false;
    if (path.size() < 4u) return {};
    std::string ext = path.substr(path.size() - 4u);
    for (char& c : ext) c = static_cast<char>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    if (ext != ".lvl") return {};
    is_lvl = true;
    return path.substr(0, path.size() - 4u);
}

} // namespace

bool parse_elevation_sidecar(std::string_view text, uint32_t rows, uint32_t columns, ElevationSidecar& out, std::string* error) {
    out = ElevationSidecar{};
    std::string err;
    if (rows == 0 || columns == 0 || static_cast<uint64_t>(rows) * columns > (1u << 24)) {
        err = "the map's size is not one a sidecar can describe";
    } else if (text.size() > kSidecarMaxBytes) {
        err = "the file is too large";
    } else {
        J doc;
        Reader reader(text);
        if (!reader.parse(doc, err)) {
            err = "not valid JSON: " + err;
        } else if (build(doc, rows, columns, out, err)) {
            return true;
        }
    }
    out = ElevationSidecar{};
    if (error) *error = err;
    return false;
}

std::vector<std::string> elevation_sidecar_paths(const std::string& lvl_path) {
    bool is_lvl = false;
    const std::string base = lower_ext_stem(lvl_path, is_lvl);
    std::vector<std::string> out;
    if (!is_lvl) return out;
    // The Map Maker names its download after the map with every run of characters outside A-Z a-z 0-9 . _ space - turned into one '_'.
    const size_t slash = base.find_last_of("/\\");
    const std::string dir = slash == std::string::npos ? std::string() : base.substr(0, slash + 1u);
    const std::string name = slash == std::string::npos ? base : base.substr(slash + 1u);
    std::string clean;
    bool in_run = false;
    for (const char c : name) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == ' ' || c == '-';
        if (ok) { clean.push_back(c); in_run = false; }
        else if (!in_run) { clean.push_back('_'); in_run = true; }
    }
    const std::string stems[2] = {base, dir + clean};
    for (const std::string& stem : stems) {
        for (const char* ext : {".elev.json", ".elevation.json"}) {
            const std::string p = stem + ext;
            if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
        }
    }
    return out;
}

SidecarLoad load_elevation_sidecar(const std::string& lvl_path, uint32_t rows, uint32_t columns, ElevationSidecar& out, std::string* message) {
    out = ElevationSidecar{};
    for (const std::string& path : elevation_sidecar_paths(lvl_path)) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file.is_open()) continue;
        const std::string name = path.substr(path.find_last_of("/\\") == std::string::npos ? 0u : path.find_last_of("/\\") + 1u);
        const std::streamoff size = static_cast<std::streamoff>(file.tellg());
        if (size < 0) {
            if (message) *message = name + ": the file cannot be read";
            return SidecarLoad::Rejected;
        }
        if (static_cast<uint64_t>(size) > kSidecarMaxBytes) {
            if (message) *message = name + ": the file is too large";
            return SidecarLoad::Rejected;
        }
        std::string text(static_cast<size_t>(size), '\0');
        file.seekg(0, std::ios::beg);
        if (size > 0 && !file.read(&text[0], static_cast<std::streamsize>(size))) {
            if (message) *message = name + ": the file cannot be read";
            return SidecarLoad::Rejected;
        }
        std::string err;
        if (!parse_elevation_sidecar(text, rows, columns, out, &err)) {
            if (message) *message = name + ": " + err;
            return SidecarLoad::Rejected;
        }
        if (message) *message = name;
        return SidecarLoad::Loaded;
    }
    return SidecarLoad::None;
}

} // namespace ants::assets
