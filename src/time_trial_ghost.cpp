#include <mkw/time_trial_ghost.hpp>
#include <mkw/unlock_tables.hpp>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

// Retail references and the port's differences: time_trial_ghost.hpp and
// findings/r2_data_plan.md.
namespace mkw {
namespace {
char root[160] = "sdmc:/3ds/mkw-3ds";
std::uint32_t location = 0xFFFFFFFFu;

// Below ghosts/: licence 1 keeps the v0.7.0 names, licences 2-4 their own folder.
void ownRelative(char* out, std::size_t n, unsigned licence, unsigned course)
{
    if (!licence) std::snprintf(out, n, "pb-%02x.rkg", course);
    else std::snprintf(out, n, "license-%u/pb-%02x.rkg", licence + 1, course);
}
void ghostPath(char* out, std::size_t n, const char* relative) { std::snprintf(out, n, "%s/ghosts/%s", root, relative); }
// ResourceManager::loadStaffGhostAsync (PAL 0x805427BC): by save slot.
void staffPath(char* out, std::size_t n, bool expert, unsigned slot)
{
    const int g = expert ? 2 : 1;
    std::snprintf(out, n, "%s/Race/TimeAttack/ghost%d/ghost%d_comp_%02u.rkg", root, g, g, slot);
}
bool rkgName(const char* name)
{
    const std::size_t n = std::strlen(name);
    return n >= 4 && !strcasecmp(name + n - 4, ".rkg");
}
bool exists(const char* path)
{
    struct stat st;
    return stat(path, &st) == 0;
}
// Kinoko's RawGhostFile copies RkgSize bytes from an uncompressed ghost, so
// the buffer is at least that long; size is the file's own length.
bool readFile(const char* path, std::vector<std::uint8_t>& out, std::size_t& size)
{
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    bool ok = std::fseek(f, 0, SEEK_END) == 0;
    const long length = ok ? std::ftell(f) : -1;
    ok = ok && length > 0 && length <= 0x10000 && std::fseek(f, 0, SEEK_SET) == 0;
    if (ok) {
        size = std::size_t(length);
        out.assign(std::max(size, RkgSize), 0);
        ok = std::fread(out.data(), 1, size, f) == size;
    }
    std::fclose(f);
    return ok;
}
// The header alone (GhostFileGroup::readHeader lists ghosts from headers), with
// the size a whole file of that kind needs. The CRC-32 is checked on load.
bool readHeader(const char* path, GhostHeader& h)
{
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::uint8_t head[RkgHeaderSize];
    bool ok = std::fread(head, 1, sizeof head, f) == sizeof head && peekRkgHeader(head, sizeof head, h);
    long length = -1;
    if (ok && std::fseek(f, 0, SEEK_END) == 0) length = std::ftell(f);
    std::fclose(f);
    return ok && length >= long(RkgHeaderSize + 4) && length <= 0x10000 && (h.compressed || length >= long(RkgSize));
}

// The SD folder's ghosts: ghosts/*.rkg and ghosts/license-2..4/*.rkg, sorted by
// path so ties keep one order on every card.
struct CatalogEntry { std::array<char, 64> file{}; GhostHeader header; };
std::vector<CatalogEntry> catalog;
bool catalogReady = false;
void scanFolder(const char* sub)
{
    char folder[192];
    if (*sub) std::snprintf(folder, sizeof folder, "%s/ghosts/%s", root, sub);
    else std::snprintf(folder, sizeof folder, "%s/ghosts", root);
    DIR* dir = opendir(folder);
    if (!dir) return;
    while (const dirent* e = readdir(dir)) {
        if (!rkgName(e->d_name)) continue;
        CatalogEntry c;
        const int n = *sub ? std::snprintf(c.file.data(), c.file.size(), "%s/%s", sub, e->d_name)
                           : std::snprintf(c.file.data(), c.file.size(), "%s", e->d_name);
        if (n <= 0 || std::size_t(n) >= c.file.size()) continue;   // name too long for a GhostRef
        char path[256];
        ghostPath(path, sizeof path, c.file.data());
        if (readHeader(path, c.header)) catalog.push_back(c);
    }
    closedir(dir);
}
void ensureCatalog()
{
    if (catalogReady) return;
    catalog.clear();
    scanFolder("");
    for (const char* sub : {"license-2", "license-3", "license-4"}) scanFolder(sub);
    std::sort(catalog.begin(), catalog.end(), [](const CatalogEntry& a, const CatalogEntry& b) {
        return std::strcmp(a.file.data(), b.file.data()) < 0;
    });
    catalogReady = true;
}
// Disc files never change: read once.
struct StaffHeader { bool read = false, valid = false; GhostHeader header; };
std::array<std::array<StaffHeader, 32>, 2> staffCache{};
const GhostHeader* staffHeader(bool expert, unsigned slot)
{
    StaffHeader& s = staffCache[expert][slot & 31];
    if (!s.read) {
        char path[256];
        staffPath(path, sizeof path, expert, slot);
        s.read = true;
        s.valid = readHeader(path, s.header);
    }
    return s.valid ? &s.header : nullptr;
}
// isFastStaffGhostUnlocked (PAL 0x80550468): 2 when the licence's top-1 time is
// at or under the course's threshold (rodata 0x80891070).
bool expertAppeared(const SaveStore& store, unsigned course)
{
    const TimeRecord best = store.timeRecord(course, 0);
    return course < 32 && best.valid && best.ms <= unlock_tables::ExpertGhostMs[course];
}
// The licence whose flagged own file this catalogue entry is, or -1.
int ownerOf(const SaveStore& store, const CatalogEntry& c)
{
    for (unsigned l = 0; l < SaveStore::Licenses; ++l) {
        char own[64];
        ownRelative(own, sizeof own, l, c.header.course);
        if (!strcasecmp(own, c.file.data()) && store.pbGhost(l, c.header.course)) return int(l);
    }
    return -1;
}
bool listable(const GhostHeader& h, unsigned course, GhostUsable usable)
{
    return h.course == course && h.type != 0 && usable(h.character, h.vehicle);
}
GhostEntry entryOf(const GhostRef& ref, const GhostHeader& h)
{
    GhostEntry e;
    e.ref = ref;
    e.type = h.type; e.course = h.course; e.finish = h.finish;
    e.lapCount = h.lapCount; e.laps = h.laps;
    e.name = h.miiName; e.miiId = h.miiId;
    e.country = std::uint8_t(h.location >> 24);
    e.nintendo = h.type == 0x25 || h.type == 0x26;
    e.character = h.character; e.vehicle = h.vehicle; e.controller = h.controller;
    e.automaticDrift = h.automaticDrift;
    e.year = h.year; e.month = h.month; e.day = h.day;
    return e;
}
// GhostList_init's fill order: licence 1-4, downloaded (port: the fastest 32,
// retail's downloaded capacity), normal staff while the expert ghost has not
// appeared for the current licence, else expert; at most 38.
template <class Add> void collect(const SaveStore& store, unsigned course, GhostUsable usable, Add&& add)
{
    ensureCatalog();
    unsigned n = 0;
    auto push = [&](const GhostRef& ref, const GhostHeader& h) {
        if (n < GhostList::Capacity) { add(ref, h); ++n; }
    };
    for (unsigned l = 0; l < SaveStore::Licenses; ++l) {
        if (!store.pbGhost(l, course)) continue;
        char own[64];
        ownRelative(own, sizeof own, l, course);
        for (const auto& c : catalog)
            if (!strcasecmp(c.file.data(), own) && listable(c.header, course, usable)) {
                GhostRef ref; ref.kind = licenseGhostKind(l); ref.course = std::uint8_t(course);
                push(ref, c.header);
            }
    }
    std::vector<const CatalogEntry*> downloaded;
    for (const auto& c : catalog)
        if (listable(c.header, course, usable) && ownerOf(store, c) < 0) downloaded.push_back(&c);
    std::stable_sort(downloaded.begin(), downloaded.end(), [](const CatalogEntry* a, const CatalogEntry* b) {
        return rkgMilliseconds(a->header.finish) < rkgMilliseconds(b->header.finish);
    });
    if (downloaded.size() > 32) downloaded.resize(32);
    std::stable_sort(downloaded.begin(), downloaded.end(), [](const CatalogEntry* a, const CatalogEntry* b) {
        return std::strcmp(a->file.data(), b->file.data()) < 0;
    });
    for (const CatalogEntry* c : downloaded) {
        GhostRef ref; ref.kind = GhostKind::Downloaded; ref.course = std::uint8_t(course); ref.file = c->file;
        push(ref, c->header);
    }
    const int slot = saveSlotForCourse(course);
    const bool expert = expertAppeared(store, course);
    if (const GhostHeader* h = slot >= 0 ? staffHeader(expert, unsigned(slot)) : nullptr; h && listable(*h, course, usable)) {
        GhostRef ref; ref.kind = expert ? GhostKind::Expert : GhostKind::Staff; ref.course = std::uint8_t(course);
        push(ref, *h);
    }
}
void today(GhostInfo& info)
{
    const std::time_t now = std::time(nullptr);
    if (const std::tm* date = std::gmtime(&now); date && date->tm_year >= 100 && date->tm_year < 200) {
        info.year = std::uint8_t(date->tm_year - 100);
        info.month = std::uint8_t(date->tm_mon + 1);
        info.day = std::uint8_t(date->tm_mday);
    }
}
void makeFolder(const char* path)
{
    char p[256];
    std::snprintf(p, sizeof p, "%s", path);
    for (char* c = p + 1; *c; ++c)
        if (*c == '/' && c[-1] != ':') { *c = 0; mkdir(p, 0777); *c = '/'; }
    mkdir(p, 0777);
}
}

void setTimeTrialRoot(const char* folder)
{
    std::snprintf(root, sizeof root, "%s", folder);
    invalidateGhosts();
    staffCache = {};
}
void setGhostLocation(std::uint8_t country, std::uint8_t state)
{
    location = country == 0xFF ? 0xFFFFFFFFu : std::uint32_t(country) << 24 | std::uint32_t(state) << 16;
}
void invalidateGhosts()
{
    catalog.clear();
    catalog.shrink_to_fit();
    catalogReady = false;
}

std::array<std::uint8_t, 32> ghostCounts(const SaveStore& store, GhostUsable usable)
{
    std::array<std::uint8_t, 32> counts{};
    for (unsigned course = 0; course < counts.size(); ++course)
        collect(store, course, usable, [&](const GhostRef&, const GhostHeader&) { ++counts[course]; });
    return counts;
}

void GhostList::build(const SaveStore& store, unsigned course, GhostUsable usable)
{
    count_ = 0;
    collect(store, course, usable, [&](const GhostRef& ref, const GhostHeader& h) { entries_[count_++] = entryOf(ref, h); });
    // compareGhostEntries (PAL 0x805E2430): NEW first, then the slowest first
    // (time(b) - time(a)); ties keep the fill order (retail: qsort, unspecified).
    std::stable_sort(entries_.begin(), entries_.begin() + count_, [](const GhostEntry& a, const GhostEntry& b) {
        if (a.isNew != b.isNew) return a.isNew;
        return rkgMilliseconds(a.finish) > rkgMilliseconds(b.finish);
    });
}
bool GhostList::anyNew() const
{
    return std::any_of(entries_.begin(), entries_.begin() + count_, [](const GhostEntry& e) { return e.isNew; });
}
GhostList& ghostList()
{
    static GhostList list;
    return list;
}

bool TimeTrialGhost::load(const GhostRef& ref, GhostUsable usable)
{
    clear();
    if (!ref.valid()) return false;
    char path[256];
    if (isLicenseGhost(ref.kind)) {
        char own[64];
        ownRelative(own, sizeof own, unsigned(ref.kind), ref.course);
        ghostPath(path, sizeof path, own);
    } else if (ref.kind == GhostKind::Downloaded) {
        if (!ref.file[0] || std::strstr(ref.file.data(), "..")) return false;
        ghostPath(path, sizeof path, ref.file.data());
    } else {
        const int slot = saveSlotForCourse(ref.course);
        if (slot < 0) return false;
        staffPath(path, sizeof path, ref.kind == GhostKind::Expert, unsigned(slot));
    }
    std::vector<std::uint8_t> file, section;
    std::vector<GhostFrame> frames;
    std::size_t size = 0;
    GhostHeader h;
    if (!readFile(path, file, size) || !readRkgHeader(file.data(), size, h) || h.course != ref.course ||
        !usable(h.character, h.vehicle) || !rkgInputSection(file.data(), size, section) ||
        !decodeGhostInputs(section.data(), section.size(), frames))
        return false;
    file_.swap(file);
    frames_.swap(frames);
    header_ = h;
    ref_ = ref;
    return true;
}
bool TimeTrialGhost::own(const SaveStore& store) const
{
    return ready() && isLicenseGhost(ref_.kind) && int(ref_.kind) == store.current();
}
// Selecting a licence: its ghost ownership is read again.
void TimeTrialGhost::setLicense(unsigned) { invalidateGhosts(); }

void TimeTrialSession::begin(const SaveStore& store, unsigned course, const GhostRef& raced)
{
    result_ = {};
    runRkg_.clear();
    course_ = course;
    raced_ = raced;
    savedGhost_ = {};
    // fn_1_34D1B0 (page init at section load): the state before the run.
    expertBefore_ = expertAppeared(store, course);
    bestLapBefore_ = store.timeRecord(course, 5);
}

const TtRunResult& TimeTrialSession::finish(const SaveStore& store, const TtRunInput& in, const TimeTrialGhost& raced)
{
    result_ = {};
    result_.valid = true;
    result_.run = in;
    result_.run.inputs = nullptr;
    course_ = in.course;
    const std::uint32_t ms = rkgMilliseconds(in.finish);
    // RacePage_beforeCalc (PAL 0x80856CEC): the place before insertion.
    result_.rank = store.leaderboardSlot(in.course, ms);
    result_.newRecord = result_.rank == 0;
    if (raced.ready() && !raced.own(store)) {
        // Another's ghost (staff, expert, downloaded, another licence's): strictly faster wins.
        const bool win = ms < rkgMilliseconds(raced.header().finish);
        result_.finishMessage = win ? 0x4B6 : 0x4B7;
        result_.finishType = win ? 0 : 2;
    } else {
        result_.finishMessage = 0x4B5;
        result_.finishType = result_.rank == 0 ? 0 : result_.rank > 0 ? 1 : 2;
    }
    // GhostFile::init (PAL 0x8051CB1C): type 1, the run's times and driver, the
    // controller, today's date, the console location and the licence's Mii.
    runRkg_.clear();
    if (in.inputs && !in.inputs->full()) {
        GhostInfo info;
        info.finish = in.finish;
        info.laps = in.laps;
        info.course = std::uint8_t(in.course);
        info.character = in.character;
        info.vehicle = in.vehicle;
        info.controller = PortControllerType;
        info.type = 1;
        info.automaticDrift = in.automaticDrift;
        today(info);
        if (store.current() >= 0) {
            info.miiName = store.name(unsigned(store.current()));
            info.miiId = store.miiId(unsigned(store.current()));
        }
        info.location = location;
        runRkg_.assign(RkgSize, 0);
        if (!buildRkg(*in.inputs, info, runRkg_.data())) runRkg_.clear();
    }
    return result_;
}

const TtRunResult& TimeTrialSession::commit(SaveStore& store)
{
    if (!result_.valid || result_.committed) return result_;
    result_.committed = true;
    const unsigned course = result_.run.course;
    // fn_1_34577C (PAL 0x80855B30): the top 5 ...
    TimeRecord run;
    run.ms = rkgMilliseconds(result_.run.finish);
    run.character = result_.run.character;
    run.vehicle = result_.run.vehicle;
    run.controller = PortControllerType;
    result_.rank = store.recordTime(course, run);
    result_.newRecord = result_.rank == 0;
    // ... the best lap: the fastest lap, the first on a tie, written only when
    // strictly faster than the stored one ...
    int best = -1;
    for (unsigned i = 0; i < result_.run.laps.size(); ++i) {
        const std::uint32_t lap = rkgMilliseconds(result_.run.laps[i]);
        if (lap && (best < 0 || lap < rkgMilliseconds(result_.run.laps[unsigned(best)]))) best = int(i);
    }
    if (best >= 0) {
        TimeRecord lap = run;
        lap.ms = rkgMilliseconds(result_.run.laps[unsigned(best)]);
        if (store.recordBestLap(course, lap)) result_.bestLapIndex = best + 1;
    }
    // ... and the personal-best ghost: a new course record under 6:00 whose
    // inputs fit (GlobalContext +0x3D0).
    const int licence = store.current();
    if (result_.rank == 0 && result_.run.finish.min < 6 && !runRkg_.empty() && licence >= 0) {
        char folder[192], own[64], path[256], temporary[256];
        if (licence) std::snprintf(folder, sizeof folder, "%s/ghosts/license-%d", root, licence + 1);
        else std::snprintf(folder, sizeof folder, "%s/ghosts", root);
        ownRelative(own, sizeof own, unsigned(licence), course);
        ghostPath(path, sizeof path, own);
        std::snprintf(temporary, sizeof temporary, "%s/pb.tmp", folder);
        makeFolder(folder);
        bool ok = false;
        if (std::FILE* f = std::fopen(temporary, "wb")) {
            ok = std::fwrite(runRkg_.data(), 1, runRkg_.size(), f) == runRkg_.size();
            ok = std::fclose(f) == 0 && ok;
        }
        if (ok && exists(path)) {
            if (store.pbGhost(unsigned(licence), course))
                ok = std::remove(path) == 0;   // the licence's previous ghost, replaced as on retail
            else {
                // Not this licence's ghost (an erased licence's, owner decision 6): kept.
                char kept[256];
                ok = false;
                for (unsigned k = 1; k < 1000 && !ok; ++k) {
                    std::snprintf(kept, sizeof kept, "%s/pb-%02x-kept-%u.rkg", folder, course, k);
                    if (!exists(kept)) ok = std::rename(path, kept) == 0;
                }
            }
        }
        ok = ok && std::rename(temporary, path) == 0;
        if (!ok) std::remove(temporary);
        if (ok) {
            store.setPbGhost(unsigned(licence), course);
            savedGhost_.kind = licenseGhostKind(unsigned(licence));
            savedGhost_.course = std::uint8_t(course);
            invalidateGhosts();
        }
        result_.ghostSaved = ok;
    }
    // fn_1_34D3D8: the board shows the notice when the expert ghost appeared with this run.
    result_.expertAppeared = !expertBefore_ && expertAppeared(store, course);
    store.markDirty();
    return result_;
}

TtBoard TimeTrialSession::board(const SaveStore& store) const
{
    TtBoard b;
    const unsigned course = result_.valid ? result_.run.course : course_;
    auto row = [](const TimeRecord& r) {
        TtBoardRow w;
        w.valid = r.valid;
        if (r.valid) {
            w.time = rkgTime(r.ms);
            w.character = r.character;
            w.vehicle = r.vehicle;
            w.controller = r.controller;
        }
        return w;
    };
    for (unsigned rank = 0; rank < b.top.size(); ++rank) {
        b.top[rank] = row(store.timeRecord(course, rank));
        b.top[rank].highlight = b.top[rank].valid && result_.committed && int(rank) == result_.rank;
    }
    const TimeRecord lap = store.timeRecord(course, 5);
    b.bestLap = row(lap);
    b.bestLap.highlight = lap.valid && !(bestLapBefore_.valid && bestLapBefore_.ms == lap.ms);
    return b;
}

GhostRef TimeTrialSession::retryGhost(const SaveStore& store) const
{
    // RaceMenuPage_onButtonFront case 3: solo or the own ghost, and a ghost saved
    // -> the new personal-best ghost.
    const bool soloOrOwn = !raced_.valid() || (isLicenseGhost(raced_.kind) && int(raced_.kind) == store.current());
    return result_.ghostSaved && soloOrOwn ? savedGhost_ : raced_;
}

TimeTrialSession& timeTrialSession()
{
    static TimeTrialSession session;
    return session;
}

unsigned claimLegacyPbGhosts(SaveStore& store)
{
    unsigned claimed = 0;
    for (unsigned l = 0; l < SaveStore::Licenses; ++l) {
        if (!store.occupied(l)) continue;
        for (unsigned course = 0; course < 32; ++course) {
            if (store.pbGhost(l, course)) continue;
            const TimeRecord best = store.licenseTimeRecord(l, course, 0);
            if (!best.valid) continue;
            char own[64], path[256];
            ownRelative(own, sizeof own, l, course);
            ghostPath(path, sizeof path, own);
            GhostHeader h;
            if (readHeader(path, h) && h.course == course && h.type != 0 && rkgMilliseconds(h.finish) == best.ms) {
                store.setPbGhost(l, course);
                ++claimed;
            }
        }
    }
    if (claimed) invalidateGhosts();
    return claimed;
}
}
