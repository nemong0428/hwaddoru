#include "Editors.h"
namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
String ko(const char* t){return String::fromUTF8(t);}
enum Kind { tempo=1, meter, marker };
struct PointEntry {
    double beat;
    int type,index;
    String value;
    bool fixed()const{return index<0;}
};
String showNumber(double v){return String(v,7).trimCharactersAtEnd("0").trimCharactersAtEnd(".");}
String typeText(int type){return type==tempo?"BPM":type==meter?ko("박자"):ko("마커");}
String notation(int n,int d){return String(n)+"/"+String(d);}
std::vector<PointEntry> timeline(const Project& p){
    std::vector<PointEntry> points{{0,tempo,-1,showNumber(p.bpm)},{0,meter,-1,notation(p.beatsPerBar,p.denominator)}};
    for(int i=0;i<(int)p.tempos.size();++i)points.push_back({p.tempos[i].beat,tempo,i,showNumber(p.tempos[i].bpm)});
    for(int i=0;i<(int)p.meters.size();++i)points.push_back({p.meters[i].beat,meter,i,notation(p.meters[i].numerator,p.meters[i].denominator)});
    for(int i=0;i<(int)p.markers.size();++i)points.push_back({p.markers[i].beat,marker,i,p.markers[i].name});
    std::stable_sort(points.begin(),points.end(),[](auto& a,auto& b){return a.beat<b.beat;});
    return points;
}
bool decimal(const String& s){
    return s.isNotEmpty()&&s.containsOnly("0123456789.")&&s!="."&&s.indexOfChar('.')==s.lastIndexOfChar('.');
}
// Editing a map must retain absolute MIDI beats. Inserting a meter change
// recomputes bar numbers, never the time of later events.
String modifyPoint(Project& p,const PointEntry* old,int type,double beat,String value,bool remove){
    if(!std::isfinite(beat)||beat<0||beat>65536)return ko("위치는 0~65536 beat 범위입니다.");
    if(old&&old->fixed()&&(remove||beat!=0||type!=old->type))return ko("첫 BPM과 박자는 값만 바꿀 수 있습니다.");
    value=value.trim();
    const int n=value.getIntValue(),d=value.fromFirstOccurrenceOf("/",false,false).getIntValue();
    if(!remove){
        if(type==tempo&&(!decimal(value)||value.getDoubleValue()<30||value.getDoubleValue()>300))return ko("BPM은 30~300 사이로 입력하세요.");
        if(type==meter&&(value!=notation(n,d)||n<1||n>64||d<1||d>64||(d&(d-1))))return ko("박자를 4/4 또는 6/8처럼 입력하세요.");
        if(type==marker&&value.isEmpty())return ko("마커 이름을 입력하세요.");
        if(type!=marker)for(auto& e:timeline(p))
            if(e.type==type&&std::abs(e.beat-beat)<1.e-7&&(!old||old->type!=type||old->index!=e.index))
                return ko("같은 위치에 설정이 있습니다. 목록에서 선택해 수정하세요.");
    }
    const int markerColour=old&&old->type==marker?p.markers[old->index].colour:-1;
    if(old&&!old->fixed()){
        const int i=old->index;
        if(old->type==tempo)p.tempos.erase(p.tempos.begin()+i);
        if(old->type==meter)p.meters.erase(p.meters.begin()+i);
        if(old->type==marker)p.markers.erase(p.markers.begin()+i);
    }
    if(!remove){
        if(type==tempo)p.tempos.push_back({beat,value.getDoubleValue()});
        if(type==meter)p.meters.push_back({beat,n,d});
        if(type==marker)p.markers.push_back({beat,value,markerColour});
    }
    std::stable_sort(p.markers.begin(),p.markers.end(),[](auto& a,auto& b){return a.beat<b.beat;});
    p.rebuildTimeline();return {};
}
class TimelineView final : public Component, private ListBoxModel,private Timer {
    Studio& studio;
    ListBox list{"Timeline"};
    std::vector<PointEntry> points;
    ComboBox type;
    TextEditor position,value;
    TextButton add{ko("+ 새 지점")},jump{ko("이동")},apply{ko("적용")},remove{ko("삭제")},now{ko("현재 위치")};
    String status;
    uint64_t seen=0;
    bool inserting=false,loading=false;
    const PointEntry* selected()const{
        const int i=list.getSelectedRow();
        return !inserting&&isPositiveAndBelow(i,(int)points.size())?&points[i]:nullptr;
    }
    void setDefaults(){
        const double beat=position.getText().getDoubleValue();
        auto signature=studio.project.meterAt(beat);
        value.setText(type.getSelectedId()==tempo?showNumber(studio.project.tempoAt(beat)):
            type.getSelectedId()==meter?notation(signature.numerator,signature.denominator):"Marker "+String(studio.project.markers.size()+1),false);
        repaint();
    }
    void display(){
        const auto* entry=selected();
        const bool canMove=!entry||!entry->fixed();
        position.setEnabled(canMove);now.setEnabled(canMove);remove.setEnabled(entry&&canMove);
        type.setEnabled(!entry);apply.setButtonText(ko(entry?"적용":"추가"));
        if(entry){
            type.setSelectedId(entry->type,dontSendNotification);
            position.setText(showNumber(entry->beat),false);value.setText(entry->value,false);
        }else{
            position.setText(showNumber(studio.audio.position()),false);setDefaults();
        }
        status.clear();repaint();
    }
    void reload(double at,int kind){
        seen=studio.revision();
        loading=true;points=timeline(studio.project);inserting=false;list.updateContent();
        int row=0;
        for(int i=0;i<(int)points.size();++i)if(points[i].type==kind&&std::abs(points[i].beat-at)<1.e-6)row=i;
        list.selectRow(row);list.scrollToEnsureRowIsOnscreen(row);loading=false;display();
    }
    void edit(bool deleting){
        // A take is placed on the timeline it started with.
        if(studio.audio.isRecording()||studio.audio.midiRecording()){status=ko("녹음을 마친 뒤 편집할 수 있습니다.");repaint();return;}
        if(studio.revision()!=seen){reload(0,tempo);status=ko("프로젝트 변경 사항을 반영했습니다.");return;}
        auto* e=selected();
        if(deleting&&!e)return;
        double at=deleting?e->beat:position.getText().getDoubleValue();
        if(!deleting&&!decimal(position.getText())){status=ko("위치를 beat 단위로 입력하세요.");repaint();return;}
        int kind=type.getSelectedId();
        auto candidate=studio.project;
        status=modifyPoint(candidate,e,kind,at,value.getText(),deleting);
        if(status.isNotEmpty()){repaint();return;}
        studio.checkpoint();auto& p=studio.project;
        p.bpm=candidate.bpm;p.beatsPerBar=candidate.beatsPerBar;p.denominator=candidate.denominator;
        p.tempos.swap(candidate.tempos);p.markers.swap(candidate.markers);p.meters.swap(candidate.meters);
        studio.changed(true);reload(at,kind);status=ko(deleting?"지점 삭제됨":"타임라인 변경됨");repaint();
    }
    void seek(){
        if(!decimal(position.getText())||position.getText().getDoubleValue()>65536)return;
        studio.setPatternMode(false);studio.seekFromTimeline(position.getText().getDoubleValue());
    }
public:
    explicit TimelineView(Studio& s):studio(s){
        setWantsKeyboardFocus(true);
        for(Component* c:std::initializer_list<Component*>{&list,&type,&position,&value,&add,&jump,&apply,&remove,&now})addAndMakeVisible(c);
        list.setModel(this);list.setRowHeight(37);list.setColour(ListBox::backgroundColourId,bg);
        for(int t:{tempo,meter,marker})type.addItem(typeText(t),t);
        type.onChange=[this]{if(inserting)setDefaults();};
        for(auto* field:{&position,&value}){
            field->setFont(FontOptions(16));field->setJustification(Justification::centredLeft);field->setIndents(4,0);field->setSelectAllWhenFocused(true);
            field->onReturnKey=[this]{edit(false);};
        }
        position.setInputRestrictions(14,"0123456789.");value.setInputRestrictions(120);
        add.onClick=[this]{inserting=true;list.deselectAllRows();display();value.grabKeyboardFocus();};
        now.onClick=[this]{position.setText(showNumber(studio.audio.position()));};
        jump.onClick=[this]{seek();};apply.onClick=[this]{edit(false);};remove.onClick=[this]{edit(true);};
        apply.setColour(TextButton::buttonColourId,accent);apply.setColour(TextButton::textColourOffId,bg);
        setSize(804,445);reload(0,tempo);startTimerHz(4);
    }
    ~TimelineView()override{stopTimer();list.setModel(nullptr);}
    void timerCallback()override{if(seen!=studio.revision())reload(0,tempo);}
    void resized()override{
        int x=getWidth()-270,w=246;
        list.setBounds(12,53,x-34,getHeight()-67);
        add.setBounds(x,14,124,29);jump.setBounds(x+132,14,w-132,29);
        type.setBounds(x,85,w,31);position.setBounds(x,154,w-97,31);
        now.setBounds(x+w-91,154,91,31);value.setBounds(x,223,w,31);
        remove.setBounds(x,getHeight()-53,86,32);apply.setBounds(x+94,getHeight()-53,w-94,32);
    }
    void paint(Graphics& g)override{
        g.fillAll(bg);g.setColour(panel);int x=getWidth()-270;
        g.fillRect(x-13,0,getWidth()-x+13,getHeight());
        g.setColour(muted);g.setFont(FontOptions(14));
        g.drawText(ko("마디"),26,12,70,36,Justification::centredLeft);
        g.drawText("Beat",97,12,88,36,Justification::centredLeft);
        g.drawText(ko("종류"),199,12,82,36,Justification::centredLeft);
        g.drawText(ko("값"),292,12,62,36,Justification::centredLeft);
        g.drawText(ko("종류"),x,57,210,25,Justification::centredLeft);
        g.drawText(ko("위치 (beat · 곡 시작은 0)"),x,126,246,25,Justification::centredLeft);
        g.drawText(type.getText(),x,195,210,25,Justification::centredLeft);
        g.setColour(warning);
        g.drawFittedText(status,x,266,246,getHeight()-330,Justification::topLeft,3);
    }
    int getNumRows()override{return (int)points.size();}
    void paintListBoxItem(int row,Graphics& g,int width,int h,bool active)override{
        if(!isPositiveAndBelow(row,(int)points.size()))return;
        auto& e=points[row];g.fillAll(active?selection:row%2?panel:bg);
        auto colour=trackColour(e.type==tempo?0:e.type==meter?4:1);
        if(e.type==marker&&seen==studio.revision()&&isPositiveAndBelow(e.index,(int)studio.project.markers.size())){
            const auto index=studio.project.markers[e.index].colour;
            if(isPositiveAndBelow(index,8))colour=trackColour(index);
        }
        g.setColour(colour);g.fillRect(0,2,3,h-4);g.setFont(FontOptions(15));
        g.drawText(typeText(e.type),187,0,82,h,Justification::centredLeft);
        g.setColour(ink);
        g.drawText(String(studio.project.barNumber(e.beat)),14,0,61,h,Justification::centredLeft);
        g.drawText(showNumber(e.beat),85,0,95,h,Justification::centredLeft);
        g.drawText(e.value,280,0,width-287,h,Justification::centredLeft,true);
    }
    void selectedRowsChanged(int i)override{if(i>=0&&!loading){inserting=false;display();}}
    void listBoxItemDoubleClicked(int,const MouseEvent&)override{seek();}
    bool keyPressed(const KeyPress& k)override{
        if(k.getKeyCode()==KeyPress::escapeKey||k.getKeyCode()==KeyPress::F10Key){
            if(auto* w=findParentComponentOfClass<DocumentWindow>())w->closeButtonPressed();
            return true;
        }
        if(k.getKeyCode()=='A'&&!k.getModifiers().isAnyModifierKeyDown())return false;
        return studio.keyPressed(k);
    }
};
}
Component* makeTimeline(Studio& s){return new TimelineView(s);}
void Studio::seekFromTimeline(double beat){audio.seek(beat);arrangement.showBeat(beat);}
void Studio::openTimeline(){
    if(exporting||audio.midiRecording()||audio.isRecording())return;
    if(raiseUtility(String::fromUTF8("타임라인 편집기")))return;
    openUtility(String::fromUTF8("타임라인 편집기"),makeTimeline(*this));
    settingsWindow->setResizeLimits(690,390,1600,1200);
}
bool verifyTimelineEdits(){
    Project p;p.bpm=120;
    if(modifyPoint(p,nullptr,tempo,4,"60",false).isNotEmpty()||p.secondsAt(6)!=4)return false;
    if(modifyPoint(p,nullptr,meter,4,"6/8",false).isNotEmpty()||p.barLength(4)!=3)return false;
    if(modifyPoint(p,nullptr,marker,6,"Mark",false).isNotEmpty())return false;
    auto list=timeline(p);auto snapshot=JSON::toString(encode(p));
    if(modifyPoint(p,nullptr,tempo,4,"140",false).isEmpty()||modifyPoint(p,&list[0],tempo,0,{},true).isEmpty()||
       modifyPoint(p,nullptr,meter,8,"3/7",false).isEmpty()||JSON::toString(encode(p))!=snapshot)return false;
    return modifyPoint(p,&list.back(),marker,0,{},true).isEmpty()&&p.markers.empty();
}
}
