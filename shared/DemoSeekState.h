#pragma once

#include <cstdint>

namespace advancedfx
{
namespace DemoSeekState
{

// A snapshot of the inputs and post-seek policy for one asynchronous demo seek.
// Source-engine operations remain owned by the engine-facing adapter.
struct PendingSeek
{
    int FromTick = -1;
    int TargetTick = -1;
    int AfterSeekMode = 0;
    double AfterSeekScale = 0.0;
    std::uint32_t StartedAtMs = 0;

    bool IsActive() const
    {
        return TargetTick >= 0;
    }
};

enum class UpdateResult
{
    Inactive,
    Pending,
    Completed,
    Cancelled,
    TimedOut
};

void Begin(PendingSeek &state, int fromTick, int targetTick, int afterSeekMode,
           double afterSeekScale, std::uint32_t nowMs);
void Reset(PendingSeek &state);

// Evaluate one frame of seek progression. A missing current tick leaves an
// active seek pending, matching the existing engine adapter behavior.
// Millisecond subtraction intentionally retains uint32_t wrap-around semantics.
UpdateResult Evaluate(const PendingSeek &state, bool demoPlaying, bool hasCurrentTick,
                      int currentTick, std::uint32_t nowMs, int &completedTick);

} // namespace DemoSeekState
} // namespace advancedfx
