#include "FirstRun.h"
#include "Help.h"
#include "Language.h"
#include "SetupScan.h"
#include "RequiredSetup.h"
#include "Appearance.h"
#include "PluginDiagnostics.h"
#include "HwaddoruFonts.h"
#include "Fami.h"

namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
String ko(const char* s) { return String::fromUTF8(s); }
struct SetupPanel final : Component, private Timer {
    explicit SetupPanel(std::function<void()> callback, bool initial)
        : ready(std::move(callback)), first(initial) {
        addAndMakeVisible(help);
        help.setComponentID("setupHelp");
        help.onClick=[this]{
            if(view||confirming||automatic)return;
            auto back=[safe=SafePointer<SetupPanel>(this)]{
                MessageManager::callAsync([safe]{
                    if(!safe)return;
                    safe->view.reset();
                    for(auto* c:safe->getChildren())c->setVisible(true);
                    safe->reflect();
                    if(safe->isShowing())safe->help.grabKeyboardFocus();
                });
            };
            view.reset(makeHelp(back,{},true));
            for(auto* c:getChildren())c->setVisible(false);
            addAndMakeVisible(*view);view->setBounds(getLocalBounds());view->toFront(isShowing());
        };
        addAndMakeVisible(check);
        check.setComponentID("setupDiagnostics");
        check.onClick=[this]{
            if(fetching||scanning||view||automatic||confirming)return;
            view.reset(diagnostics::makePluginPanel(plugins,[safe=SafePointer<SetupPanel>(this)]{
                if(safe){safe->view.reset();for(auto* c:safe->getChildren())c->setVisible(true);safe->reflect();if(safe->isShowing())safe->check.grabKeyboardFocus();}
            }));
            for(auto* c:getChildren())c->setVisible(false);
            addAndMakeVisible(*view);
            view->setBounds(getLocalBounds());
            view->toFront(isShowing());
        };
        addAndMakeVisible(fami);
        fami.onClick=[this] {
           #if JUCE_WINDOWS
            auto script=File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("FAMISYNTH-II.cmd");
            message=script.existsAsFile() && script.startAsProcess()
                  ? ko("FAMISYNTH-II 준비가 끝나면 ‘다시 확인’을 눌러 주세요.")
                  : ko("압축을 푼 폴더에서 FAMISYNTH-II.cmd를 여세요.");
            repaint();
           #else
            acquire(Extra::fami);
           #endif
        };
        for (auto* b : {&claim,&installer,&details,&super,&ott,&terms,&xfer,&folder,&scan,&proceed})
            addAndMakeVisible(b);
        addAndMakeVisible(install);
        install.setComponentID("setupRequired");
        install.onClick=[this]{
            if(watch.running()){
                endAutomatic();
                if(!scanning)message=ko("자동 확인을 멈췄습니다. 설치 후 ‘다시 확인’을 누르세요.");
                reflect();return;
            }
            if(view||confirming||scanning||fetching||automatic||finishing||summary.complete())return;
            showConsent(true);
        };
        for(auto* b:{&agree,&decline,&readTerms,&readLicence})addChildComponent(b);
        agree.setComponentID("setupAgree");
        decline.setComponentID("setupDecline");
        agree.setColour(TextButton::buttonColourId,accent);
        agree.setColour(TextButton::textColourOffId,bg);
        agree.onClick=[this]{
            if(!confirming)return;
            showConsent(false);
            startRequired();
        };
        decline.onClick=[this]{showConsent(false);};
        readTerms.onClick=[] {URL("https://valhalladsp.com/policies/").launchInDefaultBrowser();};
        readLicence.onClick=[] {URL("https://kilohearts.com/resources/media_static/documents/eula.pdf").launchInDefaultBrowser();};
        claim.onClick=[] { URL("https://kilohearts.com/products/kilohearts_essentials").launchInDefaultBrowser(); };
        installer.onClick=[] { URL("https://kilohearts.com/download").launchInDefaultBrowser(); };
        terms.onClick=[] { URL("https://valhalladsp.com/policies/").launchInDefaultBrowser(); };
        xfer.onClick=[] { URL("https://xferrecords.com/freeware").launchInDefaultBrowser(); };
        details.onClick=[this] {
            const auto& names = summary.missing.isEmpty() ? summary.found : summary.missing;
            String lines=names.joinIntoString(", ");
            if(!problems.isEmpty()){
                lines=problems.joinIntoString("\n",0,10)+"\n\n"+ko("Essentials   ")+String(summary.found.size())+" / 34\n"
                     +(summary.missing.isEmpty()?String():lines);
            }
            notice(MessageBoxIconType::InfoIcon,
                !problems.isEmpty()?ko("플러그인 확인 결과"):summary.missing.isEmpty()?ko("Essentials 확인 완료"):ko("아직 찾지 못한 VST3"),lines,ko("닫기"),this);
        };
        super.onClick=[this] { acquire(Extra::supermassive); };
        ott.onClick=[this] { acquire(Extra::ott); };
        folder.onClick=[this] {
            chooser=std::make_unique<FileChooser>(ko("이 컴퓨터에서 신뢰하는 VST3 폴더 선택"));
            chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                [safe=SafePointer<SetupPanel>(this)](const FileChooser& c){
                    if(safe && c.getResult().isDirectory()) {
                        const auto dir = c.getResult();
                        if(std::find(safe->locations.begin(),safe->locations.end(),dir)==safe->locations.end())
                            safe->locations.push_back(dir);
                        safe->beginScan();
                    }
                });
        };
        scan.onClick=[this] { if(!automatic||watch.running())beginScan(watch.running()); };
        proceed.setButtonText(first?ko("화또루 시작"):ko("적용"));
        proceed.onClick=[this]{saveAndContinue();};
        setSize(780,564+extraHeight);
        beginScan();
    }
    void saveAndContinue(){
        if(view||confirming||scanning||fetching||automatic||finishing||!summary.complete())return;
        KnownPluginList saved;
        if(!setup::save(plugins)||!setup::load(saved)){
            message=ko("확인 결과를 저장하지 못했습니다. 폴더 권한과 VST3 경로를 확인해 주세요.");
            reflect();return;
        }
        finishing=true;
        reflect();
        MessageManager::callAsync([safe=SafePointer<SetupPanel>(this),callback=ready]{if(safe)callback();});
    }
    void showConsent(bool on){
        confirming=on;
        agree.setButtonText(summary.supermassive?ko("설치기 열기"):ko("동의하고 설치"));
        for(auto* c:getChildren())c->setVisible(!on);
        reflect();
        if(isShowing() && (on || install.isEnabled()))(on?decline:install).grabKeyboardFocus();
    }
    void startRequired(){
        const setup::InstallPlan plan(summary);
        if(plan.empty()||automatic||view||fetching||scanning||finishing)return;
        automatic=true;
        errors.clear();
        auto launch=[](setup::RequiredTask& task,setup::Required type){
            return task.start(type)?-1:1;
        };
        khStatus=plan.essentials?launch(khJob,setup::Required::essentials):0;
        superStatus=plan.supermassive?launch(superJob,setup::Required::supermassive):0;
        requestedKilo=plan.essentials;
        message=ko("필수 플러그인을 준비하고 있습니다…");
        reflect();
        startTimer(250);
    }
    void endAutomatic(){
        watch.stop();automatic=false;
        if(!scanning)stopTimer();
    }
    static String failure(const String& name,int code){
        if(code==2)return name+ko(" 다운로드 실패");
        if(code==3||code==5)return name+ko(" 파일 검증 실패");
        if(code==6)return name+ko(" 기존 파일 충돌");
        return name+ko(" 설치 도구 실행 실패");
    }
    void pollRequired(){
        if(khStatus<0)khStatus=khJob.poll();
        if(superStatus<0)superStatus=superJob.poll();
        if(khStatus<0||superStatus<0){
            if(khStatus<0&&superStatus<0)message=ko("Kilohearts Installer와 Supermassive를 받고 있습니다…");
            else if(khStatus<0)message=ko("Kilohearts Installer를 받아 제작사 서명을 확인하고 있습니다…");
            else message=ko("ValhallaSupermassive를 전용 폴더에 설치하고 있습니다…");
            repaint();return;
        }
        if(khStatus)errors.add(failure("Kilohearts",khStatus));
        if(superStatus)errors.add(failure("Supermassive",superStatus));
        if(requestedKilo && khStatus==0)watch.start(Time::getMillisecondCounterHiRes());
        beginScan(true);
    }
    void beginScan(bool keepRun=false) {
        if(fetching||view||confirming||finishing)return;
        if(!keepRun){endAutomatic();errors.clear();}
        worker.stop();problems.clear();
        plugins.clear();
        summary=setup::status(plugins);
        queue=setup::candidates({});
        for(const auto& dir:locations)
            for(auto& f:setup::candidates(dir))
                if(std::find(queue.begin(),queue.end(),f)==queue.end())queue.push_back(f);
        next=0;
        scanning=true;
        message=ko("VST3 확인 중…");
        reflect();
        startTimer(24);
    }
    enum class Extra {supermassive,ott,fami};
    static File famiTarget() {
       #if JUCE_MAC
        return setup::privateFolder().getSiblingFile("FAMISYNTH-II");
       #else
        return File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("Instruments/FAMISYNTH-II");
       #endif
    }
    void acquire(Extra kind) {
        if(scanning || fetching || automatic || confirming) return;
       #if JUCE_WINDOWS
        const auto script=File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("PrivatePlugins.cmd");
        if(script.existsAsFile() && script.startAsProcess(kind==Extra::supermassive?"supermassive":"ott"))
            message=ko("셋업을 마친 뒤 ‘다시 확인’을 눌러 주세요.");
        else message=ko("공식 VST3를 직접 준비한 뒤 ‘폴더 선택’을 눌러 주세요.");
        repaint();
       #else
        const bool isFami=kind==Extra::fami;
        const auto brand=String(isFami?"FAMISYNTH-II":kind==Extra::supermassive?"ValhallaSupermassive":"Xfer OTT");
        const String info=ko(isFami?"제작사 mu-station에서 직접 받아 파일을 확인한 뒤 화또루 전용 폴더에 저장합니다.\n\n"
                                   :"제작사에서 직접 받아 서명을 확인한 뒤 화또루 전용 폴더에 저장합니다.\n\n")
            + (isFami?famiTarget():setup::privateFolder()).getFullPathName()
            + ko("\n\n개인 사용 전용입니다. 이 폴더는 다른 사람에게 보내지 마세요.\n제작사의 사용 조건을 확인했고 동의하시나요?");
        auto options=MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon).withTitle(brand)
            .withMessage(info).withAssociatedComponent(this).withButton(ko("동의하고 받기")).withButton(ko("취소"));
        AlertWindow::showAsync(options,[safe=SafePointer<SetupPanel>(this),kind](int code) {
            if(code==1 && safe && !safe->scanning && !safe->fetching && !safe->automatic && !safe->confirming) safe->startDownload(kind);
        });
       #endif
    }
    void startDownload(Extra kind) {
        const bool isFami=kind==Extra::fami;
        const auto script=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory()
            .getChildFile(isFami?"Resources/FAMISYNTH-II-mac.sh":"Resources/PrivatePlugins-mac.sh");
        StringArray command{"/bin/bash",script.getFullPathName()};
        if(isFami)command.add(famiTarget().getFullPathName());
        else command.addArray({kind==Extra::supermassive?"supermassive":"ott",setup::privateFolder().getFullPathName()});
        if(!script.existsAsFile() || !child.start(command,0)) {
            message=ko("설치 도구를 열 수 없습니다. 앱의 설치 파일을 확인해 주세요.");
            repaint(); return;
        }
        fetching=true;
        message=String(isFami?"FAMISYNTH-II":kind==Extra::supermassive?"ValhallaSupermassive":"OTT")+ko(" 다운로드 및 파일 확인 중…");
        reflect();
        startTimer(350);
    }
    void timerCallback() override {
        if(automatic&&!scanning){
            if(!watch.running()){pollRequired();return;}
            const auto event=watch.poll(Time::getMillisecondCounterHiRes(),setup::essentialsStamp());
            if(event==setup::InstallWatch::Event::scan)beginScan(true);
            if(event==setup::InstallWatch::Event::expired){
                endAutomatic();
                message=ko("자동 확인 시간이 지났습니다. 설치 후 ‘다시 확인’을 누르세요.");
                reflect();
            }
            return;
        }
        if(fetching) {
            if(child.isRunning())return;
            fetching=false;
            stopTimer();
            const auto code=child.getExitCode();
            if(code==0){beginScan();return;}
            switch(code) {
                case 2:message=ko("다운로드 실패 · 인터넷 연결을 확인해 주세요.");break;
                case 3:case 5:message=ko("파일을 확인할 수 없습니다. 공식 사이트에서 받은 설치 파일을 확인해 주세요.");break;
                case 6:message=ko("기존 파일이 있어 중단했습니다. 전용 폴더를 확인해 주세요.");break;
                case 8:message=ko("임시 파일 정리 실패 · 디스크 이미지를 꺼낸 뒤 다시 확인해 주세요.");break;
                default:message=ko("설치에 실패했습니다. 인터넷 연결과 설치 폴더를 확인해 주세요.");break;
            }
            reflect();return;
        }
        if(next<queue.size()) {
            const auto& file=queue[next];
            if(worker.result.status!=diagnostics::Status::running){
                worker.start(diagnostics::Task::discover,file);
                message=String((int)next+1)+" / "+String((int)queue.size())+"   "+displayText(file.getFileNameWithoutExtension())+ko(" 확인 중…");
                repaint();
            }
            if(!worker.poll())return;
            if(worker.result.completed()){
                setup::acceptScan(plugins,file,worker.result.description);
                summary=setup::status(plugins);
            }else problems.add(displayText(file.getFileNameWithoutExtension())+ko("  ·  ")+worker.result.detail);
            ++next;
        }
        if(next>=queue.size()) {
            scanning=false;
            stopTimer();
            const bool afterInstall=automatic;
            if(automatic&&summary.complete()){
                endAutomatic();saveAndContinue();return;
            }
            if(automatic&&watch.running()&&!summary.missing.isEmpty()){
                message=ko("Kilohearts Installer에서 VST3를 선택하고 Install을 누르세요. 설치되면 자동으로 확인합니다.");
                if(!errors.isEmpty())message=errors.joinIntoString(" · ")+ko("   ·   Kilohearts 설치 확인 중…");
                startTimer(2200);
            }else{
                endAutomatic();
                message=summary.complete()?ko("필수 플러그인 확인 완료"):ko("미설치 항목만 받습니다. 다른 폴더에 설치했다면 ‘폴더 선택’을 누르세요.");
                if(!problems.isEmpty())message=ko("확인 실패 ")+String(problems.size())+ko("개   ·   ‘목록’에서 자세히 보기");
                if(!summary.complete()&&!errors.isEmpty())message=errors.joinIntoString(" · ")+ko("   ·   다시 시도하거나 직접 설치하세요.");
                else if(!summary.complete()&&afterInstall)message=ko("일부 플러그인을 찾지 못했습니다. ‘목록’에서 확인하고 다시 시도하세요.");
            }
        }
        reflect();
    }
    void reflect() {
        agree.setVisible(confirming);decline.setVisible(confirming);
        readTerms.setVisible(confirming&&!summary.supermassive);
        readLicence.setVisible(confirming&&!summary.missing.isEmpty());
        const bool idle=!scanning&&!fetching&&!automatic&&!confirming&&!finishing;
        for(auto* b:{&folder,&details,&check}) b->setEnabled(idle);
        scan.setEnabled(idle || (watch.running()&&!scanning));
        help.setEnabled(!automatic&&!confirming&&!finishing);
        const auto unlocked=idle && summary.complete();
        const bool canInstall=idle&&!summary.complete();
        install.setButtonText(watch.running()?ko("설치 확인 중지"):automatic?ko("설치 중…"):
                              unlocked?ko("필수 플러그인 연결 완료"):ko("필수 플러그인 한 번에 설치"));
        install.setEnabled(canInstall||watch.running());
        install.setColour(TextButton::buttonColourId,canInstall?accent:panel);
        install.setColour(TextButton::textColourOffId,canInstall?bg:ink);
        proceed.setEnabled(unlocked);
        proceed.setColour(TextButton::buttonColourId,unlocked?accent:panel);
        proceed.setColour(TextButton::textColourOffId,unlocked?bg:ink);
       #if JUCE_MAC
        const auto hasFami=famiFolder().getChildFile("FAMISYNTH-II.component").isDirectory();
       #else
        const auto hasFami=famiTarget().getChildFile("FAMISYNTH-II.vst3").existsAsFile();
       #endif
        fami.setButtonText(hasFami?ko("연결됨"):ko("전용 폴더에 받기"));
        fami.setEnabled(idle&&!hasFami);
        super.setEnabled(idle && !summary.supermassive);
        ott.setEnabled(idle && !summary.ott);
        super.setButtonText(summary.supermassive?ko("연결됨"):ko("전용 폴더에 받기"));
        ott.setButtonText(summary.ott?ko("연결됨"):ko("전용 폴더에 받기"));
        repaint();
    }
    bool keyPressed(const KeyPress& k)override{
        if(confirming&&k==KeyPress::escapeKey){showConsent(false);return true;}
        if(!view&&!confirming&&!automatic&&k.getKeyCode()==KeyPress::F1Key){help.triggerClick();return true;}
        return false;
    }
    void resized() override {
        help.setBounds(getWidth()-272,26,112,30);
        int r=getWidth()-42;
        install.setBounds(getWidth()-268,79,240,38);
        decline.setBounds(r-288,460,105,38);
        agree.setBounds(r-172,460,172,38);
        readLicence.setBounds(r-150,192,132,34);
        readTerms.setBounds(r-150,314,132,34);
        details.setBounds(r-64,148,64,30);
        claim.setBounds(r-256,196,124,32);
        installer.setBounds(r-124,196,124,32);
        terms.setBounds(r-234,275,88,32);
        super.setBounds(r-138,275,138,32);
        xfer.setBounds(r-234,369,88,32);
        ott.setBounds(r-138,369,138,32);
        fami.setBounds(r-138,447,138,32);
        folder.setBounds(28, getHeight()-60,116,36);
        scan.setBounds(152,getHeight()-60,116,36);
        check.setBounds(getWidth()-334,getHeight()-60,122,36);
        if(view)view->setBounds(getLocalBounds());
        proceed.setBounds(getWidth()-204,getHeight()-60,176,36);
    }
    void paint(Graphics& g) override {
        g.fillAll(bg);
        if(view)return;
        int w=getWidth();
        auto label=[&](String caption,int x,int y,int width,int size,Colour c,bool bold=false,int align=Justification::centredLeft) {
            g.setColour(c); g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));
            g.drawText(caption,x,y,width,24,align);
        };
        static auto logo=ImageCache::getFromMemory(HwaddoruFonts::hwaddorulogo_png,HwaddoruFonts::hwaddorulogo_pngSize);
        g.setImageResamplingQuality(Graphics::lowResamplingQuality);g.drawImage(logo,{24,18,48,48});
        label("HWADDORU",84,17,220,18,ink,true);
        label("Created by nemong",84,39,220,13,muted);
        if(confirming){
            label(ko("필수 플러그인 설치"),28,82,w-56,22,ink,true);
            label(ko("이미 연결한 항목은 건너뜁니다. 설치 파일은 각 제작사에서 직접 받습니다."),28,115,w-56,14,muted);
            auto section=[&](int y,const String& title,bool done,const String& line1,const String& line2){
                g.setColour(panel);g.fillRoundedRectangle(28.f,(float)y,(float)w-56,110.f,6.f);
                label(title,50,y+13,w-265,17,ink,true);
                label(done?ko("이미 연결됨"):line1,50,y+44,w-246,14,done?accent:ink);
                if(!done)label(line2,50,y+70,w-100,14,muted);
            };
            section(160,"Kilohearts Essentials",summary.missing.isEmpty(),
                    ko("공식 Installer에서 약관에 동의하고 본인 계정으로 인증하세요."),
                    ko("설치 형식을 물으면 VST3를 선택하고 Install을 누르세요."));
            section(282,"ValhallaSupermassive",summary.supermassive,
                    ko("사용 조건에 동의하면 제작사에서 VST3를 받습니다."),
                   #if JUCE_WINDOWS
                    ko("파일 검증 후 innoextract로 화또루 전용 폴더에 설치합니다. 이 폴더를 공유하지 마세요."));
                   #else
                    ko("제작사 서명을 확인해 화또루 전용 폴더에 설치합니다. 이 폴더를 공유하지 마세요."));
                   #endif
            label(ko("두 항목을 모두 확인하면 설정을 저장하고 ")+(first?ko("화또루를 시작합니다."):ko("변경 사항을 적용합니다.")),28,405,w-56,14,muted);
            return;
        }
        label(ko("필수  ")+String((summary.missing.isEmpty()?1:0)+(summary.supermassive?1:0))+" / 2",w-180,27,150,15,accent,true,Justification::centredRight);
        label(first?ko("작업 환경 준비"):ko("플러그인 셋업"),28,83,230,21,ink,true);
        label(automatic?ko("설치 후 자동 확인"):summary.complete()?ko("모두 연결됐습니다."):ko("두 항목을 연결하면 준비가 끝납니다."),205,85,w-491,14,muted);
        auto card=[&](int y,int h, String kind, String name, bool done) {
            g.setColour(panel);g.fillRoundedRectangle(28.f,(float)y,(float)(w-56),(float)h,6.f);
            g.setColour(done?accent:line);g.fillRect(28,y+12,3,h-24);
            label(kind,46,y+15,56,13,done?accent:muted,true);
            label(name,106,y+15,w-390,17,ink,true);
        };
        card(136,106,ko("필수"),"Kilohearts Essentials",summary.missing.isEmpty());
        label(String(summary.found.size())+" / "+String(summary.found.size()+summary.missing.size()),w-254,151,132,15,
              summary.missing.isEmpty()?accent:muted,true,Justification::centredRight);
        label(ko("인증은 공식 Installer에서 진행합니다."),106,187,w-418,14,muted);
        label(ko("Essentials 34종 · VST3"),106,208,w-418,14,muted);
        card(250,86,ko("필수"),"ValhallaSupermassive",summary.supermassive);
        label(ko("공간감을 만드는 Delay와 Reverb"),106,294,w-406,14,muted);
        card(344,86,ko("선택"),"Xfer OTT",summary.ott);
        label(ko("세 대역의 음량을 다듬는 Compressor"),106,388,w-406,14,muted);
        g.setColour(panel);g.fillRoundedRectangle(28.f,438.f,(float)(w-56),50.f,6.f);
        label(ko("선택"),46,451,56,13,muted,true);
        label("FAMISYNTH-II",106,451,194,17,ink,true);
        label(ko("mu-station의 8bit 신스"),300,451,256,14,muted);
        label(message,28,446+extraHeight,w-56,14,scanning||fetching||summary.complete()?accent:ink);
        g.setColour(line);g.drawHorizontalLine(getHeight()-82,28.f,(float)w-28.f);
        label(ko("내장  ")+String(summary.vial?"Vial":"Vial ?")+"  /  "+(summary.monginst?"Monginst":"Monginst ?"),273,getHeight()-54,w-612,13,summary.vial&&summary.monginst?muted:warning,false,Justification::centred);
    }
    static constexpr int extraHeight=58;
    TextButton install,agree{ko("동의하고 설치")},decline{ko("취소")};
    TextButton readTerms{ko("사용 조건")},readLicence{ko("사용 약관")};
    setup::RequiredTask khJob,superJob;
    setup::InstallWatch watch;
    bool confirming=false,automatic=false,requestedKilo=false,finishing=false;
    int khStatus=0,superStatus=0;
    StringArray errors;
    TextButton fami;
    diagnostics::Worker worker;
    TextButton help{ko("도움말  F1")};
    TextButton check{ko("플러그인 점검")};
    std::unique_ptr<Component> view;
    StringArray problems;
    KnownPluginList plugins;
    setup::Summary summary;
    std::vector<File> locations,queue;
    size_t next=0;
    bool scanning=false,fetching=false;
    String message;
    std::function<void()> ready;
    const bool first;
    std::unique_ptr<FileChooser> chooser;
    ChildProcess child;
    TextButton claim{ko("Essentials 받기")},installer{ko("공식 사이트")},details{ko("목록")};
    TextButton super,ott,terms{ko("사용 조건")},xfer{ko("공식 안내")},folder{ko("폴더 선택")},scan{ko("다시 확인")},proceed;
};
}
Component* makeFirstRun(std::function<void()> ready,bool initial) {return new SetupPanel(std::move(ready),initial);}
}
