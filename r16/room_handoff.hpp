#pragma once
// File-rack experiment. A prepared destination avoids rebuilding its reverb in
// competition with the renderers which are still playing the previous room.
class RoomHandoff {
    juce::AudioBuffer<float> scratch;
    int elapsed = -1, previous = -1, experiment = 0;
    juce::AudioPluginInstance* dest = nullptr;
public:
    void prepare(juce::AudioPluginInstance* instance,int channels,int block,int mode) {
        dest=instance; previous=-1; elapsed=-1; experiment=mode;
        scratch.setSize(channels,block);
    }
    void advance(const juce::AudioBuffer<float>& dry, int room, bool enabled,
                 const juce::Array<juce::AudioProcessorParameter*>& controls,
                 juce::AudioProcessorParameter* ambience,juce::AudioProcessorParameter* centre,
                 juce::MidiBuffer& midi) {
        if(!dest)return;
        if(room==11 && previous==2 && enabled) elapsed=0;
        if(!enabled || room!=11)elapsed=-1;
        previous=room;
        const int n=dry.getNumSamples();
        auto& linked=dest->getParameters();
        for(int k=0;k<controls.size();++k) {
            const float v=controls[k]==ambience?.6875f:controls[k]==centre?.6f:controls[k]->getValue();
            if(std::abs(linked[k]->getValue()-v)>1.e-6f)linked[k]->setValue(v);
        }
        juce::AudioBuffer<float> block(scratch.getArrayOfWritePointers(),dry.getNumChannels(),n);
        block.clear();
        const bool continuous=experiment==5;
        const int start=(experiment==6?6144:0);
        if(continuous || elapsed>=0) {
            const int begin=continuous?0:std::clamp(start-elapsed,0,n);
            for(int i=0;i<2;++i)block.copyFrom(i,begin,dry,i,begin,n-begin);
        }
        dest->processBlock(block,midi);
    }
    void blend(juce::AudioBuffer<float>& audio,int rear) {
        if(!dest || elapsed<0)return;
        for(int j=0;j<audio.getNumSamples();++j){
            const int t=elapsed+j-959;
            float w=juce::jlimit(0.f,1.f,(t-6240)/3840.f)*juce::jlimit(0.f,1.f,(34560-t)/4800.f);
            w=w*w*(3.f-2.f*w);
            for(int c=0;c<2;++c){float* p=audio.getWritePointer(rear+c);p[j]+=w*(scratch.getSample(rear+c,j)-p[j]);}
        }
        elapsed=std::min(elapsed+audio.getNumSamples(),48000);
    }
};
