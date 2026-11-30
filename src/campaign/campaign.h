#pragma once

// Campaign spine: the ordered list of missions in a `camps/<name>.tdf` and a small
// controller for progression (current index, win -> next / lose -> retry). SDL-free
// and data-only, so it lives in ta-formats and is testable headless. The actual
// mission run happens elsewhere (setupMission + the server); this just picks which
// mission and tracks how far the player has got. See docs/retail-campaign.md.

#include <memory>
#include <string>
#include <optional>
#include <vector>

namespace ta {
namespace hpi { class Vfs; }

struct CampaignMission {
    // missionname= as written: in TA's camps/*.tdf the mission's display title
    // ("1: A Hero Returns"). When the key is absent, missionfile without its
    // extension, lowercased. It is what campaignChapter looks a mission up by.
    std::string stem;
    std::string otaFile;    // missionfile= ("AC01.ota"): the map setupMission loads
};

struct Campaign {
    std::string file;       // "camps/arm campaign.tdf" (VFS path)
    std::string id;         // "arm campaign" (lowercased stem, the persistence key)
    std::string title;      // "Arm Campaign" (display)
    std::string side;       // [HEADER] campaignside
    std::vector<CampaignMission> missions;
    bool empty() const { return missions.empty(); }
    int count() const { return int(missions.size()); }
};

// Load one campaign from its `camps/*.tdf` VFS path. Returns false if absent/empty.
bool loadCampaign(const hpi::Vfs& vfs, const std::string& file, Campaign& out);

// Every `camps/*.tdf` in the VFS, ordered by id.
std::vector<Campaign> loadCampaigns(const hpi::Vfs& vfs);

// Resolve a mission of a campaign by its stem, without assuming that numeric
// filename suffixes describe campaign order.
struct CampaignChapter {
    int index = 0;
    std::string title;      // "CHAPTER <index + 1>"
    std::string nextStem;   // empty at the last mission
};
std::optional<CampaignChapter> campaignChapter(const Campaign& campaign, const std::string& stem);

// Development only (debug builds; always nullptr under NDEBUG): TA_FORCE_WIN=<seconds>
// or TA_FORCE_LOSE=<seconds> ends a campaign mission through its own scenario
// conditions. The mission `spec` (a room's mission, "<file>.ota[:difficulty]") is read
// through the returned view of `base`, whose .ota differs in its
// [GlobalHeader] rules alone: TA_FORCE_WIN takes the victory rules out and puts
// VictoryTimerRunsOut=<seconds> in their place, TA_FORCE_LOSE adds
// DeathTimerRunsOut=<seconds> (the victory rules stay, so whichever comes first ends
// it). The sim's condition manager then ends the mission as it ends any (the condition
// cue, TA's countdown, the outcome the server broadcasts, ENDMSN). The client and the
// local server it starts read the same environment, so both build the same world.
// nullptr when neither is set (or not a positive number), or the .ota is not in `base`.
std::unique_ptr<hpi::Vfs> forcedOutcomeMission(const hpi::Vfs& base, const std::string& spec);
// The rewrite itself (tests): `ota` with its outcome forced as above, `win` choosing
// which; `seconds` > 0. Unchanged when it has no [GlobalHeader] block.
std::string forceMissionOutcome(const std::string& ota, bool win, int seconds);

}  // namespace ta
