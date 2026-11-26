#!/usr/bin/env python3
"""Original procedural percussion; no third-party recordings. Deterministic."""
import math, random, wave, struct
from pathlib import Path
p=Path(__file__).resolve().parent.parent/'factory_sd'/'studio';p.mkdir(parents=True,exist_ok=True)
rng=random.Random(404)
for k in range(4):
    phase=0; out=[]; last=0
    for i in range(8000):
        t=i/16000; noise=rng.uniform(-1,1); hi=noise-last;last=noise
        if k==0:
            phase+=2*math.pi*(48+108*math.exp(-t*35))/16000; x=math.sin(phase)*math.exp(-t*12)
        elif k==1:x=(.68*noise+.32*math.sin(2*math.pi*185*t))*math.exp(-t*23)
        elif k==2:x=.65*hi*math.exp(-t*65)
        else:x=.6*hi*sum(math.exp(-(t-d)*55) if t>=d else 0 for d in (0,.013,.026))
        out.append(int(max(-1,min(1,x*.8))*32767))
    with wave.open(str(p/f'sample{k+1}.wav'),'wb') as w:w.setparams((1,2,16000,0,'NONE','not compressed'));w.writeframes(struct.pack('<8000h',*out))
print('4 procedural WAV files created')
