#pragma once
#include <stdint.h>
#include <stddef.h>

// Classic CAN, normal 11-bit addressing, one explicitly requested engine reply.
// Caller filters CAN ID, frame flags and timeouts before passing payload bytes.
struct DtcTransport {
  enum Result { Ignore, FlowControl, Complete, Negative, Invalid };
  static constexpr size_t Capacity = 512;
  uint8_t payload[Capacity] = {};
  uint16_t length = 0, used = 0;
  uint8_t service = 0, sequence = 1, nrc = 0;
  bool active = false, complete = false;

  void reset(uint8_t requested) {
    service = requested; length = used = 0; sequence = 1; nrc = 0;
    active = complete = false;
  }
  bool validPayload() const {
    if (length < 2 || payload[0] != uint8_t(service+0x40)) return false;
    size_t required = 2 + size_t(payload[1])*2;
    if (required > length) return false;
    for (size_t i=2; i<required; i+=2) if (payload[i]==0 && payload[i+1]==0) return false;
    for (size_t i=required; i<length; ++i) if (payload[i]!=0) return false;
    return true;
  }
  Result accept(const uint8_t *b, size_t dlc) {
    if (complete || dlc < 1 || dlc > 8) return Ignore;
    const uint8_t kind = b[0] >> 4;
    if (kind == 0) {
      const unsigned size = b[0] & 15;
      if (dlc < 2) return Ignore;
      if (b[1]==0x7F) {
        if (dlc<4 || size!=3 || b[2]!=service) return Ignore;
        if (active) return Invalid;
        nrc=b[3]; return Negative;
      }
      if (b[1] != uint8_t(service+0x40)) return Ignore;
      if (active || size<2 || size>7 || dlc<size+1) return Invalid;
      length=used=size;
      for (size_t i=0;i<size;++i) payload[i]=b[i+1];
      if (!validPayload()) return Invalid;
      complete=true; return Complete;
    }
    if (kind == 1) {
      if (dlc<3 || b[2]!=uint8_t(service+0x40)) return Ignore;
      if (active || dlc!=8) return Invalid;
      const unsigned total=((b[0]&15)<<8)|b[1];
      if (total<=7 || total>Capacity || 2+unsigned(b[3])*2>total) return Invalid;
      length=total;used=6;sequence=1;active=true;
      for (size_t i=0;i<6;++i) payload[i]=b[i+2];
      return FlowControl;
    }
    if (kind == 2 && active) {
      if ((b[0]&15)!=sequence) return Invalid;
      const size_t needed=length-used, take=needed<7?needed:7;
      if (dlc<take+1) return Invalid;
      for(size_t i=0;i<take;++i) payload[used++]=b[i+1];
      sequence=(sequence+1)&15;
      if(used==length){
        active=false;
        if(!validPayload())return Invalid;
        complete=true;return Complete;
      }
    }
    return Ignore;
  }
};
