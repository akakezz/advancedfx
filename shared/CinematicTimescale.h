#pragma once
#include "GlobalDemoTimescale.h"
namespace advancedfx { namespace CinematicTimescale {
inline bool ValidSpeed(double s) { return GlobalDemoTimescale::ValidScale(s); }
inline float FixedFrameSeconds(float rate) { return GlobalDemoTimescale::FixedFrameSeconds(rate); }
inline float MovieAudioStep(bool enabled, bool ordinaryDemo, bool movie, float rate, float nativeStep) {
    return GlobalDemoTimescale::MovieAudioStep(enabled, ordinaryDemo, movie, rate, nativeStep);
}
} }
