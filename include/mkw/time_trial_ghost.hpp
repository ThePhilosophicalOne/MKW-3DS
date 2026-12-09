#pragma once
// Time Trial ghosts, records and run results (Release 2). Retail references,
// rules and every 3DS difference: findings/r2_data_plan.md (PAL addresses).
//   ghost list    GhostList_init 0x805E2200, fn_1_D1F20 0x805E22D4,
//                 compareGhostEntries 0x805E2430, GhostInfo fill fn_1_D25B8 0x805E296C
//   staff ghosts  ResourceManager::loadStaffGhostAsync 0x805427BC,
//                 isFastStaffGhostUnlocked 0x80550468 (thresholds 0x80891070)
//   finish        RacePage_beforeCalc 0x80856CEC (FINISH!/YOU WIN!/YOU LOSE, goal type)
//   splits page   fn_1_34577C 0x80855B30 (top 5, best lap, PB ghost save)
//   board         fn_1_34D1B0 0x8085D564 / fn_1_34D3D8 0x8085D78C ("fast staff ghost")
//   retry         RaceMenuPage_onButtonFront 0x8085A0F4 case 3
// SD layout: licence 1's personal-best ghosts are ghosts/pb-XX.rkg, licences
// 2-4 ghosts/license-N/pb-XX.rkg (XX = retail course id, hex). A file there is
// the licence's ghost only while its RKPD +0x04 bit is set (retail PB-ghost
// flags); every other .rkg under ghosts/ is another player's ("downloaded")
// ghost for every licence. Staff ghosts are the disc files under
// Race/TimeAttack/ghost1|ghost2/. Pure C++ (FILE*, dirent): host-testable.
#include <mkw/ghost_file.hpp>
#include <mkw/save_store.hpp>
#include <array>
#include <cstdint>
#include <vector>

namespace mkw {

// The port's SD folder (default "sdmc:/3ds/mkw-3ds"); host tests use a temp folder.
void setTimeTrialRoot(const char* folder);
// The console location written into port-made ghosts (RKG 0x34 country, 0x35
// state, 0x36 u16 = 0; retail SaveManager_getLocation 0x8054A9B8 with the
// default "share" setting). main.cpp sets it once at boot from CFG block
// 0xB0000 (byte 3 country, byte 2 state). Default 0xFF/0xFF = not shared.
void setGhostLocation(std::uint8_t country, std::uint8_t state);
// Controller type in port-made RKGs and Time Trial records (fn_1_10BBF8
// 0x8061BFAC: 0 Wii Wheel, 1 Nunchuk, 2 Classic, 3 GameCube). The 3DS buttons
// and Circle Pad are the Classic Controller layout (the pause diagram).
inline constexpr std::uint8_t PortControllerType = 2;

// GhostList list types (GhostManagerPage groups +0x54..+0x6C): the personal-best
// ghosts of licence 1-4, downloaded (the SD folder), normal staff (disc ghost1),
// expert staff (disc ghost2).
enum class GhostKind : std::uint8_t { License1 = 0, License2, License3, License4, Downloaded = 4, Staff = 5, Expert = 6 };
inline GhostKind licenseGhostKind(unsigned slot) { return GhostKind(slot & 3); }
inline bool isLicenseGhost(GhostKind k) { return std::uint8_t(k) < 4; }

// One ghost; copyable and stable across list rebuilds (menu selection, pause
// pages, Retry). An invalid ref (course 0xFF) means no ghost: Solo Time Trials.
struct GhostRef {
    GhostKind kind = GhostKind::Downloaded;
    std::uint8_t course = 0xFF;            // retail course id
    std::array<char, 64> file{};           // Downloaded only: path below ghosts/ ("x.rkg", "license-2/pb-08.rkg")
    bool valid() const { return course != 0xFF; }
    bool operator==(const GhostRef&) const = default;
};

// One sheet of the ghost list: every field GhostInfo shows (fn_1_D25B8).
struct GhostEntry {
    GhostRef ref;
    std::uint8_t type = 0;                 // RKG type: 1 PB, 2..0x24 downloaded kinds, 0x25 staff, 0x26 expert
    std::uint8_t course = 0;               // course_name: Common.bmg 0x2454 + course
    RkgTime finish{};                      // time: Menu.bmg 0x17A4 (99:59.999 when min >= 100)
    std::uint8_t lapCount = 0;
    std::array<RkgTime, 5> laps{};         // RKG lap splits (ghost time difference)
    std::array<char16_t, 10> name{};       // player: the RKG Mii name (Common.bmg 0x251D), cut at the first NUL
    std::array<std::uint8_t, 8> miiId{};   // RKG Mii +0x18 (the face comes with Release 5)
    std::uint8_t country = 0xFF;           // nationality: picture "%03d" of RKG 0x34 (hidden when the pane is missing)
    bool nintendo = false;                 // type 0x25/0x26: the nintendo pane instead of the flag
    std::uint8_t character = 0;            // chara (retail character id)
    std::uint8_t vehicle = 0;              // machine: picture "Vehicle%02d"
    std::uint8_t controller = 0xF;         // handle (Wii Wheel icon) visible iff 0
    bool automaticDrift = false;
    bool isNew = false;                    // NewIcon: always false (owner decision 5)
    std::uint8_t year = 0, month = 1, day = 1;   // RKG date, year from 2000
};

// usable: whether the port can draw and race a character/vehicle pair (main.cpp
// ghostDrawable); other ghosts are left out of the list and the counts.
using GhostUsable = bool (*)(unsigned character, unsigned vehicle);

// Ghosts the list of each retail course id would hold (0 = TimeAttackBackPage's
// 0xC1D "There are no ghosts for this course." popup).
std::array<std::uint8_t, 32> ghostCounts(const SaveStore&, GhostUsable);
// The next ghostCounts()/GhostList::build() reads the SD folder again: on
// entering Time Trials, on licence select and after a ghost save (done by commit()).
void invalidateGhosts();

// GhostList_init + fn_1_D1F20 + compareGhostEntries for the current licence.
// Built on the main thread when the ghost page opens; entries stay unchanged
// until the next build().
class GhostList {
public:
    static constexpr unsigned Capacity = 38;
    void build(const SaveStore&, unsigned course, GhostUsable);
    unsigned count() const { return count_; }
    // GhostList_getFile: nullptr out of range.
    const GhostEntry* entry(unsigned i) const { return i < count_ ? &entries_[i] : nullptr; }
    bool anyNew() const;                   // fn_1_D21A0
private:
    std::array<GhostEntry, Capacity> entries_{};
    unsigned count_ = 0;
};
GhostList& ghostList();

// The ghost raced (player 1) or watched (player 0).
class TimeTrialGhost {
public:
    static constexpr const char* Folder = "sdmc:/3ds/mkw-3ds/ghosts";   // default ghost folder (QA trace paths)
    // Reads and checks the file (CRC-32, retail header ranges) and decodes its
    // inputs (staff ghosts are Yaz1-compressed; Kinoko decompresses them too).
    // False, and nothing loaded, for an invalid ref or file: race solo.
    bool load(const GhostRef&, GhostUsable);
    void clear() { file_.clear(); frames_.clear(); ref_ = {}; }
    bool ready() const { return !file_.empty(); }
    const GhostRef& ref() const { return ref_; }
    // The current licence's own personal-best ghost: no YOU WIN / YOU LOSE
    // (RacePage_beforeCalc: GlobalContext +0x3C4 == 1 and +0x3CC == the licence).
    bool own(const SaveStore&) const;
    // The RKG for RaceConfig::setGhost (at least RkgSize bytes).
    const std::uint8_t* rkg() const { return file_.data(); }
    // Finish, lap splits, driver and Mii name of the loaded ghost.
    const GhostHeader& header() const { return header_; }
    // The ghost's item button on its input frame n (0: the first frame after
    // the countdown starts), read ahead of Kinoko's ghost pad.
    bool item(unsigned frame) const { return frame < frames_.size() && (frames_[frame].buttons & 4); }
    // The active licence (0-3), as SaveStore::select (Release 1).
    static void setLicense(unsigned slot);
private:
    std::vector<std::uint8_t> file_;
    std::vector<GhostFrame> frames_;
    GhostHeader header_;
    GhostRef ref_;
};

// One finished run, as the race has it on the FINISH frame.
struct TtRunInput {
    unsigned course = 0;                   // retail course id
    RkgTime finish{};
    std::array<RkgTime, 3> laps{};
    std::uint8_t character = 0, vehicle = 0;   // retail ids
    bool automaticDrift = false;
    const GhostRecorder* inputs = nullptr; // the run's inputs; null or full(): no ghost can be saved
};
// What retail decides for a run. finish() fills the first block, commit() the
// second (committed = true). Message ids are Race.bmg.
struct TtRunResult {
    // --- finish(): RacePage_beforeCalc, nothing written ---
    bool valid = false;                    // a run was finished
    int rank = -1;                         // License_getLeaderboardSlot before insertion: 0..4, -1 none
    bool newRecord = false;                // rank 0: NewRecord 0x4BB, total flashes, UI sound 0xDD
    std::uint16_t finishMessage = 0x4B5;   // 0x4B5 FINISH!, 0x4B6 YOU WIN!, 0x4B7 YOU LOSE
    std::uint8_t finishType = 4;           // fn_1_27D10C goal type: 0 1st/win, 1 good (top 5), 2 bad; 4 not set
    TtRunInput run{};                      // the times the splits page shows (inputs pointer cleared)
    // --- commit(): splits page activation (fn_1_34577C) ---
    bool committed = false;
    int bestLapIndex = -1;                 // 1..3: the lap that set a new best lap (GlobalContext +0x3D4), -1 none
    bool ghostSaved = false;               // GhostMessage 0x45B {licence name}; false: 0x45C
    bool expertAppeared = false;           // top-times board GhostMessage 0x461
};
// Top-times board (page 0x2E, fn_1_34D3D8): positions Race.bmg 0x515..0x519, then 0x4BD.
struct TtBoardRow {
    bool valid = false;                    // false: time 0x579 "--:--.---", no character icon
    RkgTime time{};                        // 0x578
    std::uint8_t character = 0, vehicle = 0;   // icon; player_name = the vehicle's name (fn_1_32312C)
    std::uint8_t controller = PortControllerType;   // handle_text Common.bmg 0x25F2 iff 0
    bool highlight = false;                // the run's rank / a new best lap
};
struct TtBoard { std::array<TtBoardRow, 5> top{}; TtBoardRow bestLap{}; };

class TimeTrialSession {
public:
    // Race start, every attempt (Restart and Retry too): retail's section-load
    // snapshot of the expert state and the stored best lap (fn_1_34D1B0).
    void begin(const SaveStore&, unsigned course, const GhostRef& raced);
    // FINISH frame (not for Watch the Replay, View Replay or QA): the outcome and
    // the prospective top-5 place. Writes nothing; keeps a copy of the run's RKG.
    const TtRunResult& finish(const SaveStore&, const TtRunInput&, const TimeTrialGhost& raced);
    // Splits page opens: writes the top 5 and best lap, saves the personal-best
    // ghost by the retail rule (rank 0, finish under 6:00, inputs fit), sets the
    // save's ghost bits and marks it dirty. Once per finish(); later calls return
    // the same result.
    const TtRunResult& commit(SaveStore&);
    const TtRunResult& result() const { return result_; }
    // The board after commit(), with the highlights.
    TtBoard board(const SaveStore&) const;
    // End menu Retry: the new personal-best ghost when this run saved one and was
    // solo or against the licence's own ghost, otherwise the ghost raced.
    GhostRef retryGhost(const SaveStore&) const;
    // The run as an uncompressed RKG (RkgSize bytes; empty when its inputs did
    // not fit): View Replay of the run just driven.
    const std::vector<std::uint8_t>& runRkg() const { return runRkg_; }
private:
    TtRunResult result_{};
    GhostRef raced_{}, savedGhost_{};
    std::vector<std::uint8_t> runRkg_;
    unsigned course_ = 0xFF;
    bool expertBefore_ = false;
    TimeRecord bestLapBefore_{};
};
TimeTrialSession& timeTrialSession();

// Boot, right after SaveStore::boot: sets each occupied licence's PB-ghost bit
// for its own-path file when that file's time equals the licence's rank-1
// record (v0.7.0 / Release 1 ghosts had no bit). Only adds bits, opens the
// files read-only; returns how many bits it set (the save is then dirty).
unsigned claimLegacyPbGhosts(SaveStore&);
}
