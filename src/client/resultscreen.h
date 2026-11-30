#pragma once

// The post-game result screen: retail TA's statistics plate (bitmaps/outcome0.pcx
// under ENDMSN.GUI's Main Menu button) with its per-player table (Name / Kills /
// Losses / Energy and Metal Produced / Excess Energy and Metal / Score), then the
// player's next step. A self-contained modal (own pump + cursor), shown after a
// campaign mission resolves and after a skirmish/multiplayer game ends.
// See docs/retail-campaign.md section 4.3.

#include <SDL.h>

#include <string>
#include <vector>

#include "hpi/hpi.h"

namespace ta {

class MenuMusic;
struct Settings;

enum class ResultChoice { Menu, Retry, Next, NewGame, GameSelect };

// One row of the statistics table. Filled from the sim's per-player counters.
struct ResultRow {
    std::string name;
    int colorSlot = 0;    // the lobby colour: the frame of the row's PlayerColor tile
    int32_t score = 0;    // TA: econ::plateScore (the map's killmul / timemul)
    int kills = 0;        // enemy units destroyed
    int losses = 0;       // own units destroyed
    // TA's plate columns (TotalA.exe 0x41dc20): lifetime energy / metal produced and
    // wasted, each _ftol'd from the player's qword total.
    int32_t energyProduced = 0, metalProduced = 0, energyWasted = 0, metalWasted = 0;
    // On the winning team of a watched game (GameView::resultStats). Not drawn: the
    // watch probe's log line lists these rows (main.cpp, TA_WATCH_END_TEST).
    bool winner = false;
};

// Everything the screen needs beyond the win/lose flag. Every side shares the one plate.
struct ResultStats {
    std::vector<ResultRow> rows;
    int matchSec = 0;   // not drawn: the watch probe's log line
    // A watcher's plate (GameView::resultStats): the line naming the winner, drawn above
    // the title band where a campaign shows the mission name, and the band's word when
    // nobody won ("Game Over"; empty keeps Victory / Defeat).
    std::string watchLine, bandWord;
};

class ResultScreen {
public:
    // Show VICTORY (victory=true) or DEFEAT for `title`. `hasNext` enables the NEXT
    // MISSION button (victory + a mission after this one). `stats` may be empty, in
    // which case the table is omitted. Returns the player's choice. `settings` supplies
    // the cursor scale; `music` keeps the front-end track looping. `skirmishNext`
    // (NewGame or GameSelect, title empty) is where a skirmish's right door leads.
    // menuTip / proceedTip name where the doors really lead when the host knows better
    // (a LAN game's go back to Connect to Server); empty keeps the usual words.
    static ResultChoice run(SDL_Renderer* ren, const hpi::Vfs& vfs, bool victory,
                            const std::string& title, bool hasNext,
                            Settings* settings = nullptr, MenuMusic* music = nullptr,
                            const ResultStats* stats = nullptr,
                            ResultChoice skirmishNext = ResultChoice::Menu,
                            const std::string& menuTip = {}, const std::string& proceedTip = {});
};

}  // namespace ta
