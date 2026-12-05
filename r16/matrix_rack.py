"""Instrument only the ephemeral CI harness; the packaged VST3s are immutable."""
from pathlib import Path

p = Path("wide/rack.cpp")
s = p.read_text()
def patch(a, b):
    global s
    if s.count(a) != 1:
        raise RuntimeError(f"Unexpected rack source at {a}")
    s = s.replace(a, b)

patch("rate=48000,bypass=0;", "rate=48000,bypass=0,gate=0;")
patch(">>rate>>bypass;", ">>rate>>bypass>>gate;")
patch('{"gate",0}', '{"gate",float(gate)}')
patch("std::ifstream in(dir.", """
   float gateRead=-1.f;
   String gateName;
   for(auto* par:p->getParameters()){
     if(par->getName(80).containsIgnoreCase("gate")){
       gateRead=par->getValue();gateName=par->getName(80);break;
     }
   }
   std::ifstream in(dir.""")
patch('if(aux)meta<<" LF2 LF3 LF4";', '''if(aux)meta<<" LF2 LF3 LF4";
   meta<<"\\ngate="<<gateRead<<"\\ngate_name="<<gateName<<"\\n";''')
p.write_text(s)

