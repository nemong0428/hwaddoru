#pragma once
#include "Studio.h"
#include "FxAutomation.h"
#include <map>

namespace hw {
// The overview edits a set of existing parameter clips. Drafts only hold
// changed data. The source remains immutable during selection and preview.
class AutomationOverview final : public juce::Component, private juce::Timer {
    Studio& studio;
    Place12 place;
    juce::String owner;
    uint64_t version=0;
    int first=0;
    std::vector<int> lanes;
    using Selection=std::set<int>;
    Selection picked,before;
    std::map<int,AutomationClip> drafts;
    bool dragging=false,armed=false,adding=false,removing=false,tooMany=false;
    juce::Point<float> origin;
    juce::Rectangle<float> marquee;
    static bool laneOrder(int a,int b)noexcept{
        return automation::displayIndex(a)<automation::displayIndex(b);
    }
    double duration=4,head=-1;
    static constexpr int left=151,top=58,footer=84;
    juce::ComboBox source,shape;
    juce::Slider curve,shift;
    juce::TextButton apply{tr("곡선 적용")},invert{tr("상하 반전")},mute{"Mute"},up{"<"},down{">"},
        all{tr("전체 선택")},reset{tr("초기화")};
    Track* track() const {return studio.placeTrack(place);}
    int rows()const{return juce::jmax(1,(getHeight()-top-footer)/72);}
    int rowHeight()const{return juce::jlimit(54,140,(getHeight()-top-footer)/juce::jmax(1,juce::jmin(rows(),(int)lanes.size())));}
    int width()const{return juce::jmax(1,getWidth()-left-18);}
    float x(double beat)const{return left+(float)(width()*beat/duration);}
    int rowOf(int target)const{return (int)(std::lower_bound(lanes.begin(),lanes.end(),target,laneOrder)-lanes.begin())-first;}
    juce::Rectangle<float> rect(const AutomationClip& c)const{
        return {x(c.start),top+rowHeight()*rowOf(c.target)+3.f,juce::jmax(1.f,x(c.start+c.length)-x(c.start)),rowHeight()-6.f};
    }
    bool current()const{return version==studio.revision()&&track()&&owner==track()->id;}
    bool valid()const{
        return current()&&!picked.empty()&&*picked.begin()>=0&&*picked.rbegin()<(int)track()->automationClips.size();
    }
    bool editable()const{return valid()&&!studio.busy()&&!studio.audio.isRecording()&&!studio.audio.midiRecording();}
    // The 0.1% interval may place the slider a few ulps away from 0
    // after snapping (notably with fused multiply-add). Compare UI ticks.
    int shiftTicks()const{return juce::roundToInt(shift.getValue()*10.);}
    bool pending()const{return shape.getSelectedId()>1||shiftTicks()!=0;}
    void controls(){
        bool enabled=editable();
        apply.setEnabled(enabled&&!drafts.empty()&&!tooMany);
        reset.setEnabled(enabled&&pending());
        invert.setEnabled(enabled&&!pending());mute.setEnabled(enabled&&!pending());
        shape.setEnabled(enabled);shift.setEnabled(enabled);
        curve.setEnabled(enabled&&(shape.getSelectedId()==4||shape.getSelectedId()==5));
        all.setEnabled(!lanes.empty());up.setEnabled(first>0);down.setEnabled(first+rows()<(int)lanes.size());
    }
    void resetDraft(){
        shape.setSelectedId(1,juce::dontSendNotification);
        curve.setValue(0,juce::dontSendNotification);shift.setValue(0,juce::dontSendNotification);
        drafts.clear();tooMany=false;controls();repaint();
    }
    void refresh(){
        auto* t=track();
        version=studio.revision();owner=t?t->id:juce::String();
        duration=juce::jmax(1.,studio.project.endBeat());first=0;
        std::set<int,decltype(&laneOrder)> targets(&laneOrder);
        if(t)for(auto& c:t->automationClips)targets.insert(c.target);
        lanes.assign(targets.begin(),targets.end());
        dragging=armed=false;picked.clear();before.clear();
        if(t&&!lanes.empty())for(const auto& c:t->automationClips)
            if(c.target==lanes.front()){picked.insert((int)(&c-t->automationClips.data()));break;}
        resetDraft();preview();
    }
    void preview(){
        using namespace juce;
        drafts.clear();tooMany=false;
        bool mutedAll=valid();
        if(mutedAll){
            const auto& clips=track()->automationClips;
            const int form=shape.getSelectedId();
            const auto tension=(float)curve.getValue();
            const float delta=shiftTicks()*.001f;
            size_t total=0;
            if(form==5)for(const auto& c:clips)total+=c.points.size();
            if(form==5)for(int i:picked)total+=clips[(size_t)i].points.size()-1;
            tooMany=total>65536;
            for(int i:picked){
                const auto& src=clips[(size_t)i];
                mutedAll=mutedAll&&src.muted;
                if(!pending()||tooMany)continue;
                auto out=src;
                if(form==5){
                    // Two opposing exponential segments meet with equal slope.
                    // Keep every original anchor and use native clip data only.
                    out.points.clear();out.points.reserve(2*src.points.size()-1);
                    for(size_t j=1;j<src.points.size();++j){
                        auto a=src.points[j-1];const auto& b=src.points[j];
                        const double mid=a.beat+(b.beat-a.beat)*.5;
                        if(mid<=a.beat||mid>=b.beat){tooMany=true;break;}
                        a.shape=2;a.curve=tension;
                        out.points.push_back(a);
                        out.points.push_back({mid,(a.value+b.value)*.5f,-tension,2});
                    }
                    out.points.push_back(src.points.back());
                }else if(form>1){
                    for(size_t j=1;j<out.points.size();++j){
                        auto& p=out.points[j-1];
                        p.shape=form==3?1:form==2?0:2;
                        p.curve=form==4?tension:form==6?.55f:form==7?-.55f:0.f;
                    }
                }
                if(delta!=0){
                    const auto range=automation::spec(src.target);
                    for(auto& point:out.points)
                        point.value=jlimit(range.min,range.max,point.value+delta*(range.max-range.min));
                }
                if(out!=src)drafts.emplace(i,std::move(out));
            }
        }
        if(tooMany)drafts.clear();
        mute.setToggleState(mutedAll,juce::dontSendNotification);
        controls();repaint();
    }
    void commit(int action){
        if(!editable()){refresh();return;}
        studio.finishAutomation();
        if(!editable()){refresh();return;}
        if(action==0&&(tooMany||drafts.empty()))return;
        if(action!=0&&pending())return;
        auto& clips=track()->automationClips;
        const bool silence=std::any_of(picked.begin(),picked.end(),[&](int i){return !clips[(size_t)i].muted;});
        if(action!=0)for(int i:picked){
            auto next=clips[(size_t)i];
            if(action==1){
                auto range=automation::spec(next.target);
                for(auto& p:next.points)p.value=juce::jlimit(range.min,range.max,range.min+range.max-p.value);
            }else next.muted=silence;
            if(next!=clips[(size_t)i])drafts.emplace(i,std::move(next));
        }
        if(!drafts.empty()){
            studio.checkpoint();
            for(auto& [i,draft]:drafts)clips[(size_t)i]=std::move(draft);
            studio.changed();version=studio.revision();
        }
        resetDraft();preview();
    }
    void page(int delta){
        first=juce::jlimit(0,juce::jmax(0,(int)lanes.size()-rows()),first+delta);
        controls();repaint();
    }
    void selectAll(){
        if(!current())refresh();
        if(!track())return;
        picked.clear();
        for(int i=0;i<(int)track()->automationClips.size();++i)picked.insert(picked.end(),i);
        preview();
    }
    void timerCallback()override{
        if(!current()&&(version!=studio.revision()||track()||owner.isNotEmpty()))refresh();
        controls();
        auto beat=studio.audio.position();
        if(beat!=head){
            for(double b:{head,beat})if(b>=0&&b<=duration)repaint((int)x(b)-2,top-14,6,getHeight()-top-30);
            head=beat;
        }
    }
    void drawClip(juce::Graphics& g,const AutomationClip& c,bool selected){
        using namespace juce;
        using namespace studio_ui;
        auto range=automation::spec(c.target);
        auto b=rect(c);
        auto tint=selected?accent:c.muted?muted:ink;
        g.setColour(tint.withAlpha(selected?.16f:.07f));g.fillRect(b);
        g.setColour(tint.withAlpha(selected?.91f:.3f));g.drawRect(b,1.f);
        Path path;
        int n=jmax(1,(int)std::ceil(b.getWidth()));
        for(int i=0;i<=n;++i){
            auto p=i/(double)n;
            float v=(c.valueAt(c.length*p)-range.min)/(range.max-range.min);
            Point<float> xy{b.getX()+b.getWidth()*(float)p,b.getBottom()-5-(b.getHeight()-10)*v};
            if(!i)path.startNewSubPath(xy);else path.lineTo(xy);
        }
        g.setColour(tint.withAlpha(c.muted?.46f:.95f));
        g.strokePath(path,PathStrokeType(selected?2.f:1.35f));
        if(c.muted&&n>=42)g.drawText("M",b.toNearestInt().reduced(6),Justification::topLeft);
    }
public:
    AutomationOverview(Studio& s,Place12 from):studio(s),place(from){
        using namespace juce;
        setWantsKeyboardFocus(true);
        auto add=[this](Component& c,String id){addAndMakeVisible(c);c.setComponentID("lanes"+id);};
        add(source,"Source");add(shape,"Shape");add(curve,"Curve");add(apply,"Apply");
        add(invert,"Invert");add(mute,"Mute");add(up,"Up");add(down,"Down");
        add(shift,"Shift");add(all,"All");add(reset,"Reset");
        source.addItemList({tr("선택 트랙"),"Master"},1);
        for(int k=0;k<s.project.busCount;++k)source.addItem(busOut::letter(k)+(busOut::named(s.project,k)?"   "+busOut::name(s.project,k):juce::String()),3+k);
        source.setSelectedId((int)place+3,dontSendNotification);
        source.onChange=[this]{place=(Place12)(source.getSelectedId()-3);refresh();};
        shape.addItemList({tr("원래 곡선"),"Linear","Step","Curve",tr("S자 곡선"),"Ease In","Ease Out"},1);
        shape.onChange=[this]{
            if(shape.getSelectedId()==5&&curve.getValue()==0.)curve.setValue(.55,dontSendNotification);
            preview();
        };
        source.setScrollWheelEnabled(false);shape.setScrollWheelEnabled(false);
        curve.setRange(-1,1,.01);shift.setRange(-100,100,.1);shift.setTextValueSuffix("%");
        for(auto* f:{&curve,&shift}){
            f->setSliderStyle(Slider::LinearHorizontal);
            f->setTextBoxStyle(Slider::TextBoxRight,false,f==&curve?52:71,24);
            f->setDoubleClickReturnValue(true,0);f->setScrollWheelEnabled(false);
            f->onValueChange=[this]{preview();};
        }
        shift.setTooltip(tr("각 파라미터의 전체 범위를 기준으로 값을 올리거나 내립니다.\n더블클릭하면 0%로 돌아갑니다."));
        shift.setTitle(tr("값 이동"));curve.setTitle(tr("곡률"));
        curve.setTooltip(tr("Curve와 S자 곡선의 휘어지는 방향과 강도"));
        reset.setTooltip(tr("미리 보기 취소   Esc"));
        apply.setTooltip(tr("선택한 클립에 한 번에 적용   Enter"));
        all.setTooltip(tr("보이지 않는 레인까지 모두 선택   Cmd/Ctrl+A"));
        apply.onClick=[this]{commit(0);};invert.onClick=[this]{commit(1);};mute.onClick=[this]{commit(2);};
        up.onClick=[this]{page(-rows());};down.onClick=[this]{page(rows());};
        all.onClick=[this]{selectAll();};reset.onClick=[this]{resetDraft();preview();};
        setSize(946,528);refresh();startTimerHz(20);
    }
    void resized()override{
        source.setBounds(14,10,122,28);all.setBounds(getWidth()-286,10,91,28);
        up.setBounds(getWidth()-86,10,32,28);down.setBounds(getWidth()-47,10,32,28);
        auto y=getHeight()-76;
        shape.setBounds(14,y,124,27);curve.setBounds(148,y,getWidth()-427,27);
        reset.setBounds(getWidth()-266,y,76,27);apply.setBounds(getWidth()-180,y,165,27);
        shift.setBounds(100,y+35,getWidth()-365,27);
        invert.setBounds(getWidth()-180,y+35,98,27);mute.setBounds(getWidth()-77,y+35,62,27);
        page(0);
    }
    void paint(juce::Graphics& g)override{
        using namespace juce;
        using namespace studio_ui;
        g.fillAll(bg);if(!current())return;
        auto& t=*track();
        g.setFont(FontOptions(15));g.setColour(ink);
        g.drawText(displayText(t.name),left,10,getWidth()-left-416,27,Justification::centredLeft);
        int end=jmin(first+rows(),(int)lanes.size());
        g.setColour(muted);g.setFont(FontOptions(13));
        g.drawText(tr("값 이동"),16,getHeight()-41,76,27,Justification::centredLeft);
        if(!lanes.empty())g.drawText(String(first+1)+"-"+String(end)+" / "+String(lanes.size()),getWidth()-190,10,95,27,Justification::centredRight);
        else {g.drawText(tr("Playlist의 Automation 레인에서 클립을 추가하세요."),getLocalBounds(),Justification::centred);return;}
        std::set<int> targets;
        if(valid())for(int i:picked)targets.insert(t.automationClips[(size_t)i].target);
        g.setColour(tooMany?warning:accent);
        auto status=tooMany?tr("구간 수 초과"):String((int)picked.size())+tr("개 선택");
        if(!tooMany&&pending())status=tr("미리 보기  ")+String((int)picked.size());
        g.drawText(status,getWidth()-410,10,118,27,Justification::centredRight);
        for(int i=first;i<end;++i){
            int y=top+(i-first)*rowHeight();
            g.setColour(panel);g.fillRect(12,y,left-17,rowHeight()-2);
            g.setColour(targets.contains(lanes[i])?accent:ink);
            g.drawText(displayText(automation::label(t,lanes[i])),21,y,left-33,rowHeight()-2,Justification::centredLeft);
            g.setColour(line);g.drawHorizontalLine(y,left,(float)(left+width()));
        }
        int bottom=top+(end-first)*rowHeight();
        for(int bar=0,step=jmax(1,(int)std::ceil(studio.project.barPosition(duration)*64/width()));;bar+=step){
            auto beat=studio.project.beatForBar(bar);if(beat>=duration)break;
            int px=roundToInt(x(beat));g.setColour(line);g.drawVerticalLine(px,top,(float)bottom);
            g.setColour(muted);g.drawText(String(bar+1),px+3,top-17,50,16,Justification::centredLeft);
        }
        for(int i=0;i<(int)t.automationClips.size();++i){
            auto& c=t.automationClips[(size_t)i];auto row=rowOf(c.target);
            if(row<0||row>=end-first)continue;
            auto it=drafts.find(i);
            drawClip(g,it!=drafts.end()?it->second:c,picked.contains(i));
        }
        if(head>=0&&head<=duration){g.setColour(warning);g.drawVerticalLine(roundToInt(x(head)),top-6,(float)bottom);}
        if(dragging){g.setColour(accent.withAlpha(.13f));g.fillRect(marquee);g.setColour(accent);g.drawRect(marquee);}
        if(!dragging&&getHeight()-footer-bottom>=26){
            g.setColour(muted);
            g.drawText(tr("드래그로 여러 레인 선택    Shift로 추가    Alt로 제외"),left,bottom+4,width(),22,Justification::centredLeft);
        }
    }
    void mouseDown(const juce::MouseEvent& e)override{
        if(!current()){refresh();return;}
        int row=first+(e.y-top)/rowHeight();
        if(e.y<top||row>=first+rows()||row>=(int)lanes.size()||!e.mods.isLeftButtonDown())return;
        if(isShowing())grabKeyboardFocus();
        const auto& cs=track()->automationClips;
        armed=e.x>=left;dragging=false;origin=e.position;before=picked;
        adding=e.mods.isShiftDown()||e.mods.isCommandDown();removing=e.mods.isAltDown();
        Selection hit;
        float distance=4;
        for(int i=0;i<(int)cs.size();++i)if(cs[i].target==lanes[row]){
            if(e.x<left){hit.insert(i);continue;}
            auto& c=cs[i];
            auto d=juce::jmax(0.f,x(c.start)-e.x,e.x-x(c.start+c.length));
            if(d<distance){hit={i};distance=d;if(!d&&e.x<x(c.start+c.length))break;}
        }
        if(!adding&&!removing)picked.clear();
        for(int i:hit){
            if(removing||(e.mods.isCommandDown()&&before.contains(i)))picked.erase(i);
            else picked.insert(i);
        }
        preview();
        if(e.getNumberOfClicks()>1&&hit.size()==1)studio.seekFromTimeline(cs[(size_t)*hit.begin()].start);
    }
    void mouseDrag(const juce::MouseEvent& e)override{
        if(!armed||!current()||(!dragging&&e.getDistanceFromDragStart()<4))return;
        dragging=true;
        const auto& cs=track()->automationClips;
        const juce::Point<float> end{juce::jlimit((float)left,float(left+width()),e.position.x),
            juce::jlimit((float)top,float(top+rowHeight()*rows()),e.position.y)};
        marquee=juce::Rectangle<float>(origin,end).expanded(.5f);
        Selection next=(adding||removing)?before:Selection{};
        for(int i=0;i<(int)cs.size();++i){
            int row=rowOf(cs[i].target);
            if(row<0||row>=rows()||!rect(cs[i]).intersects(marquee))continue;
            if(removing)next.erase(i);else next.insert(i);
        }
        if(next!=picked){picked=std::move(next);preview();}else repaint();
    }
    void mouseUp(const juce::MouseEvent& e)override{
        if(!armed)return;
        if(!current()){refresh();return;}
        mouseDrag(e);armed=dragging=false;before.clear();repaint();
    }
    void focusLost(FocusChangeType)override{
        if(armed){armed=dragging=false;picked=std::move(before);preview();}
    }
    bool keyPressed(const juce::KeyPress& k)override{
        if(k==juce::KeyPress::escapeKey){
            if(armed){armed=dragging=false;picked=std::move(before);}
            else if(pending())resetDraft();
            else picked.clear();
            preview();return true;
        }
        if(armed)return false;
        if(k==juce::KeyPress::returnKey){if(apply.isEnabled())commit(0);return true;}
        if(k.getModifiers().isCommandDown()&&k.getKeyCode()=='A'){selectAll();return true;}
        return false;
    }
    void mouseWheelMove(const juce::MouseEvent&,const juce::MouseWheelDetails& w)override{
        if(!armed&&w.deltaY)page(w.deltaY<0?1:-1);
    }
};
} // namespace hw
