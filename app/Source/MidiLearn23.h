#pragma once
#include <JuceHeader.h>
#include <array>
#include <atomic>

namespace hw {
// Map short controller messages from enabled MIDI inputs. Nothing on a MIDI
// input thread touches the project, a window, storage, or a mutable container.
class MidiLearn23 final {
public:
    enum Target { level,pan,send,reverb,delay,highPass,master,mute,solo,play,metronome,count };
    struct Binding {
        int code=0;
        bool reverse=false;
        bool operator==(const Binding&) const=default;
    };
    using Map=std::array<Binding,count>;
    static constexpr int channel(int code)noexcept{return (code-1)/128+1;}
    static constexpr int number(int code)noexcept{return (code-1)%128;}
    static constexpr int key(int ch,int cc)noexcept{return (ch-1)*128+cc+1;}
    // Do not steal pedal releases, bank / parameter selection or channel-mode
    // messages. These must keep reaching the instrument and the recorder.
    static constexpr bool allowed(int cc)noexcept{
        return cc>0&&cc<120&&cc!=6&&cc!=32&&cc!=38&&(cc<64||cc>69)&&(cc<96||cc>101);
    }
    static constexpr bool validCode(int code)noexcept{
        return code>=1&&code<=2048&&allowed(number(code));
    }
    static bool valid(const Map& m)noexcept{
        for(int i=0;i<count;++i)if(auto code=m[i].code){
            if(!validCode(code))return false;
            for(int j=0;j<i;++j)if(m[j].code==code)return false;
        }
        return true;
    }
    // UI thread only.
    const Map& bindings()const{return mappings;}
    bool enabled()const{return active.load(std::memory_order_relaxed);}
    bool load(const juce::File&);
    bool save(const juce::File&,const Map&,bool);
    void arm() noexcept{learning.store(-1);}
    void cancel() noexcept{learning.store(0);}
    int learned()const noexcept{return learning.load();}
    int consume(int target)noexcept{
        auto state=cells[(size_t)target].fetch_and(~pending);
        return (state&pending)?int((state>>shift)&127):-1;
    }
    void resetUndo()noexcept{lastTime=0;lastGeneration=0;lastTarget=-1;lastTrack.clear();}
    double lastTime=0;
    uint64_t lastGeneration=0;
    int lastTarget=-1;
    juce::String lastTrack;
    // Single consumer, multiple MIDI inputs. Each target packs the binding,
    // pending flag, button state and most recent value in one atomic word.
    bool receive(const juce::MidiMessage& m) noexcept{
        if(m.getRawDataSize()!=3||!m.isController()||!allowed(m.getControllerNumber()))return false;
        const int code=key(m.getChannel(),m.getControllerNumber());
        auto armed=learning.load();
        if(armed==-1&&learning.compare_exchange_strong(armed,code))return true;
        if(armed==code)return true;
        if(!active.load(std::memory_order_acquire))return false;
        const unsigned value=(unsigned)m.getControllerValue();
        for(int i=0;i<count;++i){
            auto& cell=cells[(size_t)i];
            unsigned prev=cell.load(std::memory_order_relaxed);
            while(int(prev&keyMask)==code){
                unsigned next=prev&(keyMask|flip);
                if(i>=mute){
                    next|=prev&pending;
                    if(value>=64){
                        next|=held;
                        if(!(prev&held))next^=pending;
                    }
                }else next|=pending|(((prev&flip)?127u-value:value)<<shift);
                if(cell.compare_exchange_weak(prev,next))return true;
            }
        }
        return false;
    }
private:
    static constexpr unsigned keyMask=4095u,flip=1u<<12,held=1u<<13,pending=1u<<14,shift=15;
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    std::array<std::atomic<unsigned>,count> cells{};
    Map mappings{};
    std::atomic<int> learning{0};
    std::atomic<bool> active{false};
    void install(const Map& m,bool on){
        active=false;
        mappings=m;
        for(int k=0;k<count;++k)
            cells[k].store(on?(unsigned(m[k].code)|(m[k].reverse?flip:0u)):0);
        cancel();resetUndo();active=on;
    }
};
}
