// HOVER CARD for a feature (ours; client/hovercard.h has the unit card's rules): the
// pointer resting on a tree, a rock, a wreck, a heap, an ore patch, a vent or any other
// map feature shows a card beside it with what retail's footer says of the feature
// under the pointer, and a few flags the footer leaves to the player's experience.
//
// Retail's readout (TotalA.exe 0x46b78c..0x46b8e5, reached at 0x46aee6 only when no unit
// is under the pointer -- a unit wins): the feature type of the cell under the pointer
// (0x498f49 -> 0x421e60, a footprint cell resolved to its anchor; kept in game state
// +0x2cbc) prints, in palette colour 0x53,
//   - nothing for a `nodisplayinfo` feature (type flags +0xfe bit 10, 0x422c02; tested
//     0x46b7ae) unless a developer switch is on;
//   - its `description` (type +0x80, read 19 characters long at most: GetString n=0x14,
//     0x42258c / 0x4c4951) -- its name (+0x00) under that switch;
//   - then, for one that is not `indestructible` (bit 9, 0x422bd8; tested 0x46b855),
//     " M:%d" when its `metal` (+0xf0) is not 0 and " E:%d" when its `energy` (+0xec)
//     is not 0, each truncated (_ftol), as "%s %s%s" (0x46b876).
// A wreck is a feature like any other: features/corpses/*.tdf all say
// "description=Wreckage" (a heap "Heap"), so retail never names the unit a wreck was,
// and nor does the card.
//
// The card keeps the readout and departs from it in two ways:
//   - nodisplayinfo features (vents, spires, coral, kelp, rails ...) get a card too: the
//     owner asked for cards on the map's features, and a vent is where a geothermal
//     plant goes. The developer switch is not ours to copy.
//   - the full description (19 characters cut "Floating Dragon's Teeth" short), and the
//     flags below the figures: Reclaimable or not, Blocks movement, Metal deposit (an
//     indestructible feature with metal: the ore its cells carry, docs/retail-economy.md;
//     the figure is that per-cell metal, not a reclaim value), Geothermal vent, the hit
//     points of one that weapons can destroy -- what is left of its TDF `damage` after
//     the weapon damage it has taken (World's splash pass adds it up: Feature::dmg, a
//     wreck's corpse footprint), as "left / most" --, Flammable for one fire can burn
//     down, Indestructible for a TDF `indestructible` one (retail's flag word +0xfe bit
//     9, the flag that hides the figures), and "Weapons can't destroy it" for any other
//     that neither weapons nor fire can remove (no `damage`, not flamable: a burnt
//     tree's last stages, which a builder can still reclaim).
// Kept free of the renderer so a test can drive it.
#pragma once

#include "tdf/tdf.h"

#include <algorithm>
#include <string>
#include <vector>

namespace ta::client::featurecard {

struct Facts {
    std::string name;          // the TDF section, lowercase
    std::string description;   // TDF description
    int metal = 0, energy = 0; // TDF metal / energy, int & 0xffff as retail reads them (0x422e40)
    int hp = 0;                // TDF damage
    bool reclaimable = false, blocking = false, indestructible = false;
    bool geothermal = false, noDisplayInfo = false;
    bool flamable = false;     // TDF flamable (type flags +0xfe bit 4, 0x422b19): fire can burn it down
    // An ore patch: indestructible with metal (matchsetup's FeatDef::deposit). Its cells
    // carry (u8)metal each (World::stampFeatureMetal).
    bool deposit() const { return indestructible && metal != 0; }
};

inline Facts factsFrom(const ta::tdf::Node& n, const std::string& name) {
    Facts f;
    f.name = name;
    f.description = n.valueOr("description", "");
    f.metal = int(n.intOr("metal", 0) & 0xffff);
    f.energy = int(n.intOr("energy", 0) & 0xffff);
    f.hp = int(n.intOr("damage", 0));
    f.reclaimable = (n.intOr("reclaimable", 0) & 1) != 0;
    f.blocking = (n.intOr("blocking", 0) & 1) != 0;
    f.indestructible = (n.intOr("indestructible", 0) & 1) != 0;
    f.geothermal = (n.intOr("geothermal", 0) & 1) != 0;
    f.noDisplayInfo = (n.intOr("nodisplayinfo", 0) & 1) != 0;
    f.flamable = (n.intOr("flamable", 0) & 1) != 0;
    return f;
}

enum class Tone { Metal, Energy, Plain, Warn };
struct Row {
    std::string label, value;
    Tone tone = Tone::Plain;
};
struct Card {
    std::string title;
    std::vector<Row> rows;
};

// `taken`: the weapon damage the feature has taken so far (0: none, or not known).
inline Card card(const Facts& f, int taken = 0) {
    Card c;
    c.title = f.description.empty() ? f.name : f.description;
    if (!f.indestructible) {   // retail's " M:%d" / " E:%d" (0x46b7e7 / 0x46b825)
        if (f.metal != 0) c.rows.push_back({"Metal", std::to_string(f.metal), Tone::Metal});
        if (f.energy != 0) c.rows.push_back({"Energy", std::to_string(f.energy), Tone::Energy});
    }
    if (f.deposit()) c.rows.push_back({"Metal deposit", std::to_string(f.metal & 0xff), Tone::Metal});
    if (f.geothermal) c.rows.push_back({"Geothermal vent", "", Tone::Energy});
    c.rows.push_back({f.reclaimable ? "Reclaimable" : "Not reclaimable", "", Tone::Plain});
    if (f.blocking) c.rows.push_back({"Blocks movement", "", Tone::Plain});
    // Weapons destroy it once the damage it has taken reaches its `damage` (never at 0:
    // the sim's damageFeature); fire burns a flamable one down whatever its hit points.
    // Indestructible is the TDF flag alone, the one that hides the figures above.
    const bool hits = !f.indestructible && f.hp > 0, burns = !f.indestructible && f.flamable;
    if (hits) {
        const int left = std::max(0, f.hp - std::max(0, taken));
        c.rows.push_back({"Hit points", std::to_string(left) + " / " + std::to_string(f.hp), Tone::Plain});
    }
    if (burns) c.rows.push_back({"Flammable", "", Tone::Warn});
    if (f.indestructible) c.rows.push_back({"Indestructible", "", Tone::Warn});
    else if (!hits && !burns) c.rows.push_back({"Weapons can't destroy it", "", Tone::Plain});
    return c;
}

}  // namespace ta::client::featurecard
