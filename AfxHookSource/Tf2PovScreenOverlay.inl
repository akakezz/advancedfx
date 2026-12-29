// Hide only recognized local player-condition materials while an HLAE camera
// override is active. Map overlays, underwater rendering, screen-space effects,
// the world, and the HUD keep their native paths.
#include <cstddef>
#include <shared/Tf2PovFixes.h>

namespace
{
constexpr std::size_t kTf2ViewRenderSetScreenOverlaySlot = 20;
constexpr std::size_t kTf2ViewRenderGetScreenOverlaySlot = 21;

// Source's public IMaterial interface places GetName, IncrementReferenceCount
// and DecrementReferenceCount at slots 0, 12 and 13 respectively.
#ifdef _WIN64
using Tf2MaterialGetName = const char *(*)(void *);
using Tf2MaterialReference = void (*)(void *);
#else
using Tf2MaterialGetName = const char *(__thiscall *)(void *);
using Tf2MaterialReference = void(__thiscall *)(void *);
#endif

const char *Tf2PovScreenOverlayMaterialName(void *material)
{
	if (!material) return nullptr;
	auto vtable = *reinterpret_cast<void ***>(material);
	return vtable && vtable[0]
		? reinterpret_cast<Tf2MaterialGetName>(vtable[0])(material) : nullptr;
}

void Tf2PovScreenOverlayMaterialAddRef(void *material)
{
	if (!material) return;
	auto vtable = *reinterpret_cast<void ***>(material);
	if (vtable && vtable[12])
		reinterpret_cast<Tf2MaterialReference>(vtable[12])(material);
}

void Tf2PovScreenOverlayMaterialRelease(void *material)
{
	if (!material) return;
	auto vtable = *reinterpret_cast<void ***>(material);
	if (vtable && vtable[13])
		reinterpret_cast<Tf2MaterialReference>(vtable[13])(material);
}

#ifdef _WIN64
using Tf2ViewRenderSetScreenOverlay = void (*)(void *, void *);
using Tf2ViewRenderGetScreenOverlay = void *(*)(void *);
void Tf2ViewRenderSetScreenOverlayHook(void *self, void *material);
void *Tf2ViewRenderGetScreenOverlayHook(void *self);
#else
using Tf2ViewRenderSetScreenOverlay = void(__thiscall *)(void *, void *);
using Tf2ViewRenderGetScreenOverlay = void *(__thiscall *)(void *);
void __fastcall Tf2ViewRenderSetScreenOverlayHook(void *self, void *edx, void *material);
void *__fastcall Tf2ViewRenderGetScreenOverlayHook(void *self, void *edx);
#endif

Tf2ViewRenderSetScreenOverlay g_Tf2ViewRenderSetScreenOverlay = nullptr;
Tf2ViewRenderGetScreenOverlay g_Tf2ViewRenderGetScreenOverlay = nullptr;
void *g_Tf2ViewRenderInstance = nullptr;
void *g_Tf2LogicalScreenOverlayMaterial = nullptr;
bool g_Tf2ScreenOverlayInitialized = false;
bool g_Tf2ScreenOverlaySuppressed = false;
bool g_Tf2ScreenOverlayHookInstalled = false;
std::atomic_bool g_Tf2PovScreenOverlayEnabled{true};
const char *g_Tf2ScreenOverlayStatus = "Not initialized.";

bool Tf2PovScreenOverlayShouldSuppress(void *material)
{
	const bool supportedGame =
		g_SourceSdkVer == SourceSdkVer_TF2 || g_SourceSdkVer == SourceSdkVer_TF2Classified;
	const bool playingDemo = g_VEngineClient && g_VEngineClient->IsPlayingDemo() &&
		!g_VEngineClient->IsDrawingLoadingImage();
	const bool hltv = g_VEngineClient && g_VEngineClient->IsHLTV();
	const bool localPlayer = g_VEngineClient && g_VEngineClient->GetLocalPlayer() > 0;
	const bool playerConditionOverlay = advancedfx::Tf2PovFixes::IsPlayerConditionOverlayMaterial(
		Tf2PovScreenOverlayMaterialName(material));
	return advancedfx::Tf2PovFixes::ShouldSuppressScreenOverlay(
		g_Tf2PovScreenOverlayEnabled.load(std::memory_order_relaxed),
		supportedGame, playingDemo, hltv, localPlayer,
		g_Hook_VClient_RenderView.HasCameraOverride(), playerConditionOverlay);
}

void Tf2PovScreenOverlayStoreMaterial(void *material)
{
	if (material == g_Tf2LogicalScreenOverlayMaterial)
		return;
	if (material)
		Tf2PovScreenOverlayMaterialAddRef(material);
	void *previous = g_Tf2LogicalScreenOverlayMaterial;
	g_Tf2LogicalScreenOverlayMaterial = material;
	if (previous)
		Tf2PovScreenOverlayMaterialRelease(previous);
}

void Tf2PovScreenOverlayCapture(void *self)
{
	if (!self || (self == g_Tf2ViewRenderInstance && g_Tf2ScreenOverlayInitialized))
		return;
	if (g_Tf2LogicalScreenOverlayMaterial)
		Tf2PovScreenOverlayMaterialRelease(g_Tf2LogicalScreenOverlayMaterial);
	g_Tf2LogicalScreenOverlayMaterial = nullptr;
	g_Tf2ViewRenderInstance = self;
	g_Tf2ScreenOverlayInitialized = false;
	g_Tf2ScreenOverlaySuppressed = false;

	void *current = g_Tf2ViewRenderGetScreenOverlay
		? g_Tf2ViewRenderGetScreenOverlay(self) : nullptr;
	Tf2PovScreenOverlayStoreMaterial(current);
	g_Tf2ScreenOverlayInitialized = true;
}

#ifdef _WIN64
void Tf2ViewRenderSetScreenOverlayHook(void *self, void *material)
#else
void __fastcall Tf2ViewRenderSetScreenOverlayHook(void *self, void *edx, void *material)
#endif
{
	if (!g_Tf2ViewRenderSetScreenOverlay)
		return;
	Tf2PovScreenOverlayCapture(self);
	Tf2PovScreenOverlayStoreMaterial(material);
	const bool suppress = Tf2PovScreenOverlayShouldSuppress(material);
	g_Tf2ScreenOverlaySuppressed = suppress;
	g_Tf2ViewRenderSetScreenOverlay(self, suppress ? nullptr : material);
}

#ifdef _WIN64
void *Tf2ViewRenderGetScreenOverlayHook(void *self)
#else
void *__fastcall Tf2ViewRenderGetScreenOverlayHook(void *self, void *edx)
#endif
{
	if (!g_Tf2ViewRenderGetScreenOverlay)
		return nullptr;
	Tf2PovScreenOverlayCapture(self);
	if (self == g_Tf2ViewRenderInstance && g_Tf2ScreenOverlayInitialized)
		return g_Tf2LogicalScreenOverlayMaterial;
	return g_Tf2ViewRenderGetScreenOverlay(self);
}

bool Tf2PovScreenOverlayIsExecutableInClient(void *address, HMODULE clientModule)
{
	if (!address || !clientModule)
		return false;
	MEMORY_BASIC_INFORMATION info{};
	if (!VirtualQuery(address, &info, sizeof(info)) || info.AllocationBase != clientModule ||
		info.State != MEM_COMMIT)
		return false;
	const DWORD protection = info.Protect & 0xff;
	return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
		protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
}

void Tf2PovScreenOverlayInstall()
{
	if (g_Tf2ScreenOverlayHookInstalled ||
		(g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified))
		return;

	HMODULE clientModule = GetModuleHandleA("client.dll");
	if (!clientModule)
	{
		g_Tf2ScreenOverlayStatus = "Unavailable: client.dll is not loaded.";
		return;
	}

	// TF2's CTFViewRender inherits the two IViewRender methods from CViewRender.
	// Resolve the primary MSVC RTTI vtable; do not depend on a build-specific RVA.
	size_t vtableAddress = Afx::BinUtils::FindClassVtable(
		clientModule, ".?AVCTFViewRender@@", 0, 0);
	if (!vtableAddress)
		vtableAddress = Afx::BinUtils::FindClassVtable(
			clientModule, ".?AVCViewRender@@", 0, 0);
	if (!vtableAddress)
	{
		g_Tf2ScreenOverlayStatus = "Unavailable: CViewRender RTTI vtable was not found.";
		Tier0_Warning("POV screen-overlay suppression unavailable: CViewRender RTTI vtable was not found.\n");
		return;
	}

	auto vtable = reinterpret_cast<void **>(vtableAddress);
	auto setMethod = vtable[kTf2ViewRenderSetScreenOverlaySlot];
	auto getMethod = vtable[kTf2ViewRenderGetScreenOverlaySlot];
	if (!Tf2PovScreenOverlayIsExecutableInClient(setMethod, clientModule) ||
		!Tf2PovScreenOverlayIsExecutableInClient(getMethod, clientModule))
	{
		g_Tf2ScreenOverlayStatus = "Unavailable: screen-overlay methods failed module validation.";
		Tier0_Warning("POV screen-overlay suppression unavailable: CViewRender method validation failed.\n");
		return;
	}

	g_Tf2ViewRenderSetScreenOverlay = reinterpret_cast<Tf2ViewRenderSetScreenOverlay>(setMethod);
	g_Tf2ViewRenderGetScreenOverlay = reinterpret_cast<Tf2ViewRenderGetScreenOverlay>(getMethod);
	LONG error = DetourTransactionBegin();
	if (error == NO_ERROR)
	{
		error = DetourUpdateThread(GetCurrentThread());
		if (error == NO_ERROR)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ViewRenderSetScreenOverlay),
							 reinterpret_cast<PVOID>(Tf2ViewRenderSetScreenOverlayHook));
		if (error == NO_ERROR)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ViewRenderGetScreenOverlay),
							 reinterpret_cast<PVOID>(Tf2ViewRenderGetScreenOverlayHook));
		if (error == NO_ERROR)
			error = DetourTransactionCommit();
		else
			DetourTransactionAbort();
	}
	if (error != NO_ERROR)
	{
		g_Tf2ViewRenderSetScreenOverlay = nullptr;
		g_Tf2ViewRenderGetScreenOverlay = nullptr;
		g_Tf2ScreenOverlayStatus = "Unavailable: screen-overlay method hooks failed.";
		Tier0_Warning("POV screen-overlay suppression unavailable (Detours error %ld).\n",
			static_cast<long>(error));
		return;
	}

	g_Tf2ScreenOverlayHookInstalled = true;
	g_Tf2ScreenOverlayStatus =
		"Installed; recognized local-player condition materials are hidden when suppression is enabled and a camera override is active.";
}

void Tf2PovScreenOverlayUpdate()
{
	if (!g_Tf2ScreenOverlayHookInstalled || !g_Tf2ViewRenderInstance ||
		!g_Tf2ScreenOverlayInitialized)
		return;

	const bool suppress = Tf2PovScreenOverlayShouldSuppress(g_Tf2LogicalScreenOverlayMaterial);
	if (suppress == g_Tf2ScreenOverlaySuppressed)
		return;

	// FRAME_START runs before CViewRender draws the next view. Keep the native
	// material slot empty only for the independent camera, while the getter
	// continues exposing the logical player-condition material to game code.
	g_Tf2ViewRenderSetScreenOverlay(g_Tf2ViewRenderInstance,
		suppress ? nullptr : g_Tf2LogicalScreenOverlayMaterial);
	g_Tf2ScreenOverlaySuppressed = suppress;
}

void Tf2PovScreenOverlaySetEnabled(bool enabled)
{
	g_Tf2PovScreenOverlayEnabled.store(enabled, std::memory_order_release);
	Tf2PovScreenOverlayUpdate();
}

bool Tf2PovScreenOverlayEnabled()
{
	return g_Tf2PovScreenOverlayEnabled.load(std::memory_order_relaxed);
}

bool Tf2PovScreenOverlayAvailable()
{
	return g_Tf2ScreenOverlayHookInstalled;
}

const char *Tf2PovScreenOverlayStatus()
{
	return g_Tf2ScreenOverlayStatus;
}
} // namespace
