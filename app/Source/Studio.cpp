#include "SearchText.h"
#include "Folders21.h"
#include "Isolated22.h"
#include "SampleBrowser.h"
#include "SetupScan.h"
#include "InstrumentLabel.h"
#include "AudioEdits.h"
#include "AudioSettings28.h"
#include "ChannelRack.h"
#include "DrumSamplerEditor.h"
#include "DrumOutputs.h"
#include "Patterns.h"
#include "Browser.h"
#include "Studio.h"
#include "BusEdit12.h"
#include "Editors.h"
#include "Help.h"
#include "GuidePractice.h"
#include "SampleLibrary.h"
#include "HwaddoruFonts.h"
namespace hw {
using namespace juce;
namespace {
using studio_ui::bg; using studio_ui::panel; using studio_ui::line;
using studio_ui::ink; using studio_ui::muted; using studio_ui::accent;
constexpr std::array<double,8> grids{1,.5,.25,.125,.0625,1./3,1./6,1./12};
const StringArray instrumentIds{"salamander","vcsl","vsco2","gm","drumsampler","sana","fami","vst3","audio"};
void text(Graphics& g,const String& s,Rectangle<int> r,float size,Colour colour=ink,Justification j=Justification::centredLeft,bool bold=false) {
    g.setColour(colour); g.setFont(FontOptions(jmax(13.f,size),bold?Font::bold:Font::plain)); g.drawText(displayText(s),r,j,true);
}
void rule(Graphics& g,int x,int y,int w) { g.setColour(line); g.drawHorizontalLine(y,(float)x,(float)(x+w)); }
struct ToolWindow : ViewWindow {
    ToolWindow(const String& name,Component* content,bool owns):ViewWindow(name,panel,DocumentWindow::closeButton) {
        setUsingNativeTitleBar(true); setContentOwned(owns?content:nullptr,true);
        if(!owns) setContentNonOwned(content,true);
        setResizable(true,false); const auto* display=Desktop::getInstance().getDisplays().getPrimaryDisplay();auto area=display?display->userBounds.toNearestInt():Rectangle<int>(0,0,1320,870);centreWithSize(jmin(1100,content->getWidth(),area.getWidth()-24),jmin(800,content->getHeight(),area.getHeight()-64));
    }
    Workspace20* state=nullptr;
    String layoutKey;
    void attach(Workspace20& prefs,String key){
        state=&prefs;layoutKey=key;
        prefs.restore(*this,key);
    }
    ~ToolWindow()override{
        if(state)state->remember(*this,layoutKey);
        if(auto* editor=dynamic_cast<AudioProcessorEditor*>(getContentComponent()))
            editor->getAudioProcessor()->editorBeingDeleted(editor);
    }
    std::function<void()> onClose;
    void closeButtonPressed() override { setVisible(false); if(onClose)MessageManager::callAsync(onClose); }
};
}
void Studio::openChannelRack(){
    if(rackWindow){rackWindow->setVisible(true);rackWindow->toFront(true);return;}
    auto w=std::make_unique<ToolWindow>("Step Grid",makeChannelRack(*this),true);
    w->setLookAndFeel(&theme);w->setResizeLimits(760,380,2400,1700);w->attach(workspace,"rack");
    w->onClose=[safe=Component::SafePointer<Studio>(this),expected=w.get()]{if(safe&&safe->rackWindow.get()==expected)safe->rackWindow.reset();};
    connectEditorShortcuts(*w);w->setVisible(true);rackWindow=std::move(w);
}
// Plus buttons always create a new MIDI track. Reopening the editor from
// the inspector, the grid or the Window menu never duplicates an existing kit.
void Studio::openDrumSampler(bool createNew){
    if(busy()||audio.isRecording()||audio.midiRecording()){
        showStatus(String::fromUTF8("녹음이나 파일 작업을 마친 후 Drum Sampler를 열어 주세요."));return;
    }
    if(createNew||!track()||track()->instrument!="drumsampler"){
        if(project.tracks.size()>=limits21::tracks){
            showStatus(String::fromUTF8("트랙은 최대 512개까지 추가할 수 있습니다."));return;
        }
        Track t;
        t.name="Drum Kit "+String(1+std::count_if(project.tracks.begin(),project.tracks.end(),
            [](const Track& item){return item.instrument=="drumsampler";}));
        t.instrument="drumsampler";t.space=0;
        t.grid.pitch=36;t.grid.expanded=1;
        t.colour=studio_ui::trackColour((int)project.tracks.size());
        Clip c;
        if(const auto* source=clip();inPatternMode()&&source){
            c.name=source->name;c.start=source->start;c.length=source->length;
        }else{
            c.name=t.name+" 01";
            c.start=project.barStart(jlimit(0.,65532.,audio.position()));
            c.length=jmin(65536.,project.beatForBar(project.barNumber(c.start)+3))-c.start;
        }
        t.clips.push_back(std::move(c));
        checkpoint();arrangement.clearSelection();
        project.tracks.push_back(std::move(t));
        arrangement.resized();select((int)project.tracks.size()-1,0);
        changed(true);
    }
    if(track()->frozenFile.isNotEmpty()){
        showStatus(String::fromUTF8("패드를 편집하려면 먼저 Freeze를 해제하세요."));return;
    }
    showSampleView(*track(),"drumsampler","Drum Sampler");
}
void Studio::openBrowser(){
    if(browserWindow){browserWindow->setVisible(true);browserWindow->toFront(true);return;}
    auto w=std::make_unique<ToolWindow>("Browser",makeBrowser(*this),true);
    w->setLookAndFeel(&theme);w->setResizeLimits(590,430,1800,1200);w->attach(workspace,"browser");
    w->onClose=[safe=Component::SafePointer<Studio>(this),expected=w.get()]{if(safe&&safe->browserWindow.get()==expected)safe->browserWindow.reset();};
    connectEditorShortcuts(*w);w->setVisible(true);browserWindow=std::move(w);
}
void Studio::syncPatternMode(){
    auto* c=clip();
    if(!c||audio.midiRecording()||audio.isRecording())patternMode=false;
    audio.setPatternRange(patternMode?Range<double>{c->start,c->start+c->length}:Range<double>{});
    songButton.setToggleState(!patternMode,dontSendNotification);
    patternButton.setToggleState(patternMode,dontSendNotification);
    patternButton.setEnabled(c&&!audio.isRecording()&&!audio.midiRecording());
    loop.setEnabled(!patternMode&&!audio.isRecording());
    automationButton.setEnabled(track()!=nullptr||automationLane!=nullptr);
    linkButton.setEnabled(c!=nullptr);
    patternList.setButtonText(c?c->name:String::fromUTF8("패턴 선택"));
    pianoButton.setButtonText(audioClip()?"Audio Editor":"Piano Roll");
    pianoButton.setEnabled(c||audioClip());
}
void Studio::setPatternMode(bool enabled){
    patternMode=enabled&&clip()&&!audio.isRecording()&&!audio.midiRecording();
    syncPatternMode();
    if(patternMode)arrangement.showBeat(clip()->start);
    arrangement.repaint();
}
void Studio::addPattern(){
    auto* base=clip();
    double at=0;
    int count=0;
    for(auto& t:project.tracks) {
        if(t.instrument=="audio")continue;
        if(t.clips.size()>=2048){showStatus(String::fromUTF8("트랙 파트 개수 한도 도달"));return;}
        for(auto& c:t.clips)at=jmax(at,c.start+c.length);
        count=jmax(count,(int)t.clips.size());
    }
    at=project.beatForBar(std::ceil(project.barPosition(at)-1.e-7));
    const double length=base?base->length:project.barLength(at)*2;
    if(at>65532||at+length>65536)return;
    int chosen=-1;
    for(int i=0;i<(int)project.tracks.size();++i)
        if(project.tracks[i].instrument!="audio" && (i==selectedTrack||chosen<0))chosen=i;
    if(chosen<0){showStatus(String::fromUTF8("악기 트랙을 먼저 추가해 주세요"));return;}
    checkpoint();arrangement.clearSelection();
    for(auto& t:project.tracks){
        if(t.instrument=="audio")continue;
        Clip c;c.start=at;c.length=length;c.name="Pattern "+String(count+1).paddedLeft('0',2);
        t.clips.push_back(c);
    }
    if(project.loopStart==0&&project.loopEnd>=at-1.e-7)project.loopEnd=jmax(project.loopEnd,at+length);
    select(chosen,(int)project.tracks[chosen].clips.size()-1);changed(true);
    setPatternMode(true);audio.seek(at);arrangement.showBeat(at);
}
void Studio::showPatterns(){
    // IDs are local to this menu. Packing track and clip into a number
    // could collide with a command or spill into the following track.
    auto choices=std::make_shared<std::vector<std::pair<int,int>>>();
    PopupMenu m;
    if(!linkButton.isVisible()){
        m.addItem(1,String::fromUTF8("연결 반복    Cmd/Ctrl+Shift+D"),clip()!=nullptr);
        m.addSeparator();
    }
    for(int ti=0;ti<(int)project.tracks.size();++ti){
        auto& t=project.tracks[ti];if(t.clips.empty())continue;
        PopupMenu sub;
        std::vector<std::pair<double,int>> order;
        for(int i=0;i<(int)t.clips.size();++i)order.emplace_back(t.clips[i].start,i);
        std::sort(order.begin(),order.end());
        if(ti==selectedTrack)m.addSectionHeader(t.name);
        auto& destination=ti==selectedTrack?m:sub;
        for(auto [at,i]:order){
            const auto& part=t.clips[(size_t)i];
            choices->emplace_back(ti,i);
            destination.addItem(1+(int)choices->size(),String(project.barNumber(at)).paddedLeft('0',3)+"   "+part.name+
                (part.patternId.isNotEmpty()?"  [L]":""),true,ti==selectedTrack&&i==selectedClip);
        }
        if(ti!=selectedTrack)m.addSubMenu(t.name,sub);
    }
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(&patternList),[safe=Component::SafePointer<Studio>(this),rev=revision(),choices](int r){
        if(!safe||r<=0||safe->revision()!=rev)return;
        if(r==1){safe->arrangement.duplicateParts(true,safe->patternMode);return;}
        if(!isPositiveAndBelow(r-2,(int)choices->size()))return;
        const auto [row,column]=choices->at((size_t)r-2);
        safe->arrangement.clearSelection();safe->select(row,column);
        if(auto* c=safe->clip()){safe->audio.seek(c->start);safe->arrangement.showBeat(c->start);}
    });
}
void Studio::duplicateTrack(){
    if(!track()||project.tracks.size()>=limits21::tracks||busy()||audio.isRecording()||audio.midiRecording())return;
    size_t notes=0,controls=0,points=0;
    for(const auto& lane:project.controlTracks)controls+=lane.controls.size();
    for(const auto& t:project.tracks)for(const auto& c:t.clips){
        const size_t copies=&t==track()?2:1;
        notes+=c.notes.size()*copies;controls+=c.controls.size()*copies;
        for(const auto& n:c.notes)points+=n.expression.size()*copies;
    }
    if(notes>limits21::events||controls>limits21::events||points>limits21::events){showStatus(String::fromUTF8("복제 시 MIDI 이벤트 한도 초과"));return;}
    withStates27(selectedTrack,String::fromUTF8("트랙 복제"),[this]{duplicateReady27();});
}
void Studio::duplicateReady27(){
    if(!track()||project.tracks.size()>=limits21::tracks)return;
    if((int)project.tracks.size()+drumOut::count(project)+1+(int)track()->channels.size()>limits21::tracks){
        showStatus(String::fromUTF8("복제 시 트랙과 드럼 채널 한도 초과"));return;
    }
    checkpoint();Track t=*track();
    t.id=Uuid().toString();drumOut::renew(t);t.name+=String::fromUTF8(" 복사본");t.solo=false;
    t.colour=studio_ui::trackColour((int)project.tracks.size());
    // Keep the clone selected and reachable even if its source is the
    // representative of a collapsed folder or folded bus.
    folders21::reveal(project,t.folder);
    if(t.bus>0&&t.bus<=limits21::buses)project.folded[(size_t)t.bus-1]=false;
    project.tracks.push_back(std::move(t));arrangement.clearSelection();arrangement.resized();
    select((int)project.tracks.size()-1,selectedClip);changed(true);
}
void Studio::renamePart(){
    if(!clip()&&!audioClip())return;
    inputValue(String::fromUTF8("파트 이름 변경"),String::fromUTF8("이름"),clip()?clip()->name:audioClip()->name,
      [this,ti=selectedTrack,ci=selectedClip,ai=selectedAudio,rev=revision()](String value){
        if(revision()!=rev||ti!=selectedTrack||ci!=selectedClip||ai!=selectedAudio||value.isEmpty())return;
        checkpoint();if(auto* c=clip())c->name=value;else if(auto* c=audioClip())c->name=value;changed(true);
    });
}
void Studio::markerMenu(double beat){
    PopupMenu menu;
    int index=-1;
    for(int i=0;i<(int)project.markers.size();++i)
        if(std::abs(project.markers[i].beat-beat)*arrangement.beatWidth<10){index=i;break;}
    menu.addItem(1,String::fromUTF8("마커 추가"));
    if(index>=0){menu.addItem(2,String::fromUTF8("마커 이름 변경"));menu.addItem(3,String::fromUTF8("마커 삭제"));}
    menu.addSeparator();
    for(int i=0;i<(int)project.markers.size();++i){
        auto& mark=project.markers[i];menu.addItem(10+i,String(project.barNumber(mark.beat))+"   "+mark.name);
    }
    menu.showMenuAsync(PopupMenu::Options(),[safe=Component::SafePointer<Studio>(this),beat,index,rev=revision()](int r){
        if(!safe||!r||safe->revision()!=rev)return;
        auto& markers=safe->project.markers;
        if(r>=10){double at=markers[r-10].beat;safe->setPatternMode(false);safe->audio.seek(at);safe->arrangement.showBeat(at);return;}
        if(r==3){safe->checkpoint();markers.erase(markers.begin()+index);safe->changed();return;}
        safe->inputValue(String::fromUTF8("마커"),String::fromUTF8("이름"),r==1?"Marker "+String(markers.size()+1):markers[index].name,
            [safe,beat,index,rev,r](String name){
                if(!safe||safe->revision()!=rev||name.isEmpty())return;
                safe->checkpoint();auto& list=safe->project.markers;
                if(r==1)list.push_back({beat,name});else list[index].name=name;
                std::stable_sort(list.begin(),list.end(),[](auto& a,auto& b){return a.beat<b.beat;});
                safe->changed();
            });
    });
}
// Studio -------------------------------------------------------------------
Studio::Studio():arrangement(*this),piano(*this) {
    setLookAndFeel(&theme); setWantsKeyboardFocus(true);
    addAndMakeVisible(inspectorView);inspectorView.setViewedComponent(&inspectorContent,false);inspectorView.setScrollBarsShown(true,false);
    addAndMakeVisible(recordOptions);recordOptions.setWantsKeyboardFocus(false);
    recordOptions.setButtonText("v");
    recordOptions.setTitle(String::fromUTF8("녹음 방식"));
    recordOptions.setTooltip(String::fromUTF8("녹음 방식 선택 · 오디오, MIDI 키보드"));
    recordOptions.onClick=[this]{recordMenu11();};
    addAndMakeVisible(searchButton);searchButton.setComponentID("projectFind");
    searchButton.setWantsKeyboardFocus(false);
    searchButton.setTooltip(String::fromUTF8("프로젝트 검색   Cmd/Ctrl+F"));
    searchButton.onClick=[this]{openProjectSearch();};
    addAndMakeVisible(toolsButton);toolsButton.onClick=[this]{toolsMenu();};
    trackName.setFont(FontOptions(16));
    for(auto* field:{&trackName,&partLength}){field->setJustification(Justification::centredLeft);field->setIndents(4,0);}
    for(Component* c:std::initializer_list<Component*>{&deleteTrackButton,&midiImportButton,&editPartButton,&mixerButton,&importButton,&recordButton,&clickButton,&menu,&save,&undoButton,&redoButton,&exportButton,&audioButton,&about,&play,&stop,&loop,&add,&tempoLabel,&meterLabel,&positionLabel,&titleLabel,&editorLabel,&snapLabel,&statusLabel,&trackLabel,&instrumentLabel,&gainLabel,&panLabel,&spaceLabel,&partLabel,&tempo,&gain,&pan,&space,&meter,&snapBox,&instrument,&partLength,&trackName,&layerButton,&pluginButton,&editSound,&mute,&solo,&duplicatePart,&quantizeButton,&duplicateNotes,&removeNotes,&zoomOut,&zoomIn,&arrangement}) addAndMakeVisible(c);
    for(Component* c:std::initializer_list<Component*>{&trackLabel,&deleteTrackButton,&trackName,&instrumentLabel,&instrument,&editSound,&layerButton,&pluginButton,&gainLabel,&gain,&panLabel,&pan,&spaceLabel,&space,&mute,&solo,&partLabel,&partLength,&editPartButton,&duplicatePart,&importButton,&midiImportButton})inspectorContent.addAndMakeVisible(c);
    for(auto* b:{&menu,&save,&exportButton,&audioButton,&about,&play,&stop,&loop,&add,&layerButton,&pluginButton,&editSound,&mute,&solo,&duplicatePart,&quantizeButton,&duplicateNotes,&removeNotes,&zoomOut,&zoomIn}) b->setWantsKeyboardFocus(false);
    for(auto* s:{&tempo,&gain,&pan,&space}) {s->setSliderStyle(Slider::LinearHorizontal);s->setTextBoxStyle(Slider::TextBoxRight,false,48,24);s->setWantsKeyboardFocus(false);}
    tempo.setSliderStyle(Slider::IncDecButtons);tempo.setTextBoxStyle(Slider::TextBoxLeft,false,53,28);tempo.setRange(30,300,.1);tempo.setValue(126,dontSendNotification);
    gain.setRange(-72.,Decibels::gainToDecibels(1.5),0);
    gain.setTextBoxStyle(Slider::TextBoxRight,false,78,24);
    gain.setSkewFactorFromMidPoint(-15.);
    gain.setDoubleClickReturnValue(true,0);
    gain.textFromValueFunction=[](double v){
        return v<=-72?String::fromUTF8("−∞ dB"):(v>.05?"+":"")+String(v,1)+" dB";
    };
    gain.valueFromTextFunction=[](const String& text){
        if(text.containsChar(0x221e)||text.containsIgnoreCase("inf"))return -72.;
        return replaceText(text,String::fromUTF8("−"),"-").getDoubleValue();
    };
    pan.setRange(-1,1,.01);pan.setDoubleClickReturnValue(true,0);
    pan.setTextBoxStyle(Slider::TextBoxRight,false,62,24);
    pan.textFromValueFunction=[](double v){
        auto n=roundToInt(v*100);
        return n==0?String("C"):String(n<0?"L ":"R ")+String(std::abs(n));
    };
    pan.valueFromTextFunction=[](const String& value){
        const auto text=value.trim().toUpperCase();
        const auto n=text.retainCharacters("0123456789.-").getDoubleValue()/100.;
        return text.containsChar('L')?-std::abs(n):n;
    };
    space.setRange(0,1,.01);space.setTextBoxStyle(Slider::TextBoxRight,false,62,24);
    space.textFromValueFunction=[](double v){return String(roundToInt(v*100))+" %";};
    space.valueFromTextFunction=[](const String& s){return s.getDoubleValue()/100.;};
    for(auto* slider:{&gain,&pan,&space}){
        slider->setScrollWheelEnabled(false);
        slider->setColour(Slider::textBoxBackgroundColourId,Colour(0xff292736));
        slider->setColour(Slider::textBoxOutlineColourId,Colours::transparentBlack);
        slider->updateText();
    }
    for(Component*c:std::initializer_list<Component*>{&editorLabel,&snapLabel,&snapBox,&quantizeButton,&duplicateNotes,&removeNotes,&zoomOut,&zoomIn})c->setVisible(false);
    for(auto* b:{&songButton,&patternButton,&rackButton,&browserButton,&pianoButton,&patternList,&newPattern,&linkButton,&followButton,&automationButton}){
        addAndMakeVisible(b);b->setWantsKeyboardFocus(false);
    }
    songButton.onClick=[this]{setPatternMode(false);};
    patternButton.onClick=[this]{setPatternMode(true);};
    patternButton.setTooltip(String::fromUTF8("선택한 파트 구간을 모든 트랙에서 반복"));
    rackButton.onClick=[this]{openChannelRack();};rackButton.setTooltip(String::fromUTF8("Step Grid · F6"));
    browserButton.onClick=[this]{openBrowser();};browserButton.setTooltip(String::fromUTF8("Browser · F8"));
    pianoButton.onClick=[this]{openEditor();};pianoButton.setTooltip(String::fromUTF8("선택한 파트 편집 · F7"));
    mixerButton.setTooltip(String::fromUTF8("Mixer · F9"));
    automationButton.onClick=[this]{openAutomation();};
    automationButton.setTooltip(String::fromUTF8("A  Playlist Automation 전환\nShift+A  MIDI 파트 Automation"));
    patternList.onClick=[this]{showPatterns();};
    newPattern.onClick=[this]{addPattern();};newPattern.setTooltip(String::fromUTF8("모든 악기 트랙에 빈 패턴 추가"));
    linkButton.onClick=[this]{arrangement.duplicateParts(true,patternMode);};
    linkButton.setTooltip(String::fromUTF8("선택 파트 연결 반복 · Cmd/Ctrl + Shift + D\nPattern 모드에서는 길이와 시작이 같은 파트를 함께 반복"));
    followButton.setClickingTogglesState(true);
    followButton.setToggleState(arrangement.follow,dontSendNotification);
    followButton.onClick=[this]{
        arrangement.follow=followButton.getToggleState();
        if(arrangement.follow&&!audio.isPlaying())arrangement.showBeat(audio.position());
    };
    for(Component* item:std::initializer_list<Component*>{&snapLabel,&snapBox,&zoomIn,&zoomOut})item->setVisible(true);
    deleteTrackButton.onClick=[this]{deleteTrack();};
    deleteTrackButton.setTitle(String::fromUTF8("트랙 삭제"));
    deleteTrackButton.setTooltip(String::fromUTF8("선택한 트랙 삭제\n실행 취소로 복원할 수 있음"));
    deleteTrackButton.setWantsKeyboardFocus(false);
    editPartButton.onClick=[this]{openEditor();};
    midiImportButton.onClick=[this]{importMidiDialog();};
    exportButton.setButtonText(juce::String::fromUTF8("내보내기"));
    mixerButton.onClick=[this]{openMixer();};importButton.onClick=[this]{importAudio();};recordButton.onClick=[this]{toggleRecord();};clickButton.setClickingTogglesState(true);clickButton.onClick=[this]{checkpoint();project.metronome=clickButton.getToggleState();mixerChanged();};
    tempoLabel.setText(tr("TEMPO"),dontSendNotification);meterLabel.setText(tr("METER"),dontSendNotification);snapLabel.setText(tr("SNAP"),dontSendNotification);
    for(auto* l:{&tempoLabel,&meterLabel,&snapLabel,&trackLabel,&instrumentLabel,&gainLabel,&panLabel,&spaceLabel,&partLabel}) {l->setFont(FontOptions(13));l->setColour(Label::textColourId,muted);}
    for(int d:{4,8,2,16})for(int i=1;i<=16;++i)meter.addItem(String(i)+" / "+String(d),i*100+d);
    snapBox.addItemList({"1/4","1/8","1/16","1/32","1/64","1/8 T","1/16 T","1/32 T"},1);snapBox.setSelectedId(3,dontSendNotification);
    for (const auto& kind : instrumentIds) {
        if (kind=="sana" || kind=="gm" || kind=="vst3") instrument.addSeparator();
        instrument.addItem(kind=="vst3" ? tr("External VST3...") : instrumentName(kind), instrumentIds.indexOf(kind)+1);
    }
    instrument.addItem("Monginst",102);
    instrument.addItem("Vial",101);
    partLength.setInputRestrictions(12,"0123456789.");partLength.setSelectAllWhenFocused(true);
    trackLabel.setText(tr("SELECTED TRACK"),dontSendNotification);instrumentLabel.setText(tr("INSTRUMENT"),dontSendNotification);
    gainLabel.setText(tr("LEVEL"),dontSendNotification);panLabel.setText(tr("PAN"),dontSendNotification);spaceLabel.setText(tr("REVERB"),dontSendNotification);partLabel.setText(String::fromUTF8("파트 길이 (마디)"),dontSendNotification);
    menu.onClick=[this]{projectMenu();};save.onClick=[this]{saveProject();};undoButton.onClick=[this]{undo();};redoButton.onClick=[this]{redo();};exportButton.onClick=[this]{PopupMenu choices;choices.addItem(1,juce::String::fromUTF8("오디오 파일…"));choices.addItem(2,juce::String::fromUTF8("MIDI 파일…"));choices.showMenuAsync(PopupMenu::Options().withTargetComponent(&exportButton),[safe=Component::SafePointer<Studio>(this)](int id){if(!safe)return;if(id==1)safe->exportAudio();if(id==2)safe->exportMidi();});};audioButton.onClick=[this]{audioSettings();};
    play.onClick=[this]{togglePlayback();};stop.onClick=[this]{finishAutomation();if(audio.midiRecording())toggleMidiTake();if(audio.isRecording())finishRecording();audio.setPlaying(false);audio.seek(patternMode&&clip()?clip()->start:0);};
    loop.setClickingTogglesState(true);loop.onClick=[this]{checkpoint();project.loop=loop.getToggleState();changed();};add.onClick=[this]{addTrack();};
    mute.setClickingTogglesState(true);solo.setClickingTogglesState(true);mute.onClick=[this]{toggleTrackMute();};solo.onClick=[this]{toggleTrackSolo();};
    styleMute(mute);styleSolo(solo);mute.setTooltip("Mute (M)");solo.setTooltip("Solo (S)");
    tempo.onDragStart=[this]{tempoGesture=true;tempoCheckpoint=false;};
    tempo.onDragEnd=[this]{tempoGesture=tempoCheckpoint=false;};
    tempo.onValueChange=[this]{if(!updating){
        if(!tempoGesture||!tempoCheckpoint){checkpoint();tempoCheckpoint=true;}
        auto it=std::upper_bound(project.tempos.begin(),project.tempos.end(),audio.position(),[](double b,const TempoChange& e){return b<e.beat;});if(it==project.tempos.begin())project.bpm=tempo.getValue();else std::prev(it)->bpm=tempo.getValue();project.rebuildTimeline();tempoChanged28();}};
    meter.onChange=[this]{if(!updating){checkpoint();auto m=project.meterAt(audio.position());project.meters.push_back({m.beat,meter.getSelectedId()/100,meter.getSelectedId()%100});project.rebuildTimeline();changed(true);}};
    snapBox.onChange=[this]{piano.setGrid(grids[jlimit(0,7,snapBox.getSelectedId()-1)]);};
    for(auto* slider:{&gain,&pan,&space}){
        slider->onDragStart=[slider]{slider->getProperties().set("dragEdit",1);};
        slider->onDragEnd=[slider]{slider->getProperties().remove("dragEdit");};
        slider->onValueChange=[this,slider]{
            if(updating||!track())return;
            const int gesture=slider->getProperties()["dragEdit"];
            if(gesture!=2)checkpoint();
            if(gesture==1)slider->getProperties().set("dragEdit",2);
            // Changing one value must never round its neighbours, e.g. a
            // low-level channel after importing high-resolution MIDI.
            const auto value=slider->getValue();
            if(slider==&gain)track()->gain=(float)Decibels::decibelsToGain(value,-72.);
            else if(slider==&pan)track()->pan=(float)value;
            else track()->space=(float)value;
            ++editGeneration;dirty=true;audio.updateMixer(project);arrangement.repaint();
        };
    }
    trackName.onReturnKey=[this]{
        auto name=trackName.getText().trim();
        if(track()&&name.isNotEmpty()&&name!=track()->name){checkpoint();track()->name=name;changed(true);}
        else refreshInspector();
        grabKeyboardFocus();
    };
    trackName.onEscapeKey=[this]{grabKeyboardFocus();refreshInspector();};
    trackName.setSelectAllWhenFocused(true);trackName.setTooltip(tr("Press Enter to rename this track"));
    titleLabel.setEditable(false,true,false);titleLabel.setTooltip(tr("Double-click to rename this project"));
    titleLabel.onTextChange=[this]{if(!updating){checkpoint();project.title=titleLabel.getText().trim().trimCharactersAtEnd(" *");if(project.title.isEmpty())project.title=tr("Untitled orbit");changed();}};
    instrument.onChange=[this]{
        if (updating || !track()) return;
        if(instrument.getSelectedId()==102){
            // Nothing changes until a sound is picked in the window.
            refreshInspector();
            openMonginst();
            return;
        }
        if(instrument.getSelectedId()==101){
            const auto vst=setup::bundledFolder().getChildFile("Vial.vst3");
            KnownPluginList synth;
            for(const auto& d:audio.plugins.getTypes())
                if(d.fileOrIdentifier==vst.getFullPathName()&&d.isInstrument&&d.name=="Vial"){setInstrumentPlugin(d);return;}
            if(setup::scanOne(audio.formats,vst,synth)){
                auto d=synth.getTypes().getFirst();
                audio.plugins.addType(d);
                setInstrumentPlugin(d);return;
            }
            refreshInspector();
            showError(String::fromUTF8("내장 Vial을 찾을 수 없습니다. 배포 폴더를 다시 확인해 주세요."));return;
        }
        const int index=instrument.getSelectedId()-1;
        if (!isPositiveAndBelow(index,instrumentIds.size())) { refreshInspector(); return; }
        const auto kind=instrumentIds[index];
        if (kind.isEmpty() || kind=="audio") { refreshInspector(); return; }
        if (kind=="vst3") { loadPlugin(); return; }
        if (kind=="fami"&&!setup::famisynthInstalled()) {
            refreshInspector();openSetup({setup::AddOn::famisynth});return;
        }
        if (isSampleLibrary(kind)) {
            const auto patches=samplePatches(kind);
            if (patches.isEmpty()) {
                refreshInspector();
                showStatus(sampleLibraryName(kind)+String::fromUTF8(" · 창 → 소리 라이브러리…에서 설치하거나 기존 폴더를 연결하세요."));
                return;
            }
            if (setSamplePatch(track()->id,kind,patches[0]) && patches.size()>1) openInstrument();
            return;
        }
        if(kind=="drumsampler"&&(busy()||track()->instrument=="audio"||track()->frozenFile.isNotEmpty())){
            refreshInspector();showStatus(String::fromUTF8("편집 가능한 MIDI 트랙을 선택하세요."));return;
        }
        checkpoint();
        closeTrackEditor23(track()->id);
        track()->drumPads.clear();track()->grid={};
        if(kind=="drumsampler"){track()->grid.expanded=1;track()->grid.pitch=36;}
        track()->frozenFile.clear();
        track()->freezeStamp.clear();
        track()->instrument=kind;track()->gmProgram=0;
        track()->samplePatch.clear();
        track()->sampleSwitch=-1;
        track()->pluginXml.clear();
        track()->pluginState.clear();
        changed(true);
        if(kind=="drumsampler")openDrumSampler();
    };
    instrument.onReselect=[this](int id){
        if(!track())return;
        if(id==102)openMonginst();
        else if(id==instrumentIds.indexOf("drumsampler")+1)openDrumSampler();
        else if(isPositiveAndBelow(id-1,instrumentIds.size())&&isSampleLibrary(instrumentIds[id-1]))openInstrument();
    };
    layerButton.onClick=[this]{openLayers();};
    layerButton.setTooltip(String::fromUTF8("Layer 편집  ·  F11"));
    pluginButton.setButtonText("VST3...");
    pluginButton.onClick=[this]{loadPlugin();};editSound.onClick=[this]{openInstrument();};duplicatePart.onClick=[this]{duplicateClip();};
    partLength.onEscapeKey=[this]{grabKeyboardFocus();refreshInspector();};
    partLength.onReturnKey=[this]{
        if(!clip())return;
        const auto bars=partLength.getText().getDoubleValue();
        const auto start=clip()->start;
        const auto length=project.beatForBar(project.barPosition(start)+bars)-start;
        grabKeyboardFocus();
        if(!(length>=.01&&start+length<=65536)){refreshInspector();return;}
        const auto id=track()->id;const int index=selectedClip;auto before=*clip();
        auto candidate=before;const bool trims=!edit::trimPart(candidate,length,false);
        auto apply=[safe=Component::SafePointer<Studio>(this),id,index,before,length](int result){
            if(!safe||!safe->track()||safe->track()->id!=id||safe->selectedClip!=index||!safe->clip()||*safe->clip()!=before)return;
            if(result==1){safe->checkpoint();edit::trimPart(*safe->clip(),length,true);
                safe->piano.clearSelection();safe->changed(true);
            }else safe->refreshInspector();
        };
        if(trims)AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::WarningIcon)
            .withTitle(String::fromUTF8("파트 줄이기")).withMessage(String::fromUTF8("새 끝점 뒤의 음표와 MIDI 이벤트를 잘라낼까요?"))
            .withButton(String::fromUTF8("줄이기")).withButton(String::fromUTF8("취소")),apply);
        else if(std::abs(length-before.length)>1.e-8)apply(1);else refreshInspector();
    };
    quantizeButton.onClick=[this]{piano.quantize();};duplicateNotes.onClick=[this]{piano.duplicateSelected();};removeNotes.onClick=[this]{piano.removeSelected();};
    zoomIn.onClick=[this]{arrangement.zoom(1.25,arrangement.labelWidth);};
    zoomOut.onClick=[this]{arrangement.zoom(.8,arrangement.labelWidth);};
    about.onClick=[this]{openHelp();};about.setTitle(juce::String::fromUTF8("도움말"));about.setTooltip(juce::String::fromUTF8("도움말 · F1"));
    pluginButton.setTooltip(tr("Load an installed arm64 VST3 instrument, such as Serum 2"));editSound.setTooltip(tr("Open the SANA or external instrument editor"));
    partLength.setTooltip(tr("Shortening a part trims notes. Undo restores them."));
    setupWorkspace();
    setSize(1320,870);
    const auto startup=audio.setProject(project);
    piano.resetView();refreshInspector();
    titleLabel.setText(displayText(project.title),dontSendNotification);
    positionLabel.setText("001.1.1",dontSendNotification);
    showStatus(startup.isEmpty()?String::fromUTF8("준비됨"):startup);
    audio.outputFile12=studioData("outputs-v1.json");
    const auto err=audio.startDevice(studioData("audio-v1.xml")); if(err.isNotEmpty())showError(err);
    else if(audio.deviceMemory.usesSubstitute())showStatus(String::fromUTF8("저장한 오디오 장치를 열지 못해 다른 장치로 재생합니다. 창 → 오디오 설정"));
    startTimerHz(20);
    workspace.load(studioData("workspace-v1.json"));
    simple25=workspace.simple25;displayScale25=workspace.zoom25;
    audio.midiLearn23.load(studioData("midi-learn-v1.json"));
    arrangement.setRowHeight(workspace.height,0);
    showTrackInspector(workspace.inspector);
    setupRecovery();loadShortcuts();audio.selectMidiTrack(selectedTrack);
}
Studio::~Studio() {playheadTimer.stopTimer();if(recoveryJob.valid())recoveryJob.wait();projectSearch.reset();automationLane.reset();if(ownsRecovery)studioData("recovery.hwaddoru").deleteFile();if(auto list=audio.plugins.createXml())list->writeTo(studioData("plugins.xml"));stopTimer();rackWindow.reset();browserWindow.reset();helpWindow.reset();audio.finishRecording();editorWindow.reset();mixerWindow.reset();if(exportThread.joinable())exportThread.join();closeEditors();settingsWindow.clear();
    workspace.height=arrangement.rowHeight;
    if(workspace.file!=File())workspace.save();
    audio.setPlaying(false);setLookAndFeel(nullptr);if(sessionMarker!=File())sessionMarker.deleteFile();}
#include "Workspace20.inc"
#include "Document25.inc"
#include "Session27.inc"
#include "View25.inc"
String Studio::meterText(){
    auto db=[](float value){return value>0?String(Decibels::gainToDecibels(value),1):String("--");};
    auto loud=audio.loudness.integrated.load();
    String meters="CPU "+String((int)(audio.devices.getCpuUsage()*100))+"%  XR "+String(audio.dropouts.load()+jmax(0,audio.devices.getXRunCount()))+"    "+(std::isfinite(loud)?String(loud,1):String("--"))+" LUFS   "+db(audio.loudness.truePeak.load())+" dBTP";
    if(audio.latencyExceeded())meters="PDC !    "+meters;
    else if(auto n=audio.latencySamples();n>0)meters="PDC "+String(1000.*n/audio.rate(),1)+" ms    "+meters;
    if(audio.inputPeak.load()>.98f)meters+="  PEAK";
    return meters;
}
void Studio::paint(Graphics& g) {
    const int width=getWidth();
    if(g.getClipBounds().getY()<getHeight()-28){
        const Colour edge(0xff4a465a);
        g.fillAll(Colour(0xff262532));
        g.setColour(Colour(0xff353242));g.fillRect(0,0,width,56);
        g.setColour(Colour(0xff302e3c));g.fillRect(0,56,width,43);
        if(inspectorView.isVisible()){
            auto box=inspectorView.getBounds();
            g.setColour(Colour(0xff353242));g.fillRect(box);
            g.setColour(edge);g.fillRect(box.withWidth(1));
        }
        static auto logo=ImageCache::getFromMemory(HwaddoruFonts::hwaddorulogo_png,HwaddoruFonts::hwaddorulogo_pngSize);
        g.setImageResamplingQuality(Graphics::lowResamplingQuality);g.drawImage(logo,{9,5,46,46});
        text(g,"HWADDORU",{63,16,129,24},17,ink,Justification::centredLeft,true);
        g.setColour(edge);
        for(int x:{menu.getX()-5,homeButton.getX()-5,patternList.getX()-6,followButton.getX()-6,zoomOut.getX()-6}){
            int top=(x==menu.getX()-5||x==homeButton.getX()-5)?15:67;
            g.fillRect(x,top,1,top==15?26:21);
        }
        g.fillRect(0,55,width,1);g.fillRect(0,98,width,1);
    }
    if(g.getClipBounds().getBottom()<=getHeight()-28)return;
    g.setColour(Colour(0xff302e3c));g.fillRect(0,getHeight()-28,width,28);
    g.setColour(Colour(0xff4a465a));g.fillRect(0,getHeight()-28,width,1);
    text(g,meterText(),{getWidth()-600,getHeight()-26,465,24},12, audio.inputPeak.load()>.98f?studio_ui::warning:muted,Justification::centredRight);
    const float level=audio.level();g.setColour(line);g.fillRoundedRectangle((float)getWidth()-128,(float)getHeight()-18,103,6,2);g.setColour(level>.9f?studio_ui::warning:accent);g.fillRoundedRectangle((float)getWidth()-128,(float)getHeight()-18,103*jlimit(0.f,1.f,level),6,2);
}
void Studio::resized() {
    if(missingPlugins)missingPlugins->setBounds(12,getHeight()-108,jmin(1020,getWidth()-24),72);
    if(renderOverlay)renderOverlay->setBounds(getLocalBounds());
    if(projectSearch)projectSearch->setBounds(getLocalBounds());
    const int width=getWidth();
    const bool tight=width<1250;
    int x=192;
    auto first=[&](Component& c,int w){c.setBounds(x,13,w,30);x+=w+(tight?1:3);};
    first(menu,64);first(save,28);first(undoButton,26);first(redoButton,26);x+=8;
    first(homeButton,26);first(play,32);first(stop,27);first(recordButton,26);
    first(recordOptions,16);first(loop,55);first(clickButton,28);x+=5;
    first(positionLabel,tight?78:93);first(tempoLabel,36);first(tempo,96);first(meter,74);
    int right=width-10;
    auto end=[&](Component& c,int w){right-=w;c.setBounds(right,13,w,30);right-=2;};
    end(about,24);end(audioButton,28);end(exportButton,69);
    end(favoritesButton,27);end(toolsButton,41);end(searchButton,27);
    int gap=right-x-8;
    if(gap>=72)titleLabel.setBounds(x+4,13,gap,30);
    else titleLabel.setBounds(8,getHeight()-26,139,24);
    titleLabel.setJustificationType(gap>=72?Justification::centred:Justification::centredLeft);
    titleLabel.setTooltip(project.title+String::fromUTF8("\n더블클릭으로 프로젝트 이름 변경"));
    x=9;
    auto tool=[&](Component& c,int w){c.setBounds(x,62,w,30);x+=w+2;};
    std::array<Component*,Toolbar23::count> nav23{&playlistButton,&pianoButton,&mixerButton,&rackButton,&browserButton,&automationButton};
    constexpr int widths23[Toolbar23::count]={87,96,58,102,71,92};
    for(int id:workspace.toolbar.order){
        auto& c=*nav23[(size_t)id];c.setVisible(simple25?(id==0||id==1||id==2||id==4):workspace.toolbar.visible[(size_t)id]);
        if(c.isVisible())tool(c,widths23[id]);
    }
    x+=11;
    tool(songButton,48);tool(patternButton,69);
    right=width-9;
    auto last=[&](Component& c,int w){right-=w;c.setBounds(right,62,w,30);right-=2;};
    last(inspectorButton,95);right-=5;
    last(zoomIn,23);last(zoomOut,23);right-=9;last(snapBox,74);last(snapLabel,42);last(followButton,58);
    // Keep pattern actions reachable in small windows, including opening a
    // linked repeat from the pattern menu when there is no room for its button.
    x+=8;
    bool showLink=!simple25&&right-x>=202;
    linkButton.setVisible(showLink);
    tool(patternList,jlimit(65,248,right-x-42-(showLink?78:0)));tool(newPattern,26);
    if(showLink)tool(linkButton,76);
    const int iw=inspectorView.isVisible()?224:0;
    const int available=getHeight()-127;
    inspectorView.setBounds(width-iw,99,iw,available);
    inspectorContent.setSize(207,simple25?572:616);
    int iy=17;trackLabel.setBounds(16,iy,125,18);deleteTrackButton.setBounds(144,iy-4,52,24);iy+=24;trackName.setBounds(16,iy,180,29);iy+=40;
    instrumentLabel.setBounds(16,iy,180,18);iy+=24;instrument.setBounds(16,iy,180,29);iy+=36;
    editSound.setBounds(16,iy,180,28);iy+=35;
    pluginButton.setVisible(!simple25);layerButton.setVisible(!simple25);
    if(!simple25){pluginButton.setBounds(16,iy,80,28);layerButton.setBounds(102,iy,94,28);iy+=42;}
    gainLabel.setBounds(16,iy,180,16);gain.setBounds(13,iy+18,185,27);iy+=54;
    panLabel.setBounds(16,iy,180,16);pan.setBounds(13,iy+18,185,27);iy+=54;
    spaceLabel.setBounds(16,iy,180,16);space.setBounds(13,iy+18,185,27);iy+=53;
    mute.setBounds(16,iy,85,28);solo.setBounds(111,iy,85,28);iy+=43;
    partLabel.setBounds(16,iy,180,16);partLength.setBounds(16,iy+22,180,28);iy+=58;editPartButton.setBounds(16,iy,85,28);duplicatePart.setBounds(108,iy,88,28);
    importButton.setBounds(16,iy+38,180,28);
    midiImportButton.setBounds(16,iy+74,180,28);
    const int lane=automationLane?jlimit(143,jmax(143,available-176),laneHeight):0;
    arrangement.setBounds(0,99,width-iw,available-lane);
    if(automationLane)automationLane->setBounds(0,getHeight()-28-lane,width-iw,lane);
    const int statusX=gap>=72?13:151;
    statusLabel.setBounds(statusX,getHeight()-26,getWidth()-610-statusX,24);statusLabel.setFont(FontOptions(13));
}
Track* Studio::track(){return selectedTrack>=0&&selectedTrack<(int)project.tracks.size()?&project.tracks[(size_t)selectedTrack]:nullptr;}
Clip* Studio::clip(){auto* t=track();return t&&selectedClip>=0&&selectedClip<(int)t->clips.size()?&t->clips[(size_t)selectedClip]:nullptr;}
const Clip* Studio::clip()const{return const_cast<Studio*>(this)->clip();}
int Studio::mixerBus()const{
    const int k=busOut::index(mixerChannel);
    return k<project.busCount?k:-1;
}
Track* Studio::mixerTrack(){
    if(const int k=mixerBus();k>=0)return &busOut::strip(project,k);
    auto* t=track();
    if(t)if(const int c=drumOut::find(*t,mixerChannel);c>=0)return &t->channels[(size_t)c];
    return t;
}
int Studio::mixerRow()const{
    if(const int k=mixerBus();k>=0)return busOut::engineRow(project,k);
    if(!isPositiveAndBelow(selectedTrack,(int)project.tracks.size()))return -1;
    return drumOut::engineIndex(project,selectedTrack,drumOut::find(project.tracks[(size_t)selectedTrack],mixerChannel));
}
float Studio::mixerLevel()const{
    const int k=mixerBus();
    return k>=0?audio.busLevel(k):audio.trackLevel(mixerRow());
}
Track* Studio::placeTrack(Place12 place){
    if(place==Place12::track)return track();
    if(place==Place12::master)return &project.master;
    return (int)place<project.busCount?&busOut::strip(project,(int)place):nullptr;
}
int Studio::placeRow(Place12 place)const{
    return place==Place12::track?selectedTrack:place==Place12::master?-1:busOut::engineRow(project,(int)place);
}
void Studio::mixerChanged(){
    ++editGeneration;dirty=true;
    busOut::mirror(project);
    // The first use of a bus strip, or the end of it, changes the rows of the engine.
    if(audio.needsRows12(project)){
        if(const auto error=audio.setProject(project);error.isNotEmpty())showStatus(error);
    }else audio.updateMixer(project);
    refreshInspector();
}
void Studio::showInMixer(const String& id){
    openMixer();
    if(mixerReveal)mixerReveal(id);
}
void Studio::select(int ti,int ci,bool keepAudioEditor){
    if(selectedTrack!=ti){finishAutomation();mixerChannel.clear();}
    const bool newFocus=selectedTrack!=ti||selectedClip!=ci;
    arrangement.trackScroll.reset();selectedTrack=ti;selectedClip=ci;selectedAudio=ci<0&&track()&&!track()->audioClips.empty()?0:-1;
    if(newFocus&&!keepAudioEditor)followEditor();
    const int visible=arrangement.visibleRows();int row=arrangement.rowIndex(ti);if(row<arrangement.firstTrack)arrangement.firstTrack=row;else if(row>=arrangement.firstTrack+visible)arrangement.firstTrack=row-visible+1;if(!audio.midiRecording())audio.selectMidiTrack(ti);if(newFocus)piano.resetView();refreshInspector();arrangement.repaint();}
// Strings share storage across snapshots. Count large contiguous payloads
// and serialized state conservatively, retaining at least one undo step.
size_t Studio::editBytes(const Project& p){
    size_t size=sizeof(Project)+p.tracks.size()*sizeof(Track);
    size+=p.tempos.size()*sizeof(TempoChange)+p.meters.size()*sizeof(MeterChange)+p.markers.size()*sizeof(Marker);
    size+=p.controlTracks.size()*sizeof(MidiControlTrack);
    for(const auto& marker:p.markers)size+=marker.name.getNumBytesAsUTF8();
    for(const auto& path:p.collapsedFolders)size+=sizeof(String)+path.getNumBytesAsUTF8()+4*sizeof(void*);
    auto count=[&](const auto& self,const Track& t)->void{
        size+=t.channels.size()*sizeof(Track);
        for(const auto& c:t.channels)self(self,c);
        size+=t.pluginState.getNumBytesAsUTF8()+t.pluginXml.getNumBytesAsUTF8();
        size+=t.grid.custom.size()*sizeof(int)+t.grid.source.getNumBytesAsUTF8();
        for(const auto& [key,label]:t.grid.names)size+=64+label.getNumBytesAsUTF8();
        for(const auto& [key,pad]:t.drumPads){size+=sizeof(DrumPad)+48+pad.file.getNumBytesAsUTF8()+pad.name.getNumBytesAsUTF8();for(const auto& s:pad.more)size+=sizeof(DrumSample)+s.file.getNumBytesAsUTF8();}
        size+=t.fxBindings.size()*sizeof(FxBinding);
        for(const auto& layer:t.layers)size+=sizeof(InstrumentLayer)+layer.state.getNumBytesAsUTF8();
        for(const auto& fx:t.inserts)size+=sizeof(EffectSlot)+fx.state.getNumBytesAsUTF8()+fx.xml.getNumBytesAsUTF8();
        for(const auto& c:t.clips){
            size+=sizeof(Clip)+c.notes.size()*sizeof(Note)+c.controls.size()*sizeof(MidiControl);
            for(auto& n:c.notes)size+=n.expression.size()*sizeof(Expression22);
            for(const auto& take:c.takes)size+=sizeof(take)+take.notes.size()*sizeof(Note)+take.controls.size()*sizeof(MidiControl);
            size+=c.linearLanes.size()*(sizeof(int)+4*sizeof(void*));
        }
        size+=t.audioClips.size()*sizeof(AudioClip);
        for(const auto& c:t.automationClips)size+=sizeof(c)+c.points.size()*sizeof(AutomationPoint);
    };
    count(count,p.master);
    for(const auto& t:p.tracks)count(count,t);
    for(const auto& t:p.controlTracks)size+=t.controls.size()*sizeof(MidiControl);
    return size;
}
// Only the UI thread edits the source model. Temporarily detach large MIDI
// arrays while copying metadata. Restore them before the snapshot escapes,
// including when allocation fails. Never keep a reference to live project data.
Studio::EditState Studio::currentEdit(const std::vector<EditState>& adjacent){
    EditState entry{{},selectedTrack,selectedClip,selectedAudio};
    struct Detached {
        std::vector<Note>* notes=nullptr;
        std::vector<MidiControl>* cc=nullptr;
        std::vector<Note> noteValues;
        std::vector<MidiControl> ccValues;
        ~Detached(){if(notes)notes->swap(noteValues);if(cc)cc->swap(ccValues);}
    };
    std::vector<std::unique_ptr<Detached>> detached;
    auto take=[&](int track,int clip,std::vector<Note>* notes,std::vector<MidiControl>& cc){
        size_t bytes=(notes?notes->size()*sizeof(Note):0)+cc.size()*sizeof(MidiControl);
        if(bytes<8192)return;
        const auto key=std::make_pair(track,clip);
        auto& payload=entry.midi[key];
        if(!adjacent.empty()){
            const auto& prev=adjacent.back().midi;
            if(auto it=prev.find(key);it!=prev.end()&&(!notes||*notes==it->second->notes)&&cc==it->second->cc)
                payload=it->second;
        }
        if(!payload){
            payload=std::make_shared<EditState::MidiData>();
            if(notes)payload->notes=*notes;
            payload->cc=cc;
            for(auto& n:payload->notes)bytes+=n.expression.size()*sizeof(Expression22);
            payload->bytes=bytes;
        }
        detached.push_back(std::make_unique<Detached>());
        auto& stash=*detached.back();
        stash.notes=notes;stash.cc=&cc;
        if(notes)stash.noteValues.swap(*notes);
        stash.ccValues.swap(cc);
    };
    for(int i=0;i<(int)project.tracks.size();++i){
        auto& clips=project.tracks[(size_t)i].clips;
        for(int j=0;j<(int)clips.size();++j)take(i,j,&clips[j].notes,clips[j].controls);
    }
    for(int i=0;i<(int)project.controlTracks.size();++i)take(-1,i,nullptr,project.controlTracks[i].controls);
    for(const auto& [proc,w]:watches25)
        if(w.pending&&w.change27)entry.unresolved27.push_back(w.change27);
    entry.data=project;
    entry.bytes=editBytes(entry.data)+entry.midi.size()*96;
    return entry;
}
void Studio::EditState::materialize(){
    for(auto& [key,payload]:midi){
        auto [i,j]=key;
        auto take=[&](auto& dest,auto& source){
            if(payload.use_count()==1)dest=std::move(source);else dest=source;
        };
        if(i<0)take(data.controlTracks[j].controls,payload->cc);
        else{
            auto& clip=data.tracks[i].clips[j];
            take(clip.notes,payload->notes);take(clip.controls,payload->cc);
        }
    }
    midi.clear();
}
void Studio::trimHistory(std::vector<EditState>& list){
    size_t bytes=0, keep=0;
    std::set<const EditState::MidiData*> seen;
    for(auto i=list.rbegin();i!=list.rend()&&keep<64;++i){
        bytes+=i->bytes;
        for(const auto& [key,data]:i->midi)
            if(seen.insert(data.get()).second)bytes+=data->bytes;
        if(keep&&bytes>256ull*1024*1024)break;
        ++keep;
    }
    if(keep<list.size())list.erase(list.begin(),list.end()-keep);
}
void Studio::recordUndo(){
    ++editGeneration;
    future.clear();
    history.push_back(currentEdit(history));
    trimHistory(history);
}
void Studio::checkpoint(){
    pollEdits25();
    // Finish only edited controls before an unrelated edit. A ticket sends
    // remote state requests without waiting for a reply on the message thread.
    for(auto& [proc,w]:watches25)if(w.pending)w.lastEdit=0;
    if(!watches25.empty())pollEdits25(true);
    recordUndo();
}
// Everything an edit changes in the project itself. The engine follows separately.
void Studio::modelChanged28(){
    ++editGeneration;
    if(!project.controlTracks.empty()||std::any_of(project.tracks.begin(),project.tracks.end(),[](const Track& t){return t.outputSourceId.isNotEmpty();}))
        project.validateSidechains();
    patterns::synchronise(project,selectedTrack,selectedClip);
    syncPatternMode();
    for(auto& t:project.tracks)if(t.frozenFile.isNotEmpty()&&t.freezeStamp!=freezeSignature(project,t)){t.frozenFile={};t.freezeStamp={};}
    dirty=true;
}
void Studio::settleTempo28(){
    if(!tempoDue28)return;
    tempoDue28=0;
    const auto error=audio.setProject(project);
    if(error.isNotEmpty())showStatus(error);
}
void Studio::tempoChanged28(){
    const bool stretched=std::any_of(project.tracks.begin(),project.tracks.end(),[](const Track& t){
        return std::any_of(t.audioClips.begin(),t.audioClips.end(),[](const AudioClip& c){return !c.muted&&c.stretchBeats>0;});
    });
    if(!stretched){changed();return;}
    modelChanged28();
    tempoDue28=jmax((uint32)1,Time::getMillisecondCounter()+250);
    arrangement.repaint();piano.repaint();
}
// Only call after creating a default piano. Explicit GM tracks and loaded
// projects must never show a fallback warning.
static String newPianoStatus(const Project& project,int index,const String& normal={}){
    if(isPositiveAndBelow(index,(int)project.tracks.size())&&project.tracks[(size_t)index].instrument=="gm")
        return String::fromUTF8("Monginst 로드 실패 · GM 피아노 사용 중 · 악기 → Monginst에서 재시도");
    return normal;
}
void Studio::changed(bool refresh,int newPiano){
    tempoDue28=0;
    modelChanged28();
    const auto error=newPiano>=0?audio.loadNewPiano(project,newPiano,false):audio.setProject(project);
    if(refresh)refreshInspector();
    if(error.isNotEmpty())showStatus(error);
    else if(newPiano>=0){
        const auto message=newPianoStatus(project,newPiano);
        if(message.isNotEmpty())showStatus(message);
    }
    arrangement.repaint();piano.repaint();
}
void Studio::refreshInspector(){
    syncPatternMode();
    arrangement.resized();
    updating=true;
    const auto at=audio.position();const auto bar=project.meterAt(at);
    tempo.setValue(project.tempoAt(at),dontSendNotification);
    meter.setSelectedId(bar.numerator*100+bar.denominator,dontSendNotification);
    clickButton.setToggleState(project.metronome,dontSendNotification);
    loop.setToggleState(project.loop,dontSendNotification);
    const bool hasTrack=track()!=nullptr;
    trackLabel.setText(hasTrack?String(selectedTrack+1).paddedLeft('0',2)+String::fromUTF8("   트랙 설정"):tr("SELECTED TRACK"),dontSendNotification);
    trackLabel.setColour(Label::textColourId,hasTrack?studio_ui::displayTrackColour(track()->colour):muted);
    for(Component*c:std::initializer_list<Component*>{&deleteTrackButton,&trackName,&instrument,&gain,&pan,&space,&mute,&solo,&pluginButton})c->setEnabled(hasTrack);
    layerButton.setEnabled(hasTrack&&track()->instrument!="audio");
    layerButton.setButtonText(hasTrack&&!track()->layers.empty()?"Layer  "+String(1+(int)track()->layers.size()):String("Layer"));
    add.setEnabled(project.tracks.size()<limits21::tracks);
    if(auto* t=track()){
        for(auto* slider:{&gain,&pan,&space}){
            const auto tint=studio_ui::displayTrackColour(t->colour);
            slider->setColour(Slider::thumbColourId,tint);
            slider->setColour(Slider::trackColourId,tint);
        }
        if(!trackName.hasKeyboardFocus(false)||trackName.getProperties()["trackID"].toString()!=t->id){
            trackName.getProperties().set("trackID",t->id);
            trackName.setText(displayText(t->name),false);
        }
        gain.setValue(Decibels::gainToDecibels(t->gain,-72.f),dontSendNotification);pan.setValue(t->pan,dontSendNotification);space.setValue(t->space,dontSendNotification);
        mute.setToggleState(t->mute,dontSendNotification);solo.setToggleState(t->solo,dontSendNotification);
        instrument.setSelectedId(instrumentIds.indexOf(t->instrument)+1,dontSendNotification);
        String pluginName=tr("External VST3...");
        if(t->instrument=="vst3")if(auto xml=parseXML(t->pluginXml)){
            PluginDescription d;
            if(d.loadFromXml(*xml)){
                if(setup::bundledMonginst(d))instrument.setSelectedId(102,dontSendNotification);
                else if(setup::bundledVial(d))instrument.setSelectedId(101,dontSendNotification);
                else pluginName=d.name;
            }
        }
        instrument.changeItemText(instrumentIds.indexOf("vst3")+1,pluginName);
        const bool sampled=isSampleLibrary(t->instrument);
        instrument.setTooltip(sampled ? sampleLibraryName(t->instrument) : String());
        editSound.setButtonText(sampled ? String::fromUTF8("음색 편집 · F4") : tr("Edit instrument"));
        editSound.setTooltip(sampled ? samplePatchName(t->instrument,t->samplePatch) : tr("Open the SANA or external instrument editor"));
        if(t->instrument=="gm"){
            editSound.setButtonText(String::fromUTF8("음색 선택 · F4"));
            editSound.setTooltip(t->midiChannel==10?"GM Drum Kit":MidiMessage::getGMInstrumentName(t->gmProgram));
        }
        if(t->instrument=="drumsampler"){
            editSound.setButtonText(String::fromUTF8("패드 편집 · F4"));
            editSound.setTooltip(String::fromUTF8("Drum Sampler 열기 · 샘플과 패드 설정"));
        }
        editSound.setEnabled(t->instrument=="gm"||((sampled||t->instrument=="drumsampler") && t->frozenFile.isEmpty())||t->instrument=="sana"||t->instrument=="vst3"||t->instrument=="fami");
    }
    else {trackName.getProperties().remove("trackID");trackName.setText("",false);instrument.setSelectedId(0,dontSendNotification);instrument.setTooltip({});editSound.setButtonText(tr("Edit instrument"));editSound.setTooltip({});editSound.setEnabled(false);mute.setToggleState(false,dontSendNotification);solo.setToggleState(false,dontSendNotification);}
    const int voices=audio.voiceDemand(selectedTrack);
    const bool silent=instrumentMissing12(selectedTrack);
    instrumentLabel.setColour(Label::textColourId,silent?studio_ui::warning:muted);
    if(silent)instrumentLabel.setText(String::fromUTF8("악기 없음 · 무음"),dontSendNotification);
    else instrumentLabel.setText(voices>6&&track()&&track()->instrument=="fami"?String::fromUTF8("악기 · 동시음 ")+String(voices)+String::fromUTF8(" / 최대 6"):tr("INSTRUMENT"),dontSendNotification);
    if(auto* c=clip()){if(!partLength.hasKeyboardFocus(false)||partLength.getProperties()["partID"].toString()!=track()->id+"_"+String(selectedClip))partLength.setText(String(project.barPosition(c->start+c->length)-project.barPosition(c->start),6).trimCharactersAtEnd("0").trimCharactersAtEnd("."),false);partLength.getProperties().set("partID",track()->id+"_"+String(selectedClip));editorLabel.setText(tr("KEY EDITOR  /  ")+displayText(c->name),dontSendNotification);}
    else {partLength.clear();partLength.getProperties().remove("partID");editorLabel.setText(tr("KEY EDITOR  /  No part selected"),dontSendNotification);}
    partLength.setEnabled(clip()!=nullptr);duplicatePart.setEnabled(clip()!=nullptr||audioClip()!=nullptr);editPartButton.setEnabled(clip()!=nullptr||audioClip()!=nullptr);updating=false;
}
void Studio::closeEditors(){
    pollEdits25();
    fxViews23.clear();instrumentViews.clear();sampleViews23.clear();
    // Let closed editors finish any pending state request on the next tick.
    if(!watches25.empty())pollEdits25(true);
}
void Studio::pruneInstrumentViews(){
    std::erase_if(fxViews23,[this](const auto& pair){return !audio.containsEffect23(pair.first);});
    std::erase_if(sampleViews23,[this](const auto& item){
        const auto it=std::find_if(project.tracks.begin(),project.tracks.end(),[&](auto& t){return t.id==item.first;});
        if(it==project.tracks.end())return true;
        // The Monginst window opens before the track changes, and survives undo.
        if(item.second.kind=="monginst")return it->instrument=="audio"||(isMonginst(*it)&&it->frozenFile.isNotEmpty());
        return it->instrument!=item.second.kind||it->frozenFile.isNotEmpty();
    });
    if(instrumentViews.empty())return;
    std::erase_if(instrumentViews,[this](const auto& item){
        const auto at=std::find_if(project.tracks.begin(),project.tracks.end(),[&](auto& t){return t.id==item.first;});
        return at==project.tracks.end()||audio.processor((int)(at-project.tracks.begin()))!=item.second.processor.get();
    });
}
// With keepEditor, reporting what could not be opened is left to the caller.
String Studio::applyProject(Project p,bool restore,bool keepEditor,int newPiano){
    if(manualSave25&&manualSave25->writing.valid()){
        showStatus(String::fromUTF8("파일 저장 중 · 완료 후 다시 열어 주세요"));
        return {};
    }
    deferred27.reset();recoveryDraft.reset();
    finishAutomation(true);
    const auto selectedNotes=piano.isMulti()?std::set<int>{}:piano.selection;const int audioIndex=selectedAudio;
    ++editGeneration;
    if(manualSave25){
        manualSave25.reset();save.setEnabled(true);
        showStatus(String::fromUTF8("프로젝트 전환으로 저장 준비 취소됨"));
    }
    // The old document has already been saved or explicitly discarded.
    if(!keepEditor){
        missingPlugins.reset();
        watches25.clear();logged25.clear();
        piano.forgetPartViews();
        closeProjectSearch();
        arrangement.clearClipboard();
        if(automationLane){automationLane.reset();automationButton.setToggleState(false,dontSendNotification);resized();}
        rackWindow.reset();browserWindow.reset();mixerWindow.reset();settingsWindow.clearExcept(String::fromUTF8("추천 설정"));
        arrangement.offset=0;arrangement.firstTrack=0;selectedTrack=0;selectedClip=0;patternMode=false;
    }
    if(!keepEditor){closeEditors();editorWindow.reset();arrangement.clearSelection();}
    else{
        // Put the live plug-ins on the same page as the project before comparing it.
        audio.adoptStates(project);arrangement.keepSelection(p);
    }
    project=std::move(p);
    selectedTrack=project.tracks.empty()?-1:jlimit(0,(int)project.tracks.size()-1,selectedTrack);
    arrangement.resized(); // The rows index the tracks. Loading below may let a paint through.
    selectedAudio=keepEditor&&track()&&audioIndex>=0&&audioIndex<(int)track()->audioClips.size()?audioIndex:(track()&&track()->clips.empty()&&!track()->audioClips.empty()?0:-1);
    selectedClip=selectedAudio<0&&track()&&!track()->clips.empty()?jlimit(0,(int)track()->clips.size()-1,selectedClip):-1;
    // Undo leaves the transport and every window alone. Only editors whose plug-in,
    // track or part no longer exists are closed.
    if(!keepEditor)audio.setPlaying(false);
    const ScopedValueSetter<bool> inPlace(audio.restoreInPlace,keepEditor);
    tempoDue28=0;
    const auto e=newPiano>=0?audio.loadNewPiano(project,newPiano,restore):audio.setProject(project,restore);
    if(keepEditor){settleWatches();pruneInstrumentViews();}else audio.seek(0);
    audio.selectMidiTrack(selectedTrack);
    if(e.isNotEmpty()&&!keepEditor)reportProjectErrors(e);
    piano.resetView();refreshInspector();repaint();
    if(keepEditor)followEditor();
    if(keepEditor&&editorWindow)if(auto*c=clip()){for(int i:selectedNotes)if(i>=0&&i<(int)c->notes.size())piano.selection.insert(i);piano.repaint();}
    return e;
}
void Studio::duplicateClip(){arrangement.clearSelection();arrangement.duplicateParts();}
void Studio::deleteClip(){arrangement.clearSelection();if(audioClip()){checkpoint();track()->audioClips.erase(track()->audioClips.begin()+selectedAudio);selectedAudio=-1;changed(true);followEditor();return;}if(clip()){checkpoint();track()->clips.erase(track()->clips.begin()+selectedClip);patterns::validateLinks(*track());selectedClip=track()->clips.empty()?-1:0;piano.clearSelection();changed(true);}}
void Studio::addTrack(){
    if(project.tracks.size()>=limits21::tracks)return;
    if(audio.isRecording()){showStatus(String::fromUTF8("녹음을 마친 뒤 트랙을 추가할 수 있습니다."));return;}
    arrangement.clearSelection();
    checkpoint();
    Track t;chooseDefaultPiano(t);
    t.name=tr("Track ")+String(project.tracks.size()+1);
    t.colour=studio_ui::trackColour((int)project.tracks.size());
    Clip c;
    const auto* source=clip();
    c.start=jlimit(0.,65532.,source?source->start:project.barStart(audio.position()));
    c.length=jmin(65536.-c.start,source?source->length:project.barLength(c.start)*2);
    c.name=t.name+" 01";
    t.clips.push_back(c);
    project.tracks.push_back(t);
    select((int)project.tracks.size()-1,0);
    changed(true,(int)project.tracks.size()-1);
}
void Studio::deleteTrack(){if(audio.midiRecording())toggleMidiTake();
    if(!track())return;
    if(busy()||audio.isRecording())return;
    withStates27(selectedTrack,String::fromUTF8("트랙 삭제"),[this]{deleteReady27();});
}
void Studio::deleteReady27(){
    if(!track())return;
    const auto name=track()->name;
    checkpoint();closeTrackEditor23(track()->id);arrangement.clearSelection();
    int lostRoutes=0;
    for(auto& route:project.controlTracks)if(route.targetId==track()->id){route.targetId={};++lostRoutes;}
    project.tracks.erase(project.tracks.begin()+selectedTrack);
    folders21::prune(project);
    const int disconnected=project.validateSidechains();
    if(std::none_of(project.tracks.begin(),project.tracks.end(),[](const Track& t){return t.reference;}))
        project.listenReference=false;
    arrangement.resized();
    const auto& visible=arrangement.rows;
    auto neighbour=std::lower_bound(visible.begin(),visible.end(),selectedTrack);
    selectedTrack=visible.empty()?-1:neighbour==visible.end()?visible.back():*neighbour;
    selectedClip=track()&&!track()->clips.empty()?0:-1;
    selectedAudio=selectedClip<0&&track()&&!track()->audioClips.empty()?0:-1;
    piano.clearSelection();changed(true);pruneInstrumentViews();followEditor();
    audio.selectMidiTrack(selectedTrack);
    String message=String::fromUTF8("트랙 삭제됨 · ")+name;
    if(lostRoutes)message+=String::fromUTF8(" · MIDI 컨트롤 연결 해제 ")+String(lostRoutes)+String::fromUTF8("개");
    if(disconnected)message+=String::fromUTF8(" · Sidechain 연결 해제 ")+String(disconnected)+String::fromUTF8("개");
    showStatus(message);
}
void Studio::showStatus(const String& s){status=displayText(s);statusLabel.setText(status,dontSendNotification);}
void Studio::showError(const String& s){showStatus(s);errors28.add(s);}
void Studio::toggleTrackMute(){if(auto*t=track()){checkpoint();t->mute=!t->mute;mixerChanged();arrangement.repaint();}}
void Studio::toggleTrackSolo(){if(auto*t=track()){checkpoint();t->solo=!t->solo;mixerChanged();arrangement.repaint();}}
void Studio::clearTrackFlags(bool isSolo){
    bool any=false;
    drumOut::each(project.tracks,[&](const Track& t){any|=isSolo?t.solo:t.mute;});
    auto& buses=isSolo?project.busSolo:project.busMute;
    if(!any && std::none_of(buses.begin(),buses.end(),[](bool flag){return flag;}))return;
    checkpoint();
    drumOut::each(project.tracks,[isSolo](Track& t){(isSolo?t.solo:t.mute)=false;});
    buses.fill(false);
    mixerChanged();arrangement.repaint();
}
void Studio::togglePlayback(){settleTempo28();if(audio.isPlaying())finishAutomation();if(audio.midiRecording()){toggleMidiTake();return;}if(audio.isRecording()){finishRecording();audio.setPlaying(false);}else audio.setPlaying(!audio.isPlaying());}
void Studio::confirmDiscard(std::function<void()> next){finishAutomation();if(audio.midiRecording())toggleMidiTake();
    if(audio.isRecording())finishRecording();
    // A take that could not be placed must be read about before the project goes away.
    errors28.after([safe=Component::SafePointer<Studio>(this),next=std::move(next)]{if(safe)safe->discardReady28(next);});
}
void Studio::discardReady28(std::function<void()> next){
    // The macOS menu bar works while the box is up, so a recording or a render may have begun.
    if(exporting){showStatus(String::fromUTF8("파일 처리 중 · 완료 후 다시 시도하세요"));return;}
    if(audio.isRecording()||audio.midiRecording()){confirmDiscard(std::move(next));return;}
    if(manualSave25){showStatus(String::fromUTF8("저장 중 · 완료 후 다시 시도해 주세요"));return;}
    if(deferred27)cancel27();
    pollEdits25();
    if(!dirty){next();return;}
    AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon).withTitle(tr("Unsaved project")).withMessage(tr("Save your changes before continuing?")).withButton(tr("Save")).withButton(tr("Discard")).withButton(tr("Cancel")),[safe=Component::SafePointer<Studio>(this),next,rev=revision()](int r){
        if(!safe||r==0)return;
        // Started from the macOS menu bar while this box was up. Place the take, then ask again.
        if(safe->audio.isRecording()||safe->audio.midiRecording()){safe->confirmDiscard(next);return;}
        safe->pollEdits25();
        if(safe->busy()||safe->revision()!=rev){
            safe->showStatus(String::fromUTF8("편집 내용이 바뀌어 취소됨 · 다시 시도하세요"));return;
        }
        if(r==1){
            if(safe->currentFile!=File())safe->saveTo(safe->currentFile,next);
            else safe->chooseSave27(next);
        }else if(r==2)next();
    });
}
void Studio::requestClose(std::function<void()> next){if(exporting){showStatus(String::fromUTF8("내보내기를 마친 뒤 종료할 수 있습니다."));return;}if(audio.midiRecording())toggleMidiTake();if(audio.isRecording())finishRecording();confirmDiscard(std::move(next));}
void Studio::newProject(bool fromTemplate){
    confirmDiscard([safe=Component::SafePointer<Studio>(this),fromTemplate]{
        if(!safe)return;
        const auto error=fromTemplate?safe->applyProject(starterProject(),true,false,0):safe->applyProject(blankProject());
        safe->history.clear();safe->future.clear();safe->currentFile=File();safe->dirty=false;
        if(error.isEmpty())safe->showStatus(fromTemplate?newPianoStatus(safe->project,0,String::fromUTF8("기본 트랙 준비됨")):tr("New project ready"));
    });
}
void Studio::openProject(){confirmDiscard([safe=Component::SafePointer<Studio>(this)]{if(!safe)return;safe->chooser=std::make_unique<FileChooser>(tr("Open project or MIDI"),File::getSpecialLocation(File::userDocumentsDirectory),"*.hwaddoru;*.mid;*.midi");safe->chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,[safe,rev=safe->revision()](const FileChooser& fc){
    if(!safe||fc.getResult()==File())return;
    safe->pollEdits25();
    if(safe->busy()||safe->revision()!=rev){
        safe->showStatus(String::fromUTF8("편집 내용이 바뀌어 열기 취소됨 · 다시 시도하세요"));return;
    }
    safe->loadFile(fc.getResult());
});});}
void Studio::loadFile(const File& file){
    if(audio.isRecording()||audio.midiRecording()){showStatus(String::fromUTF8("녹음을 마친 뒤 다시 열어 주세요"));return;}
    if(manualSave25){showStatus(String::fromUTF8("저장 중 · 완료 후 다시 열어 주세요"));return;}
    if(deferred27)cancel27();
    Project p;MidiImportInfo details;const bool midi=file.hasFileExtension("mid;midi");
    auto r=midi?hw::importMidi(file,p,&details):readProject(file,p);
    if(r.failed()){showError(r.getErrorMessage());return;}
    applyProject(std::move(p));history.clear();future.clear();currentFile=midi?File():file;dirty=midi;if(!midi)rememberProject(file);
    showStatus(midi?juce::String::fromUTF8("MIDI 불러옴 · ")+file.getFileName():tr("Opened ")+file.getFileName());
    if(!project.controlTracks.empty()&&project.tracks.empty())openControlPanel();
    if(midi&&!project.controlTracks.empty())details.notices.add(String::fromUTF8("도구 → Automation · MIDI 녹음 → MIDI 컨트롤 트랙에서 연결을 확인하세요."));
    if(midi&&!details.notices.isEmpty())notice(MessageBoxIconType::InfoIcon,juce::String::fromUTF8("MIDI 불러오기 안내"),details.notices.joinIntoString("\n"));
}
void Studio::finishSave25(const File& f,Project& saved,std::function<void()> after){
    // Validate before changing any live paths. Keep edit selections, plug-in
    // instances and the in-memory precision of the current session intact.
    bool matches=project.tracks.size()==saved.tracks.size();
    for(size_t i=0;matches&&i<project.tracks.size();++i)
        matches=project.tracks[i].id==saved.tracks[i].id
             && project.tracks[i].audioClips.size()==saved.tracks[i].audioClips.size();
    if(!matches){showError(String::fromUTF8("저장한 트랙 정보를 확인할 수 없습니다."));return;}
    bool relocated=false;
    auto relocate=[&](String& path,const String& next){
        if(path==next)return;
        relocated=true;audio.aliasAsset(path,next);
        path=next;
    };
    for(size_t i=0;i<project.tracks.size();++i){
        auto& t=project.tracks[i];
        const auto& copy=saved.tracks[i];
        for(size_t j=0;j<t.audioClips.size();++j)relocate(t.audioClips[j].file,copy.audioClips[j].file);
        if(t.instrument=="drumsampler")for(auto& [pitch,pad]:t.drumPads){
            const auto it=copy.drumPads.find(pitch);
            if(it!=copy.drumPads.end()&&it->second.count()==pad.count())for(int k=0;k<pad.count();++k)
                if(const auto& moved=it->second.sample(k).file;moved!=pad.sample(k).file){pad.sample(k).file=moved;relocated=true;}
        }
        relocate(t.frozenFile,copy.frozenFile);
        if(t.instrument=="gm"&&t.pluginXml!=copy.pluginXml){relocated=true;t.pluginXml=copy.pluginXml;}
        if(t.frozenFile.isNotEmpty())t.freezeStamp=freezeSignature(project,t);
    }
    const auto mediaError=relocated?audio.setProject(project):String();
    currentFile=f;
    rememberProject(f);
    dirty=false;
    showStatus(tr("Saved / ")+f.getFileName());
    if(mediaMissing())showStatus(String::fromUTF8("저장됨 · 찾지 못한 미디어 있음 · 프로젝트 메뉴 → 누락된 미디어 다시 연결"));
    else if(mediaError.isNotEmpty()&&!audio.safePlugins){showError(String::fromUTF8("프로젝트 저장됨 · 미디어 확인 필요\n")+mediaError);return;}
    if(after)after();
}
void Studio::saveProject(bool saveAs){
    if(busy()){showStatus(String::fromUTF8("파일 처리 중 · 잠시 후 다시 저장하세요"));return;}
    finishAutomation();if(audio.isRecording())finishRecording();
    if(!saveAs&&currentFile!=File()){saveTo(currentFile);return;}
    errors28.after([safe=Component::SafePointer<Studio>(this),saveAs]{
        if(!safe||safe->busy())return;
        if(safe->audio.isRecording())safe->saveProject(saveAs);else safe->chooseSave27({});
    });
}
void Studio::chooseSave27(std::function<void()> after){
    pollEdits25();
    auto path=currentFile;
    if(path==File())path=File::getSpecialLocation(File::userDocumentsDirectory)
        .getChildFile("./"+legalTitle(project.title)+".hwaddoru");
    chooser=std::make_unique<FileChooser>(tr("Save Hwaddoru project"),path,"*.hwaddoru");
    chooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,
        [safe=Component::SafePointer<Studio>(this),after,rev=revision()](const FileChooser& fc){
            auto selected=fc.getResult();
            if(!safe||selected==File())return;
            auto dest=selected.withFileExtension("hwaddoru");
            auto commit=[safe,after,rev,dest](int r){
                if(!safe||r!=1)return;
                safe->pollEdits25();
                if(safe->busy()||safe->revision()!=rev||safe->audio.isRecording()||safe->audio.midiRecording()){
                    safe->showStatus(String::fromUTF8("편집 내용이 바뀌어 저장 취소됨 · 다시 저장하세요"));return;
                }
                // A project that was never named takes the name of its file, in every undo step.
                const auto untitled=tr("Untitled orbit"),name=dest.getFileNameWithoutExtension();
                if(safe->project.title==untitled){
                    safe->project.title=name;
                    for(auto* list:{&safe->history,&safe->future})for(auto& e:*list)if(e.data.title==untitled)e.data.title=name;
                }
                safe->saveTo(dest,after);
            };
            if(selected==dest||!dest.exists()){commit(1);return;}
            AlertWindow::showAsync(MessageBoxOptions().withTitle(String::fromUTF8("파일 덮어쓰기"))
                .withMessage(dest.getFullPathName()+String::fromUTF8("\n이 파일을 교체할까요?"))
                .withButton(String::fromUTF8("교체")).withButton(String::fromUTF8("취소")),commit);
        });
}
void Studio::loadPlugin(){
    const String id=track()?track()->id:String();if(id.isEmpty())return;
    #if JUCE_WINDOWS
    const auto pluginFolder=File::getSpecialLocation(File::globalApplicationsDirectory).getChildFile("Common Files/VST3");
    #else
    const File pluginFolder("/Library/Audio/Plug-Ins/VST3");
    #endif
    chooser=std::make_unique<FileChooser>(tr("Choose a VST3 instrument"),pluginFolder,"*.vst3",true,false,this);
    chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::canSelectDirectories,[safe=Component::SafePointer<Studio>(this),id](const FileChooser& fc){
        if(!safe)return;safe->refreshInspector();const auto file=fc.getResult();if(file==File())return;
        if(safe->audio.safePlugins){safe->showStatus(String::fromUTF8("보호 모드에서 외부 악기 로드를 중지했습니다."));return;}
        safe->probeTrack=id;safe->probeRevision=safe->revision();safe->probedInstrument.reset();
        safe->fileProbe.start(diagnostics::Task::inspect,file);
        safe->showStatus(String::fromUTF8("VST3 확인 중 · ")+file.getFileName());
    });
}
void Studio::finishPluginProbe(){
    if(probeTrack.isEmpty()||!fileProbe.poll())return;
    auto id=probeTrack;
    probeTrack.clear();
    if(!track()||track()->id!=id||probeRevision!=revision()||busy()||audio.isRecording()||audio.midiRecording()||audio.safePlugins){
        showStatus(String::fromUTF8("대상 트랙이나 작업 상태가 바뀌어 악기 로드 취소"));return;
    }
    auto& result=fileProbe.result;
    if(!result.completed()){showError(result.detail);return;}
    if(probedInstrument){
        const auto desc=*probedInstrument;
        probedInstrument.reset();
        loadChosenPlugin(desc);
        return;
    }
    auto desc=std::find_if(result.types.begin(),result.types.end(),[](const auto& d){return d.isInstrument;});
    if(desc==result.types.end()){showError(String::fromUTF8("선택한 파일에 VST3 악기가 없습니다."));return;}
    if(result.types.size()==1){
        probedInstrument=*desc;probeTrack=id;
        fileProbe.start(diagnostics::Task::process,File(probedInstrument->fileOrIdentifier));
        showStatus(String::fromUTF8("악기 응답과 설정 복원 확인 중 · ")+probedInstrument->name);
        return;
    }
    loadChosenPlugin(*desc);
}
// The engine only opens registered files or those in a plug-in folder, so a file the
// user picked elsewhere has to be registered before it loads.
void Studio::loadChosenPlugin(const PluginDescription& chosen){
    const auto desc=chosen;
    const bool added=audio.plugins.addType(desc);
    if(!setInstrumentPlugin(desc)){
        if(added)audio.plugins.removeType(desc);
        return;
    }
    // A saved project needs this entry even if the app never closes normally.
    if(auto list=audio.plugins.createXml())list->writeTo(studioData("plugins.xml"));
}
bool Studio::setInstrumentPlugin(const PluginDescription& desc,const String& trackId,int sound){
    if(!track()||busy())return false;
    int index=selectedTrack;
    if(trackId.isNotEmpty()){
        const auto it=std::find_if(project.tracks.begin(),project.tracks.end(),[&](const Track& t){return t.id==trackId;});
        if(it==project.tracks.end())return false;
        index=(int)(it-project.tracks.begin());
    }
    if(audio.blockedPlugin(desc.createXml()->toString())){refreshInspector();showStatus(String::fromUTF8("보호 모드 · 외부 VST3 중지"));return false;}
    audio.captureStates(project,index);
    auto candidate=project;
    auto& t=candidate.tracks[(size_t)index];
    t.grid={};t.drumPads.clear();
    t.instrument="vst3";t.samplePatch.clear();t.sampleSwitch=-1;t.frozenFile.clear();t.freezeStamp.clear();
    // Another sound of Monginst keeps the knobs of both.
    const bool sameLibrary=setup::bundledMonginst(desc)&&sound>=0&&isMonginst(project.tracks[(size_t)index]);
    t.pluginState=setup::bundledMonginst(desc)&&sound>=0?withMonginstSound(sameLibrary?t.pluginState:String(),sound):String();
    t.pluginXml=desc.createXml()->toString();
    candidate.validateSidechains();
    instrumentViews.erase(t.id);
    if(auto found=sampleViews23.find(t.id);found!=sampleViews23.end()&&!(found->second.kind=="monginst"&&setup::bundledMonginst(desc)))
        sampleViews23.erase(found);
    const auto error=sameLibrary?audio.switchSound(project,candidate):audio.setProject(candidate,true);
    if(!audio.processor(index)){
        audio.setProject(project,true);refreshInspector();
        showError(error.isEmpty()?tr("Could not load this instrument."):error);return false;
    }
    recordUndo();project=std::move(candidate);dirty=true;
    refreshInspector();arrangement.repaint();piano.repaint();showStatus(tr("Loaded ")+(sound>=0?soundLabel(project.tracks[(size_t)index]):desc.name)+tr(" / existing notes preserved"));
    return true;
}
bool Studio::setSamplePatch(const String& trackId, const String& library, const String& patch) {
    const auto it=std::find_if(project.tracks.begin(),project.tracks.end(),[&](const Track& t){ return t.id==trackId; });
    if (it==project.tracks.end() || !isSampleLibrary(library) || patch.isEmpty() || exporting) return false;
    const int index=static_cast<int>(it-project.tracks.begin());
    if (it->instrument==library && it->samplePatch==patch && audio.processor(index)) return true;
    // Capture the old processor before replacing it. Failed loads must preserve undo and redo.
    if(!watches25.empty())audio.captureStates(project,index);
    auto candidate=project;
    auto assign=[&](Track& target){
        target.grid={};target.drumPads.clear();
        target.instrument=library;
        target.samplePatch=patch;
        target.sampleSwitch=-1;
        target.pluginXml.clear();
        target.pluginState.clear();
        target.frozenFile.clear();
        target.freezeStamp.clear();
    };
    assign(candidate.tracks[(size_t)index]);
    const auto error=audio.setProject(candidate);
    if (!audio.processor(index)) {
        audio.setProject(project,true);
        refreshInspector();
        showError(error.isNotEmpty() ? error : tr("Could not load this instrument."));
        return false;
    }
    recordUndo();
    assign(*it);
    instrumentViews.erase(trackId);
    if(auto found=sampleViews23.find(trackId);found!=sampleViews23.end()&&found->second.kind!=library)sampleViews23.erase(found);
    project.validateSidechains();
    dirty=true;
    refreshInspector();
    arrangement.repaint();
    showStatus(tr("Loaded ")+samplePatchName(it->instrument,it->samplePatch));
    return true;
}
// How many external plug-in windows are open. A new one opens a little further down and right.
int Studio::externalViews()const{
    int count=0;
    for(auto& [id,view]:instrumentViews)count+=isolate22::editorOpen(view.processor.get());
    for(auto& [fx,window]:fxViews23)count+=isolate22::editorOpen(fx);
    return count;
}
// The sound window of a track. A window left from another library is replaced.
void Studio::showSampleView(const Track& t,const String& kind,const String& title){
    const auto id=t.id;
    pruneInstrumentViews();
    if(auto found=sampleViews23.find(id);found!=sampleViews23.end()){
        if(found->second.kind==kind){
            auto& old=*found->second.window;
            old.setMinimised(false);old.setVisible(true);old.toFront(true);return;
        }
        sampleViews23.erase(found);
    }
    const bool kit=kind=="drumsampler";
    auto window=std::make_unique<ToolWindow>(title+String::fromUTF8(" · ")+t.name,
        kit?makeDrumSamplerEditor(*this,id):makeSampleEditor(*this,kind),true);
    window->setLookAndFeel(&theme);
    const bool small=kind=="salamander"||kind=="monginst";
    if(kit)window->setResizeLimits(780,530,2200,1400);
    else window->setResizeLimits(680,370,small?1060:1800,small?465:1100);
    window->attach(workspace,(small||kit)?kind:String("sampleEditor"));
    window->onClose=[safe=Component::SafePointer<Studio>(this),id,target=Component::SafePointer<ToolWindow>(window.get())]{
        if(!safe||!target||target->isVisible())return;
        auto found=safe->sampleViews23.find(id);
        if(found!=safe->sampleViews23.end()&&found->second.window.get()==target.getComponent())safe->sampleViews23.erase(found);
    };
    connectEditorShortcuts(*window);window->setVisible(true);
    sampleViews23.emplace(id,SampleView23{kind,std::move(window)});
}
void Studio::openMonginst(){
    auto* t=track();
    if(!t||t->instrument=="audio"){showStatus(String::fromUTF8("악기를 넣을 MIDI 트랙을 선택하세요."));return;}
    if(isMonginst(*t)&&t->frozenFile.isNotEmpty()){showStatus(String::fromUTF8("악기를 편집하려면 먼저 Freeze를 해제하세요."));return;}
    showSampleView(*t,"monginst",String::fromUTF8("Monginst 음색"));
}
void Studio::openInstrument(){
    if(!track()||track()->instrument=="audio"){showStatus(String::fromUTF8("악기가 있는 MIDI 트랙을 선택하세요."));return;}
    if(track()->frozenFile.isNotEmpty()){showStatus(String::fromUTF8("악기를 편집하려면 먼저 Freeze를 해제하세요."));return;}
    if(track()->instrument=="drumsampler"){openDrumSampler();return;}
    if(track()->instrument=="gm"){openBrowser();return;}
    if (auto* t=track(); t && isSampleLibrary(t->instrument)) {
        if (samplePatches(t->instrument).isEmpty()) {
            showStatus(sampleLibraryName(t->instrument)+String::fromUTF8(" · 창 → 소리 라이브러리…에서 설치하거나 기존 폴더를 연결하세요."));
            return;
        }
        showSampleView(*t,t->instrument,sampleLibraryName(t->instrument));
        return;
    }
    if(!track()||exporting)return;
    pruneInstrumentViews();
    const String id=track()->id;
    if(auto it=instrumentViews.find(id);it!=instrumentViews.end()){
        auto& w=*it->second.window;auto* running=it->second.processor.get();
        if(isolate22::remote23(running)){isolate22::showEditor(running,w.getName(),externalViews());return;}
        w.setMinimised(false);w.setVisible(true);w.toFront(true);return;
    }
    auto processor=audio.retainProcessor22(selectedTrack);
    if(!processor){showError(tr("This instrument is unavailable on this computer."));return;}
    if(isolate22::failed(processor.get())){
        showStatus(String::fromUTF8("플러그인 중지 · 도구 → 중단된 플러그인 다시 시작"));return;
    }
    if(processor->getActiveEditor()){processor->getActiveEditor()->toFront(true);return;}
    if(auto* editor=processor->createEditorAndMakeActive()){
        auto window=std::make_unique<ToolWindow>(processor->getName()+String::fromUTF8(" · ")+track()->name,editor,true);
        if(track()->instrument=="sana"||track()->instrument=="fami"){
            window->attach(workspace,track()->instrument);connectEditorShortcuts(*window,true);
        }
        window->onClose=[safe=Component::SafePointer<Studio>(this),id,target=Component::SafePointer<ToolWindow>(window.get())]{
            if(!safe||!target||target->isVisible())return;
            auto view=safe->instrumentViews.find(id);
            if(view==safe->instrumentViews.end()||view->second.window.get()!=target.getComponent())return;
            if(isolate22::editorOpen(view->second.processor.get()))return; // opened again meanwhile
            safe->pollEdits25(true);
            safe->instrumentViews.erase(id);
        };
        // An external plug-in shows its own window. This one only keeps track of it.
        if(isolate22::remote23(processor.get()))isolate22::showEditor(processor.get(),window->getName(),externalViews());
        else window->setVisible(true);
        watch25(processor);
        instrumentViews.emplace(id,InstrumentView22{std::move(processor),std::move(window)});
    }
}
void Studio::audioSettings(){if(audio.isRecording()){showStatus(String::fromUTF8("녹음을 마친 뒤 장치를 바꿀 수 있습니다."));return;}if(raiseUtility(tr("Audio settings")))return;
    openUtility(tr("Audio settings"),new AudioSettings28(audio.devices,[this]{audio.saveDevice(studioData("audio-v1.xml"));}));
    settingsWindow->setResizeLimits(570,450,1500,1200);}

void Studio::updatePlayhead(double beat){
    if(beat==frameBeat||!std::isfinite(beat))return;
    const auto previous=frameBeat;
    frameBeat=beat;
    arrangement.repaintPlayhead(previous,beat);
    piano.repaintPlayhead(previous,beat);
}
void Studio::timerCallback(){
    pollMidiLearn23();
    audio.watchOutputs12();
    if(setupDue28&&!busy())applySetup28(false);
    if(!exporting){
        if(tempoDue28&&(int32)(Time::getMillisecondCounter()-tempoDue28)>=0)settleTempo28();
        pruneInstrumentViews();
        pollEdits25(true);
        if(deferred27)pump27();
        if(manualSave25){Component::SafePointer<Studio> alive(this);continueSave25();if(!alive)return;}
    }
    if(!exporting){
        std::vector<DocumentWindow*> shown{findParentComponentOfClass<DocumentWindow>(),editorWindow.get(),mixerWindow.get(),browserWindow.get(),rackWindow.get(),helpWindow.get()};
        for(auto& w:settingsWindow)shown.push_back(w.get());
        workspace.refreshDisplays(shown,&sampleViews23);
    }
    finishPluginProbe();
    if(!exporting&&audio.pluginFault.exchange(false)){logFaults25();showStatus(String::fromUTF8("플러그인 중지 · 도구 → 중단된 플러그인 다시 시작"));}
    if(!exporting&&++thumbnailRefresh>=6){
        thumbnailRefresh=0;
        auto pending=audio.thumbnailsPending();
        if(pending||waitingForThumbnails)arrangement.repaint();
        waitingForThumbnails=pending;
        int misses=audio.streamUnderflows.load();
        if(misses!=shownStreamMisses){
            if(!shownStreamMisses||misses-shownStreamMisses>=100){
                showStatus(String::fromUTF8("오디오 읽기 지연 · 디스크와 오디오 버퍼를 확인하세요."));
                shownStreamMisses=misses;
            }
        }
    }
    audio.watchRecording(Time::getMillisecondCounter());
    if(audio.isRecording()&&audio.recordingComplete())finishRecording();
    pollLoopTake11();
    if(audio.midiRecording()&&audio.midiTakeComplete())toggleMidiTake();
    const bool capturing=audio.isRecording();
    for(auto* c:std::initializer_list<Component*>{&tempo,&meter,&audioButton})c->setEnabled(!capturing&&!exporting);
    loop.setEnabled(!patternMode&&!capturing&&!audio.midiRecording()&&!exporting);
    for(int i=0;i<(int)grids.size();++i)if(std::abs(snap-grids[i])<1.e-8 && snapBox.getSelectedId()!=i+1)
        snapBox.setSelectedId(i+1,dontSendNotification);
    if(audio.isPlaying()||play.getToggleState())arrangement.repaint(0,arrangement.rulerHeight,5,arrangement.getHeight()-arrangement.rulerHeight);
    if(play.getToggleState()!=audio.isPlaying()){
        play.setButtonText(audio.isPlaying()?tr("Pause"):tr("Play"));
        play.setTitle(play.getButtonText());
        play.setToggleState(audio.isPlaying(),dontSendNotification);
    }
    const double beat=exporting?returnPosition:audio.position();if(!tempo.isMouseButtonDown()&&!tempo.hasKeyboardFocus(true))tempo.setValue(project.tempoAt(beat),dontSendNotification);auto currentMeter=project.meterAt(beat);meter.setSelectedId(currentMeter.numerator*100+currentMeter.denominator,dontSendNotification);const auto rangeStart=patternMode&&clip()?clip()->start:project.loopStart;
    const auto rangeEnd=patternMode&&clip()?clip()->start+clip()->length:project.loopEnd;
    if(capturing||recordButton.getToggleState()||beat!=lastPlayhead||lastTimeRevision!=revision()||patternMode!=lastPatternMode||selectedClip!=lastClip||selectedTrack!=lastTrack){
        const double barBeat=(beat-project.barStart(beat))*currentMeter.denominator/4;
        const auto location=String(project.barNumber(beat)).paddedLeft('0',3)+"."+String(1+(int)barBeat)+"."+String(1+(int)((barBeat-(int)barBeat)*4));
        if(!capturing)positionLabel.setText(location,dontSendNotification);
        positionLabel.setTooltip(String::fromUTF8("마디 · 박 · 세부 위치\n루프   ")+String(project.barNumber(rangeStart))+" - "+String(project.barNumber(jmax(rangeStart,rangeEnd-.00001)))+String::fromUTF8(" 마디"));
        if(capturing){
            const auto remaining=audio.remainingCount();
            if(remaining>0)positionLabel.setText("IN   "+String(remaining),dontSendNotification);
            else if(audio.recordingPlan().repeated())positionLabel.setText("T "+String(audio.currentTake())+"/"+String(audio.recordingPlan().takes),dontSendNotification);
            else positionLabel.setText(location,dontSendNotification);
        }
        lastTimeRevision=revision();lastPatternMode=patternMode;lastClip=selectedClip;lastTrack=selectedTrack;
    }
    if(!titleLabel.isBeingEdited()){
        auto title=displayText(project.title)+(dirty?"  *":"");
        if(title!=titleLabel.getText()){
            titleLabel.setText(title,dontSendNotification);
            titleLabel.setTooltip(project.title+String::fromUTF8("\n더블클릭으로 프로젝트 이름 변경"));
        }
    }
    recordButton.setButtonText(audio.midiRecording()?"MIDI":capturing?String::fromUTF8("녹음 끝"):String::fromUTF8("녹음"));recordButton.setToggleState(audio.isRecording()||audio.midiRecording(),dontSendNotification);
    const int indicator25=manualSave25?2:dirty?1:0;
    if((int)save.getProperties()["state25"]!=indicator25){
        save.getProperties().set("state25",indicator25);
        save.setTooltip(String::fromUTF8(indicator25==2?"저장 중":indicator25?"저장하지 않은 변경 사항 · Cmd/Ctrl+S":"저장 · Cmd/Ctrl+S"));
        repaint(save.getBounds().expanded(4));
    }
    undoButton.setEnabled(!busy()&&!history.empty());redoButton.setEnabled(!busy()&&!future.empty());
    if(!busy())autosave();
    if(renderOverlay)renderOverlay->repaint();
    if(exporting){
        if(exportDone){
            exportThread.join();renderOverlay.reset();
            exporting=false;exportButton.setEnabled(true);
            const bool wasCancelled=exportError=="Render cancelled";
            if(renderCompletion){auto finish=std::move(renderCompletion);finish();}
            if(wasCancelled)showStatus(String::fromUTF8("내보내기 취소됨"));
            else if(exportError.isNotEmpty())showError(exportError);
            else showStatus(renderedFile);
            // A window that was opened again is in front, so it keeps the keyboard.
            // Otherwise shortcuts such as Cmd/Ctrl+X would act on the Playlist behind it.
            if(!openViews().any())grabKeyboardFocus();
        }
    }
    else statusLabel.setText(status,dontSendNotification);
    if(recordButton.getTitle()!=recordButton.getButtonText()){
        recordButton.setTitle(recordButton.getButtonText());
        recordButton.setTooltip(audio.midiRecording()?String::fromUTF8("MIDI 녹음 중"):recordButton.getButtonText());
    }
    lastPlayhead=beat;
    const bool animate=!exporting&&audio.isPlaying();
    if(!animate||!playheadTimer.isTimerRunning()){
        updatePlayhead(beat);
        if(animate)playheadTimer.startTimerHz(60);
        else playheadTimer.stopTimer();
    }
    // The bar is 103 pixels wide; a quarter of one is finer than any screen shows.
    const int level=roundToInt(412*jlimit(0.f,1.f,audio.level()));
    if(auto meters=meterText();meters!=shownMeters||level!=shownLevel){
        shownMeters=std::move(meters);shownLevel=level;
        repaint(0,getHeight()-28,getWidth(),28);
    }
}
// F5 to F12 open the main views. Windows without editing keys of their own pass these on.
bool Studio::openWindowFor(const KeyPress& k){
    if(k.getModifiers().isAnyModifierKeyDown())return false;
    const auto code=k.getKeyCode();
    if(exporting)return code==KeyPress::F5Key||code==KeyPress::F6Key||code==KeyPress::F7Key||code==KeyPress::F8Key||
        code==KeyPress::F9Key||code==KeyPress::F10Key||code==KeyPress::F11Key||code==KeyPress::F12Key;
    if(code==KeyPress::F5Key){raiseMain();arrangement.grabKeyboardFocus();return true;}
    if(code==KeyPress::F6Key){openChannelRack();return true;}
    if(code==KeyPress::F7Key){
        MessageManager::callAsync([safe=Component::SafePointer<Studio>(this)]{if(safe)safe->openEditor();});return true;
    }
    if(code==KeyPress::F8Key){openBrowser();return true;}
    if(code==KeyPress::F9Key){openMixer();return true;}
    if(code==KeyPress::F10Key){openTimeline();return true;}
    if(code==KeyPress::F11Key){openLayers();return true;}
    if(code==KeyPress::F12Key){openReference();return true;}
    return false;
}
// What a shortcut opens in the main window must be visible when it came from another window.
void Studio::raiseMain(){
    if(auto* window=getTopLevelComponent();window&&isShowing()&&!hasKeyboardFocus(true))window->toFront(true);
}
bool Studio::keyPressed(const KeyPress& k){
    if(deferred27&&k.getKeyCode()==KeyPress::escapeKey){cancel27();return true;}
    if(exporting){
        if(k.getKeyCode()==KeyPress::escapeKey)audio.cancelRender=true;
        return true;
    }
    auto* focused=Component::getCurrentlyFocusedComponent();
    const bool inMain=!focused||focused==this||isParentOf(focused);
    if(inMain&&projectSearch&&projectSearch->isVisible()) {
        projectSearch->keyPressed(k);
        return true;
    }
    if(inMain&&!dynamic_cast<TextEditor*>(focused)&&k.getKeyCode()=='F'&&
       k.getModifiers().getRawFlags()==ModifierKeys::commandModifier){
        openProjectSearch();return true;
    }
    if(k.getKeyCode()==KeyPress::escapeKey && !dynamic_cast<TextEditor*>(focused)&&finishAutomation(true))return true;
    if(!dynamic_cast<TextEditor*>(focused)&&k.getModifiers().getRawFlags()==ModifierKeys::shiftModifier){
        if(k.getKeyCode()==KeyPress::F3Key){toggleTrackInspector();return true;}
        if(k.getKeyCode()==KeyPress::F8Key){favoriteMenu();return true;}
        if(k.getKeyCode()==KeyPress::F9Key){openSoundFx();return true;}
        if(k.getKeyCode()==KeyPress::F10Key){openMasterTools();return true;}
    }
    if(!dynamic_cast<TextEditor*>(focused)&&k.getKeyCode()=='A'&&k.getModifiers().getRawFlags()==ModifierKeys::shiftModifier){
        openPartAutomation();return true;
    }
    if(inMain && !dynamic_cast<TextEditor*>(focused)
        && arrangement.playlistShortcut(k))return true;
    if(inMain&&!dynamic_cast<TextEditor*>(focused)&&dispatchShortcut(k))return true;
    if(!dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent()) && !k.getModifiers().isAnyModifierKeyDown()){
        if(openWindowFor(k))return true;
        const auto code=k.getKeyCode();
        if(code=='F'){followButton.triggerClick();return true;}
        if(code=='P'){setPatternMode(!patternMode);return true;}
        if(code=='A'){raiseMain();openAutomation();return true;}
    }
    const auto command=shortcutFor(k,dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())!=nullptr);
    switch(command){
        case Shortcut::mute:toggleTrackMute();break;
        case Shortcut::solo:toggleTrackSolo();break;
        case Shortcut::clearMute:clearTrackFlags(false);break;
        case Shortcut::clearSolo:clearTrackFlags(true);break;
        case Shortcut::loop:if(audio.isRecording())return true;if(patternMode)setPatternMode(false);checkpoint();project.loop=!project.loop;changed(true);break;
        case Shortcut::click:checkpoint();project.metronome=!project.metronome;clickButton.setToggleState(project.metronome,dontSendNotification);mixerChanged();break;
        case Shortcut::rename:if(track()){raiseMain();showTrackInspector(true);trackName.grabKeyboardFocus();trackName.selectAll();}break;
        case Shortcut::mixer:openMixer();break;
        case Shortcut::instrument:openInstrument();break;
        case Shortcut::help:openHelp();break;
        case Shortcut::start:audio.seek(patternMode&&clip()?clip()->start:0);break;
        case Shortcut::loopStart:audio.seek(project.loopStart);break;
        case Shortcut::end:audio.seek(project.endBeat());break;
        case Shortcut::previousTrack:case Shortcut::nextTrack:{
            if(project.tracks.empty())break;
            const bool down=command==Shortcut::nextTrack;
            int next=jlimit(0,(int)project.tracks.size()-1,selectedTrack+(down?1:-1));
            const auto& visible=arrangement.rows;
            if(inMain&&!visible.empty()){
                // The current track may have been chosen in a different
                // window, so navigate by visible neighbours in both cases.
                auto pos=std::lower_bound(visible.begin(),visible.end(),selectedTrack);
                if(down){
                    if(pos!=visible.end()&&*pos==selectedTrack)++pos;
                    next=pos==visible.end()?visible.back():*pos;
                }else next=pos==visible.begin()?visible.front():*std::prev(pos);
            }
            if(next==selectedTrack)break;
            // The Audio Editor may close here, and the key may have come from inside it.
            MessageManager::callAsync([safe=Component::SafePointer<Studio>(this),next]{
                if(!safe||next>=(int)safe->project.tracks.size())return;
                safe->arrangement.clearSelection();
                safe->select(next,safe->project.tracks[(size_t)next].clips.empty()?-1:0);
            });
            break;
        }
        case Shortcut::addTrack:addTrack();break;
        case Shortcut::deleteTrack:MessageManager::callAsync([safe=Component::SafePointer<Studio>(this)]{if(safe)safe->deleteTrack();});break;
        case Shortcut::importMidi:importMidiDialog();break;
        case Shortcut::exportMidi:exportMidi();break;
        case Shortcut::newProject:MessageManager::callAsync([safe=Component::SafePointer<Studio>(this)]{if(safe)safe->newProject(false);});break;
        case Shortcut::open:openProject();break;
        case Shortcut::save:saveProject();break;
        case Shortcut::saveAs:saveProject(true);break;
        case Shortcut::undo:MessageManager::callAsync([safe=Component::SafePointer<Studio>(this)]{if(safe)safe->undo();});break;
        case Shortcut::redo:MessageManager::callAsync([safe=Component::SafePointer<Studio>(this)]{if(safe)safe->redo();});break;
        case Shortcut::split:splitPart(audio.position());break;
        case Shortcut::play:togglePlayback();break;
        case Shortcut::editor:MessageManager::callAsync([safe=Component::SafePointer<Studio>(this)]{if(safe)safe->openEditor();});break;
        case Shortcut::none:return false;
    }
    return true;
}

AudioClip* Studio::audioClip(){auto*t=track();return t&&selectedAudio>=0&&selectedAudio<(int)t->audioClips.size()?&t->audioClips[(size_t)selectedAudio]:nullptr;}
// The editors follow the selection on their own. The Piano Roll waits, empty, until the
// next MIDI part is selected. The Audio Editor has nothing to show without its part.
void Studio::followEditor(){
    if(editorWindow&&editorWindow->getName()=="Audio Editor"&&!audioClip())editorWindow.reset();
}
void Studio::openEditor(){
    if(!clip()&&!audioClip()){
        showStatus(String::fromUTF8("편집할 파트를 먼저 선택하세요. MIDI 트랙의 빈 곳을 더블클릭하면 새 파트가 생깁니다."));return;
    }
    if(clip()&&editorWindow&&editorWindow->isVisible()&&editorWindow->getName()=="Piano Roll"){
        editorWindow->toFront(true);if(clip())piano.grabKeyboardFocus();return;
    }
    editorWindow.reset();auto window=std::make_unique<ToolWindow>(audioClip()?String("Audio Editor"):String("Piano Roll"),audioClip()?makeAudioEditor(*this):makeKeyEditor(*this),true);window->setLookAndFeel(&theme);window->setResizeLimits(920,480,3000,2000);window->attach(workspace,audioClip()?"audioEditor":"pianoRoll");window->onClose=[safe=Component::SafePointer<Studio>(this),expected=window.get()]{if(safe&&safe->editorWindow.get()==expected)safe->editorWindow.reset();};connectEditorShortcuts(*window);window->setVisible(true);editorWindow=std::move(window);piano.resetView();if(clip())piano.grabKeyboardFocus();}
void Studio::openMixer(){if(mixerWindow){mixerWindow->setVisible(true);mixerWindow->toFront(true);return;}auto window=std::make_unique<ToolWindow>("Mixer",makeMixer(*this),true);window->setLookAndFeel(&theme);window->setResizeLimits(680,470,3000,1600);window->attach(workspace,"mixer");window->onClose=[safe=Component::SafePointer<Studio>(this)]{if(safe)safe->mixerWindow.reset();};connectEditorShortcuts(*window);window->setVisible(true);mixerWindow=std::move(window);}
void Studio::openHelp(){
    if(helpWindow){helpWindow->setVisible(true);helpWindow->toFront(true);return;}
    auto safe=Component::SafePointer<Studio>(this);
    auto practice=[safe](bool completed){
        if(!safe)return;
        if(safe->busy()||safe->audio.isRecording()||safe->audio.midiRecording()){
            safe->showStatus(String::fromUTF8("녹음 또는 파일 작업을 마친 뒤 실습을 열어 주세요"));return;
        }
        safe->confirmDiscard([safe,completed]{
            if(!safe||safe->busy()||safe->audio.isRecording()||safe->audio.midiRecording())return;
            const auto error=safe->applyProject(guide::exercise(completed),true,false,0);
            safe->history.clear();safe->future.clear();safe->currentFile=File();safe->dirty=false;
            safe->piano.setGrid(1.);safe->piano.snapEnabled=true;safe->piano.scaleSnap=false;
            safe->piano.tool=PianoRoll::Smart;
            safe->select(0,0);safe->refreshInspector();
            if(error.isEmpty())safe->showStatus(newPianoStatus(safe->project,0,
                String::fromUTF8(completed?"작은별 예시 · Piano 01을 더블클릭하세요":"실습 준비 완료 · Piano 01을 더블클릭하세요")));
            if(auto* parent=safe->getTopLevelComponent())parent->toFront(true);
        });
    };
    auto window=std::make_unique<ToolWindow>(juce::String::fromUTF8("화또루 도움말"),makeHelp(
        [safe]{if(safe&&safe->helpWindow)safe->helpWindow->closeButtonPressed();},practice),true);
    window->setLookAndFeel(&theme);window->setResizeLimits(800,560,1800,1400);window->attach(workspace,"help");
    window->onClose=[safe]{if(safe)safe->helpWindow.reset();};
    connectEditorShortcuts(*window);window->setVisible(true);helpWindow=std::move(window);
}
static String importPattern28(){
    String types="*.wav;*.aif;*.aiff;*.flac;*.mp3";
   #if ! JUCE_WINDOWS
    types<<";*.m4a"; // Windows has no decoder for it
   #endif
    return types;
}
void Studio::importAudio(){chooser=std::make_unique<FileChooser>(juce::String::fromUTF8("오디오 가져오기"),File::getSpecialLocation(File::userMusicDirectory),importPattern28());chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::canSelectMultipleItems,[safe=Component::SafePointer<Studio>(this)](const FileChooser&fc){if(safe)for(const auto&f:fc.getResults())safe->importAudioFile(f);});}
void Studio::importAudioFile(const File& f){placeAudioFile(f,-1,audio.position());}
bool Studio::placeAudioFile(const File& f,int row,double at,const String& name){
    if(exporting||audio.isRecording()||audio.midiRecording())return false;
    if(!isPositiveAndBelow(row,(int)project.tracks.size())||project.tracks[row].instrument!="audio")row=-1;
    if(row<0&&project.tracks.size()>=limits21::tracks){showError(String::fromUTF8("트랙은 최대 512개까지 추가할 수 있음"));return false;}
    if(row>=0&&project.tracks[row].audioClips.size()>=2048){showError(String::fromUTF8("트랙당 오디오 파트 수 한도에 도달했습니다."));return false;}
    auto result=audio.importAsset(f);if(result.failed()){showError(result.getErrorMessage());return false;}
    auto asset=audio.asset(f.getFullPathName());if(!asset)return false;
    waitingForThumbnails|=asset->stream!=nullptr;
    AudioClip c;c.file=f.getFullPathName();c.name=name.isNotEmpty()?name:f.getFileNameWithoutExtension();c.duration=asset->duration();c.start=at;
    if(c.start<0||c.start>65532||c.duration<.001||at+project.audioLength(c)>65536){showError(String::fromUTF8("오디오 구간이 타임라인 범위를 벗어납니다."));return false;}
    checkpoint();
    if(row<0){
        row=(int)project.tracks.size();
        Track t;t.name=c.name;t.instrument="audio";t.space=0;t.colour=studio_ui::trackColour(row);
        project.tracks.push_back(t);
    }
    auto& t=project.tracks[row];t.audioClips.push_back(c);
    arrangement.clearSelection();arrangement.resized();select(row,-1);selectedAudio=(int)t.audioClips.size()-1;
    changed(true);showStatus(String::fromUTF8(asset->stream?"오디오 가져옴 · Stream · ":"오디오 가져옴 · ")+f.getFileName());return true;
}
bool Studio::isInterestedInDragSource(const DragAndDropTarget::SourceDetails& details){
    return !busy()&&!audio.isRecording()&&!audio.midiRecording()&&sampleFileFromDrag(details)!=File();
}
void Studio::itemDropped(const DragAndDropTarget::SourceDetails& details){
    auto p=details.localPosition;
    if(!isInterestedInDragSource(details)||!arrangement.getBounds().contains(p)||p.x<arrangement.getX()+arrangement.labelWidth)return;
    filesDropped({sampleFileFromDrag(details).getFullPathName()},p.x,p.y);
}
bool Studio::isInterestedInFileDrag(const StringArray&files){if(exporting)return false;for(const auto&f:files)if(File(f).hasFileExtension("wav;aif;aiff;flac;mp3;m4a;mid;midi"))return true;return false;}
void Studio::filesDropped(const StringArray& files,int x,int y){
    for(const auto& path:files) if(File(path).hasFileExtension("mid;midi")){
        if(files.size()!=1){showError(juce::String::fromUTF8("MIDI는 한 파일씩 불러와 주세요."));return;}
        importMidiFile(File(path));return;
    }
    if(exporting||audio.isRecording()||audio.midiRecording())return;
    int target=-1;
    double at=audio.position();
    if(arrangement.getBounds().contains(x,y)&&x>=arrangement.getX()+arrangement.labelWidth){
        setPatternMode(false);
        at=jlimit(0.,65532.,std::round(arrangement.beatAt(x-arrangement.getX())/snap)*snap);
        int localY=y-arrangement.getY();
        if(localY>=arrangement.rulerHeight&&localY<arrangement.rowsBottom()){
            int row=arrangement.trackAt(localY);
            if(isPositiveAndBelow(row,(int)project.tracks.size())&&project.tracks[row].instrument=="audio")target=row;
        }
    }
    for(const auto& path:files)if(File(path).hasFileExtension("wav;aif;aiff;flac;mp3;m4a")){
        if(placeAudioFile(File(path),target,at)&&target>=0&&audioClip())at+=project.audioLength(*audioClip());
    }
}
void Studio::splitPart(double beat){
    if(!std::isfinite(beat)||beat>65532.)return;
    if(auto* c=clip()){
        if(beat<=c->start+.01||beat>=c->start+c->length-.01||track()->clips.size()>=2048)return;
        // A cut can add events by splitting a held note or chasing a CC.
        // Test just the two new parts before spending an undo checkpoint.
        Track divided;
        divided.clips.push_back(*c);
        if(!edit::split(divided,0,beat))return;
        size_t notes=0,controls=0,points=0;
        for(const auto& lane:project.controlTracks)controls+=lane.controls.size();
        auto countPart=[&](const Clip& part){
            notes+=part.notes.size();controls+=part.controls.size();
            for(const auto& n:part.notes){
                if(n.expression.size()>256){points=limits21::events+1;return;}
                points+=n.expression.size();
            }
        };
        for(const auto& row:project.tracks)for(const auto& part:row.clips)if(&part!=c)countPart(part);
        for(const auto& part:divided.clips)countPart(part);
        if(notes>limits21::events||controls>limits21::events||points>limits21::events){
            showStatus(String::fromUTF8("파트 분할 시 MIDI 이벤트 한도를 넘습니다."));return;
        }
        checkpoint();
        auto& clips=track()->clips;
        clips[selectedClip]=std::move(divided.clips[0]);
        clips.insert(clips.begin()+selectedClip+1,std::move(divided.clips[1]));
        patterns::validateLinks(*track());
    }else if(auto* c=audioClip()){
        if(beat<=c->start||beat>=c->start+project.audioLength(*c))return;
        auto copy=*track();
        if(!splitAudio(project,copy,selectedAudio,beat))return;
        checkpoint();track()->audioClips=std::move(copy.audioClips);
    }else return;
    arrangement.clearSelection();piano.clearSelection();changed(true);
}
void Studio::importMidiDialog(){
    if(audio.isRecording()){showError(juce::String::fromUTF8("녹음을 마친 뒤 MIDI를 불러올 수 있음"));return;}
    chooser=std::make_unique<FileChooser>(juce::String::fromUTF8("MIDI 불러오기"),File::getSpecialLocation(File::userDocumentsDirectory),"*.mid;*.midi");
    pollEdits25();
    chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,[safe=Component::SafePointer<Studio>(this),rev=revision()](const FileChooser& fc){
        if(!safe||fc.getResult()==File())return;
        safe->pollEdits25();
        if(safe->revision()!=rev){safe->showStatus(String::fromUTF8("편집 내용이 바뀌어 MIDI 불러오기 취소됨"));return;}
        safe->importMidiFile(fc.getResult());
    });
}
void Studio::importMidiFile(const File& file){
    if(busy()){showStatus(String::fromUTF8("진행 중인 작업이 끝난 뒤 MIDI를 불러오세요"));return;}
    pollEdits25();
    if(audio.isRecording()||audio.midiRecording()){showError(juce::String::fromUTF8("녹음을 마친 뒤 MIDI를 불러올 수 있음"));return;}
    auto imported=std::make_shared<Project>();MidiImportInfo details;
    auto parsed=hw::importMidi(file,*imported,&details);
    if(parsed.failed()){showError(parsed.getErrorMessage());return;}
    const double at=audio.position();
    String message=file.getFileName()+"\n"+String(imported->tracks.size())+juce::String::fromUTF8("개 트랙 · ")+String(details.noteCount)+juce::String::fromUTF8("개 음표 · ")+String(imported->bpm,1)+" BPM · "+String(imported->beatsPerBar)+"/"+String(imported->denominator);
    if(!imported->controlTracks.empty())
        message+=String::fromUTF8("\nMIDI 컨트롤 트랙 ")+String(imported->controlTracks.size())+String::fromUTF8("개  ·  도구 → Automation · MIDI 녹음에서 연결 확인");
    message+=juce::String::fromUTF8("\n\n‘트랙 추가’는 현재 곡의 BPM을 유지하고 재생 위치(")+String(at,2)+juce::String::fromUTF8(" beat)에 추가합니다.\n‘새 프로젝트’는 MIDI의 BPM과 박자로 엽니다.");
    if(!details.notices.isEmpty())message+="\n\n"+details.notices.joinIntoString("\n");
    AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::NoIcon).withTitle(juce::String::fromUTF8("MIDI 불러오기")).withMessage(message)
        .withButton(juce::String::fromUTF8("트랙 추가")).withButton(juce::String::fromUTF8("새 프로젝트")).withButton(juce::String::fromUTF8("취소")),
        [safe=Component::SafePointer<Studio>(this),imported,at,rev=revision()](int action){
            if(!safe || action==0)return;
            safe->pollEdits25();
            if(safe->busy()||safe->revision()!=rev||safe->audio.isRecording()||safe->audio.midiRecording()){
                safe->showStatus(String::fromUTF8("작업 상태가 바뀌어 MIDI 불러오기 취소됨"));return;
            }
            if(action==1){
                if(safe->audio.isRecording()){safe->showError(juce::String::fromUTF8("녹음을 마친 뒤 MIDI를 불러올 수 있음"));return;}
                safe->pollEdits25(true);
                auto merged=safe->project;const int first=(int)merged.tracks.size();
                const auto result=appendMidi(merged,*imported,at);
                if(result.failed()){safe->showError(result.getErrorMessage());return;}
                safe->checkpoint();safe->arrangement.clearSelection();
                safe->project=std::move(merged);if(!imported->tracks.empty())safe->select(first,0);safe->changed(true);
                safe->arrangement.offset=jmax(0.,at-1);
                safe->showStatus(juce::String::fromUTF8("MIDI 추가됨 · 악기 ")+String(imported->tracks.size())+String::fromUTF8("개 · 컨트롤 ")+String(imported->controlTracks.size())+String::fromUTF8("개"));
                if(imported->tracks.empty()&&!imported->controlTracks.empty())safe->openControlPanel();
            }else if(action==2){
                safe->confirmDiscard([safe,imported]{if(!safe)return;
                    safe->selectedTrack=0;safe->selectedClip=0;safe->arrangement.offset=0;
                    safe->applyProject(*imported);safe->history.clear();safe->future.clear();safe->currentFile=File();safe->dirty=true;
                    safe->showStatus(juce::String::fromUTF8("새 MIDI 프로젝트 · ")+imported->title);
                    if(imported->tracks.empty()&&!imported->controlTracks.empty())safe->openControlPanel();
                });
            }
        });
}
void Studio::exportMidi(){
    bool hasNotes=false;for(const auto& t:project.tracks)if(t.instrument!="audio")for(const auto& c:t.clips)if(!c.muted)for(const auto& n:c.notes)hasNotes|=n.start<c.length&&n.length>0;
    const bool hasControllers=std::any_of(project.controlTracks.begin(),project.controlTracks.end(),
        [](const auto& lane){return !lane.muted&&!lane.controls.empty();});
    if(!hasNotes&&!hasControllers){showError(juce::String::fromUTF8("내보낼 MIDI 음표 또는 컨트롤이 없습니다."));return;}
    auto snapshot=std::make_shared<Project>(project);
    chooser=std::make_unique<FileChooser>(juce::String::fromUTF8("MIDI 내보내기"),File::getSpecialLocation(File::userDocumentsDirectory).getChildFile(legalTitle(project.title)+".mid"),"*.mid;*.midi");
    chooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,[safe=Component::SafePointer<Studio>(this),snapshot](const FileChooser& fc){
        if(!safe||fc.getResult()==File())return;
        auto requested=fc.getResult();auto target=requested.hasFileExtension("mid;midi")?requested:requested.withFileExtension("mid");
        auto save=[safe,snapshot,target]{if(!safe)return;const auto result=writeMidi(target,*snapshot);if(result.failed())safe->showError(result.getErrorMessage());else safe->showStatus(juce::String::fromUTF8("MIDI 내보냄 · ")+target.getFileName());};
        if(target!=requested&&target.existsAsFile())AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon).withTitle(juce::String::fromUTF8("MIDI 파일 덮어쓰기")).withMessage(target.getFullPathName()+juce::String::fromUTF8("\n이미 있는 파일을 덮어쓸까요?")).withButton(juce::String::fromUTF8("덮어쓰기")).withButton(juce::String::fromUTF8("취소")),[save](int choice){if(choice==1)save();});
        else save();
    });
}

}
