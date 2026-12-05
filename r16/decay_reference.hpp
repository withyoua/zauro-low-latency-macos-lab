#pragma once
// A gated laboratory comparison for measured stereo input and a single destination room.
// Feed only observed samples; early HP reflections use the short analysis.
class DecayReference {
 std::array<juce::dsp::Convolution,4> convolvers;
 std::array<juce::AudioBuffer<float>,4> buf;
 std::vector<float> blend;
 int quiet=0;
 float amount=0,spatial=0;
 double differenceEnergy=0,stereoEnergy=0;
 bool enabled=false,roomB=false,earlyB=false;
public:
 void prepare(const juce::File& dir,int n,int block,double rate){
  enabled=false;roomB=dir.getFileName()=="roomB";earlyB=roomB && n==12;
  if(!juce::SystemStats::getEnvironmentVariable("ZAURO_TEST_MEASURED_TAIL","0").equalsIgnoreCase("1"))return;
  for(int k=0;k<4;++k){
   juce::MemoryBlock data;
   if(!dir.getChildFile("tail"+juce::String(n)+"-"+juce::String(k)+".f32").loadFileAsData(data)||data.getSize()==0||data.getSize()%8)return;
   const auto len=int(data.getSize()/8);const auto* p=static_cast<const float*>(data.getData());
   juce::AudioBuffer<float> ir(2,len);for(int c=0;c<2;++c)ir.copyFrom(c,0,p+c*len,len);
   auto& conv=convolvers[k];conv.loadImpulseResponse(std::move(ir),rate,juce::dsp::Convolution::Stereo::yes,juce::dsp::Convolution::Trim::no,juce::dsp::Convolution::Normalise::no);
   conv.prepare({rate,(juce::uint32)block,2});if(conv.getLatency())return;
   buf[k].setSize(2,block);
  }
  blend.resize(block);enabled=true;
 }
 bool active() const{return enabled;}
 void reset(){quiet=0;amount=spatial=0;differenceEnergy=stereoEnergy=0;if(enabled)for(auto& c:convolvers)c.reset();}
 void feed(int j,int64_t elapsed,float l,float r,float hpShort,float hpLong){
  const auto p=elapsed-959,old=elapsed-4351;
  auto gate=[](int64_t t,int a,int b){return .5f*(float(t>=a)+float(t>=b));};
  // A change to the breadth of the admission window is only useful for
  // spatial material. Fully correlated stereo follows the original Music window.
  if(earlyB && p>=0 && p<1024) {
   const double diff=double(l)-r;
   differenceEnergy+=diff*diff;stereoEnergy+=double(l)*l+double(r)*r;
   if(p==1023)spatial=stereoEnergy>1.e-12?float(std::min(1.,differenceEnergy/stereoEnergy)):0.f;
  }
  auto admission=[&](int64_t pos,bool common){
   const float original=gate(pos,roomB?1280:(common?512:768),roomB?1536:1024);
   if(!earlyB)return original;
   const float wide=pos<1024?0.f:(pos<1536?(common?.35f:.5f):1.f);
   return original+spatial*(wide-original);
  };
  const float dry=admission(p,false);
  const float in[4]={l*dry,r*dry,1.26f*hpShort*admission(p,true),1.26f*hpLong*admission(old,true)};
  for(int k=0;k<4;++k) for(int c=0;c<2;++c)buf[k].setSample(c,j,in[k]);
  quiet=(std::max(std::abs(l),std::abs(r))<1e-5f)?std::min(48000,quiet+1):0;
  const float target=quiet>=576 && p>=0?1.f:0.f;
  amount=juce::jlimit(amount-1.f/128,amount+1.f/768,target);
  blend[j]=amount*juce::jlimit(0.f,1.f,float(42000-p)/4800.f);
 }
 void render(int count){for(int k=0;k<4;++k){auto sub=juce::dsp::AudioBlock<float>(buf[k]).getSubBlock(0,size_t(count));juce::dsp::ProcessContextReplacing<float> ctx(sub);convolvers[k].process(ctx);}}
 void mix(juce::AudioBuffer<float>& y,int rear){for(int c=0;c<2;++c){auto* dst=y.getWritePointer(rear+c);for(int j=0;j<y.getNumSamples();++j){float model=0;for(auto& channel:buf)model+=channel.getSample(c,j);dst[j]+=blend[j]*(model-dst[j]);}}}
};

