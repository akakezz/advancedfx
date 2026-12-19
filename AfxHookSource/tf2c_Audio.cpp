#include "stdafx.h"

#include "tf2c_Audio.h"

#include "MirvWav.h"
#include "addresses.h"
#include "WrpConsole.h"
#include <shared/AfxDetours.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#ifdef _WIN64
namespace {
using Address = std::uintptr_t;

// Exact TF2C x64 engine build supplied and inspected for this experiment.
constexpr std::uint32_t kEngineTimeStamp = 0x6b170455;
constexpr std::uint32_t kEngineImageSize = 0x802000;
constexpr Address kAudioXAudio2VtableRva = 0x3d6690;
constexpr Address kAudioXAudio2TransferRva = 0x283a20;
constexpr Address kSourceVoiceOffset = 0x30;
// The engine's calls match IXAudio2SourceVoice: Start=19, Stop=20, SubmitSourceBuffer=21.
// IXAudio2Voice::GetVoiceDetails is the first base-interface method, at slot 0.
constexpr std::size_t kSourceVoiceGetDetailsSlot = 0;
constexpr std::size_t kSourceVoiceSubmitSlot = 21;
constexpr std::size_t kSourceVoiceVtableEntries = 29;

struct VoiceDetails {
	std::uint32_t CreationFlags;
	std::uint32_t ActiveFlags;
	std::uint32_t InputChannels;
	std::uint32_t InputSampleRate;
};
static_assert(sizeof(VoiceDetails) == 16, "Unexpected XAudio2 voice details layout");

// XAUDIO2_BUFFER layout on x64. PlayBegin and PlayLength are sample frames.
struct XAudioBuffer {
	std::uint32_t Flags;
	std::uint32_t AudioBytes;
	const BYTE * pAudioData;
	std::uint32_t PlayBegin;
	std::uint32_t PlayLength;
	std::uint32_t LoopBegin;
	std::uint32_t LoopLength;
	std::uint32_t LoopCount;
	void * pContext;
};
static_assert(sizeof(XAudioBuffer) == 48, "Unexpected XAUDIO2_BUFFER layout");

using TransferSamplesFn = void (*)(void * self, int format, const void * input);
using GetVoiceDetailsFn = void (*)(void * voice, VoiceDetails * details);
using SubmitSourceBufferFn = HRESULT (*)(void * voice, const XAudioBuffer * buffer, const void * bufferWma);

Address g_EngineBase = 0;
TransferSamplesFn g_OriginalTransferSamples = nullptr;
std::atomic<bool> g_TransferHookInstalled{false};
std::atomic<bool> g_Recording{false};
std::atomic<void *> g_SourceVoice{nullptr};
std::atomic<SubmitSourceBufferFn> g_OriginalSubmitSourceBuffer{nullptr};
std::atomic<std::uint32_t> g_Channels{0};
std::atomic<std::uint32_t> g_SampleRate{0};
std::atomic<std::uint64_t> g_TransferCalls{0};
std::atomic<std::uint64_t> g_VoiceHookAttempts{0};
std::atomic<std::uint64_t> g_VoiceHookFailures{0};
std::atomic<std::uint32_t> g_VoiceHookFailureStage{0};
std::atomic<std::uint64_t> g_BuffersSeen{0};
std::atomic<std::uint64_t> g_BuffersWritten{0};
std::atomic<std::uint64_t> g_FramesWritten{0};
std::atomic<std::uint64_t> g_InvalidBuffers{0};
std::atomic<bool> g_WriteFailed{false};
std::mutex g_VtableMutex;
std::mutex g_WriterMutex;
std::vector<std::unique_ptr<void * []>> g_ShadowVtables;
std::wstring g_TakeDirectory;
std::unique_ptr<CMirvWav> g_Wav;

HRESULT WINAPI SubmitSourceBufferHook(void * voice, const XAudioBuffer * buffer, const void * bufferWma);

bool IsExecutableAddress(const void * address) {
	if (!address) return false;
	MEMORY_BASIC_INFORMATION info{};
	if (!VirtualQuery(address, &info, sizeof(info))) return false;
	if (info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
	const DWORD protection = info.Protect & 0xff;
	return PAGE_EXECUTE == protection || PAGE_EXECUTE_READ == protection ||
		PAGE_EXECUTE_READWRITE == protection || PAGE_EXECUTE_WRITECOPY == protection;
}

bool GetExactEngine(Address & base) {
	base = reinterpret_cast<Address>(GetModuleHandleA("engine.dll"));
	if (!base) return false;

	IMAGE_DOS_HEADER dos{};
	SIZE_T read = 0;
	if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(base), &dos, sizeof(dos), &read) ||
		read != sizeof(dos) || IMAGE_DOS_SIGNATURE != dos.e_magic || dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000)
		return false;

	IMAGE_NT_HEADERS64 nt{};
	if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(base + dos.e_lfanew), &nt, sizeof(nt), &read) ||
		read != sizeof(nt) || IMAGE_NT_SIGNATURE != nt.Signature ||
		IMAGE_FILE_MACHINE_AMD64 != nt.FileHeader.Machine ||
		kEngineTimeStamp != nt.FileHeader.TimeDateStamp || kEngineImageSize != nt.OptionalHeader.SizeOfImage)
		return false;

	return true;
}

bool InstallSourceVoiceHook(void * voice) {
	if (!voice) {
		g_VoiceHookFailureStage.store(1, std::memory_order_relaxed);
		return false;
	}
	std::lock_guard<std::mutex> lock(g_VtableMutex);
	void ** originalVtable = *reinterpret_cast<void ***>(voice);
	if (g_SourceVoice.load(std::memory_order_acquire) == voice && originalVtable &&
		originalVtable[kSourceVoiceSubmitSlot] == reinterpret_cast<void *>(SubmitSourceBufferHook))
		return true;
	if (!originalVtable || !IsExecutableAddress(originalVtable[kSourceVoiceGetDetailsSlot]) ||
		!IsExecutableAddress(originalVtable[kSourceVoiceSubmitSlot])) {
		g_VoiceHookFailureStage.store(2, std::memory_order_relaxed);
		return false;
	}

	VoiceDetails details{};
	auto getDetails = reinterpret_cast<GetVoiceDetailsFn>(originalVtable[kSourceVoiceGetDetailsSlot]);
	getDetails(voice, &details);
	// Keep the raw result for diagnostics even when the values fail validation.
	g_Channels.store(details.InputChannels, std::memory_order_release);
	g_SampleRate.store(details.InputSampleRate, std::memory_order_release);
	if (0 == details.InputChannels || details.InputChannels > 8 ||
		8000 > details.InputSampleRate || details.InputSampleRate > 192000) {
		g_VoiceHookFailureStage.store(3, std::memory_order_relaxed);
		return false;
	}

	auto originalSubmit = reinterpret_cast<SubmitSourceBufferFn>(originalVtable[kSourceVoiceSubmitSlot]);
	auto shadow = std::unique_ptr<void * []>(new (std::nothrow) void *[kSourceVoiceVtableEntries]);
	if (!shadow) {
		g_VoiceHookFailureStage.store(4, std::memory_order_relaxed);
		return false;
	}
	std::memcpy(shadow.get(), originalVtable, sizeof(void *) * kSourceVoiceVtableEntries);
	shadow[kSourceVoiceSubmitSlot] = reinterpret_cast<void *>(SubmitSourceBufferHook);

	DWORD oldProtection = 0;
	if (!VirtualProtect(voice, sizeof(void *), PAGE_READWRITE, &oldProtection)) {
		g_VoiceHookFailureStage.store(5, std::memory_order_relaxed);
		return false;
	}
	void ** shadowVtable = shadow.get();
	g_ShadowVtables.emplace_back(std::move(shadow));
	InterlockedExchangePointer(reinterpret_cast<PVOID volatile *>(voice), shadowVtable);
	DWORD ignored = 0;
	VirtualProtect(voice, sizeof(void *), oldProtection, &ignored);

	g_Channels.store(details.InputChannels, std::memory_order_release);
	g_SampleRate.store(details.InputSampleRate, std::memory_order_release);
	g_OriginalSubmitSourceBuffer.store(originalSubmit, std::memory_order_release);
	g_SourceVoice.store(voice, std::memory_order_release);
	return true;
}

void CaptureSubmittedPcm(const XAudioBuffer * buffer) {
	if (!buffer || !buffer->pAudioData || g_WriteFailed.load(std::memory_order_relaxed)) {
		g_InvalidBuffers.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	const std::uint32_t channels = g_Channels.load(std::memory_order_acquire);
	const std::uint32_t sampleRate = g_SampleRate.load(std::memory_order_acquire);
	if (!channels || !sampleRate) {
		g_InvalidBuffers.fetch_add(1, std::memory_order_relaxed);
		return;
	}

	const std::uint32_t bytesPerFrame = channels * sizeof(std::int16_t);
	if (!bytesPerFrame || buffer->AudioBytes % bytesPerFrame) {
		g_InvalidBuffers.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	const std::uint32_t availableFrames = buffer->AudioBytes / bytesPerFrame;
	if (buffer->PlayBegin > availableFrames) {
		g_InvalidBuffers.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	const std::uint32_t frames = buffer->PlayLength ? buffer->PlayLength : availableFrames - buffer->PlayBegin;
	if (!frames || frames > availableFrames - buffer->PlayBegin) {
		g_InvalidBuffers.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	const std::size_t sampleCount = static_cast<std::size_t>(frames) * channels;
	const auto * samples = reinterpret_cast<const WORD *>(buffer->pAudioData) +
		static_cast<std::size_t>(buffer->PlayBegin) * channels;

	std::lock_guard<std::mutex> lock(g_WriterMutex);
	if (!g_Recording.load(std::memory_order_acquire)) return;
	if (!g_Wav) {
		std::wstring path = g_TakeDirectory;
		path += L"\\audio.wav";
		g_Wav.reset(new CMirvWav(path.c_str(), static_cast<int>(channels), sampleRate));
		if (!g_Wav->IsOpen()) {
			g_Wav.reset();
			g_WriteFailed.store(true, std::memory_order_release);
			Tier0_Warning("TF2C PCM capture: could not create audio.wav.\n");
			return;
		}
	}

	if (!g_Wav->AppendInterleaved(samples, sampleCount)) {
		g_WriteFailed.store(true, std::memory_order_release);
		Tier0_Warning("TF2C PCM capture: failed writing a PCM block; stopping WAV capture.\n");
		return;
	}
	g_BuffersWritten.fetch_add(1, std::memory_order_relaxed);
	g_FramesWritten.fetch_add(frames, std::memory_order_relaxed);
}

HRESULT WINAPI SubmitSourceBufferHook(void * voice, const XAudioBuffer * buffer, const void * bufferWma) {
	auto original = g_OriginalSubmitSourceBuffer.load(std::memory_order_acquire);
	if (!original) return E_FAIL;
	const HRESULT result = original(voice, buffer, bufferWma);
	if (SUCCEEDED(result) && g_Recording.load(std::memory_order_acquire) &&
		voice == g_SourceVoice.load(std::memory_order_acquire)) {
		g_BuffersSeen.fetch_add(1, std::memory_order_relaxed);
		if (nullptr == bufferWma)
			CaptureSubmittedPcm(buffer);
		else
			g_InvalidBuffers.fetch_add(1, std::memory_order_relaxed);
	}
	return result;
}

void TransferSamplesHook(void * self, int format, const void * input) {
	if (g_Recording.load(std::memory_order_acquire)) {
		g_TransferCalls.fetch_add(1, std::memory_order_relaxed);
		if (self && *reinterpret_cast<void ***>(self) == reinterpret_cast<void **>(g_EngineBase + kAudioXAudio2VtableRva)) {
			void * voice = *reinterpret_cast<void **>(static_cast<BYTE *>(self) + kSourceVoiceOffset);
			if (voice) {
				void ** voiceVtable = *reinterpret_cast<void ***>(voice);
				if (voiceVtable && voiceVtable[kSourceVoiceSubmitSlot] != reinterpret_cast<void *>(SubmitSourceBufferHook)) {
					g_VoiceHookAttempts.fetch_add(1, std::memory_order_relaxed);
					if (!InstallSourceVoiceHook(voice))
						g_VoiceHookFailures.fetch_add(1, std::memory_order_relaxed);
				}
			}
		}
	}
	g_OriginalTransferSamples(self, format, input);
}

bool InstallTransferSamplesHook() {
	if (g_TransferHookInstalled.load(std::memory_order_acquire)) return true;
	Address base = 0;
	if (!GetExactEngine(base)) return false;

	void ** vtable = reinterpret_cast<void **>(base + kAudioXAudio2VtableRva);
	if (vtable[0] != reinterpret_cast<void *>(base + 0x282f40) ||
		vtable[1] != reinterpret_cast<void *>(base + kAudioXAudio2TransferRva))
		return false;

	static constexpr std::array<BYTE, 25> prologue = {
		0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,
		0x57,0x48,0x83,0xec,0x60,0x48,0x8b,0xd9,0x49,0x8b,
		0xf8,0x48,0x8b,0x49,0x30
	};
	if (0 != std::memcmp(reinterpret_cast<const void *>(base + kAudioXAudio2TransferRva), prologue.data(), prologue.size()))
		return false;

	g_EngineBase = base;
	g_OriginalTransferSamples = reinterpret_cast<TransferSamplesFn>(base + kAudioXAudio2TransferRva);
	LONG error = DetourTransactionBegin();
	if (NO_ERROR != error) { g_OriginalTransferSamples = nullptr; g_EngineBase = 0; return false; }
	error = DetourUpdateThread(GetCurrentThread());
	if (NO_ERROR == error)
		error = DetourAttach(reinterpret_cast<PVOID *>(&g_OriginalTransferSamples), reinterpret_cast<PVOID>(TransferSamplesHook));
	if (NO_ERROR != error) {
		DetourTransactionAbort();
		g_OriginalTransferSamples = nullptr;
		g_EngineBase = 0;
		return false;
	}
	error = DetourTransactionCommit();
	if (NO_ERROR != error) {
		g_OriginalTransferSamples = nullptr;
		g_EngineBase = 0;
		return false;
	}
	g_TransferHookInstalled.store(true, std::memory_order_release);
	return true;
}
} // namespace
#endif // _WIN64

bool tf2c_Audio_StartRecording(const wchar_t * takeDir) {
#ifdef _WIN64
	if (g_SourceSdkVer != SourceSdkVer_TF2Classified || !takeDir || !*takeDir)
		return false;
	if (g_Recording.load(std::memory_order_acquire))
		tf2c_Audio_EndRecording();
	if (!InstallTransferSamplesHook()) {
		Tier0_Warning("TF2C PCM capture is unavailable for this engine build or audio layout.\n");
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(g_WriterMutex);
		g_Wav.reset();
		g_TakeDirectory = takeDir;
		g_WriteFailed.store(false, std::memory_order_relaxed);
		g_TransferCalls.store(0, std::memory_order_relaxed);
		g_VoiceHookAttempts.store(0, std::memory_order_relaxed);
		g_VoiceHookFailures.store(0, std::memory_order_relaxed);
		g_VoiceHookFailureStage.store(0, std::memory_order_relaxed);
		g_BuffersSeen.store(0, std::memory_order_relaxed);
		g_BuffersWritten.store(0, std::memory_order_relaxed);
		g_FramesWritten.store(0, std::memory_order_relaxed);
		g_InvalidBuffers.store(0, std::memory_order_relaxed);
	}
	g_Recording.store(true, std::memory_order_release);
	Tier0_Msg("TF2C PCM audio capture armed; recording mixed XAudio2 PCM directly.\n");
	return true;
#else
	(void)takeDir;
	return false;
#endif
}

void tf2c_Audio_EndRecording() {
#ifdef _WIN64
	if (!g_Recording.exchange(false, std::memory_order_acq_rel)) return;
	std::lock_guard<std::mutex> lock(g_WriterMutex);
	g_Wav.reset();
	Tier0_Msg("TF2C PCM WAV: transfer=%llu voice_hooked=%u hook_attempts=%llu hook_failures=%llu failure_stage=%u submitted=%llu captured=%llu sample_frames=%llu duration=%.3f s invalid=%llu channels=%u rate=%u%s.\n",
		static_cast<unsigned long long>(g_TransferCalls.load(std::memory_order_relaxed)),
		g_SourceVoice.load(std::memory_order_relaxed) ? 1u : 0u,
		static_cast<unsigned long long>(g_VoiceHookAttempts.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(g_VoiceHookFailures.load(std::memory_order_relaxed)),
		g_VoiceHookFailureStage.load(std::memory_order_relaxed),
		static_cast<unsigned long long>(g_BuffersSeen.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(g_BuffersWritten.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(g_FramesWritten.load(std::memory_order_relaxed)),
		g_SampleRate.load(std::memory_order_relaxed) ? static_cast<double>(g_FramesWritten.load(std::memory_order_relaxed)) / g_SampleRate.load(std::memory_order_relaxed) : 0.0,
		static_cast<unsigned long long>(g_InvalidBuffers.load(std::memory_order_relaxed)),
		g_Channels.load(std::memory_order_relaxed),
		g_SampleRate.load(std::memory_order_relaxed),
		g_WriteFailed.load(std::memory_order_relaxed) ? " (write error)" : "");
#endif
}
