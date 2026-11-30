#pragma once

// The front-end's button clicks, the SDL-free part (client/menusfx.h plays them).
//
// A click is a gamedata/allsound.tdf entry (client/guisound.h; docs/retail-gui.md
// section 1.6) or a WAV under sounds/. The clicks play as unsigned 8-bit mono
// 11025 Hz, so the level is applied around 128 (silence).

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <vector>


namespace ta::menuclick {

// The format every click is played in (the shipped WAVs' own; others are converted).
constexpr int kRate = 11025;

// The allsound.tdf entries for each kind of button on our own panels, which have no
// .gui (the SETTINGS, LOAD REPLAY, BENCHMARK and server pages), after what retail's
// handlers play for the same kind: a button that opens another page and an on/off
// choice as the Options pages' (TotalA.exe 0x45fced SPEEDS / 0x45e183 ANTI: Options),
// one that confirms as a big screen button (LoadGame 0x44afe9, JOINGAME 0x4439dc:
// BigButton), one that backs out as CANCEL / PrevMenu (0x45fd8c: Previous).
inline constexpr const char* kForward = "OPTIONS";
inline constexpr const char* kOk = "BIGBUTTON";
inline constexpr const char* kBack = "PREVIOUS";
inline constexpr const char* kToggle = "OPTIONS";

// The played PCM: the click at a UI level that sits above the (soft, ~45/128) menu
// music, under the Options MASTER and SOUND EFFECTS sliders (0..256 each, both full
// by default, which leaves the UI level as it always was).
inline std::vector<uint8_t> level(const std::vector<uint8_t>& u8, int master, int sfx) {
    master = std::clamp(master, 0, 256);
    sfx = std::clamp(sfx, 0, 256);
    std::vector<uint8_t> out(u8.size());
    for (size_t i = 0; i < u8.size(); ++i) {
        const int64_t d = int64_t(int(u8[i]) - 128) * 100 * master * sfx / (int64_t(128) * 256 * 256);
        out[i] = uint8_t(std::clamp<int64_t>(128 + d, 0, 255));
    }
    return out;
}

}  // namespace ta::menuclick
