#include <cmath>
#include <cassert>
#include <cstdint>
struct PhaseTracker {
 bool hadPair=false,previousValid=false,homing=false,leveling=false;
 float a=0,b=0;uint32_t homingStart=0,settledAt=0;bool settled=false;
 void update(int mainState,int actionCode,bool busy,bool phasePresent,bool pairValid,float pa,float pb,uint32_t now){
   if(mainState==3&&actionCode==258)leveling=true;
   else if(!(mainState==3&&actionCode==256))leveling=false;
   if(!busy){homing=false;settled=false;}
   if(phasePresent){
     const bool changed=busy&&hadPair&&((previousValid&&!pairValid)||(pairValid&&(fabsf(pa-a)>0.001f||fabsf(pb-b)>0.001f)));
     if(changed&&!homing){homing=true;homingStart=now;settled=false;}
     if(homing&&!pairValid)settled=false;
     if(homing&&pairValid&&!settled){settled=true;settledAt=now;}
     if(pairValid){a=pa;b=pb;hadPair=true;}previousValid=pairValid;
   }
   // idle_timeout can stay Printing for a whole print; never latch homing indefinitely.
   if(homing&&(now-homingStart>=90000u||(settled&&now-settledAt>=12000u))){homing=false;settled=false;}
 }
};
struct ToolTracker {
 int previous=-1,from=-1;uint32_t since=0;bool live=false;
 bool update(bool printing,int selected,uint32_t now){
   if(!printing||selected<0){previous=-1;from=-1;live=false;return false;}
   if(previous>=0&&selected!=previous){from=previous;since=now;live=true;}
   previous=selected;
   if(live&&now-since>=3500u)live=false;
   return live;
 }
};
int main(){PhaseTracker p;p.update(0,0,false,true,true,12.875,.875,0);p.update(0,0,true,true,true,12.875,.875,500);assert(!p.homing);p.update(0,0,true,true,false,0,0,1000);assert(p.homing);p.update(0,0,true,true,true,12.75,.75,3000);assert(p.homing);p.update(0,0,false,true,true,12.75,.75,7000);assert(!p.homing);p.update(3,258,false,true,true,12.75,.75,8000);assert(p.leveling);p.update(3,256,true,true,true,12.75,.75,10000);assert(p.leveling);p.update(0,0,false,true,true,12.75,.75,11000);assert(!p.leveling);ToolTracker t;assert(!t.update(false,0,0));assert(!t.update(true,0,500));assert(!t.update(true,0,1000));assert(t.update(true,2,1500));assert(t.from==0);assert(t.update(true,2,4500));assert(!t.update(true,2,5000));assert(!t.update(false,2,5500));assert(!t.update(true,1,6000));assert(!t.update(true,-1,6100));assert(!t.update(true,0,6200));assert(t.update(true,3,6300));assert(!t.update(false,3,6400));return 0;}