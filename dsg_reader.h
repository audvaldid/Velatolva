#pragma once
// Included after beginDriver/statusEvent/finish definitions in the sketch.
bool sendDsgFrame(){
  if(!started||operation!=kDsgIdentity||!dsg.active()||!dsg.due(millis()))return false;
  const auto wire=dsg.out;
  twai_message_t frame={};frame.identifier=wire.id;frame.flags=TWAI_MSG_FLAG_SS;frame.data_length_code=wire.size;
  memcpy(frame.data,wire.data,wire.size);
  esp_err_t err=twai_transmit(&frame,0);txQueued=err==ESP_OK;txAcked=txFailed=false;++requestCount;
  char data[17]={};constexpr char hex[]="0123456789ABCDEF";
  for(unsigned i=0;i<wire.size;i++){data[2*i]=hex[wire.data[i]>>4];data[2*i+1]=hex[wire.data[i]&15];}
  char line[350];snprintf(line,sizeof(line),"{\"type\":\"dsg_tx\",\"q\":%lu,\"ms\":%lu,\"kind\":\"%s\",\"id\":\"%03X\",\"ext\":false,\"dlc\":%u,\"data\":\"%s\",\"singleShot\":true,\"queued\":%s}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(millis()-captureStart),wire.kind,wire.id,wire.size,data,txQueued?"true":"false");
  if(!emit(line)){++skippedUsb;finish("usb_backpressure");return false;}
  if(!txQueued){errorEvent("dsg_transmit",err);finish("queue_error");return false;}
  dsg.sent(millis());return true;
}
void dsgResponse(const twai_message_t &frame){
  if(!started||operation!=kDsgIdentity||frame.extd||frame.rtr||frame.data_length_code>8)return;
  dsg.tick(millis());
  dsg.accept(frame.identifier,frame.data,frame.data_length_code,millis());
}
void startDsg(){
  if(!beginDriver(kDsgIdentity,500000))return;
  dsg.start(millis());sendDsgFrame();statusEvent();
}
void pollDsg(){
  if(!started||operation!=kDsgIdentity)return;
  if(millis()-lastKeepalive>=kKeepaliveMs){finish("keepalive_timeout");return;}
  dsg.tick(millis());
  if(dsg.phase==DsgIdentity::Done){
    char payload[DsgIdentity::Capacity*2+1]={};constexpr char hex[]="0123456789ABCDEF";
    // Only complete, length-checked identification/negative messages are exported as payload.
    const unsigned length=dsg.used==dsg.length?dsg.length:0;
    for(unsigned i=0;i<length;i++){payload[2*i]=hex[dsg.payload[i]>>4];payload[2*i+1]=hex[dsg.payload[i]&15];}
    char line[1350];snprintf(line,sizeof(line),"{\"type\":\"dsg_result\",\"module\":\"02\",\"protocol\":\"TP20_KWP2000\",\"ms\":%lu,\"status\":\"%s\",\"reason\":\"%s\",\"nrc\":%u,\"payload\":\"%s\",\"txId\":\"%03X\",\"rxId\":\"300\",\"closeAck\":%s,\"identified\":%s}",static_cast<unsigned long>(millis()-captureStart),dsg.status,dsg.reason,dsg.nrc,payload,dsg.txId,dsg.closeAck?"true":"false",dsg.identified?"true":"false");
    const char *reason=dsg.reason;
    if(!emit(line)){++skippedUsb;finish("usb_backpressure");return;}
    finish(reason);return;
  }
  sendDsgFrame();
}
