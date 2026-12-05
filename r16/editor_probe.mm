#import <Cocoa/Cocoa.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include <dlfcn.h>
#include <fstream>
extern "C" void* zauroHostedView(juce::AudioPluginInstance*);
namespace {
using namespace Steinberg;
int width(const ViewRect& r){return r.right-r.left;}
int height(const ViewRect& r){return r.bottom-r.top;}
void pump(){for (int i=0;i<8;++i)CFRunLoopRunInMode(kCFRunLoopDefaultMode,.01,true);}
struct Frame final: IPlugFrame {
    NSWindow* window;
    explicit Frame(NSWindow* w):window(w){}
    tresult PLUGIN_API queryInterface(const TUID,void** object)override{*object=nullptr;return kNoInterface;}
    uint32 PLUGIN_API addRef()override{return 1;}
    uint32 PLUGIN_API release()override{return 1;}
    tresult PLUGIN_API resizeView(IPlugView* view,ViewRect* size)override{
        if(!view||!size||width(*size)<=0||height(*size)<=0)return kInvalidArgument;
        [window setContentSize:NSMakeSize(width(*size),height(*size))];
        return view->onSize(size);
    }
};
}
void checkNativeEditor(juce::AudioPluginInstance& instance,const char* output){
    @autoreleasepool {
        auto* view=static_cast<Steinberg::IPlugView*>(zauroHostedView(&instance));
        if(!view)throw std::runtime_error("missing IPlugView");
        Dl_info info{};
        if(!dladdr(*reinterpret_cast<void**>(view),&info)||!info.dli_fname)throw std::runtime_error("editor module unavailable");
        Steinberg::ViewRect initial{};
        if(view->getSize(&initial)!=Steinberg::kResultOk||width(initial)<=0||height(initial)<=0)throw std::runtime_error("invalid original view bounds");
        NSWindow* win=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,width(initial),height(initial)) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        Frame frame(win); view->setFrame(&frame);
        if(view->attached((__bridge void*)[win contentView],Steinberg::kPlatformTypeNSView)!=Steinberg::kResultOk)throw std::runtime_error("hidden NSView attachment failed");
        pump();
        Steinberg::ViewRect actual{};view->getSize(&actual);
        const unsigned children=(unsigned)[[[win contentView] subviews] count];
        std::ofstream out(output);
        out<<info.dli_fname<<"\n"<<width(initial)<<" "<<height(initial)<<" "<<width(actual)<<" "<<height(actual)<<" "<<(view->canResize()==Steinberg::kResultTrue)<<" "<<children<<"\n";
        view->removed();view->setFrame(nullptr);view->release();[win orderOut:nil];
        if(!children||!out)throw std::runtime_error("missing attached native controls or report");
    }
}

