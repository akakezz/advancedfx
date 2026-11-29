#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <set>
#include <map>
#include <memory>
#include <string>
#include <iterator>
#include <vector>
#include <utility>
#include <algorithm>
#include <limits>

namespace advancedfx { namespace LegacyParticles {
using Address=std::uint64_t;
// Bounded name reads for the live legacy dictionary and emitter audit.
// Narrow fallback accepts a valid terminator immediately before an
// unreadable page without requiring the entire trailing chunk.
template<class Reader>
bool ReadPrintableName(Address address,unsigned limit,Reader read,std::string &out){
    out.clear();
    if(address<0x10000||!limit||limit>260||address>(std::numeric_limits<Address>::max)()-limit)return false;
    std::string value;
    for(unsigned i=0;i<limit;){
        char bytes[32]{};
        unsigned n=(std::min)(unsigned(sizeof(bytes)),limit-i);
        if(!read(address+i,bytes,n)){n=1;if(!read(address+i,bytes,n))return false;}
        for(unsigned j=0;j<n;++j){
            const auto ch=static_cast<unsigned char>(bytes[j]);
            if(!ch){if(value.empty())return false;out=std::move(value);return true;}
            if(ch<32||ch>126)return false;
            value+=bytes[j];
        }
        i+=n;
    }
    return false;
}
struct MaterialNameNode {
    std::uint16_t Left=0xffff,Right=0xffff,Parent=0xffff;
    Address Name=0,Subtexture=0;
};
template<class Reader>
bool ReadMaterialNameNode(Address address,Reader read,MaterialNameNode &out){
    if(address<0x10000||address>(std::numeric_limits<Address>::max)()-24)return false;
    std::array<unsigned char,24> raw{};
    MaterialNameNode node;
    if(read(address,raw.data(),raw.size())){
        auto field=[&](unsigned offset,auto &v){std::memcpy(&v,raw.data()+offset,sizeof(v));};
        field(0,node.Left);field(2,node.Right);field(4,node.Parent);field(8,node.Name);field(16,node.Subtexture);
    }else if(!read(address,&node.Left,2)||!read(address+2,&node.Right,2)||!read(address+4,&node.Parent,2)||
             !read(address+8,&node.Name,8)||!read(address+16,&node.Subtexture,8))return false;
    out=node;return true;
}
enum class Material : unsigned char { Unknown, Spark, CombineMuzzle, Named };
// Current-view dictionary only. A name with multiple native subtextures
// is not sufficient identity for an exact historical lookup.
inline std::map<std::string,Address> UniqueMaterialNames(const std::map<Address,std::string> &source){
    std::map<std::string,Address> result;
    for(const auto &[address,name]:source)if(address&&!name.empty()){
        auto entry=result.try_emplace(name,address);
        if(!entry.second&&entry.first->second!=address)entry.first->second=0;
    }
    return result;
}
// The known globals anchor the page lifetime. Named subtextures may share
// either exact page, but an arbitrary registered material is not proof of
// queued lifetime. The caller still checks native precache/proxy/mesh guards.
inline bool QueuedMaterialPageAllowed(Material material,Address page,Address sparkPage,Address muzzlePage){
    if(!page)return false;
    if(material==Material::Spark||material==Material::CombineMuzzle)return true;
    return material==Material::Named&&(page==sparkPage||page==muzzlePage);
}
// A build-local renderer contract ID, never a native object address.
// All accepted classes use CSimpleEmitter::RenderParticles, the same size
// callback and particle layout. Only alpha/color callbacks with no derived
// emitter-state reads are included. State-dependent variants stay native.
struct SimpleEmitterContract {Address Table,Alpha,Color;};
inline constexpr SimpleEmitterContract SimpleEmitterContracts[]={
    {0xb61040,0x2dc9d0,0x2dca80},
    {0xb3ff08,0x2dc9d0,0x2dca80},
    {0xb40340,0x271910,0x2dca80},
    {0xb41058,0x276e60,0x2dca80},
    {0xb610d8,0x2dc9d0,0x2dca10},
    {0xb61170,0x276e60,0x2dca80},
    {0xb61208,0x2dc9d0,0x2dca80},
    {0xbdeba0,0x276e60,0x2dca80},
    {0xbdfc88,0x2dc9d0,0x2dca10},
    {0xbe0510,0x2dc9d0,0x2dca80},
    {0xbe0f20,0x271910,0x2dca80},
    {0xbe49c8,0x276e60,0x461300},
    {0xbe61b8,0x276e60,0x2dca80},
    {0xbe6250,0x276e60,0x2dca10},
    {0xbe6f60,0x276e60,0x2dca80},
    {0xbedae0,0x2dc9d0,0x2dca80}
};
inline constexpr unsigned SimpleEmitterContractCount=sizeof(SimpleEmitterContracts)/sizeof(SimpleEmitterContracts[0]);
template<class Get>
bool ResolveSimpleEmitterContract(Address base,Address table,Get get,unsigned &kind){
    for(unsigned i=0;i<SimpleEmitterContractCount;++i){
        const auto &c=SimpleEmitterContracts[i];if(table!=base+c.Table)continue;
        Address render=0,alpha=0,size=0,color=0;
        if(!get(table+0x30,render)||render!=base+0x2dc6c0||
           !get(table+0x68,alpha)||alpha!=base+c.Alpha||
           !get(table+0x70,size)||size!=base+0x2dcb10||
           !get(table+0x88,color)||color!=base+c.Color)return false;
        kind=i;return true;
    }
    return false;
}
struct Particle {
    std::array<float,3> Position{},Velocity{};
    float Roll=0,DieTime=0,Lifetime=0,RollDelta=0,NearClip=16,FarClip=64;
    std::array<unsigned char,3> Color{};
    unsigned char StartAlpha=0,EndAlpha=0,StartSize=0,EndSize=0,Flags=0;
    Material Texture=Material::Unknown;
    std::uint16_t MaterialIndex=0xffff;
    unsigned char EmitterKind=0;
    std::array<float,4> UV{};
};
struct Frame {
    int Tick=-1;
    bool Complete=false;
    std::size_t Emitters=0,Expected=0,UnknownMaterials=0,Rejected=0;
    std::vector<Particle> Particles;
    std::vector<std::string> Materials;
    std::size_t OtherEmitters=0,OtherRejected=0;
    // Complete describes selected capture bindings, not necessarily the
    // entire legacy manager. Blanket suppression needs independent coverage.
    bool ObservedActiveKnown=false;
    std::size_t ObservedActive=0;
    std::size_t UncapturedActive()const{return ObservedActive>Particles.size()?ObservedActive-Particles.size():0;}
    bool RecordedIsolationReady()const{
        return Complete&&ObservedActiveKnown&&!Rejected&&!OtherRejected&&!UnknownMaterials&&
            Expected==Particles.size()&&ObservedActive==Particles.size();
    }
    std::size_t Bytes() const {std::size_t n=sizeof(Frame)+Particles.capacity()*sizeof(Particle)+Materials.capacity()*sizeof(std::string);for(const auto &s:Materials)n+=s.capacity();return n;}
};
// Capture only the exact named CSimpleEmitter dissolve type, with the binding
// layout checked by the caller. No addresses are returned or kept in history.
template<class Reader>
bool CaptureBinding(Address binding,unsigned expected,Address spark,Address glow,Reader read,Frame &frame,const std::map<Address,std::string> *names=nullptr,unsigned emitterKind=0) {
    auto get=[&](Address a,auto &v){return a>=0x10000&&read(a,&v,sizeof(v));};
    if(emitterKind>=SimpleEmitterContractCount||expected>2048||frame.Particles.size()+expected>2048)return false;
    float nearClip=16,farClip=64;
    if(!get(binding+0x140,nearClip)||!get(binding+0x144,farClip)||!std::isfinite(nearClip)||!std::isfinite(farClip)||nearClip<0||farClip<=nearClip)return false;
    std::vector<Particle> local;local.reserve(expected);
    std::set<Address> materials,particles;
    std::size_t unknown=0;
    auto materialNames=frame.Materials;
    for(unsigned bucket=0;bucket<8;++bucket) {
        Address group=0;
        if(!get(binding+0xb0+8*bucket,group))return false;
        while(group) {
            Address materialGroup=0,prev=0,next=0,hashNext=0;
            if(materials.size()>=2048||!materials.insert(group).second||
               !get(group,materialGroup)||!materialGroup||
               !get(group+8,prev)||!get(group+16,next)||!get(group+0x30,hashNext))return false;
            const Address sentinel=group+8,first=next,last=prev;
            Address prior=sentinel;
            while(next!=sentinel) {
                // Copy contiguous particle and subtexture records in two
                // bounded reads, rather than one process-memory read per field.
                std::array<unsigned char,0x4c> raw{};
                std::array<unsigned char,0x18> tex{};
                auto copy=[](const auto &bytes,std::size_t off,auto &v){std::memcpy(&v,bytes.data()+off,sizeof(v));};
                Address back=0,forward=0,subtexture=0,subGroup=0;
                if(local.size()>=expected||!particles.insert(next).second||!get(next,raw))return false;
                copy(raw,0,back);copy(raw,8,forward);copy(raw,0x10,subtexture);
                if(back!=prior||!get(subtexture,tex))return false;
                copy(tex,0x10,subGroup);if(subGroup!=materialGroup)return false;
                Particle p;p.NearClip=nearClip;p.FarClip=farClip;p.EmitterKind=static_cast<unsigned char>(emitterKind);
                copy(raw,0x18,p.Position);copy(raw,0x28,p.Velocity);
                copy(raw,0x34,p.Roll);copy(raw,0x38,p.DieTime);copy(raw,0x3c,p.Lifetime);
                copy(raw,0x40,p.Color);copy(raw,0x43,p.StartAlpha);copy(raw,0x44,p.EndAlpha);
                copy(raw,0x45,p.StartSize);copy(raw,0x46,p.EndSize);copy(raw,0x47,p.Flags);
                copy(raw,0x48,p.RollDelta);copy(tex,0,p.UV);
                for(float v:p.Position)if(!std::isfinite(v))return false;
                for(float v:p.Velocity)if(!std::isfinite(v))return false;
                for(float v:p.UV)if(!std::isfinite(v))return false;
                if(!std::isfinite(p.Roll)||!std::isfinite(p.RollDelta)||!std::isfinite(p.DieTime)||
                   !std::isfinite(p.Lifetime)||p.DieTime<=0||p.Lifetime<0)return false;
                if(spark&&subtexture==spark)p.Texture=Material::Spark;
                else if(glow&&subtexture==glow)p.Texture=Material::CombineMuzzle;
                else if(names) {
                    auto found=names->find(subtexture);
                    if(found!=names->end()) {
                        auto it=std::find(materialNames.begin(),materialNames.end(),found->second);
                        if(it==materialNames.end()&&materialNames.size()<1024){materialNames.push_back(found->second);it=std::prev(materialNames.end());}
                        if(it!=materialNames.end()){p.Texture=Material::Named;p.MaterialIndex=static_cast<std::uint16_t>(it-materialNames.begin());}
                    }
                    if(p.Texture==Material::Unknown)++unknown;
                } else ++unknown;
                local.push_back(p);prior=next;next=forward;
            }
            Address checkFirst=0,checkLast=0,checkHash=0;
            if(prior!=last||!get(group+8,checkLast)||checkLast!=last||
               !get(group+16,checkFirst)||checkFirst!=first||
               !get(group+0x30,checkHash)||checkHash!=hashNext)return false;
            group=hashNext;
        }
    }
    std::uint16_t count=0;
    if(local.size()!=expected||!get(binding+0x90,count)||count!=expected)return false;
    frame.Materials=std::move(materialNames);
    frame.UnknownMaterials+=unknown;
    frame.Particles.insert(frame.Particles.end(),local.begin(),local.end());
    return true;
}
class History {
public:
    explicit History(std::size_t budget=64u*1024u*1024u):Budget(budget){}
    std::deque<Frame> Frames;
    std::size_t Bytes=0,Evicted=0,Rejected=0;
    std::uint64_t Revision=0;
    void Clear(){Frames.clear();Leased.reset();Bytes=Evicted=Rejected=0;++Revision;}
    bool Append(Frame frame) {
        const auto cost=frame.Bytes();
        // Reject before altering history or the immutable preview lease.
        if(frame.Tick<0||!frame.Complete||cost>Budget){++Rejected;return false;}
        if(!Frames.empty()&&frame.Tick<Frames.back().Tick)Clear();
        ++Revision;Leased.reset();
        if(!Frames.empty()&&frame.Tick==Frames.back().Tick){Bytes-=Frames.back().Bytes();Frames.pop_back();}
        while(!Frames.empty()&&(Bytes>Budget-cost||Frames.size()>=32768)){
            Bytes-=Frames.front().Bytes();Frames.pop_front();++Evicted;
        }
        Bytes+=cost;Frames.push_back(std::move(frame));return true;
    }
    // Same bounded, causal sample policy as modern particle history.
    const Frame *ForPreview(int tick,int maxGap=2) const {
        if(Frames.empty()||tick<Frames.front().Tick||tick>Frames.back().Tick||maxGap<0)return nullptr;
        auto it=std::upper_bound(Frames.begin(),Frames.end(),tick,[](int t,const Frame &f){return t<f.Tick;});
        if(it==Frames.begin())return nullptr;
        --it;return static_cast<std::int64_t>(tick)-it->Tick<=maxGap?&*it:nullptr;
    }
    // One immutable preview copy per resolved tick/revision, not per render.
    // The lease survives history mutation while a draw is in flight.
    std::shared_ptr<const Frame> ShareForPreview(int tick,int maxGap=2) const {
        const auto *sample=ForPreview(tick,maxGap);
        if(!sample)return {};
        if(!Leased||Leased->Tick!=sample->Tick||LeaseRevision!=Revision){
            Leased=std::make_shared<const Frame>(*sample);
            LeaseRevision=Revision;
        }
        return Leased;
    }
    const Frame *At(int tick) const {
        auto it=std::lower_bound(Frames.begin(),Frames.end(),tick,[](const Frame &f,int t){return f.Tick<t;});
        return it!=Frames.end()&&it->Tick==tick?&*it:nullptr;
    }
private:
    mutable std::shared_ptr<const Frame> Leased;
    mutable std::uint64_t LeaseRevision=0;
    std::size_t Budget;
};
}} // namespace
