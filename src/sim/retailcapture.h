#pragma once
// TotalA.exe's CAPTURE mission (Capture, 0x404270; mission table row 0x4fc8a6),
// the arithmetic of its stages 0 and 1. The mission itself runs in
// World::tickReclaimUnit (Order::capture), as it shares RECLAIMUNIT's skeleton.
#include <cmath>
#include <cstdint>

namespace ta::sim {

// Stage 0 (0x404342..0x404407): the capture's length in ticks, mission +0x3a.
//   base = int(energy x 30 x 0.0005 - metal x 30 x -0.0071428571 - -150)
//          (buildcostenergy +0x186, buildcostmetal +0x18a; x87, truncated by
//          _ftol 0x4e43a0), no more than 1800 (0x708);
//   x (hp + maxdamage), unsigned / (2 x maxdamage): a damaged target is quicker
//          (hp the target's +0x108 word, maxdamage type +0x1fa);
//   x (kills / 5 + 10) x 10 / 100: each five kills of the TARGET (+0xb8)
//          a tenth longer.
// The work stage adds 2 to the progress (+0x36) every 2 ticks, so this is the
// number of ticks of work.
inline int32_t retailCaptureTicks(float energy, float metal, int32_t hp, int32_t maxDamage, uint16_t kills) {
    const double e = double(energy) * 30.0 * double(0.0005f);
    const double m = double(metal) * 30.0 * double(-0.0071428571827709675f);
    int32_t t = int32_t(e - m - double(-150.0f));
    if (t >= 0x708) t = 0x708;
    if (maxDamage <= 0) return t;
    t = int32_t(uint32_t(int32_t(uint32_t(hp + maxDamage) * uint32_t(t))) / (uint32_t(maxDamage) * 2u));
    const int32_t k = int32_t(kills) / 5 + 10;
    return int32_t(int64_t(int32_t(uint32_t(k) * uint32_t(t) * 10u)) / 100);
}

// Stage 1 (0x404440..0x404518): in reach when the whole-pixel distance between
// the two (the high word of int(hypot(dz, dx)) of the 16.16 deltas) less 8 x
// each one's footprint diagonal (unit +0x7e / +0x80, each truncated) is at most
// the capturer's builddistance (type +0x212). sqrt is correctly rounded, so
// sqrt(a*a + b*b) stands in for the CRT's hypot (detmath.h).
inline bool retailCaptureInReach(int32_t dx, int32_t dz, int capFootX, int capFootZ, int tgtFootX, int tgtFootZ,
                                 uint16_t buildDistance) {
    const int32_t whole = int32_t(std::sqrt(double(dz) * double(dz) + double(dx) * double(dx)));
    int32_t d = int16_t(uint32_t(whole) >> 16);
    d -= int32_t(std::sqrt(double(capFootX) * capFootX + double(capFootZ) * capFootZ) * 8.0);
    d += int32_t(std::sqrt(double(tgtFootX) * tgtFootX + double(tgtFootZ) * tgtFootZ) * -8.0);
    return d <= int32_t(buildDistance);
}

}  // namespace ta::sim
