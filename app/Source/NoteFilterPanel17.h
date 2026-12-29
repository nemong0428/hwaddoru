#pragma once
#include "NoteFilter17.h"
#include "Studio.h"

namespace hw::notefilter {
using namespace juce;
using namespace studio_ui;
inline String label17(const char* text) { return String::fromUTF8(text); }

// A compact map of all 128 pitches. Height represents the number of notes.
// Changes here only affect the pending filter, never the editable selection.
class PitchMap final : public Component, public SettableTooltipClient {
    int first=0, last=127, anchor=0;
    std::array<int,128> counts{};
    int peak=1;
    int keyAt(float x) const {return jlimit(0,127,(int)std::floor(x*128.f/jmax(1,getWidth())));}
public:
    std::function<void(int,int)> changed;
    void load(const edit::PianoLayers& layers,int owner) {
        counts.fill(0); peak=1;
        for(size_t i=0;i<layers.flat.notes.size();++i){
            const auto pitch=layers.flat.notes[i].pitch;
            if((owner<0||layers.owners[i]==owner)&&isPositiveAndBelow(pitch,128))
                peak=jmax(peak,++counts[(size_t)pitch]);
        }
        repaint();
    }
    void setSpan(int lo,int hi){first=lo;last=hi;repaint();}
    void mouseDown(const MouseEvent& e)override{
        if(e.mods.isPopupMenu()){changed(0,127);return;}
        anchor=keyAt(e.position.x);
        changed(anchor,anchor);
    }
    void mouseDrag(const MouseEvent& e)override{
        if(e.mods.isPopupMenu())return;
        const auto key=keyAt(e.position.x);
        changed(jmin(anchor,key),jmax(anchor,key));
    }
    void paint(Graphics& g)override{
        const float step=getWidth()/128.f;
        const int height=getHeight()-17;
        g.setColour(keyBlack);g.fillRect(0,0,getWidth(),height);
        for(int p=0;p<128;++p){
            const bool inside=p>=first&&p<=last;
            const int x=roundToInt(step*p),w=jmax(1,roundToInt(step*(p+1))-x);
            g.setColour(inside?selection:keyBlack);
            g.fillRect(x,0,w,height);
            if(p%12==0) {
                g.setColour(keyWhite.withAlpha(.38f));g.drawVerticalLine(x,0,(float)height);
                if(p%24==12){
                    g.setColour(inside?ink:keyWhite);g.setFont(FontOptions(13));
                    g.drawText(pitchName(p),x-12,height+1,27,16,Justification::centred);
                }
            }
            if(counts[p]>0) {
                const int h=3+roundToInt((height-5)*std::sqrt((float)counts[p]/peak));
                g.setColour(inside?accent:keyWhite);
                g.fillRect(x,height-h,jmax(1,w-1),h);
            }
        }
        if(last>=first){
            g.setColour(accent);
            g.drawRect(roundToInt(first*step),0,jmax(1,roundToInt((last+1)*step)-roundToInt(first*step)),height);
        }
    }
};

class Panel final : public Component {
    PianoRoll& roll;
    Studio& studio;
    TextEditor low, high, soft, loud;
    ComboBox duration, length, owner, operation, silence, chance, relation;
    Relation cachedRelation=Relation::any;
    std::vector<bool> collisionMask;
    TextButton loop{label17("루프 안에서만")}, reset{label17("초기화")}, cancel{label17("취소")},
               apply{label17("선택")}, zoom{label17("선택 후 확대")};
    PitchMap map;
    Rectangle<int> area;
    uint64_t generation=0;
    int track=-1, part=-1, lastOwner=-2, unfilteredTop=0;
    bool multi=false, updating=false, valid=false;
    String summary;
    static constexpr std::array<double,11> units{4.,2.,1.,.5,.25,.125,.0625,2./3.,1./3.,1./6.,1./12.};
    bool stillValid()const{
        return roll.canEditTiming()&&generation==studio.revision()&&roll.layerRevision==generation&&
            track==studio.selectedTrack&&part==studio.selectedClip&&multi==roll.isMulti();
    }
    void dismiss(){
        roll.noteFilterPreview.clear();
        const bool same=stillValid();
        setVisible(false);
        if(same){roll.topPitch=unfilteredTop;roll.clampView();}
        roll.repaint();
        if(roll.isShowing())roll.grabKeyboardFocus();
    }
    void commit(bool fit){
        if(!isVisible())return;
        if(!stillValid()){dismiss();return;}
        update();
        if(!valid||!apply.isEnabled()||(fit&&!zoom.isEnabled()))return;
        auto selected=indices(roll.noteFilterPreview);
        dismiss();
        roll.applyNoteFilter(std::move(selected),fit);
    }
    void setPitch(int a,int b){
        low.setText(pitchName(a),false);high.setText(pitchName(b),false);
    }
    void defaults(){
        setPitch(0,127);soft.setText("1",false);loud.setText("127",false);
        loop.setToggleState(false,dontSendNotification);
        operation.setSelectedId(1,dontSendNotification);
        relation.setSelectedId(1,dontSendNotification);
        silence.setSelectedId(1,dontSendNotification);chance.setSelectedId(1,dontSendNotification);
        duration.setSelectedId(1,dontSendNotification);
        length.setSelectedId(5,dontSendNotification);
        for(size_t i=0;i<units.size();++i)if(std::abs(studio.snap-units[i])<1e-7)
            length.setSelectedId((int)i+1,dontSendNotification);
        owner.setSelectedId(1,dontSendNotification);
        update();
    }
    void update(){
        if(updating||!isVisible())return;
        const ScopedValueSetter<bool> guard(updating,true);
        if(!stillValid()){dismiss();return;}
        Query q;
        q.owner=owner.getSelectedId()-2;
        q.grid=studio.snap;q.relation=(Relation)(relation.getSelectedId()-1);
        if((q.relation==Relation::overlap||q.relation==Relation::stacked)&&q.relation!=cachedRelation){
            collisionMask=collisions(roll.layers,q.relation);
            cachedRelation=q.relation;
        }
        if(q.owner!=lastOwner){lastOwner=q.owner;map.load(roll.layers,q.owner);}
        const auto a=parsePitch(low.getText()),b=parsePitch(high.getText());
        auto velocity=[](const String& s){return s.isNotEmpty()&&s.containsOnly("0123456789")?s.getIntValue():0;};
        q.velocityMin=velocity(soft.getText());q.velocityMax=velocity(loud.getText());
        q.duration=(Duration)(duration.getSelectedId()-1);
        q.beats=units[(size_t)jlimit(0,(int)units.size()-1,length.getSelectedId()-1)];
        q.muted=silence.getSelectedId()==2?1:silence.getSelectedId()==3?0:-1;
        if(chance.getSelectedId()==2)q.chanceMax=99;
        if(chance.getSelectedId()==3)q.chanceMax=50;
        if(chance.getSelectedId()==4)q.chanceMin=100;
        q.withinLoop=loop.getToggleState();
        q.loopStart=studio.project.loopStart-roll.layers.flat.start;
        q.loopEnd=studio.project.loopEnd-roll.layers.flat.start;
        length.setEnabled(q.duration!=Duration::any);
        const bool pitches=a&&b&&*a<=*b;
        const bool velocities=q.velocityMin>=1&&q.velocityMax<=127&&q.velocityMin<=q.velocityMax;
        map.setSpan(pitches?*a:0,pitches?*b:-1);
        for(auto* field:{&low,&high,&soft,&loud}) {
            const bool ok=(field==&low||field==&high)?pitches:velocities;
            field->setColour(TextEditor::outlineColourId,ok?line:warning);
            field->setColour(TextEditor::focusedOutlineColourId,ok?accent:warning);
        }
        valid=pitches&&velocities;
        Summary result;
        roll.noteFilterPreview.clear();
        if(!valid)summary=label17(!pitches?"음높이 범위를 확인하세요. C4 = 60":"Velocity는 1~127 사이로 입력하세요.");
        else {
            q.pitchMin=*a;q.pitchMax=*b;
            const auto op=(Combine)(operation.getSelectedId()-1);
            result=preview(roll.layers,q,roll.selection,op,roll.noteFilterPreview,&collisionMask);
            summary=label17("일치 ")+String(result.matched)+label17("   선택 ")+String(result.selected);
        }
        apply.setEnabled(valid&&(result.selected>0||(!roll.selection.empty()&&operation.getSelectedId()>2)));
        zoom.setEnabled(valid&&result.selected>0);
        roll.repaint();repaint();
    }
public:
    std::function<void()> layoutChanged;
    void visibilityChanged() override {if(layoutChanged)layoutChanged();}
    explicit Panel(PianoRoll& p) : roll(p),studio(p.studio) {
        setComponentID("noteFilter");
        setWantsKeyboardFocus(true);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        auto child=[&](Component& c,const char* id){addAndMakeVisible(c);c.setComponentID(id);};
        child(low,"pitchMin");child(high,"pitchMax");child(soft,"velocityMin");child(loud,"velocityMax");
        child(silence,"muteState");child(chance,"chance");
        child(map,"pitchMap");child(duration,"duration");child(length,"length");
        child(relation,"relation");child(operation,"combine");child(owner,"owner");child(loop,"loopOnly");child(reset,"reset");
        child(cancel,"cancel");child(apply,"apply");child(zoom,"zoom");
        for(auto* field:{&low,&high,&soft,&loud}){
            field->setFont(FontOptions(14));field->setJustification(Justification::centred);field->setIndents(4,0);
            field->setSelectAllWhenFocused(true);
            field->onTextChange=[this]{update();};
            field->onReturnKey=[this]{commit(false);};
            field->onEscapeKey=[this]{dismiss();};
        }
        for(auto* field:{&low,&high}){
            field->setInputRestrictions(6);
            field->setTooltip(label17("음이름 또는 MIDI 번호   C4 = 60\n# 또는 b로 반음 조절"));
        }
        soft.setInputRestrictions(3,"0123456789");loud.setInputRestrictions(3,"0123456789");
        low.setTitle(label17("최저음"));high.setTitle(label17("최고음"));
        soft.setTitle(label17("최소 Velocity"));loud.setTitle(label17("최대 Velocity"));
        operation.addItemList({label17("새로 선택"),label17("선택에 추가"),label17("선택에서 제외"),label17("선택 안에서만")},1);
        duration.addItemList({label17("길이 무관"),label17("미만"),label17("일치"),label17("초과")},1);
        length.addItemList({"1/1","1/2","1/4","1/8","1/16","1/32","1/64","1/4 T","1/8 T","1/16 T","1/32 T"},1);
        length.setTooltip(label17("기준 길이   T는 셋잇단음표"));
        duration.setTooltip(label17("음표 길이를 기준 길이와 비교"));
        silence.addItemList({label17("Mute 무관"),label17("Mute만"),label17("Mute 제외")},1);
        chance.addItemList({label17("확률 무관"),label17("100% 미만"),label17("50% 이하"),label17("100%만")},1);
        silence.setTooltip(label17("음표의 Mute 상태로 찾기"));
        chance.setTooltip(label17("음표에 저장된 재생 확률로 찾기"));
        relation.addItemList({label17("위치 조건 없음"),label17("격자 밖"),label17("격자 위"),
            label17("같은 음 겹침"),label17("같은 음 · 시작"),label17("MPE 음표"),label17("표현점 있음")},1);
        relation.setTitle(label17("위치와 표현 조건"));
        relation.setTooltip(label17("격자는 현재 Snap 간격 기준입니다.\n겹침과 같은 시작은 각 트랙 안에서 같은 높이끼리 찾습니다."));
        for(auto* box:{&duration,&length,&owner,&operation,&silence,&chance,&relation}){
            box->onChange=[this]{update();};box->setScrollWheelEnabled(false);
        }
        loop.setClickingTogglesState(true);
        loop.setTooltip(label17("Song 루프 구간 안에서 시작하는 음표만 찾기\n끝 위치에 놓인 음표는 제외"));
        loop.onClick=[this]{update();};
        reset.onClick=[this]{defaults();};
        cancel.onClick=[this]{dismiss();};
        apply.onClick=[this]{commit(false);};
        zoom.onClick=[this]{commit(true);};
        apply.setColour(TextButton::buttonColourId,accent);apply.setColour(TextButton::textColourOffId,keyBlack);
        map.changed=[this](int a,int b){setPitch(a,b);update();};
        map.setTooltip(label17("드래그로 음높이 범위 지정\n한 번 클릭해 한 음만 선택 · 우클릭으로 전체"));
    }
    void start(){
        if(!roll.canEditTiming())return;
        roll.syncRange();
        if(roll.layers.rows.empty())return;
        track=studio.selectedTrack;part=studio.selectedClip;generation=studio.revision();multi=roll.isMulti();
        owner.clear(dontSendNotification);
        owner.addItem(multi?label17("Multi 전체"):label17("현재 파트"),1);
        int id=2;
        if(multi)for(const auto& row:roll.layers.rows)
            owner.addItem(String(row.track+1).paddedLeft('0',2)+"  "+displayText(studio.project.tracks[row.track].name),id++);
        owner.setEnabled(multi);
        owner.setTooltip(label17("Multi를 켜면 함께 편집 중인 트랙을 고를 수 있습니다."));
        lastOwner=-2;collisionMask.clear();cachedRelation=Relation::any;
        unfilteredTop=roll.topPitch;
        const int center=roll.topPitch-roll.pitchRows()/2;
        setVisible(true);toFront(false);defaults();
        // Keep the same pitch in the middle when the panel reduces the visible grid.
        roll.topPitch=center+roll.pitchRows()/2;
        roll.clampView();
        if(isShowing()){low.grabKeyboardFocus();low.selectAll();}
    }
    void sync(){if(isVisible()&&!stillValid())dismiss();}
    void detach(){
        layoutChanged={};
        if(isVisible()&&stillValid())roll.topPitch=unfilteredTop;
        roll.noteFilterPreview.clear();setVisible(false);
    }
    bool keyPressed(const KeyPress& key)override{
        const int code=key.getKeyCode();
        if(code==KeyPress::escapeKey)dismiss();
        else if(code==KeyPress::returnKey)commit(false);
        else if(code=='F'&&key.getModifiers().isCommandDown()&&isShowing()){low.grabKeyboardFocus();low.selectAll();}
        return true;
    }
    void mouseDown(const MouseEvent& e)override{
        if(!area.contains(e.getPosition()))dismiss();
        else if(isShowing())grabKeyboardFocus();
    }
    void resized()override{
        area={0,82,getWidth(),136};
        const int w=getWidth(),mid=roundToInt(w*.42f),right=mid+273;
        low.setBounds(95,92,70,27);high.setBounds(188,92,70,27);
        map.setBounds(13,126,mid-27,44);
        soft.setBounds(mid+97,92,60,27);loud.setBounds(mid+178,92,60,27);
        length.setBounds(mid+12,130,90,27);duration.setBounds(mid+108,130,130,27);
        const int width=w-right-26;
        owner.setBounds(right+13,92,width,27);
        silence.setBounds(right+13,130,(width-6)/2,27);
        chance.setBounds(silence.getRight()+6,130,width-6-silence.getWidth(),27);
        loop.setBounds(263,92,mid-275,27);
        const int y=179;
        operation.setBounds(12,y,139,28);relation.setBounds(158,y,145,28);
        reset.setBounds(w-348,y,75,28);cancel.setBounds(w-266,y,70,28);
        zoom.setBounds(w-189,y,105,28);apply.setBounds(w-77,y,65,28);
    }
    void paint(Graphics& g)override {
        g.setColour(keyBlack.withAlpha(.49f));g.fillRect(0,0,getWidth(),82);
        g.setColour(panel);g.fillRect(area);
        const int mid=map.getRight()+14;
        g.setColour(line);
        for(int x:{mid,owner.getX()-13})g.drawVerticalLine(x,92,162);
        for(int y:{82,172,216})g.drawHorizontalLine(y,0,(float)getWidth());
        auto text=[&](const String& s,int x,int y,int w,Colour col){
            g.setColour(col);g.setFont(FontOptions(14));
            g.drawText(s,x,y,w,27,Justification::centredLeft,true);
        };
        text(label17("음높이"),14,92,74,ink);
        text("~",172,92,15,keyWhite);
        text("Velocity",mid+12,92,81,ink);text("~",mid+164,92,14,keyWhite);
        text(summary,314,179,reset.getX()-321,valid?accent:warning);
    }
};
} // namespace hw::notefilter
