#include "DemoSeekState.h"

namespace advancedfx
{
namespace DemoSeekState
{

namespace
{
constexpr std::uint32_t SeekTimeoutMs = 120000;
}

void Begin(PendingSeek &state, int fromTick, int targetTick, int afterSeekMode,
           double afterSeekScale, std::uint32_t nowMs)
{
    state.FromTick = fromTick;
    state.TargetTick = targetTick;
    state.AfterSeekMode = afterSeekMode;
    state.AfterSeekScale = afterSeekScale;
    state.StartedAtMs = nowMs;
}

void Reset(PendingSeek &state)
{
    state = PendingSeek{};
}

UpdateResult Evaluate(const PendingSeek &state, bool demoPlaying, bool hasCurrentTick,
                      int currentTick, std::uint32_t nowMs, int &completedTick)
{
    if (!state.IsActive())
        return UpdateResult::Inactive;

    if (!demoPlaying)
        return UpdateResult::Cancelled;

    if (!hasCurrentTick)
        return UpdateResult::Pending;

    // Preserve the existing forward/backward arrival predicate exactly.
    const bool arrived = state.FromTick <= state.TargetTick
        ? currentTick >= state.TargetTick
        : currentTick < state.FromTick && currentTick >= state.TargetTick - 1;
    if (arrived)
    {
        completedTick = currentTick;
        return UpdateResult::Completed;
    }

    if (std::uint32_t(nowMs - state.StartedAtMs) > SeekTimeoutMs)
        return UpdateResult::TimedOut;

    return UpdateResult::Pending;
}

} // namespace DemoSeekState
} // namespace advancedfx
