#include "Studio.h"
#include "BusEdit12.h"
#include "Notice12.h"
#include "FxPicker.h"
#include "AutomationOverview18.h"
#include "FxGestures.h"
#include "AutomationModes22.h"
#include "AutomationMonitor22.h"
#include <optional>

namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
String ko(const char* s){return String::fromUTF8(s);}
String valueLabel(int target,float v){
    if(target==automation::level)return v<=.0001f?String::fromUTF8("−∞ dB"):String(Decibels::gainToDecibels(v),1)+" dB";
    if(target==automation::pan)return std::abs(v)<.005?"C":String(v<0?"L ":"R ")+String(roundToInt(std::abs(v)*100));
    if(target==automation::highPass||target==automation::cutoff)return String(roundToInt(v))+" Hz";
    if(target==automation::resonance)return String(v,2)+" Q";
    if(target==automation::drive||target==automation::outputTrim||(target>=automation::keyTrim&&target<=automation::makeup))return String(v,1)+" dB";
    return String(roundToInt(v*100))+"%";
}
}
class AutomationLane final:public Component,public SettableTooltipClient,private Timer {
    Studio& s;
    Arrangement& a;
    Place12 place=Place12::track;
    TextButton mode{ko("트랙")},overview{ko("전체 레인")};
    bool master()const{return place==Place12::master;}
    int bus()const{return jmax(-1,(int)place);}
    Track* sourceTrack()const{return s.placeTrack(place);}
    std::array<std::unique_ptr<FxGestures>,limits21::inserts> listeners;
    std::optional<FxBinding> learned;
    int fxSlot=-1,fxParam=-1;
    bool changedKnob=false;
    float previousKnob=0;
    void detach(){for(auto& tap:listeners)tap.reset();}
    void watch(){
        if(!arm.getToggleState()||!current()||s.busy()||s.audio.isRecording()||s.audio.midiRecording()){
            detach();return;
        }
        auto& rack=sourceTrack()->inserts;
        for(int i=0;i<limits21::inserts;++i){
            auto& tap=listeners[(size_t)i];
            auto p=i<(int)rack.size()?s.audio.effectHandle(s.placeRow(place),i):nullptr;
            if(!p){tap.reset();continue;}
            if(!tap||tap->plugin!=p||tap->slot!=rack[i].uid)
                tap=std::make_unique<FxGestures>(s.audio,rack[i].uid,p);
        }
    }
    void receive(int slot,const FxGestures::Event& e){
        if(!current()||!arm.getToggleState()||!s.audio.isPlaying()||s.busy()||
           s.audio.isRecording()||s.audio.midiRecording())return;
        auto& tap=*listeners[slot];auto& t=*sourceTrack();
        if(e.phase==FxGestures::begin){
            if(latched&&fxSlot==slot&&fxParam==e.parameter&&resumeHold(e.beat))return;
            if(latched)finish(false,e.beat);
            if(writing||drag!=Drag::idle||slot>=(int)t.inserts.size()||t.inserts[slot].uid!=tap.slot||
                !isPositiveAndBelow(e.parameter,tap.plugin->getParameters().size()))return;
            auto* knob=tap.plugin->getParameters()[e.parameter];
            auto id=automation::parameterKey(knob);auto name=knob->getName(128);
            if(id.length()>256||name.isEmpty())return;
            int link=0;
            for(;link<(int)t.fxBindings.size();++link){
                const auto& b=t.fxBindings[link];
                if(b.slot==tap.slot&&automation::resolve(b,*tap.plugin)==e.parameter)break;
            }
            if(link>=128){s.showStatus(ko("FX Automation 연결 한도에 도달했습니다."));return;}
            if(link==(int)t.fxBindings.size())learned=FxBinding{tap.slot,id,name,e.parameter,e.amount};
            fxSlot=slot;fxParam=e.parameter;previousKnob=e.amount;changedKnob=false;
            target=automation::count+link;point=index=-1;chosenStart=-1;
            anchor=liveValue=e.amount;take={target,e.beat,0,false,{{0,trim()?0.f:e.amount}}};lastStamp=e.beat;writing=true;
            writeValue.setRange(0,1,0);writeValue.setValue(e.amount,dontSendNotification);
            updateButtons();startTimerHz(50);s.showStatus(ko("노브 기록 중  ·  ")+name);return;
        }
        if(!writing||latched||fxSlot!=slot||fxParam!=e.parameter)return;
        if(e.beat<lastStamp||e.beat>65536||take.points.size()>=16000){finish(false);return;}
        changedKnob|=std::abs(previousKnob-e.amount)>1.e-6f;
        capture(e.beat,e.amount);
        writeValue.setValue(e.amount,dontSendNotification);
        if(e.phase==FxGestures::end)releaseGesture();
        else repaint();
    }
    void consumeGestures(){
        for(int i=0;i<limits21::inserts;++i)if(listeners[i]){
            const bool idle=listeners[i]->consume([&](const auto& e){receive(i,e);});
            // A busy lock may drop an end callback on the audio thread.
            if(idle&&writing&&!latched&&fxSlot==i)releaseGesture();
        }
    }
    ComboBox destinations,shapes,writeMode;
    TextButton create{ko("+ 클립")},silence{"M"},part{ko("파트 MIDI")},close{"x"};
    TextButton duplicate{ko("복제")},remove{ko("삭제")};
    Slider curve,writeValue;
    TextButton arm{"Write"},pickFx{"+ FX"};
    bool writing=false,fromMixer=false,lockFader=false;
    AutomationClip take;
    double lastStamp=-1;
    bool latched=false;
    float anchor=0,liveValue=0;
    bool trim()const{return writeMode.getSelectedId()==3;}
    float adjusted(double now,float value)const{
        if(!trim())return value;
        const auto& t=*sourceTrack();const auto& range=automation::spec(target);
        auto manual=learned?previousKnob:automation::baseline(t,target);
        return jlimit(range.min,range.max,automation::at(t,target,now,manual)+value);
    }
    void capture(double now,float input){
        const float value=trim()?input-anchor:input;
        liveValue=adjusted(now,value);
        if(!learned)s.audio.touchAutomation(owner,target,liveValue);
        lastStamp=now;take.length=now-take.start;
        auto& pts=take.points;
        if(!pts.empty()&&take.length-pts.back().beat<1.e-8)pts.back().value=value;
        else if(pts.size()>=2&&pts.back().value==value&&pts[pts.size()-2].value==value&&pts[pts.size()-2].shape==0)
            pts.back().beat=take.length;
        else pts.push_back({take.length,value});
        repaint();
    }
    void sampleTake(bool force=false){
        if(!writing||!current()||latched||fxSlot>=0)return;
        const double now=s.audio.position();
        if(now+1.e-7<lastStamp||now>65536||take.points.size()>=16000){finish(false);return;}
        if(now<take.start||(!force&&now-lastStamp<1./240.))return;
        capture(now,(float)writeValue.getValue());
    }
    bool resumeHold(double now){
        if(!latched||now<lastStamp||now>65536||!current())return false;
        automation::holdUntil22(take,now);lastStamp=now;
        auto& pts=take.points;
        if(pts.size()>1&&pts[pts.size()-2].value==pts.back().value)pts[pts.size()-2].shape=1;
        latched=false;updateButtons();return true;
    }
    void releaseGesture(){
        if(!writing||latched)return;
        sampleTake(true);
        if(!writing)return;
        if(writeMode.getSelectedId()==2&&current()&&s.audio.isPlaying()&&(fxSlot<0||changedKnob)){
            latched=true;fromMixer=false;updateButtons();
            s.showStatus(ko("Latch  ·  마지막 값 유지 중   정지하면 저장   Esc로 취소"));
        }else finish(false);
    }
    void startWrite(bool mixer=false){
        if(latched&&fxSlot<0&&resumeHold(s.audio.position()))return;
        if(latched)finish(false);
        if(writing||s.busy()||!current()||!arm.getToggleState())return;
        if(!s.audio.isPlaying()){s.showStatus(ko("재생 중 Write 옆 슬라이더를 움직이세요."));return;}
        if(s.audio.isRecording()||s.audio.midiRecording()){s.showStatus(ko("다른 녹음을 먼저 마쳐 주세요."));return;}
        if(target>=automation::count&&automation::slotOf(*sourceTrack(),target)<0)return;
        if(refuses(target))return;
        writing=true;take={target,s.audio.position(),0,false,{}};
        const auto& t=*sourceTrack();
        anchor=mixer?automation::at(t,target,take.start,automation::baseline(t,target)):(float)writeValue.getValue();
        if(mixer&&trim())writeValue.setValue(anchor,dontSendNotification);
        lastStamp=take.start;take.points.reserve(512);
        sampleTake(true);updateButtons();startTimerHz(50);
    }
    void selectParameter(const FxBinding& choice){
        if(!current()||s.busy()||writing)return;
        auto& t=*sourceTrack();
        auto& binds=t.fxBindings;
        auto slot=std::find_if(t.inserts.begin(),t.inserts.end(),[&](auto& x){return x.uid==choice.slot;});
        if(slot==t.inserts.end())return;
        auto* processor=s.audio.effect(s.placeRow(place),(int)(slot-t.inserts.begin()));
        if(!processor)return;
        int idx=automation::resolve(choice,*processor);
        if(idx<0)return;
        auto existing=std::find_if(binds.begin(),binds.end(),[&](const auto& b){
            return b.slot==choice.slot && b.parameterId==choice.parameterId &&
                (b.parameterId.isNotEmpty()||b.parameterIndex==idx);
        });
        if(existing==binds.end()){
            if(binds.size()>=128){s.showStatus(ko("트랙의 FX Automation 한도는 128개입니다."));return;}
            auto binding=choice;
            binding.parameterIndex=idx; binding.initial=processor->getParameters()[idx]->getValue();
            if(!std::isfinite(binding.initial))return;
            binding.initial=jlimit(0.f,1.f,binding.initial);
            s.checkpoint();binds.push_back(binding);
            target=automation::count+(int)binds.size()-1;
            s.changed();
        }else target=automation::count+(int)(existing-binds.begin());
        chosenStart=-1;point=-1;sync();grabKeyboardFocus();
        s.showStatus(automation::label(t,target)+ko("   ·   + 클립으로 그리거나 Write로 녹음하세요."));
    }
    int target=0,index=-1,point=-1;
    double chosenStart=-1,pressBeat=0,offset=0,width=0,lastTime=-1;
    int startHeight=0,pressScreenY=0;
    enum class Drag{idle,body,edge,node,bend,height}drag=Drag::idle;
    AutomationClip original,preview;
    String owner;
    uint64_t seen=0;
    float pressY=0;
    bool valid=true,copying=false;
    static constexpr int left=222,top=36,rail=22;
    Rectangle<int> plot() const{return {left,top,getWidth()-left-15,getHeight()-top-8};}
    int x(double beat)const{return left+roundToInt((beat-a.offset)*a.beatWidth);}
    double timeAt(int px)const{return jlimit(0.,65536.,a.offset+(px-left)/a.beatWidth);}
    double snap(double v,bool fine=false)const{
        const double grid=(!fine&&s.snap>0)?s.snap:1./960.;
        return round(v/grid)*grid;
    }
    int y(float v)const{
        auto range=automation::spec(target);
        const auto u=target==automation::cutoff?std::log(jlimit(20.f,20000.f,v)/20.f)/std::log(1000.f):(v-range.min)/(range.max-range.min);
        return plot().getBottom()-6-roundToInt((plot().getHeight()-rail-12)*u);
    }
    float valueAt(int py)const{
        auto range=automation::spec(target);
        float v=jlimit(0.f,1.f,(plot().getBottom()-6-py)/(float)jmax(1,plot().getHeight()-rail-12));
        if(target==automation::cutoff)return jlimit(20.f,20000.f,20.f*std::pow(1000.f,v));
        return jlimit(range.min,range.max,range.min+v*(range.max-range.min));
    }
    int selectedShape() const{return jmax(0,shapes.getSelectedId()-1);}
    bool current()const{return sourceTrack()&&owner==sourceTrack()->id&&s.revision()==seen;}
    AutomationClip* active(){
        if(!current()||index<0||index>=(int)sourceTrack()->automationClips.size())return nullptr;
        auto& c=sourceTrack()->automationClips[(size_t)index];
        return c.target==target&&c.start==chosenStart?&c:nullptr;
    }
    bool fits(const AutomationClip& c,int skip=-1)const{
        if(!current()||c.start<0||c.length<1./960.-1.e-8||c.start+c.length>65536.0000001)return false;
        auto& items=sourceTrack()->automationClips;
        if(skip<0&&items.size()>=2048)return false;
        size_t points=c.points.size();
        for(int i=0;i<(int)items.size();++i){
            if(i==skip)continue;
            auto& old=items[i];points+=old.points.size();
            if(old.target==c.target&&c.start<old.start+old.length-1.e-7&&c.start+c.length>old.start+1.e-7)return false;
        }
        return points<=65536;
    }
    void sync(bool refocus=false){
        auto* t=sourceTrack();index=-1;
        if(!t){detach();owner.clear();arm.setToggleState(false,dontSendNotification);setEnabled(false);return;}
        if(!isEnabled())setEnabled(true);
        if(owner!=t->id){detach();owner=t->id;refocus=true;point=-1;arm.setToggleState(false,dontSendNotification);}
        const int targetCount=automation::count+(int)t->fxBindings.size();
        if(!isPositiveAndBelow(target,targetCount))target=automation::level;
        seen=s.revision();
        double now=s.audio.position();
        if(refocus){
            chosenStart=-1;
            bool available=false;
            for(auto& c:t->automationClips)available|=c.target==target;
            if(!available&&!t->automationClips.empty())target=t->automationClips.front().target;
        }
        std::vector<int> counts((size_t)targetCount,0);
        const int busCount=jlimit(1,limits21::buses,s.project.busCount);
        const auto hidden=[&](int i){return master()?(i>0&&i<automation::count):targetBusIndex(i)>=busCount||(bus()>=0&&targetBusIndex(i)==bus());};
        if(hidden(target))target=automation::level;
        bool same=true;
        int shownTargets=0;
        for(int i=0;i<targetCount;++i){
            const bool wanted=!hidden(i);
            shownTargets+=wanted;
            same&=wanted==(destinations.indexOfItemId(i+1)>=0);
        }
        if(!same||destinations.getNumItems()!=shownTargets){
            destinations.clear(dontSendNotification);
            for(int n=0;n<targetCount;++n){
                const int i=automation::menuTarget(n);
                if(hidden(i))continue;
                if(i==automation::count)destinations.addSeparator();
                destinations.addItem(automation::label(*t,i),i+1);
            }
        }
        auto& items=t->automationClips;
        for(int i=0;i<(int)items.size();++i){
            const auto& c=items[i];if(!isPositiveAndBelow(c.target,targetCount))continue;++counts[c.target];
            if(c.target!=target)continue;
            if((refocus||chosenStart<0)?(index<0||(now>=c.start&&now<c.start+c.length)):c.start==chosenStart)index=i;
        }
        for(int i=0;i<targetCount;++i){
            if(hidden(i))continue;
            String label=automation::label(*t,i);
            if(counts[i])label+=String::fromUTF8("   · ")+String(counts[i]);
            if(destinations.getItemText(destinations.indexOfItemId(i+1))!=label)destinations.changeItemText(i+1,label);
        }
        destinations.setSelectedId(target+1,dontSendNotification);
        destinations.setTooltip(automation::label(*t,target));
        const auto& bounds=automation::spec(target);
        writeValue.setRange(bounds.min,bounds.max,0.);
        if(target==automation::cutoff)writeValue.setSkewFactorFromMidPoint(632.46);
        else writeValue.setSkewFactor(1.);
        if(!writing&&!writeValue.isMouseButtonDown())
            writeValue.setValue(automation::at(*t,target,now,automation::baseline(*t,target)),dontSendNotification);
        pickFx.setEnabled(!t->inserts.empty()&&!writing);
        chosenStart=index<0?-1:items[index].start;
        updateButtons();
    }
    void updateButtons(){
        auto* c=active();
        silence.setToggleState(c&&c->muted,dontSendNotification);
        duplicate.setEnabled(c&&!writing);remove.setEnabled(c&&!writing);silence.setEnabled(c&&!writing);
        destinations.setEnabled(!writing);create.setEnabled(!writing);shapes.setEnabled(!writing);
        pickFx.setEnabled(!writing&&sourceTrack()&&!sourceTrack()->inserts.empty());
        const bool connected=target<automation::count||(sourceTrack()&&automation::slotOf(*sourceTrack(),target)>=0);
        arm.setEnabled(connected||writing);
        writeMode.setEnabled(!writing);overview.setEnabled(!writing);
        writeValue.setEnabled(connected&&arm.getToggleState()&&!fromMixer);
        part.setEnabled(place==Place12::track&&s.clip()!=nullptr&&!writing);mode.setEnabled(!writing);
        if(fxSlot>=0)writeValue.setEnabled(false);
        if(c){
            if(point<0||point>=(int)c->points.size())point=0;
            auto& p=c->points[jmin(point,(int)c->points.size()-2)];
            shapes.setSelectedId(p.shape+1,dontSendNotification);
            if(!curve.isMouseButtonDown())curve.setValue(p.curve,dontSendNotification);
        }
        curve.setEnabled(!writing&&shapes.getSelectedId()==3);
        repaint();
    }
    // A curve on the send of a bus connects the two buses, whatever its values are.
    bool refuses(int wanted,bool muted=false){
        const int to=targetBusIndex(wanted);
        if(bus()<0||to<0||muted)return false;
        const auto loop=busEdit::loopAfter(s.project,[&](Project& p){p.master.channels[(size_t)bus()].busSends[(size_t)to]=1;});
        if(loop.isEmpty())return false;
        s.showStatus(busEdit::refusal(loop));showNotice12(*this,busEdit::refusal(loop));
        return true;
    }
    int segment(const AutomationClip& c)const{return jlimit(0,(int)c.points.size()-2,point);}
    void commit(AutomationClip c,bool add=false){
        if(!sourceTrack()||s.busy()||!current())return;
        if(!fits(c,add?-1:index)){s.showStatus(ko("다른 클립과 겹치거나 편집 범위를 벗어났습니다."));return;}
        auto& t=*sourceTrack();
        if(!add&&(!active()||c==*active())){updateButtons();return;}
        if(refuses(c.target,c.muted))return;
        s.checkpoint();chosenStart=c.start;
        if(add)t.automationClips.push_back(std::move(c));
        else t.automationClips[index]=std::move(c);
        automation::sort(t);s.changed();sync();
    }
    void addClip(double at=-1){
        if(!current())sync();
        if(!current())return;
        auto range=a.selectionBeats();
        if(!range.isEmpty()&&at<0)at=range.getStart();
        else{range={};if(at<0)at=s.audio.position();}
        double start=jmax(0.,snap(at));
        double length=range.isEmpty()?s.project.barLength(start):range.getLength();
        if(!range.isEmpty())start=range.getStart();
        if(range.isEmpty()){
            for(const auto& old:sourceTrack()->automationClips)if(old.target==target){
                if(start>=old.start-1.e-7&&start<old.start+old.length-1.e-7)start=old.start+old.length;
                else if(old.start>start)length=jmin(length,old.start-start);
            }
        }
        const float v=automation::baseline(*sourceTrack(),target);
        AutomationClip c{target,start,length,false,{{0,v,(float)curve.getValue(),selectedShape()},{length,v}}};
        point=0;commit(c,true);a.showBeat(start);grabKeyboardFocus();
    }
    void copyClip(){
        if(auto* c=active()){
            auto d=*c;d.start+=d.length;
            for(auto& old:sourceTrack()->automationClips)if(old.target==target&&old.start+old.length>d.start&&old.start<d.start+d.length)d.start=old.start+old.length;
            commit(d,true);a.showBeat(d.start);
        }
    }
    void erase(){
        if(!active()||s.busy())return;
        s.checkpoint();auto& clips=sourceTrack()->automationClips;
        clips.erase(clips.begin()+index);chosenStart=-1;point=-1;s.changed();sync();
    }
    void mute(){
        if(auto* c=active()){auto d=*c;d.muted=!d.muted;commit(d);}
    }
    void setShape(){
        curve.setEnabled(selectedShape()==2);
        if(auto* c=active()){
            auto d=*c;auto& p=d.points[segment(d)];
            p.shape=selectedShape();
            if(p.shape==2&&p.curve==0)p.curve=.35f;
            commit(d);
        }
    }
    void cancel(){
        if(drag!=Drag::idle&&drag!=Drag::height&&sourceTrack())s.audio.updateMixer(s.project);
        drag=Drag::idle;valid=true;copying=false;sync();
    }
    void timerCallback()override{
        if(s.busy())return;
        if(!sourceTrack()&&!isEnabled())return;
        if(!writing)watch();
        if(arm.getToggleState()&&current())consumeGestures();
        if(writing){
            const auto now=s.audio.position();
            if(!current()||!s.audio.isPlaying()||now+1.e-7<lastStamp||now>65536)finish(false);
            else if(latched){automation::holdUntil22(take,now);lastStamp=now;}
            else if(fxSlot>=0&&trim()&&changedKnob){
                liveValue=adjusted(now,take.points.back().value);
                if(!learned)s.audio.touchAutomation(owner,target,liveValue);
            }else sampleTake();
        }
        if(!current()){
            drag=Drag::idle;if(!sourceTrack()&&bus()>=0)selectPlace(Place12::track);sync();repaint();
        }
        if(lastTime!=s.audio.position()||offset!=a.offset||width!=a.beatWidth){
            if(!writing&&!writeValue.isMouseButtonDown()&&sourceTrack())
                writeValue.setValue(automation::at(*sourceTrack(),target,s.audio.position(),automation::baseline(*sourceTrack(),target)),dontSendNotification);
            lastTime=s.audio.position();offset=a.offset;width=a.beatWidth;repaint();
        }
    }
    void chooseTarget(){
        if(!sourceTrack())return;
        if(drag!=Drag::idle)cancel();
        target=jlimit(0,automation::count+(int)sourceTrack()->fxBindings.size()-1,destinations.getSelectedId()-1);
        chosenStart=-1;point=-1;sync();
        if(!active()){shapes.setSelectedId(1,dontSendNotification);curve.setEnabled(false);}
        grabKeyboardFocus();
    }
    void showValue(const AutomationClip& c){
        const auto& p=c.points[jlimit(0,(int)c.points.size()-1,point)];
        s.showStatus(automation::label(*sourceTrack(),target)+"   "+valueLabel(target,p.value)+"    "+String(c.start+p.beat,3)+" beat");
    }
public:
    void selectSoundParameter(int parameter){
        if(!isPositiveAndBelow(parameter,(int)automation::count)||!sourceTrack())return;
        finish(false);sync();
        target=parameter;point=-1;chosenStart=-1;sync();repaint();
    }
    String placeName(Place12 p)const{
        return p==Place12::track?ko("트랙"):p==Place12::master?String("Master"):busOut::letter((int)p);
    }
    void choosePlace(){
        PopupMenu m;
        m.addItem(1,ko("선택 트랙"),s.track()!=nullptr,place==Place12::track);
        m.addItem(2,"Master",true,master());
        m.addSeparator();
        for(int k=0;k<s.project.busCount;++k){
            const auto* t=busOut::at(s.project,k);
            m.addItem(3+k,busOut::letter(k)+(busOut::named(s.project,k)?"   "+busOut::name(s.project,k):String())+
                (t&&!t->automationClips.empty()?"   "+String::charToString(0x00b7)+" "+String((int)t->automationClips.size()):String()),true,bus()==k);
        }
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(&mode),[safe=SafePointer<AutomationLane>(this)](int i){
            if(!safe||!i||safe->s.busy()||i-3>=safe->s.project.busCount)return;
            safe->selectPlace(i==1?Place12::track:i==2?Place12::master:busPlace(i-3));
        });
    }
    void selectPlace(Place12 next){
        if(place==next)return;
        finish(false);detach();place=next;drag=Drag::idle;owner.clear();
        mode.setButtonText(placeName(place));mode.setToggleState(place!=Place12::track,dontSendNotification);destinations.clear(dontSendNotification);
        target=automation::level;chosenStart=-1;point=-1;
        sync(true);repaint();
    }
    std::optional<float> monitor(const Track& t,int k)const{
        if(writing&&target==k&&owner==t.id&&current())return liveValue;
        return {};
    }
    bool fromFader(const String& id,int parameter,float value){
        if(lockFader)return false;
        if(!sourceTrack()||sourceTrack()->id!=id||s.busy()||!s.audio.isPlaying()||
           !arm.getToggleState()||s.audio.isRecording()||s.audio.midiRecording())return false;
        if(!current()){if(writing)finish(true);else sync();}
        if(!current()||!arm.getToggleState())return false;
        if(latched){
            if(fxSlot<0&&target==parameter&&resumeHold(s.audio.position())){fromMixer=true;updateButtons();}
            else finish(false);
        }
        if(writing&&(!fromMixer||target!=parameter))return false;
        if(!writing){
            if(parameter!=target){target=parameter;point=-1;chosenStart=-1;sync();}
            startWrite(true);fromMixer=writing;updateButtons();
        }
        if(!writing)return false;
        writeValue.setValue(value,dontSendNotification);sampleTake(true);
        return true;
    }
    bool finish(bool discard,double until=-1.){
        if(!writing)return false;
        if(latched&&!discard)automation::holdUntil22(take,until<0?s.audio.position():until);
        if(trim()&&std::none_of(take.points.begin(),take.points.end(),[](const auto& p){return p.value!=0;}))discard=true;
        if(fromMixer)lockFader=true;
        writing=fromMixer=latched=false;startTimerHz(24);s.audio.releaseAutomation();
        bool stored=false;
        if(fxSlot>=0&&!changedKnob)discard=true;
        // A first Write gesture has no runtime lane to restore its dry value.
        // Keep the last automation point out of the undo and plug-in snapshots.
        if(fxSlot>=0&&listeners[fxSlot]&&isPositiveAndBelow(fxParam,listeners[fxSlot]->plugin->getParameters().size())){
            const auto value=learned||discard||!current()?previousKnob:automation::baseline(*sourceTrack(),target);
            listeners[fxSlot]->plugin->getParameters()[fxParam]->setValue(value);
        }
        if(!discard&&!s.busy()&&current()&&take.points.size()>1&&take.length>=1./960.){
            auto& original=*sourceTrack();
            Track candidate;
            candidate.fxBindings=original.fxBindings;
            if(learned)candidate.fxBindings.push_back(*learned);
            candidate.automationClips=original.automationClips;
            const auto start=take.start;
            if((!trim()||automation::resolveTrim22(original,take,learned?previousKnob:automation::baseline(original,target)))&&
               automation::writeTake(candidate,std::move(take))){
                s.checkpoint();
                if(learned)original.fxBindings.swap(candidate.fxBindings);
                original.automationClips.swap(candidate.automationClips);
                chosenStart=start;point=0;stored=true;s.changed();
            }
        }
        learned.reset();fxSlot=fxParam=-1;
        take={};sync();updateButtons();
        s.showStatus(stored?ko("Automation 녹음 완료"):discard?ko("Automation 녹음 취소"):ko("짧은 조작이거나 편집 대상이 바뀌어 녹음을 저장하지 않았습니다."));
        return true;
    }
    void endFader(){if(fromMixer)releaseGesture();lockFader=false;}
    void flush(){if(current())consumeGestures();}
    void openPicker(int filter=-1){
        if(!sourceTrack()||s.busy()||writing)return;
        sync();
        auto picker=std::make_unique<FxPicker>(s,filter,[safe=SafePointer<AutomationLane>(this),id=owner](FxBinding binding){
            if(safe&&safe->owner==id)safe->selectParameter(binding);
        },place);
        if(!picker->available()){s.showStatus(ko("이 트랙에서 자동화할 수 있는 Insert 파라미터가 없습니다."));return;}
        CallOutBox::launchAsynchronously(std::move(picker),pickFx.getScreenBounds(),nullptr);
    }
    explicit AutomationLane(Studio& ownerStudio):s(ownerStudio),a(s.arrangement){
        setComponentID("automationLane");setWantsKeyboardFocus(true);
        addAndMakeVisible(overview);
        overview.onClick=[this]{s.openUtility(ko("Automation · 전체 레인"),s.makeAutomationOverview(place));s.settingsWindow->setResizeLimits(680,360,2400,1500);};
        addAndMakeVisible(writeValue);writeValue.setTitle("Automation Write");
        writeValue.setSliderStyle(Slider::LinearHorizontal);
        writeValue.setTextBoxStyle(Slider::NoTextBox,false,0,0);
        writeValue.setScrollWheelEnabled(false);
        arm.setComponentID("automationArm");writeValue.setComponentID("automationValue");
        writeMode.setComponentID("automationMode");writeMode.setTitle("Write mode");
        writeMode.addItemList({"Touch","Latch","Trim"},1);writeMode.setSelectedId(1,dontSendNotification);
        writeMode.setTooltip(ko("Touch   드래그한 구간만 기록\nLatch   손을 떼도 정지할 때까지 마지막 값 유지\nTrim   기존 곡선에 움직인 만큼 더하거나 빼기"));
        writeMode.onChange=[this]{if(!writing)sync();};
        writeValue.onDragStart=[this]{if(!current()){if(writing)finish(true);else sync();}startWrite();};
        writeValue.onValueChange=[this]{if(writing)sampleTake(true);};
        writeValue.onDragEnd=[this]{if(!fromMixer&&fxSlot<0)releaseGesture();};
        arm.setClickingTogglesState(true);
        arm.setColour(TextButton::buttonOnColourId,studio_ui::warning);
        arm.setColour(TextButton::textColourOnId,studio_ui::bg);
        mode.setTooltip(ko("트랙 · Master · Bus Automation 선택"));
        mode.onClick=[this]{choosePlace();};
        arm.onClick=[this]{finish(false);if(!current())sync();watch();updateButtons();};
        arm.setTooltip(ko("재생 중 레인 슬라이더, Mixer 페이더 또는 Insert 창의 노브를 드래그해 녹음합니다.\nEsc로 취소"));
        writeValue.setTooltip(ko("Write를 켜고 재생 중 드래그하세요."));
        pickFx.setTooltip(ko("Mixer에서 추가한 Insert의 노브를 Automation에 연결합니다."));
        pickFx.onClick=[this]{openPicker();};
        for(auto* b:{&create,&silence,&part,&close,&duplicate,&remove,&arm,&pickFx,&mode}){
            addAndMakeVisible(b);b->setWantsKeyboardFocus(false);
        }
        for(auto* b:{&destinations,&shapes,&writeMode}){
            addAndMakeVisible(b);b->setScrollWheelEnabled(false);
        }
        for(int n=0;n<automation::count;++n){
            const int i=automation::menuTarget(n);
            destinations.addItem(automation::spec(i).name,i+1);
        }
        destinations.setTitle("Automation target");shapes.setTitle("Segment");
        shapes.addItemList({"Linear","Step","Curve"},1);shapes.setSelectedId(1,dontSendNotification);
        destinations.onChange=[this]{chooseTarget();};shapes.onChange=[this]{setShape();};
        addAndMakeVisible(curve);
        curve.setRange(-1,1,.01);curve.setDoubleClickReturnValue(true,0);curve.setScrollWheelEnabled(false);
        curve.setSliderStyle(Slider::LinearHorizontal);curve.setTextBoxStyle(Slider::NoTextBox,false,0,0);
        curve.setTooltip(ko("선택한 점 다음 구간의 곡률\n더블클릭하면 직선으로 복원"));
        curve.onDragStart=[this]{if(active()){drag=Drag::bend;preview=*active();}};
        curve.onDragEnd=[this]{if(drag==Drag::bend){drag=Drag::idle;commit(preview);}};
        curve.onValueChange=[this]{
            if(auto* c=active()){
                auto d=*c;auto& p=d.points[segment(d)];p.shape=2;p.curve=(float)curve.getValue();
                if(drag==Drag::bend){preview=d;repaint();}else commit(d);
            }
        };
        create.onClick=[this]{addClip();};duplicate.onClick=[this]{copyClip();};
        silence.onClick=[this]{mute();};remove.onClick=[this]{erase();};
        part.onClick=[this]{s.openPartAutomation();};
        close.onClick=[this]{MessageManager::callAsync([safe=Component::SafePointer<AutomationLane>(this)]{if(safe)safe->s.openAutomation();});};
        create.setTooltip(ko("선택한 눈금 범위에 클립 추가\n선택이 없으면 재생 위치부터 한 마디"));
        part.setTooltip(ko("선택한 MIDI 파트의 악기 매개변수와 CC · Shift+A"));
        silence.setTooltip(ko("이 Automation만 끄고 수동 값 사용"));
        setTooltip(ko("빈 곳 더블클릭   클립 추가\n클립 위 클릭   점 추가\n점 우클릭   점 삭제\n제목줄 드래그   이동 · 끝 드래그   길이 조절"));
        sync(true);startTimerHz(24);
    }
    ~AutomationLane()override{stopTimer();if(writing)s.audio.releaseAutomation();}
    void resized()override{
        int h=25;
        destinations.setBounds(10,39,200,27);create.setBounds(10,74,84,h);
        silence.setBounds(100,74,37,h);part.setBounds(143,74,67,h);
        shapes.setBounds(10,107,98,h);curve.setBounds(114,107,96,h);
        arm.setBounds(left+6,7,64,23);
        writeMode.setBounds(left+76,7,88,23);
        writeValue.setBounds(left+170,7,jlimit(48,147,getWidth()-left-562),23);
        pickFx.setBounds(150,7,60,23);mode.setBounds(10,7,81,23);
        overview.setBounds(getWidth()-385,7,86,23);
        close.setBounds(getWidth()-41,7,31,23);
        duplicate.setBounds(getWidth()-178,7,58,23);remove.setBounds(getWidth()-113,7,58,23);
    }
    void paint(Graphics& g)override{
        using namespace studio_ui;
        g.fillAll(bg);g.setColour(panel);g.fillRect(0,0,left,getHeight());
        g.setColour(line);g.drawHorizontalLine(0,0,(float)getWidth());g.drawVerticalLine(left-1,0,(float)getHeight());
        g.setColour(muted);g.fillRoundedRectangle((float)getWidth()/2-18,2,36,2,1);
        auto label=[&](String text,Rectangle<int> bounds,Colour colour,int size=14){
            g.setColour(colour);g.setFont(FontOptions((float)size));g.drawText(displayText(text),bounds,Justification::centredLeft,true);
        };
        auto* t=sourceTrack();
        label(latched?"HOLD":writing?"REC":master()?"OUT":bus()>=0?"BUS":"TRK",{101,7,45,24},writing?warning:accent,14);
        if(!t)return;
        const int tx=writeValue.getRight()+9;
        if(overview.getX()-tx>=52)label(learned?learned->name:t->name,{tx,7,overview.getX()-tx-4,24},t->colour,15);
        auto currentValue=writing?liveValue:automation::at(*t,target,s.audio.position(),automation::baseline(*t,target));
        label(valueLabel(target,currentValue),{getWidth()-293,6,108,24},ink);
        auto area=plot();g.reduceClipRegion(area);
        g.setColour(bg.brighter(.025f));g.fillRect(area);
        int step=a.beatWidth>13?1:4;
        for(int beat=jmax(0,(int)a.offset/step*step);x(beat)<area.getRight();beat+=step){
            g.setColour(line.withAlpha(beat%4==0?.9f:.38f));g.drawVerticalLine(x(beat),(float)top,(float)area.getBottom());
        }
        for(int n=0;n<5;++n){
            g.setColour(line.withAlpha(.35f));g.drawHorizontalLine(area.getY()+rail+5+(area.getHeight()-rail-10)*n/4,left,(float)area.getRight());
        }
        const int base=y(automation::baseline(*t,target));
        g.setColour(keyWhite.withAlpha(.45f));g.drawHorizontalLine(base,left,(float)area.getRight());
        if(!a.selectionBeats().isEmpty()){
            auto range=a.selectionBeats();
            g.setColour(accent.withAlpha(.09f));g.fillRect(x(range.getStart()),top,x(range.getEnd())-x(range.getStart()),area.getHeight());
        }
        if(!writing&&std::none_of(t->automationClips.begin(),t->automationClips.end(),[this](auto& c){return c.target==target;})){
            label(ko("더블클릭해서 Automation Clip 추가"),{left+18,top+4,390,25},muted);
        }
        for(int i=0;i<(int)t->automationClips.size();++i){
            auto& item=t->automationClips[i];
            if(item.target!=target)continue;
            const bool selected=current()&&i==index;
            const bool editing=selected&&drag!=Drag::idle&&drag!=Drag::height;
            const auto& c=editing?preview:item;
            int l=x(c.start),r=x(c.start+c.length);
            if(l>=area.getRight()||r<left)continue;
            auto colour=editing&&!valid?warning:t->colour;
            if(c.muted)colour=muted;
            int lo=jmax(l,left),hi=jmin(area.getRight(),r);
            Rectangle<int> bounds{l,top,jmax(1,r-l),area.getHeight()};
            g.setColour(colour.withAlpha(.08f));g.fillRect(bounds);
            g.setColour(colour.withAlpha(selected?.45f:.23f));g.fillRect(l,top,r-l,rail);
            if(r-l>=54)label((c.muted?"[M] ":"")+automation::label(*t,target),{l+6,top,jmax(0,r-l-20),rail},ink,13);
            g.setColour(colour.withAlpha(selected?1.f:.65f));g.drawRect(bounds,selected?2:1);
            g.fillRect(r-7,top+5,2,rail-10);
            Path path;
            for(int px=lo;px<=hi;++px){
                float yy=(float)y(c.valueAt(timeAt(px)-c.start));
                if(px==lo)path.startNewSubPath((float)px,yy);else path.lineTo((float)px,yy);
            }
            g.strokePath(path,PathStrokeType(selected?2.f:1.35f));
            path.lineTo((float)hi,(float)area.getBottom());path.lineTo((float)lo,(float)area.getBottom());path.closeSubPath();
            g.setColour(colour.withAlpha(.12f));g.fillPath(path);
            for(int j=0;j<(int)c.points.size();++j){
                auto& p=c.points[j];
                float cx=(float)x(c.start+p.beat),cy=(float)y(p.value);
                if(cx<left-5||cx>area.getRight()+5)continue;
                const float radius=selected&&point==j?5.f:3.8f;
                g.setColour(bg);g.fillEllipse(cx-radius-1,cy-radius-1,2*radius+2,2*radius+2);
                g.setColour(selected&&point==j?warning:colour);g.fillEllipse(cx-radius,cy-radius,2*radius,2*radius);
            }
        }
        if(writing&&take.points.size()>1){
            Path recorded;bool first=true;
            if(trim()){
                int lo=jmax(left,x(take.start)),hi=jmin(area.getRight(),x(take.start+take.length));
                for(int xx=lo;xx<=hi;++xx){
                    auto beat=timeAt(xx);
                    auto yy=(float)y(adjusted(beat,take.valueAt(beat-take.start)));
                    if(first)recorded.startNewSubPath((float)xx,yy);else recorded.lineTo((float)xx,yy);
                    first=false;
                }
            }else{
                bool stepHold=false;float prev=0;
                for(auto& p:take.points){
                    float xx=(float)x(take.start+p.beat),yy=(float)y(p.value);
                    if(first)recorded.startNewSubPath(xx,yy);
                    else{if(stepHold)recorded.lineTo(xx,prev);recorded.lineTo(xx,yy);}
                    first=false;prev=yy;stepHold=p.shape==1;
                }
            }
            g.setColour(warning);g.strokePath(recorded,PathStrokeType(2.4f));
        }
        g.setColour(ink.withAlpha(.82f));g.drawVerticalLine(x(s.displayedBeat()),(float)top,(float)area.getBottom());
    }
    void mouseDown(const MouseEvent& e)override{
        if(s.busy()||!sourceTrack()||writing)return;
        grabKeyboardFocus();
        if(!current())sync();
        pressY=e.position.y;
        if(e.y<6){drag=Drag::height;startHeight=getHeight();pressScreenY=e.getScreenY();return;}
        if(!plot().contains(e.getPosition()))return;
        auto& items=sourceTrack()->automationClips;
        int hit=-1,nearby=-1;
        for(int i=0;i<(int)items.size();++i){
            auto& c=items[i];if(c.target!=target)continue;
            int l=x(c.start),r=x(c.start+c.length);
            if(e.x>=l&&e.x<r)hit=i;
            if(e.y<top+rail&&std::abs(e.x-r)<=4){hit=i;break;}
            if(e.y>=top+rail)for(int j=0;j<(int)c.points.size();++j){
                auto& p=c.points[j];
                if(std::abs(e.x-x(c.start+p.beat))<=5&&std::abs(e.y-y(p.value))<=6){hit=i;nearby=j;break;}
            }
            if(nearby>=0)break;
        }
        if(hit<0){
            index=point=-1;chosenStart=-1;updateButtons();
            if(e.getNumberOfClicks()==2)addClip(timeAt(e.x));
            return;
        }
        index=hit;point=nearby;chosenStart=items[index].start;preview=original=items[index];
        valid=true;copying=false;pressBeat=timeAt(e.x);
        if(e.mods.isPopupMenu()){
            if(nearby>0&&nearby+1<(int)preview.points.size()){
                preview.points.erase(preview.points.begin()+nearby);point=nearby-1;commit(preview);
            }else if(e.y<top+rail)mute();
            else if(nearby>=0)s.showStatus(ko("Automation 클립의 처음과 끝 점은 삭제할 수 없습니다."));
            else updateButtons();
            return;
        }
        if(e.y<top+rail){
            drag=std::abs(e.x-x(original.start+original.length))<=8?Drag::edge:Drag::body;
            copying=e.mods.isCommandDown()&&drag==Drag::body;point=0;
        }else{
            if(point<0){
                double b=snap(pressBeat,e.mods.isAltDown())-original.start;
                b=jlimit(0.,original.length,b);
                auto& pts=preview.points;
                auto it=std::lower_bound(pts.begin(),pts.end(),b,[](auto& p,double v){return p.beat<v;});
                if(it!=pts.begin()&&(it==pts.end()||std::abs(std::prev(it)->beat-b)<1.e-6))--it;
                point=(int)(it-pts.begin());
                if(std::abs(it->beat-b)<1.e-6)it->value=valueAt(e.y);
                else pts.insert(it,{b,valueAt(e.y),0,selectedShape()});
            }
            drag=Drag::node;
            showValue(preview);
        }
        updateButtons();
    }
    void mouseDrag(const MouseEvent& e)override{
        if(drag==Drag::height){
            s.laneHeight=jlimit(143,jmax(143,s.getHeight()-303),startHeight+pressScreenY-e.getScreenY());s.resized();return;
        }
        if(!current()||drag==Drag::idle||drag==Drag::bend)return;
        auto pos=timeAt(e.x);bool fine=e.mods.isAltDown();
        if(drag==Drag::body)preview.start=jmax(0.,snap(original.start+pos-pressBeat,fine));
        else if(drag==Drag::edge){
            auto length=jmax(1./960.,snap(pos,fine)-original.start);
            for(size_t i=0;i<preview.points.size();++i)
                preview.points[i].beat=original.points[i].beat*length/original.length;
            preview.length=length;
        }else if(drag==Drag::node){
            auto& pts=preview.points;auto& p=pts[point];
            if(point>0&&point+1<(int)pts.size()){
                auto lo=pts[point-1].beat+1.e-6,hi=pts[point+1].beat-1.e-6;
                if(hi>lo)p.beat=jlimit(lo,hi,snap(pos,fine)-preview.start);
            }
            p.value=valueAt(e.y);showValue(preview);
        }
        valid=fits(preview,copying?-1:index);repaint();
    }
    void mouseUp(const MouseEvent&)override{
        auto before=drag;drag=Drag::idle;
        if(before==Drag::idle||before==Drag::height||before==Drag::bend||!current())return;
        if(before==Drag::body&&copying&&preview.start==original.start)copying=false;
        if(!valid){s.showStatus(ko("다른 클립과 겹칠 수 없습니다."));cancel();return;}
        commit(preview,copying);copying=false;
    }
    void mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& w)override{
        if(drag!=Drag::idle)return;
        if(e.mods.isCommandDown())a.zoom(std::exp(w.deltaY*1.2),e.position.x);
        else{
            const auto next=jlimit(0.,65532.,a.offset-(w.deltaX!=0?w.deltaX:w.deltaY)*12);
            if(next!=a.offset)a.manualScroll();
            a.offset=next;a.resized();a.repaint();
        }
        repaint();
    }
    bool keyPressed(const KeyPress& k)override{
        if(k.getKeyCode()==KeyPress::escapeKey){if(!finish(true))cancel();return true;}
        if(writing)return false;
        if(drag!=Drag::idle)return true;
        if(k.getKeyCode()==KeyPress::deleteKey||k.getKeyCode()==KeyPress::backspaceKey){
            // A selected point goes first. The clip itself needs its two end points.
            if(active()&&point>0&&point+1<(int)active()->points.size()){
                auto next=*active();next.points.erase(next.points.begin()+point);point-=1;commit(next);
            }else erase();
            return true;
        }
        if(k.getKeyCode()=='D'&&k.getModifiers().isCommandDown()){copyClip();return true;}
        if(k.getKeyCode()=='M'&&k.getModifiers().isAltDown()){mute();return true;}
        return false;
    }
};
void Studio::editAutomationTrack(int ti){
    if(!isPositiveAndBelow(ti,(int)project.tracks.size())||busy())return;
    if(selectedTrack!=ti)select(ti,project.tracks[ti].clips.empty()?-1:0);
    if(!automationLane){
        automationLane=std::make_unique<AutomationLane>(*this);
        addAndMakeVisible(*automationLane);resized();
        automationButton.setToggleState(true,dontSendNotification);
    }
    if(auto* lane=dynamic_cast<AutomationLane*>(automationLane.get()))lane->selectPlace(Place12::track);
    automationLane->grabKeyboardFocus();
}
void Studio::openMasterAutomation(){openPlaceAutomation(Place12::master);}
void Studio::openBusAutomation(int bus){openPlaceAutomation(busPlace(bus));}
void Studio::openPlaceAutomation(Place12 place){
    if(busy()||!placeTrack(place))return;
    if(!automationLane){
        automationLane=std::make_unique<AutomationLane>(*this);
        addAndMakeVisible(*automationLane);resized();
        automationButton.setToggleState(true,dontSendNotification);
    }
    if(auto* lane=dynamic_cast<AutomationLane*>(automationLane.get()))lane->selectPlace(place);
    automationLane->grabKeyboardFocus();
}
void Studio::editSoundAutomation(int parameter){
    if(!mixerTrack()||busy())return;
    if(mixerBus()>=0)openBusAutomation(mixerBus());else editAutomationTrack(selectedTrack);
    if(auto* lane=dynamic_cast<AutomationLane*>(automationLane.get()))lane->selectSoundParameter(parameter);
    if(auto* top=getTopLevelComponent();top&&top->isShowing())top->toFront(true);
}
void Studio::openFxAutomation(int slot,Place12 place){
    if(!placeTrack(place)||busy())return;
    if(place==Place12::track)editAutomationTrack(selectedTrack);else openPlaceAutomation(place);
    if(auto* lane=dynamic_cast<AutomationLane*>(automationLane.get()))lane->openPicker(slot);
}
float automation::monitor22(Component* lane,const Track& track,int parameter,double beat){
    if(auto* active=dynamic_cast<AutomationLane*>(lane))
        if(const auto v=active->monitor(track,parameter))return *v;
    return at(track,parameter,beat,baseline(track,parameter));
}
bool Studio::writeMixerValue(const String& id,int target,float value){
    if(auto* lane=dynamic_cast<AutomationLane*>(automationLane.get()))return lane->fromFader(id,target,value);
    return false;
}
Component* Studio::makeAutomationOverview(Place12 place){return new AutomationOverview(*this,place);}
void Studio::endMixerWrite(){
    if(auto* lane=dynamic_cast<AutomationLane*>(automationLane.get())){
        lane->endFader();
    }
}
bool Studio::finishAutomation(bool cancel){
    if(auto* lane=dynamic_cast<AutomationLane*>(automationLane.get())){if(!cancel)lane->flush();return lane->finish(cancel);}
    return false;
}
void Studio::openAutomation(){
    finishAutomation();
    if(automationLane){automationLane.reset();automationButton.setToggleState(false,dontSendNotification);resized();arrangement.grabKeyboardFocus();}
    else editAutomationTrack(selectedTrack);
}
} // namespace hw

namespace hw {
bool verifyAutomationModes22(){
    using namespace automation;
    AutomationClip hold{level,5,0,false,{{0,.64f}}};
    for(int i=1;i<=72000;++i)holdUntil22(hold,5.+i*.25);
    holdUntil22(hold,1.);
    if(hold.points.size()!=2||hold.length!=18000.||hold.valueAt(8999.875)!=.64f)return false;
    Track t;t.gain=.4f;
    t.automationClips={{level,2,5,false,{{0,.13f,.42f,2},{2,.61f,0,1},{4,.22f},{5,.5f}}},
                       {level,8,2,true,{{0,1.1f},{2,.3f}}}};
    for(bool moving:{false,true}){
        AutomationClip offset{level,1.,8.,false,{{0,.25f},{2.,.25f},{5.,moving?-.39f:.25f},{8.,moving?1.45f:.25f}}};
        auto gesture=offset;auto copy=t;
        if(!resolveTrim22(t,gesture,t.gain)||!writeTake(copy,gesture)||!valid(copy))return false;
        if(!moving&&std::none_of(gesture.points.begin(),gesture.points.end(),[](const auto& p){return p.shape==2;}))return false;
        for(int i=0;i<10000;++i){
            double x=.001*i;
            const float v=at(t,level,x,t.gain)+(x>=1.&&x<9.?offset.valueAt(x-1.):0.f);
            if(std::abs(at(copy,level,x,t.gain)-juce::jlimit(0.f,1.5f,v))>3.e-5f)return false;
        }
    }
    return true;
}
}
