// mapgen_test [<install-dir>]: the random-map generator (tnt/mapgen.cpp, mapgen_ta.cpp).
//
// Asset-free: the "~gen1~" recipe round-trips every field in version 12 (SHORELINE and
// ISLANDS included); version-11 and version-10 ids still parse, as their versions, and
// encode back to themselves; sanitize clamps; a malformed or other-version id is refused by parseMapId
// (decodeMapId gives defaults); the worlds' slider table (which sliders a world has,
// their names and level words, the sea a world starts with); friendlyLabel reads
// "Random WxH NP <World>"; and generate refuses data without TA terrain sections.
// With an install: every world builds; the map's size matches the params; the starts
// are in bounds and distinct; metal features are placed; equal seeds give identical
// maps and different seeds different ones; every slider a world shows changes its map
// the way its name says (and one it does not show changes nothing); a version-10
// recipe ignores SHORELINE and ISLANDS; ISLANDS is graded on the default 8 x 8 map for
// four; a Lava map's starts are joined over the ground; and version-11 ids build the
// maps that build made (pinned hashes).
#include "tnt/mapgen.h"
#include "hpi/hpi.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool value, const std::string& message) {
    if (!value) { ++failures; std::printf("FAIL: %s\n", message.c_str()); }
}

uint64_t hash(const ta::mapgen::Result& r) {
    uint64_t h = 1469598103934665603ULL;
    const auto mix = [&](uint64_t n) { for (int i = 0; i < 8; ++i) { h ^= (n >> (i * 8)) & 255; h *= 1099511628211ULL; } };
    const auto& m = r.map;
    mix(uint64_t(m.width)); mix(uint64_t(m.height)); mix(uint64_t(m.seaLevel));
    for (auto n : m.heights) mix(n);
    for (auto n : m.features) mix(n);
    for (auto n : m.tileIndex) mix(n);
    for (auto n : m.tileGfx) mix(n);
    for (const auto& s : m.featureNames) { for (unsigned char c : s) mix(c); mix(0); }
    for (auto [x, z] : r.starts) { mix(uint64_t(x)); mix(uint64_t(z)); }
    return h;
}

void recipes() {
    using namespace ta::mapgen;
    Params p;
    p.seed = 0x0123456789abcdefULL; p.name = "Test Map"; p.mapType = Moon;
    p.widthCells = 12 * 32; p.heightCells = 20 * 32; p.players = 5;
    p.treeDensity = 1; p.rockDensity = 2; p.metalDensity = 3; p.waterDensity = 4;
    p.reliefDensity = 6; p.shoreline = 7; p.islands = 8;
    const std::string id = encodeMapId(p);
    check(isGeneratedMapId(id), "an encoded id is a generated-map id");
    check(!isGeneratedMapId("Ashap Plateau"), "a map name is not a generated-map id");
    const Params q = parseMapId(id);
    check(q.seed == p.seed && q.name == p.name && q.mapType == p.mapType && q.widthCells == p.widthCells &&
          q.heightCells == p.heightCells && q.players == p.players && q.treeDensity == 1 && q.rockDensity == 2 &&
          q.metalDensity == 3 && q.waterDensity == 4 && q.reliefDensity == 6 && q.shoreline == 7 && q.islands == 8 &&
          q.formatVer == 12,
          "encode/decode round-trips every recipe field");
    check(encodeMapId(q) == id, "a decoded recipe re-encodes to the same id");
    check(id.rfind("~gen1~0c00", 0) == 0 && id.size() == 6 + 2 * (23 + p.name.size()),
          "this build writes version 12: 23 fixed bytes and the name");
    // Version-11 ids (the build before this one) parse as version 11, and encode back.
    for (const std::string old : {"~gen1~0b000300000000000000050001000104806080c88000ff",
                                  "~gen1~0b00090000000000000000000200020480608080808080"}) {
        try {
            const Params o = parseMapId(old);
            check(o.formatVer == 11 && encodeMapId(o) == old, "a version-11 id decodes as version 11 and encodes back: " + old);
        } catch (const std::exception&) { check(false, "an existing version-11 id parses: " + old); }
    }
    // Version-10 ids (older builds wrote them into saved rooms, settings and map recipes)
    // still parse, as version 10 -- no SHORELINE bias, no ISLANDS -- and encode back to
    // themselves, their five unread bytes included.
    for (const std::string old : {"~gen1~0a00f0a981b8b476a2cb010008000808ffffff67ff03000000004a616e6b204d617a65207631",
                                  "~gen1~0a00010000000000000003000800080200ffff00390000603040"}) {
        try {
            const Params o = parseMapId(old);
            check(o.formatVer == 10 && o.shoreline == 128 && o.islands == 0, "a version-10 id decodes as version 10: " + old);
            check(encodeMapId(o) == old, "a version-10 id encodes back to itself: " + old);
        } catch (const std::exception&) { check(false, "an existing version-10 id parses: " + old); }
    }
    const Params o = parseMapId("~gen1~0a00010000000000000003000800080200ffff00390000603040");
    check(o.seed == 1 && o.mapType == Metal && o.widthCells == 2048 && o.players == 2 && o.treeDensity == 0 &&
          o.rockDensity == 255 && o.metalDensity == 255 && o.waterDensity == 0 && o.reliefDensity == 0x39,
          "a version-10 id's fields are where they were");
    // Each version has its own fixed length: an id a byte short of it is malformed.
    for (const char* cut : {"~gen1~0a00010000000000000003000800080200ffff0039000060",   // version 10, 25 bytes
                            "~gen1~0b00010000000000000003000800080200ffff003980"}) {    // version 11, 22 bytes
        bool refusedShort = false;
        try { (void)parseMapId(cut); } catch (const std::runtime_error&) { refusedShort = true; }
        check(refusedShort, std::string("an id short of its version's fields is refused: ") + cut);
    }
    check(parseMapId("~gen1~0b00010000000000000003000800080200ffff00398000").formatVer == 11,
          "a version-11 id of exactly its 23 fixed bytes parses");
    Params stale; stale.formatVer = 9;
    check(sanitize(stale).formatVer == 12, "sanitize makes an unknown recipe version this build's");
    stale.formatVer = 10;
    check(sanitize(stale).formatVer == 10, "sanitize keeps version 10");
    stale.formatVer = 11;
    check(sanitize(stale).formatVer == 11, "sanitize keeps version 11");

    bool refused = false;
    try { (void)parseMapId("~gen1~09000100000000000000038001800108ffffffffff0004"); }
    catch (const std::runtime_error&) { refused = true; }
    check(refused, "parseMapId refuses another recipe version");
    refused = false;
    try { (void)parseMapId("~gen1~zz"); } catch (const std::runtime_error&) { refused = true; }
    check(refused, "parseMapId refuses a malformed id");
    const Params d = decodeMapId("~gen1~zz");
    check(d.mapType == Green && d.players == 2, "decodeMapId gives defaults for a malformed id");

    Params wild;
    wild.mapType = 200; wild.widthCells = 5; wild.heightCells = 9000; wild.players = 1;
    wild.name = "  ab/c\\d<e>  ";
    const Params s = sanitize(wild);
    check(s.mapType == Green && s.widthCells == 8 * 32 && s.heightCells == 64 * 32 && s.players == 2,
          "sanitize clamps the world, the sides and the players");
    check(s.name == "abcde", "sanitize keeps only safe name characters, trimmed");
    Params many; many.players = 12;
    check(sanitize(many).players == ta::mapgen::kMaxPlayers, "sanitize caps the players at kMaxPlayers (10)");

    Params label; label.widthCells = label.heightCells = 8 * 32; label.players = 4; label.mapType = Green;
    check(friendlyLabel(label) == "Random 8x8 4P Green", "friendlyLabel reads \"Random 8x8 4P Green\": " + friendlyLabel(label));
    label.mapType = Lava; label.widthCells = 16 * 32; label.players = 2;
    check(friendlyLabel(label) == "Random 16x8 2P Lava", "friendlyLabel names the world: " + friendlyLabel(label));
    label.name = "Named";
    check(friendlyLabel(label) == "Named", "a named recipe is labelled by its name");
    check(std::string(worldTitle(Archipelago)) == "ARCHIPELAGO" && std::string(worldKey(Metal)) == "metal",
          "world titles and keys are TA's");

    // The worlds' sliders: what each world has, under its own names.
    const auto has = [](uint8_t world) {
        std::string list;
        for (const Slider sl : kSliderOrder)
            if (worldHas(world, sl)) list += std::string(list.empty() ? "" : " ") + sliderLabel(world, sl);
        return list;
    };
    check(has(Green) == "HILLS WATER SHORELINE ISLANDS METAL TREES ROCKS", "Green's sliders: " + has(Green));
    check(has(Mars) == "HILLS WATER SHORELINE ISLANDS METAL ROCKS", "Mars's sliders: " + has(Mars));
    check(has(Archipelago) == "HILLS WATER SHORELINE ISLANDS METAL TREES", "Archipelago's sliders: " + has(Archipelago));
    check(has(Metal) == "WATER SHORELINE ISLANDS SCRAP", "Metal's sliders: " + has(Metal));
    check(has(Moon) == "HILLS METAL ROCKS", "the Moon's sliders: " + has(Moon));
    check(has(Lava) == "HILLS LAVA SHORELINE METAL ROCKS", "Lava's sliders: " + has(Lava));
    check(worldHas(Lava, Slider::Islands, 11) && !worldHas(Lava, Slider::Islands, 12),
          "Lava had ISLANDS until version 12 (its sea is blocked: an island there is unreachable)");
    Params oldLava; oldLava.mapType = Lava; oldLava.waterDensity = 100; oldLava.formatVer = 11;
    check(sliderActive(oldLava, Slider::Islands), "a version-11 Lava recipe still reads its ISLANDS");
    oldLava.formatVer = 12;
    check(!sliderActive(oldLava, Slider::Islands), "a version-12 Lava recipe has none");
    check(std::string(sliderLevel(Slider::Trees, 0)) == "NONE" && std::string(sliderLevel(Slider::Trees, 85)) == "LOW" &&
          std::string(sliderLevel(Slider::Trees, 170)) == "MED" && std::string(sliderLevel(Slider::Trees, 255)) == "HIGH",
          "a slider's level words");
    check(std::string(sliderLevel(Slider::Metal, 0)) == "LOW", "METAL at 0 is LOW, not NONE: deposits are always placed");
    check(std::string(sliderLevel(Slider::Shoreline, 0)) == "LAKES" && std::string(sliderLevel(Slider::Shoreline, 128)) == "MIXED" &&
          std::string(sliderLevel(Slider::Shoreline, 255)) == "COAST", "SHORELINE reads LAKES / MIXED / COAST");
    Params dry;   // Green, no sea
    check(!sliderActive(dry, Slider::Shoreline) && !sliderActive(dry, Slider::Islands) && sliderActive(dry, Slider::Water) &&
          sliderActive(dry, Slider::Hills), "SHORELINE and ISLANDS are off while WATER is 0");
    dry.waterDensity = 1;
    check(sliderActive(dry, Slider::Shoreline) && sliderActive(dry, Slider::Islands), "any WATER turns them on");
    dry.mapType = Moon;
    check(!sliderActive(dry, Slider::Water) && !sliderActive(dry, Slider::Shoreline), "the Moon has no sea sliders");
    for (const Slider sl : kSliderOrder) {
        Params v; sliderValue(v, sl) = 77;
        check(sliderValue(static_cast<const Params&>(v), sl) == 77, "sliderValue reads what it wrote");
    }
    // A world change brings the new world's own sea, unless the player set one.
    Params cycle;
    changeWorld(cycle, Archipelago);
    check(cycle.mapType == Archipelago && cycle.waterDensity == 200 && cycle.shoreline == 128 && cycle.islands == 160,
          "Archipelago starts mostly sea, with islands");
    changeWorld(cycle, Mars);
    check(cycle.mapType == Mars && cycle.waterDensity == 0 && cycle.islands == 0, "leaving it untouched goes back to dry");
    cycle.waterDensity = 90;
    changeWorld(cycle, Archipelago);
    check(cycle.waterDensity == 90 && cycle.islands == 0, "a sea the player set is kept across worlds");

    ta::hpi::Vfs empty;
    bool threw = false;
    try { (void)generate(Params{}, empty); }
    catch (const std::runtime_error& e) { threw = std::string(e.what()).find("sections") != std::string::npos; }
    check(threw, "generate refuses data with no TA terrain sections, saying why");

    // A section with no tiles (a v3 .sct of one block whose tile count is 0) loads,
    // but the generator may not read its ground from an empty tile array: it is
    // passed over, here leaving every world without sections.
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
        ("ta-mapgen-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        std::vector<uint8_t> sct;
        for (uint32_t v : {3u, 0u, 0u, 28u, 1u, 1u, 28u})   // version, -, tiles, tile offset, w, h, data offset
            for (int i = 0; i < 4; ++i) sct.push_back(uint8_t(v >> (8 * i)));
        sct.resize(sct.size() + 2 + 16, 0);                 // one tile index, four cells of four bytes
        for (const char* world : {"greenworld", "mars", "archipelago", "metal", "moon", "lava"}) {
            fs::create_directories(root / "sections" / world);
            std::ofstream f(root / "sections" / world / "empty.sct", std::ios::binary);
            f.write(reinterpret_cast<const char*>(sct.data()), std::streamsize(sct.size()));
        }
        {
            ta::hpi::Vfs vfs;
            vfs.addLayer(ta::hpi::MountSet(root));
            check(taSectionsAvailable(vfs), "the tile-less section is in the data");
            for (uint8_t world = 0; world < 6; ++world) {
                Params p; p.mapType = world;
                bool refused = false;
                try { (void)generate(p, vfs); } catch (const std::exception&) { refused = true; }
                check(refused, "a world whose only section has no tiles builds no map (and reads no tile)");
            }
        }
    } catch (const std::exception& e) { check(false, std::string("tile-less section fixture: ") + e.what()); }
    std::error_code ec;
    fs::remove_all(root, ec);
}

// What the sliders are for, measured on a map.
struct Measure { size_t sea = 0, edgeSea = 0, masses = 0, features = 0; uint64_t stray = 0; };
Measure measure(const ta::mapgen::Result& r) {
    const auto& m = r.map;
    const int w = m.width, h = m.height;
    Measure out;
    const auto sea = [&](int x, int z) { return m.seaLevel > 0 && m.heights[size_t(z) * w + x] <= m.seaLevel; };
    size_t counts[256] = {};
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x) {
            const bool s = sea(x, z);
            out.sea += s;
            out.edgeSea += s && (x == 0 || z == 0 || x == w - 1 || z == h - 1);
            if (!s) ++counts[m.heights[size_t(z) * w + x]];
        }
    // The land's commonest height, and how far the land strays from it in all.
    int mode = 0;
    for (int v = 1; v < 256; ++v) if (counts[v] > counts[mode]) mode = v;
    for (int v = 0; v < 256; ++v) out.stray += uint64_t(v > mode ? v - mode : mode - v) * counts[v];
    // Land masses of a section's worth (256 cells) or more, 4-connected.
    std::vector<uint8_t> seen(size_t(w) * h, 0);
    std::vector<int> stack;
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x) {
            if (sea(x, z) || seen[size_t(z) * w + x]) continue;
            size_t n = 0;
            stack.push_back(z * w + x); seen[size_t(z) * w + x] = 1;
            while (!stack.empty()) {
                const int at = stack.back(); stack.pop_back(); ++n;
                const int cx = at % w, cz = at / w;
                const int nb[4][2] = {{cx - 1, cz}, {cx + 1, cz}, {cx, cz - 1}, {cx, cz + 1}};
                for (const auto& q : nb) {
                    if (q[0] < 0 || q[1] < 0 || q[0] >= w || q[1] >= h || sea(q[0], q[1]) || seen[size_t(q[1]) * w + q[0]]) continue;
                    seen[size_t(q[1]) * w + q[0]] = 1; stack.push_back(q[1] * w + q[0]);
                }
            }
            out.masses += n >= 256;
        }
    for (auto f : m.features) out.features += f != 0xFFFF;
    return out;
}

// Every slider a world shows changes its map, the way its name says; one it does not
// show changes nothing (so no menu offers a dead slider, or hides a live one). On a
// 16 x 16 section map for two, with a sea for SHORELINE and ISLANDS to shape.
void sliders(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    for (uint8_t world = 0; world < kMapTypes; ++world) {
        for (const Slider sl : kSliderOrder) {
            const std::string tag = std::string(worldTitle(world)) + " " + sliderLabel(Green, sl) + ": ";
            Params p;
            p.mapType = world; p.seed = 7; p.players = 2; p.widthCells = p.heightCells = 16 * 32;
            p.waterDensity = 200;
            Params lo = p, hi = p;
            sliderValue(lo, sl) = 0; sliderValue(hi, sl) = 255;
            Result a, b;
            try { a = generate(lo, vfs); b = generate(hi, vfs); }
            catch (const std::exception& e) { check(false, tag + "generate threw: " + e.what()); continue; }
            const bool differ = hash(a) != hash(b);
            check(differ == worldHas(world, sl), tag + (differ ? "changes the map of a world that does not show it"
                                                               : "is shown but changes nothing"));
            if (!differ || !worldHas(world, sl)) continue;
            const Measure x = measure(a), y = measure(b);
            switch (sl) {
                case Slider::Hills: check(y.stray > x.stray, tag + "more relief at the top"); break;
                case Slider::Water: check(x.sea == 0 && y.sea > 0, tag + "none is dry, the top has a sea"); break;
                case Slider::Shoreline: check(y.edgeSea > x.edgeSea, tag + "more of the map edge is sea at COAST than at LAKES"); break;
                case Slider::Islands: check(y.masses > x.masses, tag + "more separate land masses at the top"); break;
                default: check(y.features > x.features, tag + "more features at the top"); break;
            }
            std::printf("%ssea %zu -> %zu, edge sea %zu -> %zu, land masses %zu -> %zu, relief %llu -> %llu, features %zu -> %zu\n",
                        tag.c_str(), x.sea, y.sea, x.edgeSea, y.edgeSea, x.masses, y.masses,
                        static_cast<unsigned long long>(x.stray), static_cast<unsigned long long>(y.stray), x.features, y.features);
        }
    }
}

// ISLANDS on the map every UI starts from (8 x 8 sections, four players): each world
// that shows it makes more separate land masses at the top than at none, and NONE,
// MED and HIGH are three maps (version 11 made one map of every setting above 0 there).
void islandsGraded(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    for (uint8_t world = 0; world < kMapTypes; ++world) {
        if (!worldHas(world, Slider::Islands)) continue;
        for (const uint64_t seed : {3ULL, 9ULL}) {
            const std::string tag = std::string(worldTitle(world)) + " 8x8 seed " + std::to_string(seed) + " ISLANDS: ";
            Params p; p.mapType = world; p.seed = seed; p.waterDensity = 128;
            Params mid = p, top = p;
            mid.islands = 128; top.islands = 255;
            try {
                const Result a = generate(p, vfs), b = generate(mid, vfs), c = generate(top, vfs);
                check(hash(a) != hash(b) && hash(b) != hash(c), tag + "NONE, MED and HIGH are three maps");
                const Measure x = measure(a), z = measure(c);
                check(z.masses > x.masses, tag + "more separate land masses at HIGH");
                std::printf("%sland masses %zu -> %zu -> %zu\n", tag.c_str(), x.masses, measure(b).masses, z.masses);
            } catch (const std::exception& e) { check(false, tag + "generate threw: " + e.what()); }
        }
    }
}

// Lava's sea is blocked (TotalA.exe 0x48359a, docs/retail-pathfinding.md 1.7), so a
// version-12 Lava map keeps every start on the first start's ground: within three cells
// of each start is a cell over the lava that the first start's land reaches.
void lavaJoined(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    for (const int size : {8, 16})
        for (const int water : {128, 255})
            for (const int shore : {0, 255})
                for (const uint64_t seed : {3ULL, 9ULL}) {
                    Params p; p.mapType = Lava; p.seed = seed; p.waterDensity = uint8_t(water); p.shoreline = uint8_t(shore);
                    p.reliefDensity = 200; p.widthCells = p.heightCells = uint16_t(size * 32);
                    const std::string tag = "Lava " + std::to_string(size) + "x" + std::to_string(size) + " LAVA " +
                                            std::to_string(water) + " SHORELINE " + std::to_string(shore) + " seed " +
                                            std::to_string(seed) + ": ";
                    Result r;
                    try { r = generate(p, vfs); } catch (const std::exception& e) { check(false, tag + e.what()); continue; }
                    const auto& m = r.map;
                    const int w = m.width, h = m.height;
                    const auto land = [&](int x, int z) { return m.heights[size_t(z) * w + x] > m.seaLevel; };
                    std::vector<uint8_t> seen(size_t(w) * h, 0);
                    const auto near = [&](std::pair<int, int> s, bool mark) {
                        for (int z = std::max(0, s.second - 3); z <= std::min(h - 1, s.second + 3); ++z)
                            for (int x = std::max(0, s.first - 3); x <= std::min(w - 1, s.first + 3); ++x)
                                if (land(x, z) && (mark || seen[size_t(z) * w + x])) return z * w + x;
                        return -1;
                    };
                    const int first = near(r.starts[0], true);
                    check(first >= 0, tag + "the first start is on land");
                    if (first < 0) continue;
                    std::vector<int> stack{first};
                    seen[size_t(first)] = 1;
                    while (!stack.empty()) {
                        const int at = stack.back(); stack.pop_back();
                        const int cx = at % w, cz = at / w;
                        const int nb[4][2] = {{cx - 1, cz}, {cx + 1, cz}, {cx, cz - 1}, {cx, cz + 1}};
                        for (const auto& q : nb)
                            if (q[0] >= 0 && q[1] >= 0 && q[0] < w && q[1] < h && land(q[0], q[1]) && !seen[size_t(q[1]) * w + q[0]]) {
                                seen[size_t(q[1]) * w + q[0]] = 1; stack.push_back(q[1] * w + q[0]);
                            }
                    }
                    bool joined = true;
                    for (const auto& s : r.starts) joined = joined && near(s, false) >= 0;
                    check(joined, tag + "every start is on the first start's ground");
                    check(measure(r).sea > 0, tag + "the map keeps some lava");
                }
}

// Version-11 ids build the maps the version-11 build made (hashes taken from it).
void version11(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    const struct { const char* id; uint64_t hash; } pins[] = {
        {"~gen1~0b000300000000000000050001000104806080c88000ff", 0xa7110d6b716f86fcULL},   // Lava, LAVA 200, ISLANDS 255
        {"~gen1~0b00090000000000000000000200020480608080808080", 0x80609263dddd826dULL},   // Green 16x16, WATER 128, ISLANDS 128
    };
    for (const auto& pin : pins) {
        try { check(hash(generate(parseMapId(pin.id), vfs)) == pin.hash, std::string("a version-11 id builds its map: ") + pin.id); }
        catch (const std::exception& e) { check(false, std::string("version-11 id threw: ") + e.what()); }
    }
}

void generated(const char* install) {
    using namespace ta::mapgen;
    const auto vfs = ta::hpi::mountRetailRoot(install);
    check(taSectionsAvailable(vfs), "the install has TA terrain sections");
    check(!assetPaths(vfs).empty(), "the generator's assets are listed for the data hash");
    for (uint8_t world = 0; world < kMapTypes; ++world) {
        const std::string tag = std::string(worldTitle(world)) + ": ";
        Params p;
        p.mapType = world; p.seed = 1000 + world; p.players = uint8_t(2 + world);
        p.widthCells = 12 * 32; p.heightCells = 8 * 32;
        Result r;
        try { r = generate(p, vfs); }
        catch (const std::exception& e) { check(false, tag + "generate threw: " + e.what()); continue; }
        const auto& m = r.map;
        check(m.width == p.widthCells && m.height == p.heightCells, tag + "map size matches the params");
        check(m.blocksX == m.width / 2 && m.blocksY == m.height / 2, tag + "block grid matches the cell grid");
        check(m.heights.size() == size_t(m.width) * m.height && m.features.size() == m.heights.size() &&
              m.tileIndex.size() == size_t(m.blocksX) * m.blocksY, tag + "planes are sized to the map");
        check(m.tileCount > 0 && m.tileGfx.size() == size_t(m.tileCount) * 1024, tag + "the map carries its tiles");
        bool tilesOk = true;
        for (auto t : m.tileIndex) tilesOk = tilesOk && t < m.tileCount;
        check(tilesOk, tag + "every block names one of the map's tiles");
        check(r.starts.size() == p.players, tag + "one start per player");
        std::set<std::pair<int, int>> distinct;
        for (auto [x, z] : r.starts) {
            check(x >= 0 && z >= 0 && x < m.width && z < m.height, tag + "start in bounds");
            distinct.insert({x, z});
        }
        check(distinct.size() == r.starts.size(), tag + "starts are distinct");
        int placed = 0;
        for (auto f : m.features) if (f != 0xFFFF) { ++placed; check(f < m.featureNames.size(), tag + "feature index names a feature"); }
        // Every world gets its metal: deposits, or on Metal (which ships no indestructible
        // ore feature) its reclaimable towers and pipes.
        check(placed > 0 && !m.featureNames.empty(), tag + "metal features are placed");
        std::printf("%s%dx%d cells, %d tiles, %d features, %zu starts\n", tag.c_str(), m.width, m.height, m.tileCount, placed,
                    r.starts.size());

        const uint64_t first = hash(r);
        check(first == hash(generate(p, vfs)), tag + "equal seeds build identical maps");
        check(first == hash(generate(parseMapId(encodeMapId(p)), vfs)), tag + "the encoded id builds the same map");
        Params other = p; other.seed += 1;
        check(first != hash(generate(other, vfs)), tag + "another seed builds another map");
        // The same recipe as an older build's version 10 is its own map, also through its id.
        Params v10 = p; v10.formatVer = 10; v10.waterDensity = 200;
        const uint64_t old = hash(generate(v10, vfs));
        check(old == hash(generate(parseMapId(encodeMapId(v10)), vfs)), tag + "a version-10 id builds the version-10 map");
        Params shaped = v10; shaped.shoreline = 0; shaped.islands = 255;
        check(old == hash(generate(shaped, vfs)), tag + "version 10 has no SHORELINE or ISLANDS");
    }
    sliders(vfs);
    islandsGraded(vfs);
    lavaJoined(vfs);
    version11(vfs);
    // The largest size and most players still build.
    Params big; big.widthCells = big.heightCells = 64 * 32; big.players = 8; big.mapType = Green;
    try {
        const auto r = generate(big, vfs);
        check(r.map.width == 64 * 32 && r.starts.size() == 8, "a 64x64 8-player map builds");
    } catch (const std::exception& e) { check(false, std::string("64x64 generate threw: ") + e.what()); }
}
}  // namespace

int main(int argc, char** argv) {
    try {
        recipes();
        if (argc > 1) generated(argv[1]);
    } catch (const std::exception& e) {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    if (failures) { std::printf("mapgen: %d failure(s)\n", failures); return 1; }
    std::printf("PASS: mapgen%s\n", argc > 1 ? " (TA data)" : "");
    return 0;
}
