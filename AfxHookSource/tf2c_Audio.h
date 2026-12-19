#pragma once

// Independent TF2 Classified PCM capture from the engine's XAudio2 output voice.
bool tf2c_Audio_StartRecording(const wchar_t * takeDir);
void tf2c_Audio_EndRecording();
