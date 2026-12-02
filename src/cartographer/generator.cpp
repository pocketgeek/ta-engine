#include "cartographer/generator.h"
#include "hpi/hpi.h"
#include "util/virtualpath.h"
#include <charconv>
#include <algorithm>
#include <cctype>
namespace cart {
std::string mapGeneratorRecipe(const ta::hpi::Vfs& vfs,const std::string& mapPath,const std::string& embedded) {
    if(!embedded.empty())return embedded;
    const auto path=ta::vpath::replaceExtension(mapPath,".recipe");
    if(!vfs.has(path))return {};
    const auto bytes=vfs.read(path);return {bytes.begin(),bytes.end()};
}
GeneratorFields generatorFields(const ta::mapgen::Params& p) {
    GeneratorFields fields;
    fields[0]=std::to_string(p.seed);fields[1]=std::to_string(p.players);
    for(int i=0;i<ta::mapgen::kSliders;++i)fields[size_t(2+i)]=std::to_string(ta::mapgen::sliderValue(p,ta::mapgen::kSliderOrder[i]));
    return fields;
}
bool generatorFieldShown(size_t field,uint8_t world) {
    return field<2 || (field<kGeneratorFields && ta::mapgen::worldHas(world,ta::mapgen::kSliderOrder[field-2]));
}
std::string generatorFieldLabel(size_t field,uint8_t world,bool sea) {
    if(field==0)return "SEED (REPRODUCIBLE)";
    if(field==1)return "PLAYERS (2-"+std::to_string(ta::mapgen::kMaxPlayers)+")";
    if(field>=kGeneratorFields)return {};
    const auto slider=ta::mapgen::kSliderOrder[field-2];
    const std::string name=ta::mapgen::sliderLabel(world,slider);
    const bool shape=slider==ta::mapgen::Slider::Shoreline || slider==ta::mapgen::Slider::Islands;
    if(shape && !sea)return name+" (NEEDS "+ta::mapgen::sliderLabel(world,ta::mapgen::Slider::Water)+")";
    if(slider==ta::mapgen::Slider::Shoreline)return name+" (0 LAKES - 255 COAST)";
    return name+" (0-255)";
}
bool generatorSea(uint8_t world,bool waterSet) {
    ta::mapgen::Params p;p.mapType=world<ta::mapgen::kMapTypes?world:uint8_t(ta::mapgen::Green);p.waterDensity=waterSet?255:0;
    // A slider that shapes the sea is active exactly while the recipe has one; a world
    // has SHORELINE or ISLANDS wherever it has a sea at all.
    return ta::mapgen::sliderActive(p,ta::mapgen::Slider::Shoreline) || ta::mapgen::sliderActive(p,ta::mapgen::Slider::Islands);
}
bool parseGeneratorFields(const GeneratorFields& f,ta::mapgen::Params& p,std::string& error) {
    auto next=p;
    auto number=[&](size_t i,uint64_t min,uint64_t max,uint64_t& value) {
        const auto result=std::from_chars(f[i].data(),f[i].data()+f[i].size(),value);
        return result.ec==std::errc{} && result.ptr==f[i].data()+f[i].size() && value>=min && value<=max;
    };
    uint64_t value=0;
    if(!number(0,0,UINT64_MAX,value)) {error="Seed must be an unsigned 64-bit whole number.";return false;}next.seed=value;
    if(!number(1,2,ta::mapgen::kMaxPlayers,value)) {error="Choose 2 to "+std::to_string(ta::mapgen::kMaxPlayers)+" players.";return false;}next.players=uint8_t(value);
    for(int i=0;i<ta::mapgen::kSliders;++i) {
        const auto slider=ta::mapgen::kSliderOrder[i];
        if(!number(size_t(2+i),0,255,value)) {
            // "Hills", "Lava", ...: the label in sentence case.
            std::string name=ta::mapgen::sliderLabel(p.mapType,slider);
            for(size_t c=1;c<name.size();++c)name[c]=char(std::tolower(static_cast<unsigned char>(name[c])));
            error=name+" must be a whole number from 0 to 255.";return false;
        }
        ta::mapgen::sliderValue(next,slider)=uint8_t(value);
    }
    p=next;error.clear();return true;
}
void settleGeneratorVersion(ta::mapgen::Params& params,const std::string& savedRecipe) {
    // An older build's recipe (version 10 or 11) regenerates as it was while it is
    // unedited; an edit makes it this build's recipe, with the sliders the form shows.
    if(params.formatVer==ta::mapgen::Params{}.formatVer)return;
    auto saved=savedRecipe;
    std::transform(saved.begin(),saved.end(),saved.begin(),[](unsigned char c){return char(std::tolower(c));});
    // A version-10 id has no SHORELINE or ISLANDS byte (mapgen.cpp encodeMapId), so the
    // text alone cannot show an edit to either: they are compared with what the saved
    // recipe decodes to.
    const auto was=ta::mapgen::decodeMapId(saved);
    if(ta::mapgen::encodeMapId(params)!=saved || params.shoreline!=was.shoreline || params.islands!=was.islands)
        params.formatVer=ta::mapgen::Params{}.formatVer;
}
bool restoreGeneratorRecipe(const std::string& recipe,ta::mapgen::Params& params,std::string& error) {
    auto encoded=recipe;
    if(encoded.empty()) {error="This map has no saved generator recipe. Use New Map > Random to create one.";return false;}
    // decodeMapId intentionally supplies defaults on malformed input. The editor
    // must reject that fallback: otherwise Regenerate could replace a map with an
    // unrelated seed while appearing to restore its original settings. A recipe of
    // another generator version does not encode back to itself either.
    std::transform(encoded.begin(),encoded.end(),encoded.begin(),[](unsigned char c){return char(std::tolower(c));});
    const auto restored=ta::mapgen::decodeMapId(encoded);
    if(!ta::mapgen::isGeneratedMapId(encoded) || ta::mapgen::encodeMapId(restored)!=encoded) {
        error="The saved generator recipe is malformed or cannot be restored exactly.";return false;
    }
    params=restored;error.clear();return true;
}
}
