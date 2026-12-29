// Included inside hw::update. Downloads begin only on an explicit user action.
namespace {
struct LibraryRow {
    String id,description;
    TextButton install,link{ko("폴더 연결")};
    LibraryRow(const char* key,const char* text):id(key),description(ko(text)){}
};
class Panel final:public Component,private ChangeListener {
    Studio& studio;
    TextButton look{ko("지금 확인")},notes{ko("변경 내용")},act{ko("업데이트")},stop{ko("취소")};
    ToggleButton daily{ko("실행할 때 새 버전 확인")};
    LibraryRow rows[3]={{"vcsl","건반·타악기 등 183개 음색  ·  추천"},
                        {"salamander","그랜드 피아노 2개 음색"},
                        {"vsco2","관현악 75개 음색"}};
    std::unique_ptr<FileChooser> chooser;
    String message;
    State shown;
    void changeListenerCallback(ChangeBroadcaster*)override{reflect();}
    void reflect(){
        const auto next=service().state();
        // A recommendation can start outside this panel while a folder result is shown.
        if(next.task==State::Task::samples||next.sampleLine!=shown.sampleLine)message.clear();
        shown=next;
        const bool idle=!shown.busy(),newer=shown.newer();
        look.setVisible(!shown.appReady);look.setEnabled(idle);
        notes.setVisible(newer);
        act.setVisible(newer||shown.appReady);act.setEnabled(idle);
        act.setButtonText(shown.appReady?ko("다시 시작"):newer?shown.release->version+ko(" 업데이트"):String());
        for(auto& row:rows){
            const auto info=sampleInfo21(row.id);
            row.install.setButtonText(info.banks||info.damaged?ko("검사·복구"):ko("설치"));
            row.install.setEnabled(idle);row.link.setEnabled(idle);
            row.link.setTooltip(info.folder.getFullPathName());
        }
        stop.setVisible(shown.busy());resized();repaint();
    }
    void connect(const String& id){
        chooser=std::make_unique<FileChooser>(libraryTitle(id)+ko(" 폴더 또는 SampleLibraries 선택"),activeSamples21(id));
        chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,
            [safe=SafePointer<Panel>(this),id](const FileChooser& fc){
                if(!safe||fc.getResult()==File()||service().state().busy())return;
                const bool linked=linkSamples21(fc.getResult(),id);
                if(linked)service().sendChangeMessage();
                safe->message=libraryTitle(id)+(linked?ko(" 연결 완료 · 사용 중인 음색은 프로젝트를 다시 열면 바뀝니다."):
                    ko(" 폴더와 뱅크를 확인하세요. 기존 연결을 유지합니다."));
                safe->reflect();
            });
    }
    int rowHeight()const{return (getHeight()-162)/3;}
public:
    explicit Panel(Studio& owner):studio(owner){
        for(auto* b:{&look,&notes,&act,&stop}){addChildComponent(b);editor21::style(*b,b==&notes||b==&stop?"text":"field");}
        for(auto& row:rows){
            addAndMakeVisible(row.install);addAndMakeVisible(row.link);
            editor21::style(row.install,"field");editor21::style(row.link);
            row.install.setComponentID("install-"+row.id);row.link.setComponentID("link-"+row.id);
            row.install.onClick=[this,id=row.id]{message.clear();service().fetchSamples(id);};
            row.link.onClick=[this,id=row.id]{connect(id);};
        }
        addAndMakeVisible(daily);
        look.setComponentID("updateCheck");act.setComponentID("updateInstall");stop.setComponentID("updateCancel");
        daily.setToggleState(service().automatic(),dontSendNotification);
        daily.setTooltip(ko("하루에 한 번 GitHub에서 최신 버전 번호만 확인합니다."));
        daily.onClick=[this]{if(!service().setAutomatic(daily.getToggleState()))daily.setToggleState(service().automatic(),dontSendNotification);};
        look.onClick=[this]{message.clear();service().check();};
        notes.onClick=[this]{if(shown.release)URL(shown.release->page).launchInDefaultBrowser();};
        act.onClick=[this]{
            if(shown.appReady){requestRestart(studio);return;}
            if(!shown.release)return;
            const auto reason=cannotInstall();
            if(!shown.release->app||reason.isNotEmpty()){
                AlertWindow::showAsync(MessageBoxOptions().withTitle(ko("직접 업데이트"))
                    .withMessage(reason.isNotEmpty()?reason:ko("자동으로 설치할 수 있는 파일이 없습니다. 배포 페이지에서 확인하세요."))
                    .withButton(ko("배포 페이지 열기")).withButton(ko("닫기")).withAssociatedComponent(this),
                    [page=shown.release->page](int r){if(r==1)URL(page).launchInDefaultBrowser();});
                return;
            }
            message.clear();service().fetchApp();
        };
        stop.onClick=[]{service().cancel();};
        service().addChangeListener(this);
        setSize(670,484);reflect();
    }
    ~Panel()override{service().removeChangeListener(this);}
    void resized()override{
        const int w=getWidth();
        look.setBounds(w-126,8,106,29);notes.setBounds(w-238,8,104,29);
        act.setBounds(w-170,41,150,30);daily.setBounds(16,41,208,30);
        int y=108;
        for(auto& row:rows){
            row.install.setBounds(w-124,y+rowHeight()/2-32,104,30);
            row.link.setBounds(w-124,y+rowHeight()/2+2,104,30);
            y+=rowHeight();
        }
        stop.setBounds(w-96,getHeight()-41,76,30);
    }
    void paint(Graphics& g)override{
        using namespace editor21;
        const int w=getWidth(),h=getHeight();
        g.fillAll(base);g.setColour(surface);g.fillRect(0,0,w,77);g.fillRect(0,h-54,w,54);
        auto text=[&](const String& s,int x,int y,int width,Colour colour,bool bold=false){
            g.setFont(galmuri(bold?16.f:14.f,bold));g.setColour(colour);
            g.drawFittedText(s,x,y,width,22,Justification::centredLeft,1,.85f);
        };
        const Colour warning(0xffffa9b5);
        text("HWADDORU    " JUCE_APPLICATION_VERSION_STRING,20,11,240,studio_ui::accent,true);
        String appStatus=shown.line;
        if(shown.problem&&appStatus.length()>11)appStatus=ko("업데이트 오류");
        else if(!shown.problem&&shown.task!=State::Task::app&&act.isVisible()&&w<680)
            appStatus=shown.appReady?ko("종료할 때 적용"):ko("새 버전 있음");
        text(appStatus,224,44,w-(act.isVisible()?400:244),shown.problem?warning:secondary);
        text(ko("소리 라이브러리"),20,82,w-40,studio_ui::ink,true);
        int y=108;
        for(auto& row:rows){
            const auto info=sampleInfo21(row.id);
            const auto status=info.banks?ko("설치됨"):info.damaged?ko("복구 필요"):ko("미설치");
            const int top=y+rowHeight()/2-32;
            g.setColour(divider);g.fillRect(20,y,w-40,1);
            text(libraryTitle(row.id),20,top,w-240,studio_ui::ink,true);
            text(status,w-220,top,90,info.banks?studio_ui::accent:info.damaged?warning:secondary);
            text(row.description,20,top+22,w-152,secondary);
            text(librarySize(row.id),20,top+43,w-152,secondary);
            y+=rowHeight();
        }
        // Give the current action the full width for progress and error details.
        const bool appTask=shown.task==State::Task::app||shown.task==State::Task::check;
        const bool appDetail=appTask||(!shown.busy()&&message.isEmpty()&&shown.problem);
        auto line=appDetail?shown.line:message.isNotEmpty()?message:shown.sampleLine;
        if(shown.busy()&&shown.total){
            g.setColour(studio_ui::accent);g.fillRect(0,h-54,(int)(w*shown.done/shown.total),4);
            if(shown.task==State::Task::samples)line+="    "+String((int)(shown.done*100/shown.total))+"%";
            else line+=shown.unpacking?ko("    파일 확인 중…"):"    "+File::descriptionOfSizeInBytes(shown.done)+" / "+File::descriptionOfSizeInBytes(shown.total);
        }
        const bool failed=appDetail?shown.problem:message.isEmpty()&&shown.sampleProblem;
        g.setColour(failed?warning:secondary);
        g.setFont(galmuri(14.f));
        if(line.isNotEmpty())g.drawFittedText(line,20,h-49,w-(shown.busy()?122:40),44,Justification::centredLeft,2);
    }
};
}
Component* makePanel(Studio& studio){return new Panel(studio);}
