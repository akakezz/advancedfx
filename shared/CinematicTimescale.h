#pragma once
#include <cmath>
namespace advancedfx { namespace CinematicTimescale {
// Source's host_framerate accepts either FPS (>1) or seconds (<=1).
// This validates a configured fixed frame rate; it does not manufacture an
// audio frame delta. MovieAudioTime uses the real clock value from the engine.
inline float FixedFrameSeconds(float rate) {
    if(!std::isfinite(rate)||rate<=0)return 0;
    const float seconds=rate>1?1.f/rate:rate;
    return seconds>=.0001f&&seconds<=1.f?seconds:0.f;
}
inline bool ValidSpeed(double speed) {
    return std::isfinite(speed)&&(speed==0||(speed>=.05&&speed<=8));
}
// The audio system selects one of two clock values while recording a movie.
// For a progressing ordinary demo, use the unscaled real-time clock. At zero demo
// speed, preserve the native (frozen) simulation clock instead of advancing it.
inline float MovieAudioTime(bool enabled,bool ordinaryDemo,bool movie,
                            float demoSpeed,float realTime,float nativeTime) {
    if(!enabled||!ordinaryDemo||!movie||!std::isfinite(demoSpeed)||demoSpeed<=0||
       !std::isfinite(realTime)) return nativeTime;
    return realTime;
}
} }
