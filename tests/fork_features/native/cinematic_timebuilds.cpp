// Verifies shared/CinematicTimeBuilds.h against real engine.dll files.
//
//   TF2_ENGINE_X64=<64-bit TF2 engine.dll> TF2_ENGINE_X86=<32-bit TF2 engine.dll> \
//   TF2C_ENGINE_X64=<64-bit TF2C engine.dll> ./test
//
// Each DLL is mapped into emulated memory (sections at their RVAs, base relocations
// applied for a chosen load address), then the same verification code the game runs
// is executed against it. Without the environment variables only the table sanity
// checks run, so CI does not need Valve's binaries.
#include "shared/CinematicTimeBuilds.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

using namespace advancedfx::CinematicTimeBuilds;

static int g_failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_failures; } } while (0)

struct Image {
    bool ok = false, is64 = false;
    std::uint32_t timestamp = 0, imageSize = 0; std::uint64_t preferredBase = 0;
    std::vector<unsigned char> raw;
    std::uint16_t machine = 0;
};
template<class T> static T Get(const std::vector<unsigned char> &d, std::size_t o) { T v{}; if (o + sizeof(T) <= d.size()) std::memcpy(&v, &d[o], sizeof(T)); return v; }

static Image Load(const char *path) {
    Image im; std::ifstream f(path, std::ios::binary); if (!f) return im;
    im.raw.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (Get<std::uint16_t>(im.raw, 0) != 0x5a4d) return im;
    const std::size_t pe = Get<std::uint32_t>(im.raw, 0x3c);
    if (Get<std::uint32_t>(im.raw, pe) != 0x4550) return im;
    im.machine = Get<std::uint16_t>(im.raw, pe + 4);
    im.timestamp = Get<std::uint32_t>(im.raw, pe + 8);
    const std::size_t opt = pe + 24; const std::uint16_t magic = Get<std::uint16_t>(im.raw, opt);
    im.is64 = magic == 0x20b;
    im.imageSize = Get<std::uint32_t>(im.raw, opt + 56);
    im.preferredBase = im.is64 ? Get<std::uint64_t>(im.raw, opt + 24) : Get<std::uint32_t>(im.raw, opt + 28);
    im.ok = true; return im;
}

struct Emu {
    std::uint64_t base = 0; std::vector<unsigned char> mem; bool is64 = false;
    bool Map(const Image &im, std::uint64_t loadBase, std::size_t heap) {
        base = loadBase; is64 = im.is64; mem.assign(im.imageSize + heap, 0);
        const auto &d = im.raw; const std::size_t pe = Get<std::uint32_t>(d, 0x3c);
        const std::uint16_t nsec = Get<std::uint16_t>(d, pe + 6), osz = Get<std::uint16_t>(d, pe + 20);
        const std::size_t opt = pe + 24, sec = opt + osz;
        const std::uint32_t hdr = Get<std::uint32_t>(d, opt + 60);
        std::memcpy(&mem[0], &d[0], hdr < d.size() ? hdr : d.size());
        for (int i = 0; i < nsec; ++i) {
            const std::size_t o = sec + i * 40;
            const std::uint32_t va = Get<std::uint32_t>(d, o + 12), rs = Get<std::uint32_t>(d, o + 16), rp = Get<std::uint32_t>(d, o + 20);
            if (rp + rs > d.size() || va + rs > im.imageSize) return false;
            std::memcpy(&mem[va], &d[rp], rs);
        }
        // Base relocations.
        const std::size_t dd = opt + (im.is64 ? 112 : 96) + 5 * 8;
        std::uint32_t rrva = Get<std::uint32_t>(d, dd), rsize = Get<std::uint32_t>(d, dd + 4);
        const std::int64_t delta = static_cast<std::int64_t>(loadBase) - static_cast<std::int64_t>(im.preferredBase);
        for (std::uint32_t p = rrva; p < rrva + rsize;) {
            const std::uint32_t page = Get<std::uint32_t>(mem, p), blk = Get<std::uint32_t>(mem, p + 4);
            if (blk < 8) break;
            for (std::uint32_t i = 0; i < (blk - 8) / 2; ++i) {
                const std::uint16_t e = Get<std::uint16_t>(mem, p + 8 + 2 * i); const unsigned t = e >> 12; const std::uint32_t at = page + (e & 0xfff);
                if (t == 3) { std::uint32_t v = Get<std::uint32_t>(mem, at); v += static_cast<std::uint32_t>(delta); std::memcpy(&mem[at], &v, 4); }
                else if (t == 10) { std::uint64_t v = Get<std::uint64_t>(mem, at); v += static_cast<std::uint64_t>(delta); std::memcpy(&mem[at], &v, 8); }
                else if (t != 0) return false;
            }
            p += blk;
        }
        return true;
    }
    bool operator()(std::uintptr_t a, void *out, std::size_t n) {
        if (a < base || a - base + n > mem.size()) return false;
        std::memcpy(out, &mem[a - base], n); return true;
    }
    bool Write(std::uintptr_t a, const void *in, std::size_t n) {
        if (a < base || a - base + n > mem.size()) return false;
        std::memcpy(&mem[a - base], in, n); return true;
    }
    void WritePtr(std::uintptr_t a, std::uint64_t v) { if (is64) Write(a, &v, 8); else { std::uint32_t w = static_cast<std::uint32_t>(v); Write(a, &w, 4); } }
};

static void TableSanity() {
    std::size_t n = 0; const Build *const *all = All(n);
    CHECK(n >= 3);
    for (std::size_t i = 0; i < n; ++i) {
        const Build &b = *all[i];
        for (std::size_t j = i + 1; j < n; ++j) CHECK(!(all[j]->game == b.game && all[j]->is64 == b.is64 && all[j]->timestamp == b.timestamp && all[j]->imageSize == b.imageSize));
        CHECK(Find(b.game, b.is64, b.timestamp, b.imageSize) == &b);
        CHECK(Find(b.game, b.is64, b.timestamp + 1, b.imageSize) == nullptr);
        CHECK(Find(b.game, !b.is64, b.timestamp, b.imageSize) == nullptr);
        const Game otherGame = b.game == Game::TF2 ? Game::TF2Classified : Game::TF2;
        CHECK(Find(otherGame, b.is64, b.timestamp, b.imageSize) == nullptr);
        auto checkWindows = [&](const Window *w, std::size_t c) {
            for (std::size_t k = 0; k < c; ++k) {
                CHECK(w[k].size > 0 && w[k].bytes);
                if (w[k].mask) CHECK(w[k].size > 0);
                std::uint8_t last = 0; bool first = true;
                for (std::uint8_t r = 0; r < w[k].relocCount; ++r) {
                    CHECK(!b.is64);                                  // RIP-relative x64 code has no absolute operands
                    CHECK(w[k].relocs[r].offset + 4 <= w[k].size);
                    CHECK(first || w[k].relocs[r].offset >= last + 4);
                    last = w[k].relocs[r].offset; first = false;
                }
                CHECK(w[k].rva + w[k].size <= b.imageSize);
                // Patched fields must not be inside a window (their value changes).
                CHECK(w[k].rva + w[k].size <= b.fixedBranch || b.fixedBranch + 6 <= w[k].rva);
                CHECK(w[k].rva + w[k].size <= b.mixBranch || b.mixBranch + 2 <= w[k].rva);
            }
        };
        checkWindows(b.windows, b.windowCount); checkWindows(b.audioWindows, b.audioWindowCount);
        CHECK(b.windowCount >= 10 && b.audioWindowCount >= 3);
        CHECK(b.fixedStock != 0 && b.mixStock != 0);
    }
    // The Dec 15 TF2, Dec 23 TF2 and latest TF2C x64 builds share an image
    // size. Exact identity selects the right profile; image-size fallback for
    // TF2 must reject the now-ambiguous pair rather than choosing either build.
    const Build &tf2 = detail::kX64_2026_12;
    const Build &tf2Dec23 = detail::kX64_2026_12_23;
    const Build &tf2c = detail::kX64_TF2C_latest;
    CHECK(tf2.imageSize == tf2Dec23.imageSize && tf2.imageSize == tf2c.imageSize);
    CHECK(Find(Game::TF2, tf2.is64, tf2.timestamp, tf2.imageSize) == &tf2);
    CHECK(Find(Game::TF2, tf2Dec23.is64, tf2Dec23.timestamp, tf2Dec23.imageSize) == &tf2Dec23);
    CHECK(Find(Game::TF2Classified, tf2c.is64, tf2c.timestamp, tf2c.imageSize) == &tf2c);
    CHECK(Find(Game::TF2, tf2c.is64, tf2c.timestamp, tf2c.imageSize) == nullptr);
    CHECK(Find(Game::TF2Classified, tf2.is64, tf2.timestamp, tf2.imageSize) == nullptr);
    CHECK(Find(Game::TF2Classified, tf2Dec23.is64, tf2Dec23.timestamp, tf2Dec23.imageSize) == nullptr);
    CHECK(Find(Game::TF2Classified, tf2c.is64, tf2c.timestamp + 1, tf2c.imageSize) == nullptr);
    CHECK(Find(Game::TF2Classified, !tf2c.is64, tf2c.timestamp, tf2c.imageSize) == nullptr);
    CHECK(FindByImageSize(Game::TF2, tf2.is64, tf2.imageSize) == nullptr);
    CHECK(FindByImageSize(Game::TF2Classified, tf2c.is64, tf2c.imageSize) == &tf2c);

    // TF2C 3.1.0 has a distinct image size, so it is a unique fallback
    // candidate within its game family; full byte and runtime checks still gate patching.
    const Build &tf2c310 = detail::kX64_TF2C_3_1_0;
    CHECK(Find(Game::TF2Classified, tf2c310.is64, tf2c310.timestamp, tf2c310.imageSize) == &tf2c310);
    CHECK(Find(Game::TF2Classified, tf2c310.is64, tf2c310.timestamp + 1, tf2c310.imageSize) == nullptr);
    CHECK(Find(Game::TF2Classified, !tf2c310.is64, tf2c310.timestamp, tf2c310.imageSize) == nullptr);
    CHECK(FindByImageSize(Game::TF2Classified, tf2c310.is64, tf2c310.imageSize) == &tf2c310);
    CHECK(FindByImageSize(Game::TF2, tf2c310.is64, tf2c310.imageSize) == nullptr);
}

// Table values that are not read back from a byte window must still agree with the code
// that uses them. Collect every global the verified windows reference and the vtable slots.
static void LinkChecks(const Build &b, Emu &e, std::uintptr_t B, std::uint32_t imageSize) {
    (void)imageSize;
    std::vector<std::uint32_t> loads, cmps, absolute;
    auto scan = [&](const Window *w, std::size_t c) {
        for (std::size_t k = 0; k < c; ++k) {
            for (std::uint8_t r = 0; r < w[k].relocCount; ++r) absolute.push_back(w[k].relocs[r].target);
            if (!b.is64) continue;
            for (std::size_t i = 0; i + 7 <= w[k].size; ++i) {
                const unsigned char *q = w[k].bytes + i; std::int32_t d;
                if (q[0] == 0x48 && q[1] == 0x8b && q[2] == 0x0d) {
                    bool masked = w[k].mask != nullptr;
                    for (std::size_t j = 3; masked && j < 7; ++j) masked = w[k].mask[i + j] == 0;
                    if (!masked) { std::memcpy(&d, q + 3, 4); loads.push_back(w[k].rva + i + 7 + d); }
                }
                if (q[0] == 0x80 && q[1] == 0x3d && i + 7 <= w[k].size) {
                    bool masked = w[k].mask != nullptr;
                    for (std::size_t j = 2; masked && j < 6; ++j) masked = w[k].mask[i + j] == 0;
                    if (!masked) { std::memcpy(&d, q + 2, 4); cmps.push_back(w[k].rva + i + 7 + d); }
                }
            }
        }
    };
    scan(b.windows, b.windowCount); scan(b.audioWindows, b.audioWindowCount);
    auto has = [](const std::vector<std::uint32_t> &v, std::uint32_t x) { for (auto y : v) if (y == x) return true; return false; };
    if (b.is64) {
        if (b.windows[0].mask) CHECK(VerifyBuildReferences(e, b, B));
        else {
            CHECK(has(loads, b.playerGlobal)); CHECK(has(loads, b.audioCell)); CHECK(has(cmps, b.movieGlobal));
            CHECK(has(loads, b.parentGlobal));
        }
    } else {
        CHECK(has(absolute, b.playerGlobal)); CHECK(has(absolute, b.audioCell)); CHECK(has(absolute, b.movieGlobal));
        CHECK(has(absolute, b.parentGlobal));
    }
    // parent float offset is the displacement of the first window's "movss xmm1,[reg+off]" (f3 0f 10 49 <off>).
    bool sawFloat = false;
    for (std::size_t i = 0; i + 5 <= b.windows[0].size; ++i) {
        const unsigned char *q = b.windows[0].bytes + i;
        if (q[0] == 0xf3 && q[1] == 0x0f && q[2] == 0x10 && q[3] == 0x49) { sawFloat = true; CHECK(q[4] == b.parentFloat); break; }
    }
    CHECK(sawFloat);
    // Demo vtable slots: slot 12 is the scale getter, slot 6 reads the "playing" byte at playingOffset.
    const std::size_t ps = b.is64 ? 8 : 4; std::uint64_t slot6 = 0, slot12 = 0;
    CHECK(ReadPointer(e, b, B + b.demoVtable + 6 * ps, slot6)); CHECK(ReadPointer(e, b, B + b.demoVtable + 12 * ps, slot12));
    CHECK(slot12 == B + b.scaleGetter); CHECK(b.scaleSlot == 12 * ps);
    unsigned char fn[8] = {}; CHECK(e(static_cast<std::uintptr_t>(slot6), fn, 8));
    // 8a 81 <disp32> (mov al,[ecx+d]) or 0f b6 81 <disp32> (movzx eax,byte [rcx+d]).
    std::uint32_t disp = 0;
    if (fn[0] == 0x8a && fn[1] == 0x81) std::memcpy(&disp, fn + 2, 4);
    else if (fn[0] == 0x0f && fn[1] == 0xb6 && fn[2] == 0x81) std::memcpy(&disp, fn + 3, 4);
    else CHECK(!"unexpected playing getter");
    CHECK(disp == b.playingOffset);
    // Audio vtable: slot 6 getter, slot 7 setter (offsets are slot * pointer size).
    CHECK(b.audioGetSlot == 6 * ps && b.audioSetSlot == 7 * ps);
}

static void TestImage(const char *label, const char *path, Game game, bool want64) {
    Image im = Load(path);
    if (!im.ok) { std::printf("%s: cannot read %s\n", label, path); ++g_failures; return; }
    CHECK(im.is64 == want64);
    const Build *b = Find(game, im.is64, im.timestamp, im.imageSize);
    std::printf("%s: timestamp 0x%08x image size 0x%x -> %s\n", label, im.timestamp, im.imageSize, b ? b->name : "NOT SUPPORTED");
    if (!b) { ++g_failures; return; }

    const std::uint64_t bases64[] = { 0x7ff6a0000000ull, 0x180000000ull }, bases32[] = { 0x2a000000ull, 0x10000000ull };
    for (std::uint64_t base : (im.is64 ? bases64 : bases32)) {
        Emu e; CHECK(e.Map(im, base, 0x1000));
        const std::uintptr_t B = static_cast<std::uintptr_t>(base);
        // Stock bytes verify; "enabled" must not (until we patch).
        CHECK(VerifyTimePaths(e, *b, B, false));
        CHECK(!VerifyTimePaths(e, *b, B, true));
        CHECK(VerifyAudioClock(e, *b, B));
        if (std::strstr(b->name, "Nov 2026") || std::strstr(b->name, "Dec 15 2026") || std::strstr(b->name, "Dec 23 2026") || std::strstr(b->name, "TF2C")) LinkChecks(*b, e, B, im.imageSize);
        CHECK(!OrdinaryDemo(e, *b, B));
        float rate = 0; CHECK(!ReadMovieFrameRate(e, *b, B, rate));

        // Fake ordinary demo player + ConVar, as the engine would have at run time.
        const std::uintptr_t heap = B + im.imageSize, ptr = im.is64 ? 8 : 4;
        const std::uintptr_t player = heap, convar = heap + 0x800;
        e.WritePtr(B + b->playerGlobal, player);
        e.WritePtr(player, B + b->demoVtable);
        unsigned char one = 1; e.Write(player + b->playingOffset, &one, 1);
        CHECK(OrdinaryDemo(e, *b, B));
        unsigned char zero = 0; e.Write(player + b->playingOffset, &zero, 1); CHECK(!OrdinaryDemo(e, *b, B));
        e.Write(player + b->playingOffset, &one, 1);
        e.WritePtr(player, B + b->demoVtable + ptr); CHECK(!OrdinaryDemo(e, *b, B));            // wrong vtable (e.g. Replay player)
        e.WritePtr(player, B + b->demoVtable);
        e.WritePtr(B + b->playerGlobal, 0); CHECK(!OrdinaryDemo(e, *b, B));
        e.WritePtr(B + b->playerGlobal, player);

        e.Write(B + b->movieGlobal, &one, 1); e.WritePtr(B + b->parentGlobal, convar);
        const float sixty = 60.f; e.Write(convar + b->parentFloat, &sixty, 4);
        CHECK(ReadMovieFrameRate(e, *b, B, rate) && rate == 60.f);
        e.Write(B + b->movieGlobal, &zero, 1); CHECK(!ReadMovieFrameRate(e, *b, B, rate));
        e.Write(B + b->movieGlobal, &zero, 1);

        // Enable: patch exactly the documented bytes, then verify the enabled state.
        const std::vector<unsigned char> before = e.mem;
        std::uint32_t fd = FixedDisp(*b, true); unsigned char md = MixDisp(*b, true);
        e.Write(FixedField(*b, B), &fd, 4); e.Write(MixField(*b, B), &md, 1);
        CHECK(VerifyTimePaths(e, *b, B, true));
        CHECK(!VerifyTimePaths(e, *b, B, false));
        std::size_t changed = 0; for (std::size_t i = 0; i < e.mem.size(); ++i) if (e.mem[i] != before[i]) ++changed;
        CHECK(changed <= 5 + 0);                       // 4 displacement bytes + 1 mixer byte at most
        fd = FixedDisp(*b, false); md = MixDisp(*b, false);
        e.Write(FixedField(*b, B), &fd, 4); e.Write(MixField(*b, B), &md, 1);
        CHECK(VerifyTimePaths(e, *b, B, false));
        CHECK(e.mem == before);                        // disable restores the exact original bytes

        // Every fixed byte of each window is checked; masked operands have relationship tests below.
        auto flipAll = [&](const Window *w, std::size_t c, bool audio) {
            for (std::size_t k = 0; k < c; ++k) for (std::size_t i = 0; i < w[k].size; ++i) {
                if (w[k].mask && w[k].mask[i] == 0) continue;
                const std::uintptr_t at = B + w[k].rva + i; unsigned char v = 0; e(at, &v, 1);
                unsigned char x = v ^ 0x40; e.Write(at, &x, 1);
                const bool ok = audio ? VerifyAudioClock(e, *b, B) : VerifyTimePaths(e, *b, B, false);
                if (ok) { std::printf("window %zx+%zu not detected\n", static_cast<std::size_t>(w[k].rva), i); ++g_failures; }
                e.Write(at, &v, 1);
            }
        };
        flipAll(b->windows, b->windowCount, false); flipAll(b->audioWindows, b->audioWindowCount, true);
        if (b->is64) {
            auto flipReference = [&](const Window &w, std::size_t offset) {
                const std::uintptr_t at = B + w.rva + offset;
                unsigned char v = 0; e(at, &v, 1);
                unsigned char x = static_cast<unsigned char>(v ^ 1); e.Write(at, &x, 1);
                CHECK(!VerifyTimePaths(e, *b, B, false));
                e.Write(at, &v, 1);
            };
            flipReference(b->windows[0], 3);
            flipReference(b->windows[1], 17);
            flipReference(b->windows[9], 3);
            flipReference(b->audioWindows[0], 8);
        }
        CHECK(e.mem == before);
        // Patched-site opcodes are checked too.
        for (std::uintptr_t at : { B + b->fixedBranch, B + b->fixedBranch + 1, B + b->mixBranch }) {
            unsigned char v = 0; e(at, &v, 1); unsigned char x = v ^ 1; e.Write(at, &x, 1);
            CHECK(!VerifyTimePaths(e, *b, B, false)); e.Write(at, &v, 1);
        }
        // Audio vtable / object identity.
        e.WritePtr(B + b->audioCell, 0); CHECK(!VerifyAudioClock(e, *b, B));
    }
    // A mapping with wrong relocation delta (x86: absolute operands off) must be refused.
    if (!im.is64) {
        Emu e; CHECK(e.Map(im, 0x2a000000ull, 0x1000));
        const Window &w = b->windows[0]; CHECK(w.relocCount > 0);
        VerifyTimePaths(e, *b, 0x2a000000, false);
        CHECK(!VerifyTimePaths(e, *b, 0x2a001000, false));     // claim a different base than the one mapped
    }
}

int main() {
    TableSanity();
    if (const char *p = std::getenv("TF2_ENGINE_X64")) TestImage("TF2 x64", p, Game::TF2, true); else std::printf("TF2 x64: TF2_ENGINE_X64 not set, skipped\n");
    if (const char *p = std::getenv("TF2_ENGINE_X86")) TestImage("TF2 x86", p, Game::TF2, false); else std::printf("TF2 x86: TF2_ENGINE_X86 not set, skipped\n");
    if (const char *p = std::getenv("TF2C_ENGINE_X64")) TestImage("TF2C x64", p, Game::TF2Classified, true); else std::printf("TF2C x64: TF2C_ENGINE_X64 not set, skipped\n");
    if (g_failures) { std::printf("%d failure(s)\n", g_failures); return 1; }
    std::printf("cinematic_timebuilds_test PASS\n"); return 0;
}
