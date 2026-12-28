#include "LayerEngine.h"
#include "NotePan.h"
#include <cmath>

namespace hw {
bool verifyLayers13(){
    using namespace juce;
    Project p,readback;
    auto& t=p.tracks.emplace_back();
    t.instrument="sana";
    auto& l=t.layers.emplace_back();l.instrument="sana";
    const auto old=freezeSignature(p,t);
    for(int i=0;i<=127;++i)if(layerVelocity(l,i)!=i)return false;
    l.velocityCurve=100;if(layerVelocity(l,32)!=64)return false;
    l.velocityCurve=-100;if(layerVelocity(l,64)!=32)return false;
    l.velocityCurve=0;l.velocityLow=64;l.velocityFade=7;
    if(layerVelocity(l,63)!=0||layerVelocity(l,64)!=8||layerVelocity(l,71)!=71||layerVelocity(l,127)!=127)return false;
    l.velocityHigh=72;
    if(layerVelocity(l,68)!=68||layerVelocity(l,72)!=14||layerVelocity(l,73)!=0)return false;
    l.velocityHigh=64;
    if(layerVelocity(l,64)!=64)return false;
    l.velocityHigh=108;l.velocityCurve=38;l.delayMs=100;
    if(old==freezeSignature(p,t))return false;
    auto doc=JSON::parse(JSON::toString(encode(p)));
    if(decode(doc,readback).failed()||readback.tracks.front().layers!=t.layers||
       freezeSignature(p,t)!=freezeSignature(readback,readback.tracks.front()))return false;
    doc.getDynamicObject()->setProperty("version",12);
    if(decode(doc,readback).failed()||old!=freezeSignature(readback,readback.tracks.front()))return false;
    for(int i=0;i<7;++i){
        auto invalid=p;
        auto& layer=invalid.tracks.front().layers.front();
        switch(i){
            case 0:layer.velocityLow=0;break;
            case 1:layer.velocityHigh=128;break;
            case 2:layer.velocityHigh=63;break;
            case 3:layer.velocityFade=64;break;
            case 4:layer.velocityCurve=-101;break;
            case 5:layer.delayMs=101;break;
            case 6:layer.state="90000000.A";break;
        }
        if(decode(encode(invalid),readback).wasOk())return false;
    }
    // Pair repeated held notes independently, even across live edits. A
    // nested piano-roll key release is matched by the original attack.
    auto response=std::make_unique<LayerEngine::Response>();
    response->prepare(48000,l);
    auto admit=[&](int channel,int velocity){
        auto m=MidiMessage::noteOn(channel,60,(uint8)velocity);
        if(!response->map(m))return 0;
        return (int)m.getVelocity();
    };
    auto release=[&](int ch,int attack=0){
        auto m=MidiMessage::noteOff(ch,60,(uint8)50);
        return response->map(m,attack)&&m.getVelocity()==50;
    };
    if(!admit(1,91)||admit(1,31)||!admit(2,86)||release(1,31)||!release(2)||!release(1,91))return false;
    if(admit(1,31)||!admit(1,87)||release(1)||!release(1)||release(1))return false;
    if(!admit(1,68)||admit(1,111)||!admit(1,79)||!release(1,79)||!release(1,68)||release(1,111))return false;
    if(!admit(1,91)||admit(1,31))return false;
    l.velocityLow=1;l.velocityHigh=80;
    response->configure(l,false);
    if(!release(1)||release(1)||admit(1,91)||!admit(1,31))return false;
    auto off=MidiMessage::allNotesOff(1);
    if(!response->map(off)||release(1)||!admit(1,33)||!release(1))return false;
    for(int i=0;i<300;++i)if((admit(1,47)>0)!=(i<256))return false;
    for(int i=0;i<300;++i)if(release(1)!=(i<256))return false;
    if(!admit(1,37)||!release(1))return false;
    // Stereo impulses at maximum offset survive non-divisible block sizes.
    for(int rate:{44100,48000,96000}){
        response->prepare(rate,l);
        AudioBuffer<float> b(2,143);
        for(int pos=0;pos<rate/10+145;pos+=143){
            b.clear();
            if(pos==0){b.setSample(0,11,.5f);b.setSample(1,11,-.25f);}
            response->delay(b);
            for(int i=0;i<143;++i){
                const bool at=i+pos==rate/10+11;
                if(b.getSample(0,i)!=(at?.5f:0.f)||b.getSample(1,i)!=(at?-.25f:0.f))return false;
            }
        }
        b.clear();b.setSample(1,9,.25f);response->delay(b);response->clearDelay();
        for(int i=0;i<rate/10+143;i+=143){
            b.clear();response->delay(b);
            if(b.getMagnitude(0,143)!=0)return false;
        }
    }
    // Check the signal path with one isolated key in memory. Metadata and
    // filtered velocity must never reach or change the primary instrument.
    l.delayMs=0;l.velocityCurve=0;l.velocityFade=0;
    auto engine=std::make_unique<AudioEngine>();
    engine->offline=true;engine->prepare(48000,512);
    LayerEngine stack;StringArray errors;
    stack.build(t,*engine,48000,512,errors);
    if(!errors.isEmpty()||!stack.ready||!stack.tagReleases)return false;
    auto* proc=stack.voices.front().processor.get();
    MidiBuffer events;
    t.clips.emplace_back().notes.push_back({0,.25,60,92.f/127});
    schedule(t,0,512,.001,false,events,{},1,true,stack.tagReleases);
    if(events.getNumEvents()!=3)return false;
    stack.render(events,{},false,512,0);
    if(events.getNumEvents()!=2)return false;
    for(auto e:events){
        const auto m=e.getMessage();
        if(!m.isNoteOnOrOff()||m.getVelocity()!=(m.isNoteOn()?92:0))return false;
    }
    AudioBuffer<float> out(2,512);out.clear();stack.addTo(out);
    if(out.getMagnitude(0,512)>1.e-6f)return false;
    l.velocityHigh=127;l.delayMs=4;
    if(!stack.matches(t))return false;
    stack.update(t,false);stack.reset();
    if(stack.voices.front().processor.get()!=proc)return false;
    stack.render(events,{},false,512,0);
    out.clear();stack.addTo(out);
    if(out.getMagnitude(0,192)>=1.e-7f||out.getMagnitude(192,320)<=1.e-5f)return false;
    // In the UI only the selected track is metered. Emptying a peak must not
    // clear another row or leak offline rendering into the live display.
    l.delayMs=0;engine->offline=false;
    if(engine->setProject(p).isNotEmpty())return false;
    engine->monitorLayers(0);
    engine->preview(0,60,.8f);engine->process(out,0,512);
    if(engine->readLayerPeak(0)<=.0001f||engine->readLayerPeak(1)<=.0001f||
       engine->readLayerPeak(0)!=0||engine->readLayerPeak(2)!=0)return false;
    engine->monitorLayers(-1);
    engine->process(out,0,512);
    return engine->readLayerPeak(0)==0&&engine->readLayerPeak(1)==0;
}
bool verifyLayers10() {
    using namespace juce;
    Project project;
    project.bpm=120;
    project.loop=false;
    project.protectOutput=false;
    project.panLaw=0;
    auto& t=project.tracks.emplace_back();
    t.instrument="sana";
    t.gain=1;
    t.space=0;
    auto& clip=t.clips.emplace_back();
    clip.length=2;
    // One isolated test key, rendered in memory without opening an audio device.
    clip.notes.push_back({0,1,60,96.f/127.f});
    {
        auto withRef=project;
        auto& ref=withRef.tracks.emplace_back();ref.reference=true;ref.instrument="audio";
        ref.audioClips.emplace_back().duration=60;
        if(withRef.endBeat(false)!=project.endBeat()||withRef.endBeat()<=withRef.endBeat(false))return false;
    }
    const auto dryStamp=freezeSignature(project,t);
    t.tone.main.pan=-1;
    auto& voice=t.layers.emplace_back();
    voice.instrument="sana";voice.transpose=12;voice.low=48;voice.high=72;
    voice.mix.pan=1;
    const auto stamp=freezeSignature(project,t);
    if(dryStamp==stamp)return false;
    voice.mix.db=-6;
    if(stamp==freezeSignature(project,t))return false;
    voice.mix.db=0;
    t.tone.brightness=.5f;t.tone.texture=.25f;t.tone.length=.125f;
    if(stamp==freezeSignature(project,t))return false;
    Project restored;
    auto json=encode(project);
    if((int)json["version"]!=14||decode(JSON::parse(JSON::toString(json)),restored).failed() ||
       restored.tracks.size()!=1||restored.tracks[0].layers!=t.layers||restored.tracks[0].tone!=t.tone ||
       freezeSignature(restored,restored.tracks[0])!=freezeSignature(project,t))return false;

    // Older projects never enable a layer or a tone macro implicitly.
    json.getDynamicObject()->setProperty("version",9);
    if(decode(json,restored).failed()||!restored.tracks.front().layers.empty()||
       restored.tracks.front().tone!=LayerTone{})return false;
    auto invalid=project;
    invalid.tracks.front().layers.front().instrument="vst3";
    if(decode(encode(invalid),restored).wasOk())return false;
    invalid=project;
    invalid.tracks.front().layers.front().low=90;
    if(decode(encode(invalid),restored).wasOk())return false;
    invalid=project;
    invalid.tracks.front().layers.resize(4,voice);
    if(decode(encode(invalid),restored).wasOk())return false;
    t.tone.brightness=t.tone.texture=0;t.tone.length=1;
    if(freezeSignature(project,t)!=stamp)return false;

    auto engine=std::make_unique<AudioEngine>();
    engine->offline=true;
    engine->prepare(48000,512);
    if(engine->setProject(project,true).isNotEmpty()||engine->runtimeError().isNotEmpty())return false;
    auto* main=engine->processor(0);
    if(!main||!engine->layerReady(0))return false;
    auto& track=t;
    AudioBuffer<float> out(2,4096),baseline(2,4096);
    auto render=[&](){
        engine->process(out,0,out.getNumSamples());
        for(int ch=0;ch<2;++ch)for(int i=0;i<out.getNumSamples();++i)
            if(!std::isfinite(out.getSample(ch,i)))return false;
        return true;
    };
    auto audible=[&](int ch){return out.getRMSLevel(ch,1024,3072)>1.e-5f;};
    auto silent=[&](int ch){return out.getMagnitude(ch,1024,3072)<1.e-7f;};
    engine->seek(0);engine->setPlaying(true);
    if(!render()||!audible(0)||!audible(1))return false;
    baseline.makeCopyOf(out);
    // A mix-only update must not rebuild a processor or retrigger a held key.
    voice.mix.mute=true;
    engine->updateMixer(project);
    if(engine->processor(0)!=main||!render()||!audible(0)||!silent(1))return false;
    voice.mix.mute=false;voice.mix.solo=true;
    engine->updateMixer(project);
    if(!render()||!silent(0)||!audible(1))return false;
    voice.mix.solo=false;track.tone.main.mute=true;voice.mix.pan=-1;
    engine->updateMixer(project);
    if(!render()||!audible(0)||!silent(1))return false;
    engine->setPlaying(false);
    voice.mix.pan=1;t.tone.main.mute=false;
    if(engine->setProject(project).isNotEmpty()||engine->processor(0)!=main)return false;

    // Fresh offline instances must give the same first block. Process just
    // one key in each run and never send any samples to the device.
    auto firstBlock=[&](const Project& fixture) {
        auto detached=std::make_unique<AudioEngine>();
        detached->offline=true;
        detached->prepare(48000,512);
        if(detached->setProject(fixture,true).isNotEmpty())return false;
        detached->seek(0);detached->setPlaying(true);
        detached->process(out,0,out.getNumSamples());
        return true;
    };
    auto error=[&](){
        float difference=0;
        for(int ch=0;ch<2;++ch)for(int i=0;i<out.getNumSamples();++i){
            auto sample=out.getSample(ch,i);
            if(!std::isfinite(sample))return 1.e6f;
            difference=jmax(difference,std::abs(sample-baseline.getSample(ch,i)));
        }
        return difference;
    };
    if(!firstBlock(project)||error()>1.e-5f)return false;
    t.tone.texture=.7f;t.tone.brightness=.65f;
    if(!firstBlock(project)||error()<1.e-5f||error()>1.e5f)return false;
    t.tone.texture=t.tone.brightness=0;
    voice.low=61;
    if(!firstBlock(project)||!audible(0)||!silent(1))return false;
    voice.low=48;

    LayerEngine stack;
    StringArray failures;
    stack.build(t,*engine,48000,512,failures);
    if(!failures.isEmpty()||!stack.ready||!stack.matches(t))return false;
    voice.mix.db=-48;t.tone.main.db=-48;
    if(!stack.matches(t))return false;
    voice.transpose=0;
    if(stack.matches(t))return false;
    if(matchLayerLevels(t,*engine)!=2)return false;
    for(float db:{t.tone.main.db,voice.mix.db})if(!std::isfinite(db)||db < -24.01f||db>12.f)return false;
    return std::abs(t.tone.main.db-voice.mix.db)<.101f&&t.clips.front().notes.size()==1;
}
}
