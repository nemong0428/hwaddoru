// Included by Studio.cpp inside hw. Display preferences belong to this computer.
namespace {
int safeScale25(int requested,Rectangle<int> usable,float current){
    if(usable.isEmpty())return 100;
    if(requested<=100)return requested;
    for(int zoom:{150,125,110})
        if(zoom<=requested && usable.getWidth()*current*100>=1144*zoom
            &&usable.getHeight()*current*100>=600*zoom)return zoom;
    return 100;
}
int usableScale25(int requested){
    auto& desktop=Desktop::getInstance();
    auto* main=desktop.getDisplays().getPrimaryDisplay();
    return main?safeScale25(requested,main->userBounds.getLargestIntegerWithin(),desktop.getGlobalScaleFactor()):100;
}
struct LoadPanel25 final:Component,private ListBoxModel,private Timer {
    Studio& studio;
    File log;
    std::vector<ProcessorRow25> rows;
    ListBox list;
    TextButton live{String::fromUTF8("실시간")},errors{String::fromUTF8("오류 기록")};
    StringArray events;
    bool history=false;
    LoadPanel25(Studio& s,File f):studio(s),log(f){
        for(auto* b:{&live,&errors})addAndMakeVisible(b);
        addAndMakeVisible(list);list.setModel(this);list.setRowHeight(34);
        list.setColour(ListBox::backgroundColourId,studio_ui::bg);
        live.onClick=[this]{change(false);};errors.onClick=[this]{change(true);};
        setSize(700,468);change(false);startTimer(500);
    }
    ~LoadPanel25()override{stopTimer();list.setModel(nullptr);}
    void change(bool value){
        history=value;live.setToggleState(!value,dontSendNotification);errors.setToggleState(value,dontSendNotification);
        list.deselectAllRows();list.setVerticalPosition(0);timerCallback();
    }
    void timerCallback()override{
        if(history){
            events.clear();
            if(log.existsAsFile()&&!log.isSymbolicLink()&&log.getSize()<262144){
                events.addLines(log.loadFileAsString());events.removeEmptyStrings();std::reverse(events.begin(),events.end());
            }
        }else if(!studio.busy()){
            rows=studio.audio.processorRows25();
            std::stable_sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){
                return a.failed!=b.failed?a.failed:a.load>b.load;
            });
        }
        list.updateContent();list.repaint();repaint();
    }
    int getNumRows()override{return history?events.size():(int)rows.size();}
    void resized()override{
        live.setBounds(16,14,86,28);errors.setBounds(108,14,96,28);
        list.setBounds(16,80,getWidth()-32,getHeight()-136);
    }
    void paint(Graphics& g)override{
        g.fillAll(panel);int width=getWidth();
        text(g,history?String::fromUTF8("최근 중단 기록  ·  최대 100건"):String::fromUTF8("처리 시간 순  ·  ")+String(rows.size())+String::fromUTF8("개"),
            {216,14,width-236,28},14,muted,Justification::centredRight);
        if(history)text(g,String::fromUTF8("발생 시각       트랙 · 위치       플러그인"),{24,50,width-48,26},14,ink);
        else {
            text(g,String::fromUTF8("트랙 · 위치"),{24,50,115,26},14,muted);
            text(g,String::fromUTF8("악기 · FX"),{146,50,156,26},14,muted);
            text(g,String::fromUTF8("블록 부하"),{width-130,50,100,26},14,muted,Justification::centredRight);
        }

        text(g,String::fromUTF8(history?"오류 기록은 이 컴퓨터에만 보관됩니다.":"시간 비율은 오디오 버퍼 한 개를 처리할 수 있는 시간 기준입니다."),
            {18,getHeight()-52,width-36,22},13,muted);
        text(g,String::fromUTF8(history?"다시 연결하려면 도구에서 ‘중단된 플러그인 다시 시작’을 선택하세요.":"플러그인 응답 대기 시간이 포함됩니다. 병렬 처리하므로 각 값을 합산하지 마세요."),
            {18,getHeight()-30,width-36,22},13,muted);
    }
    void paintOverChildren(Graphics& g)override{
        if(!getNumRows())text(g,String::fromUTF8(history?"중단 기록 없음":"표시할 악기나 FX가 없습니다"),list.getBounds(),14,muted,Justification::centred);
    }
    void paintListBoxItem(int i,Graphics& g,int w,int h,bool selected)override{
        if(i<0||i>=getNumRows())return;
        if(selected||i%2)g.fillAll(selected?Colour(0xff45445a):Colour(0xff302e3c));
        if(history){text(g,events[i],{10,0,w-20,h},14,ink);return;}
        auto& r=rows[(size_t)i];
        const auto tint=r.failed||r.load>80?studio_ui::warning:r.load>50?Colour(0xfffac580):accent;
        text(g,r.slot,{10,0,114,h},14,muted);text(g,r.name,{130,0,w-354,h},14,ink);
        auto bar=Rectangle<int>(w-211,h/2-3,122,6);
        g.setColour(line);g.fillRect(bar);
        g.setColour(tint);g.fillRect(bar.withWidth(roundToInt(bar.getWidth()*jlimit(0.f,1.f,r.load*.01f))));
        text(g,r.failed?String::fromUTF8("중단"):String(r.load,1)+"%",{w-86,0,74,h},14,tint,Justification::centredRight);
    }
};
}
void Studio::logFaults25(){
    StringArray messages;
    std::set<String> current;
    for(const auto& row:audio.processorRows25())if(row.failed){
        const auto label=row.slot+"     "+row.name.replaceCharacters("\r\n","  ").substring(0,128);
        current.insert(label);
        if(!logged25.contains(label))messages.add(Time::getCurrentTime().formatted("%Y-%m-%d  %H:%M:%S")+"     "+label);
    }
    logged25=std::move(current);
    if(messages.isEmpty())return;
    auto log=studioData("plugins-stopped.log");
    if(log.isSymbolicLink())return;
    StringArray lines;
    if(log.existsAsFile()&&log.getSize()<262144)lines.addLines(log.loadFileAsString());
    lines.addArray(messages);lines.removeEmptyStrings();
    while(lines.size()>100)lines.remove(0);
    log.replaceWithText(lines.joinIntoString("\n"),false,false,"\n");
}
void Studio::openLoads25(){
    if(busy())return;
    logFaults25();
    openUtility(String::fromUTF8("악기 · FX 부하와 오류 기록"),new LoadPanel25(*this,studioData("plugins-stopped.log")));
    settingsWindow->setResizeLimits(560,300,2000,1500);
}
void Studio::focusMode25(bool enable){
    simple25=workspace.simple25=enable;
    resized();repaint();
    if(workspace.file!=File())workspace.save();
    showStatus(String::fromUTF8(enable?"간편 화면 · 도구에서 전체 구성으로 전환 가능":"전체 구성 · 사용자 툴바 적용됨"));
}
void Studio::restoreScale25(){
    const auto zoom=usableScale25(workspace.zoom25);
    Desktop::getInstance().setGlobalScaleFactor(zoom*.01f);
    displayScale25=zoom;
}
void Studio::displayMenu25(){
    PopupMenu m;
    m.addSectionHeader(String::fromUTF8("화면 구성"));
    m.addItem(1,String::fromUTF8("간편 · 작곡 중심"),true,simple25);
    m.addItem(2,String::fromUTF8("전체 · 사용자 툴바"),true,!simple25);
    m.addSeparator();m.addSectionHeader(String::fromUTF8("화면 배율"));
    for(int z:{90,100,110,125,150})m.addItem(z,String(z)+"%",usableScale25(z)==z,z==displayScale25);
    m.showMenuAsync(PopupMenu::Options(),[safe=Component::SafePointer<Studio>(this)](int choice){
        if(!safe||!choice)return;
        if(choice<=2){safe->focusMode25(choice==1);return;}
        auto& s=*safe;
        const auto before=display22::connected();
        auto* frame=s.findParentComponentOfClass<DocumentWindow>();
        auto bounds=frame?frame->getBounds():Rectangle<int>();
        s.workspace.zoom25=choice;s.restoreScale25();
        if(frame&&!frame->isFullScreen())
            display22::apply(*frame,bounds,display22::bestOverlap(bounds,before),display22::connected());
        s.workspace.observed.clear();s.workspace.lastDisplayCheck=0;
        s.workspace.save();s.resized();s.repaint();
        s.showStatus(String::fromUTF8("화면 배율  ")+String(s.displayScale25)+"%");
    });
}
