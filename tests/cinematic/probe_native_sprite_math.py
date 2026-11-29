#!/usr/bin/env python3
"""Optional offline Linux x86-64 probe of the supplied exact TF2 client DLL.
Requires clang++, an x86-64 host with SSE4.1, and the exact SHA-256 below.
No game entry point, DLL imports, or live renderer are used. Executes only
the identified bounded math routines in an anonymous private PE mapping.
"""
import argparse
import ctypes
import hashlib
import mmap
import platform
from pathlib import Path
import struct
import subprocess
import tempfile

CPP = r'''
#include <immintrin.h>
#include <cmath>
#include <cstdio>
using Sin4=__m128(__attribute__((vectorcall)) *)(__m128);
extern "C" int probe(void* module){
    auto f=reinterpret_cast<Sin4>((char*)module+0x9e12b0);
    auto g=reinterpret_cast<Sin4>((char*)module+0x9e1bf0);
    float maxerr=0,maxdiff=0;
    for(int i=-10000;i<=10000;++i){
        const float a=i*.1f;
        const auto x=_mm_setr_ps(a,std::abs(a)+1.5707963705062866f,0,0);
        float v[4],w[4];_mm_storeu_ps(v,f(x));_mm_storeu_ps(w,g(x));
        if(!std::isfinite(v[0])||!std::isfinite(v[1])||
           !std::isfinite(w[0])||!std::isfinite(w[1]))return 1;
        maxerr=std::fmax(maxerr,std::fmax(std::abs(v[0]-std::sin(a)),std::abs(v[1]-std::cos(a))));
        maxdiff=std::fmax(maxdiff,std::fmax(std::abs(v[0]-w[0]),std::abs(v[1]-w[1])));
    }
    std::printf("20001 angles: max error %g, max variant delta %g\n",maxerr,maxdiff);
    return maxerr<1e-4f&&maxdiff<1e-6f?0:1;
}
'''

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("client",type=Path)
    args=parser.parse_args()
    if platform.system()!="Linux" or platform.machine().lower() not in ("x86_64","amd64"):
        raise SystemExit("This optional probe requires Linux x86-64.")
    if "sse4_1" not in Path("/proc/cpuinfo").read_text():
        raise SystemExit("SSE4.1 unavailable; do not invoke the alternate native variant.")
    data=args.client.read_bytes()
    if hashlib.sha256(data).hexdigest()!="b6f45c74805edacf0cf61d965f658158fc22960f66d583ef3a6549eb56696b95":
        raise SystemExit("Exact audited client SHA-256 required.")
    off,=struct.unpack_from("<I",data,0x3c)
    count,=struct.unpack_from("<H",data,off+6)
    opt,=struct.unpack_from("<H",data,off+20)
    size,=struct.unpack_from("<I",data,off+24+56)
    with mmap.mmap(-1,size,prot=mmap.PROT_READ|mmap.PROT_WRITE|mmap.PROT_EXEC) as mapped:
        for i in range(count):
            _,_,rva,raw_size,start=struct.unpack_from("<8sIIII",data,off+24+opt+40*i)
            if rva+raw_size>size or start+raw_size>len(data):raise SystemExit("Invalid section extent.")
            mapped[rva:rva+raw_size]=data[start:start+raw_size]
        address=ctypes.addressof(ctypes.c_char.from_buffer(mapped))
        with tempfile.TemporaryDirectory() as temp:
            src=Path(temp)/"probe.cpp";lib=Path(temp)/"probe.so"
            src.write_text(CPP)
            subprocess.run(["clang++","-O2","-shared","-fPIC","-o",str(lib),str(src)],check=True)
            dll=ctypes.CDLL(str(lib))
            dll.probe.argtypes=[ctypes.c_void_p];dll.probe.restype=ctypes.c_int
            return dll.probe(address)
if __name__=="__main__":
    raise SystemExit(main())
