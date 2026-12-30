#pragma once
#include "stream_plan.h"

// Published PQ35 read candidates only. Positive replies prove accessibility,
// never the physical meaning, unit, bit interpretation or ECU-specific scaling.
struct VagDiagPlan {
  enum Kind:uint8_t {Support, Did, Context};
  struct Query{Kind kind;uint16_t key;};
  inline static constexpr uint16_t Dids[]={0x1169,0x116A,0x10C2,0x115B,0x115C,0x114E,0x114F,0x1156,0x115E,0x10FB,0x11B2,0x10F9,0x14F5};
  inline static constexpr uint8_t ContextPids[]={0x0C,0x23,0x2C,0x2D,0x0D,0x49};
  InjectorStreamPlan obd;
  unsigned probe=0,slot=0,slow=0;
  uint16_t accepted=0;
  void reset(){obd.reset();probe=slot=slow=0;accepted=0;}
  static int index(uint16_t did){for(unsigned i=0;i<13;++i)if(Dids[i]==did)return int(i);return -1;}
  static unsigned bytes(uint16_t did){return did==0x115B||did==0x115C?1:did==0x1156||did==0x115E?4:2;}
  static bool allowed(Query q){if(q.kind==Support)return q.key==0||q.key==0x20||q.key==0x40||q.key==0x60;if(q.kind==Did)return index(q.key)>=0;if(q.kind==Context)for(auto p:ContextPids)if(q.key==p)return true;return false;}
  bool has(uint16_t did)const{const int i=index(did);return i>=0&&(accepted&(uint16_t(1)<<i));}
  bool probing()const{return !obd.discovering&&probe<13;}
  bool live()const{return !obd.discovering&&probe==13;}
  bool probeResult(uint16_t did,bool ok){if(!probing()||Dids[probe]!=did)return false;if(ok)accepted|=uint16_t(1)<<probe;++probe;return true;}
  Query next(){
    if(obd.discovering)return {Support,uint16_t(obd.group*32)};
    if(probe<13)return {Did,Dids[probe]};
    for(unsigned n=0;n<12;++n){
      const unsigned at=slot++%12;
      Query q=at==0?Query{Context,0x0C}:at==1?Query{Context,0x23}:at==2?Query{Did,0x1169}:at==3?Query{Did,0x116A}:at==4?Query{Did,0x10C2}:at==5?Query{Context,0x2C}:at==6?Query{Context,0x2D}:at==7?Query{Context,0x0D}:at==8?Query{Context,0x49}:at==9?Query{Did,0x115B}:at==10?Query{Did,0x115C}:Query{Did,0};
      if(at==11){for(unsigned i=0;i<8;++i){const auto d=Dids[5+slow++%8];if(has(d)){q.key=d;break;}}}
      if(q.kind==Did?has(q.key):obd.supported(uint8_t(q.key)))return q;
    }
    return {Did,0};
  }
};
