"""Exercise the actual pointer-hook helpers with a Windows API contract fixture."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / "shared/AfxDetours.cpp").read_text()
header = (root / "shared/AfxDetours.h").read_text()
decl = header[header.index("struct AfxPtrHook"):header.index("void MdtMemAccessBegin")]
body = source[source.index("BOOL AfxDetourPtr("):source.index("void Asm32ReplaceWithJmp")]
fixture = r"""
#include <cassert>
#include <cstdint>
#include <cstddef>
using PVOID=void*;using SIZE_T=std::size_t;using ULONG_PTR=std::uintptr_t;using DWORD=unsigned long;using BOOL=int;
constexpr BOOL FALSE=0,TRUE=1;
constexpr DWORD PAGE_READONLY=2,PAGE_EXECUTE_READWRITE=0x40,PAGE_GUARD=0x100,PAGE_NOACCESS=1,MEM_COMMIT=0x1000;
struct MEMORY_BASIC_INFORMATION{PVOID BaseAddress;SIZE_T RegionSize;DWORD Protect,State;};
PVOID table[8]{},originalA=nullptr,originalB=nullptr;
int originalFnA,originalFnB,replacementA,replacementB;
DWORD protection=PAGE_READONLY;
int calls=0;bool failOpen=false,failRestore=false,failRollbackRestore=false,badRegion=false;
SIZE_T VirtualQuery(PVOID p,MEMORY_BASIC_INFORMATION *info,SIZE_T){
    if(p!=table)return 0;
    *info={table,badRegion?sizeof(PVOID):sizeof(table),protection,MEM_COMMIT};return sizeof(*info);
}
BOOL VirtualProtect(PVOID p,SIZE_T bytes,DWORD desired,DWORD *old){
    ++calls;
    assert(p==table||p==table+1);assert(bytes<=sizeof(table));
    if(!old)return FALSE; // required Windows contract
    if(desired==PAGE_EXECUTE_READWRITE&&failOpen)return FALSE;
    if(desired==PAGE_READONLY&&((failRestore&&calls==2)||failRollbackRestore))return FALSE;
    *old=protection;protection=desired;return TRUE;
}
"""
cases = r"""
int main(){
    auto reset=[](){table[1]=&originalFnA;table[3]=&originalFnB;originalA=originalB=nullptr;
        protection=PAGE_READONLY;calls=0;failOpen=failRestore=failRollbackRestore=badRegion=false;};
    reset();
    assert(AfxDetourPtr(table+1,&replacementA,&originalA)&&originalA==&originalFnA&&table[1]==&replacementA&&protection==PAGE_READONLY);
    reset();
    const AfxPtrHook hooks[]={{1,&originalFnA,&replacementA,&originalA},{3,&originalFnB,&replacementB,&originalB}};
    using R=AfxPtrBatchResult;
    auto install=[&](){return AfxDetourPtrBatch(table,8,hooks,2);};
    auto unchanged=[&](){return table[1]==&originalFnA&&table[3]==&originalFnB&&!originalA&&!originalB;};
    assert(install()==R::Installed&&originalA==&originalFnA&&originalB==&originalFnB&&
        table[1]==&replacementA&&table[3]==&replacementB&&protection==PAGE_READONLY&&calls==2);
    reset();badRegion=true;assert(install()==R::InvalidTable&&unchanged()&&calls==0);
    reset();table[3]=&replacementB;assert(install()==R::UnexpectedSlot&&!originalA&&!originalB&&calls==0&&table[1]==&originalFnA);
    reset();failOpen=true;assert(install()==R::ProtectFailed&&unchanged()&&protection==PAGE_READONLY);
    reset();failRestore=true;assert(install()==R::RolledBack&&unchanged()&&protection==PAGE_READONLY&&calls==3);
    reset();failRollbackRestore=true;assert(install()==R::RollbackProtectionFailed&&unchanged()&&protection==PAGE_EXECUTE_READWRITE&&calls==3);
    reset();const AfxPtrHook duplicate[]={hooks[0],hooks[0]};assert(AfxDetourPtrBatch(table,8,duplicate,2)==R::UnexpectedSlot&&unchanged());
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "hooks.cpp"
    path.write_text(fixture + decl + body + cases)
    exe = Path(tmp) / "hooks"
    subprocess.run(["c++","-std=c++17","-Wall","-Wextra",str(path),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
print("Pointer hook contract and startup transaction tests passed.")
