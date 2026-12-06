#pragma once
struct GameWindowLayout {
    int mode=0,width=1280,height=960;
    bool customPosition=false;
    int x=0,y=0;
    bool Valid() const {return mode>=0&&mode<=6&&width>=320&&width<=16384&&height>=200&&height<=16384&&x>=-32768&&x<=32767&&y>=-32768&&y<=32767;}
};
