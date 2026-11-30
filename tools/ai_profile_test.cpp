// AI profile files -- ai/<name>.txt, the script every AI level plays
// (ai/classicprofile.h) -- in the mod layers and in packages.
//
//   ai_profile_test           which mod layers may supply an ai/ file (scratch mod
//                             folders, no data), and the 256 KiB limit on one
//   ai_profile_test <data>    also: a map's profile travels in its package when the
//                             map's own archive carries it, a game mod's copy wins
//                             over the map's (the map's over the base install's), and
//                             two installed maps carrying the same file names each
//                             send their own
#include "ai/classicprofile.h"
#include "hpi/hpi.h"
#include "net/crypto.h"
#include "net/mappackage.h"
#include "net/modpackage.h"
#include "tnt/ota.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace ta;

static int failures = 0;
static void check(bool ok, const std::string& label) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", label.c_str());
    if (!ok) ++failures;
}

static void put(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}
static void archive(const std::filesystem::path& file, std::vector<std::pair<std::string, std::string>> entries) {
    std::vector<hpi::PackFile> files;
    for (auto& [name, text] : entries) files.push_back({name, std::vector<uint8_t>(text.begin(), text.end())});
    const auto bytes = hpi::pack(files);
    put(file, std::string(bytes.begin(), bytes.end()));
}

static std::string text(const std::vector<uint8_t>& b) { return {b.begin(), b.end()}; }

// What a room with these game-mod files, no map package and an empty install plays:
// the profile's text and the layer it came from (the server's own lookup).
static std::pair<std::string, ai::ClassicProfileLayer> modRead(const hpi::Vfs::Files* mods, const std::string& key = "") {
    const hpi::Vfs empty;
    ai::ClassicProfileLayer layer = ai::ClassicProfileLayer::None;
    const auto script = ai::classicProfileScript(empty, key, mods, nullptr, &layer);
    return {script.text, layer};
}

static void modLayers() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("ta-ai-profiles-" + crypto::toHex(crypto::randomVec(8)));
    using Layer = ai::ClassicProfileLayer;
    const std::string mine = "// my_ai's profile\nlimit armpw 0\nweight ArmPW 0.5\n";
    const std::string archivedText = "// archived's profile\nlimit armfig 0\n";
    const std::string islands = "// my_ai's islands profile\nlimit armpw 3\n";
    const std::string house = "// house_ai's profile\nlimit armfig 0\n";
    const std::string base = "// the base install's profile\nlimit armpw 9\n";
    // A loose file in a game pack's ai/ folder (and a named profile beside it), and
    // ai/ inside an archive in another pack.
    put(root / "mods/game/my_ai/AI/DEFAULT.TXT", mine);
    put(root / "mods/game/my_ai/ai/islands.txt", islands);
    archive(root / "mods/game/archived/ai.hpi", {{"ai/default.txt", archivedText}});
    // Not a profile: at a pack's root (loose or an archive's), or in another folder.
    put(root / "mods/game/rooted/default.txt", "limit armpw 0\n");
    archive(root / "mods/game/rooted/root.hpi", {{"default.txt", "limit armpw 0\n"}});
    put(root / "mods/game/nested/sub/default.txt", "limit armpw 0\n");
    put(root / "mods/game/nested/sub/ai/default.txt", "limit armpw 0\n");
    // Cosmetic packs, ticked or always-enabled, can never supply one.
    put(root / "mods/cosmetic/skin/ai/default.txt", "limit armpw 0\n");
    put(root / "mods/cosmetic/skin/sounds/x.wav", "x");
    archive(root / "mods/cosmetic/always_enabled/always/always.hpi", {{"ai/default.txt", "limit armcom 0\n"}, {"sounds/y.wav", "y"}});
    // An always-enabled GAME pack can: it travels in the host's package like a ticked one.
    put(root / "mods/game/always_enabled/house_ai/ai/default.txt", house);
    // The base install's own ai/ folder (in a root archive) is not a game mod.
    archive(root / "data.hpi", {{"ai/default.txt", base}, {"gamedata/x.tdf", "x"}});
    try {
        const auto loose = hpi::modFiles(root, hpi::ModKind::Game, {"my_ai"});
        check(loose.count("ai/default.txt") == 1 && modRead(&loose) == std::pair(mine, Layer::GameMods),
              "a game pack's loose ai/default.txt is in its files (case-insensitive name) and is the profile played");
        check(modRead(&loose, "islands") == std::pair(islands, Layer::GameMods) && modRead(&loose, "ISLANDS.TXT").first == islands,
              "a game pack's ai/<name>.txt is played by a map whose aiprofile names it");

        const auto archived = hpi::modFiles(root, hpi::ModKind::Game, {"archived"});
        check(modRead(&archived) == std::pair(archivedText, Layer::GameMods),
              "an ai/default.txt inside an archive in a game pack is played");
        check(modRead(&archived, "islands") == std::pair(archivedText, Layer::GameMods),
              "a named profile the pack lacks falls back to the pack's ai/default.txt");

        const auto rooted = hpi::modFiles(root, hpi::ModKind::Game, {"rooted"});
        check(rooted.count("default.txt") && modRead(&rooted).second == Layer::None,
              "a root default.txt (loose or an archive's) is not a profile");
        const auto nested = hpi::modFiles(root, hpi::ModKind::Game, {"nested"});
        check(modRead(&nested).second == Layer::None, "default.txt in another folder (sub/, sub/ai/) is not a profile");

        const auto cosmetic = hpi::modFiles(root, hpi::ModKind::Cosmetic, {"skin"});
        const auto always = hpi::modFiles(root, hpi::ModKind::Cosmetic, {"always"});
        check(cosmetic.count("sounds/x.wav") && !cosmetic.count("ai/default.txt") && always.count("sounds/y.wav") &&
              !always.count("ai/default.txt"), "cosmetic packs, always-enabled ones too, cannot carry an AI profile");
        {
            const auto played = hpi::mountPlayVfs(root, {}, {});
            check(played.has("sounds/y.wav") && text(played.read("ai/default.txt")) == base,
                  "an always-enabled cosmetic pack loads in play, its ai/ filtered out (the base install's file stays)");
            const auto houseFiles = hpi::modFiles(root, hpi::ModKind::Game, {"house_ai"});
            check(modRead(&houseFiles) == std::pair(house, Layer::GameMods), "an always-enabled game pack's ai/default.txt is played");
        }

        // The real transfer codec: the host's package, decoded as the server receives it.
        const auto package = net::mods::build(root, {"my_ai", "archived"});
        const auto received = net::mods::decode(package->bytes, package->digest);
        // Packs layer alphabetically (later wins): my_ai's file replaces archived's.
        check(received->files->count("ai/default.txt") && received->files->count("ai/islands.txt") &&
                  modRead(received->files.get()) == std::pair(mine, Layer::GameMods),
              "the game-mod package carries the packs' ai/ files to the server (later pack wins)");
        // The base install's ai/ folder: in the played data, never in the package.
        const auto play = hpi::mountPlayVfs(root, {}, {"skin"});
        check(play.has("ai/default.txt") && play.has("sounds/x.wav"), "the played data holds the base install's ai/default.txt");
        const auto none = net::mods::build(root, {"rooted"});
        const auto noneReceived = net::mods::decode(none->bytes, none->digest);
        check(!received->files->count("gamedata/x.tdf") && !noneReceived->files->count("ai/default.txt") &&
                  modRead(noneReceived->files.get()).second == Layer::None,
              "the base install's ai/default.txt never reaches the package");
        // No game mods and no map package: nothing but the install's.
        check(modRead(nullptr).second == Layer::None, "no game-mod or map files: no profile from a package");
        // AI PROFILE SIZE: an ai/<name>.txt is a few KB of text. A package may carry
        // one of at most net::maps::kMaxAiProfileBytes; the server reads it at START.
        static_assert(net::maps::kMaxAiProfileBytes == ai::kMaxClassicProfileBytes);
        {
            const auto handBuilt = [](const std::string& path, size_t size) {
                net::Writer w; w.u32(0x32564f54); w.u32(0); w.u32(1); w.str(path);
                w.blob(std::vector<uint8_t>(size, uint8_t('/')));
                return w.b;
            };
            const auto decodes = [&](const std::string& path, size_t size) {
                const auto b = handBuilt(path, size);
                try { net::mods::decode(b, crypto::toHex(crypto::sha256(b.data(), b.size()))); return true; }
                catch (const std::exception&) { return false; }
            };
            const size_t cap = net::maps::kMaxAiProfileBytes;
            check(decodes("ai/default.txt", cap) && !decodes("ai/default.txt", cap + 1) && !decodes("ai/islands.txt", cap + 1),
                  "a game-mod package's ai/<name>.txt may be 256 KiB, not a byte more");
            check(decodes("ai/deeper/notes.txt", cap + 1) && decodes("sounds/x.wav", cap + 1),
                  "the limit is on ai/<name>.txt only");
            put(root / "mods/game/huge_ai/ai/default.txt", std::string(cap + 1, '/'));
            std::string why;
            try { net::mods::build(root, {"huge_ai"}); } catch (const std::exception& e) { why = e.what(); }
            check(why.find("ai/default.txt") != std::string::npos, "packing a game mod with an oversized AI profile names the file");
            // The reader's own rule, for a package from anywhere else: an oversized
            // layer is passed over, the next one is read.
            const hpi::Vfs::Files big{{"ai/default.txt", std::vector<uint8_t>(cap + 1, uint8_t('/'))}};
            const hpi::Vfs::Files small{{"ai/default.txt", {'/', '/', 'm', 'a', 'p'}}};
            const hpi::Vfs empty;
            ai::ClassicProfileLayer layer;
            auto script = ai::classicProfileScript(empty, "", &big, &small, &layer);
            check(script.text == "//map" && layer == ai::ClassicProfileLayer::Map,
                  "DEFAULT: an oversized game-mod AI profile is passed over for the map's");
            script = ai::classicProfileScript(empty, "", &big, &big, &layer);
            check(script.text.empty() && layer == ai::ClassicProfileLayer::None,
                  "DEFAULT: oversized in both layers reads as no profile");
        }
    } catch (const std::exception& e) {
        check(false, std::string("mod layers threw: ") + e.what());
    }
    std::error_code ec;
    fs::remove_all(root, ec);
}

// MinGW's create_symlink always fails with ENOSYS: fall back to a hard link, then a copy.
static void linkOrCopy(const std::filesystem::path& target, const std::filesystem::path& link) {
    std::error_code ec;
    std::filesystem::create_symlink(target, link, ec);
    if (ec) std::filesystem::create_hard_link(target, link, ec);
    if (ec) std::filesystem::copy_file(target, link, std::filesystem::copy_options::overwrite_existing, ec);
}

static bool isHpi(const std::filesystem::path& p) { return hpi::MountSet::key(p.extension().string()) == ".hpi"; }

// A single-map archive under Maps/ that carries its own ai/default.txt: the map's
// package carries the file (and only that map's package does), the server's view of
// the room (base + package) gives it to the AI, and a package naming an AI file the
// map's .ota does not choose is refused.
static void mapPackages(const char* data) {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("ta-ai-map-" + crypto::toHex(crypto::randomVec(8)));
    try {
        fs::create_directories(root);
        for (const auto& e : fs::directory_iterator(data))
            if (e.is_regular_file() && isHpi(e.path())) linkOrCopy(fs::absolute(e.path()), root / e.path().filename());
        const auto base = hpi::mountRetailRoot(data);
        const std::string own = "// the map's own profile\nlimit corllt 0\n";
        // The map archive also carries other files in ai/ (ai/taengine.txt was once on
        // the package's list: the file of the engine's old per-level profiles).
        std::vector<std::pair<std::string, std::string>> entries{{"ai/default.txt", own}};
        const char* const others[] = {"ai/taengine.txt", "ai/d.txt", "ai/e.txt", "ai/n.txt", "ai/h.txt", "ai/a.txt", "ai/ad.txt"};
        for (const char* f : others) entries.push_back({f, "limit corllt 1\n"});
        for (const char* ext : {".tnt", ".ota", ".crt", ".txt"})
            if (auto b = base.tryRead(std::string("maps/Ashap Plateau") + ext))
                entries.push_back({std::string("kmap/AI Circle") + ext, std::string(b->begin(), b->end())});
        archive(root / "Maps/AI Circle.kmp", entries);
        const auto vfs = hpi::mountRetailRoot(root);
        const auto pkg = net::maps::build(vfs, "AI Circle");
        check(pkg->files->count("ai/default.txt") &&
              std::string(pkg->files->at("ai/default.txt").begin(), pkg->files->at("ai/default.txt").end()) == own,
              "a map archive's own ai/default.txt travels in its package");
        bool noOld = true;
        for (const char* f : others) noOld = noOld && !pkg->files->count(f);
        check(noOld, "other files in ai/ (ai/taengine.txt, ai/d.txt ... ai/ad.txt) stay out of the package");
        {
            const auto received = net::maps::decode(pkg->bytes, pkg->digest);
            const auto* mapFiles = received->files.get();
            const hpi::Vfs::Files mods{{"ai/default.txt", {'/', '/', 'm', 'o', 'd'}}};
            hpi::Vfs roomView(&base);
            roomView.setMapFiles(received->files);
            ai::ClassicProfileLayer layer;
            auto script = ai::classicProfileScript(roomView, "", &mods, mapFiles, &layer);
            check(script.text == "//mod" && layer == ai::ClassicProfileLayer::GameMods,
                  "DEFAULT: a game mod's ai/default.txt wins over the map's");
            script = ai::classicProfileScript(roomView, "", nullptr, mapFiles, &layer);
            check(script.text == own && layer == ai::ClassicProfileLayer::Map, "DEFAULT: the map's wins over the base's");
            const hpi::Vfs plainView(&vfs, true);
            script = ai::classicProfileScript(plainView, "", nullptr, nullptr, &layer);
            check(!script.text.empty() && script.text != own && layer == ai::ClassicProfileLayer::Base,
                  "DEFAULT: else the base install's");
            // AI PROFILE SIZE, over the views the server reads through (Server::tryStart:
            // the install <- the room's game mods by setModFiles <- its map package by
            // setMapFiles, then classicProfileFor's own view on top). The view holds the
            // very files the layers are: one passed over must not come back from it.
            const std::string installed = ai::classicProfileScript(hpi::Vfs(&base, true), "").text;
            const auto big = std::make_shared<const hpi::Vfs::Files>(hpi::Vfs::Files{
                {"ai/default.txt", std::vector<uint8_t>(ai::kMaxClassicProfileBytes + 1, uint8_t('/'))},
                {"ai/huge.txt", std::vector<uint8_t>(ai::kMaxClassicProfileBytes + 1, uint8_t('/'))}});
            const auto hugeOnly = std::make_shared<const hpi::Vfs::Files>(hpi::Vfs::Files{
                {"ai/default.txt", std::vector<uint8_t>(own.begin(), own.end())}, {"ai/huge.txt", big->at("ai/huge.txt")}});
            const auto modsShared = std::make_shared<const hpi::Vfs::Files>(mods);
            const auto serverRead = [&](const std::shared_ptr<const hpi::Vfs::Files>& modFiles,
                                        const std::shared_ptr<const hpi::Vfs::Files>& mapPkg, const std::string& key) {
                hpi::Vfs modData(&base);
                if (modFiles) modData.setModFiles(modFiles);
                hpi::Vfs mapVfs(&modData);
                if (mapPkg) mapVfs.setMapFiles(mapPkg);
                const hpi::Vfs view(mapPkg ? &mapVfs : &modData, !mapPkg);
                return ai::classicProfileScript(view, key, modFiles.get(), mapPkg.get(), &layer);
            };
            script = serverRead(big, big, "");
            check(!installed.empty() && script.text == installed && layer == ai::ClassicProfileLayer::Base,
                  "DEFAULT: oversized in the room's game mods and map package, the server's view reads the install's");
            script = serverRead(big, nullptr, "");
            check(script.text == installed && layer == ai::ClassicProfileLayer::Base,
                  "DEFAULT: oversized in the room's game mods alone, the same");
            script = serverRead(nullptr, big, "");
            check(script.text == installed && layer == ai::ClassicProfileLayer::Base,
                  "DEFAULT: oversized in the room's map package alone, the same");
            script = serverRead(modsShared, big, "");
            check(script.text == "//mod" && layer == ai::ClassicProfileLayer::GameMods,
                  "DEFAULT: an oversized map-package profile under a game mod's: the game mod's");
            script = serverRead(big, received->files, "");
            check(script.text == own && layer == ai::ClassicProfileLayer::Map,
                  "DEFAULT: an oversized game-mod profile over a map's: the map's");
            script = serverRead(nullptr, hugeOnly, "huge");
            check(hpi::MountSet::key(script.path) == "ai/default.txt" && script.text == own && layer == ai::ClassicProfileLayer::Map,
                  "DEFAULT: an oversized named profile falls back to ai/default.txt, the map's own");
            script = serverRead(nullptr, received->files, "");
            check(script.text == own && layer == ai::ClassicProfileLayer::Map,
                  "DEFAULT: the server's view still reads a map package's profile of an allowed size");
        }
        const auto stock = net::maps::build(vfs, "Ashap Plateau");
        bool noAi = true;
        for (const auto& [name, bytes] : *stock->files) noAi = noAi && !name.starts_with("ai/");
        check(noAi, "another map's package carries no AI file (nor the base's)");
        const auto received = net::maps::decode(pkg->bytes, pkg->digest);
        hpi::Vfs room(&base);
        room.setMapFiles(received->files);
        const auto script = ai::classicProfileScript(room, ai::classicMapAiProfile(room, received->mapPath));
        check(hpi::MountSet::key(script.path) == "ai/default.txt" && script.text == own, "the room's view gives the AI the map's file");
        const hpi::Vfs noMaps(&vfs, true);
        const auto plain = ai::classicProfileScript(noMaps, "");
        check(!plain.text.empty() && plain.text != own, "a view without the map package skips Maps/ archives' AI files");
        // The same package with an AI file the .ota does not choose (ai/n.txt too).
        for (const char* extra : {"ai/other.txt", "ai/n.txt", "ai/taengine.txt"}) {
            auto files = *received->files;
            files[extra] = {'x'};
            net::Writer w; w.u32(2); w.str(received->mapPath); w.u32(uint32_t(files.size()));
            for (const auto& [name, bytes] : files) { w.str(name); w.u32(uint32_t(bytes.size())); w.b.insert(w.b.end(), bytes.begin(), bytes.end()); }
            bool refused = false;
            try { net::maps::decode(w.b, ""); } catch (const std::exception&) { refused = true; }
            check(refused, std::string("a package carrying an AI file its map does not name (") + extra + ") is refused");
        }
        // A map cache an older build wrote: MapCache/<digest>.kmp, the twin saveCache
        // keeps for the map list, still holding the ai/taengine.txt its package carried
        // until protocol 384. Picked from the list it packs without that file, to the
        // very package the installed archive makes.
        {
            std::vector<std::pair<std::string, std::string>> members{{"ai/taengine.txt", "limit corllt 1\n"}};
            for (const auto& [name, bytes] : *received->files) members.push_back({name, text(bytes)});
            archive(root / "cache/MapCache" / (std::string(64, 'a') + ".kmp"), members);
            hpi::Vfs catalog;
            catalog.refreshMapCache(root / "cache");
            const auto listed = hpi::listMaps(catalog);
            check(listed.size() == 1, "an older build's cached map is listed");
            std::string why;
            std::shared_ptr<net::maps::Package> again;
            try { if (!listed.empty()) again = net::maps::build(catalog, listed.front().first); }
            catch (const std::exception& e) { why = e.what(); }
            check(again && !again->files->count("ai/taengine.txt") && again->files->count("ai/default.txt") &&
                  again->digest == pkg->digest,
                  "a cached map that still holds ai/taengine.txt packs without it" + (why.empty() ? why : ": " + why));
        }
        // The map's own AI file, at the size limit and one byte past it.
        for (const size_t size : {net::maps::kMaxAiProfileBytes, net::maps::kMaxAiProfileBytes + 1}) {
            auto files = *received->files;
            files["ai/default.txt"] = std::vector<uint8_t>(size, uint8_t('/'));
            net::Writer w; w.u32(2); w.str(received->mapPath); w.u32(uint32_t(files.size()));
            for (const auto& [name, bytes] : files) { w.str(name); w.u32(uint32_t(bytes.size())); w.b.insert(w.b.end(), bytes.begin(), bytes.end()); }
            bool refused = false;
            try { net::maps::decode(w.b, ""); } catch (const std::exception&) { refused = true; }
            check(refused == (size > net::maps::kMaxAiProfileBytes),
                  size > net::maps::kMaxAiProfileBytes ? "a map package's AI file over 256 KiB is refused"
                                                       : "a map package's AI file of 256 KiB is accepted");
        }
    } catch (const std::exception& e) {
        check(false, std::string("map packages threw: ") + e.what());
    }
    std::error_code ec;
    fs::remove_all(root, ec);
}

// Two installed single-map archives that carry the same AI file names (ai/default.txt and
// the same ai/<aiprofile>.txt), stamped with date 0 as the Cartographer writes them:
// the Maps/ mount gives only one archive each path, yet each map's package carries
// the file from ITS OWN archive. A ticked game mod's copy does not change what a map's
// package carries (the server's lookup lets the mod's file win); a stock map's carries
// none.
static void mapClash(const char* data) {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("ta-ai-clash-" + crypto::toHex(crypto::randomVec(8)));
    try {
        fs::create_directories(root);
        for (const auto& e : fs::directory_iterator(data))
            if (e.is_regular_file() && isHpi(e.path())) linkOrCopy(fs::absolute(e.path()), root / e.path().filename());
        const auto base = hpi::mountRetailRoot(data);
        const auto ota = base.read("maps/Ashap Plateau.ota");
        auto scenario = tnt::Scenario::parse(std::string(ota.begin(), ota.end()));
        scenario.aiProfile = "islands";
        const auto otaText = scenario.write();
        for (const char* name : {"Clash A", "Clash B"}) {
            std::vector<std::pair<std::string, std::string>> entries{
                {"ai/default.txt", std::string("// ") + name + "'s standard\nlimit corllt 0\n"},
                {"ai/islands.txt", std::string("// ") + name + "'s DEFAULT\nlimit corllt 0\n"},
                {std::string("kmap/") + name + ".ota", otaText}};
            for (const char* ext : {".tnt", ".crt", ".txt"})
                if (auto b = base.tryRead(std::string("maps/Ashap Plateau") + ext))
                    entries.push_back({std::string("kmap/") + name + ext, text(*b)});
            archive(root / "Maps" / (std::string(name) + ".kmp"), entries);
        }
        const std::string modText = "// the mod's DEFAULT\nlimit corllt 5\n";
        put(root / "mods/game/aimod/ai/islands.txt", modText);
        for (const bool modded : {false, true}) {
            const auto vfs = modded ? hpi::mountRetailRoot(root, {"aimod"}) : hpi::mountRetailRoot(root);
            const std::string how = modded ? " (with a game mod's ai/islands.txt ticked)" : "";
            for (const char* name : {"Clash A", "Clash B"}) {
                const auto pkg = net::maps::build(vfs, name);
                const auto& files = *pkg->files;
                const auto own = [&](const char* path, const char* what) {
                    return files.count(path) && text(files.at(path)) == std::string("// ") + name + "'s " + what + "\nlimit corllt 0\n";
                };
                check(own("ai/default.txt", "standard"), std::string(name) + "'s package carries its own ai/default.txt" + how);
                check(own("ai/islands.txt", "DEFAULT"), std::string(name) + "'s package carries its own ai/islands.txt" + how);
                if (modded) {
                    const auto received = net::maps::decode(pkg->bytes, pkg->digest);
                    const auto mods = hpi::modFiles(root, hpi::ModKind::Game, {"aimod"});
                    hpi::Vfs room(&base);
                    room.setMapFiles(received->files);
                    ai::ClassicProfileLayer layer;
                    const auto script = ai::classicProfileScript(room, "islands", &mods, received->files.get(), &layer);
                    check(script.text == modText && layer == ai::ClassicProfileLayer::GameMods,
                          std::string(name) + ": the game mod's ai/islands.txt still wins in the room");
                }
            }
            const auto stock = net::maps::build(vfs, "Ashap Plateau");
            bool noAi = true;
            for (const auto& [path, bytes] : *stock->files) noAi = noAi && !path.starts_with("ai/");
            check(noAi, "a stock map's package carries no AI file" + how);
        }
    } catch (const std::exception& e) {
        check(false, std::string("map clash threw: ") + e.what());
    }
    std::error_code ec;
    fs::remove_all(root, ec);
}

int main(int argc, char** argv) {
    modLayers();
    if (argc > 1) { mapPackages(argv[1]); mapClash(argv[1]); }
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
