#include "shared/DemoPlaybackClock.h"

#include <cmath>
#include <iostream>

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

bool Near(double actual, double expected)
{
    return std::isfinite(actual) && std::abs(actual - expected) < 1e-10;
}
}

int main()
{
    using namespace advancedfx::DemoPlaybackClock;

    Check(Near(CurrentDemoTime(660, 0.0, 1.0 / 66.0), 10.0),
          "Current demo time maps an integer demo tick to seconds");
    Check(Near(CurrentDemoTime(660, 0.5, 1.0 / 66.0), 10.0 + 0.5 / 66.0),
          "Current demo time includes the interpolation fraction");
    Check(Near(CurrentDemoTime(0, 0.0, 1.0 / 66.0), 0.0),
          "The first demo tick maps to the start of the demo");

    Check(Near(DemoTimeFromClientTime(100.0, 102.0, 660, 1.0 / 66.0), 12.0),
          "Client-time conversion preserves the observed demo/client clock offset");
    Check(Near(DemoTimeFromClientTime(100.0, 99.5, 660, 1.0 / 66.0), 9.5),
          "Client-time conversion handles targets before the current client time");

    Check(DemoTickFromDemoTime(10.0, 1.0 / 66.0) == 660,
          "Demo-time conversion maps an exact tick boundary");
    Check(DemoTickFromDemoTime(10.0 + 0.49 / 66.0, 1.0 / 66.0) == 660,
          "Demo-time conversion rounds values below the half-tick boundary down");
    Check(DemoTickFromDemoTime(10.0 + 0.5 / 66.0, 1.0 / 66.0) == 661,
          "Demo-time conversion rounds a half-tick boundary away from zero");
    Check(DemoTickFromDemoTime(-1.5 / 66.0, 1.0 / 66.0) == -2,
          "Negative demo-time values preserve std::round semantics");

    const double tickInterval = 1.0 / 66.0;
    const double clientNow = 150.0;
    const int tickNow = 9900;
    const double targetClient = 150.25;
    const double targetDemo = DemoTimeFromClientTime(clientNow, targetClient, tickNow, tickInterval);
    Check(DemoTickFromDemoTime(targetDemo, tickInterval) == 9917,
          "Client-time to demo-tick conversion composes the two production helpers");

    if (failures)
    {
        std::cerr << failures << " demo playback clock checks failed\n";
        return 1;
    }
    std::cout << "Demo playback clock tests passed\n";
    return 0;
}
