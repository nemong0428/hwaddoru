#pragma once
#include "Model.h"

namespace hw::notePan {
// A short internal tag preceding a scheduled Note Off disambiguates nested
// notes on the same key. Removed by LayerEngine before the MIDI reaches any
// instrument. Hardware Note Off velocity is left untouched.
inline void tagRelease(juce::MidiBuffer& buffer,const Note& note,int sample){
    auto attack=juce::MidiMessage::noteOn(1,note.pitch,note.velocity).getVelocity();
    if(!attack)return;
    const juce::uint8 bytes[]{0xf0,0x7d,'L','V',(juce::uint8)note.pitch,attack,0xf7};
    buffer.addEvent(bytes,(int)sizeof(bytes),sample);
}
inline int releaseTag(const juce::MidiMessage& m) noexcept{
    if(m.getRawDataSize()!=7)return 0;
    const auto* b=m.getRawData();
    return b[0]==0xf0&&b[1]==0x7d&&b[2]=='L'&&b[3]=='V'&&b[6]==0xf7?b[5]:0;
}
// Private, same-sample annotation for the native samplers only. The synth
// consumes this immediately before the matching Note On. Eight bytes fit
// JUCE's inline message storage on both desktop targets.
inline void append(juce::MidiBuffer& buffer,const Note& note,int sample){
    if(note.pan==0.f)return;
    const int value=8192+juce::roundToInt(juce::jlimit(-1.f,1.f,note.pan)*8191.f);
    const juce::uint8 bytes[]{0xf0,0x7d,'H','W',(juce::uint8)note.pitch,
                             (juce::uint8)(value&127),(juce::uint8)(value>>7),0xf7};
    buffer.addEvent(bytes,(int)sizeof(bytes),sample);
}

// The turn of a round robin, for the drum sampler alone. Previews and keys played by
// hand have none, so they never move the order of the song.
inline void turn(juce::MidiBuffer& buffer,const Note& note,int sample,juce::uint32 pass=0){
    if(note.turn<0)return;
    const int value=(int)((note.turn+(juce::uint64)pass*(juce::uint64)note.turnsInLoop)%15120);
    const juce::uint8 bytes[]{0xf0,0x7d,'R',(juce::uint8)note.pitch,(juce::uint8)(value&127),(juce::uint8)(value>>7),0xf7};
    buffer.addEvent(bytes,(int)sizeof(bytes),sample);
}
inline int turnOf(const juce::MidiMessage& m,int& key) noexcept{
    if(m.getRawDataSize()!=7)return -1;
    const auto* b=m.getRawData();
    if(b[0]!=0xf0||b[1]!=0x7d||b[2]!='R'||b[6]!=0xf7)return -1;
    key=b[3];return b[4]+b[5]*128;
}
struct Next {
    int key=-1,position=-1;
    float pan=0;
    bool marker(const juce::MidiMessage& m,int sample) noexcept {
        if(m.getRawDataSize()!=8)return false;
        const auto* b=m.getRawData();
        if(b[0]!=0xf0||b[1]!=0x7d||b[2]!='H'||b[3]!='W'||b[7]!=0xf7)return false;
        key=b[4];position=sample;
        pan=juce::jlimit(-1.f,1.f,((int)b[5]+(int)b[6]*128-8192)/8191.f);
        return true;
    }
    float take(int note,int sample) noexcept {
        const float result=note==key&&position==sample?pan:0.f;
        key=-1;
        return result;
    }
};
}
