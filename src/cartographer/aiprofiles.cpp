#include "cartographer/aiprofiles.h"

#include "sim/sim.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace cart {

namespace {

using ta::ai::ClassicCatalogue;

// The profile grammar's tokenizer, as ai::ClassicProfile::execute reads a line
// (retail 0x538a20): C isspace separates tokens and '#' ends the line.
bool cSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
char lowerAscii(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = lowerAscii(c);
    return out;
}
std::vector<std::string_view> classicTokens(std::string_view line) {
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && cSpace(line[i])) ++i;
        if (i == line.size() || line[i] == '#') break;
        const size_t start = i;
        while (i < line.size() && !cSpace(line[i]) && line[i] != '#') ++i;
        out.push_back(line.substr(start, i - start));
        if (i < line.size() && line[i] == '#') break;
    }
    return out;
}
bool blankLine(std::string_view line) {
    return std::all_of(line.begin(), line.end(), [](char c) { return cSpace(c); });
}
// Lines as the parser sees them: split at '\n'; a final newline adds no line.
std::vector<std::string_view> splitLines(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t start = 0; start < text.size();) {
        const size_t end = text.find('\n', start);
        if (end == std::string_view::npos) { out.push_back(text.substr(start)); break; }
        out.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return out;
}
// A kept line in LF form: a CR is whitespace to the parser.
std::string withoutCr(std::string_view line) {
    while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    std::string out(line);
    std::replace(out.begin(), out.end(), '\r', ' ');
    return out;
}
std::vector<std::string_view> spaceParts(std::string_view line) {
    std::vector<std::string_view> out;
    for (size_t start = 0;;) {
        const size_t end = line.find(' ', start);
        out.push_back(line.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
        if (end == std::string_view::npos) return out;
        start = end + 1;
    }
}

constexpr std::string_view kNote = "// Units not listed are built at full chance with no limit.";
constexpr std::string_view kGroupMarker = "// group rules";
constexpr std::string_view kKeptMarker = "// kept from the original file (no effect)";

std::string groupLine(const AiGroupRule& g) {
    std::string line = std::string(g.weight ? "weight " : "limit ") + g.word;
    if (!g.value.empty()) line += " " + g.value;
    return line;
}
std::string sanitizedHeader(std::string_view h) {
    std::string out;
    for (unsigned char c : h) out.push_back(c < 32 ? ' ' : c >= 127 ? '?' : char(c));   // ASCII only
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Edit distance, for "Did you mean".
size_t distance(std::string_view a, std::string_view b) {
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diag = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t up = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diag = up;
        }
    }
    return row[b.size()];
}
template <class Names>
std::string nearest(const std::string& word, const Names& names) {
    std::string best;
    size_t bestDistance = std::max<size_t>(2, word.size() / 4) + 1;
    for (const auto& candidate : names) {
        const std::string& name = candidate;
        if (name.empty() || name == word) continue;
        const size_t d = distance(word, name);
        if (d < bestDistance || (d == bestDistance && !best.empty() && name < best)) {
            if (d < bestDistance) bestDistance = d;
            best = name;
        }
    }
    return best;
}

std::string inQuotes(std::string_view s) { return "'" + std::string(s) + "'"; }

} // namespace

bool AiDraft::empty() const {
    if (asWritten) return original.empty();
    return groups.empty() && kept.empty() &&
           std::all_of(units.begin(), units.end(), [](const auto& u) { return u.second.empty(); });
}

std::string classicChanceText(int p) {
    if (p >= 100) return "1";
    if (p <= 0) return "0";
    const int v = p * 10 + 5;   // 15 .. 995
    std::string out = "0.";
    out.push_back(char('0' + v / 100));
    out.push_back(char('0' + v / 10 % 10));
    out.push_back(char('0' + v % 10));
    return out;
}

bool classicCanSingleOut(const ClassicCatalogue& catalogue, const std::string& name) {
    const auto it = catalogue.byName.find(lowered(name));
    return it != catalogue.byName.end() && it->second != 0;
}

// ---- attribution ---------------------------------------------------------------------

std::vector<AiLine> attributeAiLines(std::string_view text, const ClassicCatalogue& catalogue) {
    std::vector<AiLine> out;
    const auto lines = splitLines(text);
    out.reserve(lines.size());
    std::vector<int> prefLock(catalogue.size()), limitLock(catalogue.size());
    std::vector<std::vector<int>> scaled(catalogue.size());
    for (size_t n = 0; n < lines.size(); ++n) {
        AiLine line;
        line.number = int(n + 1);
        line.text = lines[n];
        const auto t = classicTokens(lines[n]);
        if (t.empty()) {
            line.what = blankLine(lines[n]) ? AiLine::What::Blank : AiLine::What::Comment;
            out.push_back(std::move(line));
            continue;
        }
        line.command = std::string(t[0]);
        if (t[0].substr(0, 2) == "//") { line.what = AiLine::What::Comment; out.push_back(std::move(line)); continue; }
        const std::string command = lowered(t[0]);
        if (t.size() > 1) line.word = lowered(t[1]);
        if (t.size() > 2) { line.value = std::string(t[2]); line.hasValue = true; }
        if (command != "weight" && command != "limit") { line.what = AiLine::What::Other; out.push_back(std::move(line)); continue; }
        line.weight = command == "weight";
        const auto it = catalogue.byName.find(line.word);
        if (it != catalogue.byName.end() && it->second != 0) {
            line.unit = it->second;
            auto& lock = line.weight ? prefLock : limitLock;
            if (lock[line.unit]) {
                line.what = AiLine::What::Shadowed;
                line.by = lock[line.unit];
            } else {
                line.what = AiLine::What::Exact;
                lock[line.unit] = line.number;
                if (line.weight) line.combines = scaled[line.unit];
            }
        } else if (auto ct = catalogue.categories.find(line.word); ct != catalogue.categories.end()) {
            line.what = AiLine::What::Group;
            if (line.weight)
                for (uint16_t i : ct->second)
                    if (scaled[i].empty() || scaled[i].back() != line.number)   // a locked unit never reads it
                        scaled[i].push_back(line.number);
        } else {
            line.what = AiLine::What::Unknown;
        }
        out.push_back(std::move(line));
    }
    return out;
}

// ---- canonical form -------------------------------------------------------------------

std::string writeAiDraft(const AiDraft& draft) {
    if (draft.asWritten) return draft.original;
    if (draft.empty()) return {};
    std::string out(kAiProfileMagic);
    out += '\n';
    const auto header = sanitizedHeader(draft.header);
    if (!header.empty() && "// " + header != kNote && "// " + header != kGroupMarker && "// " + header != kKeptMarker)
        out += "// " + header + "\n";
    out += kNote;
    out += '\n';
    for (const auto& [key, rule] : draft.units) {
        if (rule.chance) out += "weight " + key + " " + classicChanceText(*rule.chance) + "\n";
        if (rule.limit) out += "limit " + key + " " + std::to_string(*rule.limit) + "\n";
    }
    if (!draft.groups.empty()) {
        out += kGroupMarker;
        out += '\n';
        for (const auto& g : draft.groups) out += groupLine(g) + "\n";
    }
    if (!draft.kept.empty()) {
        out += kKeptMarker;
        out += '\n';
        for (const auto& line : draft.kept) out += line + "\n";
    }
    return out;
}

bool verifyAiDraft(const AiDraft& draft, std::string_view bytes, const ClassicCatalogue& catalogue,
                   std::string* mismatch) {
    auto fail = [&](std::string what) { if (mismatch) *mismatch = std::move(what); return false; };
    if (draft.asWritten) return bytes == draft.original ? true : fail("the file's bytes");
    ta::ai::ClassicProfile actual(catalogue.size()), groups(catalogue.size());
    actual.execute(bytes, catalogue);
    std::string groupText;
    for (const auto& g : draft.groups) groupText += groupLine(g) + "\n";
    groups.execute(groupText, catalogue);
    std::vector<const AiUnitRule*> rows(catalogue.size(), nullptr);
    for (const auto& [key, rule] : draft.units) {
        if (!rule.chance && !rule.limit) continue;
        const auto it = catalogue.byName.find(key);
        if (it == catalogue.byName.end() || it->second == 0 || key != lowered(key))
            return fail(key + " (no such unit for the DEFAULT AI)");
        rows[it->second] = &rule;
    }
    for (size_t i = 0; i < catalogue.size(); ++i) {
        const auto* row = rows[i];
        const int pref = row && row->chance ? std::clamp(*row->chance, 0, 100) : groups.pref[i];
        const int limit = row && row->limit ? *row->limit : groups.limit[i];
        if (actual.pref[i] != pref || actual.limit[i] != limit)
            return fail(catalogue.names[i] + " (chance " + std::to_string(actual.pref[i]) + " %, limit " +
                        std::to_string(actual.limit[i]) + "; meant " + std::to_string(pref) + " %, limit " +
                        std::to_string(limit) + ")");
    }
    return true;
}

bool saveAiDraft(const AiDraft& draft, const ClassicCatalogue& catalogue, std::string& bytes, std::string& error) {
    bytes = writeAiDraft(draft);
    if (bytes.size() > kAiFileMaxBytes) { error = "AI profile is over 256 KiB"; return false; }
    std::string unit;
    if (!verifyAiDraft(draft, bytes, catalogue, &unit)) {
        error = "AI profile could not be written exactly: " + unit;
        return false;
    }
    return true;
}

AiDraft parseAiDraft(std::string_view text, const ClassicCatalogue& catalogue) {
    AiDraft asWritten;
    asWritten.asWritten = true;
    asWritten.original = std::string(text);
    if (text.empty()) { asWritten.asWritten = false; asWritten.original.clear(); return asWritten; }
    const auto lines = splitLines(text);
    if (lines.size() < 2 || lines[0] != kAiProfileMagic || text.back() != '\n') return asWritten;
    AiDraft draft;
    size_t n = 1;
    if (lines[n] != kNote) {
        if (!lines[n].starts_with("// ")) return asWritten;
        draft.header = std::string(lines[n].substr(3));
        ++n;
    }
    if (n >= lines.size() || lines[n] != kNote) return asWritten;
    ++n;
    enum { Rows, Groups, Kept } section = Rows;
    for (; n < lines.size(); ++n) {
        const auto line = lines[n];
        if (section == Kept) { draft.kept.emplace_back(line); continue; }
        if (line == kKeptMarker) { section = Kept; continue; }
        if (section == Rows && line == kGroupMarker) { section = Groups; continue; }
        const auto parts = spaceParts(line);
        if (parts.size() < 2 || parts.size() > 3 || (parts[0] != "weight" && parts[0] != "limit")) return asWritten;
        const bool weight = parts[0] == "weight";
        const std::string word(parts[1]);
        if (word.empty() || word != lowered(word)) return asWritten;
        if (section == Groups) {
            if (classicCanSingleOut(catalogue, word) || !catalogue.categories.count(word)) return asWritten;
            draft.groups.push_back({weight, word, parts.size() > 2 ? std::string(parts[2]) : std::string()});
            continue;
        }
        if (parts.size() != 3) return asWritten;
        if (!classicCanSingleOut(catalogue, word)) return asWritten;
        auto& rule = draft.units[word];
        if (weight) {
            if (rule.chance) return asWritten;
            rule.chance = ta::ai::classicScaledPref(100, ta::ai::classicAtof(parts[2]));
        } else {
            if (rule.limit) return asWritten;
            rule.limit = ta::ai::classicAtoi(parts[2]);
        }
    }
    if (writeAiDraft(draft) != text || !verifyAiDraft(draft, text, catalogue)) return asWritten;
    return draft;
}

bool makeEditable(AiDraft& draft, const ClassicCatalogue& catalogue, std::string* why) {
    auto refuse = [&](std::string reason) { if (why) *why = std::move(reason); return false; };
    if (!draft.asWritten) return true;
    if (draft.original.size() > kAiFileMaxBytes) return refuse("the file is over 256 KiB");
    AiDraft out;
    out.header = draft.header;
    const auto lines = attributeAiLines(draft.original, catalogue);
    // A file that was once ours keeps its header, not our own comment lines.
    size_t first = 0;
    if (!lines.empty() && withoutCr(lines[0].text) == kAiProfileMagic) {
        first = 1;
        if (lines.size() > 1) {
            const auto second = withoutCr(lines[1].text);
            if (second.starts_with("// ") && second != kNote && second != kGroupMarker && second != kKeptMarker) {
                out.header = second.substr(3);
                first = 2;
            }
        }
    }
    for (size_t n = first; n < lines.size(); ++n) {
        const auto& line = lines[n];
        if (const auto text = withoutCr(line.text); text == kNote || text == kGroupMarker || text == kKeptMarker) continue;
        switch (line.what) {
            case AiLine::What::Blank: case AiLine::What::Shadowed: break;
            case AiLine::What::Comment: case AiLine::What::Other: case AiLine::What::Unknown:
                out.kept.push_back(withoutCr(line.text));
                break;
            case AiLine::What::Group:
                out.groups.push_back({line.weight, line.word, line.value});
                break;
            case AiLine::What::Exact: {
                auto& rule = out.units[catalogue.names[line.unit]];
                (line.weight ? rule.chance : rule.limit) = 0;   // filled from the engine below
                break;
            }
        }
    }
    ta::ai::ClassicProfile original(catalogue.size());
    original.execute(draft.original, catalogue);
    for (auto& [key, rule] : out.units) {
        const auto i = catalogue.byName.at(key);
        if (rule.chance) rule.chance = original.pref[i];
        if (rule.limit) rule.limit = original.limit[i];
    }
    const std::string bytes = writeAiDraft(out);
    ta::ai::ClassicProfile converted(catalogue.size());
    converted.execute(bytes, catalogue);
    for (size_t i = 0; i < catalogue.size(); ++i)
        if (converted.pref[i] != original.pref[i] || converted.limit[i] != original.limit[i])
            return refuse("converting would change " + catalogue.names[i]);
    if (bytes.size() > kAiFileMaxBytes) return refuse("the converted file is over 256 KiB");
    std::string unit;
    if (!verifyAiDraft(out, bytes, catalogue, &unit)) return refuse("could not be written exactly: " + unit);
    draft = std::move(out);
    return true;
}

std::string aiFileWithHeader(std::string_view bytes, const std::string& header, const ClassicCatalogue& catalogue) {
    auto draft = parseAiDraft(bytes, catalogue);
    if (draft.asWritten || draft.empty()) return std::string(bytes);
    draft.header = header;
    std::string out, error;
    if (!saveAiDraft(draft, catalogue, out, error)) return std::string(bytes);
    return out;
}

std::string aiModDefaultHeader(const std::string& pack, const std::string& mapName, const std::string& from) {
    return "DEFAULT AI profile for game mod \"" + pack + "\" (ai/default.txt), saved from map \"" + mapName + "\" (" + from +
           "). Edit in Cartographer: SCENARIO > AI Profiles.";
}

// ---- checks ---------------------------------------------------------------------------

namespace {

// What one side's builders can reach from its Monarch (TypeRegistry::buildable,
// which also covers the Zhon's mobile builders).
struct SideRoster { std::string side; std::vector<const ta::sim::UnitType*> units; };
std::vector<SideRoster> sideRosters(const ta::sim::TypeRegistry& registry) {
    std::map<std::string, std::set<std::string>> reach;
    for (const auto& [id, type] : registry.types()) {
        if (!type.commander || type.side.empty()) continue;
        auto& seen = reach[lowered(type.side)];
        std::vector<std::string> open{id};
        seen.insert(id);
        while (!open.empty()) {
            const auto at = open.back();
            open.pop_back();
            for (const auto& next : registry.buildable(at))
                if (seen.insert(next).second) open.push_back(next);
        }
    }
    std::vector<SideRoster> out;
    for (const auto& [side, ids] : reach) {
        SideRoster r{side, {}};
        for (const auto& id : ids)
            if (const auto* t = registry.find(id)) r.units.push_back(t);
        out.push_back(std::move(r));
    }
    return out;
}
std::string classicName(const ta::sim::UnitType& t) {
    return lowered(t.classicFbi.unitName.empty() ? t.id : t.classicFbi.unitName);
}
std::string unitLabel(const ta::sim::UnitType& t) { return t.name.empty() ? t.id : t.name; }

} // namespace

std::set<std::string> aiReachableUnits(const ta::sim::TypeRegistry& registry) {
    std::set<std::string> out;
    for (const auto& side : sideRosters(registry))
        for (const auto* t : side.units)
            if (!t->commander) out.insert(t->id);
    return out;
}

std::vector<AiIssue> checkAiFile(const std::string& key, std::string_view bytes, const AiRoster& roster) {
    using S = AiIssue::Severity;
    std::vector<AiIssue> out;
    const std::string file = ta::hpi::MountSet::key(key);
    auto issue = [&](S s, int line, std::string unit, std::string message) {
        out.push_back({s, file, line, std::move(unit), std::move(message)});
    };
    if (bytes.size() > kAiFileMaxBytes) {
        issue(S::Error, 0, {}, file + " is over 256 KiB");
        return out;
    }
    static const ClassicCatalogue kNone;
    const ClassicCatalogue& catalogue = roster.catalogue ? *roster.catalogue : kNone;
    const auto lines = attributeAiLines(bytes, catalogue);
    auto at = [&](const AiLine& l) { return "line " + std::to_string(l.number); };
    std::vector<std::string> classicWords;
    for (size_t i = 1; i < catalogue.size(); ++i) classicWords.push_back(catalogue.names[i]);
    for (const auto& [word, members] : catalogue.categories) classicWords.push_back(word);

    ta::ai::ClassicProfile classic(catalogue.size());
    classic.execute(bytes, catalogue);

    for (const auto& l : lines) {
        switch (l.what) {
            case AiLine::What::Other:
                issue(S::Info, l.number, {}, at(l) + ": " + inQuotes(l.command) + " does nothing");
                break;
            case AiLine::What::Unknown: {
                if (l.word.empty()) { issue(S::Warning, l.number, {}, at(l) + ": names nothing, so the line does nothing"); break; }
                std::string message = at(l) + ": " + inQuotes(l.word) + " matches nothing, so the line does nothing.";
                if (auto it = catalogue.byName.find(l.word); it != catalogue.byName.end() && it->second == 0)
                    message = at(l) + ": the DEFAULT AI cannot single out " + l.word + "; this line does nothing";
                else if (const auto guess = nearest(l.word, classicWords); !guess.empty())
                    message += " Did you mean " + inQuotes(guess) + "?";
                issue(S::Warning, l.number, l.word, message);
                break;
            }
            case AiLine::What::Shadowed:
                issue(S::Warning, l.number, l.word,
                      at(l) + " is ignored: line " + std::to_string(l.by) + " already set this unit");
                break;
            case AiLine::What::Group:
                if (auto it = catalogue.byName.find(l.word); it != catalogue.byName.end() && it->second == 0)
                    issue(S::Warning, l.number, l.word, at(l) + ": the DEFAULT AI cannot single out " + l.word +
                          "; the line applies to the group " + inQuotes(l.word) + " instead");
                if (!l.hasValue)
                    issue(S::Warning, l.number, {}, at(l) + ": no value: reads as 0 for every unit " +
                          inQuotes(l.word) + " covers (never built)");
                break;
            case AiLine::What::Exact:
                if (!l.hasValue)
                    issue(S::Warning, l.number, l.word, at(l) + ": no value: reads as 0 and locks the unit (never built)");
                else if (l.weight && !l.combines.empty()) {
                    const auto& first = lines[size_t(l.combines.back() - 1)];
                    issue(S::Info, l.number, l.word, at(l) + " combines with line " + std::to_string(first.number) +
                          " (" + inQuotes(withoutCr(first.text)) + "): result " +
                          std::to_string(classic.pref[l.unit]) + " %");
                }
                break;
            default: break;
        }
    }
    if (!roster.registry) return out;

    // Sides: what this file switches off, by the engine's own reading.
    auto off = [&](const ta::sim::UnitType& t) {
        const auto it = catalogue.byName.find(classicName(t));
        if (it == catalogue.byName.end()) return false;
        return classic.pref[it->second] == 0 || classic.limit[it->second] == 0;
    };
    const auto sides = sideRosters(*roster.registry);
    std::set<const ta::sim::UnitType*> reachable;
    for (const auto& side : sides)
        for (const auto* t : side.units) reachable.insert(t);
    for (const auto& side : sides) {
        bool anything = false, anyBuilder = false, builderOn = false;
        for (const auto* t : side.units) {
            if (t->commander) continue;
            anything = anything || !off(*t);
            if (t->isBuilder) { anyBuilder = true; builderOn = builderOn || !off(*t); }
        }
        std::string sideName = side.side;
        for (char& c : sideName) c = char(std::toupper(static_cast<unsigned char>(c)));
        if (!anything && side.units.size() > 1) issue(S::Error, 0, {}, "this AI cannot build anything for " + sideName);
        else if (anyBuilder && !builderOn)
            issue(S::Error, 0, {}, "this AI cannot grow its economy for " + sideName + ": every builder is off");
    }
    std::set<std::string> unreachable;
    for (const auto& l : lines) {
        if (l.what != AiLine::What::Exact) continue;
        const ta::sim::UnitType* t = l.unit < catalogue.types.size() ? catalogue.types[l.unit] : nullptr;
        if (t && !t->commander && !reachable.count(t) && unreachable.insert(l.word).second)
            issue(S::Info, l.number, l.word, at(l) + ": no builder of its side can make " + unitLabel(*t));
    }
    return out;
}

std::vector<AiIssue> checkAiMap(const AiFiles& files, const std::string& aiProfile, const ta::hpi::Vfs& base,
                                const AiRoster& roster) {
    using S = AiIssue::Severity;
    std::vector<AiIssue> out;
    const std::string own = aiProfileFileKey(aiProfile);
    if (!aiProfile.empty() && !standardAiProfile(aiProfile)) {
        if (aiProfile.find_first_of("/\\") != std::string::npos)
            out.push_back({S::Error, {}, 0, {}, "aiprofile=" + aiProfile + " names a file in another folder"});
        else {
            if (aiProfile.find('.') != std::string::npos)
                out.push_back({S::Warning, {}, 0, {}, "aiprofile=" + aiProfile + " reads " + own +
                               ": the part after the last '.' is dropped"});
            const auto travel = travellingAiFiles(files, aiProfile);
            const auto script = ta::ai::classicProfileScript(base, aiProfile, nullptr, &travel);
            if (ta::hpi::MountSet::key(script.path) != own)
                out.push_back({S::Warning, {}, 0, {}, "no " + own + " in this map or the install; the AI falls back to ai/default.txt"});
        }
    }
    for (const auto& [key, bytes] : files) {
        if (!aiFileTravels(key, aiProfile))
            out.push_back({S::Warning, key, 0, {}, key + " is kept in the .kmp but not sent to other players or into Test Map"});
        else if (key == "ai/default.txt")
            out.push_back({S::Info, key, 0, {}, "every map without its own profile name also reads ai/default.txt, "
                           "and an installed ai/default.txt may be used instead"});
        for (auto& issue : checkAiFile(key, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), roster))
            out.push_back(std::move(issue));
    }
    return out;
}

// ---- names and files ------------------------------------------------------------------

std::string aiProfileFileKey(const std::string& name) {
    std::string stem = name;
    // ai::classicProfileScript's rule: drop the extension after the last '.'.
    if (const auto dot = stem.find_last_of('.');
        dot != std::string::npos && stem.find_first_of("/\\", dot) == std::string::npos)
        stem.erase(dot);
    if (stem.empty()) return {};
    return ta::hpi::MountSet::key("ai/" + stem + ".txt");
}
bool standardAiProfile(const std::string& name) {
    const auto key = aiProfileFileKey(name);
    return key.empty() || key == "ai/default.txt";
}

std::string proposeAiProfileName(std::string_view mapName) {
    std::string out;
    for (char c : mapName) {
        c = lowerAscii(c);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '_' || c == '-') out.push_back(c);
    }
    auto trim = [&] {
        while (!out.empty() && out.front() == ' ') out.erase(out.begin());
        while (!out.empty() && out.back() == ' ') out.pop_back();
    };
    trim();
    if (out.size() > 32) { out.resize(32); trim(); }
    if (out.empty()) out = "map";
    if (!aiProfileNameError(out).empty()) out = out.substr(0, 28) + "-map";
    return out;
}

std::string aiProfileNameError(const std::string& name) {
    if (name.empty()) return "Type a profile name.";
    if (name.find_first_of("./\\") != std::string::npos) return "Profile names cannot contain '.', '/' or '\\'.";
    if (name.size() > 32) return "Profile names are at most 32 characters.";
    const auto key = aiProfileFileKey(name);
    if (key == "ai/default.txt") return "'default' is the standard profile; choose another name.";
    if (!validDocumentName(name) || !aiFileKey(key) || name.front() == ' ')
        return "Choose a name without reserved file name characters.";
    return {};
}

bool aiFileTravels(const std::string& key, const std::string& aiProfile) {
    const auto k = ta::hpi::MountSet::key(key);
    if (k == "ai/default.txt") return true;
    // net::maps' whitelist takes ai/<aiprofile>.txt when it is a safe single name.
    const auto own = aiProfileFileKey(aiProfile);
    return !own.empty() && own == k && own.find('/', 3) == std::string::npos && own.find(':') == std::string::npos &&
           std::none_of(own.begin(), own.end(), [](char c) { return uint8_t(c) < 32 || c == 127; });
}
AiFiles travellingAiFiles(const AiFiles& files, const std::string& aiProfile) {
    AiFiles out;
    for (const auto& [key, bytes] : files)
        if (!bytes.empty() && aiFileTravels(key, aiProfile)) out.emplace(key, bytes);
    return out;
}

void setAiFile(AiFiles& files, const std::string& key, std::string_view bytes) {
    const auto k = ta::hpi::MountSet::key(key);
    if (bytes.empty()) files.erase(k);
    else files[k].assign(bytes.begin(), bytes.end());
}

bool renameAiProfile(AiFiles& files, const std::string& oldName, const std::string& newName) {
    const auto from = aiProfileFileKey(oldName), to = aiProfileFileKey(newName);
    if (standardAiProfile(oldName) || standardAiProfile(newName)) return false;
    if (from == to) return true;
    const auto it = files.find(from);
    if (it == files.end()) return true;   // nothing to move
    auto bytes = std::move(it->second);
    files.erase(it);
    files[to] = std::move(bytes);
    return true;
}

// ---- which file plays -----------------------------------------------------------------

AiFileChoice whichFile(const ta::hpi::Vfs& base, const AiFiles& mapFiles, const std::string& aiProfile,
                       const ta::hpi::Vfs::Files* gameModFiles) {
    AiFileChoice out;
    const auto travel = travellingAiFiles(mapFiles, aiProfile);
    ta::ai::ClassicProfileLayer layer = ta::ai::ClassicProfileLayer::None;
    const auto script = ta::ai::classicProfileScript(base, aiProfile, gameModFiles, &travel, &layer);
    out.path = ta::hpi::MountSet::key(script.path);
    const std::string own = aiProfileFileKey(aiProfile);
    const bool standard = standardAiProfile(aiProfile);
    switch (layer) {
        case ta::ai::ClassicProfileLayer::Map:
            out.from = AiFileChoice::From::Map;
            out.message = "DEFAULT AI on this map reads " + out.path + " from this map.";
            if (!gameModFiles)
                out.message += " A ticked game mod's " + out.path + " would replace it" +
                               (out.path != "ai/default.txt" ? "; a game mod's ai/default.txt would not." : ".");
            break;
        case ta::ai::ClassicProfileLayer::GameMods:
            out.from = AiFileChoice::From::GameMod;
            out.message = "DEFAULT AI reads " + out.path + " from the game mod" +
                          (travel.count(out.path) ? ", which replaces this map's." : ".");
            break;
        case ta::ai::ClassicProfileLayer::Base:
            out.from = AiFileChoice::From::Base;
            if (standard) out.message = "DEFAULT AI reads the installed " + out.path + " (this map has no profile name).";
            else if (out.path != own)
                out.message = "DEFAULT AI reads the installed " + out.path + " (no " + own + " in this map or the install).";
            else out.message = "DEFAULT AI reads the installed " + out.path + ".";
            break;
        default:
            out.from = AiFileChoice::From::None;
            out.message = "DEFAULT AI: no profile file, so every unit is built at full chance with no limit.";
            break;
    }
    return out;
}

std::string compareAiFiles(const std::string& key, std::string_view before, std::string_view after,
                           const ClassicCatalogue& catalogue) {
    auto split=[](std::string_view text) {
        std::vector<std::string_view> lines;
        while(!text.empty()) {
            const auto end=text.find('\n');auto line=text.substr(0,end);
            if(!line.empty() && line.back()=='\r')line.remove_suffix(1);
            lines.push_back(line);
            if(end==std::string_view::npos)break;
            text.remove_prefix(end+1);
        }
        return lines;
    };
    auto quoted=[](std::string_view line) {
        std::string out(line.substr(0,56));if(line.size()>56)out+="...";
        return "\""+out+"\"";
    };
    const auto a=split(before),b=split(after);
    std::string out=key+": "+std::to_string(a.size())+" lines in the pack, "+std::to_string(b.size())+" to save";
    for(size_t i=0;i<std::max(a.size(),b.size());++i) {
        if(i<a.size() && i<b.size() && a[i]==b[i])continue;
        out+="; line "+std::to_string(i+1)+" "+(i<a.size()?quoted(a[i]):std::string("(none)"))+" becomes "+(i<b.size()?quoted(b[i]):std::string("(none)"));
        break;
    }
    std::vector<std::string> changed;
    ta::ai::ClassicProfile x(catalogue.size()),y(catalogue.size());
    x.execute(before,catalogue);y.execute(after,catalogue);
    for(size_t i=0;i<catalogue.size();++i)
        if(x.pref[i]!=y.pref[i] || x.limit[i]!=y.limit[i])changed.push_back(catalogue.names[i]);
    if(changed.empty())return out+". Every unit plays the same.";
    out+=". "+std::to_string(changed.size())+(changed.size()==1?" unit plays":" units play")+" differently (";
    for(size_t i=0;i<changed.size() && i<4;++i)out+=(i?", ":"")+changed[i];
    return out+(changed.size()>4?", ...).":").");
}

// ---- group rules -------------------------------------------------------------------------

std::vector<std::string> aiGroupWords(const ClassicCatalogue& catalogue) {
    std::vector<std::string> out;
    for (const auto& [word, units] : catalogue.categories)
        if (word != "all" && !word.empty() && !classicCanSingleOut(catalogue, word)) out.push_back(word);
    std::sort(out.begin(), out.end());
    if (catalogue.categories.count("all") && !classicCanSingleOut(catalogue, "all")) out.insert(out.begin(), "all");
    return out;
}

namespace {
template <class Locked>
std::vector<AiGroupUnit> groupUnits(const ClassicCatalogue& catalogue, const std::string& word, Locked locked) {
    std::vector<AiGroupUnit> out;
    const auto ct = catalogue.categories.find(word);
    if (ct == catalogue.categories.end() || classicCanSingleOut(catalogue, word)) return out;
    std::map<uint16_t, int> times;
    for (uint16_t i : ct->second) ++times[i];
    for (const auto& [index, n] : times) out.push_back({index, locked(index), n});
    return out;
}
} // namespace

std::vector<AiGroupUnit> aiGroupRuleUnits(const AiDraft& draft, size_t rule, const ClassicCatalogue& catalogue) {
    if (rule >= draft.groups.size()) return {};
    const auto& g = draft.groups[rule];
    return groupUnits(catalogue, g.word, [&](uint16_t i) {
        if (!classicCanSingleOut(catalogue, catalogue.names[i])) return false;   // never has a row
        const auto it = draft.units.find(catalogue.names[i]);
        return it != draft.units.end() && (g.weight ? it->second.chance.has_value() : it->second.limit.has_value());
    });
}

std::vector<AiGroupUnit> aiGroupLineUnits(const std::vector<AiLine>& lines, size_t line, const ClassicCatalogue& catalogue) {
    if (line >= lines.size() || lines[line].what != AiLine::What::Group) return {};
    const auto& g = lines[line];
    std::vector<char> locked(catalogue.size());
    for (size_t i = 0; i < line; ++i)
        if (lines[i].what == AiLine::What::Exact && lines[i].weight == g.weight) locked[lines[i].unit] = 1;
    return groupUnits(catalogue, g.word, [&](uint16_t i) { return locked[i] != 0; });
}

int aiGroupRuleChance(const AiGroupRule& g) {
    return ta::ai::classicScaledPref(100, g.value.empty() ? 0.0f : ta::ai::classicAtof(g.value));
}
int aiGroupRuleLimit(const AiGroupRule& g) { return g.value.empty() ? 0 : ta::ai::classicAtoi(g.value); }

} // namespace cart
