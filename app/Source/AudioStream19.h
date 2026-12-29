#pragma once
#include "Audio.h"
#include "Resample.h"
#include <mutex>

namespace hw {
// Readers for real-time prefetch, waveform scans, edits and offline rendering
// never share a decoder cursor. Only the disk worker writes page storage.
class AudioStream19 final {
    struct Workers;
    struct Client final : juce::TimeSliceClient {
        AudioStream19& owner;
        bool waveform;
        Client(AudioStream19& o,bool w):owner(o),waveform(w){}
        int useTimeSlice() override;
    };
    // Room for sixteen parts of one long file at once. A page takes memory only once used.
    static constexpr int halo=20, slots=48;
    struct Page {
        juce::AudioBuffer<float> pcm;
        std::atomic<int> pins{0}; // -1 while a worker has exclusive write access
        std::atomic<int> number{-1};
        std::atomic<uint64_t> last{0};
        int first=0, count=0;
    };
    struct Lookup {
        std::atomic<int> index{-1};
        std::atomic<int> priority{0};
    };
public:
    static constexpr int chunk=16384;
    const int frames,channels;
    const double rate;
    const juce::File source;
    std::array<std::atomic<float>,2048> peaks{};
    std::atomic<bool> complete{false},failed{false};
    AudioStream19(juce::File,std::unique_ptr<juce::AudioFormatReader>);
    ~AudioStream19();
    bool start();
    bool request(int frame,int direction,int ahead=2) noexcept;
    bool read(int first,int count,juce::AudioBuffer<float>& dst);
    int blocksRead()const noexcept{return loaded.load();}
    // One pin is held for a contiguous run, including the filter's neighbours.
    // No locks, disk reads, waits or allocations in the live path.
    struct Window {
        int number=-1;
        const juce::AudioBuffer<float>* pcm=nullptr;
        int first=0,count=0;
        Page* held=nullptr;
        Window()=default;
        Window(const Window&)=delete;
        Window& operator=(const Window&)=delete;
        ~Window(){release();}
        void release() noexcept {
            if(held)held->pins.fetch_sub(1,std::memory_order_release);
            held=nullptr;pcm=nullptr;number=-1;
        }
        float sample(int channel,double pos,const ResampleKernel* filter) const noexcept {
            auto* in=pcm->getReadPointer(std::min(channel,pcm->getNumChannels()-1));
            auto p=pos-first;
            if(filter)return filter->read(in,count,p);
            const auto a=(int)p;
            return in[a]+(in[std::min(a+1,count-1)]-in[a])*(float)(p-a);
        }
    };
    bool acquire(int frame,Window&,bool offline);
private:
    using Reader=std::unique_ptr<juce::AudioFormatReader>;
    Reader open()const;
    Reader reader,waveReader,editReader,renderReader;
    juce::AudioBuffer<float> waveBuffer;
    int waveBin=0;
    std::mutex editLock;
    const int pages;
    std::unique_ptr<Lookup[]> lookup;
    std::array<Page,slots> cache;
    Page renderPage;
    std::atomic<uint64_t> tick{1};
    std::atomic<int> pending{0},loaded{0};
    int scan=0;
    bool started=false;
    std::shared_ptr<Workers> workers;
    Client audio{*this,false},wave{*this,true};
    int fillOne();
    int scanWaveform();
    bool decode(juce::AudioFormatReader&,int,Page&);
    bool hint(int page,int priority) noexcept;
};
} // namespace hw
