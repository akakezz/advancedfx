#pragma once

namespace advancedfx
{
namespace DemoPlaybackClock
{

// Translate client time into the demo-time coordinate using the currently
// observed demo tick and tick interval.
double DemoTimeFromClientTime(double currentClientTime, double targetClientTime,
                              int currentClientTick, double tickInterval);

// Convert a demo-time coordinate to the nearest demo tick. Uses the same
// std::round semantics as the original engine-facing helper.
int DemoTickFromDemoTime(double demoTime, double tickInterval);

// Return the current demo time including the engine interpolation fraction.
double CurrentDemoTime(int currentClientTick, double interpolationAmount,
                       double tickInterval);

} // namespace DemoPlaybackClock
} // namespace advancedfx
