#include "client/featureart.h"

#include "client/modelpiece.h"
#include "gaf/gaf.h"
#include "hpi/hpi.h"
#include "tdf/tdf.h"
#include "tdo/tdo.h"
#include "util/virtualpath.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace ta::featureart {

namespace {
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// A model triangle in the image's plane: screen x / y, the depth the game sorts by
// (z - 2y: larger is farther from the camera, appglobals.h), and its colour.
struct Tri {
    float sx[3], sy[3], d[3];
    uint8_t rgb[3];
};
}  // namespace

Defs loadDefs(const hpi::Vfs& vfs) {
    Defs defs;
    std::vector<std::string> paths;
    try { paths = vfs.list("features"); } catch (const std::exception&) { return defs; }
    for (const std::string& path : paths) {
        if (ta::vpath::extension(path) != ".tdf") continue;
        ta::tdf::Node root;
        try {
            const auto d = vfs.read(path);
            root = ta::tdf::parseText(std::string(d.begin(), d.end()), path);
        } catch (const std::exception&) { continue; }
        for (const std::string& sec : root.childOrder) {
            const ta::tdf::Node* n = root.child(sec);
            if (!n) continue;
            Def def;
            def.filename = lower(n->valueOr("filename", ""));
            def.seqname = lower(n->valueOr("seqname", ""));
            def.object = lower(n->valueOr("object", ""));
            def.category = lower(n->valueOr("category", ""));
            def.fx = std::max(1, int(n->intOr("footprintx", 1)));
            def.fz = std::max(1, int(n->intOr("footprintz", 1)));
            defs[lower(sec)] = std::move(def);
        }
    }
    return defs;
}

bool Painter::loadPalette() {
    if (paletteTried_) return havePalette_;
    paletteTried_ = true;
    try {
        const auto pal = ta::gaf::Palette::fromBytes(vfs_.read("palettes/palette.pal"), "palettes/palette.pal");
        std::copy(&pal.rgba[0][0], &pal.rgba[0][0] + 256 * 4, &palette_[0][0]);
        havePalette_ = true;
    } catch (const std::exception&) {}
    return havePalette_;
}

Image Painter::image(const Def& def) {
    if (!loadPalette()) return {};
    if (!def.filename.empty() && !def.seqname.empty()) {
        Image img = gaf(def);
        if (!img.empty()) return img;
    }
    if (!def.object.empty()) {
        Image img = model(def);
        if (!img.empty()) return img;
    }
    // GAF art that is missing, or a model that draws nothing: the footprint. A def with
    // neither art nor model is no feature the game draws: nothing.
    if (def.object.empty() && (def.filename.empty() || def.seqname.empty())) return {};
    return footprint(def);
}

Image Painter::gaf(const Def& def) {
    Image img;
    ta::gaf::Palette pal{};
    std::copy(&palette_[0][0], &palette_[0][0] + 256 * 4, &pal.rgba[0][0]);
    try {
        const std::string path = "anims/" + def.filename + ".gaf";
        for (auto& sq : ta::gaf::load(vfs_.read(path), pal, -1, path)) {
            if (lower(sq.name) != def.seqname || sq.frames.empty() || sq.frames[0].width <= 0) continue;
            auto& fr = sq.frames[0];
            img.kind = Image::Kind::Gaf;
            img.w = fr.width; img.h = fr.height;
            img.xoff = fr.xoff; img.yoff = fr.yoff;
            img.rgba = std::move(fr.rgba);
            break;
        }
    } catch (const std::exception&) {}
    return img;
}

// Every 3DO texture's mean colour over its opaque pixels (frame 0, through the game
// palette with index 5 transparent: render.tdf transparentcolor, as the model viewer
// loads them). Read once, the first time a model is drawn.
void Painter::loadTextureColours() {
    if (texturesLoaded_) return;
    texturesLoaded_ = true;
    ta::gaf::Palette pal{};
    std::copy(&palette_[0][0], &palette_[0][0] + 256 * 4, &pal.rgba[0][0]);
    std::vector<std::string> paths;
    try { paths = vfs_.list("textures"); } catch (const std::exception&) { return; }
    for (const std::string& path : paths) {
        if (ta::vpath::extension(path) != ".gaf") continue;
        try {
            for (const auto& sq : ta::gaf::load(vfs_.read(path), pal, 5, path)) {
                if (sq.frames.empty()) continue;
                const auto& fr = sq.frames[0];
                uint64_t sum[3] = {0, 0, 0}, n = 0;
                for (size_t i = 0; i + 3 < fr.rgba.size(); i += 4) {
                    if (fr.rgba[i + 3] == 0) continue;
                    for (int c = 0; c < 3; ++c) sum[c] += fr.rgba[i + size_t(c)];
                    ++n;
                }
                if (!n) continue;
                textureColour_.emplace(lower(sq.name), std::array<uint8_t, 3>{uint8_t(sum[0] / n), uint8_t(sum[1] / n),
                                                                              uint8_t(sum[2] / n)});
            }
        } catch (const std::exception&) {}
    }
}

Image Painter::model(const Def& def) {
    ta::tdo::Model m;
    try {
        m = ta::tdo::load(vfs_.read("objects3d/" + def.object + ".3do"));
    } catch (const std::exception&) { return {}; }
    loadTextureColours();
    std::vector<Tri> tris;
    // The pieces at rest (no script runs): each at its parent's offset plus its own.
    // The game's helper-piece rule (client/modelpiece.h) and no selection primitive
    // (TotalA.exe 0x45908a), as the unit renderer draws a model.
    const auto walk = [&](auto&& self, const ta::tdo::Object& o, float ox, float oy, float oz, bool root) -> void {
        ox += o.x; oy += o.y; oz += o.z;
        if (!skipLiveModelPiece(lower(o.name), root))
            for (size_t pi = 0; pi < o.primitives.size(); ++pi) {
                if (int32_t(pi) == o.selectionPrimitive) continue;
                const auto& p = o.primitives[pi];
                if (p.indices.size() < 3) continue;
                std::array<uint8_t, 3> rgb{150, 150, 150};
                if (!p.texture.empty()) {
                    if (const auto it = textureColour_.find(lower(p.texture)); it != textureColour_.end()) rgb = it->second;
                } else {
                    const auto* c = palette_[p.colorIndex & 0xff];
                    rgb = {c[0], c[1], c[2]};
                }
                const auto vert = [&](size_t k, float out[3]) {
                    const size_t vi = size_t(p.indices[k]) * 3;
                    if (vi + 2 >= o.vertices.size()) return false;
                    out[0] = ox + o.vertices[vi]; out[1] = oy + o.vertices[vi + 1]; out[2] = oz + o.vertices[vi + 2];
                    return true;
                };
                float v0[3], a[3], b[3];
                if (!vert(0, v0)) continue;
                for (size_t i = 1; i + 1 < p.indices.size(); ++i) {
                    if (!vert(i, a) || !vert(i + 1, b)) continue;
                    // Lit by how far the face turns up (either winding): a top bright, a side darker.
                    const float ux = a[0] - v0[0], uy = a[1] - v0[1], uz = a[2] - v0[2];
                    const float wx = b[0] - v0[0], wy = b[1] - v0[1], wz = b[2] - v0[2];
                    const float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
                    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (len <= 0) continue;
                    const float shade = 0.55f + 0.45f * std::fabs(ny) / len;
                    Tri t{};
                    const float* vs[3] = {v0, a, b};
                    for (int k = 0; k < 3; ++k) {
                        // The model's +z is away from the camera (up the screen).
                        t.sx[k] = vs[k][0];
                        t.sy[k] = -(vs[k][2] + vs[k][1] * 0.5f);
                        t.d[k] = vs[k][2] - 2.0f * vs[k][1];
                    }
                    for (int c = 0; c < 3; ++c) t.rgb[c] = uint8_t(std::min(255.0f, float(rgb[size_t(c)]) * shade));
                    tris.push_back(t);
                }
            }
        for (const auto& child : o.children) self(self, child, ox, oy, oz, false);
    };
    walk(walk, m.root, 0, 0, 0, true);
    if (tris.empty()) return {};
    float minX = std::numeric_limits<float>::max(), minY = minX, maxX = -minX, maxY = -minX;
    for (const Tri& t : tris)
        for (int k = 0; k < 3; ++k) {
            minX = std::min(minX, t.sx[k]); maxX = std::max(maxX, t.sx[k]);
            minY = std::min(minY, t.sy[k]); maxY = std::max(maxY, t.sy[k]);
        }
    const int x0 = int(std::floor(minX)), y0 = int(std::floor(minY));
    const int w = int(std::ceil(maxX)) - x0 + 1, h = int(std::ceil(maxY)) - y0 + 1;
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024) return {};
    Image img;
    img.kind = Image::Kind::Model;
    img.w = w; img.h = h;
    img.rgba.assign(size_t(w) * size_t(h) * 4, 0);
    std::vector<float> depth(size_t(w) * size_t(h), std::numeric_limits<float>::max());
    // Nearest wins (a smaller z - 2y), sampled at pixel centres.
    for (const Tri& t : tris) {
        float px[3], py[3];
        for (int k = 0; k < 3; ++k) { px[k] = t.sx[k] - float(x0); py[k] = t.sy[k] - float(y0); }
        const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        if (std::fabs(area) < 1e-6f) continue;
        const int bx0 = std::max(0, int(std::floor(std::min({px[0], px[1], px[2]}))));
        const int by0 = std::max(0, int(std::floor(std::min({py[0], py[1], py[2]}))));
        const int bx1 = std::min(w - 1, int(std::ceil(std::max({px[0], px[1], px[2]}))));
        const int by1 = std::min(h - 1, int(std::ceil(std::max({py[0], py[1], py[2]}))));
        for (int y = by0; y <= by1; ++y)
            for (int x = bx0; x <= bx1; ++x) {
                const float cx = float(x) + 0.5f, cy = float(y) + 0.5f;
                const float e0 = ((px[2] - px[1]) * (cy - py[1]) - (py[2] - py[1]) * (cx - px[1])) / area;
                const float e1 = ((px[0] - px[2]) * (cy - py[2]) - (py[0] - py[2]) * (cx - px[2])) / area;
                const float e2 = 1.0f - e0 - e1;
                if (e0 < 0 || e1 < 0 || e2 < 0) continue;
                const float d = e0 * t.d[0] + e1 * t.d[1] + e2 * t.d[2];
                const size_t i = size_t(y) * size_t(w) + size_t(x);
                if (d >= depth[i]) continue;
                depth[i] = d;
                img.rgba[i * 4] = t.rgb[0]; img.rgba[i * 4 + 1] = t.rgb[1]; img.rgba[i * 4 + 2] = t.rgb[2];
                img.rgba[i * 4 + 3] = 255;
            }
    }
    if (std::none_of(depth.begin(), depth.end(), [](float d) { return d != std::numeric_limits<float>::max(); }))
        return {};
    // The origin is image pixel (-x0, -y0) and stands at the footprint centre.
    img.xoff = -x0 - def.fx * 8;
    img.yoff = -y0 - def.fz * 8;
    return img;
}

Image Painter::footprint(const Def& def) {
    Image img;
    img.kind = Image::Kind::Footprint;
    img.w = def.fx * 16; img.h = def.fz * 16;
    img.rgba.resize(size_t(img.w) * size_t(img.h) * 4);
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const bool edge = x == 0 || y == 0 || x == img.w - 1 || y == img.h - 1;
            uint8_t* p = &img.rgba[(size_t(y) * size_t(img.w) + size_t(x)) * 4];
            p[0] = edge ? 60 : 120; p[1] = edge ? 56 : 112; p[2] = edge ? 50 : 100; p[3] = edge ? 230 : 170;
        }
    return img;
}

}  // namespace ta::featureart
