#pragma once

#include "ants_sim/moving_platform.hpp"
#include <algorithm>
#include <array>

namespace ants::app::render3d {

// Interpolate absolute positions, never the signed remainder (it wraps at
// half cells). Keep ownership on the current simulation footprint.
struct DeckMotion {
    int phase{-1};
    float started{};
    std::array<float, 3> previous{}, target{}, x{};

    void update(const std::array<sim::MovingPlatform, 3>& decks, float now) noexcept {
        const int next = decks.front().phase;
        if (phase != next || now < started) {
            previous = target;
            for (size_t i = 0; i < x.size(); ++i)
                target[i] = static_cast<float>(decks[i].x256) / 256.0f;
            if (phase < 0 || next != (phase + 1) % (2 * sim::MovingPlatform::half))
                previous = target;  // first frame or replay seek
            phase = next;
            started = now;
        }
        const float t = std::clamp((now - started) * (1000.0f / sim::kDeckTickMs), 0.0f, 1.0f);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = previous[i] + t * (target[i] - previous[i]);
    }

    float offset(const sim::MovingPlatform& deck, size_t lane) const noexcept {
        return x[lane] - static_cast<float>(deck.col());
    }
};

}  // namespace ants::app::render3d
