#pragma once
#include "CircusCast.h"
namespace circus {
struct Set {
    Finish ivory{{1,.95f,.85f},.24f}, mocha{{.58f,.444f,.39f},.27f},
        red{{.87f,.01f,.032f},.3f}, pink{{.98f,.035f,.49f},.32f},
        green{{.18f,.81f,.055f}}, blue{{.044f,.19f,.66f}}, violet{{.39f,.021f,.489f}},
        yellow{{1,.64f,.028f}}, indigo{{.125f,.065f,.284f}}, velvet{{.57f,.009f,.033f},.79f},
        brass{{1,.54f,.096f},.25f,.56f}, bronze{{.6f,.235f,.056f},.34f,.38f},
        stone{{.95f,.73f,.562f}}, wood{{.625f,.268f,.064f}}, dark{{.23f,.072f,.059f}},
        lamp{{1,.64f,.23f},.4f,0,{1.35f,.445f,.082f}},
        leaf{{.29f,.61f,.063f}}, jade{{.088f,.31f,.035f}}, coral{{1,.155f,.062f},.24f};
    std::vector<Finish*> finishes{&ivory,&mocha,&red,&pink,&green,&blue,&violet,&yellow,&indigo,&velvet,
                                  &brass,&bronze,&stone,&wood,&dark,&lamp,&leaf,&jade,&coral};

    void Column(Vec3 c) {
        stone.Turn(c,{{1.25f,0},{1.25f,.56f},{1.21f,.61f},{1.05f,.66f},{.95f,.75f},
                      {.84f,.98f},{.81f,1.24f},{1,1.29f},{1,1.48f},{.77f,1.52f}});
        stone.Turn(c,{{.77f,1.52f},{.69f,14}},24);
        brass.Turn(c,{{1.26f,.18f},{1.26f,.26f},{1.25f,.27f},{1.25f,.29f}});
        bronze.Turn(c,{{.95f,1.24f},{1.01f,1.29f},{1.01f,1.34f}});
    }

    void Star(Vec3 center,float r,float angle) {
        auto corner=[&](int i) {
            float t=angle+i*kPi/5;
            return center+Vec3(std::cos(t),std::sin(t),0)*(r*(i%2?.53f:1.f));
        };
        for(int i=0;i<10;i++) {
            Vec3 a=corner(i),b=corner(i+1);
            brass.Rod(a,b,.074f*r);
            brass.Oval(a,Vec3(.074f*r));
            Vec3 offset(.028f,-.043f,-.055f);
            bronze.Rod(a+offset,b+offset,.09f*r);
        }
    }

    void Curtain(float side) {
        // Gather the cloth at the cord and carry the same folds through the hem.
        auto cloth=[&](float u,float v) {
            float y=12*v, dy=y-4.94f;
            float spread=1-std::exp(-dy*dy*(dy<0?.55f:.053f));
            float x=(side>0?6.97f:5.26f)+side*(2.32f+(u-.5f)*(.67f+(side>0?2.04f:2.8f)*spread));
            return Vec3(x,y,-1.36f+(.083f+.123f*spread)*std::sin(14*kPi*u)+.21f*std::sin(kPi*u));
        };
        velvet.Grid(224,96,[&](float u,float v) {
            float s=side>0?u:1-u;
            Vec3 dx=cloth(s+.0001f,v)-cloth(s-.0001f,v);
            Vec3 dy=cloth(s,v+.0001f)-cloth(s,v-.0001f);
            return Finish::Point{cloth(s,v),Normalize(Cross(dx,dy)*side)};
        });
        float x=(side>0?6.97f:5.26f)+side*2.32f;
        for(int j=-2;j<=2;j++) brass.Oval({x,4.94f+j*.059f,-1.18f},{.415f,.084f,.34f},side*.18f);
        Vec3 knot(x+side*.36f,4.97f,-.95f);
        brass.Rod(knot,knot-Vec3(0,.58f,0),.022f);
        brass.Turn(knot-Vec3(0,.85f,0),{{.11f,0},{.055f,.22f},{.085f,.27f},{.04f,.32f}});
    }

    void Plant(Vec3 c,float scale) {
        auto base=c;
        brass.Turn(base,{{.49f,0},{.49f,.1f},{.42f,.12f},{.42f,.21f},{.49f,.23f},{.49f,.33f},{.32f,.34f}});
        coral.Turn(base,{{.31f,.33f},{.39f,.37f},{.46f,.48f},{.49f,.62f},{.48f,.75f},{.43f,.87f},
                         {.22f,1.12f},{.17f,1.23f},{.17f,1.4f},{.21f,1.43f},{.21f,1.47f},{.155f,1.47f},{.15f,1.25f}});
        for(int i=0;i<11;i++) {
            float a=i*2.4f, len=scale*(.54f+.08f*i);
            Vec3 out(std::cos(a),0,std::sin(a)), across(-out.z,0,out.x);
            (i%2?leaf:jade).Grid(24,20,[&](float u,float v) {
                float t=-2*kPi*u, w=.123f*std::sin(kPi*v);
                Vec3 spine=c+Vec3(0,1.32f+v*(1.68f-len*v*1.32f),0)+out*(v*v*len);
                Vec3 normal=Normalize(Cross(across,out*(2*v*len)+Vec3(0,1.68f-2.64f*len*v,0)));
                Vec3 dir=across*std::cos(t)+normal*std::sin(t);
                return Finish::Point{spine+(across*std::cos(t)+normal*(.32f*std::sin(t)))*w,
                    Normalize(dir+normal*(2.1f*std::sin(t)))};
            });
        }
    }

    void Stage() {
        float yaw=-.68f;
        Quat q=Quat::FromAxisAngle({0,1,0},yaw);
        auto pos=[&](float x,float y,float z) {return Vec3(1.23f,0,4.22f)+Rotate(q,{x,y,z});};
        dark.Block(pos(0,.23f,-3.63f),{12.6f,.46f,7},.05f,yaw);
        wood.Block(pos(0,1.005f,-3.5f),{12.8f,1.18f,7},.135f,yaw);
        bronze.Block(pos(0,.49f,-3.49f),{12.79f,.085f,7},.034f,yaw);
        brass.Block(pos(0,1.456f,-3.493f),{12.8f,.038f,7},.014f,yaw);
        for(int i=-7;i<=7;i++) {
            lamp.Block(pos(i*.79f,.221f,-.125f),{.58f,.155f,.044f},.02f,yaw);
            for(int j : {-1,1}) brass.Oval(pos(i*.79f,.99f+j*.299f,.004f),Vec3(.026f));
        }
        Plant({3.12f,1.595f,2.16f},1);
        Plant({5.02f,1.595f,3.71f},.9f);
        Column({1.5f,1.595f,1.23f});
        wood.Block({1.66f,6.2f,2.57f},{.55f,10,.41f},.055f);
        for(float x : {1.417f,1.507f,1.9f}) brass.Block({x,6.2f,2.78f},{.042f,10,.05f},.017f);
    }

    Cast cast;
    explicit Set(bool withCast = true) : cast(withCast) {
        if (withCast) finishes.insert(finishes.end(),cast.colors.begin(),cast.colors.end());
        for(int x=-14;x<14;x++) for(int z=-10;z<13;z++) {
            Vec3 c=Rotate(Quat::FromAxisAngle({0,1,0},-.112f),{(x+.5f)*2.36f,-.085f,(z+.5f)*2.36f});
            ((x+z)%2?ivory:mocha).Block(c,{2.36f,.17f,2.36f},0,-.112f);
        }
        indigo.Block({0,6,-10},{42,16,.6f});
        for(int i=0;i<19;i++) for(int j=0;j<10;j++)
            ((i+j)%3?indigo:violet).Block({-16+j*1.35f+(i%2)*.675f,i*.68f,-8},{1.34f,.67f,.8f},.05f);
        Column({-9.11f,0,-2.18f});
        green.Block({-2.48f,1,-4.55f},{7.8f,2,5.55f},.23f);
        blue.Block({-2.48f,2.18f,-4.55f},{7.73f,.36f,5.52f},.16f);
        yellow.Block({-2.48f,2.58f,-4.55f},{7.7f,.45f,5.46f},.2f);
        red.Block({-2.57f,6.42f,-4.72f},{6.09f,7.23f,5.17f},.53f,.055f);
        pink.Block({-6.26f,6.45f,-4.92f},{1.43f,7.38f,5.28f},.43f);
        coral.Block({.95f,6.41f,-5.1f},{1.07f,7.2f,4.7f},.36f);
        Finish* toys[]={&green,&violet,&red};
        for(int i=0;i<3;i++) {
            Vec3 p(-7.89f+i*1.56f,.963f,-1.24f+i*.145f);
            indigo.Block(p-Vec3(0,.87f,0),{1.42f,.18f,1.49f},.08f);
            toys[i]->Block(p,{1.54f,1.64f,1.62f},.151f);
            (i==2?yellow:pink).Block(p+Vec3(0,.85f,0),{1.39f,.15f,1.5f},.073f);
        }
        red.Block({-6.66f,2.68f,-2.1f},{1.69f,1.62f,1.63f},.145f,-.085f);
        for(int s : {-1,1}) {
            coral.Oval({-7.23f+s*.155f,2.34f,-.50f},{.194f,.49f,.19f},s*.29f);
            coral.Oval({-7.23f+s*.172f,3.54f,-.50f},{.17f,.345f,.158f},-s*.18f);
        }
        for(int i=0;i<3;i++) coral.Oval({-7.23f,2.76f+i*.24f,-.44f},Vec3(.205f));
        indigo.Block({8,6,-2.28f},{14.7f,13,.45f});
        for(Vec3 s : {Vec3(4.32f,7.66f,1.07f),{5.91f,8.98f,.65f},{6.01f,7.49f,.4f},
                      {5.7f,6.26f,.57f},{4.62f,5.54f,.61f},{6.75f,4.24f,.86f},{5.92f,3.62f,.2f},
                      {7.26f,8.69f,.47f},{3.96f,3.76f,.34f},{5.31f,3.06f,.49f}})
            Star({s.x,s.y,-1.89f},s.z,s.y*.49f);
        Curtain(-1); Curtain(1);
        Stage();
        Plant({-9.27f,0,-1.65f},1);
    }
};
} // namespace circus
