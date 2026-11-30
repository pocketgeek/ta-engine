// missiontool: load a campaign mission (terrain + placed units + the in-sim
// MissionScript) via setupMission, run it through World::tick and print how it
// stands: the units each side has left, the mission outcome (0 undecided,
// 1 won, -1 lost) and the world's state hash.
//
//   missiontool <retail-install-dir> [missionfile[:difficulty]] [seconds]   (default: ac01, 2s)
//   missiontool <retail-install-dir> --campaigns
//
// A dev harness; not shipped in a game.

#include "campaign/campaign.h"
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace ta;

namespace {
void tick(sim::World& w, float seconds) {
    const float dt = 1.0f / 30.0f;
    for (int i = 0; i < int(seconds / dt); ++i) { w.tick(dt); if (w.missionOutcome()) break; }
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: missiontool <retail-install-dir> [missionfile[:difficulty]|--campaigns] [seconds]\n"); return 2; }
    std::string dataRoot = argv[1];
    std::string stem = argc >= 3 ? argv[2] : "ac01";
    const float seconds = argc >= 4 ? float(std::atof(argv[3])) : 2.0f;

    hpi::Vfs vfs = hpi::mountRetailRoot(dataRoot);

    // --campaigns: list the campaign spine (camps/*.tdf) and exit.
    if (stem == "--campaigns") {
        for (const auto& c : ta::loadCampaigns(vfs)) {
            std::printf("%-28s (%s)  %d missions%s%s\n", c.title.c_str(), c.id.c_str(), c.count(),
                        c.altFinal.empty() ? "" : "  +alt ending: ", c.altFinal.c_str());
            for (int i = 0; i < c.count(); ++i)
                std::printf("    %2d. %-18s %s\n", i + 1, c.missions[size_t(i)].stem.c_str(),
                            c.missions[size_t(i)].title.c_str());
        }
        return 0;
    }

    sim::TypeRegistry reg;
    sim::setupRegistry(reg,vfs);

    // ---- full load via setupMission, then run through World::tick ----
    sim::World w;
    int human = 0;
    if (!sim::setupMission(w, reg, vfs, stem, human)) return 1;
    std::printf("=== %s ===\n", stem.c_str());
    std::printf("placed units: %zu at load, human=player%d\n", w.units().size(), human);
    tick(w, seconds);
    int alive[2] = {0, 0};
    for (const auto& u : w.units()) if (u.alive() && (u.player == 0 || u.player == 1)) ++alive[u.player];
    std::printf("after %.0fs: player0=%d player1=%d units, outcome=%d hash=%016llx\n", double(seconds), alive[0],
                alive[1], w.missionOutcome(), static_cast<unsigned long long>(w.stateHash()));
    return 0;
}
