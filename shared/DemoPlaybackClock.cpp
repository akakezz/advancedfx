#include "DemoPlaybackClock.h"

#include <cmath>

namespace advancedfx
{
namespace DemoPlaybackClock
{

double DemoTimeFromClientTime(double currentClientTime, double targetClientTime,
                              int currentClientTick, double tickInterval)
{
    return targetClientTime - (currentClientTime - currentClientTick * tickInterval);
}

int DemoTickFromDemoTime(double demoTime, double tickInterval)
{
    return static_cast<int>(std::round(demoTime / tickInterval));
}

double CurrentDemoTime(int currentClientTick, double interpolationAmount,
                       double tickInterval)
{
    return (currentClientTick + interpolationAmount) * tickInterval;
}

} // namespace DemoPlaybackClock
} // namespace advancedfx
