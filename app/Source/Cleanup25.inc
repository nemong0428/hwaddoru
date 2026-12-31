// Included by SessionFiles.cpp inside namespace hw.
namespace project25 {
namespace {
using namespace studio_ui;
struct Entry {
    File file;
    int64 bytes,modified;
    bool operator==(const Entry&)const=default;
};
Entry stamp(const File& f){return {f,f.getSize(),f.getLastModificationTime().toMilliseconds()};}
bool managed(const File& f){
    const auto stem=f.getFileNameWithoutExtension();
    const auto n=stem.indexOfChar('-');
    return n>=12&&n<=16&&stem.length()>n+1&&stem.substring(0,n).containsOnly("0123456789abcdef")&&audioName(f);
}
bool regular(const File& f){
    std::error_code ec;
    return !linked(f)&&fs::is_regular_file(native(f),ec)&&!ec;
}
struct Protection {
    std::set<String> keep;
    String error;
    void add(const String& path){
        if(path.isNotEmpty())keep.insert(displayText(path.replaceCharacter('\\','/').fromLastOccurrenceOf("/",false,false)).toLowerCase());
    }
    void add(const Project& p){
        for(const auto& t:p.tracks){
            for(const auto& c:t.audioClips)add(c.file);
            if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())add(*path);
            add(t.frozenFile);
            if(t.instrument=="gm")add(t.pluginXml);
        }
    }
};
struct Scan {
    File file,data;
    bool restore=false;
    Protection protect;
    std::vector<Entry> rows;
    int examined=0;
    File archive()const{return folderFor(file).getChildFile("Hwaddoru-Unused");}
    bool block(const File& f){
        protect.error=msg("보호할 파일을 확인할 수 없어 중지했습니다.  ")+f.getFileName();return false;
    }
    bool read(const File& f){
        // A damaged or inaccessible project can still reference a candidate.
        Project p;
        if(!regular(f)||readProject(f,p).failed())return block(f);
        protect.add(p);++examined;return true;
    }
    template<class Visit> bool walk(const File& dir,bool recursive,Visit visit,int depth=0){
        if(linked(dir)||depth>8)return block(dir);
        std::error_code ec;
        fs::directory_iterator it(native(dir),ec),end;
        while(!ec&&it!=end){
            const auto f=fromNative(it->path());
            if(recursive&&linked(f))return block(f);
            if(recursive&&it->is_directory(ec)){
                if(!walk(f,true,visit,depth+1))return false;
            }else if(!ec&&!visit(f))return false;
            if(!ec)it.increment(ec);
        }
        return !ec||block(dir);
    }
    void run(){
        if(protect.error.isNotEmpty())return;
        const auto media=folderFor(file);
        if(file==File()||!file.hasFileExtension("hwaddoru")||!regular(file)||linked(file.getParentDirectory())||
           linked(media)||linked(archive())){block(file);return;}
        if(!media.exists())return;
        if(!media.isDirectory()){block(media);return;}
        const auto folder=restore?archive():media;
        if(!folder.exists())return;
        if(!walk(folder,false,[&](const File& f){
            if(managed(f)&&regular(f))rows.push_back(stamp(f));
            return true;
        })||rows.empty())return;
        if(!restore){
            auto inspect=[&](const File& f){
                const auto name=f.getFileName().toLowerCase();
                return !(name.endsWith(".hwaddoru")||name.contains(".hwaddoru.")||name.endsWith(".hwaddoru~"))||read(f);
            };
            if(!read(file)||!walk(file.getParentDirectory(),false,[&](const File& f){return f==file||inspect(f);}))return;
            for(auto name:{"Snapshots","Versions","Backups"}){
                const auto dir=data.getChildFile(name);
                if(linked(dir)){block(dir);return;}
                if(dir.exists()&&!walk(dir,true,inspect))return;
            }
            for(auto name:{"Snapshots","Backups"}){
                const auto dir=file.getSiblingFile(name);
                if(linked(dir)){block(dir);return;}
                if(dir.exists()&&!walk(dir,true,inspect))return;
            }
            // A saved kit or track preset keeps using the files of the project it came from.
            const auto presets=data.getChildFile("Presets");
            if(linked(presets)){block(presets);return;}
            if(presets.exists()&&!walk(presets,true,[&](const File& f){
                return !f.hasFileExtension("hwtrack")||read(f);
            }))return;
            const auto recovery=data.getChildFile("recovery.hwaddoru");
            if((recovery.exists()||linked(recovery))&&!read(recovery))return;
            // A recently opened project in a different folder may refer to the same media.
            for(auto db:{"recent-projects.txt","favorite-projects25.txt"})
                for(const auto& path:projectPaths(data.getChildFile(db))){
                    const File f(path);
                    if(f.getParentDirectory()!=file.getParentDirectory()&&f.exists()&&!read(f))return;
                }
            std::erase_if(rows,[&](const Entry& row){
                return protect.keep.count(displayText(row.file.getFileName()).toLowerCase())!=0;
            });
        }
        std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return a.file.getFileName()<b.file.getFileName();});
    }
    Result move(const Entry& item)const{
        const auto media=folderFor(file);
        const auto from=restore?archive():media;
        const auto to=restore?media:archive();
        const auto f=item.file;
        if(protect.error.isNotEmpty()||std::find(rows.begin(),rows.end(),item)==rows.end()||
           f.getParentDirectory()!=from||!managed(f)||!regular(f)||!(stamp(f)==item)||
           linked(file.getParentDirectory())||linked(media)||linked(archive())||
           (!restore&&protect.keep.count(displayText(f.getFileName()).toLowerCase())))
            return Result::fail(msg("목록이 바뀌었습니다. 다시 확인하세요."));
        const auto dest=to.getChildFile(f.getFileName());
        if(to.createDirectory().failed()||linked(to)||!moveNew(f,dest))
            return Result::fail(msg("같은 이름이 있거나 이동할 수 없습니다.  ")+f.getFileName());
        return Result::ok();
    }
};
class Cleanup final:public Component,private ListBoxModel,private Timer {
    std::function<Protection()> live;
    File file,data;
    TextButton unused{msg("미사용")},archived{msg("보관함")},refresh{msg("다시 확인")},action{msg("보관함으로 이동…")};
    ListBox list;
    bool restore=false;
    String notice;
    std::vector<Entry> pending;
    std::future<Scan> job;
    Scan scan;
    int getNumRows()override{return (int)scan.rows.size();}
    void start(bool archive,std::vector<Entry> chosen={}){
        if(job.valid())return;
        restore=archive;pending=std::move(chosen);
        unused.setToggleState(!restore,dontSendNotification);archived.setToggleState(restore,dontSendNotification);
        action.setButtonText(restore?msg("선택한 파일 복원…"):msg("보관함으로 이동…"));
        notice=pending.empty()?msg("파일 확인 중…"):msg("선택한 파일을 다시 확인하는 중…");
        auto input=Scan{file,data,restore,live()};
        scan.rows.clear();list.deselectAllRows();list.updateContent();
        for(auto* b:{&unused,&archived,&action,&refresh})b->setEnabled(false);
        repaint();
        job=submit([input=std::move(input)]()mutable{
            try{input.run();}catch(...){input.protect.error=msg("파일을 확인하지 못했습니다. 위치와 권한을 확인하세요.");}
            return std::move(input);
        });
        startTimer(70);
    }
    void timerCallback()override{
        if(job.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        stopTimer();scan=job.get();
        notice=scan.protect.error;
        if(notice.isNotEmpty())scan.rows.clear();
        else if(!pending.empty()){
            auto now=live();
            scan.protect.keep.insert(now.keep.begin(),now.keep.end());
            notice=now.error;
            int count=0;
            if(notice.isEmpty())for(const auto& item:pending){
                const auto result=scan.move(item);
                if(result.failed()){notice=result.getErrorMessage();break;}
                ++count;
            }
            if(count>0)notice=String(count)+(restore?msg("개 복원됨   "):msg("개 보관됨   "))+notice;
            std::erase_if(scan.rows,[](const auto& e){return !e.file.existsAsFile();});
        }else notice=restore?msg("원래 위치에 같은 이름이 있으면 복원하지 않습니다."):
            msg("프로젝트와 복구 기록 ")+String(scan.examined)+msg("개 확인 · 다른 작업에서도 쓰는지 확인하세요.");
        pending.clear();
        for(auto* b:{&unused,&archived,&refresh})b->setEnabled(true);
        list.updateContent();list.repaint();repaint();
    }
    void selectedRowsChanged(int)override{action.setEnabled(list.getNumSelectedRows()>0&&!job.valid());repaint();}
    std::vector<Entry> selection25()const{
        std::vector<Entry> entries;
        for(int i=0;i<list.getNumSelectedRows();++i)if(auto row=list.getSelectedRow(i);isPositiveAndBelow(row,(int)scan.rows.size()))
            entries.push_back(scan.rows[(size_t)row]);
        return entries;
    }
    void confirm(){
        auto entries=selection25();if(entries.empty()||job.valid())return;
        StringArray names;
        for(const auto& e:entries)if(names.size()<5)names.add(e.file.getFileName());
        if(entries.size()>5)names.add(msg("외 ")+String(entries.size()-5)+msg("개"));
        const auto text=restore?msg("원래 미디어 폴더로 복원합니다."):
            msg("이 프로젝트의 .media 폴더 안에 따로 보관합니다. 다른 프로젝트나 플러그인이 이 파일을 사용 중이면 연결이 끊길 수 있습니다. 보관함에서 되돌릴 수 있습니다.");
        AlertWindow::showAsync(MessageBoxOptions().withTitle(restore?msg("오디오 복원"):msg("미사용 오디오 보관"))
            .withMessage(text+"\n\n"+names.joinIntoString("\n")).withButton(restore?msg("복원"):msg("이동")).withButton(msg("취소")),
            [safe=SafePointer<Cleanup>(this),mode=restore,entries=std::move(entries)](int r)mutable{
                if(safe&&r==1&&safe->restore==mode)safe->start(mode,std::move(entries));
            });
    }
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool chosen)override{
        if(!isPositiveAndBelow(row,getNumRows()))return;
        const auto& e=scan.rows[(size_t)row];
        g.fillAll(chosen?selection:row%2?editor21::base:editor21::surface);
        g.setColour(ink);g.setFont(FontOptions(14));
        g.drawText(e.file.getFileName(),12,0,w-285,h,Justification::centredLeft,true);
        g.setColour(editor21::secondary);
        g.drawText(dateText(Time(e.modified),"%Y.%m.%d  %H:%M"),w-271,0,155,h,Justification::centredLeft);
        g.drawText(size(e.bytes),w-108,0,96,h,Justification::centredRight);
    }
public:
    Cleanup(File f,File d,std::function<Protection()> p):live(std::move(p)),file(f),data(d){
        for(auto* b:{&unused,&archived,&refresh,&action}){editor21::style(*b);addAndMakeVisible(b);}
        addAndMakeVisible(list);list.setComponentID("cleanupRows25");
        list.setModel(this);list.setRowHeight(34);list.setMultipleSelectionEnabled(true);
        list.setColour(ListBox::backgroundColourId,Colours::transparentBlack);
        unused.onClick=[this]{start(false);};archived.onClick=[this]{start(true);};
        refresh.onClick=[this]{start(restore);};action.onClick=[this]{confirm();};
        setSize(772,456);start(false);
    }
    ~Cleanup()override{stopTimer();list.setModel(nullptr);}
    void resized()override{
        const auto w=getWidth(),h=getHeight();
        unused.setBounds(18,16,94,32);archived.setBounds(116,16,94,32);refresh.setBounds(w-128,16,110,32);
        list.setBounds(18,93,w-36,h-182);action.setBounds(w-198,h-52,180,34);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        g.fillAll(editor21::base);g.setFont(FontOptions(14));g.setColour(ink);
        g.drawText(folderFor(file).getFileName(),226,16,w-370,32,Justification::centredLeft);
        g.setColour(editor21::secondary);
        g.drawText(notice,20,54,w-40,30,Justification::centredLeft);
        if(scan.rows.empty()&&!job.valid()&&scan.protect.error.isEmpty())g.drawText(restore?msg("보관함이 비어 있습니다."):msg("정리할 오디오가 없습니다."),list.getBounds(),Justification::centred);
        g.drawText(msg("보관하면 파일 위치만 바뀝니다. 디스크 사용량은 그대로입니다."),20,h-85,w-40,26,Justification::centredLeft);
        int64 bytes=0;for(const auto& e:selection25())bytes+=e.bytes;
        g.setColour(accent);
        g.drawText(String(list.getNumSelectedRows())+" / "+String(getNumRows())+msg("개 선택    ·    ")+size(bytes),20,h-52,w-237,34,Justification::centredLeft);
    }
};
}
}
void Studio::openCleanup25(){
    const auto file=currentFile;
    if(file==File()||dirty){showStatus(ko("프로젝트를 저장한 뒤 오디오를 정리하세요."));return;}
    auto live=[this,file]{
        project25::Protection p;
        if(!project25::ready(*this)||audio.isPlaying()||currentFile!=file||dirty||recoveryJob.valid()){
            p.error=ko("작업이 변경됐습니다. 재생을 멈추고 저장한 뒤 다시 확인하세요.");return p;
        }
        p.add(project);if(recoveryDraft)p.add(recoveryDraft->data);
        for(const auto* edits:{&history,&future})for(const auto& edit:*edits)p.add(edit.data);
        for(auto* batch:{arrangement.clipboard.get(),arrangement.draft.get()})if(batch)
            for(const auto& item:batch->items)p.add(item.audio.file);
        if(arrangement.songClipboard)for(const auto& pair:arrangement.songClipboard->rows)
            for(const auto& c:pair.second.audio)p.add(c.file);
        return p;
    };
    if(auto p=live();p.error.isNotEmpty()){showStatus(p.error);return;}
    openUtility(ko("미사용 오디오 정리"),new project25::Cleanup(file,studioData("Snapshots").getParentDirectory(),std::move(live)));
    settingsWindow->setResizeLimits(610,340,1800,1200);
}
namespace project25 {
Component* makeCleanupPreview(const File& file,const File& root){return new Cleanup(file,root,[]{return Protection{};});}
bool testCleanup(const File& dir){
    const auto root=dir.getChildFile("clean-"+Uuid().toString()),data=root.getChildFile("Data");
    const auto file=root.getChildFile("One.hwaddoru"),media=folderFor(file);
    if(media.createDirectory().failed()||data.getChildFile("Snapshots").createDirectory().failed())return false;
    Project p;p.tracks.emplace_back().instrument="audio";
    if(writeProjectSnapshot(file,p).failed())return false;
    auto fileAt=[&](int i){return media.getChildFile("123456789abc-probe"+String(i)+".wav");};
    for(int i=1;i<=6;++i)if(!fileAt(i).replaceWithText("probe"))return false;
    auto& clip=p.tracks[0].audioClips.emplace_back();clip.duration=.02;
    clip.file=fileAt(1).getFullPathName();if(writeProjectSnapshot(file,p).failed())return false;
    clip.file=fileAt(2).getFullPathName();if(writeProjectSnapshot(data.getChildFile("Snapshots/backup.hwaddoru"),p).failed())return false;
    clip.file=fileAt(3).getFullPathName();if(writeProjectSnapshot(data.getChildFile("recovery.hwaddoru"),p).failed())return false;
    clip.file=fileAt(4).getFullPathName();if(data.getChildFile("Versions/v-test").createDirectory().failed()||
        writeProjectSnapshot(data.getChildFile("Versions/v-test/data.hwaddoru"),p).failed())return false;
    auto kit=p;kit.tracks[0].audioClips.clear();kit.tracks[0].instrument="drumsampler";
    kit.tracks[0].drumPads[36].file=fileAt(7).getFullPathName();
    if(!fileAt(7).replaceWithText("probe")||data.getChildFile("Presets/kit").createDirectory().failed()||
        writeProjectSnapshot(data.getChildFile("Presets/kit/settings.hwtrack"),kit).failed())return false;
    if(!media.getChildFile("original.wav").replaceWithText("unmanaged"))return false;
    Scan a{file,data};a.protect.add(fileAt(5).getFullPathName());a.run();
    if(a.protect.error.isNotEmpty()||a.rows.size()!=1||a.rows[0].file!=fileAt(6)||a.move(stamp(fileAt(1))).wasOk()||a.move(a.rows[0]).failed()||fileAt(6).exists())return false;
    Scan b{file,data,true};b.run();
    if(b.rows.size()!=1||!fileAt(6).replaceWithText("replacement")||b.move(b.rows[0]).wasOk()||
        fileAt(6).loadFileAsString()!="replacement"||!fileAt(6).deleteFile()||b.move(b.rows[0]).failed())return false;
    if(!data.getChildFile("recovery.hwaddoru").replaceWithText("broken"))return false;
    Scan c{file,data};c.run();
    return c.protect.error.isNotEmpty()&&c.move(stamp(fileAt(6))).failed()&&fileAt(6).loadFileAsString()=="probe";
}
}
