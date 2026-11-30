#include "tnt/mapgen.h"

#include "hpi/hpi.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>

namespace ta::mapgen {

const char* worldKey(uint8_t world) {
    static const char* keys[kMapTypes] = {"greenworld", "mars", "archipelago", "metal", "moon", "lava"};
    return keys[world < kMapTypes ? world : 0];
}

const char* worldTitle(uint8_t world) {
    static const char* titles[kMapTypes] = {"GREEN", "MARS", "ARCHIPELAGO", "METAL", "MOON", "LAVA"};
    return titles[world < kMapTypes ? world : 0];
}

bool lavaWorld(uint8_t world) { return world == Lava; }
int surfaceMetal(uint8_t world) {
    switch (world) {
        case Metal: return 250;
        case Lava: return 50;
        case Moon: return 1;
        default: return 3;
    }
}

namespace {
// The worlds' sliders (mapgen.h): a bit per Slider.
constexpr unsigned bit(Slider s) { return 1u << unsigned(s); }
constexpr unsigned kSea = bit(Slider::Water) | bit(Slider::Shoreline) | bit(Slider::Islands);
constexpr unsigned kWorldSliders[kMapTypes] = {
    bit(Slider::Hills) | kSea | bit(Slider::Metal) | bit(Slider::Trees) | bit(Slider::Rocks),   // Green
    bit(Slider::Hills) | kSea | bit(Slider::Metal) | bit(Slider::Rocks),   // Mars: its plants are no trees
    bit(Slider::Hills) | kSea | bit(Slider::Metal) | bit(Slider::Trees),   // Archipelago: no rocks
    kSea | bit(Slider::Metal),                                             // Metal: one flat land section, no trees or rocks
    bit(Slider::Hills) | bit(Slider::Metal) | bit(Slider::Rocks),          // Moon: no coast sections, so no sea
    // Lava: its sea is lava, which nothing crosses -- no ISLANDS (land nothing reaches)
    bit(Slider::Hills) | bit(Slider::Water) | bit(Slider::Shoreline) | bit(Slider::Metal) | bit(Slider::Rocks),
};
}  // namespace

bool worldHas(uint8_t world, Slider s) {
    return int(s) < kSliders && (kWorldSliders[world < kMapTypes ? world : 0] >> unsigned(s) & 1);
}
bool worldHas(uint8_t world, Slider s, uint16_t formatVer) {
    // Versions 10 and 11: the same table, but for ISLANDS on Lava.
    if (formatVer < 12 && world == Lava && s == Slider::Islands) return true;
    return worldHas(world, s);
}

const char* sliderLabel(uint8_t world, Slider s) {
    switch (s) {
        case Slider::Hills: return "HILLS";
        case Slider::Water: return lavaWorld(world) ? "LAVA" : "WATER";
        case Slider::Shoreline: return "SHORELINE";
        case Slider::Islands: return "ISLANDS";
        case Slider::Metal: return world == MapType::Metal ? "SCRAP" : "METAL";
        case Slider::Trees: return "TREES";
        case Slider::Rocks: return "ROCKS";
        default: return "";
    }
}

uint8_t& sliderValue(Params& p, Slider s) {
    switch (s) {
        case Slider::Hills: return p.reliefDensity;
        case Slider::Water: return p.waterDensity;
        case Slider::Shoreline: return p.shoreline;
        case Slider::Islands: return p.islands;
        case Slider::Metal: return p.metalDensity;
        case Slider::Trees: return p.treeDensity;
        default: return p.rockDensity;
    }
}
uint8_t sliderValue(const Params& p, Slider s) { return sliderValue(const_cast<Params&>(p), s); }

bool sliderActive(const Params& p, Slider s) {
    if (!worldHas(p.mapType, s, p.formatVer)) return false;
    return (s != Slider::Shoreline && s != Slider::Islands) || p.waterDensity > 0;
}

const char* sliderLevel(Slider s, uint8_t value) {
    const int step = value < 86 ? 0 : value < 171 ? 1 : 2;
    if (s == Slider::Shoreline) return step == 0 ? "LAKES" : step == 1 ? "MIXED" : "COAST";
    if (value == 0 && s != Slider::Metal) return "NONE";
    return step == 0 ? "LOW" : step == 1 ? "MED" : "HIGH";
}

SeaDefaults seaDefaults(uint8_t world) {
    if (world == Archipelago) return {200, 128, 160};
    return {0, 128, 0};
}

void changeWorld(Params& p, uint8_t world) {
    const SeaDefaults was = seaDefaults(p.mapType);
    const bool untouched = p.waterDensity == was.water && p.shoreline == was.shoreline && p.islands == was.islands;
    p.mapType = world < kMapTypes ? world : uint8_t(Green);
    if (!untouched) return;
    const SeaDefaults now = seaDefaults(p.mapType);
    p.waterDensity = now.water; p.shoreline = now.shoreline; p.islands = now.islands;
}

Params sanitize(Params p) {
    std::string name;
    for (unsigned char c : p.name) {
        if (name.size() == 24) break;
        // Safe both as an archive path and as an unquoted OTA value.
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_') name += char(c);
    }
    while (!name.empty() && name.back() == ' ') name.pop_back();
    const auto first = name.find_first_not_of(' ');
    p.name = first == std::string::npos ? std::string{} : name.substr(first);
    if (p.mapType >= kMapTypes) p.mapType = Green;
    // Section multiples, 8..64 sections per side.
    auto fix = [](uint16_t v) -> uint16_t { return uint16_t(std::clamp(int(v) / 32, 8, 64) * 32); };
    p.widthCells = fix(p.widthCells);
    p.heightCells = fix(p.heightCells);
    p.players = uint8_t(std::clamp<int>(p.players, 2, kMaxPlayers));
    if (p.formatVer != 10 && p.formatVer != 11) p.formatVer = 12;
    return p;
}

Result generate(const Params& raw, const ta::hpi::Vfs& input) {
    ta::hpi::Vfs vfs(&input, true);
    if (!taSectionsAvailable(vfs))
        throw std::runtime_error("random maps need Total Annihilation terrain sections (sections/*.sct), "
                                 "which this game data does not have");
    return generateTa(sanitize(raw), vfs);
}

// ---- mapId carrier: "~gen1~" + hex of the packed Params -----------------------

namespace {
constexpr const char* kMagic = "~gen1~";

void put16(std::string& b, uint16_t v) { b.push_back(char(v)); b.push_back(char(v >> 8)); }
void put64(std::string& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(char(v >> (8 * i))); }
std::string toHex(const std::string& raw) {
    static const char* H = "0123456789abcdef";
    std::string s; s.reserve(raw.size() * 2);
    for (unsigned char c : raw) { s.push_back(H[c >> 4]); s.push_back(H[c & 15]); }
    return s;
}
int hexNib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
}  // namespace

bool isGeneratedMapId(const std::string& id) {
    return id.size() >= 6 && id.compare(0, 6, kMagic) == 0;
}

// The payload, by recipe version (little-endian; the name, 0..24 bytes, follows):
//   all:  u16 version, u64 seed, u8 world, u16 width, u16 height, u8 players,
//         u8 trees, u8 rocks, u8 metal, u8 water, u8 hills
//   v11, v12: u8 shoreline, u8 islands                   (23 fixed bytes)
//   v10:  five bytes no TA generator read (Params::v10tail)   (26 fixed bytes)
std::string encodeMapId(const Params& pin) {
    Params p = sanitize(pin);
    std::string b;
    put16(b, p.formatVer);
    put64(b, p.seed);
    b.push_back(char(p.mapType));
    put16(b, p.widthCells); put16(b, p.heightCells);
    b.push_back(char(p.players));
    b.push_back(char(p.treeDensity));
    b.push_back(char(p.rockDensity));
    b.push_back(char(p.metalDensity));
    b.push_back(char(p.waterDensity));
    b.push_back(char(p.reliefDensity));
    if (p.formatVer == 10) {
        for (uint8_t v : p.v10tail) b.push_back(char(v));
    } else {
        b.push_back(char(p.shoreline));
        b.push_back(char(p.islands));
    }
    b += p.name;
    return std::string(kMagic) + toHex(b);
}

namespace {
// The fixed fields encodeMapId writes, before the 0..24-byte name.
constexpr size_t kFixedBytesV10 = 26, kFixedBytesV11 = 23;

// The Params of a well-formed id: the magic, a known version and its exact payload.
std::optional<Params> tryDecode(const std::string& id) {
    if (!isGeneratedMapId(id) || (id.size() - 6) % 2) return std::nullopt;
    const size_t bytes = (id.size() - 6) / 2;
    if (bytes < 2 || bytes > kFixedBytesV10 + 24) return std::nullopt;
    std::string raw;
    for (size_t i = 6; i + 1 < id.size(); i += 2) {
        int hi = hexNib(id[i]), lo = hexNib(id[i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        raw.push_back(char((hi << 4) | lo));
    }
    auto u8 = [&](size_t o) { return uint8_t(raw[o]); };
    auto u16 = [&](size_t o) { return uint16_t(u8(o) | (u8(o + 1) << 8)); };
    Params p;
    p.formatVer = u16(0);
    if (p.formatVer != 10 && p.formatVer != 11 && p.formatVer != 12) return std::nullopt;
    const size_t fixed = p.formatVer == 10 ? kFixedBytesV10 : kFixedBytesV11;
    if (bytes < fixed || bytes > fixed + 24) return std::nullopt;
    uint64_t s = 0; for (int i = 0; i < 8; ++i) s |= uint64_t(u8(2 + i)) << (8 * i);
    p.seed = s;
    p.mapType = u8(10);
    p.widthCells = u16(11); p.heightCells = u16(13);
    p.players = u8(15);
    p.treeDensity = u8(16);
    p.rockDensity = u8(17);
    p.metalDensity = u8(18);
    p.waterDensity = u8(19);
    p.reliefDensity = u8(20);
    if (p.formatVer == 10) {
        for (size_t i = 0; i < 5; ++i) p.v10tail[i] = u8(21 + i);
        p.shoreline = 128; p.islands = 0;   // what a version-10 map is: no bias, no islands
    } else {
        p.shoreline = u8(21);
        p.islands = u8(22);
    }
    p.name = raw.substr(fixed);
    return sanitize(p);
}
}  // namespace

Params decodeMapId(const std::string& id) {
    if (auto p = tryDecode(id)) return *p;
    return sanitize(Params{});
}

Params parseMapId(const std::string& id) {
    if (auto p = tryDecode(id)) return *p;
    throw std::runtime_error("unknown random-map recipe (this build makes version " +
                             std::to_string(Params{}.formatVer) + " and reads 11 and 10); generate a new map");
}

std::string friendlyLabel(const Params& pin) {
    Params p = sanitize(pin);
    if (!p.name.empty()) return p.name;
    static const char* kNames[kMapTypes] = {"Green", "Mars", "Archipelago", "Metal", "Moon", "Lava"};
    int u = p.widthCells / 32, v = p.heightCells / 32;
    // ASCII only: the lobby draws this with the 5x7 block font, which has no glyph
    // for a middot and would render each byte of one as a blank.
    return "Random " + std::to_string(u) + "x" + std::to_string(v) + " " +
           std::to_string(int(p.players)) + "P " + kNames[p.mapType];
}

}  // namespace ta::mapgen
