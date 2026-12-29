#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "controller.h"
#include "biquad.h"
#define FPWM 240000.0
#define N 5
#define SUB 10
enum{RAW2,MEAN2S,FMEAN1,FMEAN2S,ISR,CM4,ND,CM4M};
static const char*dn[]={"raw tick x2","mean 1ms x2 same sign","filt+mean x1","filt+mean x2 same sign","ISR 0.5ms","CM4"};
typedef struct{double kp,ki,ref,R,Rs,vin,tol,tf,tend,par,ph,stepref,tstep,amp,off,fw,rstep,clamp,floor;int fault,wave,det;}cfg;
static int fh;static double fhmax,fomax;
typedef struct{double vmax,vmin,trip,peak[ND],early,settle,over;}res;
static float vlog[4000];static float vol[4000];static int nlog=0;static double sse;static double smax;
static double wv(const cfg*c,double t){if(!c->wave)return(c->tstep>0&&t>=c->tstep)?c->stepref:c->ref;double p=fmod(t*c->fw,1),s=c->wave==1?sin(2*M_PI*p):c->wave==2?(p<.5?1:-1):2*p-1;return fmax(0,fmin(6,c->off+c->amp*s));}
static res run(cfg c){res r;memset(&r,0,sizeof r);r.trip=-1;r.early=-1;r.vmin=99;
 const double L=4.7e-6,C=33.5e-6,dt=1/FPWM/SUB,arc=1-exp(-dt/1e-5);double il=0,vc=0,a=0,b=c.vin,d=.05,dnx=.05,R=c.R;
 buck_controller_t k;controller_init(&k,c.kp,c.ki,1,2*N/FPWM,.05f,.95f);
 biquad_t fo,fi,fm;biquad_init(&fo,biquad_corner_for_divisor(32));fi=fo;fm=fo;biquad_prime(&fi,c.vin);biquad_prime(&fm,.05f*c.vin);
 static int lat;lat=0;int dly=-1,m=0,on=1,ns=0,hit[ND]={0};double stop=-1,s1=0,s2=0,m1=0,m2=0,p1=0,p2=0,praw=0,pr=0;float md=.05f,vi=c.vin,vo=0;long P=c.tend*FPWM,pt=c.ph*240;double fro=-1;
 for(long p=0;p<P;p++){double t=p/FPWM;if(c.rstep>0&&t>=c.tf)R=c.rstep;if(dly>=0&&dly--==0)d=dnx;if(stop>=0&&t>=stop)on=0;
  double e=(c.fault&&t>=c.tf)?1:0;
  for(int s=0;s<SUB;s++){double vsw=on?d*c.vin:(il>0?0:il<0?c.vin:vc),i2=il+(vsw-c.Rs*il-vc)/L*dt;if(!on&&il*i2<=0)i2=0;il=i2;vc+=(il-vc/R)/C*dt;
   double sg=vc,vs=c.vin;if(e){if(c.fault==1)sg=0;if(c.fault==3)sg=c.par+(vc-c.par)*exp(-(t-c.tf)/3e-4);if(c.fault==5)vs=c.vin*exp(-(t-c.tf)/2.6e-3);}
   a+=(sg-a)*arc;b+=(vs-b)*arc;if(t>=c.tf){if(vc>r.vmax)r.vmax=vc;if(vc<r.vmin)r.vmin=vc;}}
  if(c.tstep>0&&t>=c.tstep){if(fabs(vc-c.stepref)>.01*fabs(c.stepref-c.ref))r.settle=t-c.tstep;double o=c.stepref>c.ref?vc-c.stepref:c.stepref-vc;if(o>r.over)r.over=o;}
  if(p%N==0){vo=biquad_step(&fo,a);vi=biquad_step(&fi,b);
   if(nlog&&t>=c.tf){int i=(int)((t-c.tf)*48000+.5);if(i<nlog){vi=vlog[i];double q=vo-vol[i];sse+=q*q;if(fabs(q)>smax)smax=fabs(q);}}
   if(++m>=2){m=0;if(stop<0){controller_set_setpoint(&k,wv(&c,t));if(c.clamp>0){float ff=k.vout_ref/fmaxf(vi,(float)c.floor);k.duty_max=fminf(.95f,fmaxf(.05f,ff+c.clamp));k.duty_min=.05f;}md=controller_update(&k,vi,vo);dnx=md;dly=2;}}
   double df=md*vi-vo,ff=biquad_step(&fm,md*vi)-vo;fh=fabs(ff)>c.tol?fh+1:0;if(fh>fhmax)fhmax=fh;if(t>=c.tf&&vo>fomax)fomax=vo;if(c.det==9&&fh>=24&&stop<0)stop=t+2e-5;s1+=df;s2+=ff;if(++ns==48){m1=s1/48;m2=s2/48;s1=s2=0;ns=0;
     double q;if(fabs(m1)<0)q=0;q=m1*p1>0?fmin(fabs(m1),fabs(p1)):0;if(q>r.peak[MEAN2S])r.peak[MEAN2S]=q;q=m2*p2>0?fmin(fabs(m2),fabs(p2)):0;if(q>r.peak[FMEAN2S])r.peak[FMEAN2S]=q;if(fabs(m2)>r.peak[FMEAN1])r.peak[FMEAN1]=fabs(m2);
     hit[MEAN2S]=m1*p1>0&&fmin(fabs(m1),fabs(p1))>c.tol;hit[FMEAN2S]=m2*p2>0&&fmin(fabs(m2),fabs(p2))>c.tol;hit[FMEAN1]=fabs(m2)>c.tol;p1=m1;p2=m2;if(hit[FMEAN2S])lat=1;}
   hit[ISR]=fabs(df)>c.tol?hit[ISR]+1:0;if(hit[ISR]>r.peak[ISR])r.peak[ISR]=hit[ISR];
   if(c.det==ISR&&hit[ISR]>=24&&stop<0){stop=t+2e-5;}
   praw=df;}
  if((p-pt)%240==0&&p>0){double q=fmin(fabs(praw),fabs(pr));if(q>r.peak[RAW2])r.peak[RAW2]=q;pr=praw;int z=c.det==RAW2?q>c.tol:(c.det>=MEAN2S&&c.det<=FMEAN2S)?hit[c.det]:0;if(z&&stop<0)stop=t+5e-6;}
  if(c.det==CM4M&&lat&&(p-10*pt)%2400==0&&stop<0)stop=t+2e-5;if(c.det==CM4&&t>=c.tf&&(p-10*pt)%2400==0&&fabs(praw)>c.tol&&stop<0)stop=t+.010;
  if(stop>=0&&r.trip<0&&r.early<0){if(stop<c.tf)r.early=stop;else r.trip=stop-c.tf;}
 }return r;}
static cfg B(void){cfg c;memset(&c,0,sizeof c);c.vin=6;c.Rs=.02;c.R=3.6;c.kp=.2;c.ki=100;c.ref=1;c.tf=.015;c.tend=.04;c.tol=.5;c.det=-1;return c;}
static double G[4][2]={{.1,20},{.2,100},{.3,123},{.6,20}};
int main(int n,char**v){double rf[]={.5,1,2,3,5};int F[]={1,5};const char*fn[]={"V_PS short","DC link lost"};
struct{const char*n;double cl,fl;int d;}M[]={{"no limit, CM7 tick",0,0,FMEAN2S},{"no limit, CM4 means",0,0,CM4M},{"limit 0.1, CM7 tick",.1,0,FMEAN2S},{"limit 0.1, CM4 means",.1,0,CM4M},{"limit 0.1 floor 5 V, CM7 tick",.1,5,FMEAN2S},{"limit 0.1 floor 5 V, CM4 means",.1,5,CM4M}};
int g=atoi(v[1]);for(int f=0;f<2;f++)for(int m=0;m<6;m++){printf("KP %.1f %-13s %-31s",G[g][0],fn[f],M[m].n);for(int i=0;i<5;i++){double a=0,b=0;int y=0;for(int p=0;p<20;p++){cfg c=B();c.kp=G[g][0];c.ki=G[g][1];c.ref=rf[i];c.fault=F[f];c.det=M[m].d;c.clamp=M[m].cl;c.floor=M[m].fl;c.tf=.015+p*5.1e-4;c.tend=c.tf+.045;c.ph=0;res r=run(c);if(r.vmax>a)a=r.vmax;if(r.trip>b)b=r.trip;y+=r.trip<0;}printf(" | %.1f: %.2fV %4.1fms%s",rf[i],a,b*1e3,y?"*":"");}puts("");}
}