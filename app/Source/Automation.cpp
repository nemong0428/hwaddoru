#include "FxAutomation.h"
#include "BusRouting.h"
#include "Model.h"
#include <cmath>
namespace hw {
float AutomationClip::valueAt(double beat)const noexcept {
    if(points.empty())return 0;
    auto right=std::upper_bound(points.begin(),points.end(),beat,[](double b,const auto& p){return b<p.beat;});
    if(right==points.begin())return points.front().value;
    const auto& p=*std::prev(right);
    if(right==points.end()||p.shape==1)return p.value;
    auto u=juce::jlimit(0.,1.,(beat-p.beat)/(right->beat-p.beat));
    if(p.shape==2&&std::abs(p.curve)>1.e-5){
        const double rate=5*p.curve;
        u=std::expm1(u*rate)/std::expm1(rate);
    }
    return (float)(p.value+(right->value-p.value)*u);
}
namespace automation {
const Spec& spec(int k){
    static constexpr Spec external{"FX",0,1};
    if(k>=count)return external;
    static constexpr Spec definitions[]={
        {"Level",0,1.5f},{"Pan",-1,1},{"Reverb Send",0,1},
        {"Bus A Send",0,1},{"Bus B Send",0,1},{"Bus C Send",0,1},{"Bus D Send",0,1},
        {"Key trim",-36,24},{"Threshold",-60,0},{"Makeup",0,18},
        {"High-pass",0,1000},{"Delay Mix",0,1},{"Reverb",0,1},
        {"Filter Cutoff",20,20000},{"Filter Q",.5f,8},{"Drive",0,30},
        {"Crush Mix",0,1},{"Chorus Mix",0,1},{"Stereo Width",0,2},{"Output Trim",-18,18},
        {"Bus E Send",0,1},{"Bus F Send",0,1},{"Bus G Send",0,1},{"Bus H Send",0,1},
        {"Bus I Send",0,1},{"Bus J Send",0,1},{"Bus K Send",0,1},{"Bus L Send",0,1},
        {"Bus M Send",0,1},{"Bus N Send",0,1},{"Bus O Send",0,1},{"Bus P Send",0,1}
    };
    static_assert(std::size(definitions)==count);
    return definitions[juce::jlimit(0,(int)count-1,k)];
}
float baseline(const Track& t,int k){
    if(k>=count)return juce::isPositiveAndBelow(k-count,(int)t.fxBindings.size())?t.fxBindings[k-count].initial:0.f;
    const float values[]{t.gain,t.pan,t.send,t.busSends[0],t.busSends[1],t.busSends[2],t.busSends[3],
        t.sidechainDb,t.compressorThreshold,t.makeupDb,t.highPassHz,t.delayMix,t.space,
        t.colourFx.cutoff,t.colourFx.resonance,t.colourFx.drive,t.colourFx.crushMix,t.colourFx.chorusMix,t.stereo.width,t.stereo.trimDb,
        t.busSends[4],t.busSends[5],t.busSends[6],t.busSends[7],
        t.busSends[8],t.busSends[9],t.busSends[10],t.busSends[11],
        t.busSends[12],t.busSends[13],t.busSends[14],t.busSends[15]};
    static_assert(std::size(values)==count);
    return values[juce::jlimit(0,(int)count-1,k)];
}
float at(const Track& t,int k,double beat,float manual) noexcept {
    if(k==t.touchTarget)return t.touchValue;
    const auto& v=t.automationClips;
    auto it=std::upper_bound(v.begin(),v.end(),beat,[k](double b,const auto& c){
        return k<c.target||(k==c.target&&b<c.start);
    });
    if(it==v.begin())return manual;
    const auto& c=*std::prev(it);
    if(c.target!=k||c.muted||c.points.empty()||beat>=c.start+c.length)return manual;
    return c.valueAt(beat-c.start);
}
AutomationClip slice(const AutomationClip& c,double a,double b){
    a=juce::jlimit(0.,c.length,a);b=juce::jlimit(a,c.length,b);
    AutomationClip result{c.target,c.start+a,b-a,c.muted,{}};
    if(c.points.empty()||a==b)return result;
    // An exponential curve restricted to a smaller interval stays exponential.
    // Scale its tension by the retained fraction to keep the exact same envelope.
    auto insert=[&](double x){
        AutomationPoint p{x-a,c.valueAt(x),0,0};
        auto end=std::upper_bound(c.points.begin(),c.points.end(),x,[](double at,const auto& v){return at<v.beat;});
        if(end!=c.points.begin()&&end!=c.points.end()&&x<b){
            const auto& old=*std::prev(end);p.shape=old.shape;
            p.curve=old.curve*(float)((std::min(b,end->beat)-x)/(end->beat-old.beat));
        }
        result.points.push_back(p);
    };
    insert(a);for(auto& p:c.points)if(p.beat>a&&p.beat<b)insert(p.beat);insert(b);
    return result;
}
void sort(Track& t){
    std::stable_sort(t.automationClips.begin(),t.automationClips.end(),[](auto& a,auto& b){
        return a.target==b.target?a.start<b.start:a.target<b.target;
    });
}
bool valid(const Track& t){
    if(t.automationClips.size()>2048||t.fxBindings.size()>128)return false;
    std::set<std::pair<juce::String,juce::String>> unique;
    for(const auto& b:t.fxBindings){
        const auto key=b.parameterId.isEmpty()?"index:"+juce::String(b.parameterIndex):"id:"+b.parameterId;
        if(b.slot.isEmpty()||b.slot.length()>96||b.parameterId.length()>256||b.name.isEmpty()||b.name.length()>128||
           b.parameterIndex<0||b.parameterIndex>65535||!std::isfinite(b.initial)||b.initial<0||b.initial>1||
           !unique.emplace(b.slot,key).second)return false;
    }
    size_t points=0;int prev=-1;double hi=0;
    for(const auto& c:t.automationClips){
        if(!juce::isPositiveAndBelow(c.target,(int)count+(int)t.fxBindings.size())||c.target<prev||c.points.size()<2||
           (points+=c.points.size())>65536||!std::isfinite(c.start)||!std::isfinite(c.length)||c.start<0||
           c.length<1./960.-1.e-9||c.start+c.length>65536.0000001||
           (c.target==prev&&c.start<hi-1.e-7))return false;
        hi=c.start+c.length;prev=c.target;
        double last=-1;
        auto range=spec(c.target);
        for(const auto& p:c.points){
            if(!std::isfinite(p.beat)||!std::isfinite(p.value)||!std::isfinite(p.curve)||
               p.beat<=last||p.beat<0||p.beat>c.length+1.e-8||p.shape<0||p.shape>2||
               std::abs(p.curve)>1||p.value<range.min||p.value>range.max)return false;
            last=p.beat;
        }
        if(c.points.front().beat!=0||std::abs(c.points.back().beat-c.length)>1.e-7)return false;
    }
    return true;
}
} // namespace automation
bool verifyAutomationClips(){
    Project p=emptyProject();
    auto& t=p.tracks.front();t.folder="Blue";p.collapsedFolders.insert(t.folder);
    t.clips[0].notes={{0,1,60,.7f,-.7f}};
    t.automationClips={{automation::level,18,4,false,{{0,0,.7f,2},{2,1,0,1},{3,.4f},{4,.2f}}},
                      {automation::pan,14,3,true,{{0,-1},{3,1}}}};
    const auto& c=t.automationClips.front();
    const auto part=automation::slice(c,.3,3.52);
    for(int i=0;i<32;++i)if(std::abs(part.valueAt(i*.1)-c.valueAt(.3+i*.1))>.00001f)return false;
    if(!automation::valid(t)||automation::at(t,0,20.99,0)!=1.f||automation::at(t,0,22,.8f)!=.8f||
        automation::at(t,1,15,.6f)!=.6f||p.endBeat()!=22)return false;
    Project copy;auto data=encode(p);
    if(decode(juce::JSON::parse(juce::JSON::toString(data)),copy).failed()||
        copy.tracks[0].automationClips!=t.automationClips||copy.tracks[0].folder!=t.folder||
        copy.collapsedFolders!=p.collapsedFolders||copy.tracks[0].clips[0].notes[0].pan!=-.7f)return false;
    data.getDynamicObject()->setProperty("version",7);
    if(decode(data,copy).failed()||copy.tracks[0].clips[0].notes.front().pan!=0||
       !copy.tracks[0].automationClips.empty()||!copy.tracks[0].folder.isEmpty())return false;
    auto overlap=c;overlap.start=20;t.automationClips.push_back(overlap);automation::sort(t);
    return !automation::valid(t)&&decode(encode(p),copy).failed();
}
} // namespace hw

bool hw::automation::verifyWriting(){
    auto p=emptyProject();
    auto& t=p.tracks.front();
    t.inserts={{"same","a"},{"same","b"}};
    t.fxBindings.push_back({t.inserts[1].uid,"17","Depth",3,.3f});
    const int k=count;
    t.automationClips={{k,0.,8.,false,{{0,.8f,-.31f,2},{8,.2f}}}};
    auto original=t.automationClips.front();
    if(!writeTake(t,{k,2,3,false,{{0,.23f},{1,.7f},{3,.1f}}})||t.automationClips.size()!=3)return false;
    if(at(t,k,3,.1f)!=.7f || std::abs(at(t,k,1,.1f)-original.valueAt(1))>1.e-5f ||
        std::abs(at(t,k,7,.1f)-original.valueAt(7))>1.e-5f)return false;
    auto old=t.automationClips;
    if(writeTake(t,{k,1,2,false,{{0,1.1f},{2,1.f}}})||old!=t.automationClips)return false;
    if(slotOf(t,k)!=1)return false;
    std::swap(t.inserts[0],t.inserts[1]);
    if(slotOf(t,k)!=0)return false;
    for(int i=0;i<=count;++i)if(menuTarget(displayIndex(i))!=i)return false;
    for(int i=0;i<limits21::buses;++i){
        t.busSends[i]=(i+1)*.0625f;
        const int target=busSendTarget(i);
        if(targetBusIndex(target)!=i||baseline(t,target)!=t.busSends[i]||menuTarget(busA+i)!=target)return false;
    }
    if(!writeTake(t,{busH,0,3,false,{{0,.25f},{3,.5f}}}))return false;
    p.busCount=limits21::buses;p.busOutput={3,1,0,1,8,5,0,4};t.sendsOnly=true;
    p.busSolo[0]=true;
    BusRouting routes(p);
    if(!routes.valid||routes.finalOutput(2)!=3||!routes.input[3]||routes.input[2]||!routes.pass[2]||
        BusRouting::accepts(p.busOutput,2,4))return false;
    Project copy;
    if(decode(juce::JSON::parse(juce::JSON::toString(encode(p))),copy).failed())return false;
    auto& c=copy.tracks[0];
    if(copy.busOutput!=p.busOutput||c.busSends!=t.busSends||!c.sendsOnly||c.fxBindings!=t.fxBindings||
       c.automationClips!=t.automationClips||slotOf(c,k)!=0)return false;
    c.inserts.erase(c.inserts.begin());
    if(slotOf(c,k)!=-1)return false;
    p.busOutput[2]=2;
    if(BusRouting(p).valid||decode(encode(p),copy).wasOk())return false;
    auto legacy=encode(emptyProject());legacy.getDynamicObject()->setProperty("version",8);
    return decode(legacy,copy).wasOk()&&copy.tracks.front().fxBindings.empty()&&!copy.tracks.front().sendsOnly;
}
