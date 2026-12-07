#pragma once

// Addresses as text, with no sockets and no system calls (every build, the web one included): the wss URL of a game server's encrypted door, and which numeric addresses are of this machine or of a local network.

#include <cstdint>
#include <string>

namespace ants::net {

inline constexpr uint16_t kWssDefaultPort = 443;
inline constexpr uint16_t kWsDefaultPort = 80;

/// A wss (or loopback-only ws) URL taken apart
struct WssUrl {
    std::string host;                       // lower case; an IPv6 address without its brackets
    uint16_t port{kWssDefaultPort};
    std::string target{"/"};                // the path and the query, starting with '/'
    bool tls{true};                         // false only for loopback ws:// (127.0.0.1, localhost, ::1)
    bool operator==(const WssUrl& o) const noexcept { return tls == o.tls && host == o.host && port == o.port && target == o.target; }
};

/// True for all loopback and unspecified host literals (localhost, *.localhost, 127.0.0.0/8, 0.0.0.0/8,
/// ::1, ::, ::ffff:127/8, ::ffff:0/8, ::127/8, ::ffff:0:127/8, ::ffff:0:0/8, plus non-canonical IPv4
/// forms such as 2130706433, 0x7f000001, 127.1, 0177.0.0.1). Used by release-build and connect-layer guards.
bool is_loopback_host(const std::string& host) noexcept;

/// True only for strict canonical dev loopback hosts (127.0.0.1, localhost, ::1), where plain ws:// or http://
/// is allowed in non-release local development builds.
bool is_strict_dev_loopback(const std::string& host) noexcept;

/// True when `host` parses as a non-canonical IPv4 literal (decimal integer like 2130706433, hex like
/// 0x7f000001, octal/leading-zero like 0177.0.0.1, or 2/3-part shorthand like 127.1) that OS resolvers
/// accept as an IPv4 address. Parsers reject these outright to prevent SSRF / policy bypasses.
bool is_non_canonical_ipv4(const std::string& host) noexcept;

/// wss://HOST[:PORT][/PATH][?QUERY] (or ws:// for strictly loopback hosts 127.0.0.1, localhost, ::1): a host name (letters, digits, dots, hyphens) or a bracketed IPv6 address, a port of 1 - 65535,
/// then an optional path and query without blanks, controls, '#' or non-ASCII characters; no user information; at most 512 characters. The scheme is read without regard to case. Anything else is false
/// with the reason in `why` (remote "ws://" gets the one that says why it is refused).
bool parse_wss_url(const std::string& text, WssUrl& out, std::string& why);
/// The one written form of a URL: "wss://" (or "ws://" for loopback) + the host (IPv6 in brackets) + ":PORT" unless the port is the scheme's default (443 / 80) + the target. The text of the rejoin keys and the menu use it.
std::string wss_url_text(const WssUrl& url);

/// Is this numeric address (as resolve_host gives it, an IPv6 scope id allowed) one of this machine or of a local network: loopback, private (10/8, 172.16/12, 192.168/16, fc00::/7), link-local (169.254/16,
/// fe80::/10), the shared range that VPNs use (100.64/10) or the unspecified address; an IPv4 address in IPv6 form is judged as the IPv4 one. False for every other address and for text that is no address.
/// Plain TCP to a game server is allowed only for such addresses (NetGame::join): anywhere else the link must be encrypted (wss.hpp).
bool is_local_address(const std::string& numeric);

}  // namespace ants::net
