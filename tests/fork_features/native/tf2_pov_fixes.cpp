#include "shared/Tf2PovFixes.h"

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
}

int main()
{
    using namespace advancedfx::Tf2PovFixes;

    Check(ShouldSuppressDeathcam(true, true, false, true, DeathcamObserverMode),
          "A local TF2/TF2C POV deathcam update is suppressed");
    Check(ShouldSuppressDeathcam(true, true, false, true, FreezeCamObserverMode),
          "A local TF2/TF2C POV freeze-cam update is suppressed");
    Check(!ShouldSuppressDeathcam(true, false, false, true, DeathcamObserverMode),
          "Live gameplay is unaffected");
    Check(!ShouldSuppressDeathcam(true, true, true, true, FreezeCamObserverMode),
          "HLTV playback is unaffected");
    Check(!ShouldSuppressDeathcam(true, true, false, false, DeathcamObserverMode),
          "Other players' observer modes are unaffected");
    Check(!ShouldSuppressDeathcam(false, true, false, true, DeathcamObserverMode),
          "Unsupported games are unaffected");
    Check(IsFreezeCamSoundName("misc/freeze_cam.wav") &&
              IsFreezeCamSoundName("MISC/FREEZE_CAM.WAV") &&
              IsFreezeCamSoundName("!misc/freeze_cam.wav") &&
              IsFreezeCamSoundName("sound/misc/freeze_cam.wav") &&
              IsFreezeCamSoundName("sound\\misc\\freeze_cam.wav"),
          "The exact FreezeCam sample is recognized across case and sound prefixes");
    Check(!IsFreezeCamSoundName("misc/freeze_cam_snapshot.wav") &&
              !IsFreezeCamSoundName("other/freeze_cam.wav") &&
              !IsFreezeCamSoundName("misc/other.wav") &&
              !IsFreezeCamSoundName(nullptr),
          "Only the exact FreezeCam sample is selected for suppression");

    Check(!ShouldSuppressDeathcam(true, true, false, true, 6) &&
              !ShouldSuppressDeathcam(true, true, false, true, RoamingObserverMode),
          "POI and roaming observer modes are preserved");

    Check(ShouldSuppressScreenOverlay(true, true, true, false, true, true, true),
          "Enabled suppression hides local player-condition overlays during POV camera modes");
    Check(!ShouldSuppressScreenOverlay(false, true, true, false, true, true, true),
          "Disabling the preference restores local player-condition overlays");
    Check(!ShouldSuppressScreenOverlay(true, true, true, false, true, false, true),
          "The native POV camera retains player-condition overlays");
    Check(!ShouldSuppressScreenOverlay(true, true, true, false, false, true, true),
          "The native POV player's state is not substituted for other players");
    Check(!ShouldSuppressScreenOverlay(true, true, false, false, true, true, true),
          "Live gameplay retains player-condition overlays");
    Check(!ShouldSuppressScreenOverlay(true, true, true, true, true, true, true),
          "HLTV retains player-condition overlays");
    Check(!ShouldSuppressScreenOverlay(true, false, true, false, true, true, true),
          "Unsupported games retain player-condition overlays");

    Check(IsPlayerConditionOverlayMaterial("effects/imcookin") &&
              IsPlayerConditionOverlayMaterial("EFFECTS/INVULN_OVERLAY_RED") &&
              IsPlayerConditionOverlayMaterial("effects/jarate_overlay") &&
              IsPlayerConditionOverlayMaterial("effects/bleed_overlay") &&
              IsPlayerConditionOverlayMaterial("effects/stealth_overlay") &&
              IsPlayerConditionOverlayMaterial("effects/gas_overlay") &&
              IsPlayerConditionOverlayMaterial("effects/dodge_overlay") &&
              IsPlayerConditionOverlayMaterial("effects/milk_screen"),
          "Known TF2 player-condition overlay materials are recognized");
    Check(!IsPlayerConditionOverlayMaterial("overlays/env_screenoverlay") &&
              !IsPlayerConditionOverlayMaterial("effects/unrelated_overlay") &&
              !IsPlayerConditionOverlayMaterial(nullptr),
          "Map and unrelated screen overlays are excluded from suppression");
    Check(!ShouldSuppressScreenOverlay(true, true, true, false, true, true, false),
          "An unrelated overlay remains visible during an independent camera override");

    Check(ShouldIsolatePovPlayerEffects(true, true, true, false, true, true),
          "POV player-effect isolation activates for supported independent-camera demos");
    Check(!ShouldIsolatePovPlayerEffects(true, true, true, false, true, false) &&
              !ShouldIsolatePovPlayerEffects(true, true, true, true, true, true) &&
              !ShouldIsolatePovPlayerEffects(true, false, true, false, true, true),
          "Native camera, HLTV and unsupported games keep their player effects");

    Check(IsSniperScopeHudPanelName("HudScope") &&
              IsSniperScopeHudPanelName("HudScopeCharge") &&
              IsSniperScopeHudPanelName("HUDSCOPE"),
          "Only the Sniper scope HUD panels are selected");
    Check(!IsSniperScopeHudPanelName("HudScopeBackground") &&
              !IsSniperScopeHudPanelName("HudCrosshair") &&
              !IsSniperScopeHudPanelName(nullptr),
          "Unrelated HUD panels are excluded");

    Check(IsTf2TeleporterScreenFade(128, 204, 0x0001, 255, 255, 255, 100),
          "The regular TF2 teleporter arrival flash is recognized");
    Check(IsTf2TeleporterScreenFade(128, 128, 0x0001, 255, 255, 255, 255),
          "The Eureka Effect teleport-home white fade is recognized");
    Check(!IsTf2TeleporterScreenFade(128, 204, 0x0001, 255, 255, 255, 255) &&
              !IsTf2TeleporterScreenFade(128, 128, 0x0001, 255, 255, 255, 100) &&
              !IsTf2TeleporterScreenFade(128, 204, 0x0002, 255, 255, 255, 100) &&
              !IsTf2TeleporterScreenFade(256, 204, 0x0001, 255, 255, 255, 100) &&
              !IsTf2TeleporterScreenFade(128, 204, 0x0001, 255, 0, 0, 100),
          "Non-teleport fades with different alpha, flags, color or timing are preserved");

    if (failures)
    {
        std::cerr << failures << " POV demo-fix checks failed\n";
        return 1;
    }
    std::cout << "POV demo-fix tests passed\n";
    return 0;
}
