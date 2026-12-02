// ai_behavior_test -- the computer player's levels, as the server wires them and as
// they play on the shipped Total Annihilation data.
//
// Every level now runs Total Annihilation's own AI (ai/taretail.h, a TotalA.exe
// port, docs/retail-ai.md): Controller hands each tick to TaRetailBrain, with the
// engine's levels mapped onto its plans (Easy -> easy, Normal -> medium,
// Hard/Absurd -> hard, the RETAIL levels exactly) and the defensive levels never
// launching strike groups. The command-level checks this file used to carry
// exercised the TAK engine's own heuristic AI (stations, interception, builder
// caps, lodestones, Monarchs, mana, raising the dead), which no level runs any
// more, so they are gone; TA has no counterpart to test them against.
//
// What is left:
//  - the level wiring every peer derives from the wire aiLevel (income
//    multiplier, defensive stance, room and replay records), data-free;
//  - with the retail install (argv[1]): every level, given CORE against ARM on
//    Ashap Plateau, opens a base from its commander's build menu, the defensive
//    and passive levels never send an attack in the opening, and a level's game
//    is the same game every time (lockstep);
//  - a smart level builds geothermal plants only on vents (geothermalAi);
//  - Hard / Absurd build and stock anti-nukes and a silo, Absurdly Defensive
//    anti-nukes only, the other levels neither (nukeAi).
#include "ai/ai.h"
#include "ai/taretail.h"
#include "ai/classicprofile.h"
#include "net/matchconfig.h"
#include "net/replayhdr.h"
#include "sim/matchsetup.h"
#include "sim/sides.h"
#include "sim/footprint.h"
#include "hpi/hpi.h"
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace ta;
static int fails=0;
static void check(bool ok,const std::string& label) {
    std::printf("[%s] %s\n",ok ? "PASS" : "FAIL",label.c_str());if (!ok) ++fails;
}

// The wire level -> Difficulty, and the per-seat sim config each peer derives from
// it (income multiplier, defensive stance), through the room and replay records.
static void levelWiring() {
    // Every level is a TaRetailBrain: the three RETAIL levels at retail Easy,
    // Medium (level 6, Difficulty::Classic) and Hard; the engine's levels mapped
    // onto its plans, the defensive ones and Passive never attacking.
    {
        sim::TypeRegistry none;
        struct Row { ai::Difficulty level; int difficulty; bool aggressive; };
        const Row rows[] = {
            {ai::Difficulty::RetailEasy, 0, true}, {ai::Difficulty::Classic, 1, true},
            {ai::Difficulty::RetailHard, 2, true}, {ai::Difficulty::Easy, 0, true},
            {ai::Difficulty::Normal, 1, true}, {ai::Difficulty::Hard, 2, true},
            {ai::Difficulty::Absurd, 2, true}, {ai::Difficulty::Defensive, 1, false},
            {ai::Difficulty::AbsurdlyDefensive, 1, false}, {ai::Difficulty::Passive, 0, false}};
        bool all = true;
        for (const auto& r : rows) {
            ai::Controller c(1, none, 7, r.level);
            const auto* brain = c.retailBrain();
            all = all && brain && brain->difficulty() == r.difficulty && brain->aggressive() == r.aggressive &&
                  c.difficulty() == r.level;
        }
        check(all, "RETAIL EASY / MEDIUM / HARD run TaRetailBrain at 0 / 1 / 2, and every engine level a mapped one");
        check(int(ai::Difficulty::Classic) == 6 && int(ai::Difficulty::RetailEasy) == 8 &&
              int(ai::Difficulty::RetailHard) == 9, "the retail levels keep their wire numbers (6 Medium, 8 Easy, 9 Hard)");
    }
    check(ai::kAiLevels==10 && ai::difficultyFromLevel(5)==ai::Difficulty::AbsurdlyDefensive &&
          ai::difficultyFromLevel(6)==ai::Difficulty::Classic && ai::difficultyFromLevel(7)==ai::Difficulty::Passive &&
          ai::difficultyFromLevel(8)==ai::Difficulty::RetailEasy && ai::difficultyFromLevel(9)==ai::Difficulty::RetailHard &&
          ai::difficultyFromLevel(10)==ai::Difficulty::Normal && ai::difficultyFromLevel(255)==ai::Difficulty::Normal,
          "wire levels 0-9 name the levels; an unknown level (10 and up) is Normal");
    // docs/retail-ai.md section 2: a computer player's credits are scaled 0.5/0.7/1.0
    // by retail difficulty. The engine's levels have their own steps (ai.h incomeMultFor).
    check(ai::incomeMultFor(ai::Difficulty::RetailEasy)==0.5f && ai::incomeMultFor(ai::Difficulty::Classic)==0.7f &&
          ai::incomeMultFor(ai::Difficulty::RetailHard)==1.0f,"the RETAIL levels earn retail's 0.5 / 0.7 / 1.0");
    check(ai::incomeMultFor(ai::Difficulty::Easy)==0.65f && ai::incomeMultFor(ai::Difficulty::Normal)==0.8f &&
          ai::incomeMultFor(ai::Difficulty::Hard)==1.0f && ai::incomeMultFor(ai::Difficulty::Absurd)==1.5f,
          "the engine's staircase: Easy 0.65, Normal 0.8, Hard 1.0, Absurd 1.5");
    check(ai::incomeMultFor(ai::Difficulty::Passive)==0.65f && ai::incomeMultFor(ai::Difficulty::Defensive)==0.8f &&
          ai::incomeMultFor(ai::Difficulty::AbsurdlyDefensive)==2.0f,
          "Passive earns Easy's, Defensive Normal's; Absurdly Defensive double");
    {
        // Every level is offered by the pickers (the room, SKIRMISH), once, under its own name.
        bool all=true;std::set<std::string> names;
        for (int i=0;i<ai::kAiLevels;++i) {
            all=all && std::count(ai::kLevelCycle,ai::kLevelCycle+ai::kAiLevels,uint8_t(i))==1;
            names.insert(ai::levelName(ai::Difficulty(i)));
        }
        check(all && names.size()==ai::kAiLevels && std::string(ai::levelName(ai::Difficulty::Classic))=="RETAIL MEDIUM" &&
              std::string(ai::levelName(ai::Difficulty::RetailEasy))=="RETAIL EASY" &&
              ai::kLevelCycle[2]==uint8_t(ai::Difficulty::Normal),
              "the level cycle offers every level once, by distinct names (RETAIL ones say so); index 2 is Normal");
    }
    check(ai::defensiveLevel(ai::Difficulty::Defensive) && ai::defensiveLevel(ai::Difficulty::AbsurdlyDefensive) &&
          !ai::defensiveLevel(ai::Difficulty::Passive) && !ai::defensiveLevel(ai::Difficulty::Classic),
          "only Defensive and Absurdly Defensive take the defensive stance");
    net::SlotInfo slots[net::kMaxSlots]{};
    slots[0].type=1;slots[0].aiLevel=2;
    slots[1].type=2;slots[1].aiLevel=5;slots[1].faction=1;slots[1].team=1;
    slots[2].type=2;slots[2].aiLevel=0;slots[2].team=2;
    slots[3].type=2;slots[3].aiLevel=8;slots[3].faction=1;slots[3].team=3;
    {
        net::Writer wr;net::put(wr,slots[1]);net::Reader rd(wr.b.data(),wr.b.size());net::SlotInfo back;
        net::get(rd,back);
        check(rd.ok && back.aiLevel==5,"the room's slot record carries the level");
    }
    auto expect=[](const sim::MatchConfig& cfg) {
        return cfg.slots.size()==4 && cfg.slots[0].incomeMult==1 && !cfg.slots[0].defensiveAi &&
            cfg.slots[1].incomeMult==2 && cfg.slots[1].defensiveAi &&
            cfg.slots[2].incomeMult==0.8f && cfg.slots[2].defensiveAi &&
            cfg.slots[3].incomeMult==0.5f && !cfg.slots[3].defensiveAi;
    };
    net::GameOptions opts;
    check(expect(net::matchConfigFor(opts,slots,7)),"the match config gives each seat its level's multiplier and stance");
    {
        // Player::safeNukes: an engine AI level's silo never launches onto its own side
        // (tools/stockpile_test); a human's and a RETAIL level's fire as retail does.
        const auto cfg=net::matchConfigFor(opts,slots,7);
        check(!cfg.slots[0].safeNukes && cfg.slots[1].safeNukes && cfg.slots[2].safeNukes && !cfg.slots[3].safeNukes,
              "safe nukes for the engine's AI levels only, not a human or a RETAIL level");
    }
    // Through a replay header and back, as the replay loader rebuilds the config.
    net::Writer wr;net::writeReplayHeader(wr,net::replayHeaderFor(opts,"Ashap Plateau","",slots,7));
    net::Reader rd(wr.b.data()+4,wr.b.size()-4);   // past the magic, as the loader reads
    net::ReplayHeader h;uint32_t fmt=0,proto=0;
    const bool read=net::readReplayHeader(rd,h,fmt,proto);
    net::GameOptions o2;net::SlotInfo back[net::kMaxSlots];net::matchInputsFrom(h,o2,back);
    check(read && proto==net::kNetVersion && back[1].aiLevel==5 && back[3].aiLevel==8 &&
          expect(net::matchConfigFor(o2,back,7)),"a replay header keeps the levels and replays them alike");
    check(!net::supportedReplayProtocol(fmt,272),"a replay of another protocol is refused");
}

namespace {
struct Opening { int begun=0, attacks=0, builds=0; uint64_t hash=0; };
}

// CORE (player 1, the AI) against an idle ARM commander on Ashap Plateau, the AI
// set up as the server does (the map's aiprofile), for `ticks`.
static Opening playOpening(const hpi::Vfs& vfs,const sim::TypeRegistry& reg,ai::Difficulty level,uint32_t ticks) {
    sim::World w;
    sim::MatchConfig cfg;cfg.vfs=&vfs;cfg.mapPath=hpi::findMap(vfs,"Ashap Plateau");
    cfg.slots.resize(2);
    cfg.slots[0].used=true;cfg.slots[0].faction=0;cfg.slots[0].team=0;
    cfg.slots[1].used=true;cfg.slots[1].faction=1;cfg.slots[1].team=1;
    cfg.slots[1].incomeMult=ai::incomeMultFor(level);cfg.slots[1].defensiveAi=ai::defensiveLevel(level);
    sim::setupMatch(w,reg,cfg);
    ai::Controller controller(1,reg,0x1234,level);
    controller.setClassicProfile(ai::classicProfileScript(vfs,ai::classicMapAiProfile(vfs,cfg.mapPath)));
    Opening out;
    for (uint32_t tick=0;tick<ticks;++tick) {
        controller.tick(w,tick,[&](const net::Command& c) {
            if (c.kind==net::Cmd::Attack || c.kind==net::Cmd::AttackMove) ++out.attacks;
            if (c.kind==net::Cmd::Build) ++out.builds;
            sim::applyCommand(w,reg,c);
        });
        w.tick(1.f/30.f);
    }
    for (const auto& u:w.units())
        if (u.alive() && u.player==1 && u.type && u.type->isStructure()) ++out.begun;
    out.hash=w.stateHash();
    return out;
}

static void retailOpenings(const char* root) {
    auto vfs=hpi::mountRetailRoot(root);
    sim::TypeRegistry reg;sim::setupRegistry(reg,vfs);
    check(sides::count()==2,"TA has two sides (ARM, CORE)");
    for (int side=0;side<sides::count();++side) {
        const auto* commander=reg.find(sides::commander(side));
        check(commander && commander->isBuilder && !commander->buildMenu.empty(),
              "side "+std::to_string(side)+"'s commander ("+sides::commander(side)+") is a builder with a menu");
    }
    check(!hpi::findMap(vfs,"Ashap Plateau").empty(),"Ashap Plateau is in the install");
    const uint32_t ticks=2*60*30;
    for (auto level:{ai::Difficulty::Easy,ai::Difficulty::Normal,ai::Difficulty::Hard,ai::Difficulty::Absurd,
                     ai::Difficulty::Defensive,ai::Difficulty::AbsurdlyDefensive,ai::Difficulty::Passive,
                     ai::Difficulty::RetailEasy,ai::Difficulty::Classic,ai::Difficulty::RetailHard}) {
        const std::string name="level "+std::to_string(int(level));
        const Opening o=playOpening(vfs,reg,level,ticks);
        std::printf("  %s: %d structures, %d build orders, %d attacks\n",name.c_str(),o.begun,o.builds,o.attacks);
        check(o.builds>0 && o.begun>0,name+": the AI's commander opens a base from its build menu in two minutes");
        if (ai::defensiveLevel(level) || level==ai::Difficulty::Passive)
            check(o.attacks==0,name+": a defensive or passive level sends no attack");
    }
    const Opening a=playOpening(vfs,reg,ai::Difficulty::Normal,30*30),b=playOpening(vfs,reg,ai::Difficulty::Normal,30*30);
    check(a.hash==b.hash,"the same opening twice is the same game (lockstep)");
}

// A smart level's water-building search on a map smaller than its 4096 px limit
// (TaRetailBrain::kWaterScanMax). The map, 2048 px a side, has water deep enough for
// a shipyard -- one cell of it, so the type is not ruled out for the game
// (blockDryTypes) -- and no site anywhere. findSite widens the radius to the map's
// longer side and no further, so from there a failed search has nothing new to look
// at: the type's wait must double (1, 2, 4... minutes), as it does on a big map at the
// limit. It stayed a flat minute, the whole map walked again each time, because
// "searched out" was only ever read as "the radius reached 4096".
//
// The base is one with nothing more pressing to build (two extractors, power, two
// factories, 7 metal a second), so its construction aircraft pick the shipyard
// whenever it is free (chooseSmart). The world stands still and the AI's orders are
// dropped: only the brain's own clock runs, and its builders stay idle.
static void waterBackoff(const char* root) {
    auto vfs=hpi::mountRetailRoot(root);
    sim::TypeRegistry reg;sim::setupRegistry(reg,vfs);
    sim::World w;
    std::vector<uint8_t> heights(128*128,40);
    heights[size_t(8)*128+8]=0;
    w.setTerrain(std::move(heights),128,128,32);
    w.buildNavClasses(reg);w.setPathService(true);
    w.spawn(reg.find("armlab"),700.f,700.f,std::nullopt,0);
    w.spawn(reg.find("armvp"),1100.f,700.f,std::nullopt,0);
    w.spawn(reg.find("armmex"),600.f,1000.f,std::nullopt,0);
    w.spawn(reg.find("armmex"),700.f,1000.f,std::nullopt,0);
    w.spawn(reg.find("armsolar"),1300.f,1000.f,std::nullopt,0);
    for (int i=0;i<2;++i) w.spawn(reg.find("armca"),800.f+float(i)*80.f,1100.f,std::nullopt,0);
    w.setStartResources(0,100000.f,100000.f);
    for (int i=0;i<30;++i) w.tick(1.f/30.f);
    ai::Controller controller(0,reg,0x1234,ai::Difficulty::Normal);
    const auto* brain=controller.retailBrain();
    std::vector<uint32_t> waits;   // each failed shipyard search: how long the type then waits
    uint32_t until=0;
    for (uint32_t tick=0;tick<12*60*30;++tick) {
        auto& books=w.player(0).books;
        books.income[0]=1000;books.income[1]=7;
        controller.tick(w,tick,[](const net::Command&) {});
        const uint32_t u=brain->noSiteUntilOf("armsy");
        if (u==until) continue;
        until=u;
        waits.push_back(u-tick);
    }
    std::string seq;
    for (uint32_t x:waits) seq+=(seq.empty()?"":", ")+std::to_string(x);
    std::printf("  shipyard searches failed %zu times, waits in ticks: %s\n",waits.size(),seq.c_str());
    check(waits.size()>=3 && waits.front()==1800,
          "a smart builder on a small map with no shipyard site looks for one, fails, and the type waits a minute");
    check(std::is_sorted(waits.begin(),waits.end()) && !waits.empty() && waits.back()>=4*1800,
          "the wait doubles once the search has covered the map (was a flat minute on maps under 4096 px)");
}

// A smart level's geothermal plants (TaRetailBrain::findSite): only on a vent. On
// King of the Hill (four MarsVents at the summit) a base short of energy with the
// stores to pay for one -- two construction vehicles, factories, extractors, a solar
// plant, the books held there each tick -- builds armgeo, every Build order for one
// lands with a 'G' cell on a vent, and a plant goes up on one. On Ashap Plateau (no
// vent) the type is ruled out for the game (blockDryTypes) and never ordered. The
// sim refuses one off a vent (World::placementCheck, TotalA.exe 0x47d2e0); the
// generic lattice placed it anywhere before.
static bool onVent(const sim::World& w,const sim::UnitType& t,float x,float z) {
    const int ox=sim::footprintOrigin(sim::footprintSnap(sim::Fixed::fromFloat(x),t.footX),t.footX);
    const int oz=sim::footprintOrigin(sim::footprintSnap(sim::Fixed::fromFloat(z),t.footZ),t.footZ);
    for (int j=0;j<t.footZ;++j) for (int i=0;i<t.footX;++i)
        if (t.yardMap[size_t(j)*t.footX+i]=='G' && w.geothermalAt(ox+i,oz+j)) return true;
    return false;
}

static void geothermalAi(const char* root) {
    auto vfs=hpi::mountRetailRoot(root);
    sim::TypeRegistry reg;sim::setupRegistry(reg,vfs);
    const sim::UnitType* geo=reg.find("armgeo");
    if (!geo || !geo->needsGeothermal()) { check(false,"armgeo needs a vent"); return; }
    for (const char* mapName:{"Yerrot Mountains","Ashap Plateau"}) {
        sim::World w;
        sim::MatchConfig cfg;cfg.vfs=&vfs;cfg.mapPath=hpi::findMap(vfs,mapName);
        cfg.slots.resize(2);
        cfg.slots[0].used=true;cfg.slots[0].faction=0;cfg.slots[0].team=0;
        cfg.slots[1].used=true;cfg.slots[1].faction=1;cfg.slots[1].team=1;
        sim::setupMatch(w,reg,cfg);
        const auto vents=w.geothermalCells();
        const bool vented=!vents.empty();
        // The base: by the first vent on Yerrot Mountains, by its start on Ashap Plateau.
        float bx=0,bz=0;
        if (vented) {bx=float(vents.front().first*16+8);bz=float(vents.front().second*16+8);}
        else
            for (const auto& u:w.units()) if (u.alive() && u.player==0) {bx=u.x.toFloat();bz=u.z.toFloat();}
        w.spawn(reg.find("armlab"),bx-400.f,bz-400.f,std::nullopt,0);
        w.spawn(reg.find("armvp"),bx+400.f,bz-400.f,std::nullopt,0);
        w.spawn(reg.find("armmex"),bx-400.f,bz+400.f,std::nullopt,0);
        w.spawn(reg.find("armmex"),bx-300.f,bz+400.f,std::nullopt,0);
        w.spawn(reg.find("armsolar"),bx+400.f,bz+400.f,std::nullopt,0);
        for (int i=0;i<2;++i) w.spawn(reg.find("armcv"),bx-250.f+float(i)*80.f,bz+250.f,std::nullopt,0);
        for (int i=0;i<30;++i) w.tick(1.f/30.f);
        ai::Controller controller(0,reg,0x1234,ai::Difficulty::Normal);
        const auto* brain=controller.retailBrain();
        int orders=0,offVent=0;
        for (uint32_t tick=0;tick<5*60*30;++tick) {
            // Short of energy (under 30 a second), the stores full enough for a plant.
            auto& books=w.player(0).books;
            books.income[0]=10;books.income[1]=7;
            books.stored[0]=std::max(books.stored[0],20000.f);books.stored[1]=std::max(books.stored[1],5000.f);
            books.cap[0]=std::max(books.cap[0],100000.f);books.cap[1]=std::max(books.cap[1],10000.f);
            controller.tick(w,tick,[&](const net::Command& c) {
                const sim::UnitType* t=c.kind==net::Cmd::Build ? reg.find(c.type) : nullptr;
                if (t && t->needsGeothermal()) {++orders;offVent+=!onVent(w,*t,c.x,c.z);}
                sim::applyCommand(w,reg,c);
            });
            w.tick(1.f/30.f);
        }
        int plants=0,plantsOnVent=0;
        for (const auto& u:w.units())
            if (u.alive() && u.player==0 && u.type==geo) {++plants;plantsOnVent+=onVent(w,*geo,u.x.toFloat(),u.z.toFloat());}
        std::printf("  %s: %zu vent cells, %d armgeo orders (%d off a vent), %d plants (%d on a vent)\n",mapName,vents.size(),
                    orders,offVent,plants,plantsOnVent);
        if (vented) {
            check(orders>0 && offVent==0,std::string(mapName)+": the smart AI orders armgeo, only on a vent");
            check(plants>0 && plantsOnVent==plants,std::string(mapName)+": its geothermal plants stand on vents");
        } else {
            check(orders==0 && plants==0,std::string(mapName)+": no vent, no armgeo ordered");
            check(brain && brain->noSiteUntilOf("armgeo")==UINT32_MAX,std::string(mapName)+": the type is ruled out for the game");
        }
    }
}

// The smart levels' nukes (TaRetailBrain nukes_ / antiNukes_, chooseSmart and the
// stockpile button in its squad pass): with two factories and 20 metal + 800 energy
// a second, Hard and Absurd put up an anti-nuke (two once an enemy has a silo) and
// then one silo, and keep the silo one missile and each anti-nuke two in hand
// (MAKENUKE / MAKEANTI, only while energy is plentiful); Absurdly Defensive builds
// and stocks anti-nukes but no silo; Normal, Easy and the RETAIL levels build and
// stock neither. A long real game is too slow for ctest, so the AI is handed the
// economy and the buildings: an ARM base of three factories, extractors, fusion and
// two advanced kbot constructors (the builders of armamd / armsilo), its books held
// at 30 metal and 1000 energy a second (600 spent at most), the stores half full.
static void nukeAi(const char* root) {
    auto vfs=hpi::mountRetailRoot(root);
    sim::TypeRegistry reg;sim::setupRegistry(reg,vfs);
    const sim::UnitType* silo=reg.find("armsilo");
    const sim::UnitType* anti=reg.find("armamd");
    const sim::UnitType* builder=reg.find("armack");
    if (!silo || !anti || !builder) { check(false,"armsilo, armamd and armack are in the roster");return; }
    const auto& menu=reg.buildable("armack");
    check(std::find(menu.begin(),menu.end(),"armsilo")!=menu.end() && std::find(menu.begin(),menu.end(),"armamd")!=menu.end(),
          "the advanced kbot constructor builds armsilo and armamd");
    struct Result { int antiOrders=0,siloOrders=0,antis=0,silos=0,nukeStock=0,antiStock=0,makeNuke=0,makeAnti=0; };
    auto play=[&](ai::Difficulty level,bool enemySilo,bool given) {
        sim::World w;
        w.setSerialThreads(true);
        w.setPlayerCount(2);
        w.setTerrain(std::vector<uint8_t>(256*256,60),256,256,20);
        w.buildNavClasses(reg);w.setPathService(true);
        w.player(0).automaticGates=true;
        w.player(0).safeNukes=!ai::retailLevel(level);
        for (const auto& [id,x,z]:{std::tuple{"armlab",800.f,800.f},std::tuple{"armvp",1200.f,800.f},
                                   std::tuple{"armalab",1600.f,800.f},std::tuple{"armmex",700.f,1200.f},
                                   std::tuple{"armmex",800.f,1200.f},std::tuple{"armfus",1300.f,1300.f}})
            w.spawn(reg.find(id),x,z,std::nullopt,0);
        for (int i=0;i<2;++i) w.spawn(builder,900.f+float(i)*80.f,1500.f,std::nullopt,0);
        int givenSilo=0,givenAnti=0;
        if (given) {   // finished ones from the start: the stockpile button alone
            givenSilo=w.spawn(silo,2000.f,1500.f,std::nullopt,0);
            givenAnti=w.spawn(anti,2200.f,1200.f,std::nullopt,0);
        }
        w.spawn(reg.find("corcom"),3600.f,3600.f,std::nullopt,1);
        if (enemySilo) w.spawn(reg.find("corsilo"),3400.f,3400.f,std::nullopt,1);
        w.setStartResources(0,50000.f,5000.f);w.setStartResources(1,1000.f,1000.f);
        for (int i=0;i<30;++i) w.tick(1.f/30.f);
        ai::Controller controller(0,reg,0x1234,level);
        Result r;
        for (uint32_t tick=0;tick<4*60*30;++tick) {
            auto& books=w.player(0).books;
            books.income[0]=1000;books.income[1]=30;books.expense[0]=std::min(books.expense[0],600.f);
            books.cap[0]=std::max(books.cap[0],400000.f);books.cap[1]=std::max(books.cap[1],10000.f);
            books.stored[0]=std::max(books.stored[0],0.6f*books.cap[0]);books.stored[1]=std::max(books.stored[1],0.5f*books.cap[1]);
            controller.tick(w,tick,[&](const net::Command& c) {
                if (c.kind==net::Cmd::Build) {
                    if (std::string(c.type)=="armamd") ++r.antiOrders;
                    if (std::string(c.type)=="armsilo") ++r.siloOrders;
                }
                if (c.kind==net::Cmd::Train && std::string(c.type)=="MAKENUKE") ++r.makeNuke;
                if (c.kind==net::Cmd::Train && std::string(c.type)=="MAKEANTI") ++r.makeAnti;
                sim::applyCommand(w,reg,c);
            });
            w.tick(1.f/30.f);
        }
        for (const auto& u:w.units()) {
            if (!u.alive() || u.player!=0) continue;
            if (u.type==anti) ++r.antis;
            if (u.type==silo) ++r.silos;
        }
        if (given) {
            const sim::Unit* s=w.unit(givenSilo);const sim::Unit* a=w.unit(givenAnti);
            r.nukeStock=s ? int(s->stock[0])+w.queuedStock(*s,0) : -1;
            r.antiStock=a ? int(a->stock[0])+w.queuedStock(*a,0) : -1;
        }
        return r;
    };
    for (auto level:{ai::Difficulty::Hard,ai::Difficulty::Absurd,ai::Difficulty::AbsurdlyDefensive,ai::Difficulty::Normal,
                     ai::Difficulty::Easy,ai::Difficulty::RetailEasy,ai::Difficulty::Classic,ai::Difficulty::RetailHard}) {
        const std::string name="level "+std::to_string(int(level));
        const bool nukes=level==ai::Difficulty::Hard || level==ai::Difficulty::Absurd;
        const bool antis=nukes || level==ai::Difficulty::AbsurdlyDefensive;
        const Result b=play(level,false,false);
        std::printf("  %s builds: %d armamd orders (%d standing), %d armsilo orders (%d standing)\n",name.c_str(),
                    b.antiOrders,b.antis,b.siloOrders,b.silos);
        if (antis) check(b.antis==1,name+": builds one anti-nuke");
        else check(b.antiOrders==0 && b.antis==0,name+": builds no anti-nuke");
        if (nukes) check(b.silos==1,name+": then one silo");
        else check(b.siloOrders==0 && b.silos==0,name+": builds no silo");
        if (antis) {
            const Result e=play(level,true,false);
            std::printf("  %s with an enemy silo: %d armamd standing, %d armsilo\n",name.c_str(),e.antis,e.silos);
            check(e.antis==2,name+": two anti-nukes once an enemy has a silo");
        }
        const Result g=play(level,false,true);
        std::printf("  %s stocks: MAKENUKE x%d, MAKEANTI x%d; silo %d, anti-nuke %d in stock or queued\n",name.c_str(),
                    g.makeNuke,g.makeAnti,g.nukeStock,g.antiStock);
        check(nukes ? g.makeNuke>0 && g.nukeStock==1 : g.makeNuke==0 && g.nukeStock==0,
              name+(nukes ? ": keeps its silo one missile" : ": never stocks a silo"));
        check(antis ? g.makeAnti>0 && g.antiStock==2 : g.makeAnti==0 && g.antiStock==0,
              name+(antis ? ": keeps each anti-nuke two" : ": never stocks an anti-nuke"));
    }
}

int main(int argc,char** argv) {
    // <install> --geothermal: that check alone.
    if (argc>2 && std::string(argv[2])=="--geothermal") {
        geothermalAi(argv[1]);
        std::printf(fails ? "%d FAILED\n" : "all passed\n",fails);
        return fails ? 1 : 0;
    }
    // <install> --nukes: that check alone.
    if (argc>2 && std::string(argv[2])=="--nukes") {
        nukeAi(argv[1]);
        std::printf(fails ? "%d FAILED\n" : "all passed\n",fails);
        return fails ? 1 : 0;
    }
    levelWiring();
    if (argc>1) retailOpenings(argv[1]);
    if (argc>1) waterBackoff(argv[1]);
    if (argc>1) geothermalAi(argv[1]);
    if (argc>1) nukeAi(argv[1]);
    std::printf(fails ? "%d FAILED\n" : "all passed\n",fails);
    return fails ? 1 : 0;
}
