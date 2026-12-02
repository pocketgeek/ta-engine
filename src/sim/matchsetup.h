#pragma once

// SDL-free match setup shared by the taclient client and the taserver referee
// sim (docs/multiplayer-design.md, "Determinism contract"). Both must build a BIT-IDENTICAL initial
// world -- same terrain, feature nav-blocking, metal patches, players, teams,
// and commander spawns -- so their state hashes agree in lockstep.

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "net/protocol.h"   // Command, Cmd, Event
#include "sim/sim.h"
#include "sim/scenario.h"
#include "tdf/tdf.h"        // tdf::Node (readSchemaFeatures)
#include "tnt/tnt.h"        // tnt::Map (registerMapFeatures)

namespace ta::sim {

// Apply one sequenced command to a world (the shared lockstep step used by every
// client AND the server's referee sim, so they mutate identically). Enforces
// per-unit ownership against Command::player.
void applyCommand(World& world, const TypeRegistry& reg, const ta::net::Command& c);
// A Train / Unqueue whose type is the build menu's stockpile button
// (MAKENUKE / MAKEANTI, any case): BUILDWEAPON on slot 0 (TotalA.exe 0x419b00).
bool stockpileButton(const char* type);

// Apply one sequenced lifecycle event (Forfeit/Leave -> the player's units go
// inert; AiTakeover -> the player becomes computer-owned). Symmetric across peers so
// the sim stays in lockstep.
void applyEvent(World& world, const ta::net::Event& e);


// One player slot in a match (index = sim player id).
struct MatchSlot {
    bool used = false;
    int faction = 0;   // 0 ara, 1 tar, 2 ver, 3 zon, 4 cre
    int team = 0;
    float incomeMult = 1.0f; // per-player production multiplier (TA AI difficulty); PlayerBooks::mult
    bool automaticGates = false;
    bool defensiveAi = false; // Defensive AI uses a non-pursuing default stance from birth
    bool safeNukes = false;   // the engine's (smart) AI: its nukes never fall on its own side
};

// Start Locations (net::GameOptions::randomStarts, read through normalizeStartMode).
// Fixed is retail: the k-th seated slot takes the map's k-th start, so an empty seat
// takes none. Random shuffles the starts first. BySlot is not retail: slot N takes
// the map's N-th start whichever seats are empty (startSpotsFor).
enum class StartMode : uint8_t { Fixed = 0, Random = 1, BySlot = 2 };

struct MatchConfig {
    const hpi::Vfs* vfs = nullptr;  // the retail-root read-path (shared by peers)
    std::string mapPath;            // VFS path to the map .tnt (.ota sibling = start pos)
    std::vector<MatchSlot> slots;   // index = player; sized to the player count
    // No `gods` flag: retail decides with a 10% roll off Gods.tdf, not an option
    // (see the port of 0x519420 in setupMatch). startSeed drives the draw.
    bool loadCrt = true;             // opt-in Test Map placements/rules; campaign OTA setup opts out
    // The room's MAP SCENARIO option (GameOptions::mapScenario): run the map's own .crt
    // placements/rules and Use Only list when its .ota declares hasscenario. A Test Map
    // copy's [TAPlaytest] opt-in runs them regardless. Off by default, so fixtures and
    // rooms that leave it off keep plain skirmish setup.
    bool mapScenario = false;
    // The room's CHEAT CODES option (GameOptions::powerCodes): World::applyPowerCode
    // honours Cmd::PowerCode only when it is on. Never on for a campaign mission.
    bool powerCodes = false;
    // The room starts with the map revealed (FOG OF WAR: EXPLORED or FULL VISION), so
    // +Mapping starts with the shroud off (World::setPowerCodes). Only read with
    // powerCodes on; replays carry it in the CHEAT CODES byte (bit 1).
    bool powerMapRevealed = false;
    // The room's FOG OF WAR option as the sim reads it (World::setRoomVision):
    // EXPLORED and FULL VISION start with the map revealed, FULL VISION also with
    // line of sight off. Only area clear's fog test reads them. Replays carry the
    // option itself (format 15).
    bool roomMapRevealed = false, roomLosOff = false;
    bool trueLos = false;   // LINE OF SIGHT: True (los.tdf rays) or Circular (World::setTrueLos)
    ScenarioScript::TraceSink scenarioTrace; // local diagnostics only, installed before initial rules
    int scenarioViewPlayer = -1;     // cosmetic message filtering only; never hashed
    // Total Annihilation start resources (skirmish/MP: the lobby's values; retail
    // skirmish defaults 1000 / 1000, docs/retail-gui.md section 5). Base storage is
    // max(start, 200) (docs/retail-economy.md).
    float startMetal = 1000, startEnergy = 1000;
    // The .ota [Schema N] the match plays: its start positions, SurfaceMetal, meteor
    // storm and [features] (pickOtaSchema). -1: the Network schema retail picks for
    // the seats (skirmish / multiplayer); a campaign mission names its difficulty's.
    int otaSchema = -1;
    int unitCap = 2000;             // per-player live-unit limit (0 = unlimited)
    bool commanderExpendable = true;  // false = losing your Commander loses the game
    PathfindingMode pathfindingMode = PathfindingMode::Retail;
    bool patrolRepairs = true;
    bool doubleSight = false;       // double authored sight and radar distances (not weapon range)
    bool stressTest = false;        // spawn each player at ~95% of the unit cap in combat
                                    // units at setup (SP all-AI load test)
    // Stress fill timing. By default the fill is staged over the first kStressStageTicks
    // ticks (World::setStagedSpawns), so a stress run does not open with one 55-89 ms
    // tick of ~15k Create scripts and a first mass movement pass. Positions, types and
    // order are the same; only when each body appears changes. Fixtures that inspect or
    // order the whole army right after setupMatch (simperf, patrol perf, placement and
    // retail-gap checks) set this to spawn it immediately instead, and so do games whose
    // room option is net::kStressImmediate.
    bool stressImmediate = false;
    // Start Locations: which start each seated slot takes (StartMode). Random shuffles
    // the map's spawns so they can't be memorised. Deterministic (seeded below), so
    // every peer and the referee produce the same assignment.
    StartMode startMode = StartMode::Fixed;
    uint32_t startSeed = 0;   // match seed the shuffle draws from
    int benchmark = 0;              // benchmark INTENSITY: 0=off, 1=Low..5=Absurd. Builds a
                                    // deterministic ramp (1 unit/faction every 1/spawnsPerSec
                                    // seconds for 60s), executed by World::tick.
};

// Benchmark intensity levels (0=off, 1..6). Each faction spawns one unit every
// 1/spawnsPerSec seconds over the 60s run. Shared by the sim (setupMatch) and the client
// (menu + results label) so both agree.
constexpr int kBenchLevels = 6;
// Ticks the staged stress fill is spread over (each player's army arrives evenly across
// ticks 1..kStressStageTicks, about 512 bodies a tick for a full 8-player fill).
constexpr int kStressStageTicks = 30;
inline int benchmarkSpawnsPerSec(int level) { return (level >= 1 && level <= kBenchLevels) ? (1 << (level - 1)) : 0; }
inline int benchmarkSpawns(int level) { return benchmarkSpawnsPerSec(level) * 60; }
// A run lasts kBenchmarkSeconds of REAL time at any game speed: the server sends the sims
// Cmd::BenchClock from its wall clock (stages due, and the end).
constexpr int kBenchmarkSeconds = 60;
inline const char* benchmarkLevelName(int level) {
    static const char* n[kBenchLevels + 1] = {"", "LOW", "MEDIUM", "HIGH", "VERY HIGH", "ABSURD",
                                              "EXTRA ABSURD"};
    return (level >= 1 && level <= kBenchLevels) ? n[level] : "";
}
inline const char* benchmarkLevelInterval(int level) {
    static const char* iv[kBenchLevels + 1] = {"", "1S", "0.5S", "0.25S", "0.125S", "0.0625S",
                                               "0.03125S"};
    return (level >= 1 && level <= kBenchLevels) ? iv[level] : "";
}


// Load the unit registry from the VFS: MOVEINFO, the units/ roster, then canbuild
// menus filtered by that roster. Expansion and community units are already merged
// into these namespaces by the VFS. Deterministic.
void setupRegistry(TypeRegistry& reg, const hpi::Vfs& vfs);

// setupMatch's refusal of a scenario that PLACES a unit type its registry lacks.
// Retail cannot play one either: its CRT loader dereferences the failed name lookup
// (0x4cc8e1 -> 0x4cc8e6). The type rides along so a caller can name it. A custom
// type the registry lacks is not refused: retail skips it (see setupMatch).
struct ScenarioTypeMissing : std::runtime_error {
    std::string type;   // as the CRT spells it
    explicit ScenarioTypeMissing(const std::string& name)
        : std::runtime_error("Scenario unit type is missing: " + name), type(name) {}
};
// The player-facing text for that refusal.
std::string scenarioTypeMissingText(const ScenarioTypeMissing& missing);

// Whether the unit directory (units/) has `name`.fbi. A Test Map copy refuses a Use
// Only entry its roster lacks as the author's typo, but not one with a unit file:
// that entry permits nothing, as an unknown entry does on a retail map. setupMatch
// and inspectScenario agree on it.
bool balanceUnitFile(const hpi::Vfs& vfs, const std::string& name);

// The player count retail's schema pick reads: the highest seated slot + 1
// (TotalA.exe 0x436860 modes 2 / 3), 0 when no slot is seated.
int otaPlayerCount(const std::vector<MatchSlot>& slots);

// The [Schema N] of an .ota [GlobalHeader] a game plays (TotalA.exe 0x436860,
// docs/retail-ai.md section 1). Its [specials] (the start positions), [features],
// SurfaceMetal, meteor storm and aiprofile all come from this one schema (0x436c30).
// `missionSchema` >= 0: that schema (a campaign mission's difficulty pick, mode 1).
// Otherwise the Network schema for `players` seats: an exact start count wins, else
// the most starts. `players` < 0: the seats are not known yet (the lobby's map list,
// preview and capacity), so the schema the most seats play -- the most starts. No
// Network schema with starts: [Schema 0] (retail stops instead, 0x436627). Null
// without a [Schema 0].
const tdf::Node* pickOtaSchema(const tdf::Node* globalHeader, int players, int missionSchema = -1);

// Start positions from the map's .ota (world pixels), ordered by StartPos index:
// the [specials] of pickOtaSchema(players, missionSchema), so the starts and the
// features setupMatch places are one layout. The default is the lobby's (seats
// unknown); setupMatch passes otaPlayerCount of its slots.
std::vector<std::pair<float, float>> parseStartPositions(const hpi::Vfs& vfs,
                                                         const std::string& mapPath,
                                                         int players = -1, int missionSchema = -1);

// The entry of setupMatch's spot list each slot opens at (index = slot, -1 = not
// seated). The list is the map's `authored` starts in StartPos order (shuffled for
// Random), extended with extra spots when more slots are seated than there are
// starts. Fixed and Random: the k-th seated slot takes entry k. BySlot: seated slot
// N takes entry N when the map has it; the others, in slot order, take the lowest
// entry no seated slot claims by its own number, so a start before an extra spot.
// Every entry is below max(authored, seated slots). The room screen shows BySlot's
// fallbacks with this same function.
std::vector<int> startSpotsFor(const std::vector<MatchSlot>& slots, size_t authored, StartMode mode);

// Build the world for a match. Idempotent w.r.t. terrain (setTerrain rebuilds the
// nav grid), so it may run after a client has already loaded the map for render.
// Returns the start position assigned to each USED slot, in slot order (for the
// camera). Every peer that calls this with the same config gets the same world.
// One record of an .ota schema's [features] block (TotalA.exe 0x43717f..0x43726e):
// Featurename (at most 127 characters) and XPos / ZPos, in 16-px map cells. A
// missing coordinate reads -1, and a negative one leaves the record nameless, so
// nothing is placed for it.
struct SchemaFeature {
    std::string name;
    int x = -1, z = -1;
};
// The [features] records of `schema` in file order; none for a null schema.
std::vector<SchemaFeature> readSchemaFeatures(const tdf::Node* schema);
// The [features] of the schema a game on `mapPath` plays (pickOtaSchema of its
// .ota for `players` / `missionSchema`, as parseStartPositions picks): what
// setupMatch places. None without an .ota.
std::vector<SchemaFeature> readMapSchemaFeatures(const hpi::Vfs& vfs, const std::string& mapPath,
                                                 int players = -1, int missionSchema = -1);

// The map's feature plane as it stands once the map has loaded, for a view with
// no World (the lobby's full-window map): the TNT's features, then `schema`'s,
// through the install setupMatch runs (same names, numbering, 3D-object
// centring, removals and refusals; World::installedMapFeatures and
// mapFeatureNames). cells is width*height feature numbers into names.
struct MapFeaturePlane {
    std::vector<uint16_t> cells;
    std::vector<std::string> names;
};
MapFeaturePlane installedMapFeaturePlane(const ta::tnt::Map& map, const hpi::Vfs& vfs,
                                         const std::vector<SchemaFeature>& schema);

// What became of a schema's [features] at map load: records read, records with
// a name a feature file defines, ones the install put down, and ones still
// standing once the map has loaded (no later schema feature removed them).
struct SchemaFeatureCount {
    int records = 0, known = 0, placed = 0, standing = 0;
    std::vector<std::string> refused;   // "<name> at (x,z): <why the install refused it>"
};

// Register the map's obstacle features (+ burn-type table) into a world built
// WITHOUT setupMatch (client local-harness / mission / scenario paths), the
// schema's [features] after the TNT's as setupMatch places them.
SchemaFeatureCount registerMapFeatures(World& world, const ta::tnt::Map& map, const hpi::Vfs& vfs,
                        const TypeRegistry* reg = nullptr,
                        const std::vector<SchemaFeature>& schema = {});

// The map a match is built on, as setupMatch builds it (World::mapDigest): its
// size, sea level, heights, feature plane and names, tile map and tile art, the
// .ota's bytes (a file map's; none for a random map), a random map's generated
// starts and the header values setupMatch derived (wind, gravity, sea trigger,
// lava world, water damage). A 64-bit integer hash, the same on every platform:
// every peer reports it at load (Msg::Loaded) and the server refuses a start
// whose peer built another map -- a random map cut from different install data
// -- rather than let it desync later. Never 0 (0 is "not reported").
uint64_t mapDigest(const ta::tnt::Map& map, const std::vector<uint8_t>& ota,
                   const std::vector<std::pair<float, float>>& starts, const std::vector<int32_t>& values);

// `startTable`, when given, receives every spot a seat could have opened at: the
// map's starts (a generated map's, the benchmark ring), with any extra spots for
// more seats than starts, in no particular order. A map scenario that places
// units leaves it untouched.
std::vector<std::pair<float, float>> setupMatch(World& world, const TypeRegistry& reg,
                                                const MatchConfig& cfg,
                                                std::vector<std::pair<float, float>>* startTable = nullptr);

// Build the world for a campaign mission (maps/<missionfile>.ota): terrain +
// features (reusing setupMatch), the placed units of the difficulty's schema, and
// the in-sim MissionScript (attached + started). Returns false if the map isn't
// found; sets humanOut to the human player index -- always 0, as in retail. See
// docs/retail-campaign.md.
// What a mission needs beyond the world itself: which player slots the server
// should run the AI for, where each slot's forces are, and which build profile to
// give them. A TA mission has one computer player, the .ota's Player=2, world
// slot 1 (docs/retail-campaign.md sections 2.6 and 5.6): without an AI its base never
// builds or counterattacks and the mission plays as a static set-piece.
struct MissionSetup {
    std::vector<int> aiSlots;                        // world slots to drive with AI
    std::vector<std::pair<float, float>> slotPos;    // per-slot centroid of placed units
    std::string aiProfile;                           // .ota aiprofile= (ai/<name>.txt)
    bool fullVision = false;   // .ota lineofsight=0: LOS off (explored cells stay in view)
    bool preMapped = false;    // .ota mapping=0: the shroud off, the map starts revealed
    int difficulty = 1;        // a TA campaign mission's difficulty (0 Easy, 1 Medium, 2 Hard)
};

// The map of a campaign mission spec ("<missionfile>[:<difficulty>]"):
// maps/<missionfile-without-ext>.tnt. isTaMission: that map's .ota exists.
std::string missionMapPath(const hpi::Vfs& vfs, const std::string& spec);
bool isTaMission(const hpi::Vfs& vfs, const std::string& spec);

bool setupMission(World& world, const TypeRegistry& reg, const hpi::Vfs& vfs,
                  const std::string& stem, int& humanOut, MissionSetup* out = nullptr);

}  // namespace ta::sim
