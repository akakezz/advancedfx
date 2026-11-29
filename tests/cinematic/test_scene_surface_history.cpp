#include "../../shared/SceneSurfaceHistory.h"
#include <cassert>
using namespace advancedfx::SceneSurfaces;
int main(){
    {Shadow s;s.Matrix[0]=1;s.Origin={1,2,3};s.Direction={0,0,-1};s.Height=20;s.FalloffOffset=4;s.FalloffAmount=.5f;
     ShadowProjectionWitness w;w.Matrix=s.Matrix;w.Origin=s.Origin;w.Direction=s.Direction;w.Height=s.Height;
     w.FalloffOffset=s.FalloffOffset;w.FalloffAmount=s.FalloffAmount;
     assert(w.Matches(s));auto stale=w;stale.Origin[0]+=1;assert(!stale.Matches(s)&&!(stale==w));
     stale=w;stale.Matrix[15]=2;assert(!stale.Matches(s));stale=w;stale.Height+=1;assert(!stale.Matches(s));}

    // The exact producer list filter preserves order and refuses invalid
    // or mixed-material buckets without publishing any partial output.
    {
        std::map<std::uint64_t,DisplacementNode> nodes{{10,{100,0,20}},{20,{200,10,30}},{30,{300,20,0}}};
        auto read=[&](std::uint64_t a,DisplacementNode &v){auto it=nodes.find(a);if(it==nodes.end())return false;v=it->second;return true;};
        bool mixed=false;auto material=[&](std::uint64_t a,std::uint64_t &m){m=mixed&&a==200?2:1;return true;};
        auto hide=[](std::uint64_t a){return a==200;};
        std::size_t visits=0,removed=0;std::vector<DisplacementNode> kept;
        assert(FilterDisplacementBucket(10,read,material,hide,visits,10,kept,removed)&&removed==1&&kept.size()==2&&kept[0].Decal==100&&kept[1].Decal==300);
        visits=0;assert(FilterDisplacementBucket(10,read,material,[](auto){return true;},visits,10,kept,removed)&&removed==3&&kept.empty());
        visits=0;mixed=true;assert(FilterDisplacementBucket(10,read,material,hide,visits,10,kept,removed)&&!removed&&kept.empty());
        visits=0;mixed=false;nodes[20].Next=10;assert(!FilterDisplacementBucket(10,read,material,hide,visits,10,kept,removed)&&!removed&&kept.empty());
        nodes[20].Next=30;visits=0;assert(!FilterDisplacementBucket(10,read,material,hide,visits,2,kept,removed)&&!removed&&kept.empty());
    }
    { Decal ordinary;ordinary.GeometryGroup=0;ordinary.Geometry=std::make_shared<const std::vector<DecalVertex>>(3);assert(ordinary.HasGeometry());
      Decal displacement=ordinary;displacement.Displacement=true;assert(!displacement.HasGeometry()&&!displacement.Same(ordinary));
      QueuedReplacementCoverage gates;assert(!gates.CanSubmit(true)&&gates.CanSubmit(false,true));gates.Observe(0,true);gates.Observe(1,true);assert(!gates.CanSubmit(true));gates.Observe(2,true);assert(gates.CanSubmit(true)&&!gates.CanSubmit(false)); }

    DecalCoverage coverage;coverage.Attached=2;coverage.OutsideWorld=3;coverage.Displacement=4;assert(coverage.Total()==9&&coverage.Describe().find("attached 2")!=std::string::npos);
    Frame f;f.Tick=1;f.World=1;f.DecalsReady=true;
    Decal d;d.Material="decals/test";d.Alpha=123;
    f.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{d});
    History h;assert(h.Append(f));auto bytes=h.Bytes;
    f.Tick=2;f.Decals=std::make_shared<const std::vector<Decal>>(*f.Decals);
    assert(h.Append(f));assert(h.Bytes==bytes+sizeof(Frame));assert(h.At(1)->Decals==h.At(2)->Decals);
    d.Alpha=0;assert(d.Same(f.Decals->front()));assert(!(d==f.Decals->front()));
    f.Tick=3;f.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{d});
    assert(h.Append(f));assert(h.Bytes>bytes+2*sizeof(Frame));assert(!h.At(4));
    History small(bytes+sizeof(Frame));f.Tick=1;assert(small.Append(f));f.Tick=2;assert(small.Append(f));f.Tick=3;assert(small.Append(f));assert(small.Frames.size()==2);assert(small.Evicted==1);assert(small.Bytes==bytes+sizeof(Frame));
    f.World=2;f.Tick=1;assert(h.Append(f));assert(h.Frames.size()==1);
    h.Clear();assert(!h.Bytes&&!h.At(1));
    f.Tick=10;assert(h.Append(f));f.Tick=13;assert(h.Append(f));f.Tick=17;assert(h.Append(f));
    assert(!h.At(11)&&h.ForPreview(11)->Tick==10&&h.ForPreview(12)->Tick==10);
    assert(!h.ForPreview(9)&&!h.ForPreview(16)&&!h.ForPreview(18)&&h.ForPreview(13)->Tick==13);
    assert(std::string(DecalReadLabel(DecalRead::Slot))=="slot identity mismatch");
    // Unavailable and oversized captures cannot destroy a valid history.
    const auto retainedBytes=h.Bytes, retainedFrames=h.Frames.size();
    Frame unavailable;unavailable.Tick=17;
    assert(!h.Append(unavailable)&&h.Bytes==retainedBytes&&h.Frames.size()==retainedFrames&&h.At(17));
    unavailable.World=2;assert(!h.Append(unavailable)&&h.At(17));
    unavailable.Tick=1;assert(!h.Append(unavailable)&&h.At(17));
    Frame oversize=f;oversize.Tick=3;oversize.World=99;
    Decal huge;huge.Material=std::string(4096,'x');
    oversize.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{huge});
    const auto smallBytes=small.Bytes,smallFrames=small.Frames.size();
    assert(!small.Append(oversize)&&small.Bytes==smallBytes&&small.Frames.size()==smallFrames&&small.At(3));
    History independent;
    Frame decals;decals.Tick=10;decals.World=7;decals.DecalsReady=true;
    decals.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{d});
    assert(independent.Append(decals));
    Frame shadows;shadows.Tick=11;shadows.World=7;shadows.ShadowsReady=true;
    shadows.Shadows=std::make_shared<const std::vector<Shadow>>();
    assert(independent.Append(shadows));
    auto both=independent.ResolvePreview(11);
    assert(both&&both.ShadowTick==11&&both.DecalTick==10&&both.Value.Decals->size()==1&&both.Value.Shadows->empty());
    decals.Tick=12;decals.Decals=std::make_shared<const std::vector<Decal>>();
    assert(independent.Append(decals));
    both=independent.ResolvePreview(12);
    assert(both.ShadowTick==11&&both.DecalTick==12&&both.Value.Decals->empty());
    decals.Tick=14;assert(independent.Append(decals));
    both=independent.ResolvePreview(14);
    assert(both&&both.ShadowTick==-1&&both.DecalTick==14&&!both.Value.ShadowsReady);
    assert(!independent.ResolvePreview(15)&&!independent.ResolvePreview(9));
    decals.World=8;decals.Tick=20;assert(independent.Append(decals));
    both=independent.ResolvePreview(20);assert(both&&both.ShadowTick==-1&&both.DecalTick==20);
    Decal fade;fade.Flags=0x100;fade.Alpha=200;
    assert(fade.Fading()&&fade.SetFade(2,10,10)&&fade.Visible());
    const auto beforeFade=fade;assert(fade.SetFade(2,10,11)&&fade.Visible()&&fade.ReplayAlpha()==100&&fade.Same(beforeFade)&&!(fade==beforeFade));
    assert(fade.SetFade(2,10,12)&&!fade.Visible()&&fade.Same(beforeFade)&&!(fade==beforeFade));
    assert(fade.SetFade(2,11,12)&&fade.Visible()&&!fade.Same(beforeFade));
    assert(!fade.SetFade(0,11,12)&&!fade.SetFade(-1,11,12)&&!fade.SetFade(NAN,11,12)&&!fade.SetFade(2,11,INFINITY));
    fade.Alpha=0;assert(!fade.Visible());
    coverage.FadeInvalid=1;assert(coverage.Total()==10&&coverage.Describe().find("invalid fade 1")!=std::string::npos);
    std::vector<DecalVertex> polygon(3);
    assert(ValidDecalGeometry(polygon));polygon[0][0]=0x7f800000;assert(!ValidDecalGeometry(polygon));polygon[0][0]=0;
    Decal a;a.GeometryGroup=0;a.Geometry=std::make_shared<const std::vector<DecalVertex>>(polygon);
    assert(a.HasGeometry());a.GeometryGroup=3;assert(!a.HasGeometry());a.GeometryGroup=DecalAnyWorldGroup;assert(a.HasGeometry()&&a.InWorldGroup(0)&&a.InWorldGroup(1)&&a.InWorldGroup(2)&&!a.InWorldGroup(3));a.GeometryGroup=0;assert(a.InWorldGroup(0)&&!a.InWorldGroup(1));
    Decal live=a;assert(!a.NeedsOpacityReplay(live));
    live.Alpha=20;assert(a.NeedsOpacityReplay(live));
    live.Surface=1;assert(!a.NeedsOpacityReplay(live));
    Decal invisible=a;invisible.Alpha=0;assert(!invisible.NeedsOpacityReplay(a));
    assert(ShouldSubmitDetached(false,true,false));
    assert(!ShouldSubmitDetached(true,true,false));
    assert(ShouldSubmitDetached(true,true,true)&&ShouldSubmitDetached(true,false,false));
    Frame geom;geom.Tick=1;geom.World=9;geom.DecalsReady=true;
    geom.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{a});
    History gh;assert(gh.Append(geom));const auto geoBytes=gh.Bytes;
    a.Alpha=100;geom.Tick=2;geom.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{a});
    assert(gh.Append(geom));const auto secondCost=gh.Bytes-geoBytes;
    assert(secondCost<geoBytes&&gh.At(1)->Decals->front().Geometry==gh.At(2)->Decals->front().Geometry);
    History ghSmall(geoBytes);geom.Tick=1;assert(ghSmall.Append(geom));geom.Tick=2;a.Alpha=101;
    geom.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{a});
    assert(ghSmall.Append(geom)&&ghSmall.Frames.size()==1&&ghSmall.Bytes==geoBytes);
    gh.Clear();assert(!gh.Bytes);
    // Exact ordinary-world receiver list: two linked 128-byte chunks.
    // The synthetic reader refuses all reads outside the fixture.
    std::vector<unsigned char> mem(4096);
    auto put=[&](std::uint64_t addr,const auto &value){assert(addr+sizeof(value)<=mem.size());std::memcpy(mem.data()+addr,&value,sizeof(value));};
    const std::uint64_t list=0x100,pool=0x500,buckets=0x400,head=0x450,receivers=0x10000;
    put(list+0x18,pool);put(list+0x20,std::int32_t(2));put(list+0x28,std::int32_t(2));
    put(list+0x78,buckets);put(list+0x80,std::int32_t(1));put(list+0x88,std::int32_t(1));
    put(buckets,head);put(head,std::uint16_t(0));
    put(pool,std::uint16_t(1));put(pool+2,std::uint16_t(2));put(pool+8,receivers+64);put(pool+16,receivers+128);
    put(pool+128,std::uint16_t(0xffff));put(pool+130,std::uint16_t(1));put(pool+136,receivers+256);
    auto read=[&](std::uint64_t addr,void *out,std::size_t n){if(addr>mem.size()||n>mem.size()-addr)return false;std::memcpy(out,mem.data()+addr,n);return true;};
    std::set<std::uint32_t> wanted{1,3,4},visible;
    assert(ResolveWorldReceivers(list,0,receivers,8,wanted,visible,read)&&(visible==std::set<std::uint32_t>{1,4}));
    put(pool+128,std::uint16_t(0));assert(!ResolveWorldReceivers(list,0,receivers,8,wanted,visible,read)&&visible.empty());
    put(pool+128,std::uint16_t(0xffff));put(pool+130,std::uint16_t(16));assert(!ResolveWorldReceivers(list,0,receivers,8,wanted,visible,read));
    put(pool+130,std::uint16_t(1));put(pool+136,receivers+257);assert(!ResolveWorldReceivers(list,0,receivers,8,wanted,visible,read));
    put(pool+136,receivers+256);put(head,std::uint16_t(2));assert(!ResolveWorldReceivers(list,0,receivers,8,wanted,visible,read));
    put(head,std::uint16_t(0));put(list+0x88,std::int32_t(0));assert(ResolveWorldReceivers(list,0,receivers,8,wanted,visible,read)&&visible.empty());
    assert(!ResolveWorldReceivers(list,3,receivers,8,wanted,visible,read));
    // Unsupported slot identities are independent of the supported decal
    // payload, retained across a same-tick partial shadow update, and owned
    // under the history budget just like other shared immutable vectors.
    History uncertain;
    Frame unknown;unknown.Tick=50;unknown.World=17;unknown.DecalsReady=true;
    unknown.Decals=std::make_shared<const std::vector<Decal>>();
    unknown.UncertainDecalSlots=std::make_shared<const std::vector<std::uint16_t>>(std::vector<std::uint16_t>{2,9});
    assert(uncertain.Append(unknown)&&uncertain.At(50)->DecalSlotUncertain(2)&&!uncertain.At(50)->DecalSlotUncertain(3));
    const auto unknownCost=uncertain.Bytes;
    unknown.Tick=51;unknown.UncertainDecalSlots=std::make_shared<const std::vector<std::uint16_t>>(*unknown.UncertainDecalSlots);
    assert(uncertain.Append(unknown)&&uncertain.Bytes==unknownCost+sizeof(Frame));
    assert(uncertain.At(50)->UncertainDecalSlots==uncertain.At(51)->UncertainDecalSlots);
    Frame partial;partial.Tick=51;partial.World=17;partial.ShadowsReady=true;partial.Shadows=std::make_shared<const std::vector<Shadow>>();
    assert(uncertain.Append(partial)&&uncertain.ResolvePreview(51).Value.DecalSlotUncertain(9));
    auto corrupt=unknown;corrupt.Tick=52;corrupt.UncertainDecalSlots=std::make_shared<const std::vector<std::uint16_t>>(std::vector<std::uint16_t>{9,2});
    const auto kept=uncertain.Bytes;assert(!uncertain.Append(corrupt)&&uncertain.Bytes==kept&&uncertain.At(51)->DecalSlotUncertain(9));
    unknown.Tick=52;unknown.UncertainDecalSlots.reset();assert(uncertain.Append(unknown)&&!uncertain.ResolvePreview(52).Value.DecalSlotUncertain(9));
    uncertain.Clear();assert(!uncertain.Bytes);
    // Queued native pointer list compaction must not change the prefix of
    // earlier categories, nor leave a material marker without a record.
    constexpr std::uint64_t mark=0xffffffffu,A=0x10000,B=0x20000,C=0x30000,D=0x40000;
    std::vector<std::uint64_t> filtered;std::size_t removed=0;
    auto hideA=[](std::uint64_t p){return p==A;};
    assert(FilterQueuedDecalTail({A,B,A,C},false,hideA,filtered,removed)&&removed==2&&(filtered==std::vector<std::uint64_t>{B,C}));
    assert(FilterQueuedDecalTail({0,mark,A,mark,B,C,0,mark,A,0,mark,D},true,hideA,filtered,removed)&&removed==2&&
           (filtered==std::vector<std::uint64_t>{0,mark,B,C,0,mark,D}));
    assert(FilterQueuedDecalTail({0,mark,A},true,hideA,filtered,removed)&&removed==1&&filtered.empty());
    assert(FilterQueuedDecalTail({0,0,mark,B,0},true,hideA,filtered,removed)&&removed==0&&(filtered==std::vector<std::uint64_t>{0,0,mark,B,0}));
    assert(!FilterQueuedDecalTail({0,mark,A,mark},true,hideA,filtered,removed)&&filtered.empty()&&!removed);
    assert(!FilterQueuedDecalTail({0,mark,0,mark,B},true,hideA,filtered,removed));
    assert(!FilterQueuedDecalTail({mark,B},true,hideA,filtered,removed));
    assert(!FilterQueuedDecalTail({0,B},true,hideA,filtered,removed));
    assert(!FilterQueuedDecalTail({A,0},false,hideA,filtered,removed));
    assert(CanPlanDetached(true,4,false,false));
    assert(!CanPlanDetached(false,4,false,false));
    assert(CanPlanDetached(false,4|16,false,false));
    assert(!CanPlanDetached(false,4|16,false,true));
    assert(CanPlanDetached(false,4|8|16,true,false));
    assert(!CanPlanDetached(false,4|8|16,true,false,true));
    assert(!CanPlanDetached(false,8,true,false));
    assert(CanPlanDetached(true,8,true,false,true));
    assert(CanPlanDetached(true,8,true,false));
    QueuedReplacementCoverage gather;
    gather.Observe(0,true);gather.Observe(1,true);
    assert(!gather.CanSubmit(true));gather.Observe(2,true);
    assert(gather.CanSubmit(true)&&!gather.CanSubmit(false));
    QueuedReplacementCoverage failedGather;
    failedGather.Observe(0,true);failedGather.Observe(1,false);failedGather.Observe(2,true);
    assert(!failedGather.CanSubmit(true));
    QueuedReplacementCoverage reordered;
    reordered.Observe(1,true);reordered.Observe(0,true);reordered.Observe(1,true);reordered.Observe(2,true);
    assert(!reordered.CanSubmit(true));
    assert(!CanPlanDetached(true,8,true,true));
    assert(!CanPlanDetached(true,4,true,false));
    Shadow sh;assert(!sh.Valid());sh.Size={32,32};sh.Height=100;assert(sh.SetLeaves({1,2})&&sh.Valid());
    sh.Texture=ShadowTexture::Simple;sh.UV={.25f,.25f,.5f,.5f};
    assert(sh.HasSimpleTexture()&&sh.ReplayTextureRect()==sh.UV);
    auto other=sh;other.Texture=ShadowTexture::Other;
    const std::array<float,4> full{0,0,1,1};
    assert(!(other==sh)&&!other.HasSimpleTexture()&&other.ReplayTextureRect()==full);
    auto atlas=sh;atlas.Texture=ShadowTexture::Atlas;
    // Atlas pixel history is optional, lossless and independently budgeted.
    std::vector<std::uint32_t> pixels(ShadowAtlasImage::Pixels,0xffaabbccu);
    pixels[0]=0x11223344u;pixels[1]=0x55667788u;pixels[100]=0x00abcdefu;
    ShadowAtlasImage encoded;assert(ShadowAtlasImage::Encode(pixels,ShadowAtlasImage::Format::Argb,encoded)&&encoded.Valid());
    std::vector<std::uint32_t> decoded;assert(encoded.Decode(decoded)&&decoded==pixels);
    auto corruptAtlas=encoded;corruptAtlas.Words.back()=0; // color words may be zero
    corruptAtlas.Words[0]=0;assert(!corruptAtlas.Valid()&&!corruptAtlas.Decode(decoded)&&decoded==pixels);
    auto tooLarge=pixels;for(std::size_t i=0;i<tooLarge.size();++i)tooLarge[i]=std::uint32_t(i);
    assert(!ShadowAtlasImage::Encode(tooLarge,ShadowAtlasImage::Format::Argb,encoded)&&encoded.Valid());
    auto image=std::make_shared<const ShadowAtlasImage>(encoded);
    Frame atlasFrame;atlasFrame.Tick=10;atlasFrame.World=99;atlasFrame.ShadowsReady=true;
    atlasFrame.Shadows=std::make_shared<const std::vector<Shadow>>(std::vector<Shadow>{atlas});atlasFrame.Atlas=image;
    History atlasHistory(64*1024,image->Bytes());
    assert(atlasHistory.Append(atlasFrame)&&atlasHistory.AtlasBytes==image->Bytes());
    atlasFrame.Tick=11;atlasFrame.Atlas=std::make_shared<const ShadowAtlasImage>(encoded);
    assert(atlasHistory.Append(atlasFrame)&&atlasHistory.Frames.front().Atlas==atlasHistory.Frames.back().Atlas);
    pixels[0]++;ShadowAtlasImage newer;assert(ShadowAtlasImage::Encode(pixels,ShadowAtlasImage::Format::Argb,newer));
    atlasFrame.Tick=12;atlasFrame.Atlas=std::make_shared<const ShadowAtlasImage>(newer);
    assert(atlasHistory.Append(atlasFrame)&&atlasHistory.Frames.size()==3&&!atlasHistory.Frames.front().Atlas);
    assert(atlasHistory.ResolvePreview(12).Value.Atlas&&atlasHistory.ResolvePreview(10).Value.ShadowsReady);
    atlasFrame.Tick=13;atlasFrame.Atlas.reset();assert(atlasHistory.Append(atlasFrame)&&!atlasHistory.ResolvePreview(13).Value.Atlas);
    atlasHistory.Clear();assert(atlasHistory.AtlasBytes==0&&atlasHistory.Bytes==0);

    assert(atlas.HasAtlasRect()&&!atlas.HasSimpleTexture()&&!(atlas==sh)&&atlas.ReplayTextureRect()==full);
    auto moved=atlas;moved.UV[0]=0;assert(!(moved==atlas));
    moved=atlas;moved.UV[2]=NAN;assert(!moved.HasAtlasRect()&&moved.ReplayTextureRect()==full);
    other=sh;other.UV[2]=NAN;assert(!other.HasSimpleTexture()&&other.ReplayTextureRect()==full);
    other=sh;other.UV[2]=1;assert(!other.HasSimpleTexture());
    std::array<float,12> normals{1,0,0,0,1,0,0,0,1,-1,0,0};
    std::array<float,4> distances{3,5,8,13};
    auto clipped=sh;assert(clipped.SetClipPlanes(4,normals,distances)&&clipped.Valid()&&clipped.ClipCount==4&&!(clipped==sh));
    assert(clipped.ClipPlanes[2][2]==1&&clipped.ClipPlanes[3][3]==13);
    auto exactClip=clipped;assert(exactClip==clipped);
    assert(!exactClip.SetClipPlanes(5,normals,distances)&&!exactClip.ClipKnown&&exactClip.ClipCount==0);
    distances[0]=NAN;assert(!exactClip.SetClipPlanes(1,normals,distances));
    assert(exactClip.SetClipPlanes(0,normals,distances)&&exactClip.ClipKnown&&exactClip.ClipCount==0&&exactClip.Valid());
    distances[0]=3;normals[0]=0;assert(!exactClip.SetClipPlanes(1,normals,distances));
    exactClip.ClipKnown=true;exactClip.ClipCount=5;assert(!exactClip.Valid());
    History merge;
    Frame first;first.Tick=40;first.World=12;first.ShadowsReady=true;first.ShadowsUnobserved=2;
    first.Shadows=std::make_shared<const std::vector<Shadow>>(std::vector<Shadow>{sh});
    assert(merge.Append(first));
    Frame second;second.Tick=40;second.World=12;second.DecalsReady=true;second.DecalStatus=DecalRead::Ready;
    second.Decals=std::make_shared<const std::vector<Decal>>(std::vector<Decal>{d});
    assert(merge.Append(second)&&merge.Frames.size()==1);
    auto exact=merge.ResolvePreview(40);
    assert(exact.ShadowTick==40&&exact.DecalTick==40&&exact.Value.Shadows==first.Shadows&&exact.Value.ShadowsUnobserved==2);
    first.Shadows=std::make_shared<const std::vector<Shadow>>();first.ShadowsUnobserved=0;
    assert(merge.Append(first)&&merge.At(40)->Shadows->empty()&&merge.At(40)->Decals==second.Decals);
    const auto mergedBytes=merge.Bytes;
    Frame invalidPayload=first;invalidPayload.Shadows.reset();
    assert(!merge.Append(invalidPayload)&&merge.Bytes==mergedBytes);
    second.World=13;assert(merge.Append(second)&&!merge.At(40)->ShadowsReady);
    History constrained(mergedBytes-1);
    assert(constrained.Append(second));first.World=13;const auto before=constrained.Bytes;
    assert(!constrained.Append(first)&&constrained.Bytes==before&&constrained.At(40)->DecalsReady&&!constrained.At(40)->ShadowsReady);
    // Different projections share equal immutable BSP leaf lists without
    // reducing coverage. The history charges each nested vector once.
    Shadow stable=sh;
    auto sameLeaves=sh.Leaves;
    assert(stable.SetLeaves({1,2},sameLeaves)&&stable.Leaves==sameLeaves);
    assert(stable.SetLeaves({2,1},sameLeaves)&&stable.Leaves!=sameLeaves);
    assert(stable.SetLeaves({1,2},sameLeaves)&&stable.Leaves==sameLeaves);
    stable.Origin[0]=1;
    Frame shadowFrame;shadowFrame.Tick=1;shadowFrame.World=22;shadowFrame.ShadowsReady=true;
    shadowFrame.Shadows=std::make_shared<const std::vector<Shadow>>(std::vector<Shadow>{sh,stable});
    History sharedLeaves;
    assert(sharedLeaves.Append(shadowFrame));
    const auto leafCost=sizeof(std::vector<int>)+sameLeaves->capacity()*sizeof(int);
    const auto vectorCost=sizeof(std::vector<Shadow>)+shadowFrame.Shadows->capacity()*sizeof(Shadow);
    const auto fullCost=sizeof(Frame)+vectorCost+leafCost;
    assert(sharedLeaves.Bytes==fullCost);
    stable.Origin[0]=2;shadowFrame.Tick=2;
    shadowFrame.Shadows=std::make_shared<const std::vector<Shadow>>(std::vector<Shadow>{sh,stable});
    assert(sharedLeaves.Append(shadowFrame)&&sharedLeaves.Bytes==fullCost+sizeof(Frame)+vectorCost);
    History oneFrame(fullCost);shadowFrame.Tick=1;assert(oneFrame.Append(shadowFrame));
    stable.Origin[0]=3;shadowFrame.Tick=2;
    shadowFrame.Shadows=std::make_shared<const std::vector<Shadow>>(std::vector<Shadow>{sh,stable});
    assert(oneFrame.Append(shadowFrame)&&oneFrame.Frames.size()==1&&oneFrame.Bytes==fullCost);
    sharedLeaves.Clear();assert(!sharedLeaves.Bytes);
    assert(!sh.SetLeaves({1,2,-1})&&!sh.Valid());
    assert(stable.Valid()&&stable.Leaves==sameLeaves);
}
