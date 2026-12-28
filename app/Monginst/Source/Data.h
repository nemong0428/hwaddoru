#pragma once
#include <cstdint>
namespace mong {
struct Embedded {
    const unsigned char* bytes;
    int size;
};
}
#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
namespace mong {
inline Embedded resource(int id) {
    auto dll = reinterpret_cast<HMODULE>(&__ImageBase);
    if (auto r = FindResourceW(dll, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)))
        if (auto loaded = LoadResource(dll, r))
            if (auto* p = LockResource(loaded))
                return {static_cast<const unsigned char*>(p), static_cast<int>(SizeofResource(dll, r))};
    return {};
}
inline const auto pianoData = resource(1101);
inline const auto regularData = resource(1102);
inline const auto boldData = resource(1103);
}
#else
extern "C" const unsigned char mnPiano[], mnPianoEnd[], mnRegular[], mnRegularEnd[], mnBold[], mnBoldEnd[];
namespace mong {
inline Embedded spanOf(const unsigned char* first, const unsigned char* end) {
    return {first, static_cast<int>(uintptr_t(end)-uintptr_t(first))};
}
inline const auto pianoData = spanOf(mnPiano, mnPianoEnd);
inline const auto regularData = spanOf(mnRegular, mnRegularEnd);
inline const auto boldData = spanOf(mnBold, mnBoldEnd);
}
#endif
