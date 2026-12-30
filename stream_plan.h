#pragma once
#include <stdint.h>

// Closed all-supported schedule: fast driving context and four experimental
// DIDs each cycle; medium and slow context rotate. No write/session services.
struct InjectorStreamPlan {
  enum Kind : uint8_t { Support=0, Injector=1, Context=2 };
  struct Query {Kind kind;uint16_t key;};
  inline static constexpr uint8_t ContextPids[]={0x04,0x05,0x0B,0x0C,0x0D,0x0F,0x10,0x11,0x1F,0x23,0x2C,0x2D,0x2F,0x33,0x3C,0x3E,0x42,0x46,0x49,0x4A,0x59,0x5A,0x5C,0x5D,0x5E,0x61,0x62,0x63};
  inline static constexpr uint8_t MediumPids[]={0x04,0x10,0x0B,0x2C,0x2D};
  uint32_t masks[4]={};
  bool known[4]={},discovering=true;
  unsigned group=0,slot=0,mediumIndex=0,slowIndex=0;
  void reset(){for(unsigned i=0;i<4;++i){masks[i]=0;known[i]=false;}discovering=true;group=slot=mediumIndex=slowIndex=0;}
  bool supported(uint8_t pid)const{
    if(pid<1||pid>0x7F)return false;
    unsigned g=(pid-1)/32;return known[g]&&(masks[g]&(uint32_t(1)<<(31-(pid-1)%32)));
  }
  bool support(uint8_t base,uint32_t mask){
    if(!discovering||base!=group*32||group>3)return false;
    masks[group]=mask;known[group]=true;
    if((mask&1)&&group<3)++group;else discovering=false;
    return true;
  }
  static bool allowed(Query q){
    if(q.kind==Support)return q.key==0||q.key==0x20||q.key==0x40||q.key==0x60;
    if(q.kind==Injector)return q.key==0x10FF||q.key==0x1105||q.key==0x1100||q.key==0x1104;
    if(q.kind==Context)for(uint8_t p:ContextPids)if(p==q.key)return true;
    return false;
  }
  static unsigned dataBytes(uint8_t pid){
    switch(pid){case 0x0C:case 0x10:case 0x1F:case 0x23:case 0x3C:case 0x3E:case 0x42:case 0x59:case 0x5D:case 0x5E:case 0x63:return 2;default:return 1;}
  }
  uint8_t pedal()const{return supported(0x49)?0x49:supported(0x4A)?0x4A:supported(0x5A)?0x5A:0;}
  uint8_t rail()const{return supported(0x23)?0x23:supported(0x59)?0x59:0;}
  bool fast(uint8_t pid)const{return pid==0x0C||pid==0x0D||pid==pedal()||pid==rail();}
  static bool medium(uint8_t pid){for(uint8_t p:MediumPids)if(p==pid)return true;return false;}
  Query rotate(bool slow){
    const uint8_t *list=slow?ContextPids:MediumPids;
    const unsigned count=slow?sizeof(ContextPids):sizeof(MediumPids);
    unsigned &index=slow?slowIndex:mediumIndex;
    for(unsigned n=0;n<count;++n){const uint8_t pid=list[index++%count];if(supported(pid)&&(!slow||(!fast(pid)&&!medium(pid))))return {Context,pid};}
    return {Context,0};
  }
  Query next(){
    if(discovering)return {Support,uint16_t(group*32)};
    // Up to12 slots /3s at250ms. Unsupported context slots are skipped.
    for(unsigned n=0;n<12;++n){
      const unsigned at=slot++%12;
      Query q=at==0||at==8?Query{Context,0x0C}:at==1?Query{Injector,0x10FF}:at==3?Query{Injector,0x1105}:at==5?Query{Injector,0x1100}:at==7?Query{Injector,0x1104}:at==2?Query{Context,0x0D}:at==4?Query{Context,pedal()}:at==6?Query{Context,rail()}:at==9||at==10?rotate(false):rotate(true);
      if(q.kind==Injector||supported(uint8_t(q.key)))return q;
    }
    return {Injector,0x10FF}; // Four unconditional injector slots make this unreachable.
  }
};
