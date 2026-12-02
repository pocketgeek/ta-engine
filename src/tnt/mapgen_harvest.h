#pragma once

// Internal to ta-formats (mapgen.cpp, mapgen_ta.cpp): the harvested worlds' terrain.
//
// TA ships editor sections (sections/<world>/*.sct) for six worlds only. The other
// nine -- Acid, Crystal, Desert, Ice, Lush, Slate, Urban, Water World, Wet Desert --
// have features but no sections, so their random maps are built from pieces cut out
// of the install's own shipped maps of the world, at generation time: nothing of
// them is stored in the engine. An .sct and a .tnt carry the same planes (a tile set,
// a u16 tile per 32 px block, a height per 16 px cell), so a 32 x 32 cell window of a
// .tnt with the tiles it uses is a 16 x 16 block section: the generator lays such
// pieces as it lays a section world's coast and land sections (mapgen_ta.cpp).
//
// Sources: every maps/*.ota + .tnt pair in the base mounts only (no Maps/ archives,
// no downloaded map and no game or cosmetic pack: Vfs skipMapResources +
// skipPackageFiles), and there only from the archives TA shipped (a third-party map
// dropped in the install's root is no source), in MountSet::key order. A map is the world's by its .ota planet=
// (tnt::taFeatureFolder); a blank-planet map joins the harvested world owning at least
// 60% of its (at least 50) feature instances, and a map of the world whose own
// features are under half of at least 50 is skipped (Trout Farm: Green's). Pieces:
// 32 x 32 cell windows on a 16-cell grid (clear of the map's edge rows), rejected on a
// void cell, a feature of another world, a start position near, or cliffs; heights
// mapped onto the world's reference sea and land levels; classed by their corners as
// sea, island, coast (a marching-squares corner pattern) or flat or hilly land; land
// edges feathered to the land level, so every piece joins its neighbours at one
// height, as a section family does. Integer arithmetic and total orders throughout:
// every peer cuts the same pieces from the same archives (gameplayHash folds the
// candidates' manifest).

#include "tnt/tnt.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ta::hpi { class Vfs; }

namespace ta::mapgen::harvest {

// A harvested world's rules (mapgen.h's worlds Acid .. Wet Desert).
struct WorldRules {
    const char* folder;        // features/<folder>: tnt::taFeatureFolder of its planet
    const char* planet;        // the .ota planet= its shipped maps write
    int sea, land;             // reference sea level and plain the pieces are mapped onto; sea 0: a dry world
    int maxSeaShare;           // % of the coarse corners WATER at 255 makes sea
    bool startsAtSea;          // the starts stand in the sea (Water World: no start guard)
    uint8_t seaAbsent;         // the WATER a world without that slider has (Water World: all sea)
    // Its features by category (';'-separated, lowercased, exact): TREES, ROCKS and
    // salvage (Urban's version-13 METAL). Null: the section worlds' rules (trees: category with
    // "tree", not metal; rocks: reclaimable metal of a "rock" category; salvage: any
    // reclaimable metal).
    const char* treeCats;
    const char* rockCats;
    bool rockMetal;            // ROCKS must carry reclaimable metal
    const char* salvageCats;
    const char* extraFolder;   // another features folder its trees (and, in recipe 14, its land ore) come from (Urban: green), or null
    bool treesInSea;           // its TREES grow under the sea (Water World's corals and kelp)
    bool seaOre;               // aqua ore on the sea floor
    // Recipe 15: the features folder its land ore comes from instead of the extra
    // folder's (Urban: Lava's bare metal, silver ore in dark pits that reads as scrap on
    // a street, where Green's ore sits in a ring of grass), or null.
    const char* oreFolder = nullptr;
};
// Null for a section world.
const WorldRules* rules(uint8_t world);
// What WATER stands for on a world that has no WATER slider.
uint8_t seaAbsent(uint8_t world);

enum Class : uint8_t { SeaOpen = 0, SeaIsle = 1, Coast = 2, LandFlat = 3, LandHilly = 4 };

struct Piece {
    uint16_t donor = 0;              // Library::donors index
    uint16_t x0 = 0, z0 = 0;         // the window's cell origin in the donor map
    uint8_t cls = 0;                 // Class
    uint8_t pattern = 0;             // corners NW 1, NE 2, SW 4, SE 8: set = land
    uint8_t ground = 0;              // median perimeter-block luminance / 24
    uint8_t busy = 0;                // land: among the busier half (most distinct tiles) -- Urban's CITY
    uint8_t meanLum = 0;             // its tiles' mean luminance
    std::array<uint8_t, 1024> heights{};   // 32 x 32 cells, mapped and feathered
    std::array<uint16_t, 256> tiles{};     // 16 x 16 blocks: the donor map's tile index
    std::array<uint8_t, 64> edgeLum{};     // each edge block's tile luminance: N, S (west to east), W, E (north to south)
};

struct Donor {
    std::string tnt;                 // VFS path
    int tileCount = 0;
    // How its heights were mapped onto the world's levels (rawHeight: a piece's heights
    // before its land edges were feathered): its sea and plain, and whether its land had
    // a plain to map.
    int seaM = 0, plainM = 0;
    bool landOk = false;
    int usedTiles = 0;               // distinct tiles its pieces use
    uint8_t classes = 0;             // bit per Class its pieces have
    uint16_t patterns = 0;           // bit per corner pattern its pieces have
};

struct Library {
    uint64_t manifest = 0;           // the candidates' digest it was cut under
    int sea = 0, land = 0;           // WorldRules::sea / land
    std::vector<Donor> donors;
    std::vector<Piece> pieces;       // by donor, then window (raster order)
    std::vector<uint8_t> tileLum;    // per donor tile (donorTileBase-indexed), luminance 0..255
    std::vector<uint32_t> donorTileBase;
};

// At least one shipped map of the world in the base archives (cheap: .ota headers).
bool hasSourceMaps(uint8_t world, const hpi::Vfs& vfs);
// The world's pieces: cut once per process and data (keyed by the manifest), shared
// by every generation; throws std::runtime_error when there are none. Edition 0 is
// what recipes 13 and 14 build from. Edition 1 (recipes 15 and 16) differs on the two dry
// worlds only: a donor's plain is its commonest land height wherever it stands
// (Desert's campaign maps stand well above Painted Desert), no window holds a cell at
// or under the donor's own sea (its river would be a dry pit), and a blank-planet map
// counts the extra folder's features as the world's (Urban: Eastside Westside and Town
// & Country, whose parks are Green's trees). On every other world it is edition 0.
std::shared_ptr<const Library> library(uint8_t world, const hpi::Vfs& vfs, int edition = 0);
// The edition a world's recipe-15 and -16 maps are cut from (1 on Desert and Urban, else 0).
int editionFor(uint8_t world, uint16_t formatVer);
// A donor cell's height on the world's levels, as its pieces' heights were mapped
// before their land edges were feathered.
int rawHeight(const Library& lib, const Donor& d, int height);
// A donor map, decoded (a small process cache: tile pixels are reread, not kept per world).
std::shared_ptr<const tnt::Map> donorMap(const hpi::Vfs& vfs, const Library& lib, uint16_t donor);
uint64_t manifest(const hpi::Vfs& vfs);
void clearCache();

}  // namespace ta::mapgen::harvest
