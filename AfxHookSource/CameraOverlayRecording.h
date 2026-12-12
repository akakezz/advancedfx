#pragma once

#include <string>

namespace AfxHookSource
{
namespace CameraOverlay
{

// Recording diagnostics and profile editor UI. The profile editor receives
// the current capture FPS as a value instead of depending on overlay globals.
void DrawRecordingLog();
void DrawRecordingProfileEditor(const std::string &selected, const char *captureFps);

} // namespace CameraOverlay
} // namespace AfxHookSource
