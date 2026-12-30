#include "InstrumentLabel.h"
namespace hw {
using namespace juce;
namespace {
// JUCE wraps the plug-in's own state twice: base64 in a VST3PluginState element, and that
// element in base64 again in the project. The plug-in adds private bytes after its XML.
struct Opened {
    std::unique_ptr<XmlElement> host,sound;
    MemoryBlock rest;
};
Opened open(const String& state){
    Opened o;
    MemoryBlock outer,inner;
    if(state.isEmpty()||!outer.fromBase64Encoding(state))return {};
    o.host=AudioProcessor::getXmlFromBinary(outer.getData(),(int)outer.getSize());
    auto* component=o.host&&o.host->hasTagName("VST3PluginState")?o.host->getChildByName("IComponent"):nullptr;
    if(!component||!inner.fromBase64Encoding(component->getAllSubText())||inner.getSize()<9)return {};
    o.sound=AudioProcessor::getXmlFromBinary(inner.getData(),(int)inner.getSize());
    if(!o.sound||!o.sound->hasTagName("MonginstPiano"))return {};
    const auto used=(size_t)ByteOrder::littleEndianInt(addBytesToPointer(inner.getData(),4))+9;
    if(used<inner.getSize())o.rest.append(addBytesToPointer(inner.getData(),used),inner.getSize()-used);
    return o;
}
}
const StringArray& monginstSounds(){
    static const StringArray sounds{"Hikari Grand","Nozomi Jazz"};
    return sounds;
}
int monginstSound(const String& state){
    if(state.isEmpty())return 0;
    // Track lists ask for this on every repaint.
    thread_local std::map<String,int> known;
    if(auto found=known.find(state);found!=known.end())return found->second;
    int sound=0;
    if(const auto o=open(state);o.sound)if(auto* choice=o.sound->getChildByAttribute("id","instrument"))
        sound=roundToInt(choice->getDoubleAttribute("value"));
    if(!isPositiveAndBelow(sound,monginstSounds().size()))sound=0;
    if(known.size()>=64)known.clear();
    known.emplace(state,sound);
    return sound;
}
String withMonginstSound(const String& state,int sound){
    auto o=open(state);
    if(!o.sound){
        if(sound==0)return {};
        o.host=std::make_unique<XmlElement>("VST3PluginState");
        o.host->createNewChildElement("IComponent");
        o.sound=std::make_unique<XmlElement>("MonginstPiano");
        o.rest.reset();
    }
    auto* choice=o.sound->getChildByAttribute("id","instrument");
    if(!choice){
        choice=o.sound->createNewChildElement("PARAM");
        choice->setAttribute("id","instrument");
    }
    choice->setAttribute("value",(double)sound);
    MemoryBlock inner,outer;
    AudioProcessor::copyXmlToBinary(*o.sound,inner);
    inner.append(o.rest.getData(),o.rest.getSize());
    auto* component=o.host->getChildByName("IComponent");
    component->deleteAllTextElements();
    component->addTextElement(inner.toBase64Encoding());
    AudioProcessor::copyXmlToBinary(*o.host,outer);
    return outer.toBase64Encoding();
}
bool verifyMonginstState(){
    const auto jazz=withMonginstSound({},1);
    const auto back=withMonginstSound(jazz,0);
    if(monginstSound({})!=0||monginstSound("5.broken")!=0||monginstSound(jazz)!=1||monginstSound(back)!=0||
       withMonginstSound({},0).isNotEmpty()||withMonginstSound(back,1)!=jazz)return false;
    // Knobs, the plug-in's private bytes and the controller state survive a change of sound.
    XmlElement host("VST3PluginState"),own("MonginstPiano");
    auto* knob=own.createNewChildElement("PARAM");
    knob->setAttribute("id","release");knob->setAttribute("value",70.);
    MemoryBlock inner,outer;
    AudioProcessor::copyXmlToBinary(own,inner);inner.append("private",7);
    host.createNewChildElement("IComponent")->addTextElement(inner.toBase64Encoding());
    host.createNewChildElement("IEditController")->addTextElement("keep");
    AudioProcessor::copyXmlToBinary(host,outer);
    const auto old=outer.toBase64Encoding();
    const auto next=withMonginstSound(old,1);
    const auto o=open(next);
    const auto* kept=o.sound?o.sound->getChildByAttribute("id","release"):nullptr;
    return monginstSound(old)==0&&monginstSound(next)==1&&kept&&kept->getDoubleAttribute("value")==70.&&
           o.rest==MemoryBlock("private",7)&&o.host->getChildElementAllSubText("IEditController",{})=="keep";
}
}
