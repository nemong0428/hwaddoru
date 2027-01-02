#include "Isolated22.h"
#include "ProjectFile27.h"
#include "Recording.h"
#include "MixTools.h"
#include "MasterTools14.h"
#include "SoundPanel14.h"
#include "SampleBrowser.h"
#include "Reference.h"
#include "Layers.h"
#include "ParametricEq.h"
#include "PresetLibrary.h"
#include "FirstRun.h"
#include "AudioDiagnostics.h"
#include "SetupScan.h"
#include "Fami.h"
#include "DrumOutputs.h"
#include "LoopTake11.h"
#include "Groove11.h"
#include "Studio.h"
#include "CustomKeys18.h"
#include "Maintenance21.h"
#include "Update.h"
#include "ControlPanel19.h"
#include <map>
namespace hw {
using namespace juce;
namespace {
String ko(const char *text) { return String::fromUTF8(text); }
// Keys that mean the same in every window: files, undo and the window shortcuts.
bool forStudio(const KeyPress& key){
    const auto mods=key.getModifiers();const int code=key.getKeyCode();
    if(mods.isCommandDown())return code=='S'||code=='O'||code=='N'||code=='Z'||code=='Y';
    return !mods.isAltDown()&&(code==KeyPress::F1Key||code==KeyPress::F4Key||code==KeyPress::F5Key||code==KeyPress::F6Key||
        code==KeyPress::F7Key||code==KeyPress::F8Key||code==KeyPress::F9Key||code==KeyPress::F10Key||code==KeyPress::F11Key||code==KeyPress::F12Key);
}
class UtilityWindow : public ViewWindow {
  public:
    Workspace20* state=nullptr;
    String key;
    void attach(Workspace20& prefs){
        if(dynamic_cast<AudioProcessorEditor*>(getContentComponent()))return;
        key="utility_"+String::toHexString(getName().hashCode64());
        state=&prefs;
        prefs.restore(*this,key);
    }
    std::shared_ptr<AudioPluginInstance> processorOwner;
    ~UtilityWindow()override{
        if(state)state->remember(*this,key);
        if(auto* editor=dynamic_cast<AudioProcessorEditor*>(getContentComponent())){
            editor->getAudioProcessor()->editorBeingDeleted(editor);
            clearContentComponent();
        }
    }
    std::function<void()> close;
    bool escapeCloses=false;
    std::function<bool(const KeyPress&)> fallback;
    bool keyPressed(const KeyPress& key)override{
        if(escapeCloses&&key==KeyPress::escapeKey){closeButtonPressed();return true;}
        if(fallback&&forStudio(key)&&fallback(key))return true;
        return ViewWindow::keyPressed(key);
    }
    UtilityWindow(String name, Component *c) : ViewWindow(name, studio_ui::panel, closeButton) {
        setUsingNativeTitleBar(true);
        setContentOwned(c, true);
        setResizable(true, false);
        centreWithSize(c->getWidth(), c->getHeight());
    }
    void closeButtonPressed() override {
        setVisible(false);
        MessageManager::callAsync(close);
    }
};
class AutomationView : public Component, private Timer {
    Studio &studio;
    String id;
    int clipIndex;
    ComboBox lane,shape;
    Label value;
    int preferredShape=1;
    bool gesture=false;
    uint64_t seen=0;
    void updateShape(){
        auto* c=clip();
        bool exists=c&&std::any_of(c->controls.begin(),c->controls.end(),[&](auto e){return e.controller==key();});
        shape.setSelectedId(!exists?preferredShape:(c->linearLanes.count(key())?1:2),dontSendNotification);
        erase.setEnabled(exists);
        seen=studio.revision();
        repaint();
    }
    void timerCallback()override{
        if(!gesture&&seen!=studio.revision())updateShape();
        if(studio.audio.isPlaying())repaint();
    }
    TextButton erase{ko("레인 지우기")};
    Clip *clip() const {
        return studio.track() && studio.track()->id == id && studio.selectedClip == clipIndex ? studio.clip()
                                                                                              : nullptr;
    }
    Rectangle<int> graph() const { return getLocalBounds().reduced(16).withTrimmedTop(68); }
    int key() const { return lane.getSelectedId() - 1; }
    void point(Point<int> mouse, bool remove) {
        auto *c = clip();
        if (!c || key() < 0)
            return;
        auto area = graph();
        double at = jlimit(0., jmax(0., c->length - .0001),
                           std::round((mouse.x - area.getX()) * c->length / area.getWidth() / studio.snap) *
                               studio.snap);
        const int max = key() >= 1024 ? 16383 : 127;
        int val = jlimit(0, max, roundToInt((area.getBottom() - mouse.y) * float(max) / area.getHeight()));
        const auto replaced=[&](auto e) {
            return e.controller == key() && std::abs(e.beat - at) < studio.snap * .5;
        };
        if(!remove){
            const auto count=c->controls.size()-std::count_if(c->controls.begin(),c->controls.end(),replaced)+1;
            size_t total=0;
            for(const auto& row:studio.project.controlTracks)total+=row.controls.size();
            for(const auto& t:studio.project.tracks)for(const auto& item:t.clips){
                const bool linked=&t==studio.track()&&c->patternId.isNotEmpty()&&item.patternId==c->patternId;
                total+=&item==c||linked?count:item.controls.size();
            }
            if(total>limits21::events){value.setText(ko("컨트롤 100만 개 한도"),dontSendNotification);return;}
            if(shape.getSelectedId()==1)c->linearLanes.insert(key());
            else c->linearLanes.erase(key());
        }
        std::erase_if(c->controls,replaced);
        if(!remove){
            c->controls.push_back({at,key(),val});
            value.setText(String(at,2)+"   /   "+String(val),dontSendNotification);
        }
        std::stable_sort(c->controls.begin(), c->controls.end(),
                         [](auto a, auto b) { return a.beat < b.beat; });
        repaint();
    }

  public:
    AutomationView(Studio &s) : studio(s), id(s.track()->id), clipIndex(s.selectedClip) {
        setSize(840, 390);
        setWantsKeyboardFocus(true);
        addAndMakeVisible(shape);addAndMakeVisible(value);
        shape.addItem("Linear",1);shape.addItem("Step",2);
        shape.onChange=[this]{
            auto* c=clip();if(!c)return;
            preferredShape=shape.getSelectedId();
            if(!std::any_of(c->controls.begin(),c->controls.end(),[&](auto e){return e.controller==key();}))return;
            studio.checkpoint();
            if(preferredShape==1)c->linearLanes.insert(key());else c->linearLanes.erase(key());
            studio.changed();updateShape();
        };
        addAndMakeVisible(lane);
        addAndMakeVisible(erase);
        lane.addItem(ko("Volume · CC7"), 8);
        lane.addItem(ko("Pan · CC10"), 11);
        lane.addItem(ko("Expression · CC11"), 12);
        if (auto *proc = s.audio.processor(s.selectedTrack))
            for (auto *p : proc->getParameters())
                if (p->isAutomatable() && p->getParameterIndex() < 15360)
                    lane.addItem(p->getName(64), 1025 + p->getParameterIndex());
        lane.setSelectedId(8,dontSendNotification);
        lane.onChange=[this]{value.setText({},dontSendNotification);updateShape();};
        updateShape();startTimerHz(15);
        erase.onClick = [this] {
            if (auto *c = clip()) {
                studio.checkpoint();
                std::erase_if(c->controls, [&](auto e) { return e.controller == key(); });
                c->linearLanes.erase(key());studio.changed();
                updateShape();
            }
        };
    }
    void resized() override {
        lane.setBounds(16,12,jmax(120,getWidth()-434),28);
        shape.setBounds(lane.getRight()+8,12,110,28);
        value.setBounds(shape.getRight()+6,12,146,28);
        erase.setBounds(getWidth() - 145, 12, 128, 28);
    }
    void paint(Graphics &g) override {
        g.fillAll(studio_ui::panel);
        auto a = graph();
        g.setColour(studio_ui::bg);
        g.fillRect(a);
        auto *c = clip();
        if(!c){
            g.setColour(studio_ui::muted);g.drawText(ko("편집할 파트를 선택하고 Automation을 다시 열어 주세요"),a,Justification::centred);return;
        }
        g.setFont(FontOptions(14));
        g.setColour(studio_ui::muted);
        g.drawText(studio.track()->name+ko("   ·   ")+c->name,Rectangle<int>{16,44,getWidth()-200,20},Justification::centredLeft);
        g.drawText("Snap   "+String(studio.snap,3),Rectangle<int>{getWidth()-172,44,156,20},Justification::centredRight);
        g.setColour(studio_ui::line);
        for(double beat=0;beat<c->length;beat+=jmax(studio.snap,std::ceil(c->length*12/a.getWidth()/studio.snap)*studio.snap))
            g.drawVerticalLine(a.getX()+roundToInt(a.getWidth()*beat/c->length),a.getY(),a.getBottom());
        for (int i = 0; i <= 4; ++i)
            g.drawHorizontalLine(a.getY() + i * a.getHeight() / 4, a.getX(), a.getRight());
        g.setColour(studio_ui::accent);
        float x=a.getX(), y=(key()==10||key()>=1024)?a.getCentreY():a.getY();
        bool first=true;
        for (auto e : c->controls)
            if (e.controller == key()) {
                float nx = a.getX() + e.beat / c->length * a.getWidth(),
                      ny = a.getBottom() - e.value / (key() >= 1024 ? 16383.f : 127.f) * a.getHeight();
                if (!first && c->linearLanes.count(key()))
                    g.drawLine(x, y, nx, ny);
                else {
                    g.drawLine(x, y, nx, y);
                    g.drawLine(nx, y, nx, ny);
                }
                first=false;g.fillEllipse(nx - 3, ny - 3, 6, 6);
                x = nx;
                y = ny;
            }
        g.drawLine(x,y,(float)a.getRight(),y);
        const double relative=(studio.audio.position()-c->start)/c->length;
        if(relative>=0&&relative<1){
            g.setColour(studio_ui::ink);
            g.drawVerticalLine(a.getX()+roundToInt(relative*a.getWidth()),a.getY(),a.getBottom());
        }
    }
    bool keyPressed(const KeyPress& k)override{
        if((k.getKeyCode()=='A'&&!k.getModifiers().isAnyModifierKeyDown())||k.getKeyCode()==KeyPress::escapeKey){
            if(auto* w=findParentComponentOfClass<DocumentWindow>())w->closeButtonPressed();
            return true;
        }
        return studio.keyPressed(k);
    }
    void mouseDown(const MouseEvent &e) override {
        if (clip() && graph().contains(e.getPosition())) {
            gesture=true;studio.checkpoint();
            point(e.getPosition(), e.mods.isPopupMenu());
        }
    }
    void mouseDrag(const MouseEvent &e) override {
        if (gesture&&clip())
            point(e.getPosition(), e.mods.isPopupMenu());
    }
    void mouseUp(const MouseEvent &) override {
        if (gesture&&clip())studio.changed();
        gesture=false;updateShape();
    }
};
} // namespace
File Studio::studioData(String name) const {
    auto dir = File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Hwaddoru");
    dir.createDirectory();
    return dir.getChildFile(name);
}
namespace {
void mergeSetupPlugins(KnownPluginList& destination) {
    KnownPluginList installed;
    setup::load(installed); // Merge each verified entry, even after a partial scan.
    for (const auto& d:installed.getTypes()) {
        for (const auto& old:destination.getTypes())
            if(old.pluginFormatName==d.pluginFormatName && old.uniqueId==d.uniqueId &&
               old.name==d.name && old.manufacturerName==d.manufacturerName && old.fileOrIdentifier!=d.fileOrIdentifier)
                destination.removeType(old);
        destination.addType(d);
    }
}
}
void Studio::openMaintenance(){
    if(busy())return;
    openUtility(ko("작업 환경 관리"),new local21::Settings(*this,studioData("Snapshots").getParentDirectory()));
    settingsWindow->setResizeLimits(700,504,1450,690);
}
void Studio::showCredits(){
    const auto exe=File::getSpecialLocation(File::currentExecutableFile);
   #if JUCE_MAC
    const auto folder=exe.getParentDirectory().getSiblingFile("Resources");
   #else
    const auto folder=exe.getParentDirectory();
   #endif
    AlertWindow::showAsync(MessageBoxOptions()
        .withTitle("Hwaddoru " JUCE_APPLICATION_VERSION_STRING)
        .withMessage(ko("Hwaddoru, Copyright (C) 2026 nemong\nhttps://github.com/nemong0428/hwaddoru\n\n"
                        "GNU AGPL v3 및 추가 조항에 따라 수정하고 재배포할 수 있습니다. 품질과 특정 목적에 대한 적합성을 보증하지 않습니다.\n\n"
                        "악기, 샘플, 글꼴은 각 저작자의 라이선스를 따릅니다.\n\n"
                        "VST® is a registered trademark of Steinberg Media Technologies GmbH.\n"
                        "ASIO® is a registered trademark of Steinberg Media Technologies GmbH."))
        .withButton(ko("라이선스 보기")).withButton(ko("소스 코드")).withButton(ko("닫기"))
        .withAssociatedComponent(this),[folder](int result){
            if(result==2)URL("https://github.com/nemong0428/hwaddoru/releases").launchInDefaultBrowser();
            if(result!=1)return;
            const auto licence=folder.getChildFile("LICENSE.txt");
            if(licence.existsAsFile())licence.revealToUser();
            else URL("https://github.com/nemong0428/hwaddoru/blob/main/LICENSE").launchInDefaultBrowser();
        });
}
void Studio::openUpdates(){
    if(busy())return;
    openUtility(ko("업데이트"),update::makePanel(*this));
    settingsWindow->setResizeLimits(550,400,1200,900);
}
String Studio::updateLabel()const{
    const auto state=update::service().state();
    return state.newer()?state.release->version+ko("로 업데이트…"):ko("업데이트…");
}
void Studio::beginUpdates(){
    if(const auto text=update::takeResult();text.isNotEmpty())showStatus(text);
    update::service().startup();
}
void Studio::openAudioDiagnostics() {
    if(busy())return;
    openUtility(ko("오디오 진단"),makeAudioDiagnostics(*this));
    settingsWindow->setResizeLimits(620,500,1800,1100);
}
void Studio::openSetup(setup::Selection focus) {
    // Keep an existing download or installer watch alive if the user opens the menu again.
    if(busy()||raiseUtility(ko("추천 설정")))return;
    openUtility(ko("추천 설정"),makeFirstRun([owner=Component::SafePointer<Studio>(this)](bool close){
        const auto safe=owner; // Closing the window may destroy this function.
        if(!safe)return;
        if(close)safe->settingsWindow.close(ko("추천 설정"));
        safe->applySetup28(close);
    },std::move(focus)));
    settingsWindow->setResizable(false,false);
}
void Studio::applySetup28(bool retry){
    setupRetry28|=retry;setupDue28=true;
    if(busy())return; // timerCallback() comes back to it.
    setupDue28=false;retry=std::exchange(setupRetry28,false);
    mergeSetupPlugins(audio.plugins);
    if(!audio.safePlugins)setup::preferBundledInstruments(audio.formats,audio.plugins);
    ++pluginRevision28; // An open Browser refreshes its list and keeps the search.
    refreshInspector();
    showStatus(ko("플러그인 설정 적용됨"));
    if(retry&&missingPlugins&&missingPlugins->isVisible())retryProjectPlugins();
}
void Studio::openPluginManager(){
    if(busy()||raiseUtility(ko("플러그인 관리")))return;
    auto* panel=new PluginListComponent(audio.formats,audio.plugins,studioData("scan.txt"),nullptr);
    panel->setNumberOfThreadsForScanning(1);
    panel->setSize(780,520);
    openUtility(ko("플러그인 관리"),panel);
}
namespace {
// Inspect only the processors of the live document. Never consult a URL,
// installer or executable supplied in a project file.
struct MissingProducts {
    StringArray names;
    setup::Selection products;
    explicit MissingProducts(Studio& owner){
        if(owner.audio.safePlugins)return;
        auto add=[&](const String& text){
            PluginDescription d;
            auto xml=parseXML(text);
            if(!xml||!d.loadFromXml(*xml)||d.name.isEmpty()||setup::bundledMonginst(d)||setup::bundledVial(d))return;
            names.addIfNotAlreadyThere(displayText(d.name));
            if(auto item=setup::suggestion(d))products.insert(*item);
        };
        auto inspect=[&](int i,const Track& t){
            if(i>=0&&t.frozenFile.isEmpty()&&!owner.audio.processor(i)){
                if(t.instrument=="vst3")add(t.pluginXml);
                if(t.instrument=="fami"){
                    names.addIfNotAlreadyThere("FAMISYNTH-II");
                    products.insert(setup::AddOn::famisynth);
                }
            }
            for(int k=0;k<(int)t.inserts.size();++k)
                if(!owner.audio.effect(i,k))add(t.inserts[(size_t)k].xml);
            for(int c=0;c<(int)t.channels.size();++c)for(int k=0;k<(int)t.channels[(size_t)c].inserts.size();++k)
                if(!owner.audio.effect(drumOut::engineIndex(owner.project,i,c),k))add(t.channels[(size_t)c].inserts[(size_t)k].xml);
        };
        inspect(-1,owner.project.master); // With the strips of the buses.
        for(int i=0;i<(int)owner.project.tracks.size();++i)inspect(i,owner.project.tracks[(size_t)i]);
    }
};
}
bool Studio::instrumentMissing12(int i){
    return isPositiveAndBelow(i,(int)project.tracks.size())&&audio.instrumentMissing12(i);
}
// Everything that would be silent or skipped in a file: "track · product · reason".
StringArray Studio::unresolved12(bool selectedOnly){
    StringArray lines;
    const auto product=[](const String& text,const String& other){
        PluginDescription d;
        if(auto xml=parseXML(text);xml&&d.loadFromXml(*xml)&&d.name.isNotEmpty())return displayText(d.name);
        return other;
    };
    const auto rack=[&](const Track& t,const String& name,int row){
        if(t.fxBypass)return;
        for(int k=0;k<(int)t.inserts.size();++k){
            if(t.inserts[(size_t)k].bypass)continue;
            using State=AudioEngine::Slot12;
            const auto state=audio.slotState12(row,k);
            if(state!=State::missing&&state!=State::stopped)continue;
            lines.add(displayText(name)+ko("  ·  ")+product(t.inserts[(size_t)k].xml,"Insert "+String(k+1))+ko("  ·  ")+
                (audio.safePlugins?ko("보호 모드"):state==State::missing?ko("열 수 없음"):ko("중단됨")));
        }
    };
    for(int i=0;i<(int)project.tracks.size();++i){
        const auto& t=project.tracks[(size_t)i];
        if(t.reference||(selectedOnly&&i!=selectedTrack))continue;
        if(instrumentMissing12(i))lines.add(displayText(t.name)+ko("  ·  ")+product(t.pluginXml,instrumentName(t.instrument))+ko("  ·  악기 없음, 무음"));
        if(t.frozenFile.isEmpty())rack(t,t.name,i);
        for(int c=0;c<(int)t.channels.size();++c)rack(t.channels[(size_t)c],t.name+" / "+t.channels[(size_t)c].name,drumOut::engineIndex(project,i,c));
    }
    if(!selectedOnly){
        for(int k=0;k<(int)project.master.channels.size();++k)
            rack(project.master.channels[(size_t)k],busOut::name(project,k),drumOut::engineIndex(project,-1,k));
        rack(project.master,"Master",-1);
    }
    if(mediaMissing())lines.add(ko("찾지 못한 오디오 파일"));
    return lines;
}
namespace {
// An inline notice leaves the transport and editors usable. Show it once on
// open, then only on an explicit retry. The original slots and states stay put.
struct MissingPanel final:Component {
    TextButton details{ko("상세")},install{ko("설치하기")},retry{ko("다시 검색")},dismiss{ko("설치하지 않고 계속하기")};
    String names;
    MissingPanel(Studio& owner,const MissingProducts& missing,const String& report)
        : names(missing.names.joinIntoString(", ")){
        for(auto* button:{&details,&install,&retry,&dismiss})addAndMakeVisible(button);
        details.onClick=[this,report]{notice(MessageBoxIconType::InfoIcon,ko("프로젝트 확인"),report,ko("닫기"),this);};
        install.setTooltip(missing.products.empty()?ko("제작사에서 설치한 뒤 플러그인 관리에서 검색하세요."):
            ko("이 프로젝트에 필요한 플러그인만 추천 설정에서 확인합니다."));
        install.onClick=[this,&owner]{
            MissingProducts now(owner);
            if(now.names.isEmpty()){setVisible(false);return;}
            if(now.products.empty()){
                owner.showStatus(ko("제작사에서 설치한 후 플러그인 관리에서 검색하세요."));
                owner.openPluginManager();
            }else owner.openSetup(std::move(now.products));
        };
        retry.onClick=[this,safe=SafePointer<Studio>(&owner)]{
            MessageManager::callAsync([panel=SafePointer<MissingPanel>(this),safe]{
                if(panel&&safe&&panel->isVisible())safe->retryProjectPlugins();
            });
        };
        dismiss.onClick=[this]{setVisible(false);};
    }
    void resized()override{
        auto row=getLocalBounds().reduced(12,19);
        dismiss.setBounds(row.removeFromRight(186));
        retry.setBounds(row.removeFromRight(108).reduced(6,0));
        install.setBounds(row.removeFromRight(96));
        details.setBounds(row.removeFromRight(74).reduced(6,0));
    }
    void paint(Graphics& g)override{
        using namespace studio_ui;
        g.fillAll(panel);g.setColour(line);g.drawRect(getLocalBounds());
        g.setColour(ink);g.setFont(FontOptions(15));
        g.drawText(ko("열지 못한 플러그인  ·  ")+names,16,10,getWidth()-510,25,Justification::centredLeft,true);
        g.setColour(muted);g.setFont(FontOptions(13));
        g.drawText(ko("설치하지 않아도 음표와 플러그인 설정은 유지됩니다."),16,36,getWidth()-510,24,Justification::centredLeft,true);
    }
};
}
void Studio::reportProjectErrors(const String& error){
    auto report=error;
    if(mediaMissing())report+=ko("\n프로젝트 메뉴의 ‘누락된 미디어 다시 연결’에서 파일을 다시 지정할 수 있습니다.");
    MissingProducts missing(*this);
    if(missing.names.isEmpty()){showError(report);return;}
    missingPlugins=std::make_unique<MissingPanel>(*this,missing,report);
    addAndMakeVisible(*missingPlugins);
    missingPlugins->setBounds(12,getHeight()-108,jmin(1020,getWidth()-24),72);
    missingPlugins->toFront(false);
}
void Studio::retryProjectPlugins(){
    if(audio.safePlugins){showStatus(ko("보호 모드 · 외부 플러그인 중지"));return;}
    if(busy()||audio.isRecording()||audio.midiRecording()){
        showStatus(ko("녹음이나 현재 작업이 끝난 뒤 다시 검색하세요."));return;
    }
    finishAutomation();audio.setPlaying(false);
    if(!audio.captureStates(project)){showStatus(ko("플러그인 창에서 작업을 마친 뒤 다시 검색하세요."));return;}
    const ScopedValueSetter<bool> attempt(audio.retryFaults22,true);
    const auto error=audio.setProject(project,false);
    pruneInstrumentViews();logFaults25();
    missingPlugins.reset();
    if(audio.faultCount22()||error.isNotEmpty())reportProjectErrors(error.isEmpty()?ko("다시 열지 못한 플러그인이 있습니다."):error);
    else showStatus(ko("중단된 플러그인 복구 완료"));
    refreshInspector();
}
void Studio::setupRecovery() {
    if (auto list = parseXML(studioData("plugins.xml")))
        audio.plugins.recreateFromXml(*list);
    audio.plugins.setCustomScanner(diagnostics::isolatedScanner());
    mergeSetupPlugins(audio.plugins);

    audio.parallelSamples22=!studioData("serial-samples.flag").existsAsFile();
    sessionMarker=studioData("running.lock");
    auto recovery = studioData("recovery.hwaddoru");
    const bool chosen=studioData("safe-vst.flag").existsAsFile();
    if(chosen || sessionMarker.existsAsFile() || recovery.existsAsFile()){
        audio.safePlugins=true;
        showStatus(chosen?ko("보호 모드 · 외부 플러그인 중지 · 도움말 → 작업 환경 관리에서 해제")
                         :ko("보호 모드 · 지난번 비정상 종료로 외부 플러그인 중지 · 다시 열면 해제"));
    }
    if(!sessionMarker.isSymbolicLink())sessionMarker.replaceWithText(String(Time::currentTimeMillis()));
    if(!audio.safePlugins)setup::preferBundledInstruments(audio.formats,audio.plugins);
    lastAutosave = Time::currentTimeMillis();
    if(recovery.isSymbolicLink()||studioData("Snapshots").isSymbolicLink()){
        ownsRecovery=false;
        showError(ko("자동 저장 경로가 링크입니다. 복구본 보호를 위해 자동 저장을 중지했습니다."));return;
    }
    ownsRecovery=!recovery.existsAsFile();
    if(ownsRecovery)return;
    auto folder=studioData("Snapshots");
    auto preserved=folder.getChildFile("recovered-"+String(lastAutosave)+ko("_중단된 작업.hwaddoru")).getNonexistentSibling();
    if(folder.createDirectory().failed()||!project25::moveNew(recovery,preserved)){
        showError(ko("직전 복구본을 보존할 수 없어 자동 저장을 중지했습니다. 저장 공간을 확인하세요."));
        return;
    }
    ownsRecovery=true;
    const auto stamp=dateText(preserved.getLastModificationTime(),"%Y-%m-%d  %H:%M");
    AlertWindow::showAsync(MessageBoxOptions()
                               .withTitle(ko("자동 저장 복구"))
                               .withMessage(stamp+ko("  자동 저장본\n외부 플러그인을 멈춘 상태로 복구할까요? 원본은 그대로 유지합니다. 나중에 ‘프로젝트’ 메뉴의 ‘자동 저장 기록’에서도 열 수 있습니다."))
                               .withButton(ko("복구"))
                               .withButton(ko("나중에")),
                           [safe = Component::SafePointer<Studio>(this), preserved, rev=revision()](int r) {
                               if (safe && r == 1) {
                                   safe->pollEdits25();
                                   if(safe->busy()||safe->revision()!=rev||safe->dirty||safe->currentFile!=File()||safe->audio.isRecording()||safe->audio.midiRecording()){
                                       safe->showStatus(ko("현재 작업 유지 · 자동 저장 기록에서 복구 가능 · ")+preserved.getFileName());
                                       return;
                                   }
                                   Project loaded;
                                   auto result = readProject(preserved, loaded);
                                   if (result.failed()) {
                                       safe->showError(result.getErrorMessage());
                                       return;
                                   }
                                   safe->applyProject(std::move(loaded));safe->history.clear();safe->future.clear();
                                   safe->currentFile = File();
                                   safe->dirty = true;
                               }
                           });
}
void Studio::autosave() {
    if(!ownsRecovery||busy())return;
    pollEdits25();
    if(recoveryJob.valid()){
        if(recoveryJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        auto result=Result::fail(ko("자동 저장 작업 오류"));
        try{result=recoveryJob.get();}catch(...){}
        if(result.failed()){
            ++recoveryFailures27;
            retryRecovery27=Time::currentTimeMillis()+jmin(45000,5000*(1<<jmin(3,recoveryFailures27-1)));
            showStatus(ko("자동 저장 실패 · 다시 시도 예정 · ")+result.getErrorMessage());
        }else {savedGeneration=savingGeneration;retryRecovery27=0;recoveryFailures27=0;}
    }
    const auto now = Time::currentTimeMillis();
    // Build a single revision in short slices. Do not combine tracks captured
    // before and after a user edit, undo, file switch or routing change.
    if(recoveryDraft&&(!dirty||recoveryDraft->revision!=editGeneration))recoveryDraft.reset();
    if(!recoveryDraft){
        if(!dirty||savedGeneration==editGeneration)return;
        if(retryRecovery27?now<retryRecovery27:(now>=lastAutosave&&now-lastAutosave<45000))return;
        recoveryDraft=std::make_unique<RecoveryDraft22>();
    }
    auto& draft=*recoveryDraft;
    try{
        if(!advanceDraft27(draft,false))return;
    }catch(...){
        recoveryDraft.reset();retryRecovery27=now+10000;
        showStatus(ko("자동 저장 준비 실패 · 10초 뒤 재시도"));return;
    }
    pollEdits25();
    if(!dirty||draft.revision!=revision()){recoveryDraft.reset();return;}
    if(draft.fault){
        recoveryDraft.reset();retryRecovery27=now+10000;
        showStatus(ko("플러그인 응답 중단 · 이전 복구본 유지 · 10초 뒤 재시도"));return;
    }
    Project snapshot=std::move(draft.data);
    // Retry once the editor closes even if the user makes no further timeline edit.
    savingGeneration=draft.delayed?0:draft.revision;
    recoveryDraft.reset();
    lastAutosave=now;
    const auto file=studioData("recovery.hwaddoru");
    // The worker only owns immutable data, never a Studio or processor.
    try{
        recoveryJob=std::async(std::launch::async,[file,data=std::move(snapshot)]{
            try{
                auto result=writeProjectSnapshot(file,data);
                if(result.wasOk())Studio::saveRecoveryVersion(file,data.title);
                return result;
            }catch(...){return Result::fail(ko("저장본을 만들 수 없음"));}
        });
    }catch(...){retryRecovery27=now+10000;showStatus(ko("자동 저장 시작 실패 · 10초 뒤 재시도"));}
}
void Studio::openEq(bool master){
    if(busy()||(!master&&!mixerTrack()))return;
    if(raiseUtility(ko(master?"Master · Parametric EQ":"Parametric EQ")))return;
    openUtility(ko(master?"Master · Parametric EQ":"Parametric EQ"),createEqPanel(*this,master).release());
    settingsWindow->setResizeLimits(680,410,2200,1400);
}
void Studio::openRecording(){
    if(busy())return;
    if(raiseUtility(ko("녹음 설정")))return;
    openUtility(ko("녹음 설정"),makeRecordingPanel(*this));settingsWindow->setResizeLimits(630,426,1600,1100);
}
void Studio::openRoutingMatrix(){
    if(busy())return;
    if(raiseUtility(ko("그룹 · Send")))return;
    openUtility(ko("그룹 · Send"),makeRoutingMatrix(*this));settingsWindow->setResizeLimits(816,320,2400,1500);
}
void Studio::openAnalysis(){
    if(busy())return;
    if(raiseUtility(ko("출력 분석")))return;
    openUtility(ko("출력 분석"),makeAnalysis(*this));settingsWindow->setResizeLimits(720,440,2400,1400);
}
void Studio::openSoundFx(){
    if(busy()||!mixerTrack()||raiseUtility("Sound FX"))return;
    openUtility("Sound FX",makeSoundFx14(*this));settingsWindow->setResizeLimits(780,512,1600,1080);
}
void Studio::openMasterTools(){
    if(busy())return;
    if(raiseUtility(ko("출력 설정")))return;
    openUtility(ko("출력 설정"),makeMasterTools14(*this));settingsWindow->setResizeLimits(620,410,1400,1000);
}
void Studio::openLayers(){
    if(busy())return;
    if(raiseUtility(ko("Layer")))return;
    openUtility("Layer",makeLayers(*this));settingsWindow->setResizeLimits(760,474,2200,1400);
}
void Studio::openSampleBrowser(){
    if(busy())return;
    if(raiseUtility(ko("샘플 브라우저")))return;
    openUtility(ko("샘플 브라우저"),makeSampleBrowser(*this));settingsWindow->setResizeLimits(720,490,2200,1400);
}
void Studio::openReference(){
    if(busy())return;
    if(raiseUtility(ko("레퍼런스 비교")))return;
    openUtility(ko("레퍼런스 비교"),makeReferencePanel(*this));settingsWindow->setResizeLimits(680,420,2200,1400);
}
void Studio::openPresets(bool master,bool sound){
    if(busy())return;
    openUtility(ko("프리셋 라이브러리"),makePresetLibrary(*this,master,sound));
    settingsWindow->setResizeLimits(730,470,2200,1400);
}
void Studio::openPartAutomation() {
    if (clip()) openUtility("Automation",new AutomationView(*this));
    else showStatus(ko("MIDI 파트를 먼저 선택하세요."));
}
void Studio::openUtility(String name, Component *c,std::shared_ptr<AudioPluginInstance> owner) {
    if(owner&&dynamic_cast<AudioProcessorEditor*>(c)){
        auto* key=owner.get();
        if(auto it=fxViews23.find(key);it!=fxViews23.end()){
            auto& w=*it->second;
            if(w.getContentComponent()!=c)delete c;
            if(isolate22::remote23(key)){isolate22::showEditor(key,w.getName(),externalViews());return;}
            w.setMinimised(false);w.setVisible(true);w.toFront(true);return;
        }
        auto label=[&](int row,const Track& t){
            for(int i=0;i<(int)t.inserts.size();++i)if(audio.effect(row,i)==key){
                name=t.name+"  /  "+String(i+1)+"  "+name;
                return true;
            }
            for(int c=0;c<(int)t.channels.size();++c)for(int i=0;i<(int)t.channels[(size_t)c].inserts.size();++i)
                if(audio.effect(drumOut::engineIndex(project,row,c),i)==key){
                    name=(row<0?busOut::title(project,c):t.name+" / "+t.channels[(size_t)c].name)+"  /  "+String(i+1)+"  "+name;
                    return true;
                }
            return false;
        };
        if(!label(-1,project.master))for(int i=0;i<(int)project.tracks.size();++i)
            if(label(i,project.tracks[i]))break;
        auto win=std::make_unique<UtilityWindow>(name,c);
        win->processorOwner=std::move(owner);win->setLookAndFeel(&theme);
        win->close=[safe=Component::SafePointer<Studio>(this),key,target=Component::SafePointer<UtilityWindow>(win.get())]{
            if(!safe||!target||target->isVisible())return;
            auto it=safe->fxViews23.find(key);
            if(it==safe->fxViews23.end()||it->second.get()!=target.getComponent())return;
            if(isolate22::editorOpen(key))return; // opened again meanwhile
            safe->pollEdits25(true);safe->fxViews23.erase(it);
        };
        if(isolate22::remote23(key))isolate22::showEditor(key,win->getName(),externalViews());
        else win->setVisible(true);
        watch25(win->processorOwner);fxViews23.emplace(key,std::move(win));return;
    }
    // Both EQ windows measure through the same analyser.
    for(auto* pair:{"Parametric EQ","Master · Parametric EQ"})
        if(name.endsWith("Parametric EQ")&&name!=ko(pair))settingsWindow.close(ko(pair));
    // The same tool for another target replaces the content and leaves the window in place.
    if(auto* open=dynamic_cast<UtilityWindow*>(settingsWindow.find(name));open&&!owner){
        const auto bounds=open->getBounds();
        open->setContentOwned(c,false);open->setBounds(bounds);
        connectEditorShortcuts(*open);settingsWindow.use(open);
        open->setMinimised(false);open->setVisible(true);open->toFront(true);
        return;
    }
    auto win = std::make_unique<UtilityWindow>(name, c);
    win->processorOwner=std::move(owner);
    win->setLookAndFeel(&theme);
    if(!dynamic_cast<AudioProcessorEditor*>(c))connectEditorShortcuts(*win);
    if(name!=ko("추천 설정"))win->attach(workspace);
    // A panel that uses Esc itself, for example to cancel a drag, handles the key first.
    const bool dialog=name==ko("추천 설정");
    win->escapeCloses=!dialog&&!dynamic_cast<AudioProcessorEditor*>(c);
    if(!dialog)win->fallback=[safe=Component::SafePointer<Studio>(this)](const KeyPress& k){return safe&&safe->keyPressed(k);};
    if(name=="Automation")win->setResizeLimits(650,250,2200,1400);
    win->close = [safe = Component::SafePointer<Studio>(this), expected = win.get()] {
        if (safe) safe->settingsWindow.close(expected);
    };
    win->setVisible(true);
    settingsWindow.add(std::move(win));
}
bool Studio::raiseUtility(const String& name){
    auto* window=settingsWindow.find(name);
    if(!window)return false;
    settingsWindow.use(window);
    window->setMinimised(false);window->setVisible(true);window->toFront(true);
    return true;
}
void Studio::inputValue(String title, String label, String initial, std::function<void(String)> action) {
    auto *prompt = new AlertWindow(title, {}, MessageBoxIconType::NoIcon, this);
    prompt->addTextEditor("v", initial, label);
    prompt->addButton(ko("적용"), 1, KeyPress(KeyPress::returnKey));
    prompt->addButton(ko("취소"), 0, KeyPress(KeyPress::escapeKey));
    prompt->enterModalState(
        true,
        ModalCallbackFunction::create([safe = Component::SafePointer<Studio>(this), prompt, action](int r) {
            if (safe && r == 1)
                action(prompt->getTextEditorContents("v").trim());
        }),
        true);
}
void Studio::chooseAsset(String title, String pattern, bool write, std::function<void(File)> action) {
    chooser =
        std::make_unique<FileChooser>(title, File::getSpecialLocation(File::userDocumentsDirectory), pattern);
    int flags = write ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting
                      : FileBrowserComponent::openMode;
    chooser->launchAsync(flags | FileBrowserComponent::canSelectFiles,
                         [safe = Component::SafePointer<Studio>(this), action](const FileChooser &fc) {
                             auto file = fc.getResult();
                             if (safe && file != File())
                                 action(file);
                         });
}
#include "LoopTake11.inc"
// Swing and repeats become notes. Returns a short status, or nothing if nothing changed.
String Studio::flattenGroove11(int index){
    if(busy()||audio.isRecording()||audio.midiRecording()||!isPositiveAndBelow(index,(int)project.tracks.size()))return {};
    auto& t=project.tracks[(size_t)index];
    if(t.reference||t.frozenFile.isNotEmpty()||(!t.groove.swing&&!groove::repeats(t)))return {};
    int room=limits21::events;
    for(const auto& x:project.tracks)for(const auto& c:x.clips){
        room-=(int)c.notes.size();
        for(const auto& take:c.takes)room-=(int)take.notes.size();
    }
    if(groove::count(t)>room)return ko("음표는 100만 개까지");
    const bool chance=std::any_of(t.clips.begin(),t.clips.end(),[](const Clip& c){
        return std::any_of(c.notes.begin(),c.notes.end(),[](const Note& n){return n.probability<100;});});
    checkpoint();
    piano.clearSelection();
    groove::flatten(project,t);
    changed(true);
    return chance?ko("음표로 펼침 · 확률은 음표마다 따로 적용"):ko("음표로 펼침");
}
void Studio::toggleMidiTake() {
    if(loopSession11&&loopSession11->running){finishLoopTake11();return;}
    // Count the editable model, before playback expands linked controllers.
    int notes=limits21::events,controls=limits21::events;
    for(const auto& t:project.tracks)for(const auto& c:t.clips){
        notes-=(int)c.notes.size();controls-=(int)c.controls.size();
        for(const auto& take:c.takes){notes-=(int)take.notes.size();controls-=(int)take.controls.size();}
    }
    for(const auto& lane:project.controlTracks)controls-=(int)lane.controls.size();
    if (audio.midiRecording()) {
        auto take = audio.finishMidiTake();
        audio.setPlaying(false);
        bool capped=audio.midiTakeComplete();
        if((int)take.notes.size()>notes){take.notes.resize((size_t)jmax(0,notes));capped=true;}
        if((int)take.controls.size()>controls){take.controls.resize((size_t)jmax(0,controls));capped=true;}
        if(!take.notes.empty()||!take.controls.empty()){
            auto it=std::find_if(project.tracks.begin(),project.tracks.end(),[&](const auto& t){return t.id==takeTrack;});
            if(it==project.tracks.end()||it->clips.size()>=2048){
                showError(ko("녹음할 트랙이 없거나 한 트랙에 넣을 수 있는 파트 수를 넘었습니다."));
                return;
            }
            for(auto& n:take.notes){
                const double start=jmax(0.,groove::written(project,it->groove,n.pitch,take.start+n.start)-take.start);
                n.length+=n.start-start;n.start=start;
            }
            checkpoint();
            it->clips.push_back(std::move(take));
            changed(true);
        }
        showStatus(capped?ko("프로젝트의 MIDI 이벤트 또는 길이 한도에 도달해 녹음을 마쳤습니다."):ko("MIDI 녹음 종료"));
        return;
    }
    if (!track() || track()->instrument == "audio" || audio.isRecording())
        return;
    if(track()->clips.size()>=2048||audio.position()>65532.||(notes<=0&&controls<=0)){
        showStatus(ko("MIDI 녹음에 필요한 파트, 이벤트 수와 재생 위치를 확인하세요."));
        return;
    }
    bool enabled = false;
    for (auto d : MidiInput::getAvailableDevices())
        enabled |= audio.devices.isMidiInputDeviceEnabled(d.identifier);
    if (!enabled) {
        showStatus(ko("오디오 설정에서 MIDI 입력 장치를 켜세요"));
        audioSettings();
        return;
    }
    setPatternMode(false);
    takeTrack = track()->id;
    audio.selectMidiTrack(selectedTrack);
    checkpoint();
    project.loop = false;
    changed(true);
    audio.startMidiTake(notes,controls);
    audio.setPlaying(true);
    showStatus(ko("MIDI 녹음 중 · 정지로 마치기"));
}
void Studio::stretchAudio(double beats) {
    auto *c = audioClip();
    if (!c || !std::isfinite(beats) || beats < 0 || beats > 65536 - c->start)
        return;
    auto original = c->stretchBeats;
    checkpoint();
    c->stretchBeats = beats;
    auto err = audio.setProject(project);
    if (err.isNotEmpty()) {
        c->stretchBeats = original;
        audio.setProject(project);
        showError(err);
        return;
    }
    changed(true);
}
void Studio::toolsMenu() {
    if (exporting)
        return;
    using Fn = std::function<void()>;
    auto actions = std::make_shared<std::vector<Fn>>();
    PopupMenu menu, timeline, tracks, plugins, automation, render, route, meters, presets;
    auto add = [&](PopupMenu &m, String name, Fn fn, bool enabled = true, bool tick = false) {
        actions->push_back(std::move(fn));
        m.addItem((int)actions->size(), name, enabled, tick);
    };
    const double at = audio.position();
    bool has = track() != nullptr;
    add(menu,ko("프로젝트 검색    Cmd/Ctrl+F"),[this]{openProjectSearch();});
    add(menu,ko("Arranger · 곡 구간    Shift+R"),[this]{arrangement.openArranger();});
    add(menu,ko("모티프 보관함"),[this]{
        openEditor();
        if(piano.openNoteTools)piano.openNoteTools(true);
    },clip()!=nullptr);
    add(menu,ko("그룹 · Send"),[this]{openRoutingMatrix();});
    add(menu,"Sound FX    Shift+F9",[this]{openSoundFx();},has);
    add(menu,ko("출력 설정    Shift+F10"),[this]{openMasterTools();});
    add(menu,ko("헤드폰 믹스"),[this]{openCues12();});
    add(menu,ko("출력 분석"),[this]{openAnalysis();});
    add(menu,ko("즐겨찾기    Shift+F8"),[this]{favoriteMenu();});
    add(menu,ko("단축키 설정…"),[this]{editShortcuts();});
    if(const auto n=audio.faultCount22();n&&!audio.safePlugins){
        add(menu,ko("중단된 플러그인 다시 시작  ·  ")+String(n),[this]{retryProjectPlugins();});
    }
    add(menu,ko("화면 모드 · 배율…"),[this]{displayMenu25();});
    add(menu,ko("툴바 · 창 배치…"),[this]{openWorkspace23();});
    add(menu,ko("작업 환경 관리…"),[this]{openMaintenance();});
    add(menu,ko("소리 라이브러리…"),[this]{openUpdates();});
    add(menu,updateLabel(),[this]{openUpdates();});
    add(menu,ko("화또루 정보 · 라이선스…"),[this]{showCredits();});
    add(menu,ko("악기 · FX 멀티코어"),[this]{
        audio.parallelSamples22=!audio.parallelSamples22.load();
        if(audio.parallelSamples22)studioData("serial-samples.flag").deleteFile();
        else studioData("serial-samples.flag").replaceWithText("1");
        showStatus(ko(audio.parallelSamples22?"악기 · FX 병렬 처리 켜짐":"악기 · FX 병렬 처리 꺼짐"));
    },true,audio.parallelSamples22.load());
    add(menu,ko("악기 · FX 부하와 오류 기록…"),[this]{openLoads25();});
    add(menu,ko("오디오 진단…"),[this]{openAudioDiagnostics();});
    add(menu,"Layer    F11",[this]{openLayers();},has&&track()->instrument!="audio");
    add(menu,ko("샘플 브라우저"),[this]{openSampleBrowser();});
    add(menu,ko("레퍼런스 비교    F12"),[this]{openReference();});
    menu.addSeparator();
    add(timeline,ko("타임라인 편집기    F10"),[this]{openTimeline();});
    timeline.addSeparator();
    add(timeline, ko("현재 위치에 BPM 설정…"), [this, at] {
        inputValue("BPM", "30-300", String(project.tempoAt(at), 2), [this, at](String s) {
            auto v = s.getDoubleValue();
            if (v < 30 || v > 300) {
                showStatus(ko("BPM은 30~300 사이로 입력하세요."));
                return;
            }
            if (audio.isRecording() || audio.midiRecording()) {
                showStatus(ko("녹음을 마친 뒤 BPM을 바꿀 수 있습니다."));
                return;
            }
            checkpoint();
            project.tempos.push_back({at, v});
            project.rebuildTimeline();
            changed(true);
        });
    });
    add(timeline, ko("현재 위치에 박자 설정…"), [this, at] {
        inputValue(ko("박자"), ko("4/4, 6/8, 12/8…"), "4/4", [this, at](String s) {
            int n = s.upToFirstOccurrenceOf("/", false, false).getIntValue(),
                d = s.fromFirstOccurrenceOf("/", false, false).getIntValue();
            if (n < 1 || n > 64 || d < 1 || d > 64 || (d & (d - 1))) {
                showStatus(ko("박자는 4/4, 6/8처럼 입력하세요. 아래 숫자는 1, 2, 4, 8, 16, 32, 64만 쓸 수 있습니다."));
                return;
            }
            if (audio.isRecording() || audio.midiRecording()) {
                showStatus(ko("녹음을 마친 뒤 박자를 바꿀 수 있습니다."));
                return;
            }
            checkpoint();
            project.meters.push_back({at, n, d});
            project.rebuildTimeline();
            changed(true);
        });
    });
    add(timeline, ko("마커 추가…"), [this, at] {
        inputValue(ko("마커"), ko("이름"), "Marker", [this, at](String name) {
            if (name.isEmpty())
                return;
            checkpoint();
            project.markers.push_back({at, name});
            changed(true);
        });
    });
    for (auto mark : project.markers)
        add(timeline, ko("이동 · ") + mark.name, [this, mark] { audio.seek(mark.beat); });
    add(automation,ko("MIDI Learn · 컨트롤러…"),[this]{openMidiLearn23();});
    add(automation,ko("녹음 설정…"),[this]{openRecording();});
    add(automation,ko("MIDI 컨트롤 트랙…"),[this]{openControlPanel();});
    add(automation,ko("Automation · 전체 레인"),[this]{openUtility(ko("Automation · 전체 레인"),makeAutomationOverview(Place12::track));settingsWindow->setResizeLimits(680,360,2400,1500);});
    add(automation,"Master Automation",[this]{openMasterAutomation();});
    add(automation,ko("Playlist Automation 표시 전환"),[this]{openAutomation();},track()!=nullptr);
    add(
        automation, ko("선택 파트 Automation 열기"),
        [this] { openUtility("Automation", new AutomationView(*this)); }, clip() != nullptr);
    add(
        automation, audio.midiRecording() ? ko("MIDI 녹음 마치기") : ko("MIDI 키보드 녹음"),
        [this] { toggleMidiTake(); }, has);
    add(presets,ko("프리셋 라이브러리…"),[this]{openPresets();});
    add(plugins, ko("추천 설정…"), [this]{openSetup();});
    add(plugins, ko("플러그인 점검…"), [this]{openPluginDiagnostics();});
    add(plugins, ko("플러그인 관리…"), [this]{openPluginManager();});
    add(
        plugins, ko("SF2 파일 열기…"),
        [this] {
            auto id = track()->id;
            chooseAsset("SoundFont", "*.sf2", false, [this, id](File f) {
                if (!track() || track()->id != id)
                    return;
                checkpoint();
                closeTrackEditor23(track()->id);
                auto old = *track();
                track()->grid={};track()->drumPads.clear();
                track()->instrument = "gm";
                track()->samplePatch.clear();
                track()->sampleSwitch = -1;
                track()->pluginXml = f.getFullPathName();
                track()->pluginState = {};
                track()->frozenFile = {};
                auto err = audio.setProject(project, true);
                if (!audio.processor(selectedTrack)) {
                    *track() = old;
                    showError(err);
                }
                changed(true);
            });
        },
        has);
    if (has && track()->instrument == "gm" && clip()) {
        add(plugins, ko("GM Program Change…"), [this] {
            inputValue("GM Program Change", "0-127", "0", [this](String value) {
                if (!clip())
                    return;
                int pc = value.getIntValue();
                if (value.trim().isEmpty() || !value.trim().containsOnly("0123456789") || pc > 127) {
                    showStatus(ko("Program 번호는 0~127 사이로 입력하세요."));
                    return;
                }
                auto *c = clip();
                auto beat = jlimit(0., jmax(0., c->length - .001), audio.position() - c->start);
                checkpoint();
                std::erase_if(c->controls,
                              [&](auto e) { return e.controller == 130 && std::abs(e.beat - beat) < 1.e-7; });
                c->controls.push_back({beat, 130, pc});
                std::stable_sort(c->controls.begin(), c->controls.end(),
                                 [](auto a, auto b) { return a.beat < b.beat; });
                changed(true);
            });
        });
    }
    add(plugins,ko("페달 호환 모드 · 음 길이로 변환"),[this]{
        if(!track())return;checkpoint();track()->gatePedal=!track()->gatePedal;changed(true);
    },has,has&&track()->gatePedal);
    auto rackMenu = [&](bool master) {
        PopupMenu m;
        auto list = audio.plugins.getTypes();
        int ti = master ? -1 : selectedTrack;
        for (auto d : list)
            if (!d.isInstrument)
                add(m, ko("삽입 · ") + d.name, [this, d, master] {
                    auto &rack = master ? project.master.inserts : track()->inserts;
                    if (audio.safePlugins||rack.size() >= limits21::inserts)
                        return;
                    checkpoint();
                    rack.push_back({d.createXml()->toString(), {}, false});
                    changed(true);
                });
        if (master || has) {
            auto &rack = master ? project.master.inserts : track()->inserts;
            for (int i = 0; i < (int)rack.size(); ++i) {
                PluginDescription d;
                if (auto x = parseXML(rack[i].xml))
                    d.loadFromXml(*x);
                PopupMenu fx;
                add(fx,ko("FX Automation…"),[this,i,master]{openFxAutomation(i,master?Place12::master:Place12::track);},audio.effect(ti,i)!=nullptr);
                add(fx, ko("편집창 열기"), [this, i, ti] {
                    if (auto p = audio.effectHandle(ti, i))
                        if (auto *editor = p->getActiveEditor() ? p->getActiveEditor() : p->createEditorAndMakeActive())
                            openUtility(p->getName(), editor,p);
                });
                add(
                    fx, "Bypass",
                    [this, i, master] {
                        auto &r = master ? project.master.inserts : track()->inserts;
                        checkpoint();
                        r[i].bypass = !r[i].bypass;
                        changed(true);
                    },
                    true, rack[i].bypass);
                add(fx, ko("슬롯 제거"), [this, i, master] {
                    audio.captureStates(project,master?-1:selectedTrack);
                    checkpoint();
                    auto &r = master ? project.master.inserts : track()->inserts;
                    if (!isPositiveAndBelow(i,(int)r.size())) return;
                    if(i>0)r[(size_t)i-1].parallelNext=false;
                    r.erase(r.begin() + i);
                    const auto status=audio.setProject(project,true);
                    if(status.isNotEmpty())showStatus(status);
                    mixerChanged();
                });
                m.addSubMenu(String(i + 1) + "  " + d.name, fx);
            }
        }
        if (m.getNumItems() == 0) {
            add(m,ko("추천 플러그인…"),[this]{openSetup({setup::AddOn::essentials,setup::AddOn::supermassive,setup::AddOn::ott});});
            add(m,ko("플러그인 관리…"),[this]{openPluginManager();});
        }
        return m;
    };
    plugins.addSubMenu(ko("트랙 FX"), rackMenu(false), has);
    plugins.addSubMenu("Master FX", rackMenu(true));
    PopupMenu instruments;
    for (auto d : audio.plugins.getTypes())
        if (d.isInstrument)
            add(instruments, d.name, [this, d] {
                if (setup::bundledMonginst(d)) openMonginst(); else setInstrumentPlugin(d);
            }, has);
    plugins.addSubMenu(ko("검색된 악기"), instruments, has && instruments.getNumItems() > 0);
#if JUCE_MAC
    add(plugins, ko("FAMISYNTH-II 엔진 점검…"), [this] {
        chooser = std::make_unique<FileChooser>(ko("점검 결과를 저장할 폴더"),
                                                File::getSpecialLocation(File::userDocumentsDirectory));
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                             [safe = Component::SafePointer<Studio>(this)](const FileChooser &f) {
                                 if (!safe || !f.getResult().isDirectory())
                                     return;
                                 auto dir = f.getResult().getNonexistentChildFile("Fami-check", {});
                                 bool ok = runFamiTests(dir);
                                 safe->showStatus((ok ? ko("엔진 점검 통과 · ") : ko("엔진 점검 실패 · ")) +
                                                  dir.getFullPathName());
                             });
    });
#endif
    for (int bus = 0; bus <= project.busCount; ++bus)
        add(
            route, bus ? String("Bus ") + String::charToString('A' + bus - 1) : String("Master"),
            [this, bus] {
                checkpoint();
                track()->bus = bus;track()->sendsOnly=false;
                changed(true);
            },
            has, has && track()->bus == bus);
    add(
        route, ko("Bus Level…"),
        [this] {
            int b = track()->bus - 1;
            inputValue("Bus Level", "0-200 %", String(roundToInt(project.busLevels[b] * 100)),
                       [this, b](String s) {
                           checkpoint();
                           project.busLevels[b] = jlimit(0.f, 2.f, s.getFloatValue() / 100);
                           mixerChanged();
                       });
        },
        has && track()->bus > 0);
    add(
        route, ko("그룹 접기 / 펼치기"),
        [this] {
            checkpoint();
            int i = track()->bus - 1;
            project.folded[i] = !project.folded[i];
            changed(true);
        },
        has && track()->bus > 0);
    add(
        route, ko("Reverb Send…"),
        [this] {
            inputValue("Reverb Send", "0-100 %", String(roundToInt(track()->send * 100)), [this](String s) {
                if (track()) {
                    checkpoint();
                    track()->send = jlimit(0.f, 1.f, s.getFloatValue() / 100);
                    mixerChanged();
                }
            });
        },
        has);
    add(
        tracks, ko("레퍼런스 트랙으로 지정"),
        [this] {
            checkpoint();
            track()->reference = !track()->reference;
            const auto disconnected = project.validateSidechains();
            if (std::none_of(project.tracks.begin(), project.tracks.end(),
                             [](auto &t) { return t.reference; }))
                project.listenReference = false;
            mixerChanged();
            if (disconnected)
                showStatus(ko("레퍼런스 트랙 지정 · Sidechain 연결 해제 ") + String(disconnected) + ko("개"));
        },
        has, has && track()->reference);
    add(
        tracks, ko("A/B · 레퍼런스 듣기"),
        [this] {
            if(audio.referenceMeter().enabled){
                raiseUtility(ko("레퍼런스 비교"));
                return;
            }
            checkpoint();
            project.listenReference = !project.listenReference;
            mixerChanged();
        },
        std::any_of(project.tracks.begin(), project.tracks.end(), [](auto &t) { return t.reference; }),
        project.listenReference);
    add(
        tracks, ko("트랙 Freeze / 해제"),
        [this] {
            if (track()->frozenFile.isNotEmpty()) {
                checkpoint();
                track()->frozenFile = {};
                changed(true);
            } else
                beginRender("freeze");
        },
        has);
    add(tracks, ko("트랙 Bounce"), [this] { beginRender("bounce"); }, has && project.tracks.size() < limits21::tracks);
    add(
        tracks, ko("Time Stretch…"),
        [this] {
            inputValue("Time Stretch", ko("맞출 길이 (beat) · 0은 원본 속도"),
                       String(project.audioLength(*audioClip()), 2),
                       [this](String s) { stretchAudio(s.getDoubleValue()); });
        },
        audioClip() != nullptr);
    tracks.addSubMenu(ko("그룹 · Bus · Send"), route, has);
    add(
        meters, ko("마스터 출력 보호"),
        [this] {
            checkpoint();
            project.protectOutput = !project.protectOutput;
            mixerChanged();
        },
        true, project.protectOutput);
    add(
        meters, ko("측정 피크에 −6 dB 여유 주기"),
        [this] {
            float peak = audio.inputPeak.load();
            if (peak > .5012f) {
                checkpoint();
                project.master.gain *= .5012f / peak;
                mixerChanged();
                audio.resetMeters();
            }
        },
        audio.inputPeak.load() > .5012f);
    add(meters, ko("미터 초기화"), [this] { audio.resetMeters(); });
    for (int law : {0, 3, 6})
        add(
            meters, "Pan law   " + String(-law) + " dB",
            [this, law] {
                checkpoint();
                project.panLaw = law;
                mixerChanged();
            },
            true, project.panLaw == law);
    add(render, ko("전체 믹스 내보내기…"), [this] { showExportDialog(false); });
    add(render, ko("트랙별 스템 내보내기…"), [this] { showExportDialog(true); });
    for (int sr : {44100, 48000, 96000})
        add(
            render, String(sr / 1000., 1) + " kHz", [this, sr] { exportRate = sr; },
            !exportMp3 || sr <= 48000, exportRate == sr);
    for (int bits : {16, 24})
        add(render, String(bits) + " bit", [this, bits] { exportBits = bits; }, true, exportBits == bits);
    add(render, "WAV", [this] { exportFlac = exportMp3 = false; }, true, !exportFlac && !exportMp3);
    add(
        render, "FLAC",
        [this] {
            exportFlac = true;
            exportMp3 = false;
        },
        true, exportFlac);
    add(
        render, "MP3",
        [this] {
            exportMp3 = true;
            exportFlac = false;
            if (exportRate > 48000)
                exportRate = 48000;
        },
        true, exportMp3);
    add(presets, ko("프로젝트 템플릿 저장…"), [this] {
        chooseAsset(ko("템플릿 저장"), "*.hwt", true, [this](File f) {
            audio.captureStates(project);
            auto result = writeProject(f.withFileExtension("hwt"), project);
            if (result.failed())
                showError(result.getErrorMessage());
        });
    });
    add(presets, ko("템플릿에서 새 프로젝트…"), [this] {
        confirmDiscard([this] {
            chooseAsset(ko("템플릿 열기"), "*.hwt", false, [this](File f) {
                if (busy() || audio.isRecording() || audio.midiRecording()) {
                    showStatus(ko("작업이나 녹음을 마친 뒤 다시 열어 주세요."));
                    return;
                }
                Project p;
                auto r = readProject(f, p);
                if (r.failed()) {
                    showError(r.getErrorMessage());
                    return;
                }
                applyProject(p);
                currentFile = File();
                history.clear();
                future.clear();
                dirty = true;
            });
        });
    });
    add(
        presets, ko("트랙 프리셋 저장…"),
        [this] {
            chooseAsset(ko("트랙 프리셋 저장"), "*.hwtrack", true, [this](File f) {
                if (!track())
                    return;
                audio.captureStates(project,selectedTrack);
                Project p;
                auto t = *track();
                t.clips.clear();t.automationClips.clear();t.fxBindings.clear();t.folder={};
                t.audioClips.clear();
                t.frozenFile = {};
                t.freezeStamp = {};
                // Track presets are portable; a key from this project is not.
                t.disconnectSidechain();t.outputPair=0;t.outputSourceId.clear();
                t.reference = t.solo = t.mute = false;
                p.tracks = {t};
                auto r = writeProject(f.withFileExtension("hwtrack"), p);
                if (r.failed())
                    showError(r.getErrorMessage());
            });
        },
        has);
    add(
        presets, ko("트랙 프리셋 적용…"),
        [this] {
            chooseAsset(ko("트랙 프리셋 열기"), "*.hwtrack", false, [this](File f) {
                Project p;
                auto r = readProject(f, p);
                if (!track())
                    return;
                if (r.failed() || p.tracks.size() != 1) {
                    showError(r.failed() ? r.getErrorMessage() : ko("트랙 프리셋 파일을 선택하세요."));
                    return;
                }
                checkpoint();
                closeTrackEditor23(track()->id);
                auto t = p.tracks.front();
                t.id = track()->id;
                drumOut::renew(t);
                t.reference = track()->reference;
                t.mute = track()->mute;
                t.solo = track()->solo;
                t.folder=track()->folder;t.automationClips=track()->automationClips;t.fxBindings=track()->fxBindings;
                for(size_t i=0;i<t.inserts.size();++i)
                    t.inserts[i].uid=i<track()->inserts.size()&&track()->inserts[i].xml==t.inserts[i].xml?
                        track()->inserts[i].uid:Uuid().toString();
                t.clips = track()->clips;
                t.audioClips = track()->audioClips;
                // Connections to other tracks belong to this project, not to the preset.
                t.sidechainId=track()->sidechainId;t.sidechainExtra=track()->sidechainExtra;
                t.outputSourceId=track()->outputSourceId;t.outputPair=track()->outputPair;
                for(size_t i=0;i<t.inserts.size();++i)
                    t.inserts[i].sidechain=i<track()->inserts.size()&&track()->inserts[i].xml==t.inserts[i].xml&&track()->inserts[i].sidechain;
                *track() = std::move(t);
                project.busCount=jmax(project.busCount,minimumBusCount22(project));
                audio.setProject(project, true);
                changed(true);
            });
        },
        has);
    menu.addSubMenu(ko("템포 · 박자 · 마커"), timeline);
    menu.addSubMenu(ko("Automation · MIDI 녹음"), automation);
    menu.addSubMenu(ko("플러그인 · FX"), plugins);
    menu.addSubMenu(ko("트랙 · 라우팅"), tracks);
    menu.addSubMenu("Master", meters);
    menu.addSubMenu(ko("내보내기 설정"), render);
    menu.addSubMenu(ko("템플릿 · 프리셋"), presets);
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&toolsButton),
                       [safe = Component::SafePointer<Studio>(this), actions](int i) {
                           if (safe && !safe->busy() && isPositiveAndBelow(i - 1, (int)actions->size()))
                               (*actions)[i - 1]();
                       });
}
} // namespace hw
