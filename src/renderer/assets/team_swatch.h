#pragma once

#include "whiteout/flakes/types.h"

#include <vector>

namespace whiteout::flakes::renderer::assets {

/// RGBA8 pixels with their size.
struct TeamTexturePixels {
    std::vector<u8> pixels;
    i32 width = 0;
    i32 height = 0;
};

/// The 4x4 team-colour swatch replaceable 1 samples, as the viewer uploads it.
TeamTexturePixels BakeTeamColorSwatch(u8 r, u8 g, u8 b, u8 a = 255);

} // namespace whiteout::flakes::renderer::assets
