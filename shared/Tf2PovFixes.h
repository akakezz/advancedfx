#pragma once

namespace advancedfx
{
namespace Tf2PovFixes
{

// Source observer modes: deathcam=1, freeze-cam=2, roaming=7.
inline constexpr int DeathcamObserverMode = 1;
inline constexpr int FreezeCamObserverMode = 2;
inline constexpr int RoamingObserverMode = 7;

// Keep the deathcam fix limited to the local player in a TF2/TF2C POV demo.
constexpr bool ShouldSuppressDeathcam(bool supportedGame, bool playingDemo, bool hltv,
                                      bool localPlayer, int observerMode)
{
    return supportedGame && playingDemo && !hltv && localPlayer &&
           (observerMode == DeathcamObserverMode || observerMode == FreezeCamObserverMode);
}

// Player-condition screen overlays are hidden only while HLAE replaces the
// POV camera. Normal POV playback, live play, and HLTV retain the native view.
constexpr bool ShouldSuppressScreenOverlay(bool supportedGame, bool playingDemo, bool hltv,
                                           bool localPlayer, bool independentCamera)
{
    return supportedGame && playingDemo && !hltv && localPlayer && independentCamera;
}

} // namespace Tf2PovFixes
} // namespace advancedfx
