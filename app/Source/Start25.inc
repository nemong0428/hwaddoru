// Included by SessionFiles.cpp inside namespace hw.
namespace project25 {
namespace {
using namespace studio_ui;
struct Preview {
    File file;
    String title,detail;
    struct Block {float left,width;int row;Colour colour;};
    std::vector<Block> blocks;
    int rows=0;
    bool ready=false;
    void read(){
        if(!file.existsAsFile()){detail=msg("경로 확인 필요");return;}
        Project p;
        if(readProject(file,p).failed()){detail=msg("프로젝트를 읽을 수 없음");return;}
        ready=true;
        title=displayText(p.title);
        detail=String(p.tracks.size())+msg(" 트랙   ·   ")+String(p.tempoAt(0),1)+" BPM   ·   "+
               dateText(file.getLastModificationTime(),"%Y.%m.%d  %H:%M")+"   ·   "+size(file.getSize());
        const double beats=jmax(1.,p.endBeat());
        // The miniature mirrors the actual part boundaries and track colours.
        // Limit reads per track to keep metadata for a full history inexpensive.
        for(const auto& t:p.tracks){
            if(rows>=9)break;
            if(t.clips.empty()&&t.audioClips.empty())continue;
            int count=0;
            auto add=[&](double start,double len,bool muted){
                blocks.push_back({(float)(start/beats),(float)(len/beats),rows,
                    t.colour.withAlpha(t.mute||muted?.36f:.94f)});
                ++count;
            };
            for(const auto& c:t.clips){if(count>=64)break;add(c.start,c.length,c.muted);}
            for(const auto& c:t.audioClips){if(count>=64)break;add(c.start,p.audioLength(c),c.muted);}
            ++rows;
        }
    }
    void paint(Graphics& g,Rectangle<int> rect)const{
        g.setColour(editor21::inset);g.fillRoundedRectangle(rect.toFloat(),4);
        for(int k=1;k<8;++k){
            g.setColour(editor21::divider.withAlpha(k%2?.35f:.65f));
            g.drawVerticalLine(rect.getX()+k*rect.getWidth()/8,(float)rect.getY(),(float)rect.getBottom());
        }
        if(!rows){
            g.setColour(muted);g.setFont(galmuri(13));
            g.drawText(ready?msg("빈 편곡"):msg("—"),rect,Justification::centred);
            return;
        }
        rect.reduce(4,4);
        const int step=jmin(9,rect.getHeight()/rows);
        for(const auto& b:blocks){
            const int x=roundToInt(rect.getWidth()*b.left);
            const int w=jmin(rect.getWidth()-x,jmax(2,roundToInt(rect.getWidth()*b.width)-1));
            if(w<=0||x<0)continue;
            g.setColour(b.colour);g.fillRect(rect.getX()+x,rect.getY()+step*b.row,w,step-1);
        }
    }
};
StringArray projectPaths(const File& db){
    StringArray paths;
    if(db.existsAsFile()&&!linked(db)&&db.getSize()<1024*1024)db.readLines(paths);
    for(int i=paths.size();--i>=0;)if(!File::isAbsolutePath(paths[i])||!paths[i].endsWithIgnoreCase(".hwaddoru"))paths.remove(i);
    paths.removeDuplicates(false);
    return paths;
}
class Start final:public Component,private ListBoxModel,private Timer,private ChangeListener {
    File data,pins,skip;
    StringArray favorites;
    std::function<void(int,File)> launch;
    TextButton blank{msg("빈 프로젝트")},starter{msg("기본 트랙으로 시작")},browse{msg("파일 열기…")},open{msg("선택한 프로젝트 열기")},
               favorite{msg("즐겨찾기 추가")},filter{msg("즐겨찾기만")},folder{msg("폴더 검색…")};
    TextButton renew,library{msg("소리 라이브러리")},plugins{msg("추천 설정")},learn{msg("작곡 입문 가이드")};
    bool history=false;
    ToggleButton show{msg("실행할 때 표시")};
    editor21::SearchField search;
    ListBox list;
    String status;
    std::vector<Preview> items;
    std::vector<int> visible;
    std::unique_ptr<FileChooser> chooser;
    struct Inbox {
        CriticalSection lock;
        std::vector<Preview> entries;
        std::atomic<bool> cancel{false},done{false};
        bool limited=false;
    };
    std::shared_ptr<Inbox> inbox;

    void scan(const File& dir={}){
        if(inbox)inbox->cancel=true;
        inbox=std::make_shared<Inbox>();
        auto paths=projectPaths(data.getChildFile("recent-projects.txt"));
        paths.addArray(favorites);paths.removeDuplicates(false);
        history=!paths.isEmpty()||dir!=File();
        resized();
        workers().addJob([box=inbox,paths,dir]()mutable{
            for(const auto& path:paths){if(box->cancel)return;Preview p;p.file=File(path);p.read();
                ScopedLock guard(box->lock);box->entries.push_back(std::move(p));}
            if(dir!=File()){
                int n=0;
                for(const auto& entry:RangedDirectoryIterator(dir,true,"*.hwaddoru",File::findFiles|File::ignoreHiddenFiles,File::FollowSymlinks::no)){
                    if(box->cancel)return;
                    const auto f=entry.getFile();
                    if(linked(f)||paths.contains(f.getFullPathName()))continue;
                    if(++n>256){box->limited=true;break;}
                    Preview p;p.file=f;p.read();
                    ScopedLock guard(box->lock);box->entries.push_back(std::move(p));
                }
            }
            box->done=true;
        });
        visible.clear();items.clear();status=msg("프로젝트 확인 중…");rebuild();startTimer(80);
    }
    void timerCallback()override{
        const bool done=inbox->done;
        std::vector<Preview> added;
        {ScopedLock guard(inbox->lock);added.swap(inbox->entries);}
        if(done){status=inbox->limited?msg("폴더에서 처음 256개 표시"):String();stopTimer();}
        if(added.empty()&&!done)return;
        for(auto& p:added)items.push_back(std::move(p));
        rebuild();
    }
    void changeListenerCallback(ChangeBroadcaster*)override{
        const auto state=update::service().state();
        renew.setVisible(state.newer());
        if(state.newer())renew.setButtonText(state.release->version+msg("로 업데이트"));
        repaint();
    }
    int getNumRows()override{return (int)visible.size();}
    const Preview* entry(int row)const{return isPositiveAndBelow(row,(int)visible.size())?&items[(size_t)visible[(size_t)row]]:nullptr;}
    const Preview* selected()const{return entry(list.getSelectedRow());}
    bool pinned(const Preview& p)const{return favorites.contains(p.file.getFullPathName());}
    void rebuild(){
        const auto* prev=selected();
        const auto last=prev?prev->file:File();
        visible.clear();int select=0;
        auto terms=StringArray::fromTokens(search.getText().trim()," \t","");
        for(int i=0;i<(int)items.size();++i){
            auto& p=items[(size_t)i];
            if(filter.getToggleState()&&!pinned(p))continue;
            auto names=displayText(p.file.getFullPathName())+" "+p.title;
            if(std::any_of(terms.begin(),terms.end(),[&](const auto& term){return !names.containsIgnoreCase(term);}))continue;
            if(p.file==last)select=(int)visible.size();
            visible.push_back(i);
        }
        list.updateContent();
        if(visible.empty())list.deselectAllRows();else list.selectRow(select,true);
        selectedRowsChanged(select);list.repaint();repaint();
    }
    void selectedRowsChanged(int)override{
        auto* p=selected();
        open.setEnabled(p&&p->ready);
        favorite.setEnabled(p!=nullptr);
        favorite.setButtonText(p&&pinned(*p)?msg("즐겨찾기 해제"):msg("즐겨찾기 추가"));
    }
    void choose(){if(auto* p=selected();p&&p->ready)launch(4,p->file);}
    void returnKeyPressed(int)override{choose();}
    void listBoxItemDoubleClicked(int row,const MouseEvent&)override{if(auto* p=entry(row);p&&p->ready)launch(4,p->file);}
    String getTooltipForRow(int row)override{if(auto* p=entry(row))return p->file.getFullPathName();return {};}
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool chosen)override{
        const auto* p=entry(row);if(!p)return;
        g.fillAll(chosen?selection:row%2?editor21::base:editor21::surface);
        p->paint(g,{10,9,116,h-18});
        g.setColour(p->ready?ink:warning);g.setFont(galmuri(16,true));
        g.drawText(displayText(p->file.getFileNameWithoutExtension()),142,7,w-247,22,Justification::centredLeft);
        if(pinned(*p)){g.setColour(accent);g.setFont(galmuri(13));g.drawText(msg("즐겨찾기"),w-100,7,87,22,Justification::centredRight);}
        g.setColour(editor21::secondary);g.setFont(galmuri(13));
        g.drawText(p->detail,142,32,w-155,20,Justification::centredLeft);
        const auto parent=p->file.getParentDirectory();
        const auto location=parent.getParentDirectory().getFileName()+"  /  "+parent.getFileName();
        g.drawText(displayText(location),142,54,w-155,19,Justification::centredLeft);
    }
public:
    Start(File root,std::function<void(int,File)> cb):data(root),pins(root.getChildFile("favorite-projects25.txt")),
        skip(root.getChildFile("skip-start25.flag")),favorites(projectPaths(pins)),launch(std::move(cb)){
        for(auto* b:{&blank,&starter,&browse,&favorite,&open,&filter,&folder,&library,&plugins,&learn}){addAndMakeVisible(b);editor21::style(*b);}
        addAndMakeVisible(show);addAndMakeVisible(search);addAndMakeVisible(list);
        list.setModel(this);list.setRowHeight(82);list.setColour(ListBox::backgroundColourId,Colours::transparentBlack);
        list.setComponentID("projectList25");search.setComponentID("projectSearch25");
        filter.setComponentID("onlyPinned25");favorite.setComponentID("pin25");open.setComponentID("open25");
        search.setJustification(Justification::centredLeft);
        search.setTextToShowWhenEmpty(msg("파일명, 프로젝트 제목, 폴더 검색"),editor21::secondary);
        search.onTextChange=[this]{rebuild();};search.onReturnKey=[this]{choose();};
        search.onEscapeKey=[this]{search.clear();};
        filter.setClickingTogglesState(true);filter.onClick=[this]{rebuild();};
        blank.onClick=[this]{launch(1,{});};starter.onClick=[this]{launch(2,{});};
        browse.onClick=[this]{launch(3,{});};open.onClick=[this]{choose();};
        favorite.onClick=[this]{
            auto* p=selected();if(!p)return;
            auto next=favorites;auto path=p->file.getFullPathName();
            if(pinned(*p))next.removeString(path);else next.add(path);
            TemporaryFile tmp(pins);
            if(next.size()>256||linked(pins)||path.containsAnyOf("\r\n")||
               !tmp.getFile().replaceWithText(next.joinIntoString("\n"))||!tmp.overwriteTargetFileWithTemporary()){
                status=msg("즐겨찾기 저장 실패 · 최대 256개");repaint();return;
            }
            favorites=std::move(next);rebuild();
        };
        show.setToggleState(!skip.exists(),dontSendNotification);
        show.onClick=[this]{
            if(linked(skip)||!(show.getToggleState()?skip.deleteFile():skip.replaceWithText("1"))){
                status=msg("시작 설정 저장 실패");show.setToggleState(!skip.exists(),dontSendNotification);repaint();
            }
        };
        folder.onClick=[this]{
            chooser=std::make_unique<FileChooser>(msg("프로젝트를 찾을 폴더 선택"));
            chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,
                [safe=SafePointer<Start>(this)](const FileChooser& fc){if(safe&&fc.getResult().isDirectory())safe->scan(fc.getResult());});
        };
        editor21::style(open,"field");
        starter.getProperties().remove("hwTool");
        starter.setColour(TextButton::buttonColourId,accent);
        starter.setColour(TextButton::textColourOffId,editor21::inset);
        starter.setComponentID("startTracks");starter.setExplicitFocusOrder(1);
        blank.setComponentID("startEmpty");browse.setComponentID("startFile");
        library.setComponentID("startLibrary");plugins.setComponentID("startPlugins");learn.setComponentID("startGuide");
        library.onClick=[this]{launch(5,{});};
        plugins.onClick=[this]{launch(6,{});};
        learn.onClick=[this]{launch(7,{});};
        addChildComponent(renew);editor21::style(renew,"field");renew.setComponentID("startUpdate");
        renew.onClick=[this]{launch(5,{});};
        update::service().addChangeListener(this);changeListenerCallback(nullptr);
        setSize(796,510);scan();
    }
    ~Start()override{update::service().removeChangeListener(this);inbox->cancel=true;stopTimer();list.setModel(nullptr);}
    void resized()override{
        const int w=getWidth(),h=getHeight(),cx=w/2;
        for(auto* b:{&favorite,&open,&filter})b->setVisible(history);
        search.setVisible(history);list.setVisible(history);
        show.setBounds(18,h-43,164,30);
        renew.setBounds(w-189,h-43,170,30);
        editor21::style(library,history?"text":"field");
        editor21::style(plugins,history?"text":"field");
        if(!history){
            const int y=(h-54)/2;
            starter.setBounds(cx-245,y-25,210,42);
            blank.setBounds(cx-24,y-25,126,42);browse.setBounds(cx+110,y-25,134,42);
            plugins.setBounds(cx-222,y+55,130,34);library.setBounds(cx-82,y+55,154,34);
            learn.setBounds(cx+82,y+55,140,34);
            folder.setBounds(cx-72,h-43,144,30);
            return;
        }
        starter.setBounds(w-436,14,170,36);blank.setBounds(w-260,14,114,36);browse.setBounds(w-140,14,122,36);
        search.setBounds(18,64,w-276,32);filter.setBounds(w-250,64,112,32);folder.setBounds(w-130,64,112,32);
        list.setBounds(18,126,w-36,h-227);
        favorite.setBounds(w-358,h-94,136,32);open.setBounds(w-214,h-94,196,32);
        library.setBounds(14,h-94,130,32);plugins.setBounds(144,h-94,110,32);
        learn.setBounds(cx-72,h-43,144,30);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight(),cx=w/2;
        g.fillAll(editor21::base);g.setColour(editor21::surface);g.fillRect(0,h-55,w,55);
        static auto logo=ImageCache::getFromMemory(HwaddoruFonts::hwaddorulogo_png,HwaddoruFonts::hwaddorulogo_pngSize);
        g.setImageResamplingQuality(Graphics::lowResamplingQuality);
        if(!history){
            const int y=(h-54)/2;
            g.drawImage(logo,{float(cx-85),float(y-105),48.f,48.f});
            g.setFont(galmuri(20,true));g.setColour(ink);
            g.drawText("HWADDORU",cx-27,y-98,166,32,Justification::centredLeft);
            g.setColour(editor21::divider);g.fillRect(cx-243,y+36,486,1);
            if(status.isNotEmpty()&&!isTimerRunning()){
                g.setColour(warning);g.setFont(galmuri(13));
                g.drawText(status,15,y+99,w-30,29,Justification::centred);
            }
            return;
        }
        g.drawImage(logo,{16.f,12.f,38.f,38.f});
        g.setColour(ink);g.setFont(galmuri(16,true));
        g.drawText("HWADDORU",60,15,128,34,Justification::centredLeft);
        g.setColour(accent);g.setFont(galmuri(14));
        g.drawText(msg("프로젝트   ")+String(getNumRows()),20,96,180,30,Justification::centredLeft);
        g.setColour(editor21::secondary);
        g.drawText(status,210,96,w-230,30,Justification::centredRight);
        if(visible.empty())g.drawText(isTimerRunning()?msg("목록을 불러오는 중…"):msg("일치하는 프로젝트가 없습니다."),
            list.getBounds(),Justification::centred);
    }
};
}
Component* makeStart(const File& data,std::function<void(int,File)> launch){return new Start(data,std::move(launch));}
}
void Studio::openFromOutside(const File& file){
    if(!project25::ready(*this)){showStatus(ko("작업을 마친 뒤 파일을 다시 여세요."));return;}
    confirmDiscard([safe=Component::SafePointer<Studio>(this),file]{
        if(!safe||!project25::ready(*safe))return;
        safe->settingsWindow.close(ko("시작 화면"));
        safe->loadFile(file);
    });
}
bool Studio::openStart25(bool startup){
    if(!project25::ready(*this)||(startup&&(audio.safePlugins||studioData("skip-start25.flag").exists())))return false;
    auto* home=project25::makeStart(studioData("recent-projects.txt").getParentDirectory(),[safe=Component::SafePointer<Studio>(this)](int action,File file){
        if(!safe||!project25::ready(*safe))return;
        auto* expected=safe->settingsWindow.find(ko("시작 화면"));
        MessageManager::callAsync([safe,action,file,window=Component::SafePointer<DocumentWindow>(expected)]{
            if(!safe||!window||!project25::ready(*safe))return;
            if(action<5)safe->settingsWindow.close(window.getComponent());
            if(action==4)safe->confirmDiscard([safe,file]{if(safe&&project25::ready(*safe))safe->loadFile(file);});
            else if(action==3)safe->openProject();
            else if(action==5)safe->openUpdates();
            else if(action==6)safe->openSetup();
            else if(action==7)safe->openHelp();
            else safe->newProject(action==2);
        });
    });
    openUtility(ko("시작 화면"),home);settingsWindow->setResizeLimits(630,370,1800,1400);
    return true;
}
