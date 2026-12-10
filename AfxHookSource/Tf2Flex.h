#pragma once

// TF2 named facial-flex animation, applied at the Source 2013 studio-render boundary.
bool Tf2FlexInstall(void *studioRender);

// Call once per frame from the engine thread with the current demo tick (including the sub-tick
// interpolation amount). Pass 0 when there is no demo tick. Drives mirv_flex blend / release.
void Tf2FlexOnPreRender(float tick);
