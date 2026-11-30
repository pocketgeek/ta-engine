// Probe modes for the retail map-boundary, mobile-placement and AI patrol-point
// routines (sim/retailmap.h, retailplacement.h, retailaipatrol.h): each reads
// records on stdin and prints the routine's answer, for comparing against a trace.

#include "sim/retailaipatrol.h"
#include "sim/retailplacement.h"
#include "sim/retailmap.h"
#include "sim/retailrng.h"
#include "sim/sim.h"
#include "sim/matchsetup.h"
#include "hpi/hpi.h"
#include "tnt/tnt.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

using namespace ta::sim;

int main(int argc,char** argv) {
    if (argc==4 && std::strcmp(argv[1],"--map-features")==0) {
        auto vfs=ta::hpi::mountRetailRoot(argv[2]);
        const auto path=ta::hpi::findMap(vfs,argv[3]);
        const auto map=ta::tnt::Map::load(vfs.read(path),path);
        World world;
        world.setTerrain(map.heights,map.width,map.height,map.seaLevel,&map.features);
        registerMapFeatures(world,map,vfs);
        std::printf("%d %d\n",map.width,map.height);
        for (size_t i=0;i<world.mapPlacementCells().size();++i) {
            const auto& c=world.mapPlacementCells()[i];
            const auto name=c.feature<world.mapPlacementTypes().size()
                ? world.mapPlacementTypes()[c.feature].name : std::to_string(c.feature);
            std::printf("%s %u %u %u %u %u\n",name.c_str(),unsigned(c.backX),unsigned(c.backZ),
                        unsigned(c.height),unsigned(c.low),
                        unsigned(c.feature<world.mapPlacementTypes().size() &&
                                 world.mapPlacementTypes()[c.feature].clearable));
        }
        return 0;
    }
    if (argc==2 && std::strcmp(argv[1],"--map-boundary")==0) {
        int width,height,pixelHeight,sea,water;
        while (std::scanf("%d %d %d %d %d",&width,&height,&pixelHeight,&sea,&water)==5) {
            std::vector<RetailMapBoundaryCell> cells(size_t(width)*height);
            for (auto& c:cells) {
                unsigned feature,h,low;
                if (std::scanf("%u %u %u",&feature,&h,&low)!=3) return 2;
                c={uint16_t(feature),uint8_t(h),uint8_t(low)};
            }
            retailMapBoundary(width,height,pixelHeight,sea,water!=0,
                [&](int x,int z)->RetailMapBoundaryCell& {return cells.at(size_t(z)*width+x);});
            for (const auto& c:cells) std::printf("%u ",unsigned(c.feature));
            std::putchar('\n');
        }
        return 0;
    }
    if (argc==2 && (std::strcmp(argv[1],"--mobile-placement")==0 ||
                   std::strcmp(argv[1],"--mobile-placement-sparse")==0)) {
        const bool sparse=std::strcmp(argv[1],"--mobile-placement-sparse")==0;
        int x,z,fx,fz,width,height,sea,maxDepth,minDepth,slope,waterSlope;
        unsigned self,moving,count,entities;
        while (std::scanf("%d %d %d %d %d %d %d %d %d %d %d %u %u %u %u",
                &x,&z,&fx,&fz,&width,&height,&sea,&maxDepth,&minDepth,&slope,&waterSlope,
                &self,&moving,&count,&entities)==15) {
            std::vector<uint32_t> flags(count);
            for (auto& f:flags) if (std::scanf("%u",&f)!=1) return 2;
            std::vector<RetailPlacementEntity> units(entities);
            for (auto& u:units) {
                unsigned valid,live,mover,id;
                if (std::scanf("%u %u %u %u",&valid,&live,&mover,&id)!=4) return 2;
                u={valid!=0,live!=0,mover!=0,uint16_t(id)};
            }
            std::map<std::pair<int,int>,RetailPlacementCell> cells;
            unsigned cellCount=unsigned(width)*unsigned(height);
            if (sparse && std::scanf("%u",&cellCount)!=1) return 2;
            for (unsigned i=0;i<cellCount;++i) {
                int cx=int(i%unsigned(width)),cz=int(i/unsigned(width));
                if (sparse && std::scanf("%d %d",&cx,&cz)!=2) return 2;
                unsigned entity,feature,high,low,bx,bz;
                if (std::scanf("%u %u %u %u %u %u",&entity,&feature,&high,&low,&bx,&bz)!=6) return 2;
                cells[{cx,cz}]={uint16_t(entity),uint16_t(feature),uint8_t(high),uint8_t(low),uint8_t(bx),uint8_t(bz)};
            }
            const bool result=retailMobilePlacement(x,z,fx,fz,width,height,sea,maxDepth,minDepth,
                slope,waterSlope,uint16_t(self),moving!=0,count,
                [&](int cx,int cz){return cells.at({cx,cz});},
                [&](uint16_t feature){return flags.at(feature);},
                [&](uint16_t entity){return entity<units.size()?units[entity]:RetailPlacementEntity{};});
            std::printf("%u\n",unsigned(result));
        }
        return 0;
    }
    if (argc==2 && std::strcmp(argv[1],"--patrol-points")==0) {
        int x,z,radius,width,height;unsigned seed,rejections;
        while (std::scanf("%d %d %d %d %d %u %u",&x,&z,&radius,&width,&height,&seed,&rejections)==7) {
            unsigned queries=0,draws=0;
            auto points=retailAiPatrolPoints(x,z,radius,width,height,
                [&](int n){++draws;return retailRandom(seed,n);},
                [&](int32_t,int32_t){return queries++>=rejections;});
            std::printf("%u %u %u %u",unsigned(bool(points)),seed,draws,queries);
            if (points) for (auto [px,pz]:*points) std::printf(" %d %d",px,pz);
            std::putchar('\n');
        }
        return 0;
    }
    std::fprintf(stderr,"usage: retail_ai_test --map-features <install> <map> | --map-boundary | "
                        "--mobile-placement | --mobile-placement-sparse | --patrol-points  (records on stdin)\n");
    return 2;
}
