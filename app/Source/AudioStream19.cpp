#include "AudioStream19.h"
#include <cmath>
namespace hw {
using namespace juce;
struct AudioStream19::Workers {
    TimeSliceThread data{"Audio read ahead"},wave{"Waveform overview"};
    Workers(){
        data.startThread(Thread::Priority::high);
        wave.startThread(Thread::Priority::low);
    }
    static std::shared_ptr<Workers> get(){
        static std::mutex lock;
        static std::weak_ptr<Workers> pool;
        std::lock_guard<std::mutex> guard(lock);
        auto v=pool.lock();if(!v){v=std::make_shared<Workers>();pool=v;}
        return v;
    }
};
AudioStream19::AudioStream19(File file,Reader input)
    :frames((int)input->lengthInSamples),channels((int)jmin(2u,input->numChannels)),
     rate(input->sampleRate),source(std::move(file)),reader(std::move(input)),
     pages((frames+chunk-1)/chunk),lookup(std::make_unique<Lookup[]>((size_t)pages)),
     workers(Workers::get()){}
AudioStream19::~AudioStream19(){
    if(started){
        workers->data.removeTimeSliceClient(&audio);
        workers->wave.removeTimeSliceClient(&wave);
    }
}
AudioStream19::Reader AudioStream19::open()const{
    AudioFormatManager fmt;fmt.registerBasicFormats();
    Reader input(fmt.createReaderFor(source));
    if(!input||input->lengthInSamples!=frames||input->sampleRate!=rate||
        (int)jmin(input->numChannels,2u)!=channels)return {};
    return input;
}
bool AudioStream19::start(){
    if(!workers->data.isThreadRunning()||!workers->wave.isThreadRunning())return false;
    if(!decode(*reader,0,cache[0]))return false;
    cache[0].last.store(tick++);cache[0].number.store(0);lookup[0].index.store(0);
    loaded=1;
    started=true;
    workers->data.addTimeSliceClient(&audio);
    workers->wave.addTimeSliceClient(&wave);
    return true;
}
int AudioStream19::Client::useTimeSlice(){return waveform?owner.scanWaveform():owner.fillOne();}
bool AudioStream19::decode(AudioFormatReader& decoder,int page,Page& out){
    out.first=jmax(0,page*chunk-halo);
    out.count=jmin(frames,(page+1)*chunk+halo)-out.first;
    out.pcm.setSize(channels,chunk+2*halo,false,false,true);
    return decoder.read(&out.pcm,0,out.count,out.first,true,true);
}
bool AudioStream19::hint(int page,int priority) noexcept {
    if(!isPositiveAndBelow(page,pages))return true;
    auto& ref=lookup[page];
    const int index=ref.index.load(std::memory_order_acquire);
    if(index>=0&&cache[index].number.load(std::memory_order_acquire)==page){
        cache[index].last.store(tick.fetch_add(1,std::memory_order_relaxed),std::memory_order_relaxed);
        return true;
    }
    auto old=ref.priority.load(std::memory_order_relaxed);
    if(old<priority){
        // Only the engine posts requests. A racing consumer may have
        // already started filling this page; rechecking in the worker is cheap.
        old=ref.priority.exchange(priority,std::memory_order_acq_rel);
        if(!old)pending.fetch_add(1,std::memory_order_release);
    }
    return false;
}
bool AudioStream19::request(int frame,int direction,int ahead) noexcept{
    if(!isPositiveAndBelow(frame,frames))return true;
    const auto page=frame/chunk;
    const bool ready=hint(page,3);
    for(int i=1;i<=ahead;++i)hint(page+direction*i,i==1?2:1);
    return ready;
}
int AudioStream19::fillOne(){
    if(failed.load())return 100;
    if(pending.load(std::memory_order_acquire)<=0)return 3;
    int page=-1,priority=0;
    for(int n=0;n<pages;++n){
        int i=scan+n;if(i>=pages)i-=pages;
        const auto value=lookup[i].priority.load(std::memory_order_relaxed);
        if(value>priority){priority=value;page=i;if(value==3)break;}
    }
    if(page<0)return 1;
    scan=(page+1)%pages;
    auto& ref=lookup[page];
    if(!ref.priority.exchange(0))return 0;
    pending.fetch_sub(1,std::memory_order_release);
    if(ref.index.load()>=0)return 0;
    int victim=-1;uint64_t oldest=~uint64_t{};
    for(int i=0;i<slots;++i){
        auto& p=cache[i];
        if(p.pins.load()!=0)continue;
        const auto when=p.last.load();
        if(when<oldest){oldest=when;victim=i;if(!when)break;}
    }
    if(victim<0)return 0;
    auto& p=cache[victim];int free=0;
    if(!p.pins.compare_exchange_strong(free,-1,std::memory_order_acq_rel))return 0;
    const auto old=p.number.exchange(-1);
    if(old>=0)lookup[old].index.store(-1);
    const auto ok=decode(*reader,page,p);
    if(ok){
        p.last.store(tick++);p.number.store(page);
        loaded.fetch_add(1,std::memory_order_relaxed);
    }else failed.store(true);
    p.pins.store(0,std::memory_order_release);
    if(ok)ref.index.store(victim,std::memory_order_release);
    return 0;
}
bool AudioStream19::acquire(int frame,Window& view,bool offline){
    if(!isPositiveAndBelow(frame,frames))return false;
    const int page=frame/chunk;
    if(view.number==page)return view.pcm!=nullptr;
    view.release();view.number=page;
    Page* block=nullptr;
    if(offline){
        // The host exclusively owns the offline cursor during a render.
        // Do not depend on how quickly the live cache can refill.
        block=&renderPage;
        if(block->number.load()!=page){
            block->number.store(-1);
            if(!renderReader)renderReader=open();
            if(!renderReader||!decode(*renderReader,page,*block))return false;
            block->number.store(page);
        }
    }else{
        const auto index=lookup[page].index.load(std::memory_order_acquire);
        if(index>=0){
            auto& p=cache[index];
            int free=0;
            if(p.pins.compare_exchange_strong(free,1,std::memory_order_acquire)){
                if(p.number.load()==page){
                    block=&p;view.held=block;
                    p.last.store(tick.fetch_add(1,std::memory_order_relaxed),std::memory_order_relaxed);
                }else p.pins.store(0,std::memory_order_release);
            }
        }
        if(!block){hint(page,3);return false;}
    }
    view.first=block->first;view.count=block->count;view.pcm=&block->pcm;
    return true;
}
int AudioStream19::scanWaveform(){
    if(!waveReader)waveReader=open();
    if(!waveReader){complete=true;return -1;}
    const int bins=(int)peaks.size();
    const auto start=[&](int bin){return (int)((int64)bin*frames/bins);};
    const int first=start(waveBin),limit=jmin(bins,waveBin+jlimit(1,128,(int)((int64)65536*bins/frames)));
    const int n=jmin(frames-first,jmax(1,start(limit)-first+1));
    waveBuffer.setSize(channels,n,false,false,true);
    if(!waveReader->read(&waveBuffer,0,n,first,true,true)){waveReader.reset();complete=true;return -1;}
    while(waveBin<limit){
        const auto a=start(waveBin),b=start(waveBin+1);
        peaks[waveBin].store(waveBuffer.getMagnitude(a-first,jmax(1,b-a)),std::memory_order_relaxed);
        ++waveBin;
    }
    if(waveBin==bins){
        waveReader.reset();waveBuffer.setSize(0,0);complete.store(true);
        return -1;
    }
    return 1;
}
bool AudioStream19::read(int first,int count,AudioBuffer<float>& dst){
    std::lock_guard<std::mutex> guard(editLock);
    if(!editReader)editReader=open();
    return editReader&&editReader->read(&dst,0,count,first,true,true);
}
int AudioAsset::frames()const noexcept{return stream?stream->frames:samples.getNumSamples();}
int AudioAsset::channels()const noexcept{return stream?stream->channels:samples.getNumChannels();}
float AudioAsset::peakAt(int i)const noexcept{
    return isPositiveAndBelow(i,(int)peaks.size())?(stream?stream->peaks[i].load():peaks[i]):0.f;
}
bool AudioAsset::thumbnailReady()const noexcept{return !stream||stream->complete.load();}
bool AudioAsset::readRegion(int first,int count,AudioBuffer<float>& dst)const{
    if(first<0||count<=0||count>frames()-first)return false;
    dst.setSize(channels(),count,false,false,true);
    if(stream)return stream->read(first,count,dst);
    for(int i=0;i<channels();++i)dst.copyFrom(i,0,samples,i,first,count);
    return true;
}
float AudioAsset::magnitude(int first,int count)const{
    if(first<0||count<=0||count>frames()-first)return 0;
    if(!stream)return samples.getMagnitude(first,count);
    AudioBuffer<float> tmp;
    float peak=0;
    for(int n=0;n<count;n+=262144){
        if(!readRegion(first+n,jmin(262144,count-n),tmp))return 0;
        peak=jmax(peak,tmp.getMagnitude(0,tmp.getNumSamples()));
    }
    return peak;
}
Result AudioAsset::load(const File& f,std::unique_ptr<AudioFormatReader> input,bool useStream){
    if(!input||!input->numChannels||!std::isfinite(input->sampleRate)||input->sampleRate<=0||
       input->lengthInSamples<1||input->lengthInSamples>fileLimit/(jmin(2u,input->numChannels)*4))
        return Result::fail(String::fromUTF8("오디오 파일당 PCM 4 GiB까지 지원합니다."));
    sampleRate=input->sampleRate;
    if(useStream){
        stream=std::make_shared<AudioStream19>(f,std::move(input));
        if(!stream->start()){stream.reset();return Result::fail(String::fromUTF8("오디오 스트리밍 준비 실패"));}
    }else{
        const auto num=(int)input->lengthInSamples;
        samples.setSize((int)jmin(2u,input->numChannels),num);
        if(!input->read(&samples,0,num,0,true,true))return Result::fail(String::fromUTF8("오디오 읽기 실패"));
        for(size_t i=0;i<peaks.size();++i){
            const int start=(int)((int64_t)i*num/peaks.size()),end=(int)((int64_t)(i+1)*num/peaks.size());
            peaks[i]=samples.getMagnitude(start,jmax(1,end-start));
        }
    }
    return Result::ok();
}
// A sparse, non-musical stereo marker fixture exercises page seams,
// cold seeks, loop wrap, reverse playback, and resampling halos.
bool verifyStream19(const File& dir){
    const auto file=dir.getChildFile(Uuid().toString()+".wav");
    const auto output=dir.getChildFile(Uuid().toString()+".wav");
    const ScopeGuard cleanup{[&]{file.deleteFile();output.deleteFile();}};
    constexpr int frames=AudioStream19::chunk*17+717;
    {
        WavAudioFormat wav;
        std::unique_ptr<OutputStream> dst=file.createOutputStream();
        auto writer=wav.createWriterFor(dst,AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(2).withBitsPerSample(24));
        if(!writer)return false;
        AudioBuffer<float> block(2,frames);block.clear();
        for(int i=0;i<frames;++i){
            if((i+31)%AudioStream19::chunk>62&&i>2&&i<frames-4)continue;
            block.setSample(0,i,.1f+(i%17)*.003f);block.setSample(1,i,-.145f+(i%11)*.001f);
        }
        if(!writer->writeFromAudioSampleBuffer(block,0,frames))return false;
    }
    auto make=[&](bool disk){
        AudioFormatManager fmt;fmt.registerBasicFormats();
        auto a=std::make_shared<AudioAsset>();
        std::unique_ptr<AudioFormatReader> r(fmt.createReaderFor(file));
        if(!r||a->load(file,std::move(r),disk).failed())a.reset();
        return a;
    };
    auto data=make(true),ram=make(false);if(!data||!ram||!data->stream)return false;
    auto live=std::make_unique<AudioEngine>(),ref=std::make_unique<AudioEngine>();
    auto path=file.getFullPathName();live->assets[path]=data;ref->assets[path]=ram;
    Project project;project.bpm=120;project.loop=false;project.protectOutput=false;
    auto& track=project.tracks.emplace_back();track.instrument="audio";track.space=0;track.gain=1;
    auto& c=track.audioClips.emplace_back();c.file=path;c.duration=frames/48000.;c.fadeIn=c.fadeOut=0;
    AudioBuffer<float> a(2,512),b(2,512);
    auto compare=[&](bool checkSignal){
        if(!live->waitForStreamData(2000))return false;
        live->process(a,0,512);ref->process(b,0,512);
        if(checkSignal&&b.getMagnitude(0,512)<.001f)return false;
        for(int ch=0;ch<2;++ch)for(int i=0;i<512;++i)
            if(!std::isfinite(a.getSample(ch,i))||std::abs(a.getSample(ch,i)-b.getSample(ch,i))>2.e-6f)return false;
        return live->streamUnderflows.load()==0;
    };
    for(bool reverse:{false,true})for(int rate:{48000,44100}){
        c.reversed=reverse;
        for(auto* e:{live.get(),ref.get()}){
            e->setPlaying(false);e->prepare(rate,512);
            if(e->setProject(project,true).isNotEmpty())return false;
            e->seek(0);e->setPlaying(true);
        }
        if(!compare(true))return false;
        for(int index:{16,3,14,4,15,9,1,2,5,6,7,8,10,11,12,13,16,1}){
            const int seam=index*AudioStream19::chunk;
            const auto pos=project.beatAtSeconds(((reverse?frames-seam:seam)-230)/48000.);
            live->seek(pos);ref->seek(pos);
            if(!compare(true))return false;
        }
    }
    c.reversed=false;
    project.loop=true;project.loopStart=0;project.loopEnd=1.25;
    for(auto* e:{live.get(),ref.get()}){
        e->setPlaying(false);e->prepare(48000,512);
        if(e->setProject(project,true).isNotEmpty())return false;
        e->seek(0);e->setPlaying(true);
    }
    for(int i=0;i<135;++i)if(!compare(i==0))return false;
    live->setPlaying(false);ref->setPlaying(false);
    // No per-block prewarming on this pass. Read at more than real time,
    // use only each running callback's request queue, and exceed all pages.
    project.loop=false;
    for(auto* e:{live.get(),ref.get()}){
        if(e->setProject(project,true).isNotEmpty())return false;
        e->seek(0);e->setPlaying(true);
    }
    if(!live->waitForStreamData(2000))return false;
    for(int i=0;i<frames/512;++i){
        live->process(a,0,512);ref->process(b,0,512);
        for(int ch=0;ch<2;++ch)for(int k=0;k<512;++k)
            if(!std::isfinite(a.getSample(ch,k))||std::abs(a.getSample(ch,k)-b.getSample(ch,k))>2.e-6f)return false;
        if(i%4==0)Thread::sleep(4);
    }
    // A burst of seeks must settle on the newest request, not stale data.
    for(int k=0;k<72;++k)live->seek(project.beatAtSeconds((k%17)*AudioStream19::chunk/48000.));
    ref->seek(project.beatAtSeconds((71%17)*AudioStream19::chunk/48000.));
    if(!compare(true))return false;
    live->setPlaying(false);ref->setPlaying(false);
    live->offline=true;ref->offline=true;
    if(live->exportMix(output,project.endBeat(),24,false,nullptr,{0,project.endBeat()}).failed())return false;
    AudioFormatManager fmt;fmt.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> result(fmt.createReaderFor(output));
    if(!result||std::abs(result->lengthInSamples-frames)>1)return false;
    for(int i=0;i<17;++i){
        const int first=i*AudioStream19::chunk;
        if(!result->read(&a,0,512,first,true,true)||a.getMagnitude(0,32)<.001f)return false;
    }
    return data->stream->blocksRead()>12&&!data->stream->failed.load()&&live->streamUnderflows.load()==0;
}
} // namespace hw
