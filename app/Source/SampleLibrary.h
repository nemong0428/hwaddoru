#pragma once
#include "Model.h"
#include <map>

namespace hw {
struct SampleInfo21 {
    int patches=0,banks=0;
    juce::int64 bytes=0;
    juce::File folder; // Parent of catalog.json for this instrument.
    bool damaged=false;
};
// Accept a single library, a legacy combined catalog or a parent of split libraries.
// An empty instrument aggregates only the valid libraries in the selected folder.
SampleInfo21 inspectBanks21(const juce::File&,const juce::String& instrument={});
SampleInfo21 sampleInfo21(const juce::String& instrument);
juce::File activeSamples21(const juce::String& instrument="vcsl");
juce::File defaultSamples21();
juce::File sampleData21();
// Connecting an incomplete set leaves all other links alone. An empty folder
// resets the named link (or all links if no instrument was specified).
bool linkSamples21(const juce::File&,const juce::String& instrument={});
bool linkedSamples21(const juce::String& instrument={});
void refreshSamples21();
juce::int64 sampleSources21();
// Test process only. Ignores user links and all bundled or portable libraries.
void setSampleTestRoot21(juce::File);
bool verifyLibraryFolders21(const juce::File& testOutput);
bool isSampleLibrary(const juce::String& instrument);
juce::String sampleLibraryName(const juce::String& instrument);
juce::StringArray samplePatches(const juce::String& instrument);
juce::String samplePatchName(const juce::String& instrument, const juce::String& patch);
juce::String samplePatchGroup(const juce::String& instrument, const juce::String& patch);
juce::Range<int> sampleNoteRange(const juce::String& instrument, const juce::String& patch);
std::bitset<128> sampleMappedKeys(const juce::String& instrument, const juce::String& patch);
float sampleGain25(const juce::String& instrument, const juce::String& patch);
int sampleDefaultSwitch(const juce::String& instrument, const juce::String& patch);
int samplePreviewNote(const juce::String& instrument, const juce::String& patch, int keyswitch = -1, int velocity = 100);
std::map<int, juce::String> sampleSwitchMap(const juce::String& instrument, const juce::String& patch);
// Notes that had to wait for the disk during live playback, over all samplers.
unsigned sampleGaps() noexcept;
// False while a sampler is still reading the beginning of its samples.
bool sampleHeadsReady(const juce::AudioProcessor*) noexcept;
// For checks that play faster than real time. While the result is held, live
// samplers of this patch read the disk whenever they need it, like offline ones.
std::shared_ptr<const void> assumeSamplesRead(const juce::String& instrument, const juce::String& patch={});
// A generated one-key instrument for tests. Its sample is unread until arrive() is called.
std::unique_ptr<juce::AudioProcessor> makeUnreadSampler(std::function<void()>& arrive);
std::unique_ptr<juce::AudioProcessor> makeSampleInstrument(const Track&, juce::String& error);
}
