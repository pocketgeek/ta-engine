#include "campaign/campaign.h"

#include <algorithm>
#include <unordered_map>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hpi/hpi.h"
#include "tdf/tdf.h"
#include "util/devenv.h"
#include "util/virtualpath.h"

namespace ta {
namespace {

// "camps/Arm Campaign.tdf" -> "arm campaign"
std::string stemOf(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    size_t start = slash == std::string::npos ? 0 : slash + 1;
    size_t dot = path.find_last_of('.');
    size_t end = (dot == std::string::npos || dot < start) ? path.size() : dot;
    std::string s = path.substr(start, end - start);
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

std::string titleCase(const std::string& id) {
    // Title case, but keep short function words lowercase unless they lead.
    static const char* kSmall[] = {"of", "the", "and", "a", "an", "in", "to"};
    std::string out;
    size_t i = 0;
    bool first = true;
    while (i < id.size()) {
        size_t j = id.find(' ', i);
        std::string w = id.substr(i, j == std::string::npos ? std::string::npos : j - i);
        bool small = false;
        for (const char* s : kSmall) if (w == s) small = true;
        if (!w.empty() && (first || !small)) w[0] = char(std::toupper((unsigned char)w[0]));
        if (!out.empty()) out += ' ';
        out += w;
        first = false;
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return out;
}

}  // namespace

bool loadCampaign(const hpi::Vfs& vfs, const std::string& file, Campaign& out) {
    if (!vfs.has(file)) return false;
    std::vector<uint8_t> bytes = vfs.read(file);
    tdf::Node root = tdf::parseText(std::string(bytes.begin(), bytes.end()), file);

    out = Campaign{};
    out.file = file;
    out.id = stemOf(file);
    out.title = titleCase(out.id);
    if (const tdf::Node* h = root.child("header")) out.side = h->valueOr("campaignside", "");

    // Missions are [MISSION0], [MISSION1], ... contiguous in retail; stop at the
    // first gap so a stray later section can't reorder the campaign.
    for (int n = 0;; ++n) {
        const tdf::Node* m = root.child("mission" + std::to_string(n));
        if (!m) break;
        CampaignMission cm;
        cm.otaFile = m->valueOr("missionfile", "");
        cm.stem = m->valueOr("missionname", "");
        if (cm.stem.empty() && !cm.otaFile.empty()) cm.stem = stemOf(cm.otaFile);
        if (!cm.stem.empty()) out.missions.push_back(std::move(cm));
    }
    return !out.missions.empty();
}

std::vector<Campaign> loadCampaigns(const hpi::Vfs& vfs) {
    std::vector<Campaign> camps;
    for (const std::string& p : vfs.list("camps/")) {
        if (p.size() < 4) continue;
        std::string ext = p.substr(p.size() - 4);
        for (char& c : ext) c = char(std::tolower((unsigned char)c));
        if (ext != ".tdf") continue;
        Campaign c;
        if (loadCampaign(vfs, p, c)) camps.push_back(std::move(c));
    }
    std::stable_sort(camps.begin(), camps.end(), [](const Campaign& a, const Campaign& b) { return a.id < b.id; });
    return camps;
}

std::optional<CampaignChapter> campaignChapter(const Campaign& campaign, const std::string& stem) {
    if (stem.empty()) return {};
    for (size_t i=0;i<campaign.missions.size();++i) {
        const auto& mission=campaign.missions[i];
        if (mission.stem!=stem) continue;
        CampaignChapter chapter;
        chapter.index=int(i);
        chapter.title="CHAPTER "+std::to_string(i+1);
        if (i+1<campaign.missions.size()) chapter.nextStem=campaign.missions[i+1].stem;
        return chapter;
    }
    return {};
}

std::string forceMissionOutcome(const std::string& ota, bool win, int seconds) {
    // The scenario keys a forced outcome replaces (MissionScript::parseConditions):
    // every victory rule for a win, the death timer for a loss. A replaced key is
    // renamed, so the parser no longer knows it and the rest of the file is as it was.
    static const char* const kVictory[] = {"killenemycommander", "destroyallunits", "killallmobileunits",
        "buildunittype", "captureunittype", "killalloftype", "killunittype", "moveunittoradius",
        "unittypepassesx", "unittypepassesz", "victorytimerrunsout"};
    static const char* const kDefeat[] = {"deathtimerrunsout"};
    std::string low = ota;
    for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
    // The rule goes first in [GlobalHeader]'s block.
    const size_t header = low.find("[globalheader]");
    const size_t open = header == std::string::npos ? std::string::npos : low.find('{', header);
    if (open == std::string::npos) return ota;
    const std::string rule = std::string(win ? "VictoryTimerRunsOut" : "DeathTimerRunsOut") + "=" +
                             std::to_string(seconds) + ";";
    auto listed = [&](const std::string& key) {
        if (win) { for (const char* k : kVictory) if (key == k) return true; }
        else { for (const char* k : kDefeat) if (key == k) return true; }
        return false;
    };
    std::string out;
    out.reserve(ota.size() + 64);
    size_t i = 0;
    while (i < ota.size()) {
        if (i == open + 1) out += "\n\t" + rule;
        // A key is the first word of a statement (after blanks, '{' or ';').
        if ((i == 0 || std::strchr(" \t\r\n{;", ota[i - 1])) && std::isalpha(static_cast<unsigned char>(ota[i]))) {
            size_t end = i;
            while (end < ota.size() && (std::isalnum(static_cast<unsigned char>(ota[end])) || ota[end] == '_')) ++end;
            size_t eq = end;
            while (eq < ota.size() && (ota[eq] == ' ' || ota[eq] == '\t')) ++eq;
            if (eq < ota.size() && ota[eq] == '=' && listed(low.substr(i, end - i))) {
                out += "Forced";   // "ForcedMoveUnitToRadius=...": no rule has that name
                out.append(ota, i, end - i);
                i = end;
                continue;
            }
        }
        out.push_back(ota[i++]);
    }
    if (open + 1 >= ota.size()) out += "\n\t" + rule;   // a file that ends at the brace
    return out;
}

std::unique_ptr<hpi::Vfs> forcedOutcomeMission(const hpi::Vfs& base, const std::string& spec) {
    int seconds = 0;
    bool win = true;
    if (const char* w = devEnv("TA_FORCE_WIN"); w && std::atoi(w) > 0) seconds = std::atoi(w);
    else if (const char* l = devEnv("TA_FORCE_LOSE"); l && std::atoi(l) > 0) { seconds = std::atoi(l); win = false; }
    if (seconds <= 0 || spec.empty()) return nullptr;
    // Where setupMission reads it: maps/<file>.ota.
    std::string file = spec.substr(0, spec.rfind(':'));
    if (vpath::extension(file) == ".ota") file.resize(file.size() - 4);
    const std::string path = "maps/" + file + ".ota";
    const auto bytes = base.tryRead(path);
    if (!bytes) return nullptr;
    const std::string forced = forceMissionOutcome(std::string(bytes->begin(), bytes->end()), win, seconds);
    auto files = std::make_shared<hpi::Vfs::Files>();
    (*files)[hpi::MountSet::key(path)] = std::vector<uint8_t>(forced.begin(), forced.end());
    auto view = std::make_unique<hpi::Vfs>(&base);
    view->setModFiles(std::move(files));
    std::fprintf(stderr, "mission %s: TA_FORCE_%s=%d -- %s\n", spec.c_str(), win ? "WIN" : "LOSE", seconds,
                 win ? "VictoryTimerRunsOut is its only victory rule" : "DeathTimerRunsOut added");
    return view;
}

}  // namespace ta
