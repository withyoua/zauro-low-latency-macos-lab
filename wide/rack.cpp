#include <juce_audio_utils/juce_audio_utils.h>
#include <fstream>
#include <chrono>
#include <iostream>
#include <sstream>
#include <thread>
using namespace juce;
#if JUCE_MAC
void checkNativeEditor(AudioPluginInstance&,const char*);
#endif
// Raw test files have block-major, planar float PCM. No audio device is opened.
int main(int argc,char**argv){
 try{
  if(argc!=4)throw std::runtime_error("usage: module work manifest");
  ScopedJuceInitialiser_GUI init; VST3PluginFormat fmt; OwnedArray<PluginDescription> ds;
  fmt.findAllTypesForFile(ds,argv[1]);if(ds.size()!=1)throw std::runtime_error("scan failed");
  File dir=File::getCurrentWorkingDirectory().getChildFile(String::fromUTF8(argv[2]));
  #if JUCE_MAC
  if(String(argv[2])=="--editor"){
   String error;auto instance=fmt.createInstanceFromDescription(*ds[0],48000,256,error);
   if(!instance)throw std::runtime_error(error.toStdString());
   checkNativeEditor(*instance,argv[3]);return 0;
  }
  #endif
  std::ifstream list(argv[3]);if(!list)throw std::runtime_error("manifest");
  std::string source,dest;int layout,mode,block;
  std::string line;
  while(std::getline(list,line)){
   std::istringstream command(line);
   if(!(command>>source>>dest>>layout>>mode>>block))continue;
   int full=0,dimension=1,phantom=0,mainInput=2,rate=48000,bypass=0;
   command>>full>>dimension>>phantom>>mainInput>>rate>>bypass;
   auto begin=std::chrono::steady_clock::now();
   String why;auto p=fmt.createInstanceFromDescription(*ds[0],rate,block,why);
   if(!p)throw std::runtime_error(why.toStdString());
   auto buses=p->getBusesLayout();
   auto main=!full && layout==5?AudioChannelSet::create7point1point4():buses.getMainOutputChannelSet();
   if(full>=2){
    if(layout==0)main=AudioChannelSet::create5point1();
    if(layout==1)main=AudioChannelSet::create7point1();
    if(layout>=2 && layout<=4){
     main=AudioChannelSet::create5point1point4();
     if(layout>=3)main.addChannel(AudioChannelSet::topMiddle);
     if(layout>=4)main.addChannel(AudioChannelSet::topFrontCentre);
    }
    if(layout==5)main=AudioChannelSet::create7point1point4();
   }
   if(full<2 && main.size()!=(!full && layout==5?12:14))throw std::runtime_error("unexpected primary output layout");
   const bool aux=full==1 || full==3;
   for(auto& b:buses.inputBuses)b=AudioChannelSet::disabled();for(auto& b:buses.outputBuses)b=AudioChannelSet::disabled();
   buses.inputBuses.set(0,mainInput==14?main:AudioChannelSet::stereo());buses.outputBuses.set(0,main);
   if(aux){
    if(buses.inputBuses.size()!=4||buses.outputBuses.size()!=4)throw std::runtime_error("missing auxiliary buses");
    for(int j=1;j<=3;++j){buses.inputBuses.set(j,AudioChannelSet::mono());buses.outputBuses.set(j,AudioChannelSet::mono());}
   }
   if(!p->setBusesLayout(buses))throw std::runtime_error("layout rejected");
   auto xml=XmlDocument::parse(dir.getChildFile("reference.xml"));
   for(auto kv:std::initializer_list<std::pair<const char*,float>>{{"layout",float(layout)},{"mode",float(dimension)},{"centerMode",float(mode)},{"center",.5f},{"phantomCenter",float(phantom)},{"rearExtension",1},{"gate",0},{"bypass",float(bypass)}})
      xml->getChildByAttribute("id",kv.first)->setAttribute("value",double(kv.second));
   MemoryBlock inner,state;AudioProcessor::copyXmlToBinary(*xml,inner);
   XmlElement outer("VST3PluginState");outer.createNewChildElement("IComponent")->addTextElement(inner.toBase64Encoding());
   AudioProcessor::copyXmlToBinary(outer,state);p->setStateInformation(state.getData(),int(state.getSize()));
   p->setRateAndBufferSizeDetails(rate,block);p->prepareToPlay(rate,block);
   std::ifstream in(dir.getChildFile(source).getFullPathName().toStdString(),std::ios::binary);
   std::ofstream out(dir.getChildFile(dest).getFullPathName().toStdString(),std::ios::binary);
   if(!in||!out)throw std::runtime_error("PCM file");
   const int ins=p->getTotalNumInputChannels(),outs=p->getTotalNumOutputChannels();
   AudioBuffer<float>b(std::max(ins,outs),block);MidiBuffer midi;
   std::vector<double> times;int frames=0;
   struct Change{int frame; AudioProcessorParameter* target; float value;};
   std::vector<Change> changes;
   std::ifstream automation(dir.getChildFile(source+".automation").getFullPathName().toStdString());
   int eventFrame;std::string control;float value;
   while(automation>>eventFrame>>control>>value){
    auto name=String(control).replaceCharacter('_',' ');
    AudioProcessorParameter* param=nullptr;
    for(auto* candidate:p->getParameters())if(candidate->getName(80)==name){param=candidate;break;}
    if(!param||eventFrame%block!=0)throw std::runtime_error("invalid automation event");
    changes.push_back({eventFrame,param,value});
   }
   size_t nextChange=0;
   const bool paced=dir.getChildFile("paced.txt").existsAsFile();
   const auto playbackStart=std::chrono::steady_clock::now();
   for(;;){
    b.clear();in.read((char*)b.getWritePointer(0),block*4);if(!in.gcount())break;
    if(in.gcount()!=block*4)throw std::runtime_error("partial first input");
    for(int c=1;c<ins;++c)if(!in.read((char*)b.getWritePointer(c),block*4))throw std::runtime_error("partial input");
    while(nextChange<changes.size() && changes[nextChange].frame==frames){
     const auto& change=changes[nextChange++];change.target->setValueNotifyingHost(change.value);
    }
    auto before=std::chrono::steady_clock::now();p->processBlock(b,midi);
    times.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-before).count());
    for(int c=0;c<outs;c++)out.write((char*)b.getReadPointer(c),block*4);
    frames+=block;
    if(paced)std::this_thread::sleep_until(playbackStart+std::chrono::microseconds(int64_t(frames)*1000000/rate));
   }
   if(times.empty()||!out)throw std::runtime_error("empty");
   {std::ofstream trace(dir.getChildFile(dest+".timing").getFullPathName().toStdString(),std::ios::binary); trace.write(reinterpret_cast<const char*>(times.data()),static_cast<std::streamsize>(times.size()*sizeof(double)));}
   std::sort(times.begin(),times.end());
   std::ofstream meta(dir.getChildFile(dest+".meta").getFullPathName().toStdString());
   meta<<frames<<" "<<p->getLatencySamples()<<" "<<times[times.size()/2]<<" "<<times[times.size()*99/100]<<" "<<times.back()<<" "
       <<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count()<<" "
       <<std::count_if(times.begin(),times.end(),[=](double us){return us>1.0e6*block/rate;})<<"\n";
   for(auto* par:p->getParameters())if(par->getName(60)=="Center mode"||par->getName(60)=="Speaker layout")meta<<par->getName(60)<<'='<<par->getText(par->getValue(),50)<<"\n";
   for(int i=0;i<main.size();++i)meta<<AudioChannelSet::getAbbreviatedChannelTypeName(main.getTypeOfChannel(i)).toStdString()<<" ";
   if(aux)meta<<" LF2 LF3 LF4";
   p->releaseResources();
  }
 }catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 2;}return 0;
}
