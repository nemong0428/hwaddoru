#include "EditorStyle21.h"
#include "InstrumentLabel.h"
#include "ChannelRack.h"
#include "SampleLibrary.h"
#include "Studio.h"
#include <array>
#include <map>

namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;

String ko(const char* text) { return String::fromUTF8(text); }

constexpr double tolerance = 1.e-7;
constexpr double minLength = .01;

struct Bar {
    double start, end, step;
    int count;
    // Restart the step grid at each bar line, even after a short measure or
    // meter change. The last cell in a bar can be shorter than the others.
    struct Measure { double at; int first, denominator; };
    std::vector<Measure> measures;
    const Measure& measure(int column) const {
        auto it=std::upper_bound(measures.begin(),measures.end(),column,
                                 [](int x,const Measure& m){return x<m.first;});
        return it==measures.begin()?measures.front():*std::prev(it);
    }
    double beat(int column) const {
        if(column>=count)return end;
        if(measures.empty())return start+column*step;
        const auto& m=measure(column);
        return m.at+(column-m.first)*step;
    }
    int cellAt(double value) const {
        auto it=std::upper_bound(measures.begin(),measures.end(),value+tolerance,
                                 [](double b,const Measure& m){return b<m.at;});
        const auto m=it==measures.begin()?Measure{start,0,4}:*std::prev(it);
        return jlimit(0,count-1,m.first+(int)std::floor((value-m.at+tolerance)/step));
    }
};

Bar barGrid(const Project& project, int number, double step, int bars=1) {
    const double start=jmin(65536.,project.beatForBar(number-1));
    Bar result{start,start,step,0,{}};
    for(int i=0;i<bars && result.end<65536.;++i){
        const double at=result.end;
        const double end=jmin(65536.,project.beatForBar(number+i));
        if(end<=at)break;
        result.measures.push_back({at,result.count,project.meterAt(at).denominator});
        result.count+=jmax(1,(int)std::ceil((end-at)/step-tolerance));
        result.end=end;
    }
    if(result.measures.empty()) {
        result.measures.push_back({start,0,4});
        result.count=1;
    }
    return result;
}

int targetPart(const Track& track, double beat, int preferred) {
    auto contains = [beat](const Clip& c) {
        return c.start <= beat + tolerance && c.start + c.length > beat + tolerance;
    };
    if (isPositiveAndBelow(preferred, (int)track.clips.size()) && contains(track.clips[(size_t)preferred]))
        return preferred;
    for (int i = 0; i < (int)track.clips.size(); ++i)
        if (contains(track.clips[(size_t)i]))
            return i;
    return -1;
}

struct Hit {
    int part = -1, note = -1;
    float strength = 0;
    bool offGrid = false, muted = false;
    int probability = 100;
};

// Only an exact note onset belongs to a step. Nearby performance timing and
// notes of other pitches are never quantized or erased implicitly.
std::vector<Hit> mapSteps(const Track& track, const Bar& bar, int pitch, int preferred) {
    std::vector<Hit> cells((size_t)bar.count);
    // Visit only each clip's visible range instead of looking through all
    // clips separately for each step in a large multi-bar grid.
    for (int i = 0; i < (int)track.clips.size(); ++i) {
        const auto& c=track.clips[(size_t)i];
        if(c.start>=bar.end||c.start+c.length<=bar.start)continue;
        const int first=bar.cellAt(jmax(c.start,bar.start));
        for(int step=first;step<bar.count;++step){
            const double beat=bar.beat(step);
            if(beat+tolerance>=c.start+c.length)break;
            if(beat+tolerance<c.start)continue;
            auto& cell=cells[(size_t)step];
            if(cell.part<0||i==preferred)cell.part=i;
        }
    }
    for (int i = 0; i < (int)track.clips.size(); ++i) {
        const auto& c = track.clips[(size_t)i];
        if (c.start >= bar.end || c.start + c.length <= bar.start)
            continue;
        for (int n = 0; n < (int)c.notes.size(); ++n) {
            const auto& note = c.notes[(size_t)n];
            if (note.pitch != pitch)
                continue;
            const double beat = c.start + note.start;
            if (beat < bar.start - tolerance || beat >= bar.end - tolerance)
                continue;
            const int index = bar.cellAt(beat);
            auto& cell = cells[(size_t)index];
            if (cell.part != i || std::abs(beat - bar.beat(index)) > tolerance) {
                cell.offGrid = true;
                continue;
            }
            if (cell.note >= 0) cell.offGrid = true;
            cell.note = n;
            cell.strength = note.velocity;
            cell.probability = note.probability;
            cell.muted = note.muted;
        }
    }
    return cells;
}

int createPartInGap(Track& track, const Bar& bar, double beat) {
    if (track.clips.size() >= 2048)
        return -1;
    double start = bar.start, end = bar.end;
    for (const auto& c : track.clips) {
        if (c.start + c.length <= beat + tolerance)
            start = jmax(start, c.start + c.length);
        else if (c.start > beat)
            end = jmin(end, c.start);
        else
            return -1;
    }
    if (start > 65532 || end - beat < minLength - tolerance)
        return -1;
    Clip part;
    part.name = track.name + " " + String(track.clips.size() + 1).paddedLeft('0', 2);
    part.start = start;
    part.length = end - start;
    track.clips.push_back(std::move(part));
    return (int)track.clips.size() - 1;
}

enum class Action { none, paint, erase, accent, velocity, select };

bool writeStep(Clip& part, const Hit& hit, double beat, double step, int pitch, Action action, float velocity) {
    if (hit.note >= 0) {
        if (hit.note >= (int)part.notes.size()) return false;
        auto& note = part.notes[(size_t)hit.note];
        if (note.pitch != pitch || std::abs(part.start + note.start - beat) > tolerance) return false;
        if (action == Action::erase)
            part.notes.erase(part.notes.begin() + hit.note);
        else if (action == Action::velocity || action == Action::accent)
            note.velocity = velocity;
        else
            return false;
        return true;
    }
    if (action != Action::paint && action != Action::accent)
        return false;
    const double local = jmax(0., beat - part.start);
    const double length = jmin(step * .85, part.length - local);
    if (length < minLength - tolerance)
        return false;
    part.notes.push_back({local, length, pitch, velocity});
    return true;
}

bool drumKit(const Track& t) { return t.instrument == "gm" && t.midiChannel == 10; }

String drumName(int pitch) {
    static constexpr const char* names[]{
        "Acoustic Kick", "Kick", "Side Stick", "Snare", "Clap", "Electric Snare", "Floor Tom L",
        "Closed Hat", "Floor Tom H", "Pedal Hat", "Low Tom", "Open Hat", "Mid Tom L", "Mid Tom H",
        "Crash 1", "High Tom", "Ride 1", "China", "Ride Bell", "Tambourine", "Splash", "Cowbell",
        "Crash 2", "Vibraslap", "Ride 2", "Bongo H", "Bongo L", "Mute Conga", "Open Conga", "Low Conga",
        "Timbale H", "Timbale L", "Agogo H", "Agogo L", "Cabasa", "Maracas", "Short Whistle", "Long Whistle",
        "Short Guiro", "Long Guiro", "Claves", "Woodblock H", "Woodblock L", "Mute Cuica", "Open Cuica",
        "Mute Triangle", "Open Triangle"};
    return isPositiveAndBelow(pitch - 35, (int)std::size(names)) ? String(names[pitch - 35]) : pitchName(pitch);
}

struct Row {
    String trackId;
    int pitch = 60;
    bool operator==(const Row&) const = default;
};

struct StepCopy {
    int width = 0;
    double grid = 0;
    std::vector<std::pair<int, Note>> notes;
    bool fits(const Bar& bar, int first) const {
        return !notes.empty() && grid == bar.step && first >= 0 && first + width <= bar.count;
    }
};

StepCopy copyRange(const Track& track, const Bar& bar, int pitch, int preferred, Range<int> range,
                   const std::set<int>& only = {}) {
    StepCopy copy;
    if (range.isEmpty() || range.getStart() < 0 || range.getEnd() > bar.count) return copy;
    copy.width = range.getLength();
    copy.grid = bar.step;
    const auto cells = mapSteps(track, bar, pitch, preferred);
    for (int i = range.getStart(); i < range.getEnd(); ++i) {
        if (!only.empty() && !only.contains(i)) continue;
        const auto& cell = cells[(size_t)i];
        if (cell.note >= 0 && !cell.offGrid)
            copy.notes.emplace_back(i - range.getStart(), track.clips[(size_t)cell.part].notes[(size_t)cell.note]);
    }
    return copy;
}

// A paste can affect several linked parts. Check all copies for same-pitch
// collisions, including long notes whose onsets are outside the visible bar.
struct Occupied {
    std::map<double, double> spans;
    bool overlaps(double a, double b) const {
        auto it = spans.lower_bound(b - tolerance);
        return it != spans.begin() && std::prev(it)->second > a + tolerance;
    }
    void add(double a, double b) {
        auto it = spans.lower_bound(a);
        if (it != spans.begin() && std::prev(it)->second >= a) --it;
        while (it != spans.end() && it->first <= b) {
            a = jmin(a, it->first);
            b = jmax(b, it->second);
            it = spans.erase(it);
        }
        spans.emplace_hint(it, a, b);
    }
};

// Edit only a scratch copy of the destination clips. A rejected operation
// must not create an empty clip, detach links, or consume an undo checkpoint.
struct StepEdit {
    int part = -1, count = 0;
    bool limit = false;
    std::set<int> inserted;
    int added = 0;
};

enum class Bulk { erase, paste, velocity, offset, probability, mute };

bool changeValue(Note& n, Bulk op, int value){
    const Note old=n;
    if(op==Bulk::velocity) n.velocity=jlimit(1,127,value)/127.f;
    if(op==Bulk::offset) n.velocity=jlimit(1,127,roundToInt(n.velocity*127)+value)/127.f;
    if(op==Bulk::probability)n.probability=jlimit(1,100,value);
    if(op==Bulk::mute)n.muted=value!=0;
    return old!=n;
}

StepEdit editSteps(Track& draft, const Bar& bar, int pitch, int preferred, Range<int> range,
                   const StepCopy* copy, int budget, const std::set<int>& only = {},
                   Bulk operation=Bulk::erase, int value=0) {
    if (draft.frozenFile.isNotEmpty() || range.isEmpty() || range.getStart() < 0 || range.getEnd() > bar.count)
        return {};
    if (copy && (!copy->fits(bar, range.getStart()) || range.getLength() != copy->width)) return {};
    const auto cells = mapSteps(draft, bar, pitch, preferred);
    std::map<String, std::vector<int>> links;
    Occupied busy;
    for (int i = 0; i < (int)draft.clips.size(); ++i) {
        const auto& part = draft.clips[(size_t)i];
        if (part.patternId.isNotEmpty()) links[part.patternId].push_back(i);
        if (copy)
            for (const auto& n : part.notes)
                if (n.pitch == pitch) busy.add(part.start + n.start, part.start + n.start + n.length);
    }
    auto siblings = [&](int part) {
        const auto& id = draft.clips[(size_t)part].patternId;
        return id.isEmpty() ? std::vector<int>{part} : links.at(id);
    };
    StepEdit result;
    if (!copy) {
        // Two selected linked instances may address the same note. Resolve
        // all indices first, then compact each clip in one stable pass.
        std::map<int, std::set<int>> matches;
        std::set<std::pair<int,int>> seen;
        for (int i = range.getStart(); i < range.getEnd(); ++i) {
            if (!only.empty() && !only.contains(i)) continue;
            const auto& hit = cells[(size_t)i];
            if (hit.note < 0 || hit.offGrid) continue;
            const auto& id=draft.clips[(size_t)hit.part].patternId;
            const auto group=id.isEmpty()?hit.part:links.at(id).front();
            if(!seen.emplace(group,hit.note).second)continue;
            if(operation!=Bulk::erase){
                auto n=draft.clips[(size_t)hit.part].notes[(size_t)hit.note];
                if(!changeValue(n,operation,value))continue;
            }
            for(int ci:siblings(hit.part))matches[ci].insert(hit.note);
            if (result.part < 0) result.part = hit.part;
            ++result.count;
        }
        for (auto& [ci, indices] : matches) {
            auto& notes = draft.clips[(size_t)ci].notes;
            if(operation!=Bulk::erase){
                for(int ni:indices)changeValue(notes[(size_t)ni],operation,value);
                continue;
            }
            size_t write=0;
            auto next=indices.begin();
            for(size_t read=0;read<notes.size();++read){
                if(next!=indices.end() && (size_t)*next==read){++next;continue;}
                if(write!=read)notes[write]=notes[read];
                ++write;
            }
            notes.resize(write);
        }
        return result;
    }
    std::set<int> occupiedCells;
    for(int i=0;i<bar.count;++i)
        if(cells[(size_t)i].offGrid||cells[(size_t)i].note>=0)occupiedCells.insert(i);
    for (const auto& [offset, source] : copy->notes) {
        const int step = range.getStart() + offset;
        if (!range.contains(step)) continue;
        const auto& hit = cells[(size_t)step];
        if (hit.note >= 0 || hit.offGrid) continue;
        const auto beat = bar.beat(step);
        int ci = hit.part;
        if (ci < 0) ci = targetPart(draft, beat, preferred);
        const bool create = ci < 0;
        if (create) ci = createPartInGap(draft, bar, beat);
        if (ci < 0) continue;
        auto n = source;
        n.start = jmax(0., beat - draft.clips[(size_t)ci].start);
        n.pitch = pitch;
        auto indices = siblings(ci);
        bool room = true;
        // Check simultaneous additions against each other as well. Two
        // linked instances can themselves overlap even on an empty row.
        Occupied proposed;
        std::set<int> proposedCells;
        for (int index : indices) {
            const auto& part = draft.clips[(size_t)index];
            const double start = part.start + n.start;
            if (n.start + n.length > part.length + tolerance || busy.overlaps(start, start + n.length) ||
                proposed.overlaps(start, start + n.length)) {
                room = false;
                break;
            }
            // Distinct short notes from overlapping linked instances can
            // still land in the same grid cell and make the paste uneditable.
            if(start>=bar.start-tolerance && start<bar.end-tolerance){
                const int pos=bar.cellAt(start);
                if(occupiedCells.contains(pos)||!proposedCells.insert(pos).second){room=false;break;}
            }
            if (indices.size() > 1) proposed.add(start, start + n.length);
        }
        if (!room) {
            if (create) draft.clips.pop_back();
            continue;
        }
        if ((int)indices.size() > budget) return {-1, 0, true, {}};
        budget -= (int)indices.size();
        result.added += (int)indices.size();
        occupiedCells.merge(proposedCells);
        for (int index : indices) {
            auto& part = draft.clips[(size_t)index];
            part.notes.push_back(n);
            busy.add(part.start + n.start, part.start + n.start + n.length);
        }
        if (result.part < 0) result.part = ci;
        result.inserted.insert(step);
        ++result.count;
    }
    return result;
}

struct StepBlock {
    // Empty rows stay in the block so destinations keep relative drum lanes.
    std::vector<StepCopy> rows;
    int count=0;
    bool fits(const Bar& bar,int start,int room)const{
        return count>0 && (int)rows.size()<=room && !rows.empty() &&
               rows.front().grid==bar.step && start>=0 && start+rows.front().width<=bar.count;
    }
    void add(StepCopy row){
        count+=(int)row.notes.size();
        rows.push_back(std::move(row));
    }
};
using StepMask=std::map<int,std::set<int>>;

struct StepSummary {
    int count=0, velocity=-1, probability=-1;
    bool allMuted=true;
    void add(const Hit& hit){
        const int v=roundToInt(hit.strength*127);
        if(!count){velocity=v;probability=hit.probability;}
        if(velocity!=v)velocity=-1;
        if(probability!=hit.probability)probability=-1;
        allMuted&=hit.muted;
        ++count;
    }
};

class ChannelRack final : public Component, public TooltipClient, private Timer, private ScrollBar::Listener {
  public:
    explicit ChannelRack(Studio& owner) : studio(owner) {
        setWantsKeyboardFocus(true);
        setOpaque(true);
        editor21::style(play,"play");
        play.setTitle(ko("재생 · 일시정지"));
        play.setTooltip(ko("재생 · 일시정지   Space"));
        for(auto* button:{&previous,&next,&follow,&copyButton,&pasteButton,&deleteButton,&closeSelection})
            editor21::style(*button);
        editor21::style(selectButton,"nav");
        editor21::style(loop,"loop");
        for(auto* button:{&kit,&editor,&setVel,&setProb,&muteSteps})editor21::style(*button,"field");
        for(auto* box:{&bars,&division,&note})editor21::style(*box);
        for(auto* field:{&number,&bulkVelocity,&bulkProbability})editor21::style(*field);
        editor21::style(velocity);
        for (auto* control : std::initializer_list<Component*>{&play, &previous, &number, &next, &loop,
                &follow, &division, &bars, &kit, &editor, &note, &velocity, &vertical, &horizontal,
                &selectButton, &copyButton, &pasteButton, &deleteButton})
            addAndMakeVisible(control);
        for (auto* b : {&play, &previous, &next, &loop, &follow, &kit, &editor,
                        &selectButton, &copyButton, &pasteButton, &deleteButton})
            b->setWantsKeyboardFocus(false);
        bars.setComponentID("rackBars");
        bars.setTitle(ko("표시할 마디 수"));
        bars.setTooltip(ko("여러 마디를 이어서 선택하고 편집"));
        for(int n:{1,2,4,8})bars.addItem(String(n)+ko("마디"),n);
        bars.setSelectedId(1,dontSendNotification);
        bars.setScrollWheelEnabled(false);
        bars.onChange=[this]{firstStep=0;refreshGrid();grabKeyboardFocus();};
        for(auto* b:{&setVel,&setProb,&muteSteps,&closeSelection}){
            addChildComponent(b);
            b->setWantsKeyboardFocus(false);
        }
        for(auto* field:{&bulkVelocity,&bulkProbability}){
            addChildComponent(field);
            field->setJustification(Justification::centred);
            field->setFont(FontOptions(14));
            field->setInputRestrictions(3,"0123456789");
            field->setSelectAllWhenFocused(true);
            field->setTextToShowWhenEmpty(ko("혼합"),keyWhite);
            field->onEscapeKey=[this]{grabKeyboardFocus();showValues();};
        }
        bulkVelocity.setComponentID("rackVelocity");bulkVelocity.setTitle("Velocity");
        bulkProbability.setComponentID("rackProbability");bulkProbability.setTitle(ko("재생 확률"));
        setVel.setComponentID("rackSetVelocity");
        setProb.setComponentID("rackSetProbability");
        muteSteps.setComponentID("rackMute");
        closeSelection.setComponentID("rackDeselect");
        bulkVelocity.setTooltip(ko("선택한 스텝의 Velocity   1~127\nShift+↑ 또는 Shift+↓로 5씩 조절"));
        bulkProbability.setTooltip(ko("선택한 스텝의 재생 확률   1~100%"));
        setVel.setTooltip(ko("선택한 스텝에 Velocity 적용"));
        setProb.setTooltip(ko("선택한 스텝에 재생 확률 적용"));
        muteSteps.setTooltip(ko("선택한 스텝 음소거 또는 해제    M"));
        closeSelection.setTooltip(ko("선택 해제    Esc"));
        setVel.onClick=[this]{commitField(Bulk::velocity);};
        setProb.onClick=[this]{commitField(Bulk::probability);};
        bulkVelocity.onReturnKey=setVel.onClick;
        bulkProbability.onReturnKey=setProb.onClick;
        muteSteps.onClick=[this]{grabKeyboardFocus();changeSelection(Bulk::mute);};
        closeSelection.onClick=[this]{grabKeyboardFocus();cancelSelection();};
        previous.setComponentID("rackPrevious");
        next.setComponentID("rackNext");
        number.setComponentID("rackBar");
        division.setComponentID("rackDivision");
        selectButton.setComponentID("rackSelect");
        copyButton.setComponentID("rackCopy");
        pasteButton.setComponentID("rackPaste");
        deleteButton.setComponentID("rackDelete");
        addChildComponent(feedback);
        feedback.setComponentID("rackFeedback");
        feedback.setFont(FontOptions(14));
        feedback.setColour(Label::textColourId, accent);
        feedback.setColour(Label::backgroundColourId, editor21::surface);
        feedback.setJustificationType(Justification::centredRight);
        feedback.setInterceptsMouseClicks(false, false);
        selectButton.setClickingTogglesState(true);
        selectButton.setTooltip(ko("여러 행과 칸을 사각형으로 선택    Cmd/Ctrl+드래그\n한 행 전체    Cmd/Ctrl+A\n모든 행    Cmd/Ctrl+Shift+A"));
        copyButton.setTooltip(ko("선택한 스텝 복사    Cmd/Ctrl+C"));
        pasteButton.setTooltip(ko("선택 시작부터 빈 칸에 붙여넣기    Cmd/Ctrl+V\n선택이 없으면 첫 칸부터 붙입니다."));
        deleteButton.setTooltip(ko("선택한 스텝 삭제    Delete\n노란 점이 있는 칸은 보호됩니다."));
        selectButton.onClick = [this] {
            grabKeyboardFocus();
            resetDrag();
            if (!selectButton.getToggleState()) selectSteps({});
        };
        copyButton.onClick = [this] { grabKeyboardFocus(); copySelection(); };
        pasteButton.onClick = [this] { grabKeyboardFocus(); changeSelection(Bulk::paste); };
        deleteButton.onClick = [this] { grabKeyboardFocus(); changeSelection(Bulk::erase); };
        for (auto* bar : {&vertical, &horizontal}) {
            bar->setSingleStepSize(1);
            bar->addListener(this);
        }
        play.onClick = [this] {
            if (!studio.audio.isPlaying())
                studio.audio.seek(grid.start);
            studio.togglePlayback();
        };
        previous.onClick = [this] { goToBar(barNumber - 1); };
        next.onClick = [this] { goToBar(barNumber + 1); };
        number.setInputRestrictions(7, "0123456789");
        number.setJustification(Justification::centred);
        number.setFont(FontOptions(16));
        number.setSelectAllWhenFocused(true);
        number.onReturnKey = [this] { commitBar(); grabKeyboardFocus(); };
        number.onEscapeKey = [this] { number.setText(String(barNumber), false); grabKeyboardFocus(); };
        number.onFocusLost = [this] { commitBar(); };
        loop.onClick = [this] {
            if (!canEdit()) return;
            const bool enable = studio.inPatternMode() || !loopingThisBar();
            studio.setPatternMode(false);
            auto& project = studio.project;
            studio.checkpoint();
            project.loop = enable;
            if (project.loop) {
                project.loopStart = grid.start;
                project.loopEnd = grid.end;
                studio.audio.seek(grid.start);
            }
            studio.changed(true);
            sync();
        };
        follow.setClickingTogglesState(true);
        follow.setTooltip(ko("재생 위치에 맞춰 마디 이동"));
        loop.setTooltip(ko("화면에 표시한 마디 전체를 루프로 설정"));
        previous.setTooltip(ko("이전 마디"));
        next.setTooltip(ko("다음 마디"));
        division.addItemList({"1/8", "1/8 T", "1/16", "1/16 T", "1/32"}, 1);
        division.setSelectedId(3, dontSendNotification);
        division.onChange = [this] { firstStep = 0; refreshGrid(); grabKeyboardFocus(); };
        kit.onClick = [this] { addKit(); };
        editor.onClick = [this] { openPiano(); };
        note.onChange = [this] { choosePitch(); };
        velocity.setRange(1, 127, 1);
        velocity.setSliderStyle(Slider::LinearHorizontal);
        velocity.setTextBoxStyle(Slider::TextBoxRight, false, 44, 24);
        velocity.setValue(100, dontSendNotification);
        velocity.setDoubleClickReturnValue(true, 100);
        velocity.setTooltip(ko("새 스텝의 Velocity"));
        velocity.setWantsKeyboardFocus(false);
        const auto* clip = studio.clip();
        double position = studio.audio.position();
        if (clip && (position < clip->start || position >= clip->start + clip->length))
            position = clip->start;
        barNumber = studio.project.barNumber(position);
        setSize(1040, 530);
        rebuild();
        startTimerHz(24);
    }

    ~ChannelRack() override {
        stopTimer();
        resetDrag();
        vertical.removeListener(this);
        horizontal.removeListener(this);
    }

    void resized() override {
        Rectangle<int> toolbar(12, 11, getWidth() - 24, 30);
        auto place = [&](Component& c, int width) { c.setBounds(toolbar.removeFromLeft(width)); toolbar.removeFromLeft(5); };
        const bool compact=getWidth()<860;
        place(play, 33);
        toolbar.removeFromLeft(43);
        place(previous, 25);
        place(number, compact?54:64);
        place(next, 25);
        place(bars, compact?73:80);
        place(loop, compact?104:112);
        place(follow, compact?67:76);
        place(division, compact?79:88);
        editor.setBounds(toolbar.removeFromRight(compact?81:98));
        toolbar.removeFromRight(6);
        kit.setBounds(toolbar.removeFromRight(compact?93:102));
        selectButton.setBounds(10, 50, 46, 23);
        copyButton.setBounds(61, 50, 46, 23);
        pasteButton.setBounds(112, 50, 77, 23);
        deleteButton.setBounds(194, 50, 45, 23);
        feedback.setBounds(getWidth() - 385, 49, 370, 25);
        updateScrollBars();
        note.setBounds(12, getHeight() - 87, left - 26, 27);
        velocity.setBounds(80, getHeight() - 47, left - 94, 26);
        const int base=getHeight()-footer;
        bulkVelocity.setBounds(89,base+7,64,26);
        bulkProbability.setBounds(89,base+39,64,26);
        setVel.setBounds(159,base+7,73,26);
        setProb.setBounds(159,base+39,73,26);
        muteSteps.setBounds(12,base+71,106,26);
        closeSelection.setBounds(124,base+71,108,26);
    }

    String getTooltip() override {
        const auto p=getMouseXYRelative();
        if(p.x<75||p.x>=left||p.y<top||p.y>=top+gridHeight())return {};
        const int i=firstRow+(p.y-top)/rowHeight;
        if(!isPositiveAndBelow(i,(int)rows.size()))return {};
        const auto& row=rows[(size_t)i];
        const int ti=indexFor(row.trackId);
        if(ti<0)return {};
        const auto& track=studio.project.tracks[(size_t)ti];
        auto title=displayText(track.name);
        const auto detail=drumKit(track)?drumName(row.pitch):isSampleLibrary(track.instrument)
            ?samplePatchName(track.instrument,track.samplePatch):instrumentLabel(track);
        return title+"    "+pitchName(row.pitch)+"\n"+detail;
    }

    void paint(Graphics& g) override {
        g.fillAll(editor21::base);
        g.setColour(editor21::surface);
        g.fillRect(0, 0, getWidth(), top);
        g.fillRect(0, top, left - 4, gridHeight());
        g.fillRect(0, getHeight() - footer, getWidth(), footer);
        draw(g, ko("마디"), {previous.getX()-35, 11, 32, 30},editor21::secondary);
        if(selectedSteps.isEmpty())
            draw(g, "Velocity", {13, getHeight() - 48, 68, 27});
        else {
            draw(g, "Velocity", {12,getHeight()-footer+7,74,26});
            draw(g, ko("확률 %"), {12,getHeight()-footer+39,74,26});
        }
        if (kit.getX() > division.getRight() + 100) {
            const auto info = selectedSteps.isEmpty() ? String(grid.count) + ko(" 스텝")
                : String(selectedRows.getLength())+ko("행 × ")+String(selectedSteps.getLength())+ko("칸");
            draw(g, info, {division.getRight() + 3, 11, kit.getX() - division.getRight() - 6, 30},
                 selectedSteps.isEmpty() ? muted : accent, Justification::centred);
        }
        g.setColour(editor21::divider);
        g.drawHorizontalLine(48, 0, (float)getWidth());
        g.drawHorizontalLine(top - 1, 0, (float)getWidth());
        g.drawHorizontalLine(getHeight() - footer, 0, (float)getWidth());
        const int playingStep = cursorStep();
        for (int col = firstStep; col < firstStep + visibleSteps(); ++col) {
            const auto cell = cellRect(col, 50, 24);
            if(!g.clipRegionIntersects(cell.withBottom(top+gridHeight())))continue;
            const auto& measure=grid.measure(col);
            const int local=col-measure.first;
            const double beat = local * grid.step * measure.denominator / 4.;
            const bool barLine=bars.getSelectedId()>1 && local==0;
            const bool downbeat = std::abs(beat - std::round(beat)) < tolerance;
            if (col == playingStep) {
                g.setColour(accent);
                g.fillRoundedRectangle(cell.toFloat().reduced(1, 2), 3);
            }
            if (barLine){
                g.setColour(accent);
                g.drawVerticalLine(cell.getX(),50,(float)(top+gridHeight()));
            }
            if (col == playingStep || downbeat || cell.getWidth() > 29) {
                const auto name=barLine?String(barNumber+(int)(&measure-grid.measures.data())):String(local+1);
                draw(g,name,cell,col==playingStep ? bg : barLine ? accent : downbeat ? ink : keyWhite,Justification::centred);
            }
        }
        for (int i = firstRow; i < jmin(firstRow + visibleRows(), (int)rows.size()); ++i)
            paintRow(g, i, playingStep);
        if (rows.empty()) {
            draw(g, ko("드럼 키트를 추가하거나 MIDI 트랙을 선택하세요."),
                 {left, top, gridWidth(), gridHeight()}, muted, Justification::centred);
        }
        if (activeIndex() >= 0)
            paintVelocity(g, rows[(size_t)activeIndex()], playingStep);
    }

    void mouseDown(const MouseEvent& e) override {
        if (!canEdit()) return;
        feedback.setVisible(false);
        grabKeyboardFocus();
        resetDrag();
        sync();
        const int step = columnAt(e.x);
        if (e.y >= 48 && e.y < top && step >= 0) {
            studio.audio.seek(grid.beat(step));
            repaint();
            return;
        }
        const bool graph = graphBounds().contains(e.getPosition());
        const int row = graph ? activeIndex() : rowAt(e.y);
        if (!isPositiveAndBelow(row, (int)rows.size())) return;
        const auto target = rows[(size_t)row];
        const int ti = indexFor(target.trackId);
        if (ti < 0) return;
        const auto& track = studio.project.tracks[(size_t)ti];
        const int ci = partForRow(ti, step);
        selectRow(target, ti, ci);
        if (e.x < left) {
            if (e.x < 37) studio.toggleTrackMute();
            else if (e.x < 68) studio.toggleTrackSolo();
            else if (e.getNumberOfClicks() == 1) studio.audio.preview(ti, target.pitch, (float)velocity.getValue() / 127.f);
            repaint();
            return;
        }
        if (step < 0) return;
        if (!graph && !e.mods.isPopupMenu() && (e.mods.isCommandDown() ||
                (selectButton.getToggleState() && !e.mods.isShiftDown()))) {
            action = Action::select;
            dragRevision = studio.revision();
            lastColumn = step;
            follow.setToggleState(false, dontSendNotification);
            anchorRow=row;
            selectSteps({step, step + 1},{row,row+1});
            return;
        }
        selectSteps({});
        if (track.frozenFile.isNotEmpty()) {
            studio.showStatus(ko("스텝을 편집하려면 Freeze를 해제하세요."));
            return;
        }
        const auto map = mapSteps(track, grid, target.pitch, ci);
        action = graph ? Action::velocity : e.mods.isPopupMenu() ? Action::erase :
                 e.mods.isShiftDown() ? Action::accent : map[(size_t)step].note < 0 ? Action::paint : Action::erase;
        dragRow = target;
        visited.assign((size_t)grid.count, false);
        lastColumn = step;
        dragRevision = studio.revision();
        editRange(step, e.y);
    }

    void mouseDoubleClick(const MouseEvent& e) override {
        if (e.x >= 68 && e.x < left && rowAt(e.y) >= 0) openPiano();
    }
    void mouseDrag(const MouseEvent& e) override {
        if (action == Action::none || !canEdit() || studio.revision() != dragRevision) {
            resetDrag();
            return;
        }
        if (action == Action::select) {
            scrollSelection(e.getPosition());
            const int col = columnAt(jlimit(left, left + gridWidth() - 1, e.x));
            const int row=jmin((int)rows.size()-1,firstRow+jlimit(0,visibleRows()-1,(e.y-top)/rowHeight));
            if(col>=0&&row>=0)
                selectSteps({jmin(lastColumn,col),jmax(lastColumn,col)+1},
                            {jmin(anchorRow,row),jmax(anchorRow,row)+1});
            return;
        }
        const int col = columnAt(jlimit(left, left + gridWidth() - 1, e.x));
        if (col >= 0) editRange(col, e.y);
    }
    void mouseUp(const MouseEvent&) override {
        const bool select=action==Action::select;
        resetDrag();
        if(select)showValues();
    }

    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) override {
        if (action != Action::none) return;
        if (e.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY)) {
            const auto amount = wheel.deltaX != 0 ? wheel.deltaX : wheel.deltaY;
            firstStep = xScroll.move(firstStep, grid.count - visibleSteps(), amount, wheel.isSmooth, wheel.isInertial,
                                     (double)e.eventTime.toMilliseconds());
        } else {
            firstRow = yScroll.move(firstRow, (int)rows.size() - visibleRows(), wheel.deltaY, wheel.isSmooth,
                                    wheel.isInertial, (double)e.eventTime.toMilliseconds());
        }
        updateScrollBars();
        repaint();
    }
    bool keyPressed(const KeyPress& key) override {
        if (number.hasKeyboardFocus(true) || velocity.hasKeyboardFocus(true) ||
            dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())) return false;
        const auto mods = key.getModifiers().getRawFlags();
        const auto code = key.getKeyCode();
        if (code=='A' && (mods==ModifierKeys::commandModifier ||
                          mods==(ModifierKeys::commandModifier|ModifierKeys::shiftModifier))) {
            sync();
            if (canEdit() && action == Action::none && activeIndex() >= 0) {
                follow.setToggleState(false, dontSendNotification);
                const auto all=Range<int>(0,(int)rows.size());
                selectSteps({0,grid.count},key.getModifiers().isShiftDown()?all:Range<int>(activeIndex(),activeIndex()+1));
            }
            return true;
        }
        if (mods==ModifierKeys::commandModifier) {
            if (code=='C') { copySelection(); return true; }
            if (code=='V') { changeSelection(Bulk::paste); return true; }
        }
        if (!selectedSteps.isEmpty()) {
            if (mods==ModifierKeys::shiftModifier && (code==KeyPress::upKey || code==KeyPress::downKey)) {
                changeSelection(Bulk::offset,code==KeyPress::upKey?5:-5);
                return true;
            }
            if (!mods && code=='M') { changeSelection(Bulk::mute); return true; }
        }
        if (!mods && (code==KeyPress::deleteKey||code==KeyPress::backspaceKey)) {
            changeSelection(Bulk::erase);
            return true;
        }
        if (!mods && code==KeyPress::escapeKey && (!selectedSteps.isEmpty()||selectButton.getToggleState())) {
            cancelSelection();return true;
        }
        if (key == KeyPress::leftKey || key == KeyPress::rightKey) {
            goToBar(barNumber + (key == KeyPress::leftKey ? -1 : 1));
            return true;
        }
        if (key == KeyPress::returnKey) {
            openPiano();
            return true;
        }
        if (key == KeyPress::spaceKey) {
            play.onClick();
            return true;
        }
        if (key == KeyPress::escapeKey) {
            if (auto* window = findParentComponentOfClass<DocumentWindow>()) window->closeButtonPressed();
            return true;
        }
        return studio.keyPressed(key);
    }

  private:
    static constexpr int top = 76, left = 246, footer = 104, rowHeight = 36;
    Studio& studio;
    TextButton play{ko("재생")}, previous{"<"}, next{">"}, loop{ko("한 마디 루프")}, follow{ko("따라가기")};
    TextButton kit{ko("+ 드럼 키트")}, editor{ko("피아노롤")};
    TextButton selectButton{ko("선택")}, copyButton{ko("복사")}, pasteButton{ko("붙여넣기")}, deleteButton{ko("삭제")};
    Range<int> selectedSteps,selectedRows;
    StepMask pastedSteps;
    StepBlock clipboard;
    TextButton setVel{ko("적용")},setProb{ko("적용")},muteSteps{"Mute"},closeSelection{ko("선택 해제")};
    TextEditor bulkVelocity,bulkProbability;
    int anchorRow=-1;
    double lastScroll=0;
    Label feedback;
    double dismissAt = 0;
    TextEditor number;
    ComboBox division, bars, note;
    Slider velocity;
    ScrollBar vertical{true}, horizontal{false};
    TrackScroll xScroll, yScroll;
    std::vector<Row> rows;
    std::map<String, int> pitches;
    std::vector<bool> visited;
    Row active, dragRow;
    int barNumber = 1, firstRow = 0, firstStep = 0, previousCursor = -1;
    Bar grid{0, 4, .25, 16, {{0,0,4}}};
    Action action = Action::none;
    int lastColumn = 0, previousY = 0;
    bool checkpointed = false;
    uint64_t dragRevision = 0, seenRevision = 0;
    int seenTrack = -1, seenPart = -1;

    bool canEdit() const {
        return !studio.busy() && !studio.audio.isRecording() && !studio.audio.midiRecording();
    }
    void scrollSelection(Point<int> point) {
        const int dx=point.x<left?-1:point.x>=left+gridWidth()?1:0;
        const int dy=point.y<top?-1:point.y>=top+gridHeight()?1:0;
        if(!dx&&!dy) {
            if(lastScroll!=0)beginDragAutoRepeat(0);
            lastScroll=0;
            return;
        }
        const auto now=Time::getMillisecondCounterHiRes();
        if(now-lastScroll<46.)return;
        lastScroll=now;
        beginDragAutoRepeat(52);
        firstStep+=dx;
        firstRow+=dy;
        updateScrollBars();
    }
    bool inSelection(int row,int col) const {
        if(!selectedRows.contains(row)||!selectedSteps.contains(col))return false;
        if(pastedSteps.empty())return true;
        const auto it=pastedSteps.find(row);
        return it!=pastedSteps.end()&&it->second.contains(col);
    }
    void cancelSelection() {
        resetDrag();
        selectButton.setToggleState(false,dontSendNotification);
        selectSteps({});
    }
    int anchorIndex()const{return selectedRows.isEmpty()?activeIndex():selectedRows.getStart();}
    void selectSteps(Range<int> steps,Range<int> lanes={},StepMask inserted={}) {
        selectedSteps=steps;
        selectedRows=lanes;
        pastedSteps=std::move(inserted);
        const bool chosen=!steps.isEmpty();
        for(auto* c:std::initializer_list<Component*>{&bulkVelocity,&bulkProbability,&setVel,&setProb,&muteSteps,&closeSelection})
            c->setVisible(chosen);
        note.setVisible(!chosen);velocity.setVisible(!chosen);
        updateStepButtons();
        if(action!=Action::select)showValues();
        repaint();
    }
    void updateStepButtons(){
        const int ti=indexFor(active.trackId);
        const bool valid=ti>=0&&canEdit();
        const bool selected=valid&&!selectedSteps.isEmpty();
        selectButton.setEnabled(valid);
        copyButton.setEnabled(selected);
        pasteButton.setEnabled(valid&&clipboard.fits(grid,selectedSteps.getStart(),(int)rows.size()-anchorIndex()));
        deleteButton.setEnabled(selected);
        for(auto* c:std::initializer_list<Component*>{&bulkVelocity,&bulkProbability,&setVel,&setProb,&muteSteps})
            c->setEnabled(selected);
    }
    StepSummary summary;
    void showValues(){
        summary={};
        if(selectedRows.isEmpty())return;
        // Use transient maps here. Ctrl+Shift+A can include many rows that
        // aren't visible and should never occupy the paint cache.
        for(int i=selectedRows.getStart();i<selectedRows.getEnd();++i){
            if(!pastedSteps.empty()&&!pastedSteps.contains(i))continue;
            const auto& row=rows[(size_t)i];
            const int ti=indexFor(row.trackId);
            if(ti<0)continue;
            const auto& track=studio.project.tracks[(size_t)ti];
            if(track.frozenFile.isNotEmpty())continue;
            const auto cells=mapSteps(track,grid,row.pitch,preferred(ti));
            for(int col=selectedSteps.getStart();col<selectedSteps.getEnd();++col){
                const auto& hit=cells[(size_t)col];
                if(hit.note>=0&&!hit.offGrid&&inSelection(i,col))summary.add(hit);
            }
        }
        auto display=[&](TextEditor& field,int value){
            field.setTextToShowWhenEmpty(summary.count?ko("혼합"):String("-"),keyWhite);
            field.setText(value<0?String():String(value),false);
        };
        display(bulkVelocity,summary.velocity);display(bulkProbability,summary.probability);
        muteSteps.setToggleState(summary.count>0&&summary.allMuted,dontSendNotification);
        muteSteps.setButtonText(summary.count>0&&summary.allMuted?"Unmute":"Mute");
    }
    void commitField(Bulk op){
        auto& field=op==Bulk::velocity?bulkVelocity:bulkProbability;
        const int value=field.getText().getIntValue(),max=op==Bulk::velocity?127:100;
        if(value<1||value>max){
            report(op==Bulk::velocity?ko("Velocity는 1~127로 입력하세요."):ko("확률은 1~100으로 입력하세요."));
            if(field.isShowing()){field.grabKeyboardFocus();field.selectAll();}
            return;
        }
        grabKeyboardFocus();
        changeSelection(op,value);
    }
    void report(const String& message) {
        studio.showStatus(message);
        feedback.setText(message, dontSendNotification);
        feedback.setVisible(true);
        dismissAt = Time::getMillisecondCounterHiRes() + 1900.;
    }
    void copySelection() {
        sync();
        if(!canEdit()||action!=Action::none||selectedRows.isEmpty())return;
        StepBlock next;
        for(int i=selectedRows.getStart();i<selectedRows.getEnd();++i){
            const auto& row=rows[(size_t)i];
            const int ti=indexFor(row.trackId);
            if(ti<0)return;
            const auto it=pastedSteps.find(i);
            if(!pastedSteps.empty()&&it==pastedSteps.end()){
                next.add({selectedSteps.getLength(),grid.step,{}});
                continue;
            }
            next.add(copyRange(studio.project.tracks[(size_t)ti],grid,row.pitch,preferred(ti),
                               selectedSteps,it==pastedSteps.end()?noMask:it->second));
        }
        if(!next.count){report(ko("복사할 스텝이 없습니다."));return;}
        clipboard=std::move(next);
        updateStepButtons();
        report(String(clipboard.count)+ko("개 복사됨"));
    }
    const std::set<int> noMask;
    void changeSelection(Bulk op,int value=0) {
        if(!canEdit()||action!=Action::none)return;
        const bool stale=studio.revision()!=seenRevision||studio.selectedTrack!=seenTrack||studio.selectedClip!=seenPart;
        const int visibleBar=barNumber;
        sync();
        if(stale||visibleBar!=barNumber)return;
        const bool paste=op==Bulk::paste;
        const int firstRowIndex=anchorIndex();
        if(firstRowIndex<0||(!paste&&selectedRows.isEmpty()))return;
        const int first=selectedSteps.getStart();
        if(paste){
            if(!clipboard.count){report(ko("먼저 스텝을 복사하세요."));return;}
            const int available=(int)rows.size()-firstRowIndex;
            if(!clipboard.fits(grid,first,available)){
                if((int)clipboard.rows.size()>available)report(ko("붙여넣을 행이 부족합니다."));
                else if(clipboard.rows.front().grid!=grid.step)report(ko("복사할 때와 격자를 맞추세요."));
                else report(ko("시작 칸을 옮기거나 표시할 마디 수를 늘리세요."));
                return;
            }
        }
        if(op==Bulk::mute)value=summary.count&&summary.allMuted?0:1;
        const auto span=paste?Range<int>(first,first+clipboard.rows.front().width):selectedSteps;
        const auto lanes=paste?Range<int>(firstRowIndex,firstRowIndex+(int)clipboard.rows.size()):selectedRows;
        // One draft per track, shared by all its drum rows. Validate every
        // row (including linked replicas) before committing any edits.
        std::map<int,Track> drafts;
        int budget=remainingNotes(),changed=0,focus=preferred(studio.selectedTrack);
        StepMask inserted;
        bool frozen=false;
        for(int i=lanes.getStart();i<lanes.getEnd();++i){
            const auto& row=rows[(size_t)i];
            const auto* source=paste?&clipboard.rows[(size_t)(i-firstRowIndex)]:nullptr;
            if(paste&&source->notes.empty())continue;
            const auto mask=pastedSteps.find(i);
            if(!paste&&!pastedSteps.empty()&&mask==pastedSteps.end())continue;
            const int ti=indexFor(row.trackId);
            if(ti<0)return;
            auto& track=studio.project.tracks[(size_t)ti];
            if(track.frozenFile.isNotEmpty()){frozen=true;continue;}
            auto [it,created]=drafts.try_emplace(ti);
            auto& draft=it->second;
            if(created){draft.name=track.name;draft.clips=track.clips;}
            const int target=partForRow(ti);
            auto result=editSteps(draft,grid,row.pitch,target,span,source,budget,
                                  mask==pastedSteps.end()?noMask:mask->second,op,value);
            if(result.limit){report(ko("연결된 파트를 포함해 음표가 100만 개를 넘습니다."));return;}
            if(!result.count)continue;
            if(ti==studio.selectedTrack)focus=target>=0?target:result.part;
            changed+=result.count;
            budget-=result.added;
            if(!result.inserted.empty())inserted.emplace(i,std::move(result.inserted));
        }
        if(!changed){
            report(frozen?ko("Freeze 트랙은 편집할 수 없습니다."):
                   paste?ko("스텝이 들어갈 빈 칸이 없습니다."):ko("변경할 스텝이 없습니다."));
            return;
        }
        studio.checkpoint();
        for(auto& [ti,draft]:drafts)studio.project.tracks[(size_t)ti].clips=std::move(draft.clips);
        const int ti=indexFor(active.trackId);
        if(ti>=0&&ti==studio.selectedTrack){
            if(drumKit(studio.project.tracks[(size_t)ti]))pitches[active.trackId]=active.pitch;
            selectRow(active,ti,focus);
        }
        studio.piano.clearSelection();
        studio.changed(true);
        seenRevision=studio.revision();
        hitCache.clear();
        if(paste){
            selectSteps(span,lanes,std::move(inserted));
            report(String(changed)+ko("개 붙여넣음")+(changed<clipboard.count?
                   ko("   ·   건너뜀 ")+String(clipboard.count-changed)+ko("개"):String()));
        }else if(op==Bulk::erase){
            selectSteps({});
            report(String(changed)+ko("개 삭제됨")+(frozen?ko("   ·   Freeze 제외"):String()));
        }else{
            showValues();
            report(String(changed)+ko("개 변경됨")+(frozen?ko("   ·   Freeze 제외"):String()));
            repaint();
        }
    }
    int remainingNotes() const {
        int available = limits21::events;
        for (const auto& track : studio.project.tracks)
            for (const auto& part : track.clips)
                available -= (int)part.notes.size();
        return available;
    }
    int gridWidth() const { return jmax(1, getWidth() - left - 20); }
    int gridHeight() const { return jmax(1, getHeight() - top - footer - 15); }
    int visibleRows() const { return jmax(1, gridHeight() / rowHeight); }
    int visibleSteps() const { return jlimit(1, grid.count, gridWidth() / 16); }
    int columnAt(int x) const {
        if (x < left || x >= left + gridWidth()) return -1;
        return firstStep + (x - left) * visibleSteps() / gridWidth();
    }
    int rowAt(int y) const {
        if (y < top || y >= top + visibleRows() * rowHeight) return -1;
        const int index = firstRow + (y - top) / rowHeight;
        return index < (int)rows.size() ? index : -1;
    }
    Rectangle<int> cellRect(int col, int y, int height) const {
        const int count = visibleSteps(), local = col - firstStep;
        const int x = (local * gridWidth() + count - 1) / count;
        const int right = ((local + 1) * gridWidth() + count - 1) / count;
        return {left + x, y, right - x, height};
    }
    Rectangle<int> graphBounds() const { return {left, getHeight() - footer + 13, gridWidth(), footer - 26}; }
    static void draw(Graphics& g, const String& text, Rectangle<int> r, Colour c = ink, int align = Justification::centredLeft) {
        g.setFont(FontOptions(14));
        g.setColour(c);
        g.drawText(text, r, align, true);
    }

    std::map<String,int> trackIndices;
    int indexFor(const String& id) const {
        const auto& tracks = studio.project.tracks;
        auto hint=trackIndices.find(id);
        if(hint!=trackIndices.end()&&isPositiveAndBelow(hint->second,(int)tracks.size())&&tracks[(size_t)hint->second].id==id)
            return hint->second;
        for (int i = 0; i < (int)tracks.size(); ++i)
            if (tracks[(size_t)i].id == id) return i;
        return -1;
    }
    int activeIndex() const {
        const auto it = std::find(rows.begin(), rows.end(), active);
        return it != rows.end() ? (int)(it - rows.begin()) : -1;
    }
    int preferred(int ti) const { return ti == studio.selectedTrack ? studio.selectedClip : -1; }
    int partForRow(int ti, int step = -1) const {
        const auto& track = studio.project.tracks[(size_t)ti];
        if (step >= 0) return targetPart(track, grid.beat(step), preferred(ti));
        auto overlaps = [this](const Clip& c) { return c.start < grid.end && c.start + c.length > grid.start; };
        const int ci = preferred(ti);
        if (isPositiveAndBelow(ci, (int)track.clips.size()) && overlaps(track.clips[(size_t)ci])) return ci;
        for (int i = 0; i < (int)track.clips.size(); ++i)
            if (overlaps(track.clips[(size_t)i])) return i;
        return -1;
    }

    std::map<std::pair<String, int>, std::vector<Hit>> hitCache;
    const std::vector<Hit>& stepsFor(const Row& row, int ti) {
        auto [it, inserted] = hitCache.try_emplace({row.trackId, row.pitch});
        if (inserted)
            it->second = mapSteps(studio.project.tracks[(size_t)ti], grid, row.pitch, preferred(ti));
        return it->second;
    }

    void paintRow(Graphics& g, int i, int playingStep) {
        const int y = top + (i - firstRow) * rowHeight;
        if(!g.clipRegionIntersects({0,y,getWidth(),rowHeight}))return;
        const auto& row = rows[(size_t)i];
        const int ti = indexFor(row.trackId);
        if (ti < 0) return;
        const auto& track = studio.project.tracks[(size_t)ti];
        const auto colour = displayTrackColour(track.colour);
        const bool selected = active == row;
        if(g.clipRegionIntersects({0,y,left,rowHeight})){
            if (selected) {
                g.setColour(editor21::surface.interpolatedWith(colour,.15f));
                g.fillRect(0, y, left - 4, rowHeight);
            }
            g.setColour(colour);
            g.fillRect(0, y + 3, 3, rowHeight - 6);
            auto toggle = [&](int x, bool on, const String& caption, Colour tint) {
                Rectangle<int> bounds(x, y + 6, 25, 24);
                g.setColour(on ? tint : editor21::field);
                g.fillRoundedRectangle(bounds.toFloat(), 3);
                draw(g, caption, bounds, on ? bg : keyWhite, Justification::centred);
            };
            toggle(10, track.mute, "M", warning);
            toggle(40, track.solo, "S", trackColour(4));
            const bool kitRow = drumKit(track);
            const String caption = kitRow ? drumName(row.pitch) : displayText(track.name);
            draw(g, caption, {75, y + 1, 112, 18}, selected ? ink : colour.interpolatedWith(ink,.19f));
            const String detail = track.frozenFile.isNotEmpty() ? "Freeze" : kitRow ? displayText(track.name) :
                isSampleLibrary(track.instrument) ? samplePatchName(track.instrument, track.samplePatch) : instrumentLabel(track);
            g.setFont(FontOptions(12));
            g.setColour(editor21::secondary);
            g.drawText(detail, 75, y + 18, 158, 16, Justification::centredLeft, true);
            draw(g, pitchName(row.pitch), {190, y + 1, 45, 18}, editor21::secondary, Justification::centredRight);
        }
        const auto& cells = stepsFor(row, ti);
        for (int col = firstStep; col < firstStep + visibleSteps(); ++col) {
            const auto& hit = cells[(size_t)col];
            const auto cell=cellRect(col,y,rowHeight);
            if(!g.clipRegionIntersects(cell))continue;
            auto r = cell.toFloat().reduced(2, 5);
            const auto& m=grid.measure(col);
            const int beat=(int)std::floor((col-m.first)*grid.step*m.denominator/4.+tolerance);
            const auto off = beat % 2 == 0 ? editor21::field : editor21::divider.interpolatedWith(line,.24f);
            const auto fill = hit.note < 0 ? off : off.interpolatedWith(colour, .50f + .5f * hit.strength);
            g.setColour(track.mute||hit.muted ? bg.interpolatedWith(fill, .48f) : fill);
            g.fillRoundedRectangle(r, 3);
            if (hit.note >= 0) {
                g.setColour(bg.withAlpha(.55f));
                g.fillRect(r.getX() + 3, r.getBottom() - 5, (r.getWidth() - 6) * hit.strength, 2.f);
            }
            if (hit.note>=0&&hit.probability<100) {
                g.setColour(keyBlack);
                g.fillRect(r.getX()+2,r.getY()+2,r.getWidth()-4,2.f);
                g.setColour(accent);
                g.fillRect(r.getX()+2,r.getY()+2,(r.getWidth()-4)*hit.probability/100.f,2.f);
                if(r.getWidth()>=26&&!hit.muted)
                    draw(g,String(hit.probability),r.toNearestInt().reduced(0,4),keyBlack,Justification::centred);
            }
            if(hit.muted){
                g.setColour(ink.withAlpha(.88f));
                g.drawLine(r.getX()+3,r.getBottom()-3,r.getRight()-3,r.getY()+3,1.4f);
            }
            if (hit.offGrid) {
                g.setColour(warning);
                g.fillEllipse(r.getRight() - 6, r.getY() + 2, 4.f, 4.f);
            }
            if (col == playingStep) {
                g.setColour(ink);
                g.drawRoundedRectangle(r, 3, 1.5f);
            }
            if (inSelection(i,col)) {
                g.setColour(accent.withAlpha(.18f));
                g.fillRoundedRectangle(r.expanded(1.5f), 3);
                g.setColour(accent);
                g.drawRoundedRectangle(r.expanded(1.5f), 3, 1.5f);
            }
        }
    }

    void paintVelocity(Graphics& g, const Row& row, int playingStep) {
        const int ti = indexFor(row.trackId);
        if (ti < 0) return;
        const auto graph = graphBounds();
        const auto colour = displayTrackColour(studio.project.tracks[(size_t)ti].colour);
        const auto& cells = stepsFor(row, ti);
        if(!g.clipRegionIntersects(graph))return;
        g.setColour(editor21::inset);
        g.fillRect(graph);
        const int rowIndex=activeIndex();
        for (int col = firstStep; col < firstStep + visibleSteps(); ++col) {
            const auto& hit = cells[(size_t)col];
            const auto bounds = cellRect(col, graph.getY(), graph.getHeight()).reduced(3, 0);
            if(!g.clipRegionIntersects(bounds.expanded(3,0)))continue;
            if (inSelection(rowIndex,col)) {
                g.setColour(accent.withAlpha(.14f));
                g.fillRect(bounds.expanded(3, 0));
            }
            g.setColour(line);
            g.fillRect(bounds.withHeight(1).translated(0, graph.getHeight() / 2));
            g.setColour(col == playingStep ? ink : hit.note < 0 ? line : colour);
            const int height = jmax(2, roundToInt(hit.strength * graph.getHeight()));
            g.fillRect(bounds.withTop(graph.getBottom() - height));
        }
    }

    void updateScrollBars() {
        firstRow = jlimit(0, jmax(0, (int)rows.size() - visibleRows()), firstRow);
        firstStep = jlimit(0, grid.count - visibleSteps(), firstStep);
        vertical.setBounds(getWidth() - 15, top, 13, gridHeight());
        vertical.setRangeLimits(0, jmax(visibleRows(), (int)rows.size()), dontSendNotification);
        vertical.setCurrentRange(firstRow, visibleRows(), dontSendNotification);
        horizontal.setBounds(left, getHeight() - footer - 14, gridWidth(), 12);
        horizontal.setRangeLimits(0, grid.count, dontSendNotification);
        horizontal.setCurrentRange(firstStep, visibleSteps(), dontSendNotification);
    }
    void scrollBarMoved(ScrollBar* bar, double start) override {
        if (bar == &vertical) firstRow = roundToInt(start);
        else firstStep = roundToInt(start);
        updateScrollBars();
        repaint();
    }
    void showRow(int row) {
        if (row < 0) return;
        if (row < firstRow) firstRow = row;
        if (row >= firstRow + visibleRows()) firstRow = row - visibleRows() + 1;
        updateScrollBars();
    }
    void selectRow(const Row& row, int ti, int ci) {
        if (studio.selectedTrack != ti || studio.selectedClip != ci) {
            studio.arrangement.clearSelection();
            studio.select(ti, ci);
            hitCache.clear();
        }
        seenTrack = ti;
        seenPart = ci;
        if (active != row) {
            active = row;
            selectSteps({});
            updateNoteMenu();
        }
        editor.setEnabled(partForRow(ti) >= 0);
        repaint();
    }
    void choosePitch() {
        const int index = indexFor(active.trackId);
        const int pitch = note.getSelectedId() - 1;
        if (!isPositiveAndBelow(pitch, 128) || index < 0 || studio.busy()) return;
        const String id = active.trackId;
        pitches[id] = pitch;
        active.pitch = pitch;
        rebuild();
        showRow(activeIndex());
        selectRow(active, index, partForRow(index));
        studio.audio.preview(index, pitch, (float)velocity.getValue() / 127.f);
    }
    void updateNoteMenu() {
        note.clear(dontSendNotification);
        const int ti = indexFor(active.trackId);
        note.setEnabled(ti >= 0);
        note.setTextWhenNothingSelected(ko("트랙 없음"));
        editor.setEnabled(ti >= 0 && partForRow(ti) >= 0);
        if (ti < 0) return;
        const auto& track = studio.project.tracks[(size_t)ti];
        if (drumKit(track)) {
            note.setTitle(ko("드럼 선택"));
            for (int n = 35; n <= 81; ++n)
                note.addItem(pitchName(n) + ko(" · ") + drumName(n), n + 1);
        } else {
            note.setTitle(ko("입력 음높이"));
            auto range = isSampleLibrary(track.instrument) ? sampleNoteRange(track.instrument, track.samplePatch)
                                                          : Range<int>(0, 128);
            if (range.isEmpty()) range = {0, 128};
            for (int n = range.getStart(); n < range.getEnd(); ++n)
                note.addItem(pitchName(n), n + 1);
        }
        note.setSelectedId(active.pitch + 1, dontSendNotification);
    }
    void openPiano() {
        const int ti = indexFor(active.trackId);
        if (ti < 0 || studio.busy()) return;
        const int ci = partForRow(ti);
        if (ci < 0) return;
        selectRow(active, ti, ci);
        studio.openEditor();
    }
    void addKit() {
        auto& project = studio.project;
        if (project.tracks.size() >= limits21::tracks || !canEdit()) return;
        Track track;
        track.name = "GM Drums " + String((int)project.tracks.size() + 1);
        track.instrument = "gm";
        track.midiChannel = 10;
        track.space = 0;
        track.colour = trackColour((int)project.tracks.size());
        if (const auto* anchor = studio.clip(); studio.inPatternMode() && anchor) {
            Clip blank;
            blank.name = anchor->name;
            blank.start = anchor->start;
            blank.length = anchor->length;
            track.clips.push_back(std::move(blank));
            if (grid.start >= anchor->start + anchor->length || grid.end <= anchor->start)
                barNumber = project.barNumber(anchor->start);
        } else if (createPartInGap(track, grid, grid.start) < 0) return;
        studio.checkpoint();
        project.tracks.push_back(std::move(track));
        studio.arrangement.clearSelection();
        studio.arrangement.resized();
        studio.select((int)project.tracks.size() - 1, 0);
        studio.changed(true);
        rebuild();
        showRow((int)rows.size() - 1);
        showRow(activeIndex());
        studio.showStatus(ko("GM 드럼 키트 추가됨"));
    }

    void resetDrag() {
        if(lastScroll!=0)beginDragAutoRepeat(0);
        lastScroll=0;
        action = Action::none;
        checkpointed = false;
        previousY = 0;
    }
    void editRange(int col, int y) {
        const int ti = indexFor(dragRow.trackId);
        if (ti < 0 || active != dragRow || ti != studio.selectedTrack) return;
        auto& track = studio.project.tracks[(size_t)ti];
        if (track.frozenFile.isNotEmpty()) return;
        auto cells = mapSteps(track, grid, dragRow.pitch, preferred(ti));
        const int stepDirection = col < lastColumn ? -1 : 1;
        const int distance = std::abs(col - lastColumn);
        bool edited = false;
        int changedPart = -1;
        int available = (action == Action::paint || action == Action::accent) ? remainingNotes() : 0;
        for (int n = 0; n <= distance; ++n) {
            const int step = lastColumn + n * stepDirection;
            if (action != Action::velocity && visited[(size_t)step]) continue;
            visited[(size_t)step] = true;
            const double beat = grid.beat(step);
            if (changedPart >= 0 && cells[(size_t)step].part != changedPart) {
                // A linked pattern may cover several portions of one bar.
                // Resolve its sibling's current note indices after propagation.
                if (track.clips[(size_t)changedPart].patternId.isNotEmpty()) {
                    studio.changed();
                    cells = mapSteps(track, grid, dragRow.pitch, preferred(ti));
                    available = remainingNotes();
                }
                changedPart = -1;
            }
            const auto hit = cells[(size_t)step];
            if (hit.offGrid) continue;
            if (hit.note < 0 && (action == Action::erase || action == Action::velocity)) continue;
            if (hit.note >= 0 && action == Action::paint) continue;
            if (hit.note < 0 && available <= 0) {
                studio.showStatus(ko("프로젝트의 음표 수가 100만 개에 도달했습니다."));
                continue;
            }
            float strength = (float)velocity.getValue() / 127.f;
            if (action == Action::accent) strength = 1;
            if (action == Action::velocity) {
                const int mouseY = distance ? previousY + (y - previousY) * n / distance : y;
                strength = jlimit(1.f / 127, 1.f, (graphBounds().getBottom() - mouseY) / (float)graphBounds().getHeight());
            }
            if (hit.note >= 0 && action != Action::erase && std::abs(hit.strength - strength) < .0001f) continue;
            if (!checkpointed) {
                studio.checkpoint();
                checkpointed = true;
            }
            int ci = hit.part;
            if (ci < 0) ci = targetPart(track, beat, preferred(ti));
            if (ci < 0) ci = createPartInGap(track, grid, beat);
            if (ci < 0) continue;
            if (ci != studio.selectedClip) selectRow(dragRow, ti, ci);
            auto& clip = track.clips[(size_t)ci];
            if (!writeStep(clip, hit, beat, grid.beat(step+1)-beat, dragRow.pitch, action, strength))
                continue;
            if (hit.note < 0) --available;
            if (action == Action::erase) {
                // Subsequent hits reference the shortened array.
                for (auto& other : cells)
                    if (other.part == ci && other.note > hit.note) --other.note;
            }
            if (!edited && !studio.audio.isPlaying() && (action == Action::paint || action == Action::accent))
                studio.audio.preview(ti, dragRow.pitch, strength);
            edited = true;
            changedPart = ci;
        }
        lastColumn = col;
        previousY = y;
        if (edited) {
            studio.piano.clearSelection();
            studio.changed(true);
            hitCache.clear();
            editor.setEnabled(true);
            repaint();
        }
        seenRevision = dragRevision = studio.revision();
    }

    int cursorStep() const {
        const double position = studio.audio.position();
        if (position < grid.start || position >= grid.end) return -1;
        return grid.cellAt(position);
    }
    bool loopingThisBar() const {
        const auto& p = studio.project;
        return p.loop && std::abs(p.loopStart - grid.start) < tolerance && std::abs(p.loopEnd - grid.end) < tolerance;
    }
    void commitBar() {
        if (number.getText().getIntValue() != barNumber) goToBar(number.getText().getIntValue());
        else number.setText(String(barNumber), false);
    }
    void goToBar(int value) {
        barNumber = jlimit(1, studio.project.barNumber(65532.), value);
        follow.setToggleState(false, dontSendNotification);
        firstStep = 0;
        refreshGrid();
        number.setText(String(barNumber), false);
        if (!studio.audio.isPlaying()) studio.audio.seek(grid.start);
    }
    void refreshGrid() {
        resetDrag();
        static constexpr double durations[]{.5, 1. / 3, .25, 1. / 6, .125};
        const int visibleBars=jmax(1,bars.getSelectedId());
        grid=barGrid(studio.project,barNumber,durations[jlimit(0,4,division.getSelectedItemIndex())],visibleBars);
        loop.setButtonText(visibleBars==1?ko("한 마디 루프"):ko("구간 루프"));
        hitCache.clear();
        if (!number.hasKeyboardFocus(true)) number.setText(String(barNumber), false);
        updateScrollBars();
        loop.setEnabled(grid.end - grid.start >= 1);
        loop.setToggleState(!studio.inPatternMode() && loopingThisBar(), dontSendNotification);
        const int ti = indexFor(active.trackId);
        editor.setEnabled(ti >= 0 && partForRow(ti) >= 0);
        selectSteps({});
    }

    void rebuild() {
        const auto& tracks = studio.project.tracks;
        rows.clear();trackIndices.clear();
        for (const auto& track : tracks) {
            trackIndices.emplace(track.id,(int)(&track-tracks.data()));
            if (track.instrument == "audio") continue;
            if (drumKit(track)) {
                static constexpr int kitNotes[] = {36, 38, 39, 42, 46, 45, 49, 51};
                for (int pitch : kitNotes) rows.push_back({track.id, pitch});
                std::set<int> additional;
                if (pitches.count(track.id)) additional.insert(pitches[track.id]);
                for (const auto& c : track.clips)
                    for (const auto& n : c.notes)
                        if (n.pitch >= 35 && n.pitch <= 81) additional.insert(n.pitch);
                for (int pitch : additional)
                    if (pitch >= 35 && pitch <= 81 && std::find(std::begin(kitNotes), std::end(kitNotes), pitch) == std::end(kitNotes))
                        rows.push_back({track.id, pitch});
            } else {
                auto range = isSampleLibrary(track.instrument) ? sampleNoteRange(track.instrument, track.samplePatch)
                                                              : Range<int>(0, 128);
                auto entry = pitches.find(track.id);
                int pitch = entry != pitches.end() ? entry->second : -1;
                if (pitch < 0 || (!range.isEmpty() && !range.contains(pitch))) {
                    pitch = isSampleLibrary(track.instrument) ? samplePreviewNote(track.instrument, track.samplePatch, track.sampleSwitch)
                                                             : 60;
                    if (!track.clips.empty() && !track.clips.front().notes.empty()) {
                        const int first = track.clips.front().notes.front().pitch;
                        if (range.contains(first)) pitch = first;
                    }
                }
                pitches[track.id] = pitch;
                rows.push_back({track.id, pitch});
            }
        }
        const bool trackChanged = seenTrack != studio.selectedTrack;
        seenTrack = studio.selectedTrack;
        seenPart = studio.selectedClip;
        seenRevision = studio.revision();
        if (activeIndex() < 0 || (studio.track() && active.trackId != studio.track()->id)) {
            auto selected = std::find_if(rows.begin(), rows.end(), [&](const Row& row) {
                return studio.track() && row.trackId == studio.track()->id;
            });
            active = selected != rows.end() ? *selected : rows.empty() ? Row{} : rows.front();
        }
        kit.setEnabled(tracks.size() < limits21::tracks);
        refreshGrid();
        updateNoteMenu();
        if (trackChanged) showRow(activeIndex());
    }
    void sync() {
        const bool editable = canEdit();
        updateStepButtons();
        kit.setEnabled(editable && studio.project.tracks.size() < limits21::tracks);
        loop.setEnabled(editable && grid.end - grid.start >= 1);
        loop.setToggleState(!studio.inPatternMode() && loopingThisBar(), dontSendNotification);
        if (studio.busy()) return;
        if (studio.revision() != seenRevision || studio.selectedTrack != seenTrack || studio.selectedClip != seenPart)
            rebuild();
        if (follow.getToggleState() && studio.audio.isPlaying() && action == Action::none && !number.hasKeyboardFocus(true)) {
            const int now = studio.project.barNumber(studio.audio.position());
            if (now < barNumber || now >= barNumber+(int)grid.measures.size()) {
                barNumber = now;
                firstStep = 0;
                refreshGrid();
            }
            const int step = cursorStep();
            if (step >= 0 && (step < firstStep || step >= firstStep + visibleSteps())) {
                firstStep = step - step % visibleSteps();
                updateScrollBars();
                repaint();
            }
        }
        play.setToggleState(studio.audio.isPlaying(),dontSendNotification);
        play.setButtonText(studio.audio.isPlaying() ? ko("일시정지") : ko("재생"));
        const int cursor = cursorStep();
        if (cursor != previousCursor) {
            for(int col:{previousCursor,cursor})
                if(col>=firstStep&&col<firstStep+visibleSteps())repaint(cellRect(col,49,getHeight()-49));
            previousCursor = cursor;
        }
    }
    void timerCallback() override {
        if (feedback.isVisible() && Time::getMillisecondCounterHiRes() >= dismissAt)
            feedback.setVisible(false);
        sync();
    }
};
} // namespace

Component* makeChannelRack(Studio& studio) { return new ChannelRack(studio); }

bool verifyRackEditing() {
    Project project;
    project.meters.push_back({4, 6, 8});
    project.rebuildTimeline();
    const auto bar = barGrid(project, 2, .25);
    if (bar.start != 4 || bar.end != 7 || bar.count != 12) return false;
    Track track;
    Clip original;
    original.start = 4;
    original.length = 2;
    original.notes = {{0, .5, 60, .8f}, {.01, .3, 60, .55f}, {0, .25, 61, .7f}};
    track.clips.push_back(original);
    track.clips.push_back(original);
    auto cells = mapSteps(track, bar, 60, 1);
    const auto& hit = cells.front();
    if (hit.part != 1 || hit.note != 0 || !hit.offGrid) return false;
    if (!writeStep(track.clips[1], hit, 4, .25, 60, Action::erase, 1)) return false;
    if (writeStep(track.clips[1], hit, 4, .25, 60, Action::erase, 1)) return false;
    if (track.clips.front() != original || track.clips[1].notes != std::vector<Note>(original.notes.begin() + 1, original.notes.end()))
        return false;
    const int created = createPartInGap(track, bar, 6);
    if (created != 2 || track.clips[2].start != 6 || track.clips[2].length != 1) return false;
    if (!writeStep(track.clips[2], {}, 6.75, .25, 45, Action::accent, 1)) return false;
    if (track.clips[2].notes.size() != 1 || track.clips[2].notes[0].pitch != 45 ||
        track.clips[2].notes[0].start != .75 || track.clips[2].notes[0].velocity != 1) return false;

    // A protected location remains untouched in either direction.
    if (!copyRange(track, bar, 60, 0, {0, 1}).notes.empty()) return false;
    if (editSteps(track, bar, 60, 0, {0, 1}, nullptr, 0).count != 0 || track.clips.front() != original) return false;
    track.clips[2].notes.front().pan = -.33f;
    const auto copy = copyRange(track, bar, 45, 2, {10, 12});
    if (copy.width != 2 || copy.notes.size() != 1 || copy.notes[0].first != 1 ||
        copy.fits(bar, 11) || copy.fits(barGrid(project, 2, .125), 0)) return false;

    Track destination;
    const auto first = barGrid(project, 1, .25);
    auto result = editSteps(destination, first, 36, -1, {0, 2}, &copy, 1);
    if (result.count != 1 || destination.clips.size() != 1 || result.inserted != std::set<int>{1}) return false;
    auto expected = track.clips[2].notes.front();
    expected.pitch = 36;
    expected.start = .25;
    if (destination.clips.front().notes != std::vector<Note>{expected}) return false;
    if (editSteps(destination, first, 36, 0, {0, 2}, &copy, 1).count != 0) return false;
    destination.clips.front().patternId = "rack-link";
    destination.clips.push_back(destination.clips.front());
    destination.clips.back().start = 8;
    destination.clips.back().muted = true;
    const auto before = destination.clips;
    if (!editSteps(destination, first, 36, 0, {2, 4}, &copy, 1).limit || destination.clips != before) return false;
    result = editSteps(destination, first, 36, 0, {2, 4}, &copy, 2);
    if (result.count != 1 || destination.clips.front().notes.size() != 2 ||
        destination.clips.front().notes != destination.clips.back().notes) return false;
    if (editSteps(destination, first, 36, 0, {0, 4}, nullptr, 0, result.inserted).count != 1 ||
        destination.clips != before) return false;
    destination.clips.front().notes.front().length = 1.;
    destination.clips.back().notes = destination.clips.front().notes;
    if (editSteps(destination, first, 36, 0, {2, 4}, &copy, 2).count != 0) return false;
    Track overlap;
    overlap.clips.resize(2);
    for (auto& c : overlap.clips) { c.length = 1; c.patternId = "stack"; }
    for (double delta : {0., .125}) {
        overlap.clips[1].start = delta;
        const auto old = overlap.clips;
        if (editSteps(overlap, first, 36, 0, {0, 2}, &copy, 4).count || overlap.clips != old)
            return false;
    }
    auto shortCopy=copy;
    shortCopy.notes.front().second.length=.1;
    if(editSteps(overlap,first,36,0,{0,2},&shortCopy,4).count!=0)return false;
    const auto span=barGrid(project,1,.25,2);
    if(span.count!=28 || span.measures.size()!=2 || span.end!=7 ||
       span.beat(16)!=4 || span.cellAt(4)!=16 || span.measure(16).denominator!=8)return false;
    const auto crossing=barGrid(project,1,1./3,2);
    for(int i=0;i<crossing.count;++i)
        if(crossing.cellAt(crossing.beat(i))!=i)return false;
    Project truncated;
    truncated.meters.push_back({1.625,3,4});
    truncated.rebuildTimeline();
    const auto uneven=barGrid(truncated,1,.25,2);
    if(uneven.count!=19 || uneven.cellAt(1.625)!=7 || uneven.beat(7)!=1.625 ||
       uneven.cellAt(1.61)!=6 || uneven.beat(19)!=4.625)return false;

    Track source;
    source.clips.resize(1);
    source.clips.front().notes={{3.75,.125,36,45.f/127,.4f,true,55},{4,.125,39,.8f,-.4f,false,10}};
    StepBlock block;
    for(int pitch:{36,38,39})block.add(copyRange(source,span,pitch,0,{14,19}));
    if(block.count!=2||block.rows.size()!=3||!block.rows[1].notes.empty()||
       !block.fits(span,23,3)||block.fits(span,24,3)||block.fits(span,23,2)||block.fits(crossing,0,3))return false;
    Track scratch;
    const auto kit=std::array<int,3>{42,46,45};
    for(size_t i=0;i<3;++i){
        const auto copied=editSteps(scratch,span,kit[i],0,{0,5},&block.rows[i],2);
        if(copied.count!=(i==1?0:1))return false;
    }
    if(scratch.clips.size()!=1)return false;
    auto& cells18=scratch.clips[0].notes;
    if(cells18.size()!=2||!cells18[0].muted||cells18[0].probability!=55||
       cells18[0].pitch!=42||cells18[1].pitch!=45||cells18[0].start!=.25||
       cells18[1].start!=.5||cells18[0].pan!=.4f||cells18[0].length!=.125)return false;
    auto batch=[&](Bulk op,int value,int pitch){
        return editSteps(scratch,span,pitch,0,{0,5},nullptr,0,{},op,value).count;
    };
    if(batch(Bulk::mute,1,42)!=0||batch(Bulk::mute,1,45)!=1||!cells18[1].muted||
       batch(Bulk::probability,28,45)!=1||cells18[1].probability!=28||
       batch(Bulk::velocity,118,42)!=1||batch(Bulk::offset,5,42)!=1||
       roundToInt(cells18[0].velocity*127)!=123||batch(Bulk::offset,5,42)!=1||
       batch(Bulk::offset,5,42)!=0||cells18[0].velocity!=1)return false;
    Track linked;
    linked.clips=scratch.clips;
    linked.clips.front().patternId="shared";
    linked.clips.front().length=4;
    linked.clips.push_back(linked.clips.front());
    linked.clips[1].start=4;
    const auto moved=editSteps(linked,span,42,0,{0,28},nullptr,0,{},Bulk::offset,-5);
    if(moved.count!=1||linked.clips[1].notes!=linked.clips[0].notes||
       roundToInt(linked.clips[1].notes[0].velocity*127)!=122)return false;
    StepSummary summary;
    for(int pitch:{42,45})for(const auto& point:mapSteps(scratch,span,pitch,0))
        if(point.note>=0)summary.add(point);
    if(!summary.allMuted||summary.count!=2||summary.velocity!=-1||summary.probability!=-1)return false;

    Track dense;
    dense.clips.resize(1);
    auto& densePart=dense.clips[0];densePart.length=256;
    const Bar wide{0,256,.125,2048};
    for(int i=0;i<wide.count;++i)densePart.notes.push_back({wide.beat(i),.09,36,.6f});
    densePart.notes.resize(limits21::events,{0,.25,72,.3f});
    const auto removed=editSteps(dense,wide,36,0,{0,wide.count},nullptr,0);
    if(removed.count!=wide.count||densePart.notes.size()!=static_cast<size_t>(limits21::events-wide.count)||
       std::any_of(densePart.notes.begin(),densePart.notes.end(),[](const auto& n){return n.pitch!=72;}))return false;
    destination.frozenFile = "locked";
    return editSteps(destination, first, 36, 0, {0, 2}, nullptr, 0).count == 0;
}
} // namespace hw
