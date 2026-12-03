// mapgen_test [<install-dir>]: the random-map generator (tnt/mapgen.cpp, mapgen_ta.cpp).
//
// Asset-free: the "~gen1~" recipe round-trips every field in version 17 (SHORELINE and
// ISLANDS included, and every world); version-16, -15, -14, -13, -12, -11 and -10 ids still parse, as
// their versions, and encode back to themselves (a -12 or older one naming a world past
// Lava is Green);
// sanitize clamps; a malformed or other-version id is refused by parseMapId
// (decodeMapId gives defaults); the worlds' slider table (which sliders a world has,
// their names and level words, the sea a world starts with); friendlyLabel reads
// "Random WxH NP <World>"; and generate refuses data without TA terrain sections.
// With an install: every world builds; the map's size matches the params; the starts
// are in bounds and distinct; metal features are placed; equal seeds give identical
// maps and different seeds different ones; every slider a world shows changes its map
// the way its name says (and one it does not show changes nothing); a version-10
// recipe ignores SHORELINE and ISLANDS; ISLANDS is graded on the default 8 x 8 map for
// four; a Lava or Slate map's starts are joined over the ground; version-10 to -17 ids
// build the maps those builds made (pinned hashes), a version-13 to -17 id of a
// section world its version-12 map, a version-14 id of a harvested world but Urban its
// version-13 map and a version-15 or -16 id of a harvested world a map of its own (its
// pieces laid to hide their joins); the harvested worlds (pieces cut from the install's own maps) give
// every start ground it can reach, ore deposits and building room, within the tile
// budget, the same map again after their cache is dropped; and every harvested world
// builds at many seeds (Lush's at 120: its donors' tiles once passed 16 bits); a
// version-17 map of a harvested world carries its pieces' own features (Urban's lamp
// posts, cars and buildings, Lush's foliage, Water World's anemones and corals),
// footprints apart, TREES and SPIRES still governing theirs.
#include "tnt/mapgen.h"
#include "hpi/hpi.h"
#include "tdf/tdf.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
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
          q.formatVer == 17,
          "encode/decode round-trips every recipe field");
    check(encodeMapId(q) == id, "a decoded recipe re-encodes to the same id");
    check(id.rfind("~gen1~1100", 0) == 0 && id.size() == 6 + 2 * (23 + p.name.size()),
          "this build writes version 17: 23 fixed bytes and the name");
    // Every world round-trips in version 17, the harvested ones included.
    for (uint8_t world = 0; world < kMapTypes; ++world) {
        Params w; w.mapType = world; w.seed = 77 + world;
        const Params back = parseMapId(encodeMapId(w));
        check(back.mapType == world && back.formatVer == 17 && encodeMapId(back) == encodeMapId(w),
              std::string("a version-17 recipe of ") + worldTitle(world) + " round-trips");
    }
    // A version-16 id (the build before this one) parses as version 16, and encodes back.
    {
        const std::string v16 = "~gen1~100003000000000000000c000100010480608000808000";
        try {
            const Params o = parseMapId(v16);
            check(o.formatVer == 16 && o.mapType == Urban && encodeMapId(o) == v16, "a version-16 id decodes as version 16 and encodes back");
        } catch (const std::exception&) { check(false, "a version-16 id parses"); }
    }
    // A version-15 id parses as version 15, and encodes back.
    {
        const std::string v15 = "~gen1~0f0003000000000000000c000100010480608000808000";
        try {
            const Params o = parseMapId(v15);
            check(o.formatVer == 15 && o.mapType == Urban && encodeMapId(o) == v15, "a version-15 id decodes as version 15 and encodes back");
        } catch (const std::exception&) { check(false, "a version-15 id parses"); }
    }
    // A version-14 id (the build before this one) parses as version 14, and encodes back.
    {
        const std::string v14 = "~gen1~0e0007000000000000000a000100010480608080808040";
        try {
            const Params o = parseMapId(v14);
            check(o.formatVer == 14 && o.mapType == Lush && encodeMapId(o) == v14, "a version-14 id decodes as version 14 and encodes back");
        } catch (const std::exception&) { check(false, "a version-14 id parses"); }
    }
    // A version-13 id parses as version 13, and encodes back.
    {
        const std::string v13 = "~gen1~0d0003000000000000000c000100010480608000808000";
        try {
            const Params o = parseMapId(v13);
            check(o.formatVer == 13 && o.mapType == Urban && encodeMapId(o) == v13, "a version-13 id decodes as version 13 and encodes back");
        } catch (const std::exception&) { check(false, "a version-13 id parses"); }
    }
    // Version 12 had no world past Lava: a hand-made version-12 (or -11) id naming one
    // is Green, as those builds made it.
    for (const char* past : {"~gen1~0c000100000000000000078001000102806080c8808000",
                             "~gen1~0b000100000000000000078001000102806080c8808000"}) {
        try { check(parseMapId(past).mapType == Green, std::string("an older id naming world 7 is Green: ") + past); }
        catch (const std::exception&) { check(false, std::string("an older id naming world 7 parses: ") + past); }
    }
    // A version-12 id still parses as version 12, and encodes back.
    {
        const std::string v12 = "~gen1~0c000100000000000000038001000102806080c8808000";
        try {
            const Params o = parseMapId(v12);
            check(o.formatVer == 12 && o.mapType == Metal && encodeMapId(o) == v12, "a version-12 id decodes as version 12 and encodes back");
        } catch (const std::exception&) { check(false, "a version-12 id parses"); }
    }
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
    check(sanitize(stale).formatVer == 17, "sanitize makes an unknown recipe version this build's");
    stale.formatVer = 18;
    check(sanitize(stale).formatVer == 17, "sanitize makes a later recipe version this build's");
    stale.formatVer = 16;
    check(sanitize(stale).formatVer == 16, "sanitize keeps version 16");
    stale.formatVer = 15;
    check(sanitize(stale).formatVer == 15, "sanitize keeps version 15");
    stale.formatVer = 14;
    check(sanitize(stale).formatVer == 14, "sanitize keeps version 14");
    stale.formatVer = 13;
    check(sanitize(stale).formatVer == 13, "sanitize keeps version 13");
    stale.formatVer = 12;
    check(sanitize(stale).formatVer == 12, "sanitize keeps version 12");
    stale.mapType = Ice;
    check(sanitize(stale).mapType == Green, "a version-12 recipe has no Ice: it is Green");
    changeWorld(stale, Ice);
    check(stale.formatVer == 17 && stale.mapType == Ice, "moving an older recipe to a harvested world makes it this build's");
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
    label.name.clear(); label.mapType = WaterWorld;
    check(friendlyLabel(label) == "Random 16x8 2P Water World", "friendlyLabel names a harvested world: " + friendlyLabel(label));
    label.mapType = WetDesert;
    check(friendlyLabel(label) == "Random 16x8 2P Wet Desert", "friendlyLabel: " + friendlyLabel(label));
    check(std::string(worldTitle(WaterWorld)) == "WATER WORLD" && std::string(worldTitle(Acid)) == "ACID" &&
          std::string(worldKey(WetDesert)) == "wetdesert" && std::string(worldKey(WaterWorld)) == "water",
          "the harvested worlds' titles and keys (keys as tnt::taSectionFolder names them)");
    check(lavaWorld(Slate) && !lavaWorld(Acid), "Slate is a lava world (its shipped maps say lavaworld=1), Acid is not");
    check(climate(Green).tidal < 0 && climate(Green).windMin == 100 && climate(Green).windMax == 2000 &&
          climate(Acid).waterDamage == 10 && climate(Slate).windMin == 2500 && climate(Desert).tidal == 0,
          "the worlds' weather");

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
    check(has(Acid) == "HILLS ACID SHORELINE ISLANDS METAL PLANTS", "Acid's sliders: " + has(Acid));
    check(has(Crystal) == "HILLS WATER SHORELINE ISLANDS METAL SPIRES", "Crystal's sliders: " + has(Crystal));
    check(has(Desert) == "HILLS METAL RUINS ROCKS", "Desert's sliders: " + has(Desert));
    check(has(Ice) == "HILLS WATER SHORELINE ISLANDS METAL ICE", "Ice's sliders: " + has(Ice));
    check(has(Lush) == "HILLS WATER SHORELINE ISLANDS METAL TREES ROCKS", "Lush's sliders: " + has(Lush));
    check(has(Slate) == "HILLS CHASMS SHORELINE METAL ROCKS", "Slate's sliders: " + has(Slate));
    check(has(Urban) == "CITY METAL TREES", "Urban's sliders: " + has(Urban));
    check(has(WaterWorld) == "ISLANDS METAL CORAL", "Water World's sliders: " + has(WaterWorld));
    check(has(WetDesert) == "HILLS WATER SHORELINE ISLANDS METAL ROCKS", "Wet Desert's sliders: " + has(WetDesert));
    check(!worldHas(Ice, Slider::Water, 12), "a version-12 recipe has no harvested world's sliders");
    Params sea; sea.mapType = WaterWorld; sea.waterDensity = 0;
    check(sliderActive(sea, Slider::Islands) && !sliderActive(sea, Slider::Water) && !sliderActive(sea, Slider::Shoreline),
          "Water World's ISLANDS is live without a WATER slider (all its map is sea)");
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
                // Urban's CITY lays city blocks, not relief, and Desert's hilly pieces are
                // dunes a few steps high (its mesas stand on cliffs no window keeps): each
                // changes the map (above).
                case Slider::Hills: check(world == Urban || world == Desert || y.stray > x.stray, tag + "more relief at the top"); break;
                case Slider::Water: check(x.sea == 0 && y.sea > 0, tag + "none is dry, the top has a sea"); break;
                case Slider::Shoreline: check(y.edgeSea > x.edgeSea, tag + "more of the map edge is sea at COAST than at LAKES"); break;
                // Water World's islands are reefs, under a section's worth of land each:
                // its ISLANDS takes sea.
                case Slider::Islands:
                    if (world == WaterWorld) check(y.sea < x.sea, tag + "less sea at the top");
                    else check(y.masses > x.masses, tag + "more separate land masses at the top");
                    break;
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
                // Acid makes its islands as lakes with an island in them (it has no corner
                // coasts for an islet): an 8 x 8 map for four may have room for one only.
                check(hash(a) != hash(b) && (hash(b) != hash(c) || world == Acid), tag + "NONE, MED and HIGH are three maps");
                const Measure x = measure(a), z = measure(c);
                if (world == WaterWorld) check(z.sea < x.sea, tag + "less sea (more reefs) at HIGH");
                else check(z.masses > x.masses, tag + "more separate land masses at HIGH");
                std::printf("%sland masses %zu -> %zu -> %zu\n", tag.c_str(), x.masses, measure(b).masses, z.masses);
            } catch (const std::exception& e) { check(false, tag + "generate threw: " + e.what()); }
        }
    }
}

// Lava's sea is blocked (TotalA.exe 0x48359a, docs/retail-pathfinding.md 1.7), so a
// version-12 Lava map keeps every start on the first start's ground: within three cells
// of each start is a cell over the lava that the first start's land reaches. Slate's
// chasms are the same (all its shipped maps say lavaworld=1).
void lavaJoined(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    for (const uint8_t world : {uint8_t(Lava), uint8_t(Slate)})
    for (const int size : {8, 16})
        for (const int water : {128, 255})
            for (const int shore : {0, 255})
                for (const uint64_t seed : {3ULL, 9ULL}) {
                    Params p; p.mapType = world; p.seed = seed; p.waterDensity = uint8_t(water); p.shoreline = uint8_t(shore);
                    p.reliefDensity = 200; p.widthCells = p.heightCells = uint16_t(size * 32);
                    const std::string tag = std::string(worldTitle(world)) + " " + std::to_string(size) + "x" + std::to_string(size) + " LAVA " +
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

// Older ids build the maps their builds made (hashes taken from those builds): a
// version-10 Metal map, two version-11 maps, and version-12 maps of every section world
// (12 x 8 sections, WATER 200; the second of each with four players, ISLANDS, TREES,
// ROCKS, HILLS and a SHORELINE set). A version-13 to -17 id of the same recipe
// builds the same map: version 13 only adds the harvested worlds. Version-13 to -17
// maps of harvested worlds are pinned too (hashes from those builds, so they hold for
// the install they were taken on: the GOG Commander Pack); a version-14 id of a
// harvested world builds its version-13 map but on Urban, whose METAL became ore, and
// a version-15 or -16 id of a harvested world another map (its pieces laid to hide their
// joins; version 16 re-picks, re-cuts across the shore and keeps Urban's lawns out).
// Version 15, 16 and 17 pins: Desert, Lush, Urban (its Lava ore), Water World and Wet
// Desert at 8 x 8 (Lush at WATER 128, Wet Desert at its sea), and one 16 x 12 Lush and
// Urban (version 17: the pieces' own features too, and Water World's reef cells take
// pieces whose windows hold its anemones and corals); edition 1 of the dry worlds'
// library (Desert's and Urban's) is under them.
void versionPins(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    const struct { const char* id; uint64_t hash; } pins[] = {
        {"~gen1~0a00010000000000000003000800080200ffff00390000603040", 0x4b27c6580b2d3719ULL},   // Metal 64x64, version 10
        {"~gen1~0b000300000000000000050001000104806080c88000ff", 0xa7110d6b716f86fcULL},   // Lava, LAVA 200, ISLANDS 255
        {"~gen1~0b00090000000000000000000200020480608080808080", 0x80609263dddd826dULL},   // Green 16x16, WATER 128, ISLANDS 128
        {"~gen1~0c000100000000000000008001000102806080c8808000", 0xeca27977f3a6d6bcULL},
        {"~gen1~0c000200000000000000008001000104c8c880c8dc1ec8", 0x71b1481cd8723edfULL},
        {"~gen1~0c000100000000000000018001000102806080c8808000", 0xd36f7103809e038bULL},
        {"~gen1~0c000200000000000000018001000104c8c880c8dc1ec8", 0x38f136270fd62ae0ULL},
        {"~gen1~0c000100000000000000028001000102806080c8808000", 0xe9955dd8240cac20ULL},
        {"~gen1~0c000200000000000000028001000104c8c880c8dc1ec8", 0x1be973131211c116ULL},
        {"~gen1~0c000100000000000000038001000102806080c8808000", 0xb1a5a02883395932ULL},
        {"~gen1~0c000200000000000000038001000104c8c880c8dc1ec8", 0x07202ae4d9aa0ec1ULL},
        {"~gen1~0c000100000000000000048001000102806080c8808000", 0xfefb3d663215e22bULL},
        {"~gen1~0c000200000000000000048001000104c8c880c8dc1ec8", 0x4e73823739223a20ULL},
        {"~gen1~0c000100000000000000058001000102806080c8808000", 0x09d98de617f3fa4eULL},
        {"~gen1~0c000200000000000000058001000104c8c880c8dc1ec8", 0xdb19eefbedd97395ULL},
        {"~gen1~0d0003000000000000000a000100010480608000808000", 0x7e5e61f6009b9ccbULL},   // Lush 8x8 4P, version 13
        {"~gen1~0d0003000000000000000c000100010480608000808000", 0xac7a0911dcf371c2ULL},   // Urban
        {"~gen1~0d0005000000000000000d000100010480608000808000", 0x99ab634c69bf3ffdULL},   // Water World
        {"~gen1~0d00050000000000000006800180010280608064808000", 0xf1303ce7e410c6b7ULL},   // Acid 16x12, WATER 100
        {"~gen1~0e00070000000000000008000100010480608000808040", 0xd94ab2aa8d47f217ULL},   // Desert 8x8 4P, version 14
        {"~gen1~0e0007000000000000000a000100010480608080808040", 0x1cd52e2808711f80ULL},   // Lush, WATER 128
        {"~gen1~0e0007000000000000000c000100010480608000808040", 0x77664971e67e8fdbULL},   // Urban
        {"~gen1~0e0007000000000000000d000100010480608000808040", 0x173eb3e0e060c1a0ULL},   // Water World
        {"~gen1~0e0007000000000000000e0001000104806080c88080a0", 0x0f53fa1f890f3070ULL},   // Wet Desert
        {"~gen1~0f00030000000000000008000100010480608000808000", 0x45e637d0da01c7a6ULL},   // Desert 8x8 4P, version 15
        {"~gen1~0f0003000000000000000a000100010480608080808000", 0x699382d6882227e8ULL},   // Lush, WATER 128
        {"~gen1~0f0003000000000000000c000100010480608000808000", 0xd220029d63389b74ULL},   // Urban
        {"~gen1~0f0003000000000000000d000100010480608000808000", 0xfb3851daba91d052ULL},   // Water World
        {"~gen1~0f0003000000000000000e0001000104806080c88080a0", 0xce496b8026febbafULL},   // Wet Desert
        {"~gen1~0f0002000000000000000a000280010480608080808000", 0xcc1a8760e5c26652ULL},   // Lush 16x12, WATER 128
        {"~gen1~1000030000000000000008000100010480608000808000", 0xd9c4ea83c43a6e50ULL},   // Desert 8x8 4P, version 16
        {"~gen1~100003000000000000000a000100010480608080808000", 0x6303f9ec434054d7ULL},   // Lush, WATER 128
        {"~gen1~100003000000000000000c000100010480608000808000", 0x4d30f01384579f35ULL},   // Urban
        {"~gen1~100003000000000000000d000100010480608000808000", 0x56b2e28944a61801ULL},   // Water World
        {"~gen1~100003000000000000000e0001000104806080c88080a0", 0x022bae0760ed4ce3ULL},   // Wet Desert
        {"~gen1~100002000000000000000a000280010480608080808000", 0x2591c580c3f7d1d5ULL},   // Lush 16x12, WATER 128
        {"~gen1~100001000000000000000c000280010480608000808000", 0x01b38078202221ceULL},   // Urban 16x12
        {"~gen1~1100030000000000000008000100010480608000808000", 0xc04e7aabfcf666cfULL},   // Desert 8x8 4P, version 17
        {"~gen1~110003000000000000000a000100010480608080808000", 0x15b810626aa51207ULL},   // Lush, WATER 128
        {"~gen1~110003000000000000000c000100010480608000808000", 0x94fc9d9ef4eee658ULL},   // Urban
        {"~gen1~110003000000000000000d000100010480608000808000", 0xbb1e79ddac9909a2ULL},   // Water World
        {"~gen1~110003000000000000000e0001000104806080c88080a0", 0x33486e9ff8710023ULL},   // Wet Desert
        {"~gen1~110002000000000000000a000280010480608080808000", 0x20e318892808a096ULL},   // Lush 16x12, WATER 128
        {"~gen1~110001000000000000000c000280010480608000808000", 0x82491a67cba0f26dULL},   // Urban 16x12
    };
    for (const auto& pin : pins) {
        try {
            const Params old = parseMapId(pin.id);
            check(hash(generate(old, vfs)) == pin.hash, std::string("an older id builds its map: ") + pin.id);
            if (old.formatVer < 12) continue;
            for (const uint16_t later : {uint16_t(13), uint16_t(14), uint16_t(15), uint16_t(16), uint16_t(17)}) {
                if (later <= old.formatVer) continue;
                const bool harvestedWorld = old.mapType >= kSectionWorlds;
                // Version 17 adds the pieces' own features to a harvested map: its own pins say which.
                if (later == 17 && harvestedWorld) continue;
                Params now = old; now.formatVer = later;
                const bool same = hash(generate(parseMapId(encodeMapId(now)), vfs)) == pin.hash;
                if (harvestedWorld && (later >= 15 || old.mapType == Urban))
                    check(!same, "a version-" + std::to_string(later) + " " + worldTitle(old.mapType) +
                                     " map is another map: " + pin.id);
                else check(same, "the same recipe in version " + std::to_string(later) + " builds the version-" +
                                     std::to_string(old.formatVer) + " map: " + pin.id);
            }
        } catch (const std::exception& e) { check(false, std::string("older id threw: ") + e.what()); }
    }
}

// The features that stamp the ore map, as matchsetup reads them: indestructible with
// metal (lowercased names, every features/ folder).
std::set<std::string> oreFeatures(const ta::hpi::Vfs& vfs) {
    std::set<std::string> ore;
    for (const auto& path : vfs.list("features")) {
        std::string low = path;
        for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (low.size() < 4 || low.compare(low.size() - 4, 4, ".tdf") != 0) continue;
        try {
            const auto b = vfs.read(path);
            const auto root = ta::tdf::parseText(std::string(b.begin(), b.end()), path);
            for (const auto& name : root.childOrder) {
                const ta::tdf::Node* f = root.child(name);
                if (!f || f->numberOr("metal", 0) <= 0 || f->numberOr("indestructible", 0) == 0) continue;
                std::string n = name;
                for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
                ore.insert(n);
            }
        } catch (const std::exception&) {}
    }
    return ore;
}

// The harvested worlds, at two seeds, two sizes and two seat counts: every start can
// reach the first (a dry map: for a 3 x 3 vehicle over cells whose corners are within
// 15 and no feature; Slate: over its land; Water World: through its sea), has two ore
// deposits within 24 cells (features that stamp the ore map: Urban's too) and building
// room within 20 (40% of the land there takes a 4 x 4 building: corners within 10, no
// feature), and the map keeps to the tile budget. A map is the same after the piece
// cache is dropped.
void harvestedWorlds(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    const std::set<std::string> ore = oreFeatures(vfs);
    check(!ore.empty(), "the install has ore features");
    for (uint8_t world = kSectionWorlds; world < kMapTypes; ++world) {
        if (!worldAvailable(world, vfs)) { check(false, std::string(worldTitle(world)) + ": no shipped maps of it"); continue; }
        for (const uint64_t seed : {3ULL, 9ULL})
            for (const auto& [w, h] : {std::pair{8, 8}, std::pair{16, 12}})
                for (const int players : {2, 4}) {
                    Params p; p.mapType = world; p.seed = seed; p.players = uint8_t(players);
                    p.widthCells = uint16_t(w * 32); p.heightCells = uint16_t(h * 32);
                    changeWorld(p, world);   // the world's own sea
                    const std::string tag = std::string(worldTitle(world)) + " " + std::to_string(w) + "x" + std::to_string(h) +
                                            " " + std::to_string(players) + "P seed " + std::to_string(seed) + ": ";
                    Result r;
                    try { r = generate(p, vfs); } catch (const std::exception& e) { check(false, tag + e.what()); continue; }
                    const auto& m = r.map;
                    const int W = m.width, H = m.height;
                    const auto at = [&](int x, int z) { return int(m.heights[size_t(std::clamp(z, 0, H - 1)) * W + std::clamp(x, 0, W - 1)]); };
                    const auto feat = [&](int x, int z) { return m.features[size_t(z) * W + x] != 0xFFFF; };
                    const auto sea = [&](int x, int z) { return m.seaLevel > 0 && at(x, z) <= m.seaLevel; };
                    check(m.tileCount <= 16384, tag + "within the tile budget");
                    bool anySea = false;
                    for (int z = 0; z < H && !anySea; ++z) for (int x = 0; x < W && !anySea; ++x) anySea = sea(x, z);
                    // Reach: a flood from the first start over the open cells.
                    std::vector<uint8_t> open(size_t(W) * H, 0), seen(open.size(), 0);
                    for (int z = 0; z + 1 < H; ++z)
                        for (int x = 0; x + 1 < W; ++x) {
                            if (world == WaterWorld) { open[size_t(z) * W + x] = sea(x, z); continue; }
                            if (lavaWorld(world)) { open[size_t(z) * W + x] = !sea(x, z); continue; }
                            const int a = at(x, z), b = at(x + 1, z), c = at(x, z + 1), d = at(x + 1, z + 1);
                            const int lo = std::min(std::min(a, b), std::min(c, d)), hi = std::max(std::max(a, b), std::max(c, d));
                            open[size_t(z) * W + x] = hi - lo <= 15 && !feat(x, z) && !sea(x, z);
                        }
                    const auto near = [&](std::pair<int, int> s, bool any) {
                        for (int z = std::max(0, s.second - 3); z <= std::min(H - 1, s.second + 3); ++z)
                            for (int x = std::max(0, s.first - 3); x <= std::min(W - 1, s.first + 3); ++x)
                                if (open[size_t(z) * W + x] && (any || seen[size_t(z) * W + x])) return z * W + x;
                        return -1;
                    };
                    if (world == WaterWorld || lavaWorld(world) || !anySea) {
                        const int first = near(r.starts[0], true);
                        check(first >= 0, tag + "the first start has open ground");
                        if (first >= 0) {
                            std::vector<int> stack{first};
                            seen[size_t(first)] = 1;
                            while (!stack.empty()) {
                                const int c = stack.back(); stack.pop_back();
                                const int cx = c % W, cz = c / W;
                                const int nb[4][2] = {{cx - 1, cz}, {cx + 1, cz}, {cx, cz - 1}, {cx, cz + 1}};
                                for (const auto& q : nb)
                                    if (q[0] >= 0 && q[1] >= 0 && q[0] < W && q[1] < H && open[size_t(q[1]) * W + q[0]] &&
                                        !seen[size_t(q[1]) * W + q[0]]) { seen[size_t(q[1]) * W + q[0]] = 1; stack.push_back(q[1] * W + q[0]); }
                            }
                            bool joined = true;
                            for (const auto& s : r.starts) joined = joined && near(s, false) >= 0;
                            check(joined, tag + "every start reaches the first");
                        }
                    }
                    for (const auto& [sx, sz] : r.starts) {
                        int metal = 0, land = 0, room = 0;
                        for (int z = std::max(0, sz - 24); z <= std::min(H - 1, sz + 24); ++z)
                            for (int x = std::max(0, sx - 24); x <= std::min(W - 1, sx + 24); ++x) {
                                const uint16_t f = m.features[size_t(z) * W + x];
                                if (f < m.featureNames.size()) {
                                    std::string n = m.featureNames[f];
                                    for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
                                    metal += ore.count(n) != 0;
                                }
                                if (std::abs(x - sx) > 20 || std::abs(z - sz) > 20 || sea(x, z) || x + 4 >= W || z + 4 >= H) continue;
                                ++land;
                                int lo = 255, hi = 0;
                                bool clear = true;
                                for (int dz = 0; dz <= 4; ++dz)
                                    for (int dx = 0; dx <= 4; ++dx) {
                                        lo = std::min(lo, at(x + dx, z + dz)); hi = std::max(hi, at(x + dx, z + dz));
                                        if (dx < 4 && dz < 4 && feat(x + dx, z + dz)) clear = false;
                                    }
                                room += clear && hi - lo <= 10;
                            }
                        check(metal >= 2, tag + "ore deposits near every start (" + std::to_string(metal) + ")");
                        if (world != WaterWorld)
                            check(room * 100 >= land * 40, tag + "building room near every start (" + std::to_string(room) + " of " +
                                                           std::to_string(land) + ")");
                    }
                    if (seed == 3 && w == 8 && players == 2) {
                        const uint64_t first = hash(r);
                        clearHarvestCache();
                        check(hash(generate(p, vfs)) == first, tag + "the same map after the piece cache is dropped");
                    }
                }
    }
}

// Version 17: a harvested world's pieces bring their own features with their terrain.
// Urban's map carries its street furniture -- lamp posts (category machines), cars and
// buildings -- and Lush's its foliage, which their version-16 maps have none of; Water
// World's reef cells take windows holding its anemones and corals, so its map is
// another than version 16's but at TREES 0 (they are TREES'), when it lays none; no two
// footprints overlap (each the TDF's whole footprint, as the sim installs it), every
// name is a feature the install defines, and the sliders still govern their own
// categories: no tree on Lush at TREES 0, no spire on Crystal at SPIRES 0.
void carriedFeatures(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    struct Def { int fx = 1, fz = 1; std::string cat; };
    std::map<std::string, Def> defs;
    const auto lower = [](std::string n) {
        for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
        return n;
    };
    for (const auto& path : vfs.list("features")) {
        const std::string low = lower(path);
        if (low.size() < 4 || low.compare(low.size() - 4, 4, ".tdf") != 0) continue;
        try {
            const auto b = vfs.read(path);
            const auto root = ta::tdf::parseText(std::string(b.begin(), b.end()), path);
            for (const auto& name : root.childOrder)
                if (const ta::tdf::Node* f = root.child(name))
                    defs.emplace(lower(name), Def{std::max(1, f->intOr("footprintx", 1)), std::max(1, f->intOr("footprintz", 1)),
                                                  lower(f->valueOr("category", ""))});
        } catch (const std::exception&) {}
    }
    // The map's features by category; its footprints keep apart and name known features.
    const auto survey = [&](const Result& r, const std::string& tag, std::map<std::string, int>& cats) {
        const auto& m = r.map;
        std::vector<uint8_t> cover(m.features.size(), 0);
        bool apart = true, known = true;
        for (int z = 0; z < m.height; ++z)
            for (int x = 0; x < m.width; ++x) {
                const uint16_t f = m.features[size_t(z) * m.width + x];
                if (f >= m.featureNames.size()) continue;
                const auto it = defs.find(lower(m.featureNames[f]));
                if (it == defs.end()) { known = false; continue; }
                ++cats[it->second.cat];
                for (int v = 0; v < it->second.fz; ++v)
                    for (int u = 0; u < it->second.fx; ++u) {
                        if (x + u >= m.width || z + v >= m.height) { apart = false; continue; }
                        uint8_t& c = cover[size_t(z + v) * m.width + x + u];
                        apart = apart && !c;
                        c = 1;
                    }
            }
        check(known, tag + "every feature is one the install defines");
        check(apart, tag + "no two features' footprints overlap, and none runs off the map");
    };
    for (const uint64_t seed : {3ULL, 9ULL}) {
        for (const uint8_t world :
             {uint8_t(Urban), uint8_t(Lush), uint8_t(Crystal), uint8_t(Slate), uint8_t(Desert), uint8_t(WaterWorld)}) {
            if (!worldAvailable(world, vfs)) continue;
            Params p; p.mapType = world; p.seed = seed; p.players = 2;
            p.widthCells = p.heightCells = 12 * 32;
            changeWorld(p, world);
            const std::string tag = std::string(worldTitle(world)) + " 12x12 seed " + std::to_string(seed) + ": ";
            try {
                Params old = p; old.formatVer = 16;
                std::map<std::string, int> now, before;
                survey(generate(p, vfs), tag, now);
                survey(generate(old, vfs), tag + "version 16: ", before);
                if (world == Urban)
                    check(now["machines"] > 0 && now["cars"] > 0 && now["buildings"] > 0 && !before["machines"] && !before["cars"],
                          tag + "lamp posts, cars and buildings come with the streets (" + std::to_string(now["machines"]) + ", " +
                              std::to_string(now["cars"]) + ", " + std::to_string(now["buildings"]) + ")");
                if (world == Lush) {
                    check(now["foliage"] > 0 && !before["foliage"], tag + "foliage comes with the jungle");
                    Params bare = p; bare.treeDensity = 0;
                    std::map<std::string, int> none;
                    survey(generate(bare, vfs), tag + "TREES 0: ", none);
                    check(!none["trees"] && none["foliage"] > 0, tag + "TREES 0 lays no tree, the foliage stays");
                }
                if (world == WaterWorld) {
                    check(hash(generate(p, vfs)) != hash(generate(old, vfs)), tag + "its reefs bring their anemones and corals");
                    Params bare = p; bare.treeDensity = 0;
                    Params bareOld = bare; bareOld.formatVer = 16;
                    std::map<std::string, int> none;
                    survey(generate(bare, vfs), tag + "TREES 0: ", none);
                    check(!none["anemones"] && !none["aquacorals"] && !none["corals"] && !none["kelp"] &&
                              hash(generate(bare, vfs)) == hash(generate(bareOld, vfs)),
                          tag + "TREES 0 lays no anemone, coral or kelp: its version-16 map");
                }
                if (world == Crystal) {
                    Params bare = p; bare.rockDensity = 0;
                    std::map<std::string, int> none;
                    survey(generate(bare, vfs), tag + "SPIRES 0: ", none);
                    check(!none["spires"], tag + "SPIRES 0 lays no spire");
                }
                int total = 0, was = 0;
                for (const auto& [c, n] : now) total += n;
                for (const auto& [c, n] : before) was += n;
                std::printf("%sfeatures %d (version 16: %d)\n", tag.c_str(), total, was);
            } catch (const std::exception& e) { check(false, tag + e.what()); }
        }
    }
}

// Every harvested world builds at many seeds; Lush at 120, where 14 seeds once threw
// "too many source tiles" (its donors' whole tile sets passed 16 bits). A donor choice
// rests on the seed alone, so a small map shows it.
void manySeeds(const ta::hpi::Vfs& vfs) {
    using namespace ta::mapgen;
    for (uint8_t world = kSectionWorlds; world < kMapTypes; ++world) {
        if (!worldAvailable(world, vfs)) continue;
        int failed = 0;
        std::string first;
        for (uint64_t seed = 1; seed <= (world == Lush ? 120u : 16u); ++seed) {
            Params p; p.mapType = world; p.seed = seed; p.waterDensity = 128;
            changeWorld(p, world);
            try {
                const auto r = generate(p, vfs);
                if (r.map.tileCount > 16384) throw std::runtime_error("past the tile budget");
            } catch (const std::exception& e) {
                if (!failed++) first = "seed " + std::to_string(seed) + ": " + e.what();
            }
        }
        check(failed == 0, std::string(worldTitle(world)) + " builds at every seed (" + std::to_string(failed) +
                               " failed" + (first.empty() ? "" : "; " + first) + ")");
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
        p.mapType = world; p.seed = 1000 + world; p.players = uint8_t(2 + world % 8);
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
        // The same recipe as an older build's version 10 is its own map, also through its
        // id (version 10 had no harvested world).
        if (world >= kSectionWorlds) continue;
        Params v10 = p; v10.formatVer = 10; v10.waterDensity = 200;
        const uint64_t old = hash(generate(v10, vfs));
        check(old == hash(generate(parseMapId(encodeMapId(v10)), vfs)), tag + "a version-10 id builds the version-10 map");
        Params shaped = v10; shaped.shoreline = 0; shaped.islands = 255;
        check(old == hash(generate(shaped, vfs)), tag + "version 10 has no SHORELINE or ISLANDS");
    }
    sliders(vfs);
    islandsGraded(vfs);
    lavaJoined(vfs);
    versionPins(vfs);
    harvestedWorlds(vfs);
    carriedFeatures(vfs);
    manySeeds(vfs);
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
