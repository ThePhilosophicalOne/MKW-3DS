// Host tests for include/mkw/time_trial_ghost.hpp (ghost list, ghost files,
// Time Trial run results) and the Release 2 parts of ghost_file / save_store.
// Build and run: tools/tests/run_tt_tests.sh (MSYS2 g++). With MKW_STAFF_DIR set
// to a folder holding Race/TimeAttack/ghost1|ghost2 (data/extracted), the 64 disc
// staff ghosts are checked too.
#include <mkw/time_trial_ghost.hpp>
#include <mkw/unlock_tables.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
namespace fs = std::filesystem;
using namespace mkw;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static std::vector<std::uint8_t> bytes(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static void put(const fs::path& p, const std::vector<std::uint8_t>& b)
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}
static std::uint32_t be32(const std::uint8_t* p) { return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3]; }
static void put32(std::uint8_t* p, std::uint32_t v) { p[0] = std::uint8_t(v >> 24); p[1] = std::uint8_t(v >> 16); p[2] = std::uint8_t(v >> 8); p[3] = std::uint8_t(v); }
static unsigned crc16(const std::uint8_t* p, std::size_t n)
{
    unsigned c = 0;
    while (n--) { c ^= unsigned(*p++) << 8; for (int b = 0; b < 8; ++b) c = (c & 0x8000 ? c << 1 ^ 0x1021 : c << 1) & 0xFFFF; }
    return c;
}
static const std::uint8_t* lic(const SaveStore& s, unsigned slot) { return s.core() + 8 + slot * 0x8CC0; }
static MiiName nameOf(const char* s)
{
    MiiName n{};
    for (unsigned i = 0; i < n.size() && s[i]; ++i) n[i] = char16_t(s[i]);
    return n;
}
static bool sameName(const std::array<char16_t, 10>& a, const char* s) { return a == nameOf(s); }

struct Dir {
    fs::path path;
    explicit Dir(const char* name)
    {
        path = fs::temp_directory_path() / (std::string("mkw-tt-") + name + "-" + std::to_string(std::rand()));
        fs::remove_all(path);
        fs::create_directories(path);
        setTimeTrialRoot(str().c_str());
    }
    ~Dir() { fs::remove_all(path); }
    std::string str() const { return path.generic_string(); }
};

static bool anyone(unsigned, unsigned) { return true; }
static bool noMii(unsigned character, unsigned) { return character < 24; }

static GhostRecorder recorder(unsigned frames = 200)
{
    GhostRecorder r;
    r.reset();
    for (unsigned i = 0; i < frames; ++i) { GhostFrame f; f.buttons = i % 50 < 40 ? 1 : 9; f.stickX = std::uint8_t(7 + i % 3); r.push(f); }
    return r;
}
struct Fixture {
    unsigned course = 0x08;
    std::uint32_t ms = 90000;
    std::uint8_t type = 1, character = 1, vehicle = 2, controller = 2;
    std::uint32_t location = 0xFFFFFFFFu;
    const char* name = "";
};
static std::vector<std::uint8_t> rkg(const Fixture& x)
{
    GhostInfo info;
    info.finish = rkgTime(x.ms);
    info.laps = {rkgTime(x.ms / 3), rkgTime(x.ms / 3), rkgTime(x.ms - 2 * (x.ms / 3))};
    info.course = std::uint8_t(x.course); info.character = x.character; info.vehicle = x.vehicle;
    info.controller = x.controller; info.type = x.type; info.location = x.location;
    info.miiName = nameOf(x.name);
    info.year = 8; info.month = 2; info.day = 21;
    std::vector<std::uint8_t> out(RkgSize);
    buildRkg(recorder(), info, out.data());
    return out;
}
static void fixCrc(std::vector<std::uint8_t>& b) { put32(b.data() + b.size() - 4, rkgCrc32(b.data(), b.size() - 4)); }
// Yaz1 with literals only: a valid stream every decoder expands.
static std::vector<std::uint8_t> compress(const std::vector<std::uint8_t>& plain)
{
    const std::uint32_t inputs = be32(plain.data() + 0xC) & 0xFFFF;
    std::vector<std::uint8_t> yaz = {'Y', 'a', 'z', '1', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    put32(yaz.data() + 4, inputs);
    for (std::uint32_t i = 0; i < inputs; i += 8) {
        yaz.push_back(0xFF);
        for (std::uint32_t k = i; k < i + 8 && k < inputs; ++k) yaz.push_back(plain[RkgHeaderSize + k]);
    }
    std::vector<std::uint8_t> out(plain.begin(), plain.begin() + RkgHeaderSize);
    out[0xC] |= 0x08;
    out.resize(RkgHeaderSize + 4);
    put32(out.data() + RkgHeaderSize, std::uint32_t(yaz.size()));
    out.insert(out.end(), yaz.begin(), yaz.end());
    out.resize(out.size() + 4);
    fixCrc(out);
    return out;
}
static fs::path staffFile(const Dir& d, bool expert, unsigned slot)
{
    char name[64];
    std::snprintf(name, sizeof name, "Race/TimeAttack/ghost%d/ghost%d_comp_%02u.rkg", expert ? 2 : 1, expert ? 2 : 1, slot);
    return d.path / name;
}
static std::unique_ptr<SaveStore> store(const Dir& d, unsigned licences = 4)
{
    auto s = std::make_unique<SaveStore>();
    s->boot(d.str().c_str());
    const char* names[4] = {"Toad", "Ann", "Bo", "Cy"};
    for (unsigned l = 0; l < licences; ++l) s->createLicense(l, nameOf(names[l]), MiiId{std::uint8_t(0x80 + l), 1, 2, 3, 4, 5, 6, 7});
    s->select(0);
    return s;
}
static TtRunInput run(unsigned course, std::uint32_t ms, const GhostRecorder* inputs, std::array<std::uint32_t, 3> laps = {0, 0, 0})
{
    TtRunInput in;
    in.course = course;
    in.finish = rkgTime(ms);
    if (!laps[0]) laps = {ms / 3, ms / 3, ms - 2 * (ms / 3)};
    for (unsigned i = 0; i < 3; ++i) in.laps[i] = rkgTime(laps[i]);
    in.character = 3; in.vehicle = 4; in.inputs = inputs;
    return in;
}

// RKG writer and reader: Mii name/ID, location, controller, laps, retail ranges, Yaz1.
static void testCodec()
{
    Fixture x; x.name = "Toad"; x.location = 0x31120000u; x.controller = 2; x.type = 1;
    auto b = rkg(x);
    GhostHeader h;
    CHECK(readRkgHeader(b.data(), b.size(), h));
    CHECK(h.course == 0x08 && rkgMilliseconds(h.finish) == 90000 && h.character == 1 && h.vehicle == 2);
    CHECK(h.type == 1 && h.controller == 2 && h.location == 0x31120000u && sameName(h.miiName, "Toad"));
    CHECK(h.lapCount == 3 && rkgMilliseconds(h.laps[0]) == 30000 && h.year == 8 && h.month == 2 && h.day == 21);
    CHECK(be32(b.data() + 0x34) == 0x31120000u && b[0x3E] == 0 && b[0x3F] == 'T');
    CHECK(unsigned(b[0x86] << 8 | b[0x87]) == crc16(b.data() + 0x3C, 0x4A));
    GhostHeader peek;
    CHECK(peekRkgHeader(b.data(), RkgHeaderSize, peek) && sameName(peek.miiName, "Toad") && peek.location == h.location);
    CHECK(peekRkgHeader(b.data(), 0x10, peek) && peek.miiName[0] == 0);
    auto bad = b; bad[0x8] = std::uint8_t(36 << 2); fixCrc(bad);    // vehicle 36
    CHECK(!readRkgHeader(bad.data(), bad.size(), h));
    bad = b; put32(bad.data() + 0x8, (be32(b.data() + 0x8) & ~(0x3Fu << 20)) | 48u << 20); fixCrc(bad);   // character 48
    CHECK(!readRkgHeader(bad.data(), bad.size(), h));
    const auto packed = compress(b);
    std::vector<std::uint8_t> plainSection, packedSection;
    CHECK(readRkgHeader(packed.data(), packed.size(), h) && h.compressed && sameName(h.miiName, "Toad"));
    CHECK(rkgInputSection(b.data(), b.size(), plainSection) && rkgInputSection(packed.data(), packed.size(), packedSection));
    CHECK(packedSection.size() <= plainSection.size() && std::equal(packedSection.begin(), packedSection.end(), plainSection.begin()));
}

// GhostList_init: kinds, ownership by the RKPD +0x04 bit, retail ranges, drivers, order.
static void testList()
{
    Dir d("list");
    auto s = store(d);
    put(d.path / "ghosts/pb-08.rkg", rkg({0x08, 90000, 1}));
    s->setPbGhost(0, 0x08);
    put(d.path / "ghosts/license-2/pb-08.rkg", rkg({0x08, 95000, 1}));
    s->setPbGhost(1, 0x08);
    put(d.path / "ghosts/license-3/pb-08.rkg", rkg({0x08, 99000, 1}));   // no bit: another player's ghost
    Fixture a{0x08, 85000, 2}; a.location = 0x31000000u; a.name = "Ana"; a.controller = 0;
    put(d.path / "ghosts/a.rkg", rkg(a));
    put(d.path / "ghosts/b.rkg", rkg({0x01, 85000, 2}));
    auto veh = rkg({0x08, 70000, 2}); veh[0x8] = std::uint8_t(40 << 2); fixCrc(veh);
    put(d.path / "ghosts/vehicle.rkg", veh);                              // retail range: not listed
    Fixture mii{0x08, 71000, 2}; mii.character = 0x18;
    put(d.path / "ghosts/mii.rkg", rkg(mii));                            // a Mii driver: not drawable yet
    put(d.path / "ghosts/notes.txt", {'x'});
    Fixture staff{0x08, 100000, 0x25}; staff.name = "Nin*sato"; staff.location = 0x01160000u;
    put(staffFile(d, false, 0), compress(rkg(staff)));
    put(staffFile(d, true, 0), compress(rkg({0x08, 80000, 0x26})));
    invalidateGhosts();
    auto& list = ghostList();
    list.build(*s, 0x08, noMii);
    CHECK(list.count() == 5);
    const std::uint32_t times[5] = {100000, 99000, 95000, 90000, 85000};   // slowest first
    const GhostKind kinds[5] = {GhostKind::Staff, GhostKind::Downloaded, GhostKind::License2, GhostKind::License1, GhostKind::Downloaded};
    for (unsigned i = 0; i < 5 && list.entry(i); ++i) CHECK(rkgMilliseconds(list.entry(i)->finish) == times[i] && list.entry(i)->ref.kind == kinds[i]);
    if (const GhostEntry *e0 = list.entry(0), *e1 = list.entry(1), *e4 = list.entry(4); e0 && e1 && e4) {
        CHECK(e0->nintendo && e0->type == 0x25 && sameName(e0->name, "Nin*sato"));
        CHECK(std::string(e1->ref.file.data()) == "license-3/pb-08.rkg");
        CHECK(e4->country == 0x31 && !e4->nintendo && e4->controller == 0 && sameName(e4->name, "Ana"));
        CHECK(std::string(e4->ref.file.data()) == "a.rkg" && e4->course == 0x08);
    }
    CHECK(!list.entry(5) && !list.anyNew());
    list.build(*s, 0x08, anyone);
    CHECK(list.count() == 6);                                            // the Mii ghost too
    const auto counts = ghostCounts(*s, noMii);
    CHECK(counts[0x08] == 5 && counts[0x01] == 1 && counts[0x00] == 0);
    // Licence 2's list is the same set (every licence's ghosts are listed).
    s->select(1);
    list.build(*s, 0x08, noMii);
    CHECK(list.count() == 5);
    // An erased licence's ghost is another player's ghost for everyone.
    s->eraseLicense(1);
    s->select(0);
    invalidateGhosts();
    list.build(*s, 0x08, noMii);
    CHECK(list.count() == 5 && list.entry(2) && list.entry(2)->ref.kind == GhostKind::Downloaded);
    // Loading: each kind from its file; a damaged CRC fails (race solo).
    TimeTrialGhost g;
    for (unsigned i = 0; i < list.count(); ++i) CHECK(g.load(list.entry(i)->ref, noMii) && g.ready() && rkgMilliseconds(g.header().finish) == rkgMilliseconds(list.entry(i)->finish));
    auto broken = rkg({0x08, 60000, 2}); broken[0x200] ^= 1;
    put(d.path / "ghosts/broken.rkg", broken);
    invalidateGhosts();
    list.build(*s, 0x08, noMii);
    CHECK(list.count() == 6 && list.entry(5) && !g.load(list.entry(5)->ref, noMii) && !g.ready());
    GhostRef own; own.kind = GhostKind::License1; own.course = 0x08;
    CHECK(g.load(own, noMii) && g.own(*s));
    s->select(2);
    CHECK(!g.own(*s));
    GhostRef escape; escape.course = 0x08; std::snprintf(escape.file.data(), escape.file.size(), "../rksys.dat");
    CHECK(!g.load(escape, noMii) && !g.load(GhostRef{}, noMii));
}

// isFastStaffGhostUnlocked: at or under the threshold -> the expert ghost replaces the normal one.
static void testExpertBoundary()
{
    Dir d("expert");
    auto s = store(d);
    const unsigned mc = 0x00, slot = 4;   // Mario Circuit, save slot 4
    put(staffFile(d, false, slot), compress(rkg({mc, 104777, 0x25})));
    put(staffFile(d, true, slot), compress(rkg({mc, 93702, 0x26})));
    invalidateGhosts();
    auto& list = ghostList();
    list.build(*s, mc, anyone);
    CHECK(list.count() == 1 && list.entry(0)->ref.kind == GhostKind::Staff);
    TimeRecord r; r.ms = unlock_tables::ExpertGhostMs[mc] + 1;
    s->recordTime(mc, r);
    list.build(*s, mc, anyone);
    CHECK(list.count() == 1 && list.entry(0)->ref.kind == GhostKind::Staff);
    r.ms = unlock_tables::ExpertGhostMs[mc];
    s->recordTime(mc, r);
    list.build(*s, mc, anyone);
    CHECK(list.count() == 1 && list.entry(0)->ref.kind == GhostKind::Expert && list.entry(0)->type == 0x26);
    s->select(1);                                                         // per licence
    list.build(*s, mc, anyone);
    CHECK(list.count() == 1 && list.entry(0)->ref.kind == GhostKind::Staff);
}

// Capacity: the fastest 32 downloaded ghosts per course, 38 entries at most.
static void testCapacity()
{
    Dir d("cap");
    auto s = store(d);
    for (unsigned i = 0; i < 40; ++i) {
        char name[32]; std::snprintf(name, sizeof name, "ghosts/g%02u.rkg", i);
        put(d.path / name, rkg({0x01, 60000 + 1000 * i, 2}));
    }
    invalidateGhosts();
    auto& list = ghostList();
    list.build(*s, 0x02, anyone);    // (staff headers are read once: no disc file for 0x01 yet)
    list.build(*s, 0x01, anyone);
    CHECK(list.count() == 32);
    CHECK(list.entry(0) && rkgMilliseconds(list.entry(0)->finish) == 60000 + 31000);    // slowest of the fastest 32
    CHECK(list.entry(31) && rkgMilliseconds(list.entry(31)->finish) == 60000);
    put(d.path / "ghosts/pb-01.rkg", rkg({0x01, 59000, 1}));
    s->setPbGhost(0, 0x01);
    setTimeTrialRoot(d.str().c_str());   // a new SD root reads the disc files again
    put(staffFile(d, false, 1), rkg({0x01, 97856, 0x25}));
    invalidateGhosts();
    list.build(*s, 0x01, anyone);
    CHECK(list.count() == 34 && ghostCounts(*s, anyone)[0x01] == 34);
}

// finish() writes nothing; commit() writes the records, the best lap, the bits and the ghost.
static void testRunAndCommit()
{
    Dir d("run");
    auto s = store(d);
    setGhostLocation(49, 0x12);
    const auto rec = recorder();
    auto& tt = timeTrialSession();
    TimeTrialGhost solo;
    const unsigned mg = 0x02;   // Mushroom Gorge, slot 2
    tt.begin(*s, mg, GhostRef{});
    const auto before = std::vector<std::uint8_t>(s->core(), s->core() + SaveStore::CoreSize);
    const auto& r = tt.finish(*s, run(mg, 140000, &rec, {47000, 46000, 47000}), solo);
    CHECK(r.valid && r.rank == 0 && r.newRecord && r.finishMessage == 0x4B5 && r.finishType == 0 && !r.committed);
    CHECK(!std::memcmp(before.data(), s->core(), SaveStore::CoreSize) && !fs::exists(d.path / "ghosts/pb-02.rkg"));
    CHECK(tt.runRkg().size() == RkgSize);
    const auto& c = tt.commit(*s);
    CHECK(c.committed && c.rank == 0 && c.bestLapIndex == 2 && c.ghostSaved && !c.expertAppeared && s->dirty());
    CHECK(s->timeRecord(mg, 0).ms == 140000 && s->timeRecord(mg, 5).ms == 46000 && s->timeRecord(mg, 0).controller == 2);
    const std::uint8_t* e = lic(*s, 0) + 0xDC0 + 2 * 0x60;
    CHECK(e[0x03] == 'T' && e[0x18] == 0x80 && unsigned(e[0x4A] << 8 | e[0x4B]) == crc16(e, 0x4A));
    CHECK(be32(lic(*s, 0) + 0x04) == 4u && be32(lic(*s, 0) + 0x0C) == 4u && be32(lic(*s, 0) + 0x10) == 4u && s->pbGhost(0, mg));
    const auto ghost = bytes(d.path / "ghosts/pb-02.rkg");
    GhostHeader h;
    CHECK(readRkgHeader(ghost.data(), ghost.size(), h) && h.type == 1 && h.controller == 2 && h.course == mg);
    CHECK(h.location == (49u << 24 | 0x12u << 16) && sameName(h.miiName, "Toad") && h.miiId[0] == 0x80 && rkgMilliseconds(h.finish) == 140000);
    CHECK(&tt.commit(*s) == &c && c.committed);                          // once per finish
    // Slower run: top-5 place 1, no new best lap, no ghost; +0x10 untouched.
    tt.begin(*s, mg, GhostRef{});
    const auto& r2 = tt.finish(*s, run(mg, 141000, &rec, {48000, 47000, 46000}), solo);
    CHECK(r2.rank == 1 && !r2.newRecord && r2.finishType == 1);
    const auto& c2 = tt.commit(*s);
    CHECK(c2.rank == 1 && c2.bestLapIndex == -1 && !c2.ghostSaved && ghost == bytes(d.path / "ghosts/pb-02.rkg"));
    const auto board = tt.board(*s);
    CHECK(board.top[1].highlight && !board.top[0].highlight && board.top[0].valid && !board.top[2].valid && !board.bestLap.highlight);
    // Five better times, then a run that ranks nowhere: finish type 2.
    TimeRecord t; t.ms = 120000;
    for (unsigned i = 0; i < 5; ++i) s->recordTime(mg, t);
    tt.begin(*s, mg, GhostRef{});
    CHECK(tt.finish(*s, run(mg, 125000, &rec), solo).finishType == 2 && tt.result().rank == -1);
    CHECK(!tt.commit(*s).ghostSaved && s->timeRecord(mg, 4).ms == 120000);
    // Six minutes: 6:00.000 records but saves no ghost, 5:59.999 saves one.
    const unsigned gv = 0x03;   // Grumble Volcano, slot 10
    tt.begin(*s, gv, GhostRef{});
    tt.finish(*s, run(gv, 360000, &rec), solo);
    CHECK(tt.commit(*s).rank == 0 && !tt.result().ghostSaved && !fs::exists(d.path / "ghosts/pb-03.rkg"));
    tt.begin(*s, gv, GhostRef{});
    tt.finish(*s, run(gv, 359999, &rec), solo);
    CHECK(tt.commit(*s).ghostSaved && fs::exists(d.path / "ghosts/pb-03.rkg"));
    // No inputs (or a full recorder): no ghost, no replay.
    const unsigned dc = 0x09;
    tt.begin(*s, dc, GhostRef{});
    tt.finish(*s, run(dc, 100000, nullptr), solo);
    CHECK(tt.runRkg().empty() && tt.commit(*s).rank == 0 && !tt.result().ghostSaved);
    // Licence 2 saves into its own folder.
    s->select(1);
    tt.begin(*s, mg, GhostRef{});
    tt.finish(*s, run(mg, 100000, &rec), solo);
    CHECK(tt.commit(*s).ghostSaved && fs::exists(d.path / "ghosts/license-2/pb-02.rkg") && s->pbGhost(1, mg));
    setGhostLocation(0xFF, 0xFF);
}

// RacePage_beforeCalc outcomes.
static void testOutcomes()
{
    Dir d("outcome");
    auto s = store(d);
    const auto rec = recorder();
    const unsigned lc = 0x08;
    put(staffFile(d, false, 0), compress(rkg({lc, 90000, 0x25})));
    put(d.path / "ghosts/pb-08.rkg", rkg({lc, 95000, 1}));
    s->setPbGhost(0, lc);
    TimeRecord best; best.ms = 95000;
    s->recordTime(lc, best);
    invalidateGhosts();
    GhostRef staff; staff.kind = GhostKind::Staff; staff.course = lc;
    GhostRef own; own.kind = GhostKind::License1; own.course = lc;
    TimeTrialGhost g;
    auto& tt = timeTrialSession();
    CHECK(g.load(staff, anyone));
    tt.begin(*s, lc, staff);
    CHECK(tt.finish(*s, run(lc, 89999, &rec), g).finishMessage == 0x4B6 && tt.result().finishType == 0);
    CHECK(tt.finish(*s, run(lc, 90000, &rec), g).finishMessage == 0x4B7 && tt.result().finishType == 2);   // equal loses
    CHECK(tt.finish(*s, run(lc, 92000, &rec), g).finishMessage == 0x4B7 && tt.result().newRecord);         // lost, but a record
    CHECK(g.load(own, anyone) && g.own(*s));
    CHECK(tt.finish(*s, run(lc, 96000, &rec), g).finishMessage == 0x4B5 && tt.result().finishType == 1);
    CHECK(tt.finish(*s, run(lc, 94000, &rec), g).finishMessage == 0x4B5 && tt.result().finishType == 0);
    s->select(1);                                                       // licence 1's ghost, raced by licence 2
    CHECK(!g.own(*s) && tt.finish(*s, run(lc, 94000, &rec), g).finishMessage == 0x4B6);
}

// The expert notice, Retry's ghost and the best-lap highlight.
static void testNoticeRetryBoard()
{
    Dir d("notice");
    auto s = store(d);
    const auto rec = recorder();
    auto& tt = timeTrialSession();
    TimeTrialGhost none;
    const unsigned mc = 0x00;
    const std::uint32_t limit = unlock_tables::ExpertGhostMs[mc];
    tt.begin(*s, mc, GhostRef{});
    tt.finish(*s, run(mc, limit + 1, &rec), none);
    CHECK(!tt.commit(*s).expertAppeared);
    CHECK(tt.board(*s).bestLap.highlight);                              // first best lap
    GhostRef saved; saved.kind = GhostKind::License1; saved.course = mc;
    CHECK(tt.retryGhost(*s) == saved);                                  // solo + saved -> the new ghost
    tt.begin(*s, mc, saved);
    tt.finish(*s, run(mc, limit, &rec), none);
    CHECK(tt.commit(*s).expertAppeared && tt.retryGhost(*s) == saved);
    tt.begin(*s, mc, GhostRef{});
    tt.finish(*s, run(mc, limit - 5, &rec), none);
    CHECK(!tt.commit(*s).expertAppeared);                               // already there
    GhostRef staff; staff.kind = GhostKind::Expert; staff.course = mc;
    tt.begin(*s, mc, staff);
    tt.finish(*s, run(mc, limit - 10, &rec), none);
    CHECK(tt.commit(*s).ghostSaved && tt.retryGhost(*s) == staff);     // racing a staff ghost: the same ghost
    tt.begin(*s, mc, staff);
    tt.finish(*s, run(mc, limit + 500, &rec, {limit, limit, limit}), none);
    CHECK(!tt.commit(*s).ghostSaved && tt.retryGhost(*s) == staff && !tt.board(*s).bestLap.highlight);
}

// Owner decision 6: an erased licence's file is renamed, never overwritten.
static void testKeptFile()
{
    Dir d("kept");
    auto s = store(d);
    const auto rec = recorder();
    const unsigned cm = 0x05;   // Coconut Mall
    const auto old = rkg({cm, 150000, 1});
    put(d.path / "ghosts/license-4/pb-05.rkg", old);
    s->setPbGhost(3, cm);
    s->eraseLicense(3);
    CHECK(fs::exists(d.path / "ghosts/license-4/pb-05.rkg") && !s->pbGhost(3, cm));
    s->createLicense(3, nameOf("New"), MiiId{9});
    s->select(3);
    auto& tt = timeTrialSession();
    TimeTrialGhost none;
    tt.begin(*s, cm, GhostRef{});
    tt.finish(*s, run(cm, 160000, &rec), none);
    CHECK(tt.commit(*s).ghostSaved);
    CHECK(bytes(d.path / "ghosts/license-4/pb-05-kept-1.rkg") == old);
    const auto mine = bytes(d.path / "ghosts/license-4/pb-05.rkg");
    GhostHeader h;
    CHECK(readRkgHeader(mine.data(), mine.size(), h) && rkgMilliseconds(h.finish) == 160000 && sameName(h.miiName, "New"));
    // The licence's own previous ghost is replaced, as on retail.
    tt.begin(*s, cm, GhostRef{});
    tt.finish(*s, run(cm, 155000, &rec), none);
    CHECK(tt.commit(*s).ghostSaved && !fs::exists(d.path / "ghosts/license-4/pb-05-kept-2.rkg"));
    invalidateGhosts();
    ghostList().build(*s, cm, anyone);
    CHECK(ghostList().count() == 2);                                    // own + the kept one
}

// v0.7.0 / Release 1 ghosts get their bit when their time is the licence's record.
static void testLegacyClaim()
{
    Dir d("claim");
    auto s = store(d, 2);
    TimeRecord r; r.ms = 77777;
    s->recordTime(0x07, r);
    r.ms = 66666;
    s->recordTime(0x06, r);
    const auto match = rkg({0x07, 77777, 1}), other = rkg({0x06, 66667, 1});
    put(d.path / "ghosts/pb-07.rkg", match);
    put(d.path / "ghosts/pb-06.rkg", other);
    const auto stamp = fs::last_write_time(d.path / "ghosts/pb-07.rkg");
    CHECK(claimLegacyPbGhosts(*s) == 1 && s->pbGhost(0, 0x07) && !s->pbGhost(0, 0x06) && !s->pbGhost(1, 0x07));
    CHECK(claimLegacyPbGhosts(*s) == 0);
    CHECK(bytes(d.path / "ghosts/pb-07.rkg") == match && bytes(d.path / "ghosts/pb-06.rkg") == other);
    CHECK(fs::last_write_time(d.path / "ghosts/pb-07.rkg") == stamp);
    invalidateGhosts();
    ghostList().build(*s, 0x06, anyone);
    CHECK(ghostList().count() == 1 && ghostList().entry(0)->ref.kind == GhostKind::Downloaded);
}

// The 64 disc staff ghosts (optional).
static void testStaffFiles()
{
    const char* dir = std::getenv("MKW_STAFF_DIR");
    if (!dir) { std::puts("(MKW_STAFF_DIR not set: disc staff ghosts skipped)"); return; }
    setTimeTrialRoot(dir);
    const std::uint8_t table[32] = {0x08, 0x01, 0x02, 0x04, 0x00, 0x05, 0x06, 0x07, 0x09, 0x0F, 0x03, 0x0B, 0x0A, 0x0E, 0x0C, 0x0D,
                                    0x1F, 0x19, 0x18, 0x1E, 0x1B, 0x1A, 0x1D, 0x1C, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17};
    unsigned checked = 0;
    for (unsigned slot = 0; slot < 32; ++slot) {
        std::uint32_t times[2] = {};
        for (int expert = 0; expert < 2; ++expert) {
            char name[512];
            std::snprintf(name, sizeof name, "%s/Race/TimeAttack/ghost%d/ghost%d_comp_%02u.rkg", dir, expert + 1, expert + 1, slot);
            const auto b = bytes(name);
            GhostHeader h;
            std::vector<std::uint8_t> section;
            CHECK(readRkgHeader(b.data(), b.size(), h) && h.compressed && h.course == table[slot] && h.type == (expert ? 0x26 : 0x25));
            CHECK(rkgInputSection(b.data(), b.size(), section) && section.size() <= RkgInputCapacity);
            times[expert] = rkgMilliseconds(h.finish);
            GhostRef ref; ref.kind = expert ? GhostKind::Expert : GhostKind::Staff; ref.course = table[slot];
            TimeTrialGhost g;
            CHECK(g.load(ref, anyone) && g.header().miiName[0] == u'N');
            ++checked;
        }
        CHECK(times[0] > unlock_tables::ExpertGhostMs[table[slot]] && unlock_tables::ExpertGhostMs[table[slot]] > times[1]);
    }
    std::printf("(%u disc staff ghosts checked)\n", checked);
}

int main()
{
    std::srand(unsigned(std::time(nullptr)));
    testCodec();
    testList();
    testExpertBoundary();
    testCapacity();
    testRunAndCommit();
    testOutcomes();
    testNoticeRetryBoard();
    testKeptFile();
    testLegacyClaim();
    testStaffFiles();
    if (failures) { std::printf("%d Time Trial check(s) failed\n", failures); return 1; }
    std::puts("Time Trials: RKG codec, ghost list (kinds, ownership bits, ranges, order, caps), expert rule, "
              "finish/commit records, ghost save rule and bits, outcomes, notice, retry, board, kept files and "
              "legacy claim passed");
    return 0;
}
