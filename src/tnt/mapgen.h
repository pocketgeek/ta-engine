#pragma once

// Random map generator. Produces a ta::tnt::Map (+ start positions) procedurally
// from a small parameter set, deterministically, so a multiplayer client and the
// server referee build the BYTE-IDENTICAL map from the same seed -- the generated
// terrain/features feed the hashed lockstep sim, so it must agree on every peer.
// The parameters ride inside the mapId string ("~gen1~<hex>"), which the lobby
// threads to every peer. A recipe is version 12 (what this build writes) or version
// 11 or 10 (ids older builds wrote: saved rooms, settings and .ota recipes hold them),
// and an older id still builds the map it always did; an id carrying any other
// version is malformed. The maps are assembled from TA's terrain sections
// (mapgen_ta.cpp).

#include "tnt/tnt.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ta::hpi { class Vfs; }

namespace ta::mapgen {

// Total Annihilation's worlds, in mapgen_ta.cpp's section-folder order.
enum MapType : uint8_t { Green = 0, Mars = 1, Archipelago = 2, Metal = 3, Moon = 4, Lava = 5, kMapTypes };
// The world's name as its sections/ folder.
const char* worldKey(uint8_t world);
// The world's name for menus, in capitals.
const char* worldTitle(uint8_t world);
// Lava, not water: the world's maps say lavaworld=1, and on such a map TotalA.exe
// blocks every cell at or under the sea level (0x48359a marks them 0xfffd; nothing
// walks, sails, hovers or builds there -- docs/retail-pathfinding.md 1.7). The sim
// does the same for a random map of this world (World::setLavaWorld).
bool lavaWorld(uint8_t world);
// The world's SurfaceMetal (the metal of every cell no patch covers), as its shipped
// maps' Network schemas set it: Metal 250 (its maps 249..255; it has no patches, its
// ground is the metal), Lava 50 (49..55), Moon 1, the others 3.
int surfaceMetal(uint8_t world);

// The recipe's sliders, in menu order.
enum class Slider : uint8_t { Hills, Water, Shoreline, Islands, Metal, Trees, Rocks };
constexpr int kSliders = 7;
constexpr Slider kSliderOrder[kSliders] = {Slider::Hills, Slider::Water, Slider::Shoreline, Slider::Islands,
                                           Slider::Metal, Slider::Trees, Slider::Rocks};

// The recipe. Every field rides in the encoded id (its layout is fixed by the recipe
// version). The generator reads seed, mapType, the size, players and the world's
// sliders (worldHas): a slider the world has no art for is not read.
struct Params {
    // The recipe version: 12, or 11 or 10 for an id an older build wrote, which is
    // generated exactly as that build did (mapgen_ta.cpp). Version 10 has no SHORELINE
    // or ISLANDS; version 11 carries the same fields as 12.
    uint16_t formatVer = 12;
    uint64_t seed = 1;
    std::string name;               // optional ASCII map title, up to 24 characters
    uint8_t  mapType = Green;
    uint16_t widthCells = 256, heightCells = 256;   // multiples of 32, clamped
    uint8_t  players = 2;            // 2..kMaxPlayers
    uint8_t  treeDensity = 128;      // TREES: woods of the world's trees; 0 = none
    uint8_t  rockDensity = 96;       // ROCKS: the world's reclaimable rocks; 0 = none
    uint8_t  metalDensity = 128;     // METAL: deposits by each start (2..6) and clusters over the map; never none
    uint8_t  waterDensity = 0;       // WATER (Lava: LAVA): how much of the map is sea, laid with the world's coasts; 0 = dry
    uint8_t  reliefDensity = 128;    // HILLS: how much of the land is laid with the world's hilly sections; 0 = flat
    uint8_t  shoreline = 128;        // SHORELINE: where the sea lies; 0 = inland (lakes), 128 = anywhere, 255 = round the map's edge
    uint8_t  islands = 0;            // ISLANDS: separate land masses with the sea round them; 0 = none
    // A version-10 id's last five fixed bytes, which no TA generator ever read (the
    // Kingdoms kits' layout, scatter and plateau/mountain/town densities). Kept only so
    // a version-10 id encodes back to itself; a later id does not carry them.
    uint8_t  v10tail[5] = {0, 0, 96, 48, 64};
};

// What a world's sliders are. The generator reads a slider only on a world that has
// it, and every UI that edits a recipe shows only those, under the world's own names:
// no sea on the Moon (it has no coast sections), no hills on Metal (its land is one
// flat section), trees on Green and Archipelago, rocks on Green, Mars, the Moon and
// Lava; Lava's sea is LAVA and Metal's metal features are SCRAP. Lava has no ISLANDS:
// its sea is blocked (lavaWorld), so an island there is land nothing can reach.
bool        worldHas(uint8_t world, Slider s);
// The same for a recipe of an older version, which had ISLANDS on Lava too (what its
// generator read, and what a room's recipe lines say of such a map).
bool        worldHas(uint8_t world, Slider s, uint16_t formatVer);
const char* sliderLabel(uint8_t world, Slider s);
// The recipe's value for a slider.
uint8_t  sliderValue(const Params& p, Slider s);
uint8_t& sliderValue(Params& p, Slider s);
// False for a slider the recipe's world does not have (by the recipe's version), and
// for SHORELINE and ISLANDS while the recipe has no sea (WATER at 0): they shape a
// sea that is not there.
bool        sliderActive(const Params& p, Slider s);
// A slider's value in a word: NONE / LOW / MED / HIGH; METAL is never none (LOW at 0);
// SHORELINE reads LAKES / MIXED / COAST.
const char* sliderLevel(Slider s, uint8_t value);
// The sea a world's maps get until the player sets one: WATER, SHORELINE and ISLANDS
// (Archipelago is mostly sea and islands; the others are dry).
struct SeaDefaults { uint8_t water, shoreline, islands; };
SeaDefaults seaDefaults(uint8_t world);
// A recipe moved from one world to another (a menu's TYPE cycle): a sea still at the
// old world's defaults becomes the new world's; one the player set is kept.
void        changeWorld(Params& p, uint8_t world);

struct Result {
    ta::tnt::Map map;
    std::vector<std::pair<int, int>> starts;   // start positions in 16px CELL coords (x, z)
};

// mapId carrier. isGeneratedMapId recognises the "~gen1~" magic; encode/decode pack
// the Params to/from the hex payload. friendlyLabel is what the UI shows.
bool        isGeneratedMapId(const std::string& id);
std::string encodeMapId(const Params& p);
// encodeMapId writes the layout of the recipe's own version, so a decoded id encodes
// back to itself. An id is well formed only with a known recipe version (12, 11 or
// 10) and that version's exact payload. decodeMapId gives sane defaults for a malformed id
// (for labels and menus); parseMapId throws std::runtime_error, for every path that
// builds the map, so a malformed id is refused rather than built as some other map.
Params      decodeMapId(const std::string& id);
Params      parseMapId(const std::string& id);
std::string friendlyLabel(const Params& p);

// The generator: generateTa on the sanitized params. Deterministic in the params +
// the install's terrain sections (the MP data-hash agreement pins the install).
// Throws std::runtime_error when the data has no TA terrain sections.
Result generate(const Params& p, const hpi::Vfs& vfs);
// Total Annihilation: random maps from the world's terrain sections (mapgen_ta.cpp).
bool taSectionsAvailable(const hpi::Vfs& vfs);
Result generateTa(const Params& p, const hpi::Vfs& vfs);
const char* taPlanetFor(uint8_t world);

// The files the generator reads (terrain sections, the palette), included in
// multiplayer's data hash.
std::vector<std::string> assetPaths(const hpi::Vfs& vfs);

// The map sizes the menus offer, in sections (32 cells) per side.
constexpr int kSizeSteps[] = {8, 12, 16, 20, 24, 32, 40, 48, 56, 64};

// The most start positions a random map gets: one per player (sim::kMaxPlayers, retail's ten).
constexpr int kMaxPlayers = 10;

// Clamp UI inputs: a known world, section multiples (8..64 per side), 2..kMaxPlayers
// players, a safe name, a known recipe version (anything but 10 or 11 is 12).
Params sanitize(Params p);

}  // namespace ta::mapgen
