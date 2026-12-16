#pragma once
#include "Renderer/Mesh.h"
#include "Core/Math.h"
#include <vector>

namespace circus {
using namespace ember;

// Bake the scenery by finish so the floor, pleats and mouldings need only
// one draw per material. All positions are in Ember's Y-up world space.
struct Finish {
    Vec3 color;
    float rough = .42f, metal = 0;
    Vec3 glow = {};
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;

    Finish(Vec3 c, float r=.42f, float m=0, Vec3 e={}) : color(c), rough(r), metal(m), glow(e) {}

    template<class Sample>
    void Grid(int w, int h, Sample sample) {
        for (int j=0; j<=h; ++j) for (int i=0; i<=w; ++i) {
            auto [p,n] = sample(float(i)/w,float(j)/h);
            uint32_t a = uint32_t(vertices.size()), b=a+w+1;
            vertices.push_back({{p.x,p.y,p.z},{n.x,n.y,n.z}});
            if (i<w && j<h) indices.insert(indices.end(),{a,a+1,b,b,a+1,b+1});
        }
    }

    struct Point { Vec3 p,n; };

    // Six patches with samples concentrated in the bevels.
    void Block(Vec3 center, Vec3 size, float radius=0, float yaw=0) {
        Vec3 half=size*.5f, core=half-Vec3(radius);
        Quat q=Quat::FromAxisAngle({0,1,0},yaw);
        int steps=radius>0 ? 13 : 1;
        for(int k=0;k<3;k++) for(float sign : {-1.f,1.f}) {
            int a=(k+1)%3,b=(k+2)%3;
            auto coord=[&](float t,int axis) {
                float f=2*t-1;
                return Sign(f)*(half[axis]-radius*(1-std::fabs(f))*13/12);
            };
            Grid(steps,steps,[&](float u,float v) {
                Vec3 p;
                p[k]=sign*half[k]; p[a]=sign*coord(u,a); p[b]=coord(v,b);
                Vec3 inner=Min(core,Max(-core,p));
                Vec3 n=Normalize(p-inner);
                if(radius==0) { n={}; n[k]=sign; }
                return Point{center+Rotate(q,inner+n*radius),Rotate(q,n)};
            });
        }
    }

    // Revolve a bottom-to-top (radius,height) profile.
    struct Ring { float x,y; operator Vec3() const { return {x,y,0}; } };
    void Turn(Vec3 center, std::initializer_list<Ring> profile, int flutes=0) {
        for(auto p=profile.begin()+1;p!=profile.end();++p) {
            Vec3 d=Vec3(p[0])-Vec3(p[-1]);
            auto slope = [&](const Ring* at) {
                Vec3 sum=Normalize(d);
                if (at>profile.begin() && at+1<profile.end()) {
                    Vec3 before=Normalize(Vec3(*at)-Vec3(at[-1]));
                    Vec3 after=Normalize(Vec3(at[1])-Vec3(*at));
                    if (Dot(before,after)>.74f) sum=Normalize(before+after);
                }
                return sum;
            };
            Vec3 bottom=slope(p-1), top=slope(p);
            Grid(flutes?192:64,1,[&](float u,float v) {
                float t=2*kPi*u;
                Vec3 radial(std::cos(t),0,-std::sin(t)), tangent(radial.z,0,-radial.x);
                Vec3 r=Vec3(p[-1])+d*v;
                Vec3 gradient=Lerp(bottom,top,v);
                float relief=flutes?.014f:0;
                return Point{center+radial*(r.x+relief*std::cos(flutes*t))+Vec3(0,r.y,0),
                    Normalize(radial*gradient.y-Vec3(0,gradient.x,0)+tangent*(relief*flutes*std::sin(flutes*t)*gradient.y/r.x))};
            });
        }
    }

    void Rod(Vec3 a, Vec3 b, float radius) {
        Vec3 axis=Normalize(b-a), x=Normalize(Cross(axis,{0,0,1})), y=Cross(axis,x);
        Grid(16,1,[&](float u,float v) {
            Vec3 n=x*std::cos(2*kPi*u)+y*std::sin(2*kPi*u);
            return Point{Lerp(a,b,v)+n*radius,n};
        });
    }

    void Oval(Vec3 center, Vec3 axes, float angle=0) {
        Quat q=Quat::FromAxisAngle({0,0,1},angle);
        Grid(32,20,[&](float u,float v) {
            float t=2*kPi*u, p=kPi*(v-.5f);
            Vec3 n(std::cos(t)*std::cos(p),std::sin(p),-std::sin(t)*std::cos(p));
            return Point{center+Rotate(q,Mul(n,axes)),Rotate(q,Normalize({n.x/axes.x,n.y/axes.y,n.z/axes.z}))};
        });
    }
};

} // namespace circus
