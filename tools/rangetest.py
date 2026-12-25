# SPDX-License-Identifier: GPL-2.0-only
# rangetest.py create|remember|check IMAGE START LENGTH (sectors): create a test disk with patterns outside of the OS/2 range; remember: store the checksum of an existing disk; check: is everything outside unchanged?
import sys,hashlib,os,random
op,f,a,n=sys.argv[1],sys.argv[2],int(sys.argv[3])*512,int(sys.argv[4])*512
def digest():
    h=hashlib.sha256(); g=os.path.getsize(f)
    with open(f,'rb') as d:
        for x,y in ((0,a),(a+n,g)):
            d.seek(x)
            while x<y: b=d.read(min(1<<20,y-x)); h.update(b); x+=len(b)
    return h.hexdigest()
if op=='create':
    r=random.Random(1400)
    with open(f,'wb') as d:
        d.truncate(a+n+(200<<20)); d.write(b'ER\x02\x00'+r.randbytes(4<<20))
        d.seek(a-(16<<20)); d.write(r.randbytes(16<<20)); d.seek(a+n); d.write(r.randbytes(16<<20)); d.seek(-(4<<20),2); d.write(r.randbytes(4<<20))
    open(f+'.sum','w').write(digest()); print('created',open(f+'.sum').read()[:16])
elif op=='remember': open(f+'.sum','w').write(digest()); print('remembered',open(f+'.sum').read()[:16])
else:
    ok=digest()==open(f+'.sum').read(); d=open(f,'rb'); d.seek(a); m=d.read(512)
    print('outside unchanged' if ok else 'OUTSIDE CHANGED','| range starts with an MBR:',m[510:]==b'\x55\xaa'); sys.exit(not ok)
