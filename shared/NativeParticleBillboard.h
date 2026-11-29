#pragma once
#include "NativeParticleSnapshot.h"

namespace advancedfx { namespace NativeParticles {
// Factory-independent CPU geometry for the ordinary, no-sheet billboard
// subset. All inputs/output are owned values, never native collection,
// renderer, material or mesh pointers. Material selection and mesh submission
// are separate responsibilities. Not a pixel-equivalent native renderer.
namespace Billboard {
// Exact factory globals identify one active backend; null, neither, or two
// owners are rejected. Live function-slot and code validation remains mandatory.
inline int ShaderFactoryOwner(Address api,Address dx9,Address vk){
    const bool d=api&&api==dx9,v=api&&api==vk;
    return d==v?0:d?1:2;
}
struct Camera {
    // Row-major world-to-view affine matrix (native GetMatrix(0) convention).
    std::array<float,16> View{};
    Point Origin{},Forward{};
};
struct Particle {
    Point Position{};
    float Radius=0,Rotation=0;
    std::array<std::uint8_t,4> Color{}; // RGBA
    std::uint32_t Index=0;
    SpriteUv Uv{0,0,1,1};
    float ZOffset=0;
};
struct Vertex {
    Point Position{}; // view space; caller must use identity model/view
    std::array<float,2> UV{};
    std::array<std::uint8_t,4> Color{};
};
struct Mesh {
    std::vector<Vertex> Vertices;
    std::vector<std::uint16_t> Indices;
    std::size_t Visible=0,Culled=0,NativeRotations=0;
    void Clear(){Vertices.clear();Indices.clear();Visible=Culled=NativeRotations=0;}
};
inline bool Finite(const Point &p){return std::all_of(p.begin(),p.end(),[](float v){return std::isfinite(v);});}
inline double Dot(const Point &a,const Point &b){return double(a[0])*b[0]+double(a[1])*b[1]+double(a[2])*b[2];}
inline bool CameraValid(const Camera &c){
    if(!Finite(c.Origin)||!Finite(c.Forward)||
       !std::all_of(c.View.begin(),c.View.end(),[](float v){return std::isfinite(v);}))return false;
    if(std::abs(c.View[12])>1e-4f||std::abs(c.View[13])>1e-4f||
       std::abs(c.View[14])>1e-4f||std::abs(c.View[15]-1)>1e-4f||
       std::abs(Dot(c.Forward,c.Forward)-1)>1e-3)return false;
    const Point r[3]={{c.View[0],c.View[1],c.View[2]},{c.View[4],c.View[5],c.View[6]},{c.View[8],c.View[9],c.View[10]}};
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)
        if(std::abs(Dot(r[i],r[j])-(i==j?1.:0.))>1e-3)return false;
    for(unsigned i=0;i<3;++i)
        if(std::abs(Dot(r[i],c.Origin)+c.View[i*4+3])>0.1)return false;
    // Source view space looks down negative Z. Require the independently
    // supplied forward to agree with the transform.
    return Dot(r[2],c.Forward)<-0.999;
}
inline bool BlockValid(const Frame &f,const Collection &c,unsigned a){
    if(!(c.Mask&(1u<<a)))return false;
    const auto &b=c.Attributes[a];
    const auto width=4u*Components(a);
    const std::size_t words=(b.Stride?(std::size_t(c.Active)+3)/4:1)*width;
    return (b.Stride==0||b.Stride==width)&&b.Count==words&&
        b.Start<=f.Words.size()&&words<=f.Words.size()-b.Start;
}
inline std::uint8_t ColorByte(float v){
    // Match the CPU sprite's MULSS 255, ADDSS 8388608, low byte.
    // Force separate binary32 steps, not a fused operation. The ordinary
    // engine round-to-nearest mode rounds halfway values to even.
    volatile float scaled=std::clamp(v,0.f,1.f)*255.f;
    const float rounded=scaled+8388608.f;
    std::uint32_t bits=0;std::memcpy(&bits,&rounded,4);
    return static_cast<std::uint8_t>(bits&0xffu);
}
// Decode once per immutable sample/collection if desired. Reject the entire
// collection on missing or malformed data; do not invent radius or alpha.
inline bool Prepare(const Frame &f,std::size_t index,std::vector<Particle> &out){
    out.clear();
    if(!f.Complete||!f.Appearance||index>=f.Collections.size())return false;
    const auto &c=f.Collections[index];
    if(c.Active>Layout::MaxDetachedActive)return false;
    if(!c.Active)return true;
    if(!c.Sprite.Uvs.empty()&&c.Sprite.Uvs.size()!=c.Active)return false;
    if(!std::isfinite(c.Sprite.ZOffset))return false;
    for(unsigned a:{unsigned(Position),unsigned(Radius),unsigned(Rotation),unsigned(Tint),unsigned(Alpha),unsigned(Alpha2)})
        if(!BlockValid(f,c,a))return false;
    out.reserve(c.Active);
    for(unsigned i=0;i<c.Active;++i){
        Particle p;p.Index=i;p.ZOffset=c.Sprite.ZOffset;
        if(!c.Sprite.Uvs.empty())p.Uv=c.Sprite.Uvs[i];
        if(!SpriteUvValid(p.Uv)){out.clear();return false;}
        float rgb[3]{},alpha=0,alpha2=0;
        bool ok=true;
        for(unsigned k=0;k<3;++k)
            ok=ok&&Float(f,c,Position,i,k,p.Position[k])&&Float(f,c,Tint,i,k,rgb[k]);
        ok=ok&&Float(f,c,Radius,i,0,p.Radius)&&Float(f,c,Rotation,i,0,p.Rotation)&&
            Float(f,c,Alpha,i,0,alpha)&&Float(f,c,Alpha2,i,0,alpha2);
        const float combined=alpha*alpha2;
        if(!ok||!std::isfinite(combined)||p.Radius<0||alpha<0||alpha2<0||
           std::any_of(rgb,rgb+3,[](float v){return v<0||v>1;})){
            out.clear();return false;
        }
        p.Color={ColorByte(rgb[0]),ColorByte(rgb[1]),ColorByte(rgb[2]),ColorByte(combined)};
        out.push_back(p);
    }
    if(c.Sprite.SortKnown&&!c.Sprite.Sort)std::reverse(out.begin(),out.end()); // native reverse traversal
    return true;
}
// Exact native CPU draw-list contract, verified against the supplied TF2
// x64 binary. The four kernels have no calls and read only the supplied
// attribute arrays, camera, optional scale record and RIP-relative constants.
// No actual collection, definition, renderer, material or global scratch
// pointer is passed. Native heap-sort also operates on caller-owned rows.
struct NativeDrawRow {
    std::uint32_t Key=0,Index=0;
    float Radius=0;
    std::uint32_t AlphaWord=0;
};
static_assert(sizeof(NativeDrawRow)==16,"native particle draw row ABI");
struct NativeListFunctions {
    using Kernel=void(*)(void*,const float*,const float*,const void*,const void*);
    using Compare=bool(*)(const void*,const void*);
    using Sort=void(*)(void*,int,Compare);
    std::array<Kernel,4> Kernels{}; // sorted cull/full, unsorted cull/full
    Sort SortRows=nullptr;
    Compare Less=nullptr;
    bool Ready()const{return SortRows&&Less&&std::all_of(Kernels.begin(),Kernels.end(),[](Kernel k){return k!=nullptr;});}
};
inline bool NativeListEligible(const Collection &c){
    return c.Sprite.Ready()&&c.Sprite.SortKnown&&c.Sprite.BoundsKnown&&SpriteBoundsValid(c.Sprite.Bounds);
}
inline unsigned NativeListMode(const RecordedSprite &s,const Point &origin){
    bool inside=true;
    for(unsigned i=0;i<3;++i)inside=inside&&origin[i]>=s.Bounds[i]&&origin[i]<=s.Bounds[i+3];
    return (s.Sort?0u:2u)+(inside?0u:1u);
}
inline bool ApplyNativeDrawRows(const std::vector<Particle> &values,const NativeDrawRow *rows,
                               std::size_t count,bool sorted,std::vector<Particle> &ordered){
    ordered.clear();
    if(!rows||count!=values.size()||count>Layout::MaxDetachedActive)return false;
    std::vector<const Particle*> byIndex(count,nullptr);
    for(const auto &p:values){
        if(p.Index>=count||byIndex[p.Index])return false;
        byIndex[p.Index]=&p;
    }
    std::vector<bool> seen(count,false);
    ordered.reserve(count);
    // Native CPU rendering consumes the records from end to beginning.
    for(std::size_t i=count;i--;){
        const auto &r=rows[i];
        float key=0;std::memcpy(&key,&r.Key,4);
        if(r.Index>=count||seen[r.Index]||!byIndex[r.Index]||
           !std::isfinite(r.Radius)||r.Radius<0||
           (r.AlphaWord&&(r.AlphaWord&0xffffff00u)!=0x4b000000u)||
           (sorted&&(!std::isfinite(key)||key<0||
                     (i+1<count&&r.Key>rows[i+1].Key)))){
            ordered.clear();return false;
        }
        seen[r.Index]=true;
        Particle p=*byIndex[r.Index];p.Radius=r.Radius;
        p.Color[3]=static_cast<std::uint8_t>(r.AlphaWord&0xffu);
        ordered.push_back(p);
    }
    return true;
}
inline bool PrepareNativeList(const Frame &f,std::size_t index,const Camera &camera,
    const NativeListFunctions &native,const std::vector<Particle> &values,std::vector<Particle> &ordered){
    ordered.clear();
    if(!native.Ready()||!f.Complete||!f.Appearance||index>=f.Collections.size()||!CameraValid(camera))return false;
    const auto &c=f.Collections[index];
    if(!NativeListEligible(c)||!c.Active||c.Active>Layout::MaxDetachedActive||values.size()!=c.Active)return false;
    // Private layout contains only the exact fields read by the audited leaf
    // functions; no vtable, live pointer, native factory or destructor.
    alignas(16) std::array<unsigned char,0x2598> input{};
    auto put=[&](std::size_t off,const auto &value){std::memcpy(input.data()+off,&value,sizeof(value));};
    const int active=static_cast<int>(c.Active);put(0x38,active);
    for(unsigned a:{unsigned(Position),unsigned(Radius),unsigned(Alpha),unsigned(Alpha2)}){
        if(!BlockValid(f,c,a))return false;
        const auto &block=c.Attributes[a];
        const auto ptr=static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(f.Words.data()+block.Start));
        put(0x2310+8*a,ptr);put(0x2510+8*a,std::uint64_t(block.Stride));
    }
    // The native float-to-byte trick is valid for normalized finite alpha.
    // Validate the actual historical values before calling it.
    for(unsigned i=0;i<c.Active;++i){
        float a=0,b=0,r=0;
        if(!Float(f,c,Alpha,i,0,a)||!Float(f,c,Alpha2,i,0,b)||!Float(f,c,Radius,i,0,r)||
           a<0||a>1||b<0||b>1||r<0)return false;
        for(unsigned k=0;k<3;++k){float v=0;if(!Float(f,c,Position,i,k,v)||std::abs(v)>1e7f||std::abs(camera.Origin[k])>1e7f)return false;}
    }
    // The SIMD kernels write whole four-particle blocks, including padding.
    // Allocate the full padded extent and canaries on both ends.
    const auto padded=(std::size_t(c.Active)+3)&~std::size_t(3);
    const NativeDrawRow sentinel{0x7eadbeefu,0xfedcba98u,1234.f,0x12345678u};
    std::vector<NativeDrawRow> storage(padded+2,sentinel);
    auto *rows=storage.data()+1;
    alignas(16) std::array<unsigned char,16> scale{}; // native scale flag +0xc is off
    const unsigned mode=NativeListMode(c.Sprite,camera.Origin);
    native.Kernels[mode](rows,camera.Origin.data(),camera.Forward.data(),scale.data(),input.data());
    auto intact=[&](){return !std::memcmp(&storage.front(),&sentinel,sizeof(sentinel))&&
        !std::memcmp(&storage.back(),&sentinel,sizeof(sentinel));};
    if(!intact())return false;
    if(c.Sprite.Sort)native.SortRows(rows,active,native.Less);
    return intact()&&ApplyNativeDrawRows(values,rows,c.Active,c.Sprite.Sort,ordered);
}
// The native scalar wrapper at 0x9dfa80 packs sine and cosine inputs
// into two SIMD lanes. The audited bounded SSE2 polynomial accepts four
// lanes in XMM0, returns four in XMM0, and takes no collection/renderer state.
// Keep the platform-specific vector ABI outside the portable geometry layer.
struct NativeRotationFunctions {
    using Evaluate=bool(*)(Address,float,float&,float&);
    Address Routine=0;
    Evaluate SinCos=nullptr;
    bool Ready()const{return Routine&&SinCos;}
};
inline constexpr float NativeRotationLimit=1000.f;
inline bool SpriteRotation(float angle,const NativeRotationFunctions *native,
    float &s,float &c,bool &usedNative){
    usedNative=false;
    if(!std::isfinite(angle))return false;
    if(native&&native->Ready()&&std::abs(angle)<=NativeRotationLimit){
        if(!native->SinCos(native->Routine,angle,s,c))return false;
        usedNative=true;
    }else{s=std::sin(angle);c=std::cos(angle);}
    return std::isfinite(s)&&std::isfinite(c)&&std::abs(s)<=1.0001f&&std::abs(c)<=1.0001f;
}
// Native ordinary CPU geometry has the same four-corner structure. This
// independent corner writer consumes the native draw-list and bounded native
// rotation result when available. Native context operations, z-offset
// reciprocal-square-root and exact rasterization can still differ.
inline bool Build(const std::vector<Particle> &particles,const Camera &camera,bool sort,Mesh &out,bool nativeOrder=false,
    const NativeRotationFunctions *rotation=nullptr){
    out.Clear();
    if(particles.size()>Layout::MaxDetachedActive||!CameraValid(camera))return false;
    struct Item{const Particle *P;double Distance;};
    std::vector<Item> visible;visible.reserve(particles.size());
    for(const auto &p:particles){
        if(!Finite(p.Position)||!std::isfinite(p.Radius)||!std::isfinite(p.Rotation)||p.Radius<0){out.Clear();return false;}
        const Point delta={p.Position[0]-camera.Origin[0],p.Position[1]-camera.Origin[1],p.Position[2]-camera.Origin[2]};
        if(!Finite(delta)){out.Clear();return false;}
        if(!p.Color[3]||p.Radius==0||(!nativeOrder&&Dot(delta,camera.Forward)<0)){++out.Culled;continue;}
        visible.push_back({&p,Dot(delta,delta)});
    }
    if(sort&&!nativeOrder)std::stable_sort(visible.begin(),visible.end(),[](const Item &a,const Item &b){return a.Distance>b.Distance;});
    out.Vertices.reserve(visible.size()*4);out.Indices.reserve(visible.size()*6);
    for(const auto &item:visible){
        const auto &p=*item.P;
        if(!SpriteUvValid(p.Uv)||!std::isfinite(p.ZOffset)){out.Clear();return false;}
        Point position=p.Position;
        if(p.ZOffset!=0){
            const Point delta={camera.Origin[0]-position[0],camera.Origin[1]-position[1],camera.Origin[2]-position[2]};
            const auto factor=double(p.ZOffset)/std::sqrt(Dot(delta,delta)+1.e-10);
            for(unsigned k=0;k<3;++k)position[k]=static_cast<float>(position[k]+delta[k]*factor);
        }
        const std::array<std::array<float,2>,4> uv{{{p.Uv[0],p.Uv[3]},{p.Uv[0],p.Uv[1]},{p.Uv[2],p.Uv[1]},{p.Uv[2],p.Uv[3]}}};
        Point center{};
        for(unsigned k=0;k<3;++k)
            center[k]=static_cast<float>(double(camera.View[4*k])*position[0]+double(camera.View[4*k+1])*position[1]+
                double(camera.View[4*k+2])*position[2]+camera.View[4*k+3]);
        float s=0,c=0;bool nativeRotation=false;
        if(!SpriteRotation(p.Rotation,rotation,s,c,nativeRotation)){out.Clear();return false;}
        out.NativeRotations+=nativeRotation;
        const float a=(s-c)*p.Radius,b=(s+c)*p.Radius;
        const std::array<Point,4> corners{{{center[0]+a,center[1]-b,center[2]},
            {center[0]-b,center[1]-a,center[2]},{center[0]-a,center[1]+b,center[2]},
            {center[0]+b,center[1]+a,center[2]}}};
        for(const auto &v:corners)if(!Finite(v)){out.Clear();return false;}
        const auto base=static_cast<std::uint16_t>(out.Vertices.size());
        for(unsigned i=0;i<4;++i)out.Vertices.push_back({corners[i],uv[i],p.Color});
        for(unsigned i:{0u,1u,2u,0u,2u,3u})out.Indices.push_back(static_cast<std::uint16_t>(base+i));
        ++out.Visible;
    }
    return true;
}
} // Billboard
}} // advancedfx::NativeParticles
