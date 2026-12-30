#include "Processor.h"
#include <cmath>
#include <mutex>
#include <tuple>
#define TSF_STATIC
#define TSF_NO_STDIO
#define TSF_IMPLEMENTATION
#include "tiny.h"
#include "Data.h"
namespace mong {
using namespace juce;
String valueText(int i,float x,bool unit,int which){
    const auto& spec=controlsFor(which)[i];
    if (std::abs(x)<.0005f) x=0;
    if(i==Pan&&unit) return x==0 ? "C" : String(x<0?"L ":"R ")+String(roundToInt(std::abs(x)));
    String v(x,spec.step<1?1:0);
    if(spec.lo<0&&x>0)v="+"+v;
    return v+(unit?String(" ")+spec.unit:String());
}
static AudioProcessorValueTreeState::ParameterLayout parameters(){
    AudioProcessorValueTreeState::ParameterLayout layout;
    for(int which:{0,1})for(int i=0;i<Count;i++){
        auto& a=controlsFor(which)[i];NormalisableRange<float> r(a.lo,a.hi);
        r.setSkewForCentre(a.centre);
        auto attr=AudioParameterFloatAttributes().withLabel(a.unit)
            .withStringFromValueFunction([i,which](float x,int){return valueText(i,x,false,which);})
            .withValueFromStringFunction([](const String& s){return s.getFloatValue();});
        layout.add(std::make_unique<AudioParameterFloat>(ParameterID(a.id,1),a.name,r,a.def,attr));
    }
    layout.add(std::make_unique<AudioParameterChoice>(ParameterID("instrument",1),"Instrument",
               StringArray{instruments[0],instruments[1]},0));
    return layout;
}
Piano::Piano():AudioProcessor(BusesProperties().withOutput("Output",AudioChannelSet::stereo(),true)),
               state(*this,nullptr,"MonginstPiano",parameters()){
    selected=state.getRawParameterValue("instrument");
    for(int which:{0,1})for(int i=0;i<Count;i++)
        raw[which][i]=state.getRawParameterValue(controlsFor(which)[i].id);
}
void Piano::setInstrument(int which){
    if(!isPositiveAndBelow(which,2)||instrument()==which)return;
    auto* p=state.getParameter("instrument");
    p->beginChangeGesture();p->setValueNotifyingHost((float)which);p->endChangeGesture();
}
void Piano::loadPatch(int n){
    const int which=instrument();
    const auto& table=patchesFor(which);
    if(!isPositiveAndBelow(n,(int)table.size()))return;
    for(int i=0;i<Count;i++){
        auto* p=state.getParameter(controlsFor(which)[i].id);
        p->beginChangeGesture();p->setValueNotifyingHost(p->convertTo0to1(table[n].v[i]));p->endChangeGesture();
    }
}
int Piano::currentPatch() const{
    const int which=instrument();
    const auto& table=patchesFor(which);
    for(size_t n=0;n<table.size();n++){
        bool ok=true;
        for(int i=0;i<Count;i++)if(std::abs(val(i,which)-table[n].v[i])>.001f){ok=false;break;}
        if(ok)return (int)n;
    }
    return -1;
}
void Piano::getStateInformation(MemoryBlock& b){
    if(auto doc=state.copyState().createXml())copyXmlToBinary(*doc,b);
}
void Piano::setStateInformation(const void* ptr,int size){
    if(ptr==nullptr||size<=0||size>1024*1024)return;
    if(auto doc=getXmlFromBinary(ptr,size);doc&&doc->hasTagName(state.state.getType())){
        auto tree=ValueTree::fromXml(*doc);
        // A missing control takes its default: projects from before Nozomi Jazz have only the
        // first eleven, and a new track names nothing but its sound. replaceState would
        // otherwise keep whatever this instance played before.
        const auto complete=[&](const char* id,float usual){
            auto c=tree.getChildWithProperty("id",id);
            if(c.isValid())return c.hasProperty("value")&&std::isfinite(float(c.getProperty("value")));
            ValueTree item("PARAM");
            item.setProperty("id",id,nullptr);item.setProperty("value",usual,nullptr);
            tree.appendChild(item,nullptr);
            return true;
        };
        for(int which:{0,1})for(const auto& r:controlsFor(which))if(!complete(r.id,r.def))return;
        if(!complete("instrument",0))return;
        const float choice=tree.getChildWithProperty("id","instrument").getProperty("value");
        if(choice!=0.f&&choice!=1.f)return;
        state.replaceState(tree);
    }
}
// A single immutable copy of the PCM and preset table, private channels and voices per instance.
struct SharedSamples {
    std::mutex lock;
    tsf* source=pianoData.bytes ? tsf_load_memory(pianoData.bytes,pianoData.size) : nullptr;
    // The samples stay in the plug-in file, shared by every process. Read each page once now,
    // so that a first note does not wait for the disk on the audio thread.
    SharedSamples(){
        volatile unsigned char seen=0;
        if(source)for(int at=0;at<pianoData.size;at+=4096)seen=pianoData.bytes[at];
        ignoreUnused(seen);
    }
    ~SharedSamples(){tsf_close(source);}
};
struct Piano::Engine {
    SharedResourcePointer<SharedSamples> samples;
    tsf* font=nullptr;
    static constexpr int previewChannel=16, block=1024, maxVoices=384;
    std::array<float,block*2> temp{};
    float bass[2]{},top[2]{},bassCoef=0,topCoef=0;
    SmoothedValue<float> gains[5];
    float tuning=0,attack=0,vel=1,fast=0,slow=0;
    int preview=0,active=0;
    float overall=100;
    tsf_channel initial{};
    Engine(){
        std::lock_guard<std::mutex> g(samples->lock);
        if(samples->source)font=tsf_copy(samples->source);
    }
    ~Engine(){std::lock_guard<std::mutex> g(samples->lock);tsf_close(font);}
    bool prepare(Piano& p,double sr){
        if(!font||sr<8000||sr>768000||tsf_get_presetindex(font,0,0)!=0||tsf_get_presetindex(font,0,1)!=1)return false;
        const auto duration=[this](int key){
            const auto& jazz=font->presets[1];
            for(int i=0;i<jazz.regionNum;++i){
                const auto& r=jazz.regions[i];
                if(r.lokey<=key&&r.hikey>=key&&r.lovel<=90&&r.hivel>=90)return r.ampenv.release;
            }
            return 0.f;
        };
        p.c2Release=duration(36);p.c6Release=duration(84);
        tsf_set_output(font,TSF_STEREO_UNWEAVED,roundToInt(sr),0);
        if(!tsf_set_max_voices(font,maxVoices)||!tsf_channel_init(font,previewChannel))return false;
        for(int i=0;i<=previewChannel;++i)tsf_channel_set_presetindex(font,i,0);
        initial=font->channels->channels[0];
        bassCoef=float(1-std::exp(-2*MathConstants<double>::pi*255/sr));
        topCoef=float(1-std::exp(-2*MathConstants<double>::pi*3290/sr));
        for(auto& gain:gains)gain.reset(sr,.014);
        clear();sync(p,true);
        return true;
    }
    void clear(){
        for(int i=0;i<font->voiceNum;++i)font->voices[i].playingPreset=-1;
        for(int c=0;c<=previewChannel;++c)font->channels->channels[c]=initial;
        bass[0]=bass[1]=top[0]=top[1]=0;
        tuning=0;preview=0;active=0;
    }
    void sync(Piano& p,bool init=false){
        if(const int wanted=p.instrument();wanted!=active){
            active=wanted;
            for(int c=0;c<=previewChannel;++c){
                tsf_channel_sounds_off_all(font,c);
                tsf_channel_set_presetindex(font,c,active);
            }
            preview=0;
        }
        auto read=[&](int i){
            auto x=p.val(i,active);const auto& r=controlsFor(active)[i];
            return !std::isfinite(x)||std::abs(x-r.def)<.0008f?r.def:jlimit(r.lo,r.hi,x);
        };
        overall=read(Release);
        float scale=overall/100.f;
        auto duration=[&](int i){
            const float time=read(i);
            if(time==ranges[i].def&&scale==1.f)return 0.f; // exact SF2 timecents
            return jlimit(.0008f,2.35f,time*.001f*scale);
        };
        fast=active?read(HighRelease):duration(HighRelease);
        slow=active?read(LowRelease):duration(LowRelease);
        attack=read(Attack)*.001f;vel=read(Velocity)*.01f;
        float t=read(Tune)*.01f;
        if(t!=tuning){
            tuning=t;
            for(int c=0;c<=previewChannel;++c)tsf_channel_set_tuning(font,c,t);
        }
        for(int i=0;i<font->voiceNum;++i){
            auto& v=font->voices[i];
            if(v.playingPreset>=0 && v.ampenv.segment<TSF_SEGMENT_RELEASE)setRelease(v);
        }
        const auto pan=read(Pan)*.01f;
        const float level=Decibels::decibelsToGain(read(Output));
        const float g[]={Decibels::decibelsToGain(read(Body))-1,Decibels::decibelsToGain(read(Brightness))-1,
                         (read(Width)-100.f)*.005f,level*(1-std::max(0.f,pan)),level*(1+std::min(0.f,pan))};
        for(int i=0;i<5;i++)if(init)gains[i].setCurrentAndTargetValue(g[i]);else gains[i].setTargetValue(g[i]);
    }
    void setRelease(tsf_voice& v) const{
        auto base=v.region->ampenv.release;
        if(v.playingPreset==1){
            v.ampenv.parameters.release=jazzRelease(base,v.playingKey,overall,fast,slow);
            return;
        }
        float rel=base<.02f?fast:slow;
        v.ampenv.parameters.release=rel>0?rel:base;
    }
    void reserve(){
        int slots=0;tsf_voice* victim=nullptr;
        auto rank=[](const tsf_voice& v){
            int tier=v.ampenv.segment==TSF_SEGMENT_RELEASE?0:v.heldSustain?1:2;
            return std::tuple{tier,tier==2?1.f:v.ampenv.level,v.playIndex};
        };
        for(int i=0;i<font->voiceNum;i++){
            auto& v=font->voices[i];
            if(v.playingPreset<0){if(++slots==(active?2:4))return;}
            else if(!victim||rank(v)<rank(*victim))victim=&v;
        }
        if(!victim)return;
        auto id=victim->playIndex;
        for(int i=0;i<font->voiceNum;i++){
            auto& v=font->voices[i];
            if(v.playingPreset>=0&&v.playIndex==id)tsf_voice_kill(&v);
        }
        reserve();
    }
    void strike(int ch,int key,float velocity){
        if(key<21||key>108||velocity<=0)return;
        reserve();
        auto id=font->voicePlayIndex;
        float v=vel==1?velocity:jlimit(1.f/127,1.f,std::pow(velocity,vel));
        tsf_channel_note_on(font,ch,key,v);
        for(int i=0;i<font->voiceNum;++i){
            auto& voice=font->voices[i];
            if(voice.playingPreset<0||voice.playIndex!=id)continue;
            if(attack>0){
                auto eg=voice.region->ampenv;eg.attack=attack;
                tsf_voice_envelope_setup(&voice.ampenv,&eg,key,voice.ampenv.midiVelocity,TSF_TRUE,font->outSampleRate);
            }
            setRelease(voice);
        }
    }
    void handle(const MidiMessage& m){
        int ch=m.getChannel()-1;
        if(ch<0||ch>=16)return;
        if(m.isNoteOn())strike(ch,m.getNoteNumber(),m.getFloatVelocity());
        else if(m.isNoteOff())tsf_channel_note_off(font,ch,m.getNoteNumber());
        else if(m.isPitchWheel())tsf_channel_set_pitchwheel(font,ch,m.getPitchWheelValue());
        else if(m.isController()){
            int cc=m.getControllerNumber();
            tsf_channel_midi_control(font,ch,cc,m.getControllerValue());
            if(cc==121){
                tsf_channel_set_sustain(font,ch,0);
                tsf_channel_set_tuning(font,ch,tuning);
                tsf_channel_set_pitchwheel(font,ch,8192);
            }
        }
    }
    void render(AudioBuffer<float>& out,int pos,int num){
        while(num>0){
            int n=std::min(num,block);
            tsf_render_float(font,temp.data(),n,0);
            auto* l=out.getWritePointer(0,pos);auto* r=out.getWritePointer(1,pos);
            for(int i=0;i<n;++i){
                const float body=gains[0].getNextValue(),bright=gains[1].getNextValue(),w=gains[2].getNextValue();
                float x=temp[i],y=temp[n+i];
                bass[0]+=bassCoef*(x-bass[0]);bass[1]+=bassCoef*(y-bass[1]);
                top[0]+=topCoef*(x-top[0]);top[1]+=topCoef*(y-top[1]);
                x+=body*bass[0]+bright*(x-top[0]);y+=body*bass[1]+bright*(y-top[1]);
                const float extra=(x-y)*w;
                l[i]=(x+extra)*gains[3].getNextValue();r[i]=(y-extra)*gains[4].getNextValue();
            }
            num-=n;pos+=n;
        }
    }
};
Piano::~Piano()=default;
void Piano::prepareToPlay(double sr,int){
    ready=false;
    engine=std::make_unique<Engine>();
    ready=engine->prepare(*this,sr);
    reset();
}
void Piano::releaseResources(){ready=false;engine.reset();reset();}
void Piano::reset(){
    if(ready&&engine)engine->clear();
    audition=0;panic=false;voices=0;
    for(auto& x:lit)x=false;
    for(auto& x:meter)x=0;
}
void Piano::processBlock(AudioBuffer<float>& out,MidiBuffer& midi){
    ScopedNoDenormals guard;
    if(!ready||!engine||out.getNumChannels()!=2){out.clear();midi.clear();return;}
    auto& e=*engine;
    if(panic.exchange(false))reset();
    e.sync(*this);
    int key=audition.load();
    if(e.preview!=key){
        if(e.preview)tsf_channel_note_off(e.font,e.previewChannel,e.preview%128);
        if(key)e.strike(e.previewChannel,key%128,(key/128)/127.f);
        e.preview=key;
    }
    int pos=0;
    for(auto it:midi){
        if(it.numBytes<1||it.numBytes>3)continue;
        int t=jlimit(pos,out.getNumSamples(),it.samplePosition);
        e.render(out,pos,t-pos);pos=t;
        e.handle(it.getMessage());
    }
    e.render(out,pos,out.getNumSamples()-pos);
    midi.clear();
    std::array<bool,128> held{};
    unsigned n=0;
    for(int i=0;i<e.font->voiceNum;++i){
        const auto& v=e.font->voices[i];
        if(v.playingPreset>=0){
            if(v.ampenv.segment<TSF_SEGMENT_RELEASE)held[(size_t)v.playingKey]=true;
            n+=v.playingPreset==1?2:1;
        }
    }
    voices.store((n+3)/4,std::memory_order_relaxed);
    for(size_t i=21;i<=108;i++)lit[i].store(held[i],std::memory_order_relaxed);
    for(int i=0;i<2;i++){
        auto peak=out.getMagnitude(i,0,out.getNumSamples());
        float v=meter[i].load();
        while(peak>v&&!meter[i].compare_exchange_weak(v,peak)){}
    }
}
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new mong::Piano();}
