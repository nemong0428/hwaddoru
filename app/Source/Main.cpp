#include "FirstRun.h"
#include "LocalBuild21.h"
#include "SetupScan.h"
#include "PluginDiagnostics.h"
#include "Studio.h"
#include "Fami.h"
#include "TextInput.h"
#include "Isolated22.h"
#include "Update.h"
namespace hw {
class App : public juce::JUCEApplication {
public:
    ~App() override {local21::handoff();update::handoff();}
    const juce::String getApplicationName() override { return "Hwaddoru"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override {
        if(diagnostics::isCommand(getCommandLineParameterArray()))return true;
        isolate22::letRunningCopyForward();
        return false;
    }
    void initialise(const juce::String& args) override {
        const auto command=getCommandLineParameterArray();
        if(diagnostics::isCommand(command)){
            setApplicationReturnValue(diagnostics::execute(command));
            quit();return;
        }
        installKoreanTranslations();
        auto tokens=juce::StringArray::fromTokens(args,true);tokens.removeEmptyStrings();
        if(tokens.size()>0&&tokens[0]=="--self-test") {
            const auto path=tokens.size()>1?juce::File(tokens[1].unquoted()):juce::File::getCurrentWorkingDirectory().getChildFile("test-results");
            setApplicationReturnValue(runSelfTests(path)?0:1);quit();return;
        }
        appearance=std::make_unique<Theme>();
        juce::LookAndFeel::setDefaultLookAndFeel(appearance.get());
        textInput=std::make_unique<TextInput>();
       #if defined(HWADDORU_UPDATE_TESTS) && HWADDORU_UPDATE_TESTS
        for(int i=tokens.size();--i>=0;)if(tokens[i].startsWith("--update-test=")){
            update::setTestSource(tokens[i].fromFirstOccurrenceOf("=",false,false).unquoted());tokens.remove(i);
        }
       #endif
        pending=requestedFile(args);
        juce::KnownPluginList installed;
        if(setup::load(installed)) startStudio();
        else setupWindow=std::make_unique<SetupWindow>([this]{ startStudio(); });
    }
    struct SetupWindow final : juce::DocumentWindow {
        SetupWindow(std::function<void()> ready)
            : DocumentWindow("Hwaddoru",studio_ui::bg,closeButton) {
            setUsingNativeTitleBar(true);
            setContentOwned(makeFirstRun(std::move(ready)),true);
            centreWithSize(getWidth(),getHeight());
            setVisible(true);
        }
        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    juce::File pending;
    std::unique_ptr<TextInput> textInput;
    std::unique_ptr<SetupWindow> setupWindow;
    void startStudio() {
        window=std::make_unique<Window>();
        setupWindow.reset();
        if(pending.existsAsFile()) window->studio->loadFile(pending);
        else if(!window->studio->offerSamples())window->studio->openStart25(true);
        window->studio->beginUpdates();
    }
    void shutdown() override {textInput.reset();setupWindow.reset();window.reset();update::shutdown();juce::LookAndFeel::setDefaultLookAndFeel(nullptr);appearance.reset();}
    void systemRequestedQuit() override {if(window)window->studio->requestClose([this]{quit();});else quit();}
    // macOS delivers every file opened from the Finder here, also the one that started the app.
    void anotherInstanceStarted(const juce::String& args) override {
        const auto file=requestedFile(args);
        if(setupWindow)isolate22::bringForward(*setupWindow);
        if(!window){if(file!=juce::File())pending=file;return;}
        isolate22::bringForward(*window);
        if(file!=juce::File())window->studio->openFromOutside(file);
    }
    static juce::File requestedFile(const juce::String& args) {
        auto tokens=juce::StringArray::fromTokens(args,true);tokens.removeEmptyStrings();
        for(const auto& token:tokens){
            const auto path=token.unquoted();
            if(juce::File::isAbsolutePath(path)&&juce::File(path).hasFileExtension("hwaddoru;mid;midi")&&juce::File(path).existsAsFile())return juce::File(path);
        }
        return {};
    }
    struct Window : ViewWindow, juce::MenuBarModel {
        Studio* studio;
        // The native window is made once, after the slow start. Windows hands the foreground to the
        // first window of a new program, and replacing that window gave it back to the Explorer.
        Window():ViewWindow("Hwaddoru",juce::Colour(0xff11151c),allButtons,false){
            setUsingNativeTitleBar(true);studio=new Studio();studio->restoreScale25();setContentOwned(studio,true);setResizable(true,false);addToDesktop();setResizeLimits(1120,520,2560,1600);const auto* display=juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();auto area=display?display->userBounds.toNearestInt():juce::Rectangle<int>(0,0,1320,870);centreWithSize(juce::jmin(1320,area.getWidth()-24),juce::jmin(870,area.getHeight()-64));studio->workspace.restore(*this,"main");setVisible(true);studio->grabKeyboardFocus();
            #if JUCE_MAC
            juce::MenuBarModel::setMacMainMenu(this);
            #else
            setMenuBar(this);
            #endif
        }
        ~Window() override {
            studio->workspace.remember(*this,"main");
            #if JUCE_MAC
            juce::MenuBarModel::setMacMainMenu(nullptr);
            #else
            setMenuBar(nullptr);
            #endif
        }
        juce::StringArray getMenuBarNames() override {return {juce::String::fromUTF8("프로젝트"),juce::String::fromUTF8("편집"),juce::String::fromUTF8("창"),juce::String::fromUTF8("재생"),juce::String::fromUTF8("도움말")};}
        juce::PopupMenu getMenuForIndex(int index,const juce::String&) override {
            juce::PopupMenu m;auto add=[&](int id,const char* name){m.addItem(id,juce::String::fromUTF8(name));};
            if(index==0){add(66,"시작 화면…");add(1,"새 프로젝트");add(2,"프로젝트 열기...");add(3,"저장");add(4,"다른 이름으로 저장...");add(55,"프로젝트 이동 점검 · 파일 수집…");add(64,"미사용 오디오 정리…");m.addSeparator();add(8,"MIDI 불러오기...");add(5,"오디오 가져오기...");add(6,"MIDI 내보내기...");add(7,"오디오 내보내기...");}
            if(index==1){add(10,"실행 취소");add(11,"다시 실행");m.addSeparator();add(12,"음표 모두 선택");add(13,"음표 복사");add(14,"음표 붙여넣기");add(15,"음표 삭제");add(16,"Quantize");m.addSeparator();add(17,"재생 위치에서 파트 나누기");m.addSeparator();m.addItem(18,juce::String::fromUTF8("트랙 추가"),studio->project.tracks.size()<limits21::tracks);m.addItem(19,juce::String::fromUTF8("트랙 삭제"),studio->track()!=nullptr);m.addSeparator();m.addItem(41,"Mute    M",studio->track()!=nullptr,studio->track()&&studio->track()->mute);m.addItem(42,"Solo    S",studio->track()!=nullptr,studio->track()&&studio->track()->solo);add(43,"전체 Mute 해제    Shift+M");add(44,"전체 Solo 해제    Shift+S");}
            if(index==2){add(26,"Playlist    F5");add(60,"트랙 설정    Shift+F3");add(61,"즐겨찾기    Shift+F8");add(62,"창 배치 초기화");add(65,"화면 모드 · 배율…");m.addSeparator();add(27,"Channel Rack    F6");add(20,"Piano Roll · Audio Editor    F7");add(28,"Browser    F8");add(21,"Mixer    F9");add(56,"Sound FX    Shift+F9");add(57,"출력 설정    Shift+F10");add(29,"타임라인 편집기    F10");add(48,"Layer    F11");add(49,"레퍼런스 비교    F12");add(50,"샘플 브라우저");add(51,"녹음 설정…");add(52,"그룹 · Send");add(53,"출력 분석");add(54,"Master Automation");add(22,"악기 편집    F4");m.addSeparator();add(23,"편집창 모두 닫기");add(24,"오디오 설정...");add(58,"오디오 진단…");add(25,"작곡 도구");add(46,"프리셋 라이브러리");add(47,"Parametric EQ");add(45,"플러그인 셋업…");add(59,"플러그인 점검…");}
            if(index==3){add(30,"재생 / 일시정지");add(31,"처음으로");add(32,"녹음 / 녹음 끝");}
            if(index==4){add(40,"화또루 사용법");add(63,"작업 환경 관리…");m.addSeparator();m.addItem(67,studio->updateLabel());add(68,"화또루 정보 · 라이선스…");}return m;
        }
        void menuItemSelected(int id,int) override {if(studio->busy())return;switch(id){case 68:studio->showCredits();break;case 63:studio->openMaintenance();break;case 67:studio->openUpdates();break;case 60:studio->toggleTrackInspector();break;case 61:studio->favoriteMenu();break;case 62:studio->resetWorkspace();break;case 58:studio->openAudioDiagnostics();break;case 59:studio->openPluginDiagnostics();break;case 56:studio->openSoundFx();break;case 57:studio->openMasterTools();break;case 55:studio->openTransferCheck();break;case 51:studio->openRecording();break;case 52:studio->openRoutingMatrix();break;case 53:studio->openAnalysis();break;case 54:studio->openMasterAutomation();break;case 48:studio->openLayers();break;case 49:studio->openReference();break;case 50:studio->openSampleBrowser();break;case 46:studio->openPresets();break;case 47:studio->openEq();break;case 45:studio->openSetup();break;case 29:studio->keyPressed(juce::KeyPress(juce::KeyPress::F10Key));break;case 26:toFront(true);studio->arrangement.grabKeyboardFocus();break;case 27:studio->openChannelRack();break;case 28:studio->openBrowser();break;case 25:studio->toolsMenu();break;case 66:studio->openStart25();break;case 64:studio->openCleanup25();break;case 65:studio->displayMenu25();break;case 1:studio->newProject(false);break;case 2:studio->openProject();break;case 3:studio->saveProject();break;case 4:studio->saveProject(true);break;case 5:studio->importAudio();break;case 6:studio->exportMidi();break;case 7:studio->exportAudio();break;case 8:studio->importMidiDialog();break;case 10:studio->undo();break;case 11:studio->redo();break;case 12:studio->piano.selectAll();break;case 13:studio->piano.copyNotes();break;case 14:studio->piano.pasteNotes();break;case 15:studio->piano.removeSelected();break;case 16:studio->piano.quantize();break;case 17:studio->splitPart(studio->audio.position());break;case 18:studio->addTrack();break;case 19:studio->deleteTrack();break;case 20:studio->openEditor();break;case 21:studio->openMixer();break;case 22:studio->openInstrument();break;case 23:studio->closeFloatingEditors();break;case 24:studio->audioSettings();break;case 30:studio->togglePlayback();break;case 31:studio->audio.seek(0);break;case 32:studio->toggleRecord();break;case 40:studio->openHelp();break;case 41:studio->toggleTrackMute();break;case 42:studio->toggleTrackSolo();break;case 43:studio->clearTrackFlags(false);break;case 44:studio->clearTrackFlags(true);break;default:break;}}

        void closeButtonPressed() override {JUCEApplication::getInstance()->systemRequestedQuit();}
    };
    std::unique_ptr<Theme> appearance;
    std::unique_ptr<Window> window;
};
}
#if JUCE_MAC
JUCE_CREATE_APPLICATION_DEFINE(hw::App)
int main(int argc,char* argv[]) {
    if(argc>1) {
        juce::StringArray command;
        for(int i=1;i<argc;++i)command.add(juce::String::fromUTF8(argv[i]));
        if(hw::diagnostics::isCommand(command)){
            juce::ScopedJuceInitialiser_GUI gui;
            // TransformProcessType aborts in a headless login session. Only workers
            // spawned by our interactive app need to hide their Dock icon.
            if(std::getenv("HWADDORU_GUI_SESSION"))juce::Process::setDockIconVisible(false);
            return hw::diagnostics::execute(command);
        }
    }
    if(argc>1&&juce::String(argv[1])=="--fami-test"){hw::installKoreanTranslations();return hw::runFamiTests(juce::File::getCurrentWorkingDirectory().getChildFile(argc>2?argv[2]:"fami-test-results"))?0:1;}
    // Pure model/audio checks do not require a WindowServer session.
    if(argc>1&&juce::String(argv[1])=="--self-test") {
        const auto dir=juce::File::getCurrentWorkingDirectory().getChildFile(argc>2?argv[2]:"test-results");
        hw::installKoreanTranslations();
        return hw::runSelfTests(dir)?0:1;
    }
    ::setenv("HWADDORU_GUI_SESSION","1",1);
    juce::JUCEApplicationBase::createInstance=&juce_CreateApplication;
    return juce::JUCEApplicationBase::main(argc,(const char**)argv);
}
#else
START_JUCE_APPLICATION(hw::App)
#endif
