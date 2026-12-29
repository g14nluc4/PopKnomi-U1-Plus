#include <cmath>
#include <cassert>
#include <cstdint>
using std::isfinite;
enum Mode:uint8_t{SETUP,OFFLINE,IDLE,PRINTING,PAUSED,HEATING,COMPLETE,ERROR_STATE,DEMO,HOMING,LEVELING,CLEANING,TOOLCHANGE,HEATBED,HEATNOZZLE,SCREENSAVER,FLOW,SWEEP,FILCHECK,FILCUT,FILRETRACT,FILPURGE,FILPUSH};
#include "../src/action_phase.h"
int main(){
 assert(actionPhase(1,136,true)==LEVELING);
 assert(actionPhase(1,132,true)==FILCHECK);
 assert(actionPhase(1,134,true)==FILPURGE);
 assert(actionPhase(1,2,true)==LEVELING);
 assert(actionPhase(1,257,true)==HEATBED);
 assert(actionPhase(1,258,true)==LEVELING);
 assert(actionPhase(1,256,true)==LEVELING);
 assert(actionPhase(1,0,true)==IDLE);
 assert(actionPhase(3,258,false)==LEVELING);
 assert(actionPhase(3,256,false)==LEVELING);
 assert(actionPhase(1,136,false)==IDLE);
 assert(actionPhase(4,323,false)==FLOW);
 assert(actionPhase(5,384,false)==SWEEP);
 assert(actionPhase(9,576,false)==FILPUSH);
 assert(actionPhase(10,640,false)==FILRETRACT);
 assert(actionPhase(11,704,false)==FILPUSH);
 assert(actionPhase(1,999,true)==IDLE);
 assert(actionPhase(0,132,false)==IDLE);
 assert(lroundf(preferredProgress(.4458683f,.55f)*100)==45);
 assert(preferredProgress(0.f,.55f)==0.f);
 assert(preferredProgress(NAN,.55f)==.55f);
 assert(preferredProgress(1.3f,.55f)==.55f);
 assert(std::isnan(preferredProgress(NAN,NAN)));
}
