// Included by SessionFiles.cpp in namespace hw.
namespace {
Result versionReady22(Studio& s,const File& file){
    if(s.busy()||s.audio.isRecording()||s.audio.midiRecording())
        return versions22::fail("녹음이나 렌더를 마친 뒤 다시 시도하세요.");
    if(file==File())return versions22::fail("먼저 프로젝트를 저장하세요.");
    return Result::ok();
}
}
Result Studio::saveVersion22(const File& base,const String& name,const String& id,File& dest){
    if(auto r=versionReady22(*this,currentFile);r.failed())return r;
    finishAutomation();
    audio.captureStates(project);
    auto result=versions22::Library(base,currentFile).save(project,name,id,dest);
    if(result.wasOk())showStatus((id.isEmpty()?ko("편곡 저장됨 · "):ko("트랙 버전 저장됨 · "))+name.trim());
    return result;
}
Result Studio::restoreVersion22(const File& base,const File& folder){
    if(auto r=versionReady22(*this,currentFile);r.failed())return r;
    versions22::Library lib(base,currentFile);
    versions22::Item item;
    Project stored;
    if(auto r=lib.load(folder,item,stored);r.failed())return r;
    finishAutomation();audio.captureStates(project);
    versions22::Effect changes;
    if(!item.whole()){
        auto track=std::move(stored.tracks.front());
        stored=project;
        if(auto r=versions22::merge(stored,std::move(track),changes);r.failed())return r;
    }else if(auto* active=track()){
        changes.index=jmax(0,versions22::findTrack(stored,active->id));
    }
    // Match normal undo/redo handling. Keep the filename, the transport
    // position and the history. No write to the original project on recall.
    recordUndo();
    piano.clearSelection();
    selectedTrack=changes.index;selectedClip=0;selectedAudio=-1;
    const auto trouble=applyProject(std::move(stored),true,true);
    if(track())select(selectedTrack,selectedClip,true);
    dirty=true;
    auto info=(item.whole()?ko("편곡 복원됨 · "):changes.appended?ko("삭제한 트랙 복원됨 · "):ko("트랙 복원됨 · "))+item.name;
    if(changes.lost)info+=ko("   ·   입력 ")+String(changes.lost)+ko("개 해제");
    if(changes.unfrozen)info+=ko("   ·   Freeze 해제");
    showStatus(info);
    if(trouble.isNotEmpty())showError(info+"\n"+trouble);
    return Result::ok();
}

class VersionPanel22 final : public Component,private ListBoxModel,private Timer {
    using Item=versions22::Item;
    Studio& studio;
    const File base,project;
    versions22::Library library;
    std::vector<Item> rows;
    ListBox list{"versions",this};
    TextButton all{ko("편곡 전체")},trackOnly{ko("트랙별")},save{ko("버전 저장")},refresh{ko("새로고침")},
               rename{ko("이름 변경")},trash{ko("휴지통")},recall{ko("복원")};
    TextEditor name;
    String active,scope,status;
    int64 bytes=0;
    bool tracks=false,error=false;
    bool available()const{
        return project==studio.currentFile&&versionReady22(studio,project).wasOk();
    }
    const Item* selected()const{
        const int n=list.getSelectedRow();
        return isPositiveAndBelow(n,(int)rows.size())?&rows[(size_t)n]:nullptr;
    }
    void message(const String& text={},bool bad=false){
        status=text;error=bad;repaint();
    }
    void updateButtons(){
        const bool open=available(),chosen=open&&selected();
        save.setEnabled(open&&(!tracks||active.isNotEmpty()));
        rename.setEnabled(chosen);trash.setEnabled(chosen);recall.setEnabled(chosen);
        if(project!=studio.currentFile)message(ko("프로젝트가 변경됐습니다. 버전 창을 다시 열어 주세요."),true);
    }
    void timerCallback()override{
        auto* t=studio.track();
        auto id=t?t->id:String{};
        auto label=t?String(studio.selectedTrack+1).paddedLeft('0',2)+"   "+t->name:ko("트랙을 선택하세요.");
        if(active!=id||scope!=label){active=id;scope=label;list.repaint();repaint();}
        updateButtons();
    }
    void reload(File focus={}){
        timerCallback();list.deselectAllRows();
        rows=library.list();bytes=0;
        std::erase_if(rows,[this](const Item& i){return i.whole()==tracks;});
        int selectedRow=0;
        for(int n=0;n<(int)rows.size();++n){
            auto& i=rows[(size_t)n];bytes+=i.bytes;
            if(i.folder==focus)selectedRow=n;
        }
        list.updateContent();
        if(!rows.empty()){list.selectRow(selectedRow);list.scrollToEnsureRowIsOnscreen(selectedRow);}
        updateButtons();list.repaint();message();
    }
    void switchMode(bool trackMode){
        tracks=trackMode;
        all.setToggleState(!tracks,dontSendNotification);trackOnly.setToggleState(tracks,dontSendNotification);
        reload();
    }
    void saveNow(){
        if(!available()){updateButtons();return;}
        if(tracks&&(!studio.track()||studio.track()->id!=active)){
            timerCallback();message(ko("선택한 트랙이 바뀌었습니다. 저장할 트랙을 확인하세요."),true);return;
        }
        const auto text=name.getText().trim();
        auto title=text.isNotEmpty()?text:(tracks?ko("트랙 "):ko("편곡 "))+Time::getCurrentTime().formatted("%m/%d %H:%M:%S");
        File focus;
        if(auto r=studio.saveVersion22(base,title,tracks?active:String{},focus);r.failed()){
            message(r.getErrorMessage(),true);return;
        }
        name.clear();reload(focus);message(ko("버전 저장됨 · ")+title);
    }
    void changeName(){
        if(!available()||!selected())return;
        auto i=*selected();
        if(name.getText().trim().isEmpty()){
            name.setText(i.name,false);name.selectAll();name.grabKeyboardFocus();
            message(ko("이름을 입력한 뒤 ‘이름 변경’을 누르세요."));return;
        }
        if(auto r=library.change(i,name.getText(),false);r.failed()){message(r.getErrorMessage(),true);return;}
        name.clear();reload(i.folder);message(ko("버전 이름 변경됨"));
    }
    void confirm(bool remove){
        if(!available()||!selected())return;
        auto i=*selected();
        auto detail=remove?ko("선택한 버전만 휴지통으로 옮깁니다. 원본 프로젝트와 오디오 파일은 유지됩니다."):
                  i.whole()?ko("현재 편곡과 Mixer 전체를 바꿉니다."):
                  versions22::findTrack(studio.project,i.trackId)<0?
                    ko("삭제한 트랙을 마지막에 추가합니다.   ")+i.trackName:
                    ko("원래 트랙의 파트와 채널 설정만 바꿉니다.   ")+i.trackName;
        if(!remove){
            if(!i.whole())detail+=ko("\n사라진 입력은 해제됩니다. 독립 MIDI 컨트롤 트랙은 유지됩니다.");
            detail+=ko("\n프로젝트 파일은 바뀌지 않으며 실행 취소할 수 있습니다.");
        }
        AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon)
            .withTitle(remove?ko("버전 삭제"):ko("버전 복원")).withMessage(i.name+"\n\n"+detail)
            .withButton(remove?ko("휴지통으로 이동"):ko("복원")).withButton(ko("취소")),
            [self=Component::SafePointer<VersionPanel22>(this),i,remove,rev=studio.revision()](int result){
                if(!self||result!=1||!self->available())return;
                if(!remove&&self->studio.revision()!=rev){
                    self->message(ko("프로젝트가 변경됐습니다. 다시 확인해 주세요."),true);return;
                }
                auto r=remove?self->library.change(i,{},true):self->studio.restoreVersion22(self->base,i.folder);
                if(!self)return;
                if(r.failed()){self->message(r.getErrorMessage(),true);return;}
                self->reload(i.folder);
                self->message(remove?ko("버전을 휴지통으로 옮겼습니다."):self->studio.status);
            });
    }
    static void draw(Graphics& g,Rectangle<int> rect,const String& text,Colour colour,int size=14,bool bold=false,
                     int align=Justification::centredLeft){
        g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));g.setColour(colour);
        g.drawText(text,rect,align,true);
    }
    int getNumRows()override{return (int)rows.size();}
    void selectedRowsChanged(int)override{updateButtons();message();}
    void paintListBoxItem(int n,Graphics& g,int w,int h,bool chosen)override{
        if(!isPositiveAndBelow(n,(int)rows.size()))return;
        const auto& i=rows[(size_t)n];
        g.fillAll(chosen?studio_ui::selection:n%2?editor21::surface:editor21::base);
        if(chosen){g.setColour(studio_ui::accent);g.fillRect(0,6,3,h-12);}
        auto summary=i.summary;
        if(!i.whole()){
            int at=versions22::findTrack(studio.project,i.trackId);
            auto tag=at<0?ko("삭제됨"):String(at+1).paddedLeft('0',2);
            summary=tag+"   "+i.trackName+"   ·   "+summary;
        }
        draw(g,{14,4,w-204,25},i.name,studio_ui::ink,15,true);
        draw(g,{14,28,w-126,21},summary,chosen?studio_ui::ink:editor21::secondary,13);
        draw(g,{w-190,5,176,23},dateText(Time(i.time),"%Y.%m.%d   %H:%M:%S"),editor21::secondary,13,false,Justification::centredRight);
        draw(g,{w-108,28,94,21},File::descriptionOfSizeInBytes(i.bytes),studio_ui::accent,13,false,Justification::centredRight);
    }
public:
    VersionPanel22(Studio& s,const File& dir):studio(s),base(dir),project(s.currentFile),library(dir,project){
        for(auto* b:{&all,&trackOnly,&save,&refresh,&rename,&trash,&recall}){
            addAndMakeVisible(b);editor21::style(*b,b==&all||b==&trackOnly?"nav":"field");
            b->setWantsKeyboardFocus(false);
        }
        addAndMakeVisible(name);addAndMakeVisible(list);editor21::style(name);
        list.setColour(ListBox::backgroundColourId,editor21::inset);list.setRowHeight(54);
        name.setJustification(Justification::centredLeft);name.setInputRestrictions(64);name.setTextToShowWhenEmpty(ko("버전 이름 · 비우면 날짜와 시간 사용"),editor21::secondary);
        name.setComponentID("versionName");list.setComponentID("versionList");
        all.onClick=[this]{switchMode(false);};trackOnly.onClick=[this]{switchMode(true);};
        save.onClick=[this]{saveNow();};refresh.onClick=[this]{reload();};
        rename.onClick=[this]{changeName();};trash.onClick=[this]{confirm(true);};recall.onClick=[this]{confirm(false);};
        recall.setTooltip(ko("원본을 저장하지 않고 현재 편집에 적용 · 실행 취소 가능"));
        rename.setTooltip(ko("상단에 새 이름을 입력한 뒤 선택한 버전의 이름 변경"));
        setSize(744,516);switchMode(false);startTimerHz(4);
    }
    ~VersionPanel22()override{stopTimer();list.setModel(nullptr);}
    void resized()override{
        int w=getWidth(),h=getHeight();
        all.setBounds(16,14,96,30);trackOnly.setBounds(116,14,82,30);
        refresh.setBounds(w-106,14,90,30);
        name.setBounds(16,88,w-144,32);save.setBounds(w-118,88,102,32);
        list.setBounds(16,134,w-32,h-230);
        rename.setBounds(16,h-83,96,31);trash.setBounds(120,h-83,80,31);
        recall.setBounds(w-112,h-83,96,31);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        g.fillAll(editor21::base);
        draw(g,{218,14,w-338,30},project.getFileName(),editor21::secondary,14);
        draw(g,{18,51,105,30},tracks?ko("저장할 트랙"):ko("저장할 편곡"),studio_ui::accent,14,true);
        draw(g,{125,51,w-145,30},tracks?scope:studio.project.title,studio_ui::ink,14);
        draw(g,{210,h-83,w-336,31},String(rows.size())+ko("개   ·   ")+File::descriptionOfSizeInBytes(bytes),
             editor21::secondary,13,false,Justification::centredRight);
        draw(g,{18,h-41,w-36,31},status.isNotEmpty()?status:ko("이 기기에만 저장 · 오디오와 샘플은 기존 파일 사용"),
             error?studio_ui::warning:status.isEmpty()?editor21::secondary:studio_ui::accent,13);
    }
    void paintOverChildren(Graphics& g)override{
        if(rows.empty())draw(g,list.getBounds(),ko("이 프로젝트에 저장한 버전이 없습니다."),editor21::secondary,14,false,Justification::centred);
    }
};
Component* Studio::makeVersionPanel(const File& folder){return new VersionPanel22(*this,folder);}
void Studio::openVersions(){
    if(busy()||audio.isRecording()||audio.midiRecording()){
        showStatus(ko("녹음이나 렌더를 마친 뒤 버전을 열 수 있습니다."));return;
    }
    if(currentFile==File()){
        finishAutomation();
        chooser=std::make_unique<FileChooser>(ko("버전을 보관할 프로젝트 저장"),
            File::getSpecialLocation(File::userDocumentsDirectory).getChildFile(legalTitle(project.title)+".hwaddoru"),"*.hwaddoru");
        chooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,
            [safe=Component::SafePointer<Studio>(this),rev=revision()](const FileChooser& fc){
                if(!safe||fc.getResult()==File())return;
                if(safe->busy()||safe->audio.isRecording()||safe->audio.midiRecording()||safe->revision()!=rev){
                    safe->showStatus(ko("프로젝트 상태가 변경됐습니다. 다시 시도하세요."));return;
                }
                safe->saveTo(fc.getResult().withFileExtension("hwaddoru"),[safe]{if(safe)safe->openVersions();});
            });
        return;
    }
    openUtility(ko("편곡 · 트랙 버전"),makeVersionPanel(studioData("Versions")));
    if(settingsWindow)settingsWindow->setResizeLimits(610,370,2000,1600);
}
