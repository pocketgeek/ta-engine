// factory_guard_door_test: builders guarding a land factory help its output from
// beside the factory, off its door lane, so the output never has to wait for them
// (an engine deviation, user-requested 2026-12-06: World::factoryHelpRing,
// guardInDoorLane). Retail's HelpBuild walks each helper to within builddistance
// of the output on the pad; three Construction Vehicles guarding a Vehicle Plant
// stood in its door, stepped aside for each Flash and walked back for the next:
// 12 Flashes took 7,000-8,800 ticks, no faster than the plant alone.
// Each case, both pathfinding modes and four starting bearings: an Arm Vehicle
// Plant with three armcv guards makes 12 Flashes, an Arm Kbot Lab with three armck
// 12 Peewees. Every output must finish well inside the plant's lone time, no guard
// may stand still in the lane in front of the door (the factory's facing, 3 cells
// plus the guard's half either side) for 300 ticks on end (one that starts in front
// of the plant may wait there behind another on its way round), and the guards may
// step aside at most a few times in all.
#include "sim/matchsetup.h"
#include "hpi/hpi.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace ta::sim;
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=ta::hpi::mountRetailRoot(argv[1]);
    TypeRegistry reg;setupRegistry(reg,vfs);
    int failures=0;
    struct Case {const char *factory,*helper,*output;int limit;};
    for (const Case c:{Case{"armvp","armcv","armflash",4200},Case{"armlab","armck","armpw",5200}}) {
        const UnitType* F=reg.find(c.factory);const UnitType* H=reg.find(c.helper);const UnitType* O=reg.find(c.output);
        if (!F || !H || !O) {std::fprintf(stderr,"FAIL: %s/%s/%s missing\n",c.factory,c.helper,c.output);return 1;}
        for (bool legion:{false,true}) for (int seed=0;seed<4;++seed) {
            World w;if (legion) w.setPathfindingMode(PathfindingMode::Legion);
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.setMapPlacementFeatures(std::vector<uint16_t>(256*256,0xffff),{});
            w.buildNavClasses(reg);w.setPathService(true);w.setStartResources(0,1e6,1e6);
            const float cx=float(112*16+F->footX%2*8),cz=float(112*16+F->footZ%2*8);
            const int fid=w.spawn(F,cx,cz,float(int16_t(F->orientation))*6.28318530718f/65536.f,0);
            std::vector<int> guards;
            for (int i=0;i<3;++i) {
                const float a=float(seed)*0.7f+float(i)*2.0944f;
                guards.push_back(w.spawn(H,cx+220*std::cos(a),cz+220*std::sin(a),std::nullopt,0));
                w.guard(guards.back(),fid,false);
            }
            w.train(fid,O,12);
            int asides=0,laneTicks=0,doneTick=-1;
            std::vector<int> still(guards.size(),0);
            std::vector<bool> aside(guards.size(),false);
            for (int t=0;t<9000 && doneTick<0;++t) {
                w.tick(1.f/30);
                                for (size_t i=0;i<guards.size();++i) {
                    const Unit* u=w.unit(guards[i]);
                    const Order* front=u->orders.empty() ? nullptr : &u->orders.front();
                    const bool a=front && !front->guard && !front->helpSite && !front->buildType &&
                        !front->repairTarget && u->orders.size()>1;
                    asides+=a && !aside[i];aside[i]=a;
                    // Every shipped land factory faces +z at heading 0, its door on that edge.
                    const int rx=u->x.floorInt()-int(cx),rz=u->z.floorInt()-int(cz);
                    still[i]=rz>0 && std::abs(rx)<48+H->footX*8 && u->speed.v==0 ? still[i]+1 : 0;
                    laneTicks=std::max(laneTicks,still[i]);
                }
                int n=0;
                for (const auto& u:w.units()) if (u.type==O && u.alive() && !u.underConstruction) ++n;
                if (n>=12) doneTick=t;
            }
            std::printf("%-6s %-6s seed%d: 12 done at %d, steps aside %d, longest stand in the door lane %d\n",
                        legion ? "legion" : "retail",c.factory,seed,doneTick,asides,laneTicks);
            if (doneTick<0 || doneTick>c.limit) {++failures;std::fprintf(stderr,"FAIL: %s %s seed%d: slow (%d)\n",c.factory,legion ? "legion" : "retail",seed,doneTick);}
            if (laneTicks>300) {++failures;std::fprintf(stderr,"FAIL: %s %s seed%d: a guard stood in the door lane for %d ticks\n",c.factory,legion ? "legion" : "retail",seed,laneTicks);}
            if (asides>8) {++failures;std::fprintf(stderr,"FAIL: %s %s seed%d: %d steps aside\n",c.factory,legion ? "legion" : "retail",seed,asides);}
        }
    }
    std::printf("%s\n",failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
