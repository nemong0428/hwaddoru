#pragma once
#include <cstdint>
namespace hw::fami {
constexpr uint32_t magic=0x46414d49, maxFrames=8192, maxMidi=512, maxParams=64, maxPayload=16*1024*1024;
enum Op:uint32_t {init=1,render,getState,setState,parameters,setParameters};
struct Header {uint32_t tag=magic,op=0,size=0;int32_t status=0;};
struct Init {double rate=48000;uint32_t block=512,reserved=0;};
struct Parameter {uint32_t id;float value;};
struct Midi {uint32_t offset;uint8_t status,a,b,pad=0;};
struct Render {
    double tempo=120,beat=0,sample=0,loopStart=0,loopEnd=0;uint32_t cycling=0;uint32_t frames=0,midiCount=0,paramCount=0,playing=0;
    Parameter params[maxParams]{};Midi midi[maxMidi]{};
};
}
