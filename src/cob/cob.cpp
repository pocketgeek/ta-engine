#include "cob/cob.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <climits>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ta::cob {

namespace {

uint32_t u32(const std::vector<uint8_t>& d, size_t off) {
    if (off + 4 > d.size()) throw std::runtime_error("COB read out of range");
    return d[off] | (d[off + 1] << 8) | (d[off + 2] << 16) | (uint32_t(d[off + 3]) << 24);
}

std::string cstr(const std::vector<uint8_t>& d, size_t off) {
    if (off >= d.size()) throw std::runtime_error("COB string out of range");
    const char* s = reinterpret_cast<const char*>(&d[off]);
    return std::string(s, strnlen(s, d.size() - off));
}

bool iequal(const std::string& a, const std::string& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(uint8_t(x)) == std::tolower(uint8_t(y));
           });
}

} // namespace

File load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::vector<uint8_t> d(std::filesystem::file_size(path));
    in.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(d.size()));
    return load(d, path.string());
}

File load(const std::vector<uint8_t>& d, const std::string& origin) {
    uint32_t version = u32(d, 0);
    if (version != 4 && version != 6)
        throw std::runtime_error(origin + ": unsupported COB version " +
                                 std::to_string(version));
    uint32_t numScripts = u32(d, 4);
    uint32_t numPieces = u32(d, 8);
    uint32_t codeWords = u32(d, 12);
    uint32_t numStatics = u32(d, 16);
    uint32_t offIndex = u32(d, 24);
    uint32_t offScriptNames = u32(d, 28);
    uint32_t offPieceNames = u32(d, 32);
    uint32_t offCode = u32(d, 36);

    // Nothing is allocated on the header's word: every table must lie inside
    // the file (in 64 bits: offset + count * 4 wraps in 32), and the counts
    // that size per-unit state have a ceiling. The shipped maxima are 25
    // scripts, 33 pieces and 10 statics (278 scripts of the GOG install).
    const auto bad = [&](const char* what) {
        throw std::runtime_error(origin + ": COB " + what);
    };
    const auto table = [&](uint32_t off, uint32_t count, const char* what) {
        if (count && uint64_t(off) + uint64_t(count) * 4 > d.size()) bad(what);
    };
    if (numScripts > kMaxScripts) bad("has too many scripts");
    if (numPieces > kMaxPieces) bad("has too many pieces");
    if (numStatics > kMaxStatics) bad("has too many static variables");
    table(offCode, codeWords, "code overruns the file");
    table(offIndex, numScripts, "script index overruns the file");
    table(offScriptNames, numScripts, "script names overrun the file");
    table(offPieceNames, numPieces, "piece names overrun the file");

    File f;
    f.origin = origin;
    f.numStatics = numStatics;
    f.code.resize(codeWords);
    for (uint32_t i = 0; i < codeWords; ++i) f.code[i] = u32(d, size_t(offCode) + size_t(i) * 4);

    // Every name may point at the same long string: their total is bounded by
    // the file, so the tables cannot cost more memory than the file has bytes.
    size_t nameBytes = 0;
    const auto name = [&](size_t at) {
        std::string s = cstr(d, u32(d, at));
        if ((nameBytes += s.size()) > d.size()) bad("names are longer than the file");
        return s;
    };
    f.scripts.reserve(numScripts);
    for (uint32_t i = 0; i < numScripts; ++i) {
        Script s;
        s.name = name(size_t(offScriptNames) + size_t(i) * 4);
        s.entry = u32(d, size_t(offIndex) + size_t(i) * 4);
        f.scripts.push_back(std::move(s));
    }
    f.pieces.reserve(numPieces);
    for (uint32_t i = 0; i < numPieces; ++i)
        f.pieces.push_back(name(size_t(offPieceNames) + size_t(i) * 4));

    // COB v6 name/string table (two extra header words past offCode): 0x2c = offset to
    // the name-offset array, 0x30 = its count. Indexed by PLAY_SOUND. Bounds-guarded
    // (absent/garbage on older/odd cobs -> empty).
    uint32_t offNames = u32(d, 0x2c);
    uint32_t numNames = u32(d, 0x30);
    if (numNames <= 4096 && offNames > 0 &&
        size_t(offNames) + size_t(numNames) * 4 <= d.size()) {
        f.names.reserve(numNames);
        for (uint32_t i = 0; i < numNames; ++i)
            f.names.push_back(name(size_t(offNames) + size_t(i) * 4));
    }
    f.createHold = createHold(f);
    return f;
}

namespace {
std::atomic<uint64_t> faultCount{0};
std::mutex faultMutex;
std::set<std::string> faultReported;   // "<origin>: <what>", the first 256
}

uint64_t scriptFaults() { return faultCount.load(std::memory_order_relaxed); }

void reportScriptFault(const File& f, uint32_t pc, const char* what) {
    faultCount.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(faultMutex);
    const std::string origin = f.origin.empty() ? "<memory>" : f.origin;
    if (faultReported.size() >= 256 || !faultReported.insert(origin + ": " + what).second) return;
    // The script whose entry is the last at or before the faulting word.
    const Script* in = nullptr;
    for (const auto& script : f.scripts)
        if (script.entry <= pc && (!in || script.entry >= in->entry)) in = &script;
    std::fprintf(stderr, "COB script fault: %s, script %s, word %u: %s (thread ended; each kind is reported once per script file)\n",
                 origin.c_str(), in ? in->name.c_str() : "?", pc, what);
}

int File::scriptIndexExact(const char* name) const {
    for (size_t i = 0; i < scripts.size(); ++i)
        if (scripts[i].name == name) return int(i);
    return -1;
}

int File::scriptIndex(const std::string& name) const {
    for (size_t i = 0; i < scripts.size(); ++i)
        if (iequal(scripts[i].name, name)) return int(i);
    return -1;
}

namespace {

struct OpInfo {
    uint32_t op;
    const char* name;
    int args;   // trailing argument words
};

// TA/TA COB opcode set.
const OpInfo kOps[] = {
    {0x10001000, "MOVE", 2},          // piece, axis; target+speed on stack
    {0x10002000, "TURN", 2},
    {0x10003000, "SPIN", 2},
    {0x10004000, "STOP_SPIN", 2},
    {0x10005000, "SHOW", 1},
    {0x10006000, "HIDE", 1},
    {0x10007000, "CACHE", 1},
    {0x10008000, "DONT_CACHE", 1},
    {0x10009000, "RENDER_ON", 1},     // 1-arg cosmetic piece render flags (ignored)
    {0x1000A000, "RENDER_OFF", 1},
    {0x1000B000, "MOVE_NOW", 2},
    {0x1000C000, "TURN_NOW", 2},
    {0x1000D000, "SHADE", 1},
    {0x1000E000, "DONT_SHADE", 1},
    {0x1000F000, "EMIT_SFX", 1},      // pops the packed sfx-type code
    {0x10011000, "WAIT_TURN", 2},
    {0x10012000, "WAIT_MOVE", 2},
    {0x10013000, "SLEEP", 0},
    {0x10021001, "PUSH_CONST", 1},
    {0x10021002, "PUSH_LOCAL", 1},
    {0x10021004, "PUSH_STATIC", 1},
    {0x10022000, "CREATE_LOCAL", 0},
    {0x10023002, "POP_LOCAL", 1},
    {0x10023004, "POP_STATIC", 1},
    {0x10024000, "POP_STACK", 0},
    {0x10031000, "ADD", 0},
    {0x10032000, "SUB", 0},
    {0x10033000, "MUL", 0},
    {0x10034000, "DIV", 0},
    {0x10035000, "AND", 0},           // 5=AND 6=OR 7=XOR 8=NOT 9=SHL A=SHR B=MOD: read from
    {0x10036000, "OR", 0},            // KINGDOMS.icd's dispatch (@0x56c966), unverified for TotalA.exe
    {0x10037000, "XOR", 0},
    {0x10038000, "NOT", 0},           // unary
    {0x10039000, "SHL", 0},
    {0x1003A000, "SHR", 0},
    {0x1003B000, "MOD", 0},
    {0x10041000, "RAND", 0},
    {0x10042000, "GET_UNIT_VALUE", 0},
    {0x10043000, "GET", 0},
    {0x10051000, "LESS", 0},
    {0x10052000, "LESS_EQ", 0},
    {0x10053000, "GREATER", 0},
    {0x10054000, "GREATER_EQ", 0},
    {0x10055000, "EQ", 0},
    {0x10056000, "NOT_EQ", 0},
    {0x10057000, "AND", 0},
    {0x10058000, "OR", 0},
    {0x10059000, "XOR", 0},
    {0x1005A000, "NOT", 0},
    {0x10061000, "START_SCRIPT", 2},  // script, paramCount
    {0x10062000, "CALL_SCRIPT", 2},
    {0x10064000, "JUMP", 1},
    {0x10065000, "RETURN", 0},
    {0x10066000, "JUMP_IF_FALSE", 1},
    {0x10067000, "SIGNAL", 0},
    {0x10068000, "SET_SIGNAL_MASK", 0},
    {0x10071000, "EXPLODE", 1},
    {0x10072000, "PLAY_SOUND", 1},
    {0x10082000, "SET_UNIT_VALUE", 0},
    {0x10083000, "ATTACH_UNIT", 0},
    {0x10084000, "DROP_UNIT", 0},
};

const OpInfo* findOp(uint32_t op) {
    for (const auto& o : kOps)
        if (o.op == op) return &o;
    return nullptr;
}

} // namespace

std::vector<uint8_t> explosionReachability(const File& f) {
    const size_t count=f.code.size();
    std::vector<uint8_t> unsafe(count);
    std::vector<std::vector<size_t>> predecessors(count);
    std::vector<size_t> work;
    const auto mark=[&](size_t pc) {
        if(!unsafe[pc]) {unsafe[pc]=1;work.push_back(pc);}
    };
    for(size_t pc=0;pc<count;++pc) {
        const auto op=f.code[pc];const auto* info=findOp(op);
        if(!info || op==0x10071000) {mark(pc);continue;}
        const size_t next=pc+1+info->args;
        if(next>count) {mark(pc);continue;}
        const auto edge=[&](size_t target) {
            if(target>=count)mark(pc);
            else predecessors[target].push_back(pc);
        };
        if(op==0x10065000)continue;
        if(op==0x10064000) {edge(f.code[pc+1]);continue;}
        edge(next);
        if(op==0x10066000)edge(f.code[pc+1]);
        if(op==0x10061000 || op==0x10062000) {
            const auto script=f.code[pc+1];
            if(script>=f.scripts.size())mark(pc);
            else edge(f.scripts[script].entry);
        }
    }
    for(size_t i=0;i<work.size();++i)
        for(const auto pc:predecessors[work[i]])mark(pc);
    return unsafe;
}

CreateHold createHold(const File& f) {
    const int create = f.scriptIndex("Create");
    if (create < 0 || f.scripts[size_t(create)].entry >= f.code.size()) return {};
    const uint32_t begin = f.scripts[size_t(create)].entry;
    uint32_t end = uint32_t(f.code.size());
    for (const auto& script : f.scripts)
        if (script.entry > begin) end = std::min(end, script.entry);
    // Can a RETURN be reached from the entry? Unknown words end a path.
    std::vector<uint8_t> seen(end - begin);
    std::vector<uint32_t> work{begin};
    while (!work.empty()) {
        const uint32_t pc = work.back();
        work.pop_back();
        if (pc < begin || pc >= end || seen[pc - begin]) continue;
        seen[pc - begin] = 1;
        const auto op = f.code[pc];
        const auto* info = findOp(op);
        if (!info || pc + 1 + uint32_t(info->args) > end) continue;
        if (op == 0x10065000) return {begin, end};
        if (op == 0x10064000) { work.push_back(f.code[pc + 1]); continue; }
        if (op == 0x10066000) work.push_back(f.code[pc + 1]);
        work.push_back(pc + 1 + uint32_t(info->args));
    }
    // It cannot return: hold only until its build-wait lets it through.
    bool read = false;
    for (uint32_t pc = begin; pc < end;) {
        const auto op = f.code[pc];
        const auto* info = findOp(op);
        if (!info || pc + 1 + uint32_t(info->args) > end) break;   // a word cut off by the end
        if (op == 0x10042000 && pc >= begin + 2 && f.code[pc - 2] == 0x10021001 && f.code[pc - 1] == 17)
            read = true;
        if (read && op == 0x10066000) {
            const uint32_t exit = f.code[pc + 1];
            return exit > begin && exit <= end ? CreateHold{begin, exit} : CreateHold{};
        }
        pc += 1 + uint32_t(info->args);
    }
    return {};
}

int32_t transportBoomReach(const File& f) {
    const int index = f.scriptIndex("BoomCalc");
    if (index < 0 || f.scripts[size_t(index)].entry >= f.code.size()) return 0;
    const uint32_t begin = f.scripts[size_t(index)].entry;
    uint32_t end = uint32_t(f.code.size());
    for (const auto& script : f.scripts)
        if (script.entry > begin) end = std::min(end, script.entry);
    // Decode the straight-line body: [pc, op, arg].
    struct Word { uint32_t op, arg; };
    std::vector<Word> body;
    for (uint32_t pc = begin; pc < end;) {
        const auto* info = findOp(f.code[pc]);
        if (!info || pc + 1 + uint32_t(info->args) > end) break;
        body.push_back({f.code[pc], info->args ? f.code[pc + 1] : 0});
        pc += 1 + uint32_t(info->args);
    }
    constexpr uint32_t pushConst = 0x10021001, pushStatic = 0x10021004, popStatic = 0x10023004,
                       sub = 0x10032000, less = 0x10051000;
    // The last `PUSH_STATIC s; PUSH_CONST limit; LESS` is the boom_ok test.
    for (size_t i = body.size(); i-- > 2;) {
        if (body[i].op != less || body[i - 1].op != pushConst || body[i - 2].op != pushStatic) continue;
        const uint32_t boomLen = body[i - 2].arg;
        const int64_t limit = std::bit_cast<int32_t>(body[i - 1].arg);
        // ... and the store that set boom_len: `PUSH_CONST off; SUB; POP_STATIC s`.
        for (size_t j = i - 2; j-- > 2;) {
            if (body[j].op != popStatic || body[j].arg != boomLen) continue;
            const int64_t offset = body[j - 1].op == sub && body[j - 2].op == pushConst ?
                std::bit_cast<int32_t>(body[j - 2].arg) : 0;
            const int64_t reach = limit + offset;
            return reach > 0 && reach <= INT32_MAX ? int32_t(reach) : 0;
        }
        return 0;
    }
    return 0;
}

int queryTransportPiece(const File& f) {
    const int index = f.scriptIndex("QueryTransport");
    if (index < 0 || f.scripts[size_t(index)].entry >= f.code.size()) return -1;
    const uint32_t begin = f.scripts[size_t(index)].entry;
    uint32_t end = uint32_t(f.code.size());
    for (const auto& script : f.scripts)
        if (script.entry > begin) end = std::min(end, script.entry);
    constexpr uint32_t pushConst = 0x10021001, popLocal = 0x10023002;
    uint32_t previousOp = 0, previousArg = 0;
    for (uint32_t pc = begin; pc < end;) {
        const auto* info = findOp(f.code[pc]);
        if (!info || pc + 1 + uint32_t(info->args) > end) break;
        const uint32_t op = f.code[pc], arg = info->args ? f.code[pc + 1] : 0;
        if (op == popLocal && arg == 0 && previousOp == pushConst)
            return std::bit_cast<int32_t>(previousArg);
        previousOp = op; previousArg = arg;
        pc += 1 + uint32_t(info->args);
    }
    return -1;
}

std::vector<uint8_t> gaitCode(const File& f) {
    const auto gait=[](std::string name) {
        std::transform(name.begin(),name.end(),name.begin(),[](char c){return char(std::tolower(uint8_t(c)));});
        if(name.find("control")!=std::string::npos)return false;
        for(const char* prefix:{"walk","def_walk","swim","stumble","wheel_"})
            if(name.starts_with(prefix))return true;
        for(const char* exact:{"row","slowrow","fastrow","drive","superdynamicwheelspinner"})
            if(name==exact)return true;
        return false;
    };
    std::vector<uint32_t> entries;
    for(const auto& script:f.scripts)entries.push_back(script.entry);
    std::sort(entries.begin(),entries.end());
    std::vector<uint8_t> code;
    for(const auto& script:f.scripts) {
        if(!gait(script.name) || script.entry>=f.code.size())continue;
        const auto next=std::upper_bound(entries.begin(),entries.end(),script.entry);
        const size_t end=next==entries.end() ? f.code.size() : std::min<size_t>(*next,f.code.size());
        if(code.empty())code.resize(f.code.size());
        std::fill(code.begin()+script.entry,code.begin()+std::ptrdiff_t(end),uint8_t(1));
    }
    return code;
}

std::string disassemble(const File& f, int script) {
    if (script < 0 || size_t(script) >= f.scripts.size())
        throw std::runtime_error("bad script index");
    uint32_t pc = f.scripts[script].entry;
    uint32_t end = script + 1 < int(f.scripts.size()) ? f.scripts[script + 1].entry
                                                      : uint32_t(f.code.size());
    std::ostringstream out;
    out << f.scripts[script].name << ":\n";
    while (pc < end && pc < f.code.size()) {
        uint32_t op = f.code[pc];
        const OpInfo* info = findOp(op);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%6u: ", pc);
        out << buf;
        if (!info) {
            std::snprintf(buf, sizeof buf, "0x%08x ?", op);
            out << buf << "\n";
            ++pc;
            continue;
        }
        out << info->name;
        for (int a = 0; a < info->args && pc + 1 + a < f.code.size(); ++a)
            out << " " << int32_t(f.code[pc + 1 + a]);
        // Annotate PLAY_SOUND's name-table operand with the sound it names.
        if (op == 0x10072000 /*PLAY_SOUND*/ && pc + 1 < f.code.size()) {
            const std::string& nm = f.name(f.code[pc + 1]);
            if (!nm.empty()) out << "   ; \"" << nm << "\"";
        }
        out << "\n";
        pc += 1 + uint32_t(info->args);
    }
    return out.str();
}

} // namespace ta::cob
