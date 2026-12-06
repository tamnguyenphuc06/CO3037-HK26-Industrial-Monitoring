#include "t07_web_mailbox.h"
#include <cassert>
#include <iostream>
int main(){
  T07Mailbox m; T07Policy p; p.known=true;p.start=true;
  assert(!m.submit(1,1,0));
  m.update(p,100); assert(!m.submit(2,0,100));
  auto id=m.submit(1,1,100); assert(id); assert(!m.submit(1,1,100));
  assert(m.snapshot(101).busy && !m.snapshot(101).start);
  assert(m.read(102).id==id); assert(m.read(103).id==id);
  m.ack(id+1,true,104); assert(m.result(id,104)==1);
  m.ack(id,true,105); assert(m.result(id,105)==2);
  assert(!m.submit(1,1,3200));
  m.update(p,4000);id=m.submit(1,1,4000);assert(!m.read(6501).id);assert(m.result(id,6501)==3);
  m.update(p,7000);id=m.submit(1,1,7000);m.read(7001);m.clear();assert(m.result(id,7002)==3);assert(!m.read(7002).id);
  m.update(p,8000);id=m.submit(1,1,8000);m.read(8001);assert(m.result(id,28001)==3);m.ack(id,true,28002);assert(m.result(id,28002)==3);
  p.start=false;p.reset=true;m.update(p,30000);id=m.submit(2,0,30000);assert(id);m.read(30001);m.ack(id,false,30002);assert(m.result(id,30002)==3);
  p.start=true;p.reset=false;m.update(p,31000);id=m.submit(1,1,31000);m.cancelQueued();assert(m.result(id,31001)==3);assert(!m.read(31001).id);
  m.update(p,32000);id=m.submit(1,1,32000);p.start=false;m.update(p,32001);assert(!m.read(32002).id);assert(m.result(id,32002)==3);
  p.reset=true;m.update(p,33000);assert(!m.submit(2,1,33000));
  uint8_t wire[]={1,0x43,1,0,0x78,0x56,0x34,0x12};T07Policy decoded;uint32_t ack=0;bool ok=false;
  assert(t07_decode_policy(wire,sizeof(wire),decoded,ack,ok));assert(decoded.known&&decoded.start&&!decoded.reset&&ok&&ack==0x12345678u);
  assert(!t07_decode_policy(wire,7,decoded,ack,ok));wire[0]=2;assert(!t07_decode_policy(wire,8,decoded,ack,ok));
  std::cout<<"Mailbox assertions PASS\n";
}
