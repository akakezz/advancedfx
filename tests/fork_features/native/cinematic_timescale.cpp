#include "shared/CinematicTimescale.h"
#include <cassert>
#include <limits>
#include <cmath>
int main(){
    using namespace advancedfx::CinematicTimescale;
    assert(ValidSpeed(0)&&ValidSpeed(.05)&&ValidSpeed(.5)&&ValidSpeed(8));
    assert(!ValidSpeed(-1)&&!ValidSpeed(.01)&&!ValidSpeed(9)&&!ValidSpeed(std::numeric_limits<double>::quiet_NaN()));
    assert(FixedFrameSeconds(60)==1.f/60.f);
    assert(FixedFrameSeconds(.02f)==.02f);
    assert(!FixedFrameSeconds(0)&&!FixedFrameSeconds(-60)&&!FixedFrameSeconds(100000));
    const float real=1.f/60.f,nativeHalf=real*.5f;
    assert(MovieAudioStep(true,true,true,.5f,real,nativeHalf)==real);
    assert(MovieAudioStep(true,true,true,1.f,real,real)==real);
    assert(MovieAudioStep(true,true,true,0.f,real,nativeHalf)==nativeHalf);
    assert(MovieAudioStep(true,true,true,-1.f,real,nativeHalf)==nativeHalf);
    assert(MovieAudioStep(true,true,true,.5f,0.f,nativeHalf)==nativeHalf);
    assert(MovieAudioStep(true,true,true,.5f,-real,nativeHalf)==nativeHalf);
    assert(MovieAudioStep(false,true,true,.5f,real,nativeHalf)==nativeHalf);
    assert(MovieAudioStep(true,false,true,.5f,real,nativeHalf)==nativeHalf);
    assert(MovieAudioStep(true,true,false,.5f,real,nativeHalf)==nativeHalf);
}
