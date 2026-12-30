#pragma once
#include <stdint.h>
#include <string.h>

// Narrow TP2.0/KWP2000 identification client. No generic payload/send API.
// Wire description: https://jazdw.net/tp20 (community documentation).
// Only module02, fixed receive300, negotiated tester TX740..77F, session1089,
// identification1A9B, transport ACK/parameters/disconnect. Never retransmit.
struct DsgIdentity {
  static constexpr unsigned Capacity=512;
  static constexpr uint32_t WindowMs=15000, ReplyMs=1000, ExchangeMs=5000;
  enum Phase:uint8_t {Idle,Setup,Parameters,Session,Identity,Closing,Done};
  struct Wire {uint16_t id=0;uint8_t size=0,data[8]={};const char *kind="";} out;
  Phase phase=Idle;
  uint16_t txId=0,rxId=0x300,length=0,used=0;
  uint8_t payload[Capacity]={},txSeq=0,rxSeq=0,nrc=0,pendingCount=0,blockCount=0;
  bool pending=false,channel=false,awaitAck=false,receiving=false,closeAck=false,identified=false,afterAck=false;
  uint32_t began=0,stageAt=0,lastRx=0,lastTx=0,exchangeAt=0,ackAt=0,minGap=5,ackMs=100;
  unsigned sentCount=0,relevantCount=0;
  const char *status="not_read",*reason="not_started";
  bool active()const{return phase!=Idle&&phase!=Done;}
  const char *stage()const{return phase==Setup?"setup":phase==Parameters?"parameters":phase==Session?"session":phase==Identity?"identity":phase==Closing?"closing":"done";}
  static uint32_t timing(uint8_t x){static const uint32_t units[]={1,10,100,1000};return (units[x>>6]*(x&63)+9)/10;}
  void end(const char *s,const char *why){status=s;reason=why;phase=Done;pending=false;receiving=false;awaitAck=false;}
  void queue(uint16_t id,const uint8_t *b,uint8_t n,const char *kind){
    if(pending){end("invalid","overlapping_tx");return;}
    out={};out.id=id;out.size=n;out.kind=kind;memcpy(out.data,b,n);pending=true;
  }
  void start(uint32_t now){
    *this=DsgIdentity();began=stageAt=lastRx=lastTx=now;phase=Setup;status="running";reason="waiting_setup";
    const uint8_t b[]={0x02,0xC0,0,0x10,0,0x03,0x01};queue(0x200,b,7,"setup");
  }
  bool due(uint32_t now)const{return pending&&(sentCount==0||now-lastTx>=minGap);}
  void sent(uint32_t now){
    if(!pending)return;
    const char *kind=out.kind;pending=false;lastTx=now;++sentCount;
    if(strcmp(kind,"setup")==0||strcmp(kind,"parameters")==0)stageAt=lastRx=now;
    if(strcmp(kind,"session")==0||strcmp(kind,"identity")==0){
      txSeq=(txSeq+1)&15;awaitAck=true;ackAt=exchangeAt=stageAt=lastRx=now;
      length=used=0;receiving=false;pendingCount=0;
    }
    if(strcmp(kind,"ack")==0&&afterAck){afterAck=false;completeMessage(now);}
    if(strcmp(kind,"disconnect")==0)stageAt=now;
  }
  void diagnostic(uint32_t now){
    const uint8_t b[]={uint8_t(0x10|txSeq),0,2,uint8_t(phase==Session?0x10:0x1A),uint8_t(phase==Session?0x89:0x9B)};
    queue(txId,b,5,phase==Session?"session":"identity");stageAt=now;
  }
  void disconnect(uint32_t now){phase=Closing;stageAt=now;const uint8_t b[]={0xA8};queue(txId,b,1,"disconnect");}
  void completeMessage(uint32_t now){
    receiving=false;
    if(length==3&&payload[0]==0x7F&&payload[1]==(phase==Session?0x10:0x1A)){
      nrc=payload[2];
      if(nrc==0x78){if(++pendingCount>3){end("pending_limit","too_many_pending");return;}length=used=0;lastRx=now;return;}
      status="negative";reason=phase==Session?"session_refused":"identification_refused";disconnect(now);return;
    }
    if(phase==Session&&length==2&&payload[0]==0x50&&payload[1]==0x89){phase=Identity;stageAt=now;diagnostic(now);return;}
    if(phase==Identity&&length>=3&&payload[0]==0x5A&&payload[1]==0x9B){nrc=0;identified=true;status="ok";reason="identity_read";disconnect(now);return;}
    end("invalid","wrong_kwp_reply");
  }
  void accept(uint16_t id,const uint8_t *b,uint8_t n,uint32_t now){
    if(!active()||n==0||n>8)return;
    if(phase==Setup){
      if(id!=0x202)return;
      if(++relevantCount>128){end("invalid","frame_limit");return;}
      if(pending||n!=7||b[0]!=0||b[6]!=1){end("invalid","invalid_setup_reply");return;}
      if(b[1]>=0xD6&&b[1]<=0xD8){nrc=b[1];end("refused","channel_refused");return;}
      const uint16_t rx=uint16_t(b[2])|(uint16_t(b[3])<<8),tx=uint16_t(b[4])|(uint16_t(b[5])<<8);
      if(b[1]!=0xD0||rx!=0x300||tx<0x740||tx>0x77F){end("invalid","unsupported_channel_ids");return;}
      txId=tx;channel=true;phase=Parameters;stageAt=now;
      const uint8_t p[]={0xA0,0x0F,0x8A,0xFF,0x32,0xFF};queue(txId,p,6,"parameters");return;
    }
    if(id!=rxId)return;
    if(++relevantCount>128){end("invalid","frame_limit");return;}
    if(b[0]==0xA8&&n==1){
      if(phase==Closing&&!pending){closeAck=true;end(status,reason);}else end("interrupted","peer_disconnect");return;
    }
    if(phase==Parameters){
      const uint32_t t1=n==6?timing(b[2]):0,t3=n==6?timing(b[4]):0;
      if(pending||n!=6||b[0]!=0xA1||b[1]<1||b[1]>16||b[3]!=0xFF||b[5]!=0xFF||t1<10||t1>1500||t3>20||t1<=4*t3){end("invalid","unsupported_parameters");return;}
      ackMs=t1;minGap=t3>1?t3:1;phase=Session;diagnostic(now);return;
    }
    if(phase==Closing)return;
    if(phase!=Session&&phase!=Identity)return;
    if(b[0]==0xA3&&n==1){const uint8_t p[]={0xA1,0x0F,0x8A,0xFF,0x32,0xFF};queue(txId,p,6,"channel_test_reply");return;}
    const uint8_t op=b[0]>>4,seq=b[0]&15;
    if(op==0xB&&n==1){if(!awaitAck||seq!=txSeq){end("invalid","wrong_ack_sequence");return;}awaitAck=false;return;}
    if(op==9&&n==1){end("interrupted","peer_not_ready");return;}
    if(op>3){end("invalid","unexpected_channel_control");return;}
    if(awaitAck||pending||seq!=rxSeq){end("invalid","unexpected_data_sequence");return;}
    const bool last=op==1||op==3,wantsAck=op==0||op==1;
    unsigned offset=1;
    if(!receiving){
      if(n<5){end("invalid","short_first_packet");return;}
      length=(uint16_t(b[1])<<8)|b[2];used=0;offset=3;blockCount=0;
      if(length<2||length>Capacity){end("invalid","payload_length");return;}receiving=true;
    }
    const unsigned count=n-offset;
    if(count==0||used+count>length||(!last&&(n!=8||used+count>=length))||(last&&used+count!=length)){
      end("invalid","packet_length");return;
    }
    memcpy(payload+used,b+offset,count);used+=count;rxSeq=(rxSeq+1)&15;lastRx=now;++blockCount;
    if(blockCount>15||(!wantsAck&&blockCount==15&&!last)){end("invalid","block_limit");return;}
    if(wantsAck){const uint8_t ack[]={uint8_t(0xB0|rxSeq)};afterAck=last;blockCount=0;queue(txId,ack,1,"ack");}
    else if(last)completeMessage(now);
  }
  void tick(uint32_t now){
    if(!active())return;
    if(now-began>=WindowMs){end("timeout","total_timeout");return;}
    if(sentCount>=96){end("invalid","tx_limit");return;}
    if(phase==Closing){if(!pending&&now-stageAt>=300){reason=identified?"identity_read_close_timeout":reason;end(status,reason);}return;}
    if(pending){if(now-lastTx>1500)end("timeout","tx_schedule_timeout");return;}
    if(phase==Setup||phase==Parameters){if(now-stageAt>=ReplyMs)end("timeout",phase==Setup?"no_setup_reply":"no_parameter_reply");return;}
    if(awaitAck&&now-ackAt>=ackMs){end("timeout","no_transport_ack");return;}
    if(now-exchangeAt>=ExchangeMs){end("timeout","exchange_timeout");return;}
    if(now-lastRx>=(receiving?500:ReplyMs))end("timeout",receiving?"incomplete_reply":"no_kwp_reply");
  }
};
