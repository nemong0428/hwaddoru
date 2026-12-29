#pragma once
// Included once by StudioTools.cpp. The panel owns no project references
// across events: editor points and destination rows are revision snapshots.
#include "Studio.h"

namespace hw::control19 {
using namespace juce;
using namespace studio_ui;
inline String txt(const char* s){return String::fromUTF8(s);}
inline String fmt(double beat){return std::abs(beat)<5.e-10?String("0"):String(beat,9).trimCharactersAtEnd("0").trimCharactersAtEnd(".");}
inline String laneTitle(int key){
    if(key==128)return "Pitch Bend";
    if(key==129)return "Channel Pressure";
    if(key==130)return "Program Change";
    if(key>=131)return "Poly Pressure   "+pitchName(key-131);
    auto name="CC"+String(key);
    switch(key){
        case 1:return name+"   Mod Wheel"; case 7:return name+"   Volume";
        case 10:return name+"   Pan"; case 11:return name+"   Expression";
        case 64:return name+"   Sustain";
    }
    if(auto* cc=MidiMessage::getControllerName(key))name+="   "+String(cc);
    return name;
}
class Panel final:public Component, private Timer, private ListBoxModel, private ScrollBar::Listener {
    Studio& s;
    ListBox tracks{"MIDI"};
    TextEditor name,position,amount;
    ComboBox destination,channel,parameter;
    ScrollBar timeline{false};
    TextButton add{txt("+ 트랙")},remove{txt("트랙 삭제")},rename{txt("이름 변경")},mute{"Mute"},play{txt("재생")};
    TextButton prev{"<"},next{">"},fit{txt("전체")},zoomOut{"-"},zoomIn{"+"},snap{"Snap"};
    TextButton insert{txt("점 추가")},change{txt("변경")},erase{txt("점 삭제")};
    uint64_t generation=0;
    String trackId,status;
    std::vector<String> ids;
    struct Event {MidiControl data;int index;};
    std::vector<Event> events;
    int row=-1,key=7,picked=-1;
    bool loading=false,confirm=false,error=false,blocked=false;
    bool drag=false,moved=false;
    MidiControl draft;
    double origin=0,span=16,limit=16,head=0;
    Image trace;
    static constexpr double last=65536.,tick=1./960.;
    int left()const{return jlimit(213,323,getWidth()/4);}
    Rectangle<int> graph()const{return {left()+53,155,getWidth()-left()-82,getHeight()-277};}
    int maximum()const{return key==128?16383:127;}
    int baseline()const{return key==128?8192:key==10?64:key==7||key==11?127:0;}
    static bool validTarget(const Track& t){return t.instrument!="audio"&&!t.reference;}
    const Track* target(const String& id)const{
        if(id.isNotEmpty())for(auto& t:s.project.tracks)if(t.id==id&&validTarget(t))return &t;
        return nullptr;
    }
    auto& rows()const{return s.project.controlTracks;}
    MidiControlTrack* active()const{
        return generation==s.revision()&&isPositiveAndBelow(row,(int)rows().size())&&rows()[row].id==trackId?&rows()[row]:nullptr;
    }
    bool locked()const{return s.busy()||s.audio.isRecording()||s.audio.midiRecording();}
    bool chosen()const{return isPositiveAndBelow(picked,(int)events.size());}
    void notify(String message={},bool problem=false){
        status=message;error=problem;confirm=false;remove.setButtonText(txt("트랙 삭제"));repaint();
    }
    bool ready(bool requireTrack=true){
        if(locked()){drag=false;notify(txt("녹음이나 내보내기를 마친 뒤 편집하세요."),true);return false;}
        s.finishAutomation();
        if(generation!=s.revision()||(requireTrack&&!active())){
            reload();notify(txt("프로젝트가 변경됐습니다. 다시 확인하세요."),true);return false;
        }
        return true;
    }
    void buttons(){
        blocked=locked();
        const bool has=active()!=nullptr,write=has&&!blocked;
        add.setEnabled(!blocked&&rows().size()<limits21::tracks);
        for(Component* c:std::initializer_list<Component*>{&name,&rename,&mute,&channel,&destination,&remove,&insert,&position,&amount})c->setEnabled(write);
        for(Component* c:std::initializer_list<Component*>{&parameter,&snap,&fit,&zoomOut,&zoomIn})c->setEnabled(has);
        play.setEnabled(!blocked);play.setButtonText(txt(s.audio.isPlaying()?"일시정지":"재생"));
        prev.setEnabled(has&&picked>0);next.setEnabled(has&&picked+1<(int)events.size());
        erase.setEnabled(write&&chosen());change.setEnabled(write&&chosen());
    }
    void setView(double start,double length){
        span=jlimit(jmin(.125,limit),limit,length);origin=jlimit(0.,limit-span,start);
        timeline.setRangeLimits(0.,limit,dontSendNotification);
        timeline.setCurrentRange(origin,span,dontSendNotification);
        trace={};repaint();
    }
    void scrollBarMoved(ScrollBar*,double value)override{if(!drag)setView(value,span);}
    void zoom(double factor,double fraction){
        const double length=jlimit(jmin(.125,limit),limit,span*factor);
        setView(origin+(span-length)*fraction,length);
    }
    void fields(const MidiControl& event){
        position.setText(fmt(event.beat),false);amount.setText(String(event.value),false);
    }
    void selectEvent(int i,bool show){
        picked=isPositiveAndBelow(i,(int)events.size())?i:-1;
        const MidiControl e=chosen()?events[picked].data:MidiControl{jlimit(0.,last-tick,s.audio.position()),key,baseline()};
        fields(e);
        if(show&&(e.beat<origin||e.beat>origin+span))setView(e.beat-.5*span,span);
        buttons();notify();
    }
    void scan(int preferred=-1,bool show=false){
        events.clear();drag=false;trace={};
        if(auto* t=active())for(int i=0;i<(int)t->controls.size();++i)
            if(t->controls[i].controller==key)events.push_back({t->controls[i],i});
        int index=events.empty()?-1:jlimit(0,(int)events.size()-1,picked);
        if(preferred>=0)for(int i=0;i<(int)events.size();++i)if(events[i].index==preferred){index=i;break;}
        amount.setTooltip("0 - "+String(maximum()));selectEvent(index,show);
    }
    void controllerMenu(const MidiControlTrack* t){
        std::array<int,259> counts{};
        if(t)for(auto& e:t->controls)if(isPositiveAndBelow(e.controller,259))++counts[e.controller];
        parameter.clear(dontSendNotification);
        auto& menu=*parameter.getRootMenu();
        const auto common=[](int n){return n==1||n==7||n==10||n==11||n==64||(n>=128&&n<=130);};
        bool used=false;
        for(int n=0;n<259;++n)if(counts[n]){
            menu.addItem(n+1,laneTitle(n)+"   ("+String(counts[n])+")");used=true;
        }
        if(used)menu.addSeparator();
        for(int n:{7,10,11,1,64,128,129,130})if(!counts[n])menu.addItem(n+1,laneTitle(n));
        menu.addSeparator();
        for(int first:{0,131}){
            PopupMenu groups;
            for(int i=0;i<128;i+=16){
                PopupMenu block;
                for(int n=first+i;n<first+i+16;++n)if(!counts[n]&&!common(n))block.addItem(n+1,laneTitle(n));
                if(block.getNumItems())groups.addSubMenu(String(i)+" - "+String(i+15),block);
            }
            if(groups.getNumItems())menu.addSubMenu(first?"Poly Pressure":txt("다른 CC"),groups);
        }
        parameter.setSelectedId(t?key+1:0,dontSendNotification);
    }
    void reload(int requested=-1,int point=-1,bool fitAll=false){
        ScopedValueSetter<bool> updating(loading,true);
        // An open popup still has the previous track indices. Invalidate it
        // before rebuilding the ID map on an external reorder or deletion.
        for(auto* box:{&destination,&channel,&parameter})if(box->isPopupActive())box->hidePopup();
        generation=s.revision();
        if(requested<0){
            requested=row;
            for(int i=0;i<(int)rows().size();++i)if(rows()[i].id==trackId){requested=i;break;}
        }
        row=rows().empty()?-1:jlimit(0,(int)rows().size()-1,requested);
        String id=row>=0?rows()[row].id:String();
        const bool switched=trackId!=id;trackId=id;
        auto* t=active();
        tracks.updateContent();
        if(t)tracks.selectRow(row);else tracks.deselectAllRows();
        tracks.repaint();
        name.setText(t?displayText(t->name):String(),false);
        mute.setToggleState(t&&t->muted,dontSendNotification);
        channel.setSelectedId(t?t->channel:0,dontSendNotification);
        destination.clear(dontSendNotification);ids.clear();ids.emplace_back();
        destination.addItem(txt("연결 안 함"),1);
        int selected=1;
        for(int i=0;i<(int)s.project.tracks.size();++i){
            const auto& track=s.project.tracks[i];if(!validTarget(track))continue;
            ids.push_back(track.id);
            if(t&&t->targetId==track.id)selected=(int)ids.size();
            destination.addItem(String(i+1).paddedLeft('0',2)+"   "+displayText(track.name),(int)ids.size());
        }
        destination.setSelectedId(t?selected:0,dontSendNotification);
        if(switched){key=t&&!t->controls.empty()?t->controls.front().controller:7;picked=-1;}
        controllerMenu(t);
        limit=jlimit(4.,last,jmax(s.project.endBeat(),s.audio.position()+1.));
        for(auto& r:rows())if(!r.controls.empty())limit=jmin(last,jmax(limit,r.controls.back().beat+1));
        setView(fitAll?0.:origin,fitAll?limit:span);scan(point,point>=0);
    }
    void publish(int requested,int index=-1){
        s.changed(true);reload(requested,index);
    }
    void create(){
        if(!ready(false)||rows().size()>=limits21::tracks)return;
        MidiControlTrack t;t.name="MIDI CC "+String((int)rows().size()+1).paddedLeft('0',2);
        if(auto* instrument=s.track();instrument&&validTarget(*instrument)){
            t.targetId=instrument->id;t.channel=jlimit(1,16,instrument->midiChannel);
        }
        s.checkpoint();rows().push_back(std::move(t));publish((int)rows().size()-1);
        if(isShowing()){name.grabKeyboardFocus();name.selectAll();}
    }
    void deleteTrack(){
        if(!ready())return;
        if(!confirm){
            notify(txt("이 트랙과 모든 컨트롤을 삭제할까요?"),true);
            confirm=true;remove.setButtonText(txt("삭제 확인"));return;
        }
        s.checkpoint();rows().erase(rows().begin()+row);publish(row);
    }
    void reviseName(){
        if(!ready())return;
        auto label=displayText(name.getText().trim());
        if(label.isEmpty()){notify(txt("트랙 이름을 입력하세요."),true);return;}
        if(label!=active()->name){
            s.checkpoint();rows()[row].name=label;publish(row);
        }
        if(isShowing())grabKeyboardFocus();
    }
    void setRoute(){
        if(loading||!ready())return;
        const int i=destination.getSelectedId()-1;
        if(!isPositiveAndBelow(i,(int)ids.size())||(i>0&&!target(ids[i]))){reload();return;}
        if(active()->targetId!=ids[i]){
            s.checkpoint();rows()[row].targetId=ids[i];publish(row);
        }
    }
    void setChannel(){
        if(loading||!ready())return;
        const int ch=channel.getSelectedId();
        if(ch>=1&&ch<=16&&active()->channel!=ch){
            s.checkpoint();rows()[row].channel=ch;publish(row);
        }
    }
    void toggle(){
        if(!ready())return;
        s.checkpoint();rows()[row].muted=!rows()[row].muted;publish(row);
    }
    void deletePoint(){
        if(!ready()||!chosen())return;
        auto& controls=rows()[row].controls;
        s.checkpoint();controls.erase(controls.begin()+events[picked].index);publish(row);
    }
    void setPoint(MidiControl e,bool replace){
        if(!ready()||(replace&&!chosen()))return;
        if(!std::isfinite(e.beat)||e.beat<0||e.beat>=last||e.value<0||e.value>maximum()){
            notify(txt("위치는 0 이상 65536 미만, 값은 0~")+String(maximum())+txt("입니다."),true);return;
        }
        auto& controls=rows()[row].controls;
        const int old=replace?events[picked].index:-1;
        if(old<0){
            size_t count=0;
            for(auto& t:rows())count+=t.controls.size();
            for(auto& t:s.project.tracks)for(auto& c:t.clips)count+=c.controls.size();
            if(count>=limits21::events){notify(txt("프로젝트의 컨트롤 한도는 100만 개입니다."),true);return;}
        }
        // Value-only edits must not reorder bank select, RPN or Program Change
        // messages at the same beat. Never discard a different existing point.
        if(old>=0&&std::abs(controls[old].beat-e.beat)<1.e-9){
            if(controls[old].value!=e.value){
                s.checkpoint();controls[old].value=e.value;publish(row,old);
            }else selectEvent(picked,false);
            return;
        }
        auto duplicate=std::lower_bound(events.begin(),events.end(),e.beat-1.e-9,
            [](const Event& a,double b){return a.data.beat<b;});
        if(duplicate!=events.end()&&std::abs(duplicate->data.beat-e.beat)<1.e-9){
            notify(txt("같은 위치에 점이 있습니다. 기존 점을 선택해 변경하세요."),true);return;
        }
        s.checkpoint();
        if(old>=0)controls.erase(controls.begin()+old);
        const auto it=std::upper_bound(controls.begin(),controls.end(),e.beat,
            [](double beat,const MidiControl& b){return beat<b.beat;});
        const int index=(int)(it-controls.begin());
        controls.insert(it,e);publish(row,index);
    }
    void numeric(bool replace){
        const auto b=position.getText().trim(),v=amount.getText().trim();
        if(b.isEmpty()||b=="."||b.indexOfChar('.')!=b.lastIndexOfChar('.')||!b.containsOnly("0123456789.")||
           v.isEmpty()||!v.containsOnly("0123456789")){
            notify(txt("위치와 값을 숫자로 입력하세요."),true);return;
        }
        setPoint({b.getDoubleValue(),key,v.getIntValue()},replace);
    }

    float x(double beat)const{return graph().getX()+(float)((beat-origin)*graph().getWidth()/span);}
    float y(int value)const{return graph().getBottom()-graph().getHeight()*((float)value/maximum());}
    double at(int pixel)const{return origin+jlimit(0.,1.,(pixel-graph().getX())/(double)graph().getWidth())*span;}
    MidiControl fromMouse(const MouseEvent& e)const{
        const auto step=snap.getToggleState()&&!e.mods.isAltDown()?jmax(tick,s.snap):tick;
        auto beat=std::round(at(e.x)/step)*step;
        auto v=jlimit(0,maximum(),roundToInt(maximum()*((graph().getBottom()-e.y)/(double)graph().getHeight())));
        if(!e.mods.isAltDown()&&key>=64&&key<=69)v=v<64?0:127;
        if(chosen()){
            // Avoid quantising an imported off-grid event during a vertical
            // drag, or changing an exact 14-bit value on a horizontal drag.
            if(std::abs(e.getDistanceFromDragStartX())<2)beat=events[picked].data.beat;
            if(std::abs(e.getDistanceFromDragStartY())<2)v=events[picked].data.value;
        }
        return {jlimit(0.,last-tick,beat),key,v};
    }
    int nearest(const MouseEvent& e){
        const auto first=std::lower_bound(events.begin(),events.end(),at(e.x-9),[](const Event& a,double beat){return a.data.beat<beat;});
        int hit=-1;float distance=81;
        for(auto it=first;it!=events.end()&&it->data.beat<=at(e.x+9);++it){
            float dx=e.x-x(it->data.beat),dy=e.y-y(it->data.value);
            float d=dx*dx+dy*dy;if(d<distance){distance=d;hit=(int)(it-events.begin());}
        }
        return hit;
    }
    void rebuildTrace(){
        // Cache a step graph once per edit/zoom. For dense imports aggregate
        // the range at each horizontal pixel, retaining narrow excursions.
        auto r=graph();
        trace=Image(Image::ARGB,r.getWidth()+12,r.getHeight()+12,true);
        if(events.empty())return;
        Graphics g(trace);g.setOrigin(6-r.getX(),6-r.getY());
        auto first=std::lower_bound(events.begin(),events.end(),origin,[](const Event& a,double b){return a.data.beat<b;});
        float lx=(float)r.getX(),ly=first==events.begin()?0.f:y(std::prev(first)->data.value);
        bool has=first!=events.begin();
        auto colour=active()&&active()->muted?muted:accent;
        for(auto it=first;it!=events.end()&&it->data.beat<=origin+span;){
            const float nx=x(it->data.beat);
            float ny=y(it->data.value),lo=ny,hi=ny;
            for(++it;it!=events.end()&&it->data.beat<=origin+span&&roundToInt(x(it->data.beat))==roundToInt(nx);++it){
                ny=y(it->data.value);lo=jmin(ny,lo);hi=jmax(ny,hi);
            }
            g.setColour(colour.withAlpha(.8f));
            if(has){
                g.drawLine(lx,ly,nx,ly,1.5f);
                lo=jmin(lo,ly);hi=jmax(hi,ly);
            }
            if(lo!=hi)g.drawLine(nx,lo,nx,hi,1.25f);
            g.setColour(colour);g.fillEllipse(nx-3.5f,ny-3.5f,7.f,7.f);
            lx=nx;ly=ny;has=true;
        }
        if(has){g.setColour(colour.withAlpha(.8f));g.drawLine(lx,ly,(float)r.getRight(),ly,1.5f);}
    }
    void timerCallback()override{
        if(generation!=s.revision())reload();
        if(blocked!=locked()||s.audio.isPlaying()!=(play.getButtonText()==txt("일시정지")))buttons();
        const auto now=s.audio.position();
        if(now!=head){
            for(double t:{head,now})if(t>=origin&&t<=origin+span)
                repaint(roundToInt(x(t))-2,graph().getY()-8,5,graph().getHeight()+18);
            head=now;
        }
    }
    int getNumRows()override{return (int)rows().size();}
    void selectedRowsChanged(int i)override{
        if(!loading&&i>=0&&generation==s.revision()&&i!=row)reload(i,-1,true);
    }
    void paintListBoxItem(int i,Graphics& g,int w,int h,bool selected)override{
        if(!isPositiveAndBelow(i,(int)rows().size()))return;
        const auto& t=rows()[i];auto* to=target(t.targetId);
        const auto colour=t.muted?muted:to?displayTrackColour(to->colour):warning;
        g.fillAll(selected?selection:i%2?panel:bg);
        g.setColour(colour);g.fillRect(0,2,3,h-4);
        g.setFont(FontOptions(15));g.setColour(t.muted?muted:ink);
        g.drawText(displayText(t.name),12,4,w-58,23,Justification::centredLeft,true);
        g.setFont(FontOptions(13));g.setColour(colour);
        g.drawText(t.muted?"M":String((int)t.controls.size()),w-58,4,50,23,Justification::centredRight);
        g.drawText("CH "+String(t.channel)+txt("   ·   ")+(to?displayText(to->name):txt("연결 안 함")),12,27,w-21,21,Justification::centredLeft,true);
    }
    void history(bool redo){
        if(locked())return;
        drag=false;
        if(redo)s.redo();else s.undo();
        reload();
    }
public:
    explicit Panel(Studio& host):s(host){
        setComponentID("controlPanel");setWantsKeyboardFocus(true);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        auto child=[&](Component& c,const char* id){
            addAndMakeVisible(c);c.setComponentID(id);
            if(auto* btn=dynamic_cast<TextButton*>(&c))btn->setWantsKeyboardFocus(false);
            if(auto* box=dynamic_cast<ComboBox*>(&c))box->setScrollWheelEnabled(false);
        };
        child(tracks,"ccTracks");child(name,"ccName");child(add,"ccAdd");
        child(remove,"ccRemove");child(rename,"ccRename");child(mute,"ccMute");child(play,"ccPlay");
        child(destination,"ccTarget");child(channel,"ccChannel");child(parameter,"ccParameter");child(timeline,"ccScroll");
        child(prev,"ccPrev");child(next,"ccNext");child(fit,"ccFit");child(zoomOut,"ccZoomOut");child(zoomIn,"ccZoomIn");child(snap,"ccSnap");
        child(position,"ccBeat");child(amount,"ccValue");child(insert,"ccInsert");child(change,"ccChange");child(erase,"ccDelete");
        tracks.setModel(this);tracks.setRowHeight(54);
        tracks.setColour(ListBox::backgroundColourId,bg);tracks.setColour(ListBox::outlineColourId,line);tracks.setOutlineThickness(1);
        channel.setTooltip(txt("원본 MIDI 채널\n대상에 연결하면 해당 악기의 채널로 내보냅니다."));
        destination.setTooltip(txt("이 컨트롤을 보낼 악기 트랙\n연결을 해제해도 원본 이벤트는 남습니다."));
        parameter.setTooltip(txt("이벤트가 있는 항목은 목록 상단에 표시됩니다."));
        snap.setTooltip(txt("Playlist 격자에 맞추기\nAlt 키를 누르면 미세 조정"));
        snap.setClickingTogglesState(true);snap.setToggleState(true,dontSendNotification);
        position.setTooltip(txt("곡 시작이 0인 절대 위치 (beat)"));
        prev.setTooltip(txt("이전 점"));next.setTooltip(txt("다음 점"));
        change.setTooltip(txt("선택한 점의 위치와 값 변경"));
        insert.setTooltip(txt("입력한 위치와 값으로 새 점 추가"));
        for(int i=1;i<=16;++i)channel.addItem(String(i),i);
        for(auto* field:{&name,&position,&amount}){
            field->setFont(FontOptions(15));field->setJustification(Justification::centredLeft);field->setIndents(4,0);field->setSelectAllWhenFocused(true);
            field->onEscapeKey=[this]{reload();if(isShowing())grabKeyboardFocus();};
        }
        name.setInputRestrictions(4096);
        // Validate input as typed. Filtering signs out of a pasted value
        // would silently turn a negative beat into a positive one.
        position.setInputRestrictions(20);amount.setInputRestrictions(8);
        name.onReturnKey=rename.onClick=[this]{reviseName();};
        position.onReturnKey=amount.onReturnKey=[this]{numeric(chosen());};
        add.onClick=[this]{create();};remove.onClick=[this]{deleteTrack();};
        play.onClick=[this]{if(!locked())s.togglePlayback();buttons();};
        mute.onClick=[this]{toggle();};
        destination.onChange=[this]{setRoute();};channel.onChange=[this]{setChannel();};
        parameter.onChange=[this]{
            if(loading)return;
            if(!active()){reload();return;}
            if(!isPositiveAndBelow(parameter.getSelectedId()-1,259))return;
            key=parameter.getSelectedId()-1;picked=-1;scan(-1,true);
        };
        fit.onClick=[this]{setView(0,limit);};
        zoomOut.onClick=[this]{zoom(2,.5);};zoomIn.onClick=[this]{zoom(.5,.5);};
        prev.onClick=[this]{if(picked>0)selectEvent(picked-1,true);};
        next.onClick=[this]{if(picked+1<(int)events.size())selectEvent(picked+1,true);};
        insert.onClick=[this]{numeric(false);};change.onClick=[this]{numeric(true);};
        erase.onClick=[this]{deletePoint();};
        change.setColour(TextButton::buttonColourId,accent);change.setColour(TextButton::textColourOffId,keyBlack);
        timeline.setAutoHide(false);timeline.addListener(this);
        setSize(1000,565);reload(-1,-1,true);startTimerHz(20);
    }
    ~Panel()override{stopTimer();timeline.removeListener(this);tracks.setModel(nullptr);}
    void resized()override{
        const int w=getWidth(),h=getHeight(),x=left()+14;
        tracks.setBounds(12,54,left()-24,h-110);
        add.setBounds(12,h-43,86,29);remove.setBounds(104,h-43,left()-116,29);
        name.setBounds(x,14,w-x-265,29);rename.setBounds(w-258,14,90,29);
        mute.setBounds(w-162,14,66,29);play.setBounds(w-90,14,76,29);
        destination.setBounds(x+45,54,w-x-211,28);channel.setBounds(w-91,54,77,28);
        parameter.setBounds(x,93,w-x-236,28);
        snap.setBounds(w-229,93,63,28);zoomOut.setBounds(w-159,93,33,28);
        zoomIn.setBounds(w-120,93,33,28);fit.setBounds(w-81,93,67,28);
        timeline.setBounds(x,h-108,w-x-14,13);
        int y=h-81;
        prev.setBounds(x,y,30,29);next.setBounds(x+35,y,30,29);
        position.setBounds(x+115,y,w-x-442,29);amount.setBounds(w-294,y,67,29);
        insert.setBounds(w-219,y,71,29);change.setBounds(w-142,y,57,29);erase.setBounds(w-79,y,65,29);
        trace={};
    }

    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        auto r=graph();
        auto label=[&](const String& text,Rectangle<int> bounds,Colour colour,Justification how=Justification::centredLeft,int size=14){
            g.setFont(FontOptions((float)size));g.setColour(colour);g.drawText(text,bounds,how,true);
        };
        g.fillAll(bg);g.setColour(panel);g.fillRect(0,0,left(),h);g.setColour(line);g.drawVerticalLine(left(),0,(float)h);
        label(txt("컨트롤 트랙   ")+String((int)rows().size()),{15,12,left()-29,32},accent,Justification::centredLeft,16);
        label(txt("대상"),{left()+15,54,43,28},keyWhite);
        label(txt("원본 채널"),{w-157,54,66,28},keyWhite);
        label("Beat",{next.getRight()+9,next.getY(),40,29},keyWhite);
        label(txt("값"),{amount.getX()-25,amount.getY(),24,29},keyWhite);
        auto* t=active();
        if(!t){
            label(txt("‘+ 트랙’으로 새 MIDI 컨트롤 트랙을 추가하세요."),r,ink,Justification::centred);
            return;
        }
        g.setColour(keyBlack);g.fillRect(r);
        for(int i=0;i<=4;++i){
            const int v=roundToInt(maximum()*i/4.f),py=roundToInt(y(v));
            label(String(v),{left()+4,py-10,42,20},keyWhite,Justification::centredRight,13);
            g.setColour(line);g.drawHorizontalLine(py,(float)r.getX(),(float)r.getRight());
        }
        // Label ruler in absolute project beats to match numeric entry.
        const auto step=std::pow(2.,std::ceil(std::log2(79.*span/r.getWidth())));
        for(double b=std::ceil((origin-1.e-10)/step)*step;b<origin+span-1.e-10;b+=step){
            const int px=roundToInt(x(b));
            if(px<w-66)label(fmt(b),{px,125,65,23},keyWhite,Justification::centredLeft,13);
            g.setColour(line);g.drawVerticalLine(px,r.getY(),r.getBottom());
        }
        if(trace.isNull())rebuildTrace();
        g.drawImageAt(trace,r.getX()-6,r.getY()-6);
        if(events.empty()&&!drag)label(txt("그래프를 클릭해 점 추가"),r,muted,Justification::centred);
        if(head>=origin&&head<=origin+span){
            g.setColour(ink.withAlpha(.72f));g.drawVerticalLine(roundToInt(x(head)),r.getY()-5,r.getBottom()+4);
        }
        if(drag||chosen()){
            auto e=drag?draft:events[picked].data;
            if(e.beat>=origin&&e.beat<=origin+span){
                const auto px=x(e.beat),py=y(e.value);
                g.setColour(warning);g.fillEllipse(px-4,py-4,8,8);g.drawEllipse(px-7,py-7,14,14,1.3f);
            }
        }
        String message=status;
        if(blocked)message=txt("녹음이나 내보내기를 마친 뒤 편집하세요.");
        else if(message.isEmpty()){
            if(!target(t->targetId))message=txt("대상 미연결 · 재생에 반영되지 않습니다.");
            else if(t->muted)message=txt("Mute · 이 트랙의 컨트롤을 보내지 않습니다.");
            else message=txt("점을 끌어 이동 · 우클릭으로 삭제 · Alt로 미세 조정");
        }
        label(message,{left()+16,h-42,w-left()-157,30},error||blocked?warning:keyWhite);
        label(String(picked+1)+" / "+String((int)events.size()),{w-144,h-42,129,30},accent,Justification::centredRight);
    }
    void mouseDown(const MouseEvent& e)override{
        drag=false;
        if(!active()||locked())return;
        if(isShowing())grabKeyboardFocus();
        auto r=graph();notify();
        if(e.y>=124&&e.y<r.getY()-7&&e.x>=r.getX()&&e.x<=r.getRight()){
            s.seekFromTimeline(jmin(last-tick,at(e.x)));return;
        }
        if(!r.expanded(7).contains(e.getPosition()))return;
        const int point=nearest(e);
        if(e.mods.isPopupMenu()){
            if(point>=0){selectEvent(point,false);deletePoint();}
            return;
        }
        if(!e.mods.isLeftButtonDown()||!ready())return;
        selectEvent(point,false);drag=true;moved=false;
        draft=chosen()?events[picked].data:fromMouse(e);fields(draft);repaint();
    }
    void mouseDrag(const MouseEvent& e)override{
        if(!drag||!active()||locked()||(!moved&&e.getDistanceFromDragStart()<2))return;
        moved=true;draft=fromMouse(e);fields(draft);repaint();
    }
    void mouseUp(const MouseEvent&)override{
        if(!drag)return;
        drag=false;
        if(moved||!chosen())setPoint(draft,chosen());
        repaint();
    }
    void mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& w)override{
        if(drag||!active()||!graph().expanded(8,20).contains(e.getPosition()))return;
        if(e.mods.isCommandDown()){
            if(w.deltaY!=0&&!w.isInertial)zoom(std::pow(2.,-2.*w.deltaY),(at(e.x)-origin)/span);
        }else{
            const double delta=std::abs(w.deltaX)>std::abs(w.deltaY)?w.deltaX:w.deltaY;
            setView(origin-delta*.35*span,span);
        }
    }
    bool keyPressed(const KeyPress& k)override{
        if(dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent()))return false;
        auto mods=k.getModifiers();const auto code=k.getKeyCode();
        if(code==KeyPress::escapeKey){
            if(confirm||drag){drag=false;selectEvent(picked,false);}
            else if(auto* w=findParentComponentOfClass<DocumentWindow>())w->closeButtonPressed();
            return true;
        }
        if(mods.isCommandDown()&&!mods.isAltDown()&&(code=='Z'||code=='Y')){
            history(code=='Y'||mods.isShiftDown());return true;
        }
        if(mods.isAnyModifierKeyDown()||drag)return false;
        if(code==KeyPress::spaceKey){if(!locked())s.togglePlayback();return true;}
        if(code=='M'){toggle();return true;}
        if(code==KeyPress::deleteKey||code==KeyPress::backspaceKey){deletePoint();return true;}
        if(code==KeyPress::leftKey&&picked>0){selectEvent(picked-1,true);return true;}
        if(code==KeyPress::rightKey&&picked+1<(int)events.size()){selectEvent(picked+1,true);return true;}
        return false;
    }
};
} // namespace hw::control19

namespace hw {
juce::Component* Studio::makeControlPanel(){return new control19::Panel(*this);}
void Studio::openControlPanel(){
    if(busy())return;
    if(raiseUtility(juce::String::fromUTF8("MIDI 컨트롤 트랙")))return;
    openUtility(juce::String::fromUTF8("MIDI 컨트롤 트랙"),makeControlPanel());
    settingsWindow->setResizeLimits(780,440,2400,1500);
}
} // namespace hw
