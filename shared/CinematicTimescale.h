#pragma once
#include <cmath>
namespace advancedfx { namespace CinematicTimescale {
inline float FixedFrameSeconds(float rate) {
    if(!std::isfinite(rate)||rate<=0)return 0;
    const float seconds=rate>1?1.f/rate:rate;
    return seconds>=.0001f&&seconds<=1.f?seconds:0.f;
}
inline bool ValidSpeed(double speed) {
    return std::isfinite(speed)&&(speed==0||(speed>=.05&&speed<=8));
}
// Movie WAV output advances on the real frame timeline; channel pitch is scaled separately.
// Preserve the native simulation step at zero/pause or whenever the movie guard fails.
inline float MovieAudioStep(bool enabled,bool ordinaryDemo,bool movie,
                            float demoSpeed,float realStep,float nativeStep) {
    if(!enabled||!ordinaryDemo||!movie||!std::isfinite(demoSpeed)||demoSpeed<=0||
       !std::isfinite(realStep)||realStep<=0) return nativeStep;
    return realStep;
}
} }
