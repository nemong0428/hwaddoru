#pragma once
#include <algorithm>
#include <cmath>

namespace hw {
// Keep room for upcoming events. Derive the view from the current position,
// so a loop, seek or missed frame never leaves accumulated scroll error.
inline double followOffset(double beat,double visible,double end) {
    return std::clamp(beat-visible*.4,0.,std::max(0.,end-visible));
}

// Keep sub-row trackpad motion instead of turning every momentum event into a row.
class TrackScroll {
public:
    void reset() { remainder=0; direction=0; lastTime=0; }
    int move(int first,int maximum,double delta,bool smooth,bool inertial,double timeMs) {
        first=std::clamp(first,0,std::max(0,maximum));
        if (!std::isfinite(delta)||!std::isfinite(timeMs)||delta==0) return first;
        if (maximum<=0){reset();return first;}
        // Inertia can be delivered to another component after focus changes.
        if(inertial&&(!direction||timeMs<lastTime||timeMs-lastTime>250))return first;
        const int nextDirection=delta>0?-1:1;
        if (!inertial && (timeMs-lastTime>250 || nextDirection!=direction)) remainder=0;
        // Momentum belongs to the preceding gesture. A rebound must not reverse it.
        if (inertial && direction!=0 && nextDirection!=direction) return first;
        direction=nextDirection; lastTime=timeMs;
        remainder-=std::clamp(delta,-8.,8.)*(smooth?512.0/40.0:10.0);
        const int rows=(int)std::trunc(remainder);
        remainder-=rows;
        const int next=(int)std::clamp((long long)first+rows,0LL,(long long)maximum);
        if ((next==0 && remainder<0)||(next==maximum && remainder>0)) remainder=0;
        return next;
    }
private:
    double remainder=0,lastTime=0;
    int direction=0;
};
}
