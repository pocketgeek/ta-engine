// blocked_build_test: a builder whose build site, or its way to it, is held by
// idle units of the player or an ally gets them out of the way and builds (an engine
// deviation, user-requested: TotalA.exe's MobileBuild only waits out bodies
// on a site and ends the order on a failed approach; World::clearWay,
// clearBuildWay, clearBuildSite). Both pathfinding modes, a revealed map:
//   1. three idle Peewees plug the only gap in a wall, between the builder and the site;
//   2. the builder is ringed by idle Peewees;
//   3. a Peewee stands on the site and two rings of them round it;
//   4. a Peewee guarding the builder stands on the site beside it;
//   5. an own Peewee walking to a far goal passes through the gap;
//   6. an ally's idle Peewee stands on the site;
//   7. an ally's idle Peewees plug the gap;
//   9. an own Peewee walking the other way meets the builder head on in a corridor.
// An enemy's idle Peewee on the site is never moved (8: the build waits), and
// enemy Peewees plugging the gap make the builder give the job up after 15 s
// and build its next one (10: World::watchHeldUnits, net 429).
// Each must build within 2400 ticks, and an idle bystander beside the way
// (not on it) is never sent anywhere.
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
using namespace ta;

namespace {
struct Rect {int x,z,w,h;};
void walls(sim::World& w,int W,int H,const std::vector<Rect>& rects) {
    std::vector<uint16_t> cells(size_t(W)*H,0xffff);
    for (const auto& r:rects) {
        w.blockCells(r.x,r.z,r.w,r.h,true);
        for (int z=r.z;z<r.z+r.h;++z) for (int x=r.x;x<r.x+r.w;++x) cells[size_t(z)*W+x]=0;
    }
    w.setMapPlacementFeatures(cells,{{"wall",1,1,true,true,false,0}});
}
}

int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=hpi::mountRetailRoot(argv[1]);
    sim::TypeRegistry reg;sim::setupRegistry(reg,vfs);
    const auto* con=reg.find("armck");const auto* pw=reg.find("armpw");
    if (!con || !pw) {std::fprintf(stderr,"FAIL: armck / armpw missing\n");return 1;}
    sim::UnitType site;site.id="test_site";site.maxVel=sim::Fixed();site.footX=4;site.footZ=4;
    site.maxHp=100;site.buildTime=20;site.buildCostMetal=1;
    constexpr int N=96;
    int failures=0;
    // `next`: a second build queued behind the first, on the builder's side (10: the first is given up).
    auto run=[&](const char* name,bool legion,float sx,float sz,
                 const std::function<void(sim::World&,int)>& setup,bool expectBuilt=true,bool next=false) {
        sim::World w;w.setPathService(true);
        if (legion) w.setPathfindingMode(sim::PathfindingMode::Legion);
        w.setPlayerCount(3);w.setTeam(0,0);w.setTeam(1,0);w.setTeam(2,1);   // 1 an ally, 2 an enemy
        w.setTerrain(std::vector<uint8_t>(N*N,100),N,N,20);w.setStartResources(0,100000,100000);
        const int bid=w.spawn(con,400,768,std::nullopt,0);
        setup(w,bid);
        // A bystander beside the way, never on it.
        const int bystander=w.spawn(pw,400,1100,std::nullopt,0);
        w.buildNavClasses(reg);
        w.updateNavigationExploration();
        auto& known=w.editNavigationExploration();std::fill(known.begin(),known.end(),0xffff);
        for (int i=0;i<30;++i) w.tick(1.f/30);
        w.queueBuild(bid,&site,sx,sz,false);
        if (next) w.queueBuild(bid,&site,240,1300,true);
        int built=-1,second=-1;bool bystanderSent=false;
        for (int t=0;t<2400 && (next ? second<0 : built<0);++t) {
            w.tick(1.f/30);
            bystanderSent|=!w.unit(bystander)->orders.empty();
            for (const auto& u:w.units()) if (u.type==&site && u.alive()) {
                if (u.x.floorInt()<600 && next) second=t; else built=t;
            }
        }
        std::printf("%-7s %-36s built=%d%s hash=%016llx\n",legion ? "legion" : "retail",name,built,
                    next ? (" next=" + std::to_string(second)).c_str() : "",(unsigned long long)w.stateHash());
        if (next && second<0) {
            ++failures;std::fprintf(stderr,"FAIL: %s (%s): the builder never gave the job up for its next one\n",
                                    name,legion ? "legion" : "retail");
        }
        if ((built>=0)!=expectBuilt) {
            ++failures;std::fprintf(stderr,"FAIL: %s (%s): %s\n",name,legion ? "legion" : "retail",
                                    expectBuilt ? "never built" : "built over an enemy unit");
        }
        if (bystanderSent) {++failures;std::fprintf(stderr,"FAIL: %s (%s): a bystander was moved\n",name,legion ? "legion" : "retail");}
    };
    const std::vector<Rect> gapWall{{40,0,2,47},{40,50,2,N-50}};
    const std::vector<Rect> corridor{{30,0,18,47},{30,50,18,N-50}};
    for (bool legion:{false,true}) {
        run("1 idle units plug the gap",legion,1100,768,[&](sim::World& w,int) {
            walls(w,N,N,gapWall);
            for (int i=-1;i<=1;++i) w.spawn(pw,40*16+16+i*32,48*16+8,std::nullopt,0);
        });
        run("2 builder ringed by idle units",legion,700,768,[&](sim::World& w,int) {
            for (int dx=-2;dx<=2;++dx) for (int dz=-2;dz<=2;++dz)
                if (std::max(std::abs(dx),std::abs(dz))==2) w.spawn(pw,400+dx*32,768+dz*32,std::nullopt,0);
        });
        run("3 site occupied, two rings round it",legion,800,768,[&](sim::World& w,int) {
            w.spawn(pw,800,768,std::nullopt,0);
            for (int dx=-4;dx<=4;++dx) for (int dz=-4;dz<=4;++dz) {
                const int r=std::max(std::abs(dx),std::abs(dz));
                if (r>=3) w.spawn(pw,800+dx*32,768+dz*32,std::nullopt,0);
            }
        });
        run("4 guard of the builder on the site",legion,470,768,[&](sim::World& w,int bid) {
            const int g=w.spawn(pw,470,768,std::nullopt,0);w.guard(g,bid,false);
        });
        run("5 own walker passes through the gap",legion,1100,768,[&](sim::World& w,int) {
            walls(w,N,N,gapWall);
            const int k=w.spawn(pw,40*16+16,48*16+8,std::nullopt,0);w.order(k,1400,1400,false);
        });
        run("6 ally's idle unit on the site",legion,800,768,[&](sim::World& w,int) {
            w.spawn(pw,800,768,std::nullopt,1);
        });
        run("7 ally's idle units plug the gap",legion,1100,768,[&](sim::World& w,int) {
            walls(w,N,N,gapWall);
            for (int i=-1;i<=1;++i) w.spawn(pw,40*16+16+i*32,48*16+8,std::nullopt,1);
        });
        run("8 enemy's idle unit on the site",legion,800,768,[&](sim::World& w,int) {
            const int e=w.spawn(pw,800,768,std::nullopt,2);
            w.unit(e)->fireState=0;w.unit(e)->moveState=0;   // it stands still and does not fight
        },false);
        // An own unit walking the other way meets the builder head on in a corridor one body wide (user
        // report 2026-12-23): under Retail its move ends where it stands, deep in the corridor, and its
        // nearest spot off the way is past the far end, beyond the side-step's 16 cells (clearBuildWay
        // looks as far as clearMoveWay, kMoveClearReach). Legion's own yields sort it out.
        run("9 own walker head on in a corridor",legion,1100,768,[&](sim::World& w,int) {
            walls(w,N,N,corridor);
            const int k=w.spawn(pw,44*16+16,48*16+8,std::nullopt,0);
            w.order(k,200,776,false);
        });
        // ...and units that never move (an enemy's, plugging the gap): the builder gives the job up
        // ("I can't reach the construction site", World::watchHeldUnits) and builds its next one.
        run("10 enemy units plug the gap",legion,1100,768,[&](sim::World& w,int) {
            walls(w,N,N,gapWall);
            for (int i=-1;i<=1;++i) {
                const int e=w.spawn(pw,40*16+16+i*32,48*16+8,std::nullopt,2);
                w.unit(e)->fireState=0;w.unit(e)->moveState=0;
            }
        },false,true);
    }
    std::printf("%s\n",failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
