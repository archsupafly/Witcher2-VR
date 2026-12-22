#pragma once

#include <algorithm>
#include <cmath>
#include "xrbridge/ipc.h"

namespace w2blade {
constexpr float hiltOffset = xrb::kTrackedSwordHiltOffset;
constexpr float cuttingStart = 0.10f;
constexpr float cuttingEnd = 1.064f;

struct Vec {
    float x, y, z;
    Vec operator+(Vec b) const { return {x+b.x,y+b.y,z+b.z}; }
    Vec operator-(Vec b) const { return {x-b.x,y-b.y,z-b.z}; }
    Vec operator*(float k) const { return {x*k,y*k,z*k}; }
};
inline float Dot(Vec a, Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline bool Valid(Vec v) { return std::isfinite(Dot(v,v)); }
struct Blade { Vec start, end; };

inline Blade ToWorld(const float world[3], const float basis[3][3], const xrb::IpcPose& eye,
                     const xrb::IpcPose& grip, float scale, float start = cuttingStart, float end = cuttingEnd) {
    const Vec forward{-2.f*(grip.qx*grip.qz+grip.qw*grip.qy),
                      -2.f*(grip.qy*grip.qz-grip.qw*grip.qx),
                      2.f*(grip.qx*grip.qx+grip.qy*grip.qy)-1.f};
    const Vec origin{grip.px-eye.px,grip.py-eye.py,grip.pz-eye.pz};
    auto point = [&](float meshZ) {
        const Vec p = origin + forward*(meshZ+hiltOffset);
        return Vec{world[0],world[1],world[2]} +
            Vec{basis[0][0],basis[0][1],basis[0][2]}*(scale*p.x) +
            Vec{basis[1][0],basis[1][1],basis[1][2]}*(-scale*p.z) +
            Vec{basis[2][0],basis[2][1],basis[2][2]}*(scale*p.y);
    };
    return {point(start),point(end)};
}

// Humanoid test target. Distance to an upright capsule over the enemy's feet.
inline float DistanceSquared(Blade blade, Vec feet) {
    const Vec lower = feet + Vec{0,0,0.42f}, upper = feet + Vec{0,0,1.49f};
    const Vec u = blade.end-blade.start, v = upper-lower, w = blade.start-lower;
    const float a=Dot(u,u), b=Dot(u,v), c=Dot(v,v), d=Dot(u,w), e=Dot(v,w);
    const float det = a*c-b*b;
    float s = det > 1e-6f ? std::clamp((b*e-c*d)/det,0.f,1.f) : 0.f;
    float t = std::clamp((b*s+e)/c,0.f,1.f);
    if (a > 1e-6f) s = std::clamp((b*t-d)/a,0.f,1.f);
    const Vec gap = w + u*s - v*t;
    return Dot(gap,gap);
}

inline float SweepDistanceSquared(Blade from, Blade to, Vec feet) {
    const Vec d0=from.end-from.start, d1=to.end-to.start;
    const float len=std::sqrt(Dot(d1,d1));
    if (!(len > 0.01f) || Dot(d0,d1) < -0.5f*len*len) return DistanceSquared(to,feet);
    const Vec step=to.start-from.start;
    constexpr int subdivisions=16;
    float best=DistanceSquared(from,feet);
    for (int i=1;i<=subdivisions;++i) {
        const float t=float(i)/subdivisions;
        const Vec root=from.start+step*t, dir=d0*(1.f-t)+d1*t;
        const float n=std::sqrt(Dot(dir,dir));
        if (n > 0.01f) best=std::min(best,DistanceSquared({root,root+dir*(len/n)},feet));
    }
    return best;
}
} // namespace w2blade

void W2SampleTrackedBlade(const float eyeWorld[3], const float basis[3][3],
                          const xrb::IpcPose& eye, float scale);
