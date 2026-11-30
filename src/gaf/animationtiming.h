#pragma once
#include "gaf/gaf.h"
#include "hpi/hpi.h"
#include <stdexcept>

namespace ta::gaf {
// The per-frame delays of sequence `name` in anims/<name>.gaf; empty when there is none.
inline std::vector<uint16_t> animationTiming(const hpi::Vfs& vfs, const std::string& name) {
    if (name.empty()) return {};
    const auto path = "anims/" + name + ".gaf";
    if (const auto bytes = vfs.tryRead(path)) try {
        for (const auto& sequence : load(*bytes, Palette{}, -1, path))
            if (hpi::MountSet::key(sequence.name) == name && !sequence.frames.empty()) {
                std::vector<uint16_t> result;
                for (const auto& frame : sequence.frames) result.push_back(frame.retailDelayTicks);
                return result;
            }
    } catch (const std::exception&) {}
    return {};
}
} // namespace ta::gaf
