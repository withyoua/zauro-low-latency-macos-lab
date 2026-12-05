// Include the installed JUCE DSP module in this VST3's translation unit so its
// engine selection is local to this module. Other hosts and plugins retain their engines.
#include <juce_dsp/juce_dsp.cpp>
#define PFFFT_STATIC_DEFINE
#include "pffft/pffft.h"
namespace juce::dsp {
struct RearRealFFT final : FFT::Instance {
    static constexpr int priority=0;
    static RearRealFFT* create(int order){
        if(order<5 || order>18)return nullptr;
        auto instance=std::make_unique<RearRealFFT>(order);
        return instance->plan && instance->scratch && instance->alignedIO ? instance.release() : nullptr;
    }
    explicit RearRealFFT(int order)
        : size(1<<order), plan(pffft_new_setup(size,PFFFT_REAL),pffft_destroy_setup),
          scratch(static_cast<float*>(pffft_aligned_malloc(sizeof(float)*size)),pffft_aligned_free),
          alignedIO(static_cast<float*>(pffft_aligned_malloc(sizeof(float)*size)),pffft_aligned_free),
          fallback(order) {}
    void perform(const Complex<float>* in,Complex<float>* out,bool inverse) const noexcept override {
        fallback.perform(in,out,inverse);
    }
    void performRealOnlyForwardTransform(float* data,bool positiveOnly) const noexcept override {
        SpinLock::ScopedLockType lock(mutex);
        float* io=selectAligned(data);
        pffft_transform_ordered(plan.get(),io,io,scratch.get(),PFFFT_FORWARD);
        if(io!=data)std::copy_n(io,size,data);
        data[size]=data[1];data[1]=0;data[size+1]=0;
        if(!positiveOnly){
            for(int bin=1;bin<size/2;++bin){
                data[2*(size-bin)]=data[2*bin];data[2*(size-bin)+1]=-data[2*bin+1];
            }
        }
    }
    void performRealOnlyInverseTransform(float* data) const noexcept override {
        SpinLock::ScopedLockType lock(mutex);
        float* io=selectAligned(data);io[1]=data[size];
        pffft_transform_ordered(plan.get(),io,io,scratch.get(),PFFFT_BACKWARD);
        FloatVectorOperations::copyWithMultiply(data,io,1.f/float(size),size);
    }
private:
    float* selectAligned(float* data) const noexcept {
        if((reinterpret_cast<uintptr_t>(data)&15)==0)return data;
        std::copy_n(data,size,alignedIO.get());return alignedIO.get();
    }
    int size;
    std::unique_ptr<PFFFT_Setup,decltype(&pffft_destroy_setup)> plan;
    std::unique_ptr<float,decltype(&pffft_aligned_free)> scratch,alignedIO;
    mutable SpinLock mutex;
    mutable FFTFallback fallback;
};
static FFT::EngineImpl<RearRealFFT> rearRealFFT;
}

