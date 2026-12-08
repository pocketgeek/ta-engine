// blocked_move_test: a ground move whose way is held by the player's or its
// allies' idle units that cannot step aside where they stand (a file of them in
// a corridor) asks them out of it and arrives (an engine deviation,
// user-requested 2026-12-07: World::clearMoveWay). TotalA.exe's Move_Ground ends
// on an empty route (0x403244), and Legion held the mover ~1,000 ticks and stood
// it down in front of the file, a way round open or not.
// Both pathfinding modes, a revealed map: a Peewee walks east through a wall
// whose only gap is a corridor 20 cells long and one body wide, filled by ten
// idle Peewees (1: no other way; 2: a way round at the wall's end). They are
// the player's own (must arrive), an ally's (must arrive) or an enemy's (never
// moved: the mover goes round where it can and must arrive, and with no way
// round its order must end, not wait for good -- Legion's longDetour). An idle
// Peewee off the way never gets an order.
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include <cmath>
#include <cstdio>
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
    const auto* pw=reg.find("armpw");
    if (!pw) {std::fprintf(stderr,"FAIL: armpw missing\n");return 1;}
    constexpr int N=96;
    int failures=0;
    for (bool legion:{false,true}) for (int round:{false,true}) for (int owner:{0,1,2}) {
        sim::World w;w.setPathService(true);
        if (legion) w.setPathfindingMode(sim::PathfindingMode::Legion);
        w.setPlayerCount(3);w.setTeam(0,0);w.setTeam(1,0);w.setTeam(2,1);   // 1 an ally, 2 an enemy
        w.setTerrain(std::vector<uint8_t>(N*N,100),N,N,20);
        walls(w,N,N,round ? std::vector<Rect>{{30,8,20,39},{30,49,20,N-49}} : std::vector<Rect>{{30,0,20,47},{30,49,20,N-49}});
        std::vector<int> plugs;
        for (int i=0;i<10;++i) {
            plugs.push_back(w.spawn(pw,30*16+16+i*32,47*16+16,std::nullopt,owner));
            if (owner==2) {w.unit(plugs.back())->fireState=0;w.unit(plugs.back())->moveState=0;}
        }
        const int bystander=w.spawn(pw,300,1150,std::nullopt,0);
        const int m=w.spawn(pw,300,768,std::nullopt,0);
        w.unit(m)->fireState=0;w.unit(bystander)->fireState=0;   // nobody shoots the enemy's file away
        w.buildNavClasses(reg);w.updateNavigationExploration();
        auto& known=w.editNavigationExploration();std::fill(known.begin(),known.end(),0xffff);
        for (int i=0;i<30;++i) w.tick(1.f/30);
        std::vector<std::pair<int,int>> at;
        for (int id:plugs) at.push_back({w.unit(id)->x.v,w.unit(id)->z.v});
        w.order(m,1200,768,false);
        int ended=-1;bool bystanderSent=false;
        for (int t=0;t<3000 && ended<0;++t) {
            w.tick(1.f/30);
            bystanderSent|=!w.unit(bystander)->orders.empty();
            if (w.unit(m)->orders.empty()) ended=t;
        }
        const auto* u=w.unit(m);
        const int left=int(std::hypot(u->x.toFloat()-1200,u->z.toFloat()-768));
        bool enemyMoved=false;
        for (size_t i=0;i<plugs.size();++i)
            if (const auto* k=w.unit(plugs[i]))
                enemyMoved|=owner==2 && (k->x.v!=at[i].first || k->z.v!=at[i].second);
            else enemyMoved|=owner==2;
        const char* who=owner==0 ? "own" : owner==1 ? "ally's" : "enemy's";
        std::printf("%-6s %-14s %-7s units: ended %d, %d px from the goal, hash %016llx\n",legion ? "legion" : "retail",
                    round ? "a way round" : "no way round",who,ended,left,(unsigned long long)w.stateHash());
        if (owner==2 && !round && ended<0) {++failures;std::fprintf(stderr,"FAIL: %s no round enemy's: waits for good\n",legion ? "legion" : "retail");}
        if ((owner<2 || round) && left>32) {++failures;std::fprintf(stderr,"FAIL: %s %s %s: never got through\n",legion ? "legion" : "retail",round ? "round" : "no round",who);}
        if (enemyMoved) {++failures;std::fprintf(stderr,"FAIL: %s %s: an enemy unit was moved\n",legion ? "legion" : "retail",round ? "round" : "no round");}
        if (bystanderSent) {++failures;std::fprintf(stderr,"FAIL: %s %s %s: a bystander was moved\n",legion ? "legion" : "retail",round ? "round" : "no round",who);}
    }
    std::printf("%s\n",failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
