#pragma once
#include <JuceHeader.h>
namespace hw {
// Host playback uses setValue(). Editor notifications reach the listener
// through setValueNotifyingHost(). Only the message thread touches history.
struct PluginInput25 final:private juce::AudioProcessorListener {
    std::shared_ptr<juce::AudioProcessor> owner;
    std::atomic<juce::uint64> serial{0};
    explicit PluginInput25(std::shared_ptr<juce::AudioProcessor> p):owner(std::move(p)){owner->addListener(this);}
    ~PluginInput25()override{owner->removeListener(this);}
    void audioProcessorParameterChanged(juce::AudioProcessor*,int,float)override{
        serial.fetch_add(1,std::memory_order_relaxed);
    }
    void audioProcessorChanged(juce::AudioProcessor*,const ChangeDetails& d)override{
        if(d.programChanged||d.nonParameterStateChanged)serial.fetch_add(1,std::memory_order_relaxed);
    }
};
}
