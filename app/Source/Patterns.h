#pragma once
#include "Model.h"
namespace hw::patterns {
using Part = std::pair<int,int>; // MIDI index or -2-audio index
using Parts = std::set<Part>;
bool valid(const Project&,Part);
double start(const Project&,Part);
double length(const Project&,Part);
size_t mpePoints(const Clip&);
bool canRepeat(const Project&,const Parts&,double offset,bool link);
Parts repeat(Project&,const Parts&,double offset,bool link);
void synchronise(Project&,int track,int clip);
void validateLinks(Track&);
Parts aligned(const Project&,const Clip&);
}
