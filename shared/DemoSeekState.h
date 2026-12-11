#pragma once
#include <cstdint>
namespace advancedfx
{
namespace DemoSeekState
{
struct PendingSeek
{
    int FromTick = -1;
    int TargetTick = -1;
    int AfterSeekMode = 0;
    double AfterSeekScale = 0.0;
    std::uint32_t StartedAtMs = 0;
    bool IsActive() const { return TargetTick >= 0; }
};
enum class UpdateResult { Inactive, Pending, Completed, Cancelled, TimedOut };
void Begin(PendingSeek &state, int fromTick, int targetTick, int afterSeekMode,
           double afterSeekScale, std::uint32_t nowMs);
void Reset(PendingSeek &state);
UpdateResult Evaluate(const PendingSeek &state, bool demoPlaying, bool hasCurrentTick,
                      int currentTick, std::uint32_t nowMs, int &completedTick);
} // namespace DemoSeekState
} // namespace advancedfx
