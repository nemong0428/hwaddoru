#pragma once

namespace hw {
struct ColourSettings {
    int filter=0;                   // 0 off, 1 low-pass, 2 high-pass
    float cutoff=12000, resonance=.707f, drive=0;
    int bits=16, hold=1;            // Sample-and-hold period, in input frames
    float crushMix=0, chorusRate=.35f, chorusDepth=5, chorusMix=0;
    bool bypass=false;

    bool operator==(const ColourSettings&) const=default;
    bool valid() const noexcept {
        return filter>=0&&filter<=2 && cutoff>=20&&cutoff<=20000
            && resonance>=.5f&&resonance<=8 && drive>=0&&drive<=30
            && bits>=2&&bits<=16 && hold>=1&&hold<=64
            && crushMix>=0&&crushMix<=1 && chorusRate>=.05f&&chorusRate<=8
            && chorusDepth>=0&&chorusDepth<=12 && chorusMix>=0&&chorusMix<=1;
    }
    bool active() const noexcept {
        return !bypass && (filter!=0 || drive>0 || crushMix>0 || chorusMix>0);
    }
};
}
