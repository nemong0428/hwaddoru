#pragma once
#include "AudioTools12.h"
#include <complex>

namespace hw::spectral23 {
using namespace juce;
enum Action { band=1,denoise,trim,repair };
struct Edit {
    Action action=band;
    Range<int> region,noise;
    float low=0,high=24000,db=-12;
    int channel=-1;
    bool valid(int n,double sr,int channels)const{
        if(region.getStart()<0||region.getEnd()>n||region.isEmpty()||
           channels<1||channels>2||channel>=channels||channel < -1||
           !std::isfinite(sr)||sr<1000||sr>768000||!std::isfinite(db)||db< -96||db>18)return false;
        if(action==repair)return region.getStart()>0&&region.getEnd()<n&&region.getLength()<=sr*.05;
        if(action==trim)return db!=0;
        if((action!=band&&action!=denoise)||!std::isfinite(low)||!std::isfinite(high)||
           low<0||low>=high||high>sr*.5+.5||db==0)return false;
        if(action==denoise)return db<0&&noise.getStart()>=0&&noise.getEnd()<=n&&noise.getLength()>=sr*.02;
        return true;
    }
};
struct Crop {
    int offset=0,length=0,prefix=0,total=0;
    bool init(const AudioAsset& a,const AudioClip& c){
        const double rate=a.sampleRate;
        if(!std::isfinite(rate)||rate<1000||rate>768000||!std::isfinite(c.sourceOffset)||
           !std::isfinite(c.duration)||c.sourceOffset<0||c.duration<.001||a.channels()<1||a.channels()>2||
           c.duration+c.sourceOffset>a.duration()+1.e-6)return false;
        int start=jlimit(0,a.frames()-1,roundToInt(c.sourceOffset*rate));
        length=jmin(a.frames()-start,roundToInt(c.duration*rate));
        // Preserve fractional clip boundaries and the interpolation margin for
        // playback and reverse. Only the cropped part, never the whole file.
        offset=jmax(0,start-16);prefix=start-offset;
        total=jmin(a.frames(),start+length+16)-offset;
        return length>0&&int64(total)*a.channels()*sizeof(float)<=128ll*1024*1024;
    }
    bool read(const AudioAsset& a,AudioBuffer<float>& out,const std::atomic<bool>& stop)const{
        if(stop||total<=0||offset<0||total>a.frames()-offset)return false;
        out.setSize(a.channels(),total);
        AudioBuffer<float> buf;
        for(int k=0;k<total;k+=cliptools::scanFrames){
            const auto n=jmin(total-k,cliptools::scanFrames);
            if(stop||!a.readRegion(offset+k,n,buf))return false;
            for(int c=0;c<a.channels();++c)out.copyFrom(c,k,buf,c,0,n);
        }
        return !stop;
    }
    void orient(AudioBuffer<float>& out,bool reverse)const{
        if(reverse)out.reverse(prefix,length);
    }
};
constexpr int power=11, size=1<<power, hop=size/4, bins=size/2+1;
using Frame=std::array<float,size*2>;
using Curve=std::array<float,bins>;
struct Transform {
    dsp::FFT fft{power};
    std::array<float,size> window;
    Frame buf{};
    Transform(){
        for(int i=0;i<size;++i)window[i]=std::sin(MathConstants<float>::pi*(i+.5f)/size);
    }
    void analyse(const float* src,int n,int start){
        buf.fill(0);
        for(int j=jmax(0,-start);j<jmin(size,n-start);++j)buf[j]=src[start+j]*window[j];
        fft.performRealOnlyForwardTransform(buf.data(),true);
    }
    float level(int k)const{return buf[2*k]*buf[2*k]+buf[2*k+1]*buf[2*k+1];}
    bool profile(const float* src,Range<int> ref,Curve& out,const std::atomic<bool>& stop){
        int n=ref.getLength();
        // Use a bounded, uniformly spaced sample of a long noise reference.
        const int count=jlimit(1,256,1+(n-size)/hop);
        for(int j=0;j<count;++j){
            if(stop)return false;
            int at=count==1?(n-size)/2:int(int64(n-size)*j/(count-1));
            analyse(src+ref.getStart(),n,at);
            for(int k=0;k<bins;++k)out[k]+=level(k);
        }
        float weight=0;
        if(n<size){
            for(int k=(size-n)/2;k<(size-n)/2+n;++k)weight+=window[k]*window[k];
        }else weight=size*.5f;
        for(float& v:out)v*=(size*.5f)/(weight*count);
        return true;
    }
    bool apply(float* dst,int n,double sr,const Edit& e,const std::atomic<bool>& stop){
        const int left=e.region.getStart(),length=e.region.getLength(),end=left+length;
        const float linear=Decibels::decibelsToGain(e.db,-96.f);
        const int ramp=jmin(length/4,roundToInt(sr*.002));
        auto mix=[&](int i,float sample){
            float f=ramp?jmin(1.f,float(jmin(i+1,length-i))/ramp):1.f;
            dst[left+i]+=(sample-dst[left+i])*f;
        };
        if(e.action==trim){
            for(int i=0;i<length;++i){
                if((i%8192)==0&&stop)return false;
                mix(i,dst[left+i]*linear);
            }
            return !stop;
        }
        if(e.action==repair){
            const float a=dst[left-1],b=dst[end];
            // Bounded monotone interpolation. Keep the undamaged neighbours.
            for(int i=0;i<length;++i){
                const float t=(i+1.f)/(length+1.f);
                dst[left+i]=a+(b-a)*t*t*(3.f-2.f*t);
            }
            return !stop;
        }
        Curve noise{},mask{},prior{};
        if(e.action==denoise&&!profile(dst,e.noise,noise,stop))return false;
        const float bin=(float)(sr/size);
        for(int k=0;k<bins;++k){
            float hz=k*bin;
            mask[k]=jlimit(0.f,1.f,1.f+jmin(hz-e.low,e.high-hz)/(1.5f*bin));
        }
        std::vector<float> wet((size_t)length,0);
        bool first=true;
        // A periodic sine analysis/synthesis pair reconstructs unity with
        // four overlapping windows, including the first and last samples.
        for(int start=left-size+hop;start<end;start+=hop){
            if(stop)return false;
            analyse(dst,n,start);
            Curve attenuation{};
            if(e.action==denoise){
                for(int k=0;k<bins;++k){
                    float p=level(k);
                    attenuation[k]=jlimit(0.f,1.f,1.5f*noise[k]/(p+1.e-17f));
                }
            }
            for(int k=0;k<bins;++k){
                float amt=1;
                if(e.action==denoise){
                    float a=(attenuation[jmax(0,k-1)]+2*attenuation[k]+attenuation[jmin(k+1,bins-1)])*.25f;
                    amt=first?a:prior[k]*.5f+a*.5f;prior[k]=amt;
                }
                float gain=1+(linear-1)*mask[k]*amt;
                buf[k*2]*=gain;buf[k*2+1]*=gain;
            }
            first=false;
            fft.performRealOnlyInverseTransform(buf.data());
            for(int j=jmax(left-start,0);j<jmin(size,end-start);++j)
                wet[(size_t)(j+start-left)]+=.5f*window[j]*buf[j];
        }
        for(int i=0;i<length;++i){
            if((i%8192)==0&&stop)return false;
            mix(i,wet[(size_t)i]);
        }
        return !stop;
    }
};
inline bool process(AudioBuffer<float>& pcm,const Crop& crop,bool reverse,double rate,const Edit& edit,const std::atomic<bool>& stop){
    if(stop||!edit.valid(crop.length,rate,pcm.getNumChannels())||crop.prefix<0||crop.prefix+crop.length>pcm.getNumSamples())return false;
    crop.orient(pcm,reverse);
    auto fft=std::make_unique<Transform>();
    for(int i=0;i<pcm.getNumChannels();++i){
        if(edit.channel>=0&&edit.channel!=i)continue;
        auto* dst=pcm.getWritePointer(i,crop.prefix);
        if(!fft->apply(dst,crop.length,rate,edit,stop))return false;
        if(!std::all_of(dst+edit.region.getStart(),dst+edit.region.getEnd(),[](float f){return std::isfinite(f);}))return false;
    }
    crop.orient(pcm,reverse);
    return !stop;
}
inline bool save(const File& dest,const AudioBuffer<float>& pcm,double rate,const std::atomic<bool>& stop){
    if(stop||dest.exists()||dest.isSymbolicLink()||dest.getParentDirectory().createDirectory().failed())return false;
    TemporaryFile stage(dest);
    WavAudioFormat format;
    std::unique_ptr<OutputStream> out=stage.getFile().createOutputStream();
    if(!out)return false;
    auto writer=format.createWriterFor(out,AudioFormatWriterOptions{}.withSampleRate(rate)
        .withNumChannels(pcm.getNumChannels()).withBitsPerSample(32));
    if(!writer)return false;
    for(int i=0;i<pcm.getNumSamples();i+=32768)
        if(stop||!writer->writeFromAudioSampleBuffer(pcm,i,jmin(32768,pcm.getNumSamples()-i)))return false;
    if(!writer->flush())return false;
    writer.reset();
    std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(stage.getFile().createInputStream().release(),true));
    if(!reader||reader->lengthInSamples!=pcm.getNumSamples()||reader->numChannels!=(unsigned)pcm.getNumChannels()||
       std::abs(reader->sampleRate-rate)>.5||!reader->usesFloatingPointData)return false;
    reader.reset();
    return !stop&&!dest.exists()&&!dest.isSymbolicLink()&&stage.overwriteTargetFileWithTemporary();
}
}
