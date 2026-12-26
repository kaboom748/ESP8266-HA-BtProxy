// SPDX-License-Identifier: GPL-3.0-or-later
// Passive extraction from kaboom748/ESP8266-BluetoothLE, NimBLE-ESP8266 0.4.0
// (9.5.3 bundle). Adapted from Bus.h, Radio85.h, RadioMemory.h, Receive.h,
// BleWave.h and the raw capture path in WemoPort.cpp. No BLE TX or HCI host.
#include "ble_rx.h"
#include <Arduino.h>
extern "C" {
#include <user_interface.h>
extern uint32_t *g_phyFuns;
}
extern "C" void set_rf_freq_offset(int,int,int);

extern "C" {
  uint32_t ble8266_bank[8194] __attribute__((section(".ble8266_bank"),used,aligned(4))) = {0x5258424c};
}

namespace ble8266 {
namespace {
constexpr uint32_t RX=0x60009b08;
static inline __attribute__((always_inline)) uint32_t rd(uint32_t a) {
  __asm__ __volatile__("memw" ::: "memory");
  return *(volatile uint32_t*)a;
}
static inline __attribute__((always_inline)) void wr(uint32_t a,uint32_t x) {
  *(volatile uint32_t*)a=x;
  __asm__ __volatile__("memw" ::: "memory");
}
static uint32_t crcRom() {
  uint32_t c=0xffffffffU;
  for (uint32_t i=0;i<65536;i+=4) {
    c ^= rd(0x40000000U+i);
    for(int j=0;j<32;j++) c=(c>>1)^((c&1)?0xEDB88320U:0U);
  }
  return ~c;
}
static constexpr uint32_t DONE=0x80000000U;
static inline __attribute__((always_inline)) uint32_t tick(){uint32_t x; __asm__ __volatile__("rsr %0,ccount":"=a"(x));return x;}
static constexpr uint32_t PC=0x60000594,PS=0x600005a0,MAC=0x3ff20c18;
static constexpr uint32_t T1=0x600005b8,T2=0x600005bc,T3=0x600005c4,GATE=0x40000;
static unsigned IRAM_ATTR pbget(unsigned d,unsigned bank){
  using Fn=uint32_t (*)(uint32_t,uint32_t);
  return ((Fn)0x400074d8)(d,bank)&511;
}
static bool IRAM_ATTR pbput(unsigned d,unsigned bank,unsigned value){
  if(d>7 || bank<1 || bank>2 || value>511 || (rd(PS)&DONE))return false;
  uint32_t cmd=(rd(PC)&0xffff0001U)|(bank<<14)|(value<<5)|(d<<2);
  wr(PC,cmd|2);
  uint32_t t=tick();
  while(rd(PS)&DONE)if(tick()-t>4000){wr(PC,cmd);return false;}
  wr(PC,cmd);
  return true;
}
static volatile uint32_t ioBad;
static uint8_t IRAM_ATTR io(uint32_t h,uint32_t w){
  const uint32_t a=0x60000d00u+h*4u;
  wr(a,w);
  uint32_t t=tick();
  while(rd(a)&(1u<<25))if(tick()-t>32000){ioBad=ioBad|(1u<<h);return 0;}
  return rd(a)>>16;
}
static uint8_t IRAM_ATTR ir(uint8_t b,uint8_t h,uint8_t r){return io(h,b|(r<<8));}
static void IRAM_ATTR iw(uint8_t b,uint8_t h,uint8_t r,uint8_t v){io(h,b|(r<<8)|(v<<16)|(1u<<24));}
constexpr uint32_t MAC_RX_CONTROL = 0x3FF20004;
static inline __attribute__((always_inline)) bool rx_held() {
  return (rd(MAC_RX_CONTROL) & (1u << 31)) == 0;
}
static bool IRAM_ATTR quiet(){
  return !((rd(T1)|rd(T2)|rd(T3))&GATE) && !(rd(PC)&2) && !(rd(PS)&DONE)
     && !(rd(0x3ff20e20)&0x80000000u) && !rd(0x3ff20e28);
}
static unsigned IRAM_ATTR sdm(){return ir(99,0,3)*65536u+ir(99,0,4)*256u+ir(99,0,5);}
static bool IRAM_ATTR lock(){
  uint32_t t=tick();
  while(!(ir(98,1,7)&128)){if(ioBad||tick()-t>160000)return false;}
  return !ioBad;
}
static inline __attribute__((always_inline)) unsigned now(){
  unsigned t;asm volatile("rsr.ccount %0":"=a"(t)::"memory");return t;
}
// Lower DRAM is owned by E20 from ARM until
// disarm. This function must stay in IRAM, and the CPU stack in upper DRAM.
constexpr uint32_t E20=0x3ff20e20,E24=E20+4,E4C=0x3ff20e4c;
constexpr uint32_t ARM=1u<<31,TR=1u<<19,FIN=1u<<18, WORDS=8192;
// All non-default BB clock writes are bracketed by a readback and
// restoration. No SDK/UART call while the BB clock is changed.
constexpr uint32_t DPR=0x3ff00014;
static inline void IRAM_ATTR barrier(){asm volatile("memw\nisync":::"memory");}
static bool IRAM_ATTR nominal(){
  return (rd(0x60000628)&0x8c)==0x88 && (rd(DPR)&1) && ir(103,4,1)==0x88&&
     ir(103,4,2)==0x91 && (ir(98,1,7)&128) && !ioBad;
}
static bool IRAM_ATTR __attribute__((noinline)) clockSet(unsigned div,unsigned n,unsigned uartDiv=0){
  // Switch the BB divider from the undoubled CPU clock, as in the
  // previously validated V16 clock transition. Leave the second divider
  // alone when it already matches. No flash or UART driver calls here.
  const uint32_t initial=rd(DPR);
  wr(DPR,initial&~1u);barrier();
  iw(103,4,1,div);
  if(uartDiv)U0D=uartDiv;
  if(ir(103,4,2)!=n)iw(103,4,2,n);
  barrier();
  uint32_t t=tick();while(tick()-t<1800){}
  wr(DPR,initial);barrier();
  return ir(103,4,1)==div&&ir(103,4,2)==n&&(ir(98,1,7)&128)&&!ioBad;
}
static bool IRAM_ATTR __attribute__((noinline)) restore(){
  bool ok=clockSet(0x88,0x91);
  if(!ok)ok=clockSet(0x88,0x91);
  return ok&&nominal();
}
struct Radio {
 uint32_t mac,rx,pc,e20,e4c;
 unsigned bg[5], x,y,g,h;
 uint8_t v,w,z;
 static constexpr unsigned ids[5]={2,7,1,6,0};
 void IRAM_ATTR open(){
   mac=rd(MAC);rx=rd(RX);pc=rd(PC);e20=rd(E20);e4c=rd(E4C);
   wr(MAC,0);wr(RX,rx|(1u<<27));wr(PC,pc|1);
   x=pbget(0,2);y=pbget(1,2);g=pbget(3,1);h=pbget(3,2);
   v=ir(119,0,9);w=ir(119,0,28);z=ir(124,1,21);
   for(int j=0;j<5;++j)bg[j]=pbget(ids[j],1);
   wr(E4C,0x03020100);
 }
 bool IRAM_ATTR receive(){
   bool ok=pbput(2,1,0x1c6);
   for(int j=4;j>0;--j)ok=pbput(ids[j],1,bg[j])&&ok;
   iw(119,0,9,v);iw(119,0,28,w);iw(124,1,21,z);
   return ok&&!ioBad&&pbput(0,2,x)&&pbput(1,2,y)&&pbput(3,1,0x60)&&pbput(3,2,6u+(3u<<3));
 }
 bool IRAM_ATTR close(){
   wr(E20,e20&~(ARM|TR|FIN));wr(E4C,e4c);
   bool ok=pbput(2,1,bg[0]);
   for(int j=4;j>0;--j)ok=pbput(ids[j],1,bg[j])&&ok;
   ok=pbput(3,1,g)&&ok;ok=pbput(3,2,h)&&ok;
   ok=pbput(0,2,x)&&ok;ok=pbput(1,2,y)&&ok;
   iw(119,0,9,v);iw(119,0,28,w);iw(124,1,21,z);
   for(int j=0;j<5;++j)ok=ok&&pbget(ids[j],1)==bg[j];
   ok=ok&&pbget(0,2)==x&&pbget(1,2)==y&&pbget(3,1)==g&&pbget(3,2)==h&&
       ir(119,0,9)==v&&ir(119,0,28)==w&&ir(124,1,21)==z&&!ioBad;
   wr(RX,rx);wr(PC,pc&~2u);wr(MAC,mac);
   return ok&&quiet()&&rd(E4C)==e4c&&ble8266_bank[WORDS]==0x16487531;
 }
};

namespace timing74 {
constexpr unsigned pivot(unsigned sample){
 return sample<64?64:sample>360?360:((sample+4u)&~7u);
}
// Grid shared by acquisition and tracking. All 49 positions are reachable.
// Start near the previous trigger offset to meet the turn-around deadline.
constexpr unsigned begin(unsigned center,unsigned pass){
 return pass==0?center-32:((pass==1)==(center>=208))?32:center+56;
}
constexpr unsigned end(unsigned center,unsigned pass){
 return pass==0?center+48:((pass==1)==(center>=208))?center-40:416;
}
constexpr int average16(int sum){return (sum+8)>>4;}
constexpr unsigned noise32(unsigned power,int i,int q,int x,int y){
 return (power - 2u*(unsigned(i)*x+unsigned(q)*y)
         +16u*(unsigned(x)*x+unsigned(y)*y))*2u;
}
constexpr unsigned weakThreshold(unsigned ref){
 unsigned limit=ref*4+44;
 return limit<1100?limit:1100;
}
constexpr unsigned openingThreshold(unsigned ref,unsigned profile){
 if(profile<2)return weakThreshold(ref);
 unsigned limit=ref*3+32;
 return limit<1100?limit:1100;
}
constexpr unsigned tailThreshold(unsigned ref,unsigned power){
 unsigned tail=power>2500u?ref*5u+450u:ref*3u+36u;
 if(power<2501u&&tail<power/5u)tail=power/5u;
 return tail>power/2u?power/2u:tail;
}
}

// ESP8266 instruction RAM accepts aligned word accesses. A byte reference
// into this area can trigger a load/store exception inside the RX deadline.
#ifdef ESP8266
#define WB_FAST_WORDS(name) __attribute__((section(".iram.text.wb83." #name),aligned(4)))
#else
#define WB_FAST_WORDS(name) __attribute__((aligned(4)))
#endif

namespace wb83 {
using Word=uint32_t;
struct RadioTable {
    Word v[256]{};
    constexpr RadioTable(){
        for(unsigned i=0;i<256;++i){
            Word crc=i,rev=0;
            for(unsigned j=0;j<8;++j){
                crc=(crc>>1)^((crc&1)?0xda6000u:0);
                rev=(rev<<1)|((i>>j)&1);
            }
            // Both lookup keys are bytes. Use the spare byte in each
            // reflected CRC-24 word for the corresponding bit reversal.
            v[i]=(crc<<8)|rev;
        }
    }
};
static constexpr RadioTable rxTable WB_FAST_WORDS(rx) {};
static inline __attribute__((always_inline)) Word loadWord(const Word *p){
#ifdef ESP8266
    Word x;
    // Explicit L32I prevents GCC from folding a mask into an L8UI/L16UI.
    // The memory operand also tracks stores when a fresh table is built.
    asm("l32i.n %0, %1, 0" : "=a"(x) : "a"(p), "m"(*p));
    return x;
#else
    return *p;
#endif
}
static inline __attribute__((always_inline)) Word crcEntry(uint8_t i){
    return loadWord(rxTable.v+i)>>8;
}
static inline __attribute__((always_inline)) unsigned reversed(uint8_t i){
    return loadWord(rxTable.v+i)&255u;
}
}  // namespace wb83

struct Frame {
 unsigned phase,match,start,samples,gate,energy,rest,decodeTicks,delay,at,header;
 unsigned trial,guard,floorAtPeak,peakTime,dc,scheduledAt,background;
 int slack;unsigned cut;
 uint8_t data[42];
};
static uint8_t mask[42];
static unsigned aaHint=160;
static void whiten(uint8_t *p, unsigned len, uint8_t channel) {
    unsigned r = channel | 0x40u;
    for (unsigned n=0; n<len; ++n)
        for (unsigned b=0; b<8; ++b) {
            p[n] ^= uint8_t((r&1u)<<b);
            r = (r>>1) ^ ((r&1u) ? 0x44u : 0u);
        }
}
template<unsigned fs>static inline __attribute__((always_inline)) int vote(const uint32_t* p){
 unsigned a=p[0],b=p[fs/2],c=p[fs];
 int i=int32_t(b<<22)>>22,q=int32_t(b<<12)>>22;
 return (i-(int32_t(a<<22)>>22))*((int32_t(c<<12)>>22)-q)
       -(q-(int32_t(a<<12)>>22))*((int32_t(c<<22)>>22)-i);
}
// Byte-wide discriminator for the 20 MS/s case. Share each end point
// with the next symbol. Evaluate the same cross product as vote<20>,
// Both packed 10-bit signed fields can be biased by 512 with one XOR.
// The offsets cancel in the differences, saving two shifts per bit.
static inline __attribute__((always_inline)) unsigned oct20(const uint32_t* p){
 unsigned x,i,q,j,r,u,v,t,w;
 #define WB_DBIT20(b) \
 "l32i %[u],%[p],(" #b "*80+40)\n" \
 "l32i %[v],%[p],(" #b "*80+80)\n" \
 "xor %[u],%[u],%[bias]\nxor %[v],%[v],%[bias]\n" \
 "extui %[j],%[u],0,10\nextui %[r],%[u],10,10\n" \
 "sub %[t],%[j],%[i]\nsub %[w],%[r],%[q]\n" \
 "extui %[i],%[v],0,10\nextui %[q],%[v],10,10\n" \
 "sub %[j],%[i],%[j]\nsub %[r],%[q],%[r]\n" \
 "mull %[w],%[w],%[j]\nmull %[t],%[t],%[r]\n" \
 "sub %[u],%[w],%[t]\n" \
 "extui %[u],%[u],31,1\n" \
 "addx2 %[x],%[x],%[u]\n"
 // Accumulate least significant bit first, then extract the reversal from the CRC table.
 asm volatile(
 "l32i %[v],%[p],0\nmovi %[x],0\n"
 "xor %[v],%[v],%[bias]\n"
 "extui %[i],%[v],0,10\nextui %[q],%[v],10,10\n"
 WB_DBIT20(0) WB_DBIT20(1) WB_DBIT20(2) WB_DBIT20(3)
 WB_DBIT20(4) WB_DBIT20(5) WB_DBIT20(6) WB_DBIT20(7)
 : [x]"=&a"(x),[i]"=&a"(i),[q]"=&a"(q),[j]"=&a"(j),[r]"=&a"(r),
   [t]"=&a"(t),[w]"=&a"(w),[u]"=&a"(u),[v]"=&a"(v)
 : [p]"a"(p),[bias]"a"(0x80200u) : "memory");
 #undef WB_DBIT20
 return wb83::reversed(x);
}
static bool IRAM_ATTR __attribute__((noinline,optimize("O2"))) variable(Frame& f,unsigned n,unsigned base,unsigned threshold,unsigned minimum,int dcI,int dcQ){
 constexpr unsigned ctl=0x6000057c;
 unsigned conf=(n+1)|0x8000;
 wr(E20,conf);wr(E20,conf|ARM);
 unsigned t=now();wr(E20,conf|ARM|TR);wr(E20,conf|ARM);
 unsigned quietCount=0;
 bool good=true;
 unsigned timeout=n*4+3600;
 while(now()-t<minimum*80){}
 while(!(rd(E20)&FIN)){
   while(rd(ctl)&DONE)if(now()-t>timeout){good=false;break;}
   if(!good)break;
   wr(ctl,base|2);
   while(!(rd(ctl)&DONE))if(now()-t>timeout){good=false;break;}
   int i=int32_t(rd(0x600005dc))>>9,q=int32_t(rd(0x600005e0))>>9;
   wr(ctl,base);
   i-=dcI;q-=dcQ;
   unsigned power=unsigned(i)*i+unsigned(q)*q;
   if(power<threshold)++quietCount;
   else if(power>threshold*2u||!quietCount)quietCount=0;
   else --quietCount;
   if(!good)break;
   if(quietCount>=3)break;
   if(now()-t>timeout){good=false;break;}
 }
 unsigned delta=now()-t;
 unsigned report=rd(E24);
 wr(E20,conf);
 f.start=t;f.cut=delta;
 f.samples=(delta>100)?(delta-100)/4:0;
 if(f.samples>n)f.samples=n;
 if(f.samples>(report&0xffffu))f.samples=report&0xffffu;
 return good&&!(rd(E20)&ARM)&&f.samples>1400;
}
// Leading edge from the BB estimator. Limit polling to the current
// connection window, then use the access address for precise alignment.
static bool IRAM_ATTR __attribute__((noinline,optimize("O2"))) trigger(unsigned span,Frame& f,unsigned n){
 const uint32_t ctl=0x6000057c;
 unsigned save=rd(ctl)&~DONE;
 if(save&2u)return false;
 unsigned base=(save&0x7ffa0001u)|1u|(7u<<2);
 unsigned t=now(),bg=0,j=0,prior=0,prevLimit=0;
 const unsigned trial=f.trial;
 int dcI=0,dcQ=0,sumI=0,sumQ=0;
 wr(ctl,base);
 bool ok=true;
 do{
   while(rd(ctl)&DONE)if(now()-t>span+5000){ok=false;break;}
   if(!ok)break;
   wr(ctl,base|2);
   while(!(rd(ctl)&DONE))if(now()-t>span+5000){ok=false;break;}
   if(!ok)break;
   int i=int32_t(rd(0x600005dc))>>9,q=int32_t(rd(0x600005e0))>>9;
   wr(ctl,base);
   // Measure this channel's static I/Q offset after the synthesizer settles.
   // The estimator alone uses these offsets. Never alter the E20 samples.
   if(j<22){
    if(j>=6){
     sumI+=i;sumQ+=q;
     bg+=unsigned(i)*i+unsigned(q)*q;
     if(j==21){
       dcI=timing74::average16(sumI);dcQ=timing74::average16(sumQ);
       f.dc=unsigned(dcI)*dcI+unsigned(dcQ)*dcQ;
       bg=timing74::noise32(bg,sumI,sumQ,dcI,dcQ);
       f.background=1u+(bg>>5);
     }
    }
   }else{
    i-=dcI;q-=dcQ;
    unsigned pow=unsigned(i)*i+unsigned(q)*q;
    if(pow>f.energy){
     f.energy=pow;
     if(trial){f.floorAtPeak=1+(bg>>5);f.peakTime=now()-t;}
    }
    unsigned ref=1+(bg>>5);
    // Strong edges start immediately. Weaker bursts must exceed
    // the rolling floor twice. Do not rely on a single weak peak.
    const unsigned weak=timing74::openingThreshold(ref,trial);
    if((pow>ref*12u&&pow>1100u)||(prior>prevLimit&&pow>weak)){
      unsigned tail=timing74::tailThreshold(ref,pow);
      ok=variable(f,n,base,tail,f.guard,dcI,dcQ);
      f.gate=f.start-t;f.energy=pow;
      if(trial){f.floorAtPeak=ref;f.peakTime=f.gate;}
      break;
    }
    prevLimit=weak;
    prior=pow;bg=bg-(bg>>5)+(pow<ref*4u?pow:ref*4u);
   }
   ++j;
 }while(now()-t<span);
 wr(ctl,save);
 return ok&&(rd(ctl)&~DONE)==save;
}
// Fast rejection uses the same decision as oct20 on two separated bits.
// Never accept an address until all four bytes pass at the same phase.
static inline __attribute__((always_inline)) bool prefix(const uint32_t* p,unsigned aa){
 if(unsigned(vote<20>(p)>0)!=(aa&1u))return false;
 if(unsigned(vote<20>(p+80)>0)!=((aa>>4)&1u))return false;
 return oct20(p)==(aa&255);
}
// Bound the search around an estimated symbol position, then validate
// all four AA bytes at the midpoint. No payload fixes or CRC retries.
static __attribute__((noinline,optimize("O3"))) bool IRAM_ATTR decodeAligned(Frame &f){
 const uint32_t *raw=ble8266_bank;
 constexpr uint32_t aa=0x8e89bed6u;
 // Trigger position depends on signal rise time. Try the last valid
 // region first. A hit on one octet is only a candidate. Confirm all
 // 32 AA bits before touching the header, even on the fallback path.
 unsigned best=0;
 f.phase=1;
 // A previous advertising packet can predict the sampling phase. The
 // complete access address and CRC must still match on this capture.
 if(aaHint>=32&&aaHint<=416){
   unsigned i=0;
   #pragma GCC unroll 1
   for(;i<4;++i)if(oct20(raw+aaHint+160*i)!=uint8_t(aa>>(8*i)))break;
   if(i==4)best=aaHint;
 }
 for(unsigned band=0;band<3u&&!best;++band){
   unsigned lo=timing74::begin(aaHint,band);
   unsigned hi=timing74::end(aaHint,band);
   unsigned first=0,last=0;
   for(unsigned off=lo;off<=hi+8;off+=8){
     if(off<=hi&&prefix(raw+off,aa)){
       if(!first)first=off;
       last=off;
     }else if(first){
       // Rejoin runs that straddle a search band boundary.
       if(first==lo&&lo>32&&oct20(raw+lo-8)==(aa&255))first-=8;
       if(last==hi&&hi<416&&oct20(raw+hi+8)==(aa&255))last+=8;
       unsigned mid=(first+last)>>1;
       // The first octet has already passed prefix() at a singleton.
       unsigned i=unsigned(mid==first);
       const uint32_t* cand=raw+mid+160*i;
       uint32_t rest=aa>>(8*i);
       for(;i<4;++i,cand+=160){
         if((rest&255)!=oct20(cand))break;
         rest>>=8;
       }
       if(i==4){best=mid;break;}
       first=last=0;
     }
   }
 }
 if(!best)return false;
 f.at=best;
 const uint32_t* p=raw+best+640;
 f.match=32;f.phase=2;
 if(best+960>=f.samples)return false;
 uint32_t crc=0xaaaaaau;
 unsigned limit=5;
 for(unsigned j=0;j<limit;++j,p+=160){
   unsigned x=oct20(p)^mask[j];
   f.data[j]=x;
   if(j==1){
     const unsigned type=f.data[0]&15;
     if((type!=0 && type!=2 && type!=6) || x>37 || x<6) return false;
     f.phase=3;f.header=x;limit=5+x;
     if(best+20*(32+8*limit)>=f.samples)return false;
   }
   if(j<limit-3)crc=(crc>>8)^wb83::crcEntry(uint8_t(crc^x));
 }
 f.phase=4;
 const uint8_t *q=f.data+limit-3;
 if(crc!=(uint32_t(q[0])|(uint32_t(q[1])<<8)|(uint32_t(q[2])<<16)))return false;
 f.phase=5;return true;
}

static inline __attribute__((always_inline)) void point3(const uint32_t* p,int& i,int& q){
 unsigned a=p[-1],b=p[0],c=p[1];
 i=(int32_t(a<<22)>>22)+(int32_t(b<<22)>>22)+(int32_t(c<<22)>>22);
 q=(int32_t(a<<12)>>22)+(int32_t(b<<12)>>22)+(int32_t(c<<12)>>22);
}
static __attribute__((noinline,optimize("O3"))) unsigned IRAM_ATTR octSmooth(const uint32_t* p){
 int i,q;point3(p,i,q);
 unsigned v=0;
 for(unsigned j=0;j<8;++j,p+=20){
   int b,d,c,e;point3(p+10,b,d);point3(p+20,c,e);
   int z=(b-i)*(e-d)-(d-q)*(c-b);
   v|=unsigned(z>0)<<j;
   i=c;q=e;
 }
 return v;
}

// After nominal clock restoration, retry a failed CRC near the matching
// access address. Every candidate must independently pass AA, length and CRC.
static bool smooth_advertisement(Frame &f) {
  if (f.phase < 2 || f.at < 5) return false;
  constexpr uint32_t aa = 0x8e89bed6u;
  for (unsigned i=0; i<3; ++i) {
    const unsigned off=i==0 ? f.at : i==1 ? f.at+4 : f.at-4;
    if (off+1441>=f.samples) continue;
    const uint32_t *p=ble8266_bank+off;
    unsigned k=0;
    for (; k<4; ++k,p+=160) if (octSmooth(p)!=uint8_t(aa>>(8*k))) break;
    if (k!=4) continue;
    f.data[0]=octSmooth(p)^mask[0];
    const unsigned len=f.data[1]=octSmooth(p+160)^mask[1];
    const unsigned type=f.data[0]&15;
    if (len<6 || len>37 || (type!=0 && type!=2 && type!=6)) continue;
    if (off+1441+160*len>=f.samples) continue;
    for (k=2; k<len+5; ++k) f.data[k]=octSmooth(p+160*k)^mask[k];
    uint32_t crc=0xaaaaaau;
    for (k=0; k<len+2; ++k) crc=(crc>>8)^wb83::crcEntry(uint8_t(crc^f.data[k]));
    const uint8_t *q=f.data+len+2;
    if (crc!=(uint32_t(q[0])|(uint32_t(q[1])<<8)|(uint32_t(q[2])<<16))) continue;
    f.at=off;
    f.header=len;
    return true;
  }
  return false;
}

// No Wi-Fi logical channel change. The BLE RX profile uses a 1 MHz IF.
static bool tune_rx(unsigned channel) {
  const int target = channel == 37 ? 2401 : channel == 38 ? 2425 : 2479;
  const int base = channel == 37 ? 2412 : channel == 38 ? 2427 : 2472;
  set_rf_freq_offset(1, base, (target - base) * 1024);
  delayMicroseconds(55);
  if (!lock()) return false;
  const unsigned value = sdm();
  const int64_t err = int64_t(target)*1000000*262144 - int64_t(value+2097152)*78000000;
  return !ioBad && llabs(err) <= int64_t(1800)*262144;
}

// The BB divider is temporarily halved. This entire transaction runs in IRAM,
// with no SDK calls, logging, allocation or BLE TX. Restore even on timeout.
static int IRAM_ATTR __attribute__((noinline)) acquire(Frame &f, unsigned window_us) {
  unsigned ps = xt_rsil(15);
  int status = 0;
  if (!rx_held()) status = -7;
  else if (!quiet()) status = -2;
  else {
    Radio radio;
    radio.open();
    if (!radio.receive()) status = -4;
    else if (!rx_held()) status = -7;
    else {
      const unsigned baud = U0D;
      if (!clockSet(0x48,0x91,(baud+1)/2)) status = -5;
      else if (!trigger(window_us * 80u, f, 8120u)) status = -8;
      if (!clockSet(0x88,0x91,baud)) {
        status = restore() ? -5 : -6;
      }
      U0D = baud;
    }
    if (!radio.close() || !nominal()) status = -6;
    if (status == 0 && !rx_held()) status = -7;
  }
  xt_wsr_ps(ps);
  return status;
}

static bool verified;
}  // namespace

bool rx_ready() {
  uint32_t on_stack;
  verified = uintptr_t(ble8266_bank) == 0x3ffe8000u &&
             uintptr_t(&on_stack) >= 0x3fff0000u &&
             ESP.getCpuFreqMHz() == 160 &&
             uintptr_t(g_phyFuns) == 0x3fffc734u &&
             strcmp(system_get_sdk_version(), "2.2.2-dev(38a443e)") == 0 &&
             crcRom() == 0x04d80e19u;
  return verified;
}

int rx_window(uint8_t channel, Packet &out, unsigned window_us) {
  out.len=0;
  out.signal={};
  if(window_us<500 || window_us>10000) return -1;
  Frame f{};
  if (!verified || channel<37 || channel>39 ||
      uintptr_t(&f)<0x3fff0000u || ESP.getCpuFreqMHz()!=160) return -1;
  ioBad=0;
  if (!rx_held()) return -7;
  if (!quiet()) return -2;
  if (!nominal()) return -5;
  if (!tune_rx(channel)) return -3;
  if (!rx_held()) return -7;
  ble8266_bank[WORDS] = 0x16487531;
  f.guard=385;
  f.trial=1;
  const int status=acquire(f,window_us);
  if (status<0) {
    if (status==-6) verified=false;
    return status;
  }
  if (!f.samples) return 0;
  // No response deadline in passive mode. Only decode once E20 is disarmed,
  // the clock divider is nominal and the original interrupt level is back.
  memset(mask,0,sizeof(mask));
  whiten(mask,sizeof(mask),channel);
  if (!decodeAligned(f) && !smooth_advertisement(f)) return 0;
  aaHint=timing74::pivot(f.at);
  out.signal=RssiSample::measure(ble8266_bank,f.samples,f.at,channel);
  out.len=uint8_t(f.header+2);
  memcpy(out.pdu,f.data,out.len);
  return 1;
}

}  // namespace ble8266
