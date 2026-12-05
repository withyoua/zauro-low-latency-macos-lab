#pragma once
#if JUCE_MAC
#include <sys/sysctl.h>
#endif

// Keep the outgoing room's history once automation changes. The arriving room
// admits only the new input. All times here are sample times at 48 kHz.
class FixedRoomTransition {
    struct Room {
        juce::AudioPluginInstance* engine = nullptr;
        juce::AudioBuffer<float> pcm;
        int quietFrames = 0;
    };
    std::array<Room, 2> rooms;
    int previous = -1, source = -1, dest = -1, elapsed = -1;
    int transitionStart = 0, inputStart = 0, mode = 0;
    static int slot(int room) { return room == 2 ? 0 : room == 11 ? 1 : -1; }
    static float ramp(int time, int start, int duration) {
        const float t = std::clamp(float(time-start)/duration,0.f,1.f);
        return t*t*(3.f-2.f*t);
    }
public:
    void prepare(juce::AudioPluginInstance* a, juce::AudioPluginInstance* b, int chans, int block, int variant) {
        rooms[0].engine=a; rooms[1].engine=b;
        previous=source=dest=elapsed=-1; mode=variant;
        for (auto& room:rooms) { room.pcm.setSize(chans,block); room.quietFrames=0; }
        bool translated=false;
#if JUCE_MAC
        int value=0; size_t size=sizeof(value);
        translated=sysctlbyname("sysctl.proc_translated",&value,&size,nullptr,0)==0 && value==1;
#endif
#if defined(__aarch64__) || defined(__arm64__)
        transitionStart=2304;
#else
        transitionStart=translated ? 6912 : 4096;
#endif
    }

    void feed(const juce::AudioBuffer<float>& dry,int room,bool enabled,
              const juce::Array<juce::AudioProcessorParameter*>& controls,
              juce::AudioProcessorParameter* ambience,juce::AudioProcessorParameter* centre,juce::MidiBuffer& midi) {
        if (!rooms[0].engine || !rooms[1].engine) return;
        const int current=enabled?slot(room):-1, n=dry.getNumSamples();
        if (current<0 || n<=0 || n>rooms[0].pcm.getNumSamples()) {
            previous=source=dest=elapsed=-1;
            return;
        }
        if (current!=previous) {
            // A rapid reversal returns control to the normal renderer. Both
            // shadows retain their tails until their inactive inputs have drained.
            source=previous; dest=current;
            elapsed=(previous>=0 && elapsed<0)?0:-1;
            inputStart=mode==9 ? transitionStart : 0;
            previous=current;
        }
        for (int k=0;k<2;++k) {
            auto& r=rooms[k];
            const bool outgoing=elapsed>=0 && k==source && elapsed<transitionStart+5760;
            const bool incoming=k==current;
            auto& params=r.engine->getParameters();
            for (int p=0;p<controls.size();++p) {
                const float v=controls[p]==ambience?(k==0?.125f:.6875f):controls[p]==centre?.6f:controls[p]->getValue();
                if (std::abs(params[p]->getValue()-v)>1.e-6f) params[p]->setValue(v);
            }
            const int first=incoming && elapsed>=0?std::clamp(inputStart-elapsed,0,n):0;
            juce::AudioBuffer<float> block(r.pcm.getArrayOfWritePointers(),dry.getNumChannels(),n);
            block.clear();
            if ((incoming && first<n) || outgoing) {
                int start=outgoing?0:first;
                for (int c=0;c<2;++c) block.copyFrom(c,start,dry,c,start,n-start);
                r.quietFrames=0;
            } else if (r.quietFrames>=96000) continue;
            else r.quietFrames+=n;
            r.engine->processBlock(block,midi);
        }
    }

    void mix(juce::AudioBuffer<float>& output,int rear) {
        if (elapsed<0) return;
        for (int j=0;j<output.getNumSamples();++j) {
            const int t=elapsed+j-959;
            const float change=ramp(t,transitionStart,3840);
            const float weight=ramp(t,-959,768)*(1.f-ramp(t,28800,4800));
            for(int c=0;c<2;++c){
                const float a=rooms[source].pcm.getSample(rear+c,j), b=rooms[dest].pcm.getSample(rear+c,j);
                auto& v=output.getWritePointer(rear+c)[j];
                v+=weight*(a+change*(b-a)-v);
            }
        }
        elapsed+=output.getNumSamples();
        if(elapsed>34560)elapsed=-1;
    }
};

