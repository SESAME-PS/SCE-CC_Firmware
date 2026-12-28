#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "controller.h"
#include "biquad.h"
#define FPWM 240000.0
#define N 5
#define SUB 10
enum{RAW2,MEAN2S,FMEAN1,FMEAN2S,ISR,CM4,ND};
static const char*dn[]={"raw tick x2","mean 1ms x2 same sign","filt+mean x1","filt+mean x2 same sign","ISR 0.5ms","CM4"};
typedef struct{double kp,ki,ref,R,Rs,vin,tol,tf,tend,par,ph,stepref,tstep,amp,off,fw,rstep,clamp;int fault,wave,det;}cfg;
static int fh;static double fhmax,fomax;
typedef struct{double vmax,vmin,trip,peak[ND],early,settle,over;}res;
static float vlog[4000];static float vol[4000];static int nlog=0;static double sse;static double smax;
static double wv(const cfg*c,double t){if(!c->wave)return(c->tstep>0&&t>=c->tstep)?c->stepref:c->ref;double p=fmod(t*c->fw,1),s=c->wave==1?sin(2*M_PI*p):c->wave==2?(p<.5?1:-1):2*p-1;return fmax(0,fmin(6,c->off+c->amp*s));}
static res run(cfg c){res r;memset(&r,0,sizeof r);r.trip=-1;r.early=-1;r.vmin=99;
 const double L=4.7e-6,C=33.5e-6,dt=1/FPWM/SUB,arc=1-exp(-dt/1e-5);double il=0,vc=0,a=0,b=c.vin,d=.05,dnx=.05,R=c.R;
 buck_controller_t k;controller_init(&k,c.kp,c.ki,1,2*N/FPWM,.05f,.95f);
 biquad_t fo,fi,fm;biquad_init(&fo,biquad_corner_for_divisor(32));fi=fo;fm=fo;biquad_prime(&fi,c.vin);biquad_prime(&fm,.05f*c.vin);
 int dly=-1,m=0,on=1,ns=0,hit[ND]={0};double stop=-1,s1=0,s2=0,m1=0,m2=0,p1=0,p2=0,praw=0,pr=0;float md=.05f,vi=c.vin,vo=0;long P=c.tend*FPWM,pt=c.ph*240;double fro=-1;
 for(long p=0;p<P;p++){double t=p/FPWM;if(c.rstep>0&&t>=c.tf)R=c.rstep;if(dly>=0&&dly--==0)d=dnx;if(stop>=0&&t>=stop)on=0;
  double e=(c.fault&&t>=c.tf)?1:0;
  for(int s=0;s<SUB;s++){double vsw=on?d*c.vin:(il>0?0:il<0?c.vin:vc),i2=il+(vsw-c.Rs*il-vc)/L*dt;if(!on&&il*i2<=0)i2=0;il=i2;vc+=(il-vc/R)/C*dt;
   double sg=vc,vs=c.vin;if(e){if(c.fault==1)sg=0;if(c.fault==3)sg=c.par+(vc-c.par)*exp(-(t-c.tf)/3e-4);if(c.fault==5)vs=c.vin*exp(-(t-c.tf)/2.6e-3);}
   a+=(sg-a)*arc;b+=(vs-b)*arc;if(t>=c.tf){if(vc>r.vmax)r.vmax=vc;if(vc<r.vmin)r.vmin=vc;}}
  if(c.tstep>0&&t>=c.tstep){if(fabs(vc-c.stepref)>.01*fabs(c.stepref-c.ref))r.settle=t-c.tstep;double o=c.stepref>c.ref?vc-c.stepref:c.stepref-vc;if(o>r.over)r.over=o;}
  if(p%N==0){vo=biquad_step(&fo,a);vi=biquad_step(&fi,b);
   if(nlog&&t>=c.tf){int i=(int)((t-c.tf)*48000+.5);if(i<nlog){vi=vlog[i];double q=vo-vol[i];sse+=q*q;if(fabs(q)>smax)smax=fabs(q);}}
   if(++m>=2){m=0;if(stop<0){controller_set_setpoint(&k,wv(&c,t));if(c.clamp>0){float ff=k.vout_ref/vi;k.duty_max=fminf(.95f,fmaxf(.05f,ff+c.clamp));k.duty_min=fmaxf(.05f,fminf(.95f,ff-c.clamp));}md=controller_update(&k,vi,vo);dnx=md;dly=2;}}
   double df=md*vi-vo,ff=biquad_step(&fm,md*vi)-vo;fh=fabs(ff)>c.tol?fh+1:0;if(fh>fhmax)fhmax=fh;if(t>=c.tf&&vo>fomax)fomax=vo;if(c.det==9&&fh>=24&&stop<0)stop=t+2e-5;s1+=df;s2+=ff;if(++ns==48){m1=s1/48;m2=s2/48;s1=s2=0;ns=0;
     double q;if(fabs(m1)<0)q=0;q=m1*p1>0?fmin(fabs(m1),fabs(p1)):0;if(q>r.peak[MEAN2S])r.peak[MEAN2S]=q;q=m2*p2>0?fmin(fabs(m2),fabs(p2)):0;if(q>r.peak[FMEAN2S])r.peak[FMEAN2S]=q;if(fabs(m2)>r.peak[FMEAN1])r.peak[FMEAN1]=fabs(m2);
     hit[MEAN2S]=m1*p1>0&&fmin(fabs(m1),fabs(p1))>c.tol;hit[FMEAN2S]=m2*p2>0&&fmin(fabs(m2),fabs(p2))>c.tol;hit[FMEAN1]=fabs(m2)>c.tol;p1=m1;p2=m2;}
   hit[ISR]=fabs(df)>c.tol?hit[ISR]+1:0;if(hit[ISR]>r.peak[ISR])r.peak[ISR]=hit[ISR];
   if(c.det==ISR&&hit[ISR]>=24&&stop<0){stop=t+2e-5;}
   praw=df;}
  if((p-pt)%240==0&&p>0){double q=fmin(fabs(praw),fabs(pr));if(q>r.peak[RAW2])r.peak[RAW2]=q;pr=praw;int z=c.det==RAW2?q>c.tol:(c.det>=MEAN2S&&c.det<=FMEAN2S)?hit[c.det]:0;if(z&&stop<0)stop=t+5e-6;}
  if(c.det==CM4&&t>=c.tf&&(p-10*pt)%2400==0&&fabs(praw)>c.tol&&stop<0)stop=t+.010;
  if(stop>=0&&r.trip<0&&r.early<0){if(stop<c.tf)r.early=stop;else r.trip=stop-c.tf;}
 }return r;}
static cfg B(void){cfg c;memset(&c,0,sizeof c);c.vin=6;c.Rs=.02;c.R=3.6;c.kp=.2;c.ki=100;c.ref=1;c.tf=.015;c.tend=.04;c.tol=.5;c.det=-1;return c;}
static double G[4][2]={{.1,20},{.2,100},{.3,123},{.6,20}};
int main(int n,char**v){char m=v[1][0];int g=n>2?atoi(v[2]):0;
 if(m=='V'){FILE*f=fopen(v[2],"r");char s[256];fgets(s,256,f);float t,a,b,d;int fl;while(fscanf(f,"%f,%f,%f,%f,%d",&t,&a,&b,&d,&fl)==5&&(fl&2))if(t>=-1){vlog[nlog]=a;vol[nlog++]=b;}
  for(double R=1;R<200;R*=1.9){cfg c=B();c.vin=5.994;c.R=R;c.Rs=.0055*R>.05?.05:.0055*R;c.tend=c.tf+nlog/48000.;sse=smax=0;res r=run(c);printf("load %.1f: VOUT model-log rms %.4f max %.4f V; model vmax %.3f\n",R,sqrt(sse/nlog),smax,r.vmax);}return 0;}
 if(m=='E'){double fr[]={50,100,250,333,470,500,730,1000,1500,2000,3000,4000,6000};
  for(int g=0;g<4;g++){fhmax=0;for(int w=0;w<=3;w++)for(int f=0;f<13;f++){cfg c=B();c.kp=G[g][0];c.ki=G[g][1];c.wave=w;c.fw=fr[f];c.amp=2.7;c.off=3;c.tf=1;if(!w){c.ref=f%2?.3:5.5;c.stepref=f%2?5.5:.3;c.tstep=.015+f*1e-4;}fh=0;run(c);}printf("KP %.1f filtered diff per sample: longest time above 0.5 V in normal operation %.3f ms\n",G[g][0],fhmax/48);
   double rf[]={.5,1,2,3,5};for(int i=0;i<5;i++){cfg c=B();c.kp=G[g][0];c.ki=G[g][1];c.ref=rf[i];c.fault=1;c.det=9;fh=0;res r=run(c);printf("   ref %.1f short: %.2f V, %.2f ms\n",rf[i],r.vmax,r.trip*1e3);}}
  double Rs[]={.005,.02,.05,.1};for(int i=0;i<4;i++){cfg c=B();c.vin=5.98;c.Rs=Rs[i];c.R=Rs[i]/.0055;c.ref=1;c.stepref=5.9;c.tstep=c.tf;fomax=0;res r=run(c);printf("step 1.0->5.9 V, Rs %.3f R %.1f: largest filtered VOUT %.3f V (record 5.823), real output peak %.2f V\n",c.Rs,c.R,fomax,r.vmax);}
  for(int q=0;q<2;q++)for(int i=0;i<3;i++){double rf[]={1,2,5};cfg c=B();c.ref=rf[i];c.fault=5;c.det=FMEAN2S;c.clamp=q*.1;c.ph=.5;res r=run(c);printf("DC link lost, trim limit %s, ref %.0f: %.2f V %.1f ms\n",q?"0.1":"off",rf[i],r.vmax,r.trip*1e3);}
  return 0;}
 if(m=='B'){double rf[]={.3,.5,1,2,3,5};for(int cl=0;cl<2;cl++)for(int i=0;i<6;i++){printf("KP %.1f KI %3.0f %s ref %.1f |",G[g][0],G[g][1],cl?"trim limit 0.1":"as now        ",rf[i]);for(int d=0;d<ND;d++){double a=0,b=0;int x=0,y=0;for(int p=0;p<10;p++){cfg c=B();c.kp=G[g][0];c.ki=G[g][1];c.ref=rf[i];c.fault=1;c.det=d;c.ph=p/10.;c.tf=.015+p*3.1e-4;c.clamp=cl*.1;res r=run(c);if(r.vmax>a)a=r.vmax;if(r.trip>b)b=r.trip;x+=r.early>=0;y+=r.early<0&&r.trip<0;}printf(" %.2fV %4.1fms%s%s|",a,b*1e3,x?" FALSE":"",y?" none":"");}puts("");}return 0;}
 if(m=='D'){double fr[]={50,100,250,333,470,500,730,1000,1500,2000,3000,4000,6000};const char*wn[]={"","sine","square","saw"};double all[ND]={0};
  for(int ld=0;ld<2;ld++)for(int w=1;w<=3;w++){double pk[ND]={0},fw[ND]={0};for(int f=0;f<13;f++)for(int p=0;p<4;p++){cfg c=B();c.kp=G[g][0];c.ki=G[g][1];c.R=ld?100:3.6;c.wave=w;c.fw=fr[f];c.amp=2.7;c.off=3;c.ph=p/4.;c.tend=.04;c.tf=1;res r=run(c);for(int d=0;d<ND;d++)if(r.peak[d]>pk[d]){pk[d]=r.peak[d];fw[d]=fr[f];}}
   printf("KP %.1f load %5.1f %-6s",G[g][0],ld?100.:3.6,wn[w]);for(int d=0;d<4;d++)printf(" | %s %.2f@%g",dn[d],pk[d],fw[d]);printf(" | ISR longest %.2f ms\n",pk[ISR]/48);}
  for(int ld=0;ld<2;ld++)for(int w=0;w<5;w++){double pk[ND]={0};double st=0,ov=0,st2=0,ov2=0;for(int p=0;p<10;p++){cfg c=B();c.kp=G[g][0];c.ki=G[g][1];c.R=ld?100:3.6;c.ph=p/10.;c.tf=1;double ts=.015+p*1.03e-4;
     if(w==0)c.ref=5.5;if(w==1){c.ref=.3;c.stepref=5.5;c.tstep=ts;}if(w==2){c.ref=5.5;c.stepref=.3;c.tstep=ts;}if(w==3){c.ref=3;c.tf=ts;c.rstep=.8;}if(w==4){c.ref=1;c.stepref=3;c.tstep=ts;}res r=run(c);for(int d=0;d<ND;d++)if(r.peak[d]>pk[d])pk[d]=r.peak[d];if(r.settle>st)st=r.settle;if(r.over>ov)ov=r.over;c.clamp=.1;r=run(c);if(r.settle>st2)st2=r.settle;if(r.over>ov2)ov2=r.over;}
   const char*q[]={"start 5.5","0.3->5.5","5.5->0.3","load step","1->3"};printf("KP %.1f load %5.1f %-9s",G[g][0],ld?100.:3.6,q[w]);for(int d=0;d<4;d++)printf(" | %.2f",pk[d]);printf(" | ISR %.2f ms | settle/over now %.2f ms %.2f V, trim limit %.2f ms %.2f V\n",pk[ISR]/48,st*1e3,ov,st2*1e3,ov2);}
  return 0;}
 if(m=='C'){double tl[]={.3,.5,.8};double rf[]={.5,1,2,5};struct{const char*n;int f;double p;}F[]={{"short",1,0},{"open->1.3",3,1.3},{"open->0.6",3,.6},{"DC link lost",5,0}};for(int f=0;f<4;f++)for(int i=0;i<4;i++){printf("%-12s ref %.1f",F[f].n,rf[i]);for(int q=0;q<3;q++){double a=0,b=0;int y=0;for(int p=0;p<10;p++){cfg c=B();c.ref=rf[i];c.fault=F[f].f;c.par=F[f].p;c.tol=tl[q];c.det=FMEAN2S;c.tf=.015+p*2.1e-4;c.ph=p/10.;c.tend=.1;res r=run(c);if(r.vmax>a)a=r.vmax;if(r.trip>b)b=r.trip;y+=r.trip<0;}printf(" | tol %.1f: %.2f V %.1f ms%s",tl[q],a,b*1e3,y?" none":"");}puts("");}return 0;}
}
