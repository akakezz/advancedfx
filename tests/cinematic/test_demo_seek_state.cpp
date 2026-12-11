#include "shared/DemoSeekState.h"

#include <cstdint>
#include <iostream>
#include <limits>

namespace
{
int failures = 0;

void Check(bool condition, const char *message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}
}

int main()
{
    using namespace advancedfx::DemoSeekState;

    PendingSeek state;
    int completedTick = -1;
    Check(Evaluate(state, true, true, 10, 1000, completedTick) == UpdateResult::Inactive,
          "An uninitialized seek is inactive");

    Begin(state, 100, 200, 0, 0.0, 1000);
    Check(state.IsActive() && state.FromTick == 100 && state.TargetTick == 200,
          "Beginning a seek records its tick interval");
    Check(state.AfterSeekMode == 0 && state.AfterSeekScale == 0.0 && state.StartedAtMs == 1000,
          "Beginning a seek snapshots the post-seek policy and start time");
    Check(Evaluate(state, false, false, -1, 1001, completedTick) == UpdateResult::Cancelled,
          "Playback interruption cancels an active seek");
    Check(Evaluate(state, true, false, -1, 200000, completedTick) == UpdateResult::Pending,
          "A temporarily unavailable playback tick leaves the seek pending");

    Check(Evaluate(state, true, true, 199, 1001, completedTick) == UpdateResult::Pending,
          "A forward seek waits while playback remains before its target");
    Check(Evaluate(state, true, true, 200, 1002, completedTick) == UpdateResult::Completed &&
              completedTick == 200,
          "A forward seek completes at the target tick");
    Check(Evaluate(state, true, true, 205, 1002, completedTick) == UpdateResult::Completed &&
              completedTick == 205,
          "A forward seek also accepts a tick that has passed its target");

    Begin(state, 200, 100, 1, 0.0, 2000);
    Check(Evaluate(state, true, true, 200, 2001, completedTick) == UpdateResult::Pending,
          "A backward seek waits until playback leaves its starting tick");
    Check(Evaluate(state, true, true, 100, 2002, completedTick) == UpdateResult::Completed &&
              completedTick == 100,
          "A backward seek completes at its target tick");
    Check(Evaluate(state, true, true, 99, 2002, completedTick) == UpdateResult::Completed,
          "Backward seek arrival retains the existing one-tick tolerance");

    Begin(state, 50, 80, 2, 1.25, 3000);
    Check(Evaluate(state, true, true, 70, 123000, completedTick) == UpdateResult::Pending,
          "A seek remains active at the exact timeout boundary");
    Check(Evaluate(state, true, true, 70, 123001, completedTick) == UpdateResult::TimedOut,
          "A seek times out after the existing 120-second limit");

    Begin(state, 50, 80, 2, 1.25, std::numeric_limits<std::uint32_t>::max() - 255u);
    Check(Evaluate(state, true, true, 70, 100u, completedTick) == UpdateResult::Pending,
          "Elapsed-time checks survive the uint32 millisecond counter wrapping");
    const std::uint32_t wrappedTimeout = state.StartedAtMs + 120001u;
    Check(Evaluate(state, true, true, 70, wrappedTimeout, completedTick) == UpdateResult::TimedOut,
          "Timeout detection remains correct across millisecond counter wrap");

    Reset(state);
    Check(!state.IsActive() &&
              Evaluate(state, true, true, 80, 999999, completedTick) == UpdateResult::Inactive,
          "Reset clears the pending seek state");

    if (failures)
    {
        std::cerr << failures << " demo seek state checks failed\n";
        return 1;
    }
    std::cout << "Demo seek state tests passed\n";
    return 0;
}
