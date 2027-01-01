#pragma once

#include "CameraOverlayDemoLibraryContext.h"

#include <shared/DemoLibrary.h>

namespace AfxHookSource
{
namespace CameraOverlay
{

// Shared Demo Library instance used by the Sequencer's persistent event index.
advancedfx::DemoLibrary::Library &GetDemoLibrary();
void EnsureDemoLibrary();
void PollDemoLibrary();

// Entry points consumed by the camera overlay and Sequencer UI.
void PollDemoLibraryPendingSeek(const DemoLibraryOverlayContext &context);
bool DemoLibraryEventAutocomplete(const char *label, char *buffer, std::size_t bufferSize,
    const std::vector<advancedfx::DemoTimeline::EventTypeInfo> &catalog, const char *popupId);
bool DemoLibraryStringAutocomplete(const char *label, char *buffer, std::size_t bufferSize,
    const std::vector<std::string> &catalog, const char *popupId, bool weaponSuggestions = false);
bool DrawDemoLibraryPersistentTreeNode(const DemoLibraryOverlayContext &context,
    const char *label, bool &savedOpen, int flags = 0);
void DrawDemoBookmarkEditor(const DemoLibraryOverlayContext &context,
    const std::filesystem::path &file, const char *header, int suggestedTick,
    bool canSeekActiveDemo, bool libraryMode);
void DrawSequencerBookmarkRuler(const DemoLibraryOverlayContext &context,
    int visibleStart, int visibleEnd);
void ApplyDemoLibraryOverlaySettings(const DemoLibraryOverlayContext &context);
void CaptureDemoLibraryOverlaySettings(const DemoLibraryOverlayContext &context);
void DrawDemoLibraryTab(const DemoLibraryOverlayContext &context);

} // namespace CameraOverlay
} // namespace AfxHookSource
