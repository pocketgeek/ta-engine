#include <cstdlib>
#include "sim/mission.h"

#include "sim/sim.h"
#include "sim/footprint.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ta::sim {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}
bool ieq(const std::string& a, const char* b) {
    size_t n = 0;
    for (; a.size() > n && b[n]; ++n)
        if (std::tolower((unsigned char)a[n]) != std::tolower((unsigned char)b[n])) return false;
    return n == a.size() && b[n] == '\0';
}
}  // namespace

MissionScript::MissionScript(const ta::tdf::Node& header, const TypeRegistry& reg)
    : reg_(reg),
      pointScale_(header.child("map data") ? 16 : 1) {   // 4c86eb / 4c8748
    parseConditions(header);
}

std::unique_ptr<MissionScript> MissionScript::clone() const {
    return std::unique_ptr<MissionScript>(new MissionScript(*this));
}

const UnitType* MissionScript::findType(const std::string& name) const {
    return reg_.find(lower(name));
}

// ---- lifecycle -------------------------------------------------------------

void MissionScript::start(World& w) {
    if (started_) return;
    started_ = true;
    // The placed units' own order queues: with the header's conditions they are
    // the whole mission. Every placed unit exists by now, and each record's
    // InitialMission is parsed in file order, so a clause can name any of them.
    for (const auto& [id, orders] : initialOrders_) applyOrders(w, id, orders);
    initialOrders_.clear();
    placements_.clear();
}

void MissionScript::step(World& w) {
    ++clock_;
    // TA polls once a second (the local player's settle, 0x4650a9).
    if (outcome_ == 0 && conditionsOn_ && clock_ % 30 == 0) evalConditions(w);
}

int MissionScript::conditionOwner(int player) const {
    // Player=1 the human (slot 0), Player=2 the computer (slot 1), the only enemy.
    return player==0 ? 0 : player==1 ? 1 : 2;
}

void MissionScript::unitCaptured(World& w,int id) {
    const Unit* u=w.unit(id);
    if (!u || conditionOwner(u->player)!=1) return;
    for (auto& c:conds_)
        if(c.kind==Cond::CaptureUnitType && u->type==c.type) {
            c.met=true;emitConditionSound(w,c);
        }
}

void MissionScript::conditionDeaths(World& w, const UnitType* type, int player, int dead) {
    const int owner=conditionOwner(player);
    for(auto& c:conds_) {
        bool survivor=false;
        if(c.kind==Cond::KillAllMobileUnits || c.kind==Cond::KillAllOfType || c.kind==Cond::AllUnitsKilledOfType) {
            for(const auto& u:w.units()) {
                if(u.id==dead || !u.alive() || u.hp<=Fixed() || !u.type)continue;
                const int side=conditionOwner(u.player);
                if(c.kind==Cond::AllUnitsKilledOfType ? side>1 : side!=1)continue;
                if(c.kind==Cond::KillAllMobileUnits ? u.type->isStructure() : u.type!=c.type)continue;
                survivor=true;break;
            }
        }
        retailCampaignDeath(c.kind,c,owner,type==c.type,
            player>=0 && size_t(player)<playerCommanders_.size() &&
                type && type==playerCommanders_[size_t(player)],
            type && !type->isStructure(),survivor);
        emitConditionSound(w,c);
    }
}

void MissionScript::unitDied(World& w, int id) {
    if (const Unit* victim=w.unit(id)) conditionDeaths(w,victim->type,victim->player,id);
}

// A change of owner retires the old object: every condition hears the death
// of a unit of its type and old owner. The new object holds the id here, so
// it is not taken for the dead one in the survivor scans.
void MissionScript::replacedObjectDied(World& w, const UnitType* type, int oldPlayer) {
    conditionDeaths(w,type,oldPlayer,0);
}

// InitialMission order strings (docs/retail-campaign.md), as the parser
// 0x513fb0 reads them. The string is cut at every comma
// (strcspn ","); a clause is its text up to the next comma after leading
// blanks, and one of 256 characters or more is skipped. Its first letter, in
// either case, picks the order, and the rest is read with sscanf: each form
// needs exactly the conversions it lists, else the clause does nothing. So a
// clause never reads into the next one, and "w 900 40 b ARAPRIES 1" is one
// wait clause whose tail is ignored, as retail ignores it. The point of m, ma,
// p, u and b is the pixel X*16,Y*16 (orderPoint): a cell's corner, not its centre.
//   m X Y / ma X Y   move / fight-move to cell X,Y
//   a X Y            fire at the ground there (SUPPRESS; see below)
//   a TYPE           AttackUType: every unit of TYPE, nearest first, until none
//   a NAME           attack the placed unit NAME
//   b TYPE [N]       a factory builds N (default 1) of TYPE, then goes on
//   b TYPE N X Y     a mobile builder builds TYPE at X,Y (MobileBuild; N unused)
//   bw...            BuildWeapon stockpiling: no shipped mission uses it
//   p X Y [T]        patrol (the time T is not modelled)
//   w F [N]          wait F s; with N, a visible enemy within N cells ends it
//   wa [NAME]        WaitForAttack: hold until NAME (else this unit) is hit
//   o A [B]          move state A, fire state B (TotalA.exe 0x487c9d; a missing
//                    value keeps the unit's own)
//   v F              the unit's kill count: rank round((F-1)x10) x 5 (engine
//                    only, missionVeteranKills; TA's own grammar has no `v`)
//   i NAME           start aboard the transport NAME
//   g NAME           guard NAME
//   u X Y            unload there
//   s                MakeSelectable (no owner change): the unit is selectable again
//   d                self-destruct when the order comes up
//   c                cloak, if the type can
//   r ...            resurrect: no shipped mission uses it
// When any clause pushed a mission, the parse ends by clearing the unit's
// selectable bit and, unless a patrol, an `a X Y` that got an order, an `s` or
// a `d` was among them, appending MakeSelectable (514a7d..514aba; E,
// tools/re/check_mission_selectable.py): its owner cannot select it, and the
// retail AI leaves it alone, until its script is through. `i`, `v`, `o` and `c`
// push nothing. A structure's move or patrol is its rally here (retail pushes
// QMove/QPatrol); it counts as a push.
// Retail queues every order behind what the unit already has (4d78a0 with its
// queue flag set). Names (i, g, wa, a) resolve against the placed units.
namespace {
// sscanf's view of a clause: every format starts with a blank, which skips any
// whitespace before the conversion.
struct ClauseScan {
    const std::string& s;
    size_t i;
    void blank() { while (i < s.size() && std::isspace((unsigned char)s[i])) ++i; }
    bool number(float& out) {             // " %f"
        blank();
        if (i >= s.size()) return false;
        const char* begin = s.c_str() + i;
        char* end = nullptr;
        const float v = std::strtof(begin, &end);
        if (end == begin) return false;
        i += size_t(end - begin);
        out = v;
        return true;
    }
    bool integer(int& out) {              // " %d"
        blank();
        if (i >= s.size()) return false;
        const char* begin = s.c_str() + i;
        char* end = nullptr;
        const long v = std::strtol(begin, &end, 10);
        if (end == begin) return false;
        i += size_t(end - begin);
        out = int(std::clamp<long>(v, INT32_MIN, INT32_MAX));
        return true;
    }
    bool name(std::string& out, bool underscore) {   // " %[a-zA-Z0-9_.]" / " %[a-zA-Z0-9.]"
        blank();
        const size_t j = i;
        while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '.' || (underscore && s[i] == '_'))) ++i;
        if (i == j) return false;
        out = s.substr(j, i - j);
        return true;
    }
};
}  // namespace

int MissionScript::resolvePlacement(const std::string& name) const {
    // 0x513ec0: in record order, the record's Ident, then its Unitname
    // (case-insensitive), the first that matches and has a unit.
    for (const Placement& p : placements_) {
        if (!p.unitId) continue;
        if ((!p.ident.empty() && ieq(p.ident, name.c_str())) ||
            (!p.unitname.empty() && ieq(p.unitname, name.c_str())))
            return p.unitId;
    }
    return 0;
}

float MissionScript::orderPoint(float cell, int32_t scale) {
    // 5d3d54 is fistp under round-toward-zero into 64 bits, its low dword kept
    // (out of range, the integer indefinite, whose low dword is 0); imul wraps.
    const double chopped = std::trunc(double(cell) * 65536.0);
    const int64_t whole = std::fabs(chopped) < 9.2e18 ? int64_t(chopped) : INT64_MIN;
    const int32_t raw = int32_t(uint32_t(uint64_t(whole)) * uint32_t(scale));
    return float(double(raw) / 65536.0);
}

int32_t MissionScript::percentHp(const UnitType& t, int32_t pct) {
    return int32_t(uint16_t((uint32_t(t.maxHp) * uint32_t(pct)) / 100u));
}

int MissionScript::missionVeteranKills(float multiplier) {
    // One float subtract and multiply, then a chop: the same bits on every peer.
    const float steps = (multiplier - 1.0f) * 10.0f + 0.5f;
    if (!(steps >= 1.0f)) return 0;   // NaN and F <= 1.05 included
    if (steps >= 13107.0f) return 65535;   // the word's last whole rank (13107 x 5)
    return int(steps) * 5;
}

void MissionScript::applyOrders(World& w, int unitId, const std::string& orders) {
    if (!w.unit(unitId)) return;
    const bool queue = true;   // retail appends; it never clears the unit's orders
    bool pushed = false;       // 514a7d's [ebp-4]: a clause pushed a mission
    bool held = false;         // [ebp-0x20]: a patrol, a given `a X Y`, `s` or `d`
    size_t at = 0;
    while (at < orders.size()) {
        while (at < orders.size() && std::isspace((unsigned char)orders[at])) ++at;
        const size_t comma = orders.find(',', at);
        const size_t length = (comma == std::string::npos ? orders.size() : comma) - at;
        const std::string clause = orders.substr(at, length);
        at += length;
        if (at < orders.size() && orders[at] == ',') ++at;
        if (clause.empty() || length >= 256) continue;
        Unit* u = w.unit(unitId);
        if (!u || !u->type) return;
        const char c = char(std::tolower((unsigned char)clause[0]));
        const char c2 = clause.size() > 1 ? char(std::tolower((unsigned char)clause[1])) : 0;
        ClauseScan scan{clause, 1};
        const size_t ordersBefore = u->orders.size(), rallyBefore = u->rally.size();
        bool holds = false;
        float fx = 0, fz = 0;
        int n = 0;
        std::string nm;
        switch (c) {
        case 'm': {                                       // 514120: m X Y / ma X Y
            // m, p, u, b and a take orderPoint's X*16, Y*16 px (scenario +0xdc5 =
            // 16), no half cell (E, check_mission_points.py,
            // check_mission_attack_point.py).
            const bool fight = c2 == 'a';
            scan.i = fight ? 2 : 1;
            if (!scan.number(fx) || !scan.number(fz)) break;
            if (fight) w.attackMove(unitId, orderPoint(fx), orderPoint(fz), queue);
            else       w.order(unitId, orderPoint(fx), orderPoint(fz), queue);
            break;
        }
        case 'a': {                                       // 5143b5
            ClauseScan point = scan;
            if (point.number(fx) && point.number(fz)) {
                // 5143b5: " %f %f" -> orderPoint's X*16, Y*16 px (scenario +0xdc5 =
                // 16, no half cell), 4de530 kind 3 -> 4d78a0 queued: the click's
                // resolver (SUPPRESS for a ranged unit or tower, a flyer's point
                // order, nothing for a toairweapon or a melee one off a blocker).
                // No order given: the clause does nothing and the next one still
                // reads. A kamikaze type's ATTACK_KAMIKAZE is not ported (no
                // shipped use).
                holds = w.suppress(unitId, orderPoint(fx), orderPoint(fz), queue);
                break;
            }
            if (!scan.name(nm, true)) break;
            if (const UnitType* t = findType(nm)) {      // 515ac0: a type -> ATTACKUTYPE
                w.orderAttackType(unitId, t, queue);
                break;
            }
            // 513ec0: a placed unit -> an attack on it (4de530 kind 3).
            // A unit with no weapon gets no attack mission; the combat drops
            // one it cannot hurt when it comes up, as 4de530 would refuse it.
            const int target = resolvePlacement(nm);
            if (target && target != unitId && !u->type->weapons.empty()) w.attack(unitId, target, queue);
            break;
        }
        case 'b': {                                       // 51451d
            if (c2 == 'w') break;                         // BuildWeapon: not used by any shipped mission
            if (u->type->isStructure()) {
                // 51461d: " %[a-zA-Z0-9_.] %d", N defaulting to 1, no build menu
                // test. BuildingBuild builds N, then the next order runs.
                n = 1;
                if (!scan.name(nm, true)) break;
                scan.integer(n);
                if (const UnitType* t = findType(nm)) w.orderTrain(unitId, t, n, queue);
                break;
            }
            // 514543: all four, the count read and unused (MobileBuild gets 1).
            // The builder must have TYPE on its menu (519850). The point is
            // orderPoint's: MobileBuild snaps it to the footprint as a player's
            // click is snapped.
            if (!scan.name(nm, true) || !scan.integer(n) || !scan.number(fx) || !scan.number(fz)) break;
            const UnitType* t = findType(nm);
            if (!t) break;
            const auto& menu = u->type->buildMenu;
            if (std::find(menu.begin(), menu.end(), t->id) == menu.end()) break;
            w.queueBuild(unitId, t, orderPoint(fx), orderPoint(fz), queue);
            break;
        }
        case 'p': {                                       // 514307: p X Y [T]
            if (!scan.number(fx) || !scan.number(fz)) break;
            w.patrolTo(unitId, orderPoint(fx), orderPoint(fz), queue);
            holds = true;   // 5143ad, when it pushed
            break;
        }
        case 'w': {                                       // 514787
            if (c2 == 'a') {
                // 514806: wa [NAME]. A NAME that resolves to nothing drops the
                // clause; no NAME waits on the unit itself.
                scan.i = 2;
                int watched = unitId;
                if (scan.name(nm, false)) {
                    watched = resolvePlacement(nm);
                    if (!watched) break;
                }
                w.orderWaitAttack(unitId, queue, watched);
                break;
            }
            // " %f %d": one number waits F s; with the second, a visible enemy
            // within N cells (x16 px) ends it early.
            if (!scan.number(fx)) break;
            int cells = 0;
            if (!scan.integer(cells)) cells = 0;
            w.orderWait(unitId, fx, queue, cells * 16);
            break;
        }
        case 'o': {                                       // TotalA.exe 0x487c9d
            // " %d %d" read over the unit's own fields: A is the move state
            // (unit+0x110 bits 18-19), B the fire state (bits 20-21), each &3; a
            // value the scan does not reach keeps the current one. No range check
            // and no standing-order composite (docs/retail-campaign.md section 2.6).
            const Unit* u = w.unit(unitId);
            if (!u) break;
            int move = u->moveState, fire = u->fireState;
            if (scan.integer(move)) scan.integer(fire);
            w.scriptStandingFields(unitId, move & 3, fire & 3);
            break;
        }
        case 'v':                                         // engine: v F -> the kill count
            if (scan.number(fx)) w.scriptKills(unitId, MissionScript::missionVeteranKills(fx));
            break;
        case 'i': {                                       // 514893: i NAME -> 51b4f0
            const int carrier = scan.name(nm, true) ? resolvePlacement(nm) : 0;
            if (carrier) w.embarkInto(unitId, carrier);
            break;
        }
        case 'g': {                                       // 514265: g NAME (4de530 kind 7)
            const int ward = scan.name(nm, true) ? resolvePlacement(nm) : 0;
            if (ward && ward != unitId) w.guard(unitId, ward, queue);
            break;
        }
        case 'u':                                         // 5141d3: u X Y
            if (scan.number(fx) && scan.number(fz)) w.unloadAt(unitId, orderPoint(fx), orderPoint(fz), {}, queue);
            break;
        case 's':                                         // 514876: MakeSelectable
            w.orderMakeSelectable(unitId);
            holds = true;
            break;
        case 'd':                                         // 514858: SelfDestructFG
            w.orderSelfDestruct(unitId, queue);
            holds = true;
            break;
        case 'c':                                         // 514a48: cloak if cloakcost > 0
            w.setCloak(unitId, true);
            break;
        default:                                          // 'r' and any other letter
            break;
        }
        if (c == 'i') continue;   // 51b4f0 is no push (and clears the queue)
        if (const Unit* now = w.unit(unitId);
            now && (now->orders.size() > ordersBefore || now->rally.size() > rallyBefore)) {
            pushed = true;
            held = held || holds;
        }
    }
    if (pushed) {
        if (Unit* u = w.unit(unitId)) u->selectable = false;
        if (!held) w.orderMakeSelectable(unitId);
    }
    // Orders queued aboard a transport wait there (retail's BeCarried heads the
    // queue): no search for a route from inside the hold.
    if (const Unit* u = w.unit(unitId); u && u->embarked()) w.cancelRoute(unitId);
}

// ---- data-driven win/lose conditions --------------------------------------

void MissionScript::parseConditions(const ta::tdf::Node& h) {
    auto text=[&](const char* key){return h.valueOr(key,"");};
    auto integer=[](const std::string& value) {
        const long long n=std::strtoll(value.c_str(),nullptr,0);
        return int32_t(std::clamp(n,-2147483648LL,2147483647LL));
    };
    auto add=[&](Cond::Kind kind,bool victory,const char* key,bool typed,int numbers,bool positive=false) {
        const std::string value=text(key);
        if(value.empty())return;
        Cond c;c.kind=kind;c.victory=victory;
        size_t begin=0;
        if(typed) {
            const auto comma=value.find(',');
            std::string name=value.substr(0,comma);
            const auto first=name.find_first_not_of(" \t"),last=name.find_last_not_of(" \t");
            name=first==std::string::npos?"":name.substr(first,last-first+1);
            c.type=findType(name);
            c.wildcard=ieq(name,"ANYTYPE") && (kind==Cond::MoveUnitToRadius || kind==Cond::UnitTypePassesX || kind==Cond::UnitTypePassesZ);
            begin=comma==std::string::npos?value.size():comma+1;
        }
        int32_t* fields[]={&c.a,&c.b,&c.c};
        for(int i=0;i<numbers && i<3;++i) {
            const auto comma=value.find(',',begin);
            *fields[i]=integer(value.substr(begin,comma==std::string::npos?comma:comma-begin));
            begin=comma==std::string::npos?value.size():comma+1;
        }
        if(positive && ((kind==Cond::AnyUnitPassesX || kind==Cond::AnyUnitPassesZ) ? c.a<0 : c.a<=0))return;
        if(!typed && !numbers && integer(value)==0)return;
        c.remaining=c.a;
        conds_.push_back(c);
    };
    // Match native parser order. Victory is the conjunction of every rule;
    // defeat is the disjunction. Boolean zero and nonpositive timers disable.
    add(Cond::KillEnemyCommander,true,"KillEnemyCommander",false,0);
    add(Cond::DestroyAllUnits,true,"DestroyAllUnits",false,0);
    add(Cond::KillAllMobileUnits,true,"KillAllMobileUnits",false,0);
    add(Cond::BuildUnitType,true,"BuildUnitType",true,0);
    add(Cond::CaptureUnitType,true,"CaptureUnitType",true,0);
    add(Cond::KillAllOfType,true,"KillAllOfType",true,0);
    add(Cond::KillUnitType,true,"KillUnitType",true,1);
    add(Cond::MoveUnitToRadius,true,"MoveUnitToRadius",true,3);
    add(Cond::UnitTypePassesX,true,"UnitTypePassesX",true,1);
    add(Cond::UnitTypePassesZ,true,"UnitTypePassesZ",true,1);
    add(Cond::VictoryTimerRunsOut,true,"VictoryTimerRunsOut",false,1,true);
    add(Cond::CommanderKilled,false,"CommanderKilled",false,0);
    add(Cond::AllUnitsKilled,false,"AllUnitsKilled",false,0);
    add(Cond::AllUnitsKilledOfType,false,"AllUnitsKilledOfType",true,0);
    add(Cond::UnitTypeKilled,false,"UnitTypeKilled",true,1);
    add(Cond::DeathTimerRunsOut,false,"DeathTimerRunsOut",false,1,true);
    add(Cond::AnyUnitPassesX,false,"AnyUnitPassesX",false,1,true);
    add(Cond::AnyUnitPassesZ,false,"AnyUnitPassesZ",false,1,true);
    // TotalA.exe 0x48e010 tail: an empty victory list takes DestroyAllUnits, an
    // empty defeat list AllUnitsKilled.
    if(std::none_of(conds_.begin(),conds_.end(),[](const Cond& c){return c.victory;})) {
        Cond c;c.kind=Cond::DestroyAllUnits;c.victory=true;conds_.push_back(c);
    }
    if(std::none_of(conds_.begin(),conds_.end(),[](const Cond& c){return !c.victory;})) {
        Cond c;c.kind=Cond::AllUnitsKilled;conds_.push_back(c);
    }
}

void MissionScript::emitConditionSound(World& w, Cond& condition) {
    // Native non-timer victory classes retain an independent soundplayed +8
    // flag. DestroyAllUnits can become false again, so completion alone cannot
    // replace this once-only cosmetic latch. Defeat/timer rules have no cue.
    if(!condition.victory || condition.kind==Cond::VictoryTimerRunsOut ||
       !condition.met || condition.soundPlayed)return;
    condition.soundPlayed=true;
    w.requestSound("Victory Condition",7);
}

void MissionScript::evalConditions(World& w) {
    // 523eb0 / 5243f0: a unit whose mission orders still run (not selectable)
    // neither reaches a radius nor keeps its owner from AllUnitsKilled.
    auto ready=[](const Unit& u){return u.type && retailCampaignReady(u.alive(),u.hp<=Fixed(),u.selectable,
        !u.underConstruction,false,u.embarked(),false);};
    bool victory=std::any_of(conds_.begin(),conds_.end(),[](const Cond& c){return c.victory;});
    bool defeat=false;
    for(Cond& c:conds_) {
        switch(c.kind) {
        case Cond::DestroyAllUnits:
            c.met=std::none_of(w.units().begin(),w.units().end(),[&](const Unit& u){return u.alive() && u.hp>Fixed() && conditionOwner(u.player)==1;});
            break;
        case Cond::AllUnitsKilled:
            c.met=std::none_of(w.units().begin(),w.units().end(),[&](const Unit& u){return conditionOwner(u.player)==0 && ready(u);});
            break;
        case Cond::VictoryTimerRunsOut:case Cond::DeathTimerRunsOut:
            c.met=uint32_t(clock_)>=uint32_t(c.a)*30u;break;
        case Cond::BuildUnitType:
            for(const auto& u:w.units())if(u.alive() && u.hp>Fixed() && conditionOwner(u.player)==0 && u.type==c.type && !u.underConstruction)c.met=true;
            break;
        case Cond::MoveUnitToRadius:
            for(const auto& u:w.units()) {
                if(conditionOwner(u.player)!=0 || !ready(u) || (!c.wildcard && u.type!=c.type))continue;
                // x, z, r are pixels (0x4fd890, docs/retail-campaign.md 3.1).
                if(retailCampaignRadius(u.x.v,u.z.v,int32_t(uint32_t(c.a)<<16),int32_t(uint32_t(c.b)<<16),int32_t(uint32_t(c.c)<<16)))c.met=true;
            }
            break;
        case Cond::UnitTypePassesX:case Cond::UnitTypePassesZ:
        case Cond::AnyUnitPassesX:case Cond::AnyUnitPassesZ: {
            const bool enemy=c.kind==Cond::AnyUnitPassesX || c.kind==Cond::AnyUnitPassesZ;
            const bool x=c.kind==Cond::UnitTypePassesX || c.kind==Cond::AnyUnitPassesX;
            for(const auto& u:w.units()) {
                if(!u.alive() || u.hp<=Fixed() || !u.type || conditionOwner(u.player)!=(enemy?1:0))continue;
                if(!enemy && !c.wildcard && u.type!=c.type)continue;
                const int coordinate=x?footprintOrigin(u.x,u.type->footX):footprintOrigin(u.z,u.type->footZ);
                // TA stores the line as X>>4 from pixels (0x4fd870 / 0x4fd850).
                if(retailCampaignAxis(coordinate,c.a>>4))c.met=true;
            }
            break;
        }
        default:break; // Event conditions retain their native completion latch.
        }
        emitConditionSound(w,c);
        if(c.victory)victory=bool(victory && c.met);
        else defeat=bool(defeat || c.met);
    }
    // 0x490230 / 0x490360: the first detection starts a 4..-1 countdown; each
    // later poll steps it and the outcome lands when it drops below 0 (~5 s).
    const int detected=victory?1:defeat?-1:0;
    if(endTimer_<0) {
        if(detected) { endTimer_=4; pendingOutcome_=detected; }
    } else if(--endTimer_<0) outcome_=pendingOutcome_;
}

// ---- lockstep hash ---------------------------------------------------------

void MissionScript::foldHash(uint64_t& h) const {
    auto mix = [&](uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    mix(uint64_t(int64_t(outcome_)));
    mix(uint64_t(int64_t(endTimer_))); mix(uint64_t(int64_t(pendingOutcome_))); mix(conditionsOn_);
    // The 16 trigger regions a mission script could arm, seven fields each: no
    // TA mission has a script, so they were always zero. Folded still, so the
    // hash keeps its shape until the next protocol bump takes them out.
    for (int i = 0; i < 16 * 7; ++i) mix(0);
    mix(uint32_t(clock_));
    for(const UnitType* type:playerCommanders_) {
        if(type)for(unsigned char ch:type->id)mix(ch);
        mix(0);
    }
    // Event counters and completion latches must survive lockstep checks.
    for (const Cond& c : conds_) {
        mix(c.met ? 1u : 0u);
        mix(uint32_t(c.remaining));
    }
}

}  // namespace ta::sim
