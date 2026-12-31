#include "EditorStyle21.h"
#include "InstrumentLabel.h"
#include "Groove11.h"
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
    bool other = false, otherOffGrid = false;
    int repeat = 1;
    float repeatEnd = 0;
    // The one note beside the grid that belongs to this cell. -2 if there are several.
    int loose = -1, loosePart = -1;
    double nudge = 0;
    // The note a value edit may touch. Notes beside the grid only when they are asked for.
    int editable(bool withLoose) const { return !offGrid && note >= 0 ? note : withLoose && note < 0 && loose >= 0 ? loose : -1; }
    int home(bool withLoose) const { return !offGrid && note >= 0 ? part : withLoose ? loosePart : -1; }
};

using Cells = std::vector<Hit>;
using LaneBatch = std::array<Cells*, 128>;

// Share the part lookup and one walk of visible clips across all on-screen
// lanes of a track. The overview never provides indices for other pitches.
void mapLanes(const Track& track, const Bar& bar, int preferred, const LaneBatch& lanes,
              Cells* overview = nullptr, int focus = -1) {
    Cells layout((size_t)bar.count);
    for (int i = 0; i < (int)track.clips.size(); ++i) {
        const auto& c=track.clips[(size_t)i];
        if(c.start>=bar.end||c.start+c.length<=bar.start)continue;
        const int first=bar.cellAt(jmax(c.start,bar.start));
        for(int step=first;step<bar.count;++step){
            const double beat=bar.beat(step);
            if(beat+tolerance>=c.start+c.length)break;
            if(beat+tolerance<c.start)continue;
            auto& cell=layout[(size_t)step];
            if(cell.part<0||i==preferred)cell.part=i;
        }
    }
    for (auto* lane : lanes) if (lane) *lane = layout;
    if (overview) *overview = layout;
    for (int i = 0; i < (int)track.clips.size(); ++i) {
        const auto& c = track.clips[(size_t)i];
        if (c.start >= bar.end || c.start + c.length <= bar.start) continue;
        for (int n = 0; n < (int)c.notes.size(); ++n) {
            const auto& note = c.notes[(size_t)n];
            if (!isPositiveAndBelow(note.pitch, 128)) continue;
            auto* lane = lanes[(size_t)note.pitch];
            if (!lane && !overview) continue;
            const double beat = c.start + note.start;
            if (beat < bar.start - bar.step/4 - tolerance || beat >= bar.end - tolerance) continue;
            auto index = (size_t)bar.cellAt(jmax(beat, bar.start));
            // A little early still belongs to the step it was moved from.
            if (bar.beat((int)index + 1) - beat <= bar.step/4 + tolerance && bar.beat((int)index + 1) - beat > tolerance) {
                if ((int)index + 1 >= bar.count) continue;
                ++index;
            }
            const double nudge = beat - bar.beat((int)index);
            const bool offset = std::abs(nudge) > tolerance;
            auto record = [&](Hit& cell) {
                if (offset && std::abs(nudge) <= bar.step/4 + tolerance) {
                    cell.loose = cell.loose == -1 ? n : -2;
                    cell.loosePart = i;
                    cell.nudge = nudge;
                    if (cell.note < 0) {
                        cell.strength = note.velocity; cell.probability = note.probability; cell.muted = note.muted;
                        cell.repeat = note.repeat; cell.repeatEnd = note.repeatEnd;
                    }
                }
                if (cell.part != i || offset) {
                    cell.offGrid = true;
                    return;
                }
                if (cell.note >= 0) cell.offGrid = true;
                cell.note = n;
                cell.strength = note.velocity;
                cell.probability = note.probability;
                cell.muted = note.muted;
                cell.repeat = note.repeat;
                cell.repeatEnd = note.repeatEnd;
            };
            if (lane) record((*lane)[index]);
            if (overview) {
                auto& cell = (*overview)[index];
                if (note.pitch == focus) record(cell);
                else {
                    cell.other = true;
                    cell.otherOffGrid |= offset;
                }
            }
        }
    }
}

// Only an exact note onset belongs to a step. Nearby performance timing and
// notes of other pitches are never quantized or erased implicitly.
Cells mapSteps(const Track& track, const Bar& bar, int pitch, int preferred) {
    if (!isPositiveAndBelow(pitch, 128)) return Cells((size_t)bar.count);
    Cells cells;
    LaneBatch lanes{};
    lanes[(size_t)pitch] = &cells;
    mapLanes(track, bar, preferred, lanes);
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

enum class Action { none, paint, erase, accent, velocity, select, reorder };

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

enum class Lane { collapsed, header, key };
struct Row {
    String trackId;
    int pitch = 60;
    Lane lane = Lane::collapsed;
    bool editable() const { return lane != Lane::header; }
    bool operator==(const Row&) const = default;
};

bool sampler(const Track& t) { return t.instrument == "drumsampler"; }
bool percussion(const Track& t) {
    return drumKit(t) || (t.instrument == "vsco2" && t.samplePatch == "GM-StylePerc.sfz");
}

String gridSource(const Track& t) {
    String id = t.instrument;
    if (isSampleLibrary(id)) return id + ":" + t.samplePatch;
    if (id == "vst3") return id + ":" + String::toHexString(t.pluginXml.hashCode64());
    if (id == "gm") return id + ":" + (drumKit(t) ? String("kit") : String(t.gmProgram));
    return id;
}

using PitchSet = std::bitset<128>;
PitchSet playedKeys(const Track& track) {
    PitchSet used;
    for (const auto& clip : track.clips)
        for (const auto& n : clip.notes)
            if (isPositiveAndBelow(n.pitch,128)) used.set((size_t)n.pitch);
    return used;
}
PitchSet playableKeys(const Track& track) {
    PitchSet keys;
    if (sampler(track)) {
        for (const auto& [n,pad] : track.drumPads)
            if (isPositiveAndBelow(n,128) && pad.file.isNotEmpty()) keys.set((size_t)n);
        return keys;
    }
    if (drumKit(track)) {
        for (int n=35; n<=81; ++n) keys.set((size_t)n);
        return keys;
    }
    if (isSampleLibrary(track.instrument)) {
        keys = sampleMappedKeys(track.instrument, track.samplePatch);
        if (keys.any()) return keys;
    }
    return keys.set();
}

int firstKey(const PitchSet& keys, int fallback=60) {
    for (int n=0; n<128; ++n) if (keys[(size_t)n]) return n;
    return fallback;
}
int inputPitch(const Track& t, const PitchSet& keys) {
    if (isPositiveAndBelow(t.grid.pitch,128)) return t.grid.pitch;
    if (percussion(t) && keys[36]) return 36;
    for (const auto& c:t.clips) if (!c.notes.empty()) {
        const int n=c.notes.front().pitch;
        if (isPositiveAndBelow(n,128) && keys[(size_t)n]) return n;
    }
    if (sampler(t)) return firstKey(keys,36);
    const int preferred = isSampleLibrary(t.instrument)
        ? samplePreviewNote(t.instrument,t.samplePatch,t.sampleSwitch) : 60;
    return isPositiveAndBelow(preferred,128) && keys[(size_t)preferred] ? preferred : firstKey(keys);
}
bool expanded(const Track& t) {
    return t.grid.expanded < 0 ? percussion(t) || sampler(t) : t.grid.expanded != 0;
}
// 0 all, 1 used, 2 custom. Auto GM layout keeps its familiar eight pads.
int laneMode(const Track& t, const PitchSet& keys) {
    if (t.grid.mode >= 0) return t.grid.mode;
    if (percussion(t)) return 3;
    return sampler(t) || keys.count() <= 16 ? 0 : 1;
}
std::vector<int> visiblePitches(const Track& t, const PitchSet& keys, int input) {
    const int mode=laneMode(t,keys);
    if (mode==2) return t.grid.custom;
    std::vector<int> result;
    PitchSet visible=mode==0 ? keys : playedKeys(t);
    if (mode==3) {
        for (int n:{36,38,39,42,46,45,49,51})
            if (keys[(size_t)n]) {
                result.push_back(n);
                visible.reset((size_t)n);
            }
    }
    // Keep the input lane available even on a blank track or immediately
    // after erasing its last step. Never create a dummy MIDI note for it.
    if (mode!=0 && std::find(result.begin(),result.end(),input)==result.end())
        visible.set((size_t)input);
    for (int n=0;n<128;++n) if (visible[(size_t)n]) result.push_back(n);
    return result;
}

String keyLabel(const Track& t, int n, const std::map<int,String>* pluginNames=nullptr) {
    if (auto it=t.grid.names.find(n); it!=t.grid.names.end()) return it->second;
    if (sampler(t)) {
        if (auto it=t.drumPads.find(n); it!=t.drumPads.end()) {
            if (it->second.name.isNotEmpty()) return it->second.name;
            return it->second.file.fromLastOccurrenceOf("/",false,false)
                                  .fromLastOccurrenceOf("\\",false,false).upToLastOccurrenceOf(".",false,false);
        }
    }
    if (percussion(t)) return drumName(n);
    if (pluginNames)
        if (auto it=pluginNames->find(n); it!=pluginNames->end()) return it->second;
    return pitchName(n);
}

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

enum class Bulk { erase, paste, velocity, offset, probability, mute, nudge, repeat, repeatEnd };

bool changeValue(Note& n, Bulk op, int value){
    const Note old=n;
    if(op==Bulk::velocity) n.velocity=jlimit(1,127,value)/127.f;
    if(op==Bulk::offset) n.velocity=jlimit(1,127,roundToInt(n.velocity*127)+value)/127.f;
    if(op==Bulk::probability)n.probability=jlimit(1,100,value);
    if(op==Bulk::mute)n.muted=value!=0;
    if(op==Bulk::repeat){n.repeat=jlimit(1,8,value);if(n.repeat==1)n.repeatEnd=0;}
    if(op==Bulk::repeatEnd&&n.repeat>1)n.repeatEnd=jlimit(0,127,value)/127.f;
    return old!=n;
}

StepEdit editSteps(Track& draft, const Bar& bar, int pitch, int preferred, Range<int> range,
                   const StepCopy* copy, int budget, const std::set<int>& only = {},
                   Bulk operation=Bulk::erase, int value=0, bool withLoose=false) {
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
        std::map<int, std::map<int,double>> matches; // Note, and how far it moves.
        std::set<std::pair<int,int>> seen;
        for (int i = range.getStart(); i < range.getEnd(); ++i) {
            if (!only.empty() && !only.contains(i)) continue;
            const auto& hit = cells[(size_t)i];
            const int noteIndex=hit.editable(withLoose),home=hit.home(withLoose);
            if (noteIndex < 0) continue;
            const auto& part=draft.clips[(size_t)home];
            const auto& id=part.patternId;
            const auto group=id.isEmpty()?home:links.at(id).front();
            if(!seen.emplace(group,noteIndex).second)continue;
            double move=0;
            if(operation==Bulk::nudge){
                const auto& n=part.notes[(size_t)noteIndex];
                const double to=jlimit(0.,jmax(0.,part.length-minLength),bar.beat(i)+value/960.-part.start);
                if((move=to-n.start)==0)continue;
            }else if(operation!=Bulk::erase){
                auto n=part.notes[(size_t)noteIndex];
                if(!changeValue(n,operation,value))continue;
            }
            for(int ci:siblings(home))matches[ci].emplace(noteIndex,move);
            if (result.part < 0) result.part = home;
            ++result.count;
        }
        for (auto& [ci, indices] : matches) {
            auto& notes = draft.clips[(size_t)ci].notes;
            if(operation!=Bulk::erase){
                for(auto [ni,move]:indices){
                    auto& n=notes[(size_t)ni];
                    if(operation==Bulk::nudge){n.start+=move;continue;}
                    changeValue(n,operation,value);
                    // Repeats fill the step. A painted note is a little shorter than its cell.
                    const double room=draft.clips[(size_t)ci].length-n.start;
                    if(operation==Bulk::repeat&&n.repeat>1&&n.length<bar.step)n.length=jmax(n.length,jmin(bar.step,room));
                    else if(operation==Bulk::repeat&&n.repeat==1&&std::abs(n.length-bar.step)<tolerance)n.length=bar.step*.85;
                }
                continue;
            }
            size_t write=0;
            auto next=indices.begin();
            for(size_t read=0;read<notes.size();++read){
                if(next!=indices.end() && (size_t)next->first==read){++next;continue;}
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
    static constexpr int mixed=-100000;
    int count=0, velocity=-1, probability=-1, nudge=0, repeat=1, repeatEnd=0;
    bool allMuted=true;
    double from=0,to=0; // The step and the start of a single note.
    void add(const Hit& hit,double cell=0){
        const int ticks=hit.note>=0&&!hit.offGrid?0:roundToInt(hit.nudge*960),last=roundToInt(hit.repeatEnd*127);
        if(!count){nudge=ticks;repeat=hit.repeat;repeatEnd=last;from=cell;to=cell+ticks/960.;}
        if(nudge!=ticks)nudge=mixed;
        if(repeat!=hit.repeat)repeat=mixed;
        if(repeatEnd!=last)repeatEnd=mixed;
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
        for(auto* button:{&kit,&newSampler,&rowSettings,&editor,&setVel,&setProb,&muteSteps,&setNudge,&setRepeat,&looseNotes})editor21::style(*button,"field");
        for(auto* box:{&bars,&division,&note,&mode})editor21::style(*box);
        for(auto* field:{&number,&bulkVelocity,&bulkProbability,&bulkNudge,&bulkRepeat,&bulkRepeatEnd})editor21::style(*field);
        editor21::style(velocity);
        for (auto* control : std::initializer_list<Component*>{&play, &previous, &number, &next, &loop,
                &follow, &division, &bars, &kit, &newSampler, &mode, &rowSettings, &editor, &note, &velocity, &vertical, &horizontal,
                &selectButton, &copyButton, &pasteButton, &deleteButton})
            addAndMakeVisible(control);
        for (auto* b : {&play, &previous, &next, &loop, &follow, &kit, &newSampler, &rowSettings, &editor,
                        &selectButton, &copyButton, &pasteButton, &deleteButton})
            b->setWantsKeyboardFocus(false);
        bars.setComponentID("rackBars");
        bars.setTitle(ko("표시할 마디 수"));
        bars.setTooltip(ko("여러 마디를 이어서 선택하고 편집"));
        for(int n:{1,2,4,8})bars.addItem(String(n)+ko("마디"),n);
        bars.setSelectedId(studio.project.gridBars,dontSendNotification);
        bars.setScrollWheelEnabled(false);
        bars.onChange=[this]{changeGrid();};
        for(auto* b:{&setVel,&setProb,&muteSteps,&closeSelection,&setNudge,&setRepeat,&looseNotes}){
            addChildComponent(b);
            b->setWantsKeyboardFocus(false);
        }
        for(auto* field:{&bulkVelocity,&bulkProbability,&bulkNudge,&bulkRepeat,&bulkRepeatEnd}){
            addChildComponent(field);
            field->setJustification(Justification::centred);field->setIndents(4,0);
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
        bulkNudge.setInputRestrictions(4,"-0123456789");
        bulkNudge.setComponentID("rackNudge");bulkNudge.setTitle(ko("앞뒤 이동"));
        bulkRepeat.setInputRestrictions(1,"12345678");
        bulkRepeat.setComponentID("rackRepeat");bulkRepeat.setTitle(ko("연타"));
        bulkRepeatEnd.setComponentID("rackRepeatEnd");bulkRepeatEnd.setTitle(ko("연타 끝 세기"));
        bulkNudge.setTooltip(ko("칸에서 앞뒤로 옮길 양   960 tick = 4분음표\n칸 길이의 1/4까지 · 0은 칸 위치"));
        bulkRepeat.setTooltip(ko("한 칸을 나눠 치는 횟수   1~8"));
        bulkRepeatEnd.setTooltip(ko("마지막 타격의 세기   1~127 · 0은 같은 세기"));
        setNudge.setComponentID("rackSetNudge");setRepeat.setComponentID("rackSetRepeat");
        setNudge.onClick=[this]{commitNudge();};
        setRepeat.onClick=[this]{commitRepeat();};
        bulkNudge.onReturnKey=setNudge.onClick;
        bulkRepeat.onReturnKey=setRepeat.onClick;bulkRepeatEnd.onReturnKey=setRepeat.onClick;
        looseNotes.setComponentID("rackLoose");looseNotes.setClickingTogglesState(true);
        looseNotes.setTooltip(ko("격자에서 벗어난 음표도 편집"));
        looseNotes.onClick=[this]{grabKeyboardFocus();showValues();repaint();};
        for(auto* s:{&swing,&rowSwing}){
            addAndMakeVisible(s);editor21::style(*s);
            s->setSliderStyle(Slider::LinearHorizontal);s->setTextBoxStyle(Slider::TextBoxRight,false,48,24);
            s->setRange(0,100,1);s->setWantsKeyboardFocus(false);s->setScrollWheelEnabled(false);s->setTextValueSuffix("%");
            s->onDragStart=[this]{swinging=true;};
            s->onDragEnd=[this]{swinging=false;commitSwing();};
            s->onValueChange=[this]{if(!swinging)commitSwing();};
        }
        swing.setComponentID("rackSwing");swing.setTitle("Swing");swing.setDoubleClickReturnValue(true,0);
        swing.setTooltip(ko("트랙 Swing · 100%는 셋잇단"));
        rowSwing.setComponentID("rackRowSwing");rowSwing.setTitle(ko("행 Swing 적용량"));rowSwing.setDoubleClickReturnValue(true,100);
        rowSwing.setTooltip(ko("이 행에 적용할 Swing의 비율"));
        addAndMakeVisible(swingStep);editor21::style(swingStep);swingStep.setComponentID("rackSwingStep");
        swingStep.addItemList({"1/16","1/8"},1);swingStep.setScrollWheelEnabled(false);
        swingStep.setTooltip(ko("Swing을 적용할 칸"));
        swingStep.onChange=[this]{commitSwing();};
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
        number.setJustification(Justification::centred);number.setIndents(4,0);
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
        division.setSelectedId(studio.project.gridDivision, dontSendNotification);
        division.setScrollWheelEnabled(false);
        division.onChange = [this] { changeGrid(); };
        kit.onClick = [this] { addKit(); };
        kit.setTooltip(ko("General MIDI 드럼 키트 트랙 추가"));
        newSampler.setComponentID("gridNewSampler");
        newSampler.setTooltip(ko("새 트랙에 Drum Sampler 추가 · 기존 키트 편집은 트랙 선택 후 F4"));
        newSampler.onClick = [this] {
            if (canEdit()) studio.openDrumSampler(true);
        };
        mode.setComponentID("gridKeyMode");
        mode.setScrollWheelEnabled(false);
        mode.setTooltip(ko("이 트랙에서 펼쳐 볼 건반을 고릅니다."));
        mode.onChange=[this] {
            if (mode.getSelectedId()>0) setMode(mode.getSelectedId()-1);
        };
        rowSettings.setComponentID("gridKeyOptions");
        rowSettings.setTooltip(ko("건반 이름, 표시 목록 및 정렬 · 행 이름을 우클릭해도 열립니다."));
        rowSettings.onClick=[this] { rowMenu(active,rowSettings.getScreenBounds()); };
        note.setComponentID("gridInputKey");
        note.setScrollWheelEnabled(false);
        note.setTooltip(ko("입력 건반 선택 · 사용자 지정 목록에 없는 건반은 자동으로 추가합니다."));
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
        setSize(1040, 594);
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
        const bool narrow=getWidth()<810,compact=getWidth()<930;
        const int side=narrow?6:12;
        Rectangle<int> toolbar(side,11,getWidth()-2*side,30);
        auto place = [&](Component& c, int width) {
            c.setBounds(toolbar.removeFromLeft(width));
            toolbar.removeFromLeft(narrow?3:5);
        };
        place(play, 33);
        if (!compact) toolbar.removeFromLeft(43);
        place(previous,narrow?22:25);
        place(number,narrow?42:compact?46:64);
        place(next,narrow?22:25);
        place(bars, compact?69:80);
        place(loop, compact?103:112);
        place(follow, compact?55:76);
        place(division, compact?81:88);
        editor.setBounds(toolbar.removeFromRight(compact?81:98));
        toolbar.removeFromRight(6);
        newSampler.setBounds(toolbar.removeFromRight(compact?132:148));
        toolbar.removeFromRight(6);
        kit.setBounds(toolbar.removeFromRight(compact?64:88));
        kit.setButtonText(compact ? "+ GM" : "+ GM Kit");
        selectButton.setBounds(10, 50, 46, 23);
        copyButton.setBounds(61, 50, 46, 23);
        pasteButton.setBounds(112, 50, 77, 23);
        deleteButton.setBounds(194, 50, 45, 23);
        feedback.setBounds(getWidth() - 385, 49, 370, 25);
        updateScrollBars();
        const int base=getHeight()-footer;
        mode.setBounds(12, base+7, left - 128, 26);
        rowSettings.setBounds(left - 110, base+7, 96, 26);
        note.setBounds(12, base+39, left - 26, 26);
        velocity.setBounds(80, base+71, left - 94, 26);
        swing.setBounds(80, base+103, left - 160, 26);
        swingStep.setBounds(left - 76, base+103, 62, 26);
        rowSwing.setBounds(80, base+135, left - 94, 26);
        bulkNudge.setBounds(89,base+71,64,26);
        setNudge.setBounds(159,base+71,73,26);
        bulkRepeat.setBounds(50,base+103,34,26);
        bulkRepeatEnd.setBounds(130,base+103,44,26);
        setRepeat.setBounds(180,base+103,52,26);
        bulkVelocity.setBounds(89,base+7,64,26);
        bulkProbability.setBounds(89,base+39,64,26);
        setVel.setBounds(159,base+7,73,26);
        setProb.setBounds(159,base+39,73,26);
        muteSteps.setBounds(12,base+135,62,26);
        looseNotes.setBounds(78,base+135,78,26);
        closeSelection.setBounds(160,base+135,72,26);
    }

    String getTooltip() override {
        const auto p=getMouseXYRelative();
        if(p.x<0||p.y<top||p.y>=top+gridHeight())return {};
        const int i=firstRow+(p.y-top)/rowHeight;
        if(!isPositiveAndBelow(i,(int)rows.size()))return {};
        const auto& row=rows[(size_t)i];
        const int ti=indexFor(row.trackId);
        if(ti<0)return {};
        const auto& track=studio.project.tracks[(size_t)ti];
        if (p.x>=left) {
            if (row.lane==Lane::header) return ko("모든 건반의 요약 · 아래 건반 행에서 편집하세요.");
            if (row.lane==Lane::collapsed)
                return pitchCaption(track,row.pitch)+ko(" 입력 · 흐린 칸은 다른 건반의 음표입니다.");
            return {};
        }
        if (row.lane!=Lane::key) {
            if (p.x<34) return expanded(track)?ko("건반 접기"):ko("건반 펼치기");
            if (p.x<64) return ko("트랙 전체 음소거");
            if (p.x<94) return ko("트랙 전체 솔로");
            if (sampler(track) && p.x>=left-53) return ko("Drum Sampler 열기   F4");
        } else if (p.x<65) return ko("끌어서 순서 변경 · 사용자 지정 목록으로 전환됩니다.");
        return displayText(track.name)+"    "+pitchName(row.pitch)+"\n"+labelFor(track,row.pitch)
             + ko("\n우클릭 · 건반 설정");

    }

    void paint(Graphics& g) override {
        g.fillAll(editor21::base);
        g.setColour(editor21::surface);
        g.fillRect(0, 0, getWidth(), top);
        g.fillRect(0, top, left - 4, gridHeight());
        g.fillRect(0, getHeight() - footer, getWidth(), footer);
        if (getWidth()>=930) draw(g, ko("마디"), {previous.getX()-35, 11, 32, 30},editor21::secondary);
        if(selectedSteps.isEmpty()){
            draw(g, "Velocity", {13, getHeight() - footer + 71, 68, 26});
            draw(g, "Swing", {13, getHeight() - footer + 103, 68, 26});
            draw(g, ko("행 적용"), {13, getHeight() - footer + 135, 68, 26});
        }else {
            draw(g, ko("이동 tick"), {12,getHeight()-footer+71,76,26});
            draw(g, ko("연타"), {12,getHeight()-footer+103,38,26});
            draw(g, ko("끝 세기"), {86,getHeight()-footer+103,46,26});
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
        preparePaintCache();
        for (int i = firstRow; i < jmin(firstRow + visibleRows(), (int)rows.size()); ++i)
            paintRow(g, i, playingStep);
        if (rows.empty()) {
            draw(g, ko("Drum Sampler, GM 키트 또는 MIDI 트랙을 추가하세요."),
                 {left, top, gridWidth(), gridHeight()}, muted, Justification::centred);
        }
        if (activeIndex() >= 0 && active.editable())
            paintVelocity(g, active, playingStep);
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
        if (e.x<left && !graph && e.mods.isPopupMenu()) {
            selectRow(target,ti,ci);
            rowMenu(target,{e.getScreenX(),e.getScreenY(),1,1});
            return;
        }
        if (e.x<left && !graph && target.lane!=Lane::key) {
            if (e.x<34) { toggleLanes(ti,row); return; }
            selectRow(target,ti,ci);
            if (e.x<64) { studio.toggleTrackMute(); return; }
            if (e.x<94) { studio.toggleTrackSolo(); return; }
            if (sampler(track) && e.x>=left-53) { studio.openDrumSampler(false); return; }
        } else {
            selectRow(target,ti,ci);
        }
        if (e.x<left) {
            if (target.lane==Lane::key && e.x<65) {
                action=Action::reorder;
                dragRevision=studio.revision();
                anchorRow=row;
                dropRow=-1;
                follow.setToggleState(false,dontSendNotification);
            } else if (e.getNumberOfClicks() == 1) {
                studio.audio.preview(ti,target.pitch,(float)velocity.getValue()/127.f);
            }
            repaint();
            return;
        }
        if (sampler(track) && track.drumPads.empty() && track.clips.size()<=1
            && (track.clips.empty() || track.clips.front().notes.empty())) {
            studio.openDrumSampler(false);
            return;
        }
        if (!target.editable()) {
            report(track.grid.mode==2 && track.grid.custom.empty()
                ?ko("건반 설정에서 표시할 건반을 추가하세요.")
                :ko("요약 행입니다. 아래 건반 행에서 스텝을 편집하세요."));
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
        const int row=rowAt(e.y);
        if (row<0 || e.x<94 || e.x>=left || e.mods.isPopupMenu()) return;
        auto* track=studio.track();
        if (track && sampler(*track) && rows[(size_t)row].lane!=Lane::key) {
            if (e.x<left-53) studio.openDrumSampler(false);
        } else openPiano();
    }
    void mouseDrag(const MouseEvent& e) override {
        if (action == Action::none || !canEdit() || studio.revision() != dragRevision) {
            resetDrag();
            return;
        }
        if (action == Action::reorder) {
            if (e.getDistanceFromDragStart()<4) return;
            scrollSelection({left,e.y});
            int dest=rowAt(jlimit(top,top+visibleRows()*rowHeight-1,e.y));
            dropRow=dest>=0 && rows[(size_t)dest].lane==Lane::key
                && rows[(size_t)dest].trackId==active.trackId ? dest : -1;
            repaint();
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
        const int dest=action==Action::reorder && dragRevision==studio.revision() && canEdit() ? dropRow : -1;
        resetDrag();
        if(dest>=0 && dest!=anchorRow) moveKey(anchorRow,dest);
        if(select)showValues();
        if (pruneUsed && selectedRows.isEmpty()) rebuild();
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
        if (key.getKeyCode()==KeyPress::F4Key && !key.getModifiers().isAnyModifierKeyDown()
            && studio.track() && sampler(*studio.track())) {
            studio.openInstrument();
            return true;
        }
        if (number.hasKeyboardFocus(true) || velocity.hasKeyboardFocus(true) ||
            dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())) return false;
        const auto mods = key.getModifiers().getRawFlags();
        const auto code = key.getKeyCode();
        if (code=='A' && (mods==ModifierKeys::commandModifier ||
                          mods==(ModifierKeys::commandModifier|ModifierKeys::shiftModifier))) {
            sync();
            if (canEdit() && action == Action::none && activeIndex() >= 0 && active.editable()) {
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
        // As in the Piano Roll, without a selection the key does not silence the whole track.
        if (!mods && code=='M') { studio.showStatus(ko("Mute할 스텝을 먼저 선택하세요.")); return true; }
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
    static constexpr int top = 76, left = 274, footer = 168, rowHeight = 36;
    Studio& studio;
    TextButton play{ko("재생")}, previous{"<"}, next{">"}, loop{ko("한 마디 루프")}, follow{"Follow"};
    TextButton kit{"+ GM Kit"}, newSampler{"+ Drum Sampler"}, editor{"Piano Roll"}, rowSettings{ko("건반 설정")};
    TextButton selectButton{ko("선택")}, copyButton{ko("복사")}, pasteButton{ko("붙여넣기")}, deleteButton{ko("삭제")};
    Range<int> selectedSteps,selectedRows;
    StepMask pastedSteps;
    StepBlock clipboard;
    TextButton setVel{ko("적용")},setProb{ko("적용")},muteSteps{"Mute"},closeSelection{ko("선택 해제")},
               setNudge{ko("적용")},setRepeat{ko("적용")},looseNotes{ko("격자 밖")};
    TextEditor bulkVelocity,bulkProbability,bulkNudge,bulkRepeat,bulkRepeatEnd;
    Slider swing,rowSwing;
    ComboBox swingStep;
    bool swinging=false,showingSwing=false;
    int anchorRow=-1, dropRow=-1;
    bool pruneUsed=false;
    double lastScroll=0;
    Label feedback;
    double dismissAt = 0;
    TextEditor number;
    ComboBox division, bars, note, mode;
    Slider velocity;
    ScrollBar vertical{true}, horizontal{false};
    TrackScroll xScroll, yScroll;
    std::vector<Row> rows;
    std::map<String,int> headers;
    std::map<String,std::map<int,String>> pluginLabels;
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
        if(!selectedRows.contains(row)||!selectedSteps.contains(col)||!rows[(size_t)row].editable())return false;
        if(pastedSteps.empty())return true;
        const auto it=pastedSteps.find(row);
        return it!=pastedSteps.end()&&it->second.contains(col);
    }
    void cancelSelection() {
        resetDrag();
        selectButton.setToggleState(false,dontSendNotification);
        selectSteps({});
    }
    int anchorIndex()const {
        int i=selectedRows.isEmpty()?activeIndex():selectedRows.getStart();
        while (i>=0 && i<(int)rows.size() && !rows[(size_t)i].editable()) ++i;
        return i;
    }
    int roomForPaste(int first) const {
        int room=0;
        if(first>=0) for (int i=first;i<(int)rows.size() && room<(int)clipboard.rows.size();++i)
            room+=rows[(size_t)i].editable();
        return room;
    }
    void selectSteps(Range<int> steps,Range<int> lanes={},StepMask inserted={}) {
        selectedSteps=steps;
        selectedRows=lanes;
        pastedSteps=std::move(inserted);
        const bool chosen=!steps.isEmpty();
        for(auto* c:std::initializer_list<Component*>{&bulkVelocity,&bulkProbability,&setVel,&setProb,&muteSteps,&closeSelection,
                &bulkNudge,&setNudge,&bulkRepeat,&bulkRepeatEnd,&setRepeat,&looseNotes})
            c->setVisible(chosen);
        note.setVisible(!chosen);velocity.setVisible(!chosen);
        swing.setVisible(!chosen);rowSwing.setVisible(!chosen);swingStep.setVisible(!chosen);
        mode.setVisible(!chosen);rowSettings.setVisible(!chosen);
        updateStepButtons();
        if(action!=Action::select)showValues();
        repaint();
    }
    void updateStepButtons(){
        const int ti=indexFor(active.trackId);
        const bool valid=ti>=0 && canEdit() && active.editable();
        const bool selected=valid&&!selectedSteps.isEmpty();
        selectButton.setEnabled(valid);
        copyButton.setEnabled(selected);
        pasteButton.setEnabled(valid&&clipboard.fits(grid,selectedSteps.getStart(),roomForPaste(anchorIndex())));
        deleteButton.setEnabled(selected);
        for(auto* c:std::initializer_list<Component*>{&bulkVelocity,&bulkProbability,&setVel,&setProb,&muteSteps,
                &bulkNudge,&setNudge,&bulkRepeat,&bulkRepeatEnd,&setRepeat,&looseNotes})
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
            if (!row.editable()) continue;
            const int ti=indexFor(row.trackId);
            if(ti<0)continue;
            const auto& track=studio.project.tracks[(size_t)ti];
            if(track.frozenFile.isNotEmpty())continue;
            const auto cells=mapSteps(track,grid,row.pitch,preferred(ti));
            for(int col=selectedSteps.getStart();col<selectedSteps.getEnd();++col){
                const auto& hit=cells[(size_t)col];
                if(hit.editable(looseNotes.getToggleState())>=0&&inSelection(i,col))summary.add(hit,grid.beat(col));
            }
        }
        auto display=[&](TextEditor& field,int value){
            field.setTextToShowWhenEmpty(summary.count?ko("혼합"):String("-"),keyWhite);
            field.setText(!summary.count||value==StepSummary::mixed||(value<0&&&field!=&bulkNudge)?String():String(value),false);
        };
        display(bulkVelocity,summary.velocity);display(bulkProbability,summary.probability);
        display(bulkNudge,summary.nudge);display(bulkRepeat,summary.repeat);display(bulkRepeatEnd,summary.repeatEnd);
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
    void commitNudge(){
        const int most=roundToInt(grid.step*240);
        const auto text=bulkNudge.getText();
        const int value=text.getIntValue();
        if(!text.containsAnyOf("0123456789")||std::abs(value)>most){
            report(ko("이동은 -")+String(most)+"~"+String(most)+ko(" tick으로 입력하세요."));
            if(bulkNudge.isShowing()){bulkNudge.grabKeyboardFocus();bulkNudge.selectAll();}
            return;
        }
        grabKeyboardFocus();
        changeSelection(Bulk::nudge,value);
    }
    // One undo step for the number of hits and the last velocity.
    void commitRepeat(){
        const int hits=bulkRepeat.getText().getIntValue(),last=bulkRepeatEnd.getText().getIntValue();
        const bool ends=bulkRepeatEnd.getText().isNotEmpty();
        if(hits<1||hits>8||last>127){
            report(last>127?ko("끝 세기는 0~127로 입력하세요."):ko("연타는 1~8로 입력하세요."));
            return;
        }
        grabKeyboardFocus();
        changeSelection(Bulk::repeat,hits,hits>1&&ends?last:-1);
    }
    void showSwing(){
        const int ti=indexFor(active.trackId);
        const bool valid=ti>=0&&canEdit()&&!studio.project.tracks[(size_t)ti].reference&&studio.project.tracks[(size_t)ti].frozenFile.isEmpty();
        for(auto* c:std::initializer_list<Component*>{&swing,&swingStep})c->setEnabled(valid);
        rowSwing.setEnabled(valid&&active.editable()&&studio.project.tracks[(size_t)ti].groove.swing>0);
        if(swinging||ti<0)return;
        const auto& g=studio.project.tracks[(size_t)ti].groove;
        const ScopedValueSetter<bool> guard(showingSwing,true);
        swing.setValue(g.swing,dontSendNotification);
        swingStep.setSelectedId(g.eighths?2:1,dontSendNotification);
        const auto it=g.rows.find(active.pitch);
        rowSwing.setValue(it==g.rows.end()?100:it->second,dontSendNotification);
    }
    void commitSwing(){
        const int ti=indexFor(active.trackId);
        if(showingSwing||ti<0||!canEdit())return;
        auto next=studio.project.tracks[(size_t)ti].groove;
        next.swing=roundToInt(swing.getValue());next.eighths=swingStep.getSelectedId()==2;
        if(active.editable()){
            const int share=roundToInt(rowSwing.getValue());
            if(share==100)next.rows.erase(active.pitch);else next.rows[active.pitch]=share;
        }
        if(next==studio.project.tracks[(size_t)ti].groove)return;
        studio.checkpoint();
        studio.project.tracks[(size_t)ti].groove=std::move(next);
        studio.changed(true);
        sync();
    }
    void flattenTrack(int ti){
        if(const auto done=studio.flattenGroove11(ti);done.isNotEmpty()){rebuild();report(done);}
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
            if (!row.editable()) continue;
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
    void changeSelection(Bulk op,int value=0,int last=-1) {
        if(!canEdit()||action!=Action::none)return;
        const bool stale=studio.revision()!=seenRevision||studio.selectedTrack!=seenTrack||studio.selectedClip!=seenPart;
        const int visibleBar=barNumber;
        sync();
        if(stale||visibleBar!=barNumber)return;
        const bool paste=op==Bulk::paste;
        const int firstRowIndex=anchorIndex();
        if(firstRowIndex<0 || !active.editable() || (!paste&&selectedRows.isEmpty()))return;
        const int first=selectedSteps.getStart();
        if(paste){
            if(!clipboard.count){report(ko("먼저 스텝을 복사하세요."));return;}
            const int available=roomForPaste(firstRowIndex);
            if(!clipboard.fits(grid,first,available)){
                if((int)clipboard.rows.size()>available)report(ko("붙여넣을 행이 부족합니다."));
                else if(clipboard.rows.front().grid!=grid.step)report(ko("복사할 때와 격자를 맞추세요."));
                else report(ko("시작 칸을 옮기거나 표시할 마디 수를 늘리세요."));
                return;
            }
        }
        if(op==Bulk::mute)value=summary.count&&summary.allMuted?0:1;
        const auto span=paste?Range<int>(first,first+clipboard.rows.front().width):selectedSteps;
        auto lanes=selectedRows;
        if (paste) {
            int end=firstRowIndex;
            for (int remaining=(int)clipboard.rows.size(); remaining>0; ++end)
                if (rows[(size_t)end].editable()) --remaining;
            lanes={firstRowIndex,end};
        }
        // One draft per track, shared by all its drum rows. Validate every
        // row (including linked replicas) before committing any edits.
        std::map<int,Track> drafts;
        int budget=remainingNotes(),changed=0,focus=preferred(studio.selectedTrack);
        StepMask inserted;
        bool frozen=false;
        size_t clipRow=0;
        for(int i=lanes.getStart();i<lanes.getEnd();++i){
            const auto& row=rows[(size_t)i];
            if (!row.editable()) continue;
            const auto* source=paste?&clipboard.rows[clipRow++]:nullptr;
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
                                  mask==pastedSteps.end()?noMask:mask->second,op,value,looseNotes.getToggleState());
            if(op==Bulk::repeat&&last>=0){
                const auto ends=editSteps(draft,grid,row.pitch,target,span,source,budget,
                                          mask==pastedSteps.end()?noMask:mask->second,Bulk::repeatEnd,last,looseNotes.getToggleState());
                if(!result.count)result=ends;
            }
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
            rebuild();
            report(String(changed)+ko("개 삭제됨")+(frozen?ko("   ·   Freeze 제외"):String()));
        }else{
            // The steps just moved stay selected and stay editable.
            if(op==Bulk::nudge&&value)looseNotes.setToggleState(true,dontSendNotification);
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
        const auto head=headers.find(active.trackId);
        if (head==headers.end()) return -1;
        for (int i=head->second; i<(int)rows.size() && rows[(size_t)i].trackId==active.trackId; ++i)
            if (rows[(size_t)i]==active) return i;
        return -1;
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

    // Only visible lanes and the focused graph own cell buffers. Expanding
    // hundreds of tracks must not allocate a full grid for every MIDI pitch.
    std::map<int,Cells> hitCache;
    void preparePaintCache() {
        const int last=jmin(firstRow+visibleRows(),(int)rows.size());
        const int focus=activeIndex();
        for (auto it=hitCache.begin();it!=hitCache.end();) {
            const int i=it->first;
            if (i!=focus && (i<firstRow || i>=last)) it=hitCache.erase(it);
            else ++it;
        }
        struct Batch { LaneBatch lanes{}; Cells* overview=nullptr; int focus=-1; };
        std::map<int,Batch> batches;
        auto add=[&](int i) {
            if (i<0 || hitCache.contains(i)) return;
            const auto& row=rows[(size_t)i];
            const int ti=indexFor(row.trackId);
            if (ti<0) return;
            auto& batch=batches[ti];
            if (row.lane==Lane::key) batch.lanes[(size_t)row.pitch]=&hitCache[i];
            else { batch.overview=&hitCache[i]; batch.focus=row.pitch; }
        };
        for (int i=firstRow;i<last;++i) add(i);
        add(focus);
        for (const auto& [ti,batch]:batches)
            mapLanes(studio.project.tracks[(size_t)ti], grid, preferred(ti), batch.lanes,
                     batch.overview, batch.focus);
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
            if (row.lane!=Lane::key) {
                g.setColour(selected?ink:colour);
                pixel::centred(g,row.lane==Lane::header?pixel::folderOpen:pixel::folderClosed,19.f,y+18.f);
                toggle(35,track.mute,"M",warning);
                toggle(65,track.solo,"S",trackColour(4));
                draw(g,displayText(track.name),{98,y+1,left-155,18},selected?ink:colour.interpolatedWith(ink,.19f));
                if (sampler(track)) {
                    Rectangle<int> pad(left-50,y+6,39,24);
                    g.setColour(editor21::field);g.fillRoundedRectangle(pad.toFloat(),3);
                    draw(g,"F4",pad,accent,Justification::centred);
                } else draw(g,pitchName(row.pitch),{left-55,y+1,45,18},editor21::secondary,Justification::centredRight);
                g.setFont(FontOptions(12));
                g.setColour(editor21::secondary);
                auto detail=soundLabel(track);
                if (sampler(track)) {
                    detail=track.drumPads.empty()?ko("F4 · 샘플 추가"):row.lane==Lane::collapsed
                        ?pitchCaption(track,row.pitch):String(track.drumPads.size())+ko(" 패드");
                } else if (row.lane==Lane::collapsed && percussion(track)) detail=labelFor(track,row.pitch);
                if (track.frozenFile.isNotEmpty()) detail="Freeze";
                g.drawText(detail,98,y+18,left-(sampler(track)?152:106),16,Justification::centredLeft,true);
            } else {
                g.setColour(colour.withAlpha(.55f));
                g.drawVerticalLine(19,(float)y,(float)y+rowHeight);
                g.drawHorizontalLine(y+18,19.f,32.f);
                g.setColour(editor21::secondary);
                pixel::centred(g,{"#.#","...","#.#","...","#.#"},48.f,y+18.f);
                const auto label=labelFor(track,row.pitch), pitch=pitchName(row.pitch);
                draw(g,pitch,{66,y,48,rowHeight},selected?ink:colour);
                if(label!=pitch)
                    draw(g,label,{114,y,left-122,rowHeight},selected?ink:editor21::secondary);
                else {
                    g.setFont(FontOptions(12));g.setColour(editor21::secondary);
                    g.drawText("MIDI "+String(row.pitch),114,y,left-122,rowHeight,Justification::centredLeft,true);
                }
            }
        }
        const auto& cells=hitCache.at(i);
        for (int col = firstStep; col < firstStep + visibleSteps(); ++col) {
            const auto& hit = cells[(size_t)col];
            const auto cell=cellRect(col,y,rowHeight);
            if(!g.clipRegionIntersects(cell))continue;
            auto r = cell.toFloat().reduced(2, 5);
            const auto& m=grid.measure(col);
            const int beat=(int)std::floor((col-m.first)*grid.step*m.denominator/4.+tolerance);
            const auto off = beat % 2 == 0 ? editor21::field : editor21::divider.interpolatedWith(line,.24f);
            const auto fill = hit.note < 0 ? (hit.other ? off.interpolatedWith(colour,.27f) : off)
                                           : off.interpolatedWith(colour, .50f + .5f * hit.strength);
            if (row.lane==Lane::header) r=r.reduced(0.f,6.f);
            g.setColour(track.mute||hit.muted ? bg.interpolatedWith(fill, .48f) : fill);
            g.fillRoundedRectangle(r, 3);
            if (hit.note<0 && hit.loose>=0) {
                // A note beside the grid stands where it sounds.
                const float x=jlimit(r.getX(),r.getRight()-4,r.getX()+(float)(hit.nudge/grid.step)*r.getWidth()+(hit.nudge<0?r.getWidth()*.25f:0.f));
                g.setColour(colour.withAlpha(.45f+.5f*hit.strength));
                g.fillRect(x,r.getY()+3,r.getRight()-x-2,r.getHeight()-6);
                g.setColour(warning);
                g.fillRect(x,r.getY()+3,2.f,r.getHeight()-6);
            }
            if (hit.repeat>1 && (hit.note>=0||hit.loose>=0) && r.getWidth()>=hit.repeat*3) {
                g.setColour(bg.withAlpha(.8f));
                for (int k=1;k<hit.repeat;++k) g.fillRect(r.getX()+r.getWidth()*k/hit.repeat-.5f,r.getY()+4,1.5f,r.getHeight()-8);
            }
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
            if (hit.other) {
                g.setColour(hit.note>=0?keyBlack.withAlpha(.8f):colour);
                g.fillRect(r.getX()+2,r.getY()+2,2.f,r.getHeight()-4.f);
            }
            if (hit.offGrid || hit.otherOffGrid) {
                g.setColour(warning);
                g.fillRect(roundToInt(r.getRight())-6, roundToInt(r.getY())+2, 4, 4);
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
        if (i==dropRow && i!=anchorRow) {
            g.setColour(accent);
            g.fillRect(4,y+(i>anchorRow?rowHeight-2:0),getWidth()-24,2);
        }
    }

    void paintVelocity(Graphics& g, const Row& row, int playingStep) {
        const int ti = indexFor(row.trackId);
        if (ti < 0) return;
        const auto graph = graphBounds();
        const auto colour = displayTrackColour(studio.project.tracks[(size_t)ti].colour);
        const auto& cells = hitCache.at(activeIndex());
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
            g.setColour(col == playingStep ? ink : hit.note < 0 && hit.loose < 0 ? line : colour);
            for(int k=0;k<hit.repeat;++k){
                const float level=hit.repeat>1&&hit.repeatEnd>0?hit.strength+(hit.repeatEnd-hit.strength)*k/(hit.repeat-1):hit.strength;
                const int height = jmax(2, roundToInt(level * graph.getHeight()));
                const int x=bounds.getX()+bounds.getWidth()*k/hit.repeat;
                g.fillRect(x,graph.getBottom()-height,jmax(1,bounds.getX()+bounds.getWidth()*(k+1)/hit.repeat-x-(k+1<hit.repeat)),height);
            }
        }
        // The step a single note belongs to, and how far it is from it.
        if(summary.count==1&&!selectedSteps.isEmpty()){
            const auto& m=grid.measure(grid.cellAt(summary.from));
            const double ms=1000*(studio.project.secondsAt(summary.to)-studio.project.secondsAt(summary.from));
            const auto text=ko("칸 ")+String(grid.cellAt(summary.from)-m.first+1)+"   "+(summary.nudge>0?"+":"")+String(summary.nudge)+" tick   "
                +(ms>0?"+":"")+String(ms,1)+" ms";
            const auto box=graph.withHeight(22).withWidth(jmin(graph.getWidth(),230));
            g.setColour(editor21::surface);g.fillRect(box);
            draw(g,text,box.reduced(6,0),summary.nudge?accent:editor21::secondary);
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
    String labelFor(const Track& track, int n) const {
        auto it=pluginLabels.find(track.id);
        return keyLabel(track,n,it==pluginLabels.end()?nullptr:&it->second);
    }
    String pitchCaption(const Track& track,int n) const {
        const auto pitch=pitchName(n), name=labelFor(track,n);
        return name.isEmpty() || pitch==name ? pitch : pitch+ko(" · ")+name;
    }
    // Bring a whole track into view, not just its chosen key at the bottom edge.
    void showLanes(const String& id) {
        const auto it=headers.find(id);
        if (it==headers.end()) return;
        const int head=it->second, page=visibleRows(), focus=activeIndex();
        int end=head+1;
        while (end<(int)rows.size() && rows[(size_t)end].trackId==id) ++end;
        if (end<=firstRow+page || focus>=head+page) return;
        firstRow=jmin(head,end-page);
        if (firstRow<head && end-head>=page) firstRow=head;
        updateScrollBars();
    }
    void selectRow(Row row,int ti,int ci) {
        if (studio.selectedTrack != ti || studio.selectedClip != ci) {
            studio.arrangement.clearSelection();
            studio.select(ti, ci);
            hitCache.clear();
        }
        seenTrack=ti;
        seenPart=ci;
        auto& t=studio.project.tracks[(size_t)ti];
        if (row.lane==Lane::header) row=focusRow(t.id);
        if (active!=row) {
            const bool changeTrack=active.trackId!=row.trackId;
            active=row;
            if (row.editable() && row.pitch!=t.grid.pitch) {
                t.grid.pitch=row.pitch;
                t.grid.source=gridSource(t);
                if (auto it=headers.find(t.id);it!=headers.end()) {
                    rows[(size_t)it->second].pitch=row.pitch;
                    hitCache.erase(it->second);
                }
            }
            selectSteps({});
            if (changeTrack && t.instrument=="vst3" && !pluginLabels.contains(t.id)) cacheNames(t,ti);
            if (changeTrack || note.indexOfItemId(row.pitch+1)<0) updateNoteMenu();
            else note.setSelectedId(row.pitch+1,dontSendNotification);
        }
        editor.setEnabled(partForRow(ti)>=0);
        repaint();
    }
    void updateNoteMenu() {
        note.clear(dontSendNotification);
        mode.clear(dontSendNotification);
        const int ti=indexFor(active.trackId);
        mode.setEnabled(ti>=0);
        rowSettings.setEnabled(ti>=0);
        note.setEnabled(ti>=0);
        note.setTextWhenNothingSelected(ko("트랙 없음"));
        editor.setEnabled(ti>=0 && partForRow(ti)>=0);
        if (ti<0) return;
        const auto& t=studio.project.tracks[(size_t)ti];
        auto keys=playableKeys(t);
        mode.addItemList({ko("전체 건반"),ko("사용 중인 건반"),ko("사용자 지정")},1);
        if (percussion(t)) mode.addItem(ko("기본 드럼"),4);
        mode.setSelectedId(laneMode(t,keys)+1,dontSendNotification);
        note.setTitle(ko("입력 건반 선택"));
        if (keys.none() && sampler(t)) {
            note.setTextWhenNothingSelected(ko("F4 · 샘플을 추가하세요"));
            note.setEnabled(false);
            return;
        }
        keys.set((size_t)active.pitch);
        for (int n=0;n<128;++n)
            if (keys[(size_t)n]) note.addItem(pitchCaption(t,n),n+1);
        note.setSelectedId(active.pitch+1,dontSendNotification);
    }

    // UI-only changes are serialised with the project. They never rebuild
    // the audio graph, split a clip, or insert phantom notes into a pattern.
    void viewChanged(Track& t,bool reveal=true) {
        t.grid.source=gridSource(t);
        studio.gridViewChanged();
        rebuild();
        if (reveal) showRow(activeIndex());
        grabKeyboardFocus();
    }
    void toggleLanes(int ti,int row) {
        auto& t=studio.project.tracks[(size_t)ti];
        const int originalOffset=row-firstRow;
        selectRow(rows[(size_t)row],ti,partForRow(ti));
        t.grid.expanded=expanded(t)?0:1;
        viewChanged(t,false);
        // Anchor the clicked header so that opening a keyboard does not
        // unexpectedly jump the scrollbar to middle C.
        firstRow=headers.at(t.id)-originalOffset;
        if (t.grid.expanded && originalOffset>=visibleRows()-1) firstRow=headers.at(t.id);
        updateScrollBars();
    }
    void setMode(int next) {
        const int ti=indexFor(active.trackId);
        if (ti<0 || !canEdit() || next<0 || next>3) { updateNoteMenu(); return; }
        auto& t=studio.project.tracks[(size_t)ti];
        if (laneMode(t,playableKeys(t))==next && expanded(t)) return;
        studio.checkpoint();
        if (next==1) {
            const auto used=playedKeys(t);
            if (used.any() && !used[(size_t)active.pitch]) t.grid.pitch=firstKey(used);
        }
        if (next==2 && t.grid.custom.empty()) t.grid.custom.push_back(active.pitch);
        if (next==2 && std::find(t.grid.custom.begin(),t.grid.custom.end(),active.pitch)==t.grid.custom.end())
            t.grid.pitch=t.grid.custom.front();
        t.grid.mode=next==3?-1:next;
        t.grid.expanded=1;
        viewChanged(t);
    }
    void choosePitch() {
        const int ti=indexFor(active.trackId);
        const int pitch=note.getSelectedId()-1;
        if (!isPositiveAndBelow(pitch,128) || ti<0 || !canEdit()) { updateNoteMenu(); return; }
        auto& t=studio.project.tracks[(size_t)ti];
        if (t.grid.mode==2 && std::find(t.grid.custom.begin(),t.grid.custom.end(),pitch)==t.grid.custom.end()) {
            studio.checkpoint();
            t.grid.custom.push_back(pitch);
        }
        t.grid.pitch=pitch;
        if (studio.selectedTrack!=ti) studio.select(ti,partForRow(ti));
        viewChanged(t);
        studio.audio.preview(ti,pitch,(float)velocity.getValue()/127.f);
    }
    void moveKey(int from,int to) {
        if (!isPositiveAndBelow(from,(int)rows.size()) || !isPositiveAndBelow(to,(int)rows.size())) return;
        const auto src=rows[(size_t)from], dest=rows[(size_t)to];
        if (src.lane!=Lane::key || src.trackId!=dest.trackId || dest.lane!=Lane::key || from==to) return;
        const int ti=indexFor(src.trackId);
        if (ti<0) return;
        auto& t=studio.project.tracks[(size_t)ti];
        const auto first=headers.at(t.id)+1;
        std::vector<int> order;
        for(int i=first;i<(int)rows.size() && rows[(size_t)i].trackId==t.id;++i)
            order.push_back(rows[(size_t)i].pitch);
        order.erase(order.begin()+(from-first));
        order.insert(order.begin()+(to-first),src.pitch);
        studio.checkpoint();
        t.grid.mode=2;
        t.grid.custom=std::move(order);
        t.grid.pitch=src.pitch;
        viewChanged(t);
    }
    void rowMenu(Row row,Rectangle<int> anchor) {
        const int ti=indexFor(row.trackId);
        if (ti<0 || !canEdit()) return;
        const auto& t=studio.project.tracks[(size_t)ti];
        const int pitch=row.pitch;
        const bool listed=std::find(t.grid.custom.begin(),t.grid.custom.end(),pitch)!=t.grid.custom.end();
        PopupMenu menu;
        menu.addSectionHeader(pitchCaption(t,pitch));
        if (sampler(t)) menu.addItem(1,ko("Drum Sampler 열기    F4"));
        if(t.groove.swing>0||groove::repeats(t))menu.addItem(7,ko("연타와 Swing을 음표로 펼치기"),t.frozenFile.isEmpty());
        menu.addItem(2,ko("건반 이름 변경…"));
        menu.addItem(3,ko("기본 이름으로 복원"),t.grid.names.contains(pitch));
        menu.addSeparator();
        menu.addItem(4,ko("사용자 지정에 추가"),!listed);
        menu.addItem(5,ko("사용자 지정에서 제거"),listed);
        menu.addItem(6,ko("표시된 행으로 목록 교체"),expanded(t));
        PopupMenu keys;
        const auto available=playableKeys(t);
        for (int start=0;start<128;start+=12) {
            PopupMenu octave;
            const int end=jmin(127,start+11);
            for (int n=start;n<=end;++n) if (available[(size_t)n]) {
                const bool exists=std::find(t.grid.custom.begin(),t.grid.custom.end(),n)!=t.grid.custom.end();
                octave.addItem(100+n,pitchCaption(t,n),!exists,exists);
            }
            if (octave.getNumItems()) keys.addSubMenu(pitchName(start)+" - "+pitchName(end),octave);
        }
        if (keys.getNumItems()) menu.addSubMenu(ko("다른 건반 추가"),keys);
        const auto id=t.id, source=gridSource(t);
        menu.showMenuAsync(PopupMenu::Options().withTargetScreenArea(anchor).withParentComponent(nullptr),
            [safe=Component::SafePointer<ChannelRack>(this),id,source,pitch](int actionId){
                if (!safe || !actionId || !safe->canEdit()) return;
                safe->sync();
                const int index=safe->indexFor(id);
                if (index<0 || safe->active.trackId!=id) return;
                auto& track=safe->studio.project.tracks[(size_t)index];
                if (gridSource(track)!=source) return;
                if (actionId==1) {
                    if (safe->studio.selectedTrack!=index) safe->studio.select(index,safe->partForRow(index));
                    safe->studio.openDrumSampler(false);
                    return;
                }
                if (actionId==2) { safe->renameKey(track,pitch); return; }
                if (actionId==7) { safe->flattenTrack(index); return; }
                auto& state=track.grid;
                safe->studio.checkpoint();
                if (actionId==3) state.names.erase(pitch);
                else {
                    if (actionId==5) {
                        std::erase(state.custom,pitch);
                        if (state.pitch==pitch || state.pitch<0)
                            state.pitch=state.custom.empty()?-1:state.custom.front();
                    } else if (actionId==6) {
                        state.custom=visiblePitches(track,playableKeys(track),pitch);
                    } else {
                        const int key=actionId>=100?actionId-100:pitch;
                        if (std::find(state.custom.begin(),state.custom.end(),key)==state.custom.end())
                            state.custom.push_back(key);
                        state.pitch=key;
                    }
                    state.expanded=1;
                    state.mode=2;
                }
                safe->viewChanged(track);
            });
    }
    void renameKey(const Track& t,int pitch) {
        const auto id=t.id,source=gridSource(t);
        auto* prompt=new AlertWindow(ko("건반 이름 변경"),pitchName(pitch),MessageBoxIconType::NoIcon,this);
        prompt->addTextEditor("name",labelFor(t,pitch),ko("표시 이름"));
        prompt->getTextEditor("name")->setInputRestrictions(96);
        prompt->addButton(ko("적용"),1,KeyPress(KeyPress::returnKey));
        prompt->addButton(ko("취소"),0,KeyPress(KeyPress::escapeKey));
        prompt->enterModalState(true,ModalCallbackFunction::create(
            [safe=Component::SafePointer<ChannelRack>(this),prompt,id,source,pitch](int result) {
                if (result!=1 || !safe || !safe->canEdit()) return;
                const auto ti=safe->indexFor(id);
                if (ti<0) return;
                auto& track=safe->studio.project.tracks[(size_t)ti];
                if (gridSource(track)!=source) return;
                const auto name=prompt->getTextEditorContents("name").trim();
                if (name==safe->labelFor(track,pitch)) return;
                safe->studio.checkpoint();
                if (name.isEmpty()) track.grid.names.erase(pitch);
                else track.grid.names[pitch]=name;
                safe->viewChanged(track);
            }),true);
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
        if (dropRow>=0) { dropRow=-1; repaint(); }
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
            if (action==Action::erase && expanded(track) && laneMode(track,playableKeys(track))==1)
                pruneUsed=true;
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
    void changeGrid() {
        if (canEdit()) {
            studio.project.gridDivision=division.getSelectedId();
            studio.project.gridBars=bars.getSelectedId();
            studio.gridViewChanged();
        }
        firstStep=0;
        refreshGrid();
        grabKeyboardFocus();
    }
    void refreshGrid() {
        bars.setSelectedId(studio.project.gridBars,dontSendNotification);
        division.setSelectedId(studio.project.gridDivision,dontSendNotification);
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

    Row focusRow(const String& id) const {
        auto entry=headers.find(id);
        if(entry==headers.end()) return {};
        const auto& head=rows[(size_t)entry->second];
        if(head.lane!=Lane::header) return head;
        const int first=entry->second+1;
        for(int i=first;i<(int)rows.size() && rows[(size_t)i].trackId==id;++i)
            if(rows[(size_t)i].pitch==head.pitch) return rows[(size_t)i];
        if(first<(int)rows.size() && rows[(size_t)first].trackId==id) return rows[(size_t)first];
        return head;
    }
    void cacheNames(const Track& track,int ti) {
        // Query JUCE only during a UI rebuild. In particular no calls are
        // made from the audio callback, per-cell painting or the playhead.
        if (track.instrument!="vst3" || (!expanded(track) && ti!=studio.selectedTrack)) return;
        const auto plugin=studio.audio.retainProcessor22(ti);
        if(!plugin) return;
        auto& labels=pluginLabels[track.id];
        const auto channel=jlimit(1,16,track.midiChannel);
        for(int n=0;n<128;++n)
            if(auto name=plugin->getNameForMidiNoteNumber(n,channel);name && name->isNotEmpty())
                labels[n]=name->substring(0,96);
    }
    void rebuild() {
        auto& tracks=studio.project.tracks;
        pruneUsed=false;
        const auto laneCount=[this](const String& id) {
            return std::count_if(rows.begin(),rows.end(),[&](const Row& r){return r.trackId==id;});
        };
        const auto shown=laneCount(active.trackId);
        rows.clear(); headers.clear(); trackIndices.clear(); pluginLabels.clear();
        for (auto& track:tracks) {
            const auto ti=(int)(&track-tracks.data());
            trackIndices.emplace(track.id,ti);
            if (track.instrument=="audio") continue;
            if (track.grid.source.isNotEmpty() && track.grid.source!=gridSource(track))
                track.grid={};
            const auto keys=playableKeys(track);
            int pitch=inputPitch(track,keys);
            if (!keys[(size_t)pitch] && keys.any() && laneMode(track,keys)==0)
                pitch=firstKey(keys);
            if (track.grid.mode==2 && !track.grid.custom.empty() &&
                std::find(track.grid.custom.begin(),track.grid.custom.end(),pitch)==track.grid.custom.end())
                pitch=track.grid.custom.front();
            const bool open=expanded(track);
            headers.emplace(track.id,(int)rows.size());
            rows.push_back({track.id,pitch,open?Lane::header:Lane::collapsed});
            if (open)
                for (int n:visiblePitches(track,keys,pitch))
                    if (isPositiveAndBelow(n,128)) rows.push_back({track.id,n,Lane::key});
            cacheNames(track,ti);
        }
        const bool trackChanged=seenTrack!=studio.selectedTrack;
        seenTrack=studio.selectedTrack;
        seenPart=studio.selectedClip;
        seenRevision=studio.revision();
        const auto previousFocus=active;
        if (auto* t=studio.track();t && headers.contains(t->id)) active=focusRow(t->id);
        else active=rows.empty()?Row{}:focusRow(rows.front().trackId);
        kit.setEnabled(tracks.size()<limits21::tracks);
        newSampler.setEnabled(tracks.size()<limits21::tracks);
        refreshGrid();
        updateNoteMenu();
        if (trackChanged || previousFocus!=active) showRow(activeIndex());
        const auto* selected=studio.track();
        if (trackChanged || (selected && sampler(*selected) && laneCount(active.trackId)>shown)) showLanes(active.trackId);
    }
    void sync() {
        const bool editable = canEdit();
        updateStepButtons();
        showSwing();
        kit.setEnabled(editable && studio.project.tracks.size() < limits21::tracks);
        newSampler.setEnabled(editable && studio.project.tracks.size() < limits21::tracks);
        loop.setEnabled(editable && grid.end - grid.start >= 1);
        loop.setToggleState(!studio.inPatternMode() && loopingThisBar(), dontSendNotification);
        if (studio.busy()) return;
        const auto* selected=studio.track();
        bool padChanged=false;
        if (selected && sampler(*selected) && active.trackId==selected->id) {
            const int key=selected->grid.pitch;
            const auto& custom=selected->grid.custom;
            const bool shown=selected->grid.mode!=2 || std::find(custom.begin(),custom.end(),key)!=custom.end();
            padChanged=expanded(*selected)!=(active.lane!=Lane::collapsed)
                || (shown && (key!=active.pitch || active.lane==Lane::header)
                    && selected->drumPads.contains(key));
        }
        if (studio.revision()!=seenRevision || studio.selectedTrack!=seenTrack || studio.selectedClip!=seenPart || padChanged)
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
    // A collapsed step can contain a chord and an off-grid hit. Editing the
    // focused key must leave the long note, other voices and timing intact.
    {
        Track t;
        t.instrument="vst3";
        auto& part=t.clips.emplace_back();
        part.length=8;
        part.notes={{0,1.5,60,.66f},{0,.4,64,.77f},{.09,.25,67,.88f},{5,.5,72,.75f}};
        const auto original=part;
        const Bar bar{0,4,.25,16,{{0,0,4}}};
        LaneBatch batch{};
        Cells c,e,g,overview;
        batch[60]=&c; batch[64]=&e; batch[67]=&g;
        mapLanes(t,bar,0,batch,&overview,60);
        if (c[0].note!=0 || e[0].note!=1 || g[0].note!=-1 || !g[0].offGrid ||
            overview[0].note!=0 || overview[0].offGrid || !overview[0].other ||
            !overview[0].otherOffGrid || original!=part) return false;
        mapLanes(t,bar,0,batch,&overview,65);
        if (overview[0].note!=-1 || !overview[0].other || overview[0].offGrid ||
            !writeStep(part,overview[0],0,.25,65,Action::paint,.81f) ||
            !writeStep(part,mapSteps(t,bar,65,0)[0],0,.25,65,Action::erase,0) ||
            part!=original) return false;
        const auto keys=playableKeys(t);
        if (!keys.all() || expanded(t) || visiblePitches(t,keys,60)!=std::vector<int>{60,64,67,72}) return false;
        t.grid.mode=0;
        if (visiblePitches(t,keys,60).size()!=128) return false;
        t.grid.mode=2; t.grid.custom={72,67,60}; t.grid.names[67]="Rim";
        if (visiblePitches(t,keys,60)!=t.grid.custom || keyLabel(t,67)!="Rim" || original!=part) return false;
        t.grid.names.clear();
        const std::map<int,String> vst{{67,"Drum"}};
        if (keyLabel(t,67,&vst)!="Drum" || keyLabel(t,66,&vst)!=pitchName(66)) return false;
        t.instrument="drumsampler"; t.grid={};
        t.drumPads[36].file="kick.wav"; t.drumPads[36].name="Kick";
        t.drumPads[42].file="hat.wav";
        if (!expanded(t) || visiblePitches(t,playableKeys(t),36)!=std::vector<int>{36,42} ||
            keyLabel(t,36)!="Kick" || keyLabel(t,42)!="hat") return false;
        t.instrument="gm";t.midiChannel=10;
        if (!expanded(t) || playableKeys(t).count()!=47 || keyLabel(t,38)!="Snare") return false;
        t.instrument="vcsl";t.samplePatch="Membranophones/Struck Membranophones/Bass Drum 2.sfz";
        const auto patches=samplePatches(t.instrument);
        if (patches.contains(t.samplePatch)) {
            const auto bass=playableKeys(t);
            if (bass.count()!=11 || !bass[60] || !bass[70] || visiblePitches(t,bass,60).size()!=11) return false;
        }
        t.samplePatch="Idiophones/Struck Idiophones/Hi-Hat Cymbal.sfz";
        if (patches.contains(t.samplePatch) && playableKeys(t).count()!=5) return false;
        t.instrument="vsco2";t.samplePatch="GM-StylePerc.sfz";
        if (samplePatches(t.instrument).contains(t.samplePatch)) {
            const auto perc=playableKeys(t);
            if (!perc[36] || !perc[38] || !perc[42] || perc[43] || !expanded(t)) return false;
        }
    }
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
    {
        // Value edits reach a note beside the grid only when they are asked to.
        Track t;t.clips.resize(2);t.clips[0].length=t.clips[1].length=4;t.clips[1].start=4;
        t.clips[0].patternId=t.clips[1].patternId="link";
        t.clips[0].notes=t.clips[1].notes={{.25,.2125,36,.5f},{1.03,.2,36,.5f},{1.94,.2,36,.5f},{2.4,.2,36,.5f}};
        const auto original=t.clips;
        const auto one=barGrid(Project{},1,.25);
        const auto map=mapSteps(t,one,36,0);
        if(map[1].note!=0||map[1].offGrid||map[4].note>=0||map[4].loose!=1||std::abs(map[4].nudge-.03)>1.e-9||!map[4].offGrid||
           map[8].loose!=2||map[7].offGrid||map[9].loose>=0||!map[9].offGrid)return false;
        auto edit=[&](Bulk op,int value,Range<int> cells,bool loose){return editSteps(t,one,36,0,cells,nullptr,100,{},op,value,loose).count;};
        if(edit(Bulk::velocity,100,{2,16},false)||t.clips!=original||edit(Bulk::velocity,100,{2,16},true)!=2||t.clips[1].notes[3]!=original[1].notes[3])return false;
        t.clips=original;
        if(edit(Bulk::nudge,0,{4,9},true)!=2||t.clips[0].notes[1].start!=1||t.clips[1].notes[2].start!=2)return false;
        if(edit(Bulk::nudge,-60,{1,2},false)!=1||std::abs(t.clips[1].notes[0].start-.1875)>1.e-9||mapSteps(t,one,36,0)[1].loose!=0)return false;
        if(edit(Bulk::repeat,4,{4,5},false)!=1||edit(Bulk::repeatEnd,127,{4,5},false)!=1||t.clips[1].notes[1].repeat!=4||
           t.clips[1].notes[1].repeatEnd!=1||t.clips[0].notes[1].length!=.25||edit(Bulk::repeatEnd,90,{8,9},false))return false;
        if(edit(Bulk::repeat,1,{4,5},false)!=1||t.clips[0].notes[1].repeatEnd!=0||t.clips[0].notes[1].length>.22)return false;
    }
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
