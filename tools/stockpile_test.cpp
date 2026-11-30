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
//   stockpile_test <retail-install-dir>
#include "hpi/hpi.h"
#include "net/lockstep.h"
#include "sim/matchsetup.h"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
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
        check(w.queuedStock(*w.unit(s),0)==2 && w.unit(s)->orders.size()==1,
              "two clicks queue two stock on one BuildWeapon mission");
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
        check(w.unit(s)->orders.empty() && w.queuedStock(*w.unit(s),0)==0,"the mission ends with its count built");

        // Unqueue.
        applyCommand(w,registry,c);applyCommand(w,registry,c);applyCommand(w,registry,c);
        ta::net::Command un=c;un.kind=ta::net::Cmd::Unqueue;
        applyCommand(w,registry,un);
        check(w.queuedStock(*w.unit(s),0)==2,"a right click takes one queued stock back");
        un.targetId=5;applyCommand(w,registry,un);
        check(w.unit(s)->orders.empty(),"taking back more than is queued removes the mission");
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
        check(w.unit(s)->orders.empty(),"the rest goes with the next");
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
        check(w.unit(solar)->orders.empty(),"a unit without a stockpile weapon takes no BuildWeapon");
    }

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

    // Interceptors.
    struct Case { const char* label; float amdX,amdZ; bool intercepts; };
    for (const Case& k:{Case{"an armamd whose coverage holds the target point",3000,3000,true},
                        Case{"an armamd whose coverage does not",600,3400,false}}) {
        World w;setup(w,registry);
        const int s=w.spawn(silo,600,600,0.f,0);
        const int target=w.spawn(registry.find("armsolar"),3400,3400,0.f,1);
        const int amd=w.spawn(registry.find("armamd"),k.amdX,k.amdZ,0.f,1);
        w.tick(kTick);
        w.unit(s)->stock[0]=1;
        w.unit(amd)->stock[0]=1;
        w.attack(s,target,false);
        uint32_t chasedSerial=0,nukeSerial=0;
        bool rocket=false;
        for (int t=0;t<2000;++t) {
            w.tick(kTick);
            for (const auto& p:w.projectiles()) {
                if (p.fromId==s && !nukeSerial) nukeSerial=p.serial;
                if (p.fromId==amd) { rocket=true;chasedSerial=p.targetShot; }
            }
        }
        const Unit* t=w.unit(target);
        const bool targetWhole=t && t->alive() && t->hp>=Fixed::fromInt(t->type->maxHp);
        std::printf("  %s: rocket %d chasing %u (nuke %u), amd stock %d, target whole %d\n",k.label,int(rocket),
                    chasedSerial,nukeSerial,int(w.unit(amd)->stock[0]),int(targetWhole));
        if (k.intercepts) {
            check(rocket && chasedSerial && chasedSerial==nukeSerial,
                  std::string(k.label)+": launches a rocket that chases the nuke");
            check(w.unit(amd)->stock[0]==0,std::string(k.label)+": spends its stock");
            check(targetWhole,std::string(k.label)+": the nuke is destroyed before it lands");
        } else {
            check(!rocket && w.unit(amd)->stock[0]==1,std::string(k.label)+": never fires");
            check(!targetWhole,std::string(k.label)+": the nuke lands");
        }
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
