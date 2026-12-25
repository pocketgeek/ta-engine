// Landing must not turn ordinary flyers into powered-down combat units.
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include "sim/retailaim.h"
#include "sim/taweapons.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <optional>
#include <bit>

namespace ta::sim { struct RetailReplayProbe {
    static void capture(World& w,int id,int owner) {w.captureUnit(*w.unit(id),owner);}
    static void impact(World& w,const Weapon& weapon,int from,int target) {
        const auto* source=w.unit(from);auto* victim=w.unit(target);
        w.applyHit(weapon,victim->x.toFloat(),victim->z.toFloat(),source->player,from,victim);
    }
    // An impact at a 16.16 point, as a projectile's collision reports it.
    static void blast(World& w,const Weapon& weapon,std::array<int32_t,3> point,int player,int struck=0) {
        w.applyHit(weapon,Fixed::raw(point[0]).toFloat(),Fixed::raw(point[2]).toFloat(),player,0,
                   struck ? w.unit(struck) : nullptr,point);
    }
    static bool badTarget(World& w,int id,int slot,int target) {
        return w.slotBadTarget(*w.unit(id),slot,*w.unit(target));
    }
    static bool autoAllowed(World& w,int id,int target,bool forced) {
        return w.retailIssueAutoAttackAllowed(*w.unit(id),target,forced);
    }
    static uint32_t moveRate(World& w,int id) {
        const auto* script=w.unitScript(id);
        return script ? script->movementRate : ~0u;
    }
}; }


int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=ta::hpi::mountRetailRoot(argv[1]);
    int failures=0;
    auto check=[&](bool ok,const char* label) {
        std::printf("[%s] %s\n",ok?"PASS":"FAIL",label);
        if (!ok) ++failures;
    };
    {
        ta::sim::TypeRegistry registry;ta::sim::setupRegistry(registry,vfs);
        // A Roach (corroach: kamikaze, no weapon) keeps its authored death
        // explosion (explodeas CRAWL_BLASTSML): killed beside an enemy, it
        // hurts it once Dying ends. (Its ATTACK_KAMIKAZE run is not ported.)
        {
            const auto* rat=registry.find("corroach");
            auto victim=*registry.find("armpw");victim.maxHp=25000;victim.healTime=0;
            victim.maxVel={};victim.weapon.damage=0;victim.weapons.clear();
            ta::sim::World world;
            world.setTerrain(std::vector<uint8_t>(128*128,100),128,128,20);world.buildNavClasses(registry);
            const int from=world.spawn(rat,1000,1000,0,0),target=world.spawn(&victim,1040,1000,0,1);
            world.tick(1.f/30);
            world.unit(from)->hp={};world.tick(1.f/30);
            for(int tick=0;tick<600 && world.unit(from)->deathPending;++tick)world.tick(1.f/30);
            check(world.unit(target)->hp<ta::sim::Fixed::fromInt(victim.maxHp),
                  "a weaponless Roach retains its authored death explosion");
        }

        {
            ta::sim::World world;
            world.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            world.buildNavClasses(registry);
            const auto* type=registry.find("armfig");
            const int id=world.spawn(type,1000,1000,0,0);
            world.order(id,1800,1600,false);
            bool leaned=false,retained=false;
            for(int tick=0;tick<120;++tick) {
                world.tick(1.f/30.f);
                const auto& unit=*world.unit(id);
                leaned=leaned || unit.groundRoll!=0 || unit.groundPitch!=0;
                retained=retained || unit.flightAcceleration!=std::array<int32_t,3>{};
            }
            check(leaned && retained,"a flying fighter gets authoritative acceleration-driven attitude");
        }
        // TA's ordinary line-of-sight shots (Kbots, vehicles, a hovercraft):
        // a slot 0 the engine classes as plain straight.
        for(const char* name:{"armpw","armflash","armrock","corstorm","armmav","armanac"}) {
            const auto* definition=registry.find(name);
            if(!definition || definition->weapons.empty() ||
               !(definition->weapons[0].hasTaFlag(0) || definition->weapons[0].hasTaFlag(20))) {
                check(false,"straight roster definition exists with a straight slot 0");continue;
            }
            auto type=*definition;
            const bool naval=type.minWaterDepth>0;
            auto victim=*registry.find(naval ? "corpt" : "corak");victim.maxHp=25000;victim.healTime=0;
            victim.maxVel={};victim.weapon.damage=0;victim.weapons.clear();
            ta::sim::World world;
            world.setTerrain(std::vector<uint8_t>(128*128,naval ? 20 : 100),128,128,naval ? 100 : 20);
            world.buildNavClasses(registry);
            const int from=world.spawn(&type,1000,1000,0,0),target=world.spawn(&victim,1180,1000,0,1);
            world.setStartResources(0,100000,100000);world.attack(from,target,false);
            bool launched=false,hit=false,moved=false;
            for(int tick=0;tick<900 && !hit;++tick) {
                world.tick(1.f/30.f);
                // A selfprop rocket (armrock, corstorm) flies TotalA.exe's
                // selfprop motion, which takes precedence over the
                // line-of-sight one (docs/retail-data.md 3.3, rule 1); a
                // line-of-sight shot flies rule 2 (taLineOfSight).
                for(const auto& shot:world.projectiles())if(shot.fromId==from && (shot.taSelfProp || shot.taLineOfSight)) {
                    launched=true;moved=moved || shot.age>0;
                }
                hit=world.unit(target)->hp<ta::sim::Fixed::fromInt(victim.maxHp) || world.unit(target)->incapacitated();
            }
            std::printf("straight balance=%s unit=%s launched=%d moved=%d hit=%d hash=%016llx\n","standard",name,int(launched),int(moved),int(hit),
                static_cast<unsigned long long>(world.stateHash()));
            check(launched && moved && hit,"shipped ordinary LOS weapon flies and hits through live combat");
        }
        std::vector<std::string> flyers;
        for (const auto& [id,type]:registry.types())
            if (type.canFly && !type.onOffable && type.weapon.damage>0) flyers.push_back(id);
        std::sort(flyers.begin(),flyers.end());
        for (const auto& name:flyers) for (int order=0;order<3;++order) {
            ta::sim::World world;
            world.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            world.buildNavClasses(registry);
            const auto* type=registry.find(name);
            if (!type) { ++failures;continue; }
            int flyer=world.spawn(type,1000,1000,0,0);
            world.order(flyer,1200,1000,false);
            // Exercise the actual VTOL standby/landing controller, not a manually
            // cleared active flag: this is what made already-landed flyers fail.
            for (int tick=0;tick<1800 && world.unit(flyer)->active;++tick)
                world.tick(1.f/30.f);
            if (type->vtolStandby)
                check(!world.unit(flyer)->active,"landing runs the retail deactivation callback");
            for (int tick=0;tick<300;++tick) world.tick(1.f/30.f);
            auto victim=*registry.find("corak");victim.maxHp=30000;victim.healTime=0;victim.weapon.damage=0;victim.weapons.clear();
            const float x=world.unit(flyer)->x.toFloat(),z=world.unit(flyer)->z.toFloat();
            const float distance=order==0 ? std::min(200.f,float(type->weapon.range)*0.5f) : 1000.f;
            victim.maxVel={};
            world.setStartResources(0,100000,100000);
            int target=world.spawn(&victim,x+distance,z,0,1);
            if (order==1) world.attackMove(flyer,x+distance,z,false);

            if (order==2) world.attack(flyer,target,false);
            bool fired=false,attacked=false,seen=false;
            for (int tick=0;tick<1200 && !fired;++tick) {
                world.tick(1.f/30.f);
                fired=world.unit(flyer)->justFired;
                const auto& o=world.unit(flyer)->orders;
                attacked=attacked || (!o.empty() && o.front().targetId==target);
                seen=seen || world.playerSees(0,*world.unit(target));
            }
            std::printf("balance=%s unit=%s order=%d fired=%d attacked=%d seen=%d\n","standard",
                        name.c_str(),order,int(fired),int(attacked),int(seen));
            // TA's bombs are commandfire (never swept or picked; only an
            // explicit order fires them) and its torpedoes waterweapon: a
            // flyer with no other weapon leaves a ground enemy alone unless
            // ordered to attack it (the Thunder, Shadow, Lancet, Titan).
            // The engine's fight-move (order 1) is such an order for a bomb: its
            // scan runs on every fire state and picks for the bomb slot, so a
            // Thunder or a Shadow, Hold Fire as shipped, bombs on a fight-move.
            bool autoWeapon=false,bombs=false;
            for (const auto& weapon:type->weapons) {
                autoWeapon|=!weapon.commandFire && !weapon.waterWeapon && !weapon.toAir;
                bombs|=weapon.kind==ta::sim::Weapon::Kind::Dropped;
            }
            if (order==1 && !autoWeapon && bombs) {
                check(attacked && fired,"a bomb-only flyer on a fight-move bombs the ground enemy it passes");
                continue;
            }
            if (order<2 && !autoWeapon) {
                check(!attacked && !fired,"a flyer with only command-fire or water weapons leaves a ground enemy alone");
                continue;
            }
            // Idle on Hold Position (standingunitorder 1), VTOL_Standby's
            // 4d7de0(unit, found, 0, 0, 1, 0) refuses: the flyer stays landed
            // and only its sweep slots may take the target.
            if (order==0 && world.unit(flyer)->moveState==0) {
                check(!attacked,"an idle flyer on Hold Position puts no attack in");
                continue;
            }
            // Its scan and sweep take only an enemy its player sees: a landed
            // flyer whose sight falls short of the target leaves it alone.
            if (order==0 && !seen) {
                check(!attacked && !fired,"an idle flyer leaves an enemy its player cannot see");
                continue;
            }
            // A very short authored maneuver leash intentionally refuses this
            // idle target. Explicit orders override it.
            if (order==0 && world.unit(flyer)->moveState==1 && type->leash>0 && distance>type->leash) {
                check(!fired,"automatic attack respects the authored maneuver leash");
                continue;
            }
            // A fight-move's pick is the move's own scan (4d8370), which runs
            // the picker on the scanning slot alone (519ac0: a switcher's
            // selected one): a scanning slot that does nothing to the target
            // leaves it, as retail's would.
            // The stride scan it used to rely on weighed every weapon.
            if (order==1 && !type->weapons.empty() && type->weapons[0].damageVs(&victim)<=0) {
                check(!attacked,"a fight-move leaves a target its scanning slot cannot hurt");
                continue;
            }
            check(fired,"landed flyer can acquire, Move Fight, and directly attack");
        }
        // TotalA.exe's AirToGroundHover (0x413470) holds two thirds of slot 0's
        // range from the target, 45 degrees either side of the bearing in turn
        // (0x4139ad), at cruisealt (0x44e6c0). Between two holds a quarter turn
        // apart it passes 0.71 of that off the target. Keep targets alive so
        // these checks cover settling, backing away, altitude and pursuit.
        for (const auto& name:flyers) {
            auto type=*registry.find(name);
            if (!type.hoverAttack && !type.weapon.hoverAttack) continue;
            for (bool close:{false,true}) {
                ta::sim::World w;
                // (Kingdoms' weapon-level hoverattackdistance/altitude override
                // case is gone: no TA weapon carries those keys.)
                const bool overrides=false;
                const int ground=overrides?240:100;
                w.setTerrain(std::vector<uint8_t>(256*256,overrides?230:100),256,256,overrides?240:20);
                auto victim=*registry.find("corak");victim.maxHp=30000;   // Fixed is 16.16: anything above 32767 overflows (UB; wraps on Linux, saturates to a corpse on MinGW)
                victim.healTime=0;
                victim.weapon.damage=0;victim.weapons.clear();
                for (auto& weapon:type.weapons) weapon.damage=1;
                if (overrides) {
                    type.weapons.front().hoverAttackDistance=88;
                    type.weapons.front().hoverAttackAltitude=300;
                }
                type.weapon=type.weapons.front();
                const int a=w.spawn(&type,1500,1500,0,0);
                const int b=w.spawn(&victim,close?1520:2500,1500,0,1);
                w.setStartResources(0,100000,100000);w.attack(a,b,false);
                for (int tick=0;tick<1500;++tick) w.tick(1.f/30.f);
                const auto* u=w.unit(a);const auto* t=w.unit(b);
                const auto& weapon=type.weapons.front();
                const int distance=int(weapon.range)*2/3;
                const int altitude=type.cruiseAlt;
                const auto settled=[&](float r) { return r>0.65f*float(distance) && r<float(distance)+20; };
                const float radius=ta::sim::fxLen(u->x-t->x,u->z-t->z).toFloat();
                std::printf("hover unit=%s close=%d distance=%.2f wanted=%d height=%.2f wanted=%d\n",
                    name.c_str(),int(close),radius,distance,u->flightY.toFloat(),std::min(511,ground+altitude));
                check(settled(radius),"hover flyer settles two thirds of its range off (0x4139e0)");
                check(std::abs(u->flightY.toFloat()-std::min(511,ground+altitude))<8,
                      "hover flyer holds at cruisealt (0x44e6c0) and remains airborne");
                check(u->flightGroundMode==2 && !u->orders.empty(),"hover arrival preserves attack order");
                const float previousZ=t->z.toFloat();
                w.order(b,t->x.toFloat(),previousZ+150,false);
                for (int tick=0;tick<900;++tick) w.tick(1.f/30.f);
                u=w.unit(a);t=w.unit(b);
                check(t->z.toFloat()>previousZ+100,"pursuit fixture target actually moved");
                check(settled(ta::sim::fxLen(u->x-t->x,u->z-t->z).toFloat()),
                      "hover flyer follows a moving target");
            }
        }
        // A flyer without hover attack does not stop to shoot a target that
        // cannot fly: its mission, TotalA.exe's AirToGround (0x412710), flies
        // attack runs. It closes on the target (a controller of radius slot
        // 0's range on it, stage 2), then flies on past it, along its own line
        // through the target, 3 x that range, radius 128..255 (stage 3,
        // 0x412ab4; the stage reads 4 once it is installed), turns 90 degrees
        // and comes round again. An A.K. beside the target shoots at it as it
        // crosses (reported).
        for (const auto& name:flyers) {
            auto type=*registry.find(name);
            if (type.hoverAttack || type.weapon.hoverAttack) continue;
            for (auto& weapon:type.weapons) { weapon.damage=1;weapon.aoe=0; }
            type.weapon=type.weapons.front();
            type.maxHp=30000;type.healTime=0;   // Fixed is 16.16: keep hp below 32768
            auto dummy=*registry.find("corak");dummy.maxHp=30000;dummy.healTime=0;
            dummy.maxVel={};dummy.weapon.damage=0;dummy.weapons.clear();
            const auto& shooter=*registry.find("corak");
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            const int ground=w.spawn(&dummy,2300,2000,0,0),flyer=w.spawn(&type,2300,2600,0,1);
            const int gunner=w.spawn(&shooter,2150,2000,0,0);

            w.attack(flyer,ground,false);
            const float range=type.weapons.front().range;
            const auto* g=w.unit(ground);
            int held=0,runs=0,onLine=0,shots=0,hits=0;bool near=false,fired=false;
            std::optional<ta::sim::RetailFlightGoal> last;
            for (int tick=0;tick<1800;++tick) {
                if (tick==120) w.attack(gunner,flyer,false);   // WEAPON1, the A.K.'s laser
                const auto* before=w.unit(flyer);
                const int32_t x=before->x.v,y=before->flightY.v,z=before->z.v;
                w.tick(1.f/30.f);
                const auto* u=w.unit(flyer);
                if (u->orders.empty() || u->orders.front().targetId!=ground) break;
                if (u->flightGroundMode==2 && u->x.v==x && u->flightY.v==y && u->z.v==z) ++held;
                near=near || ta::sim::fxLen(u->x-g->x,u->z-g->z).toFloat()<=range/2;
                fired=fired || u->firedWeapons;
                if (w.unit(gunner)->firedWeapons&1) ++shots;
                for (const auto& hit:w.hits())
                    if (hit.weapon==&shooter.weapons.front() && hit.victimId==flyer) ++hits;
                const auto& order=u->orders.front();
                const auto& goal=order.flightGoal;
                const bool installed=goal && (!last || last->point.x!=goal->point.x || last->point.z!=goal->point.z);
                if (installed && order.mission.stage==4 && goal->radius>=128) {
                    // A run point: from where the flyer stood, through the target.
                    ++runs;
                    const double gx=(goal->point.x-g->x.v)/65536.0,gz=(goal->point.z-g->z.v)/65536.0;
                    const double fx=(g->x.v-x)/65536.0,fz=(g->z.v-z)/65536.0;
                    const double past=std::hypot(gx,gz);
                    const double lo=3*range,hi=3*range;
                    const double turn=std::abs(std::atan2(gx*fz-gz*fx,gx*fx+gz*fz));
                    onLine+=past>=lo-3 && past<=hi+3 && turn<0.035 && goal->radius<=255;
                }
                if (goal) last=*goal; else last.reset();
            }
            std::printf("attack runs balance=%s unit=%s runlength=%d range=%.0f held=%d near=%d runs=%d on line=%d fired=%d"
                " A.K. shots=%d hits=%d\n","standard",name.c_str(),int(type.attackRunLength),range,
                held,int(near),runs,onLine,int(fired),shots,hits);
            check(held==0,"a flyer attacking a ground target never holds still");
            check(near,"its runs carry it within half its range of the target");
            // A bomber's slot 0 is Dropped: its run points come from the bomb
            // run (a 960 px goal radius, points 200..970 px past the target),
            // not the AirToGround run measured here.
            const bool bomber=type.weapons.front().kind==ta::sim::Weapon::Kind::Dropped;
            check(runs>0 && (bomber || onLine==runs),"every run point lies past the target on the flyer's line through it");
            check(fired,"it fires during its runs");
        }
        // Engine deviation (owner's call 2026-11-15): a flyer on attack runs
        // re-aims each script-timed release (World::fire). Retail launches
        // from the angles its readiness gate froze about 15 ticks earlier, so
        // a closing flyer's shot landed long and a turning one's wide
        // (docs/retail-engine.md "Attack runs", measured on the Kingdoms
        // Gryphon). Real weapons against a dummy topped up every tick:
        // shots, direct hits and damage are reported for each, and most of
        // a Hawk's (armhawk, Guided Missiles) shots must strike it.
        for (const auto& name:flyers) {
            auto type=*registry.find(name);
            if (type.hoverAttack || type.weapon.hoverAttack) continue;
            type.maxHp=30000;type.healTime=0;
            auto dummy=*registry.find("corak");dummy.maxHp=30000;dummy.healTime=0;
            dummy.maxVel={};dummy.weapon.damage=0;dummy.weapons.clear();
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            const int ground=w.spawn(&dummy,2300,2000,0,0),flyer=w.spawn(&type,2300,2600,0,1);

            w.attack(flyer,ground,false);
            const auto* hp=w.unit(ground);
            int shots=0,hits=0;double damage=0;
            for (int tick=0;tick<3600;++tick) {
                w.unit(ground)->hp=ta::sim::Fixed::fromInt(dummy.maxHp);
                w.tick(1.f/30.f);
                const auto* u=w.unit(flyer);
                if (!u || u->orders.empty() || u->orders.front().targetId!=ground) break;
                shots+=std::popcount(u->firedWeapons);
                damage+=dummy.maxHp-hp->hp.toFloat();
                for (const auto& hit:w.hits())
                    if (hit.victimId==ground && hit.weapon>=type.weapons.data() &&
                        hit.weapon<type.weapons.data()+type.weapons.size()) ++hits;
            }
            std::printf("attack-run aim balance=%s unit=%s shots=%d hits=%d damage=%.0f\n","standard",name.c_str(),shots,hits,damage);
            if (name=="armhawk")
                check(shots>=8 && hits*2>shots,"a Hawk on attack runs strikes the target with most of its shots");
        }
        // Retail turns the body toward the point a slot aims at (52fe30): the
        // led SweetSpot (51aa50) for every class but melee. A pivoting ground
        // unit's mover turns to that request at rest, and 52fff0 gates on it;
        // World faced the target's centre. A Rocko (armrock, range 400) given
        // an instant turn (a TA Kbot's turnrate, ~1000 a tick, never catches a
        // crossing flyer's request) reaches its request every tick, and it moves first in each tick, so
        // its heading after a tick is the request made from the positions and
        // velocity read before it. Not before its weapon aims, though: after
        // a walk Attack_Chase gives the slot its target two ticks after the
        // stop, and the body faces from the tick after (World::tickCombat).
        // Those held ticks are not counted.
        auto nativeFrom=[](const std::array<int32_t,3>& origin,const std::array<int32_t,3>& point) {
            using ta::sim::Fixed;
            return uint16_t(ta::sim::retailDirection(
                Fixed::raw(std::bit_cast<int32_t>(uint32_t(origin[0])-uint32_t(point[0]))),
                Fixed::raw(std::bit_cast<int32_t>(uint32_t(origin[2])-uint32_t(point[2])))).v);
        };
        {
            auto flyerType=*registry.find("armpeep");flyerType.maxHp=30000;flyerType.healTime=0;
            flyerType.weapons.clear();flyerType.weapon={};
            auto gunner=*registry.find("armrock");
            gunner.turnRate=gunner.turnInPlaceRate=32767;
            // Only a weapon without turret=1 makes the body face (slotNeedsFacing:
            // TaAim::Direct). TA ships no such ground weapon that reaches a flyer (the
            // Rocko's KBOT_ROCKET is turret=1; the only non-turret direct ones are
            // torpedoes), so this Rocko's rocket is made a fixed, body-aimed one.
            gunner.weapons.front().taAim=ta::sim::Weapon::TaAim::Direct;
            const auto& gunnerWeapon=gunner.weapons.front();
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            const int shooter=w.spawn(&gunner,2000,2000,0,0),flyer=w.spawn(&flyerType,2300,1500,0,1);
            w.patrol(flyer,2300,2500);   // crossing the A.K.'s front at 300 px
            for (int tick=0;tick<240;++tick) w.tick(1.f/30.f);
            w.attack(shooter,flyer,false);
            int aiming=0,led=0,centre=0;
            for (int tick=0;tick<900;++tick) {
                const auto* s=w.unit(shooter);const auto* f=w.unit(flyer);
                const std::array<int32_t,3> origin{s->x.v,s->groundY.v,s->z.v},middle{f->x.v,f->flightY.v,f->z.v};
                const auto lead=ta::retailAimLead(origin,w.queryUnitScriptPoint(flyer,true),
                    {f->flightVelocity.x,f->flightVelocity.y,f->flightVelocity.z},
                    ta::retailAimSpeed(gunnerWeapon.projVel),gunnerWeapon.noLead);
                const uint16_t toLead=nativeFrom(origin,lead),toCentre=nativeFrom(origin,middle);
                const bool rest=s->speed==ta::sim::Fixed();
                const uint32_t simulated=w.tickCount();
                w.tick(1.f/30.f);
                s=w.unit(shooter);
                if (!rest || s->speed!=ta::sim::Fixed() ||
                    ta::sim::fxLen(f->x-s->x,f->z-s->z).toFloat()>gunnerWeapon.range) continue;
                if (!s->orders.empty() && simulated<=s->orders.front().attackAimTick) continue;
                ++aiming;
                const uint16_t heading=ta::sim::portHeadingToRetail(s->heading);
                led+=heading==toLead;centre+=heading==toCentre;
            }
            std::printf("facing balance=%s armrock vs crossing armpeep aiming=%d facing led=%d centre=%d\n","standard",aiming,led,centre);
            check(aiming>100 && led>=aiming-2,"a pivoting shooter faces the led SweetSpot of a moving flyer");
        }
        // A HOVERATTACK flyer's target controller (TotalA.exe 0x44e330, flags
        // 0xa3) heads it at the target's position (0x44e530: 0x48a980(unit,
        // target)), not its SweetSpot, and every stage-3 wake of
        // AirToGroundHover (0x4139ad) puts the hold two thirds of slot 0's
        // range from the target's position. An Arm Shipyard's (armsy)
        // SweetSpot sits 37 px off its centre, so the two are told apart. The
        // Brawler (armbrawl) is the hover attacker.
        {
            auto hoverer=*registry.find("armbrawl");hoverer.maxHp=30000;hoverer.healTime=0;
            for (auto& weapon:hoverer.weapons) { weapon.damage=1;weapon.dmgVs.clear();weapon.dmgVsIds.clear();weapon.aoe=0; }
            hoverer.weapon=hoverer.weapons.front();
            auto yard=*registry.find("armsy");yard.maxHp=30000;yard.healTime=0;
            yard.weapons.clear();yard.weapon={};
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            const int target=w.spawn(&yard,2000,2000,0,0),flyer=w.spawn(&hoverer,2000,2600,0,1);
            w.attack(flyer,target,false);
            const auto* b=w.unit(target);
            const std::array<int32_t,3> middle{b->x.v,b->groundY.v,b->z.v};
            const auto sweetSpot=w.queryUnitScriptPoint(target,true);
            int ticks=0,headed=0,refreshes=0,ringed=0;
            ta::sim::RetailFlightVector last{};
            for (int tick=0;tick<1200;++tick) {
                const auto* f=w.unit(flyer);
                const std::array<int32_t,3> from{f->x.v,f->flightY.v,f->z.v};
                w.tick(1.f/30.f);
                f=w.unit(flyer);
                // AirToGroundHover's ring: the target controller (flag 1), not
                // the stage-1 approach point.
                if (f->orders.empty() || !f->orders.front().flightGoal || !(f->orders.front().flightGoal->flags&1)) continue;
                const auto& order=f->orders.front();
                ++ticks;
                headed+=order.flightGoal->heading==nativeFrom(from,middle);
                const auto& point=order.flightGoal->point;
                if (point.x==last.x && point.z==last.z) continue;
                last=point;++refreshes;
                const float radius=std::hypot(float(point.x-middle[0])/65536.f,float(point.z-middle[2])/65536.f);
                // 2 range / 3 (0x4139e0), plus the point's fixed-point truncation.
                ringed+=std::abs(radius-float(int(hoverer.weapons.front().range)*2/3))<=0.05f;
            }
            const float offset=std::hypot(float(sweetSpot[0]-middle[0])/65536.f,float(sweetSpot[2]-middle[2])/65536.f);
            std::printf("hover controller balance=%s armbrawl vs armsy (SweetSpot %.1f px off) ticks=%d headed=%d"
                " refreshes=%d ringed=%d\n","standard",offset,ticks,headed,refreshes,ringed);
            check(offset>16 && ticks>1000 && headed==ticks,"a hover attacker heads at its target's position (0x44e530)");
            check(refreshes>10 && ringed==refreshes,"a hover attacker holds two thirds of its range from the target (0x4139e0)");
        }
        // The Brawler's hover is a jink between two holds, not a strafe round
        // the target. AirToGroundHover's stage 3 (TotalA.exe 0x4139ad..0x413a83)
        // runs on each arrival (0x20, posted by the navigator 0x490690 while
        // the target controller 0x44e5b0 has the flyer within 16 px,
        // 0x44e730(0x10)) and puts the next hold 45 degrees the other way round
        // the bearing it then has (+0x36 flipped), so the holds alternate
        // between two points 2 L sin(22.5) apart (L = 2 range / 3) and the
        // flyer runs back and forth between them, nose on the target. The
        // whole loop -- mission 0x413470, navigator 0x490690, controller
        // 0x44e330, VTOL mover 0x43d290, attitude 0x43d0d0 -- replayed on
        // TotalA.exe by tools/re/airhover_emu.py from the state this flyer has
        // at tick 200 matches World's next 599 ticks bit for bit (position,
        // heading, roll, pitch) when given this unit's maximum speed.
        {
            auto hoverer=*registry.find("armbrawl");hoverer.maxHp=30000;hoverer.healTime=0;
            for (auto& weapon:hoverer.weapons) { weapon.damage=1;weapon.dmgVs.clear();weapon.dmgVsIds.clear();weapon.aoe=0; }
            hoverer.weapon=hoverer.weapons.front();
            auto victim=*registry.find("corak");victim.maxHp=30000;victim.healTime=0;
            victim.weapons.clear();victim.weapon={};victim.maxVel={};
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            const int target=w.spawn(&victim,2000,2000,0,0),flyer=w.spawn(&hoverer,2000,2600,0,1);
            w.attack(flyer,target,false);
            const float length=float(int(hoverer.weapons.front().range)*2/3);
            const float chord=2.f*length*0.38268343f;   // 2 L sin(22.5 degrees)
            struct Hold { float x,z; int side; float fromLast; };   // fromLast: the flyer's distance from the last hold
            std::vector<Hold> holds;
            std::vector<std::array<float,2>> track;
            for (int tick=0;tick<1500;++tick) {
                const auto* before=w.unit(flyer);
                const float bx=before->x.toFloat(),bz=before->z.toFloat();
                w.tick(1.f/30.f);
                const auto* f=w.unit(flyer);const auto* t=w.unit(target);
                if (f->orders.empty() || !f->orders.front().flightGoal || !(f->orders.front().flightGoal->flags&1)) continue;
                const auto& o=f->orders.front();
                if (std::getenv("HOVER_EMU_DUMP") && tick>=200) {   // tools/re/airhover_emu.py's input and reference
                    const auto& n=f->flightNavigation;const auto& g=*o.flightGoal;
                    if (tick==200)
                        std::printf("DUMP %d %d %d %d %d %d %u %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n",
                            f->x.v-t->x.v,f->flightY.v,f->z.v-t->z.v,f->flightVelocity.x,f->flightVelocity.y,f->flightVelocity.z,
                            unsigned(ta::sim::portHeadingToRetail(f->heading)),f->speed.v,f->flightAcceleration[0],
                            f->flightAcceleration[1],f->flightAcceleration[2],n.destination.x-t->x.v,n.destination.y,
                            n.destination.z-t->z.v,n.velocity.x,n.velocity.y,n.velocity.z,g.point.x-t->x.v,g.point.y,
                            g.point.z-t->z.v,(o.airRunCount>>16)&1,o.airRunCount&0xffff,int(n.heading),f->baseSpeed.v);
                    else std::printf("RAW %d %d %d %u %u %u\n",f->x.v-t->x.v,f->flightY.v,f->z.v-t->z.v,
                        unsigned(ta::sim::portHeadingToRetail(f->heading)),unsigned(f->groundRoll),unsigned(f->groundPitch));
                }
                const float hx=o.flightGoal->point.x/65536.f-t->x.toFloat(),hz=o.flightGoal->point.z/65536.f-t->z.toFloat();
                track.push_back({f->x.toFloat()-t->x.toFloat(),f->z.toFloat()-t->z.toFloat()});
                if (!holds.empty() && holds.back().x==hx && holds.back().z==hz) continue;
                // The wake that moved the hold saw the flyer where it was before this tick.
                const float fromLast=holds.empty() ? 0.f :
                    std::hypot(bx-t->x.toFloat()-holds.back().x,bz-t->z.toFloat()-holds.back().z);
                holds.push_back({hx,hz,int((o.airRunCount>>16)&1),fromLast});
            }
            int flips=0,chords=0,pairs=0,arrived=0;
            for (size_t i=1;i<holds.size();++i) {
                flips+=holds[i].side!=holds[i-1].side;
                // 45 degrees from the bearing at the arrival, which is up to 16 px
                // off the last hold: up to 16/L radians more or less.
                chords+=std::abs(std::hypot(holds[i].x-holds[i-1].x,holds[i].z-holds[i-1].z)-chord)<16.f;
                arrived+=holds[i].fromLast<16.f;
                if (i>=2) pairs+=std::hypot(holds[i].x-holds[i-2].x,holds[i].z-holds[i-2].z)<8.f;
            }
            // Back and forth: the flyer's offset along the chord turns round once a leg.
            int reversals=0;
            if (holds.size()>=3) {
                const float ax=holds[1].x-holds[2].x,az=holds[1].z-holds[2].z,norm=std::hypot(ax,az);
                int last=0;
                for (size_t i=1;i<track.size();++i) {
                    const float along=((track[i][0]-track[i-1][0])*ax+(track[i][1]-track[i-1][1])*az)/norm;
                    const int sign=along>0.5f ? 1 : along<-0.5f ? -1 : 0;
                    if (sign && last && sign!=last) ++reversals;
                    if (sign) last=sign;
                }
            }
            std::printf("hover jink balance=%s armbrawl holds=%zu flips=%d chords=%d (%.1f px) pairs=%d arrived=%d reversals=%d\n",
                        "standard",holds.size(),flips,chords,chord,pairs,arrived,reversals);
            const int legs=int(holds.size())-1;
            check(legs>=15,"a hover attacker keeps taking new holds, one per arrival (0x413a83)");
            check(flips==legs,"each hold is on the other side of the bearing from the last (+0x36, 0x4139c2 / 0x4139d0)");
            check(chords==legs && pairs==legs-1,"the holds alternate between two points about 2 L sin(22.5) apart (0x4139e0)");
            check(arrived==legs,"a new hold comes only on arrival within 16 px of the last (0x44e5b0, 0x44e730(0x10))");
            check(reversals>=legs-1 && reversals<=legs+1,"the hover attacker runs back and forth between its holds, once a leg");
        }
        // The flight attitude (TotalA.exe 0x43d0d0): bankscale defaults to 1.0
        // (0x42c186), so the Core Shadow, Hurricane and the seaplane fighters,
        // which name none, bank as fully as the rest; the denominator is the
        // map's gravity (game +0x14263, 0x43d186).
        {
            for (const char* name:{"corshad","corhurc","armsfig","corsfig"})
                check(registry.find(name) && registry.find(name)->bankScale==ta::sim::Fixed::fromInt(1),
                      "a flyer without bankscale banks at 1.0 (0x42c186)");
            const auto bank=[&](int32_t gravity) {
                ta::sim::World w;
                w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
                w.buildNavClasses(registry);w.setBallisticGravityRaw(gravity);
                const int id=w.spawn(registry.find("armfig"),1000,1000,0,0);
                w.order(id,1800,1600,false);
                int most=0;
                for (int tick=0;tick<120;++tick) {
                    w.tick(1.f/30.f);
                    most=std::max(most,std::abs(int(int16_t(w.unit(id)->groundRoll))));
                }
                return most;
            };
            const int light=bank(8155),heavy=bank(8155*4);
            std::printf("attitude balance=%s armfig most roll at gravity 112=%d at 448=%d\n","standard",light,heavy);
            check(light>heavy && heavy>0,"the bank angle's denominator is the map's gravity (0x43d186)");
        }
        // World's other flyer holds skip the flight body the same way, and none
        // stopped both. SetMission's wait ("w N") and ambush ("wa") and FlyingBuild waiting out mobile units on
        // its site kept the velocity the flyer came in with and only braked its
        // speed; an emptied order list (until standby lands it) zeroed the
        // velocity but only braked the speed; a flying builder at its repair or
        // reclaim point kept a velocity with no speed. Shooters lead by the
        // velocity (51aa50), the COB speed queries and MoveRate read both, and
        // the next flight step starts from them, so a held flyer reports neither.
        auto still=[](const ta::sim::Unit& u,int32_t x,int32_t y,int32_t z) {
            return u.flightGroundMode==2 && u.x.v==x && u.flightY.v==y && u.z.v==z;
        };
        auto reportHold=[&](ta::sim::World& w,int id,const char* hold,bool held,bool turning) {
            const auto& u=*w.unit(id);
            const auto& v=u.flightVelocity;
            const uint32_t rate=ta::sim::RetailReplayProbe::moveRate(w,id);
            std::printf("hold balance=%s unit=%s hold=%s held=%d velocity=(%d,%d,%d) speed=%d rate=%u\n","standard",u.type->id.c_str(),hold,int(held),v.x,v.y,v.z,u.speed.v,rate);
            check(held,"the flyer holds still");
            check(v.x==0 && v.y==0 && v.z==0 && u.speed==ta::sim::Fixed(),"a held flyer reports no velocity or speed");
            if (!turning) check(rate==0,"a held flyer that is not turning reports MoveRate 0");
        };
        for (const char* name:{"armfig","armthund"}) for (int hold=0;hold<4;++hold) {
            static const char* const holds[]={"wait","ambush","queued wait","stop"};
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            const int flyer=w.spawn(registry.find(name),1000,1000,0,0);
            w.order(flyer,hold==2 ? 1300.f : 3000.f,1000,false);
            // The queued wait starts where VTOL_Move retires: on its coarse
            // arrival, still flying, because another order follows.
            if (hold==2) w.orderWait(flyer,10,true);
            auto waiting=[&] { const auto& o=w.unit(flyer)->orders; return !o.empty() && o.front().wait>0; };
            for (int tick=0;tick<(hold==2 ? 600 : 120) && !(hold==2 && waiting());++tick) w.tick(1.f/30.f);
            if (hold==0) w.orderWait(flyer,10,false);
            if (hold==1) w.orderWaitAttack(flyer,false);
            if (hold==3) w.stop(flyer);
            bool held=false;
            for (int tick=0;tick<1 && !held;++tick) {
                const auto* u=w.unit(flyer);
                const int32_t x=u->x.v,y=u->flightY.v,z=u->z.v;
                w.tick(1.f/30.f);
                held=still(*w.unit(flyer),x,y,z);
            }
            reportHold(w,flyer,holds[hold],held,false);
            if (hold==3) check(!w.unit(flyer)->moving(),"a flyer stopped with no orders is not moving");
        }
        // A guard used to hold within 70 px of its charge too. Retail's
        // VTOL_Follow (0x418860) never holds: it circles the guarded unit at
        // its weapon range + 160 (320 px unarmed), so the flyer keeps flying.
        for (const char* name:{"armfig","armthund"}) {
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            const int charge=w.spawn(registry.find("armpw"),1600,1000,0,0);
            const int flyer=w.spawn(registry.find(name),1000,1000,0,0);
            w.guard(flyer,charge,false);
            const auto* type=w.unit(flyer)->type;
            const float ring=type->weapons.empty() ? 320.f : float(type->weapons.front().range+160);
            int stillTicks=0;float far=0;
            for (int tick=0;tick<900;++tick) {
                const auto* u=w.unit(flyer);
                const int32_t x=u->x.v,y=u->flightY.v,z=u->z.v;
                w.tick(1.f/30.f);
                if (tick<300) continue;
                stillTicks+=still(*w.unit(flyer),x,y,z);
                far=std::max(far,std::hypot((w.unit(flyer)->x-w.unit(charge)->x).toFloat(),
                                            (w.unit(flyer)->z-w.unit(charge)->z).toFloat()));
            }
            std::printf("guard balance=%s unit=%s ring=%.0f still=%d farthest=%.0f\n","standard",name,ring,stillTicks,far);
            check(stillTicks==0 && far<ring+60,"a guarding flyer circles its charge instead of holding");
        }
        for (int hold=0;hold<3;++hold) {
            static const char* const holds[]={"repair","reclaim","placement retry"};
            ta::sim::World w;w.setPlayerCount(2);
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            ta::sim::FeatType rock;rock.reclaimable=true;w.setFeatureTypes({rock});
            w.setStartResources(0,100000,100000);
            const int flyer=w.spawn(registry.find("armca"),1000,1000,0,0);
            w.order(flyer,1050,1000,false);
            for (int tick=0;tick<60;++tick) w.tick(1.f/30.f);
            auto patient=*registry.find("corak");patient.maxVel={};patient.healTime=0;
            auto blocker=*registry.find("corak");blocker.weapons.clear();blocker.weapon.damage=0;
            if (hold==0) {
                const int id=w.spawn(&patient,1400,1000,0,0);
                w.unit(id)->hp=ta::sim::Fixed::fromInt(patient.maxHp/2);
                w.repair(flyer,id,false);
            }
            if (hold==1) { w.addFeature(4242,1400,1000,50,1,1,true,0);w.reclaim(flyer,4242,false); }
            if (hold==2) {
                w.queueBuild(flyer,registry.find("armdrag"),1400,1000,false);
                w.spawn(&blocker,1400,1000,0,1);   // another player's unit on the site
            }
            bool held=false;
            for (int tick=0;tick<600 && !held;++tick) {
                const auto* u=w.unit(flyer);
                const int32_t x=u->x.v,y=u->flightY.v,z=u->z.v;
                const bool refused=!u->orders.empty() && u->orders.front().placementFailures>0;
                w.tick(1.f/30.f);
                held=still(*w.unit(flyer),x,y,z) && (hold!=2 || refused);
            }
            // A working builder pivots toward its job, so MoveRate may be 1.
            reportHold(w,flyer,holds[hold],held,true);
        }
        // TotalA.exe VTOL_RepairPatrol (0x4152f0): a Construction Aircraft
        // (canreclamate) on patrol looks every 45 ticks -- with energy to
        // spare, a random damaged ally within sightdistance gets VTOL_RepairUnit
        // (0x43b400) and the patrol goes to the end of the queue; with metal
        // short, a reclaimable feature round it gets VTOL_Reclaim (0x47ea40).
        for (int look=0;look<2;++look) {
            ta::sim::World w;w.setPlayerCount(2);
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
            w.buildNavClasses(registry);
            ta::sim::FeatType rock;rock.reclaimable=true;rock.metal=40;rock.energy=0;
            w.setFeatureTypes({rock});
            w.setStartResources(0,look==0 ? 100000.f : 0.f,look==0 ? 100000.f : 0.f);
            const int flyer=w.spawn(registry.find("armca"),1000,1000,0,0);
            int patient=0;
            auto still=*registry.find("corak");still.maxVel={};still.healTime=0;
            if (look==0) {
                patient=w.spawn(&still,1150,1000,0,0);
                w.unit(patient)->hp=ta::sim::Fixed::fromInt(still.maxHp/2);
            } else {
                int id=5000;
                for (int z=880;z<=1120;z+=16) for (int x=1100;x<=1300;x+=16) w.addFeature(id++,float(x),float(z),0,1,1,false,0);
            }
            w.patrol(flyer,1600,1000);
            bool repaired=false,rotated=false,reclaimed=false;
            for (int tick=0;tick<1500 && !(look==0 ? repaired : reclaimed);++tick) {
                w.tick(1.f/30.f);
                const auto* u=w.unit(flyer);
                if (look==0 && u->repairId==patient && !u->orders.empty() && u->orders.front().patrolRepair)
                    rotated=u->orders.back().patrol;
                if (look==0) repaired=w.unit(patient)->hp>=ta::sim::Fixed::fromInt(still.maxHp);
                if (look==1 && u->reclaimId) reclaimed=true;
            }
            if (look==0) {
                check(repaired,"a patrolling Construction Aircraft repairs a damaged ally it passes (VTOL_RepairPatrol)");
                check(rotated,"...its patrol leg goes to the end of the queue behind the repair (0x415564)");
            } else check(reclaimed,"a patrolling Construction Aircraft short of metal reclaims a feature it passes");
        }
        // Retail's impact dispatch (529c10): a weapon with areaofeffect <= 16
        // that struck a unit hits it alone (52a460); every other impact damages
        // units by the distance from the 3D impact to their bounding boxes
        // (529dc0). World measured flat distance to unit centres, so a shell
        // bursting on the ground hurt a flyer cruising over it.
        {
            auto weaponNamed=[&](const char* unit,const char* name) -> const ta::sim::Weapon* {
                for (const auto& weapon:registry.find(unit)->weapons) if (weapon.name==name) return &weapon;
                return nullptr;
            };
            const auto* shell=weaponNamed("armham","Plasma Cannon");   // the Hammer's (aoe 48)
            // The Peewee's E.M.G. (aoe 8) widened to 16, the largest direct-hit
            // area: no TA weapon has an areaofeffect between 9 and 16, and a
            // 4 px radius would leave the grazing case below nothing to hit.
            std::optional<ta::sim::Weapon> emg;
            if (const auto* peewee=weaponNamed("armpw","E.M.G.")) { emg=*peewee;emg->aoe=16; }
            const auto* swirl=emg ? &*emg : nullptr;
            check(shell && shell->aoe>16 && swirl && swirl->aoe>0 && swirl->aoe<=16,
                  "splash fixtures: a blast and a small-area weapon");
            if (shell && swirl) {
                using ta::sim::Fixed;
                // A one-cell dummy, so the bodies placed 3 and 20 px from the centre one
                // do not overlap (an A.K. is 2x2).
                auto dummy=*registry.find("corak");dummy.maxHp=30000;dummy.healTime=0;
                dummy.maxVel={};dummy.weapon.damage=0;dummy.weapons.clear();dummy.footX=dummy.footZ=1;
                auto flyerType=*registry.find("armfig");flyerType.maxHp=30000;flyerType.healTime=0;
                ta::sim::World w;w.setPlayerCount(2);
                w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);
                w.buildNavClasses(registry);
                ta::sim::FeatType tree;tree.name="tree";tree.hp=100000;w.setFeatureTypes({tree});
                const int32_t ground=100*65536;
                auto loss=[&](int id,Fixed before) { return (before-w.unit(id)->hp).floorInt(); };
                // retail's fraction for a unit `gap` px from the blast
                auto fraction=[](const ta::sim::Weapon& weapon,int gap) {
                    const double t=double(gap)/double(weapon.aoe/2)-1.0;
                    return gap ? float(t*t*(1.0-double(weapon.edge))+double(weapon.edge)) : 1.0f;
                };
                auto spread=[](int dealt,float scaled) {
                    return dealt>=int(scaled*0.85f)-1 && dealt<=int(scaled*1.15f)+1;
                };
                const int flyer=w.spawn(&flyerType,1000,1000,0,1);
                w.order(flyer,3000,1000,false);
                for (int tick=0;tick<150;++tick) w.tick(1.f/30.f);
                const auto* f=w.unit(flyer);
                const int altitude=(f->flightY.v-ground)>>16;
                check(f->flightGroundMode==2 && altitude>shell->aoe/2,"fixture flyer cruises above the blast radius");
                Fixed hp=f->hp;
                ta::sim::RetailReplayProbe::blast(w,*shell,{f->x.v,ground,f->z.v},0);
                const int under=loss(flyer,hp);
                hp=w.unit(flyer)->hp;
                ta::sim::RetailReplayProbe::blast(w,*shell,{f->x.v,f->flightY.v,f->z.v},0);
                const int burst=loss(flyer,hp);
                // The side dummy stands west of the blast: 529dc0's window
                // stops one cell short on the +x side (retailSplashWindow).
                const int centre=w.spawn(&dummy,1500,1500,0,1),side=w.spawn(&dummy,1480,1500,0,1);
                w.tick(1.f/30.f);   // World's old splash read the grid of the last tick
                const Fixed full=w.unit(centre)->hp;
                ta::sim::RetailReplayProbe::blast(w,*shell,{1500*65536,ground,1500*65536},0);
                const int centreLoss=loss(centre,full),sideLoss=loss(side,full);
                const int gap=20-8*dummy.footX;
                const float base=shell->damageVs(&dummy);
                // The E.M.G. strikes the centre dummy with another standing in its radius.
                const int close=w.spawn(&dummy,1503,1500,0,1),edgeUnit=w.spawn(&dummy,1620+8*dummy.footX,1500,0,1);
                w.addFeature(93*256+93,1500,1500,0,1,1,false,0);
                w.tick(1.f/30.f);
                Fixed centreHp=w.unit(centre)->hp;
                ta::sim::RetailReplayProbe::blast(w,*swirl,{1500*65536,ground,1500*65536},0,centre);
                const int struck=loss(centre,centreHp),bystander=loss(close,full);
                const int scenery=w.feature(93*256+93) ? w.feature(93*256+93)->dmg : -1;
                // ...and the ground 4 px from a unit's box, with nobody struck.
                ta::sim::RetailReplayProbe::blast(w,*swirl,{1616*65536,ground,1500*65536},0);
                const int grazed=loss(edgeUnit,full);
                std::printf("splash balance=%s flyer altitude=%d under=%d burst=%d dummy centre=%d side=%d"
                    " (%d px from its box, fraction %.4f of %.0f) swirl struck=%d bystander=%d scenery=%d grazed=%d\n","standard",altitude,under,burst,centreLoss,sideLoss,gap,
                    fraction(*shell,gap),base,struck,bystander,scenery,grazed);
                check(under==0,"a ground blast misses a flyer cruising over it");
                check(burst>0 && spread(burst,shell->damageVs(&flyerType)),"a blast at the flyer's height hits it in full");
                check(spread(centreLoss,base),"a blast on a ground unit still hits it in full");
                check(spread(sideLoss,base*fraction(*shell,gap)),"splash falls off with the distance to the unit's box");
                check(struck>0,"a small-area weapon hits the unit it struck");
                check(bystander==0 && scenery==0,"...and nothing else: no splash and no scenery");
                check(spread(grazed,swirl->damageVs(&dummy)*fraction(*swirl,4)),
                      "a small-area weapon striking the ground hurts a unit within its radius");
            }
        }
        // TotalA.exe's resolver 0x43f0e0 gives a bomber (slot-0 `dropped`) no
        // mission on an enemy whose TYPE can fly (0x43f31d -> 0x4401dc): the
        // explicit order is dropped (0x48d0af) and 0x43b1f0 refuses the
        // automatic one (0x43b24d). World dogfighted with bombs instead,
        // dropping one every reload onto empty ground from 1280 px out.
        for (const char* name:{"armthund","corshad","armpnix","corhurc"}) {
            const auto* bomber=registry.find(name);
            auto fig=*registry.find("armfig");fig.maxHp=30000;fig.healTime=0;fig.weapon.damage=0;fig.weapons.clear();
            auto tank=*registry.find("corak");tank.maxHp=30000;tank.healTime=0;tank.weapon.damage=0;tank.weapons.clear();tank.maxVel={};
            if (!bomber || !bomber->weaponAirstrikeCursor[0]) { check(false,"shipped bomber carries a dropped slot 0");continue; }
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);w.buildNavClasses(registry);
            w.setStartResources(0,100000,100000);
            const int b=w.spawn(bomber,1000,1000,0,0),f=w.spawn(&fig,1500,1000,0,1),g=w.spawn(&tank,1000,1500,0,1);
            w.tick(1.f/30.f);
            w.attack(b,f,false);
            const bool ordered=!w.unit(b)->orders.empty() && w.unit(b)->orders.front().targetId==f;
            const bool autoOk=ta::sim::RetailReplayProbe::autoAllowed(w,b,f,false) ||
                              ta::sim::RetailReplayProbe::autoAllowed(w,b,f,true);
            int bombs=0;
            for (int tick=0;tick<450;++tick) {
                w.tick(1.f/30.f);
                for (const auto& shot:w.projectiles()) bombs+=shot.fromId==b && shot.slot==0;
            }
            w.attack(b,g,false);
            const bool ground=!w.unit(b)->orders.empty() && w.unit(b)->orders.front().targetId==g;
            std::printf("bomber %s on a flyer: ordered=%d auto=%d bomb-ticks=%d; on a tank: ordered=%d\n",
                        name,int(ordered),int(autoOk),bombs,int(ground));
            check(!ordered && !autoOk && bombs==0,"a bomber gets no attack mission on an enemy that can fly");
            check(ground,"...and still takes an AirStrike on a ground enemy");
        }
        // Engine deviation (user report 2026-12-23: bombers miss long): the
        // release ring leads the bomb by its real fall, from the bomber's own
        // height to the target's ground, at its exact speed. TotalA.exe's
        // (0x4123a8) assumes a fall of cruisealt at the mover's whole pixels:
        // a bomber holds cruisealt over the highest ground round it
        // (flightGround), so over a pit -- a valley on The Pass -- its bombs
        // fell twice as far as that and burst well past the target.
        for (const char* name:{"armthund","corshad"}) {
          double flatMiss=0;
          for (int pit=0;pit<2;++pit) {
            auto tank=*registry.find("corak");tank.maxHp=300000;tank.healTime=0;tank.maxVel={};
            tank.weapon.damage=0;tank.weapons.clear();
            ta::sim::World w;
            std::vector<uint8_t> ground(256*256,uint8_t(pit ? 220 : 20));
            if (pit) for (int z=0;z<256;++z) for (int x=0;x<256;++x)
                if (std::abs(x-125)<=20 && std::abs(z-62)<=20) ground[size_t(z)*256+x]=20;
            w.setTerrain(ground,256,256,0);w.buildNavClasses(registry);
            w.setStartResources(0,100000,100000);
            const int me=w.spawn(registry.find(name),600,1000,0,0),them=w.spawn(&tank,2000,1000,0,1);
            w.tick(1.f/30.f);
            w.attack(me,them,false);
            int bombs=0,onTarget=0;
            double miss=0;
            for (int tick=0;tick<2400;++tick) {
                w.tick(1.f/30.f);
                const auto* t=w.unit(them);
                for (const auto& h:w.hits()) {
                    if (!h.weapon || h.weapon->kind!=ta::sim::Weapon::Kind::Dropped) continue;
                    ++bombs;
                    const double d=std::hypot(double(h.x)-t->x.toFloat(),double(h.z)-t->z.toFloat());
                    miss+=d;
                    onTarget+=d<=48.0;
                }
            }
            const double mean=bombs ? miss/bombs : 1e9;
            std::printf("bomber %s %s: bombs=%d within 48 px=%d mean miss=%.0f px\n",name,pit ? "over a pit" : "on flat ground",
                        bombs,onTarget,mean);
            check(bombs>=8,"the bomber makes its passes");
            if (!pit) { flatMiss=mean; continue; }
            // Retail's ring: the Thunder's mean miss over the pit 135 px, 37 on flat ground.
            check(mean<=flatMiss*1.5+16,"...and over a pit its bombs land about as close as on flat ground");
          }
        }
        // Patrol (TotalA.exe 0x4033a0, 0x4033e7..0x4033eb) and VTOL_Patrol
        // (0x410e70, 0x411076..0x411079) put their scan's find in through
        // 0x43b1f0(unit, found, 0): Hold Position gives no attack
        // (0x43b211..0x43b221), Maneuver a return Move and an attack leashed
        // at maneuverleashlength (0x43b25d..0x43b33c), Roam a plain attack
        // with leash 0 (0x43b37b..0x43b399). World forced the leash and the
        // return Move on every stance, Hold Position included.
        for (const char* name:{"armstump","armbrawl"}) for (int stance=0;stance<3;++stance) {
            auto victim=*registry.find("corak");victim.maxHp=30000;victim.healTime=0;victim.maxVel={};
            victim.weapon.damage=0;victim.weapons.clear();
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);w.buildNavClasses(registry);
            w.setStartResources(0,100000,100000);
            const int me=w.spawn(registry.find(name),1000,1000,0,0),them=w.spawn(&victim,1300,1120,0,1);
            w.unit(me)->moveState=stance;w.unit(me)->fireState=2;
            w.patrol(me,1600,1000);
            bool engaged=false,leashed=false,returning=false;
            for (int tick=0;tick<900 && !engaged;++tick) {
                w.tick(1.f/30.f);
                const auto& o=w.unit(me)->orders;
                if (o.empty() || o.front().targetId!=them) continue;
                engaged=true;leashed=o.front().chaseLeashed;
                returning=o.size()>1 && o[1].targetId==0 && !o[1].patrol;
            }
            std::printf("patrol %s stance=%d engaged=%d leashed=%d return=%d\n",name,stance,int(engaged),int(leashed),int(returning));
            if (stance==0) check(!engaged,"a Hold Position patroller puts no attack in");
            else if (stance==1) check(engaged && leashed && returning,"a Maneuver patroller's attack is leashed with a return Move");
            else check(engaged && !leashed && !returning,"a Roam patroller's attack has no leash and no return Move");
        }
        // The engine's fight-move (no TotalA.exe counterpart) put its scan's
        // AirStrike in leashed at maneuverleashlength (1280) from the pick
        // point. The scan only reaches sightdistance (350 < 480), so the
        // strike always starts with AirStrike's stage-1 pass (0x4121ba..
        // 0x412281: 2240 px through the target, radius 960), which ends
        // 1280 px out -- the leash (0x412084) killed every strike before
        // the release. A Fire At Will Phoenix on a fight-move dropped nothing.
        // The Thunder and the Shadow ship Hold Fire (StandingFireOrder=0) and
        // keep it here: the fight-move scans on every fire state (fightLeg).
        for (const char* name:{"armpnix","corhurc","armthund","corshad"}) {
            auto victim=*registry.find("corak");victim.maxHp=30000;victim.healTime=0;victim.maxVel={};
            victim.weapon.damage=0;victim.weapons.clear();
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(256*256,100),256,256,20);w.buildNavClasses(registry);
            w.setStartResources(0,100000,100000);
            const int me=w.spawn(registry.find(name),1000,1000,0,0),them=w.spawn(&victim,1800,1000,0,1);
            const bool holdFire=w.unit(me)->fireState==0;   // the type's StandingFireOrder
            w.attackMove(me,2800,1000,false);
            bool bombed=false,engaged=false;
            for (int tick=0;tick<1500 && !bombed;++tick) {
                w.tick(1.f/30.f);
                const auto& o=w.unit(me)->orders;
                engaged=engaged || (!o.empty() && o.front().targetId==them);
                for (const auto& h:w.hits())
                    bombed|=h.weapon && h.weapon->kind==ta::sim::Weapon::Kind::Dropped &&
                            std::find(h.hurtUnits.begin(),h.hurtUnits.end(),them)!=h.hurtUnits.end();
            }
            std::printf("fight-move bomber %s hold_fire=%d engaged=%d bombed=%d\n",name,int(holdFire),int(engaged),int(bombed));
            check(engaged && bombed,holdFire ? "a Hold Fire bomber on a fight-move bombs what its scan picks" :
                                               "a Fire At Will bomber on a fight-move bombs what its scan picks");
        }
        // TotalA.exe 0x499cd0 deals the table damage times the factor,
        // truncated (0x499d73..0x499d7b), with no random term: every direct
        // hit of an L.L.T. laser (default 60, aoe 8: direct only) on an
        // unarmored A.K. with no kills takes exactly 60. World spread it +-15%.
        {
            const auto* llt=registry.find("armllt");
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(128*128,100),128,128,20);w.buildNavClasses(registry);
            const int from=w.spawn(llt,900,900,0,0);
            w.unit(from)->fireState=0;
            auto dummy=*registry.find("corak");dummy.maxHp=30000;dummy.healTime=0;dummy.weapons.clear();dummy.weapon.damage=0;
            const int to=w.spawn(&dummy,1000,900,0,1);
            w.tick(1.f/30.f);
            const int want=int(llt->weapons[0].damageVs(&dummy));
            bool exact=want==60;
            for (int i=0;i<12;++i) {
                const auto before=w.unit(to)->hp;
                ta::sim::RetailReplayProbe::impact(w,llt->weapons[0],from,to);
                const int loss=(before-w.unit(to)->hp).floorInt();
                exact=exact && loss==want;
                if (loss!=want) std::printf("llt hit %d took %d, want %d\n",i,loss,want);
            }
            check(exact,"a direct hit deals exactly its table damage (no random spread)");
            // TotalA.exe 0x499d9d..0x499dec: a shooter with 25 kills (k = 5)
            // deals 60 x 130 / 100 = 78; one with 12 (k = 2) 60 x 112 / 100 = 67.
            bool veteran=true;
            for (const auto& [kills,dealt]:{std::pair{25,78},std::pair{12,67}}) {
                w.unit(from)->kills=uint16_t(kills);
                const auto before=w.unit(to)->hp;
                ta::sim::RetailReplayProbe::impact(w,llt->weapons[0],from,to);
                const int loss=(before-w.unit(to)->hp).floorInt();
                if (loss!=dealt) std::printf("llt with %d kills took %d, want %d\n",kills,loss,dealt);
                veteran=veteran && loss==dealt;
            }
            check(veteran,"a veteran shooter's hits deal 6% more per five kills");
        }
        // The bad-target categories are per NATIVE slot (TotalA.exe type +
        // slot*4 + 0x231, 0x408ae6): the commander's D-gun, weapon3 packed at
        // local slot 1, reads wspe_badtargetcategory, not wsec_.
        {
            auto boss=*registry.find("armcom");
            boss.badTargetCats[1]={"neverheard"};boss.badTargetCats[2]={"raider"};
            auto raider=*registry.find("corak");raider.categories={"raider"};
            ta::sim::World w;
            w.setTerrain(std::vector<uint8_t>(128*128,100),128,128,20);w.buildNavClasses(registry);
            const int b=w.spawn(&boss,900,900,0,0),r=w.spawn(&raider,1100,900,0,1);
            check(boss.weapons.size()==2 && boss.nativeWeaponSlot(1)==2 &&
                  ta::sim::RetailReplayProbe::badTarget(w,b,1,r) && !ta::sim::RetailReplayProbe::badTarget(w,b,0,r),
                  "the D-gun's bad-target category is wspe_ (native slot 2)");
        }
        // A paralyzer (weapon +0x111 bit 7) sends a kind-2 record (TotalA.exe
        // 0x499e20..0x499e32) that 0x489ce0 turns off before the HP
        // subtraction (0x489deb, 0x489eb5): the amount is paralysis ticks on
        // a Paralyze mission (0x489e72), capped at 1800 per wait (0x402d33),
        // hits during it added for the next wait (0x489e69); a type with
        // immunetoparalyzer is untouched (0x489e39). World took 900 HP.
        {
            const auto* spider=registry.find("armspid");
            const ta::sim::Weapon* zap=spider && !spider->weapons.empty() ? &spider->weapons[0] : nullptr;
            check(zap && zap->hasTaFlag(ta::sim::kWParalyzer),"armspid carries a paralyzer");
            if (zap) {
                ta::sim::World w;
                w.setTerrain(std::vector<uint8_t>(128*128,100),128,128,20);w.buildNavClasses(registry);
                const int from=w.spawn(spider,900,900,0,0);
                w.unit(from)->fireState=0;w.unit(from)->moveState=0;   // only the hits below
                const int tank=w.spawn(registry.find("corgol"),1100,900,0,1);
                const int boss=w.spawn(registry.find("corcom"),1100,1100,0,1);
                w.tick(1.f/30.f);
                const auto hp0=w.unit(tank)->hp,boss0=w.unit(boss)->hp;
                ta::sim::RetailReplayProbe::impact(w,*zap,from,tank);
                ta::sim::RetailReplayProbe::impact(w,*zap,from,boss);
                w.tick(1.f/30.f);
                const int first=w.unit(tank)->paralyzedFor;
                ta::sim::RetailReplayProbe::impact(w,*zap,from,tank);
                const int pending=w.unit(tank)->paralyzePending;
                std::printf("paralyzer: corgol hp %d->%d paralyzed=%d pending=%d; corcom hp %d->%d paralyzed=%d\n",
                            hp0.floorInt(),w.unit(tank)->hp.floorInt(),first,pending,boss0.floorInt(),
                            w.unit(boss)->hp.floorInt(),w.unit(boss)->paralyzedFor);
                check(w.unit(tank)->hp==hp0 && first>0 && first<=1800 && pending>0,
                      "a paralyzer hit takes no hit points and paralyzes, a second hit queues more");
                check(w.unit(boss)->hp==boss0 && w.unit(boss)->paralyzedFor==0,
                      "an immunetoparalyzer commander is untouched by a paralyzer");
                int left=first;
                while (left-- > 0) w.tick(1.f/30.f);
                w.tick(1.f/30.f);
                check(w.unit(tank)->paralyzedFor>0 && w.unit(tank)->paralyzePending==0,
                      "hits during a paralysis are waited out after it");
            }
        }
        // Preserve the intentional off switch for units that actually support it.
        auto turret=*registry.find("armstump");turret.onOffable=true;
        auto victim=*registry.find("corak");victim.maxHp=30000;victim.healTime=0;victim.weapon.damage=0;victim.weapons.clear();
        ta::sim::World world;
        world.setTerrain(std::vector<uint8_t>(128*128,100),128,128,20);
        int a=world.spawn(&turret,800,800,1.570796327f,0),b=world.spawn(&victim,950,800,0,1);
        world.setActive(a,false);world.attack(a,b,false);
        for (int tick=0;tick<300;++tick) world.tick(1.f/30.f);
        check(world.unit(b)->hp.toFloat()==victim.maxHp,"powered-down on/off units still cannot fire");
        world.setActive(a,true);
        for (int tick=0;tick<300;++tick) world.tick(1.f/30.f);
        check(world.unit(b)->hp.toFloat()<victim.maxHp,"powered-up units resume firing");
    }
    return failures?1:0;
}
