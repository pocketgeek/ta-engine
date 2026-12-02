#pragma once

// The pictures of map features for a view with no GameView: the lobby's full-window
// map (client/bigmapview.cpp). No SDL here, so a test can check what it draws.
//
// The definitions are every feature file the game reads -- all of features/, not one
// planet's folder (sim::loadFeatureDefs, GameView::loadFeatureDefs): a schema's wreck
// (features/corpses) or dragon's teeth (features/all worlds) is defined however the
// map's planet is named. A feature is drawn
//   - from its GAF art (`filename` + `seqname`): frame 0, anchored by its own xoff /
//     yoff at the anchor cell's corner, as Cartographer draws it;
//   - else from its 3D model (`object=`, objects3d/<object>.3do): the model with no
//     script, in the game's projection (screen x = x, screen y = z - y/2: appglobals.h
//     kProjY / kProjZ), its origin at the footprint centre (cx*16 + footprintx*8,
//     as GameView stands a feature; a schema record's anchor cell is already its
//     XPos less half the footprint, sim::planPlacement). Each polygon is its
//     texture's mean colour (or its palette colour), shaded by how far it faces up;
//   - else (a model that does not load, or draws nothing) a filled rectangle over its
//     footprint, so a feature the game stands on the map is never missing.

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace ta::hpi { class Vfs; }

namespace ta::featureart {

struct Def {
    std::string filename, seqname;   // GAF art (both lowercased); either empty: none
    std::string object;              // the 3D model (lowercased); empty: none
    std::string category;            // lowercased
    int fx = 1, fz = 1;              // footprint in cells, at least 1
};
// By lowercased name. A later file's section replaces an earlier one's, as
// sim::loadFeatureDefs reads them.
using Defs = std::unordered_map<std::string, Def>;
Defs loadDefs(const hpi::Vfs& vfs);

struct Image {
    enum class Kind : uint8_t { None, Gaf, Model, Footprint };
    Kind kind = Kind::None;
    int w = 0, h = 0;
    // The image pixel that lies on the anchor cell's top-left corner (cx*16, cz*16).
    int xoff = 0, yoff = 0;
    std::vector<uint8_t> rgba;   // w*h*4, straight alpha
    bool empty() const { return w <= 0 || h <= 0; }
};

class Painter {
public:
    explicit Painter(const hpi::Vfs& vfs) : vfs_(vfs) {}
    // The feature's picture. Empty (Kind::None) for a def with neither GAF art nor a
    // model, or when the game palette is missing.
    Image image(const Def& def);

private:
    Image gaf(const Def& def);
    Image model(const Def& def);
    static Image footprint(const Def& def);
    bool loadPalette();
    void loadTextureColours();

    const hpi::Vfs& vfs_;
    bool paletteTried_ = false, havePalette_ = false;
    uint8_t palette_[256][4]{};
    bool texturesLoaded_ = false;
    std::map<std::string, std::array<uint8_t, 3>> textureColour_;   // lowercased name -> mean RGB
};

}  // namespace ta::featureart
