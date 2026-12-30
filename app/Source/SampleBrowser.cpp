#include "SearchText.h"
#include "PixelIcons.h"
#include "EditorStyle21.h"
#include "SampleBrowser.h"
#include "Studio.h"
#include "Resample.h"
#include "SampleTags23.h"
#include <deque>
#include <filesystem>
#include <map>

namespace hw {
using namespace juce;
namespace samples {
String ko(const char* value) {return String::fromUTF8(value);}
constexpr int previewSeconds=15;
constexpr int binCount=1024;
constexpr size_t maxEntries=100000;
constexpr int64 pcmLimit=AudioAsset::fileLimit;

String normalise(String s) {return displayText(s).toLowerCase().removeCharacters(" -_./");}
bool audioName(const File& file){return file.hasFileExtension("wav;aif;aiff;flac;mp3;m4a");}
String clockText(double secs) {
    const int seconds=roundToInt(jlimit(0.,99999999.,secs)*10.);
    return String(seconds/600)+":"+String((seconds/10)%60).paddedLeft('0',2)+"."+String(seconds%10);
}
String extension(const File& file) {
    auto ext=file.getFileExtension().substring(1).toUpperCase();
    return ext=="AIF" ? String("AIFF") : ext;
}
struct Entry {
    File file;
    String title, location, format, terms;
    bool directory=false;
    int64 bytes=0;
    bool matches(const StringArray& query,const String& ext) const {
        if (ext.isNotEmpty() && !directory && ext!=format) return false;
        for (const auto& word:query) if (word.isNotEmpty() && !holdsText(terms,word)) return false;
        return true;
    }
};

Entry entry(const File& file,bool directory,const String& location,int64 bytes) {
    Entry e;
    e.file=file;
    e.title=displayText(file.getFileName());
    e.location=displayText(location);
    e.directory=directory;
    e.format=directory ? ko("폴더") : extension(file);
    e.terms=normalise(e.title+" "+e.location+" "+e.format);
    e.bytes=bytes;
    return e;
}

struct Favorites {
    std::map<String,bool> paths;
    bool read(const File& storage) {
        if (!storage.exists()) {paths.clear();return true;}
        if (storage.isSymbolicLink() || storage.getSize()>4*1024*1024) return false;
        auto data=JSON::parse(storage.loadFileAsString());
        const auto* items=data.getArray();
        if(!items || items->size()>4096) return false;
        std::map<String,bool> loaded;
        for (auto& item:*items) {
            if (!item.isObject() || !item["path"].isString() || !item["folder"].isBool()) return false;
            auto path=item["path"].toString();
            const bool folder=(bool)item["folder"];
            if (!File::isAbsolutePath(path) || (!folder && !audioName(File(path)))) return false;
            loaded[path]=folder;
        }
        paths=std::move(loaded);
        return true;
    }
    bool contains(const File& file) const {return paths.count(file.getFullPathName())!=0;}
    bool toggle(const File& storage,const File& file,bool directory) {
        if (file==File() || !read(storage)) return false;
        auto next=paths;
        if (!next.erase(file.getFullPathName())) next[file.getFullPathName()]=directory;
        if (next.size()>4096 || storage.getParentDirectory().createDirectory().failed()) return false;
        Array<var> items;
        for (auto& [path,folder]:next) {
            var row(new DynamicObject());
            row.getDynamicObject()->setProperty("path",path);
            row.getDynamicObject()->setProperty("folder",folder);
            items.add(row);
        }
        const auto json=JSON::toString(var(items),true);
        TemporaryFile tmp(storage);
        if (json.getNumBytesAsUTF8()>4*1024*1024 ||
            !tmp.getFile().replaceWithText(json) || !tmp.overwriteTargetFileWithTemporary()) return false;
        paths=std::move(next);
        return true;
    }
};

// Each task owns its result and cancellation state. Background threads never
// dereference a window, post UI callbacks or access the audio device.
template<class T> struct Job {
    std::atomic<bool> cancel{false},done{false};
    std::atomic<int> progress{0};
    String error;
    T result;
};
template<class T,class Function>
std::shared_ptr<Job<T>> launch(ThreadPool& pool,Function fn) {
    auto task=std::make_shared<Job<T>>();
    pool.addJob([task,fn=std::move(fn)]{
        if (!task->cancel) {
            try {fn(*task);}
            catch (...) {task->error=ko("파일을 처리할 수 없습니다. 경로와 형식을 확인하세요.");}
        }
        task->done=true;
    });
    return task;
}
template<class T> void cancel(std::shared_ptr<Job<T>>& task) {
    if (task) task->cancel=true;
    task.reset();
}

struct Index {
    std::vector<Entry> items;
    int skipped=0;
    bool limited=false;
};
namespace fs=std::filesystem;
fs::path native(const File& file) {
   #if JUCE_WINDOWS
    return fs::path(file.getFullPathName().toWideCharPointer());
   #else
    return fs::path(file.getFullPathName().toRawUTF8());
   #endif
}
File fromNative(const fs::path& path) {
   #if JUCE_WINDOWS
    return File(String(path.c_str()));
   #else
    return File(String::fromUTF8(path.c_str()));
   #endif
}

void scan(Job<Index>& job,const File& base,bool recursive) {
    auto& out=job.result;
    std::deque<File> pending{base};
    size_t subdirs=0;
    while(!pending.empty() && !job.cancel && !out.limited) {
        auto parent=pending.front();
        pending.pop_front();
        std::error_code ec;
        const auto path=native(parent);
        if (fs::is_symlink(path,ec) || !fs::is_directory(path,ec)) {
            if (parent==base) {job.error=ko("폴더를 열 수 없습니다. 위치와 접근 권한을 확인하세요.");return;}
            ++out.skipped;continue;
        }
        fs::directory_iterator it(path,ec);
        if (ec) {
            if (parent==base) {job.error=ko("폴더를 읽을 수 없습니다. 접근 권한을 확인하세요.");return;}
            ++out.skipped;continue;
        }
        const String rel=parent==base ? String() : parent.getRelativePathFrom(base);
        for (fs::directory_iterator end;it!=end;it.increment(ec)) {
            if(job.cancel)return;
            if(ec)break;
            std::error_code error;
            const auto file=fromNative(it->path());
            if (file.getFileName().startsWithChar('.') || it->is_symlink(error) || error) continue;
            const bool directory=it->is_directory(error);
            if(error){++out.skipped;continue;}
            if(directory) {
                if(file.hasFileExtension("app;vst3;component;bundle;photoslibrary;musiclibrary")) continue;
                if (recursive) {
                    if (++subdirs>32000) {out.limited=true;break;}
                    pending.push_back(file);
                }
                if(parent!=base) continue;
            } else if(!audioName(file) || !it->is_regular_file(error) || error) continue;
            auto size=directory ? int64(0) : (int64)it->file_size(error);
            if (error) {++out.skipped;continue;}
            out.items.push_back(entry(file,directory,rel,size));
            if ((out.items.size()&63u)==0) job.progress=(int)out.items.size();
            if(out.items.size()>=maxEntries){out.limited=true;break;}
        }
        if (ec) ++out.skipped;
    }
    if(job.cancel)return;
    std::sort(out.items.begin(),out.items.end(),[](const Entry& a,const Entry& b){
        if(a.directory!=b.directory)return a.directory;
        const auto cmp=a.title.compareNatural(b.title);
        return cmp!=0 ? cmp<0 : a.location<b.location;
    });
}

struct Info {
    double rate=0,duration=0;
    int64 frames=0,bytes=0;
    int channels=0,bits=0;
    bool approximate=false;
    std::array<float,binCount> peaks{};
    bool fits() const {
        return frames>0 && duration>=.001 && channels>0 &&
            frames<=pcmLimit/(int64(sizeof(float))*jmin(2,channels));
    }
};
std::unique_ptr<AudioFormatReader> open(const File& file,String& error) {
    std::error_code code;
    auto path=native(file);
    if (!audioName(file) || fs::is_symlink(path,code) || !fs::is_regular_file(path,code)) {
        error=ko("파일을 찾을 수 없습니다. 폴더를 다시 확인하세요.");
        return {};
    }
    AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader(fm.createReaderFor(file));
    if (!reader || !std::isfinite(reader->sampleRate) || reader->sampleRate<1000 ||
        reader->sampleRate>768000 || reader->lengthInSamples<1 || reader->numChannels==0 ||
        reader->numChannels>64 || reader->lengthInSamples > 86400.*365*reader->sampleRate) {
        error=ko("파일이 비어 있거나 이 형식을 읽을 수 없습니다.");
        return {};
    }
    return reader;
}
void inspect(Job<Info>& job,const File& file) {
    auto reader=open(file,job.error);
    if (!reader || job.cancel) return;
    auto& info=job.result;
    info.rate=reader->sampleRate;
    info.channels=(int)reader->numChannels;
    info.bits=(int)reader->bitsPerSample;
    info.frames=reader->lengthInSamples;
    info.duration=info.frames/info.rate;
    info.bytes=file.getSize();
    constexpr int size=32768;
    AudioBuffer<float> block(2,size);
    // For large files, sample short windows across the file rather than
    // decoding the entire recording just to display an overview.
    info.approximate=info.frames>int64(8)*1024*1024;
    const int64 stride=info.approximate ? jmax<int64>(size,(info.frames+127)/128):size;
    for (int64 start=0;start<info.frames;start+=stride) {
        if(job.cancel)return;
        const auto n=(int)jmin<int64>(info.frames-start,info.approximate ? 8192:size);
        if (!reader->read(&block,0,n,start,true,true)){job.error=ko("파형을 읽지 못했습니다.");return;}
        const int first=(int)(start*binCount/info.frames);
        const int last=jmin(binCount,(int)(((start+stride)*binCount+info.frames-1)/info.frames));
        for(int bin=first;bin<last;++bin){
            int lo=0,hi=n;
            if(info.approximate) {
                lo=(bin-first)*n/(last-first);
                hi=(bin+1-first)*n/(last-first);
            } else {
                lo=(int)jlimit<int64>(0,n-1,info.frames*bin/binCount-start);
                hi=(int)jlimit<int64>(lo+1,n,info.frames*(bin+1)/binCount-start);
            }
            const float value=block.getMagnitude(lo,hi-lo);
            if (!std::isfinite(value)) {job.error=ko("파형 값이 올바르지 않습니다.");return;}
            info.peaks[(size_t)bin]=jmax(info.peaks[(size_t)bin],value);
        }
    }
}

struct Preview {
    AudioBuffer<float> audio;
    double rate=0,seconds=0;
};
void decodePreview(Job<Preview>& job,const File& file,double startSeconds,double outputRate,double playLength=previewSeconds) {
    if(!std::isfinite(outputRate) || outputRate<8000 || outputRate>768000 || !std::isfinite(startSeconds) ||
       startSeconds<0 || startSeconds>86400.*365 || !std::isfinite(playLength) || playLength<=0) {
        job.error=ko("오디오 출력 설정을 확인하세요.");return;
    }
    auto reader=open(file,job.error);
    if(!reader || job.cancel)return;
    const double rate=reader->sampleRate;
    const int64 first=(int64)(jmax(0.,startSeconds)*rate);
    if (first>=reader->lengthInSamples){job.error=ko("미리 들을 시작 위치를 확인하세요.");return;}
    const int frames=(int)jmin<int64>(reader->lengthInSamples-first,(int64)jlimit(1.,4194304.,std::round(rate*jmin(playLength,(double)previewSeconds))));
    const int count=(int)jlimit(1.,4194304.,std::ceil(frames*outputRate/rate));
    AudioBuffer<float> decoded(2,frames);
    for(int i=0;i<frames;i+=32768){
        if (job.cancel) return;
        if (!reader->read(&decoded,i,jmin(32768,frames-i),first+i,true,true)) {
            job.error=ko("선택한 구간을 읽을 수 없습니다.");return;
        }
    }
    auto& result=job.result;
    result.rate=outputRate;
    result.seconds=first/rate;
    result.audio.setSize(2,count);
    ResampleKernel kernel(rate,outputRate);
    float peak=0;
    for (int ch=0;ch<2;++ch) {
        const auto* source=decoded.getReadPointer(ch);
        auto* dest=result.audio.getWritePointer(ch);
        for(int i=0;i<count;++i){
            if((i&4095)==0 && job.cancel)return;
            float v=rate==outputRate ? source[i] : kernel.read(source,frames,i*rate/outputRate);
            if(!std::isfinite(v)) {job.error=ko("미리 듣기 신호가 올바르지 않습니다.");return;}
            dest[i]=v;
            peak=jmax(peak,std::abs(v));
        }
    }
    result.audio.applyGain(.5f/jmax(1.f,peak));
    const int ramp=jmin(count/3,roundToInt(.005*outputRate));
    if (ramp>1) {
        result.audio.applyGainRamp(0,ramp,0.f,1.f);
        result.audio.applyGainRamp(count-ramp,ramp,1.f,0.f);
    }
}

var dragInfo(const File& file) {
    var object(new DynamicObject());
    object.getDynamicObject()->setProperty("type","HwaddoruLocalAudio");
    object.getDynamicObject()->setProperty("path",file.getFullPathName());
    return object;
}
File dragFile(const var& description) {
    if (!description.isObject() || description["type"].toString()!="HwaddoruLocalAudio" || !description["path"].isString()) return {};
    auto path=description["path"].toString();
    if (!File::isAbsolutePath(path)) return {};
    File file(path);
    return audioName(file)?file:File();
}
} // namespace samples

File sampleFileFromDrag(const DragAndDropTarget::SourceDetails& source) {
    return samples::dragFile(source.description);
}

class SampleBrowser final : public Component, public DragAndDropContainer, public FileDragAndDropTarget,
                            private ListBoxModel, private Timer {
    using Entry=samples::Entry;
    using Index=samples::Index;
    using Info=samples::Info;
    using Preview=samples::Preview;
    template<class T> using Job=std::shared_ptr<samples::Job<T>>;
    using Indices=std::vector<int>;
    Studio& studio;
    ThreadPool pool{3};
    File root, current, selectionFile, previewFile;
    const File storage=File::getSpecialLocation(File::userApplicationDataDirectory)
                           .getChildFile("Hwaddoru/sample-favourites.json");
    samples::Favorites favorites;
    const File tagStorage=storage.getSiblingFile("sample-tags-v1.json");
    samples::Tags23 tags;
    TextEditor tagEdit;
    TextButton saveTags,tagged,repeat,autoListen,drumSampler{"Drum Sampler"};
    Slider previewLevel;
    int autoDelay=0;
    bool draggingCue=false,restartCue=false;
    double anchor=0,until=1.;
    bool taggedOnly()const{return tagged.getToggleState();}
    bool collection()const{return starred()||taggedOnly();}
    double length()const{return info?jmin((double)samples::previewSeconds,jmax(.0001,(until-cue)*info->duration)):samples::previewSeconds;}
    void updatePreview(){
        if(generation)studio.audio.configureSamplePreview23(generation,repeat.getToggleState(),(float)(previewLevel.getValue()*.01));
    }
    void resetTags(){
        tagEdit.setText(isFile()?tags.display(selectionFile):String(),false);
    }
    void setTags(){
        if(!isFile()||!saveTags.isEnabled())return;
        StringArray tokens;
        if(!samples::Tags23::parse(tagEdit.getText(),tokens)){
            message(ko("태그는 16개까지, 각각 32자 이내로 입력하세요."),true);return;
        }
        if(!tags.write(tagStorage,selectionFile,tokens)){
            message(ko("태그 저장 실패 · 설정 파일을 확인하세요."),true);return;
        }
        resetTags();
        if(taggedOnly()&&tokens.isEmpty())refresh();
        else if(query.getText().trim().isNotEmpty())filterRows();
        else list.repaint();
        message(ko(tokens.isEmpty()?"태그 삭제됨":"태그 저장됨"));
    }
    std::shared_ptr<Index> catalog=std::make_shared<Index>();
    Indices visible;
    Job<Index> scanJob;
    Job<Info> infoJob;
    Job<Preview> playJob;
    Job<Indices> filterJob;
    std::unique_ptr<Info> info;
    std::unique_ptr<FileChooser> chooser;
    TextButton choose, up, home, saveFolder, reload, allStars, clear, play, add, favorite;
    editor21::SearchField query;
    ComboBox format;
    ToggleButton recursive;
    ListBox list{"Sample Browser"};
    String notice, scanError, mediaError;
    bool changing=false, warningText=false, selectedFolder=false, lastBusy=false;
    int filterDelay=0, progress=-1;
    double cue=0, playhead=-1, outputRate=0;
    uint64 generation=0;
    static String ko(const char* s){return samples::ko(s);}
    bool starred() const {return allStars.getToggleState();}
    bool busy() const {return studio.busy() || studio.audio.isRecording() || studio.audio.midiRecording();}
    bool playing() const {return generation!=0;}
    bool isFile() const {return selectionFile!=File() && !selectedFolder;}
    Rectangle<int> waveArea() const {return {17,getHeight()-185,getWidth()-34,74};}
    void repaintPreview(){repaint(0,getHeight()-189,getWidth(),189);}
    const Entry* at(int row) const {
        if (!isPositiveAndBelow(row,(int)visible.size())) return nullptr;
        const auto index=visible[(size_t)row];
        return isPositiveAndBelow(index,(int)catalog->items.size()) ? &catalog->items[(size_t)index] : nullptr;
    }
    void message(String text={},bool warn=false){
        notice=std::move(text);warningText=warn;repaint();
    }
    void stop(){
        autoDelay=0;
        samples::cancel(playJob);
        studio.audio.stopSamplePreview(generation);
        generation=0;
        playhead=-1;
        play.setButtonText(ko("미리 듣기"));
        play.setToggleState(false,dontSendNotification);
        repaintPreview();
    }
    void controls(){
        bool folder=current!=File() && !collection();
        bool back=folder && current!=root;
        const bool item=selectionFile!=File();
        const bool chooserReady=!scanJob && !filterJob && !filterDelay;
        up.setEnabled(back);home.setEnabled(back);
        saveFolder.setEnabled(folder);
        saveFolder.setToggleState(folder && favorites.contains(current),dontSendNotification);
        saveFolder.setButtonText(saveFolder.getToggleState()?ko("폴더 해제"):ko("폴더 즐겨찾기"));
        reload.setEnabled(folder || collection());
        recursive.setEnabled(!collection());
        saveTags.setEnabled(isFile()&&chooserReady);
        tagEdit.setEnabled(saveTags.isEnabled());
        favorite.setEnabled(item && chooserReady);
        const bool pinned=item && favorites.contains(selectionFile);
        favorite.setButtonText(pinned?ko("즐겨찾기 해제"):ko("즐겨찾기"));
        favorite.setToggleState(pinned,dontSendNotification);
        play.setEnabled(!busy() && isFile() && chooserReady && mediaError.isEmpty());
        add.setEnabled(item && chooserReady && (selectedFolder ||
            (info && info->fits() && !busy() && studio.project.tracks.size()<limits21::tracks)));
        add.setButtonText(selectedFolder?ko("폴더 열기"):ko("재생 위치에 추가"));
        clear.setEnabled(query.getText().isNotEmpty() || format.getSelectedId()!=1);
    }

    void pickFolder(){
        chooser=std::make_unique<FileChooser>(ko("오디오 샘플 폴더를 선택하세요"),current);
        chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,
            [safe=Component::SafePointer<SampleBrowser>(this)](const FileChooser& dialog){
                if(safe && dialog.getResult()!=File())safe->browse(dialog.getResult(),true);
            });
    }
    void browse(File folder,bool newRoot){
        if(folder==File())return;
        if(newRoot)root=folder;
        current=folder;
        allStars.setToggleState(false,dontSendNotification);tagged.setToggleState(false,dontSendNotification);
        query.setText({},false);
        format.setSelectedId(1,dontSendNotification);
        refresh();
    }
    void refresh(){
        samples::cancel(scanJob);
        samples::cancel(filterJob);
        filterDelay=0;progress=-1;
        changing=true;
        list.deselectAllRows();
        visible.clear();
        catalog=std::make_shared<Index>();
        list.updateContent();
        list.setVisible(false);
        changing=false;
        selectionChanged();
        scanError.clear();
        message();
        if(!tags.read(tagStorage))message(ko("태그 파일을 읽을 수 없습니다."),true);
        if(taggedOnly()){
            for(auto& [path,words]:*tags.table){
                File file(path);
                catalog->items.push_back(samples::entry(file,false,file.getParentDirectory().getFullPathName(),0));
            }
            filterRows();
        } else if (starred()) {
            if(!favorites.read(storage))scanError=ko("즐겨찾기 목록을 읽을 수 없습니다.");
            for (const auto& [path,dir]:favorites.paths){
                const File file(path);
                catalog->items.push_back(samples::entry(file,dir,file.getParentDirectory().getFullPathName(),0));
            }
            filterRows();
        } else if (current!=File()) {
            scanJob=samples::launch<Index>(pool,[base=current,deep=recursive.getToggleState()](auto& task){
                samples::scan(task,base,deep);
            });
        }
        controls();repaint();
    }

    void toggleFavorite(const File& file,bool dir) {
        if(file==File())return;
        const bool had=favorites.contains(file);
        if(!favorites.toggle(storage,file,dir)){
            message(ko("즐겨찾기를 저장하지 못했습니다. 폴더 권한과 목록을 확인하세요."),true);
            return;
        }
        if(starred()) refresh();
        else {controls();list.repaint();}
        message(had ? ko("즐겨찾기에서 제외했습니다.") : ko("즐겨찾기에 추가했습니다."));
    }

    void scheduleFilter(){
        samples::cancel(filterJob);
        filterDelay=3;
        stop();controls();repaint();
    }
    void filterRows(){
        filterDelay=0;
        samples::cancel(filterJob);
        if (scanJob) return;
        auto terms=samples::Tags23::query(query.getText());
        String ext=format.getSelectedId()>1 ? format.getText() : String();
        filterJob=samples::launch<Indices>(pool,[data=catalog,terms=std::move(terms),ext,allTags=tags](auto& task){
            auto& indices=task.result;
            for (int i=0;i<(int)data->items.size();++i) {
                if((i&255)==0 && task.cancel)return;
                auto& item=data->items[(size_t)i];
                if(ext.isNotEmpty()&&!item.directory&&ext!=item.format)continue;
                if(allTags.matches(item.file,item.terms,terms))indices.push_back(i);
            }
        });
    }
    void setResults(Indices results) {
        changing=true;
        const File previous=selectionFile;
        list.deselectAllRows();
        visible=std::move(results);
        list.updateContent();
        list.setVisible(!visible.empty());
        int selected=-1;
        for(int i=0;i<(int)visible.size();++i) {
            if(auto* item=at(i);item && item->file==previous){selected=i;break;}
        }
        if(selected>=0)list.selectRow(selected);
        else list.setVerticalPosition(0);
        changing=false;
        selectionChanged();
        controls();repaint();
    }

    void selectionChanged(){
        const auto* selected=at(list.getSelectedRow());
        const auto file=selected?selected->file:File();
        if(file==selectionFile && selected && mediaError.isEmpty())return;
        samples::cancel(infoJob);
        stop();
        info.reset();
        selectionFile=file;
        selectedFolder=selected && selected->directory;
        cue=0;until=1.;draggingCue=restartCue=false;
        resetTags();
        mediaError.clear();
        message();
        if(isFile()){
            if(autoListen.getToggleState())autoDelay=3;
            infoJob=samples::launch<Info>(pool,[file](auto& job){samples::inspect(job,file);});
        }
        controls();repaint();
    }

    void playFromCue(){
        stop();
        if(!isFile() || busy() || !play.isEnabled())return;
        generation=studio.audio.requestSamplePreview(outputRate);
        if(!generation){message(ko("현재 오디오 출력을 사용할 수 없습니다."),true);return;}
        previewFile=selectionFile;
        const double when=info?cue*info->duration:0;
        playJob=samples::launch<Preview>(pool,[file=previewFile,when,rate=outputRate,duration=length()](auto& job){
            samples::decodePreview(job,file,when,rate,duration);
        });
        play.setButtonText(ko("정지"));play.setToggleState(true,dontSendNotification);message();
    }
    void togglePlay(){
        if(playing())stop();
        else playFromCue();
    }
    void addSelected(){
        if(!add.isEnabled())return;
        stop();
        if(selectedFolder){browse(selectionFile,starred());return;}
        if(!isFile() || busy() || !info || !info->fits())return;
        studio.importAudioFile(selectionFile);
    }
    void timerCallback() override {
        if (busy()!=lastBusy) {lastBusy=busy();repaintPreview();}
        if(playing() && busy()){stop();message(ko("녹음 또는 내보내기로 미리 듣기를 멈췄습니다."));}
        if (filterDelay>0 && --filterDelay==0)filterRows();
        if(scanJob) {
            if(scanJob->done) {
                scanError=scanJob->error;
                catalog=std::make_shared<Index>(std::move(scanJob->result));
                scanJob.reset();
                filterRows();
                repaint();
            } else if(progress!=scanJob->progress.load()){
                progress=scanJob->progress.load();repaint(0,91,getWidth(),42);
            }
        }
        if(filterJob && filterJob->done){
            auto done=std::move(filterJob);
            if (done->error.isNotEmpty())scanError=done->error;
            setResults(std::move(done->result));
        }
        if(infoJob && infoJob->done){
            auto done=std::move(infoJob);
            mediaError=done->error;
            if(mediaError.isEmpty()) info=std::make_unique<Info>(std::move(done->result));
            else stop();
            repaint();
        }
        if(autoDelay>0&&--autoDelay==0&&!busy()&&play.isEnabled()&&!draggingCue)playFromCue();
        if(playJob && playJob->done) {
            auto done=std::move(playJob);
            // Install the level and repeat flag before publishing the first
            // sample block, including silent previews at a zero level.
            updatePreview();
            if (done->error.isNotEmpty()) {stop();message(done->error,true);}
            else if (previewFile!=selectionFile || busy() ||
                     !studio.audio.playSamplePreview(generation,done->result.audio,done->result.rate)){
                stop();message(ko("출력 상태가 바뀌었습니다. 다시 재생하세요."));
            } else {
                if(info)cue=done->result.seconds/info->duration;
            }
        }
        if(playing() && !playJob){
            const int frame=studio.audio.samplePreviewPosition(generation);
            if(frame<0)stop();
            else if(info){
                const auto old=playhead<0?cue:playhead;
                playhead=jmin(1.,cue+frame/outputRate/info->duration);
                auto wave=waveArea();
                const auto from=wave.getX()+int(jmin(old,playhead)*wave.getWidth());
                const auto to=wave.getX()+int(jmax(old,playhead)*wave.getWidth());
                repaint(from-1,wave.getY(),to-from+3,wave.getHeight());
                repaint(145,getHeight()-50,getWidth()-469,24);
            }
        }
        controls();
    }

    int getNumRows() override {return (int)visible.size();}
    String getNameForRow(int row) override {
        if(auto* item=at(row))return item->title+"   "+item->format;
        return {};
    }
    String getTooltipForRow(int row) override {
        if(auto* item=at(row)){
            auto details=tags.display(item->file);
            return displayText(item->file.getFullPathName())+(details.isEmpty()?String():String("\n")+details);
        }
        return {};
    }
    void selectedRowsChanged(int) override {if(!changing)selectionChanged();}
    void returnKeyPressed(int row) override {if(row==list.getSelectedRow())activate();}
    void activate(){
        if (selectedFolder) addSelected();
        else togglePlay();
    }
    void listBoxItemClicked(int row,const MouseEvent& e) override {
        const auto* item=at(row);
        if(item && e.x<34 && !e.mods.isPopupMenu() && e.getNumberOfClicks()==1) {
            const auto selected=*item;
            toggleFavorite(selected.file,selected.directory);
        }
    }
    void listBoxItemDoubleClicked(int row,const MouseEvent& e) override {
        if(row==list.getSelectedRow() && e.x>=34)activate();
    }
    var getDragSourceDescription(const SparseSet<int>& rows) override {
        if(busy() || rows.size()!=1 || filterDelay || filterJob)return {};
        auto* item=at(rows[0]);
        if(!item || item->directory || (selectionFile==item->file &&
           (mediaError.isNotEmpty() || (info && !info->fits())))) return {};
        stop();
        return samples::dragInfo(item->file);
    }
    void paintListBoxItem(int row,Graphics& g,int width,int height,bool selected) override {
        using namespace studio_ui;
        auto* item=at(row);
        if(!item)return;
        g.fillAll(selected?selection:row%2?editor21::surface:editor21::base);
        if(selected){g.setColour(accent);g.fillRect(0,0,3,height);}
        const bool starred=favorites.contains(item->file);
        g.setColour(starred?warning:keyWhite);
        pixel::centred(g,starred?pixel::star:pixel::starOutline,17.f,height*.5f);
        const int type=width-155;
        const int size=width-85;
        if(item->directory){
            g.setColour(accent);pixel::centred(g,pixel::folder,46.f,height*.5f);
        } else {
            g.setColour(trackColour(4));
            for (int i=0;i<5;++i){
                const int h=std::array<int,5>{5,12,18,9,4}[(size_t)i];
                g.fillRect(38+3*i,(height-h)/2,2,h);
            }
        }
        const auto tagText=tags.display(item->file);
        const int split=tagText.isEmpty()&&item->location.isEmpty()?type-4:type*59/100;
        g.setFont(FontOptions(15.f));
        g.setColour(item->directory ? accent : ink);
        g.drawText(item->title,64,0,split-68,height,Justification::centredLeft,true);
        g.setFont(FontOptions(13.f));g.setColour(keyWhite);
        if(tagText.isNotEmpty()){
            g.setColour(accent);g.drawText(tagText,split,0,type-split-6,height,Justification::centredLeft,true);g.setColour(keyWhite);
        }else if(item->location.isNotEmpty())g.drawText(item->location,split,0,type-split-6,height,Justification::centredLeft,true);
        g.drawText(item->format,type,0,66,height,Justification::centredLeft,true);
        if(item->bytes>0)g.drawText(File::descriptionOfSizeInBytes(item->bytes),size-8,0,87,height,Justification::centredRight,true);
    }

public:
    explicit SampleBrowser(Studio& owner) : studio(owner) {
        using namespace studio_ui;
        setWantsKeyboardFocus(true);
        setOpaque(true);
        for(auto* button:{&up,&home,&saveFolder,&allStars,&reload,&clear,&favorite})editor21::style(*button);
        editor21::style(choose,"field");editor21::style(play,"field");editor21::style(format);
        list.setColour(ListBox::backgroundColourId,editor21::base);
        for(auto* c:std::initializer_list<Component*>{&choose,&up,&home,&saveFolder,&reload,&allStars,&clear,&play,&add,
                                                      &favorite,&query,&format,&recursive,&list})addAndMakeVisible(c);
        for(auto* b : {&choose,&up,&home,&saveFolder,&reload,&allStars,&clear,&play,&add,&favorite})
            b->setWantsKeyboardFocus(false);
        drumSampler.setComponentID("sampleDrumKit");
        drumSampler.setTooltip(ko("선택한 드럼 키트를 열거나 새 키트를 만듭니다. 목록의 파일을 패드로 끌어 놓으세요."));
        drumSampler.onClick=[this]{stop();studio.openDrumSampler();};
        for(auto* b:{&saveTags,&tagged,&autoListen,&repeat,&drumSampler}){
            editor21::style(*b,"field");b->setWantsKeyboardFocus(false);addAndMakeVisible(b);
        }
        addAndMakeVisible(tagEdit);addAndMakeVisible(previewLevel);
        tagEdit.setComponentID("sampleTags");query.setComponentID("sampleSearch");saveTags.setComponentID("sampleTagsSave");
        tagged.setComponentID("sampleTagList");repeat.setComponentID("sampleLoop");
        autoListen.setComponentID("sampleAuto");previewLevel.setComponentID("sampleLevel");
        editor21::style(tagEdit);tagEdit.setInputRestrictions(560);tagEdit.setTitle(ko("파일 태그"));
        tagEdit.setFont(FontOptions(14));tagEdit.setJustification(Justification::centredLeft);tagEdit.setIndents(4,0);
        tagEdit.setTextToShowWhenEmpty(ko("태그를 공백으로 구분해 입력"),keyWhite);
        tagEdit.setTooltip(ko("Enter로 저장 · Esc로 취소\n태그를 모두 지운 뒤 저장하면 삭제됩니다."));
        tagEdit.onReturnKey=[this]{setTags();list.grabKeyboardFocus();};
        tagEdit.onEscapeKey=[this]{resetTags();list.grabKeyboardFocus();};
        saveTags.setButtonText(ko("태그 저장"));saveTags.onClick=[this]{setTags();};
        tagged.setButtonText(ko("태그 모음"));tagged.setClickingTogglesState(true);
        tagged.setTooltip(ko("이 컴퓨터에서 태그를 붙인 모든 파일을 모아 봅니다."));
        tagged.onClick=[this]{
            allStars.setToggleState(false,dontSendNotification);query.setText({},false);
            format.setSelectedId(1,dontSendNotification);refresh();
        };
        autoListen.setButtonText(ko("자동 듣기"));autoListen.setClickingTogglesState(true);
        autoListen.setTooltip(ko("파일을 선택할 때 미리 듣기 · 위아래 방향키로 이동"));
        autoListen.onClick=[this]{autoDelay=autoListen.getToggleState()&&isFile()?1:0;};
        repeat.setButtonText(ko("루프"));repeat.setClickingTogglesState(true);
        repeat.setTooltip(ko("미리 듣는 구간을 반복합니다. 최대 15초입니다."));repeat.onClick=[this]{updatePreview();};
        editor21::style(previewLevel);previewLevel.setRange(0,100,1);previewLevel.setValue(80,dontSendNotification);
        previewLevel.setDoubleClickReturnValue(true,80);previewLevel.setTextValueSuffix("%");
        previewLevel.setSliderStyle(Slider::LinearHorizontal);previewLevel.setTextBoxStyle(Slider::TextBoxRight,false,46,24);
        previewLevel.setTitle(ko("미리 듣기 볼륨"));previewLevel.setTooltip(ko("미리 듣기 볼륨 · 가져올 파일에는 영향을 주지 않습니다."));
        previewLevel.onValueChange=[this]{updatePreview();};
        choose.setButtonText(ko("폴더 선택…"));
        choose.onClick=[this]{pickFolder();};
        up.setButtonText(ko("위로"));
        up.onClick=[this]{browse(current.getParentDirectory(),false);};
        up.setTooltip(ko("선택한 폴더 안에서 한 단계 위로"));
        home.setButtonText(ko("처음"));
        home.onClick=[this]{browse(root,false);};
        home.setTooltip(ko("처음 선택한 폴더로 이동"));
        saveFolder.onClick=[this]{toggleFavorite(current,true);};
        saveFolder.setTooltip(ko("현재 폴더를 즐겨찾기에 추가하거나 제외합니다."));
        allStars.setButtonText(ko("즐겨찾기"));
        allStars.setClickingTogglesState(true);
        allStars.onClick=[this]{tagged.setToggleState(false,dontSendNotification);query.setText({},false);format.setSelectedId(1,dontSendNotification);refresh();};
        reload.setButtonText(ko("새로고침"));
        reload.onClick=[this]{refresh();};
        query.setTitle(ko("샘플 검색"));
        query.setTooltip(ko("파일명, 폴더, 태그 검색   Cmd/Ctrl+F\n#태그는 일치, -단어는 제외"));
        query.setTextToShowWhenEmpty(ko("파일명, 폴더, #태그, -제외"),keyWhite);
        query.setInputRestrictions(160);
        query.setJustification(Justification::centredLeft);
        query.setFont(FontOptions(15.f));
        query.onTextChange=[this]{scheduleFilter();};
        query.onReturnKey=[this]{list.grabKeyboardFocus();if(!visible.empty() && list.getSelectedRow()<0)list.selectRow(0);};
        query.onEscapeKey=[this]{query.clear();list.grabKeyboardFocus();};
        recursive.setButtonText(ko("하위 폴더 포함"));
        recursive.setToggleState(true,dontSendNotification);
        recursive.onClick=[this]{refresh();};
        format.setTitle(ko("오디오 형식"));
        format.setScrollWheelEnabled(false);
        format.addItemList({ko("전체 형식"),"WAV","AIFF","FLAC","MP3","M4A"},1);
        format.setSelectedId(1,dontSendNotification);
        format.onChange=[this]{scheduleFilter();};
        clear.setButtonText(ko("초기화"));
        clear.onClick=[this]{query.setText({},false);format.setSelectedId(1,dontSendNotification);scheduleFilter();};
        play.onClick=[this]{togglePlay();};
        play.setTooltip(ko("Space로 최대 15초 듣기 또는 정지\n파형 드래그로 구간 지정 · 우클릭으로 초기화"));
        add.onClick=[this]{addSelected();};
        add.setColour(TextButton::buttonColourId,accent);
        add.setColour(TextButton::textColourOffId,bg);
        add.setTooltip(ko("선택한 소리 전체를 새 Audio 트랙에 추가합니다."));
        favorite.onClick=[this]{toggleFavorite(selectionFile,selectedFolder);};
        list.setModel(this);
        list.setMultipleSelectionEnabled(false);
        list.setClickingTogglesRowSelection(false);
        list.setRowSelectedOnMouseDown(true);
        list.setRowHeight(34);
        list.setOutlineThickness(0);
        list.setVisible(false);
        if(!tags.read(tagStorage))message(ko("태그 파일을 읽을 수 없습니다."),true);
        if(!favorites.read(storage))message(ko("기존 즐겨찾기를 읽지 못했습니다."),true);
        else if(!favorites.paths.empty()){allStars.setToggleState(true,dontSendNotification);refresh();}
        play.setButtonText(ko("미리 듣기"));
        setSize(900,620);
        controls();
        startTimerHz(20);
    }
    ~SampleBrowser() override {
        stopTimer();stop();
        samples::cancel(scanJob);samples::cancel(infoJob);samples::cancel(filterJob);
        list.setModel(nullptr);
        pool.removeAllJobs(true,1000);
    }
    void resized() override {
        const int w=getWidth(),h=getHeight();
        const bool compact=w<802;
        choose.setBounds(15,14,compact?100:126,32);
        up.setBounds(compact?121:149,14,compact?47:65,32);
        home.setBounds(compact?174:222,14,compact?47:65,32);
        drumSampler.setBounds(compact?227:295,14,compact?124:139,32);
        saveFolder.setBounds(w-362,14,131,32);
        allStars.setBounds(w-223,14,106,32);
        reload.setBounds(w-109,14,94,32);
        query.setBounds(15,59,w-387,32);
        format.setBounds(w-363,59,122,32);
        recursive.setBounds(w-231,59,128,32);
        clear.setBounds(w-98,59,83,32);
        list.setBounds(15,134,w-30,h-405);
        tagEdit.setBounds(16,h-265,w-250,30);saveTags.setBounds(w-226,h-265,100,30);
        tagged.setBounds(w-118,h-265,102,30);
        autoListen.setBounds(16,h-102,97,29);repeat.setBounds(121,h-102,67,29);
        previewLevel.setBounds(w-191,h-102,175,29);
        play.setBounds(15,h-56,117,37);
        favorite.setBounds(w-314,h-56,130,37);
        add.setBounds(w-176,h-56,161,37);
    }
    bool isInterestedInFileDrag(const StringArray& files) override {
        return files.size()==1 && File(files[0]).isDirectory();
    }
    void filesDropped(const StringArray& files,int,int) override {
        if(isInterestedInFileDrag(files))browse(File(files[0]),true);
    }
    bool keyPressed(const KeyPress& key) override {
        const auto k=key.getKeyCode();
        if (key.getModifiers().isCommandDown() && k=='F'){query.grabKeyboardFocus();query.selectAll();return true;}
        if(query.hasKeyboardFocus(true)||tagEdit.hasKeyboardFocus(true))return false;
        if(k==KeyPress::escapeKey&&playing()){stop();return true;}
        if(k==KeyPress::spaceKey && !key.getModifiers().isAnyModifierKeyDown()){togglePlay();return true;}
        if(k==KeyPress::backspaceKey && up.isEnabled()){up.triggerClick();return true;}
        return false;
    }
    double cuePoint(int x)const{
        const auto area=waveArea();
        return jlimit(0.,.999999,(x-area.getX())/(double)jmax(1,area.getWidth()));
    }
    void mouseDown(const MouseEvent& e) override {
        if(!info||!waveArea().contains(e.getPosition()))return;
        restartCue=playing();stop();
        anchor=cue=e.mods.isPopupMenu()?0.:cuePoint(e.x);
        until=1.;draggingCue=!e.mods.isPopupMenu();
        if(!draggingCue&&restartCue)playFromCue();
        repaintPreview();
    }
    void mouseDrag(const MouseEvent& e) override {
        if(!draggingCue||!info)return;
        double x=cuePoint(e.x);
        if(std::abs(e.getDistanceFromDragStartX())<3||std::abs(x-anchor)*info->duration<.001){cue=anchor;until=1.;}
        else{cue=jmin(x,anchor);until=jmax(x,anchor);}
        repaintPreview();
    }
    void mouseUp(const MouseEvent& e) override {
        if(!draggingCue)return;
        mouseDrag(e);draggingCue=false;
        if(restartCue||autoListen.getToggleState())playFromCue();
        restartCue=false;
    }
    void paint(Graphics& g) override {
        using namespace studio_ui;
        const int w=getWidth(),h=getHeight();
        g.fillAll(editor21::base);
        g.setColour(editor21::surface);
        g.fillRect(0,0,w,99);g.fillRect(0,h-271,w,271);
        g.setColour(editor21::divider);
        g.drawHorizontalLine(51,0.f,(float)w);
        auto text=[&](String s,int x,int y,int width,Colour tint=ink,int size=14,int align=Justification::centredLeft) {
            g.setColour(tint);g.setFont(FontOptions((float)size));
            g.drawText(s,x,y,jmax(0,width),24,align,true);
        };
        g.setColour(editor21::divider);g.drawHorizontalLine(129,15.f,(float)w-15);
        g.drawHorizontalLine(h-271,0.f,(float)w);
        auto path=taggedOnly()?ko("태그 모음"):starred()?ko("즐겨찾기"):displayText(current.getFullPathName());
        const Font pathFont{FontOptions(14.f)};
        if(GlyphArrangement::getStringWidth(pathFont,path)>w-275){
            auto tail=displayText(current.getFileName());
            auto dir=current.getParentDirectory();
            while(dir!=File()&&dir!=dir.getParentDirectory()){
                const auto more=displayText(dir.getFileName())+" / "+tail;
                if(GlyphArrangement::getStringWidth(pathFont,more)>w-310)break;
                tail=more;dir=dir.getParentDirectory();
            }
            path=ko("… / ")+tail;
        }
        text(path,17,100,w-271,accent);
        String status;
        if(scanJob)status=ko("검색 중  ")+String(jmax(0,progress));
        else if(filterJob || filterDelay)status=ko("목록 정리 중");
        else {
            status=String(getNumRows())+ko("개");
            if(catalog->limited)status+=ko(" · 폴더 범위를 좁혀 주세요");
            else if(catalog->skipped)status+=ko(" · 제외 ")+String(catalog->skipped);
        }
        text(status,w-249,100,230,catalog->limited?warning:keyWhite,13,Justification::centredRight);
        if(visible.empty()){
            auto empty=scanError;
            if(empty.isEmpty())empty=scanJob?ko("폴더를 읽고 있습니다…"):taggedOnly()&&tags.table->empty()?ko("파일을 선택하고 태그를 저장하세요."):starred()&&favorites.paths.empty()?
                ko("파일이나 폴더 왼쪽의 별표로 즐겨찾기에 추가하세요."):current==File()&&!collection()?
                ko("샘플 폴더를 선택하거나 이 창으로 끌어 놓으세요."):ko("조건에 맞는 파일이 없습니다.");
            text(empty,25,134+(h-427)/2,w-50,scanError.isEmpty()?keyWhite:warning,15,Justification::centred);
        }
        int nameWidth=w-34;
        if(info){
            String meta=samples::clockText(info->duration)+ko("  ·  ")+String(info->rate/1000.,2).trimCharactersAtEnd("0").trimCharactersAtEnd(".")+" kHz";
            if(info->bits>0)meta<<ko("  ·  ")<<info->bits<<" bit";
            meta<<ko("  ·  ")<<(info->channels==1?String("Mono"):info->channels==2?String("Stereo"):String(info->channels)+" ch");
            meta<<ko("  ·  ")<<File::descriptionOfSizeInBytes(info->bytes);
            const int metaWidth=jmin(w-225,12+roundToInt(GlyphArrangement::getStringWidth(Font{FontOptions(14.f)},meta)));
            nameWidth-=metaWidth+10;
            text(meta,w-17-metaWidth,h-221,metaWidth,editor21::secondary,14,Justification::centredRight);
        }
        if(selectionFile!=File())text(displayText(selectionFile.getFileName()),17,h-221,nameWidth,ink,15);
        auto area=waveArea();
        g.setColour(editor21::inset);g.fillRoundedRectangle(area.toFloat(),3);
        if(info){
            const auto start=area.getX()+int(cue*area.getWidth());
            const auto finish=jmin(area.getRight(),start+jmax(1,int(length()/info->duration*area.getWidth())));
            g.setColour(accent.withAlpha(.09f));g.fillRect(start,area.getY(),finish-start,area.getHeight());
            g.setColour(warning);g.drawVerticalLine(finish-1,(float)area.getY(),(float)area.getBottom());
            const int middle=area.getCentreY();
            auto clip=g.getClipBounds().getIntersection(area).translated(-area.getX(),0);
            for(int i=clip.getX();i<clip.getRight();++i){
                const int n=samples::binCount;
                int first=i*n/area.getWidth(),last=jmin(n,jmax(first+1,(i+1)*n/area.getWidth()));
                float amplitude=0;
                for(int j=first;j<last;++j)amplitude=jmax(amplitude,info->peaks[(size_t)j]);
                const int extent=jmax(1,roundToInt(jmin(1.f,amplitude)*(area.getHeight()/2-5)));
                const double pos=i/(double)area.getWidth();
                g.setColour(pos>=cue&&pos<playhead?trackColour(4):accent);
                g.drawVerticalLine(area.getX()+i,(float)middle-extent,(float)middle+extent);
            }
            g.setColour(warning);
            g.drawVerticalLine(area.getX()+int(cue*area.getWidth()),(float)area.getY(),(float)area.getBottom());
            if(playhead>=0){
                g.setColour(ink);
                g.drawVerticalLine(area.getX()+int(playhead*area.getWidth()),(float)area.getY(),(float)area.getBottom());
            }
            if(info->approximate) text(ko("파형 요약"),area.getX()+7,area.getY(),110,ink,13);
        } else {
            const String prompt=mediaError.isNotEmpty()?mediaError:infoJob?ko("파형을 읽는 중…"):
                selectedFolder?ko("더블클릭으로 폴더 열기"):String();
            text(prompt,area.getX()+12,area.getCentreY()-12,area.getWidth()-24,mediaError.isEmpty()?keyWhite:warning,14,Justification::centred);
        }
        const String region=info?samples::clockText(cue*info->duration)+"  –  "+samples::clockText(cue*info->duration+length()):ko("파형 드래그로 구간 선택");
        text(region,201,h-99,w-462,editor21::secondary,13);
        text(ko("볼륨"),w-235,h-99,41,keyWhite,13,Justification::centredRight);
        String lineText=notice;
        bool warn=warningText;
        if(lineText.isEmpty()){
            if(busy()){lineText=ko("녹음이나 내보내기가 끝나면 사용할 수 있습니다.");warn=true;}
            else if(playJob)lineText=ko("미리 듣기 준비 중…");
            else if(info && !info->fits()){lineText=ko("가져오기 한도  ·  PCM 4 GiB, 최소 1 ms");warn=true;}
            else if(info && studio.project.tracks.size()>=limits21::tracks){lineText=ko("빈 Audio 트랙으로 드래그하세요.");warn=true;}
            else if(info)lineText=samples::clockText((playhead>=0?playhead:cue)*info->duration)+"   /   "+samples::clockText(info->duration);
            else if(!selectedFolder)lineText=ko("파일을 Playlist로 드래그해 추가하세요.");
        }
        text(lineText,145,h-50,w-469,warn?warning:editor21::secondary,14);
    }
};
Component* makeSampleBrowser(Studio& studio){return new SampleBrowser(studio);}

bool verifySampleBrowser10() {
    using namespace samples;
    const auto root=File::getSpecialLocation(File::tempDirectory).getChildFile("Hwaddoru-samples-"+Uuid().toString());
    if(root.exists() || root.createDirectory().failed())return false;
    struct Undo {File folder;~Undo(){folder.deleteRecursively();}} cleanup{root};
    auto sub=root.getChildFile("Tests");
    if(sub.createDirectory().failed())return false;
    const auto f=sub.getChildFile("Check-02.WAV");
    {
        WavAudioFormat wav;
        std::unique_ptr<OutputStream> output=f.createOutputStream();
        if(!output)return false;
        auto writer=wav.createWriterFor(output,AudioFormatWriterOptions{}.withSampleRate(24000).withNumChannels(1).withBitsPerSample(16));
        if(!writer)return false;
        // Isolated test impulse, never sent to any audio device.
        AudioBuffer<float> impulse(1,4800);
        impulse.clear();impulse.setSample(0,1200,.5f);
        if(!writer->writeFromAudioSampleBuffer(impulse,0,4800))return false;
    }
    if(!root.getChildFile("skip.txt").replaceWithText("fixture"))return false;
    Job<Index> top,all;
    scan(top,root,false);scan(all,root,true);
    if(top.error.isNotEmpty() || all.error.isNotEmpty() || top.result.items.size()!=1 ||
       all.result.items.size()!=2 || !top.result.items[0].directory)return false;
    const auto& row=all.result.items[1];
    if(row.file!=f || !row.matches({"check02","tests"},"WAV") || row.matches({"check"},"MP3") ||
       row.matches({"other"},"") || extension(root.getChildFile("a.aif"))!="AIFF")return false;
    const Tags23 tags;
    if(!tags.matches(f,ko("노조미재즈"),Tags23::query(ko("조미"))) || tags.matches(f,ko("노이즈"),Tags23::query(ko("노조미"))) ||
       !tags.matches(f,ko("노이즈"),Tags23::query(ko("-노조미"))))return false;
    if(dragFile(dragInfo(f))!=f || dragFile(dragInfo(root.getChildFile("skip.txt")))!=File() ||
       dragFile(var("not an internal drag"))!=File())return false;
    auto store=root.getChildFile("preferences.json");
    Favorites one,two;
    if(!one.toggle(store,f,false) || !one.toggle(store,sub,true) || !two.read(store) || !two.contains(f) ||
       !two.contains(sub) || !two.toggle(store,f,false) || two.contains(f) || !f.existsAsFile())return false;
    if(!store.replaceWithText("invalid") || two.toggle(store,f,false) || store.loadFileAsString()!="invalid")return false;
    Job<Info> check;
    inspect(check,f);
    if(check.error.isNotEmpty() || !check.result.fits() || check.result.frames!=4800 ||
        check.result.channels!=1 || check.result.rate!=24000 || check.result.bits!=16 ||
        std::abs(check.result.duration-.2)>1.e-6 || check.result.peaks[256]<.49f)return false;
    Job<Preview> converted,silence;
    decodePreview(converted,f,0,48000);
    decodePreview(silence,f,.1,24000);
    auto& data=converted.result.audio;
    if(converted.error.isNotEmpty() || data.getNumSamples()!=9600 || data.getNumChannels()!=2 ||
       data.getMagnitude(0,9600)<.1f || data.getMagnitude(0,9600)>.501f || data.getSample(0,2400)!=data.getSample(1,2400) ||
       silence.error.isNotEmpty() || silence.result.audio.getNumSamples()!=2400 || silence.result.audio.getMagnitude(0,2400)!=0.f)return false;
    auto invalid=root.getChildFile("broken.wav");
    if(!invalid.replaceWithText("invalid"))return false;
    Job<Info> bad;
    inspect(bad,invalid);
    if(bad.error.isEmpty())return false;
    Job<Index> stopped;
    stopped.cancel=true;
    scan(stopped,root,true);
    if(!stopped.result.items.empty())return false;
    auto engine=std::make_unique<AudioEngine>();
    double rate=0;
    const auto first=engine->requestSamplePreview(rate);
    const auto next=engine->requestSamplePreview(rate);
    if (!first || !next || first==next || engine->playSamplePreview(first,data,rate) ||
        !engine->playSamplePreview(next,data,rate) || engine->samplePreviewPosition(next)!=0) return false;
    engine->stopSamplePreview(first);
    if(engine->samplePreviewPosition(next)!=0)return false;
    engine->stopSamplePreview(next);
    engine->offline=true;
    return engine->samplePreviewPosition(next)<0 && !engine->requestSamplePreview(rate);
}
} // namespace hw

#include "MidiLearnPanel23.inc"
