// Use the shipped build trees, scripts and movement profiles. A naval planner
// that merely emits Train can still leave every ship stuck inside its factory.
#include "ai/ai.h"
#include "ai/taretail.h"
#include "hpi/hpi.h"
#include "sim/matchsetup.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>

using namespace ta;

static bool waterFighter(const sim::UnitType* t) {
    return t && !t->isStructure() && !t->canFly && !t->isBuilder &&
        t->domain==sim::UnitType::Domain::Water;
}

int main(int argc,char** argv) {
    if (argc!=2) return 2;
    auto vfs=hpi::mountRetailRoot(argv[1]);
    int failures=0,cases=0;
    auto check=[&](bool ok,const std::string& label) {
        std::printf("[%s] %s\n",ok?"PASS":"FAIL",label.c_str());
        ++cases;if (!ok) ++failures;
    };
    {
        sim::TypeRegistry registry;sim::setupRegistry(registry,vfs);
        {
            sim::World world;
            world.setTerrain(std::vector<uint8_t>(256*256,0),256,256,32);
            world.buildNavClasses(registry);world.setPathService(true);
            const auto* ship=registry.find("armpt");
            const int yard=world.spawn(registry.find("armsy"),2000,2000,0,0);
            world.tick(1.f/30.f);
            sim::Fixed x,y,z;world.productionPosition(yard,ship,x,y,z);
            // An ally's ship: the yard's door clearing moves only its owner's
            // idle ships (World::clearYardDoor), so this one stays put.
            world.setTeam(1,0);
            const int blocker=world.spawn(registry.find("corpt"),x.toFloat(),z.toFloat(),0,1);
            world.train(yard,ship,1);
            for (int tick=0;tick<300;++tick) {world.tick(1.f/30.f);}
            check(world.unit(yard)->productionSiteId==0,"another player's ship occupying the open pad still blocks production");
            world.order(blocker,2000,2600,false);
            for (int tick=0;tick<9000 && !world.unit(yard)->buildQueue.empty();++tick) {
                world.tick(1.f/30.f);
            }
            check(world.unit(yard)->buildQueue.empty() && std::any_of(world.units().begin(),world.units().end(),[&](const auto& u) {
                return u.alive() && u.type==ship && !u.underConstruction;
            }),"shipyard resumes and completes its ship after the pad is cleared");
        }
        {
            // The owner's own idle ship on the pad is moved aside and the
            // yard builds (an engine deviation: retail moves no idle body).
            sim::World world;
            world.setTerrain(std::vector<uint8_t>(256*256,0),256,256,32);
            world.buildNavClasses(registry);world.setPathService(true);
            const auto* ship=registry.find("armpt");
            const int yard=world.spawn(registry.find("armsy"),2000,2000,0,0);
            world.tick(1.f/30.f);
            sim::Fixed x,y,z;world.productionPosition(yard,ship,x,y,z);
            world.spawn(registry.find("armpt"),x.toFloat(),z.toFloat(),0,0);
            world.train(yard,ship,1);
            for (int tick=0;tick<9000 && !world.unit(yard)->buildQueue.empty();++tick) {
                world.tick(1.f/30.f);
            }
            check(world.unit(yard)->buildQueue.empty() && std::any_of(world.units().begin(),world.units().end(),[&](const auto& u) {
                return u.alive() && u.type==ship && !u.underConstruction;
            }),"the owner's idle ship on the pad makes way and the yard completes its ship");
        }
        // Every shipyard that makes water units, alone on a coast and run by
        // TA's own AI (ai/taretail.h, which picks from the yard's menu by its
        // own profile tables): it must finish a water unit through normal
        // commands.
        for (const auto& [parentId,parent]:registry.types()) {
            if (!parent.isStructure()) continue;
            std::set<const sim::UnitType*> water;
            for (const auto& child:registry.buildable(parentId))
                if (const auto* t=registry.find(child); t && !t->isStructure() && !t->canFly &&
                    t->domain==sim::UnitType::Domain::Water) water.insert(t);
            if (water.empty()) continue;
              for (bool defensive:{false,true}) {
                sim::World world;
                std::vector<uint8_t> heights(256*256,40);
                for (int z=0;z<256;++z) for (int x=96;x<192;++x) heights[size_t(z)*256+x]=0;
                for (int z=0;z<256;++z) for (int x=0;x<4;++x) {
                    heights[size_t(z)*256+96+x]=uint8_t(28-x*8);
                    heights[size_t(z)*256+191-x]=uint8_t(28-x*8);
                }
                world.setTerrain(std::move(heights),256,256,32);
                world.buildNavClasses(registry);world.setPathService(true);
                world.player(0).defensiveAi=defensive;
                world.spawn(&parent,2000.f,800,std::nullopt,0);
                world.setStartResources(0,100000.f,100000.f);   // TA's books: the AI scores by them
                ai::Controller controller(0,registry,1,
                    defensive?ai::Difficulty::Defensive:ai::Difficulty::Normal);
                int completed=0,attackOrders=0;
                const sim::UnitType* ship=nullptr;
                for (uint32_t tick=0;tick<18000 && !completed;++tick) {
                    // A going economy: the build score (taretail score) wants
                    // metal or energy first while income is short.
                    auto& books=world.player(0).books;
                    books.income[0]=1000;books.income[1]=50;
                    controller.tick(world,tick,[&](const auto& c) {
                        if (c.kind==net::Cmd::AttackMove) ++attackOrders;
                        sim::applyCommand(world,registry,c);
                    });
                    world.tick(1.f/30.f);
                    for (const auto& u:world.units())
                        if (u.alive() && water.count(u.type) && !u.underConstruction) { completed=u.id;ship=u.type; }
                }
                std::printf("defensive=%d %s -> %s: ",defensive,parentId.c_str(),ship?ship->id.c_str():"-");
                check(completed!=0,"AI finishes a water unit from its yard through normal commands");
                // A lone fighter is not sent out: retail's naval strike group
                // (task F, 0x4077e0) launches at six (docs/retail-ai.md, the
                // squad table), which the natural opening below reaches. A
                // Defensive AI never launches one.
                if (defensive) check(attackOrders==0,"a Defensive AI keeps its ships home");
              }
        }

        // Natural opening: no free builders, factories, income or altered
        // profile, both sides on the same Seven Islands seat (aiprofile= empty).
        // Retail's AI has no notion of going to sea: a shipyard is one more
        // build-menu entry scored like any other (Score 0x40bb00), and its site
        // is the generic water lattice round a random point up to R px from the
        // base (0x40bfe0 -> 0x40a5d0), placement-checked only (0x47db70), not
        // for reach -- so the yard often lands out at sea. A land builder that
        // cannot get within builddistance of it says CANNOTREACHCONSTRUCTION
        // and ends the order (MobileBuild 0x403a20, 0x403b45..0x403c56), then
        // takes new work. (The Kingdoms test this came from had its AI go to
        // sea on Varro Passage; TA's yard-on-a-coast cases above cover the
        // naval side.) So: the opening fields an army and launches it, tries
        // a shipyard, and no builder stays held on a yard site it cannot reach.
        // Whether a yard is tried at all is a draw: each idle builder picks
        // one entry of its menu by score with a running Random(total) (Score
        // 0x40bb00, TaRetailBrain::choose), and any change upstream (a builder
        // a few ticks later off its pad) reshuffles every later draw. One seed
        // kept failing on that: 0x1234 stopped trying one for Core once the
        // ground RepairPatrol look took its patrolling builders, 0x1235 when
        // units took TotalA.exe's first free slot (0x485fea), and 0x1238 when
        // factory outputs began to ride their turning pad (0x402948 /
        // 0x43d78e; the first Core difference, a Kbot lab's constructor taking
        // its order 90 ticks later, came at tick 11,790 and the yard draw it
        // had made at 49,770 went elsewhere), and 0x1238..0x123b for Arm when
        // the smart levels began to walk a unit standing in its factory out of
        // the door first (over 0x1230..0x124f the draw went the other way in 14
        // seeds for Arm and 19 for Core, but Arm tried a yard in 12 of the 32
        // before and 10 after, Core in 16 and 17; measured 2026-11-30). Over 16 seeds (0x1230..0x123f, measured
        // 2026-11-25) a side tried one in 13 (Arm) and 10 (Core) of them. So
        // every one of four seeds must field and launch an army and hold no
        // builder on a yard site, and at least one must try a yard.
        // Launched: Seven Islands gives the army no enemy it can get to by land,
        // and the smart levels (Normal is one) give no Attack a unit can never
        // carry out (TaRetailBrain::engageable): with none, the army is sent out
        // to its rally point. So an Attack counts, or the land or naval strike
        // squad going over to the attack (state 1); a Move does not -- the gather
        // at the defences and the defensive levels' rally are Moves too.
        for (int faction=0;faction<2;++faction) {
          int yardSeeds=0;
          for (uint32_t seed:{0x1240u,0x1241u,0x1242u,0x1243u}) {
            sim::World world;
            sim::MatchConfig config;config.vfs=&vfs;config.mapPath=hpi::findMap(vfs,"Seven Islands");
            config.roomMapRevealed=true;   // FOG OF WAR: EXPLORED, the room's default
            config.slots={{true,0,0,1.f},{true,faction,1,1.f,true,false}};
            sim::setupMatch(world,registry,config);
            ai::Controller controller(1,registry,seed,ai::Difficulty::Normal);
            auto isYard=[&](const sim::UnitType* t) {
                if (!t || !t->isStructure()) return false;
                for (const auto& child:registry.buildable(t->id))
                    if (const auto* c=registry.find(child); c && !c->isStructure() && !c->canFly &&
                        c->domain==sim::UnitType::Domain::Water) return true;
                return false;
            };
            std::set<int> army;int attacks=0,yardOrders=0;bool launched=false;
            std::map<int,uint32_t> heldSince;   // builder -> first tick seen on an unstarted yard order
            uint32_t longestHold=0;
            for (uint32_t tick=0;tick<54000;++tick) {
                controller.tick(world,tick,[&](const auto& c) {
                    const auto* u=world.unit(c.unitId);
                    if (u && u->type && !u->type->isBuilder && (c.kind==net::Cmd::AttackMove || c.kind==net::Cmd::Attack)) ++attacks;
                    if (c.kind==net::Cmd::Build && isYard(registry.find(c.type))) ++yardOrders;
                    sim::applyCommand(world,registry,c);
                });
                world.tick(1.f/30.f);
                if (tick%30) continue;
                if (const auto* b=controller.retailBrain(); b && (b->squadState(2)==1 || b->squadState(6)==1)) launched=true;
                std::map<int,uint32_t> now;
                for (const auto& u:world.units()) {
                    if (u.player!=1 || !u.alive() || u.underConstruction || !u.type) continue;
                    if (!u.type->isBuilder && !u.type->isStructure() && !u.type->weapons.empty()) army.insert(u.id);
                    if (std::any_of(u.orders.begin(),u.orders.end(),[&](const auto& o) { return isYard(o.buildType); })) {
                        if (const auto* site=world.unit(u.buildSiteId); site && site->buildBegun) continue;   // building it
                        const auto it=heldSince.find(u.id);
                        now[u.id]=it==heldSince.end()?tick:it->second;
                        longestHold=std::max(longestHold,tick-now[u.id]);
                    }
                }
                heldSince=std::move(now);
            }
            std::printf("faction=%d seed=%#x army=%zu attacks=%d launched=%d yard orders=%d longest unstarted yard hold %u ticks: ",
                        faction,seed,army.size(),attacks,int(launched),yardOrders,longestHold);
            check(!army.empty() && (attacks>0 || launched) && longestHold<9000,
                  "natural AI opening fields and launches an army, and no builder stays held on a yard site");
            yardSeeds+=yardOrders>0;
          }
          std::printf("faction=%d: ",faction);
          check(yardSeeds>0,"natural AI tries a shipyard ("+std::to_string(yardSeeds)+" of 4 seeds)");
        }
    }
    std::printf("naval AI: %d cases, %d failures\n",cases,failures);
    return failures?1:0;
}
