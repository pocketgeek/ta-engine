#pragma once
#include "tnt/mapgen.h"
#include <array>
namespace ta::hpi { class Vfs; }
namespace cart {
// The recipe's typed fields: seed, players, then the sliders in ta::mapgen::kSliderOrder
// (hills, water, shoreline, islands, metal, trees, rocks), each 0-255.
constexpr size_t kGeneratorFields=2+ta::mapgen::kSliders;
using GeneratorFields=std::array<std::string,kGeneratorFields>;
GeneratorFields generatorFields(const ta::mapgen::Params& params);
// Every field is read, the ones the world does not show included (they hold what the
// recipe had); an error names the field as params' world calls it.
bool parseGeneratorFields(const GeneratorFields& fields,ta::mapgen::Params& params,std::string& error);
// Whether a world shows a field: seed and players always, a slider when the world has
// it (ta::mapgen::worldHas -- no sea on the Moon, no hills on Metal, ...).
bool generatorFieldShown(size_t field,uint8_t world);
// A field's label on a world, with its range: the world's own name for the slider
// (LAVA, SCRAP); SHORELINE and ISLANDS say they need a sea while `sea` is false.
std::string generatorFieldLabel(size_t field,uint8_t world,bool sea);
// Whether a recipe of this build on `world` has a sea, for those labels: `waterSet`
// (WATER is not 0) on a world with a WATER slider, else the sea the world always has
// (none, or Water World's all-sea: ta::mapgen::sliderActive's rule).
bool generatorSea(uint8_t world,bool waterSet);
// The version a recipe is generated as. An older build's (version 10) stays one only
// while it is still exactly the saved recipe, so Regenerate restores that map; any
// change makes it this build's version, with the sliders the dialog shows -- SHORELINE
// and ISLANDS included, which a version-10 id does not carry and its generator ignores.
void settleGeneratorVersion(ta::mapgen::Params& params,const std::string& savedRecipe);
// The settings of a saved recipe (the .ota's tageneratorrecipe), refused unless it
// encodes back to exactly the same text (never silently use defaults or other inputs).
bool restoreGeneratorRecipe(const std::string& recipe,ta::mapgen::Params& params,std::string& error);
std::string mapGeneratorRecipe(const ta::hpi::Vfs& vfs,const std::string& mapPath,
                               const std::string& embedded);
}
