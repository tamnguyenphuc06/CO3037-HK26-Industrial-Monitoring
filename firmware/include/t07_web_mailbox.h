#pragma once
#include <stdint.h>
#include <stddef.h>

// Advisory permission, never an actuator protection or auto-start policy.
struct T07Policy {
    bool known=false, start=false, reset=false, busy=false, requested=false, alarm=false;
    uint8_t phase=0;
};
struct T07Request { uint32_t id=0; uint8_t action=0, value=0; };
// BLE wire format v1: request 7 bytes, policy/ACK 8 bytes, little-endian.
inline uint32_t t07_get_u32(const uint8_t* p) {
    return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
}
inline void t07_put_u32(uint8_t* p,uint32_t v) {
    for(unsigned i=0;i<4;++i) p[i]=uint8_t(v>>(8*i));
}
inline bool t07_decode_policy(const uint8_t* p,size_t len,T07Policy& out,uint32_t& ack,bool& ok) {
    if(len!=8 || p[0]!=1 || (p[1]&0x80) || p[2]>4 || p[3]!=0) return false;
    const uint8_t flags=p[1];
    out.known=flags&1;out.start=flags&2;out.reset=flags&4;out.busy=flags&8;
    out.requested=flags&16;out.alarm=flags&32;out.phase=p[2];
    ack=t07_get_u32(p+4);ok=flags&64;
    if(!ack && ok) return false;
    return true;
}
// 0 unknown, 1 pending, 2 confirmed, 3 not confirmed.
// Caller serializes access; no I/O, delays or heap allocation here.
class T07Mailbox {
    T07Policy policy{};
    T07Request request{};
    uint32_t policyAt=0, requestAt=0, serial=0, lastId=0;
    uint8_t lastResult=0;
    bool delivered=false;
    void complete(uint8_t result) {
        lastId=request.id; lastResult=result; request=T07Request{}; delivered=false;
    }
    void expire(uint32_t now) {
        if (request.id && uint32_t(now-requestAt) > (delivered?20000u:2500u)) complete(3);
    }
public:
    void cancelQueued() { if(request.id && !delivered) complete(3); }
    void clear() { policy=T07Policy{}; if(request.id) complete(3); }
    void update(T07Policy p,uint32_t now) { policy=p; policyAt=now; }
    T07Policy snapshot(uint32_t now) {
        expire(now);
        if(!policy.known || uint32_t(now-policyAt)>3000u) return T07Policy{};
        T07Policy p=policy; p.busy=p.busy || request.id!=0;
        if(p.busy) {p.start=false; p.reset=false;}
        return p;
    }
    uint32_t submit(uint8_t action,uint8_t value,uint32_t now) {
        T07Policy p=snapshot(now);
        if((action!=1 && action!=2) || !p.known || p.busy || (action==1?(!p.start || !value):(!p.reset || value!=0))) return 0;
        if(++serial==0) ++serial;
        request.id=serial; request.action=action; request.value=value; requestAt=now; delivered=false;
        return serial;
    }
    T07Request read(uint32_t now) {
        expire(now);
        if(request.id && !delivered) {
            if(!policy.known || uint32_t(now-policyAt)>3000u || policy.busy || (request.action==1?!policy.start:!policy.reset)) {complete(3); return T07Request{};}
            delivered=true;
        }
        return request;
    }
    void ack(uint32_t id,bool ok,uint32_t now) {
        expire(now);
        if(id && request.id==id && delivered) complete(ok?2:3);
    }
    uint8_t result(uint32_t id,uint32_t now) {
        expire(now);
        if(id && request.id==id) return 1;
        return id && id==lastId?lastResult:0;
    }
};
