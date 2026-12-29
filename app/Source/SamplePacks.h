#pragma once
// Written by app/tools/package_samples.py. The archives never change once they are
// published. The parts in LibraryParts.h have a prerelease of their own, so that the
// page of an app version lists only the app.
namespace hw::update {
struct SamplePack {const char* name;long long size,unpacked;const char* sha256;};
inline constexpr const char* samplePackTag="libraries-v1";
inline constexpr SamplePack samplePacks[]={
    {"Hwaddoru-Samples-1.zip",1680999401LL,2234928334LL,
     "d5d17ba7ba2c6ff8d36088be256c6d843c8d64077d50192ec7b83bcdafd56067"},
    {"Hwaddoru-Samples-2.zip",1494784322LL,2368924473LL,
     "051ab263bb8ca5dbf864f616e158e622096e6ab6ea369a7437bae83652aafcad"},
    {"Hwaddoru-Samples-3.zip",1499760366LL,2274222096LL,
     "4d5d14bef3b4a929cc3777e2aa8232d353cbbba565b4c48b016c9b03bc1b103b"},
    {"Hwaddoru-Samples-4.zip",1583018449LL,2677740509LL,
     "368e3d29fa124abf1a38c702615fee6e87d64181bbcffb2b372dff0af4850072"},
};
}
