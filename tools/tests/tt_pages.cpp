// Host tests: Release 2 Time Trial pages (findings/r2_pages_plan.md).
//  - RaceResultsFlow's Time Trial phases (splits 0x2D, top times 0x2E, end menu 0x21),
//  - RaceReplayPause (pages 0x39, 0x1F, 0x2C),
//  - FlowDrawer's Time Trial / pause batches,
//  - MenuState's ghost page and the Time Trial end menu, and the ghost page's composition.
// Run tools/tests/run_tt_pages_tests.sh (MSYS2 g++).
#include <mkw/race_results.hpp>
#include <mkw/race_flow_draw.hpp>
#include <mkw/race_flow_layout.hpp>
#include <mkw/menu_ui.hpp>
#include <mkw/menu_assets.hpp>
#include <mkw/menu_index.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace mkw;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static uint32_t run(RaceResultsFlow& f, unsigned frames, RaceFlowInput in = {}) {
    uint32_t all = 0;
    for (unsigned i = 0; i < frames; ++i) all |= f.step(in);
    return all;
}
static unsigned framesUntil(RaceResultsFlow& f, RaceFlowPhase p, unsigned limit = 2000) {
    for (unsigned i = 1; i <= limit; ++i) { f.step({}); if (f.phase() == p) return i; }
    return 0;
}

static void testFlow() {
    RaceResultsFlow f;
    f.finishTimeTrial();
    CHECK(f.timeTrial() && f.phase() == RaceFlowPhase::Finished);
    // FINISH 70 + hold 121, then the HUD exit (20): the splits page opens with EventFill.
    uint32_t e = run(f, RaceResultsFlow::FinishCountFrames + RaceResultsFlow::FinishHoldFrames);
    CHECK(f.phase() == RaceFlowPhase::HudExit && (e & RaceResultsFlow::EventHudExit));
    e = run(f, RaceResultsFlow::HudExitFrames);
    CHECK(f.phase() == RaceFlowPhase::SplitsIn);
    CHECK((e & RaceResultsFlow::EventFill) && (e & RaceResultsFlow::EventSplitsShown));
    CHECK(!(e & RaceResultsFlow::EventTotalsShown));
    CHECK(f.splitsVisible() && !f.boardVisible());
    // In-animation: 10 frames + the largest delay (Lap3 starts at 4); input waits for it.
    run(f, 3, {true, false});
    CHECK(f.phase() == RaceFlowPhase::SplitsIn);
    CHECK(framesUntil(f, RaceFlowPhase::Splits) == RaceResultsFlow::SplitsMaxDelay + RaceResultsFlow::SlideFrames - 3);
    // The total slides by CtrlRaceTime type 4: at rest 0.525 * 832 left.
    CHECK(std::fabs(f.totalSlideOffset() + 436.8f) < .01f);
    CHECK(std::fabs(RaceResultsFlow::totalSlideFraction(-1.f) - .175f) < 1e-4f);
    CHECK(std::fabs(RaceResultsFlow::totalSlideFraction(1.f) - 1.5f) < 1e-4f);
    CHECK(std::fabs(f.slideOffset(4)) < 1e-4f);
    // Timeout: 600 page frames from the page's start (afterCalc fn_1_345728).
    RaceResultsFlow g = f;
    const unsigned left = RaceResultsFlow::SplitsTimeout - f.pageFrame();
    run(g, left - 1);
    CHECK(g.phase() == RaceFlowPhase::Splits);
    run(g, 1);
    CHECK(g.phase() == RaceFlowPhase::SplitsOut);
    // A/B/START leave at once.
    f.step({true, false});
    CHECK(f.phase() == RaceFlowPhase::SplitsOut);
    e = 0;
    for (unsigned i = 0; i < 14; ++i) e |= f.step({});
    CHECK(f.phase() == RaceFlowPhase::BoardIn && (e & RaceResultsFlow::EventBoardShown));
    CHECK(f.timeTrialBoardVisible());
    // Board rows: SE_RSLT_IN on page frames 1, 6, 11 ... 26 (ResultTA delays 0..25).
    unsigned starts = 0;
    for (unsigned i = 0; i < 35 && f.phase() == RaceFlowPhase::BoardIn; ++i) {
        bool entering = false;
        const uint32_t bits = f.rowSlideStarts(entering);
        if (bits) { CHECK(entering); CHECK(bits == 1u << ((f.pageFrame() - 1) / 5)); ++starts; }
        f.step({});
    }
    CHECK(starts == 6);
    CHECK(f.phase() == RaceFlowPhase::Board);
    f.step({true, false});
    CHECK(f.phase() == RaceFlowPhase::BoardOut);
    e = run(f, 35);
    CHECK(f.phase() == RaceFlowPhase::MenuIn && (e & RaceResultsFlow::EventMenuShown));
    CHECK(f.buttonCount() == 6 && f.cursor() == 0);
    CHECK(framesUntil(f, RaceFlowPhase::Menu) == RaceResultsFlow::TTMenuMaxDelay + RaceResultsFlow::SlideFrames);
    // Check Rankings (slot 4): the notice, no choice; moving clears it.
    f.setCursor(4);
    e = f.step({false, true});
    CHECK((e & RaceResultsFlow::EventUnavailable) && f.notice() && f.phase() == RaceFlowPhase::Menu);
    f.setCursor(3);
    CHECK(!f.notice());
    // View Replay: OK hold 31, then the fade.
    e = f.step({false, true});
    CHECK((e & RaceResultsFlow::EventOptionChosen) && f.chosenButton() == FlowButton::ViewReplay);
    e = run(f, RaceResultsFlow::ChooseFrames);
    CHECK(f.phase() == RaceFlowPhase::Leaving && (e & RaceResultsFlow::EventLeaveStart));
    e = run(f, RaceResultsFlow::LeaveFrames);
    CHECK(f.phase() == RaceFlowPhase::Done && (e & RaceResultsFlow::EventLeave));
    // Screen order of page 0x21.
    CHECK(RaceResultsFlow::TTMenu[0] == FlowButton::Retry && RaceResultsFlow::TTMenu[5] == FlowButton::Quit);
    // Quit Replay in section 0x2F: page 0x21 over the replay, EventMenuShown on the next step.
    RaceResultsFlow r;
    r.openMenu();
    CHECK(r.phase() == RaceFlowPhase::MenuIn && r.timeTrial());
    e = r.step({});
    CHECK(e & RaceResultsFlow::EventMenuShown);
    // GP/VS are unchanged: the board opens after the HUD exit.
    RaceResultsFlow vs;
    vs.finish();
    e = run(vs, RaceResultsFlow::FinishCountFrames + RaceResultsFlow::FinishHoldFrames + RaceResultsFlow::HudExitFrames);
    CHECK(vs.phase() == RaceFlowPhase::UpdateIn && (e & RaceResultsFlow::EventResultsShown) && !vs.timeTrial());
    CHECK(vs.buttonCount() == 2);
}

static void testPause() {
    RaceReplayPause p;
    CHECK(!p.active());
    p.open(FlowReplay::Run);
    CHECK(p.page() == 0x39 && p.buttonCount() == 3 && p.button(0) == FlowButton::ContinueReplay && p.button(2) == FlowButton::QuitReplay);
    for (unsigned i = 0; i < 13; ++i) CHECK(p.step({}) == FlowButton::None);
    CHECK(p.accepting());
    p.step({true, false, false});               // up wraps to Quit Replay
    CHECK(p.cursor() == 2);
    p.step({false, false, true});
    CHECK(p.phase() == RaceReplayPause::Phase::Chosen);
    FlowButton b = FlowButton::None;
    for (unsigned i = 0; i < 31 && b == FlowButton::None; ++i) b = p.step({});
    CHECK(b == FlowButton::None && p.phase() == RaceReplayPause::Phase::Out);
    for (unsigned i = 0; i < 13 && b == FlowButton::None; ++i) b = p.step({});
    CHECK(b == FlowButton::QuitReplay && !p.active());
    // Ghost replay: Continue Replay, Restart Replay, Start Race, Quit Replay; Quit pushes 0x2C.
    p.open(FlowReplay::Ghost);
    CHECK(p.page() == 0x1F && p.buttonCount() == 4 && p.button(2) == FlowButton::WatchRaceGhost);
    for (unsigned i = 0; i < 15; ++i) p.step({});
    CHECK(p.accepting());
    p.step({false, true, false}); p.step({false, true, false}); p.step({false, true, false});
    CHECK(p.cursor() == 3);
    p.step({false, false, true});
    for (unsigned i = 0; i < 31 + 15; ++i) CHECK(p.step({}) == FlowButton::None);
    CHECK(p.page() == 0x2C && p.phase() == RaceReplayPause::Phase::In && p.button(1) == FlowButton::ConfirmQuit);
    for (unsigned i = 0; i < 14; ++i) p.step({});
    CHECK(p.accepting() && p.cursor() == 0);
    p.step({false, true, false});
    p.step({false, false, true});
    b = FlowButton::None;
    for (unsigned i = 0; i < 31 && b == FlowButton::None; ++i) b = p.step({});
    CHECK(b == FlowButton::ConfirmQuit && p.phase() == RaceReplayPause::Phase::Held && p.active());
    p.reset();
    CHECK(!p.active());
    // Continue Replay returns at the end of the OK hold, then the page slides out.
    p.open(FlowReplay::Ghost);
    for (unsigned i = 0; i < 15; ++i) p.step({});
    p.step({false, false, true});
    b = FlowButton::None;
    for (unsigned i = 0; i < 31 && b == FlowButton::None; ++i) b = p.step({});
    CHECK(b == FlowButton::WatchContinue && p.phase() == RaceReplayPause::Phase::Out);
    for (unsigned i = 0; i < 15; ++i) p.step({});
    CHECK(!p.active());
}

struct Sink { std::vector<FlowBatch> batches; unsigned quads = 0; };
static void sink(const FlowBatch& b, void* c) { auto& s = *static_cast<Sink*>(c); s.batches.push_back(b); s.quads += b.count; }
static unsigned quadsWith(const Sink& s, int texture) { unsigned n = 0; for (auto& b : s.batches) if (b.texture == texture) n += b.count; return n; }

static void testDraw() {
    FlowTimeTrialView v;
    v.total = {1, 5, 7, true};
    v.laps = {FlowTime{0, 22, 1, true}, FlowTime{0, 21, 500, true}, FlowTime{0, 21, 506, true}};
    v.newRecord = true; v.bestLap = 2; v.ghostSaved = true;
    std::snprintf(v.name, sizeof v.name, "Toad");
    v.top[0] = {{1, 5, 7, true}, 0, 2, true, true};
    v.bestLapRow = {{0, 21, 500, true}, 0, 2, false, true};
    RaceResultsFlow f;
    f.finishTimeTrial();
    FlowDrawer d;
    for (unsigned i = 0; i < 70 + 121 + 20; ++i) { if (f.step({}) & RaceResultsFlow::EventFill) f.fillTimeTrial(v); d.step(f); }
    for (unsigned i = 0; i < 20; ++i) { f.step({}); d.step(f); }
    CHECK(f.phase() == RaceFlowPhase::Splits);
    Sink s;
    d.draw(f, sink, &s);
    const int digits = FlowDrawer::TimeTrialTextureBase + FlowTTDigitsTexture;
    // 4 time controls x (7 digits + 2 colons + 1 label).
    CHECK(quadsWith(s, digits) == 40);
    CHECK(quadsWith(s, FlowTTTextFont.texture) > 20);     // ghost message with the name
    CHECK(quadsWith(s, FlowTTRecordFont.texture) > 0);    // NEW RECORD
    f.step({true, false});
    for (unsigned i = 0; i < 14 + 36; ++i) { f.step({}); d.step(f); }
    CHECK(f.phase() == RaceFlowPhase::Board);
    Sink b;
    d.draw(f, sink, &b);
    CHECK(quadsWith(b, 3) == 4);                          // two valid rows x icon + shadow
    CHECK(quadsWith(b, FlowTTWheelFont.texture) > 0);     // the wheel glyph of row 1
    CHECK(quadsWith(b, digits) == 0);
    // A pause page draws its plates and captions.
    RaceReplayPause p;
    p.open(FlowReplay::Ghost);
    for (unsigned i = 0; i < 20; ++i) { p.step({}); d.stepPause(p); }
    Sink ps;
    d.drawPause(p, sink, &ps);
    CHECK(quadsWith(ps, FlowTTTextFont.texture) > 30);
}

static void testMenu() {
    UiGhostList list;
    list.count = 3; list.course = 8;
    for (unsigned i = 0; i < 3; ++i) { list.entries[i].course = 8; list.entries[i].min = 1; list.entries[i].sec = uint8_t(10 + i); list.entries[i].character = 0; list.entries[i].vehicle = 1; }
    list.entries[1].nintendo = true; list.entries[2].country = 49; list.entries[2].wheel = true;
    std::snprintf(list.entries[0].name, sizeof list.entries[0].name, "Ann");
    MenuState m;
    m.selection.mode = UiMode::TimeTrials;
    m.selection.course = 0;
    m.ghostCounts[0] = 3;
    m.ghosts = &list;
    CHECK(m.ghostPage() == UiPage::Ghost);
    m.enter(UiPage::Ghost);
    CHECK(m.cursor == 0 && m.ghostIndex == 0 && !m.ghostSliding());
    UiInput right; right.right = true;
    UiInput left; left.left = true;
    m.input(right);
    CHECK(m.ghostIndex == 1 && m.ghostSliding() && m.ghostSlideFrom == 0 && m.cursor == 0);
    m.input(right);                                  // ignored while the sheets slide
    CHECK(m.ghostIndex == 1);
    m.advance(MenuState::GhostSlideFrames);
    CHECK(!m.ghostSliding());
    m.input(left); m.advance(11); m.input(left);
    CHECK(m.ghostIndex == 2);                        // 1 -> 0 -> 2 (wraps)
    m.advance(11);
    UiInput down; down.down = true;
    m.input(down);
    CHECK(m.cursor == 1);
    // The ghost page composes the sheet's fields.
    auto quads = composeMenu(m, {});
    const unsigned atlas = uiFindSpriteKey("glyph_atlas"), handle = uiFindSpriteKey("ghost_handle"), flag = uiFindSpriteKey("flag_049");
    unsigned glyphs = 0, handles = 0, flags = 0;
    for (const auto& q : quads) { glyphs += q.sprite == atlas; handles += q.sprite == handle; flags += q.sprite == flag; }
    CHECK(glyphs > 10);
    CHECK(handle < std::size(UiSprites) && handles == 1);
    CHECK(flag < std::size(UiSprites) && flags == 1);
    UiInput ok; ok.accept = true;
    m.input(ok);
    CHECK(m.page == UiPage::Confirm && m.selection.ghostChoice == 1 && m.selection.ghostIndex == 2);
    // One ghost: no sheet change.
    list.count = 1; m.ghostCounts[0] = 1;
    m.enter(UiPage::Ghost);
    m.input(right);
    CHECK(m.ghostIndex == 0 && !m.ghostSliding());
    // Page 0x21 (UiPage::Results in Time Trials): six buttons in screen order.
    m.enter(UiPage::Results);
    CHECK(m.count() == 6);
    m.cursor = 0; CHECK(m.input(ok) == UiAction::RetryRace);
    m.enter(UiPage::Results); m.cursor = 3; CHECK(m.input(ok) == UiAction::ViewReplay);
    m.enter(UiPage::Results); m.cursor = 1; m.input(ok); CHECK(m.page == UiPage::Cup);
    m.enter(UiPage::Results); m.cursor = 2; m.input(ok); CHECK(m.page == UiPage::Character);
    m.enter(UiPage::Results); m.cursor = 4; m.input(ok); CHECK(m.page == UiPage::Results && m.unavailable);
    m.enter(UiPage::Results); m.cursor = 5; m.input(ok); CHECK(m.page == UiPage::MainMenu);
    m.selection.mode = UiMode::VS;
    m.enter(UiPage::Results);
    CHECK(m.count() == 2);
}

int main() {
    testFlow();
    testPause();
    testDraw();
    testMenu();
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("tt_pages: all passed\n");
    return 0;
}
