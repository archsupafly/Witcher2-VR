#include "w2blade.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace w2blade;
    const float eyePosition[3]{10.f,20.f,1.7f};
    const float basis[3][3]{{1,0,0},{0,1,0},{0,0,1}};
    const xrb::IpcPose eye{0,0,0,0,0,0,1};
    const xrb::IpcPose grip{0,-0.35f,0,0,0,0,1};
    const auto blade=ToWorld(eyePosition,basis,eye,grip,1.f);
    assert(std::abs(blade.start.y-20.24f)<1e-4f);
    assert(std::abs(blade.end.y-21.204f)<1e-4f);
    assert(std::abs(blade.end.z-1.35f)<1e-4f);
    const Vec feet{10.f,20.8f,0.f};
    assert(DistanceSquared(blade,feet)<0.001f);
    assert(DistanceSquared(blade,feet+Vec{0.4f,0,0})>0.27f*0.27f);
    assert(DistanceSquared(blade,feet+Vec{0,0,2.f})>0.27f*0.27f);

    const Blade a{blade.start+Vec{-0.5f,0,0},blade.end+Vec{-0.5f,0,0}};
    const Blade b{blade.start+Vec{0.5f,0,0},blade.end+Vec{0.5f,0,0}};
    assert(DistanceSquared(a,feet)>0.27f*0.27f && DistanceSquared(b,feet)>0.27f*0.27f);
    assert(SweepDistanceSquared(a,b,feet)<0.001f);
    assert(SweepDistanceSquared(a,b,{10,22,0})>0.27f*0.27f);

    const float turned[3][3]{{0,1,0},{-1,0,0},{0,0,1}};
    const auto scaled=ToWorld(eyePosition,turned,eye,grip,2.f);
    assert(std::abs(scaled.end.x-7.592f)<1e-4f);
    assert(std::abs(scaled.end.z-1.f)<1e-4f);
    std::puts("Tracked blade world transform, contact, near miss and swept crossing passed");
}
