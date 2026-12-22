#pragma once

#include "ants_app/renderer.hpp"

namespace ants::app {

/// Draw one wrapped Px12 chat line, preserving the source color's fade.
void draw_chat_line(IRenderer& renderer, const std::string& line, int32_t x, int32_t y,
                    assets::ColorRGBA color, const std::string& player, int32_t max_width);

} // namespace ants::app
