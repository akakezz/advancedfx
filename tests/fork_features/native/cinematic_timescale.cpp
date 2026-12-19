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
    const float nativeTime=6.f,realTime=12.f;
    assert(MovieAudioTime(true,true,true,.5f,realTime,nativeTime)==realTime);
    assert(MovieAudioTime(true,true,true,2.f,realTime,nativeTime)==realTime);
    assert(MovieAudioTime(true,true,true,0.f,realTime,nativeTime)==nativeTime);
    assert(MovieAudioTime(true,true,false,.5f,realTime,nativeTime)==nativeTime);
    assert(MovieAudioTime(false,true,true,.5f,realTime,nativeTime)==nativeTime);
    assert(MovieAudioTime(true,false,true,.5f,realTime,nativeTime)==nativeTime);
    assert(MovieAudioTime(true,true,true,std::numeric_limits<float>::quiet_NaN(),realTime,nativeTime)==nativeTime);
    assert(MovieAudioTime(true,true,true,.5f,std::numeric_limits<float>::infinity(),nativeTime)==nativeTime);
}
