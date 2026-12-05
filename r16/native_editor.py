"""Expose the embedded VST3 controller's original IPlugView to the outer host."""
from pathlib import Path
import sys

def replace_once(path, before, after):
    text=path.read_text()
    if text.count(before)!=1:
        raise ValueError(f"Unexpected pinned JUCE source at {path.name}")
    path.write_text(text.replace(before,after))

def patch(client, host):
    replace_once(client,"using VST3InterfaceType =", 'extern "C" void* zauroOriginalEditor(AudioProcessor*);\n\nusing VST3InterfaceType =')
    replace_once(client,"return new JuceVST3Editor (*this, *audioProcessor);",
                 "return static_cast<IPlugView*>(zauroOriginalEditor(pluginInstance));")
    replace_once(host,"AudioProcessorEditor* createEditor() override\n    {\n        if (auto view = becomeVSTComSmartPtrOwner (tryCreatingView()))",
                 "void* originalViewForHost() { return tryCreatingView(); }\n    AudioProcessorEditor* createEditor() override\n    {\n        if (auto view = becomeVSTComSmartPtrOwner (tryCreatingView()))")
    replace_once(host,"JUCE_END_NO_SANITIZE\n\n} // namespace juce", 'JUCE_END_NO_SANITIZE\n\nextern "C" void* zauroHostedView(AudioPluginInstance* p) {\n    return p ? static_cast<VST3PluginInstance*>(p)->originalViewForHost() : nullptr;\n}\n} // namespace juce')

if __name__=="__main__":
    m=Path(sys.argv[1])/"modules"
    patch(m/"juce_audio_plugin_client/juce_audio_plugin_client_VST3.cpp",m/"juce_audio_processors/format_types/juce_VST3PluginFormat.cpp")

