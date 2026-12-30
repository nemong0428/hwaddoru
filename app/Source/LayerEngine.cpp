#include "LayerEngine.h"
#include "Isolated22.h"
#include "NotePan.h"
#include "SampleLibrary.h"
#include "SoundFont.h"
#include "PluginProcessor.h"
#include "SetupScan.h"
#include "InstrumentLabel.h"

namespace hw {
using namespace juce;
namespace {
File vialFile(){return setup::bundledFolder().getChildFile("Vial.vst3");}
std::unique_ptr<AudioProcessor> createVoice(const InstrumentLayer& l, AudioEngine& engine,
                                          double sr,int block,bool offline,String& error)try{
    Track t;t.instrument=l.instrument;t.gmProgram=l.gmProgram;
    t.midiChannel=l.drums?10:0;t.samplePatch=l.samplePatch;t.sampleSwitch=l.sampleSwitch;
    std::unique_ptr<AudioProcessor> p;
    if(isSampleLibrary(l.instrument))p=makeSampleInstrument(t,error);
    else if(l.instrument=="gm")p=makeSoundFont(t,error);
    else if(l.instrument=="sana"){
        auto chip=std::make_unique<PluginProcessor>();
        *chip->chipOscParameters.Attack=.003f;*chip->chipOscParameters.Release=.04f;
        p=std::move(chip);
    }else if(l.instrument=="monginst"){
        p=isolate22::open(setup::monginst(),sr,block,error);
    }else if(l.instrument=="vial"){
        PluginDescription d;
        d.name="Vial";d.pluginFormatName="VST3";d.manufacturerName="Vial Audio";
        d.uniqueId=0x436dbb48;d.isInstrument=true;d.numOutputChannels=2;
        d.fileOrIdentifier=vialFile().getFullPathName();
        p=isolate22::open(d,sr,block,error);
    }
    if(!p)return {};
    p->enableAllBuses();p->setPlayHead(&engine);p->setRateAndBufferSizeDetails(sr,block);
    if(l.state.isNotEmpty()){
        MemoryBlock b;
        if(!b.fromBase64Encoding(l.state))return {};
        p->setStateInformation(b.getData(),(int)b.getSize());
    }
    p->setNonRealtime(offline);p->prepareToPlay(sr,block);
    if(p->getLatencySamples()!=0 || p->getTotalNumOutputChannels()!=2){
        p->releaseResources();error=String::fromUTF8("추가 Layer는 지연 없는 스테레오 음색만 지원합니다.");return {};
    }
    return p;
}catch(...){error=String::fromUTF8("Layer를 준비할 수 없습니다.");return {};}
bool soloing(const Track& t){
    return t.tone.main.solo||std::any_of(t.layers.begin(),t.layers.end(),[](const auto& l){return l.mix.solo;});
}
float gainFor(const Track& t,const LayerMix& m,int channel){
    if(m.mute||(!m.solo&&soloing(t)))return 0;
    const auto scale=t.tone.headroom?1.f/std::sqrt(1.f+(float)t.layers.size()):1.f;
    return scale*Decibels::decibelsToGain(m.db)*jmin(1.f,1.f+(channel==0?-m.pan:m.pan));
}
void setRamp(SmoothedValue<float>& v,float target,bool initial){
    if(initial)v.setCurrentAndTargetValue(target);
    else v.setTargetValue(target);
}
bool sampler(const InstrumentLayer& l){return isSampleLibrary(l.instrument)||l.instrument=="gm";}
}
int layerVelocity(const InstrumentLayer& l,int velocity) noexcept{
    if(velocity<l.velocityLow||velocity>l.velocityHigh||!l.validResponse())return 0;
    if(!l.velocityCurve&&!l.velocityFade)return velocity;
    const bool lower=l.velocityLow>1,upper=l.velocityHigh<127;
    const int width=l.velocityHigh-l.velocityLow;
    const int fade=jmin(l.velocityFade,lower&&upper?width/2:width);
    int edge=fade;
    if(lower)edge=jmin(edge,velocity-l.velocityLow);
    if(upper)edge=jmin(edge,l.velocityHigh-velocity);
    const float scale=(float)(edge+1)/(float)(fade+1);
    const double power=std::exp2(-l.velocityCurve*.01);
    return jlimit(1,127,roundToInt(scale*127.*std::pow(velocity/127.,power)));
}

bool LayerEngine::KeyGate::press(bool play,uint8 velocity,uint8* history) noexcept{
    // Beyond the queue capacity do not start additional voices. Keep the
    // count until the matching releases arrive so newer keys stay aligned.
    play=play&&held<accepted.size();
    if(held<accepted.size()){
        const auto i=(head+held)%accepted.size();
        accepted[i]=play;
        if(history)history[i]=velocity;
    }
    if(held<std::numeric_limits<unsigned>::max())++held;
    return play;
}
bool LayerEngine::KeyGate::release(int attack,uint8* history) noexcept{
    if(!held)return false;
    // FIFO for live inputs. For piano-roll overlaps, erase the entry with
    // the original attack, preserving the order of any other held notes.
    if(attack&&history&&held>1&&held<=accepted.size()){
        for(unsigned i=0;i<held;++i){
            const auto k=(head+i)%accepted.size();
            if(history[k]!=attack)continue;
            const bool result=accepted.test(k);
            for(;i>0;--i){
                const auto to=(head+i)%accepted.size(),from=(head+i-1)%accepted.size();
                history[to]=history[from];accepted[to]=accepted[from];
            }
            accepted[head]=false;
            head=(head+1)%accepted.size();
            --held;
            return result;
        }
    }
    const auto play=accepted.test(head);
    accepted[head]=false;
    head=(head+1)%accepted.size();
    --held;
    return play;
}
void LayerEngine::Response::prepare(double sr,const InstrumentLayer& l){
    rate=sr;
    ramp=jmax(1,roundToInt(rate*.008));
    buffer.resize((size_t)jmax(1,roundToInt(rate*.1)));
    for(auto& gate:gates)gate.held=gate.head=0;
    configure(l,true);
}
void LayerEngine::Response::configure(const InstrumentLayer& l,bool initial){
    for(int v=1;v<=127;++v)velocity[(size_t)v]=(uint8)layerVelocity(l,v);
    target=jlimit(0,(int)buffer.size(),roundToInt(rate*.001*jlimit(0,100,l.delayMs)));
    if(initial)clearDelay();
}
bool LayerEngine::Response::map(MidiMessage& m,int attack) noexcept{
    const int channel=m.getChannel();
    if(channel<1||channel>16)return true;
    const auto base=(size_t)(channel-1)*128;
    if(m.isNoteOnOrOff()){
        const auto pitch=(size_t)m.getNoteNumber();
        auto& key=gates[base+pitch];
        auto* history=channel==1?attacks[pitch].data():nullptr;
        if(m.isNoteOff())return key.release(attack,history);
        const auto raw=m.getVelocity();
        const auto mapped=velocity[raw&127];
        if(!key.press(mapped!=0,raw,history))return false;
        if(mapped!=raw)m.setVelocity(mapped/127.f);
    }else if(m.isAllNotesOff()||m.isAllSoundOff()){
        for(size_t i=base;i<base+128;++i)gates[i].held=gates[i].head=0;
    }
    return true;
}
void LayerEngine::Response::clearDelay() noexcept{
    cursor=valid=remaining=0;
    current=next=target;
}
void LayerEngine::Response::delay(AudioBuffer<float>& block) noexcept{
    if(!current&&!target&&!remaining)return;
    const int size=(int)buffer.size();
    auto* left=block.getWritePointer(0);
    auto* right=block.getWritePointer(1);
    for(int i=0;i<block.getNumSamples();++i){
        // Moving a tap directly would click. Crossfade fixed taps over 8 ms
        // and pick up the newest target when this transition completes.
        if(remaining==0&&target!=current){next=target;remaining=ramp;}
        const pdc::Stereo input{left[i],right[i]};
        auto read=[&](int lag){
            if(!lag)return input;
            if(lag>valid)return pdc::Stereo{};
            const int pos=cursor-lag;
            return buffer[(size_t)(pos<0?pos+size:pos)];
        };
        auto out=read(current);
        if(remaining){
            const auto b=read(next);
            const float x=(float)(ramp-remaining+1)/(float)ramp;
            out.left+=(b.left-out.left)*x;
            out.right+=(b.right-out.right)*x;
            if(--remaining==0)current=next;
        }
        left[i]=out.left;right[i]=out.right;
        if(!remaining&&!current&&!target){clearDelay();break;}
        buffer[(size_t)cursor]=input;
        if(++cursor==size)cursor=0;
        if(valid<size)++valid;
    }
}
bool layerPatch(const Track& t,InstrumentLayer& l){
    l={};l.instrument=t.instrument;
    if(isSampleLibrary(l.instrument)){
        l.samplePatch=t.samplePatch;l.sampleSwitch=t.sampleSwitch;
    }else if(l.instrument=="gm"&&t.pluginXml.isEmpty()){
        l.gmProgram=t.gmProgram;l.drums=t.midiChannel==10;
    }else if(l.instrument=="sana")l.state=t.pluginState;
    else if(l.instrument=="vst3"){
        auto xml=parseXML(t.pluginXml);PluginDescription d;
        if(!xml||!d.loadFromXml(*xml)||(!setup::bundledVial(d)&&!setup::bundledMonginst(d)))return false;
        l.instrument=setup::bundledMonginst(d)?"monginst":"vial";l.state=t.pluginState;
    }else return false;
    return true;
}
String layerName(const InstrumentLayer& l){
    if(isSampleLibrary(l.instrument)){
        auto n=samplePatchName(l.instrument,l.samplePatch);
        return n.isEmpty()||l.instrument=="salamander"?sampleLibraryName(l.instrument):n;
    }
    if(l.instrument=="monginst")return monginstSounds()[monginstSound(l.state)];
    if(l.instrument=="vial")return "Vial";
    if(l.instrument=="gm")return l.drums?String("GM Drums"):String(MidiMessage::getGMInstrumentName(l.gmProgram));
    return instrumentName(l.instrument);
}
LayerEngine::Voice::~Voice(){try{if(processor)processor->releaseResources();}catch(...){}}
bool LayerEngine::matches(const Track& t) const {
    if((!ready&&!missing28)||voices.size()!=t.layers.size())return false;
    for(size_t i=0;i<voices.size();++i)if(!voices[i].patch.sameVoice(t.layers[i]))return false;
    return true;
}
void LayerEngine::build(const Track& t,AudioEngine& engine,double sr,int block,StringArray& errors){
    sum.setSize(2,block);filtered.ensureSize(65536);
    for(const auto& layer:t.layers){
        if(voices.size()>=3){ready=false;break;}
        auto& voice=voices.emplace_back();
        voice.patch=layer;voice.midi.ensureSize(65536);voice.sound.setSize(2,block);
        voice.response->prepare(sr,layer);
        native|=sampler(layer);hasVial|=layer.instrument=="vial";
        if(isSampleLibrary(layer.instrument))
            for(auto [key,label]:sampleSwitchMap(layer.instrument,layer.samplePatch))
                if(isPositiveAndBelow(key,128))voice.switches.set((size_t)key);
        String error;
        voice.processor=createVoice(layer,engine,sr,block,engine.offline.load(),error);
        if(!voice.processor){
            ready=false;errors.add(t.name+" · "+layerName(layer)+" · "+(error.isEmpty()?String::fromUTF8("Layer 로드 실패"):error));
        }
    }
    if(!ready)missing28=engine.sources28();
    for(auto& pair:gains)for(auto& v:pair)v.reset(sr,.008);
    update(t,true);
}
void LayerEngine::prepare(double sr,int block,bool offline){
    sum.setSize(2,block);sync.clear();
    for(auto& v:voices)v.sound.setSize(2,block);
    for(auto& pair:gains)for(auto& v:pair)v.reset(sr,.008);
    for(auto& v:voices)if(auto* p=v.processor.get())try{
        v.response->prepare(sr,v.patch);
        p->releaseResources();p->setNonRealtime(offline);p->setRateAndBufferSizeDetails(sr,block);
        p->prepareToPlay(sr,block);
        if(p->getLatencySamples()!=0||p->getTotalNumOutputChannels()!=2){
            p->releaseResources();v.processor.reset();ready=false;
        }
    }catch(...){v.failed->store(true);ready=false;}
}
void LayerEngine::reset(){
    sync.clear();
    for(auto& v:voices)v.response->clearDelay();
}
void LayerEngine::update(const Track& t,bool initial){
    for(size_t i=0;i<voices.size()&&i<t.layers.size();++i){
        const auto& l=t.layers[i];
        auto& v=voices[i];
        auto& p=v.patch;
        if(l.velocityLow>1||l.velocityHigh<127)tagReleases=true;
        if(p.velocityLow!=l.velocityLow||p.velocityHigh!=l.velocityHigh||
           p.velocityFade!=l.velocityFade||p.velocityCurve!=l.velocityCurve||p.delayMs!=l.delayMs){
            p.copyResponse(l);
            v.response->configure(p,initial);
        }
        for(int ch=0;ch<2;++ch)setRamp(gains[i][ch],gainFor(t,l.mix,ch),initial);
    }
}
// True when the plug-in gets All Sound Off. Its next block may still hold the fade of the
// old sound, which must not count as a new one.
bool LayerEngine::sparing(MidiBuffer& midi,MidiBuffer& spare,bool keepTails,bool live,bool& sounded){
    bool cut=false,note=false;
    for(const auto e:midi){const auto m=e.getMessage();cut|=m.isAllSoundOff();note|=m.isNoteOn();}
    if(cut&&(keepTails||(live&&!sounded))){
        spare.clear();
        for(const auto e:midi)spare.addEvent(softCut(e.getMessage()),e.samplePosition);
        midi.swapWith(spare);cut=false;
    }else if(cut)sounded=false;
    sounded|=note;
    return cut;
}
void LayerEngine::begin(MidiBuffer& input,const std::bitset<128>& mainKeys,bool mainNative){
    for(size_t i=0;i<voices.size();++i){
        auto& v=voices[i];if(!v.processor)continue;
        const auto& patch=v.patch;
        const bool passPan=sampler(patch);
        v.midi.clear();notePan::Next pan;int attack=0;
        for(const auto event:input){
            auto m=event.getMessage();const int pos=event.samplePosition;
            if(pan.marker(m,pos))continue;
            if(tagReleases&&m.isSysEx()){attack=notePan::releaseTag(m);continue;}
            const int hint=attack;attack=0;
            if(m.isNoteOnOrOff()||m.isAftertouch()){
                const int key=m.getNoteNumber(),dest=key+patch.transpose;
                const float p=m.isNoteOn()?pan.take(key,pos):0;
                if(key<patch.low||key>patch.high||mainKeys[(size_t)key]||
                   !isPositiveAndBelow(dest,128)||v.switches[(size_t)dest])continue;
                if(!v.response->map(m,hint))continue;
                m.setNoteNumber(dest);
                if(passPan&&p!=0)notePan::append(v.midi,Note{0,1,dest,1,p},pos);
            }else if(m.isProgramChange()||m.isSysEx())continue;
            else if(m.isController())v.response->map(m);
            v.midi.addEvent(m,pos);
        }
        v.fading=patch.instrument=="vial"&&sparing(v.midi,filtered,keepTails,live,v.sounded);
    }
    if((native&&!mainNative)||tagReleases){
        filtered.clear();notePan::Next ignore;
        for(auto e:input){
            const auto m=e.getMessage();
            if(notePan::releaseTag(m)||(!mainNative&&ignore.marker(m,e.samplePosition)))continue;
            filtered.addEvent(e.data,e.numBytes,e.samplePosition);
        }
        input.swapWith(filtered);
    }
}
void LayerEngine::renderVoice(size_t index,int samples) noexcept{
    auto& v=voices[index];v.sounding=false;if(!v.processor)return;
    AudioBuffer<float> block(v.sound.getArrayOfWritePointers(),2,samples);
    block.clear();
    if(!guardedProcess(*v.processor,block,v.midi,*v.failed,v.meter25.get()))return;
    if(v.patch.instrument=="vial"&&!v.sounded&&!v.fading)v.sounded=audible(block,samples);
    v.response->delay(block);
    v.sounding=true;
}
void LayerEngine::finish(int samples,int latency,float* peaks){
    AudioBuffer<float> result(sum.getArrayOfWritePointers(),2,samples);
    result.clear();
    for(size_t i=0;i<voices.size();++i){
        auto& v=voices[i];if(!v.sounding)continue;
        const AudioBuffer<float> block(v.sound.getArrayOfWritePointers(),2,samples);
        for(int ch=0;ch<2;++ch){
            auto& gain=gains[i][ch];auto* d=result.getWritePointer(ch);auto* s=block.getReadPointer(ch);
            if(gain.isSmoothing()){
                float high=0;
                for(int k=0;k<samples;++k){
                    const float value=s[k]*gain.getNextValue();d[k]+=value;
                    if(peaks)high=jmax(high,std::abs(value));
                }
                if(peaks)peaks[i]=jmax(peaks[i],high);
            }else{
                const float value=gain.getCurrentValue();
                if(peaks&&value!=0)peaks[i]=jmax(peaks[i],value*block.getMagnitude(ch,0,samples));
                FloatVectorOperations::addWithMultiply(d,s,value,samples);
            }
        }
    }
    pdc::alignStereo(sync,result,latency);
}
void LayerEngine::addTo(AudioBuffer<float>& block){
    for(int ch=0;ch<2;++ch)block.addFrom(ch,0,sum,ch,0,block.getNumSamples());
}
void LayerStrip::update(const Track& t,double sr,bool initial){
    initial|=fresh;fresh=false;
    if(initial){
        for(auto& g:level)g.reset(sr,.008);
        high.reset(sr,.012);drive.reset(sr,.012);
        coefficient=1.f-(float)std::exp(-MathConstants<double>::twoPi*1900./sr);
        lp[0]=lp[1]=0;
    }
    for(int ch=0;ch<2;++ch)setRamp(level[ch],gainFor(t,t.tone.main,ch),initial);
    setRamp(high,Decibels::decibelsToGain(9.f*t.tone.brightness)-1.f,initial);
    setRamp(drive,t.tone.texture,initial);
}
void LayerStrip::apply(AudioBuffer<float>& block,LayerEngine* aux,float* peak){
    const auto n=block.getNumSamples();
    for(int ch=0;ch<2;++ch){
        auto& g=level[ch];
        if(g.isSmoothing()){
            auto* s=block.getWritePointer(ch);for(int i=0;i<n;++i)s[i]*=g.getNextValue();
        }else if(g.getCurrentValue()!=1.f)block.applyGain(ch,0,n,g.getCurrentValue());
    }
    if(peak)*peak=block.getMagnitude(0,n);
    if(aux)aux->addTo(block);
    if(!high.isSmoothing()&&!drive.isSmoothing()&&high.getCurrentValue()==0&&drive.getCurrentValue()==0){
        lp[0]=lp[1]=0;return;
    }
    auto* const* data=block.getArrayOfWritePointers();
    for(int i=0;i<n;++i){
        const float tilt=high.getNextValue(),colour=drive.getNextValue();
        for(int ch=0;ch<2;++ch){
            auto& x=data[ch][i];
            lp[ch]+=coefficient*(x-lp[ch]);x+=tilt*(x-lp[ch]);
            // Smooth soft saturation, level compensated at -18 dBFS.
            if(colour>0)x*= (1.f+colour)/(1.f+8.f*colour*std::abs(x));
        }
    }
}
// Calibrate a detached instance at one velocity. Nothing is played to the device.
// Use the strongest 50 ms RMS window to avoid boosting plucks with short tails.
int matchLayerLevels(Track& t,AudioEngine& engine){
    auto probe=[&](const InstrumentLayer& l,LayerMix& mix){
        constexpr int n=480;
        String error;auto p=createVoice(l,engine,48000,n,true,error);if(!p)return 0;
        int key=l.drums?36:60;
        if(isSampleLibrary(l.instrument))key=samplePreviewNote(l.instrument,l.samplePatch,l.sampleSwitch,96);
        if(key>=0)key=jlimit(l.low,l.high,key-l.transpose)+l.transpose;
        if(key<0||key>127||(isSampleLibrary(l.instrument)&&sampleSwitchMap(l.instrument,l.samplePatch).count(key))){p->releaseResources();return 0;}
        AudioBuffer<float> block(2,n);MidiBuffer midi;
        float peak=0;double best=0,energy=0;
        for(int i=0;i<60;++i){
            block.clear();midi.clear();
            if(i==0)midi.addEvent(MidiMessage::noteOn(1,key,(uint8)96),0);
            if(i==52)midi.addEvent(MidiMessage::noteOff(1,key),0);
            std::atomic<bool> failed{false};
            if(!guardedProcess(*p,block,midi,failed))return 0;
            peak=jmax(peak,block.getMagnitude(0,n));
            for(int ch=0;ch<2;++ch){const auto rms=block.getRMSLevel(ch,0,n);energy+=rms*rms;}
            if(i%5==4){best=jmax(best,energy/10);energy=0;}
        }
        p->releaseResources();
        if(!std::isfinite(peak)||!std::isfinite(best)||peak<1.e-6f||best<1.e-12)return 0;
        const auto adjust=jmin(-22.f-Decibels::gainToDecibels((float)std::sqrt(best)),
                              -8.f-Decibels::gainToDecibels(peak));
        mix.db=jlimit(-24.f,12.f,std::round(adjust*10)*.1f);return 1;
    };
    InstrumentLayer main;
    int matched=layerPatch(t,main)?probe(main,t.tone.main):0;
    for(auto& l:t.layers)matched+=probe(l,l.mix);
    return matched;
}
}
