#pragma once

namespace advancedfx
{
namespace Tf2PovFixes
{

// Source observer modes: deathcam=1, freeze-cam=2, roaming=7.
inline constexpr int DeathcamObserverMode = 1;
inline constexpr int FreezeCamObserverMode = 2;
inline constexpr int RoamingObserverMode = 7;

// CSfxTable::getname() may return a sample decorated with Source sound
// characters. Match only the FreezeCam sample itself, never a similar asset.
inline bool IsFreezeCamSoundName(const char *soundName)
{
    if (!soundName) return false;
    while (*soundName == '!' || *soundName == '#' || *soundName == '*' ||
           *soundName == '@' || *soundName == '>' || *soundName == '^' ||
           *soundName == '<' || *soundName == ')' || *soundName == '?')
        ++soundName;
    static constexpr char soundPrefix[] = "sound/";
    const char *prefix = soundName;
    int prefixIndex = 0;
    while (soundPrefix[prefixIndex] && *prefix)
    {
        unsigned char actual = static_cast<unsigned char>(*prefix);
        const unsigned char wanted = static_cast<unsigned char>(soundPrefix[prefixIndex]);
        if (actual == '\\') actual = '/';
        if (actual >= 'A' && actual <= 'Z') actual = static_cast<unsigned char>(actual - 'A' + 'a');
        if (actual != wanted) break;
        ++prefix;
        ++prefixIndex;
    }
    if (!soundPrefix[prefixIndex]) soundName = prefix;
    static constexpr char expected[] = "misc/freeze_cam.wav";
    for (int i = 0; expected[i]; ++i)
    {
        unsigned char actual = static_cast<unsigned char>(soundName[i]);
        const unsigned char wanted = static_cast<unsigned char>(expected[i]);
        if (actual == '\\') actual = '/';
        if (actual >= 'A' && actual <= 'Z') actual = static_cast<unsigned char>(actual - 'A' + 'a');
        if (actual != wanted) return false;
    }
    return soundName[sizeof(expected) - 1] == 0;
}

// Keep the deathcam fix limited to the local player in a TF2/TF2C POV demo.
constexpr bool ShouldSuppressDeathcam(bool supportedGame, bool playingDemo, bool hltv,
                                      bool localPlayer, int observerMode)
{
    return supportedGame && playingDemo && !hltv && localPlayer &&
           (observerMode == DeathcamObserverMode || observerMode == FreezeCamObserverMode);
}

// Shared gate for the extra POV-only presentation filters. This leaves ordinary
// playback, live play, HLTV, other players and the native POV camera untouched.
constexpr bool ShouldIsolatePovPlayerEffects(bool fixEnabled, bool supportedGame, bool playingDemo,
                                             bool hltv, bool localPlayer, bool independentCamera)
{
    return fixEnabled && supportedGame && playingDemo && !hltv && localPlayer && independentCamera;
}

// Any material assigned to the screen-overlay slot is considered an overlay.
// Suppression is decided by the render-stage hook, not by material names.
constexpr bool ShouldSuppressScreenOverlay(bool fixEnabled, bool supportedGame, bool playingDemo,
                                           bool hltv, bool localPlayer, bool independentCamera,
                                           bool overlayMaterialPresent)
{
    return ShouldIsolatePovPlayerEffects(fixEnabled, supportedGame, playingDemo, hltv,
                                         localPlayer, independentCamera) && overlayMaterialPresent;
}

// A HUD panel is treated as a screen overlay when it is a full-screen leaf.
// This captures full-screen HUD effects without maintaining a list of names,
// while leaving normal HUD widgets and layout containers alone.
constexpr bool IsFullscreenHudOverlayPanel(int x, int y, int width, int height,
                                           int viewportWidth, int viewportHeight, int childCount)
{
    if (viewportWidth <= 0 || viewportHeight <= 0 || childCount != 0)
        return false;
    const int horizontalTolerance = viewportWidth / 100;
    const int verticalTolerance = viewportHeight / 100;
    return x <= horizontalTolerance && y <= verticalTolerance &&
           width >= viewportWidth - horizontalTolerance &&
           height >= viewportHeight - verticalTolerance;
}

// TF2 draws the Sniper charge meter as its own small VGUI HUD panel rather than
// as a full-screen leaf. Suppress that specific panel alongside full-screen
// overlays; do not hide unrelated small HUD widgets.
constexpr bool IsSniperScopeChargeHudPanel(const char *panelName)
{
    constexpr char expected[] = "HudScopeCharge";
    if (!panelName)
        return false;
    for (int i = 0; expected[i]; ++i)
    {
        unsigned char actual = static_cast<unsigned char>(panelName[i]);
        unsigned char wanted = static_cast<unsigned char>(expected[i]);
        if (!actual)
            return false;
        if (actual >= 'A' && actual <= 'Z')
            actual = static_cast<unsigned char>(actual - 'A' + 'a');
        if (wanted >= 'A' && wanted <= 'Z')
            wanted = static_cast<unsigned char>(wanted - 'A' + 'a');
        if (actual != wanted)
            return false;
    }
    return panelName[14] == 0;
}

constexpr bool ShouldSuppressHudPanel(bool isolationActive, const char *panelName,
                                      int x, int y, int width, int height,
                                      int viewportWidth, int viewportHeight, int childCount)
{
    return isolationActive &&
        (IsSniperScopeChargeHudPanel(panelName) ||
         IsFullscreenHudOverlayPanel(x, y, width, height,
                                     viewportWidth, viewportHeight, childCount));
}

} // namespace Tf2PovFixes
} // namespace advancedfx
