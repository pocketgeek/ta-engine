// unit_facing_test: a Legion ground unit faces the way it moves (user,
// 2026-12-07: "mobile units aren't pointing in the direction they are going";
// "if they are driving straight they seem to be pointed a few degrees off").
//  * Ordered back the way it came, a body drops to its facing cap and turns
//    rather than carrying its speed into the new way (LegionNavigator::drive):
//    16 Bulldogs backed up ~1 px/tick for 45-68 ticks, facing the old way.
//  * Driving straight, the body shows its averaged way inside the course's
//    5.6 deg dead band (faceMotion): a vehicle column drove 4-5 deg off on 99%
//    of its moving ticks (Retail's under 1 deg).
// 16 of each of four types in a 4x4 block on a flat map, Legion: a long move
// (straight), and a move reversed at tick 200. Moving ticks (a step over 0.4 px)
// may run at most 2% over 90 deg from the heading on the reversal, and the mean
// heading error on the straight run, counting ticks under 45 deg, must stay
// under 1.5 deg.
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>
using namespace ta::sim;
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=ta::hpi::mountRetailRoot(argv[1]);
    TypeRegistry reg;setupRegistry(reg,vfs);
    int failures=0;
    for (const char* name:{"armflash","armstump","armbull","armcv"}) {
        const UnitType* T=reg.find(name);
        if (!T) {std::fprintf(stderr,"FAIL: %s missing\n",name);return 1;}
        for (bool reverse:{false,true}) {
            World w;w.setPathfindingMode(PathfindingMode::Legion);
            const int N=160;w.setTerrain(std::vector<uint8_t>(N*N,100),N,N,20);
            w.setMapPlacementFeatures(std::vector<uint16_t>(N*N,0xffff),{});
            w.buildNavClasses(reg);w.setPathService(true);
            std::vector<int> ids;
            for (int i=0;i<16;++i) ids.push_back(w.spawn(T,400+float(i%4)*48,1100+float(i/4)*48,std::nullopt,0));
            for (int i=0;i<30;++i) w.tick(1.f/30);
            for (int id:ids) w.order(id,reverse ? 1800.f : 2100.f,reverse ? 1100.f : 1250.f,false);
            std::map<int,std::pair<int,int>> last;
            long moving=0,backward=0,small=0;double sum=0;
            for (int t=0;t<1500;++t) {
                if (reverse && t==200) for (int id:ids) w.order(id,300,1300,false);
                w.tick(1.f/30);
                for (int id:ids) {
                    const Unit* u=w.unit(id);
                    const int x=u->x.v,z=u->z.v;
                    if (last.count(id)) {
                        const double dx=(x-last[id].first)/65536.0,dz=(z-last[id].second)/65536.0;
                        if (std::hypot(dx,dz)>0.4) {
                            ++moving;
                            const double diff=std::fabs(std::remainder(std::atan2(dx,dz)-u->heading.v*6.283185307/65536.0,6.283185307))*57.2958;
                            if (diff>90) ++backward;
                            if (diff<45) {sum+=diff;++small;}
                        }
                    }
                    last[id]={x,z};
                }
            }
            const double back=100.0*backward/std::max(1L,moving),mean=sum/std::max(1L,small);
            std::printf("%-9s %-8s moving ticks %6ld, over 90 deg %4.1f%%, mean error %.2f deg\n",name,reverse ? "reversed" : "straight",moving,back,mean);
            if (reverse && back>2.0) {++failures;std::fprintf(stderr,"FAIL: %s backs up against its facing (%.1f%%)\n",name,back);}
            if (!reverse && mean>1.5) {++failures;std::fprintf(stderr,"FAIL: %s drives %.2f deg off its way\n",name,mean);}
        }
    }
    std::printf("%s\n",failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
