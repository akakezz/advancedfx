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

// Shared gate for the extra POV-only presentation filters. This leaves ordinary
// playback, live play, HLTV, other players and the native POV camera untouched.
constexpr bool ShouldIsolatePovPlayerEffects(bool fixEnabled, bool supportedGame, bool playingDemo,
                                             bool hltv, bool localPlayer, bool independentCamera)
{
    return fixEnabled && supportedGame && playingDemo && !hltv && localPlayer && independentCamera;
}

// TF2 paints its scope as separate VGUI HUD panels, not as a screen material.
inline bool IsSniperScopeHudPanelName(const char *panelName)
{
    if (!panelName) return false;
    const char *names[] = {"HudScope", "HudScopeCharge"};
    for (const char *candidate : names)
    {
        const unsigned char *a = reinterpret_cast<const unsigned char *>(panelName);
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

// TF2's ordinary teleporter arrival flash is white, alpha 100, with a 0.25s
// fade and 0.4s hold. The Eureka Effect's teleport-home flash uses opaque white
// with a 0.25s fade and 0.25s hold. Match only those two exact ScreenFade
// messages; leave other screen fades untouched.
constexpr bool IsTf2TeleporterScreenFade(unsigned short duration, unsigned short holdTime,
                                          short fadeFlags, unsigned char red, unsigned char green,
                                          unsigned char blue, unsigned char alpha)
{
    const bool white = red == 255 && green == 255 && blue == 255;
    const bool regularTeleporter = duration == 128 && holdTime == 204 &&
                                   fadeFlags == 0x0001 && alpha == 100;
    const bool eurekaTeleportHome = duration == 128 && holdTime == 128 &&
                                    fadeFlags == 0x0001 && alpha == 255;
    return white && (regularTeleporter || eurekaTeleportHome);
}

// Suppress only recognized player-condition materials on the shared screen
// overlay slot. Other material overlays retain their native rendering.
constexpr bool ShouldSuppressScreenOverlay(bool fixEnabled, bool supportedGame, bool playingDemo,
                                           bool hltv, bool localPlayer, bool independentCamera,
                                           bool playerConditionOverlay)
{
    return ShouldIsolatePovPlayerEffects(fixEnabled, supportedGame, playingDemo, hltv,
                                         localPlayer, independentCamera) && playerConditionOverlay;
}

} // namespace Tf2PovFixes
} // namespace advancedfx
