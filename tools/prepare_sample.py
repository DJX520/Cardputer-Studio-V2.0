#!/usr/bin/env python3
"""Convert uncompressed PCM WAV to the device's 16kHz mono 16-bit 0.5s format.
Usage: python prepare_sample.py input.wav output.wav [start_seconds]
No external dependencies. Input must be 8/16/24/32-bit integer PCM WAV.
"""
import sys, wave, struct
from pathlib import Path

def main():
    if len(sys.argv) not in (3,4): raise SystemExit(__doc__)
    src,dst=sys.argv[1:3]; start=float(sys.argv[3]) if len(sys.argv)==4 else 0
    with wave.open(src,'rb') as w:
        ch,sw,rate,n=w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getnframes()
        if not ch or sw not in (1,2,3,4) or start<0 or rate<1: raise ValueError('Unsupported input')
        offset=min(n,int(start*rate)); w.setpos(offset); raw=w.readframes(min(n-offset,rate//2+2))
    frames=len(raw)//(ch*sw); mono=[]
    for i in range(frames):
        vals=[]
        for j in range(ch):
            b=raw[(i*ch+j)*sw:(i*ch+j+1)*sw]
            vals.append((b[0]-128)*256 if sw==1 else int.from_bytes(b,'little',signed=True)/(2**(8*(sw-2))))
        mono.append(sum(vals)/ch)
    out=[]
    for i in range(min(8000,int(frames*16000/rate))):
        pos=i*rate/16000; j=int(pos); f=pos-j
        out.append(max(-32768,min(32767,round(mono[j]*(1-f)+mono[min(j+1,frames-1)]*f))))
    if not out: raise ValueError('Empty selection')
    Path(dst).parent.mkdir(parents=True,exist_ok=True)
    with wave.open(dst,'wb') as w:w.setnchannels(1);w.setsampwidth(2);w.setframerate(16000);w.writeframes(struct.pack('<'+'h'*len(out),*out))
    print(f'{dst}: {len(out)/16:.1f} ms, 16kHz PCM mono')
if __name__=='__main__': main()
