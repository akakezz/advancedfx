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
          "Enabled suppression hides any screen-overlay material during POV camera modes");
    Check(!ShouldSuppressScreenOverlay(false, true, true, false, true, true, true),
          "Disabling the preference restores screen-overlay materials");
    Check(!ShouldSuppressScreenOverlay(true, true, true, false, true, false, true),
          "The native POV camera retains screen-overlay materials");
    Check(!ShouldSuppressScreenOverlay(true, true, true, false, false, true, true),
          "The native POV player's state is not substituted for other players");
    Check(!ShouldSuppressScreenOverlay(true, true, false, false, true, true, true),
          "Live gameplay retains screen-overlay materials");
    Check(!ShouldSuppressScreenOverlay(true, true, true, true, true, true, true),
          "HLTV retains screen-overlay materials");
    Check(!ShouldSuppressScreenOverlay(true, false, true, false, true, true, true),
          "Unsupported games retain screen-overlay materials");

    Check(!ShouldSuppressScreenOverlay(true, true, true, false, true, true, false),
          "A null screen-overlay slot has nothing to suppress");

    Check(ShouldIsolatePovPlayerEffects(true, true, true, false, true, true),
          "POV player-effect isolation activates for supported independent-camera demos");
    Check(!ShouldIsolatePovPlayerEffects(true, true, true, false, true, false) &&
              !ShouldIsolatePovPlayerEffects(true, true, true, true, true, true) &&
              !ShouldIsolatePovPlayerEffects(true, false, true, false, true, true),
          "Native camera, HLTV and unsupported games keep their player effects");

    Check(IsFullscreenHudOverlayPanel(0, 0, 1920, 1080, 1920, 1080, 0),
          "A full-screen leaf HUD panel is recognized as an overlay");
    Check(!IsFullscreenHudOverlayPanel(0, 0, 1920, 1080, 1920, 1080, 2) &&
              !IsFullscreenHudOverlayPanel(20, 20, 1880, 1060, 1920, 1080, 0) &&
              !IsFullscreenHudOverlayPanel(0, 0, 640, 40, 1920, 1080, 0) &&
              !IsFullscreenHudOverlayPanel(0, 0, 1920, 1080, 0, 1080, 0),
          "HUD containers, inset widgets, small widgets and invalid viewports are not classified as full-screen overlays");

    Check(IsSniperScopeChargeHudPanel("HudScopeCharge") &&
              IsSniperScopeChargeHudPanel("hudscopecharge") &&
              IsSniperScopeChargeHudPanel("HUDSCOPECHARGE") &&
              !IsSniperScopeChargeHudPanel("HudScope") &&
              !IsSniperScopeChargeHudPanel("HudMedicCharge") &&
              !IsSniperScopeChargeHudPanel(nullptr),
          "Only the named Sniper scope charge panel is selected, regardless of name casing");
    Check(ShouldSuppressHudPanel(true, "HudScopeCharge", 20, 20, 40, 24,
                                 1920, 1080, 0),
          "The small Sniper charge meter is hidden during independent POV camera isolation");
    Check(!ShouldSuppressHudPanel(false, "HudScopeCharge", 20, 20, 40, 24,
                                  1920, 1080, 0) &&
              !ShouldSuppressHudPanel(true, "HudMedicCharge", 20, 20, 40, 24,
                                      1920, 1080, 0),
          "Disabling isolation or drawing another small HUD widget leaves it visible");
    Check(ShouldSuppressHudPanel(true, nullptr, 0, 0, 1920, 1080,
                                 1920, 1080, 0) &&
              !ShouldSuppressHudPanel(false, nullptr, 0, 0, 1920, 1080,
                                      1920, 1080, 0),
          "The existing full-screen overlay rule is retained and remains gated by camera isolation");

    if (failures)
    {
        std::cerr << failures << " POV demo-fix checks failed\n";
        return 1;
    }
    std::cout << "POV demo-fix tests passed\n";
    return 0;
}
