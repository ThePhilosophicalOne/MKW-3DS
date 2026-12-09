#pragma once
// Time Trial replays and the race-side Time Trial HUD rules (Release 2).
// Retail references, PAL addresses and every 3DS difference: findings/r2_race_plan.md.
//   View Replay (section 0x2F)   RaceMenuPage_onButtonFront 0x8085A0F4 case 4, Scenario::
//                                postInitControllers 0x8052ED28 (the Local racer's pad plays
//                                back its GhostWriter stream), RacePage_afterCalc 0x808574B8
//   Watch the Replay (0x34)      GhostManagerPage_setupGhostReplay 0x805E1D5C,
//                                RacePage_beforeCalc 0x80856CEC (restart after 120 frames)
//   lap time display             CtrlRaceTime_calcSelf 0x807F7EC0
//   ghost time difference        CtrlRaceGhostDiffTime_calcSelf 0x807EE548
//   in-race ghost message        RacePage_initControls 0x80857CC0 (bit 0x1000) + afterCalc
// Pure state (no Kinoko, no rendering): main.cpp feeds it, tools/tests/race_replay.cpp tests it.
#include <mkw/ghost_file.hpp>
#include <array>
#include <cstdint>
#include <vector>

namespace mkw {
// The replay a race stands for: View Replay of the run just driven (section 0x2F; player 0
// stays a Local racer whose pad plays the run back) or Watch the Replay of a saved ghost
// (section 0x34; player 0 is a Ghost-type racer).
enum class ReplayKind : uint8_t { None, Run, Ghost };

// The run's inputs as the race's GhostWriter records them (GhostWriter_writeFrame 0x80524E74:
// face buttons, stick and trick streams of (value, length) tuples), then played back frame by
// frame as KPadGhostButtonsStream reads them. Recording stops like the writer's state 3: once
// the tuples and the 6-byte stream header reach 0x276C bytes.
class ReplayInputs {
public:
    static constexpr unsigned WriterBytes = 0x276C; // GhostWriter limit; getStreamSize divisor 10092.0 (0x8088FCF0)
    void reset();                         // empty, recording
    void push(const GhostFrame& frame);   // ignored once full()
    bool full() const { return full_; }
    unsigned frames() const { return frames_; }
    bool empty() const { return frames_ == 0; }
    // Playback (the recording is closed): rewind() to frame 0, then one next() per input
    // frame. Past the end next() returns neutral input (no buttons, centred stick).
    void rewind();
    GhostFrame next();
    // KPadGhostController::getStreamSize (0x80520A60): the tuple bytes read so far over the
    // 10092-byte buffer. RacePage +0x7C ends a replay once it passes 0.95.
    float consumed() const;
private:
    struct Stream {
        std::vector<uint16_t> tuples;
        uint8_t value = 0;
        uint16_t length = 0;
        unsigned read = 0;    // tuples started by playback
        uint16_t left = 0;    // frames left in the current tuple
        uint8_t current = 0;  // its value
    };
    unsigned bytes() const;
    void close();
    std::array<Stream, 3> streams_{};
    unsigned frames_ = 0;
    bool full_ = false, playing_ = false;
};

// When a replay restarts itself (the section re-initialised).
//  Run (0x2F, RaceConfig +0xB74 == 1), RacePage_afterCalc: once the race is over (+0x78: page
//   state 4 and RaceManager stage >= 4) or the stream is nearly used up (+0x7C: stage >= 2 and
//   consumed > 0.95), and no section change is pending: with a goal fanfare playing
//   (fn_1_1E9374 0x806F9728: its seconds left + 1.45) after 60 x that many frames, i.e. 1.45 s
//   (87 frames) after the fanfare ends; without one only on +0x7C, at once.
//  Ghost (0x34), RacePage_beforeCalc: when the watched ghost has finished, the HUD page closes
//   (afterCalc startReplace) and the section re-initialises after 120 frames (0x808AEC4C).
struct ReplayEndInput {
    bool pageActive = true;   // no pause or end page over the replay HUD (page state 4)
    bool raceOver = false;    // Run: Kinoko stage >= FinishGlobal; Ghost: player 0 finished
    unsigned stage = 0;       // Kinoko RaceManager stage (0 intro .. 4 all finished)
    bool fanfare = false;     // a goal fanfare is playing (fn_1_1E9374 does not return -1)
    float consumed = 0.f;     // ReplayInputs::consumed() (Run)
};
class ReplayLoop {
public:
    static constexpr unsigned GhostRestartFrames = 120;
    static constexpr unsigned FanfareTailFrames = unsigned(60.f * 1.45f);   // 0x808AEC58 x (fn_1_1E9374 + 1.45)
    static constexpr float StreamEnd = 0.95f;       // 0x808AEC50
    void reset(ReplayKind kind) { kind_ = kind; delay_ = -1; hud_ = false; waiting_ = false; }
    // One 60 Hz step; true on the frame the replay restarts.
    bool step(const ReplayEndInput& in);
    bool hudHidden() const { return hud_; }
    int pending() const { return delay_; }          // frames until the restart, -1 none
private:
    ReplayKind kind_ = ReplayKind::None;
    int delay_ = -1;
    bool hud_ = false, waiting_ = false;   // waiting_: scheduled, the fanfare still plays
};
// RacePage +0x7C (fn_1_346F78 0x8085732C): a View Replay whose stream is nearly used up.
inline bool replayStreamEnded(ReplayKind kind, unsigned stage, float consumed) {
    return kind == ReplayKind::Run && stage >= 2 && consumed > ReplayLoop::StreamEnd;
}
// RacePage_onPause (0x808569BC) in a replay: any stage before 4 (the countdown too), not once
// the stream has ended. The race pause (stage 2 only) is the menus' own rule.
inline bool canPauseReplay(ReplayKind kind, unsigned stage, float consumed) {
    return kind != ReplayKind::None && stage < 4 && !replayStreamEnded(kind, stage, consumed);
}

// The replay camera (CameraThing_ct 0x805A1D10, RaceCamera Update 0x805A21D0): View Replay
// counts as live view (isLiveView 0x80531FC8, camera mode 1), so the TV cameras (KMP AREA
// cameras, flag 4) run from the first frame; Watch the Replay is isTimeAttackReplay (player 0
// a ghost: +0x340 = ~0), so the chase camera comes first. A new press of UI bit 0x100 (Classic
// X, ZR or -, calcClassic 0x8051F410; the 3DS X, ZR or SELECT) switches.
struct ReplayCamera {
    bool tv = false;
    void reset(ReplayKind kind) { tv = kind == ReplayKind::Run; }
    void press() { tv = !tv; }
};

// CtrlRaceTime's lap display (calcSelf 0x807F7EC0): when the player's max lap rises before the
// finish, the split of the lap just completed is shown with the eAFColor 'best' animation
// (game_image_number_best_lap.brlan, fn_1_2E84C4 0x807F8878); the hold counter runs 0..0xB3,
// then the colour goes back to 'normal' (fn_1_2E848C) for one more frame and the running time
// returns. After the finish the finish time is shown, frozen.
class LapTimeHold {
public:
    static constexpr unsigned HoldFrames = 0xB4;
    void reset(unsigned maxLap) { *this = LapTimeHold{}; maxLap_ = maxLap; }
    // One 60 Hz step. split: RaceinfoPlayer_getLapSplit(lap) for a lap 1..3 (asked only on the
    // frame the max lap rises).
    template <class Split> void step(unsigned maxLap, bool finished, Split&& split) {
        if (state_ == State::Hold) {
            ++colorFrame_;
            if (counter_++ < HoldFrames) return;
            state_ = State::Normal; best_ = false; return;   // still the lap time, colour 'normal'
        }
        state_ = State::Running;
        if (finished || maxLap == maxLap_) return;
        state_ = State::Hold; counter_ = 0; colorFrame_ = 0; best_ = true;
        shown_ = split(maxLap_);
        maxLap_ = maxLap;
    }
    bool holding() const { return state_ != State::Running; }
    RkgTime shown() const { return shown_; }   // the held lap time
    bool best() const { return best_; }        // the 'best' colour animation runs
    unsigned colorFrame() const { return colorFrame_; }
private:
    enum class State : uint8_t { Running, Hold, Normal };
    State state_ = State::Running;
    unsigned maxLap_ = 1, counter_ = 0, colorFrame_ = 0;
    bool best_ = false;
    RkgTime shown_{};
};

// CtrlRaceGhostDiffTime (TextTime.brctr "TimeDiffGhost", screen centre): racing a ghost
// (RaceConfig +0x128 == 3), each time the player's max lap rises (every lap end and the
// finish) the cumulative time is compared with the ghost's cumulative RKG lap splits.
// Ahead (strictly less): good_score and Common.bmg 0x25B3 "−MM'SS"mmm" (ghost − player);
// behind or tied: bad_score and 0x25B4 "+MM'SS"mmm" (player − ghost). Both animations run
// 100 frames and end hidden. Time add 0x807EE7C0 / subtract 0x807EE860, text fn_1_350530.
class GhostDiffTime {
public:
    enum class Look : uint8_t { Invisible, Ahead /*good_score*/, Behind /*bad_score*/ };
    static constexpr unsigned Frames = 100;
    // Picture-font codes (Common.bmg 0x2580..0x258B, 0x25B3/0x25B4; glyphs of kart_kanji_font).
    static constexpr char16_t Digit0 = 0x2460, MinuteMark = 0x246A, SecondMark = 0x246B, Minus = 0x246D, Plus = 0x246E;
    void reset(bool active, const std::array<RkgTime, 5>& ghostLaps, unsigned ghostLapCount, unsigned maxLap);
    template <class Split> void step(unsigned maxLap, Split&& split) {
        if (look_ != Look::Invisible && frame_ < Frames) ++frame_;
        if (!active_ || maxLap == maxLap_) return;
        lapDone(maxLap_, split(maxLap_));
        maxLap_ = maxLap;
    }
    // A completed lap (1-based) and the player's split for it.
    void lapDone(unsigned lap, RkgTime playerSplit);
    Look look() const { return look_; }
    unsigned frame() const { return frame_; }   // animation frame 0..100
    RkgTime shown() const { return shown_; }
    // The sign glyph, then MM ' SS " mmm (10 picture-font codes).
    std::array<char16_t, 10> text() const;
    // Retail System::Time helpers (exposed for the tests).
    static RkgTime add(RkgTime a, RkgTime b);
    static RkgTime sub(RkgTime a, RkgTime b);
private:
    bool active_ = false;
    std::array<RkgTime, 5> ghostLaps_{};
    unsigned ghostLapCount_ = 0, maxLap_ = 1, frame_ = 0;
    RkgTime ghostTotal_{}, playerTotal_{}, shown_{};
    Look look_ = Look::Invisible;
};

// GhostMessage on the Time Trial race page ("Unable to create a ghost.", Race.bmg 0x45F),
// RacePage_afterCalc 0x808574B8: hidden while the GhostWriter is recording (state != 3) and
// the race timer is under 6 minutes; once shown it stays for the rest of the race page.
inline bool ghostMessageShown(bool shownBefore, bool writerFull, unsigned timerMinutes) {
    return shownBefore || writerFull || (timerMinutes < 100 ? timerMinutes : 99u) >= 6;
}
}
