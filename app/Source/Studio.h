#pragma once
#include "Audio.h"
#include "Appearance.h"
#include "EditOps.h"
#include "TrackScroll.h"
#include "Shortcuts.h"
#include "Workspace20.h"
#include "Watch25.h"
#include <thread>
#include <future>
#include "PluginDiagnostics.h"
#include <set>
#include <map>
namespace hw {
class Studio;
namespace setup { enum class AddOn; }
struct PlaylistBatch;
enum class PartPick;
class Arrangement : public juce::Component, private juce::ScrollBar::Listener {
    friend class Studio;
    friend class AutomationLane;
public:
    explicit Arrangement(Studio& s);
    void focusLost(FocusChangeType) override;
    juce::Component* makeArranger();
    void openArranger();
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&,const juce::MouseWheelDetails&) override;
    bool keyPressed(const juce::KeyPress&) override;
    bool playlistShortcut(const juce::KeyPress&);
    void repaintPlayhead(double oldBeat,double newBeat);
    void clearSelection();
    void keepSelection(const Project& next);
    void clearClipboard(){clipboard.reset();songClipboard.reset();}
    juce::Range<double> selectionBeats()const{return timeSelection;}
private:
    using Part = std::pair<int,int>;
    Part hover25{-1,-1};
    void updateHover25(Part);
    void mouseExit(const juce::MouseEvent&) override{updateHover25({-1,-1});}
    enum class Drag { none, pan, marquee, move, left, right, reorder, time, height };
    enum class Section { copy=1,cut,paste,duplicate,insert,erase,remove,loop,deselect,marker,arranger };
    class ArrangerView;
    std::vector<Marker> sortedMarkers;
    uint64_t markerRevision=~uint64_t{};
    void paintSections(juce::Graphics&);
    void renameParts();
    juce::Range<double> timeSelection,previousTime;
    double timeAnchor=0;
    std::shared_ptr<struct SongClipboard> songClipboard;
    std::set<juce::String> selectedHeaders;
    juce::String headerAnchor;
    void editTime(Section,double);
    void rangeMenu(double);
    void headerMenu(int,bool coloursOnly=false);
    void setFolder(const std::set<juce::String>&,juce::String);
    void promptFolder(const std::set<juce::String>&,juce::String initial={},juce::String under={});
    void moveFolder(juce::String,juce::String,bool dissolve);
    void liftTracks(const std::set<juce::String>&);
    void changeFolderFlag(juce::String,bool solo);
    void toggleFolder(juce::String);
    void setFolded(std::set<juce::String>);
    juce::PopupMenu trackViewItems()const;
    void trackViewMenu();
    void applyTrackView(int);
    void selectHeaders(int,bool extend,bool toggle);
    bool foldedFolder(int)const;
    void showSelectionStatus();
    std::set<Part> parts,baseParts,marqueeParts;
    edit::Marquee marquee=edit::Marquee::replace;
    edit::Inclusion inclusion=edit::Inclusion::touch;
    Part currentPart()const;
    void settleParts(Part,bool keepRows=false);
    void dragSelection();
    void fitPlaylist(bool wholeSong);
    juce::PopupMenu selectionItems()const;
    void partMenu();
    void selectParts(PartPick);
    Drag gesture=Drag::none;
    Part grabbed{-1,-1};
    juce::uint64 generation=0;
    double lastScroll=0;
    int insertionRow=-1;
    juce::Point<float> down,pointer;
    juce::Rectangle<float> selectionRect;
    std::shared_ptr<PlaylistBatch> clipboard,draft;
    juce::Rectangle<float> partRect(int,int) const;
    Part hit(juce::Point<float>) const;
    Drag edge(Part,juce::Point<float>) const;
    void resetGesture();
    void scrollEdges(juce::Point<float>);
    bool onHeightGrip(juce::Point<float>)const;
    void setRowHeight(int,int topRow);
    void paintPreview(juce::Graphics&);
    void reorderTrack();
    void togglePartMute();
    void copyParts(bool cut);
    void pasteParts(double at,bool overlap);
    void applyDraft();
    void deleteParts();
    void duplicateParts(bool link=false,bool aligned=false);
    void unlink();
    void zoom(double factor,float anchor);
    void showBeat(double beat);
    void refreshSelection();
    void focusPart(Part);
    void manualScroll();
    bool follow=true,copyGesture=false,dragChanged=false;
    double songEnd=0;
    double downBeat=0;
    int downRow=0;
    juce::ScrollBar timeline{false};
    Studio& studio;
    int firstTrack=0;
    double offset=0,beatWidth=28;
    TrackScroll trackScroll;
    double horizontalTime=0;
    int horizontalSign=0;
    struct TrackBar : juce::ScrollBar {
        Arrangement& owner;
        explicit TrackBar(Arrangement& a):juce::ScrollBar(true),owner(a){}
        void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& w) override {owner.mouseWheelMove(e.getEventRelativeTo(&owner),w);}
    } trackBar{*this};
    void scrollBarMoved(juce::ScrollBar*,double) override;
    juce::TextButton addTrackButton{tr("+ Track")};
    static constexpr int labelWidth=222,defaultRowHeight=54,rulerHeight=30;
    int rowHeight=defaultRowHeight,downHeight=defaultRowHeight;
    double heightWheel=0;
    int visibleRows() const { return juce::jmax(1,(getHeight()-rulerHeight-46)/rowHeight); }
    int rowsBottom() const { return rulerHeight+visibleRows()*rowHeight; }
    std::vector<int> rows;
    int rowIndex(int track)const{
        auto found=std::lower_bound(rows.begin(),rows.end(),track);
        return int((found!=rows.end()&&*found==track?found:rows.end())-rows.begin());
    }
    int trackAt(float) const; double beatAt(float) const;
    juce::Rectangle<float> clipRect(int,const Clip&) const;
};
enum class PianoPick;
namespace notefilter { class Panel; }
class PianoRoll : public juce::Component, private juce::ScrollBar::Listener {
    friend class Studio;
public:
    friend class notefilter::Panel;
    friend class NoteToolsPanel;
    friend class EventEditor22;
    std::function<void(bool)> openEvents22;
    std::function<void()> openNoteFilter;
    std::function<void(bool)> openNoteTools;
    void muteSelection();
    explicit PianoRoll(Studio&);
    ~PianoRoll() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&,const juce::MouseWheelDetails&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void resetView();
    void repaintPlayhead(double oldBeat, double newBeat);
    enum Tool { Smart, Select, Draw, Erase, Slice, Brush };
    void forgetPartViews();
    void rememberPartView();
    void mouseOptions(juce::Component& anchor);
    void jumpToEdit();
    void setMulti(bool);
    bool isMulti() const { return multi; }
    int selectionCount() const { return (int)selection.size(); }
    int layerCount() const { return (int)layers.rows.size(); }
    bool supportsPan(int note=-1) const;
    int noteTrack(int note) const;
    void pickTrack(juce::Component& anchor);
    void historyStep(bool redo);
    bool canStep(bool redo) const;
    void scaleSelected(double factor, bool velocity);
    void focusLost(FocusChangeType) override;
    Tool tool=Smart;
    std::function<void()> gestureFinished;
    bool snapEnabled=true, ghosts=false, follow=true;
    double strength=1,swing=0;
    int scaleRoot=0,scaleType=0;
    bool scaleSnap=false;
    std::function<bool(bool)> timingPanel;
    std::function<void()> velocityPanel;
    int previewVelocity(const struct Velocity15&,bool apply,bool show);
    bool timingDirty=false;
    edit::Groove groove;
    int previewTiming(const edit::Timing&,bool apply,bool show);
    bool captureGroove();
    void clearTimingPreview();
    bool canEditTiming()const;
    void copyNotes(bool cut=false);
    void pasteNotes();
    void nudge(double);
    void legato();
    void humanize();
    void scaleNotes();
    void chord(int type);
    void setNoteValue(int field,double value);
    void zoom(double factor);
    void fitPart();
    void setGrid(double grid);
    void setControllerLane(int controller);
    juce::String laneReadout() const;
    const std::vector<Note>& displayedNotes() const;
    void syncRange();
    void playPart();
    void seekStart();
    void clearSelection();
    void selectAll();
    void removeSelected();
    void duplicateSelected();
    void quantize();
    void transpose(int);
    void splitSelected(double relativeBeat);
    void glueSelected();
    void trimSelected();
    void adjustVelocity(int amount);
    std::set<int> selection;

private:
    Studio& studio;
    double offset=0,beatWidth=70,drawLength=0;
    int topPitch=84;
    static constexpr int keyWidth=80,rowHeight=17,rulerHeight=27,barHeight=12;
    enum Mode {none,pendingNote,pendingMenu,move,resize,resizeLeft,draw,velocity,lasso,erase,scrub,keys,pan,controlEdit,laneResize,brush,pitchRange,stretchLeft,stretchRight} mode=none;
    struct EditMark { double beat=-1; int pitch=0; } lastEdit;
    struct PartView { double offset,zoom; int top; EditMark mark; };
    using PartKey=std::tuple<juce::String,double,int>;
    std::map<PartKey,PartView> partViews;
    PartKey viewKey;
    bool activeView=false, restoredView=false;
    PartKey partKey() const;
    enum class MouseAction { tool, eraseMenu, menu, pan, box, erase, slice, brush, count };
    struct MouseSettings {
        std::array<MouseAction,3> actions{MouseAction::tool,MouseAction::eraseMenu,MouseAction::pan};
        bool guides=true,handles=true;
        void load(const juce::File&);
        bool save(const juce::File&) const;
    } mouseSettings;
    void populateMouseMenu(juce::PopupMenu&) const;
    void mouseMenuResult(int);
    MouseAction gridAction(juce::ModifierKeys) const;
    Tool gestureTool=Smart;
    bool movingHandle=false, sweepMenu=false;
    double stretchFactor=1;
    edit::NoteExtent dragBounds;
    struct GroupHandles {
        juce::Rectangle<float> bounds,left,centre,right;
        Mode at(juce::Point<float>) const;
    };
    GroupHandles groupHandles(const edit::NoteExtent&) const;
    Mode handleAt(juce::Point<float>,juce::ModifierKeys) const;
    void paintSelectionTools(juce::Graphics&) const;
    void applyGridMenu(int id,double at,bool picked);
    double downStep=0;
    void startDraft();
    bool beginNote();
    void gridMenu(juce::Point<float>);
    struct ControllerEditor;
    std::unique_ptr<ControllerEditor> lane;
    int laneHeight=80;
    juce::ScrollBar timeline{false};
    TrackScroll noteScroll;
    double horizontalTime27=0;
    int horizontalSign27=0;
    edit::PianoIndex27 noteIndex27;
    juce::Point<float> down,previous;
    double downOffset=0;
    int downPitch=0,previewPitch=-1,hoverPitch=-1;
    juce::uint64 gestureGeneration=0;
    juce::String gestureTrack;
    int gesturePart=-1;
    std::vector<Note> originals,clipboard;
    std::vector<juce::String> clipboardTracks;
    bool multi=false,resetPan=false,paintLimited=false;
    juce::uint64 layerRevision=~juce::uint64(0);
    edit::PianoLayers layers;
    std::vector<int> draftOwners;
    std::set<std::pair<int,int>> painted;
    edit::Marquee marquee=edit::Marquee::replace;
    edit::Inclusion inclusion=edit::Inclusion::touch;
    juce::Point<float> dragStart, rawPointer;
    struct GhostHit { int track=-1, part=-1, note=-1; bool operator==(const GhostHit&) const=default; };
    GhostHit ghostHover;
    GhostHit ghostAt(juce::Point<float>) const;
    void cyclePart(int direction);
    void selectionMenu();
    void selectNotes(PianoPick);
    void updateBox(juce::Point<float>);
    bool releasing=false, boxDragged=false;
    int lockedAxis=0;
    double lastScroll=0;
    int anchorNote=-1;
    int noteRow(int) const;
    void syncLayers();
    void switchPart(int track,int part);
    void paintGrid(juce::Point<float>);
    void scrollEdges(juce::Point<float>);
    void transformRows(const std::function<void(Clip&,edit::Selection&)>&);
    void pasteGroup(double, const std::vector<Note>&, const std::vector<juce::String>&);
    void abortGesture();
    Clip draft;
    std::set<int> baseSelection;
    juce::Rectangle<float> lassoRect;
    bool editing=false,copyGesture=false,linearVelocity=false,limitVelocity=false;
    int laneBottom() const { return getHeight()-barHeight-laneHeight; }
    int pitchRows() const;
    double visibleBeats() const;
    int hitNote(juce::Point<float>) const;
    int pitchAt(float) const;
    std::vector<Note> timingNotes;
    std::vector<bool> noteFilterPreview;
    void applyNoteFilter(edit::Selection, bool fit);
    std::bitset<128> switchKeys;
    int scaleInput(int pitch)const;
    int scaleDrag(int steps)const;
    double beatAt(float) const;
    double unit(const juce::ModifierKeys&) const;
    juce::Rectangle<float> noteRect(const Note&) const;
    Mode edgeAt(const Note&, float x) const;
    void eraseTo(juce::Point<float>);
    void paintVelocity(juce::Point<float>);
    void clampView();
    void zoomAt(double factor,float x);
    void scrollBarMoved(juce::ScrollBar*,double) override;
    void cancelGesture();
    void commitEdit(Clip&&,std::set<int> nextSelection,std::vector<int> owners={});
    void previewKey(int pitch,float velocity,int track=-1);
    void seekAt(float x,const juce::ModifierKeys&);
};
// The tool panels (EQ, Layer, Presets and so on). Each name has one window, and
// several can be open together. The arrow gives the one that was opened last.
// Choosing the shown entry again opens its sounds, which a plain ComboBox ignores.
class InstrumentBox final : public juce::ComboBox {
public:
    std::function<void(int)> onReselect;
    void showPopup() override {
        if(!isEnabled())return;
        auto menu=*getRootMenu();
        const int shown=getSelectedId();
        for(juce::PopupMenu::MenuItemIterator it(menu,true);it.next();)
            if(it.getItem().itemID!=0)it.getItem().isTicked=it.getItem().itemID==shown;
        auto& look=getLookAndFeel();
        menu.setLookAndFeel(&look);
        juce::Label* text=nullptr;
        for(auto* child:getChildren())if(!text)text=dynamic_cast<juce::Label*>(child);
        if(!text)return;
        menu.showMenuAsync(look.getOptionsForComboBoxPopupMenu(*this,*text),
            [safe=juce::Component::SafePointer<InstrumentBox>(this),shown](int id){
                if(!safe)return;
                safe->hidePopup();
                if(!id)return;
                if(id!=shown)safe->setSelectedId(id);
                else if(safe->onReselect)safe->onReselect(id);
            });
    }
};
class ToolPanels {
    std::vector<std::unique_ptr<juce::DocumentWindow>> windows;
public:
    juce::DocumentWindow* get()const{return windows.empty()?nullptr:windows.back().get();}
    juce::DocumentWindow* operator->()const{return get();}
    explicit operator bool()const{return !windows.empty();}
    juce::DocumentWindow* find(const juce::String& name)const{
        for(auto& w:windows)if(w->getName()==name)return w.get();
        return nullptr;
    }
    juce::DocumentWindow* holding(const juce::Component* content)const{
        for(auto& w:windows)if(content&&w->getContentComponent()==content)return w.get();
        return nullptr;
    }
    void add(std::unique_ptr<juce::DocumentWindow> w){windows.push_back(std::move(w));}
    void use(juce::DocumentWindow* window){
        auto it=std::find_if(windows.begin(),windows.end(),[&](auto& w){return w.get()==window;});
        if(it!=windows.end())std::rotate(it,it+1,windows.end());
    }
    void close(juce::DocumentWindow* window){
        auto it=std::find_if(windows.begin(),windows.end(),[&](auto& w){return w.get()==window;});
        if(it==windows.end())return;
        // Take it out first. Its content may look at the list while it goes away.
        auto old=std::move(*it);windows.erase(it);
    }
    void close(const juce::String& name){close(find(name));}
    void clear(){while(!windows.empty())close(get());}
    void clearExcept(const juce::String& name){
        for(;;){
            auto it=std::find_if(windows.begin(),windows.end(),[&](auto& w){return w->getName()!=name;});
            if(it==windows.end())return;
            close(it->get());
        }
    }
    auto begin()const{return windows.begin();}
    auto end()const{return windows.end();}
};
// The selected track, the Master, or from 0 on a bus.
enum class Place12 : int {track=-2,master=-1};
inline Place12 busPlace(int bus){return (Place12)bus;}
class Studio : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget, private juce::Timer {
public:
    Studio(); ~Studio() override;
    void paint(juce::Graphics&) override; void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    Project project=blankProject(); AudioEngine audio;
    int selectedTrack=-1,selectedClip=-1,selectedAudio=-1; double snap=.25;
    Arrangement arrangement; PianoRoll piano;
    Clip* clip(); Track* track(); const Clip* clip() const;
    // The strip that the mixer, EQ and Sound FX edit: a channel of the selected kit, or
    // the selected track itself. mixerRow is its row in the audio engine.
    juce::String mixerChannel;
    // It may also hold the strip of a bus, which then has no track behind it.
    Track* mixerTrack(); int mixerRow() const;
    int mixerBus() const; float mixerLevel() const;
    // The strip whose curves and effects a window edits.
    Track* placeTrack(Place12); int placeRow(Place12) const;
    // Shows a track, a pad channel, a bus or the Master (its own id) in an open mixer.
    void showInMixer(const juce::String& id);
    std::function<void(const juce::String&)> mixerReveal;
    void select(int track,int clip,bool keepAudioEditor=false); void checkpoint(); void changed(bool refresh=false,int newPiano=-1); void refreshInspector();
    RecordingOptions recordingOptions;
    void toggleTrackMute();void toggleTrackSolo();void clearTrackFlags(bool solo);
    void undo(); void redo(); void duplicateClip(); void deleteClip(); void addTrack(); void deleteTrack();
    void showStatus(const juce::String& s); void showError(const juce::String& s);Notices errors28;
    void togglePlayback(); void newProject(bool fromTemplate); void openProject(); void saveProject(bool saveAs=false);
    static constexpr int projectItem=1000; juce::PopupMenu projectItems(); void runProjectItem(int);
    bool canUndo()const{return !history.empty();} bool canRedo()const{return !future.empty();}
    bool openStart25(bool startup=false); void openCleanup25();
    void loadFile(const juce::File&); void openFromOutside(const juce::File&); void loadPlugin(); void openInstrument(); void openMonginst(); void exportAudio(); void audioSettings();
    bool setSamplePatch(const juce::String& trackId, const juce::String& library, const juce::String& patch);
    bool setInstrumentPlugin(const juce::PluginDescription&,const juce::String& trackId={},int sound=-1);
    void requestClose(std::function<void()>);
    bool applyMainChip(const juce::String& state);
    // The windows to open again after a render. The project does not change while
    // it runs, but the plug-ins are rebuilt, so every editor has to close first.
    struct OpenViews {
        bool mixer=false,rack=false,browser=false;
        juce::String editor;
        bool any()const{return mixer||rack||browser||editor.isNotEmpty();}
    };
    OpenViews openViews()const{
        auto shown=[](const auto& w){return w&&w->isVisible();};
        return {shown(mixerWindow),shown(rackWindow),shown(browserWindow),shown(editorWindow)?editorWindow->getName():juce::String()};
    }
    void reopen(const OpenViews& views){
        if(views.rack)openChannelRack();
        if(views.browser)openBrowser();
        if(views.mixer)openMixer();
        // A bounce selects its new audio part. Do not show an editor of another kind.
        if(views.editor==(audioClip()?"Audio Editor":"Piano Roll"))openEditor();
    }
    void closeFloatingEditors(){closeProjectWindows();settingsWindow.clear();}
    // The setup window holds nothing of the project, and its downloads go on.
    void closeProjectWindows(){
        closeEditors();editorWindow.reset();mixerWindow.reset();rackWindow.reset();browserWindow.reset();
        settingsWindow.clearExcept(juce::String::fromUTF8("추천 설정"));
    }
    // Takes over what the setup window has installed, after a running export or save.
    void applySetup28(bool retry);
    int pluginRevision28=0;
    bool raiseUtility(const juce::String& name);
    juce::String renderedFile; int thumbnailRefresh=0; bool waitingForThumbnails=false; int shownStreamMisses=0;
    uint64_t revision() const {return editGeneration;}
    void setPatternMode(bool);
    bool inPatternMode() const {return patternMode;}
    void editAutomationTrack(int trackIndex);
    void openChannelRack();
    void openDrumSampler(bool createNew=false);
    void gridViewChanged(){++editGeneration;dirty=true;}
    void openBrowser();
    void openSampleBrowser();
    void openReference();
    void openRecording();
    void openAnalysis();
    void openSoundFx();
    void openMasterTools();
    void openCues12();
    juce::File audioFile12()const;
    void editSoundAutomation(int);
    void openRoutingMatrix();
    void openMasterAutomation();
    void openBusAutomation(int bus);
    void openPlaceAutomation(Place12);
    void openLayers();
    bool addInstrumentLayer(const Track&);
    bool isInterestedInDragSource(const juce::DragAndDropTarget::SourceDetails&) override;
    void itemDropped(const juce::DragAndDropTarget::SourceDetails&) override;
    void openSetup(std::set<setup::AddOn> focus={});
    void openPluginManager();
    void retryProjectPlugins();
    void reportProjectErrors(const juce::String&);
    std::unique_ptr<juce::Component> missingPlugins;
    void openAudioDiagnostics();
    void openMaintenance();
    void showCredits();
    void openUpdates();juce::String updateLabel()const;void beginUpdates();
    void openPluginDiagnostics();
    void openTransferCheck();
    void openProjectSearch();
    void closeProjectSearch();
    bool revealSearchResult(int trackIndex, int part, double beat, bool move, bool edit);
    void openPresets(bool master=false,bool sound=false);
    void openEq(bool master=false);
    void openFxAutomation(int slot,Place12 place=Place12::track);
    bool finishAutomation(bool cancel=false);
    void endMixerWrite();
    bool writeMixerValue(const juce::String& trackId,int target,float value);
    void seekFromTimeline(double beat);
    bool busy()const{return exporting||manualSave25!=nullptr||deferred27!=nullptr;}
    void displayMenu25(); void restoreScale25();
    void toolsMenu();
    void editShortcuts();
    void loadShortcuts();
    bool dispatchShortcut(const juce::KeyPress&);
    bool openWindowFor(const juce::KeyPress&);
    void connectEditorShortcuts(juce::DocumentWindow&,bool builtInInstrument=false);
    bool dispatchEditorShortcut(const juce::String&,juce::Component&,const juce::KeyPress&);
    std::unique_ptr<juce::KeyListener> editorShortcuts21;
    void showTrackInspector(bool);
    void raiseMain();
    bool mediaMissing();
    void followEditor();
    int externalViews()const;
    void toggleTrackInspector(){showTrackInspector(!inspectorView.isVisible());}
    void favoriteMenu();
    void openMidiLearn23();void pollMidiLearn23();
    juce::File editMediaFolder23()const{return studioData("Audio Edits");}
    void resetWorkspace();
    Workspace20 workspace;
    void openWorkspace23();
    LayoutPreset23 snapshotWorkspace23(juce::String);
    bool applyWorkspace23(const LayoutPreset23&);
    bool applyToolbar23(const Toolbar23&);
    std::map<int,int> customKeys;
    juce::File motifFolder;
    juce::Component* makeShortcutPanel(const juce::File& file);
    juce::Component* makeAutomationOverview(Place12);
    juce::Component* makeControlPanel();
    void openControlPanel();
    void openEditor();void openMixer();void openHelp();void importAudio();void importAudioFile(const juce::File&);void toggleRecord();void finishRecording();
    void importMidiDialog();void importMidiFile(const juce::File&);void exportMidi();void splitPart(double beat);
    AudioClip* audioClip();
    void mixerChanged();
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&,int,int) override;

private:
    friend class AutomationLane;
    friend class MixingConsole;
    std::unique_ptr<juce::Component> automationLane;
    int laneHeight=196;
    void openPartAutomation();
    friend class PresetLibrary;
    friend class LibraryBrowser;
    friend class ExportDialog;
    void showExportDialog(bool stems);
    juce::Range<double> selectedBeats() const;
    std::unique_ptr<juce::Component> renderOverlay;
    bool patternMode=false;
    void recordUndo();
    void moveHistory(bool redo,int count);
    void historyMenu(bool redo);
    void setupWorkspace();
    void syncPatternMode();
    void duplicateTrack();
    void duplicateReady27();
    void deleteReady27();
    void historyReady27(bool,int);
    void renderReady27(juce::File,juce::String,juce::Range<double>);
    // A deferred action may only run against the exact selection and revision
    // that requested it. It never captures references into the live project.
    struct Deferred27 {
        juce::uint64 revision=0,ticket=0;
        int track=-1,clip=-1,audio=-1;
        juce::String id,label;
        std::vector<int> rows;
        std::function<void()> completion;
        int faults=0;
    };
    std::unique_ptr<Deferred27> deferred27;
    void withStates27(int,juce::String,std::function<void()>);
    void pump27();
    void cancel27();
    void settle27(int row,const Track& source);
    void chooseSave27(std::function<void()>);
    void renamePart();
    void addPattern();
    void openAutomation();
    void showPatterns();
    void markerMenu(double);
    juce::TextButton songButton{"Song"},patternButton{"Pattern"},rackButton{"Step Grid"},browserButton{"Browser"};
    juce::TextButton pianoButton{"Piano Roll"},patternList{juce::String::fromUTF8("패턴 선택")};
    juce::TextButton newPattern{"+"},linkButton{juce::String::fromUTF8("연결 반복")},followButton{"Follow"};
    juce::TextButton automationButton{"Automation"};
    void openUtility(juce::String,juce::Component*,std::shared_ptr<juce::AudioPluginInstance> owner={});
    void inputValue(juce::String,juce::String,juce::String,std::function<void(juce::String)>);
    void chooseAsset(juce::String,juce::String,bool,std::function<void(juce::File)>);

    void loadChosenPlugin(const juce::PluginDescription&);
    void toggleMidiTake();
    struct LoopSession11;
    std::shared_ptr<LoopSession11> loopSession11;
    juce::Range<double> loopTakeRange11()const;
    int loopTakePart11(juce::Range<double>)const;
    juce::String loopTakeInfo11()const;
    void startLoopTake11(int mode,bool linksChecked=false);
    void showLoopEdit11();
    void pollLoopTake11();
    void finishLoopTake11();
    bool canStepLoopTake11(bool forward);
    void stepLoopTake11(bool forward);
    void recordMenu11();
  public:
    juce::String flattenGroove11(int track);
  private:
    void beginRender(juce::String mode, juce::Range<double> range={});
    void chooseRender12(juce::String mode, juce::Range<double> range);
    void renderTo(juce::File,juce::String mode,juce::Range<double> range={});
    void stretchAudio(double beats);
    void setupRecovery();
    static void saveRecoveryVersion(const juce::File&,const juce::String&);
    struct RecoveryDraft22 {
        Project data;
        uint64_t revision=0;
        int capture=-1,nextClip=0;
        bool started=false,inClip=false,inControl=false;
        int faults=0;
        bool fault=false,delayed=false;
        juce::uint64 ticket=0;
        std::vector<int> waiting;
    };
    struct WriteAnswer25 {juce::Result result=juce::Result::ok(); Project verified;};
    struct ManualSave25 : RecoveryDraft22 {
        juce::File file;
        std::function<void()> after;
        std::future<WriteAnswer25> writing;
    };
    void startDraft27(RecoveryDraft22&);
    bool advanceDraft27(RecoveryDraft22&,bool manual);
    std::unique_ptr<ManualSave25> manualSave25;
    struct Watch25 {
        std::shared_ptr<PluginInput25> input;
        juce::uint64 fingerprint=0,ticket=0,change27=0;
        juce::String trackId,slotId;
        double lastEdit=0,quietUntil=0;
        bool pending=false;
    };
    std::map<juce::AudioProcessor*,Watch25> watches25;
    void settleWatches();
    void watch25(const std::shared_ptr<juce::AudioProcessor>&);
    void pollEdits25(bool refreshCache=false);
    void continueSave25();
    void finishSave25(const juce::File&,Project&,std::function<void()>);
    void openLoads25();
    void logFaults25();

    void focusMode25(bool);
    bool simple25=false;
    int displayScale25=100;
    std::set<juce::String> logged25;
    juce::uint64 nextTicket23=0;
    std::unique_ptr<RecoveryDraft22> recoveryDraft;
    std::future<juce::Result> recoveryJob;
    uint64_t savingGeneration=0;
    juce::int64 retryRecovery27=0;
    int recoveryFailures27=0;
    bool ownsRecovery=false;
    juce::File sessionMarker;
    diagnostics::Worker fileProbe;
    juce::String probeTrack;
    uint64_t probeRevision=0;
    std::optional<juce::PluginDescription> probedInstrument;
    void finishPluginProbe();
    void rememberProject(const juce::File&);
    void relinkMedia();
    friend class VersionPanel22;
    void openVersions();
    juce::Component* makeVersionPanel(const juce::File&);
    juce::Result saveVersion22(const juce::File&,const juce::String&,const juce::String&,juce::File&);
    juce::Result restoreVersion22(const juce::File&,const juce::File&);
    void openTimeline();
    bool placeAudioFile(const juce::File&,int,double,const juce::String& name={});
    void autosave();
    juce::File studioData(juce::String)const;
    double exportRate=48000,returnPosition=0;
    int exportBits=24;
    juce::StringArray picked12; // stem12::Item::key of the files to write.
    juce::StringArray unresolved12(bool selectedOnly=false);
    bool instrumentMissing12(int track);
    bool exportFlac=false,exportMp3=false;
    std::function<void()> renderCompletion;
    juce::String takeTrack;
    juce::int64 lastAutosave=0;uint64_t editGeneration=1,savedGeneration=0;
    juce::TextButton searchButton{juce::String::fromUTF8("검색")};
    std::unique_ptr<juce::Component> projectSearch;
    juce::TextButton toolsButton{juce::String::fromUTF8("도구")};
    Theme theme; juce::TooltipWindow tooltips{this,700};
    juce::TextButton midiImportButton{juce::String::fromUTF8("MIDI 불러오기")};
    juce::TextButton deleteTrackButton{juce::String::fromUTF8("삭제")};
    juce::TextButton editPartButton{juce::String::fromUTF8("파트 편집")};
    juce::TextButton mixerButton{"Mixer"},importButton{juce::String::fromUTF8("오디오 가져오기")},recordButton{juce::String::fromUTF8("녹음")},clickButton{"Click"};
    juce::TextButton menu{tr("Project")},save{tr("Save")},exportButton{tr("Export WAV")},audioButton{tr("Audio")},about{"?"};
    HistoryMenuButton20 undoButton{tr("Undo")},redoButton{tr("Redo")};
    juce::TextButton playlistButton{"Playlist"},inspectorButton{juce::String::fromUTF8("트랙 설정")};
    juce::TextButton favoritesButton{juce::String::fromUTF8("즐겨찾기")},homeButton{juce::String::fromUTF8("처음으로")};
    juce::TextButton play{tr("Play")},stop{tr("Stop")},loop{tr("Loop")},add{tr("+ Track")};
    juce::Label tempoLabel,meterLabel,positionLabel,titleLabel,editorLabel,snapLabel,statusLabel,trackLabel,instrumentLabel,gainLabel,panLabel,spaceLabel,partLabel;
    juce::Slider tempo,gain,pan,space;
    juce::Viewport inspectorView; juce::Component inspectorContent;
    juce::ComboBox meter,snapBox;
    InstrumentBox instrument;
    juce::TextEditor partLength;
    juce::TextEditor trackName;
    juce::TextButton layerButton{"Layer"},pluginButton{tr("Load VST3...")},editSound{tr("Edit instrument")},mute{tr("M")},solo{tr("S")},duplicatePart{tr("Duplicate part")};
    juce::TextButton quantizeButton{tr("Quantize")},duplicateNotes{tr("Duplicate")},removeNotes{tr("Delete")},zoomOut{"-"},zoomIn{"+"};
    struct EditState {
        Project data;
        int track,clip,audio;
        size_t bytes=0;
        struct MidiData {
            std::vector<Note> notes;
            std::vector<MidiControl> cc;
            size_t bytes=0;
        };
        std::map<std::pair<int,int>,std::shared_ptr<MidiData>> midi;
        std::vector<juce::uint64> unresolved27;
        void materialize();
    };
    static size_t editBytes(const Project&);
    static void trimHistory(std::vector<EditState>&);
    EditState currentEdit(const std::vector<EditState>&);
    std::vector<EditState> history,future;
    bool tempoGesture=false,tempoCheckpoint=false;
    // Stretched audio follows the tempo, and rendering it again takes time.
    // So the engine gets the new tempo once the value has settled.
    juce::uint32 tempoDue28=0;bool setupDue28=false,setupRetry28=false;
    void tempoChanged28();
    void settleTempo28();
    void modelChanged28();
    juce::File currentFile;
    bool dirty=false,updating=false,exporting=false;
    // The transport labels run at 20 Hz. All timeline views share a single
    // position sample per frame, including the separate piano editor window.
    double lastPlayhead=-1,frameBeat=-1;
    juce::String shownMeters;
    int shownLevel=-1;
    juce::String meterText();
    double displayedBeat() const {
        if(exporting)return returnPosition;
        return frameBeat>=0&&audio.isPlaying()?frameBeat:audio.position();
    }
    void updatePlayhead(double beat);
    struct PlayheadTimer final : juce::Timer {
        Studio& owner;
        explicit PlayheadTimer(Studio& s):owner(s){}
        void timerCallback() override {
            if(owner.exporting||!owner.audio.isPlaying()){stopTimer();return;}
            owner.updatePlayhead(owner.audio.position());
        }
    } playheadTimer{*this};
    uint64_t lastTimeRevision=0;
    bool lastPatternMode=false;
    int lastClip=-1,lastTrack=-1;
    juce::String status=juce::String::fromUTF8("준비됨");
    std::unique_ptr<juce::FileChooser> chooser;
    struct InstrumentView22 {
        // Destroy the editor before releasing its processor, even on graph replacement.
        std::shared_ptr<juce::AudioProcessor> processor;
        std::unique_ptr<juce::DocumentWindow> window;
    };
    std::map<juce::String,InstrumentView22> instrumentViews;
    void pruneInstrumentViews();
    struct SampleView23 {juce::String kind;std::unique_ptr<juce::DocumentWindow> window;};
    std::map<juce::String,SampleView23> sampleViews23;
    void showSampleView(const Track&,const juce::String& kind,const juce::String& title);
    std::map<juce::AudioPluginInstance*,std::unique_ptr<juce::DocumentWindow>> fxViews23;
    void closeTrackEditor23(const juce::String& id){instrumentViews.erase(id);sampleViews23.erase(id);}
    ToolPanels settingsWindow;
    std::unique_ptr<juce::DocumentWindow> editorWindow,mixerWindow,rackWindow,browserWindow,helpWindow;
    juce::File recordingFile;
    juce::TextButton recordOptions{juce::String::fromUTF8("▾")};

    
    std::thread exportThread; std::atomic<bool> exportDone{false}; std::atomic<float> exportProgress{0}; juce::String exportError;
    void timerCallback() override;
    void projectMenu(); juce::StringArray menuRecents; juce::Array<juce::File> menuBackups; juce::String applyProject(Project,bool restore=true,bool keepEditor=false,int newPiano=-1); void closeEditors();
    void saveTo(const juce::File&,std::function<void()> after={});
    void confirmDiscard(std::function<void()>); void discardReady28(std::function<void()> next);
    friend class PianoRoll;
    friend class Arrangement;
};
}
