#pragma once

// Ctrl+1 .. Ctrl+4 emotes (Issue #422): a purely cosmetic, deterministic flourish of the selected idle ants.
//
// An emote never changes how the simulation plays: it is not part of the state hash, it never delays an order, and it ends on the tick the
// ant stops being idle (any move, attack, ability, eat, build, swim-away or damage). The per-ant fields live on AntUnit (emote_kind, emote_ticks_left,
// emote_ticks_total, emote_hp, emote_cooldown_ticks); the wire form is CommandType::Emote with the kind in `other_player`.

#include <cstdint>

namespace ants::sim {

enum class EmoteKind : uint8_t {
    None = 0,
    Wave = 1,    // Ctrl+1: friendly wave / greet
    Cheer = 2,   // Ctrl+2: victory cheer / jump
    Taunt = 3,   // Ctrl+3: class-flavoured taunt / flex
    Dance = 4,   // Ctrl+4: silly ant dance
};

inline constexpr uint8_t kEmoteKindFirst = 1;
inline constexpr uint8_t kEmoteKindLast = 4;

/// The kind named by a wire byte, None when it is out of range.
inline EmoteKind emote_kind_from_byte(uint8_t b) noexcept {
    return (b >= kEmoteKindFirst && b <= kEmoteKindLast) ? static_cast<EmoteKind>(b) : EmoteKind::None;
}

/// Length of an emote in simulation ticks (50 ms each).
inline constexpr uint16_t emote_duration_ticks(EmoteKind k) noexcept {
    switch (k) {
        case EmoteKind::Wave: return 36;    // 1.8 s
        case EmoteKind::Cheer: return 30;   // 1.5 s
        case EmoteKind::Taunt: return 40;   // 2.0 s
        case EmoteKind::Dance: return 60;   // 3.0 s
        case EmoteKind::None: break;
    }
    return 0;
}

/// An ant that started an emote cannot start another one for this many ticks (0.4 s): holding the keys cannot flood the audio or the net.
inline constexpr uint16_t kEmoteCooldownTicks = 8;

}  // namespace ants::sim
