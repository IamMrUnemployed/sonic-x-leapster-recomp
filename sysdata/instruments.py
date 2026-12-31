# Makes our own instrument set. Per sound it uses only: General MIDI type, length, loop, tuning,
# three loudness points and brightness. No waveform data is taken over.
import struct, sys, numpy as np
b=open(sys.argv[1],'rb').read()
u32=lambda a:struct.unpack_from('<I',b,a)[0]
def alaw(x):
    x=np.frombuffer(x,np.uint8)^0x55; e=(x>>4)&7; m=((x&15).astype(int)<<1)|1
    m=np.where(e>0,m|0x20,m); s=m<<(np.where(e>0,e-1,0)+2); return np.where(x&0x80,-s,s).astype(float)
ptr={}
for p in range(128):
    v=u32(0x6218+4*p)
    if v>>16 in(0x4017,): ptr[p]=v&0x1fffff
starts=sorted(set(ptr.values()))
Z={}  # program -> zones
for p,a in ptr.items():
    z=[]
    while True:
        s,e,l0,l1,f,lo,hi,r=struct.unpack_from('<IIHHfBBH',b,a); z.append((s&0x1fffff,e&0x1fffff,l0,l1,f,lo,hi,r)); a+=20
        if hi==127 or len(z)>130: break
    Z[p]=z
def enc(x):  # inverse of the sound chip's A-law table
    T=alaw(bytes(range(256))); o=np.argsort(T); v=T[o]; i=np.clip(np.searchsorted(v,x),1,255)
    i=np.where(x-v[i-1]<v[i]-x,i-1,i); return o[i].astype(np.uint8).tobytes()
DRUM={35:('t',.9),36:('t',.95),37:('n',.3),38:('n',.35),39:('n',0),40:('n',.3),41:('t',.9),43:('t',.9),45:('t',.9),47:('t',.9),48:('t',.85),50:('t',.9)}
def cen(x): s=np.abs(np.fft.rfft(x*np.hanning(len(x))))**2; return (s*np.arange(len(s))/len(x)).sum()/s.sum()
def shape(p,h):
    odd=p in(16,18,42,43,44,71,79,80,53,54,50,70); s=1/h
    if p<8: s=s*(1+.4*np.cos(h*1.7))                      # piano: uneven partials
    if 24<=p<40 or 104<=p<108: s=np.abs(np.sin(np.pi*h*.18))/h   # plucked string near the bridge
    if odd: s=np.where(h%2==0,s*.12,s)
    return s+1e-9
def tonal(p,n,P,L,c0,rng):
    if L>=8:
        c=max(1,round(L/P)); P=L/c
    t=np.arange(n)-(n-L if L>=8 else 0); H=max(1,int(P*.47)); h=np.arange(1,H+1); a0=shape(p,h)
    lo,hi=-2.,6.
    for _ in range(40):
        m=(lo+hi)/2; w=(a0*h**-m)**2; lo,hi=(m,hi) if (w*h).sum()/w.sum()/P>c0 else (lo,m)
    a=a0*h**-m; ph=rng.uniform(0,2*np.pi,H); det=[0]
    if 40<=p<56 and L/P>8: det=[-1,0,1]                   # ensembles: detuned players, still seamless in the loop
    x=np.zeros(n)
    for d in det:
        for k in range(H): x+=a[k]*np.sin(2*np.pi*(h[k]/P+(d*(1+k//3)/L if L>=8 else 0))*t+ph[k]+d*1.3*(k+1))
    if 72<=p<80: x+=.04*np.std(x)*rng.standard_normal(n)*(t<0 if L>=8 else 1)
    return x
def drum(kind,tone,n,c0,rng):
    t=np.arange(n)
    w=rng.standard_normal(n); f=np.fft.rfft(w); fr=np.arange(len(f))/n
    if kind=='t':
        f0=max(.004,min(c0,.06)); y=np.sin(2*np.pi*np.cumsum(f0*(1+1.6*np.exp(-t/(n*.06))))); y=y*tone+(1-tone)*w*np.exp(-t/(n*.04)); return y
    lo,hi=0.,.5
    for _ in range(30):
        m=(lo+hi)/2; g=1/(1+((fr-m)/.10)**4); s=np.abs(f*g)**2; lo,hi=(m,hi) if (s*fr).sum()/s.sum()<c0 else (lo,m)
    y=np.fft.irfft(f*g,n); y/=y.std(); return y*(1-tone)+tone*np.sin(2*np.pi*.045*t)*np.exp(-t/(n*.12))
def make():
    use={}
    for p in sorted(Z,key=lambda p:(p>=120 or p==100,p)):
        for s,e,l0,l1,f,lo,hi,r in Z[p]: use.setdefault((s,e),(p,lo,f,(l1-l0)&0xffff))
    # General MIDI drum key names win for the standard kit
    for s,e,l0,l1,f,lo,hi,r in Z[126]:
        if use.get((s,e),(0,))[0]>=120: use[s,e]=(126,lo,f,(l1-l0)&0xffff)
    out={}
    for (s,e),(p,lo,f,L) in sorted(use.items()):
        n=e-s
        if n<=66: out[s]=enc(np.zeros(n)); continue
        rng=np.random.default_rng(s); src=alaw(b[s:e]); c0=float(cen(src))
        q=[float(np.sqrt((y**2).mean())) for y in np.array_split(src,6)]; del src
        if L<8: L=0
        if L==0 and (p>=108 or p==94): x=drum(*(DRUM.get(lo,('n',.0) if c0>.1 else ('t',.9)) if p==126 else (('t',.9) if c0<.1 else ('n',.1))),n,c0,rng)
        else: x=tonal(p,n,.244*f,L,c0,rng)
        # loudness over time; constant inside the loop so it repeats without a click
        pts=(np.arange(6)+.5)*n/6; env=np.interp(np.arange(n),pts,q)
        k=np.ones(64)/64; m=np.sqrt(np.convolve(x**2,np.ones(256)/256,'same')+1e-9) if (L==0 and p>=108) else x.std()
        x=x/m*env
        if L: a=n-L; g=np.sqrt((x[a:]**2).mean()); base=x[a:]/env[a:]; x[a:]=base/base.std()*np.mean([q[-1]]); fade=min(a,400); 
        if L and a>0 and fade>1:   # glide into the loop level
            r0=q[-1]/env[a-1]; x[a-fade:a]*=np.linspace(1,r0,fade)
        if L==0: x[-min(64,n):]*=np.linspace(1,0,min(64,n))
        out[s]=enc(np.clip(x,-32000,32000))
    return out
