#pragma once
#include "InstrumentLabel.h"
#include "SampleLibrary.h"

namespace hw::projectsearch {
inline juce::String voiceText(const juce::String& kind, const juce::String& patch,
                              int program, bool drums) {
    using namespace juce;
    auto name=instrumentName(kind);
    if(kind=="gm"){
        name << " " << (drums?String::fromUTF8("Drum Kit 드럼"):String(MidiMessage::getGMInstrumentName(jlimit(0,127,program))));
    }else if(isSampleLibrary(kind)&&patch.isNotEmpty()){
        name << " " << patch << " " << samplePatchName(kind,patch);
    }
    if(kind=="salamander")name << String::fromUTF8(" Piano 피아노");
    if(kind=="audio")name << String::fromUTF8(" 오디오");
    if(kind=="sana")name << String::fromUTF8(" 사나 칩튠 8bit chiptune");
    if(kind=="fami")name << String::fromUTF8(" 파미신스 칩튠 8bit chiptune");
    return name;
}
inline juce::String trackText(const Track& t,int index) {
    using namespace juce;
    String text=String(index+1).paddedLeft('0',2)+" "+t.name+" "+t.folder+" "+instrumentLabel(t)+" "+(isMonginst(t)?soundLabel(t)+" ":juce::String());
    text << voiceText(t.instrument,t.samplePatch,t.gmProgram,t.midiChannel==10);
    if(t.instrument=="drumsampler"){
        text << String::fromUTF8(" 드럼 샘플러 키트");
        for(const auto& [pitch,pad]:t.drumPads){
            text << " " << pad.name;
            for(const auto* path:pad.files())text << " " << path->fromLastOccurrenceOf("/",false,false).fromLastOccurrenceOf("\\",false,false);
            if(auto it=t.grid.names.find(pitch);it!=t.grid.names.end())text << " " << it->second;
        }
    }
    if(t.instrument=="vst3" && t.pluginXml.isNotEmpty())
        if(auto xml=parseXML(t.pluginXml))text << " " << xml->getStringAttribute("name");
    if(t.mute)text << String::fromUTF8(" Mute 음소거");
    if(t.solo)text << String::fromUTF8(" Solo 솔로");
    if(t.frozenFile.isNotEmpty())text << String::fromUTF8(" Freeze 프리즈");
    if(t.reference)text << String::fromUTF8(" Reference 레퍼런스");
    else if(t.sendsOnly)text << String::fromUTF8(" Sends 센드");
    else if(t.bus>=1 && t.bus<=limits21::buses)
        text << String::fromUTF8(" Bus 버스 ") << String::charToString('A'+t.bus-1) << " Bus " << String::charToString('A'+t.bus-1);
    else text << String::fromUTF8(" Master 마스터");
    if(t.instrument!="audio")text << String::fromUTF8(" MIDI 미디");
    if(!t.layers.empty())text << String::fromUTF8(" Layer 레이어");
    for(const auto& layer:t.layers)text << " " << voiceText(layer.instrument,layer.samplePatch,layer.gmProgram,layer.drums);
    return displayText(text);
}
inline juce::StringArray terms(const juce::String& query) {
    auto words=juce::StringArray::fromTokens(displayText(query).trim()," \r\n\t","");
    words.removeEmptyStrings();
    for(int i=words.size()-2;i>=0;--i) {
        if((words[i].equalsIgnoreCase("Bus")||words[i]==juce::String::fromUTF8("버스")) &&
           words[i+1].length()==1&&words[i+1].toUpperCase()[0]>='A'&&words[i+1].toUpperCase()[0]<'A'+limits21::buses){
            words.set(i,"Bus "+words[i+1].toUpperCase());words.remove(i+1);
        }
    }
    return words;
}
inline bool matches(const juce::String& text, const juce::String& query) {
    for(const auto& word:terms(query))if(!text.containsIgnoreCase(word))return false;
    return true;
}
}
