#pragma once

// Total Annihilation's own computer player, ported from TotalA.exe
// (docs/retail-ai.md): the AI profile (plan / weight / limit), the per-type value
// tables, the build score and weighted pick, the base centre and lattice site
// finder, extractors sent to ore features, and nine squads each run by a timed task
// (economy/factories, land and naval strike groups and their reserves, builders,
// air patrols). Deterministic: one Park-Miller stream per AI player (retail draws
// from the shared stream on one host; lockstep needs its own), and every order goes
// out as an ordinary sim command.

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ai/ai.h"

namespace ta::sim { class World; class TypeRegistry; struct UnitType; struct Unit; class NavGrid; }

namespace ta::ai {

class TaRetailBrain {
public:
    // difficulty: 0 Easy, 1 Medium, 2 Hard (the profile's plan words and the income
    // multiplier, applied by the sim through Player books).
    TaRetailBrain(int player, uint32_t gameSeed, const ta::sim::TypeRegistry& registry, int difficulty);
    // The map's AI profile text (ai/<aiprofile>.txt, chosen by the server).
    void useProfile(const std::string& text);
    // The engine's defensive levels: build and defend, never launch strike groups.
    void setAggressive(bool on) { aggressive_ = on; }
    // Retail scenario mode 1 (a campaign mission): never build downloadable units.
    void setCampaign(bool on) { campaign_ = on; }
    // The engine's own levels (not the RETAIL ones): a sounder economy on top of the
    // retail brain -- an opening, needs before wants, nothing it cannot pay for,
    // no retries of types it found no site for, constructors from its factories.
    void setSmart(bool on) { smart_ = on; }
    // Engine Hard / Absurd: the smart pick may build nuclear silos and anti-nukes (the
    // profiles' Limit 0 aside) and keeps them stocked; their launches are the sim's
    // (Player::safeNukes: never onto its own side).
    void setNukes(bool on) { nukes_ = on; }
    // Long-range artillery and the advanced constructors it needs; anti-nukes. Hard and
    // Absurd have all three with nukes; Absurdly Defensive these two without nukes.
    void setArtillery(bool on) { artillery_ = on; }
    void setAntiNukes(bool on) { antiNukes_ = on; }
    int difficulty() const { return difficulty_; }
    bool aggressive() const { return aggressive_; }
    void tick(const ta::sim::World& world, uint32_t now, const CommandSink& sink);

    // Read-only, for tests and the roster dump.
    int weightOf(const std::string& unit) const;
    int limitOf(const std::string& unit) const;
    // The tick until which a type that found no site is not picked again (0: free,
    // UINT32_MAX: never on this map).
    uint32_t noSiteUntilOf(const std::string& unit) const;
    // A squad's state: 0 gathering at the rally point, 1 on the attack (taskStrike).
    int squadState(int squad) const { return squad >= 0 && squad < int(squads_.size()) ? squads_[size_t(squad)].state : 0; }

private:
    struct Squad { std::vector<int> units; int state = 0; };
    struct Task { uint32_t next = 0; };
    struct Lattice { int sx = 8, sz = 8, ox = 0, oz = 0; };

    uint32_t random(uint32_t n);   // retail Random(n): Park-Miller 16807, seed % n, no draw when n < 2
    void applyProfileLine(const std::vector<std::string>& tok, bool& planOn, bool fbiLine);
    void buildLattice(const ta::sim::World& world);
    void cache(const ta::sim::World& world);
    void tables(const ta::sim::World& world);
    int score(const ta::sim::World& world, size_t t) const;
    const ta::sim::UnitType* choose(const ta::sim::World& world, const ta::sim::UnitType* builder);
    const ta::sim::UnitType* chooseSmart(const ta::sim::World& world, const ta::sim::UnitType* builder);
    bool findSite(const ta::sim::World& world, const ta::sim::UnitType* builder, float px, float pz,
                  const ta::sim::UnitType* t, float& sx, float& sz);
    void assignSquads(const ta::sim::World& world);
    void taskEconomy(const ta::sim::World& world, uint32_t now, const CommandSink& sink);
    void taskStrike(const ta::sim::World& world, int squad, int src, int64_t radius, const CommandSink& sink);
    void taskFollow(const ta::sim::World& world, int squad, int lead, const CommandSink& sink);
    void taskDefend(const ta::sim::World& world, const CommandSink& sink);
    void taskBuilders(const ta::sim::World& world, uint32_t now, const CommandSink& sink);
    void taskAir(const ta::sim::World& world, const CommandSink& sink);
    size_t typeIndex(const ta::sim::UnitType* t) const;
    // What a type's build menu says about it, worked out once (buildTypeInfo, at the
    // first think) instead of by string lookups in the registry for every unit of every
    // pass: kHasMenu = it has a build menu; the seaplane chain (a platform, a builder of
    // one, a yard making such a builder); a level-2 constructor; a menu with a flyer.
    enum : uint16_t { kHasMenu = 1, kWaterPlatform = 2, kPlatformBuilder = 4, kAdvancedYard = 8,
                      kLevel2Builder = 16, kMakesFlyers = 32 };
    void buildTypeInfo();
    uint16_t typeFlags(const ta::sim::UnitType& t) const;   // the table's, or worked out for a type outside it
    uint16_t flagsOf(const ta::sim::UnitType& t) const;
    bool builds(const ta::sim::UnitType& t) const;          // a builder with a menu
    // The types on a builder's menu, in menu order (names the registry does not know dropped).
    const std::vector<const ta::sim::UnitType*>& menuOf(const ta::sim::UnitType& t) const;
    bool sameSide(const ta::sim::UnitType& a, const ta::sim::UnitType& b) const;
    int kindOf(const ta::sim::UnitType& t, float windSpeed) const;   // chooseSmart's Kind
    // Smart: what the player has, counted once a think for every chooseSmart call in it
    // (each call walked every unit up to seven times). The world does not change inside
    // a think -- the AI's orders reach the sim afterwards -- so each number is exactly
    // what its own loop counted.
    struct Census {
        int have[6] = {0, 0, 0, 0, 0, 0};        // by Kind: alive, plus what builders are on their way to build
        bool platBuilder = false, plat = false;   // a platform builder (queued ones count); a seaplane platform
        int level2 = 0;                           // level-2 constructors, queued ones included
        bool yard = false, platform = false;      // a water factory that makes no flyer / one that does
        bool advYard = false;
        int silos = 0, antis = 0;
        bool enemySilo = false;
        int guns = 0, hugeGuns = 0;               // long-range artillery under / from 10000 metal
    };
    const Census& census(const ta::sim::World& world);
    Census census_;
    bool censusValid_ = false;                    // cleared at each tick()
    // Smart findSite: every building's box and the factories' keep-out zones, built
    // once a think rather than on each of a builder's (up to five) searches.
    struct SiteBox { float x0, z0, x1, z1; };
    std::vector<SiteBox> keepOut_, standing_;
    bool boxesValid_ = false;                     // cleared at each tick()
    void siteBoxes(const ta::sim::World& world);  // fills the above (and factories_, pending_) once a think
    // A box, and a factory's keep-out zone (zone: appended to `out`).
    static SiteBox boxOf(float x, float z, const ta::sim::UnitType& u);
    void zoneOf(const ta::sim::World& world, float x, float z, const ta::sim::UnitType& u, std::vector<SiteBox>& out);
    // A site this player's builders are on their way to (ordered, not begun): not yet on
    // the map, so the exit floods block it themselves.
    void noteSite(const ta::sim::World& world, const ta::sim::UnitType& t, float x, float z);
    std::vector<SiteBox> pending_;
    // Smart: a factory's way out. flood() fills, from a source -- a factory's open yard
    // cells, or the cells round a mobile unit -- the cells a `mover` fits in, over the
    // movement grid's terrain, features and buildings, the pending sites and `extra`,
    // within a window round the source (24 cells, a mobile one's 32).
    // open: it got 20 cells clear of the source and saw `need` cells (-1: 300; a water
    // factory a quarter of its window, where the widest ship must have open water).
    // door: the first cell reached `doorRing` cells clear of the source, as a point.
    struct Flood { bool open = false; bool escaped = false; int seen = 0; int escCX = 0, escCZ = 0;
                   bool door = false; float doorX = 0, doorZ = 0; };
    // from: (a yard's) start where the mover fits nearest that point, not its centre.
    Flood flood(const ta::sim::World& world, const ta::sim::UnitType& mover, const ta::sim::UnitType* yard,
                float x, float z, const SiteBox* extra, int doorRing, int need = -1,
                const std::pair<float, float>* from = nullptr) const;
    // Out of the window is not yet out: from cell (cx, cz) a `mover` reaches 2500 cells
    // or 64 cells away (a start area of 600 cells held a vehicle plant's output), past
    // the pending sites and `extra`.
    bool roomBeyond(const ta::sim::World& world, const ta::sim::UnitType& mover, int cx, int cz,
                    const SiteBox* extra) const;
    // The outputs an exit check floods for: on each movement grid the factory's menu
    // uses, its widest mobile output (flyers need no door), a transport only where it
    // is the grid's one output. Once per type.
    const std::vector<const ta::sim::UnitType*>& exitOutputs(const ta::sim::World& world, const ta::sim::UnitType& f);
    std::unordered_map<const ta::sim::UnitType*, std::vector<const ta::sim::UnitType*>> exitOuts_;
    // This player's factories (standing or pending) and whether their exits were open
    // this think before any new site (-1: not looked at yet).
    struct OwnFactory { const ta::sim::UnitType* type; float x, z; int open; bool built = false; };
    std::vector<OwnFactory> factories_;
    // Smart builders: can it get to the base (kReachBase), is it somewhere else with room
    // to move (kElsewhere: a naval builder, one across the water), or is it shut in?
    enum { kReachBase = 0, kElsewhere = 1, kTrapped = 2 };
    int builderReach(const ta::sim::World& world, const ta::sim::Unit& u);
    std::unordered_map<int, int> reach_;          // this think's builderReach answers
    std::unordered_map<int, uint32_t> builderHold_;   // a builder whose own search failed: not until then
    // The point just outside the door of the own factory `u` stands in or beside.
    bool doorPoint(const ta::sim::World& world, const ta::sim::Unit& u, float& x, float& z);
    // Smart: where an army gathers -- open ground or water (room for the unit and 4
    // cells more) nearest (refX, refZ) that a unit of `type` at (fromX, fromZ) can get
    // to, clear of the buildings and the factories' zones, and 320 px clear of its own
    // factories where there is such a spot. Ships sent to the rally on land stopped at
    // the nearest shore, the shipyards' bay. Answers kept for the think (a failure for
    // askers in its asker's component only).
    bool openSpot(const ta::sim::World& world, const ta::sim::UnitType& type, float refX, float refZ,
                  float fromX, float fromZ, float& x, float& z);
    struct SpotPt { const ta::sim::NavGrid* grid; int foot; float refX, refZ, x, z, fromX, fromZ; bool found; };
    std::vector<SpotPt> spots_;
    // openSpot for unit `u`, remembering its failures across thinks: one that found no
    // spot is not searched for again for 1800 ticks for a point within 256 px of that
    // one. A failing search looks at ~50k cells, each against every building box, and
    // a ship shut in a yard's bay paid it every 30 ticks for the rest of the game.
    bool unitSpot(const ta::sim::World& world, const ta::sim::Unit& u, float refX, float refZ, float& x, float& z);
    // sent: moveTo has sent it to the point itself (its fallback), which goes once.
    struct SpotFail { uint32_t until; float x, z; bool sent; };
    std::unordered_map<int, SpotFail> spotFail_;
    // Within 320 px of one of its own factories' footprints.
    bool nearFactory(const ta::sim::World& world, const ta::sim::Unit& u);
    // Smart: a unit can get within reach of `t` (a path to it, or to 0.8 of its longest
    // weapon's range short of it); flyers always.
    bool engageable(const ta::sim::World& world, const ta::sim::Unit& u, const ta::sim::Unit& t) const;
    // Smart: a march (a plain move) is not replaced for a new point within max(128 px,
    // a quarter of what is left of it), nor more often than every 900 ticks: re-orders
    // every 150 ticks threw a ship's route away before it had moved.
    bool keepMarch(const ta::sim::Unit& u, float x, float z) const;
    // Its march (plain moves) was given under 900 ticks ago: kept wherever the new point.
    bool recentMarch(const ta::sim::Unit& u) const;
    std::unordered_map<int, uint32_t> orderedAt_;     // unit -> tick of its last march or strike order
    // Smart: a ground unit standing in one of its own finished factories (its centre on
    // the footprint: the yard lane) leaves by the door before anything else. Ordered
    // from the lane toward a point beside or behind the factory, it stepped diagonally
    // into the yard's closed cells or back wall, was refused for good, and held the pad:
    // 1170 of 1247 blocked samples of one Arm AI's factories (gen2) were its own outputs
    // so. inFactory: such a unit, and the point just outside the way out nearest it
    // (kept for the think). exitFirst: if so, a Move there goes at the head of its
    // orders (Ctrl, kQueueFront), the rest -- the order just given -- left after it.
    bool inFactory(const ta::sim::World& world, const ta::sim::Unit& u, float& x, float& z);
    bool exitFirst(const ta::sim::World& world, const ta::sim::Unit& u, const CommandSink& sink);
    // Every 30 ticks: own units standing in a factory -- idle, or held (the mover
    // refused) under an order -- get exitFirst's Move, at most once per 450 ticks.
    void clearYards(const ta::sim::World& world, const CommandSink& sink);
    struct DoorAt { bool in; float x, z; };
    std::unordered_map<int, DoorAt> doorAt_;          // this think's inFactory answers
    std::unordered_map<int, uint32_t> doorSent_;      // clearYards: unit -> tick it was last sent out
    // Smart: the way round. The retail route search (docs/retail-pathfinding.md 2.2-3.1:
    // a wall-following tracer, a partial route to the nearest point, an empty one after
    // that) does not take an army round a lake: units marching or attacking across one
    // stood on the near shore for the rest of the game (gen2: 100+ a side). A unit that
    // has stood still kStillTicks under a march or an attack whose goal is out of reach
    // and far round (its way on a 64 px grid over 1.2 times the straight line) is given
    // Moves along that way, a point wherever it turns, its order after them; the strike
    // and march tasks leave it on them for up to kDetourHold from the first time it was
    // sent round (sent again, stuck on a waypoint, it is not held longer). Then it is
    // given its order alone and left out of detours for kDetourHold, the strike, follow
    // and recall tasks free to order it.
    static constexpr uint32_t kStillTicks = 600, kDetourHold = 5400;
    void detours(const ta::sim::World& world, const CommandSink& sink);
    // Where and since when, under which order (its last order's target, else its goal):
    // the time counts only under that order, not idle before it.
    struct Still { float x, z; uint32_t since; int target; float gx, gz; };
    std::unordered_map<int, Still> still_;            // unit -> where it has stood since when
    std::unordered_map<int, uint32_t> detourAt_;      // unit -> tick it was first sent round (this hold)
    std::unordered_map<int, uint32_t> detourRest_;    // unit -> tick its hold ran out (no detour for kDetourHold)
    // The 64 px grid (4x4 cells, open where the body fits on the ground) for a movement
    // grid and footprint, built once; and the cost (8 ways, 2 a side step, 3 a diagonal)
    // to a goal over it, kept 300 ticks.
    struct Coarse { const ta::sim::NavGrid* grid; int foot; uint32_t built; int w, h; std::vector<uint8_t> open; };
    std::vector<Coarse> coarse_;
    size_t coarseFor(const ta::sim::NavGrid& g, int foot);   // index in coarse_
    struct Field { size_t coarse; int gx, gz, reach; uint32_t built; std::vector<int32_t> steps; };
    std::vector<Field> fields_;
    // A march order to (x, z) -- smart: to the open spot from there -- unless keepMarch.
    // With no spot it can get to, the point itself, once (unitSpot): sent each strike, a
    // unit shut in got a Move every 300 ticks for good.
    // spread: each unit's point moved by up to that many px, the same for it each time.
    void moveTo(const ta::sim::World& world, int id, float x, float z, const CommandSink& sink, float spread = 0);
    std::unordered_map<const ta::sim::UnitType*, uint32_t> typeIx_;
    std::vector<uint16_t> tflags_;
    std::vector<std::vector<const ta::sim::UnitType*>> menu_;
    std::vector<std::string> side_;               // lowercased
    mutable std::vector<const ta::sim::UnitType*> menuScratch_;
    bool centroid(const ta::sim::World& world, int squad, float& x, float& z) const;
    // outside: the defensive levels' point outside the base, whatever the level.
    bool rallyPoint(const ta::sim::World& world, float& x, float& z, bool outside = false) const;
    // grounded: no aircraft in flight (the smart strikes' targets).
    int nearestEnemy(const ta::sim::World& world, float x, float z, bool grounded = false) const;
    // Smart strikes (engine levels): the squad split into bands by position, each
    // band's units on the enemy nearest its centre, a unit's live target kept while
    // it is within 12.5% of that best (ideas from Open Annihilation 0.9.3).
    // onlyLost: just the units whose given target has died (the per-second check).
    void strikeTargets(const ta::sim::World& world, int squad, const CommandSink& sink, bool onlyLost = false);
    std::unordered_map<int, int> strikeGiven_;   // unit -> the target strikeTargets gave it

    int player_;
    int difficulty_;
    uint32_t seed_;
    const ta::sim::TypeRegistry& reg_;
    std::vector<const ta::sim::UnitType*> types_;   // sorted by unitname (retail type order)
    std::vector<uint8_t> weight_;
    std::vector<int32_t> limit_;
    std::vector<uint8_t> wlock_, llock_;
    std::vector<int> count_;
    std::vector<int8_t> value_, base_, baseML_, baseEL_;
    float baseX_ = 0, baseZ_ = 0;
    bool haveBase_ = false;
    float R_ = 0;
    // Smart: each type's own site radius (findSite's R_ while that type is searched).
    std::vector<float> typeR_;
    // Smart: each builder's last Build (type, site, tick). One that ends with no site
    // begun there failed -- most likely a site the builder could not reach -- and the
    // spot is avoided for 3 minutes (badSites_: x, z, until) so the builder is not sent
    // straight back to say "I can't reach the construction site" again.
    struct Issued { const ta::sim::UnitType* type = nullptr; float x = 0, z = 0; uint32_t tick = 0; };
    std::unordered_map<int, Issued> issued_;
    std::vector<std::array<float, 3>> badSites_;
    // Smart defensive levels: army units sent at an intruder (unit -> target).
    std::unordered_map<int, int> defending_;
    int siteBuilder_ = 0;   // smart: the builder findSite is placing for (reach test)
    int buildCapable_ = 0;
    std::vector<std::array<int, 3>> oreSpots_;   // cell x, cell z, metal
    bool oreBuilt_ = false;
    // Smart: the map's geothermal cells (World::geothermalCells), read once; a
    // geothermal plant goes only on one (findSite).
    std::vector<std::pair<int, int>> vents_;
    bool ventsBuilt_ = false;
    Lattice land_, water_;
    bool latticeBuilt_ = false;
    uint32_t cmdHoldUntil_ = 0;
    std::array<Squad, 10> squads_{};
    std::array<Task, 10> tasks_{};
    int squadCountdown_ = 30;
    uint32_t lastCache_ = 0;
    bool cacheRan_ = false;
    std::vector<int> squadOf_;   // unit id -> squad (0 unassigned)
    int lastCommanderHp_ = -1;
    int commanderId_ = 0;          // the Commander tick() watches, 0: none known
    uint32_t commanderScan_ = 0;   // with none known: the next tick to look for one
    bool aggressive_ = true;
    bool campaign_ = false;
    bool smart_ = false;
    bool nukes_ = false, artillery_ = false, antiNukes_ = false;
    uint32_t now_ = 0;
    std::vector<uint32_t> noSiteUntil_;   // smart: a type found no site; not tried again until then
    // Smart, the water-building search (findSite's ring scan). It walked every ring out
    // to a radius that only grew, up to five times a think, once a minute, for good --
    // on a map with no water at all that is a full-map walk per AI per minute.
    //  - dryBlocked_: once, the types this map can never take (a building needing more
    //    water than the map's deepest cell holds, a geothermal plant on a map with no
    //    vent) are blocked for the game.
    //  - scan_: within one think, a repeated search from the same centre goes on from
    //    the ring the last one stopped at instead of from the centre again.
    //  - The scan stops at kWaterScanMax px, or at the map's longer side where that is
    //    less (findSite widens no further). A type that found nothing out to there
    //    waits 1, 2, 4, 8, 16 minutes (waterFails_), not a flat one.
    static constexpr float kWaterScanMax = 4096.0f;
    // Smart: the Commander builds no site farther than this from the base (retail's own
    // limit, ((W-32)+(H-128))/3, still applies where it is the nearer).
    static constexpr float kSmartCmdLeash = 1280.0f;
    void blockDryTypes(const ta::sim::World& world);
    void siteFailed(size_t type, bool water, bool searchedOut);   // sets noSiteUntil_
    bool dryBlocked_ = false;
    std::vector<uint8_t> waterFails_;
    struct Scan { const ta::sim::UnitType* type = nullptr; int builder = 0; uint32_t tick = 0; float cx = 0, cz = 0, next = 0; };
    Scan scan_;
    // The Commander's own shipyard search does not widen from one try to the next, so
    // its retries back off by themselves (the type's block stays a minute, as before).
    uint32_t cmdYardUntil_ = 0;
    uint8_t cmdYardFails_ = 0;
};

}  // namespace ta::ai
