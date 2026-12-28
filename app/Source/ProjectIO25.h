#pragma once
#include "Studio.h"
#include "ProjectFile27.h"
namespace hw::project25 {
// Work items never own an editor or refer to Studio. Closing an editor only
// drops its result. At process shutdown wait for any pending file operation.
struct Workers {
    ThreadPool pool{2};
    ~Workers(){pool.removeAllJobs(false,-1);}
};
inline ThreadPool& workers(){static Workers shared;return shared.pool;}
template<class F> auto submit(F fn){
    using ResultType=std::invoke_result_t<F>;
    auto task=std::make_shared<std::packaged_task<ResultType()>>(std::move(fn));
    auto future=task->get_future();
    workers().addJob([task]{(*task)();});
    return future;
}
inline bool audioName(const File& f){return f.hasFileExtension("wav;flac;mp3;m4a;aiff;aif");}
inline bool ready(Studio& s){return !s.busy()&&!s.audio.isRecording()&&!s.audio.midiRecording();}
inline String msg(const char* s){return String::fromUTF8(s);}
inline String size(int64 bytes){return File::descriptionOfSizeInBytes(bytes);}
}
