#pragma once
#include "EditOps.h"
namespace hw::groove22 {
// Fold offsets and velocity deviations independently. Unmarked steps
// remain transparent and can be erased without shifting neighbouring cells.
inline edit::Groove cycle(const edit::Groove& g,int length,int phase){
    edit::Groove out;out.grid=g.grid;
    length=juce::jlimit(1,16,length);
    for(int i=0;i<16;++i){
        const auto cell=((i-phase)%length+length)%length;
        out.offset[i]=g.offset[cell];out.accent[i]=g.accent[cell];
        out.used[i]=g.used[cell];
    }
    return out;
}
inline int apply(Clip& clip,const std::set<int>& indices,const edit::Groove& g,
                 int length,int phase,int strength,int accent,bool keepEnd){
    if(!std::isfinite(g.grid)||g.grid<.01||length<1||length>16)return 0;
    int changed=0;
    for(auto i:indices){
        if(!juce::isPositiveAndBelow(i,(int)clip.notes.size()))continue;
        auto& note=clip.notes[(size_t)i];
        const int step=juce::roundToInt(note.start/g.grid);
        const auto cell=((step-phase)%length+length)%length;
        if(!g.used[cell])continue;
        const auto old=note;
        const auto target=juce::jmax(0.,g.grid*(step+g.offset[cell]));
        const double end=keepEnd?note.start+note.length:clip.length;
        const auto upper=juce::jmax(0.,end-(keepEnd?.01:note.length));
        if(strength){
            note.start=juce::jlimit(0.,upper,note.start+(target-note.start)*strength*.01);
            if(keepEnd)note.length=end-note.start;
        }
        if(accent)note.velocity=juce::jlimit(1.f/127,1.f,note.velocity+float(g.accent[cell]*accent/12700.));
        if(note!=old)++changed;
    }
    return changed;
}
}
