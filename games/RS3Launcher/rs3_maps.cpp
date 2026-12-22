// Rainbow Six 3's fourteen campaign maps in Black Arrow (Terrorist Hunt and Practice Mission, split screen too).
// The engine loads a map with no .lin from its plain packages, so a map needs its .rsm, the packages Black Arrow does
// not have, and in System\xboxdynamic.umd its .ini, terrorist templates, sound packages and texts. All of it comes from
// the player's own copies, which are only read. games/BlackArrow/docs/rs3_maps.md has the reasons.
#include "rs3_maps.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "kernel/disc.h"

namespace fs = std::filesystem;

namespace maps {
namespace {

using Bytes = std::string;

const char* const kMaps[] = {"Airport",         "Alcatraz",       "Alpines",      "Garage",  "Import_Export",
                             "Island",          "MeatPacking",    "Mountain_Highway", "Office_Complex", "Oil_Refinery",
                             "Oldcity",         "Parade",         "Penthouse",    "Shipyard"};
const char* const kLanguages[] = {"int", "fra", "deu", "esp", "ita"};
const char kDynamic[] = "System\\xboxdynamic.umd", kXbe[] = "default.xbe";
constexpr uint32_t kPackage = 0x9E2A83C1, kUmd = 0x9FE3C5A3;

// Packages both games have where only Rainbow Six 3's holds what a map uses: added under another name, and the map
// pointed at it, whole or for one group of it
struct Renamed {
    const char *map, *package, *group, *to;
};
constexpr Renamed kRenamed[] = {{"Airport", "Airport_SM", nullptr, "Airport_R3"},
                                {"Penthouse", "Airport_SM", nullptr, "Airport_R3"},
                                {"Airport", "Airport_T", "Mini_Map", "Airport_M3"},
                                {"Garage", "Garage_T", "Mini_Map", "Garage_M3"}};

[[noreturn]] void Fail(const std::string& what) { throw std::runtime_error(what); }
void Expect(bool ok, const std::string& what) {
    if (!ok) Fail("These are not the versions of the games this was made for (" + what + ").");
}

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}
bool Ends(const std::string& s, const char* end) {
    size_t n = std::strlen(end);
    return s.size() >= n && Lower(s.substr(s.size() - n)) == end;
}
std::string FileName(const std::string& path) { return path.substr(path.rfind('\\') + 1); }  // npos + 1 is 0
std::string FolderOf(const std::string& path) {
    size_t at = path.rfind('\\');
    return at == std::string::npos ? "" : path.substr(0, at);
}
std::string Stem(const std::string& path) {
    std::string name = FileName(path);
    return name.substr(0, name.rfind('.'));
}
bool Word(char c) { return std::isalnum(uint8_t(c)) || c == '_'; }

template <class T>
T Get(const Bytes& b, size_t at) {
    Expect(at + sizeof(T) <= b.size(), "a file ends early");
    T v;
    std::memcpy(&v, &b[at], sizeof(T));
    return v;
}
template <class T>
void Set(Bytes& b, size_t at, T v) {
    std::memcpy(&b[at], &v, sizeof(T));
}
template <class T>
void Append(Bytes& b, T v) {
    b.append(reinterpret_cast<const char*>(&v), sizeof(T));
}

// ---- a game's files, on a disc image or extracted

struct File {
    std::string path;  // from the root, "Maps\Garage.rsm"
    uint64_t size = 0;
    const kernel::Disc::Entry* entry = nullptr;
    fs::path host;
    class Source* source = nullptr;
};

class Source {
public:
    explicit Source(const Copy& copy) {
        if (!copy.iso.empty()) {
            std::string error;
            if (!disc_.Open(copy.iso, error)) Fail(copy.iso.filename().string() + ": " + error);
            Walk(*disc_.Find(""), "");
        } else {
            for (auto& e : fs::recursive_directory_iterator(copy.dir)) {
                if (!e.is_regular_file()) continue;
                std::string path = fs::relative(e.path(), copy.dir).string();
                files_[Lower(path)] = {path, e.file_size(), nullptr, e.path(), this};
            }
        }
    }
    const std::map<std::string, File>& Files() const { return files_; }  // by lower case path
    const File* Find(const std::string& path) const {
        auto it = files_.find(Lower(path));
        return it == files_.end() ? nullptr : &it->second;
    }
    Bytes Read(const std::string& path) const {
        const File* f = Find(path);
        Expect(f, path + " is missing");
        Bytes b;
        Read(*f, [&](const char* p, size_t n) { b.append(p, n); });
        return b;
    }
    void Read(const File& f, const std::function<void(const char*, size_t)>& to) const {
        std::vector<char> part(1 << 22);
        std::ifstream in;
        if (!f.entry) in.open(f.host, std::ios::binary);
        for (uint64_t at = 0; at < f.size;) {
            uint32_t want = uint32_t(std::min<uint64_t>(part.size(), f.size - at)), got = 0;
            if (f.entry)
                got = disc_.Read(*f.entry, at, part.data(), want);
            else if (in)
                in.read(part.data(), want), got = uint32_t(in.gcount());
            if (got != want) Fail(f.path + " could not be read.");
            to(part.data(), got);
            at += got;
        }
    }

private:
    void Walk(const kernel::Disc::Entry& dir, const std::string& path) {
        for (const auto& e : dir.children) {
            if (e.name.empty() || e.name[0] == '.' || e.name.find_first_of("/\\:") != std::string::npos) continue;
            if (e.dir)
                Walk(e, path + e.name + "\\");
            else
                files_[Lower(path + e.name)] = {path + e.name, e.size, &e, {}, this};
        }
    }
    kernel::Disc disc_;
    std::map<std::string, File> files_;
};

// ---- Unreal's compact index, one byte to five: sign, "more", six bits, then "more" and seven bits each

struct Reader {
    const Bytes& b;
    size_t at;
    uint8_t U8() { return Get<uint8_t>(b, at++); }
    uint32_t U32() { return at += 4, Get<uint32_t>(b, at - 4); }
    int32_t Index() {
        uint8_t first = U8();
        uint32_t v = first & 63;
        int shift = 6;
        for (bool more = first & 64; more && shift < 40; shift += 7) {
            uint8_t c = U8();
            v |= uint32_t(c & 127) << shift;
            more = c & 128;
        }
        return first & 128 ? -int32_t(v) : int32_t(v);
    }
    std::string String() {
        int32_t n = Index();
        Expect(n > 0 && at + n <= b.size() && !b[at + n - 1], "a name is damaged");
        at += n;
        return b.substr(at - n, n - 1);
    }
};
void PutIndex(Bytes& b, int32_t v) {
    uint32_t a = v < 0 ? uint32_t(-v) : uint32_t(v);
    b += char((a & 63) | (v < 0 ? 128 : 0) | (a > 63 ? 64 : 0));
    for (a >>= 6; a; a >>= 7) b += char((a & 127) | (a > 127 ? 128 : 0));
}
void PutString(Bytes& b, const std::string& s) {
    PutIndex(b, int32_t(s.size() + 1));
    b.append(s.c_str(), s.size() + 1);
}

// ---- packages (.rsm, .utx, .usx, .ukx, .uax)

struct Package {
    struct Import {
        int32_t class_package, class_name, outer, name;
    };
    struct Export {
        int32_t size, offset;
    };
    std::vector<std::pair<std::string, uint32_t>> names;  // with their flags
    std::vector<Import> imports;
    std::vector<Export> exports;
    uint32_t export_count, export_at;

    explicit Package(const Bytes& b) {
        Expect(b.size() > 36 && Get<uint32_t>(b, 0) == kPackage, "not a package");
        Reader r{b, 12};
        uint32_t name_count = r.U32(), name_at = r.U32();
        export_count = r.U32(), export_at = r.U32();
        uint32_t import_count = r.U32(), import_at = r.U32();
        r.at = name_at;
        for (uint32_t i = 0; i < name_count; i++) {
            std::string s = r.String();
            names.push_back({s, r.U32()});
        }
        r.at = import_at;
        for (uint32_t i = 0; i < import_count; i++) {
            Import m;
            m.class_package = r.Index(), m.class_name = r.Index(), m.outer = int32_t(r.U32()), m.name = r.Index();
            Name(m.name), Name(m.class_name);
            imports.push_back(m);
        }
        r.at = export_at;
        for (uint32_t i = 0; i < export_count; i++) {
            r.Index(), r.Index(), r.U32(), r.Index(), r.U32();
            int32_t size = r.Index();
            exports.push_back({size, size ? r.Index() : 0});
        }
    }
    const std::string& Name(int32_t i) const {
        Expect(i >= 0 && size_t(i) < names.size(), "a package's names");
        return names[i].first;
    }
    bool Outermost(const Import& m, const char* name) const {
        return m.outer == 0 && Lower(Name(m.name)) == Lower(name);
    }
};

// a map with some of its imports taken from other packages; its name and import tables go to the end
Bytes Retarget(const Bytes& b, const std::string& map) {
    Package p(b);
    uint32_t flags = 0;
    for (auto& m : p.imports)
        if (m.outer == 0) {
            flags = p.names[m.name].second;
            break;
        }
    bool changed = false;
    for (const Renamed& to : kRenamed) {
        if (map != to.map) continue;
        for (size_t i = 0, n = p.imports.size(); i < n; i++) {
            if (!p.Outermost(p.imports[i], to.package)) continue;
            if (!to.group) {
                p.names.push_back({to.to, flags});
                p.imports[i].name = int32_t(p.names.size() - 1);
                changed = true;
                continue;
            }
            std::vector<size_t> inside;
            for (size_t k = 0; k < n; k++)
                if (p.imports[k].outer == -int32_t(i) - 1 && Lower(p.Name(p.imports[k].name)) == Lower(to.group))
                    inside.push_back(k);
            if (inside.empty()) continue;
            p.names.push_back({to.to, flags});
            Package::Import m = p.imports[i];
            m.outer = 0, m.name = int32_t(p.names.size() - 1);
            p.imports.push_back(m);
            for (size_t k : inside) p.imports[k].outer = -int32_t(p.imports.size());
            changed = true;
        }
    }
    if (!changed) return b;
    Bytes out = b;
    uint32_t names_at = uint32_t(out.size());
    for (auto& [name, f] : p.names) PutString(out, name), Append(out, f);
    uint32_t imports_at = uint32_t(out.size());
    for (auto& m : p.imports) {
        PutIndex(out, m.class_package), PutIndex(out, m.class_name);
        Append(out, m.outer), PutIndex(out, m.name);
    }
    const uint32_t head[] = {uint32_t(p.names.size()), names_at, p.export_count, p.export_at,
                             uint32_t(p.imports.size()), imports_at};
    std::memcpy(&out[12], head, sizeof(head));
    return out;
}

// ---- xboxdynamic.umd: files one after the other, their table, a footer

class Umd {
public:
    struct Entry {
        std::string name;
        uint32_t at, size, flags;
    };
    explicit Umd(const Bytes& d) {
        Expect(d.size() > 20 && Get<uint32_t>(d, d.size() - 20) == kUmd && Get<uint32_t>(d, d.size() - 12) == d.size(),
               kDynamic);
        uint32_t table = Get<uint32_t>(d, d.size() - 16);
        version_ = Get<uint32_t>(d, d.size() - 8), crc_ = Get<uint32_t>(d, d.size() - 4);
        Expect(table < d.size(), kDynamic);
        body_ = d.substr(0, table);
        Reader r{d, table};
        for (int32_t n = r.Index(); n > 0; n--) {
            Entry e;
            e.name = r.String(), e.at = r.U32(), e.size = r.U32(), e.flags = r.U32();
            Expect(uint64_t(e.at) + e.size <= table, kDynamic);
            by_name_[Lower(e.name)] = list_.size();
            list_.push_back(e);
        }
    }
    const std::vector<Entry>& List() const { return list_; }
    bool Has(const std::string& name) const { return by_name_.count(Lower(name)) != 0; }
    Bytes Read(const std::string& name) const {
        auto it = by_name_.find(Lower(name));
        Expect(it != by_name_.end(), name + " is missing");
        return body_.substr(list_[it->second].at, list_[it->second].size);
    }
    void Put(const std::string& name, const Bytes& data) {
        Pad();
        auto [it, added] = by_name_.insert({Lower(name), list_.size()});
        if (added) list_.push_back({name, 0, 0, 0});
        list_[it->second].at = uint32_t(body_.size()), list_[it->second].size = uint32_t(data.size());
        body_ += data;
    }
    Bytes Data() {
        Pad();
        Bytes out = body_;
        PutIndex(out, int32_t(list_.size()));
        for (auto& e : list_) PutString(out, e.name), Append(out, e.at), Append(out, e.size), Append(out, e.flags);
        uint32_t size = uint32_t(out.size() + 20);
        for (uint32_t v : {kUmd, uint32_t(body_.size()), size, version_, crc_}) Append(out, v);
        return out;
    }

private:
    void Pad() { body_.append(-body_.size() % 16, '\0'); }
    Bytes body_;
    std::vector<Entry> list_;
    std::map<std::string, size_t> by_name_;
    uint32_t version_, crc_;
};

// ---- the maps

// every "from" (any case), with the rest of its word when asked, replaced
void Replace(Bytes& b, const std::string& from, const std::string& to, bool word) {
    Bytes low = Lower(b), key = Lower(from), out;
    size_t at = 0;
    for (size_t f; (f = low.find(key, at)) != Bytes::npos;) {
        out.append(b, at, f - at).append(to);
        at = f + key.size();
        while (word && at < b.size() && Word(b[at])) at++;
    }
    b = out.append(b, at);
}
// two things of Rainbow Six 3's that Black Arrow does not have
Bytes SwapGear(Bytes b) {
    Replace(b, "R63rdWeapons.SniperM82A1", "R63rdWeapons.SniperPSG1", false);
    Replace(b, "R6Weapons.R6GasMask", "R6Weapons.R6FlashBangGadget", true);
    return b;
}

struct Port {
    const Source &ba, &r3;
    Umd umd, theirs;
    const Umd ours;                       // as it was, for what Black Arrow has itself
    std::map<std::string, Bytes> made;    // files to write: changed or renamed ones, and
    std::map<std::string, File> copied;   // Rainbow Six 3's as they are. Both by path

    Port(const Source& a, const Source& b)
        : ba(a), r3(b), umd(a.Read(kDynamic)), theirs(b.Read(kDynamic)), ours(umd) {}

    void Copy(const std::string& path) { copied[path] = *r3.Find(path); }

    void Settings() {
        for (std::string m : kMaps) {
            Bytes x = SwapGear(theirs.Read("Maps\\" + m + ".ini"));
            size_t at = 0;
            for (;; at++) {
                at = x.find("m_MapName=", at);
                Expect(at != Bytes::npos, m);
                size_t end = at + 10;
                while (end < x.size() && Word(x[end])) end++;
                size_t next = end + (end < x.size() && x[end] == '\r');
                if ((at && x[at - 1] != '\n') || end == at + 10 || next >= x.size() || x[next] != '\n') continue;
                x.replace(end, next + 1 - end, "\r\nm_UniqueAndSequentialID_SP=10\r\n");
                break;
            }
            // the pictures must be ones Black Arrow's menu loads anyway, else MainMenu.lin goes out of step and it hangs
            Replace(x, "RS3Menus.Briefing.", "RS3Menus.Briefing.B_Agora", true);
            Replace(x, "RS3Menus.Preview.", "RS3Menus.Preview.P_Agora", true);
            umd.Put("Maps\\" + m + ".ini", x);
        }
        for (auto& e : theirs.List())
            if (Ends(e.name, ".tpt") && !umd.Has(e.name)) umd.Put(e.name, SwapGear(theirs.Read(e.name)));
    }

    // of a sound package: where its sounds keep their bank's number
    static std::vector<size_t> BankPlaces(const Bytes& b) {
        std::vector<size_t> at;
        for (auto& e : Package(b).exports)
            if (e.size == 6) at.push_back(size_t(e.offset) + 4);
        return at;
    }

    void Sounds() {
        std::set<int> used;
        for (auto& e : ours.List()) {
            if (!Ends(e.name, ".uax")) continue;
            Bytes b = ours.Read(e.name);
            for (size_t a : BankPlaces(b)) used.insert(Get<uint16_t>(b, a));
        }
        struct Bank {
            std::string name;
            int own = -1, now = -1;
        };
        std::vector<Bank> add;
        for (auto& e : theirs.List()) {
            if (!Ends(e.name, ".uax") || ours.Has(e.name)) continue;
            Bytes b = theirs.Read(e.name);
            Bank bank{e.name};
            for (size_t a : BankPlaces(b)) {
                int number = Get<uint16_t>(b, a);
                Expect(bank.own < 0 || bank.own == number, e.name);
                bank.own = number;
            }
            add.push_back(bank);
        }
        // a bank keeps its number if Black Arrow does not use it, else it gets a free one
        std::set<int> taken = used, owns;
        for (auto& b : add) {
            if (b.own >= 0) owns.insert(b.own);
            if (b.own >= 0 && taken.insert(b.own).second) b.now = b.own;
        }
        int free = 305;
        for (auto& b : add)
            if (b.own >= 0 && b.now < 0) {
                while (taken.count(free) || owns.count(free)) free++;
                b.now = free++;
            }

        std::map<std::string, std::vector<const File*>> named;  // Rainbow Six 3's under Sounds, by lower case name
        for (auto& [low, f] : r3.Files()) {
            if (low.rfind("sounds\\", 0) != 0) continue;
            named[FileName(low)].push_back(&f);
            if ((Ends(low, ".ss2") || Ends(low, ".ls2")) && !ba.Find(low)) Copy(f.path);
        }
        for (auto& bank : add) {
            Bytes b = theirs.Read(bank.name);
            for (size_t a : BankPlaces(b)) Set(b, a, uint16_t(bank.now));
            umd.Put(bank.name, b);
            for (const File* f : named[Lower(Stem(bank.name)) + ".sb2"]) {
                Expect(!ba.Find(f->path), f->path);
                made[f->path] = SoundBank(r3.Read(f->path), *f, bank.own, bank.now, named);
            }
        }
    }

    // a bank file: seven numbers, then two kinds of records, 0x64 and 0x8C bytes each
    Bytes SoundBank(Bytes z, const File& file, int own, int now,
                    std::map<std::string, std::vector<const File*>>& named) {
        size_t second = 0x1C + size_t(Get<uint32_t>(z, 4)) * 0x64, end = second + size_t(Get<uint32_t>(z, 8)) * 0x8C;
        Expect(end <= z.size(), file.path);
        if (own >= 0 && now != own) {
            Expect(Get<uint16_t>(z, 0x1E) == own, file.path);
            for (size_t o = 0x1C; o + 3 < end; o += 4)
                if (Get<uint16_t>(z, o + 2) == own && Get<uint16_t>(z, o) < 0x800) Set(z, o + 2, uint16_t(now));
            for (size_t o = 0x1C; o < end; o += o < second ? 0x64 : 0x8C)
                Expect(Get<uint16_t>(z, o + 2) != own, file.path);
        }
        // Streams both games have, with other contents: Rainbow Six 3's goes in as <name>3, for its own banks. The
        // game's own file must stay, its music and voices are in it
        const std::string folder = FolderOf(file.path);
        for (size_t o = second; o < end; o += 0x8C)
            for (size_t at = o + 0x5C; at < o + 0x8C;) {
                size_t stop = z.find('\0', at);
                if (stop == Bytes::npos || stop >= o + 0x8C) break;
                std::string stream = z.substr(at, stop - at);
                size_t start = stream.size();  // the name at the end of it
                size_t dot = stream.rfind('.');
                if (dot != std::string::npos && (Ends(stream, ".ss2") || Ends(stream, ".ls2")) && dot + 4 == start) {
                    for (start = dot; start && (Word(stream[start - 1]) || stream[start - 1] == ' ');) start--;
                    if (start < dot) OtherStream(z, at + start, stream.substr(start), folder, named);
                }
                at = stop + 1;
            }
        return z;
    }
    void OtherStream(Bytes& z, size_t at, const std::string& stream, const std::string& folder,
                     std::map<std::string, std::vector<const File*>>& named) {
        for (const File* f : named[Lower(stream)]) {
            if (!Ends(stream, ".ss2") && Lower(FolderOf(f->path)) != Lower(folder)) continue;
            const File* its = ba.Find(f->path);
            if (!its) return;
            auto known = same_.find(f->path);
            if (known == same_.end())
                known = same_.insert({f->path, its->size == f->size && ba.Read(f->path) == r3.Read(f->path)}).first;
            if (known->second) return;
            std::string name = FileName(f->path);
            name[name.size() - 5] = '3';
            z.replace(at, name.size(), name);
            File other = *f;
            copied[FolderOf(f->path) + "\\" + name] = other;
            return;
        }
    }
    std::map<std::string, bool> same_;  // streams both have: whether alike

    void Packages() {
        auto listed = [](const Source& s) {
            std::map<std::string, const File*> m;
            for (const char* d : {"textures\\", "staticmeshes\\", "animations\\"})
                for (auto& [low, f] : s.Files())
                    if (low.rfind(d, 0) == 0 && low.find('\\', std::strlen(d)) == std::string::npos) m[Stem(low)] = &f;
            return m;
        };
        auto their = listed(r3), our = listed(ba);
        std::set<std::string> have;
        for (auto& [stem, f] : our) have.insert(stem);
        for (auto& e : ours.List())
            if (Bytes b = ours.Read(e.name); b.size() > 4 && Get<uint32_t>(b, 0) == kPackage)
                have.insert(Lower(Stem(e.name)));
        std::function<void(const Bytes&)> look = [&](const Bytes& b) {
            Package p(b);
            for (auto& m : p.imports) {
                std::string n = Lower(p.Name(m.name));
                if (m.outer != 0 || p.Name(m.class_name) != "Package" || !their.count(n) || !have.insert(n).second)
                    continue;
                Copy(their[n]->path);
                look(r3.Read(their[n]->path));
            }
        };
        for (std::string m : kMaps) {
            std::string path = "Maps\\" + m;
            Bytes b = r3.Read(path + ".rsm");
            look(b);
            Bytes now = Retarget(b, m);
            if (now != b)
                made[path + ".rsm"] = now;
            else
                copied[path + ".rsm"] = *r3.Find(path + ".rsm");
            if (const File* f = r3.Find(path + ".xbx")) copied[path + ".xbx"] = *f;
        }
        for (const Renamed& to : kRenamed) {
            auto it = their.find(Lower(to.package));
            Expect(it != their.end(), to.package);
            const std::string& path = it->second->path;
            look(r3.Read(path));
            copied[FolderOf(path) + "\\" + to.to + path.substr(path.rfind('.'))] = *it->second;
        }
    }

    static std::u16string Text(const Bytes& b, bool& wide) {
        std::u16string s;
        wide = b.size() >= 2 && b[0] == '\xFF' && b[1] == '\xFE';
        if (wide)
            for (size_t i = 2; i + 1 < b.size(); i += 2) s += char16_t(Get<uint16_t>(b, i));
        else
            for (char c : b) s += char16_t(uint8_t(c));
        return s;
    }
    static void Trim(std::u16string& s, const std::u16string& what) {
        while (!s.empty() && what.find(s.back()) != std::u16string::npos) s.pop_back();
    }
    void Texts() {
        for (std::string language : kLanguages) {
            std::string name = "System\\R6Mission." + language;
            bool wide, their_wide;
            std::u16string their = Text(theirs.Read(name), their_wide), our = Text(umd.Read(name), wide);
            Trim(our, std::u16string(u"\0\r\n", 3));
            our += u"\r\n\r\n";
            std::vector<std::u16string> sections;  // each from a line that starts with [
            for (size_t at = 0; at < their.size();) {
                size_t end = their.find(u'\n', at);
                end = end == std::u16string::npos ? their.size() : end + 1;
                if (their[at] == u'[') sections.emplace_back();
                if (!sections.empty()) sections.back().append(their, at, end - at);
                at = end;
            }
            for (std::string m : kMaps)
                for (std::u16string s : sections) {
                    std::string title;
                    for (size_t i = 1; i < s.size() && s[i] != u']' && s[i] != u'\n'; i++)
                        title += s[i] < 128 ? char(s[i]) : '?';
                    title = Lower(title);
                    if (title != Lower(m) && title.rfind(Lower(m) + " ", 0) != 0) continue;
                    Trim(s, std::u16string(u"\0\r\n ", 4));
                    our += s + u"\r\n\r\n";
                }
            Bytes out = wide ? "\xFF\xFE" : "";
            for (char16_t c : our)
                if (wide)
                    Append(out, uint16_t(c));
                else
                    out += c < 256 ? char(c) : '?';
            umd.Put(name, out);
        }
    }
};

fs::path Unfinished(const fs::path& assets) { return Folder(assets).concat(".unfinished"); }

}  // namespace

fs::path Folder(const fs::path& assets) { return assets / "(RS3 Maps) Black Arrow"; }

bool Added(const fs::path& assets) {
    std::error_code ec;
    return !assets.empty() && fs::is_regular_file(Folder(assets) / kXbe, ec);
}

bool Add(const Copy& black_arrow, const Copy& rainbow_six_3, const fs::path& assets, Progress& progress) {
    const fs::path to = Folder(assets), part = Unfinished(assets);
    std::error_code ec;
    if (black_arrow.iso.empty() && fs::equivalent(black_arrow.dir, assets, ec))
        Fail("Black Arrow's files lie loose in the assets folder. Move them into a folder of their own in it first.");
    if (fs::exists(to, ec)) Fail(to.string() + " exists already.");
    fs::remove_all(part, ec);  // left by a run that was cut off
    struct Tidy {
        const fs::path& part;
        ~Tidy() {
            std::error_code ec;
            fs::remove_all(part, ec);
        }
    } tidy{part};
    try {
        Source ba(black_arrow), r3(rainbow_six_3);
        Expect(!ba.Find("Maps\\Garage.rsm") && r3.Find("Maps\\Garage.rsm"), "Maps");
        Port port(ba, r3);
        for (auto step : {&Port::Settings, &Port::Sounds, &Port::Packages, &Port::Texts}) {
            if (progress.stop) return false;
            (port.*step)();
        }
        port.made[ba.Find(kDynamic)->path] = port.umd.Data();

        std::map<std::string, File> copies;  // where to, by lower case path
        for (auto& [low, f] : ba.Files())
            if (low != Lower(kDynamic)) copies[low] = f;
        for (auto& [path, f] : port.copied) {
            File c = f;
            c.path = path;
            copies[Lower(path)] = c;
        }
        uint64_t total = 0;
        for (auto& [path, b] : port.made) total += b.size(), copies.erase(Lower(path));
        for (auto& [low, f] : copies) total += f.size;
        fs::space_info space = fs::space(assets, ec);
        if (!ec && space.available < total + (200ull << 20))
            Fail("There is not enough free space: this needs " + std::to_string((total >> 20) + 200) + " MB on the drive with the assets folder.");
        progress.total = total;

        auto write = [&](const std::string& path, const std::function<void(const std::function<void(const char*, size_t)>&)>& from) {
            fs::path out = part / path;
            fs::create_directories(out.parent_path());
            std::ofstream f(out, std::ios::binary);
            from([&](const char* p, size_t n) {
                f.write(p, std::streamsize(n));
                progress.done += n;
            });
            f.close();
            if (!f) Fail("Writing " + out.string() + " failed.");
        };
        auto copy = [&](const File& f) {
            // f.path is where it goes; the entry or host file, where it comes from
            write(f.path, [&](auto& sink) { f.source->Read(f, sink); });
        };
        for (auto& [path, b] : port.made) {
            if (progress.stop) return false;
            write(path, [&, &b = b](auto& sink) { sink(b.data(), b.size()); });
        }
        for (auto& [low, f] : copies) {
            if (progress.stop) return false;
            if (low != kXbe) copy(f);
        }
        copy(copies.at(kXbe));  // last: with it the folder is taken for a game
        fs::rename(part, to);
        return true;
    } catch (const fs::filesystem_error& e) {
        Fail(std::string("A file could not be read or written: ") + e.what());
    } catch (const std::out_of_range&) {
        Fail("These are not the versions of the games this was made for.");
    }
}

void Remove(const fs::path& assets) {
    // out of the way first: that fails as a whole while the game has it open
    std::error_code ec;
    fs::remove_all(Unfinished(assets), ec);
    fs::rename(Folder(assets), Unfinished(assets), ec);
    if (ec) Fail("The folder is in use. Close the game and try again.");
    fs::remove(Unfinished(assets) / kXbe, ec);  // what makes it a game
    fs::remove_all(Unfinished(assets), ec);
    if (ec) Fail("Some files could not be deleted: " + Unfinished(assets).string());
}

}  // namespace maps
