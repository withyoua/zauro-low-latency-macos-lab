#pragma once
#include <juce_dsp/juce_dsp.h>
#include <complex>
#include "decay_reference.hpp"
class LateRear {
 DecayReference referenceA,referenceB;
 DecayReference& destinationReference(){return towardA?referenceA:referenceB;} std::array<float,16384> hpLong{},hpShort{}; bool modelBlock=false;
 juce::dsp::FFT fft{12};
 juce::dsp::Convolution convolution, destinationA;
 int quietFrames=0;
 bool heardGap=false;
 float wetGain=1.f;
 bool towardA=false;
 std::array<float,4096> left{},right{};
 std::array<float,16384> pending{};
 std::array<float,8192> l{},r{},hp{};
 std::array<std::array<float,3584>,2> windows{};
 juce::AudioBuffer<float> wet;
 int64_t clock=0, event=-1000000;
 int lastRoom=-1; int tailLimitA=140000,tailLimitB=140000;
 bool enabled=false, mix=false;
 void analyse(int hops,int64_t end){
  const int width=hops*256;const auto begin=end-width;
  const auto& window=windows[hops==14?0:1];
  l.fill(0);r.fill(0);
  for(int j=0;j<width;++j){
   const auto i=size_t(begin+j)&4095;
   l[j]=left[i]*window[j];r[j]=right[i]*window[j];
  }
  fft.performRealOnlyForwardTransform(l.data(),true);
  fft.performRealOnlyForwardTransform(r.data(),true);
  for(int k=0;k<=4096;k+=2){
   const std::complex<double> a(l[k],l[k+1]),b(r[k],r[k+1]);
   const double ll=norm(a),rr=norm(b),dot=real(a*conj(b));
   std::complex<double> v{};
   if(ll>=1e-20 && rr>=1e-20){
    const auto p=dot*(a/ll+b/rr);const double pp=norm(p);
    if(pp>1e-12){
     const double d=real(conj(p)*(a+b));
     const double anti=dot < -1e-20 ? -dot*dot/(ll*rr):0.;
     const double gain=(1+anti)*(d-std::sqrt(std::max(0.,d*d-4*pp*dot)))/pp*(0.5/hops);
     v=gain*p*std::complex<double>(hp[k],hp[k+1]);
    }
   }
   l[k]=float(real(v));l[k+1]=float(imag(v));
  }
  fft.performRealOnlyInverseTransform(l.data());
  const int lo=hops==14?0:576,hi=hops==14?3840:1600;
  for(int j=lo;j<hi;++j){auto ix=size_t(begin+j)&16383;pending[ix]+=(hops==14?l[j]:-l[j]);if(modelBlock)(hops==14?hpLong:hpShort)[ix]+=l[j];}
 }
public:
 void prepare(double rate,int block,int inputs,int outputs,const juce::File& dir){
  enabled=false;clock=0;event=-1000000;lastRoom=-1;mix=false;
  left.fill(0);right.fill(0);pending.fill(0);hp.fill(0);
  if(rate!=48000 || inputs!=2 || (outputs!=12 && outputs!=14))return;
  juce::MemoryBlock h,kernel,alternate;
  if(!dir.getChildFile("center-hp-48k.f32").loadFileAsData(h) || h.getSize()!=511*4)return;
  if(!dir.getChildFile("rear"+juce::String(outputs)+".f32").loadFileAsData(kernel)||kernel.getSize()==0||kernel.getSize()%8!=0)return;
  memcpy(hp.data(),h.getData(),h.getSize());fft.performRealOnlyForwardTransform(hp.data(),true);
  for(int i=0;i<2;++i){
   int width=i==0?3584:1024;
   for(int j=0;j<width;++j)windows[i][j]=2.f*(1.f-std::abs(j-width*.5f)/(width*.5f));
  }
  if(!dir.getChildFile("forward"+juce::String(outputs)+".f32").loadFileAsData(alternate) || alternate.getSize()==0 || alternate.getSize()%8!=0)return;
  auto loadRoom=[&](juce::dsp::Convolution& convolution,const juce::MemoryBlock& kernel){
  const int len=int(kernel.getSize()/8);
  const float* data=static_cast<const float*>(kernel.getData());
  juce::AudioBuffer<float> ir(2,len);for(int i=0;i<2;++i)ir.copyFrom(i,0,data+i*len,len);
  convolution.loadImpulseResponse(std::move(ir),rate,juce::dsp::Convolution::Stereo::yes,juce::dsp::Convolution::Trim::no,juce::dsp::Convolution::Normalise::no);
  convolution.prepare({rate,(juce::uint32)block,2});convolution.reset();
  };
  referenceA.prepare(dir,outputs,block,rate);referenceB.prepare(dir.getChildFile("roomB"),outputs,block,rate);
  tailLimitA=38500+int(alternate.getSize()/8);tailLimitB=38500+int(kernel.getSize()/8);
  loadRoom(convolution,kernel);loadRoom(destinationA,alternate);
  wet.setSize(2,block);enabled=convolution.getLatency()==0 && destinationA.getLatency()==0;
 }
 void process(const juce::AudioBuffer<float>& input,int room,bool allowed){
  mix=false;if(!enabled)return;
  if(((room==11 && lastRoom==2)||(room==2 && lastRoom==11)) && allowed){
   towardA=(room==2);
   if(destinationReference().active()){destinationReference().reset();hpLong.fill(0);hpShort.fill(0);}
   event=clock;quietFrames=0;heardGap=false;wetGain=1.f;pending.fill(0);(towardA?destinationA:convolution).reset();
  }
  lastRoom=room;
  if(!allowed || room!=(towardA?2:11))event=-1000000;
  const int n=input.getNumSamples();if(n>wet.getNumSamples())return;
  mix=clock-event<(towardA?tailLimitA:tailLimitB); modelBlock=destinationReference().active() && mix && clock-event<44000;
  auto* a=wet.getWritePointer(0);auto* b=wet.getWritePointer(1);
  for(int j=0;j<n;++j,++clock){
   const size_t i=size_t(clock)&4095;
   left[i]=input.getSample(0,j);right[i]=input.getSample(1,j);
   const auto elapsed=clock-event;
   if(elapsed<40000 && ((clock+1)&255)==0){analyse(14,clock+1);analyse(4,clock+1);}
   auto& sample=pending[size_t(clock-4096)&16383];
   const float weight=elapsed<5375?0.f:juce::jlimit(0.f,1.f,float(38500-elapsed)/2400.f);
   a[j]=b[j]=sample*weight;sample=0.f;
   if(modelBlock){
    auto& ph=hpLong[size_t(clock-4096)&16383];auto& ps=hpShort[size_t(clock-704)&16383];
    destinationReference().feed(j,elapsed,left[size_t(clock-959)&4095],right[size_t(clock-959)&4095],ps,ph);
    ps=ph=0.f;
   }
  }
  if(modelBlock)destinationReference().render(n);
  if(mix){
   auto block=juce::dsp::AudioBlock<float>(wet).getSubBlock(0,size_t(n));
   juce::dsp::ProcessContextReplacing<float> context(block);(towardA?destinationA:convolution).process(context);
   // The tail compensator bridges a gap; sustained music already excites the destination room.
   for(int i=0;i<n;++i){
    const auto peak=std::max(std::abs(input.getSample(0,i)),std::abs(input.getSample(1,i)));
    quietFrames=peak<1.e-5f?std::min(quietFrames+1,576):0;
    if(quietFrames==576)heardGap=true;
    const auto sinceChange=clock-n+i-event;
    const float target=(heardGap || sinceChange<12000)?1.f:0.f;
    wetGain+=juce::jlimit(-1.f/4800,1.f/768,target-wetGain);
    a[i]*=wetGain;b[i]*=wetGain;
   }
  }
 }
 bool detectedGap()const noexcept{return heardGap;}
 void add(juce::AudioBuffer<float>& out,int rear){
  if(mix)for(int i=0;i<2;++i)out.addFrom(rear+i,0,wet,i,0,out.getNumSamples());
  if(mix && modelBlock)destinationReference().mix(out,rear);
 }
};
