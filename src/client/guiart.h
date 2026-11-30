#pragma once

// Shared helpers for the full-screen screens: the mapping from the 640x480 space every
// .gui is authored in onto the real window (so they agree on letterboxing), and the
// side emblem's name in logos.gaf.

#include <SDL.h>

#include <string>

#include "gaf/gaf.h"

namespace ta::hpi { class Vfs; }

namespace ta {

// A side's emblem: sequence factionLogoSequence(side) of anims/<kFactionLogoGaf>.gaf,
// frame = the player's colour slot (TA's logos.gaf: Arm32Lt / Core32Lt, ten colours
// each). Empty for a side with no emblem there (a mod's own).
inline constexpr const char* kFactionLogoGaf = "logos";
std::string factionLogoSequence(std::string side);
// A side name or prefix (ARM / CORE / COR, any case) as its gamedata/sidedata.tdf
// index (ta::sides::find; ResultStats::faction); -1 for any other name.
int factionIndex(const std::string& side);

// Maps .gui coordinates onto the window: uniform scale, centred, never cropped, so a
// 640x480 layout keeps its proportions on a 32:9 display instead of stretching.
struct GuiLayout {
    float scale = 1;
    float ox = 0, oy = 0;

    GuiLayout() = default;
    GuiLayout(int winW, int winH, float baseW = 640, float baseH = 480) {
        scale = std::min(float(winW) / baseW, float(winH) / baseH);
        ox = (float(winW) - baseW * scale) / 2;
        oy = (float(winH) - baseH * scale) / 2;
    }
    SDL_FRect rect(float x, float y, float w, float h) const {
        return {ox + x * scale, oy + y * scale, w * scale, h * scale};
    }
    float px(float x) const { return ox + x * scale; }
    float py(float y) const { return oy + y * scale; }
    bool hit(float x, float y, float w, float h, float mx, float my) const {
        SDL_FRect r = rect(x, y, w, h);
        return mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
    }
};

}  // namespace ta
