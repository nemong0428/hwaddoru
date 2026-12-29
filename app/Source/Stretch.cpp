#include "Audio.h"
#include "signalsmith-stretch/signalsmith-stretch.h"
namespace hw {
using namespace juce;
namespace {
// Signalsmith reads each input channel separately and can look back across
// a block boundary. Two small pages provide that view without materialising
// the entire source. stretchAsset runs during preparation or dry audition.
struct StretchInput {
    static constexpr int block=262144;
    const AudioAsset& source;
    const int first,length;
    struct Page {int origin=-1;AudioBuffer<float> data;};
    Page pages[2];
    bool failed=false;
    const std::atomic<bool>* cancelled=nullptr;
    struct Interrupted{};

    float sample(int ch,int frame){
        if(failed||!isPositiveAndBelow(frame,length)){failed=true;return 0;}
        if(cancelled&&(frame&1023)==0&&cancelled->load(std::memory_order_relaxed))throw Interrupted{};
        const int index=frame/block;
        auto& page=pages[index%2];
        const int origin=index*block;
        if(page.origin!=origin){
            if(!source.readRegion(first+origin,jmin(block,length-origin),page.data)){failed=true;return 0;}
            page.origin=origin;
        }
        return page.data.getSample(ch,frame-origin);
    }
    struct Channel {
        StretchInput& owner;
        int ch;
        float operator[](int frame)const{return owner.sample(ch,frame);}
    };
    Channel operator[](int ch){return {*this,ch};}
};
}
String stretchKey22(const AudioClip& c,double seconds){
    return c.file+"|"+String(c.sourceOffset,8)+"|"+String(c.duration,8)+"|"+String(seconds,8)+"|"+String(c.transpose,5)
         +"|"+String(c.formant,5)+"|"+String(c.stretchMode)+(c.preserveFormant?"p":"n");
}
void AudioEngine::cacheEditedAudio(const AudioClip& c,double seconds,const std::shared_ptr<AudioAsset>& rendered){
    const ScopedLock lock(configurationGuard);
    if(rendered){stretchCache[stretchKey22(c,seconds)]=rendered;keepStretch28(rendered);}
}
void AudioEngine::keepStretch28(const std::shared_ptr<AudioAsset>& sound){
    if(!sound)return;
    std::erase(recentStretch28,sound);
    recentStretch28.push_front(sound);
    size_t bytes=0;
    for(size_t i=0;i<recentStretch28.size();++i){
        bytes+=(size_t)recentStretch28[i]->frames()*(size_t)recentStretch28[i]->channels()*sizeof(float);
        if(i&&bytes>128u*1024*1024){recentStretch28.resize(i);break;}
    }
}
std::shared_ptr<AudioAsset> stretchAsset(const AudioAsset &original,const AudioClip &clip,double seconds,const std::atomic<bool>* cancel) {
    if((cancel&&cancel->load())||!std::isfinite(clip.transpose)||std::abs(clip.transpose)>24||
       !std::isfinite(clip.formant)||std::abs(clip.formant)>12||!isPositiveAndBelow(clip.stretchMode,3))return {};
    const int channels=original.channels();
    const double sr=original.sampleRate, frames=seconds*sr;
    if(channels<1||channels>2||sr<1000||sr>768000||!std::isfinite(frames)||frames<1||
       frames*channels*sizeof(float)>128.*1024*1024||!std::isfinite(clip.sourceOffset)||
       clip.sourceOffset<0||clip.sourceOffset>=original.duration()||!std::isfinite(clip.duration)||clip.duration<=0)
        return {};
    const int first=roundToInt(clip.sourceOffset*sr);
    const int count=roundToInt(jmin(clip.duration*sr,(double)original.frames()-first));
    if(count<1)return {};
    auto data=std::make_shared<AudioAsset>();
    data->sampleRate=sr;
    const int out=roundToInt(frames);
    data->samples.setSize(channels,out);
    // Keep staged previews, Undo and offline renders reproducible.
    signalsmith::stretch::SignalsmithStretch<float> stretch(22);
    // Each warp slice starts a fresh analysis window. The default 120 ms
    // window cannot preroll on a short transient; resize it to fit both sides.
    constexpr double secondsPerWindow[]={.12,.042,.18};
    const int window=jmin(int(sr*secondsPerWindow[clip.stretchMode]),jmin(count,out)*3/4);
    if(clip.stretchMode==0&&window>=int(sr*.12))stretch.presetDefault(channels,sr);
    else stretch.configure(channels,jmax(64,window),jmax(16,window/(clip.stretchMode==2?6:4)));
    stretch.setTransposeSemitones(clip.transpose);
    stretch.setFormantSemitones(clip.formant,clip.preserveFormant);
    const float rate=float(count)/out;
    if(double(rate)*stretch.outputLatency()+stretch.inputLatency()>=std::numeric_limits<int>::max())return {};
    const bool shortInput=count<stretch.outputSeekLength(rate);
    if(((original.stream&&count>StretchInput::block)||cancel)&&!shortInput){
        StretchInput input{original,first,count,{},false,cancel};
        try{
            if(!stretch.exact(input,count,data->samples.getArrayOfWritePointers(),out)||input.failed)return {};
        }catch(const StretchInput::Interrupted&){return {};}
        return data;
    }
    const int factor=shortInput?(128+jmin(count,out)-1)/jmin(count,out):1;
    if(shortInput&&(int64_t(count)+out)*factor*channels*sizeof(float)>16*1024*1024)return {};
    AudioBuffer<float> crop;
    if(original.stream&&!original.readRegion(first,count,crop))return {};
    std::array<const float*,2> in{};
    for(int i=0;i<channels;++i)in[i]=original.stream?crop.getReadPointer(i):original.samples.getReadPointer(i,first);
    if(shortInput){
        // Sub-window cuts (e.g. 1 ms at a low sample rate). Pad in exactly
        // the same ratio, never reading beyond the clip or into the next take.
        AudioBuffer<float> src(channels,count*factor),dst(channels,out*factor);
        src.clear();
        const int centre=factor/2;
        for(int i=0;i<channels;++i)src.copyFrom(i,count*centre,in[i],count);
        if(!stretch.exact(src.getArrayOfReadPointers(),src.getNumSamples(),dst.getArrayOfWritePointers(),dst.getNumSamples()))
            return {};
        for(int i=0;i<channels;++i)data->samples.copyFrom(i,0,dst,i,out*centre,out);
    }else if(!stretch.exact(in,count,data->samples.getArrayOfWritePointers(),out))return {};
    return data;
}
} // namespace hw
