#pragma once

// The lobby's full-window map view: a click on the room's or its CHANGE MAP panel's map
// preview shows the chosen map's own terrain and features (trees, rocks, metal patches,
// ruins) fitted to the window, instead of the small radar picture. GameView draws it
// over the lobby, which keeps running underneath, so a room still starts while a
// player is looking at the map. Display only: nothing here touches the game.
//
// The features are the ones the game has once the map has loaded: the TNT's, then the
// [features] of the .ota schema the game plays for the seats (sim::readMapSchemaFeatures,
// the pick setupMatch makes), through the same install (sim::installedMapFeaturePlane):
// a feature a later one removed, or one the install refuses, is not drawn. Each is
// drawn from client/featureart.h: its GAF art, or its 3D model (wrecks, dragon's
// teeth) as the game projects it, from every feature folder the game reads.

#include <SDL.h>

#include "client/featureart.h"
#include "client/mapview.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ta::hpi { class Vfs; }

class BigMapView {
public:
    // `vfs` is what the map is read through: a view over the game's data that holds a
    // downloaded or verified map's files. It is kept for this view's life (MapView and
    // the feature art borrow it). `players`: the seats the game plays the map for (the
    // highest seated slot + 1, sim::otaPlayerCount, of the room the view is opened
    // over), -1 when not known (the schema with the most starts).
    BigMapView(SDL_Renderer* ren, std::unique_ptr<ta::hpi::Vfs> vfs, const std::string& tntPath,
               int players = -1);
    // A map built in memory (a generated one): no .ota, so the TNT's features only.
    BigMapView(SDL_Renderer* ren, std::unique_ptr<ta::hpi::Vfs> vfs, ta::tnt::Map map);
    ~BigMapView();
    BigMapView(const BigMapView&) = delete;
    BigMapView& operator=(const BigMapView&) = delete;

    // Draw the whole map fitted and centred in `area` (output pixels, no render scale
    // or viewport set); returns the rectangle the map covers.
    SDL_FRect draw(const SDL_FRect& area);
    // The map's size in world pixels (16 per cell).
    float worldW() const;
    float worldH() const;
    // The features of the schema `players` seats play (a seat taken or left in the
    // room): placed again over the same terrain. Nothing for a generated map.
    void setPlayers(int players);
    int players() const { return players_; }
    // Features placed, and of them those drawn from a 3D model (Kind::Model) or as
    // their footprint (a model that did not draw), for the dev harness's log.
    struct Counts { int placed = 0, models = 0, footprints = 0; };
    Counts counts() const { return counts_; }

private:
    struct Sprite { SDL_Texture* tex = nullptr; int w = 0, h = 0, xoff = 0, yoff = 0;
                    ta::featureart::Image::Kind kind{}; };
    void placeFeatures();
    const Sprite* spriteFor(const std::string& name);

    SDL_Renderer* ren_;
    std::unique_ptr<ta::hpi::Vfs> vfs_;   // declared before view_: MapView borrows it
    std::unique_ptr<MapView> view_;
    std::string mapPath_;                 // the .tnt whose .ota names the schemas; empty: generated
    int players_ = -1;
    ta::featureart::Defs defs_;           // every feature file the game reads
    ta::featureart::Painter painter_;
    std::map<std::string, Sprite> sprites_;   // by lowercased feature name; tex null: no art
    Counts counts_;
    struct Placed { float x, y; const Sprite* sprite; };
    std::vector<Placed> placed_;           // every drawn feature, at its anchor cell's corner
};
