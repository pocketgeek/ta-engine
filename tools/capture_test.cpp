// TotalA.exe's CAPTURE (resolver 0x43f0e0 action 13 -> Capture 0x404270;
// sim/retailcapture.h, World::capture, World::tickReclaimUnit's capture legs).
//
// Checked: the length formula (base from the target's energy and metal cost,
// capped at 1800 ticks; a damaged target quicker; a veteran slower). A
// Commander told to capture an enemy Peewee walks to it, works for that many
// ticks and the Peewee is then its player's. Refused: a unit of its own
// player (the order is not taken), a target with cancapture ("That unit
// cannot be captured") and an unfinished one ("cloud of vapor"). A moving
// target holds the work.
//
//   capture_test <retail-install-dir>
#include "hpi/hpi.h"
#include "net/lockstep.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace ta::sim;

namespace {
constexpr float kTick=1.f/30;
int failures=0;
void check(bool ok,const std::string& what) {
    std::printf("[%s] %s\n",ok?"PASS":"FAIL",what.c_str());
    if (!ok) ++failures;
}
void setup(World& w,const TypeRegistry& registry) {
    w.setSerialThreads(true);
    w.setPlayerCount(2);
    w.setTerrain(std::vector<uint8_t>(256*256,60),256,256,20);
    w.buildNavClasses(registry);
    w.setStartResources(0,1e6f,1e6f);w.setStartResources(1,1e6f,1e6f);
}
void capture(World& w,const TypeRegistry& registry,int unit,int target) {
    ta::net::Command c;c.kind=ta::net::Cmd::Capture;c.player=0;c.unitId=unit;c.targetId=target;
    applyCommand(w,registry,c);
}
bool capturing(const World& w,int id) {
    const Unit* u=w.unit(id);
    return u && !u->orders.empty() && u->orders.front().capture;
}
}  // namespace

int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=ta::hpi::mountRetailRoot(argv[1]);
    TypeRegistry registry;setupRegistry(registry,vfs);
    const UnitType* com=registry.find("armcom");
    const UnitType* pw=registry.find("armpw");
    const UnitType* core=registry.find("corcom");
    if (!com || !pw || !core) { std::printf("FAIL missing types\n");return 1; }

    // The formula.
    {
        const int32_t base=retailCaptureTicks(1000.f,100.f,500,500,0);
        // 150 + 1000 x 0.015 + 100 x 30/140 = 150 + 15 + 21.4 -> 186.
        check(base==186,"length: 150 + 0.015 x energy + 30/140 x metal ("+std::to_string(base)+")");
        check(retailCaptureTicks(1e6f,1e6f,1,1,0)==1800,"length: capped at 1800 ticks");
        check(retailCaptureTicks(1000.f,100.f,0,500,0)==93,"length: a target at no hit points takes half");
        check(retailCaptureTicks(1000.f,100.f,500,500,5)==204,"length: five kills of the target make it a tenth longer");
    }

    // A Commander captures an enemy Peewee.
    {
        World w;setup(w,registry);
        const int c=w.spawn(com,1500,1500,0.f,0);
        const int p=w.spawn(pw,1700,1500,0.f,1);
        w.unit(c)->fireState=0;w.unit(p)->fireState=0;
        for (int t=0;t<5;++t) w.tick(kTick);
        const int32_t expect=retailCaptureTicks(pw->buildCostEnergy,pw->buildCostMetal,
                                                w.unit(p)->hp.floorInt(),pw->maxHp,0);
        capture(w,registry,c,p);
        check(capturing(w,c),"Cmd::Capture gives the Commander a capture leg");
        int workStart=-1,done=-1;
        for (int t=0;t<3000 && done<0;++t) {
            w.tick(kTick);
            const Unit* u=w.unit(c);
            if (workStart<0 && capturing(w,c) && u->orders.front().reclaimCountdown>0) workStart=t;
            if (w.unit(p) && w.unit(p)->player==0) done=t;
        }
        std::printf("  length %d, work from %d, captured at %d\n",expect,workStart,done);
        check(done>=0,"the Peewee changes to the Commander's player");
        check(workStart>=0 && done>=0 && std::abs((done-workStart)-expect)<=6,
              "after about the formula's length of work");
        check(!capturing(w,c),"the capture leg ends");
    }

    // Refusals.
    {
        World w;setup(w,registry);
        const int c=w.spawn(com,1500,1500,0.f,0);
        const int own=w.spawn(pw,1600,1500,0.f,0);
        const int enemyCom=w.spawn(core,1700,1700,0.f,1);
        w.unit(c)->fireState=0;w.unit(enemyCom)->fireState=0;
        capture(w,registry,c,own);
        check(!capturing(w,c),"a unit of its own player is not taken");
        capture(w,registry,c,enemyCom);
        for (int t=0;t<5;++t) w.tick(kTick);
        check(!capturing(w,c) && w.unit(enemyCom)->player==1,"a cancapture target refuses (\"That unit cannot be captured\")");
        const int site=w.spawn(pw,1400,1700,0.f,1);
        w.unit(site)->underConstruction=true;
        capture(w,registry,c,site);
        for (int t=0;t<5;++t) w.tick(kTick);
        check(!capturing(w,c) && w.unit(site)->player==1,"an unfinished target refuses (\"cloud of vapor\")");
    }

    // A moving target holds the work.
    {
        World w;setup(w,registry);
        const int c=w.spawn(com,1500,1500,0.f,0);
        const int p=w.spawn(pw,1650,1500,0.f,1);
        w.unit(c)->fireState=0;w.unit(p)->fireState=0;
        capture(w,registry,c,p);
        int32_t before=-1;
        for (int t=0;t<600 && before<0;++t) {
            w.tick(kTick);
            if (capturing(w,c) && w.unit(c)->orders.front().reclaimCountdown>20) before=w.unit(c)->orders.front().reclaimCountdown;
        }
        w.order(p,1650,2400,false);
        for (int t=0;t<20;++t) w.tick(kTick);
        const int32_t a=capturing(w,c) ? w.unit(c)->orders.front().reclaimCountdown : -1;
        for (int t=0;t<20;++t) w.tick(kTick);
        const int32_t b=capturing(w,c) ? w.unit(c)->orders.front().reclaimCountdown : -1;
        std::printf("  progress %d, moving %d -> %d\n",before,a,b);
        check(before>0 && a>=0 && a==b && w.unit(p)->player==1,"while the target moves the work waits");
    }

    std::printf("capture: %d failures\n",failures);
    return failures?1:0;
}
