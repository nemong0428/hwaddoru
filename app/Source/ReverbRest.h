#pragma once
#include "RoomReverb.h"

namespace hw {
// Below this a tail counts as over. On Intel, JUCE's denormal protection keeps the
// reverb circling around 1e-6 for ever instead of letting it fade to zero.
#if JUCE_INTEL
constexpr float reverbFloor=3.e-6f;
#else
constexpr float reverbFloor=1.e-8f;
#endif
// A wet-only reverb that stops once its tail is over. It wakes with the first
// sample that is not zero, so nothing audible is ever skipped.
struct ReverbRest {
    double quiet=0;
    template<class Room>
    void process(Room& room,juce::AudioBuffer<float>& data,int n,double rate) noexcept {
        const bool silent=data.getMagnitude(0,0,n)==0&&data.getMagnitude(1,0,n)==0;
        if(silent&&quiet>=rate)return;
        room.processStereo(data.getWritePointer(0),data.getWritePointer(1),n);
        // Longer than every comb and all-pass, so no echo is still on its way.
        if(!silent||data.getMagnitude(0,0,n)>reverbFloor||data.getMagnitude(1,0,n)>reverbFloor)quiet=0;
        else if((quiet+=n)>=rate)room.reset();
    }
};
}
