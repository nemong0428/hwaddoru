#pragma once
#include <JuceHeader.h>
#include <map>
#include <set>
#include <vector>

// Which jacks this computer uses for the outputs a project only knows by name.
namespace hw::out12 {
// Channels of the device, counted from 0. A jack without a right channel is mono.
struct Jack {
    int left=-1,right=-1;
    bool set()const{return left>=0;}
    bool uses(int ch)const{return ch>=0&&(ch==left||ch==right);}
    bool overlaps(Jack o)const{return set()&&o.set()&&(uses(o.left)||uses(o.right));}
    bool on(const juce::BigInteger& active)const{return set()&&active[left]&&(right<0||active[right]);}
    bool operator==(const Jack&)const=default;
};
inline juce::String nameOf(Jack j){
    return !j.set()?juce::String():j.right<0?juce::String(j.left+1)+" (Mono)":juce::String(j.left+1)+"/"+juce::String(j.right+1);
}
enum class State {
    ok,
    none,   // Never connected on this device.
    lost,   // The device no longer has the channels, or they are off.
    held,   // They came back. Silent until the user says so.
    shared  // Used by Main or by another mix. Never mixed together.
};
// Positions among the channels the device callback receives.
struct Route {State state=State::none;int left=-1,right=-1;bool operator==(const Route&)const=default;};

// How many channels are outputs of their own. 0 is no limit. A shared device that is not in
// the list counts as one pair: a headphone mix that stays silent is better than one in Main.
inline int separate(const juce::String& type,const juce::String& device,const juce::StringArray& names,const std::vector<int>& channels){
    if(type!="Windows Audio"&&type!="Windows Audio (Low Latency Mode)")return 0;
    auto listed=names;listed.appendNumbersToDuplicates(false,false);
    const int i=listed.indexOf(device);
    return juce::isPositiveAndBelow(i,(int)channels.size())&&channels[(size_t)i]>0?channels[(size_t)i]:2;
}
inline juce::BigInteger limited(juce::BigInteger active,int count){
    const auto all=active;
    if(count>0&&active.getHighestBit()>=count)active.setRange(count,active.getHighestBit()+1-count,false);
    return active.isZero()?all:active; // Main keeps the only channels that are on.
}

class Map {
    struct Device {Jack main;std::map<juce::String,Jack> cues;};
    std::map<juce::String,Device> known;
    std::set<juce::String> seen,live,held;
    static Jack jack(const juce::var& v){
        Jack j;
        if(v.isArray()&&v.size()==2&&v[0].isInt()&&v[1].isInt()){
            j.left=juce::jlimit(-1,255,(int)v[0]);j.right=j.left<0||(int)v[1]==j.left?-1:juce::jlimit(-1,255,(int)v[1]);
        }
        return j;
    }
    static juce::var pack(Jack j){return juce::Array<juce::var>{j.left,j.right};}
    static Route place(Jack j,const juce::BigInteger& active){
        const auto index=[&](int ch){return ch<0?-1:active.countNumberOfSetBits()-
            [&]{auto rest=active;rest.setRange(0,ch,false);return rest.countNumberOfSetBits();}();};
        return {State::ok,index(j.left),index(j.right)};
    }
public:
    Jack main(const juce::String& device,const juce::BigInteger& active)const{
        const auto it=known.find(device);
        if(it!=known.end()&&it->second.main.on(active))return it->second.main;
        // The first channels that belong to no headphone mix, as ever.
        Jack found,any;
        for(int ch=0;ch<=active.getHighestBit();++ch)if(active[ch]){
            for(auto* j:{&any,&found}){
                if(j==&found&&it!=known.end()&&std::any_of(it->second.cues.begin(),it->second.cues.end(),[&](const auto& c){return c.second.uses(ch);}))continue;
                if(j->left<0)j->left=ch;else if(j->right<0)j->right=ch;
            }
        }
        return found.set()?found:any;
    }
    Jack cue(const juce::String& device,const juce::String& name)const{
        const auto it=known.find(device);if(it==known.end())return {};
        const auto c=it->second.cues.find(name);return c==it->second.cues.end()?Jack{}:c->second;
    }
    void setMain(const juce::String& device,Jack j){known[device].main=j;}
    // The user connects it, so it may sound at once.
    void assign(const juce::String& device,const juce::String& name,Jack j){
        if(j.set())known[device].cues[name]=j;else known[device].cues.erase(name);
        held.erase(name);seen.insert(name);
        if(j.set())live.insert(name);else live.erase(name);
    }
    void rename(const juce::String& from,const juce::String& to){
        for(auto& [id,d]:known)if(auto c=d.cues.find(from);c!=d.cues.end()&&!d.cues.contains(to))d.cues[to]=c->second;
        for(auto* set:{&seen,&live,&held})if(set->contains(from))set->insert(to);
    }
    void release(const juce::String& name){held.erase(name);live.insert(name);}
    // The device is gone, and nothing replaced it.
    void deviceLost(){live.clear();}
    // Main first, then one route for each name. What comes back by itself stays silent.
    std::vector<Route> resolve(const juce::String& device,const juce::BigInteger& active,const std::vector<juce::String>& names){
        std::vector<Route> routes;std::vector<Jack> used{main(device,active)};
        routes.push_back(used[0].set()?place(used[0],active):Route{});
        for(const auto& name:names){
            const auto j=cue(device,name);
            Route r;
            if(j.set()){
                if(!j.on(active))r.state=State::lost;
                else if(std::any_of(used.begin(),used.end(),[&](Jack u){return u.overlaps(j);}))r.state=State::shared;
                else{
                    if(seen.contains(name)&&!live.contains(name))held.insert(name);
                    if(held.contains(name))r.state=State::held;else r=place(j,active);
                    used.push_back(j);
                }
            }
            if(r.state==State::ok)live.insert(name);else live.erase(name);
            seen.insert(name);
            routes.push_back(r);
        }
        return routes;
    }
    juce::String save()const{
        juce::Array<juce::var> rows;
        for(const auto& [id,d]:known){
            auto* row=new juce::DynamicObject();rows.add(row);
            row->setProperty("device",id);row->setProperty("main",pack(d.main));
            juce::Array<juce::var> cues;
            for(const auto& [name,j]:d.cues)cues.add(juce::Array<juce::var>{name,pack(j)});
            row->setProperty("cues",cues);
        }
        return juce::JSON::toString(juce::var(rows));
    }
    void load(const juce::String& text){
        const auto data=juce::JSON::parse(text);
        if(const auto* rows=data.getArray())for(const auto& row:*rows){
            if(!row["device"].isString())continue;
            auto& d=known[row["device"].toString()];d.main=jack(row["main"]);
            if(const auto* cues=row["cues"].getArray())for(const auto& c:*cues)
                if(c.isArray()&&c.size()==2&&c[0].isString()&&jack(c[1]).set())d.cues[c[0].toString()]=jack(c[1]);
        }
    }
};
}
