// SPDX-License-Identifier: MIT
// All artwork is computed at start-up: hull plates, missiles, mines, packs, noise and glyphs.
#pragma once
#include "sim/math.hpp"
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace render {

enum Sprite { kModuleSprites = 0, kMissile = 12, kMine, kRepair, kAmmo, kFinL, kFinR, kFlapL, kFlapR, kSingularity, kLance, kTamer, kEmp, kSprites };

struct Image { int w = 0, h = 0; std::vector<uint8_t> px; }; // RGBA8, first row at the bottom

struct Atlas {
    struct Cell { float u0, v0, u1, v1; sim::Vec2 lo, hi; }; // texture area; the part of local space it shows
    std::array<Cell, kSprites> cell;
    Image colour; // rgb surface colour, a coverage
    Image relief; // rg normal, b how much team paint, a how strongly it glows
};
Atlas paint_atlas();

Image make_noise(); // tiles; rg slope of b (soft lumps), a sharp ridges

Image make_bumps(); // tiles; slopes of a cratered surface in rg, of cracked ice in ba

struct Font {
    struct Glyph { float u0 = 0, v0 = 0, u1 = 0, v1 = 0, x = 0, y = 0, w = 0, h = 0, advance = 0; }; // in units of the size
    std::array<Glyph, 256> glyph;
    Image distance; // alpha: signed distance to the outline, 0.5 at the edge
    float width(std::string_view utf8) const;
};
Font make_font();
uint32_t next_char(std::string_view& utf8); // Latin-1 and below; anything else becomes '?'

} // namespace render
