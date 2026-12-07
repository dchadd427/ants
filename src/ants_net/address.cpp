// Addresses as text (see ants_net/address.hpp): the wss URL, and the numeric addresses that plain TCP may still go to. Pure code, in every build.
#include "ants_net/address.hpp"

#include <cctype>
#include <cstring>

namespace ants::net {

namespace {

constexpr size_t kMaxUrlChars = 512;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool host_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-'; }

// "a.b.c.d" with each part 0 - 255 and no leading garbage; at most 3 digits a part
bool parse_ipv4(const std::string& text, uint8_t out[4]) {
    size_t i = 0;
    for (int part = 0; part < 4; ++part) {
        if (i >= text.size() || !std::isdigit(static_cast<unsigned char>(text[i]))) return false;
        unsigned value = 0;
        size_t digits = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
            value = value * 10 + static_cast<unsigned>(text[i] - '0');
            ++i;
            if (++digits > 3 || value > 255) return false;
        }
        out[part] = static_cast<uint8_t>(value);
        if (part < 3) {
            if (i >= text.size() || text[i] != '.') return false;
            ++i;
        }
    }
    return i == text.size();
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// An IPv6 address: groups of 1 - 4 hex digits, one "::" at most, the last two groups may be a dotted IPv4 address
bool parse_ipv6(const std::string& text, uint8_t out[16]) {
    if (text.empty() || text.size() > 45) return false;
    uint16_t head[8] = {0};
    uint16_t tail[8] = {0};
    int head_count = 0;
    int tail_count = 0;
    bool compressed = false;
    size_t i = 0;
    if (text.compare(0, 2, "::") == 0) {
        compressed = true;
        i = 2;
    } else if (text[0] == ':') {
        return false;
    }
    bool expecting_group = i < text.size();
    while (i < text.size()) {
        uint16_t* groups = compressed ? tail : head;
        int& count = compressed ? tail_count : head_count;
        // a dotted IPv4 address ends the text
        const size_t dot = text.find('.', i);
        const size_t colon = text.find(':', i);
        if (dot != std::string::npos && (colon == std::string::npos || dot < colon)) {
            uint8_t v4[4];
            if (!parse_ipv4(text.substr(i), v4) || count + 2 > 8) return false;
            groups[count++] = static_cast<uint16_t>((v4[0] << 8) | v4[1]);
            groups[count++] = static_cast<uint16_t>((v4[2] << 8) | v4[3]);
            i = text.size();
            expecting_group = false;
            break;
        }
        unsigned value = 0;
        size_t digits = 0;
        while (i < text.size() && hex_value(text[i]) >= 0) {
            value = value * 16 + static_cast<unsigned>(hex_value(text[i]));
            ++i;
            if (++digits > 4) return false;
        }
        if (digits == 0 || count >= 8) return false;
        groups[count++] = static_cast<uint16_t>(value);
        expecting_group = false;
        if (i == text.size()) break;
        if (text[i] != ':') return false;
        ++i;
        if (i < text.size() && text[i] == ':') {                                  // "::"
            if (compressed) return false;
            compressed = true;
            ++i;
            expecting_group = false;
            if (i == text.size()) break;
        } else {
            expecting_group = true;
            if (i == text.size()) return false;                                   // a single colon at the end
        }
    }
    if (expecting_group) return false;
    const int total = head_count + tail_count;
    if (compressed ? total > 7 : total != 8) return false;
    uint16_t groups[8] = {0};
    for (int k = 0; k < head_count; ++k) groups[k] = head[k];
    for (int k = 0; k < tail_count; ++k) groups[8 - tail_count + k] = tail[k];
    for (int k = 0; k < 8; ++k) {
        out[2 * k] = static_cast<uint8_t>(groups[k] >> 8);
        out[2 * k + 1] = static_cast<uint8_t>(groups[k] & 0xFFu);
    }
    return true;
}

bool local_v4(const uint8_t* a) {
    const unsigned first = a[0];
    const unsigned second = a[1];
    return first == 0 || first == 127 || first == 10 || (first == 172 && second >= 16 && second <= 31) || (first == 192 && second == 168) ||
           (first == 169 && second == 254) || (first == 100 && second >= 64 && second <= 127);
}

std::string trim_ascii_ws(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1u);
}

// Strict canonical dotted-quad IPv4 ("a.b.c.d"): exactly 4 decimal parts 0..255 with no leading zeros (e.g. "0177" is rejected).
bool parse_ipv4_strict_canonical(const std::string& text, uint8_t out[4]) noexcept {
    size_t i = 0;
    for (int part = 0; part < 4; ++part) {
        if (i >= text.size() || text[i] < '0' || text[i] > '9') return false;
        const size_t start = i;
        unsigned value = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            value = value * 10u + static_cast<unsigned>(text[i++] - '0');
            if (i - start > 3u || value > 255u) return false;
        }
        if (i - start > 1u && text[start] == '0') return false;
        out[part] = static_cast<uint8_t>(value);
        if (part < 3) {
            if (i >= text.size() || text[i] != '.') return false;
            ++i;
        }
    }
    return i == text.size();
}

// Permissive BSD inet_aton IPv4 parser: 1 to 4 dot-separated parts in decimal, octal (leading 0), or hex (0x/0X).
bool parse_ipv4_permissive(const std::string& text, uint8_t out[4]) noexcept {
    if (text.empty()) return false;
    uint64_t parts[4] = {0, 0, 0, 0};
    int count = 0;
    size_t i = 0;
    while (i < text.size()) {
        if (count >= 4) return false;
        const size_t start = i;
        unsigned base = 10u;
        if (text[i] == '0') {
            if (i + 1u < text.size() && (text[i + 1u] == 'x' || text[i + 1u] == 'X')) {
                base = 16u;
                i += 2u;
                if (i >= text.size() || text[i] == '.') return false;
            } else if (i + 1u < text.size() && text[i + 1u] != '.') {
                base = 8u;
                ++i;
            }
        }
        uint64_t val = 0;
        size_t digits = 0;
        while (i < text.size() && text[i] != '.') {
            int d = -1;
            if (base == 16u) d = hex_value(text[i]);
            else if (base == 8u) d = (text[i] >= '0' && text[i] <= '7') ? (text[i] - '0') : -1;
            else d = (text[i] >= '0' && text[i] <= '9') ? (text[i] - '0') : -1;
            if (d < 0) return false;
            val = val * base + static_cast<uint64_t>(d);
            if (val > 0xFFFFFFFFull) return false;
            ++digits;
            ++i;
        }
        if (digits == 0u && i == start) return false;
        parts[count++] = val;
        if (i < text.size()) {
            if (text[i] != '.') return false;
            ++i;
            if (i == text.size()) return false;
        }
    }
    if (count == 0) return false;
    uint32_t addr = 0;
    if (count == 1) {
        addr = static_cast<uint32_t>(parts[0]);
    } else if (count == 2) {
        if (parts[0] > 0xFFu || parts[1] > 0xFFFFFFu) return false;
        addr = static_cast<uint32_t>((parts[0] << 24u) | parts[1]);
    } else if (count == 3) {
        if (parts[0] > 0xFFu || parts[1] > 0xFFu || parts[2] > 0xFFFFu) return false;
        addr = static_cast<uint32_t>((parts[0] << 24u) | (parts[1] << 16u) | parts[2]);
    } else {
        if (parts[0] > 0xFFu || parts[1] > 0xFFu || parts[2] > 0xFFu || parts[3] > 0xFFu) return false;
        addr = static_cast<uint32_t>((parts[0] << 24u) | (parts[1] << 16u) | (parts[2] << 8u) | parts[3]);
    }
    out[0] = static_cast<uint8_t>((addr >> 24u) & 0xFFu);
    out[1] = static_cast<uint8_t>((addr >> 16u) & 0xFFu);
    out[2] = static_cast<uint8_t>((addr >> 8u) & 0xFFu);
    out[3] = static_cast<uint8_t>(addr & 0xFFu);
    return true;
}

bool loopback_or_unspec_v4(const uint8_t v4[4]) noexcept {
    return v4[0] == 127u || v4[0] == 0u;
}

}  // namespace

bool is_local_address(const std::string& numeric_in) {
    std::string numeric = numeric_in;
    const size_t scope = numeric.find('%');
    if (scope != std::string::npos) {
        if (scope + 1 >= numeric.size()) return false;                           // fe80::1%: a scope that says nothing
        numeric.resize(scope);                                                   // fe80::1%2: the interface does not change what the address is
    }
    if (numeric.empty()) return false;
    uint8_t b[16];
    if (numeric.find(':') == std::string::npos) {
        uint8_t v4[4];
        return parse_ipv4(numeric, v4) && local_v4(v4);
    }
    if (!parse_ipv6(numeric, b)) return false;
    bool zeros = true;
    for (int i = 0; i < 15; ++i) zeros = zeros && b[i] == 0;
    if (zeros && (b[15] == 0 || b[15] == 1)) return true;                        // :: and ::1
    if (b[0] == 0xFE && (b[1] & 0xC0u) == 0x80u) return true;                    // fe80::/10
    if ((b[0] & 0xFEu) == 0xFCu) return true;                                    // fc00::/7
    bool mapped = true;                                                          // ::ffff:a.b.c.d is the IPv4 address a.b.c.d
    for (int i = 0; i < 10; ++i) mapped = mapped && b[i] == 0;
    return mapped && b[10] == 0xFF && b[11] == 0xFF && local_v4(b + 12);
}

// ------------------------------------------------------------------------------------------------
// The wss (and loopback-only ws) URL

bool is_strict_dev_loopback(const std::string& host) noexcept {
    return host == "127.0.0.1" || host == "localhost" || host == "::1";
}

bool is_non_canonical_ipv4(const std::string& host_in) noexcept {
    try {
        std::string h = trim_ascii_ws(host_in);
        while (!h.empty() && h.back() == '.') h.pop_back();
        if (h.empty() || h.find(':') != std::string::npos) return false;
        uint8_t v4[4];
        if (!parse_ipv4_permissive(h, v4)) return false;
        uint8_t canonical[4];
        return !parse_ipv4_strict_canonical(h, canonical);
    } catch (...) {
        return true;
    }
}

bool is_loopback_host(const std::string& host_in) noexcept {
    try {
        std::string h = trim_ascii_ws(host_in);
        if (h.size() >= 2u && h.front() == '[' && h.back() == ']') {
            h = trim_ascii_ws(h.substr(1u, h.size() - 2u));
        }
        const size_t zone = h.find('%');
        if (zone != std::string::npos) h.resize(zone);
        while (!h.empty() && h.back() == '.') h.pop_back();
        if (h.empty()) return false;
        h = lower(std::move(h));
        if (h == "localhost") return true;
        if (h.size() > 10u && h.compare(h.size() - 10u, 10u, ".localhost") == 0) return true;
        if (h.find(':') == std::string::npos) {
            uint8_t v4[4];
            if (parse_ipv4_permissive(h, v4)) return loopback_or_unspec_v4(v4);
            return false;
        }
        uint8_t b[16];
        if (!parse_ipv6(h, b)) return false;
        bool zeros15 = true;
        for (int k = 0; k < 15; ++k) zeros15 = zeros15 && b[k] == 0u;
        if (zeros15 && (b[15] == 0u || b[15] == 1u)) return true;                      // :: and ::1
        bool zeros8 = true;
        for (int k = 0; k < 8; ++k) zeros8 = zeros8 && b[k] == 0u;
        if (zeros8 && b[8] == 0u && b[9] == 0u && b[10] == 0xFFu && b[11] == 0xFFu) {  // ::ffff:a.b.c.d (IPv4-mapped)
            return loopback_or_unspec_v4(b + 12);
        }
        if (zeros8 && b[8] == 0u && b[9] == 0u && b[10] == 0u && b[11] == 0u) {        // ::a.b.c.d (IPv4-compatible)
            return loopback_or_unspec_v4(b + 12);
        }
        if (zeros8 && b[8] == 0xFFu && b[9] == 0xFFu && b[10] == 0u && b[11] == 0u) {  // ::ffff:0:a.b.c.d (RFC 2765 IPv4-translated)
            return loopback_or_unspec_v4(b + 12);
        }
        return false;
    } catch (...) {
        return true;
    }
}

bool parse_wss_url(const std::string& text, WssUrl& out, std::string& why) {
    if (text.size() > kMaxUrlChars) {
        why = "The address is too long.";
        return false;
    }
    bool use_tls = true;
    size_t i = 0;
    if (lower(text.substr(0, 6)) == "wss://") {
        use_tls = true;
        i = 6;
    } else if (lower(text.substr(0, 5)) == "ws://") {
        use_tls = false;
        i = 5;
    } else {
        why = "The address must start with wss://.";
        return false;
    }
    WssUrl url;
    url.tls = use_tls;
    url.port = use_tls ? kWssDefaultPort : kWsDefaultPort;
    if (i < text.size() && text[i] == '[') {                                    // an IPv6 address in brackets
        const size_t close = text.find(']', i);
        if (close == std::string::npos || close == i + 1) {
            why = "The address has a [ without its ].";
            return false;
        }
        for (size_t k = i + 1; k < close; ++k) {
            const char c = text[k];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == ':' || c == '.')) {
                why = "The address in brackets is not an IPv6 address.";
                return false;
            }
        }
        url.host = lower(text.substr(i + 1, close - i - 1));
        i = close + 1;
    } else {
        const size_t begin = i;
        while (i < text.size() && host_char(text[i])) ++i;
        if (i == begin || text[begin] == '.' || text[begin] == '-') {
            why = "The address has no usable host name.";
            return false;
        }
        url.host = lower(text.substr(begin, i - begin));
        if (url.host.size() > 253) {
            why = "The host name is too long.";
            return false;
        }
        if (is_non_canonical_ipv4(url.host)) {
            why = "The address uses a non-canonical IPv4 host literal.";
            return false;
        }
    }
    if (!url.tls && !is_strict_dev_loopback(url.host)) {
        why = "ws:// is not encrypted: write wss:// (the game sends no chat line or seat key over an unencrypted WebSocket).";
        return false;
    }
    if (i < text.size() && text[i] == ':') {                                    // an optional port: 1 - 5 digits, 1 - 65535
        ++i;
        const size_t begin = i;
        unsigned long port = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9' && i - begin < 6) port = port * 10 + static_cast<unsigned long>(text[i++] - '0');
        if (i == begin || port == 0 || port > 65535) {
            why = "The port must be a number from 1 to 65535.";
            return false;
        }
        url.port = static_cast<uint16_t>(port);
    }
    if (i < text.size() && text[i] != '/' && text[i] != '?') {                  // nothing else may follow the authority (no user information, no fragment)
        why = "The address has something after the host that is not a port, a path or a query.";
        return false;
    }
    std::string target = text.substr(i);
    for (const char ch : target) {
        const auto u = static_cast<unsigned char>(ch);
        if (u <= 0x20 || u >= 0x7f || u == '#') {
            why = "The path of the address has a blank, a control character, a '#' or a character that is not ASCII.";
            return false;
        }
    }
    if (target.empty()) target = "/";
    else if (target[0] == '?') target = "/" + target;
    url.target = target;
    out = url;
    return true;
}

std::string wss_url_text(const WssUrl& url) {
    const bool v6 = url.host.find(':') != std::string::npos;
    const uint16_t default_port = url.tls ? kWssDefaultPort : kWsDefaultPort;
    return std::string(url.tls ? "wss://" : "ws://") + (v6 ? "[" + url.host + "]" : url.host) +
           (url.port != default_port ? ":" + std::to_string(url.port) : std::string()) + url.target;
}

}  // namespace ants::net
