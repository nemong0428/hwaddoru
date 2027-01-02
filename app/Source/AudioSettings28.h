#pragma once
#include <JuceHeader.h>

namespace hw {
// Remembers the audio device, buffer and MIDI inputs chosen in the audio settings.
namespace devicememory {
using Setup=juce::AudioDeviceManager::AudioDeviceSetup;
inline constexpr auto follows="followsDefault",outputName="audioOutputDeviceName",inputName="audioInputDeviceName",
    outputs="audioDeviceOutChans",inputs="audioDeviceInChans",typeName="deviceType";
inline bool sameInput(const Setup& a,const Setup& b){return a.inputDeviceName==b.inputDeviceName&&a.inputChannels==b.inputChannels;}
inline void copyInput(Setup& to,const Setup& from){
    to.inputDeviceName=from.inputDeviceName;to.inputChannels=from.inputChannels;to.useDefaultInputChannels=from.useDefaultInputChannels;
}
inline juce::AudioIODeviceType* findType(juce::AudioDeviceManager& devices,const juce::String& name){
    for(auto* type:devices.getAvailableDeviceTypes())if(type->getTypeName()==name)return type;
    return nullptr;
}
inline juce::String defaultOutput(juce::AudioDeviceManager& devices,const juce::String& name){
    // The system has no default among ASIO drivers. JUCE only returns the first one.
    auto* type=findType(devices,name);
    if(!type||!type->hasSeparateInputsAndOutputs())return {};
    const auto names=type->getDeviceNames(false);const int index=type->getDefaultDeviceIndex(false);
    return juce::isPositiveAndBelow(index,names.size())?names[index]:juce::String();
}
inline juce::File startMark(const juce::File& file){return file.getSiblingFile(file.getFileName()+".starting");}
inline std::unique_ptr<juce::XmlElement> valid(std::unique_ptr<juce::XmlElement> saved){
    if(saved&&(!saved->hasTagName("DEVICESETUP")||saved->getStringAttribute(outputName).isEmpty()))saved.reset();
    return saved;
}
inline std::unique_ptr<juce::XmlElement> read(const juce::File& file){return valid(file.existsAsFile()?juce::parseXML(file):nullptr);}
}
// The file holds the user's choice. When that device is missing, a substitute plays, and its
// settings are kept beside the choice, which returns together with the device.
class DeviceMemory28 {
    using Xml=juce::XmlElement;
    using Devices=juce::AudioDeviceManager;
    static constexpr auto spare="SUBSTITUTE";
    juce::String substituteType,substituteOutput; // Empty while the chosen device plays.
    juce::String lostType,lostInput,lostInputs;   // A chosen input that was missing at the start.
    static bool has(Devices& devices,const Xml& saved,bool input){
        auto* type=devicememory::findType(devices,saved.getStringAttribute(devicememory::typeName));
        return type&&type->getDeviceNames(input).contains(saved.getStringAttribute(input?devicememory::inputName:devicememory::outputName));
    }
    void remember(const juce::String& type,const juce::String& output){substituteType=type;substituteOutput=output;}
    // Prepares a copy for this start. The file stays as it is.
    void adapt(Devices& devices,Xml& setup,bool choice){
        using namespace devicememory;
        const auto kind=setup.getStringAttribute(typeName);
        if(setup.getBoolAttribute(follows)){
            // The system's own default may be another output today, with other channels.
            const auto current=defaultOutput(devices,kind);
            if(current.isNotEmpty()&&current!=setup.getStringAttribute(outputName)){
                setup.setAttribute(outputName,current);setup.removeAttribute(outputs);
            }
            setup.removeAttribute(follows);
        }
        // JUCE gives up the output as well when only the input is missing.
        if(auto* type=findType(devices,kind);type&&type->hasSeparateInputsAndOutputs()&&
           setup.getStringAttribute(inputName).isNotEmpty()&&!has(devices,setup,true)){
            if(choice){lostType=kind;lostInput=setup.getStringAttribute(inputName);lostInputs=setup.getStringAttribute(inputs);}
            setup.setAttribute(inputName,"");setup.setAttribute(inputs,"0");
        }
    }
public:
    bool usesSubstitute()const{return substituteOutput.isNotEmpty();}
    juce::String start(Devices& devices,const juce::File& file){
        using namespace devicememory;
        // A driver can crash or hang while it opens. The mark it leaves makes the next start
        // use the default device, so the app always opens again.
        const auto mark=startMark(file);
        std::unique_ptr<Xml> chosen,other;
        if(mark.existsAsFile())mark.deleteFile();
        else chosen=read(file);
        if(!chosen)return devices.initialiseWithDefaultDevices(0,2);
        if(auto* child=chosen->getChildByName(spare))
            if(auto* setup=child->getFirstChildElement())other=valid(std::make_unique<Xml>(*setup));
        chosen->deleteAllChildElementsWithTagName(spare);
        if(other)for(auto* input:chosen->getChildWithTagNameIterator("MIDIINPUT"))other->addChildElement(new Xml(*input));
        adapt(devices,*chosen,true);
        const auto type=chosen->getStringAttribute(typeName),output=chosen->getStringAttribute(outputName);
        mark.replaceWithText("1");
        auto error=devices.initialise(0,2,chosen.get(),!other);
        if(other&&!devices.getCurrentAudioDevice()){
            adapt(devices,*other,false);
            error=devices.initialise(0,2,other.get(),true);
        }
        // The names of ASIO drivers stay listed while the interface is off. Another type can still play.
        if(!devices.getCurrentAudioDevice()){
            const auto failed=devices.getCurrentAudioDeviceType();
            for(auto* next:devices.getAvailableDeviceTypes())if(next->getTypeName()!=failed){
                devices.setCurrentAudioDeviceType(next->getTypeName(),false);
                if(devices.getCurrentAudioDevice()){error.clear();break;}
            }
        }
        mark.deleteFile();
        if(devices.getCurrentAudioDevice()){
            const auto now=devices.getAudioDeviceSetup().outputDeviceName;
            if(now!=output||devices.getCurrentAudioDeviceType()!=type)remember(devices.getCurrentAudioDeviceType(),now);
        }
        return error;
    }
    // While a recording or monitoring borrows an input, original and borrowed hold both setups.
    // That input is not the user's choice and does not go into the file.
    void save(Devices& devices,const juce::File& file,const devicememory::Setup* original=nullptr,const devicememory::Setup* borrowed=nullptr){
        using namespace devicememory;
        auto state=devices.createStateXml();
        if(!state||state->getStringAttribute(outputName).isEmpty())return;
        if(original&&borrowed&&sameInput(devices.getAudioDeviceSetup(),*borrowed)){
            state->setAttribute(inputName,original->inputDeviceName);
            if(original->useDefaultInputChannels)state->removeAttribute(inputs);
            else state->setAttribute(inputs,original->inputChannels.toString(2));
        }
        const auto type=state->getStringAttribute(typeName),output=state->getStringAttribute(outputName);
        const bool standard=output==defaultOutput(devices,type);
        if(standard)state->setAttribute(follows,true);
        auto old=read(file);
        // JUCE moves to the default output when the chosen one is unplugged.
        if(old&&!usesSubstitute()&&standard&&old->getStringAttribute(typeName)==type&&!old->getBoolAttribute(follows)&&!has(devices,*old,false))
            remember(type,output);
        if(usesSubstitute()&&(type!=substituteType||output!=substituteOutput))remember({},{}); // Picked by the user.
        if(old&&usesSubstitute()){
            old->deleteAllChildElementsWithTagName("MIDIINPUT");old->deleteAllChildElementsWithTagName(spare);
            for(auto* input:state->getChildWithTagNameIterator("MIDIINPUT"))old->addChildElement(new Xml(*input));
            state->deleteAllChildElementsWithTagName("MIDIINPUT");
            old->createNewChildElement(spare)->addChildElement(state.release());
            state=std::move(old);
        }else if(lostInput.isNotEmpty()){
            // The list shows no input since the start, although the user picked one.
            if(type==lostType&&state->getStringAttribute(inputName).isEmpty()){
                state->setAttribute(inputName,lostInput);
                if(lostInputs.isEmpty())state->removeAttribute(inputs);else state->setAttribute(inputs,lostInputs);
            }else lostInput.clear();
        }
        juce::TemporaryFile next(file);
        if(state->writeTo(next.getFile()))next.overwriteTargetFileWithTemporary();
    }
};
// JUCE's selector shortens itself to fit its rows. As the content of a window with a minimum
// height, it made Windows stretch the picture over the larger window, away from the
// places that react to a click. This holder keeps the size of the window.
class AudioSettings28 final:public juce::Component,private juce::ChangeListener,private juce::AsyncUpdater {
    juce::AudioDeviceManager& devices;
    std::function<void()> store;
    juce::AudioDeviceSelectorComponent selector;
    juce::String before;
    bool placing=false;
    juce::String state()const{const auto xml=devices.createStateXml();return xml?xml->toString():juce::String();}
    void keep(){if(auto now=state();now!=before){before=now;store();}}
    void changeListenerCallback(juce::ChangeBroadcaster*)override{keep();}
    void handleAsyncUpdate()override{resized();}
    void childBoundsChanged(juce::Component*)override{if(!placing)triggerAsyncUpdate();}
public:
    AudioSettings28(juce::AudioDeviceManager& manager,std::function<void()> save)
        :devices(manager),store(std::move(save)),selector(manager,0,16,0,64,true,false,false,false),before(state()){
        addAndMakeVisible(selector);devices.addChangeListener(this);setSize(570,450);
    }
    ~AudioSettings28()override{devices.removeChangeListener(this);keep();}
    void resized()override{
        const juce::ScopedValueSetter<bool> busy(placing,true);
        selector.setBounds(getLocalBounds());
    }
};
}
