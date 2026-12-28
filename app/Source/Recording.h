#pragma once
#include "Model.h"

namespace hw {
class Studio;
inline constexpr int maxInputs22=16;

// Session preferences, deliberately not restored across devices or project files.
struct RecordingOptions {
    int source=0;   // 0: active pair, 1..16: active mono channel by ordinal.
    int countBars=0, takes=1;
    bool compensate=true;
    double offsetMs=0;
    bool splitInputs=false;
    unsigned armed=3; // bit i selects the (i+1)th active input.
};

struct RecordingPlan {
    double start=0, end=0, rate=48000, framesPerBeat=24000;
    int beatsPerBar=4, source=0, takes=1;
    juce::int64 preRoll=0, period=0, advance=0, maxFrames=std::numeric_limits<juce::int64>::max();
    bool repeated() const noexcept {return takes>1;}
    int expectedInputs=0;
    int pdc=0; // The count-in is delayed like the music, so both share one beat.
    unsigned inputMask=0; // nonzero means separate mono stems, sharing a single capture clock.
};

juce::Component* makeRecordingPanel(Studio&);
bool verifyRecording12();
bool verifyMultiCapture22(const juce::File&);
bool verifyRecordingFaults28(const juce::File&);
}
