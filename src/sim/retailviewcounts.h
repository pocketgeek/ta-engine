#pragma once

#include "sim/retailexploration.h"
#include <array>
#include <cmath>
#include <cstdlib>

namespace ta::sim {

// Moves a counted footprint to `to` (the same sight distance, so the same
// mask) on one count plane, visiting only the cells whose coverage changes:
// -1 where only `from` covers, +1 where only `to` does. The plane ends exactly
// as after removing `from` and adding `to` (counts are sums; the visit order
// differs, which a sum cannot see).
template<class HeightAt,class Visit>
void retailSightMove(const RetailSightTables& set,const RetailSightFootprint& from,const RetailSightFootprint& to,
        int width,int height,HeightAt& heightAt,Visit& visit) {
    const RetailVisMask& m=retailSightMask(set,from);
    const int fx=from.x-m.xoff,fz=from.z-m.yoff,tx=to.x-m.xoff,tz=to.z-m.yoff;
    const int x0=std::max(0,std::min(fx,tx)),x1=std::min(width-1,std::max(fx,tx)+m.width-1);
    const int z0=std::max(0,std::min(fz,tz)),z1=std::min(height-1,std::max(fz,tz)+m.height-1);
    (void)heightAt;
    for (int z=z0;z<=z1;++z)
        for (int x=x0;x<=x1;++x) {
            const bool was=m.at(x-fx,z-fz),now=m.at(x-tx,z-tz);
            if (was!=now) visit(x,z,now ? 1 : -1,uint16_t(0));
        }
}

// retailUpdateSight for the current-view counts: the same trigger and cached
// footprint, but a counted footprint whose new centre is in the map moves by
// retailSightMove instead of a full removal and re-add.
//
// True sight has no mask to difference: which cells a footprint counts, and how
// often (once per ray that reaches the cell), follows the terrain between the
// eye and the cell. A counted footprint that re-stamps within kTrueMoveStep
// cells of where it stood (a unit crossing into the next cell, or only its eye
// height changing) still walks both ray sets, the old to remove and the new to
// add, but into a small window of net counts, and only the cells whose net is
// not zero are written to the planes -- one visit each with the whole delta,
// where the removal and the re-add wrote every plane once per ray per cell,
// twice. The planes end exactly as after the removal and the re-add (counts are
// sums). Anything else (a first stamp, a centre off the plane, no ray table, a
// longer jump, a reach past the window) takes retailUpdateSight as before.
template<class HeightAt,class Visit>
void retailUpdateSightCounts(const RetailSightTables& set,RetailSightFootprint& sight,Fixed x,Fixed y,Fixed z,
        uint8_t sea,int width,int height,uint8_t player,HeightAt heightAt,Visit visit) {
    if (sight.trueLos) {
        constexpr int kTrueMoveReach=32,kTrueMoveStep=2,kTrueMoveSide=2*kTrueMoveReach+1+kTrueMoveStep;
        int cx,cz,eye;
        retailTrueSightEye(x,y,z,sea,sight.sightHeight,cx,cz,eye);
        // 0x48261f..0x48262e, as retailUpdateSight: the same cell and the eye within 5 keep the stamp.
        if (cx==sight.x && cz==sight.z && std::abs(sight.eyeHeight-eye)<=5) return;
        const int reach=retailSightRadius(set,sight);   // every ray cell lies within it of the centre
        const int stepX=std::abs(cx-int(sight.x)),stepZ=std::abs(cz-int(sight.z));
        if (!sight.active || uint32_t(cx)>=uint32_t(width) || uint32_t(cz)>=uint32_t(height) ||
            uint32_t(sight.x)>=uint32_t(width) || uint32_t(sight.z)>=uint32_t(height) ||
            !retailLosTable(set,sight) || reach>kTrueMoveReach || stepX>kTrueMoveStep || stepZ>kTrueMoveStep) {
            retailUpdateSight(set,sight,x,y,z,sea,false,width,height,player,heightAt,visit);
            return;
        }
        // The window holds both footprints' squares; only its used extent is cleared.
        const int x0=std::min(cx,int(sight.x))-reach,z0=std::min(cz,int(sight.z))-reach;
        const int w=2*reach+1+stepX,h=2*reach+1+stepZ;
        std::array<int16_t,size_t(kTrueMoveSide)*kTrueMoveSide> net;
        std::fill_n(net.begin(),size_t(w)*h,int16_t(0));
        retailTrueSightCells(set,sight,width,height,heightAt,[&](int vx,int vz) { --net[size_t(vz-z0)*w+(vx-x0)]; });
        sight.x=int16_t(cx);sight.z=int16_t(cz);sight.eyeHeight=int16_t(eye);
        retailTrueSightCells(set,sight,width,height,heightAt,[&](int vx,int vz) { ++net[size_t(vz-z0)*w+(vx-x0)]; });
        for (int j=0;j<h;++j)
            for (int i=0;i<w;++i)
                if (const int delta=net[size_t(j)*w+i]) visit(x0+i,z0+j,delta,uint16_t(0));
        return;   // still active, on its new centre
    }
    int cx,cz;retailSightCentre(x,y,z,cx,cz);
    const int eye=std::max(y.floorInt(),int(sea)+1)+sight.sightHeight;
    if (cx==sight.x && cz==sight.z) return;
    if (!sight.active || uint32_t(cx)>=uint32_t(width) || uint32_t(cz)>=uint32_t(height)) {
        retailUpdateSight(set,sight,x,y,z,sea,false,width,height,player,heightAt,visit);
        return;
    }
    RetailSightFootprint next=sight;
    next.x=int16_t(cx);next.z=int16_t(cz);next.eyeHeight=int16_t(eye);
    retailSightMove(set,sight,next,width,height,heightAt,visit);
    sight=next;
}

} // namespace ta::sim
