#include "TransferCheck.h"
#include "SetupScan.h"
#include <map>
#include "ProjectIO25.h"

namespace hw::transfer {
using namespace juce;
namespace {
String ko(const char* s){return String::fromUTF8(s);}
String oneLine(String s) {
    return displayText(s.replaceCharacters("\r\n\t","   ")).trim();
}
String leaf(String text) {
    return oneLine(text.replaceCharacter((juce_wchar)92,'/').fromLastOccurrenceOf("/",false,false));
}
bool portable(const File& file) {
    const auto stem=displayText(file.getFileNameWithoutExtension());
    if(project25::windowsDevice27(stem))return false;
    return stem.isNotEmpty() && !stem.startsWithChar('~') && !stem.containsAnyOf("<>:\"/\\|?*") && stem.length()<=70
        && !stem.endsWithChar('.') && !stem.endsWithChar(' ')
        && std::none_of(stem.begin(),stem.end(),[](juce_wchar c){return c<32;});
}
String usage(int index, int slot=-1) {
    const auto track=index<0 ? String("Master") : ko("트랙 ")+String(index+1);
    return slot<0?track:track+" · Insert "+String(slot+1);
}
}
String Report::action() const {
    if(missingCount)return ko("미디어 ")+String(missingCount)+ko("개를 다시 연결하세요");
    if(checkFilename)return ko("다른 이름으로 저장해 짧고 단순한 파일명을 사용하세요");
    if(needsSave)return ko("먼저 프로젝트를 저장하세요");
    if(embedded)return ko("미디어가 포함된 프로젝트 파일 하나만 복사하세요");
    return mediaCount?ko("프로젝트와 .media 폴더를 함께 복사하세요"):ko("복사할 미디어 폴더가 없습니다");
}
String Report::summary() const {
    if(embedded)return ko("단일 파일 ")+project25::size(documentBytes)+ko("    ·    미디어 ")+String(mediaCount)+ko("개    ·    외부 플러그인 ")+String(externalCount)+ko("종");
    return ko("문서 ")+project25::size(documentBytes)+ko("    ·    미디어 ")+String(mediaCount)+ko("개  ")+project25::size(bytes)
        +ko("    ·    합계 ")+project25::size(documentBytes+bytes)+ko("    ·    외부 플러그인 ")+String(externalCount)+ko("종");
}
String Report::copyText() const {
    StringArray lines;
    lines.add(ko("화또루 ")+String(JUCE_APPLICATION_VERSION_STRING)+ko(" · 프로젝트 이동 점검"));
    lines.add(action());
    lines.add(summary());
    for(const auto& row:items)
        lines.add((row.attention?"! ":"")+row.kind+"   "+row.name+"   "+row.detail);
    lines.add(ko("다른 컴퓨터에서도 이 프로젝트에 쓰인 외부 플러그인과 라이선스만 준비하세요."));
    return lines.joinIntoString("\n");
}
Report inspect(const Project& p,const Source& state) {
    Report r;
    const auto& file=state.file;
    const bool noFile=file==File()||!file.existsAsFile();
    r.needsSave=noFile||state.dirty;
    r.embedded=p.embedMedia;
    r.checkFilename=!noFile&&!portable(file);
    r.projectName=noFile?ko("저장 전"):oneLine(file.getFileName());
    const auto folder=noFile?File():project25::folderFor(file);
    if(!noFile){
        r.documentBytes=file.getSize();
        if(!r.embedded&&folder.isDirectory()&&!project25::linked(folder))
            for(const auto& entry:RangedDirectoryIterator(folder,true,"*",File::findFiles,File::FollowSymlinks::no))
                if(!project25::linked(entry.getFile()))r.folderBytes+=entry.getFileSize();
    }
    std::set<String> assets;
    std::set<String> instruments;
    std::vector<Item> media,plugins;
    std::map<String,int> effects;
    bool hasMonginst=false,hasVial=false,hasFami=false,outside=false;
    auto asset=[&](const String& path,const String& type,int index){
        if(!assets.insert(path).second)return;
        const bool absolute=File::isAbsolutePath(path);
        const auto f=absolute?File(path):File();
        const bool lost=!absolute||!f.existsAsFile();
        const bool local=!lost&&!noFile&&(r.embedded||f.getParentDirectory()==folder);
        const bool foreign=path.endsWithIgnoreCase(".m4a"); // only macOS can decode it
        if(lost)++r.missingCount;
        else{
            r.bytes+=f.getSize();
            if(!local)outside=true;
        }
        media.push_back({type,absolute?oneLine(f.getFileName()):leaf(path),
            usage(index)+(lost?ko(" · 누락"):!local?ko(" · 저장 필요"):foreign?ko(" · Windows에서 열 수 없음"):" · "+project25::size(f.getSize())),!local||foreign});
    };
    auto plugin=[&](const String& xml,int index,int slot){
        auto node=parseXML(xml);
        PluginDescription d;
        if(!node||!d.loadFromXml(*node)||d.name.trim().isEmpty()){
            plugins.push_back({"VST3",ko("플러그인 정보 확인 필요"),usage(index,slot),true});
            ++r.externalCount;
            return;
        }
        if(setup::bundledMonginst(d)){hasMonginst=true;return;}
        if(setup::bundledVial(d)){hasVial=true;return;}
        const String key=d.pluginFormatName+"|"+d.manufacturerName+"|"+d.name+"|"+String(d.uniqueId)+"|"+d.version;
        auto [it,added]=effects.emplace(key,(int)plugins.size());
        if(!added){
            plugins[(size_t)it->second].detail+=", "+usage(index,slot);
            return;
        }
        ++r.externalCount;
        const auto ident=oneLine(d.name)+(d.version.isNotEmpty()?"  "+oneLine(d.version):String());
        plugins.push_back({oneLine(d.pluginFormatName),ident,usage(index,slot),false});
    };
    auto rack=[&](const Track& t,int index){
        for(size_t i=0;i<t.inserts.size();++i)plugin(t.inserts[i].xml,index,(int)i);
        for(const auto& c:t.channels)for(size_t i=0;i<c.inserts.size();++i)plugin(c.inserts[i].xml,index,(int)i);
    };
    auto instrument=[&](String type,String patch){
        if(type.isEmpty()||type=="vst3"||type=="audio"||type=="monginst"||type=="vial"||type=="fami")return;
        String label=instrumentName(type);
        if(patch.isNotEmpty())label+=" · "+leaf(patch);
        instruments.insert(label);
    };
    for(size_t i=0;i<p.tracks.size();++i){
        const auto& t=p.tracks[i];
        for(const auto& c:t.audioClips)asset(c.file, t.reference?ko("레퍼런스"):"Audio",(int)i);
        if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())asset(*path,"Drum Sampler",(int)i);
        if(t.frozenFile.isNotEmpty())asset(t.frozenFile,"Freeze",(int)i);
        if(t.instrument=="gm"&&t.pluginXml.isNotEmpty())asset(t.pluginXml,"SF2",(int)i);
        if(t.instrument=="vst3")plugin(t.pluginXml,(int)i,-1);
        if(t.instrument=="fami")hasFami=true;
        instrument(t.instrument,t.samplePatch);
        for(const auto& l:t.layers){
            instrument(l.instrument,l.samplePatch);
            if(l.instrument=="monginst")hasMonginst=true;
            if(l.instrument=="vial")hasVial=true;
            if(l.instrument=="fami")hasFami=true;
        }
        rack(t,(int)i);
    }
    rack(p.master,-1);
    r.mediaCount=(int)assets.size();
    r.needsSave|=outside;
    r.items.push_back({ko("프로젝트"),r.projectName,r.checkFilename?ko("이름 확인"):r.needsSave?ko("저장 필요"):ko("저장됨"),r.checkFilename||r.needsSave});
    if(r.mediaCount&&!r.embedded){
        r.mediaName=noFile?ko("저장할 때 생성"):oneLine(folder.getFileName());
        r.items.push_back({ko("같이 복사"),r.mediaName,ko("파일 ")+String(r.mediaCount)+ko("개"),false});
    }
    if(!noFile&&r.folderBytes>0)
        r.items.push_back({ko("폴더 전체"),oneLine(folder.getFileName()),project25::size(r.folderBytes)+ko(" · 보관함 포함"),false});
    for(const auto& label:instruments)
        r.items.push_back({ko("내장 악기"),label,ko("대상 기기에서 준비"),false});
    if(hasMonginst)r.items.push_back({ko("내장"),"Monginst",ko("양쪽 앱에 포함"),false});
    if(hasVial)r.items.push_back({ko("내장"),"Vial",ko("양쪽 앱에 포함"),false});
    if(hasFami){
        ++r.externalCount;
        r.items.push_back({ko("악기"),"FAMISYNTH-II",ko("Windows 추천 설정 확인"),false});
    }
    r.items.insert(r.items.end(),plugins.begin(),plugins.end());
    std::stable_partition(media.begin(),media.end(),[](const Item& item){return item.attention;});
    r.items.insert(r.items.end(),media.begin(),media.end());
    return r;
}

#include "Collect25.inc"

namespace {
using namespace studio_ui;
class Panel final : public Component, private ListBoxModel, private Timer {
    Studio& studio;
    std::function<Source()> state;
    std::function<void()> repair;
    Report report;
    ListBox list;
    TextButton gather{ko("파일 수집…")},reveal{ko("수집 폴더 보기")};
    String status;
    File completed;
    std::unique_ptr<FileChooser> chooser;
    std::future<CopyResult> job;
    std::shared_ptr<CopyProgress> progress;
    void choose(){
        if(!project25::ready(studio)||job.valid())return;
        update();
        if(!gather.isEnabled())return;
        auto f=state().file;
        const auto stamp=f.getLastModificationTime();
        chooser=std::make_unique<FileChooser>(ko("새 수집 폴더를 만들 위치 선택"),f.getParentDirectory());
        chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,
            [safe=SafePointer<Panel>(this),f,stamp](const FileChooser& fc){
                auto folder=fc.getResult();
                if(!safe||!folder.isDirectory()||safe->job.valid())return;
                auto current=safe->state();
                if(!project25::ready(safe->studio)||current.dirty||current.file!=f||f.getLastModificationTime()!=stamp){
                    safe->update();safe->status=ko("저장본이 변경됐습니다. 다시 확인하세요.");return;
                }
                safe->progress=std::make_shared<CopyProgress>();
                safe->job=project25::submit([f,folder,progress=safe->progress]{
                    try{return collect(f,folder,digest(f),*progress);}
                    catch(...){return CopyResult{{},ko("수집 중 파일을 읽지 못했습니다. 저장 공간과 접근 권한을 확인하세요.")};}
                });
                safe->startTimer(130);safe->update();
            });
    }
    void timerCallback()override{
        if(job.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready){
            status=progress->verified.load()>0?ko("파일 검증 중  ")+String(progress->verified.load())+" / "+String(progress->total.load()):ko("저장본과 사용 중인 파일을 수집하는 중…");
            repaint();return;
        }
        stopTimer();
        auto result=job.get();update();
        if(result.error.isNotEmpty()){status=result.error;studio.showError(result.error);return;}
        completed=result.folder;
        status=ko("수집 완료 · ")+completed.getFileName();
        studio.showStatus(status);reveal.setVisible(true);gather.setVisible(false);
    }
    TextButton refresh{ko("다시 확인")},copy{ko("목록 복사")},fix{ko("미디어 다시 연결…")},save{ko("다른 이름으로 저장…")};
    int getNumRows() override {return (int)report.items.size();}
    void update(){
        report=inspect(studio.project,state());status.clear();
        reveal.setVisible(false);gather.setVisible(true);
        gather.setEnabled(!job.valid()&&!report.needsSave&&!report.missingCount&&!report.checkFilename);
        for(auto* b:{&fix,&save,&refresh,&copy})b->setEnabled(!job.valid());
        fix.setVisible(report.missingCount>0);
        save.setVisible(!report.missingCount);
        copy.setButtonText(ko("목록 복사"));
        list.updateContent();list.setVerticalPosition(0);list.repaint();repaint();
    }
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool selected) override{
        if(!isPositiveAndBelow(row,getNumRows()))return;
        const auto& item=report.items[(size_t)row];
        g.fillAll(selected?selection:row%2?panel:bg);
        g.setFont(FontOptions(14));
        g.setColour(item.attention?warning:accent);
        g.drawText(item.kind,10,0,88,h,Justification::centredLeft,true);
        g.setColour(ink);g.drawText(item.name,103,0,w-310,h,Justification::centredLeft,true);
        g.setColour(item.attention?warning:ink.withAlpha(.77f));
        g.drawText(item.detail,w-195,0,183,h,Justification::centredRight,true);
    }
    String getTooltipForRow(int row) override{
        if(!isPositiveAndBelow(row,getNumRows()))return {};
        const auto& item=report.items[(size_t)row];
        return item.name+"\n"+item.detail;
    }
public:
    Panel(Studio& s,std::function<Source()> source,std::function<void()> relink)
        :studio(s),state(std::move(source)),repair(std::move(relink)){
        addAndMakeVisible(list);
        list.setModel(this);
        list.setColour(ListBox::backgroundColourId,bg);
        list.setRowHeight(34);
        list.setMultipleSelectionEnabled(false);
        for(auto* button:{&refresh,&copy,&fix,&save,&gather,&reveal})addAndMakeVisible(button);
        gather.setComponentID("collect25");gather.onClick=[this]{choose();};
        reveal.onClick=[this]{if(completed.isDirectory())completed.revealToUser();};
        refresh.onClick=[this]{update();};
        copy.onClick=[this]{
            update();
            SystemClipboard::copyTextToClipboard(report.copyText());
            copy.setButtonText(ko("복사됨"));
        };
        fix.onClick=[this]{if(!studio.busy())repair();};
        save.onClick=[this]{if(!studio.busy())studio.saveProject(true);};
        setSize(740,446);
        update();
    }
    ~Panel()override{stopTimer();list.setModel(nullptr);}
    void resized()override{
        const auto w=getWidth(),h=getHeight();
        list.setBounds(18,114,w-36,h-225);
        refresh.setBounds(18,h-52,108,34);
        copy.setBounds(134,h-52,116,34);
        for(auto* b:{&fix,&save})b->setBounds(w-196,h-52,178,34);
        for(auto* b:{&gather,&reveal})b->setBounds(w-350,h-52,146,34);
    }
    void paint(Graphics& g) override{
        const auto w=getWidth(),h=getHeight();
        g.fillAll(bg);
        g.setColour(report.needsSave||report.missingCount||report.checkFilename?warning:accent);
        g.setFont(FontOptions(18,Font::bold));
        g.drawText(report.action(),20,14,w-40,30,Justification::centredLeft);
        g.setColour(ink);
        g.setFont(FontOptions(14));
        g.drawText(report.summary(),20,48,w-40,22,Justification::centredLeft);
        g.setColour(panel);g.fillRect(18,80,w-36,34);
        g.setColour(muted);
        g.drawText(ko("항목"),28,80,88,34,Justification::centredLeft);
        g.drawText(ko("이름"),121,80,180,34,Justification::centredLeft);
        g.drawText(ko("확인 사항"),w-218,80,188,34,Justification::centredRight);
        g.setColour(line);g.drawHorizontalLine(h-109,18.f,(float)w-18);
        g.setColour(muted);
        g.drawText(status.isNotEmpty()?status:ko("파일 수집은 저장본을 복사합니다. 외부 플러그인과 내장 라이브러리는 별도로 준비하세요."),20,h-100,w-40,28,Justification::centredLeft);
    }
};
}
Component* makePanel(Studio& s,std::function<Source()> state,std::function<void()> relink){
    return new Panel(s,std::move(state),std::move(relink));
}

bool verify(const File& dir){
    Project p;
    auto& t=p.tracks.emplace_back();
    t.instrument="gm";
    t.pluginXml=dir.getChildFile("audio-fixture.wav").getFullPathName();
    t.audioClips.emplace_back().file=t.pluginXml;
    t.frozenFile=dir.getChildFile("lost/absent.wav").getFullPathName();
    PluginDescription fx;
    fx.pluginFormatName="VST3";fx.uniqueId=11;fx.manufacturerName="Test";fx.name="GainProbe";
    fx.fileOrIdentifier=dir.getChildFile("local-only/GainProbe.vst3").getFullPathName();
    t.inserts.push_back({fx.createXml()->toString(),{}});
    p.master.inserts=t.inserts;
    t.layers.emplace_back().instrument="vial";
    auto a=inspect(p,{});
    if(a.mediaCount!=2||a.missingCount!=1||a.externalCount!=1||!a.needsSave
        ||a.copyText().contains(dir.getFullPathName())||!a.copyText().contains("Master")
        ||!a.copyText().contains("Vial")||!a.copyText().contains("absent.wav"))return false;
    return testCollect(dir)&&!portable(dir.getChildFile("AUX.hwaddoru")) && portable(dir.getChildFile(ko("샘플.hwaddoru")));
}
}

namespace hw {
void Studio::openTransferCheck(){
    if(busy())return;
    openUtility(juce::String::fromUTF8("프로젝트 이동 점검"),transfer::makePanel(*this,
        [this]{return transfer::Source{currentFile,dirty};},[this]{relinkMedia();}));
    settingsWindow->setResizeLimits(610,350,1600,1080);
}
}
