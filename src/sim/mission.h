#pragma once

// Deterministic in-sim runner for a campaign mission: the placed units'
// InitialMission order queues and the victory/defeat rules of the mission's
// `.ota [GlobalHeader]`. It is built on every peer from identical data and
// ticked inside the sim (World::tick), so the orders it gives and the outcome
// it reaches stay in lockstep with nothing relayed. See docs/retail-campaign.md.

#include "sim/retailcampaignconditions.h"
#include "tdf/tdf.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ta::sim {

class World;
class TypeRegistry;
struct UnitType;

class MissionScript {
public:
    // header: the parsed `.ota [GlobalHeader]` node (the win/lose conditions).
    // reg: the type registry (name lookup). The human is world slot 0 and the
    // computer slot 1, as setupMission places them.
    //
    // The conditions run as Total Annihilation's condition manager does
    // (docs/retail-campaign.md 5.4): polled once a second, an empty victory
    // list takes DestroyAllUnits, and an outcome lands after a 5 s countdown
    // (4..-1).
    MissionScript(const ta::tdf::Node& header, const TypeRegistry& reg);
    void disableConditions() { conditionsOn_ = false; }   // 0x488541: a mission with no [units]

    void setPlayerCommanders(std::vector<const UnitType*> types) { playerCommanders_=std::move(types); }
    // An exact copy of the mission's state, for a copy of its world (World::clone).
    std::unique_ptr<MissionScript> clone() const;

    // Per-placed-unit `InitialMission=` order queues from the .ota, applied at start().
    // This is the shipped missions' choreography (patrol routes, ambush holds,
    // factory waves, troops aboard transports).
    void setInitialOrders(std::vector<std::pair<int, std::string>> o) {
        initialOrders_ = std::move(o);
    }
    // The .ota's [units] records in file order: what an order clause's NAME is
    // looked up in (retail 0x513ec0) -- a record's Ident=, then its Unitname, the
    // first record that matches and whose unit was made. `unitId` 0: none made.
    struct Placement { std::string ident, unitname; int unitId = 0; };
    void setPlacements(std::vector<Placement> p) { placements_ = std::move(p); }

    // An order clause's point coordinate in world px, as 0x513fb0 builds it for
    // m/ma/p/u/b: ftol(X * 65536.0), chopped toward zero, times `scale` -- the
    // scenario's +0xdc5, 16 when the .ota has [Map Data] (every shipped mission),
    // else 1 -- a 16.16 pixel value with no half cell, exact in a float on any map.
    static float orderPoint(float cell, int32_t scale);

    // A record's HealthPercentage (default 100): hit points (maxdamage * pct) /
    // 100 in unsigned 32 bits, kept as a word.
    static int32_t percentHp(const UnitType& type, int32_t pct);
    // The engine's `v F` clause (no TA mission has one; TotalA.exe's grammar
    // 0x487bf0 ignores the letter): F names the rank round((F - 1) x 10), which
    // becomes the kill count rank x 5 (crt::killsForRank) -- v 1.2 is 10 kills,
    // v 2 50; F under about 1.05 (v 0 included) is 0 kills.
    static int missionVeteranKills(float multiplier);

    void start(World& w);              // apply the placed units' InitialMission queues, once
    void step(World& w);               // one sim tick: the clock and the once-a-second poll
    void unitCaptured(World& w, int id); // called before changing ownership
    void unitDied(World& w, int id);   // a unit died: the conditions that count deaths hear it
    // A change of owner is a new object and the old one's death: the condition
    // deaths for a unit of `type` owned by `oldPlayer`.
    void replacedObjectDied(World& w, const UnitType* type, int oldPlayer);

    int outcome() const { return outcome_; }   // 0 running / +1 victory / -1 defeat
    // Fold mission state into the sim's state hash (so mission progress is checksummed).
    void foldHash(uint64_t& h) const;

private:
    // A parsed `.ota` victory/defeat rule. `kind` names the retail *Condition_* class;
    // `type` (optional unit type) + up to 4 numeric args carry its parameters.
    std::vector<const UnitType*> playerCommanders_; // authored sidedata commander per compact player slot
    struct Cond : RetailCampaignConditionState {
        Kind kind=DestroyAllUnits;
        const UnitType* type=nullptr;
        int32_t a=0,b=0,c=0;
        bool victory=false,wildcard=false;
        bool soundPlayed=false; // native +8: cosmetic latch, independent of completion
    };

    MissionScript(const MissionScript&)=default;

    // ---- order handling ----
    // One InitialMission string, clause by clause (0x513fb0); its clauses may
    // name placed units.
    void applyOrders(World& w, int unitId, const std::string& orders);
    int resolvePlacement(const std::string& name) const;

    // ---- per-step evaluation ----
    void evalConditions(World& w);
    void emitConditionSound(World& w, Cond& condition);
    void parseConditions(const ta::tdf::Node& header);
    int conditionOwner(int player) const;
    // The condition deaths (523510) of a unit of `type` owned by `player`;
    // `dead` is the id whose unit no longer stands (0: none, the old object
    // of a change of owner, whose id the new object now holds).
    void conditionDeaths(World& w, const UnitType* type, int player, int dead);

    const UnitType* findType(const std::string& name) const;   // registry lookup (lowercased)
    float orderPoint(float cell) const { return orderPoint(cell, pointScale_); }

    const TypeRegistry& reg_;
    int32_t pointScale_ = 16;      // scenario +0xdc5 (orderPoint): 16 with [Map Data], else 1

    std::vector<Cond> conds_;

    std::vector<std::pair<int, std::string>> initialOrders_;   // .ota InitialMission=, applied at start
    std::vector<Placement> placements_;                        // .ota [units], for InitialMission names

    int32_t clock_ = 0;       // mission time in TICKS, for timer conditions
    int outcome_ = 0;         // 0 / +1 / -1
    bool conditionsOn_ = true;
    int endTimer_ = -1;       // -1 idle, 4..0 counting down to the outcome
    int pendingOutcome_ = 0;  // the first outcome detected
    bool started_ = false;
};

}  // namespace ta::sim
