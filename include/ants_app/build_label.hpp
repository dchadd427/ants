#pragma once

// Compiled-in build and CommanderBot revision label formatting for the bottom-right HUD corner
// plate and the in-game pause/settings menu. Strictly derived from compiled constants
// (ants::VERSION_STRING, ants::BUILD_ID, ants::ai::kCommanderRevision) -- never from launcher
// CLI arguments or seat names. Uses printable ASCII only so both SDL3_ttf and the built-in 5x7
// bitmap font render every character cleanly.

#include <string>
#include <string_view>

#include "ants_ai/bot.hpp"
#include "ants_app/version.hpp"

namespace ants {

/// True when `build_id` carries a real compiled build identifier (non-empty and not "unknown").
inline bool has_compiled_build_id(std::string_view build_id) noexcept {
    return !build_id.empty() && build_id != "unknown";
}

/// Ensures the version string starts with 'v' when non-empty.
inline std::string normalize_version_string(std::string_view version) {
    if (version.empty()) return {};
    if (version.front() == 'v') return std::string(version);
    std::string out;
    out.reserve(version.size() + 1u);
    out.push_back('v');
    out.append(version);
    return out;
}

/// Formats the always-visible bottom-right HUD corner label using pure printable ASCII.
/// Falls back to the version string alone when `build_id` is empty or "unknown".
inline std::string format_hud_build_label(std::string_view version, std::string_view build_id, std::string_view commander_rev) {
    std::string out = normalize_version_string(version);
    if (!has_compiled_build_id(build_id)) return out;
    if (!commander_rev.empty()) {
        if (!out.empty()) out += " | ";
        out.append(commander_rev);
    }
    if (!out.empty()) out += " | ";
    out.append(build_id);
    return out;
}

inline std::string format_hud_build_label() {
    return format_hud_build_label(VERSION_STRING, BUILD_ID, ai::kCommanderRevision);
}

/// Formats the in-game pause/settings menu build label using pure printable ASCII.
/// Falls back to the version string alone when `build_id` is empty or "unknown".
inline std::string format_pause_build_label(std::string_view version, std::string_view build_id, std::string_view commander_rev) {
    return format_hud_build_label(version, build_id, commander_rev);
}

inline std::string format_pause_build_label() {
    return format_pause_build_label(VERSION_STRING, BUILD_ID, ai::kCommanderRevision);
}

}  // namespace ants
