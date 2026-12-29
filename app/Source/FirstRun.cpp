#include "FirstRun.h"
#include "Update.h"
#include "Help.h"
#include "Language.h"
#include "SetupScan.h"
#include "RequiredSetup.h"
#include "Appearance.h"
#include "PluginDiagnostics.h"
#include "HwaddoruFonts.h"

namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
String ko(const char* s) { return String::fromUTF8(s); }
struct SetupPanel final : Component, private Timer, private ChangeListener {
    using AddOn=setup::AddOn;
    bool shows(AddOn product) const {return focus.empty()||focus.contains(product);}
    explicit SetupPanel(std::function<void(bool)> callback, setup::Selection selected)
        : ready(std::move(callback)), focus(std::move(selected)) {
        addAndMakeVisible(help);
        help.setComponentID("setupHelp");
        help.onClick=[this]{
            if(view||confirming||automatic||fetching||finishing)return;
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
        addAndMakeVisible(fami);addAndMakeVisible(famiTerms);
        fami.onClick=[this] { acquire(setup::AddOn::famisynth); };
        for (auto* b : {&claim,&installer,&kh,&details,&super,&ott,&terms,&xfer,&folder,&scan,&proceed})
            addAndMakeVisible(b);
        folder.setTooltip(ko("사용자 지정 VST3 폴더"));
        if(focus.empty()){
            addAndMakeVisible(vcsl);
            vcsl.setComponentID("setupVCSL");
            vcsl.onClick=[this]{
                if(!observing||view||confirming||finishing)return;
                syncLibrary();
                if(installingVCSL())update::service().cancel();
                else if(vcslMissing&&!download.busy())requestLibrary();
            };
        }
        addAndMakeVisible(install);
        install.setComponentID("setupRecommended");
        kh.onClick=[this]{
            if(!scanning&&!fetching&&!automatic&&!confirming&&!finishing&&!summary.missing.isEmpty())
                showConsent(true,true);
        };
        install.onClick=[this]{
            if(watch.running()){
                endAutomatic();
                if(!scanning)message=ko("자동 확인 중지 · 설치 후 ‘다시 확인’");
                reflect();return;
            }
            if(view||confirming||scanning||fetching||automatic||finishing)return;
            if(!focus.empty()){
                if(!setup::InstallPlan::focused(summary,focus).empty())showConsent(true);
                return;
            }
            // Only the explicit beginner action installs all five products.
            // Never expand a project's missing plug-in request to include samples.
            if(observing)syncLibrary();
            if(!canStartBundle()){reflect();return;}
            plan=setup::InstallPlan::recommended(summary,hasFami);
            if(vcslMissing&&!installingVCSL())requestLibrary();
            if(!plan.empty())startRecommended();
            reflect();
        };
        for(auto* b:{&agree,&decline,&readTerms,&readLicence})addChildComponent(b);
        agree.setComponentID("setupAgree");
        decline.setComponentID("setupDecline");
        agree.setColour(TextButton::buttonColourId,accent);
        agree.setColour(TextButton::textColourOffId,bg);
        agree.onClick=[this]{
            if(!confirming)return;
            showConsent(false);
            startRecommended();
        };
        decline.onClick=[this]{showConsent(false);};
        readTerms.onClick=[] {URL("https://valhalladsp.com/policies/").launchInDefaultBrowser();};
        readLicence.onClick=[] {URL("https://kilohearts.com/resources/media_static/documents/eula.pdf").launchInDefaultBrowser();};
        claim.onClick=[] { URL("https://kilohearts.com/products/kilohearts_essentials").launchInDefaultBrowser(); };
        installer.onClick=[] { URL("https://kilohearts.com/download").launchInDefaultBrowser(); };
        terms.onClick=[] { URL("https://valhalladsp.com/policies/").launchInDefaultBrowser(); };
        xfer.onClick=[] { URL("https://xferrecords.com/freeware").launchInDefaultBrowser(); };
        famiTerms.onClick=[] { URL("https://mu-station.chillout.jp/plugins/FAMISYNTH-II/index.html").launchInDefaultBrowser(); };
        details.onClick=[this] {
            auto lines=ko("Essentials   ")+String(summary.found.size())+" / 34";
            if(!summary.found.isEmpty())lines<<ko("\n\n확인됨\n")<<summary.found.joinIntoString(", ");
            if(!summary.missing.isEmpty())lines<<ko("\n\n미설치\n")<<summary.missing.joinIntoString(", ");
            if(!problems.isEmpty())lines<<ko("\n\n점검 필요\n")<<problems.joinIntoString("\n",0,10);
            notice(MessageBoxIconType::InfoIcon,ko("플러그인 확인 결과"),lines,ko("닫기"),this);
        };
        super.onClick=[this] { acquire(setup::AddOn::supermassive); };
        ott.onClick=[this] { acquire(setup::AddOn::ott); };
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
        scan.onClick=[this] {
            if(scanning){
                worker.stop();scanning=false;endAutomatic();
                setup::load(plugins);
                summary=setup::status(plugins);
                message=ko("확인 중지");
                reflect();
            }else if(!automatic||watch.running())beginScan(watch.running());
        };
        proceed.setButtonText(ko("적용하고 닫기"));
        proceed.onClick=[this]{saveAndContinue();};
        setSize(780,focus.empty()?664:jmax(540,258+84*(int)focus.size()));
    }
    ~SetupPanel() override {
        if(observing)update::service().removeChangeListener(this);
    }
    void observeLibrary(){
        if(!focus.empty())return;
        observing=true;
        update::service().addChangeListener(this);
        syncLibrary();
    }
    bool installingVCSL()const{
        return download.task==update::State::Task::samples&&download.library=="vcsl";
    }
    bool canStartBundle()const{
        if(vcslMissing&&!installingVCSL())return !download.busy();
        return !setup::InstallPlan::recommended(summary,hasFami).empty();
    }
    void syncLibrary(){
        download=update::service().state();
        if(!installingVCSL())vcslMissing=update::samplesMissing("vcsl");
    }
    void changeListenerCallback(ChangeBroadcaster*)override{
        syncLibrary();
        reflect();
    }
    String libraryDetail()const{
        if(installingVCSL()){
            String text=download.sampleLine.isEmpty()?ko("설치 준비 중…"):download.sampleLine;
            if(download.total>0)text<<"   "<<String((int)(100.0*download.done/download.total))<<"%";
            return text;
        }
        if(vcslMissing&&download.library=="vcsl"&&download.sampleProblem)return download.sampleLine;
        if(vcslMissing&&download.busy())return ko("다른 다운로드 진행 중");
        return vcslMissing?ko("183개 음색  ·  ")+update::sampleSize("vcsl"):ko("183개 음색");
    }
    void saveAndContinue(){
        if(view||confirming||scanning||fetching||automatic||finishing)return;
        KnownPluginList saved;
        if(!setup::save(plugins)||!setup::load(saved)){
            message=ko("확인 결과를 저장하지 못했습니다. 폴더 권한과 VST3 경로를 확인해 주세요.");
            reflect();return;
        }
        finishing=true;
        reflect();
        MessageManager::callAsync([safe=SafePointer<SetupPanel>(this),callback=ready]{if(safe&&callback)callback(true);});
    }
    void showConsent(bool on,bool onlyKilo=false){
        if(on){
            plan=setup::InstallPlan::focused(summary,onlyKilo?setup::Selection{AddOn::essentials}:focus);
            if(plan.empty())return;
        }
        confirming=on;
        agree.setButtonText(plan.supermassive?ko("동의하고 설치"):ko("설치기 열기"));
        for(auto* c:getChildren())c->setVisible(!on);
        reflect();
        if(isShowing())(on?decline:install.isVisible()?install:kh).grabKeyboardFocus();
    }
    void startRecommended(){
        if(plan.empty()||automatic||view||fetching||scanning||finishing)return;
        savedSuper=summary.supermassive;savedOtt=summary.ott;
        savedFami=hasFami;savedEffects=summary.found.size();
        automatic=true;
        errors.clear();failedProducts.clear();
        // The vendor installer runs independently. Serialise the direct installs:
        // two effects share PrivatePlugins and a helper owns its token until poll().
        khStatus=plan.essentials?(startTask(AddOn::essentials)?-1:1):0;
        direct=plan.localJobs();currentJob=0;
        startNext();
        message=ko("플러그인 설치 준비 중…");
        reflect();
        startTimer(250);
    }
    void startNext(){
        while(currentJob<direct.size()){
            const auto item=direct[currentJob];
            if(startTask(item))return;
            failedProducts.insert(item);
            errors.add(failure(brand(item),1));
            ++currentJob;
        }
    }
    void endAutomatic(){
        watch.stop();automatic=false;
        if(!scanning)stopTimer();
    }
    static String failure(const String& name,int code){
        if(code==2)return name+ko(" 다운로드 실패");
        if(code==3||code==5)return name+ko(" 파일 검증 실패");
        if(code==6)return name+ko(" 기존 파일 충돌");
        if(code==8)return name+ko(" 임시 파일 정리 실패");
        return name+ko(" 설치 도구 실행 실패");
    }
    bool jobsFinished(){
        if(khStatus<0)khStatus=pollTask(AddOn::essentials);
        if(currentJob<direct.size()){
            const auto item=direct[currentJob];
            const int code=pollTask(item);
            if(code>=0){
                if(code){
                    errors.add(failure(brand(item),code));
                    failedProducts.insert(item);
                }
                ++currentJob;
                startNext();
            }
        }
        if(currentJob<direct.size()){
            message=brand(direct[currentJob])+ko(" 설치 중   ")+String((int)currentJob+1)+" / "+String((int)direct.size());
        }else if(khStatus<0){
            message=ko("Kilohearts Installer 확인 중…");
        }else{
            if(khStatus)errors.add(failure("Kilohearts",khStatus));
            return true;
        }
        repaint();return false;
    }
    void pollRecommended(){
        if(!jobsFinished())return;
        if(plan.essentials&&khStatus==0)watch.start(Time::getMillisecondCounterHiRes());
        beginScan(true);
    }
    void checkInstalled(){
        // A helper can return success for a pre-existing but incomplete folder.
        // Verify the final file / scanner result before showing success.
        for(const auto product:direct){
            const auto issue=brand(product)+ko(" 설치 확인 실패");
            const bool found=product==AddOn::famisynth?hasFami:
                             product==AddOn::ott?summary.ott:summary.supermassive;
            if(found)errors.removeString(issue);
            else if(!failedProducts.contains(product))errors.addIfNotAlreadyThere(issue);
        }
    }
    bool registrationsChanged()const{
        return (plan.supermassive&&summary.supermassive&&!savedSuper)||
               (plan.ott&&summary.ott&&!savedOtt)||
               (plan.essentials&&summary.found.size()>savedEffects);
    }
    void beginScan(bool keepRun=false) {
        if(fetching||view||confirming||finishing)return;
        if(!keepRun){endAutomatic();errors.clear();}
        worker.stop();problems.clear();
        hasFami=setup::famisynthInstalled();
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
    static String brand(setup::AddOn kind){
        return kind==setup::AddOn::famisynth?"FAMISYNTH-II":kind==setup::AddOn::ott?"Xfer OTT":"ValhallaSupermassive";
    }
    void acquire(setup::AddOn kind) {
        if(scanning || fetching || automatic || confirming) return;
        const bool isFami=kind==setup::AddOn::famisynth,isOtt=kind==setup::AddOn::ott;
       #if JUCE_WINDOWS
        const String method=ko(isFami?"제작사 mu-station에서 직접 받아 파일을 확인한 뒤 화또루 폴더에 저장합니다."
                               :isOtt?"제작사 설치 파일과 7-Zip 26.06을 각 공식 주소에서 받아 확인하고, VST3만 꺼내 화또루 전용 폴더에 저장합니다."
                                     :"제작사 설치 파일과 innoextract 1.9를 각 공식 주소에서 받아 확인하고, VST3만 꺼내 화또루 전용 폴더에 저장합니다.");
       #else
        const String method=ko(isFami?"제작사 mu-station에서 직접 받아 파일을 확인한 뒤 화또루 전용 폴더에 저장합니다."
                                     :"제작사에서 직접 받아 서명을 확인한 뒤 화또루 전용 폴더에 저장합니다.");
       #endif
        const String info=method+"\n\n"+(isFami?setup::famisynthFolder():setup::privateFolder()).getFullPathName()
            + ko("\n\n개인 사용 전용입니다. 이 폴더는 다른 사람에게 보내지 마세요.\n제작사의 사용 조건을 확인했고 동의하시나요?");
        const String page=isFami?"https://mu-station.chillout.jp/plugins/FAMISYNTH-II/index.html"
                         :isOtt?"https://xferrecords.com/freeware":"https://valhalladsp.com/policies/";
        auto options=MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon).withTitle(brand(kind))
            .withMessage(info).withAssociatedComponent(this).withButton(ko("동의하고 받기")).withButton(ko("사용 조건 보기")).withButton(ko("취소"));
        AlertWindow::showAsync(options,[safe=SafePointer<SetupPanel>(this),kind,page](int code) {
            if(!safe || safe->view || safe->finishing || safe->scanning || safe->fetching || safe->automatic || safe->confirming)return;
            if(code==1)safe->startDownload(kind);
            if(code==2){URL(page).launchInDefaultBrowser();safe->acquire(kind);}
        });
    }
    void startDownload(setup::AddOn kind) {
        if(!extraJob.start(kind)) {
            message=ko("설치 도구를 열 수 없습니다. 앱의 설치 파일을 확인해 주세요.");
            repaint(); return;
        }
        fetching=true;
        message=brand(kind)+ko(" 다운로드 및 파일 확인 중…");
        reflect();
        startTimer(350);
    }
    void timerCallback() override {
        if(automatic&&!scanning){
            if(!watch.running()){pollRecommended();return;}
            const auto event=watch.poll(Time::getMillisecondCounterHiRes(),setup::essentialsStamp());
            if(event==setup::InstallWatch::Event::scan)beginScan(true);
            if(event==setup::InstallWatch::Event::expired){
                endAutomatic();
                message=ko("자동 확인 시간 초과 · 설치 후 ‘다시 확인’");
                reflect();
            }
            return;
        }
        if(fetching) {
            const int code=extraJob.poll();
            if(code<0)return;
            fetching=false;
            stopTimer();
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
            // Keep registrations from a previous good scan when a worker
            // times out. The cache reader checks the file and binary stamp.
            setup::load(plugins);
            summary=setup::status(plugins);
            if(afterInstall)checkInstalled();
            // Save verified VST3s even while Kilohearts waits for sign-in. FAMISYNTH-II
            // uses its own instrument folder and only needs a browser refresh.
            const bool persist=afterInstall&&focus.empty()&&registrationsChanged();
            const bool refreshFami=afterInstall&&plan.famisynth&&hasFami&&!savedFami;
            if(automatic&&watch.running()&&!summary.missing.isEmpty()){
                message=ko("Kilohearts Installer → VST3 → Install   ·   설치 확인 중…");
                if(!errors.isEmpty())message=errors.joinIntoString(" · ")+ko("   ·   Kilohearts 설치 확인 중…");
                startTimer(2200);
            }else{
                endAutomatic();
                message=afterInstall?ko("플러그인 확인 완료"):String();
                if(!problems.isEmpty())message=ko("확인 실패 ")+String(problems.size())+ko("개   ·   ‘플러그인 점검’에서 확인하세요.");
                if(!errors.isEmpty())message=errors.joinIntoString(" · ")+ko("   ·   다시 시도하거나 직접 설치하세요.");
            }
            if(persist||refreshFami){
                if(!persist||setup::save(plugins)){
                    savedSuper=summary.supermassive;savedOtt=summary.ott;savedFami=hasFami;
                    savedEffects=summary.found.size();
                    if(ready)MessageManager::callAsync([safe=SafePointer<SetupPanel>(this),callback=ready]{
                        if(safe&&!safe->finishing)callback(false);
                    });
                }else message=ko("플러그인 설정 저장 실패 · ‘적용하고 닫기’로 다시 시도하세요.");
            }
        }
        reflect();
    }
    void reflect() {
        agree.setVisible(confirming);decline.setVisible(confirming);
        readTerms.setVisible(confirming&&plan.supermassive);
        readLicence.setVisible(confirming&&plan.essentials);
        const bool idle=!scanning&&!fetching&&!automatic&&!confirming&&!finishing;
        const bool showing=!confirming&&!view;
        for(auto* b:{&claim,&installer,&kh,&details})b->setVisible(showing&&shows(AddOn::essentials));
        for(auto* b:{&super,&terms})b->setVisible(showing&&shows(AddOn::supermassive));
        for(auto* b:{&ott,&xfer})b->setVisible(showing&&shows(AddOn::ott));
        for(auto* b:{&fami,&famiTerms})b->setVisible(showing&&shows(AddOn::famisynth));
        for(auto* b:{&folder,&details,&check}) b->setEnabled(idle);
        scan.setButtonText(scanning?ko("확인 중지"):ko("다시 확인"));
        scan.setEnabled(idle||watch.running()||scanning);
        help.setEnabled(!automatic&&!confirming&&!finishing&&!fetching);
        const bool full=focus.empty(),running=installingVCSL();
        const bool canInstall=idle&&(full?canStartBundle():!setup::InstallPlan::focused(summary,focus).empty());
        const bool showGroup=shows(AddOn::essentials)&&shows(AddOn::supermassive);
        install.setVisible(showing&&(showGroup||automatic));
        const bool pluginsReady=full?setup::InstallPlan::recommended(summary,hasFami).empty():
                                       setup::InstallPlan::focused(summary,focus).empty();
        const bool complete=pluginsReady&&(!full||!vcslMissing);
        install.setButtonText(watch.running()?ko("설치 확인 중지"):automatic?ko("설치 중…"):
            running&&pluginsReady?ko("VCSL 설치 중…"):!scanning&&complete?ko("추천 항목 설치됨"):
            full?ko("모두 설치"):ko("추천 플러그인 설치"));
        install.setEnabled(canInstall||watch.running());
        install.setColour(TextButton::buttonColourId,canInstall?accent:panel);
        install.setColour(TextButton::textColourOffId,canInstall?bg:ink);
        if(full){
            vcsl.setVisible(showing);
            vcsl.setEnabled(!finishing&&(running||(vcslMissing&&!download.busy())));
            vcsl.setButtonText(running?ko("설치 중지"):!vcslMissing?ko("설치됨"):
                download.library=="vcsl"&&download.sampleProblem?ko("다시 시도"):ko("설치"));
            vcsl.setTooltip(libraryDetail());
        }
        kh.setEnabled(idle&&!summary.missing.isEmpty());
        kh.setButtonText(summary.missing.isEmpty()?ko("연결됨"):ko("설치 도구 열기"));
        proceed.setEnabled(idle);
        proceed.setColour(TextButton::buttonColourId,idle&&!canInstall?accent:panel);
        proceed.setColour(TextButton::textColourOffId,idle&&!canInstall?bg:ink);
        fami.setButtonText(hasFami?ko("연결됨"):ko("설치"));
        fami.setEnabled(idle&&!hasFami);
        super.setEnabled(idle && !summary.supermassive);
        ott.setEnabled(idle && !summary.ott);
        super.setButtonText(summary.supermassive?ko("연결됨"):ko("설치"));
        ott.setButtonText(summary.ott?ko("연결됨"):ko("설치"));
        repaint();
    }
    bool keyPressed(const KeyPress& k)override{
        if(confirming&&k==KeyPress::escapeKey){showConsent(false);return true;}
        if(!view&&!confirming&&!automatic&&!fetching&&!finishing&&k.getKeyCode()==KeyPress::F1Key){help.triggerClick();return true;}
        return false;
    }
    void resized() override {
        help.setBounds(getWidth()-272,26,112,30);
        int r=getWidth()-42;
        install.setBounds(getWidth()-268,71,240,38);
        decline.setBounds(r-288,460,105,38);
        agree.setBounds(r-172,460,172,38);
        readLicence.setBounds(r-150,192,132,34);
        readTerms.setBounds(r-150,314,132,34);
        int y=122;
        if(focus.empty()){vcsl.setBounds(r-138,y+19,138,32);y+=78;}
        if(shows(AddOn::essentials)){
            details.setBounds(r-64,y+10,64,30);
            claim.setBounds(r-202,y+10,130,30);
            installer.setBounds(r-270,y+48,124,32);
            kh.setBounds(r-138,y+48,138,32);
            y+=98;
        }
        if(shows(AddOn::supermassive)){
            terms.setBounds(r-234,y+20,88,32);
            super.setBounds(r-138,y+20,138,32);
            y+=80;
        }
        if(shows(AddOn::ott)){
            xfer.setBounds(r-234,y+18,88,32);
            ott.setBounds(r-138,y+18,138,32);
            y+=76;
        }
        if(shows(AddOn::famisynth)){
            famiTerms.setBounds(r-234,y+18,88,32);
            fami.setBounds(r-138,y+18,138,32);
        }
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
            g.setColour(c); g.setFont(galmuri((float)size,bold));
            g.drawText(caption,x,y,width,24,align);
        };
        static auto logo=ImageCache::getFromMemory(HwaddoruFonts::hwaddorulogo_png,HwaddoruFonts::hwaddorulogo_pngSize);
        g.setImageResamplingQuality(Graphics::lowResamplingQuality);g.drawImage(logo,{24,18,48,48});
        label("HWADDORU",84,30,220,18,ink,true);
        if(confirming){
            label(ko("추천 플러그인 설치"),28,82,w-56,22,ink,true);
            label(ko("이미 연결한 항목은 건너뜁니다. 설치 파일은 각 제작사에서 직접 받습니다."),28,115,w-56,14,muted);
            auto section=[&](int y,const String& title,const String& line1,const String& line2){
                g.setColour(panel);g.fillRoundedRectangle(28.f,(float)y,(float)w-56,110.f,6.f);
                label(title,50,y+13,w-265,17,ink,true);
                label(line1,50,y+44,w-246,14,ink);
                label(line2,50,y+70,w-100,14,muted);
            };
            if(plan.essentials)section(160,"Kilohearts Essentials",
                    ko("공식 Installer에서 약관에 동의하고 본인 계정으로 인증하세요."),
                    ko("설치 형식을 물으면 VST3를 선택하고 Install을 누르세요."));
            if(plan.supermassive)section(282,"ValhallaSupermassive",
                    ko("사용 조건에 동의하면 제작사에서 VST3를 받습니다."),
                   #if JUCE_WINDOWS
                    ko("파일 검증 후 innoextract로 화또루 전용 폴더에 설치합니다. 이 폴더를 공유하지 마세요."));
                   #else
                    ko("제작사 서명을 확인해 화또루 전용 폴더에 설치합니다. 이 폴더를 공유하지 마세요."));
                   #endif
            return;
        }
        if(focus.empty()&&!scanning){
            const int installed=(int)summary.missing.isEmpty()+summary.supermassive+summary.ott+hasFami+!vcslMissing;
            label(ko("설치됨 ")+String(installed)+" / 5",w-150,27,122,14,muted,false,Justification::centredRight);
        }
        label(focus.empty()?ko("추천 설정"):ko("플러그인 설치"),28,78,180,21,ink,true);
        if(focus.empty()&&!scanning&&(!summary.supermassive||!summary.ott||!hasFami))
            label(ko("‘모두 설치’ 시 각 제품의 사용 조건에 동의"),155,79,w-440,14,muted,false,Justification::centredRight);
        auto card=[&](int y,int h,String kind,String name,bool done) {
            g.setColour(panel);g.fillRoundedRectangle(28.f,(float)y,(float)(w-56),(float)h,6.f);
            g.setColour(done?accent:line);g.fillRect(28,y+12,3,h-24);
            label(kind,46,y+9,56,13,done?accent:muted,true);
            label(name,106,y+9,w-390,17,ink,true);
        };
        int y=122;
        if(focus.empty()){
            card(y,70,ko("음원"),"VCSL",!vcslMissing);
            label(libraryDetail(),106,y+37,w-306,14,installingVCSL()?accent:
                  vcslMissing&&download.library=="vcsl"&&download.sampleProblem?warning:muted);
            y+=78;
        }
        if(shows(AddOn::essentials)){
            card(y,90,ko("효과"),"Kilohearts Essentials",summary.missing.isEmpty());
            label(ko("이펙트 번들  ·  ")+String(summary.found.size())+" / 34",106,y+35,w-440,14,muted);
            if(!summary.missing.isEmpty())label(ko("제작사 로그인 및 설치 확인 필요"),106,y+57,w-440,14,muted);
            y+=98;
        }
        if(shows(AddOn::supermassive)){
            card(y,72,ko("효과"),"ValhallaSupermassive",summary.supermassive);
            label(ko("Reverb · Delay"),106,y+38,w-406,14,muted);
            y+=80;
        }
        if(shows(AddOn::ott)){
            card(y,68,ko("효과"),"Xfer OTT",summary.ott);
            label("Multiband Compressor",106,y+35,w-406,14,muted);
            y+=76;
        }
        if(shows(AddOn::famisynth)){
            card(y,68,ko("악기"),"FAMISYNTH-II",hasFami);
           #if JUCE_MAC
            label(ko("8-bit Synthesizer  ·  Rosetta 필요"),106,y+35,w-406,14,muted);
           #else
            label("8-bit Synthesizer",106,y+35,w-406,14,muted);
           #endif
        }
        g.setFont(galmuri(14));g.setColour(scanning||fetching?accent:errors.isEmpty()?ink:warning);
        g.drawFittedText(message,28,getHeight()-136,w-56,50,Justification::centredLeft,2);
        g.setColour(line);g.drawHorizontalLine(getHeight()-82,28.f,(float)w-28.f);
        if(!scanning){
            const bool builtIn=summary.vial&&summary.monginst;
            const auto status=builtIn?ko("내장  Vial  /  Monginst"):
                !summary.vial&&!summary.monginst?ko("내장 악기 확인 필요"):
                String(summary.vial?"Monginst":"Vial")+ko(" 확인 필요");
            label(status,273,getHeight()-54,w-612,13,builtIn?muted:warning,false,Justification::centred);
        }
    }
    TextButton vcsl;
    update::State download;
    bool observing=false,vcslMissing=true,savedSuper=false,savedOtt=false,savedFami=false;
    int savedEffects=0;
    std::function<void()> requestLibrary=[this]{
        if(!update::service().fetchSamples("vcsl"))message=ko("VCSL 시작 실패 · 다시 시도하세요.");
        syncLibrary();reflect();
    };
    setup::InstallPlan plan;
    std::vector<AddOn> direct;
    size_t currentJob=0;
    setup::Selection failedProducts;
    std::function<bool(AddOn)> startTask=[this](AddOn item){
        return (item==AddOn::essentials?khJob:extraJob).start(item);
    };
    std::function<int(AddOn)> pollTask=[this](AddOn item){
        return (item==AddOn::essentials?khJob:extraJob).poll();
    };
    TextButton install,agree{ko("동의하고 설치")},decline{ko("취소")};
    TextButton readTerms{ko("사용 조건")},readLicence{ko("사용 약관")};
    setup::AddOnTask khJob,extraJob;
    setup::InstallWatch watch;
    bool hasFami=false,confirming=false,automatic=false,finishing=false;
    int khStatus=0;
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
    std::function<void(bool)> ready;
    const setup::Selection focus;
    std::unique_ptr<FileChooser> chooser;
    TextButton kh,claim{ko("Essentials 받기")},installer{ko("공식 사이트")},details{ko("목록")};
    TextButton super,ott,terms{ko("사용 조건")},xfer{ko("사용 조건")},famiTerms{ko("사용 조건")},folder{ko("폴더 선택")},scan{ko("다시 확인")},proceed;
};
}
bool verifySetupPanel(){
    using setup::AddOn;
    // No window, scanner, user cache or network. Exercise the same controls
    // as a fresh user, including declining consent and a partial install.
    SetupPanel all({},{});
    all.summary=setup::status(all.plugins);
    all.reflect();
    if(all.install.getButtonText()!=ko("모두 설치")||!all.proceed.isEnabled()||!all.install.isEnabled()||!all.kh.isEnabled()||
       !all.super.isEnabled()||!all.ott.isEnabled()||!all.fami.isEnabled())return false;
    all.kh.onClick();
    if(!all.confirming||!all.plan.essentials||all.plan.supermassive||!all.readLicence.isVisible()||
       all.readTerms.isVisible()||all.proceed.isVisible())return false;
    all.decline.onClick();
    if(!all.proceed.isVisible()||!all.proceed.isEnabled()||all.automatic||all.fetching)return false;
    int libraries=0;
    all.requestLibrary=[&]{++libraries;};
    std::vector<AddOn> started;
    all.startTask=[&](AddOn item){started.push_back(item);return true;};
    all.pollTask=[](AddOn){return 0;};
    auto drain=[&]{
        for(int n=0;n<5;++n)if(all.jobsFinished()){all.endAutomatic();return true;}
        return false;
    };
    // All 32 installation states, exercising the actual sequencer with inert jobs.
    for(int present=0;present<32;++present){
        all.summary=setup::status(all.plugins);
        all.vcslMissing=!(present&1);
        if(present&2){all.summary.found=all.summary.missing;all.summary.missing.clear();}
        all.summary.supermassive=(present&4)!=0;
        all.summary.ott=(present&8)!=0;
        all.hasFami=(present&16)!=0;
        std::vector<AddOn> expected;
        if(!(present&2))expected.push_back(AddOn::essentials);
        if(!(present&4))expected.push_back(AddOn::supermassive);
        if(!(present&8))expected.push_back(AddOn::ott);
        if(!(present&16))expected.push_back(AddOn::famisynth);
        all.reflect();libraries=0;started.clear();
        if(!all.vcsl.isVisible()||!all.famiTerms.isVisible()||all.install.isEnabled()!=(present!=31))return false;
        all.install.onClick();
        if(all.confirming||libraries!=!(present&1)||all.automatic!=!expected.empty())return false;
        if(all.automatic){
            all.install.onClick(); // extra clicks cannot start duplicate installs
            if(!drain()||!all.errors.isEmpty())return false;
        }
        if(started!=expected||libraries!=!(present&1))return false;
        if(present==23){
            all.summary.ott=true;
            if(!all.registrationsChanged())return false;
        }
    }
    // A failed launch and a download error must not suppress later jobs.
    all.summary=setup::status(all.plugins);all.hasFami=false;started.clear();
    all.startTask=[&](AddOn item){started.push_back(item);return item!=AddOn::supermassive;};
    all.pollTask=[](AddOn item){return item==AddOn::ott?2:0;};
    all.install.onClick();
    if(!drain()||started!=std::vector<AddOn>{AddOn::essentials,AddOn::supermassive,AddOn::ott,AddOn::famisynth}||
       all.errors.size()!=2||libraries)return false;
    all.checkInstalled();
    if(all.errors.size()!=3||!all.errors[2].contains("FAMISYNTH-II"))return false;
    all.hasFami=true;all.checkInstalled();
    if(all.errors.size()!=2)return false;
    all.summary.found=all.summary.missing;all.summary.missing.clear();
    all.summary.supermassive=all.summary.ott=true;all.errors.clear();
    all.vcslMissing=true;all.download.task=update::State::Task::samples;all.download.library="vsco2";
    all.reflect();all.install.onClick();
    if(libraries||all.install.isEnabled()||all.vcsl.isEnabled())return false;
    all.download.library="vcsl";all.download.done=12;all.download.total=48;
    all.reflect();all.install.onClick();
    if(libraries||all.install.isEnabled()||!all.vcsl.isEnabled()||!all.libraryDetail().contains("25%"))return false;
    all.fetching=true;all.reflect();all.help.onClick();
    if(all.view||all.help.isEnabled())return false;
    all.fetching=false;all.download={};all.summary.ott=true;all.hasFami=true;
    all.reflect();
    if(!all.proceed.isEnabled()||!all.install.isEnabled()||all.ott.isEnabled()||all.fami.isEnabled())return false;
    SetupPanel selected({},{AddOn::essentials,AddOn::supermassive});
    selected.summary=setup::status(selected.plugins);
    selected.reflect();
    selected.requestLibrary=[&]{++libraries;};
    selected.install.onClick();
    if(!selected.confirming||!selected.plan.essentials||!selected.plan.supermassive||selected.plan.ott||selected.plan.famisynth||
       !selected.readTerms.isVisible()||!selected.readLicence.isVisible()||libraries)return false;
    selected.decline.onClick();
    if(selected.confirming||selected.automatic||selected.vcsl.isVisible())return false;
    SetupPanel focused({},{AddOn::ott});
    focused.summary=setup::status(focused.plugins);
    focused.reflect();
    return !focused.vcsl.isVisible()&&focused.ott.isVisible()&&focused.ott.isEnabled()&&focused.proceed.isEnabled()&&
           !focused.install.isVisible()&&!focused.kh.isVisible()&&!focused.super.isVisible()&&!focused.fami.isVisible();
}
Component* makeFirstRun(std::function<void(bool)> ready,setup::Selection focus) {
    // Keep the established pixel layout. At high display scales the viewport
    // makes every control, including consent and Apply, reachable by scrolling.
    auto* panel=new SetupPanel(std::move(ready),std::move(focus));
    panel->observeLibrary();
    panel->beginScan();
    auto* view=new Viewport();
    view->setViewedComponent(panel,true);
    view->setScrollBarsShown(true,true);
    auto size=panel->getLocalBounds();
    if(auto* screen=Desktop::getInstance().getDisplays().getPrimaryDisplay()){
        const auto area=screen->userBounds.toNearestInt().reduced(12,34);
        size=size.getIntersection(area.withZeroOrigin());
    }
    view->setSize(size.getWidth(),size.getHeight());
    return view;
}
}
