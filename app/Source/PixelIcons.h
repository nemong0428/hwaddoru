#pragma once
#include <JuceHeader.h>
// Every icon in the app is drawn from square cells, like the logo and the Galmuri font.
namespace hw::pixel {
using Rows=std::initializer_list<const char*>;
// '#' fills one cell. The corner is rounded so that the cells stay sharp.
inline void draw(juce::Graphics& g,Rows rows,float left,float top,int cell=2) {
    const int x=juce::roundToInt(left);int y=juce::roundToInt(top);
    for(const char* row:rows) {
        for(int start=0;row[start]!=0;) {
            if(row[start]!='#'){++start;continue;}
            int end=start;while(row[end]=='#')++end;
            g.fillRect(x+start*cell,y,(end-start)*cell,cell);
            start=end;
        }
        y+=cell;
    }
}
inline void centred(juce::Graphics& g,Rows rows,float cx,float cy,int cell=2) {
    const int width=(int)std::strlen(*rows.begin())*cell,height=(int)rows.size()*cell;
    draw(g,rows,cx-width*.5f,cy-height*.5f,cell);
}
inline constexpr Rows down{"####",".##."},right{"#.","##","##","#."},
    folderOpen{"#####",".###.","..#.."},folderClosed{"#..","##.","###","##.","#.."},
    tick{".....#","#...##","##.##.",".###..","..#..."},
    star{"....#....","...###...","...###...","#########",".#######.","..#####..","..#####..",".###.###.",".##...##."},
    starOutline{"....#....","...#.#...","...#.#...","####.####",".#.....#.","..#...#..","..#.#.#..",".#.#.#.#.",".##...##."},
    search{".####..","#....#.","#....#.","#....#.",".####..",".....##","......#"},
    folder{"###.....","########","########","########","########"},
    play{"#...","##..","###.","###.","##..","#..."};
// A marker that points down at an exact position, 11 px wide.
inline void marker(juce::Graphics& g,int x,int top,int body=0) {
    if(body>0)g.fillRect(x-5,top,11,body);
    for(int i=0;i<3;++i)g.fillRect(x-5+i*2,top+body+i*2,11-i*4,2);
}
}
