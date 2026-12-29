#include "SampleLibrary.h"
#include <bit>
#include <deque>
#include <optional>
#include "NotePan.h"
#if JUCE_MAC
 #include <mach/mach.h>
 #include <mach/mach_vm.h>
#elif JUCE_WINDOWS
extern "C" __declspec(dllimport) int __stdcall ReadProcessMemory(void*, const void*, void*, size_t, size_t*);
#endif

namespace hw {
using namespace juce;
namespace {
constexpr const char* libraryIds[]{"vcsl","salamander","vsco2"};
using Bank = std::shared_ptr<MemoryMappedFile>;
struct PatchMap;
String bankName(const String& instrument, int number) { return instrument + "-" + String(number) + ".pcm"; }

// A loader holds one snapshot from catalog lookup through mapping and read-ahead.
// Detached catalogs can die immediately, playing tracks retain their own PCM mappings.
struct Library {
    struct Patch { var item; std::bitset<128> keys; };
    SampleInfo21 info;
    StringArray ids;
    std::map<String,Patch> patches;
    mutable CriticalSection guard;
    mutable std::map<int,std::weak_ptr<MemoryMappedFile>> mappings;
    mutable std::map<String,std::weak_ptr<const PatchMap>> compiled;

    const Patch* find(const String& key)const{
        if(ids.isEmpty())return nullptr;
        const auto it=patches.find(key.isEmpty()?ids[0]:key);
        return it==patches.end()?nullptr:&it->second;
    }
    bool load(const File& folder,const String& id,const var& root){
        const auto* entries=root[Identifier(id)].getArray();
        const int count=id=="vcsl"?183:id=="salamander"?2:75;
        const int banks=id=="vcsl"?12:id=="salamander"?3:5;
        if(!entries||entries->size()!=count)return false;
        std::vector<int64> ends((size_t)banks);
        for(const auto& patch:*entries){
            const auto key=patch["id"].toString();
            const auto* regions=patch["regions"].getArray();
            if(key.isEmpty()||patches.contains(key)||!regions||regions->isEmpty()||regions->size()>4096)return false;
            auto& entry=patches[key];
            entry.item=patch;
            ids.add(key);
            for(const auto& r:*regions){
                const int bank=r["bank"],channels=r["channels"],bits=r["bits"],frames=r["frames"],rate=r["rate"];
                const int64 pos=r["start"];
                const int lo=r["lokey"],hi=r["hikey"],seq=r.getProperty("seq_length",1),step=r.getProperty("seq_position",1);
                const bool pedal=(int)r.getProperty("on_locc64",-1)>=0;
                if(!r.hasProperty("bank")||!r.hasProperty("start")||!isPositiveAndBelow(bank,banks)||
                   (channels!=1&&channels!=2)||(bits!=16&&bits!=24)||frames<2||rate<8000||rate>192000||
                   !isPositiveAndBelow((int)r["offset"],frames)||pos<0||pos>(int64(1)<<32)||
                   step<1||step>seq||(!pedal&&(lo<0||lo>hi||hi>127)))return false;
                auto& end=ends[(size_t)bank];
                end=jmax(end,pos+int64(frames)*channels*(bits/8));
                if(!pedal&&!(bool)r["release"])
                    for(int n=lo;n<=hi;++n)entry.keys.set((size_t)n);
            }
        }
        // The packer writes each bank exactly through its last region. Detect
        // missing, truncated or oversized banks without hashing gigabytes at launch.
        int64 bytes=0;
        for(int index=0;index<banks;++index){
            const auto file=folder.getChildFile(bankName(id,index));
            const auto expected=ends[(size_t)index];
            if(!expected||!file.existsAsFile()||file.getSize()!=expected)return false;
            bytes+=expected;
        }
        info={count,banks,bytes,folder,false};
        return true;
    }
};

using LibraryPtr=std::shared_ptr<const Library>;
using Links=std::map<String,File>;
struct CatalogScan {
    // Parse a legacy combined catalog once even when resolving three libraries.
    std::map<String,var> roots;
    LibraryPtr resolve(const std::vector<File>& locations,const String& id){
        auto missing=std::make_shared<Library>();
        for(const auto& location:locations){
            if(location==File()||!location.isDirectory())continue;
            for(const auto& dir:{location.getChildFile(id),location}){
                if(!dir.isDirectory())continue;
                const auto file=dir.getChildFile("catalog.json");
                const bool catalog=file.existsAsFile();
                auto [it,fresh]=roots.try_emplace(file.getFullPathName());
                if(fresh&&catalog&&file.getSize()<=16*1024*1024)it->second=JSON::parse(file);
                if(it->second.hasProperty(Identifier(id))){
                    auto library=std::make_shared<Library>();
                    if(library->load(dir,id,it->second))return library;
                }
                // A combined catalog can legitimately accompany only the VCSL banks.
                if(!missing->info.damaged&&((dir.getFileName()==id&&catalog)||
                   dir.getNumberOfChildFiles(File::findFiles,id+"-*.pcm")>0)){
                    missing->info.damaged=true;
                    missing->info.folder=dir;
                }
            }
        }
        return missing;
    }
};

struct Catalog {
    Links links;
    std::map<String,LibraryPtr> libraries;
    int64 revision=0;
};
struct Registry {
    CriticalSection writer,reader;
    File testRoot;
    std::shared_ptr<const Catalog> current;
};
Registry& registry(){static Registry r;return r;}

File oldLocation(){
    auto parent=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory();
   #if JUCE_MAC
    const auto resources=parent.getSiblingFile("Resources");
    const auto bundled=resources.getChildFile("SampleLibraries");
    if(!bundled.isDirectory()&&resources.getChildFile("SharedSamples.local").existsAsFile()){
        for(int i=0;i<5;++i)parent=parent.getParentDirectory();
        return parent.getChildFile("work/sampler-040/SampleLibraries");
    }
    return bundled;
   #else
    return parent.getChildFile("Instruments/SampleLibraries");
   #endif
}

Links readLinks(){
    const auto data=sampleData21(),config=data.getChildFile("sample-paths.json");
    Links links;
    if(config.existsAsFile()){
        if(config.getSize()>256*1024)return {};
        const auto json=JSON::parse(config);
        for(auto id:libraryIds){
            const auto path=json[id].toString();
            if(File::isAbsolutePath(path))links[id]=File(path);
        }
    }else{
        // Keep the previous single-folder setting intact for older builds.
        const auto old=data.getChildFile("sample-path.txt");
        if(old.existsAsFile()&&old.getSize()<32768){
            const auto path=old.loadFileAsString().trim();
            if(File::isAbsolutePath(path))for(auto id:libraryIds)links[id]=File(path);
        }
    }
    return links;
}

std::shared_ptr<const Catalog> snapshot(){
    auto& r=registry();
    {
        const ScopedLock lock(r.reader);
        if(r.current)return r.current;
    }
    const ScopedLock writer(r.writer);
    if(!r.current)refreshSamples21();
    return r.current;
}
LibraryPtr libraryFor(const String& instrument){
    const auto catalog=snapshot();
    const auto it=catalog->libraries.find(instrument);
    return it==catalog->libraries.end()?nullptr:it->second;
}
} // namespace

File sampleData21(){
    auto& r=registry();
    const ScopedLock lock(r.writer);
    if(r.testRoot!=File())return r.testRoot;
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Hwaddoru");
}
File defaultSamples21(){return sampleData21().getChildFile("SampleLibraries");}

SampleInfo21 inspectBanks21(const File& folder,const String& id){
    CatalogScan scan;
    if(id.isNotEmpty())return isSampleLibrary(id)?scan.resolve({folder},id)->info:SampleInfo21{};
    SampleInfo21 total;
    total.folder=folder;
    for(auto key:libraryIds){
        const auto info=scan.resolve({folder},key)->info;
        total.patches+=info.patches;
        total.banks+=info.banks;
        total.bytes+=info.bytes;
        total.damaged|=info.damaged;
    }
    return total;
}

void refreshSamples21(){
    auto& r=registry();
    const ScopedLock writer(r.writer);
    auto next=std::make_shared<Catalog>();
    next->links=readLinks();
    const auto standard=defaultSamples21(),legacy=r.testRoot==File()?oldLocation():File();
    CatalogScan scan;
    for(auto id:libraryIds){
        const auto manual=next->links.find(id);
        next->libraries[id]=scan.resolve({manual!=next->links.end()?manual->second:File(),standard,legacy},id);
    }
    // Publish all three searches together. No disk I/O while serving cached lookups.
    auto previous=r.current;
    next->revision=previous?previous->revision+1:1;
    const ScopedLock lock(r.reader);
    r.current=std::move(next);
}
void setSampleTestRoot21(File folder){
    auto& r=registry();
    const ScopedLock writer(r.writer);
    r.testRoot=std::move(folder);
    refreshSamples21();
}
int64 sampleSources21(){return snapshot()->revision;}
SampleInfo21 sampleInfo21(const String& id){
    const auto library=libraryFor(id);
    return library?library->info:SampleInfo21{};
}
File activeSamples21(const String& id){
    const auto folder=sampleInfo21(id).folder;
    return folder!=File()?folder:defaultSamples21();
}
bool linkedSamples21(const String& id){
    const auto catalog=snapshot();
    return id.isEmpty()?!catalog->links.empty():catalog->links.contains(id);
}
bool linkSamples21(const File& folder,const String& id){
    auto& r=registry();
    const ScopedLock writer(r.writer);
    if(id.isNotEmpty()&&!isSampleLibrary(id))return false;
    auto links=readLinks();
    if(folder==File()){
        if(id.isEmpty())links.clear();else links.erase(id);
    }else{
        CatalogScan scan;
        bool found=false;
        for(auto key:libraryIds){
            if(id.isNotEmpty()&&id!=key)continue;
            const auto info=scan.resolve({folder},key)->info;
            if(!info.banks)continue;
            found=true;
            if(info.folder==defaultSamples21().getChildFile(key))links.erase(key);
            else links[key]=info.folder;
        }
        if(!found)return false;
    }
    auto json=var(new DynamicObject());
    for(const auto& [key,value]:links)json.getDynamicObject()->setProperty(Identifier(key),value.getFullPathName());
    const auto data=sampleData21(),config=data.getChildFile("sample-paths.json");
    if(data.createDirectory().failed()||config.isSymbolicLink())return false;
    const auto text=JSON::toString(json,true);
    TemporaryFile tmp(config);
    if(!tmp.getFile().appendText(text)||tmp.getFile().loadFileAsString()!=text||
       !tmp.overwriteTargetFileWithTemporary())return false;
    refreshSamples21();
    return true;
}

namespace {
var findPatch(const String& instrument,const String& patch){
    const auto library=libraryFor(instrument);
    const auto* entry=library?library->find(patch):nullptr;
    return entry?entry->item:var();
}

// Only map banks used by the current patch. The weak cache belongs to the
// catalog that supplied its offsets, never to another copy of the same bank.
Bank loadBank(const Library& source,const String& instrument,int number){
    auto& weak=source.mappings[number];
    if(auto existing=weak.lock())return existing;
    auto mapped=std::make_shared<MemoryMappedFile>(source.info.folder.getChildFile(bankName(instrument,number)),MemoryMappedFile::readOnly);
    if(!mapped->getData())return {};
    weak=mapped;
    return mapped;
}

struct Region {
    const uint8* data = nullptr;
    int bank = 0;
    int64 fileStart = 0;
    int frames = 0, channels = 0, bytes = 0, offset = 0, sourceRate = 0;
    int low = 0, high = 0, centre = 60, lowVelocity = 0, highVelocity = 127;
    int sequence = 1, position = 1, articulation = -1, group = 0, offBy = 0;
    int lowPedal = 0, highPedal = 127, pedalOn = -1, pedalEnd = -1;
    float keyTrack = 100, tune = 0, gain = 1, dynamics = 2;
    float attack = 0, decay = 0, sustain = 1, release = .1f, releaseDecay = 0;
    float randomLow = 0, randomHigh = 1;
    int fadeInStart = -1, fadeInEnd = -1, fadeOutStart = 128, fadeOutEnd = 128;
    bool releaseTrigger = false;

    bool init(const var& item, const MemoryMappedFile& bank) {
        const auto start = (int64)item["start"];
        sourceRate = item["rate"];
        frames = item["frames"];
        channels = item["channels"];
        const int bits = item["bits"];
        bytes = bits / 8;
        offset = item["offset"];
        if (start < 0 || frames < 2 || (channels != 1 && channels != 2) ||
            (bits != 16 && bits != 24) || sourceRate < 8000 || sourceRate > 192000 ||
            !isPositiveAndBelow(offset, frames) || (uint64)start > bank.getSize() ||
            (uint64)frames * channels * bytes > bank.getSize() - (uint64)start)
            return false;
        data = static_cast<const uint8*>(bank.getData()) + start;
        this->bank = item["bank"];
        fileStart = start;
        low = item["lokey"];
        high = item["hikey"];
        centre = item.getProperty("pitch_keycenter", 60);
        lowVelocity = item["lovel"];
        highVelocity = item.getProperty("hivel", 127);
        sequence = item.getProperty("seq_length", 1);
        position = item.getProperty("seq_position", 1);
        articulation = item.getProperty("sw_last", -1);
        group = item["group"];
        offBy = item["off_by"];
        lowPedal = item["locc64"];
        highPedal = item.getProperty("hicc64", 127);
        pedalOn = item.getProperty("on_locc64", -1);
        pedalEnd = item.getProperty("on_hicc64", -1);
        keyTrack = item.getProperty("pitch_keytrack", 100);
        tune = item["tune"];
        gain = Decibels::decibelsToGain((float)item["volume"]);
        dynamics = (float)item.getProperty("amp_veltrack", 100) / 50.f;
        attack = item["ampeg_attack"];
        decay = item["ampeg_decay"];
        sustain = (float)item.getProperty("ampeg_sustain", 100) / 100.f;
        release = item.getProperty("ampeg_release", .1);
        releaseDecay = item["rt_decay"];
        releaseTrigger = (bool)item["release"];
        randomLow = item["lorand"];
        randomHigh = item.getProperty("hirand", 1);
        fadeInStart = item.getProperty("xfin_lovel", -1);
        fadeInEnd = item.getProperty("xfin_hivel", -1);
        fadeOutStart = item.getProperty("xfout_lovel", 128);
        fadeOutEnd = item.getProperty("xfout_hivel", 128);
        return sequence >= 1 && position >= 1 && position <= sequence &&
               (pedalOn >= 0 || (0 <= low && low <= high && high <= 127));
    }

    float read(int frame, int channel) const noexcept {
        const auto* src = data + ((size_t)frame * channels + (channels == 1 ? 0 : channel)) * bytes;
        if (bytes == 2)
            return (int16)ByteOrder::littleEndianShort(src) * (1.f / 32768.f);
        return ByteOrder::littleEndian24Bit(src) * (1.f / 8388608.f);
    }

    float volume(int velocity) const noexcept {
        float scale = std::pow(velocity / 127.f, dynamics);
        if (velocity < fadeInEnd)
            scale *= std::sqrt(jmax(0.f, (float)(velocity - fadeInStart) / jmax(1, fadeInEnd - fadeInStart)));
        if (velocity > fadeOutStart)
            scale *= std::sqrt(jmax(0.f, (float)(fadeOutEnd - velocity) / jmax(1, fadeOutEnd - fadeOutStart)));
        return gain * scale;
    }
};

struct Voice {
    const Region* region = nullptr;
    int key = 0;
    uint64 started = 0;
    double position = 0, increment = 0;
    float leftGain=1, rightGain=1;
    float gain = 0, envelope = 0, attackStep = 0, decayFactor = 1, releaseFactor = 1;
    bool released = false;
    // Playback from a bank that is still being read, see SampleFeed.
    bool sounding = false, holding = false, missed = false;
    float flow = 1;
    float unheard = 0; // The envelope a waiting note would have reached by now.
    int held = 0;

    void stop(double seconds, double sampleRate) {
        released = true;
        releaseFactor = (float)std::exp(-9.21 / jmax(1., seconds * sampleRate));
    }

    // Plays only the first `ready` frames of the region. Returns true once per voice
    // when the data came too late: a new note then begins a little later, and a
    // sounding one fades out, waits in place and fades back in.
    bool renderReady(float* left, float* right, int count, double bend, int ready, double sampleRate) {
        constexpr int fade = 64, cushion = 2048;
        const double step = increment * bend, limit = ready >= region->frames ? 1.e12 : ready - 1.;
        if (flow == 1 && !holding && position + (count + fade) * step < limit) {
            sounding = true;
            render(left, right, count, bend);
            return false;
        }
        bool late = false;
        for (int i = 0; i < count && region; ++i) {
            const bool enough = position + (sounding && !holding ? fade : cushion) * step < limit;
            if (holding || !sounding) {
                if (!enough) {
                    late = !std::exchange(missed, true);
                    holding = true;
                    const int rest = count - i;
                    if (sounding && released) envelope *= std::pow(releaseFactor, (float)rest);
                    if (!sounding) unheard = released ? unheard * std::pow(releaseFactor, (float)rest)
                                                      : jmin(1.f, unheard + attackStep * rest);
                    // A note that is far too late would only disturb the music.
                    if ((held += rest) > sampleRate * (sounding ? 2. : .25) || (sounding && envelope < .00001f && (attackStep == 0 || released))) region = nullptr;
                    return late;
                }
                holding = false;
                held = 0;
                flow = sounding ? 0.f : 1.f;
                // A drum hit can end before its data arrives. Its long release still has to sound.
                if (!sounding && released) envelope = jmax(envelope, unheard);
                sounding = true;
            }
            flow = jlimit(0.f, 1.f, flow + (enough ? 1.f : -1.f) / fade);
            if (flow <= 0 || position >= limit) {
                flow = 0;
                holding = true;
                --i;
                continue;
            }
            float l = 0, r = 0;
            render(&l, &r, 1, bend);
            left[i] += flow * l;
            right[i] += flow * r;
        }
        return late;
    }

    void render(float* left, float* right, int count, double bend) {
        const auto& r = *region;
        const double step = increment * bend;
        for (int i = 0; i < count; ++i) {
            if (position >= r.frames - 1) {
                region = nullptr;
                break;
            }
            if (released)
                envelope *= releaseFactor;
            else if (attackStep > 0) {
                envelope = jmin(1.f, envelope + attackStep);
                if (envelope >= 1)
                    attackStep = 0;
            } else if (r.sustain < 1)
                envelope = r.sustain + (envelope - r.sustain) * decayFactor;
            if (envelope < .00001f && (attackStep == 0 || released)) {
                region = nullptr;
                break;
            }
            const int frame = (int)position;
            const auto fraction = (float)(position - frame);
            const float level = gain * envelope;
            const float l = r.read(frame, 0);
            const float lSample = l + fraction * (r.read(frame + 1, 0) - l);
            left[i] += leftGain * level * lSample;
            if (r.channels == 1)
                right[i] += rightGain * level * lSample;
            else {
                const float sample = r.read(frame, 1);
                right[i] += rightGain * level * (sample + fraction * (r.read(frame + 1, 1) - sample));
            }
            position += step;
        }
    }
};

// The immutable SFZ regions and all per-key lookup tables belong to the
// patch, not the track. Voices, switches and round-robin counters remain local.
// Weak entries never pin a closed project's PCM mappings in memory.
struct PatchMap {
    int defaultSwitch=-1;
    std::map<int, Bank> banks;
    std::vector<Region> regions;
    std::array<std::vector<const Region*>, 128> byKey;
    std::vector<const Region*> pedalRegions;
    std::array<bool, 128> switches{};
    // Read-ahead progress, shared by all tracks on this patch. Reader thread only.
    mutable size_t nextHead = 0, nextRenewal = SIZE_MAX;
    mutable uint32 renewedAt = 0;
    mutable std::vector<uint32> readAt;
    // Frames of each region that have been read at least once. The reader thread
    // raises them, and the audio thread never plays past them.
    mutable std::unique_ptr<std::atomic<int>[]> ready;
    mutable std::atomic<bool> headsDone{false};
    void track() {
        ready = std::make_unique<std::atomic<int>[]>(regions.size());
        for (size_t i = 0; i < regions.size(); ++i) ready[i] = regions[i].offset;
    }
    bool load(const Library& source,const String& library,const var& patch) {
        auto* items = patch["regions"].getArray();
        if (!items || items->isEmpty() || items->size() > 4096)
            return false;
        regions.reserve((size_t)items->size());
        defaultSwitch = patch.getProperty("defaultSwitch", -1);
        for (const auto& item : *items) {
            const int bankIndex = item["bank"];
            if (!isPositiveAndBelow(bankIndex, 4096))
                return false;
            auto& bank = banks[bankIndex];
            if (!bank)
                bank = loadBank(source,library,bankIndex);
            auto& r = regions.emplace_back();
            if (!bank || !r.init(item, *bank))
                return false;
            if (r.articulation >= 0 && r.articulation < 128)
                switches[(size_t)r.articulation] = true;
            if (r.pedalOn >= 0)
                pedalRegions.push_back(&r);
            else
                for (int key = r.low; key <= r.high; ++key)
                    byKey[(size_t)key].push_back(&r);
        }
        track();
        return true;
    }
};
std::shared_ptr<const PatchMap> compiledPatch(const Library& source,const String& library,const var& patch) {
    const ScopedLock lock(source.guard);
    auto& weak=source.compiled[patch["id"].toString()];
    if(auto existing=weak.lock())return existing;
    auto result=std::make_shared<PatchMap>();
    if(!result->load(source,library,patch))return {};
    weak=result;
    return result;
}

// The audio thread plays straight from mapped files. A page that is not in memory
// yet would make it wait for the disk, so this feed names what to read beforehand:
// the first half second of every region once, then the rest of each played region.
// Voices stay behind what has been read, see Voice::renderReady.
struct SampleFeed {
    static constexpr double headSeconds = .5;
    static constexpr int piece = 256 * 1024;
    static constexpr uint32 fresh = 60000; // do not reread a region within a minute
    static constexpr uint32 renewal = 20000;
    SampleFeed(std::shared_ptr<const PatchMap> m, const String& id, const File& dir)
        : map(std::move(m)), library(id), folder(dir) {}

    // Audio thread. Never blocks; a full queue only loses a hint.
    void play(const Region& region) noexcept {
        int a, b, c, d;
        fifo.prepareToWrite(1, a, b, c, d);
        if (b + d < 1) return;
        slots[(size_t)(b > 0 ? a : c)] = (int)(&region - map->regions.data());
        fifo.finishedWrite(1);
    }
    std::atomic<bool> closed{false};

    // Everything below belongs to the reader thread. Returns false when idle.
    bool step(HeapBlock<char>& scratch, uint32 now) {
        map->readAt.resize(map->regions.size());
        int a, b, c, d;
        const int ready = fifo.getNumReady();
        fifo.prepareToRead(ready, a, b, c, d);
        for (int i = 0; i < b + d; ++i) {
            const int index = slots[(size_t)(i < b ? a + i : c + i - b)];
            auto& last = map->readAt[(size_t)index];
            if (last != 0 && now - last < fresh) continue;
            last = jmax(1u, now);
            const auto& r = map->regions[(size_t)index];
            // A new note cannot start without its first piece. The rest can wait its turn.
            jobs.push_front({index, r.fileStart + (int64)r.offset * r.channels * r.bytes});
            ++urgent;
        }
        fifo.finishedRead(b + d);
        const bool heads = map->nextHead < map->regions.size();
        if (!jobs.empty() && (urgent > 0 || !heads || (headTurn = !headTurn))) {
            urgent = jmax(0, urgent - 1);
            // Take turns so that every note of a chord stays ahead of playback.
            auto job = jobs.front();
            jobs.pop_front();
            const auto& r = map->regions[(size_t)job.region];
            const int64 end = r.fileStart + (int64)r.frames * r.channels * r.bytes;
            const int size = (int)jmin((int64)piece, end - job.position);
            if (read(r.bank, job.position, size, scratch) && hold(r, job.position, size)) {
                arrived(job.region, job.position + size);
                if (job.position + size < end) jobs.push_back({job.region, job.position + size});
            } else retrySoon(job.region, now);
            return true;
        }
        if (heads) {
            const int index = (int)map->nextHead++;
            const auto& r = map->regions[(size_t)index];
            const int64 frames = headFrames(r);
            int64 position = r.fileStart + (int64)r.offset * r.channels * r.bytes;
            for (int64 left = frames * r.channels * r.bytes; left > 0; left -= piece, position += piece) {
                const int size = (int)jmin((int64)piece, left);
                if (!read(r.bank, position, size, scratch) || !hold(r, position, size)) { retrySoon(index, now); break; }
                arrived(index, position + size);
            }
            if (map->nextHead == map->regions.size()) {
                map->renewedAt = now;
                map->headsDone.store(true, std::memory_order_release);
            }
            return true;
        }
        if (map->nextRenewal < map->regions.size()) {
            const auto& r = map->regions[map->nextRenewal];
            const int64 held = jmin(headFrames(r), (int64)map->ready[map->nextRenewal++] - r.offset) * r.channels * r.bytes;
            if (held > 0 && !hold(r, r.fileStart + (int64)r.offset * r.channels * r.bytes, (int)held)) map->nextRenewal = SIZE_MAX;
            return true;
        }
        if (now - map->renewedAt >= renewal && now - map->renewedAt < 0x80000000u) {
            map->renewedAt = now;
            map->nextRenewal = 0;
            return true;
        }
        return false;
    }
    int64 bytesRead = 0, bytesHeld = 0;
    // Regions already marked as read must be finished while another track shares them.
    bool finished() const { return closed && (jobs.empty() || map.use_count() == 1); }

  private:
    // Plain file reads fill the same system cache as the mapping, and unlike
    // touching mapped pages they report a damaged file instead of crashing. So read first, then hold.
    bool read(int bank, int64 position, int size, HeapBlock<char>& scratch) {
        auto& file = files[bank];
        if (!file) file = std::make_unique<FileInputStream>(folder.getChildFile(bankName(library, bank)));
        const int got = size > 0 && file->openedOk() && file->setPosition(position) ? file->read(scratch.get(), size) : 0;
        bytesRead += jmax(0, got);
        if (size > 0 && got == size) return true;
        files.erase(bank); // A stream keeps its error. The next attempt opens the file again.
        return false;
    }
    // A drive that failed once may work again. Waiting notes repeat their hints.
    void retrySoon(int region, uint32 now) { map->readAt[(size_t)region] = jmax(1u, now - fresh + 1000); }
    // The system may drop pages that were only read, within seconds, and the next note then
    // waits for the disk after all: 35 ms on a laptop whose SSD sleeps on battery power.
    // Pages touched through the mapping belong to this process until memory runs short, so
    // the heads are touched again now and then. A drive that was unplugged and came back
    // leaves a dead mapping, where a plain access would end the program. Ask the system first.
    bool hold(const Region& r, int64 position, int size) {
        static const int page = jmax(4096, SystemStats::getPageSize());
        const auto* from = r.data + (position - r.fileStart);
        for (int64 i = 0; i < (int64)size + page - 1; i += page) {
            const auto* at = from + jmin(i, (int64)size - 1);
            if (!reachable(at)) return false;
            (void)*static_cast<const volatile uint8*>(at);
        }
        bytesHeld += size;
        return true;
    }
    static bool reachable(const uint8* address) {
        uint8 byte = 0;
       #if JUCE_WINDOWS
        size_t got = 0;
        return ReadProcessMemory((void*)(intptr_t)-1, address, &byte, 1, &got) != 0 && got == 1;
       #elif JUCE_MAC
        mach_vm_size_t got = 0;
        return mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)address, 1, (mach_vm_address_t)&byte, &got) == KERN_SUCCESS && got == 1;
       #else
        ignoreUnused(address, byte);
        return true;
       #endif
    }
    static int64 headFrames(const Region& r) { return jmin((int64)(r.frames - r.offset), (int64)(r.sourceRate * headSeconds)); }
    // Both kinds of reads run from the region's first frame without gaps, on one thread.
    void arrived(int index, int64 end) {
        const auto& r = map->regions[(size_t)index];
        auto& frames = map->ready[(size_t)index];
        const int now = (int)((end - r.fileStart) / (r.channels * r.bytes));
        if (now > frames.load(std::memory_order_relaxed)) frames.store(now, std::memory_order_release);
    }
    struct Job { int region; int64 position; };
    const std::shared_ptr<const PatchMap> map;
    const String library;
    const File folder;
    AbstractFifo fifo{512};
    std::array<int, 512> slots{};
    std::deque<Job> jobs;
    int urgent = 0; // Jobs at the front whose first piece has not been read.
    bool headTurn = false;
    std::map<int, std::unique_ptr<FileInputStream>> files;
};

// One thread for all tracks. It exists only while a sample instrument is open.
class SampleReader final : private Thread {
  public:
    SampleReader() : Thread("Sample reader") { scratch.malloc(SampleFeed::piece); startThread(); }
    ~SampleReader() override { stopThread(-1); }
    void add(std::shared_ptr<SampleFeed> feed) {
        const ScopedLock lock(guard);
        added.push_back(std::move(feed));
    }

  private:
    void run() override {
        std::vector<std::shared_ptr<SampleFeed>> feeds;
        while (!threadShouldExit()) {
            {
                const ScopedLock lock(guard);
                for (auto& feed : added) feeds.push_back(std::move(feed));
                added.clear();
            }
            std::erase_if(feeds, [](const auto& feed) { return feed->finished(); });
            bool busy = false;
            for (auto& feed : feeds) busy |= feed->step(scratch, Time::getMillisecondCounter());
            if (!busy) wait(20);
        }
    }
    CriticalSection guard;
    std::vector<std::shared_ptr<SampleFeed>> added;
    HeapBlock<char> scratch;
};

class SampleProcessor final : public AudioProcessor {
  public:
    static bool verifyActivity();
    static bool verifyReading(const File& folder);
    static bool verifyHeld(const File& folder);
    static bool verifyLateData();
    static std::unique_ptr<AudioProcessor> makeUnread(std::function<void()>& arrive);
    bool headsReady() const noexcept { return !feed || isNonRealtime() || map->headsDone.load(std::memory_order_acquire); }
    static std::atomic<unsigned> gaps;
    ~SampleProcessor() override { if (feed) feed->closed = true; }
    explicit SampleProcessor(const String& id)
        : AudioProcessor(BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true)),
          library(id), trim(id == "salamander" ? .65f : .32f) {}

    bool load(const Library& source,const var& patch,int selectedSwitch) {
        map=compiledPatch(source,library,patch);
        if(!map)return false;
        defaultSwitch=isPositiveAndBelow(selectedSwitch,128) && map->switches[(size_t)selectedSwitch]
                        ?selectedSwitch:map->defaultSwitch;
        feed=std::make_shared<SampleFeed>(map,library,source.info.folder);
        reader.emplace();(*reader)->add(feed);
        return true;
    }

    void prepareToPlay(double rate, int) override {
        sampleRate = rate;
        reset();
    }
    void releaseResources() override { reset(); }
    void reset() override {
        voices.fill({});
        fading.fill({});fadeMask=0;
        active.fill(0);
        keys.fill({});
        counter = 0;
        pedal = 0;
        pedalHits.fill(0);
        currentSwitch = defaultSwitch;
        bend = 1;
        random.setSeed(0x527a3c13);
    }

    void processBlock(AudioBuffer<float>& out, MidiBuffer& midi) override {
        out.clear();
        int cursor = 0;
        auto render = [&](int end) {
            if (end <= cursor)
                return;
            if(active[0]||active[1]||active[2]||fadeMask){
                auto* left = out.getWritePointer(0, cursor);
                auto* right = out.getWritePointer(1, cursor);
                forEachVoice([&](Voice& v,size_t index){
                    renderVoice(v,left,right,end-cursor);
                    if(!v.region)active[index/64]&=~(uint64_t(1)<<(index%64));
                });
                for(auto bits=fadeMask;bits;bits&=bits-1){
                    const auto slot=std::countr_zero(bits);
                    auto& v=fading[(size_t)slot];
                    renderVoice(v,left,right,end-cursor);
                    if(!v.region)fadeMask&=~(1u<<slot);
                }
            }
            // Even when all attack samples have ended, the held key's release
            // sample must still use the real duration since the original press.
            counter += (uint64)(end - cursor);
            cursor = end;
        };
        notePan::Next balance;
        for (const auto event : midi) {
            render(jlimit(0, out.getNumSamples(), event.samplePosition));
            const auto m = event.getMessage();
            if (balance.marker(m,event.samplePosition))continue;
            if (m.isAllSoundOff())
                reset();
            else if (m.isAllNotesOff()) {
                for (int key = 0; key < 128; ++key)
                    if (keys[(size_t)key].down > 0 || keys[(size_t)key].held)
                        finishKey(key);
                pedal = 0;
            } else if (m.isNoteOn())
                press(m.getNoteNumber(), m.getVelocity(), balance.take(m.getNoteNumber(),event.samplePosition));
            else if (m.isNoteOff()) {
                const int key = m.getNoteNumber();
                auto& state = keys[(size_t)key];
                if (state.down > 0 && --state.down == 0) {
                    state.held = pedal >= 64;
                    if (!state.held)
                        finishKey(key);
                }
            } else if (m.isControllerOfType(64))
                setPedal(m.getControllerValue());
            else if (m.isPitchWheel())
                bend = std::exp2((m.getPitchWheelValue() - 8192) / (8192. * 6.));
        }
        render(out.getNumSamples());
    }

    const String getName() const override { return sampleLibraryName(library); }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 30; }
    bool hasEditor() const override { return false; }
    AudioProcessorEditor* createEditor() override { return nullptr; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    void getStateInformation(MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

  private:
    struct Key {
        int down = 0, velocity = 0, articulation = -1;
        float pan=0;
        bool held = false;
        uint64 started = 0;
        unsigned hits = 0;
    };
    String library;
    float trim;
    double sampleRate = 48000, bend = 1;
    uint64 counter = 0;
    int pedal = 0, defaultSwitch = -1, currentSwitch = -1;
    std::array<unsigned, 2> pedalHits{};
    Random random{0x527a3c13};
    std::shared_ptr<const PatchMap> map;
    std::shared_ptr<SampleFeed> feed;
    std::optional<SharedResourcePointer<SampleReader>> reader;
    // Offline rendering waits for the disk. Live playback must not.
    void renderVoice(Voice& v,float* left,float* right,int count){
        if(!feed||isNonRealtime()){v.render(left,right,count,bend);return;}
        const auto& region=*v.region;
        if(v.renderReady(left,right,count,bend,map->ready[(size_t)(&region-map->regions.data())].load(std::memory_order_acquire),sampleRate))
            gaps.fetch_add(1,std::memory_order_relaxed);
        if(v.region&&v.holding)feed->play(region); // The first hint may have been lost.
    }
    std::array<Key, 128> keys{};
    std::array<Voice, 192> voices{};
    // A bit remains set through attack, sustain and the complete release tail.
    // Visit slots in the original ascending order, including after voice steals.
    std::array<uint64_t,3> active{};
    template<class Fn> void forEachVoice(Fn&& fn){
        for(size_t word=0;word<active.size();++word)
            for(auto bits=active[word];bits;bits&=bits-1){
                const size_t slot=word*64+std::countr_zero(bits);
                fn(voices[slot],slot);
            }
    }
    // Only consulted when all normal slots are busy. A bounded 2 ms
    // release keeps the stolen waveform from jumping abruptly to zero.
    std::array<Voice,16> fading{};
    unsigned fadeMask=0;
    Voice& acquire(){
        for(size_t word=0;word<active.size();++word){
            const auto freeBits=~active[word];
            if(!freeBits)continue;
            const int bit=std::countr_zero(freeBits);
            active[word]|=uint64_t(1)<<bit;
            return voices[word*64+bit];
        }
        // Prefer release and pedal tails. Protect fresh attacks and use
        // age only to break ties between equally loud sustained voices.
        const auto rank=[&](const Voice& v){
            const int priority=v.released?0:v.region->releaseTrigger||v.key<0?1:
                keys[(size_t)v.key].held?2:v.attackStep>0?4:3;
            return std::tuple{priority,v.gain*(v.attackStep>0&&!v.released?1.f:v.envelope),v.started};
        };
        auto* selected=&voices.front();
        auto best=rank(*selected);
        for(auto& v:voices)if(auto candidate=rank(v);candidate<best){best=candidate;selected=&v;}
        if(selected->envelope>0 && fadeMask!=0xffffu){
            const auto slot=std::countr_zero(~fadeMask);
            fadeMask|=1u<<slot;
            auto& tail=fading[(size_t)slot];tail=*selected;
            tail.stop(.002,sampleRate);
        }
        return *selected;
    }

    void press(int key, int velocity, float pan) {
        if (map->switches[(size_t)key]) {
            currentSwitch = key;
            return;
        }
        auto& state = keys[(size_t)key];
        ++state.down;
        state.started = counter;
        state.held = false;
        state.velocity = velocity;
        state.pan = pan;
        state.articulation = currentSwitch;
        const float chance = random.nextFloat();
        for (auto* r : map->byKey[(size_t)key])
            if (!r->releaseTrigger)
                trigger(*r, key, velocity, state.hits, chance, currentSwitch, 0.);
        ++state.hits;
    }

    void finishKey(int key) {
        auto& state = keys[(size_t)key];
        state.down = 0;
        state.held = false;
        forEachVoice([&](Voice& voice,size_t){
            if (voice.key == key && !voice.released && !voice.region->releaseTrigger)
                voice.stop(voice.region->release, sampleRate);
        });
        const float chance = random.nextFloat();
        for (auto* r : map->byKey[(size_t)key])
            if (r->releaseTrigger)
                trigger(*r, key, state.velocity, state.hits - 1, chance, state.articulation,
                        (double)(counter - state.started) / sampleRate);
    }

    void setPedal(int value) {
        const int old = pedal;
        pedal = value;
        if (old >= 64 && value < 64)
            for (int key = 0; key < 128; ++key)
                if (keys[(size_t)key].held)
                    finishKey(key);
        if ((old >= 64) == (value >= 64))
            return;
        auto& hits = pedalHits[value >= 64 ? 1 : 0];
        const float chance = random.nextFloat();
        for (auto* r : map->pedalRegions)
            if (value >= r->pedalOn && value <= r->pedalEnd)
                trigger(*r, -1, 127, hits, chance, currentSwitch, 0.);
        ++hits;
    }

    void trigger(const Region& r, int key, int velocity, unsigned hits, float chance, int articulation, double age) {
        if ((r.articulation != -1 && r.articulation != articulation) ||
            velocity < r.lowVelocity || velocity > r.highVelocity ||
            pedal < r.lowPedal || pedal > r.highPedal ||
            hits % (unsigned)r.sequence != (unsigned)(r.position - 1) ||
            chance < r.randomLow || chance >= r.randomHigh)
            return;
        const auto level = trim * r.volume(velocity) * Decibels::decibelsToGain((float)(-age * r.releaseDecay));
        if (level <= 0)
            return;
        if (r.group > 0)
            forEachVoice([&](Voice& voice,size_t){
                if(voice.region->offBy==r.group)voice.stop(.01,sampleRate);
            });
        auto& voice=acquire();
        voice = {};
        voice.region = &r;
        if (feed) feed->play(r);
        voice.key = key;
        voice.started = counter;
        voice.position = r.offset;
        const double cents = key < 0 ? 0 : (key - r.centre) * r.keyTrack + r.tune;
        voice.increment = (r.sourceRate / sampleRate) * std::exp2(cents / 1200.);
        voice.gain = level;
        // Keep stereo recordings intact at centre. Each attack, layer and
        // release sample retains its own balance for the rest of its life.
        if(key>=0){
            const float pan=keys[(size_t)key].pan;
            voice.leftGain=std::sqrt(1.f-pan);
            voice.rightGain=std::sqrt(1.f+pan);
        }
        voice.attackStep = (float)(1. / jmax(1., sampleRate * r.attack));
        voice.decayFactor = (float)std::exp(-9.21 / jmax(1., sampleRate * r.decay));
    }
};
// A constant in-memory impulse bed exercises the three occupancy words,
// stealing, idle clock advancement, sustain, reset and mid-block retrigger.
bool SampleProcessor::verifyActivity(){
    SampleProcessor p("vcsl");
    constexpr int frames=1024, n=64;
    std::array<uint8,frames*2> data{};
    for(int i=0;i<frames;++i)data[i*2+1]=1;
    auto fixture=std::make_shared<PatchMap>();p.map=fixture;
    auto& r=fixture->regions.emplace_back();
    r.sourceRate=48000;r.frames=frames;r.channels=1;r.bytes=2;
    r.data=data.data();r.low=r.high=r.centre=60;r.release=.001f;
    fixture->byKey[60].push_back(&r);
    p.prepareToPlay(48000,n);
    AudioBuffer<float> out(2,n);MidiBuffer midi;
    out.setSample(0,0,1);
    p.processBlock(out,midi);
    if(p.counter!=n||out.getMagnitude(0,n)!=0)return false;
    midi.addEvent(MidiMessage::controllerEvent(1,64,127),0);
    for(int i=0;i<193;++i)midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),12);
    p.processBlock(out,midi);
    for(auto word:p.active)if(std::popcount(word)!=64)return false;
    p.voices[97].released=true;p.voices[97].envelope=.04f;
    p.voices[62].released=true;p.voices[62].envelope=.2f;
    if(&p.acquire()!=&p.voices[97]||p.fadeMask!=1)return false;
    p.voices[62].released=p.voices[97].released=false;
    p.voices[62].envelope=p.voices[97].envelope=1;
    if(out.getMagnitude(0,12)!=0||std::abs(out.getSample(0,12)-192*.32f/128.f)>1.e-5f)return false;
    midi.clear();
    for(int i=0;i<193;++i)midi.addEvent(MidiMessage::noteOff(1,60),3);
    p.processBlock(out,midi);
    if(!p.keys[60].held||out.getSample(0,n-1)<=0)return false;
    midi.clear();midi.addEvent(MidiMessage::controllerEvent(1,64,0),8);
    p.processBlock(out,midi);
    if(p.keys[60].held||out.getSample(0,10)<=0)return false;
    midi.clear();p.processBlock(out,midi);
    for(auto word:p.active)if(word)return false;
    midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),13);
    midi.addEvent(MidiMessage::allSoundOff(1),41);
    midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),57);
    p.processBlock(out,midi);
    return out.getMagnitude(0,13)==0&&out.getSample(0,13)>0&&out.getMagnitude(41,16)==0&&
           out.getSample(0,57)>0&&p.active[0]==1&&p.active[1]==0&&p.active[2]==0;
}
std::atomic<unsigned> SampleProcessor::gaps{0};
// Live playback beside a reader that is late, stuck or gone. Frames that have not
// been read hold a loud value, so a single one of them in the output shows up.
bool SampleProcessor::verifyLateData(){
    constexpr int frames=48000,n=64;
    std::vector<int16> data((size_t)frames,int16(32767));
    auto map=std::make_shared<PatchMap>();
    auto& r=map->regions.emplace_back();
    r.sourceRate=48000;r.frames=frames;r.channels=1;r.bytes=2;r.low=r.high=r.centre=60;
    r.data=reinterpret_cast<const uint8*>(data.data());
    map->byKey[60].push_back(&r);map->track();
    // The played part is a slow ramp, so a jump or a wrong position is visible as well.
    auto deliver=[&](int from,int to){
        for(int i=from;i<to;++i)data[(size_t)i]=(int16)ByteOrder::swapIfBigEndian((uint16)(4000+i/8));
        map->ready[0].store(to,std::memory_order_release);
    };
    const auto before=gaps.load();
    SampleProcessor p("vcsl");p.map=map;p.feed=std::make_shared<SampleFeed>(map,"none",File());
    p.prepareToPlay(48000,n);
    const float scale=.32f/32768.f;
    AudioBuffer<float> out(2,n);MidiBuffer midi;float last=0,jump=0,peak=0;
    auto run=[&](int blocks){
        for(;blocks>0;--blocks){
            p.processBlock(out,midi);midi.clear();
            for(int i=0;i<n;++i){const float v=out.getSample(0,i);jump=jmax(jump,std::abs(v-last));peak=jmax(peak,v);last=v;}
        }
    };
    midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),0);
    run(8);                                                        // nothing has been read
    if(peak!=0||gaps!=before+1||!p.voices[0].region)return false;
    deliver(0,8000);p.processBlock(out,midi);                      // starts at its first frame
    if(std::abs(out.getSample(0,0)-4000*scale)>1.e-6f||std::abs(out.getSample(0,n-1)-(4000+(n-1)/8.f)*scale)>1.e-4f)return false;
    last=out.getSample(0,n-1);jump=peak=0;
    run(150);                                                      // runs out of data and waits
    const auto position=p.voices[0].position;
    if(last!=0||position>7999||position<7800||peak>5100*scale||jump>5100*scale/32||gaps!=before+1)return false;
    run(3);if(p.voices[0].position!=position)return false;
    deliver(8000,frames);jump=peak=0;run(4);                       // continues where it stopped
    if(peak<4900*scale||jump>5300*scale/32||p.voices[0].position<=position)return false;
    p.reset();map->ready[0]=0;midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),0);
    run(1);const auto waiting=p.voices[0].region;run(250);         // never comes: give up
    if(!waiting||p.voices[0].region||p.active[0]!=0||gaps!=before+2)return false;
    p.reset();r.release=2;                                         // released before its data arrives
    midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),0);run(4);
    midi.addEvent(MidiMessage::noteOff(1,60),0);run(4);peak=0;
    map->ready[0]=frames;run(2);
    if(peak<3000*scale||gaps!=before+3)return false;
    r.release=.1f;
    p.setNonRealtime(true);p.reset();midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),0);
    p.processBlock(out,midi);                                      // offline ignores the feed
    if(out.getSample(0,0)<=0||gaps!=before+3)return false;
    midi.clear();
    p.setNonRealtime(false);map->ready[0]=frames;p.reset();        // complete data: same output
    AudioBuffer<float> live(2,n);midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),0);p.processBlock(live,midi);
    for(int i=0;i<n;++i)if(live.getSample(0,i)!=out.getSample(0,i))return false;
    return true;
}
std::unique_ptr<AudioProcessor> SampleProcessor::makeUnread(std::function<void()>& arrive){
    struct Sound:PatchMap{std::vector<int16> data=std::vector<int16>(96000,int16(8000));};
    auto map=std::make_shared<Sound>();
    auto& r=map->regions.emplace_back();
    r.sourceRate=48000;r.frames=(int)map->data.size();r.channels=1;r.bytes=2;r.low=r.high=r.centre=60;
    r.data=reinterpret_cast<const uint8*>(map->data.data());
    map->byKey[60].push_back(&r);map->track();
    auto p=std::make_unique<SampleProcessor>("vcsl");
    p->map=map;p->feed=std::make_shared<SampleFeed>(map,"none",File());
    arrive=[map]{map->ready[0]=map->regions[0].frames;map->headsDone=true;};
    return p;
}
// Uses a small generated bank, so it also runs where the real libraries are absent.
bool SampleProcessor::verifyReading(const File& folder){
    constexpr int rate=48000,frames=rate*3,size=frames*2;
    const int64 head=(int64)(rate*SampleFeed::headSeconds)*2;
    HeapBlock<char> scratch(SampleFeed::piece),pcm(size,true);
    const auto file=folder.getChildFile(bankName("feed-check",0));
    if(!file.replaceWithData(pcm,size))return false;
    auto make=[&](int regions){
        auto map=std::make_shared<PatchMap>();
        for(int i=0;i<regions;++i){
            auto& r=map->regions.emplace_back();
            r.frames=frames;r.channels=1;r.bytes=2;r.sourceRate=rate;r.low=r.high=r.centre=60+i;
            r.data=reinterpret_cast<const uint8*>(pcm.get());
        }
        for(auto& r:map->regions)map->byKey[(size_t)r.low].push_back(&r);
        map->track();
        return map;
    };
    auto drain=[&](SampleFeed& f,uint32 now){int steps=0;while(f.step(scratch,now)&&++steps<10000){}return steps<10000;};
    const auto map=make(2);
    SampleProcessor p("vcsl");p.map=map;p.feed=std::make_shared<SampleFeed>(map,"feed-check",folder);
    p.prepareToPlay(rate,64);
    auto& f=*p.feed;
    if(!drain(f,1000)||f.bytesRead!=2*head||f.bytesHeld!=2*head)return false; // every head, once
    AudioBuffer<float> out(2,64);MidiBuffer midi;
    midi.addEvent(MidiMessage::noteOn(1,60,(uint8)100),0);
    p.processBlock(out,midi);
    if(!drain(f,1000)||f.bytesRead!=2*head+size||f.bytesHeld!=f.bytesRead)return false; // the played region, whole
    p.processBlock(out,midi);
    if(!drain(f,2000)||f.bytesRead!=2*head+size)return false;     // still fresh
    if(!drain(f,1000+SampleFeed::renewal)||f.bytesRead!=2*head+size||f.bytesHeld!=4*head+size)return false; // idle: hold the heads again
    if(!drain(f,2000+SampleFeed::renewal)||f.bytesHeld!=4*head+size)return false;
    p.processBlock(out,midi);
    if(!drain(f,1000+SampleFeed::fresh)||f.bytesRead!=2*head+2*size)return false;
    for(int i=0;i<2000;++i)f.play(map->regions[1]);                // overflow is harmless
    if(!drain(f,1000)||f.bytesRead!=2*head+3*size)return false;
    const auto shared=make(1);                                    // closed halfway, patch still in use
    SampleFeed closing(shared,"feed-check",folder);
    closing.play(shared->regions[0]);closing.step(scratch,1000);closing.closed=true;
    if(closing.finished()||!drain(closing,1000)||!closing.finished())return false;
    if(!file.replaceWithData(pcm,1000))return false;              // truncated and missing files
    SampleFeed second(map,"feed-check",folder);                   // another track, same patch
    if(!drain(second,1000)||second.bytesRead!=0)return false;
    const auto bad=make(2),gone=make(2);
    SampleFeed damaged(bad,"feed-check",folder),missing(gone,"feed-none",folder);
    damaged.play(bad->regions[0]);missing.play(gone->regions[0]);
    if(!drain(damaged,1000)||!drain(missing,1000)||damaged.bytesRead>3000||missing.bytesRead!=0)return false;
    if(!file.replaceWithData(pcm,size))return false;              // the drive is back
    damaged.play(bad->regions[0]);
    if(!drain(damaged,1500)||bad->ready[0]>=frames)return false;  // not at once
    damaged.play(bad->regions[0]);
    return drain(damaged,2500)&&bad->ready[0]==frames&&file.deleteFile()&&verifyHeld(folder);
}
// What has been read must be mapped into this process before a note may use it.
bool SampleProcessor::verifyHeld(const File& folder){
    constexpr int frames=48000*3,size=frames*2;
    const auto file=folder.getChildFile(bankName("held-check",0));
    if(!file.replaceWithData(HeapBlock<char>(size,true),size))return false;
    bool good=true;
    {
        MemoryMappedFile bank(file,MemoryMappedFile::readOnly);
        if(!bank.getData())return false;
        auto map=std::make_shared<PatchMap>();
        auto& r=map->regions.emplace_back();
        r.frames=frames;r.channels=1;r.bytes=2;r.sourceRate=48000;r.data=static_cast<const uint8*>(bank.getData());
        map->track();
        HeapBlock<char> scratch(SampleFeed::piece);
        SampleFeed f(map,"held-check",folder);f.play(r);
        while(f.step(scratch,1000)){}
        good=map->ready[0]==frames;
       #if JUCE_WINDOWS
        struct Page{const void* address;size_t flags;};
        using Query=int(__stdcall*)(void*,void*,unsigned long);
        DynamicLibrary system("kernel32.dll");
        const auto query=(Query)system.getFunction("K32QueryWorkingSetEx");
        for(int at=0;good&&query&&at<size;at+=4096){
            Page page{r.data+at,0};
            good=query((void*)(intptr_t)-1,&page,sizeof(page))!=0&&(page.flags&1)!=0;
        }
       #endif
        // A mapping that has gone bad must neither crash nor count as read.
        auto dead=std::make_shared<PatchMap>();
        dead->regions.push_back(r);dead->regions[0].data=reinterpret_cast<const uint8*>((intptr_t)4096);
        dead->regions[0].frames=8192;dead->track();
        SampleFeed g(dead,"held-check",folder);g.play(dead->regions[0]);
        while(g.step(scratch,1000)){}
        good=good&&g.bytesRead>0&&g.bytesHeld==0&&dead->ready[0]==0&&dead->headsDone;
    }
    return file.deleteFile()&&good;
}
} // namespace

// Tiny banks with the release catalog dimensions exercise path migration,
// independently damaged packs and cache changes even in a bank-free build.
bool verifyLibraryFolders21(const File& testOutput){
    auto& r=registry();
    const ScopedLock writer(r.writer);
    struct Restore {
        Registry& r;
        File root;
        std::shared_ptr<const Catalog> catalog;
        ~Restore(){
            r.testRoot=root;
            const ScopedLock lock(r.reader);
            r.current=std::move(catalog);
        }
    } restore{r,r.testRoot,r.current};
    const auto root=testOutput.getChildFile("library-check-"+Uuid().toString());
    if(root.exists()||root.isSymbolicLink()||root.createDirectory().failed())return false;
    setSampleTestRoot21(root);
    auto write=[](const File& folder,const String& only,int key){
        if(folder.createDirectory().failed())return false;
        auto json=var(new DynamicObject());
        for(auto id:libraryIds){
            if(only.isNotEmpty()&&only!=id)continue;
            const int count=String(id)=="vcsl"?183:String(id)=="salamander"?2:75;
            const int banks=String(id)=="vcsl"?12:String(id)=="salamander"?3:5;
            const uint8 data[]{0,(uint8)key,0,0};
            for(int n=0;n<banks;++n)
                if(!folder.getChildFile(bankName(id,n)).replaceWithData(data,sizeof(data)))return false;
            Array<var> patches;
            for(int i=0;i<count;++i){
                auto patch=var(new DynamicObject()),region=var(new DynamicObject());
                auto* item=region.getDynamicObject();
                item->setProperty("bank",i%banks);
                item->setProperty("start",0);
                item->setProperty("frames",2);
                item->setProperty("rate",44100);
                item->setProperty("channels",1);
                item->setProperty("bits",16);
                item->setProperty("lokey",key);
                item->setProperty("hikey",key);
                patch.getDynamicObject()->setProperty("id",String(i));
                Array<var> regions{region};
                if(i+count<banks){
                    auto extra=region.clone();
                    extra.getDynamicObject()->setProperty("bank",i+count);
                    regions.add(extra);
                }
                patch.getDynamicObject()->setProperty("regions",regions);
                patches.add(patch);
            }
            json.getDynamicObject()->setProperty(id,patches);
        }
        return folder.getChildFile("catalog.json").replaceWithText(JSON::toString(json,true));
    };
    const auto base=defaultSamples21(),vcsl=base.getChildFile("vcsl"),piano=base.getChildFile("salamander");
    const auto legacy=root.getChildFile("legacy"),external=root.getChildFile(String::fromUTF8("외부 악기"));
    const auto counts=[](int v,int p,int o){
        return samplePatches("vcsl").size()==v&&samplePatches("salamander").size()==p&&samplePatches("vsco2").size()==o;
    };
    if(!counts(0,0,0)||!write(vcsl,"vcsl",60))return false;
    refreshSamples21();
    if(!counts(183,0,0)||!write(piano,"salamander",61))return false;
    refreshSamples21();
    if(!counts(183,2,0)||!write(external,"vsco2",62)||!linkSamples21(external))return false;
    if(!counts(183,2,75)||activeSamples21("vcsl")!=vcsl||!linkedSamples21("vsco2"))return false;
    const auto bad=piano.getChildFile("salamander-2.pcm");
    if(!bad.replaceWithData("x",1))return false;
    refreshSamples21();
    if(!counts(183,0,75)||!sampleInfo21("salamander").damaged||inspectBanks21(base).banks!=12)return false;
    const auto revision=sampleSources21();
    if(linkSamples21(piano,"salamander")||sampleSources21()!=revision||activeSamples21("vsco2")!=external)return false;
    // Simulate a user of a previous release with one custom combined folder.
    if(!write(legacy,{},64)||inspectBanks21(legacy).patches!=260||
       !root.getChildFile("sample-paths.json").deleteFile()||
       !root.getChildFile("sample-path.txt").replaceWithText(legacy.getFullPathName()))return false;
    refreshSamples21();
    if(!counts(183,2,75)||!sampleMappedKeys("vcsl","0").test(64)||!linkSamples21(external,"vsco2"))return false;
    const auto original=assumeSamplesRead("vcsl","0");
    if(!original||!linkSamples21(vcsl,"vcsl")||activeSamples21("salamander")!=legacy||
       activeSamples21("vsco2")!=external||!sampleMappedKeys("vcsl","0").test(60))return false;
    const auto changed=assumeSamplesRead("vcsl","0");
    if(!changed||changed==original||!legacy.getChildFile("salamander-1.pcm").deleteFile())return false;
    refreshSamples21();
    if(!counts(183,0,75)||!write(piano,"salamander",65)||!linkSamples21(piano,"salamander")||
       !counts(183,2,75)||linkedSamples21("salamander")||activeSamples21("vsco2")!=external)return false;
    return linkSamples21({})&&!linkedSamples21()&&counts(183,2,0);
}

bool verifySampleVoices12(){return SampleProcessor::verifyActivity();}
bool verifySampleReading(const File& folder){return SampleProcessor::verifyReading(folder);}
bool verifyLateSamples(){return SampleProcessor::verifyLateData();}
std::unique_ptr<AudioProcessor> makeUnreadSampler(std::function<void()>& arrive){return SampleProcessor::makeUnread(arrive);}
unsigned sampleGaps() noexcept{return SampleProcessor::gaps.load(std::memory_order_relaxed);}
std::shared_ptr<const void> assumeSamplesRead(const String& instrument,const String& patch){
    const auto source=libraryFor(instrument);
    const auto* entry=source?source->find(patch):nullptr;
    const auto map=entry?compiledPatch(*source,instrument,entry->item):nullptr;
    if(map){
        for(size_t i=0;i<map->regions.size();++i)map->ready[i]=map->regions[i].frames;
        map->headsDone=true;
    }
    return map;
}
bool sampleHeadsReady(const AudioProcessor* p) noexcept{
    auto* sampler=dynamic_cast<const SampleProcessor*>(p);
    return !sampler||sampler->headsReady();
}

bool isSampleLibrary(const String& instrument) {
    return instrument == "salamander" || instrument == "vcsl" || instrument == "vsco2";
}
String sampleLibraryName(const String& instrument) {
    if (instrument == "salamander")
        return "Salamander Grand Piano";
    if (instrument == "vcsl")
        return String::fromUTF8("VCSL · Versilian Community Sample Library");
    if (instrument == "vsco2")
        return "VSCO 2 Community Edition";
    return {};
}
StringArray samplePatches(const String& instrument) {
    const auto library = libraryFor(instrument);
    return library ? library->ids : StringArray{};
}
String samplePatchName(const String& id, const String& patch) {
    const auto name = findPatch(id, patch)["name"].toString();
    return name.isNotEmpty() ? name : instrumentName(id);
}
String samplePatchGroup(const String& id, const String& patch) {
    return findPatch(id, patch)["group"].toString();
}
Range<int> sampleNoteRange(const String& id, const String& patch) {
    const auto item = findPatch(id, patch);
    return item.isObject() ? Range<int>((int)item["low"], (int)item["high"] + 1) : Range<int>{};
}
std::bitset<128> sampleMappedKeys(const String& id, const String& patch) {
    const auto source=libraryFor(id);
    const auto* entry=source?source->find(patch):nullptr;
    return entry?entry->keys:std::bitset<128>{};
}
float sampleGain25(const String& id,const String& patch) {
    static const std::map<String,float> db=[]{
        static constexpr struct {const char* id;float delta;} values[] {
#include "SampleLevels25.inc"
        };
        std::map<String,float> out;
        for(const auto& v:values)out.emplace(String::fromUTF8(v.id),v.delta);
        return out;
    }();
    const auto key=id+"|"+(patch.isEmpty()?findPatch(id,patch)["id"].toString():patch);
    auto it=db.find(key);
    return it==db.end()?.7f:.7f*Decibels::decibelsToGain(it->second);
}
int sampleDefaultSwitch(const String& id, const String& patch) {
    return (int)findPatch(id, patch).getProperty("defaultSwitch", -1);
}
int samplePreviewNote(const String& id, const String& patch, int keyswitch, int velocity) {
    const auto item = findPatch(id, patch);
    const int centre = item.getProperty("preview", 60);
    if (keyswitch < 0)
        keyswitch = item.getProperty("defaultSwitch", -1);
    int nearest = centre, distance = 128;
    if (const auto* regions = item["regions"].getArray()) {
        for (const auto& r : *regions) {
            if ((bool)r["release"] || r.hasProperty("on_locc64") || (int)r["locc64"] > 0 ||
                (int)r.getProperty("sw_last", keyswitch) != keyswitch ||
                (int)r.getProperty("lovel", 0) > velocity || (int)r.getProperty("hivel", 127) < velocity ||
                (int)r.getProperty("xfin_lovel", -1) >= velocity ||
                (int)r.getProperty("xfout_hivel", 128) <= velocity)
                continue;
            const int key = jlimit((int)r["lokey"], (int)r["hikey"], centre);
            if (std::abs(key - centre) < distance) {
                nearest = key;
                distance = std::abs(key - centre);
            }
        }
    }
    return nearest;
}
std::map<int, String> sampleSwitchMap(const String& id, const String& patch) {
    std::map<int, String> result;
    const auto item = findPatch(id, patch);
    if (auto* switches = item["switches"].getDynamicObject())
        for (const auto& entry : switches->getProperties())
            result.emplace(entry.name.toString().getIntValue(), entry.value.toString());
    return result;
}
std::unique_ptr<AudioProcessor> makeSampleInstrument(const Track& t, String& error) {
    const auto source=libraryFor(t.instrument);
    const auto* entry=source?source->find(t.samplePatch):nullptr;
    auto processor = std::make_unique<SampleProcessor>(t.instrument);
    if (entry && processor->load(*source,entry->item,t.sampleSwitch))
        return processor;
    error = sampleLibraryName(t.instrument) + String::fromUTF8(" 음색을 열 수 없습니다. 창 → 소리 라이브러리에서 설치 상태를 확인하세요.");
    return {};
}
} // namespace hw
