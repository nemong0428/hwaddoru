#pragma once
#include "PluginLoad25.h"
#include "Model.h"
#include "ebur128.h"
namespace hw {
struct LoudnessMeter {
    ebur128_state *state = nullptr;
    std::vector<float> stereo;
    std::atomic<float> integrated{-INFINITY}, truePeak{0};
    std::atomic<float> momentary{-INFINITY},shortTerm{-INFINITY},rangeLu{-INFINITY};
    std::atomic<uint64_t> measuredFrames{0};
    std::atomic<int> rateHz{0};
    uint64_t elapsed=0;
    int next = 0;
    ~LoudnessMeter() {
        if (state)
            ebur128_destroy(&state);
    }
    void prepare(double rate, int block) {
        if (state)
            ebur128_destroy(&state);
        state = ebur128_init(2, (unsigned long)rate,
                             EBUR128_MODE_I | EBUR128_MODE_LRA | EBUR128_MODE_TRUE_PEAK | EBUR128_MODE_HISTOGRAM);
        stereo.resize(block * 2);
        integrated = -INFINITY;
        truePeak = 0;
        elapsed=0;measuredFrames=0;rateHz=(int)rate;
        momentary=-INFINITY;shortTerm=-INFINITY;rangeLu=-INFINITY;
        next = 0;
    }
    void add(const juce::AudioBuffer<float> &b, int offset, int count) {
        if (!state || b.getNumChannels() < 1)
            return;
        for (int i = 0; i < count; ++i)
            for (int ch = 0; ch < 2; ++ch)
                stereo[2 * i + ch] = b.getSample(juce::jmin(ch, b.getNumChannels() - 1), offset + i);
        if(ebur128_add_frames_float(state, stereo.data(), count))return;
        elapsed+=(uint64_t)count;
        if ((next -= count) <= 0) {
            next = (int)(state->samplerate / 5);
            double l, peakL, peakR;
            if(elapsed*5>=2*state->samplerate&&!ebur128_loudness_momentary(state,&l))
                momentary=(float)l;
            if(elapsed>=3*state->samplerate){
                if(!ebur128_loudness_shortterm(state,&l))shortTerm=(float)l;
                if(!ebur128_loudness_range(state,&l))rangeLu=(float)l;
            }
            measuredFrames=elapsed;
            if (!ebur128_loudness_global(state, &l))
                integrated = (float)l;
            if (!ebur128_true_peak(state, 0, &peakL) && !ebur128_true_peak(state, 1, &peakR))
                truePeak = (float)std::max(peakL, peakR);
        }
    }
};
// No locks, allocation or UI work in the callback. Native process crashes
// require a separate host; this guard covers C++ exceptions and invalid PCM.
inline bool guardedProcess(juce::AudioProcessor& plugin,juce::AudioBuffer<float>& buffer,
                           juce::MidiBuffer& midi,std::atomic<bool>& failed,PluginLoad25* meter=nullptr) noexcept{
    if(failed.load(std::memory_order_relaxed))return false;
    try{
        const auto start=meter?juce::Time::getHighResolutionTicks():0;
        plugin.processBlock(buffer,midi);
        if(meter)meter->finish(start,buffer.getNumSamples());
        bool ok=true;
        for(int ch=0;ch<buffer.getNumChannels();++ch){
            auto* data=buffer.getReadPointer(ch);
            for(int n=0;n<buffer.getNumSamples();++n)if(!std::isfinite(data[n])){ok=false;break;}
        }
        if(ok)return true;
    }catch(...){}
    buffer.clear();midi.clear();
    failed.store(true,std::memory_order_relaxed);
    return false;
}
struct Blend23;
struct RackEntry {
    juce::String xml, initialState;
    std::shared_ptr<juce::AudioPluginInstance> plugin;
    // 0 = disabled, -1 = unavailable (normal stereo processing), 1/2 = active.
    int sidechainChannels = 0;
    bool sidechainSupported = false;
    // Copies of the active rack share the plug-in and its scratch storage.
    // Only the audio thread writes to this storage.
    std::shared_ptr<juce::AudioBuffer<float>> sidechainScratch;
    std::shared_ptr<std::atomic<bool>> failed=std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<Blend23> blend;
    juce::String identity23, defaults;
    // Set when the FX could not be opened: AudioEngine::sources28 at that time.
    juce::int64 missing28=0;
    bool wantedSidechain28=false;
    std::shared_ptr<PluginLoad25> meter25=std::make_shared<PluginLoad25>();
    bool healthy()const{return plugin&&!failed->load(std::memory_order_relaxed);}
};
void prepareInsertScratch(RackEntry&, int maximumBlock);
void processInsert(RackEntry&, juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>& key,
                   juce::MidiBuffer&);
bool verifyInsertSidechain();
} // namespace hw
