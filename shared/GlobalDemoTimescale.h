#pragma once
#include <atomic>
#include <cmath>
namespace advancedfx { namespace GlobalDemoTimescale {
inline bool ValidScale(double s) { return std::isfinite(s) && (s == 0.0 || (s >= 0.05 && s <= 8.0)); }

// host_framerate accepts either FPS (>1) or seconds (<=1).
inline float FixedFrameSeconds(float rate) {
    if (!std::isfinite(rate) || rate <= 0.0f) return 0.0f;
    const float seconds = rate > 1.0f ? 1.0f / rate : rate;
    return seconds >= 0.0001f && seconds <= 1.0f ? seconds : 0.0f;
}

// Movie output time follows the output frame interval; channel pitch is scaled separately.
inline float MovieAudioStep(bool enabled, bool ordinaryDemo, bool movie,
                            float outputRate, float nativeStep) {
    const float seconds = FixedFrameSeconds(outputRate);
    return enabled && ordinaryDemo && movie && seconds > 0.0f ? seconds : nativeStep;
}

class Controller {
public:
    bool SetScale(double s) { if (!ValidScale(s)) return false; m_Scale.store(static_cast<float>(s), std::memory_order_release); return true; }
    float GetScale() const { return m_Scale.load(std::memory_order_acquire); }
    void SetEnabled(bool e) { m_Enabled.store(e, std::memory_order_release); }
    bool IsEnabled() const { return m_Enabled.load(std::memory_order_acquire); }
private:
    std::atomic<float> m_Scale{1.0f};
    std::atomic<bool> m_Enabled{false};
};
} }
