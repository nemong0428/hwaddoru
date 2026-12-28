#pragma once
#include "Studio.h"
#include "EditorStyle21.h"
#include "LocalBuild21.h"
#include "SampleLibrary.h"

namespace hw::local21 {
class Settings final:public Component {
    static String tr21(const char* s){return String::fromUTF8(s);}
    Studio& studio;
    File data,config,flag,active=activeSamples21(),chosen;
    std::vector<Build> builds;
    TextButton browse{tr21("폴더 연결…")},reset{tr21("기본값")},reveal{tr21("폴더 열기")},
               recovery{tr21("자동 저장 폴더")},protect{tr21("보호 모드")},change{tr21("버전 전환…")},locate{tr21("위치 보기")};
    ComboBox versions;
    std::unique_ptr<FileChooser> chooser;
    String summary,status,versionNote;
    bool warning=false;
    void tell(String message,bool problem=false){status=message;warning=problem;repaint();}
    void inspect(){
        const auto info=inspectBanks21(chosen);
        summary=info.banks?String(info.patches)+tr21("개 음색    ")+String(info.banks)+tr21("개 뱅크    ")+File::descriptionOfSizeInBytes(info.bytes):tr21("연결된 샘플을 찾을 수 없습니다.");
        if(chosen!=active)summary+=tr21("    ·    재시작 후 적용");
        reset.setEnabled(config.existsAsFile());reveal.setEnabled(chosen.isDirectory());
    }
    void link(File folder,bool useDefault){
        if(!inspectBanks21(folder).banks){tell(tr21("Salamander, VCSL, VSCO 2가 모두 들어 있는 SampleLibraries 폴더를 선택하세요."),true);return;}
        if(!(useDefault?config.deleteFile():config.replaceWithText(folder.getFullPathName()))){
            tell(tr21("샘플 경로를 저장하지 못했습니다."),true);return;
        }
        chosen=folder;inspect();tell(tr21("경로 저장 완료 · 앱을 다시 연 뒤 새 위치의 샘플을 사용합니다."));
    }
    void selectBuild(){
        int n=versions.getSelectedItemIndex();
        bool has=isPositiveAndBelow(n,(int)builds.size());
        locate.setEnabled(has);change.setEnabled(has);
        versionNote=has?builds[n].folder.getFileName():tr21("같은 폴더에 다른 버전이 없습니다.");
        repaint();
    }
    void switchBuild(){
        int n=versions.getSelectedItemIndex();
        if(!isPositiveAndBelow(n,(int)builds.size())||studio.busy())return;
        const auto next=builds[n];
        if(!next.verify()){tell(tr21("실행 파일과 SHA-256 기록이 일치하지 않아 전환을 중단했습니다."),true);return;}
        AlertWindow::showAsync(MessageBoxOptions().withTitle(tr21("화또루 버전 전환"))
            .withMessage(tr21("현재 작업을 닫고 ")+next.version+tr21(" 버전을 열까요?\n새 기능을 쓴 프로젝트는 이전 버전에서 열리지 않을 수 있습니다. 원본을 보관하려면 취소한 뒤 다른 이름으로 저장하세요.\n\n")+next.launchTarget().getFullPathName())
            .withButton(tr21("전환")).withButton(tr21("취소")),[weak=Component::SafePointer<Studio>(&studio),next](int response){
                if(!weak||response!=1||weak->busy())return;
                weak->requestClose([weak,next]{
                    if(!weak||!next.verify())return;
                    pending=next;JUCEApplicationBase::quit();
                });
            });
    }
public:
    Settings(Studio& owner,File directory):studio(owner),data(directory),config(data.getChildFile("sample-path.txt")),
        flag(data.getChildFile("safe-vst.flag")),chosen(active),builds(available(File::getSpecialLocation(File::currentExecutableFile))){
        for(auto* b:{&browse,&reset,&reveal,&recovery,&protect,&change,&locate}){
            addAndMakeVisible(b);editor21::style(*b,(b==&browse||b==&change||b==&protect)?"field":"text");
        }
        protect.setComponentID("protectPlugins");browse.setComponentID("linkSamples");
        reveal.setComponentID("revealSamples");recovery.setComponentID("openSnapshots");locate.setComponentID("locateBuild");
        change.setComponentID("changeVersion");versions.setComponentID("localVersions");
        addAndMakeVisible(versions);editor21::style(versions);
        versions.setTextWhenNothingSelected(tr21("다른 버전 없음"));
        for(auto& b:builds)versions.addItem("Hwaddoru   "+b.version,versions.getNumItems()+1);
        if(!builds.empty())versions.setSelectedId(1,dontSendNotification);
        versions.setEnabled(!builds.empty());
        versions.onChange=[this]{selectBuild();};
        selectBuild();
        locate.onClick=[this]{
            int n=versions.getSelectedItemIndex();
            if(isPositiveAndBelow(n,(int)builds.size()))builds[n].launchTarget().revealToUser();
        };
        change.onClick=[this]{switchBuild();};
        browse.onClick=[this]{
            chooser=std::make_unique<FileChooser>(tr21("SampleLibraries 폴더 연결"),chosen);
            chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,
                [weak=Component::SafePointer<Settings>(this)](const FileChooser& c){
                    if(weak&&c.getResult()!=File())weak->link(c.getResult(),false);
                });
        };
        reveal.onClick=[this]{chosen.revealToUser();};
        reset.onClick=[this]{link(defaultSamples21(),true);};
        recovery.onClick=[this]{
            auto folder=data.getChildFile("Snapshots");
            if(folder.createDirectory().wasOk())folder.revealToUser();
        };
        protect.setClickingTogglesState(true);
        protect.setToggleState(flag.existsAsFile(),dontSendNotification);
        protect.setButtonText(tr21("다음 실행 보호"));
        protect.setTooltip(tr21("다음에 화또루를 열 때 VST3 악기와 FX를 불러오지 않음"));
        protect.onClick=[this]{
            bool enabled=protect.getToggleState();
            if(!(enabled?flag.replaceWithText("1"):flag.deleteFile())){
                protect.setToggleState(!enabled,dontSendNotification);tell(tr21("보호 모드 설정 저장 실패"),true);return;
            }
            tell(enabled?tr21("다음 실행부터 외부 플러그인과 내장 VST3를 끕니다."):tr21("다음 실행부터 플러그인을 다시 불러옵니다."));
        };
        inspect();
        if(config.existsAsFile()){
            auto path=config.loadFileAsString().trim();
            if(File::isAbsolutePath(path)&&File(path)!=active){
                if(inspectBanks21(File(path)).banks){chosen=File(path);inspect();}
                else tell(tr21("지정한 샘플 위치를 읽을 수 없어 기본 위치를 사용합니다."),true);
            }
        }
        if(status.isEmpty())tell(tr21("프로젝트와 샘플 파일은 이 화면에서 복사하거나 삭제하지 않습니다."));
        setSize(742,504);
    }
    void resized()override{
        browse.setBounds(24,147,124,30);reveal.setBounds(152,147,102,30);reset.setBounds(258,147,80,30);
        protect.setBounds(24,267,124,30);recovery.setBounds(152,267,156,30);
        versions.setBounds(24,357,getWidth()-292,32);
        change.setBounds(getWidth()-256,357,122,32);locate.setBounds(getWidth()-126,357,104,32);
    }
    void paint(Graphics& g)override{
        using namespace editor21;
        const auto w=getWidth();
        g.fillAll(base);g.setColour(surface);g.fillRect(0,0,w,48);g.fillRect(0,getHeight()-44,w,44);
        auto line=[&](int y){g.setColour(divider);g.fillRect(24,y,w-48,1);};
        auto label=[&](String text,int y,Colour colour,bool bold=false){
            g.setFont(FontOptions(bold?16.f:14.f,bold?Font::bold:Font::plain));g.setColour(colour);
            g.drawText(text,24,y,w-48,24,Justification::centredLeft,true);
        };
        label("HWADDORU    "+String(JUCE_APPLICATION_VERSION_STRING),12,studio_ui::accent,true);
        label(tr21("샘플 라이브러리"),61,studio_ui::ink,true);
        label(summary,89,studio_ui::accent);label(chosen.getFullPathName(),114,secondary);
        line(193);
        label(tr21("자동 저장과 복구"),207,studio_ui::ink,true);
        label(studio.audio.safePlugins?tr21("현재 보호 모드입니다. 다음 실행에도 유지하려면 아래 버튼을 켜세요."):
              tr21("45초마다 변경 사항을 확인합니다. 다음 실행 보호를 켜면 VST3를 불러오지 않습니다."),235,secondary);
        line(313);label(tr21("이 컴퓨터의 다른 버전"),322,studio_ui::ink,true);
        label(versionNote,399,secondary);
        label(status,getHeight()-34,warning?Colour(0xffffa9b5):studio_ui::accent);
    }
};
}
