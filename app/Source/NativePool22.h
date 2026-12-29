#pragma once
#include <JuceHeader.h>
#include "AudioExtras.h"
#include "AudioThread.h"
#include <array>
#include <atomic>

namespace hw {
// One callback owns each batch. Instrument and independent strip phases
// have separate barriers. Cross-track reads use immutable pre-insert taps.
// All summation and bus writes remain on the callback in track order.
class NativePool22 final {
    struct Job {
        juce::AudioProcessor* proc{};
        juce::AudioBuffer<float>* scratch{};
        juce::MidiBuffer* midi{};
        std::atomic<bool>* error{};
        int count{};
        PluginLoad25* meter=nullptr;
        void* context=nullptr;
        void (*invoke)(void*,int)=nullptr;
        void execute()const noexcept{
            if(invoke){invoke(context,count);return;}
            juce::AudioBuffer<float> signal(scratch->getArrayOfWritePointers(),scratch->getNumChannels(),count);
            signal.clear();
            guardedProcess(*proc,signal,*midi,*error,meter);
        }
    };
public:
    // An instrument and up to three layers on every track.
    static constexpr int capacity=limits21::tracks*4;
private:
    // The callback and workers compete for individual ready strips. A delayed
    // worker cannot strand a queue of unstarted channels behind a busy one.
    struct Batch {
        std::array<Job,(size_t)capacity> jobs{};
        alignas(64) std::atomic<int> cursor{0};
        int count=0;
        void drain() noexcept {
            for(;;){
                const int i=cursor.fetch_add(1,std::memory_order_relaxed);
                if(i>=count)return;
                jobs[(size_t)i].execute();
            }
        }
    } batch;
    struct Worker final:private juce::Thread {
        // 0 idle, 1 offered, 2 running. The callback withdraws any unclaimed
        // offers before reusing the storage for the next phase.
        std::atomic<int> state{0};
        juce::WaitableEvent wake;
        Batch& batch;
        bool ready=false;
        const bool live;
        Worker(Batch& b,double liveMs):Thread("Hwaddoru channel"),batch(b),live(liveMs>0) {
           #if JUCE_MAC
            if(liveMs>0){
                const auto maxMs=juce::jlimit(.25,10.,liveMs);
                ready=startRealtimeThread(RealtimeOptions{}.withProcessingTimeMs(maxMs*.2)
                    .withMaximumProcessingTimeMs(maxMs));
            }
           #endif
            if(!ready)ready=startThread(Priority::high);
        }
        ~Worker()override{signalThreadShouldExit();wake.signal();stopThread(-1);}
        void run()override{
            juce::ScopedNoDenormals normal;
            AudioThreadClass priority;
            priority.live(live);
            while(!threadShouldExit()){
                wake.wait(-1);if(threadShouldExit())break;
                int offered=1;
                if(state.compare_exchange_strong(offered,2,std::memory_order_acquire)){
                    batch.drain();
                    state.store(0,std::memory_order_release);
                }
            }
        }
        void offer(){state.store(1,std::memory_order_release);wake.signal();}
        void join(){
            int offered=1;
            if(state.compare_exchange_strong(offered,0,std::memory_order_acq_rel))return;
            while(state.load(std::memory_order_acquire)!=0)juce::Thread::yield();
        }
    };
    std::array<std::unique_ptr<Worker>,3> workers;
    std::atomic<int> size{0};
    double liveMs=0;
public:
    // Called only on device or offline format changes, under both engine
    // locks. No allocation, joins, or priority changes in a render phase.
    void setTiming(double ms){
       #if JUCE_MAC || JUCE_WINDOWS
        if(ms==liveMs)return;
        liveMs=ms;
        if(!size)return;
        size=0;
        for(auto& worker:workers)worker.reset();
        prepare();
       #else
        juce::ignoreUnused(ms);
       #endif
    }
    void prepare(){
        if(size)return;
        const auto target=juce::jlimit(0,3,juce::SystemStats::getNumCpus()-1);
        int ready=0;
        while(ready<target){
            auto worker=std::make_unique<Worker>(batch,liveMs);
            if(!worker->ready)break;
            workers[ready++]=std::move(worker);
        }
        size.store(ready,std::memory_order_release);
    }
    int threads()const noexcept{return size;}
    bool submit(juce::AudioProcessor& proc,juce::AudioBuffer<float>& scratch,juce::MidiBuffer& midi,
                std::atomic<bool>& failed,int count,PluginLoad25* meter=nullptr) noexcept{
        return enqueue(Job{&proc,&scratch,&midi,&failed,count,meter});
    }
    template<class Fn>bool channel(Fn& fn,int index)noexcept{
        Job job;job.context=&fn;job.count=index;
        job.invoke=[](void* ptr,int i){(*static_cast<Fn*>(ptr))((size_t)i);};
        return enqueue(job);
    }
    bool enqueue(Job job)noexcept{
        if(!threads()||batch.count>=capacity)return false;
        batch.jobs[(size_t)batch.count++]=job;
        return true;
    }
    int render(){
        const int n=batch.count;
        if(!n)return 0;
        batch.cursor.store(0,std::memory_order_relaxed);
        const int lanes=juce::jmin(threads(),n-1);
        for(int i=0;i<lanes;++i)workers[(size_t)i]->offer();
        batch.drain();
        for(int i=0;i<lanes;++i)workers[(size_t)i]->join();
        batch.count=0;
        return n;
    }
};
}
