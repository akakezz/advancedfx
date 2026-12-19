#pragma once
#include <cmath>
namespace advancedfx { namespace CinematicTimescale {
// Source's host_framerate accepts either FPS (>1) or seconds (<=1).
// Retain a separate output clock; never use the scaled simulation step
// to schedule WAV samples while recording a fixed-rate movie.
inline float FixedFrameSeconds(float rate) {
    if(!std::isfinite(rate)||rate<=0)return 0;
    const float seconds=rate>1?1.f/rate:rate;
    return seconds>=.0001f&&seconds<=1.f?seconds:0.f;
}
inline bool ValidSpeed(double speed) {
    return std::isfinite(speed)&&(speed==0||(speed>=.05&&speed<=8));
}
inline float MovieAudioStep(bool enabled,bool ordinaryDemo,bool movie,float rate,float nativeStep) {
    const float seconds=FixedFrameSeconds(rate);
    return enabled&&ordinaryDemo&&movie&&seconds>0?seconds:nativeStep;
}
} }
