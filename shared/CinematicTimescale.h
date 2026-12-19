#pragma once
#include <cmath>
namespace advancedfx { namespace CinematicTimescale {
inline bool ValidSpeed(double speed) {
    return std::isfinite(speed)&&(speed==0||(speed>=.05&&speed<=8));
}
} }
