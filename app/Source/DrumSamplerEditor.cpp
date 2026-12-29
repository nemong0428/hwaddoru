#include "DrumSamplerEditor.h"
#include "DrumSampler.h"
#include "EditorStyle21.h"
#include "SampleBrowser.h"
#include "Studio.h"

namespace hw {
namespace {
using namespace juce;
using namespace studio_ui;
using Rect = Rectangle<int>;
String ko(const char* value) { return String::fromUTF8(value); }
// Anchor the main 4x4 bank at C2 (36), so a 16-file drop fills the
// visible pads in order. The outermost banks cover the remaining notes.
constexpr int padsPerPage = 16, bankCount = 9;
constexpr int bankFor(int n) { return (n+12)/padsPerPage; }
constexpr int firstPad(int bank) { return bank==0 ? 0 : bank*padsPerPage-12; }
constexpr int afterBank(int bank) { return bank==bankCount-1 ? 128 : firstPad(bank+1); }
constexpr int keyInBank(int bank, int offset) {
    return std::min(afterBank(bank)-1, firstPad(bank)+offset);
}
constexpr int kitFileLimit = 4 * 1024 * 1024;
bool isAudioFile(const File& f) { return f.hasFileExtension("wav;aif;aiff;flac;mp3;m4a;ogg"); }

String padTitle(const DrumPad& pad) {
    return pad.name.isNotEmpty() ? pad.name : File(pad.file).getFileNameWithoutExtension();
}

// A single file targets the pad itself. A batch walks empty pads, wrapping
// once if necessary. Never replace previously assigned sounds in a batch.
std::vector<int> destinations(const DrumPads& pads, int start, int count) {
    if (!isPositiveAndBelow(start, 128) || count < 1 || count > 128) return {};
    if (count == 1) return {start};
    std::vector<int> out;
    for (int i=0; i<128 && (int)out.size()<count; ++i) {
        const int key = (start+i)%128;
        if (!pads.count(key)) out.push_back(key);
    }
    if ((int)out.size() != count) out.clear();
    return out;
}

bool linkedSample(const String& path) {
    return File::isAbsolutePath(path) && isAudioFile(File(path));
}

// Kit presets are links. A portable relative path takes precedence when the
// preset and its samples travel together. Keep the original link as a fallback.
var presetData(const DrumPads& pads, const File& parent) {
    var data(new DynamicObject());
    auto* obj = data.getDynamicObject();
    obj->setProperty("format", "HwaddoruDrumKit");
    obj->setProperty("version", 1);
    auto rows = encodeDrumPads(pads);
    if (auto* items = rows.getArray()) {
        for (auto& row : *items) {
            const auto path = row["file"].toString();
            if (!linkedSample(path)) continue;
            const File sample(path);
            if (sample.isAChildOf(parent))
                row.getDynamicObject()->setProperty("relative", sample.getRelativePathFrom(parent).replaceCharacter('\\','/'));
        }
    }
    obj->setProperty("pads", rows);
    return data;
}

bool readPreset(var data, const File& parent, DrumPads& result) {
    if (!data.isObject() || data["format"].toString() != "HwaddoruDrumKit"
        || !data["version"].isInt() || (int)data["version"] != 1) return false;
    auto rows = data["pads"];
    auto* items = rows.getArray();
    if (!items || items->isEmpty() || items->size()>128) return false;
    for (auto& row : *items) {
        if (!row.isObject() || !row["file"].isString()) return false;
        auto path = row["file"].toString();
        const auto rel = row["relative"].toString().replaceCharacter('\\','/');
        if (rel.isNotEmpty()) {
            if (File::isAbsolutePath(rel) || rel.startsWithChar('~') || rel.containsChar(':')
                || StringArray::fromTokens(rel, "/", "").contains("..")) return false;
            const auto local = parent.getChildFile(rel);
            if (!local.isAChildOf(parent) || !isAudioFile(local)) return false;
            if (local.existsAsFile() || !linkedSample(path) || !File(path).existsAsFile())
                path = local.getFullPathName();
        }
        // The path of a sample can come from another OS. Look for it beside the kit;
        // if it is not there either, only its pad is marked.
        if (!File::isAbsolutePath(path)) {
            const auto leaf = path.replaceCharacter('\\','/').fromLastOccurrenceOf("/",false,false);
            if (leaf.isEmpty() || leaf.startsWithChar('~') || leaf.containsChar(':') || leaf == "..") return false;
            path = parent.getChildFile(leaf).getFullPathName();
        }
        if (!linkedSample(path)) return false;
        row.getDynamicObject()->setProperty("file",path);
    }
    DrumPads next;
    if (!decodeDrumPads(rows, next) || next.size() != (size_t)items->size()) return false;
    result = std::move(next);
    return true;
}

Result validatePresent(const DrumPads& pads, int& missing) {
    DrumPads present;
    missing = 0;
    for (const auto& [key,pad] : pads) {
        if (!linkedSample(pad.file) || !File(pad.file).existsAsFile()) ++missing;
        else present.emplace(key,pad);
    }
    return present.empty() ? Result::ok() : validateDrumKit(present);
}

void label(Graphics& g, String message, Rect bounds, Colour colour=ink, float height=14.f,
           Justification position=Justification::centredLeft, bool bold=false) {
    g.setFont(FontOptions(height, bold ? Font::bold : Font::plain));
    g.setColour(colour);
    g.drawText(displayText(message), bounds, position, true);
}

class DrumSamplerEditor final : public Component, public FileDragAndDropTarget,
                                public DragAndDropTarget, private ChangeListener, private Timer {
    Studio& studio;
    const String trackId;
    AudioFormatManager formats;
    AudioThumbnailCache cache{16};
    AudioThumbnail waveform{64,formats,cache};
    std::unique_ptr<FileChooser> chooser;
    File soundFolder{File::getSpecialLocation(File::userMusicDirectory)}, kitFolder{soundFolder};
    TextButton loadKit{ko("키트 열기")}, saveKit{ko("키트 저장")}, browse{ko("샘플 브라우저")},
               grid{"Step Grid  F6"}, add{ko("+ 샘플 추가")}, previous{"<"}, next{">"},
               clear{ko("비우기")}, preview{ko("미리 듣기")}, reset{ko("초기화")};
    ComboBox page, choke;
    TextEditor name;
    std::array<Slider,5> params;
    std::array<Rect,5> paramTitles;
    Rect padsArea, inspector, waveformArea, soundInfo, chokeLabel;
    int pitch=36, hover=-1, dropKey=-1, dragParam=-1;
    bool refreshing=false, active=false, unavailable=false;
    String status, waveformPath;
    int64 statusUntil=0;
    bool alert=false;
    uint64_t seen=0;
    DrumPads snapshot;
    std::set<int> missing;
    std::optional<DrumPad> dragOriginal;
    Rect padBounds(int n) const {
        const int cell=n-pageBase(), col=cell%4, row=3-cell/4;
        const int w=padsArea.getWidth()+7, h=padsArea.getHeight()+7;
        const auto x=padsArea.getX()+col*w/4, y=padsArea.getY()+row*h/4;
        return {x, y, (col+1)*w/4-col*w/4-7, (row+1)*h/4-row*h/4-7};
    }
    int pageBase() const { return firstPad(bankFor(pitch)); }
    void switchPage(int bank) {
        if (isPositiveAndBelow(bank,bankCount)) selectKey(keyInBank(bank,pitch-pageBase()),false);
    }
    int keyAt(Point<int> p) const {
        for (int i=pageBase(); i<afterBank(bankFor(pitch)); ++i)
            if (padBounds(i).contains(p)) return i;
        return -1;
    }
    int index() const {
        const auto& tracks=studio.project.tracks;
        for (size_t i=0; i<tracks.size(); ++i)
            if (tracks[i].id==trackId && tracks[i].instrument=="drumsampler") return (int)i;
        return -1;
    }
    Track* track() const {
        const auto i=index();
        return i>=0 ? &studio.project.tracks[(size_t)i] : nullptr;
    }
    bool editable(const Track* t) const {
        return t && !t->reference && t->frozenFile.isEmpty() && !studio.busy()
            && !studio.audio.isRecording() && !studio.audio.midiRecording();
    }
    Track* target() const {
        auto* t = track();
        return !refreshing && editable(t) ? t : nullptr;
    }
    const DrumPad* current() const {
        const auto it = snapshot.find(pitch);
        return it==snapshot.end() ? nullptr : &it->second;
    }
    void message(const String& text, bool warn=false) {
        status=text;
        alert=warn;
        statusUntil=Time::currentTimeMillis()+(warn?7000:4000);
        studio.showStatus(text);
        repaint();
    }
    void changeListenerCallback(ChangeBroadcaster*) override { repaint(waveformArea); }
    void refreshWave() {
        const auto* sound=current();
        const auto path=sound ? sound->file : String();
        if (path==waveformPath && !unavailable) return;
        waveformPath=path;
        waveform.clear();
        unavailable=false;
        if (path.isEmpty()) return;
        // Check bounds before JUCE allocates the background thumbnail buffers.
        if (!linkedSample(path) || !File(path).existsAsFile()) { unavailable=true; return; }
        const File file(path);
        std::unique_ptr<AudioFormatReader> reader(formats.createReaderFor(file));
        if (!reader || validateDrumSample(*reader).failed()) { unavailable=true; return; }
        waveform.setReader(reader.release(),file.hashCode64() ^ file.getLastModificationTime().toMilliseconds());
    }
    void refresh() {
        refreshing=true;
        const auto* t=track();
        active=editable(t);
        seen=studio.revision();
        const auto oldKey=pitch;
        const auto oldName=current() ? padTitle(*current()) : String();
        if (t && isPositiveAndBelow(t->grid.pitch,128)) pitch=t->grid.pitch;
        if (t && t->drumPads!=snapshot) {
            missing.clear();
            snapshot=t->drumPads;
            for (const auto& [n,pad] : snapshot)
                if (!linkedSample(pad.file) || !File(pad.file).existsAsFile()) missing.insert(n);
            page.clear(dontSendNotification);
        }
        if (!page.getNumItems()) {
            for (int i=0; i<bankCount; ++i) {
                const int low=firstPad(i), high=afterBank(i)-1;
                const auto assigned=std::distance(snapshot.lower_bound(low),snapshot.upper_bound(high));
                page.addItem(pitchName(low)+" – "+pitchName(high)+"   ("+String((int)assigned)+")",i+1);
            }
        }
        page.setSelectedId(bankFor(pitch)+1,dontSendNotification);
        previous.setEnabled(active && pageBase()>0);
        next.setEnabled(active && bankFor(pitch)<bankCount-1);
        page.setEnabled(active);
        for (auto* button : {&add,&loadKit,&browse,&grid}) button->setEnabled(active);
        saveKit.setEnabled(active && !snapshot.empty());
        refreshWave();
        const auto* pad=current();
        clear.setEnabled(active && pad);
        preview.setEnabled(active && pad && !unavailable);
        name.setEnabled(active && pad);
        reset.setEnabled(active && pad);
        choke.setEnabled(active && pad);
        for (auto& slider : params) slider.setEnabled(active && pad);
        if (oldKey!=pitch || (pad && padTitle(*pad)!=oldName) || !name.hasKeyboardFocus(true))
            name.setText(pad ? padTitle(*pad) : String(),false);
        const auto v=pad ? *pad : DrumPad{};
        choke.setSelectedId(v.choke+1,dontSendNotification);
        if (!dragOriginal || oldKey!=pitch) {
            dragOriginal.reset();
            dragParam=-1;
            const std::array<double,5> values{v.gainDb,v.pan*100.,v.tune,v.start*100.,v.end*100.};
            for (size_t i=0; i<params.size(); ++i) params[i].setValue(values[i],dontSendNotification);
        }
        add.setButtonText(pad ? ko("샘플 교체") : ko("+ 샘플 추가"));
        refreshing=false;
        repaint();
    }
    void timerCallback() override {
        const auto* t=track();
        const bool padChanged=t && isPositiveAndBelow(t->grid.pitch,128) && t->grid.pitch!=pitch;
        if (active!=editable(t) || seen!=studio.revision() ||
            (padChanged && !dragOriginal && !name.hasKeyboardFocus(true))) refresh();
        if (status.isNotEmpty() && Time::currentTimeMillis()>=statusUntil) { status.clear(); repaint(); }
    }
    void selectKey(int key, bool hear) {
        if (key<0 || key>127) return;
        if (isShowing()) grabKeyboardFocus();
        auto* t=target();
        if (!t) return;
        if (pitch!=key) { status.clear(); dragOriginal.reset(); dragParam=-1; }
        t->grid.pitch=key;
        refresh();
        if (hear && current() && !unavailable) studio.audio.preview(index(), pitch, .82f);
    }
    void showGrid() {
        auto* t=target();
        if (!t) return;
        const auto i=index();
        if (studio.selectedTrack!=i)
            studio.select(i,t->clips.empty() ? -1 : 0);
        auto& keys=t->grid.custom;
        const bool addRow=t->grid.mode==2 && t->drumPads.count(pitch)
                    && std::find(keys.begin(),keys.end(),pitch)==keys.end();
        if (t->grid.expanded!=1 || t->grid.pitch!=pitch || addRow) {
            if (addRow) keys.push_back(pitch);
            t->grid.expanded=1;
            t->grid.pitch=pitch;
            studio.gridViewChanged();
        }
        studio.openChannelRack();
    }
    void updatePad(const DrumPad& pad) {
        auto* t=target();
        if (!t) { refresh(); return; }
        const auto it=t->drumPads.find(pitch);
        // Undo, relinking or another editor may have replaced the pad before
        // the next timer tick. Never apply stale controls to the new sample.
        if (it==t->drumPads.end() || !current() || it->second!=*current()) { refresh(); return; }
        if (it->second==pad) return;
        studio.checkpoint();
        it->second=pad;
        studio.changed();
        refresh();
    }
    void commitName() {
        if (!target() || !current()) return;
        auto changed=*current();
        changed.name=name.getText().trim().substring(0,96);
        if (changed.name.isEmpty()) changed.name=File(changed.file).getFileNameWithoutExtension().substring(0,96);
        name.setText(changed.name,false);
        updatePad(changed);
    }
    void beginGesture(int i) {
        if (!target() || !current()) return;
        dragParam=i;
        dragOriginal=*current();
    }
    void constrainTrim(int i) {
        if (i!=3 && i!=4) return;
        const double a=params[3].getValue(), b=params[4].getValue();
        if (a>=b) params[(size_t)i].setValue(i==3 ? b-.01 : a+.01,dontSendNotification);
        repaint(waveformArea);
        repaint(soundInfo);
    }
    void commitParameter(int i) {
        if (!target() || !current()) { refresh(); return; }
        if (dragOriginal && *dragOriginal!=*current()) { refresh(); return; }
        auto pad=*current();
        const auto value=(float)params[(size_t)i].getValue();
        switch (i) {
            case 0: pad.gainDb=value; break;
            case 1: pad.pan=value/100.f; break;
            case 2: pad.tune=value; break;
            case 3: pad.start=jmin(value/100.f,pad.end-.0001f); break;
            case 4: pad.end=jmax(value/100.f,pad.start+.0001f); break;
            default: return;
        }
        if (pad.start<0 || pad.end>1 || pad.start>=pad.end) { refresh(); return; }
        updatePad(pad);
    }
    void finishGesture() {
        if (!dragOriginal) return;
        const auto valid=current() && *dragOriginal==*current();
        const int which=dragParam;
        dragOriginal.reset();
        dragParam=-1;
        if (valid) commitParameter(which);
        else refresh();
    }
    void clearSelected() {
        auto* t=target();
        if (!t || !t->drumPads.count(pitch)) return;
        studio.checkpoint();
        t->drumPads.erase(pitch);
        t->grid.names.erase(pitch);
        studio.changed(true);
        refresh();
        message(ko("패드를 비웠습니다. MIDI 음표와 원본 파일은 그대로 남습니다."));
    }
    void assign(const Array<File>& files, int key) {
        auto* t=target();
        if (!t || files.isEmpty()) return;
        const auto slots=destinations(t->drumPads,key,files.size());
        if (slots.empty()) { message(ko("빈 패드가 부족합니다. 파일 수를 줄여 주세요."),true); return; }
        auto pads=t->drumPads;
        for (int i=0; i<files.size(); ++i) {
            const auto& f=files.getReference(i);
            if (!isAudioFile(f) || !f.existsAsFile()) {
                message(ko("오디오 파일을 확인하세요.  ")+f.getFileName(),true);
                return;
            }
            auto& pad=pads[slots[(size_t)i]];
            const bool relink=pad.file.isNotEmpty() && !File(pad.file).existsAsFile();
            pad.file=f.getFullPathName();
            if (!relink || pad.name.isEmpty()) pad.name=f.getFileNameWithoutExtension().substring(0,96);
        }
        int missingCount=0;
        if (auto result=validatePresent(pads,missingCount); result.failed()) {
            message(result.getErrorMessage(),true);
            return;
        }
        studio.checkpoint();
        t->drumPads=std::move(pads);
        for (auto n:slots) {
            t->grid.names.erase(n);
            if (t->grid.mode==2 && std::find(t->grid.custom.begin(),t->grid.custom.end(),n)==t->grid.custom.end())
                t->grid.custom.push_back(n);
        }
        t->grid.pitch=slots.front();
        t->grid.expanded=1;
        soundFolder=files.getFirst().getParentDirectory();
        studio.changed(true);
        waveformPath.clear();
        refresh();
        message(String(files.size())+ko("개 샘플을 배정했습니다. 패드를 누르면 소리가 납니다."));
    }

    void savePreset(File file) {
        if (!target() || snapshot.empty()) return;
        if (!file.hasFileExtension("hwkit")) {
            file=file.getSiblingFile(file.getFileName()+".hwkit");
            // The native overwrite prompt was for the unmodified path.
            if (file.exists()) { message(ko("같은 이름의 .hwkit 파일이 있습니다. 다른 이름을 선택하세요."),true); return; }
        }
        if (file.isSymbolicLink() || file.isDirectory()) { message(ko("저장할 파일을 확인하세요."),true); return; }
        const auto text=JSON::toString(presetData(snapshot,file.getParentDirectory()));
        TemporaryFile tmp(file);
        if (text.getNumBytesAsUTF8()>kitFileLimit || !tmp.getFile().replaceWithText(text)
            || !tmp.overwriteTargetFileWithTemporary()) {
            message(ko("키트를 저장할 수 없습니다. 폴더 권한과 디스크 공간을 확인하세요."),true);
            return;
        }
        kitFolder=file.getParentDirectory();
        message(ko("키트를 저장했습니다. 원본 샘플 파일과 함께 보관하세요."));
    }
    void readKit(const File& file) {
        auto* t=target();
        if (!t) return;
        DrumPads loaded;
        if (!file.hasFileExtension("hwkit") || !file.existsAsFile() || file.getSize()>kitFileLimit
            || !readPreset(parseJSON(file.loadFileAsString()),file.getParentDirectory(),loaded)) {
            message(ko("올바른 화또루 드럼 키트(.hwkit)를 선택하세요."),true);
            return;
        }
        int absent=0;
        if (auto result=validatePresent(loaded,absent); result.failed()) {
            message(result.getErrorMessage(),true);
            return;
        }
        studio.checkpoint();
        t->drumPads=std::move(loaded);
        t->grid={};
        t->grid.expanded=1;
        t->grid.pitch=t->drumPads.begin()->first;
        kitFolder=file.getParentDirectory();
        studio.changed(true);
        waveformPath.clear();
        refresh();
        if (absent) message(ko("샘플 ")+String(absent)+ko("개를 찾지 못했습니다. 표시된 패드에서 파일을 교체하세요."),true);
        else message(file.getFileNameWithoutExtension()+ko(" 키트를 불러왔습니다."));
    }
    enum class Dialog { files, open, save };
    void choose(Dialog what) {
        const auto* t=target();
        if (!t) return;
        const bool files=what==Dialog::files, save=what==Dialog::save;
        const String title=files ? ko("드럼 샘플 선택 · 여러 파일은 빈 패드에 차례로 배정") :
                                   save ? ko("드럼 키트 저장 · 원본 샘플 경로를 저장합니다") : ko("드럼 키트 열기");
        auto location=files ? soundFolder : kitFolder;
        if (!location.isDirectory()) location=File::getSpecialLocation(File::userHomeDirectory);
        if (save) location=location.getChildFile(File::createLegalFileName(t->name).substring(0,90)+".hwkit");
        chooser=std::make_unique<FileChooser>(title,location,files ?
           #if JUCE_WINDOWS
            "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"
           #else
            "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a"
           #endif
            : "*.hwkit");
        const auto flags=FileBrowserComponent::canSelectFiles |
            (save ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting
                  : FileBrowserComponent::openMode) |
            (files ? FileBrowserComponent::canSelectMultipleItems : 0);
        chooser->launchAsync(flags,[safe=Component::SafePointer<DrumSamplerEditor>(this),what,key=pitch,
                                    before=t->drumPads](const FileChooser& dialog) {
            if (!safe || dialog.getResults().isEmpty()) return;
            auto* now=safe->target();
            if (!now || now->drumPads!=before) {
                safe->message(ko("키트가 변경되었습니다. 파일을 다시 선택하세요."),true);
                return;
            }
            if (what==Dialog::files) safe->assign(dialog.getResults(),key);
            else if (what==Dialog::save) safe->savePreset(dialog.getResult());
            else safe->readKit(dialog.getResult());
        });
    }
    void configure(int id, const char* controlID, double lo, double hi, double step, double initial,
                   const char* suffix, const char* tip) {
        auto& s=params[(size_t)id];
        addAndMakeVisible(s);
        s.setComponentID(controlID);
        s.setSliderStyle(Slider::LinearHorizontal);
        s.setRange(lo,hi,step);
        s.setDoubleClickReturnValue(true,initial);
        s.setTextBoxStyle(Slider::TextBoxRight,false,78,25);
        s.setTextValueSuffix(suffix);
        s.setScrollWheelEnabled(false);
        s.setTooltip(ko(tip));
        editor21::style(s);
        s.onDragStart=[this,id]{ beginGesture(id); };
        s.onValueChange=[this,id]{
            if (refreshing) return;
            constrainTrim(id);
            if (!dragOriginal) commitParameter(id);
        };
        s.onDragEnd=[this]{ finishGesture(); };
    }
    void setDrop(int key) {
        if (dropKey!=key) { dropKey=key; repaint(padsArea); }
    }
    bool isInterestedInFileDrag(const StringArray& files) override {
        if (!target() || files.isEmpty() || files.size()>128) return false;
        if (files.size()==1 && File(files[0]).hasFileExtension("hwkit")) return true;
        for (const auto& path : files) if (!isAudioFile(File(path))) return false;
        return true;
    }
    void fileDragMove(const StringArray&,int x,int y) override { setDrop(keyAt({x,y})); }
    void fileDragExit(const StringArray&) override { setDrop(-1); }
    void filesDropped(const StringArray& paths,int x,int y) override {
        setDrop(-1);
        if (!isInterestedInFileDrag(paths)) return;
        if (paths.size()==1 && File(paths[0]).hasFileExtension("hwkit")) { readKit(File(paths[0])); return; }
        const int key=keyAt({x,y});
        Array<File> files;
        for (const auto& path:paths) files.add(File(path));
        assign(files,key<0 ? pitch : key);
    }
    bool isInterestedInDragSource(const DragAndDropTarget::SourceDetails& source) override {
        return target() && sampleFileFromDrag(source)!=File();
    }
    void itemDragMove(const DragAndDropTarget::SourceDetails& source) override { setDrop(keyAt(source.localPosition)); }
    void itemDragExit(const DragAndDropTarget::SourceDetails&) override { setDrop(-1); }
    void itemDropped(const DragAndDropTarget::SourceDetails& source) override {
        setDrop(-1);
        const auto file=sampleFileFromDrag(source);
        const auto key=keyAt(source.localPosition);
        if (file!=File()) assign({file},key<0 ? pitch : key);
    }
    void mouseMove(const MouseEvent& event) override {
        const auto key=keyAt(event.getPosition());
        if (hover!=key) { hover=key; repaint(padsArea); }
        setMouseCursor(waveformArea.contains(event.getPosition()) && current() && !unavailable
                       ? MouseCursor::LeftRightResizeCursor : key>=0 ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
    }
    void mouseExit(const MouseEvent&) override { hover=-1; repaint(padsArea); }
    double waveFraction(int x) const {
        return jlimit(0.,1.,(x-waveformArea.getX()-5.)/jmax(1,waveformArea.getWidth()-10));
    }
    void mouseDown(const MouseEvent& e) override {
        if (!target()) return;
        const auto key=keyAt(e.getPosition());
        if (key>=0) {
            selectKey(key,!e.mods.isPopupMenu());
            if (e.mods.isPopupMenu() || (!current() && e.getNumberOfClicks()==2)) choose(Dialog::files);
        } else if (waveformArea.contains(e.getPosition()) && current() && !unavailable) {
            if (e.mods.isPopupMenu()) {
                auto p=*current();
                p.start=0; p.end=1;
                updatePad(p);
                return;
            }
            const auto rel=waveFraction(e.x)*100.;
            beginGesture(std::abs(rel-params[3].getValue())<=std::abs(rel-params[4].getValue()) ? 3 : 4);
            mouseDrag(e);
        }
    }
    void mouseDrag(const MouseEvent& e) override {
        if (!dragOriginal || dragParam<3) return;
        params[(size_t)dragParam].setValue(waveFraction(e.x)*100.,sendNotificationSync);
    }
    void mouseUp(const MouseEvent&) override { finishGesture(); }
    bool keyPressed(const KeyPress& key) override {
        if (name.hasKeyboardFocus(true)) return false;
        if (key.getModifiers().isCommandDown() && key.getKeyCode()=='Z') {
            if (key.getModifiers().isShiftDown()) studio.redo(); else studio.undo();
            return true;
        }
        if (key.getModifiers().isCommandDown() && key.getKeyCode()=='Y') { studio.redo(); return true; }
        if (key==KeyPress::F6Key) { showGrid(); return true; }
        if (key==KeyPress::spaceKey) { studio.togglePlayback(); return true; }
        if (key==KeyPress::returnKey) { selectKey(pitch,true); return true; }
        if (key==KeyPress::backspaceKey || key==KeyPress::deleteKey) { clearSelected(); return true; }
        int delta=0;
        if (key==KeyPress::leftKey) delta=-1;
        if (key==KeyPress::rightKey) delta=1;
        if (key==KeyPress::upKey) delta=4;
        if (key==KeyPress::downKey) delta=-4;
        if (!delta) return false;
        selectKey(jlimit(0,127,pitch+delta),true);
        return true;
    }

public:
    DrumSamplerEditor(Studio& parent, String id) : studio(parent), trackId(std::move(id)) {
        setComponentID("drumSampler");
        setWantsKeyboardFocus(true);
        setOpaque(true);
        formats.registerBasicFormats();
        waveform.addChangeListener(this);
        for (auto* b:{&loadKit,&saveKit,&browse,&grid,&add,&previous,&next,&clear,&preview,&reset}) {
            addAndMakeVisible(b);
            b->setWantsKeyboardFocus(false);
        }
        for (auto* b:{&page,&choke}) {
            addAndMakeVisible(b);
            editor21::style(*b);
            b->setScrollWheelEnabled(false);
        }
        for (auto* b:{&add,&grid}) {
            b->setColour(TextButton::buttonColourId,accent);
            b->setColour(TextButton::textColourOffId,bg);
        }
        loadKit.setComponentID("drumOpen");
        saveKit.setComponentID("drumSave");
        add.setComponentID("drumImport");
        preview.setComponentID("drumPreview");
        grid.setComponentID("drumGrid");
        clear.setComponentID("drumClear");
        browse.setComponentID("drumBrowser");
        page.setComponentID("drumBank");
        choke.setComponentID("drumChoke");
        add.setTooltip(ko("파일 하나는 선택한 패드에, 여러 개는 빈 패드에 배정합니다."));
        grid.setTooltip(ko("이 악기의 패드를 Step Grid에서 펼쳐 편집합니다.  F6"));
        browse.setTooltip(ko("샘플 브라우저의 파일을 이 창의 패드로 끌어 놓으세요."));
        saveKit.setTooltip(ko("키트 설정과 원본 샘플 경로를 .hwkit 파일에 저장합니다."));
        clear.setTooltip(ko("패드에서 샘플을 해제합니다. 원본과 MIDI 음표는 유지됩니다."));
        preview.setTooltip(ko("현재 패드를 재생합니다.  Enter"));
        reset.setTooltip(ko("현재 패드의 음량, 팬, 음정, 재생 범위와 초크 설정을 초기화합니다."));
        page.setTitle(ko("MIDI 건반 범위"));
        choke.setTitle(ko("초크 그룹"));
        choke.setTooltip(ko("같은 그룹의 다른 소리를 끊습니다. 열린 하이햇과 닫힌 하이햇에 같은 번호를 지정하세요."));
        choke.addItem(ko("없음"),1);
        for (int i=1;i<=16;++i) choke.addItem(String(i),i+1);
        choke.onChange=[this]{
            if (target() && current() && choke.getSelectedId()>0) {
                auto p=*current();
                p.choke=choke.getSelectedId()-1;
                updatePad(p);
            }
        };
        page.onChange=[this]{
            if (!target() || !page.getSelectedId()) return;
            switchPage(page.getSelectedId()-1);
        };
        loadKit.onClick=[this]{ choose(Dialog::open); };
        saveKit.onClick=[this]{ choose(Dialog::save); };
        browse.onClick=[this]{ studio.openSampleBrowser(); };
        grid.onClick=[this]{ showGrid(); };
        add.onClick=[this]{ choose(Dialog::files); };
        previous.onClick=[this]{ switchPage(bankFor(pitch)-1); };
        next.onClick=[this]{ switchPage(bankFor(pitch)+1); };
        clear.onClick=[this]{ clearSelected(); };
        preview.onClick=[this]{ selectKey(pitch,true); };
        reset.onClick=[this]{
            if (!current()) return;
            DrumPad p;
            p.file=current()->file; p.name=current()->name;
            updatePad(p);
        };
        addAndMakeVisible(name);
        name.setComponentID("drumName");
        name.setTitle(ko("패드 이름"));
        name.setInputRestrictions(96);
        name.setTextToShowWhenEmpty(ko("패드 이름"),editor21::secondary);
        name.onFocusLost=[this]{ commitName(); };
        name.onReturnKey=[this]{ grabKeyboardFocus(); };
        name.onEscapeKey=[this]{
            name.setText(current() ? padTitle(*current()) : String(),false);
            grabKeyboardFocus();
        };
        editor21::style(name);
        configure(0,"drumGain",-60,12,.1,0," dB","패드 음량 (dB)");
        configure(1,"drumPan",-100,100,1,0,"","왼쪽 -100 · 가운데 0 · 오른쪽 100");
        configure(2,"drumTune",-24,24,.1,0," st","반음 단위로 음정 조절");
        configure(3,"drumStart",0,99.99,.01,0," %","원본에서 재생을 시작할 위치");
        configure(4,"drumEnd",.01,100,.01,100," %","원본에서 재생을 마칠 위치");
        setSize(980,614);
        refresh();
        startTimerHz(12);
    }
    ~DrumSamplerEditor() override {
        stopTimer();
        chooser.reset();
        waveform.removeChangeListener(this);
        name.onFocusLost=nullptr;
    }
    void resized() override {
        const int w=getWidth(), h=getHeight();
        const int split=jlimit(335,jmax(335,w-394),roundToInt(w*.505));
        grid.setBounds(w-146,13,130,32);
        browse.setBounds(w-287,13,130,32);
        saveKit.setBounds(w-389,13,90,32);
        loadKit.setBounds(w-488,13,90,32);
        previous.setBounds(16,73,32,31);
        page.setBounds(54,73,170,31);
        next.setBounds(230,73,32,31);
        padsArea={16,116,split-30,h-177};
        inspector={split,68,w-split-16,h-129};
        auto area=inspector.reduced(14,12);
        auto top=area.removeFromTop(31);
        clear.setBounds(top.removeFromRight(68));
        top.removeFromRight(8);
        name.setBounds(top.withTrimmedLeft(60));
        area.removeFromTop(29);
        auto footer=area.removeFromBottom(31);
        add.setBounds(footer.removeFromLeft(108));
        footer.removeFromLeft(8);
        preview.setBounds(footer.removeFromLeft(98));
        reset.setBounds(footer.removeFromRight(80));
        area.removeFromBottom(8);
        auto chokeRow=area.removeFromBottom(30);
        chokeLabel=chokeRow.removeFromLeft(84);
        choke.setBounds(chokeRow.removeFromLeft(92));
        const int rowHeight=jlimit(29,46,(h-250)/8);
        for (int i=4; i>=0; --i) {
            auto row=area.removeFromBottom(rowHeight);
            paramTitles[(size_t)i]=row.removeFromLeft(76);
            params[(size_t)i].setBounds(row);
        }
        soundInfo=area.removeFromBottom(24);
        waveformArea=area;
    }
    void paint(Graphics& g) override {
        g.fillAll(editor21::base);
        const int w=getWidth(), h=getHeight();
        const auto* t=track();
        const Colour tint=t ? displayTrackColour(t->colour) : accent;
        const auto* pad=current();
        const auto secondary=editor21::secondary;
        g.setColour(editor21::surface);
        g.fillRect(0,0,w,57);
        g.fillRoundedRectangle(inspector.toFloat(),5);
        for (int i=0; i<9; ++i) {
            g.setColour(i==4 ? ink : tint);
            g.fillRect(18+8*(i%3),18+8*(i/3),6,6);
        }
        label(g,t ? t->name : ko("드럼 샘플러"),{51,10,w-550,38},ink,17,Justification::centredLeft,true);
        label(g,String((int)snapshot.size())+" / 128",{264,73,inspector.getX()-278,31},
              secondary,13,Justification::centredRight);
        for (int i=pageBase(); i<afterBank(bankFor(pitch)); ++i) {
            const auto rect=padBounds(i);
            const auto found=snapshot.find(i);
            const bool loaded=found!=snapshot.end(), selected=i==pitch, absent=missing.count(i)>0;
            const Colour colour=absent ? warning : tint;
            auto fill=loaded ? editor21::field.interpolatedWith(colour,.12f) : editor21::surface;
            if (selected || i==dropKey) fill=editor21::field.interpolatedWith(colour,.24f);
            if (i==hover) fill=fill.brighter(.09f);
            g.setColour(fill);
            g.fillRoundedRectangle(rect.toFloat(),4);
            g.setColour(i==dropKey ? ink : selected ? colour : editor21::divider);
            g.drawRoundedRectangle(rect.toFloat().reduced(1.f),4,(selected || i==dropKey) ? 2.f : 1.f);
            const int padHeight=rect.getHeight();
            auto header=rect.reduced(8,5).removeFromTop(20);
            label(g,pitchName(i),header,selected || loaded ? colour : secondary,14);
            label(g,String(i),header,secondary,13,Justification::centredRight);
            auto centre=rect.reduced(7,0).withTrimmedTop(16);
            if (!loaded) {
                const int x=centre.getCentreX(),y=centre.getCentreY();
                g.setColour(selected ? tint : editor21::divider.brighter(.35f));
                g.fillRect(x-5,y-1,11,2);
                g.fillRect(x-1,y-5,2,11);
            } else {
                label(g,padTitle(found->second),centre,ink,14,Justification::centred,true);
                if (absent && padHeight>=69)
                    label(g,ko("파일 없음"),rect.reduced(8,5).removeFromBottom(16),warning,13,Justification::centred);
                else {
                    g.setColour(colour);
                    g.fillRect(rect.getX()+9,rect.getBottom()-8,rect.getWidth()-18,3);
                }
            }
        }
        label(g,pitchName(pitch),{inspector.getX()+14,name.getY(),58,name.getHeight()},accent,17,
              Justification::centredLeft,true);
        if(pad)label(g,File(pad->file).getFileName(),{waveformArea.getX(),name.getBottom(),waveformArea.getWidth(),29},
                     unavailable ? warning : secondary,13);
        g.setColour(editor21::inset);
        g.fillRoundedRectangle(waveformArea.toFloat(),3);
        auto wave=waveformArea.reduced(5,4);
        const auto duration=waveform.getTotalLength();
        if (!pad || unavailable || !(duration>0)) {
            label(g,unavailable ? ko("파일을 찾거나 읽을 수 없습니다. 샘플을 교체하세요.") :
                     pad ? ko("파형 읽는 중") : ko("샘플을 여기에 드롭"),
                  wave,unavailable ? warning : secondary,14,Justification::centred);
        } else {
            const auto a=params[3].getValue()/100., b=params[4].getValue()/100.;
            const int left=wave.getX()+roundToInt(a*wave.getWidth());
            const int right=wave.getX()+roundToInt(b*wave.getWidth());
            g.setColour(tint.withAlpha(.12f));
            g.fillRect(left,wave.getY(),jmax(1,right-left),wave.getHeight());
            g.setColour(tint);
            waveform.drawChannels(g,wave.reduced(0,4),0,duration,1.f);
            g.setColour(editor21::inset.withAlpha(.75f));
            g.fillRect(wave.withRight(left));
            g.fillRect(wave.withLeft(right));
            g.setColour(ink);
            g.fillRect(left-1,wave.getY(),2,wave.getHeight());
            g.fillRect(right-1,wave.getY(),2,wave.getHeight());
            g.fillRect(left-2,wave.getY(),6,6);
            g.fillRect(right-4,wave.getBottom()-6,6,6);
            label(g,String(a*duration,3)+" – "+String(b*duration,3)+" s",soundInfo,secondary,13);
            label(g,ko("드래그로 구간 지정"),soundInfo,secondary,13,Justification::centredRight);
        }
        constexpr const char* titles[]={"음량","팬","음정","시작","끝"};
        for (size_t i=0;i<params.size();++i)
            label(g,ko(titles[i]),paramTitles[i],pad ? ink : secondary);
        label(g,ko("초크 그룹"),chokeLabel,pad ? ink : secondary);
        label(g,ko("같은 그룹의 소리 끊기"),chokeLabel.withLeft(choke.getRight()+10).withRight(w-30),secondary,13);
        g.setColour(editor21::divider);
        g.drawHorizontalLine(h-46,16.f,(float)w-16);
        String footer;
        bool warn=false;
        if (!active) { footer=ko("지금은 키트를 편집할 수 없습니다."); warn=true; }
        else if (status.isNotEmpty()) { footer=status; warn=alert; }
        else if (!missing.empty()) { footer=ko("누락된 파일 ")+String((int)missing.size())+ko("개   ·   해당 패드에서 샘플을 교체하세요."); warn=true; }
        else if (dropKey>=0) footer=pitchName(dropKey)+ko(" 패드에 놓으세요. 여러 파일은 빈 패드에만 배정됩니다.");
        label(g,footer,{16,h-44,w-32,40},warn ? warning : secondary);
    }
};
} // anonymous namespace

juce::Component* makeDrumSamplerEditor(Studio& studio, juce::String trackId) {
    return new DrumSamplerEditor(studio,std::move(trackId));
}

bool verifyDrumSamplerEditor() {
    using namespace juce;
    TemporaryFile temp(".wav");
    const auto base=temp.getFile().getParentDirectory();
    DrumPad pad;
    pad.name=String::fromUTF8("킥");
    pad.file=temp.getFile().getFullPathName();
    pad.tune=1.5f; pad.choke=4; pad.start=.125f; pad.end=.875f;
    const DrumPads pads{{36,pad},{38,pad}};
    if (firstPad(bankFor(36))!=36 || afterBank(bankFor(36))!=52) return false;
    for (int i=0; i<128; ++i) {
        const int bank=bankFor(i);
        if (bank<0 || bank>=bankCount || i<firstPad(bank) || i>=afterBank(bank)
            || keyInBank(bank,i-firstPad(bank))!=i || bankFor(keyInBank(bank,15))!=bank) return false;
    }
    if (destinations(pads,36,1)!=std::vector<int>{36}
        || destinations(pads,36,3)!=std::vector<int>{37,39,40}
        || destinations(pads,127,2)!=std::vector<int>{127,0}
        || !destinations(pads,36,127).empty() || !destinations(pads,128,1).empty()) return false;
    const auto json=JSON::toString(presetData(pads,base));
    DrumPads decoded;
    if (!readPreset(JSON::parse(json),base,decoded) || decoded!=pads) return false;
    // Simulate moving a preset with the samples inside its own directory.
    const auto other=base.getChildFile(Uuid().toString());
    if (!readPreset(JSON::parse(json),other,decoded)
        || decoded.at(36).file!=other.getChildFile(temp.getFile().getFileName()).getFullPathName()) return false;
    auto broken=JSON::parse(json);
    auto* first=broken["pads"][0].getDynamicObject();
    first->setProperty("relative","../bad.wav");
    if (readPreset(broken,base,decoded)) return false;
    first->setProperty("relative","");
    first->setProperty("file",base.getChildFile("file.txt").getFullPathName());
    if (readPreset(broken,base,decoded)) return false;
    first->setProperty("file",pad.file);
    first->setProperty("pitch",38);
    if (readPreset(broken,base,decoded)) return false;
    // A kit from the other OS opens with the unknown sample beside it.
    broken=JSON::parse(json);
    first=broken["pads"][0].getDynamicObject();
    first->removeProperty("relative");
   #if JUCE_WINDOWS
    first->setProperty("file","~/Samples/kick.wav");
   #else
    first->setProperty("file","C:\\Samples\\kick.wav");
   #endif
    if (!readPreset(broken,base,decoded) || decoded.at(36).file!=base.getChildFile("kick.wav").getFullPathName()
        || decoded.at(38)!=pad) return false;
    // Deep nesting is refused, not followed.
    if (!parseJSON(String::repeatedString("[",200000)).isVoid()) return false;
    return true;
}
} // namespace hw
