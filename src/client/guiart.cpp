#include "client/guiart.h"
#include <algorithm>
#include <cctype>

#include "client/gpuvram.h"
#include "client/artscale.h"
#include "hpi/hpi.h"
#include "sim/sides.h"

namespace ta {

std::string factionLogoSequence(std::string side) {
    const int i = sides::find(side);
    if (i < 0) return {};
    std::string name = sides::at(i).name;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::toupper(c)); });
    if (name == "ARM") return "Arm32Lt";
    if (name == "CORE") return "Core32Lt";
    return {};
}

int factionIndex(const std::string& side) { return sides::find(side); }

}  // namespace ta
