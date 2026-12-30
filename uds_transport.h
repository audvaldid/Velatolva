#pragma once
#include <stdint.h>
#include <stddef.h>

// One bounded classic-CAN ISO-TP reply to a fixed read request.
// This has no OBD DTC count-byte assumption. Caller filters CAN ID/flags/time.
struct UdsTransport {
  enum Result { Ignore, Progress, FlowControl, Complete, Negative, Pending, Invalid };
  static constexpr size_t Capacity=512;
  uint8_t payload[Capacity]={}, request[3]={};
  uint16_t length=0,used=0;
  uint8_t sequence=1,nrc=0;
  bool active=false,complete=false;
  static bool allowed(const uint8_t *r){
    if(r[0]==0x19)return (r[1]==1||r[1]==2)&&r[2]==0xFF;
    if(r[0]==0x24){const uint16_t did=(uint16_t(r[1])<<8)|r[2];return did==0x10FF||did==0x1105||did==0x1100||did==0x1104;}
    if(r[0]!=0x22)return false;
    const uint16_t did=(uint16_t(r[1])<<8)|r[2];
    return did==0xF187||did==0xF189||did==0xF190||did==0xF19E||did==0xF1A2||did==0x10FF||did==0x1105||did==0x1100||did==0x1104;
  }
  bool reset(const uint8_t *r){
    length=used=0;sequence=1;nrc=0;active=complete=false;
    if(!allowed(r)){request[0]=request[1]=request[2]=0;return false;}
    for(unsigned i=0;i<3;++i)request[i]=r[i];
    return true;
  }
  bool matches(const uint8_t *p,size_t n)const{
    if(n<2||p[0]!=uint8_t(request[0]+0x40)||p[1]!=request[1])return false;
    return (request[0]!=0x22&&request[0]!=0x24)||(n>=3&&p[2]==request[2]);
  }
  bool validLength(size_t n)const{
    // Preserve the opaque scaling record. No grammar/units are inferred here.
    if(request[0]==0x24)return n>=4&&n<=Capacity;
    if(request[0]==0x22){const uint16_t did=(uint16_t(request[1])<<8)|request[2];return did==0x10FF||did==0x1105||did==0x1100||did==0x1104?n==5:n>=4&&n<=Capacity;}
    if(request[1]==1)return n==6;
    return n>=3&&n<=Capacity&&(n-3)%4==0;
  }
  bool validPayload()const{
    if(!matches(payload,length)||!validLength(length))return false;
    if(request[0]==0x19&&request[1]==2){
      for(unsigned i=3;i<length;i+=4){
        if((payload[i]|payload[i+1]|payload[i+2])==0)return false;
        if((payload[i+3]&payload[2])==0)return false;
      }
    }
    return true;
  }
  Result accept(const uint8_t *b,size_t dlc){
    if(!allowed(request)||complete||dlc<1||dlc>8)return Ignore;
    const unsigned kind=b[0]>>4;
    if(kind==0){
      const unsigned n=b[0]&15;
      if(dlc<2)return Ignore;
      if(b[1]==0x7F){
        if(dlc<4||n!=3||b[2]!=request[0])return Ignore;
        if(active)return Invalid;
        nrc=b[3];return nrc==0x78?Pending:Negative;
      }
      if(!matches(b+1,dlc-1))return Ignore;
      if(active||n<2||n>7||dlc<n+1||!validLength(n))return Invalid;
      length=used=n;for(unsigned i=0;i<n;++i)payload[i]=b[i+1];
      if(!validPayload())return Invalid;
      nrc=0;complete=true;return Complete;
    }
    if(kind==1){
      if(dlc<4||!matches(b+2,dlc-2))return Ignore;
      const unsigned total=((b[0]&15)<<8)|b[1];
      if(active||dlc!=8||total<=7||!validLength(total))return Invalid;
      length=total;used=6;sequence=1;active=true;nrc=0;
      for(unsigned i=0;i<6;++i)payload[i]=b[i+2];
      return FlowControl;
    }
    if(kind==2&&active){
      if((b[0]&15)!=sequence)return Invalid;
      const unsigned remaining=length-used,take=remaining<7?remaining:7;
      if(dlc<take+1)return Invalid;
      for(unsigned i=0;i<take;++i)payload[used++]=b[i+1];
      sequence=(sequence+1)&15;
      if(used==length){active=false;if(!validPayload())return Invalid;complete=true;return Complete;}
      return Progress;
    }
    return Ignore;
  }
};
