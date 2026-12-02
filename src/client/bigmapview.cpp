#include "client/bigmapview.h"

#include "hpi/hpi.h"
#include "sim/matchsetup.h"

#include <algorithm>
#include <cctype>
#include <cmath>

BigMapView::BigMapView(SDL_Renderer* ren, std::unique_ptr<ta::hpi::Vfs> vfs, const std::string& tntPath, int players)
    : ren_(ren), vfs_(std::move(vfs)), mapPath_(tntPath), players_(players), painter_(*vfs_) {
    view_ = std::make_unique<MapView>(ren_, *vfs_, tntPath);
    defs_ = ta::featureart::loadDefs(*vfs_);
    placeFeatures();
}

BigMapView::BigMapView(SDL_Renderer* ren, std::unique_ptr<ta::hpi::Vfs> vfs, ta::tnt::Map map)
    : ren_(ren), vfs_(std::move(vfs)), painter_(*vfs_) {
    view_ = std::make_unique<MapView>(ren_, *vfs_, std::move(map));
    defs_ = ta::featureart::loadDefs(*vfs_);
    placeFeatures();
}

BigMapView::~BigMapView() {
    for (auto& [name, sprite] : sprites_)
        if (sprite.tex) SDL_DestroyTexture(sprite.tex);
}

float BigMapView::worldW() const { return float(view_->map().blocksX * 32); }
float BigMapView::worldH() const { return float(view_->map().blocksY * 32); }

void BigMapView::setPlayers(int players) {
    if (players == players_) return;
    players_ = players;
    if (!mapPath_.empty()) placeFeatures();
}

// A feature's picture, made once (client/featureart.h: its GAF art, else its 3D model,
// else its footprint). A name no feature file defines has none: null.
const BigMapView::Sprite* BigMapView::spriteFor(const std::string& name) {
    std::string key = name;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (const auto it = sprites_.find(key); it != sprites_.end()) return it->second.tex ? &it->second : nullptr;
    Sprite& s = sprites_[key];
    const auto def = defs_.find(key);
    if (def == defs_.end()) return nullptr;
    const ta::featureart::Image img = painter_.image(def->second);
    if (img.empty()) return nullptr;
    SDL_Texture* t = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, img.w, img.h);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, img.rgba.data(), img.w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    s = {t, img.w, img.h, img.xoff, img.yoff, img.kind};
    return &s;
}

// Every feature standing once the map has loaded, as the game installs it: the TNT's,
// then the played schema's [features] (TotalA.exe 0x423160; sim::installedMapFeaturePlane,
// one install with setupMatch's), each drawn from its anchor cell: a GAF feature by its
// own offsets from the cell's corner, a 3D one with its model's origin at the
// footprint centre, as the game stands it.
void BigMapView::placeFeatures() {
    placed_.clear();
    counts_ = {};
    const auto& m = view_->map();
    if (m.features.size() != size_t(m.width) * size_t(m.height)) return;
    std::vector<ta::sim::SchemaFeature> schema;
    if (!mapPath_.empty()) schema = ta::sim::readMapSchemaFeatures(*vfs_, mapPath_, players_);
    const auto plane = ta::sim::installedMapFeaturePlane(m, *vfs_, schema);
    std::vector<const Sprite*> art(plane.names.size(), nullptr);
    std::vector<uint8_t> looked(plane.names.size(), 0);
    for (int cz = 0; cz < m.height; ++cz)
        for (int cx = 0; cx < m.width; ++cx) {
            const uint16_t v = plane.cells[size_t(cz) * m.width + cx];
            if (v >= plane.names.size()) continue;
            if (!looked[v]) { looked[v] = 1; art[v] = spriteFor(plane.names[v]); }
            if (!art[v]) continue;
            placed_.push_back({cx * 16.0f, cz * 16.0f, art[v]});
            ++counts_.placed;
            counts_.models += art[v]->kind == ta::featureart::Image::Kind::Model;
            counts_.footprints += art[v]->kind == ta::featureart::Image::Kind::Footprint;
        }
}

SDL_FRect BigMapView::draw(const SDL_FRect& area) {
    const float mapW = worldW(), mapH = worldH();
    if (mapW <= 0 || mapH <= 0 || area.w <= 0 || area.h <= 0) return {};
    const float fit = std::min(area.w / mapW, area.h / mapH);
    const int w = std::max(1, int(mapW * fit)), h = std::max(1, int(mapH * fit));
    const SDL_Rect vp{int(area.x + (area.w - float(w)) / 2), int(area.y + (area.h - float(h)) / 2), w, h};
    // MapView draws from the viewport's corner and never zooms out past filling it.
    const float zoom = std::max(float(w) / mapW, float(h) / mapH);
    view_->setZoom(zoom);
    view_->setOffset(0, 0);
    SDL_RenderSetViewport(ren_, &vp);
    view_->ensureChunks(w, h);
    view_->draw(w, h);
    // Features over the terrain, each anchored at its cell as in the game.
    for (const Placed& p : placed_) {
        const Sprite& s = *p.sprite;
        const SDL_FRect dst{(p.x - s.xoff) * zoom, (p.y - s.yoff) * zoom, s.w * zoom, s.h * zoom};
        SDL_RenderCopyF(ren_, s.tex, nullptr, &dst);
    }
    SDL_RenderSetViewport(ren_, nullptr);
    return {float(vp.x), float(vp.y), float(w), float(h)};
}
