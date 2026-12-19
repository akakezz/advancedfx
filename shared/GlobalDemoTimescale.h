#pragma once
#include <atomic>
#include <cmath>
namespace advancedfx { namespace GlobalDemoTimescale {
inline bool ValidScale(double s) { return std::isfinite(s) && (s == 0.0 || (s >= 0.05 && s <= 8.0)); }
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
