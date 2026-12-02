#pragma once

// Total Annihilation's F1 unit-information dialog (TotalA.exe 3.1c), the parts that
// are rules rather than drawing; docs/retail-gui.md section 3.2 has the whole of it.
//
// F1 (key 0xe2, 0x495e90 case 0x4960ea) calls 0x4942e0, which opens UNITINFOx.GUI with
// open-flag 0x1000 (0x4943c8), points its HOTR surface at unitpics\<unitname>.PCX
// (0x494290 draws it 1:1), adds the eight row labels and the eight strings of
// 0x489280 as "TEXT" labels (0x4ab1b0, attribs 0x411, colour 15), and writes the
// type's name into NAME (0x494717). DONE ("OK"; Enter and Esc) closes it with the
// allsound entry smlbutton (handler 0x494220). Nothing in it touches the game.
// GameView drives it (client/gameview_unitinfo.cpp) through the .GUI runtime.
//
// Deliberate deviations (the owner's choice, docs/ta-port-plan.md "Known deviations"):
// F1 with a dialog up closes it (retail stacks another); the container is a plain
// dark panel with a stone bevel (kPanel*) instead of commongui BackTile tiled;
// Build Time is the game time one builder takes (buildTimeText), not the FBI number;
// and the dialog is wider and grows to add Sensors and Weapons sections (sheet()).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "client/rangerings.h"
#include "sim/retailsplash.h"
#include "sim/sim.h"
#include "sim/taweapons.h"

namespace ta::client::unitinfo {

inline constexpr const char* kGui = "unitinfox";   // the only file opened (string 0x509480)

// The row labels 0x494444..0x494669 add, at container-relative (x, y). No colons;
// "Cost" and "Statistics" are headers 10 px left of their rows.
struct Label { const char* text; int x, y; };
inline constexpr Label kLabels[] = {
    {"Cost", 130, 32},          {"Energy", 140, 47},        {"Metal", 140, 62},
    {"Build Time", 140, 77},    {"Statistics", 130, 92},    {"Max Velocity", 140, 107},
    {"Acceleration", 140, 122}, {"Turn Rate", 140, 137},
};
// 0x49468b..0x4946f2: value i at (240, 32 + 15 i), one per row.
inline constexpr int kValueX = 240, kValueY = 32, kValueStep = 15;
// 0x4ab1b0's label: height 15, colour 15, width -1 = container width - x - 5;
// the caller then sets attribs 0x411 (left-aligned: no centre / right bits).
inline constexpr int kTextH = 15;
inline constexpr uint32_t kTextColor = 15, kTextAttribs = 0x411;
inline int textWidth(int containerW, int x) { return containerW - x - 5; }

// The ticks per second the rates are scaled by: 0x4b6330 returns [[0x51fbd0]+0xe8],
// set once to 30 at 0x49e98f, whatever the game speed.
inline constexpr double kTicksPerSecond = 30;

// The container's background (a deviation: retail tiles commongui BackTile, which
// reads as a grid of bars behind the text). The colours are the retail dialogs'
// own (bitmaps\drestart.pcx's frame and fill): rings from the outside in, one
// pixel each at UI SCALE 1, then the fill.
struct Rgb { uint8_t r, g, b; };
inline constexpr Rgb kPanelRings[] = {{91, 91, 91}, {155, 155, 155}, {123, 123, 123}, {75, 75, 75}, {7, 15, 0}};
inline constexpr Rgb kPanelFill{27, 23, 17};

// The game ticks one builder takes over `buildTime` at its `workerTime`, as the
// sim works it (World::econBuildFraction, docs/retail-economy.md "Build step"):
// each tick takes floor(workerTime / 30) / buildTime off the remaining fraction,
// in float, until none is left. -1 when it never finishes (workerTime < 30).
inline int32_t buildTicks(float buildTime, float workerTime) {
    const float amt = std::floor(float(int32_t(workerTime)) / 30.0f);
    if (amt <= 0) return -1;
    const float bt = std::max(buildTime, 1.0f);
    float rem = 1.0f;
    for (int32_t n = 1; n <= 10'000'000; ++n) {
        const float c = std::clamp(rem - amt / bt, 0.0f, 1.0f);
        if (c >= rem) return -1;   // a step below float precision: never done
        rem = c;
        if (rem <= 0) return n;
    }
    return -1;
}

// Game ticks as a compact time: "8.3 s" under ten seconds, "45 s", "1 min 30 s",
// "2 min", "1 h 5 min" (normal speed: 30 ticks a second).
inline std::string formatTicks(int32_t ticks) {
    char b[32];
    const double s = double(ticks) / kTicksPerSecond;
    if (s < 9.95) {
        std::snprintf(b, sizeof b, "%.1f s", s);
        return b;
    }
    const long n = std::lround(s);
    if (n < 60) std::snprintf(b, sizeof b, "%ld s", n);
    else if (n < 3600 && n % 60 == 0) std::snprintf(b, sizeof b, "%ld min", n / 60);
    else if (n < 3600) std::snprintf(b, sizeof b, "%ld min %ld s", n / 60, n % 60);
    else std::snprintf(b, sizeof b, "%ld h %ld min", n / 3600, (n % 3600) / 60);
    return b;
}

// Does `builder`'s build menu list `t`? (Its canbuild tree, TypeRegistry::buildable.)
inline bool canBuild(const sim::TypeRegistry& reg, const sim::UnitType& builder, const sim::UnitType& t) {
    if (!builder.isBuilder || buildTicks(t.buildTime, builder.workerTime) < 0) return false;
    const auto lower = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string id = lower(t.id);
    for (const auto& b : reg.buildable(builder.id))
        if (lower(b) == id) return true;
    return false;
}

// The builder Build Time is for: the first of `selected` (the player's own selected
// units' types, in selection order) that can build `t`; else the type's usual
// builder -- a factory if any lists it, else a mobile constructor, the fastest of
// those (highest workerTime; ties in the registry's name order). Null when nothing
// builds it (the Commanders).
inline const sim::UnitType* builderFor(const sim::TypeRegistry& reg, const sim::UnitType& t,
                                       const std::vector<const sim::UnitType*>& selected) {
    for (const sim::UnitType* s : selected)
        if (s && canBuild(reg, *s, t)) return s;
    const sim::UnitType* best = nullptr;
    for (const auto& [id, b] : reg.types()) {
        if (!canBuild(reg, b, t)) continue;
        if (!best || (b.producesUnits() && !best->producesUnits()) ||
            (b.producesUnits() == best->producesUnits() && b.workerTime > best->workerTime))
            best = &b;
    }
    return best;
}

// The Build Time row: the time `builder` alone takes at normal speed (assist
// shortens it), "N/A" with no builder.
inline std::string buildTimeText(const sim::UnitType& t, const sim::UnitType* builder) {
    const int32_t ticks = builder ? buildTicks(t.buildTime, builder->workerTime) : -1;
    return ticks < 0 ? std::string("N/A") : formatTicks(ticks);
}

// 0x489280's PropList: the eight value strings, row by row. Cost and Statistics
// are wsprintf("\n") (shown blank); energy and metal _ftol of the float costs;
// build time the FBI integer as it is (work units, not seconds) -- here
// buildTimeText for `builder` instead (a deviation, above). A mobile unit
// (bmcode byte +0x22f != 0) gets its speed, acceleration and turn rate in "m/s",
// "m/s/s" and "deg/s" (a world unit is 0.4 m: double 0.4 at 0x4fd738; 16.16 fixed
// to float by 2^-16 at 0x4fd730; 360/65536 at 0x4fd740); a building "N/A" thrice.
inline std::vector<std::string> values(const sim::UnitType& t, const sim::UnitType* builder) {
    std::vector<std::string> out;
    char b[64];
    out.emplace_back();
    std::snprintf(b, sizeof b, "%d", int(t.buildCostEnergy)); out.emplace_back(b);
    std::snprintf(b, sizeof b, "%d", int(t.buildCostMetal)); out.emplace_back(b);
    out.push_back(buildTimeText(t, builder));
    out.emplace_back();
    if (t.buildMovementCode != 0) {
        const auto fx = [](int32_t v) { return double(float(double(v) * (1.0 / 65536.0))); };
        std::snprintf(b, sizeof b, "%.1f %s ", kTicksPerSecond * fx(t.maxVel.v) * 0.4, "m/s");
        out.emplace_back(b);
        std::snprintf(b, sizeof b, "%.2f %s", kTicksPerSecond * fx(t.accel.v) * 0.4, "m/s/s");
        out.emplace_back(b);
        std::snprintf(b, sizeof b, "%.0f %s", kTicksPerSecond * double(uint16_t(t.turnRate)) * 0.0054931640625,
                      "deg/s");
        out.emplace_back(b);
    } else {
        for (int i = 0; i < 3; ++i) out.emplace_back("N/A");
    }
    return out;
}

// ---- The engine's additions (the owner's request; not retail): a Sensors column
// beside Cost / Statistics and a Weapons table under them, both as the sim applies
// them. Distances are metres at retail's own 0.4 m a world pixel (the scale Max
// Velocity uses, 0x4fd738), so ranges and speeds compare.
inline constexpr double kMetresPerPx = 0.4;

// A distance in world pixels as metres: one decimal under 10 m, else whole metres.
inline std::string metres(double px) {
    char b[32];
    const double m = px * kMetresPerPx;
    if (m < 9.95) std::snprintf(b, sizeof b, "%.1f m", m);
    else std::snprintf(b, sizeof b, "%ld m", std::lround(m));
    return b;
}

// A weapon's reload in game ticks: hundredths under 10 s ("0.83 s"), then
// formatTicks.
inline std::string reloadText(int32_t ticks) {
    if (ticks >= 300) return formatTicks(ticks);
    char b[32];
    std::snprintf(b, sizeof b, "%.2f s", double(ticks) / kTicksPerSecond);
    return b;
}

// The container: retail's 325 x 190 widened for the Sensors column and the
// Weapons table; its height grows with the table (sheet()).
inline constexpr int kWidth = 480;
// Sensors: a header in line with "Cost", then a row per sensor the type has, its
// value right-aligned on the table's last column (kColumnRight[3]).
inline constexpr int kSensorHeadX = 315, kSensorLabelX = 325;
// Weapons: under the eight retail rows and the picture, the full width. The
// header row carries the column names, right-aligned on kColumnRight like the
// numbers under them; a weapon's notes go on a second line, indented.
inline constexpr int kWeaponsY = kValueY + kValueStep * 8 + 8;
inline constexpr int kWeaponHeadX = 20, kWeaponNameX = 30, kWeaponNoteX = 40;
inline constexpr int kColumnRight[4] = {280, 345, 410, 465};
inline constexpr const char* kColumns[4] = {"Damage", "Range", "Reload", "Splash"};
inline constexpr int kNameMaxW = 180;   // a longer name is cut with "..."
// DONE stays at retail's (20, 145) when there is no table, and goes under one
// when there is; the container ends 25 px under it, as retail's.
inline constexpr int kDoneY = 145, kDoneH = 20, kDoneGap = 8, kBottomMargin = 25;
inline constexpr const char* kVariesNote = "* default damage; some units take more or less";

// The sensor rows: (label, value). Sight always; radar, sonar and the jammers
// when the type has them. `s` is rangeRingStats: sight, radar and sonar as
// World::sightDistance / radarDistance / sonarDistance give them (DOUBLE SIGHT
// doubles them), radar's disc grown by 2 x the unit's height where it stands (the
// sim's, World::rebuildVisibleLists) -- the type's own at height 0 for a picture.
inline std::vector<std::pair<std::string, std::string>> sensorRows(const RangeRingStats& s) {
    std::vector<std::pair<std::string, std::string>> out;
    out.emplace_back("Sight", metres(s.sight));
    if (s.radar > 0) out.emplace_back("Radar", metres(s.radar));
    if (s.sonar > 0) out.emplace_back("Sonar", metres(s.sonar));
    if (s.radarJam > 0) out.emplace_back("Radar Jammer", metres(s.radarJam));
    if (s.sonarJam > 0) out.emplace_back("Sonar Jammer", metres(s.sonarJam));
    return out;
}

// One weapon of the table, as World fires it (sim.cpp, the weapon update):
//   damage  DAMAGE default (Weapon::damageVs with no category entry), " xN" for a
//           burst of N shots (the burst emitter), "*" when some unit category
//           takes another amount;
//   range   Weapon::range; an interceptor's coverage instead (the square
//           World::interceptorScan guards; its range reaches the whole map);
//   reload  reloadtime in whole ticks (reloadTicks), "-" for a stockpile weapon
//           (a shot spends stock and sets no reload);
//   splash  the radius the blast hurts units in: retailSplashWindow's whole
//           pixels, areaofeffect >> 1 (retailSplashUnits). "-" for aoe <= 16,
//           whose shot hurts only the unit it strikes (retailDirectHitOnly); one
//           that lands on the ground or a feature still splashes aoe >> 1;
//   note    D-gun (World::isDgunSlot), manual fire (commandfire), air only
//           (toairweapon), water only (waterweapon), paralyzer, interceptor;
//           a stockpile's build time and costs per missile, else the costs of
//           a shot (energypershot / metalpershot).
struct WeaponRow {
    std::string name, damage, range, reload, splash, note;
    bool varies = false;
};

inline std::string shotCost(float metal, float energy) {
    char b[64];
    std::string out;
    if (metal > 0) { std::snprintf(b, sizeof b, "%.0f M", double(metal)); out = b; }
    if (energy > 0) {
        std::snprintf(b, sizeof b, "%.0f E", double(energy));
        out += (out.empty() ? "" : " + ") + std::string(b);
    }
    return out;
}

// One row per distinct weapon slot (WEAPON1..3; a section met before is skipped).
inline std::vector<WeaponRow> weaponRows(const sim::UnitType& t) {
    std::vector<WeaponRow> out;
    std::vector<int> seen;
    for (size_t i = 0; i < t.weapons.size(); ++i) {
        const sim::Weapon& w = t.weapons[i];
        if (w.taId <= 0 || std::find(seen.begin(), seen.end(), w.taId) != seen.end()) continue;
        seen.push_back(w.taId);
        WeaponRow r;
        r.name = w.name.empty() ? w.section : w.name;
        for (const auto& [cat, amount] : w.dmgVs) r.varies = r.varies || amount != int32_t(w.damage);
        r.damage = std::to_string(w.damage);
        if (w.burst > 1) r.damage += " x" + std::to_string(w.burst);
        if (r.varies) r.damage += "*";
        const bool interceptor = w.hasTaFlag(sim::kWInterceptor) && w.coverage > 0;
        r.range = metres(interceptor ? w.coverage : w.range);
        const bool stockpile = w.hasTaFlag(sim::kWStockpile);
        r.reload = stockpile ? std::string("-") : reloadText(w.reloadTicks);
        const uint16_t aoe = uint16_t(w.aoe);
        r.splash = sim::retailDirectHitOnly(aoe, true)
            ? std::string("-")
            : metres(double(sim::retailSplashWindow(0, 0, aoe, 1, 1).radius));
        std::vector<std::string> notes;
        if (sim::World::isDgunSlot(t, int(i))) notes.emplace_back("D-gun");
        else if (w.commandFire) notes.emplace_back("manual fire");
        if (w.hasTaFlag(sim::kWToAirWeapon)) notes.emplace_back("air only");
        if (w.hasTaFlag(sim::kWWaterWeapon)) notes.emplace_back("water only");
        if (w.hasTaFlag(sim::kWParalyzer)) notes.emplace_back("paralyzer");
        if (interceptor) notes.emplace_back("interceptor");
        const std::string cost = shotCost(w.metalPerShot, w.energyPerShot);
        if (stockpile) notes.push_back("stockpile: " + formatTicks(w.reloadTicks) + (cost.empty() ? "" : ", " + cost + " each"));
        else if (!cost.empty()) notes.push_back(cost + " a shot");
        for (size_t k = 0; k < notes.size(); ++k) r.note += (k ? ", " : "") + notes[k];
        out.push_back(std::move(r));
    }
    return out;
}

// `s` cut with "..." to fit `maxW` px.
using Measure = std::function<int(const std::string&)>;
inline std::string fit(const std::string& s, int maxW, const Measure& measure) {
    if (measure(s) <= maxW) return s;
    std::string t = s;
    while (!t.empty() && measure(t + "...") > maxW) t.pop_back();
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t + "...";
}

// The whole dialog: every TEXT label in order (the retail rows and values, the
// Sensors column, the Weapons table), DONE's y and the container's size.
struct Text { std::string text; int x = 0, y = 0; };
struct Sheet { int w = kWidth, h = 0, doneY = kDoneY; std::vector<Text> texts; };
inline Sheet sheet(const sim::UnitType& t, const sim::UnitType* builder, const RangeRingStats& sensors,
                   const Measure& measure) {
    Sheet out;
    for (const auto& l : kLabels) out.texts.push_back({l.text, l.x, l.y});
    const auto v = values(t, builder);
    for (size_t i = 0; i < v.size(); ++i) out.texts.push_back({v[i], kValueX, kValueY + kValueStep * int(i)});
    const auto right = [&](const std::string& s, int col, int yy) {
        out.texts.push_back({s, kColumnRight[col] - measure(s), yy});
    };
    out.texts.push_back({"Sensors", kSensorHeadX, kValueY});
    int y = kValueY;
    for (const auto& [label, value] : sensorRows(sensors)) {
        y += kValueStep;
        out.texts.push_back({label, kSensorLabelX, y});
        right(value, 3, y);
    }
    const auto rows = weaponRows(t);
    if (rows.empty()) {
        out.h = kDoneY + kDoneH + kBottomMargin;
        return out;
    }
    y = kWeaponsY;
    out.texts.push_back({"Weapons", kWeaponHeadX, y});
    for (int c = 0; c < 4; ++c) right(kColumns[c], c, y);
    bool varies = false;
    const int noteW = kWidth - kWeaponNoteX - 10;
    for (const auto& r : rows) {
        y += kValueStep;
        out.texts.push_back({fit(r.name, kNameMaxW, measure), kWeaponNameX, y});
        right(r.damage, 0, y);
        right(r.range, 1, y);
        right(r.reload, 2, y);
        right(r.splash, 3, y);
        if (!r.note.empty()) {
            y += kValueStep;
            out.texts.push_back({fit(r.note, noteW, measure), kWeaponNoteX, y});
        }
        varies = varies || r.varies;
    }
    if (varies) {
        y += kValueStep;
        out.texts.push_back({fit(kVariesNote, kWidth - kWeaponNameX - 10, measure), kWeaponNameX, y});
    }
    out.doneY = y + kValueStep + kDoneGap;
    out.h = out.doneY + kDoneH + kBottomMargin;
    return out;
}

// NAME: the type's `name` (type +0x00, char[32]); the description is not shown.
inline std::string name(const sim::UnitType& t) { return t.name.substr(0, 31); }

// HOTR's picture: 0x4290f0(buf, "unitpics", unitname, "PCX").
inline std::string picturePath(const sim::UnitType& t) {
    return "unitpics/" + (t.classicFbi.unitName.empty() ? t.id : t.classicFbi.unitName) + ".pcx";
}

// Open-flag 0x1000 (0x4a826c..0x4a829c): the container centred, in integer halves,
// in the screen area beside the side panel (retail: x = (W - 128 - w) / 2 + 128,
// y = (H - h) / 2), then held on screen. The engine passes its world view's span
// for retail's area right of the 128 columns, the side panel on either side.
struct Pos { int x = 0, y = 0; };
inline Pos place(int areaX, int areaW, int screenW, int screenH, int w, int h) {
    Pos p{areaX + (areaW - w) / 2, (screenH - h) / 2};
    p.x = std::clamp(p.x, 0, std::max(0, screenW - w));
    p.y = std::clamp(p.y, 0, std::max(0, screenH - h));
    return p;
}

}  // namespace ta::client::unitinfo
