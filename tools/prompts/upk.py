import struct, sys, os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
try:
    import lzo
except ImportError: lzo=None
class R:
    def __init__(s,b,o=0): s.b=b; s.o=o
    def u32(s): v=struct.unpack_from('<I',s.b,s.o)[0]; s.o+=4; return v
    def i32(s): v=struct.unpack_from('<i',s.b,s.o)[0]; s.o+=4; return v
    def u16(s): v=struct.unpack_from('<H',s.b,s.o)[0]; s.o+=2; return v
    def fstr(s):
        n=s.i32()
        if n<0: t=s.b[s.o:s.o-2*n].decode('utf-16le').rstrip('\0'); s.o+=-2*n
        else: t=s.b[s.o:s.o+n].decode('latin1').rstrip('\0'); s.o+=n
        return t
def header(b):
    r=R(b); h={}
    h['tag']=r.u32(); h['ver']=r.u16(); h['lic']=r.u16(); h['hsize']=r.i32(); h['folder']=r.fstr(); h['flags']=r.u32()
    for k in ['nameCount','nameOff','exportCount','exportOff','importCount','importOff','dependsOff','ieGuids','iGuidCount','eGuidCount','thumbOff']: h[k]=r.i32()
    r.o+=16; gens=r.i32(); r.o+=12*gens
    h['engine']=r.u32(); h['cooker']=r.u32(); h['cflags']=r.u32()
    n=r.i32(); h['chunks']=[(r.i32(),r.i32(),r.i32(),r.i32()) for _ in range(n)]
    h['afterChunks']=r.o
    return h
def decompress(b):
    h=header(b)
    if not h['chunks']: return b,h
    total=max(u+us for u,us,c,cs in h['chunks'])
    out=bytearray(total); out[:h['hsize']]=b[:h['hsize']]
    for u,us,c,cs in h['chunks']:
        r=R(b,c); tag=r.u32(); bs=r.u32(); csz=r.u32(); usz=r.u32()
        blocks=[]; got=0
        while got<usz: bc=r.u32(); bu=r.u32(); blocks.append((bc,bu)); got+=bu
        pos=u
        for bc,bu in blocks:
            d=b[r.o:r.o+bc]; r.o+=bc
            if h['cflags']&2: x=lzo.decompress(d,False,bu) if lzo else __import__('lzo1x').decompress(d,bu)
            else: import zlib; x=zlib.decompress(d)
            out[pos:pos+bu]=x; pos+=bu
    return bytes(out),h
def names(b,h):
    r=R(b,h['nameOff']); res=[]
    for _ in range(h['nameCount']): res.append(r.fstr()); r.o+=8
    return res
if __name__=='__main__':
    b=open(sys.argv[1],'rb').read(); d,h=decompress(b)
    print({k:v for k,v in h.items() if k!='chunks'}, len(h['chunks']),'chunks')
    ns=names(d,h); print(len(ns),'names'); print(ns if len(sys.argv)<3 else [n for n in ns if sys.argv[2].lower() in n.lower()])
def imports(b,h,ns):
    r=R(b,h['importOff']); res=[]
    for _ in range(h['importCount']):
        cp=r.i32();r.i32(); cn=r.i32();r.i32(); outer=r.i32(); on=r.i32(); r.i32()
        res.append((ns[cn],ns[on],outer))
    return res
def exports(b,h,ns):
    # UE3 v807 export entry; Batman adds nothing known. Fields: class,super,outer,name(2),archetype,flags(8),serialSize,serialOffset,
    # componentMap(TMap count+entries 12b), exportFlags, netObjects(count+ints), guid16, packageFlags
    r=R(b,h['exportOff']); res=[]
    for _ in range(h['exportCount']):
        cls=r.i32(); sup=r.i32(); outer=r.i32(); nm=r.i32(); num=r.i32(); arch=r.i32(); fl=r.u32(); fh=r.u32()
        r.u32(); size=r.i32(); off=r.i32(); ef=r.u32(); nn=r.i32(); r.o+=4*nn; r.o+=16; pf=r.u32()
        res.append(dict(cls=cls,outer=outer,name=ns[nm]+('' if num==0 else f'_{num-1}'),size=size,off=off))
    return res
def objname(i,imps,exps):
    if i>0: return exps[i-1]['name']
    if i<0: return imps[-i-1][1]
    return 'Class'
def head_names(path):
    # names (+ class import names) without decompressing the whole package
    f=open(path,'rb'); b=f.read(1<<16); h=header(b)
    need=h['nameOff']+1
    if h['chunks'] and h['nameOff']>=h['chunks'][0][0]:
        out=bytearray(h['hsize'] if h['hsize']<(1<<16) else 0)
        buf=bytearray()
        for u,us,c,cs in h['chunks']:
            f.seek(c); raw=f.read(cs+16+8*((us>>17)+2))
            r=R(raw,0); r.u32(); bs=r.u32(); r.u32(); usz=r.u32(); blocks=[]; got=0
            while got<usz: bc=r.u32(); bu=r.u32(); blocks.append((bc,bu)); got+=bu
            f.seek(c+r.o); data=f.read(sum(x for x,_ in blocks)); q=0
            pos=u; part=bytearray()
            for bc,bu in blocks:
                part+= (lzo.decompress(data[q:q+bc],False,bu) if lzo else __import__('lzo1x').decompress(data[q:q+bc],bu)); q+=bc
                # stop once the name table is surely covered
                if u+len(part) > h['nameOff'] + h['nameCount']*64 + 4096: break
            full=bytearray(u+len(part)); full[:len(b)]=b[:min(len(b),u)]; full[u:]=part
            try: return names(bytes(full),h),h
            except Exception: continue
    return names(b,h),h
