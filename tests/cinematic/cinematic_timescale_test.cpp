#include "shared/CinematicTimescale.h"
#include <cassert>
#include <limits>
#include <cmath>
int main(){
    using namespace advancedfx::CinematicTimescale;
    assert(ValidSpeed(0)&&ValidSpeed(.05)&&ValidSpeed(.5)&&ValidSpeed(8));
    assert(!ValidSpeed(-1)&&!ValidSpeed(.01)&&!ValidSpeed(9)&&!ValidSpeed(std::numeric_limits<double>::quiet_NaN()));
    assert(FixedFrameSeconds(60)==1.f/60&&FixedFrameSeconds(.02f)==.02f);
    assert(!FixedFrameSeconds(0)&&!FixedFrameSeconds(-60)&&!FixedFrameSeconds(100000));
    const float output=1.f/60,half=output*.5f;
    assert(MovieAudioStep(true,true,true,60,half)==output);
    assert(MovieAudioStep(true,true,true,60,0)==output);
    assert(MovieAudioStep(true,true,true,60,output*2)==output);
    assert(MovieAudioStep(false,true,true,60,half)==half);
    assert(MovieAudioStep(true,false,true,60,half)==half);
    assert(MovieAudioStep(true,true,false,60,half)==half);
    assert(MovieAudioStep(true,true,true,0,half)==half);
}
