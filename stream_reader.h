#pragma once
// Uses the same physical driver, stop/error handling, keepalive and250ms gap.
InjectorStreamPlan streamPlan;
InjectorStreamPlan::Query streamQuery={InjectorStreamPlan::Support,0};
UdsTransport streamUds;
bool streamWaiting=false;
unsigned streamPending=0;
char streamKey[7]={};

bool sendStream(){
  if(!started||operation!=kInjectorStream||streamWaiting)return false;
  streamQuery=streamPlan.next();
  if(!InjectorStreamPlan::allowed(streamQuery)){finish("stream_whitelist");return false;}
  const bool inj=streamQuery.kind==InjectorStreamPlan::Injector;
  twai_message_t frame={};frame.identifier=inj?0x7E0:0x7DF;frame.flags=TWAI_MSG_FLAG_SS;frame.data_length_code=8;
  if(inj){uint8_t r[3]={0x22,uint8_t(streamQuery.key>>8),uint8_t(streamQuery.key)};if(!streamUds.reset(r)){finish("stream_whitelist");return false;}frame.data[0]=3;frame.data[1]=r[0];frame.data[2]=r[1];frame.data[3]=r[2];snprintf(streamKey,sizeof(streamKey),"22%04X",streamQuery.key);}
  else{frame.data[0]=2;frame.data[1]=1;frame.data[2]=uint8_t(streamQuery.key);snprintf(streamKey,sizeof(streamKey),"01%02X",streamQuery.key);}
  // Freeze the request-start clock used by response latency before transmit/logging.
  lastRequestAt=millis();streamPending=0;++requestCount;
  const esp_err_t err=twai_transmit(&frame,0);txQueued=err==ESP_OK;txAcked=txFailed=false;streamWaiting=txQueued;
  char data[17];for(unsigned i=0;i<8;++i)snprintf(data+2*i,3,"%02X",frame.data[i]);
  char line[330];snprintf(line,sizeof(line),"{\"type\":\"stream_request\",\"q\":%lu,\"ms\":%lu,\"kind\":\"%s\",\"request\":\"%s\",\"id\":\"%s\",\"ext\":false,\"dlc\":8,\"data\":\"%s\",\"singleShot\":true,\"queued\":%s}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(lastRequestAt-captureStart),inj?"injector":streamQuery.kind==InjectorStreamPlan::Support?"support":"context",streamKey,inj?"7E0":"7DF",data,txQueued?"true":"false");
  if(!emit(line)){++skippedUsb;finish("usb_backpressure");return false;}
  if(!txQueued){errorEvent("stream_transmit",err);finish("queue_error");return false;}
  return true;
}
void streamFailure(const char *reason,uint8_t nrc=0){
  char line[240];snprintf(line,sizeof(line),"{\"type\":\"stream_failure\",\"q\":%lu,\"ms\":%lu,\"request\":\"%s\",\"reason\":\"%s\",\"nrc\":%u}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(millis()-captureStart),streamKey,reason,nrc);emit(line);
  if(strcmp(reason,"stream_timeout")==0||strcmp(reason,"pending_timeout")==0)++missingCount;
  finish(reason);
}
void streamResponse(const twai_message_t &frame){
  if(!started||operation!=kInjectorStream||!streamWaiting||frame.identifier!=0x7E8||frame.extd||frame.rtr||frame.data_length_code<1||frame.data_length_code>8)return;
  const uint32_t now=millis(),age=now-lastRequestAt;
  const bool inj=streamQuery.kind==InjectorStreamPlan::Injector;
  if(age>=(inj?kUdsExchangeMs:kResponseMs)||(!streamPending&&age>=(inj?kUdsReplyMs:kResponseMs)))return;
  const auto *b=frame.data;
  if(inj){
    const auto result=streamUds.accept(b,frame.data_length_code);
    if(result==UdsTransport::Pending){if(++streamPending>kUdsMaxPending)streamFailure("pending_limit",0x78);return;}
    if(result==UdsTransport::Negative){streamFailure("stream_negative",streamUds.nrc);return;}
    if(result==UdsTransport::Invalid||result==UdsTransport::FlowControl){streamFailure("stream_invalid");return;}
    if(result!=UdsTransport::Complete)return;
  }else{
    if(frame.data_length_code>=4&&b[0]==3&&b[1]==0x7F&&b[2]==1){streamFailure("stream_negative",b[3]);return;}
    if(frame.data_length_code<3||b[1]!=0x41||b[2]!=streamQuery.key)return;
    const unsigned bytes=streamQuery.kind==InjectorStreamPlan::Support?4:InjectorStreamPlan::dataBytes(uint8_t(streamQuery.key));
    if(b[0]!=bytes+2||frame.data_length_code<bytes+3){streamFailure("stream_invalid");return;}
    if(streamQuery.kind==InjectorStreamPlan::Support){
      const uint32_t mask=(uint32_t(b[3])<<24)|(uint32_t(b[4])<<16)|(uint32_t(b[5])<<8)|b[6];
      if(!streamPlan.support(uint8_t(streamQuery.key),mask)){streamFailure("stream_invalid");return;}
      char line[230];snprintf(line,sizeof(line),"{\"type\":\"stream_support\",\"q\":%lu,\"ms\":%lu,\"base\":\"%02X\",\"mask\":\"%08lX\",\"complete\":%s}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(now-captureStart),streamQuery.key,static_cast<unsigned long>(mask),streamPlan.discovering?"false":"true");
      if(!emit(line)){++skippedUsb;finish("usb_backpressure");return;}streamWaiting=false;return;
    }
  }
  char data[17];for(unsigned i=0;i<frame.data_length_code;++i)snprintf(data+2*i,3,"%02X",b[i]);
  char line[360];snprintf(line,sizeof(line),"{\"type\":\"stream_sample\",\"q\":%lu,\"ms\":%lu,\"latencyMs\":%lu,\"kind\":\"%s\",\"request\":\"%s\",\"id\":\"7E8\",\"rate\":500000,\"ext\":false,\"rtr\":false,\"dlc\":%u,\"data\":\"%s\"}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(now-captureStart),static_cast<unsigned long>(age),inj?"injector":"context",streamKey,frame.data_length_code,data);
  if(!emit(line)){++skippedUsb;finish("usb_backpressure");return;}
  ++sampleCount;streamWaiting=false;
}
void startStream(){
  if(!injectorProbeReady()){emit("{\"type\":\"blocked\",\"reason\":\"Read a fresh matching engine identity before continuous injector candidate reads.\"}");return;}
  if(!beginDriver(kInjectorStream,500000))return;
  streamPlan.reset();streamWaiting=false;streamPending=0;
  sendStream();statusEvent();
}
void pollStream(){
  if(!started||operation!=kInjectorStream)return;
  const uint32_t now=millis();
  if(now-lastKeepalive>=kKeepaliveMs){finish("keepalive_timeout");return;}
  if(streamWaiting){
    const bool inj=streamQuery.kind==InjectorStreamPlan::Injector;
    if(now-lastRequestAt>=(streamPending?kUdsExchangeMs:inj?kUdsReplyMs:kResponseMs))streamFailure(streamPending?"pending_timeout":"stream_timeout");
  }else if(now-lastRequestAt>=kRequestGapMs)sendStream();
}
