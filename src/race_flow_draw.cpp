#include <mkw/race_flow_draw.hpp>
#include <mkw/race_flow_layout.hpp>
#include <mkw/race_flow_pose.hpp>
#include <mkw/race_results.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mkw {
namespace {
// Race overlays share the HUD's mapping: 456 layout units span the 240-pixel
// screen height, uniformly, about the screen centre (y up in the layout).
constexpr float Unit=240.f/456.f;

uint32_t pack(const std::array<float,4>& c){
 auto b=[](float v){return uint32_t(std::clamp(std::lround(v),0l,255l));};
 return (b(c[0])<<24)|(b(c[1])<<16)|(b(c[2])<<8)|b(c[3]);
}
uint32_t withAlpha(uint32_t rgba,float alpha){
 return (rgba&0xffffff00u)|uint32_t(std::lround(std::clamp(alpha,0.f,1.f)*float(rgba&0xff)));
}
const FlowGlyph* glyph(const FlowFont& font,char c){
 for(unsigned i=0;i<font.glyphCount;++i)if(font.glyphs[i].code==char16_t(uint8_t(c)))return &font.glyphs[i];
 return nullptr;
}

// A control instance on screen: layout position (x, y) and scale.
struct Placement {float x,y,sx,sy;};


void place(const FlowPanePose& pane,const Placement& at,float lx,float ly,float& sx,float& sy){
 const float x=pane.m[0]*lx+pane.m[1]*ly+pane.m[2],y=pane.m[3]*lx+pane.m[4]*ly+pane.m[5];
 sx=200.f+(at.x+x*at.sx)*Unit;sy=120.f-(at.y+y*at.sy)*Unit;
}

// NW4R picture pane: origin-relative rectangle, texcoords through the
// material's texture SRT (about the texture centre).
template<class Batch>
void pictureQuad(Batch& batch,const FlowPane& def,const FlowPanePose& pane,const FlowMaterialPose& material,const Placement& at,
                 const float* uvRect=nullptr){
 auto* q=batch.add();if(!q)return;
 const float left=-float(def.origin%3)*pane.w*.5f,top=float(def.origin/3)*pane.h*.5f;
 const float lx[4]={left,left+pane.w,left,left+pane.w},ly[4]={top,top,top-pane.h,top-pane.h};
 const auto& srt=material.srt;
 const float r=srt[2]*3.14159265358979323846f/180.f,c=std::cos(r),s=std::sin(r);
 for(unsigned k=0;k<4;++k){
  place(pane,at,lx[k],ly[k],q->x[k],q->y[k]);
  float u=def.uv[k*2],v=def.uv[k*2+1];
  if(uvRect){u=uvRect[0]+u*(uvRect[2]-uvRect[0]);v=uvRect[1]+v*(uvRect[3]-uvRect[1]);}
  else{
   const float du=u-.5f,dv=v-.5f;
   u=srt[3]*c*du-srt[4]*s*dv+srt[0]+.5f;v=srt[3]*s*du+srt[4]*c*dv+srt[1]+.5f;
  }
  q->u[k]=u;q->v[k]=v;q->color[k]=withAlpha(pane.vertex[k],pane.alpha);
 }
}

// Section::Draw keeps LEQUAL depth with writes: an earlier pane with a larger
// z hides this one inside its rectangle. For axis-aligned picture panes the
// visible part is the pane's rectangle minus those occluders, drawn as
// sub-rectangles whose texcoords and colours interpolate the pane's corners.
template<class Batch>
void occludedPicture(Batch& batch,const FlowPane& def,const FlowPanePose& pane,const FlowMaterialPose& material,const Placement& at,
                     const FlowOccluder* occluders,unsigned count,float z,FlowOccluder& self){
 struct Whole {FlowQuad quad;unsigned count=0;FlowQuad* add(){return count?nullptr:(++count,&quad);}} whole;
 pictureQuad(whole,def,pane,material,at);
 const auto& q=whole.quad;
 const float x0=std::min(q.x[0],q.x[1]),x1=std::max(q.x[0],q.x[1]),y0=std::min(q.y[0],q.y[2]),y1=std::max(q.y[0],q.y[2]);
 self={x0,y0,x1,y1,z};
 const bool axisAligned=std::fabs(q.x[0]-q.x[2])<.01f&&std::fabs(q.y[0]-q.y[1])<.01f;
 struct Box {float x0,y0,x1,y1;};
 std::array<Box,16> parts{};unsigned n=0;parts[n++]={x0,y0,x1,y1};
 for(unsigned o=0;o<count&&axisAligned;++o){
  const auto& c=occluders[o];if(c.z<=z)continue; // LEQUAL: equal depths still pass
  std::array<Box,16> next{};unsigned m=0;
  for(unsigned i=0;i<n;++i){
   const Box b=parts[i];
   if(c.x1<=b.x0||c.x0>=b.x1||c.y1<=b.y0||c.y0>=b.y1){if(m<next.size())next[m++]=b;continue;}
   const float ix0=std::max(b.x0,c.x0),ix1=std::min(b.x1,c.x1),iy0=std::max(b.y0,c.y0),iy1=std::min(b.y1,c.y1);
   const Box pieces[4]={{b.x0,b.y0,b.x1,iy0},{b.x0,iy1,b.x1,b.y1},{b.x0,iy0,ix0,iy1},{ix1,iy0,b.x1,iy1}};
   for(const auto& piece:pieces)if(piece.x1-piece.x0>.01f&&piece.y1-piece.y0>.01f&&m<next.size())next[m++]=piece;
  }
  parts=next;n=m;
 }
 // Corner values of the pane (TL, TR, BL, BR) at normalized (s, t).
 const bool flipX=q.x[1]<q.x[0],flipY=q.y[2]<q.y[0];
 auto lerp4=[&](const float* v,float s,float t){return v[0]*(1-s)*(1-t)+v[1]*s*(1-t)+v[2]*(1-s)*t+v[3]*s*t;};
 for(unsigned i=0;i<n;++i){
  auto* out=batch.add();if(!out)return;
  const Box& b=parts[i];
  const float xs[4]={b.x0,b.x1,b.x0,b.x1},ys[4]={b.y0,b.y0,b.y1,b.y1};
  for(unsigned k=0;k<4;++k){
   float s=x1>x0?(xs[k]-x0)/(x1-x0):0,t=y1>y0?(ys[k]-y0)/(y1-y0):0;
   if(flipX)s=1-s;if(flipY)t=1-t;
   out->x[k]=xs[k];out->y[k]=ys[k];out->u[k]=lerp4(q.u,s,t);out->v[k]=lerp4(q.v,s,t);
   uint32_t colour=0;
   for(unsigned shift:{24u,16u,8u,0u}){
    const float c[4]={float((q.color[0]>>shift)&255),float((q.color[1]>>shift)&255),float((q.color[2]>>shift)&255),float((q.color[3]>>shift)&255)};
    colour|=uint32_t(std::clamp(std::lround(lerp4(c,s,t)),0l,255l))<<shift;
   }
   out->color[k]=colour;
  }
 }
}

// NW4R TextBox, one line: fontSize / BRFNT width,height scales each glyph;
// the text position places the line in the box; glyphs carry the top and
// bottom vertex colours (per-glyph vertical gradient).
template<class Batch>
void textQuads(Batch& batch,const FlowPane& def,const FlowPanePose& pane,const Placement& at,const char* text,const FlowFont& font=FlowKanjiFont){
 if(!text||!*text)return;
 const float scaleX=def.fontW/float(font.width),scaleY=def.fontH/float(font.height);
 float width=0;unsigned n=0;
 for(const char* p=text;*p;++p)if(const auto* g=glyph(font,*p)){width+=float(g->advance)*scaleX;++n;}
 if(n>1)width+=def.charSpace*float(n-1);
 const float lineH=float(font.linefeed)*scaleY,cellH=float(font.cellH)*scaleY;
 const float left=-float(def.origin%3)*pane.w*.5f,top=float(def.origin/3)*pane.h*.5f;
 static constexpr float Align[3]={0,.5f,1};
 float x=left+(pane.w-width)*Align[def.textPosition%3];
 const float y=top-(pane.h-lineH)*Align[std::min(def.textPosition/3,2)];
 const uint32_t topColor=withAlpha(pane.vertex[0],pane.alpha),bottomColor=withAlpha(pane.vertex[2],pane.alpha);
 for(const char* p=text;*p;++p){
  const auto* g=glyph(font,*p);if(!g)continue;
  if(g->w>0){
   auto* q=batch.add();if(!q)return;
   const float gx=x+float(g->left)*scaleX,gw=float(g->w)*scaleX;
   const float lx[4]={gx,gx+gw,gx,gx+gw},ly[4]={y,y,y-cellH,y-cellH};
   const float u0=float(g->x)/float(font.atlasW),u1=float(g->x+g->w)/float(font.atlasW);
   const float v0=float(g->y)/float(font.atlasH),v1=float(g->y+font.cellH)/float(font.atlasH);
   const float us[4]={u0,u1,u0,u1},vs[4]={v0,v0,v1,v1};
   for(unsigned k=0;k<4;++k){place(pane,at,lx[k],ly[k],q->x[k],q->y[k]);q->u[k]=us[k];q->v[k]=vs[k];q->color[k]=k<2?topColor:bottomColor;}
  }
  x+=float(g->advance)*scaleX+def.charSpace;
 }
}

// The next code point of UTF-8 text (malformed bytes are taken as Latin-1).
char16_t nextCode(const char*& p){
 const unsigned char c=uint8_t(*p++);
 if(c<0x80||!*p)return c;
 if(c>=0xE0&&p[0]&&p[1]){const char16_t v=char16_t(((c&15)<<12)|((uint8_t(p[0])&0x3F)<<6)|(uint8_t(p[1])&0x3F));p+=2;return v;}
 if(c>=0xC0){const char16_t v=char16_t(((c&31)<<6)|(uint8_t(p[0])&0x3F));++p;return v;}
 return c;
}
const FlowGlyph* glyph16(const FlowFont& font,char16_t c){
 for(unsigned i=0;i<font.glyphCount;++i)if(font.glyphs[i].code==c)return &font.glyphs[i];
 return nullptr;
}
// textQuads for UTF-8 text in the Time Trial fonts. Glyphs the atlas lacks are
// skipped (as Release 1's menu text). A line wider than its box is narrowed to
// fit, as the menus' runText does (menu_ui.cpp).
template<class Batch>
void textQuads16(Batch& batch,const FlowPane& def,const FlowPanePose& pane,const Placement& at,const char* text,const FlowFont& font){
 if(!text||!*text)return;
 float scaleX=def.fontW/float(font.width);const float scaleY=def.fontH/float(font.height);
 float width=0;unsigned n=0;
 for(const char* p=text;*p;)if(const auto* g=glyph16(font,nextCode(p))){width+=float(g->advance)*scaleX;++n;}
 if(n>1)width+=def.charSpace*float(n-1);
 if(width>pane.w&&width>0){scaleX*=pane.w/width;width=pane.w;}
 const float lineH=float(font.linefeed)*scaleY,cellH=float(font.cellH)*scaleY;
 const float left=-float(def.origin%3)*pane.w*.5f,top=float(def.origin/3)*pane.h*.5f;
 static constexpr float Align[3]={0,.5f,1};
 float x=left+(pane.w-width)*Align[def.textPosition%3];
 const float y=top-(pane.h-lineH)*Align[std::min(def.textPosition/3,2)];
 const uint32_t topColor=withAlpha(pane.vertex[0],pane.alpha),bottomColor=withAlpha(pane.vertex[2],pane.alpha);
 for(const char* p=text;*p;){
  const auto* g=glyph16(font,nextCode(p));if(!g)continue;
  if(g->w>0){
   auto* q=batch.add();if(!q)return;
   const float gx=x+float(g->left)*scaleX,gw=float(g->w)*scaleX;
   const float lx[4]={gx,gx+gw,gx,gx+gw},ly[4]={y,y,y-cellH,y-cellH};
   const float u0=float(g->x)/float(font.atlasW),u1=float(g->x+g->w)/float(font.atlasW);
   const float v0=float(g->y)/float(font.atlasH),v1=float(g->y+font.cellH)/float(font.atlasH);
   const float us[4]={u0,u1,u0,u1},vs[4]={v0,v0,v1,v1};
   for(unsigned k=0;k<4;++k){place(pane,at,lx[k],ly[k],q->x[k],q->y[k]);q->u[k]=us[k];q->v[k]=vs[k];q->color[k]=k<2?topColor:bottomColor;}
  }
  x+=float(g->advance)*scaleX+def.charSpace;
 }
}
// Menu.bmg 0x17A4 / Race.bmg 0x578 "{0:2}:{1:2}.{2:3}": a minute count of 100 or more shows 99:59.999
// (fn_1_D25B8 0x805E296C, fn_1_34D3D8 0x8085D78C, CtrlRaceTime_refresh 0x807F84C0).
void formatTime(char* out,size_t size,const FlowTime& t){
 const bool cap=t.min>=100;
 std::snprintf(out,size,FlowTTTimeFormat,cap?99u:unsigned(t.min),cap?59u:std::min(unsigned(t.sec),99u),cap?999u:std::min(unsigned(t.ms),999u));
}
}


void FlowDrawer::reset(){boardFrame=0;splitsFrame=0;menu=ButtonGroup{};pause=ButtonGroup{};pausePage=0;batch.count=0;}

void FlowDrawer::flush(FlowSink sink,void* context,int texture,uint8_t wrapS,uint8_t wrapT,uint32_t c0,uint32_t c1){
 if(!batch.count)return;
 sink({texture,wrapS,wrapT,c0,c1,batch.quads.data(),batch.count},context);
 batch.count=0;
}

void FlowDrawer::stepButtons(ButtonGroup& g,bool visible,unsigned count,unsigned cursor,int chosen){
 const auto& def=FlowButtonLayout;
 count=std::min(count,MaxButtons);
 if(!visible){g.started=false;g.chosen=-1;return;}
 if(!g.started){
  // RaceMenu::OnInit: PushButton::SelectInitial(0); the others stay free.
  for(unsigned b=0;b<count;++b){
   auto& p=g.buttons[b].plays;const bool selected=b==cursor;
   p[0]=flowPlay(def,"Loop","Loop");
   p[1]=flowPlay(def,"Select",selected?"FreeToSelect":"Free");
   p[2]=flowPlay(def,"SelectIn",selected?"SelectIn":"SelectStop");
   p[3]=flowPlay(def,"OK","OKStop");
  }
  g.started=true;g.lastCursor=cursor;g.chosen=-1;
 }else if(cursor!=g.lastCursor&&cursor<count){
  auto& old=g.buttons[g.lastCursor].plays;auto& now=g.buttons[cursor].plays;
  old[1]=flowPlay(def,"Select","SelectToFree");old[2]=flowPlay(def,"SelectIn","SelectStop");
  now[1]=flowPlay(def,"Select","FreeToSelect");now[2]=flowPlay(def,"SelectIn","SelectIn");
  g.lastCursor=cursor;
 }
 if(chosen>=0&&g.chosen<0&&unsigned(chosen)<count){
  g.chosen=chosen;g.buttons[g.chosen].plays[3]=flowPlay(def,"OK","OK");
 }
 for(unsigned b=0;b<count;++b)for(auto& p:g.buttons[b].plays)flowAdvance(def,p,1);
}

void FlowDrawer::step(const RaceResultsFlow& flow){
 auto& m=*this;
 m.boardFrame=flow.boardVisible()||flow.timeTrialBoardVisible()?m.boardFrame+1:0;
 m.splitsFrame=flow.splitsVisible()?m.splitsFrame+1:0;
 stepButtons(m.menu,flow.menuVisible(),flow.buttonCount(),flow.cursor(),flow.chosen());
}

void FlowDrawer::stepPause(const RaceReplayPause& pause){
 // A page change (0x1F -> 0x2C) is a new RaceMenuPage: its buttons start again.
 if(pause.page()!=pausePage){pausePage=pause.page();this->pause=ButtonGroup{};}
 stepButtons(this->pause,pause.active(),pause.buttonCount(),pause.cursor(),pause.chosen());
}

void FlowDrawer::drawButtons(ButtonGroup& g,unsigned count,unsigned cursor,const float* xs,const float* ys,const float* delays,
                             const char* const* labels,float (*offset)(const void*,float),const void* owner,FlowSink sink,void* context,bool ttFont){
 auto& m=*this;
 if(!g.started)return;
 const auto& def=FlowButtonLayout;
 static const int fuchi=flowMaterialIndex(def,"fuchi_pattern"),base=flowMaterialIndex(def,"color_base");
 count=std::min(count,MaxButtons);
 for(unsigned b=0;b<count;++b){
  const Placement at{xs[b]+offset(owner,delays[b]),ys[b],1,1};
  auto& pose=m.buttonPose;pose.evaluate(def,g.buttons[b].plays.data(),4);
  // ControlManipulator palette: slot 1 when player 1 points at the button.
  const auto& palette=FlowButtonPalette[b==cursor?0:1];
  for(unsigned k=0;k<4;++k){
   if(fuchi>=0){pose.materials[fuchi].c0[k]=palette[0][k];pose.materials[fuchi].c1[k]=palette[1][k];}
   if(base>=0){pose.materials[base].c0[k]=palette[2][k];pose.materials[base].c1[k]=palette[2][k];}
  }
  auto& occluders=m.occluders;unsigned occluded=0;
  for(unsigned p=0;p<def.paneCount&&p<FlowPose::MaxPanes;++p){
   const auto& pane=def.panes[p];const auto& pp=pose.panes[p];
   if(pane.kind==0||!pp.visible||pp.alpha<=0)continue;
   const auto& material=pose.materials[pane.material];
   // Text glyphs write depth too, but no later pane of this layout lies
   // below a text box, so only picture panes occlude here.
   if(pane.kind==1)occludedPicture(m.batch,pane,pp,material,at,occluders.data(),occluded,pp.z,occluders[occluded]),++occluded;
   else if(ttFont)textQuads16(m.batch,pane,pp,at,labels[b],FlowTTTextFont);
   else textQuads(m.batch,pane,pp,at,labels[b]);
   const int texture=pane.kind==2?(ttFont?FlowTTTextFont.texture:FlowKanjiFont.texture):def.materials[pane.material].texture;
   m.flush(sink,context,texture,def.materials[pane.material].wrapS,def.materials[pane.material].wrapT,pack(material.c0),pack(material.c1));
  }
 }
}

namespace {
float flowOffset(const void* owner,float delay){return static_cast<const RaceResultsFlow*>(owner)->slideOffset(delay);}
float pauseOffset(const void* owner,float delay){return static_cast<const RaceReplayPause*>(owner)->slideOffset(delay);}
}

void FlowDrawer::drawDemo(const FlowDemoCard& card,FlowSink sink,void* context){
 auto& m=*this;
 // DemoPage's controls in insert order: course_name, then cup_name. Neither
 // animates, so each draws its layout's own pane values.
 auto control=[&](const FlowLayoutDef& def,const FlowControl& c){
  const Placement at{c.x,c.y,c.sx,c.sy};
  auto& pose=m.poses[0];pose.evaluate(def,nullptr,0);
  for(unsigned p=0;p<def.paneCount&&p<FlowPose::MaxPanes;++p){
   const auto& pane=def.panes[p];const auto& pp=pose.panes[p];
   if(pane.kind==0||!pp.visible||pp.alpha<=0)continue;
   const auto& material=pose.materials[pane.material];
   if(pane.kind==1){if(card.icon<0)continue;pictureQuad(m.batch,pane,pp,material,at);}
   else textQuads(m.batch,pane,pp,at,std::strcmp(pane.name,"cup_name")?card.course:card.cup,FlowDemoFont);
   const int texture=pane.kind==2?FlowDemoFont.texture:def.materials[pane.material].texture;
   m.flush(sink,context,texture,def.materials[pane.material].wrapS,def.materials[pane.material].wrapT,pack(material.c0),pack(material.c1));
  }
 };
 if(card.course)control(FlowCourseNameLayout,FlowCourseNameControl);
 // Section 0x1D hides cup_name (UIControl +0x80).
 if(card.cupVisible)control(FlowCupNameLayout,FlowCupNameControl);
}

void FlowDrawer::draw(const RaceResultsFlow& flow,FlowSink sink,void* context){
 auto& m=*this;
 char numbers[12][2][8];
 if(flow.boardVisible()){
  // CtrlRaceResult::Fill 0x807EB9C4: the local player's row plays selectOn and
  // its HUD slot colour (1P); CPU rows selectOff and Other. Fade stays on Main.
  const auto& def=FlowResultLayout;
  auto& poses=m.poses;
  for(unsigned human=0;human<2;++human){
   FlowPlay plays[5]={flowPlay(def,"Fade","Main"),flowPlay(def,"Loop","loop"),flowPlay(def,"Select",human?"selectOn":"selectOff"),
                      flowPlay(def,"Team","off"),flowPlay(def,"Player",human?"1P":"Other")};
   for(auto& p:plays)flowAdvance(def,p,float(m.boardFrame));
   poses[human].evaluate(def,plays,5);
  }
  const unsigned rows=flow.rowCount();
  std::array<Placement,12> at{};
  for(unsigned i=0;i<rows;++i){
   const auto& c=FlowResultRows[i];
   at[i]={c.x+flow.slideOffset(c.delay),c.y,c.sx,c.sy};
   std::snprintf(numbers[i][0],sizeof numbers[i][0],"+%u",unsigned(flow.row(i).gain));
   std::snprintf(numbers[i][1],sizeof numbers[i][1],"%d",flow.count(i).shown);
  }
  static const int iconPane=flowPaneIndex(def,"chara_icon"),shadowPane=flowPaneIndex(def,"chara_icon_sha");
  for(unsigned p=0;p<def.paneCount&&p<FlowPose::MaxPanes;++p){
   const auto& pane=def.panes[p];if(pane.kind==0)continue;
   for(unsigned human=0;human<2;++human){
    const auto& pose=poses[human].panes[p];
    if(!pose.visible||pose.alpha<=0)continue;
    const auto& material=poses[human].materials[pane.material];
    for(unsigned i=0;i<rows;++i){
     if(std::fabs(at[i].x)>680.f)continue; // the whole row is off screen (300 + 380 units)
     const auto& row=flow.row(i);if(row.human!=bool(human))continue;
     if(pane.kind==1){
      if(int(p)==iconPane||int(p)==shadowPane){
       const auto& r=FlowIconRects[row.character<24?row.character:24];
       const float rect[4]={float(r[0])/FlowIconAtlas[0],float(r[1])/FlowIconAtlas[1],float(r[0]+r[2])/FlowIconAtlas[0],float(r[1]+r[3])/FlowIconAtlas[1]};
       pictureQuad(m.batch,pane,pose,material,at[i],rect);
      }else pictureQuad(m.batch,pane,pose,material,at[i]);
     }else{
      const char* text=nullptr;const char* name=pane.name;
      if(!std::strcmp(name,"position"))text=FlowPositionText[std::min(i,11u)];
      else if(!std::strcmp(name,"player_name"))text=FlowCharacterNames[std::min<unsigned>(row.character,23)];
      else if(!std::strcmp(name,"get_point"))text=flow.totals()?nullptr:numbers[i][0];
      else if(!std::strcmp(name,"total_score"))text=numbers[i][1];
      else if(!std::strcmp(name,"total_point"))text=FlowPointText[flow.count(i).shown==1?0:1];
      textQuads(m.batch,pane,pose,at[i],text);
     }
    }
    const int texture=pane.kind==2?FlowKanjiFont.texture:def.materials[pane.material].texture;
    m.flush(sink,context,texture,def.materials[pane.material].wrapS,def.materials[pane.material].wrapT,pack(material.c0),pack(material.c1));
   }
  }
 }
 if(flow.timeTrial()){drawTimeTrial(flow,sink,context);return;}
 if(flow.menuVisible()){
  // VSRaceEnd: AfterMenuVS (Next Race, Quit Game) or AfterMenuVSLast (Next).
  float xs[2],ys[2],delays[2];const char* labels[2];
  const unsigned count=flow.buttonCount();
  for(unsigned b=0;b<count&&b<2;++b){
   const auto& c=FlowButtons[flow.finalRace()?2:b];
   xs[b]=c.x;ys[b]=c.y;delays[b]=c.delay;labels[b]=FlowButtonText[flow.finalRace()?2:b];
  }
  drawButtons(m.menu,count,flow.cursor(),xs,ys,delays,labels,flowOffset,&flow,sink,context,false);
 }
}
namespace {
// A static layout's first text pane (GhostMessage TextBox_00).
const FlowPane* firstText(const FlowLayoutDef& def,unsigned& index){
 for(unsigned p=0;p<def.paneCount;++p)if(def.panes[p].kind==2){index=p;return &def.panes[p];}
 return nullptr;
}
int ttTexture(int index){return FlowDrawer::TimeTrialTextureBase+index;}
// The UTF-8 bytes of one BMP code point.
void utf8(char16_t c,char out[4]){
 if(c<0x80){out[0]=char(c);out[1]=0;return;}
 if(c<0x800){out[0]=char(0xC0|(c>>6));out[1]=char(0x80|(c&0x3F));out[2]=0;return;}
 out[0]=char(0xE0|(c>>12));out[1]=char(0x80|((c>>6)&0x3F));out[2]=char(0x80|(c&0x3F));out[3]=0;
}
}

void FlowDrawer::drawTimeTrial(const RaceResultsFlow& flow,FlowSink sink,void* context){
 auto& m=*this;
 const auto& view=flow.timeTrialView();
 char text[96];
 // GhostMessage (game_image live_message) at the GhostMessage variant pose; it slides with its page.
 auto ghostMessage=[&](const char* message,float offset){
  const auto& def=FlowGhostMessageLayout;unsigned index=0;const auto* pane=firstText(def,index);
  if(!pane||!message||!*message)return;
  m.recordPose.evaluate(def,nullptr,0);
  const auto& pp=m.recordPose.panes[index];if(!pp.visible||pp.alpha<=0)return;
  const auto& c=FlowTTGhostMessageControl;
  textQuads16(m.batch,*pane,pp,{c.x+offset,c.y,c.sx,c.sy},message,FlowTTTextFont);
  const auto& material=m.recordPose.materials[pane->material];
  m.flush(sink,context,FlowTTTextFont.texture,0,0,pack(material.c0),pack(material.c1));
 };
 // ---- Splits page 0x2D (fn_1_345570 / fn_1_34577C) ----
 if(flow.splitsVisible()){
  const auto& def=FlowTimeLayout;
  const unsigned controls=std::min<unsigned>(view.lapCount,3u)+1u;
  for(unsigned i=0;i<controls;++i){
   const FlowTime& t=i==0?view.total:view.laps[i-1];
   if(!t.valid)continue;
   const auto& c=FlowTTTimes[i];
   // CtrlRaceTime type 4 (the total) slides by its own mapping; type 5 (the laps) as usual.
   const Placement at{c.x+(i==0?flow.totalSlideOffset():flow.slideOffset(c.delay)),c.y,c.sx,c.sy};
   // eAFColor: best (fn_1_2E84C4) for the total on a new record and for the best lap's lap.
   const bool best=(i==0&&view.newRecord)||(i>0&&int(i)==view.bestLap);
   FlowPlay color=flowPlay(def,"eAFColor",best?"best":"normal");
   flowAdvance(def,color,float(m.splitsFrame));
   m.timePose.evaluate(def,&color,1);
   // CtrlRaceTime_refresh (0x807F84C0): minutes < 100, else 99'59"999.
   const bool cap=t.min>=100;
   const unsigned mn=cap?99u:unsigned(t.min),sc=cap?59u:std::min<unsigned>(t.sec,99),ms=cap?999u:std::min<unsigned>(t.ms,999);
   const unsigned digit[7]={mn/10,mn%10,sc/10,sc%10,ms/100,ms/10%10,ms%10};
   for(unsigned p=0;p<def.paneCount&&p<FlowPose::MaxPanes;++p){
    const auto& pane=def.panes[p];const auto& pp=m.timePose.panes[p];
    if(pane.kind!=1||!pp.visible||pp.alpha<=0)continue;
    int rect=-1;
    if(FlowTTPaneDigit[p]>=0)rect=int(digit[unsigned(FlowTTPaneDigit[p])]);
    else if(FlowTTPaneRect[p]==16)rect=12+int(i);           // set_p: TIME, LAP1..3 (time_number_texture)
    else rect=FlowTTPaneRect[p];
    if(rect<0||rect>15)continue;
    const auto& r=FlowTTDigitRects[unsigned(rect)];
    const float uv[4]={float(r[0])/FlowTTDigitAtlas[0],float(r[1])/FlowTTDigitAtlas[1],float(r[0]+r[2])/FlowTTDigitAtlas[0],float(r[1]+r[3])/FlowTTDigitAtlas[1]};
    const auto& material=m.timePose.materials[pane.material];
    pictureQuad(m.batch,pane,pp,material,at,uv);
    m.flush(sink,context,ttTexture(FlowTTDigitsTexture),0,0,pack(material.c0),pack(material.c1));
   }
  }
  // NEW RECORD (newrecord / NewRecord, shown on slot 0): Fade Fadein from the page's start.
  // nw4r keeps the values of the last frame applied, so it holds frame 170 (alpha 0) when
  // Fadein hands over to Hide (which binds no track of these panes).
  if(view.newRecord){
   const auto& rdef=FlowRecordLayout;
   FlowPlay fade=flowPlay(rdef,"Fade","Fadein");
   if(fade.clip>=0)fade.frame=std::min(float(m.splitsFrame),rdef.clips[fade.clip].frames);
   m.recordPose.evaluate(rdef,&fade,1);
   const auto& c=FlowTTRecordControl;
   const Placement at{c.x+(FlowTTRecordSlides?flow.slideOffset(c.delay):0.f),c.y,c.sx,c.sy};
   for(unsigned p=0;p<rdef.paneCount&&p<FlowPose::MaxPanes;++p){
    const auto& pane=rdef.panes[p];const auto& pp=m.recordPose.panes[p];
    if(pane.kind!=2||!pp.visible||pp.alpha<=0)continue;
    textQuads16(m.batch,pane,pp,at,FlowTTRecordText,FlowTTRecordFont);
    const auto& material=m.recordPose.materials[pane.material];
    m.flush(sink,context,FlowTTRecordFont.texture,0,0,pack(material.c0),pack(material.c1));
   }
  }
  // GhostMessage: 0x45B with the licence name when the ghost was saved, else its onInit
  // text 0x45C (nothing hides the control: owner decision 2).
  if(view.ghostSaved){std::snprintf(text,sizeof text,FlowTTGhostSavedFormat,view.name);ghostMessage(text,flow.slideOffset(FlowTTGhostMessageControl.delay));}
  else ghostMessage(FlowTTGhostFailedText,flow.slideOffset(FlowTTGhostMessageControl.delay));
 }
 // ---- Top-times board 0x2E (fn_1_34D1B0 / fn_1_34D3D8) ----
 if(flow.timeTrialBoardVisible()){
  const auto& def=FlowResultTALayout;
  auto& poses=m.poses;
  // The highlighted row plays selectOn and the player colour, the others selectOff / Other
  // (fn_1_2E5970 / fn_1_2E5A78), as the VS rows' CtrlRaceResult::Fill.
  for(unsigned lit=0;lit<2;++lit){
   FlowPlay plays[5]={flowPlay(def,"Fade","Main"),flowPlay(def,"Loop","loop"),flowPlay(def,"Select",lit?"selectOn":"selectOff"),
                      flowPlay(def,"Team","off"),flowPlay(def,"Player",lit?"1P":"Other")};
   for(auto& p:plays)flowAdvance(def,p,float(m.boardFrame));
   poses[lit].evaluate(def,plays,5);
  }
  const FlowBoardRow* rows[RaceResultsFlow::TTBoardRows]={&view.top[0],&view.top[1],&view.top[2],&view.top[3],&view.top[4],&view.bestLapRow};
  std::array<Placement,RaceResultsFlow::TTBoardRows> at{};
  char times[RaceResultsFlow::TTBoardRows][16];
  for(unsigned i=0;i<RaceResultsFlow::TTBoardRows;++i){
   const auto& c=FlowTTRows[i];at[i]={c.x+flow.slideOffset(c.delay),c.y,c.sx,c.sy};
   if(rows[i]->time.valid)formatTime(times[i],sizeof times[i],rows[i]->time);
   else std::snprintf(times[i],sizeof times[i],"%s",FlowTTNoTimeText);
  }
  static const int iconPane=flowPaneIndex(def,"chara_icon"),shadowPane=flowPaneIndex(def,"chara_icon_sha");
  char wheelText[4];utf8(FlowTTWheelGlyph,wheelText);
  for(unsigned p=0;p<def.paneCount&&p<FlowPose::MaxPanes;++p){
   const auto& pane=def.panes[p];if(pane.kind==0)continue;
   // handle_text holds only Common.bmg 0x25F2, the extension font's Wii Wheel glyph.
   const bool handle=pane.kind==2&&!std::strcmp(pane.name,"handle_text");
   const FlowFont& font=handle?FlowTTWheelFont:FlowTTTextFont;
   for(unsigned lit=0;lit<2;++lit){
    const auto& pose=poses[lit].panes[p];
    if(!pose.visible||pose.alpha<=0)continue;
    const auto& material=poses[lit].materials[pane.material];
    for(unsigned i=0;i<RaceResultsFlow::TTBoardRows;++i){
     if(std::fabs(at[i].x)>680.f)continue;
     const auto& row=*rows[i];if(row.highlight!=bool(lit))continue;
     if(pane.kind==1){
      if(int(p)==iconPane||int(p)==shadowPane){
       if(!row.time.valid)continue;   // fn_1_2E5098(row, -1): no icon
       const auto& r=FlowIconRects[row.character<24?row.character:24];
       const float rect[4]={float(r[0])/FlowIconAtlas[0],float(r[1])/FlowIconAtlas[1],float(r[0]+r[2])/FlowIconAtlas[0],float(r[1]+r[3])/FlowIconAtlas[1]};
       pictureQuad(m.batch,pane,pose,material,at[i],rect);
      }else pictureQuad(m.batch,pane,pose,material,at[i]);
     }else{
      const char* name=pane.name;const char* t=nullptr;
      if(!std::strcmp(name,"position"))t=i<5?FlowTTPositionText[i]:FlowTTBestLapText;
      else if(!std::strcmp(name,"time"))t=times[i];
      else if(!std::strcmp(name,"player_name"))t=row.time.valid?FlowVehicleNames[std::min<unsigned>(row.vehicle,35)]:nullptr;
      else if(handle)t=row.time.valid&&row.wheel?wheelText:nullptr;
      textQuads16(m.batch,pane,pose,at[i],t,font);
     }
    }
    const int texture=pane.kind==2?font.texture:def.materials[pane.material].texture;
    m.flush(sink,context,texture,def.materials[pane.material].wrapS,def.materials[pane.material].wrapT,pack(material.c0),pack(material.c1));
   }
  }
  // fn_1_34D3D8: the GhostMessage 0x461 shows only when this run made the expert ghost appear.
  if(view.expertAppeared)ghostMessage(FlowTTExpertText,flow.slideOffset(FlowTTGhostMessageControl.delay));
 }
 // ---- End menu 0x21 (AfterMenuTimeAttack), screen order ----
 if(flow.menuVisible()){
  float xs[6],ys[6],delays[6];const char* labels[6];
  for(unsigned b=0;b<RaceResultsFlow::TTButtons;++b){const auto& c=FlowTTMenuButtons[b];xs[b]=c.x;ys[b]=c.y;delays[b]=c.delay;labels[b]=FlowTTMenuText[b];}
  drawButtons(m.menu,RaceResultsFlow::TTButtons,flow.cursor(),xs,ys,delays,labels,flowOffset,&flow,sink,context,true);
  // Check Rankings: the port's "Not available" notice (owner decision 1), drawn as menu_ui.cpp's
  // notice(): a selected button plate at (0, -12) scaled (0.95, 1.35) with the text.
  if(flow.notice()){
   const auto& bdef=FlowButtonLayout;
   FlowPlay plays[4]={flowPlay(bdef,"Loop","Loop"),flowPlay(bdef,"Select","Select"),flowPlay(bdef,"SelectIn","SelectStop"),flowPlay(bdef,"OK","OKStop")};
   m.buttonPose.evaluate(bdef,plays,4);
   const Placement at{0,-12,.95f,1.35f};
   auto& occluders=m.occluders;unsigned occluded=0;
   for(unsigned p=0;p<bdef.paneCount&&p<FlowPose::MaxPanes;++p){
    const auto& pane=bdef.panes[p];const auto& pp=m.buttonPose.panes[p];
    if(pane.kind==0||!pp.visible||pp.alpha<=0)continue;
    const auto& material=m.buttonPose.materials[pane.material];
    if(pane.kind==1)occludedPicture(m.batch,pane,pp,material,at,occluders.data(),occluded,pp.z,occluders[occluded]),++occluded;
    else textQuads16(m.batch,pane,pp,at,FlowTTNotAvailableText,FlowTTTextFont);
    const int texture=pane.kind==2?FlowTTTextFont.texture:bdef.materials[pane.material].texture;
    m.flush(sink,context,texture,bdef.materials[pane.material].wrapS,bdef.materials[pane.material].wrapT,pack(material.c0),pack(material.c1));
   }
  }
 }
}

void FlowDrawer::drawPause(const RaceReplayPause& pause,FlowSink sink,void* context){
 auto& m=*this;
 if(!pause.active())return;
 float xs[4],ys[4],delays[4];const char* labels[4];
 const unsigned count=std::min(pause.buttonCount(),4u);
 for(unsigned b=0;b<count;++b){
  const FlowControl& c=pause.page()==0x39?FlowReplayTAButtons[b]:pause.page()==0x1F?FlowGhostWatchButtons[b]:FlowConfirmButtons[b];
  xs[b]=c.x;ys[b]=c.y;delays[b]=c.delay;
  labels[b]=pause.page()==0x39?FlowReplayTAText[b]:pause.page()==0x1F?FlowGhostWatchText[b]:FlowConfirmText[b];
 }
 // Page 0x2C: RaceMessageWindow (race_message_half, delay 0) with BMG 0x44D, under its buttons.
 if(pause.page()==0x2C){
  const auto& c=FlowTTMessageWindowControl;
  const float ox=c.x+pause.slideOffset(c.delay);
  if(auto* q=m.batch.add()){
   const float l=FlowTTWindowRect[0],t=FlowTTWindowRect[1],r=FlowTTWindowRect[2],b=FlowTTWindowRect[3];
   const float lx[4]={l,r,l,r},ly[4]={t,t,b,b},us[4]={0,FlowTTWindowUV[0],0,FlowTTWindowUV[0]},vs[4]={0,0,FlowTTWindowUV[1],FlowTTWindowUV[1]};
   // The baked rectangle is y-down layout units about the control.
   for(unsigned k=0;k<4;++k){q->x[k]=200.f+(ox+lx[k]*c.sx)*Unit;q->y[k]=120.f-(c.y-ly[k]*c.sy)*Unit;q->u[k]=us[k];q->v[k]=vs[k];q->color[k]=0xffffffffu;}
   // The baked window is its finished colour: lerp(white, white, texture).
   m.flush(sink,context,ttTexture(FlowTTWindowTexture),0,0,0xffffffffu,0xffffffffu);
  }
  // Its text pane, centred.
  FlowPane textPane{"text",-1,2,1,4,255,0,FlowTTWindowText[0],FlowTTWindowText[1],0,0,1,1,FlowTTWindowText[2],FlowTTWindowText[3],
                    {FlowTTWindowTextColor[0],FlowTTWindowTextColor[0],FlowTTWindowTextColor[1],FlowTTWindowTextColor[1]},{0,0,1,0,0,1,1,1},4,1,
                    FlowTTWindowText[4],FlowTTWindowText[5],0};
  FlowPanePose pp{};pp.m[2]=textPane.x;pp.m[5]=textPane.y;pp.w=textPane.w;pp.h=textPane.h;pp.vertex=textPane.vertex;
  textQuads16(m.batch,textPane,pp,{ox,c.y,c.sx,c.sy},FlowTTQuitQuestionText,FlowTTTextFont);
  const auto& mat=FlowTTWindowTextMaterial;
  const std::array<float,4> c0{float(mat[0][0]),float(mat[0][1]),float(mat[0][2]),float(mat[0][3])},c1{float(mat[1][0]),float(mat[1][1]),float(mat[1][2]),float(mat[1][3])};
  m.flush(sink,context,FlowTTTextFont.texture,0,0,pack(c0),pack(c1));
 }
 drawButtons(m.pause,count,pause.cursor(),xs,ys,delays,labels,pauseOffset,&pause,sink,context,true);
}
}
