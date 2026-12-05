#pragma once
#include <juce_dsp/juce_dsp.h>
#include <complex>
#define PFFFT_STATIC_DEFINE
#include "pffft/pffft.h"

// Re-estimate the Music component using only the history available at each reflection.
class RearPredictor {
    static constexpr int hop = 256, fftSize = 4096, ringSize = 16384;
    struct Estimate {
        int width = 0, first = 0, last = 0, offset = 0;
        std::array<float, fftSize> window{};
        std::array<float, hop> scale{};
        std::array<float, ringSize> sum{};
    };
    struct EarlierReflection {
        int first=0,last=0;
        std::array<float,hop> scale{};
        std::array<float,ringSize> sum{};
    };
    std::array<EarlierReflection,2> longer;
    float tonalTarget=0,tonalMix=0;
    bool gatedAnalysis=false;
    struct Band {
        juce::dsp::Convolution room[2];
        juce::AudioBuffer<float> audio[2];
    };
    std::array<Estimate,5> estimates;
    std::array<Band,4> bands;
    std::unique_ptr<PFFFT_Setup,decltype(&pffft_destroy_setup)> fft{pffft_new_setup(fftSize,PFFFT_REAL),pffft_destroy_setup};
    alignas(64) std::array<float,fftSize> scratch{};
    void forward(float* data){
        pffft_transform_ordered(fft.get(),data,data,scratch.data(),PFFFT_FORWARD);
        data[fftSize]=data[1];data[fftSize+1]=0;data[1]=0;
    }
    std::array<float,fftSize> history[2]{};
    alignas(64) std::array<float,2*fftSize> left{},right{},hp{};
    int64_t clock=0;
    float roomBlend=0.f;
    bool ready=false, initial=true;
    void analyse(Estimate& e) {
        const auto begin=clock+1-e.width;
        left.fill(0);right.fill(0);
        for(int i=0;i<e.width;++i){
            const auto j=size_t(begin+i)&(fftSize-1);
            left[i]=e.window[i]*history[0][j];right[i]=e.window[i]*history[1][j];
        }
        forward(left.data());
        forward(right.data());
        const bool detect=gatedAnalysis && &e==&estimates[4];
        double broadband=0, strongestMid=0;
        for(int i=0;i<=fftSize;i+=2){
            using Z=std::complex<double>;
            const Z l(left[i],left[i+1]),r(right[i],right[i+1]);
            const double ll=norm(l),rr=norm(r),dot=real(l*conj(r));
            if(detect){
                broadband+=ll+rr;
                // Bin spacing is 11.72 Hz on the supported 48 kHz path.
                if(i>=32 && i<=84)strongestMid=std::max(strongestMid,.5*norm(l+r));
            }
            Z out{};
            if(ll>=1.e-20 && rr>=1.e-20){
                const Z p=dot*(l/ll+r/rr);
                const double pp=norm(p);
                if(pp>1.e-12){
                    const double d=real(conj(p)*(l+r));
                    const double anti=dot< -1.e-20 ? -dot*dot/(ll*rr) : 0.;
                    out=p*((1.+anti)*(d-std::sqrt(std::max(0.,d*d-4.*pp*dot)))/pp)*Z(hp[i],hp[i+1]);
                }
            }
            left[i]=float(real(out));left[i+1]=float(imag(out));
        }
        if(detect){
            const double fraction=strongestMid/std::max(1.e-20,broadband);
            tonalTarget=float(std::clamp((fraction-.10)/.10,0.,1.));
        }
        left[1]=left[fftSize];
        pffft_transform_ordered(fft.get(),left.data(),left.data(),scratch.data(),PFFFT_BACKWARD);
        if(gatedAnalysis && (&e==&estimates[3] || &e==&estimates[4])){
            auto& alt=longer[&e==&estimates[3]?0:1];
            for(int j=alt.first;j<alt.last;++j)
                alt.sum[size_t(begin+j)&(ringSize-1)]+=left[j]*alt.scale[j%hop];
        }
        for(int j=e.first;j<e.last;++j)
            e.sum[size_t(begin+j)&(ringSize-1)]+=left[j]*e.scale[j%hop];
    }
public:
    void prepare(double rate,int block,int outputs,const juce::File& dir){
        ready=false; initial=true;clock=0;
        if(rate!=48000 || (outputs!=12 && outputs!=14))return;
        if(!fft)return;
        for(auto& channel:history)channel.fill(0);
        juce::MemoryBlock filt;
        if(!dir.getChildFile("center-hp-48k.f32").loadFileAsData(filt)||filt.getSize()!=511*4)return;
        hp.fill(0);memcpy(hp.data(),filt.getData(),filt.getSize());forward(hp.data());
        constexpr int widths[]={1024,1536,2048,3072,3584}, offsets[]={0,0,512,1280,2816};
        for(int b=0;b<5;++b){
            auto& e=estimates[b];e.width=widths[b];e.offset=offsets[b];
            e.first=b==0?576:std::max(0,e.width-704-e.offset);
            e.last=b==0?1600:std::min(fftSize,e.width+512);
            e.sum.fill(0);e.scale.fill(0);
            for(int j=0;j<e.width;++j)e.window[j]=1.f-std::abs(j-e.width*.5f)/(e.width*.5f);
            for(int j=e.first;j<e.last;++j)if(j>=255 && j-255<e.width)e.scale[j%hop]+=e.window[j-255];
            for(auto& g:e.scale)g=(b==0?.25f:.5f/g)/fftSize;
        }
        tonalTarget=tonalMix=0;gatedAnalysis=false;
        for(int k=0;k<2;++k){
            auto& a=longer[k];const auto& e=estimates[3+k];
            a.first=std::max(0,e.width-704-offsets[k+1]);
            a.last=std::min(fftSize,e.width+512);
            a.sum.fill(0);a.scale.fill(0);
            for(int j=a.first;j<a.last;++j)
                if(j>=255 && j-255<e.width)a.scale[j%hop]+=e.window[j-255];
            for(auto& g:a.scale)g=.5f/(g*fftSize);
        }
        for(int room=0;room<2;++room){
            juce::MemoryBlock kernel;
            if(!dir.getChildFile(room?"wave-B.f32":"wave-A.f32").loadFileAsData(kernel)||kernel.getSize()%8)return;
            const int length=int(kernel.getSize()/8);if(length<=2816)return;
            auto* data=static_cast<const float*>(kernel.getData());
            for(int i=0;i<4;++i){
                const int start=offsets[i+1],end=i==3?length:offsets[i+2];
                juce::AudioBuffer<float> ir(2,end-start);
                for(int c=0;c<2;++c)ir.copyFrom(c,0,data+c*length+start,end-start);
                auto& b=bands[i];auto& conv=b.room[room];
                conv.loadImpulseResponse(std::move(ir),rate,juce::dsp::Convolution::Stereo::yes,juce::dsp::Convolution::Trim::no,juce::dsp::Convolution::Normalise::no);
                conv.prepare({rate,(juce::uint32)block,2});conv.reset();
                if(conv.getLatency()!=0)return;
                b.audio[room].setSize(2,block);
            }
        }
        ready=true;
    }
    void feed(const juce::AudioBuffer<float>& input,bool gateActive,bool shortRoomA){
        if(gateActive!=gatedAnalysis){
            gatedAnalysis=gateActive;tonalTarget=tonalMix=0;
            for(auto& a:longer)a.sum.fill(0);
        }
        const int n=input.getNumSamples(); if(!ready||n>bands[0].audio[0].getNumSamples())return;
        for(int j=0;j<n;++j,++clock){
            for(int c=0;c<2;++c)history[c][size_t(clock)&(fftSize-1)]=input.getSample(c,j);
            if((clock+1)%hop==0)for(auto& e:estimates)analyse(e);
            if(gatedAnalysis)tonalMix+=juce::jlimit(-1.f/512.f,1.f/512.f,tonalTarget-tonalMix);
            for(int i=0;i<4;++i){
                auto& e=estimates[i+1];
                const size_t pos=size_t(clock-704-e.offset)&(ringSize-1);
                const float originalEstimate=e.sum[pos];
                float estimate=originalEstimate;
                if(gatedAnalysis && i<2){
                    auto& alt=longer[i];estimate+=tonalMix*(alt.sum[pos]-estimate);alt.sum[pos]=0;
                }
                const float residual=estimate-estimates[0].sum[pos];e.sum[pos]=0;
                // Scale the two early reflection partitions in A independently. B keeps its own input history.
                const float aAmount=i==0?0.825000f:0.300000f;
                const float shortResidual=originalEstimate-estimates[0].sum[pos];
                const float roomA=shortRoomA?shortResidual+aAmount*(residual-shortResidual):residual;
                for(int c=0;c<2;++c){
                    bands[i].audio[0].setSample(c,j,roomA);
                    bands[i].audio[1].setSample(c,j,residual);
                }
            }
            estimates[0].sum[size_t(clock-704-2816)&(ringSize-1)]=0;
        }
        for(auto& b:bands)for(int room=0;room<2;++room){
            auto buf=juce::dsp::AudioBlock<float>(b.audio[room]).getSubBlock(0,n);
            b.room[room].process(juce::dsp::ProcessContextReplacing<float>(buf));
        }
    }
    void add(juce::AudioBuffer<float>& output,int rear,int room,bool allowed,bool gatedMusic){
        if(!ready)return;
        const float dest=room==11?1.f:0.f;
        if(initial){roomBlend=dest;initial=false;}
        for(int j=0;j<output.getNumSamples();++j){
            roomBlend+=juce::jlimit(-1.f/9600.f,1.f/9600.f,dest-roomBlend);
            if((!allowed && !gatedMusic)||(room!=2&&room!=11))continue;
            const float wetPeak=gatedMusic?std::max(std::abs(output.getSample(rear,j)),std::abs(output.getSample(rear+1,j))):0.f;
            if(gatedMusic && wetPeak==0.f)continue;
            for(int c=0;c<2;++c){
                float a=0,b=0;
                for(auto& band:bands){a+=band.audio[0].getSample(c,j);b+=band.audio[1].getSample(c,j);}
                const float correction=a+(b-a)*roomBlend;
                // Limit the additive prediction to the gated signal actually present.
                float contribution=correction;
                if(gatedMusic){
                    const float bounded=juce::jlimit(-wetPeak,wetPeak,correction);
                    contribution=bounded+tonalMix*(correction-bounded);
                }
                output.addSample(rear+c,j,contribution);
            }
        }
    }
};
