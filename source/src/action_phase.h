#pragma once
// Read-only translation, based on the Snapmaker U1 upstream machine_state_manager
// enum and the user's recorded print. IDLE is the sentinel for no known override.
static inline Mode actionPhase(int mainState,int code,bool printing){
  if(mainState==1 && !printing) return IDLE;
  if(code==1) return HOMING;
  if(mainState==0 || mainState==1 || mainState==3){
    switch(code){
      case 2: return LEVELING; // plate detection, shared visual
      case 256: case 258: return LEVELING;
      case 257: return HEATBED;
    }
  }
  if(mainState==1){
    switch(code){
      case 131: case 133: return FILPUSH;
      case 132: return FILCHECK;
      case 134: return FILPURGE;
      case 135: return FILRETRACT;
      case 136: return LEVELING;
    }
  }
  if((mainState==2||mainState==1) && code==200) return CLEANING;
  if((mainState==4||mainState==1) && code>=320 && code<=323) return FLOW;
  if((mainState==5||mainState==1) && code==384) return SWEEP;
  if((mainState==9 && code==576)||(mainState==11 && code==704)) return FILPUSH;
  if(mainState==10 && code==640) return FILRETRACT;
  return IDLE;
}
static inline float preferredProgress(float file,float display){
  return isfinite(file)&&file>=0.f&&file<=1.f?file:
    isfinite(display)&&display>=0.f&&display<=1.f?display:NAN;
}
