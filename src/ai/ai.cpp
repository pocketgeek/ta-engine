#include "ai/ai.h"
#include "ai/taretail.h"
#include "ai/classicprofile.h"

#include <cstdlib>
#include <climits>

#include "hpi/hpi.h"
#include "sim/detmath.h"
#include "sim/footprint.h"
#include "util/devenv.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace ta::ai {

Controller::Controller(int player, const ta::sim::TypeRegistry& registry,
                       uint32_t seed, Difficulty difficulty)
    : player_(player),
      diff_(difficulty == Difficulty::Passive ? Difficulty::Easy : difficulty),
      stayHome_(difficulty == Difficulty::Passive) {
    // Every level runs Total Annihilation's own AI (TotalA.exe port, ai/taretail.h):
    // RETAIL EASY/RETAIL/RETAIL HARD exactly; the engine's levels map onto its plans
    // (Easy -> easy, Normal -> medium, Hard/Absurd -> hard; each level's income is
    // ai::incomeMultFor's)
    // and the defensive levels never launch strike groups.
    const int d = retailLevel(diff_) ? retailDifficulty(diff_)
                : diff_ == Difficulty::Easy ? 0
                : (diff_ == Difficulty::Hard || diff_ == Difficulty::Absurd) ? 2 : 1;
    retail_ = std::make_unique<TaRetailBrain>(player, seed, registry, d);
    retail_->setSmart(!retailLevel(diff_));   // the engine's levels; RETAIL ones stay exact
    // Hard / Absurd: artillery, anti-nukes and nukes. Absurdly Defensive (Absurd's income,
    // never attacking): artillery and anti-nukes, no nukes.
    const bool strong = diff_ == Difficulty::Hard || diff_ == Difficulty::Absurd;
    retail_->setNukes(strong);
    retail_->setArtillery(strong || diff_ == Difficulty::AbsurdlyDefensive);
    retail_->setAntiNukes(strong || diff_ == Difficulty::AbsurdlyDefensive);
    retail_->setAggressive(!(diff_ == Difficulty::Defensive || diff_ == Difficulty::AbsurdlyDefensive ||
                             stayHome_));
}

void Controller::setClassicProfile(const ClassicProfileScript& script) {
    retail_->useProfile(script.text);
}

void Controller::setCampaign(bool on) {
    retail_->setCampaign(on);
}

Controller::Controller(Controller&&) noexcept = default;
Controller::~Controller() = default;

void Controller::tick(const ta::sim::World& world, uint32_t simTick, const CommandSink& sink) {
    retail_->tick(world, simTick, sink);
}

}  // namespace ta::ai
