#pragma once
#include "Model.h"
#include <set>
namespace hw::edit {
using Selection=std::set<int>;

// A local Piano Roll view. Aligned parts share one beat coordinate system,
// but every note retains its owning row until the edit transaction commits.
struct PianoLayers {
    struct Row {
        int track, part;
        juce::String id;
        bool pan;
        bool operator==(const Row&) const = default;
    };
    struct Change {
        int track, part;
        std::vector<Note> notes;
    };
    std::vector<Row> rows;
    std::vector<int> owners;
    Clip flat;
    void load(const Project&,int track,int part,bool multi);
    bool panAt(int row) const;
    // Rebuild owner-local indices for selection and linked part replication.
    bool prepare(const Project&,const std::vector<Note>&,const std::vector<int>&,
                 Selection&,std::vector<Change>&) const;
};
enum class Marquee { replace, add, subtract, toggle };
enum class Inclusion { touch, start, enclosed };
// Summaries stay in source order. A drag draft may change any note outside
// the original range, so only immutable snapshots may use this index.
struct PianoIndex27 {
    static constexpr int width=64;
    struct Block {
        double start=1.e100,end=-1.e100,maxEnd=-1.e100;
        std::bitset<128> pitches;
    };
    std::vector<Block> blocks;
    int count=0;
    bool ordered=true;
    void build(const std::vector<Note>&);
    struct Query {
        const PianoIndex27* index;
        double lo,hi;
        int first,last;
        std::bitset<128> keys;
        bool possible(int i)const {
            if(!index)return true;
            const auto& b=index->blocks[(size_t)i/width];
            return b.start<=hi&&b.end>=lo&&(keys&b.pitches).any();
        }
    };
    Query query(int size,double start,double end,int low=0,int high=127)const;
};
Selection selectBox(const std::vector<Note>&, const Selection& base, Marquee, Inclusion,
                    double start, double end, int firstPitch, int lastPitch,const PianoIndex27* index=nullptr);
void marqueeHit(Selection&,int index,Marquee);
void scaleSelection(Clip&,const Selection&,double factor,bool velocity);

std::vector<Note> copy(const Clip&,const Selection&);
Selection paste(Clip&,const std::vector<Note>&,double beat);
void move(Clip&,const std::vector<Note>& originals,const Selection&,double beats,int semitones);
bool trimPart(Clip&,double beats,bool allowLoss);
void resize(Clip&,const std::vector<Note>& originals,const Selection&,double beats,bool leftEdge=false);
struct NoteExtent {
    double start=0, end=0, minimumScale=0;
    int low=127, high=0, first=-1, last=-1;
    bool valid() const { return first>=0 && end>start; }
};
NoteExtent noteExtent(const std::vector<Note>&,const Selection&);
// Scale onset spacing and durations from the *press* snapshot. Return the
// actual factor after enforcing the part boundary and the shortest duration.
double stretchNotes(Clip&,const std::vector<Note>& originals,const Selection&,
                    const NoteExtent&,double delta,bool leftEdge);
void quantize(Clip&,const Selection&,double grid,double strength,double swing);
bool splitNotes(Clip&, Selection&, double beat);
bool glueNotes(Clip&, Selection&);
bool trimOverlaps(Clip&, const Selection&);
void legato(Clip&,const Selection&);
void humanize(Clip&,const Selection&,double timing,float velocity,int seed);
// A captured groove stores relative timing and velocity deviations only.
struct Groove {
    std::array<double,16> offset{},accent{};
    std::bitset<16> used;
    double grid=.25;
};
enum class TimingTool { humanize, strum, legato, groove };
struct Timing {
    TimingTool tool=TimingTool::humanize;
    double first=12, second=6, third=5, grid=.25;
    int choice=0,seed=1;
    bool option=false;
};
Groove extractGroove(const Clip&,const Selection&,double grid);
void shapeTiming(Clip&,const Selection&,const Timing&,const Groove&,const Project&);
int snapPitch(int pitch,int root,int scale,const std::bitset<128>& reserved={});
bool inScale(int pitch,int root,int scale);
void scalePitch(Clip&,const Selection&,int root,int scale);
bool split(Track&,int clipIndex,double projectBeat);
}

namespace hw { bool verifyMidi12(); }
