#pragma once
#include "Audio.h"
#include "AudioEdits.h"
#include "Resample.h"

// The editor stages source/time mappings in seconds, independent of BPM changes.
// Committed edits use only ordinary AudioClips. Source files stay untouched.
namespace hw::cliptools {
using namespace juce;
using Pieces=std::vector<AudioClip>;
inline double endOf(const Project& p,const AudioClip& c){return c.start+p.audioLength(c);}
inline double span(const Project& p,const AudioClip& c){return p.secondsAt(endOf(p,c))-p.secondsAt(c.start);}
inline double beatAt(const Project& p,const AudioClip& c,double f){
    return p.beatAtSeconds(p.secondsAt(c.start)+f*span(p,c));
}
inline double fractionAt(const Project& p,const AudioClip& c,double beat){
    return (p.secondsAt(beat)-p.secondsAt(c.start))/jmax(1.e-9,span(p,c));
}

struct Onset {double at=0;float score=0;};
inline constexpr int scanFrames=262144;
inline std::vector<Onset> detect(const AudioAsset& source,const AudioClip& c,const std::atomic<bool>& cancelled){
    // Stereo peak/attack envelope. Scan the actual cropped region in playback
    // direction, so offsets and reversed recordings don't move the guides.
    const int first=jmax(0,roundToInt(c.sourceOffset*source.sampleRate));
    const int count=jmin(source.frames()-first,roundToInt(c.duration*source.sampleRate));
    if(count<4||source.channels()<1||source.sampleRate<1)return {};
    const int hop=jmax(1,roundToInt(.002*source.sampleRate));
    // Keep the attack envelope continuous and align reads on hop boundaries
    // (including reverse scans), so chunk edges cannot generate transients.
    const int chunk=source.stream?jmax(1,scanFrames/hop)*hop:count;
    AudioBuffer<float> page;
    std::vector<Onset> peaks;
    float env=0,slow=0,overall=0;
    for(int base=0;base<count;base+=chunk){
        const int size=jmin(chunk,count-base);
        const int begin=first+(c.reversed?count-base-size:base);
        if(cancelled||(source.stream&&!source.readRegion(begin,size,page)))return {};
        const auto& data=source.stream?page:source.samples;
        const auto* l=data.getReadPointer(0,source.stream?0:begin);
        const auto* r=data.getReadPointer(jmin(1,data.getNumChannels()-1),source.stream?0:begin);
        auto value=[&](int i){int k=c.reversed?size-i-1:i;return jmax(std::abs(l[k]),std::abs(r[k]));};
        for(int i=0;i<size;i+=hop){
            if(cancelled)return {};
            const int end=jmin(size,i+hop);
            float maxValue=0;
            for(int k=i;k<end;++k)maxValue=jmax(maxValue,value(k));
            overall=jmax(overall,maxValue);
            const float baseline=jmax(env,slow*.85f);
            if(maxValue>baseline*1.18f+.0002f){
                int n=i;
                while(n+1<end&&value(n)<baseline+(maxValue-baseline)*.2f)++n;
                n+=base;
                if(peaks.empty()||n-peaks.back().at*count>source.sampleRate*.024)
                    peaks.push_back({double(n)/count,maxValue-baseline});
                else peaks.back().score=jmax(peaks.back().score,maxValue-baseline);
            }
            env=jmax(env*.925f,maxValue);
            slow+=.044f*(maxValue-slow);
        }
    }
    if(overall<.0002f)return {};
    for(auto& hit:peaks)hit.score/=overall;
    return peaks;
}
inline std::vector<double> filter(const std::vector<Onset>& peaks,double sensitivity,double seconds){
    const auto threshold=.006+.55*std::pow(1.-jlimit(0.,100.,sensitivity)*.01,2);
    std::vector<double> result;
    for(auto hit:peaks)
        if(hit.score>=threshold&&jmin(hit.at,1.-hit.at)*seconds>=.008)
            result.push_back(hit.at);
    return result;
}
struct Pin {
    double source=0,target=0;
    bool operator==(const Pin&)const=default;
};
using Pins=std::vector<Pin>;
inline double mapFraction(const Pins& pins,double pos,bool reverse=false){
    Pin left;
    for(size_t i=0;i<=pins.size();++i){
        auto right=i<pins.size()?pins[i]:Pin{1,1};
        if(reverse)std::swap(right.source,right.target);
        if(pos<=right.source)return left.target+(pos-left.source)*(right.target-left.target)/jmax(1.e-9,right.source-left.source);
        left=right;
    }
    return 1.;
}
inline bool representable(const Project& p,const AudioClip& c){
    const auto seconds=span(p,c);
    return c.start>=0&&c.start<=65532&&endOf(p,c)<=65536&&
           c.duration>=.001&&seconds>=.001&&c.sourceOffset>=0&&c.sourceOffset<=86400;
}
inline bool warp(const Project& p,const AudioClip& base,const Pins& pins,Pieces& result){
    if(pins.size()>2047||!representable(p,base))return false;
    Pieces scratch;
    Pin left;
    const double total=span(p,base);
    for(size_t i=0;i<=pins.size();++i){
        Pin right=i<pins.size()?pins[i]:Pin{1,1};
        if(!std::isfinite(right.source)||!std::isfinite(right.target)||
           right.source<=left.source||right.target<=left.target||right.source>1||right.target>1)return false;
        const double sourceSpan=right.source-left.source,targetSpan=right.target-left.target;
        if(jmin(sourceSpan*base.duration,targetSpan*total)<.004||
           sourceSpan>4.00001*targetSpan||targetSpan>4.00001*sourceSpan)return false;
        AudioClip piece=base;
        piece.start=beatAt(p,base,left.target);
        piece.sourceOffset=base.sourceOffset+(base.reversed?1.-right.source:left.source)*base.duration;
        piece.duration=base.duration*sourceSpan;
        const double end=beatAt(p,base,right.target);
        piece.stretchBeats=base.stretchBeats>0||std::abs(targetSpan-sourceSpan)>1.e-9?end-piece.start:0;
        // No new fades at normal slice boundaries. Use tiny edge ramps for
        // independent phase-vocoder segments to suppress discontinuities.
        const auto seam=piece.needsStretch()?jmin(.0015,piece.duration*.1):0.;
        piece.fadeIn=i?seam:jmin(base.fadeIn,piece.duration);
        piece.fadeOut=i<pins.size()?seam:jmin(base.fadeOut,piece.duration);
        if(!representable(p,piece))return false;
        scratch.push_back(std::move(piece));left=right;
    }
    result.swap(scratch);return true;
}

struct Lane {
    int track=-1;
    String title;
    AudioClip clip;
    std::shared_ptr<const AudioAsset> asset;
    double first=0,last=1;
};
struct Cut {
    int lane=0;
    double first=0,last=1;
    bool operator==(const Cut&)const=default;
};
using Cuts=std::vector<Cut>;
inline Cuts choose(const Cuts& original,int lane,double first,double last){
    // The last stroke wins, residual material on both sides survives.
    Cuts result;
    auto append=[&](Cut c){
        if(c.last-c.first<1.e-8)return;
        if(!result.empty()&&result.back().lane==c.lane)result.back().last=c.last;
        else result.push_back(c);
    };
    for(const auto& old:original){
        if(old.last<=first||old.first>=last){append(old);continue;}
        append({old.lane,old.first,first});
        append({lane,jmax(old.first,first),jmin(old.last,last)});
        append({old.lane,last,old.last});
    }
    return result;
}
inline bool comp(const Project& p,const std::vector<Lane>& lanes,const Cuts& cuts,double blend,Pieces& result){
    if(lanes.empty()||cuts.empty()||cuts.size()>2048||blend<0||!std::isfinite(blend))return false;
    const auto& base=lanes.front().clip;
    const double total=span(p,base);
    if(total<.001||cuts.front().first!=0||cuts.back().last!=1)return false;
    Pieces pieces;
    std::vector<double> seams(cuts.size()+1);
    for(size_t i=0;i<cuts.size();++i){
        auto c=cuts[i];
        if(!isPositiveAndBelow(c.lane,(int)lanes.size())||!std::isfinite(c.first)||!std::isfinite(c.last)||
           (c.last-c.first)*total<.002||(i>0&&cuts[i-1].last!=c.first))return false;
        auto& lane=lanes[c.lane];
        if(c.first<lane.first-1.e-8||c.last>lane.last+1.e-8)return false;
        if(i){
            auto prev=cuts[i-1];
            const auto bound=jmin(c.first-lane.first,lanes[prev.lane].last-prev.last);
            const auto size=jmin(c.last-c.first,prev.last-prev.first);
            seams[i]=jmax(0.,jmin(blend*.5/total,bound,size*.25));
        }
    }
    for(size_t i=0;i<cuts.size();++i){
        auto c=cuts[i];auto piece=lanes[c.lane].clip;
        const auto from=beatAt(p,base,c.first-seams[i]),to=beatAt(p,base,c.last+seams[i+1]);
        const bool left=from>piece.start+1.e-8,right=to<endOf(p,piece)-1.e-8;
        if(!trimAudio(p,piece,from,to)||!representable(p,piece))return false;
        auto fade=[&](double half){
            auto sec=half>0?2*half*total:jmin(.002,blend*.5);
            return jmin(piece.duration*.5,sec*piece.duration/span(p,piece));
        };
        if(i||left)piece.fadeIn=fade(seams[i]);
        if(i+1<cuts.size()||right)piece.fadeOut=fade(seams[i+1]);
        if(blend>0)piece.fadeShape=1;
        piece.muted=false;pieces.push_back(std::move(piece));
    }
    result.swap(pieces);return true;
}
inline bool validFileRegion(const Project& p,const AudioClip& c,const AudioAsset& source){
    const auto channels=source.channels();
    return representable(p,c)&&channels>0&&channels<=2&&source.sampleRate>0&&
        c.sourceOffset+c.duration<=source.duration()+1./source.sampleRate&&
        (!c.needsStretch()||
         span(p,c)*source.sampleRate*channels*sizeof(float)<=128.*1024*1024);
}
}

namespace hw::cliptools {
using Assets=std::map<String,std::shared_ptr<const AudioAsset>>;
// Offline dry audition of staged edits, never mutating the transport, host
// mix, solo flags or source tracks. Bound playback and honor cancellation.
inline bool preview(const Project& p,const Pieces& pieces,const Assets& assets,double start,double end,
                    double outputRate,AudioBuffer<float>& out,const std::atomic<bool>& cancelled,float comparisonGain=0.f){
    if(!std::isfinite(outputRate)||outputRate<8000||outputRate>768000||end<=start)return false;
    const int n=jmax(1,roundToInt(jmin(end-start,15.)*outputRate));
    out.setSize(2,n);out.clear();
    for(auto c:pieces){
        const double pos=p.secondsAt(c.start),seconds=span(p,c);
        if(pos+seconds<=start||pos>=start+n/outputRate)continue;
        if(cancelled)return false;
        auto asset=assets.find(c.file);
        if(asset==assets.end()||!asset->second||!validFileRegion(p,c,*asset->second))return false;
        auto source=asset->second;
        if(c.needsStretch()){
            source=stretchAsset(*source,c,seconds,&cancelled);
            if(!source)return false;
            c.sourceOffset=0;c.fadeIn*=source->duration()/c.duration;c.fadeOut*=source->duration()/c.duration;
            c.duration=source->duration();
        }
        AudioBuffer<float> page;
        const auto& data=source->stream?page:source->samples;
        const int frames=source->frames();
        int origin=0,activePage=-1;
        std::unique_ptr<ResampleKernel> filter;
        if(source->sampleRate!=outputRate)filter=std::make_unique<ResampleKernel>(source->sampleRate,outputRate);
        const int begin=jlimit(0,n,(int)std::ceil(jmax(0.,pos-start)*outputRate));
        const int stop=jlimit(0,n,(int)std::ceil((jmin(pos+seconds,start+15.)-start)*outputRate));
        if(stop<=begin)continue;
        // A Comp can consist of hundreds of short cuts. Keep the read
        // inside the audible subset rather than reading a full page per cut.
        const auto frameAt=[&](int i){
            const double elapsed=jlimit(0.,c.duration,start+i/outputRate-pos);
            return jlimit(0,frames-1,(int)audioSourceFrame(c,elapsed,source->sampleRate));
        };
        const int from=frameAt(begin),to=frameAt(stop-1);
        for(int i=begin;i<stop;++i){
            if(i%512==0&&cancelled)return false;
            double elapsed=start+i/outputRate-pos;
            if(elapsed<0||elapsed>=c.duration)continue;
            double frame=audioSourceFrame(c,elapsed,source->sampleRate);
            int j=(int)frame;
            if(!isPositiveAndBelow(j,frames))continue;
            if(source->stream&&activePage!=j/scanFrames){
                // The 32-tap resampler and the linear interpolator must see
                // the source on both sides, including in reverse playback.
                constexpr int guard=16;
                activePage=j/scanFrames;
                origin=jmax(0,jmax(activePage*scanFrames,jmin(from,to))-guard);
                const int last=jmin(frames,jmin((activePage+1)*scanFrames,jmax(from,to)+1)+guard);
                if(cancelled||!source->readRegion(origin,last-origin,page))return false;
            }
            j-=origin;frame-=origin;
            const float frac=(float)(frame-j),g=c.gain*audioFade(c,elapsed);
            for(int ch=0;ch<2;++ch){
                const auto* ptr=data.getReadPointer(jmin(ch,data.getNumChannels()-1));
                const float v=filter?filter->read(ptr,data.getNumSamples(),frame):ptr[j]+(ptr[jmin(j+1,data.getNumSamples()-1)]-ptr[j])*frac;
                out.addSample(ch,i,g*v);
            }
        }
    }
    const float peak=out.getMagnitude(0,n);
    if(!std::isfinite(peak)||(peak<1.e-7f&&comparisonGain<=0.f))return false;
    // Spectral A/B uses the same headroom for both previews; independent
    // normalization could otherwise conceal the user's gain edit.
    out.applyGain(jmin(comparisonGain>0.f?comparisonGain:.7f,.5f/jmax(1.e-9f,peak)));
    const int edge=jmin(n/4,(int)(outputRate*.003));
    if(edge){out.applyGainRamp(0,edge,0,1);out.applyGainRamp(n-edge,edge,1,0);}
    return true;
}
}
