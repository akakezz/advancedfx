#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <deque>
#include <cstring>
#include <limits>
#include <set>
#include <map>
#include <memory>
#include <type_traits>
#include <functional>
#include <string>
#include <vector>
#include "ParticleHistoryCodec.h"

// Read-only, exact-build TF2 x64 experiment. No native function calls, engine
// writes or persistent engine pointers. Offsets verified in the supplied PE.
namespace advancedfx { namespace NativeParticles {
using Address=std::uint64_t;
namespace Layout {
constexpr Address Manager=0x10f5020, ManagerReady=0x10f51a0, RootHead=0x60;
constexpr Address RootVtable=0xb60c70, RootCollection=0x20, RootNext=0x27b8, RootPrev=0x27c0;
constexpr Address Active=0x38, ChildHead=0x22b8, ChildNext=0x2280;
constexpr Address Xyz=0x2310, XyzStride=0x2510;
constexpr Address Definition=0x58, DefinitionName=0x240, Clock=0x34;
constexpr std::size_t AttributeCount=22, WordLimit=2u*1024u*1024u;
constexpr std::size_t MaxCollections=4096, MaxPoints=262144;
constexpr int MaxPerCollection=65536, MaxDetachedActive=5000;
}
using Point=std::array<float,3>;
// SDK attribute indices. Native tables store 32 entries; only 22 documented
// slots have known semantics, and their original 32-bit words are preserved.
enum Attribute : unsigned { Position=0, Life=1, Previous=2, Radius=3, Rotation=4,
    RotationSpeed=5, Tint=6, Alpha=7, Created=8, Sequence=9, TrailLength=10,
    ParticleId=11, Yaw=12, Sequence2=13, HitboxIndex=14, HitboxRelative=15,
    Alpha2=16, TraceP0=17, TraceP1=18, TraceHitT=19, TraceNormal=20, ControlPointIndex=21 };
inline unsigned Components(unsigned a) {
    // Actual x64 allocation mask, verified at RVA 0x8e2b70. SDK names
    // are descriptive only where this build differs (rotation and trace normal).
    return a<32 && (0x68055u & (1u<<a)) ? 3u:1u;
}
inline constexpr const char *AttributeNames[Layout::AttributeCount]={
    "xyz","life","prev_xyz","radius","rotation","rotation_speed","tint","alpha",
    "created","sequence","trail_length","id","yaw","sequence2","hitbox","hitbox_xyz",
    "alpha2","trace_p0","trace_p1","trace_t","trace_normal","cp_index"};
struct AttributeBlock {
    std::uint32_t Start=0, Count=0;
    std::uint8_t Stride=0; // 0: constant lanes, 4: scalar, 12: vec3
};
// Capture-time definition census: owned flags only, never native pointers.
// These describe registered renderer families, NOT actual pixel visibility.
enum RenderFamily : std::uint32_t {
    RenderSprite=1,RenderTrail=2,RenderRope=4,RenderVelocity=8,RenderOther=16,
    RenderNoOperators=32,RenderUnknown=64,RenderSheet=128,RenderPost=256,
    RenderSheetUnknown=512,RenderPostUnknown=1024
};
constexpr std::uint32_t RenderFamilyMask=2047;
// Owned render contract for the independently submitted ordinary CPU sprite.
// No requirement for a live effect, a leaf definition, or a factory initializer.
using SpriteUv=std::array<float,4>; // u0,v0,u1,v1
inline bool SpriteUvValid(const SpriteUv &uv){
    return std::all_of(uv.begin(),uv.end(),[](float v){return std::isfinite(v)&&v>=0&&v<=1;});
}
struct RecordedSprite {
    std::string Material;
    std::uint64_t Format=0;
    bool Ordinary=false,SortKnown=false,Sort=true,BoundsKnown=false;
    float ZOffset=0;
    std::array<float,6> Bounds{};
    std::vector<SpriteUv> Uvs; // empty = native full-texture UVs; otherwise one rect per active particle
    bool Ready()const{return Ordinary&&!Material.empty()&&Format!=0;}
};
inline bool SpriteBoundsValid(const std::array<float,6> &b){
    for(unsigned i=0;i<3;++i)if(!std::isfinite(b[i])||!std::isfinite(b[i+3])||b[i]>b[i+3])return false;
    return true;
}
// Exact 64-sequence, 1024-sample lookup used by the native CPU renderer.
// This operates only on owned values; reject unbounded/negative animation
// phases instead of emulating overflow or native out-of-range accesses.
inline bool SpriteSheetIndex(float time,float created,float life,float rate,float duration,
    bool fitLifetime,bool scaleSequence,bool clamp,unsigned &index){
    if(!std::isfinite(time)||!std::isfinite(created)||!std::isfinite(life)||!std::isfinite(rate)||time<created||rate<0)return false;
    float multiplier=0;
    if(fitLifetime)multiplier=life>0?1024.f/life:0.f;
    else{
        multiplier=rate*1024.f;
        if(scaleSequence){if(!std::isfinite(duration)||duration<=0)return false;multiplier/=duration;}
    }
    const float phase=(time-created)*multiplier;
    if(!std::isfinite(phase)||phase<0||double(phase)>2147483647.)return false;
    const auto sample=static_cast<unsigned>(phase);
    index=clamp?(std::min)(sample,1023u):sample&1023u;return true;
}
struct Collection {
    int Parent=-1; // frame-local collection index, never a live pointer
    std::uint32_t Active=0, PointStart=0, PointCount=0, Mask=0;
    float Time=0,Step=0;
    bool HasTime=false,HasStep=false;
    std::uint32_t RenderFamilies=RenderUnknown|RenderSheetUnknown|RenderPostUnknown;
    std::array<char,128> Name{};
    RecordedSprite Sprite;
    std::array<AttributeBlock,Layout::AttributeCount> Attributes{};
};
struct Frame {
    int Tick=-1;
    std::size_t Roots=0, Children=0, Active=0, Empty=0, Rejected=0;
    bool Complete=false;
    std::string Status;
    std::vector<Point> Points;
    bool Appearance=false, AppearanceComplete=false;
    std::size_t AppearanceRejected=0, NamedCollections=0, SharedConstantWords=0;
    std::vector<Collection> Collections;
    std::vector<std::uint32_t> Words;
    std::size_t Bytes() const {std::size_t bytes=sizeof(Frame)+Points.capacity()*sizeof(Point)+Status.capacity()+
        Collections.capacity()*sizeof(Collection)+Words.capacity()*sizeof(std::uint32_t);
        for(const auto &c:Collections)bytes+=c.Sprite.Material.capacity()+c.Sprite.Uvs.capacity()*sizeof(SpriteUv);return bytes;}
};
// Bit-preserving access to packed historical attributes, not engine memory.
// Constant data contains one four-wide block; the lane index still matters.
inline bool Word(const Frame &f,const Collection &c,unsigned a,unsigned particle,unsigned component,std::uint32_t &out) {
    if(a>=Layout::AttributeCount||particle>=c.Active||component>=Components(a)||!(c.Mask&(1u<<a))) return false;
    const auto &b=c.Attributes[a];
    const std::size_t offset=std::size_t(particle/4)*b.Stride+(particle&3)+component*4;
    if(offset>=b.Count||std::size_t(b.Start)+offset>=f.Words.size()) return false;
    out=f.Words[std::size_t(b.Start)+offset];return true;
}
inline bool Float(const Frame &f,const Collection &c,unsigned a,unsigned particle,unsigned component,float &out) {
    std::uint32_t bits;
    if(!Word(f,c,a,particle,component,bits)) return false;
    float value;
    std::memcpy(&value,&bits,sizeof(value));
    if(!std::isfinite(value)) return false;
    out=value;return true;
}
// Reader signature: bool(address, destination, size). Caller must establish a
// quiescent engine-thread capture boundary and verify module identity.
template<class Reader>
Frame Capture(Address module,int tick,Reader read,bool appearance=false,
    const std::function<bool(Address,std::string&,std::uint64_t&)> &materialIdentity={}) {
    using namespace Layout;
    Frame f; f.Tick=tick; f.Appearance=appearance;
    auto get=[&](Address a,auto &v){return a>=0x10000 && read(a,&v,sizeof(v));};
    std::uint32_t ready=0;
    Address root=0;
    if(!get(module+ManagerReady,ready) || !(ready&1) ||
       !get(module+Manager+RootHead,root)) {f.Status="Manager not initialized/readable";return f;}
    f.Complete=true; f.AppearanceComplete=appearance;
    std::set<Address> roots, collections;
    std::vector<float> packed;
    // Intern identical constant SIMD blocks within a snapshot. Keys include
    // width and all lane bits; varying blocks are kept independent.
    std::map<std::array<std::uint32_t,13>,std::uint32_t> constants;
    std::map<Address,std::uint32_t> rendererFamilies; // callback-local definition lookup only
    std::map<Address,RecordedSprite> materialIdentities;
    std::size_t sheetUvCount=0; // bounded across the whole frame
    auto bad=[&](){++f.Rejected;f.Complete=false;};
    auto appearanceBad=[&](){++f.AppearanceRejected;f.AppearanceComplete=false;};
    auto copyAppearance=[&](Address c,Collection &item,Address capturedXyz,Address capturedStride,bool havePosition) {
        Address def=0,name=0;
        if(get(c+Definition,def)&&def>=0x10000&&get(def+DefinitionName,name)&&name>=0x10000) {
            // Fast bounded copy; fallback handles a string near an unreadable page.
            std::array<char,128> nameBytes{};
            bool ok=read(name,nameBytes.data(),nameBytes.size());
            if(!ok) {
                nameBytes.fill(0);
                for(std::size_t i=0;i<nameBytes.size();++i) {
                    if(!get(name+i,nameBytes[i])) break;
                    if(!nameBytes[i]) {ok=true;break;}
                }
            }
            if(ok&&nameBytes[0]&&std::find(nameBytes.begin(),nameBytes.end(),'\0')!=nameBytes.end()) {
                const auto end=std::find(nameBytes.begin(),nameBytes.end(),'\0');
                std::copy(nameBytes.begin(),end,item.Name.begin());++f.NamedCollections;
            } else appearanceBad();
        } else appearanceBad();
        if(get(c+Clock,item.Time)&&std::isfinite(item.Time)) item.HasTime=true;
        else appearanceBad();
        if(get(c+0x3c,item.Step)&&std::isfinite(item.Step)&&item.Step>=0&&item.Step<=10000.f)item.HasStep=true;
        else item.Step=0;
        if(!item.Active) return; // empty nodes still preserve hierarchy/name/clock
        // The exact client Render at 0x8e4840 dispatches definition +0x268
        // array / +0x278 count through each operator's virtual +0x48.
        // Inventory at capture time instead of guessing from future live effects.
        if(def>=0x10000){
            auto known=rendererFamilies.find(def);
            if(known==rendererFamilies.end()){
                std::uint32_t families=0;int count=-1;Address array=0;
                if(!get(def+0x278,count)||count<0||count>256)families=RenderUnknown;
                else if(!count)families=RenderNoOperators;
                else if(!get(def+0x268,array)||array<0x10000||array>UINT64_MAX-8*std::uint64_t(count))families=RenderUnknown;
                else for(int i=0;i<count;++i){
                    Address op=0,vt=0,fn=0;
                    if(!get(array+8*std::uint64_t(i),op)||!get(op,vt)||vt<0x10000||vt>UINT64_MAX-0x48||!get(vt+0x48,fn)||!fn){families|=RenderUnknown;continue;}
                    if(vt==module+0xe0a2b8&&fn==module+0x8f5a00)families|=RenderSprite;
                    else if(vt==module+0xe0a408&&fn==module+0x8f67f0)families|=RenderTrail;
                    else if(vt==module+0xe0a558&&fn==module+0x8f7370)families|=RenderRope;
                    else if(vt==module+0xe0a6a8&&fn==module+0x8f98b0)families|=RenderVelocity;
                    else families|=RenderOther;
                }
                known=rendererFamilies.emplace(def,families).first;
            }
            item.RenderFamilies=known->second;
        }
        Address sheet=0,post=0;
        item.RenderFamilies&=~(RenderSheetUnknown|RenderPostUnknown);
        if(!get(c+0x10,sheet))item.RenderFamilies|=RenderSheetUnknown;else if(sheet)item.RenderFamilies|=RenderSheet;
        if(!get(c+0x2788,post))item.RenderFamilies|=RenderPostUnknown;else if(post)item.RenderFamilies|=RenderPost;
        // Capture the exact simple CPU branch's inputs while the effect exists.
        // Children are captured independently; no recursive factory invocation.
        Address spriteOperator=0;
        if(materialIdentity&&(item.RenderFamilies==RenderSprite||item.RenderFamilies==(RenderSprite|RenderSheet))&&def>=0x10000&&def<=UINT64_MAX-0x3fa){
            int count=0,orientation=-1;Address array=0,op=0,vt=0,fn=0,offsets=0,offset=0,scratch=0,scratchSize=0,material=0;
            unsigned char aux=1,flags=0;float z=1;
            const bool ordinary=get(def+0x278,count)&&count==1&&get(def+0x268,array)&&get(array,op)&&
                get(op,vt)&&vt==module+0xe0a2b8&&get(vt+0x48,fn)&&fn==module+0x8f5a00&&
                get(op+0x74,orientation)&&orientation==0&&get(def+0x218,scratchSize)&&scratchSize<=0x100000&&
                get(def+0x348,offsets)&&get(offsets,offset)&&offset<=scratchSize&&scratchSize-offset>=0x15&&
                get(c+0x2278,scratch)&&scratch>=0x10000&&scratch<=UINT64_MAX-offset-0x15&&
                get(scratch+offset+0x14,aux)&&!aux&&get(scratch+offset+0x10,z)&&std::isfinite(z)&&std::abs(z)<=100000.f&&
                get(def+0x3fa,flags)&&(flags&1)&&get(def+0x148,material)&&material>=0x10000;
            if(ordinary){
                auto found=materialIdentities.find(material);
                if(found==materialIdentities.end()){
                    RecordedSprite identity;
                    identity.Ordinary=materialIdentity(material,identity.Material,identity.Format)&&
                        !identity.Material.empty()&&identity.Material.size()<=259&&identity.Format;
                    if(!identity.Ordinary)identity={};
                    found=materialIdentities.emplace(material,std::move(identity)).first;
                }
                item.Sprite=found->second;
                if(item.Sprite.Ready()){
                    spriteOperator=op;item.Sprite.ZOffset=z;
                    unsigned char sort=0;
                    if(get(def+0x3f8,sort)&&sort<=1){item.Sprite.SortKnown=true;item.Sprite.Sort=sort!=0;}
                    std::array<float,6> bounds{};
                    if(get(c+0x22c4,bounds)&&SpriteBoundsValid(bounds)){item.Sprite.BoundsKnown=true;item.Sprite.Bounds=bounds;}
                }
            }
        }
        std::array<Address,AttributeCount> pointers{},strides{};
        // One bounded read of the two verified attribute tables, with the
        // original narrow fallback for inaccessible intervening bytes.
        constexpr std::size_t TableBytes=std::size_t(XyzStride-Xyz)+sizeof(strides);
        std::array<unsigned char,TableBytes> tables{};
        if(c>=0x10000&&c<=(std::numeric_limits<Address>::max)()-Xyz-TableBytes&&
           read(c+Xyz,tables.data(),tables.size())){
            std::memcpy(pointers.data(),tables.data(),sizeof(pointers));
            std::memcpy(strides.data(),tables.data()+std::size_t(XyzStride-Xyz),sizeof(strides));
        }else if(!get(c+Xyz,pointers)||!get(c+XyzStride,strides)) {appearanceBad();return;}
        for(unsigned a=0;a<AttributeCount;++a) {
            const auto ptr=pointers[a],stride=strides[a];
            const auto width=std::size_t(4*Components(a));
            // Unused slots may be null. Record absence, not invented defaults.
            if(!ptr) {if(stride) appearanceBad();continue;}
            if(ptr<0x10000||(stride!=0&&stride!=width)) {appearanceBad();continue;}
            const auto words=(stride?(std::size_t(item.Active)+3)/4:1)*width;
            // Position was already read for diagnostic points in this
            // quiescent capture. Reuse its exact bytes only when the fresh
            // appearance table independently agrees on address and stride.
            auto copyWords=[&](std::uint32_t *out){
                if(a==Position&&havePosition&&ptr==capturedXyz&&stride==capturedStride&&words==packed.size()){
                    std::memcpy(out,packed.data(),words*sizeof(std::uint32_t));
                    return true;
                }
                return read(ptr,out,words*sizeof(std::uint32_t));
            };
            if(!stride) {
                std::array<std::uint32_t,13> key{};
                key[0]=static_cast<std::uint32_t>(words);
                if(!copyWords(key.data()+1)) {appearanceBad();continue;}
                auto found=constants.find(key);
                std::uint32_t start=0;
                if(found!=constants.end()) {start=found->second;f.SharedConstantWords+=words;}
                else {
                    if(words>WordLimit-f.Words.size()) {appearanceBad();continue;}
                    start=static_cast<std::uint32_t>(f.Words.size());
                    f.Words.insert(f.Words.end(),key.begin()+1,key.begin()+1+words);
                    constants.emplace(key,start);
                }
                item.Attributes[a]={start,static_cast<std::uint32_t>(words),0};
                item.Mask|=1u<<a;
                continue;
            }
            if(words>WordLimit-f.Words.size()) {appearanceBad();continue;}
            const auto start=f.Words.size();
            f.Words.resize(start+words);
            if(!copyWords(f.Words.data()+start)) {
                f.Words.resize(start);appearanceBad();continue;
            }
            item.Attributes[a]={static_cast<std::uint32_t>(start),static_cast<std::uint32_t>(words),static_cast<std::uint8_t>(stride)};
            item.Mask|=1u<<a;
        }
        // Capture sheet UVs AFTER copying indexed attributes. The native
        // renderer reads the same sequence, age, and lifetime to select an
        // already generated sample; no texture/sheet address survives here.
        if(item.Sprite.Ready()&&sheet){
            bool ok=item.HasTime&&spriteOperator>=0x10000&&spriteOperator<=UINT64_MAX-0x74&&
                sheet>=0x10000&&sheet<=UINT64_MAX-0x488&&item.Active<=MaxDetachedActive&&
                item.Active<=MaxPoints-sheetUvCount;
            float rate=0;unsigned char fit=0,scale=0;
            ok=ok&&get(spriteOperator+0x68,rate)&&get(spriteOperator+0x70,fit)&&get(spriteOperator+0x71,scale)&&fit<=1&&scale<=1;
            struct SequenceInfo {Address Samples=0;int Count=0;unsigned char Clamp=0;float Duration=0;};
            std::map<unsigned,SequenceInfo> sequences;
            std::map<unsigned,SpriteUv> samples; // sequence*1024+index, callback-local
            if(ok)item.Sprite.Uvs.reserve(item.Active);
            for(unsigned i=0;ok&&i<item.Active;++i){
                float seq=0;
                if(!Float(f,item,Sequence,i,0,seq)||seq<0||seq>=64){ok=false;break;}
                const auto sequence=static_cast<unsigned>(seq);
                auto found=sequences.find(sequence);
                if(found==sequences.end()){
                    SequenceInfo info;
                    if(!get(sheet+8+8*sequence,info.Samples)||info.Samples<0x10000||info.Samples>UINT64_MAX-1024*0x44||
                       !get(sheet+0x288+4*sequence,info.Count)||info.Count<=0||info.Count>1024||
                       !get(sheet+0x208+sequence,info.Clamp)||info.Clamp>1||
                       !get(sheet+0x388+4*sequence,info.Duration)){ok=false;break;}
                    found=sequences.emplace(sequence,info).first;
                }
                const auto &info=found->second;
                unsigned index=0;
                if(info.Count!=1){
                    float created=0,life=0;
                    if(!Float(f,item,Created,i,0,created)||(fit&&!Float(f,item,Life,i,0,life))||
                       !SpriteSheetIndex(item.Time,created,life,rate,info.Duration,fit!=0,scale!=0,info.Clamp!=0,index)){ok=false;break;}
                }
                const unsigned key=sequence*1024+index;
                auto uv=samples.find(key);
                if(uv==samples.end()){
                    SpriteUv value{};
                    if(!get(info.Samples+0x44*index,value)||!SpriteUvValid(value)){ok=false;break;}
                    uv=samples.emplace(key,value).first;
                }
                item.Sprite.Uvs.push_back(uv->second);
            }
            if(!ok)item.Sprite={};else sheetUvCount+=item.Sprite.Uvs.size();
        }
    };
    auto walk=[&](auto &&self,Address c,bool child,unsigned depth,int parent)->void {
        if(!c || depth>32 || collections.size()>=MaxCollections || !collections.insert(c).second) {bad();return;}
        if(child) ++f.Children;
        int count=0; Address children=0;
        if(!get(c+Active,count)||!get(c+ChildHead,children)||count<0||count>MaxPerCollection) {bad();return;}
        f.Active+=std::size_t(count);
        const auto start=f.Points.size();
        Address xyz=0,stride=0;
        bool havePosition=false;
        if(!count) ++f.Empty;
        else {
            // Position uses four-wide SoA blocks, 12 floats per block; a
            // zero stride is the SDK's shared constant-attribute representation.
            if(!get(c+Xyz,xyz)||!get(c+XyzStride,stride)||xyz<0x10000||
               (stride!=12 && stride!=0)||f.Points.size()+std::size_t(count)>MaxPoints) bad();
            else {
                const auto blocks=(std::size_t(count)+3)/4;
                packed.resize((stride?blocks:1)*12);
                if(!read(xyz,packed.data(),packed.size()*sizeof(float))) bad();
                else {
                    havePosition=true;
                    for(int i=0;i<count;++i) {
                        const auto offset=(std::size_t(i)/4)*std::size_t(stride)+(i&3);
                        Point p{packed[offset],packed[offset+4],packed[offset+8]};
                        if(!std::isfinite(p[0])||!std::isfinite(p[1])||!std::isfinite(p[2])) {bad();continue;}
                        f.Points.push_back(p);
                    }
                }
            }
        }
        int node=-1;
        if(appearance) {
            Collection item;
            item.Parent=parent;item.Active=static_cast<std::uint32_t>(count);
            item.PointStart=static_cast<std::uint32_t>(start);
            item.PointCount=static_cast<std::uint32_t>(f.Points.size()-start);
            copyAppearance(c,item,xyz,stride,havePosition);
            node=static_cast<int>(f.Collections.size());
            f.Collections.push_back(std::move(item));
        }
        while(children) {
            if(collections.size()>=MaxCollections || collections.count(children) || depth>=32) {bad();break;}
            Address next=0;
            if(!get(children+ChildNext,next)) {bad();break;}
            self(self,children,true,depth+1,node);
            children=next;
        }
    };
    Address previous=0;
    while(root) {
        if(roots.size()>=MaxCollections||collections.size()>=MaxCollections||!roots.insert(root).second) {bad();break;}
        Address vt=0,next=0,prev=0;
        if(!get(root,vt)||vt!=module+RootVtable||!get(root+RootNext,next)||
           !get(root+RootPrev,prev)||prev!=previous) {bad();break;}
        ++f.Roots;
        walk(walk,root+RootCollection,false,0,-1);
        previous=root;root=next;
    }
    if(!f.Complete) f.AppearanceComplete=false;
    // The geometrically growing capture buffers can retain almost twice
    // their useful payload. Tighten large excess capacities before history.
    if(appearance) {
        auto compact=[](auto &v) {
            if(v.capacity()>v.size()+v.size()/8+64) {
                using V=std::decay_t<decltype(v)>;
                V(v.begin(),v.end()).swap(v);
            }
        };
        compact(f.Points);compact(f.Collections);compact(f.Words);
    }
    f.Status=f.Complete?"Native position snapshot":"Incomplete native position snapshot";
    return f;
}
// A dry-run copy plan for a newly created detached collection. No writes until
// every selected node and buffer is validated. Only varying owned buffers
// are copied; constants are compared, not written. No active count is changed.
struct CopyOp {
    Address Destination=0;
    std::uint32_t Start=0,Count=0;
};
// Merge only adjacent verified ranges within the same native allocation.
// Do not write padding/gaps or constants, and never bridge collection boundaries.
inline void AppendCopy(std::vector<CopyOp> &copies,std::size_t collectionStart,CopyOp op){
    if(copies.size()>collectionStart){
        auto &last=copies.back();
        const auto maxAddress=(std::numeric_limits<Address>::max)();
        const auto maxCount=(std::numeric_limits<std::uint32_t>::max)();
        const auto bytes=Address(last.Count)*sizeof(std::uint32_t);
        if(last.Count&&op.Count&&last.Destination<=maxAddress-bytes&&last.Destination+bytes==op.Destination&&
           last.Start<=maxCount-last.Count&&last.Start+last.Count==op.Start&&last.Count<=maxCount-op.Count){
            last.Count+=op.Count;return;
        }
    }
    copies.push_back(op);
}
struct RestoreBinding {Address Native=0;std::size_t Recorded=0;Address Definition=0;};
// Exact adjacent native clock/active-block fields at +0x20..+0x37.
// The active count at +0x38 is deliberately committed separately, last.
inline std::array<std::uint32_t,6> ActivationPrefix(float time,int active){
    std::array<std::uint32_t,6> words{};std::uint32_t bits=0;std::memcpy(&bits,&time,sizeof(bits));
    words[0]=words[1]=words[2]=words[3]=words[5]=bits;
    words[4]=static_cast<std::uint32_t>((active+3)/4);return words;
}
struct RestorePlan {
    std::vector<CopyOp> Copies;
    std::vector<RestoreBinding> Bindings;
    std::size_t Nodes=0,Particles=0,Constants=0,ConstantDifferences=0,Missing=0;
    std::string Error;
    // Reuse allocations only. No previous native address or result is
    // logically retained when preparing another detached allocation.
    void Reset(){
        Copies.clear();Bindings.clear();Error.clear();
        Nodes=Particles=Constants=ConstantDifferences=Missing=0;
    }
};
// Recorded topology is reused across all detached tree attempts in one callback.
using ChildIndex=std::vector<std::vector<std::size_t>>;
inline bool BuildChildIndex(const Frame &f,ChildIndex &children) {
    children.clear();
    if(f.Collections.size()>Layout::MaxCollections)return false;
    children.resize(f.Collections.size());
    for(std::size_t i=0;i<f.Collections.size();++i){
        const auto parent=f.Collections[i].Parent;
        if(parent==-1)continue;
        if(parent<0||static_cast<std::size_t>(parent)>=i){children.clear();return false;}
        children[parent].push_back(i);
    }
    return true;
}
// A recorded-only rejection pass. These checks mirror conditions already
// enforced by PlanDetached and the native draw gate; they do not assume
// which attributes an unknown renderer actually uses. An incompatible
// ancestor must not prevent a compatible child from being tried separately.
enum class ReplayPrerequisite : unsigned char {Ready,Name,Clock,Capacity,Mask,Block,Descendant};
inline const char *ReplayPrerequisiteReason(ReplayPrerequisite reason){
    switch(reason){
        case ReplayPrerequisite::Name:return "recorded definition name missing or unterminated";
        case ReplayPrerequisite::Clock:return "recorded collection clock missing or invalid";
        case ReplayPrerequisite::Capacity:return "recorded active count exceeds detached capacity";
        case ReplayPrerequisite::Mask:return "recorded appearance attributes missing";
        case ReplayPrerequisite::Block:return "recorded appearance block invalid";
        case ReplayPrerequisite::Descendant:return "recorded descendant cannot be restored";
        default:return "recorded prerequisites satisfied";
    }
}
inline bool BuildReplayPrerequisites(const Frame &f,std::vector<ReplayPrerequisite> &out){
    using namespace Layout;
    out.clear();
    if(!f.Complete||!f.Appearance||f.Collections.size()>MaxCollections||f.Words.size()>WordLimit)return false;
    out.resize(f.Collections.size(),ReplayPrerequisite::Ready);
    constexpr std::uint32_t all=(std::uint32_t(1)<<AttributeCount)-1;
    for(std::size_t i=0;i<f.Collections.size();++i){
        const auto &c=f.Collections[i];
        if(c.Parent!=-1&&(c.Parent<0||static_cast<std::size_t>(c.Parent)>=i)){out.clear();return false;}
        auto &why=out[i];
        if(!c.Name[0]||std::find(c.Name.begin(),c.Name.end(),'\0')==c.Name.end())why=ReplayPrerequisite::Name;
        else if(!c.HasTime||!std::isfinite(c.Time))why=ReplayPrerequisite::Clock;
        else if(c.Active>MaxDetachedActive)why=ReplayPrerequisite::Capacity;
        else if(c.Active){
            if(c.Mask!=all){why=ReplayPrerequisite::Mask;continue;}
            for(unsigned a=0;a<AttributeCount;++a){
                const auto &b=c.Attributes[a];const auto width=4u*Components(a);
                const auto words=(b.Stride?(std::size_t(c.Active)+3)/4:1)*width;
                if((b.Stride&&b.Stride!=width)||b.Count!=words||b.Start>f.Words.size()||words>f.Words.size()-b.Start){
                    why=ReplayPrerequisite::Block;break;
                }
            }
        }
    }
    for(std::size_t i=f.Collections.size();i--;){
        const int parent=f.Collections[i].Parent;
        if(parent>=0&&out[i]!=ReplayPrerequisite::Ready&&out[parent]==ReplayPrerequisite::Ready)
            out[parent]=ReplayPrerequisite::Descendant;
    }
    return true;
}
// Capture completeness alone does not authorize blanket live isolation.
inline bool RecordedIsolationReadyWithPrerequisites(const Frame &f,const std::vector<ReplayPrerequisite> &why){
    if(!f.Complete||!f.Appearance||!f.AppearanceComplete||f.Rejected||f.AppearanceRejected||why.size()!=f.Collections.size())return false;
    std::vector<bool> active(f.Collections.size());
    std::size_t count=0;
    for(std::size_t i=f.Collections.size();i--;){
        const auto &c=f.Collections[i];count+=c.Active;
        active[i]=active[i]||c.Active!=0;
        if(active[i]&&why[i]!=ReplayPrerequisite::Ready)return false;
        if(c.Parent>=0&&active[i])active[c.Parent]=true;
    }
    return count==f.Active&&count==f.Points.size();
}
inline bool RecordedIsolationReady(const Frame &f){
    std::vector<ReplayPrerequisite> why;
    return BuildReplayPrerequisites(f,why)&&RecordedIsolationReadyWithPrerequisites(f,why);
}
inline std::vector<std::size_t> ReplaySubtreeCounts(const Frame &f){
    std::vector<std::size_t> active(f.Collections.size());
    for(std::size_t i=f.Collections.size();i--;){
        active[i]+=f.Collections[i].Active;
        const auto parent=f.Collections[i].Parent;
        if(parent>=0)active[parent]+=active[i];
    }
    return active;
}
template<class Attempt>
void WalkReplayForest(const Frame &f,const ChildIndex &children,const std::vector<std::size_t> &active,Attempt attempt){
    auto walk=[&](auto &&self,std::size_t i,unsigned depth)->void {
        if(depth>32||!active[i])return;
        if(attempt(i,active[i]))return;
        for(auto c:children[i])self(self,c,depth+1);
    };
    for(std::size_t i=0;i<f.Collections.size();++i)if(f.Collections[i].Parent==-1)walk(walk,i,0);
}
// Only derived data from a single immutable decoded lease. No engine pointers,
// native resources, or native gate results are cached. Never keep the lease
// alive just for this preparation (large appearance buffers remain evictable).
class ReplayPreparation {
public:
    explicit ReplayPreparation(const std::shared_ptr<const Frame> &sample):Source(sample){
        if(!sample||!BuildChildIndex(*sample,Children_)||!BuildReplayPrerequisites(*sample,Prerequisites_))return;
        Active_=ReplaySubtreeCounts(*sample);
        IsolationReady_=RecordedIsolationReadyWithPrerequisites(*sample,Prerequisites_);
        Valid_=true;
    }
    bool Matches(const Frame &f)const{return Source.lock().get()==&f;}
    bool Valid()const{return Valid_;}
    bool IsolationReady()const{return Valid_&&IsolationReady_;}
    const ChildIndex &Children()const{return Children_;}
    const std::vector<ReplayPrerequisite> &Prerequisites()const{return Prerequisites_;}
    template<class Attempt>
    void Walk(const Frame &f,Attempt attempt)const{
        if(Valid_&&Matches(f))WalkReplayForest(f,Children_,Active_,attempt);
    }
private:
    std::weak_ptr<const Frame> Source;
    ChildIndex Children_;
    std::vector<ReplayPrerequisite> Prerequisites_;
    std::vector<std::size_t> Active_;
    bool Valid_=false,IsolationReady_=false;
};
template<class Reader>
RestorePlan PlanDetached(const Frame &f,std::size_t index,Address root,Reader read,const ChildIndex *prepared=nullptr,RestorePlan plan={}) {
    using namespace Layout;
    plan.Reset();
    auto get=[&](Address a,auto &v){return a>=0x10000&&read(a,&v,sizeof(v));};
    auto fail=[&](const char *why){if(plan.Error.empty()) plan.Error=why;};
    if(!f.Complete||!f.Appearance||index>=f.Collections.size()||!root) {fail("No recorded appearance collection");return plan;}
    ChildIndex local;
    if(!prepared){if(!BuildChildIndex(f,local)){fail("Recorded hierarchy invalid");return plan;}prepared=&local;}
    if(prepared->size()!=f.Collections.size()){fail("Recorded hierarchy index invalid");return plan;}
    std::set<Address> visited;
    auto walk=[&](auto &&self,std::size_t i,Address c,unsigned depth)->void {
        if(!plan.Error.empty()) return;
        if(!c||depth>32||!visited.insert(c).second||visited.size()>MaxCollections) {fail("Detached hierarchy invalid");return;}
        const auto &old=f.Collections[i];
        Address def=0,name=0,child=0;
        int active=0,capacity=0,maxAllowed=0;
        // These three verified fields are contiguous. Prefer one bounded read;
        // retain the original narrow reads if the platform reader rejects it.
        std::array<unsigned char,16> header{};
        bool headerOk=c>=0x10000&&read(c+Definition,header.data(),header.size());
        if(headerOk){
            std::memcpy(&def,header.data(),sizeof(def));
            std::memcpy(&capacity,header.data()+8,sizeof(capacity));
            std::memcpy(&maxAllowed,header.data()+12,sizeof(maxAllowed));
        }else headerOk=get(c+Definition,def)&&get(c+0x60,capacity)&&get(c+0x64,maxAllowed);
        if(!headerOk||!def||!get(def+DefinitionName,name)||!name||
           !get(c+Active,active)||active!=0||
           maxAllowed<0||maxAllowed>MaxDetachedActive||capacity<maxAllowed||capacity>5008||
           old.Active>static_cast<unsigned>(maxAllowed)||!get(c+ChildHead,child)) {
            fail("Detached collection capacity/state mismatch");return;
        }
        if(!old.Name[0]) {fail("Recorded definition unavailable");return;}
        // Read exactly the recorded name including its NUL.
        const auto end=std::find(old.Name.begin(),old.Name.end(),'\0');
        if(end==old.Name.end()){fail("Recorded definition name unterminated");return;}
        const auto length=std::size_t(end-old.Name.begin())+1;
        std::array<char,128> actual{};
        if(!read(name,actual.data(),length)||!std::equal(actual.begin(),actual.begin()+length,old.Name.begin())){
            fail("Detached definition name mismatch");return;
        }
        ++plan.Nodes;plan.Particles+=old.Active;plan.Bindings.push_back({c,i,def});
        if(old.Active) {
            std::array<Address,32> ptr{},stride{};
            Address memory=0;
            // The allocation base and both 32-entry attribute tables are
            // inside one bounded collection region. Copy only the fields
            // already used by the narrow path; ignore intervening bytes.
            constexpr Address TableBase=0x22e8;
            constexpr std::size_t TableBytes=std::size_t(XyzStride-TableBase)+sizeof(stride);
            static_assert(TableBytes==0x328,"verified detached table span");
            std::array<unsigned char,TableBytes> tables{};
            bool tablesOk=c>=0x10000&&c<=(std::numeric_limits<Address>::max)()-TableBase-TableBytes&&read(c+TableBase,tables.data(),tables.size());
            if(tablesOk){
                std::memcpy(&memory,tables.data(),sizeof(memory));
                std::memcpy(ptr.data(),tables.data()+std::size_t(Xyz-TableBase),sizeof(ptr));
                std::memcpy(stride.data(),tables.data()+std::size_t(XyzStride-TableBase),sizeof(stride));
            }else tablesOk=get(c+Xyz,ptr)&&get(c+XyzStride,stride)&&get(c+TableBase,memory);
            if(!tablesOk||memory<0x10000||
               memory>(std::numeric_limits<Address>::max)()-15) {
                fail("Detached attribute table unavailable");return;
            }
            Address next=(memory+15)&~Address(15);
            const auto collectionStart=plan.Copies.size();
            // Allocation lays out each varying attribute consecutively, using
            // padded capacity and the binary's component mask. Verify all slots,
            // including undocumented slots, before accepting any write.
            for(unsigned a=0;a<32;++a) {
                const auto width=4u*Components(a);
                if(stride[a]) {
                    if(stride[a]!=width||ptr[a]!=next) {fail("Detached varying buffer layout mismatch");return;}
                    const auto bytes=Address(capacity)*Components(a)*sizeof(std::uint32_t);
                    if(next>(std::numeric_limits<Address>::max)()-bytes){fail("Detached varying buffer address overflow");return;}
                    next+=bytes;
                }
                if(a>=AttributeCount) continue;
                if(!(old.Mask&(1u<<a))) {++plan.Missing;continue;}
                const auto &b=old.Attributes[a];
                const auto words=(stride[a]?(std::size_t(old.Active)+3)/4:1)*width;
                if(!ptr[a]||b.Stride!=stride[a]||b.Count!=words||
                   std::size_t(b.Start)>f.Words.size()||words>f.Words.size()-b.Start) {
                    fail("Recorded and detached attribute layouts differ");return;
                }
                if(stride[a]) AppendCopy(plan.Copies,collectionStart,{ptr[a],b.Start,b.Count});
                else {
                    std::array<std::uint32_t,12> current{};
                    if(!read(ptr[a],current.data(),words*sizeof(std::uint32_t))) {fail("Detached constant unreadable");return;}
                    ++plan.Constants;
                    if(!std::equal(current.begin(),current.begin()+words,f.Words.begin()+b.Start)) ++plan.ConstantDifferences;
                }
            }
        }
        for(const auto j:(*prepared)[i]) {
            if(j<=i||j>=f.Collections.size()||f.Collections[j].Parent!=static_cast<int>(i)){fail("Recorded child index mismatch");return;}
            Address next=0;
            if(!child||!get(child+ChildNext,next)) {fail("Detached child missing");return;}
            self(self,j,child,depth+1);child=next;
        }
        if(child) fail("Detached definition has additional children");
    };
    walk(walk,index,root,0);
    if(!plan.Error.empty()) {plan.Copies.clear();plan.Bindings.clear();}
    return plan;
}
// Store explicit fields rather than C++ object representation/padding.
// Byte-plane packing of 32-bit words improves matches among nearby floats
// and repeated integer attributes, without changing a single bit.
namespace HistoryStorage {
using Bytes=HistoryCodec::Bytes;
struct Writer {
    Bytes Data;
    void U(std::uint32_t v) {
        for(unsigned k=0;k<4;++k) Data.push_back(static_cast<std::uint8_t>(v>>(8*k)));
    }
    void F(float v) {std::uint32_t b;std::memcpy(&b,&v,4);U(b);}
    void Text(const char *s,std::size_t n) {
        U(static_cast<std::uint32_t>(n));Data.insert(Data.end(),s,s+n);
    }
};
struct Reader {
    const Bytes &Data;std::size_t Pos=0;bool Ok=true;
    std::uint32_t U() {
        if(!Ok||Data.size()-Pos<4){Ok=false;return 0;}
        std::uint32_t v=0;
        for(unsigned k=0;k<4;++k) v|=std::uint32_t(Data[Pos++])<<(8*k);
        return v;
    }
    float F(){const auto b=U();float v;std::memcpy(&v,&b,4);return v;}
    bool Text(std::string &out,std::size_t max) {
        const auto n=U();
        if(!Ok||n>max||n>Data.size()-Pos){Ok=false;return false;}
        out.assign(reinterpret_cast<const char*>(Data.data()+Pos),n);Pos+=n;return true;
    }
};
inline Bytes Pack(const Frame &f) {
    Writer w;
    w.Data.reserve(f.Points.size()*12+f.Words.size()*4+f.Collections.size()*128+128);
    w.U(static_cast<std::uint32_t>(f.Roots));w.U(static_cast<std::uint32_t>(f.Children));
    w.U(static_cast<std::uint32_t>(f.Active));w.U(static_cast<std::uint32_t>(f.Empty));w.U(static_cast<std::uint32_t>(f.Rejected));
    w.U((f.Complete?1u:0u)|(f.Appearance?2u:0u)|(f.AppearanceComplete?4u:0u));
    w.U(static_cast<std::uint32_t>(f.AppearanceRejected));w.U(static_cast<std::uint32_t>(f.NamedCollections));
    w.U(static_cast<std::uint32_t>(f.SharedConstantWords));
    w.Text(f.Status.data(),f.Status.size());
    w.U(static_cast<std::uint32_t>(f.Points.size()));
    // If all positions can be reproduced bit-for-bit from the packed XYZ
    // attribute, omit the second copy; otherwise keep the diagnostic points.
    bool derive=f.Appearance&&f.Complete&&!f.Collections.empty();
    std::size_t next=0;
    if(derive) for(const auto &c:f.Collections) {
        if(c.PointStart!=next||c.PointCount!=c.Active||next>f.Points.size()||c.Active>f.Points.size()-next){derive=false;break;}
        for(unsigned i=0;i<c.Active&&derive;++i) for(unsigned k=0;k<3;++k) {
            std::uint32_t b=0,p=0;std::memcpy(&p,&f.Points[next+i][k],4);
            if(!Word(f,c,Position,i,k,b)||p!=b){derive=false;break;}
        }
        next+=c.Active;
    }
    derive=derive&&next==f.Points.size();
    w.U(derive?1:0);
    if(!derive) for(const auto &p:f.Points) for(float v:p) w.F(v);
    w.U(static_cast<std::uint32_t>(f.Collections.size()));
    for(const auto &c:f.Collections) {
        w.U(static_cast<std::uint32_t>(c.Parent+1));w.U(c.Active);w.U(c.PointStart);w.U(c.PointCount);w.U(c.Mask);
        w.F(c.Time);w.U(c.HasTime?1:0);w.F(c.Step);w.U(c.HasStep?1:0);w.U(c.RenderFamilies);
        w.U(c.Sprite.Ordinary?1:0);w.U(static_cast<std::uint32_t>(c.Sprite.Format));w.U(static_cast<std::uint32_t>(c.Sprite.Format>>32));
        w.Text(c.Sprite.Material.data(),c.Sprite.Material.size());
        w.U((c.Sprite.SortKnown?1u:0u)|(c.Sprite.Sort?2u:0u)|(c.Sprite.BoundsKnown?4u:0u));w.F(c.Sprite.ZOffset);
        if(c.Sprite.BoundsKnown)for(float v:c.Sprite.Bounds)w.F(v);
        w.U(static_cast<std::uint32_t>(c.Sprite.Uvs.size()));for(const auto &uv:c.Sprite.Uvs)for(float v:uv)w.F(v);
        const auto end=std::find(c.Name.begin(),c.Name.end(),'\0');
        w.Text(c.Name.data(),std::size_t(end-c.Name.begin()));
        for(unsigned a=0;a<Layout::AttributeCount;++a) if(c.Mask&(1u<<a)) {
            const auto &b=c.Attributes[a];w.U(b.Start);w.U(b.Count);w.U(b.Stride);
        }
    }
    w.U(static_cast<std::uint32_t>(f.Words.size()));
    for(unsigned k=0;k<4;++k) for(auto v:f.Words) w.Data.push_back(static_cast<std::uint8_t>(v>>(8*k)));
    return std::move(w.Data);
}
inline bool Unpack(const Bytes &bytes,int tick,Frame &out) {
    Reader r{bytes};Frame f;f.Tick=tick;
    f.Roots=r.U();f.Children=r.U();f.Active=r.U();f.Empty=r.U();f.Rejected=r.U();
    const auto flags=r.U();f.Complete=(flags&1)!=0;f.Appearance=(flags&2)!=0;f.AppearanceComplete=(flags&4)!=0;
    f.AppearanceRejected=r.U();f.NamedCollections=r.U();f.SharedConstantWords=r.U();
    if(!r.Text(f.Status,1024)) return false;
    const auto points=r.U(),derive=r.U();
    if(!r.Ok||points>Layout::MaxPoints||derive>1||(!derive&&std::size_t(points)*12>bytes.size()-r.Pos))return false;
    f.Points.resize(points);
    if(!derive) for(auto &p:f.Points) for(auto &v:p) v=r.F();
    const auto collections=r.U();
    if(!r.Ok||collections>Layout::MaxCollections||collections>(bytes.size()-r.Pos)/32)return false;
    f.Collections.resize(collections);
    std::size_t sheetUvCount=0;
    for(std::size_t i=0;i<collections;++i) {
        auto &c=f.Collections[i];const auto parent=r.U();
        if(parent>i)return false;
        c.Parent=static_cast<int>(parent)-1;c.Active=r.U();c.PointStart=r.U();c.PointCount=r.U();c.Mask=r.U();
        c.Time=r.F();c.HasTime=r.U()!=0;c.Step=r.F();const auto hasStep=r.U();c.HasStep=hasStep==1;c.RenderFamilies=r.U();
        if(hasStep>1||!std::isfinite(c.Step)||c.Step<0||c.Step>10000.f||(!c.HasStep&&c.Step!=0))return false;
        if(c.RenderFamilies&~RenderFamilyMask)return false;
        const auto ordinary=r.U(),formatLo=r.U(),formatHi=r.U();
        c.Sprite.Ordinary=ordinary==1;c.Sprite.Format=std::uint64_t(formatLo)|(std::uint64_t(formatHi)<<32);
        if(ordinary>1||!r.Text(c.Sprite.Material,259)||
           (c.Sprite.Ordinary?(!c.Sprite.Ready()||(c.RenderFamilies!=RenderSprite&&c.RenderFamilies!=(RenderSprite|RenderSheet))):(!c.Sprite.Material.empty()||c.Sprite.Format)))return false;
        const auto spriteFlags=r.U();c.Sprite.SortKnown=(spriteFlags&1)!=0;c.Sprite.Sort=(spriteFlags&2)!=0;c.Sprite.BoundsKnown=(spriteFlags&4)!=0;
        c.Sprite.ZOffset=r.F();
        if(spriteFlags>7||!std::isfinite(c.Sprite.ZOffset)||std::abs(c.Sprite.ZOffset)>100000.f)return false;
        if(c.Sprite.BoundsKnown){for(float &v:c.Sprite.Bounds)v=r.F();if(!SpriteBoundsValid(c.Sprite.Bounds))return false;}
        const auto uvs=r.U();
        if(!r.Ok||uvs>Layout::MaxDetachedActive||uvs>Layout::MaxPoints-sheetUvCount||uvs>(bytes.size()-r.Pos)/16||
           (c.Sprite.Ready()&&(c.RenderFamilies&RenderSheet)?uvs!=c.Active:uvs!=0))return false;
        c.Sprite.Uvs.resize(uvs);sheetUvCount+=uvs;
        for(auto &uv:c.Sprite.Uvs){for(float &v:uv)v=r.F();if(!SpriteUvValid(uv))return false;}
        std::string name;
        if(!r.Text(name,c.Name.size()-1)||c.Active>Layout::MaxPerCollection||c.PointStart>points||c.PointCount>points-c.PointStart||
           c.Mask>>Layout::AttributeCount)return false;
        std::copy(name.begin(),name.end(),c.Name.begin());
        for(unsigned a=0;a<Layout::AttributeCount;++a) if(c.Mask&(1u<<a)) {
            auto &b=c.Attributes[a];b.Start=r.U();b.Count=r.U();const auto stride=r.U();
            if(stride!=0&&stride!=4*Components(a))return false;
            b.Stride=static_cast<std::uint8_t>(stride);
        }
    }
    const auto words=r.U();
    if(!r.Ok||words>Layout::WordLimit||std::size_t(words)*4!=bytes.size()-r.Pos)return false;
    f.Words.resize(words);
    for(unsigned k=0;k<4;++k) for(auto &v:f.Words)v|=std::uint32_t(bytes[r.Pos++])<<(8*k);
    std::size_t next=0;
    for(const auto &c:f.Collections) {
        for(unsigned a=0;a<Layout::AttributeCount;++a) if(c.Mask&(1u<<a)) {
            const auto &b=c.Attributes[a];
            const auto expected=(b.Stride?(std::size_t(c.Active)+3)/4:1)*4*Components(a);
            if(b.Start>words||b.Count>words-b.Start||b.Count!=expected)return false;
        }
        if(derive) {
            if(c.PointStart!=next||c.PointCount!=c.Active||c.Active>points-next)return false;
            for(unsigned i=0;i<c.Active;++i) for(unsigned k=0;k<3;++k) {
                std::uint32_t b;
                if(!Word(f,c,Position,i,k,b))return false;
                std::memcpy(&f.Points[next+i][k],&b,4);
            }
            next+=c.Active;
        }
    }
    if(derive&&next!=points)return false;
    out=std::move(f);return true;
}
struct Stored {
    int Tick=-1;
    std::size_t RawBytes=0,PlainSize=0;
    bool Compressed=false;
    Bytes Data;
    std::size_t BytesUsed()const{return sizeof(Stored)+Data.capacity();}
};
inline Stored Store(const Frame &f) {
    Stored s;s.Tick=f.Tick;s.RawBytes=f.Bytes();
    auto plain=Pack(f);s.PlainSize=plain.size();
    auto compressed=HistoryCodec::Encode(plain);
    s.Compressed=compressed.size()<plain.size();
    const auto &source=s.Compressed?compressed:plain;
    s.Data.assign(source.begin(),source.end());
    return s;
}
inline bool Load(const Stored &s,Frame &f) {
    // Bounded by the capture format's point/word/collection limits.
    constexpr std::size_t MaxPlain=32u*1024u*1024u;
    if(s.PlainSize>MaxPlain)return false;
    if(!s.Compressed)return s.Data.size()==s.PlainSize&&Unpack(s.Data,s.Tick,f);
    Bytes plain;
    return HistoryCodec::Decode(s.Data,s.PlainSize,plain)&&Unpack(plain,s.Tick,f);
}
}
// A root-first fallback traversal. Successful attempts own their entire
// subtree; failed attempts descend to children without double-submitting.
template<class Attempt>
void ReplayForest(const Frame &f,Attempt attempt,const ChildIndex *prepared=nullptr) {
    if(f.Collections.size()>Layout::MaxCollections)return;
    ChildIndex local;
    if(!prepared){if(!BuildChildIndex(f,local))return;prepared=&local;}
    if(prepared->size()!=f.Collections.size())return;
    const auto &children=*prepared;
    // A supplied index must still describe exactly the immutable frame's
    // edges. Check before attempting any native submission.
    std::size_t expectedEdges=0,actualEdges=0;
    for(std::size_t i=0;i<f.Collections.size();++i){
        const auto parent=f.Collections[i].Parent;
        if(parent!=-1){if(parent<0||static_cast<std::size_t>(parent)>=i)return;++expectedEdges;}
        std::size_t previous=i;
        for(auto child:children[i]){
            if(child<=previous||child>=f.Collections.size()||f.Collections[child].Parent!=static_cast<int>(i))return;
            previous=child;++actualEdges;
        }
    }
    if(actualEdges!=expectedEdges)return;
    WalkReplayForest(f,children,ReplaySubtreeCounts(f),attempt);
}
// Exact modern particle manager render-accounting fields: two signed
// 32-bit counters followed by a one-byte over-budget flag. No padding or
// neighboring manager state is included in this snapshot.
using GeometryAccounting=std::array<unsigned char,9>;
inline bool GeometryAccountingValid(const GeometryAccounting &a){
    std::int32_t first=0,second=0;
    std::memcpy(&first,a.data(),4);std::memcpy(&second,a.data()+4,4);
    return first>=0&&second>=0&&a[8]<=1;
}
enum class GeometryAccountingAction {Unchanged,Restore,Uncertain};
inline GeometryAccountingAction CompareGeometryAccounting(const GeometryAccounting &before,const GeometryAccounting &after){
    if(!GeometryAccountingValid(before)||!GeometryAccountingValid(after))return GeometryAccountingAction::Uncertain;
    if(before==after)return GeometryAccountingAction::Unchanged;
    for(unsigned i=0;i<8;i+=4){
        std::int32_t a=0,b=0;std::memcpy(&a,before.data()+i,4);std::memcpy(&b,after.data()+i,4);
        if(b<a)return GeometryAccountingAction::Uncertain; // native reset or overflow
    }
    if(after[8]<before[8])return GeometryAccountingAction::Uncertain;
    return GeometryAccountingAction::Restore;
}
// Read-only census of attempted detached collection shapes during the
// existing immediate-mode benchmark warm-up. None of these counts authorize
// a queued draw: ownership and the remaining renderer call graph still matter.
// A read-only witness from registered collections, before any replay factory
// invocation. The name is owned; addresses never escape this audit.
struct SpriteFactoryShape {
    bool SingleSprite=false,OrientationZero=false,Leaf=false,KnownInitializers=false;
    bool ScratchBounded=false,NoSheet=false,NoPost=false;
    bool operator==(const SpriteFactoryShape &b) const {
        return SingleSprite==b.SingleSprite&&OrientationZero==b.OrientationZero&&Leaf==b.Leaf&&
            KnownInitializers==b.KnownInitializers&&ScratchBounded==b.ScratchBounded&&NoSheet==b.NoSheet&&NoPost==b.NoPost;
    }
    bool Narrow()const{return SingleSprite&&OrientationZero&&Leaf&&KnownInitializers&&ScratchBounded&&NoSheet&&NoPost;}
};
template<class Reader>
std::map<std::string,SpriteFactoryShape> AuditRegisteredSpriteFactories(Address module,Reader read,bool &complete,
        std::map<std::string,Address> *drawMaterials=nullptr,const std::set<std::string> *wanted=nullptr){
    using namespace Layout;
    complete=false;
    if(drawMaterials)drawMaterials->clear();
    std::map<std::string,Address> candidates;
    std::set<std::string> rejectedCandidates;
    std::map<std::string,SpriteFactoryShape> result;
    std::map<std::string,Address> definitions;
    // Definition names are immutable within the stationary producer callback.
    // Cache only during this traversal; never retain a native address in history.
    std::map<Address,std::string> names;
    std::set<std::string> ambiguous;
    std::set<Address> visited,roots;
    auto get=[&](Address a,Address off,auto &v){
        return a>=0x10000&&a<=(std::numeric_limits<Address>::max)()-off&&
            a+off<=(std::numeric_limits<Address>::max)()-sizeof(v)&&read(a+off,&v,sizeof(v));
    };
    if(module>(std::numeric_limits<Address>::max)()-0x1400000)return {};
    std::uint32_t ready=0;Address root=0;
    if(!get(module,ManagerReady,ready)||!(ready&1)||!get(module,Manager+RootHead,root))return {};
    auto walk=[&](auto &&self,Address c,unsigned depth)->bool{
        if(depth>32||visited.size()>=MaxCollections||!visited.insert(c).second)return false;
        Address def=0,child=0;
        if(!get(c,Definition,def)||def<0x10000||!get(c,ChildHead,child))return false;
        auto named=names.find(def);
        if(named==names.end()){
            Address name=0;std::array<char,128> nameBytes{};
            if(!get(def,DefinitionName,name)||name<0x10000||name>(std::numeric_limits<Address>::max)()-nameBytes.size())return false;
            if(!read(name,nameBytes.data(),nameBytes.size())){
                for(unsigned i=0;i<nameBytes.size();++i){
                    if(!get(name,i,nameBytes[i]))return false;
                    if(!nameBytes[i])break;
                }
            }
            const auto nameEnd=std::find(nameBytes.begin(),nameBytes.end(),'\0');
            if(nameEnd==nameBytes.begin()||nameEnd==nameBytes.end())return false;
            named=names.emplace(def,std::string(nameBytes.begin(),nameEnd)).first;
        }
        const auto &key=named->second;
        if(!wanted||wanted->count(key)){
        SpriteFactoryShape shape;
        int childCount=-1;Address scratchSize=0,sheet=1,post=1;
        shape.Leaf=get(def,0x318,childCount)&&childCount==0&&!child;
        shape.NoSheet=get(c,0x10,sheet)&&!sheet;
        shape.NoPost=get(c,0x2788,post)&&!post;
        Address sprite=0;bool known=true,bounded=get(def,0x218,scratchSize)&&scratchSize<=0x100000;
        // Six operator initializer lists, in the actual constructor order.
        // Only the exact no-op and sprite initializer are recognized.
        for(unsigned i=0;i<6;++i){
            const Address off=0x248+i*0x20;
            int count=-1;Address array=0,offsets=0;
            if(!get(def,off+0x10,count)||count<0||count>256){known=bounded=false;break;}
            if(!count)continue;
            if(!get(def,off,array)||!get(def,0x328+i*0x20,offsets)){known=bounded=false;break;}
            for(int j=0;j<count;++j){
                Address op=0,vt=0,init=0,render=0,offset=0;
                if(!get(array,Address(j)*8,op)||!get(op,0,vt)||!get(vt,0x10,init)){known=bounded=false;break;}
                const bool exactSprite=i==1&&vt==module+0xe0a2b8&&
                    get(vt,0x48,render)&&render==module+0x8f5a00&&init==module+0x8f5950;
                if(i==1&&count==1&&exactSprite)sprite=op;
                if(!exactSprite&&init!=module+0x621c0)known=false;
                if(!get(offsets,Address(j)*8,offset)||offset>scratchSize||
                    (exactSprite&&scratchSize-offset<0x15))bounded=false;
            }
        }
        shape.SingleSprite=sprite!=0;
        int orientation=-1;
        shape.OrientationZero=sprite&&get(sprite,0x74,orientation)&&orientation==0;
        shape.KnownInitializers=known;shape.ScratchBounded=bounded;
        auto inserted=result.emplace(key,shape);
        auto d=definitions.emplace(key,def);
        if(!inserted.second&&(!(inserted.first->second==shape)||d.first->second!=def))ambiguous.insert(key);
        if(drawMaterials){
            // Factory initializers are not invoked by the independent path.
            // Require the actual registered scratch to exclude auxiliary
            // control-point work and nonzero camera-facing z offsets.
            Address offsets=0,offset=0,scratch=0,material=0;
            unsigned char aux=1,flags=0;float z=1;
            const bool good=shape.SingleSprite&&shape.OrientationZero&&shape.Leaf&&
                shape.ScratchBounded&&shape.NoSheet&&shape.NoPost&&
                get(def,0x348,offsets)&&get(offsets,0,offset)&&offset<=scratchSize&&scratchSize-offset>=0x15&&
                get(c,0x2278,scratch)&&scratch<=(std::numeric_limits<Address>::max)()-offset&&
                get(scratch+offset,0x14,aux)&&aux==0&&get(scratch+offset,0x10,z)&&z==0&&
                get(def,0x3fa,flags)&&(flags&1)&&get(def,0x148,material)&&material>=0x10000;
            if(good){
                auto candidate=candidates.emplace(key,material);
                if(!candidate.second&&candidate.first->second!=material)rejectedCandidates.insert(key);
            }else rejectedCandidates.insert(key);
        }
        }
        // Even unrelated names must be traversed to detect cycles and
        // potentially relevant descendants, rather than pruning the tree.
        while(child){
            Address next=0;
            if(!get(child,ChildNext,next)||!self(self,child,depth+1))return false;
            child=next;
        }
        return true;
    };
    Address prev=0;
    while(root){
        Address vt=0,next=0,back=0;
        if(roots.size()>=MaxCollections||!roots.insert(root).second||!get(root,0,vt)||vt!=module+RootVtable||
            !get(root,RootNext,next)||!get(root,RootPrev,back)||back!=prev||
            root>(std::numeric_limits<Address>::max)()-RootCollection||!walk(walk,root+RootCollection,0))return {};
        prev=root;root=next;
    }
    for(const auto &name:ambiguous){result.erase(name);candidates.erase(name);}
    for(const auto &name:rejectedCandidates)candidates.erase(name);
    if(drawMaterials)*drawMaterials=std::move(candidates);
    complete=true;
    return result;
}
struct QueuedSpriteAudit {
    std::size_t Nodes=0,Particles=0,SingleSprite=0,NoAuxiliary=0,NoPost=0,MaterialReady=0;
    bool FactoryWitnessComplete=false;
    std::size_t BillboardPrepared=0,BillboardRejected=0,BillboardParticles=0,BillboardVertices=0,BillboardIndices=0;
    double BillboardMs=0;
    std::size_t WitnessMatched=0,WitnessLeaf=0,WitnessKnownInitializers=0,WitnessScratch=0,WitnessNoSheet=0,WitnessNarrow=0,WitnessParticles=0;
    void ObserveFactory(const Frame &frame,const std::map<std::string,SpriteFactoryShape> &shapes){
        for(const auto &c:frame.Collections){
            if(!c.Active)continue;
            const auto end=std::find(c.Name.begin(),c.Name.end(),'\0');
            if(end==c.Name.end())continue;
            const auto it=shapes.find(std::string(c.Name.begin(),end));
            if(it==shapes.end())continue;
            ++WitnessMatched;const auto &s=it->second;
            if(s.Leaf)++WitnessLeaf;
            if(s.KnownInitializers)++WitnessKnownInitializers;
            if(s.ScratchBounded)++WitnessScratch;
            if(s.NoSheet)++WitnessNoSheet;
            if(s.Narrow()){++WitnessNarrow;WitnessParticles+=c.Active;}
        }
    }
    std::array<std::size_t,4> Orientation{};
    std::size_t OtherOrientation=0,UnknownOrientation=0,NarrowNodes=0,NarrowParticles=0;
    void Observe(std::size_t active,bool singleSprite,int orientation,bool noAuxiliary,bool noPost,bool materialReady){
        if(!active)return;
        ++Nodes;Particles+=active;
        if(!singleSprite)return;
        ++SingleSprite;
        if(orientation<0)++UnknownOrientation;
        else if(orientation<4)++Orientation[static_cast<std::size_t>(orientation)];
        else ++OtherOrientation;
        if(noAuxiliary)++NoAuxiliary;
        if(noPost)++NoPost;
        if(materialReady)++MaterialReady;
        if(orientation==0&&noAuxiliary&&noPost&&materialReady){++NarrowNodes;NarrowParticles+=active;}
    }
    std::string Describe()const{
        return "Attempted active nodes "+std::to_string(Nodes)+", particles "+std::to_string(Particles)+
            "; single exact sprite "+std::to_string(SingleSprite)+
            "; orientation 0/1/2/3/other/unknown "+std::to_string(Orientation[0])+"/"+std::to_string(Orientation[1])+
            "/"+std::to_string(Orientation[2])+"/"+std::to_string(Orientation[3])+
            "/"+std::to_string(OtherOrientation)+"/"+std::to_string(UnknownOrientation)+
            "; no auxiliary scratch "+std::to_string(NoAuxiliary)+", no post callback "+std::to_string(NoPost)+
            ", ordinary precached proxy-free material "+std::to_string(MaterialReady)+
            "; narrow investigation shape "+std::to_string(NarrowNodes)+" nodes / "+std::to_string(NarrowParticles)+
            " particles (not queued eligibility or draw coverage)."+
            " Pre-factory live witness "+std::string(FactoryWitnessComplete?"complete":"unavailable")+
            ": matched "+std::to_string(WitnessMatched)+", leaf "+std::to_string(WitnessLeaf)+
            ", known initializers "+std::to_string(WitnessKnownInitializers)+", scratch bounded "+std::to_string(WitnessScratch)+
            ", no sheet "+std::to_string(WitnessNoSheet)+", narrow "+std::to_string(WitnessNarrow)+
            " nodes / "+std::to_string(WitnessParticles)+" particles (diagnostic only)."+
            " Factory-independent CPU billboard experiment: prepared "+std::to_string(BillboardPrepared)+
            ", rejected "+std::to_string(BillboardRejected)+", visible "+std::to_string(BillboardParticles)+
            ", vertices "+std::to_string(BillboardVertices)+", indices "+std::to_string(BillboardIndices)+
            ", total "+std::to_string(BillboardMs)+" ms (geometry only, no submission).";
    }
};
// Eligibility for the verified native sprite operator, independent of
// our approximation's two packed vertex formats. Shader orientation 2
// uses uncaptured control-point matrix state; CPU alternate branches are
// not part of this first producer-side experiment.
// Read-only equivalent of the exact factory's dictionary name lookup.
// On any malformed/unreadable/ambiguous data the caller uses the factory.
// Native find uses the symbol tree's +0x30 temporary search pointer;
// this traversal neither calls it nor changes that pointer.
template<class Reader>
bool ReadQueuedDictionaryValue(Address dict,const std::array<char,128> &name,Reader read,Address &value){
    value=0;
    const auto end=std::find(name.begin(),name.end(),'\0');
    if(end==name.begin()||end==name.end()||dict<0x10000||dict>UINT64_MAX-0x70)return false;
    const auto ascii=[](unsigned char c){return c<128;};
    if(!std::all_of(name.begin(),end,ascii))return false;
    auto get=[&](Address a,Address off,auto &v){
        return a>=0x10000&&a<=UINT64_MAX-off&&a+off<=UINT64_MAX-sizeof(v)&&read(a+off,&v,sizeof(v));
    };
    Address definitions=0,nodes=0,blocks=0;int defCount=0,defCap=0,nodeCap=0,blockCount=0;
    std::uint16_t root=0xffff;unsigned char insensitive=0;
    if(!get(dict,0,definitions)||!get(dict,8,defCap)||!get(dict,0x10,defCount)||
       !get(dict,0x28,nodes)||!get(dict,0x30,nodeCap)||!get(dict,0x38,root)||
       !get(dict,0x48,insensitive)||!get(dict,0x58,blocks)||!get(dict,0x68,blockCount)||
       defCount<=0||defCount>65535||defCap<defCount||defCap>65536||
       nodeCap<=0||nodeCap>65536||blockCount<=0||blockCount>65535||insensitive>1)return false;
    auto fold=[&](unsigned char ch){return insensitive&&ch>='A'&&ch<='Z'?unsigned(ch+32):unsigned(ch);};
    std::array<std::uint16_t,64> visited{};std::size_t visits=0;
    auto index=root;
    while(index!=0xffff&&visits<visited.size()){
        if(index>=nodeCap||std::find(visited.begin(),visited.begin()+visits,index)!=visited.begin()+visits)return false;
        visited[visits++]=index;
        // Native RB-tree node: left/right at +0/+2, string pool block
        // and byte offset at +8/+0xa, 12-byte stride.
        std::array<std::uint16_t,6> node{};
        if(!get(nodes,Address(index)*12,node)||node[4]>=blockCount||node[4]==0xffff||node[5]==0xffff)return false;
        Address block=0;int capacity=0,used=0;
        if(!get(blocks,Address(node[4])*8,block)||!get(block,0,capacity)||!get(block,4,used)||
           capacity<=0||capacity>1048576||used<=node[5]||used>capacity)return false;
        std::array<char,128> key{};
        const auto length=(std::min)(key.size(),std::size_t(used-node[5]));
        const Address off=8u+node[5];
        if(block>UINT64_MAX-off||block+off>UINT64_MAX-length||!read(block+off,key.data(),length))return false;
        const auto keyEnd=std::find(key.begin(),key.begin()+length,'\0');
        if(keyEnd==key.begin()+length||!std::all_of(key.begin(),keyEnd,ascii))return false;
        int order=0;
        for(std::size_t j=0;j<key.size();++j){
            const auto a=fold(static_cast<unsigned char>(name[j])),b=fold(static_cast<unsigned char>(key[j]));
            if(a!=b){order=a<b?-1:1;break;}
            if(!a)break;
        }
        if(order){index=node[order<0?0:1];continue;}
        Address candidate=0,checkDefinitions=0,checkNodes=0,checkBlocks=0;
        int checkCount=0;std::uint16_t checkRoot=0xffff;
        if(index>=defCount||!get(definitions,Address(index)*8,candidate)||
           !get(dict,0,checkDefinitions)||checkDefinitions!=definitions||!get(dict,0x10,checkCount)||checkCount!=defCount||
           !get(dict,0x28,checkNodes)||checkNodes!=nodes||!get(dict,0x38,checkRoot)||checkRoot!=root||
           !get(dict,0x58,checkBlocks)||checkBlocks!=blocks)return false;
        value=candidate;return true;
    }
    return false;
}
template<class Reader>
Address FindQueuedDefinition(Address dict,const std::array<char,128> &name,Reader read){
    Address def=0,nativeName=0;
    const auto end=std::find(name.begin(),name.end(),'\0');
    if(end==name.begin()||end==name.end()||!ReadQueuedDictionaryValue(dict,name,read,def)||
       def<0x10000||def>UINT64_MAX-Layout::DefinitionName-sizeof(nativeName)||
       !read(def+Layout::DefinitionName,&nativeName,sizeof(nativeName)))return 0;
    std::array<char,128> actual{};
    const auto exactLength=std::size_t(end-name.begin())+1;
    if(nativeName<0x10000||nativeName>UINT64_MAX-exactLength||!read(nativeName,actual.data(),exactLength)||
       !std::equal(name.begin(),end+1,actual.begin()))return 0;
    return def;
}
enum class QueuedNativeOutcome {Skipped,Invoked,Stop};
inline bool QueuedNativeSpriteOrientation(bool shader,int orientation){
    return shader?(orientation==0||orientation==1||orientation==3):orientation==0;
}
inline bool QueuedNativeSpriteInputs(const Frame &frame,const Collection &c,bool shader,bool sheet){
    if(!c.Active||c.Active>Layout::MaxDetachedActive||!c.HasTime||!std::isfinite(c.Time))return false;
    const unsigned common[]={Position,Radius,Rotation,Tint,Alpha,Alpha2};
    auto valid=[&](unsigned a){
        for(unsigned i=0;i<c.Active;++i)for(unsigned k=0;k<((a==Position||a==Tint)?3u:1u);++k){
            float v=0;if(!Float(frame,c,a,i,k,v)||std::abs(v)>1e8f)return false;
            if((a==Radius||a==Alpha||a==Alpha2)&&v<0)return false;
            if((a==Alpha||a==Alpha2||a==Tint)&&v>1)return false;
            if((a==Sequence||a==Sequence2)&&(v<0||v>=64))return false;
        }
        return true;
    };
    for(auto a:common)if(!valid(a))return false;
    if(shader&&!valid(Yaw))return false;
    if(sheet&&(!valid(Sequence)||!valid(Created)||!valid(Life)||(shader&&!valid(Sequence2))))return false;
    return true;
}
// CPU trails use previous positions and recorded length, not sprite rotation.
inline bool QueuedNativeTrailInputs(const Frame &frame,const Collection &c,bool sheet){
    if(!c.Active||c.Active>Layout::MaxDetachedActive||!c.HasTime||!std::isfinite(c.Time))return false;
    if(!c.HasStep||!std::isfinite(c.Step)||c.Step<0||c.Step>10000.f)return false;
    const unsigned required[]={Position,Previous,Radius,Tint,Alpha,Alpha2,Created,TrailLength};
    auto valid=[&](unsigned a){
        for(unsigned i=0;i<c.Active;++i)for(unsigned k=0;k<Components(a);++k){
            float v=0;if(!Float(frame,c,a,i,k,v)||std::abs(v)>1e8f)return false;
            if((a==Radius||a==TrailLength||a==Alpha||a==Alpha2||a==Tint)&&v<0)return false;
            if((a==Alpha||a==Alpha2||a==Tint)&&v>1)return false;
            if(a==Sequence&&(v<0||v>=64))return false;
        }
        return true;
    };
    for(auto a:required)if(!valid(a))return false;
    return !sheet||valid(Sequence);
}
// Exact CPU rope helper reads these four historical attributes. It
// requires at least two points; sheet/shader paths are separate.
inline bool QueuedNativeRopeInputs(const Frame &frame,const Collection &c){
    if(c.Active<2||c.Active>Layout::MaxDetachedActive||!c.HasTime||!std::isfinite(c.Time))return false;
    for(unsigned a:{unsigned(Position),unsigned(Radius),unsigned(Tint),unsigned(Alpha)})
        for(unsigned i=0;i<c.Active;++i)for(unsigned k=0;k<Components(a);++k){
            float v=0;if(!Float(frame,c,a,i,k,v)||std::abs(v)>1e8f)return false;
            if(a!=Position&&v<0)return false;
            if((a==Tint||a==Alpha)&&v>1)return false;
        }
    return true;
}
// Recorded-only queued operator input memo. The native renderer family,
// actual sheet, material, clock activation and all native allocations are
// still selected and validated on every draw. No native pointers are cached.
enum class QueuedInputKind : unsigned {CpuSprite, CpuSpriteSheet, ShaderSprite, ShaderSpriteSheet, Trail, TrailSheet, Rope, Count};
struct QueuedInputCheck {
    bool Valid=false,Hit=false;
    std::uint64_t Sequences=0;
};
inline QueuedInputCheck CheckQueuedInputs(const Frame &frame,const Collection &c,QueuedInputKind kind){
    QueuedInputCheck result;
    const bool trail=kind==QueuedInputKind::Trail||kind==QueuedInputKind::TrailSheet;
    const bool shader=kind==QueuedInputKind::ShaderSprite||kind==QueuedInputKind::ShaderSpriteSheet;
    const bool sheet=kind==QueuedInputKind::CpuSpriteSheet||kind==QueuedInputKind::ShaderSpriteSheet||kind==QueuedInputKind::TrailSheet;
    if(kind>=QueuedInputKind::Count)return result;
    result.Valid=kind==QueuedInputKind::Rope?QueuedNativeRopeInputs(frame,c):
        trail?QueuedNativeTrailInputs(frame,c,sheet):QueuedNativeSpriteInputs(frame,c,shader,sheet);
    if(result.Valid&&sheet)for(unsigned i=0;i<c.Active;++i)for(unsigned attr:{unsigned(Sequence),unsigned(Sequence2)}){
        if(attr==Sequence2&&!shader)continue;
        float v=0;
        if(!Float(frame,c,attr,i,0,v)||v<0||v>=64){result.Valid=false;result.Sequences=0;return result;}
        result.Sequences|=std::uint64_t(1)<<static_cast<unsigned>(v);
    }
    return result;
}
class QueuedInputMemo {
    struct Entry {bool Known=false;QueuedInputCheck Result;};
    using Row=std::array<Entry,static_cast<unsigned>(QueuedInputKind::Count)>;
    std::weak_ptr<const Frame> Source;
    std::vector<Row> Rows;
public:
    void Begin(const std::shared_ptr<const Frame> &sample){
        if(sample&&Source.lock()==sample)return;
        Source=sample;Rows.clear();
        if(sample&&sample->Collections.size()<=Layout::MaxCollections)Rows.resize(sample->Collections.size());
    }
    QueuedInputCheck Get(const Frame &frame,std::size_t index,QueuedInputKind kind){
        if(index>=frame.Collections.size()||kind>=QueuedInputKind::Count)return {};
        if(index>=Rows.size()||Source.lock().get()!=&frame)return CheckQueuedInputs(frame,frame.Collections[index],kind);
        auto &entry=Rows[index][static_cast<unsigned>(kind)];
        if(entry.Known){auto result=entry.Result;result.Hit=true;return result;}
        entry.Result=CheckQueuedInputs(frame,frame.Collections[index],kind);entry.Known=true;
        return entry.Result;
    }
};
// A render-only, HLAE-owned projection of the exact verified collection
// fields read by native shader sprites and CPU trails. It is NOT a native
// CParticleCollection: never pass it to a factory, destructor, simulator,
// registered list, recursive Render or post-render callback. All data is
// 16-byte aligned and retains captured SIMD lane order and stride.
struct OwnedRenderShape {
    std::uint32_t Varying=0,Initial=0,ReadMask=0,WriteMask=0,OperatorFlags=0;
    int MaxAllowed=0,Orientation=-1;
    std::array<unsigned,6> Initializers{};
    std::size_t ScratchBytes=0,ScratchOffset=0;
    bool Trail=false,Sheet=false;
    float ZOffset=0;
    bool operator==(const OwnedRenderShape &b)const{
        return Varying==b.Varying&&Initial==b.Initial&&ReadMask==b.ReadMask&&WriteMask==b.WriteMask&&
            OperatorFlags==b.OperatorFlags&&Orientation==b.Orientation&&Initializers==b.Initializers&&MaxAllowed==b.MaxAllowed&&
            ScratchBytes==b.ScratchBytes&&ScratchOffset==b.ScratchOffset&&
            Trail==b.Trail&&Sheet==b.Sheet&&ZOffset==b.ZOffset;
    }
};
// Positive structural proof only. Names and scalar layout descriptions are
// owned, bounded and epoch-scoped. Never cache material, sheet, definition,
// collection, scratch, attribute or other native addresses. A hit authorizes
// a new comparison with current resources; it does not authorize a draw.
class OwnedRenderProofCache {
    static constexpr std::size_t Limit=512;
    std::uint64_t Epoch=0;
    std::map<std::string,OwnedRenderShape> Proofs;
    static std::string Name(const std::array<char,128> &name){
        const auto end=std::find(name.begin(),name.end(),'\0');
        return end==name.end()||end==name.begin()?std::string{}:std::string(name.begin(),end);
    }
public:
    void Begin(std::uint64_t epoch){if(epoch!=Epoch){Proofs.clear();Epoch=epoch;}}
    bool Has(const std::array<char,128> &name)const{
        const auto key=Name(name);return !key.empty()&&Proofs.find(key)!=Proofs.end();
    }
    bool Matches(const std::array<char,128> &name,const OwnedRenderShape &shape)const{
        const auto key=Name(name);const auto found=Proofs.find(key);
        return !key.empty()&&found!=Proofs.end()&&found->second==shape;
    }
    void Remember(const std::array<char,128> &name,const OwnedRenderShape &shape){
        const auto key=Name(name);if(key.empty())return;
        const auto found=Proofs.find(key);
        if(found!=Proofs.end())found->second=shape;
        else if(Proofs.size()<Limit)Proofs.emplace(key,shape);
    }
    std::size_t Size()const{return Proofs.size();}
};
class OwnedRenderNode {
    struct alignas(16) Block {std::array<std::uint32_t,4> Words{};};
    static_assert(sizeof(Block)==16&&alignof(Block)==16,"native SIMD staging alignment");
    alignas(16) std::array<unsigned char,0x2790> Node{};
    std::vector<Block> Attributes,Scratch;
    std::array<std::size_t,Layout::AttributeCount> Starts{};
    template<class T> void Put(std::size_t offset,const T &v){std::memcpy(Node.data()+offset,&v,sizeof(v));}
public:
    OwnedRenderNode()=default;
    OwnedRenderNode(const OwnedRenderNode&)=delete;
    OwnedRenderNode& operator=(const OwnedRenderNode&)=delete;
    void Clear(){Node.fill(0);}
    const unsigned char *Data()const{return Node.data();}
    Address Native()const{return reinterpret_cast<std::uintptr_t>(Node.data());}
    template<class T> T Read(std::size_t offset)const{T result{};if(offset<=Node.size()&&sizeof(T)<=Node.size()-offset)std::memcpy(&result,Node.data()+offset,sizeof(T));return result;}
    bool Build(const Frame &f,std::size_t index,const OwnedRenderShape &shape,Address definition,Address sheet){
        Clear();
        constexpr std::uint32_t mask=(std::uint32_t(1)<<Layout::AttributeCount)-1;
        if(!f.Complete||!f.Appearance||index>=f.Collections.size()||definition<0x10000||
           shape.Sheet!=bool(sheet)||shape.MaxAllowed<=0||shape.MaxAllowed>Layout::MaxDetachedActive||
           shape.ScratchBytes>65536||shape.ScratchOffset>shape.ScratchBytes||
           shape.ScratchBytes-shape.ScratchOffset<(shape.Trail?0x20u:0x15u)||
           (shape.Varying&~mask)||!std::isfinite(shape.ZOffset)||std::abs(shape.ZOffset)>100000.f)return false;
        const auto &c=f.Collections[index];
        if(!c.Active||c.Active>static_cast<unsigned>(shape.MaxAllowed)||c.Mask!=mask||
           !c.HasTime||!std::isfinite(c.Time)||!c.HasStep||!std::isfinite(c.Step)||c.Step<0||c.Step>10000.f)return false;
        std::size_t blocks=0;
        for(unsigned a=0;a<Layout::AttributeCount;++a){
            const auto &b=c.Attributes[a];const auto width=4u*Components(a);
            const bool varying=(shape.Varying&(std::uint32_t(1)<<a))!=0;
            const auto words=(varying?(std::size_t(c.Active)+3)/4:1)*width;
            if(b.Stride!=(varying?width:0)||b.Count!=words||b.Start>f.Words.size()||words>f.Words.size()-b.Start)return false;
            Starts[a]=blocks;blocks+=words/4+(varying?Components(a):0); // one zero SIMD padding group
        }
        Attributes.assign(blocks,Block{});
        Scratch.assign((shape.ScratchBytes+15)/16,Block{});
        for(unsigned a=0;a<Layout::AttributeCount;++a){
            const auto &b=c.Attributes[a];auto *dst=Attributes.data()+Starts[a];
            std::memcpy(dst,f.Words.data()+b.Start,std::size_t(b.Count)*sizeof(std::uint32_t));
            const Address ptr=reinterpret_cast<std::uintptr_t>(dst),stride=b.Stride;
            Put(Layout::Xyz+a*sizeof(Address),ptr);Put(Layout::XyzStride+a*sizeof(Address),stride);
        }
        const auto active=static_cast<int>(c.Active);
        const auto prefix=ActivationPrefix(c.Time,active);
        const auto capacity=((shape.MaxAllowed+3)/4)*4+4;
        const Address scratch=reinterpret_cast<std::uintptr_t>(Scratch.data());
        Put(0x10,sheet);Put(0x20,prefix);Put(Layout::Active,active);Put(0x3c,c.Step);
        Put(Layout::Definition,definition);Put(0x60,capacity);Put(0x64,shape.MaxAllowed);Put(0x2278,scratch);
        // Base constructor zeroes +0x22c4..+0x22db. Sprite/trail initializer
        // copies op+0x38 to its z field; auxiliary CP state is excluded.
        auto *s=reinterpret_cast<unsigned char*>(Scratch.data())+shape.ScratchOffset;
        std::memcpy(s+(shape.Trail?0x8:0x10),&shape.ZOffset,sizeof(float));
        return true;
    }
    // Compare against a freshly factory-restored, successfully activated
    // leaf before authorizing any future owned draw for this sample.
    template<class Reader> bool MatchesFactory(const Frame &f,std::size_t index,const OwnedRenderShape &shape,Address native,Reader read)const{
        if(index>=f.Collections.size()||native<0x10000||native>UINT64_MAX-Node.size())return false;
        auto equalField=[&](std::size_t off,std::size_t bytes){
            std::array<unsigned char,32> value{};
            return bytes<=value.size()&&read(native+off,value.data(),bytes)&&std::equal(value.begin(),value.begin()+bytes,Node.begin()+off);
        };
        if(!equalField(0x10,8)||!equalField(0x20,32)||!equalField(0x58,16)||
           !equalField(0x22b8,8)||!equalField(0x22c4,24)||!equalField(0x2788,8))return false;
        Address scratch=0;
        if(!read(native+0x2278,&scratch,sizeof(scratch))||scratch<0x10000||scratch>UINT64_MAX-shape.ScratchOffset-0x20)return false;
        const auto zOff=shape.Trail?0x8u:0x10u,auxOff=shape.Trail?0xcu:0x14u;
        float z=0;unsigned char aux=1;
        if(!read(scratch+shape.ScratchOffset+zOff,&z,sizeof(z))||z!=shape.ZOffset||
           !read(scratch+shape.ScratchOffset+auxOff,&aux,1)||aux)return false;
        std::vector<std::uint32_t> words;
        for(unsigned a=0;a<Layout::AttributeCount;++a){
            Address ptr=0,stride=0;
            const auto &b=f.Collections[index].Attributes[a];
            if(!read(native+Layout::Xyz+a*8,&ptr,8)||ptr<0x10000||
               !read(native+Layout::XyzStride+a*8,&stride,8)||stride!=b.Stride||b.Count>Layout::WordLimit||
               b.Start>f.Words.size()||b.Count>f.Words.size()-b.Start)return false;
            words.resize(b.Count);
            if(!read(ptr,words.data(),words.size()*sizeof(std::uint32_t))||
               !std::equal(words.begin(),words.end(),f.Words.begin()+b.Start))return false;
        }
        return true;
    }
};
struct ReplayResult {
    bool MainView=false;
    std::size_t Attempts=0,Trees=0,Nodes=0,Particles=0,Rejected=0,PreflightRejected=0,LeafFactoriesAvoided=0;
    std::size_t OwnedLeaves=0,OwnedParticles=0,OwnedFallbacks=0;
    std::size_t OwnedWitnessChecks=0,OwnedWitnessMatches=0,OwnedWitnessRejected=0;
    std::size_t OwnedProofHits=0,OwnedProofMisses=0;
    double OwnedPreparationMs=0,OwnedWitnessMs=0;
    std::string Status;
    double FactoryMs=0,PlanMs=0,CopyMs=0,RenderMs=0,DestroyMs=0,GateMs=0,ActivationMs=0,ResetMs=0;
    std::size_t FastWrites=0,SystemWrites=0,WriteFaults=0,CleanupFailures=0;
    std::size_t FastReads=0,SystemReads=0,ReadFaults=0;
    double NativeSpriteCpuMs=0,NativeSpriteShaderMs=0,NativeTrailMs=0,NativeRopeMs=0;
    std::size_t NativeSpriteCpuCalls=0,NativeSpriteShaderCalls=0,NativeTrailCalls=0,NativeRopeCalls=0;
    bool GeometryAccountingRestored=false;
    std::vector<std::uint32_t> RendererTargets,PostRenderTargets;
    QueuedSpriteAudit SpriteAudit;
};
class History {
public:
    explicit History(std::size_t budget=512u*1024u*1024u):Budget(budget){}
    void Clear(){Frames.clear();Bytes=RawBytes=PlainBytes=0;Evicted=Rejected=0;Invalidate();++Revision;}
    std::size_t BudgetBytes() const {return Budget;}
    std::size_t DecodedBytes() const{return Decoded?Decoded->Bytes():0;}
    void SetBudget(std::size_t budget) {Budget=budget;while(!Frames.empty()&&Bytes>Budget) Evict();Invalidate();++Revision;}
    bool Append(Frame f) {
        // A rejected sample cannot erase a valid interval or decoded lease.
        // Incomplete but storable modern snapshots remain diagnostic data.
        if(f.Tick<0){++Rejected;return false;}
        auto stored=HistoryStorage::Store(f);
        const auto n=stored.BytesUsed();
        if(n>Budget){++Rejected;return false;}
        if(!Frames.empty()&&f.Tick<Frames.back().Tick) Clear();
        Invalidate();
        if(!Frames.empty()&&Frames.back().Tick==f.Tick) {Subtract(Frames.back());Frames.pop_back();}
        while(!Frames.empty()&&(Bytes>Budget-n||Frames.size()>=32768)) Evict();
        Bytes+=n;RawBytes+=stored.RawBytes;PlainBytes+=stored.PlainSize;
        Frames.push_back(std::move(stored));++Revision;return true;
    }
    // Returned sample is valid until the next different sample request or
    // history mutation. All production consumers hold the scene mutex.
    const Frame *At(int tick) const {
        auto it=std::lower_bound(Frames.begin(),Frames.end(),tick,[](const auto &f,int t){return f.Tick<t;});
        return it!=Frames.end()&&it->Tick==tick?Read(*it):nullptr;
    }
    const Frame *ForPreview(int tick,int maxGap=2) const {
        return ShareForPreview(tick,maxGap).get();
    }
    // Immutable owning lease survives later decode, replacement and clear.
    // Obtain under the caller's history mutex.
    std::shared_ptr<const Frame> ShareForPreview(int tick,int maxGap=2) const {
        if(Frames.empty()||tick<Frames.front().Tick||tick>Frames.back().Tick) return nullptr;
        auto it=std::upper_bound(Frames.begin(),Frames.end(),tick,[](int t,const auto &f){return t<f.Tick;});
        if(it==Frames.begin())return nullptr;
        --it;return tick-it->Tick<=maxGap?ReadShared(*it):nullptr;
    }
    std::deque<HistoryStorage::Stored> Frames;
    std::size_t Bytes=0,RawBytes=0,PlainBytes=0,Evicted=0,Rejected=0;
    std::uint64_t Revision=0;
private:
    mutable std::shared_ptr<const Frame> Decoded;
    void Invalidate(){Decoded.reset();}
    std::shared_ptr<const Frame> ReadShared(const HistoryStorage::Stored &s) const {
        if(Decoded&&Decoded->Tick==s.Tick)return Decoded;
        auto next=std::make_shared<Frame>();
        if(!HistoryStorage::Load(s,*next)){Decoded.reset();return {};}
        Decoded=std::move(next);return Decoded;
    }
    const Frame *Read(const HistoryStorage::Stored &s) const {return ReadShared(s).get();}
    void Subtract(const HistoryStorage::Stored &s){Bytes-=s.BytesUsed();RawBytes-=s.RawBytes;PlainBytes-=s.PlainSize;}
    void Evict(){Subtract(Frames.front());Frames.pop_front();++Evicted;}
    std::size_t Budget;
};
}} // namespace
