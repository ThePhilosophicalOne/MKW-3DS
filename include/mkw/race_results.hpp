#pragma once
#include <mkw/color_fader.hpp>
#include <algorithm>
#include <array>
#include <cstdint>

namespace mkw {
// Retail single-player VS race end, after the player crosses the line
// (docs/RACE_CAMERA_SOURCE.md, "Post-race timeline"):
//  Finished  RaceHUD shows FINISH (CtrlRaceCount FadeIn, 70 frames) and waits
//            until its counter passes 120 (AfterControlUpdate 0x80835A28).
//  HudExit   the RaceHUD page ends: CtrlRaceBase controls fly off (20 frames).
//  Update*   GPVSLeaderboardUpdate: rows slide in (ControlAnimator, BRCTR delays),
//            points count up, A/B/START or the 600-frame timeout leaves.
//  Total*    GPVSLeaderboardTotal: rows sorted by total points.
//  Menu*     VSRaceEnd: Next Race / Quit Game (final race: Next only).
//  Leaving   the OK hold is over: the race scene fades to black through the
//            scene's ColorFader (Page_changeSection 0x805DDBD0 ->
//            SectionManager_startChangeSection 0x80604C30; the section
//            changes on the fade's frame 22). The race keeps running.
// Time Trials (section 0x1F, Release 2, findings/r2_pages_plan.md) replace the boards with:
//  Splits*   TimeAttackSplitsPage 0x2D (ct PAL 0x808556E4): total and lap times, NEW RECORD,
//            GhostMessage; A/B/START (onFront 0x80855854) or the 600-frame timeout leaves.
//  Board*    TimeAttackLeaderboardPage 0x2E (ct 0x80625134): the licence's top 5 and best lap.
//  Menu*     AfterMenuTimeAttack page 0x21: six buttons (RaceMenuPage_onButtonFront 0x8085A0F4).
// Pure state: the caller supplies ticks, inputs and the result rows.
enum class RaceFlowPhase:uint8_t {Racing,Finished,HudExit,SplitsIn,Splits,SplitsOut,BoardIn,Board,BoardOut,
 UpdateIn,Update,UpdateOut,TotalIn,Total,TotalOut,MenuIn,Menu,Chosen,Leaving,Done};
// advance: A, B or START (Leaderboard handlers); accept: A on the end menu.
struct RaceFlowInput {bool advance=false,accept=false;};
// Retail RaceMenuPage button ids (the variant-name table PAL 0x808DA7A8, RaceMenuPage_onButtonFront
// 0x8085A0F4 cases). RACE's RaceButton (include/mkw/race_replay.hpp) uses the same numbers.
enum class FlowButton:uint8_t {Continue=0x0,Quit=0x1,Restart=0x2,Retry=0x3,ViewReplay=0x4,ChangeCourse=0x5,ChangeCharacter=0x6,
 Next=0x7,Ranking=0x8,ContinueReplay=0x9,RestartReplay=0xA,QuitReplay=0xB,WatchContinue=0xC,WatchQuit=0xD,WatchRaceGhost=0xE,
 WatchRestart=0xF,ConfirmContinue=0x17,ConfirmQuit=0x18,None=0xFF};
// System::Time as the Time Trial pages show it (valid false: no time).
struct FlowTime {uint16_t min=0;uint8_t sec=0;uint16_t ms=0;bool valid=false;bool operator==(const FlowTime&)const=default;};
// One top-times row (fn_1_34D3D8 PAL 0x8085D78C). valid false: time 0x579 "--:--.---" and no icon.
// player_name is the vehicle's name (fn_1_32312C); handle_text 0x25F2 (Wii Wheel glyph) iff wheel.
struct FlowBoardRow {FlowTime time;uint8_t character=0,vehicle=0;bool wheel=false,highlight=false;};
// What the Time Trial end pages show. main.cpp fills it when the splits page opens (EventFill), after
// DATA's TimeTrialSession::commit(): retail does all of it in the splits page's beforeInAnim
// (fn_1_34577C 0x80855B30). DATA's TtRunResult / TtBoard map one to one.
struct FlowTimeTrialView {
 FlowTime total;std::array<FlowTime,3> laps{};uint8_t lapCount=3;   // RaceManagerPlayer +0x40, getLapSplit(1..3)
 bool newRecord=false;        // leaderboard slot 0: NEW RECORD control (0x4BB), the total flashes, SE 0xDD
 int8_t bestLap=-1;           // 1..3: that lap set the course's best lap and flashes (+0x3D4); -1 none
 bool ghostSaved=false;       // GhostMessage 0x45B "A ghost has been created for {name}!", else 0x45C
 char name[32]={};            // the licence's Mii name, UTF-8
 std::array<FlowBoardRow,5> top{};FlowBoardRow bestLapRow{};      // licence ranks 1-5 and the best lap
 bool expertAppeared=false;   // board GhostMessage 0x461 "A fast staff ghost has appeared!"
};
// One result row: the racer, its retail character id and VS point totals.
struct RaceResultEntry {uint8_t racer=0,character=0;bool human=false;uint16_t previous=0,gain=0;};
// CtrlRaceResult score state (FillScore 0x807EB0AC, fn_1_2E53E8 0x807EB174,
// OnUpdate 0x807EB428): ten times the shown score, counting by 2 per frame.
struct RaceResultCount {
 float score10=0,remaining=0,step=0;int target10=0;int shown=0;bool rising=false;
 void fill(unsigned previous,unsigned gain);
 bool busy()const{return remaining< -.05f||remaining>.05f;}
 void update();
};

class RaceResultsFlow {
public:
 // Time Trials: EventFill|EventResultsShown (= EventSplitsShown) when the splits page opens,
 // EventTotalsShown (= EventBoardShown) with the top-times board, EventUnavailable when A is
 // pressed on Check Rankings (owner decision: the port's "Not available" notice).
 enum Event:uint32_t {EventNone=0,EventFill=1,EventResultsShown=2,EventTotalsShown=4,EventMenuShown=8,EventOptionChosen=16,EventLeave=32,EventHudExit=64,EventLeaveStart=128,
  EventUnavailable=256,EventSplitsShown=EventResultsShown,EventBoardShown=EventTotalsShown};
 static constexpr unsigned FinishCountFrames=70;   // go_fade_in.brlan
 static constexpr unsigned FinishHoldFrames=121;   // counter > 120 (0x80835A28)
 static constexpr unsigned HudExitFrames=20;       // 0.05 per frame (0x807E2B34)
 static constexpr unsigned SlideFrames=10;         // ControlAnimator::Calc 0x805DDECC
 static constexpr unsigned BoardTimeout=600;       // Leaderboard::OnActivate 0x8083A504
 static constexpr unsigned VSRaces=4;              // offline VS default race count
 static constexpr float SlideWidth=832.f;          // sectionMgr+0x3F0 in 16:9 (layout units)
 // VS points by finishing position, row n-1 for n racers (USA 0x8088BBC0).
 static constexpr uint8_t PointsTable[12][12]={
  {15},{15,7},{15,8,2},{15,9,4,1},{15,9,5,2,1},{15,10,6,3,1},{15,10,7,5,3,1},{15,11,8,6,4,2,1},
  {15,11,8,6,4,3,2,1},{15,12,10,8,6,4,3,2,1},{15,12,10,8,6,5,4,3,2,1},{15,12,10,8,7,6,5,4,3,2,1,0}};
 static unsigned points(unsigned racers,unsigned position){return racers&&racers<=12&&position&&position<=racers?PointsTable[racers-1][position-1]:0;}

 // Time Trial page timings (retail layouts; tools/cook_race_flow.py checks them against the brctr files).
 static constexpr unsigned SplitsTimeout=600;      // TimeAttackSplitsPage_ct +0x4C
 static constexpr unsigned SplitsMaxDelay=4;       // time_number CtrlRaceTimeLap3 start frame
 static constexpr unsigned TTBoardMaxDelay=25;     // ResultTA rank6
 static constexpr unsigned TTMenuMaxDelay=7;       // AfterMenuTimeAttack ButtonQuit
 static constexpr unsigned TTBoardRows=6;          // fn_1_34D3D0: ranks 1-5 and the best lap
 static constexpr unsigned TTButtons=6;
 // Page 0x21's buttons in screen order (y 175..-175); RaceMenuPage_onInit selects Retry.
 static constexpr FlowButton TTMenu[TTButtons]={FlowButton::Retry,FlowButton::ChangeCourse,FlowButton::ChangeCharacter,
                                                FlowButton::ViewReplay,FlowButton::Ranking,FlowButton::Quit};

 void reset();
 // RaceHUD::BeforeControlUpdate: the local player has just finished.
 void finish();
 // The same for a Time Trial run: the splits page, top-times board and page 0x21 follow.
 void finishTimeTrial();
 // Time Trial replay (section 0x2F): Quit Replay (case 0xB) replaces the pause page with page 0x21
 // over the running replay. The next step() reports EventMenuShown.
 void openMenu();
 // The splits / board contents (EventFill in a Time Trial).
 void fillTimeTrial(const FlowTimeTrialView& view);
 bool timeTrial()const{return tt_;}
 const FlowTimeTrialView& timeTrialView()const{return tt_view_;}
 bool splitsVisible()const{return phase_>=RaceFlowPhase::SplitsIn&&phase_<=RaceFlowPhase::SplitsOut;}
 bool timeTrialBoardVisible()const{return phase_>=RaceFlowPhase::BoardIn&&phase_<=RaceFlowPhase::BoardOut;}
 // The total's slide (CtrlRaceTime type 4, solveAnim override fn_1_2E83B4 PAL 0x807F8768): the page
 // progress p maps to (1.5+p)*0.35 for p <= 0 and 0.35+1.15p for p > 0, times -SlideWidth. At rest
 // the total sits 436.8 units left of its brctr pose.
 float totalSlideOffset()const;
 static float totalSlideFraction(float progress);
 // Board rows whose slide starts on this frame (UIControl_setSfxIds 0xDF SE_RSLT_IN / 0xE0 SE_RSLT_OUT),
 // one bit per row; entering is set for an in-slide. Covers the GP/VS boards and the TT board.
 uint32_t rowSlideStarts(bool& entering)const;
 // The Time Trial end menu's chosen button (retail id), or FlowButton::None.
 FlowButton chosenButton()const;
 // Check Rankings was pressed: the "Not available" notice shows until the cursor moves.
 bool notice()const{return notice_;}
 // One 60 Hz tick; returns Event bits. EventFill asks for fill() at once.
 uint32_t step(const RaceFlowInput& in);
 // GPVSLeaderboardUpdate::FillRows: rows in finishing order.
 void fill(const RaceResultEntry* byPosition,unsigned count,bool finalRace);

 RaceFlowPhase phase()const{return phase_;}
 bool active()const{return phase_!=RaceFlowPhase::Racing;}
 // Frames since finish() (FINISH animation frame), or -1.
 int finishFrame()const{return finishFrame_;}
 // HUD exit slide 0..1 (CtrlRaceBase), -1 before it starts.
 float hudSlide()const;
 bool hudGone()const{return phase_>RaceFlowPhase::HudExit;}
 // Board rows currently shown (update order or totals order).
 unsigned rowCount()const{return count_;}
 const RaceResultEntry& row(unsigned i)const{return rows_[i];}
 const RaceResultCount& count(unsigned i)const{return counts_[i];}
 bool totals()const{return phase_>=RaceFlowPhase::TotalIn;}
 bool boardVisible()const{return phase_>=RaceFlowPhase::UpdateIn&&phase_<=RaceFlowPhase::TotalOut;}
 // Horizontal offset (layout units) of control `delay` for the current page.
 float slideOffset(float delay)const;
 bool counting()const;
 // End menu: buttons, cursor and the chosen option (0 Next, 1 Quit). The
 // page stays on screen under the fade until the section changes.
 bool menuVisible()const{return phase_>=RaceFlowPhase::MenuIn&&phase_<=RaceFlowPhase::Done;}
 // Black over the whole race screen while leaving (0 none, 1 opaque).
 float leaveFade()const{return phase_==RaceFlowPhase::Leaving?colorFaderOpacity(float(pageFrame_),false):phase_==RaceFlowPhase::Done?1.f:0.f;}
 bool finalRace()const{return final_;}
 unsigned buttonCount()const{return tt_?TTButtons:final_?1u:2u;}
 unsigned cursor()const{return cursor_;}
 // The end-menu selection is owned by MenuState (UiPage::Results).
 void setCursor(unsigned cursor){if(phase_<RaceFlowPhase::Chosen){const unsigned c=std::min(cursor,buttonCount()-1);if(c!=cursor_)notice_=false;cursor_=c;}}
 int chosen()const{return chosen_;}
 unsigned pageFrame()const{return pageFrame_;}
 // Frames since the menu button was pressed (OK animation), or -1.
 int okFrame()const{return phase_==RaceFlowPhase::Chosen?int(pageFrame_):-1;}
 // Frames the OK animation holds the page before the section changes
 // (PushButton::GetAnimationFrameSize in RaceMenu::OnButtonClick 0x80838664).
 static constexpr unsigned ChooseFrames=31;      // common_w004_menu_text_light_01_ok.brlan
 // Fade-out frames before the section changes (EGG::ColorFader, color_fader.hpp).
 static constexpr unsigned LeaveFrames=unsigned(ColorFadeOutLastFrame);
 static constexpr unsigned MenuSlideMaxDelay=2;  // AfterMenuVS ButtonQuit delay
 unsigned menuMaxDelay()const{return tt_?TTMenuMaxDelay:MenuSlideMaxDelay;}
private:
 void enter(RaceFlowPhase phase){phase_=phase;pageFrame_=0;}
 void sortTotals();
 RaceFlowPhase phase_=RaceFlowPhase::Racing;
 int finishFrame_=-1;unsigned pageFrame_=0,timeout_=0,count_=0,cursor_=0;int chosen_=-1;bool final_=false,filled_=false;
 bool tt_=false,notice_=false,menuShownPending_=false;
 std::array<RaceResultEntry,12> rows_{};
 std::array<RaceResultCount,12> counts_{};
 FlowTimeTrialView tt_view_{};
};

// The replay pause pages over a running replay (owner decision 8: retail keeps the replay running):
//  0x39 PauseMenuReplayTA in section 0x2F (View Replay): Continue Replay, Restart Replay, Quit Replay;
//  0x1F PauseMenuGhostWatch in section 0x34 (Watch the Replay): Continue Replay, Restart Replay,
//       Start Race, Quit Replay (button ids 12, 15, 14, 13; the brctr's ButtonChangeGhost is unused);
//  0x2C AfterMenuEndConfirm + RaceMessageWindow 0x44D, pushed by Quit Replay in 0x34 (the section has
//       page 0x2C, RaceMenuPage_onButtonFront case 1).
// RaceMenuPage_onInit 0x80858D60: the first button is selected; vf+0x74 = 0, so START and B do nothing.
enum class FlowReplay:uint8_t {Run /*section 0x2F*/,Ghost /*section 0x34*/};
struct FlowPauseInput {bool up=false,down=false,accept=false;};
class RaceReplayPause {
public:
 enum class Phase:uint8_t {Closed,In,Open,Chosen,Out,Held};
 static constexpr unsigned SlideFrames=10,ChooseFrames=31;
 // RacePage_onPause: the section's pause page (replay HUD vf+0x64, fn_1_1238D8 0x80633C8C).
 void open(FlowReplay replay);
 void reset(){*this=RaceReplayPause{};}
 bool active()const{return phase_!=Phase::Closed;}
 bool accepting()const{return phase_==Phase::Open;}
 // One 60 Hz tick. Returns the button main.cpp acts on, at the moment retail acts:
 //  ContinueReplay / WatchContinue / ConfirmContinue at the end of the OK hold (the page then slides out);
 //  QuitReplay once the page has slid out (open page 0x21: RaceResultsFlow::openMenu);
 //  RestartReplay / WatchRestart / WatchRaceGhost / ConfirmQuit at the end of the OK hold; the page stays
 //  drawn (Held) under the section fade until reset().
 // WatchQuit replaces the page with 0x2C itself and returns None.
 FlowButton step(const FlowPauseInput& in);
 uint16_t page()const{return page_;}                  // 0x39, 0x1F or 0x2C
 FlowReplay replay()const{return replay_;}
 unsigned buttonCount()const;
 FlowButton button(unsigned slot)const;               // in list (= screen) order
 unsigned cursor()const{return cursor_;}
 Phase phase()const{return phase_;}
 unsigned pageFrame()const{return pageFrame_;}
 int chosen()const{return chosen_;}                   // slot whose OK animation plays, -1 none
 static unsigned maxDelay(uint16_t page);             // the page's largest control delay
 // Horizontal offset (layout units) of a control with this brctr delay, as RaceResultsFlow::slideOffset.
 float slideOffset(float delay)const;
private:
 void enter(Phase phase){phase_=phase;pageFrame_=0;}
 Phase phase_=Phase::Closed;FlowReplay replay_=FlowReplay::Run;uint16_t page_=0x39;
 unsigned cursor_=0,pageFrame_=0;int chosen_=-1;
};
}
