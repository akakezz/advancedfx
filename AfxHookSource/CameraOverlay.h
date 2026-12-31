#pragma once
#include <shared/SceneCache.h>
#include <memory>
#include <functional>
#include <string>
#include <vector>
#include <shared/RecordingProfileInfo.h>
namespace advancedfx { class ICommandArgs; }
namespace AfxHookSource
{
namespace CameraOverlay
{
bool IsOpen();
void SetOpen(bool value);
bool IsMouseLook();
void SetMouseLook(bool value);
void Initialize();
enum class RecorderSoundMode
{
	Default,
	WorldSpace,
	Muted
};
enum class DemoFixPreference
{
	RecorderSoundMode,
	Deathcam,
	SniperPov,
	NoStaticPropFade,
	PovScreenOverlay,
	PlayerInterpolation
};
RecorderSoundMode GetRecorderSoundMode();
void RememberDemoFixPreference(DemoFixPreference setting, double value);
void PreferencesFrame(); // Engine FRAME_START, including when the overlay is closed.
void Draw();
// Display long help text in a viewport-bounded, word-wrapped tooltip.
void DrawOverlayTooltip(const char *text);
// Draw secondary explanatory/status text in the smaller helper face.
void TextSecondary(const char *format, ...);
// Use a flatter, more compact treatment for nested navigation tabs.
bool BeginSubTabBar(const char *id);
void EndSubTabBar();
void SceneCacheFrame(bool capture = true); // Capture at TF2 FRAME_RENDER_END; false only updates preview.
void SceneCacheDrawModels();
std::shared_ptr<const std::vector<advancedfx::SceneCache::Line>> SceneCacheLines();
void SceneCacheFocus(bool focused);
void SceneCacheDevicePresent(bool success);
void SceneCacheConsole(advancedfx::ICommandArgs *args);
bool SceneCacheNavigationKey(unsigned int key, bool down);
void SceneCacheStopScrub();
bool SceneCacheScrubKey(unsigned int key, double seconds);
void SceneCacheFollowCameraTime(double clientTime);
bool SceneCachePreviewActive();
std::shared_ptr<const advancedfx::SceneCache::Frame> SceneCacheView();
void ResetProjectRecovery();
bool SampleCameraScene(double clientTime, advancedfx::SceneCache::Frame &frame);
// Borrow frames only during the callback; no entity/bone arrays are copied.
void VisitCameraSceneFrames(
	const std::function<void(const std::deque<advancedfx::SceneCache::Frame> &, std::uint64_t)> &visitor);
double EditingClientTime(double liveTime);
// Called on the engine thread for playdemo/timedemo; indexing starts outside the command callback.
void NotifyDemoPlaybackFile(const char *file);
// Shared by the overlay and native mirv_campath / preview commands.
void BeginEdit();
void FinishEdit();
void UpdateHistory();
void HistoryUndo(bool redo);
bool SaveDocument(const wchar_t *fileName, bool all);
bool LoadDocument(const wchar_t *fileName, bool all);
void FlushRecovery();
bool PreviewCapture(bool replace);
bool PreviewHudVisible();
void ResetPreviewHudFrame();
void SetPreviewHud(bool value);
bool GetPreviewHud();
// Recording-tab state helpers (panel IDs are stable across releases).
bool RecordingPanelHeader(const char *label, unsigned panel, bool defaultOpen);
std::string GetRecordingDemoBaseName();
std::string GetRecordingDemoPath();
void SetCameraGuides(bool enabled);
void SetCameraFrustums(bool enabled);
bool CameraGuidesEnabled();
bool CameraFrustumsEnabled();
// Thread-safe editor visibility and selected clip for in-world transition guides.
bool TransitionGuidesEnabled();
std::uint64_t TransitionGuideClip();
bool PreviewInsert();
bool PreviewHold(bool clear);
void PreviewSelectAll();
bool PreviewAnchor();
namespace Recording
{
bool PassAlpha();
bool SetPassAlpha(bool value);
unsigned PassBackground();
bool SetPassBackground(unsigned color);
bool SeparatePassSupported();
bool SeparateConfigured();
bool FullReference();
bool SetFullReference(bool enabled);
bool ResetSeparateOutputs();
bool PassEnabled(unsigned pass);
bool SetPassEnabled(unsigned pass, bool enabled);
const char *GetName();
void SetName(const char *value);
bool ScreenEnabled();
bool GpuCaptureEnabled();
bool SetGpuCaptureEnabled(bool enabled);
bool SupportsAudioVideoMerge(const char *profileName);
bool WavAudioEnabled();
bool SetWavAudioEnabled(bool enabled);
bool AudioVideoMerge();
void SetAudioVideoMerge(bool enabled);
void SetOutputTemplates(const char *folderTemplate, const char *videoFileTemplate);
bool SetScreenEnabled(bool enabled);
bool IsActive();
bool Toggle();
bool HandleHotkey(unsigned int key);
bool CaptureHotkey(unsigned int key);
std::vector<std::string> GetProfiles();
std::string CurrentProfile();
bool SetProfile(const char *name);
bool GetProfileInfo(const char *name, advancedfx::RecordingProfileInfo &out);
bool DuplicateProfile(const char *source, const char *name);
bool ApplyProfileEdits(const advancedfx::RecordingProfileInfo &info);
bool RemoveProfile(const char *name);
} // namespace Recording

} // namespace CameraOverlay
} // namespace AfxHookSource
