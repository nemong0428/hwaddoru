// Private FAMISYNTH-II AU helper. Runs the unmodified vendor binary under Rosetta.
#import <Cocoa/Cocoa.h>
#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>
#include <algorithm>
#include <cstring>
#include "FamiProtocol.h"
using namespace hw::fami;
namespace {
bool readAll(int fd,void*p,size_t n){auto*b=(char*)p;while(n){auto k=read(fd,b,n);if(k<=0){if(k<0&&errno==EINTR)continue;return false;}b+=k;n-=k;}return true;}
bool writeAll(int fd,const void*p,size_t n){auto*b=(const char*)p;while(n){auto k=write(fd,b,n);if(k<=0){if(k<0&&errno==EINTR)continue;return false;}b+=k;n-=k;}return true;}
struct Context{double tempo=120,beat=0,sample=0,expectedSample=0,start=0,end=0;Boolean playing=false,cycling=false,changed=false;};
OSStatus tempo(void*p,Float64*beat,Float64*bpm){auto&c=*(Context*)p;if(beat)*beat=c.beat;if(bpm)*bpm=c.tempo;return noErr;}
OSStatus transport(void*p,Boolean*playing,Boolean*changed,Float64*sample,Boolean*cycling,Float64*start,Float64*end){if(playing)*playing=((Context*)p)->playing;auto& c=*(Context*)p;if(changed)*changed=c.changed;if(sample)*sample=c.sample;if(cycling)*cycling=c.cycling;if(start)*start=c.start;if(end)*end=c.end;return noErr;}
}
int main(int argc,char**argv){@autoreleasepool{
    if(argc!=3)return 2;const int fd=atoi(argv[1]);if(fd<3)return 2;
    int yes=1;setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes));
    // Normal macOS application context is required by the Audio Component registry.
    NSApplicationLoad();[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    CFURLRef url=CFURLCreateFromFileSystemRepresentation(nullptr,(UInt8*)argv[2],strlen(argv[2]),true);
    CFBundleRef bundle=url?CFBundleCreate(nullptr,url):nullptr;if(url)CFRelease(url);
    NSString* startupReason=@"AU bundle could not be loaded";AudioUnit unit=nullptr;OSStatus startup=-1;bool initialized=false;double sampleTime=0;Context context;
    if(bundle&&CFBundleLoadExecutable(bundle)){
        auto factory=(AudioComponentFactoryFunction)CFBundleGetFunctionPointerForName(bundle,CFSTR("SEInstrumentBaseFactory"));
        startupReason=@"AU factory entry point missing";if(factory){AudioComponentDescription d{'aumu','fms3','m-St',kAudioComponentFlag_SandboxSafe,0};
            auto component=AudioComponentRegister(&d,CFSTR("mu-station: FAMISYNTH-II"),65536,factory);
            startupReason=@"Audio Component registry unavailable";if(component)startup=AudioComponentInstanceNew(component,&unit);
        }
    }
    std::vector<uint8_t> request;request.reserve(maxPayload);std::vector<float> audio(maxFrames*2);
    Header h;
    while(readAll(fd,&h,sizeof(h))){@autoreleasepool{
        if(h.tag!=magic||h.size>maxPayload)break;request.resize(h.size);if(!readAll(fd,request.data(),request.size()))break;
        Header response;response.op=h.op;response.status=startup;NSData*data=startup==noErr?nil:[startupReason dataUsingEncoding:NSUTF8StringEncoding];void*raw=nullptr;
        if(startup==noErr){response.status=noErr;switch(h.op){
        case init:{
            if(h.size!=sizeof(Init)){response.status=-50;break;}Init cfg;memcpy(&cfg,request.data(),sizeof(cfg));
            if(cfg.rate<8000||cfg.rate>384000||cfg.block>maxFrames||cfg.block==0){response.status=-50;break;}
            if(initialized)AudioUnitUninitialize(unit);initialized=false;sampleTime=0;
            AudioStreamBasicDescription f{};f.mSampleRate=cfg.rate;f.mFormatID=kAudioFormatLinearPCM;f.mFormatFlags=kAudioFormatFlagIsFloat|kAudioFormatFlagIsPacked|kAudioFormatFlagIsNonInterleaved;f.mBytesPerPacket=f.mBytesPerFrame=4;f.mFramesPerPacket=1;f.mChannelsPerFrame=2;f.mBitsPerChannel=32;
            response.status=AudioUnitSetProperty(unit,kAudioUnitProperty_StreamFormat,kAudioUnitScope_Output,0,&f,sizeof(f));
            if(!response.status)response.status=AudioUnitSetProperty(unit,kAudioUnitProperty_MaximumFramesPerSlice,kAudioUnitScope_Global,0,&cfg.block,sizeof(cfg.block));
            HostCallbackInfo callbacks{};callbacks.hostUserData=&context;callbacks.beatAndTempoProc=tempo;callbacks.transportStateProc=transport;
            AudioUnitSetProperty(unit,kAudioUnitProperty_HostCallbacks,kAudioUnitScope_Global,0,&callbacks,sizeof(callbacks));
            if(!response.status)response.status=AudioUnitInitialize(unit);initialized=response.status==noErr;break;
        }
        case parameters:{
            UInt32 size=0;response.status=AudioUnitGetPropertyInfo(unit,kAudioUnitProperty_ParameterList,kAudioUnitScope_Global,0,&size,nullptr);if(response.status||size>maxParams*4)break;
            std::vector<AudioUnitParameterID>ids(size/4);response.status=AudioUnitGetProperty(unit,kAudioUnitProperty_ParameterList,kAudioUnitScope_Global,0,ids.data(),&size);NSMutableArray*list=[NSMutableArray array];
            for(auto id:ids){AudioUnitParameterInfo info{};UInt32 n=sizeof(info);if(AudioUnitGetProperty(unit,kAudioUnitProperty_ParameterInfo,kAudioUnitScope_Global,id,&info,&n))continue;
                NSString*name=info.flags&kAudioUnitParameterFlag_HasCFNameString?(__bridge NSString*)info.cfNameString:@(info.name);float value=0;AudioUnitGetParameter(unit,id,kAudioUnitScope_Global,0,&value);
                [list addObject:@{@"id":@(id),@"name":name?:@"Parameter",@"min":@(std::min(info.minValue,info.maxValue)),@"max":@(std::max(info.minValue,info.maxValue)),@"value":@(value)}];
                if((info.flags&kAudioUnitParameterFlag_CFNameRelease)&&info.cfNameString)CFRelease(info.cfNameString);
            }data=[NSJSONSerialization dataWithJSONObject:list options:0 error:nil];break;
        }
        case setParameters:{
            if(h.size%sizeof(Parameter)||h.size>maxParams*sizeof(Parameter)){response.status=-50;break;}
            for(size_t i=0;i<h.size/sizeof(Parameter);++i){Parameter p;memcpy(&p,request.data()+i*sizeof(p),sizeof(p));auto e=AudioUnitSetParameter(unit,p.id,kAudioUnitScope_Global,0,p.value,0);if(e)response.status=e;}break;
        }
        case getState:{
            CFPropertyListRef state=nullptr;UInt32 size=sizeof(state);response.status=AudioUnitGetProperty(unit,kAudioUnitProperty_ClassInfo,kAudioUnitScope_Global,0,&state,&size);
            if(!response.status&&state){CFDataRef encoded=CFPropertyListCreateData(nullptr,state,kCFPropertyListBinaryFormat_v1_0,0,nullptr);if(encoded)data=CFBridgingRelease(encoded);else response.status=-50;CFRelease(state);}break;
        }
        case setState:{
            CFDataRef encoded=CFDataCreate(nullptr,request.data(),request.size());CFPropertyListRef state=CFPropertyListCreateWithData(nullptr,encoded,kCFPropertyListImmutable,nullptr,nullptr);CFRelease(encoded);
            if(!state||CFGetTypeID(state)!=CFDictionaryGetTypeID())response.status=-50;
            else response.status=AudioUnitSetProperty(unit,kAudioUnitProperty_ClassInfo,kAudioUnitScope_Global,0,&state,sizeof(state));if(state)CFRelease(state);break;
        }
        case render:{
            if(!initialized||h.size<sizeof(Render)){response.status=-50;break;}Render q;memcpy(&q,request.data(),sizeof(q));
            if(!q.frames||q.frames>maxFrames||q.midiCount>maxMidi+(h.size-sizeof(Render))/sizeof(Midi)||q.paramCount>maxParams){response.status=-50;break;}
            context.changed=(context.playing!=(q.playing!=0)||std::abs(context.expectedSample-q.sample)>1);context.sample=q.sample;context.expectedSample=q.playing?q.sample+q.frames:q.sample;context.cycling=q.cycling;context.start=q.loopStart;context.end=q.loopEnd;context.tempo=q.tempo;context.beat=q.beat;context.playing=q.playing!=0;
            for(uint32_t i=0;i<q.paramCount;++i)AudioUnitSetParameter(unit,q.params[i].id,kAudioUnitScope_Global,0,q.params[i].value,0);
            for(uint32_t i=0;i<q.midiCount;++i){Midi m;if(i<maxMidi)m=q.midi[i];else memcpy(&m,request.data()+sizeof(Render)+(i-maxMidi)*sizeof(Midi),sizeof(Midi));if(m.offset<q.frames)MusicDeviceMIDIEvent(unit,m.status,m.a,m.b,m.offset);}
            struct {UInt32 count;AudioBuffer buffers[2];}buffers{2,{{1,q.frames*4,audio.data()},{1,q.frames*4,audio.data()+q.frames}}};
            AudioTimeStamp ts{};ts.mFlags=kAudioTimeStampSampleTimeValid;ts.mSampleTime=sampleTime;AudioUnitRenderActionFlags flags=0;
            response.status=AudioUnitRender(unit,&flags,&ts,0,q.frames,(AudioBufferList*)&buffers);sampleTime+=q.frames;
            if(!response.status){response.size=q.frames*2*4;raw=audio.data();}break;
        }
        default:response.status=-50;break;
        }}
        if(data){response.size=(uint32_t)data.length;raw=(void*)data.bytes;}
        if(response.size>maxPayload)break;if(!writeAll(fd,&response,sizeof(response))||(response.size&&!writeAll(fd,raw,response.size)))break;
    }}
    if(unit){if(initialized)AudioUnitUninitialize(unit);AudioComponentInstanceDispose(unit);}if(bundle)CFRelease(bundle);close(fd);return 0;
}}
