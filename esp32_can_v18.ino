// Existing ESP32 + MCP2562FD: Mode01 live data and engine OBD DTC reads.
// Fixed reads and conditional ISO-TP flow control; no clearing or TX retries.
#include <Arduino.h>
#include "driver/gpio.h"
#include "driver/twai.h"
#include "esp_err.h"
#include "dtc_transport.h"
#include "uds_transport.h"
#include "dsg_transport.h"
#include "stream_plan.h"
#include "vdiag_plan.h"

#if !defined(CONFIG_IDF_TARGET_ESP32)
#error "Select the classic ESP32 Dev Module for this board."
#endif

constexpr gpio_num_t kTx = GPIO_NUM_4, kRx = GPIO_NUM_5, kStby = GPIO_NUM_18;
constexpr uint32_t kListenMs = 30000, kProbeMs = 2000, kScanMs = 5000;
constexpr uint32_t kRequestGapMs = 250, kResponseMs = 500, kKeepaliveMs = 2500;
constexpr uint8_t kIdle = 0, kListen = 1, kProbe = 2, kLive = 3, kScan = 4;
constexpr uint8_t kDtc = 5, kDtcServices[] = {0x03,0x07,0x0A};
constexpr uint32_t kDtcReplyMs=1000, kDtcFrameMs=500, kDtcServiceMs=5000, kDtcScanMs=16000;
DtcTransport dtc;
unsigned dtcIndex=0;
uint32_t dtcLastFrame=0;
bool dtcWaiting=false, dtcFlowSent=false;
constexpr uint8_t kVagIdentity=6,kVagFaults=7;
constexpr uint8_t kVagInjectors=8;
constexpr uint8_t kVagScaling=10;
constexpr uint8_t kInjectorStream=11,kVagDiag=12;
uint8_t vdiagIdentityMask=0;
constexpr uint8_t kVagScalingRequests[][3]={{0x24,0x10,0xFF},{0x24,0x11,0x05},{0x24,0x11,0x00},{0x24,0x11,0x04}};
constexpr uint8_t kDsgIdentity=9;
DsgIdentity dsg;
constexpr uint8_t kVagInjectorRequests[][3]={{0x22,0x10,0xFF},{0x22,0x11,0x05},{0x22,0x11,0x00},{0x22,0x11,0x04}};
uint8_t injectorIdentityMask=0;
bool injectorIdentityComplete=false;
uint32_t injectorIdentityAt=0;
constexpr uint8_t kVagIdentityRequests[][3]={{0x22,0xF1,0x87},{0x22,0xF1,0x89},{0x22,0xF1,0x90},{0x22,0xF1,0x9E},{0x22,0xF1,0xA2}};
constexpr uint8_t kVagFaultRequests[][3]={{0x19,0x01,0xFF},{0x19,0x02,0xFF}};
constexpr uint32_t kUdsReplyMs=1000,kUdsFrameMs=500,kUdsExchangeMs=5000,kVagIdentityMs=26000,kVagFaultsMs=11000;
constexpr unsigned kUdsMaxPending=3;
UdsTransport uds;
unsigned udsIndex=0,udsPendingCount=0;
uint32_t udsLastFrame=0;
bool udsWaiting=false,udsFlowSent=false;
constexpr uint8_t kLivePids[] = {0x04,0x05,0x0B,0x0C,0x0D,0x0F,0x10,0x11,0x1F,0x23,0x2C,0x2D,0x2F,0x33,0x3C,0x3E,0x42,0x46,0x49,0x4A,0x59,0x5A,0x5C,0x5D,0x5E,0x61,0x62,0x63};
constexpr uint8_t kBasicPids[] = {0x04,0x05,0x0B,0x0C,0x0D,0x0F,0x10,0x11,0x1F};
constexpr uint8_t kRailPids[] = {0x0C,0x23,0x59,0x2C,0x2D,0x10,0x0B,0x04,0x05};
bool installed = false, started = false, infoKnown = false;
uint8_t operation = kIdle;
bool supportKnown = false, waiting = false, discovering = false;
uint32_t supportMasks[4] = {};
bool knownGroups[4] = {};
unsigned discoveryGroup = 0, dataIndex = 0;
char profile = 'e';
uint32_t lastRequestAt = 0, lastKeepalive = 0, refreshMs = 6000;
uint32_t requestCount = 0, sampleCount = 0, missingCount = 0;
unsigned scheduleIndex = 0, consecutiveMissing = 0;
uint8_t pendingPid = 0;
bool txQueued = false, txAcked = false, txFailed = false;
uint32_t rate = 500000, captureStart = 0, lastStatus = 0, elapsed = 0;
uint32_t seen = 0, forwarded = 0, skippedUsb = 0;
twai_status_info_t lastInfo = {};

bool injectorProbeReady(){return injectorIdentityComplete&&injectorIdentityMask==7&&millis()-injectorIdentityAt<120000;}
bool vagActive() { return operation==kVagIdentity||operation==kVagFaults||operation==kVagInjectors||operation==kVagScaling; }
const char *vagTask(){return operation==kVagIdentity?"identity":operation==kVagFaults?"faults":operation==kVagInjectors?"injectors":operation==kVagScaling?"scaling":"none";}
bool activeTx() { return operation == kVagDiag || operation == kInjectorStream || operation == kDsgIdentity || operation == kProbe || operation == kLive || operation == kScan || operation == kDtc || vagActive(); }
const char *modeName() { return !started ? "STANDBY" : operation==kVagDiag?"VAG_DIAG":operation==kInjectorStream?"INJECTOR_STREAM":operation==kDsgIdentity?"DSG_ID":operation==kVagScaling?"UDS_SCALING":operation==kVagInjectors?"UDS_INJECTORS":operation==kVagIdentity?"UDS_ID":operation==kVagFaults?"UDS_FAULTS":operation == kDtc ? "DTC_READ" : operation == kLive ? "LIVE" : operation == kScan ? "SUPPORT_SCAN" : operation == kProbe ? "OBD_PROBE" : "LISTEN_ONLY"; }
const char *profileName() { return profile == 'a' ? "all" : profile == 'l' ? "basic" : "rail"; }
bool isSupportPid(uint8_t pid) { return pid == 0 || pid == 0x20 || pid == 0x40 || pid == 0x60; }
bool allowedPid(uint8_t pid) {
  if (isSupportPid(pid)) return true;
  for (uint8_t p : kLivePids) if (p == pid) return true;
  return false;
}
bool supported(uint8_t pid) {
  if (pid < 1 || pid > 0x7F) return false;
  unsigned group = (pid-1)/32, offset = (pid-1)%32;
  return knownGroups[group] && (supportMasks[group] & (uint32_t(1) << (31-offset))) != 0;
}
bool selected(uint8_t pid) {
  if (profile == 'a') return allowedPid(pid) && !isSupportPid(pid);
  if (profile == 'l') { for (uint8_t p : kBasicPids) if (p == pid) return true; }
  else { for (uint8_t p : kRailPids) if (p == pid) return true; }
  return false;
}
unsigned dataBytes(uint8_t pid) {
  if (isSupportPid(pid)) return 4;
  switch (pid) {
    case 0x0C: case 0x10: case 0x1F: case 0x23: case 0x3C: case 0x3E:
    case 0x42: case 0x59: case 0x5D: case 0x5E: case 0x63: return 2;
    default: return 1;
  }
}

bool emitLine(const char *line, bool reserveForStatus) {
  size_t reserve = reserveForStatus ? 768 : 0;
  if (Serial.availableForWrite() < static_cast<int>(strlen(line) + 2 + reserve)) return false;
  Serial.println(line);
  return true;
}
bool emit(const char *line) { return emitLine(line, false); }

void errorEvent(const char *where, esp_err_t err) {
  char line[160];
  snprintf(line, sizeof(line), "{\"type\":\"error\",\"where\":\"%s\",\"code\":\"%s\"}", where, esp_err_to_name(err));
  emit(line);
}

void idlePins() {
  ESP_ERROR_CHECK(gpio_reset_pin(kTx));
  ESP_ERROR_CHECK(gpio_set_level(kTx, 1));
  ESP_ERROR_CHECK(gpio_set_direction(kTx, GPIO_MODE_INPUT_OUTPUT));
  ESP_ERROR_CHECK(gpio_reset_pin(kRx));
  ESP_ERROR_CHECK(gpio_set_pull_mode(kRx, GPIO_FLOATING));
  ESP_ERROR_CHECK(gpio_set_direction(kRx, GPIO_MODE_INPUT));
}

void refreshInfo() {
  if (started) infoKnown = twai_get_status_info(&lastInfo) == ESP_OK;
}

void statusEvent() {
  refreshInfo();
  if (started) elapsed = millis() - captureStart;
  char line[768];
  snprintf(line, sizeof(line), "{\"type\":\"status\",\"version\":18,\"mode\":\"%s\",\"rate\":%lu,\"stby\":%d,\"driver\":%s,\"canTransmit\":%s,\"received\":%lu,\"forwarded\":%lu,\"skippedUsb\":%lu,\"countersKnown\":%s,\"tec\":%lu,\"rec\":%lu,\"busErrors\":%lu,\"rxMissed\":%lu,\"rxOverrun\":%lu,\"elapsedMs\":%lu,\"txQueued\":%s,\"txAcked\":%s,\"txFailed\":%s,\"requestCount\":%lu,\"samples\":%lu,\"missing\":%lu,\"injectorProbeReady\":%s}",
    modeName(), static_cast<unsigned long>(rate), gpio_get_level(kStby), installed ? "true" : "false", started && activeTx() ? "true" : "false",
    static_cast<unsigned long>(seen), static_cast<unsigned long>(forwarded), static_cast<unsigned long>(skippedUsb), infoKnown ? "true" : "false",
    static_cast<unsigned long>(lastInfo.tx_error_counter), static_cast<unsigned long>(lastInfo.rx_error_counter), static_cast<unsigned long>(lastInfo.bus_error_count),
    static_cast<unsigned long>(lastInfo.rx_missed_count), static_cast<unsigned long>(lastInfo.rx_overrun_count), static_cast<unsigned long>(elapsed),
    txQueued ? "true" : "false", txAcked ? "true" : "false", txFailed ? "true" : "false",
    static_cast<unsigned long>(requestCount), static_cast<unsigned long>(sampleCount), static_cast<unsigned long>(missingCount),injectorProbeReady()?"true":"false");
  emit(line);
}

bool stopDriver() {
  refreshInfo();
  if (started) elapsed = millis() - captureStart;
  // Physically disable the transceiver before stopping or uninstalling TWAI.
  ESP_ERROR_CHECK(gpio_set_level(kStby, 1));
  bool ok = true;
  if (started) {
    esp_err_t err = twai_stop();
    if (err == ESP_OK) started = false;
    else { errorEvent("stop", err); ok = false; }
  }
  if (installed && !started) {
    esp_err_t err = twai_driver_uninstall();
    if (err == ESP_OK) installed = false;
    else { errorEvent("uninstall", err); ok = false; }
  }
  if (!installed) idlePins();
  return ok;
}

void finish(const char *reason) {
  bool wasStarted = started;
  uint8_t previousOperation = operation;
  bool stopped = stopDriver();
  if(previousOperation==kVagIdentity){injectorIdentityComplete=stopped&&strcmp(reason,"vag_complete")==0;injectorIdentityAt=millis();}
  waiting = false;
  dtcWaiting=false;dtc.active=false;
  udsWaiting=false;uds.active=false;
  if(previousOperation==kDsgIdentity){dsg.phase=DsgIdentity::Idle;dsg.pending=false;}
  if (!started) operation = kIdle;
  statusEvent();
  if (wasStarted) {
    char line[400];
    snprintf(line, sizeof(line), "{\"type\":\"%s\",\"reason\":\"%s\",\"received\":%lu,\"stopped\":%s,\"txQueued\":%s,\"txAcked\":%s,\"txFailed\":%s,\"requestCount\":%lu,\"samples\":%lu,\"missing\":%lu}",
      previousOperation==kVagDiag?"vdiag_end":previousOperation==kInjectorStream?"stream_end":previousOperation==kDsgIdentity?"dsg_end":previousOperation==kVagIdentity||previousOperation==kVagFaults||previousOperation==kVagInjectors||previousOperation==kVagScaling?"vag_end":previousOperation == kDtc ? "dtc_end" : previousOperation == kLive ? "live_end" : previousOperation == kScan ? "discovery_end" : previousOperation == kProbe ? "obd_end" : "capture_end", reason, static_cast<unsigned long>(seen), stopped ? "true" : "false",
      txQueued ? "true" : "false", txAcked ? "true" : "false", txFailed ? "true" : "false",
      static_cast<unsigned long>(requestCount), static_cast<unsigned long>(sampleCount), static_cast<unsigned long>(missingCount));
    emit(line);
  }
}

void hello() {
  emit("{\"type\":\"hello\",\"version\":18,\"protocol\":\"obd-live-v11\",\"listenOnlyAvailable\":true,\"obdProbeAvailable\":true,\"discoveryAvailable\":true,\"liveAvailable\":true,\"dtcAvailable\":true,\"dtcRequestId\":\"7E0\",\"dtcEcu\":\"7E8\",\"dtcServices\":[3,7,10],\"dtcMaxPayload\":512,\"continuous\":true,\"obdRequest\":\"0100\",\"obdRate\":500000,\"maxRequestsPerProbe\":1,\"singleShot\":true,\"probeWindowMs\":2000,\"liveWindowMs\":0,\"requestGapMs\":250,\"responseTimeoutMs\":500,\"keepaliveMs\":2500,\"liveEcu\":\"7E8\",\"supportGroups\":[0,32,64,96],\"profiles\":[\"rail\",\"basic\",\"all\"],\"livePids\":[4,5,11,12,13,15,16,17,31,35,44,45,47,51,60,62,66,70,73,74,89,90,92,93,94,97,98,99],\"commands\":\"e=rail,l=basic,a=all,d=support,c=dtc,v=identity,f=vag-faults,i=injector-candidates,j=injector-stream,b=vag-dpf-rail-egr,u=read-scaling,g=dsg-identity,o=obd0100,1=listen125k,2=listen250k,5=listen500k,h=keepalive,s=stop,p=status,?=hello\",\"vagAvailable\":true,\"udsRequestId\":\"7E0\",\"udsEcu\":\"7E8\",\"udsMaxPayload\":512,\"udsIdentityRequests\":[\"22F187\",\"22F189\",\"22F190\",\"22F19E\",\"22F1A2\"],\"udsFaultRequests\":[\"1901FF\",\"1902FF\"],\"udsDefaultSessionOnly\":true,\"udsReplyMs\":1000,\"udsFrameMs\":500,\"udsExchangeMs\":5000,\"udsMaxPending\":3,\"injectorCandidateProbe\":true,\"udsInjectorRequests\":[\"2210FF\",\"221105\",\"221100\",\"221104\"],\"injectorProbeIdentityMaxAgeMs\":120000,\"injectorInterpretation\":\"candidate_unverified_ecu\",\"dsgIdentityAvailable\":true,\"dsgProtocol\":\"TP20_KWP2000\",\"dsgModule\":\"02\",\"dsgSetupId\":\"200\",\"dsgSetupReplyId\":\"202\",\"dsgReceiveId\":\"300\",\"dsgTxMin\":\"740\",\"dsgTxMax\":\"77F\",\"dsgKwpRequests\":[\"1089\",\"1A9B\"],\"dsgWindowMs\":15000,\"dsgMaxPayload\":512,\"dsgAutomaticRetry\":false,\"injectorStreamAvailable\":true,\"injectorStreamRequests\":[\"2210FF\",\"221105\",\"221100\",\"221104\"],\"injectorStreamContextPids\":[4,5,11,12,13,15,16,17,31,35,44,45,47,51,60,62,66,70,73,74,89,90,92,93,94,97,98,99],\"injectorStreamSupportBases\":[0,32,64,96],\"injectorStreamSchedule\":\"all-supported-tiered-v1\",\"injectorStreamWindowMs\":0,\"injectorStreamIdentityAtStartOnly\":true,\"udsScalingAvailable\":true,\"udsScalingRequests\":[\"2410FF\",\"241105\",\"241100\",\"241104\"],\"udsScalingWindowMs\":21000,\"udsScalingInterpretation\":\"raw_scaling_record_uninterpreted\",\"udsScalingDefaultSessionOnly\":true,\"vdiagAvailable\":true,\"vdiagCommand\":\"b\",\"vdiagDids\":[\"1169\",\"116A\",\"10C2\",\"115B\",\"115C\",\"114E\",\"114F\",\"1156\",\"115E\",\"10FB\",\"11B2\",\"10F9\",\"14F5\"],\"vdiagContextPids\":[12,35,44,45,13,73],\"vdiagSchedule\":\"pq35-candidates-v1\",\"vdiagExactTarget\":[\"03L906018JC\",\"9978\",\"EV_ECM20TDI01103L906018JC\",\"003004\"],\"vdiagSemanticsValidated\":false}");
  statusEvent();
}

bool beginDriver(uint8_t requestedOperation, uint32_t requestedRate) {
  if (installed || started) {
    emit("{\"type\":\"blocked\",\"reason\":\"busy\"}");
    return false;
  }
  ESP_ERROR_CHECK(gpio_set_level(kStby, 1));
  rate = requestedRate;
  operation = requestedOperation;
  bool active = activeTx();
  seen = forwarded = skippedUsb = elapsed = 0;
  supportKnown = waiting = false;
  dtcIndex=0;dtcWaiting=dtcFlowSent=false;dtc.reset(0);
  udsIndex=udsPendingCount=0;udsWaiting=udsFlowSent=false;uds.active=uds.complete=false;
  discovering = operation == kLive || operation == kScan;
  memset(supportMasks, 0, sizeof(supportMasks));
  memset(knownGroups, 0, sizeof(knownGroups));
  requestCount = sampleCount = missingCount = 0;
  scheduleIndex = consecutiveMissing = discoveryGroup = dataIndex = 0;
  txQueued = txAcked = txFailed = false;
  lastInfo = {};
  infoKnown = false;
  twai_general_config_t config = TWAI_GENERAL_CONFIG_DEFAULT(kTx, kRx, active ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
  // No software TX queue; the only message is submitted once to idle hardware.
  config.tx_queue_len = 0;
  config.rx_queue_len = 128;
  config.alerts_enabled = TWAI_ALERT_TX_SUCCESS | TWAI_ALERT_TX_FAILED | TWAI_ALERT_BUS_OFF | TWAI_ALERT_BUS_ERROR | TWAI_ALERT_RX_QUEUE_FULL;
  twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();
  if (rate == 250000) timing = TWAI_TIMING_CONFIG_250KBITS();
  if (rate == 125000) timing = TWAI_TIMING_CONFIG_125KBITS();
  twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  esp_err_t err = twai_driver_install(&config, &timing, &filter);
  if (err != ESP_OK) { errorEvent("install", err); operation = kIdle; statusEvent(); return false; }
  installed = true;
  err = twai_start();
  if (err != ESP_OK) { errorEvent("start", err); stopDriver(); operation = kIdle; statusEvent(); return false; }
  started = true;
  captureStart = lastStatus = lastKeepalive = millis();
  ESP_ERROR_CHECK(gpio_set_level(kStby, 0));
  delay(2);
  char line[220];
  snprintf(line, sizeof(line), "{\"type\":\"%s\",\"rate\":%lu,\"windowMs\":%lu,\"mode\":\"%s\",\"profile\":\"%s\",\"task\":\"%s\"}",
    operation==kVagDiag?"vdiag_start":operation==kInjectorStream?"stream_start":operation==kDsgIdentity?"dsg_start":vagActive()?"vag_start":operation == kDtc ? "dtc_start" : operation == kLive ? "live_start" : operation == kScan ? "discovery_start" : operation == kProbe ? "obd_start" : "capture_start", static_cast<unsigned long>(rate), static_cast<unsigned long>((operation==kVagDiag||operation==kInjectorStream)?0:operation==kDsgIdentity?DsgIdentity::WindowMs:(operation==kVagScaling||operation==kVagInjectors)?21000:operation==kVagIdentity?kVagIdentityMs:operation==kVagFaults?kVagFaultsMs:operation == kDtc ? kDtcScanMs : operation == kLive ? 0 : operation == kScan ? kScanMs : operation == kProbe ? kProbeMs : kListenMs), modeName(), profileName(),operation==kVagDiag?"vdiag":operation==kInjectorStream?"injector_stream":operation==kDsgIdentity?"dsg_identity":vagTask());
  emit(line);
  return true;
}

void startListen(uint32_t requestedRate) {
  if (beginDriver(kListen, requestedRate)) statusEvent();
}

bool sendRead(uint8_t pid) {
  bool scanning = operation == kLive || operation == kScan;
  bool invalidSupport = isSupportPid(pid) && (!discovering || pid != discoveryGroup*32 || (discoveryGroup > 0 && (!knownGroups[discoveryGroup-1] || !(supportMasks[discoveryGroup-1]&1))));
  bool invalidValue = !isSupportPid(pid) && (operation != kLive || discovering || !supportKnown || !supported(pid) || !selected(pid));
  if (!started || operation==kDsgIdentity || vagActive() || operation == kDtc || !activeTx() || !allowedPid(pid) || (operation == kProbe && pid != 0) || (scanning && (waiting || invalidSupport || invalidValue))) {
    emit("{\"type\":\"blocked\",\"reason\":\"read_whitelist_or_state\"}");
    return false;
  }
  twai_message_t request = {};
  request.identifier = 0x7DF;
  request.flags = TWAI_MSG_FLAG_SS;
  request.data_length_code = 8;
  request.data[0] = 0x02;
  request.data[1] = 0x01;
  request.data[2] = pid;
  // Remaining bytes are zero padding. Every application frame is Mode01.
  esp_err_t err = twai_transmit(&request, 0);
  txQueued = err == ESP_OK;
  txAcked = txFailed = false;
  ++requestCount;
  pendingPid = pid;
  lastRequestAt = millis();
  waiting = scanning && txQueued;
  char line[300];
  snprintf(line, sizeof(line), "{\"type\":\"%s\",\"q\":%lu,\"ms\":%lu,\"pid\":\"%02X\",\"id\":\"7DF\",\"ext\":false,\"dlc\":8,\"data\":\"0201%02X0000000000\",\"singleShot\":true,\"queued\":%s}", scanning ? "live_request" : "obd_request", static_cast<unsigned long>(requestCount), static_cast<unsigned long>(millis()-captureStart), pid, pid, txQueued ? "true" : "false");
  emit(line);
  if (!txQueued) { errorEvent("obd_transmit", err); finish("queue_error"); return false; }
  return true;
}

void startProbe() {
  if (!beginDriver(kProbe, 500000)) return;
  sendRead(0);
  statusEvent();
}

void startLive(char requestedProfile) {
  if (installed || started) { emit("{\"type\":\"blocked\",\"reason\":\"busy\"}"); return; }
  profile = requestedProfile;
  if (!beginDriver(kLive, 500000)) return;
  // Follow support continuation bits, never use cached vehicle permissions.
  sendRead(0);
  statusEvent();
}

void startDiscovery() {
  if (!beginDriver(kScan, 500000)) return;
  sendRead(0);
  statusEvent();
}

// Only these three diagnostic reads and their validated receive-side FC exist.
// Physical engine addressing prevents starting multi-frame replies in other ECUs.
bool sendDtcFrame(bool flowControl) {
  if(!started || operation!=kDtc || dtcIndex>=sizeof(kDtcServices))return false;
  const uint8_t service=kDtcServices[dtcIndex];
  if(flowControl ? (!dtcWaiting || !dtc.active || dtcFlowSent) : dtcWaiting)return false;
  twai_message_t request={};
  request.identifier=0x7E0;request.flags=TWAI_MSG_FLAG_SS;request.data_length_code=8;
  if(flowControl){request.data[0]=0x30;request.data[1]=0;request.data[2]=0x0A;}
  else {request.data[0]=1;request.data[1]=service;dtc.reset(service);++requestCount;lastRequestAt=millis();dtcLastFrame=lastRequestAt;}
  esp_err_t err=twai_transmit(&request,0);
  txQueued=err==ESP_OK;txAcked=txFailed=false;
  if(flowControl)dtcFlowSent=txQueued;else {dtcWaiting=txQueued;dtcFlowSent=false;}
  char line[330];
  if(flowControl)snprintf(line,sizeof(line),"{\"type\":\"dtc_flow\",\"q\":%lu,\"service\":\"%02X\",\"ms\":%lu,\"id\":\"7E0\",\"ext\":false,\"dlc\":8,\"data\":\"30000A0000000000\",\"singleShot\":true,\"queued\":%s}",static_cast<unsigned long>(requestCount),service,static_cast<unsigned long>(millis()-captureStart),txQueued?"true":"false");
  else snprintf(line,sizeof(line),"{\"type\":\"dtc_request\",\"q\":%lu,\"service\":\"%02X\",\"ms\":%lu,\"id\":\"7E0\",\"ext\":false,\"dlc\":8,\"data\":\"01%02X000000000000\",\"singleShot\":true,\"queued\":%s}",static_cast<unsigned long>(requestCount),service,static_cast<unsigned long>(millis()-captureStart),service,txQueued?"true":"false");
  if(!emit(line)){++skippedUsb;finish("usb_backpressure");return false;}
  if(!txQueued){errorEvent("dtc_transmit",err);finish("queue_error");return false;}
  return true;
}

void dtcResult(const char *result) {
  char payload[DtcTransport::Capacity*2+1]={};
  if(dtc.complete){constexpr char hex[]="0123456789ABCDEF";for(unsigned i=0;i<dtc.length;++i){payload[2*i]=hex[dtc.payload[i]>>4];payload[2*i+1]=hex[dtc.payload[i]&15];}}
  char line[1300];
  snprintf(line,sizeof(line),"{\"type\":\"dtc_result\",\"ecu\":\"7E8\",\"q\":%lu,\"service\":\"%02X\",\"ms\":%lu,\"status\":\"%s\",\"nrc\":%u,\"count\":%u,\"payload\":\"%s\"}",static_cast<unsigned long>(requestCount),kDtcServices[dtcIndex],static_cast<unsigned long>(millis()-captureStart),result,dtc.nrc,dtc.complete?dtc.payload[1]:0,payload);
  if(!emit(line)){++skippedUsb;finish("usb_backpressure");return;}
  dtcWaiting=false;dtc.active=false;
  if(strcmp(result,"timeout")==0 || strcmp(result,"incomplete")==0)++missingCount;
  ++dtcIndex;
  if(dtcIndex>=sizeof(kDtcServices))finish("dtc_complete");
}

void dtcResponse(const twai_message_t &frame) {
  if(operation!=kDtc || !dtcWaiting || frame.extd || frame.rtr || frame.identifier!=0x7E8 || frame.data_length_code>8)return;
  const uint32_t now=millis();
  if(now-lastRequestAt>=kDtcServiceMs || now-dtcLastFrame>=(dtc.active?kDtcFrameMs:kDtcReplyMs))return;
  const auto result=dtc.accept(frame.data,frame.data_length_code);
  if(result==DtcTransport::FlowControl){dtcLastFrame=now;sendDtcFrame(true);}
  else if(result==DtcTransport::Complete)dtcResult("ok");
  else if(result==DtcTransport::Negative)dtcResult("negative");
  else if(result==DtcTransport::Invalid)dtcResult("invalid");
  else if(dtc.active && (frame.data[0]>>4)==2)dtcLastFrame=now;
}

void startDtc() {
  if(!beginDriver(kDtc,500000))return;
  sendDtcFrame(false);statusEvent();
}

void pollDtc() {
  if(!started || operation!=kDtc)return;
  const uint32_t now=millis();
  if(now-lastKeepalive>=kKeepaliveMs){finish("keepalive_timeout");return;}
  if(now-captureStart>=kDtcScanMs){finish("timeout");return;}
  if(dtcWaiting){
    if(now-lastRequestAt>=kDtcServiceMs || now-dtcLastFrame>=(dtc.active?kDtcFrameMs:kDtcReplyMs))dtcResult(dtc.active?"incomplete":"timeout");
  }else if(now-lastRequestAt>=kRequestGapMs)sendDtcFrame(false);
}

#include "uds_reader.h"
#include "dsg_reader.h"
#include "stream_reader.h"
#include "vdiag_reader.h"

void discoveryDone() {
  discovering = false;
  supportKnown = knownGroups[0];
  unsigned count = 0, others = 0;
  char pids[180] = "";
  size_t used = 0;
  for (uint8_t p : kLivePids) if (supported(p) && selected(p)) {
    used += snprintf(pids+used, sizeof(pids)-used, "%s%u", count ? "," : "", p);
    ++count;
    if (p != 0x0C) ++others;
  }
  refreshMs = max(1000UL, static_cast<unsigned long>(others * (supported(0x0C) && selected(0x0C) ? 500 : 250)));
  char line[350];
  snprintf(line, sizeof(line), "{\"type\":\"support_complete\",\"ecu\":\"7E8\",\"profile\":\"%s\",\"selectedPids\":[%s],\"refreshMs\":%lu}", profileName(), pids, static_cast<unsigned long>(refreshMs));
  emit(line);
  if (operation == kScan) finish("support_complete");
  else if (!count) finish("no_supported_values");
}

void liveMissing(const char *reason, uint8_t nrc) {
  char line[220];
  snprintf(line, sizeof(line), "{\"type\":\"live_missing\",\"q\":%lu,\"pid\":\"%02X\",\"ms\":%lu,\"reason\":\"%s\",\"nrc\":%u}", static_cast<unsigned long>(requestCount), pendingPid, static_cast<unsigned long>(millis()-captureStart), reason, nrc);
  emit(line);
  waiting = false;
  ++missingCount;
  ++consecutiveMissing;
  if (discovering) {
    if (!knownGroups[0]) finish("support_unavailable");
    else {
      char note[160];
      snprintf(note, sizeof(note), "{\"type\":\"support_unknown\",\"base\":\"%02X\",\"reason\":\"%s\"}", discoveryGroup*32, reason);
      emit(note);
      consecutiveMissing = 0;
      discoveryDone();
    }
  }
  else if (consecutiveMissing >= 3) finish("no_responses");
}

void liveResponse(const twai_message_t &frame, const char *data) {
  if ((operation != kLive && operation != kScan) || !waiting || frame.extd || frame.rtr || frame.identifier != 0x7E8 || frame.data_length_code < 4 || frame.data_length_code > 8 || millis()-lastRequestAt > kResponseMs) return;
  const uint8_t *b = frame.data;
  if (b[0] == 3 && b[1] == 0x7F && b[2] == 1) { liveMissing("negative_response", b[3]); return; }
  unsigned expected = dataBytes(pendingPid)+2;
  if (b[0] != expected || b[1] != 0x41 || b[2] != pendingPid || frame.data_length_code < expected+1) return;
  if (isSupportPid(pendingPid)) {
    uint32_t mask = (uint32_t(b[3])<<24) | (uint32_t(b[4])<<16) | (uint32_t(b[5])<<8) | b[6];
    supportMasks[discoveryGroup] = mask;
    knownGroups[discoveryGroup] = true;
    char line[180];
    snprintf(line, sizeof(line), "{\"type\":\"live_support\",\"ecu\":\"7E8\",\"base\":\"%02X\",\"mask\":\"%08lX\",\"q\":%lu}", pendingPid, static_cast<unsigned long>(mask), static_cast<unsigned long>(requestCount));
    emit(line);
    waiting = false;
    consecutiveMissing = 0;
    if ((mask&1) && discoveryGroup < 3) ++discoveryGroup;
    else discoveryDone();
    return;
  } else {
    ++sampleCount;
    char line[330];
    snprintf(line, sizeof(line), "{\"type\":\"live_sample\",\"q\":%lu,\"ms\":%lu,\"latencyMs\":%lu,\"pid\":\"%02X\",\"id\":\"7E8\",\"rate\":500000,\"ext\":false,\"rtr\":false,\"dlc\":%u,\"data\":\"%s\"}", static_cast<unsigned long>(requestCount), static_cast<unsigned long>(millis()-captureStart), static_cast<unsigned long>(millis()-lastRequestAt), pendingPid, frame.data_length_code, data);
    emit(line);
  }
  waiting = false;
  consecutiveMissing = 0;
}

void pollLive() {
  if (!started || (operation != kLive && operation != kScan)) return;
  uint32_t now = millis();
  if (operation == kScan && now-captureStart >= kScanMs) { finish("timeout"); return; }
  if (operation == kLive && now-lastKeepalive >= kKeepaliveMs) { finish("keepalive_timeout"); return; }
  if (waiting) {
    if (now-lastRequestAt >= kResponseMs) liveMissing("response_timeout", 0);
    return;
  }
  if (now-lastRequestAt < kRequestGapMs) return;
  if (discovering) { sendRead(discoveryGroup*32); return; }
  if (!supportKnown || operation != kLive) return;
  if (supported(0x0C) && selected(0x0C) && scheduleIndex++ % 2 == 0) { sendRead(0x0C); return; }
  for (unsigned n = 0; n < sizeof(kLivePids); ++n) {
    uint8_t pid = kLivePids[dataIndex++ % sizeof(kLivePids)];
    if (pid != 0x0C && supported(pid) && selected(pid)) { sendRead(pid); return; }
  }
  if (supported(0x0C) && selected(0x0C)) sendRead(0x0C);
  else finish("no_supported_values");
}

void readFrames() {
  for (unsigned n = 0; started && n < 32; ++n) {
    twai_message_t frame = {};
    esp_err_t err = twai_receive(&frame, 0);
    if (err == ESP_ERR_TIMEOUT) break;
    if (err != ESP_OK) { errorEvent("receive", err); finish("driver_error"); break; }
    ++seen;
    unsigned len = frame.rtr ? 0 : min(static_cast<unsigned>(frame.data_length_code), 8U);
    char data[17];
    constexpr char digits[] = "0123456789ABCDEF";
    for (unsigned b = 0; b < len; ++b) { data[2*b] = digits[frame.data[b] >> 4]; data[2*b+1] = digits[frame.data[b] & 15]; }
    data[2*len] = 0;
    char line[230];
    snprintf(line, sizeof(line), "{\"type\":\"rx\",\"n\":%lu,\"ms\":%lu,\"rate\":%lu,\"id\":\"%lX\",\"ext\":%s,\"rtr\":%s,\"dlc\":%u,\"data\":\"%s\"}",
      static_cast<unsigned long>(seen), static_cast<unsigned long>(millis() - captureStart), static_cast<unsigned long>(rate), static_cast<unsigned long>(frame.identifier),
      frame.extd ? "true" : "false", frame.rtr ? "true" : "false", frame.data_length_code, data);
    if (emitLine(line, true)) ++forwarded;
    else ++skippedUsb;
    liveResponse(frame, data);
    if(started)dtcResponse(frame);
    if(started)vagResponse(frame);
    if(started)dsgResponse(frame);
    if(started)streamResponse(frame);
    if(started)vdiagResponse(frame);
    if(started&&(operation==kVagDiag||operation==kInjectorStream)&&skippedUsb)finish("usb_backpressure");
  }
}

void checkAlerts() {
  if (!started) return;
  uint32_t alerts = 0;
  esp_err_t err = twai_read_alerts(&alerts, 0);
  if (err == ESP_ERR_TIMEOUT) return;
  if (err != ESP_OK) { errorEvent("alerts", err); finish("driver_error"); return; }
  if (activeTx() && (alerts & TWAI_ALERT_TX_SUCCESS)) {
    txAcked = true;
    emit("{\"type\":\"obd_tx\",\"acked\":true,\"failed\":false}");
  }
  if (activeTx() && (alerts & TWAI_ALERT_TX_FAILED)) {
    txFailed = true;
    emit("{\"type\":\"obd_tx\",\"acked\":false,\"failed\":true}");
    finish("tx_failed");
    return;
  }
  if (alerts & TWAI_ALERT_BUS_OFF) { finish("bus_off"); return; }
  if (activeTx() && (alerts & TWAI_ALERT_BUS_ERROR)) { finish("bus_error"); return; }
}

void setup() {
  ESP_ERROR_CHECK(gpio_reset_pin(kStby));
  ESP_ERROR_CHECK(gpio_set_level(kStby, 1));
  ESP_ERROR_CHECK(gpio_set_direction(kStby, GPIO_MODE_INPUT_OUTPUT));
  idlePins();
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  delay(300);
  hello();
}

void loop() {
  for (unsigned n = 0; Serial.available() && n < 16; ++n) {
    switch (Serial.read()) {
      case 'l': startLive('l'); break;
      case 'e': startLive('e'); break;
      case 'a': startLive('a'); break;
      case 'd': startDiscovery(); break;
      case 'c': startDtc(); break;
      case 'v': startVag(kVagIdentity); break;
      case 'f': startVag(kVagFaults); break;
      case 'i': startVag(kVagInjectors); break;
      case 'u': startVag(kVagScaling); break;
      case 'g': startDsg(); break;
      case 'j': startStream(); break;
      case 'b': startVdiag(); break;
      case 'h': if (started && (operation == kVagDiag || operation == kInjectorStream || operation == kDsgIdentity || operation == kLive || operation == kDtc || vagActive())) lastKeepalive = millis(); break;
      case 'o': startProbe(); break;
      case '1': startListen(125000); break;
      case '2': startListen(250000); break;
      case '5': startListen(500000); break;
      case 's': case 'S': finish("user"); break;
      case 'p': case 'P': statusEvent(); break;
      case '?': hello(); break;
      case '\r': case '\n': case ' ': case '\t': break;
      default: emit("{\"type\":\"blocked\",\"reason\":\"Only l,e,a,d,c,v,f,i,j,b,u,g,o,1,2,5,h,s,p,? are supported. No arbitrary CAN sending.\"}"); break;
    }
  }
  if (started) {
    readFrames();
    checkAlerts();
    pollLive();
    pollDtc();
    pollVag();
    pollDsg();
    pollStream();
    pollVdiag();
    if (started && operation!=kVagDiag && operation!=kInjectorStream && operation!=kDsgIdentity && !vagActive() && operation != kLive && operation != kScan && operation != kDtc && millis() - captureStart >= (operation == kProbe ? kProbeMs : kListenMs)) finish("timeout");
    else if (started && millis() - lastStatus >= 500) { statusEvent(); lastStatus = millis(); }
  }
  delay(1);
}
