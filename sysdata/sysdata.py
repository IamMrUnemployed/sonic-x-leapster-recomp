# Builds the data block the recompiled system program runs with.
#   python sysdata.py bios.bin sysdata.bin [dropped.bin]   (dropped.bin: test map of what is left out)
import struct,re,sys,os,zlib,numpy as np,instruments as synth,flashinit
b=synth.b; N=0x9e000; u=lambda a:struct.unpack_from('<I',b,a)[0]
out=bytearray(0x200000); keep=bytearray(0x200000)
def cp(s,e): out[s:e]=b[s:e]; keep[s:e]=b'\1'*(e-s)
def own(a,d): out[a:a+len(d)]=d; keep[a:a+len(d)]=b'\1'*len(d)
# 1. words the recompiled code looks up: jump tables, constants, start-up settings
for r in open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'lookups.txt')).read().split(): cp(*(int(x,16) for x in r.split('-')))
a=0x20000
while a<0x8c014:
    n=0
    while a+4*n<0x8c014 and 0x40020000<=u(a+4*n)<0x4008c014 and not u(a+4*n)&1: n+=1
    if n>=3: cp(a,a+4*n); a+=4*n
    else: a+=2
# numeric tables and names; diagnostic messages are left out
R0,R1=0x8c014,0x9b800; text=bytearray(0x200000)
for m in re.finditer(rb'(?<=\0)[\t\n\r -~]{4,}(?=\0)',b[R0:R1]):   # whole messages only: some tables look like text
    t=m[0]
    if re.search(rb'[A-Za-z]{3}',t) and (re.search(rb'%|\n|: |\.cpp|/src/|\(c\)',t) or b' ' in t and len(t)>=24): text[R0+m.start():R0+m.end()]=b'\1'*len(m[0])
for a in range(R0,R1):
    if not text[a] and not 0x94270<=a<0x95806: cp(a,a+1)
cp(0x900,0x1260)            # speech decoder constants
cp(0x5800,0x6418); cp(0x174cdc,0x17702c)   # which note plays which sound
# 2. our own data
g=np.random.default_rng(7).normal(0,19000,8192); own(0x1800,np.clip(g,-32768,32767).astype('<i2').tobytes())
S=synth.make()
for a,d in S.items(): own(a,d)
own(0x94270,zlib.compress(flashinit.swf(),9))
# 3. the checksum the system program tests at start-up, for this data
t=0
for a in range(0,0x1ffff5,0x3e5*4): t+=struct.unpack_from('<I',out,a)[0]
own(0x1ffff8,struct.pack('<I',t&0xffffffff))
open(sys.argv[2],'wb').write(out)
if len(sys.argv)>3: open(sys.argv[3],'wb').write(bytes(1 if b[i] and not keep[i] else 0 for i in range(0x200000)))
print('system data: %d bytes of our own, %d bytes of look-up tables'%(sum(map(len,S.values()))+16384+len(zlib.compress(flashinit.swf(),9)),sum(keep)-sum(map(len,S.values()))-16384-4-len(zlib.compress(flashinit.swf(),9))))
