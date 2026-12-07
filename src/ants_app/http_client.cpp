// Shared native HTTP/HTTPS client (GET & POST over ants_net TcpStream + TlsClient), URL helpers,
// and lightweight strict JSON parser/serializer (RFC 8259) for ants_app.
#include "ants_app/http_client.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <utility>

#include "ants_app/start_menu.hpp"
#include "ants_app/version.hpp"
#include "ants_net/address.hpp"

#if !defined(__EMSCRIPTEN__)
#include "ants_net/tcp.hpp"
#include "ants_net/tls.hpp"
#if defined(_WIN32)
#include <windows.h>
#endif
#endif

namespace ants::app {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

#if !defined(__EMSCRIPTEN__)
constexpr size_t kHardMaxBodyBytes = 4u * 1024u * 1024u;  // 4 MiB absolute ceiling
constexpr size_t kMaxErrorBodyBytes = 64u * 1024u;        // 64 KiB cap for non-2xx bodies
constexpr size_t kMaxHeaderBytes = 16u * 1024u;           // 16 KiB header block cap

std::string trim_ascii(const std::string& s) {
    size_t a = 0u;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1u] == ' ' || s[b - 1u] == '\t' || s[b - 1u] == '\r' || s[b - 1u] == '\n')) --b;
    return s.substr(a, b - a);
}

bool has_header_ctl(std::string_view s) noexcept {
    for (const char ch : s) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u < 0x20u || u == 0x7Fu) return true;
    }
    return false;
}

bool valid_request_path(std::string_view path) noexcept {
    if (path.empty() || path.front() != '/' || path.size() > 2048u) return false;
    for (const char ch : path) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u <= 0x20u || u >= 0x7Fu) return false;
    }
    return true;
}

struct HeaderParseResult {
    bool ok{false};
    int status_code{0};
    bool chunked{false};
    bool has_content_length{false};
    size_t content_length{0};
    std::string error;
};

HeaderParseResult parse_http_headers(const std::string& header_block, size_t max_body_bytes) {
    HeaderParseResult res;
    const size_t first_crlf = header_block.find("\r\n");
    const std::string status_line = (first_crlf == std::string::npos) ? header_block : header_block.substr(0u, first_crlf);
    if (status_line.size() < 12u || status_line.compare(0u, 7u, "HTTP/1.") != 0) {
        res.error = "Invalid HTTP response from server.";
        return res;
    }
    const size_t sp1 = status_line.find(' ');
    if (sp1 == std::string::npos) {
        res.error = "Malformed HTTP status line from server.";
        return res;
    }
    size_t code_start = sp1 + 1u;
    while (code_start < status_line.size() && status_line[code_start] == ' ') ++code_start;
    if (code_start + 3u > status_line.size()) {
        res.error = "Truncated HTTP status code from server.";
        return res;
    }
    int code = 0;
    const auto parsed = std::from_chars(status_line.data() + code_start, status_line.data() + code_start + 3u, code);
    if (parsed.ec != std::errc() || parsed.ptr != status_line.data() + code_start + 3u || code < 100 || code > 599) {
        res.error = "Unrecognized HTTP status code from server.";
        return res;
    }
    res.status_code = code;

    if (first_crlf != std::string::npos) {
        size_t pos = first_crlf + 2u;
        while (pos < header_block.size()) {
            const size_t next = header_block.find("\r\n", pos);
            const std::string line = (next == std::string::npos) ? header_block.substr(pos) : header_block.substr(pos, next - pos);
            pos = (next == std::string::npos) ? header_block.size() : next + 2u;
            if (line.empty()) continue;
            const size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            const std::string key = to_lower_ascii(trim_ascii(line.substr(0u, colon)));
            const std::string val = trim_ascii(line.substr(colon + 1u));
            if (key == "content-length") {
                unsigned long long len = 0u;
                const auto cl = std::from_chars(val.data(), val.data() + val.size(), len);
                if (cl.ec != std::errc() || cl.ptr != val.data() + val.size()) {
                    res.error = "Invalid Content-Length header from server.";
                    return res;
                }
                if (len > max_body_bytes) {
                    res.error = "The response from the server exceeds the size limit.";
                    return res;
                }
                res.has_content_length = true;
                res.content_length = static_cast<size_t>(len);
            } else if (key == "transfer-encoding") {
                const std::string low_val = to_lower_ascii(val);
                if (low_val.find("chunked") != std::string::npos) {
                    res.chunked = true;
                }
            }
        }
    }
    res.ok = true;
    return res;
}

class ChunkedDecoder {
public:
    enum class Result : uint8_t { NeedMore, Done, Error };

    explicit ChunkedDecoder(size_t max_body_bytes) : max_body_bytes_(max_body_bytes) {}

    Result feed(const uint8_t* data, size_t len, std::vector<uint8_t>& out, std::string& error) {
        buf_.insert(buf_.end(), data, data + len);
        while (true) {
            if (stage_ == Stage::SizeLine) {
                const size_t crlf = find_crlf(offset_);
                if (crlf == std::string::npos) {
                    if (buf_.size() - offset_ > 128u) {
                        error = "Malformed chunk header from server.";
                        return Result::Error;
                    }
                    compact();
                    return Result::NeedMore;
                }
                std::string line(reinterpret_cast<const char*>(buf_.data() + offset_), crlf - offset_);
                offset_ = crlf + 2u;
                const size_t semi = line.find(';');
                if (semi != std::string::npos) line.resize(semi);
                line = trim_ascii(line);
                if (line.empty() || line.size() > 16u) {
                    error = "Invalid chunk size from server.";
                    return Result::Error;
                }
                unsigned long long chunk_len = 0u;
                const auto parsed = std::from_chars(line.data(), line.data() + line.size(), chunk_len, 16);
                if (parsed.ec != std::errc() || parsed.ptr != line.data() + line.size()) {
                    error = "Unparseable chunk size from server.";
                    return Result::Error;
                }
                if (chunk_len == 0u) {
                    stage_ = Stage::Trailers;
                    continue;
                }
                if (chunk_len > max_body_bytes_ || out.size() + static_cast<size_t>(chunk_len) > max_body_bytes_) {
                    error = "The response from the server exceeds the size limit.";
                    return Result::Error;
                }
                chunk_remaining_ = static_cast<size_t>(chunk_len);
                stage_ = Stage::ChunkData;
            } else if (stage_ == Stage::ChunkData) {
                const size_t avail = buf_.size() - offset_;
                if (avail == 0u) {
                    compact();
                    return Result::NeedMore;
                }
                const size_t take = std::min(avail, chunk_remaining_);
                out.insert(out.end(), buf_.begin() + static_cast<std::ptrdiff_t>(offset_),
                           buf_.begin() + static_cast<std::ptrdiff_t>(offset_ + take));
                offset_ += take;
                chunk_remaining_ -= take;
                if (chunk_remaining_ == 0u) {
                    stage_ = Stage::ChunkCrlf;
                } else {
                    compact();
                    return Result::NeedMore;
                }
            } else if (stage_ == Stage::ChunkCrlf) {
                if (buf_.size() - offset_ < 2u) {
                    compact();
                    return Result::NeedMore;
                }
                if (buf_[offset_] != '\r' || buf_[offset_ + 1u] != '\n') {
                    error = "Corrupt chunk framing from server.";
                    return Result::Error;
                }
                offset_ += 2u;
                stage_ = Stage::SizeLine;
            } else if (stage_ == Stage::Trailers) {
                while (true) {
                    const size_t crlf = find_crlf(offset_);
                    if (crlf == std::string::npos) {
                        if (buf_.size() - offset_ > 4096u) {
                            error = "Oversized chunk trailer from server.";
                            return Result::Error;
                        }
                        compact();
                        return Result::NeedMore;
                    }
                    const bool empty_line = (crlf == offset_);
                    offset_ = crlf + 2u;
                    if (empty_line) {
                        stage_ = Stage::Finished;
                        return Result::Done;
                    }
                }
            } else {
                return Result::Done;
            }
        }
    }

    bool finished() const noexcept { return stage_ == Stage::Finished; }

private:
    enum class Stage : uint8_t { SizeLine, ChunkData, ChunkCrlf, Trailers, Finished };

    size_t find_crlf(size_t from) const noexcept {
        for (size_t i = from; i + 1u < buf_.size(); ++i) {
            if (buf_[i] == '\r' && buf_[i + 1u] == '\n') return i;
        }
        return std::string::npos;
    }

    void compact() {
        if (offset_ == 0u) return;
        if (offset_ >= buf_.size()) {
            buf_.clear();
        } else if (offset_ > 4096u) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(offset_));
        } else {
            return;
        }
        offset_ = 0u;
    }

    size_t max_body_bytes_;
    Stage stage_{Stage::SizeLine};
    std::vector<uint8_t> buf_;
    size_t offset_{0u};
    size_t chunk_remaining_{0u};
};
#endif

// ---- JSON parser & serializer internals ----

constexpr size_t kJsonMaxBytes = 4u * 1024u * 1024u;
constexpr size_t kJsonMaxDepth = 64u;
constexpr size_t kJsonMaxElements = 65536u;
constexpr size_t kJsonMaxNumberChars = 128u;

size_t utf8_seq(std::string_view s, size_t i, uint32_t& cp) noexcept {
    const auto at = [&](size_t k) noexcept { return static_cast<uint32_t>(static_cast<unsigned char>(s[k])); };
    const uint32_t b0 = at(i);
    if (b0 < 0x80u) {
        cp = b0;
        return 1u;
    }
    const auto cont = [&](size_t k, uint32_t lo, uint32_t hi) noexcept {
        return k < s.size() && at(k) >= lo && at(k) <= hi;
    };
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (!cont(i + 1u, 0x80u, 0xBFu)) return 0u;
        cp = ((b0 & 0x1Fu) << 6u) | (at(i + 1u) & 0x3Fu);
        return 2u;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        const uint32_t lo = b0 == 0xE0u ? 0xA0u : 0x80u;
        const uint32_t hi = b0 == 0xEDu ? 0x9Fu : 0xBFu;
        if (!cont(i + 1u, lo, hi) || !cont(i + 2u, 0x80u, 0xBFu)) return 0u;
        cp = ((b0 & 0x0Fu) << 12u) | ((at(i + 1u) & 0x3Fu) << 6u) | (at(i + 2u) & 0x3Fu);
        return 3u;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        const uint32_t lo = b0 == 0xF0u ? 0x90u : 0x80u;
        const uint32_t hi = b0 == 0xF4u ? 0x8Fu : 0xBFu;
        if (!cont(i + 1u, lo, hi) || !cont(i + 2u, 0x80u, 0xBFu) || !cont(i + 3u, 0x80u, 0xBFu)) return 0u;
        cp = ((b0 & 0x07u) << 18u) | ((at(i + 1u) & 0x3Fu) << 12u) | ((at(i + 2u) & 0x3Fu) << 6u) | (at(i + 3u) & 0x3Fu);
        return 4u;
    }
    return 0u;
}

void append_utf8_cp(std::string& out, uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

std::string locale_decimal_point() {
    const std::lconv* lc = std::localeconv();
    return lc != nullptr && lc->decimal_point != nullptr && lc->decimal_point[0] != '\0' ? std::string(lc->decimal_point) : std::string(".");
}

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {}

    bool run(AppJson& out) {
        if (text_.size() > kJsonMaxBytes) return fail("document too large");
        skip_ws();
        if (pos_ >= text_.size()) return fail("empty document");
        if (!parse_value(out, 0u)) return false;
        skip_ws();
        if (pos_ != text_.size()) return fail("unexpected trailing data");
        return true;
    }

    std::string message() const { return std::string(err_) + " at byte " + std::to_string(err_pos_); }

private:
    bool fail(const char* what) noexcept {
        err_ = what;
        err_pos_ = pos_;
        return false;
    }

    void skip_ws() noexcept {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++pos_;
        }
    }

    static bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

    bool parse_value(AppJson& out, size_t depth) {
        if (pos_ >= text_.size()) return fail("unexpected end of input");
        const char c = text_[pos_];
        switch (c) {
            case '{': return parse_object(out, depth);
            case '[': return parse_array(out, depth);
            case '"': {
                std::string s;
                if (!parse_string(s)) return false;
                out = AppJson::make_string(std::move(s));
                return true;
            }
            case 't':
                if (text_.compare(pos_, 4u, "true") != 0) return fail("invalid literal");
                pos_ += 4u;
                out = AppJson::make_bool(true);
                return true;
            case 'f':
                if (text_.compare(pos_, 5u, "false") != 0) return fail("invalid literal");
                pos_ += 5u;
                out = AppJson::make_bool(false);
                return true;
            case 'n':
                if (text_.compare(pos_, 4u, "null") != 0) return fail("invalid literal");
                pos_ += 4u;
                out = AppJson::make_null();
                return true;
            default:
                if (c == '-' || is_digit(c)) return parse_number(out);
                return fail("unexpected character");
        }
    }

    bool parse_array(AppJson& out, size_t depth) {
        if (depth >= kJsonMaxDepth) return fail("nesting too deep");
        ++pos_;
        AppJson arr = AppJson::make_array();
        skip_ws();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            out = std::move(arr);
            return true;
        }
        for (;;) {
            if (arr.size() >= kJsonMaxElements) return fail("too many array elements");
            skip_ws();
            AppJson item;
            if (!parse_value(item, depth + 1u)) return false;
            arr.push_back(std::move(item));
            skip_ws();
            if (pos_ >= text_.size()) return fail("unexpected end of input");
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                out = std::move(arr);
                return true;
            }
            return fail("expected ',' or ']'");
        }
    }

    bool parse_object(AppJson& out, size_t depth) {
        if (depth >= kJsonMaxDepth) return fail("nesting too deep");
        ++pos_;
        AppJson obj = AppJson::make_object();
        skip_ws();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            out = std::move(obj);
            return true;
        }
        for (;;) {
            skip_ws();
            if (pos_ >= text_.size() || text_[pos_] != '"') return fail("expected object key");
            if (obj.size() >= kJsonMaxElements) return fail("too many object members");
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (pos_ >= text_.size() || text_[pos_] != ':') return fail("expected ':'");
            ++pos_;
            skip_ws();
            AppJson val;
            if (!parse_value(val, depth + 1u)) return false;
            obj.set(std::move(key), std::move(val));
            skip_ws();
            if (pos_ >= text_.size()) return fail("unexpected end of input");
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                out = std::move(obj);
                return true;
            }
            return fail("expected ',' or '}'");
        }
    }

    bool parse_hex4(uint32_t& val) noexcept {
        if (text_.size() - pos_ < 4u) return fail("truncated unicode escape");
        uint32_t v = 0u;
        for (size_t i = 0u; i < 4u; ++i) {
            const char c = text_[pos_ + i];
            uint32_t d = 0u;
            if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a') + 10u;
            else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A') + 10u;
            else return fail("invalid unicode escape");
            v = (v << 4u) | d;
        }
        pos_ += 4u;
        val = v;
        return true;
    }

    bool parse_string(std::string& out) {
        ++pos_;
        for (;;) {
            if (pos_ >= text_.size()) return fail("unterminated string");
            const unsigned char c = static_cast<unsigned char>(text_[pos_]);
            if (c == '"') {
                ++pos_;
                return true;
            }
            if (c < 0x20u) return fail("unescaped control character");
            if (c == '\\') {
                ++pos_;
                if (pos_ >= text_.size()) return fail("unterminated string escape");
                const char e = text_[pos_++];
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
                        uint32_t cp = 0u;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800u && cp <= 0xDBFFu) {
                            if (text_.size() - pos_ < 2u || text_[pos_] != '\\' || text_[pos_ + 1u] != 'u') return fail("lone surrogate");
                            pos_ += 2u;
                            uint32_t lo = 0u;
                            if (!parse_hex4(lo)) return false;
                            if (lo < 0xDC00u || lo > 0xDFFFu) return fail("invalid low surrogate");
                            cp = 0x10000u + ((cp - 0xD800u) << 10u) + (lo - 0xDC00u);
                        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                            return fail("lone low surrogate");
                        }
                        append_utf8_cp(out, cp);
                        break;
                    }
                    default: return fail("invalid escape");
                }
            } else if (c < 0x80u) {
                out.push_back(static_cast<char>(c));
                ++pos_;
            } else {
                uint32_t cp = 0u;
                const size_t len = utf8_seq(text_, pos_, cp);
                if (len == 0u) return fail("invalid UTF-8");
                out.append(text_.data() + pos_, len);
                pos_ += len;
            }
        }
    }

    bool parse_number(AppJson& out) {
        const size_t start = pos_;
        const bool neg = text_[pos_] == '-';
        if (neg) ++pos_;
        if (pos_ >= text_.size()) return fail("incomplete number");
        const size_t digits_at = pos_;
        if (text_[pos_] == '0') {
            ++pos_;
            if (pos_ < text_.size() && is_digit(text_[pos_])) return fail("leading zero");
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
        } else {
            return fail("invalid number");
        }
        const size_t int_end = pos_;
        bool is_double = false;
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || !is_digit(text_[pos_])) return fail("expected fractional digit");
            while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
            is_double = true;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || !is_digit(text_[pos_])) return fail("expected exponent digit");
            while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
            is_double = true;
        }
        if (pos_ - start > kJsonMaxNumberChars) return fail("number too long");
        if (!is_double) {
            const uint64_t limit = neg ? (uint64_t{1} << 63u) : ((uint64_t{1} << 63u) - 1u);
            uint64_t acc = 0u;
            bool fits = true;
            for (size_t i = digits_at; i < int_end; ++i) {
                const uint64_t d = static_cast<uint64_t>(text_[i] - '0');
                if (acc > (limit - d) / 10u) {
                    fits = false;
                    break;
                }
                acc = acc * 10u + d;
            }
            if (fits) {
                const int64_t v = !neg ? static_cast<int64_t>(acc) : (acc == 0u ? int64_t{0} : -static_cast<int64_t>(acc - 1u) - 1);
                out = AppJson::make_int(v);
                return true;
            }
        }
        std::string lex(text_.substr(start, pos_ - start));
        const std::string dec = locale_decimal_point();
        if (dec != ".") {
            const size_t dot = lex.find('.');
            if (dot != std::string::npos) lex.replace(dot, 1u, dec);
        }
        char* end = nullptr;
        const double dv = std::strtod(lex.c_str(), &end);
        if (end != lex.c_str() + lex.size() || !std::isfinite(dv)) return fail("number out of range");
        out = AppJson::make_double(dv);
        return true;
    }

    std::string_view text_;
    size_t pos_{0u};
    const char* err_{"error"};
    size_t err_pos_{0u};
};

void write_json_string(const std::string& s, std::string& out) {
    static constexpr char kHex[] = "0123456789abcdef";
    out.push_back('"');
    size_t i = 0u;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 0x80u) {
            uint32_t cp = 0u;
            const size_t len = utf8_seq(s, i, cp);
            if (len == 0u) {
                out.append("\xEF\xBF\xBD");
                ++i;
            } else {
                out.append(s, i, len);
                i += len;
            }
            continue;
        }
        switch (c) {
            case '"': out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (c < 0x20u) {
                    out.append("\\u00");
                    out.push_back(kHex[(c >> 4u) & 0xFu]);
                    out.push_back(kHex[c & 0xFu]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
        ++i;
    }
    out.push_back('"');
}

void write_json_value(const AppJson& v, std::string& out, size_t depth) {
    switch (v.type()) {
        case AppJson::Type::Null: out.append("null"); break;
        case AppJson::Type::Bool: out.append(v.as_bool_or(false) ? "true" : "false"); break;
        case AppJson::Type::Int: out.append(std::to_string(v.as_int_or(0))); break;
        case AppJson::Type::Double: {
            const double d = v.as_double_or(0.0);
            if (!std::isfinite(d)) {
                out.append("null");
                break;
            }
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.17g", d);
            std::string s(buf);
            const std::string dec = locale_decimal_point();
            if (dec != ".") {
                const size_t at = s.find(dec);
                if (at != std::string::npos) s.replace(at, dec.size(), ".");
            }
            if (s.find_first_of(".eE") == std::string::npos) s += ".0";
            out.append(s);
            break;
        }
        case AppJson::Type::String: write_json_string(v.str(), out); break;
        case AppJson::Type::Array:
            if (depth >= kJsonMaxDepth) {
                out.append("null");
                break;
            }
            out.push_back('[');
            for (size_t i = 0u; i < v.size(); ++i) {
                if (i > 0u) out.push_back(',');
                write_json_value(v.at(i), out, depth + 1u);
            }
            out.push_back(']');
            break;
        case AppJson::Type::Object:
            if (depth >= kJsonMaxDepth) {
                out.append("null");
                break;
            }
            out.push_back('{');
            for (size_t i = 0u; i < v.size(); ++i) {
                if (i > 0u) out.push_back(',');
                write_json_string(v.key_at(i), out);
                out.push_back(':');
                write_json_value(v.at(i), out, depth + 1u);
            }
            out.push_back('}');
            break;
    }
}

}  // namespace

// ---- URL helpers ----

bool parse_http_base_url(const std::string& text, HttpBaseUrl& out, std::string& why) {
    out = HttpBaseUrl{};
    why.clear();
    if (text.empty() || text.size() > 512u) {
        why = "must be an http:// or https:// URL (at most 512 characters)";
        return false;
    }
    for (const char raw_ch : text) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch <= 0x20u || ch >= 0x7Fu || ch == '#' || ch == '?') {
            why = "must not contain spaces, control characters, queries or fragments";
            return false;
        }
    }

    const size_t sep = text.find("://");
    if (sep == std::string::npos) {
        why = "must start with http:// or https://";
        return false;
    }
    const std::string scheme = to_lower_ascii(text.substr(0u, sep));
    if (scheme == "https") {
        out.tls = true;
        out.port = 443u;
    } else if (scheme == "http") {
        out.tls = false;
        out.port = 80u;
    } else {
        why = "scheme must be http:// or https://";
        return false;
    }

    const size_t auth_start = sep + 3u;
    const size_t slash = text.find('/', auth_start);
    const std::string authority = (slash == std::string::npos) ? text.substr(auth_start) : text.substr(auth_start, slash - auth_start);
    if (authority.empty() || authority.find('@') != std::string::npos || authority.find('\\') != std::string::npos) {
        why = "must contain a valid host without user credentials";
        return false;
    }

    std::string host;
    std::string port_str;
    if (authority.front() == '[') {
        const size_t close = authority.find(']');
        if (close == std::string::npos || close <= 1u) {
            why = "unterminated IPv6 address";
            return false;
        }
        host = authority.substr(1u, close - 1u);
        if (close + 1u < authority.size()) {
            if (authority[close + 1u] != ':') {
                why = "unexpected characters after IPv6 address";
                return false;
            }
            port_str = authority.substr(close + 2u);
        }
    } else {
        const size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            if (authority.find(':') != colon) {
                why = "IPv6 addresses must be enclosed in brackets";
                return false;
            }
            host = authority.substr(0u, colon);
            port_str = authority.substr(colon + 1u);
        } else {
            host = authority;
        }
    }

    host = to_lower_ascii(host);
    if (host.empty() || host.size() > 253u || host.front() == '.' || host.front() == '-') {
        why = "host name is empty or too long";
        return false;
    }
    for (const char ch : host) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == ':';
        if (!ok) {
            why = "host contains an invalid character";
            return false;
        }
    }
    if (net::is_non_canonical_ipv4(host)) {
        why = "host uses a non-canonical IPv4 literal";
        return false;
    }
    out.host = host;

    if (!port_str.empty()) {
        unsigned long long p = 0u;
        const auto parsed = std::from_chars(port_str.data(), port_str.data() + port_str.size(), p);
        if (parsed.ec != std::errc() || parsed.ptr != port_str.data() + port_str.size() || p < 1u || p > 65535u) {
            why = "port must be between 1 and 65535";
            return false;
        }
        out.port = static_cast<uint16_t>(p);
    }

    if (slash != std::string::npos) {
        std::string bp = text.substr(slash);
        while (!bp.empty() && bp.back() == '/') bp.pop_back();
        out.base_path = std::move(bp);
    }
    return true;
}

std::string format_http_base_url(const HttpBaseUrl& url) {
    if (url.host.empty()) return {};
    std::string out = url.tls ? "https://" : "http://";
    if (url.host.find(':') != std::string::npos) {
        out += "[" + url.host + "]";
    } else {
        out += url.host;
    }
    const uint16_t def_port = url.tls ? uint16_t{443} : uint16_t{80};
    if (url.port != def_port) {
        out += ":" + std::to_string(url.port);
    }
    out += url.base_path;
    return out;
}

std::string derive_map_server_url(const std::string& ws_url) {
    if (ws_url.empty()) return {};
    net::WssUrl parsed;
    std::string why;
    if (!net::parse_wss_url(ws_url, parsed, why)) return {};
    std::string out = parsed.tls ? "https://" : "http://";
    if (parsed.host.find(':') != std::string::npos) {
        out += "[" + parsed.host + "]";
    } else {
        out += parsed.host;
    }
    const uint16_t def_port = parsed.tls ? uint16_t{443} : uint16_t{80};
    if (parsed.port != def_port) {
        out += ":" + std::to_string(parsed.port);
    }
    return out;
}

void secure_zero(void* ptr, size_t len) noexcept {
    if (ptr == nullptr || len == 0u) return;
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
    SecureZeroMemory(ptr, len);
#else
    volatile unsigned char* p = static_cast<volatile unsigned char*>(ptr);
    for (size_t i = 0u; i < len; ++i) p[i] = 0u;
#endif
}

void wipe_string(std::string& s) noexcept {
    if (!s.empty()) {
        secure_zero(s.data(), s.size());
        s.clear();
    }
}

void wipe_bytes(std::vector<uint8_t>& v) noexcept {
    if (!v.empty()) {
        secure_zero(v.data(), v.size());
        v.clear();
    }
}

bool is_http_origin_allowed(const HttpBaseUrl& url) noexcept {
    if (url.host.empty()) return false;
    if (url.tls) return true;
    return !ants::RELEASE_BUILD && net::is_strict_dev_loopback(url.host);
}

bool url_matches_origin(const std::string& full_url, const HttpBaseUrl& expected_base) noexcept {
    if (!is_http_origin_allowed(expected_base)) return false;
    if (full_url.empty() || full_url.size() > 2048u) return false;
    for (const char raw_ch : full_url) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch <= 0x20u || ch >= 0x7Fu) return false;
        if (raw_ch == '"' || raw_ch == '\'' || raw_ch == '\\' || raw_ch == '<' || raw_ch == '>' ||
            raw_ch == '`' || raw_ch == '{' || raw_ch == '}' || raw_ch == '|' || raw_ch == '^' || raw_ch == '#') {
            return false;
        }
    }
    const size_t sep = full_url.find("://");
    if (sep == std::string::npos) return false;
    const size_t auth_start = sep + 3u;
    const size_t slash = full_url.find('/', auth_start);
    if (slash == std::string::npos) return false;
    const std::string origin_part = full_url.substr(0u, slash);
    HttpBaseUrl parsed;
    std::string why;
    if (!parse_http_base_url(origin_part, parsed, why)) return false;
    if (parsed.tls != expected_base.tls || parsed.host != expected_base.host || parsed.port != expected_base.port) return false;
    if (!expected_base.base_path.empty()) {
        const std::string rest = full_url.substr(slash);
        if (rest.compare(0u, expected_base.base_path.size(), expected_base.base_path) != 0) return false;
        if (rest.size() <= expected_base.base_path.size() || rest[expected_base.base_path.size()] != '/') return false;
    }
    return true;
}

std::string percent_encode_uri_segment(const std::string& segment) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(segment.size() + 16u);
    for (const char raw_ch : segment) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        const bool unreserved =
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(kHex[(ch >> 4u) & 0x0Fu]);
            out.push_back(kHex[ch & 0x0Fu]);
        }
    }
    return out;
}

// ---- HTTP/HTTPS request ----

std::mutex& app_tls_mutex() noexcept {
    static std::mutex m;
    return m;
}

HttpResponse http_request_once(const HttpBaseUrl& base,
                               const HttpRequest& req,
                               const std::atomic<bool>& stop_flag) {
    HttpResponse resp;
#if defined(__EMSCRIPTEN__)
    (void)base;
    (void)req;
    (void)stop_flag;
    resp.err_kind = HttpErrKind::Permanent;
    resp.error = "Native HTTP client is unavailable in browser builds.";
    return resp;
#else
    if (base.host.empty() || base.port == 0u) {
        resp.err_kind = HttpErrKind::Permanent;
        resp.error = "Server URL is empty or invalid.";
        return resp;
    }
    if (!is_url_allowed_in_build(format_http_base_url(base))) {
        resp.err_kind = HttpErrKind::Permanent;
        resp.error = "This server URL is disabled in release builds.";
        return resp;
    }
    if (req.require_tls_for_remote && !is_http_origin_allowed(base)) {
        resp.err_kind = HttpErrKind::Permanent;
        resp.error = "Unencrypted HTTP is only allowed for loopback addresses (127.0.0.1 / localhost).";
        return resp;
    }
    if (req.method != "GET" && req.method != "POST") {
        resp.err_kind = HttpErrKind::Permanent;
        resp.error = "Unsupported HTTP method.";
        return resp;
    }
    if (!valid_request_path(req.path) || has_header_ctl(req.accept) || has_header_ctl(req.content_type) || has_header_ctl(req.bearer_token)) {
        resp.err_kind = HttpErrKind::Permanent;
        resp.error = "Invalid characters in HTTP request.";
        return resp;
    }
    const size_t max_body = std::min(req.max_body_bytes == 0u ? kHardMaxBodyBytes : req.max_body_bytes, kHardMaxBodyBytes);
    const int timeout_ms = std::clamp(req.timeout_ms, 500, 60000);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    auto expired = [&]() noexcept {
        return stop_flag.load(std::memory_order_acquire) || std::chrono::steady_clock::now() >= deadline;
    };

    if (ants::RELEASE_BUILD) net::set_block_loopback_connects(true);
    std::string connect_addr = net::resolve_host(base.host);
    if (ants::RELEASE_BUILD) {
        if (connect_addr.empty() || net::is_loopback_host(connect_addr)) {
            resp.err_kind = HttpErrKind::Permanent;
            resp.error = "Loopback or unresolvable server addresses are disabled in release builds.";
            return resp;
        }
    } else if (connect_addr.empty()) {
        connect_addr = base.host;
    }
    if (!base.tls && !net::is_loopback_host(connect_addr) && req.require_tls_for_remote) {
        resp.err_kind = HttpErrKind::Permanent;
        resp.error = "Unencrypted HTTP is only allowed for loopback addresses (127.0.0.1 / localhost).";
        return resp;
    }

    std::unique_ptr<net::TcpStream> plain;
    std::unique_ptr<net::TlsClient> tls;
    struct LockedTlsDrop {
        std::unique_ptr<net::TlsClient>& ref;
        ~LockedTlsDrop() noexcept {
            if (ref) {
                std::lock_guard<std::mutex> lk(app_tls_mutex());
                ref.reset();
            }
        }
    } tls_drop{tls};
    bool primed = false;

    auto open_link = [&](std::string& err_out, bool& transient_out) -> bool {
        plain.reset();
        if (tls) {
            std::lock_guard<std::mutex> lk(app_tls_mutex());
            tls.reset();
        }
        auto stream = net::TcpStream::connect(connect_addr, base.port);
        if (!stream) {
            err_out = "Could not connect to the server.";
            transient_out = true;
            return false;
        }
        if (base.tls) {
            std::string tls_why;
            {
                std::lock_guard<std::mutex> lk(app_tls_mutex());
                tls = net::TlsClient::start(std::move(stream), base.host, net::TlsTrust{}, tls_why);
            }
            if (!tls) {
                err_out = tls_why.empty() ? "Could not start TLS handshake with server." : tls_why;
                transient_out = false;
                return false;
            }
            while (!expired()) {
                net::TlsClient::State st = net::TlsClient::State::Closed;
                net::TlsFailure fail_kind = net::TlsFailure::None;
                std::vector<std::string> chain;
                std::string tls_err;
                {
                    std::lock_guard<std::mutex> lk(app_tls_mutex());
                    st = tls->advance();
                    if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) {
                        fail_kind = tls->failure();
                        if (!primed && fail_kind == net::TlsFailure::Untrusted) chain = tls->presented_chain();
                        tls_err = tls->error();
                    }
                }
                if (st == net::TlsClient::State::Open) return true;
                if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) {
                    if (!primed && fail_kind == net::TlsFailure::Untrusted) {
                        primed = true;
                        if (!chain.empty() && net::prime_system_roots(chain)) {
                            std::lock_guard<std::mutex> lk(app_tls_mutex());
                            net::reload_system_roots();
                            return false;
                        }
                    }
                    err_out = tls_err.empty() ? "TLS connection to server failed." : tls_err;
                    transient_out = (fail_kind == net::TlsFailure::Unreachable || fail_kind == net::TlsFailure::Broken);
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            err_out = "Timed out connecting to the server.";
            transient_out = true;
            return false;
        }

        plain = std::move(stream);
        while (!expired()) {
            const auto st = plain->state();
            if (st == net::TcpStream::State::Open) return true;
            if (st == net::TcpStream::State::Failed || st == net::TcpStream::State::Closed) {
                err_out = "Could not reach the server.";
                transient_out = true;
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        err_out = "Timed out connecting to the server.";
        transient_out = true;
        return false;
    };

    std::string link_err;
    bool link_transient = true;
    bool connected = open_link(link_err, link_transient);
    if (!connected && primed && link_err.empty() && !expired()) {
        connected = open_link(link_err, link_transient);
    }
    if (!connected) {
        resp.err_kind = link_transient ? HttpErrKind::Transient : HttpErrKind::Permanent;
        resp.error = link_err.empty() ? "Could not reach the server." : link_err;
        return resp;
    }

    std::string host_hdr = (base.host.find(':') != std::string::npos) ? ("[" + base.host + "]") : base.host;
    const uint16_t default_port = base.tls ? uint16_t{443} : uint16_t{80};
    if (base.port != default_port) {
        host_hdr += ":" + std::to_string(base.port);
    }

    std::string wire;
    ScopedStringWipe wire_guard{wire};
    wire.reserve(256u + req.path.size() + req.body.size());
    wire += req.method + " " + req.path + " HTTP/1.1\r\n";
    wire += "Host: " + host_hdr + "\r\n";
    wire += "User-Agent: Ants3D/1.0\r\n";
    wire += "Accept: " + (req.accept.empty() ? std::string("*/*") : req.accept) + "\r\n";
    wire += "Accept-Encoding: identity\r\n";
    if (!req.bearer_token.empty()) {
        wire += "Authorization: Bearer " + req.bearer_token + "\r\n";
    }
    if (req.method == "POST" || !req.body.empty()) {
        const std::string ct = req.content_type.empty() ? std::string("application/json") : req.content_type;
        wire += "Content-Type: " + ct + "\r\n";
        wire += "Content-Length: " + std::to_string(req.body.size()) + "\r\n";
    }
    wire += "Connection: close\r\n\r\n";
    wire += req.body;

    size_t sent = 0u;
    while (sent < wire.size()) {
        if (expired()) {
            resp.err_kind = HttpErrKind::Transient;
            resp.error = "Timed out sending request to server.";
            return resp;
        }
        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(wire.data() + sent);
        const size_t rem = wire.size() - sent;
        long n = 0;
        if (tls) {
            std::lock_guard<std::mutex> lk(app_tls_mutex());
            n = tls->write(ptr, rem);
            tls->flush();
        } else {
            n = plain->send(ptr, rem);
        }
        if (n < 0) {
            resp.err_kind = HttpErrKind::Transient;
            resp.error = "Connection closed while sending request to server.";
            return resp;
        }
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    if (tls) {
        while (true) {
            size_t pending = 0u;
            net::TlsClient::State st = net::TlsClient::State::Open;
            {
                std::lock_guard<std::mutex> lk(app_tls_mutex());
                pending = tls->flush();
                st = tls->state();
            }
            if (pending == 0u) break;
            if (expired()) {
                resp.err_kind = HttpErrKind::Transient;
                resp.error = "Timed out flushing request to server.";
                return resp;
            }
            if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) {
                resp.err_kind = HttpErrKind::Transient;
                resp.error = "Connection broken while sending request.";
                return resp;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    std::string raw_header;
    bool headers_done = false;
    HeaderParseResult hdr;
    size_t effective_body_cap = max_body;
    ChunkedDecoder chunked(max_body);
    uint8_t chunk_buf[16384];

    auto classify_http_status = [&](int code) {
        if (code >= 200 && code < 300) {
            resp.err_kind = HttpErrKind::None;
            resp.error.clear();
        } else if (code == 404 || code == 410) {
            resp.err_kind = HttpErrKind::Permanent;
            resp.error = "The requested resource was not found on the server.";
        } else if (code >= 500 || code == 429) {
            resp.err_kind = HttpErrKind::Transient;
            resp.error = "The server returned HTTP " + std::to_string(code) + ".";
        } else {
            resp.err_kind = HttpErrKind::Permanent;
            resp.error = "The server returned HTTP " + std::to_string(code) + ".";
        }
    };

    auto feed_body = [&](const uint8_t* bytes, size_t count) -> bool {
        if (count == 0u) return true;
        if (hdr.chunked) {
            std::string cerr;
            const auto r = chunked.feed(bytes, count, resp.body, cerr);
            if (r == ChunkedDecoder::Result::Error) {
                resp.err_kind = HttpErrKind::Permanent;
                resp.error = cerr;
                return false;
            }
            return true;
        }
        if (hdr.has_content_length) {
            const size_t need = (resp.body.size() < hdr.content_length) ? (hdr.content_length - resp.body.size()) : 0u;
            const size_t take = std::min(need, count);
            resp.body.insert(resp.body.end(), bytes, bytes + take);
            return true;
        }
        if (resp.body.size() + count > effective_body_cap) {
            resp.err_kind = HttpErrKind::Permanent;
            resp.error = "The response from the server exceeds the size limit.";
            return false;
        }
        resp.body.insert(resp.body.end(), bytes, bytes + count);
        return true;
    };

    auto body_complete = [&]() noexcept -> bool {
        if (!headers_done) return false;
        if (resp.status_code == 204 || resp.status_code == 304) return true;
        if (hdr.chunked) return chunked.finished();
        if (hdr.has_content_length) return resp.body.size() >= hdr.content_length;
        return false;
    };

    while (!expired()) {
        long n = 0;
        if (tls) {
            std::lock_guard<std::mutex> lk(app_tls_mutex());
            n = tls->read(chunk_buf, sizeof(chunk_buf));
        } else {
            n = plain->recv(chunk_buf, sizeof(chunk_buf));
        }
        if (n > 0) {
            const size_t got = static_cast<size_t>(n);
            if (!headers_done) {
                raw_header.append(reinterpret_cast<const char*>(chunk_buf), got);
                const size_t end_hdr = raw_header.find("\r\n\r\n");
                if (end_hdr == std::string::npos) {
                    if (raw_header.size() > kMaxHeaderBytes) {
                        resp.err_kind = HttpErrKind::Permanent;
                        resp.error = "Oversized HTTP headers from server.";
                        return resp;
                    }
                    continue;
                }
                if (end_hdr > kMaxHeaderBytes) {
                    resp.err_kind = HttpErrKind::Permanent;
                    resp.error = "Oversized HTTP headers from server.";
                    return resp;
                }
                hdr = parse_http_headers(raw_header.substr(0u, end_hdr), max_body);
                if (!hdr.ok) {
                    resp.err_kind = HttpErrKind::Permanent;
                    resp.error = hdr.error;
                    return resp;
                }
                resp.status_code = hdr.status_code;
                headers_done = true;
                classify_http_status(resp.status_code);
                const bool is_success = (resp.status_code >= 200 && resp.status_code < 300);
                if (!is_success && !req.read_error_body) {
                    return resp;
                }
                if (!is_success) {
                    effective_body_cap = std::min(max_body, kMaxErrorBodyBytes);
                    chunked = ChunkedDecoder(effective_body_cap);
                    if (hdr.has_content_length && hdr.content_length > effective_body_cap) {
                        return resp;
                    }
                }
                if (hdr.has_content_length && hdr.content_length <= effective_body_cap) {
                    resp.body.reserve(hdr.content_length);
                }
                const size_t body_start = end_hdr + 4u;
                if (body_start < raw_header.size() && resp.status_code != 204 && resp.status_code != 304) {
                    const uint8_t* tail = reinterpret_cast<const uint8_t*>(raw_header.data() + body_start);
                    if (!feed_body(tail, raw_header.size() - body_start)) return resp;
                }
                raw_header.clear();
                if (body_complete()) return resp;
            } else {
                if (!feed_body(chunk_buf, got)) return resp;
                if (body_complete()) return resp;
            }
        } else if (n < 0) {
            bool clean_close = false;
            if (tls) {
                std::lock_guard<std::mutex> lk(app_tls_mutex());
                clean_close = (tls->state() == net::TlsClient::State::Closed);
            } else {
                clean_close = (plain->state() == net::TcpStream::State::Closed);
            }
            if (!headers_done) {
                resp.err_kind = HttpErrKind::Transient;
                resp.error = "Server closed the connection before sending a response.";
                return resp;
            }
            if (hdr.chunked && !chunked.finished()) {
                resp.err_kind = HttpErrKind::Transient;
                resp.error = "Response ended early (incomplete chunked stream).";
                return resp;
            }
            if (hdr.has_content_length && resp.body.size() < hdr.content_length) {
                resp.err_kind = HttpErrKind::Transient;
                resp.error = "Response ended early before all bytes arrived.";
                return resp;
            }
            if (!hdr.chunked && !hdr.has_content_length && !clean_close) {
                resp.err_kind = HttpErrKind::Transient;
                resp.error = "Connection reset while receiving response.";
                return resp;
            }
            return resp;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    resp.err_kind = HttpErrKind::Transient;
    resp.error = "Timed out waiting for response from server.";
    return resp;
#endif
}

HttpResponse http_get_once(const HttpBaseUrl& base,
                           const std::string& request_path,
                           const std::atomic<bool>& stop_flag,
                           int timeout_ms,
                           bool require_tls_for_remote) {
    HttpRequest req;
    req.method = "GET";
    req.path = request_path;
    req.timeout_ms = timeout_ms;
    req.require_tls_for_remote = require_tls_for_remote;
    return http_request_once(base, req, stop_flag);
}

// ---- AppJson implementation ----

AppJson AppJson::make_bool(bool v) noexcept {
    AppJson j;
    j.type_ = Type::Bool;
    j.bool_val_ = v;
    return j;
}

AppJson AppJson::make_int(int64_t v) noexcept {
    AppJson j;
    j.type_ = Type::Int;
    j.int_val_ = v;
    return j;
}

AppJson AppJson::make_double(double v) noexcept {
    AppJson j;
    j.type_ = Type::Double;
    j.double_val_ = v;
    return j;
}

AppJson AppJson::make_string(std::string v) {
    AppJson j;
    j.type_ = Type::String;
    j.string_val_ = std::move(v);
    return j;
}

AppJson AppJson::make_array() {
    AppJson j;
    j.type_ = Type::Array;
    return j;
}

AppJson AppJson::make_object() {
    AppJson j;
    j.type_ = Type::Object;
    return j;
}

int64_t AppJson::as_int_or(int64_t fallback) const noexcept {
    if (type_ == Type::Int) return int_val_;
    if (type_ == Type::Double && std::isfinite(double_val_) && double_val_ >= -9.0e18 && double_val_ <= 9.0e18) {
        return static_cast<int64_t>(double_val_);
    }
    return fallback;
}

double AppJson::as_double_or(double fallback) const noexcept {
    if (type_ == Type::Double) return double_val_;
    if (type_ == Type::Int) return static_cast<double>(int_val_);
    return fallback;
}

std::string AppJson::as_string_or(std::string_view fallback) const {
    return type_ == Type::String ? string_val_ : std::string(fallback);
}

const AppJson& AppJson::null_value() noexcept {
    static const AppJson kNull;
    return kNull;
}

const AppJson& AppJson::at(size_t index) const noexcept {
    return index < values_.size() ? values_[index] : null_value();
}

const AppJson* AppJson::find(std::string_view key) const noexcept {
    if (type_ != Type::Object) return nullptr;
    for (size_t i = 0u; i < keys_.size(); ++i) {
        if (keys_[i] == key) return &values_[i];
    }
    return nullptr;
}

const AppJson& AppJson::get(std::string_view key) const noexcept {
    const AppJson* v = find(key);
    return v != nullptr ? *v : null_value();
}

const std::string& AppJson::key_at(size_t index) const noexcept {
    static const std::string kEmpty;
    return index < keys_.size() ? keys_[index] : kEmpty;
}

bool AppJson::push_back(AppJson v) {
    if (type_ != Type::Array) return false;
    values_.push_back(std::move(v));
    return true;
}

bool AppJson::set(std::string key, AppJson v) {
    if (type_ != Type::Object) return false;
    for (size_t i = 0u; i < keys_.size(); ++i) {
        if (keys_[i] == key) {
            values_[i] = std::move(v);
            return true;
        }
    }
    keys_.push_back(std::move(key));
    values_.push_back(std::move(v));
    return true;
}

bool parse_app_json(std::string_view text, AppJson& out, std::string* error) {
    out = AppJson();
    JsonParser parser(text);
    AppJson parsed;
    if (!parser.run(parsed)) {
        if (error != nullptr) *error = parser.message();
        return false;
    }
    if (error != nullptr) error->clear();
    out = std::move(parsed);
    return true;
}

std::string to_app_json(const AppJson& value) {
    std::string out;
    write_json_value(value, out, 0u);
    return out;
}

}  // namespace ants::app
