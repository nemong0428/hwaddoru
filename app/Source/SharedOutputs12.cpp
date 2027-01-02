// Kept apart from JUCE: the system headers define names that JUCE uses too.
#include "SharedOutputs12.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#endif

namespace hw {
#ifdef _WIN32
namespace {
template<class T> struct Held {
    T* p=nullptr;
    Held()=default;
    Held(const Held&)=delete;Held& operator=(const Held&)=delete;
    ~Held(){if(p)p->Release();}
    T* operator->()const{return p;}
};
struct Com {
    const HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Com(){if(SUCCEEDED(result))CoUninitialize();}
};
std::wstring idOf(IMMDevice* d){
    std::wstring s;LPWSTR id=nullptr;
    if(d&&SUCCEEDED(d->GetId(&id))&&id){s=id;CoTaskMemFree(id);}
    return s;
}
}
std::vector<SharedOutput12> sharedOutputs12(){
    // The order in which JUCE lists them, which decides the numbers behind equal names.
    std::vector<SharedOutput12> list;
    const Com com;
    Held<IMMDeviceEnumerator> all;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),(void**)&all.p)))return list;
    std::wstring standard;
    {Held<IMMDevice> d;if(SUCCEEDED(all->GetDefaultAudioEndpoint(eRender,eMultimedia,&d.p)))standard=idOf(d.p);}
    Held<IMMDeviceCollection> found;UINT count=0;
    if(FAILED(all->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&found.p))||FAILED(found->GetCount(&count)))return list;
    for(UINT i=0;i<count;++i){
        Held<IMMDevice> d;
        if(FAILED(found->Item(i,&d.p)))continue;
        SharedOutput12 out;
        {
            Held<IPropertyStore> store;
            if(FAILED(d->OpenPropertyStore(STGM_READ,&store.p)))continue;
            const PROPERTYKEY friendly{{0xa45c254e,0xdf1c,0x4efd,{0x80,0x20,0x67,0xd1,0x46,0xa8,0x50,0xe0}},14};
            PROPVARIANT v;PropVariantInit(&v);
            if(SUCCEEDED(store->GetValue(friendly,&v))&&v.vt==VT_LPWSTR&&v.pwszVal)out.name=v.pwszVal;
            PropVariantClear(&v);
        }
        Held<IAudioClient> client;WAVEFORMATEX* mix=nullptr;
        if(SUCCEEDED(d->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,(void**)&client.p))&&SUCCEEDED(client->GetMixFormat(&mix))&&mix){
            out.channels=mix->nChannels;CoTaskMemFree(mix);
        }
        if(!standard.empty()&&idOf(d.p)==standard)list.insert(list.begin(),std::move(out));else list.push_back(std::move(out));
    }
    return list;
}
#else
std::vector<SharedOutput12> sharedOutputs12(){return {};}
#endif
}
