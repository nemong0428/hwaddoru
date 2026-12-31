// Main studio chrome and history actions. Included by Studio.cpp in namespace hw.
void Studio::setupWorkspace(){
    auto bind=[this](TextButton& b,const char* type,const char* hint=nullptr){
        b.getProperties().set("hwTool",type);
        b.setWantsKeyboardFocus(false);
        if(hint){b.setTooltip(String::fromUTF8(hint));b.setTitle(b.getButtonText());}
    };
    for(auto* b:{&playlistButton,&inspectorButton,&favoritesButton,&homeButton})addAndMakeVisible(b);
    for(auto* b:{&menu,&toolsButton,&exportButton,&about,&songButton,&patternButton,&linkButton,&followButton,&newPattern,&zoomIn,&zoomOut})
        bind(*b,"text");
    for(auto* b:{&rackButton,&browserButton,&pianoButton,&automationButton,&mixerButton})bind(*b,"nav");
    bind(playlistButton,"playlist","Playlist · F5");
    bind(patternList,"field","패턴 선택");
    bind(inspectorButton,"inspect","트랙 설정 열기 · 닫기 · Shift+F3");
    bind(favoritesButton,"star","즐겨찾기 · Shift+F8");
    bind(save,"save","저장 · Cmd/Ctrl+S");
    bind(undoButton,"undo","실행 취소 · Cmd/Ctrl+Z\n우클릭으로 여러 단계 선택");
    bind(redoButton,"redo","다시 실행 · Cmd/Ctrl+Shift+Z\n우클릭으로 여러 단계 선택");
    bind(homeButton,"home","처음으로 · Home");
    bind(play,"play","재생 · 일시정지 · Space");
    bind(stop,"stop","정지하고 처음으로");
    bind(recordButton,"record","오디오 녹음 시작 · 종료");
    bind(loop,"loop","루프 · L");
    bind(recordOptions,"more");
    bind(searchButton,"search");
    bind(audioButton,"settings","오디오 설정");
    bind(clickButton,"click","메트로놈 · C");
    undoButton.onPopup=[this]{historyMenu(false);};
    redoButton.onPopup=[this]{historyMenu(true);};
    undoButton.setEnabled(false);redoButton.setEnabled(false);
    playlistButton.setToggleState(true,dontSendNotification);
    playlistButton.onClick=[this]{arrangement.grabKeyboardFocus();};
    homeButton.onClick=[this]{audio.seek(patternMode&&clip()?clip()->start:0);};
    inspectorButton.onClick=[this]{toggleTrackInspector();};
    favoritesButton.onClick=[this]{favoriteMenu();};
    add.setVisible(false);meterLabel.setVisible(false);
    meter.setTooltip(String::fromUTF8("현재 박자"));
    add.setWantsKeyboardFocus(false);
    zoomOut.setTooltip(String::fromUTF8("가로 축소"));
    zoomIn.setTooltip(String::fromUTF8("가로 확대"));
    followButton.setTooltip(String::fromUTF8("재생 위치를 따라 연속 스크롤 · F\n재생 중 직접 가로로 이동하면 Follow가 꺼집니다"));
    titleLabel.setColour(Label::textColourId,Colour(0xffccc7db));
    titleLabel.setFont(FontOptions(14));
    titleLabel.setJustificationType(Justification::centred);
    positionLabel.setFont(FontOptions(16,Font::bold));
    positionLabel.setColour(Label::textColourId,accent);
    positionLabel.setColour(Label::backgroundColourId,Colour(0xff252432));
    positionLabel.setJustificationType(Justification::centred);
    for(auto* l:{&tempoLabel,&snapLabel})l->setColour(Label::textColourId,Colour(0xffc9c5da));
    for(ComboBox* c:std::initializer_list<ComboBox*>{&meter,&snapBox,&instrument}){
        c->setColour(ComboBox::backgroundColourId,Colour(0xff3e3b50));
        c->setColour(ComboBox::outlineColourId,Colour(0xff4a465a));
    }
    inspectorView.setVisible(false);
}
void Studio::showTrackInspector(bool show){
    if(!show&&inspectorView.hasKeyboardFocus(true)&&isShowing())arrangement.grabKeyboardFocus();
    inspectorView.setVisible(show);workspace.inspector=show;
    inspectorButton.setToggleState(show,dontSendNotification);
    if(show)inspectorView.setViewPosition(0,0);
    resized();repaint();
}
void Studio::resetWorkspace(){
    simple25=workspace.simple25=false;
    workspace.windows.clear();workspace.screens.clear();
    arrangement.setRowHeight(Arrangement::defaultRowHeight,arrangement.firstTrack);
    showTrackInspector(false);
    auto centre=[](DocumentWindow* w,int width,int height){
        if(!w||w->isFullScreen())return;
        auto* d=Desktop::getInstance().getDisplays().getPrimaryDisplay();
        if(!d)return;
        auto area=d->userBounds.getLargestIntegerWithin().withTrimmedTop(32).reduced(8);
        w->setBoundsConstrained(area.withSizeKeepingCentre(jmin(width,area.getWidth()),jmin(height,area.getHeight())));
    };
    centre(findParentComponentOfClass<DocumentWindow>(),1320,870);
    centre(editorWindow.get(),1100,720);centre(mixerWindow.get(),1100,720);
    centre(browserWindow.get(),830,620);centre(rackWindow.get(),1000,580);
    centre(helpWindow.get(),940,660);
    for(auto& w:settingsWindow)
        if(!dynamic_cast<AudioProcessorEditor*>(w->getContentComponent()))centre(w.get(),w->getWidth(),w->getHeight());
    showStatus(String::fromUTF8("창 배치 초기화됨"));
}
void Studio::historyMenu(bool forward){
    auto& from=forward?future:history;
    if(from.empty()||busy()||audio.isRecording()||audio.midiRecording())return;
    PopupMenu m;
    m.addSectionHeader(forward?tr("Redo"):tr("Undo"));
    for(int i=1;i<=(int)from.size();++i){
        const auto& e=from[from.size()-i];
        String context=e.data.title;
        if(isPositiveAndBelow(e.track,(int)e.data.tracks.size())){
            auto& t=e.data.tracks[(size_t)e.track];
            context=t.name;
            if(isPositiveAndBelow(e.clip,(int)t.clips.size()))context+="   ·   "+t.clips[(size_t)e.clip].name;
        }
        m.addItem(i,String(i)+String::fromUTF8("단계     ")+context.substring(0,44));
    }
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(forward?&redoButton:&undoButton),
        [safe=Component::SafePointer<Studio>(this),rev=revision(),forward](int n){
            if(safe&&n>0&&safe->revision()==rev)safe->moveHistory(forward,n);
        });
}
void Studio::moveHistory(bool forward,int count){
    if(busy()||count<1||finishAutomation(true))return;
    // The loop keeps running, and only its last pass is taken back.
    if(audio.midiRecording()&&count==1&&canStepLoopTake11(forward)){stepLoopTake11(forward);return;}
    if(audio.midiRecording())toggleMidiTake();
    if(audio.isRecording()){showStatus(String::fromUTF8("녹음을 마친 뒤 편집 기록을 이동할 수 있습니다."));return;}
    pollEdits25();
    if(count>(int)(forward?future:history).size())return;
    // Only rows with unapplied edits need state. Ordinary MIDI undo must not
    // fetch every synth and FX, nor cause unchanged instances to reload.
    withStates27(-3,forward?tr("Redo"):tr("Undo"),[this,forward,count]{historyReady27(forward,count);});
}
void Studio::historyReady27(bool forward,int count){
    auto& from=forward?future:history;
    auto& to=forward?history:future;
    if(count<1||count>(int)from.size())return;
    to.push_back(currentEdit(to));
    // Move intermediate snapshots, then rebuild processors only once.
    for(int n=1;n<count;++n){to.push_back(std::move(from.back()));from.pop_back();}
    trimHistory(to);
    auto state=std::move(from.back());from.pop_back();
    if(state.track!=selectedTrack||state.clip!=selectedClip||state.audio!=selectedAudio)
        piano.clearSelection();
    selectedTrack=state.track;selectedClip=state.clip;selectedAudio=state.audio;
    state.materialize();
    // Undo edits the music. Rows stay unfolded and the chosen key stays chosen.
    state.data.gridDivision=project.gridDivision;state.data.gridBars=project.gridBars;
    for(auto& t:state.data.tracks)
        for(const auto& now:project.tracks)if(now.id==t.id){
            if(now.instrument==t.instrument){t.grid.expanded=now.grid.expanded;t.grid.pitch=now.grid.pitch;}
            break;
        }
    // Replace the message of the edit being undone, but let loading errors show.
    showStatus((forward?tr("Redo"):tr("Undo"))+(count>1?"   "+String(count)+String::fromUTF8("단계"):String()));
    // A file or plug-in that was missing before is no reason for a message box on undo.
    if(const auto trouble=applyProject(std::move(state.data),true,true);trouble.isNotEmpty())showStatus(trouble);
    dirty=true;
}
void Studio::undo(){moveHistory(false,1);}
void Studio::redo(){moveHistory(true,1);}

LayoutPreset23 Studio::snapshotWorkspace23(String name){
    auto snapshot=workspace;
    snapshot.height=arrangement.rowHeight;
    auto remember=[&](DocumentWindow* w,String key){
        if(w)snapshot.remember(*w,key);
    };
    remember(findParentComponentOfClass<DocumentWindow>(),"main");
    if(editorWindow)remember(editorWindow.get(),editorWindow->getName()=="Audio Editor"?"audioEditor":"pianoRoll");
    remember(mixerWindow.get(),"mixer");remember(browserWindow.get(),"browser");
    remember(rackWindow.get(),"rack");remember(helpWindow.get(),"help");
    LayoutPreset23 data;
    data.name=displayText(name.trim());
    data.height=snapshot.height;data.inspector=snapshot.inspector;data.toolbar=snapshot.toolbar;
    for(auto key:{"main","mixer","audioEditor","pianoRoll","browser","rack","help"}){
        if(snapshot.windows.contains(key))data.windows[key]=snapshot.windows[key];
        if(snapshot.screens.contains(key))data.screens[key]=snapshot.screens[key];
    }
    return data;
}
bool Studio::applyToolbar23(const Toolbar23& next){
    auto staged=workspace;staged.toolbar=next;staged.height=arrangement.rowHeight;
    if(staged.file!=File()&&!staged.save())return false;
    workspace.toolbar=next;resized();repaint();return true;
}
bool Studio::applyWorkspace23(const LayoutPreset23& data){
    auto staged=workspace;
    staged.simple25=false;
    staged.toolbar=data.toolbar;staged.height=data.height;staged.inspector=data.inspector;
    for(auto& [key,r]:data.windows){
        staged.windows[key]=r;
        auto src=data.screens.find(key);
        if(src!=data.screens.end())staged.screens[key]=src->second;
        else staged.screens.erase(key);
    }
    if(staged.file!=File()&&!staged.save())return false;
    simple25=false;workspace=std::move(staged);
    arrangement.setRowHeight(workspace.height,arrangement.firstTrack);
    showTrackInspector(workspace.inspector);
    auto restore=[&](DocumentWindow* w,String key){
        if(w&&!w->isFullScreen()&&!w->isMinimised()&&data.windows.contains(key))workspace.restore(*w,key);
    };
    restore(findParentComponentOfClass<DocumentWindow>(),"main");
    if(editorWindow)restore(editorWindow.get(),editorWindow->getName()=="Audio Editor"?"audioEditor":"pianoRoll");
    restore(mixerWindow.get(),"mixer");restore(browserWindow.get(),"browser");
    restore(rackWindow.get(),"rack");restore(helpWindow.get(),"help");
    return true;
}
namespace workspace23 {
using namespace juce;
static String ko(const char* s){return String::fromUTF8(s);}
class Panel final:public Component {
    Studio& studio;
    LayoutShelf23 shelf;
    TextEditor name;
    ComboBox presets;
    TextButton saveLayout,applyLayout,renameLayout,deleteLayout,standard;
    std::array<ToggleButton,Toolbar23::count> shown;
    std::array<TextButton,Toolbar23::count> earlier,later;
    bool failed=false,confirm=false;
    String status;
    void message(String text,bool error=false){
        status=text;failed=error;repaint();
    }
    void unarm(){confirm=false;deleteLayout.setButtonText(ko("삭제"));}
    int chosen()const{return presets.getSelectedId()-1;}
    void select(){
        unarm();
        const auto i=chosen();
        bool selected=isPositiveAndBelow(i,(int)shelf.items.size());
        name.setText(selected?shelf.items[(size_t)i].name:String(),false);
        applyLayout.setEnabled(selected);renameLayout.setEnabled(selected);deleteLayout.setEnabled(selected);
        if(selected)message(ko("저장한 배치 · 창 ")+String((int)shelf.items[(size_t)i].windows.size())+ko("개 · 트랙 높이 ")+String(shelf.items[(size_t)i].height));
        else message({});
    }
    void fill(int index){
        presets.clear(dontSendNotification);
        for(int k=0;k<(int)shelf.items.size();++k)presets.addItem(shelf.items[(size_t)k].name,k+1);
        presets.setSelectedId(index+1,dontSendNotification);select();
    }
    void sync(){
        auto& t=studio.workspace.toolbar;
        for(int i=0;i<Toolbar23::count;++i){
            const auto id=t.order[i];
            shown[i].setButtonText(Toolbar23::name(id));
            shown[i].setToggleState(t.visible[id],dontSendNotification);
        }
        repaint();
    }
    void update(Toolbar23 next){
        unarm();
        if(studio.applyToolbar23(next))message(ko("툴바 변경됨"));
        else message(ko("툴바를 저장하지 못했습니다."),true);
        sync();
    }
    void commit(LayoutShelf23::Entries next,int selectAt,const char* text){
        if(shelf.commit(std::move(next))){fill(selectAt);message(ko(text));}
        else message(ko("배치를 저장하지 못했습니다. 폴더 권한을 확인하세요."),true);
    }
    void write(bool rename){
        unarm();
        const auto label=displayText(name.getText().trim());
        const int i=chosen();
        if(label.isEmpty()){message(ko("배치 이름을 입력하세요."),true);name.grabKeyboardFocus();return;}
        const auto index=LayoutShelf23::index(shelf.items,label);
        if(index>=0&&(!rename||index!=i)){message(ko("이미 쓰는 이름입니다. 다른 이름을 입력하세요."),true);return;}
        auto next=shelf.items;
        if(rename){
            if(!isPositiveAndBelow(i,(int)next.size()))return;
            next[(size_t)i].name=label;commit(std::move(next),i,"배치 이름 변경됨");
        }else{
            if(next.size()>=24){message(ko("저장한 배치가 24개입니다. 사용하지 않는 배치를 먼저 삭제하세요."),true);return;}
            next.push_back(studio.snapshotWorkspace23(label));
            commit(std::move(next),(int)shelf.items.size(),"현재 배치 저장됨");
        }
    }
    void remove(){
        auto i=chosen();if(!isPositiveAndBelow(i,(int)shelf.items.size()))return;
        if(!confirm){
            confirm=true;deleteLayout.setButtonText(ko("삭제 확인"));
            message(ko("‘")+shelf.items[i].name+ko("’ 배치를 삭제하려면 한 번 더 누르세요."),true);
            return;
        }
        unarm();auto next=shelf.items;next.erase(next.begin()+i);
        int at=jmin(i,(int)next.size()-1);commit(std::move(next),at,"저장한 배치 삭제됨");
    }
public:
    Panel(Studio& s,const File& storage):studio(s){
        setOpaque(true);setWantsKeyboardFocus(true);
        auto setup=[&](TextButton& b,const char* title,String id){
            b.setButtonText(ko(title));editor21::style(b,"field");
            b.setComponentID(id);addAndMakeVisible(b);
        };
        for(int i=0;i<Toolbar23::count;++i){
            auto key=String(i);
            addAndMakeVisible(shown[i]);shown[i].setComponentID("wsVisible"+key);
            shown[i].onClick=[this,i]{
                auto next=studio.workspace.toolbar;next.visible[next.order[i]]=shown[i].getToggleState();update(next);
            };
            setup(earlier[i],"앞으로","wsEarlier"+key);earlier[i].setEnabled(i>0);
            setup(later[i],"뒤로","wsLater"+key);later[i].setEnabled(i+1<Toolbar23::count);
            earlier[i].onClick=[this,i]{if(i>0){auto t=studio.workspace.toolbar;std::swap(t.order[i-1],t.order[i]);update(t);}};
            later[i].onClick=[this,i]{if(i+1<Toolbar23::count){auto t=studio.workspace.toolbar;std::swap(t.order[i+1],t.order[i]);update(t);}};
        }
        setup(standard,"기본 툴바","wsDefault");
        setup(saveLayout,"현재 배치 저장","wsSave");
        saveLayout.setTooltip(ko("창 크기와 위치, 트랙 높이, 트랙 설정 표시, 툴바 저장"));
        setup(applyLayout,"적용","wsApply");setup(renameLayout,"이름 변경","wsRename");setup(deleteLayout,"삭제","wsDelete");
        applyLayout.setColour(TextButton::buttonColourId,studio_ui::accent);
        applyLayout.setColour(TextButton::textColourOffId,studio_ui::bg);
        editor21::style(presets);presets.setTextWhenNothingSelected(ko("저장한 배치 선택"));
        presets.setScrollWheelEnabled(false);presets.setComponentID("wsChoice");presets.setTitle(ko("창 배치"));addAndMakeVisible(presets);
        addAndMakeVisible(name);editor21::style(name);name.setComponentID("wsName");name.setTitle(ko("배치 이름"));
        name.setTextToShowWhenEmpty(ko("새 배치 이름"),editor21::secondary);name.setFont(FontOptions(15.f));
        name.setInputRestrictions(40);name.setJustification(Justification::centredLeft);
        name.onTextChange=[this]{unarm();};name.onEscapeKey=[this]{select();};
        name.onReturnKey=[this]{write(false);};
        standard.onClick=[this]{update({});};
        presets.onChange=[this]{select();};
        saveLayout.onClick=[this]{write(false);};renameLayout.onClick=[this]{write(true);};
        deleteLayout.onClick=[this]{remove();};
        applyLayout.onClick=[this]{
            unarm();auto i=chosen();if(!isPositiveAndBelow(i,(int)shelf.items.size()))return;
            if(studio.applyWorkspace23(shelf.items[(size_t)i])){sync();message(ko("창 배치 적용됨"));}
            else message(ko("창 배치를 적용하지 못했습니다."),true);
        };
        const bool loaded=shelf.load(storage);
        fill(shelf.items.empty()?-1:0);
        if(!loaded){saveLayout.setEnabled(false);message(ko("배치 파일을 읽을 수 없어 기존 설정을 보존했습니다."),true);}
        sync();setSize(712,526);
    }
    int step()const{return jmin(55,(getHeight()-257)/Toolbar23::count);}
    void resized()override{
        const int w=getWidth(),h=getHeight();
        standard.setBounds(w-138,11,118,30);
        const int row=step();
        for(int i=0;i<Toolbar23::count;++i){
            int y=52+i*row+(row-28)/2;
            shown[i].setBounds(58,y,w-302,28);
            earlier[i].setBounds(w-207,y,90,28);later[i].setBounds(w-109,y,88,28);
        }
        presets.setBounds(20,h-142,w-335,34);applyLayout.setBounds(w-307,h-142,81,34);
        renameLayout.setBounds(w-218,h-142,98,34);deleteLayout.setBounds(w-112,h-142,92,34);
        name.setBounds(20,h-98,w-196,34);saveLayout.setBounds(w-166,h-98,146,34);
    }
    void paint(Graphics& g)override{
        using namespace studio_ui;
        g.fillAll(editor21::base);auto w=getWidth(),h=getHeight();
        auto label=[&](String t,int x,int y,int width,Colour c,int size=14){
            g.setFont(FontOptions((float)size));g.setColour(c);g.drawText(t,x,y,width,24,Justification::centredLeft,true);
        };
        label(ko("툴바"),21,14,76,accent,17);
        const int row=step();
        for(int i=0;i<Toolbar23::count;++i){
            int y=52+i*row;
            if(!(i%2)){g.setColour(editor21::surface);g.fillRect(16,y,w-32,row);}
            label(String(i+1).paddedLeft('0',2),25,y+(row-24)/2,35,editor21::secondary);
        }
        g.setColour(editor21::divider);g.drawHorizontalLine(h-194,18.f,(float)w-18);
        label(ko("창 배치"),21,h-180,85,accent,17);
        label(status,20,h-48,w-40,failed?warning:accent,13);
    }
};
}
void Studio::openWorkspace23(){
    if(busy())return;
    openUtility(String::fromUTF8("툴바 · 창 배치"),new workspace23::Panel(*this,studioData("layouts-v1.json")));
    settingsWindow->setResizeLimits(598,468,1500,1100);
}
