#pragma once
// TF2 engine timing/mixer verification for mirv_timescale (see doc/CINEMATIC_TIMESCALE.md).
//
// The preferred resolver discovers the native code paths from instruction
// signatures, then derives and cross-checks the referenced globals and vtables.
// Only relocatable address operands and local branch displacements are masked;
// all remaining bytes must match, and every signature must be unique. The
// resolved windows are snapshotted and checked again before patching.
//
// Exact-build tables remain as a conservative fallback for historical layouts.
// Unknown or ambiguous layouts are refused without changing engine memory.
//
// This header is deliberately free of Windows types so the discovery and
// verification logic can be unit-tested against copies of engine.dll on any host.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace advancedfx { namespace CinematicTimeBuilds {

// A 32-bit absolute address inside a window (x86 only). The expected value is
// loadBase + target, so the check survives ASLR / a non-preferred load address.
struct Reloc { std::uint8_t offset; std::uint32_t target; };
struct Window {
    std::uint32_t rva; std::uint8_t size; const unsigned char *bytes;
    const Reloc *relocs; std::uint8_t relocCount;
};
struct Build {
    const char *name; bool is64; std::uint32_t timestamp; std::uint32_t imageSize;
    // Patched sites. fixedBranch is "0f 85 <rel32>", mixBranch is "75 <rel8>".
    // Enabled = displacement 0 (fall through into the native Replay scale path).
    std::uint32_t fixedBranch, fixedStock, mixBranch, mixStock;
    const Window *windows; std::size_t windowCount;          // timing, mixer, getters
    const Window *audioWindows; std::size_t audioWindowCount; // audio clock setter/getter
    // Ordinary demo player identification.
    std::uint32_t playerGlobal, demoVtable, scaleSlot, scaleGetter, playingOffset;
    // Movie flag, host_framerate ConVar pointer and its float offset.
    std::uint32_t movieGlobal, parentGlobal, parentFloat;
    // Audio system: global cell holding the object, its vtable, slots and functions.
    std::uint32_t audioCell, audioVtable, audioSetSlot, audioGetSlot, audioSetter, audioGetter;
    std::uint32_t audioCallReturn;                           // return address of the host timing call
};

namespace detail {
const unsigned char kX64_2026_11_w0_b[]={0x48,0x8b,0x0d,0x6f,0x46,0x5b,0x00,0xf3,0x0f,0x10,0x49,0x54,0xf3,0x0f,0x10,0x05,0x56,0xc6,0x1b,0x00,0x0f,0x2f,0xc8,0x76,0x07,0xf3,0x0f,0x5e};
const unsigned char kX64_2026_11_w1_b[]={0x48,0x8b,0x01,0xff,0x50,0x30,0x84,0xc0,0x0f,0x84,0x20,0x01,0x00,0x00,0x48,0x8b,0x0d,0xf2,0x2b,0x38,0x00,0x48,0x3b,0x0d,0xf3,0xbe,0x2d,0x00};
const unsigned char kX64_2026_11_w2_b[]={0x48,0x8b,0x01,0xff,0x50,0x60,0xf3,0x0f,0x10,0x0d,0xfb,0x4e,0x5b,0x00,0xf3,0x0f,0x59};
const unsigned char kX64_2026_11_w3_b[]={0x48,0x8b,0x11,0xf3,0x0f,0x10,0x3d,0xbd,0xdc,0x31,0x00,0xff,0x52,0x30,0x84,0xc0,0x74,0x19,0x48,0x8b,0x0d,0x7b,0x42,0x4e,0x00,0x48,0x3b,0x0d,0x7c,0xd5,0x43,0x00};
const unsigned char kX64_2026_11_w4_b[]={0x48,0x8b,0x01,0xff,0x50,0x60,0x0f,0x28,0xf8};
const unsigned char kX64_2026_11_w5_b[]={0xf3,0x0f,0x10,0xb3,0xbc,0x00,0x00,0x00,0x0f,0x28,0xc6,0xf3,0x0f,0x59,0xc7,0xf3,0x0f,0x11,0x83,0xbc,0x00,0x00,0x00};
const unsigned char kX64_2026_11_w6_b[]={0xf3,0x0f,0x11,0xb3,0xbc,0x00,0x00,0x00};
const unsigned char kX64_2026_11_w7_b[]={0xf3,0x0f,0x10,0x81,0xb8,0x05,0x00,0x00,0xc3};
const unsigned char kX64_2026_11_w8_b[]={0x0f,0xb6,0x81,0xb0,0x05,0x00,0x00,0xc3};
const unsigned char kX64_2026_11_w9_b[]={0x48,0x8b,0x0d,0x72,0xfb,0x2b,0x00,0xf3,0x0f,0x58,0xd0,0xf3,0x0f,0x58,0xc8,0xf3,0x0f,0x11,0x15,0x7e,0x4d,0x5b,0x00,0xf3,0x0f,0x11,0x0d,0x7a,0x4d,0x5b,0x00,0x48,0x85,0xc9,0x74,0x09,0x48,0x8b,0x01,0x0f,0x28,0xcf,0xff,0x50,0x38};
const Window kX64_2026_11_w[]={
    {0x1a22d2,28,kX64_2026_11_w0_b,nullptr,0},
    {0x1a2301,28,kX64_2026_11_w1_b,nullptr,0},
    {0x1a2323,17,kX64_2026_11_w2_b,nullptr,0},
    {0x40c74,32,kX64_2026_11_w3_b,nullptr,0},
    {0x40c96,9,kX64_2026_11_w4_b,nullptr,0},
    {0x40e07,23,kX64_2026_11_w5_b,nullptr,0},
    {0x40f19,8,kX64_2026_11_w6_b,nullptr,0},
    {0x73450,9,kX64_2026_11_w7_b,nullptr,0},
    {0x73f40,8,kX64_2026_11_w8_b,nullptr,0},
    {0x1a2497,45,kX64_2026_11_w9_b,nullptr,0},
};
const unsigned char kX64_2026_11_a0_b[]={0x40,0x53,0x48,0x83,0xec,0x40,0x80,0x3d,0x83,0x9b,0x45,0x00,0x00,0x48,0x8b,0xd9};
const unsigned char kX64_2026_11_a1_b[]={0xf3,0x0f,0x11,0x7b,0x08};
const unsigned char kX64_2026_11_a2_b[]={0xf3,0x0f,0x10,0x41,0x08,0xc3};
const Window kX64_2026_11_a[]={
    {0x18f10,16,kX64_2026_11_a0_b,nullptr,0},
    {0x18f50,5,kX64_2026_11_a1_b,nullptr,0},
    {0x18f70,6,kX64_2026_11_a2_b,nullptr,0},
};
const Build kX64_2026_11={
    "TF2 x64 (Nov 2026 update)",true,0x6b0495b3,0x822000,
    0x1a231d,0x10c,0x40c94,0x9,
    kX64_2026_11_w,sizeof(kX64_2026_11_w)/sizeof(kX64_2026_11_w[0]),kX64_2026_11_a,sizeof(kX64_2026_11_a)/sizeof(kX64_2026_11_a[0]),
    0x524f08,0x36a7a8,0x60,0x73450,0x5b0,
    0x472aa0,0x756948,0x54,
    0x462010,0x35f030,0x38,0x30,0x18f10,0x18f70,0x1a24c4
};
const unsigned char kX86_2026_11_w0_b[]={0x8b,0x0d,0xcc,0x88,0x63,0x10,0xf3,0x0f,0x10,0x49,0x2c,0xf3,0x0f,0x10,0x05,0xb0,0x9c,0x2e,0x10,0x0f,0x2f,0xc8,0x76,0x07,0xf3,0x0f,0x5e};
const Reloc kX86_2026_11_w0_r[]={{2,0x6388cc},{15,0x2e9cb0}};
const unsigned char kX86_2026_11_w1_b[]={0x8b,0x01,0x8b,0x40,0x18,0xff,0xd0,0x84,0xc0,0x0f,0x84,0x6e,0x01,0x00,0x00,0x8b,0x0d,0xd4,0x82,0x46,0x10,0x3b,0x0d,0xf4,0xf8,0x3c,0x10};
const Reloc kX86_2026_11_w1_r[]={{17,0x4682d4},{23,0x3cf8f4}};
const unsigned char kX86_2026_11_w2_b[]={0x8b,0x01,0x8b,0x40,0x30,0xff,0xd0,0xd8,0x0d,0x54,0x8f,0x63,0x10};
const Reloc kX86_2026_11_w2_r[]={{9,0x638f54}};
const unsigned char kX86_2026_11_w3_b[]={0x8b,0x0d,0xd4,0x82,0x46,0x10,0xf3,0x0f,0x10,0x05,0xb0,0x9c,0x2e,0x10,0xf3,0x0f,0x11,0x45,0xf4,0x8b,0x11,0x8b,0x52,0x18,0xff,0xd2,0x84,0xc0,0x74,0x22,0x8b,0x0d,0xd4,0x82,0x46,0x10,0x3b,0x0d,0xf4,0xf8,0x3c,0x10};
const Reloc kX86_2026_11_w3_r[]={{2,0x4682d4},{10,0x2e9cb0},{32,0x4682d4},{38,0x3cf8f4}};
const unsigned char kX86_2026_11_w4_b[]={0x8b,0x01,0x8b,0x40,0x30,0xff,0xd0,0xd9,0x5d,0xec,0xf3,0x0f,0x10,0x45,0xec,0xf3,0x0f,0x11,0x45,0xf4};
const unsigned char kX86_2026_11_w5_b[]={0xf3,0x0f,0x10,0x86,0xb4,0x00,0x00,0x00,0xf3,0x0f,0x11,0x45,0xd8,0xf3,0x0f,0x59,0x45,0xf4,0xf3,0x0f,0x11,0x86,0xb4,0x00,0x00,0x00};
const unsigned char kX86_2026_11_w6_b[]={0xf3,0x0f,0x10,0x45,0xd8,0xf3,0x0f,0x11,0x86,0xb4,0x00,0x00,0x00};
const unsigned char kX86_2026_11_w7_b[]={0xd9,0x81,0x98,0x05,0x00,0x00,0xc3};
const unsigned char kX86_2026_11_w8_b[]={0x8a,0x81,0x90,0x05,0x00,0x00,0xc3};
const unsigned char kX86_2026_11_w9_b[]={0x8b,0x0d,0x10,0xb0,0x3b,0x10,0xdc,0xe9,0xd8,0xc1,0xd9,0x15,0x54,0x8f,0x63,0x10,0xd9,0x05,0x58,0x8f,0x63,0x10,0xde,0xc2,0xd9,0xc9,0xd9,0x1d,0x58,0x8f,0x63,0x10,0x85,0xc9,0x0f,0x84,0x87,0x00,0x00,0x00,0x8b,0x01,0x83,0xec,0x08,0xd9,0x5c,0x24,0x04,0xd9,0x45,0x08,0xd9,0x1c,0x24,0xff,0x50,0x1c};
const Reloc kX86_2026_11_w9_r[]={{2,0x3bb010},{12,0x638f54},{18,0x638f58},{28,0x638f58}};
const Window kX86_2026_11_w[]={
    {0x181579,27,kX86_2026_11_w0_b,kX86_2026_11_w0_r,2},
    {0x1815a6,27,kX86_2026_11_w1_b,kX86_2026_11_w1_r,2},
    {0x1815c7,13,kX86_2026_11_w2_b,kX86_2026_11_w2_r,1},
    {0x66958,42,kX86_2026_11_w3_b,kX86_2026_11_w3_r,4},
    {0x66984,20,kX86_2026_11_w4_b,nullptr,0},
    {0x66ad5,26,kX86_2026_11_w5_b,nullptr,0},
    {0x66b13,13,kX86_2026_11_w6_b,nullptr,0},
    {0x8ec80,7,kX86_2026_11_w7_b,nullptr,0},
    {0x8f720,7,kX86_2026_11_w8_b,nullptr,0},
    {0x1816cd,58,kX86_2026_11_w9_b,kX86_2026_11_w9_r,4},
};
const unsigned char kX86_2026_11_a0_b[]={0x55,0x8b,0xec,0x80,0x3d,0xb8,0x75,0x3c,0x10,0x00,0x56,0x8b,0xf1,0x75,0x18};
const Reloc kX86_2026_11_a0_r[]={{5,0x3c75b8}};
const unsigned char kX86_2026_11_a1_b[]={0xf3,0x0f,0x10,0x45,0x0c,0xf3,0x0f,0x11,0x46,0x04};
const unsigned char kX86_2026_11_a2_b[]={0xd9,0x41,0x04,0xc3};
const Window kX86_2026_11_a[]={
    {0x47a90,15,kX86_2026_11_a0_b,kX86_2026_11_a0_r,1},
    {0x47ab7,10,kX86_2026_11_a1_b,nullptr,0},
    {0x47ad0,4,kX86_2026_11_a2_b,nullptr,0},
};
const Build kX86_2026_11={
    "TF2 x86 (Nov 2026 update)",false,0x6b0495b6,0x6d2000,
    0x1815c1,0x15c,0x66982,0x14,
    kX86_2026_11_w,sizeof(kX86_2026_11_w)/sizeof(kX86_2026_11_w[0]),kX86_2026_11_a,sizeof(kX86_2026_11_a)/sizeof(kX86_2026_11_a[0]),
    0x4682d4,0x2f36bc,0x30,0x8ec80,0x590,
    0x3c75b8,0x6388cc,0x2c,
    0x3bb010,0x2ea1ac,0x1c,0x18,0x47a90,0x47ad0,0x181707
};
const unsigned char kX64_2026_06_w0_b[]={0xf3,0x0f,0x10,0x49,0x54,0xf3,0x0f,0x10,0x05,0x76,0xcf,0x1b,0x00,0x0f,0x2f,0xc8,0x76,0x07,0xf3,0x0f,0x5e};
const unsigned char kX64_2026_06_w1_b[]={0x48,0x8b,0x01,0xff,0x50,0x30,0x84,0xc0,0x0f,0x84,0x20,0x01,0x00,0x00,0x48,0x8b,0x0d,0x92,0x34,0x38,0x00,0x48,0x3b,0x0d,0x13,0xc8,0x2d,0x00};
const unsigned char kX64_2026_06_w2_b[]={0x48,0x8b,0x01,0xff,0x50,0x60,0xf3,0x0f,0x10,0x0d,0x9b,0x57,0x5b,0x00,0xf3,0x0f,0x59};
const unsigned char kX64_2026_06_w3_b[]={0x48,0x8b,0x11,0xf3,0x0f,0x10,0x3d,0x2d,0xdd,0x31,0x00,0xff,0x52,0x30,0x84,0xc0,0x74,0x19,0x48,0x8b,0x0d,0x6b,0x42,0x4e,0x00,0x48,0x3b,0x0d,0xec,0xd5,0x43,0x00};
const unsigned char kX64_2026_06_w4_b[]={0x48,0x8b,0x01,0xff,0x50,0x60,0x0f,0x28,0xf8};
const unsigned char kX64_2026_06_w5_b[]={0xf3,0x0f,0x10,0xb3,0xbc,0x00,0x00,0x00,0x0f,0x28,0xc6,0xf3,0x0f,0x59,0xc7,0xf3,0x0f,0x11,0x83,0xbc,0x00,0x00,0x00};
const unsigned char kX64_2026_06_w6_b[]={0xf3,0x0f,0x11,0xb3,0xbc,0x00,0x00,0x00};
const unsigned char kX64_2026_06_w7_b[]={0xf3,0x0f,0x10,0x81,0xb8,0x05,0x00,0x00,0xc3};
const unsigned char kX64_2026_06_w8_b[]={0x0f,0xb6,0x81,0xb0,0x05,0x00,0x00,0xc3};
const unsigned char kX64_2026_06_w9_b[]={0x48,0x8b,0x01,0x0f,0x28,0xcf,0xff,0x50,0x38};
const Window kX64_2026_06_w[]={
    {0x1a19b9,21,kX64_2026_06_w0_b,nullptr,0},
    {0x1a19e1,28,kX64_2026_06_w1_b,nullptr,0},
    {0x1a1a03,17,kX64_2026_06_w2_b,nullptr,0},
    {0x40c04,32,kX64_2026_06_w3_b,nullptr,0},
    {0x40c26,9,kX64_2026_06_w4_b,nullptr,0},
    {0x40d97,23,kX64_2026_06_w5_b,nullptr,0},
    {0x40ea9,8,kX64_2026_06_w6_b,nullptr,0},
    {0x73240,9,kX64_2026_06_w7_b,nullptr,0},
    {0x73d30,8,kX64_2026_06_w8_b,nullptr,0},
    {0x1a1b9b,9,kX64_2026_06_w9_b,nullptr,0},
};
const unsigned char kX64_2026_06_a0_b[]={0x40,0x53,0x48,0x83,0xec,0x40,0x80,0x3d,0xe3,0x9b,0x45,0x00,0x00,0x48,0x8b,0xd9};
const unsigned char kX64_2026_06_a1_b[]={0xf3,0x0f,0x11,0x7b,0x08};
const unsigned char kX64_2026_06_a2_b[]={0xf3,0x0f,0x10,0x41,0x08,0xc3};
const Window kX64_2026_06_a[]={
    {0x18eb0,16,kX64_2026_06_a0_b,nullptr,0},
    {0x18ef0,5,kX64_2026_06_a1_b,nullptr,0},
    {0x18f10,6,kX64_2026_06_a2_b,nullptr,0},
};
const Build kX64_2026_06={
    "TF2 x64 (Jun 2026 build)",true,0x6ac41507,0x822000,
    0x1a19fd,0x10c,0x40c24,0x9,
    kX64_2026_06_w,sizeof(kX64_2026_06_w)/sizeof(kX64_2026_06_w[0]),kX64_2026_06_a,sizeof(kX64_2026_06_a)/sizeof(kX64_2026_06_a[0]),
    0x524e88,0x36a788,0x60,0x73240,0x5b0,
    0x472aa0,0x7568c8,0x54,
    0x462010,0x35f030,0x38,0x30,0x18eb0,0x18f10,0x1a1ba4
};
} // namespace detail

inline const Build *Find(bool is64, std::uint32_t timestamp, std::uint32_t imageSize) {
    static const Build *const all[] = { &detail::kX64_2026_11, &detail::kX86_2026_11, &detail::kX64_2026_06 };
    for (const Build *b : all)
        if (b->is64 == is64 && b->timestamp == timestamp && b->imageSize == imageSize) return b;
    return nullptr;
}
inline const Build *const *All(std::size_t &count) {
    static const Build *const all[] = { &detail::kX64_2026_11, &detail::kX86_2026_11, &detail::kX64_2026_06 };
    count = sizeof(all) / sizeof(all[0]); return all;
}


 // Runtime signature discovery. The November 2026 layouts are used as instruction
 // templates, not as fixed RVAs. Relative/absolute operands and local branch
 // displacements are masked; every other byte must match. All patterns must be
 // unique in executable sections, and the discovered globals/vtables must link
 // back to the discovered functions. Unknown layouts fail closed.
struct SearchRange { std::uint32_t rva; std::uint32_t size; };

struct DynamicBuildStorage {
    Build build{};
    Window windows[16]{};
    Window audioWindows[8]{};
    unsigned char windowBytes[16][256]{};
    unsigned char audioWindowBytes[8][256]{};
};

namespace discovery_detail {
struct MaskRange { std::uint8_t offset; std::uint8_t size; };

const MaskRange kX64W0[]={{3,4},{16,4},{24,1}};
const MaskRange kX64W1[]={{10,4},{17,4},{24,4}};
const MaskRange kX64W2[]={{10,4}};
const MaskRange kX64W3[]={{7,4},{17,1},{21,4},{28,4}};
const MaskRange kX64W9[]={{3,4},{19,4},{27,4},{35,1}};
const MaskRange kX64A0[]={{8,4}};
const MaskRange *const kX64Windows[]={kX64W0,kX64W1,kX64W2,kX64W3,nullptr,nullptr,nullptr,nullptr,nullptr,kX64W9};
const std::size_t kX64WindowMaskCounts[]={3,3,1,4,0,0,0,0,0,4};
const MaskRange *const kX64AudioWindows[]={kX64A0,nullptr,nullptr};
const std::size_t kX64AudioWindowMaskCounts[]={1,0,0};

const MaskRange kX86W0[]={{23,1}};
const MaskRange kX86W1[]={{11,4}};
const MaskRange kX86W3[]={{29,1}};
const MaskRange kX86W9[]={{36,4}};
const MaskRange kX86A0[]={{14,1}};
const MaskRange *const kX86Windows[]={kX86W0,kX86W1,nullptr,kX86W3,nullptr,nullptr,nullptr,nullptr,nullptr,kX86W9};
const std::size_t kX86WindowMaskCounts[]={1,1,0,1,0,0,0,0,0,1};
const MaskRange *const kX86AudioWindows[]={kX86A0,nullptr,nullptr};
const std::size_t kX86AudioWindowMaskCounts[]={1,0,0};

inline bool IsInExecutableRange(std::uint32_t rva,const SearchRange *ranges,std::size_t rangeCount) {
    for(std::size_t i=0;i<rangeCount;++i)
        if(ranges[i].rva<=rva && rva-ranges[i].rva<ranges[i].size)return true;
    return false;
}

inline bool IsMasked(const Window &pattern,bool is64,bool audio,std::size_t index,std::size_t offset) {
    if(!is64 && pattern.relocs) {
        for(std::size_t i=0;i<pattern.relocCount;++i)
            if(pattern.relocs[i].offset<=offset && offset-pattern.relocs[i].offset<4)return true;
    }
    const MaskRange *extra=nullptr;std::size_t extraCount=0;
    if(is64) {
        if(audio) { if(index<3){extra=kX64AudioWindows[index];extraCount=kX64AudioWindowMaskCounts[index];} }
        else if(index<10) { extra=kX64Windows[index];extraCount=kX64WindowMaskCounts[index]; }
    } else {
        if(audio) { if(index<3){extra=kX86AudioWindows[index];extraCount=kX86AudioWindowMaskCounts[index];} }
        else if(index<10) { extra=kX86Windows[index];extraCount=kX86WindowMaskCounts[index]; }
    }
    for(std::size_t i=0;i<extraCount;++i)
        if(extra[i].offset<=offset && offset-extra[i].offset<extra[i].size)return true;
    return false;
}

inline bool FindUniquePattern(
    const unsigned char *image,std::uint32_t imageSize,
    const SearchRange *ranges,std::size_t rangeCount,
    const Window &pattern,bool is64,bool audio,std::size_t index,
    std::uint32_t &foundRva)
{
    if(!image||!pattern.bytes||!pattern.size||pattern.size>256)return false;
    std::size_t matches=0;
    for(std::size_t r=0;r<rangeCount;++r) {
        const std::size_t begin=ranges[r].rva;
        const std::size_t end=begin+ranges[r].size;
        if(begin>=imageSize || end>imageSize || end<begin || end-begin<pattern.size)continue;
        for(std::size_t at=begin;at+pattern.size<=end;++at) {
            if(image[at]!=pattern.bytes[0])continue;
            bool match=true;
            for(std::size_t j=1;j<pattern.size;++j)
                if(!IsMasked(pattern,is64,audio,index,j) && image[at+j]!=pattern.bytes[j]) {
                    match=false;break;
                }
            if(match) {
                foundRva=static_cast<std::uint32_t>(at);
                if(++matches>1)return false;
            }
        }
    }
    return matches==1;
}

inline std::uint32_t ReadU32(const unsigned char *p) {
    std::uint32_t value=0;std::memcpy(&value,p,sizeof(value));return value;
}
inline std::uint64_t ReadPtr(const unsigned char *image,std::uint32_t rva,bool is64) {
    if(is64){std::uint64_t value=0;std::memcpy(&value,image+rva,8);return value;}
    return ReadU32(image+rva);
}
inline bool AbsoluteToRva(std::uint64_t address,std::uintptr_t base,std::uint32_t imageSize,std::uint32_t &rva) {
    if(address<base || address-base>=imageSize)return false;
    rva=static_cast<std::uint32_t>(address-base);return true;
}
inline bool RipToRva(const unsigned char *image,std::uint32_t instructionRva,
    std::uint8_t displacementOffset,std::uint8_t instructionSize,
    std::uint32_t imageSize,std::uint32_t &rva)
{
    if(instructionRva+displacementOffset+4>imageSize || instructionRva+instructionSize>imageSize)return false;
    std::int32_t displacement=0;std::memcpy(&displacement,image+instructionRva+displacementOffset,4);
    const std::int64_t target=static_cast<std::int64_t>(instructionRva)+instructionSize+displacement;
    if(target<0 || target>=imageSize)return false;
    rva=static_cast<std::uint32_t>(target);return true;
}
inline bool FindUniqueVtable(const unsigned char *image,std::uintptr_t base,std::uint32_t imageSize,
    bool is64,std::uint32_t getSlot,std::uint32_t getFunction,
    std::uint32_t setSlot,std::uint32_t setFunction,
    const SearchRange *execRanges,std::size_t execRangeCount,std::uint32_t &vtableRva)
{
    const std::size_t pointerSize=is64?8:4;
    const std::size_t required=(getSlot>setSlot?getSlot:setSlot)+pointerSize;
    std::size_t matches=0;
    for(std::size_t at=0x1000;at+required<=imageSize;at+=pointerSize) {
        if(IsInExecutableRange(static_cast<std::uint32_t>(at),execRanges,execRangeCount))continue;
        const std::uint64_t get=ReadPtr(image,static_cast<std::uint32_t>(at+getSlot),is64);
        if(get!=static_cast<std::uint64_t>(base)+getFunction)continue;
        const std::uint64_t set=ReadPtr(image,static_cast<std::uint32_t>(at+setSlot),is64);
        if(set!=static_cast<std::uint64_t>(base)+setFunction)continue;
        vtableRva=static_cast<std::uint32_t>(at);
        if(++matches>1)return false;
    }
    return matches==1;
}
inline bool ValidDataRva(std::uint32_t rva,std::uint32_t imageSize,
    const SearchRange *execRanges,std::size_t execRangeCount) {
    return rva>=0x1000 && rva<imageSize && !IsInExecutableRange(rva,execRanges,execRangeCount);
}
} // namespace discovery_detail

inline bool Discover(const unsigned char *image,std::uintptr_t base,std::uint32_t imageSize,
    bool is64,const SearchRange *execRanges,std::size_t execRangeCount,DynamicBuildStorage &storage)
{
    using namespace discovery_detail;
    if(!image || !base || !imageSize || !execRanges || !execRangeCount || (!is64 && base>0xffffffffu))return false;
    const Build &pattern=is64?detail::kX64_2026_11:detail::kX86_2026_11;
    if(pattern.windowCount>16 || pattern.audioWindowCount>8)return false;

    std::uint32_t windowRvas[16]={},audioRvas[8]={};
    for(std::size_t i=0;i<pattern.windowCount;++i)
        if(!FindUniquePattern(image,imageSize,execRanges,execRangeCount,pattern.windows[i],is64,false,i,windowRvas[i]))return false;
    for(std::size_t i=0;i<pattern.audioWindowCount;++i)
        if(!FindUniquePattern(image,imageSize,execRanges,execRangeCount,pattern.audioWindows[i],is64,true,i,audioRvas[i]))return false;

    // Address operands are decoded from the matched instructions, not copied
    // from a version table. The x86 image must already have its loader relocations.
    std::uint32_t parentGlobal=0,playerGlobal=0,audioCell=0,movieGlobal=0;
    std::uint32_t parentFloat=0,playingOffset=0;
    if(is64) {
        if(!RipToRva(image,windowRvas[0],3,7,imageSize,parentGlobal) ||
           !RipToRva(image,windowRvas[1]+14,3,7,imageSize,playerGlobal) ||
           !RipToRva(image,windowRvas[9],3,7,imageSize,audioCell) ||
           !RipToRva(image,audioRvas[0]+6,2,7,imageSize,movieGlobal))return false;
        parentFloat=image[windowRvas[0]+11];
        // The x64 playing getter is "movzx eax, byte ptr [rcx+disp32]; ret".
        if(image[windowRvas[8]]!=0x0f || image[windowRvas[8]+1]!=0xb6 || image[windowRvas[8]+2]!=0x81)return false;
        playingOffset=ReadU32(image+windowRvas[8]+3);
    } else {
        if(!AbsoluteToRva(ReadU32(image+windowRvas[0]+2),base,imageSize,parentGlobal) ||
           !AbsoluteToRva(ReadU32(image+windowRvas[1]+17),base,imageSize,playerGlobal) ||
           !AbsoluteToRva(ReadU32(image+windowRvas[9]+2),base,imageSize,audioCell) ||
           !AbsoluteToRva(ReadU32(image+audioRvas[0]+5),base,imageSize,movieGlobal))return false;
        parentFloat=image[windowRvas[0]+10];
        // The x86 playing getter is "mov al, byte ptr [ecx+disp32]; ret".
        if(image[windowRvas[8]]!=0x8a || image[windowRvas[8]+1]!=0x81)return false;
        playingOffset=ReadU32(image+windowRvas[8]+2);
    }
    if(!ValidDataRva(parentGlobal,imageSize,execRanges,execRangeCount) ||
       !ValidDataRva(playerGlobal,imageSize,execRanges,execRangeCount) ||
       !ValidDataRva(audioCell,imageSize,execRanges,execRangeCount) ||
       !ValidDataRva(movieGlobal,imageSize,execRanges,execRangeCount) ||
       parentFloat>0x200 || playingOffset>0x10000)return false;

    const std::uint32_t scaleGetter=windowRvas[7];
    const std::uint32_t playingGetter=windowRvas[8];
    const std::uint32_t audioSetter=audioRvas[0];
    const std::uint32_t audioGetter=audioRvas[2];
    const std::uint32_t pointerSize=is64?8:4;
    const std::uint32_t scaleSlot=12*pointerSize;
    const std::uint32_t audioGetSlot=6*pointerSize;
    const std::uint32_t audioSetSlot=7*pointerSize;
    std::uint32_t demoVtable=0,audioVtable=0;
    if(!FindUniqueVtable(image,base,imageSize,is64,6*pointerSize,playingGetter,
        scaleSlot,scaleGetter,execRanges,execRangeCount,demoVtable) ||
       !FindUniqueVtable(image,base,imageSize,is64,audioGetSlot,audioGetter,
        audioSetSlot,audioSetter,execRanges,execRangeCount,audioVtable))return false;

    const std::uint32_t fixedBranch=windowRvas[1]+pattern.windows[1].size;
    const std::uint32_t mixBranch=windowRvas[3]+pattern.windows[3].size;
    if(fixedBranch+6>imageSize || mixBranch+2>imageSize ||
       image[fixedBranch]!=0x0f || image[fixedBranch+1]!=0x85 || image[mixBranch]!=0x75)return false;
    const std::uint32_t fixedStock=ReadU32(image+fixedBranch+2);
    const unsigned char mixStock=image[mixBranch+1];
    const std::int64_t fixedTarget=static_cast<std::int64_t>(fixedBranch)+6+static_cast<std::int32_t>(fixedStock);
    const std::int64_t mixTarget=static_cast<std::int64_t>(mixBranch)+2+static_cast<std::int8_t>(mixStock);
    if(!fixedStock || !mixStock || fixedTarget<0 || fixedTarget>=imageSize ||
       mixTarget<0 || mixTarget>=imageSize ||
       !IsInExecutableRange(static_cast<std::uint32_t>(fixedTarget),execRanges,execRangeCount) ||
       !IsInExecutableRange(static_cast<std::uint32_t>(mixTarget),execRanges,execRangeCount))return false;

    storage=DynamicBuildStorage{};
    Build &b=storage.build;
    b.name=is64?"TF2 x64 (signature-resolved)":"TF2 x86 (signature-resolved)";
    b.is64=is64;b.timestamp=0;b.imageSize=imageSize;
    b.fixedBranch=fixedBranch;b.fixedStock=fixedStock;b.mixBranch=mixBranch;b.mixStock=mixStock;
    b.windows=storage.windows;b.windowCount=pattern.windowCount;
    b.audioWindows=storage.audioWindows;b.audioWindowCount=pattern.audioWindowCount;
    b.playerGlobal=playerGlobal;b.demoVtable=demoVtable;b.scaleSlot=scaleSlot;
    b.scaleGetter=scaleGetter;b.playingOffset=playingOffset;
    b.movieGlobal=movieGlobal;b.parentGlobal=parentGlobal;b.parentFloat=parentFloat;
    b.audioCell=audioCell;b.audioVtable=audioVtable;b.audioSetSlot=audioSetSlot;b.audioGetSlot=audioGetSlot;
    b.audioSetter=audioSetter;b.audioGetter=audioGetter;
    b.audioCallReturn=windowRvas[9]+pattern.windows[9].size;
    for(std::size_t i=0;i<b.windowCount;++i) {
        const Window &p=pattern.windows[i];
        std::memcpy(storage.windowBytes[i],image+windowRvas[i],p.size);
        storage.windows[i]={windowRvas[i],p.size,storage.windowBytes[i],nullptr,0};
    }
    for(std::size_t i=0;i<b.audioWindowCount;++i) {
        const Window &p=pattern.audioWindows[i];
        std::memcpy(storage.audioWindowBytes[i],image+audioRvas[i],p.size);
        storage.audioWindows[i]={audioRvas[i],p.size,storage.audioWindowBytes[i],nullptr,0};
    }
    return true;
}

// Patch helpers shared by the game and the tests.
inline std::uintptr_t FixedField(const Build &b, std::uintptr_t base) { return base + b.fixedBranch + 2; } // 4 bytes
inline std::uint32_t FixedDisp(const Build &b, bool enabled) { return enabled ? 0u : b.fixedStock; }
inline std::uintptr_t MixField(const Build &b, std::uintptr_t base) { return base + b.mixBranch + 1; }       // 1 byte
inline unsigned char MixDisp(const Build &b, bool enabled) { return enabled ? 0 : static_cast<unsigned char>(b.mixStock); }

// Read(address, out, size) -> bool reads process (or emulated) memory.
template<class Read> bool ReadPointer(Read &read, const Build &b, std::uintptr_t address, std::uint64_t &value) {
    value = 0;
    if (address < 0x10000) return false;
    if (b.is64) return read(address, &value, 8);
    std::uint32_t v = 0; if (!read(address, &v, 4)) return false; value = v; return true;
}
template<class Read> bool VerifyWindow(Read &read, const Build &, std::uintptr_t base, const Window &w) {
    unsigned char actual[256];
    if (!read(base + w.rva, actual, w.size)) return false;
    std::size_t r = 0;
    for (std::size_t i = 0; i < w.size;) {
        if (r < w.relocCount && w.relocs[r].offset == i) {
            std::uint32_t v; std::memcpy(&v, actual + i, 4);
            if (v != static_cast<std::uint32_t>(base + w.relocs[r].target)) return false;
            i += 4; ++r; continue;
        }
        if (actual[i] != w.bytes[i]) return false;
        ++i;
    }
    return r == w.relocCount;
}
// Timing, mixer, getters and both patched sites (in the stock or the enabled state).
template<class Read> bool VerifyTimePaths(Read &read, const Build &b, std::uintptr_t base, bool enabled) {
    for (std::size_t i = 0; i < b.windowCount; ++i) if (!VerifyWindow(read, b, base, b.windows[i])) return false;
    unsigned char fixedActual[6], fixedWant[6] = { 0x0f, 0x85 };
    const std::uint32_t fd = FixedDisp(b, enabled); std::memcpy(fixedWant + 2, &fd, 4);
    unsigned char mixActual[2], mixWant[2] = { 0x75, MixDisp(b, enabled) };
    return read(base + b.fixedBranch, fixedActual, 6) && std::memcmp(fixedActual, fixedWant, 6) == 0 &&
           read(base + b.mixBranch, mixActual, 2) && std::memcmp(mixActual, mixWant, 2) == 0;
}
// The active demo player is the ordinary (non-Replay) demo player and is playing.
template<class Read> bool OrdinaryDemo(Read &read, const Build &b, std::uintptr_t base) {
    std::uint64_t player = 0, table = 0, method = 0; unsigned char playing = 0;
    return ReadPointer(read, b, base + b.playerGlobal, player) && player && ReadPointer(read, b, player, table) &&
           table == base + b.demoVtable && ReadPointer(read, b, table + b.scaleSlot, method) && method == base + b.scaleGetter &&
           read(static_cast<std::uintptr_t>(player) + b.playingOffset, &playing, 1) && playing != 0;
}
// Audio system object, vtable, setter/getter slots and their code.
template<class Read> bool VerifyAudioClock(Read &read, const Build &b, std::uintptr_t base) {
    std::uint64_t obj = 0, table = 0, set = 0, get = 0;
    if (!ReadPointer(read, b, base + b.audioCell, obj) || !obj || !ReadPointer(read, b, static_cast<std::uintptr_t>(obj), table) ||
        table != base + b.audioVtable || !ReadPointer(read, b, static_cast<std::uintptr_t>(table) + b.audioSetSlot, set) ||
        set != base + b.audioSetter || !ReadPointer(read, b, static_cast<std::uintptr_t>(table) + b.audioGetSlot, get) ||
        get != base + b.audioGetter) return false;
    for (std::size_t i = 0; i < b.audioWindowCount; ++i) if (!VerifyWindow(read, b, base, b.audioWindows[i])) return false;
    return true;
}
// host_framerate (as the engine's own ConVar parent float) while a movie is active.
template<class Read> bool ReadMovieFrameRate(Read &read, const Build &b, std::uintptr_t base, float &rate) {
    unsigned char movie = 0; std::uint64_t parent = 0;
    return read(base + b.movieGlobal, &movie, 1) && movie && ReadPointer(read, b, base + b.parentGlobal, parent) && parent &&
           read(static_cast<std::uintptr_t>(parent) + b.parentFloat, &rate, 4);
}

} }
