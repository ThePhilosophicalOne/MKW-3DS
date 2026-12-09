#include <mkw/race_results.hpp>
#include <algorithm>

namespace mkw {
void RaceResultCount::fill(unsigned previous,unsigned gain){
 // FillScore: shown x10, then fn_1_2E53E8: remaining = 10 x gain, the
 // target is their sum and offline rows always count by +/-2 per frame.
 score10=float(previous)*10.f;
 remaining=float(gain)*10.f;
 target10=int(remaining+score10);
 step=gain>0?2.f:-2.f;
 rising=gain>0;
 shown=int(previous);
}

void RaceResultCount::update(){
 // CtrlRaceResult::OnUpdate while the page is active. The shown number is
 // the truncated tenths plus one (retail rounds up the moment counting
 // starts), clamped to the target; reaching it ends the count.
 if(rising&&remaining>.05f){
  score10+=step;remaining-=step;
  int next=int(score10)/10+1;
  if(target10/10<next){remaining=0;next=target10/10;}
  shown=next;
 }else if(!rising&&remaining< -.05f){
  score10+=step;remaining-=step;
  int next=int(score10)/10-1;
  if(next<target10/10){remaining=0;next=target10/10;}
  shown=next;
 }
}

void RaceResultsFlow::reset(){*this=RaceResultsFlow{};}

void RaceResultsFlow::finish(){
 if(phase_!=RaceFlowPhase::Racing)return;
 enter(RaceFlowPhase::Finished);finishFrame_=0;
}

float RaceResultsFlow::hudSlide()const{
 if(phase_<RaceFlowPhase::HudExit)return -1.f;
 if(phase_>RaceFlowPhase::HudExit)return 1.f;
 return std::min(1.f,float(pageFrame_)*.05f);
}

bool RaceResultsFlow::counting()const{
 for(unsigned i=0;i<count_;++i)if(counts_[i].busy())return true;
 return false;
}

namespace {
// Page::AnimateControls 0x805DDD7C: forward pages enter from +W and leave
// toward -W; each control moves linearly over 10 frames after its delay. As
// UIControl_solveAnim's progress (offset = -W * progress): -1..0 entering, 0 at
// rest, 0..1 leaving.
float slideProgress(unsigned pageFrame,float delay,bool entering,bool leaving){
 const float p=std::clamp((float(pageFrame)-delay)/float(RaceResultsFlow::SlideFrames),0.f,1.f);
 return entering?p-1.f:leaving?p:0.f;
}
bool entering(RaceFlowPhase p){return p==RaceFlowPhase::UpdateIn||p==RaceFlowPhase::TotalIn||p==RaceFlowPhase::MenuIn||p==RaceFlowPhase::SplitsIn||p==RaceFlowPhase::BoardIn;}
bool leaving(RaceFlowPhase p){return p==RaceFlowPhase::UpdateOut||p==RaceFlowPhase::TotalOut||p==RaceFlowPhase::SplitsOut||p==RaceFlowPhase::BoardOut;}
}

float RaceResultsFlow::slideOffset(float delay)const{
 return -SlideWidth*slideProgress(pageFrame_,delay,entering(phase_),leaving(phase_));
}

float RaceResultsFlow::totalSlideFraction(float progress){
 // fn_1_2E83B4 (PAL 0x807F8768) for CtrlRaceTime type 4, read in the assembly:
 // fcmpo p,0; cror eq,lt,eq: p <= 0 -> (1.5 + p) * 0.35, else 0.35 + p * (1.5 - 0.35)
 // (0x808AA9E0 = 0.35, 0x808AA9E4 = 1.5), then UIControl_solveAnim.
 return progress<=0.f?(1.5f+progress)*.35f:.35f+progress*(1.5f-.35f);
}

float RaceResultsFlow::totalSlideOffset()const{
 // The total (time_number CtrlRaceTime_1) starts at brctr frame 0.
 return -SlideWidth*totalSlideFraction(slideProgress(pageFrame_,0.f,entering(phase_),leaving(phase_)));
}

uint32_t RaceResultsFlow::rowSlideStarts(bool& in)const{
 in=entering(phase_);
 if(!in&&!leaving(phase_))return 0;
 uint32_t bits=0;
 if(phase_>=RaceFlowPhase::BoardIn&&phase_<=RaceFlowPhase::BoardOut){
  // ResultTA rank1..rank6 delays 0, 5 .. 25 (fn_1_2E4AB4: UIControl_setSfxIds 0xDF/0xE0).
  for(unsigned i=0;i<TTBoardRows;++i)if(pageFrame_==i*5u+1u)bits|=1u<<i;
 }else if(phase_>=RaceFlowPhase::UpdateIn&&phase_<=RaceFlowPhase::TotalOut){
  // ResultVS/ResultGP rank1..rank12: delay 5 per row (FlowResultRows).
  for(unsigned i=0;i<count_;++i)if(pageFrame_==i*5u+1u)bits|=1u<<i;
 }
 return bits;
}

void RaceResultsFlow::finishTimeTrial(){
 if(phase_!=RaceFlowPhase::Racing)return;
 finish();tt_=true;
}

void RaceResultsFlow::openMenu(){
 // RaceMenuPage_onButtonFront case 0xB in section 0x2F: page 0x39 is replaced by page 0x21.
 tt_=true;notice_=false;chosen_=-1;cursor_=0;
 enter(RaceFlowPhase::MenuIn);menuShownPending_=true;
}

void RaceResultsFlow::fillTimeTrial(const FlowTimeTrialView& view){tt_view_=view;filled_=true;}

FlowButton RaceResultsFlow::chosenButton()const{
 if(chosen_<0)return FlowButton::None;
 if(!tt_)return chosen_==0?FlowButton::Next:FlowButton::Quit;  // AfterMenuVS(Last) ButtonNext / ButtonQuit
 return TTMenu[std::min(unsigned(chosen_),TTButtons-1)];
}

void RaceResultsFlow::fill(const RaceResultEntry* byPosition,unsigned count,bool finalRace){
 count_=std::min(count,12u);final_=finalRace;filled_=true;
 for(unsigned i=0;i<count_;++i){rows_[i]=byPosition[i];counts_[i].fill(rows_[i].previous,rows_[i].gain);}
}

void RaceResultsFlow::sortTotals(){
 // GPVSLeaderboardTotal::FillRows / ComparePlayers 0x8085A5F4: descending
 // total; on a tie a human ranks first, then this race's points decide.
 std::stable_sort(rows_.begin(),rows_.begin()+count_,[](const RaceResultEntry& a,const RaceResultEntry& b){
  const int ta=a.previous+a.gain,tb=b.previous+b.gain;
  if(ta!=tb)return ta>tb;
  if(a.human!=b.human)return a.human;
  return a.gain>b.gain;
 });
 for(unsigned i=0;i<count_;++i)counts_[i].fill(rows_[i].previous+rows_[i].gain,0);
}

uint32_t RaceResultsFlow::step(const RaceFlowInput& in){
 uint32_t events=EventNone;
 if(phase_==RaceFlowPhase::Racing||phase_==RaceFlowPhase::Done)return events;
 if(menuShownPending_){menuShownPending_=false;events|=EventMenuShown;}
 if(finishFrame_>=0)++finishFrame_;
 ++pageFrame_;
 const unsigned slideDone=55+SlideFrames; // rank12 delay + slide
 switch(phase_){
 case RaceFlowPhase::Finished:
  if(pageFrame_>=FinishCountFrames+FinishHoldFrames){enter(RaceFlowPhase::HudExit);events|=EventHudExit;}
  break;
 case RaceFlowPhase::HudExit:
  if(pageFrame_<HudExitFrames)break;
  // RacePage_afterCalc 0x808574B8 replaces the HUD page with RacePage +0x44: the
  // splits page 0x2D in Time Trials, else the result board 0x2F.
  if(tt_){enter(RaceFlowPhase::SplitsIn);timeout_=SplitsTimeout;events|=EventFill|EventSplitsShown;}
  else{enter(RaceFlowPhase::UpdateIn);timeout_=BoardTimeout;events|=EventFill|EventResultsShown;}
  break;
 // TimeAttackSplitsPage: input handlers 0/1/2 (A, B, START) call onFront
 // 0x80855854 at once; afterCalc fn_1_345728 leaves on the 600th page frame.
 // getReplacement fn_1_345E28 = page 0x2E.
 // Page input waits for the in-animation (the page is active, state 4, only after it).
 case RaceFlowPhase::SplitsIn:
  if(pageFrame_>=SplitsMaxDelay+SlideFrames)phase_=RaceFlowPhase::Splits; // frame counter continues
  break;
 case RaceFlowPhase::Splits:
  if(in.advance||pageFrame_>=timeout_)enter(RaceFlowPhase::SplitsOut);
  break;
 case RaceFlowPhase::SplitsOut:
  if(pageFrame_>=SplitsMaxDelay+SlideFrames){enter(RaceFlowPhase::BoardIn);timeout_=BoardTimeout;events|=EventBoardShown;}
  break;
 // TimeAttackLeaderboardPage (RaceRankingPage fn_1_34BCBC / fn_1_34BD10): rows are
 // never busy in section 0x1F (fn_1_2E5BE8), so A/B/START leave at once; the
 // timeout is 600; getReplacement fn_1_34D890 = page 0x21.
 case RaceFlowPhase::BoardIn:
  if(pageFrame_>=TTBoardMaxDelay+SlideFrames)phase_=RaceFlowPhase::Board;
  break;
 case RaceFlowPhase::Board:
  if(in.advance||pageFrame_>=timeout_)enter(RaceFlowPhase::BoardOut);
  break;
 case RaceFlowPhase::BoardOut:
  if(pageFrame_>=TTBoardMaxDelay+SlideFrames){enter(RaceFlowPhase::MenuIn);cursor_=0;notice_=false;events|=EventMenuShown;}
  break;
 case RaceFlowPhase::UpdateIn:
  if(pageFrame_>=slideDone)phase_=RaceFlowPhase::Update; // frame counter continues
  break;
 case RaceFlowPhase::Update:{
  // Leaderboard::AfterControlUpdate 0x8083A634: counting delays the timeout;
  // A/B/START (0x8083A5E0) leave only once every row has finished counting.
  for(unsigned i=0;i<count_;++i)counts_[i].update();
  const bool busy=counting();
  if(busy)++timeout_;
  else if(in.advance||pageFrame_>=timeout_)enter(RaceFlowPhase::UpdateOut);
  break;
 }
 case RaceFlowPhase::UpdateOut:
  if(pageFrame_>=slideDone){sortTotals();enter(RaceFlowPhase::TotalIn);timeout_=BoardTimeout;events|=EventTotalsShown;}
  break;
 case RaceFlowPhase::TotalIn:
  if(pageFrame_>=slideDone)phase_=RaceFlowPhase::Total;
  break;
 case RaceFlowPhase::Total:
  if(in.advance||pageFrame_>=timeout_)enter(RaceFlowPhase::TotalOut);
  break;
 case RaceFlowPhase::TotalOut:
  if(pageFrame_>=slideDone){enter(RaceFlowPhase::MenuIn);cursor_=0;events|=EventMenuShown;}
  break;
 case RaceFlowPhase::MenuIn:
  if(pageFrame_>=menuMaxDelay()+SlideFrames)phase_=RaceFlowPhase::Menu;
  break;
 case RaceFlowPhase::Menu:
  // Check Rankings (case 8) pushes the Channel question 0x2B and goes online:
  // the port shows its "Not available" notice instead (owner decision 1).
  if(in.accept&&tt_&&TTMenu[std::min(cursor_,TTButtons-1)]==FlowButton::Ranking){notice_=true;events|=EventUnavailable;break;}
  if(in.accept){chosen_=int(cursor_);notice_=false;enter(RaceFlowPhase::Chosen);events|=EventOptionChosen;}
  break;
 case RaceFlowPhase::Chosen:
  if(pageFrame_>=ChooseFrames){enter(RaceFlowPhase::Leaving);events|=EventLeaveStart;}
  break;
 case RaceFlowPhase::Leaving:
  if(pageFrame_>=LeaveFrames){enter(RaceFlowPhase::Done);events|=EventLeave;}
  break;
 default:break;
 }
 return events;
}

// ---- RaceReplayPause: pages 0x39 / 0x1F / 0x2C (RaceMenuPage family) ----
namespace {
// Button id lists (vtable +0x70) of fn_1_115384 (0x39, 0x808AEDBC), fn_1_1149C8 (0x1F, 0x808AEDF0)
// and page 0x2C (ctor 0x806250F0: ButtonConfirmContinue / ButtonConfirmQuit).
constexpr FlowButton ReplayTA[3]={FlowButton::ContinueReplay,FlowButton::RestartReplay,FlowButton::QuitReplay};
constexpr FlowButton GhostWatch[4]={FlowButton::WatchContinue,FlowButton::WatchRestart,FlowButton::WatchRaceGhost,FlowButton::WatchQuit};
constexpr FlowButton Confirm[2]={FlowButton::ConfirmContinue,FlowButton::ConfirmQuit};
}

unsigned RaceReplayPause::maxDelay(uint16_t page){
 // The largest brctr delay of the page's buttons: PauseMenuReplayTA QuitReplay 3,
 // PauseMenuGhostWatch ButtonQuit 5, AfterMenuEndConfirm ConfirmContinue 4.
 return page==0x39?3u:page==0x1F?5u:4u;
}

void RaceReplayPause::open(FlowReplay replay){
 if(active())return;
 *this=RaceReplayPause{};replay_=replay;page_=replay==FlowReplay::Run?0x39:0x1F;
 enter(Phase::In);
}

unsigned RaceReplayPause::buttonCount()const{return page_==0x39?3u:page_==0x1F?4u:2u;}

FlowButton RaceReplayPause::button(unsigned slot)const{
 slot=std::min(slot,buttonCount()-1);
 return page_==0x39?ReplayTA[slot]:page_==0x1F?GhostWatch[slot]:Confirm[slot];
}

float RaceReplayPause::slideOffset(float delay)const{
 return -RaceResultsFlow::SlideWidth*slideProgress(pageFrame_,delay,phase_==Phase::In,phase_==Phase::Out);
}

FlowButton RaceReplayPause::step(const FlowPauseInput& in){
 if(phase_==Phase::Closed||phase_==Phase::Held)return FlowButton::None;
 ++pageFrame_;
 const unsigned slide=maxDelay(page_)+SlideFrames;
 switch(phase_){
 case Phase::In:
  if(pageFrame_>=slide)enter(Phase::Open);
  break;
 case Phase::Open:{
  // MultiControlInputManager: the list wraps; the selection repeat is the caller's (UiDirectionRepeat).
  const unsigned n=buttonCount();
  if(in.up)cursor_=(cursor_+n-1)%n;
  else if(in.down)cursor_=(cursor_+1)%n;
  if(in.accept){chosen_=int(cursor_);enter(Phase::Chosen);}
  break;
 }
 case Phase::Chosen:{
  if(pageFrame_<ChooseFrames)break;
  const FlowButton b=button(unsigned(chosen_));
  switch(b){
  // Cases 0/9/0xC and 0x17: close the pages and resume.
  case FlowButton::ContinueReplay:case FlowButton::WatchContinue:case FlowButton::ConfirmContinue:
   enter(Phase::Out);return b;
  // Case 0xB (section 0x2F): replace with page 0x21 once this page has left.
  // Case 1 (0xD) in section 0x34: the section has page 0x2C, so it is pushed.
  case FlowButton::QuitReplay:case FlowButton::WatchQuit:
   enter(Phase::Out);return FlowButton::None;
  default:
   // Restart Replay (0xA), Restart (0xF), Start Race (0xE), ConfirmQuit (0x18): section changes.
   enter(Phase::Held);return b;
  }
 }
 case Phase::Out:{
  if(pageFrame_<slide)break;
  const FlowButton b=chosen_>=0?button(unsigned(chosen_)):FlowButton::None;
  if(b==FlowButton::WatchQuit){page_=0x2C;cursor_=0;chosen_=-1;enter(Phase::In);return FlowButton::None;}
  enter(Phase::Closed);
  return b==FlowButton::QuitReplay?b:FlowButton::None;
 }
 default:break;
 }
 return FlowButton::None;
}
}
