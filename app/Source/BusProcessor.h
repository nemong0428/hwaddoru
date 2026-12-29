#pragma once
#include "Dynamics.h"
#include "ReverbRest.h"

namespace hw {
// One processor per group. Wet-only spatial returns can run alongside the
// direct mix without doubling the dry path. Configure delay storage off the audio thread.
class BusProcessor {
    RoomReverb room;
    ReverbRest rest;
    Dynamics comp;
    Track settings;
    juce::AudioBuffer<float> delay;
    int head=0,valid=0,mode=-1;
    double sampleRate=48000.;
public:
    void configure(int choice){
        const int frames=choice==2?juce::roundToInt(sampleRate*8.)+1:0;
        if(delay.getNumSamples()==frames)return;
        delay.setSize(frames?2:0,frames);
        head=valid=0;
    }
    void prepare(double sr,int choice){
        sampleRate=sr;
        configure(choice);
        settings.compressorThreshold=-18;
        settings.compressorRatio=4;
        settings.compressorAttack=8;
        settings.compressorRelease=140;
        comp.prepare(sr);
        juce::Reverb::Parameters params;
        params.dryLevel=0;params.wetLevel=.36f;
        params.roomSize=.78f;params.damping=.54f;params.width=.93f;
        room.setParameters(params);
        // Snap the JUCE parameter ramps before the first processed sample.
        room.setSampleRate(sr);
        reset();
    }
    void reset() noexcept{
        head=valid=0;
        comp.reset();room.reset();mode=-1;
    }
    void process(juce::AudioBuffer<float>& data,int n,int choice,double bpm){
        if(mode!=choice){reset();mode=choice;}
        if(!mode)return;
        if(mode==1){rest.process(room,data,n,sampleRate);return;}
        juce::AudioBuffer<float> view(data.getArrayOfWritePointers(),2,n);
        if(mode==2){
            const int size=delay.getNumSamples();
            jassert(size>1);
            if(size<=1){view.clear();return;}
            const int distance=juce::jlimit(1,size-1,juce::roundToInt(sampleRate*60./juce::jmax(bpm,1.)));
            for(int i=0;i<n;++i){
                const int read=(head+size-distance)%size;
                for(int ch=0;ch<2;++ch){
                    float sample=valid>=distance?delay.getSample(ch,read):0.f;
                    delay.setSample(ch,head,view.getSample(ch,i)+.32f*sample);
                    view.setSample(ch,i,sample);
                }
                if(++head==size)head=0;
                if(valid<size)++valid;
            }
        }else if(mode==3)comp.process(view,settings);
    }
};
}
