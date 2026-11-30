#pragma once

// A map's radar picture (the .tnt's minimap), built from its tiles.
// Shared by the Cartographer and the client's saved random maps (net/mappackage.cpp).

#include "gaf/gaf.h"     // ta::gaf::Palette
#include "tnt/tnt.h"

#include <atomic>
#include <memory>
#include <vector>

namespace ta::hpi { class Vfs; }

namespace ta::terrain {

// The game's 256-colour palette (palettes/palette.pal), which a map's tiles and its
// minimap are indexed in. A grayscale ramp when the data has none.
ta::gaf::Palette loadGamePalette(const ta::hpi::Vfs& vfs);

// (Re)generate a map's minimap from its tiles: each 32px block is its tile's mean
// colour through `pal`, the grid is resampled to the fitted size, and each pixel is
// matched to its nearest palette index. Retail's exact downsample is inferred, so
// this is a functional (loadable, visually faithful) minimap, not a byte-exact
// retail reproduction. A map without tile graphics keeps the minimap it has.
void generateMinimap(ta::tnt::Map& map, const ta::gaf::Palette& pal,
                     std::shared_ptr<const std::atomic_bool> stop={});

// A TA map's radar picture: kTaMinimap square, the map aspect-fitted from the
// top-left (taMinimapFit gives the fitted part) and the rest padded, as in the
// shipped .tnt files.
constexpr int kTaMinimap = 252;
struct MinimapFit {int width=0,height=0;};
MinimapFit taMinimapFit(int blocksX, int blocksY);
// The part of `map`'s minimap that shows the map: the fitted corner of a
// kTaMinimap-square picture, else the whole picture.
MinimapFit minimapContent(const ta::tnt::Map& map);

// The live preview matches what generateMinimap saves. contentW/H: the part showing
// the map. `rgba` is empty for a map without tile graphics (or a cancelled build).
struct MinimapPreview {int width=kTaMinimap,height=kTaMinimap,contentW=kTaMinimap,contentH=kTaMinimap;std::vector<uint8_t> rgba;};
// Display-only preview; does not alter document minimap bytes or undo history.
MinimapPreview minimapPreview(const ta::tnt::Map& map,const ta::gaf::Palette& palette,
                              std::shared_ptr<const std::atomic_bool> stop={});

} // namespace ta::terrain
