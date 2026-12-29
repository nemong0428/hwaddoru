#pragma once
#include <JuceHeader.h>
#include <vector>
#include <optional>
#include <set>

namespace hw::setup {
// A focused panel is opened for a suggestion or for missing project dependencies.
// An empty selection shows all four optional plug-ins and VCSL.
enum class AddOn { essentials, supermassive, ott, famisynth };
using Selection = std::set<AddOn>;
std::optional<AddOn> suggestion(const juce::PluginDescription&);
bool famisynthInstalled();
juce::File privateFolder(); // effects that earlier versions installed
juce::File bundledFolder();
juce::File manifest();

// The same normalized VST3 class ID on both platforms. Do not use the
// sender's filesystem path for the bundled instrument.
bool bundledVial(const juce::PluginDescription&);
bool bundledMonginst(const juce::PluginDescription&);
juce::PluginDescription monginst();
void preferBundledInstruments(juce::AudioPluginFormatManager&,juce::KnownPluginList&);

std::vector<juce::File> candidates(const juce::File& extra);
bool scanOne(juce::AudioPluginFormatManager&, const juce::File&, juce::KnownPluginList&, bool scanInWorker=true);

struct Summary {
    // These two lists cover the 34 Essentials effects only.
    juce::StringArray found, missing;
    bool supermassive = false, ott = false, vial = false, monginst = false;
    bool complete() const; // Essentials and Supermassive only. The installer also tracks OTT, FAMISYNTH-II and VCSL.
};
Summary status(const juce::KnownPluginList&);
// True for any readable v1 cache, including an empty or partial list. Stale stamps are skipped.
bool load(juce::KnownPluginList&);
bool save(const juce::KnownPluginList&);
// Validate worker output in the parent before registering it.
bool acceptScan(juce::KnownPluginList&,const juce::File&,const juce::PluginDescription&);
bool recognised(const juce::PluginDescription&);
bool verifySetupScan();
}
