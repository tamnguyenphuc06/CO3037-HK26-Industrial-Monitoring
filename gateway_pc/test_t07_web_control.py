import asyncio
import struct
import time
import unittest
from t07_web_control import WebControl, decode_request, encode_policy

class Bridge:
    def __init__(self):
        self.connected=asyncio.Event(); self.connected.set()
        self.shared=dict(protection_requested=False, protection_phase="NORMAL", protection_alarm_active=False)
        self.calls=[]
    def protection_snapshot(self,node): return self.shared.copy() if self.connected.is_set() else None
    async def execute_rpc(self,node,value,method):
        self.calls.append((node,value,method)); return {"success":True}

class FakeClient:
    is_connected=True
    def __init__(self): self.writes=[]
    async def read_gatt_char(self,uuid): return struct.pack("<BIBB",1,12,1,1)
    async def write_gatt_char(self,uuid,data,response):
        self.writes.append(struct.unpack("<BBBBI",data))
        if len(self.writes)==2: self.is_connected=False

class Tests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.b=Bridge(); self.locks={n:asyncio.Lock() for n in ("fan","pump")}
        self.states={"fan":dict(pwm=0,protection_locked=False),"pump":dict(relay=0,protection_locked=False)}
        self.fresh=True; self.pump_ok=True
        self.c=WebControl(self.b,self.locks,lambda b,reset=False:self.pump_ok and reset==self.states["pump"]["protection_locked"],self.states,lambda n:"FRESH" if self.fresh else "STALE")
    async def run_cmd(self,n,a,v): return await self.c.execute(n,dict(action=a,value=v),time.monotonic())
    async def test_pwm(self):
        self.assertTrue(await self.run_cmd("fan",1,128)); self.assertEqual(self.b.calls,[("fan",128,"setFanPWM")])
    async def test_fan_locked(self):
        self.states["fan"]["protection_locked"]=True; self.assertFalse(await self.run_cmd("fan",1,128))
    async def test_fan_reset(self):
        self.states["fan"]["protection_locked"]=True
        self.assertFalse(await self.run_cmd("fan",2,0))
        self.b.shared.update(protection_requested=True,protection_phase="WAIT_RESET")
        self.assertTrue(await self.run_cmd("fan",2,0)); self.assertEqual(self.b.calls,[("fan",None,"resetFanProtection")])
    async def test_alarm(self):
        self.states["fan"]["protection_locked"]=True
        self.b.shared.update(protection_requested=True,protection_phase="WAIT_RESET",protection_alarm_active=True)
        self.assertFalse(await self.run_cmd("fan",2,0))
    async def test_pump_on(self):
        self.assertTrue(await self.run_cmd("pump",1,1)); self.assertEqual(self.b.calls,[("pump",True,"setRelay")])
    async def test_pump_guard(self):
        self.pump_ok=False; self.assertFalse(await self.run_cmd("pump",1,1))
    async def test_pump_reset(self):
        self.states["pump"]["protection_locked"]=True
        self.assertTrue(await self.run_cmd("pump",2,0)); self.assertEqual(self.b.calls,[("pump",None,"resetPumpProtection")])
    async def test_offline(self):
        self.b.connected.clear(); self.assertFalse(await self.run_cmd("pump",1,1))
    async def test_stale(self):
        self.fresh=False; self.assertFalse(await self.run_cmd("fan",1,1))
    async def test_busy(self):
        async with self.locks["pump"]: self.assertFalse(await self.run_cmd("pump",1,1))
    async def test_expired(self):
        self.assertFalse(await self.c.execute("pump",dict(action=1,value=1),time.monotonic()-3))
    async def test_invalid(self):
        for a,v in [(True,1),(1,True),(1,256),(2,1),(3,0)]: self.assertFalse(await self.run_cmd("fan",a,v))
    async def test_duplicate(self):
        cl=FakeClient(); await self.c.session("pump",cl)
        self.assertEqual(len(self.b.calls),1); self.assertEqual(cl.writes[0][4],12); self.assertTrue(cl.writes[0][1]&64); self.assertEqual(cl.writes[1][4],0)

    async def test_wire_format(self):
        self.assertEqual(decode_request(bytes.fromhex("01785634120180")),dict(id=0x12345678,action=1,value=128))
        packet=dict(known=True,start=True,reset=False,busy=False,requested=False,alarm=False,phase=1,ack=0x12345678,ok=True)
        self.assertEqual(encode_policy(packet),bytes.fromhex("0143010078563412"))
        for invalid in (b"",b"12345678",bytes.fromhex("02785634120180")):
            with self.assertRaises(ValueError): decode_request(invalid)
    async def test_fan_alarm_blocks_start(self):
        self.b.shared["protection_alarm_active"]=True
        self.assertFalse(await self.run_cmd("fan",1,128))
    async def test_fan_ack_pending_blocks_start(self):
        self.b.shared["protection_phase"]="RESET_ACK_PENDING_CLOUD"
        self.assertFalse(await self.run_cmd("fan",1,128))
    async def test_rpc_failure_not_confirmed(self):
        async def rejected(*a,**k): return {"success":False}
        self.b.execute_rpc=rejected
        self.assertFalse(await self.run_cmd("pump",1,1))
        self.assertFalse(self.c.active)

if __name__=="__main__": unittest.main()
