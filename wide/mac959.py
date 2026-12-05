"""Prepare an isolated zAuro 0.4.1 Universal DSP candidate. Requires the exact Mac release."""
from pathlib import Path
import sys,struct,hashlib
from build_short_native_all import make
def native(raw):
 b=bytearray(make(raw))
 assert hashlib.sha256(b).hexdigest()=='51ce49cee71b78b4181e398567e107a0283c029bf72826c06c78a7de9a9ee23a'
 intel,arm=0x4000,0x1bf4000
 def replace(addr,old,new):
  assert len(old)==len(new) and b[addr:addr+len(old)]==old,(hex(addr),b[addr:addr+len(old)].hex(),old.hex())
  b[addr:addr+len(old)]=new
 def u(addr,old,new):replace(addr,struct.pack('<I',old),struct.pack('<I',new))
 for i in [0x6a6c79+1,0x6a6d04+1,0x6a6d2f-4,0x1838db0]:u(intel+i,1,4)
 u(intel+0x692fa0+10,0,703)
 lea=bytes.fromhex('458d88')+struct.pack('<i',703)+bytes.fromhex('4181e1ff1f0000')
 replace(intel+0x699e03,bytes.fromhex('4589c1')+b'\x90'*32,lea+b'\x90'*(35-len(lea)))
 for addr,old,inc in [(0x699e95+3,4095,-65),(0x699eab+6,2048,4*65),(0x699f37+3,4095,-320),(0x699f4d+6,18432,4*320)]:u(intel+addr,old,old+inc)
 for addr,reg in [(0x617d3c,2),(0x617da0,22),(0x617db4,2)]:u(arm+addr,0x52800000+(1<<5)+reg,0x52800000+(4<<5)+reg)
 u(arm+0x179e9b0,1,4);u(arm+0x179e988,0x52800000,0x52800000+(703<<5))
 u(arm+0x60c550,0x2a0d03f1,0x11000000+(703<<10)+(13<<5)+17)
 def imm(addr,old,new):
  pos=arm+addr;v=struct.unpack_from('<I',b,pos)[0];assert ((v>>10)&4095)==old;u(pos,v,(v&~(4095<<10))|(new<<10))
 imm(0x60c588,0x800,0x800+65*4);imm(0x60c5d4,4095,4095-65);imm(0x60c65c,4095,4095-320)
 u(arm+0x60c614,0x5280000d+(0x4800<<5),0x5280000d+((0x4800+320*4)<<5))
 return b
if __name__=='__main__':
 orig,out=map(Path,sys.argv[1:]);assert orig.resolve()!=out.resolve()
 encoded=native(orig.read_bytes());out.write_bytes(encoded);print(hashlib.sha256(encoded).hexdigest())

