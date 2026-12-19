#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/data_root.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <variant>

namespace ants::app::render3d {

namespace {

// ============================================================================
// Compact Portable RFC 6234 SHA-256 (zero third-party / Emscripten issues)
// ============================================================================

inline constexpr uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

constexpr uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

void sha256_transform(uint32_t state[8], const uint8_t block[64]) noexcept {
    uint32_t w[64];
    for (size_t i = 0; i < 16u; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4u + 0u]) << 24) |
               (static_cast<uint32_t>(block[i * 4u + 1u]) << 16) |
               (static_cast<uint32_t>(block[i * 4u + 2u]) << 8) |
               static_cast<uint32_t>(block[i * 4u + 3u]);
    }
    for (size_t i = 16u; i < 64u; ++i) {
        const uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3);
        const uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10);
        w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (size_t i = 0; i < 64u; ++i) {
        const uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t t1 = h + S1 + ch + kSha256K[i] + w[i];
        const uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

uint32_t read_u32_le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t read_u64_le(const uint8_t* p) noexcept {
    return static_cast<uint64_t>(read_u32_le(p)) |
           (static_cast<uint64_t>(read_u32_le(p + 4u)) << 32);
}

size_t align8(size_t n) noexcept {
    const size_t rem = n % kPackPayloadAlign;
    return rem == 0u ? n : n + (kPackPayloadAlign - rem);
}

#if defined(__EMSCRIPTEN__)
constexpr uint64_t kMaxPackFileBytes = UINT64_C(1024) * 1024u * 1024u;  // 1 GiB on WebGL2
#else
constexpr uint64_t kMaxPackFileBytes = UINT64_C(2048) * 1024u * 1024u;  // 2 GiB on desktop
#endif

bool is_safe_pack_filename(const std::string& name) noexcept {
    if (name.empty() || name.size() > 128u) return false;
    if (name == "." || name == "..") return false;
    for (const char ch : name) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u < 0x20u || ch == '/' || ch == '\\' || ch == ':') return false;
    }
    if (name.find("..") != std::string::npos) return false;
    const std::filesystem::path p(name);
    return !p.is_absolute() && !p.has_root_name() && !p.has_root_directory() && p.filename().string() == name;
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out, std::string* error_out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        if (error_out != nullptr) *error_out = "failed to open file: " + path;
        return false;
    }
    const std::streamoff sz = ifs.tellg();
    if (sz < 0 || static_cast<uint64_t>(sz) > kMaxPackFileBytes) {
        if (error_out != nullptr) *error_out = "file is unreadable or exceeds size limit: " + path;
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(sz))) {
        out.clear();
        if (error_out != nullptr) *error_out = "failed to read file: " + path;
        return false;
    }
    return true;
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

// ============================================================================
// Compact Recursive-Descent JSON Parser for manifest_3d.json & item_metrics.json
// ============================================================================

struct JsonValue {
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> v{nullptr};

    bool is_bool() const noexcept { return std::holds_alternative<bool>(v); }
    bool is_number() const noexcept { return std::holds_alternative<double>(v); }
    bool is_string() const noexcept { return std::holds_alternative<std::string>(v); }
    bool is_array() const noexcept { return std::holds_alternative<Array>(v); }
    bool is_object() const noexcept { return std::holds_alternative<Object>(v); }

    bool as_bool(bool def = false) const noexcept { return is_bool() ? std::get<bool>(v) : def; }
    double as_double(double def = 0.0) const noexcept { return is_number() ? std::get<double>(v) : def; }
    const std::string& as_string() const {
        static const std::string kEmpty;
        return is_string() ? std::get<std::string>(v) : kEmpty;
    }
    const Array& as_array() const {
        static const Array kEmpty;
        return is_array() ? std::get<Array>(v) : kEmpty;
    }
    const Object& as_object() const {
        static const Object kEmpty;
        return is_object() ? std::get<Object>(v) : kEmpty;
    }
    const JsonValue* get(const std::string& key) const {
        if (!is_object()) return nullptr;
        const auto& obj = std::get<Object>(v);
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : s_(text) {}

    bool parse(JsonValue& out, std::string* err) {
        skip_ws();
        if (!parse_value(out, 0, err)) return false;
        skip_ws();
        if (pos_ != s_.size()) {
            if (err != nullptr) *err = "trailing characters after JSON document";
            return false;
        }
        return true;
    }

private:
    void skip_ws() noexcept {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool parse_value(JsonValue& out, int depth, std::string* err) {
        if (depth > 32) {
            if (err != nullptr) *err = "JSON nesting too deep";
            return false;
        }
        skip_ws();
        if (pos_ >= s_.size()) {
            if (err != nullptr) *err = "unexpected EOF in JSON";
            return false;
        }
        const char c = s_[pos_];
        if (c == '{') return parse_object(out, depth + 1, err);
        if (c == '[') return parse_array(out, depth + 1, err);
        if (c == '"') {
            std::string str;
            if (!parse_string(str, err)) return false;
            out.v = std::move(str);
            return true;
        }
        if (c == 't' && s_.substr(pos_, 4u) == "true") { pos_ += 4u; out.v = true; return true; }
        if (c == 'f' && s_.substr(pos_, 5u) == "false") { pos_ += 5u; out.v = false; return true; }
        if (c == 'n' && s_.substr(pos_, 4u) == "null") { pos_ += 4u; out.v = nullptr; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out, err);
        if (err != nullptr) *err = std::string("unexpected JSON token at offset ") + std::to_string(pos_);
        return false;
    }

    bool parse_string(std::string& out, std::string* err) {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            if (err != nullptr) *err = "expected '\"' in JSON string";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            const char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    if (err != nullptr) *err = "unterminated JSON escape";
                    return false;
                }
                const char esc = s_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4u > s_.size()) {
                            if (err != nullptr) *err = "truncated \\u escape";
                            return false;
                        }
                        uint32_t cp = 0u;
                        for (size_t k = 0; k < 4u; ++k) {
                            const char h = s_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(10 + (h - 'a'));
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(10 + (h - 'A'));
                            else {
                                if (err != nullptr) *err = "invalid \\u hex escape";
                                return false;
                            }
                        }
                        if (cp < 0x80u) out.push_back(static_cast<char>(cp));
                        else out.push_back('?');
                        break;
                    }
                    default:
                        if (err != nullptr) *err = "invalid JSON escape sequence";
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        if (err != nullptr) *err = "unterminated JSON string";
        return false;
    }

    bool parse_number(JsonValue& out, std::string* err) {
        const size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        const std::string token(s_.substr(start, pos_ - start));
        char* end_ptr = nullptr;
        const double val = std::strtod(token.c_str(), &end_ptr);
        if (end_ptr == nullptr || *end_ptr != '\0' || !std::isfinite(val)) {
            if (err != nullptr) *err = "invalid JSON number: " + token;
            return false;
        }
        out.v = val;
        return true;
    }

    bool parse_array(JsonValue& out, int depth, std::string* err) {
        ++pos_;  // '['
        JsonValue::Array arr;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            out.v = std::move(arr);
            return true;
        }
        for (;;) {
            JsonValue elem;
            if (!parse_value(elem, depth, err)) return false;
            arr.push_back(std::move(elem));
            skip_ws();
            if (pos_ >= s_.size()) {
                if (err != nullptr) *err = "unterminated JSON array";
                return false;
            }
            if (s_[pos_] == ']') {
                ++pos_;
                out.v = std::move(arr);
                return true;
            }
            if (s_[pos_] != ',') {
                if (err != nullptr) *err = "expected ',' or ']' in JSON array";
                return false;
            }
            ++pos_;
        }
    }

    bool parse_object(JsonValue& out, int depth, std::string* err) {
        ++pos_;  // '{'
        JsonValue::Object obj;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            out.v = std::move(obj);
            return true;
        }
        for (;;) {
            skip_ws();
            std::string key;
            if (!parse_string(key, err)) return false;
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                if (err != nullptr) *err = "expected ':' in JSON object";
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!parse_value(val, depth, err)) return false;
            obj[std::move(key)] = std::move(val);
            skip_ws();
            if (pos_ >= s_.size()) {
                if (err != nullptr) *err = "unterminated JSON object";
                return false;
            }
            if (s_[pos_] == '}') {
                ++pos_;
                out.v = std::move(obj);
                return true;
            }
            if (s_[pos_] != ',') {
                if (err != nullptr) *err = "expected ',' or '}' in JSON object";
                return false;
            }
            ++pos_;
        }
    }

    std::string_view s_;
    size_t pos_{0};
};

bool has_complete_pack_dir(const std::filesystem::path& dir) noexcept {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return false;
    static constexpr const char* kRequiredFiles[5] = {
        "manifest_3d.json",
        "textures_3d.pack",
        "ants_3d.pack",
        "items_3d.pack",
        "terrain_3d.pack"
    };
    for (const char* f : kRequiredFiles) {
        if (!std::filesystem::is_regular_file(dir / f, ec)) return false;
    }
    return true;
}

}  // namespace

std::array<uint8_t, 32> sha256_bytes(const uint8_t* data, size_t len) noexcept {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    size_t pos = 0;
    while (len - pos >= 64u) {
        sha256_transform(state, data + pos);
        pos += 64u;
    }

    uint8_t tail[128] = {};
    const size_t rem = len - pos;
    if (rem > 0u && data != nullptr) {
        std::memcpy(tail, data + pos, rem);
    }
    tail[rem] = 0x80u;
    const size_t total_block_bytes = (rem + 9u <= 64u) ? 64u : 128u;
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ull;
    for (size_t i = 0; i < 8u; ++i) {
        tail[total_block_bytes - 1u - i] = static_cast<uint8_t>((bit_len >> (i * 8u)) & 0xFFu);
    }
    sha256_transform(state, tail);
    if (total_block_bytes == 128u) {
        sha256_transform(state, tail + 64u);
    }

    std::array<uint8_t, 32> digest{};
    for (size_t i = 0; i < 8u; ++i) {
        digest[i * 4u + 0u] = static_cast<uint8_t>((state[i] >> 24) & 0xFFu);
        digest[i * 4u + 1u] = static_cast<uint8_t>((state[i] >> 16) & 0xFFu);
        digest[i * 4u + 2u] = static_cast<uint8_t>((state[i] >> 8) & 0xFFu);
        digest[i * 4u + 3u] = static_cast<uint8_t>(state[i] & 0xFFu);
    }
    return digest;
}

std::string sha256_hex(const std::array<uint8_t, 32>& digest) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(64u);
    for (size_t i = 0; i < 32u; ++i) {
        out[i * 2u + 0u] = kHex[(digest[i] >> 4) & 0x0Fu];
        out[i * 2u + 1u] = kHex[digest[i] & 0x0Fu];
    }
    return out;
}

std::string sha256_hex(const uint8_t* data, size_t len) {
    return sha256_hex(sha256_bytes(data, len));
}

void ModelPack::clear() noexcept {
    valid_ = false;
    raw_.clear();
    entries_.clear();
}

bool ModelPack::load_from_memory(std::vector<uint8_t> bytes, bool verify_hashes, std::string* error_out) {
    clear();
    if (bytes.size() < kPackHeaderBytes) {
        if (error_out != nullptr) *error_out = "ANTS3DPK truncated header";
        return false;
    }
    if (std::memcmp(bytes.data(), kPackMagic, sizeof(kPackMagic)) != 0) {
        if (error_out != nullptr) *error_out = "invalid ANTS3DPK magic";
        return false;
    }
    const uint32_t version = read_u32_le(bytes.data() + 8u);
    const uint32_t entry_count = read_u32_le(bytes.data() + 12u);
    if (version != kPackVersion) {
        if (error_out != nullptr) *error_out = "unsupported ANTS3DPK version: " + std::to_string(version);
        return false;
    }
    if (entry_count > 100000u) {
        if (error_out != nullptr) *error_out = "ANTS3DPK entry count exceeds sanity limit";
        return false;
    }

    size_t pos = kPackHeaderBytes;
    std::vector<PackEntry> parsed;
    parsed.reserve(entry_count);
    for (uint32_t i = 0; i < entry_count; ++i) {
        if (pos + kPackTocPrefixBytes > bytes.size()) {
            if (error_out != nullptr) *error_out = "ANTS3DPK truncated TOC prefix";
            return false;
        }
        const uint32_t name_len = read_u32_le(bytes.data() + pos);
        const uint64_t offset = read_u64_le(bytes.data() + pos + 4u);
        const uint64_t size = read_u64_le(bytes.data() + pos + 12u);
        PackEntry entry{};
        std::memcpy(entry.sha256.data(), bytes.data() + pos + 20u, 32u);
        pos += kPackTocPrefixBytes;

        if (name_len == 0u || name_len > 4096u || pos + name_len > bytes.size()) {
            if (error_out != nullptr) *error_out = "ANTS3DPK invalid TOC entry name length";
            return false;
        }
        entry.name.assign(reinterpret_cast<const char*>(bytes.data() + pos), name_len);
        pos += name_len;

        if (!parsed.empty() && entry.name <= parsed.back().name) {
            if (error_out != nullptr) *error_out = "ANTS3DPK TOC is not strictly sorted";
            return false;
        }
        if ((offset % kPackPayloadAlign) != 0u) {
            if (error_out != nullptr) *error_out = "ANTS3DPK entry offset not 8-byte aligned: " + entry.name;
            return false;
        }
        if (offset > bytes.size() || size > bytes.size() - offset) {
            if (error_out != nullptr) *error_out = "ANTS3DPK entry payload exceeds EOF: " + entry.name;
            return false;
        }
        entry.offset = offset;
        entry.size = size;
        parsed.push_back(std::move(entry));
    }

    const size_t toc_end = align8(pos);
    for (const PackEntry& entry : parsed) {
        if (entry.offset < toc_end) {
            if (error_out != nullptr) *error_out = "ANTS3DPK payload overlaps TOC: " + entry.name;
            return false;
        }
        if (verify_hashes) {
            const auto actual = sha256_bytes(bytes.data() + entry.offset, static_cast<size_t>(entry.size));
            if (actual != entry.sha256) {
                if (error_out != nullptr) *error_out = "ANTS3DPK SHA-256 mismatch for entry: " + entry.name;
                return false;
            }
        }
    }

    raw_ = std::move(bytes);
    entries_ = std::move(parsed);
    valid_ = true;
    return true;
}

bool ModelPack::load_from_file(const std::string& path, bool verify_hashes, std::string* error_out) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes, error_out)) return false;
    return load_from_memory(std::move(bytes), verify_hashes, error_out);
}

const PackEntry* ModelPack::find(std::string_view name) const noexcept {
    if (!valid_ || entries_.empty()) return nullptr;
    auto it = std::lower_bound(entries_.begin(), entries_.end(), name,
                               [](const PackEntry& e, std::string_view key) { return e.name < key; });
    if (it == entries_.end() || it->name != name) return nullptr;
    return &(*it);
}

bool ModelPack::read_entry(std::string_view name, const uint8_t*& data_out, size_t& size_out) const noexcept {
    const PackEntry* e = find(name);
    if (e == nullptr) {
        data_out = nullptr;
        size_out = 0u;
        return false;
    }
    data_out = raw_.data() + e->offset;
    size_out = static_cast<size_t>(e->size);
    return true;
}

std::string ModelPack::file_sha256_hex() const {
    return sha256_hex(raw_.data(), raw_.size());
}

bool parse_manifest_3d(std::string_view json_text, Manifest3D& out, std::string* error_out) {
    out = Manifest3D{};
    JsonValue root;
    JsonParser parser(json_text);
    if (!parser.parse(root, error_out) || !root.is_object()) {
        if (error_out != nullptr && error_out->empty()) *error_out = "manifest_3d.json root must be an object";
        return false;
    }
    const JsonValue* fmt = root.get("pack_format");
    const JsonValue* ver = root.get("pack_version");
    if (fmt == nullptr || !fmt->is_string() || fmt->as_string() != "ANTS3DPK") {
        if (error_out != nullptr) *error_out = "manifest_3d.json pack_format must be ANTS3DPK";
        return false;
    }
    if (ver == nullptr || !ver->is_number() || static_cast<uint32_t>(ver->as_double()) != kPackVersion) {
        if (error_out != nullptr) *error_out = "manifest_3d.json unsupported pack_version";
        return false;
    }
    out.pack_format = fmt->as_string();
    out.pack_version = static_cast<uint32_t>(ver->as_double());
    if (const JsonValue* kl = root.get("kLift"); kl != nullptr && kl->is_number()) {
        out.k_lift = static_cast<float>(kl->as_double(kDefaultKLift));
    }
    if (const JsonValue* ic = root.get("item_count"); ic != nullptr && ic->is_number()) {
        out.item_count = static_cast<int32_t>(ic->as_double());
    }
    if (const JsonValue* ac = root.get("total_ant_clips"); ac != nullptr && ac->is_number()) {
        out.total_ant_clips = static_cast<int32_t>(ac->as_double());
    }
    const JsonValue* packs = root.get("packs");
    if (packs == nullptr || !packs->is_object()) {
        if (error_out != nullptr) *error_out = "manifest_3d.json missing packs object";
        return false;
    }
    for (const auto& kv : packs->as_object()) {
        if (!kv.second.is_object()) continue;
        PackManifestEntry pe{};
        if (const JsonValue* f = kv.second.get("file"); f != nullptr && f->is_string()) pe.file = f->as_string();
        if (const JsonValue* ec = kv.second.get("entry_count"); ec != nullptr && ec->is_number()) {
            pe.entry_count = static_cast<uint32_t>(ec->as_double());
        }
        if (const JsonValue* rb = kv.second.get("raw_bytes"); rb != nullptr && rb->is_number()) {
            pe.raw_bytes = static_cast<uint64_t>(rb->as_double());
        }
        if (const JsonValue* sh = kv.second.get("sha256"); sh != nullptr && sh->is_string()) {
            pe.sha256 = to_lower_ascii(sh->as_string());
        }
        out.packs.emplace(kv.first, std::move(pe));
    }
    return true;
}

bool parse_item_metrics(std::string_view json_text,
                        std::vector<ItemMetric>& items_out,
                        float& k_lift_out,
                        std::string* error_out) {
    items_out.clear();
    k_lift_out = kDefaultKLift;
    JsonValue root;
    JsonParser parser(json_text);
    if (!parser.parse(root, error_out) || !root.is_object()) {
        if (error_out != nullptr && error_out->empty()) *error_out = "item_metrics.json root must be an object";
        return false;
    }
    if (const JsonValue* kl = root.get("kLift"); kl != nullptr && kl->is_number()) {
        k_lift_out = static_cast<float>(kl->as_double(kDefaultKLift));
    }
    const JsonValue* items = root.get("items");
    if (items == nullptr || !items->is_object()) {
        if (error_out != nullptr) *error_out = "item_metrics.json missing items object";
        return false;
    }
    items_out.reserve(items->as_object().size());
    for (const auto& kv : items->as_object()) {
        if (!kv.second.is_object()) continue;
        ItemMetric m{};
        m.key_lower = to_lower_ascii(kv.first);
        if (const JsonValue* id = kv.second.get("id"); id != nullptr && id->is_string()) m.id = id->as_string();
        else m.id = kv.first;
        if (const JsonValue* cid = kv.second.get("chd_id"); cid != nullptr && cid->is_number()) {
            m.chd_id = static_cast<int32_t>(std::llround(cid->as_double(-1.0)));
        }
        if (const JsonValue* cat = kv.second.get("category"); cat != nullptr && cat->is_string()) {
            m.category = cat->as_string();
        }
        if (const JsonValue* ox = kv.second.get("ox"); ox != nullptr && ox->is_number()) {
            m.ox = static_cast<float>(ox->as_double(0.5));
        }
        if (const JsonValue* oz = kv.second.get("oz"); oz != nullptr && oz->is_number()) {
            m.oz = static_cast<float>(oz->as_double(0.5));
        }
        if (const JsonValue* sc = kv.second.get("scale"); sc != nullptr && sc->is_number()) {
            m.scale = static_cast<float>(sc->as_double(1.0));
        }
        if (const JsonValue* wt = kv.second.get("w_tiles"); wt != nullptr && wt->is_number()) {
            m.w_tiles = static_cast<float>(wt->as_double(1.0));
        }
        if (const JsonValue* ht = kv.second.get("h_tiles"); ht != nullptr && ht->is_number()) {
            m.h_tiles = static_cast<float>(ht->as_double(1.0));
        }
        if (const JsonValue* sz = kv.second.get("size"); sz != nullptr && sz->is_array() && sz->as_array().size() == 3u) {
            for (size_t k = 0; k < 3u; ++k) {
                m.size[k] = static_cast<float>(sz->as_array()[k].as_double(1.0));
            }
        }
        if (const JsonValue* pl = kv.second.get("is_plant"); pl != nullptr) m.is_plant = pl->as_bool(false);
        if (const JsonValue* br = kv.second.get("is_bridge"); br != nullptr) m.is_bridge = br->as_bool(false);
        items_out.push_back(std::move(m));
    }
    return !items_out.empty();
}

std::string discover_models_3d_dir(const std::string& data_root,
                                   const std::string& override_dir,
                                   const std::string& program_dir) {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
    if (!override_dir.empty()) candidates.emplace_back(fs::u8path(override_dir));
    if (!data_root.empty()) candidates.emplace_back(fs::u8path(data_root) / "assets" / "models_3d");
    candidates.emplace_back(fs::path("assets") / "models_3d");

    const std::string prog = program_dir.empty() ? program_folder() : program_dir;
    if (!prog.empty()) {
        fs::path here = fs::u8path(prog);
        if (!here.has_filename()) here = here.parent_path();
        if (!here.empty()) {
            candidates.emplace_back(here / "assets" / "models_3d");
            const fs::path parent = here.parent_path();
            if (!parent.empty() && parent != here) {
                candidates.emplace_back(parent / "assets" / "models_3d");
            }
        }
    }
    const std::string user_dir = ConfigStore::default_folder();
    if (!user_dir.empty()) {
        candidates.emplace_back(fs::u8path(user_dir) / "models_3d");
    }

    for (const fs::path& cand : candidates) {
        if (has_complete_pack_dir(cand)) {
            return cand.string();
        }
    }
    return {};
}

void ModelPackBundle::clear() noexcept {
    valid_ = false;
    dir_.clear();
    manifest_ = Manifest3D{};
    k_lift_ = kDefaultKLift;
    textures_pack_.clear();
    ants_pack_.clear();
    items_pack_.clear();
    terrain_pack_.clear();
    item_metrics_.clear();
    item_by_chd_id_.clear();
    item_by_lower_name_.clear();
}

bool ModelPackBundle::load_from_dir(const std::string& dir, bool verify_hashes, std::string* error_out) {
    clear();
    if (dir.empty()) {
        if (error_out != nullptr) *error_out = "3D assets directory not found";
        return false;
    }
    const std::filesystem::path base(dir);
    std::vector<uint8_t> manifest_bytes;
    if (!read_file_bytes((base / "manifest_3d.json").string(), manifest_bytes, error_out)) {
        return false;
    }
    const std::string_view manifest_view(reinterpret_cast<const char*>(manifest_bytes.data()), manifest_bytes.size());
    if (!parse_manifest_3d(manifest_view, manifest_, error_out)) {
        clear();
        return false;
    }

    auto load_one = [&](const char* key, const char* default_file, ModelPack& pack) -> bool {
        std::string filename = default_file;
        std::string expected_sha;
        auto it = manifest_.packs.find(key);
        if (it != manifest_.packs.end()) {
            if (!it->second.file.empty()) filename = it->second.file;
            expected_sha = it->second.sha256;
        }
        if (!is_safe_pack_filename(filename)) {
            if (error_out != nullptr) *error_out = "manifest_3d.json contains unsafe pack filename";
            return false;
        }
        if (!pack.load_from_file((base / filename).string(), verify_hashes, error_out)) {
            return false;
        }
        if (verify_hashes && !expected_sha.empty() && pack.file_sha256_hex() != expected_sha) {
            if (error_out != nullptr) {
                *error_out = std::string("pack SHA-256 mismatch against manifest_3d.json for ") + filename;
            }
            return false;
        }
        return true;
    };

    if (!load_one("textures_3d", "textures_3d.pack", textures_pack_) ||
        !load_one("ants_3d", "ants_3d.pack", ants_pack_) ||
        !load_one("items_3d", "items_3d.pack", items_pack_) ||
        !load_one("terrain_3d", "terrain_3d.pack", terrain_pack_)) {
        clear();
        return false;
    }

    const uint8_t* metrics_ptr = nullptr;
    size_t metrics_len = 0u;
    if (!items_pack_.read_entry("item_metrics.json", metrics_ptr, metrics_len)) {
        if (error_out != nullptr) *error_out = "items_3d.pack missing item_metrics.json";
        clear();
        return false;
    }
    const std::string_view metrics_view(reinterpret_cast<const char*>(metrics_ptr), metrics_len);
    if (!parse_item_metrics(metrics_view, item_metrics_, k_lift_, error_out)) {
        clear();
        return false;
    }

    for (size_t i = 0; i < item_metrics_.size(); ++i) {
        const ItemMetric& m = item_metrics_[i];
        if (m.chd_id >= 0) item_by_chd_id_[m.chd_id] = i;
        item_by_lower_name_[m.key_lower] = i;
    }

    dir_ = dir;
    valid_ = true;
    return true;
}

const ItemMetric* ModelPackBundle::find_item_by_chd_id(int32_t chd_id) const noexcept {
    auto it = item_by_chd_id_.find(chd_id);
    return it == item_by_chd_id_.end() ? nullptr : &item_metrics_[it->second];
}

const ItemMetric* ModelPackBundle::find_item_by_name(std::string_view lower_name) const noexcept {
    auto it = item_by_lower_name_.find(to_lower_ascii(lower_name));
    return it == item_by_lower_name_.end() ? nullptr : &item_metrics_[it->second];
}

int32_t ModelPackBundle::find_item_index_by_chd_id(int32_t chd_id) const noexcept {
    auto it = item_by_chd_id_.find(chd_id);
    return it == item_by_chd_id_.end() ? -1 : static_cast<int32_t>(it->second);
}

int32_t ModelPackBundle::find_item_index_by_name(std::string_view lower_name) const noexcept {
    auto it = item_by_lower_name_.find(to_lower_ascii(lower_name));
    return it == item_by_lower_name_.end() ? -1 : static_cast<int32_t>(it->second);
}

}  // namespace ants::app::render3d
