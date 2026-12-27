#pragma once
#include <cstdint>
#include <algorithm>
// Scale3x: preserve the original center sample, extend matching edges into corners.
inline void pixel3(const uint32_t* src, int w, int h, uint32_t* dst) {
    const int stride = 3*w;
    for (int y=0; y<h; ++y) {
        auto mid=src+y*w, top=mid-(y? w:0), bot=mid+(y+1<h? w:0);
        for (int x=0; x<w; ++x) {
            int l=x?x-1:x, r=x+1<w?x+1:x;
            const auto a=top[l], b=top[x], c=top[r];
            const auto d=mid[l], e=mid[x], f=mid[r];
            const auto g=bot[l], j=bot[x], k=bot[r];
            auto p=dst+3*y*stride+3*x, q=p+stride, s=q+stride;
            if (b==j || d==f) {
                p[0]=p[1]=p[2]=q[0]=q[1]=q[2]=s[0]=s[1]=s[2]=e;
                continue;
            }
            p[0]=d==b?d:e;
            p[1]=((d==b && e!=c)||(b==f && e!=a))?b:e;
            p[2]=b==f?f:e;
            q[0]=((d==b && e!=g)||(d==j && e!=a))?d:e;
            q[1]=e;
            q[2]=((b==f && e!=k)||(j==f && e!=c))?f:e;
            s[0]=d==j?d:e;
            s[1]=((d==j && e!=k)||(j==f && e!=g))?j:e;
            s[2]=j==f?f:e;
        }
    }
}
