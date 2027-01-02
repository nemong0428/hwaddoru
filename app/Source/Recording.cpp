#include "AudioSettings28.h"
#include "Isolated22.h"
#include "Recording.h"
#include "Cues12.h"
#include "SharedOutputs12.h"
#include "Studio.h"
#include "EditorStyle21.h"
#include "MicAccess.h"
#include "LoopTake11.h"
#include "Groove11.h"
#include "EditOps.h"
#include <bit>

namespace hw {
using namespace juce;
namespace {
String ko(const char* s){return String::fromUTF8(s);}
constexpr int64 pcmBudget=limits21::recordPCM;
constexpr int maxTakes=32;
int laneCount(unsigned mask){return mask?(int)std::popcount(mask):1;}
bool validMask(unsigned mask){return mask>0&&mask<(1u<<maxInputs22);}
int activeInputCount(const AudioEngine& e){
    auto* d=e.devices.getCurrentAudioDevice();
    return d?jmin(maxInputs22,d->getActiveInputChannels().countNumberOfSetBits()):0;
}
String inputName(int ordinal){return "In "+String(ordinal).paddedLeft('0',2);}

// The order of the files, capture pointers and takes is the same even with
// holes in the user mask. The explicitly chosen name is the first channel.
std::vector<File> captureFiles(const File& base,unsigned mask){
    std::vector<File> paths{base};
    if(!mask)return paths;
    mask&=mask-1;
    for(int ch=0;ch<maxInputs22;++ch)if(mask&(1u<<ch))
        paths.push_back(base.getSiblingFile(base.getFileNameWithoutExtension()+" "+inputName(ch+1)+".wav"));
    return paths;
}

// One FIFO provides block atomicity. A full FIFO can never admit the left
// member of a pair while losing the right member. File I/O runs exclusively
// in the disk worker, except for opening and closing the streams.
class InputWriter22 final : public AudioFormatWriter {
    std::vector<std::unique_ptr<AudioFormatWriter>> writers;
    std::atomic<bool>& failed;
    bool diskStopped=false;
public:
    InputWriter22(double rate,int channels,std::vector<std::unique_ptr<AudioFormatWriter>> streams,std::atomic<bool>& fault)
        :AudioFormatWriter(nullptr,"WAV",rate,(unsigned)channels,24),writers(std::move(streams)),failed(fault){}
    bool write(const int** samples,int n)override{
        // An input overrun must still flush already queued samples. A disk
        // error on any member must stop all subsequent disk writes together.
        if(diskStopped)return false;
        for(size_t k=0;k<writers.size();++k){
            const int* mono[]{samples[k],nullptr};
            if(!writers[k]->write(writers.size()==1?samples:mono,n)){
                diskStopped=true;failed=true;return false;
            }
        }
        return true;
    }
    bool flush()override{
        bool ok=true;
        for(auto& w:writers)ok=w->flush()&&ok;
        if(!ok){diskStopped=true;failed=true;}
        return ok;
    }
};

// Only for files this session has just created. Anything longer than a header stays.
void removeEmpty(const std::vector<File>& files){
    for(auto& f:files)if(f.existsAsFile()&&f.getSize()<1024)f.deleteFile();
}

using RecordBuffer=AudioFormatWriter::ThreadedWriter;
Result createCapture(const std::vector<File>& files,int channels,double rate,TimeSliceThread& thread,
                     std::atomic<bool>& fault,std::unique_ptr<RecordBuffer>& dest){
    if(files.empty()||!isPositiveAndBelow(channels-1,maxInputs22)||
       (files.size()>1&&(int)files.size()!=channels)||(files.size()==1&&channels>2))
        return Result::fail(ko("입력 채널 구성을 확인하세요."));
    for(auto& f:files)
        if(f.exists()||f.isSymbolicLink())return Result::fail(ko("같은 이름의 파일이 있습니다. 새 이름을 선택하세요.\n")+f.getFileName());
    if(!thread.isThreadRunning()&&!thread.startThread())return Result::fail(ko("녹음 저장을 시작할 수 없습니다."));
    WavAudioFormat format;
    std::vector<File> made;
    bool complete=false;
    const ScopeGuard tidy{[&]{if(!complete)removeEmpty(made);}};
    std::vector<std::unique_ptr<AudioFormatWriter>> streams; // Closed before the files are removed.
    for(auto& f:files){
        // No buffer of its own: blocks lost in one when the disk fills up would still
        // count in the header, and the file could not be opened again.
        std::unique_ptr<OutputStream> out=f.createOutputStream(16);
        if(out)made.push_back(f);
        if(!out||out->getPosition()!=0)return Result::fail(ko("새 녹음 파일을 만들 수 없습니다.\n")+f.getFileName());
        auto writer=format.createWriterFor(out,AudioFormatWriterOptions{}.withSampleRate(rate)
               .withNumChannels(files.size()==1?channels:1).withBitsPerSample(24));
        if(!writer)return Result::fail(ko("녹음 파일을 열 수 없습니다.\n")+f.getFileName());
        streams.push_back(std::move(writer));
    }
    auto writer=std::make_unique<InputWriter22>(rate,channels,std::move(streams),fault);
    dest=std::make_unique<RecordBuffer>(writer.release(),thread,131072);
    dest->setFlushInterval(roundToInt(rate*2.));
    complete=true;return Result::ok();
}


Result makePlan(const Project& project,const RecordingOptions& options,double cursor,double sr,int channels,
                int reported,int64 budget,RecordingPlan& plan){
    const bool repeat=options.takes>1;
    if(options.splitInputs&&(!validMask(options.armed)||channels!=laneCount(options.armed)))
        return Result::fail(ko("분리 녹음할 입력을 선택하세요."));
    if(options.takes<1||options.takes>maxTakes||project.tracks.size()+options.takes*(options.splitInputs?channels:1)>limits21::tracks)
        return Result::fail(ko("테이크를 놓을 빈 트랙이 부족합니다. 개수를 줄여 주세요."));
    plan={};
    plan.start=repeat?project.loopStart:cursor;
    plan.end=repeat?project.loopEnd:plan.start;
    plan.inputMask=options.splitInputs?options.armed:0;
    plan.source=options.source;plan.rate=sr;plan.takes=options.takes;
    if(!std::isfinite(sr)||sr<8000||sr>768000||channels<1||channels>(options.splitInputs?maxInputs22:2)||
        !isPositiveAndBelow(plan.source,maxInputs22+1)||!std::isfinite(options.offsetMs))
        return Result::fail(ko("입력 장치와 지연 설정을 확인하세요."));
    if(!std::isfinite(plan.start)||plan.start<0||plan.start>65532||
       (repeat&&(!std::isfinite(plan.end)||plan.end<=plan.start||plan.end>65536)))
        return Result::fail(ko("Playlist에서 루프 구간을 지정하세요."));
    const auto meter=project.meterAt(plan.start);
    plan.beatsPerBar=meter.numerator;
    plan.framesPerBeat=sr*60./project.tempoAt(plan.start)*4./meter.denominator;
    plan.preRoll=std::llround(plan.framesPerBeat*meter.numerator*jlimit(0,2,options.countBars));
    plan.advance=(options.compensate?jmax(0,reported):0)+std::llround(sr*jlimit(-250.,250.,options.offsetMs)*.001);
    // PCM limit applies to each file, free-space reserve to the whole capture.
    plan.maxFrames=jmin(pcmBudget/((options.splitInputs?1:channels)*(int64)sizeof(float)),
                        budget/(channels*(int64)sizeof(float)));
    if(plan.maxFrames<sr)return Result::fail(ko("녹음할 디스크 공간이 부족합니다."));
    const auto start=project.secondsAt(plan.start);
    if(plan.advance<0&&project.beatAtSeconds(start-plan.advance/sr)>65532.)
        return Result::fail(ko("지연 보정 후 녹음 시작점이 타임라인 범위를 벗어납니다."));
    if(!repeat){
        // Positive latency is discarded from the source. Negative latency
        // moves the clip forward instead, reducing the space left at the end.
        const auto available=(int64)std::floor((project.secondsAt(65536.)-start)*sr+1.e-7)+plan.advance;
        plan.maxFrames=jmin(plan.maxFrames,available);
        if(plan.maxFrames-jmax<int64>(0,plan.advance)<(int64)std::ceil(sr*.001))
            return Result::fail(ko("녹음할 타임라인 구간이 부족합니다."));
    }
    if(repeat){
        // The transport wraps on the first whole frame at or after the end.
        const double span=project.secondsAt(plan.end)-project.secondsAt(plan.start);
        plan.period=(int64)std::ceil(span*sr-1.e-5); // The same tolerance as in process().
        if(plan.period<sr*.05||std::abs(plan.advance)>=plan.period)
            return Result::fail(ko("루프가 너무 짧습니다. 지연 보정값보다 긴 구간을 선택하세요."));
        const auto total=plan.period*plan.takes+jmax<int64>(0,plan.advance);
        if(total>plan.maxFrames)return Result::fail(ko("테이크가 녹음 한도를 넘습니다. 반복 횟수나 루프 길이를 줄여 주세요."));
        plan.maxFrames=total;
    }
    return Result::ok();
}

// The original WAV is never shifted or rewritten. Each take references the
// captured sample range corresponding to its exact transport interval.
int appendTakes(Project& project,const File& file,const RecordingPlan& plan,int64 frames){
    const bool cycle=plan.repeated();
    const auto rate=plan.rate;
    const auto suffix=Uuid().toString().substring(0,6);
    const String folder=cycle?String("Takes ")+suffix:String();
    const int first=(int)project.tracks.size();
    int selected=-1;
    const double loopSeconds=project.secondsAt(plan.end)-project.secondsAt(plan.start);
    for(int i=0;i<plan.takes&&project.tracks.size()<limits21::tracks;++i){
        const int64 from=plan.advance+i*plan.period;
        const int64 trim=jmax<int64>(0,from);
        const int64 limit=cycle?jmin(frames,from+plan.period):frames;
        if(limit<=trim)break;
        const double padding=(trim-from)/rate;
        const double length=jmin((limit-trim)/rate,cycle?loopSeconds-padding:86400.);
        if(length<.001)continue;
        auto& track=project.tracks.emplace_back();
        track.instrument="audio";track.folder=folder;track.space=0;
        track.colour=studio_ui::trackColour((int)project.tracks.size()-1);
        track.name=cycle?"Take "+String(i+1).paddedLeft('0',2):"Recording "+String((int)project.tracks.size());
        auto& clip=track.audioClips.emplace_back();
        clip.sourceOffset=trim/rate;clip.file=file.getFullPathName();clip.name=track.name;
        clip.start=padding==0?plan.start:project.beatAtSeconds(project.secondsAt(plan.start)+padding);
        clip.duration=length;clip.fadeIn=clip.fadeOut=jmin(.005,length*.2);
        const bool complete=cycle&&limit-trim==plan.period;
        if(selected<0||complete)selected=(int)project.tracks.size()-1;
    }
    for(int i=first;i<(int)project.tracks.size();++i)project.tracks[(size_t)i].mute=i!=selected;
    return selected;
}
// Each input gets a dedicated subfolder. Takes in one folder can be
// auditioned or comped without silencing another simultaneous microphone.
int appendCapture(Project& project,const File& file,const RecordingPlan& plan,int64 frames){
    if(!plan.inputMask)return appendTakes(project,file,plan,frames);
    const auto paths=captureFiles(file,plan.inputMask);
    const size_t begin=project.tracks.size();
    if(!validMask(plan.inputMask)||begin+paths.size()*plan.takes>limits21::tracks)return -1;
    const String group=(plan.repeated()?String("Takes "):String("Recording "))+Uuid().toString().substring(0,8);
    int selected=-1;
    size_t fileIndex=0;
    for(int ch=0;ch<maxInputs22;++ch)if(plan.inputMask&(1u<<ch)){
        const auto start=project.tracks.size();
        const auto take=appendTakes(project,paths[fileIndex++],plan,frames);
        if(take<0){project.tracks.resize(begin);return -1;}
        if(selected<0)selected=take;
        for(size_t i=start;i<project.tracks.size();++i){
            auto& t=project.tracks[i];
            t.folder=group+(plan.repeated()?"/"+inputName(ch+1):String());
            t.name=inputName(ch+1)+(plan.repeated()?"  "+t.name:String());
            t.audioClips.front().name=t.name;
        }
    }
    return selected;
}
int latency(const AudioEngine& engine){
    if(auto* d=engine.devices.getCurrentAudioDevice())
        return jmax(0,d->getInputLatencyInSamples())+jmax(0,d->getOutputLatencyInSamples())+engine.latencySamples();
    return engine.latencySamples();
}
}

Result AudioEngine::ensureInput(int source){
    auto active=[this]{
        auto* d=devices.getCurrentAudioDevice();
        return d?d->getActiveInputChannels().countNumberOfSetBits():0;
    };
    if(!active()){
        auto before=devices.getAudioDeviceSetup();
        // An explicit input mask changes JUCE's default channel count. Preserve
        // the original playback-only state even when its device name is set.
        before.useDefaultInputChannels=false;
        before.inputChannels.clear();
        auto setup=before;
        if(setup.inputDeviceName.isEmpty()){
            if(auto* type=devices.getCurrentDeviceTypeObject()){
                auto names=type->getDeviceNames(true);int index=type->getDefaultDeviceIndex(true);
                if(isPositiveAndBelow(index,names.size()))setup.inputDeviceName=names[index];
            }
        }
        if(setup.inputDeviceName.isEmpty())return Result::fail(ko("오디오 설정에서 입력 장치를 고르세요."));
        // The playback-only device manager was initialized with zero default inputs.
        // Specify a real mask, and fall back to one channel on mono devices.
        setup.useDefaultInputChannels=false;setup.inputChannels.clear();
        String error;
        for(int n=2;n>=1;--n){
            setup.inputChannels.clear();setup.inputChannels.setRange(0,n,true);
            error=devices.setAudioDeviceSetup(setup,true);
            if(error.isEmpty()&&active())break;
        }
        if(!active()||error.isNotEmpty()){
            devices.setAudioDeviceSetup(before,true);
            return Result::fail(error.isEmpty()?ko("오디오 설정에서 입력 장치를 고르세요."):error);
        }
        previousDevice=before;temporaryDevice=devices.getAudioDeviceSetup();
    }
    if(!isPositiveAndBelow(source,maxInputs22+1)||source>active())
        return Result::fail(ko("선택한 입력이 없습니다. 오디오 설정에서 입력 채널을 켜세요."));
    if(!devices.getCurrentAudioDevice()||devices.getCurrentAudioDevice()->getActiveOutputChannels().isZero())
        return Result::fail(ko("오디오 설정에서 출력 장치를 켜세요."));
    return Result::ok();
}
void AudioEngine::restoreInput(){
    if(monitorOn||recordActive||!previousDevice||!temporaryDevice)return;
    const auto original=*previousDevice,temporary=*temporaryDevice;
    auto setup=devices.getAudioDeviceSetup();
    previousDevice.reset();temporaryDevice.reset();
    // Keep an output or buffer that was changed meanwhile, but always close the borrowed input.
    if(devicememory::sameInput(setup,temporary)){
        devicememory::copyInput(setup,original);
        const auto error=devices.setAudioDeviceSetup(setup,true);
        if(error.isNotEmpty())devices.closeAudioDevice();
    }else if(setup.useDefaultInputChannels){
        // Another input took over, with as many channels as the borrowed one had.
        setup.useDefaultInputChannels=false;setup.inputChannels.clear();
        devices.setAudioDeviceSetup(setup,true);
    }
}
Result AudioEngine::enableMonitor(bool on,int source){
    if(on){
        if(offline||midiRecording()||(recordComplete&&recordActive))return Result::fail(ko("현재는 모니터링을 시작할 수 없습니다."));
        auto result=ensureInput(source);if(result.failed()){restoreInput();return result;}
        monitorSource=source;
    }
    monitorOn=on;
    if(!on)restoreInput();
    return Result::ok();
}
void AudioEngine::setMonitorLevel(float db) noexcept{monitorDb=std::isfinite(db)?jlimit(-60.f,-6.f,db):-24.f;}
bool AudioEngine::usesFile(const File& file)const{
    if(asset(file.getFullPathName()))return true;
    const ScopedLock lock(guard);
    const auto same=[&](const String& path){return File::isAbsolutePath(path)&&File(path)==file;};
    for(auto& t:project.tracks){
        if(same(t.frozenFile))return true;
        for(auto& c:t.audioClips)if(same(c.file))return true;
    }
    return false;
}
// By identity: JUCE renames devices when another one of the same name comes or goes.
bool AudioEngine::inputPresent()const{
    auto* type=devices.getCurrentDeviceTypeObject();auto* device=devices.getCurrentAudioDevice();
    return type&&device&&type->getIndexOfDevice(device,true)>=0;
}
void AudioEngine::watchRecording(uint32 now){
    if(!recordActive||recordComplete)return;
    bool lost=false;
    // Counts up through the count-in and the take.
    const auto frames=recordedSamples.load()-preRollLeft.load();
    if(frames!=watchedFrames){watchedFrames=frames;watchedAt=now;}
    else lost=now-watchedAt>3000;
    // With a separate output device JUCE keeps running and repeats or clears the input.
    if(!lost&&inputListed&&now-inputCheckedAt>500){inputCheckedAt=now;lost=!inputPresent();}
    if(lost){recordOverrun=true;recordComplete=true;}
}
int AudioEngine::remainingCount() const noexcept {
    const auto left=preRollLeft.load();
    if(!isRecording()||!left||recordPlan.framesPerBeat<=0)return 0;
    return (int)std::ceil((left-.5)/recordPlan.framesPerBeat);
}
int AudioEngine::currentTake()const noexcept {
    return recordPlan.period>0?jlimit(1,recordPlan.takes,1+(int)(jmax<int64>(0,recordedFrames()-recordPlan.advance)/recordPlan.period)):1;
}

Result AudioEngine::beginRecording(const File& file,const RecordingOptions& opts){
    if(isRecording()||midiRecording()||offline)return Result::fail(ko("다른 녹음이나 내보내기를 먼저 마치세요."));
    if(file.exists()||file.isSymbolicLink())return Result::fail(ko("녹음은 새 파일에 저장하세요."));
    bool started=false;
    const ScopeGuard restore{[&]{if(!started)restoreInput();}};
    if(auto result=ensureInput(opts.splitInputs?0:opts.source);result.failed())return result;
    auto* device=devices.getCurrentAudioDevice();
    const int active=activeInputCount(*this);
    if(opts.splitInputs&&(!validMask(opts.armed)||(opts.armed>>active)!=0))
        return Result::fail(ko("선택한 입력이 없습니다. 오디오 설정에서 입력 채널을 켜세요."));
    recordChannels=opts.splitInputs?laneCount(opts.armed):opts.source==0?jmin(2,active):1;
    recordRate=device->getCurrentSampleRate();
    // WAV is written on a background thread, then reopened by the same
    // streaming path as imported files. Leave space for project recovery.
    const auto freeSpace=file.getParentDirectory().getBytesFreeOnVolume();
    const int64 available=freeSpace>0?jmax<int64>(0,freeSpace-256LL*1024*1024):pcmBudget;
    {
        const ScopedLock lock(guard),listed(assetGuard);
        const int streams=(int)std::count_if(assets.begin(),assets.end(),[](auto& a){return a.second&&a.second->stream;});
        if(streams+(opts.splitInputs?recordChannels:1)>limits21::streams)return Result::fail(ko("스트리밍 원본 수 한도에 도달했습니다."));
        auto result=makePlan(project,opts,cursor,recordRate,recordChannels,latency(*this),available,recordPlan);
        if(result.failed())return result;
    }
    recordPlan.expectedInputs=active;
    recordPlan.pdc=latencySamples();
    const auto files=captureFiles(file,recordPlan.inputMask);
    // A clip may still use a file that was deleted outside the app.
    for(auto& f:files)if(usesFile(f))
        return Result::fail(ko("이 프로젝트에서 이미 쓰는 파일 이름입니다. 새 이름을 선택하세요.\n")+f.getFileName());
    recordOverrun=false;
    bool created=false;
    const ScopeGuard tidy{[&]{if(created&&!started)removeEmpty(files);}};
    std::unique_ptr<RecordBuffer> pending;
    if(auto result=createCapture(files,recordChannels,recordRate,recordThread,recordOverrun,pending);result.failed())return result;
    created=true;
    const ScopedLock callback(devices.getAudioCallbackLock());
    const ScopedLock lock(recordGuard);
    if(devices.getCurrentAudioDevice()!=device||recordRate!=sampleRate||active!=activeInputCount(*this))return Result::fail(ko("오디오 장치가 변경되었습니다. 다시 시도하세요."));
    seek(recordPlan.start);recordWriter=std::move(pending);
    preRollLeft=recordPlan.preRoll;recordedSamples=0;recordComplete=false;recordHeard=false;missedCapture=0;
    watchedFrames=std::numeric_limits<int64>::min();inputCheckedAt=0;
    inputListed=inputPresent();
    setPlaying(true);recordActive=true;started=true;return Result::ok();
}
double AudioEngine::finishRecording(){
    if(!recordActive)return 0;
    std::unique_ptr<AudioFormatWriter::ThreadedWriter> finishing;
    {
        const ScopedLock callback(devices.getAudioCallbackLock());
        recordActive=false;setPlaying(false);
        const ScopedLock lock(recordGuard);
        finishing=std::move(recordWriter);preRollLeft=0;
    }
    finishing.reset();restoreInput();
    return recordedSamples.load()/recordRate;
}

void AudioEngine::audioDeviceIOCallbackWithContext(const float* const* inputs,int inputChannels,float* const* outputs,int channels,int samples,const AudioIODeviceCallbackContext&){
    if(samples<=0)return;
    if(offline){for(int ch=0;outputs&&ch<channels;++ch)if(outputs[ch])FloatVectorOperations::clear(outputs[ch],samples);return;}
    const auto began=Time::getMillisecondCounterHiRes();
    isolate22::longestWait.store(0,std::memory_order_relaxed);
    processDeviceBlock(inputs,inputChannels,outputs,channels,samples);
    const auto ms=Time::getMillisecondCounterHiRes()-began;
    if(ms>slowBlock.ms.load(std::memory_order_relaxed)){
        slowBlock.plugin=isolate22::longestWait.load(std::memory_order_relaxed);
        slowBlock.time=began;
        slowBlock.ms=ms;
    }
}

void AudioEngine::processDeviceBlock(const float* const* inputs,int inputChannels,float* const* outputs,int channels,int samples){
    if(recordActive&&recordOverrun){recordComplete=true;playing=false;}
    const bool rec=recordActive.load()&&!recordComplete.load();
    // Hosts may compact the enabled channels or supply null pointers in the
    // hardware slots. UI ordinals refer to the sequence of active inputs.
    std::array<const float*,maxInputs22> live{};
    int present=0;
    for(int i=0;inputs&&i<inputChannels&&present<maxInputs22;++i)if(inputs[i])live[(size_t)present++]=inputs[i];
    auto input=[&](int ch)->const float*{return isPositiveAndBelow(ch,present)?live[(size_t)ch]:nullptr;};
    for(int ch=0;ch<maxInputs22;++ch){
        float level=0;
        if(auto* data=input(ch)){
            auto range=FloatVectorOperations::findMinAndMax(data,samples);
            level=jmax(std::abs(range.getStart()),std::abs(range.getEnd()));
        }
        micPeak[ch]=jmax(level,micPeak[ch].load()*.89f);
    }
    const int lead=rec?(int)jmin<int64>(preRollLeft.load(),samples):0;
    int run=samples-lead;
    if(rec&&run>0){
        const auto remaining=recordPlan.maxFrames-recordedSamples.load();
        run=(int)jmin<int64>(remaining,run);
        std::array<const float*,maxInputs22> selected{};
        int used=0;
        if(recordPlan.inputMask){
            for(int ch=0;ch<present;++ch)
                if(recordPlan.inputMask&(1u<<ch))selected[(size_t)used++]=live[(size_t)ch]+lead;
        }else{
            for(int k=0;k<recordChannels;++k)
                if(auto* p=input(recordPlan.source?recordPlan.source-1:k))selected[(size_t)used++]=p+lead;
        }
        const ScopedTryLock lock(recordGuard);
        if(lock.isLocked()&&recordWriter&&used==recordChannels&&run>0&&
           (!recordPlan.expectedInputs||recordPlan.expectedInputs==present)&&recordWriter->write(selected.data(),run)){
            recordedSamples+=run;
            for(int k=0;k<used&&!recordHeard;++k){
                const auto range=FloatVectorOperations::findMinAndMax(selected[(size_t)k],run);
                if(jmax(std::abs(range.getStart()),std::abs(range.getEnd()))>1.e-6f)recordHeard=true;
            }
        }else{
            // Never concatenate a later buffer over lost time. Retain the valid prefix.
            recordOverrun=true;recordComplete=true;run=0;
        }
    }
    float* main[2]{};
    const int jacks=cues12->main.load(),left=jacks/65536-1,right=jacks%65536-1;
    if(outputs&&isPositiveAndBelow(left,channels))main[0]=outputs[left];
    if(main[0]&&isPositiveAndBelow(right,channels))main[1]=outputs[right];
    if(!main[0]){
        for(int ch=0;outputs&&ch<channels;++ch)if(outputs[ch])FloatVectorOperations::clear(outputs[ch],samples);
        if(rec){recordOverrun=true;recordComplete=true;}
        return;
    }
    const int outCh=main[1]?2:1;
    for(int ch=0;ch<channels;++ch)if(outputs[ch]&&outputs[ch]!=main[0]&&outputs[ch]!=main[1])FloatVectorOperations::clear(outputs[ch],samples);
    AudioBuffer<float> buffer(main,outCh,samples);
    if(lead>0||run<samples)buffer.clear();
    // Short neutral clicks, delayed like the music. They never enter the recording,
    // master chain, meters, or offline render.
    const auto countIn=[&](int first,int amount,int64 elapsed){
        const ScopedTryLock lock(guard);
        if(lock.isLocked())cues12->lend(outputs,channels);
        for(int i=0;i<amount&&elapsed+i<recordPlan.preRoll;++i){
            if(elapsed+i<0)continue;
            const auto phase=std::fmod((double)(elapsed+i),recordPlan.framesPerBeat);
            const auto seconds=phase/recordRate;
            if(seconds>.022)continue;
            const auto pulse=(float)(.13*std::sin(seconds*MathConstants<double>::twoPi*1300)*std::exp(-seconds*190.));
            for(int ch=0;ch<outCh;++ch)buffer.addSample(ch,first+i,pulse);
            if(lock.isLocked()&&cues12->clicks)for(int k=0;k<cues12->count;++k)
                if(const auto& m=cues12->mix[(size_t)k];m.click)cues12->feed(k,first+i,{pulse*m.clickLevel,pulse*m.clickLevel});
        }
        if(lock.isLocked())cues12->takeBack();
    };
    if(lead>0){
        countIn(0,lead,recordPlan.preRoll-preRollLeft.load()-recordPlan.pdc);
        preRollLeft-=lead;
    }
    if(run>0){
        lent12=outputs;lentCount12=channels;
        process(buffer,lead,run);
        lent12=nullptr;lentCount12=0;
        if(!rec)mixAudition(buffer);
        // The last clicks still sound while the music is on its way through the plug-ins.
        else if(recordPlan.preRoll>0)countIn(lead,run,recordPlan.preRoll-recordPlan.pdc+recordedSamples.load()-run);
    }
    if(rec&&(recordComplete||recordedSamples>=recordPlan.maxFrames)){
        recordComplete=true;playing=false;
    }
    const int source=monitorSource.load();
    auto* a=input(jmax(0,source-1));
    auto* b=source==0&&input(1)?input(1):a;
    const auto gain=monitorOn&&a?Decibels::decibelsToGain(monitorDb.load()):0.f;
    if(a&&(gain>0||monitorRamp>0)){
        const float delta=(gain-monitorRamp)/samples;
        for(int i=0;i<samples;++i){
            monitorRamp+=delta;
            for(int ch=0;ch<outCh;++ch){
                const float dry=buffer.getSample(ch,i),sample=(ch?b:a)[i];
                if(std::isfinite(sample)&&std::abs(dry)<.99f)
                    buffer.setSample(ch,i,jlimit(-.99f,.99f,dry+monitorRamp*jlimit(-1.f,1.f,sample)));
            }
        }
    }
    monitorRamp=gain;
}
void AudioEngine::audioDeviceAboutToStart(AudioIODevice* device){
    monitorRamp=0;
    {
        auto name=devices.getAudioDeviceSetup().outputDeviceName;
        if(name.isEmpty())name=device->getName();
        StringArray shared;std::vector<int> counts;
        for(const auto& o:sharedOutputs12()){shared.add(String(o.name.c_str()));counts.push_back(o.channels);}
        separate12=out12::separate(device->getTypeName(),name,shared,counts);
        const ScopedLock lock(guard);
        cues12->device=device->getTypeName()+"|"+name;
        cues12->active=out12::limited(device->getActiveOutputChannels(),separate12);
        cues12->clear();for(auto& m:cues12->mix)m.ramp=0;
        cues12->resolve();
    }
    prepare(device->getCurrentSampleRate(),device->getCurrentBufferSizeSamples());
}
void AudioEngine::audioDeviceStopped(){
    playing=false;monitorOn=false;monitorRamp=0;for(auto& v:micPeak)v=0;
    if(recordActive&&!recordComplete){recordOverrun=true;recordComplete=true;}
    // A loop recording ends with its device, also during the count-in.
    const ScopedLock lock(guard);if(taking&&!takeRange.isEmpty())takeWait=0;
}

void Studio::toggleRecord(){
    if(audio.isRecording()){finishRecording();return;}
    if(audio.midiRecording()){toggleMidiTake();return;}
    if(busy())return;
    if(recordingOptions.splitInputs&&!validMask(recordingOptions.armed)){showError(ko("녹음 설정에서 한 개 이상의 입력을 선택하세요."));return;}
    if(project.tracks.size()+recordingOptions.takes*(recordingOptions.splitInputs?laneCount(recordingOptions.armed):1)>limits21::tracks){showError(ko("테이크를 놓을 트랙이 부족합니다. 녹음 설정에서 횟수를 줄여 주세요."));return;}
    if(!microphoneAllowed()){
        requestMicrophone([safe=Component::SafePointer<Studio>(this)](bool allowed){
            if(!safe||safe->audio.isRecording()||safe->audio.midiRecording())return;
            if(allowed)safe->toggleRecord();
            else safe->showError(ko("마이크 접근을 허용해야 녹음할 수 있습니다.\n시스템 설정 → 개인정보 보호 및 보안 → 마이크에서 Hwaddoru를 켜 주세요."));
        });
        return;
    }
    const auto music=File::getSpecialLocation(File::userMusicDirectory);
    auto suggested=music.getNonexistentChildFile("Hwaddoru recording",".wav");
    for(int n=2;n<10000&&(suggested.exists()||audio.usesFile(suggested));++n)
        suggested=music.getChildFile("Hwaddoru recording ("+String(n)+").wav");
    chooser=std::make_unique<FileChooser>(ko("녹음 WAV 저장 위치"),suggested,"*.wav");
    chooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,
        [safe=Component::SafePointer<Studio>(this)](const FileChooser& fc){
            if(!safe||fc.getResult()==File()||safe->busy()||safe->audio.isRecording()||safe->audio.midiRecording())return;
            auto file=fc.getResult().withFileExtension("wav");
            if(file.exists()){safe->showError(ko("이미 있는 파일입니다. 녹음할 새 파일 이름을 지정하세요."));return;}
            safe->finishAutomation();safe->settleTempo28();safe->audio.setPlaying(false);safe->setPatternMode(false);
            safe->audio.stopAudition();
            auto result=safe->audio.beginRecording(file,safe->recordingOptions);
            if(result.failed()){safe->showError(result.getErrorMessage());return;}
            safe->recordingFile=file;safe->syncPatternMode();
            safe->showStatus(ko("녹음 중 · 정지 버튼으로 마무리"));
        });
}
void Studio::finishRecording(){
    if(!audio.isRecording())return;
    const auto plan=audio.recordingPlan();
    const bool counting=audio.remainingCount()>0;
    const double duration=audio.finishRecording();
    syncPatternMode();
    const auto files=captureFiles(recordingFile,plan.inputMask);
    if(duration<=0){
        removeEmpty(files);
        if(counting&&!audio.recordingOverrun())showStatus(ko("Count-in 중 녹음 취소됨"));
        else showError(ko("입력을 확인하세요. 녹음된 소리가 없습니다."));
        return;
    }
    int64 frames=audio.recordedFrames();
    bool partial=audio.recordingOverrun();
    for(auto& f:files){
        const auto result=audio.importAsset(f);
        auto data=audio.asset(f.getFullPathName());
        if(result.failed()||!data){
            showError(ko("녹음 파일을 열 수 없습니다. 원본 위치를 확인하세요.\n")+f.getFullPathName());return;
        }
        partial|=data->frames()!=frames;
        // Every channel placed in the project has the same valid prefix,
        // even if the disk ran out of space between two writes.
        frames=jmin<int64>(frames,data->frames());
    }
    // A stopped loop recording needs tracks only for the takes it reached.
    int reached=1;
    while(reached<plan.takes&&plan.advance+reached*plan.period<frames)++reached;
    if(frames<jmax<int64>(0,plan.advance)+(int64)std::ceil(plan.rate*.001)||project.tracks.size()+reached*files.size()>limits21::tracks){
        showError(ko("녹음 파일은 저장했지만 트랙에 넣을 수 없습니다.\n")+recordingFile.getFullPathName());return;
    }
    const int first=(int)project.tracks.size();
    checkpoint();
    const int selected=appendCapture(project,recordingFile,plan,frames);
    if(selected<0){showError(ko("녹음한 구간이 너무 짧습니다.\n")+recordingFile.getFullPathName());return;}
    arrangement.clearSelection();select(selected,-1);selectedAudio=0;changed(true);
    if(plan.repeated())audio.seek(plan.start);
    if(!audio.recordingHeard())
        showError(ko("녹음된 소리가 없습니다. 입력 장치와 마이크 권한을 확인하세요.\n")+recordingFile.getFullPathName());
    if(partial)
        showError(ko("입력 장치 또는 디스크 문제로 녹음을 중단했습니다. 저장된 구간을 확인하세요.\n")+recordingFile.getFullPathName());
    else if(!audio.recordingHeard())return;
    else if(plan.inputMask)showStatus(ko("분리 녹음 완료 · 입력 ")+String((int)files.size())+ko("개 · 트랙 ")+String((int)project.tracks.size()-first)+ko("개"));
    else if(plan.repeated())showStatus(ko("테이크 ")+String((int)project.tracks.size()-first)+ko("개 저장 · 선택한 테이크의 Comp 탭에서 편집"));
    else showStatus(audio.recordingComplete()?ko("녹음 길이 한도에 도달해 녹음을 종료했습니다."):ko("녹음 저장됨"));
}

namespace {
using namespace studio_ui;
class RecordingPanel final:public Component,private Timer {
    Studio& studio;
    ComboBox source,count,takes;
    TextButton split{ko("분리 녹음")};
    std::array<TextButton,maxInputs22> armed;
    int lastCount=-1;
    void refreshInputs(int amount){
        lastCount=amount;
        auto* d=studio.audio.devices.getCurrentAudioDevice();
        StringArray names;
        if(d){
            auto mask=d->getActiveInputChannels();
            auto catalog=d->getInputChannelNames();
            for(int i=0;i<catalog.size()&&names.size()<maxInputs22;++i)
                if(mask[i])names.add(catalog[i]);
        }
        for(int i=0;i<maxInputs22;++i){
            auto title=inputName(i+1);
            if(i<names.size())title+="   "+names[i];
            else title+=ko("   ·   오디오 설정에서 입력 켜기");
            armed[(size_t)i].setTooltip(title);
        }
    }
    Slider level,offset;
    ToggleButton automatic{ko("자동 보정")};
    TextButton monitor{ko("입력 듣기")},device{ko("오디오 설정")},record{ko("녹음 시작")};
    String message;
    bool asking=false;
    void update(){
        auto& engine=studio.audio;
        const bool active=engine.isRecording();
        const bool locked=studio.busy()||active||engine.midiRecording();
        for(auto* c:std::initializer_list<Component*>{&source,&count,&takes,&offset,&automatic,&device})c->setEnabled(!locked);
        const auto& prefs=studio.recordingOptions;
        const int amount=activeInputCount(engine);
        if(amount!=lastCount)refreshInputs(amount);
        split.setEnabled(!locked);split.setToggleState(prefs.splitInputs,dontSendNotification);
        for(int i=0;i<maxInputs22;++i){
            auto& b=armed[(size_t)i];
            b.setVisible(prefs.splitInputs);
            const bool on=(prefs.armed&(1u<<i))!=0;
            b.setToggleState(on,dontSendNotification);
            b.setEnabled(!locked&&(i<jmax(amount,2)||on));
        }
        monitor.setEnabled(!asking&&!studio.busy()&&!engine.midiRecording());
        monitor.setToggleState(engine.monitoring(),dontSendNotification);
        monitor.setButtonText(engine.monitoring()?ko("듣기 끄기"):ko("입력 듣기"));
        record.setButtonText(active?ko("녹음 마치기"):ko("녹음 시작"));
        const bool invalid=prefs.splitInputs&&(!validMask(prefs.armed)||(amount>0&&(prefs.armed>>amount)!=0));
        record.setEnabled(!studio.busy()&&!engine.midiRecording()&&!asking&&(active||!invalid));

        repaint();
    }
    void timerCallback()override{update();}
    void enable(bool requested){
        auto result=studio.audio.enableMonitor(requested,studio.recordingOptions.source);
        message=result.failed()?result.getErrorMessage():String();
        update();
    }
    void monitorClicked(){
        if(studio.audio.monitoring()){enable(false);return;}
        if(asking)return;
        asking=true;update();
        if(microphoneAllowed()){
            asking=false;enable(true);return;
        }
        requestMicrophone([safe=SafePointer<RecordingPanel>(this)](bool granted){
            if(!safe)return;
            safe->asking=false;
            if(granted&&safe->isShowing())safe->enable(true);
            else {safe->message=ko("입력을 들으려면 마이크 접근을 허용하세요.");safe->update();}
        });
    }
public:
    explicit RecordingPanel(Studio& s):studio(s){
        auto& options=s.recordingOptions;
        for(auto* c:std::initializer_list<Component*>{&source,&count,&takes,&level,&offset,&automatic,&monitor,&device,&record})addAndMakeVisible(c);
        for(auto* c:{&source,&count,&takes}){c->setScrollWheelEnabled(false);editor21::style(*c);}
        for(auto* v:{&level,&offset})editor21::style(*v);
        for(auto* b:{&split,&monitor,&device})editor21::style(*b,"field");
        split.setComponentID("recordingSplit");split.setWantsKeyboardFocus(false);addAndMakeVisible(split);
        split.setTooltip(ko("선택한 입력마다 독립된 Mono WAV와 트랙을 만듭니다.\n모니터 채널은 왼쪽에서 따로 선택하세요."));
        split.onClick=[this]{
            auto& prefs=studio.recordingOptions;
            prefs.splitInputs=!prefs.splitInputs;
            if(prefs.splitInputs&&activeInputCount(studio.audio)==1)prefs.armed=1;
            message.clear();update();
        };
        for(int i=0;i<maxInputs22;++i){
            auto& b=armed[(size_t)i];b.setComponentID("armInput"+String(i+1));
            b.setButtonText(String(i+1));b.setWantsKeyboardFocus(false);editor21::style(b,"field");
            b.onClick=[this,i]{
                studio.recordingOptions.armed^=1u<<i;message.clear();update();
            };
            addChildComponent(b);
        }
        source.setComponentID("recordingSource");
        source.addItem(ko("자동 · Stereo"),1);
        for(int i=1;i<=maxInputs22;++i)source.addItem("Mono "+String(i),1+i);
        source.setSelectedId(1+options.source,dontSendNotification);
        source.onChange=[this]{
            message.clear();studio.recordingOptions.source=source.getSelectedId()-1;
            if(studio.audio.monitoring()){
                enable(true);
                if(message.isNotEmpty())studio.audio.enableMonitor(false,0);
            }
        };
        count.setComponentID("recordingCount");count.addItemList({ko("없음"),ko("1마디"),ko("2마디")},1);
        count.setSelectedId(1+options.countBars,dontSendNotification);
        count.onChange=[this]{studio.recordingOptions.countBars=count.getSelectedId()-1;};
        takes.setComponentID("recordingTakes");takes.addItem(ko("재생 위치부터 1회"),1);
        for(int n:{2,4,8,16,32})takes.addItem(ko("루프 테이크  × ")+String(n),n);
        takes.setSelectedId(options.takes,dontSendNotification);
        takes.onChange=[this]{message.clear();studio.recordingOptions.takes=takes.getSelectedId();};
        automatic.setToggleState(options.compensate,dontSendNotification);
        automatic.onClick=[this]{studio.recordingOptions.compensate=automatic.getToggleState();};
        automatic.setTooltip(ko("장치의 입력·출력 지연과 플러그인 보상량을 합쳐 녹음 위치 정렬"));
        for(auto* slider:{&level,&offset}){
            slider->setSliderStyle(Slider::LinearHorizontal);
            slider->setTextBoxStyle(Slider::TextBoxRight,false,88,24);
            slider->setScrollWheelEnabled(false);
        }
        level.setComponentID("recordingMonitorLevel");level.setRange(-60,-6,.5);
        level.setTextValueSuffix(" dB");level.setDoubleClickReturnValue(true,-24);
        level.setValue(studio.audio.monitorLevel(),dontSendNotification);
        level.onValueChange=[this]{studio.audio.setMonitorLevel((float)level.getValue());};
        offset.setComponentID("recordingOffset");offset.setRange(-250,250,.1);
        offset.setTextValueSuffix(" ms");offset.setDoubleClickReturnValue(true,0);
        offset.setValue(options.offsetMs,dontSendNotification);
        offset.onValueChange=[this]{studio.recordingOptions.offsetMs=std::round(offset.getValue()*10.)/10.;};
        offset.setTooltip(ko("양수는 앞으로, 음수는 뒤로 이동\n더블클릭으로 0 ms"));
        record.onClick=[this]{studio.toggleRecord();update();};
        monitor.onClick=[this]{monitorClicked();};
        device.onClick=[this]{
            MessageManager::callAsync([safe=SafePointer<RecordingPanel>(this)]{if(safe&&!safe->studio.busy())safe->studio.audioSettings();});
        };
        record.setColour(TextButton::buttonColourId,accent);record.setColour(TextButton::textColourOffId,bg);
        setSize(680,452);update();startTimerHz(15);
    }
    ~RecordingPanel()override{stopTimer();studio.audio.enableMonitor(false,0);}
    void resized()override{
        const int w=getWidth(),h=getHeight();
        device.setBounds(w-135,13,116,30);
        source.setBounds(21,79,166,30);split.setBounds(196,79,89,30);monitor.setBounds(297,79,99,30);
        level.setBounds(404,79,w-424,30);
        for(int i=0;i<maxInputs22;++i){
            const int left=21+(w-40)*i/maxInputs22,right=21+(w-40)*(i+1)/maxInputs22;
            armed[(size_t)i].setBounds(left,116,right-left-3,26);
        }
        count.setBounds(21,217,110,31);takes.setBounds(144,217,193,31);
        automatic.setBounds(17,282,131,31);offset.setBounds(159,282,w-180,31);
        record.setBounds(w-155,h-54,136,35);
    }
    void paint(Graphics& g)override{
        g.fillAll(bg);
        auto label=[&](String title,int x,int y,int width,Colour colour=ink,int size=14,bool bold=false){
            g.setColour(colour);g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));
            g.drawText(title,x,y,width,24,Justification::centredLeft,true);
        };
        const int w=getWidth(),h=getHeight();
        auto& engine=studio.audio;const auto& opts=studio.recordingOptions;
        label(ko("오디오 녹음"),20,15,154,accent,18,true);
        auto* d=engine.devices.getCurrentAudioDevice();
        const int channels=d?d->getActiveInputChannels().countNumberOfSetBits():0;
        const auto rate=d&&d->getCurrentSampleRate()>0?d->getCurrentSampleRate():48000.;
        String format=d?String(rate/1000.,1)+ko(" kHz   ·   WAV 24-bit   ·   ")+String(channels)+ko(" 입력"):ko("장치 연결 안 됨");
        label(format,166,15,w-309,keyWhite);
        label(ko(opts.splitInputs?"모니터 채널":"입력 채널"),21,52,164,muted);
        if(opts.splitInputs)label(ko("선택 ")+String((int)std::popcount(opts.armed))+ko("개"),196,52,95,accent);
        label(ko("모니터 볼륨"),404,52,201,muted);
        if(opts.splitInputs){
            for(int i=0;i<maxInputs22;++i){
                auto bounds=armed[(size_t)i].getBounds();
                auto gain=Decibels::gainToDecibels(engine.recordingPeak(i),-90.f);
                auto x=bounds.getX(),width=bounds.getWidth();
                g.setColour(line);g.fillRect(x,144,width,3);
                g.setColour(gain>-.5f?warning:accent);g.fillRect(x,144,roundToInt(width*jlimit(0.f,1.f,1+gain/60.f)),3);
            }
        }else{
            const int meters=opts.source||channels==1?1:2;
            for(int i=0;i<meters;++i){
                int x=22+i*(w-25)/meters,y=125,span=(w-25)/meters-106;
                const int ordinal=opts.source?opts.source:i+1;
                const float db=Decibels::gainToDecibels(engine.recordingPeak(ordinal-1),-90.f);
                auto c=db>-.5f?warning:accent;
                label(String(ordinal),x,y-9,23,keyWhite);
                g.setColour(line);g.fillRect(x+25,y,span,6);
                g.setColour(c);g.fillRect(x+25,y,roundToInt(span*jlimit(0.f,1.f,1+db/60.f)),6);
                label(db<=-90?String("-- dB"):String(db,1)+" dB",x+span+32,y-9,64,c,13);
            }
        }
        label(ko(opts.splitInputs?"입력별 Mono WAV를 만듭니다. 모니터링은 헤드폰을 사용하세요.":
             "입력을 들을 때는 먼저 헤드폰을 연결하세요. 모니터 볼륨은 녹음에 반영되지 않습니다."),21,149,w-42,warning,13);
        g.setColour(line);g.drawHorizontalLine(176,20.f,(float)w-20);
        label("Count-in",21,188,113,muted);label(ko("녹음 방식"),144,188,185,muted);
        label(ko("시작 위치"),353,188,w-373,muted);
        const bool cycle=opts.takes>1;
        const auto& p=studio.project;
        const double seconds=p.secondsAt(p.loopEnd)-p.secondsAt(p.loopStart);
        const double start=cycle?p.loopStart:engine.isRecording()?engine.recordingPlan().start:engine.position();
        String where=String(p.barNumber(start))+ko("마디");
        if(cycle)where+=ko("   ·   ")+String(seconds,2)+ko("초씩");
        label(where,353,220,w-373);
        const auto reported=1000.*latency(engine)/rate;
        label(ko("지연 보정"),21,256,132,muted);label(ko("수동 조절    + 앞으로    − 뒤로"),162,256,w-180,muted);
        String delay=ko("장치 · PDC  ")+String(reported,1)+" ms     "+ko("적용  ")+String((opts.compensate?reported:0.)+opts.offsetMs,1)+" ms";
        label(delay,21,321,w-42,keyWhite);
        g.setColour(line);g.drawHorizontalLine(h-69,20.f,(float)w-20);
        String state=message;
        if(engine.isRecording()){
            state=engine.remainingCount()?String("Count-in   ")+String(engine.remainingCount()):
                "REC     "+String(engine.recordedFrames()/engine.recordingPlan().rate,1)+ko("초");
            if(cycle)state+="    Take "+String(engine.currentTake())+" / "+String(opts.takes);
        }else if(state.isEmpty()&&opts.splitInputs&&!opts.armed)state=ko("녹음할 입력 번호를 누르세요.");
        else if(state.isEmpty()&&opts.splitInputs&&channels>0&&(opts.armed>>jmin(maxInputs22,channels))!=0)state=ko("오디오 설정에서 선택한 입력을 켜세요.");
        else if(!d&&state.isEmpty())state=ko("오디오 설정에서 사용할 장치를 선택하세요.");
        else if(state.isEmpty()&&opts.splitInputs)state=String((int)std::popcount(opts.armed))+ko("개 입력   ×   ")+String(opts.takes)+ko("회   ·   ")+String((int)std::popcount(opts.armed)*opts.takes)+ko("트랙 필요");
        else if(state.isEmpty()&&cycle)state=ko("루프를 반복하고 끝난 테이크마다 트랙을 만듭니다.");
        label(state,20,h-48,w-190,engine.isRecording()?accent:ink,14);
    }
};
}
Component* makeRecordingPanel(Studio& studio){return new RecordingPanel(studio);}

bool verifyMultiCapture22(const File& dir){
    // Exercise real 24-bit mono writers through the existing device callback,
    // including a null slot, without attaching hardware or opening a mic.
    const auto base=dir.getChildFile(Uuid().toString()+".wav");
    Project p;p.bpm=120;p.loopStart=0;p.loopEnd=.25;p.rebuildTimeline();
    RecordingOptions options;options.splitInputs=true;options.armed=0xffff;options.takes=2;
    options.compensate=false;
    RecordingPlan plan;
    if(makePlan(p,options,0,48000,16,0,pcmBudget,plan).failed()||plan.period!=6000||plan.maxFrames!=12000)return false;
    const auto files=captureFiles(base,plan.inputMask);
    if(files.size()!=16||files[0]!=base||!files.back().getFileName().contains("In 16"))return false;
    const ScopeGuard cleanup{[&]{for(const auto& f:files)f.deleteFile();}};
    auto engine=std::make_unique<AudioEngine>();
    engine->prepare(48000,512);engine->recordRate=48000;engine->recordChannels=16;
    engine->recordPlan=plan;engine->recordPlan.expectedInputs=16;
    if(engine->setProject(p).isNotEmpty()||
       createCapture(files,16,48000,engine->recordThread,engine->recordOverrun,engine->recordWriter).failed())return false;
    engine->seek(plan.start);engine->preRollLeft=7;engine->recordPlan.preRoll=7;
    engine->recordActive=true;engine->setPlaying(true);
    AudioBuffer<float> data(16,512),out(2,512);data.clear();
    std::array<const float*,17> inputs{};
    for(int ch=0;ch<16;++ch){
        data.setSample(ch,7,.015625f*(ch+1));data.setSample(ch,60,-.015625f*(ch+1));
        inputs[ch+(ch>=4)]=data.getReadPointer(ch);
    }
    auto feed=[&]{engine->audioDeviceIOCallbackWithContext(inputs.data(),17,out.getArrayOfWritePointers(),2,512,{});};
    feed();
    if(engine->recordingPeak(15)!=.25f||engine->recordedFrames()!=505)return false;
    data.clear();
    for(int i=0;i<23;++i)feed();
    if(engine->recordedFrames()!=12000||!engine->recordingComplete()||engine->recordingOverrun()||
       engine->finishRecording()!=.25)return false;
    WavAudioFormat format;
    for(int ch=0;ch<16;++ch){
        std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(files[ch].createInputStream().release(),true));
        if(!reader||reader->lengthInSamples!=12000||reader->numChannels!=1||reader->bitsPerSample!=24||
           !reader->read(&out,0,128,0,true,false)||std::abs(out.getSample(0,0)-.015625f*(ch+1))>1.e-5f||
           std::abs(out.getSample(0,53)+.015625f*(ch+1))>1.e-5f)return false;
    }
    if(createCapture(files,16,48000,engine->recordThread,engine->recordOverrun,engine->recordWriter).wasOk())return false;
    if(appendCapture(p,base,plan,plan.maxFrames)!=1||p.tracks.size()!=32)return false;
    for(int i=0;i<32;++i){
        const auto& t=p.tracks[(size_t)i];
        if(t.audioClips.front().file!=files[(size_t)i/2].getFullPathName()||
           t.audioClips.front().sourceOffset!=(i%2)*.125||t.mute!=(i%2==0))return false;
        if((i%2)&&p.tracks[(size_t)i-1].folder!=t.folder)return false;
        if(i>=2&&p.tracks[(size_t)i-2].folder==t.folder)return false;
    }
    Project copy;
    if(decode(encode(p),copy).failed()||copy.tracks.size()!=32||copy.tracks.back().folder!=p.tracks.back().folder)return false;
    options.armed=0x8004;
    RecordingPlan other;
    if(makePlan(p,options,0,48000,2,0,pcmBudget,other).failed()||
       appendCapture(p,base,other,9600)!=32||p.tracks.size()!=36||
       !p.tracks[32].name.contains("In 03")||!p.tracks[35].name.contains("In 16")||
       p.tracks[34].mute||!p.tracks[35].mute)return false;
    // Simulate an hour plus of PCM accounting. No full-length file allocation.
    options.takes=1;options.armed=0xffff;
    if(makePlan(p,options,0,48000,16,0,pcmBudget*16,other).failed()||
       other.maxFrames<=48000LL*3600||other.maxFrames*4>pcmBudget)return false;
    if(makePlan(p,options,0,48000,16,0,pcmBudget,other).failed()||
       other.maxFrames*16*4!=pcmBudget)return false;
    options.takes=16;
    if(makePlan(p,options,0,48000,16,0,pcmBudget,other).failed())return false;
    options.takes=32;
    if(makePlan(p,options,0,48000,16,0,pcmBudget,other).wasOk())return false;
    options.armed=0;
    if(makePlan(p,options,0,48000,1,0,pcmBudget,other).wasOk())return false;
    // A device losing one active channel stops the whole capture on the same frame.
    engine->recordPlan.expectedInputs=16;engine->recordComplete=false;engine->recordActive=true;
    engine->recordedSamples=0;inputs[12]=nullptr;
    feed();
    return engine->recordingOverrun()&&engine->recordingComplete()&&!engine->recordedFrames();
}

bool verifyRecordingFaults28(const File& dir){
    Project p;p.bpm=120;p.loopStart=0;p.loopEnd=.25;p.rebuildTimeline();
    const auto name=Uuid().toString();
    const std::vector<File> files{dir.getChildFile(name+".wav"),dir.getChildFile(name+"-missing").getChildFile("b.wav")};
    const ScopeGuard cleanup{[&]{files[0].deleteFile();}};
    auto engine=std::make_unique<AudioEngine>();
    engine->prepare(48000,512);engine->recordRate=48000;engine->recordChannels=1;
    if(engine->setProject(p).isNotEmpty())return false;
    // A start that fails half way leaves nothing behind.
    if(createCapture(files,2,48000,engine->recordThread,engine->recordOverrun,engine->recordWriter).wasOk()||files[0].exists())return false;
    AudioBuffer<float> in(1,512),out(2,512);in.clear();
    auto feed=[&]{engine->audioDeviceIOCallbackWithContext(in.getArrayOfReadPointers(),1,out.getArrayOfWritePointers(),2,512,{});};
    auto begin=[&](int takes,int64 preRoll,int pdc){
        files[0].deleteFile();
        RecordingOptions options;options.takes=takes;options.compensate=false;
        RecordingPlan plan;
        if(makePlan(p,options,0,48000,1,0,pcmBudget,plan).failed())return false;
        plan.preRoll=preRoll;plan.pdc=pdc;plan.framesPerBeat=400;
        engine->recordPlan=plan;engine->recordOverrun=engine->recordComplete=engine->recordHeard=false;
        if(createCapture({files[0]},1,48000,engine->recordThread,engine->recordOverrun,engine->recordWriter).failed())return false;
        engine->seek(plan.start);engine->preRollLeft=preRoll;engine->recordedSamples=0;engine->missedCapture=0;
        engine->watchedFrames=std::numeric_limits<int64>::min();
        engine->setPlaying(true);engine->recordActive=true;return true;
    };
    // The count-in is as late as the music that follows it.
    if(!begin(1,512,100))return false;
    feed();
    if(out.getMagnitude(0,0,101)!=0||out.getMagnitude(0,101,20)<.001f||engine->recordedFrames()!=0||engine->remainingCount()!=0)return false;
    engine->finishRecording();removeEmpty({files[0]});
    if(files[0].exists())return false;
    // Every click sounds once, also with a delay longer than a beat.
    if(!begin(1,1200,1000))return false;
    std::vector<float> heard;
    for(int block=0;block<6;++block){feed();heard.insert(heard.end(),out.getReadPointer(0),out.getReadPointer(0)+512);}
    for(int i=0;i<(int)heard.size();++i)if((i<=1000||i>=2200)&&std::abs(heard[(size_t)i])>1.e-6f)return false;
    for(int at:{1000,1400,1800})if(std::abs(heard[(size_t)at+9])<.1f)return false;
    if(engine->recordedFrames()!=6*512-1200)return false;
    engine->finishRecording();
    // Blocks missed by the engine do not shift the music against the recording,
    // also when the loop ends inside one. A quarter beat is 6000 frames.
    for(int takes:{1,2}){
        if(!begin(takes,0,0))return false;
        for(int block=1;block<=20;++block){
            if(block==4||block==12||block==13){
                WaitableEvent held,done;
                std::thread other([&]{const ScopedLock lock(engine->guard);held.signal();done.wait();});
                held.wait();feed();done.signal();other.join();
                continue;
            }
            feed();
            const auto frames=engine->recordedFrames();
            if(frames!=block*512)return false;
            const auto at=takes>1&&frames>6000?frames%6000:frames;
            if(std::abs(engine->position()*24000.-(double)at)>.01)return false;
        }
        if(engine->recordingHeard())return false;
        in.setSample(0,5,.01f);feed();in.clear();
        if(!engine->recordingHeard())return false;
        // The device stops answering.
        engine->watchRecording(1000);engine->watchRecording(3900);
        if(engine->recordingComplete())return false;
        feed();engine->watchRecording(4100);engine->watchRecording(7000);
        if(engine->recordingComplete())return false;
        engine->watchRecording(7200);
        if(!engine->recordingComplete()||!engine->recordingOverrun()||engine->finishRecording()<=0)return false;
        removeEmpty({files[0]});
        if(!files[0].existsAsFile())return false;
    }
    // A name the project still uses counts as taken after the file is gone.
    if(engine->usesFile(files[0]))return false;
    auto& clip=p.tracks.emplace_back().audioClips.emplace_back();
    p.tracks.back().instrument="audio";clip.file=files[0].getFullPathName();clip.duration=.1;
    files[0].deleteFile();engine->setProject(p);
    if(!engine->usesFile(files[0])||engine->usesFile(files[1]))return false;
    // Late in a song the loop length still equals that of the transport.
    Project late;late.bpm=90;late.loopStart=2048;late.loopEnd=2056;late.rebuildTimeline();
    RecordingOptions options;options.takes=2;RecordingPlan plan;
    return makePlan(late,options,0,96000,1,0,pcmBudget,plan).wasOk()&&plan.period==512000;
}

bool verifyRecording12(){
    {
        // Verify free space, PCM, timeline and track boundaries without
        // capturing from a device or creating large files.
        Project target;target.bpm=120;
        RecordingPlan plan;
        RecordingOptions opts;
        for(int channels:{1,2}){
            if(makePlan(target,opts,0,48000,channels,0,pcmBudget*2,plan).failed()||
               plan.maxFrames*channels*4!=2LL*1024*1024*1024)return false;
            if(makePlan(target,opts,0,48000,channels,0,pcmBudget-1,plan).failed()||
               plan.maxFrames*channels*4!=pcmBudget-channels*4)return false;
        }
        if(makePlan(target,opts,65532.,48000,2,17,pcmBudget,plan).failed()||plan.maxFrames!=96017)return false;
        if(appendTakes(target,File(),plan,plan.maxFrames)!=0||target.endBeat()!=65536.)return false;
        opts.offsetMs=-1;
        if(makePlan(target,opts,65532.,48000,2,0,pcmBudget,plan).wasOk())return false;
        opts.offsetMs=0;
        if(makePlan(target,opts,0,48000,2,0,pcmBudget,plan).failed()||
           appendTakes(target,File(),plan,47)!=-1||appendTakes(target,File(),plan,48)!=1)return false;
        opts.takes=32;
        target.tracks.resize(limits21::tracks-32);
        if(makePlan(target,opts,0,48000,2,0,pcmBudget,plan).failed())return false;
        if(appendTakes(target,File(),plan,plan.maxFrames)!=limits21::tracks-1||
           target.tracks.size()!=limits21::tracks||makePlan(target,opts,0,48000,2,0,pcmBudget,plan).wasOk())return false;
    }
    Project p;
    p.bpm=120;p.beatsPerBar=3;p.denominator=8;p.loopStart=1;p.loopEnd=2;
    p.tempos.push_back({1.5,60,0});p.rebuildTimeline();
    RecordingOptions settings;settings.countBars=1;settings.takes=2;settings.offsetMs=5;
    RecordingPlan test;
    if(makePlan(p,settings,0,48000,1,480,pcmBudget,test).failed()||
       test.period!=36000||test.preRoll!=36000||test.advance!=720||test.maxFrames!=72720)return false;
    const auto file=File::getSpecialLocation(File::tempDirectory).getChildFile("Hwaddoru-take-"+Uuid().toString()+".wav");
    TemporaryFile dummy(file);
    auto engine=std::make_unique<AudioEngine>();
    engine->prepare(48000,256);
    if(engine->setProject(p).isNotEmpty())return false;
    {
        // Note releases consume no extra note budget. A CC overrun stops
        // capture at the first unrepresentable event and closes held keys.
        AudioBuffer<float> block(2,256);block.clear();
        engine->seek(0);engine->setPlaying(true);engine->startMidiTake(1,1);
        engine->liveEvents.clear();engine->liveOffset=0;
        engine->liveEvents.addEvent(MidiMessage::noteOn(1,60,.01f),10);
        engine->liveEvents.addEvent(MidiMessage::controllerEvent(1,74,1),20);
        engine->liveEvents.addEvent(MidiMessage::controllerEvent(1,74,2),30);
        engine->renderSegment(block,0,256);
        auto take=engine->finishMidiTake();
        if(!engine->midiTakeComplete()||take.controls.size()!=1||take.controls.front().value!=1||
           take.notes.size()!=1||take.notes.front().length<.01)return false;
        engine->seek(0);engine->startMidiTake(1,0);engine->liveEvents.clear();
        engine->liveEvents.addEvent(MidiMessage::noteOn(1,60,.01f),10);
        engine->liveEvents.addEvent(MidiMessage::noteOff(1,60),20);
        engine->renderSegment(block,0,256);
        auto done=engine->finishMidiTake();engine->setPlaying(false);
        if(engine->midiTakeComplete()||done.notes.size()!=1||!done.controls.empty())return false;
    }
    engine->recordPlan=test;engine->preRollLeft=3;engine->recordRate=48000;engine->recordChannels=1;
    engine->recordPlan.source=2;
    WavAudioFormat wav;
    std::unique_ptr<OutputStream> stream=dummy.getFile().createOutputStream();
    if(!stream)return false;
    auto writer=wav.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));
    if(!writer||!engine->recordThread.startThread())return false;
    engine->recordWriter=std::make_unique<AudioFormatWriter::ThreadedWriter>(writer.release(),engine->recordThread,131072);
    engine->seek(test.start);engine->recordActive=true;engine->setPlaying(true);
    engine->setMonitorLevel(10);
    if(engine->monitorLevel()!=-6||engine->monitoring())return false;
    engine->monitorOn=true;engine->monitorSource=1;
    AudioBuffer<float> input(2,512),out(2,512);input.clear();
    input.setSample(0,511,.2f);input.setSample(1,3,.125f);
    auto feed=[&]{engine->audioDeviceIOCallbackWithContext(input.getArrayOfReadPointers(),2,out.getArrayOfWritePointers(),2,512,{});};
    feed();
    if(engine->recordedFrames()!=509||engine->remainingCount()!=0||engine->currentTake()!=1||
        std::abs(out.getSample(1,511)-.2f*Decibels::decibelsToGain(-6.f))>.0001f)return false;
    engine->monitorOn=false;input.clear();
    for(int i=0;i<150;++i)feed();
    if(engine->recordedFrames()!=test.maxFrames||!engine->recordingComplete()||engine->currentTake()!=2||
       engine->recordingOverrun()||engine->isPlaying()||out.getMagnitude(0,512)>1.e-6f)return false;
    double length=engine->finishRecording();
    std::unique_ptr<AudioFormatReader> reader(wav.createReaderFor(dummy.getFile().createInputStream().release(),true));
    if(!reader||reader->lengthInSamples!=test.maxFrames||std::abs(length-test.maxFrames/48000.)>1.e-8||
       !reader->read(&out,0,512,0,true,true)||std::abs(out.getSample(0,0)-.125f)>1.e-5f)return false;
    auto partial=p;
    if(appendTakes(p,file,test,test.maxFrames)!=1||p.tracks.size()!=2||!p.tracks[0].mute||p.tracks[1].mute||
       p.tracks.front().folder!=p.tracks.back().folder||p.tracks.front().folder.isEmpty())return false;
    const auto& clip=p.tracks[1].audioClips.front();
    if(clip.start!=1||std::abs(clip.sourceOffset-.765)>1.e-8||std::abs(clip.duration-.75)>1.e-8)return false;
    if(appendTakes(partial,file,test,test.maxFrames-3000)!=0||partial.tracks.size()!=2)return false;
    settings.compensate=false;settings.offsetMs=-5;settings.takes=1;
    if(makePlan(p,settings,0,48000,1,480,pcmBudget,test).failed()||test.advance!=-240)return false;
    if(appendTakes(partial,file,test,4800)!=2||std::abs(partial.tracks.back().audioClips[0].start-.01)>1.e-7)return false;
    settings.takes=32;
    if(makePlan(p,settings,0,48000,2,480,500000,test).wasOk())return false;
    p.tracks.resize(limits21::tracks);
    return makePlan(p,settings,0,48000,1,480,pcmBudget,test).failed();
}
#include "LoopTakeTests11.inc"
}
