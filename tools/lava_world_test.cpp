// lava_world_test: a lava world's sea is blocked (World::setLavaWorld).
//
// TotalA.exe 0x4833b0's last pass (0x48359a..0x4835fe): on a map whose .ota says
// lavaworld, every cell whose lowest corner is at or under the sea level and that
// holds no feature becomes 0xfffd, which the terrain grade 0x47de60 blocks for every
// movement class and the building test 0x47d570 refuses (docs/retail-pathfinding.md
// 1.7). On a synthetic map split by a channel under the sea level: without the flag a
// ship floats in the channel, a hovercraft crosses it and a floating building goes
// down on it; with it none does, the land is as it was, and the hovercraft sent to the
// far side stays on its own. And on either map no building goes down on the other
// boundary cells: the last two columns and the rows projected off the top or past the
// playable height (steps 2 to 4).
#include "sim/footprint.h"
#include "sim/sim.h"
#include <cstdio>
#include <vector>
using namespace ta;

namespace {
int failures=0;
void check(bool ok,const char* label) {
    std::printf("%s %s\n",ok?"PASS":"FAIL",label);failures+=!ok;
}
constexpr int kCells=96,kSea=30,kChannelFrom=40,kChannelTo=56;   // the channel: columns 40..55

sim::UnitType mover(const char* id,sim::UnitType::Domain domain) {
    sim::UnitType t{};t.id=t.name=id;t.canMove=true;t.maxHp=100;t.footX=t.footZ=2;t.sight=4096;
    t.maxVel=sim::Fixed::raw(117964);t.accel=t.brake=sim::Fixed::fromInt(10);
    t.turnRate=t.turnInPlaceRate=2500;t.halfCellTicks=3;t.buildTime=1;t.domain=domain;
    if(domain==sim::UnitType::Domain::Water) {t.floater=true;t.minWaterDepth=4;t.maxWaterDepth=255;}
    if(domain==sim::UnitType::Domain::Hover) {t.maxWaterDepth=255;}
    if(domain==sim::UnitType::Domain::Ground) {t.maxWaterDepth=12;}
    return t;
}
sim::UnitType building(const char* id,const char* yard) {
    sim::UnitType t{};t.id=t.name=id;t.maxHp=100;t.footX=t.footZ=2;t.yardMap=yard;t.buildTime=1;
    t.maxVel=sim::Fixed();   // a structure
    return t;
}
void setup(sim::World& w,bool lava) {
    w.setSerialThreads(true);w.setPathService(true);
    w.setPathfindingMode(sim::PathfindingMode::Retail);
    std::vector<uint8_t> heights(size_t(kCells)*kCells,100);
    for(int z=0;z<kCells;++z)for(int x=kChannelFrom;x<kChannelTo;++x)heights[size_t(z)*kCells+x]=10;
    w.setTerrain(heights,kCells,kCells,kSea);
    w.setLavaWorld(lava);
    w.setPlayerCount(2);
    w.setMapPlacementFeatures(std::vector<uint16_t>(size_t(kCells)*kCells,0xffff),{});
}
}

int main() {
    const auto ship=mover("ship",sim::UnitType::Domain::Water);
    const auto hover=mover("hover",sim::UnitType::Domain::Hover);
    const auto walker=mover("walker",sim::UnitType::Domain::Ground);
    const auto dock=building("dock","wwww"),hut=building("hut","oooo");
    const int mid=(kChannelFrom+kChannelTo)/2,row=kCells/2;
    const float midPx=float(mid*16+16),rowPx=float(row*16+16);
    for(const bool lava:{false,true}) {
        sim::World w;setup(w,lava);
        std::printf("-- %s\n",lava?"lavaworld":"an ordinary sea");
        const auto& cells=w.mapPlacementCells();
        int blocked=0,blockedLand=0;
        for(int z=8;z<kCells-16;++z)for(int x=0;x<kCells-2;++x) {
            const bool marked=cells[size_t(z)*kCells+x].feature==0xfffd;
            // A cell's lowest corner is under the sea from column 39 (its +x corner) to 55.
            const bool sea=x>=kChannelFrom-1 && x<kChannelTo;
            blocked+=marked && sea;blockedLand+=marked && !sea;
        }
        const int seaCells=(kCells-24)*(kChannelTo-kChannelFrom+1);
        check(blocked==(lava?seaCells:0),lava?"every cell with a corner at or under the sea level is 0xfffd":"no sea cell is marked");
        check(blockedLand==0,"no cell above the sea is marked");
        check(w.mobilePlacement(ship,0,mid,row,false)==!lava,lava?"a ship does not float on lava":"a ship floats in the channel");
        check(w.mobilePlacement(hover,0,mid,row,false)==!lava,lava?"a hovercraft does not stand on lava":"a hovercraft stands on the channel");
        check(!w.mobilePlacement(walker,0,mid,row,false),"a walker does not stand in the deep channel");
        check(w.mobilePlacement(walker,0,10,row,false) && w.mobilePlacement(hover,0,70,row,false),"the land takes its movers");
        check(w.canPlace(&dock,midPx,rowPx,0)==!lava,lava?"a floating building does not go down on lava":"a floating building goes down on the channel");
        check(w.canPlace(&hut,10*16+16,rowPx,0),"a land building goes down on the land");
        // The other boundary cells (0x4833b0 steps 2 to 4; flat ground at 100, so a
        // cell projects 50 px up): the last two columns, rows 0..3 (z*16 - 50 < 0) and
        // rows 91..94 (z*16 - 50 past the playable 96*16 - 128). A 2x2 hut is refused
        // with any cell on one and goes down a cell clear of them (net 427).
        const auto hutAt=[&](int cx,int cz){return w.canPlace(&hut,float(cx*16+16),float(cz*16+16),0);};
        check(!hutAt(10,91) && hutAt(10,89),"no building in the hidden bottom rows, one just above them");
        check(!hutAt(93,row) && hutAt(91,row),"no building on the last two columns, one just inside them");
        check(!hutAt(10,3) && hutAt(10,4),"no building on the rows that project above the top");
        // A hovercraft on the west land, sent to the east land.
        const int id=w.spawn(&hover,10*16+16,rowPx,{},0);
        w.order(id,float(70*16+16),rowPx,false);
        int furthest=0;
        for(int tick=0;tick<900;++tick) {w.tick(1.f/30);furthest=std::max(furthest,w.unit(id)->x.floorInt()/16);}
        std::printf("  the hovercraft got to column %d\n",furthest);
        check(lava?furthest<kChannelFrom-1:furthest>=kChannelTo,lava?"the hovercraft stays on its side of the lava":"the hovercraft crosses the channel");
    }
    if(failures) {std::printf("%d failure(s)\n",failures);return 1;}
    std::printf("lava world: all passed\n");
    return 0;
}
