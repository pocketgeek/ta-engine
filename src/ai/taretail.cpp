#include "ai/taretail.h"

#include "net/lockstep.h"
#include "sim/sim.h"
#include "sim/footprint.h"
#include "sim/taweapons.h"
#include "util/devenv.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace ta::ai {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool armed(const sim::UnitType& t) { return !t.weapons.empty(); }
// An aircraft in flight (not one landed on a pad or the ground).
bool airborne(const sim::Unit& u) { return u.type && u.type->canFly && u.flightGroundMode == 2; }
// Smart: the live enemy unit its current explicit attack order names, or 0.
int attackingTarget(const sim::World& world, const sim::Unit& u, int player) {
    if (u.orders.empty()) return 0;
    const auto& o = u.orders.front();
    if (!o.targetId || o.autoTarget || o.guard || o.load) return 0;
    const sim::Unit* t = world.unit(o.targetId);
    if (!t || !t->alive() || t->player == player || world.allied(t->player, player)) return 0;
    return o.targetId;
}
// Smart: the target at the end of a way round (detours: plain moves, then the Attack).
int detourTarget(const sim::World& world, const sim::Unit& u, int player) {
    if (u.orders.size() < 2) return 0;
    for (size_t i = 0; i + 1 < u.orders.size(); ++i) {
        const auto& o = u.orders[i];
        if (o.targetId || o.patrol || o.guard || o.buildType || o.reclaimFeat || o.repairTarget || o.load || o.unload || o.park) return 0;
    }
    const auto& o = u.orders.back();
    if (!o.targetId || o.autoTarget) return 0;
    const sim::Unit* t = world.unit(o.targetId);
    if (!t || !t->alive() || t->player == player || world.allied(t->player, player)) return 0;
    return o.targetId;
}
// Smart: on a way round (detours): plain moves ahead of its last order, a march or an
// Attack.
bool onWayRound(const sim::Unit& u) {
    if (u.orders.size() < 2) return false;
    for (const auto& o : u.orders)
        if (o.patrol || o.guard || o.buildType || o.reclaimFeat || o.repairTarget || o.load || o.unload || o.park) return false;
    for (size_t i = 0; i + 1 < u.orders.size(); ++i) if (u.orders[i].targetId) return false;
    return true;
}
// A nuclear silo: a stockpile commandfire weapon (Retaliator / Silencer); an anti-nuke:
// a stockpile interceptor (Protector / Fortitude). By their weapons, so a mod's count.
// A building that stands only in water (a shipyard, tidal generator, sonar): the
// FBI minwaterdepth lands in landMinWaterDepth for a structure; minWaterDepth is the
// movement class's, for a mover.
bool waterOnly(const sim::UnitType& t) { return t.landMinWaterDepth > 0 || t.minWaterDepth > 0; }
// The seaplane chain, from the build menus: a platform is a water factory making flyers
// (the Seaplane Platform); a platform builder a constructor that can build one (the
// Advanced Construction Sub); an advanced yard a water factory making such a builder.
bool waterPlatform(const sim::TypeRegistry& reg, const sim::UnitType& f) {
    if (!f.isStructure() || !f.isBuilder || !waterOnly(f)) return false;
    for (const auto& n : reg.buildable(f.id))
        if (const sim::UnitType* o = reg.find(n); o && o->canFly) return true;
    return false;
}
bool platformBuilder(const sim::TypeRegistry& reg, const sim::UnitType& b) {
    if (b.isStructure() || !b.isBuilder) return false;
    for (const auto& n : reg.buildable(b.id))
        if (const sim::UnitType* o = reg.find(n); o && waterPlatform(reg, *o)) return true;
    return false;
}
bool advancedYard(const sim::TypeRegistry& reg, const sim::UnitType& f) {
    if (!f.isStructure() || !f.isBuilder || !waterOnly(f)) return false;
    for (const auto& n : reg.buildable(f.id))
        if (const sim::UnitType* o = reg.find(n); o && platformBuilder(reg, *o)) return true;
    return false;
}
bool nukeSilo(const sim::UnitType& t) {
    return !t.weapons.empty() && t.weapons[0].commandFire && t.weapons[0].hasTaFlag(sim::kWStockpile) &&
           !t.weapons[0].hasTaFlag(sim::kWInterceptor);
}
// Long-range artillery: a structure whose first weapon reaches 2500 px and is no
// stockpiled missile (Big Bertha / Intimidator; Vulcan / Buzzsaw, the costly ones).
bool bigGun(const sim::UnitType& t) {
    return t.isStructure() && !t.weapons.empty() && t.weapons[0].range >= 2500 && t.weapons[0].damage > 0 &&
           !t.weapons[0].hasTaFlag(sim::kWStockpile) && !t.weapons[0].commandFire;
}
bool antiNuke(const sim::UnitType& t) {
    return !t.weapons.empty() && t.weapons[0].hasTaFlag(sim::kWStockpile) && t.weapons[0].hasTaFlag(sim::kWInterceptor);
}
// Retail 0x488f30: a unit's net energy (negative = it makes energy).
float energyNet(const sim::UnitType& t, float windSpeed, float tidal) {
    if (t.energyUse != 0) return t.energyUse;
    if (t.windGenerator > 0) return -t.windGenerator * windSpeed;
    if (t.tidalGenerator > 0) return -t.tidalGenerator * tidal;
    return 0;
}
// The smart levels' reading: as energyNet, but a plant that declares its output as
// EnergyMake with EnergyUse 0 (fusion, geothermal) is a producer too. energyNet keeps
// retail's reading for the retail score.
float smartEnergyNet(const sim::UnitType& t, float windSpeed, float tidal) {
    if (t.energyUse == 0 && t.energyMake > 0 && t.isStructure()) return -t.energyMake;
    return energyNet(t, windSpeed, tidal);
}
bool level2Builder(const sim::UnitType& u) {
    return !u.isStructure() && u.isBuilder && std::find(u.categories.begin(), u.categories.end(), "level2") != u.categories.end();
}
// chooseSmart's kinds (TaRetailBrain::kindOf, Census::have).
enum Kind { Mex, Maker, Energy, Factory, Builder, Other };
constexpr const char* kDifficultyWord[3] = {"easy", "medium", "hard"};
// TA_AILOG (debug builds only: util/devenv.h), read once.
const bool kAiLog = ta::devEnv("TA_AILOG") != nullptr;

}  // namespace

TaRetailBrain::TaRetailBrain(int player, uint32_t gameSeed, const sim::TypeRegistry& registry, int difficulty)
    : player_(player), difficulty_(std::clamp(difficulty, 0, 2)), reg_(registry) {
    // One Park-Miller stream per AI player (docs/retail-ai.md "RNG in lockstep").
    seed_ = (gameSeed ^ (uint32_t(player + 1) * 0x9E3779B9u)) % 2147483647u;
    if (!seed_) seed_ = 1;
    for (const auto& [id, t] : reg_.types()) types_.push_back(&t);   // name-sorted, as retail sorts
    const size_t n = types_.size();
    typeIx_.reserve(n);
    for (size_t i = 0; i < n; ++i) typeIx_.emplace(types_[i], uint32_t(i));
    weight_.assign(n, 100); limit_.assign(n, -1); wlock_.assign(n, 0); llock_.assign(n, 0);
    count_.assign(n, 0); value_.assign(n, 0); base_.assign(n, 0); baseML_.assign(n, 0); baseEL_.assign(n, 0);
    noSiteUntil_.assign(n, 0);
    squadOf_.clear();
    if (kAiLog) std::fprintf(stderr, "ai p%d: TA retail brain, difficulty %d\n", player, difficulty_);
}

uint32_t TaRetailBrain::random(uint32_t n) {
    if (n < 2) return 0;   // 0x4b6c30: no draw
    seed_ = uint32_t((uint64_t(seed_) * 16807u) % 2147483647u);
    return seed_ % n;
}

// The type's place in types_, or types_.size() for one that is not the registry's own.
// (By pointer: this was a binary search comparing unit names, for every unit of every pass.)
size_t TaRetailBrain::typeIndex(const sim::UnitType* t) const {
    const auto it = typeIx_.find(t);
    return it != typeIx_.end() ? size_t(it->second) : types_.size();
}

uint16_t TaRetailBrain::typeFlags(const sim::UnitType& t) const {
    uint16_t f = 0;
    if (!reg_.buildable(t.id).empty()) f |= kHasMenu;
    if (waterPlatform(reg_, t)) f |= kWaterPlatform;
    if (platformBuilder(reg_, t)) f |= kPlatformBuilder;
    if (advancedYard(reg_, t)) f |= kAdvancedYard;
    if (level2Builder(t)) f |= kLevel2Builder;
    for (const auto& n : reg_.buildable(t.id))
        if (const sim::UnitType* o = reg_.find(n); o && o->canFly) { f |= kMakesFlyers; break; }
    return f;
}

// Once, at the first think (the registry and its build menus are fixed for a match).
void TaRetailBrain::buildTypeInfo() {
    const size_t n = types_.size();
    tflags_.assign(n, 0); menu_.assign(n, {}); side_.assign(n, {});
    for (size_t i = 0; i < n; ++i) {
        const sim::UnitType& t = *types_[i];
        tflags_[i] = typeFlags(t);
        side_[i] = lower(t.side);
        for (const auto& name : reg_.buildable(t.id))
            if (const sim::UnitType* o = reg_.find(name)) menu_[i].push_back(o);
    }
}

uint16_t TaRetailBrain::flagsOf(const sim::UnitType& t) const {
    const size_t i = typeIndex(&t);
    return i < tflags_.size() ? tflags_[i] : typeFlags(t);
}

bool TaRetailBrain::builds(const sim::UnitType& t) const { return t.isBuilder && (flagsOf(t) & kHasMenu); }

const std::vector<const sim::UnitType*>& TaRetailBrain::menuOf(const sim::UnitType& t) const {
    const size_t i = typeIndex(&t);
    if (i < menu_.size()) return menu_[i];
    menuScratch_.clear();
    for (const auto& name : reg_.buildable(t.id))
        if (const sim::UnitType* o = reg_.find(name)) menuScratch_.push_back(o);
    return menuScratch_;
}

bool TaRetailBrain::sameSide(const sim::UnitType& a, const sim::UnitType& b) const {
    const size_t i = typeIndex(&a), j = typeIndex(&b);
    if (i < side_.size() && j < side_.size()) return side_[i] == side_[j];
    return lower(a.side) == lower(b.side);
}

int TaRetailBrain::kindOf(const sim::UnitType& t, float windSpeed) const {
    if (t.extractsMetal > 0) return Mex;
    if (t.makesMetal) return Maker;
    if (t.isBuilder && (flagsOf(t) & kHasMenu)) return t.isStructure() ? Factory : Builder;
    if (smartEnergyNet(t, windSpeed, 0.5f) < 0 && !armed(t)) return Energy;   // net use < 0: a producer
    return Other;
}

// One walk of the units for everything chooseSmart counts (TaRetailBrain::Census).
const TaRetailBrain::Census& TaRetailBrain::census(const sim::World& world) {
    if (censusValid_) return census_;
    Census c;
    const float windSpeed = float(world.wind().speed);
    for (const auto& u : world.units()) {
        if (!u.alive() || !u.type) continue;
        const sim::UnitType& t = *u.type;
        if (u.player != player_) {
            if (u.player >= 0 && u.player < world.numPlayers() && !world.allied(u.player, player_) && nukeSilo(t))
                c.enemySilo = true;
            continue;
        }
        const uint16_t f = flagsOf(t);
        // What it has, sites going up included: a second factory is not started while
        // the first is still a frame.
        ++c.have[kindOf(t, windSpeed)];
        // And what its builders are already on their way to build: four builders
        // each choosing "another factory" in one think all went off to build one.
        // Silos and anti-nukes on the way too: two advanced constructors free in one
        // think each put up an anti-nuke where one was wanted (tools/ai_behavior_test).
        for (const auto& o : u.orders)
            if (o.buildType && !(u.buildSiteId && &o == &u.orders.front())) {
                ++c.have[kindOf(*o.buildType, windSpeed)];
                c.silos += nukeSilo(*o.buildType); c.antis += antiNuke(*o.buildType);
            }
        if (f & kPlatformBuilder) c.platBuilder = true;
        if (f & kWaterPlatform) c.plat = true;
        if (f & kLevel2Builder) ++c.level2;
        for (const sim::UnitType* q : u.buildQueue) {
            if (!q) continue;
            const uint16_t qf = flagsOf(*q);
            if (qf & kPlatformBuilder) c.platBuilder = true;
            if (qf & kLevel2Builder) ++c.level2;
        }
        if (t.isStructure() && t.isBuilder && waterOnly(t) && (f & kHasMenu)) {
            if (f & kMakesFlyers) c.platform = true; else c.yard = true;
        }
        if (f & kAdvancedYard) c.advYard = true;
        c.silos += nukeSilo(t); c.antis += antiNuke(t);
        if (bigGun(t)) ++(t.buildCostMetal >= 10000.0f ? c.hugeGuns : c.guns);
    }
    census_ = c;
    censusValid_ = true;
    return census_;
}

int TaRetailBrain::weightOf(const std::string& u) const {
    for (size_t i = 0; i < types_.size(); ++i) if (types_[i]->id == lower(u)) return weight_[i];
    return -1;
}
int TaRetailBrain::limitOf(const std::string& u) const {
    for (size_t i = 0; i < types_.size(); ++i) if (types_[i]->id == lower(u)) return limit_[i];
    return -2;
}
uint32_t TaRetailBrain::noSiteUntilOf(const std::string& u) const {
    for (size_t i = 0; i < types_.size() && i < noSiteUntil_.size(); ++i) if (types_[i]->id == lower(u)) return noSiteUntil_[i];
    return 0;
}

// One profile line (docs/retail-ai.md section 1 grammar).
void TaRetailBrain::applyProfileLine(const std::vector<std::string>& tok, bool& planOn, bool fbiLine) {
    if (tok.empty()) return;
    const std::string cmd = lower(tok[0]);
    if (cmd == "plan") {
        planOn = false;
        for (size_t i = 1; i < tok.size(); ++i) {
            const std::string w = lower(tok[i]);
            if (w == "any" || w == kDifficultyWord[difficulty_]) planOn = true;
        }
        return;
    }
    if (!planOn && !fbiLine) return;
    if ((cmd != "weight" && cmd != "limit") || tok.size() < 2) return;
    const std::string name = lower(tok[1]);
    std::vector<size_t> set;
    bool unit = false;
    for (size_t i = 0; i < types_.size(); ++i)
        if (types_[i]->id == name) { set.push_back(i); unit = true; }
    if (!unit)
        for (size_t i = 0; i < types_.size(); ++i)
            for (const auto& c : types_[i]->categories)
                if (c == name || name == "all") { set.push_back(i); break; }
    if (cmd == "weight") {
        const double f = tok.size() > 2 ? std::atof(tok[2].c_str()) : 0.0;
        for (size_t i : set) {
            if (wlock_[i]) continue;
            weight_[i] = uint8_t(std::clamp(int(std::trunc(double(weight_[i]) * f)), 0, 100));
            if (unit) wlock_[i] = 1;
        }
    } else {
        const int v = tok.size() > 2 ? std::atoi(tok[2].c_str()) : 0;
        for (size_t i : set) {
            if (llock_[i]) continue;
            limit_[i] = v;
            if (unit) llock_[i] = 1;
        }
    }
}

void TaRetailBrain::useProfile(const std::string& text) {
    bool planOn = true;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (auto h = line.find('#'); h != std::string::npos) line.resize(h);
        std::istringstream ls(line);
        std::vector<std::string> tok;
        for (std::string t; ls >> t && tok.size() < 20;) tok.push_back(t);
        applyProfileLine(tok, planOn, false);
    }
    // Then each unit's FBI ai_weight line (0x409f80). FBI ai_limit is never applied
    // in retail (0x40a040 re-reads ai_weight) -- kept as retail.
    for (size_t i = 0; i < types_.size(); ++i) {
        const std::string& w = types_[i]->classicFbi.aiWeight;
        if (w.empty() || wlock_[i]) continue;
        std::istringstream ls(w);
        std::vector<std::string> tok;
        for (std::string t; ls >> t;) tok.push_back(t);
        bool on = true;
        applyProfileLine(tok, on, true);
    }
#ifndef NDEBUG
    // Debug-only harness hook (tools/cartographer_ai_profile_e2e_test.py): TA_RETAIL_WEIGHTS
    // names an output path; each brain writes <path>.p<player> once its profile is applied,
    // one row per type in retail's PrintWeights column layout,
    //     <limit, or n/a> - <weight> = <weight> - '<unit>'
    // (retail's tables are static: the profile's weight is the priority). It only writes a
    // file, so --mpai hashes are the same with it on; a release build reads no variable.
    if (const char* path = ta::devEnv("TA_RETAIL_WEIGHTS"); path && *path) {
        const std::string out = std::string(path) + ".p" + std::to_string(player_);
        if (std::FILE* f = std::fopen(out.c_str(), "w")) {
            std::fprintf(f, "player %d: TA retail brain, difficulty %d\n<limit> - <weight> = <weight> - <unit>\n", player_, difficulty_);
            for (size_t i = 0; i < types_.size(); ++i) {
                char limit[16];
                if (limit_[i] < 0) std::snprintf(limit, sizeof limit, "n/a ");
                else std::snprintf(limit, sizeof limit, "%4d", limit_[i]);
                std::fprintf(f, "%s - %3d = %3d - '%s'\n", limit, weight_[i], weight_[i], types_[i]->id.c_str());
            }
            std::fclose(f);
        } else std::fprintf(stderr, "TA_RETAIL_WEIGHTS: cannot write %s\n", out.c_str());
    }
#endif
}

void TaRetailBrain::buildLattice(const sim::World&) {
    // 0x40a150, RNG order: Random(10), Random(3), Random(sx), Random(sz), then water.
    // E (+0xf9 / +0x105) is uninitialised in retail; treated as 0 (docs [U]).
    land_.sx = int(random(10)) + 8;
    land_.sz = int(random(3)) + 8;
    land_.ox = int(random(uint32_t(land_.sx))) - land_.sx / 2;
    land_.oz = int(random(uint32_t(land_.sz))) - land_.sz / 2;
    water_.sx = int(random(20)) + 8;
    water_.sz = int(random(3)) + 8;
    water_.ox = int(random(uint32_t(water_.sx))) - water_.sx / 2;
    water_.oz = int(random(uint32_t(water_.sz))) - water_.sz / 2;
    latticeBuilt_ = true;
}

void TaRetailBrain::cache(const sim::World& world) {
    std::fill(count_.begin(), count_.end(), 0);
    buildCapable_ = 0;
    double sw = 0, sx = 0, sz = 0;
    for (const auto& u : world.units()) {
        if (!u.alive() || !u.type || u.player != player_ || u.underConstruction) continue;
        const size_t i = typeIndex(u.type);
        if (i < count_.size()) ++count_[i];
        const bool b = builds(*u.type);
        if (b) ++buildCapable_;
        const int w = (u.type->isStructure() ? 40 : 0) + (b ? 20 : 0);
        sw += w; sx += w * double(u.x.toFloat()); sz += w * double(u.z.toFloat());
    }
    haveBase_ = sw > 0;
    if (haveBase_) { baseX_ = float(sx / sw); baseZ_ = float(sz / sw); }
    else { baseX_ = baseZ_ = 0; }
}

void TaRetailBrain::tables(const sim::World& world) {
    const auto& P = world.player(player_);
    const float windSpeed = float(world.wind().speed);
    const float tidal = 0.5f;
    const int maxUnits = 250;
    for (size_t i = 0; i < types_.size(); ++i) {
        const sim::UnitType& t = *types_[i];
        const int c = count_[i];
        const float eNet = energyNet(t, windSpeed, tidal);
        int s = (t.extractsMetal != 0 ? 11 : 1) + (t.makesMetal ? 10 : 0) + (eNet < 0 ? 10 : 0);
        s = int(std::trunc(double(s) + 0.01 * t.buildCostMetal));
        s = int(std::trunc(double(s) + 0.002 * t.buildCostEnergy));
        int w = armed(t) ? 11 : 1;
        for (const auto& wp : t.weapons) if (wp.taId > 0) w += wp.range / 100 + wp.damage / 40 + 5;
        value_[i] = int8_t(std::clamp(s + std::clamp(w, -100, 100), -100, 100));
        int g = (armed(t) ? 21 : 1) + (t.isBuilder && c < 3 ? 30 : 0) + (eNet < 0 ? 50 : 0) +
                (t.extractsMetal != 0 ? 50 : 0) + (t.makesMetal ? 25 : 0) + (t.canFly ? 40 : 0) +
                (t.sonar != 0 ? 15 : 0) + (t.radar != 0 ? 5 : 0);
        int v = int(std::trunc(double(g) + std::clamp(double(t.energyMake), 0.0, 30.0)));
        if (c == 0) v *= 4;
        if (c == 1) v *= 2;
        if (t.landMinWaterDepth >= 0) v *= 3;
        if (P.unitCount > maxUnits / 2) v += value_[i] / 2;
        if (t.canTransport || t.classicFbi.isFeature) v = 0;
        if (t.windGenerator != 0 && world.wind().maximum < 2500) v = 0;
        base_[i] = int8_t(std::min(v, 100));
        baseML_[i] = int8_t(std::trunc(std::clamp((t.extractsMetal != 0 ? 100.0 : 0.0) + (t.makesMetal ? 25.0 : 0.0) -
                                                  0.02 * t.buildCostMetal, 0.0, 100.0)));
        baseEL_[i] = int8_t(std::trunc(std::clamp(-0.0025 * t.buildCostEnergy - 5.0 * eNet, 0.0, 100.0)));
    }
}

int TaRetailBrain::score(const sim::World& world, size_t i) const {
    const auto& b = world.player(player_).books;
    const float eStored = b.stored[0], mStored = b.stored[1];
    if (eStored < 50 || mStored < 25) return 0;
    // TotalA.exe 0x40bb70..0x40bbaa: in scenario mode 1 (0x435100 == 1, a campaign
    // mission) a type with downloadable=1 (type+0x241 bit 0x20) scores 0, so the AI
    // never builds the add-on units (docs/retail-ai.md section 2).
    if (campaign_ && i < types_.size() && types_[i]->downloadable) return 0;
    int E = int(std::trunc(std::max(0.0f, (std::min(b.cap[0], 1000.0f) - eStored) * 0.125f)));
    int M = int(std::trunc(std::max(0.0f, (std::min(b.cap[1], 500.0f) - mStored) * 0.25f)));
    if (b.income[0] - b.expense[0] < 1) E += 20;
    if (b.income[1] - b.expense[1] < 1) M += 20;
    if (b.income[0] < 50) E += 100; else if (b.income[0] < 200) E += 10;
    if (b.income[1] < 3) M += 100; else if (b.income[1] < 5) M += 20;
    M = std::clamp(M, 0, 100);
    E = std::clamp(E - M, 0, 100);
    const int G = std::max(0, 100 - M - E);
    if (!(limit_[i] == -1 || count_[i] < limit_[i])) return 0;
    return int(std::trunc(double(G * base_[i] + M * baseML_[i] + E * baseEL_[i]) * weight_[i] / 10000.0));
}

// The engine levels' pick (smart_). Needs before wants, in this order: two
// extractors, an energy producer, a factory; then metal or energy whichever is
// running short (income at or below spending with the store under a quarter);
// another factory as income grows; a factory makes constructors until there are
// enough. Everything else is retail's weighted score. Nothing that would take
// more than ~40 s of current income to pay for, so a big project never hangs the
// economy, and no type that recently found no site.
const sim::UnitType* TaRetailBrain::chooseSmart(const sim::World& world, const sim::UnitType* builder) {
    const auto& b = world.player(player_).books;
    const float eSt = b.stored[0], mSt = b.stored[1];
    const float eCap = std::max(1.0f, b.cap[0]), mCap = std::max(1.0f, b.cap[1]);
    const float eIn = b.income[0], mIn = b.income[1], eEx = b.expense[0], mEx = b.expense[1];
    const float windSpeed = float(world.wind().speed);
    const bool factory = builder->isStructure();
    auto kindOf = [&](const sim::UnitType& t) { return Kind(this->kindOf(t, windSpeed)); };
    // What it has (TaRetailBrain::Census), counted once for the whole think.
    const Census& cs = census(world);
    const int* have = cs.have;
    const std::vector<const sim::UnitType*>& menu = menuOf(*builder);
    auto affordable = [&](const sim::UnitType& t) {
        const float needM = std::max(0.0f, t.buildCostMetal - mSt), needE = std::max(0.0f, t.buildCostEnergy - eSt);
        return needM <= 40.0f * std::max(0.3f, mIn) && needE <= 40.0f * std::max(5.0f, eIn);
    };
    std::vector<std::pair<const sim::UnitType*, int>> cand;   // type, retail score
    for (const sim::UnitType* t : menu) {
        if (!sameSide(*t, *builder)) continue;
        const size_t i = typeIndex(t);
        if (i >= types_.size() || now_ < noSiteUntil_[i]) continue;
        if (campaign_ && t->downloadable) continue;
        if (!(limit_[i] == -1 || count_[i] < limit_[i])) continue;
        if (t->canTransport || t->classicFbi.isFeature) continue;
        if (t->windGenerator != 0 && world.wind().maximum < 2500) continue;
        if (!affordable(*t)) continue;
        cand.push_back({t, score(world, i)});
    }
    if (cand.empty()) return nullptr;
    // The kind wanted, else nothing forced; within a kind the most productive extractor,
    // else the cheapest.
    auto pick = [&](Kind k) -> const sim::UnitType* {
        const sim::UnitType* best = nullptr;
        for (const auto& [t, s] : cand) {
            (void)s;
            if (kindOf(*t) != k) continue;
            if (!best) { best = t; continue; }
            // A first factory makes ground units (its first unit cannot fly): cheaper to
            // feed, and its constructors build the base. An aircraft plant later.
            if (k == Factory && have[Factory] == 0) {
                auto ground = [&](const sim::UnitType* f) {
                    for (const sim::UnitType* o : menuOf(*f))
                        if (!o->canFly && o->landMinWaterDepth <= 0) return true;
                    return false;
                };
                if (ground(t) != ground(best)) { if (ground(t)) best = t; continue; }
            }
            // Power: the most energy for its cost among those affordable (fusion once the
            // income pays for it -- a 20-energy solar did nothing for a base using a
            // thousand a second, whose extractors then shut off for want of energy).
            if (k == Energy) {
                auto perCost = [&](const sim::UnitType* e) {
                    return -smartEnergyNet(*e, windSpeed, 0.5f) / std::max(1.0f, e->buildCostMetal + e->buildCostEnergy / 60.0f);
                };
                if (perCost(t) > perCost(best)) best = t;
                continue;
            }
            if (k == Mex ? t->extractsMetal > best->extractsMetal ||
                               (t->extractsMetal == best->extractsMetal && t->buildCostMetal < best->buildCostMetal)
                         : t->buildCostMetal + t->buildCostEnergy / 60 < best->buildCostMetal + best->buildCostEnergy / 60)
                best = t;
        }
        return best;
    };
    const bool metalShort = (mSt < 0.25f * mCap && mIn <= mEx + 0.5f) || mIn < 3.0f;
    // Both stores nearly full: the income is not being spent -- more build power.
    const bool overflowing = mSt > 0.8f * mCap && eSt > 0.8f * eCap;
    // Short also whenever the store is nearly empty: use swings (factories, extractors
    // that switch off at zero and on again), and income a hair over use read as fine.
    // And, in a rich economy (40+ metal a second), short ahead of time while energy income
    // is under ten times metal income: what TA's extractors, factories and makers burn at
    // that metal. A rich metal map ran its income up to 150 a second on 700 energy and
    // then stalled -- extractors off for want of energy -- every few seconds; this has the
    // advanced constructors put up fusion. (Below 40 it held the first shipyard back.)
    const bool energyShort = (eSt < 0.25f * eCap && eIn <= eEx + 5.0f) || eIn < 30.0f ||
                             (mIn >= 40.0f && eIn < 10.0f * mIn);
    const sim::UnitType* t = nullptr;
    if (factory) {
        const int wantBuilders = std::clamp(2 + int(mIn / 6.0f) + (overflowing ? 2 : 0), 2, 10);
        // The seaplane chain: a yard that makes a platform builder makes one while the AI
        // has none and no platform (queued ones count).
        if (!cs.platBuilder && !cs.plat && mIn >= 20.0f)
            for (const auto& [c, s] : cand) { (void)s; if (flagsOf(*c) & kPlatformBuilder) return c; }
        // Hard / Absurd: two advanced constructors (category LEVEL2) once metal income
        // reaches 15 a second -- only they build the Berthas, silos and anti-nukes, and
        // the cheapest-first pick below made level-1 ones for good. Those queued in a
        // factory count.
        if ((artillery_ || nukes_ || antiNukes_) && mIn >= 15.0f && cs.level2 < 2)
            for (const auto& [c, s] : cand) { (void)s; if (flagsOf(*c) & kLevel2Builder) return c; }
        if (have[Builder] < wantBuilders) t = pick(Builder);
        if (!t) {   // the army: retail's weighted pick over what it can afford, no economy kinds
            int total = 0;
            for (const auto& [c, s] : cand) {
                if (s <= 0 || kindOf(*c) != Other) continue;
                total += s;
                if (int(random(uint32_t(total))) < s) t = c;
            }
        }
        // Nothing scored (the profile's weights can rule most out): a factory is not
        // left idle while the stores fill -- any armed unit it can afford, at random.
        if (!t) {
            std::vector<const sim::UnitType*> armedOnes;
            for (const auto& [c, s] : cand) { (void)s; if (armed(*c) && kindOf(*c) == Other) armedOnes.push_back(c); }
            if (!armedOnes.empty()) t = armedOnes[size_t(random(uint32_t(armedOnes.size())))];
        }
        return t;
    }
    if (have[Mex] < 2) t = pick(Mex);
    if (!t && have[Energy] < 1) t = pick(Energy);
    if (!t && have[Factory] < 1 && have[Mex] >= 2) t = pick(Factory);
    if (!t && metalShort) t = pick(Mex);
    if (!t && metalShort && !energyShort && eSt > 0.5f * eCap) t = pick(Maker);
    if (!t && energyShort) t = pick(Energy);
    if (!t && have[Factory] < 1 + int(mIn / 12.0f)) t = pick(Factory);
    if (!t && overflowing && have[Factory] < 2 + int(mIn / 8.0f)) t = pick(Factory);
    if (t) return t;
    // Water factories from builders that get to the water (smart): a flyer, a hover,
    // an amphibious or a naval constructor builds the first shipyard -- on a shelving
    // shore the land constructors reach none -- and an advanced construction sub, the
    // only builder of one, a seaplane platform (the seaplanes' factory) once the base runs
    // three factories on 20 metal a second.
    {
        const bool reachesWater = builder->canFly || builder->canHover || builder->amphibious ||
                                  builder->floater || waterOnly(*builder);
        const bool haveYard = cs.yard, havePlatform = cs.platform;
        const sim::UnitType* yard = nullptr; const sim::UnitType* platform = nullptr;
        for (const sim::UnitType* c : menu) {
            const uint16_t cf = flagsOf(*c);
            if (!sameSide(*c, *builder) || !c->isStructure() || !c->isBuilder || !waterOnly(*c) ||
                !(cf & kHasMenu) || !affordable(*c)) continue;
            const size_t i = typeIndex(c);
            if (i < types_.size() && now_ < noSiteUntil_[i]) continue;
            if (cf & kMakesFlyers) { if (!platform) platform = c; }
            else if (!yard) yard = c;
        }
        if (reachesWater && yard && !haveYard && have[Factory] >= 2) return yard;
        // The advanced yard (the seaplane chain's middle step): once a yard stands and the
        // base makes 25 metal a second, if there is none.
        if (haveYard && mIn >= 25.0f && !cs.advYard)
            for (const sim::UnitType* c : menu)
                if ((flagsOf(*c) & kAdvancedYard) && affordable(*c)) {
                    const size_t i = typeIndex(c);
                    if (i < types_.size() && now_ < noSiteUntil_[i]) continue;
                    return c;
                }
        if (platform && !havePlatform && have[Factory] >= 3 && mIn >= 20.0f) return platform;
    }
    // Hard / Absurd (nukes_): a strong economy adds anti-nukes -- one, two once an enemy
    // has a silo -- and then a silo of its own. Outside the profile's limits (retail's
    // say Limit 0) but within the same affordability test.
    if ((nukes_ || antiNukes_) && have[Factory] >= 2 && mIn >= 20.0f && eIn >= 800.0f) {
        const int mySilos = cs.silos, myAnti = cs.antis;
        const bool enemySilo = cs.enemySilo;
        const sim::UnitType* silo = nullptr; const sim::UnitType* anti = nullptr;
        for (const sim::UnitType* c : menu) {
            if (!sameSide(*c, *builder)) continue;
            // 90 s of income, as the artillery below: an anti-nuke's 88000 energy never
            // passed the 40 s test, so a silo always came first.
            const float needM = std::max(0.0f, c->buildCostMetal - mSt), needE = std::max(0.0f, c->buildCostEnergy - eSt);
            if (needM > 90.0f * mIn || needE > 90.0f * eIn) continue;
            const size_t i = typeIndex(c);
            if (i < types_.size() && now_ < noSiteUntil_[i]) continue;
            if (nukeSilo(*c) && !silo) silo = c;
            if (antiNuke(*c) && !anti) anti = c;
        }
        if (antiNukes_ && anti && myAnti < (enemySilo ? 2 : 1)) return anti;
        if (nukes_ && silo && mySilos < 1) return silo;
    }
    // Hard / Absurd: long-range artillery once the economy carries it -- Big Bertha /
    // Intimidator (1, plus one per 25 metal a second, at most 3), and one Vulcan /
    // Buzzsaw (10000+ metal) past 60 metal and 1500 energy a second. Retail's profiles
    // keep these to a few or none; an hour of 10 Absurd AIs built not one. They get
    // 90 s of income to pay for themselves rather than 40.
    if (artillery_ && have[Factory] >= 2 && mIn >= 15.0f && eIn >= 400.0f) {
        const int guns = cs.guns, huge = cs.hugeGuns;
        const int wantGuns = std::min(3, 1 + int(mIn / 25.0f));
        const sim::UnitType* gun = nullptr; const sim::UnitType* hugeGun = nullptr;
        for (const sim::UnitType* c : menu) {
            if (!sameSide(*c, *builder) || !bigGun(*c)) continue;
            const float needM = std::max(0.0f, c->buildCostMetal - mSt), needE = std::max(0.0f, c->buildCostEnergy - eSt);
            if (needM > 90.0f * mIn || needE > 90.0f * eIn) continue;
            const size_t i = typeIndex(c);
            if (i < types_.size() && now_ < noSiteUntil_[i]) continue;
            if (c->buildCostMetal >= 10000.0f) { if (!hugeGun) hugeGun = c; }
            else if (!gun) gun = c;
        }
        if (gun && guns < wantGuns) return gun;
        if (hugeGun && huge < 1 && mIn >= 60.0f && eIn >= 1500.0f) return hugeGun;
    }
    int total = 0;
    for (const auto& [c, s] : cand) {
        if (s <= 0) continue;
        total += s;
        if (int(random(uint32_t(total))) < s) t = c;
    }
    return t;
}

const sim::UnitType* TaRetailBrain::choose(const sim::World& world, const sim::UnitType* builder) {
    if (smart_) return chooseSmart(world, builder);
    const sim::UnitType* choice = nullptr;
    int total = 0;
    for (const sim::UnitType* t : menuOf(*builder)) {
        const size_t i = typeIndex(t);
        if (i >= types_.size()) continue;
        const int s = score(world, i);
        if (s <= 0) continue;
        total += s;
        if (int(random(uint32_t(total))) < s) choice = t;
    }
    if (choice && !sameSide(*choice, *builder)) choice = nullptr;   // no cross-side builds
    return choice;
}

TaRetailBrain::SiteBox TaRetailBrain::boxOf(float x, float z, const sim::UnitType& u) {
    const float hx = float(u.footX) * 8.0f, hz = float(u.footZ) * 8.0f;
    return SiteBox{x - hx, z - hz, x + hx, z + hz};
}

// A factory's zone: the box 2 cells wider all round plus its door -- a TA factory lets
// its output out of its south (+z) side, buildings never turn -- a lane its width
// running 10 cells on. A water factory's yard is open on every side (all C cells) and
// its ships are up to 6 cells wide: its margin is its widest output plus 2 cells all
// round, and no lane. The 2 cells let floating buildings ring a shipyard with gaps
// a destroyer could not pass.
void TaRetailBrain::zoneOf(const sim::World& world, float x, float z, const sim::UnitType& u, std::vector<SiteBox>& out) {
    if (waterOnly(u)) {
        int foot = 0;
        for (const sim::UnitType* o : exitOutputs(world, u)) foot = std::max({foot, o->footX, o->footZ});
        const float m = float(std::max(foot, 0) + 2) * 16.0f;
        const float hx = float(u.footX) * 8.0f + m, hz = float(u.footZ) * 8.0f + m;
        out.push_back({x - hx, z - hz, x + hx, z + hz});
        return;
    }
    const float hx = float(u.footX) * 8.0f + 32.0f, hz = float(u.footZ) * 8.0f + 32.0f;
    out.push_back({x - hx, z - hz, x + hx, z + hz});
    out.push_back({x - hx, z, x + hx, z + hz + 160.0f});
}

void TaRetailBrain::noteSite(const sim::World& world, const sim::UnitType& t, float x, float z) {
    if (!smart_ || !boxesValid_) return;
    const SiteBox b = boxOf(x, z, t);
    pending_.push_back(b);
    standing_.push_back(b);
    if (builds(t)) {
        zoneOf(world, x, z, t, keepOut_);
        factories_.push_back({&t, x, z, -1});
    } else keepOut_.push_back(b);
}

void TaRetailBrain::siteBoxes(const sim::World& world) {
    if (boxesValid_) return;
    boxesValid_ = true;
    keepOut_.clear(); standing_.clear(); pending_.clear(); factories_.clear();
    if (!smart_) return;
    for (const auto& u : world.units()) {
        if (!u.alive() || !u.type || !u.type->isStructure()) continue;
        const SiteBox b = boxOf(u.x.toFloat(), u.z.toFloat(), *u.type);
        standing_.push_back(b);
        if (builds(*u.type)) {
            zoneOf(world, u.x.toFloat(), u.z.toFloat(), *u.type, keepOut_);
            if (u.player == player_) factories_.push_back({u.type, u.x.toFloat(), u.z.toFloat(), -1, !u.underConstruction});
        } else keepOut_.push_back(b);
    }
    // The sites builders were sent to and have not begun: they stand there soon.
    for (const auto& [id, is] : issued_) {
        const sim::Unit* b = world.unit(id);
        if (!b || !b->alive() || b->buildSiteId || !is.type) continue;
        if (std::none_of(b->orders.begin(), b->orders.end(), [&](const sim::Order& o) { return o.buildType == is.type; })) continue;
        noteSite(world, *is.type, is.x, is.z);
    }
}

const std::vector<const sim::UnitType*>& TaRetailBrain::exitOutputs(const sim::World& world, const sim::UnitType& f) {
    if (const auto it = exitOuts_.find(&f); it != exitOuts_.end()) return it->second;
    std::vector<const sim::UnitType*> outs;
    std::vector<const sim::NavGrid*> grids;
    for (const sim::UnitType* o : menuOf(f)) {
        if (o->isStructure() || o->canFly) continue;
        const sim::NavGrid* g = &world.navFor(o);
        const int foot = std::max(o->footX, o->footZ);
        const auto at = std::find(grids.begin(), grids.end(), g);
        if (at == grids.end()) { grids.push_back(g); outs.push_back(o); continue; }
        // A transport only where nothing else uses that grid: armsy and corsy list a
        // 6-cell transport ship, which the AI seldom builds, and sizing the yard's water
        // for it refused every inlet its 4-cell destroyers and constructors get out of.
        const sim::UnitType*& cur = outs[size_t(at - grids.begin())];
        const bool tO = o->transportCap > 0, tCur = cur->transportCap > 0;
        if ((tCur && !tO) || (tO == tCur && foot > std::max(cur->footX, cur->footZ))) cur = o;
    }
    return exitOuts_.emplace(&f, std::move(outs)).first->second;
}

TaRetailBrain::Flood TaRetailBrain::flood(const sim::World& world, const sim::UnitType& mover, const sim::UnitType* yard,
                                          float x, float z, const SiteBox* extra, int doorRing, int need,
                                          const std::pair<float, float>* from) const {
    Flood r;
    const sim::NavGrid& g = world.navFor(&mover);
    if (g.empty()) { r.open = true; return r; }
    const int foot = std::clamp(std::max(mover.footX, mover.footZ), 1, 15);
    // The source in cells: the yard's footprint, or the mover's own.
    int sx0, sz0, sw, sh;
    if (yard) {
        sx0 = sim::footprintOrigin(x, yard->footX); sz0 = sim::footprintOrigin(z, yard->footZ);
        sw = yard->footX; sh = yard->footZ;
    } else {
        sx0 = sim::footprintCell(x, foot) - foot / 2; sz0 = sim::footprintCell(z, foot) - foot / 2;
        sw = sh = foot;
    }
    // Out is 20 cells clear: a pocket of a few hundred cells reaches 10 (one at Luschaven
    // held a vehicle plant's 3-cell output for 40 minutes), seldom 20.
    const int half = yard ? 24 : 32, kEscape = 20;
    const int wx0 = sx0 - half, wz0 = sz0 - half, W = sw + 2 * half, H = sh + 2 * half;
    const bool yardOk = yard && yard->yardMap.size() == size_t(sw) * size_t(sh);
    // Walkable cells, then (as NavGrid's clearance) the side of the open square each
    // is the min corner of: a mover fits centred on c when the square at c - foot/2
    // is foot wide. The yard's own cells are open where its yard map lets units by
    // (what World::blockCells leaves open), whatever stands there now.
    std::vector<uint8_t> clr(size_t(W) * size_t(H), 0);
    for (int lz = 0; lz < H; ++lz)
        for (int lx = 0; lx < W; ++lx) {
            const int gx = wx0 + lx, gz = wz0 + lz;
            bool ok;
            if (yard && gx >= sx0 && gx < sx0 + sw && gz >= sz0 && gz < sz0 + sh) {
                if (!yardOk) ok = false;
                else {
                    const char c = yard->yardMap[size_t(gz - sz0) * size_t(sw) + size_t(gx - sx0)];
                    ok = !(sim::retailYardAlwaysBlocks(c) || c == 'O') && g.terrainWalkable(gx, gz);
                }
            } else {
                ok = g.walkable(gx, gz);
                const float cx = float(gx * 16 + 8), cz = float(gz * 16 + 8);
                auto in = [&](const SiteBox& b) { return cx > b.x0 && cx < b.x1 && cz > b.z0 && cz < b.z1; };
                if (ok && extra && in(*extra)) ok = false;
                for (size_t k = 0; ok && k < pending_.size(); ++k) if (in(pending_[k])) ok = false;
            }
            clr[size_t(lz) * size_t(W) + size_t(lx)] = ok ? 1 : 0;
        }
    for (int lz = H - 1; lz >= 0; --lz)
        for (int lx = W - 1; lx >= 0; --lx) {
            const size_t i = size_t(lz) * size_t(W) + size_t(lx);
            if (!clr[i]) continue;
            const int rgt = lx + 1 < W ? clr[i + 1] : 0, up = lz + 1 < H ? clr[i + size_t(W)] : 0;
            const int ru = lx + 1 < W && lz + 1 < H ? clr[i + size_t(W) + 1] : 0;
            clr[i] = uint8_t(std::min(15, 1 + std::min({rgt, up, ru})));
        }
    auto fits = [&](int lx, int lz) {
        const int bx = lx - foot / 2, bz = lz - foot / 2;
        return bx >= 0 && bz >= 0 && bx + foot <= W && bz + foot <= H && clr[size_t(bz) * size_t(W) + size_t(bx)] >= foot;
    };
    // How far a cell is outside the source (Chebyshev, cells).
    auto clearOf = [&](int lx, int lz) {
        const int gx = wx0 + lx, gz = wz0 + lz;
        const int dx = std::max({sx0 - gx, gx - (sx0 + sw - 1), 0}), dz = std::max({sz0 - gz, gz - (sz0 + sh - 1), 0});
        return std::max(dx, dz);
    };
    std::vector<uint8_t> seen(clr.size(), 0);
    std::vector<int> queue;
    // Seeds: a yard's output starts at its centre -- the place nearest it where the
    // mover's whole body is on the yard (an open corner cell with open ground beside it
    // is not the pad); a mobile source anywhere within 2 cells of it (shoved off the
    // cell it fits).
    if (yard) {
        int best = -1, bestD = 0;
        const int f0 = foot / 2;
        // In cells relative to the window, doubled: the yard's centre, or `from`.
        const int ox = from ? 2 * (sim::footprintCell(from->first, foot) - wx0) : 2 * half + sw - 1;
        const int oz = from ? 2 * (sim::footprintCell(from->second, foot) - wz0) : 2 * half + sh - 1;
        for (int lz = half + f0; lz + (foot - f0) <= half + sh; ++lz)
            for (int lx = half + f0; lx + (foot - f0) <= half + sw; ++lx) {
                if (!fits(lx, lz)) continue;
                const int dx = 2 * lx - ox, dz = 2 * lz - oz, d = dx * dx + dz * dz;
                if (best < 0 || d < bestD) { best = lz * W + lx; bestD = d; }
            }
        if (best >= 0) { seen[size_t(best)] = 1; queue.push_back(best); }
    } else
        for (int lz = half - 2; lz < half + sh + 2; ++lz)
            for (int lx = half - 2; lx < half + sw + 2; ++lx)
                if (fits(lx, lz)) { seen[size_t(lz) * size_t(W) + size_t(lx)] = 1; queue.push_back(lz * W + lx); }
    if (queue.empty()) { r.open = true; return r; }   // nothing fits there at all: not this test's to judge
    if (need < 0) need = yard && waterOnly(*yard) ? W * H / 4 : 300;
    auto point = [&](int g0) { return float(g0 * 16 + (foot % 2 ? 8 : 0)); };
    for (size_t head = 0; head < queue.size(); ++head) {
        const int lx = queue[head] % W, lz = queue[head] / W;
        ++r.seen;
        const int d = clearOf(lx, lz);
        if (!r.escaped && d >= kEscape) { r.escaped = true; r.escCX = wx0 + lx; r.escCZ = wz0 + lz; }
        if (doorRing > 0 && !r.door && d >= doorRing) { r.door = true; r.doorX = point(wx0 + lx); r.doorZ = point(wz0 + lz); }
        if (r.escaped && r.seen >= need && (doorRing <= 0 || r.door)) break;
        static constexpr int kDx[4] = {1, -1, 0, 0}, kDz[4] = {0, 0, 1, -1};
        for (int k = 0; k < 4; ++k) {
            const int nx = lx + kDx[k], nz = lz + kDz[k];
            if (nx < 0 || nz < 0 || nx >= W || nz >= H) continue;
            const size_t ni = size_t(nz) * size_t(W) + size_t(nx);
            if (seen[ni] || !fits(nx, nz)) continue;
            seen[ni] = 1;
            queue.push_back(nz * W + nx);
        }
    }
    r.open = r.escaped && r.seen >= need;
    return r;
}

bool TaRetailBrain::roomBeyond(const sim::World& world, const sim::UnitType& mover, int cx, int cz,
                               const SiteBox* extra) const {
    const sim::NavGrid& g = world.navFor(&mover);
    const int foot = std::clamp(std::max(mover.footX, mover.footZ), 1, 15);
    constexpr int R = 64, S = 2 * R + 1, kRoom = 2500;
    // The body centred on cell (x, z) clear of a box (by its cells, as flood()).
    auto clearOf = [&](const SiteBox& b, int x, int z) {
        const float x0 = float((x - foot / 2) * 16), z0 = float((z - foot / 2) * 16);
        const float x1 = x0 + float(foot * 16), z1 = z0 + float(foot * 16);
        return !(x0 + 8 < b.x1 && b.x0 < x1 - 8 && z0 + 8 < b.z1 && b.z0 < z1 - 8);
    };
    auto fits = [&](int x, int z) {
        if (!g.fits(x, z, foot) || (extra && !clearOf(*extra, x, z))) return false;
        for (const SiteBox& b : pending_) if (!clearOf(b, x, z)) return false;
        return true;
    };
    std::vector<uint8_t> seen(size_t(S) * size_t(S), 0);
    std::vector<int> queue{R * S + R};
    seen[size_t(R * S + R)] = 1;
    for (size_t head = 0; head < queue.size(); ++head) {
        if (int(head) >= kRoom) return true;
        const int lx = queue[head] % S, lz = queue[head] / S;
        static constexpr int kDx[4] = {1, -1, 0, 0}, kDz[4] = {0, 0, 1, -1};
        for (int k = 0; k < 4; ++k) {
            const int nx = lx + kDx[k], nz = lz + kDz[k];
            if (nx < 0 || nz < 0 || nx >= S || nz >= S) return true;   // 64 cells out
            const size_t ni = size_t(nz) * size_t(S) + size_t(nx);
            if (seen[ni] || !fits(cx - R + nx, cz - R + nz)) continue;
            seen[ni] = 1;
            queue.push_back(nz * S + nx);
        }
    }
    return false;
}

// Smart: a builder that cannot path to the base centre either has room where it is (a
// naval builder, one across the water: kElsewhere) or is shut in (kTrapped). Its
// failures are its own: a constructor shut in beside its plant made every search fail
// the reach test, and each failure blocked that type for every builder for a minute --
// one AI chose nothing 6000 times and stopped at two extractors.
int TaRetailBrain::builderReach(const sim::World& world, const sim::Unit& u) {
    if (const auto it = reach_.find(u.id); it != reach_.end()) return it->second;
    int r = kReachBase;
    // A water-only builder gets to the base only if the base centre is water it can
    // float on: pathExists takes a goal it cannot stand on as the nearest cell it can,
    // up to 24 cells off, so a coastal base counted as in reach for a naval builder and
    // it patrolled between its yards and the shore.
    const bool dryBase = u.type && waterOnly(*u.type) &&
        !world.navFor(u.type).terrainWalkable(int(baseX_) / 16, int(baseZ_) / 16);
    if (smart_ && haveBase_ && u.type && !u.type->canFly && !u.embarked() &&
        (dryBase || !world.pathExists(u.type, baseX_, baseZ_, u.x.toFloat(), u.z.toFloat()))) {
        siteBoxes(world);
        r = flood(world, *u.type, nullptr, u.x.toFloat(), u.z.toFloat(), nullptr, 0).open ? kElsewhere : kTrapped;
    }
    reach_.emplace(u.id, r);
    return r;
}

bool TaRetailBrain::doorPoint(const sim::World& world, const sim::Unit& u, float& x, float& z) {
    if (!u.type) return false;
    siteBoxes(world);
    const float ux = u.x.toFloat(), uz = u.z.toFloat();
    const int foot = std::clamp(std::max(u.type->footX, u.type->footZ), 1, 15);
    for (const OwnFactory& f : factories_) {
        SiteBox b = boxOf(f.x, f.z, *f.type);
        const float m = 32.0f + float(foot) * 8.0f;   // the footprint and 2 cells, by the unit's half size
        if (ux < b.x0 - m || ux > b.x1 + m || uz < b.z0 - m || uz > b.z1 + m) continue;
        const Flood fl = flood(world, *u.type, f.type, f.x, f.z, nullptr, foot / 2 + 2);
        if (!fl.door) continue;
        x = fl.doorX; z = fl.doorZ;
        return true;
    }
    return false;
}

bool TaRetailBrain::inFactory(const sim::World& world, const sim::Unit& u, float& x, float& z) {
    if (!smart_ || !u.type || u.type->canFly || u.type->isStructure() || u.embarked() || u.underConstruction) return false;
    if (const auto it = doorAt_.find(u.id); it != doorAt_.end()) {
        x = it->second.x; z = it->second.z;
        return it->second.in;
    }
    siteBoxes(world);
    DoorAt d{false, 0, 0};
    const float ux = u.x.toFloat(), uz = u.z.toFloat();
    const int foot = std::clamp(std::max(u.type->footX, u.type->footZ), 1, 15);
    for (const OwnFactory& f : factories_) {
        // Its centre on the footprint of a finished one (one beside it, or by a site,
        // is in no lane; sent to the door, a Commander at work was pulled off it).
        const SiteBox b = boxOf(f.x, f.z, *f.type);
        if (!f.built || ux <= b.x0 || ux >= b.x1 || uz <= b.z0 || uz >= b.z1) continue;
        // The way out nearest where it stands: from the pad's centre, a ship on the
        // shipyard's north edge was sent west past the corner and held there.
        const std::pair<float, float> at{ux, uz};
        const Flood fl = flood(world, *u.type, f.type, f.x, f.z, nullptr, foot / 2 + 2, -1, &at);
        if (!fl.door) continue;
        d = {true, fl.doorX, fl.doorZ};
        break;
    }
    doorAt_.emplace(u.id, d);
    x = d.x; z = d.z;
    return d.in;
}

bool TaRetailBrain::exitFirst(const sim::World& world, const sim::Unit& u, const CommandSink& sink) {
    float x, z;
    if (!inFactory(world, u, x, z)) return false;
    // At the head of its list, the rest left as it is (Ctrl, TotalA.exe 4d7a09 -> 4d7750).
    net::Command c; c.kind = net::Cmd::Move; c.player = uint8_t(player_); c.unitId = u.id; c.x = x; c.z = z;
    c.queue = net::kQueueFront;
    sink(c);
    return true;
}

void TaRetailBrain::clearYards(const sim::World& world, const CommandSink& sink) {
    siteBoxes(world);
    if (factories_.empty()) return;
    for (const auto& u : world.units()) {
        if (!u.alive() || u.player != player_ || !u.type || u.type->isStructure() || u.type->canFly) continue;
        // Idle, or held by the mover (bodyBlockStreak: its step refused), not building
        // there (a constructor helping its plant stands still with an order on purpose).
        if (u.buildSiteId || (!u.orders.empty() && u.bodyBlockStreak < 2)) continue;
        float x, z;
        if (!inFactory(world, u, x, z)) continue;
        // Sent out under 450 ticks ago, or on its way out (a Move to the door in its queue).
        if (const auto it = doorSent_.find(u.id); it != doorSent_.end() && now_ - it->second < 450) continue;
        if (std::any_of(u.orders.begin(), u.orders.end(), [&](const sim::Order& o) {
                return !o.targetId && !o.buildType && !o.park && std::hypot(o.x.toFloat() - x, o.z.toFloat() - z) < 32.0f; }))
            continue;
        doorSent_[u.id] = now_;
        exitFirst(world, u, sink);
        if (kAiLog) std::fprintf(stderr, "ai p%d t%u: %s %d out of the factory to %.0f,%.0f\n", player_, now_, u.type->id.c_str(), u.id, x, z);
    }
}

size_t TaRetailBrain::coarseFor(const sim::NavGrid& g, int foot) {
    for (size_t i = 0; i < coarse_.size(); ++i)
        if (coarse_[i].grid == &g && coarse_[i].foot == foot) return i;
    // The ground alone (not buildings or features: a base's buildings made a maze of it
    // and sent units the long way round their own base). A 64 px cell is open where the
    // body fits on the ground centred on any of its four quarters.
    Coarse c{&g, foot, now_, g.width() / 4, g.height() / 4, {}};
    const int W = g.width(), H = g.height();
    std::vector<int32_t> sum(size_t(W + 1) * size_t(H + 1), 0);   // walkable cells above-left
    for (int z = 0; z < H; ++z)
        for (int x = 0; x < W; ++x)
            sum[size_t(z + 1) * size_t(W + 1) + size_t(x + 1)] = (g.terrainWalkable(x, z) ? 1 : 0) +
                sum[size_t(z) * size_t(W + 1) + size_t(x + 1)] + sum[size_t(z + 1) * size_t(W + 1) + size_t(x)] -
                sum[size_t(z) * size_t(W + 1) + size_t(x)];
    auto fits = [&](int cx, int cz) {
        const int x0 = cx - foot / 2, z0 = cz - foot / 2, x1 = x0 + foot, z1 = z0 + foot;
        if (x0 < 0 || z0 < 0 || x1 > W || z1 > H) return false;
        const int32_t n = sum[size_t(z1) * size_t(W + 1) + size_t(x1)] - sum[size_t(z0) * size_t(W + 1) + size_t(x1)] -
                          sum[size_t(z1) * size_t(W + 1) + size_t(x0)] + sum[size_t(z0) * size_t(W + 1) + size_t(x0)];
        return n == foot * foot;
    };
    c.open.assign(size_t(c.w) * size_t(c.h), 0);
    for (int z = 0; z < c.h; ++z)
        for (int x = 0; x < c.w; ++x)
            c.open[size_t(z) * size_t(c.w) + size_t(x)] =
                fits(x * 4 + 1, z * 4 + 1) || fits(x * 4 + 3, z * 4 + 1) || fits(x * 4 + 1, z * 4 + 3) || fits(x * 4 + 3, z * 4 + 3);
    coarse_.push_back(std::move(c));
    return coarse_.size() - 1;
}

void TaRetailBrain::detours(const sim::World& world, const CommandSink& sink) {
    // Where each unit has stood since when under its order (a move of 96 px or more, no
    // order, or a new one -- another target, a goal 192 px or more from the last --
    // starts it again). Counted idle too, a unit left 600 ticks at its rally point was
    // sent round on the first think after its strike or march order, before its own
    // route was tried.
    for (const auto& u : world.units()) {
        if (!u.alive() || u.player != player_ || !u.type || u.type->isStructure() || u.type->canFly || u.underConstruction) continue;
        const float x = u.x.toFloat(), z = u.z.toFloat();
        Still now{x, z, now_, 0, x, z};
        if (!u.orders.empty()) {
            const sim::Order& o = u.orders.back();
            now.target = o.targetId;
            if (!o.targetId) { now.gx = o.x.toFloat(); now.gz = o.z.toFloat(); }
        }
        auto [it, fresh] = still_.try_emplace(u.id, now);
        if (fresh) continue;
        Still& st = it->second;
        if (u.orders.empty() || std::hypot(x - st.x, z - st.z) > 96.0f || now.target != st.target ||
            (!now.target && std::hypot(now.gx - st.gx, now.gz - st.gz) >= 192.0f))
            st = now;
    }
    std::erase_if(still_, [&](const auto& e) { const sim::Unit* u = world.unit(e.first); return !u || !u->alive(); });
    // A way round is held while the unit is on it (its waypoints still ahead of the
    // order), up to kDetourHold from the first time it was sent round: one stuck on a
    // waypoint (a crowd on the shore, a building the 64 px grid leaves out) was sent
    // round again every kStillTicks, each send a new hold, and no strike, march or
    // recall reached it for the rest of the game. When the hold runs out the unit is
    // left out of detours for kDetourHold; one standing still on the way round is given
    // its order alone (the waypoints dropped, so the strike task does not keep it on
    // them), one still walking it keeps them.
    std::erase_if(detourRest_, [&](const auto& e) {
        const sim::Unit* u = world.unit(e.first);
        return !u || !u->alive() || now_ - e.second >= kDetourHold;
    });
    for (auto it = detourAt_.begin(); it != detourAt_.end();) {
        const sim::Unit* u = world.unit(it->first);
        if (!u || !u->alive() || !onWayRound(*u)) { it = detourAt_.erase(it); continue; }
        if (now_ - it->second < kDetourHold) { ++it; continue; }
        const auto st = still_.find(u->id);
        const sim::Order& last = u->orders.back();
        const sim::Unit* t = last.targetId ? world.unit(last.targetId) : nullptr;
        if (st != still_.end() && now_ - st->second.since >= kStillTicks && (!last.targetId || (t && t->alive()))) {
            net::Command n; n.player = uint8_t(player_); n.unitId = u->id;
            if (last.targetId) { n.kind = net::Cmd::Attack; n.targetId = last.targetId; }
            else { n.kind = net::Cmd::Move; n.x = last.x.toFloat(); n.z = last.z.toFloat(); }
            sink(n);
            orderedAt_[u->id] = now_;
        }
        detourRest_[u->id] = now_;
        it = detourAt_.erase(it);
    }
    std::erase_if(fields_, [&](const Field& f) { return now_ - f.built >= 300; });
    int newFields = 0;
    for (auto& [id, st] : still_) {
        if (now_ - st.since < kStillTicks) continue;   // (sent round: counted again from there)
        const sim::Unit* u = world.unit(id);
        if (!u || u->orders.empty() || u->embarked() || u->buildSiteId || detourRest_.count(id)) continue;
        // A march (plain moves) or an attack on a unit not in the air; the goal its last order.
        const sim::Order& last = u->orders.back();
        if (std::any_of(u->orders.begin(), u->orders.end(), [](const sim::Order& o) {
                return o.park || o.guard || o.patrol || o.buildType || o.reclaimFeat || o.repairTarget || o.load || o.unload; }))
            continue;
        float gx = last.x.toFloat(), gz = last.z.toFloat();
        int reach = 128;
        const sim::Unit* target = nullptr;
        if (last.targetId) {
            target = world.unit(last.targetId);
            if (last.autoTarget || !target || !target->alive() || airborne(*target) || target->player == player_ ||
                world.allied(target->player, player_)) continue;
            gx = target->x.toFloat(); gz = target->z.toFloat();
            int range = 0;
            for (const auto& w : u->type->weapons) range = std::max(range, int(w.range));
            reach = std::max(reach, int(0.8f * float(range)));
        }
        const float ux = u->x.toFloat(), uz = u->z.toFloat();
        const float straight = std::hypot(gx - ux, gz - uz) - float(reach);
        if (straight < 320.0f) continue;   // there, or in range
        float dx, dz;
        if (inFactory(world, *u, dx, dz)) continue;   // clearYards's
        const sim::NavGrid& g = world.navFor(u->type);
        if (g.empty()) continue;
        const int foot = std::clamp(std::max(u->type->footX, u->type->footZ), 1, 15);
        const size_t ci = coarseFor(g, foot);
        const Coarse& c = coarse_[ci];
        if (c.w <= 0 || c.h <= 0) continue;
        auto at = [&](int x, int z) { return size_t(z) * size_t(c.w) + size_t(x); };
        auto inside = [&](int x, int z) { return x >= 0 && z >= 0 && x < c.w && z < c.h; };
        const int tcx = std::clamp(int(gx) / 64, 0, c.w - 1), tcz = std::clamp(int(gz) / 64, 0, c.h - 1);
        const int rc = std::max(1, reach / 64);
        // The cost to the goal from every open cell within reach of it (one goal within
        // 192 px of another shares it: a squad's centre moves a little each think).
        const Field* field = nullptr;
        for (const Field& f : fields_)
            if (f.coarse == ci && std::abs(f.gx - tcx) <= 3 && std::abs(f.gz - tcz) <= 3 && f.reach == rc) { field = &f; break; }
        if (!field) {
            if (newFields >= 4) continue;   // the rest next think
            ++newFields;
            // Costs 2 a side step, 3 a diagonal one (about the way's length, in half cells),
            // settled cheapest first from buckets by cost.
            Field f{ci, tcx, tcz, rc, now_, std::vector<int32_t>(c.open.size(), -1)};
            std::vector<std::vector<int>> bucket(1);
            for (int z = tcz - rc; z <= tcz + rc; ++z)
                for (int x = tcx - rc; x <= tcx + rc; ++x)
                    if (inside(x, z) && c.open[at(x, z)] && (x - tcx) * (x - tcx) + (z - tcz) * (z - tcz) <= rc * rc) {
                        f.steps[at(x, z)] = 0; bucket[0].push_back(z * c.w + x);
                    }
            std::vector<uint8_t> done(c.open.size(), 0);
            for (size_t d = 0; d < bucket.size(); ++d)
                for (size_t k = 0; k < bucket[d].size(); ++k) {
                    const int cell = bucket[d][k];
                    if (done[size_t(cell)] || f.steps[size_t(cell)] != int32_t(d)) continue;
                    done[size_t(cell)] = 1;
                    const int x = cell % c.w, z = cell / c.w;
                    for (int n = 0; n < 8; ++n) {
                        static constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
                        const int nx = x + kDx[n], nz = z + kDz[n];
                        if (!inside(nx, nz) || !c.open[at(nx, nz)] || done[at(nx, nz)]) continue;
                        const int32_t nd = int32_t(d) + (n < 4 ? 2 : 3);
                        if (f.steps[at(nx, nz)] >= 0 && f.steps[at(nx, nz)] <= nd) continue;
                        f.steps[at(nx, nz)] = nd;
                        if (bucket.size() <= size_t(nd)) bucket.resize(size_t(nd) + 1);
                        bucket[size_t(nd)].push_back(nz * c.w + nx);
                    }
                }
            fields_.push_back(std::move(f));
            field = &fields_.back();
        }
        // The unit's own cell, or an open one beside it (shoved off the one it fits).
        int cx = -1, cz = -1;
        for (int r = 0; r <= 1 && cx < 0; ++r)
            for (int j = -r; j <= r && cx < 0; ++j)
                for (int i = -r; i <= r; ++i) {
                    const int x = int(ux) / 64 + i, z = int(uz) / 64 + j;
                    if (inside(x, z) && field->steps[at(x, z)] >= 0) { cx = x; cz = z; break; }
                }
        if (cx < 0) continue;   // no way there on this grid
        const float way = float(field->steps[at(cx, cz)]) * 32.0f;   // half cells
        // No way round: a crowd, not a lake.
        if (way <= straight * 1.2f + 384.0f) continue;
        // Down the steps: a waypoint wherever the way stops being straight (every 64 px
        // cell on the line from the last one open), until what is left of it is about as
        // short as the straight line (the order's own route takes it from there). One
        // point 3000 px on was not enough: the Attack after it led back to the near shore.
        auto clear = [&](int x0, int z0, int x1, int z1) {
            const int n = std::max(std::abs(x1 - x0), std::abs(z1 - z0));
            for (int k = 1; k <= n; ++k) {
                const int x = x0 + (x1 - x0) * k / n, z = z0 + (z1 - z0) * k / n;
                if (!c.open[at(x, z)]) return false;
            }
            return true;
        };
        std::vector<std::pair<int, int>> points;
        int x = cx, z = cz, ax = cx, az = cz, vx = cx, vz = cz;   // where it is, the last waypoint, the last it saw
        for (int step = 0; step < 1024 && field->steps[at(x, z)] > 0 && points.size() < 12; ++step) {
            int bx = x, bz = z;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i) {
                    const int nx = x + i, nz = z + j;
                    if (!inside(nx, nz) || field->steps[at(nx, nz)] < 0) continue;
                    if (field->steps[at(nx, nz)] < field->steps[at(bx, bz)]) { bx = nx; bz = nz; }
                }
            if (bx == x && bz == z) break;
            x = bx; z = bz;
            if (clear(ax, az, x, z)) { vx = x; vz = z; }
            else { points.push_back({vx, vz}); ax = vx; az = vz; vx = x; vz = z; }
            const float left = float(field->steps[at(x, z)]) * 32.0f;
            const float direct = std::hypot(gx - float(x * 64 + 32), gz - float(z * 64 + 32)) - float(reach);
            if (left <= direct * 1.1f + 256.0f) break;   // straight on from here
        }
        if (vx != ax || vz != az) points.push_back({vx, vz});
        if (points.empty() || std::max(std::abs(points.back().first - cx), std::abs(points.back().second - cz)) < 3) continue;
        if (kAiLog) std::fprintf(stderr, "ai p%d t%u: %s %d round by %zu points to %d,%d (way %.0f, straight %.0f)\n", player_, now_,
                                 u->type->id.c_str(), id, points.size(), points.back().first * 64 + 32, points.back().second * 64 + 32, way, straight);
        for (size_t k = 0; k < points.size(); ++k) {
            net::Command m; m.kind = net::Cmd::Move; m.player = uint8_t(player_); m.unitId = id;
            m.x = float(points[k].first * 64 + 32); m.z = float(points[k].second * 64 + 32);
            if (k) m.queue = net::kQueueAppend;
            sink(m);
        }
        net::Command n; n.player = uint8_t(player_); n.unitId = id; n.queue = net::kQueueAppend;
        if (target) { n.kind = net::Cmd::Attack; n.targetId = target->id; }
        else { n.kind = net::Cmd::Move; n.x = gx; n.z = gz; }
        sink(n);
        detourAt_.try_emplace(id, now_);   // the hold counted from the first send
        orderedAt_[id] = now_;
        st.x = ux; st.z = uz; st.since = now_;
    }
}

bool TaRetailBrain::openSpot(const sim::World& world, const sim::UnitType& type, float refX, float refZ,
                             float fromX, float fromZ, float& x, float& z) {
    const sim::NavGrid& g = world.navFor(&type);
    if (g.empty() || type.canFly) return false;
    const int foot = std::clamp(std::max(type.footX, type.footZ), 1, 15);
    // A spot is kept for any asker that can get to it; a failure only for one that can
    // get to where its asker stood (the same component): a ship shut in a yard's pocket
    // answered "none" for every ship in its squad, and they all went to the land point.
    for (const SpotPt& w : spots_)
        if (w.grid == &g && w.foot == foot && std::abs(w.refX - refX) < 64.0f && std::abs(w.refZ - refZ) < 64.0f &&
            world.pathExists(&type, w.found ? w.x : w.fromX, w.found ? w.z : w.fromZ, fromX, fromZ)) {
            if (w.found) { x = w.x; z = w.z; }
            return w.found;
        }
    siteBoxes(world);
    const int need = std::min(15, foot + 4);
    const int rcx = int(refX) / 16, rcz = int(refZ) / 16;
    // First a spot 320 px clear of every own factory (an army gathered there is in no
    // factory's way); failing that one only clear of the zones.
    bool strict = true;
    auto tryCell = [&](int cx, int cz) {
        if (!g.fits(cx, cz, need)) return false;
        const float px = float(cx * 16 + 8), pz = float(cz * 16 + 8);
        const float m = float(need) * 8.0f;   // its body clear of every box and zone
        for (const SiteBox& b : keepOut_)
            if (px + m > b.x0 && px - m < b.x1 && pz + m > b.z0 && pz - m < b.z1) return false;
        if (strict)
            for (const OwnFactory& f : factories_)
                if (std::hypot(px - f.x, pz - f.z) < float(std::max(f.type->footX, f.type->footZ)) * 8.0f + 320.0f + m) return false;
        if (!world.pathExists(&type, px, pz, fromX, fromZ)) return false;
        x = px; z = pz;
        return true;
    };
    bool found = false;
    const float keepX = x, keepZ = z;
    for (int pass = 0; pass < 2 && !found; ++pass, strict = false)
        for (int r = 0; r <= 160 && !found; r += 2) {   // rings out to 2560 px, every other cell
            if (r == 0) { found = tryCell(rcx, rcz); continue; }
            for (int i = -r; i <= r && !found; i += 2)
                found = tryCell(rcx + i, rcz - r) || tryCell(rcx + i, rcz + r) || tryCell(rcx - r, rcz + i) || tryCell(rcx + r, rcz + i);
        }
    if (!found) { x = keepX; z = keepZ; }
    spots_.push_back({&g, foot, refX, refZ, x, z, fromX, fromZ, found});
    if (kAiLog) std::fprintf(stderr, "ai p%d t%u: rally spot for %s from %.0f,%.0f: %s %.0f,%.0f\n", player_, now_,
                             type.id.c_str(), refX, refZ, found ? "at" : "none", found ? x : 0.0f, found ? z : 0.0f);
    return found;
}

bool TaRetailBrain::unitSpot(const sim::World& world, const sim::Unit& u, float refX, float refZ, float& x, float& z) {
    if (!u.type) return false;
    auto it = spotFail_.find(u.id);
    const bool same = it != spotFail_.end() && std::abs(it->second.x - refX) < 256.0f && std::abs(it->second.z - refZ) < 256.0f;
    if (same && now_ < it->second.until) return false;
    if (openSpot(world, *u.type, refX, refZ, u.x.toFloat(), u.z.toFloat(), x, z)) {
        if (it != spotFail_.end()) spotFail_.erase(it);
        return true;
    }
    const bool sent = same && it->second.sent;
    spotFail_[u.id] = {now_ + 1800, refX, refZ, sent};
    return false;
}

bool TaRetailBrain::nearFactory(const sim::World& world, const sim::Unit& u) {
    siteBoxes(world);
    for (const OwnFactory& f : factories_)
        if (std::hypot(u.x.toFloat() - f.x, u.z.toFloat() - f.z) < float(std::max(f.type->footX, f.type->footZ)) * 8.0f + 320.0f)
            return true;
    return false;
}

bool TaRetailBrain::engageable(const sim::World& world, const sim::Unit& u, const sim::Unit& t) const {
    if (!u.type || u.type->canFly) return true;
    // Each point only where the body stands on that ground itself (buildings and features
    // aside): pathExists takes a goal it cannot stand on as the nearest cell it can, up
    // to 24 cells off, so a hovercraft or ship on a lake within that of the shore counted
    // as in reach of a land army, and 112 tanks stood on the near shore under Attacks.
    const sim::NavGrid& g = world.navFor(u.type);
    const int foot = std::clamp(std::max(u.type->footX, u.type->footZ), 1, 15);
    auto standsOn = [&](float x, float z) {
        const int cx = sim::footprintCell(x, foot) - foot / 2, cz = sim::footprintCell(z, foot) - foot / 2;
        for (int j = 0; j < foot; ++j)
            for (int i = 0; i < foot; ++i) if (!g.terrainWalkable(cx + i, cz + j)) return false;
        return true;
    };
    const float ux = u.x.toFloat(), uz = u.z.toFloat(), tx = t.x.toFloat(), tz = t.z.toFloat();
    if ((g.empty() || standsOn(tx, tz)) && world.pathExists(u.type, tx, tz, ux, uz)) return true;
    int range = 0;
    for (const auto& w : u.type->weapons) range = std::max(range, int(w.range));
    if (range <= 0) return false;
    const float dx = ux - tx, dz = uz - tz, d = std::hypot(dx, dz), reach = 0.8f * float(range);
    if (d <= reach) return true;   // in reach where it stands
    const float px = tx + dx / d * reach, pz = tz + dz / d * reach;
    return (g.empty() || standsOn(px, pz)) && world.pathExists(u.type, px, pz, ux, uz);
}

// A march is plain moves: the route's waypoints, then the point it was sent to (the
// last). Comparing the first waypoint with the new point re-sent every long march each
// time, and its route search started over: 120 units stood still for minutes.
static bool plainMarch(const sim::Unit& u) {
    if (u.orders.empty()) return false;
    for (const auto& o : u.orders)
        if (o.targetId || o.patrol || o.guard || o.buildType || o.reclaimFeat || o.repairTarget || o.load || o.unload)
            return false;
    return true;
}

bool TaRetailBrain::recentMarch(const sim::Unit& u) const {
    const auto it = orderedAt_.find(u.id);
    return plainMarch(u) && it != orderedAt_.end() && now_ - it->second < 900;
}

bool TaRetailBrain::keepMarch(const sim::Unit& u, float x, float z) const {
    if (!plainMarch(u)) return false;
    const auto& o = u.orders.back();
    const float ox = o.x.toFloat(), oz = o.z.toFloat();
    const float left = std::hypot(u.x.toFloat() - ox, u.z.toFloat() - oz);
    return std::hypot(ox - x, oz - z) <= std::max(128.0f, 0.25f * left) || recentMarch(u);
}

void TaRetailBrain::moveTo(const sim::World& world, int id, float x, float z, const CommandSink& sink, float spread) {
    const sim::Unit* u = world.unit(id);
    if (!u || !u->type) return;
    if (spread > 0) {   // by its id, so keepMarch sees the same point next time
        x += float(int((uint32_t(id) * 37u) % 17u) - 8) * spread / 8.0f;
        z += float(int((uint32_t(id) * 61u) % 17u) - 8) * spread / 8.0f;
    }
    if (smart_) {
        if (detourAt_.count(id) && !u->orders.empty()) return;   // on its way round (detours)
        if (recentMarch(*u)) return;   // kept wherever the point (keepMarch), so before any search
        if (!u->type->canFly) {   // else the point as given
            if (!unitSpot(world, *u, x, z, x, z)) {
                SpotFail& f = spotFail_[id];
                if (f.sent) return;
                f.sent = true;
            }
        }
        if (keepMarch(*u, x, z)) return;
    }
    net::Command c; c.kind = net::Cmd::Move; c.player = uint8_t(player_); c.unitId = id; c.x = x; c.z = z;
    sink(c);
    exitFirst(world, *u, sink);
    orderedAt_[id] = now_;
}

bool TaRetailBrain::findSite(const sim::World& world, const sim::UnitType* builder, float px, float pz,
                             const sim::UnitType* t, float& outX, float& outZ) {
    const float W = float(world.mapW()) * 16.0f, H = float(world.mapH()) * 16.0f;
    // Smart: only a site its builder can get within build reach of (World::
    // buildSiteReachable: ground in the builder's own component passing MobileBuild's
    // reach test). A shipyard placed out in the water, past the shore a land constructor
    // can stand on, left it waiting at the water's edge for good.
    (void)builder;
    // Smart: keep clear of buildings. No footprint overlaps another building's box (the
    // open pad of a factory or shipyard passes placement while its yard is open), and
    // nothing comes within a factory's zone (zoneOf), so its output has a way out.
    using Box = SiteBox;
    auto factoryType = [&](const sim::UnitType& u) { return u.isStructure() && builds(u); };
    auto hit = [](const Box& a, const Box& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.z0 < b.z1 && b.z0 < a.z1; };
    // Zones of factories (and other buildings' boxes); every building's box. Once a
    // think: what stands does not change inside one (boxesValid_).
    siteBoxes(world);
    const std::vector<Box>& keepOut = keepOut_;
    const std::vector<Box>& standing = standing_;
    const bool placingFactory = factoryType(*t);
    // A water factory whose scan has searched out without a site (waterFails_) asks its
    // widest ship for 300 cells by the yard, as a land factory, not a quarter of the
    // window: a river or lake narrower than ~15 cells had no shipyard at all.
    const size_t tIx = typeIndex(t);
    const bool roomyWater = !(waterOnly(*t) && tIx < waterFails_.size() && waterFails_[tIx] > 0);
    auto clearOk = [&](float x, float z) {
        const Box me = boxOf(x, z, *t);
        for (const Box& k : keepOut) if (hit(me, k)) return false;
        if (placingFactory) {   // and a new factory's own zone is clear of what stands
            std::vector<Box> mine; zoneOf(world, x, z, *t, mine);
            for (const Box& m : mine) for (const Box& b : standing) if (hit(m, b)) return false;
            // ... and its output can drive out of it: a cliff, a slope or a rock two cells
            // past a vehicle plant's door shut its first constructor in for the game, and a
            // shipyard at the back of a bay let out nothing wider than a submarine.
            for (const sim::UnitType* o : exitOutputs(world, *t)) {
                const Flood f = flood(world, *o, t, x, z, nullptr, 0, roomyWater ? -1 : 300);
                if (!f.open || (f.escaped && !roomBeyond(world, *o, f.escCX, f.escCZ, nullptr))) return false;
            }
        }
        // Nothing -- a factory included -- closes an exit that is open: the 2-cell margin
        // let tidal generators, extractors and towers ring two shipyards in a channel
        // until their destroyers could not get out, for the last 100 minutes of a game.
        // Closing is the way out cut, to the room beyond (roomBeyond) or under 150 cells
        // left by the door: a base fills the room round its factories, and the full test
        // refused every site near a cramped one.
        auto exitOpen = [&](const OwnFactory& f, const Box* extra) {
            for (const sim::UnitType* o : exitOutputs(world, *f.type)) {
                // Open without escaping: nothing fits on its pad (not this test's to
                // judge), and escCX/escCZ are no cell to start the room test from.
                const Flood fl = flood(world, *o, f.type, f.x, f.z, extra, 0, 150);
                if (!fl.open || (fl.escaped && !roomBeyond(world, *o, fl.escCX, fl.escCZ, extra))) return false;
            }
            return true;
        };
        for (OwnFactory& f : factories_) {
            Box win = boxOf(f.x, f.z, *f.type);
            win.x0 -= 24 * 16; win.z0 -= 24 * 16; win.x1 += 24 * 16; win.z1 += 24 * 16;   // flood()'s window
            if (!hit(me, win)) continue;
            if (f.open < 0) f.open = exitOpen(f, nullptr) ? 1 : 0;
            if (f.open && !exitOpen(f, &me)) return false;
        }
        return true;
    };
    auto shoreOk = [&](float x, float z) {
        if (!smart_) return true;
        if (!clearOk(x, z)) return false;
        for (const auto& b : badSites_)
            if (now_ < uint32_t(b[2]) && (x - b[0]) * (x - b[0]) + (z - b[1]) * (z - b[1]) < 96.0f * 96.0f) return false;
        return !siteBuilder_ || world.buildSiteReachable(siteBuilder_, t, x, z);
    };
    if (R_ < std::max(W, H)) R_ += 160;
    float cx = baseX_, cz = baseZ_;
    const float dx = baseX_ - px, dz = baseZ_ - pz, d = std::sqrt(dx * dx + dz * dz);
    if (!haveBase_ || d > R_) {
        if (!haveBase_ || d <= 0) { cx = px; cz = pz; }
        else { cx = px + dx / d * R_; cz = pz + dz / d * R_; }
    }
    // Smart: a geothermal plant on a vent, nearest the builder first -- TotalA.exe's
    // building test (0x47d2e0, World::placementCheck) refuses one with no 'G' cell on
    // a geothermal feature, and the generic lattice below almost never lands on one
    // (retail's own AI places it there all the same, and so mostly fails). No vent in
    // reach: no site, the type waits a minute (siteFailed); none on the map: it was
    // blocked for the game (blockDryTypes).
    if (smart_ && t->needsGeothermal()) {
        if (!ventsBuilt_) { vents_ = world.geothermalCells(); ventsBuilt_ = true; }
        const int pcx = int(px) / 16, pcz = int(pz) / 16;
        const int64_t r4 = int64_t(4 * R_ / 16) * int64_t(4 * R_ / 16);
        std::vector<std::pair<int64_t, size_t>> cand;
        for (size_t i = 0; i < vents_.size(); ++i) {
            const int64_t ddx = vents_[i].first - pcx, ddz = vents_[i].second - pcz;
            if (ddx * ddx + ddz * ddz <= r4) cand.push_back({ddx * ddx + ddz * ddz, i});
        }
        std::sort(cand.begin(), cand.end());
        for (const auto& [d2, i] : cand) {
            (void)d2;
            for (const auto& [ox, oz] : world.geothermalOrigins(t, vents_[i].first, vents_[i].second)) {
                const float x = float(ox * 16 + t->footX * 8), z = float(oz * 16 + t->footZ * 8);
                if (!world.canPlace(t, x, z, player_) || !shoreOk(x, z)) continue;
                outX = x; outZ = z;
                if (kAiLog) std::fprintf(stderr, "ai p%d: %s on the vent at (%d,%d)\n", player_, t->id.c_str(),
                                         vents_[i].first, vents_[i].second);
                return true;
            }
        }
        if (kAiLog) std::fprintf(stderr, "ai p%d: %s: no free vent in reach (%zu candidates)\n", player_, t->id.c_str(), cand.size());
        return false;
    }
    // Extractors go to the ore features when Random(255) > SurfaceMetal (0x40bfe0):
    // the most metal under the footprint (0x40a260), no fallback when none fits.
    // Smart: always to the ore while the map has any, nearest first.
    if (t->extractsMetal != 0 && (smart_ ? !oreBuilt_ || !oreSpots_.empty() : int(random(255)) > world.surfaceMetal())) {
        if (!oreBuilt_) {
            for (int z = 0; z < world.mapH(); ++z)
                for (int x = 0; x < world.mapW(); ++x) {
                    // Ore = cells under an indestructible metal feature (0x40a7b0):
                    // the stamped cells, whose metal differs from SurfaceMetal.
                    const int m = world.cellMetal(x, z);
                    if (m > 0 && m != world.surfaceMetal()) oreSpots_.push_back({x, z, m});
                }
            oreBuilt_ = true;
            if (kAiLog) std::fprintf(stderr, "ai p%d: %zu ore cells, surface metal %d\n", player_, oreSpots_.size(), world.surfaceMetal());
        }
        const int pcx = int(px) / 16, pcz = int(pz) / 16;
        const int64_t r4 = int64_t(4 * R_ / 16) * int64_t(4 * R_ / 16);
        std::vector<std::pair<int64_t, size_t>> cand;
        for (size_t i = 0; i < oreSpots_.size(); ++i) {
            const int64_t ddx = oreSpots_[i][0] - pcx, ddz = oreSpots_[i][1] - pcz;
            const int64_t d2 = ddx * ddx + ddz * ddz;
            if (d2 <= r4) cand.push_back({d2, i});
        }
        std::sort(cand.begin(), cand.end());
        int64_t firstOk = -1;
        int best = -1;
        for (const auto& [d2, i] : cand) {
            if (firstOk >= 0 && d2 > firstOk + 160) break;
            const int gx = oreSpots_[i][0] - (t->footX - 3) / 2, gz = oreSpots_[i][1] - (t->footZ - 3) / 2;
            const float x = float((2 * gx + t->footX) * 8), z = float((2 * gz + t->footZ) * 8);
            if (!world.canPlace(t, x, z, player_) || !shoreOk(x, z)) continue;
            if (firstOk < 0) firstOk = d2;
            int sum = 0;
            for (int zz = 0; zz < t->footZ; ++zz) for (int xx = 0; xx < t->footX; ++xx) sum += world.cellMetal(gx + xx, gz + zz);
            if (sum > best) { best = sum; outX = x; outZ = z; }
        }
        if (kAiLog) std::fprintf(stderr, "ai p%d: ore search %zu candidates, best metal %d\n", player_, cand.size(), best);
        return best >= 0;   // no fallback to generic placement, as retail
    }
    // Smart: a water building scans outward from the centre, nearest first, every 48 px
    // out to R, for a spot it can stand on that its builder can reach -- the band of
    // water both deep enough and near enough to the shore is too thin for random tries.
    if (smart_ && waterOnly(*t)) {
        // A cheap test first, one height read: World::placementCheck needs every cell
        // it tests no higher than sea - minwaterdepth (the FBI's, a building's: the
        // taYard branch's max(hi, wHi) and the per-cell depth test alike), so a probe
        // whose first tested cell is higher can never pass. It only skips canPlace
        // calls that would fail: the site found is the same.
        int probeI = -1, probeJ = -1;
        const auto& heights = world.mapHeights();
        const int mapW = world.mapW(), mapH = world.mapH();
        const int ceiling = world.mapSea() - int(t->landMinWaterDepth);
        if (t->isStructure() && t->landMinWaterDepth > 0 && heights.size() == size_t(mapW) * size_t(mapH)) {
            const bool taYard = !t->yardMap.empty() && t->yardMap.find_first_not_of(".CGOYcfowy") == std::string::npos;
            if (!taYard) probeI = probeJ = 0;
            else if (const size_t at = t->yardMap.find_first_not_of('.'); at != std::string::npos && t->footX > 0) {
                probeI = int(at % size_t(t->footX)); probeJ = int(at / size_t(t->footX));
            }
        }
        // The rings from the centre out, nearest first. A search repeated in the same
        // think from the same centre (the callers widen R and ask again) found nothing
        // on the rings it walked, and nothing has changed since: it goes on from there.
        float r = 0;
        if (scan_.type == t && scan_.builder == siteBuilder_ && scan_.tick == now_ && scan_.cx == cx && scan_.cz == cz)
            r = scan_.next;
        const float reach = std::min(R_, kWaterScanMax);
        bool found = false;
        for (; r <= reach && !found; r += 48.0f) {
            const int steps = std::max(8, int(r * 6.2831853f / 48.0f));
            for (int k = 0; k < steps; ++k) {
                const float a = float(k) * 6.2831853f / float(steps);
                const float ptx = cx + r * std::cos(a), ptz = cz + r * std::sin(a);
                const int gx = (int(ptx) - t->footX * 8 + 8) >> 4, gz = (int(ptz) - t->footZ * 8 + 8) >> 4;
                const float x = float((2 * gx + t->footX) * 8), z = float((2 * gz + t->footZ) * 8);
                if (x < 0 || z < 0 || x >= W || z >= H) continue;
                if (probeI >= 0) {
                    const int px0 = sim::footprintOrigin(x, t->footX) + probeI, pz0 = sim::footprintOrigin(z, t->footZ) + probeJ;
                    if (px0 >= 0 && pz0 >= 0 && px0 < mapW && pz0 < mapH && int(heights[size_t(pz0) * size_t(mapW) + size_t(px0)]) > ceiling)
                        continue;
                }
                if (!world.canPlace(t, x, z, player_) || !shoreOk(x, z)) continue;
                outX = x; outZ = z;
                found = true;
                break;
            }
        }
        // (A ring a site was found on is not finished: the memo is for failures only.)
        scan_ = found ? Scan{} : Scan{t, siteBuilder_, now_, cx, cz, r};
        return found;
    }
    // Generic placement on the lattice (0x40a5d0), 30 tries.
    const Lattice& L = t->landMinWaterDepth >= 0 ? water_ : land_;
    for (int tries = 0; tries < 30; ++tries) {
        const float r = float(random(uint32_t(std::max(1.0f, R_))));
        const double a = double(random(65536)) * (2.0 * 3.14159265358979323846 / 65536.0);
        const float ptx = cx - r * float(std::sin(a)), ptz = cz - r * float(std::cos(a));
        const int ccx = (int(ptx) - t->footX * 8 + 8) >> 4, ccz = (int(ptz) - t->footZ * 8 + 8) >> 4;
        const int gx = (L.sx > 0 ? (ccx / L.sx) * L.sx : ccx) + L.ox + int(random(uint32_t(std::max(1, L.sx - t->footX))));
        const int gz = (L.sz > 0 ? (ccz / L.sz) * L.sz : ccz) + L.oz + int(random(uint32_t(std::max(1, L.sz - t->footZ))));
        const float x = float((2 * gx + t->footX) * 8), z = float((2 * gz + t->footZ) * 8);
        if (!world.canPlace(t, x, z, player_) || !shoreOk(x, z)) continue;
        int metal = 0;
        for (int zz = 0; zz < t->footZ; ++zz) for (int xx = 0; xx < t->footX; ++xx) metal += world.cellMetal(gx + xx, gz + zz);
        // Keep the ore spots free: at most 2 x SurfaceMetal per footprint cell.
        if (metal > 2 * world.surfaceMetal() * t->footX * t->footZ) continue;
        outX = x; outZ = z;
        return true;
    }
    return false;
}

// Smart, once: the buildings this map can never take. World::placementCheck needs
// every cell it tests no higher than sea - minwaterdepth (the FBI's), so a building
// that needs more water than the map's deepest cell holds has no site anywhere -- the
// terrain never changes. Such a type is not picked again (chooseSmart and the
// Commander's shipyard both read noSiteUntil_): on a map without water every smart AI
// chose a shipyard, an underwater extractor or a tidal generator once a minute, walked
// the whole map for it and chose it again the minute after.
void TaRetailBrain::blockDryTypes(const sim::World& world) {
    dryBlocked_ = true;
    // A geothermal plant on a map without a vent (World::geothermalCells): the
    // building test refuses it everywhere, and the vents never change.
    if (!ventsBuilt_) { vents_ = world.geothermalCells(); ventsBuilt_ = true; }
    if (vents_.empty())
        for (size_t i = 0; i < types_.size(); ++i)
            if (types_[i]->needsGeothermal()) {
                noSiteUntil_[i] = UINT32_MAX;
                if (kAiLog) std::fprintf(stderr, "ai p%d: %s needs a vent, the map has none: never\n", player_, types_[i]->id.c_str());
            }
    const auto& heights = world.mapHeights();
    if (heights.empty() || heights.size() != size_t(world.mapW()) * size_t(world.mapH())) return;
    const int deepest = world.mapSea() - int(*std::min_element(heights.begin(), heights.end()));
    for (size_t i = 0; i < types_.size(); ++i) {
        const sim::UnitType& t = *types_[i];
        if (!t.isStructure() || t.landMinWaterDepth <= 0 || int(t.landMinWaterDepth) <= deepest) continue;
        // A retail yard map of '.' alone tests no cell: left to the search.
        if (!t.yardMap.empty() && t.yardMap.find_first_not_of('.') == std::string::npos) continue;
        noSiteUntil_[i] = UINT32_MAX;
        if (kAiLog) std::fprintf(stderr, "ai p%d: %s needs %d of water, the map's deepest is %d: never\n", player_,
                                 t.id.c_str(), int(t.landMinWaterDepth), deepest);
    }
}

// A search for `type` found no site: not that type again for a minute. A water
// building whose scan had already reached its limit (searchedOut) has nothing new to
// look at next minute, so its wait doubles each time, to 16 minutes; one site found
// resets it. A block for the game (blockDryTypes) is never shortened.
void TaRetailBrain::siteFailed(size_t type, bool water, bool searchedOut) {
    if (type >= noSiteUntil_.size()) return;
    uint32_t wait = 1800;
    if (water && searchedOut) {
        if (waterFails_.size() < types_.size()) waterFails_.resize(types_.size(), 0);
        wait = 1800u << std::min<int>(waterFails_[type], 4);
        if (waterFails_[type] < 255) ++waterFails_[type];
    }
    noSiteUntil_[type] = std::max(noSiteUntil_[type], now_ + wait);
}

void TaRetailBrain::assignSquads(const sim::World& world) {
    for (const auto& u : world.units()) {
        if (!u.alive() || !u.type || u.player != player_ || u.underConstruction) continue;
        // TotalA.exe 0x408846..0x40884e: only a unit with flag 0x20 (selectable)
        // joins a squad. A campaign unit under its InitialMission script has the
        // bit cleared (docs/retail-campaign.md section 2.6), so the AI leaves its
        // patrols, waits and ambushes alone until the script hands it back.
        if (!u.selectable) continue;
        if (size_t(u.id) >= squadOf_.size()) squadOf_.resize(size_t(u.id) + 1, 0);
        if (squadOf_[size_t(u.id)] != 0) continue;
        const sim::UnitType& t = *u.type;
        int sq = 0;
        if (t.isStructure()) sq = armed(t) ? 5 : 1;
        else if (builds(t)) sq = 4;
        else if (t.canFly) sq = 8;
        else if (t.landMinWaterDepth > 0) sq = 7;
        else if (armed(t)) sq = 3;
        if (!sq) continue;
        squadOf_[size_t(u.id)] = sq;
        squads_[size_t(sq)].units.push_back(u.id);
    }
    // Drop the dead (and the captured), and what was kept about them: unit ids are
    // never reused, so an entry left behind stayed for the whole game. (defending_
    // prunes itself in taskDefend.)
    for (auto& s : squads_)
        std::erase_if(s.units, [&](int id) {
            const sim::Unit* u = world.unit(id);
            if (u && u->alive() && u->player == player_) return false;
            strikeGiven_.erase(id);
            issued_.erase(id);
            builderHold_.erase(id);
            orderedAt_.erase(id);
            return true;
        });
}

// Where the army gathers. Retail: the centre of the defences (else the economy, else
// the builders). The defensive levels (smart) keep their whole army there for good,
// and in the middle of the base 500 idle units walled the builders in ("I can't reach
// the construction site", 40 times in one game): theirs is just outside the base,
// 320 px past its farthest building toward the nearest enemy.
bool TaRetailBrain::rallyPoint(const sim::World& world, float& x, float& z, bool outside) const {
    if (!(smart_ && (!aggressive_ || outside)))
        return centroid(world, 5, x, z) || centroid(world, 1, x, z) || centroid(world, 4, x, z);
    double sx = 0, sz = 0; int n = 0;
    for (const auto& u : world.units())
        if (u.alive() && u.type && u.player == player_ && u.type->isStructure()) { sx += u.x.toFloat(); sz += u.z.toFloat(); ++n; }
    if (!n) return centroid(world, 4, x, z);
    const float cx = float(sx / n), cz = float(sz / n);
    float radius = 0;
    for (const auto& u : world.units())
        if (u.alive() && u.type && u.player == player_ && u.type->isStructure())
            radius = std::max(radius, std::hypot(u.x.toFloat() - cx, u.z.toFloat() - cz));
    const sim::Unit* e = world.unit(nearestEnemy(world, cx, cz));
    float dx = 0, dz = 0;
    if (e) { dx = e->x.toFloat() - cx; dz = e->z.toFloat() - cz; }
    const float d = std::hypot(dx, dz);
    if (d < 1.0f) { x = cx; z = cz; return true; }
    const float out = std::min(radius + 320.0f, d * 0.5f);   // never past halfway to the enemy
    const float W = float(world.mapW()) * 16.0f, H = float(world.mapH()) * 16.0f;
    x = std::clamp(cx + dx / d * out, 32.0f, W - 64.0f);
    z = std::clamp(cz + dz / d * out, 32.0f, H - 160.0f);
    return true;
}

bool TaRetailBrain::centroid(const sim::World& world, int squad, float& x, float& z) const {
    double sx = 0, sz = 0;
    int n = 0;
    for (int id : squads_[size_t(squad)].units)
        if (const sim::Unit* u = world.unit(id)) { sx += u->x.toFloat(); sz += u->z.toFloat(); ++n; }
    if (!n) return false;
    x = float(sx / n); z = float(sz / n);
    return true;
}

int TaRetailBrain::nearestEnemy(const sim::World& world, float x, float z, bool grounded) const {
    int best = 0;
    double bd = 1e30;
    for (const auto& u : world.units()) {   // no visibility test, as retail (0x4071f0)
        if (!u.alive() || !u.type || u.player < 0 || u.player >= world.numPlayers()) continue;
        if (u.player == player_ || world.allied(u.player, player_)) continue;
        if (grounded && airborne(u)) continue;
        const double dx = u.x.toFloat() - x, dz = u.z.toFloat() - z, d = dx * dx + dz * dz;
        if (d < bd) { bd = d; best = u.id; }
    }
    return best;
}

void TaRetailBrain::taskEconomy(const sim::World& world, uint32_t, const CommandSink& sink) {
    const auto& b = world.player(player_).books;
    for (int id : squads_[1].units) {
        const sim::Unit* u = world.unit(id);
        if (!u || !u->type) continue;
        if (u->type->makesMetal) {   // metal makers on when energy is plentiful
            int want = -1;
            if (b.stored[1] * 2 < b.stored[0] && b.income[0] - b.expense[0] > 0 && random(5) != 0) want = 1;
            else if (b.stored[1] * 2 >= b.stored[0]) want = 0;
            if (want >= 0 && int(u->active) != want) {
                net::Command c; c.kind = net::Cmd::SetActive; c.player = uint8_t(player_);
                c.unitId = id; c.targetId = want; sink(c);
            }
        }
        if (builds(*u->type) && u->buildQueue.empty()) {
            if (const sim::UnitType* t = choose(world, u->type)) {
                net::Command c; c.kind = net::Cmd::Train; c.player = uint8_t(player_); c.unitId = id;
                std::strncpy(c.type, t->id.c_str(), sizeof c.type - 1);
                c.targetId = 1;
                sink(c);
            }
        }
    }
    // Hard / Absurd: keep each silo one missile and each anti-nuke two in hand
    // (MAKENUKE / MAKEANTI, the sidebar's stockpile button), only while energy is
    // plentiful -- a missile is 180000 energy and would stall everything else. Both
    // are armed structures, in the defence squad (5, assignSquads), not the economy
    // one: looked for among squad 1 alone, none was ever stocked.
    if (!nukes_ && !antiNukes_) return;
    if (b.stored[0] < 0.5f * std::max(1.0f, b.cap[0]) || b.income[0] <= b.expense[0]) return;
    for (int sq : {5, 1})
        for (int id : squads_[size_t(sq)].units) {
            const sim::Unit* u = world.unit(id);
            if (!u || !u->type || u->underConstruction) continue;
            if (!((nukes_ && nukeSilo(*u->type)) || (antiNukes_ && antiNuke(*u->type)))) continue;
            const int want = antiNuke(*u->type) ? 2 : 1;
            if (int(u->stock[0]) + world.queuedStock(*u, 0) >= want) continue;
            net::Command c; c.kind = net::Cmd::Train; c.player = uint8_t(player_); c.unitId = id;
            std::strncpy(c.type, antiNuke(*u->type) ? "MAKEANTI" : "MAKENUKE", sizeof c.type - 1);
            c.targetId = 1;
            if (kAiLog) std::fprintf(stderr, "ai p%d t%u: %s %d %s (stock %d)\n", player_, now_, u->type->id.c_str(), id,
                                     c.type, int(u->stock[0]));
            sink(c);
        }
}

void TaRetailBrain::taskBuilders(const sim::World& world, uint32_t now, const CommandSink& sinkOut) {
    const float W = float(world.mapW()) * 16.0f, H = float(world.mapH()) * 16.0f;
    // Retail's AI gives its orders through the order calls, so a builder pass 1 has just
    // ordered has orders when pass 2 looks. Ours reach the sim after the think: without
    // this list pass 2 saw the builder still idle and sent it to patrol the base, which
    // replaced the Build it had just been given (most of the "can't build" sites).
    std::vector<int> ordered;
    auto sink = [&](const net::Command& c) { ordered.push_back(int(c.unitId)); sinkOut(c); };
    const bool kLogB = kAiLog;
    if (kLogB) std::fprintf(stderr, "ai p%d t%u: builders %zu\n", player_, now, squads_[4].units.size());
    // Avoided spots that have run out (findSite reads the expiry itself: tidiness).
    std::erase_if(badSites_, [&](const auto& b) { return now >= uint32_t(b[2]); });
    if (smart_) siteBoxes(world);
    for (int id : squads_[4].units) {   // pass 1: build
        const sim::Unit* u = world.unit(id);
        if (!u || !u->type || !builds(*u->type)) continue;
        if (kLogB) std::fprintf(stderr, "ai p%d   %s orders %zu hold %u\n", player_, u->type->id.c_str(), u->orders.size(), cmdHoldUntil_);
        // Smart: its last Build is over (no build order left, no site under way): did a
        // site of that type begin there? If not, the spot is avoided for 3 minutes.
        if (smart_ && !u->buildSiteId && std::none_of(u->orders.begin(), u->orders.end(), [](const sim::Order& o) { return o.buildType != nullptr; }))
            if (const auto it = issued_.find(id); it != issued_.end()) {
                const Issued is = it->second;
                issued_.erase(it);
                bool begun = false;
                for (const auto& o : world.units())
                    if (o.alive() && o.type == is.type && o.player == player_ &&
                        std::abs(o.x.toFloat() - is.x) < 96.0f && std::abs(o.z.toFloat() - is.z) < 96.0f) { begun = true; break; }
                if (!begun) {
                    badSites_.push_back({is.x, is.z, float(now + 5400)});   // the spot only, not the type
                    if (kLogB) std::fprintf(stderr, "ai p%d t%u: %s at %.0f,%.0f never began: avoided\n", player_, now, is.type->id.c_str(), is.x, is.z);
                }
            }
        if (u->type->commander && (buildCapable_ >= 5 || now < cmdHoldUntil_)) {
            // Smart: the Commander still builds the first shipyard (a water factory) once
            // the base runs two factories on 10 metal a second -- it is amphibious. On a
            // shelving shore (Shore to Shore) a construction kbot reaches only a few spots
            // far from the base; the Commander reaches any.
            const bool busy = std::any_of(u->orders.begin(), u->orders.end(), [](const sim::Order& o) {
                return o.buildType || o.reclaimFeat || o.repairTarget || o.targetId || o.load || o.unload; });
            if (!smart_ || now < cmdHoldUntil_ || busy || u->buildSiteId) continue;   // a patrol is free time
            if (now < cmdYardUntil_) continue;   // its last search found no water in reach
            bool haveYard = false;
            const sim::UnitType* yard = nullptr;
            for (const auto& o : world.units())
                if (o.alive() && o.type && o.player == player_ && o.type->isStructure() && o.type->isBuilder &&
                    waterOnly(*o.type)) { haveYard = true; break; }
            if (haveYard) continue;
            int factories = 0;
            for (const auto& o : world.units())
                if (o.alive() && o.type && o.player == player_ && o.type->isStructure() && o.type->isBuilder &&
                    !o.underConstruction && (flagsOf(*o.type) & kHasMenu)) ++factories;
            if (factories < 2 || world.player(player_).books.income[1] < 10.0f) continue;
            for (const sim::UnitType* c : menuOf(*u->type))
                if (c->isStructure() && c->isBuilder && waterOnly(*c) && (flagsOf(*c) & kHasMenu)) {
                    const size_t i = typeIndex(c);
                    if (i < noSiteUntil_.size() && now < noSiteUntil_[i]) continue;   // tried a minute ago
                    yard = c; break;
                }
            if (!yard) continue;
            const size_t yi = typeIndex(yard);
            if (typeR_.size() < types_.size()) typeR_.resize(types_.size(), 0.0f);
            if (yi < typeR_.size()) R_ = std::max(typeR_[yi], 2000.0f);   // shipyard water may lie well offshore
            siteBuilder_ = id;
            float sx = 0, sz = 0;
            bool sited = false;
            for (int k = 0; k < 5 && !sited; ++k) sited = findSite(world, u->type, u->x.toFloat(), u->z.toFloat(), yard, sx, sz);
            if (!sited || (haveBase_ && std::hypot(baseX_ - sx, baseZ_ - sz) > ((W - 32) + (H - 128)) / 3)) {
                siteFailed(yi, false, false);   // no water in reach: the type waits a minute
                // The Commander's own search covers the same ground next time (its radius
                // is not kept), so it waits 1, 2, 4, 8, 16 minutes.
                cmdYardUntil_ = now + (1800u << std::min<int>(cmdYardFails_, 4));
                if (cmdYardFails_ < 255) ++cmdYardFails_;
                if (kLogB) std::fprintf(stderr, "ai p%d t%u: commander found no site for %s (R %.0f)\n", player_, now, yard->id.c_str(), R_);
                continue;
            }
            cmdYardFails_ = 0;
            if (kLogB) std::fprintf(stderr, "ai p%d t%u: commander builds %s at %.0f,%.0f\n", player_, now, yard->id.c_str(), sx, sz);
            net::Command c; c.kind = net::Cmd::Build; c.player = uint8_t(player_); c.unitId = id;
            std::strncpy(c.type, yard->id.c_str(), sizeof c.type - 1);
            c.x = sx; c.z = sz; c.queue = net::kQueueReplace;
            sink(c);
            issued_[id] = {yard, sx, sz, now};
            noteSite(world, *yard, sx, sz);
            continue;
        }
        // Smart: a builder only patrolling (pass 2 sends the idle ones round the base)
        // is free for work; retail's never builds again once it patrols.
        const bool onlyPatrol = smart_ && !u->orders.empty() && u->buildSiteId == 0 &&
            std::all_of(u->orders.begin(), u->orders.end(), [](const sim::Order& o) {
                return !o.buildType && !o.reclaimFeat && !o.repairTarget && !o.targetId && !o.load && !o.unload; });
        // Smart: a build order that has started no site in 90 s is given up, and that type
        // waits a minute (a site its builder cannot reach).
        if (smart_ && !u->orders.empty() && u->orders.front().buildType && !u->buildSiteId &&
            world.tickCount() - u->orders.front().issuedTick > 2700) {
            if (builderReach(world, *u) != kReachBase) builderHold_[id] = now + 1800;
            else siteFailed(typeIndex(u->orders.front().buildType), false, false);
            net::Command st; st.kind = net::Cmd::Stop; st.player = uint8_t(player_); st.unitId = id;
            sink(st);
            continue;
        }
        if (!u->orders.empty() && !onlyPatrol) continue;
        // Smart: a builder whose own search failed waits; one shut in goes to its
        // factory's door if it stands in or beside one, and builds nothing from there.
        if (smart_) {
            if (const auto h = builderHold_.find(id); h != builderHold_.end() && now < h->second) continue;
            if (builderReach(world, *u) == kTrapped) {
                float dx = 0, dz = 0;
                const bool door = doorPoint(world, *u, dx, dz);
                if (kLogB) std::fprintf(stderr, "ai p%d t%u: %s %d shut in%s\n", player_, now, u->type->id.c_str(), id, door ? ": to the door" : "");
                if (door) {
                    net::Command m; m.kind = net::Cmd::Move; m.player = uint8_t(player_); m.unitId = id; m.x = dx; m.z = dz;
                    sink(m);
                }
                builderHold_[id] = now + 900;
                continue;
            }
        }
        const sim::UnitType* t = choose(world, u->type);
        const bool kLog = kAiLog;
        if (!t) { if (kLog) std::fprintf(stderr, "ai p%d t%u: %s chose nothing\n", player_, now, u->type->id.c_str()); continue; }
        float sx = 0, sz = 0;
        // Smart: the search radius is the type's own, so a shipyard looking for water
        // far off widens on its own while what is built near the base keeps it small.
        const size_t ti = typeIndex(t);
        if (smart_) {
            if (typeR_.size() < types_.size()) typeR_.resize(types_.size(), 0.0f);
            if (ti < typeR_.size()) R_ = typeR_[ti];
        }
        siteBuilder_ = id;
        bool sited = findSite(world, u->type, u->x.toFloat(), u->z.toFloat(), t, sx, sz);
        // Smart: the site search widens each call (R_ grows 160 px); a big building
        // gets a few widenings now rather than one a think.
        for (int more = 0; smart_ && !sited && more < 4; ++more)
            sited = findSite(world, u->type, u->x.toFloat(), u->z.toFloat(), t, sx, sz);
        // A water building's scan stops at kWaterScanMax: its radius is not kept wider.
        // findSite stops widening at the map's longer side, so on a map smaller than
        // kWaterScanMax that is as far as the scan ever gets: searched out there too.
        const bool water = smart_ && waterOnly(*t);
        const float waterReach = std::min(kWaterScanMax, std::max(W, H));
        if (water) R_ = std::min(R_, kWaterScanMax);
        if (smart_ && ti < typeR_.size()) typeR_[ti] = R_;
        if (!sited) {
            if (kLog) std::fprintf(stderr, "ai p%d t%u: no site for %s (R %.0f)\n", player_, now, t->id.c_str(), R_);
            // Smart: not that type again for a minute (an underwater extractor on dry land)
            // -- when the builder is at the base; one away from it only waits itself.
            if (smart_ && builderReach(world, *u) != kReachBase) builderHold_[id] = now + 1800;
            else if (smart_) siteFailed(ti, water, R_ >= waterReach);
            continue;
        }
        if (water && ti < waterFails_.size()) waterFails_[ti] = 0;
        if (kLog) std::fprintf(stderr, "ai p%d t%u: %s builds %s at %.0f,%.0f\n", player_, now, u->type->id.c_str(), t->id.c_str(), sx, sz);
        // Smart: the radius steps back after a site is found. Retail's only grows (0x40bfe0,
        // 160 px a call); with the smart search's extra calls it reached the map's size
        // in minutes and sent builders across the map while the stores sat full.
        if (smart_ && ti < typeR_.size()) typeR_[ti] = R_ = std::max(480.0f, R_ - 480.0f);
        // Retail rejects a Commander site past ((W-32)+(H-128))/3 of the base (docs/retail-ai.md
        // section 3.4, Builders pass 1). Smart: past kSmartCmdLeash too. On a low income the
        // Commander builds the early base for longer and, the near spots taken, walked to
        // extractors mid-map, where any raid (even a Passive seat's defenders) ended the game.
        if (u->type->commander && haveBase_ &&
            std::hypot(baseX_ - sx, baseZ_ - sz) >
                (smart_ ? std::min(kSmartCmdLeash, ((W - 32) + (H - 128)) / 3) : ((W - 32) + (H - 128)) / 3)) continue;
        net::Command c; c.kind = net::Cmd::Build; c.player = uint8_t(player_); c.unitId = id;
        std::strncpy(c.type, t->id.c_str(), sizeof c.type - 1);
        c.x = sx; c.z = sz; c.queue = net::kQueueReplace;
        sink(c);
        exitFirst(world, *u, sink);
        if (smart_) { issued_[id] = {t, sx, sz, now}; noteSite(world, *t, sx, sz); }
        // The census is the think's: the next builder this think sees this one's silo or
        // anti-nuke (chooseSmart's counts), as it will once the order is in.
        if (censusValid_) { census_.silos += nukeSilo(*t); census_.antis += antiNuke(*t); }
    }
    for (int id : squads_[4].units) {   // pass 2: idle builders patrol the base
        const sim::Unit* u = world.unit(id);
        if (!u || !u->type || !u->orders.empty() || !haveBase_) continue;
        if (std::find(ordered.begin(), ordered.end(), id) != ordered.end()) continue;   // ordered in pass 1
        const float ux = u->x.toFloat(), uz = u->z.toFloat();
        // Smart: one that cannot get to the base does not patrol to it (the route fails
        // and it stands where it is, beside the shipyard that built it): a naval builder
        // patrols open water off the base instead.
        if (smart_ && builderReach(world, *u) != kReachBase) {
            if (builderReach(world, *u) == kTrapped) continue;
            float w1x, w1z, w2x, w2z;
            if (!unitSpot(world, *u, baseX_, baseZ_, w1x, w1z)) continue;
            const float dx = w1x - baseX_, dz = w1z - baseZ_, dd = std::max(1.0f, std::hypot(dx, dz));
            if (!openSpot(world, *u->type, w1x + dx / dd * 320.0f, w1z + dz / dd * 320.0f, ux, uz, w2x, w2z)) continue;
            net::Command m; m.kind = net::Cmd::Move; m.player = uint8_t(player_); m.unitId = id; m.x = w1x; m.z = w1z;
            sink(m);
            net::Command p; p.kind = net::Cmd::Patrol; p.player = uint8_t(player_); p.unitId = id;
            p.x = w2x; p.z = w2z; p.queue = net::kQueueAppend;
            sink(p);
            continue;
        }
        const float d = std::hypot(baseX_ - ux, baseZ_ - uz);
        float px, pz;
        if (u->type->commander) {
            if (buildCapable_ < 5) continue;
            if (d > 640) {
                const double a = double(random(65536)) * (2.0 * 3.14159265358979323846 / 65536.0);
                px = baseX_ - 640 * float(std::sin(a)); pz = baseZ_ - 640 * float(std::cos(a));
            } else { px = 2 * baseX_ - ux; pz = 2 * baseZ_ - uz; }
            net::Command m; m.kind = net::Cmd::Move; m.player = uint8_t(player_); m.unitId = id; m.x = px; m.z = pz;
            sink(m);
            net::Command p; p.kind = net::Cmd::Patrol; p.player = uint8_t(player_); p.unitId = id;
            p.x = baseX_; p.z = baseZ_; p.queue = net::kQueueAppend;
            sink(p);
            continue;
        }
        if (d >= 320) { px = baseX_; pz = baseZ_; }
        else if (d < 16) {
            const double a = double(random(65536)) * (2.0 * 3.14159265358979323846 / 65536.0);
            px = ux - 320 * float(std::sin(a)); pz = uz - 320 * float(std::cos(a));
        } else { px = ux + (baseX_ - ux) / d * 320; pz = uz + (baseZ_ - uz) / d * 320; }
        // Smart: a patrol loops back to where it began; one begun in a factory's yard
        // (a new constructor) came back to stand in it each round. Out of the door first.
        float dx = 0, dz = 0;
        const bool door = smart_ && doorPoint(world, *u, dx, dz);
        if (door) {
            net::Command m; m.kind = net::Cmd::Move; m.player = uint8_t(player_); m.unitId = id; m.x = dx; m.z = dz;
            sink(m);
        }
        net::Command p; p.kind = net::Cmd::Patrol; p.player = uint8_t(player_); p.unitId = id; p.x = px; p.z = pz;
        if (door) p.queue = net::kQueueAppend;
        sink(p);
    }
}

void TaRetailBrain::taskStrike(const sim::World& world, int squad, int src, int64_t R, const CommandSink& sink) {
    auto& S = squads_[size_t(squad)];
    auto& Src = squads_[size_t(src)];
    auto pos = [&](int id, int64_t& x, int64_t& z) {
        const sim::Unit* u = world.unit(id);
        if (!u) return false;
        x = int64_t(u->x.toFloat()); z = int64_t(u->z.toFloat());
        return true;
    };
    if (S.units.empty() && !Src.units.empty()) { S.units.push_back(Src.units.front()); Src.units.erase(Src.units.begin()); }
    auto centre = [&](int64_t& cx, int64_t& cz) {
        int64_t sx = 0, sz = 0, n = 0, x, z;
        for (int id : S.units) if (pos(id, x, z)) { sx += x; sz += z; ++n; }
        if (n) { cx = sx / n; cz = sz / n; }
        return n;
    };
    for (;;) {   // send the farthest straggler back while it is out of range
        if (S.units.size() <= 1) break;
        int64_t cx = 0, cz = 0;
        centre(cx, cz);
        int far = -1;
        int64_t fd = -1, x, z;
        for (size_t i = 0; i < S.units.size(); ++i)
            if (pos(S.units[i], x, z)) {
                const int64_t d = (x - cx) * (x - cx) + (z - cz) * (z - cz);
                if (d > fd) { fd = d; far = int(i); }
            }
        if (far < 0 || fd < R * int64_t(S.units.size())) break;
        Src.units.push_back(S.units[size_t(far)]);
        S.units.erase(S.units.begin() + far);
    }
    {
        int64_t cx = 0, cz = 0;
        if (centre(cx, cz)) {
            const int64_t size = int64_t(S.units.size());
            for (size_t i = 0; i < Src.units.size();) {
                int64_t x, z;
                if (pos(Src.units[i], x, z) && (x - cx) * (x - cx) + (z - cz) * (z - cz) < R * size) {
                    S.units.push_back(Src.units[i]);
                    Src.units.erase(Src.units.begin() + long(i));
                } else ++i;
            }
        }
    }
    if (S.units.empty()) return;
    const size_t size = S.units.size();
    if (size <= 3 || (S.state == 0 && size < 6)) {   // rally at the defences
        float rx, rz;
        if (rallyPoint(world, rx, rz)) {
            S.state = 0;
            for (int id : S.units) {
                if (defending_.count(id)) continue;   // out meeting an intruder (taskDefend)
                // Smart: to open ground or water by the rally point (TotalA.exe 0x4077e0
                // sends ships at the defences on land, and they stopped in the shipyards' bay).
                moveTo(world, id, rx, rz, sink);
            }
            return;
        }
    }
    if (!aggressive_) return;   // defensive levels hold at the rally point
    S.state = 1;   // attack the nearest enemy, no visibility check
    if (smart_) { strikeTargets(world, squad, sink); return; }
    float cx, cz;
    if (!centroid(world, squad, cx, cz)) return;
    const int target = nearestEnemy(world, cx, cz);
    if (!target) return;
    for (int id : S.units) {
        net::Command c; c.kind = net::Cmd::Attack; c.player = uint8_t(player_); c.unitId = id; c.targetId = target;
        sink(c);
    }
}

// The defensive levels (smart): no strikes, but the army meets what comes at the base.
// An intruder is an enemy mobile unit within 768 px (48 cells) of one of our buildings.
// Each gets up to three defenders -- army units (land, naval, air squads) within 2500 px
// that can hit it now -- with an Attack order (that moves even a hold-position unit).
// A defender whose target died or left the zone goes back to the rally point: the
// leash, so a defensive army never chases across the map.
void TaRetailBrain::taskDefend(const sim::World& world, const CommandSink& sink) {
    std::vector<const sim::Unit*> mine;
    for (const auto& u : world.units())
        if (u.alive() && u.type && u.player == player_ && u.type->isStructure()) mine.push_back(&u);
    if (mine.empty()) return;
    // The base's bounding box, 770 px wider all round (768 and a margin for rounding):
    // nothing outside it is within 768 px of a building, so the per-building test is
    // only run for what is.
    float bx0 = mine[0]->x.toFloat(), bx1 = bx0, bz0 = mine[0]->z.toFloat(), bz1 = bz0;
    for (const sim::Unit* s : mine) {
        bx0 = std::min(bx0, s->x.toFloat()); bx1 = std::max(bx1, s->x.toFloat());
        bz0 = std::min(bz0, s->z.toFloat()); bz1 = std::max(bz1, s->z.toFloat());
    }
    bx0 -= 770.0f; bz0 -= 770.0f; bx1 += 770.0f; bz1 += 770.0f;
    auto nearBase = [&](const sim::Unit& e) {
        const float ex = e.x.toFloat(), ez = e.z.toFloat();
        if (ex < bx0 || ex > bx1 || ez < bz0 || ez > bz1) return false;
        for (const sim::Unit* s : mine) {
            const float dx = s->x.toFloat() - ex, dz = s->z.toFloat() - ez;
            if (dx * dx + dz * dz < 768.0f * 768.0f) return true;
        }
        return false;
    };
    std::vector<const sim::Unit*> intruders;
    for (const auto& e : world.units()) {
        if (!e.alive() || !e.type || e.type->isStructure() || e.embarked() || e.underConstruction) continue;
        if (e.player < 0 || e.player >= world.numPlayers() || e.player == player_ || world.allied(e.player, player_)) continue;
        if (nearBase(e)) intruders.push_back(&e);
    }
    float rx = 0, rz = 0;
    const bool rally = rallyPoint(world, rx, rz);
    // Recall: the target is gone or out of the zone.
    for (auto it = defending_.begin(); it != defending_.end();) {
        const sim::Unit* d = world.unit(it->first);
        const sim::Unit* t = world.unit(it->second);
        const bool keep = t && t->alive() && std::find(intruders.begin(), intruders.end(), t) != intruders.end();
        if (!d || !d->alive()) { it = defending_.erase(it); continue; }
        if (keep) { ++it; continue; }
        if (rally) {
            moveTo(world, it->first, rx, rz, sink);
        }
        it = defending_.erase(it);
    }
    // Idle land army inside the base goes out to the rally point (spread over 320 px):
    // the strike task gathers only a squad of five or fewer, so a defensive level's army
    // stood where its factories put it, and 500 parked units walled its builders in.
    if (rally) {
        double sx = 0, sz = 0;
        for (const sim::Unit* m : mine) { sx += m->x.toFloat(); sz += m->z.toFloat(); }
        const float bx = float(sx / double(mine.size())), bz = float(sz / double(mine.size()));
        float radius = 0;
        for (const sim::Unit* m : mine) radius = std::max(radius, std::hypot(m->x.toFloat() - bx, m->z.toFloat() - bz));
        // Ships too (squads 6 and 7), to open water off the rally point: up to 19 stood
        // idle beside their shipyards.
        for (int sq : {2, 3, 6, 7})
            for (int id : squads_[size_t(sq)].units) {
                if (defending_.count(id)) continue;
                const sim::Unit* u = world.unit(id);
                if (!u || !u->alive() || !u->orders.empty() || u->type->canFly) continue;
                if (std::hypot(u->x.toFloat() - bx, u->z.toFloat() - bz) > radius) continue;
                if (sq >= 6) {   // the water off the rally point may lie within the base: one spot, kept
                    // One with no open water it can get to (a closed bay) stays: the rally
                    // point is on land, and it would only go to the shore.
                    float wx = rx, wz = rz;
                    if (!unitSpot(world, *u, rx, rz, wx, wz) ||
                        std::hypot(u->x.toFloat() - wx, u->z.toFloat() - wz) < 160.0f) continue;
                    moveTo(world, id, wx, wz, sink);
                    continue;
                }
                const float jx = float(int(random(321)) - 160), jz = float(int(random(321)) - 160);
                moveTo(world, id, rx + jx, rz + jz, sink);
            }
    }
    if (intruders.empty()) return;
    // Defenders already on each intruder, by its place in `intruders`.
    std::vector<int> assigned(intruders.size(), 0);
    {
        std::unordered_map<int, size_t> at;
        at.reserve(intruders.size());
        for (size_t j = 0; j < intruders.size(); ++j) at.emplace(intruders[j]->id, j);
        for (const auto& [d, t] : defending_)
            if (const auto it = at.find(t); it != at.end()) ++assigned[it->second];
    }
    for (int sq : {2, 3, 6, 7, 8})   // land, naval and air
        for (int id : squads_[size_t(sq)].units) {
            if (defending_.count(id)) continue;
            const sim::Unit* d = world.unit(id);
            if (!d || !d->alive() || !d->type) continue;
            const float dx0 = d->x.toFloat(), dz0 = d->z.toFloat();
            const sim::Unit* best = nullptr;
            size_t bestAt = 0;
            float bd = 2500.0f * 2500.0f;
            for (size_t j = 0; j < intruders.size(); ++j) {
                const sim::Unit* e = intruders[j];
                if (assigned[j] >= 3 || !world.canHitNow(*d, *e)) continue;
                const float dx = e->x.toFloat() - dx0, dz = e->z.toFloat() - dz0, dd = dx * dx + dz * dz;
                if (dd < bd && engageable(world, *d, *e)) { bd = dd; best = e; bestAt = j; }
            }
            if (!best) continue;
            ++assigned[bestAt];
            defending_[id] = best->id;
            if (kAiLog) std::fprintf(stderr, "ai p%d t%u: defend %s -> %s\n", player_, now_, d->type->id.c_str(), best->type->id.c_str());
            net::Command c; c.kind = net::Cmd::Attack; c.player = uint8_t(player_); c.unitId = id; c.targetId = best->id;
            sink(c);
            exitFirst(world, *d, sink);
        }
}

void TaRetailBrain::taskFollow(const sim::World& world, int squad, int lead, const CommandSink& sink) {
    if (squads_[size_t(squad)].units.empty() || squads_[size_t(lead)].units.empty()) return;
    float x, z;
    if (!centroid(world, lead, x, z)) return;
    for (int id : squads_[size_t(squad)].units) {
        if (defending_.count(id)) continue;   // out meeting an intruder (taskDefend)
        // Smart: a unit already marching to about that point keeps its march (keepMarch);
        // ships follow on open water (openSpot).
        moveTo(world, id, x, z, sink);
    }
}

void TaRetailBrain::strikeTargets(const sim::World& world, int squad, const CommandSink& sink, bool onlyLost) {
    struct Member { int id; float x, z; };
    std::vector<Member> ms;
    for (int id : squads_[size_t(squad)].units)
        if (const sim::Unit* u = world.unit(id); u && u->alive()) ms.push_back({id, u->x.toFloat(), u->z.toFloat()});
    if (ms.empty()) return;
    float x0 = ms[0].x, x1 = ms[0].x, z0 = ms[0].z, z1 = ms[0].z;
    for (const auto& m : ms) { x0 = std::min(x0, m.x); x1 = std::max(x1, m.x); z0 = std::min(z0, m.z); z1 = std::max(z1, m.z); }
    const bool alongX = x1 - x0 >= z1 - z0;
    std::stable_sort(ms.begin(), ms.end(), [&](const Member& a, const Member& b) { return alongX ? a.x < b.x : a.z < b.z; });
    const size_t bands = size_t(std::clamp(int(ms.size()) / 6, 1, 4));
    float rx = 0, rz = 0;
    const bool rally = rallyPoint(world, rx, rz, true);
    // The nearest enemy `u` can hit and get to, of the 16 nearest it can hit; 0: none.
    auto reachableTarget = [&](const sim::Unit& u) {
        std::vector<std::pair<double, int>> near;
        for (const auto& o : world.units()) {
            if (!o.alive() || !o.type || o.player < 0 || o.player >= world.numPlayers()) continue;
            if (o.player == player_ || world.allied(o.player, player_) || !world.canHitNow(u, o)) continue;
            if (!u.type->canFly && airborne(o)) continue;
            const double dx = o.x.toFloat() - u.x.toFloat(), dz = o.z.toFloat() - u.z.toFloat();
            near.push_back({dx * dx + dz * dz, o.id});
        }
        const size_t n = std::min<size_t>(16, near.size());
        std::partial_sort(near.begin(), near.begin() + long(n), near.end());
        for (size_t k = 0; k < n; ++k)
            if (const sim::Unit* o = world.unit(near[k].second); o && engageable(world, u, *o)) return near[k].second;
        return 0;
    };
    for (size_t b = 0; b < bands; ++b) {
        const size_t lo = b * ms.size() / bands, hi = (b + 1) * ms.size() / bands;
        float cx = 0, cz = 0;
        for (size_t i = lo; i < hi; ++i) { cx += ms[i].x; cz += ms[i].z; }
        cx /= float(hi - lo); cz /= float(hi - lo);
        // Smart: an aircraft in the air is no strike target. A land army sent after the
        // nearest enemy chased a fighter over the lake and stood on the shore under it:
        // 112 Arm units at one sample (gen2). Its own guns still fire at what flies by.
        const int target = nearestEnemy(world, cx, cz, true);
        const sim::Unit* t = target ? world.unit(target) : nullptr;
        // Every way out below settles the unit's entry in strikeGiven_ -- the target it
        // is left on, or none. An entry left naming a dead target kept tick()'s "lost a
        // target" check true, and this whole retarget ran again every 30 ticks until
        // the next full strike.
        if (!t) {   // no enemy left for this band
            for (size_t i = lo; i < hi; ++i) strikeGiven_.erase(ms[i].id);
            continue;
        }
        const float best = std::hypot(t->x.toFloat() - cx, t->z.toFloat() - cz);
        for (size_t i = lo; i < hi; ++i) {
            const sim::Unit* u = world.unit(ms[i].id);
            if (!u) continue;
            if (detourAt_.count(ms[i].id)) {   // on its way round (detours) to the target it has
                if (const int dt = detourTarget(world, *u, player_)) { strikeGiven_[ms[i].id] = dt; continue; }
                strikeGiven_.erase(ms[i].id);
                if (!u->orders.empty() && u->orders.back().targetId == 0) continue;   // a march round
            }
            // A unit that cannot hit the band's target where it stands (a submarine and a
            // tank on the shore), or cannot get to it (an island across the water), takes
            // the nearest enemy it can hit and get to. With none it goes to its rally
            // point (a ship to open water) rather than stand under an Attack it can never
            // carry out: 167 land units of one AI stood so. (Its point outside the base,
            // as the defensive levels': at the defences they stood in the factories' way.)
            int mine = target;
            if (!world.canHitNow(*u, *t) || !engageable(world, *u, *t)) {
                mine = reachableTarget(*u);
                if (!mine) {
                    strikeGiven_.erase(ms[i].id);
                    // One idle out of every factory's way stays where it is: sent back to
                    // its point each strike, a unit stood on the sites the builders chose
                    // there and none of them began.
                    if (rally && (!u->orders.empty() || nearFactory(world, *u)))
                        moveTo(world, ms[i].id, rx, rz, sink, 256.0f);   // spread: 130 stood in one blob
                    continue;
                }
                if (attackingTarget(world, *u, player_) == mine) { strikeGiven_[ms[i].id] = mine; continue; }
                net::Command c; c.kind = net::Cmd::Attack; c.player = uint8_t(player_); c.unitId = ms[i].id; c.targetId = mine;
                sink(c);
                exitFirst(world, *u, sink);
                strikeGiven_[ms[i].id] = mine;
                orderedAt_[ms[i].id] = now_;
                continue;
            }
            if (onlyLost) {   // only a unit whose given target is gone
                const auto it = strikeGiven_.find(ms[i].id);
                if (it == strikeGiven_.end()) continue;
                if (const sim::Unit* g = world.unit(it->second); g && g->alive()) continue;
            }
            int cur = attackingTarget(world, *u, player_);
            if (!cur) cur = detourTarget(world, *u, player_);   // on its way round to it
            if (cur) {
                const sim::Unit* c = world.unit(cur);
                // It keeps the target it is on: the best, one nearly as near, or one given
                // less than 900 ticks ago that it can still get to; not an aircraft in the
                // air (the ground unit's own).
                const auto at = orderedAt_.find(ms[i].id);
                if ((u->type->canFly || !airborne(*c)) &&
                    (cur == target || std::hypot(c->x.toFloat() - cx, c->z.toFloat() - cz) <= best * 1.125f ||
                     (at != orderedAt_.end() && now_ - at->second < 900 && engageable(world, *u, *c)))) {
                    strikeGiven_[ms[i].id] = cur;
                    continue;
                }
            }
            net::Command c; c.kind = net::Cmd::Attack; c.player = uint8_t(player_); c.unitId = ms[i].id; c.targetId = target;
            sink(c);
            exitFirst(world, *u, sink);
            strikeGiven_[ms[i].id] = target;
            orderedAt_[ms[i].id] = now_;
        }
    }
}

void TaRetailBrain::taskAir(const sim::World& world, const CommandSink& sink) {
    auto& S = squads_[8];
    if (S.units.empty()) return;
    const int W = world.mapW() * 16, H = world.mapH() * 16;
    // The defensive levels (smart) keep their aircraft over the base however many there
    // are: the 5+ patrol to a map edge was an attack by another name. Those out meeting
    // an intruder (taskDefend) are left to it.
    if (S.units.size() < 5 || (smart_ && !aggressive_)) {
        if (!haveBase_) {
            float cx, cz;
            if (!centroid(world, 8, cx, cz)) return;
            const int t = nearestEnemy(world, cx, cz);
            const sim::Unit* e = t ? world.unit(t) : nullptr;
            if (!e) return;
            for (int id : S.units) {
                net::Command c; c.kind = net::Cmd::Patrol; c.player = uint8_t(player_); c.unitId = id;
                c.x = e->x.toFloat(); c.z = e->z.toFloat(); c.queue = net::kQueueAppend;
                sink(c);
            }
            return;
        }
        const int n = 2 + int(random(2));
        for (int k = 0; k < n; ++k) {
            const float x = baseX_ + float(int(random(uint32_t(std::max(1, W / 8)))) - W / 16);
            const float z = baseZ_ + float(int(random(uint32_t(std::max(1, H / 8)))) - H / 16);
            for (int id : S.units) {
                if (defending_.count(id)) continue;
                net::Command c; c.kind = k == 0 ? net::Cmd::Move : net::Cmd::Patrol; c.player = uint8_t(player_);
                c.unitId = id; c.x = x; c.z = z; c.queue = k == 0 ? net::kQueueReplace : net::kQueueAppend;
                sink(c);
            }
        }
        return;
    }
    float x, z;
    if (random(2)) { x = float(random(uint32_t(W))); z = random(2) ? 0.0f : float(H - 1); }
    else { x = random(2) ? 0.0f : float(W - 1); z = float(random(uint32_t(H))); }
    for (int id : S.units) {
        net::Command c; c.kind = net::Cmd::Patrol; c.player = uint8_t(player_); c.unitId = id; c.x = x; c.z = z;
        sink(c);
    }
}

void TaRetailBrain::tick(const sim::World& world, uint32_t now, const CommandSink& sink) {
    now_ = now;
    censusValid_ = boxesValid_ = false;   // counted and boxed afresh for this think
    reach_.clear();
    spots_.clear();
    doorAt_.clear();
    if (!latticeBuilt_) { buildTypeInfo(); buildLattice(world); cache(world); tables(world); lastCache_ = now; cacheRan_ = true; }
    if (smart_ && !dryBlocked_) blockDryTypes(world);
    // Commander hit: hold new builds for 30 + Random(300) ticks. The Commander is kept
    // by id: this was a walk of every unit each tick, to the end of the list -- every
    // tick, for the rest of the game -- once the Commander was dead (an AI plays on
    // without one unless the Commander rule is set) or the player was out. One that is
    // gone is looked for at once, and after that once a second.
    {
        auto mine = [&](const sim::Unit& u) { return u.alive() && u.type && u.player == player_ && u.type->commander; };
        const sim::Unit* cmd = commanderId_ ? world.unit(commanderId_) : nullptr;
        if (cmd && !mine(*cmd)) cmd = nullptr;
        if (!cmd && (commanderId_ || now >= commanderScan_)) {
            commanderId_ = 0; commanderScan_ = now + 30;
            for (const auto& u : world.units())
                if (mine(u)) { cmd = &u; commanderId_ = u.id; break; }
        }
        if (cmd) {
            const int hp = cmd->hp.floorInt();
            if (lastCommanderHp_ >= 0 && hp < lastCommanderHp_) cmdHoldUntil_ = now + 30 + random(300);
            lastCommanderHp_ = hp;
        }
    }
    if (--squadCountdown_ <= 0) {
        squadCountdown_ = 30; assignSquads(world);
        for (auto it = spotFail_.begin(); it != spotFail_.end();) {   // the dead's
            const sim::Unit* u = world.unit(it->first);
            if (!u || !u->alive()) it = spotFail_.erase(it);
            else ++it;
        }
        std::erase_if(doorSent_, [&](const auto& e) { return now - e.second >= 450; });
        // Smart: a striking squad's units whose target died get a new one now, not at
        // the next 300-tick strike (Open Annihilation's "replacing a lost strike").
        if (smart_ && aggressive_)
            for (int sq : {2, 6})
                if (squads_[size_t(sq)].state == 1) {
                    bool lost = false;
                    for (int id : squads_[size_t(sq)].units)
                        if (const auto it = strikeGiven_.find(id); it != strikeGiven_.end())
                            if (const sim::Unit* g = world.unit(it->second); !g || !g->alive()) { lost = true; break; }
                    if (lost) strikeTargets(world, sq, sink, true);
                }
        if (smart_ && !aggressive_) taskDefend(world, sink);
        if (smart_) { clearYards(world, sink); detours(world, sink); }
    }
    for (int k = 1; k <= 9; ++k) {
        Task& T = tasks_[size_t(k)];
        if (now < T.next) continue;
        switch (k) {
        case 1: T.next = now + 30; taskEconomy(world, now, sink); break;
        case 2: T.next = now + 300; taskStrike(world, 2, 3, 20000, sink); break;
        case 3: T.next = now + 150; taskFollow(world, 3, 2, sink); break;
        case 4: T.next = now + (smart_ ? 30 : 90); taskBuilders(world, now, sink); break;
        case 5: T.next = now + 30; break;   // E: no-op
        case 6: T.next = now + 300; taskStrike(world, 6, 7, 50000, sink); break;
        case 7: T.next = now + 150; taskFollow(world, 7, 6, sink); break;
        case 8: T.next = now + 30 + random(900); taskAir(world, sink); break;
        case 9: T.next = now + 30 + random(150); break;   // I: never fed (squad 9 unused)
        }
    }
    if (now >= lastCache_ + 30) {
        cache(world);
        lastCache_ = now;
        if (random(30) == 0) tables(world);
    }
}

}  // namespace ta::ai
