#include "ProjectFile27.h"
#include "FxGestures.h"
#include "Isolated22.h"
#include "NativePool22.h"
#include "LayerEngine.h"
#include "SetupScan.h"
#include "FxAutomation.h"
#include "BusRouting.h"
#include "AudioEdits.h"
#include "AudioSettings28.h"
#include "Audio.h"
#include "DrumOutputs.h"
#include "Groove11.h"
#include "Sound25.h"
#include "NotePan.h"
#include "Mpe22.h"
#include "TempoWindow27.h"
#include "Latency.h"
#include "Cues12.h"
#include "InsertRouting23.h"
#include "Dynamics.h"
#include "TempoDelay.h"
#include "Space14.h"
#include "Stereo14.h"
#include "ColourFx14.h"
#include "BusProcessor.h"
#include <bit>
#include "SoundFont.h"
#include "DrumSampler.h"
#include "SampleLibrary.h"
#include "PluginProcessor.h"
#include "Fami.h"
#include "Resample.h"
#include "AudioStream19.h"
#include "RenderWorker.h"
#include "InsertEdit23.h"
#include "SongSections.h"
#include "MixState18.h"
#include "StemPick12.h"
#include <set>
namespace hw {
using namespace juce;
namespace {
// Track only transient expression actually sent by an independent lane.
// Retiring a lane must never issue Reset All Controllers or replay program,
// bank, RPN, mode or other instrument-specific commands.
struct RoutedExpression {
    using Flags=std::bitset<259>;
    Flags owned;
    static int neutral(int key){return key==128?8192:0;}
    static bool transient(int key){
        return key==1||key==2||key==4||(key>=64&&key<=69)||key==128||key==129||key>=131;
    }
    void sent(int key,int value,bool routed){
        if(isPositiveAndBelow(key,259)&&transient(key))
            owned[(size_t)key]=routed&&value!=neutral(key);
    }
    void release(MidiBuffer& midi,const Flags& retired)const{
        if(retired.none())return;
        for(int key=0;key<259;++key)if(retired[(size_t)key])
            midi.addEvent(controlMessage({0,key,neutral(key)}),0);
    }
};
struct CurvePoint{double beat;int value;bool linear;double slope=0;};
using Curves=std::map<int,std::vector<CurvePoint>>;
float curveAt(const Curves& curves,int key,double at,float fallback){
    auto lane=curves.find(key);if(lane==curves.end())return fallback;
    const auto& points=lane->second;auto next=std::upper_bound(points.begin(),points.end(),at,[](double b,const CurvePoint& e){return b<e.beat;});
    if(next==points.begin())return fallback;const auto& last=*std::prev(next);
    return (float)(last.value+last.slope*(at-last.beat));
}
Curves buildCurves(const Track& t){
    Curves curves;for(const auto& c:t.clips)for(int key:c.linearLanes)curves[key];
    for(const auto& c:t.clips){
        // Compute slopes only between points owned by the same part. A later
        // control-track step must not bend a previous ramp or be reverted by
        // an artificial "end of part" message after the overlay has taken over.
        std::map<int,size_t> previous;
        for(auto e:c.controls)if(curves.count(e.controller)){
            auto& points=curves[e.controller];
            const double beat=c.start+e.beat;
            if(auto it=previous.find(e.controller);it!=previous.end()){
                auto& prior=points[it->second];
                if(prior.linear&&beat>prior.beat)prior.slope=(e.value-prior.value)/(beat-prior.beat);
            }
            previous[e.controller]=points.size();
            points.push_back({beat,e.value,c.linearLanes.count(e.controller)>0});
        }
    }
    for(auto& lane:curves)std::stable_sort(lane.second.begin(),lane.second.end(),[](auto a,auto b){return a.beat<b.beat;});
    return curves;
}
template<typename Callback>
void mixRanges(const std::vector<MidiMixPoint>& points,double beat,int samples,double bps,Callback apply){
    auto next=std::upper_bound(points.begin(),points.end(),beat,[](double b,const MidiMixPoint& p){return b<p.beat;});
    MidiMixPoint state;if(next!=points.begin())state=*std::prev(next);
    int first=0;
    while(bps>0 && next!=points.end()){
        const double distance=(next->beat-beat)/bps;
        if(distance>=samples)break;
        const int end=juce::jlimit(first,samples,(int)std::ceil(distance-1.e-8));
        if(end>first)apply(first,end-first,state);first=end;state=*next++;
    }
    if(first<samples)apply(first,samples-first,state);
}
}
struct FxLaneRuntime {
    int target=0,parameter=-1;
    bool driven=false;
    void apply(const Track& t,AudioProcessor& p,double beat,bool enabled){
        if(!isPositiveAndBelow(parameter,p.getParameters().size()))return;
        const float value=enabled?automation::at(t,target,beat,-1.f):-1.f;
        if(value<0&&!driven)return;
        auto* knob=p.getParameters()[parameter];
        const float v=value<0?automation::baseline(t,target):value;
        if(std::abs(knob->getValue()-v)>1.e-6f)knob->setValue(v);
        driven=value>=0;
    }
};
using FxLaneTable=std::array<std::vector<FxLaneRuntime>,limits21::inserts>;
static FxLaneTable resolveLanes(const Track& t,const std::vector<RackEntry>& rack,StringArray& errors){
        FxLaneTable result;
        // Resolve host parameter IDs once, outside the realtime callback.
        for(size_t n=0;n<t.fxBindings.size();++n){
            const int target=automation::count+(int)n;
            const int slot=automation::slotOf(t,target);
            if(!isPositiveAndBelow(slot,(int)rack.size())||slot>=limits21::inserts||!rack[slot].healthy())continue;
            const int index=automation::resolve(t.fxBindings[n],*rack[slot].plugin);
            if(index>=0)result[slot].push_back({target,index,false});
            else errors.add(t.name+" · FX "+String(slot+1)+" · "+t.fxBindings[n].name+String::fromUTF8(" 연결 해제됨"));
        }
        return result;
}
static void transferLanes(FxLaneTable& before,FxLaneTable& after,const std::vector<RackEntry>& oldRack,
                          const std::vector<RackEntry>& newRack,const Track& old){
    for(size_t k=0;k<oldRack.size()&&k<before.size();++k)
        for(size_t j=0;j<newRack.size()&&j<after.size();++j)
        if(oldRack[k].healthy()&&oldRack[k].plugin==newRack[j].plugin)
            for(auto& lane:before[k]){
                const auto it=std::find_if(after[j].begin(),after[j].end(),[&](auto& l){return l.parameter==lane.parameter;});
                if(it!=after[j].end())it->driven=lane.driven;
                else if(lane.driven)lane.apply(old,*oldRack[k].plugin,0,false);
            }
}
// Absolute seconds are resolved once on the graph-building thread. Prefix
// maxima and suffix minima prune disjoint clips without sorting the voices.
// Keep original summation order even with arbitrary overlaps and long fades.
struct MediaWindow27 {
    std::vector<double> start,latestEnd,earliestStart;
    void build(const Project& p,const std::vector<AudioClip>& clips){
        start.resize(clips.size());
        for(size_t i=0;i<clips.size();++i)start[i]=p.secondsAt(clips[i].start);
        if(clips.size()<16){latestEnd.clear();earliestStart.clear();return;}
        latestEnd.resize(clips.size());earliestStart.resize(clips.size());
        double hi=-std::numeric_limits<double>::infinity(),lo=-hi;
        for(size_t i=0;i<clips.size();++i){
            if(!clips[i].muted)hi=jmax(hi,start[i]+clips[i].duration);
            latestEnd[i]=hi;
            const size_t k=clips.size()-1-i;
            if(!clips[k].muted)lo=jmin(lo,start[k]);
            earliestStart[k]=lo;
        }
    }
    std::pair<size_t,size_t> range(double now,double span)const noexcept{
        if(latestEnd.empty())return {0,start.size()};
        const auto first=std::lower_bound(latestEnd.begin(),latestEnd.end(),now-1.e-9);
        const auto end=std::upper_bound(earliestStart.begin(),earliestStart.end(),now+span+1.e-9);
        return {(size_t)(first-latestEnd.begin()),(size_t)(end-earliestStart.begin())};
    }
};
struct AudioEngine::Runtime {
    PluginLoad25 meter25;
    String id,kind,xml,state,samplePatch,defaults;
    String drumError;
    std::atomic<bool> failed{false};
    int sampleSwitch = -1, gmPreset=-1;
    int64 missing28=0;
    std::bitset<128> switchKeys;
    std::unique_ptr<AudioProcessor> proc;
    std::unique_ptr<LayerEngine> stack;
    LayerStrip strip;
    bool layeredPan()const{return nativePan||(stack&&stack->native);}
    AudioBuffer<float> scratch, tap,detector23,part23;
    bool workerSafe23=true;
    // Immutable pre-FX taps let A key B and B key A without feedback.
    // Samples from earlier blocks remain readable until every detector has run.
    pdc::Delay<pdc::Stereo> tapHistory, inputDelay;
    // Source indices are resolved outside the callback. Unused slots are -1.
    std::array<int,8> keys{-1,-1,-1,-1,-1,-1,-1,-1};
    int outputSource=-1;
    bool routedSource=false,neededOutput=false;
    bool startsNow=false,usesKey=false,nativePan=false;
    // A kit and its mixer channels. The rows of the channels are contiguous, after all
    // the real tracks. kitLatency is what the slowest channel adds before the kit sum,
    // or, in a channel, the latency of its own inserts.
    int kitParent=-1,kitFirst=0,kitCount=0,kitLatency=0;
    bool innerSolo=false;
    int bus=-1; // The strip of a bus. Its latencies: source is the sum, input the FX, total the end.
    std::unique_ptr<pdc::Glide> entry; // Brings the tracks of a bus in line with the buses that feed it.
    std::unique_ptr<pdc::Delay<pdc::Stereo>> kitDelay;
    void captureTap(int count){
        for(int ch=0;ch<2;++ch)tap.copyFrom(ch,0,scratch,ch,0,count);
    }
    void readTap(AudioBuffer<float>& key,int lag,float gain)const noexcept{
        const int n=key.getNumSamples(), prefix=jmin(lag,n);
        for(int j=0;j<prefix;++j){
            auto point=tapHistory.previous(lag-j);
            key.setSample(0,j,gain*point.left);
            key.setSample(1,j,gain*point.right);
        }
        if(prefix<n)for(int ch=0;ch<2;++ch)
            key.copyFrom(ch,prefix,tap.getReadPointer(ch),n-prefix,gain);
    }
    void retainTap(int count) noexcept{
        const auto* l=tap.getReadPointer(0);const auto* r=tap.getReadPointer(1);
        for(int j=0;j<count;++j)tapHistory.push({l[j],r[j]},pdc::limit);
    }
    MidiBuffer midi,pending,released;
    RoutedExpression expression;
    TrackSpace reverb;
    IIRFilter eq[2][3];
    ParametricEq parametric;
    Dynamics dynamics;
    bool wasBypassed = false;
    hw::delay::StereoDelay echoes;
    hw::ColourFx colour;
    hw::StereoStage stereo;
    float lastLow=999,lastMid=999,lastHigh=999;
    std::vector<std::shared_ptr<const AudioAsset>> audioAssets;
    MediaWindow27 mediaWindow;
    void clearEq() noexcept {for(auto& pair:eq)for(auto& filter:pair)filter.reset();}
    std::vector<MidiMixPoint> mix;
    std::vector<std::shared_ptr<ResampleKernel>> filters;
    int voiceDemand=0;bool gatePedal=false;
    Track playbackTrack,heldTrack;
    NoteIndex21 noteIndex;
    bool inPool=false;int stackFaults=0;
    std::vector<AudioClip> mediaClips;
    std::vector<RackEntry> rack;
    FxLaneTable fxLanes;
    pdc::TrackTiming timing;
    Curves curves;
    std::map<int,std::vector<MidiControl>> automation;
    std::bitset<hw::automation::count> lanes;
    bool reconcile=false;
    std::array<int,128> active{};
    bool vial=false,rings=false; // rings: tails go on over the loop wrap in this block.
    bool sounded=true; // Vial got a note or made a sound since its last All Sound Off.
    bool fading=false; // It gets All Sound Off in this block.
    int members22=0,previousZone22=0;
    SmoothedValue<float> volumeRamp,panRamp;
    std::unique_ptr<RenderWorker> worker;bool submitted=false,missed=false;int quietFrames=0;
    ~Runtime(){worker.reset();try{if(proc)proc->releaseResources();}catch(...){}}
    void configure(const Track& t,double sr) {
        colour.prepare(sr);stereo.prepare(sr);
        if(t.fxBypass!=wasBypassed){colour.reset();stereo.reset();clearEq();}
        strip.update(t,sr,false);
        if(stack)stack->update(t,false);
        if (t.fxBypass && !wasBypassed) { dynamics.reset(); parametric.reset(); }
        wasBypassed = t.fxBypass;
        lanes.reset();
        for(const auto& c:t.automationClips)
            if(!c.muted&&!c.points.empty()&&isPositiveAndBelow(c.target,(int)hw::automation::count))
                lanes[(size_t)c.target]=true;
        if(isPositiveAndBelow(t.touchTarget,(int)hw::automation::count))lanes[(size_t)t.touchTarget]=true;
        reverb.configure(t.reverb,t.space,lanes[hw::automation::reverb]);
        if(lastLow!=t.eqLow||lastMid!=t.eqMid||lastHigh!=t.eqHigh){
            for(int ch=0;ch<2;++ch){eq[ch][0].setCoefficients(IIRCoefficients::makeLowShelf(sr,200,.707,Decibels::decibelsToGain(t.eqLow)));eq[ch][1].setCoefficients(IIRCoefficients::makePeakFilter(sr,1200,.8,Decibels::decibelsToGain(t.eqMid)));eq[ch][2].setCoefficients(IIRCoefficients::makeHighShelf(sr,jmin(6000.,sr*.4),.707,Decibels::decibelsToGain(t.eqHigh)));}
            if(t.eqLow==0&&t.eqMid==0&&t.eqHigh==0)
                for(auto& pair:eq)for(auto& filter:pair)filter.reset();
            lastLow=t.eqLow;lastMid=t.eqMid;lastHigh=t.eqHigh;
        }
        echoes.configure(t,sr,lanes[hw::automation::delayMix]);
    }

    int previewPitch=-1, previewRemaining=0;
    bool wasAudible=true;
};
struct AudioEngine::Alignment {
    NativePool22 samplePool;
    // The table depends solely on source and device rates. Keep one shared
    // filter per pair while in use, across graph edits and device restarts.
    std::map<double,std::shared_ptr<ResampleKernel>> kernels;
    double kernelRate=0;
    void beginKernels(double rate){
        if(rate!=kernelRate){kernels.clear();kernelRate=rate;}
    }
    std::shared_ptr<ResampleKernel> kernel(double source){
        if(source==kernelRate)return {};
        auto& filter=kernels[source];
        if(!filter)filter=std::make_shared<ResampleKernel>(source,kernelRate);
        return filter;
    }
    void trimKernels(){
        std::erase_if(kernels,[](const auto& entry){return entry.second.use_count()==1;});
    }
    pdc::Rack master;
    FxLaneTable lanes;
    bool masterFader=false;
    // Both sides first share track alignment. B skips Master inserts, so delay
    // that summed path separately by their additional reported latency.
    pdc::Delay<pdc::Stereo> referenceDelay;
    std::array<BusProcessor,limits21::buses> buses;
    pdc::Delay<float,2*pdc::limit> click;
    AudioBuffer<float> media;
    // One shared sample-to-beat history drives every latency-compensated
    // destination, including across tempo changes, loop wraps and FX tails.
    pdc::Delay<double,2*pdc::limit> beatHistory;
    int masterDelay=0,masterFlush=0;
    // Strips of the buses. Without any, a bus is the plain sum it has always been.
    std::array<int,limits21::buses> busRow{};
    bool strips=false;
    int trackEnd=0; // Where the tracks are aligned. Buses with latency end later.
    pdc::Glide directDelay,reverbDelay;
    BusRouting route(const Project& p) const noexcept {
        return BusRouting(p,[&](int k)->const Track*{
            const int row=strips?busRow[(size_t)k]:-1;
            return row<0?nullptr:&p.tracks[(size_t)row];
        });
    }
    bool changeDuringRender=false;
};
AudioEngine::AudioEngine() : alignment(std::make_unique<Alignment>()),cues12(std::make_unique<Cues12>()) { addDefaultFormatsToManager(formats); }
int AudioEngine::sidechainChannels(int i,int slot) const{
    const ScopedLock lock(guard);
    if(!isPositiveAndBelow(i,(int)runtimes.size()))return 0;
    const auto& rack=runtimes[(size_t)i]->rack;
    if(!isPositiveAndBelow(slot,(int)rack.size()))return 0;
    if(!rack[slot].plugin&&project.tracks[i].inserts[slot].sidechain)return -1;
    return rack[slot].sidechainChannels;
}
bool AudioEngine::sidechainSupported(int i,int slot) const{
    const ScopedLock lock(guard);
    if(!isPositiveAndBelow(i,(int)runtimes.size()))return false;
    const auto& rack=runtimes[(size_t)i]->rack;
    return isPositiveAndBelow(slot,(int)rack.size())&&rack[slot].sidechainSupported;
}
int AudioEngine::outputPairs22(int index)const{
    const ScopedLock lock(configurationGuard);
    if(!isPositiveAndBelow(index,(int)runtimes.size()))return 0;
    const auto& r=*runtimes[index];
    return r.kind=="vst3"&&r.proc&&!r.failed?jmin(16,r.scratch.getNumChannels()/2):0;
}
void AudioEngine::setStemOutput(int index){
    const ScopedLock lock(guard);
    stemOutput=jlimit(-1,BusRouting::tapStem+limits21::buses-1,index);
}
void AudioEngine::resolveRoutes(){
    for(auto& r:runtimes){r->routedSource=false;r->kitParent=-1;r->kitCount=0;}
    alignment->busRow.fill(-1);alignment->strips=false;
    for(size_t i=0;i<runtimes.size();++i){
        const int bus=project.tracks[i].busIndex;
        runtimes[i]->bus=bus;
        if(isPositiveAndBelow(bus,limits21::buses)){alignment->busRow[(size_t)bus]=(int)i;alignment->strips=true;}
    }
    // Only the message/render-control thread looks up IDs. Slot indices and
    // track order may change when loading a project or undoing an edit.
    for(size_t i=0;i<runtimes.size();++i){
        auto& r=*runtimes[i];const auto& t=project.tracks[i];
        auto lookup=[&](const String& id){
            if(t.reference||id.isEmpty())return -1;
            for(size_t j=0;j<project.tracks.size();++j)
                if(i!=j&&!project.tracks[j].reference&&id==project.tracks[j].id)
                    return project.tracks[j].busIndex>=0&&t.busIndex<0?-1:(int)j; // Only a bus can wait for a bus.
            return -1;
        };
        decltype(r.keys) keys;keys.fill(-1);
        keys[0]=lookup(t.sidechainId);
        int n=1;
        if(keys.front()>=0)for(const auto& id:t.sidechainExtra){
            if(n==(int)keys.size())break;
            const auto index=lookup(id);
            if(index>=0&&std::find(keys.begin(),keys.end(),index)==keys.end())keys[n++]=index;
        }
        if(r.keys!=keys)r.dynamics.reset();
        r.keys=keys;
        r.outputSource=-1;
        if(isPositiveAndBelow(t.kitParent,(int)i)){
            auto& kit=*runtimes[(size_t)t.kitParent];
            r.kitParent=t.kitParent;
            if(!kit.kitCount++)kit.kitFirst=(int)i;
            if(kit.proc&&kit.kitDelay&&kit.scratch.getNumChannels()>=2*t.kitPair+2){
                r.outputSource=t.kitParent;kit.routedSource=true;
            }
            continue;
        }
        if(r.kind=="audio"&&t.outputPair>0&&t.outputPair<16){
            const int parent=lookup(t.outputSourceId);
            if(parent>=0){
                auto& src=*runtimes[(size_t)parent];
                if(src.kind=="vst3"&&src.proc&&src.scratch.getNumChannels()>=2*t.outputPair+2){
                    r.outputSource=parent;src.routedSource=true;
                }
            }
        }
    }
}
void AudioEngine::monitorReference(bool enable,const String& trackId,bool listenB) {
    const ScopedLock lock(guard);
    auto& monitor=*referenceMonitor;
    monitor.enabled=enable;
    monitor.referenceId=trackId;
    monitor.listenB.store(enable&&listenB);
    monitor.unmatch();
    monitor.clear();
    alignment->referenceDelay.clear();
    refreshLatency();
}
void AudioEngine::refreshLatency(bool stereo) noexcept {
    auto& monitor=*referenceMonitor;
    const bool wasPaired=monitor.paired;
    bool referenceSolo=false,canCompare=false;
    monitor.session=monitor.enabled && !offline && !rendering && !preFader && stemOutput<0 &&
                    monitor.second.getNumSamples()>=maximumBlock;
    if(monitor.session) {
        for(const auto& t:project.tracks)if(t.reference && !t.mute && t.kitParent<0 &&
                (monitor.referenceId.isEmpty()||monitor.referenceId==t.id)){
            canCompare=true;
            referenceSolo|=t.solo;
        }
    }
    monitor.paired=canCompare;
    monitor.available.store(canCompare,std::memory_order_relaxed);
    if(canCompare!=wasPaired||pdcReposition) {
        alignment->referenceDelay.clear();
        if(monitor.enabled)monitor.clear();
    }
    const bool referenceOnly=project.listenReference&&!monitor.session;
    const auto reportedMaster=stereo&&!preFader&&!referenceOnly
        ? alignment->master.samples(project.master.inserts) : 0;
    const int master=jmin(reportedMaster,pdc::limit);
    bool exceeded=reportedMaster>pdc::limit;
    const auto routing=alignment->route(project);
    int longest=0;
    bool solo=false;
    for(const auto& t:project.tracks)if(t.reference==referenceOnly)solo|=t.solo;
    bool change=master!=alignment->masterDelay;
    for(auto& r:runtimes){r->timing.needKey=false;r->neededOutput=false;r->innerSolo=false;r->kitLatency=0;}
    // Channels are aligned to the slowest of their kit, muted or not, so that Mute and
    // Solo never move the sound in time.
    for(size_t i=0;i<runtimes.size();++i)if(auto& r=*runtimes[i];r.kitParent>=0){
        const auto& t=project.tracks[i];auto& kit=*runtimes[(size_t)r.kitParent];
        const int inserts=t.fxBypass?0:r.timing.inserts.samples(t.inserts);
        exceeded|=inserts>pdc::limit;
        r.kitLatency=jmin(inserts,pdc::limit);
        kit.kitLatency=jmax(kit.kitLatency,r.kitLatency);
        kit.innerSolo|=t.solo;
    }
    for(size_t i=0;i<runtimes.size();++i){
        auto& r=*runtimes[i]; const auto& t=project.tracks[i];
        r.usesKey=false;
        if(r.keys.front()<0||preFader||t.fxBypass||t.mute||t.reference||referenceOnly||
           (r.bus>=0?!routing.pass[(size_t)r.bus]:solo&&!t.solo&&!r.innerSolo))continue;
        const bool canCompress=t.compressorThreshold<0||r.lanes[automation::threshold];
        bool consumes=t.sidechainComp&&canCompress&&t.compressorRatio>1;
        for(size_t k=0;k<r.rack.size();++k)
            consumes|=r.rack[k].sidechainChannels>0&&!t.inserts[k].bypass;
        if(consumes)for(const int key:r.keys){
            if(key<0)break;
            if(project.tracks[key].mute)continue;
            if(const int kit=runtimes[key]->kitParent;kit>=0&&project.tracks[(size_t)kit].mute)continue;
            r.usesKey=true;runtimes[key]->timing.needKey=true;
        }
    }
    // A soloed return (or key-only return) still needs its source instrument.
    // Mute and Solo affect the source's main 1/2 mix independently of the taps.
    if(!referenceOnly)for(size_t i=0;i<runtimes.size();++i){
        const auto& r=*runtimes[i];const auto& t=project.tracks[i];
        if(r.bus<0&&r.outputSource>=0&&(r.timing.needKey||(r.kitParent<0&&!t.mute&&(!solo||t.solo))))
            runtimes[r.outputSource]->neededOutput=true;
    }
    auto sourceLatency=[this](const Runtime& r){
        if(r.kitCount||r.kitParent>=0)return r.kitLatency;
        return r.outputSource>=0?runtimes[(size_t)r.outputSource]->timing.instrument.samples():r.timing.instrument.samples();
    };
    // A plug-in that reports another latency while it plays keeps its old path until the
    // new one is filled. Everything else starts from silence.
    auto apply=[&](Runtime& r,int source,int input,int total,bool active,bool running){
        auto& timing=r.timing;
        if(pdcReposition||timing.source!=source||timing.running!=running||!timing.needKey||
           (r.kitParent>=0&&timing.total!=total))
            r.tapHistory.clear();
        if(pdcReposition||timing.source!=source||timing.running!=running)
            timing.sourceFlush=source;
        if(!pdcReposition&&timing.total==total&&timing.input==input&&timing.source==source&&
           timing.active==active&&timing.running==running)return;
        change|=running;
        const bool keep=!pdcReposition&&!rendering&&active&&timing.active&&running&&timing.running&&
            r.kitParent<0&&!r.kitCount&&(timing.source==source||r.bus>=0);
        timing.total=total;
        timing.source=source;
        timing.input=input;
        timing.active=active;
        timing.running=running;
        if(keep)return;
        timing.flush=timing.total;
        timing.clear();
        clearBlend23(r.rack);r.inputDelay.clear();if(r.stack)r.stack->reset();
        if(r.kitDelay)r.kitDelay->clear();
        for(int k=0;k<r.kitCount;++k)runtimes[(size_t)(r.kitFirst+k)]->inputDelay.clear();
    };
    for(size_t i=0;i<runtimes.size();++i){
        auto& r=*runtimes[i];
        if(r.bus>=0)continue;
        auto& timing=r.timing;
        const auto& t=project.tracks[i];
        const bool active=r.kitParent>=0
            ? runtimes[(size_t)r.kitParent]->timing.active && !t.mute && (!runtimes[(size_t)r.kitParent]->innerSolo||t.solo)
            : canCompare&&t.reference
            ? !t.mute && (!referenceSolo||t.solo) && (monitor.referenceId.isEmpty()||monitor.referenceId==t.id)
            : t.reference==referenceOnly && !t.mute && (!solo||t.solo||r.innerSolo);
        bool running=active||timing.needKey||r.neededOutput;
        // The whole kit can be a key while it is not audible itself.
        if(r.kitParent>=0){
            const auto& kit=*runtimes[(size_t)r.kitParent];
            running|=kit.timing.needKey&&!t.mute&&(!kit.innerSolo||t.solo);
        }
        const int reportedSource=r.kitParent>=0?0:sourceLatency(r);
        const int source=jmin(reportedSource,pdc::limit);
        const int inserts=r.kitParent>=0?r.kitLatency:preFader||t.fxBypass?0:timing.inserts.samples(t.inserts);
        int input=source;
        if(r.usesKey)for(const int key:r.keys){
            if(key<0)break;
            if(runtimes[key]->timing.needKey)input=jmax(input,jmin(sourceLatency(*runtimes[key]),pdc::limit));
        }
        const int total=jmin(input+inserts,pdc::limit);
        if(running)exceeded|=reportedSource>pdc::limit;
        if(active)exceeded|=input+inserts>pdc::limit;
        apply(r,source,input,total,active,running);
        if(active)longest=jmax(longest,timing.total);
    }
    for(const auto& track:runtimes){
        if(track->bus>=0)continue;
        auto& timing=track->timing;
        timing.wait=timing.active?longest-timing.total:0;
        timing.output.set(timing.wait,rendering);
    }
    // Every bus waits for the slowest of its tracks, buses and detectors. What reaches the
    // Master earlier than the last bus is delayed there.
    int last=longest;
    if(alignment->strips){
        const bool mixing=!preFader&&!referenceOnly;
        for(const int step:routing.steps){
            const int k=step%BusRouting::size,row=alignment->busRow[(size_t)k];
            if(row<0)continue;
            auto& r=*runtimes[(size_t)row];const auto& t=project.tracks[(size_t)row];
            if(step<BusRouting::size){
                r.kitLatency=mixing?longest:0; // The time of the sum, before the strip is updated.
                if(mixing)for(int j=0;j<BusRouting::size;++j)
                    if(const int from=alignment->busRow[(size_t)j];from>=0&&(routing.outputs(j)>>k&1))
                        r.kitLatency=jmax(r.kitLatency,runtimes[(size_t)from]->timing.total);
                continue;
            }
            const int source=r.kitLatency;
            int input=source;
            if(mixing&&r.usesKey)for(const int key:r.keys){
                if(key<0)break;
                const auto& from=*runtimes[(size_t)key];
                if(from.timing.needKey)input=jmax(input,from.bus>=0?from.kitLatency:
                    from.kitParent>=0?from.timing.total:from.timing.source);
            }
            const int inserts=mixing&&!t.fxBypass?r.timing.inserts.samples(t.inserts):0;
            exceeded|=input+inserts>pdc::limit;
            apply(r,source,input,jmin(input+inserts,pdc::limit),mixing,mixing);
            if(r.entry){
                if(pdcReposition)r.entry->clear();
                r.entry->set(source-(mixing?longest:0),pdcReposition||rendering);
            }
            last=jmax(last,r.timing.total);
        }
    }
    alignment->trackEnd=longest;
    if(pdcReposition){alignment->directDelay.clear();alignment->reverbDelay.clear();}
    alignment->directDelay.set(last-longest,pdcReposition);
    alignment->reverbDelay.set(last-longest,pdcReposition);
    if(pdcReposition||alignment->masterDelay!=master){
        alignment->referenceDelay.clear();
        clearBlend23(masterRack);alignment->masterDelay=master;
        alignment->masterFlush=alignment->masterDelay;
    }
    if(rendering&&change&&!pdcReposition)alignment->changeDuringRender=true;
    if(pdcReposition||latencySamples()!=last+alignment->masterDelay)alignment->click.clear();
    if(pdcReposition)alignment->beatHistory.clear();
    pdcReposition=false;
    reportedLatency.store(last+alignment->masterDelay,std::memory_order_relaxed);
    excessiveLatency.store(exceeded,std::memory_order_relaxed);
}
AudioEngine::~AudioEngine() { finishRecording(); recordThread.stopThread(3000); devices.removeMidiInputDeviceCallback({},this); devices.removeAudioCallback(this); devices.closeAudioDevice(); runtimes.clear(); }
String AudioEngine::startDevice(const File& settings) {
    if(outputFile12.existsAsFile()){const ScopedLock lock(guard);cues12->map.load(outputFile12.loadFileAsString());}
    const auto err=deviceMemory.start(devices,settings);
    // Also after an error, or a device chosen later in the settings would stay silent.
    devices.addAudioCallback(this);devices.addMidiInputDeviceCallback({},this);
    return err;
}
void AudioEngine::saveDevice(const File& settings) {
    deviceMemory.save(devices,settings,previousDevice?&*previousDevice:nullptr,temporaryDevice?&*temporaryDevice:nullptr);
}
void AudioEngine::prepare(double sr,int block) {
    const ScopedLock setup(configurationGuard); const ScopedLock lock(guard); sampleRate=sr; transportBeat22=-1; maximumBlock=jmax(512,block);
    alignment->samplePool.setTiming(!offline&&sr>0?1000.*jmax(1,block)/sr:0.);
    referenceMonitor->prepare(sr,maximumBlock);
    masterParametric.reset();
    masterMonitor->setRate(sr);trackMonitor->setRate(sr);
    outputProtection.prepare(sr);masterListen.prepare(sr);readMasterPeaks();
    loudness.prepare(sr,maximumBlock);liveCollector.reset(sr);liveEvents.ensureSize(65536);
    sendBuffer.setSize(2,maximumBlock);
    alignment->media.setSize(2,maximumBlock);
    detector.setSize(2,maximumBlock);keyPart.setSize(2,maximumBlock);
    for(auto& b:busAudio)b.setSize(2,maximumBlock);
    for(int i=0;i<limits21::buses;++i)alignment->buses[i].prepare(sr,project.busFx[i]);
    Reverb::Parameters verb;verb.dryLevel=0;verb.wetLevel=.32f;sendReverb.setParameters(verb);sendReverb.setSampleRate(sr);
    // VST3 chooses its process mode and may report a different latency at
    // prepareToPlay. Apply the offline bit before preparing the entire chain.
    const bool nonRealtime=offline.load();
    auto prepareRack=[&](auto& rack){
        for(auto& fx:rack)if(fx.healthy())try{
            fx.plugin->releaseResources();
            fx.plugin->setNonRealtime(nonRealtime);
            fx.plugin->setRateAndBufferSizeDetails(sr,maximumBlock);
            fx.plugin->prepareToPlay(sr,maximumBlock);
            prepareInsertScratch(fx,maximumBlock);
        }catch(...){*fx.failed=true;pluginFault=true;}
    };
    alignment->beginKernels(sr);
    prepareRack(masterRack);prepareBlend23(masterRack,project.master.inserts,maximumBlock);
    for(size_t i=0;i<runtimes.size();++i){
        prepareRack(runtimes[i]->rack);
        prepareBlend23(runtimes[i]->rack,project.tracks[i].inserts,maximumBlock);
    }
    for(auto& r:runtimes) {
        if(r->stack)r->stack->prepare(sr,maximumBlock,nonRealtime);
        r->strip.fresh=true;
        r->worker.reset();if(r->proc)r->proc->setPlayHead(this);
        r->volumeRamp.reset(sr,.004);r->panRamp.reset(sr,.004);
        r->dynamics.prepare(sr);
        r->parametric.reset();r->colour.reset();r->stereo.reset();
        r->scratch.setSize(jmax(2,r->kitDelay?r->scratch.getNumChannels():0,r->proc?r->proc->getTotalNumOutputChannels():2),maximumBlock);
        r->tap.setSize(2,maximumBlock);r->detector23.setSize(2,maximumBlock);r->part23.setSize(2,maximumBlock);
        r->filters.clear();
        for(const auto& a:r->audioAssets)r->filters.push_back(a?alignment->kernel(a->sampleRate):nullptr);
        r->mediaWindow.build(project,r->mediaClips);
        r->clearEq();r->lastLow=999; r->echoes.reset();
        if(r->proc&&!r->failed)try{
            r->proc->releaseResources();r->proc->setNonRealtime(nonRealtime);
            r->proc->setRateAndBufferSizeDetails(sr,maximumBlock);r->proc->prepareToPlay(sr,maximumBlock);
        }catch(...){r->failed=true;pluginFault=true;}
    }
    alignment->trimKernels();
    #if JUCE_MAC
    for(auto& r:runtimes)if(r->kind=="fami"&&r->proc&&!offline&&devices.getCurrentAudioDevice())r->worker=std::make_unique<RenderWorker>(*r->proc,maximumBlock);
    #endif
    for(size_t i=0;i<runtimes.size();++i){
        const auto& t=project.tracks[i];
        runtimes[i]->reverb.prepare(sr,maximumBlock,t.reverb,t.space);
        runtimes[i]->configure(t,sr);
    }
    pdcReposition=true;
    resolveRoutes();refreshLatency();
    resetPending=chasePending=true;
}
// Only the action that creates a piano may replace it on first load. No
// fallback flag survives in the document, undo history or later edits.
String AudioEngine::loadNewPiano(Project& p,int index,bool restore){
    const auto error=setProject(p,restore);
    if(!isPositiveAndBelow(index,(int)p.tracks.size()))return error;
    const auto* piano=processor(index);
    if((!piano||isolate22::failed(piano))&&fallbackNewPiano(p.tracks[(size_t)index])){
        // Do not lose the initial reason when the replacement succeeds.
        Logger::writeToLog("Hikari Grand -> GM: "+(error.isNotEmpty()?error:
            String(piano?"isolated processor disconnected":"no processor")));
        return setProject(p,false);
    }
    return error;
}
String AudioEngine::setProject(const Project& document,bool restore) {
    const ScopedLock setup(configurationGuard);
    Project wide;
    const bool strips=!document.master.channels.empty(),kits=strips||drumOut::count(document)>0;
    if(kits){wide=document;drumOut::expand(wide);busOut::expand(wide);}
    const Project& p=kits?wide:document;
    StringArray errors;
    // A project switch should not charge the previous project to the new
    // cache budget. Active voices still retain their shared media, and old
    // background decoders are released outside the audio callback lock.
    decltype(assets) evicted;
    {
        std::set<String> keep;
        for(const auto& track:p.tracks){
            if(track.frozenFile.isNotEmpty())keep.insert(track.frozenFile);
            for(const auto& c:track.audioClips)keep.insert(c.file);
        }
        const ScopedLock lock(assetGuard);
        for(auto it=assets.begin();it!=assets.end();)
            if(!keep.contains(it->first))evicted.insert(assets.extract(it++));else ++it;
    }
    evicted.clear();
    Project prepared=p;
    // Work with a consistent snapshot. Muted parts do not feed CC, chase,
    // automation, pedal holds, keyswitches or voice counts.
    for(auto& track:prepared.tracks){
        std::erase_if(track.clips,[](const auto& c){return c.muted;});
        for(auto& c:track.clips)std::erase_if(c.notes,[](const auto& n){return n.muted;});
        if(track.tone.length!=1.f)for(auto& c:track.clips)for(auto& n:c.notes)if(n.repeat<=1)
            n.length=jmin(c.length-n.start,n.length*track.tone.length);
    }
    applyControlTracks(prepared);
    prepared.rebuildTimeline();
    decltype(runtimes) previous,next;
    {const ScopedLock lock(guard);previous=runtimes;}
    struct Update {
        std::vector<MidiMixPoint> mix;
        Track playback,held;
        int members22=0;
        NoteIndex21 noteIndex;

        std::vector<std::shared_ptr<const AudioAsset>> media;
        std::vector<std::shared_ptr<ResampleKernel>> filters;
        std::vector<AudioClip> mediaClips;
        MediaWindow27 mediaWindow;
        Curves curves;
        std::map<int,std::vector<MidiControl>> automation;
        std::vector<RackEntry> rack;
        FxLaneTable fxLanes;
        std::unique_ptr<pdc::Delay<pdc::Stereo>> mediaDelay;
        std::unique_ptr<LayerEngine> stack;
        std::unique_ptr<AudioProcessor> drumBank;
        std::unique_ptr<pdc::Delay<pdc::Stereo>> kitDelay;
        AudioBuffer<float> scratch;
        String drumError;
        bool replaceStack=false;
        int demand=0;bool changed=false;
    };
    std::vector<Update> updates(p.tracks.size());
    std::map<String,size_t> indexed;
    for(size_t i=0;i<previous.size();++i)indexed.emplace(previous[i]->id,i);
    alignment->beginKernels(sampleRate);
    alignment->trimKernels();
    // Clips made by cutting or repeating one take share an immutable source.
    // Fetch each path just once per graph edit, including failed reads.
    struct Source27 {std::shared_ptr<const AudioAsset> data;String error;bool reported=false;};
    std::map<String,Source27> resolved;
    auto sourceFor=[&](const String& path,bool muted){
        auto [it,fresh]=resolved.try_emplace(path);
        auto& source=it->second;
        if(fresh){
            source.error=importAsset(File(path)).getErrorMessage();
            if(source.error.isEmpty())source.data=asset(path);
        }
        if(!muted&&!source.reported&&source.error.isNotEmpty()){
            errors.add(source.error);source.reported=true;
        }
        return source.data;
    };
    // Another project does not need the sounds of the previous one.
    if(restore&&!restoreInPlace)recentStretch28.clear();
    std::erase_if(stretchCache,[](const auto& e){return e.second.expired();});
    const bool tryAgain=retryFaults22||(restore&&!restoreInPlace);
    auto reload=[&](Runtime& r,const Track& t){
        if(!restoreInPlace||!r.proc||r.failed||isolate22::failed(r.proc.get())||(t.pluginState.isEmpty()&&r.defaults.isEmpty())||
           (t.instrument!="vst3"&&t.instrument!="sana"&&t.instrument!="fami"))return false;
        MemoryBlock b;
        if(!b.fromBase64Encoding(t.pluginState.isEmpty()?r.defaults:t.pluginState)||b.isEmpty())return false;
        try{
            if(t.instrument=="fami")loadFamiPatch(*r.proc,b);else r.proc->setStateInformation(b.getData(),(int)b.getSize());
        }catch(...){return false;}
        r.state=t.pluginState;
        return true;
    };
    for(size_t index=0;index<p.tracks.size();++index) {
        const auto& t=prepared.tracks[index];
        auto& update=updates[index];
        auto kind=t.frozenFile.isEmpty()?t.instrument:String("frozen");
        std::shared_ptr<Runtime> r, priorTrack;
        if(auto found=indexed.find(t.id);found!=indexed.end()){
            const auto& old=previous[found->second];
            priorTrack = old;
            if (old->kind == kind && old->xml == t.pluginXml && old->samplePatch == t.samplePatch
                && (kind!="gm" || old->gmPreset==t.gmProgram+(t.midiChannel==10?128:0))
                && old->sampleSwitch == t.sampleSwitch && (!isSampleLibrary(kind) || old->proc)
                && !(retryFaults22&&(old->failed||isolate22::failed(old->proc.get())||(kind=="fami"&&(!old->proc||!famiRenderHealthy(old->proc.get())))))
                && (kind!="vst3" || (bool)old->proc != blockedPlugin(t.pluginXml)
                    || (!old->proc && old->missing28 && !tryAgain && old->missing28==sources28()))
                && (!restore || old->state == t.pluginState || (kind=="vst3" && !old->proc && !tryAgain) || reload(*old,t)))
                r = old;
        }
        update.mediaClips=t.audioClips;
        if(!t.frozenFile.isEmpty()){
            const auto frozen=sourceFor(t.frozenFile,false);
            AudioClip c;c.file=t.frozenFile;c.duration=frozen?frozen->duration():0;c.fadeIn=c.fadeOut=0;update.mediaClips={c};
        }
        // A patch change replaces only the instrument, not the track's live FX editors.
        update.rack=makeRack(t.inserts,priorTrack?priorTrack->rack:std::vector<RackEntry>{},restore,errors);
        prepareBlend23(update.rack,t.inserts,maximumBlock);
        update.fxLanes=resolveLanes(t,update.rack,errors);
        update.media.reserve(update.mediaClips.size());
        update.filters.reserve(update.mediaClips.size());
        for(auto& c:update.mediaClips){
            auto data=sourceFor(c.file,c.muted);
            if(data&&!c.muted&&c.needsStretch()){
                double seconds=c.stretchBeats>0?p.secondsAt(c.start+c.stretchBeats)-p.secondsAt(c.start):c.duration;
                auto key=stretchKey22(c,seconds);
                auto stretched=stretchCache[key].lock();
                if(!stretched){stretched=stretchAsset(*data,c,seconds);stretchCache[key]=stretched;}
                keepStretch28(stretched);
                if(stretched){const double factor=stretched->duration()/c.duration;c.fadeIn*=factor;c.fadeOut*=factor;data=stretched;c.sourceOffset=0;c.duration=stretched->duration();}
                else{data.reset();errors.add(String::fromUTF8("Time Stretch 범위 밖 · ")+c.name);}
            }
            update.media.push_back(data);
            update.filters.push_back(data?alignment->kernel(data->sampleRate):nullptr);
        }
        update.mediaWindow.build(prepared,update.mediaClips);
        // configurationGuard serialises project swaps. The mixer never
        // mutates clips, so reuse the last prepared project as our comparison.
        auto prior=indexed.find(t.id);
        // Stage edits without replacing the track, resetting its inserts or
        // retriggering a held note. No decoder runs under the playback lock.
        if(r&&r->proc&&kind=="drumsampler"&&(restore||retryFaults22||
           prior==indexed.end()||prior->second>=project.tracks.size()||
           t.drumPads!=project.tracks[prior->second].drumPads||
           !drumOut::sameChannels(t,project.tracks[prior->second]))){
            update.drumBank=makeDrumSampler(t,update.drumError);
            update.drumBank->prepareToPlay(sampleRate,maximumBlock);
            if(update.drumError.isNotEmpty())errors.add(t.name+" · "+update.drumError);
        }
        update.changed=!r||t.gatePedal!=r->gatePedal||prior==indexed.end()||
            prior->second>=project.tracks.size()||t.clips!=project.tracks[prior->second].clips||
            !groove::same(project,project.tracks[prior->second],prepared,t);
        if(update.changed){
            // Swing, repeats and turns exist on the engine copy only.
            const bool grooved=groove::needed(t);
            if(grooved)update.playback=groove::expand(prepared,t);
            const auto& score=grooved?update.playback:t;
            update.curves=buildCurves(t);update.mix=buildMidiMix(t);
            for(const auto& c:t.clips)for(auto e:c.controls)if(e.controller>=1024){e.beat+=c.start;update.automation[e.controller-1024].push_back(e);}
            for(auto& lane:update.automation)std::stable_sort(lane.second.begin(),lane.second.end(),[](auto a,auto b){return a.beat<b.beat;});
            const bool pedal=std::any_of(t.clips.begin(),t.clips.end(),[](auto& c){
                return std::any_of(c.controls.begin(),c.controls.end(),[](auto& e){return e.controller==64&&e.value>=64;});
            });
            if(pedal)update.held=sustainedTrack(score);
            if(t.instrument=="fami"){
                std::vector<std::pair<double,int>> edges;
                for(const auto& c:(pedal?update.held:score).clips)for(const auto& n:c.notes){edges.emplace_back(c.start+n.start,1);edges.emplace_back(c.start+n.start+n.length,-1);}
                std::sort(edges.begin(),edges.end());int voices=0;
                for(auto e:edges){voices+=e.second;update.demand=jmax(update.demand,voices);}
            }
            if(t.gatePedal&&pedal)update.playback=std::move(update.held);
            if(kind=="vst3"&&mpe22::any(t)){
                if(update.playback.clips.empty())update.playback=t;
                const auto allocation=mpe22::allocate(update.playback);
                update.members22=allocation.members;
                if(allocation.overflow)errors.add(t.name+String::fromUTF8(" · MPE 동시 발음 15개 초과 · 초과 음표는 일반 채널 사용"));
            }
            update.noteIndex.build(update.playback.clips.empty()?t:update.playback);
        }
        if(!r) {
            r=std::make_shared<Runtime>(); r->id=t.id; r->kind=kind; r->xml=t.pluginXml; r->samplePatch=t.samplePatch; r->sampleSwitch=t.sampleSwitch; r->gmPreset=t.gmProgram+(t.midiChannel==10?128:0);
            r->nativePan=kind=="gm"||kind=="drumsampler"||isSampleLibrary(kind);
            if(kind=="frozen"){}else if(t.instrument=="sana") {
                auto sana=std::make_unique<PluginProcessor>();
                *sana->chipOscParameters.Attack=.003f; *sana->chipOscParameters.Release=.04f;
                r->proc=std::move(sana);
            } else if(isSampleLibrary(t.instrument)) {
                String error;
                r->proc=makeSampleInstrument(t,error);
                for (const auto& [key, label] : sampleSwitchMap(t.instrument, t.samplePatch))
                    if (isPositiveAndBelow(key, 128)) r->switchKeys.set((size_t)key);
                if(!r->proc)errors.add(t.name+": "+error);
            } else if(t.instrument=="gm"){String error;r->proc=makeSoundFont(t,error);if(!r->proc)errors.add(error);
            } else if(t.instrument=="drumsampler"){
                r->proc=makeDrumSampler(t,r->drumError);
                if(r->drumError.isNotEmpty())errors.add(t.name+" · "+r->drumError);
            } else if(t.instrument=="fami") {
                String err;r->proc=createFamiInstrument(sampleRate,maximumBlock,formats,err);if(!r->proc)errors.add(t.name+": "+err);
            } else if(t.instrument=="vst3") {
                PluginDescription d; auto xml=parseXML(t.pluginXml);
                String err;
                if(xml && d.loadFromXml(*xml)) {r->proc=instantiate(d,err);r->vial=setup::bundledVial(d);}
                if(!r->proc) errors.add(t.name+": "+(err.isNotEmpty()?err:tr("Plugin is unavailable. MIDI is preserved.")));
            } else if(t.instrument!="audio") errors.add(tr("Unknown instrument type.")+" "+t.instrument);
            if(r->proc) try {
                r->proc->enableAllBuses();
                r->proc->setPlayHead(this); r->proc->setRateAndBufferSizeDetails(sampleRate,maximumBlock);
                if(t.pluginState.isNotEmpty()) { MemoryBlock b; if(b.fromBase64Encoding(t.pluginState)){if(t.instrument=="fami")loadFamiPatch(*r->proc,b);else r->proc->setStateInformation(b.getData(),(int)b.getSize());} }
                r->proc->setNonRealtime(offline.load());
                r->proc->prepareToPlay(sampleRate,maximumBlock);
            }catch(...){
                r->proc.reset();errors.add(t.name+String::fromUTF8(" · 악기 초기화 또는 설정 복원 실패"));
            }
            if(kind=="vst3"&&!r->proc&&!blockedPlugin(t.pluginXml))r->missing28=sources28();
            r->scratch.setSize(jmax(2,r->proc?r->proc->getTotalNumOutputChannels():2),maximumBlock);
            r->tap.setSize(2,maximumBlock);r->detector23.setSize(2,maximumBlock);r->part23.setSize(2,maximumBlock);
            #if JUCE_MAC
            if(t.instrument=="fami"&&r->proc&&!offline&&devices.getCurrentAudioDevice())r->worker=std::make_unique<RenderWorker>(*r->proc,maximumBlock);
            #endif
            // A pad that is ringing moves to its new channel without a fade.
            if(t.kitParent>=0)r->wasAudible=false;
            r->midi.ensureSize(65536); r->released.ensureSize(65536); r->pending.ensureSize(65536);
            r->dynamics.prepare(sampleRate);
            if(t.busIndex>=0)r->entry=std::make_unique<pdc::Glide>();
        }
        if(kind!="frozen"&&kind!="audio"){
            update.replaceStack=r->stack?(!r->stack->matches(t)||(retryFaults22&&r->stack->faulted())||
                (r->stack->missing28&&(tryAgain||r->stack->missing28!=sources28()))):!t.layers.empty();
            if(update.replaceStack&&!t.layers.empty()){
                update.stack=std::make_unique<LayerEngine>();
                update.stack->build(t,*this,sampleRate,maximumBlock,errors);
            }
        }
        if((r->proc||t.outputSourceId.isNotEmpty())&&!update.mediaClips.empty()&&!r->timing.media)
            update.mediaDelay=std::make_unique<pdc::Delay<pdc::Stereo>>();
        if(kind=="drumsampler"){
            const int wanted=2+2*(int)t.channels.size();
            if(r->scratch.getNumChannels()!=wanted)update.scratch.setSize(wanted,maximumBlock);
            if(wanted>2&&!r->kitDelay)update.kitDelay=std::make_unique<pdc::Delay<pdc::Stereo>>();
        }
        next.push_back(r);
        if(!r->reverb.isPrepared()){
            r->reverb.prepare(sampleRate,maximumBlock,t.reverb,t.space);
            r->configure(t,sampleRate);r->state=t.pluginState;
            r->volumeRamp.reset(sampleRate,.004);r->panRamp.reset(sampleRate,.004);
        }
    }
    if(next.size()>=4)
        alignment->samplePool.prepare();
    auto nextMaster=makeRack(p.master.inserts,masterRack,restore,errors);
    prepareBlend23(nextMaster,p.master.inserts,maximumBlock);
    auto masterLanes=resolveLanes(p.master,nextMaster,errors);
    {
        const ScopedLock lock(guard);
        transferLanes(alignment->lanes,masterLanes,masterRack,nextMaster,project.master);
        alignment->lanes.swap(masterLanes);
        alignment->masterFader=std::any_of(p.master.automationClips.begin(),p.master.automationClips.end(),
            [](const auto& c){return !c.muted&&c.target==automation::level;});
        auto routingChanged=[](const auto& a,const auto& b){
            if(a.size()!=b.size())return true;
            for(size_t i=0;i<a.size();++i)if(a[i].uid!=b[i].uid||a[i].parallelNext!=b[i].parallelNext||a[i].bypass!=b[i].bypass)return true;
            return false;
        };
        if(routingChanged(project.master.inserts,p.master.inserts))clearBlend23(nextMaster);
        masterRack.swap(nextMaster);
        alignment->master.observe(masterRack);
        for(size_t i=0;i<next.size();++i){
            auto& r=*next[i];auto& u=updates[i];
            if(u.drumBank){
                swapDrumSamplerBank(*r.proc,*u.drumBank);
                r.drumError.swapWith(u.drumError);
            }
            if(u.scratch.getNumChannels())std::swap(r.scratch,u.scratch);
            if(u.kitDelay)r.kitDelay.swap(u.kitDelay);
            if(u.replaceStack)r.stack.swap(u.stack);
            r.configure(prepared.tracks[i],sampleRate);
            if(u.changed){
                r.curves.swap(u.curves);r.gatePedal=prepared.tracks[i].gatePedal;r.voiceDemand=u.demand;r.automation.swap(u.automation);r.mix.swap(u.mix);
                r.noteIndex.parts.swap(u.noteIndex.parts);
                r.members22=u.members22;
                std::swap(r.playbackTrack,u.playback);std::swap(r.heldTrack,u.held);
                r.reconcile=true;
            }
            if(!r.rack.empty()){
                const auto from=indexed.find(r.id);
                if(from!=indexed.end()&&from->second<project.tracks.size())
                    transferLanes(r.fxLanes,u.fxLanes,r.rack,u.rack,project.tracks[from->second]);
            }
            r.fxLanes.swap(u.fxLanes);
            if(auto from=indexed.find(r.id);from==indexed.end()||from->second>=project.tracks.size()||
                 routingChanged(project.tracks[from->second].inserts,prepared.tracks[i].inserts))clearBlend23(u.rack);
            r.workerSafe23=std::all_of(u.rack.begin(),u.rack.end(),[](const auto& e){return !e.plugin||isolate22::remote23(e.plugin.get());});
            std::swap(r.mediaWindow,u.mediaWindow);
            r.rack.swap(u.rack);r.mediaClips.swap(u.mediaClips);r.audioAssets.swap(u.media);r.filters.swap(u.filters);
            if(u.mediaDelay)r.timing.media.swap(u.mediaDelay);
            if(r.timing.media&&r.mediaClips.empty())r.timing.media->clear();
            r.timing.instrument.observe(r.proc.get());r.timing.inserts.observe(r.rack);
        }
        if((restore&&!restoreInPlace)||project.bpm!=prepared.bpm||project.tempos.size()!=prepared.tempos.size()||
            !std::equal(project.tempos.begin(),project.tempos.end(),prepared.tempos.begin(),[](auto& a,auto& b){
                return a.beat==b.beat&&a.bpm==b.bpm;
            }))transportBeat22=-1;
        if(restore&&!playing.load())loopIteration=0;
        const bool fresh=restore&&!restoreInPlace;
        if(fresh||project.protectOutput!=prepared.protectOutput)outputProtection.reset();
        if(fresh||project.listenReference!=prepared.listenReference){
            masterParametric.reset();
            alignment->directDelay.clear();alignment->reverbDelay.clear();
            for(auto& track:next){track->parametric.reset();track->echoes.reset();track->reverb.reset();track->clearEq();}
            for(auto& b:alignment->buses)b.reset();
            sendReverb.reset();
        }
        for(int i=0;i<limits21::buses;++i)alignment->buses[i].configure(prepared.busFx[i]);
        runtimes.swap(next);std::swap(project,prepared);
        resolveRoutes();
        refreshLatency();
        streamFault=false;
        streamsPresent=std::any_of(runtimes.begin(),runtimes.end(),[](const auto& r){
            return std::any_of(r->audioAssets.begin(),r->audioAssets.end(),[](auto& a){return a&&a->stream;});
        });
        if(streamsPresent&&!offline&&!rendering)requestStreamData(cursor,.2,false);
    }
    loadCues12(document);
    return errors.joinIntoString("\n");

}
std::shared_ptr<AudioProcessor> AudioEngine::retainProcessor22(int i) {
    const ScopedLock lock(configurationGuard);
    if(!isPositiveAndBelow(i,(int)runtimes.size()))return {};
    const auto& r=runtimes[(size_t)i];
    if(!r||r->failed||!r->proc)return {};
    return {r,r->proc.get()};
}
bool AudioEngine::captureStates(Project& p,int only,uint64 recoveryTicket,bool* delayed) {
    const ScopedLock setup(configurationGuard);
    // configurationGuard already pins the runtime vector and racks. Playback
    // only reads that topology. Avoid taking the realtime lock per track.
    if(only>=0&&!isPositiveAndBelow(only,(int)runtimes.size()))return true;
    bool ready=true;
    auto polled=[&](AudioProcessor* proc,String& value,String& previous,std::atomic<bool>& failed){
        if(!recoveryTicket)return false;
        String fetched;
        switch(isolate22::pollState23(proc,recoveryTicket,fetched)){
            case isolate22::Read23::local:return false;
            case isolate22::Read23::pending:ready=false;break;
            case isolate22::Read23::late:
                // A native chooser may be blocking the editor. Keep the last good state
                // for recovery, but never settle an edit or finish a manual save with it.
                if(delayed)*delayed=true;else ready=false;
                break;
            case isolate22::Read23::unavailable:failed=true;pluginFault=true;break;
            case isolate22::Read23::ready:if(fetched.isNotEmpty())previous=fetched;break;
        }
        if(previous.isNotEmpty())value=previous;
        return true;
    };
    auto captureRack=[&](auto& slots,auto& rack){
        for (size_t i=0;i<slots.size() && i<rack.size();++i) {
            auto& entry=rack[i];
            if(slots[i].xml!=entry.xml||(!entry.identity23.isEmpty()&&slots[i].uid!=entry.identity23))continue;
            if(!entry.healthy()){
                if(entry.initialState.isNotEmpty())slots[i].state=entry.initialState;
                continue;
            }
            if(polled(entry.plugin.get(),slots[i].state,entry.initialState,*entry.failed))continue;
            MemoryBlock bytes;
            try{entry.plugin->getStateInformation(bytes);}
            catch(const isolate22::CaptureTimeout&){
                if(entry.initialState.isNotEmpty())slots[i].state=entry.initialState;
                ready=false;continue;
            }catch(...){entry.failed->store(true);pluginFault=true;
                if(entry.initialState.isNotEmpty())slots[i].state=entry.initialState;
                continue;}
            if(!bytes.getSize()&&slots[i].state.isNotEmpty())continue;
            slots[i].state=bytes.toBase64Encoding();
            // Restoration compares the last captured state, including for adjacent
            // instances of the same plug-in that have different parameter settings.
            entry.initialState=slots[i].state;
        }
    };
    if(only<0){
        captureRack(p.master.inserts,masterRack);
        for(auto& strip:p.master.channels)for(const auto& row:runtimes)
            if(row->id==strip.id)captureRack(strip.inserts,row->rack);
    }
    if(only==-1)return ready;
    std::map<String,Runtime*> index;
    if(only==-2)for(const auto& r:runtimes)index.emplace(r->id,r.get());
    for(size_t k=only<0?0:(size_t)only;k<p.tracks.size()&&(only<0||k==(size_t)only);++k){
        auto& t=p.tracks[k];
        Runtime* r=nullptr;
        if(only>=0){
            r=runtimes[k].get();if(r->id!=t.id)continue;
        }else{
            auto it=index.find(t.id);if(it==index.end())continue;
            r=it->second;
        }
        captureRack(t.inserts,r->rack);
        if(!t.channels.empty())for(const auto& row:runtimes)
            if(const int c=drumOut::find(t,row->id);c>=0)captureRack(t.channels[(size_t)c].inserts,row->rack);
        if(r->kind!=t.instrument||r->xml!=t.pluginXml)continue;
        if(r->failed||isolate22::failed(r->proc.get())){
            if(r->state.isNotEmpty())t.pluginState=r->state;
            continue;
        }
        if(!r->proc||(t.instrument!="sana"&&t.instrument!="vst3"&&t.instrument!="fami"))continue;
        if(polled(r->proc.get(),t.pluginState,r->state,r->failed))continue;
        MemoryBlock b;
        try{if(t.instrument=="fami")saveFamiPatch(*r->proc,b,recoveryTicket!=0);else r->proc->getStateInformation(b);}
        catch(const isolate22::CaptureTimeout&){
            if(r->state.isNotEmpty())t.pluginState=r->state;
            ready=false;continue;
        }catch(...){r->failed=true;pluginFault=true;if(r->state.isNotEmpty())t.pluginState=r->state;continue;}
        if(b.getSize()>0){t.pluginState=b.toBase64Encoding();r->state=t.pluginState;}
    }
    return ready;
}
// The same order as drumOut::expand and busOut::expand, without copying the document.
static std::vector<std::pair<const Track*,const Track*>> rowsOf12(const Project& p){
    std::vector<std::pair<const Track*,const Track*>> rows;
    rows.reserve((size_t)busOut::engineRows(p));
    for(const auto& t:p.tracks)rows.emplace_back(&t,nullptr);
    for(const auto& t:p.tracks)for(const auto& c:t.channels)rows.emplace_back(&c,&t);
    for(const auto& strip:p.master.channels)rows.emplace_back(&strip,nullptr);
    return rows;
}
void AudioEngine::loadCues12(const Project& p){
    if(p.cues.empty()&&!cues12->count)return;
    auto next=Cues12::build(p,rowsOf12(p));
    for(size_t k=0;k<p.cues.size()&&k<next.size();++k)if(!cues12->mix[k].ring)
        next[k].ring=std::make_unique<pdc::Stereo[]>((size_t)Cues12::size);
    const ScopedLock lock(guard);
    cues12->swap(next,(int)jmin(p.cues.size(),next.size()));
}
void AudioEngine::updateMixer(const Project& p) {
    const auto rows=rowsOf12(p);
    loadCues12(p);
    const ScopedLock lock(guard);
    // Track order and processors are stable for this fast mixer update.
    // Fader moves must not rescan all source IDs under the audio lock.
    bool routesChanged=false;
    if(project.listenReference!=p.listenReference){
        masterParametric.reset();
        for(auto& b:alignment->buses)b.reset();
        sendReverb.reset();
    }
    auto updateBypass=[](auto& live,const auto& edited) {
        for (size_t k=0;k<live.size() && k<edited.size();++k)
            if (live[k].xml==edited[k].xml) live[k].bypass=edited[k].bypass;
    };
    updateBypass(project.master.inserts,p.master.inserts);
    project.masterEq=p.masterEq;
    if(project.master.automationClips!=p.master.automationClips){
        project.master.automationClips=p.master.automationClips;
        alignment->masterFader=std::any_of(p.master.automationClips.begin(),p.master.automationClips.end(),
            [](const auto& c){return !c.muted&&c.target==automation::level;});
    }
    project.busOutput=p.busOutput;project.busCount=p.busCount;
    if(project.busFx!=p.busFx){
        for(int i=0;i<limits21::buses;++i)alignment->buses[i].configure(p.busFx[i]);
        project.busFx=p.busFx;
    }
    project.busMute=p.busMute;project.busSolo=p.busSolo;project.busPan=p.busPan;
    if(project.protectOutput!=p.protectOutput)outputProtection.reset();
    project.protectionThresholdDb=p.protectionThresholdDb;
    project.protectionCeilingDb=p.protectionCeilingDb;
    project.protectionReleaseMs=p.protectionReleaseMs;
    project.busLevels=p.busLevels;project.listenReference=p.listenReference;project.panLaw=p.panLaw;project.master.gain=p.master.gain;project.protectOutput=p.protectOutput;project.metronome=p.metronome;
    for(size_t i=0;i<project.tracks.size()&&i<rows.size();++i) {
        auto& t=project.tracks[i];const auto& source=*rows[i].first;
        if(t.id!=source.id) continue;
        const bool isReference=(rows[i].second?*rows[i].second:source).reference;
        updateBypass(t.inserts,source.inserts);
        t.parametricEq=source.parametricEq;
        t.colourFx=source.colourFx;t.stereo=source.stereo;
        t.tone=source.tone;
        if(t.layers.size()==source.layers.size())
            for(size_t k=0;k<t.layers.size();++k){
                t.layers[k].mix=source.layers[k].mix;
                t.layers[k].copyResponse(source.layers[k]);
            }
        if(t.automationClips!=source.automationClips)t.automationClips=source.automationClips;
        t.highPassHz=source.highPassHz;t.compressorThreshold=source.compressorThreshold;
        t.compressorRatio=source.compressorRatio;t.compressorAttack=source.compressorAttack;
        t.compressorRelease=source.compressorRelease;t.makeupDb=source.makeupDb;
        t.sendsOnly=source.sendsOnly;
        t.busSends=source.busSends;t.sendPre=source.sendPre;t.reverbPre=source.reverbPre;
        t.reverb=source.reverb;
        // A processor graph can also be reattached to an existing model.
        // Check the live resolved index before taking the unchanged path.
        const auto first=runtimes[i]->keys.front();
        if(first<0?source.sidechainId.isNotEmpty():
           !isPositiveAndBelow(first,(int)project.tracks.size())||project.tracks[(size_t)first].id!=source.sidechainId)
            routesChanged=true;
        if(t.sidechainId!=source.sidechainId||t.sidechainExtra!=source.sidechainExtra||
           t.outputPair!=source.outputPair||t.outputSourceId!=source.outputSourceId||t.reference!=isReference){
            routesChanged=true;
            t.sidechainId=source.sidechainId;t.sidechainExtra=source.sidechainExtra;
            t.outputPair=source.outputPair;t.outputSourceId=source.outputSourceId;
        }
        t.sidechainPost=source.sidechainPost;
        t.sidechainComp=source.sidechainComp;t.sidechainDb=source.sidechainDb;
        t.bus=source.bus;t.send=source.send;t.reference=isReference;t.gain=source.gain;t.velocityCurve25=source.velocityCurve25;t.pan=source.pan;t.space=source.space;t.mute=source.mute;t.solo=source.solo;
        t.eqLow=source.eqLow;t.eqMid=source.eqMid;t.eqHigh=source.eqHigh;
        t.delayMix=source.delayMix;t.delayFeedback=source.delayFeedback;t.delayBeats=source.delayBeats;
        t.delayPingPong=source.delayPingPong;t.delayHighCutHz=source.delayHighCutHz;
        t.fxBypass=source.fxBypass;t.sendMute=source.sendMute;t.reverbMute=source.reverbMute;
        if(t.busIndex>=0)busOut::mirrorRow(t,p);
        runtimes[i]->configure(t,sampleRate);
    }
    for(size_t i=rows.size();i<project.tracks.size();++i)if(project.tracks[i].busIndex>=0)busOut::mirrorRow(project.tracks[i],p);
    if(routesChanged)resolveRoutes();
    refreshLatency();
}
bool AudioEngine::needsRows12(const Project& p) const {
    const ScopedLock lock(configurationGuard);
    const int rows=(int)project.tracks.size();
    if(rows==busOut::engineRow(p,0))return busOut::used(p);
    return rows!=busOut::engineRows(p)||project.tracks.back().id!=busOut::id(busOut::rows(p)-1);
}
void AudioEngine::touchAutomation(const String& id,int target,float value){
    const ScopedLock lock(guard);
    if(id==project.master.id){
        if(!std::isfinite(value)||!isPositiveAndBelow(target,automation::count+(int)project.master.fxBindings.size()))return;
        const auto& range=automation::spec(target);
        project.master.touchTarget=target;
        project.master.touchValue=jlimit(range.min,range.max,value);return;
    }
    for(size_t i=0;i<project.tracks.size();++i){
        auto& t=project.tracks[i];
        if(t.id!=id)continue;
        if(!isPositiveAndBelow(target,automation::count+(int)t.fxBindings.size())||!std::isfinite(value))return;
        const auto& range=automation::spec(target);
        const bool first=t.touchTarget!=target;
        t.touchTarget=target;t.touchValue=jlimit(range.min,range.max,value);
        if(first)runtimes[i]->configure(t,sampleRate);
        break;
    }
}
void AudioEngine::releaseAutomation(){
    const ScopedLock lock(guard);
    project.master.touchTarget=-1;
    for(size_t i=0;i<project.tracks.size();++i)if(project.tracks[i].touchTarget>=0){
        project.tracks[i].touchTarget=-1;
        runtimes[i]->configure(project.tracks[i],sampleRate);
    }
}
void AudioEngine::setPatternRange(Range<double> beats) {
    const ScopedLock lock(guard);
    if(patternRange==beats)return;
    patternRange=beats;
    if(!beats.isEmpty() && !beats.contains(cursor)){
        cursor=beats.getStart(); positionBeat=cursor;pdcReposition=true;
        resetPending=chasePending=true;
    }
}
// The live side posts bounded requests for pages near each audible cut.
// The cache is per source, so repeated parts share data without sharing a
// playback position. Offline decoding has its own cursor and never races it.
bool AudioEngine::requestStreamData(double beat,double lead,bool urgent) noexcept{
    if(!streamsPresent||rendering||offline)return true;
    bool ready=true;
    const auto now=project.secondsAt(beat);
    for(auto& runtime:runtimes){
        auto& r=*runtime;
        if(!r.timing.running)continue;
        const auto [begin,end]=r.mediaWindow.range(now,lead);
        for(size_t i=begin;i<end;++i){
            auto& data=r.audioAssets[i];if(!data||!data->stream)continue;
            const auto& c=r.mediaClips[i];if(c.muted)continue;
            const auto elapsed=now-r.mediaWindow.start[i];
            if(elapsed>=c.duration||elapsed+lead<=0)continue;
            const auto frame=audioSourceFrame(c,jmax(0.,elapsed),data->sampleRate);
            if(frame<0||frame>=data->frames())continue;
            auto& cache=*data->stream;
            const int step=c.reversed?-1:1;
            const bool found=cache.request((int)frame,step);
            if(urgent&&elapsed>=-maximumBlock/sampleRate){
                const double tail=jmin(c.duration-1./data->sampleRate,elapsed+maximumBlock/sampleRate);
                const auto last=audioSourceFrame(c,jmax(0.,tail),data->sampleRate);
                const bool endReady=last<0||last>=data->frames()||cache.request((int)last,step,0);
                ready=found&&endReady&&ready;
            }
        }
    }
    return ready;
}
bool AudioEngine::samplesReady()const noexcept{
    for(auto& runtime:runtimes){
        if(!runtime->timing.running)continue;
        if(!sampleHeadsReady(runtime->proc.get()))return false;
        if(runtime->stack)for(auto& v:runtime->stack->voices)if(!sampleHeadsReady(v.processor.get()))return false;
    }
    return true;
}
bool AudioEngine::waitForStreamData(int ms){
    const auto limit=Time::getMillisecondCounterHiRes()+jmax(0,ms);
    do{
        {const ScopedLock lock(guard);if(requestStreamData(cursor,.2,true))return true;}
        Thread::sleep(2);
    }while(Time::getMillisecondCounterHiRes()<limit);
    return false;
}
int AudioEngine::streamCount()const{
    const ScopedLock lock(assetGuard);std::set<const AudioAsset*> counted;
    for(auto& [key,value]:assets)if(value&&value->stream)counted.insert(value.get());
    return (int)counted.size();
}
bool AudioEngine::thumbnailsPending()const{
    const ScopedLock lock(assetGuard);
    for(auto& [key,data]:assets)if(data&&!data->thumbnailReady())return true;
    return false;
}
void AudioEngine::setPlaying(bool v) {
    const ScopedLock lock(guard);playing=v;pdcReposition=true;resetPending=true;chasePending=v;
    waitingForStream=v&&streamsPresent&&!offline&&!rendering;
    waitingForSamples=playing&&!offline&&!rendering;
    primingFrames=0;
    if(waitingForStream)requestStreamData(cursor,.2,true);
}
void AudioEngine::seek(double b) {
    const ScopedLock lock(guard);
    if(recordActive||taking)return; // A take must remain on the original timebase.
    outputProtection.reset();
    // Explicit seeks must not replay a previous section's auxiliary returns.
    for(auto& bus:alignment->buses)bus.reset();
    sendReverb.reset();
    for(size_t i=0;i<runtimes.size();++i){
        auto& r=*runtimes[i];auto& t=project.tracks[i];
        r.echoes.reset();r.reverb.reset();r.clearEq();
        r.colour.reset();r.stereo.reset();
        r.strip.update(t,sampleRate,true);if(r.stack)r.stack->update(t,true);
    }
    loopIteration=0;transportBeat22=-1;cursor=jmax(0.,b); positionBeat=cursor; pdcReposition=true; resetPending=chasePending=true;
    waitingForStream=streamsPresent&&!offline&&!rendering;
    waitingForSamples=playing&&!offline&&!rendering;
    primingFrames=0;
    if(waitingForStream)requestStreamData(cursor,.2,true);
}
void AudioEngine::preview(int ti,int pitch,float velocity) {
    const ScopedLock lock(guard); if(ti<0||ti>=(int)runtimes.size()) return;
    auto& r=*runtimes[(size_t)ti];
    if(r.previewPitch>=0) r.pending.addEvent(MidiMessage::noteOff(1,r.previewPitch),0);
    r.previewPitch=pitch; r.previewRemaining=(int)(sampleRate*.45); r.pending.addEvent(MidiMessage::noteOn(1,pitch,velocity),0);
}
bool AudioEngine::layerReady(int i)const{
    const ScopedLock lock(guard);
    if(!isPositiveAndBelow(i,(int)runtimes.size()))return false;
    auto* stack=runtimes[(size_t)i]->stack.get();
    return stack&&stack->ready;
}
// The editor asks for these many times a second. Project changes also hold the
// configuration guard, so there is no need to take the lock of the audio callback.
AudioProcessor* AudioEngine::processor(int i) { const ScopedLock lock(configurationGuard); return i>=0&&i<(int)runtimes.size()&&!runtimes[(size_t)i]->failed?runtimes[(size_t)i]->proc.get():nullptr; }
Optional<AudioPlayHead::PositionInfo> AudioEngine::getPosition() const {
    PositionInfo p; p.setBpm(project.tempoAt(cursor)); auto meter=project.meterAt(cursor);p.setTimeSignature(TimeSignature{meter.numerator,meter.denominator});
    p.setPpqPosition(cursor); p.setPpqPositionOfLastBarStart(project.barStart(cursor));
    p.setTimeInSeconds(project.secondsAt(cursor)); p.setTimeInSamples((int64_t)(project.secondsAt(cursor)*sampleRate));
    p.setIsPlaying(playing.load()); const bool pat=!offline&&!rendering&&!patternRange.isEmpty();
    if(recordActive){
        p.setIsLooping(recordPlan.repeated());
        p.setLoopPoints(LoopPoints{recordPlan.start,recordPlan.end});
        return p;
    }
    p.setIsLooping(pat||project.loop); p.setLoopPoints(LoopPoints{pat?patternRange.getStart():project.loopStart,pat?patternRange.getEnd():project.loopEnd}); return p;
}
void AudioEngine::renderSegment(AudioBuffer<float>& out,int offset,int samples) {
    const double deadline=Time::getMillisecondCounterHiRes()+samples*850./sampleRate;
    const bool parallel=parallelSamples22.load(std::memory_order_relaxed)&&runtimes.size()>=4&&samples>=64;
    const double bpm=project.tempoAt(cursor),bps=bpm/(60*sampleRate);
    // Share the exact half-open window of the transport. The old tempo
    // still determines positions within this segment, but it must not
    // determine which events belong to the first frame of the next one.
    const auto eventEnd=playing&&!draining
        ?project.beatAtSeconds(transportOrigin22+(transportFrames22+samples)/sampleRate)
        :cursor+samples*bps;
    const bool compare=referenceMonitor->paired;
    const bool reference=project.listenReference&&!referenceMonitor->session;
    if(compare)referenceMonitor->second.clear(0,samples);
    const double mixBeat=draining?jmax(0.,renderStopBeat-1.e-9):cursor;
    const double mixBps=playing&&!draining?bps:0.;
    // Negative offsets refer to samples in earlier process calls.
    const auto beatAt=[&](int offsetSamples) noexcept {
        return offsetSamples>=0?mixBeat+offsetSamples*mixBps:alignment->beatHistory.previous(-offsetSamples);
    };
    if(resetPending&&!playing){
        for(auto& b:alignment->buses)b.reset();
        sendReverb.reset();
    }
    const bool normal=!preFader&&!reference;
    // A loop wrap keeps tails ringing, so the filters and compressors go on too.
    const bool cut=resetPending&&!loopWrapped;
    if(cut)cues12->clear();
    if(cut || !normal || stemOutput>=0)masterParametric.reset();
    const BusRouting routing=alignment->route(project);
    const bool soloBus=normal&&routing.solo;
    const int meterIndex=offline?-1:layerMonitor.load(std::memory_order_relaxed);
    float measured[4]{};
    sendBuffer.clear(0,samples);
    for(auto& b:busAudio)b.clear(0,samples);
    std::array<pdc::Stereo,limits21::buses> busGains{};
    for(int k=0;k<limits21::buses;++k){
        const auto gain=project.busMute[k]||(soloBus&&!routing.pass[k])?0.f:project.busLevels[k];
        const auto pan=project.busPan[k];
        busGains[k]={gain*jmin(1.f,1.f-pan),gain*jmin(1.f,1.f+pan)};
    }
    // The same with the curves of a bus.
    const auto busGain=[&](int k,double beat)->pdc::Stereo {
        const int row=alignment->busRow[(size_t)k];
        const auto fixed=busGains[(size_t)k];
        if(row<0||project.busMute[(size_t)k]||(soloBus&&!routing.pass[(size_t)k]))return fixed;
        const auto& lanes=runtimes[(size_t)row]->lanes;
        if(!lanes[automation::level]&&!lanes[automation::pan])return fixed;
        const auto& t=project.tracks[(size_t)row];
        const float gain=lanes[automation::level]?automation::at(t,automation::level,beat,t.gain):t.gain;
        const float pan=lanes[automation::pan]?automation::at(t,automation::pan,beat,t.pan):t.pan;
        return {gain*jmin(1.f,1.f-pan),gain*jmin(1.f,1.f+pan)};
    };
    // Solo on a bus silences the reverb of the tracks, but not what the bus itself sends there.
    bool busRoom=false;
    if(soloBus&&alignment->strips)for(int k=0;k<limits21::buses;++k)
        if(const int row=alignment->busRow[(size_t)k];row>=0&&routing.audible(k)&&!project.busMute[(size_t)k]){
            const auto& t=project.tracks[(size_t)row];
            busRoom|=!t.reverbMute&&(t.send>0||runtimes[(size_t)row]->lanes[automation::send]);
        }
    const bool toRoom=!busRoom;
    // A track with layers is several synths. Each one is a job of its own.
    auto renderLayer=[&](size_t job){runtimes[job/4]->stack->renderVoice(job%4,samples);};
    for(size_t i=0;i<runtimes.size();++i) {
        auto& r=*runtimes[i]; const auto& t=project.tracks[i];
        const bool audible=r.timing.running;
        const auto& playback=r.playbackTrack.clips.empty()?t:r.playbackTrack;
        r.midi.clear();
        // Vial answers All Sound Off by clearing seconds of delay and reverb memory, too
        // slowly for the middle of a song. At a loop wrap it gets softCut() instead, which
        // releases all its voices, even with the pedal down. Other plug-ins may need the
        // original to end held notes, and the sampler to restore its articulation.
        const bool soft=resetPending&&!cut&&!r.missed&&(audible||!r.wasAudible);
        r.rings=soft&&(r.vial||r.kind=="drumsampler"||(r.stack&&r.stack->hasVial));
        if(r.kitParent>=0)r.rings=runtimes[(size_t)r.kitParent]->rings;
        if(r.bus>=0)r.rings=soft;
        // Nothing but the keyboard sounds during a count-in. An early first note goes on.
        const bool entry=takeEntry&&liveTarget==(int)i&&audible;
        if((resetPending&&!entry) || r.missed || (r.wasAudible && !audible)) {
            r.midi.addEvent(MidiMessage::allNotesOff(1),0);r.midi.addEvent(MidiMessage::allSoundOff(1),0);
            mpe22::reset(r.midi,r.previousZone22,true);
            r.expression.release(r.midi,r.expression.owned);r.expression.owned.reset();
            if(r.pending.isEmpty())r.previewPitch=-1;
        }
        const bool becameAudible=audible&&!r.wasAudible;r.wasAudible=audible;r.startsNow=becameAudible;
        const bool layerChase=r.stack&&r.stack->justAdded&&r.timing.running;
        if(layerChase){
            r.stack->justAdded=false;
            if(!resetPending&&!chasePending&&!becameAudible){
                r.midi.addEvent(MidiMessage::controllerEvent(1,64,0),0);
                r.midi.addEvent(MidiMessage::allNotesOff(1),0);r.active.fill(0);
            }
        }
        const bool chase=chasePending||becameAudible||r.missed||layerChase;
        if(resetPending||!audible||r.missed)r.active.fill(0);
        if((resetPending&&!r.rings) || r.missed || becameAudible) r.dynamics.reset();
        if(r.missed || becameAudible || (resetPending&&!playing))r.clearEq();
        if((resetPending&&!r.rings) || r.missed || becameAudible || !r.timing.active || preFader)r.parametric.reset();
        if((resetPending&&!playing)||r.missed||becameAudible||!r.timing.active||preFader){r.colour.reset();r.stereo.reset();}
        if(draining&&releaseAtEnd&&audible) {
            // Release only what was held on the rendered side of the cut. Keep
            // processing the chain so the last latent samples can still emerge.
            r.midi.addEvent(MidiMessage::controllerEvent(1,64,0),0);
            for(int k=0;k<128;++k)if(r.active[k]>0)r.midi.addEvent(MidiMessage::noteOff(1,k),0);
            mpe22::reset(r.midi,r.previousZone22,false);
            r.midi.addEvent(MidiMessage::allNotesOff(1),0);
        }
        if(playing&&audible&&!draining){
            // A member may have changed owner while the transport was running.
            // Reset only the old lower zone and chase held members individually.
            if(r.members22||r.previousZone22){
                if((chase||r.reconcile)&&!resetPending&&!r.missed)mpe22::reset(r.midi,r.previousZone22,false);
                if(chase||r.members22!=r.previousZone22)
                    mpe22::configure(r.members22,[&](const auto& m){r.midi.addEvent(m,0);});
                r.previousZone22=r.members22;
            }
            if(r.reconcile&&!chase) {
                std::array<int,128> wanted{};
                for(const auto& c:playback.clips)for(const auto& n:c.notes)
                    if(playsNote(t,c,n,loopIteration)&&c.start+n.start<cursor && c.start+n.start+n.length>cursor){
                        if(r.members22&&mpe22::member(n.mpe)){
                            mpe22::chase(n,cursor-c.start-n.start,[&](const auto& m){r.midi.addEvent(m,0);});
                            r.midi.addEvent(MidiMessage::noteOn(n.mpe,n.pitch,n.velocity),0);
                        }else if(++wanted[n.pitch]>r.active[n.pitch]){
                            if(r.layeredPan()){notePan::append(r.midi,n,0);notePan::turn(r.midi,n,0,loopIteration);}
                            r.midi.addEvent(MidiMessage::noteOn(1,n.pitch,n.velocity),0);
                        }
                    }
                for(int k=0;k<128;++k)for(int excess=r.active[k]-wanted[k];excess>0;--excess)r.midi.addEvent(MidiMessage::noteOff(1,k),0);
            }
            const bool nativePedal=!t.gatePedal;
            RoutedExpression::Flags retired;
            if(r.reconcile||chase){
                retired=r.expression.owned;
                r.expression.owned.reset();
            }
            const auto emit=[&](const MidiControl& e,int sample){
                if(sample==0)retired[(size_t)e.controller]=false;
                r.expression.sent(e.controller,e.value,e.routed);
                r.midi.addEvent(controlMessage(e),sample);
            };
            for(size_t ci=0;ci<t.clips.size();++ci){
                const auto& c=t.clips[ci];if(c.curvesOnly)continue;double local=cursor-c.start;
                if(nativePedal&&local<=c.length+1.e-9&&eventEnd-c.start>c.length+1.e-9&&std::any_of(c.controls.begin(),c.controls.end(),[](auto e){return e.controller==64&&e.value>=64;}))
                    r.midi.addEvent(MidiMessage::controllerEvent(1,64,0),jlimit(0,samples-1,roundToInt((c.length-local)/bps)));
                if(c.start>=eventEnd-1.e-9||local>=c.length)continue;
                auto first=std::lower_bound(c.controls.begin(),c.controls.end(),local-1.e-9,[](const MidiControl& e,double b){return e.beat<b;});
                if(chase||r.reconcile){
                    std::array<int,131> last;last.fill(-1);
                    std::bitset<131> fromRoute;
                    for(auto it=c.controls.begin();it!=first;++it)if(it->controller<131&&!isMixController(it->controller)&&!(it->controller>=120&&it->controller<=127)){
                        last[it->controller]=it->value;fromRoute[(size_t)it->controller]=it->routed;
                    }
                    if(nativePedal&&last[64]<0)last[64]=0;
                    if(t.instrument=="gm"&&last[130]<0)last[130]=t.gmProgram;
                    if(last[128]<0&&(t.instrument=="gm"||std::any_of(c.controls.begin(),c.controls.end(),[](const auto& e){return e.controller==128;})))last[128]=8192;
                    for(int k=0;k<131;++k)if(last[k]>=0&&(nativePedal||k!=64))emit({0,k,last[k],fromRoute[(size_t)k]},0);
                    if(chase&&nativePedal&&last[64]>=64)for(size_t n=0;n<playback.clips[ci].notes.size();++n){
                        const auto& key=playback.clips[ci].notes[n];const auto& held=r.heldTrack.clips.empty()?key:r.heldTrack.clips[ci].notes[n];
                        if(playsNote(t,c,key,loopIteration)&&key.start+key.length<=local && held.start+held.length>local){
                            if(r.layeredPan()){notePan::append(r.midi,key,0);notePan::turn(r.midi,key,0,loopIteration);}
                            const auto& voice=playback.clips[ci].notes[n];
                            int channel=r.members22&&mpe22::member(voice.mpe)?voice.mpe:1;
                            if(channel>1)mpe22::chase(voice,voice.length,[&](const auto& m){r.midi.addEvent(m,0);});
                            r.midi.addEvent(MidiMessage::noteOn(channel,key.pitch,key.velocity),0);r.midi.addEvent(MidiMessage::noteOff(channel,key.pitch),0);
                        }
                    }
                }
                for(auto it=first;it!=c.controls.end()&&it->beat<eventEnd-c.start-1.e-9&&c.start+it->beat<renderStopBeat-1.e-9;++it){
                    if(it->controller>=1024||isMixController(it->controller)||(it->controller==64&&!nativePedal))continue;
                    emit(*it,jlimit(0,samples-1,roundToInt((it->beat-local)/bps)));
                }
            }
            scheduleUntil27(playback,cursor,eventEnd,samples,bps,chase,r.midi,r.switchKeys,renderStopBeat,
                     r.layeredPan(),r.stack&&r.stack->tagReleases,loopIteration,&r.noteIndex);
            if(chase||r.reconcile){
                // Poly pressure belongs after the key-on when seeking into a held note.
                for(auto& c:t.clips){
                    const double local=cursor-c.start;
                    if(local<=0||local>=c.length)continue;
                    std::array<const MidiControl*,128> pressure{};
                    for(auto& e:c.controls){
                        if(e.beat>=local-1.e-9)break;
                        if(e.controller>=131&&e.controller<=258)pressure[e.controller-131]=&e;
                    }
                    for(const auto* event:pressure)if(event)emit(*event,0);
                }
                r.expression.release(r.midi,retired);
            }
        }
        const bool rejoin=taking&&!takeRange.isEmpty()&&(resetPending||chasePending||r.reconcile);
        r.reconcile=false;
        for(auto event:r.midi){const auto m=event.getMessage();if(m.getChannel()!=1)continue;if(m.isNoteOn())++r.active[m.getNoteNumber()];else if(m.isNoteOff())r.active[m.getNoteNumber()]=jmax(0,r.active[m.getNoteNumber()]-1);}
        r.midi.addEvents(r.pending,0,-1,0); r.pending.clear();
        if(r.previewPitch>=0) {
            if(r.previewRemaining<samples) { r.midi.addEvent(MidiMessage::noteOff(1,r.previewPitch),jmax(0,r.previewRemaining)); r.previewPitch=-1; }
            else r.previewRemaining-=samples;
        }
        // The part has just set its own pedal and bend. The player still holds these.
        if(rejoin&&liveTarget==(int)i&&audible)for(size_t k=0;k<takeHolds.size();++k)
            if(takeLive[k]!=(takeHolds[k]==128?8192:0))r.midi.addEvent(controlMessage({0,takeHolds[k],takeLive[k]}),0);
        if(liveTarget==(int)i && audible)r.midi.addEvents(liveEvents,offset-liveOffset,samples,liveOffset-offset);
        sound25::shape(r.midi,t.velocityCurve25,r.switchKeys);
        if(r.proc&&!r.failed&&playing&&!draining)for(const auto& [param,points]:r.automation)if(param<r.proc->getParameters().size()){
            auto it=std::upper_bound(points.begin(),points.end(),cursor,[](double beat,const MidiControl& e){return beat<e.beat;});
            if(it!=points.begin())r.proc->getParameters()[param]->setValue(curveAt(r.curves,param+1024,cursor,(float)std::prev(it)->value)/16383.f);
        }
        if(r.stack&&(!offline||audible)){
            r.stack->keepTails=soft;r.stack->live=!offline;
            r.stackFaults=r.stack->faults();
            r.stack->begin(r.midi,r.switchKeys,r.nativePan);
            for(size_t k=0;k<r.stack->voices.size();++k)
                if(!parallel||!r.stack->voices[k].processor||!alignment->samplePool.channel(renderLayer,(int)(i*4+k)))
                    renderLayer(i*4+k);
        }
        r.fading=r.vial&&(!offline||audible)&&LayerEngine::sparing(r.midi,r.released,soft,!offline,r.sounded);
        // Keep cymbal and other one-shot tails across ordinary loop wraps.
        // Hard stop, seek and mute continue to deliver All Sound Off.
        if(soft&&r.kind=="drumsampler")LayerEngine::sparing(r.midi,r.released,true,false,r.sounded);
        // Process a multi-out instrument once, before any strip can consume
        // it. Only channels 1/2 enter the parent strip. Extra channels stay
        // raw even if the user moves a return above the parent in Playlist.
        if(r.routedSource){
            AudioBuffer<float> raw(r.scratch.getArrayOfWritePointers(),r.scratch.getNumChannels(),samples);
            raw.clear();
            if(!r.failed&&r.proc&&(!offline||audible)){
                if(!guardedProcess(*r.proc,raw,r.midi,r.failed,&r.meter25))pluginFault=true;
                bool valid=true;
                for(int ch=2;valid&&ch<jmin(raw.getNumChannels(),32);++ch){
                    const auto* p=raw.getReadPointer(ch);
                    for(int j=0;j<samples;++j)if(!std::isfinite(p[j])){valid=false;break;}
                }
                if(!valid){raw.clear();r.failed=true;pluginFault=true;}
            }
        }
        r.inPool=parallel&&r.proc&&!r.failed&&!r.routedSource&&(r.nativePan||r.kind=="sana"||isolate22::remote23(r.proc.get()))&&(audible||!offline)&&
            alignment->samplePool.submit(*r.proc,r.scratch,r.midi,r.failed,samples,&r.meter25);
        r.submitted=false;
        if(r.worker && (!r.midi.isEmpty()||r.quietFrames<sampleRate||r.missed||famiPreviewPending(r.proc.get()))){
            r.submitted=r.worker->submit(r.midi,samples,getPosition());
            if(!r.submitted){r.missed=true;++dropouts;}
        }
    }
    parallelChannels22.store(alignment->samplePool.render(),std::memory_order_relaxed);
    const double mediaNow=transportOrigin22+transportFrames22/sampleRate;
    auto prepareSource=[&](size_t i){
        auto& r=*runtimes[i];const auto& t=project.tracks[i];
        const bool audible=r.timing.running;
        if(offline&&!audible){if(i<limits21::rows)trackPeaks[i]=0;return;}
        const bool becameAudible=r.startsNow;
        if(r.stack){
            r.stack->finish(samples,r.timing.source,(int)i==meterIndex?measured+1:nullptr);
            if(r.stack->faults()>r.stackFaults)pluginFault=true;
        }
        AudioBuffer<float> block(r.scratch.getArrayOfWritePointers(),r.routedSource?2:r.scratch.getNumChannels(),samples);
        if(!r.routedSource&&!r.inPool)block.clear();
        if(r.inPool&&r.failed)pluginFault=true;
        if(r.worker){
            if(r.submitted){
                r.missed=!r.worker->collect(block,deadline)||!famiRenderHealthy(r.proc.get());
                if(r.missed){++dropouts;if(!famiRenderHealthy(r.proc.get()))pluginFault=true;}
                else r.quietFrames=block.getMagnitude(0,samples)<.000001f?jmin((int)sampleRate*2,r.quietFrames+samples):0;
            }
        }else if(!r.inPool&&r.proc&&!r.failed&&!r.routedSource){
            if(r.kind=="vst3"||r.kind=="sana"){
                if(!guardedProcess(*r.proc,block,r.midi,r.failed,&r.meter25))pluginFault=true;
            }else {
                const auto start=Time::getHighResolutionTicks();
                r.proc->processBlock(block,r.midi);r.meter25.finish(start,samples);
            }
        }
        if(r.vial&&!r.sounded&&!r.fading)r.sounded=LayerEngine::audible(block,samples);
        if(r.outputSource>=0){
            const auto& src=runtimes[(size_t)r.outputSource]->scratch;
            const int pair=r.kitParent>=0?t.kitPair:t.outputPair;
            for(int ch=0;ch<2;++ch)block.copyFrom(ch,0,src,pair*2+ch,0,samples);
        }
        // Pad -> channel -> kit. The kit's own Layers, inserts and fader follow once.
        if(r.kitCount&&r.kitDelay){
            if(r.innerSolo)block.clear();
            pdc::alignStereo(*r.kitDelay,block,r.kitLatency);
            for(int k=0;k<r.kitCount;++k){
                auto& c=*runtimes[(size_t)(r.kitFirst+k)];const auto& ct=project.tracks[(size_t)(r.kitFirst+k)];
                if(!c.timing.running||(!c.timing.active&&(ct.mute||(r.innerSolo&&!ct.solo))))continue;
                const float gains[]{ct.gain*jmin(1.f,1.f-ct.pan),ct.gain*jmin(1.f,1.f+ct.pan)};
                const int wait=r.kitLatency-c.timing.total;
                if(wait<=0){for(int ch=0;ch<2;++ch)block.addFrom(ch,0,c.scratch,ch,0,samples,gains[ch]);continue;}
                const auto* a=c.scratch.getReadPointer(0);const auto* b=c.scratch.getReadPointer(1);
                auto* left=block.getWritePointer(0);auto* right=block.getWritePointer(1);
                for(int n=0;n<samples;++n){
                    const auto v=c.inputDelay.push({a[n],b[n]},wait);
                    left[n]+=v.left*gains[0];right[n]+=v.right*gains[1];
                }
            }
        }
        if(r.proc||r.stack)r.strip.apply(block,r.innerSolo?nullptr:r.stack.get(),(int)i==meterIndex?measured:nullptr);
        if((int)i==meterIndex&&audible&&meterIndex==layerMonitor.load(std::memory_order_relaxed)){
            for(int k=0;k<4;++k){
                auto& peak=layerPeaks[k];
                if(measured[k]>peak.load(std::memory_order_relaxed))
                    peak.store(measured[k],std::memory_order_relaxed);
            }
        }
        // A track can contain both an instrument and imported audio. Align
        // the media to the instrument before metering, inserts and sends.
        auto& timing=r.timing;
        const bool alignMedia=timing.source>0&&timing.media&&!r.mediaClips.empty();
        AudioBuffer<float> media(alignment->media.getArrayOfWritePointers(),2,samples);
        auto& destination=alignMedia?media:block;
        if(alignMedia)media.clear();
        const auto [firstMedia,pastMedia]=r.mediaWindow.range(mediaNow,samples/sampleRate);
        if(playing && audible && !draining) for(size_t ci=firstMedia;ci<pastMedia;++ci) {
            const auto& data=r.audioAssets[ci];if(!data)continue;const auto& c=r.mediaClips[ci];if(c.muted)continue;
            // One origin and integral elapsed frames keep sample and filter
            // phase identical across live and offline callback partitions.
            const double frameOrigin=(transportOrigin22-r.mediaWindow.start[ci])*sampleRate;
            const double relative=frameOrigin+transportFrames22;
            if(relative>=c.duration*sampleRate||relative+samples<=0)continue;
            const auto atFrame=[&](int n){return (frameOrigin+(transportFrames22+n))/sampleRate;};
            if(data->stream){
                const bool nonRealtime=rendering||offline.load();
                AudioStream19::Window view;
                const auto* kernel=r.filters[ci].get();
                bool miss=false;
                for(int n=0;n<samples;++n){
                    const double sec=atFrame(n);
                    if(sec<0||sec>=c.duration)continue;
                    const double pos=audioSourceFrame(c,sec,data->sampleRate);
                    if(pos<0||pos>=data->frames())continue;
                    if(!data->stream->acquire((int)pos,view,nonRealtime)){
                        if(nonRealtime)streamFault=true;
                        miss=true;continue;
                    }
                    const float gain=c.gain*audioFade(c,sec);
                    for(int ch=0;ch<2;++ch)destination.addSample(ch,n,view.sample(ch,pos,kernel)*gain);
                }
                if(miss&&!nonRealtime){++streamUnderflows;++dropouts;}
                continue;
            }
            for(int n=0;n<samples;++n){const double sec=atFrame(n);if(sec<0||sec>=c.duration)continue;
                const double pos=audioSourceFrame(c,sec,data->sampleRate);const int a=(int)pos;const float frac=(float)(pos-a);if(a<0||a>=data->samples.getNumSamples())continue;
                const float fade=audioFade(c,sec);
                for(int ch=0;ch<2;++ch){auto* src=data->samples.getReadPointer(jmin(ch,data->samples.getNumChannels()-1));const float v=r.filters[ci]?r.filters[ci]->read(src,data->samples.getNumSamples(),pos):src[a]+(src[jmin(a+1,data->samples.getNumSamples()-1)]-src[a])*frac;destination.addSample(ch,n,v*c.gain*fade);}
            }
        }
        if(alignMedia){
            pdc::alignStereo(*timing.media,media,timing.source);
            for(int ch=0;ch<2;++ch)block.addFrom(ch,0,media,ch,0,samples);
        }
        mixRanges(r.mix,mixBeat,samples,mixBps,[&](int start,int count,const MidiMixPoint& state){if(preFader)return;
            if(((resetPending&&!r.rings)||becameAudible)&&start==0)r.volumeRamp.setCurrentAndTargetValue(state.gain);
            if(r.curves.count(7)||r.curves.count(11)){
                for(int k=start;k<start+count;++k){
                    double at=mixBeat+k*mixBps;float v=curveAt(r.curves,7,at,state.volume*127)*curveAt(r.curves,11,at,state.expression*127)/(127.f*127);
                    const auto gain=timing.source?timing.level.push(v*v,timing.source):v*v;
                    for(int ch=0;ch<block.getNumChannels();++ch)block.getWritePointer(ch)[k]*=gain;
                }
                return;
            }
            r.volumeRamp.setTargetValue(state.gain);
            if(!timing.source&&!r.volumeRamp.isSmoothing()){block.applyGain(start,count,state.gain);return;}
            for(int k=start;k<start+count;++k){
                float gain=r.volumeRamp.getNextValue();
                if(timing.source)gain=timing.level.push(gain,timing.source);
                for(int ch=0;ch<block.getNumChannels();++ch)block.getWritePointer(ch)[k]*=gain;
            }});
        if(timing.sourceFlush>0){
            const auto n=jmin(samples,timing.sourceFlush);
            block.clear(0,n);timing.sourceFlush-=n;
        }
        if(timing.needKey&&r.kitParent<0)r.captureTap(samples);
    };

    // Now every pre-FX source is ready, even for destinations above it.
    // A track may be running solely as a detector in a solo or stem render.
    const int eqSource23=trackMonitor->source.load(std::memory_order_relaxed);
    auto processStrip=[&](size_t i){
        auto& r=*runtimes[i];const auto& t=project.tracks[i];auto& timing=r.timing;
        const bool channel=r.kitParent>=0,active=channel?timing.running:timing.active,dry=preFader&&!channel;
        if(!active||t.fxBypass||dry){
            clearBlend23(r.rack);r.echoes.reset();r.reverb.reset();
            for(size_t k=0;k<r.rack.size()&&k<r.fxLanes.size();++k)
                if(r.rack[k].healthy())for(auto& lane:r.fxLanes[k])if(lane.driven)
                    lane.apply(t,*r.rack[k].plugin,0,false);
        }
        if(!timing.active&&i<limits21::rows){trackPeaks[i]=0;reductions[i]=0;}
        if(!active){
            return;
        }

        AudioBuffer<float> block(r.scratch.getArrayOfWritePointers(),2,samples);
        if(timing.input>timing.source)pdc::alignStereo(r.inputDelay,block,timing.input-timing.source);
        if(!t.fxBypass&&!dry){
            AudioBuffer<float> key(r.detector23.getArrayOfWritePointers(),2,samples);
            int keyTime=-1;
            auto getKey=[&](int at)->const AudioBuffer<float>&{
                if(keyTime==at)return key;
                keyTime=at;
                key.clear();
                for(const int input:r.keys){
                    if(input<0)break;
                    auto& source=*runtimes[input];
                    if(!source.timing.needKey)continue;
                    const auto& sourceTrack=project.tracks[input];
                    AudioBuffer<float> part(r.part23.getArrayOfWritePointers(),2,samples);
                    const int lag=jlimit(0,pdc::limit,at-(source.kitParent>=0?source.timing.total:source.timing.source));
                    const bool keyMoves=r.lanes[automation::keyTrim];
                    const bool postMoves=t.sidechainPost&&source.lanes[automation::level];
                    const auto gain=Decibels::decibelsToGain(t.sidechainDb)*(t.sidechainPost?sourceTrack.gain:1.f);
                    if(!keyMoves&&!postMoves)source.readTap(part,lag,gain);
                    else{
                        source.readTap(part,lag,1.f);
                        for(int j=0;j<samples;++j){
                            const double when=beatAt(j-at);
                            const auto trim=keyMoves?automation::at(t,automation::keyTrim,when,t.sidechainDb):t.sidechainDb;
                            const auto volume=postMoves?automation::at(sourceTrack,automation::level,when,sourceTrack.gain):sourceTrack.gain;
                            const float scalar=Decibels::decibelsToGain(trim)*(t.sidechainPost?volume:1.f);
                            for(int ch=0;ch<2;++ch)part.getWritePointer(ch)[j]*=scalar;
                        }
                    }
                    for(int ch=0;ch<2;++ch)key.addFrom(ch,0,part,ch,0,samples);
                }
                return key;
            };

            MidiBuffer empty;
            const AudioBuffer<float> silence;
            renderInserts23(r.rack,t.inserts,timing.inserts,block,timing.input,[&](size_t k,AudioBuffer<float>& block,int arrival,bool bypass){
                empty.clear();
                auto& slot=r.rack[k];
                if(bypass){
                    for(auto& lane:r.fxLanes[k])if(lane.driven)lane.apply(t,*slot.plugin,0,false);
                    return;
                }
                const auto& aux=slot.sidechainChannels>0?getKey(arrival):silence;
                auto& lanes=r.fxLanes[k];
                if(lanes.empty()){processInsert(slot,block,aux,empty);if(!slot.healthy())pluginFault=true;}
                else {
                    // Split only the automated insert, with matching offsets on
                    // both its main and sidechain inputs. No host allocation.
                    for(int pos=0;pos<samples;pos+=64){
                        const auto n=jmin(64,samples-pos);
                        for(auto& lane:lanes)lane.apply(t,*slot.plugin,beatAt(pos-arrival),playing||draining);
                        AudioBuffer<float> sub(block.getArrayOfWritePointers(),2,pos,n);
                        empty.clear();
                        if(slot.sidechainChannels>0){
                            AudioBuffer<float> keySub(key.getArrayOfWritePointers(),2,pos,n);
                            processInsert(slot,sub,keySub,empty);
                        }else processInsert(slot,sub,silence,empty);
                        if(!slot.healthy()){pluginFault=true;break;}
                    }
                }
            });
            if(r.lastLow!=0||r.lastMid!=0||r.lastHigh!=0)
                for(int ch=0;ch<2;++ch)for(auto& filter:r.eq[ch])filter.processSamples(block.getWritePointer(ch),samples);
            r.parametric.process(block,t.parametricEq,sampleRate);
            if(!rendering&&(int)i==eqSource23)trackMonitor->push(block,(int)i,sampleRate);
            const bool external=t.sidechainComp&&t.sidechainId.isNotEmpty()&&!reference&&!t.reference;
            const auto* detectorInput=external?&getKey(timing.total):nullptr;
            const bool dynamicFx=r.lanes[automation::highPass]||r.lanes[automation::threshold]
                ||r.lanes[automation::makeup]||r.lanes[automation::reverb]
                ||r.lanes[automation::cutoff]||r.lanes[automation::resonance]||r.lanes[automation::drive]
                ||r.lanes[automation::crushMix]||r.lanes[automation::chorusMix]
                ||r.lanes[automation::stereoWidth]||r.lanes[automation::outputTrim];
            const bool runDelay=(t.delayMix>0||r.lanes[automation::delayMix]||r.echoes.fadingOut25())&&r.echoes.begin(t.delayBeats,bpm);
            // Native effects read automation at a maximum interval of 32 frames.
            // Plug-ins still receive full device blocks, and all fader/send
            // paths are evaluated at the individual audio sample.
            for(int start=0;start<samples;){
                const int count=dynamicFx?jmin(32,samples-start):samples;
                const double when=beatAt(start-timing.total);
                const auto fx=[&](int target,float manual) noexcept {
                    return r.lanes[(size_t)target]?automation::at(t,target,when,manual):manual;
                };
                AudioBuffer<float> chunk(block.getArrayOfWritePointers(),2,start,count);
                AudioBuffer<float> control(key.getArrayOfWritePointers(),2,start,count);
                r.dynamics.process(chunk,t,detectorInput?&control:nullptr,fx(automation::highPass,t.highPassHz),
                                   fx(automation::threshold,t.compressorThreshold),fx(automation::makeup,t.makeupDb));
                auto colour=t.colourFx;
                if(dynamicFx){
                    colour.cutoff=fx(automation::cutoff,colour.cutoff);
                    colour.resonance=fx(automation::resonance,colour.resonance);
                    colour.drive=fx(automation::drive,colour.drive);
                    colour.crushMix=fx(automation::crushMix,colour.crushMix);
                    colour.chorusMix=fx(automation::chorusMix,colour.chorusMix);
                }
                r.colour.process(chunk,colour);
                if(runDelay){
                    auto* left=chunk.getWritePointer(0);
                    auto* right=chunk.getWritePointer(1);
                    for(int n=0;n<count;++n){
                        const float amount=r.lanes[automation::delayMix]
                            ?automation::at(t,automation::delayMix,beatAt(start+n-timing.total),t.delayMix):t.delayMix;
                        r.echoes.process(left[n],right[n],amount);
                    }
                }
                r.reverb.process(chunk,fx(automation::reverb,t.space));
                auto stereo=t.stereo;
                stereo.width=fx(automation::stereoWidth,stereo.width);
                stereo.trimDb=fx(automation::outputTrim,stereo.trimDb);
                r.stereo.process(chunk,stereo);
                start+=count;
            }
        }
        if(timing.flush>0) {
            const auto discard=jmin(samples,timing.flush);
            block.clear(0,discard);timing.flush-=discard;
        }
    };
    // Channels of a kit come first: the kit sums them before its own strip, and a
    // detector hears a channel after its effects.
    for(size_t i=0;i<runtimes.size();++i)if(runtimes[i]->kitParent>=0){
        prepareSource(i);
        processStrip(i);
        if(runtimes[i]->timing.needKey)runtimes[i]->captureTap(samples);
    }
    for(size_t i=0;i<runtimes.size();++i)if(runtimes[i]->kitParent<0&&runtimes[i]->bus<0)prepareSource(i);
    for(size_t i=0;i<runtimes.size();++i){
        auto& r=*runtimes[i];
        if(r.kitParent>=0||r.bus>=0)continue;
        const auto& track=project.tracks[i];
        const bool fxWork=!r.rack.empty()||track.space>0||track.delayMix>0||track.colourFx.active()||
            track.highPassHz>0||track.compressorThreshold<0||r.lanes.any()||r.lastLow||r.lastMid||r.lastHigh;
        if(parallel&&fxWork&&r.workerSafe23&&r.timing.active&&!preFader&&!track.fxBypass&&
           alignment->samplePool.channel(processStrip,(int)i))continue;
        processStrip(i);
    }
    parallelEffects23.store(alignment->samplePool.render(),std::memory_order_relaxed);
    for(size_t i=0;i<runtimes.size();++i){
        auto& r=*runtimes[i];const auto& t=project.tracks[i];auto& timing=r.timing;
        if(!timing.active||r.bus>=0)continue;
        const bool becameAudible=r.startsNow;
        AudioBuffer<float> block(r.scratch.getArrayOfWritePointers(),2,samples);
        if(cues12->open&&normal)cues12->add(i,block,samples,jmax(0,latencySamples()-timing.total));
        float trackPeak=0;
        {
            mixRanges(r.mix,mixBeat,samples,mixBps,[&](int start,int count,const MidiMixPoint& state){
                const float target=jlimit(-1.f,1.f,t.pan+state.pan);
                if(((resetPending&&!r.rings)||becameAudible)&&start==0)r.panRamp.setCurrentAndTargetValue(target);
                r.panRamp.setTargetValue(target);
                const bool channel=r.kitParent>=0;
                const bool toReference=compare&&t.reference&&!channel;
                const bool sending=normal&&!(compare&&t.reference);
                const int law=channel?0:project.panLaw;
                const int output=normal&&!toReference&&!t.sendsOnly?jlimit(0,limits21::buses,t.bus):0;
                const bool direct=!channel&&output==0&&(!normal||!t.sendsOnly)&&!soloBus&&(stemOutput<=0);
                const int latency=timing.total+timing.wait;
                const bool ccPan=r.curves.count(10);
                const bool room=toRoom&&!t.reverbMute&&(t.send>0||r.lanes[automation::send]);
                int mask=0;
                if(sending)for(int k=0;k<limits21::buses;++k)
                    if(routing.input[k]&&(output==k+1||(!t.sendMute[k]&&(t.busSends[k]>0||r.lanes[busSendTarget(k)]))))mask|=1<<k;
                // The same for a track that only feeds its buses, sample for sample as below.
                if(sending&&!direct&&!latency&&!ccPan&&!r.panRamp.isSmoothing()
                   &&!r.lanes[automation::pan]&&!r.lanes[automation::level]
                   &&!room){
                    bool steady=true;
                    for(int k=0;k<limits21::buses;++k)steady&=!(mask>>k&1)||!r.lanes[(size_t)busSendTarget(k)];
                    if(steady){
                        float l=(1-target)*.5f,rr=1-l;
                        if(law==3){l=std::sqrt(l);rr=std::sqrt(rr);}
                        else if(law==0){l=jmin(1.f,2*l);rr=jmin(1.f,2*rr);}
                        for(int ch=0;ch<2;++ch){
                            const auto* in=block.getReadPointer(ch,start);
                            const float side=ch==0?l:rr;
                            trackPeak=jmax(trackPeak,block.getMagnitude(ch,start,count)*side*t.gain);
                            for(unsigned active=(unsigned)mask;active;active&=active-1){
                                const int k=std::countr_zero(active);
                                const float routeGain=output==k+1?t.gain:t.busSends[k]*(t.sendPre[k]?1.f:t.gain);
                                auto* sum=busAudio[k].getWritePointer(ch,start);
                                for(int j=0;j<count;++j){const float x=in[j]*side*routeGain;sum[j]+=x;}
                            }
                        }
                        return;
                    }
                }
                // A direct, stationary path has no time-dependent state.
                // Evaluate the pan law once and mix the whole span with SIMD.
                if(direct&&!toReference&&!mask&&!latency&&!ccPan&&!r.panRamp.isSmoothing()
                   &&!r.lanes[automation::pan]&&!r.lanes[automation::level]
                   &&!(normal&&room)){
                    float l=(1-target)*.5f,rr=1-l;
                    if(law==3){l=std::sqrt(l);rr=std::sqrt(rr);}
                    else if(law==0){l=jmin(1.f,2*l);rr=jmin(1.f,2*rr);}
                    if(preFader)l=rr=1;
                    for(int ch=0;ch<2;++ch){
                        const auto gain=(ch==0?l:rr)*(preFader?1.f:t.gain);
                        trackPeak=jmax(trackPeak,block.getMagnitude(ch,start,count)*gain);
                        if(ch<out.getNumChannels())out.addFrom(ch,offset+start,block,ch,start,count,gain);
                    }
                    return;
                }
                for(int j=start;j<start+count;++j){
                    const double beat=mixBeat+j*mixBps;
                    const double routedBeat=beatAt(j-latency);
                    const auto gain=preFader?1.f:r.lanes[automation::level]
                        ?automation::at(t,automation::level,routedBeat,t.gain):t.gain;
                    float pan=r.panRamp.getNextValue();
                    if(ccPan||r.lanes[automation::pan]){
                        float cc=state.pan;
                        if(ccPan){
                            const float v=curveAt(r.curves,10,beat,state.pan<0?64+state.pan*64:64+state.pan*63);
                            cc=(v-64)/(v<64?64:63);
                        }
                        const float base=r.lanes[automation::pan]?automation::at(t,automation::pan,beat,t.pan):t.pan;
                        pan=jlimit(-1.f,1.f,base+cc);
                    }
                    if(timing.total)pan=timing.pan.push(pan,timing.total,pan);
                    float l=(1-pan)*.5f,rr=1-l;
                    if(law==3){l=std::sqrt(l);rr=std::sqrt(rr);}
                    else if(law==0){l=jmin(1.f,2*l);rr=jmin(1.f,2*rr);}
                    if(preFader)l=rr=1;
                    l*=block.getSample(0,j);rr*=block.getSample(1,j);
                    if(timing.wait){
                        const auto pair=timing.output.push({l,rr});
                        l=pair.left;rr=pair.right;
                    }
                    if(toReference) {
                        referenceMonitor->second.addSample(0,j,l*gain);
                        referenceMonitor->second.addSample(1,j,rr*gain);
                    } else if(direct){
                        out.addSample(0,offset+j,l*gain);
                        if(out.getNumChannels()>1)out.addSample(1,offset+j,rr*gain);
                    }
                    for(unsigned active=(unsigned)mask;active;active&=active-1){
                        const int k=std::countr_zero(active);
                        const int targetId=busSendTarget(k);
                        const float amount=r.lanes[(size_t)targetId]
                            ?automation::at(t,targetId,routedBeat,t.busSends[k]):t.busSends[k];
                        const float routeGain=output==k+1?gain:amount*(t.sendPre[k]?1.f:gain);
                        busAudio[k].addSample(0,j,l*routeGain);busAudio[k].addSample(1,j,rr*routeGain);
                    }
                    if(sending&&room){
                        const auto mainLevel=output?busGain(output-1,routedBeat):pdc::Stereo{1,1};
                        const float amount=r.lanes[automation::send]?automation::at(t,automation::send,routedBeat,t.send):t.send;
                        sendBuffer.addSample(0,j,l*amount*(t.reverbPre?1.f:gain*mainLevel.left));
                        sendBuffer.addSample(1,j,rr*amount*(t.reverbPre?1.f:gain*mainLevel.right));
                    }
                    trackPeak=jmax(trackPeak,gain*jmax(std::abs(l),std::abs(rr)));
                }
            });
        }
        if(i<limits21::rows){
            trackPeaks[i]=jmax(trackPeak,trackPeaks[i].load()*.85f);
            reductions[i]=t.fxBypass||preFader?0.f:r.dynamics.gainReduction();
        }
    }

    if(normal&&alignment->directDelay.lag){
        auto* l=out.getWritePointer(0,offset);
        auto* r=out.getNumChannels()>1?out.getWritePointer(1,offset):nullptr;
        for(int j=0;j<samples;++j){
            const auto v=alignment->directDelay.push({l[j],r?r[j]:l[j]});
            l[j]=v.left;if(r)r[j]=v.right;
            const auto w=alignment->reverbDelay.push({sendBuffer.getSample(0,j),sendBuffer.getSample(1,j)});
            sendBuffer.setSample(0,j,w.left);sendBuffer.setSample(1,j,w.right);
        }
    }
    const int end=latencySamples()-alignment->masterDelay;
    // One way out of a bus: its Output, a send, or the shared reverb. The destination
    // hears it `at` samples late, and reads the curves of that moment.
    const auto leave=[&](int k,AudioBuffer<float>& to,int first,int at,int target,float amount,bool pre){
        const int row=alignment->busRow[(size_t)k];
        auto* r=row<0?nullptr:runtimes[(size_t)row].get();
        const auto& from=r?r->scratch:busAudio[(size_t)k];
        const int lag=r?at-r->timing.total:0;
        const bool rides=r&&!pre&&r->lanes[automation::level];
        const bool pans=r&&r->lanes[automation::pan];
        const bool moves=r&&target>=0&&r->lanes[(size_t)target];
        if(!lag&&!rides&&!pans&&!moves){
            const float pan=project.busPan[(size_t)k];
            const auto gains=pre?pdc::Stereo{jmin(1.f,1.f-pan),jmin(1.f,1.f+pan)}:busGains[(size_t)k];
            for(int ch=0;ch<jmin(2,to.getNumChannels());++ch)
                if(const float gain=(ch==0?gains.left:gains.right)*amount;gain>0)to.addFrom(ch,first,from,ch,0,samples,gain);
            return;
        }
        const auto& t=project.tracks[(size_t)row];
        const auto* a=from.getReadPointer(0);const auto* b=from.getReadPointer(1);
        for(int j=0;j<samples;++j){
            const auto v=j>=lag?pdc::Stereo{a[j-lag],b[j-lag]}:r->timing.output.line.previous(lag-j);
            const double beat=beatAt(j-at);
            const float level=pre?1.f:rides?automation::at(t,automation::level,beat,t.gain):t.gain;
            const float pan=pans?automation::at(t,automation::pan,beat,t.pan):t.pan;
            const float gain=level*(moves?automation::at(t,target,beat,amount):amount);
            to.addSample(0,first+j,v.left*gain*jmin(1.f,1.f-pan));
            if(to.getNumChannels()>1)to.addSample(1,first+j,v.right*gain*jmin(1.f,1.f+pan));
        }
    };
    if(normal)for(const int step:routing.steps){
        const int k=step%BusRouting::size,row=alignment->busRow[(size_t)k];
        auto* r=row<0?nullptr:runtimes[(size_t)row].get();
        auto& bus=busAudio[(size_t)k];
        if(step<BusRouting::size){
            if(r&&r->entry&&r->entry->lag){
                auto* a=bus.getWritePointer(0);auto* b=bus.getWritePointer(1);
                for(int j=0;j<samples;++j){const auto v=r->entry->push({a[j],b[j]});a[j]=v.left;b[j]=v.right;}
            }
            for(int from=0;from<BusRouting::size;++from){
                if(!(routing.outputs(from)>>k&1)||project.busMute[(size_t)from]||!routing.carries(from,k))continue;
                const int at=r?r->timing.source:0;
                if(routing.next[(size_t)from]==k+1)leave(from,bus,0,at,-1,1.f,false);
                else{
                    const auto& t=project.tracks[(size_t)alignment->busRow[(size_t)from]];
                    if(!t.sendMute[(size_t)k])leave(from,bus,0,at,busSendTarget(k),t.busSends[(size_t)k],t.sendPre[(size_t)k]);
                }
            }
            if(r){
                for(int ch=0;ch<2;++ch)r->scratch.copyFrom(ch,0,bus,ch,0,samples);
                if(r->timing.needKey)r->captureTap(samples);
            }
            continue;
        }
        auto& signal=r?r->scratch:bus;
        alignment->buses[(size_t)k].process(signal,samples,project.busFx[(size_t)k],bpm);
        if(r)processStrip((size_t)row);
        float meter=0;
        if(r||!signal.hasBeenCleared()){
            auto gains=busGains[(size_t)k];
            if(r&&(r->lanes[automation::level]||r->lanes[automation::pan]))gains=busGain(k,beatAt(-r->timing.total));
            meter=jmax(gains.left*signal.getMagnitude(0,0,samples),gains.right*signal.getMagnitude(1,0,samples));
            const bool heard=!project.busMute[(size_t)k]&&routing.audible(k);
            if(heard&&(stemOutput==BusRouting::tapStem+k||(!routing.next[(size_t)k]&&(stemOutput<0||stemOutput==k+1))))
                leave(k,out,offset,end,-1,1.f,false);
            if(r&&heard){
                const auto& t=project.tracks[(size_t)row];
                if(!t.reverbMute&&(t.send>0||r->lanes[automation::send]))leave(k,sendBuffer,0,end,automation::send,t.send,t.reverbPre);
            }
        }
        busPeaks[(size_t)k]=jmax(meter,busPeaks[(size_t)k].load()*.85f);
        if(r){
            trackPeaks[(size_t)row]=busPeaks[(size_t)k].load();
            reductions[(size_t)row]=project.tracks[(size_t)row].fxBypass?0.f:r->dynamics.gainReduction();
        }
    }else for(auto& level:busPeaks)level=0.f;
    for(auto& r:runtimes){
        if(r->timing.needKey)r->retainTap(samples);
        if(r->bus<0||!normal)continue;
        const auto* a=r->scratch.getReadPointer(0);const auto* b=r->scratch.getReadPointer(1);
        for(int j=0;j<samples;++j)r->timing.output.line.push({a[j],b[j]},pdc::limit);
    }
    if(normal){
        sendRest.process(sendReverb,sendBuffer,samples,sampleRate);
        if((!soloBus||busRoom)&&(stemOutput<0||stemOutput==BusRouting::reverbStem))
            for(int ch=0;ch<jmin(2,out.getNumChannels());++ch)out.addFrom(ch,offset,sendBuffer,ch,0,samples);
    }
    if(normal&&out.getNumChannels()>=2){
        AudioBuffer<float> output(out.getArrayOfWritePointers(),2,offset,samples);MidiBuffer empty;
        renderInserts23(masterRack,project.master.inserts,alignment->master,output,latencySamples()-alignment->masterDelay,
            [&](size_t k,AudioBuffer<float>& output,int arrival,bool bypass){
            auto* plugin=masterRack[k].plugin.get();
            auto& lanes=alignment->lanes[k];
            if(bypass){
                for(auto& lane:lanes)if(lane.driven)lane.apply(project.master,*plugin,0,false);
                return;
            }
            empty.clear();
            if(lanes.empty()){if(!guardedProcess(*plugin,output,empty,*masterRack[k].failed,masterRack[k].meter25.get()))pluginFault=true;}
            else for(int pos=0;pos<samples;pos+=64){
                for(auto& lane:lanes)lane.apply(project.master,*plugin,beatAt(pos-arrival),playing||draining);
                AudioBuffer<float> sub(output.getArrayOfWritePointers(),2,pos,jmin(64,samples-pos));
                empty.clear();if(!guardedProcess(*plugin,sub,empty,*masterRack[k].failed,masterRack[k].meter25.get())){pluginFault=true;break;}
            }
        });
        if(alignment->masterFlush>0) {
            const auto discard=jmin(samples,alignment->masterFlush);
            output.clear(0,discard);alignment->masterFlush-=discard;
        }
        if(stemOutput<0)masterParametric.process(output,project.masterEq,sampleRate);
        if(!rendering)masterMonitor->push(output,0,sampleRate);
    }
    if(compare){
        auto& monitor=*referenceMonitor;
        AudioBuffer<float> b(monitor.second.getArrayOfWritePointers(),2,samples);
        pdc::alignStereo(alignment->referenceDelay,b,alignment->masterDelay);
        monitor.process(out,offset,samples,project.master.gain,playing.load());
    }
    const int latency=latencySamples();
    if(cues12->open&&cues12->clicks&&(takeWait>0||playing)){
        const auto beats=project.framesPerBeat11(cursor,sampleRate);
        for(int n=0;n<samples;++n){
            if(takeWait>0){
                const double sec=std::fmod((double)(takeWaited+n),beats)/sampleRate;
                if(sec<.022)cues12->click(latency+n,(float)(.13*std::sin(sec*MathConstants<double>::twoPi*1300)*std::exp(-sec*190)));
                continue;
            }
            const double b=cursor+n*bps;
            const auto meter=project.meterAt(b);
            const double unit=4./meter.denominator,place=b-project.barStart(b);
            const double sec=std::fmod(place,unit)*60/bpm;
            if(sec<.035)cues12->click(latency+n,(float)(.12*std::sin(sec*MathConstants<double>::twoPi*(place<unit?1600:1100))*std::exp(-sec*120)));
        }
    }
    if(cues12->open)cues12->render(offset,samples,sampleRate);
    if(taking&&!takeLimit){
        for(auto e:liveEvents){
            if(e.samplePosition<offset-liveOffset||e.samplePosition>=offset-liveOffset+samples)continue;
            const auto m=e.getMessage();
            if(!takeRange.isEmpty())for(size_t k=0;k<takeHolds.size();++k)
                if(takeHolds[k]==128?m.isPitchWheel():m.isControllerOfType(takeHolds[k]))
                    takeLive[k]=takeHolds[k]==128?m.getPitchWheelValue():m.getControllerValue();
            auto when=project.secondsAt(cursor)+(e.samplePosition-offset+liveOffset-latency-takeWait)/sampleRate;
            int pass=takePass;
            if(!takeRange.isEmpty()){
                // An early first note belongs to the first beat. The rest of the count is practice.
                // Only a pedal or bend that is still held then goes with it, as pass -1.
                if(takeWait>0&&takeWait-(e.samplePosition-offset+liveOffset)+latency>.1*sampleRate){
                    if(m.isNoteOnOrOff())continue;
                    pass=-1;
                }
                const auto first=project.secondsAt(takeRange.getStart());
                if(pass>0&&when<first-1.e-9){--pass;when+=project.secondsAt(takeRange.getEnd())-first;}
                if((int)takeEvents.size()>=loopTakeRoom){takeStop=cursor;takeLimit=true;break;}
            }
            const auto beat=jmax(takeStart,project.beatAtSeconds(when));
            if(m.isNoteOn()){
                if(!takeNotesRemaining||beat>65536.-.01){takeStop=beat;takeLimit=true;break;}
                --takeNotesRemaining;++takeHeld[(size_t)m.getNoteNumber()];
            }else if(m.isNoteOff()){
                auto& held=takeHeld[(size_t)m.getNoteNumber()];
                if(!held)continue;
                --held;
            }else{
                if(!takeControlsRemaining||beat>=65536.){takeStop=beat;takeLimit=true;break;}
                --takeControlsRemaining;
            }
            takeEvents.push_back({beat,m,pass});
        }
        if(!takeLimit&&cursor+samples*bps>=65536.){takeStop=65536.;takeLimit=true;}
    }
    if(takeWait>0){
        const auto beats=project.framesPerBeat11(cursor,sampleRate);
        for(int n=0;n<samples;++n){
            const double sec=std::fmod((double)(takeWaited+n),beats)/sampleRate;
            float tick=sec<.022?(float)(.13*std::sin(sec*MathConstants<double>::twoPi*1300)*std::exp(-sec*190)):0.f;
            if(latency)tick=alignment->click.push(tick,latency);
            for(int ch=0;ch<out.getNumChannels();++ch)out.addSample(ch,offset+n,tick);
        }
    }else if(playing && project.metronome) {
        for(int n=0;n<samples;++n){
            double b=cursor+n*bps;
            auto meter=project.meterAt(b);
            double unit=4./meter.denominator, phase=std::fmod(b-project.barStart(b),unit);
            double sec=phase*60/bpm;
            float tick=sec<.035?(float)(.12*std::sin(sec*MathConstants<double>::twoPi*(b-project.barStart(b)<unit?1600:1100))*std::exp(-sec*120)):0.f;
            if(latency)tick=alignment->click.push(tick,latency);
            for(int ch=0;ch<out.getNumChannels();++ch)out.addSample(ch,offset+n,tick);
        }
    }else alignment->click.clear();
    const bool ride=normal&&stemOutput<0&&(playing||draining)&&
        (alignment->masterFader||project.master.touchTarget==automation::level);
    auto* left=out.getWritePointer(0,offset);
    auto* right=out.getNumChannels()>1?out.getWritePointer(1,offset):nullptr;
    const bool protect=project.protectOutput&&!preFader&&stemOutput<0;
    if(protect)outputProtection.configure(project.protectionThresholdDb,project.protectionCeilingDb,project.protectionReleaseMs);
    float maxIn=0,maxOut=0,minGain=1;
    for(int i=0;i<samples;++i){
        const float gain=ride?automation::at(project.master,automation::level,beatAt(i-latency),project.master.gain):project.master.gain;
        float l=left[i],r=right?right[i]:l;
        maxIn=jmax(maxIn,jmax(std::abs(l),std::abs(r))*gain);
        if(protect)minGain=jmin(minGain,outputProtection.process(l,r,gain));
        else{l*=gain;r*=gain;}
        left[i]=l;if(right)right[i]=r;
        maxOut=jmax(maxOut,jmax(std::abs(l),std::abs(r)));
    }
    inputPeak.store(jmax(inputPeak.load(),maxIn));peak=jmax(maxOut,peak.load()*.85f);
    if(!rendering&&!offline){
        const float values[]{maxIn,maxOut,1.f-minGain};
        for(int k=0;k<3;++k){
            auto& meter=masterPeaks[(size_t)k];
            if(values[k]>meter.load(std::memory_order_relaxed))
                meter.store(values[k],std::memory_order_relaxed);
        }
    }
    if(latency>0)for(int i=0;i<samples;++i)alignment->beatHistory.push(mixBeat+i*mixBps,2*pdc::limit);
    else alignment->beatHistory.clear();
    releaseAtEnd=false;
    resetPending=chasePending=loopWrapped=takeEntry=false;
}
// The input of a missed block is already in the file. Move the music on by the same
// time, or everything played after it would land late.
void AudioEngine::skipCapture(int64 frames){
    const auto origin=project.secondsAt(recordPlan.start);
    auto at=std::llround((project.secondsAt(cursor)-origin)*sampleRate)+frames;
    if(recordPlan.repeated()&&at>=recordPlan.period){at%=recordPlan.period;++loopIteration;}
    cursor=project.beatAtSeconds(origin+at/sampleRate);
    transportBeat22=-1;loopWrapped=!resetPending;resetPending=chasePending=true;
}
void AudioEngine::process(AudioBuffer<float>& out,int offset,int count) {
    out.clear(offset,count);if(out.getNumChannels()<1||count<=0)return;
    // The editor holds this lock for moments only. Wait a little before giving up,
    // because giving up leaves the whole block silent.
    const ScopedTryLock lock(guard);
    if(!lock.isLocked()){
        const auto limit=Time::getMillisecondCounterHiRes()+jmin(2.,count/240.);
        while(!lock.retryLock()&&Time::getMillisecondCounterHiRes()<limit)Thread::yield();
        if(!lock.isLocked()){
            ++dropouts;isolate22::gaps.fetch_add(1,std::memory_order_relaxed);
            if(recordActive&&playing)missedCapture+=count;
            return;
        }
    }
    if(missedCapture>0&&!offline&&!rendering){
        const auto frames=std::exchange(missedCapture,0);
        if(recordActive&&playing)skipCapture(frames);
    }
    const ScopedNoDenormals noDenormals;
    cues12->lend(lent12,lentCount12);
    struct Return {Cues12& c;~Return(){c.takeBack();}} giveBack{*cues12};
    refreshLatency(out.getNumChannels()>=2);
    liveOffset=offset;liveEvents.clear();if(!offline&&!rendering)liveCollector.removeNextBlockOfMessages(liveEvents,count);
    const bool pattern = !offline && !rendering && !patternRange.isEmpty();
    const bool capturing=recordActive.load()&&!offline&&!rendering;
    const bool repeating=taking&&!takeRange.isEmpty();
    const bool looping=capturing?recordPlan.repeated():(repeating||(!taking&&(pattern||project.loop)));
    const double loopStart=capturing?recordPlan.start:repeating?takeRange.getStart():(pattern?patternRange.getStart():project.loopStart);
    const double loopEnd=capturing?recordPlan.end:repeating?takeRange.getEnd():(pattern?patternRange.getEnd():project.loopEnd);
    if(playing&&(streamsPresent||waitingForSamples)&&!offline&&!rendering){
        bool ready=true;
        if(streamsPresent){
            double entry=looping&&(cursor>=loopEnd-1.e-9||(pattern&&cursor<loopStart))?loopStart:cursor;
            const auto lead=jmax(.2,count/sampleRate);
            ready=requestStreamData(entry,lead,waitingForStream)||!waitingForStream;
            if(looping&&project.secondsAt(loopEnd)-project.secondsAt(entry)<=lead)
                requestStreamData(loopStart,lead,false);
        }
        if(waitingForSamples&&!samplesReady())ready=false;
        // Cold seeks prime without advancing the timeline. Never delay live
        // input recording or block the device while the disk catches up.
        if(!ready&&!capturing&&!taking.load()&&primingFrames<sampleRate*.25){
            primingFrames+=count;
            // Keys and pedals used meanwhile take effect as soon as the song starts.
            const int live=liveTarget.load();
            if(isPositiveAndBelow(live,(int)runtimes.size()))
                for(const auto e:liveEvents)runtimes[(size_t)live]->pending.addEvent(e.getMessage(),0);
            isolate22::gaps.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        waitingForStream=waitingForSamples=false;
    }
    const auto lateNotes=sampleGaps();
    const auto lateBlocks=isolate22::missedBlocks.load(std::memory_order_relaxed);
    int done=0;
    while(done<count) {
        int n=jmin(maximumBlock,count-done);
        if(takeWait>0)n=(int)jmin<int64>(n,takeWait);
        if(playing&&looping&&(cursor>=loopEnd-1.e-9||(pattern&&cursor<loopStart))){
            double spill=0;
            if(cursor>=loopEnd-1.e-9){
                // A seek that is still pending has to silence everything as usual.
                loopWrapped=!resetPending;
                ++loopIteration;
                if(repeating)++takePass;
                // A normal loop can end between samples. Carry its fractional
                // overrun. Repeated recording uses a fixed whole-frame period.
                if(!capturing&&cursor==transportBeat22){
                    auto fraction=(project.secondsAt(cursor)-project.secondsAt(loopEnd))*sampleRate;
                    if(fraction>1.e-5&&fraction<1.)spill=fraction/sampleRate;
                }
            }
            cursor=spill>0?project.beatAtSeconds(project.secondsAt(loopStart)+spill):loopStart;
            transportBeat22=-1;resetPending=chasePending=true;
        }
        if(playing&&transportBeat22!=cursor){
            transportOrigin22=project.secondsAt(cursor);transportFrames22=0;
        }
        const double bps=project.tempoAt(cursor)/(60*sampleRate);
        auto next=std::upper_bound(project.tempos.begin(),project.tempos.end(),cursor,[](double b,const TempoChange& e){return b<e.beat;});
        if(playing&&next!=project.tempos.end()&&next->beat<cursor+n*bps)n=jlimit(1,n,(int)std::ceil((next->beat-cursor)/bps-1.e-8));
        if(playing&&looping&&loopEnd<cursor+n*bps)
            n=jlimit(1,n,(int)std::ceil((loopEnd-cursor)/bps-1.e-5));
        renderSegment(out,offset+done,n);
        if(playing){
            transportFrames22+=n;
            transportBeat22=cursor=project.beatAtSeconds(transportOrigin22+transportFrames22/sampleRate);
        }
        done+=n;
        if(takeWait>0){
            takeWaited+=n;takeWait-=n;
            if(!takeWait){playing=takeEntry=true;pdcReposition=resetPending=chasePending=true;refreshLatency(out.getNumChannels()>=2);}
        }
    }
    // A note that had to wait for its samples counts like any other missed deadline.
    if(!offline&&!rendering){
        dropouts+=sampleGaps()-lateNotes;
        if(isolate22::missedBlocks.load(std::memory_order_relaxed)!=lateBlocks)++dropouts; // Silence from a late plug-in.
    }
    positionBeat=cursor;
    if(!rendering&&!offline&&analysisTap->source.load(std::memory_order_relaxed)==0){
        AudioBuffer<float> signal(out.getArrayOfWritePointers(),jmin(2,out.getNumChannels()),offset,count);
        analysisTap->push(signal,0,sampleRate);
    }
    if(playing)for(int i=0;i<count;i+=maximumBlock)loudness.add(out,offset+i,jmin(maximumBlock,count-i));
    // Only the signal sent to the live device is folded. Analysis and loudness
    // stay stereo and reference exports, Freeze, Bounce and stems skip it.
    if(!rendering&&!offline&&!preFader&&stemOutput<0&&out.getNumChannels()>=2)
        masterListen.process(out.getWritePointer(0,offset),out.getWritePointer(1,offset),count,masterListenMode());
}
Result AudioEngine::describePlugin(const File& f,PluginDescription& d) {
    for(auto* format:formats.getFormats()) {
        if(!format->fileMightContainThisPluginType(f.getFullPathName())) continue;
        OwnedArray<PluginDescription> found; format->findAllTypesForFile(found,f.getFullPathName());
        for(auto* type:found) if(type->isInstrument) { d=*type; return Result::ok(); }
    }
    return Result::fail(tr("No compatible VST3 instrument found. On Apple Silicon, the plugin must include an arm64 version."));
}
// Reading a state for a save leaves the engine one step ahead of the edit history. Before an
// undo, take over what the project says, so that only a real difference loads a plug-in again.
void AudioEngine::adoptStates(const Project& p){
    const ScopedLock lock(configurationGuard);
    auto rack=[](auto& entries,const std::vector<EffectSlot>& slots){
        for(auto& e:entries)for(const auto& slot:slots)
            if(e.identity23==slot.uid&&e.xml==slot.xml&&e.healthy())e.initialState=slot.state;
    };
    rack(masterRack,p.master.inserts);
    for(auto& r:runtimes)for(const auto& t:p.tracks)if(r->id==t.id){
        if(r->proc&&!r->failed&&!isolate22::failed(r->proc.get()))r->state=t.pluginState;
        rack(r->rack,t.inserts);
    }
    for(auto& r:runtimes)if(r->kitParent>=0)for(const auto& t:p.tracks)
        if(const int c=drumOut::find(t,r->id);c>=0)rack(r->rack,t.channels[(size_t)c].inserts);
    for(auto& r:runtimes)if(r->bus>=0)for(const auto& t:p.master.channels)if(t.id==r->id)rack(r->rack,t.inserts);
}
String AudioEngine::switchSound(const Project& current,const Project& next){
    adoptStates(current);
    const ScopedValueSetter<bool> inPlace(restoreInPlace,true);
    return setProject(next,true);
}
void AudioEngine::keepDefaults(const AudioProcessor* p){
    const ScopedLock lock(configurationGuard);
    auto read=[](AudioProcessor& proc,const String& state,String& defaults){
        if(state.isNotEmpty()||defaults.isNotEmpty())return;
        MemoryBlock b;
        try{proc.getStateInformation(b);}catch(...){return;}
        if(!b.isEmpty())defaults=b.toBase64Encoding();
    };
    auto rack=[&](auto& entries){
        for(auto& e:entries)if(e.plugin.get()==p&&e.healthy())read(*e.plugin,e.initialState,e.defaults);
    };
    rack(masterRack);
    for(auto& r:runtimes){
        if(r->proc.get()==p&&!r->failed)read(*r->proc,r->state,r->defaults);
        rack(r->rack);
    }
}
bool AudioEngine::containsEffect23(const AudioPluginInstance* plugin)const{
    const ScopedLock lock(configurationGuard);
    auto uses=[&](const auto& rack){
        for(const auto& entry:rack)if(entry.plugin.get()==plugin&&entry.healthy())return true;
        return false;
    };
    if(uses(masterRack))return true;
    for(auto& row:runtimes)if(uses(row->rack))return true;
    return false;
}
int AudioEngine::ownerIndex25(const AudioProcessor* p)const{
    const ScopedLock lock(configurationGuard);
    if(!p)return -2;
    auto contains=[=](const auto& rack){for(const auto& fx:rack)if(fx.plugin.get()==p)return true;return false;};
    if(contains(masterRack))return -1;
    for(int i=0;i<(int)runtimes.size();++i)if(runtimes[i]->proc.get()==p||contains(runtimes[i]->rack))
        return runtimes[i]->bus>=0?-1:runtimes[i]->kitParent>=0?runtimes[i]->kitParent:i; // Buses are saved with the Master.
    return -2;
}
std::vector<ProcessorRow25> AudioEngine::processorRows25()const{
    // Take ownership under the configuration guard, away from the audio callback.
    const ScopedLock config(configurationGuard);
    std::vector<ProcessorRow25> rows;
    auto rackRows=[&](const auto& rack,String prefix){
        int index=0;
        for(const auto& fx:rack){
            const auto slot=prefix+" · FX "+String(++index);
            auto name=fx.plugin?fx.plugin->getName():String("VST3");
            rows.push_back({slot,name,fx.meter25->load(sampleRate),!fx.healthy()||isolate22::failed(fx.plugin.get())});
        }
    };
    int index=0;
    for(const auto& ptr:runtimes){
        const auto& r=*ptr;
        auto prefix=String(++index).paddedLeft('0',2);
        if(r.kitParent>=0)
            prefix=String(r.kitParent+1).paddedLeft('0',2)+" / "+project.tracks[(size_t)(index-1)].name;
        if(r.bus>=0)prefix=project.tracks[(size_t)(index-1)].name;
        if(r.proc||r.kind=="vst3"||r.kind=="fami"||r.kind=="sana")
            rows.push_back({prefix,r.proc?r.proc->getName():r.kind,(r.worker?r.worker->meter25:r.meter25).load(sampleRate),
                !r.proc||r.failed.load()||isolate22::failed(r.proc.get())||(r.kind=="fami"&&!famiRenderHealthy(r.proc.get()))});
        if(r.stack){
            int i=0;
            for(const auto& v:r.stack->voices)
                rows.push_back({prefix+" · Layer "+String(++i),v.processor?v.processor->getName():v.patch.instrument,
                    v.meter25->load(sampleRate),!v.processor||v.failed->load()||isolate22::failed(v.processor.get())});
        }
        rackRows(r.rack,prefix);
    }
    rackRows(masterRack,"Master");
    return rows;
}
int AudioEngine::latency12(int row)const{
    if(row<0)return latencySamples();
    const ScopedLock lock(guard);
    return row<(int)runtimes.size()?runtimes[(size_t)row]->timing.total:0;
}
bool AudioEngine::instrumentMissing12(int row)const{
    const ScopedLock lock(configurationGuard);
    if(!isPositiveAndBelow(row,(int)runtimes.size()))return false;
    const auto& r=*runtimes[(size_t)row];const auto& t=project.tracks[(size_t)row];
    if((t.instrument!="vst3"&&t.instrument!="fami")||t.frozenFile.isNotEmpty()||r.bus>=0||r.kitParent>=0||
       t.outputSourceId.isNotEmpty()||(r.stack&&r.stack->ready))return false;
    return !r.proc||r.failed||isolate22::failed(r.proc.get());
}
AudioEngine::Slot12 AudioEngine::slotState12(int row,int slot)const{
    const ScopedLock lock(configurationGuard);
    if(row>=(int)runtimes.size())return Slot12::ok;
    const auto& rack=row<0?masterRack:runtimes[(size_t)row]->rack;
    if(!isPositiveAndBelow(slot,(int)rack.size()))return Slot12::ok;
    const auto& fx=rack[(size_t)slot];
    if(!fx.plugin)return Slot12::missing;
    if(!fx.healthy()||isolate22::failed(fx.plugin.get()))return Slot12::stopped;
    return isolate22::late12(fx.plugin.get())?Slot12::late:Slot12::ok;
}
int AudioEngine::faultCount22()const{
    const ScopedLock lock(configurationGuard);
    int n=0;
    auto count=[&](const auto& rack){
        for(auto& fx:rack)if(!fx.healthy()||isolate22::failed(fx.plugin.get()))++n;
    };
    count(masterRack);
    for(auto& r:runtimes){
        if((r->kind=="vst3"||r->kind=="sana"||r->kind=="fami")&&
            (!r->proc||r->failed||isolate22::failed(r->proc.get())||(r->kind=="fami"&&!famiRenderHealthy(r->proc.get()))))++n;
        if(r->stack&&(!r->stack->ready||r->stack->faulted()))++n;
        count(r->rack);
    }
    return n;
}
String AudioEngine::runtimeError()const{
    const ScopedLock lock(guard);
    if(streamFault)return String::fromUTF8("오디오 스트리밍 원본을 끝까지 읽지 못했습니다.");
    for(size_t i=0;i<runtimes.size();++i){
        const auto& t=project.tracks[i];const auto& r=*runtimes[i];
        if(!r.timing.running)continue;
        for(size_t k=0;k<r.audioAssets.size();++k)if(!r.mediaClips[k].muted&&r.audioAssets[k]&&
                r.audioAssets[k]->stream&&r.audioAssets[k]->stream->failed.load())
            return t.name+String::fromUTF8(" · 오디오 스트리밍 읽기 실패");
        if(r.stack&&(!r.stack->ready||r.stack->faulted()))return t.name+String::fromUTF8(" · Layer 로드 실패");
        if(r.kind=="audio"&&t.outputSourceId.isNotEmpty()&&r.outputSource<0)
            return t.name+String::fromUTF8(" · 악기의 추가 출력을 열 수 없음");
        if(r.failed||isolate22::failed(r.proc.get()))return t.name+String::fromUTF8(" · 플러그인 처리 오류");
        if(!r.proc&&r.kind!="audio"&&r.kind!="frozen")return t.name+String::fromUTF8(" · 악기 없음");
        if(r.drumError.isNotEmpty())return t.name+" · "+r.drumError;
        for(size_t j=0;j<r.audioAssets.size();++j)if(!r.audioAssets[j]&&!r.mediaClips[j].muted)return t.name+String::fromUTF8(" · 오디오 원본 없음");
        for(size_t k=0;k<r.rack.size();++k)if(r.timing.active&&!preFader&&!r.rack[k].healthy()&&!t.fxBypass&&!t.inserts[k].bypass)return t.name+" · FX";
        if(r.kind=="fami"&&r.proc){auto error=famiRuntimeError(r.proc.get());if(error.isNotEmpty())return error;}
    }
    for(size_t k=0;k<masterRack.size();++k)if(!preFader&&!project.listenReference&&!masterRack[k].healthy()&&!project.master.inserts[k].bypass)return "Master FX";
    return {};
}
Result AudioEngine::exportWav(const File& f,double end,std::atomic<float>* progress,Range<double> range) {
    return exportMix(f,end,24,false,progress,range);
}
Result AudioEngine::exportMix(const File& f,double end,int bits,bool flac,std::atomic<float>* progress,Range<double> range) {
    if(cancelRender.load())return Result::fail("Render cancelled");
    const bool subset=!range.isEmpty();
    const double startBeat=subset?range.getStart():0;
    const double endBeat=subset?range.getEnd():end;
    if(!std::isfinite(startBeat)||!std::isfinite(endBeat)||startBeat<0||endBeat<=startBeat)
        return Result::fail(String::fromUTF8("내보낼 구간을 확인하세요."));
    const double startSeconds=project.secondsAt(startBeat);
    const double endSeconds=project.secondsAt(endBeat);
    if(!std::isfinite(endSeconds)||endSeconds<=startSeconds||!std::isfinite(startSeconds)||
       !(sampleRate>0)||endSeconds*sampleRate>1.e13)
        return Result::fail(String::fromUTF8("내보낼 구간의 길이가 올바르지 않습니다."));
    // Render the actual preceding context so the first frame of a selection
    // includes held notes, controller state, reverb and any existing crossfade.
    const int64_t beginFrame=std::llround(startSeconds*sampleRate);
    const int64_t body=subset?jmax<int64_t>(1,std::llround((endSeconds-startSeconds)*sampleRate))
                             :(int64_t)std::ceil(endSeconds*sampleRate);
    const int64_t cut=beginFrame+body;
    if(f==File()||project25::linked(f)||f.isDirectory())return Result::fail(tr("Could not create the WAV file."));
    TemporaryFile temp(f);
    std::unique_ptr<OutputStream> stream=temp.getFile().createOutputStream();
    if(!stream)return Result::fail(tr("Could not create the WAV file."));
    WavAudioFormat wav;FlacAudioFormat lossless;
    AudioFormat& format=flac?static_cast<AudioFormat&>(lossless):static_cast<AudioFormat&>(wav);
    auto writer=format.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(sampleRate)
        .withNumChannels(2).withBitsPerSample(bits));
    if(!writer)return Result::fail(tr("Could not create the WAV writer."));

    const bool wasLooping=project.loop,hadClick=project.metronome;
    streamFault=false;rendering=true;renderStopBeat=endBeat;
    draining=releaseAtEnd=false;alignment->changeDuringRender=false;
    auto setRenderMode=[this](bool on){
        auto prepareProcessor=[on](AudioProcessor& p){
            p.setNonRealtime(on);
            if(on)p.reset();
        };
        for(auto& r:runtimes){
            if(r->proc)prepareProcessor(*r->proc);
            if(r->stack)for(auto& v:r->stack->voices)if(v.processor)prepareProcessor(*v.processor);
            for(auto& slot:r->rack)if(slot.plugin)prepareProcessor(*slot.plugin);
        }
        for(auto& slot:masterRack)if(slot.plugin)prepareProcessor(*slot.plugin);
    };
    const ScopeGuard restore{[&]{
        setPlaying(false);
        project.loop=wasLooping;project.metronome=hadClick;
        draining=releaseAtEnd=rendering=false;renderStopBeat=1.e100;
        setRenderMode(false);refreshLatency();
    }};
    project.loop=project.metronome=false;
    outputProtection.prepare(sampleRate);sendReverb.reset();
    for(auto& bus:alignment->buses)bus.reset();
    for(auto& r:runtimes){
        r->pending.clear();r->previewPitch=-1;
        r->reverb.reset();r->dynamics.reset();r->echoes.reset();
        r->clearEq();
    }
    setRenderMode(true);
    seek(0);setPlaying(true);refreshLatency();
    if(latencyExceeded())return Result::fail(String::fromUTF8("플러그인 지연이 채널당 65,536샘플을 초과합니다."));
    const int latency=latencySamples();
    const int64_t first=beginFrame+latency;
    const int64_t renderedEnd=cut+latency;
    const int64_t total=renderedEnd+(subset?0:(int64_t)(30*sampleRate));
    double quietWindow=.35;
    if(!subset&&!preFader){
        auto addTail=[&](const auto& rack,const auto& slots){
            double tail=0;
            for(size_t k=0;k<rack.size();++k)
                if(rack[k].healthy()&&!slots[k].bypass)
                    tail+=jlimit(0.,30.,rack[k].plugin->getTailLengthSeconds());
            quietWindow=jmax(quietWindow,jmin(30.,tail));
        };
        for(size_t i=0;i<runtimes.size();++i){
            const auto& t=project.tracks[i];
            if(t.fxBypass||!runtimes[i]->timing.active)continue;
            if(t.delayMix>0||runtimes[i]->lanes[automation::delayMix])quietWindow=jmax(quietWindow,8.1);
            addTail(runtimes[i]->rack,t.inserts);
        }
        if(!project.listenReference){
            addTail(masterRack,project.master.inserts);
            // A whole-beat delayed return may start later than the quiet window.
            double minTempo=project.bpm;
            for(const auto& e:project.tempos)minTempo=jmin(minTempo,e.bpm);
            const auto busRouting=alignment->route(project);
            const auto lands=[&](int k){
                return stemOutput<0||stemOutput>=BusRouting::reverbStem||
                    (stemOutput>0&&(busRouting.finals(k+1)>>(stemOutput-1)&1));
            };
            std::array<int,limits21::buses> delays{};
            for(int k:busRouting.order){
                delays[k]+=project.busFx[k]==2?1:0;
                for(auto m=busRouting.outputs(k);m;m&=m-1){auto& next=delays[(size_t)std::countr_zero(m)];next=jmax(delays[k],next);}
                if(delays[k]>1&&lands(k))
                    quietWindow=jmax(quietWindow,jmin(30.,.1+delays[k]*jmin(8.,60./jmax(minTempo,1.))));
                if(project.busFx[k]!=2||!lands(k))continue;
                if(std::find(project.busOutput.begin(),project.busOutput.end(),k+1)!=project.busOutput.end())
                    quietWindow=jmax(quietWindow,.1+jmin(8.,60./jmax(minTempo,1.)));
                for(size_t i=0;i<project.tracks.size();++i){
                    const auto& t=project.tracks[i];
                    if(t.bus==int(k)+1||t.busSends[k]>0||runtimes[i]->lanes[busSendTarget(k)])
                        quietWindow=jmax(quietWindow,.1+jmin(8.,60./jmax(minTempo,1.)));
                }
            }
        }
    }
    int64_t quiet=0,written=0;
    AudioBuffer<float> block(2,maximumBlock);
    // Retain quiet blocks until we know whether another echo follows. This prevents
    // instruments with long release reports adding seconds of silence to every file.
    AudioBuffer<float> held(2,0);
    int deferred=0;
    auto write=[&](const AudioBuffer<float>& data,int start,int count){
        if(count<=0)return true;
        if(!writer->writeFromAudioSampleBuffer(data,start,count))return false;
        written+=count;return true;
    };
    for(int64_t done=0;done<total;){
        if(cancelRender.load())return Result::fail("Render cancelled");
        // End source scheduling exactly at the cut. The following blocks drain
        // delayed audio and effects without triggering the next part or region.
        if(done==cut){
            draining=releaseAtEnd=true;
            // Instrument delays are audible even in pre-fader bounce/freeze. Automation
            // may have changed the last echo interval since playback began.
            auto protectTail=[&](AudioProcessor* proc, bool external){
                if(!proc)return;
                if(auto* chip=dynamic_cast<PluginProcessor*>(proc)){
                    if(chip->midiEchoParameters.IsEchoEnable->get())
                        quietWindow=jmax(quietWindow,.1+chip->midiEchoParameters.EchoDuration->get());
                }else if(external){
                    // Some synths report zero despite a delayed second attack.
                    const double reported=proc->getTailLengthSeconds();
                    quietWindow=jmax(quietWindow,jlimit(4.,30.,std::isfinite(reported)?reported:4.));
                }
            };
            if(!subset)for(auto& r:runtimes)if(r->timing.active){
                protectTail(r->proc.get(),r->kind=="vst3");
                if(r->kind=="drumsampler"&&r->proc)
                    quietWindow=jmax(quietWindow,jmin(30.,r->proc->getTailLengthSeconds()));
                if(r->stack)for(auto& v:r->stack->voices)
                    protectTail(v.processor.get(),v.patch.instrument=="vial"||v.patch.instrument=="monginst");
            }
        }
        const int n=(int)jmin<int64_t>(maximumBlock,(done<cut?cut:total)-done);
        {
            // A render can wait for a concurrent UI inspection. The device
            // callback still uses try-lock and never waits for the editor.
            const ScopedLock lock(guard);
            process(block,0,n);
            if(auto error=runtimeError();error.isNotEmpty())return Result::fail(error);
            // A latency change in a running offline pass would invalidate
            // prior frames. Never publish a partially misaligned stem.
            refreshLatency();
            if(alignment->changeDuringRender||latencyExceeded()||latencySamples()!=latency)
                return Result::fail(String::fromUTF8("내보내는 중 플러그인 지연이 바뀌었습니다. 다시 시도하세요."));
        }
        const int skip=(int)jlimit<int64_t>(0,n,first-done);
        const auto tailStart=(int)jlimit<int64_t>(0,n,renderedEnd-done);
        if(!write(block,skip,tailStart-skip))
            return Result::fail(tr("WAV write failed (check available disk space)."));
        if(!subset&&tailStart<n){
            const auto count=n-tailStart;
            const bool silent=block.getMagnitude(tailStart,count)<.000032f;
            if(silent&&quiet>=.35*sampleRate){
                if(held.getNumSamples()<deferred+count)
                    held.setSize(2,jmax(deferred+count,held.getNumSamples()*2,maximumBlock*8),true);
                for(int ch=0;ch<2;++ch)held.copyFrom(ch,deferred,block,ch,tailStart,count);
                deferred+=count;
            }else{
                if(!write(held,0,deferred)||!write(block,tailStart,count))
                    return Result::fail(tr("WAV write failed (check available disk space)."));
                deferred=0;
            }
            quiet=silent?quiet+count:0;
            if(quiet>=quietWindow*sampleRate)break;
        }
        done+=n;
        if(progress)*progress=(float)(subset?(double)done/total:
            (done<renderedEnd?.95*done/renderedEnd:.95+.05*(done-renderedEnd)/(total-renderedEnd)));
    }
    writer.reset();
    if(cancelRender.load())return Result::fail("Render cancelled");
    // Some encoders buffer the final frames until destruction. Reject partial
    // output before publishing it under the user's chosen filename.
    auto input=temp.getFile().createInputStream();
    if(!input)return Result::fail(tr("Could not finish the WAV file."));
    std::unique_ptr<AudioFormatReader> verify(format.createReaderFor(input.release(),true));
    if(!verify||verify->numChannels!=2||verify->sampleRate!=sampleRate||verify->lengthInSamples!=written||written<=0||
       (subset&&verify->lengthInSamples!=body))
        return Result::fail(tr("Could not finish the WAV file."));
    verify.reset();
    if(cancelRender.load())return Result::fail("Render cancelled");
    if(!project25::publishDocument27(temp.getFile(),f))return Result::fail(tr("Could not finish the WAV file."));
    if(progress)*progress=1.f;
    return Result::ok();
}
std::shared_ptr<const AudioAsset> AudioEngine::asset(const String& path) const {const ScopedLock lock(assetGuard);auto it=assets.find(path);return it==assets.end()?nullptr:it->second;}
void AudioEngine::aliasAsset(const String& from,const String& to){
    // Save As may relocate the media. Open a stream on the relocated file
    // at the next setProject rather than retaining a decoder on the old path.
    if(from==to||to.isEmpty())return;
    const ScopedLock lock(assetGuard);
    auto it=assets.find(from);
    if(it!=assets.end()&&!it->second->stream&&!assets.contains(to))assets[to]=it->second;
}
Result AudioEngine::importAsset(const File& file){
    if(asset(file.getFullPathName()))return Result::ok();
    AudioFormatManager fm;fm.registerBasicFormats();std::unique_ptr<AudioFormatReader> reader(fm.createReaderFor(file));
    if(!reader)return Result::fail(String::fromUTF8("오디오 파일을 읽을 수 없음: ")+file.getFileName());
    if(reader->lengthInSamples<1||reader->lengthInSamples>AudioAsset::fileLimit/4)return Result::fail(String::fromUTF8("잘못된 오디오 길이 또는 PCM 4 GiB 초과"));
    const int64 bytes=reader->lengthInSamples*jmin(2u,reader->numChannels)*4;
    int64 held=0;int streams=0;
    {
        const ScopedLock lock(assetGuard);
        std::set<const AudioAsset*> counted;
        for(const auto& [name,ref]:assets)if(ref&&counted.insert(ref.get()).second){
            if(ref->stream)++streams;else held+=ref->bytes();
        }
    }
    const bool disk=bytes>128*1024*1024||held+bytes>512*1024*1024;
    if(disk&&streams>=limits21::streams)return Result::fail(String::fromUTF8("한 프로젝트에 스트리밍 원본은 256개까지 추가할 수 있습니다."));
    auto data=std::make_shared<AudioAsset>();
    if(auto r=data->load(file,std::move(reader),disk);r.failed())return r;
    const ScopedLock lock(assetGuard);
    assets[file.getFullPathName()]=data;
    return Result::ok();
}

}

namespace hw {
void AudioEngine::selectMidiTrack(int index){
    const juce::ScopedLock lock(guard);int old=liveTarget.exchange(index);
    if(old!=index && juce::isPositiveAndBelow(old,(int)runtimes.size()))runtimes[old]->pending.addEvent(juce::MidiMessage::allNotesOff(1),0);
}
juce::AudioProcessor* AudioEngine::effect(int track,int slot){return effectHandle(track,slot).get();}
std::shared_ptr<juce::AudioPluginInstance> AudioEngine::effectHandle(int track,int slot){
    const juce::ScopedLock lock(configurationGuard);
    if(track>=(int)runtimes.size())return nullptr;
    const auto& rack=track<0?masterRack:runtimes[track]->rack;
    return juce::isPositiveAndBelow(slot,(int)rack.size())&&rack[slot].healthy()?rack[slot].plugin:nullptr;
}
void AudioEngine::resetMeters(){const juce::ScopedLock lock(guard);readMasterPeaks();inputPeak=0;peak=0;for(auto& v:trackPeaks)v=0;for(auto& v:busPeaks)v=0;for(auto& v:reductions)v=0;dropouts=0;loudness.prepare(sampleRate,maximumBlock);}
}

int hw::AudioEngine::voiceDemand(int i)const{const juce::ScopedLock lock(configurationGuard);return juce::isPositiveAndBelow(i,(int)runtimes.size())?runtimes[i]->voiceDemand:0;}

namespace hw {
#include "RoutingProbe22.inc"
#include "LoopWrap28.inc"
#include "KitOutputs11.inc"
#include "BusStripTests12.inc"
#include "CueTests12.inc"
#include "SampleStart28.inc"
bool verifyLatencyCompensation(){
    // Sample impulses instead of external plug-ins make the test repeatable on
    // macOS and Windows, including machines without an active audio device.
    struct Probe final : AudioPluginInstance {
        pdc::Delay<pdc::Stereo> fifo;
        bool source=false;
        int triggered=0,controllers27=0,released27=0;
        static BusesProperties buses(bool aux){
            BusesProperties bus;
            bus.addBus(true,"In",AudioChannelSet::stereo(),true);
            if(aux)bus.addBus(true,"Key",AudioChannelSet::stereo(),true);
            bus.addBus(false,"Out",AudioChannelSet::stereo(),true);
            return bus;
        }
        explicit Probe(int frames,bool generator=false,bool aux=false)
            : AudioPluginInstance(buses(aux)),source(generator){
            setLatencySamples(frames);
        }
        void prepareToPlay(double,int) override {reset();}
        void reset() override {fifo.clear();triggered=controllers27=released27=0;}
        void releaseResources() override {reset();}
        void processBlock(AudioBuffer<float>& buffer,MidiBuffer& events) override {
            if(source)for(auto e:events){
                if(e.getMessage().isControllerOfType(1))++controllers27;
                if(e.getMessage().isNoteOff())++released27;
                if(!e.getMessage().isNoteOn())continue;
                ++triggered;
                for(int ch=0;ch<2;++ch)buffer.setSample(ch,e.samplePosition,.125f);
            }
            if(buffer.getNumChannels()==4){
                for(int ch=0;ch<2;++ch)FloatVectorOperations::multiply(buffer.getWritePointer(ch),
                    buffer.getReadPointer(ch+2),buffer.getNumSamples());
            }
            pdc::alignStereo(fifo,buffer,jmin(pdc::limit,getLatencySamples()));
        }
        void fillInPluginDescription(PluginDescription&)const override{}
        const String getName() const override{return "Latency test";}
        bool acceptsMidi()const override{return source;}
        bool producesMidi()const override{return false;}
        double getTailLengthSeconds()const override{return 0;}
        bool hasEditor()const override{return false;}
        AudioProcessorEditor* createEditor()override{return nullptr;}
        int getNumPrograms()override{return 1;}
        int getCurrentProgram()override{return 0;}
        void setCurrentProgram(int)override{}
        const String getProgramName(int)override{return {};}
        void changeProgramName(int,const String&)override{}
        void getStateInformation(MemoryBlock&)override{}
        void setStateInformation(const void*,int)override{}
    };
    // A tempo step between frames must neither drop nor duplicate attacks,
    // releases or controller events that fall in the remaining partial frame.
    for(int old:{60,240})for(int block:{64,119,512}){
        constexpr double rate=48000.;
        auto e=std::make_unique<AudioEngine>();e->prepare(rate,512);e->offline=true;
        Project p;p.loop=false;p.bpm=old;
        const double bps=old/(60*rate);
        p.tempos={{100.25*bps,300.-old}};p.rebuildTimeline();
        auto& t=p.tracks.emplace_back();t.instrument="audio";t.space=0;
        auto& c=t.clips.emplace_back();c.length=4.;
        const double at=(101*bps+p.beatAtSeconds(101./rate))*.5;
        c.controls.push_back({at,1,10});c.notes.push_back({at,.01,60,.6f});
        c.notes.push_back({0.,at,60,.6f});
        if(e->setProject(p,true).isNotEmpty())return false;
        auto replacement=std::make_unique<Probe>(0,true);
        auto* raw=replacement.get();
        e->runtimes.front()->proc=std::move(replacement);
        e->setPlaying(true);e->seek(0);
        AudioBuffer<float> out(2,1024);
        for(int i=0;i<1024;i+=block)e->process(out,i,jmin(1024-i,block));
        if(raw->triggered!=2||raw->released27!=2||raw->controllers27!=1)return false;
    }
    // Parallel inserts must align both the dry tap and each return. The
    // impulse crosses a block boundary before the longer branch arrives.
    {
        std::vector<EffectSlot> slots(3);
        slots[0].parallelNext=true;slots[0].wet=.25f;slots[1].wet=.50f;
        std::vector<RackEntry> testRack(3);
        for(int i=0;i<3;++i)testRack[i].plugin=std::make_shared<Probe>(i==0?7:i==1?19:3);
        prepareBlend23(testRack,slots,32);
        pdc::Rack timing;timing.observe(testRack);
        if(timing.samples(slots)!=22)return false;
        auto verifyMix=[&](float expected,int arrival){
            for(auto& entry:testRack)entry.plugin->reset();
            clearBlend23(testRack);
            AudioBuffer<float> signal(2,32);MidiBuffer empty;
            for(int k=0;k<4;++k){
                signal.clear();if(k==0)signal.setSample(0,27,.125f);
                renderInserts23(testRack,slots,timing,signal,0,[&](size_t i,AudioBuffer<float>& block,int,bool skip){
                    if(!skip){block.applyGain(i==0?3.f:i==1?2.f:1.f);testRack[i].plugin->processBlock(block,empty);}
                });
                for(int j=0;j<32;++j)if(std::abs(signal.getSample(0,j)-(k*32+j==27+arrival?.125f*expected:0.f))>1.e-6f||
                    signal.getSample(1,j)!=0)return false;
            }
            return true;
        };
        if(!verifyMix(1.5f,22))return false;
        slots[1].bypass=true;
        if(timing.samples(slots)!=10||!verifyMix(1.5f,10))return false;
        slots[0].bypass=true;slots[1].bypass=false;
        if(!verifyMix(1.5f,22))return false;
        slots[0].bypass=false;slots[0].parallelNext=false;
        if(timing.samples(slots)!=29||!verifyMix(2.25f,29))return false;
    }
    // A ring may be reset in O(1) even when a reader was about to wrap.
    pdc::Delay<float,8> wrap;
    for(int i=0;i<20;++i)if(wrap.push((float)(i+1),8)!=(i<8?0.f:float(i-7)))return false;
    wrap.clear();if(wrap.push(1.f,8)!=0)return false;

    AudioEngine engine;
    Project graph;
    graph.loop=false;graph.bpm=120;graph.panLaw=0;graph.protectOutput=false;
    constexpr int rate=48000,trigger=720,cut=800;
    constexpr double scale=2./rate;
    for(int i=0;i<2;++i){
        Track t;t.instrument="audio";t.gain=1;t.space=0;
        if(i==0){
            Clip clip;clip.length=1;
            // The second event must not fire while the latency line drains.
            clip.notes.push_back({trigger*scale,.01,60,.5f});
            clip.notes.push_back({cut*scale,.01,60,.5f});
            t.clips.push_back(clip);
        }
        graph.tracks.push_back(t);
    }
    engine.prepare(rate,512);
    if(engine.setProject(graph,true).isNotEmpty())return false;
    auto& a=*engine.runtimes[0];auto& b=*engine.runtimes[1];
    auto source=std::make_unique<Probe>(117,true);
    auto* instrument=source.get();
    a.proc=std::move(source);a.timing.instrument.observe(a.proc.get());
    auto insert=std::make_shared<Probe>(211);
    auto master=std::make_shared<Probe>(197);
    a.rack.push_back({{}, {},insert});a.timing.inserts.observe(a.rack);
    engine.masterRack.push_back({{}, {},master});engine.alignment->master.observe(engine.masterRack);
    graph.tracks[0].inserts.emplace_back();graph.master.inserts.emplace_back();
    engine.project.tracks[0].inserts.emplace_back();engine.project.master.inserts.emplace_back();
    auto media=std::make_shared<AudioAsset>();
    media->samples.setSize(1,2048);media->samples.clear();media->sampleRate=rate;
    media->samples.setSample(0,trigger,.125f);
    AudioClip pulse;pulse.duration=2048./rate;pulse.fadeIn=pulse.fadeOut=0;
    for(auto* runtime:{&a,&b}) {
        runtime->mediaClips.push_back(pulse);runtime->audioAssets.push_back(media);
        runtime->timing.media=std::make_unique<pdc::Delay<pdc::Stereo>>();
    }
    engine.prepare(rate,512);
    if(engine.latencySamples()!=117+211+197)return false;
    // Nonzero output offset, uneven segments, instrument/PCM on the same
    // track plus a second direct track. All three pulses must coincide.
    AudioBuffer<float> out(2,1560);out.clear();engine.setPlaying(true);
    engine.process(out,7,417);engine.process(out,424,986);
    auto matches=[](float a,float b){return std::abs(a-b)<1.e-5f;};
    const int peak=7+trigger+engine.latencySamples();
    if(!matches(out.getSample(0,peak),.375f)||!matches(out.getSample(1,peak),.375f)||
       out.getMagnitude(0,peak)>.0001f)return false;
    engine.setPlaying(false);
    graph.tracks[0].inserts[0].bypass=true;engine.updateMixer(graph);
    if(engine.latencySamples()!=117+197)return false;
    graph.tracks[0].inserts[0].bypass=false;graph.tracks[0].fxBypass=true;
    graph.master.inserts[0].bypass=true;engine.updateMixer(graph);
    if(engine.latencySamples()!=117)return false;
    graph.tracks[0].fxBypass=false;graph.master.inserts[0].bypass=false;
    engine.updateMixer(graph);insert->setLatencySamples(12);
    engine.process(out,0,64);
    if(engine.latencySamples()!=117+12+197)return false;
    insert->setLatencySamples(211);engine.preFader=true;engine.updateMixer(graph);
    if(engine.latencySamples()!=117)return false;
    engine.preFader=false;graph.tracks[0].mute=true;engine.updateMixer(graph);
    if(engine.latencySamples()!=197)return false;
    graph.tracks[0].mute=false;engine.updateMixer(graph);
    if(engine.latencySamples()!=525)return false;
    // One metronome tick and one MIDI press. Test the recording timestamp
    // against the audible beat, without requiring a physical MIDI device.
    graph.metronome=true;engine.updateMixer(graph);
    engine.seek(0);engine.setPlaying(true);engine.startMidiTake();
    engine.process(out,0,600);
    if(out.getMagnitude(0,525)>.00001f||out.getMagnitude(526,40)<.01f)return false;
    engine.liveEvents.clear();engine.liveOffset=0;
    engine.liveEvents.addEvent(MidiMessage::noteOn(1,61,.75f),20);
    engine.renderSegment(out,0,100);
    auto take=engine.finishMidiTake();
    if(take.notes.size()!=1||std::abs(take.notes[0].start-(600+20-525)*scale)>1.e-7)return false;
    engine.setPlaying(false);
    graph.metronome=false;engine.updateMixer(graph);
    engine.offline=true;
    TemporaryFile tmp(".wav");
    const auto selection=Range<double>(700*scale,cut*scale);
    if(engine.exportWav(tmp.getFile(),1,nullptr,selection).failed()||instrument->triggered!=1)return false;
    WavAudioFormat wav;
    std::unique_ptr<AudioFormatReader> reader(wav.createReaderFor(tmp.getFile().createInputStream().release(),true));
    if(!reader||reader->lengthInSamples!=100||!reader->read(&out,0,100,0,true,true))return false;
    if(!matches(out.getSample(0,20),.375f)||!matches(out.getSample(1,20),.375f))return false;
    master->setLatencySamples(pdc::limit+1);
    engine.updateMixer(graph);
    if(!engine.latencyExceeded())return false;
    master->setLatencySamples(197);
    engine.updateMixer(graph);
    if(engine.latencyExceeded()||engine.latencySamples()!=525)return false;

    // A silent key track drives a real two-input AudioPluginInstance through
    // the full insert path, without loading third-party binaries or hardware.
    // Each pulse is 1/8, and A also receives 1/8 from its instrument.
    auto aux=std::make_shared<Probe>(0,false,true);
    auto attach=[&](int index,auto& runtime){
        RackEntry slot{{},{},aux,2,true};
        prepareInsertScratch(slot,512);
        runtime.rack.push_back(std::move(slot));
        runtime.timing.inserts.observe(runtime.rack);
        for(auto* p:{&graph,&engine.project}){
            auto& t=p->tracks[index];t.solo=true;t.sidechainComp=false;
            t.sidechainId=p->tracks[1-index].id;t.inserts.push_back({{},{},false,true});
        }
    };
    auto auxTest=[&](int frames,float expected){
        engine.updateMixer(graph);
        if(engine.latencySamples()!=frames)return false;
        out.clear();engine.seek(0);engine.setPlaying(true);
        instrument->reset();master->reset();insert->reset();
        // The two tap positions straddle multiple block boundaries.
        for(int n=0;n<1440;n+=80)engine.process(out,n,80);
        return matches(out.getSample(0,trigger+frames),expected)&&matches(out.getSample(1,trigger+frames),expected)
            &&out.getMagnitude(0,trigger+frames)<1.e-6f&&out.getMagnitude(trigger+frames+1,1400-trigger-frames)<1.e-6f;
    };
    attach(0,a);
    if(!auxTest(525,.03125f))return false;
    // Both the key and post-insert fader must see the *source* timestamp,
    // even when 328 frames later the curve has already changed again.
    const double time=trigger*scale;
    const auto shortClip=[&](int target,float value){
        AutomationClip c;c.target=target;c.start=time-.0005;c.length=.001;
        c.points={{0,value},{c.length,value}};
        return c;
    };
    graph.tracks[0].automationClips={shortClip(automation::level,.5f),shortClip(automation::keyTrim,-6.0206f)};
    if(!auxTest(525,.0078125f))return false;
    graph.tracks[0].sidechainPost=true;
    graph.tracks[1].automationClips={shortClip(automation::level,.5f)};
    if(!auxTest(525,.00390625f))return false;
    graph.tracks[0].automationClips.clear();graph.tracks[1].automationClips.clear();
    graph.tracks[1].gain=.5f;graph.tracks[0].sidechainPost=true;
    if(!auxTest(525,.015625f))return false;
    graph.tracks[1].mute=true;
    if(!auxTest(525,0))return false;
    graph.tracks[1].mute=false;graph.tracks[1].gain=1;
    graph.tracks[0].solo=false;
    attach(1,b);
    // A's instrument delays the key by 117 samples. Its *insert* latency
    // is ignored since the tap is before inserts. B's audio waits for A.
    if(!auxTest(314,.03125f))return false;
    graph.tracks[0].gain=0;graph.tracks[1].sidechainPost=true;
    return auxTest(314,0.f);

}

bool verifyMasterTools14(){
    auto near=[](float a,float b){return std::abs(a-b)<1.e-5f;};
    MixOutput output;
    output.prepare(48000);
    output.configure(0,-.17547849f,80);
    float a=.125f,b=-.5f;
    if(output.process(a,b,1)!=1.f||a!=.125f||b!=-.5f)return false;
    a=4;b=-2;
    if(!near(output.process(a,b,1),.245f)||!near(a,.98f)||!near(b,-.49f))return false;
    auto after=[&](float ms){
        output.reset();output.configure(-6.0206f,-6.0206f,ms);
        float x=.5f,y=.25f;
        if(!near(output.process(x,y,1),.5f)||!near(x,.5f)||!near(y,.25f))return -1.f;
        for(int i=0;i<4800;++i){x=.125f;y=0;output.process(x,y,1);}
        return x;
    };
    if(!(after(5)>.249f&&after(1000)>.125f&&after(1000)<.15f))return false;
    output.reset();a=std::numeric_limits<float>::infinity();b=std::numeric_limits<float>::quiet_NaN();
    output.process(a,b,1);if(a!=0.f||b!=0.f)return false;
    // A single stereo impulse tests the full path after the 5 ms monitor
    // transition. Use a non-zero output offset and compare against export.
    auto engine=std::make_unique<AudioEngine>();
    Project p;p.loop=false;p.panLaw=0;p.bpm=120;
    auto& t=p.tracks.emplace_back();t.instrument="audio";t.space=0;t.gain=1;
    auto& clip=t.audioClips.emplace_back();
    clip.file=File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString()+".wav").getFullPathName();
    clip.duration=.1;clip.fadeIn=clip.fadeOut=0;
    auto signal=std::make_shared<AudioAsset>();signal->sampleRate=48000;
    signal->samples.setSize(2,4800);signal->samples.clear();
    signal->samples.setSample(0,400,.5f);signal->samples.setSample(1,400,-.25f);
    engine->prepare(48000,512);engine->assets[clip.file]=signal;
    if(engine->setProject(p,true).isNotEmpty())return false;
    AudioBuffer<float> data(2,530);
    auto check=[&](int mode,float l,float r){
        engine->setMasterListenMode(mode);
        engine->seek(0);engine->setPlaying(true);data.clear();
        data.setSample(0,3,.37f);data.setSample(1,525,.37f);
        engine->process(data,9,512);
        return near(data.getSample(0,409),l)&&near(data.getSample(1,409),r)&&
               data.getSample(0,3)==.37f&&data.getSample(1,525)==.37f;
    };
    if(!check(0,.5f,-.25f)||!check(1,.125f,.125f)||!check(2,.375f,.375f)||
       !check(3,.5f,.5f)||!check(4,-.25f,-.25f)||!check(0,.5f,-.25f))return false;
    p.protectionThresholdDb=-6.0206f;p.protectionCeilingDb=-6.0206f;p.protectionReleaseMs=34.f;
    engine->updateMixer(p);engine->readMasterPeaks();
    if(!check(2,.375f,.375f))return false;
    const auto levels=engine->readMasterPeaks();
    if(!near(levels[0],.5f)||!near(levels[1],.5f)||!near(levels[2],.5f))return false;
    p.protectionCeilingDb=-12.f;engine->updateMixer(p);
    engine->offline=true;
    const float cap=Decibels::decibelsToGain(-12.f);
    if(!check(2,cap,-.5f*cap))return false;
    engine->offline=false;
    TemporaryFile file(".wav");
    if(engine->exportWav(file.getFile(),.2,nullptr,{0,.2}).failed())return false;
    WavAudioFormat format;
    std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(file.getFile().createInputStream().release(),true));
    if(!reader||!reader->read(&data,0,512,0,true,true)||
       !near(data.getSample(0,400),cap)||!near(data.getSample(1,400),-.5f*cap))return false;
    engine->setStemOutput(0);
    if(!check(2,.5f,-.25f))return false;
    engine->setStemOutput(-1);engine->preFader=true;
    if(!check(2,.5f,-.25f))return false;
    engine->preFader=false;p.protectOutput=false;engine->updateMixer(p);
    if(!check(0,.5f,-.25f))return false;
    Project copy;
    if(decode(JSON::parse(JSON::toString(encode(p))),copy).failed()||copy.protectOutput||
       !near(copy.protectionThresholdDb,p.protectionThresholdDb)||!near(copy.protectionCeilingDb,p.protectionCeilingDb)||
       copy.protectionReleaseMs!=34.f)return false;
    engine->setMasterListenMode(999);
    return engine->masterListenMode()==0;
}

bool verifyDelay13(){
    Project p;p.bpm=120;p.loop=false;p.panLaw=0;p.protectOutput=false;
    auto& t=p.tracks.emplace_back();
    t.instrument="audio";t.gain=1;t.space=0;t.delayMix=t.delayFeedback=.5f;t.delayBeats=.125;
    AudioClip clip;clip.duration=1;clip.fadeIn=clip.fadeOut=0;
    clip.file=File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString()+".wav").getFullPathName();
    t.audioClips.push_back(clip);
    auto signal=std::make_shared<AudioAsset>();
    signal->sampleRate=48000;signal->samples.setSize(1,48000);signal->samples.clear();
    signal->samples.setSample(0,64,.2f);
    const auto frozen=freezeSignature(p,t);
    AudioEngine engine;engine.offline=true;engine.prepare(48000,512);engine.assets[clip.file]=signal;
    if(engine.setProject(p,true).isNotEmpty())return false;
    AudioBuffer<float> block(2,7168);
    auto render=[&]{
        engine.updateMixer(p);engine.seek(0);engine.setPlaying(true);
        engine.process(block,0,block.getNumSamples());
    };
    auto at=[&](int frame,float l,float r){
        return std::abs(block.getSample(0,frame+64)-l)<.00005f&&std::abs(block.getSample(1,frame+64)-r)<.00005f;
    };
    render();
    if(!at(0,.2f,.2f)||!at(3000,.1f,.1f)||!at(6000,.05f,.05f))return false;
    t.delayPingPong=true;t.delayBeats=1./12;
    render();
    if(!at(1999,0,0)||!at(2000,.1f,0)||!at(4000,0,.05f)||!at(6000,.025f,0))return false;
    // Re-render the same region from a cold start, including one previous
    // repeat stored in the live engine before the export.
    TemporaryFile file(".wav");
    if(engine.exportWav(file.getFile(),1.,nullptr,{0.,.3}).failed())return false;
    WavAudioFormat format;
    std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(file.getFile().createInputStream().release(),true));
    if(!reader||!reader->read(&block,0,block.getNumSamples(),0,true,true)||
       !at(2000,.1f,0)||!at(4000,0,.05f)||!at(6000,.025f,0))return false;
    t.delayHighCutHz=1000;
    render();
    // First repeat is unfiltered. Only subsequent repeats are darkened.
    const auto cut=block.getSample(1,4064);
    if(!at(2000,.1f,0)||!(cut>0&&cut<.01f)||!(block.getSample(1,4065)>0))return false;
    if(frozen!=freezeSignature(p,t))return false;
    t.fxBypass=true;render();
    if(!at(0,.2f,.2f)||!at(2000,0,0)||!at(4000,0,0))return false;
    t.fxBypass=false;
    Project decoded;
    for(const auto& division:delay::times){
        t.delayBeats=division.beats;
        if(decode(JSON::parse(JSON::toString(encode(p))),decoded).failed()||decoded.tracks.size()!=1)return false;
        const auto& saved=decoded.tracks.front();
        if(!saved.delayPingPong||saved.delayHighCutHz!=1000||std::abs(saved.delayBeats-t.delayBeats)>1.e-8||
           delay::division(saved.delayBeats)==0)return false;
    }
    auto legacy=encode(p);legacy.getDynamicObject()->setProperty("version",12);
    return decode(legacy,decoded).wasOk()&&decoded.tracks.size()==1&&!decoded.tracks.front().delayPingPong&&
           decoded.tracks.front().delayHighCutHz==0;
}

bool verifyAutomationEngine(){
    {
        // An overlay step neither bends the ramp to its left nor falls back to
        // the part's stale last value at the part's boundary.
        auto test=emptyProject();
        auto& part=test.tracks.front().clips.front();part.length=4;
        part.linearLanes={7};part.controls={{0,7,0},{2,7,100}};
        auto& lane=test.controlTracks.emplace_back();lane.targetId=test.tracks.front().id;
        lane.controls={{1,7,22},{3,7,33}};
        applyControlTracks(test);
        auto curves=buildCurves(test.tracks.front());
        if(curveAt(curves,7,.5,-1)!=25||curveAt(curves,7,1,-1)!=22||
           curveAt(curves,7,2,-1)!=100||curveAt(curves,7,4.5,-1)!=33)return false;
        // A controller change that a local part has taken over stays untouched.
        RoutedExpression route;
        route.sent(1,101,true);route.sent(1,25,false);route.sent(64,127,true);
        route.sent(128,12200,true);route.sent(130,30,true);route.sent(120,0,true);
        MidiBuffer events;route.release(events,route.owned);
        if(events.getNumEvents()!=2)return false;
        for(auto e:events){
            const auto m=e.getMessage();
            if(!((m.isPitchWheel()&&m.getPitchWheelValue()==8192)||
                 (m.isController()&&m.getControllerNumber()==64&&m.getControllerValue()==0)))return false;
        }
    }
    const auto constant=[](int target,float value){
        AutomationClip c;c.target=target;c.start=0;c.length=2;c.points={{0,value},{2,value}};
        return c;
    };
    AudioEngine engine;
    engine.prepare(48000,512);
    Project p;p.bpm=120;p.loop=false;p.protectOutput=false;p.panLaw=0;
    auto& t=p.tracks.emplace_back();
    t.instrument="audio";t.space=0;t.gain=.8f;
    auto signal=std::make_shared<AudioAsset>();
    signal->sampleRate=48000;signal->samples.setSize(1,48000);
    std::fill_n(signal->samples.getWritePointer(0),48000,.2f);
    AudioClip clip;
    clip.file=File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString()+".wav").getFullPathName();
    clip.duration=1.;clip.fadeIn=clip.fadeOut=0;
    engine.assets[clip.file]=signal;t.audioClips.push_back(clip);
    auto ramp=constant(automation::level,0.f);ramp.length=.125;
    ramp.points={{0,0.f},{.125,1.f}};
    t.automationClips={ramp,constant(automation::pan,-1.f)};
    if(engine.setProject(p,true).isNotEmpty())return false;
    AudioBuffer<float> buffer(2,4096);
    auto sample=[&](int index,float expected,int channel=0){
        return std::abs(buffer.getSample(channel,index)-expected)<.00005f;
    };
    auto read=[&](double beat,int n){
        engine.updateMixer(p);engine.seek(beat);engine.setPlaying(true);engine.process(buffer,0,n);
    };
    read(0.,4096);
    if(!sample(0,0)||!sample(137,.2f*137/3000)||!sample(1500,.1f)||!sample(3001,.16f)
        ||buffer.getMagnitude(1,0,4096)!=0)return false;
    read(.0625,97);
    if(!sample(0,.1f)||!sample(96,.2f*1596/3000))return false;
    t.automationClips[0].muted=true;
    read(.0625,97);
    if(!sample(0,.16f))return false;
    t.automationClips={constant(automation::level,.5f),constant(automation::busA,.25f)};
    engine.setStemOutput(1);
    read(0.,256);
    if(!sample(20,.025f))return false;
    t.sendPre[0]=true;
    read(0.,256);
    if(!sample(20,.05f))return false;
    t.sendsOnly=true;p.busOutput={3,0,2,0};p.busLevels[2]=.5f;
    engine.setStemOutput(2);read(0,256);
    if(!sample(20,.025f))return false;
    engine.setStemOutput(0);read(0,256);
    if(!sample(20,0.f))return false;
    engine.setStemOutput(-1);p.busSolo[0]=true;read(0,256);
    if(!sample(20,.025f))return false;
    p.busMute[2]=true;read(0,256);
    if(!sample(20,0.f))return false;
    t.sendsOnly=false;p.busOutput={};p.busLevels[2]=1;p.busMute={};p.busSolo={};
    p.busCount=limits21::buses;t.automationClips={constant(automation::level,.5f),constant(automation::busP,.25f)};
    engine.setStemOutput(limits21::buses);read(0.,256);
    if(!sample(20,.025f))return false;
    t.sendPre.back()=true;read(0.,256);
    if(!sample(20,.05f))return false;
    t.bus=limits21::buses;read(0.,256);
    if(!sample(20,.1f))return false; // Output replaces, never doubles, the matching send.
    p.busFx.back()=2;read(0.,256);
    if(!sample(20,0.f))return false;
    p.busFx.back()=0;t.sendPre.back()=false;t.bus=0;
    t.automationClips={constant(automation::send,.5f)};
    engine.setStemOutput(BusRouting::reverbStem);
    read(0.,4096);
    if(buffer.getMagnitude(0,4096)<.00001f)return false;
    engine.setStemOutput(-1);
    t.automationClips={constant(automation::threshold,-30)};
    t.compressorAttack=.1f;
    read(0.,256);
    if(engine.gainReduction(0)<11.9f)return false;
    t.automationClips={constant(automation::makeup,6.0206f)};
    read(0.,512);
    if(!sample(511,.32f))return false;
    t.automationClips={constant(automation::highPass,300)};
    read(0.,2048);
    if(!sample(2047,0.f))return false;
    t.delayBeats=.0625;
    t.automationClips={constant(automation::delayMix,.5f)};
    read(0.,2048);
    if(!sample(1499,.16f)||!sample(1500,.24f))return false;
    t.automationClips={constant(automation::level,0.f),constant(automation::pan,1.f)};
    engine.preFader=true;
    read(.25,128);
    if(!sample(96,.2f)||!sample(96,.2f,1))return false;
    engine.preFader=false;
    t.automationClips={ramp};
    // A tempo boundary midway through the curve changes its sample slope.
    p.tempos={{.0625,60}};
    p.rebuildTimeline();
    if(engine.setProject(p,true).isNotEmpty())return false;
    read(0.,4096);
    if(!sample(1500,.1f)||!sample(3000,.15f))return false;
    TemporaryFile rendered(".wav");
    engine.offline=true;
    if(engine.exportWav(rendered.getFile(),1.,nullptr,{.0625,.1}).failed())return false;
    WavAudioFormat format;
    std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(rendered.getFile().createInputStream().release(),true));
    if(!reader||!reader->read(&buffer,0,512,0,true,true)||!sample(0,.1f)||!sample(300,.11f))return false;

    // Only native sample engines receive the private balance marker.
    auto noteProject=emptyProject("gm");noteProject.loop=false;noteProject.panLaw=0;noteProject.protectOutput=false;
    auto& noteTrack=noteProject.tracks.front();noteTrack.space=0;noteTrack.gain=1;
    auto& note=noteTrack.clips[0].notes.emplace_back();
    note.pan=1.f;
    MidiBuffer ordinary;
    schedule(noteTrack,0,128,.0001,false,ordinary);
    if(ordinary.getNumEvents()!=1)return false;
    for(auto type:{"gm","salamander"}){
        noteTrack.instrument=type;
        if(noteTrack.instrument=="salamander"&&samplePatches("salamander").isEmpty())continue;
        for(float pan:{-1.f,1.f}){
            note.pan=pan;
            AudioEngine single;
            single.prepare(48000,512);
            if(single.setProject(noteProject,true).isNotEmpty())return false;
            single.seek(pan<0?0.:.25);single.setPlaying(true);
            single.process(buffer,0,4096);
            const int active=pan<0?0:1;
            if(buffer.getMagnitude(active,0,4096)<.00001f||buffer.getMagnitude(1-active,0,4096)>.000001f)return false;
        }
    }
    return true;
}
} // namespace hw

#include "FxProbe.inc"
