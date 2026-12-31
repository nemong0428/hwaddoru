#include "Appearance.h"
#include "Update.h"
#include "HwaddoruFonts.h"
#include "Studio.h"
#include "EditorStyle21.h"
#include "Versions22.h"
#include <map>
#include "PlaylistEdits.h"
#include "SongSections.h"
#include "ProjectIO25.h"
#include "TransferCheck.h"
namespace hw {
using namespace juce;
namespace {
String ko(const char* value){return String::fromUTF8(value);}
StringArray recent(const File& file){
    StringArray loaded;
    if(file.existsAsFile())file.readLines(loaded);
    loaded.removeEmptyStrings();loaded.removeDuplicates(false);
    if(loaded.size()>12)loaded.removeRange(12,loaded.size()-12);
    return loaded;
}
template<class Fn> void mediaIn(Project& p,Fn visit){
    for(auto& t:p.tracks){
        for(auto& c:t.audioClips)visit(c.file);
        if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())visit(*path);
        if(t.frozenFile.isNotEmpty())visit(t.frozenFile);
        if(t.instrument=="gm"&&t.pluginXml.isNotEmpty())visit(t.pluginXml);
    }
}
StringArray missing(Project& p){
    StringArray paths;
    std::set<String> seen;
    mediaIn(p,[&](const String& path){
        if(path.isNotEmpty()&&seen.insert(path).second&&!File(path).existsAsFile())paths.add(path);
    });
    return paths;
}
// Match only unambiguous names in both directions. Two original recordings
// from separate folders must never collapse onto one take during relink.
using Replacements27=std::map<String,String>;
struct Search27 {
    std::map<String,String> wanted;
    Replacements27 found;
    static String key(const File& file){return displayText(file.getFileName()).toLowerCase();}
    explicit Search27(const StringArray& paths){
        for(const auto& path:paths){
            auto [it,added]=wanted.emplace(key(File(path)),path);
            if(!added&&it->second!=path)it->second.clear();
        }
    }
    void visit(const File& file){
        const auto entry=wanted.find(key(file));
        if(entry==wanted.end()||entry->second.isEmpty())return;
        auto [it,added]=found.emplace(entry->second,file.getFullPathName());
        if(!added&&it->second!=file.getFullPathName())it->second.clear();
    }
    Replacements27 finish(){
        std::erase_if(found,[](const auto& pair){return pair.second.isEmpty();});
        return std::move(found);
    }
};
void replaceMedia27(Project& p,const Replacements27& matches){
    for(auto& t:p.tracks){
        bool changed=false;
        auto replace=[&](String& path){
            if(auto it=matches.find(path);it!=matches.end()){
                path=it->second;changed=true;
            }
        };
        for(auto& c:t.audioClips)replace(c.file);
        if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())replace(*path);
        replace(t.frozenFile);
        if(t.instrument=="gm")replace(t.pluginXml);
        if(changed&&t.frozenFile.isNotEmpty())t.freezeStamp=freezeSignature(p,t);
    }
}
int relink(Project& p,const Array<File>& files){
    Search27 search(missing(p));
    for(const auto& file:files)search.visit(file);
    const auto matches=search.finish();
    replaceMedia27(p,matches);
    return (int)matches.size();
}
}
void Studio::rememberProject(const File& file){
    auto db=studioData("recent-projects.txt");
    auto paths=recent(db);
    paths.removeString(file.getFullPathName());paths.insert(0,file.getFullPathName());
    if(paths.size()>12)paths.removeRange(12,paths.size()-12);
    db.replaceWithText(paths.joinIntoString("\n"));
}
void Studio::relinkMedia(){
    const auto paths=missing(project);
    if(paths.isEmpty()){showStatus(ko("누락된 미디어 없음"));return;}
    chooser=std::make_unique<FileChooser>(ko("원본 미디어가 있는 폴더 선택"),currentFile==File()?File::getSpecialLocation(File::userDocumentsDirectory):currentFile.getParentDirectory());
    chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,
        [safe=Component::SafePointer<Studio>(this),rev=revision(),paths](const FileChooser& fc){
            const auto folder=fc.getResult();
            if(!safe||!folder.isDirectory()||safe->revision()!=rev||!project25::ready(*safe))return;
            safe->showStatus(ko("누락된 미디어 검색 중…"));
            // Search never copies the project or the directory listing. Only
            // the message-thread callbacks below inspect the current Studio.
            project25::workers().addJob([folder,safe,rev,paths]{
                Replacements27 matches;
                try{
                    Search27 search(paths);
                    for(const auto& entry:RangedDirectoryIterator(folder,true,"*",File::findFiles|File::ignoreHiddenFiles,File::FollowSymlinks::no)){
                        const auto file=entry.getFile();
                        if(!project25::linked(file)&&file.getParentDirectory().getFileName()!="Hwaddoru-Unused")search.visit(file);
                    }
                    matches=search.finish();
                }catch(...){matches.clear();}
                MessageManager::callAsync([folder,safe,rev,total=paths.size(),matches=std::move(matches)]{
                    if(!safe)return;
                    if(safe->revision()!=rev||!project25::ready(*safe)){
                        safe->showStatus(ko("프로젝트가 바뀌었습니다. 미디어를 다시 검색하세요."));return;
                    }
                    const auto found=(int)matches.size();
                    if(!found){safe->showError(ko("이름이 같은 파일이 없거나 여러 개입니다. 하위 폴더를 선택해 보세요."));return;}
                    AlertWindow::showAsync(MessageBoxOptions().withTitle(ko("미디어 다시 연결"))
                        .withMessage(folder.getFullPathName()+"\n"+ko("같은 이름의 파일 ")+String(found)+ko("개를 연결합니다. 남은 누락 파일 ")+String(total-found)+ko("개"))
                        .withButton(ko("연결")).withButton(ko("취소")),
                        [safe,rev,matches](int r){
                            if(!safe||r!=1||safe->revision()!=rev||!project25::ready(*safe))return;
                            for(const auto& [oldPath,path]:matches)
                                if(File(oldPath).existsAsFile()||!File(path).existsAsFile()||project25::linked(File(path))){
                                    safe->showStatus(ko("미디어가 바뀌었습니다. 다시 검색하세요."));return;
                                }
                            safe->checkpoint();
                            replaceMedia27(safe->project,matches);
                            safe->showStatus(ko("미디어 연결됨 · ")+String((int)matches.size())+ko("개"));
                            safe->changed(true);
                        });
                });
            });
        });
}
bool Studio::mediaMissing(){return !missing(project).isEmpty();}
// The same menu opens from the toolbar and from the menu bar.
PopupMenu Studio::projectItems(){
    PopupMenu m,recentFiles,recovery;
    auto& paths=menuRecents;paths=recent(studioData("recent-projects.txt"));
    for(int i=0;i<paths.size();++i){
        const File f(paths[i]);
        recentFiles.addItem(projectItem+100+i,f.getFileName()+ko("   ·   ")+f.getParentDirectory().getFileName(),f.existsAsFile());
    }
    auto& backups=menuBackups;backups=studioData("Snapshots").findChildFiles(File::findFiles,false,"*.hwaddoru");
    std::sort(backups.begin(),backups.end(),[](const auto& a,const auto& b){return a.getLastModificationTime()>b.getLastModificationTime();});
    for(int i=0;i<jmin(12,backups.size());++i){
        auto file=backups[i];
        recovery.addItem(projectItem+200+i,dateText(file.getLastModificationTime(),"%m/%d   %H:%M:%S")+"    "+file.getFileNameWithoutExtension().fromFirstOccurrenceOf("_",false,false));
    }
    m.addItem(projectItem+16,ko("시작 화면…"));m.addSeparator();
    m.addItem(projectItem+1,ko("새 프로젝트    Cmd/Ctrl+N"));m.addItem(projectItem+5,ko("기본 트랙으로 새 프로젝트"));
    m.addItem(projectItem+2,ko("프로젝트 열기…    Cmd/Ctrl+O"));m.addSubMenu(ko("최근 프로젝트"),recentFiles,!paths.isEmpty());
    m.addItem(projectItem+18,ko("저장    Cmd/Ctrl+S"));m.addItem(projectItem+3,ko("다른 이름으로 저장…    Cmd/Ctrl+Shift+S"));m.addSubMenu(ko("자동 저장 기록"),recovery,!backups.isEmpty());
    m.addItem(projectItem+15,ko("편곡 · 트랙 버전…"));
    m.addItem(projectItem+14,ko("프로젝트 이동 점검 · 파일 수집…"));
    m.addItem(projectItem+17,ko("미사용 오디오 정리…"));
    m.addItem(projectItem+11,ko("누락된 미디어 다시 연결…"),!missing(project).isEmpty());
    m.addSeparator();
    m.addItem(projectItem+4,ko("MIDI 불러오기…"));m.addItem(projectItem+8,ko("오디오 가져오기…"));m.addItem(projectItem+9,ko("MIDI 내보내기…"));
    m.addItem(projectItem+12,ko("오디오 내보내기…"));m.addSeparator();
    m.addItem(projectItem+13,ko("트랙 복제"),track()&&project.tracks.size()<limits21::tracks);
    m.addItem(projectItem+6,tr("Delete selected track"),track()!=nullptr);
    m.addItem(projectItem+7,tr("Delete selected part"),clip()||audioClip());
    return m;
}
void Studio::projectMenu(){
    projectItems().showMenuAsync(PopupMenu::Options().withTargetComponent(&menu),[safe=Component::SafePointer<Studio>(this)](int r){
        if(safe&&r>=projectItem)safe->runProjectItem(r-projectItem);
    });
}
void Studio::runProjectItem(int r){
    if(busy())return;
    if(r>=100){
        const bool restore=r>=200;
        if(restore?!isPositiveAndBelow(r-200,menuBackups.size()):!isPositiveAndBelow(r-100,menuRecents.size()))return;
        auto file=restore?menuBackups[r-200]:File(menuRecents[r-100]);
        confirmDiscard([safe=Component::SafePointer<Studio>(this),file,restore]{
            if(!safe)return;
            if(!restore){safe->loadFile(file);return;}
            Project p;auto result=readProject(file,p);
            if(result.failed()){safe->showError(result.getErrorMessage());return;}
            safe->applyProject(std::move(p));safe->history.clear();safe->future.clear();safe->currentFile=File();
            safe->dirty=true;safe->showStatus(ko("자동 저장본 복구됨 · 새 파일로 저장해 주세요"));
        });
        return;
    }
    switch(r){
        case 1:newProject(false);break;
        case 2:openProject();break;
        case 3:saveProject(true);break;
        case 18:saveProject();break;
        case 4:importMidiDialog();break;
        case 5:newProject(true);break;
        case 6:deleteTrack();break;
        case 7:deleteClip();break;
        case 8:importAudio();break;
        case 9:exportMidi();break;
        case 11:relinkMedia();break;
        case 12:exportAudio();break;
        case 13:duplicateTrack();break;
        case 14:openTransferCheck();break;
        case 15:openVersions();break;
        case 16:openStart25();break;
        case 17:openCleanup25();break;
    }
}
void Studio::saveRecoveryVersion(const File& saved,const String& title){
    const auto folder=saved.getSiblingFile("Snapshots");
    if(project25::linked(folder)||folder.createDirectory().failed())return;
    const auto name="auto-"+String(Time::currentTimeMillis())+"_"+legalTitle(title).substring(0,65)+".hwaddoru";
    const auto target=folder.getChildFile(name);
    TemporaryFile tmp(target,folder.getChildFile(".hw-recovery-"+Uuid().toString()+".tmp"));
    if(!saved.copyFileTo(tmp.getFile())||tmp.getFile().getSize()!=saved.getSize()||
       !project25::moveNew(tmp.getFile(),target))return;
    auto snapshots=folder.findChildFiles(File::findFiles,false,"auto-*.hwaddoru");
    std::sort(snapshots.begin(),snapshots.end(),[](const auto& a,const auto& b){return a.getFileName()>b.getFileName();});
    for(int i=12;i<snapshots.size();++i){
        auto file=snapshots[i];auto stamp=file.getFileName().fromFirstOccurrenceOf("auto-",false,false).upToFirstOccurrenceOf("_",false,false);
        if(stamp.length()==13&&stamp.containsOnly("0123456789"))file.deleteFile();
    }
}
#include "Start25.inc"
#include "Cleanup25.inc"
bool verifySessionFiles(const File& dir){
    auto original=dir.getChildFile("audio-fixture.wav");
    Project p;p.tracks.emplace_back();p.tracks[0].audioClips.emplace_back();
    auto& c=p.tracks[0].audioClips.front();c.file=dir.getChildFile("lost/audio-fixture.wav").getFullPathName();
    if(!original.existsAsFile()||missing(p).size()!=1||relink(p,{original,dir.getChildFile("second/audio-fixture.wav")})!=0)return false;
    auto ambiguous=p;
    ambiguous.tracks[0].frozenFile=dir.getChildFile("different/audio-fixture.wav").getFullPathName();
    if(relink(ambiguous,{original})!=0||!ambiguous.tracks[0].frozenFile.contains("different"))return false;
    if(relink(p,{original})!=1||!missing(p).isEmpty())return false;
    Project kit;
    auto& drum=kit.tracks.emplace_back();
    drum.instrument="drumsampler";
    drum.drumPads[36].file=dir.getChildFile("lost/audio-fixture.wav").getFullPathName();
    drum.drumPads[40]=drum.drumPads[36];
    if(missing(kit).size()!=1||relink(kit,{original})!=1||!missing(kit).isEmpty()||
       drum.drumPads[40].file!=original.getFullPathName())return false;
    return project25::testCleanup(dir)&&c.file==original.getFullPathName()&&relink(p,{dir.getChildFile("different/audio-fixture.wav")})==0;
}
#include "VersionPanel22.inc"
}
