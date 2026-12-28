#pragma once
#include "Studio.h"
#include "EditorStyle21.h"
#include "Groove22.h"
#include "Mpe22.h"

namespace hw {
using namespace juce;

// Pending edits belong to the current part + revision. The dialog is
// intentionally detached from live playback until Apply is pressed.
class EventEditor22 final:public Component, private ListBoxModel {
    static String ko(const char* s){return String::fromUTF8(s);}
    static constexpr int ppq=960;
    PianoRoll& roll;
    Studio& owner;
    Clip part;
    int track=-1,clip=-1,mode=0,row=-1,lane=128,point=-1;
    uint64_t revision=0;
    bool loading=false;
    std::vector<int> order;
    std::set<int> picked;
    edit::Groove groove;
    int gridCell=0;
    String message;
    Rectangle<int> frame;
    ListBox list{"events22"};
    TextButton notes{ko("음표 · MPE")},controls{"CC"},steps{ko("Groove 편집")},exit{ko("취소")},apply{ko("적용")},
        remove{ko("이벤트 삭제")},add{ko("이벤트 추가")},mute{"Mute"},clearLane{ko("레인 비우기")},
        capture{ko("선택에서 추출")},keep{ko("끝 위치 유지")},erase{ko("칸 비우기")},use{ko("Groove 보관")};
    ComboBox channel,dimension,length;
    std::array<Slider,5> fields;
    std::array<Slider,2> value;
    struct Canvas final:Component{
        EventEditor22& host;
        explicit Canvas(EventEditor22& panel):host(panel){}
        void paint(Graphics& g)override{host.graph(g);}
        void mouseDown(const MouseEvent& e)override{host.pen(e,true);}
        void mouseDrag(const MouseEvent& e)override{if(!e.mods.isPopupMenu())host.pen(e,false);}
    } canvas{*this};
    int getNumRows()override{return (int)order.size();}
    int source()const{return isPositiveAndBelow(row,(int)order.size())?order[(size_t)row]:-1;}
    Note* note(){return mode==0&&source()>=0?&part.notes[(size_t)source()]:nullptr;}
    static int tick(double b){return roundToInt(b*ppq);}
    bool current()const{return roll.canEditTiming()&&owner.selectedTrack==track&&owner.selectedClip==clip&&revision==owner.revision();}
    void tell(String s){message=std::move(s);repaint();}
    static String name(int c){
        if(c==128)return "Pitch Bend";
        if(c==129)return "Pressure";
        if(c==130)return "Program";
        if(c>=1024)return "VST #"+String(c-1024);
        if(c>130)return "Poly "+pitchName(c-131);
        return "CC "+String(c);
    }
    void paintListBoxItem(int i,Graphics& g,int w,int h,bool selected)override{
        if(!isPositiveAndBelow(i,(int)order.size()))return;
        const int index=order[i];
        g.fillAll(selected?Colour(0xff45486a):i%2?editor21::surface:editor21::base);
        g.setFont(FontOptions(14));
        auto text=[&](const String& s,int x,int width,bool hot=false){
            g.setColour(hot?studio_ui::accent:studio_ui::ink);
            g.drawText(s,x,0,width,h,Justification::centredLeft,true);
        };
        if(mode==0){
            const auto& n=part.notes[index];
            text(String(tick(n.start)),10,85);text((n.muted?"M ":"")+pitchName(n.pitch),100,72,true);
            text(String(roundToInt(127*n.velocity)),178,51);
            if(n.mpe)text("Ch "+String(n.mpe),w-56,53,true);
        }else if(mode==1){
            const auto& e=part.controls[index];
            text(String(tick(e.beat)),10,85);text(name(e.controller),100,w-168,true);text(String(e.value),w-63,60);
        }
    }
    void selectedRowsChanged(int i)override{
        if(loading||!isPositiveAndBelow(i,(int)order.size()))return;
        row=i;point=-1;populate();
    }
    void sort(int which){
        loading=true;order.clear();
        const int count=mode==0?(int)part.notes.size():mode==1?(int)part.controls.size():0;
        for(int i=0;i<count;++i)order.push_back(i);
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){
            return mode==0?part.notes[a].start<part.notes[b].start:part.controls[a].beat<part.controls[b].beat;
        });
        row=-1;list.deselectAllRows();list.updateContent();
        if(count){
            auto match=std::find(order.begin(),order.end(),which);
            row=match==order.end()?0:(int)(match-order.begin());
            list.selectRow(row);list.scrollToEnsureRowIsOnscreen(row);
        }
        loading=false;point=-1;populate();
    }
    void set(Slider& slider,const char* label,int lo,int hi,int v){
        slider.setTitle(ko(label));slider.setRange(lo,jmax(lo+1,hi),1);
        slider.setValue(v,dontSendNotification);slider.setEnabled(hi>lo);
    }
    int get(int i)const{return (int)fields[i].getValue();}
    int pointAt()const{return (int)value[0].getValue();}
    int pointValue()const{return (int)value[1].getValue();}
    void populate(){
        if(loading)return;
        loading=true;
        const int id=source();
        for(auto& f:fields)f.setVisible(mode==2||(id>=0&&mode==0));
        if(mode==0&&id>=0){
            auto& n=part.notes[id];
            set(fields[0],"시작 tick",0,tick(part.length-n.length),tick(n.start));
            set(fields[1],"길이 tick",10,jmax(10,tick(part.length-n.start)),tick(n.length));
            set(fields[2],"Pitch",0,127,n.pitch);
            set(fields[3],"Velocity",1,127,roundToInt(n.velocity*127));
            set(fields[4],"확률 %",1,100,n.probability);
            mute.setToggleState(n.muted,dontSendNotification);
            channel.setSelectedId(jmax(1,n.mpe),dontSendNotification);
            dimension.setSelectedId(lane,dontSendNotification);
            point=-1;
            for(size_t j=0;j<n.expression.size();++j)if(n.expression[j].controller==lane){point=(int)j;break;}
        }else if(mode==1&&id>=0){
            auto& e=part.controls[id];
            for(int i=0;i<3;++i)fields[i].setVisible(true);
            set(fields[0],"위치 tick",0,jmax(0,tick(part.length)-1),tick(e.beat));
            set(fields[1],"번호",0,e.controller>=1024?16383:258,e.controller);
            fields[1].setEnabled(e.controller<1024);
            set(fields[2],"값",0,e.controller>=1024?16383:mpe22::high(e.controller),e.value);
        }else if(mode==2){
            set(fields[0],"Timing %",0,100,100);
            set(fields[1],"Accent %",0,100,100);
            set(fields[2],"회전",0,length.getSelectedId()-1,0);
            fields[3].setVisible(false);fields[4].setVisible(false);
        }
        loading=false;resized();refreshPoint();
    }
    void refreshPoint(){
        loading=true;
        if(mode==0&&note()){
            auto& n=*note();
            bool linked=isPositiveAndBelow(point,(int)n.expression.size());
            const int pos=linked?n.expression[point].position:0;
            const int v=linked?n.expression[point].value:mpe22::defaults[mpe22::lane(lane)];
            set(value[0],"위치",0,65535,pos);set(value[1],"값",0,mpe22::high(lane),v);
            for(auto& f:value)f.setEnabled(linked);
            remove.setEnabled(linked);clearLane.setEnabled(linked);
            tell(owner.track()&&owner.track()->instrument=="vst3"?ko("MPE Lower Zone  ·  악기의 MPE 설정을 켜세요."):
                 ko("MPE는 지원 VST3에서 재생됩니다. MIDI 파일로도 내보낼 수 있습니다."));
        }else if(mode==1){
            remove.setEnabled(source()>=0);
            tell(ko("CC 0~127    Pitch Bend 128    Pressure 129    Program 130    Poly AT 131~258"));
        }else if(mode==2){
            set(value[0],"밀기 %",-49,49,roundToInt(groove.offset[gridCell]*100));
            set(value[1],"강약",-127,127,roundToInt(groove.accent[gridCell]));
            tell(ko("선택 음표 ")+String((int)picked.size())+ko("개    ·    ")+String(gridCell+1)+ko("번 칸   ")+
                 (groove.used[gridCell]?ko("사용 중"):ko("건너뜀"))+"    ·    Grid "+String(groove.grid,4));
        }else tell(ko("파트에 편집할 음표가 없습니다."));
        loading=false;canvas.repaint();repaint();
    }
    void fieldChanged(int i){
        if(loading)return;
        const int id=source();
        if(mode==2){canvas.repaint();return;}
        if(id<0)return;
        if(auto* n=note()){
            if(i==0)n->start=jlimit(0.,jmax(0.,part.length-n->length),get(0)/double(ppq));
            if(i==1)n->length=jmin(part.length-n->start,jmax(.01,get(1)/double(ppq)));
            if(i==2)n->pitch=get(i);
            if(i==3)n->velocity=get(i)/127.f;
            if(i==4)n->probability=get(i);
            if(i<2){
                loading=true;
                if(i==0)set(fields[1],"길이 tick",10,tick(part.length-n->start),tick(n->length));
                else set(fields[0],"시작 tick",0,tick(part.length-n->length),tick(n->start));
                fields[i].setValue(i==0?tick(n->start):tick(n->length),dontSendNotification);
                loading=false;
            }
        }else if(mode==1){
            auto& e=part.controls[id];
            if(i==0)e.beat=jmin(part.length-1.e-9,get(i)/double(ppq));
            if(i==1){
                e.controller=get(i);e.value=jmin(e.value,mpe22::high(e.controller));
                set(fields[2],"값",0,mpe22::high(e.controller),e.value);
            }
            if(i==2)e.value=get(i);
        }
        list.repaint();canvas.repaint();
    }
    void put(int pos,int v,bool replace){
        auto* n=note();if(!n)return;
        if(replace&&isPositiveAndBelow(point,(int)n->expression.size()))n->expression.erase(n->expression.begin()+point);
        Expression22 e{(uint16_t)pos,(uint8_t)lane,(uint16_t)v};
        if(!mpe22::insert(*n,e)){tell(ko("한 음표의 표현점은 최대 256개입니다."));return;}
        if(!n->mpe){n->mpe=2;channel.setSelectedId(2,dontSendNotification);}
        point=(int)(std::find(n->expression.begin(),n->expression.end(),e)-n->expression.begin());
        list.repaint();refreshPoint();
    }
    void removePoint(){
        if(auto* n=note();n&&isPositiveAndBelow(point,(int)n->expression.size())){
            n->expression.erase(n->expression.begin()+point);populate();
        }
    }
    void editValue(){
        if(loading)return;
        if(mode==2){
            groove.used.set(gridCell);
            groove.offset[gridCell]=pointAt()*.01;
            groove.accent[gridCell]=pointValue();refreshPoint();
        }else if(mode==0)put(pointAt(),pointValue(),true);
    }
    void selectMode(int which){
        mode=which;
        for(auto* button:{&notes,&controls,&steps})
            button->setToggleState(button==(mode==0?&notes:mode==1?&controls:&steps),dontSendNotification);
        sort(!picked.empty()?*picked.begin():0);
    }
    void close(){
        setVisible(false);part={};order.clear();picked.clear();roll.timingDirty=true;
        if(roll.isShowing())roll.grabKeyboardFocus();
    }
    void commit(){
        if(!current()){close();return;}
        auto* currentPart=owner.clip();
        // Validate the unmodified draft first. A rejected Apply must not add
        // another round of timing and velocity changes on the next attempt.
        size_t events=0,points=0;
        for(const auto& item:owner.project.controlTracks)events+=item.controls.size();
        for(const auto& t:owner.project.tracks)for(const auto& c:t.clips){
            const bool linked=&c==currentPart||(&t==owner.track()&&part.patternId.isNotEmpty()&&c.patternId==part.patternId);
            const auto& src=linked?part:c;
            events+=src.controls.size();
            for(const auto& n:src.notes)points+=n.expression.size();
        }
        if(events>limits21::events||points>limits21::events){
            tell(ko("연결 파트를 포함한 MIDI 이벤트 수가 한도를 초과합니다."));return;
        }
        if(mode==2){
            if(picked.empty()){tell(ko("먼저 입력 트랙에서 바꿀 음표를 선택하세요."));return;}
            if(!groove.used.any()){tell(ko("적용할 칸이 없습니다."));return;}
            if(!groove22::apply(part,picked,groove,length.getSelectedId(),get(2),get(0),get(1),keep.getToggleState())
               &&part.notes==owner.clip()->notes&&part.controls==owner.clip()->controls){
                tell(ko("변경할 음표가 없습니다. 선택한 음표와 Groove 칸을 확인하세요."));return;
            }
        }
        std::stable_sort(part.controls.begin(),part.controls.end(),[](const auto& a,const auto& b){return a.beat<b.beat;});
        if(currentPart->notes==part.notes&&currentPart->controls==part.controls){close();return;}
        owner.checkpoint();
        currentPart->notes=std::move(part.notes);currentPart->controls=std::move(part.controls);
        owner.changed(true);close();roll.syncRange();roll.repaint();
    }
    void pen(const MouseEvent& e,bool down){
        const auto area=canvas.getLocalBounds().reduced(9,10);
        if(mode==2){
            gridCell=jlimit(0,length.getSelectedId()-1,int((e.x-area.getX())*length.getSelectedId()/double(area.getWidth())));
            if(e.mods.isPopupMenu()){groove.used.reset(gridCell);groove.offset[gridCell]=groove.accent[gridCell]=0;}
            else if(!down||e.getNumberOfClicks()>1){
                groove.used.set(gridCell);
                const auto amount=jlimit(-1.,1.,(area.getCentreY()-e.y)*2.3/area.getHeight());
                if(e.mods.isShiftDown()) groove.accent[gridCell]=roundToInt(amount*127.);
                else groove.offset[gridCell]=roundToInt(amount*49.)*.01;
            }
            refreshPoint();return;
        }
        auto* n=note();if(!n)return;
        auto x=jlimit(0.,1.,double(e.x-area.getX())/area.getWidth());
        auto y=jlimit(0.,1.,double(area.getBottom()-e.y)/area.getHeight());
        if(down){
            float distance=10.f;point=-1;
            for(size_t i=0;i<n->expression.size();++i){
                const auto& p=n->expression[i];if(p.controller!=lane)continue;
                const auto d=std::hypot((mpe22::fraction(p.position)-x)*area.getWidth(),
                                        (double(p.value)/mpe22::high(lane)-y)*area.getHeight());
                if(d<distance){point=(int)i;distance=(float)d;}
            }
            if(e.mods.isPopupMenu()){if(point>=0)removePoint();return;}
            if(point>=0){refreshPoint();return;}
        }
        if(!down&&point<0)return;
        put(mpe22::position(x),roundToInt(y*mpe22::high(lane)),!down);
    }
    void graph(Graphics& g){
        using namespace studio_ui;
        g.fillAll(editor21::inset);
        auto a=canvas.getLocalBounds().reduced(9,10);
        if(mode==2){
            const int cells=length.getSelectedId();
            for(int i=0;i<cells;++i){
                auto x=a.getX()+i*a.getWidth()/cells;auto w=(a.getX()+(i+1)*a.getWidth()/cells)-x;
                if(i==gridCell){g.setColour(accent.withAlpha(.13f));g.fillRect(x,a.getY(),w,a.getHeight());}
                g.setColour(editor21::divider);g.drawVerticalLine(x,a.getY(),a.getBottom());
                g.setColour(i==gridCell?accent:editor21::secondary);g.setFont(FontOptions(13));
                g.drawText(String(i+1),x,a.getY(),w,19,Justification::centred);
                if(!groove.used[i])continue;
                const int base=a.getCentreY(),high=roundToInt(groove.offset[i]*a.getHeight()*.88);
                g.setColour(accent);g.fillRect(x+8,jmin(base,base-high),w/2-10,jmax(2,std::abs(high)));
                g.setColour(Colour(0xffffaf9f));
                auto velocity=roundToInt(groove.accent[i]*a.getHeight()*.0033);
                g.fillRect(x+2+w/2,jmin(base,base-velocity),w/2-10,jmax(2,std::abs(velocity)));
            }
            g.setColour(editor21::secondary);g.drawHorizontalLine(a.getCentreY(),a.getX(),a.getRight());
            return;
        }
        if(mode==1){
            auto n=source();
            if(n<0)return;
            auto& selected=part.controls[n];
            g.setColour(accent);g.setFont(FontOptions(14,Font::bold));
            auto title=a.removeFromTop(27);
            g.drawText(name(selected.controller),title.removeFromLeft(147),Justification::centredLeft);
            g.setColour(editor21::secondary);g.setFont(FontOptions(14));
            g.drawText(String(tick(selected.beat))+" tick    "+ko("값 ")+String(selected.value),title,Justification::centredRight);
            a.reduce(5,6);
            const int max=selected.controller>=1024?16383:mpe22::high(selected.controller);
            g.setColour(editor21::divider);
            for(int i=0;i<=4;++i){
                g.drawVerticalLine(a.getX()+i*a.getWidth()/4,a.getY(),a.getBottom());
                g.drawHorizontalLine(a.getY()+i*a.getHeight()/4,a.getX(),a.getRight());
            }
            auto place=[&](const MidiControl& e){
                return Point<float>{(float)(a.getX()+a.getWidth()*e.beat/part.length),
                                    (float)(a.getBottom()-double(a.getHeight())*e.value/max)};
            };
            int previous=-1;
            for(int index:order){
                const auto& e=part.controls[(size_t)index];
                if(e.controller!=selected.controller)continue;
                auto pos=place(e);if(previous==roundToInt(pos.x))continue;
                previous=roundToInt(pos.x);
                g.setColour(accent.withAlpha(.60f));g.drawLine(pos.x,pos.y,pos.x,a.getBottom(),2.f);
                g.fillEllipse(pos.x-2.5f,pos.y-2.5f,5.,5.);
            }
            auto pos=place(selected);g.setColour(warning);g.drawLine(pos.x,pos.y,pos.x,a.getBottom(),2.f);
            g.fillEllipse(pos.x-4,pos.y-4,8.f,8.f);
            return;
        }
        if(!note())return;
        g.setColour(editor21::divider);
        for(int i=1;i<8;++i)g.drawVerticalLine(a.getX()+i*a.getWidth()/8,a.getY(),a.getBottom());
        for(int i=1;i<4;++i)g.drawHorizontalLine(a.getY()+i*a.getHeight()/4,a.getX(),a.getRight());
        auto x=(float)a.getX();
        auto level=[&](int v){return (float)(a.getBottom()-double(a.getHeight())*v/mpe22::high(lane));};
        auto y=level(mpe22::defaults[mpe22::lane(lane)]);
        for(int i=0;i<(int)note()->expression.size();++i){
            const auto& e=note()->expression[i];if(e.controller!=lane)continue;
            float nx=a.getX()+mpe22::fraction(e.position)*a.getWidth(),ny=level(e.value);
            g.setColour(accent);g.drawLine(x,y,nx,y,1.6f);g.drawLine(nx,y,nx,ny,1.6f);
            g.setColour(i==point?warning:ink);g.fillEllipse(nx-4,ny-4,8,8);
            x=nx;y=ny;
        }
        g.setColour(accent);g.drawLine(x,y,(float)a.getRight(),y,1.6f);
    }
public:
    explicit EventEditor22(PianoRoll& p):roll(p),owner(p.studio){
        setComponentID("eventEditor22");setWantsKeyboardFocus(true);setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        auto child=[this](Component& item,String id){item.setComponentID(id);addAndMakeVisible(item);};
        child(list,"eventList22");list.setRowHeight(26);list.setModel(this);list.setColour(ListBox::backgroundColourId,editor21::base);
        child(notes,"eventNotes");child(controls,"eventCC");child(steps,"eventGroove");child(exit,"eventCancel");child(apply,"eventApply");
        child(add,"eventAdd");child(remove,"eventDelete");child(mute,"eventMute");child(clearLane,"eventClear");
        child(capture,"grooveCapture");child(keep,"grooveKeep");child(erase,"grooveErase");child(use,"grooveStore");
        child(channel,"eventMember");child(dimension,"eventDimension");child(length,"grooveLength");child(canvas,"eventCanvas");
        for(auto* button:{&notes,&controls,&steps,&exit,&add,&remove,&mute,&clearLane,&capture,&keep,&erase,&use})
            editor21::style(*button,(button==&notes||button==&controls||button==&steps)?"nav":"field");
        for(auto* combo:{&channel,&dimension,&length}){editor21::style(*combo);combo->setScrollWheelEnabled(false);}
        apply.setColour(TextButton::buttonColourId,studio_ui::accent);
        apply.setColour(TextButton::textColourOffId,studio_ui::keyBlack);
        channel.addItem(ko("일반"),1);
        for(int ch=2;ch<=16;++ch)channel.addItem("MPE    "+String(ch),ch);
        channel.setTooltip(ko("선호 멤버 채널 · 겹치는 음표는 재생할 때 다른 빈 채널을 사용합니다."));
        dimension.addItem("Pitch Bend",128);dimension.addItem("Slide    CC74",74);dimension.addItem("Pressure",129);
        for(int i=1;i<=16;++i)length.addItem(String(i)+ko("칸 반복"),i);
        length.setSelectedId(16,dontSendNotification);
        length.onChange=[this]{
            if(loading)return;
            const auto last=length.getSelectedId()-1;
            gridCell=jmin(gridCell,last);set(fields[2],"회전",0,last,jmin(last,get(2)));refreshPoint();
        };
        channel.onChange=[this]{
            if(loading||!note())return;
            note()->mpe=channel.getSelectedId()==1?0:channel.getSelectedId();
            if(!note()->mpe)note()->expression.clear();
            list.repaint();populate();
        };
        dimension.onChange=[this]{if(!loading){lane=dimension.getSelectedId();populate();}};
        auto slider=[&](Slider& s,String id){
            child(s,id);editor21::style(s);s.setScrollWheelEnabled(false);
            s.setSliderStyle(Slider::LinearHorizontal);s.setTextBoxStyle(Slider::TextBoxRight,false,72,26);
        };
        for(int i=0;i<5;++i){
            auto& f=fields[i];slider(f,"eventField"+String(i));f.onValueChange=[this,i]{fieldChanged(i);};
        }
        for(int i=0;i<2;++i){
            auto& f=value[i];slider(f,"eventValue"+String(i));f.onValueChange=[this]{editValue();};
        }
        notes.onClick=[this]{selectMode(0);};controls.onClick=[this]{selectMode(1);};steps.onClick=[this]{selectMode(2);};
        mute.setClickingTogglesState(true);keep.setClickingTogglesState(true);
        mute.onClick=[this]{if(note()){note()->muted=mute.getToggleState();list.repaint();}};
        clearLane.onClick=[this]{
            if(note())std::erase_if(note()->expression,[&](const auto& e){return e.controller==lane;});
            populate();
        };
        add.onClick=[this]{
            if(mode==1){
                if(part.controls.size()>=limits21::events){tell(ko("컨트롤 이벤트 한도 초과"));return;}
                part.controls.push_back({jlimit(0.,jmax(0.,part.length-1./ppq),owner.audio.position()-part.start),1,0});
                sort((int)part.controls.size()-1);
            }
        };
        remove.onClick=[this]{
            if(mode==0){removePoint();return;}
            if(mode==1&&source()>=0){
                int item=source();part.controls.erase(part.controls.begin()+item);
                sort(jmin(item,(int)part.controls.size()-1));
            }
        };
        capture.onClick=[this]{
            if(picked.empty()){tell(ko("입력 트랙의 음표를 선택한 뒤 다시 여세요."));return;}
            groove=edit::extractGroove(part,picked,owner.snap);
            // Highlight the first captured cell. If the selection starts on
            // an upbeat, editing an empty downbeat would appear to do nothing.
            gridCell=0;
            for(int i=0;i<length.getSelectedId();++i)if(groove.used[i]){gridCell=i;break;}
            refreshPoint();
        };
        erase.onClick=[this]{groove.used.reset(gridCell);groove.offset[gridCell]=groove.accent[gridCell]=0;refreshPoint();};
        use.onClick=[this]{
            if(!current())return;
            roll.groove=groove22::cycle(groove,length.getSelectedId(),get(2));
            tell(ko("이 세션에 16칸으로 보관됨 · 다른 음표를 골라 Groove의 추출한 리듬을 선택하세요."));
        };
        apply.onClick=[this]{commit();};exit.onClick=[this]{close();};
    }
    ~EventEditor22()override{list.setModel(nullptr);}
    void start(bool editGroove){
        if(!roll.canEditTiming())return;
        roll.syncRange();revision=owner.revision();track=owner.selectedTrack;clip=owner.selectedClip;
        part=*owner.clip();picked.clear();
        for(auto i:roll.selection)if(isPositiveAndBelow(i,(int)part.notes.size()))picked.insert(i);
        gridCell=0;groove=roll.groove;groove.grid=owner.snap;
        length.setSelectedId(16,dontSendNotification);keep.setToggleState(false,dontSendNotification);
        setVisible(true);toFront(false);selectMode(editGroove?2:0);
        if(isShowing())grabKeyboardFocus();
    }
    void sync(){if(isVisible()&&!current())close();}
    bool keyPressed(const KeyPress& key)override{
        if(key==KeyPress::escapeKey)close();
        if(key==KeyPress::returnKey)commit();
        return true;
    }
    void resized()override{
        const int w=jmin(962,getWidth()-26),h=jmin(510,getHeight()-26);
        frame={(getWidth()-w)/2,(getHeight()-h)/2,w,h};
        auto x=frame.getX()+16,y=frame.getY()+14,right=frame.getRight()-16,bottom=frame.getBottom()-15;
        notes.setBounds(x,y,120,29);controls.setBounds(x+122,y,68,29);steps.setBounds(x+196,y,126,29);
        exit.setBounds(right-181,bottom-29,80,29);apply.setBounds(right-94,bottom-29,94,29);
        const bool selected=note()!=nullptr;
        list.setVisible(mode!=2&&!order.empty());list.setBounds(x,y+79,296,h-156);
        for(auto* item:std::initializer_list<Component*>{&channel,&dimension,&mute,&clearLane})item->setVisible(selected);
        for(auto* item:std::initializer_list<Component*>{&capture,&use,&length,&keep,&erase})item->setVisible(mode==2);
        for(auto& v:value)v.setVisible(selected||mode==2);
        add.setVisible(mode==1);remove.setVisible(selected||mode==1);
        remove.setButtonText(ko(mode==0?"점 삭제":"이벤트 삭제"));
        x+=mode==2?0:315;
        int width=right-x;
        if(mode==0){
            for(int i=0;i<5;++i)fields[i].setBounds(x+i*width/5,y+79,width/5-6,26);
            channel.setBounds(x,y+120,119,28);dimension.setBounds(x+127,y+120,146,28);
            mute.setBounds(right-66,y+120,66,28);clearLane.setBounds(right-183,y+120,111,28);
            remove.setBounds(right-84,bottom-87,84,27);
            canvas.setBounds(x,y+161,width,h-295);
            for(int i=0;i<2;++i)value[i].setBounds(x+49+i*(width-89)/2,bottom-87,(width-89)/2-55,27);
        }else if(mode==1){
            for(int i=0;i<3;++i)fields[i].setBounds(x+i*width/3,y+79,width/3-9,26);
            add.setBounds(x,y+123,116,28);remove.setBounds(x+125,y+123,116,28);
            canvas.setBounds(x,y+173,width,h-270);
        }else{
            length.setBounds(x,y+78,122,28);
            for(int i=0;i<3;++i)fields[i].setBounds(x+135+i*(width-270)/3,y+79,(width-270)/3-9,26);
            keep.setBounds(right-128,y+78,128,28);
            canvas.setBounds(x,y+118,width,h-253);
            capture.setBounds(right-261,y,130,28);use.setBounds(right-123,y,123,28);
            for(int i=0;i<2;++i)value[i].setBounds(x+74+i*(width-145)/2,bottom-87,(width-145)/2-91,27);
            erase.setBounds(right-132,bottom-87,132,27);
        }
        canvas.setVisible(mode==2||source()>=0);
        repaint();
    }
    void paint(Graphics& g)override{
        using namespace studio_ui;
        g.fillAll(keyBlack.withAlpha(.55f));g.setColour(editor21::base);g.fillRoundedRectangle(frame.toFloat(),5.f);
        g.setColour(editor21::divider);g.drawRoundedRectangle(frame.toFloat(),5.f,1.f);
        int x=frame.getX()+16,y=frame.getY()+14,right=frame.getRight()-16,bottom=frame.getBottom()-15;
        g.drawHorizontalLine(y+38,x,right);g.drawHorizontalLine(bottom-42,x,right);
        auto label=[&](String text,int l,int top,int w,Colour c=editor21::secondary){
            g.setColour(c);g.setFont(FontOptions(14));g.drawText(text,l,top,w,23,Justification::centredLeft,true);
        };
        if(mode!=2){
            label(ko("시작 tick"),x+10,y+50,88);
            label(mode==0?"Pitch":ko("종류"),x+100,y+50,76);
            if(mode==0)label("Vel",x+178,y+50,42);
            label(mode==0?"MPE":ko("값"),x+(mode==0?240:233),y+50,53);
            label(ko("입력 파트    ")+part.name+"    ·    960 PPQ",x+338,y+3,right-x-340,accent);
            if(order.empty())label(ko(mode==0?"선택한 MIDI 파트에 음표가 없습니다.":"이벤트 추가로 CC를 입력하세요."),x+12,y+95,273);
        }
        for(auto& f:fields)if(f.isVisible())label(f.getTitle(),f.getX(),f.getY()-26,f.getWidth());
        for(auto& f:value)if(f.isVisible())label(f.getTitle(),f.getX()-(mode==2?74:49),f.getY()+2,mode==2?74:45);
        if(mode==0&&note())label(ko("클릭으로 점 추가 · 드래그로 조절 · 우클릭 삭제 · 위치 0~65535"),x+315,bottom-61,right-x-315);
        if(mode==2)label(ko("칸 선택 · 위아래로 드래그하면 Timing · Shift를 누르면 Accent · 우클릭으로 초기화"),x,bottom-61,right-x);
        label(message,x,bottom-27,right-x-192,accent);
    }
};
}
