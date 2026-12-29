#include "MixTools.h"
#include "EditorStyle21.h"
#include "Studio.h"
#include "BusRouting.h"
#include "Folders21.h"
#include "PixelIcons.h"
namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
String ko(const char* s){return String::fromUTF8(s);}
String routeName(int bus){
    return bus==0?String("Master"):bus==BusRouting::sendsOnly?String("Sends only"):"Bus "+String::charToString('A'+bus-1);
}
bool setRoutes(Project& p,const std::set<String>& ids,int bus){
    if(!isPositiveAndBelow(bus,BusRouting::sendsOnly+1))return false;
    bool changed=false;
    for(auto& t:p.tracks)if(!t.reference&&ids.count(t.id)){
        const int out=bus==BusRouting::sendsOnly?0:bus;
        changed|=out!=t.bus||t.sendsOnly!=(bus==BusRouting::sendsOnly);
        t.bus=out;t.sendsOnly=bus==BusRouting::sendsOnly;
    }
    return changed;
}
void label(Graphics& g,Rectangle<int> rect,String title,Colour c=ink,int font=14,bool bold=false,int align=Justification::centredLeft){
    g.setFont(FontOptions((float)font,bold?Font::bold:Font::plain));g.setColour(c);
    g.drawText(title,rect,align,true);
}
class Matrix final:public Component,private Timer {
    Studio& studio;
    std::set<String> ids;
    String anchor,dragId;
    int dragBus=-1,dragY=0;
    float initial=0;
    bool saved=false;
    ComboBox output;
    TextButton all{ko("모두")},none{ko("해제")},route{ko("출력 적용")},group{ko("같은 폴더")};
    TextButton addBus{"+ Bus"},removeBus;
    std::array<TextButton,4> banks;
    Viewport view;
    uint64_t seen=0;
    int bank=0,shown=-1;
    static constexpr int row=41,top=105;
    static constexpr int nameWidth=209,outWidth=143,first=nameWidth+outWidth;
    int count()const{return jlimit(1,limits21::buses,studio.project.busCount);}
    int widthPerBank()const{
        const auto space=grid.getWidth()-first;
        if(space>=(count()+1)*86)return count();
        return space>=9*86?8:4;
    }
    int pages()const{return (count()+widthPerBank()-1)/widthPerBank();}
    int columns()const{return jmin(widthPerBank(),count()-bank*widthPerBank())+1;}
    int colWidth()const{return jmax(1,(grid.getWidth()-first)/columns());}
    int destination(int column)const{
        if(column==columns()-1)return limits21::buses;
        return column+bank*widthPerBank();
    }
    void switchBank(int page){
        dragBus=-1;bank=jlimit(0,pages()-1,page);
        for(int i=0;i<(int)banks.size();++i){
            auto& b=banks[(size_t)i];
            b.setVisible(pages()>1&&i<pages());
            if(!b.isVisible())continue;
            const int lo=i*widthPerBank(),hi=jmin(count()-1,lo+widthPerBank()-1);
            auto title=String::charToString('A'+lo);
            if(lo!=hi)title+=" - "+String::charToString('A'+hi);
            b.setButtonText(title);b.setTooltip("Bus "+title);
            b.setToggleState(i==bank,dontSendNotification);
        }
        grid.repaint();repaint();
    }
    void resizeBank(int step){
        if(studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording())return;
        auto& p=studio.project;
        if(!isPositiveAndBelow(count()-1+step,limits21::buses))return;
        if(step<0&&count()<=minimumBusCount22(p,false)){
            studio.showStatus(ko("사용 중인 Bus입니다. Output, Send, Pre와 Automation 연결을 먼저 해제하세요."));
            return;
        }
        studio.checkpoint();changeBusCount22(p,step);
        studio.mixerChanged();update();switchBank(pages()-1);
    }
    Track* byId(const String& id){
        for(auto& t:studio.project.tracks)if(t.id==id&&!t.reference)return &t;
        return nullptr;
    }
    bool locked(const Track& t,int k)const{return k<limits21::buses&&!t.sendsOnly&&t.bus==k+1;}
    static float& send(Track& t,int k){return k==limits21::buses?t.send:t.busSends[k];}
    static bool& pre(Track& t,int k){return k==limits21::buses?t.reverbPre:t.sendPre[k];}
    void update(){
        const auto& p=studio.project;
        if(!ids.empty()){
            std::set<String> retained;
            for(const auto& t:p.tracks)if(!t.reference&&ids.count(t.id))retained.insert(t.id);
            ids.swap(retained);
        }
        if(!byId(anchor))anchor.clear();
        auto* t=byId(anchor);
        group.setEnabled(t&&t->folder.isNotEmpty());
        route.setEnabled(!ids.empty()&&!studio.busy());none.setEnabled(!ids.empty());
        grid.setSize(view.getWidth()-14,jmax(view.getHeight(),row*(int)p.tracks.size()));
        if(shown!=count()){
            const auto last=output.getSelectedId();
            output.clear(dontSendNotification);
            for(int i=0;i<=count();++i)output.addItem(routeName(i),i+1);
            output.addSeparator();output.addItem("Sends only",BusRouting::sendsOnly+1);
            output.setSelectedId(output.indexOfItemId(last)>=0?last:2,dontSendNotification);
            shown=count();
            addBus.setEnabled(count()<limits21::buses);
            removeBus.setEnabled(count()>1);
            removeBus.setButtonText("- "+routeName(count()));
        }
        switchBank(bank);
        seen=studio.revision();grid.repaint();repaint();
    }
    void timerCallback()override{
        if(seen!=studio.revision()||route.isEnabled()!=(!ids.empty()&&!studio.busy()))update();
    }
    void assign(int out,const std::set<String>& groupIds){
        if(studio.busy()||groupIds.empty()||(out>count()&&out!=BusRouting::sendsOnly))return;
        if(std::none_of(studio.project.tracks.begin(),studio.project.tracks.end(),[&](auto& t){
            return !t.reference&&groupIds.count(t.id)&&(t.sendsOnly?BusRouting::sendsOnly:t.bus)!=out;}))return;
        studio.checkpoint();
        setRoutes(studio.project,groupIds,out);studio.mixerChanged();update();
    }
    struct Grid:Component,TooltipClient{
        Matrix& owner;
        explicit Grid(Matrix& m):owner(m){setComponentID("routes");}
        String getTooltip()override{
            auto p=getMouseXYRelative();
            const int i=p.y/row;
            const auto& tracks=owner.studio.project.tracks;
            if(!isPositiveAndBelow(i,(int)tracks.size()))return {};
            const auto& t=tracks[(size_t)i];
            if(p.x<nameWidth)return displayText(t.name)+(t.folder.isEmpty()?String{}:"\n"+t.folder);
            if(t.reference)return {};
            if(p.x<first)return ko("트랙 출력 선택");
            const int column=(p.x-first)/owner.colWidth();
            if(!isPositiveAndBelow(column,owner.columns()))return {};
            if(owner.locked(t,owner.destination(column)))return ko("현재 Output으로 선택한 Bus입니다.");
            return ko("위아래로 드래그   Send 조절\nShift+드래그   미세 조절\n더블클릭   0%\n우클릭   Pre와 Post 전환");
        }
        void paint(Graphics& g)override{owner.drawGrid(g);}
        void mouseDown(const MouseEvent& e)override{owner.hit(e);}
        void mouseDoubleClick(const MouseEvent& e)override{owner.zero(e);}
        void mouseDrag(const MouseEvent& e)override{owner.move(e);}
        void mouseUp(const MouseEvent&)override{owner.dragBus=-1;}
    } grid{*this};
    void drawGrid(Graphics& g){
        const auto& p=studio.project;
        const int w=colWidth();
        const auto clip=g.getClipBounds();
        const int end=jmin((int)p.tracks.size(),(clip.getBottom()+row-1)/row);
        for(int i=jmax(0,clip.getY()/row);i<end;++i){
            int y=i*row;
            if(!g.clipRegionIntersects({0,y,grid.getWidth(),row}))continue;
            auto& t=p.tracks[i];bool selected=ids.count(t.id)!=0;
            g.setColour(selected?selection:i%2?editor21::surface:editor21::base);g.fillRect(0,y,grid.getWidth(),row-1);
            g.setColour(selected?accent:editor21::field);g.fillRect(6,y+13,14,14);
            g.setColour(selected?accent:editor21::secondary);g.drawRect(6,y+13,14,14);
            if(selected){g.setColour(bg);pixel::draw(g,pixel::tick,7.f,y+15.f);}
            g.setColour(displayTrackColour(t.colour));g.fillRect(30,y+8,3,row-16);
            label(g,{42,y,nameWidth-51,row},displayText(t.name),t.reference?keyWhite:ink,15);
            if(t.reference){label(g,{nameWidth,y,200,row},"Reference",keyWhite);continue;}
            g.setColour(editor21::field);g.fillRoundedRectangle((float)nameWidth,y+6.f,outWidth-10.f,row-12.f,4.f);
            label(g,{nameWidth+9,y,outWidth-34,row},routeName(t.sendsOnly?BusRouting::sendsOnly:t.bus),ink,14);
            g.setColour(muted);pixel::centred(g,pixel::down,first-24.f,y+row*.5f);
            for(int column=0;column<columns();++column){
                const int k=destination(column),x=first+column*w;
                if(locked(t,k)){label(g,{x+5,y,w-10,row},"OUT",trackColour(k),13,true,Justification::centred);continue;}
                const auto v=k==limits21::buses?t.send:t.busSends[k];const bool before=k==limits21::buses?t.reverbPre:t.sendPre[k];
                g.setColour(line);g.fillRect(x+6,y+32,w-12,2);
                g.setColour(trackColour(k));g.fillRect(x+6,y+31,roundToInt((w-12)*v),3);
                label(g,{x+6,y+2,w-44,28},String(roundToInt(v*100))+"%",v>0?ink:keyWhite);
                label(g,{x+w-42,y+2,40,28},before?"Pre":"Post",before?warning:muted,12,false,Justification::centred);
            }
        }
        if(p.tracks.empty())label(g,grid.getLocalBounds(),ko("트랙 없음"),keyWhite,15,false,Justification::centred);
    }
    Track* at(const MouseEvent& e){
        const int i=e.y/row;
        auto& tracks=studio.project.tracks;
        if(studio.busy()||!isPositiveAndBelow(i,(int)tracks.size())||tracks[i].reference)return nullptr;
        return &tracks[i];
    }
    void hit(const MouseEvent& e){
        dragBus=-1;saved=false;
        auto* t=at(e);if(!t)return;
        if(e.x<nameWidth){
            if(e.mods.isShiftDown()&&byId(anchor)){
                int firstIndex=e.y/row;
                auto& tracks=studio.project.tracks;
                int lastIndex=(int)(byId(anchor)-tracks.data());
                if(firstIndex>lastIndex)std::swap(firstIndex,lastIndex);
                for(int i=firstIndex;i<=lastIndex;++i)if(!tracks[i].reference)ids.insert(tracks[i].id);
            }else{
                if(!ids.erase(t->id))ids.insert(t->id);
                anchor=t->id;
            }
            update();return;
        }
        if(e.x<first){
            PopupMenu m;
            for(int i=0;i<=count();++i)m.addItem(i+1,routeName(i),true,!t->sendsOnly&&t->bus==i);
            m.addItem(BusRouting::sendsOnly+1,"Sends only",true,t->sendsOnly);
            m.showMenuAsync(PopupMenu::Options().withTargetComponent(&grid),
                [safe=SafePointer<Matrix>(this),id=t->id](int answer){if(safe&&answer)safe->assign(answer-1,{id});});
            return;
        }
        const int w=colWidth(),column=(e.x-first)/w;
        if(!isPositiveAndBelow(column,columns()))return;
        const int k=destination(column);
        if(locked(*t,k))return;
        if(e.mods.isPopupMenu()||(e.x-first)%w>=w-42){
            studio.checkpoint();pre(*t,k)=!pre(*t,k);studio.mixerChanged();update();return;
        }
        dragId=t->id;dragBus=k;dragY=e.y;initial=send(*t,k);
    }
    void move(const MouseEvent& e){
        if(dragBus<0||studio.busy())return;
        auto* t=byId(dragId);
        if(!t||locked(*t,dragBus))return;
        auto& v=send(*t,dragBus);
        float desired=jlimit(0.f,1.f,initial+(dragY-e.y)*(e.mods.isShiftDown()?.001f:.01f));
        if(v==desired)return;
        if(!saved){studio.checkpoint();saved=true;}
        const auto index=(int)(t-studio.project.tracks.data());
        v=desired;studio.mixerChanged();
        seen=studio.revision();
        grid.repaint(0,index*row,grid.getWidth(),row);
    }
    void zero(const MouseEvent& e){
        // The mouse is already up when a double-click arrives, so dragBus is gone.
        auto* t=at(e);if(!t||e.x<first||e.mods.isPopupMenu())return;
        const int w=colWidth(),column=(e.x-first)/w;
        if(!isPositiveAndBelow(column,columns())||(e.x-first)%w>=w-42)return;
        const int k=destination(column);
        if(locked(*t,k)||send(*t,k)==0)return;
        studio.checkpoint();send(*t,k)=0;dragBus=-1;studio.mixerChanged();update();
    }
public:
    explicit Matrix(Studio& s):studio(s){
        for(auto* c:std::initializer_list<Component*>{&all,&none,&group,&output,&route,&addBus,&removeBus,&view})addAndMakeVisible(c);
        for(auto* b:{&all,&none,&group,&route,&addBus,&removeBus})b->setWantsKeyboardFocus(false);
        for(auto* b:{&all,&none,&group})editor21::style(*b);
        for(auto* b:{&addBus,&removeBus})editor21::style(*b,"field");
        editor21::style(output);
        route.setColour(TextButton::buttonColourId,accent);route.setColour(TextButton::textColourOffId,bg);
        output.setTitle("Group output");output.setScrollWheelEnabled(false);
        view.setViewedComponent(&grid,false);view.setScrollBarsShown(true,false);view.setScrollBarThickness(12);
        view.setScrollOnDragMode(Viewport::ScrollOnDragMode::never);
        if(s.track()&&!s.track()->reference){anchor=s.track()->id;ids.insert(anchor);}
        addBus.setComponentID("busAdd");removeBus.setComponentID("busRemove");
        addBus.setTooltip(ko("Bus 한 개 추가 · 최대 16개"));
        removeBus.setTooltip(ko("미사용 마지막 Bus 제거 · 실행 취소로 복원"));
        addBus.onClick=[this]{resizeBank(1);};removeBus.onClick=[this]{resizeBank(-1);};
        for(int i=0;i<(int)banks.size();++i){
            auto& b=banks[(size_t)i];editor21::style(b,"nav");b.setWantsKeyboardFocus(false);
            b.setComponentID(String("send")+String::charToString('A'+4*i)+String::charToString('D'+4*i));
            b.onClick=[this,i]{switchBank(i);};addChildComponent(b);
        }
        all.onClick=[this]{for(auto& t:studio.project.tracks)if(!t.reference)ids.insert(t.id);update();};
        none.onClick=[this]{ids.clear();update();};
        group.onClick=[this]{
            auto* t=byId(anchor);if(!t||t->folder.isEmpty())return;
            ids.clear();for(auto& item:studio.project.tracks)if(!item.reference&&folders21::contains(item.folder,t->folder))ids.insert(item.id);
            update();
        };
        route.onClick=[this]{assign(output.getSelectedId()-1,ids);};
        group.setTooltip(ko("마지막으로 클릭한 트랙의 폴더와 하위 폴더를 함께 선택"));
        setWantsKeyboardFocus(true);setSize(960,526);update();switchBank(s.track()?jmax(0,s.track()->bus-1)/widthPerBank():0);startTimerHz(8);
    }
    ~Matrix()override{stopTimer();view.setViewedComponent(nullptr,false);}
    bool keyPressed(const KeyPress& k)override{
        if(k.getKeyCode()=='Z'&&k.getModifiers().isCommandDown()){
            if(k.getModifiers().isShiftDown())studio.redo();else studio.undo();update();return true;
        }
        if(k==KeyPress::spaceKey){studio.togglePlayback();return true;}
        return false;
    }
    void resized()override{
        const int w=getWidth();
        all.setBounds(190,16,62,29);none.setBounds(258,16,62,29);group.setBounds(326,16,103,29);
        output.setBounds(w-279,16,152,29);route.setBounds(w-119,16,102,29);
        for(int i=0;i<4;++i)banks[(size_t)i].setBounds(65+54*i,69,51,27);
        addBus.setBounds(w-92,getHeight()-37,76,28);
        removeBus.setBounds(w-181,getHeight()-37,84,28);
        view.setBounds(12,top,w-24,getHeight()-top-46);update();
    }
    void paint(Graphics& g)override{
        int w=getWidth(),col=colWidth();g.fillAll(editor21::base);
        label(g,{17,13,156,35},"ROUTING",accent,18,true);
        label(g,{435,14,w-723,32},String((int)ids.size())+ko("개 선택"),ink,14,false,Justification::centred);
        g.setColour(editor21::surface);g.fillRect(10,63,w-20,40);
        label(g,{19,63,nameWidth-15,40},ko("트랙"),muted);
        label(g,{first-66,63,64,40},"Output",muted);
        for(int column=0;column<columns();++column){
            const int k=destination(column);
            label(g,{12+first+column*col,63,col,40},k==limits21::buses?"Reverb":routeName(k+1),trackColour(k),14,true,Justification::centred);
        }
        if(auto* t=byId(anchor)){
            auto name=displayText(t->name);
            if(t->folder.isNotEmpty())name=t->folder+ko("   ·   ")+name;
            label(g,{18,getHeight()-41,w-382,36},name,editor21::secondary,14);
            label(g,{w-355,getHeight()-41,156,36},t->reference?String("Reference"):routeName(t->sendsOnly?BusRouting::sendsOnly:t->bus),
                  accent,14,false,Justification::centredRight);
        }
    }
};
}
Component* makeRoutingMatrix(Studio& s){return new Matrix(s);}
bool verifyMatrix12(){
    Project p;p.tracks.resize(4);
    auto& t=p.tracks[0];auto& ref=p.tracks[1];ref.reference=true;
    t.busSends[0]=.33f;t.sendPre[0]=true;
    std::set<String> ids{t.id,ref.id,p.tracks[3].id};
    if(!setRoutes(p,ids,1)||setRoutes(p,ids,1)||ref.bus!=0||t.bus!=1||p.tracks[3].bus!=1||p.tracks[2].bus!=0)return false;
    if(!setRoutes(p,ids,BusRouting::sendsOnly)||!t.sendsOnly||t.bus||ref.sendsOnly)return false;
    if(!setRoutes(p,ids,3)||t.sendsOnly||t.bus!=3||t.busSends[0]!=.33f||!t.sendPre[0])return false;
    p.busOutput[2]=1;
    if(BusRouting(p).finalOutput(t.bus)!=1||BusRouting::accepts(p.busOutput,0,3)||setRoutes(p,ids,BusRouting::sendsOnly+1))return false;
    if(!setRoutes(p,ids,limits21::buses)||t.sendsOnly||t.bus!=limits21::buses||ref.bus)return false;
    for(int i=0;i<limits21::buses;++i)p.busOutput[i]=i;
    p.busSolo[4]=true;
    BusRouting chain(p);
    if(!chain.valid||chain.finalOutput(t.bus)!=1||BusRouting::accepts(p.busOutput,0,t.bus))return false;
    for(int i=0;i<limits21::buses;++i)
        if(!chain.pass[i]||chain.input[i]!=(i>=4)||chain.order[i]!=limits21::buses-1-i)return false;
    p.busOutput[0]=limits21::buses;
    return !BusRouting(p).valid;
}
}
