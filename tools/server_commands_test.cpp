#include "server/commands.h"
#include <cstdio>
#include <limits>

int main() {
    using namespace ta::net;
    int failures=0;
    auto check=[&](bool ok,const char* name) {
        if (!ok) {std::fprintf(stderr,"FAIL: %s\n",name);++failures;}
    };
    auto batch=[](Command c) {Writer w;w.u32(1);w.cmd(c);return w.b;};
    for (unsigned kind=0;kind<=unsigned(Cmd::RetiredAreaBuild);++kind) {
        Command c;c.kind=Cmd(kind);c.x=16384;c.z=-100;c.x2=200;c.z2=300;
        // Kingdoms' lodestone area build and weapon switch are retired; the
        // area reclaim is kept.
        const bool retired=c.kind==Cmd::RetiredAreaBuild || c.kind==Cmd::SetWeapon;
        check(ta::srv::validPlayerCommands(batch(c))!=retired,"valid command kind");
    }
    for (float v:{std::numeric_limits<float>::quiet_NaN(),
                  std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),
                  32768.0f,-32769.0f,1e30f}) {
        for (int axis=0;axis<4;++axis) {
            for(Cmd kind:{Cmd::ReclaimArea,Cmd::RetiredAreaBuild}) {
                Command c;c.kind=kind;
                (axis==0?c.x:axis==1?c.z:axis==2?c.x2:c.z2)=v;
                check(!ta::srv::validPlayerCommands(batch(c)),"unsafe coordinate");
            }
        }
    }
    Command c;c.kind=Cmd(255);
    check(!ta::srv::validPlayerCommands(batch(c)),"unknown command");
    for (Cmd kind:{Cmd::Train,Cmd::Unqueue}) {
        c.kind=kind;
        for (int n:{0,1,5,10}) {
            c.targetId=n;
            check(ta::srv::validPlayerCommands(batch(c)),"normal production count");
        }
        for (int n:{-1,11,std::numeric_limits<int>::max()}) {
            c.targetId=n;
            check(!ta::srv::validPlayerCommands(batch(c)),"unsafe production count");
        }
    }
    // The same counts in a tick bundle: a replay file's (strict) does not load with one
    // out of range; the live stream's decodes (the sim holds the count, applyCommand).
    for (Cmd kind:{Cmd::Train,Cmd::Unqueue}) {
        const auto decodes=[&](int n,bool strict) {
            Command t;t.kind=kind;t.targetId=n;
            Writer w;putBundle(w,7,{t},{});
            Reader r(w.b.data(),w.b.size());uint32_t tick=0;Bundle out;
            return getBundle(r,tick,out,strict) && tick==7 && out.cmds.size()==1 && out.cmds[0].targetId==n;
        };
        for (int n:{0,1,5,kMaxProductionBatch})
            check(decodes(n,true) && decodes(n,false),"a replay bundle carries a normal production count");
        for (int n:{-1,kMaxProductionBatch+1,std::numeric_limits<int>::max(),std::numeric_limits<int>::min()}) {
            check(!decodes(n,true),"a replay bundle with an unsafe production count does not load");
            check(decodes(n,false),"the live stream still decodes it");
        }
    }
    {
        // Another verb's targetId is a unit id, not a count.
        Command t;t.kind=Cmd::Attack;t.targetId=123456;
        Writer w;putBundle(w,7,{t},{});
        Reader r(w.b.data(),w.b.size());uint32_t tick=0;Bundle out;
        check(getBundle(r,tick,out,true),"a target id is not a production count");
    }
    // A --no-auth server's player names (cleanPlayerName).
    check(cleanPlayerName("Alice")=="Alice" && cleanPlayerName("  Bob the Builder  ")=="Bob the Builder","an ordinary name is kept, trimmed");
    check(cleanPlayerName("")=="" && cleanPlayerName("   ")=="" && cleanPlayerName(std::string(40,'\0'))=="" &&
          cleanPlayerName("\x1b[2J\r\n\t")=="[2J","nothing printable left is no name; control bytes go");
    check(cleanPlayerName(std::string("A\0B",3))=="AB" && cleanPlayerName("J\xc3\xb6rg\x7f")=="Jrg","only printable ASCII stays");
    check(cleanPlayerName(std::string(4096,'x')).size()==kPlayerNameMax,"a name is at most kPlayerNameMax bytes");
    check(cleanPlayerName(std::string(kPlayerNameMax-1,'x')+"  yy")==std::string(kPlayerNameMax-1,'x'),"the cut leaves no trailing space");
    std::vector<Command> parsed;
    c=Command{};
    Writer large;large.u32(512);
    for(int i=0;i<512;++i){c.unitId=i;large.cmd(c);}
    check(ta::srv::parsePlayerCommands(large.b,parsed) && parsed.size()==512 && parsed.back().unitId==511,"large batch decoded once in order");
    c=Command{};
    c.kind=Cmd::Move;auto bytes=batch(c);
    for(size_t n=0;n<bytes.size();++n)
        check(!ta::srv::validPlayerCommands(std::vector<uint8_t>(bytes.begin(),bytes.begin()+n)),"truncated batch");
    bytes.push_back(0);
    check(!ta::srv::validPlayerCommands(bytes),"trailing bytes");
    Writer w;w.u32(0);
    check(ta::srv::validPlayerCommands(w.b),"empty batch");
    w.b[0]=255;
    check(!ta::srv::validPlayerCommands(w.b),"impossible count");
    return failures?1:0;
}
