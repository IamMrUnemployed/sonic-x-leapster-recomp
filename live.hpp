#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "pixel3.hpp"
inline const std::wstring& prefFile(){
    static const std::wstring path=[](){
        wchar_t exe[32768]={};
        GetModuleFileNameW(nullptr,exe,32768);
        std::wstring str=exe;
        return str.substr(0,str.find_last_of(L"\\")+1)+L"upscale.ini";
    }();
    return path;
}
inline int readQuality(){
    FILE *fp=_wfopen(prefFile().c_str(),L"rb");
    if (!fp) return 4;
    char mode[24]={};
    std::fread(mode,1,sizeof(mode)-1,fp);
    std::fclose(fp);
    bool off=std::strncmp(mode,"off",3)==0;
    const char* value=off?mode+3:mode;
    for(int n:{3,4,6,8,16})
        if(std::to_string(n)==value)return off?-n:n;
    if(!strcmp(mode,"original"))return -4;
    return !strcmp(mode,"enhanced")?3:4;
}
inline int quality=readQuality();
inline std::wstring displayPath(){
    auto s=prefFile();
    return s.substr(0,s.find_last_of(L"\\")+1)+L"screen.cfg";
}
struct DisplayConfig {
    int fill=1, cap=0;
    DisplayConfig(){
        if(auto f=_wfopen(displayPath().c_str(),L"rb")){
            int a=1,b=0;
            if(std::fscanf(f,"%d %d",&a,&b)==2){fill=a!=0;cap=b;}
            std::fclose(f);
        }
    }
    void toggle(){
        fill=!fill;
        if(auto f=_wfopen(displayPath().c_str(),L"wb")){
            std::fprintf(f,"%d %d",fill,cap);
            std::fclose(f);
        }
    }
};
inline DisplayConfig screenConfig;
inline int currentFps=-1;
inline bool shouldPresent(int frame,int native){
    int limit=screenConfig.cap;
    if(limit<=0 || limit>=native)return true;
    return (static_cast<long long>(frame)*limit)%native<limit;
}
inline void nextScale(){
    switch(quality){
        case 3:quality=4;break;
        case 4:quality=6;break;
        case 6:quality=8;break;
        case 8:quality=16;break;
        case 16:quality=-16;break;
        default:quality=3;break;
    }
}
inline void showMode(HWND hwnd,const char* title,bool save=false){
    bool ok=true;
    if(save){
        std::string mode=(quality<0?"off":"")+std::to_string(std::abs(quality));
        FILE* fp=_wfopen((prefFile()+L".tmp").c_str(),L"wb");
        ok=false;
        if(fp){
            bool written=std::fputs(mode.c_str(),fp)>=0;
            ok=std::fclose(fp)==0 && written && MoveFileExW((prefFile()+L".tmp").c_str(),prefFile().c_str(),MOVEFILE_REPLACE_EXISTING);
        }
    }
    std::string original=title;
    auto pos=original.find(" |");
    std::string text=original.substr(0,pos);
    text+=" | v2.1 | "+(currentFps<0?std::string("--"):std::to_string(currentFps))+" FPS";
    text+=" | F12: "+(quality<0?std::string("Off"):std::to_string(quality)+"x");
    text+=screenConfig.fill?(original.find("Sonic X")==0?" | F10: Sides":" | F10: Wide"):" | F10: Fit";
    text+=" | F11: Fullscreen";
    if(pos!=std::string::npos)text+=original.substr(pos);
    if(!ok)text+=" (session only)";
    SetWindowTextA(hwnd,text.c_str());
}
inline bool similarPixel(uint32_t a,uint32_t b){
    if(a==b)return true;
    if((a^b)&0xff000000u)return false;
    for(int shift:{0,8,16}){
        int d=int((a>>shift)&255)-int((b>>shift)&255);
        if(d>12 || d< -12)return false;
    }
    return true;
}
template<bool match=false>
inline void doublePixels(const uint32_t* src,int w,int h,uint32_t* dst){
    for(int y=0;y<h;++y){
        const auto row=src+y*w, up=y?row-w:row, down=y+1<h?row+w:row;
        for(int x=0;x<w;++x){
            const auto e=row[x],a=up[x],b=down[x],l=x?row[x-1]:e,r=x+1<w?row[x+1]:e;
            auto p=dst+4*y*w+2*x;
            auto eq=[](uint32_t x,uint32_t y){return match?similarPixel(x,y):x==y;};
            bool edge=!eq(a,b) && !eq(l,r);
            p[0]=edge && eq(l,a)?l:e;
            p[1]=edge && eq(r,a)?r:e;
            p[2*w]=edge && eq(l,b)?l:e;
            p[2*w+1]=edge && eq(r,b)?r:e;
        }
    }
}
inline void scalePixels(const uint32_t* src,int w,int h,uint32_t* result,int factor){
    if(factor==1){std::memcpy(result,src,size_t(w)*h*4);return;}
    if(factor==2){doublePixels<true>(src,w,h,result);return;}
    if(factor==3){pixel3(src,w,h,result);return;}
    static std::vector<uint32_t> passes[3];
    int scale=factor==6?3:2;
    int stage=0;
    while(scale<factor){
        auto& buf=passes[stage++];
        buf.resize(size_t(w)*h*scale*scale);
        if(scale==3)pixel3(src,w,h,buf.data());
        else if(scale==2)doublePixels<true>(src,w,h,buf.data());
        else doublePixels(src,w*(scale/2),h*(scale/2),buf.data());
        src=buf.data();
        scale*=2;
    }
    doublePixels(src,w*(factor/2),h*(factor/2),result);
}
inline void recordFrame(HWND hwnd,const char* title,bool shown){
    static ULONGLONG start=GetTickCount64();
    static unsigned count=0;
    if(shown)++count;
    auto now=GetTickCount64();
    if(now-start>=1000){
        currentFps=int((count*1000+(now-start)/2)/(now-start));
        count=0;start=now;
        showMode(hwnd,title);
    }
}
// Apply a bounded local contrast adjustment to opaque artwork before scaling.
inline const uint32_t* detail(const uint32_t* src,int w,int h,bool alpha){
    static std::vector<uint32_t> out;
    out.assign(src,src+w*h);
    for(int y=1;y<h-1;++y)for(int x=1;x<w-1;++x){
        auto p=src+y*w+x;
        if(alpha && ((p[0]&p[-1]&p[1]&p[-w]&p[w])>>24)!=255)continue;
        uint32_t value=p[0]&0xff000000;
        for(int shift=0;shift<=16;shift+=8){
            auto ch=[shift](uint32_t c){return int((c>>shift)&255);};
            int center=ch(p[0]);
            int delta=(4*center-ch(p[-1])-ch(p[1])-ch(p[-w])-ch(p[w]))/12;
            delta=delta<-14?-14:delta>14?14:delta;
            int result=center+delta;
            value|=uint32_t(result<0?0:result>255?255:result)<<shift;
        }
        out[y*w+x]=value;
    }
    return out.data();
}
