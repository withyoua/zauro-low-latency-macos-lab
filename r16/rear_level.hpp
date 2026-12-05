#pragma once
class RearLevel {
 double energy=0,cross=0;
 float gain=1.f;
public:
 void reset(){energy=cross=0;gain=1.f;}
 void apply(juce::AudioBuffer<float>& out,int rear,int n,double sum,double twiceCross,bool music,bool gatedMusic){
  const double follow=1.-std::exp(-double(n)/9600.);
  energy+=follow*(sum/n-energy);cross+=follow*(twiceCross/n-cross);
  const double coherent=std::clamp((cross/std::max(energy,1e-12)-.92)/.065,0.,1.);
  const float target=music?float(std::pow(10.,(-.32-.55*coherent)/20.)):1.f;
  const float effectiveTarget=gatedMusic?float(std::pow(10.,-.55*coherent/20.)):target;
  const float next=effectiveTarget+(gain-effectiveTarget)*float(std::exp(-double(n)/((music||gatedMusic)?4800.:400.)));
  for(int c=0;c<2;++c)out.applyGainRamp(rear+c,0,n,gain,next);
  gain=next;
 }
};
