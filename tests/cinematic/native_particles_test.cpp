#include "shared/NativeParticleSnapshot.h"
#include "shared/NativeParticleBillboard.h"
#include "shared/NativeParticleMesh.h"
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <map>
using namespace advancedfx::NativeParticles;
static void check(bool b,const char *s){if(!b){std::cerr<<s<<"\n";std::exit(1);}}
int main(){
    using namespace Layout;
    unsigned sheetIndex=0;
    check(SpriteSheetIndex(1.5f,1.f,2.f,1.f,1.f,false,false,false,sheetIndex)&&sheetIndex==512,"native sheet age and rate");
    check(SpriteSheetIndex(3.f,1.f,1.f,1.f,1.f,true,false,true,sheetIndex)&&sheetIndex==1023,"fit lifetime clamp");
    check(SpriteSheetIndex(3.5f,1.f,1.f,1.f,2.f,false,true,false,sheetIndex)&&sheetIndex==256,"sequence duration and wrap");
    check(!SpriteSheetIndex(0.f,1.f,1.f,1.f,1.f,false,false,false,sheetIndex),"negative historical age rejected");
    check(Billboard::DynamicFormat(0x40705)==0x40305&&Billboard::PackedStride(0x40305)==24&&!Billboard::PackedStride(0x40705),"native dynamic mesh strips compression only, shader flag is non-stream");
    check(Billboard::ShaderFactoryOwner(100,100,0)==1&&Billboard::ShaderFactoryOwner(200,0,200)==2,"active shader factory owner");
    check(!Billboard::ShaderFactoryOwner(100,100,100)&&!Billboard::ShaderFactoryOwner(100,200,300)&&!Billboard::ShaderFactoryOwner(0,0,0),"reject ambiguous, foreign or null shader factory owner");
    constexpr Address base=0x10000000, root=0x20000000, child=0x30000000, xyz=0x40000000;
    std::map<Address,unsigned char> bytes;
    auto put=[&](Address a,const auto &v){const auto *p=reinterpret_cast<const unsigned char*>(&v);for(std::size_t i=0;i<sizeof(v);++i)bytes[a+i]=p[i];};
    auto read=[&](Address a,void *out,std::size_t n){auto *p=static_cast<unsigned char*>(out);for(std::size_t i=0;i<n;++i){auto it=bytes.find(a+i);if(it==bytes.end())return false;p[i]=it->second;}return true;};
    put(base+ManagerReady,std::uint32_t(1));put(base+Manager+RootHead,root);
    put(root,base+RootVtable);put(root+RootNext,Address(0));put(root+RootPrev,Address(0));
    const auto coll=root+RootCollection;
    put(coll+Active,5);put(coll+ChildHead,child);put(coll+Xyz,xyz);put(coll+XyzStride,Address(12));
    const float p[24]={1,2,3,4,10,20,30,40,100,200,300,400,5,6,7,8,50,60,70,80,500,600,700,800};
    put(xyz,p);
    put(child+Active,2);put(child+ChildHead,Address(0));put(child+ChildNext,Address(0));put(child+Xyz,xyz);put(child+XyzStride,Address(0));
    auto f=Capture(base,10,read);
    check(f.Complete&&f.Roots==1&&f.Children==1&&f.Active==7&&f.Points.size()==7,"root and child coverage");
    check(f.Points[4]==Point{5,50,500}&&f.Points[6]==Point{2,20,200},"four-wide xyz and constant stride");
    History h(4096);check(h.Append(f)&&h.At(10)&&!h.At(11),"exact tick history");
    put(xyz,0.0f);auto newer=Capture(base,11,read);check(h.Append(newer)&&h.At(10)->Points[0][0]==1&&h.At(11)->Points[0][0]==0,"owned history");
    put(child+ChildNext,child);auto cycle=Capture(base,12,read);check(!cycle.Complete&&cycle.Rejected,"child cycle bounded");
    put(child+ChildNext,Address(0));put(coll+XyzStride,Address(99));auto invalid=Capture(base,12,read);check(!invalid.Complete&&invalid.Points.size()==2,"unexpected stride rejected");
    put(root,Address(0));check(!Capture(base,13,read).Complete,"root vtable guard");
    const auto oldBytes=h.Bytes,oldRevision=h.Revision;
    auto oldLease=h.ShareForPreview(11);auto invalidTick=f;invalidTick.Tick=-1;
    check(!h.Append(invalidTick)&&h.Bytes==oldBytes&&h.Revision==oldRevision&&oldLease==h.ShareForPreview(11),"invalid tick preserves interval and lease");
    // The one-entry decode cache legitimately changes when accessing another
    // tick; verify lease identity before performing those lookups.
    check(h.At(10)&&h.At(11),"invalid tick preserves both recorded samples");
    History retain(HistoryStorage::Store(f).BytesUsed());check(retain.Append(f),"retention budget");
    auto oversized=f;oversized.Tick=9;oversized.Points.resize(2048);
    for(std::size_t i=0;i<oversized.Points.size();++i)oversized.Points[i]={float(i),float(i*i),float(i%11)};
    check(HistoryStorage::Store(oversized).BytesUsed()>retain.BudgetBytes(),"oversized fixture");
    auto retainedLease=retain.ShareForPreview(10);const auto retainedBytes=retain.Bytes;
    check(!retain.Append(oversized)&&retain.At(10)&&retain.Bytes==retainedBytes&&retain.ShareForPreview(10)==retainedLease,"oversized backward sample preserves interval");
    check(h.Append(f)&&!h.At(11),"backward tick resets history");
    History small(4096);check(small.Append(f),"initial budget sample");small.SetBudget((std::max)(small.Bytes,HistoryStorage::Store(newer).BytesUsed()));check(small.Append(newer)&&small.Frames.size()==1&&small.At(11),"rolling budget");
    // Restore root list and positions; synthesize the indexed attribute arrays.
    put(root,base+RootVtable);put(coll+XyzStride,Address(12));
    constexpr Address def=0x50000000,name=0x51000000,radius=0x52000000,tint=0x53000000,ids=0x54000000;
    char text[128]="test_effect";
    put(def+DefinitionName,name);put(name,text);
    put(coll+Definition,def);put(child+Definition,def);put(coll+Clock,2.5f);put(child+Clock,1.5f);
    // Read-only factory dictionary lookup: exact name, bounded tree,
    // string pool, definition vector and same native definition name.
    {
        constexpr Address dictionary=0x60000000,defs=0x61000000,nodes=0x62000000,blocks=0x63000000,block=0x64000000;
        put(dictionary,defs);put(dictionary+8,2);put(dictionary+0x10,2);
        put(dictionary+0x28,nodes);put(dictionary+0x30,2);put(dictionary+0x38,std::uint16_t(0));
        put(dictionary+0x48,static_cast<unsigned char>(1));put(dictionary+0x58,blocks);put(dictionary+0x68,1);
        put(defs,Address(0));put(defs+8,def);
        put(nodes,std::array<std::uint16_t,6>{0xffff,1,0xffff,0,0,0});
        put(nodes+12,std::array<std::uint16_t,6>{0xffff,0xffff,0,0,0,4});
        put(blocks,block);put(block,128);put(block+4,16);
        const char keys[16]={'a','a','a',0,'t','e','s','t','_','e','f','f','e','c','t',0};put(block+8,keys);
        std::array<char,128> wanted{};std::copy(text,text+sizeof("test_effect"),wanted.begin());
        check(FindQueuedDefinition(dictionary,wanted,read)==def,"verified symbol lookup yields exact definition");
        Address value=1;put(defs+8,Address(0));
        check(ReadQueuedDictionaryValue(dictionary,wanted,read,value)&&value==0,"populated sheet symbol may map to known null");
        check(!FindQueuedDefinition(dictionary,wanted,read),"null dictionary value is not a definition");
        put(defs+8,def);
        wanted[0]='T';check(!FindQueuedDefinition(dictionary,wanted,read),"case-insensitive lookup still requires exact recorded definition name");wanted[0]='t';
        put(nodes,std::array<std::uint16_t,6>{0xffff,0,0xffff,0,0,0});
        check(!FindQueuedDefinition(dictionary,wanted,read),"cyclic symbol traversal rejected");
        put(nodes,std::array<std::uint16_t,6>{0xffff,1,0xffff,0,0,0});
        put(block+4,10);check(!FindQueuedDefinition(dictionary,wanted,read),"unterminated pool string rejected");
        put(block+4,16);put(dictionary+0x10,1);check(!FindQueuedDefinition(dictionary,wanted,read),"definition index out of range rejected");
    }
    // Definition metadata is captured independently of future live witnesses.
    constexpr Address renderArray=0x55000000,renderOp=0x56000000,trailOp=0x57000000;
    put(def+0x268,renderArray);put(def+0x278,2);
    put(renderArray,renderOp);put(renderArray+8,trailOp);
    put(renderOp,base+0xe0a2b8);put(base+0xe0a2b8+0x48,base+0x8f5a00);
    put(trailOp,base+0xe0a408);put(base+0xe0a408+0x48,base+0x8f67f0);
    put(coll+0x10,Address(0));put(coll+0x2788,Address(0));
    put(child+0x10,Address(0x58000000));put(child+0x2788,Address(0));
    std::array<Address,AttributeCount> pointers{},strides{};
    pointers[Position]=xyz;strides[Position]=12;
    pointers[Radius]=radius;strides[Radius]=4;
    pointers[Tint]=tint;strides[Tint]=0;
    pointers[ParticleId]=ids;strides[ParticleId]=4;
    const float radii[8]={1,2,3,4,5,6,7,8};
    const float colors[12]={.1f,.2f,.3f,.4f,.5f,.6f,.7f,.8f,.9f,1,.1f,.2f};
    const std::uint32_t idWords[8]={1,2,3,4,0x7fc00000u,6,7,8};
    put(radius,radii);put(tint,colors);put(ids,idWords);
    put(coll+Xyz,pointers);put(coll+XyzStride,strides);
    strides[Position]=0;put(child+Xyz,pointers);put(child+XyzStride,strides);
    // Make the full table span readable, as in native collection memory.
    // Compare the broad path and narrow fallback byte-for-byte and count
    // position payload reads for both varying and constant attributes.
    constexpr std::size_t captureTableBytes=std::size_t(XyzStride-Xyz)+sizeof(strides);
    for(auto addr:{coll,child})for(std::size_t i=0;i<captureTableBytes;++i)
        bytes.emplace(addr+Xyz+i,0);
    std::size_t broadReads=0,xyzReads=0;
    auto captureRead=[&](Address a,void *out,std::size_t n){
        if((a==coll+Xyz||a==child+Xyz)&&n==captureTableBytes)++broadReads;
        if(a==xyz)++xyzReads;
        return read(a,out,n);
    };
    auto app=Capture(base,20,captureRead,true);
    check(broadReads==2&&xyzReads==2,"capture batches tables and reads each position payload once");
    auto narrowCapture=[&](Address a,void *out,std::size_t n){
        if((a==coll+Xyz||a==child+Xyz)&&n==captureTableBytes)return false;
        return read(a,out,n);
    };
    auto narrowApp=Capture(base,20,narrowCapture,true);
    check(HistoryStorage::Pack(app)==HistoryStorage::Pack(narrowApp),"capture table fallback preserves packed snapshot");
    check(app.Complete&&app.AppearanceComplete&&app.Collections.size()==2&&app.NamedCollections==2,"full appearance metadata");
    check(app.Collections[0].RenderFamilies==(RenderSprite|RenderTrail)&&app.Collections[1].RenderFamilies==(RenderSprite|RenderTrail|RenderSheet),"capture-time registered renderer families and collection sheet state");
    Frame familyRoundTrip;check(HistoryStorage::Unpack(HistoryStorage::Pack(app),20,familyRoundTrip)&&familyRoundTrip.Collections[1].RenderFamilies==app.Collections[1].RenderFamilies,"renderer census round trip");
    put(def+0x278,257);auto unknownRenderer=Capture(base,20,read,true);put(def+0x278,2);
    check(unknownRenderer.AppearanceComplete&&(unknownRenderer.Collections[0].RenderFamilies&RenderUnknown),"unrecognized renderer metadata does not invalidate existing appearance");
    // A parent with children can own its own independent ordinary sprite.
    // Capture-time material lookup is not required at replay.
    constexpr Address contractOffsets=0x59000000,contractScratch=0x5a000000,contractMaterial=0x5b000000;
    put(def+0x278,1);put(renderOp+0x74,0);put(def+0x218,Address(32));
    put(def+0x348,contractOffsets);put(contractOffsets,Address(0));put(coll+0x2278,contractScratch);
    put(contractScratch+0x14,static_cast<unsigned char>(0));put(contractScratch+0x10,0.f);
    put(def+0x3fa,static_cast<unsigned char>(1));put(def+0x148,contractMaterial);
    unsigned materialReads=0;
    auto recorded=Capture(base,20,read,true,[&](Address m,std::string &n,std::uint64_t &fmt){
        ++materialReads;if(m!=contractMaterial)return false;n="particle/test";fmt=0x40205;return true;});
    check(materialReads==1&&recorded.Collections[0].Sprite.Ready()&&!recorded.Collections[1].Sprite.Ready(),
        "capture material name and format without requiring leaf or later witness");
    Frame decodedContract;check(HistoryStorage::Unpack(HistoryStorage::Pack(recorded),20,decodedContract)&&
        decodedContract.Collections[0].Sprite.Material=="particle/test"&&decodedContract.Collections[0].Sprite.Format==0x40205,
        "owned render contract history round trip");
    // Capture an animated sheet from the actual historical collection, then
    // destroy its witness in the fixture. The decoded cache owns the UVs.
    constexpr Address sheetObject=0x58000000,sheetRows=0x5c000000,seqAttr=0x5d000000,bornAttr=0x5e000000;
    put(child+0x2278,contractScratch);put(def+0x3f8,static_cast<unsigned char>(0));
    put(child+0x22c4,std::array<float,6>{-1,-2,-3,1,2,3});
    put(renderOp+0x68,1.f);put(renderOp+0x70,static_cast<unsigned char>(0));put(renderOp+0x71,static_cast<unsigned char>(0));
    put(sheetObject+8,sheetRows);put(sheetObject+0x288,2);put(sheetObject+0x208,static_cast<unsigned char>(0));put(sheetObject+0x388,1.f);
    put(child+Xyz+8*Sequence,seqAttr);put(child+XyzStride+8*Sequence,Address(0));
    put(child+Xyz+8*Created,bornAttr);put(child+XyzStride+8*Created,Address(0));
    put(seqAttr,std::array<float,4>{0,0,0,0});put(bornAttr,std::array<float,4>{1.f,1.25f,0,0});
    const SpriteUv firstUv{.25f,.25f,.5f,.5f},secondUv{.5f,.5f,.75f,.75f};
    put(sheetRows+512*0x44,firstUv);put(sheetRows+256*0x44,secondUv);
    auto atlas=Capture(base,20,read,true,[&](Address m,std::string &n,std::uint64_t &fmt){
        if(m!=contractMaterial)return false;n="particle/test";fmt=0x40205;return true;});
    check(atlas.Collections[1].Sprite.Ready()&&atlas.Collections[1].Sprite.Uvs==std::vector<SpriteUv>{firstUv,secondUv}&&
        atlas.Collections[1].Sprite.SortKnown&&!atlas.Collections[1].Sprite.Sort&&atlas.Collections[1].Sprite.BoundsKnown,
        "capture per-particle historical sheet samples, sort and bounds");
    put(sheetRows+512*0x44,SpriteUv{0,0,1,1});put(child+0x10,Address(0));
    Frame atlasRoundTrip;check(HistoryStorage::Unpack(HistoryStorage::Pack(atlas),20,atlasRoundTrip)&&
        atlasRoundTrip.Collections[1].Sprite.Uvs==std::vector<SpriteUv>{firstUv,secondUv},"historical sheet UVs are owned");
    put(child+0x10,sheetObject);put(sheetObject+0x288,0);
    auto badAtlas=Capture(base,20,read,true,[&](Address,std::string &n,std::uint64_t &fmt){n="particle/test";fmt=0x40205;return true;});
    check(badAtlas.AppearanceComplete&&!badAtlas.Collections[1].Sprite.Ready(),"invalid sheet selection rejects only replay contract");
    put(child+Xyz+8*Sequence,Address(0));put(child+Xyz+8*Created,Address(0));put(child+0x2278,Address(0));
    put(def+0x278,2);
    check(app.Collections[0].Parent==-1&&app.Collections[1].Parent==0&&app.Collections[1].PointStart==5,"frame-local hierarchy");
    check(std::string(app.Collections[0].Name.data())=="test_effect"&&app.Collections[0].HasTime&&app.Collections[0].Time==2.5f,"owned definition name and clock");
    float v=0;std::uint32_t bits=0;
    check(Float(app,app.Collections[0],Radius,4,0,v)&&v==5,"varying scalar second block");
    check(Float(app,app.Collections[0],Tint,4,2,v)&&v==.9f,"constant vec3 repeated across blocks");
    check(Word(app,app.Collections[0],ParticleId,4,0,bits)&&bits==0x7fc00000u,"integer bit pattern retained");
    v=17;check(!Float(app,app.Collections[0],ParticleId,4,0,v)&&v==17,"invalid float preserves caller fallback");
    check(!Word(app,app.Collections[0],Alpha,0,0,bits)&&!Word(app,app.Collections[0],Radius,5,0,bits),"unavailable and out-of-range fields");
    put(radius,99.0f);check(Float(app,app.Collections[0],Radius,0,0,v)&&v==1,"independent attribute storage");
    put(coll+XyzStride+8*Radius,Address(99));auto partial=Capture(base,21,read,true);
    check(partial.Complete&&!partial.AppearanceComplete&&partial.AppearanceRejected&&partial.Points.size()==7,"appearance failure preserves positions");
    auto old=Capture(base,22,read,false);check(old.Complete&&!old.Appearance&&old.Collections.empty()&&old.Words.empty(),"position-only fallback stays opt-in");
    check(app.Bytes()>old.Bytes(),"appearance included in rolling payload budget");
    check(Components(Rotation)==3&&Components(TraceNormal)==1,"native component mask");
    constexpr Address rot=0x55000000;
    pointers[Rotation]=rot;strides[Rotation]=12;put(rot,p);
    strides[Position]=12;strides[Radius]=4;put(coll+Xyz,pointers);put(coll+XyzStride,strides);
    auto rotation=Capture(base,23,read,true);
    check(rotation.AppearanceComplete&&Float(rotation,rotation.Collections[0],Rotation,4,2,v)&&v==500,"three-component rotation storage");
    History gaps(4096);auto g=f;g.Tick=30;check(gaps.Append(g),"first sample");g.Tick=33;check(gaps.Append(g),"second sample");
    check(gaps.ForPreview(31)->Tick==30&&gaps.ForPreview(32)->Tick==30&&gaps.ForPreview(33)->Tick==33,"causal short gap hold");
    check(!gaps.ForPreview(29)&&!gaps.ForPreview(34)&&!gaps.ForPreview(32,1),"never extrapolate or bridge long gap");
    // A single detached node with sequential owned varying allocations.
    constexpr Address detached=0x60000000,mem=0x61000000;
    auto simple=app;simple.Collections.resize(1);auto &c=simple.Collections[0];
    put(detached+Definition,def);put(detached+Active,0);put(detached+0x60,12);put(detached+0x64,8);
    put(detached+ChildHead,Address(0));put(detached+0x22e8,std::array<unsigned char,0x328>{});put(detached+0x22e8,mem);
    std::array<Address,32> dp{},ds{};dp[Position]=mem;ds[Position]=12;
    dp[Radius]=mem+12*3*4;ds[Radius]=4;
    dp[Tint]=tint;dp[ParticleId]=dp[Radius]+12*4;ds[ParticleId]=4;
    put(detached+Xyz,dp);put(detached+XyzStride,ds);
    ChildIndex topology;
    check(BuildChildIndex(simple,topology)&&topology.size()==simple.Collections.size(),"prepared recorded topology");
    std::size_t reads=0;
    auto counted=[&](Address a,void *out,std::size_t n){++reads;return read(a,out,n);};
    auto plan=PlanDetached(simple,0,detached,counted,&topology);
    check(reads==7,"detached header and attribute tables use bounded reads");
    auto narrow=[&](Address a,void *out,std::size_t n){if((a==detached+Definition&&n==16)||(a==detached+0x22e8&&n==0x328))return false;return read(a,out,n);};
    auto fallback=PlanDetached(simple,0,detached,narrow,&topology);
    check(fallback.Error.empty()&&fallback.Copies.size()==plan.Copies.size()&&fallback.Particles==plan.Particles,"narrow field fallback preserves restore plan");
    auto invalidTopology=simple;invalidTopology.Collections[0].Parent=0;
    check(!BuildChildIndex(invalidTopology,topology),"cyclic recorded hierarchy rejected");
    check(plan.Error.empty()&&plan.Nodes==1&&plan.Particles==5&&plan.Copies.size()==3&&plan.Constants==1,"validated detached copy plan");
    auto scratch=plan;
    scratch.Copies.reserve(128);scratch.Bindings.reserve(64);
    const auto copyCapacity=scratch.Copies.capacity(),bindingCapacity=scratch.Bindings.capacity();
    scratch=PlanDetached(simple,0,detached,read,nullptr,std::move(scratch));
    check(scratch.Error.empty()&&scratch.Nodes==plan.Nodes&&scratch.Particles==plan.Particles&&
        scratch.Constants==plan.Constants&&scratch.Copies.size()==plan.Copies.size()&&
        scratch.Copies.capacity()==copyCapacity&&scratch.Bindings.capacity()==bindingCapacity,
        "detached plan scratch preserves capacity without accumulating results");
    scratch=PlanDetached(simple,0,0,read,nullptr,std::move(scratch));
    check(!scratch.Error.empty()&&scratch.Copies.empty()&&scratch.Bindings.empty()&&!scratch.Nodes&&!scratch.Particles&&
        scratch.Copies.capacity()==copyCapacity&&scratch.Bindings.capacity()==bindingCapacity,
        "failed scratch plan never exposes previous bindings");
    scratch=PlanDetached(simple,0,detached,read,nullptr,std::move(scratch));
    check(scratch.Error.empty()&&scratch.Copies.size()==plan.Copies.size()&&scratch.Bindings.size()==1,
        "successful retry resets prior scratch failure");
    put(name,'X');check(!PlanDetached(simple,0,detached,read).Error.empty(),"batched name mismatch rejected");put(name,text);
    dp[Radius]+=4;put(detached+Xyz,dp);
    check(!PlanDetached(simple,0,detached,read).Error.empty()&&PlanDetached(simple,0,detached,read).Copies.empty(),"wrong allocation address fails closed");
    check(app.SharedConstantWords>=12,"identical constant tint shared between collections");
    check(app.Collections[0].Attributes[Tint].Start==app.Collections[1].Attributes[Tint].Start,"shared constant offsets remain readable");
    check(Float(app,app.Collections[1],Tint,1,1,v)&&v==.6f,"shared lane data unchanged");
    History resized(4096);check(resized.Append(f)&&resized.Append(newer),"budget fixture");
    resized.SetBudget((std::max)(HistoryStorage::Store(f).BytesUsed(),HistoryStorage::Store(newer).BytesUsed()));
    check(resized.Frames.size()==1&&resized.At(11)&&resized.Evicted==1,"budget shrink evicts oldest");
    resized.SetBudget(4096);check(resized.Frames.size()==1&&resized.Evicted==1,"budget expansion cannot restore evicted frames");
    resized.SetBudget(0);check(resized.Frames.empty()&&resized.Bytes==0&&resized.Evicted==2,"budget stays bounded");
    check(!resized.Append(f)&&resized.Rejected==1,"oversized frame counted");
    // Independent lossless storage, including non-finite integer bit patterns,
    // names, hierarchy, signed zero, constant sharing and incomplete positions.
    auto stored=HistoryStorage::Store(app);Frame restored;
    check(HistoryStorage::Load(stored,restored),"decode appearance snapshot");
    {auto stepped=app;stepped.Collections[0].Step=.015f;stepped.Collections[0].HasStep=true;
     Frame decodedStep;check(HistoryStorage::Load(HistoryStorage::Store(stepped),decodedStep)&&decodedStep.Collections[0].HasStep&&decodedStep.Collections[0].Step==.015f,"recorded timestep roundtrip");
     stepped.Collections[0].Step=-1.f;check(!HistoryStorage::Load(HistoryStorage::Store(stepped),decodedStep),"invalid timestep rejected");}
    check(HistoryStorage::Pack(restored)==HistoryStorage::Pack(app)&&restored.Words==app.Words&&restored.Points==app.Points,"lossless appearance roundtrip");
    check(Float(restored,restored.Collections[1],Tint,1,1,v)&&v==.6f,"restored shared attributes");
    auto broken=partial;broken.Points[0][0]=-0.0f;
    check(HistoryStorage::Load(HistoryStorage::Store(broken),restored)&&std::signbit(restored.Points[0][0]),"fallback points preserve bits");
    History random(4096*4);check(random.Append(app)&&random.Append(rotation),"compressed appearance history");
    check(random.At(23)&&random.At(20)&&random.At(20)->Words==app.Words&&random.At(23)->Words==rotation.Words,"reverse and repeated random access");
    auto leased=random.ShareForPreview(23);
    check(leased&&leased.get()==random.ShareForPreview(23).get(),"stationary preview reuses immutable decoded storage");
    check(random.ShareForPreview(22)->Tick==20&&leased->Words==rotation.Words,"lease survives different tick decoding");
    auto changed=rotation;changed.Words[0]^=1;
    check(random.Append(changed)&&random.At(23)->Words==changed.Words,"same tick replacement invalidates decoded cache");
    check(random.RawBytes>=random.Bytes,"synthetic snapshots reduced");
    check(leased->Words==rotation.Words&&random.ShareForPreview(23).get()!=leased.get(),"lease survives replacement at same tick");
    random.Clear();
    check(!random.ShareForPreview(23)&&random.DecodedBytes()==0&&leased->Words==rotation.Words,"lease survives clear without stale lookup");
    HistoryCodec::Bytes repeat(100000,42),decoded;
    auto encoded=HistoryCodec::Encode(repeat);
    check(encoded.size()<3000&&HistoryCodec::Decode(encoded,repeat.size(),decoded)&&decoded==repeat,"repeated run and overlapping match");
    HistoryCodec::Bytes noise(20000);std::uint32_t rng=12345;
    for(auto &b:noise){rng=rng*1664525u+1013904223u;b=static_cast<std::uint8_t>(rng>>24);}
    check(HistoryCodec::Decode(HistoryCodec::Encode(noise),noise.size(),decoded)&&decoded==noise,"incompressible bytes roundtrip");
    // Explicit distance-one, overlapping periodic and non-overlapping
    // matches exercise the bulk decoder independently of encoder choices.
    check(HistoryCodec::Decode({0,42,255,1,0},132,decoded)&&decoded==HistoryCodec::Bytes(132,42),"distance-one maximum match");
    HistoryCodec::Bytes periodic;
    for(std::size_t i=0;i<134;++i)periodic.push_back(static_cast<std::uint8_t>(i%3+1));
    check(HistoryCodec::Decode({2,1,2,3,255,3,0},134,decoded)&&decoded==periodic,"overlapping distance-three match");
    check(HistoryCodec::Decode({3,1,2,3,4,128,4,0},8,decoded)&&decoded==HistoryCodec::Bytes({1,2,3,4,1,2,3,4}),"nonoverlapping match");
    check(!HistoryCodec::Decode({128,0,0},4,decoded)&&!HistoryCodec::Decode({127,1},128,decoded),"malformed codec input rejected");
    check(!HistoryCodec::Decode(encoded,repeat.size()-1,decoded),"decoded size bound");
    check(plan.Bindings.size()==1&&plan.Bindings[0].Native==detached&&plan.Bindings[0].Recorded==0&&plan.Bindings[0].Definition==def,"native activation binding");
    std::vector<CopyOp> copies;
    AppendCopy(copies,0,{0x10000,0,12});AppendCopy(copies,0,{0x10030,12,4});
    check(copies.size()==1&&copies[0].Count==16,"adjacent source/destination coalesce");
    AppendCopy(copies,0,{0x10044,16,4});check(copies.size()==2,"destination gap never overwritten");
    AppendCopy(copies,0,{0x10054,21,4});check(copies.size()==3,"source gap never overwritten");
    AppendCopy(copies,copies.size(),{0x10064,25,4});check(copies.size()==4,"no cross-collection merge");
    auto prefix=ActivationPrefix(1.25f,5);float clock=0;std::memcpy(&clock,&prefix[5],sizeof(clock));
    check(clock==1.25f&&prefix[0]==prefix[5]&&prefix[1]==prefix[5]&&prefix[2]==prefix[5]&&prefix[3]==prefix[5]&&prefix[4]==2,"activation prefix preserves all clock/count fields");
    Frame forest;forest.Collections.resize(7);
    forest.Collections[0].Parent=-1;forest.Collections[1].Parent=0;forest.Collections[2].Parent=1;
    forest.Collections[3].Parent=0;forest.Collections[4].Parent=-1;forest.Collections[5].Parent=4;forest.Collections[6].Parent=-1;
    forest.Collections[2].Active=4;forest.Collections[3].Active=8;forest.Collections[4].Active=3;
    std::vector<std::size_t> visited;
    ReplayForest(forest,[&](std::size_t i,std::size_t active){visited.push_back(i);check(active>0,"empty branches skipped");return i!=0;});
    check(visited==std::vector<std::size_t>{0,1,3,4},"root success avoids duplicates; root failure falls back to child subtrees");
    ChildIndex forestIndex;check(BuildChildIndex(forest,forestIndex),"forest topology");
    visited.clear();ReplayForest(forest,[&](std::size_t i,std::size_t){visited.push_back(i);return i!=0;},&forestIndex);
    check(visited==std::vector<std::size_t>{0,1,3,4},"prepared forest traversal identical");
    forestIndex[0].clear();visited.clear();ReplayForest(forest,[&](std::size_t i,std::size_t){visited.push_back(i);return true;},&forestIndex);
    check(visited.empty(),"missing prepared edge rejected before submission");
    // Recorded preflight preserves root-first fallback: an incomplete
    // child rejects the parent factory attempt, not a valid sibling.
    Frame full;full.Complete=full.Appearance=true;full.Collections.resize(3);
    for(std::size_t i=0;i<full.Collections.size();++i){
        auto &node=full.Collections[i];node.Parent=i?0:-1;node.Name[0]='x';node.HasTime=true;node.Time=1;
        node.Active=i?4:0;
        if(node.Active)for(unsigned a=0;a<Layout::AttributeCount;++a){
            node.Mask|=1u<<a;const auto width=4u*Components(a);
            node.Attributes[a]={static_cast<std::uint32_t>(full.Words.size()),width,0};full.Words.resize(full.Words.size()+width);
        }
    }
    std::vector<ReplayPrerequisite> eligible;
    check(BuildReplayPrerequisites(full,eligible)&&std::all_of(eligible.begin(),eligible.end(),[](auto why){return why==ReplayPrerequisite::Ready;}),"complete recorded tree eligible");
    auto damaged=full;damaged.Collections[1].Mask&=~1u;
    check(BuildReplayPrerequisites(damaged,eligible)&&eligible[0]==ReplayPrerequisite::Descendant&&eligible[1]==ReplayPrerequisite::Mask&&eligible[2]==ReplayPrerequisite::Ready,"invalid child blocks parent only");
    std::vector<std::size_t> factory;
    ReplayForest(damaged,[&](std::size_t i,std::size_t){if(eligible[i]!=ReplayPrerequisite::Ready)return false;factory.push_back(i);return true;});
    check(factory==std::vector<std::size_t>{2},"recorded-only rejection skips impossible factories, preserves valid sibling");
    damaged=full;damaged.Collections[1].Attributes[Position].Start=0xffffffffu;
    check(BuildReplayPrerequisites(damaged,eligible)&&eligible[1]==ReplayPrerequisite::Block,"recorded block bounds");
    damaged=full;damaged.Collections[1].Active=Layout::MaxDetachedActive+1;
    check(BuildReplayPrerequisites(damaged,eligible)&&eligible[1]==ReplayPrerequisite::Capacity,"recorded native capacity limit");
    damaged=full;damaged.Collections[1].Name.fill('x');
    check(BuildReplayPrerequisites(damaged,eligible)&&eligible[1]==ReplayPrerequisite::Name,"unterminated recorded definition rejected");
    damaged=full;damaged.Collections[0].HasTime=false;
    check(BuildReplayPrerequisites(damaged,eligible)&&eligible[0]==ReplayPrerequisite::Clock&&eligible[1]==ReplayPrerequisite::Ready,"empty node still requires clock, children remain eligible");
    damaged.Collections[1].Parent=1;check(!BuildReplayPrerequisites(damaged,eligible)&&eligible.empty(),"malformed recorded hierarchy rejected");
    Frame empty;empty.Complete=empty.Appearance=empty.AppearanceComplete=true;
    check(RecordedIsolationReady(empty),"complete empty capture may isolate live effects");
    full.AppearanceComplete=true;full.Active=8;full.Points.resize(8);
    check(RecordedIsolationReady(full),"compatible complete tree may isolate");
    auto immutable=std::make_shared<const Frame>(full);
    ReplayPreparation prep(immutable);
    check(prep.Matches(*immutable)&&prep.Valid()&&prep.IsolationReady()&&!prep.Matches(full),"preparation is bound to exact immutable lease");
    std::vector<std::size_t> planned,ordinary;
    prep.Walk(*immutable,[&](std::size_t i,std::size_t count){planned.push_back(i);check(count>0,"prepared traversal skips empty subtrees");return i!=0;});
    ReplayForest(*immutable,[&](std::size_t i,std::size_t){ordinary.push_back(i);return i!=0;});
    check(planned==ordinary&&planned==std::vector<std::size_t>{0,1,2},"prepared fallback order matches ordinary replay");
    planned.clear();prep.Walk(full,[&](std::size_t i,std::size_t){planned.push_back(i);return true;});
    check(planned.empty(),"mismatched frame cannot consume cached topology");
    std::weak_ptr<const Frame> lifetime=immutable;immutable.reset();
    check(lifetime.expired(),"preparation does not pin decoded appearance storage");
    auto malformed=std::make_shared<const Frame>(damaged);
    ReplayPreparation badPrep(malformed);
    check(!badPrep.Valid()&&!badPrep.IsolationReady(),"invalid topology cannot authorize prepared replay");
    auto incomplete=full;incomplete.Collections[1].Mask&=~1u;
    check(!RecordedIsolationReady(incomplete),"incompatible recorded tree cannot authorize blanket hiding");
    incomplete=full;incomplete.Active=7;check(!RecordedIsolationReady(incomplete),"recorded active total mismatch");
    incomplete=full;incomplete.Points.pop_back();check(!RecordedIsolationReady(incomplete),"missing recorded positions");
    incomplete=full;incomplete.AppearanceRejected=1;check(!RecordedIsolationReady(incomplete),"capture rejection prevents isolation");
    incomplete=empty;incomplete.Collections.resize(1);
    check(RecordedIsolationReady(incomplete),"unused empty root does not prevent isolation");
    auto accounting=[](std::int32_t a,std::int32_t b,unsigned char flag){
        GeometryAccounting r{};std::memcpy(r.data(),&a,4);std::memcpy(r.data()+4,&b,4);r[8]=flag;return r;
    };
    const auto prior=accounting(100,200,0);
    check(CompareGeometryAccounting(prior,prior)==GeometryAccountingAction::Unchanged,"no write for unchanged live geometry accounting");
    check(CompareGeometryAccounting(prior,accounting(120,51000,1))==GeometryAccountingAction::Restore,"restore monotonic historical accounting");
    check(CompareGeometryAccounting(prior,accounting(0,0,0))==GeometryAccountingAction::Uncertain,"native reset is not overwritten");
    check(CompareGeometryAccounting(prior,accounting(-1,201,0))==GeometryAccountingAction::Uncertain,"overflow is not overwritten");
    check(CompareGeometryAccounting(accounting(100,200,1),accounting(101,201,0))==GeometryAccountingAction::Uncertain,"unexpected native flag reset is not overwritten");
    check(!GeometryAccountingValid(accounting(0,0,2)),"invalid flag rejected");
    QueuedSpriteAudit audit;
    audit.Observe(0,true,0,true,true,true);
    audit.Observe(7,false,0,true,true,true);
    audit.Observe(5,true,0,true,true,true);
    audit.Observe(3,true,0,false,true,true);
    audit.Observe(2,true,2,true,true,true);
    audit.Observe(1,true,-1,true,false,false);
    audit.Observe(1,true,4,true,true,true);
    check(audit.Nodes==6&&audit.Particles==19&&audit.SingleSprite==5&&audit.NarrowNodes==1&&audit.NarrowParticles==5,
        "sprite census counts only active exact narrow shapes");
    check(audit.Orientation[0]==2&&audit.Orientation[2]==1&&audit.UnknownOrientation==1&&audit.OtherOrientation==1&&
        audit.NoAuxiliary==4&&audit.NoPost==4&&audit.MaterialReady==4,
        "sprite census keeps orientation and independent blockers separate");
    check(audit.Describe().find("not queued eligibility")!=std::string::npos,"sprite census does not claim queued eligibility");
    // Registered witness: duplicate names with incompatible definitions,
    // unknown initializers and cyclic native lists must not be trusted.
    put(root,base+RootVtable);put(root+RootNext,Address(0));put(root+RootPrev,Address(0));
    put(coll+ChildHead,Address(0));put(coll+Definition,def);
    put(coll+0x10,Address(0));put(coll+0x2788,Address(0));
    put(def+0x318,int(0));put(def+0x218,Address(32));
    for(unsigned i=0;i<6;++i)put(def+0x258+i*0x20,int(0));
    constexpr Address ops=0x60000000,offsets=0x61000000,sprite=0x62000000;
    put(def+0x278,int(1));put(def+0x268,ops);put(def+0x348,offsets);
    put(ops,sprite);put(offsets,Address(0));put(sprite,base+0xe0a2b8);
    put(base+0xe0a2b8+0x10,base+0x8f5950);put(base+0xe0a2b8+0x48,base+0x8f5a00);
    put(sprite+0x74,int(0));
    bool witnessComplete=false;
    auto shapes=AuditRegisteredSpriteFactories(base,read,witnessComplete);
    check(witnessComplete&&shapes.size()==1&&shapes.begin()->second.Narrow(),"factory-free narrow live witness");
    QueuedSpriteAudit pre;pre.FactoryWitnessComplete=witnessComplete;pre.ObserveFactory(app,shapes);
    check(pre.WitnessMatched==2&&pre.WitnessNarrow==2&&pre.WitnessParticles==7,"pre-factory history name census");
    put(def+0x218,Address(16));
    shapes=AuditRegisteredSpriteFactories(base,read,witnessComplete);
    check(witnessComplete&&!shapes.begin()->second.ScratchBounded,"scratch bounds checked");
    put(def+0x218,Address(32));put(base+0xe0a2b8+0x10,base+0x12345);
    shapes=AuditRegisteredSpriteFactories(base,read,witnessComplete);
    check(witnessComplete&&!shapes.begin()->second.KnownInitializers,"unknown initializer rejected");
    put(base+0xe0a2b8+0x10,base+0x8f5950);
    constexpr Address witnessScratch=0x63000000,material=0x64000000;
    put(coll+0x2278,witnessScratch);put(witnessScratch+0x14,static_cast<unsigned char>(0));put(witnessScratch+0x10,0.f);
    put(def+0x3fa,static_cast<unsigned char>(1));put(def+0x148,material);
    std::map<std::string,Address> drawMaterials;
    AuditRegisteredSpriteFactories(base,read,witnessComplete,&drawMaterials);
    check(witnessComplete&&drawMaterials.size()==1&&drawMaterials.begin()->second==material,"callback-local material witness");
    const std::set<std::string> unrelated{"not_this_effect"};
    const auto filtered=AuditRegisteredSpriteFactories(base,read,witnessComplete,&drawMaterials,&unrelated);
    check(witnessComplete&&filtered.empty()&&drawMaterials.empty(),"unrelated definitions excluded without pruning traversal");
    const std::set<std::string> wanted{"test_effect"};
    AuditRegisteredSpriteFactories(base,read,witnessComplete,&drawMaterials,&wanted);
    check(witnessComplete&&drawMaterials.size()==1,"wanted witness retained");
    put(witnessScratch+0x10,1.f);AuditRegisteredSpriteFactories(base,read,witnessComplete,&drawMaterials);
    check(witnessComplete&&drawMaterials.empty(),"nonzero z offset excluded");
    put(witnessScratch+0x10,0.f);put(root+RootNext,root);
    check(AuditRegisteredSpriteFactories(base,read,witnessComplete,&drawMaterials,&unrelated).empty()&&!witnessComplete&&drawMaterials.empty(),"cycle invalidates even a filtered witness");
    // Factory-independent geometry: mixed constant/varying attributes,
    // exact ownership, alpha product, sort, full UVs and bounded indices.
    Frame bill;bill.Complete=bill.Appearance=true;bill.Collections.resize(1);
    auto &bc=bill.Collections[0];bc.Active=3;
    auto attr=[&](unsigned a,std::initializer_list<float> vals,unsigned stride){
        auto &b=bc.Attributes[a];b.Start=static_cast<std::uint32_t>(bill.Words.size());
        b.Count=static_cast<std::uint32_t>(vals.size());b.Stride=static_cast<std::uint8_t>(stride);
        bc.Mask|=1u<<a;
        for(float value:vals){std::uint32_t bits;std::memcpy(&bits,&value,4);bill.Words.push_back(bits);}
    };
    attr(Position,{0,0,0,0,0,0,0,0,-2,-4,2,0},12);
    attr(Radius,{1,1,1,1},0);
    attr(Rotation,{0,0,0,0,0,0,0,0,0,0,0,0},0);
    attr(Tint,{1,1,1,1,.5f,.5f,.5f,.5f,0,0,0,0},0);
    attr(Alpha,{1,1,1,1},0);attr(Alpha2,{.5f,.5f,.5f,.5f},0);
    Billboard::Camera cam;cam.View={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};cam.Forward={0,0,-1};
    std::vector<Billboard::Particle> particles;
    Billboard::Mesh mesh;
    check(Billboard::Prepare(bill,0,particles)&&particles.size()==3&&particles[0].Color==std::array<std::uint8_t,4>{255,128,0,128},"owned billboard attributes and alpha product");
    check(Billboard::Build(particles,cam,true,mesh)&&mesh.Visible==2&&mesh.Culled==1&&mesh.Vertices.size()==8&&mesh.Indices.size()==12,"billboard visibility and counts");
    check(mesh.Vertices[0].Position==Point{-1,-1,-4}&&mesh.Vertices[1].Position==Point{-1,1,-4}&&mesh.Vertices[2].Position==Point{1,1,-4}&&mesh.Vertices[3].Position==Point{1,-1,-4},"native-style quad and far-to-near sort");
    check(mesh.Vertices[0].UV==std::array<float,2>{0,1}&&mesh.Indices==std::vector<std::uint16_t>{0,1,2,0,2,3,4,5,6,4,6,7},"quad UV and indices");
    check(Billboard::Build(particles,cam,false,mesh)&&mesh.Vertices[0].Position[2]==-2,"unsorted source order");
    {auto sheetBill=bill;auto &sp=sheetBill.Collections[0].Sprite;sp.Uvs={{.25f,.5f,.5f,.75f},{0,0,.25f,.25f},{0,0,1,1}};sp.ZOffset=.5f;
     std::vector<Billboard::Particle> sheetParticles;Billboard::Mesh sheetMesh;
     check(Billboard::Prepare(sheetBill,0,sheetParticles)&&Billboard::Build(sheetParticles,cam,false,sheetMesh)&&
        sheetMesh.Vertices[0].UV==std::array<float,2>{.25f,.75f}&&sheetMesh.Vertices[0].Position[2]==-1.5f,"recorded UV and camera-relative z offset");
     sp.SortKnown=true;sp.Sort=false;check(Billboard::Prepare(sheetBill,0,sheetParticles)&&sheetParticles[0].Index==2,"recorded unsorted native reverse traversal");
     sp.Uvs.pop_back();check(!Billboard::Prepare(sheetBill,0,sheetParticles),"partial sheet UV payload rejected");}
    particles[0].Rotation=1.57079632679f;
    check(Billboard::Build(particles,cam,false,mesh)&&std::abs(mesh.Vertices[0].Position[0]-1)<1e-5f,"rotation affects owned geometry");
    auto badCamera=cam;badCamera.View[12]=1;
    check(!Billboard::Build(particles,badCamera,true,mesh)&&mesh.Vertices.empty()&&mesh.Indices.empty(),"invalid camera clears geometry");
    // Native draw-list fixtures: actual native ABI writes padded rows;
    // emulate that contract without executing the game in portable CI.
    {
        auto nativeBill=bill;auto &sp=nativeBill.Collections[0].Sprite;
        sp.Ordinary=true;sp.Material="particle/test";sp.Format=0x40205;
        sp.SortKnown=true;sp.Sort=true;sp.BoundsKnown=true;sp.Bounds={-1,-1,-5,1,1,3};
        check(Billboard::NativeListMode(sp,cam.Origin)==0,"native sorted/camera inside mode");
        check(Billboard::NativeListMode(sp,Point{2,0,0})==1,"native sorted/camera outside mode");
        sp.Sort=false;check(Billboard::NativeListMode(sp,cam.Origin)==2&&Billboard::NativeListMode(sp,Point{2,0,0})==3,"native unsorted modes");sp.Sort=true;
        using Row=Billboard::NativeDrawRow;
        Billboard::NativeListFunctions native;
        native.Kernels.fill(+[](void *out,const float *,const float *,const void *scale,const void *input){
            const auto *bytes=static_cast<const unsigned char*>(input);
            int count=0;std::uint64_t pos=0,stride=0;
            std::memcpy(&count,bytes+0x38,4);std::memcpy(&pos,bytes+0x2310,8);std::memcpy(&stride,bytes+0x2510,8);
            check(count==3&&pos&&stride==12&&static_cast<const unsigned char*>(scale)[12]==0,"private kernel input fields");
            auto *rows=static_cast<Row*>(out);
            rows[0]={0x40800000u,0,1,0x4b00007fu};rows[1]={0x41800000u,1,2,0x4b000080u};
            rows[2]={0x40800000u,2,3,0};rows[3]={0,3,1,0};
        });
        native.Less=+[](const void *a,const void *b){return static_cast<const Row*>(a)->Key<static_cast<const Row*>(b)->Key;};
        native.SortRows=+[](void *p,int count,Billboard::NativeListFunctions::Compare less){auto *r=static_cast<Row*>(p);std::sort(r,r+count,[&](const Row &a,const Row &b){return less(&a,&b);});};
        std::vector<Billboard::Particle> prepared,ordered;
        check(Billboard::Prepare(nativeBill,0,prepared)&&Billboard::PrepareNativeList(nativeBill,0,cam,native,prepared,ordered)&&
            ordered.size()==3&&ordered[0].Index==1&&ordered[0].Radius==2&&ordered[0].Color[3]==128,"native ordered radius and opacity");
        check(Billboard::Build(ordered,cam,false,mesh,true)&&mesh.Visible==2&&mesh.Vertices[0].Position[2]==-4,"native draw order preserved");
        Row invalid[3]={{0,0,1,0},{0,0,1,0},{0,2,1,0}};
        check(!Billboard::ApplyNativeDrawRows(prepared,invalid,3,false,ordered)&&ordered.empty(),"duplicate native row rejected");
        Billboard::MeshCache nativeCache;auto nativeLease=std::make_shared<const Frame>(nativeBill);
        auto n=nativeCache.Get(nativeLease,0,cam,0x40205,&native);
        check(n.Packed&&n.NativeList&&!n.MeshHit,"native mesh cache initial build");
        n=nativeCache.Get(nativeLease,0,cam,0x40205,&native);check(n.Packed&&n.NativeList&&n.MeshHit,"native mesh cache reuse");
        n=nativeCache.Get(nativeLease,0,cam,0x40205);check(n.Packed&&!n.NativeList&&!n.MeshHit,"kernel availability invalidates packed geometry");
        // A native no-cull list may contain a behind-camera particle: leave
        // clipping to the engine rather than silently applying another policy.
        prepared[2].Color[3]=64;check(Billboard::Build(prepared,cam,false,mesh,true)&&mesh.Visible==3,"native no-cull policy retained");
    }
    // Native rotation integration and independent fallback. Use a fake
    // bounded kernel here; the separate binary probe exercises the actual PE.
    {
        check(Billboard::ColorByte(2.5f/255.f)==2&&Billboard::ColorByte(3.5f/255.f)==4,"native tint nearest-even halfway rounding");
        Billboard::NativeRotationFunctions rotation;
        rotation.Routine=1;rotation.SinCos=+[](Address routine,float angle,float &s,float &c){
            check(routine==1&&std::abs(angle)<=Billboard::NativeRotationLimit,"bounded native rotation input");
            s=std::sin(angle);c=std::cos(angle);return true;};
        float s=0,c=0;bool used=false;
        check(Billboard::SpriteRotation(.5f,&rotation,s,c,used)&&used,"native bounded rotation");
        check(Billboard::SpriteRotation(2000.f,&rotation,s,c,used)&&!used,"large angles retain portable fallback");
        check(!Billboard::SpriteRotation(std::numeric_limits<float>::infinity(),&rotation,s,c,used),"nonfinite rotation rejected");
        Billboard::MeshCache mathCache;auto mathLease=std::make_shared<const Frame>(bill);
        auto result=mathCache.Get(mathLease,0,cam,0x40205,nullptr,&rotation);
        check(result.Packed&&result.NativeRotations==2&&!result.MeshHit,"native rotation geometry built");
        result=mathCache.Get(mathLease,0,cam,0x40205,nullptr,&rotation);
        check(result.Packed&&result.NativeRotations==2&&result.MeshHit,"native rotation geometry reused");
        result=mathCache.Get(mathLease,0,cam,0x40205);
        check(result.Packed&&!result.NativeRotations&&!result.MeshHit,"math availability invalidates packed geometry");
        rotation.SinCos=+[](Address,float,float &s,float &c){s=2;c=0;return true;};
        result=mathCache.Get(mathLease,0,cam,0x40205,nullptr,&rotation);
        check(!result.Packed,"invalid native rotation output rejected");
    }
    // Native operator eligibility is distinct from the independent mesh
    // format restriction. CPU alternate and shader CP orientation stay off.
    check(QueuedNativeSpriteOrientation(false,0)&&!QueuedNativeSpriteOrientation(false,1)&&
        QueuedNativeSpriteOrientation(true,0)&&QueuedNativeSpriteOrientation(true,1)&&
        QueuedNativeSpriteOrientation(true,3)&&!QueuedNativeSpriteOrientation(true,2),"native sprite branch eligibility");
    {auto nativeInputs=bill;auto &nc=nativeInputs.Collections[0];nc.HasTime=true;nc.Time=1.f;
     check(QueuedNativeSpriteInputs(nativeInputs,nc,false,false),"native no-sheet CPU attributes");
     check(!QueuedNativeTrailInputs(nativeInputs,nc,false),"trail requires previous position and length, not just sprite inputs");
     check(QueuedNativeRopeInputs(nativeInputs,nc),"CPU rope recorded position/radius/tint/alpha");
     auto fewer=nc;fewer.Active=1;check(!QueuedNativeRopeInputs(nativeInputs,fewer),"rope rejects fewer than two points");
     check(!QueuedNativeSpriteInputs(nativeInputs,nc,true,false)&&!QueuedNativeSpriteInputs(nativeInputs,nc,false,true),"native shader/sheet needs additional recorded attributes");
     nc.Time=std::numeric_limits<float>::quiet_NaN();check(!QueuedNativeSpriteInputs(nativeInputs,nc,false,false),"native invalid clock rejected");}
    // Memoization uses immutable lease identity, collection index and exact
    // renderer/sheet variant. Neither an invalid result nor a same-tick
    // replacement may authorize a different historical input.
    {
        auto f=bill;f.Collections[0].HasTime=true;f.Collections[0].Time=1.f;
        auto lease=std::make_shared<const Frame>(f);
        QueuedInputMemo memo;memo.Begin(lease);
        auto first=memo.Get(*lease,0,QueuedInputKind::CpuSprite);
        auto repeat=memo.Get(*lease,0,QueuedInputKind::CpuSprite);
        check(first.Valid&&!first.Hit&&repeat.Valid&&repeat.Hit,"queued recorded input cache reuses exact variant");
        auto shader=memo.Get(*lease,0,QueuedInputKind::ShaderSprite);
        check(!shader.Valid&&!shader.Hit,"shader variant does not inherit CPU eligibility");
        check(memo.Get(*lease,0,QueuedInputKind::ShaderSprite).Hit,"negative result cached");
        auto rope=memo.Get(*lease,0,QueuedInputKind::Rope);
        check(rope.Valid&&!rope.Hit,"rope variant independently validated");
        f.Collections[0].Time=std::numeric_limits<float>::quiet_NaN();
        auto replacement=std::make_shared<const Frame>(f);
        check(!memo.Get(*replacement,0,QueuedInputKind::CpuSprite).Valid,"foreign lease evaluated without stale authorization");
        memo.Begin(replacement);
        auto changed=memo.Get(*replacement,0,QueuedInputKind::CpuSprite);
        check(!changed.Valid&&!changed.Hit,"same tick replacement invalidates memo");
        std::weak_ptr<const Frame> weak=replacement;replacement.reset();
        check(weak.expired(),"queued input memo never owns historical frame");
    }
    // Owned native render node preserves aligned historical words, original
    // strides, active padding, and never copies a live native object.
    {
        Frame f;f.Complete=f.Appearance=true;f.Collections.resize(1);
        auto &c=f.Collections[0];c.Active=5;c.HasTime=c.HasStep=true;c.Time=2.f;c.Step=.015f;
        OwnedRenderShape shape;shape.MaxAllowed=16;shape.ScratchBytes=64;shape.ScratchOffset=16;shape.ZOffset=3.f;
        for(unsigned a=0;a<Layout::AttributeCount;++a){
            const auto width=4u*Components(a);const bool varying=(a%2)==0;
            if(varying)shape.Varying|=1u<<a;
            c.Mask|=1u<<a;auto &b=c.Attributes[a];b.Stride=varying?width:0;
            b.Start=static_cast<std::uint32_t>(f.Words.size());b.Count=(varying?2:1)*width;
            for(unsigned j=0;j<b.Count;++j)f.Words.push_back(a*100+j);
        }
        OwnedRenderProofCache proofs;
        std::array<char,128> name{};std::memcpy(name.data(),"test_effect",12);
        proofs.Begin(1);check(!proofs.Has(name),"new proof epoch empty");
        proofs.Remember(name,shape);check(proofs.Has(name)&&proofs.Matches(name,shape),"owned scalar proof stored");
        auto changed=shape;changed.Orientation=3;
        check(!proofs.Matches(name,changed),"different current orientation rejects proof");
        changed=shape;changed.Initializers[2]=1;
        check(!proofs.Matches(name,changed),"different current initializer shape rejects proof");
        auto other=name;other[0]='X';check(!proofs.Has(other),"different definition name rejects proof");
        proofs.Begin(1);check(proofs.Matches(name,shape),"same epoch retains cross-sample proof");
        proofs.Begin(2);check(!proofs.Has(name)&&proofs.Size()==0,"lifecycle change clears proof");
        for(unsigned i=0;i<600;++i){std::array<char,128> key{};std::snprintf(key.data(),key.size(),"effect_%u",i);proofs.Remember(key,shape);}
        check(proofs.Size()==512,"owned proof storage bounded");
        OwnedRenderNode node;
        check(node.Build(f,0,shape,0x12345678,0),"owned projection builds without native factory");
        check(node.Read<int>(Layout::Active)==5&&node.Read<int>(0x30)==2&&node.Read<float>(0x3c)==c.Step&&
              node.Read<Address>(Layout::Definition)==0x12345678&&node.Read<Address>(0x2788)==0,"owned native scalar fields");
        for(unsigned a=0;a<Layout::AttributeCount;++a){
            const auto p=node.Read<Address>(Layout::Xyz+a*8);const auto &b=c.Attributes[a];
            const auto *words=reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(p));
            check(!(p&15)&&node.Read<Address>(Layout::XyzStride+a*8)==b.Stride&&
                  std::equal(words,words+b.Count,f.Words.begin()+b.Start),"aligned exact native attribute lanes");
            if(b.Stride)check(words[b.Count]==0,"extra SIMD padding initialized");
        }
        auto direct=[](Address a,void *out,std::size_t n){std::memcpy(out,reinterpret_cast<const void*>(static_cast<std::uintptr_t>(a)),n);return true;};
        check(node.MatchesFactory(f,0,shape,node.Native(),direct),"owned projection equivalence fixture");
        auto bad=shape;bad.ScratchOffset=63;check(!node.Build(f,0,bad,0x12345678,0),"undersized scratch rejected");
        bad=shape;bad.Varying^=1;check(!node.Build(f,0,bad,0x12345678,0),"unexpected native layout rejected");
        node.Clear();check(!node.Read<Address>(Layout::Definition)&&!node.Read<Address>(Layout::Xyz),"private native bindings cleared");
    }
    // Exact queued staging descriptor and world-space packed vertex payload.
    Billboard::PackedMesh packedMesh;
    check(Billboard::Build(particles,cam,true,mesh)&&Billboard::PackWorld(mesh,cam,0x40205,packedMesh)&&
        packedMesh.Stride==24&&packedMesh.Vertices.size()==192&&packedMesh.Indices==mesh.Indices,"exact owned queued payload");
    check(packedMesh.Vertices[12]==0&&packedMesh.Vertices[13]==128&&packedMesh.Vertices[14]==255&&packedMesh.Vertices[15]==128,"native BGRA byte order");
    check(Billboard::PackWorld(mesh,cam,0x40005,packedMesh)&&packedMesh.Stride==32&&packedMesh.Vertices.size()==256&&
        std::all_of(packedMesh.Vertices.begin()+24,packedMesh.Vertices.begin()+32,[](auto b){return b==0;}),"native aligned stride and zero padding");
    check(!Billboard::PackWorld(mesh,cam,0x40007,packedMesh)&&packedMesh.Vertices.empty(),"unsupported extra stream rejected");
    Billboard::LockDescriptor descriptor{};
    auto field=[&](std::size_t off,const auto &v){std::memcpy(descriptor.data()+off,&v,sizeof(v));};
    constexpr Address vb=0x40000000,ib=0x41000000;
    for(unsigned off:{0u,0x10u,0x18u,0x48u})field(off,24u);
    field(0x58,vb);field(0x78,vb+12);field(0x88,vb+16);field(0xf0,ib);field(0x100,static_cast<unsigned char>(1));
    check(Billboard::ValidLockDescriptor(descriptor,vb,ib,8,12,24),"exact queued descriptor accepted");
    field(0x78,vb+16);check(!Billboard::ValidLockDescriptor(descriptor,vb,ib,8,12,24),"wrong color pointer rejected");
    field(0x78,vb+12);field(0x1c,24u);check(!Billboard::ValidLockDescriptor(descriptor,vb,ib,8,12,24),"extra texture stream rejected");
    field(0x1c,0u);field(0xf8,1u);check(!Billboard::ValidLockDescriptor(descriptor,vb,ib,8,12,24),"nonzero index offset rejected");
    field(0xf8,0u);check(!Billboard::ValidLockDescriptor(descriptor,vb,vb+16,8,12,24),"overlapping staging buffers rejected");
    // Immutable lease + exact camera/format identity. Reuse values during
    // camera motion, reuse packed bytes only when every geometry input agrees.
    Billboard::MeshCache meshCache;
    auto lease=std::make_shared<const Frame>(bill);
    auto cached=meshCache.Get(lease,0,cam,0x40205);
    check(cached.Packed&&!cached.DecodeHit&&!cached.MeshHit&&cached.Visible==2&&meshCache.Count()==1,"initial mesh cache miss");
    const auto savedBytes=cached.Packed->Vertices;
    cached=meshCache.Get(lease,0,cam,0x40205);
    check(cached.Packed&&cached.DecodeHit&&cached.MeshHit&&cached.Packed->Vertices==savedBytes,"stationary mesh cache hit");
    auto moved=cam;moved.Origin[0]=1;moved.View[3]=-1;
    cached=meshCache.Get(lease,0,moved,0x40205);
    check(cached.Packed&&cached.DecodeHit&&!cached.MeshHit,"camera movement invalidates only geometry");
    cached=meshCache.Get(lease,0,moved,0x40005);
    check(cached.Packed&&cached.DecodeHit&&!cached.MeshHit&&cached.Packed->Stride==32,"format change invalidates geometry");
    auto sameTickReplacement=std::make_shared<const Frame>(bill);
    cached=meshCache.Get(sameTickReplacement,0,moved,0x40005);
    check(cached.Packed&&!cached.DecodeHit&&!cached.MeshHit,"same tick new immutable lease invalidates decoded values");
    auto many=bill;many.Collections.resize(Billboard::MeshCache::MaxCachedCollections+1,bc);
    auto manyLease=std::make_shared<const Frame>(std::move(many));
    for(std::size_t i=0;i<manyLease->Collections.size();++i)
        check(meshCache.Get(manyLease,i,cam,0x40205).Packed!=nullptr,"transient fallback remains usable");
    check(meshCache.Count()==Billboard::MeshCache::MaxCachedCollections,"bounded collection count");
    cached=meshCache.Get(manyLease,manyLease->Collections.size()-1,cam,0x40205);
    check(cached.Packed&&!cached.DecodeHit&&!cached.MeshHit,"over-budget transient does not become a retained hit");
    auto malformedBillboard=bill;malformedBillboard.Collections[0].Attributes[Alpha2].Start=0xffffffffu;
    auto badLease=std::make_shared<const Frame>(std::move(malformedBillboard));
    cached=meshCache.Get(badLease,0,cam,0x40205);
    check(!cached.Packed&&!cached.DecodeHit,"malformed collection is rejected on first decode");
    cached=meshCache.Get(badLease,0,cam,0x40205);
    check(!cached.Packed&&cached.DecodeHit&&!cached.MeshHit,"malformed collection failure is memoized without stale mesh");
    std::weak_ptr<const Frame> weak=badLease;badLease.reset();
    check(weak.expired(),"mesh cache never owns historical frame");
    bc.Attributes[Alpha2].Start=0xffffffffu;
    check(!Billboard::Prepare(bill,0,particles)&&particles.empty(),"malformed attribute rejects entire collection");
    std::cout<<"Native particle snapshot tests passed\n";
}
