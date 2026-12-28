#pragma once
#include <JuceHeader.h>
#include <bitset>
#include <cmath>

namespace hw::sound25 {
inline juce::uint8 velocity(int attack, float exponent) noexcept {
    if (attack <= 0) return 0;
    if (attack >= 127) return 127;
    if (exponent == 1.f || !std::isfinite(exponent)) return (juce::uint8)attack;
    // A quiet strike must never turn into a Note Off.
    return (juce::uint8)juce::jlimit(1,127,juce::roundToInt(127.f * std::pow(attack/127.f,juce::jlimit(.25f,4.f,exponent))));
}

// 'events' is the runtime's private mutable buffer, after merging live and
// sequenced input. Neither the captured MIDI nor the project is touched.
// JUCE exposes a read-only view even for a mutable MidiBuffer. Overwrite a
// single payload byte in place so the audio thread never grows a second buffer.
inline void shape(juce::MidiBuffer& events,float exponent,const std::bitset<128>& switches) noexcept {
    if(exponent == 1.f || !std::isfinite(exponent))return;
    for (const auto event : events) {
        const auto* b=event.data;
        if(event.numBytes==3 && (b[0]&0xf0)==0x90 && b[1]<128 && b[2]>0 && b[2]<128 && !switches[b[1]])
            const_cast<juce::uint8*>(b)[2]=velocity(b[2],exponent);
        // The internal Layer release tag carries the original attack velocity.
        // Keep that discriminator consistent for overlapping notes on one key.
        else if(event.numBytes==7 && b[0]==0xf0 && b[1]==0x7d && b[2]=='L' && b[3]=='V' &&
                b[4]<128 && b[5]<128 && b[6]==0xf7 && !switches[b[4]])
            const_cast<juce::uint8*>(b)[5]=velocity(b[5],exponent);
    }
}
}
