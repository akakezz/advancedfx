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

// TF2 uses this IViewRender material slot for both player-condition effects
// and unrelated overlays such as env_screenoverlay. Suppress only the former.
inline bool IsPlayerConditionOverlayMaterial(const char *materialName)
{
    if (!materialName) return false;
    static constexpr const char *names[] = {
        "effects/imcookin",
        "effects/invuln_overlay_red",
        "effects/invuln_overlay_blue",
        "effects/milk_screen",
        "effects/jarate_overlay",
        "effects/bleed_overlay",
        "effects/stealth_overlay",
        "effects/gas_overlay",
        "effects/dodge_overlay"
    };
    for (const char *candidate : names)
    {
        const unsigned char *a = reinterpret_cast<const unsigned char *>(materialName);
        const unsigned char *b = reinterpret_cast<const unsigned char *>(candidate);
        while (*a && *b)
        {
            const unsigned char ca = (*a >= 'A' && *a <= 'Z') ? *a - 'A' + 'a' : *a;
            const unsigned char cb = (*b >= 'A' && *b <= 'Z') ? *b - 'A' + 'a' : *b;
            if (ca != cb) break;
            ++a;
            ++b;
        }
        if (!*a && !*b) return true;
    }
    return false;
}

// Player-condition screen overlays are hidden only while HLAE replaces the
// POV camera. Normal POV playback, live play, HLTV, and unrelated overlays
// retain their native rendering.
constexpr bool ShouldSuppressScreenOverlay(bool supportedGame, bool playingDemo, bool hltv,
                                           bool localPlayer, bool independentCamera,
                                           bool playerConditionOverlay)
{
    return supportedGame && playingDemo && !hltv && localPlayer &&
           independentCamera && playerConditionOverlay;
}

} // namespace Tf2PovFixes
} // namespace advancedfx
