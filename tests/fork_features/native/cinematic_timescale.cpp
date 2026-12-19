#include "shared/CinematicTimescale.h"
#include <cassert>
#include <limits>
int main(){
    using namespace advancedfx::CinematicTimescale;
    assert(ValidSpeed(0)&&ValidSpeed(.05)&&ValidSpeed(.5)&&ValidSpeed(8));
    assert(!ValidSpeed(-1)&&!ValidSpeed(.01)&&!ValidSpeed(9)&&!ValidSpeed(std::numeric_limits<double>::quiet_NaN()));
}
