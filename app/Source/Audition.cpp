#include "SetupScan.h"
#include "Isolated22.h"
#include "Audio.h"
#include "Sound25.h"
#include "Fami.h"
#include "SampleLibrary.h"
#include "SoundFont.h"
#include "DrumSampler.h"
#include "PluginProcessor.h"

namespace hw {
using namespace juce;
void AudioEngine::stopAudition(){
    const ScopedLock lock(previewGuard);
    ++previewGeneration;
    samplePreviewActive=false;
    previewCursor=previewAudio.getNumSamples();
}
uint64 AudioEngine::requestSamplePreview(double& outputRate) {
    if (offline || isRecording() || midiRecording()) return 0;
    { const ScopedLock lock(guard); outputRate=sampleRate; }
    const ScopedLock lock(previewGuard);
    samplePreviewActive=false;
    previewCursor=previewAudio.getNumSamples();
    previewRepeat23=false;previewGain23=previewCurrent23=1;
    return ++previewGeneration;
}
bool AudioEngine::playSamplePreview(uint64 generation, AudioBuffer<float>& samples, double rate) {
    if (!generation || offline || isRecording() || midiRecording() ||
        samples.getNumChannels()!=2 || samples.getNumSamples()<=0) return false;
    { const ScopedLock lock(guard); if (rate!=sampleRate) return false; }
    const ScopedLock lock(previewGuard);
    if (generation!=previewGeneration) return false;
    std::swap(samples,previewAudio);
    samplePreviewActive=true;
    previewCurrent23=previewGain23;
    previewCursor=0;
    return true;
}
void AudioEngine::configureSamplePreview23(uint64 generation,bool repeat,float gain){
    const ScopedLock lock(previewGuard);
    if(!generation||generation!=previewGeneration||!std::isfinite(gain))return;
    previewRepeat23=repeat;
    previewGain23=jlimit(0.f,1.f,gain);
    if(!previewCursor)previewCurrent23=previewGain23;
}
int AudioEngine::samplePreviewPosition(uint64 generation) {
    const ScopedLock lock(previewGuard);
    return generation && generation==previewGeneration && samplePreviewActive &&
        previewCursor<previewAudio.getNumSamples() ? previewCursor : -1;
}
void AudioEngine::stopSamplePreview(uint64 generation) {
    const ScopedLock lock(previewGuard);
    if (generation && generation==previewGeneration) {
        ++previewGeneration;
        samplePreviewActive=false;
        previewCursor=previewAudio.getNumSamples();
    }
}
Result AudioEngine::audition(const Track& patch,int pitch)try{
    stopAudition();
    double sr;
    {const ScopedLock lock(guard);sr=sampleRate;}
    if(offline||isRecording()||midiRecording()||sr<8000||sr>768000)return Result::fail(String::fromUTF8("지금은 미리 들을 수 없습니다."));
    // The preview is a short isolated probe. The processor is never swapped
    // into a project track and no MIDI events enter playback or recording.
    String error;
    std::unique_ptr<AudioProcessor> instrument;
    constexpr int step=512;
    if(isSampleLibrary(patch.instrument))instrument=makeSampleInstrument(patch,error);
    else if(patch.instrument=="drumsampler"){
        if(patch.drumPads.empty())return Result::fail(String::fromUTF8("드럼 패드에 샘플을 먼저 추가하세요."));
        if(!patch.drumPads.contains(pitch))pitch=patch.drumPads.begin()->first;
        instrument=makeDrumSampler(patch,error);
    }
    else if(patch.instrument=="gm")instrument=makeSoundFont(patch,error);
    else if(patch.instrument=="sana"){
        auto p=std::make_unique<PluginProcessor>();
        *p->chipOscParameters.Attack=.003f;*p->chipOscParameters.Release=.04f;
        instrument=std::move(p);
    }else if(patch.instrument=="fami")instrument=createFamiInstrument(sr,step,formats,error);
    else if(patch.instrument=="vst3") {
        if(auto xml=parseXML(patch.pluginXml)){
            PluginDescription d;
            if(d.loadFromXml(*xml) && (setup::bundledVial(d)||setup::bundledMonginst(d))) {
                d.fileOrIdentifier=setup::bundledMonginst(d)?setup::monginst().fileOrIdentifier:setup::bundledFolder().getChildFile("Vial.vst3").getFullPathName();
                instrument=isolate22::open(d,sr,step,error);
            }
        }
    }
    if(!instrument)return Result::fail(error.isEmpty()?String::fromUTF8("이 음색을 열 수 없습니다."):error);
    instrument->enableAllBuses();instrument->setRateAndBufferSizeDetails(sr,step);
    if((patch.instrument=="vst3"||patch.instrument=="sana"||patch.instrument=="fami")&&patch.pluginState.isNotEmpty()){
        MemoryBlock state;
        if(!state.fromBase64Encoding(patch.pluginState))return Result::fail(String::fromUTF8("음색 상태를 읽을 수 없습니다."));
        if(patch.instrument=="fami")loadFamiPatch(*instrument,state);
        else instrument->setStateInformation(state.getData(),(int)state.getSize());
    }
    instrument->setNonRealtime(true);instrument->prepareToPlay(sr,step);
    AudioBuffer<float> part(jmax(2,instrument->getTotalNumOutputChannels()),step);
    AudioBuffer<float> data(2,roundToInt(1.15*sr));
    const int release=roundToInt(.52*sr),key=jlimit(0,127,pitch);
    MidiBuffer events;
    for(int i=0;i<data.getNumSamples();i+=step){
        part.clear();events.clear();
        if(!i)events.addEvent(MidiMessage::noteOn(1,key,sound25::velocity(96,patch.velocityCurve25)),0);
        if(i<=release&&release<i+step)events.addEvent(MidiMessage::noteOff(1,key),release-i);
        std::atomic<bool> failed{false};
        if(!guardedProcess(*instrument,part,events,failed))return Result::fail(String::fromUTF8("미리 듣기 처리 실패"));
        for(int ch=0;ch<2;ch++)data.copyFrom(ch,i,part,ch,0,jmin(step,data.getNumSamples()-i));
    }
    instrument->releaseResources();
    const float peak=data.getMagnitude(0,data.getNumSamples());
    if(!std::isfinite(peak)||peak<1.e-7f)return Result::fail(String::fromUTF8("미리 듣기 신호가 없습니다."));
    const auto gain=jmin(1.0f,.40f/peak);
    const int fade=roundToInt(.055*sr);
    data.applyGain(gain);data.applyGainRamp(data.getNumSamples()-fade,fade,1,0);
    const ScopedLock lock(previewGuard);std::swap(data,previewAudio);previewCursor=0;
    return Result::ok();
}catch(...){return Result::fail(String::fromUTF8("미리 듣기 플러그인 연결이 끊겼습니다."));}
void AudioEngine::mixAudition(AudioBuffer<float>& out){
    const ScopedTryLock lock(previewGuard);
    if(!lock.isLocked()||previewCursor>=previewAudio.getNumSamples()||offline)return;
    if(samplePreviewActive && (isRecording() || midiRecording())){
        previewCursor=previewAudio.getNumSamples();
        samplePreviewActive=false;
        return;
    }
    const int length=previewAudio.getNumSamples();
    int filled=0;
    const auto begin=samplePreviewActive?previewCurrent23:1.f;
    const auto end=samplePreviewActive?previewGain23:1.f;
    const float slope=(end-begin)/jmax(1,out.getNumSamples());
    while(filled<out.getNumSamples()&&previewCursor<length){
        const int n=jmin(out.getNumSamples()-filled,length-previewCursor);
        for(int ch=0;ch<jmin(2,out.getNumChannels());++ch){
            auto* output=out.getWritePointer(ch,filled);
            auto* source=previewAudio.getReadPointer(ch,previewCursor);
            for(int i=0;i<n;++i)output[i]=jlimit(-1.f,1.f,output[i]+source[i]*(begin+slope*(i+filled)));
        }
        filled+=n;previewCursor+=n;
        if(previewCursor==length&&samplePreviewActive&&previewRepeat23)previewCursor=0;
    }
    previewCurrent23=end;
}
}
