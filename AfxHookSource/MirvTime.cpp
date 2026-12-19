#include <Windows.h>

#include "MirvTime.h"
#include "../shared/GlobalDemoTimescale.h"
#include "../shared/CinematicTimeBuilds.h"
#include "addresses.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>
#include <cmath>
#include <intrin.h>
#include <tlhelp32.h>
#include "../shared/AfxDetours.h"

#include "RenderView.h"
#include "AfxStreams.h"
#include "csgo_SndMixTimeScalePatch.h"
#include "WrpVEngineClient.h"


extern WrpVEngineClient* g_VEngineClient;


CMirvTime g_MirvTime;

// HLAE-owned global demo scale and movie audio-clock policy for TF2 / TF2C.
// Verified getter and audio-clock detours supply HLAE's scale and fixed output
// frame interval; the engine still performs frame stepping, channel mixing,
// resampling and WAV writing.
// Supported engine builds, their exact bytes and addresses live in
// shared/CinematicTimeBuilds.h; anything else is refused without touching memory.
namespace {
using Address=std::uintptr_t;
using TimeBuild=advancedfx::CinematicTimeBuilds::Build;
std::atomic<DWORD> g_CinematicFrameThread{0};
std::atomic<const char*> g_CinematicStatus{"Disabled (HLAE-owned global demo timescale)."};
char g_CinematicStatusText[256]="";
advancedfx::GlobalDemoTimescale::Controller g_GlobalDemoTimescale;
std::atomic<void*> g_CinematicDemoPlayer{nullptr};
const TimeBuild *g_CinematicBuild = nullptr;
Address g_CinematicEngineBase = 0;
PVOID g_TrueDemoScaleGetter = nullptr;
Address g_DemoScaleGetterTarget = 0;
bool g_DemoScaleGetterHookInstalled = false;
#ifdef _WIN64
using AudioClockFn = void (*)(void *, float, float);
void HlaeAudioClock(void *self, float realStep, float simulationStep);
using AudioHostTimeFn = float (*)(void *);
float HlaeAudioHostTime(void *self);
using AudioHostFrameTimeFn = float (*)(void *);
float HlaeAudioHostFrameTime(void *self);
#else
using AudioClockFn = void (__fastcall *)(void *, void *, float, float);
void __fastcall HlaeAudioClock(void *self, void *edx, float realStep, float simulationStep);
using AudioHostTimeFn = float (__thiscall *)(void *);
float __fastcall HlaeAudioHostTime(void *self, void *edx);
using AudioHostFrameTimeFn = float (__thiscall *)(void *);
float __fastcall HlaeAudioHostFrameTime(void *self, void *edx);
#endif
AudioClockFn g_TrueAudioClock = nullptr;
Address g_AudioClockTarget = 0;
bool g_AudioClockHookInstalled = false;
AudioHostTimeFn g_TrueAudioHostTime = nullptr;
Address g_AudioHostTimeTarget = 0;
bool g_AudioHostTimeHookInstalled = false;
AudioHostFrameTimeFn g_TrueAudioHostFrameTime = nullptr;
Address g_AudioHostFrameTimeTarget = 0;
bool g_AudioHostFrameTimeHookInstalled = false;
std::atomic<bool> g_MovieAudioHostTimeActive{false};
std::atomic<float> g_MovieAudioHostTimeOrigin{0.0f};
std::atomic<std::uint64_t> g_MovieAudioHostTimeElapsedNs{0};
std::atomic<std::uint64_t> g_MovieAudioHostTimeGeneration{0};

struct AudioHostTimeThreadState {
    std::uint64_t generation = 0;
    Address pendingCallerFrame = 0;
    Address pendingHostTimeCallSite = 0;
    float lastConsumedHostTime = 0.0f;
    float pendingHostTime = 0.0f;
    bool pending = false;
};
thread_local AudioHostTimeThreadState g_AudioHostTimeThreadState;
std::atomic<Address> g_AudioSampleClockCallerFrame{0};
std::atomic<Address> g_AudioSampleClockHostTimeCallSite{0};
std::atomic<Address> g_AudioSampleClockHostFrameTimeCallSite{0};
std::atomic<std::uint64_t> g_AudioClockHookCalls{0};
std::atomic<std::uint64_t> g_AudioClockCallerMatches{0};
std::atomic<std::uint64_t> g_AudioClockMovieFlagReadFailures{0};
std::atomic<std::uint64_t> g_AudioClockMovieInactive{0};
std::atomic<std::uint64_t> g_AudioClockMovieParentReadFailures{0};
std::atomic<std::uint64_t> g_AudioClockMovieRateReadFailures{0};
std::atomic<std::uint64_t> g_AudioClockMovieRateReads{0};
std::atomic<std::uint64_t> g_AudioClockMovieMatches{0};
std::atomic<std::uint64_t> g_AudioClockMovieDemoRejected{0};
std::atomic<std::uint64_t> g_AudioClockCallerInputStepNs{0};
std::atomic<std::uint64_t> g_AudioClockCallerOutputStepNs{0};
std::atomic<std::uint64_t> g_AudioClockMovieInputStepNs{0};
std::atomic<std::uint64_t> g_AudioClockMovieOutputStepNs{0};

// Record the duration values passed through the existing audio-clock setter.
// Integer nanoseconds keep this diagnostic lock-free on the audio/frame path.
void AccumulateAudioStep(std::atomic<std::uint64_t> &totalNs, float seconds) {
    if (!std::isfinite(seconds) || seconds <= 0.0f || seconds > 10.0f) return;
    const std::uint64_t ns = static_cast<std::uint64_t>(
        static_cast<double>(seconds) * 1000000000.0 + 0.5);
    totalNs.fetch_add(ns, std::memory_order_relaxed);
}
struct TimeReader{
    bool operator()(Address a,void *out,std::size_t n)const{
        SIZE_T got=0;return a>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(a),out,n,&got)&&got==n;
    }
};
template<class T> bool ReadTimeValue(Address a,T &v){return TimeReader()(a,&v,sizeof(v));}
template<class T> bool WriteTimeValue(Address a,const T &v){
    SIZE_T written=0;
    return a>=0x10000&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(a),&v,sizeof(v),&written)&&written==sizeof(v);
}
// engine.dll of this process: TF2 / TF2C only, right machine type; reports PE timestamp and image size.
bool EngineIdentity(Address &base,std::uint32_t &stamp,std::uint32_t &size){
    base=reinterpret_cast<Address>(GetModuleHandleA("engine.dll"));
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS nt{};
#ifdef _WIN64
    const WORD machine=IMAGE_FILE_MACHINE_AMD64;
#else
    const WORD machine=IMAGE_FILE_MACHINE_I386;
#endif
    if(!((g_SourceSdkVer==SourceSdkVer_TF2||g_SourceSdkVer==SourceSdkVer_TF2Classified)&&base&&ReadTimeValue(base,dos)&&dos.e_magic==IMAGE_DOS_SIGNATURE&&
         dos.e_lfanew>0&&dos.e_lfanew<=0x1000&&ReadTimeValue(base+dos.e_lfanew,nt)&&nt.Signature==IMAGE_NT_SIGNATURE&&
         nt.FileHeader.Machine==machine))return false;
    stamp=nt.FileHeader.TimeDateStamp;size=nt.OptionalHeader.SizeOfImage;
    return true;
}

struct ScanSection {
    DWORD rva;
    std::vector<unsigned char> bytes;
};
struct ScanResult {
    unsigned count = 0;
    std::vector<DWORD> first;
};

bool ReadExecutableSections(Address base, std::vector<ScanSection> &out) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS nt{};
    if (!ReadTimeValue(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000 ||
        !ReadTimeValue(base + dos.e_lfanew, nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.NumberOfSections == 0 || nt.FileHeader.NumberOfSections > 96) return false;

    const Address sectionTable = base + dos.e_lfanew + sizeof(DWORD) +
        sizeof(IMAGE_FILE_HEADER) + nt.FileHeader.SizeOfOptionalHeader;
    TimeReader reader;
    for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER sh{};
        if (!reader(sectionTable + i * sizeof(sh), &sh, sizeof(sh))) return false;
        if (!(sh.Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        const DWORD size = sh.Misc.VirtualSize ? sh.Misc.VirtualSize : sh.SizeOfRawData;
        if (!size || sh.VirtualAddress >= nt.OptionalHeader.SizeOfImage ||
            static_cast<std::uint64_t>(sh.VirtualAddress) + size > nt.OptionalHeader.SizeOfImage ||
            size > 0x4000000) continue;

        ScanSection section;
        section.rva = sh.VirtualAddress;
        section.bytes.resize(size);
        if (!reader(base + section.rva, section.bytes.data(), section.bytes.size())) continue;
        out.push_back(std::move(section));
    }
    return !out.empty();
}

bool InRange(std::size_t offset, std::size_t first, std::size_t last) {
    return offset >= first && offset <= last;
}

// Ignore values that are expected to move between linked engine builds:
// x64 RIP-relative displacements, relative branch displacements, and selected
// object-member offsets. The opcode and surrounding instruction sequence remain
// part of the signature.
bool ScanWildcard(bool audio, std::size_t index, std::size_t offset) {
    if (audio) {
        return index == 0 && InRange(offset, 8, 11); // RIP-relative movie-flag reference.
    }
    switch (index) {
    case 0: return InRange(offset, 3, 6) || InRange(offset, 16, 19) || offset == 24;
    case 1: return offset == 5 || InRange(offset, 10, 13) || InRange(offset, 17, 20) || InRange(offset, 24, 27);
    case 2: return offset == 5 || InRange(offset, 10, 13);
    case 3: return offset == 13 || InRange(offset, 7, 10) || offset == 17 ||
                   InRange(offset, 21, 24) || InRange(offset, 28, 31);
    case 4: return offset == 5; // Virtual call slot may differ between SDK branches.
    case 5: return InRange(offset, 4, 7) || InRange(offset, 19, 22);
    case 6: return InRange(offset, 4, 7);
    case 7: return InRange(offset, 4, 7);
    case 8: return InRange(offset, 3, 6);
    case 9: return InRange(offset, 3, 6) || InRange(offset, 19, 22) ||
                   InRange(offset, 27, 30) || offset == 35;
    default: return false;
    }
}

ScanResult ScanExecutablePattern(const std::vector<ScanSection> &sections,
                                 const advancedfx::CinematicTimeBuilds::Window &window,
                                 bool audio, std::size_t index) {
    ScanResult result;
    for (const ScanSection &section : sections) {
        if (section.bytes.size() < window.size) continue;
        const std::size_t last = section.bytes.size() - window.size;
        for (std::size_t at = 0; at <= last; ++at) {
            bool match = true;
            for (std::size_t j = 0; j < window.size; ++j) {
                if (!ScanWildcard(audio, index, j) && section.bytes[at + j] != window.bytes[j]) {
                    match = false;
                    break;
                }
            }
            if (!match) continue;
            ++result.count;
            if (result.first.size() < 8) result.first.push_back(section.rva + static_cast<DWORD>(at));
        }
    }
    return result;
}


#ifdef _WIN64
using DemoScaleGetter = float (*)(void *);
float HlaeDemoScaleGetter(void *player);
#else
using DemoScaleGetter = float (__thiscall *)(void *);
float __fastcall HlaeDemoScaleGetter(void *player, void *edx);
#endif
float CallOriginalDemoScaleGetter(void *player) {
    if (!g_TrueDemoScaleGetter) return 1.0f;
    return reinterpret_cast<DemoScaleGetter>(g_TrueDemoScaleGetter)(player);
}
#ifdef _WIN64
float HlaeDemoScaleGetter(void *player) {
#else
float __fastcall HlaeDemoScaleGetter(void *player, void *) {
#endif
    if (g_GlobalDemoTimescale.IsEnabled() &&
        player == g_CinematicDemoPlayer.load(std::memory_order_acquire))
        return g_GlobalDemoTimescale.GetScale();
    return CallOriginalDemoScaleGetter(player);
}

bool EnlistDetourThreads(std::vector<HANDLE> &threads) {
    if (DetourUpdateThread(GetCurrentThread()) != NO_ERROR) return false;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    if (!Thread32First(snapshot, &entry)) {
        CloseHandle(snapshot);
        return false;
    }
    const DWORD processId = GetCurrentProcessId(), currentThread = GetCurrentThreadId();
    do {
        if (entry.th32OwnerProcessID != processId || entry.th32ThreadID == currentThread) continue;
        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT |
            THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
        if (!thread) {
            if (GetLastError() == ERROR_INVALID_PARAMETER) continue;
            CloseHandle(snapshot);
            return false;
        }
        if (DetourUpdateThread(thread) != NO_ERROR) {
            CloseHandle(thread);
            CloseHandle(snapshot);
            return false;
        }
        threads.push_back(thread);
    } while (Thread32Next(snapshot, &entry));
    CloseHandle(snapshot);
    return true;
}

void CloseDetourThreads(std::vector<HANDLE> &threads) {
    for (HANDLE thread : threads) CloseHandle(thread);
    threads.clear();
}

bool InstallDemoScaleGetterHook(Address target) {
    if (g_DemoScaleGetterHookInstalled)
        return g_DemoScaleGetterTarget == target && g_TrueDemoScaleGetter != nullptr;

    g_TrueDemoScaleGetter = reinterpret_cast<PVOID>(target);
    LONG error = DetourTransactionBegin();
    if (error != NO_ERROR) return false;
    std::vector<HANDLE> threads;
    auto abort = [&]() {
        DetourTransactionAbort();
        CloseDetourThreads(threads);
        return false;
    };
    if (!EnlistDetourThreads(threads)) return abort();
    error = DetourAttach(&g_TrueDemoScaleGetter, reinterpret_cast<PVOID>(HlaeDemoScaleGetter));
    if (error != NO_ERROR) return abort();
    error = DetourTransactionCommit();
    CloseDetourThreads(threads);
    if (error != NO_ERROR) {
        g_TrueDemoScaleGetter = nullptr;
        return false;
    }
    g_DemoScaleGetterTarget = target;
    g_DemoScaleGetterHookInstalled = true;
    return true;
}

float CallOriginalAudioHostTime(void *self) {
    return g_TrueAudioHostTime ? g_TrueAudioHostTime(self) : 0.0f;
}

float CallOriginalAudioHostFrameTime(void *self) {
    return g_TrueAudioHostFrameTime ? g_TrueAudioHostFrameTime(self) : 0.0f;
}

#ifdef _WIN64
float HlaeAudioHostTime(void *self) {
#else
float __fastcall HlaeAudioHostTime(void *self, void *) {
#endif
    const DWORD frameThread = g_CinematicFrameThread.load(std::memory_order_acquire);
    const Address callSite = reinterpret_cast<Address>(_ReturnAddress());
    if (!g_GlobalDemoTimescale.IsEnabled() ||
        !g_MovieAudioHostTimeActive.load(std::memory_order_acquire) ||
        GetCurrentThreadId() == frameThread)
        return CallOriginalAudioHostTime(self);

    const Address learnedCaller =
        g_AudioSampleClockCallerFrame.load(std::memory_order_acquire);
    const Address knownCallSite = learnedCaller
        ? g_AudioSampleClockHostTimeCallSite.load(std::memory_order_relaxed) : 0;
    const std::uint64_t generation =
        g_MovieAudioHostTimeGeneration.load(std::memory_order_acquire);
    const float origin = g_MovieAudioHostTimeOrigin.load(std::memory_order_relaxed);
    const std::uint64_t elapsedNs =
        g_MovieAudioHostTimeElapsedNs.load(std::memory_order_relaxed);
    const float captureTime = origin +
        static_cast<float>(static_cast<double>(elapsedNs) / 1.0e9);

    auto &state = g_AudioHostTimeThreadState;
    if (state.generation != generation) {
        state.generation = generation;
        state.lastConsumedHostTime = origin;
        state.pending = false;
    }

    if (knownCallSite) {
        if (callSite != knownCallSite) {
            state.pending = false;
            return CallOriginalAudioHostTime(self);
        }

        state.pendingHostTime = captureTime;
        state.pending = true;
        return captureTime;
    }

    // Learn the GetSoundTime call site from its paired GetHostFrametime call.
    // On the asynchronous mixer thread this pair is the first clock read in
    // S_Update_Guts; other audio-system clock users stay on their native clock.
    PVOID frames[2] = {};
    if (CaptureStackBackTrace(0, 2, frames, nullptr) < 2) {
        state.pending = false;
        return CallOriginalAudioHostTime(self);
    }
    if (!state.pending) {
        state.pendingCallerFrame = reinterpret_cast<Address>(frames[1]);
        state.pendingHostTimeCallSite = callSite;
        state.pendingHostTime = captureTime;
        state.pending = true;
    }
    return CallOriginalAudioHostTime(self);
}

#ifdef _WIN64
float HlaeAudioHostFrameTime(void *self) {
#else
float __fastcall HlaeAudioHostFrameTime(void *self, void *) {
#endif
    const DWORD frameThread = g_CinematicFrameThread.load(std::memory_order_acquire);
    const Address callSite = reinterpret_cast<Address>(_ReturnAddress());
    if (!g_GlobalDemoTimescale.IsEnabled() ||
        !g_MovieAudioHostTimeActive.load(std::memory_order_acquire) ||
        GetCurrentThreadId() == frameThread)
        return CallOriginalAudioHostFrameTime(self);

    auto &state = g_AudioHostTimeThreadState;
    const Address learnedCaller =
        g_AudioSampleClockCallerFrame.load(std::memory_order_acquire);
    const Address knownCallSite = learnedCaller
        ? g_AudioSampleClockHostFrameTimeCallSite.load(std::memory_order_relaxed) : 0;

    if (knownCallSite) {
        if (callSite != knownCallSite || !state.pending)
            return CallOriginalAudioHostFrameTime(self);

        const float elapsed = state.pendingHostTime - state.lastConsumedHostTime;
        state.lastConsumedHostTime = state.pendingHostTime;
        state.pending = false;
        if (std::isfinite(elapsed) && elapsed > 0.0f && elapsed <= 10.0f)
            return elapsed;
        return CallOriginalAudioHostFrameTime(self);
    }

    if (!state.pending || !state.pendingCallerFrame)
        return CallOriginalAudioHostFrameTime(self);

    PVOID frames[2] = {};
    if (CaptureStackBackTrace(0, 2, frames, nullptr) < 2 ||
        reinterpret_cast<Address>(frames[1]) != state.pendingCallerFrame) {
        state.pending = false;
        return CallOriginalAudioHostFrameTime(self);
    }

    const float elapsed = state.pendingHostTime - state.lastConsumedHostTime;
    if (!std::isfinite(elapsed) || elapsed <= 0.0f || elapsed > 10.0f) {
        state.pending = false;
        return CallOriginalAudioHostFrameTime(self);
    }

    // Publish the exact two vtable call sites only after observing the pair
    // in one caller frame. This keeps all other ISoundServices users untouched.
    g_AudioSampleClockHostTimeCallSite.store(
        state.pendingHostTimeCallSite, std::memory_order_relaxed);
    g_AudioSampleClockHostFrameTimeCallSite.store(callSite, std::memory_order_relaxed);
    g_AudioSampleClockCallerFrame.store(
        state.pendingCallerFrame, std::memory_order_release);

    state.lastConsumedHostTime = state.pendingHostTime;
    state.pending = false;
    return elapsed;
}

bool InstallAudioHostTimeHook(Address target) {
    if (g_AudioHostTimeHookInstalled)
        return g_AudioHostTimeTarget == target && g_TrueAudioHostTime != nullptr;

    g_TrueAudioHostTime = reinterpret_cast<AudioHostTimeFn>(target);
    LONG error = DetourTransactionBegin();
    if (error != NO_ERROR) return false;
    std::vector<HANDLE> threads;
    auto abort = [&]() {
        DetourTransactionAbort();
        CloseDetourThreads(threads);
        return false;
    };
    if (!EnlistDetourThreads(threads)) return abort();
    error = DetourAttach(reinterpret_cast<PVOID*>(&g_TrueAudioHostTime),
        reinterpret_cast<PVOID>(HlaeAudioHostTime));
    if (error != NO_ERROR) return abort();
    error = DetourTransactionCommit();
    CloseDetourThreads(threads);
    if (error != NO_ERROR) {
        g_TrueAudioHostTime = nullptr;
        return false;
    }
    g_AudioHostTimeTarget = target;
    g_AudioHostTimeHookInstalled = true;
    return true;
}

bool InstallAudioHostFrameTimeHook(Address target) {
    if (g_AudioHostFrameTimeHookInstalled)
        return g_AudioHostFrameTimeTarget == target && g_TrueAudioHostFrameTime != nullptr;

    g_TrueAudioHostFrameTime = reinterpret_cast<AudioHostFrameTimeFn>(target);
    LONG error = DetourTransactionBegin();
    if (error != NO_ERROR) return false;
    std::vector<HANDLE> threads;
    auto abort = [&]() {
        DetourTransactionAbort();
        CloseDetourThreads(threads);
        return false;
    };
    if (!EnlistDetourThreads(threads)) return abort();
    error = DetourAttach(reinterpret_cast<PVOID*>(&g_TrueAudioHostFrameTime),
        reinterpret_cast<PVOID>(HlaeAudioHostFrameTime));
    if (error != NO_ERROR) return abort();
    error = DetourTransactionCommit();
    CloseDetourThreads(threads);
    if (error != NO_ERROR) {
        g_TrueAudioHostFrameTime = nullptr;
        return false;
    }
    g_AudioHostFrameTimeTarget = target;
    g_AudioHostFrameTimeHookInstalled = true;
    return true;
}

#ifdef _WIN64
void HlaeAudioClock(void *self, float realStep, float simulationStep) {
#else
void __fastcall HlaeAudioClock(void *self, void *edx, float realStep, float simulationStep) {
#endif
    g_AudioClockHookCalls.fetch_add(1, std::memory_order_relaxed);
    const TimeBuild *build = g_CinematicBuild;
    const Address base = g_CinematicEngineBase;
    if (build && g_GlobalDemoTimescale.IsEnabled() &&
        reinterpret_cast<Address>(_ReturnAddress()) == base + build->audioCallReturn) {
        using namespace advancedfx::CinematicTimeBuilds;
        g_AudioClockCallerMatches.fetch_add(1, std::memory_order_relaxed);
        AccumulateAudioStep(g_AudioClockCallerInputStepNs, simulationStep);

        bool movieAudioClockActive = false;
        TimeReader reader;
        unsigned char movie = 0;
        if (!reader(base + build->movieGlobal, &movie, 1)) {
            g_AudioClockMovieFlagReadFailures.fetch_add(1, std::memory_order_relaxed);
        } else if (!movie) {
            g_AudioClockMovieInactive.fetch_add(1, std::memory_order_relaxed);
        } else {
            std::uint64_t parent = 0;
            if (!ReadPointer(reader, *build, base + build->parentGlobal, parent) || !parent) {
                g_AudioClockMovieParentReadFailures.fetch_add(1, std::memory_order_relaxed);
            } else {
                float outputRate = 0.0f;
                if (!reader(static_cast<Address>(parent) + build->parentFloat, &outputRate, sizeof(outputRate))) {
                    g_AudioClockMovieRateReadFailures.fetch_add(1, std::memory_order_relaxed);
                } else {
                    g_AudioClockMovieRateReads.fetch_add(1, std::memory_order_relaxed);
                    AccumulateAudioStep(g_AudioClockMovieInputStepNs, simulationStep);
                    if (OrdinaryDemo(reader, *build, base)) {
                        g_AudioClockMovieMatches.fetch_add(1, std::memory_order_relaxed);
                        const float movieStep = advancedfx::GlobalDemoTimescale::FixedFrameSeconds(outputRate);
                        if (movieStep > 0.0f) {
                            if (!g_MovieAudioHostTimeActive.load(std::memory_order_acquire)) {
                                g_MovieAudioHostTimeOrigin.store(
                                    CallOriginalAudioHostTime(self), std::memory_order_relaxed);
                                g_MovieAudioHostTimeElapsedNs.store(0, std::memory_order_relaxed);
                                g_MovieAudioHostTimeGeneration.fetch_add(1, std::memory_order_release);
                            }
                            AccumulateAudioStep(g_MovieAudioHostTimeElapsedNs, movieStep);
                            g_MovieAudioHostTimeActive.store(true, std::memory_order_release);
                            simulationStep = movieStep;
                            movieAudioClockActive = true;
                        }
                    } else {
                        g_AudioClockMovieDemoRejected.fetch_add(1, std::memory_order_relaxed);
                    }
                    AccumulateAudioStep(g_AudioClockMovieOutputStepNs, simulationStep);
                }
            }
        }
        if (!movieAudioClockActive)
            g_MovieAudioHostTimeActive.store(false, std::memory_order_release);
        AccumulateAudioStep(g_AudioClockCallerOutputStepNs, simulationStep);
    }
#ifdef _WIN64
    g_TrueAudioClock(self, realStep, simulationStep);
#else
    g_TrueAudioClock(self, edx, realStep, simulationStep);
#endif
}

bool InstallAudioClockHook(Address target) {
    if (g_AudioClockHookInstalled)
        return g_AudioClockTarget == target && g_TrueAudioClock != nullptr;

    g_TrueAudioClock = reinterpret_cast<AudioClockFn>(target);
    LONG error = DetourTransactionBegin();
    if (error != NO_ERROR) return false;
    std::vector<HANDLE> threads;
    auto abort = [&]() {
        DetourTransactionAbort();
        CloseDetourThreads(threads);
        return false;
    };
    if (!EnlistDetourThreads(threads)) return abort();
    error = DetourAttach(reinterpret_cast<PVOID*>(&g_TrueAudioClock),
        reinterpret_cast<PVOID>(HlaeAudioClock));
    if (error != NO_ERROR) return abort();
    error = DetourTransactionCommit();
    CloseDetourThreads(threads);
    if (error != NO_ERROR) {
        g_TrueAudioClock = nullptr;
        return false;
    }
    g_AudioClockTarget = target;
    g_AudioClockHookInstalled = true;
    return true;
}

void RefreshCinematicDemoPlayer() {
    if (!g_GlobalDemoTimescale.IsEnabled() || !g_CinematicBuild || !g_CinematicEngineBase) return;
    TimeReader reader;
    if (advancedfx::CinematicTimeBuilds::OrdinaryDemo(reader, *g_CinematicBuild, g_CinematicEngineBase)) {
        std::uint64_t player = 0;
        if (advancedfx::CinematicTimeBuilds::ReadPointer(reader, *g_CinematicBuild,
            g_CinematicEngineBase + g_CinematicBuild->playerGlobal, player)) {
            g_CinematicDemoPlayer.store(reinterpret_cast<void*>(static_cast<Address>(player)),
                std::memory_order_release);
            return;
        }
    }
    g_CinematicDemoPlayer.store(nullptr, std::memory_order_release);
}


}
bool MirvTime_GlobalDemoTimescaleEnabled(){
    return g_GlobalDemoTimescale.IsEnabled();
}

void MirvTime_ScanGlobalDemoTimescale() {
    Address base = 0;
    std::uint32_t stamp = 0, imageSize = 0;
    if (!EngineIdentity(base, stamp, imageSize)) {
        Tier0_Warning("Global demo timescale scan: engine.dll identity unavailable (TF2/TF2C only).\n");
        return;
    }
#ifndef _WIN64
    Tier0_Warning("Global demo timescale scan currently has x64 reference signatures only.\n");
    return;
#else
    std::vector<ScanSection> sections;
    if (!ReadExecutableSections(base, sections)) {
        Tier0_Warning("Global demo timescale scan: could not read executable engine.dll sections.\n");
        return;
    }
    namespace B = advancedfx::CinematicTimeBuilds;
    const TimeBuild &reference = B::detail::kX64_2026_12;
    static const char *const timingNames[] = {
        "host timing / fixed-step setup",
        "ordinary-vs-Replay demo branch",
        "demo scale getter path",
        "mixer function entry",
        "mixer demo guard",
        "channel pitch multiply",
        "channel pitch restore",
        "channel pitch getter",
        "channel pitch-state getter",
        "movie audio-clock call site"
    };
    static const char *const audioNames[] = {
        "audio clock setter entry",
        "audio clock setter body",
        "audio clock getter body"
    };
    ScanResult timing[10], audio[3];
    for (std::size_t i = 0; i < 10; ++i)
        timing[i] = ScanExecutablePattern(sections, reference.windows[i], false, i);
    for (std::size_t i = 0; i < 3; ++i)
        audio[i] = ScanExecutablePattern(sections, reference.audioWindows[i], true, i);

    Tier0_Msg("Global demo timescale signature scan (read-only): engine.dll timestamp 0x%08x, image size 0x%x.\n",
        static_cast<unsigned>(stamp), static_cast<unsigned>(imageSize));
    Tier0_Msg("Scanned %u executable section(s); reference patterns are from TF2 x64 Dec 2026.\n",
        static_cast<unsigned>(sections.size()));
    auto print = [](const char *name, const ScanResult &result) {
        Tier0_Msg("  %-39s %u match(es)", name, result.count);
        for (DWORD rva : result.first) Tier0_Msg(" 0x%08x", static_cast<unsigned>(rva));
        if (result.count > result.first.size()) Tier0_Msg("  ...");
        Tier0_Msg("\n");
    };
    Tier0_Msg("Timing and mixer patterns:\n");
    for (std::size_t i = 0; i < 10; ++i) print(timingNames[i], timing[i]);
    Tier0_Msg("Audio-clock patterns:\n");
    for (std::size_t i = 0; i < 3; ++i) print(audioNames[i], audio[i]);

    // Resolve the references embedded in unique matches. These RVAs, not the
    // TF2 table values, establish which engine globals TF2C actually uses.
    auto resolveRipTarget = [&](const ScanResult &result, std::size_t displacementOffset,
                                std::size_t instructionEnd, std::uint32_t &targetRva) {
        if (result.count != 1) return false;
        std::int32_t displacement = 0;
        const DWORD matchRva = result.first[0];
        if (!ReadTimeValue(base + matchRva + displacementOffset, displacement)) return false;
        const std::int64_t target = static_cast<std::int64_t>(matchRva) +
            static_cast<std::int64_t>(instructionEnd) + displacement;
        if (target < 0 || target > 0xffffffffll) return false;
        targetRva = static_cast<std::uint32_t>(target);
        return true;
    };
    auto printRipTarget = [&](const char *name, const ScanResult &result,
                              std::size_t displacementOffset, std::size_t instructionEnd,
                              std::uint32_t &targetRva) {
        if (!resolveRipTarget(result, displacementOffset, instructionEnd, targetRva)) {
            Tier0_Msg("  %-39s unresolved (%u pattern matches)\n", name, result.count);
            return;
        }
        Tier0_Msg("  %-39s match 0x%08x -> global RVA 0x%08x\n",
            name, static_cast<unsigned>(result.first[0]), static_cast<unsigned>(targetRva));
    };
    std::uint32_t parentGlobalRva = 0, playerGlobalRva = 0, audioCellRva = 0, movieGlobalRva = 0;
    Tier0_Msg("Resolved RIP-relative globals:\n");
    printRipTarget("host_framerate ConVar parent", timing[0], 3, 7, parentGlobalRva);
    printRipTarget("active demo player pointer", timing[1], 17, 21, playerGlobalRva);
    printRipTarget("audio system object cell", timing[9], 3, 7, audioCellRva);
    printRipTarget("movie-active flag", audio[0], 8, 13, movieGlobalRva);

    // The host timing block contains a virtual call through the active demo
    // player's scale getter. Resolve that vtable slot from the actual matching
    // call site rather than assuming every similar call in engine.dll is relevant.
    DWORD scaleCallRva = 0;
    bool haveScaleCall = false;
    if (timing[0].count == 1 && timing[9].count == 1) {
        for (DWORD candidate : timing[2].first) {
            if (candidate > timing[0].first[0] && candidate < timing[9].first[0] &&
                (!haveScaleCall || candidate < scaleCallRva)) {
                scaleCallRva = candidate;
                haveScaleCall = true;
            }
        }
    }
    unsigned char scaleSlot = 0, playingSlot = 0;
    const bool haveScaleSlot = haveScaleCall &&
        ReadTimeValue(base + scaleCallRva + 5, scaleSlot);
    const bool havePlayingSlot = timing[1].count == 1 &&
        ReadTimeValue(base + timing[1].first[0] + 5, playingSlot);
    Tier0_Msg("Live interface layout (read-only; active demo player may be required):\n");
    if (haveScaleSlot) {
        Tier0_Msg("  demo scale virtual slot offset          +0x%02x (call RVA 0x%08x)\n",
            static_cast<unsigned>(scaleSlot), static_cast<unsigned>(scaleCallRva));
    } else {
        Tier0_Msg("  demo scale virtual slot offset          unresolved\n");
    }
    if (havePlayingSlot) {
        Tier0_Msg("  demo playing virtual slot offset        +0x%02x (call RVA 0x%08x)\n",
            static_cast<unsigned>(playingSlot), static_cast<unsigned>(timing[1].first[0]));
    } else {
        Tier0_Msg("  demo playing virtual slot offset        unresolved\n");
    }

    auto printFunctionRva = [&](const char *name, Address function) {
        if (function < base || function - base >= imageSize) {
            Tier0_Msg("  %-39s not inside engine.dll\n", name);
            return false;
        }
        Tier0_Msg("  %-39s RVA 0x%08x\n", name, static_cast<unsigned>(function - base));
        return true;
    };
    auto printGetterCandidates = [&](const char *name, const ScanResult &result, std::size_t offset) {
        Tier0_Msg("  %-39s", name);
        for (DWORD rva : result.first) {
            std::uint32_t field = 0;
            if (ReadTimeValue(base + rva + offset, field))
                Tier0_Msg(" 0x%08x:+0x%x", static_cast<unsigned>(rva), static_cast<unsigned>(field));
        }
        if (result.count > result.first.size()) Tier0_Msg(" ...");
        Tier0_Msg("\n");
    };

    Address demoPlayer = 0, demoVtable = 0;
    if (playerGlobalRva && ReadTimeValue(base + playerGlobalRva, demoPlayer) &&
        demoPlayer && ReadTimeValue(demoPlayer, demoVtable) &&
        printFunctionRva("ordinary demo vtable", demoVtable)) {
        if (haveScaleSlot) {
            Address scaleGetter = 0;
            if (ReadTimeValue(demoVtable + scaleSlot, scaleGetter) &&
                printFunctionRva("demo scale getter", scaleGetter)) {
                unsigned char getter[9]{};
                if (ReadTimeValue(scaleGetter, getter) &&
                    getter[0] == 0xf3 && getter[1] == 0x0f && getter[2] == 0x10 &&
                    getter[3] == 0x81 && getter[8] == 0xc3) {
                    std::uint32_t field = 0;
                    std::memcpy(&field, getter + 4, sizeof(field));
                    Tier0_Msg("  demo scale field offset                +0x%x\n", static_cast<unsigned>(field));
                } else {
                    Tier0_Msg("  demo scale getter layout                unrecognized\n");
                }
            } else {
                Tier0_Msg("  demo scale getter                       unreadable\n");
            }
        }
        Address playingGetter = 0;
        if (havePlayingSlot && ReadTimeValue(demoVtable + playingSlot, playingGetter) &&
            printFunctionRva("demo playing-state getter", playingGetter)) {
            unsigned char getter[8]{};
            std::uint32_t field = 0;
            if (ReadTimeValue(playingGetter, getter) &&
                getter[0] == 0x0f && getter[1] == 0xb6 && getter[2] == 0x81 &&
                getter[7] == 0xc3) {
                std::memcpy(&field, getter + 3, sizeof(field));
                Tier0_Msg("  demo playing-flag field offset          +0x%x\n", static_cast<unsigned>(field));
            } else if (getter[0] == 0x8a && getter[1] == 0x81 && getter[6] == 0xc3) {
                std::memcpy(&field, getter + 2, sizeof(field));
                Tier0_Msg("  demo playing-flag field offset          +0x%x\n", static_cast<unsigned>(field));
            } else {
                Tier0_Msg("  demo playing-flag getter layout          unrecognized\n");
            }
        }
    } else {
        Tier0_Msg("  ordinary demo player/vtable              unavailable (load or play a demo to resolve it)\n");
        printGetterCandidates("scale getter field candidates", timing[7], 4);
        printGetterCandidates("playing flag field candidates", timing[8], 3);
    }

    Address audioObject = 0, audioVtable = 0;
    if (audioCellRva && ReadTimeValue(base + audioCellRva, audioObject) &&
        audioObject && ReadTimeValue(audioObject, audioVtable) &&
        printFunctionRva("audio system vtable", audioVtable)) {
        Address audioGetter = 0, audioSetter = 0;
        if (ReadTimeValue(audioVtable + reference.audioGetSlot, audioGetter))
            printFunctionRva("audio clock getter", audioGetter);
        if (ReadTimeValue(audioVtable + reference.audioSetSlot, audioSetter))
            printFunctionRva("audio clock setter", audioSetter);
    } else {
        Tier0_Msg("  audio system object/vtable               unavailable\n");
    }

    // Candidate branch RVAs and actual stock displacements are reported separately.
    // Nothing in this scan path modifies engine memory.
    for (DWORD rva : timing[2].first) {
        unsigned char branch[6]{};
        if (rva >= 6 && ReadTimeValue(base + rva - 6, branch) &&
            branch[0] == 0x0f && branch[1] == 0x85) {
            std::int32_t displacement = 0;
            std::memcpy(&displacement, branch + 2, sizeof(displacement));
            Tier0_Msg("  fixed-frame branch candidate RVA 0x%08x, displacement 0x%08x, target RVA 0x%08x\n",
                static_cast<unsigned>(rva - 6), static_cast<unsigned>(displacement),
                static_cast<unsigned>(static_cast<std::int64_t>(rva) + displacement));
        }
    }
    for (DWORD rva : timing[4].first) {
        unsigned char branch[2]{};
        if (rva >= 2 && ReadTimeValue(base + rva - 2, branch) &&
            branch[0] == 0x75)
            Tier0_Msg("  mixer branch candidate RVA 0x%08x, displacement 0x%02x\n",
                static_cast<unsigned>(rva - 2), static_cast<unsigned>(branch[1]));
    }
    Tier0_Msg("Scan only: no hooks installed and no engine memory modified.\n");
#endif
}


const char *MirvTime_GlobalDemoTimescaleStatus() {
    if (g_GlobalDemoTimescale.IsEnabled()) {
        std::snprintf(g_CinematicStatusText, sizeof(g_CinematicStatusText),
            "Enabled: scale %.6g; calls/caller %llu/%llu; movie flag fail/off %llu/%llu, parent/fps fail %llu/%llu; rate/demo %llu/%llu (demo skip %llu); step all %.3f/%.3f, movie %.3f/%.3f s.",
            static_cast<double>(g_GlobalDemoTimescale.GetScale()),
            static_cast<unsigned long long>(g_AudioClockHookCalls.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockCallerMatches.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockMovieFlagReadFailures.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockMovieInactive.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockMovieParentReadFailures.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockMovieRateReadFailures.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockMovieRateReads.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockMovieMatches.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_AudioClockMovieDemoRejected.load(std::memory_order_relaxed)),
            static_cast<double>(g_AudioClockCallerInputStepNs.load(std::memory_order_relaxed)) / 1.0e9,
            static_cast<double>(g_AudioClockCallerOutputStepNs.load(std::memory_order_relaxed)) / 1.0e9,
            static_cast<double>(g_AudioClockMovieInputStepNs.load(std::memory_order_relaxed)) / 1.0e9,
            static_cast<double>(g_AudioClockMovieOutputStepNs.load(std::memory_order_relaxed)) / 1.0e9);
        return g_CinematicStatusText;
    }
    return g_CinematicStatus.load();
}
bool MirvTime_SetGlobalDemoTimescaleEnabled(bool enabled) {
    namespace B = advancedfx::CinematicTimeBuilds;
    auto fail = [](const char *why) { g_CinematicStatus = why; return false; };
    const bool previous = g_GlobalDemoTimescale.IsEnabled();
    if (previous == enabled) return true;
    if (!g_CinematicFrameThread.load() || GetCurrentThreadId() != g_CinematicFrameThread.load() ||
        g_AfxStreams.IsRecording())
        return fail("Stop recording and invoke enable/disable on the engine frame thread.");

    Address base = 0;
    std::uint32_t stamp = 0, size = 0;
    if (!EngineIdentity(base, stamp, size))
        return fail("Unavailable: this experiment requires TF2 or TF2C and a verified engine.dll.");

    const TimeBuild *build = B::Find(sizeof(void*) == 8, stamp, size);
    const bool imageSizeCandidate = !build;
    if (!build) build = B::FindByImageSize(sizeof(void*) == 8, size);
    if (!build) {
        std::snprintf(g_CinematicStatusText, sizeof(g_CinematicStatusText),
            "Unsupported engine.dll build (%s, timestamp 0x%08x, image size 0x%x); no code was patched.",
            sizeof(void*) == 8 ? "x64" : "x86", static_cast<unsigned>(stamp), static_cast<unsigned>(size));
        return fail(g_CinematicStatusText);
    }

    TimeReader reader;
    if (g_AudioClockHookInstalled && g_AudioClockTarget != base + build->audioSetter)
        return fail("The installed movie audio-clock hook belongs to a different engine image; restart the game.");
    if (g_DemoScaleGetterHookInstalled && g_DemoScaleGetterTarget != base + build->scaleGetter)
        return fail("The installed demo-scale getter hook belongs to a different engine image; restart the game.");
    if (previous) {
        if (g_CinematicBuild != build || g_CinematicEngineBase != base)
            return fail("The active engine layout changed; restart the game before disabling this hook.");
        if (!B::VerifyTimePaths(reader, *build, base, true, g_DemoScaleGetterHookInstalled))
            return fail("Enabled timing/mixer bytes changed; refusing to restore unverified code.");
    } else {
        if (!B::VerifyTimePaths(reader, *build, base, false, g_DemoScaleGetterHookInstalled))
            return fail("Timing/mixer bytes differ from the verified engine layout; nothing was changed.");
        if (enabled && (!B::OrdinaryDemo(reader, *build, base) || !g_VEngineClient ||
            !g_VEngineClient->IsPlayingDemo() || g_VEngineClient->IsSkippingDemo()))
            return fail("Load and play an ordinary demo before enabling the global demo timescale.");
    }

    float initialScale = 1.0f;
    std::uint64_t playerAddress = 0;
    if (!enabled && g_VEngineClient && g_VEngineClient->IsPlayingDemo()) {
        // Preserve playback continuity when returning control to the engine.
        // The ordinary player and float field are verified against this build
        // before copying HLAE's final scale into the native player object.
        if (!B::ReadPointer(reader, *build, base + build->playerGlobal, playerAddress))
            return fail("Could not read the active demo player while disabling.");
        if (playerAddress) {
            std::uint64_t vtable = 0, scaleMethod = 0;
            if (!B::ReadPointer(reader, *build, static_cast<Address>(playerAddress), vtable) ||
                vtable != base + build->demoVtable ||
                !B::ReadPointer(reader, *build, vtable + build->scaleSlot, scaleMethod) ||
                scaleMethod != base + build->scaleGetter)
                return fail("The active demo player no longer matches the verified ordinary-player layout.");
            const float finalScale = g_GlobalDemoTimescale.GetScale();
            if (!WriteTimeValue(static_cast<Address>(playerAddress) + build->playingOffset + 8u, finalScale))
                return fail("Could not preserve HLAE's final scale in the native demo player.");
        }
    }
    if (enabled) {
        if (!B::ReadPointer(reader, *build, base + build->playerGlobal, playerAddress) || !playerAddress)
            return fail("The ordinary demo player pointer is unavailable.");
        // The field offset is part of the verified getter signature/layout.
        // Read the initial value directly; do not call the native getter as a
        // source of truth for HLAE's controller.
        if (!ReadTimeValue(static_cast<Address>(playerAddress) + build->playingOffset + 8u, initialScale))
            return fail("The ordinary demo scale field is unreadable.");
        if (!advancedfx::GlobalDemoTimescale::ValidScale(initialScale))
            initialScale = 1.0f;

        g_CinematicBuild = build;
        g_CinematicEngineBase = base;
        if (!InstallDemoScaleGetterHook(base + build->scaleGetter))
            return fail("Could not safely install the verified demo-scale getter detour.");
        if (!B::VerifyTimePaths(reader, *build, base, false, true))
            return fail("The scale getter detour changed more code than expected; timing branches were not patched.");
        if (!B::VerifyAudioClock(reader, *build, base,
            g_AudioClockHookInstalled, g_AudioHostFrameTimeHookInstalled))
            return fail("Movie audio-clock object/vtable/code does not match the verified engine layout.");
        Address audioHostTimeTarget = 0;
        if (!B::ReadAudioHostTimeTarget(reader, *build, base, audioHostTimeTarget))
            return fail("Movie audio host-time getter does not match the verified engine image.");
        if (g_AudioHostTimeHookInstalled && g_AudioHostTimeTarget != audioHostTimeTarget)
            return fail("The installed movie audio host-time hook belongs to a different engine image; restart the game.");
        if (g_AudioHostFrameTimeHookInstalled && g_AudioHostFrameTimeTarget != base + build->audioGetter)
            return fail("The installed movie audio frame-time hook belongs to a different engine image; restart the game.");
        if (!InstallAudioHostTimeHook(audioHostTimeTarget))
            return fail("Could not safely install the verified movie audio host-time detour.");
        if (!InstallAudioHostFrameTimeHook(base + build->audioGetter))
            return fail("Could not safely install the verified movie audio frame-time detour.");
        if (!InstallAudioClockHook(base + build->audioSetter))
            return fail("Could not safely install the verified movie audio-clock detour.");
    }

    auto *fixed = reinterpret_cast<void*>(B::FixedField(*build, base));
    auto *mix = reinterpret_cast<volatile char*>(B::MixField(*build, base));
    DWORD fixedProtect = 0, mixProtect = 0, ignored = 0;
    if (!VirtualProtect(fixed, 4, PAGE_EXECUTE_READWRITE, &fixedProtect))
        return fail("Fixed-frame timing page protection failed.");
    if (!VirtualProtect(const_cast<char*>(mix), 1, PAGE_EXECUTE_READWRITE, &mixProtect)) {
        VirtualProtect(fixed, 4, fixedProtect, &ignored);
        return fail("Mixer timing page protection failed.");
    }
    if (!B::VerifyTimePaths(reader, *build, base, previous, g_DemoScaleGetterHookInstalled)) {
        VirtualProtect(const_cast<char*>(mix), 1, mixProtect, &ignored);
        VirtualProtect(fixed, 4, fixedProtect, &ignored);
        return fail("Native timing/mixer instructions changed before publication.");
    }

    const std::uint32_t displacement = B::FixedDisp(*build, enabled);
    std::memcpy(fixed, &displacement, sizeof(displacement));
    _InterlockedExchange8(mix, static_cast<char>(B::MixDisp(*build, enabled)));
    const bool fixedFlushed = FlushInstructionCache(GetCurrentProcess(), fixed, 4) != 0;
    const bool mixFlushed = FlushInstructionCache(GetCurrentProcess(), const_cast<char*>(mix), 1) != 0;
    const bool fixedRestored = VirtualProtect(fixed, 4, fixedProtect, &ignored) != 0;
    const bool mixRestored = VirtualProtect(const_cast<char*>(mix), 1, mixProtect, &ignored) != 0;

    if (enabled) {
        g_CinematicBuild = build;
        g_CinematicEngineBase = base;
        g_CinematicDemoPlayer.store(reinterpret_cast<void*>(static_cast<Address>(playerAddress)),
            std::memory_order_release);
        g_GlobalDemoTimescale.SetScale(initialScale);
        g_AudioClockHookCalls.store(0, std::memory_order_relaxed);
        g_AudioClockMovieMatches.store(0, std::memory_order_relaxed);
        g_GlobalDemoTimescale.SetEnabled(true);
        g_CinematicStatus = "Enabled: HLAE owns demo scale and fixed-rate movie audio timing; engine performs channel mixing.";
    } else {
        g_GlobalDemoTimescale.SetEnabled(false);
        g_CinematicDemoPlayer.store(nullptr, std::memory_order_release);
        g_CinematicStatus = "Disabled: getter is pass-through and stock timing/mixer branches are restored.";
    }

    if (!(fixedFlushed && mixFlushed && fixedRestored && mixRestored))
        g_CinematicStatus = "Timing mode changed; instruction-cache or page-protection restoration reported a warning.";
    else if (imageSizeCandidate && enabled)
        g_CinematicStatus = "Enabled on an unknown timestamp candidate after byte and runtime-layout verification.";
    return true;
}
bool MirvTime_SetDemoPlaybackScale(double scale) {
    if (!std::isfinite(scale) || scale < 0.0) return false;
    if (g_GlobalDemoTimescale.IsEnabled()) return g_GlobalDemoTimescale.SetScale(scale);
    if (!g_VEngineClient) return false;
    char command[80];
    std::snprintf(command, sizeof(command), "demo_timescale %.7g", scale);
    g_VEngineClient->ClientCmd_Unrestricted(command);
    return true;
}
double MirvTime_GetDemoPlaybackScale() {
    if (g_GlobalDemoTimescale.IsEnabled()) return static_cast<double>(g_GlobalDemoTimescale.GetScale());
    if (g_VEngineClient && g_VEngineClient->IsPlayingDemo())
        if (auto *demo = g_VEngineClient->GetDemoInfoEx()) return demo->GetDemoPlaybackTimeScale();
    return 1.0;
}



void CMirvTime::SetMode(TimeMode value)
{
	m_TimeMode = value;
}

CMirvTime::TimeMode CMirvTime::GetMode()
{
	return m_TimeMode;
}

bool CMirvTime::IsPaused()
{
	return m_IsPaused;
}

float CMirvTime::GetTime()
{
	return m_PausedTime + GetCurTime();
}


float CMirvTime::GetPausedTime()
{
	return m_PausedTime;
}

void CMirvTime::SetPausedTime(float value)
{
	m_PausedTime = value;
}


float CMirvTime::GetAbsoluteFrameTime()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->absoluteframetime_get();
	}

	return 0.0f;
}

int CMirvTime::GetFrameCount()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->framecount_get();
	}

	return 0;
}

float CMirvTime::GetCurTime()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->curtime_get();
	}

	return 0.0f;
}

float CMirvTime::GetFrameTime()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->frametime_get();
	}

	return 0.0f;
}


void CMirvTime::OnFrameRenderStart()
{
    g_CinematicFrameThread=GetCurrentThreadId();
    RefreshCinematicDemoPlayer();
	m_IsPaused = 0 == GetFrameTime();
	m_DrivingByFps = false;

	if (TimeMode_ResumePaused == m_TimeMode && m_IsPaused) m_PausedTime += GetAbsoluteFrameTime();

	//

	if (m_DriveTimeEnabled)
	{
		if (nullptr == m_HostFrameRate) m_HostFrameRate = new WrpConVarRef("host_framerate");

		float hostFrameRate = m_HostFrameRate->GetFloat();
		
		if(hostFrameRate)
		{
			if (m_FirstDriveFps)
			{
				m_FirstDriveFps = false;
				m_FirstFps = m_HostFrameRate->GetFloat();
			}

			float targetVal = m_FirstFps / m_DriveTimeFactor;
			m_HostFrameRate->SetValue(targetVal);

			m_DrivingByFps = true;

#ifndef _WIN64
			if (csgo_SndMixTimeScalePatch_enable)
			{
				if (m_FirstDriveMirvSndTimeScale)
				{
					m_FirstDriveMirvSndTimeScale = false;
					m_FirstMirvSndTimeScale = csgo_SndMixTimeScalePatch_value;
				}

				csgo_SndMixTimeScalePatch_value = m_FirstMirvSndTimeScale * m_DriveTimeFactor;
			}
#endif //#ifndef _WIN64
		}
		else
		{
			float demoTimeScale = static_cast<float>(MirvTime_GetDemoPlaybackScale());

			if (m_FirstDriveScale)
			{
				m_FirstDriveScale = false;
				m_FirstTimescale = demoTimeScale;
			}

			float targetVal = m_FirstTimescale * m_DriveTimeFactor;

			if (demoTimeScale != targetVal && g_VEngineClient)
			{
				MirvTime_SetDemoPlaybackScale(targetVal);
			}

		}
	}
}

void CMirvTime::OnLevelInitPreEntity()
{
	m_PausedTime = 0;
}

void CMirvTime::SetDriveTimeEnabled(bool value)
{
	if (value != m_DriveTimeEnabled)
	{
		if (m_DriveTimeEnabled)
		{
			if (nullptr == m_HostFrameRate) m_HostFrameRate = new WrpConVarRef("host_framerate");

			float hostFrameRate = m_HostFrameRate->GetFloat();

			if (hostFrameRate)
			{
				if (!m_FirstDriveFps)
				{
					m_HostFrameRate->SetValue(m_FirstFps);

#ifndef _WIN64
					if (csgo_SndMixTimeScalePatch_enable)
					{
						if (!m_FirstDriveMirvSndTimeScale) csgo_SndMixTimeScalePatch_value = 1;
					}
#endif //#ifndef _WIN64
				}
			}
			else if(m_FirstDriveScale)
			{
				if (g_VEngineClient)
				{
					MirvTime_SetDemoPlaybackScale(m_FirstTimescale);
				}
			}
		}
		m_DriveTimeEnabled = value;
		if (!value)
		{
			m_FirstDriveScale = true;
			m_FirstDriveFps = true;
			m_FirstDriveMirvSndTimeScale = true;
			m_DrivingByFps = false;
		}
	}
}
