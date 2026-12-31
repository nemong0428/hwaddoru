#include "EditOps.h"
#include "Mpe22.h"
#include "SongSections.h"
#include "SampleLibrary.h"
namespace hw::edit {
using namespace juce;
bool trimPart(Clip& c,double length,bool allowLoss){
    if(!std::isfinite(length)||length<.01||c.start+length>65536)return false;
    const bool losesNotes=std::any_of(c.notes.begin(),c.notes.end(),[&](const auto& n){return n.start+n.length>length;});
    const bool losesTake=length<c.length&&std::any_of(c.takes.begin(),c.takes.end(),[&](const auto& take){
        return std::any_of(take.notes.begin(),take.notes.end(),[&](const auto& n){return n.start+n.length>length;});});
    const bool losesCC=std::any_of(c.controls.begin(),c.controls.end(),[&](const auto& e){return e.beat>=length&&length<c.length;});
    if(!allowLoss&&(losesNotes||losesCC||losesTake))return false;
    if(length<c.length){
        if(!c.takes.empty()){Clip kept;sections::takes(c,kept,0.,length);c.takes=std::move(kept.takes);}
        if(losesCC){
            Clip kept;
            sections::controls(c,kept,0.,length);
            c.controls=std::move(kept.controls);
        }
        std::erase_if(c.notes,[&](const auto& n){return length-n.start<sections::eps*.999;});
        for(auto& n:c.notes)sections::sliceNote(n,0.,length);
    }
    c.length=length;
    return true;
}
std::vector<Note> copy(const Clip& c,const Selection& selection){std::vector<Note> out;double first=1.e9;for(int i:selection)if(isPositiveAndBelow(i,(int)c.notes.size())){out.push_back(c.notes[(size_t)i]);first=jmin(first,out.back().start);}for(auto&n:out)n.start-=first;return out;}
Selection paste(Clip& c,const std::vector<Note>& notes,double beat){
    Selection result;
    if(!std::isfinite(beat))return result;
    beat=jmax(0.,beat);
    for(auto n:notes){
        n.start+=beat;
        if(n.start<0||c.length-n.start<sections::eps*.999||n.length<=0)continue;
        sections::sliceNote(n,0.,c.length);
        result.insert((int)c.notes.size());c.notes.push_back(std::move(n));
    }
    return result;
}
void move(Clip& c,const std::vector<Note>& originals,const Selection& selection,double beats,int semitones){
    double lo=-1.e9,hi=1.e9;int low=-127,high=127;
    for(int i:selection)if(isPositiveAndBelow(i,(int)originals.size())){const auto&n=originals[(size_t)i];lo=jmax(lo,-n.start);hi=jmin(hi,c.length-n.start-n.length);low=jmax(low,-n.pitch);high=jmin(high,127-n.pitch);}
    beats=jlimit(lo,hi,beats);semitones=jlimit(low,high,semitones);
    for(int i:selection)if(isPositiveAndBelow(i,(int)c.notes.size())&&isPositiveAndBelow(i,(int)originals.size())){auto&n=c.notes[(size_t)i];n=originals[(size_t)i];n.start+=beats;n.pitch+=semitones;}
}
void resize(Clip& c,const std::vector<Note>& originals,const Selection& selection,double beats,bool left){
    double lo=-1.e9,hi=1.e9;for(int i:selection)if(isPositiveAndBelow(i,(int)originals.size())){const auto&n=originals[(size_t)i];const auto minimum=jmin(.01,n.length);
        lo=jmax(lo,left?-n.start:minimum-n.length);
        hi=jmin(hi,left?n.length-minimum:jmax(0.,c.length-n.start-n.length));}
    beats=jlimit(lo,hi,beats);for(int i:selection)if(isPositiveAndBelow(i,(int)c.notes.size())&&isPositiveAndBelow(i,(int)originals.size())){auto&n=c.notes[(size_t)i];n=originals[(size_t)i];if(left){n.start+=beats;n.length-=beats;}else n.length+=beats;}
}
void quantize(Clip& c,const Selection& selected,double grid,double strength,double swing){grid=jmax(.01,grid);for(int i:selected)if(isPositiveAndBelow(i,(int)c.notes.size())){auto&n=c.notes[(size_t)i];double best=0,distance=1.e9;int base=(int)std::floor(n.start/grid);for(int k=jmax(0,base-2);k<=base+2;++k){double target=(k+(k%2?swing*.5:0))*grid;double d=std::abs(target-n.start);if(d<distance){distance=d;best=target;}}n.start=jlimit(0.,jmax(0.,c.length-n.length),n.start+(best-n.start)*jlimit(0.,1.,strength));}}
NoteExtent noteExtent(const std::vector<Note>& notes,const Selection& selected) {
    NoteExtent r;
    for (const int i : selected) {
        if (!isPositiveAndBelow(i,(int)notes.size())) return {};
        const auto& n=notes[(size_t)i];
        if (!std::isfinite(n.start) || !std::isfinite(n.length) || n.length<=0) return {};
        if (r.first<0 || n.start<r.start) { r.start=n.start; r.first=i; }
        if (r.last<0 || n.start+n.length>r.end) { r.end=n.start+n.length; r.last=i; }
        r.low=jmin(r.low,n.pitch);
        r.high=jmax(r.high,n.pitch);
        // Imported material may already contain notes shorter than .01.
        r.minimumScale=jmax(r.minimumScale,jmin(1.,.01/n.length));
    }
    return r;
}

double stretchNotes(Clip& draft,const std::vector<Note>& originals,const Selection& selected,
                    const NoteExtent& bounds,double delta,bool leftEdge) {
    if (!bounds.valid() || !std::isfinite(delta) || draft.notes.size()!=originals.size() ||
        selected.empty() || *selected.begin()<0 || *selected.rbegin()>=(int)originals.size()) return 1.;
    const double span=bounds.end-bounds.start;
    const double room=leftEdge ? bounds.end : draft.length-bounds.start;
    const double scale=jlimit(bounds.minimumScale,jmax(1.,room/span),1.+(leftEdge?-delta:delta)/span);
    // Use the same time origin for all owners. Expression points use
    // normalised note time and must not be quantised or copied on each drag.
    const double origin=leftEdge ? jmax(0.,bounds.end-span*scale) : bounds.start;
    for (const int i : selected) {
        const auto& n=originals[(size_t)i];
        auto& d=draft.notes[(size_t)i];
        if (scale==1.) { d.start=n.start; d.length=n.length; continue; }
        d.start=origin+(n.start-bounds.start)*scale;
        d.length=jmin(draft.length-d.start,jmax(jmin(.01,n.length),n.length*scale));
    }
    return scale;
}

bool splitNotes(Clip& clip, Selection& selected, double beat) {
    if (!std::isfinite(beat) || beat <= 0 || beat >= clip.length) return false;
    std::vector<Note> tails;
    for (int index : selected) {
        if (!isPositiveAndBelow(index, (int)clip.notes.size())) continue;
        auto& note = clip.notes[(size_t)index];
        const double end = note.start + note.length;
        if (beat - note.start < .01 || end - beat < .01) continue;
        Note tail = note;
        mpe22::divide(note,tail,beat-note.start);
        tail.start = beat;
        tail.length = end - beat;
        tails.push_back(tail);
        note.length = beat - note.start;
    }
    for (const auto& tail : tails) {
        selected.insert((int)clip.notes.size());
        clip.notes.push_back(tail);
    }
    return !tails.empty();
}

bool glueNotes(Clip& clip, Selection& selected) {
    std::map<int, Note> byPitch;
    for (int i : selected) {
        if (!isPositiveAndBelow(i, (int)clip.notes.size())) continue;
        const auto& n = clip.notes[(size_t)i];
        auto [it, first] = byPitch.emplace(n.pitch, n);
        if (first) continue;
        auto& combined = it->second;
        const double end = jmax(combined.start + combined.length, n.start + n.length);
        if (n.start < combined.start) combined = n;
        combined.length = end - combined.start;
    }
    if (byPitch.size() >= selected.size()) return false;
    std::vector<Note> result;
    result.reserve(clip.notes.size());
    Selection newSelection;
    for (int i = 0; i < (int)clip.notes.size(); ++i) {
        const auto& note = clip.notes[(size_t)i];
        if (!selected.count(i)) {
            result.push_back(note);
        } else if (auto it = byPitch.find(note.pitch); it != byPitch.end()) {
            newSelection.insert((int)result.size());
            result.push_back(it->second);
            byPitch.erase(it);
        }
    }
    if (result.size() == clip.notes.size()) return false;
    clip.notes.swap(result);
    selected.swap(newSelection);
    return true;
}

bool trimOverlaps(Clip& clip, const Selection& selected) {
    std::array<std::set<double>, 128> starts;
    for (const auto& note : clip.notes) starts[(size_t)note.pitch].insert(note.start);
    bool changed = false;
    for (int index : selected) {
        if (!isPositiveAndBelow(index, (int)clip.notes.size())) continue;
        auto& note = clip.notes[(size_t)index];
        const auto& lane = starts[(size_t)note.pitch];
        auto next = lane.upper_bound(note.start);
        if (next != lane.end() && *next < note.start + note.length && *next - note.start >= .01) {
            note.length = *next - note.start;
            changed = true;
        }
    }
    return changed;
}

void legato(Clip& clip, const Selection& selected) {
    std::set<double> starts;
    for (const auto& note : clip.notes) starts.insert(note.start);
    for (int i : selected) {
        if (!isPositiveAndBelow(i, (int)clip.notes.size())) continue;
        auto& note = clip.notes[(size_t)i];
        const auto next = starts.upper_bound(note.start + .001);
        note.length = jmin(clip.length - note.start,
                           jmax(.01, (next == starts.end() ? clip.length : *next) - note.start));
    }
}
void humanize(Clip& c,const Selection& selected,double timing,float velocity,int seed){Random random(seed);for(int i:selected)if(isPositiveAndBelow(i,(int)c.notes.size())){auto&n=c.notes[(size_t)i];n.start=jlimit(0.,jmax(0.,c.length-n.length),n.start+(random.nextDouble()*2-1)*timing);n.velocity=jlimit(.01f,1.f,n.velocity+(random.nextFloat()*2-1)*velocity);}}
bool inScale(int pitch,int root,int scale){
    static constexpr int masks[]{4095,2741,1453,2477,1709,2773,1451,1717,1387,2733,661,1193,1257,1365};
    if(!isPositiveAndBelow(scale,(int)std::size(masks)))return true;
    const int pc=((pitch-root)%12+12)%12;
    return (masks[scale]&(1<<pc))!=0;
}
int snapPitch(int pitch,int root,int scale,const std::bitset<128>& reserved){
    pitch=jlimit(0,127,pitch);
    if(scale<=0||reserved[(size_t)pitch])return pitch;
    const auto valid=[&](int key){return isPositiveAndBelow(key,128)&&!reserved[(size_t)key]&&inScale(key,root,scale);};
    for(int d=0;d<=12;++d){
        if(valid(pitch-d))return pitch-d;
        if(valid(pitch+d))return pitch+d;
    }
    return pitch;
}
void scalePitch(Clip& c,const Selection& selected,int root,int scale){
    for(int i:selected)if(isPositiveAndBelow(i,(int)c.notes.size())){
        auto& n=c.notes[(size_t)i];n.pitch=snapPitch(n.pitch,root,scale);
    }
}
bool split(Track& t,int index,double beat){
    if(!std::isfinite(beat)||!isPositiveAndBelow(index,(int)t.clips.size()))return false;
    const auto& c=t.clips[(size_t)index];
    const auto offset=beat-c.start;
    if(offset<=.01||offset>=c.length-.01||beat>65532.)return false;
    Clip left,right;
    left.start=c.start;left.length=offset;
    right.start=beat;right.length=c.length-offset;
    for(auto* part:{&left,&right}){
        part->name=c.name;part->muted=c.muted;part->linearLanes=c.linearLanes;
        part->curvesOnly=c.curvesOnly;
    }
    sections::controls(c,left,0.,offset);
    sections::controls(c,right,offset,c.length);
    sections::takes(c,left,0.,offset);sections::takes(c,right,offset,c.length);
    for(const auto& n:c.notes){
        auto append=[&](Clip& part,double from,double to){
            const double duration=jmin(n.start+n.length,to)-jmax(n.start,from);
            if(duration<=1.e-11)return true;
            if(duration<sections::eps*.999)return false;
            auto& piece=part.notes.emplace_back(n);
            sections::sliceNote(piece,from,to);
            return true;
        };
        if(!append(left,0.,offset)||!append(right,offset,c.length))return false;
    }
    t.clips.insert(t.clips.begin()+index+1,std::move(right));
    t.clips[(size_t)index]=std::move(left);
    return true;
}
}

namespace hw::edit {
using namespace juce;
void PianoLayers::load(const Project& p, int ti, int ci, bool multi) {
    rows.clear();
    flat.notes.clear();
    owners.clear();
    if (!isPositiveAndBelow(ti, (int)p.tracks.size()) ||
        !isPositiveAndBelow(ci, (int)p.tracks[ti].clips.size())) return;
    auto add = [&](int track, int part) {
        const auto& t = p.tracks[track];
        const auto& notes = t.clips[part].notes;
        owners.insert(owners.end(), notes.size(), (int)rows.size());
        rows.push_back({track, part, t.id, t.instrument == "gm" || t.instrument == "drumsampler" || isSampleLibrary(t.instrument)});
        flat.notes.insert(flat.notes.end(), notes.begin(), notes.end());
    };
    const auto& focus = p.tracks[ti].clips[ci];
    flat.start = focus.start;
    flat.length = focus.length;
    add(ti, ci);
    if (!multi) return;
    for (int track = 0; track < (int)p.tracks.size(); ++track) {
        const auto& t = p.tracks[(size_t)track];
        if (track == ti || t.reference || t.frozenFile.isNotEmpty() || t.instrument == "audio") continue;
        for (int part = 0; part < (int)t.clips.size(); ++part) {
            const auto& c = t.clips[(size_t)part];
            if (std::abs(c.start - focus.start) > 1.e-8 || std::abs(c.length - focus.length) > 1.e-8) continue;
            add(track, part);
            break; // Two stacked identical parts must never receive the same gesture twice.
        }
    }
}

bool PianoLayers::panAt(int row) const {
    return isPositiveAndBelow(row, (int)rows.size()) && rows[(size_t)row].pan;
}

bool PianoLayers::prepare(const Project& p, const std::vector<Note>& notes,
                          const std::vector<int>& owner, Selection& selected,
                          std::vector<Change>& changes) const {
    if (notes.size() != owner.size() || notes.size() > limits21::events || rows.empty()) return false;
    std::vector<std::vector<Note>> split(rows.size());
    std::vector<Selection> local(rows.size());
    for (int i = 0; i < (int)notes.size(); ++i) {
        int row = owner[(size_t)i];
        if (!isPositiveAndBelow(row, (int)rows.size())) return false;
        if (selected.contains(i)) local[row].insert((int)split[row].size());
        split[row].push_back(notes[(size_t)i]);
    }
    size_t total = 0,expressions = 0;
    auto points=[](const auto& ns){size_t count=0;for(const auto& n:ns)count+=n.expression.size();return count;};
    for (const auto& track : p.tracks)
        for (const auto& part : track.clips){total+=part.notes.size();expressions+=points(part.notes);}
    int offset = 0;
    Selection mapped;
    for (size_t row = 0; row < rows.size(); ++row) {
        const auto& r = rows[row];
        if (!isPositiveAndBelow(r.track, (int)p.tracks.size())) return false;
        const auto& t = p.tracks[r.track];
        if (t.id != r.id || !isPositiveAndBelow(r.part, (int)t.clips.size())) return false;
        const auto& c = t.clips[r.part];
        for (int index : local[row]) mapped.insert(offset + index);
        offset += (int)split[row].size();
        if (c.notes == split[row]) continue;
        const auto newPoints=points(split[row]);
        for (const auto& copy : t.clips)
            if (&copy == &c || (c.patternId.isNotEmpty() && c.patternId == copy.patternId)){
                total = total - copy.notes.size() + split[row].size();
                expressions=expressions-points(copy.notes)+newPoints;
            }
        changes.push_back({r.track, r.part, std::move(split[row])});
    }
    if (total > limits21::events||expressions>limits21::events) return false;
    selected = std::move(mapped);
    return true;
}

void marqueeHit(Selection& picked, int index, Marquee action) {
    if (action == Marquee::subtract || (action == Marquee::toggle && picked.contains(index)))
        picked.erase(index);
    else
        picked.insert(index);
}

void PianoIndex27::build(const std::vector<Note>& notes) {
    count=(int)notes.size();
    ordered=true;
    blocks.clear();
    if(count<width*2)return;
    blocks.resize((notes.size()+width-1)/width);
    for(int i=0;i<count;++i){
        auto& b=blocks[(size_t)i/width];
        const auto& n=notes[(size_t)i];
        b.start=jmin(b.start,n.start);
        b.end=jmax(b.end,n.start+n.length);
        if(isPositiveAndBelow(n.pitch,128))b.pitches.set((size_t)n.pitch);
    }
    double latest=-1.e100,previous=-1.e100;
    for(auto& b:blocks){
        if(b.start<previous)ordered=false;
        previous=b.start;
        b.maxEnd=latest=jmax(latest,b.end);
    }
}
PianoIndex27::Query PianoIndex27::query(int size,double start,double end,int low,int high)const {
    Query q{nullptr,start,end,0,size,{}};
    if(size!=count||blocks.empty())return q;
    q.index=this;
    q.keys.set();
    q.keys<<=(size_t)jlimit(0,128,low);
    if(high<127)q.keys&=std::bitset<128>().set()>>(size_t)jlimit(0,128,127-high);
    const auto first=std::lower_bound(blocks.begin(),blocks.end(),start,
                                    [](const Block& b,double t){return b.maxEnd<t;});
    q.first=jmin(size,(int)(first-blocks.begin())*width);
    if(ordered){
        auto last=std::upper_bound(first,blocks.end(),end,[](double t,const Block& b){return t<b.start;});
        q.last=jmin(size,(int)(last-blocks.begin())*width);
    }
    return q;
}
Selection selectBox(const std::vector<Note>& notes, const Selection& base, Marquee action, Inclusion inclusion,
                    double start, double end, int firstPitch, int lastPitch,const PianoIndex27* index) {
    if (start > end) std::swap(start, end);
    if (firstPitch > lastPitch) std::swap(firstPitch, lastPitch);
    Selection result;
    auto old = action==Marquee::replace?base.end():base.lower_bound(0);
    const auto query=index?index->query((int)notes.size(),start,end,firstPitch,lastPitch)
                          :PianoIndex27::Query{nullptr,start,end,0,(int)notes.size(),{}};
    auto through=[&](int bound){
        while(old!=base.end()&&*old<bound){result.insert(result.end(),*old);++old;}
    };
    for (int i=query.first;i<query.last;++i) {
        if (i%PianoIndex27::width==0&&!query.possible(i)){i+=PianoIndex27::width-1;continue;}
        const auto& n = notes[(size_t)i];
        through(i);
        const bool was = old != base.end() && *old == i;
        if(was)++old;
        bool hit = firstPitch <= n.pitch && n.pitch <= lastPitch && n.start <= end;
        if (hit) {
            if (inclusion == Inclusion::touch) hit = n.start + n.length > start;
            else hit = n.start >= start && (inclusion == Inclusion::start || n.start + n.length <= end);
        }
        const bool keep = action == Marquee::replace ? hit : action == Marquee::add ? was || hit :
                          action == Marquee::subtract ? was && !hit : was != hit;
        if (keep) result.insert(result.end(), i);
    }
    through((int)notes.size());
    return result;
}

void scaleSelection(Clip& c, const Selection& picked, double factor, bool velocity) {
    if (!std::isfinite(factor) || factor <= 0 || factor==1.) return;
    for (int i : picked) {
        if (!isPositiveAndBelow(i, (int)c.notes.size())) continue;
        auto& n = c.notes[(size_t)i];
        if (velocity)
            n.velocity = jlimit(1.f / 127, 1.f, (float)(n.velocity * factor));
        else
            n.length = jmin(c.length - n.start, jmax(jmin(.01,n.length), n.length * factor));
    }
}
} // namespace hw::edit

namespace hw {
bool verifyPianoUpgrade() {
    Project p;
    p.tracks.resize(5);
    for (auto& t : p.tracks) {
        t.clips.emplace_back();
        auto& c = t.clips.front();
        c.start = 4; c.length = 4;
        c.notes.push_back({0, .5, 60, .5f, -.25f});
    }
    p.tracks[1].instrument = "gm";
    p.tracks[1].clips[0].notes[0] = {2, 1., 127, .25f, .75f};
    p.tracks[2].clips.front().start = 5;
    p.tracks[3].reference = true;
    p.tracks[4].frozenFile = "frozen";
    edit::PianoLayers layers;
    layers.load(p, 0, 0, true);
    if (layers.rows.size() != 2 || layers.owners != std::vector<int>{0, 1} || !layers.panAt(1)) return false;
    auto selected = edit::Selection{0, 1};
    auto notes = layers.flat;
    edit::move(notes, layers.flat.notes, selected, 2, 5);
    if (notes.notes[0].pitch != 60 || notes.notes[0].start != 1 || notes.notes[1].start != 3) return false;
    edit::scaleSelection(notes, selected, .5, false);
    edit::scaleSelection(notes, selected, 1.5, true);
    if (notes.notes[0].velocity != .75f || notes.notes[1].velocity != .375f ||
        notes.notes[0].length != .25 || notes.notes[1].length != .5) return false;
    if (!edit::splitNotes(notes, selected, 3.25) || notes.notes.back().pan != .75f) return false;
    selected = {0, 2};
    edit::marqueeHit(selected, 0, edit::Marquee::subtract);
    edit::marqueeHit(selected, 1, edit::Marquee::add);
    edit::marqueeHit(selected, 2, edit::Marquee::toggle);
    if (selected != edit::Selection{1}) return false;
    notes.notes.push_back(layers.flat.notes[0]);
    selected = {2, 3};
    std::vector<edit::PianoLayers::Change> changes;
    if (!layers.prepare(p, notes.notes, {0, 1, 1, 0}, selected, changes) ||
        changes.size() != 2 || selected != edit::Selection{1, 3} ||
        changes[0].notes.back().pan != -.25f || changes[1].notes.back().pan != .75f) return false;
    std::swap(p.tracks[0], p.tracks[1]);
    changes.clear();
    if (layers.prepare(p, notes.notes, {0, 1, 1, 0}, selected, changes)) return false;
    layers.load(p, 0, 0, false);
    return layers.rows.size() == 1 && layers.flat.notes.size() == 1;
}
} // namespace hw


namespace hw::edit {
using namespace juce;
namespace {
constexpr double minDuration=.01;
void shiftTime(Note& n,double proposed,double limit,bool keepEnd){
    const auto end=n.start+n.length;
    const auto latest=keepEnd?end-jmin(minDuration,n.length):limit-n.length;
    n.start=jlimit(0.,jmax(0.,latest),proposed);
    if(keepEnd)n.length=end-n.start;
}
void changeLevel(Note& n,double delta){
    if(delta!=0)n.velocity=jlimit(1.f/127,1.f,n.velocity+float(delta/127.));
}
}

Groove extractGroove(const Clip& clip,const Selection& picked,double grid){
    Groove groove;
    if(grid<.01||!std::isfinite(grid))return groove;
    groove.grid=grid;
    std::array<int,16> hits{};
    double total=0;
    int count=0;
    for(int index:picked)if(isPositiveAndBelow(index,(int)clip.notes.size())){
        const auto& note=clip.notes[(size_t)index];
        const auto position=note.start/grid;
        const auto step=roundToInt(position);
        const auto cell=(size_t)(step%16);
        groove.offset[cell]+=position-step;
        groove.accent[cell]+=note.velocity;
        total+=note.velocity;
        ++count;++hits[cell];
    }
    for(size_t i=0;i<hits.size();++i)if(hits[i]){
        groove.used.set(i);
        groove.offset[i]=jlimit(-.49,.49,groove.offset[i]/hits[i]);
        groove.accent[i]=127.*(groove.accent[i]/hits[i]-total/count);
    }
    return groove;
}

void shapeTiming(Clip& clip,const Selection& picked,const Timing& p,const Groove& groove,const Project& project){
    if(picked.empty()||clip.length<minDuration)return;
    auto& notes=clip.notes;
    const auto valid=[&](int i){return isPositiveAndBelow(i,(int)notes.size());};
    // Timeline conversions include intervening BPM changes, rather than assuming
    // a single tempo when a note crosses a marker.
    const auto seconds=[&](double beat){return project.secondsAt(beat+clip.start);};
    const auto at=[&](double sec){return project.beatAtSeconds(sec)-clip.start;};
    if(p.tool==TimingTool::groove){
        if(p.grid<.01||!std::isfinite(p.grid))return;
        const auto strength=jlimit(0.,1.,p.first*.01);
        for(int i:picked)if(valid(i)){
            auto& n=notes[(size_t)i];
            const int step=roundToInt(n.start/p.grid);
            const auto cell=(size_t)(step%16);
            if(p.choice==1&&!groove.used[cell])continue;
            const double swing=(step%2)*.005*p.second;
            const double delay=jlimit(-.49,.5,(p.choice==1?groove.offset[cell]:0.)+swing);
            const double target=jmax(0.,(step+delay)*p.grid);
            if(strength>0)shiftTime(n,n.start+(target-n.start)*strength,clip.length,p.option);
            if(p.choice==1)changeLevel(n,groove.accent[cell]*p.third*.01);
            else if(step%2)changeLevel(n,p.third);
        }
        return;
    }
    if(p.tool==TimingTool::legato){
        std::array<std::vector<double>,128> starts;
        for(int i=0;i<(int)notes.size();++i){
            if(p.choice==2&&!picked.contains(i))continue;
            starts[p.choice==1?(size_t)notes[i].pitch:0].push_back(notes[i].start);
        }
        for(auto& values:starts)std::sort(values.begin(),values.end());
        for(int i:picked)if(valid(i)){
            auto& n=notes[i];const auto& list=starts[p.choice==1?(size_t)n.pitch:0];
            auto next=std::upper_bound(list.begin(),list.end(),n.start+1.e-7);
            if(next==list.end()&&!p.option)continue;
            double end=next==list.end()?clip.length:*next;
            if(p.third>0&&seconds(end)-seconds(n.start+n.length)>p.third*.001+1.e-9)continue;
            if(p.second!=0)end=at(seconds(end)+p.second*.001);
            n.length=jlimit(jmin(minDuration,n.length,clip.length-n.start),clip.length-n.start,
                n.length+(end-n.start-n.length)*jlimit(0.,1.,p.first*.01));
        }
        return;
    }
    std::vector<int> order;
    order.reserve(picked.size());
    for(int i:picked)if(valid(i))order.push_back(i);
    std::stable_sort(order.begin(),order.end(),[&](int a,int b){return notes[a].start<notes[b].start;});
    if(p.tool==TimingTool::humanize){
        Random rand(jmax(1,p.seed));
        double onset=-1.,jitter=0;
        for(int index:order){
            auto& n=notes[index];
            const auto signedRandom=[&]{return rand.nextDouble()*2.-1.;};
            if(!p.option||std::abs(n.start-onset)>1.e-7){
                onset=n.start;jitter=signedRandom();
                if(p.choice==1)jitter=std::abs(jitter);
                if(p.choice==2)jitter=-std::abs(jitter);
            }
            // Consume the same sequence as settings change. The displayed
            // result is exactly what Apply commits for the same selection.
            const auto level=signedRandom(),duration=signedRandom();
            if(p.first!=0)shiftTime(n,at(seconds(n.start)+jitter*p.first*.001),clip.length,false);
            if(p.third!=0)n.length=jlimit(jmin(minDuration,n.length,clip.length-n.start),clip.length-n.start,n.length*(1.+duration*p.third*.01));
            changeLevel(n,level*p.second);
        }
        return;
    }
    bool reverse=p.choice==1||p.choice==3;
    for(size_t first=0;first<order.size();){
        const auto onset=seconds(notes[order[first]].start);
        auto end=first+1;
        while(end<order.size()&&seconds(notes[order[end]].start)-onset<=p.third*.001+1.e-8)++end;
        if(end-first>1){
            std::stable_sort(order.begin()+first,order.begin()+end,[&](int i,int j){
                return reverse ? notes[i].pitch>notes[j].pitch : notes[i].pitch<notes[j].pitch;
            });
            for(size_t k=first;k<end;++k){
                auto& note=notes[order[k]];
                const double f=double(k-first)/double(end-first-1);
                // Anchor the first onset and fan out within a bounded total span.
                // Zero span is also useful for tightening a hand-played cluster.
                shiftTime(note,at(onset+f*p.first*.001),clip.length,p.option);
                changeLevel(note,p.second*(f-.5));
            }
            if(p.choice>=2)reverse=!reverse;
        }
        first=end;
    }
}
} // namespace hw::edit

namespace hw {
bool verifyMidi12(){
    using namespace edit;
    // Non-playing synthetic boundary fixtures only. The tools modify selected
    // notes in place and never insert notes, controllers or chords.
    for(int root=0;root<12;++root)for(int scale=0;scale<14;++scale)for(int key=0;key<=127;++key){
        int output=snapPitch(key,root,scale);
        if(output<0||output>127||!inScale(output,root,scale))return false;
        if(inScale(key,root,scale)&&output!=key)return false;
    }
    std::bitset<128> reserved;
    reserved.set(60);
    if(snapPitch(61,0,1,reserved)!=62||snapPitch(60,0,1,reserved)!=60)return false;
    Project p;p.bpm=120;p.tempos.push_back({1.,60.});p.rebuildTimeline();
    Clip base;base.length=4;base.start=.5;
    base.notes={{.46,.5,78,.8f,.5f},{.46,.5,23,.25f,-.5f},{2.,.25,78,.5f}};
    Clip result=base,replica=base;
    Timing opts;
    opts.option=true;
    shapeTiming(result,{0,1},opts,{},p);
    shapeTiming(replica,{0,1},opts,{},p);
    if(result.notes!=replica.notes||result.notes[0]==base.notes[0]||result.notes[2]!=base.notes[2]||
       result.notes[1].start!=result.notes[0].start||result.notes[0].pan!=.5f)return false;
    const auto close=[](double a,double b){return std::abs(a-b)<1.e-7;};
    result=base;
    opts={TimingTool::strum,60,-20,0};opts.option=true;
    shapeTiming(result,{0,1,2},opts,{},p);
    if(!close(result.notes[0].start,.54)||!close(result.notes[0].length,.42)||
       !close(result.notes[1].start,.46)||result.notes[2]!=base.notes[2])return false;
    result=base;
    opts={TimingTool::legato,100,-20,0};opts.choice=1;
    shapeTiming(result,{0,1,2},opts,{},p);
    if(!close(result.notes[0].length,1.52)||result.notes[1]!=base.notes[1]||result.notes[2]!=base.notes[2])return false;
    result=base;opts.third=100;
    shapeTiming(result,{0},opts,{},p);if(result.notes!=base.notes)return false;
    const auto captured=extractGroove(base,{0},.25);
    if(captured.used.count()!=1||!captured.used[2])return false;
    result=base;result.notes[0].start=.5;
    opts={TimingTool::groove,100,0,100};opts.choice=1;
    shapeTiming(result,{0,2},opts,captured,p);
    if(!close(result.notes[0].start,.46)||result.notes[2]!=base.notes[2])return false;
    result=base;result.notes[0].start=.25;
    opts={TimingTool::groove,50,80,-12};opts.option=true;
    shapeTiming(result,{0},opts,{},p);
    if(!close(result.notes[0].start,.3)||!close(result.notes[0].length,.45)||
       result.notes[0].velocity>=base.notes[0].velocity||result.notes[1]!=base.notes[1])return false;
    return true;
}
}
