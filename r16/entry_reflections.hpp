#pragma once
#include <array>
#include <juce_dsp/juce_dsp.h>

// Restore part of the destination room's late response to the short input interval
// spanning a B-to-A handover. The centre and the settled room take no contribution.
class EntryReflections {
    static constexpr int historyLength=768, postLength=2304, pulseLength=historyLength+postLength;
    static constexpr int firstTap=12032, fadeEndStart=18944, lastTap=22016;
    static constexpr int outputStart=firstTap-historyLength+959;
    static constexpr int outputEnd=outputStart+pulseLength+(lastTap-firstTap)-1;
    static constexpr float amount=.68f;
    std::array<std::array<float,historyLength>,2> history{};
    std::array<std::array<float,pulseLength>,2> pulse{};
    std::array<float,256> captureFade{};
    std::array<juce::dsp::Convolution,2> conv;
    std::array<juce::AudioBuffer<float>,2> scratch;
    juce::AudioBuffer<float> pending;
    int write=0, available=0, elapsed=-1, previousRoom=-1, first=0, count=0;
    bool ready=false;
public:
    void prepare(double rate,int block,int outputs,const juce::File& root){
        ready=false; write=available=0; elapsed=previousRoom=-1;count=0;
        for(auto& h:history)h.fill(0);
        if(rate!=48000 || (outputs!=12 && outputs!=14) || block<1)return;
        for(int i=0;i<256;++i)captureFade[i]=.5f+.5f*std::cos(juce::MathConstants<float>::pi*i/255);
        for(int in=0;in<2;++in){
            juce::MemoryBlock bytes;
            if(!root.getChildFile("tail"+juce::String(outputs)+"-"+juce::String(in)+".f32").loadFileAsData(bytes) || bytes.getSize()%8)return;
            int length=int(bytes.getSize()/8);
            if(length<lastTap)return;
            auto* samples=static_cast<const float*>(bytes.getData());
            juce::AudioBuffer<float> ir(2,lastTap-firstTap);
            for(int ch=0;ch<2;++ch){
                auto* tap=ir.getWritePointer(ch);
                for(int j=firstTap;j<lastTap;++j){
                    float g=amount;
                    if(j<firstTap+1024)g*=.5f-.5f*std::cos(juce::MathConstants<float>::pi*(j-firstTap)/1023);
                    if(j>=fadeEndStart)g*=.5f+.5f*std::cos(juce::MathConstants<float>::pi*(j-fadeEndStart)/(lastTap-fadeEndStart-1));
                    tap[j-firstTap]=g*samples[ch*length+j];
                }
            }
            conv[in].loadImpulseResponse(std::move(ir),rate,juce::dsp::Convolution::Stereo::yes,juce::dsp::Convolution::Trim::no,juce::dsp::Convolution::Normalise::no);
            conv[in].prepare({rate,(juce::uint32)block,2});
            if(conv[in].getLatency()!=0)return;
            scratch[in].setSize(2,block);
        }
        pending.setSize(2,block);ready=true;
    }
    void feed(const juce::AudioBuffer<float>& in,int room,bool music){
        count=0;
        if(!ready)return;
        const int n=in.getNumSamples();
        if(n==0 || n>pending.getNumSamples())return;
        if(music && previousRoom==11 && room==2 && available==historyLength){
            for(int ch=0;ch<2;++ch){
                auto* dst=pulse[ch].data();const auto* h=history[ch].data();
                std::copy_n(h+write,historyLength-write,dst);
                std::copy_n(h,write,dst+historyLength-write);
            }
            elapsed=0;
        }
        previousRoom=room;
        int keep=std::min(n,historyLength);
        int begin=(write+n-keep)%historyLength,part=std::min(keep,historyLength-begin);
        for(int ch=0;ch<2;++ch){
            const auto* s=in.getReadPointer(ch)+n-keep;
            std::copy_n(s,part,history[ch].data()+begin);
            std::copy_n(s+part,keep-part,history[ch].data());
        }
        write=(write+n)%historyLength;available=std::min(historyLength,available+n);
        if(elapsed<0)return;
        if(!music){elapsed=-1;return;}
        const bool cancel=room!=2;
        if(elapsed<postLength){
            int width=std::min(n,postLength-elapsed);
            for(int ch=0;ch<2;++ch){
                float* dest=pulse[ch].data()+historyLength+elapsed;
                std::copy_n(in.getReadPointer(ch),width,dest);
                for(int j=std::max(0,postLength-256-elapsed);j<width;++j)dest[j]*=captureFade[elapsed+j-(postLength-256)];
            }
        }
        first=std::max(0,outputStart-elapsed);
        count=std::max(0,std::min(n,outputEnd-elapsed)-first);
        if(count>0){
            const int pos=elapsed+first-outputStart;
            for(int ch=0;ch<2;++ch){
                if(pos==0)conv[ch].reset();
                auto& s=scratch[ch];int inputCount=std::clamp(pulseLength-pos,0,count);
                for(int r=0;r<2;++r){
                    auto* ptr=s.getWritePointer(r);
                    if(inputCount)std::copy_n(pulse[ch].data()+pos,inputCount,ptr);
                    std::fill(ptr+inputCount,ptr+count,0.f);
                }
                auto b=juce::dsp::AudioBlock<float>(s).getSubBlock(0,(size_t)count);
                conv[ch].process(juce::dsp::ProcessContextReplacing<float>(b));
            }
            for(int ch=0;ch<2;++ch){
                pending.copyFrom(ch,first,scratch[0],ch,0,count);
                pending.addFrom(ch,first,scratch[1],ch,0,count);
                if(cancel)pending.applyGainRamp(ch,first,count,1.f,0.f);
            }
        }
        elapsed+=n;if(cancel||elapsed>=outputEnd)elapsed=-1;
    }
    void add(juce::AudioBuffer<float>& out,int rear)const{
        if(count>0)for(int ch=0;ch<2;++ch)out.addFrom(rear+ch,first,pending,ch,first,count);
    }
};

