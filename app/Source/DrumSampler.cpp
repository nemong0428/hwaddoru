#include "DrumSampler.h"
#include "Audio.h"
#include "NotePan.h"
#include "Resample.h"
#include <cmath>
#include <mutex>

namespace hw {
using namespace juce;

namespace {
constexpr int64_t MiB=1024*1024;
constexpr int64_t padLimit=64*MiB, kitLimit=512*MiB;
String trDrum(const char* text) { return String::fromUTF8(text); }

Result checkPad(int key, const DrumPad& pad) {
    if(!isPositiveAndBelow(key,128) || !File::isAbsolutePath(pad.file)
       || !(pad.start>=0 && pad.end<=1 && pad.start<pad.end)
       || !(pad.tune>=-24 && pad.tune<=24 && pad.pan>=-1 && pad.pan<=1)
       || !(pad.gainDb>=-60 && pad.gainDb<=12) || pad.choke<0 || pad.choke>16)
        return Result::fail(trDrum("드럼 패드 설정을 확인하세요."));
    return Result::ok();
}
int64_t bytesFor(const AudioFormatReader& r) {
    return r.lengthInSamples*r.numChannels*sizeof(float);
}
Result openSource(AudioFormatManager& fm, const File& file, std::unique_ptr<AudioFormatReader>& reader) {
    if(file.existsAsFile())reader.reset(fm.createReaderFor(file));
    if(!reader)return Result::fail(trDrum("드럼 샘플을 읽을 수 없습니다. ")+file.getFileName());
    return validateDrumSample(*reader);
}
Result checkKitSize(int64_t used) {
    return used<=kitLimit?Result::ok():Result::fail(trDrum("한 드럼 키트의 PCM 합계는 512 MiB까지입니다."));
}

struct Source {
    AudioBuffer<float> audio;
    double rate=0;
    int64_t bytes() const {return (int64_t)audio.getNumSamples()*audio.getNumChannels()*sizeof(float);}
};
using SourcePtr=std::shared_ptr<const Source>;

// File versions are shared across pads, tracks, previews and offline renders.
// Weak references let the last graph release reclaim the PCM immediately.
// Neither this cache nor the reader is touched by processBlock.
class SampleCache {
    struct Entry {
        int64_t size=0;
        Time modified;
        std::weak_ptr<const Source> source;
    };
    std::mutex mutex;
    std::map<String,Entry> files;
public:
    Result load(AudioFormatManager& fm,const String& path,int64_t used,SourcePtr& dest) {
        const File file(path);
        const auto size=file.getSize();
        const auto modified=file.getLastModificationTime();
        std::lock_guard lock(mutex);
        if(auto it=files.find(path);it!=files.end()&&it->second.size==size&&it->second.modified==modified){
            if(auto s=it->second.source.lock()){
                if(auto limit=checkKitSize(used+s->bytes());limit.failed())return limit;
                dest=std::move(s);
                return Result::ok();
            }
        }
        std::unique_ptr<AudioFormatReader> reader;
        if(auto result=openSource(fm,file,reader);result.failed())return result;
        const auto bytes=bytesFor(*reader);
        if(auto limit=checkKitSize(used+bytes);limit.failed())return limit;
        // Bound even a project that uses different large audio files on
        // every track. A second full kit can be staged for a hot swap.
        int64_t live=0;
        for(auto it=files.begin();it!=files.end();){
            if(auto s=it->second.source.lock()){live+=s->bytes();++it;}
            else it=files.erase(it);
        }
        if(live+bytes>2*kitLimit)
            return Result::fail(trDrum("드럼 샘플 메모리 한도(1 GiB)를 초과합니다."));
        auto sample=std::make_shared<Source>();
        sample->rate=reader->sampleRate;
        sample->audio.setSize((int)reader->numChannels,(int)reader->lengthInSamples);
        if(!reader->read(&sample->audio,0,sample->audio.getNumSamples(),0,true,true))
            return Result::fail(trDrum("드럼 샘플 디코딩 실패 · ")+file.getFileName());
        for(int ch=0;ch<sample->audio.getNumChannels();++ch){
            const auto* data=sample->audio.getReadPointer(ch);
            for(int n=0;n<sample->audio.getNumSamples();++n)
                if(!std::isfinite(data[n])||std::abs(data[n])>256.f)
                    return Result::fail(trDrum("드럼 샘플의 신호 범위 오류 · ")+file.getFileName());
        }
        files[path]={size,modified,sample};
        dest=std::move(sample);
        return Result::ok();
    }
};

struct Sound {
    SourcePtr source;
    std::shared_ptr<const ResampleKernel> filter;
    int first=0, length=0, choke=0;
    double sourceRate=0, step=1;
    float gain=1, pan=0;
};
struct Bank {
    std::array<Sound,128> sounds{};
    double tail=0;
    void prepare(double rate) {
        std::map<double,std::shared_ptr<const ResampleKernel>> filters;
        for(auto& sound:sounds)if(sound.source){
            sound.step=sound.sourceRate/rate;
            sound.filter.reset();
            if(sound.sourceRate!=rate){
                auto& filter=filters[sound.sourceRate];
                if(!filter) filter=std::make_shared<ResampleKernel>(sound.sourceRate,rate);
                sound.filter=filter;
            }
        }
    }
    explicit Bank(const DrumPads& pads,String& error) {
        static SampleCache cache;
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::map<String,SourcePtr> loaded;
        int64_t used=0;
        auto remember=[&](int key,const Result& result) {
            if(error.isEmpty())error=pitchName(key)+" · "+result.getErrorMessage();
        };
        for(const auto& [key,pad]:pads){
            if(auto r=checkPad(key,pad);r.failed()){remember(key,r);continue;}
            auto [it,inserted]=loaded.try_emplace(pad.file);
            if(inserted){
                if(auto r=cache.load(fm,pad.file,used,it->second);r.failed()){remember(key,r);continue;}
                used+=it->second->bytes();
            }
            if(!it->second)continue;
            auto& sound=sounds[(size_t)key];
            sound.source=it->second;
            const int n=sound.source->audio.getNumSamples();
            sound.first=jlimit(0,n-1,roundToInt((double)pad.start*n));
            sound.length=jlimit(sound.first+1,n,roundToInt((double)pad.end*n))-sound.first;
            sound.sourceRate=sound.source->rate*std::exp2(pad.tune/12.);
            sound.gain=Decibels::decibelsToGain(pad.gainDb);
            sound.pan=pad.pan;
            sound.choke=pad.choke;
            tail=jmax(tail,sound.length/sound.sourceRate);
        }
    }
};

class DrumProcessor final : public AudioProcessor {
    struct Voice {
        int key=-1;
        double position=0;
        float velocity=0,pan=0;
        int remaining=0;
        uint64_t age=0;
    };
    std::array<Voice,128> voices{};
    std::unique_ptr<Bank> bank;
    uint64_t counter=0;
    int fade=48;
    void strike(int key,float velocity,float pan) noexcept {
        if(!isPositiveAndBelow(key,128))return;
        const auto& pad=bank->sounds[(size_t)key];
        if(!pad.source)return;
        auto* chosen=&voices.front();
        for(auto& v:voices){
            if(v.key<0){chosen=&v;continue;}
            if(pad.choke&&bank->sounds[(size_t)v.key].choke==pad.choke&&!v.remaining)
                v.remaining=fade;
            // Steal the oldest strike only when every voice is in use.
            if(chosen->key>=0 && v.age<chosen->age)chosen=&v;
        }
        *chosen={key,0,velocity,pan,0,++counter};
    }
    void render(AudioBuffer<float>& out,int first,int end) noexcept {
        if(end<=first)return;
        auto* left=out.getWritePointer(0);
        auto* right=out.getWritePointer(1);
        for(auto& v:voices)if(v.key>=0){
            const auto& pad=bank->sounds[(size_t)v.key];
            const auto& pcm=pad.source->audio;
            const auto* a=pcm.getReadPointer(0,pad.first);
            const auto* b=pcm.getReadPointer(pcm.getNumChannels()-1,pad.first);
            const float p=jlimit(-1.f,1.f,pad.pan+v.pan);
            const float gl=pad.gain*v.velocity*jmin(1.f,1.f-p);
            const float gr=pad.gain*v.velocity*jmin(1.f,1.f+p);
            // Scale the final de-click ramp for very short, trimmed hits.
            const double endFade=jmin(pad.length*.125,pad.step*fade);
            for(int i=first;i<end;++i){
                float envelope=(float)jmin(1.,(pad.length-v.position)/endFade);
                if(v.remaining)envelope*=v.remaining/(float)fade;
                auto read=[&](const float* data) {
                    return pad.filter?pad.filter->read(data,pad.length,v.position):data[(int)v.position];
                };
                const float l=read(a),r=a==b?l:read(b);
                left[i]+=l*gl*envelope;
                right[i]+=r*gr*envelope;
                v.position+=pad.step;
                if(v.position>=pad.length||(v.remaining&&--v.remaining==0)){v.key=-1;break;}
            }
        }
    }
public:
    DrumProcessor(const DrumPads& pads,String& error)
        : AudioProcessor(BusesProperties().withOutput("Output",AudioChannelSet::stereo(),true)),
          bank(std::make_unique<Bank>(pads,error)) {}
    void swapBank(DrumProcessor& other) noexcept {
        // No destruction or allocations inside the engine lock. Preserve
        // current tails for unchanged media across edits to other pads.
        for(auto& v:voices)if(v.key>=0){
            const auto& before=bank->sounds[(size_t)v.key];
            const auto& after=other.bank->sounds[(size_t)v.key];
            if(before.source!=after.source||before.first!=after.first||v.position>=after.length)v.key=-1;
        }
        bank.swap(other.bank);
    }
    void prepareToPlay(double rate,int) override {
        reset();
        fade=jmax(1,roundToInt(rate*.001));
        bank->prepare(rate);
    }
    void reset() override { for(auto& v:voices)v.key=-1;counter=0; }
    void releaseResources() override { reset(); }
    void processBlock(AudioBuffer<float>& out,MidiBuffer& midi) override {
        out.clear();
        if(out.getNumChannels()<2)return;
        notePan::Next pan;
        int cursor=0;
        for(const auto event:midi){
            // Ignore arbitrary SysEx payloads without materialising a
            // heap-allocated MidiMessage on the audio thread.
            if(event.numBytes>8)continue;
            const auto m=event.getMessage();
            if(pan.marker(m,event.samplePosition))continue;
            if(!m.isNoteOn()&&!m.isAllSoundOff())continue;
            const int position=jlimit(cursor,out.getNumSamples(),event.samplePosition);
            render(out,cursor,position);cursor=position;
            if(m.isAllSoundOff())reset();
            else strike(m.getNoteNumber(),m.getFloatVelocity(),pan.take(m.getNoteNumber(),event.samplePosition));
            // Note Off deliberately does not gate a one-shot.
        }
        render(out,cursor,out.getNumSamples());
    }
    const String getName() const override {return "Drum Sampler";}
    bool acceptsMidi() const override {return true;}
    bool producesMidi() const override {return false;}
    double getTailLengthSeconds() const override {return bank->tail;}
    bool hasEditor() const override {return false;}
    AudioProcessorEditor* createEditor() override {return nullptr;}
    int getNumPrograms() override {return 1;}
    int getCurrentProgram() override {return 0;}
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override {return {};}
    void changeProgramName(int,const String&) override {}
    void getStateInformation(MemoryBlock&) override {}
    void setStateInformation(const void*,int) override {}
};
} // namespace

Result validateDrumSample(const AudioFormatReader& r) {
    if(r.numChannels<1 || r.numChannels>2 || !(r.sampleRate>=8000 && r.sampleRate<=384000))
        return Result::fail(trDrum("8~384 kHz 모노 또는 스테레오 샘플을 선택하세요."));
    if(r.lengthInSamples<1 || r.lengthInSamples>padLimit/(r.numChannels*(int)sizeof(float)))
        return Result::fail(trDrum("패드 하나의 PCM 길이는 64 MiB까지입니다."));
    return Result::ok();
}
Result validateDrumKit(const DrumPads& pads) {
    AudioFormatManager fm;fm.registerBasicFormats();
    int64_t used=0;
    std::set<String> checked;
    for(const auto& [key,pad]:pads){
        if(auto r=checkPad(key,pad);r.failed())return r;
        if(!checked.emplace(pad.file).second)continue;
        std::unique_ptr<AudioFormatReader> reader;
        if(auto r=openSource(fm,File(pad.file),reader);r.failed())return r;
        used+=bytesFor(*reader);
        if(auto limit=checkKitSize(used);limit.failed())return limit;
    }
    return Result::ok();
}
std::unique_ptr<AudioProcessor> makeDrumSampler(const Track& track,String& error) {
    error.clear();
    return std::make_unique<DrumProcessor>(track.drumPads,error);
}
void swapDrumSamplerBank(AudioProcessor& live,AudioProcessor& prepared) noexcept {
    auto* a=dynamic_cast<DrumProcessor*>(&live);
    auto* b=dynamic_cast<DrumProcessor*>(&prepared);
    if(a&&b)a->swapBank(*b);
}

// Nonmusical stereo plateaus identify the exact source slice, channel,
// onset and end point. No sample-pack installation or output device needed.
bool verifyDrumSampler() {
    TemporaryFile input(".wav"),output(".wav");
    {
        WavAudioFormat wav;
        std::unique_ptr<OutputStream> stream=input.getFile().createOutputStream();
        auto writer=wav.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(48000)
                                                          .withNumChannels(2).withBitsPerSample(24));
        if(!writer)return false;
        AudioBuffer<float> signal(2,2048);
        for(int i=0;i<2048;++i){
            signal.setSample(0,i,i<512?.25f:.5f);
            signal.setSample(1,i,i<512?.125f:.375f);
        }
        if(!writer->writeFromAudioSampleBuffer(signal,0,signal.getNumSamples()))return false;
    }
    Project project;project.loop=false;project.protectOutput=false;project.panLaw=0;project.bpm=120;
    auto& t=project.tracks.emplace_back();t.instrument="drumsampler";t.space=0;t.gain=1;
    auto& a=t.drumPads[36];a.file=input.getFile().getFullPathName();a.pan=-1;
    auto& b=t.drumPads[38];b.file=a.file;b.pan=1;b.start=.25f;b.end=.50f;b.tune=12;
    auto& h=t.drumPads[42];h.file=a.file;h.choke=2;h.pan=-1;
    auto& h2=t.drumPads[46];h2.file=a.file;h2.choke=2;h2.pan=1;
    if(validateDrumKit(t.drumPads).failed())return false;
    String error;
    auto processor=makeDrumSampler(t,error);
    if(!processor||error.isNotEmpty())return false;
    processor->prepareToPlay(48000,512);
    AudioBuffer<float> audio(2,512);
    MidiBuffer midi;
    auto on=[&](int key,int frame,int velocity=127){
        midi.addEvent(MidiMessage::noteOn(1,key,(uint8)velocity),frame);
    };
    auto at=[&](int i,float l,float r){
        return std::abs(audio.getSample(0,i)-l)<.00005f&&std::abs(audio.getSample(1,i)-r)<.00005f;
    };
    on(36,5);on(38,5);midi.addEvent(MidiMessage::noteOff(1,36),6);on(36,30,64);
    processor->processBlock(audio,midi);
    if(!at(4,0,0)||!at(5,.25f,.375f)||!at(29,.25f,.375f)||
       !at(30,.25f*(1+64/127.f),.375f)||audio.getSample(1,260)<=0||audio.getSample(1,261)!=0)return false;
    midi.clear();processor->reset();
    on(42,1);on(46,11);midi.addEvent(MidiMessage::allSoundOff(1),64);
    processor->processBlock(audio,midi);
    if(!at(1,.25f,0)||!at(11,.25f,.125f)||!at(60,0,.125f)||!at(64,0,0))return false;
    midi.clear();
    notePan::append(midi,Note{0,1,36,1,1},5);on(36,5);
    processor->processBlock(audio,midi);
    if(!at(5,.25f,.125f))return false;
    processor->prepareToPlay(44100,512);
    midi.clear();on(36,0);
    processor->processBlock(audio,midi);
    if(!at(10,.25f,0)||!at(500,.5f,0))return false;

    // An unreadable slot does not invalidate its neighbours.
    auto broken=t;
    broken.drumPads[37].file=output.getFile().getFullPathName();
    if(validateDrumKit(broken.drumPads).wasOk())return false;
    auto partial=makeDrumSampler(broken,error);
    if(error.isEmpty()||!partial)return false;
    partial->prepareToPlay(48000,512);on(37,0);
    partial->processBlock(audio,midi);
    if(!at(20,.25f,0))return false;

    // Exercise actual host scheduling, previews, graph updates and WAV export.
    auto engine=std::make_unique<AudioEngine>();
    engine->offline=true;engine->prepare(48000,512);
    t.clips.emplace_back().notes.push_back({0,.01,36,1});
    if(engine->setProject(project,true).isNotEmpty())return false;
    auto* live=engine->processor(0);
    if(!live)return false;
    engine->seek(0);engine->setPlaying(true);engine->process(audio,0,512);
    if(!at(420,.25f,0))return false;
    b.gainDb=-6;
    if(engine->setProject(project).isNotEmpty()||live!=engine->processor(0))return false;
    engine->process(audio,0,512);
    if(!at(120,.5f,0))return false;
    engine->setPlaying(false);engine->preview(0,38,1);
    engine->process(audio,0,512);
    if(!at(100,0,.375f*Decibels::decibelsToGain(-6.f)))return false;
    b.gainDb=0;
    if(engine->setProject(project,true).isNotEmpty())return false;
    engine->preview(0,38,1);
    engine->process(audio,0,512);
    if(!at(100,0,.375f))return false;
    if(engine->exportWav(output.getFile(),.1).failed())return false;
    WavAudioFormat wave;
    std::unique_ptr<AudioFormatReader> read(wave.createReaderFor(output.getFile().createInputStream().release(),true));
    return read&&read->read(&audio,0,512,512,true,true)&&at(300,.5f,0);
}
} // namespace hw
