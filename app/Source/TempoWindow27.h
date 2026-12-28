#pragma once
#include "Model.h"

namespace hw {
// The next callback starts on a whole frame. A fractional BPM crossing can
// put its beat on either side of start + frames * beatsPerSample.
void scheduleUntil27(const Track&, double start, double end, int frames, double beatsPerSample,
                     bool chase, juce::MidiBuffer&, const std::bitset<128>& switchKeys,
                     double stopBeat, bool perNotePan, bool tagLayerReleases, uint32_t passNumber,
                     const NoteIndex21* index);
}
