// Replay of the logged VIN/VOUT through the real controller.c: predicted duty against the logged duty.
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "controller.h"
int main(int c,char**v){ // file kp ki ref
  FILE*f=fopen(v[1],"r"); char b[256]; fgets(b,256,f);
  buck_controller_t k; controller_init(&k,atof(v[2]),atof(v[3]),1,1/24000.f,.05f,.95f); controller_set_setpoint(&k,atof(v[4]));
  float t,vi,vo,d; int fl,n=0,first=1; double e2=0,mx=0,tm=0;
  while(fscanf(f,"%f,%f,%f,%f,%d",&t,&vi,&vo,&d,&fl)==5){
    if(!(fl&2)) break;
    if(!(fl&1)) continue;
    if(first){ k.error_prev=k.vout_ref-vo; k.integrator=d-k.vout_ref/vi-k.kp*(k.vout_ref-vo); first=0; continue;}
    float p=controller_update(&k,vi,vo); double e=p-d; e2+=e*e;n++; if(fabs(e)>mx){mx=fabs(e);tm=t;}
  }
  printf("kp %s ki %s: n %d rms %.5f max %.5f at %.3f ms\n",v[2],v[3],n,sqrt(e2/n),mx,tm);}
