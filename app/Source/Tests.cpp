#include "Folders21.h"
#include "SearchText.h"
#include "Isolated22.h"
#include "ProjectFile27.h"
#if __has_include("AudioTests23.inc")
#include "Spectral23.h"
#include "LoudnessTarget23.h"
#endif
#include "BusRouting.h"
#include "Groove22.h"
#include "Mpe22.h"
#include "MixTools.h"
#include "Workspace20.h"
#include "ColourFx14.h"
#include "Space14.h"
#include "ReverbRest.h"
#include "PlaylistEdits.h"
#include "Sound25.h"
#include "TempoDelay.h"
#include "Recording.h"
#include "Layers.h"
#include "LayerEngine.h"
#include "ChipPanel13.h"
#include "Browser.h"
#include "SampleBrowser.h"
#include "Reference.h"
#include "PresetLibrary.h"
#include "FxAutomation.h"
#include "ParametricEq.h"
#include "SetupScan.h"
#include "FirstRun.h"
#include "InstrumentLabel.h"
#include "GuidePractice.h"
#include "Update.h"
#include "AudioEdits.h"
#include "Browser.h"
#include "Patterns.h"
#include "ChannelRack.h"
#include "DrumSampler.h"
#include "DrumSamplerEditor.h"
#include "Dynamics.h"
#include "Audio.h"
#include "NativePool22.h"
#include "AudioStream19.h"
#include "SampleLibrary.h"
#include "EditOps.h"
#include "NoteFilter17.h"
#include "NoteTools18.h"
#include "TrackScroll.h"
#include "TransferCheck.h"
#include "AudioDiagnostics.h"
#include "PluginDiagnostics.h"
#include "PluginCheck.h"
#include "Shortcuts.h"
#include "RenderWorker.h"
#include "AudioThread.h"
#include "Resample.h"
#include "Fami.h"
#include "AudioSettings28.h"
#include <iostream>
namespace hw {
using namespace juce;
#include "DeviceTests28.inc"
namespace projectsearch { bool verify(); }
bool verifySampleReading(const juce::File&);
bool verifyLateSamples();
bool verifyPlaylistEditing();
bool verifyMixer18();
bool verifyCustomKeys18(const juce::File&);
bool verifyAutomationClips();
bool verifyPianoUpgrade();
bool verifyPiano09();
bool verifyFx09();
bool verifyMidi12();
bool verifyPianoSelection();
bool verifyVelocity15();
bool verifyVoiceActivity12();
bool verifyAudioEditor12();
bool verifyPlaylistUpgrade();
bool verifyTimelineEdits();
bool verifyPianoLanes();
bool verifySessionFiles(const File&);
#include "GridKitTests.inc"
#include "UpgradeTests21.inc"
#include "EngineLimits21.inc"
bool runSelfTests(const File& dir){
    dir.createDirectory();StringArray report;int failed=0;
    auto check=[&](bool ok,const String& name){report.add((ok?"PASS  ":"FAIL  ")+name);if(!ok)++failed;};
    if(dir.getChildFile("isolated-libraries").existsAsFile()){
        const auto data=dir.getChildFile("data");
        if(data.isSymbolicLink())return false;
        setSampleTestRoot21(data);
        // Exercise the production installer against local media only. Never
        // contact a release server or change the current user's registration.
        const auto plan=dir.getChildFile("install-test.txt");
        if(plan.existsAsFile()){
            StringArray lines;plan.readLines(lines);
            if(lines.size()<2||!File::isAbsolutePath(lines[0]))return false;
            update::Service local;
            for(int i=1;i<lines.size();++i){
                const auto id=lines[i].trim();
                if(id.isEmpty())continue;
                const auto result=local.installLibrary(id,File(lines[0]),false);
                std::cout<<id<<" "<<(result.wasOk()?local.state().sampleLine:result.getErrorMessage())<<"  "
                         <<sampleInfo21(id).patches<<" patches"<<std::endl;
                if(result.failed())return false;
            }
            return true;
        }
    }
    // Most checks play faster than real time, and even faster than the disk.
    const std::vector<std::shared_ptr<const void>> samplesRead{assumeSamplesRead("salamander"),
        assumeSamplesRead("salamander","SalamanderGrandPianoV3Retuned.sfz"),assumeSamplesRead("vsco2","ViolinEns-KS.sfz"),
        assumeSamplesRead("vsco2","ViolinEnsSusVib.sfz")};
    check(verifyLibraryFolders21(dir),"Independent sample roots, relinking, combined pack migration and partial damage");
    verifyUpgrade21(dir,check);
#if __has_include("AudioTests27.inc")
#include "AudioTests27.inc"
#endif
#if __has_include("EditTests27.inc")
#include "EditTests27.inc"
#endif
#if __has_include("FilesTests27.inc")
#include "FilesTests27.inc"
#endif
#include "DataTests28.inc"
#include "ReviewTests28.inc"
    testAudioSettings28(dir,check);
    {
        Theme theme;
        auto* oldTheme=&LookAndFeel::getDefaultLookAndFeel();
        LookAndFeel::setDefaultLookAndFeel(&theme);
        const ScopeGuard resetTheme{[oldTheme]{LookAndFeel::setDefaultLookAndFeel(oldTheme);}};
        const auto profile=dir.getChildFile("start-"+Uuid().toString());
        profile.createDirectory();
        int action=0;
        std::unique_ptr<Component> view(project25::makeStart(profile,[&](int n,File){action=n;}));
        view->setLookAndFeel(&theme);
        auto shot=[&](const String& name){
            auto image=view->createComponentSnapshot(view->getLocalBounds());
            FileOutputStream out(dir.getChildFile(name+".png"));
            return out.openedOk()&&out.setPosition(0)&&out.truncate().wasOk()&&PNGImageFormat().writeImageToStream(image,out);
        };
        auto* list=view->findChildWithID("projectList25");
        bool good=list&&!list->isVisible()&&shot("Start");
        view->setSize(630,370);
        int i=0;
        for(auto name:{"startEmpty","startTracks","startFile","startLibrary","startPlugins","startGuide"}){
            auto* b=dynamic_cast<Button*>(view->findChildWithID(name));
            if(!b||!b->isVisible()||!view->getLocalBounds().contains(b->getBounds())){good=false;break;}
            b->onClick();++i;good&=action==(i>3?i+1:i);
        }
        check(good&&shot("StartSmall"),"Fresh start hides empty history and exposes six working actions at minimum size");
        const auto recent=profile.getChildFile("recent.hwaddoru");
        const auto pins=profile.getChildFile("favorite-projects25.txt");
        const bool prepared=writeProjectSnapshot(recent,blankProject()).wasOk()&&pins.replaceWithText(recent.getFullPathName());
        view.reset(project25::makeStart(profile,[&](int n,File){action=n;}));
        view->setLookAndFeel(&theme);
        auto* history=dynamic_cast<ListBox*>(view->findChildWithID("projectList25"));
        auto* search=dynamic_cast<TextEditor*>(view->findChildWithID("projectSearch25"));
        for(int k=0;history&&history->getListBoxModel()->getNumRows()==0&&k<40;++k)MessageManager::getInstance()->runDispatchLoopUntil(25);
        bool found=prepared&&history&&history->isVisible()&&history->getListBoxModel()->getNumRows()==1&&search&&search->isVisible();
        if(found){search->setText("no-match-test",false);search->onTextChange();found=history->getListBoxModel()->getNumRows()==0;}
        check(found,"Returning start reads pinned projects and retains working search and preview list");
    }
#if __has_include("CoreTests27.inc")
#include "CoreTests27.inc"
#endif
#include "MixTests22.inc"
#if __has_include("AudioTests23.inc")
#include "AudioTests23.inc"
#endif
#if __has_include("EditTests23.inc")
#include "EditTests23.inc"
#endif
#if __has_include("StudioTests23.inc")
#include "StudioTests23.inc"
#endif
#if __has_include("PianoTests25.inc")
#include "PianoTests25.inc"
#endif
#if __has_include("SoundTests25.inc")
#include "SoundTests25.inc"
#endif
{
    Project sample,decoded;sample.tracks.resize(1);sample.tracks[0].instrument="gm";
    sample.tracks[0].velocityCurve25=2.f;sample.rebuildTimeline();
    auto good=encode(sample);auto target=dir.getChildFile("response25.hwaddoru");
    bool ok=writeProjectSnapshot(target,sample).wasOk();auto source=target.loadFileAsString();
    for(auto value:{var(0.24),var(4.01),var("1.0"),var(true)}){
        good["tracks"][0].getDynamicObject()->setProperty("velocityCurve",value);
        ok=ok&&decode(good,decoded).failed();
    }
    sample.tracks[0].velocityCurve25=std::numeric_limits<float>::quiet_NaN();
    check(ok&&writeProjectSnapshot(target,sample).failed()&&target.loadFileAsString()==source,
          "Reject malformed velocity settings without overwriting a valid project");
}
#include "RecTests22.inc"
#include "MidiTests22.inc"
#include "AutoTests22.inc"
    const auto shift=ModifierKeys::shiftModifier,cmd=ModifierKeys::commandModifier;
    check(shortcutFor(KeyPress('M'))==Shortcut::mute&&shortcutFor(KeyPress('S'))==Shortcut::solo&&shortcutFor(KeyPress('S',cmd,0))==Shortcut::save,"Mute/Solo keys stay separate from the Save shortcut");
    check(shortcutFor(KeyPress('M',shift,0))==Shortcut::clearMute&&shortcutFor(KeyPress('S',shift,0))==Shortcut::clearSolo&&shortcutFor(KeyPress('S'),true)==Shortcut::none,"Shift clears track flags while text entry never triggers track shortcuts");
    check(shortcutFor(KeyPress(KeyPress::downKey,ModifierKeys::altModifier,0))==Shortcut::nextTrack&&shortcutFor(KeyPress(KeyPress::backspaceKey,cmd|shift,0))==Shortcut::deleteTrack&&shortcutFor(KeyPress('M',cmd,0))==Shortcut::none,"Track navigation and deletion require exact shortcut modifiers");
    MixOutput transparent;transparent.prepare(48000);float l=.5f,r=-.25f;transparent.process(l,r,1);
    check(l==.5f&&r==-.25f,"Normal output remains linear instead of receiving permanent tanh distortion");
    l=8;r=4;transparent.process(l,r,1);check(std::abs(l-.98f)<1.e-6&&std::abs(r/l-.5f)<1.e-6,"Overload protection bounds the peak and preserves the stereo ratio");
    TrackScroll wheel;int row=0;
    for(int i=0;i<10;++i)row=wheel.move(row,24,-.025,true,false,i*16);
    check(row==3,"Trackpad scrolling follows accumulated distance, not event count");
    const int afterScroll=row;
    for(int i=0;i<100;++i)row=wheel.move(row,24,.001,true,true,160+i*16);
    check(row==afterScroll,"Opposite momentum tail cannot scroll the track list back upward");
    check(wheel.move(row,24,0,true,false,3000)==row,"Zero-delta end-of-scroll events do not move the track list");
    row=wheel.move(row,24,.1,true,false,3100);
    check(row==afterScroll-1,"A deliberate reverse scroll responds immediately after momentum");
    wheel.reset();row=wheel.move(24,24,-4,true,false,4000);row=wheel.move(row,24,.1,true,false,4016);
    check(row==23,"Scrolling beyond the last track does not accumulate a sticky overscroll");
    wheel.reset();row=wheel.move(10,24,-.1171875,false,false,5000);
    check(row==11&&wheel.move(row,24,.1171875,false,false,5016)==10,"A mouse-wheel detent moves one row in either direction");
    check(wheel.move(24,0,0,true,false,6000)==0,"Track removal or viewport growth clamps the visible range safely");
    {
        const auto blank=blankProject();
        const auto noTracks=[](const Project& project){
            return project.tracks.empty() && project.controlTracks.empty();
        };
        check(noTracks(blank),"Blank projects have no tracks, clips or instruments");
        auto reopened=starterProject();
        const auto file=dir.getChildFile("blank.hwaddoru");
        check(writeProjectSnapshot(file,blank).wasOk() && readProject(file,reopened).wasOk() && noTracks(reopened),
              "Saving and reopening a blank project keeps it empty");
    }
    auto p=starterProject(); Project restored;
    check(p.tracks.size()==4&&p.tracks[3].midiChannel==10&&
          std::all_of(p.tracks.begin(),p.tracks.end(),[](auto& t){return t.clips.size()==1&&t.clips.front().notes.empty();}),"The optional four-track template contains no prewritten performance");
#include "DefaultPianoTests.inc"
    check(diagnostics::verify(),"Isolated VST3 checks reject failed, missing and malformed responses and distinguish silent blocks");
    check(verifyPluginReport(),"Plug-in check reports save exact bytes and never replace an existing file");
    check(verifyTextRepair(dir),"Emoji halves are joined on input and repaired in saved text");
    {
        // A project that already holds halves must save valid text and keep its Korean names.
        const String half=String::charToString(0xd83c),moon=String::charToString(0x1f319);
        Project typed,opened;typed.title=String::fromUTF8("작은별");typed.tracks.resize(1);
        typed.tracks[0].name=String::fromUTF8("피아노 ")+half+String::charToString(0xdf19);typed.rebuildTimeline();
        const auto file=dir.getChildFile("emoji.hwaddoru");
        const auto matches=[&]{return readProject(file,opened).wasOk()&&opened.title==typed.title&&opened.tracks[0].name==String::fromUTF8("피아노 ")+moon;};
        bool ok=writeProject(file,typed).wasOk()&&file.loadFileAsString().contains(moon)&&matches();
        // The same file as an earlier version wrote it.
        const auto old=file.loadFileAsString().replace(moon,half+String::charToString(0xdf19));
        ok=ok&&file.replaceWithData(old.toRawUTF8(),old.getNumBytesAsUTF8())&&!file.loadFileAsString().contains(typed.title)&&matches();
        check(ok,"Projects saved with emoji halves reopen with all Korean text intact");
    }
    check(isolate22::verifyEditorPlacement(),"Plug-in windows open with their title bar on screen");
   #if JUCE_WINDOWS
    // On macOS these checks run without an application, so no window can open.
    check(verifyNotice(),"Error messages return at once instead of painting a half-loaded project");
    check(isolate22::verifyTitleClickFocus(),"Shortcuts and half-typed names survive activating a window by its title bar");
    {
        // Off the message thread, as in the app.
        bool entered=false,refused=false,left=false;
        std::thread([&]{
            AudioThreadClass priority;const bool before=priority.joined()||priority.refused();
            priority.live(true);entered=priority.joined();refused=priority.refused();
            priority.live(false);left=!before&&!priority.joined()&&!priority.refused();
        }).join();
        check(entered!=refused&&left,"Threads the audio callback waits for join its scheduling class only while live"+
            String(refused?" (turned off on this PC)":""));
    }
   #endif
    check(verifySampleReading(dir),"Sample heads and played notes are read ahead once, including damaged files");
    check(verifyLateSamples(),"Live notes wait, fade and continue instead of playing samples that have not been read");
    check(verifyAudioDiagnostics(),"Audio diagnostics reset and peak, driver limits, counters and report privacy");
    check(update::verify(),"Update versions, trusted sources, archive paths, unpacking and rollback");
    check(verifySetupPanel(),"Optional setup controls, consent cancellation and project-only suggestions");
    check(setup::verifySetupScan(),"Optional setup, empty and partial caches, vendor identity and add-ons");
    {
        PluginDescription d;
        d.name="Vial";d.pluginFormatName="VST3";d.manufacturerName="Vial Audio";
        d.uniqueId=0x436dbb48;d.isInstrument=true;
        Track synth;synth.instrument="vst3";synth.pluginState="state";
        InstrumentLayer layer;
        auto canLayer=[&]{
            synth.pluginXml=d.createXml()->toString();
            return layerPatch(synth,layer)&&layer.instrument=="vial"&&layer.state==synth.pluginState;
        };
        d.fileOrIdentifier="C:\\Hwaddoru\\Instruments\\PlugIns\\Vial.vst3";
        const bool win=canLayer();
        d.fileOrIdentifier="/Applications/Hwaddoru.app/Contents/PlugIns/Vial.vst3";
        check(win&&canLayer(),"Mac and Windows Vial tracks preserve their synth state in Layer");
        d.uniqueId=1234;
        const bool otherId=canLayer();
        d.uniqueId=0x436dbb48;d.manufacturerName="Other";
        check(!otherId&&!canLayer(),"Do not match another instrument by Vial filename or label");
    }
    #include "SoundTests14.inc"
    check(verifyMasterTools14(),"Master sample limiter, monitor matrices, bypass and offline isolation");
    check(verifyRoomReverb(),"Track, bus and send reverbs give the same samples as juce::Reverb");
    check(verifySpace14(),"Track reverb defaults, pre-delay, width, low cut, reset and automation");
    check(verifyColour14(),"Filter, drive, crusher, stereo chorus, deterministic render and bypass");
    check(verifyChipPanel13(),"SANA Layer state, envelope, waveform blend and slot undo");
    check(verifyDelay13(),"Tempo delay, ping pong, high cut and project round-trip");
    check(verifyLayers13(),"Velocity zones, fades, response curves, overlapping keys, stereo delay and v12 compatibility");
    check(verifyLayers10(),"Layer mixer, playback, calibrated gain, macro processing and file compatibility");
    check(verifyReference10(),"Matched reference monitor, selection, transition, routing and export separation");
    check(verifyBrowser10(),"Browser roles, search, assignments and grouping");
    check(verifySampleBrowser10(),"Local sample library, filtering, waveforms and preview transport");
    check(verifyVoiceActivity12(),"Active voice tracking, GM rendering and release parity");
    check(verifyLevelMeter(),"A silent input shows no lit blocks in the audio settings");
    check(verifyRecording12(),"Audio recording plans, latency, count-in and take timing");
    check(verifyPianoSelection(),"Piano roll selection filters, onset voices and navigation");
    check(notefilter::verify(),"Note filter pitch names, velocity bounds, lengths, Multi rows, loop endpoints and set operations");
    check(notes18::verify(dir),"MIDI Transform and motif library preserve velocity, pan, mute, probability and validate stored data");
    {
        TemporaryFile view(dir.getChildFile("workspace-"+Uuid().toString()+".json"));
        Workspace20 state,copy;
        state.file=view.getFile();state.height=79;state.inspector=true;
        state.favorites={"newTrack","inspect"};state.windows["mixer"]={-1210,45,1130,783};
        const bool written=state.save();copy.load(view.getFile());
        check(written&&copy.inspector&&copy.height==79&&copy.windows==state.windows&&copy.favorites==state.favorites,
              "Restore local studio window positions, inspector, density and favorites");
        view.getFile().replaceWithText(R"({"version":1,"height":-1,"windows":{"mixer":"0 0 999999 0"}})");
        copy.load(view.getFile());
        check(copy.windows.empty()&&copy.height==36,"Reject corrupt window dimensions and constrain row height");
    }
    check(verifyCustomKeys18(dir),"Custom shortcuts, reserved keys, duplicates and local persistence");
    check(verifyMixer18(),"Mixer snapshots, channel strip and linked fader edits");
    check(verifyVelocity15(),"Velocity curves, simultaneous notes, scaling, range and mix");
    check(verifyMidi12(),"Piano roll scale snap, Humanize, Strum, Legato and Groove");
    check(verifyAudioEditor12(),"Audio transient detection, warp mapping, source-safe slicing and takes");
    check(verifyMatrix12(),"Group routing, sends only, reference exclusion and dormant sends");
    check(verifyMixTools12(),"Stereo scope, phase correlation, mono compatibility and master spectrum");
    check(verifyFx09(),"Track and master inserts, fader rides, parameter gestures and project migration");
    check(automation::verifyWriting(),"Automation punch, FX identity, bus paths, cycle prevention and v8 migration");
    check(verifyPresetLibrary09(),"Preset library, search, storage, scope, identity and rollback");
    check(verifyEq09(),"Parametric EQ, transitions, analyzer and project persistence");
    check(verifyPiano09(),"Piano Roll selection modes, gesture tools and controller edits");
    check(verifyPianoUpgrade(),"Multi-part Piano Roll selection, constrained edits and per-note pan");
    const auto u8=[](const char* text){return String::fromUTF8(text);};
    check(!folders21::contains(u8("간주/기타"),u8("가사"))&&folders21::contains(u8("가사/기타"),u8("가사"))&&
          !holdsText(u8("몽인스트"),u8("노조미"))&&holdsText(u8("몽인스트"),u8("인스"))&&!startsWithText(u8("용량"),u8("용어집"))&&
          replaceText(u8("‘가Ⅱ’"),u8("Ⅱ"),"ii")==u8("‘가ii’"),"Korean folder names and words match on whole characters");
    {
        // Changing one of two folders that end alike leaves the other, also after two reopenings.
        Project q;q.tracks.resize(3);
        q.tracks[0].folder=u8("가사/기타");q.tracks[1].folder=u8("간주/기타");q.tracks[2].folder=u8("가사");
        const auto before=q;
        folders21::Plan plan;
        bool ok=folders21::remap(q,u8("가사"),u8("노랫말"),false,plan)==folders21::Status::ok;
        if(ok)plan.commit(q);
        const auto file=dir.getChildFile(u8("한글 폴더.hwaddoru"));
        Project one,two;
        ok=ok&&writeProject(file,q).wasOk()&&readProject(file,one).wasOk()&&writeProject(file,one).wasOk()&&readProject(file,two).wasOk();
        for(const auto* r:{&q,&one,&two})ok=ok&&r->tracks.size()==3&&r->tracks[0].folder==u8("노랫말/기타")&&
            r->tracks[1].folder==u8("간주/기타")&&r->tracks[2].folder==u8("노랫말")&&r->tracks[1].id==before.tracks[1].id;
        check(ok,"Renaming a Korean folder keeps a similar one through two reopenings");
    }
    check(verifyPlaylistUpgrade(),"Time selection, split envelopes, folders and range ripple across tempo maps");
    check(verifyAutomationClips(),"Automation curves, clip slicing, track folders, per-note pan, v7 migration and overlap guards");
    check(verifyAutomationEngine(),"Automated mixer, seek, render and native per-note pan");
    check(verifyRoutingModel(),"Mixer routing remembers stable key sources across save, reorder, deletion and older projects");
    check(verifyInsertSidechain(),"Stereo and mono VST3-style auxiliary buses, disconnected inputs and safe fallback");
    check(verifyTimelineEdits(),"Timeline editor updates tempo, meter and markers without overwriting duplicates");
    check(projectsearch::verify(),"Project search, MIDI/audio, layers, exact track number, meter and bounded results");
    check(verifyPlaylistEditing(),"Playlist typed cross-track moves, clipboard, safe trim and deliberate overlap");
    check(verifyPianoLanes(),"Controller drawing, ramp, pedal and pitch bend");
    check(verifyLatencyCompensation(),"PDC aligns parallel dry/wet returns, 525-sample insert and 314-sample key paths, post trim, muted source, track and Master");
    {
        // The editor reads the plug-in list many times a second. It must neither wait
        // for the audio lock nor silence a block when something holds it for a moment.
        auto engine=std::make_unique<AudioEngine>();
        engine->prepare(48000,480);
        Project one;one.tracks.resize(1);one.tracks[0].instrument="audio"; // Needs no samples.
        const bool loaded=engine->setProject(one,true).isEmpty();
        auto hold=[&](int ms,auto&& use){
            // With ms at 0 the lock stays until the work is done, so a slow PC cannot
            // change the result. The time limit only prevents a hang.
            WaitableEvent held,done;
            std::thread other([&]{const ScopedLock lock(engine->guard);held.signal();
                if(!ms){done.wait(5000);return;}
                const auto until=Time::getMillisecondCounterHiRes()+ms;while(Time::getMillisecondCounterHiRes()<until){}});
            held.wait();use();done.signal();other.join();
        };
        double waited=1.e9;
        hold(0,[&]{
            const auto from=Time::getMillisecondCounterHiRes();
            engine->processor(0);engine->effectHandle(-1,0);engine->containsEffect23(nullptr);
            engine->voiceDemand(0);engine->outputPairs22(0);engine->retainProcessor22(0);
            waited=Time::getMillisecondCounterHiRes()-from;
        });
        check(loaded&&waited<4000,"Editor queries do not wait for the audio lock");
        AudioBuffer<float> block(2,480);
        bool played=false,gaveUp=false;
        for(int i=0;i<40&&!played;++i){
            engine->dropouts=0;
            hold(1,[&]{engine->process(block,0,480);});
            played=engine->dropouts==0;
        }
        engine->dropouts=0;
        hold(0,[&]{engine->process(block,0,480);});
        gaveUp=engine->dropouts==1;
        check(played&&gaveUp,"Audio block survives a lock held for a moment and gives up on a long one");
    }
    check(verifyLoopWrap28(),"Loop wrap and start spare Vial the All Sound Off, while seek and stop still cut");
    check(verifySampleStart28(),"Playback waits briefly for samples that are still being read, also in layers");
    check(verifyDynamics(),"Linked compressor and high-pass at 44.1 and 96 kHz");
    check(verifyBrowserCatalog(),"GM and sample browser search and track assignment");
    check(verifyGridKitProject(dir),"Step Grid and sampler state, kit migration, invalid pads and portable media");
    check(verifyDrumSampler(),"Drum Sampler voices, trims, choke, preview, live edits and WAV export");
    check(verifyKitOutputs11(),"Drum Sampler channels: exact sum, choke, mute, solo, latency, sends, detector, reopening and removal");
    check(verifyBusStrips12(),"Bus strips: old modes, sends, solo, stems, curves, detectors, loops and reopening");
    check(verifyOutputs12(),"Outputs of this computer: lost and restored jacks stay silent, never mixed into Main");
    check(verifyCues12(),"Headphone mixes: level, pan, click, latency, fade, lost jacks, and no trace in Main or a file");
    check(verifyStemList12(),"Stem list: final files add up, buses in the middle and pads show what they repeat");
    check(verifyBusEdits12(),"Bus edits: removal, returns, effect curves, signal path, song sections and snapshots");
    check(verifyBusTiming12(),"Bus strips: 525 and 314 samples of latency meet on time, with detector, reverb and Master");
    check(verifyDrumLayers11(),"Drum sampler: velocity layers, round robin, envelope, swing, repeats, MIDI export and reopening");
    check(verifyTakeKeys11(),"Loop recording keeps an early first note, a held pedal and the downbeat, and ends with its device");
    check(verifyLoopTake11(),"MIDI loop recording: overdub, replace, takes, edges, pedal, cancel, count-in, latency and reopening");
    check(verifyDrumSamplerEditor(),"Drum Sampler pad assignment and kit preset round trip");
    check(verifyRackEditing(),"Step Grid range paste, linked clips, protected cells, meter and dense delete");
    {
        Clip sample; sample.notes={{0,2,60,.7f},{1,1,67,.5f}}; edit::Selection keys{0};
        check(edit::splitNotes(sample,keys,.75)&&keys==edit::Selection{0,2}&&sample.notes[0].length==.75&&sample.notes[2].length==1.25,"Split retains both selected halves");
        check(edit::glueNotes(sample,keys)&&keys==edit::Selection{0}&&sample.notes.size()==2&&sample.notes[0].length==2,"Glue preserves other pitches");
        sample.notes.push_back({1.25,.75,60,.8f});
        check(edit::trimOverlaps(sample,keys)&&sample.notes[0].length==1.25&&sample.notes[1].length==1,"Trim ends at the next same-pitch onset");
    }
    {
        auto test=p;
        auto all=patterns::aligned(test,test.tracks[0].clips[0]);
        auto copies=patterns::repeat(test,all,8,true);
        auto& t=test.tracks[0]; auto& source=t.clips[1];
        source.notes.push_back({0,1,60,.7f}); source.controls.push_back({.5,7,63});source.linearLanes.insert(7);
        patterns::synchronise(test,0,1);
        check(copies.size()==4 && t.clips[0].notes==source.notes && t.clips[0].start==0 && source.start==8 &&
              t.clips[0].controls==source.controls && test.tracks[1].clips[0].notes.empty(),"Linked multi-track pattern sync preserves offsets and isolates instruments");
        t.highPassHz=88;t.compressorThreshold=-24;t.compressorRatio=3;t.makeupDb=2;t.compressorAttack=19;t.compressorRelease=207;
        Project back;
        check(decode(encode(test),back).wasOk()&&JSON::toString(encode(test))==JSON::toString(encode(back)),"Pattern links and dynamics round-trip in project v8");
        check(patterns::repeat(test,copies,8,false).size()==4 && t.clips[2].patternId.isEmpty()&&!patterns::canRepeat(test,copies,65536,true),"Independent duplicates and timeline limits");
        edit::split(t,1,10);
        check(t.clips[1].patternId.isEmpty()&&t.clips[2].patternId.isEmpty(),"Split makes both pieces independent");
        auto old=encode(p); old.getDynamicObject()->setProperty("version",4);
        int i=0; for(auto name:{"piano","bell","pad","drums"})(*old["tracks"].getArray())[i++].getDynamicObject()->setProperty("instrument",name);
        check(decode(old,back).wasOk()&&back.tracks[0].instrument=="salamander"&&back.tracks[1].gmProgram==10&&back.tracks[2].gmProgram==89&&back.tracks[3].midiChannel==10,"v4 instruments migrate to sampler and GM");
    }
    p.tracks[1].clips[0].notes={{0,2,60,.8f}};
    check(decode(encode(p),restored).wasOk()&&JSON::toString(encode(p))==JSON::toString(encode(restored)),"Project JSON round-trip retains notes, tracks, loop and mixer");
    auto invalid=encode(p);invalid.getDynamicObject()->setProperty("version",99);const auto before=JSON::toString(encode(restored));
    check(decode(invalid,restored).failed()&&before==JSON::toString(encode(restored)),"Unsupported project is rejected without replacing the open project");
    auto bounded=encode(p);bounded.getDynamicObject()->setProperty("bpm",1000000.);Project boundedResult;
    check(decode(bounded,boundedResult).wasOk()&&boundedResult.bpm==300,"Tempo values are bounded on load");
    const auto projectFile=dir.getChildFile("Single-note check.hwaddoru");
    check(writeProject(projectFile,p).wasOk()&&readProject(projectFile,restored).wasOk(),"Atomic project file save and reopen");
    Track t;Clip c;c.length=4;c.notes={{0,.1,60,.8f},{.1,.1,64,.5f},{.2,1,67,.8f}};t.clips.push_back(c);
#include "ScheduleTests21.inc"
    MidiBuffer a,b;schedule(t,0,100,.001,false,a);schedule(t,.1,100,.001,false,b);
    int onsA=0,onsB=0,offsB=0;for(const auto e:a)onsA+=e.getMessage().isNoteOn();for(const auto e:b){onsB+=e.getMessage().isNoteOn();offsB+=e.getMessage().isNoteOff();}
    check(onsA==1&&onsB==1&&offsB==1,"MIDI events on block boundaries occur exactly once");
    MidiBuffer chase;schedule(t,.5,100,.001,true,chase);int chased=0;for(const auto e:chase)if(e.getMessage().isNoteOn()&&e.getMessage().getNoteNumber()==67)++chased;
    check(chased==1,"Seeking inside a sustaining note chases that note");
    MidiFile mf;mf.setTicksPerQuarterNote(480);MidiMessageSequence seq;
    seq.addEvent(MidiMessage::tempoMetaEvent(500000),0);seq.addEvent(MidiMessage::timeSignatureMetaEvent(3,4),0);
    auto on=MidiMessage::noteOn(1,72,.7f);on.setTimeStamp(240);seq.addEvent(on);auto off=MidiMessage::noteOff(1,72);off.setTimeStamp(960);seq.addEvent(off);seq.updateMatchedPairs();mf.addTrack(seq);
    const auto midiFile=dir.getChildFile("import-test.mid");midiFile.deleteFile();{FileOutputStream out(midiFile);mf.writeTo(out);}
    Project imported;auto importResult=importMidi(midiFile,imported);
    check(importResult.wasOk()&&imported.bpm==120&&imported.beatsPerBar==3&&imported.tracks.size()==1&&imported.tracks[0].clips[0].notes[0].start==.5&&imported.tracks[0].clips[0].notes[0].length==1.5,"MIDI import preserves tempo, meter, note onset and duration");
    auto midiFixture=[&](const String& name,MidiFile& data,int type=1){
        auto f=dir.getChildFile(name);f.deleteFile();FileOutputStream stream(f);data.writeTo(stream,type);stream.flush();return f;
    };
    auto eventAt=[](MidiMessage message,double tick){message.setTimeStamp(tick);return message;};
    MidiFile type0;type0.setTicksPerQuarterNote(480);MidiMessageSequence mixed;
    mixed.addEvent(MidiMessage::textMetaEvent(3,String::fromUTF8("별빛")));
    mixed.addEvent(eventAt(MidiMessage::noteOn(1,60,(uint8)80),240));
    mixed.addEvent(eventAt(MidiMessage::noteOn(10,36,(uint8)100),240));
    mixed.addEvent(eventAt(MidiMessage::noteOn(10,36,(uint8)0),360));
    mixed.addEvent(eventAt(MidiMessage::noteOff(1,60),720));type0.addTrack(mixed);
    Project splitMidi;MidiImportInfo midiInfo;
    auto type0Path=midiFixture("channels-type0.mid",type0,0);
    check(importMidi(type0Path,splitMidi,&midiInfo).wasOk()&&splitMidi.tracks.size()==2&&splitMidi.tracks[0].instrument=="gm"&&splitMidi.tracks[1].midiChannel==10&&splitMidi.tracks[0].name==String::fromUTF8("별빛 · Ch 1")&&splitMidi.tracks[1].clips[0].notes[0].length==.25,"Type 0 MIDI splits melodic/drum channels, reads UTF-8 names and zero-velocity note offs");
    check(splitMidi.bpm==120&&splitMidi.beatsPerBar==4&&midiInfo.noteCount==2,"MIDI without tempo or meter uses the standard 120 BPM and 4/4 defaults");
    MidiFile changing;changing.setTicksPerQuarterNote(480);MidiMessageSequence later;
    later.addEvent(eventAt(MidiMessage::tempoMetaEvent(1000000),960));changing.addTrack(later);
    MidiMessageSequence initial=mixed;initial.addEvent(MidiMessage::tempoMetaEvent(400000));initial.addEvent(MidiMessage::timeSignatureMetaEvent(6,8));
    initial.addEvent(MidiMessage::controllerEvent(1,64,127));initial.addEvent(MidiMessage::programChange(1,10));initial.addEvent(MidiMessage::pitchWheel(1,9000));
    initial.addEvent(eventAt(MidiMessage::noteOn(1,80,(uint8)100),900));changing.addTrack(initial);
    Project changes;MidiImportInfo changesInfo;
    check(importMidi(midiFixture("changes.mid",changing),changes,&changesInfo).wasOk()&&changes.bpm==150&&changes.beatsPerBar==6&&changes.denominator==8&&changes.tempoAt(2)==60&&changesInfo.notices.size()==1,"MIDI imports 6/8, later tempo and expressions while reporting unpaired notes");
    {
        MidiFile sounds;sounds.setTicksPerQuarterNote(480);MidiMessageSequence bass,banked;
        bass.addEvent(MidiMessage::programChange(1,38));bass.addEvent(eventAt(MidiMessage::programChange(1,40),960));
        bass.addEvent(eventAt(MidiMessage::noteOn(1,40,(uint8)100),0));bass.addEvent(eventAt(MidiMessage::noteOff(1,40),480));sounds.addTrack(bass);
        banked.addEvent(MidiMessage::controllerEvent(2,0,8));banked.addEvent(MidiMessage::programChange(2,5));
        banked.addEvent(eventAt(MidiMessage::noteOn(2,60,(uint8)100),0));banked.addEvent(eventAt(MidiMessage::noteOff(2,60),480));sounds.addTrack(banked);
        const auto programs=[](const Project& p,size_t t){
            std::vector<int> values;for(const auto& e:p.tracks[t].clips[0].controls)if(e.controller==130)values.push_back(e.value);return values;
        };
        Project one,two;const auto again=dir.getChildFile("programs-again.mid");
        check(importMidi(midiFixture("programs.mid",sounds),one).wasOk()&&one.tracks.size()==2&&one.tracks[0].gmProgram==38&&one.tracks[1].gmProgram==5&&
              programs(one,0)==std::vector<int>{38,40}&&programs(one,1)==std::vector<int>{5}&&
              writeMidi(again,one).wasOk()&&importMidi(again,two).wasOk()&&two.tracks.size()==2&&two.tracks[0].gmProgram==38&&two.tracks[1].gmProgram==5&&
              programs(two,0)==programs(one,0)&&programs(two,1)==programs(one,1),"The first MIDI program names the track sound and is not repeated by export and import");
        Project names;names.tracks.resize(2);names.tracks[0].name="Kit";names.tracks[1].name="Kit Bounce";
        check(bounceTitle({}, "Kit")=="Kit Bounce"&&bounceTitle(names,"Kit")=="Kit Bounce 2","A bounce is named after its track without repeating a name");
    }
    MidiFile laterOnly;laterOnly.setTicksPerQuarterNote(480);laterOnly.addTrack(mixed);laterOnly.addTrack(later);
    check(importMidi(midiFixture("late-tempo.mid",laterOnly),changes,&changesInfo).wasOk()&&changes.bpm==120,"A later tempo event does not replace the MIDI default starting tempo");
    MidiFile balanceMidi;balanceMidi.setTicksPerQuarterNote(480);MidiMessageSequence conductor,firstMix,secondMix;
    conductor.addEvent(MidiMessage::controllerEvent(1,10,0));balanceMidi.addTrack(conductor);
    firstMix.addEvent(MidiMessage::controllerEvent(1,7,127));firstMix.addEvent(MidiMessage::controllerEvent(1,11,64));
    firstMix.addEvent(MidiMessage::controllerEvent(1,64,127));firstMix.addEvent(eventAt(MidiMessage::controllerEvent(1,64,0),1440));
    firstMix.addEvent(MidiMessage::noteOn(1,60,(uint8)100));firstMix.addEvent(eventAt(MidiMessage::noteOff(1,60),480));balanceMidi.addTrack(firstMix);
    secondMix.addEvent(MidiMessage::controllerEvent(1,7,32));secondMix.addEvent(MidiMessage::noteOn(1,60,(uint8)100));secondMix.addEvent(eventAt(MidiMessage::noteOff(1,60),480));balanceMidi.addTrack(secondMix);
    {
        MidiFile unique;unique.setTicksPerQuarterNote(480);
        unique.addTrack(conductor);unique.addTrack(firstMix);
        Project one;MidiImportInfo details;
        auto imported=importMidi(midiFixture("dedicated.mid",unique),one,&details);
        auto sound=one;applyControlTracks(sound);
        check(imported.wasOk()&&one.tracks.size()==1&&one.controlTracks.size()==1&&
              one.controlTracks[0].targetId==one.tracks.front().id&&!buildMidiMix(sound.tracks[0]).empty()&&
              buildMidiMix(sound.tracks[0]).front().pan<-.99f&&!details.notices.isEmpty(),
              "Dedicated MIDI controller track remains distinct and feeds its unique channel owner");
        check(verifyControlTracks19(dir),"Controller-only MIDI and independent lanes round-trip with targets, same-tick priority and limits");
        auto temp=emptyProject();
        auto& t=temp.tracks[0];auto& c=t.clips[0];
        c.notes={{0,.25,60,1,0,true,100},{0,.25,62,1,0,false,45}};
        temp.markers={{0,"Intro",4}};
        Project loaded;
        auto doc=encode(temp);
        check((int)doc["version"]==15&&decode(JSON::parse(JSON::toString(doc)),loaded).wasOk()&&
              loaded.markers.front().colour==4&&loaded.tracks[0].clips[0].notes==c.notes,"Format 15 retains note mute, probability and marker colour");
        int emitted=0;bool pairs=true;
        for(uint32_t pass=0;pass<256;++pass){
            MidiBuffer on,off,seek;
            schedule(t,0,100,.001,false,on,{},1.e100,false,false,pass);
            schedule(t,.2,100,.001,false,off,{},1.e100,false,false,pass);
            schedule(t,.15,50,.001,true,seek,{},1.e100,false,false,pass);
            const int expect=playsNote(t,c,c.notes[1],pass)?1:0;emitted+=expect;
            pairs&=on.getNumEvents()==expect&&off.getNumEvents()==expect&&seek.getNumEvents()==expect;
            for(const auto& m:on)pairs&=m.getMessage().getNoteNumber()==62;
        }
        check(pairs&&emitted>0&&emitted<256,"Repeatable probability gates onset, release and chase together while muted notes remain silent");
        c.notes[1].probability=100;
        auto path=dir.getChildFile("mute-roundtrip.mid");
        check(writeMidi(path,temp).wasOk()&&importMidi(path,loaded).wasOk()&&loaded.tracks[0].clips[0].notes.size()==1&&
              loaded.tracks[0].clips[0].notes[0].pitch==62,"Muted single notes are excluded from MIDI output");
    }
    Project balance;auto balanceFile=midiFixture("balance.mid",balanceMidi);
    check(importMidi(balanceFile,balance).wasOk()&&balance.tracks.size()==2&&balance.tracks[0].space==0&&balance.tracks[0].gain==.7f,"MIDI imports controller data with clean reverb and shared import headroom");
    auto mixA=buildMidiMix(balance.tracks[0]),mixB=buildMidiMix(balance.tracks[1]);
    check(std::abs(mixA.front().gain-std::pow(64.f/127,2))<1.e-6&&std::abs(mixB.front().gain-std::pow(32.f/127,2))<1.e-6&&mixA.front().pan==0&&mixB.front().pan==0,"Type 1 control-only track cannot overwrite independent note tracks sharing a MIDI channel");
    const auto sustained=sustainedTrack(balance.tracks[0]);
    check(sustained.clips[0].notes[0].length==3&&balance.tracks[0].clips[0].notes[0].length==1&&sustainedTrack(balance.tracks[1]).clips[0].notes[0].length==1,"Sustain extends playback only on the owning track and leaves editable note lengths unchanged");
    MidiBuffer heldNote;schedule(sustained,2,128,.001,true,heldNote);bool heldOn=false;for(const auto&e:heldNote)heldOn|=e.getMessage().isNoteOn();
    check(heldOn,"Seeking into a pedal-held note restores its sound");
    Project balanceReload;check(decode(encode(balance),balanceReload).wasOk()&&JSON::toString(encode(balance))==JSON::toString(encode(balanceReload)),"Project round trip retains embedded and independent MIDI controllers");
    const auto balanceExport=dir.getChildFile("balance-export.mid");Project balanceRound;
    check(writeMidi(balanceExport,balance).wasOk()&&importMidi(balanceExport,balanceRound).wasOk()&&std::abs(buildMidiMix(balanceRound.tracks[0]).front().gain-mixA.front().gain)<1.e-6&&sustainedTrack(balanceRound.tracks[0]).clips[0].notes[0].length==3,"MIDI export/reimport preserves both balance and pedal data");
    auto splitBalance=balance.tracks[0];edit::split(splitBalance,0,.5);
    check(splitBalance.clips.size()==2&&splitBalance.clips[1].controls.size()>0&&std::abs(buildMidiMix(splitBalance).back().gain-mixA.front().gain)<1.e-6,"Splitting a part carries its controller state to the right-hand part");
    auto unchanged=JSON::toString(encode(changes));
    auto invalidMidi=dir.getChildFile("invalid.mid");invalidMidi.replaceWithText("not a MIDI file");
    check(importMidi(invalidMidi,changes).failed()&&unchanged==JSON::toString(encode(changes)),"Malformed MIDI is rejected without modifying the destination project");
    check(importMidi(midiFixture("independent-type2.mid",type0,2),changes).failed()&&unchanged==JSON::toString(encode(changes)),"Independent Type 2 MIDI is rejected without replacing the project");
    MidiFile smpte; smpte.setSmpteTimeFormat(25,40);smpte.addTrack(mixed);
    check(importMidi(midiFixture("smpte.mid",smpte),changes).failed(),"Unsupported SMPTE timing returns an explicit error");
    auto merged=p;const auto oldId=merged.tracks[0].id;const auto oldCount=merged.tracks.size();const auto oldTempo=merged.bpm;
    check(appendMidi(merged,splitMidi,8).wasOk()&&merged.tracks.size()==oldCount+2&&merged.bpm==oldTempo&&merged.tracks[0].id==oldId&&merged.tracks[oldCount].clips[0].start==8&&merged.tracks[oldCount].id!=splitMidi.tracks[0].id,"Adding MIDI preserves existing tracks and tempo, offsets parts and gives new tracks unique IDs");
    Project full;full.tracks.resize(limits21::tracks);auto fullBefore=JSON::toString(encode(full));
    check(appendMidi(full,splitMidi,0).failed()&&fullBefore==JSON::toString(encode(full)),"Track-capacity errors leave the whole destination unchanged");
    auto mergedBefore=JSON::toString(encode(merged));
    check(appendMidi(merged,splitMidi,65535).failed()&&appendMidi(merged,splitMidi,-1).failed()&&mergedBefore==JSON::toString(encode(merged)),"Invalid and out-of-range MIDI insertion positions are rejected atomically");
    Project exported;exported.title="MIDI round trip";exported.bpm=135;exported.beatsPerBar=3;
    Track melody;melody.name=String::fromUTF8("멜로디");Clip phrase;phrase.start=6;phrase.length=6;
    phrase.notes={{.5,1,60,80.f/127},{1.5,1,60,100.f/127},{5.5,2,64,.5f},{7,1,70,.8f}};melody.clips.push_back(phrase);exported.tracks.push_back(melody);
    Track drums;drums.instrument="gm";drums.midiChannel=10;drums.name="Drums";Clip hit;hit.length=3;hit.notes={{0,.25,36,1}};drums.clips.push_back(hit);exported.tracks.push_back(drums);
    auto roundFile=dir.getChildFile("round-trip.mid");Project roundMidi;
    check(writeMidi(roundFile,exported).wasOk()&&importMidi(roundFile,roundMidi).wasOk()&&roundMidi.tracks.size()==2&&roundMidi.tracks[0].name==melody.name&&roundMidi.tracks[1].midiChannel==10&&std::abs(roundMidi.bpm-135)<.001&&roundMidi.beatsPerBar==3,"MIDI export/reimport preserves track names, drum routing, tempo and meter");
    const auto& roundNotes=roundMidi.tracks[0].clips[0].notes;
    check(roundNotes.size()==3&&roundNotes[0].start==6.5&&roundNotes[0].length==1&&roundNotes[1].start==7.5&&roundNotes[1].length==1&&roundNotes[2].start==11.5&&roundNotes[2].length==.5&&std::abs(roundNotes[0].velocity-80.f/127)<.0001,"MIDI round-trip preserves absolute timing and velocity, clips notes to part bounds and keeps retriggers distinct");
    MidiFile raw;{auto in=roundFile.createInputStream();raw.readFrom(*in,false);}
    bool correctOrder=false,drumChannel=false;
    for(int ti=0;ti<raw.getNumTracks();++ti){const auto* tr=raw.getTrack(ti);for(int i=0;i<tr->getNumEvents();++i){const auto& m=tr->getEventPointer(i)->message;if(m.isNoteOn()&&m.getNoteNumber()==36)drumChannel=m.getChannel()==10;if(i+1<tr->getNumEvents()){const auto& n=tr->getEventPointer(i+1)->message;if(m.isNoteOff()&&n.isNoteOn()&&m.getTimeStamp()==n.getTimeStamp())correctOrder=true;}}}
    check(raw.getTimeFormat()==960&&correctOrder&&drumChannel,"Export uses 960 PPQ and writes note-off before same-tick retriggers with drums on channel 10");
    Project noNotes;Track audioOnly;audioOnly.instrument="audio";noNotes.tracks.push_back(audioOnly);auto protectedFile=dir.getChildFile("keep-existing.mid");protectedFile.replaceWithText("keep this file");
    check(writeMidi(protectedFile,noNotes).failed()&&protectedFile.loadFileAsString()=="keep this file","Empty/audio-only MIDI export does not overwrite an existing destination");
    check(writeMidi(dir.getChildFile("missing-folder/output.mid"),exported).failed(),"MIDI export reports an unwritable destination");
    AudioEngine engine;engine.prepare(48000,256);auto errors=engine.setProject(p,true);
    check(errors.isEmpty(),"Starter instruments initialize, including native SANA");
    AudioBuffer<float> block(2,256);engine.setPlaying(true);float energy=0,peak=0;bool finite=true;
    for(int i=0;i<400;++i){engine.process(block,0,256);energy+=block.getRMSLevel(0,0,256);peak=jmax(peak,block.getMagnitude(0,256));for(int ch=0;ch<2;++ch)for(int j=0;j<256;++j)finite&=std::isfinite(block.getSample(ch,j));}
    check(energy>1&&peak>.01f&&peak<=1&&finite,"Mixed audio is non-silent, finite and bounded");
    engine.captureStates(p);check(p.tracks[1].pluginState.isNotEmpty(),"SANA patch state captured into project");
    AudioEngine stateEngine;stateEngine.prepare(48000,256);stateEngine.setProject(p,true);auto p2=p;stateEngine.captureStates(p2);
    check(p2.tracks[1].pluginState==p.tracks[1].pluginState,"SANA patch state survives a fresh processor instance");
    auto loopProject=emptyProject();loopProject.loopStart=1;loopProject.loopEnd=2;loopProject.bpm=120;engine.setProject(loopProject,true);engine.seek(1.999);engine.setPlaying(true);engine.process(block,0,256);
    check(engine.position()>=1&&engine.position()<1.02,"Playback wraps at loop end without losing the block remainder");
    engine.setPatternRange({4,6});engine.seek(5.999);engine.process(block,0,256);
    check(engine.position()>=4&&engine.position()<4.02,"Pattern wrap uses temporary range");
    engine.setPatternRange({});engine.seek(1.999);engine.process(block,0,256);
    check(engine.position()>=1&&engine.position()<1.02,"Song restores existing loop after pattern playback");
    for(auto& tr:loopProject.tracks)tr.mute=true;engine.setProject(loopProject,true);for(int i=0;i<32;++i)engine.process(block,0,256);
    check(block.getMagnitude(0,256)==0,"Muted tracks produce silence");
    engine.setPlaying(false);engine.process(block,0,256);const double stopped=engine.position();engine.process(block,0,256);
    check(engine.position()==stopped,"Stopped transport does not advance");
    {
        auto patternsOnly=emptyProject("gm");patternsOnly.loop=false;
        engine.setProject(patternsOnly,true); engine.setPatternRange({2,3});engine.offline=true;
        engine.seek(0);engine.setPlaying(true);engine.process(block,0,256);
        check(engine.position()>0&&engine.position()<.1,"Offline render ignores the pattern audition range");
        engine.setPlaying(false);engine.setPatternRange({});engine.offline=false;
        auto gm=patternsOnly;gm.tracks[0].gmProgram=38;gm.tracks[0].clips.front().notes.push_back({0,.5,60,.7f});
        Project importedPatch;auto patchFile=dir.getChildFile("program.mid");
        check(writeMidi(patchFile,gm).wasOk()&&importMidi(patchFile,importedPatch).wasOk()&&
              !importedPatch.tracks.empty()&&importedPatch.tracks.front().instrument=="gm"&&
              importedPatch.tracks.front().pluginXml.isEmpty()&&!importedPatch.tracks.front().clips.empty()&&
              std::any_of(importedPatch.tracks.front().clips.front().controls.begin(),importedPatch.tracks.front().clips.front().controls.end(),
                          [](auto e){return e.controller==130&&e.value==38;}),"Browser GM patch travels via MIDI Program Change");
    }
    auto previewProject=emptyProject("sana");previewProject.tracks[0].space=0;
    engine.setProject(previewProject,true);engine.preview(0,72,.8f);float previewPeak=0;
    for(int i=0;i<400;++i){engine.process(block,0,256);if(i<30)previewPeak=jmax(previewPeak,block.getMagnitude(0,256));}
    check(previewPeak>.001f&&block.getMagnitude(0,256)<.0001f,"Stopped-transport SANA note preview sounds and then releases without a stuck note");
    AudioEngine render;render.prepare(48000,512);p.loop=false;render.setProject(p,true);
    const auto wav=dir.getChildFile("Single-note check.wav");const auto rendered=render.exportWav(wav,p.endBeat());
    WavAudioFormat wavFormat;std::unique_ptr<AudioFormatReader> reader(wavFormat.createReaderFor(wav.createInputStream().release(),true));
    check(rendered.wasOk()&&reader&&reader->sampleRate==48000&&reader->bitsPerSample==24&&reader->numChannels==2&&reader->lengthInSamples/48000.>p.endBeat()*60/126.&&reader->lengthInSamples/48000.<p.endBeat()*60/126.+30.1,"Offline export writes full-length 48 kHz / 24-bit stereo WAV with tail");
    writeProject(projectFile,p);
    // Multi-note editing keeps the musical relationships at bounds.
    Clip group;group.length=8;group.notes={{1,1,60,.7f},{3,2,64,.8f}};auto originals=group.notes;edit::Selection both{0,1};
    edit::move(group,originals,both,-10,100);
    check(group.notes[0].start==0&&group.notes[1].start==2&&group.notes[1].pitch-group.notes[0].pitch==4&&group.notes[1].pitch==127,"Group movement clamps as a unit at timeline and MIDI pitch boundaries");
    group.notes=originals;edit::resize(group,originals,both,10);
    check(group.notes[0].length==4&&group.notes[1].length==5,"Group resizing preserves length differences at part boundary");
    group.notes=originals;edit::resize(group,originals,both,-.5,true);
    check(group.notes[0].start==.5&&group.notes[0].start+group.notes[0].length==2&&group.notes[1].start+group.notes[1].length==5,"Left-edge resizing preserves note ends");
    auto copied=edit::copy(group,both);auto added=edit::paste(group,copied,6);
    check(added.size()==1&&group.notes.back().start==6&&group.notes.back().length==1.5,"Clipboard paste is relative and bounded by the destination part");
    Clip timing;timing.length=4;timing.notes={{.29,.25,61,.5f}};edit::quantize(timing,{0},.25,.5,0);
    check(std::abs(timing.notes[0].start-.27)<1.e-8,"Quantize strength moves halfway toward the chosen grid");
    edit::scalePitch(timing,{0},0,1);check(timing.notes[0].pitch==60,"Scale correction maps C sharp to C in C major");
    Track splitTrack;Clip spanning;spanning.start=4;spanning.length=4;spanning.notes={{1,2,60,.8f}};splitTrack.clips.push_back(spanning);edit::split(splitTrack,0,6);
    check(splitTrack.clips.size()==2&&splitTrack.clips[0].notes[0].length==1&&splitTrack.clips[1].notes[0].start==0&&splitTrack.clips[1].notes[0].length==1,"Splitting a MIDI part preserves both halves of a crossing note");
    auto* stable=stateEngine.processor(1);stateEngine.setProject(p,true);
    check(stable==stateEngine.processor(1),"Restoring an unchanged project reuses its existing instrument instance");
    auto removed=p;removed.tracks.clear();Project emptyRestored;
    check(decode(encode(removed),emptyRestored).wasOk()&&emptyRestored.tracks.empty(),"Deleting the last track survives save/load without creating a replacement track");
    stateEngine.setPlaying(false);auto emptyError=stateEngine.setProject(emptyRestored,true);stateEngine.process(block,0,256);
    check(emptyError.isEmpty()&&stateEngine.processor(0)==nullptr&&block.getMagnitude(0,256)==0,"Removing all tracks releases instruments and produces silence");
    stateEngine.setProject(p,true);auto undoRemoved=p;stateEngine.captureStates(undoRemoved);
    check(JSON::toString(encode(undoRemoved))==JSON::toString(encode(p)),"Restoring the pre-deletion snapshot recovers notes, mixer and instrument state");
    const auto fixture=dir.getChildFile("audio-fixture.wav");fixture.deleteFile();
    {std::unique_ptr<OutputStream> stream=fixture.createOutputStream();auto writer=wavFormat.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(24000).withNumChannels(1).withBitsPerSample(24));AudioBuffer<float> signal(1,48000);for(int i=0;i<48000;++i)signal.setSample(0,i,.2f);writer->writeFromAudioSampleBuffer(signal,0,48000);}
    verifyEngineLimits21(fixture,check);
    if(dir.getChildFile("require-samples").existsAsFile()){
#include "ParallelTests22.inc"
    }
    {
        AudioFormatManager format;format.registerBasicFormats();
        auto load=[&](AudioAsset& data,bool streaming){
            return data.load(fixture,std::unique_ptr<AudioFormatReader>(format.createReaderFor(fixture)),streaming).wasOk();
        };
        AudioAsset ram,disk;
        bool ok=load(ram,false)&&load(disk,true)&&disk.stream&&disk.samples.getNumSamples()==0;
        for(int tries=0;ok&&tries<1000&&!disk.thumbnailReady();++tries)Thread::sleep(2);
        for(int n=0;ok&&n<2048;++n)ok=ram.peakAt(n)==disk.peakAt(n);
        AudioBuffer<float> region;
        ok=ok&&disk.readRegion(0,ram.frames(),region);
        for(int ch=0;ok&&ch<ram.channels();++ch)
            ok=std::memcmp(ram.samples.getReadPointer(ch),region.getReadPointer(ch),ram.frames()*sizeof(float))==0;
        check(ok,"Independent streamed edit reader and waveform bins match the RAM audio buffer");
        check(verifyStream19(dir),"Stream page boundaries match RAM, including live, resampled, reverse, seek, loop and offline output");
    }
    if(dir.getChildFile("check-large-cache").existsAsFile()){
        auto verifyLargeAsset=[&]{
            // Sparse PCM silence with distinguishable boundary samples.
            // The decoded stereo data exceeds the in-memory threshold.
            TemporaryFile source(String(".wav"));
            constexpr int frames=16*1024*1024+3;
            const auto path=source.getFile().getFullPathName();
            {
                FileOutputStream out(source.getFile());
                if(!out.openedOk())return false;
                out.write("RIFF",4);out.writeInt(36+4*frames);out.write("WAVEfmt ",8);
                out.writeInt(16);out.writeShort(1);out.writeShort(2);
                out.writeInt(48000);out.writeInt(48000*4);out.writeShort(4);out.writeShort(16);
                out.write("data",4);out.writeInt(4*frames);
                out.writeShort(8192);out.writeShort(-4096);
                if(!out.setPosition(44+4*(frames-1)))return false;
                out.writeShort(-16384);out.writeShort(4096);out.flush();
                if(out.getStatus().failed())return false;
            }
            auto engine=std::make_unique<AudioEngine>();engine->prepare(48000,512);
            Project project;auto& t=project.tracks.emplace_back();t.instrument="audio";
            auto& clip=t.audioClips.emplace_back();clip.file=path;clip.duration=frames/48000.;
            if(engine->setProject(project,true).isNotEmpty())return false;
            auto data=engine->asset(path);
            if(!data||!data->stream||data->bytes()!=8LL*frames||data->samples.getNumSamples()||
               data->stream->blocksRead()>5||engine->streamCount()!=1)return false;
            auto sample=[&](int frame,float left,float right){
                AudioBuffer<float> region;
                if(!data->readRegion(frame,1,region))return false;
                return region.getSample(0,0)==left&&region.getSample(1,0)==right;
            };
            if(!sample(0,.25f,-.125f)||!sample(frames-1,-.5f,.125f)||!sample(32768,0,0))return false;
            if(engine->setProject(project).isNotEmpty()||engine->asset(path)!=data)return false;
            check(verifyStreamEdits19(*data),"Streamed crop, transient detection, reverse preview, conversion and paged time stretch");
            engine->seek(project.beatAtSeconds((frames-100)/48000.));
            if(!engine->waitForStreamData(3000)||data->stream->blocksRead()>=16)return false;
            std::weak_ptr<const AudioAsset> old=data;data.reset();
            return engine->setProject(Project{},true).isEmpty()&&!engine->asset(path)&&old.expired();
        };
        check(verifyLargeAsset(),"Stereo PCM over 128 MiB streams first and last pages and releases its reader on project switch");
    }
   #if JUCE_WINDOWS
    const auto encoder=File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("Encoders/lame.exe");
    if(encoder.existsAsFile()||dir.getChildFile("require-samples").existsAsFile()){
        auto testEncoder=[&]{
            const auto input=dir.getChildFile(String::fromUTF8("한글 경로 🌠.wav"));
            const auto output=input.withFileExtension(".mp3");
            if(!encoder.existsAsFile()||!fixture.copyFileTo(input))return false;
            ChildProcess mp3;
            if(!mp3.start(StringArray{encoder.getFullPathName(),"--silent","-V","2",input.getFullPathName(),output.getFullPathName()},0))return false;
            if(!mp3.waitForProcessToFinish(15000)){mp3.kill();return false;}
            if(mp3.getExitCode()!=0||output.getSize()<128)return false;
            MP3AudioFormat decoder;
            std::unique_ptr<AudioFormatReader> r(decoder.createReaderFor(output.createInputStream().release(),true));
            return r && r->lengthInSamples>0;
        };
        check(testEncoder(),"MP3 encoder writes a readable file with Korean, spaces and emoji in the Windows path");
    }
   #endif
    check(transfer::verify(dir),"Transfer check lists unique files, missing media and merged master and track FX without absolute paths");
    check(verifySessionFiles(dir),"Missing media resolves only unambiguous names and preserves existing files");
    Project audioProject;audioProject.tracks.clear();audioProject.bpm=120;audioProject.loop=false;audioProject.metronome=true;audioProject.master.gain=.8f;Track at;at.instrument="audio";at.space=0;at.eqMid=3;at.delayMix=.2f;AudioClip ac;ac.file=fixture.getFullPathName();ac.name="Fixture";ac.start=1;ac.sourceOffset=.5;ac.duration=1;ac.fadeIn=0;ac.fadeOut=0;at.audioClips.push_back(ac);audioProject.tracks.push_back(at);
    Project audioRoundtrip;check(decode(encode(audioProject),audioRoundtrip).wasOk()&&JSON::toString(encode(audioProject))==JSON::toString(encode(audioRoundtrip)),"Audio trim, fades, EQ, delay, click and master level survive project round-trip");
    auto portable=dir.getChildFile("Portable.hwaddoru");check(writeProject(portable,audioProject).wasOk()&&readProject(portable,audioRoundtrip).wasOk()&&File(audioRoundtrip.tracks[0].audioClips[0].file).existsAsFile()&&File(audioRoundtrip.tracks[0].audioClips[0].file).isAChildOf(dir.getChildFile("Portable.media")),"Saved project copies audio into a relocatable media folder");
#include "PortableMediaTests.inc"
    AudioEngine waveEngine;waveEngine.prepare(48000,256);audioProject.metronome=false;audioProject.master.gain=1;audioProject.tracks[0].eqMid=0;audioProject.tracks[0].delayMix=0;waveEngine.setProject(audioProject,true);waveEngine.setPlaying(true);waveEngine.seek(0);waveEngine.process(block,0,256);float beforeAudio=block.getMagnitude(0,256);waveEngine.seek(1.5);waveEngine.process(block,0,256);float insideAudio=block.getRMSLevel(0,0,256);waveEngine.seek(3.5);waveEngine.process(block,0,256);
    check(beforeAudio==0&&insideAudio>.05f&&block.getMagnitude(0,256)<.0001f,"Audio clip playback honors timeline start, source trim, resampling and end");
    {
        auto silent=audioProject;auto& c=silent.tracks.front().audioClips.front();
        const auto stamp=freezeSignature(silent,silent.tracks.front());
        c.muted=true;c.reversed=true;c.transpose=3.5f;c.fadeShape=1;
        Project reread;
        check(decode(encode(silent),reread).wasOk()&&JSON::toString(encode(silent))==JSON::toString(encode(reread))
              &&freezeSignature(silent,silent.tracks.front())!=stamp,"Reversal, pitch, mute and curve persist; Freeze invalidates");
        AudioEngine test;test.prepare(48000,256);test.setProject(silent);test.seek(1.5);test.setPlaying(true);test.process(block,0,256);
        check(block.getMagnitude(0,256)==0,"Muted audio cannot feed the mix");
        check(std::abs(silent.endBeat()-3.0)<1e-6,"Short projects end at the last part without four-bar padding");
        c.file=dir.getChildFile("unused-audio-not-found.wav").getFullPathName();
        check(test.setProject(silent).isEmpty()&&test.runtimeError().isEmpty(),"An offline muted audio part does not block export");
        c.muted=false;
        check(test.setProject(silent).isNotEmpty()&&test.runtimeError().isNotEmpty(),"Unmuting missing audio reports the offline source");
        auto files=emptyProject("gm");files.tracks[0].clips[0].muted=true;
        files.tracks[0].clips[0].notes={{0,1,60,.8f}};
        auto linked=patterns::repeat(files,{{0,0}},8,true);
        files.tracks[0].clips[1].muted=false;
        files.tracks[0].clips[1].name="Edit";patterns::synchronise(files,0,1);
        test.setProject(files);test.seek(0);test.setPlaying(true);test.process(block,0,256);
        check(block.getMagnitude(0,256)==0&&files.tracks[0].clips[0].muted&&!files.tracks[0].clips[1].muted,
            "Mute belongs to an individual linked part, with silent MIDI and controllers");
        test.setPlaying(false);
        const auto prior=test.position();
        bool auditioned=test.audition(files.tracks[0],60).wasOk();
        block.clear();test.mixAudition(block);
        float peak=block.getMagnitude(0,256);
        test.stopAudition();block.clear();test.mixAudition(block);
        check(auditioned&&peak>0&&block.getMagnitude(0,256)==0&&test.position()==prior,
            "Browser preview works before assignment, without moving the playhead");
        Project region=audioProject;
        auto& tr=region.tracks[0];auto& rev=tr.audioClips[0];
        rev.reversed=true;rev.start=0;rev.stretchBeats=4;region.tempos={{2,60}};region.rebuildTimeline();
        check(splitAudio(region,tr,0,2)&&tr.audioClips.size()==2&&std::abs(tr.audioClips[0].duration-1./3)<.000001
            &&std::abs(tr.audioClips[0].sourceOffset-(.5+2./3))<.000001&&tr.audioClips[1].sourceOffset==.5
            &&tr.audioClips[1].start==2&&tr.audioClips[1].stretchBeats==2,
            "Reverse split maps both source regions through a tempo change");
        auto x=audioProject;auto& xt=x.tracks[0];
        auto second=xt.audioClips[0];second.start=2;xt.audioClips.push_back(second);
        const bool faded=crossfadeAudio(x,xt,0);
        float a=audioFade(xt.audioClips[0],.75),b=audioFade(xt.audioClips[1],.25);
        check(faded&&std::abs(a*a+b*b-1)<.00001f&&std::abs(a-b)<.00001f,"Equal-power crossfade uses actual overlap");
        const auto subset=dir.getChildFile("selection.wav");
        AudioEngine segment;segment.prepare(24000,127);segment.offline=true;
        auto map=audioProject;map.tempos={{2,60}};map.rebuildTimeline();segment.setProject(map,true);
        auto result=segment.exportWav(subset,map.endBeat(),nullptr,{1.5,2.25});
        std::unique_ptr<AudioFormatReader> rr(wavFormat.createReaderFor(subset.createInputStream().release(),true));
        check(result.wasOk()&&rr&&rr->lengthInSamples==12000,"Range export uses exact duration across BPM changes and trims tails");
        segment.cancelRender=true;
        auto guardFile=dir.getChildFile("preserve.wav");guardFile.replaceWithText("unchanged");
        check(segment.exportWav(guardFile,map.endBeat()).failed()&&guardFile.loadFileAsString()=="unchanged",
            "Cancelled export preserves the existing destination");
    }
    auto controlled=audioProject;controlled.tracks[0].gain=1;controlled.tracks[0].pan=0;
    controlled.tracks[0].space=0;controlled.tracks[0].eqMid=0;controlled.tracks[0].delayMix=0;
    Clip controlClip;controlClip.length=4;controlClip.controls={{0,7,0},{0,10,0},{1.5+128.*2/48000,7,127}};controlled.tracks[0].clips={controlClip};
    waveEngine.setProject(controlled,true);waveEngine.seek(1.5);waveEngine.process(block,0,256);
    check(block.getMagnitude(0,0,128)<1.e-6f&&block.getSample(0,128)>0&&block.getSample(0,128)<.005f&&block.getSample(0,255)>block.getSample(0,128)&&block.getMagnitude(1,0,256)==0,"CC gain ramp starts on the exact sample, rises progressively and preserves hard pan");
    waveEngine.seek(1.75);waveEngine.process(block,0,256);check(std::abs(block.getSample(0,0)-.2f)<.0001,"Seeking restores the current MIDI mix instead of stale controller values");
    controlled.tracks[0].gain=.5;waveEngine.updateMixer(controlled);waveEngine.seek(1.75);waveEngine.process(block,0,256);check(std::abs(block.getSample(0,0)-.1f)<.0001,"Mixer Level remains an independent working trim on imported MIDI controls");
    Project timeline;timeline.bpm=120;timeline.tempos={{4,120},{4,60},{8,60},{12,180}};timeline.meters={{8,6,8}};timeline.rebuildTimeline();
    check(timeline.tempos.size()==2&&timeline.secondsAt(8)==6&&std::abs(timeline.beatAtSeconds(8)-10)<1.e-9&&timeline.barNumber(11)==4&&timeline.barStart(12)==11,"Duplicate MIDI tempos use the last event; seconds and 6/8 bars stay aligned");
    Track reversed;Clip pair;pair.notes={{1,1,60,.8f},{0,1,60,.8f}};reversed.clips={pair};MidiBuffer order;schedule(reversed,1,128,.001,false,order);
    auto it=order.begin();bool releaseFirst=it!=order.end()&&(*it).getMessage().isNoteOff();if(it!=order.end())++it;
    check(releaseFirst&&it!=order.end()&&(*it).getMessage().isNoteOn(),"Live scheduling releases before a same-pitch retrigger regardless of drawing order");
    Project mapReload;check(decode(encode(timeline),mapReload).wasOk()&&mapReload.secondsAt(12)==timeline.secondsAt(12)&&mapReload.barNumber(11)==4,"Tempo and meter maps survive project save and reload");
    Project bus=controlled;bus.tracks[0].bus=1;bus.busLevels[0]=.25f;waveEngine.setProject(bus,true);waveEngine.seek(1.75);waveEngine.process(block,0,256);
    check(std::abs(block.getSample(0,0)-.025f)<.0001,"Group bus applies its fader after the track fader");
    bus.tracks[0].reference=true;waveEngine.updateMixer(bus);waveEngine.process(block,0,256);check(block.getMagnitude(0,256)<1.e-6f,"Reference track is silent in the main mix");
    bus.listenReference=true;waveEngine.updateMixer(bus);waveEngine.seek(1.75);waveEngine.process(block,0,256);check(block.getMagnitude(0,256)>.02f,"Reference audition plays the reference signal");
    {
        Project routed=audioProject;
        routed.protectOutput=false;routed.panLaw=0;routed.master.gain=1;
        Track& dry=routed.tracks.front();dry.gain=1;dry.pan=0;dry.space=0;dry.delayMix=0;dry.eqMid=0;
        dry.audioClips[0].start=0;dry.audioClips[0].sourceOffset=0;
        dry.audioClips[0].duration=2;
        Track key=dry;key.id=Uuid().toString();key.gain=0;
        dry.solo=true;
        dry.sidechainId=key.id;dry.compressorThreshold=-30;dry.compressorRatio=4;
        dry.compressorAttack=.1f;dry.compressorRelease=5;
        dry.audioClips[0].gain=.1f;
        routed.tracks.push_back(key);
        AudioEngine mix;mix.prepare(48000,512);
        mix.setProject(routed,true);
        auto& target=routed.tracks[0];
        auto read=[&](){
            mix.updateMixer(routed);mix.seek(.5);mix.setPlaying(true);mix.process(block,0,256);
            return block.getSample(0,255);
        };
        auto near=[](float a,float b){return std::abs(a-b)<.00005f;};
        auto attenuated=read();
        check(near(attenuated,.02f*std::pow(Decibels::decibelsToGain(-30.f)/.2f,.75f))&&
              mix.gainReduction(0)>11.9f&&mix.trackLevel(1)==0,
              "Comp reads a later pre-FX key in Solo; the zero-fader source is inaudible");
        target.sidechainPost=true;
        check(near(read(),.02f)&&mix.gainReduction(0)<.001f,"Post key follows a zero source fader");
        routed.tracks[1].gain=1;
        check(near(read(),attenuated),"Solo omits key audio without disabling its detector");
        target.sidechainDb=-24;
        check(near(read(),.02f),"Sidechain key trim operates before peak detection");
        target.sidechainDb=0;routed.tracks[1].mute=true;
        check(near(read(),.02f),"Muted sources leave the external detector silent");
        routed.tracks[1].mute=false;target.fxBypass=true;
        check(near(read(),.02f)&&mix.gainReduction(0)==0,"FX bypass releases the sidechain");
        target.fxBypass=false;target.sidechainComp=false;
        check(near(read(),.02f),"Internal self detection remains independent of the Insert key");
        target.sidechainComp=true;
        auto file=dir.getChildFile("ducked-range.wav");mix.updateMixer(routed);
        auto result=mix.exportWav(file,routed.endBeat(),nullptr,{.5,1.});
        std::unique_ptr<AudioFormatReader> audio(wavFormat.createReaderFor(file.createInputStream().release(),true));
        check(result.wasOk()&&audio&&audio->read(&block,0,256,0,true,true)&&near(block.getSample(1,255),attenuated),
              "Rendered solo range includes earlier detector history and matches playback");
        auto swapped=routed;std::swap(swapped.tracks[0],swapped.tracks[1]);
        mix.setProject(swapped,true);mix.seek(.5);mix.setPlaying(true);mix.process(block,0,256);
        check(near(block.getSample(0,255),attenuated),"Reordering source and destination preserves ducking");
        target.compressorThreshold=0;target.gain=.5f;target.bus=1;target.busSends[0]=1;
        target.busSends[1]=.5f;routed.busLevels[0]=.8f;routed.busPan[0]=-1;routed.busPan[1]=1;
        mix.setProject(routed,true);
        check(near(read(),.008f)&&near(block.getSample(1,255),.005f),
              "Parallel sends respect group level and stereo balance without duplicating the main output");
        routed.busMute[0]=true;target.sendPre[1]=true;
        check(near(read(),0)&&near(block.getSample(1,255),.01f),"Bus Mute leaves independent Pre sends active");
        routed.busMute[0]=false;routed.busSolo[0]=true;
        check(near(read(),.008f)&&near(block.getSample(1,255),0),"Solo a bus independently of track solo");
        target.bus=0;routed.busSolo[0]=false;target.busSends[0]=0;
        mix.setStemOutput(2);
        check(near(read(),0)&&near(block.getSample(1,255),.01f),"Group stem isolates the selected return");
        mix.setStemOutput(0);check(near(read(),.01f)&&near(block.getSample(1,255),.01f),"Direct stem excludes sends");
        mix.setStemOutput(-1);
        target.bus=1;target.busSends[1]=0;
        routed.busLevels[0]=1;routed.busPan[0]=0;routed.busFx[0]=2;
        check(near(read(),0),"Delay return does not duplicate the dry signal");
        for(int n=1;n<94;++n)mix.process(block,0,256);
        check(near(block.getSample(0,191),0)&&near(block.getSample(0,192),.01f),
              "Wet group delay arrives exactly one beat later at 120 BPM");
        routed.busFx[0]=1;
        check(near(read(),0),"Switching to wet group reverb clears old delay feedback");
        routed.busFx[0]=3;
        check(near(read(),.01f),"Bus compression leaves below-threshold signals intact");
        routed.busLevels[0]=1;target.gain=1;
        target.audioClips[0].gain=4;
        mix.setProject(routed,true);read();
        for(int i=0;i<16;++i)mix.process(block,0,256);
        check(near(block.getSample(0,255),.8f*std::pow(Decibels::decibelsToGain(-18.f)/.8f,.75f)),
              "Bus compressor reduces a loud combined signal using its own detector");
        target.audioClips[0].gain=.1f;
        mix.setProject(routed,true);
        routed.busFx[0]=0;target.bus=0;target.send=1;target.gain=0;target.reverbPre=true;
        mix.setStemOutput(limits21::buses+1);read();
        for(int n=0;n<9;++n)mix.process(block,0,256);
        check(block.getMagnitude(0,256)>1.e-6,"Pre-fader shared reverb survives the dry fader at zero");
        mix.setStemOutput(-1);
        target.bus=0;target.gain=1;target.send=0;
        target.compressorThreshold=-30;target.solo=false;
        auto& second=routed.tracks[1];
        second.sidechainId=target.id;second.compressorThreshold=-15;
        target.sidechainPost=false;second.sidechainPost=false;
        mix.setProject(routed,true);
        check(near(read(),attenuated+.2f)&&mix.gainReduction(1)<.001f&&mix.gainReduction(0)>11.9f,
              "Mutual sidechains operate without feedback or track-order dependency");
        Project savedMix;
        auto savedFile=dir.getChildFile("Routed.hwaddoru");
        check(writeProject(savedFile,routed).wasOk()&&readProject(savedFile,savedMix).wasOk()&&
              savedMix.tracks[1].sidechainId==savedMix.tracks[0].id&&
              savedMix.tracks[0].sidechainId==savedMix.tracks[1].id&&savedMix.tracks[0].reverbPre,
              "Saved media project restores reciprocal routing by track ID");
    }
    File stretchedFile=dir.getChildFile("stretch-check.wav");auto source=waveEngine.asset(fixture.getFullPathName());auto originalClip=controlled.tracks[0].audioClips[0];
    auto stretched=source?stretchAsset(*source,originalClip,1.5):nullptr;check(stretched&&std::abs(stretched->duration()-1.5)<.001&&stretched->samples.getMagnitude(0,stretched->samples.getNumSamples())>.05f,"Time Stretch returns non-silent audio of the requested duration");
    auto expressive=balance;expressive.tracks[0].clips[0].controls.push_back({.5,128,12000});expressive.tracks[0].clips[0].controls.push_back({.75,130,40});
    auto expressionFile=dir.getChildFile("expression.mid");Project expressionReload;
    check(writeMidi(expressionFile,expressive).wasOk()&&importMidi(expressionFile,expressionReload).wasOk()&&std::any_of(expressionReload.tracks[0].clips[0].controls.begin(),expressionReload.tracks[0].clips[0].controls.end(),[](auto e){return e.controller==128&&e.value==12000;}),"MIDI export/import keeps expressive 14-bit pitch bend data");
    {
        struct GatedProcessor final: AudioProcessorGraph{
            WaitableEvent allow;void processBlock(AudioBuffer<float>& out,MidiBuffer&)override{allow.wait(3000);for(int i=0;i<out.getNumSamples();++i)out.setSample(0,i,.125f);}
        } delayed,fast;
        RenderWorker first(delayed,256),second(fast,256);MidiBuffer none;
        first.submit(none,256,{});second.submit(none,256,{});fast.allow.signal();
        bool late=!first.collect(block,Time::getMillisecondCounterHiRes()-1);
        bool independent=second.collect(block,Time::getMillisecondCounterHiRes()+1000)&&block.getSample(0,0)==.125f;
        delayed.allow.signal();bool drained=first.collect(block,Time::getMillisecondCounterHiRes()+1000);
        delayed.allow.signal();bool recovered=first.submit(none,256,{})&&first.collect(block,Time::getMillisecondCounterHiRes()+1000);
        check(late&&independent&&drained&&recovered,"A missed instrument deadline does not block another worker or disable later renders");
    }
    {
        AudioEngine timeEngine;timeEngine.prepare(24000,127);Project mapped=audioProject;mapped.bpm=120;mapped.tempos={{4,60}};mapped.rebuildTimeline();
        mapped.master.gain=1;mapped.tracks[0].audioClips[0].start=5;mapped.tracks[0].audioClips[0].duration=.2;
        auto file=dir.getChildFile("tempo-export.flac");timeEngine.setProject(mapped,true);auto status=timeEngine.exportMix(file,6,16,true);
        FlacAudioFormat format;std::unique_ptr<AudioFormatReader> decoded(format.createReaderFor(file.createInputStream().release(),true));AudioBuffer<float> probe(1,240);
        bool timing=false;if(decoded){decoded->read(&probe,0,240,71000,true,false);bool early=probe.getMagnitude(0,240)<.0001f;decoded->read(&probe,0,240,72240,true,false);timing=early&&probe.getMagnitude(0,240)>.01f;}
        check(status.wasOk()&&decoded&&decoded->bitsPerSample==16&&timing,"FLAC export places beat five at three seconds across a 120 to 60 BPM change");
    }
    {
        AudioEngine live;live.prepare(48000,256);auto setup=emptyProject();setup.loop=false;live.setProject(setup);live.selectMidiTrack(0);live.setPlaying(true);live.startMidiTake();
        auto on=MidiMessage::noteOn(1,67,(uint8)92);on.setTimeStamp(Time::getMillisecondCounterHiRes()*.001);live.handleIncomingMidiMessage(nullptr,on);
        live.process(block,0,256);live.process(block,0,256);
        auto off=MidiMessage::noteOff(1,67);off.setTimeStamp(Time::getMillisecondCounterHiRes()*.001);live.handleIncomingMidiMessage(nullptr,off);live.process(block,0,256);
        auto take=live.finishMidiTake();check(take.notes.size()==1&&take.notes[0].pitch==67&&take.notes[0].length>=.01,"Keyboard input callback records a complete editable MIDI take");
    }
    {
        auto frozen=controlled;frozen.tracks[0].frozenFile=fixture.getFullPathName();frozen.tracks[0].instrument="fami";frozen.tracks[0].clips.clear();
        AudioEngine engine;engine.prepare(48000,256);auto status=engine.setProject(frozen,true);engine.setPlaying(true);engine.seek(.4);engine.process(block,0,256);
        check(status.isEmpty()&&!engine.processor(0)&&block.getMagnitude(0,256)>.01f,"Frozen instrument plays its audio without launching the instrument");
        auto portable=dir.getChildFile("freeze-project.hwaddoru");Project restored;check(writeProject(portable,frozen).wasOk()&&readProject(portable,restored).wasOk()&&File(restored.tracks[0].frozenFile).existsAsFile(),"Freeze cache travels with the project's media");
    }
    {
        auto drawn=balance;auto& part=drawn.tracks.front().clips.front();
        part.linearLanes.insert(10);part.controls={{0,10,0},{2,10,127}};
        Project reloaded;auto f=dir.getChildFile("drawn-automation.mid");
        bool ok=writeMidi(f,drawn).wasOk()&&importMidi(f,reloaded).wasOk();
        bool center=false;if(ok)for(auto e:reloaded.tracks[0].clips[0].controls)if(e.controller==10&&e.beat>.9&&e.beat<1.1&&e.value>=62&&e.value<=65)center=true;
        check(center,"Drawn pan curve exports intermediate MIDI values, not just endpoints");
        Project reload;check(decode(encode(drawn),reload).wasOk()&&reload.tracks[0].clips[0].linearLanes.count(10),"Automation lane interpolation survives a project round-trip");
    }
    {
        AudioAsset tone;tone.sampleRate=24000;tone.samples.setSize(1,24000);
        for(int n=0;n<24000;++n)tone.samples.setSample(0,n,.3f*std::sin(2*MathConstants<double>::pi*440*n/24000));
        AudioClip c;c.duration=1;auto longer=stretchAsset(tone,c,2);
        int crossings=0;if(longer)for(int n=12001;n<36000;++n)crossings+=longer->samples.getSample(0,n)>=0&&longer->samples.getSample(0,n-1)<0;
        check(longer&&std::abs(crossings-440)<5,"Time Stretch doubles duration while keeping a 440 Hz test tone in tune");
        c.transpose=12;auto shifted=stretchAsset(tone,c,1);
        int count=0;if(shifted)for(int n=6001;n<18000;++n)count+=shifted->samples.getSample(0,n)>=0&&shifted->samples.getSample(0,n-1)<0;
        check(shifted&&shifted->samples.getNumSamples()==24000&&std::abs(count-440)<6,"Pitch shift raises an isolated test tone one octave at constant duration");
    }
    {
        const auto name=legalTitle("Piano\tLeft\r\nHand");
        const auto made=File::getSpecialLocation(File::tempDirectory).getChildFile(name+" "+Uuid().toString()+".wav");
        const bool created=made.create().wasOk()&&made.existsAsFile();
        made.deleteFile();
        check(name=="Piano Left  Hand"&&legalTitle("\t\n")=="Hwaddoru"&&created,"Track names with tabs or line breaks make usable stem filenames");
        const auto unknown=String::fromUTF8("날짜 미상");
        const char* const full="%Y.%m.%d  %H:%M";
        bool dates=dateText(Time(2026,11,24,14,5),full)=="2026.12.24  14:05"&&dateText(Time((int64)0),full)!=unknown&&
            dateText(Time((int64)32503593599999LL),full)!=unknown;
        // 1601 is Windows' zero file time. JUCE can also wrap it to a huge value.
        for(int64 bad:{(int64)-1,(int64)-11644473600000LL,(int64)1833029933770955LL,(int64)32503593600000LL,
                       std::numeric_limits<int64>::max(),std::numeric_limits<int64>::min()})
            dates=dates&&dateText(Time(bad),full)==unknown;
        check(dates,"File dates outside the supported range are labelled instead of formatted");
    }
    check(legalTitle("CON")=="_CON"&&legalTitle("A:B?/C")=="ABC"&&!legalTitle("??").isEmpty(),"Project and render filenames are usable on Windows");
    {
        Clip longPart;longPart.length=484;longPart.notes={{480,3,60,.8f}};longPart.controls={{482,64,0}};
        auto before=longPart;check(!edit::trimPart(longPart,256,false)&&longPart==before,"A 121-bar part and its late CC/note data survive an unconfirmed trim");
        check(edit::trimPart(longPart,256,true)&&longPart.notes.empty()&&longPart.controls.empty(),"Confirmed shortening trims the same part consistently");
    }
    {
        AudioProcessorGraph model;auto* wave=new AudioParameterFloat(ParameterID("osc",1),"Osc.Wave",0.f,1.f,.75f);model.addParameter(wave);
        MemoryBlock saved;saveFamiPatch(model,saved);auto patch=JSON::parse(String::fromUTF8((const char*)saved.getData(),(int)saved.getSize()));
        patch.getDynamicObject()->setProperty("platform","other");auto text=JSON::toString(patch);MemoryBlock foreign(text.toRawUTF8(),text.getNumBytesAsUTF8());
        wave->setValueNotifyingHost(0);loadFamiPatch(model,foreign);check(std::abs(wave->get()-.75f)<.001,"FAMI sound parameter restores across different native state formats");
    }
    {
        ResampleKernel downsample(48000,24000);std::array<float,2048> signal{};
        auto rms=[&](double freq){for(size_t i=0;i<signal.size();++i)signal[i]=(float)std::sin(2*MathConstants<double>::pi*i*freq/48000.);
            double energy=0;for(int i=32;i<2016;i+=2){auto x=downsample.read(signal.data(),signal.size(),i);energy+=x*x;}return std::sqrt(energy/992);};
        check(rms(3000)>.68&&rms(18000)<.01,"Sample-rate conversion preserves the passband and attenuates frequencies above output Nyquist");
    }
    {
        // Use isolated note probes, including every keyswitch, to catch broken maps and bank offsets.
        const StringArray libraries{"salamander", "vcsl", "vsco2"};
        const int counts[] = {2, 183, 75};
        auto probe = [](AudioProcessor& sampler, int pitch, int velocity, int articulation = -1) {
            sampler.reset();
            AudioBuffer<float> samples(2, 512);
            MidiBuffer events;
            if (articulation >= 0)
                events.addEvent(MidiMessage::noteOn(1, articulation, (uint8)100), 0);
            events.addEvent(MidiMessage::noteOn(1, pitch, (uint8)velocity), 32);
            float peak = 0;
            for (int i = 0; i < 48; ++i) {
                sampler.processBlock(samples, events);
                if (!i && samples.getMagnitude(0, 32) > 0)
                    return -1.f;
                peak = jmax(peak, samples.getMagnitude(0, 512));
                events.clear();
            }
            events.addEvent(MidiMessage::allSoundOff(1), 0);
            sampler.processBlock(samples, events);
            return samples.getMagnitude(0, 512) == 0 ? peak : -1.f;
        };
        const auto hasBanks = !samplePatches("salamander").isEmpty() || !samplePatches("vcsl").isEmpty()
                             || !samplePatches("vsco2").isEmpty();
        const bool allBanks=dir.getChildFile("require-samples").existsAsFile();
        bool requested=allBanks;
        for(const auto& id:libraries)requested|=dir.getChildFile("require-"+id).existsAsFile()||sampleInfo21(id).damaged;
        if (hasBanks || requested) {
            int variants = 0;
            for (int i = 0; i < libraries.size(); ++i) {
                const auto& id = libraries[i];
                auto patches = samplePatches(id);
                if(patches.isEmpty()&&!allBanks&&!dir.getChildFile("require-"+id).existsAsFile()&&!sampleInfo21(id).damaged)continue;
                check(patches.size() == counts[i], id + " has its complete factory patch list");
                for (const auto& patch : patches) {
                    Track t;
                    t.instrument = id;
                    t.samplePatch = patch;
                    String error;
                    auto sampler = makeSampleInstrument(t, error);
                    bool ok = sampler != nullptr;
                    if (sampler) {
                        sampler->setNonRealtime(true); // These probes run faster than the disk.
                        sampler->prepareToPlay(48000, 512);
                        auto switches = sampleSwitchMap(id, patch);
                        if (switches.empty())
                            switches.emplace(-1, "");
                        for (const auto& [key, label] : switches) {
                            const int pitch = samplePreviewNote(id, patch, key, 100);
                            const float peak = probe(*sampler, pitch, 100, key);
                            if (!sampleNoteRange(id, patch).contains(pitch) || !std::isfinite(peak) || peak <= .000001f) {
                                ok = false;
                                error += label + " key " + String(pitch) + " peak " + String(peak, 7);
                            }
                            ++variants;
                        }
                    }
                    check(ok, id + " / " + patch + (ok ? String() : ": " + error));
                }
            }
            std::cout << "Probed " << variants << " patch/articulation combinations.\n";
            auto sampled = emptyProject("salamander");
            auto& t = sampled.tracks.front();
            t.instrument = "salamander";
            t.samplePatch = "SalamanderGrandPianoV3.sfz";
            t.space = 0;
            AudioEngine samples;
            samples.prepare(44100, 512);
            if(!samplePatches("salamander").isEmpty()){
            const bool loaded = samples.setProject(sampled).isEmpty();
            auto* piano = samples.processor(0);
            bool dynamics = loaded && piano;
            if (piano) {
                const float soft = probe(*piano, 60, 35);
                const float loud = probe(*piano, 60, 118);
                dynamics = soft > 0 && loud > 2 * soft;
                MidiBuffer events;
                AudioBuffer<float> out(2, 512);
                auto heldPeak = [&](bool sustain) {
                    piano->reset();
                    events.clear();
                    events.addEvent(MidiMessage::noteOn(1, 60, (uint8)110), 0);
                    if (sustain)
                        events.addEvent(MidiMessage::controllerEvent(1, 64, 127), 80);
                    events.addEvent(MidiMessage::noteOff(1, 60), 160);
                    for (int i = 0; i < 100; ++i) {
                        piano->processBlock(out, events);
                        events.clear();
                    }
                    return out.getMagnitude(0, 512);
                };
                const auto dry = heldPeak(false);
                check(heldPeak(true) > dry * 2, "Salamander CC64 holds the sample past its release envelope");
            }
            check(dynamics, "Salamander responds to velocity at 44.1 kHz");
            auto stamp = freezeSignature(sampled, t);
            t.samplePatch = "SalamanderGrandPianoV3Retuned.sfz";
            check(samples.setProject(sampled).isEmpty() && samples.processor(0) != piano &&
                  freezeSignature(sampled, t) != stamp, "Changing a factory patch replaces the processor and invalidates Freeze");
            }
            if(!samplePatches("vsco2").isEmpty()){
            t.instrument = "vsco2";
            t.samplePatch = "ViolinEns-KS.sfz";
            t.sampleSwitch = 39;
            Project restoredSamples;
            const auto session = dir.getChildFile("sample-check.hwaddoru");
            check(writeProject(session, sampled).wasOk() && readProject(session, restoredSamples).wasOk()
                  && restoredSamples.tracks.front().samplePatch == t.samplePatch &&
                  restoredSamples.tracks.front().sampleSwitch == 39 &&
                  samples.setProject(restoredSamples, true).isEmpty(), "Saved projects restore the factory patch and articulation");
            samples.preview(0, 70, .85f);
            AudioBuffer<float> testPreview(2, 512);
            float peak = 0;
            for (int i = 0; i < 32; ++i) {
                samples.process(testPreview, 0, 512);
                peak = jmax(peak, testPreview.getMagnitude(0, 512));
            }
            check(peak > .00001f, "Stopped transport previews the restored factory instrument");
            std::bitset<128> switchKeys;
            switchKeys.set(39);
            Track articulationTrack;
            Clip phrase;
            phrase.notes = {{1, 2, 70, .7f}, {1, .25, 39, .8f}};
            articulationTrack.clips.push_back(phrase);
            MidiBuffer scheduled;
            schedule(articulationTrack, 1, 128, 1. / 48000, false, scheduled, switchKeys);
            const bool switchFirst = scheduled.getNumEvents() == 2 && (*scheduled.begin()).getMessage().getNoteNumber() == 39;
            scheduled.clear();
            schedule(articulationTrack, 2, 128, 1. / 48000, true, scheduled, switchKeys);
            check(switchFirst && scheduled.getNumEvents() == 3 && (*scheduled.begin()).getMessage().getNoteNumber() == 39,
                  "Keyswitches precede simultaneous notes and follow seeks past the switch");
            }
            for(const auto& id:libraries)if(!samplePatches(id).isEmpty()){t.instrument=id;break;}
            t.samplePatch = "../unknown.sfz";
            check(samples.setProject(sampled).isNotEmpty() && !samples.processor(0)
                  && samples.runtimeError().isNotEmpty(), "An unavailable factory patch is reported without substituting another sound");
        } else {
            std::cout << "Factory bank tests skipped in this build without bundled samples.\n";
        }
    }
    const auto reference=dir.getChildFile("reference.mid");
    if(reference.existsAsFile()){
        Project original;MidiImportInfo referenceInfo;auto importedReference=importMidi(reference,original,&referenceInfo);
        size_t notes=0,pedals=0,held=0;for(const auto&t:original.tracks){auto play=sustainedTrack(t);for(size_t ci=0;ci<t.clips.size();++ci){notes+=t.clips[ci].notes.size();for(const auto&e:t.clips[ci].controls)pedals+=e.controller==64;for(size_t ni=0;ni<t.clips[ci].notes.size();++ni)held+=play.clips[ci].notes[ni].length>t.clips[ci].notes[ni].length;}}
        check(importedReference.wasOk()&&original.tracks.size()==35&&notes==10699&&std::abs(original.bpm-178)<.001&&held>0,"User reference MIDI imports 35 tracks and 10699 notes at 178 BPM with audible sustain");
        check(std::abs(original.secondsAt(484)-165.48)<.03&&std::abs(original.tempoAt(480)-146)<.01,"Reference MIDI reaches beat 484 at 165.48 seconds and slows to 146 BPM");
        File returned=dir.getChildFile("reference-return.mid");Project back;
        check(writeMidi(returned,original).wasOk()&&importMidi(returned,back).wasOk()&&std::abs(back.secondsAt(484)-original.secondsAt(484))<.001&&back.tracks.back().midiChannel==1,"Cubase return path preserves the ritardando and original shared channel");
        AudioEngine actual;actual.prepare(24000,512);auto issue=actual.setProject(original,true);
        auto out=dir.getChildFile("reference-render.wav");auto rendered=actual.exportWav(out,original.endBeat());
        check(issue.isEmpty()&&rendered.wasOk()&&actual.inputPeak.load()>.01f&&actual.inputPeak.load()<.98f&&std::isfinite(actual.loudness.integrated.load()),"Full 35-track GM mix renders with measured loudness and peak");
        dir.getChildFile("measured-mix.txt").replaceWithText("Arrangement seconds: "+String(original.secondsAt(original.endBeat()),5)+"\nPeak before protection (dBFS): "+String(Decibels::gainToDecibels(actual.inputPeak.load()),2)+"\nIntegrated LUFS: "+String(actual.loudness.integrated.load(),2)+"\nTrue peak dBTP: "+String(Decibels::gainToDecibels(actual.loudness.truePeak.load()),2));
        original.title="Reference";writeProject(dir.getChildFile("reference.hwaddoru"),original);
        dir.getChildFile("reference-summary.txt").replaceWithText("Tracks: "+String(original.tracks.size())+"; notes: "+String(notes)+"; pedal events including defaults: "+String(pedals)+"; held notes: "+String(held)+"\n"+referenceInfo.notices.joinIntoString("\n"));
    }
    check(waveEngine.importAsset(dir.getChildFile("missing.wav")).failed(),"Missing audio source returns an error without a crash");
    // Exercise the real recording callback with generated samples, without opening a microphone.
    AudioEngine recorder;recorder.prepare(48000,256);recorder.recordRate=48000;recorder.recordChannels=1;auto recordedFile=dir.getChildFile("recording-fixture.wav");recordedFile.deleteFile();
    {std::unique_ptr<OutputStream> stream=recordedFile.createOutputStream();auto writer=wavFormat.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));recorder.recordThread.startThread();recorder.recordWriter=std::make_unique<AudioFormatWriter::ThreadedWriter>(writer.release(),recorder.recordThread,32768);recorder.recordActive=true;AudioBuffer<float> input(1,256);for(int i=0;i<256;++i)input.setSample(0,i,.125f);for(int n=0;n<80;++n)recorder.audioDeviceIOCallbackWithContext(input.getArrayOfReadPointers(),1,block.getArrayOfWritePointers(),2,256,{});}
    double recordedDuration=recorder.finishRecording();std::unique_ptr<AudioFormatReader> recordedReader(wavFormat.createReaderFor(recordedFile.createInputStream().release(),true));AudioBuffer<float> recordingRead(1,256);if(recordedReader)recordedReader->read(&recordingRead,0,256,0,true,false);
    check(recordedReader&&recordedReader->lengthInSamples==20480&&std::abs(recordedDuration-20480./48000)<1.e-9&&std::abs(recordingRead.getSample(0,0)-.125f)<.00001f&&!recorder.recordingOverrun(),"Recording callback writes generated input to a complete 24-bit WAV without microphone access");
    report.add("\n"+String(report.size())+" checks; "+String(failed)+" failed.");const auto log=report.joinIntoString("\n");dir.getChildFile("verification.txt").replaceWithText(log);std::cout<<log<<std::endl;
    return failed==0;
}
}
