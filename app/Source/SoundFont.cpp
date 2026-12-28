#include "SoundFont.h"
#include <bit>
#include "NotePan.h"

#define TSF_IMPLEMENTATION
#include "TinySoundFont/tsf.h"
namespace hw {
using namespace juce;
namespace {
struct Bank {
    tsf *data = nullptr;
    ~Bank() {
        if (data)
            tsf_close(data);
    }
};
class SoundFontProcessor final : public AudioProcessor {
  public:
    SoundFontProcessor(std::shared_ptr<Bank> source, bool drums, int preset)
        : AudioProcessor(BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true)),
          bank(std::move(source)), percussion(drums), program(preset) {
        font = tsf_copy(bank->data);
    }
    ~SoundFontProcessor() override {
        if (font)
            tsf_close(font);
    }
    void prepareToPlay(double rate, int block) override {
        tsf_set_output(font, TSF_STEREO_UNWEAVED, (int)rate, 0);
        indexed=tsf_set_max_voices(font,(int)balances.size())&&font->voiceNum==(int)balances.size();
        active.fill(0);
        if(indexed)for(int i=0;i<font->voiceNum;++i)
            if(font->voices[i].playingPreset>=0)active[i/64]|=uint64_t(1)<<(i%64);
        balances.fill(0);
        tsf_channel_set_presetnumber(font, 0, program, percussion);
        scratch.resize((size_t)jmax(1,block) * 2);
    }
    void releaseResources() override {
        tsf_reset(font);
    }
    void processBlock(AudioBuffer<float> &out, MidiBuffer &midi) override {
        if(scratch.empty()){out.clear();return;}
        int cursor = 0;
        auto render = [&](int end) {
            int count = end - cursor;
            if (count <= 0)
                return;
            if(indexed&&!(active[0]||active[1])){
                out.clear(cursor,count);
                cursor=end;
                return;
            }
            while(cursor<end){
                const auto size=jmin(end-cursor,(int)scratch.size()/2);
                if(!indexed)tsf_render_float(font,scratch.data(),size,0);
                else{
                    // Same stereo layout and summation order as tsf_render_float.
                    // Let TSF retire each voice, including release and pedal tails.
                    FloatVectorOperations::clear(scratch.data(),size*2);
                    for(size_t word=0;word<active.size();++word)
                        for(auto bits=active[word];bits;bits&=bits-1){
                            const auto bit=std::countr_zero(bits);
                            auto& v=font->voices[64*word+bit];
                            if(v.playingPreset>=0)tsf_voice_render(font,&v,scratch.data(),size);
                            if(v.playingPreset<0)active[word]&=~(uint64_t(1)<<bit);
                        }
                }
                for(int ch=0;ch<2;++ch)out.copyFrom(ch,cursor,scratch.data()+ch*size,size);
                cursor+=size;
            }
        };
        notePan::Next balance;
        for (auto e : midi) {
            render(jlimit(0, out.getNumSamples(), e.samplePosition));
            auto m = e.getMessage();
            if (balance.marker(m,e.samplePosition))continue;
            if (m.isNoteOn()) {
                const auto index=font->voicePlayIndex;
                const auto pan=balance.take(m.getNoteNumber(),e.samplePosition);
                if(indexed)reserveStrike(m.getNoteNumber(),m.getVelocity());
                tsf_channel_note_on(font, 0, m.getNoteNumber(), m.getFloatVelocity());
                // TinySoundFont assigns one playIndex to all layers of a note.
                // Adjust only those voices, including retriggers on the same key.
                for(int i=0;i<font->voiceNum&&i<(int)balances.size();++i){
                    auto& v=font->voices[i];
                    if(v.playingPreset<0||v.playIndex!=index)continue;
                    active[i/64]|=uint64_t(1)<<(i%64);
                    balances[(size_t)i]=pan;
                    applyPan(v,pan);
                }
            }
            else if (m.isNoteOff())
                tsf_channel_note_off(font, 0, m.getNoteNumber());
            else if (m.isController()) {
                const auto cc=m.getControllerNumber();
                tsf_channel_midi_control(font, 0, cc, m.getControllerValue());
                // These messages recompute the SF2's own pan factors.
                if(cc==10||cc==42||cc==121)
                    for(int i=0;i<font->voiceNum&&i<(int)balances.size();++i)
                        if(font->voices[i].playingPreset>=0)applyPan(font->voices[i],balances[(size_t)i]);
            }
            else if (m.isPitchWheel())
                tsf_channel_set_pitchwheel(font, 0, m.getPitchWheelValue());
            else if (m.isProgramChange())
                tsf_channel_set_presetnumber(font, 0, m.getProgramChangeNumber(), percussion);
        }
        render(out.getNumSamples());
    }
    const String getName() const override {
        return "SoundFont";
    }
    bool acceptsMidi() const override {
        return true;
    }
    bool producesMidi() const override {
        return false;
    }
    double getTailLengthSeconds() const override {
        return 2;
    }
    bool hasEditor() const override {
        return false;
    }
    AudioProcessorEditor *createEditor() override {
        return nullptr;
    }
    int getNumPrograms() override {
        return tsf_get_presetcount(font);
    }
    int getCurrentProgram() override {
        return tsf_channel_get_preset_index(font, 0);
    }
    void setCurrentProgram(int i) override {
        tsf_channel_set_presetindex(font, 0, i);
    }
    const String getProgramName(int i) override {
        return String::fromUTF8(tsf_get_presetname(font, i));
    }
    void changeProgramName(int, const String &) override {}
    void getStateInformation(MemoryBlock &) override {}
    void setStateInformation(const void *, int) override {}
    tsf *font = nullptr;

  private:
    std::shared_ptr<Bank> bank;
    bool percussion;
    int program;
    std::vector<float> scratch;
    std::array<float,96> balances{};
    std::array<uint64_t,2> active{};
    bool indexed=false;
    void reserveStrike(int key,int velocity) noexcept {
        // TSF normally discards new notes when no voices are in release.
        // Keep its usual fast path. In dense blocks reserve enough slots for
        // a whole incoming strike (including split stereo SF2 regions).
        const int used=std::popcount(active[0])+std::popcount(active[1]);
        int free=font->voiceNum-used;
        const auto index=tsf_channel_get_preset_index(font,0);
        if(!isPositiveAndBelow(index,font->presetNum))return;
        auto& preset=font->presets[index];
        if(free>=preset.regionNum)return;
        int regions=0;
        for(int i=0;i<preset.regionNum;++i){
            const auto& r=preset.regions[i];
            regions+=key>=r.lokey&&key<=r.hikey&&velocity>=r.lovel&&velocity<=r.hivel;
            if(regions==font->voiceNum)break;
        }
        // Retire voices as a group by playIndex, keeping L/R in sync.
        while(free<regions){
            int victim=-1;
            auto rank=[](const tsf_voice& v){
                const int tier=v.ampenv.segment==TSF_SEGMENT_RELEASE?0:v.heldSustain?1:2;
                return std::tuple{tier,tier==2?1.f:v.ampenv.level,v.playIndex};
            };
            for(int i=0;i<font->voiceNum;++i)
                if(font->voices[i].playingPreset>=0 && (victim<0||rank(font->voices[i])<rank(font->voices[victim])))victim=i;
            if(victim<0)return;
            const auto strike=font->voices[victim].playIndex;
            for(int i=0;i<font->voiceNum;++i){
                auto& v=font->voices[i];
                if(v.playingPreset<0||v.playIndex!=strike)continue;
                tsf_voice_kill(&v);active[i/64]&=~(uint64_t(1)<<(i%64));++free;
            }
        }
    }
    static void applyPan(tsf_voice& v,float pan){
        if(pan==0.f)return;
        // Shift the original SF2 panorama (also for stereo samples split
        // into distinct layers), keeping the original combined power.
        auto& raised=pan>0?v.panFactorRight:v.panFactorLeft;
        auto& lowered=pan>0?v.panFactorLeft:v.panFactorRight;
        const auto amount=std::abs(pan);
        raised=std::sqrt(raised*raised+lowered*lowered*amount);
        lowered*=std::sqrt(1.f-amount);
    }
};
} // namespace
std::unique_ptr<AudioProcessor> makeSoundFont(const Track &t, String &error) {
    static std::map<String, std::weak_ptr<Bank>> banks;
    static CriticalSection guard;
    const ScopedLock lock(guard);
    auto bank = banks[t.pluginXml].lock();
    if (!bank) {
        bank = std::make_shared<Bank>();
        const auto exe = File::getSpecialLocation(File::currentExecutableFile).getParentDirectory();
#if JUCE_MAC
        auto standard = exe.getSiblingFile("Resources").getChildFile("GM/TimGM6mb.sf2");
#else
        auto standard = exe.getChildFile("Instruments/GM/TimGM6mb.sf2");
#endif
        File f = t.pluginXml.isEmpty() ? standard : File(t.pluginXml);
        MemoryBlock bytes;
        if (f.getSize() <= 256 * 1024 * 1024 && f.loadFileAsData(bytes))
            bank->data = tsf_load_memory(bytes.getData(), (int)bytes.getSize());
        if (!bank->data) {
            error = String::fromUTF8("SF2 파일을 열 수 없습니다.");
            return {};
        }
        banks[t.pluginXml] = bank;
    }
    auto p = std::make_unique<SoundFontProcessor>(bank, t.midiChannel == 10, t.gmProgram);
    if (!p->font) {
        error = String::fromUTF8("SoundFont를 불러올 메모리가 부족합니다.");
        return {};
    }
    return p;
}
bool verifySampleVoices12();
bool verifyVoiceActivity12(){
    if(!verifySampleVoices12())return false;
    using namespace juce;
    Track t;t.instrument="gm";
    String error;
    auto fast=makeSoundFont(t,error), baseline=makeSoundFont(t,error);
    if(!fast||!baseline)return false;
    constexpr int n=128;
    fast->prepareToPlay(24000,n);baseline->prepareToPlay(24000,n);
    auto* reference=static_cast<SoundFontProcessor*>(baseline.get())->font;
    AudioBuffer<float> out(2,n);MidiBuffer events;
    std::array<float,n*2> old{};
    bool tail=false,retrigger=false;
    for(int block=0;block<780;++block){
        events.clear();
        if(block==2||block==765)events.addEvent(MidiMessage::noteOn(1,60,(uint8)100),23);
        if(block==3)events.addEvent(MidiMessage::controllerEvent(1,64,127),100);
        if(block==8||block==770)events.addEvent(MidiMessage::noteOff(1,60),50);
        if(block==17)events.addEvent(MidiMessage::controllerEvent(1,64,0),73);
        int cursor=0;
        auto render=[&](int end){
            int size=end-cursor;
            tsf_render_float(reference,old.data(),size,0);
            for(int ch=0;ch<2;++ch)for(int k=0;k<size;++k)
                if(std::abs(old[ch*size+k]-out.getSample(ch,cursor+k))>1.e-6f)return false;
            cursor=end;return true;
        };
        out.setSample(0,0,1); // verify that idle blocks actually clear stale output
        fast->processBlock(out,events);
        for(const auto e:events){
            if(!render(e.samplePosition))return false;
            auto m=e.getMessage();
            if(m.isNoteOn())tsf_channel_note_on(reference,0,60,m.getFloatVelocity());
            if(m.isNoteOff())tsf_channel_note_off(reference,0,60);
            if(m.isController())tsf_channel_midi_control(reference,0,64,m.getControllerValue());
        }
        if(!render(n))return false;
        if(block==20)tail=out.getMagnitude(0,n)>1.e-6f;
        if(block==766)retrigger=out.getMagnitude(0,n)>1.e-6f;
    }

    // A dense burst on a single key must retain the last strike even
    // when no prior key has yet entered release.
    auto* full=static_cast<SoundFontProcessor*>(fast.get())->font;
    events.clear();
    for(int i=0;i<135;++i)events.addEvent(MidiMessage::noteOn(1,60,(uint8)96),0);
    fast->processBlock(out,events);
    const auto last=full->voicePlayIndex-1;
    bool found=false;
    for(int i=0;i<full->voiceNum;++i)found|=full->voices[i].playingPreset>=0&&full->voices[i].playIndex==last;
    fast->releaseResources();baseline->releaseResources();
    return tail&&retrigger&&found;
}
} // namespace hw
