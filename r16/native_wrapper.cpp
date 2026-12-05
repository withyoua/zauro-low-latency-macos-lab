#include <juce_audio_utils/juce_audio_utils.h>
#include "late_rear.hpp"
#include "parallel_fixed.hpp"
#include "rear_level.hpp"
#include "rear_predictor.hpp"
#include "entry_reflections.hpp"
#include "room_handoff.hpp"
#include "fixed_room_transition.hpp"
#if JUCE_WINDOWS
#include <windows.h>
#else
#include <dlfcn.h>
#endif
using namespace juce;
extern "C" void* zauroHostedView(AudioPluginInstance*);

namespace {
File moduleDirectory(){
 #if JUCE_WINDOWS
 HMODULE module{};
 GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(&moduleDirectory),&module);
 wchar_t path[32768]{};
 GetModuleFileNameW(module,path,32768);
 File library{String(path)};
 #else
 Dl_info info{};
 if(!dladdr(reinterpret_cast<const void*>(&moduleDirectory),&info))return {};
 File library{String::fromUTF8(info.dli_fname)};
 #endif
 return library.getParentDirectory().getSiblingFile("Resources").getChildFile("Engine");
}
std::unique_ptr<AudioPluginInstance> openEngine(){
 VST3PluginFormat format;
 OwnedArray<PluginDescription> found;
 format.findAllTypesForFile(found,moduleDirectory().getChildFile("zAuro Pro 2D-3D Upmixer.vst3").getFullPathName());
 if(found.size()!=1)return {};
 String error;
 return format.createInstanceFromDescription(*found[0],48000,256,error);
}
class Parameter final:public AudioProcessorParameterWithID,public AudioProcessorParameter::Listener{
public:
 AudioProcessorParameter& inner;
 Parameter(AudioProcessorParameter& p,String id):AudioProcessorParameterWithID(ParameterID(id,1),p.getName(128)),inner(p){p.addListener(this);}
 void detach(){inner.removeListener(this);}
 float getValue()const override{return inner.getValue();}
 void setValue(float v)override{inner.setValue(v);}
 float getDefaultValue()const override{return inner.getDefaultValue();}
 String getLabel()const override{return inner.getLabel();}
 String getText(float v,int max)const override{return inner.getText(v,max);}
 float getValueForText(const String& s)const override{return inner.getValueForText(s);}
 int getNumSteps()const override{return inner.getNumSteps();}
 bool isDiscrete()const override{return inner.isDiscrete();}
 bool isBoolean()const override{return inner.isBoolean();}
 void parameterValueChanged(int,float v)override{sendValueChangedMessageToListeners(v);}
 void parameterGestureChanged(int,bool start)override{if(start)beginChangeGesture();else endChangeGesture();}
};
class Panel final:public AudioProcessorEditor,private ComponentListener{
 std::unique_ptr<AudioProcessorEditor> child;
public:
 Panel(AudioProcessor& host,AudioPluginInstance& engine):AudioProcessorEditor(host),child(engine.createEditorIfNeeded()){
  if(child){addAndMakeVisible(*child);setSize(child->getWidth(),child->getHeight());child->addComponentListener(this);}
  else setSize(400,300);
 }
 ~Panel()override{if(child)child->removeComponentListener(this);}
 void resized()override{if(child)child->setBounds(getLocalBounds());}
 void componentMovedOrResized(Component& c,bool,bool resized)override{if(resized)setSize(c.getWidth(),c.getHeight());}
};
// The original stereo Music render groups these settings at the quarter points.
static int rearRoomForAmbience(float value) noexcept {
    if (value < .25f) return 2;
    if (value < .50f) return 6;
    if (value < .75f) return 11;
    return 14;
}
class NativeAll final:public AudioProcessor{
 std::unique_ptr<AudioPluginInstance> engine;
 EntryReflections entry; Parameter *volumeControl=nullptr,*muteControl=nullptr,*soloControl=nullptr;
 RearPredictor rearPredictor; WarmFixed warm; RearLevel levels; bool target=false; LateRear late; Parameter* ambience=nullptr; Parameter* gate=nullptr; Parameter* wetLevel=nullptr;
 Parameter* center=nullptr;
 Parameter* bypass=nullptr;
 std::array<int,2> delays{-1,-1};
 std::array<std::unique_ptr<AudioPluginInstance>,2> renderers;
 std::array<int,2> modes{1,3};
 AudioBuffer<float> standby, fixedHistory;
 int lastProcessedRoom=-1;
 int diag=0;
 std::unique_ptr<AudioPluginInstance> destinationB, destinationA; RoomHandoff handoff; FixedRoomTransition fixedRoomTransition;
 int writeIndex=0;
 float activeMix=0.0f;
 int selected=0;
 bool ready=false;
 static BusesProperties buses(AudioPluginInstance* e){
  BusesProperties props;
  if(e)for(bool input:{true,false}){
   for(int i=0;i<e->getBusCount(input);++i){
    auto* bus=e->getBus(input,i);props.addBus(input,bus->getName(),bus->getDefaultLayout(),bus->isEnabledByDefault());
   }
  }
  return props;
 }
 static MemoryBlock componentState(const XmlElement& state){
  MemoryBlock component,result;
  copyXmlToBinary(state,component);
  XmlElement host("VST3PluginState");
  host.createNewChildElement("IComponent")->addTextElement(component.toBase64Encoding());
  copyXmlToBinary(host,result);return result;
 }
 int prepareRenderer(int family,int choice,double rate,int block,int fixedRoom=-1){
  // Query a fresh original engine with the actual input buses and sample rate.
  auto probe=openEngine();if(!probe||!probe->setBusesLayout(getBusesLayout()))return -1;
  MemoryBlock bytes;engine->getStateInformation(bytes);
  auto envelope=getXmlFromBinary(bytes.getData(),int(bytes.getSize()));
  if(!envelope)return -1;
  auto* component=envelope->getChildByName("IComponent");
  if(!component||!bytes.fromBase64Encoding(component->getAllSubText()))return -1;
  auto state=getXmlFromBinary(bytes.getData(),int(bytes.getSize()));
  if(!state)return -1;
  auto* mode=state->getChildByAttribute("id","centerMode");if(!mode)return -1;
  if(fixedRoom>=0)state->getChildByAttribute("id","ambience")->setAttribute("value",fixedRoom==1?.6875:.125);
  mode->setAttribute("value",choice);bytes=componentState(*state);
  probe->setStateInformation(bytes.getData(),int(bytes.getSize()));
  probe->setRateAndBufferSizeDetails(rate,block);probe->prepareToPlay(rate,block);
  const int latency=probe->getLatencySamples();if(fixedRoom==1)destinationB=std::move(probe);else if(fixedRoom==0)destinationA=std::move(probe);else renderers[family]=std::move(probe);return latency;
 }
 void updateDelay(){
  if(!ready||!center)return;
  const int index=jlimit(0,5,roundToInt(center->getValue()*5.0f));
  selected=index<3?0:1;modes[selected]=index;
  const int delay=jmax(delays[0],delays[1]);
  if(delay>=0 && getLatencySamples()!=delay)setLatencySamples(delay);
 }
 explicit NativeAll(std::unique_ptr<AudioPluginInstance> e):AudioProcessor(buses(e.get())),engine(std::move(e)){
  if(!engine)return;
  for(auto* p:engine->getParameters()){
   auto* hosted=dynamic_cast<HostedAudioProcessorParameter*>(p);
   String id=hosted?hosted->getParameterID():String(p->getParameterIndex());
   // The VST host supplies numeric IDs. Preserve the original automation IDs
   // instead of letting JUCE hash the already hashed numeric string again.
   for(const char* key:{"ambience","bass","bypass","center","centerLow","centerMode","centerWet","depth",
                        "divergence","eq","frontRear","gate","height","layout","mode","mute","phantomCenter",
                        "rearExtension","solo","space","strength","treble","volume"}){
    if(String(String(key).hashCode()&0x7fffffff)==id){id=key;break;}
   }
   auto* mirror=new Parameter(*p,id);
   addParameter(mirror);
   if(id=="volume")volumeControl=mirror; if(id=="mute")muteControl=mirror; if(id=="solo")soloControl=mirror;
   if(id=="ambience")ambience=mirror; if(id=="gate")gate=mirror; if(id=="centerWet")wetLevel=mirror;
   if(p->getName(128)=="Center mode")center=mirror;
   if(p==engine->getBypassParameter())bypass=mirror;
  }
 }
public:
 NativeAll():NativeAll(openEngine()){}
 ~NativeAll()override{warm.stop();for(auto* p:getParameters())static_cast<Parameter*>(p)->detach();}
 bool isBusesLayoutSupported(const BusesLayout& layout)const override{return engine&&engine->checkBusesLayoutSupported(layout);}
 void prepareToPlay(double rate,int block)override{
  diag=juce::SystemStats::getEnvironmentVariable("ZAURO_ROOM_DIAG","0").getIntValue();
  lastProcessedRoom=-1;releaseResources();if(!engine||!engine->setBusesLayout(getBusesLayout()))return;
  engine->setRateAndBufferSizeDetails(rate,block);engine->prepareToPlay(rate,block);
  const int current=center?jlimit(0,5,roundToInt(center->getValue()*5.0f)):1;
  modes={current<3?current:1,current>=3?current:3};
  delays={prepareRenderer(0,modes[0],rate,block),prepareRenderer(1,modes[1],rate,block)};
  standby.setSize(jmax(getTotalNumInputChannels(),getTotalNumOutputChannels()),block);
  const int padding=jmax(0,delays[1]-delays[0]);
  fixedHistory.setSize(standby.getNumChannels(),jmax(1,padding));
  late.prepare(rate,block,getTotalNumInputChannels(),getTotalNumOutputChannels(),moduleDirectory().getSiblingFile("LateRear"));
  const auto main=getChannelLayoutOfBus(false,0); const int out=getTotalNumOutputChannels();
  target=rate==48000 && getTotalNumInputChannels()==2 && (out==12||out==14) && main.size()==out
      && main.getTypeOfChannel(out-2)==AudioChannelSet::leftSurroundRear && main.getTypeOfChannel(out-1)==AudioChannelSet::rightSurroundRear;
  if(target)entry.prepare(rate,block,out,moduleDirectory().getSiblingFile("LateRear"));
  if(target)rearPredictor.prepare(rate,block,out,moduleDirectory().getSiblingFile("LateRear"));
  destinationB.reset();
  if(target && diag>=4 && prepareRenderer(1,3,rate,block,true)!=959) destinationB.reset();
  if(target && diag>=8 && prepareRenderer(1,3,rate,block,0)!=959)destinationA.reset();
  fixedRoomTransition.prepare(diag>=8?destinationA.get():nullptr,destinationB.get(),standby.getNumChannels(),block,diag);
  handoff.prepare(diag<8?destinationB.get():nullptr,standby.getNumChannels(),block,diag);
  levels.reset();
  if(target && delays[0]>=0 && delays[1]==959 && padding>=block && renderers[0])warm.start(*renderers[0],standby.getNumChannels(),block,padding);
  fixedHistory.clear();writeIndex=0;
  setLatencySamples(engine->getLatencySamples());ready=true;updateDelay();activeMix=float(selected);
 }
 void renderMusic(AudioBuffer<float>& audio,MidiBuffer& midi){
   auto& advanced=*renderers[1];const auto& controls=engine->getParameters();const auto& linked=advanced.getParameters();
   for(int k=0;k<controls.size();++k){const float v=(center && controls[k]==&center->inner)?modes[1]/5.f:controls[k]->getValue();if(std::abs(linked[k]->getValue()-v)>1e-6f)linked[k]->setValue(v);}
   advanced.processBlock(audio,midi);
 }
 void processBlock(AudioBuffer<float>& audio,MidiBuffer& midi)override{
  if(!ready){audio.clear();return;}
  updateDelay();
  if(delays[0]==delays[1] || !renderers[0] || !renderers[1]){
   engine->processBlock(audio,midi);return;
  }
  const int n=audio.getNumSamples();
  if(n==0)return;
  if(n>standby.getNumSamples()){audio.clear();return;}
  ScopedNoDenormals denormals;
  const bool music=selected==1 && modes[1]==3 && (!bypass || bypass->getValue()<.5f) && (!gate || gate->getValue()<.001f);
  const bool gatedMusic=target && selected==1 && modes[1]==3 && (!bypass||bypass->getValue()<.5f) && gate && gate->getValue()>=.5f && wetLevel && wetLevel->getValue()>.999f;
  const int room=ambience?rearRoomForAmbience(ambience->getValue()):-1;
  double energy=0,cross=0;
  if(target){const auto*l=audio.getReadPointer(0);const auto*r=audio.getReadPointer(1);
   for(int i=0;i<n;++i){energy+=double(l[i])*l[i]+double(r[i])*r[i];cross+=2.*double(l[i])*r[i];}}
  const bool earlyMusic=target && warm.active() && music && ((lastProcessedRoom==11 && room==2) || ((diag==1 || diag==3) && lastProcessedRoom==2 && room==11));
  lastProcessedRoom=room;
  AudioBuffer<float> saved(standby.getArrayOfWritePointers(),audio.getNumChannels(),n);
  if(earlyMusic){
   for(int ch=0;ch<audio.getNumChannels();++ch)saved.copyFrom(ch,0,audio,ch,0,n);
   renderMusic(audio,midi);
  }
  const auto& dry=earlyMusic?saved:audio;
  fixedRoomTransition.feed(dry,room,target && music,engine->getParameters(),ambience?&ambience->inner:nullptr,center?&center->inner:nullptr,midi);
  handoff.advance(dry,room,music,engine->getParameters(),ambience?&ambience->inner:nullptr,center?&center->inner:nullptr,midi);
  const bool calibrated=music && wetLevel && wetLevel->getValue()>.999f && muteControl && muteControl->getValue()<.001f && soloControl && soloControl->getValue()<.001f && volumeControl && std::abs(volumeControl->getValue()-.75f)<.0001f;
  if(target){
   const bool analyzeLong=gatedMusic || (calibrated && (room==2 || room==11));
   rearPredictor.feed(dry,analyzeLong,analyzeLong && !gatedMusic);
  }
  if(warm.active())warm.submit(dry,midi,engine->getParameters(),center?&center->inner:nullptr,modes[0]/5.f);
  late.process(dry,room, selected==1 && modes[1]==3 && (!gate||gate->getValue()<0.001f) && (!wetLevel||wetLevel->getValue()>0.999f));
  if(target)entry.feed(dry,room,calibrated && !late.detectedGap());
  if(warm.active()){
   if(!earlyMusic)renderMusic(audio,midi);
   warm.blend(audio,getTotalNumOutputChannels(),delays[1]-delays[0],selected==1,activeMix);
   handoff.blend(audio,getTotalNumOutputChannels()-2);
   fixedRoomTransition.mix(audio,getTotalNumOutputChannels()-2);
  if(target)rearPredictor.add(audio,getTotalNumOutputChannels()-2,room,music && (!wetLevel||wetLevel->getValue()>.999f),gatedMusic);
  late.add(audio,getTotalNumOutputChannels()-2);
   levels.apply(audio,getTotalNumOutputChannels()-2,n,energy,cross,music,gatedMusic && (room==2 || room==11));
   if(target)entry.add(audio,getTotalNumOutputChannels()-2);
   return;
  }
  // Both latency families receive the same PCM. A mode switch changes the actual
  // output source and its host compensation at the same callback boundary.
  for(int c=0;c<audio.getNumChannels();++c)standby.copyFrom(c,0,audio,c,0,n);
  AudioBuffer<float> other(standby.getArrayOfWritePointers(),audio.getNumChannels(),n);
  for(int family=0;family<2;++family){
   auto& renderer=*renderers[family];
   const auto& controls=engine->getParameters();const auto& linked=renderer.getParameters();
   for(int k=0;k<controls.size();++k){
    const float v=(center && controls[k]==&center->inner)?modes[family]/5.0f:controls[k]->getValue();
    if(std::abs(linked[k]->getValue()-v)>1.e-6f)linked[k]->setValue(v);
   }
   renderer.processBlock(family==0?audio:other,midi);
  }
  // Both panels see the same music position; interpolate only between time-aligned outputs.
  const int pad=delays[1]-delays[0];
  for(int i=0;i<n;++i){
   activeMix+=jlimit(-1.0f/128.0f,1.0f/128.0f,float(selected)-activeMix);
   for(int ch=0;ch<getTotalNumOutputChannels();++ch){
    auto* a=audio.getWritePointer(ch);float fixed=a[i];
    if(pad>0){
     auto* ring=fixedHistory.getWritePointer(ch);
     const float delayed=ring[writeIndex];ring[writeIndex]=fixed;fixed=delayed;
    }
    const float advanced=other.getSample(ch,i);
    a[i]=activeMix==1.0f?advanced:fixed+activeMix*(advanced-fixed);
   }
   if(pad>0 && ++writeIndex>=pad)writeIndex=0;
  }
  handoff.blend(audio,getTotalNumOutputChannels()-2);
   fixedRoomTransition.mix(audio,getTotalNumOutputChannels()-2);
  if(target)rearPredictor.add(audio,getTotalNumOutputChannels()-2,room,music && (!wetLevel||wetLevel->getValue()>.999f),gatedMusic);
  late.add(audio,getTotalNumOutputChannels()-2);
  if(target)levels.apply(audio,getTotalNumOutputChannels()-2,n,energy,cross,music,gatedMusic && (room==2 || room==11));
   if(target)entry.add(audio,getTotalNumOutputChannels()-2);
 }
 void releaseResources()override{warm.stop(); if(destinationA){destinationA->releaseResources();destinationA.reset();} if(destinationB){destinationB->releaseResources();destinationB.reset();}
  for(auto& renderer:renderers){if(renderer)renderer->releaseResources();renderer.reset();}
  if(ready)engine->releaseResources();ready=false;
 }
 void getStateInformation(MemoryBlock& b)override{if(engine)engine->getStateInformation(b);}
 void setStateInformation(const void* bytes,int n)override{
  if(!engine)return;auto xml=getXmlFromBinary(bytes,n);
  if(xml && xml->hasTagName("zAuroState")){
   auto state=componentState(*xml);engine->setStateInformation(state.getData(),int(state.getSize()));
  }else engine->setStateInformation(bytes,n);
 }
 void* originalEditor(){return zauroHostedView(engine.get());}
 bool hasEditor()const override{return engine&&engine->hasEditor();}
 AudioProcessorEditor* createEditor()override{return engine?new Panel(*this,*engine):nullptr;}
 AudioProcessorParameter* getBypassParameter()const override{return bypass;}
 const String getName()const override{return JucePlugin_Name;}
 double getTailLengthSeconds()const override{return engine?engine->getTailLengthSeconds():0;}
 bool acceptsMidi()const override{return false;}bool producesMidi()const override{return false;}
 int getNumPrograms()override{return engine?engine->getNumPrograms():1;}
 int getCurrentProgram()override{return engine?engine->getCurrentProgram():0;}
 void setCurrentProgram(int i)override{if(engine)engine->setCurrentProgram(i);}
 const String getProgramName(int i)override{return engine?engine->getProgramName(i):String{};}
 void changeProgramName(int i,const String& s)override{if(engine)engine->changeProgramName(i,s);}
};
}
extern "C" void* zauroOriginalEditor(AudioProcessor* p){return static_cast<NativeAll*>(p)->originalEditor();}
AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new NativeAll;}
