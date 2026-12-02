// Retail's Shift range circles and area-order colours (client/orderoverlay.h).
// With --rows / --ring it prints the port's answers for tools/re/check_range_circles.py,
// which runs retail's 0x4d6530 / 0x4d5c40 under emulation on the same inputs.
#include "client/orderoverlay.h"
#include "client/rangerings.h"
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace ta::client;
static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

int main(int argc, char** argv) try {
    if (argc > 1 && std::strcmp(argv[1], "--rows") == 0) {
        std::string line;
        while (std::getline(std::cin, line)) {
            std::istringstream in(line);
            RangeCircleInput u;
            int cloaked = 0, kamikaze = 0, explode = 0, mobile = 0;
            uint32_t tick = 0;
            in >> u.minCloakDistance >> cloaked >> kamikaze >> explode >> u.explodeAoe >>
                u.kamikazeDistance >> u.sightDistance >> mobile >> tick;
            u.cloaked = cloaked; u.kamikaze = kamikaze; u.hasExplodeAs = explode; u.mobile = mobile;
            std::string out;
            for (const auto& c : retailRangeCircles(u, tick)) {
                char b[32];
                std::snprintf(b, sizeof b, "%s%d:%08x", out.empty() ? "" : " ", c.radius, c.argb);
                out += b;
            }
            std::printf("%s\n", out.c_str());
        }
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "--ring") == 0) {
        int r;
        while (std::cin >> r) {
            const int n = retailCircleSegments(r);
            std::printf("%d", n);
            for (int k = 0; k <= n && n > 0; ++k) {
                const auto o = retailCirclePoint(r, n, k);
                std::printf(" %.3f,%.3f", o.dx, o.dz);
            }
            std::printf("\n");
        }
        return 0;
    }

    // One segment per 8 world units of circumference, truncated.
    check(retailCircleSegments(0) == 0 && retailCircleSegments(1) == 0, "a ring under 8 units round draws nothing");
    check(retailCircleSegments(2) == 1 && retailCircleSegments(50) == 39, "segments = trunc(r * 2pi / 8)");
    check(retailCircleSegments(80) == 62 && retailCircleSegments(100) == 78, "the shipped mincloak radii");
    check(retailCircleSegments(-5) == 0, "a negative radius draws nothing");
    {   // Point 0 is due +z; a quarter of the way round is +x.
        const auto a = retailCirclePoint(80, 4, 0), b = retailCirclePoint(80, 4, 1);
        check(std::abs(a.dx) < 1e-3f && std::abs(a.dz - 80) < 1e-3f, "point 0 at +z");
        check(std::abs(b.dx - 80) < 1e-3f && std::abs(b.dz) < 1e-3f, "point 1 of 4 at +x");
    }
    // The kamikaze pulse: 8 -> aoe/2 over 30 ticks, held for the next 30.
    check(kamikazePulseRadius(0, 203) == 8 && kamikazePulseRadius(2, 203) == 8, "pulse floor is 8");
    check(kamikazePulseRadius(15, 203) == 50, "pulse halfway");
    check(kamikazePulseRadius(30, 203) == 101 && kamikazePulseRadius(59, 203) == 101, "pulse holds at aoe/2");
    check(kamikazePulseRadius(60, 203) == 8, "pulse restarts every 60 ticks");
    check(kamikazePulseRadius(5, 10) == 5, "a blast under 16 caps the floor at aoe/2");

    RangeCircleInput spy;
    spy.minCloakDistance = 80; spy.cloaked = true; spy.mobile = true; spy.sightDistance = 200;
    auto c = retailRangeCircles(spy, 0);
    check(c.size() == 1 && c[0].radius == 80 && c[0].argb == 0xffffffffu, "a cloaked unit: one white mincloak ring");
    spy.cloaked = false;
    check(retailRangeCircles(spy, 0).empty(), "an uncloaked unit shows no mincloak ring");
    RangeCircleInput kam;
    kam.kamikaze = true; kam.hasExplodeAs = true; kam.explodeAoe = 203; kam.kamikazeDistance = 64;
    kam.sightDistance = 100; kam.mobile = true;
    c = retailRangeCircles(kam, 30);
    check(c.size() == 2 && c[0].radius == 101 && c[1].radius == 64 && c[0].argb == 0xffff0000u &&
              c[1].argb == 0xffff0000u, "kamikaze: red pulse then red kamikazedistance");
    kam.mobile = false;
    check(retailRangeCircles(kam, 30)[1].radius == 100, "a kamikaze without a mover rings its sight distance");
    kam.hasExplodeAs = false;
    check(retailRangeCircles(kam, 30).empty(), "kamikaze without [EXPLODEAS] shows nothing");

    // Mission kinds: an empty queue is the standby; a queue of only flagless kinds is not.
    check(missionsShowRangeCircles(0, [](size_t) { return true; }), "standby shows the rings");
    check(!missionsShowRangeCircles(2, [](size_t) { return true; }), "only load/unload/area reclaim: no rings");
    check(missionsShowRangeCircles(2, [](size_t i) { return i == 0; }), "any flagged mission shows them");

    // Area-order rectangles (0x4d5180): white, yellow when the ordering unit is selected.
    check(retailAreaOrderArgb(false) == 0xffffffffu && retailAreaOrderArgb(true) == 0xffffff00u,
          "area rectangle colours");
    // Shift range rings (client/rangerings.h): only with a selection and Shift.
    check(showRangeRings(true, true) && !showRangeRings(false, true) && !showRangeRings(true, false) &&
              !showRangeRings(false, false), "rings need a selection and Shift");
    {   // The Commander: sight 290, radar and sonar 400, a 200 laser and a 240 D-gun.
        RangeRingStats com;
        com.sight = 290; com.radar = 400; com.sonar = 400; com.weaponRanges = {200, 240, 0};
        std::vector<RangeRing> rings;
        appendRangeRings(rings, com);
        check(rings.size() == 5 && rings[0].kind == RingKind::Sight && rings[1].kind == RingKind::Radar &&
                  rings[2].kind == RingKind::Sonar, "Commander: sight, radar, sonar");
        check(rings[3].kind == RingKind::Weapon && rings[3].radius == 240 && rings[3].slot == 0 &&
                  rings[4].radius == 200 && rings[4].slot == 1, "weapons longest first, an empty slot skipped");
        RangeRingStats twin;
        twin.weaponRanges = {300, 300, 300};
        rings.clear(); appendRangeRings(rings, twin);
        check(rings.size() == 1 && rings[0].radius == 300, "equal weapon ranges ring once");
        RangeRingStats off;
        off.sight = 350; off.radar = 1440; off.radarJam = 500; off.sensorsLive = false;
        rings.clear(); appendRangeRings(rings, off);
        check(rings.size() == 3 && !rings[0].faded && rings[1].faded && rings[2].faded &&
                  rings[2].kind == RingKind::RadarJam, "a switched-off radar/jammer rings faded, its sight not");
        RangeRingStats amd;
        amd.sight = 400; amd.antiMissileCover = {2000};
        rings.clear(); appendRangeRings(rings, amd);
        check(rings.size() == 2 && rings[1].kind == RingKind::AntiMissile && rings[1].radius == 2000,
              "anti-missile: its coverage, not its map-wide range");
    }
    {   // rangeRingStats: an interceptor weapon (kWInterceptor + coverage) rings its
        // coverage, as World::interceptorScan's callers; antiweapons alone does not.
        struct Wp {
            int range = 0, coverage = 0; uint32_t taFlags = 0;
            bool hasTaFlag(uint32_t bit) const { return (taFlags >> bit) & 1u; }
        };
        struct Type {
            bool radar = false, sonar = false, antiWeapons = false;
            int radarJam = 0, sonarJam = 0;
            std::vector<Wp> weapons;
        };
        struct W {
            int sightDistance(const Type&) const { return 400; }
            int radarDistance(const Type&) const { return 0; }
            int sonarDistance(const Type&) const { return 0; }
        };
        Type amd;
        amd.weapons = {Wp{32000, 2000, 1u << kRangeRingInterceptorBit}, Wp{300, 0, 0}};
        auto st = rangeRingStats(W{}, amd, 0, true);
        check(st.antiMissileCover[0] == 2000 && st.weaponRanges[0] == 0 && st.weaponRanges[1] == 300,
              "an interceptor slot rings its coverage, not its range");
        Type flagless;
        flagless.antiWeapons = true;
        flagless.weapons = {Wp{500, 2000, 0}};
        st = rangeRingStats(W{}, flagless, 0, true);
        check(st.antiMissileCover[0] == 0 && st.weaponRanges[0] == 500, "no interceptor flag: a weapon range");
        std::vector<RangeRing> rings;
        appendRangeRings(rings, rangeRingStats(W{}, amd, 0, true));
        check(rings.size() == 3 && rangeRingIsSquare(rings[1]) && !rangeRingIsSquare(rings[0]) &&
                  !rangeRingIsSquare(rings[2]), "the anti-missile coverage is the square");
    }
    {   // The coverage square (interceptorScan's +/-coverage on x and z): point 0 at
        // +z, corners exactly on the perimeter walk, closed at k = n.
        const int n = rangeSquareSegments(100);
        check(n % 8 == 0 && n >= 16 && rangeSquareSegments(1) == 16 && rangeSquareSegments(1e6f) == 720,
              "square segments: a multiple of 8, 16..720");
        float ux, uz;
        rangeSquarePoint(16, 0, ux, uz); check(ux == 0 && uz == 1, "square point 0 due +z");
        rangeSquarePoint(16, 2, ux, uz); check(ux == 1 && uz == 1, "corner +x+z");
        rangeSquarePoint(16, 4, ux, uz); check(ux == 1 && uz == 0, "+x edge middle");
        rangeSquarePoint(16, 6, ux, uz); check(ux == 1 && uz == -1, "corner +x-z");
        rangeSquarePoint(16, 10, ux, uz); check(ux == -1 && uz == -1, "corner -x-z");
        rangeSquarePoint(16, 14, ux, uz); check(ux == -1 && uz == 1, "corner -x+z");
        rangeSquarePoint(16, 16, ux, uz); check(ux == 0 && uz == 1, "closed");
        check(rangeSquareCrossesRect(0, 0, 100, 90, -10, 110, 10, 0), "a view across an edge crosses it");
        check(!rangeSquareCrossesRect(0, 0, 100, 120, 120, 200, 200, 0), "a view past the corner: culled");
        check(rangeSquareCrossesRect(0, 0, 100, 90, 90, 110, 110, 0) &&
                  !rangeRingCrossesRect(0, 0, 100, 90, 90, 110, 110, 0),
              "a view over the corner crosses the square, not the inscribed circle");
        check(!rangeSquareCrossesRect(0, 0, 100, -20, -20, 20, 20, 0), "a view wholly inside: culled");
    }
    check(rangeRingSegments(1) == 16 && rangeRingSegments(1e6f) == 720 && rangeRingSegments(120) == 125,
          "segments scale with the on-screen radius");
    check(rangeRingCrossesRect(0, 0, 100, -80, -80, 80, 80, 0), "a ring through the view crosses it");
    check(!rangeRingCrossesRect(0, 0, 100, -20, -20, 20, 20, 0), "a view wholly inside the ring: culled");
    check(!rangeRingCrossesRect(0, 0, 100, 500, 500, 600, 600, 0), "a view wholly outside: culled");
    {
        float x0 = -10, y0 = 5, x1 = 10, y1 = 5;
        check(clipRingSegment(x0, y0, x1, y1, 0, 0, 20, 20) && x0 == 0 && x1 == 10, "segment clipped to the box");
        x0 = -10; y0 = -5; x1 = -1; y1 = -5;
        check(!clipRingSegment(x0, y0, x1, y1, 0, 0, 20, 20), "segment outside the box dropped");
    }
    std::printf("range_circles: ok\n");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
