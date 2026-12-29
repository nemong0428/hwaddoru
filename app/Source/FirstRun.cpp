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
            if(view||confirming||automatic||finishing)return;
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
            if(scanning||view||automatic||confirming)return;
            view.reset(diagnostics::makePluginPanel(plugins,[safe=SafePointer<SetupPanel>(this)]{
                if(safe){safe->view.reset();for(auto* c:safe->getChildren())c->setVisible(true);safe->reflect();if(safe->isShowing())safe->check.grabKeyboardFocus();}
            }));
            for(auto* c:getChildren())c->setVisible(false);
            addAndMakeVisible(*view);
            view->setBounds(getLocalBounds());
            view->toFront(isShowing());
        };
                for (auto* b : {&claim,&installer,&kh,&details,&super,&superPage,&ott,&ottPage,&fami,&famiPage,&folder,&scan,&proceed})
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
        kh.onClick=[this]{ask({AddOn::essentials});};
        super.onClick=[this]{ask({AddOn::supermassive});};
        ott.onClick=[this]{ask({AddOn::ott});};
        fami.onClick=[this]{ask({AddOn::famisynth});};
        install.onClick=[this]{
            if(watch.running()){
                endAutomatic();
                if(!scanning)message=ko("자동 확인 중지 · 설치 후 ‘다시 확인’");
                reflect();return;
            }
            if(!focus.empty()){ask(focus);return;}
            if(!idle())return;
            // Only the explicit beginner action installs all five products.
            // Never expand a project's missing plug-in request to include samples.
            if(observing)syncLibrary();
            if(!canStartBundle()){reflect();return;}
            const bool samples=vcslMissing&&!installingVCSL();
            if(setup::InstallPlan::recommended(summary,hasFami).empty())requestLibrary();
            else ask(everything,samples);
            reflect();
        };
        for(auto* b:{&agree,&decline,&readLicence,&readSuper,&readOtt,&readFami})addChildComponent(b);
        agree.setComponentID("setupAgree");
        decline.setComponentID("setupDecline");
        agree.setColour(TextButton::buttonColourId,accent);
        agree.setColour(TextButton::textColourOffId,bg);
        agree.onClick=[this]{
            if(!confirming)return;
            const bool samples=withLibrary;
            showConsent(false);
            if(samples&&vcslMissing&&!installingVCSL())requestLibrary();
            startRecommended();
        };
        decline.onClick=[this]{showConsent(false);};
        const auto link=[](TextButton& button,const char* address){
            button.onClick=[address]{URL(address).launchInDefaultBrowser();};
        };
        link(readLicence,"https://kilohearts.com/resources/media_static/documents/eula.pdf");
        link(readSuper,"https://valhalladsp.com/policies/");
        link(claim,"https://kilohearts.com/products/kilohearts_essentials");
        link(installer,"https://kilohearts.com/download");
        link(superPage,"https://valhalladsp.com/shop/reverb/valhalla-supermassive/");
        for(auto* b:{&readOtt,&ottPage})link(*b,"https://xferrecords.com/freeware");
        for(auto* b:{&readFami,&famiPage})link(*b,"https://mu-station.chillout.jp/plugins/FAMISYNTH-II/index.html");
        details.onClick=[this] {
            auto lines=ko("Essentials   ")+String(summary.found.size())+" / 34";
            if(!summary.found.isEmpty())lines<<ko("\n\n확인됨\n")<<summary.found.joinIntoString(", ");
            if(!summary.missing.isEmpty())lines<<ko("\n\n미설치\n")<<summary.missing.joinIntoString(", ");
            if(!problems.isEmpty())lines<<ko("\n\n점검 필요\n")<<problems.joinIntoString("\n",0,10);
            notice(MessageBoxIconType::InfoIcon,ko("플러그인 확인 결과"),lines,ko("닫기"),this);
        };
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
    bool idle()const{return !view&&!confirming&&!scanning&&!automatic&&!finishing;}
    void saveAndContinue(){
        if(!idle())return;
        KnownPluginList saved;
        if(!setup::save(plugins)||!setup::load(saved)){
            message=ko("확인 결과를 저장하지 못했습니다. 폴더 권한과 VST3 경로를 확인해 주세요.");
            reflect();return;
        }
        finishing=true;
        reflect();
        MessageManager::callAsync([safe=SafePointer<SetupPanel>(this),callback=ready]{if(safe&&callback)callback(true);});
    }
    // Nothing is downloaded before this page: it names each maker and links its terms.
    void ask(const setup::Selection& items,bool samples=false){
        if(!idle())return;
        plan=setup::InstallPlan::focused(summary,hasFami,items);
        if(plan.empty())return;
        withLibrary=samples;
        showConsent(true);
    }
    void showConsent(bool on){
        confirming=on;
        if(!on)withLibrary=false;
        for(auto* c:getChildren())c->setVisible(!on);
        resized();
        reflect();
        if(isShowing())(on?decline:install.isVisible()?install:proceed).grabKeyboardFocus();
    }
    // The products on the consent page, in the order they are drawn.
    std::vector<AddOn> asked()const{
        auto items=plan.localJobs();
        if(plan.essentials)items.insert(items.begin(),AddOn::essentials);
        return items;
    }
    TextButton& termsOf(AddOn item){
        return item==AddOn::essentials?readLicence:item==AddOn::supermassive?readSuper:item==AddOn::ott?readOtt:readFami;
    }
    static constexpr int consentTop=154,consentStep=84;
    void startRecommended(){
        if(plan.empty()||!idle())return;
        savedSuper=summary.supermassive;savedOtt=summary.ott;
        savedFami=hasFami;savedEffects=summary.found.size();
        automatic=true;
        errors.clear();
        // Kilohearts downloads on its own. The others follow one another:
        // they share a task, which owns its session token until poll().
        khStatus=plan.essentials?(startTask(AddOn::essentials)?-1:1):0;
        direct=plan.localJobs();currentJob=0;
        startNext();
        message=ko("설치 파일 받는 중…");
        reflect();
        startTimer(250);
    }
    void startNext(){
        while(currentJob<direct.size()){
            const auto item=direct[currentJob];
            if(startTask(item))return;
            errors[item]=failure(brand(item),1);
            ++currentJob;
        }
    }
    void endAutomatic(){
        watch.stop();automatic=false;
        if(!scanning)stopTimer();
    }
    static String failure(const String& name,int code){
        if(code==2)return name+ko(" 다운로드 실패");
        if(code>=3&&code<=5)return name+ko(" 파일 검증 실패");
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
                if(code)errors[item]=failure(brand(item),code);
                ++currentJob;
                startNext();
            }
        }
        if(currentJob<direct.size()){
            const auto item=direct[currentJob];
            message=opening(item)?awaitingApproval(item):
                brand(item)+ko(" 받는 중   ")+String((int)currentJob+1)+" / "+String((int)direct.size());
        }else if(khStatus<0){
            message=opening(AddOn::essentials)?awaitingApproval(AddOn::essentials):ko("Kilohearts Installer 받는 중…");
        }else{
            if(khStatus)errors[AddOn::essentials]=failure("Kilohearts",khStatus);
            return true;
        }
        repaint();return false;
    }
    static String awaitingApproval(AddOn item){
        return brand(item)+ko(" 설치기 여는 중   ·   Windows 승인 창이 나오면 확인하세요.");
    }
    void pollRecommended(){
        if(!jobsFinished())return;
        if(!awaited().isEmpty())watch.start(Time::getMillisecondCounterHiRes());
        beginScan(true);
    }
    // Products whose official installer is open and whose VST3 has not appeared yet.
    StringArray awaited()const{
        StringArray names;
        for(const auto item:asked())
            if(item!=AddOn::famisynth&&!present(item)&&!errors.contains(item))names.add(brand(item));
        return names;
    }
    void checkInstalled(){
        // The helper can return success for an earlier but incomplete folder.
        if(plan.famisynth&&!errors.contains(AddOn::famisynth))
            errors[AddOn::famisynth]=brand(AddOn::famisynth)+ko(" 설치 확인 실패");
        // A product that is there needs no message, also when the user installed it by hand.
        std::erase_if(errors,[this](const auto& entry){return present(entry.first);});
    }
    bool present(AddOn item)const{
        return item==AddOn::essentials?summary.missing.isEmpty():item==AddOn::supermassive?summary.supermassive:
               item==AddOn::ott?summary.ott:hasFami;
    }
    String errorText()const{
        StringArray lines;
        for(const auto& [item,text]:errors)lines.add(text);
        return lines.joinIntoString(" · ");
    }
    String scanFailures()const{return ko("확인 실패 ")+String(problems.size())+ko("개");}
    bool registrationsChanged()const{
        return (plan.supermassive&&summary.supermassive&&!savedSuper)||
               (plan.ott&&summary.ott&&!savedOtt)||
               (plan.essentials&&summary.found.size()>savedEffects);
    }
    void beginScan(bool keepRun=false) {
        if(view||confirming||finishing)return;
        if(!keepRun){endAutomatic();errors.clear();}
        worker.stop();problems.clear();
        hasFami=setup::famisynthInstalled();
        clearResults(keepRun);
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
    // While an installer is open the rows keep their last state until the new check ends.
    void clearResults(bool keepRun){
        plugins.clear();
        if(!keepRun)summary=setup::status(plugins);
    }
    static String brand(AddOn kind){
        return kind==AddOn::essentials?"Kilohearts Essentials":kind==AddOn::famisynth?"FAMISYNTH-II":
               kind==AddOn::ott?"Xfer OTT":"ValhallaSupermassive";
    }
    void timerCallback() override {
        if(automatic&&!scanning){
            if(!watch.running()){pollRecommended();return;}
            const auto event=watch.poll(Time::getMillisecondCounterHiRes(),setup::effectsStamp());
            if(event==setup::InstallWatch::Event::scan)beginScan(true);
            if(event==setup::InstallWatch::Event::expired){
                endAutomatic();
                message=ko("자동 확인 시간 초과 · 설치 후 ‘다시 확인’");
                if(!problems.isEmpty())message=scanFailures()+ko("   ·   ‘플러그인 점검’에서 확인하세요.");
                reflect();
            }
            return;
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
                if(!automatic)summary=setup::status(plugins);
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
            const bool persist=afterInstall&&registrationsChanged();
            const bool refreshFami=afterInstall&&plan.famisynth&&hasFami&&!savedFami;
            const auto open=awaited();
            if(automatic&&watch.running()&&!open.isEmpty()){
                message=ko("설치기에서 VST3를 골라 설치하세요   ·   대기 중: ")+open.joinIntoString(", ");
                if(!errors.empty()||!problems.isEmpty())
                    message=(errors.empty()?scanFailures():errorText())+ko("   ·   대기 중: ")+open.joinIntoString(", ");
                startTimer(2200);
            }else{
                endAutomatic();
                message=afterInstall?ko("플러그인 확인 완료"):String();
                if(!problems.isEmpty())message=scanFailures()+ko("   ·   ‘플러그인 점검’에서 확인하세요.");
                if(!errors.empty())message=errorText()+ko("   ·   공식 페이지에서 직접 받아 설치하세요.");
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
        for(auto* b:{&readLicence,&readSuper,&readOtt,&readFami})b->setVisible(false);
        if(confirming)for(const auto item:asked())termsOf(item).setVisible(true);
        const bool showing=!confirming&&!view;
        for(auto* b:{&claim,&installer,&kh,&details})b->setVisible(showing&&shows(AddOn::essentials));
        for(auto* b:{&super,&superPage})b->setVisible(showing&&shows(AddOn::supermassive));
        for(auto* b:{&ott,&ottPage})b->setVisible(showing&&shows(AddOn::ott));
        for(auto* b:{&fami,&famiPage})b->setVisible(showing&&shows(AddOn::famisynth));
        for(auto* b:{&folder,&details,&check}) b->setEnabled(idle());
        scan.setButtonText(scanning?ko("확인 중지"):ko("다시 확인"));
        scan.setEnabled(idle()||watch.running()||scanning);
        help.setEnabled(!automatic&&!confirming&&!finishing);
        const bool full=focus.empty(),running=installingVCSL();
        const bool canInstall=idle()&&(full?canStartBundle():!setup::InstallPlan::focused(summary,hasFami,focus).empty());
        const bool showGroup=shows(AddOn::essentials)&&shows(AddOn::supermassive);
        install.setVisible(showing&&(showGroup||automatic));
        const bool pluginsReady=full?setup::InstallPlan::recommended(summary,hasFami).empty():
                                       setup::InstallPlan::focused(summary,hasFami,focus).empty();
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
        kh.setEnabled(idle()&&!summary.missing.isEmpty());
        kh.setButtonText(summary.missing.isEmpty()?ko("연결됨"):ko("설치 도구 열기"));
        proceed.setEnabled(idle());
        proceed.setColour(TextButton::buttonColourId,idle()&&!canInstall?accent:panel);
        proceed.setColour(TextButton::textColourOffId,idle()&&!canInstall?bg:ink);
        fami.setButtonText(hasFami?ko("연결됨"):ko("설치"));
        fami.setEnabled(idle()&&!hasFami);
        super.setEnabled(idle() && !summary.supermassive);
        ott.setEnabled(idle() && !summary.ott);
        super.setButtonText(summary.supermassive?ko("연결됨"):ko("설치"));
        ott.setButtonText(summary.ott?ko("연결됨"):ko("설치"));
        repaint();
    }
    bool keyPressed(const KeyPress& k)override{
        if(confirming&&k==KeyPress::escapeKey){showConsent(false);return true;}
        if(!view&&!confirming&&!automatic&&!finishing&&k.getKeyCode()==KeyPress::F1Key){help.triggerClick();return true;}
        return false;
    }
    void resized() override {
        help.setBounds(getWidth()-272,26,112,30);
        int r=getWidth()-42;
        install.setBounds(getWidth()-268,71,240,38);
        int row=consentTop;
        if(confirming)for(const auto item:asked()){
            termsOf(item).setBounds(r-120,row+22,120,32);
            row+=consentStep;
        }
        decline.setBounds(r-288,row+12,105,38);
        agree.setBounds(r-172,row+12,172,38);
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
            superPage.setBounds(r-250,y+20,104,32);
            super.setBounds(r-138,y+20,138,32);
            y+=80;
        }
        if(shows(AddOn::ott)){
            ottPage.setBounds(r-250,y+18,104,32);
            ott.setBounds(r-138,y+18,138,32);
            y+=76;
        }
        if(shows(AddOn::famisynth)){
            famiPage.setBounds(r-250,y+18,104,32);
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
            label(ko("설치할 플러그인"),28,82,w-56,22,ink,true);
            label(withLibrary?ko("각 제작사의 공식 주소에서 받습니다. VCSL 다운로드도 함께 시작합니다.")
                             :ko("각 제작사의 공식 주소에서 받습니다."),28,115,w-56,14,muted);
            int y=consentTop;
            for(const auto item:asked()){
                g.setColour(panel);g.fillRoundedRectangle(28.f,(float)y,(float)w-56,76.f,6.f);
                label(brand(item),50,y+12,w-240,17,ink,true);
                label(item==AddOn::essentials?ko("공식 설치기를 엽니다. 제작사 계정으로 로그인한 뒤 VST3를 설치하세요."):
                      item==AddOn::famisynth?ko("제작사의 ZIP을 받아 화또루 전용 폴더에 풉니다."):
                      ko("공식 설치기를 엽니다. 설치 형식에 VST3를 포함하세요."),50,y+41,w-240,14,muted);
                y+=consentStep;
            }
            return;
        }
        if(focus.empty()&&!scanning){
            const int installed=(int)summary.missing.isEmpty()+summary.supermassive+summary.ott+hasFami+!vcslMissing;
            label(ko("설치됨 ")+String(installed)+" / 5",w-150,27,122,14,muted,false,Justification::centredRight);
        }
        label(focus.empty()?ko("추천 설정"):ko("플러그인 설치"),28,78,180,21,ink,true);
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
            label(ko("Reverb · Delay"),106,y+38,w-422,14,muted);
            y+=80;
        }
        if(shows(AddOn::ott)){
            card(y,68,ko("효과"),"Xfer OTT",summary.ott);
            label("Multiband Compressor",106,y+35,w-422,14,muted);
            y+=76;
        }
        if(shows(AddOn::famisynth)){
            card(y,68,ko("악기"),"FAMISYNTH-II",hasFami);
           #if JUCE_MAC
            label(ko("8-bit Synthesizer  ·  Rosetta 필요"),106,y+35,w-422,14,muted);
           #else
            label("8-bit Synthesizer",106,y+35,w-422,14,muted);
           #endif
        }
        g.setFont(galmuri(14));g.setColour(scanning?accent:errors.empty()?ink:warning);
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
    bool observing=false,vcslMissing=true,withLibrary=false,savedSuper=false,savedOtt=false,savedFami=false;
    int savedEffects=0;
    std::function<void()> requestLibrary=[this]{
        if(!update::service().fetchSamples("vcsl"))message=ko("VCSL 시작 실패 · 다시 시도하세요.");
        syncLibrary();reflect();
    };
    setup::InstallPlan plan;
    std::vector<AddOn> direct;
    size_t currentJob=0;
    std::function<bool(AddOn)> startTask=[this](AddOn item){
        return (item==AddOn::essentials?khJob:extraJob).start(item);
    };
    std::function<int(AddOn)> pollTask=[this](AddOn item){
        return (item==AddOn::essentials?khJob:extraJob).poll();
    };
    std::function<bool(AddOn)> opening=[this](AddOn item){
        return (item==AddOn::essentials?khJob:extraJob).opening();
    };
    TextButton install,agree{ko("동의하고 설치")},decline{ko("취소")};
    TextButton readLicence{ko("사용 약관")},readSuper{ko("사용 조건")},readOtt{ko("배포 안내")},readFami{ko("배포 안내")};
    setup::AddOnTask khJob,extraJob;
    setup::InstallWatch watch;
    bool hasFami=false,confirming=false,automatic=false,finishing=false;
    int khStatus=0;
    std::map<AddOn,String> errors;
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
    bool scanning=false;
    String message;
    std::function<void(bool)> ready;
    const setup::Selection focus;
    const setup::Selection everything{AddOn::essentials,AddOn::supermassive,AddOn::ott,AddOn::famisynth};
    std::unique_ptr<FileChooser> chooser;
    TextButton kh,claim{ko("Essentials 받기")},installer{ko("공식 사이트")},details{ko("목록")};
    TextButton super,ott,superPage{ko("공식 페이지")},ottPage{ko("공식 페이지")},famiPage{ko("공식 페이지")},folder{ko("폴더 선택")},scan{ko("다시 확인")},proceed;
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
    if(!all.confirming||all.asked()!=std::vector<AddOn>{AddOn::essentials}||!all.readLicence.isVisible()||
       all.readSuper.isVisible()||all.proceed.isVisible())return false;
    all.decline.onClick();
    if(!all.proceed.isVisible()||!all.proceed.isEnabled()||all.automatic)return false;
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
        if(!all.vcsl.isVisible()||!all.famiPage.isVisible()||all.install.isEnabled()!=(present!=31))return false;
        all.install.onClick();
        if(!expected.empty()){
            // Consent comes first, with the terms of every product in reach.
            if(!all.confirming||all.automatic||libraries||!started.empty()||all.asked()!=expected)return false;
            for(const auto item:expected)
                if(!all.termsOf(item).isVisible()||all.termsOf(item).getBottom()>all.agree.getY())return false;
            if(all.agree.getBottom()>all.getHeight())return false;
            all.decline.onClick();
            if(all.confirming||all.automatic||libraries||!started.empty())return false;
            all.install.onClick();all.agree.onClick();
        }
        if(all.confirming||libraries!=!(present&1)||all.automatic!=!expected.empty())return false;
        if(all.automatic){
            all.install.onClick(); // extra clicks cannot start duplicate installs
            if(!drain()||!all.errors.empty())return false;
            if(all.awaited().size()!=!(present&2)+!(present&4)+!(present&8))return false;
        }
        if(started!=expected||libraries!=!(present&1))return false;
        if(present==23){
            all.summary.ott=true;
            if(!all.registrationsChanged())return false;
        }
    }
    // Rows keep their state during the checks that follow an installer.
    all.summary=setup::status(all.plugins);all.summary.ott=true;
    all.clearResults(true);
    if(!all.summary.ott)return false;
    all.clearResults(false);
    if(all.summary.ott)return false;
    // Waiting for the Windows prompt is not shown as a download.
    all.hasFami=all.summary.supermassive=true;all.vcslMissing=false;
    bool prompt=false;
    all.pollTask=[](AddOn){return -1;};
    all.opening=[&](AddOn){return prompt;};
    all.ott.onClick();all.agree.onClick();
    if(all.jobsFinished()||!all.message.startsWith("Xfer OTT")||!all.message.contains("1 / 1"))return false;
    prompt=true;
    if(all.jobsFinished()||!all.message.startsWith("Xfer OTT")||!all.message.contains("Windows"))return false;
    all.endAutomatic();
    all.direct.clear();all.khStatus=0;
    // A failed launch and a download error must not suppress later jobs.
    all.summary=setup::status(all.plugins);all.hasFami=false;started.clear();
    all.startTask=[&](AddOn item){started.push_back(item);return item!=AddOn::supermassive;};
    all.pollTask=[](AddOn item){return item==AddOn::ott?2:0;};
    all.install.onClick();all.agree.onClick();
    if(!drain()||started!=std::vector<AddOn>{AddOn::essentials,AddOn::supermassive,AddOn::ott,AddOn::famisynth}||
       all.errors.size()!=2||all.awaited()!=StringArray{"Kilohearts Essentials"}||libraries)return false;
    all.checkInstalled();
    if(all.errors.size()!=3||!all.errors[AddOn::famisynth].contains("FAMISYNTH-II"))return false;
    // Installing the failed ones by hand clears their messages.
    all.hasFami=true;all.summary.ott=true;all.checkInstalled();
    if(all.errors.size()!=1||!all.errorText().contains("ValhallaSupermassive"))return false;
    all.summary.found=all.summary.missing;all.summary.missing.clear();
    all.summary.supermassive=all.summary.ott=true;all.errors.clear();
    all.vcslMissing=true;all.download.task=update::State::Task::samples;all.download.library="vsco2";
    all.reflect();all.install.onClick();
    if(libraries||all.install.isEnabled()||all.vcsl.isEnabled())return false;
    all.download.library="vcsl";all.download.done=12;all.download.total=48;
    all.reflect();all.install.onClick();
    if(libraries||all.install.isEnabled()||!all.vcsl.isEnabled()||!all.libraryDetail().contains("25%"))return false;
    all.automatic=true;all.reflect();all.help.onClick();
    if(all.view||all.help.isEnabled())return false;
    all.automatic=false;all.download={};all.summary.ott=true;all.hasFami=true;
    all.reflect();
    if(!all.proceed.isEnabled()||!all.install.isEnabled()||all.ott.isEnabled()||all.fami.isEnabled())return false;
    SetupPanel selected({},{AddOn::essentials,AddOn::supermassive});
    selected.summary=setup::status(selected.plugins);
    selected.reflect();
    selected.requestLibrary=[&]{++libraries;};
    selected.install.onClick();
    if(!selected.confirming||!selected.plan.essentials||!selected.plan.supermassive||selected.plan.ott||selected.plan.famisynth||
       !selected.readSuper.isVisible()||!selected.readLicence.isVisible()||libraries)return false;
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
    setup::tidyInstallers();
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
