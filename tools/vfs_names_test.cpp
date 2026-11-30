#include "hpi/hpi.h"
#include "util/virtualpath.h"
#include "sim/matchsetup.h"
#include <chrono>
#include <clocale>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "util/u8path.h"

static void require(bool b,const char* m) { if(!b) throw std::runtime_error(m); }
int main(int argc,char** argv) {
    namespace fs=std::filesystem;
    std::setlocale(LC_ALL,"C"); // Match the default Windows release process locale.
    const auto root=fs::temp_directory_path()/ta::u8path("ta-vfs-\xc3\xa9-\xe6\xb0\xb4-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        fs::create_directories(root/"Maps");
        const std::string unicode="Maps/\xc3\x89tang \xe6\xb0\xb4.tnt";
        const std::string legacy="Maps/Legacy \xe9.tnt";
        const std::string archived="Maps/Archive \xe6\xb0\xb4.tnt";
        const std::vector<uint8_t> data{'m','a','p'};
        { std::ofstream f(root/ta::u8path(unicode),std::ios::binary); f.write("map",3); }
        { auto bytes=ta::hpi::pack({{legacy,data},{archived,data}});
          std::ofstream f(root/ta::u8path("\xe6\xb0\xb4.hpi"),std::ios::binary);
          f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()); }
        { // Close mapped archives before deleting their directory on Windows.
            ta::hpi::Vfs vfs;
            vfs.addLayer(ta::hpi::MountSet(root));
            auto maps=ta::hpi::listMaps(vfs);
            require(maps.size()==3,"all Unicode and legacy maps listed");
            for(const auto& path:{unicode,legacy,archived}) {
                const auto name=ta::vpath::stem(path);
                require(ta::hpi::findMap(vfs,name)==path,"map lookup preserves name bytes");
                require(vfs.has(path),"map exists");
                require(vfs.read(path)==data,"map read succeeds");

                require(ta::vpath::extension(ta::vpath::replaceExtension(path,".ota"))==".ota","metadata sibling");
            }
            require(ta::vpath::stem("Maps\\a.b.tnt")=="a.b","backslash path");
            require(ta::vpath::extension("dir.dot/file").empty(),"directory dot is not extension");
            require(ta::vpath::stem(".hidden")==".hidden","dotfile stem");
            // Downloaded-map terrain may replace stock keys for that map, but
            // generated maps must see the retail tile (explicit user overrides win).
            const auto writeTile=[&](const char* dir,const char* value) {
                fs::create_directories(root/dir/"terrain");
                std::ofstream f(root/dir/"terrain"/"12345678.jpg");f<<value;
            };
            writeTile("base","stock");writeTile("download","map");writeTile("override","user");
            ta::hpi::Vfs scoped;
            scoped.addLayer(ta::hpi::MountSet(root/"base"));
            scoped.addLayer(ta::hpi::MountSet(root/"download"),"",true);
            const auto tile=[&](bool stock) {auto b=scoped.read("terrain/12345678.jpg",stock);return std::string(b.begin(),b.end());};
            require(tile(false)=="map"&&tile(true)=="stock","generated terrain ignores map reskins");
            scoped.addLayer(ta::hpi::MountSet(root/"override"));
            require(tile(false)=="user"&&tile(true)=="user","explicit user terrain override retained");
            // The retail Boneyards/ folder (the Darien Crusades campaign art) is not mounted.
            const auto artRoot = root / "crusades-root";
            fs::create_directories(artRoot / "Boneyards" / "Metagame");
            { std::ofstream f(artRoot / "Boneyards" / "Metagame" / "Darien.def"); f << "synthetic"; }
            {
                auto artVfs = ta::hpi::mountRetailRoot(artRoot);
                require(!artVfs.has("Boneyards/Metagame/Darien.def", true), "Boneyards campaign art mounted");
                require(artVfs.list("Boneyards/Metagame", true).empty(), "Boneyards folder listed");
            }
            if(argc>1) {
                auto real=ta::hpi::mountRetailRoot(ta::u8path(argv[1]));
                auto all=ta::hpi::listMaps(real);
                unsigned checked=0;
                for(const auto& [name,path]:all) {
                    if(name.find_first_of("\xba\xe9") == std::string::npos) continue;
                    require(ta::hpi::findMap(real,name)==path,"installed map lookup");
                    require(!real.read(path).empty(),"installed map data readable");
                    require(!ta::sim::parseStartPositions(real,path).empty(),"installed map start positions");
                    ++checked;
                }
                require(checked>=2,"installed legacy-named maps covered");
                std::cout<<"Installed map catalog: "<<all.size()<<" maps, "<<checked<<" legacy-named maps read\n";
            }
        }
        {   // Malformed archives are refused (and skipped by a mount) instead of
            // overflowing the stack, walking forever or allocating what a header claims.
            using Bytes=std::vector<uint8_t>;
            const auto u32=[](Bytes& b,uint32_t v){for(int i=0;i<4;++i)b.push_back(uint8_t(v>>(8*i)));};
            // An HPI v2 archive: 32-byte header, then the directory and name blocks.
            const auto v2=[&](const Bytes& dir,const Bytes& names,uint32_t dirSize=~0u) {
                Bytes b{'H','A','P','I'};u32(b,0x00020000);
                u32(b,32);u32(b,dirSize==~0u?uint32_t(dir.size()):dirSize);
                u32(b,uint32_t(32+dir.size()));u32(b,uint32_t(names.size()));u32(b,32);u32(b,0);
                b.insert(b.end(),dir.begin(),dir.end());b.insert(b.end(),names.begin(),names.end());
                return b;
            };
            const auto dirEntry=[&](Bytes& b,uint32_t name,uint32_t firstSub,uint32_t subs,uint32_t firstFile,uint32_t files) {
                u32(b,name);u32(b,firstSub);u32(b,subs);u32(b,firstFile);u32(b,files);};
            const auto bad=root/"bad";fs::create_directories(bad);
            const auto refused=[&](const char* name,const Bytes& bytes,const char* what) {
                { std::ofstream f(bad/name,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size())); }
                bool threw=false;
                try { ta::hpi::Archive archive(bad/name); } catch(const std::exception&) { threw=true; }
                require(threw,what);
            };
            Bytes dir;
            dirEntry(dir,0,0,1,0,0);
            refused("self.hpi",v2(dir,{0}),"a v2 directory that contains itself is refused");
            dir.clear();   // 40 levels of two nameless directories, both naming the next pair
            dirEntry(dir,0,20,2,0,0);
            for(uint32_t level=0;level<40;++level)for(int k=0;k<2;++k)dirEntry(dir,0,level<39?20+(level+1)*40:0,level<39?2:0,0,0);
            refused("fanout.hpi",v2(dir,{0}),"a v2 directory tree past the entry budget is refused");
            dir.clear();
            dirEntry(dir,0,20,0xffffffffu,0,0);dirEntry(dir,0,0,0,0,0);
            refused("subcount.hpi",v2(dir,{0}),"a v2 subdirectory count past the block is refused");
            dir.clear();
            dirEntry(dir,0,0,0,20,0xffffffffu);for(int i=0;i<6;++i)u32(dir,0);
            refused("filecount.hpi",v2(dir,{0}),"a v2 file count past the block is refused");
            dir.clear();
            dirEntry(dir,0,0,0,0,0);
            refused("dirsize.hpi",v2(dir,{0},0xfffffff0u),"a v2 directory block past the file is refused");
            {   // The directory block as one zlib SQSH chunk of 8 bytes claiming 4 GiB.
                Bytes chunk{'S','Q','S','H',2,2,0};u32(chunk,8);u32(chunk,0xffffffffu);u32(chunk,0);
                chunk.insert(chunk.end(),8,0);
                refused("bomb.hpi",v2(chunk,{0}),"a chunk claiming more than it can inflate to is refused");
            }
            {   // HPI v1: a directory whose two entries are both itself.
                Bytes b{'H','A','P','I'};u32(b,0x00010000);u32(b,48);u32(b,0);u32(b,20);
                u32(b,2);u32(b,28);                       // dir at 20: two entries at 28
                for(int i=0;i<2;++i){u32(b,46);u32(b,20);b.push_back(1);}
                b.push_back('a');b.push_back(0);
                require(b.size()==48,"v1 fixture size");
                refused("self1.hpi",b,"a v1 directory that contains itself is refused");
            }
            {   // A readable directory whose one file is a chunk claiming far more
                // than the entry's ten bytes: the archive opens, the read is refused.
                Bytes chunk{'S','Q','S','H',2,2,0};u32(chunk,64);u32(chunk,60000);u32(chunk,0);
                chunk.insert(chunk.end(),64,0);
                Bytes names{0,'f',0};
                dir.clear();dirEntry(dir,0,0,0,20,1);
                u32(dir,1);u32(dir,uint32_t(32+44+names.size()));u32(dir,10);u32(dir,uint32_t(chunk.size()));u32(dir,0);u32(dir,0);
                auto bytes=v2(dir,names);bytes.insert(bytes.end(),chunk.begin(),chunk.end());
                { std::ofstream f(bad/"entry.hpi",std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size())); }
                ta::hpi::Archive archive(bad/"entry.hpi");
                require(archive.entries().size()==1 && archive.entries()[0].decompressedSize==10,"oversized-chunk fixture opens");
                bool threw=false;
                try { archive.read(archive.entries()[0]); } catch(const std::exception&) { threw=true; }
                require(threw,"a chunk larger than its entry is refused");
            }
            {   // A mount skips every one of them and still serves the good archive beside them.
                auto good=ta::hpi::pack({{"sounds/ok.wav",data}});
                std::ofstream f(bad/"good.hpi",std::ios::binary);f.write(reinterpret_cast<const char*>(good.data()),std::streamsize(good.size()));
            }
            ta::hpi::MountSet mount(bad);
            require(mount.read("sounds/ok.wav")==data,"a mount skips malformed archives");
            require(mount.sizeOf("sounds/ok.wav")==uint64_t(data.size()) && !mount.sizeOf("sounds/none.wav"),"entry size without reading");
        }
        fs::remove_all(root);
        std::cout<<"PASS: Unicode loose maps and byte-preserved archive maps in C locale\n";
    } catch(const std::exception& e) {
        std::cerr<<"FAIL: "<<e.what()<<'\n';
        std::error_code ec;fs::remove_all(root,ec);return 1;
    }
}
