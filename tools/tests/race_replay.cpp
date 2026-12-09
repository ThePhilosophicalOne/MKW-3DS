// Host tests for the Time Trial replay and race-HUD rules (src/race_replay.cpp).
// Run: C:\msys64\usr\bin\bash.exe -lc "sh tools/tests/run_race_replay_tests.sh"
#include <mkw/race_replay.hpp>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace mkw;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static bool same(const GhostFrame& a, const GhostFrame& b) {
    return a.buttons == b.buttons && a.stickX == b.stickX && a.stickY == b.stickY && a.trick == b.trick;
}

static void inputs() {
    std::mt19937 rng(7);
    for (unsigned run = 0; run < 20; ++run) {
        ReplayInputs r;
        r.reset();
        std::vector<GhostFrame> frames;
        GhostFrame f{};
        const unsigned count = 2000 + rng() % 20000;
        for (unsigned i = 0; i < count && !r.full(); ++i) {
            // Inputs hold for a while, as a driver's do; long holds cross the 255 / 4095 limits.
            if (rng() % 9 == 0) f.buttons = uint8_t(rng() % 16);
            if (rng() % 5 == 0) { f.stickX = uint8_t(rng() % 15); f.stickY = uint8_t(rng() % 15); }
            if (rng() % 40 == 0) f.trick = uint8_t(rng() % 5);
            if (run == 0 && i < 5000) f = {1, 7, 7, 0};
            frames.push_back(f);
            r.push(f);
        }
        CHECK(r.frames() == frames.size());
        r.rewind();
        CHECK(r.consumed() == 0.f);
        bool ok = true;
        for (const auto& g : frames) ok &= same(r.next(), g);
        CHECK(ok);
        // Past the end: neutral input.
        CHECK(same(r.next(), GhostFrame{0, 7, 7, 0}));
        // getStreamSize: every tuple read once, 2 bytes each, over 10092.
        CHECK(r.consumed() > 0.f && r.consumed() <= 1.f);
        // A second pass gives the same frames.
        r.rewind();
        ok = true;
        for (const auto& g : frames) ok &= same(r.next(), g);
        CHECK(ok);
    }
    // The writer stops once the tuples reach 0x276C - 6 bytes; the recorded part replays.
    ReplayInputs r;
    r.reset();
    unsigned pushed = 0;
    for (unsigned i = 0; i < 100000 && !r.full(); ++i, ++pushed)
        r.push({uint8_t(i & 1), uint8_t(i % 15), uint8_t(i % 3), uint8_t(i % 5)});
    CHECK(r.full());
    CHECK(r.frames() == pushed);
    const unsigned before = r.frames();
    r.push({1, 7, 7, 0});
    CHECK(r.frames() == before);
    r.rewind();
    for (unsigned i = 0; i < before; ++i) r.next();
    CHECK(r.consumed() > ReplayLoop::StreamEnd);
    CHECK(r.consumed() <= 1.f);
}

static void loop() {
    // View Replay with a goal fanfare: 60 x (seconds left + 1.45) frames after the race is over.
    ReplayLoop l;
    l.reset(ReplayKind::Run);
    ReplayEndInput in;
    in.stage = 3;
    CHECK(!l.step(in));
    in.stage = 4;
    in.raceOver = true;
    in.fanfare = true;
    for (int i = 0; i < 300; ++i) CHECK(!l.step(in));   // the fanfare plays
    in.fanfare = false;
    CHECK(!l.step(in));
    CHECK(l.pending() == 87);
    int frames = 0;
    while (!l.step(in)) ++frames;
    CHECK(frames == 86);
    // A pause or end page over the HUD holds the loop (+0x78 needs page state 4).
    l.reset(ReplayKind::Run);
    in.pageActive = false;
    for (int i = 0; i < 500; ++i) CHECK(!l.step(in));
    CHECK(l.pending() < 0);
    // Without a fanfare only the stream end restarts, at once.
    in.pageActive = true;
    in.fanfare = false;
    l.reset(ReplayKind::Run);
    for (int i = 0; i < 500; ++i) CHECK(!l.step(in));
    in.consumed = 0.96f;
    CHECK(l.step(in));
    // The stream end also counts during the race (stage >= 2), not before it.
    l.reset(ReplayKind::Run);
    in = {};
    in.consumed = 0.99f;
    in.stage = 1;
    CHECK(!l.step(in));
    in.stage = 2;
    CHECK(l.step(in));
    // Watch the Replay: HUD gone at the ghost's finish, restart 120 frames later.
    l.reset(ReplayKind::Ghost);
    in = {};
    CHECK(!l.step(in));
    CHECK(!l.hudHidden());
    in.raceOver = true;
    CHECK(!l.step(in));
    CHECK(l.hudHidden());
    frames = 1;
    while (!l.step(in)) ++frames;
    CHECK(frames == 120);
    CHECK(!l.hudHidden());
    // A Time Trial race never loops.
    l.reset(ReplayKind::None);
    in.consumed = 1.f;
    in.stage = 4;
    CHECK(!l.step(in));
}

static void pauseAndCamera() {
    CHECK(!canPauseReplay(ReplayKind::None, 2, 0));
    CHECK(canPauseReplay(ReplayKind::Run, 1, 0));
    CHECK(canPauseReplay(ReplayKind::Run, 3, 0.5f));
    CHECK(!canPauseReplay(ReplayKind::Run, 4, 0));
    CHECK(!canPauseReplay(ReplayKind::Run, 2, 0.96f));
    CHECK(canPauseReplay(ReplayKind::Ghost, 2, 0.99f));   // +0x7C needs camera mode 1
    ReplayCamera c;
    c.reset(ReplayKind::Run);
    CHECK(c.tv);
    c.press();
    CHECK(!c.tv);
    c.reset(ReplayKind::Ghost);
    CHECK(!c.tv);
}

static void lapHold() {
    LapTimeHold h;
    h.reset(1);
    const RkgTime laps[4] = {{}, {0, 31, 250}, {0, 30, 1}, {0, 29, 999}};
    auto split = [&](unsigned lap) { return laps[lap]; };
    for (int i = 0; i < 10; ++i) h.step(1, false, split);
    CHECK(!h.holding());
    h.step(2, false, split);   // lap 1 done
    CHECK(h.holding() && h.best());
    CHECK(rkgMilliseconds(h.shown()) == 31250);
    unsigned best = 1, shown = 1;
    while (h.holding()) {
        h.step(2, false, split);
        if (h.holding()) { ++shown; best += h.best(); }
    }
    CHECK(best == 181);    // trigger frame + counter 0..0xB3
    CHECK(shown == 182);   // + the frame that sets the colour back to 'normal'
    // The finish frame shows the finish time, no lap hold.
    h.step(3, false, split);
    CHECK(rkgMilliseconds(h.shown()) == 30001);
    while (h.holding()) h.step(3, false, split);
    h.step(4, true, split);
    CHECK(!h.holding());
}

static void diff() {
    CHECK(rkgMilliseconds(GhostDiffTime::add({0, 59, 999}, {0, 0, 2})) == 60001);
    const RkgTime big = GhostDiffTime::add({999, 59, 999}, {0, 0, 1});
    CHECK(big.min == 999 && big.sec == 59 && big.ms == 999);
    const RkgTime neg = GhostDiffTime::sub({0, 1, 0}, {0, 2, 0});
    CHECK(neg.min == 0 && neg.sec == 0 && neg.ms == 0);
    CHECK(rkgMilliseconds(GhostDiffTime::sub({1, 0, 0}, {0, 59, 999})) == 1);

    GhostDiffTime d;
    std::array<RkgTime, 5> ghost{{{0, 30, 0}, {0, 30, 0}, {0, 30, 0}}};
    const RkgTime mine[4] = {{}, {0, 28, 766}, {0, 32, 0}, {0, 29, 234}};
    auto split = [&](unsigned lap) { return mine[lap]; };
    d.reset(true, ghost, 3, 1);
    d.step(1, split);
    CHECK(d.look() == GhostDiffTime::Look::Invisible);
    d.step(2, split);   // lap 1: 28.766 vs 30.000 -> ahead by 1.234
    CHECK(d.look() == GhostDiffTime::Look::Ahead);
    CHECK(rkgMilliseconds(d.shown()) == 1234);
    const auto t = d.text();
    const char16_t expect[10] = {GhostDiffTime::Minus, 0x2460, 0x2460, GhostDiffTime::MinuteMark, 0x2460, 0x2461,
                                 GhostDiffTime::SecondMark, 0x2462, 0x2463, 0x2464};
    bool ok = true;
    for (unsigned i = 0; i < 10; ++i) ok &= t[i] == expect[i];
    CHECK(ok);
    for (int i = 0; i < 150; ++i) d.step(2, split);
    CHECK(d.frame() == GhostDiffTime::Frames);
    d.step(3, split);   // 60.766 vs 60.000 -> behind by 0.766
    CHECK(d.look() == GhostDiffTime::Look::Behind && d.frame() == 0);
    CHECK(rkgMilliseconds(d.shown()) == 766);
    CHECK(d.text()[0] == GhostDiffTime::Plus);
    d.step(4, split);   // 90.000 vs 90.000: a tie is behind
    CHECK(d.look() == GhostDiffTime::Look::Behind);
    CHECK(rkgMilliseconds(d.shown()) == 0);
    // Not racing a ghost: nothing.
    d.reset(false, ghost, 3, 1);
    d.step(2, split);
    CHECK(d.look() == GhostDiffTime::Look::Invisible);
    // 100 minutes or more show 99'59"999.
    d.reset(true, {}, 0, 1);
    d.lapDone(1, {120, 0, 0});
    const auto c = d.text();
    CHECK(c[1] == 0x2469 && c[2] == 0x2469 && c[4] == 0x2465 && c[5] == 0x2469 && c[9] == 0x2469);
}

static void ghostMessage() {
    CHECK(!ghostMessageShown(false, false, 5));
    CHECK(ghostMessageShown(false, false, 6));
    CHECK(ghostMessageShown(false, true, 0));
    CHECK(ghostMessageShown(true, false, 0));
    CHECK(ghostMessageShown(false, false, 250));
}

int main() {
    inputs();
    loop();
    pauseAndCamera();
    lapHold();
    diff();
    ghostMessage();
    if (failures) { std::printf("race_replay: %d failure(s)\n", failures); return 1; }
    std::printf("race_replay: all passed\n");
    return 0;
}
