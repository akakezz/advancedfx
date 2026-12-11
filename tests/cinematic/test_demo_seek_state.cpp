#include "shared/DemoSeekState.h"
#include <iostream>
#include <limits>
namespace { int failures=0; void Check(bool ok,const char *what){if(!ok){++failures;std::cerr<<"FAIL: "<<what<<"\n";}} }
int main()
{
 using namespace advancedfx::DemoSeekState;
 PendingSeek state; int completed=-1;
 Check(Evaluate(state,true,true,10,1000,completed)==UpdateResult::Inactive,"Uninitialized seek is inactive");
 Begin(state,100,200,0,0.0,1000);
 Check(state.IsActive()&&state.FromTick==100&&state.TargetTick==200,"Begin records ticks");
 Check(state.AfterSeekMode==0&&state.AfterSeekScale==0.0&&state.StartedAtMs==1000,"Begin snapshots policy and start time");
 Check(Evaluate(state,false,false,-1,1001,completed)==UpdateResult::Cancelled,"Playback interruption cancels");
 Check(Evaluate(state,true,false,-1,200000,completed)==UpdateResult::Pending,"Missing tick remains pending");
 Check(Evaluate(state,true,true,199,1001,completed)==UpdateResult::Pending,"Forward seek waits before target");
 Check(Evaluate(state,true,true,200,1002,completed)==UpdateResult::Completed&&completed==200,"Forward seek completes at target");
 Check(Evaluate(state,true,true,205,1002,completed)==UpdateResult::Completed&&completed==205,"Forward seek accepts passed target");
 Begin(state,200,100,1,0.0,2000);
 Check(Evaluate(state,true,true,200,2001,completed)==UpdateResult::Pending,"Backward seek waits at start tick");
 Check(Evaluate(state,true,true,100,2002,completed)==UpdateResult::Completed&&completed==100,"Backward seek completes at target");
 Check(Evaluate(state,true,true,99,2002,completed)==UpdateResult::Completed,"Backward seek retains one-tick tolerance");
 Begin(state,50,80,2,1.25,3000);
 Check(Evaluate(state,true,true,70,123000,completed)==UpdateResult::Pending,"Exact timeout boundary remains pending");
 Check(Evaluate(state,true,true,70,123001,completed)==UpdateResult::TimedOut,"Seek times out after 120 seconds");
 Begin(state,50,80,2,1.25,std::numeric_limits<std::uint32_t>::max()-255u);
 Check(Evaluate(state,true,true,70,100u,completed)==UpdateResult::Pending,"Elapsed time handles uint32 wrap");
 const std::uint32_t wrappedTimeout=state.StartedAtMs+120001u;
 Check(Evaluate(state,true,true,70,wrappedTimeout,completed)==UpdateResult::TimedOut,"Timeout survives counter wrap");
 Reset(state);
 Check(!state.IsActive()&&Evaluate(state,true,true,80,999999,completed)==UpdateResult::Inactive,"Reset clears seek");
 if(failures){std::cerr<<failures<<" demo seek state checks failed\n";return 1;}
 std::cout<<"Demo seek state tests passed\n";return 0;
}
