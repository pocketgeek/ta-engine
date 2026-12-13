// TotalA.exe's stockpile weapons and interceptors.
//
// Stockpiles (weapon flag bit 28): the build menu's MAKENUKE button
// (0x419b00) gives a BuildWeapon mission (0x402b70) that stocks the slot one
// missile per reloadtime, paying metalpershot / energypershot five ticks at
// a time through the unit's own books (0x4011c0): stage 1's first step is
// paid at once, so a stock takes (ceil(reload/5) - 1) * 5 ticks. A shot
// needs stock (0x49e3e2), spends one (0x49e455), sets no reload and pays no
// storage (0x49e463 -> 0x49e4f2). Clicks join the last BuildWeapon mission
// on the slot and a right click takes one back (0x43b0b0).
//
// Interceptors (bits 30 / 29): the fire sweep (0x4089a0) gives an anti-nuke
// with stock the point of an enemy targetable shot whose target point is
// within its coverage (0x49d120); its vlaunch routine (0x49db70) launches a
// rocket that chases that shot (+0x56, 0x49b47a) and bursts within its
// areaofeffect of it (0x49b106..0x49b1a9), and the burst destroys every shot
// in that area (0x49a664..0x49a7ee).
//
// Checked: armsilo stocks a nuclear_missile in 5395 ticks for 180000 E and
// 2000 M, half of it by half time; two stocks in a row take 5395 each; the
// queued count follows the clicks and an unqueue removes the mission. With no
// stock an attack order fires nothing; with one it fires once, spends the
// stock, leaves storage alone and fires no more. An armamd with stock shoots
// down a nuke aimed inside its coverage (the target lives); one whose
// coverage does not hold the target point never fires (the target dies).
//
// Both sides (docs/retail-weapon-scripts.md section 11): corsilo and corfmd stock,
// cost, fire and fly as armsilo and armamd do, and every silo / anti-nuke pairing
// intercepts inside the coverage and not outside. Several at once: an anti-nuke
// fires one rocket per missile while its stock lasts (two of two, one of two, two of
// three), two covering one target fire one rocket between them (the spawner links
// the rocket to its quarry at once, 0x49cc4f / 0x49cd25), and an unfinished one, or
// one still building its first stock, fires nothing (0x408a0f, 0x49d13c). The
// coverage is a square on the TARGET point about the anti-nuke (0x49d18d..0x49d1a6):
// its edges in, a step past out, its corners covered. The blast (0x49a120): units of
// both sides at several distances take damage x ((d/r - 1)^2 (1 - edge) + edge) of
// their box distance, none past r = aoe>>1; rocks, a tree and a wreck are hit by
// their 3D distance from the impact (a rock inside r flat but past it in 3D stands).
// The feature side cell by cell (0x49a427..0x49a62b): a feature is hit when the
// point of any of its cells in the window (cell*16 + footprint*8, 0x49a491 ->
// 0x421eb0) is under r -- a big one whose head is outside the window, or whose
// centre is past r, through a tail -- the window's far edges exclusive, once while
// the 64-head list has room; nothing on the ground under a burst in the air (a nuke
// shot down on its cruise leg, a burst 300 px up), no scenery for an aoe-0 shot
// (DamageFeature 0x4244b0's only local caller is 0x49a626). Aircraft: in the
// blast through the air word, by their 3D box distance.
//
//   stockpile_test <retail-install-dir>
#include "hpi/hpi.h"
#include "net/lockstep.h"
#include "sim/matchsetup.h"
#include "sim/footprint.h"
#include "sim/retailsplash.h"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ta::sim {
struct RetailReplayProbe {
    // A burst at a 16.16 point that struck no unit, as burstTaShot reports one.
    static void blast(World& w,const Weapon& weapon,std::array<int32_t,3> point,int player) {
        w.applyHit(weapon,Fixed::raw(point[0]).toFloat(),Fixed::raw(point[2]).toFloat(),player,0,nullptr,point);
    }
};
} // namespace ta::sim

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

const Projectile* nukeShot(const World& w,int silo) {
    for (const auto& p:w.projectiles()) if (p.fromId==silo && !p.spent && p.life>0) return &p;
    return nullptr;
}

} // namespace

int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=ta::hpi::mountRetailRoot(argv[1]);
    TypeRegistry registry;setupRegistry(registry,vfs);
    for (const char* id:{"armsilo","armamd","armsolar"})
        if (!registry.find(id)) { std::printf("FAIL missing type %s\n",id);return 1; }
    const UnitType* silo=registry.find("armsilo");
    const Weapon& nuke=silo->weapons.at(0);
    check(nuke.hasTaFlag(28) && nuke.hasTaFlag(29) && nuke.reloadTicks==5400 &&
          nuke.energyPerShot==180000.f && nuke.metalPerShot==2000.f,
          "armsilo's nuclear_missile: stockpile, targetable, 5400 ticks, 180000 E / 2000 M");

    // Building stock.
    {
        World w;setup(w,registry);
        const int s=w.spawn(silo,1000,1000,0.f,0);
        w.tick(kTick);   // settled, idle
        const float e0=w.books(0).stored[0],m0=w.books(0).stored[1];
        // Through the command path, as the button sends it.
        ta::net::Command c;c.kind=ta::net::Cmd::Train;c.player=0;c.unitId=s;c.targetId=1;
        std::snprintf(c.type,sizeof c.type,"%s","MAKENUKE");
        applyCommand(w,registry,c);
        applyCommand(w,registry,c);
        check(w.queuedStock(*w.unit(s),0)==2 && w.unit(s)->stockBuilds.size()==1 && w.unit(s)->orders.empty(),
              "two clicks queue two stock on one BuildWeapon mission, on the second list (0x43b0e1)");
        const uint32_t start=w.tickCount();
        uint32_t first=0,second=0;
        float spentHalf=-1;
        for (int t=0;t<12000 && !second;++t) {
            w.tick(kTick);
            const Unit& u=*w.unit(s);
            if (!first && u.stock[0]==1) first=w.tickCount();
            if (first && !second && u.stock[0]==2) second=w.tickCount();
            if (w.tickCount()==start+2700+30) spentHalf=e0-w.books(0).stored[0];
        }
        std::printf("  stock 1 at +%u, stock 2 at +%u (gap %u), half-time spend %.0f E\n",
                    first-start,second-start,second-first,spentHalf);
        check(first && first-start>=5394 && first-start<=5396,
              "the first stock comes (ceil(5400/5) - 1) * 5 = 5395 ticks after the order");
        check(second && second-first==5395,"the next stock follows 5395 ticks later");
        check(spentHalf>85000 && spentHalf<95000,"the energy is paid gradually: about half by half time");
        for (int t=0;t<60;++t) w.tick(kTick);
        const float de=e0-w.books(0).stored[0],dm=m0-w.books(0).stored[1];
        std::printf("  spent %.1f E, %.1f M for two stock\n",de,dm);
        check(std::fabs(de-360000.f)<1.f && std::fabs(dm-4000.f)<1.f,
              "two stock cost exactly 2 x (180000 E, 2000 M)");
        check(w.unit(s)->stockBuilds.empty() && w.queuedStock(*w.unit(s),0)==0,"the mission ends with its count built");

        // Unqueue.
        applyCommand(w,registry,c);applyCommand(w,registry,c);applyCommand(w,registry,c);
        ta::net::Command un=c;un.kind=ta::net::Cmd::Unqueue;
        applyCommand(w,registry,un);
        check(w.queuedStock(*w.unit(s),0)==2,"a right click takes one queued stock back");
        un.targetId=5;applyCommand(w,registry,un);
        check(w.unit(s)->stockBuilds.empty(),"taking back more than is queued removes the mission");
        // PRODUCTION BATCH (net/lockstep.h): a count no client sends is applied as ten,
        // for stock and for a factory's queue alike (a forged 0x7fffffff once asked
        // World::train for two billion queue entries).
        ta::net::Command huge=c;huge.targetId=std::numeric_limits<int>::max();
        applyCommand(w,registry,huge);
        check(w.queuedStock(*w.unit(s),0)==ta::net::kMaxProductionBatch,"a forged stock count queues ten");
        applyCommand(w,registry,huge);
        check(w.queuedStock(*w.unit(s),0)==2*ta::net::kMaxProductionBatch,"and ten more the next time");
        un.targetId=std::numeric_limits<int>::max();applyCommand(w,registry,un);
        check(w.queuedStock(*w.unit(s),0)==ta::net::kMaxProductionBatch,"a forged take-back takes ten");
        applyCommand(w,registry,un);
        check(w.unit(s)->stockBuilds.empty(),"the rest goes with the next");
        if (const UnitType* lab=registry.find("armlab")) {
            const int f=w.spawn(lab,1000,1600,0.f,0);
            ta::net::Command train;train.kind=ta::net::Cmd::Train;train.player=0;train.unitId=f;
            std::snprintf(train.type,sizeof train.type,"%s","armpw");
            train.targetId=std::numeric_limits<int>::max();
            applyCommand(w,registry,train);
            check(w.unit(f)->buildQueue.size()==size_t(ta::net::kMaxProductionBatch),"a forged Train count queues ten units");
            for (int n:{0,-5,1}) { train.targetId=n;applyCommand(w,registry,train); }
            check(w.unit(f)->buildQueue.size()==size_t(ta::net::kMaxProductionBatch)+3,"a count of zero or less is one unit");
            train.targetId=5;applyCommand(w,registry,train);
            check(w.unit(f)->buildQueue.size()==size_t(ta::net::kMaxProductionBatch)+8,"Shift queues five");
        } else check(false,"armlab is in the roster");
        // Another unit's button refuses: no stockpile weapon.
        const int solar=w.spawn(registry.find("armsolar"),1400,1000,0.f,0);
        c.unitId=solar;applyCommand(w,registry,c);
        check(w.unit(solar)->stockBuilds.empty(),"a unit without a stockpile weapon takes no BuildWeapon");
    }

    // The second list (0x43bad0) is no order's: an attack, a Stop and the shot
    // leave the build alone (0x43adc0 and 0x439eb0(unit, 0) clear +0x5c only),
    // and the silo fires while it builds.
    {
        World w;setup(w,registry);
        const int s=w.spawn(silo,600,600,0.f,0);
        const int target=w.spawn(registry.find("armsolar"),3400,3400,0.f,1);
        w.tick(kTick);
        w.unit(s)->stock[0]=1;
        w.orderBuildWeapon(s,0,2);
        for (int t=0;t<100;++t) w.tick(kTick);
        const float before=w.stockProgress(*w.unit(s),0);
        check(before>0.f && before<0.05f,"the build's progress shows (stockProgress)");
        w.stop(s);
        check(w.queuedStock(*w.unit(s),0)==2,"a Stop leaves the stock queue");
        w.attack(s,target,false);
        check(w.queuedStock(*w.unit(s),0)==2,"a plain attack order leaves the stock queue");
        int shots=0;bool wasFlying=false;
        for (int t=0;t<1500;++t) {
            w.tick(kTick);
            const bool flying=nukeShot(w,s)!=nullptr;
            if (flying && !wasFlying) ++shots;
            wasFlying=flying;
        }
        const Unit& u=*w.unit(s);
        check(shots==1 && u.stock[0]==0,"the silo fires its stock while it builds");
        check(w.queuedStock(u,0)==2 && w.stockProgress(u,0)>before,"and the build goes on through the shot");
    }

    // A mobile anti-nuke (Scarab): a plain move order leaves its stock build
    // alone, and it builds on the march.
    if (const UnitType* scarab=registry.find("armscab")) {
        World w;setup(w,registry);
        const int s=w.spawn(scarab,600,600,0.f,0);
        w.tick(kTick);
        w.orderBuildWeapon(s,0,2);
        for (int t=0;t<100;++t) w.tick(kTick);
        const float before=w.stockProgress(*w.unit(s),0);
        const Fixed x0=w.unit(s)->x;
        w.order(s,1400,600,false);
        check(w.queuedStock(*w.unit(s),0)==2,"a Scarab's move order leaves its stock queue");
        for (int t=0;t<300;++t) w.tick(kTick);
        const Unit& u=*w.unit(s);
        std::printf("  scarab moved %.0f px, progress %.3f -> %.3f\n",(u.x-x0).toFloat(),before,w.stockProgress(u,0));
        check((u.x-x0).toFloat()>50.f,"the Scarab moves");
        check(w.queuedStock(u,0)==2 && w.stockProgress(u,0)>before,"and its build goes on while it moves");
    } else check(false,"armscab is in the roster");

    // Firing only from stock.
    {
        World w;setup(w,registry);
        const int s=w.spawn(silo,600,600,0.f,0);
        const int target=w.spawn(registry.find("armsolar"),3400,3400,0.f,1);
        w.tick(kTick);
        w.attack(s,target,false);
        bool fired=false;
        for (int t=0;t<300;++t) { w.tick(kTick);if (nukeShot(w,s)) fired=true; }
        check(!fired,"with no stock the silo's attack fires nothing");
        w.unit(s)->stock[0]=1;
        const float e0=w.books(0).stored[0];
        int shots=0;bool wasFlying=false;
        for (int t=0;t<1500;++t) {
            w.tick(kTick);
            const bool flying=nukeShot(w,s)!=nullptr;
            if (flying && !wasFlying) ++shots;
            wasFlying=flying;
        }
        const Unit& u=*w.unit(s);
        std::printf("  shots %d, stock %d, reload %d, energy delta %.0f\n",shots,int(u.stock[0]),
                    u.reloads[0],e0-w.books(0).stored[0]);
        check(shots==1 && u.stock[0]==0,"with one stock it fires one nuke and spends the stock");
        check(u.reloads[0]==0,"a stockpile shot sets no reload");
        check(std::fabs(e0-w.books(0).stored[0])<1.f,"and takes nothing from storage");
        const Unit* t=w.unit(target);
        check(!t || !t->alive() || t->hp<Fixed::fromInt(t->type->maxHp),"the nuke reaches its target");
    }

    // Cruise (weapon flag bit 25, 0x49b3e0): while the shot is more than
    // 1024 px (3D, the high word of the distance) from its target point
    // (+0x28) it steers for that point at a height of 700 px (the word
    // +0x16 = 0x2bc, 0x49b44a..0x49b46a); nearer, for the ground or the sea
    // there (0x49b4ae..0x49b501). armsilo's nuclear_missile has cruise=1.
    {
        World w;setup(w,registry);
        check(nuke.hasTaFlag(25),"nuclear_missile is a cruise weapon");
        const int s=w.spawn(silo,600,600,0.f,0);
        const int target=w.spawn(registry.find("armsolar"),3400,3400,0.f,1);
        w.tick(kTick);
        w.unit(s)->stock[0]=1;
        w.attack(s,target,false);
        int farTop=-1,farTicks=0,nearTicks=0,nearRises=0,lastNearY=1<<30,farRises=0,farLow=1<<30,lastFarY=-1;
        bool turned=false;
        std::array<int32_t,3> aim{},last{};
        bool seen=false;
        for (int t=0;t<1500;++t) {
            w.tick(kTick);
            const Projectile* p=nukeShot(w,s);
            if (!p) { if (seen) break; continue; }
            seen=true;aim=p->taTargetPoint;last=p->position;
            const double dx=double(p->position[0]-aim[0]),dy=double(p->position[1]-aim[1]),
                         dz=double(p->position[2]-aim[2]);
            const int dist=int(int64_t(std::sqrt(dx*dx+dy*dy+dz*dz))>>16);
            const int y=p->position[1]>>16;
            if (dist>1024) {
                ++farTicks;farTop=std::max(farTop,y);
                // The vertical launch climbs past the cruise height; once
                // the shot has turned over it steers for the 700 px point.
                if (!turned && p->velocity[1]<=0) turned=true;
                if (turned) {
                    if (lastFarY>=0 && y>lastFarY) ++farRises;
                    farLow=std::min(farLow,y);lastFarY=y;
                }
            }
            else {
                if (nearTicks && y>lastNearY) ++nearRises;
                ++nearTicks;lastNearY=y;
            }
        }
        const int landX=last[0]>>16,landZ=last[2]>>16;
        std::printf("  cruise: %d ticks far (top %d px, turned over, then low %d, %d rises), %d near (%d rises), "
                    "last at (%d, %d, %d), aim (%d, %d)\n",farTicks,farTop,farLow,farRises,nearTicks,nearRises,
                    landX,last[1]>>16,landZ,aim[0]>>16,aim[2]>>16);
        check(seen && farTicks>0 && nearTicks>0,"the cruise shot flies both legs");
        // Turned over above the cruise height, the far leg glides toward the
        // 700 px point over the target (ground 60 px): it never climbs again
        // and never drops below 700 px while still over 1024 px out. A
        // non-cruise shot would dive for the target at once.
        check(turned && farRises==0 && farLow>=700 && farLow<farTop,
              "far from its target it steers for the target at 700 px");
        check(nearRises==0,"inside 1024 px it only descends, onto the ground at the target point");
        check(std::abs(landX-(aim[0]>>16))<=int(nuke.aoe) && std::abs(landZ-(aim[2]>>16))<=int(nuke.aoe),
              "and bursts within its area of the target point");
        const Unit* tu=w.unit(target);
        check(!tu || !tu->alive() || tu->hp<Fixed::fromInt(tu->type->maxHp),"the cruise nuke hurts its target");
    }

    // Both sides' silos and anti-nukes, from their own TDFs (weapons/rockets.tdf
    // NUCLEAR_MISSILE / CRBLMSSL, weapons/weapons.tdf AMD_ROCKET / FMD_ROCKET):
    // reloadtime 180 / 120 s, 180000 E + 2000 M / 10000 E + 200 M a missile,
    // areaofeffect 512 / 96, edgeeffectiveness 0.25, coverage 2000 for the anti-nukes.
    const UnitType* corsilo=registry.find("corsilo");
    const UnitType* armamd=registry.find("armamd");
    const UnitType* corfmd=registry.find("corfmd");
    const UnitType* solar=registry.find("armsolar");
    if (!corsilo || !corfmd) { std::printf("FAIL missing corsilo / corfmd\n");return 1; }
    {
        const Weapon& cn=corsilo->weapons.at(0);
        check(cn.hasTaFlag(28) && cn.hasTaFlag(29) && cn.hasTaFlag(25) && cn.reloadTicks==5400 &&
              cn.energyPerShot==180000.f && cn.metalPerShot==2000.f && cn.aoe==512 && cn.edge==0.25f,
              "corsilo's crblmssl: stockpile, targetable, cruise, 5400 ticks, 180000 E / 2000 M, aoe 512");
        for (const UnitType* a:{armamd,corfmd}) {
            const Weapon& r=a->weapons.at(0);
            check(r.hasTaFlag(28) && r.hasTaFlag(30) && !r.hasTaFlag(29) && r.reloadTicks==3600 &&
                  r.energyPerShot==10000.f && r.metalPerShot==200.f && r.coverage==2000 && r.aoe==96,
                  a->id+"'s rocket: stockpile, interceptor, 3600 ticks, 10000 E / 200 M, coverage 2000, aoe 96");
        }
    }
    // One stock of each, through the sidebar's button: (ceil(reload/5) - 1) * 5
    // ticks (0x402b70 / 0x4011c0) and exactly its energypershot / metalpershot.
    for (const auto& [type,button]:{std::pair{corsilo,"MAKENUKE"},std::pair{armamd,"MAKEANTI"},
                                    std::pair{corfmd,"MAKEANTI"}}) {
        World w;setup(w,registry);
        const int s=w.spawn(type,1000,1000,0.f,0);
        w.tick(kTick);
        const float e0=w.books(0).stored[0],m0=w.books(0).stored[1];
        ta::net::Command c;c.kind=ta::net::Cmd::Train;c.player=0;c.unitId=s;c.targetId=1;
        std::snprintf(c.type,sizeof c.type,"%s",button);
        applyCommand(w,registry,c);
        const Weapon& wp=type->weapons.at(0);
        const uint32_t want=uint32_t((wp.reloadTicks+4)/5-1)*5,start=w.tickCount();
        uint32_t got=0;
        for (int t=0;t<9000 && !got;++t) { w.tick(kTick);if (w.unit(s)->stock[0]==1) got=w.tickCount()-start; }
        for (int t=0;t<30;++t) w.tick(kTick);
        const float de=e0-w.books(0).stored[0],dm=m0-w.books(0).stored[1];
        std::printf("  %s: stock at +%u (want %u), spent %.1f E %.1f M\n",type->id.c_str(),got,want,de,dm);
        check(got+1>=want && got<=want+1,type->id+": "+button+" stocks one in (ceil(reload/5) - 1) * 5 ticks");
        check(std::fabs(de-wp.energyPerShot)<1.f && std::fabs(dm-wp.metalPerShot)<1.f,
              type->id+": one stock costs exactly its energypershot / metalpershot");
    }

    // corsilo fires only from stock, flies the cruise profile and lands on its target.
    {
        World w;setup(w,registry);
        const int s=w.spawn(corsilo,600,600,0.f,0);
        const int target=w.spawn(solar,3400,3400,0.f,1);
        w.tick(kTick);
        w.attack(s,target,false);
        bool fired=false;
        for (int t=0;t<300;++t) { w.tick(kTick);if (nukeShot(w,s)) fired=true; }
        check(!fired,"corsilo: with no stock its attack fires nothing");
        w.unit(s)->stock[0]=1;
        int shots=0,farRises=0,nearRises=0,lastY=-1,farTicks=0,nearTicks=0;
        bool wasFlying=false,turned=false;
        std::array<int32_t,3> aim{},last{};
        for (int t=0;t<1500;++t) {
            w.tick(kTick);
            const Projectile* p=nukeShot(w,s);
            if (p && !wasFlying) ++shots;
            wasFlying=p!=nullptr;
            if (!p) continue;
            aim=p->taTargetPoint;last=p->position;
            const double dx=double(p->position[0]-aim[0]),dy=double(p->position[1]-aim[1]),
                         dz=double(p->position[2]-aim[2]);
            const int dist=int(int64_t(std::sqrt(dx*dx+dy*dy+dz*dz))>>16),y=p->position[1]>>16;
            if (!turned && p->velocity[1]<=0) turned=true;
            if (dist>1024) { ++farTicks;if (turned && lastY>=0 && y>lastY) ++farRises; }
            else { if (nearTicks && y>lastY) ++nearRises;++nearTicks; }
            if (turned) lastY=y;
        }
        const Unit* tu=w.unit(target);
        check(shots==1 && w.unit(s)->stock[0]==0,"corsilo: one stock, one nuke");
        check(farTicks>0 && nearTicks>0 && farRises==0 && nearRises==0,"corsilo: the nuke cruises, then descends");
        check(std::abs((last[0]>>16)-(aim[0]>>16))<=512 && std::abs((last[2]>>16)-(aim[2]>>16))<=512,
              "corsilo: and bursts within its area of the target point");
        check(!tu || !tu->alive(),"corsilo: the nuke destroys its target");
    }

    // A salvo: silos of player 0 (each with one stock) at their targets (armsolar of
    // player 1), anti-nukes of player 1. Reports the rockets launched, which nukes
    // they chased, which targets survived whole and the anti-nukes' stock after.
    struct Silo { const UnitType* type; float x,z,tx,tz; };
    struct Anti { const UnitType* type; float x,z; int stock; bool finished=true; int queue=0; };
    struct Salvo { int rockets=0; std::vector<bool> whole; std::vector<int> stockAfter; std::vector<int> firedBy;
                   std::vector<uint32_t> chased,nukes; std::vector<std::array<int,3>> bursts; };
    auto salvo=[&](const std::vector<Silo>& silos,const std::vector<Anti>& antis,bool pointTargets=false) {
        World w;setup(w,registry);
        std::vector<int> siloIds,targetIds,antiIds;
        for (const Silo& k:silos) siloIds.push_back(w.spawn(k.type,k.x,k.z,0.f,0));
        if (!pointTargets) for (const Silo& k:silos) targetIds.push_back(w.spawn(solar,k.tx,k.tz,0.f,1));
        for (const Anti& a:antis) antiIds.push_back(w.spawn(a.type,a.x,a.z,0.f,1,a.finished));
        w.tick(kTick);
        for (size_t i=0;i<antis.size();++i) {
            w.unit(antiIds[i])->stock[0]=uint8_t(antis[i].stock);
            if (antis[i].queue) {
                ta::net::Command c;c.kind=ta::net::Cmd::Train;c.player=1;c.unitId=antiIds[i];c.targetId=antis[i].queue;
                std::snprintf(c.type,sizeof c.type,"%s","MAKEANTI");
                applyCommand(w,registry,c);
            }
        }
        for (size_t i=0;i<silos.size();++i) {
            w.unit(siloIds[i])->stock[0]=1;
            if (pointTargets) w.suppress(siloIds[i],silos[i].tx,silos[i].tz,false);
            else w.attack(siloIds[i],targetIds[i],false);
        }
        Salvo out;
        std::vector<uint32_t> seenRockets;
        for (int t=0;t<2400;++t) {
            w.tick(kTick);
            for (const auto& p:w.projectiles()) {
                for (size_t i=0;i<siloIds.size();++i)
                    if (p.fromId==siloIds[i] && std::find(out.nukes.begin(),out.nukes.end(),p.serial)==out.nukes.end())
                        out.nukes.push_back(p.serial);
                for (size_t i=0;i<antiIds.size();++i)
                    if (p.fromId==antiIds[i] && std::find(seenRockets.begin(),seenRockets.end(),p.serial)==seenRockets.end()) {
                        seenRockets.push_back(p.serial);++out.rockets;
                        out.firedBy.push_back(int(i));out.chased.push_back(p.targetShot);
                    }
            }
            for (const auto& h:w.hits())
                if (h.weapon && h.weapon->hasTaFlag(29) && h.position)
                    out.bursts.push_back({(*h.position)[0]>>16,(*h.position)[1]>>16,(*h.position)[2]>>16});
        }
        for (int id:targetIds) {
            const Unit* t=w.unit(id);
            out.whole.push_back(t && t->alive() && t->hp>=Fixed::fromInt(t->type->maxHp));
        }
        for (int id:antiIds) out.stockAfter.push_back(w.unit(id) ? int(w.unit(id)->stock[0]) : -1);
        return out;
    };
    auto count=[](const std::vector<bool>& v,bool x) { return int(std::count(v.begin(),v.end(),x)); };
    auto describe=[](const char* label,const Salvo& r) {
        std::string s;
        for (size_t i=0;i<r.whole.size();++i) s+=r.whole[i] ? "W" : "x";
        std::string st;
        for (int k:r.stockAfter) st+=std::to_string(k)+" ";
        std::string b;
        for (const auto& p:r.bursts) b+=" ("+std::to_string(p[0])+","+std::to_string(p[1])+","+std::to_string(p[2])+")";
        std::printf("  %s: %zu nukes, %d rockets, targets %s, anti stock %s, bursts%s\n",label,r.nukes.size(),
                    r.rockets,s.c_str(),st.c_str(),b.c_str());
    };

    // Interception, every pairing: each side's anti-nuke shoots down each side's
    // nuke aimed inside its coverage, and never fires at one aimed outside.
    for (const UnitType* siloType:{silo,corsilo})
        for (const UnitType* antiType:{armamd,corfmd}) {
            const std::string tag=siloType->id+" vs "+antiType->id;
            const Salvo in=salvo({{siloType,600,600,3400,3400}},{{antiType,3000,3000,1}});
            describe((tag+" inside").c_str(),in);
            check(in.rockets==1 && in.chased.size()==1 && !in.nukes.empty() && in.chased[0]==in.nukes[0] &&
                  in.stockAfter[0]==0 && in.whole[0],tag+": a nuke aimed inside the coverage is shot down");
            const Salvo out=salvo({{siloType,600,600,3400,3400}},{{antiType,600,3400,1}});
            check(out.rockets==0 && out.stockAfter[0]==1 && !out.whole[0],
                  tag+": one aimed outside lands, the anti-nuke never fires");
        }

    // Several nukes and interceptors. The anti-nuke's vlaunch fires one rocket
    // per aim (AimPrimary sleeps 1.5 s), each at the first enemy targetable shot
    // aimed into its coverage that nothing chases yet (0x49d120); the spawner
    // links the rocket to its quarry at once (0x49cc4f count, 0x49cd25 +0x56), so
    // a second anti-nuke's scan the same tick passes that nuke over.
    {
        const std::vector<Silo> two={{silo,400,600,2600,2600},{silo,600,400,3400,3000}};
        const std::vector<Silo> three={{silo,400,600,2600,2600},{silo,600,400,3400,3000},{corsilo,400,400,3000,3500}};
        Salvo r=salvo(two,{{armamd,3000,3000,2}});
        describe("2 stock vs 2 nukes",r);
        check(r.rockets==2 && count(r.whole,true)==2 && r.stockAfter[0]==0 && r.chased.size()==2 &&
              r.chased[0]!=r.chased[1],"an anti-nuke with two stock shoots down two nukes at once, one rocket each");
        r=salvo(two,{{armamd,3000,3000,1}});
        describe("1 stock vs 2 nukes",r);
        check(r.rockets==1 && count(r.whole,true)==1 && r.stockAfter[0]==0,
              "with one stock it shoots down one of two; the other lands");
        r=salvo(three,{{armamd,3000,3000,2}});
        describe("2 stock vs 3 nukes",r);
        check(r.rockets==2 && count(r.whole,true)==2 && r.stockAfter[0]==0,
              "two stock against three: it runs out mid-salvo and the third lands");
        r=salvo({{silo,600,600,3000,3000}},{{armamd,3000,2600,1},{corfmd,2600,3000,1}});
        describe("2 antis vs 1 nuke",r);
        check(r.rockets==1 && r.whole[0] && r.stockAfter[0]+r.stockAfter[1]==1,
              "two anti-nukes covering one target against one nuke: exactly one rocket, one stock kept");
        r=salvo(two,{{armamd,3000,2600,1},{corfmd,2600,3000,1}});
        describe("2 antis vs 2 nukes",r);
        check(r.rockets==2 && count(r.whole,true)==2 && r.firedBy.size()==2 && r.firedBy[0]!=r.firedBy[1],
              "two anti-nukes against two nukes: one rocket each, both shot down");
        // 0x408a0f..0x408a41: the fire sweep passes over an unfinished unit (+0x104
        // build fraction not 0); a stock still being built is no stock (0x49d13c).
        r=salvo({{silo,600,600,3000,3000}},{{armamd,3000,3000,1,false}});
        describe("unfinished anti",r);
        check(r.rockets==0 && !r.whole[0],"an anti-nuke under construction never fires");
        r=salvo({{silo,600,600,3000,3000}},{{armamd,3000,3000,0,true,1}});
        describe("stock in progress",r);
        check(r.rockets==0 && !r.whole[0],"one whose first stock is still being built never fires");
    }

    // The coverage square (0x49d18d..0x49d1a6): |anti.x - target.x| <= coverage
    // and |anti.z - target.z| <= coverage, the shot's TARGET point (+0x28 / +0x30)
    // against the anti-nuke's own position (+0x6a / +0x72), unsigned compares
    // with the edges in -- a square, so its corners reach past the circle.
    {
        World probe;setup(probe,registry);
        const int a=probe.spawn(armamd,2048,2048,0.f,1);
        const float ax=probe.unit(a)->x.toFloat(),az=probe.unit(a)->z.toFloat();
        struct Point { const char* label; float dx,dz; bool in; };
        const Point points[]={
            {"+x edge",2000,0,true},{"just past +x",2001,0,false},{"-x edge",-2000,0,true},{"just past -x",-2001,0,false},
            {"+z edge",0,2000,true},{"just past +z",0,2001,false},{"-z edge",0,-2000,true},{"just past -z",0,-2001,false},
            {"corner (+,+)",1990,1990,true},{"corner (-,+)",-1990,1990,true},{"corner (+,-)",1990,-1990,true},
            {"corner (-,-)",-2000,-2000,true},{"past the corner in x",2001,1990,false},{"past the corner in z",1990,2001,false}};
        for (const Point& pt:points) {
            const Salvo r=salvo({{silo,4000,200,ax+pt.dx,az+pt.dz}},{{armamd,ax,az,1}},true);
            const bool fired=r.rockets==1;
            std::printf("  coverage %s (%+.0f, %+.0f; %.0f px out): rocket %d\n",pt.label,pt.dx,pt.dz,
                        std::sqrt(pt.dx*pt.dx+pt.dz*pt.dz),r.rockets);
            check(fired==pt.in,std::string("coverage square: ")+pt.label+(pt.in ? " is covered" : " is not"));
        }
        // The target point, not where the nuke is: a nuke passing right over the
        // anti-nuke on its way to a point outside is never chased; one launched far
        // away at a point inside is chased from the moment it leaves the silo.
        const Salvo over=salvo({{silo,ax-2400,az,ax+2400,az}},{{armamd,ax,az,1}},true);
        check(over.rockets==0,"a nuke flying over the anti-nuke to a point outside its square is not chased");
    }

    // The blast (0x49a120 from the burst 0x499eb0): every unit in the cells within
    // aoe>>1 = 256 px, ground and air words, whose footprint box (+0x15e..+0x172)
    // is under 256 px from the 3D impact takes damage x ((d/256 - 1)^2 x 0.75 +
    // 0.25), d the box distance (0 inside it: full damage), truncated (0x499cd0).
    // Own side included; only the shot's owner (+0x52) is skipped.
    {
        World w;setup(w,registry);
        const float px=2000,pz=2000;
        const int s=w.spawn(silo,400,400,0.f,0);
        struct Victim { const char* type; float dx,dz; int player; };
        const Victim victims[]={
            {"corkrog",0,0,1},{"corkrog",80,0,0},{"armcom",0,-80,0},{"armfus",0,170,1},{"armfus",-190,40,0},
            {"corsumo",-150,-150,0},{"corsumo",270,-60,1},{"armcom",-300,-60,1},{"corkrog",0,-330,0},
            {"armfus",-320,-250,1},{"corsumo",330,-180,1}};
        // Scenery in the (+x, +z) quarter: rocks (1000 hit points, then a heap) at
        // several distances, a tree (flamable, firestarter 100 lights it) and the
        // wreck of an armsolar (a corpse feature: 1000, then a heap).
        FeatType rock;rock.name="rock";rock.hp=1000;rock.blocking=true;rock.reclaimable=true;rock.deadType=1;
        FeatType heap;heap.name="heap";heap.hp=100000;heap.reclaimable=true;
        FeatType tree;tree.name="tree";tree.hp=50;tree.blocking=true;tree.flamable=true;tree.hasBurnAnim=true;
        tree.burnTicks=300;tree.deadType=1;
        FeatType wreck=rock;wreck.name="armsolar_dead";wreck.fx=solar->footX;wreck.fz=solar->footZ;
        w.setFeatureTypes({rock,heap,tree,wreck});
        w.setMapPlacementFeatures(std::vector<uint16_t>(256*256,0xffff),{});
        w.mapCorpse(solar,3);
        // (The armsolar dies first: its own death blast would reach the rocks.)
        const int doomed=w.spawn(solar,px+60,pz+200,0.f,1);
        w.unit(doomed)->hp=Fixed();
        for (int t=0;t<60;++t) w.tick(kTick);
        const Unit* body=w.unit(doomed);
        const bool corpse=body && body->deathCorpseFeat==3;
        check(corpse,"the armsolar left its wreck");
        const float bodyX=body ? body->x.toFloat() : 0,bodyZ=body ? body->z.toFloat() : 0;
        // Rocks by cell offset from the aim point's cell (125, 125). The nuke bursts
        // at (1988.0, 76.1, 1986.8) on this layout, 16 px over the ground (60): the
        // rock in cell (-17, -4) is 255.6 px away flat but 256.1 in 3D, out; the ones
        // in (+14, +3) and (+10, +10) 253.6 / 255.4 flat and under 256 in 3D, in.
        struct Prop { int cx,cz,type; };
        std::vector<Prop> props;
        for (const auto& [dx,dz]:{std::pair{8,7},std::pair{14,3},std::pair{10,10},
                                  std::pair{12,12},std::pair{13,13},std::pair{16,4},std::pair{-17,-4}})
            props.push_back({int(px)/16+dx,int(pz)/16+dz,0});
        props.push_back({int(px)/16+8,int(pz)/16+4,2});
        for (const Prop& f:props)
            w.addFeature(f.cz*256+f.cx,float(f.cx*16+8),float(f.cz*16+8),10,1,1,true,f.type);
        std::vector<int> ids;
        std::vector<const UnitType*> types;
        for (const Victim& v:victims) {
            const UnitType* t=registry.find(v.type);
            if (!t) { check(false,std::string("missing ")+v.type);continue; }
            const UnitType* typ=t;
            // Place the unit so the gap from its box to the aim point is about the
            // offset's length (the box grows by half its footprint).
            const float len=std::sqrt(v.dx*v.dx+v.dz*v.dz);
            const float grow=len>0 ? float(std::max(typ->footX,typ->footZ))*8.f/len : 0.f;
            ids.push_back(w.spawn(typ,px+v.dx*(1+grow),pz+v.dz*(1+grow),0.f,v.player));
            types.push_back(typ);
        }
        // Hold fire, hold position: the two sides' units stand side by side.
        for (int id:ids) if (Unit* u=w.unit(id)) { u->fireState=0;u->moveState=0; }
        w.tick(kTick);
        std::vector<Fixed> before;
        for (int id:ids) before.push_back(w.unit(id) ? w.unit(id)->hp : Fixed());
        check(std::all_of(ids.begin(),ids.end(),[&](int id) { return w.unit(id) && w.unit(id)->alive(); }),
              "the blast test's units all stand");
        w.unit(s)->stock[0]=1;
        w.suppress(s,px,pz,false);
        std::optional<std::array<int32_t,3>> impact;
        std::vector<std::array<int32_t,3>> pos;
        for (int t=0;t<1500 && !impact;++t) {
            pos.clear();before.clear();
            for (int id:ids) before.push_back(w.unit(id) ? w.unit(id)->hp : Fixed());
            for (int id:ids) {
                const Unit* u=w.unit(id);
                pos.push_back(u ? std::array<int32_t,3>{u->x.v,u->groundY.v,u->z.v} : std::array<int32_t,3>{});
            }
            w.tick(kTick);
            for (const auto& h:w.hits())
                if (h.weapon==&nuke && h.position) impact=*h.position;
        }
        check(impact.has_value(),"the blast test's nuke bursts");
        if (impact) {
            std::printf("  impact (%.3f, %.3f, %.3f), aim (%.0f, %.0f)\n",(*impact)[0]/65536.0,(*impact)[1]/65536.0,
                        (*impact)[2]/65536.0,px,pz);
            int inside=0,edge=0,outside=0,ownHurt=0,mismatches=0;
            for (size_t i=0;i<ids.size();++i) {
                const Unit* u=w.unit(ids[i]);
                const UnitType* t=types[i];
                const int player=victims[i].player;
                // The test's own reading of the rule, in doubles.
                const double hx=double(t->footX)*8*65536,hz=double(t->footZ)*8*65536;
                const double lo[3]={double(pos[i][0])-hx,double(pos[i][1]),double(pos[i][2])-hz};
                const double hi[3]={double(pos[i][0])+hx,double(pos[i][1])+double(t->modelTop),double(pos[i][2])+hz};
                double sq=0;
                for (int k=0;k<3;++k) {
                    const double p=double((*impact)[size_t(k)]);
                    const double d=p<lo[k] ? lo[k]-p : p>hi[k] ? p-hi[k] : 0;
                    sq+=d*d;
                }
                const int d=int(int64_t(std::sqrt(sq))>>16);
                const double frac=d==0 ? 1.0 : std::pow(double(d)/256.0-1.0,2)*0.75+0.25;
                const int dealt=d<256 ? int(double(nuke.damageVs(t))*double(float(frac))) : 0;
                const int hp0=before[i].floorInt();
                const bool dead=!u || !u->alive() || u->hp<=Fixed();
                const int lost=dead ? hp0 : hp0-u->hp.floorInt();
                const bool ok=dealt>=hp0 ? dead : (!dead && lost==dealt);
                std::printf("    %-8s p%d d=%3d frac %.4f expect %5d of %5d, lost %5d%s %s\n",t->id.c_str(),player,d,
                            d<256 ? frac : 0.0,dealt,hp0,lost,dead ? " (dead)" : "",ok ? "" : "MISMATCH");
                mismatches+=!ok;
                if (d<128) ++inside; else if (d<256) ++edge; else ++outside;
                if (player==0) ownHurt+=lost>0;
            }
            check(inside>=2 && edge>=2 && outside>=2,"the layout puts units inside aoe/2, near its edge and outside");
            check(mismatches==0,"every unit takes damage x ((d/r - 1)^2 (1 - edge) + edge) of its box distance, none past r");
            check(ownHurt>=2,"the nuke hurts its own side's units too");
            check(w.unit(s) && w.unit(s)->alive(),"(the silo, far away, untouched)");
            // Scenery (0x49a427..0x49a62b): each feature met in the window once, at
            // its footprint centre on the ground (0x421eb0: cell*16 + footprint*8,
            // height 0x485070), hit when that 3D distance, truncated to whole px, is
            // under aoe>>1; DamageFeature 0x4244b0 adds the weapon's default damage
            // (+0xd4) and destroys it at its `damage`, or lights a flamable one when
            // the weapon is a firestarter (+0x10b, 0x4245aa..0x4245c6).
            const int32_t ground=pos.front()[1];
            std::printf("    ground %.2f px\n",double(ground)/65536.0);
            auto featureDistance=[&](float x,float z) {
                const double dx=double(Fixed::fromFloat(x).v)-double((*impact)[0]);
                const double dy=double(ground)-double((*impact)[1]);
                const double dz=double(Fixed::fromFloat(z).v)-double((*impact)[2]);
                return int(int64_t(std::sqrt(dx*dx+dy*dy+dz*dz))>>16);
            };
            int featureMismatches=0,hitRocks=0,missedRocks=0,heightDecides=0;
            for (const Prop& f:props) {
                const float fx=float(f.cx*16+8),fz=float(f.cz*16+8);
                const int d=featureDistance(fx,fz);
                const Feature* now=nullptr;
                for (const auto& g:w.features()) if (g.id==f.cz*256+f.cx && g.alive) now=&g;
                const bool touched=!now || now->type!=f.type || now->dmg>0 || now->dieLeft>0 || now->burn;
                const bool want=d<256;
                const double flat=std::hypot(double(Fixed::fromFloat(fx).v-(*impact)[0]),
                                             double(Fixed::fromFloat(fz).v-(*impact)[2]))/65536.0;
                std::printf("    %-5s at (%+d, %+d) from the impact: %.1f px flat, d=%3d %s%s\n",f.type==2 ? "tree" : "rock",
                            int(fx)-((*impact)[0]>>16),int(fz)-((*impact)[2]>>16),flat,d,
                            touched ? (now && now->burn ? "burning" : "destroyed") : "untouched",want==touched ? "" : " MISMATCH");
                featureMismatches+=want!=touched;
                heightDecides+=f.type==0 && flat<=256.0 && d>=256;
                if (f.type==0) (want ? hitRocks : missedRocks)++;
                if (f.type==2 && want) check(now && now->burn,"the firestarter nuke lights a flamable tree in its area");
            }
            check(hitRocks>=2 && missedRocks>=2 && heightDecides>=1,
                  "rocks stand inside and outside aoe/2, one inside flat but outside in 3D");
            check(featureMismatches==0,"a feature is hit when its 3D distance from the impact is under aoe>>1");
            if (corpse) {
                const int anchorX=footprintOrigin(Fixed::fromFloat(bodyX),solar->footX);
                const int anchorZ=footprintOrigin(Fixed::fromFloat(bodyZ),solar->footZ);
                // Each of its cells in the window is measured from its own point,
                // cell*16 + footprint*8 (0x49a491 -> 0x421eb0): the nearest decides.
                const int c0x=((*impact)[0]>>16)/16-17,c1x=((*impact)[0]>>16)/16+17;
                const int c0z=((*impact)[2]>>16)/16-17,c1z=((*impact)[2]>>16)/16+17;
                int d=1<<30;
                for (int z=anchorZ;z<anchorZ+solar->footZ;++z) for (int x=anchorX;x<anchorX+solar->footX;++x)
                    if (x>=c0x && x<c1x && z>=c0z && z<c1z)
                        d=std::min(d,featureDistance(float(x*16+solar->footX*8),float(z*16+solar->footZ*8)));
                bool heaped=false;
                for (const auto& g:w.features()) if (g.alive && g.type==1 && g.id==anchorZ*256+anchorX) heaped=true;
                std::printf("    wreck nearest cell point d=%d: %s\n",d,heaped ? "now a heap" : "standing");
                check(heaped==(d<256),"a wreck in the blast is destroyed to its heap");
            }
        }
    }
    // A nuke shot down on its cruise leg bursts 700 px up (burstTaShot ->
    // applyHit at the missile's head): 0x49a120 measures every feature in 3D,
    // with no exemption for the cell under the burst, so the rocks along its
    // path -- the one under the burst too -- all stand. A first flight finds the
    // burst cell; the same salvo again puts a block of rocks round it.
    {
        auto intercept=[&](World& w,std::optional<std::pair<int,int>> rocksAt) {
            setup(w,registry);
            FeatType rock;rock.name="rock";rock.hp=1000;rock.blocking=true;rock.reclaimable=true;rock.deadType=1;
            FeatType heap;heap.name="heap";heap.hp=100000;heap.reclaimable=true;
            w.setFeatureTypes({rock,heap});
            if (rocksAt) for (int z=rocksAt->second-6;z<=rocksAt->second+6;++z)
                for (int x=rocksAt->first-6;x<=rocksAt->first+6;++x)
                    w.addFeature(z*256+x,float(x*16+8),float(z*16+8),10,1,1,true,0);
            const int s=w.spawn(silo,600,600,0.f,0);
            const int a=w.spawn(armamd,3000,3000,0.f,1);
            w.tick(kTick);
            w.unit(a)->stock[0]=1;w.unit(s)->stock[0]=1;
            w.suppress(s,3400,3400,false);
            std::optional<std::array<int32_t,3>> burst;
            for (int t=0;t<2400 && !burst;++t) {
                w.tick(kTick);
                for (const auto& h:w.hits()) if (h.weapon==&nuke && h.position) burst=*h.position;
            }
            check(burst.has_value() && w.unit(a)->stock[0]==0,"the anti-nuke shoots the nuke down");
            return burst;
        };
        World first;
        const auto seen=intercept(first,std::nullopt);
        World w;
        const auto burst=seen ? intercept(w,std::pair{((*seen)[0]>>16)/16,((*seen)[2]>>16)/16}) : std::nullopt;
        const size_t rocks=w.features().size();
        if (burst) {
            const int bx=((*burst)[0]>>16)/16,bz=((*burst)[2]>>16)/16;
            int hurt=0;
            bool under=false;
            for (const auto& f:w.features()) {
                if (!f.alive || f.type!=0 || f.dmg) ++hurt;
                if (f.id==bz*256+bx) under=f.alive && f.type==0 && f.dmg==0;
            }
            std::printf("  intercepted at (%d, %d, %d), cell (%d, %d): %d of %zu rocks hurt\n",(*burst)[0]>>16,
                        (*burst)[1]>>16,(*burst)[2]>>16,bx,bz,hurt,rocks);
            check(((*burst)[1]>>16)-60>256,"it bursts more than aoe>>1 above the ground");
            check(under,"the rock in the cell under the burst stands untouched");
            check(hurt==0,"and so does every rock round it");
        }
    }

    // The feature side cell by cell, on bursts at chosen points (r = 256 for
    // the nuke): the impact (2008, 60, 2008) is in cell c = 125.
    {
        const int c=125;
        const int32_t ground=60<<16;
        const std::array<int32_t,3> centre{(c*16+8)<<16,ground,(c*16+8)<<16};
        FeatType rock;rock.name="rock";rock.hp=1000;rock.blocking=true;
        FeatType big=rock;big.name="big";big.fx=big.fz=5;
        FeatType mid=rock;mid.name="mid";mid.fx=mid.fz=3;
        FeatType hard=rock;hard.name="hard";hard.hp=100000;
        FeatType tough=mid;tough.name="tough";tough.hp=2*int(nuke.damage)-1;
        auto world=[&](World& w) {
            setup(w,registry);
            w.setFeatureTypes({rock,big,mid,hard,tough});
            w.setMapPlacementFeatures(std::vector<uint16_t>(256*256,0xffff),{});
        };
        auto put=[&](World& w,int x,int z,int type) {
            const int f=type==1 ? 5 : type==2 || type==4 ? 3 : 1;
            w.addFeature(z*256+x,float(x*16+f*8),float(z*16+f*8),10,f,f,true,type);
            return z*256+x;
        };
        auto standing=[&](const World& w,int id) {
            const Feature* f=w.feature(id);
            return f && f->alive && f->dmg==0;
        };
        {
            World w;world(w);
            // A 5x5 with its head at (c-18, c), outside the window (c-17..c+16):
            // its centre is 258 px off, its tail cell (c-17, c)'s point
            // (1768, 2040) 242 px. A 3x3 at (c, c-17): head point 256.5 px off,
            // tail (c, c-16)'s 240.5. A 3x3 at (c+15, c), whose nearest point
            // in the window (its head's) is 256 px off.
            const int outside=put(w,c-18,c,1),past=put(w,c,c-17,2),beyond=put(w,c+15,c,2);
            RetailReplayProbe::blast(w,nuke,centre,0);
            check(!w.feature(outside)->alive,
                  "a 5x5 whose head is outside the window is hit through its tail cell's point");
            check(!w.feature(past)->alive,"a 3x3 whose centre is past r is hit through a tail cell's point");
            check(standing(w,beyond),"a 3x3 whose every point is r or more away stands");
        }
        {
            // The window's far edges are exclusive (0x49a200 / 0x49a65e): aoe 60
            // (r = 30) at x = 2015, cell 125, covers cells 123..126. A rock in
            // 127 is 25 px off and stands; one in 126, 9 px off, goes.
            World w;world(w);
            Weapon small=nuke;small.aoe=60;
            const int far=put(w,c+2,c,0),near=put(w,c+1,c,0);
            RetailReplayProbe::blast(w,small,{2015<<16,ground,(c*16+8)<<16},0);
            check(standing(w,far),"a rock in the row past the window's far edge stands, though under r");
            check(!w.feature(near)->alive,"one inside the window under r is hit");
        }
        {
            // A burst 300 px up over a rock (a nuke shot down low, flak at an
            // aircraft): nothing. An aoe-0 hit on a rock's own point: retail's
            // area pass has r = 0 and spares it, but the engine's impact-cell
            // hit (net 428, an owner's deviation) takes it down.
            World w;world(w);
            const int under=put(w,c,c,0),struck=put(w,c+40,c,0);
            RetailReplayProbe::blast(w,nuke,{centre[0],ground+(300<<16),centre[2]},0);
            Weapon pin=nuke;pin.aoe=0;
            RetailReplayProbe::blast(w,pin,{((c+40)*16+8)<<16,ground,(c*16+8)<<16},0);
            check(standing(w,under),"a nuke bursting 300 px over a rock leaves it standing");
            check(!w.feature(struck)->alive,"an aoe-0 burst on a rock's own point hits it (the impact-cell hit)");
        }
        // The 64-head list (0x49a5ce..0x49a60e): a 3x3 whose nine cells are
        // all under r takes one hit while the list has room; behind 64 other
        // features hit first (rows c-3..c-1 come first) it takes one per
        // cell and dies.
        for (const int others:{0,63,64}) {
            World w;world(w);
            int placed=0;
            for (int z=c-3;z<=c-1 && placed<others;++z)
                for (int x=c-12;x<=c+12 && placed<others;++x) { put(w,x,z,3);++placed; }
            const int id=put(w,c,c+5,4);
            RetailReplayProbe::blast(w,nuke,centre,0);
            const Feature* f=w.feature(id);
            const bool once=f && f->alive && f->dmg==int(nuke.damage);
            std::printf("  3x3 behind %d others: %s (dmg %d)\n",others,f && f->alive ? "stands" : "destroyed",
                        f ? f->dmg : -1);
            check(others<64 ? once : f && !f->alive,others<64
                  ? "a feature met in several cells is hit once while the 64-head list has room"
                  : "past 64 heads remembered, it is hit once per cell met");
        }
    }

    // Aircraft (0x49a214..0x49a24e: each cell's air word, +2, after its ground
    // word): an armfig at cruise height is met through the air grid and takes
    // damage x the fraction of its 3D box distance; a ground burst within r of
    // it flat but r or more away in 3D leaves it whole.
    {
        auto fighter=*registry.find("armfig");fighter.maxHp=30000;fighter.healTime=0;
        World w;setup(w,registry);
        const int a=w.spawn(&fighter,1000,1000,0.f,1);
        w.order(a,3800,1000,false);
        for (int t=0;t<150;++t) w.tick(kTick);
        const int32_t ground=60<<16;
        const Unit* u=w.unit(a);
        const int alt=(u->flightY.v-ground)>>16;
        std::printf("  armfig at (%.0f, %d, %.0f), %d px over the ground\n",u->x.toFloat(),u->flightY.v>>16,
                    u->z.toFloat(),alt);
        check(u->flightGroundMode==2 && alt>32,"the armfig cruises");
        // A ground burst `gap` px east of its box: the test's own distance, in doubles.
        auto burstEast=[&](int gap) {
            const Unit& f=*w.unit(a);
            const std::array<int32_t,3> at{f.x.v+(fighter.footX<<19)+(gap<<16),ground,f.z.v};
            const double dx=double(at[0])-double(f.x.v+(fighter.footX<<19));
            const double dy=double(f.flightY.v)-double(ground);
            const int d=int(int64_t(std::sqrt(dx*dx+dy*dy))>>16);
            const Fixed before=f.hp;
            RetailReplayProbe::blast(w,nuke,at,0);
            const int lost=(before-w.unit(a)->hp).floorInt();
            const int want=d<256 ? int(double(nuke.damageVs(&fighter))*double(retailSplashFraction(d,256,nuke.edge))) : 0;
            std::printf("    ground burst %d px east of its box: d=%d, lost %d, want %d\n",gap,d,lost,want);
            return std::pair{d,lost==want};
        };
        const int inGap=alt<200 ? int(std::sqrt(200.0*200.0-double(alt)*alt)) : 0;
        const auto [dIn,okIn]=burstEast(inGap);
        check(dIn<256 && okIn,"an aircraft within r in 3D takes damage x the fraction of its box distance");
        const int outGap=alt<256 ? int(std::ceil(std::sqrt(256.0*256.0-double(alt)*alt)))+1 : 0;
        const auto [dOut,okOut]=burstEast(outGap);
        check(outGap<256 && dOut>=256 && okOut,"one within r flat but r or more away in 3D takes nothing");
    }
    // The engine's AI levels (Player::safeNukes): an AI silo's auto-fired nuke takes
    // only a target whose blast (areaofeffect + 160 px) reaches none of its side.
    // The sweep sees the target on radar through a Targeting Facility (0x40ad80).
    {
        const UnitType* solar=registry.find("armsolar");
        const UnitType* rad=registry.find("armrad");
        const UnitType* targ=registry.find("armtarg");
        auto launches=[&](bool safe,bool ownNear) {
            World w;setup(w,registry);
            w.player(0).automaticGates=true;
            w.player(0).safeNukes=safe;
            const int s=w.spawn(silo,600,600,0.f,0);
            w.spawn(rad,1200,1200,0.f,0);
            w.spawn(targ,600,1200,0.f,0);
            w.spawn(solar,2200,2000,0.f,1);
            if (ownNear) w.spawn(solar,2300,2000,0.f,0);
            w.unit(s)->stock[0]=1;w.unit(s)->fireState=2;
            bool fired=false;
            for (int t=0;t<900 && !fired;++t) { w.tick(kTick);fired=nukeShot(w,s)!=nullptr; }
            return fired;
        };
        check(launches(true,false),"safe nukes: an AI silo launches at an enemy far from its own side");
        check(!launches(true,true),"safe nukes: never at one with its own unit inside the blast");
        check(launches(false,true),"without the rule (RETAIL levels) it launches there, as retail does");
    }

    std::printf("%s (%d failure%s)\n",failures?"FAILED":"OK",failures,failures==1?"":"s");
    return failures?1:0;
}
