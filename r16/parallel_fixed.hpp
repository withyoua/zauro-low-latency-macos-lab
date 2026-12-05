#pragma once
#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#if JUCE_MAC
#include <pthread/qos.h>
#endif
#include <atomic>
#include <semaphore>
#include <thread>
#include <array>
#include <vector>

// The fixed-centre renderer already needs alignment delay. Compute its unpadded
// blocks on a worker; store results at their original sample positions.
class WarmFixed {
 static constexpr size_t capacity=16;
 struct Job {
  juce::AudioBuffer<float> samples;
  juce::MidiBuffer midi;
  std::vector<float> values;
  int count=0, channels=0;
  int64_t start=0;
 };
 std::array<Job,capacity> jobs;
 std::counting_semaphore<32> signal{0};
 std::atomic<uint64_t> finished{0};
 std::atomic<bool> stopping{false};
 uint64_t posted=0,consumed=0;
 int64_t frame=0;
 size_t mask=0;
 juce::AudioBuffer<float> aligned;
 std::thread worker;
 juce::AudioPluginInstance* instance=nullptr;
 void work(){
  juce::ScopedNoDenormals silenceDenormals;
#if JUCE_WINDOWS
  SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
#endif
  #if JUCE_MAC
  if(juce::SystemStats::getEnvironmentVariable("ZAURO_ROOM_DIAG","0").getIntValue()==2) pthread_set_qos_class_self_np(QOS_CLASS_UTILITY,0);
  #endif
  uint64_t id=0;
  for(;;){
   signal.acquire();
   if(stopping.load(std::memory_order_acquire))break;
   auto& j=jobs[id%capacity];auto& pars=instance->getParameters();
   for(int k=0;k<pars.size();++k)
    if(std::abs(pars[k]->getValue()-j.values[k])>1.e-6f)pars[k]->setValue(j.values[k]);
   juce::AudioBuffer<float> buf(j.samples.getArrayOfWritePointers(),j.channels,j.count);
   instance->processBlock(buf,j.midi);
   finished.store(++id,std::memory_order_release);finished.notify_one();
  }
 }
 void collect(){
  const auto limit=finished.load(std::memory_order_acquire);
  for(;consumed<limit;++consumed){
   auto& j=jobs[consumed%capacity];const int start=int(size_t(j.start)&mask);
   const int first=std::min(j.count,aligned.getNumSamples()-start);
   for(int c=0;c<j.channels;++c){
    aligned.copyFrom(c,start,j.samples,c,0,first);
    if(first<j.count)aligned.copyFrom(c,0,j.samples,c,first,j.count-first);
   }
  }
 }
 void awaitOne(){
  const auto expected=consumed;finished.wait(expected,std::memory_order_acquire);collect();
 }
public:
 ~WarmFixed(){stop();}
 bool active()const{return worker.joinable();}
 void start(juce::AudioPluginInstance& plugin,int channels,int block,int padding){
  stop();instance=&plugin;stopping=false;posted=consumed=0;finished=0;frame=0;
  int length=1;while(length<padding+(int(capacity)+2)*block)length*=2;mask=size_t(length-1);
  aligned.setSize(channels,length);aligned.clear();
  for(auto& j:jobs){j.samples.setSize(channels,block);j.values.resize(size_t(plugin.getParameters().size()));j.midi.ensureSize(256);}
  try{worker=std::thread([this]{work();});}catch(const std::system_error&){instance=nullptr;}
 }
 void stop(){
  if(!active())return;
  stopping.store(true,std::memory_order_release);signal.release();worker.join();
  while(signal.try_acquire()){} instance=nullptr;
 }
 void submit(const juce::AudioBuffer<float>& input,const juce::MidiBuffer& midi,const juce::Array<juce::AudioProcessorParameter*>& controls,juce::AudioProcessorParameter* center,float mode){
  collect();if(posted-consumed==capacity)awaitOne();
  auto& j=jobs[posted%capacity];
  j.count=input.getNumSamples();j.start=frame;j.channels=input.getNumChannels();
  for(int k=0;k<controls.size();++k)j.values[k]=(controls[k]==center?mode:controls[k]->getValue());
  j.midi.clear();j.midi.addEvents(midi,0,j.count,0);
  for(int c=0;c<j.channels;++c)j.samples.copyFrom(c,0,input,c,0,j.count);
  ++posted;
 }
 void blend(juce::AudioBuffer<float>& out,int channels,int pad,bool wantMusic,float& mix){
  const int n=out.getNumSamples();const auto last=frame+n-1-pad;
  if(!wantMusic||mix<1.f){
   collect();while(consumed<posted && jobs[consumed%capacity].start<=last)awaitOne();
   for(int i=0;i<n;++i){
    mix+=juce::jlimit(-1.f/128.f,1.f/128.f,float(wantMusic)-mix);
    size_t at=size_t(frame+i-pad)&mask;
    for(int c=0;c<channels;++c){const float f=aligned.getSample(c,int(at)),m=out.getSample(c,i);
     out.setSample(c,i,mix==1.f?m:f+mix*(m-f));}
   }
  }
  frame+=n;signal.release();
 }
};
