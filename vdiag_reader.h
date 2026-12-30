#pragma once
VagDiagPlan vdiagPlan;
VagDiagPlan::Query vdiagQuery={VagDiagPlan::Support,0};
bool vdiagWaiting=false,vdiagScanAnnounced=false;
unsigned vdiagPending=0,vdiagTimeouts=0;
char vdiagKey[7]={},vdiagPhase[8]={};
bool vdiagEmit(const char *line){if(emit(line))return true;++skippedUsb;finish("usb_backpressure");return false;}
void vdiagResult(const char *status,const twai_message_t *frame=nullptr,uint8_t nrc=0){
  const uint32_t now=millis();char data[17]={};const unsigned dlc=frame?frame->data_length_code:0;
  for(unsigned i=0;i<dlc;++i)snprintf(data+2*i,3,"%02X",frame->data[i]);
  char line[440];snprintf(line,sizeof(line),"{\"type\":\"vdiag_result\",\"q\":%lu,\"ms\":%lu,\"latencyMs\":%lu,\"request\":\"%s\",\"phase\":\"%s\",\"status\":\"%s\",\"nrc\":%u,\"pendingCount\":%u,\"id\":\"7E8\",\"rate\":500000,\"ext\":false,\"rtr\":false,\"dlc\":%u,\"data\":\"%s\"}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(now-captureStart),static_cast<unsigned long>(now-lastRequestAt),vdiagKey,vdiagPhase,status,nrc,vdiagPending,dlc,data);
  if(!vdiagEmit(line))return;
  vdiagWaiting=false;const bool ok=strcmp(status,"ok")==0,timeout=strcmp(status,"timeout")==0;
  if(ok){++sampleCount;vdiagTimeouts=0;}else if(timeout){++missingCount;++vdiagTimeouts;}else vdiagTimeouts=0;
  const bool probing=strcmp(vdiagPhase,"probe")==0;
  if(probing&&(ok||timeout||strcmp(status,"unsupported")==0||strcmp(status,"conditions")==0||strcmp(status,"length_mismatch")==0)){
    if(!vdiagPlan.probeResult(vdiagQuery.key,ok)){finish("vdiag_state");return;}
    if(vdiagTimeouts>=3)finish("vdiag_no_responses");
    return;
  }
  if(!ok)finish(nrc==0x33?"uds_access_denied":nrc==0x11||nrc==0x12?"uds_not_supported":nrc==0x7E||nrc==0x7F?"uds_session_not_supported":timeout?"vdiag_timeout":"vdiag_invalid");
}
bool sendVdiag(){
  if(!started||operation!=kVagDiag||vdiagWaiting)return false;
  if(vdiagPlan.live()&&!vdiagScanAnnounced){
    vdiagScanAnnounced=true;char line[120];snprintf(line,sizeof(line),"{\"type\":\"vdiag_scan_complete\",\"acceptedMask\":%u,\"ms\":%lu}",vdiagPlan.accepted,static_cast<unsigned long>(millis()-captureStart));if(!vdiagEmit(line))return false;
    if(!vdiagPlan.accepted){finish("vdiag_no_supported_dids");return false;}
  }
  vdiagQuery=vdiagPlan.next();if(!VagDiagPlan::allowed(vdiagQuery)){finish("vdiag_whitelist");return false;}
  const bool did=vdiagQuery.kind==VagDiagPlan::Did;
  strcpy(vdiagPhase,vdiagQuery.kind==VagDiagPlan::Support?"support":vdiagPlan.probing()?"probe":"live");
  twai_message_t f={};f.identifier=did?0x7E0:0x7DF;f.flags=TWAI_MSG_FLAG_SS;f.data_length_code=8;
  f.data[0]=did?3:2;f.data[1]=did?0x22:1;f.data[2]=did?uint8_t(vdiagQuery.key>>8):uint8_t(vdiagQuery.key);if(did)f.data[3]=uint8_t(vdiagQuery.key);
  if(did)snprintf(vdiagKey,sizeof(vdiagKey),"22%04X",vdiagQuery.key);else snprintf(vdiagKey,sizeof(vdiagKey),"01%02X",vdiagQuery.key);
  lastRequestAt=millis();++requestCount;vdiagPending=0;const auto err=twai_transmit(&f,0);txQueued=err==ESP_OK;txAcked=txFailed=false;vdiagWaiting=txQueued;
  char data[17];for(unsigned i=0;i<8;++i)snprintf(data+2*i,3,"%02X",f.data[i]);
  char line[350];snprintf(line,sizeof(line),"{\"type\":\"vdiag_request\",\"q\":%lu,\"ms\":%lu,\"request\":\"%s\",\"phase\":\"%s\",\"id\":\"%s\",\"ext\":false,\"dlc\":8,\"data\":\"%s\",\"singleShot\":true,\"queued\":%s}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(lastRequestAt-captureStart),vdiagKey,vdiagPhase,did?"7E0":"7DF",data,txQueued?"true":"false");
  if(!vdiagEmit(line))return false;if(!txQueued){errorEvent("vdiag_transmit",err);finish("queue_error");return false;}return true;
}
void vdiagResponse(const twai_message_t &f){
  if(!started||operation!=kVagDiag||!vdiagWaiting||f.identifier!=0x7E8||f.extd||f.rtr||f.data_length_code<1||f.data_length_code>8)return;
  const bool did=vdiagQuery.kind==VagDiagPlan::Did;const uint32_t age=millis()-lastRequestAt;
  if(age>=(vdiagPending?kUdsExchangeMs:did?kUdsReplyMs:kResponseMs))return;
  const auto *b=f.data;const unsigned n=b[0]&15,kind=b[0]>>4;
  if(kind!=0){if(kind==1&&did&&f.data_length_code>=5&&b[2]==0x62&&b[3]==uint8_t(vdiagQuery.key>>8)&&b[4]==uint8_t(vdiagQuery.key))vdiagResult("multiframe_unexpected",&f);return;}
  if(n==3&&f.data_length_code>=4&&b[1]==0x7F&&b[2]==(did?0x22:1)){
    if(b[3]==0x78&&did){if(++vdiagPending>3)vdiagResult("pending_limit",&f,0x78);return;}
    vdiagResult(did&&b[3]==0x31?"unsupported":did&&b[3]==0x22?"conditions":"negative",&f,b[3]);return;
  }
  const unsigned echo=did?3:2;if(f.data_length_code<echo+1||b[1]!=(did?0x62:0x41)||b[2]!=(did?uint8_t(vdiagQuery.key>>8):uint8_t(vdiagQuery.key))||(did&&b[3]!=uint8_t(vdiagQuery.key)))return;
  const unsigned bytes=did?VagDiagPlan::bytes(vdiagQuery.key):vdiagQuery.kind==VagDiagPlan::Support?4:InjectorStreamPlan::dataBytes(uint8_t(vdiagQuery.key));
  if(n!=echo+bytes||f.data_length_code<n+1){vdiagResult("length_mismatch",&f);return;}
  if(vdiagQuery.kind==VagDiagPlan::Support){
    const uint32_t mask=(uint32_t(b[3])<<24)|(uint32_t(b[4])<<16)|(uint32_t(b[5])<<8)|b[6];
    if(!vdiagPlan.obd.support(uint8_t(vdiagQuery.key),mask)){finish("vdiag_state");return;}
    char line[200];snprintf(line,sizeof(line),"{\"type\":\"vdiag_support\",\"q\":%lu,\"ms\":%lu,\"base\":\"%02X\",\"mask\":\"%08lX\",\"complete\":%s}",static_cast<unsigned long>(requestCount),static_cast<unsigned long>(millis()-captureStart),vdiagQuery.key,static_cast<unsigned long>(mask),vdiagPlan.obd.discovering?"false":"true");if(vdiagEmit(line))vdiagWaiting=false;return;
  }
  vdiagResult("ok",&f);
}
void startVdiag(){
  if(!injectorProbeReady()||vdiagIdentityMask!=15){emit("{\"type\":\"blocked\",\"reason\":\"Fresh exact 03L906018JC / 9978 / ASAM003004 identity required.\"}");return;}
  if(!beginDriver(kVagDiag,500000))return;vdiagPlan.reset();vdiagWaiting=false;vdiagScanAnnounced=false;vdiagPending=vdiagTimeouts=0;sendVdiag();statusEvent();
}
void pollVdiag(){
  if(!started||operation!=kVagDiag)return;const uint32_t now=millis();
  if(now-lastKeepalive>=kKeepaliveMs){finish("keepalive_timeout");return;}
  if(vdiagWaiting){const bool did=vdiagQuery.kind==VagDiagPlan::Did;if(now-lastRequestAt>=(vdiagPending?kUdsExchangeMs:did?kUdsReplyMs:kResponseMs))vdiagResult("timeout");}
  else if(now-lastRequestAt>=kRequestGapMs)sendVdiag();
}
