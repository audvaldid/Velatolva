#pragma once
// Included after common driver/stop helpers. Only fixed read PDUs are emitted.
unsigned vagRequestLimit(){return operation==kVagScaling?4:operation==kVagInjectors?4:operation==kVagIdentity?5:operation==kVagFaults?2:0;}
const uint8_t *vagRequest(){return operation==kVagScaling?kVagScalingRequests[udsIndex]:operation==kVagInjectors?kVagInjectorRequests[udsIndex]:operation==kVagIdentity?kVagIdentityRequests[udsIndex]:kVagFaultRequests[udsIndex];}
void vagRequestHex(char *out){const uint8_t *r=vagRequest();snprintf(out,7,"%02X%02X%02X",r[0],r[1],r[2]);}

bool sendVagFrame(bool flowControl){
  if(!started||!vagActive()||udsIndex>=vagRequestLimit())return false;
  const uint8_t *r=vagRequest();
  if(!UdsTransport::allowed(r))return false;
  if(flowControl?(!udsWaiting||!uds.active||udsFlowSent):udsWaiting)return false;
  twai_message_t request={};request.identifier=0x7E0;request.flags=TWAI_MSG_FLAG_SS;request.data_length_code=8;
  char key[7],data[17];vagRequestHex(key);
  if(flowControl){request.data[0]=0x30;request.data[2]=0x0A;strcpy(data,"30000A0000000000");}
  else{
    if(!uds.reset(r))return false;
    request.data[0]=3;for(unsigned i=0;i<3;++i)request.data[i+1]=r[i];
    snprintf(data,sizeof(data),"03%s00000000",key);
    ++requestCount;lastRequestAt=udsLastFrame=millis();udsPendingCount=0;
  }
  esp_err_t err=twai_transmit(&request,0);txQueued=err==ESP_OK;txAcked=txFailed=false;
  if(flowControl)udsFlowSent=txQueued;else {udsWaiting=txQueued;udsFlowSent=false;}
  char line[340];
  snprintf(line,sizeof(line),"{\"type\":\"%s\",\"task\":\"%s\",\"q\":%lu,\"request\":\"%s\",\"ms\":%lu,\"id\":\"7E0\",\"ext\":false,\"dlc\":8,\"data\":\"%s\",\"singleShot\":true,\"queued\":%s}",flowControl?"uds_flow":"uds_request",vagTask(),static_cast<unsigned long>(requestCount),key,static_cast<unsigned long>(millis()-captureStart),data,txQueued?"true":"false");
  if(!emit(line)){++skippedUsb;finish("usb_backpressure");return false;}
  if(!txQueued){errorEvent("uds_transmit",err);finish("queue_error");return false;}
  return true;
}

void rememberInjectorIdentity(){
  if(operation!=kVagIdentity||uds.length<4)return;
  const unsigned n=uds.length-3;const uint8_t *value=uds.payload+3;
  unsigned clean=n;while(clean&&(value[clean-1]==0||value[clean-1]==32))--clean;
  const uint16_t did=(uint16_t(uds.request[1])<<8)|uds.request[2];
  if(did==0xF187&&clean==11&&memcmp(value,"03L906018JC",11)==0)vdiagIdentityMask|=1;
  if(did==0xF189&&clean==4&&memcmp(value,"9978",4)==0)vdiagIdentityMask|=2;
  if(did==0xF19E&&clean==25&&memcmp(value,"EV_ECM20TDI01103L906018JC",25)==0)vdiagIdentityMask|=4;
  if(did==0xF1A2&&clean==6&&memcmp(value,"003004",6)==0)vdiagIdentityMask|=8;
  if(uds.request[1]==0xF1&&uds.request[2]==0x87&&n>=6&&memcmp(value,"03L906",6)==0)injectorIdentityMask|=1;
  if(uds.request[1]==0xF1&&uds.request[2]==0x9E&&n>=11&&memcmp(value,"EV_ECM20TDI",11)==0)injectorIdentityMask|=2;
  if(uds.request[1]==0xF1&&uds.request[2]==0x89){bool text=n>0;for(unsigned j=0;j<n;++j)if(value[j]&& (value[j]<32||value[j]>126))text=false;if(text&&value[0]>=33)injectorIdentityMask|=4;}
}
void vagResult(const char *status){
  if(strcmp(status,"ok")==0)rememberInjectorIdentity();
  char payload[UdsTransport::Capacity*2+1]={},key[7];vagRequestHex(key);
  if(uds.complete){constexpr char hex[]="0123456789ABCDEF";for(unsigned i=0;i<uds.length;++i){payload[2*i]=hex[uds.payload[i]>>4];payload[2*i+1]=hex[uds.payload[i]&15];}}
  char line[1330];
  snprintf(line,sizeof(line),"{\"type\":\"uds_result\",\"task\":\"%s\",\"q\":%lu,\"request\":\"%s\",\"ecu\":\"7E8\",\"ms\":%lu,\"status\":\"%s\",\"nrc\":%u,\"pendingCount\":%u,\"payload\":\"%s\"}",vagTask(),static_cast<unsigned long>(requestCount),key,static_cast<unsigned long>(millis()-captureStart),status,uds.nrc,udsPendingCount,payload);
  if(!emit(line)){++skippedUsb;finish("usb_backpressure");return;}
  udsWaiting=false;uds.active=false;
  if(strcmp(status,"negative")==0&&(uds.nrc==0x11||uds.nrc==0x33)){finish(uds.nrc==0x11?"uds_not_supported":"uds_access_denied");return;}
  if(operation==kVagScaling&&strcmp(status,"negative")==0&&(uds.nrc==0x7E||uds.nrc==0x7F)){finish("uds_session_not_supported");return;}
  if(strcmp(status,"timeout")==0){++missingCount;finish("uds_no_response");return;}
  if(strcmp(status,"incomplete")==0){++missingCount;finish("uds_incomplete");return;}
  if(strcmp(status,"invalid")==0){finish("uds_invalid");return;}
  if(strcmp(status,"pending_limit")==0||strcmp(status,"pending_timeout")==0){++missingCount;finish(status);return;}
  ++udsIndex;
  if(udsIndex>=vagRequestLimit())finish("vag_complete");
}

void vagResponse(const twai_message_t &frame){
  if(!vagActive()||!udsWaiting||frame.extd||frame.rtr||frame.identifier!=0x7E8||frame.data_length_code>8)return;
  const uint32_t now=millis();
  if(now-lastRequestAt>=kUdsExchangeMs)return;
  if(uds.active){if(!udsFlowSent||now-udsLastFrame>=kUdsFrameMs)return;}
  else if(!udsPendingCount&&now-lastRequestAt>=kUdsReplyMs)return;
  const auto result=uds.accept(frame.data,frame.data_length_code);
  if(result==UdsTransport::FlowControl){udsLastFrame=now;sendVagFrame(true);}
  else if(result==UdsTransport::Progress)udsLastFrame=now;
  else if(result==UdsTransport::Complete)vagResult("ok");
  else if(result==UdsTransport::Negative)vagResult("negative");
  else if(result==UdsTransport::Invalid)vagResult("invalid");
  else if(result==UdsTransport::Pending){
    ++udsPendingCount;udsLastFrame=now;
    if(udsPendingCount>kUdsMaxPending){vagResult("pending_limit");return;}
    char key[7],line[220];vagRequestHex(key);
    snprintf(line,sizeof(line),"{\"type\":\"uds_pending\",\"task\":\"%s\",\"q\":%lu,\"request\":\"%s\",\"ms\":%lu,\"pendingCount\":%u}",vagTask(),static_cast<unsigned long>(requestCount),key,static_cast<unsigned long>(now-captureStart),udsPendingCount);
    if(!emit(line)){++skippedUsb;finish("usb_backpressure");}
  }
}

void startVag(uint8_t requestedOperation){
  if(requestedOperation!=kVagIdentity&&requestedOperation!=kVagFaults&&requestedOperation!=kVagInjectors&&requestedOperation!=kVagScaling)return;
  if(requestedOperation==kVagInjectors&&!injectorProbeReady()){emit("{\"type\":\"blocked\",\"reason\":\"Read a fresh matching 03L906 / EV_ECM20TDI engine identity before injector candidate probe.\"}");return;}
  if(requestedOperation==kVagScaling&&!injectorProbeReady()){emit("{\"type\":\"blocked\",\"reason\":\"Read a fresh matching engine identity before fixed 0x24 scaling probe.\"}");return;}
  if(requestedOperation==kVagIdentity&&!installed&&!started){injectorIdentityMask=0;vdiagIdentityMask=0;injectorIdentityComplete=false;}
  if(!beginDriver(requestedOperation,500000))return;
  sendVagFrame(false);statusEvent();
}

void pollVag(){
  if(!started||!vagActive())return;
  const uint32_t now=millis();
  if(now-lastKeepalive>=kKeepaliveMs){finish("keepalive_timeout");return;}
  if(now-captureStart>=(operation==kVagScaling||operation==kVagInjectors?21000:operation==kVagIdentity?kVagIdentityMs:kVagFaultsMs)){finish("timeout");return;}
  if(udsWaiting){
    if(now-lastRequestAt>=kUdsExchangeMs)vagResult(uds.active?"incomplete":udsPendingCount?"pending_timeout":"timeout");
    else if(uds.active&&now-udsLastFrame>=kUdsFrameMs)vagResult("incomplete");
    else if(!uds.active&&!udsPendingCount&&now-lastRequestAt>=kUdsReplyMs)vagResult("timeout");
  }else if(now-lastRequestAt>=kRequestGapMs)sendVagFrame(false);
}
