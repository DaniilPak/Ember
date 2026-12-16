#pragma once

// Local modelling units are roughly one hundredth of a character's head.
// Bake each pose with its own facing direction into the shared material batches.
#include "CircusMesh.h"

namespace circus {
struct Cast {
    using V=Vec3;
    Finish ink{{.068f,.021f,.046f},.54f}, hair{{.18f,.042f,.024f}}, white{{1,.976f,.945f},.39f},
        cream{{1,.895f,.795f}}, blush{{.96f,.239f,.248f}}, ruby{{.93f,.025f,.105f},.38f},
        cobalt{{.07f,.163f,.83f},.39f}, gold{{1,.796f,.122f},.32f,.12f,{.12f,.05f,.003f}},
        wine{{.56f,.022f,.103f}}, gum{{.755f,.27f,.266f},.28f}, mouth{{.28f,.035f,.041f}},
        satin{{.126f,.079f,.086f},.3f}, tan{{1,.67f,.445f}}, purple{{.56f,.44f,.84f}},
        patch{{.293f,.187f,.506f}}, rose{{1,.245f,.543f}}, mint{{.22f,.95f,.87f}},
        orange{{1,.371f,.114f}}, petal{{1,.47f,.59f},.35f}, grape{{.34f,.108f,.58f},.31f},
        butter{{1,.803f,.42f},.36f}, azure{{.19f,.68f,.92f},.33f},
        lilac{{.717f,.548f,.867f},.56f}, plum{{.24f,.102f,.338f},.55f},
        lemon{{1,.865f,.364f},.4f}, pupil{{.085f,.036f,.081f},.21f},
        toffee{{.56f,.305f,.121f}}, stitch{{.91f,.638f,.24f}},
        thread{{.72f,.027f,.124f},.72f}, periwinkle{{.57f,.464f,.817f},.71f};
    std::vector<Finish*> colors{&ink,&hair,&white,&cream,&blush,&ruby,&cobalt,&gold,&wine,&gum,
                                &mouth,&satin,&tan,&purple,&patch,&rose,&mint,&orange,&petal,&grape,&butter,&azure,
                                &lilac,&plum,&lemon,&pupil,&toffee,&stitch,&thread,&periwinkle};

    template<class Draw>
    void Pose(V position,float scale,float yaw,Draw draw) {
        std::vector<size_t> starts;
        for(auto* f:colors) starts.push_back(f->vertices.size());
        draw();
        Quat q=Quat::FromAxisAngle({0,1,0},yaw);
        for(size_t j=0;j<colors.size();j++) {
            auto& vertices=colors[j]->vertices;
            for(size_t i=starts[j];i<vertices.size();i++) {
                auto& v=vertices[i];
                V p=position+Rotate(q,{v.position[0],v.position[1],v.position[2]})*scale;
                V n=Rotate(q,{v.normal[0],v.normal[1],v.normal[2]});
                v={{p.x,p.y,p.z},{n.x,n.y,n.z}};
            }
        }
    }

    // Sweep along a quadratic curve. Angular ranges allow adjacent cloth panels.
    void Tube(Finish& f,V a,V b,V c,float r,float mid,float end,float start=0,float arc=1) {
        auto surface=[&](float u,float t) {
            V ab=Lerp(a,b,t),bc=Lerp(b,c,t),axis=Normalize(bc-ab);
            V x=Normalize(Cross(axis,{0,0,1}),{1,0,0}),z=Cross(x,axis);
            float angle=(start+arc*u)*2*kPi;
            float width=Lerp(Lerp(r,mid,t),Lerp(mid,end,t),t);
            return Lerp(ab,bc,t)+(x*std::sin(angle)+z*std::cos(angle))*width;
        };
        f.Grid(arc==1?20:12,16,[&](float u,float t) {
            V du=surface(u+.001f,t)-surface(u-.001f,t);
            V dt=surface(u,t+.001f)-surface(u,t-.001f);
            return Finish::Point{surface(u,t),Normalize(Cross(du,dt))};
        });
    }
    void Line(Finish& f,V a,V b,float r) {
        f.Rod(a,b,r);
        f.Oval(a,V(r)); f.Oval(b,V(r));
    }
    void Bead(Finish& f,V p,float r) { f.Oval(p,V(r)); }

    // A curved oval decal. Polar coordinates let the colour follow the face.
    template<class Surface>
    void Disc(Finish& f,Surface surface,float start=0,float arc=1) {
        Panel(f,10,arc==1?64:16,[&](float r,float t) {
            float a=2*kPi*(start+arc*t);
            return surface(r*std::cos(a),r*std::sin(a));
        });
    }

    void PomniFace() {
        auto face=[](float x,float y,float lift) {
            return V(x,y,60*std::sqrt(Max(.001f,1-x*x/4900-(y-371)*(y-371)/4356))+lift);
        };
        Panel(cream,96,64,[](float u,float v) {
            float a=2*kPi*u,b=(v-.5f)*kPi;
            return V(70*std::sin(a)*std::cos(b),371+66*std::sin(b),60*std::cos(a)*std::cos(b));
        });
        ink.Oval({0,370,-17},{74,65,55});
        for(float s:{-1.f,1.f}) {
            Disc(blush,[&](float x,float y){return face(s*46+11*x,348+6*y+s*5*x,.57f);});
            float cx=s*30,cy=378-s*2,rx=s<0?28:24,ry=s<0?27:25;
            auto eye=[&](float x,float y,float lift) {
                return face(cx+x*rx,cy+y*ry,lift+9*(1-x*x-y*y));
            };
            Disc(ink,[&](float x,float y){return eye(x*1.035f,y*1.035f,1.65f);});
            Disc(white,[&](float x,float y){return eye(x*.963f,y*.958f,2);});
            auto iris=[&](float x,float y,float lift) {
                return eye(-.396f+x*.417f,.22f+y*.427f,lift);
            };
            Disc(ink,[&](float x,float y){return iris(1.12f*x,1.12f*y,2.48f);});
            for(int j=0;j<6;j++) Disc(j%2?ruby:cobalt,[&](float x,float y){
                return iris(x,y,2.95f);
            },j/6.f+.036f,1/6.f);
            Disc(white,[&](float x,float y){return iris(.81f+.25f*x,-.16f+.066f*y,3.45f);});
            for(int j=-1;j<=1;j++) {
                float a=s*1.53f+j*.71f;
                V p=eye(std::cos(a),std::sin(a),2);
                Line(ink,p,p+V(3*std::cos(a),3*std::sin(a),0),.72f);
            }
            Tube(ink,face(s*6,417,27),face(s*9,411,23),face(s*43,409,7),.93f,1.08f,.14f);
            Tube(ink,face(s*7,354,1),face(s*9,350,1),face(s*13,348,1),.12f,.51f,.08f);
            Tube(ink,{s*55,402,13},{s*68,361,21},{s*73,303,24},9,12,15);
            Tube(pupil,{s*4,433,23},{s*8,420,51},{s*12,406+s*3,54},9,13,10);
        }
        auto lip=[&](float x,float y,float k,float lift){
            return face(10*x*k,323-1.7f*x*x+3.15f*y*k,lift);
        };
        Disc(ink,[&](float x,float y){return lip(x,y,1.08f,1);});
        Disc(white,[&](float x,float y){return lip(x,y,.82f,1.5f);});
    }

    void JesterCap() {
        // Each half has an independent crown and sag, meeting at the centre seam.
        for(float s:{-1.f,1.f}) {
            V bell(s<0?-182:127,s<0?375:349,0);
            auto hood=[&](float u,float t){
                float a=2*kPi*u*s;
                float x=bell.x*(1-(1-t)*(1-t));
                float peak=s<0?543:521;
                float y=(1-t)*(1-t)*426+2*(1-t)*t*peak+t*t*bell.y;
                float radius=(1-t)*(52+(s<0?24:65)*t)+2;
                return V(x,y+radius*std::sin(a),radius*1.17f*std::cos(a)-9*(1-t));
            };
            for(int j=0;j<4;j++) Panel((j%2)==(s>0)?ruby:cobalt,24,48,[&](float u,float v){
                return hood((u+j)*.25f+.05f+.093f*v,v);
            });
            Bead(gold,bell,10.8f);
        }
        Wire(gold,[](float t){
            float a=kPi*t;
            return V(-73*std::cos(a),357+78*std::sin(a),21+27*std::sin(a));
        },7.2f,80);
    }

    void Puff(V center,V size,float angle, float phase) {
        for(int j=0;j<8;j++) Panel(j%2?ruby:cobalt,12,26,[&](float u,float v){
            float a=(j+u+phase)*kPi/4,b=(v-.5f)*kPi;
            float r=std::cos(b)*(1+.035f*std::sin(kPi*u));
            return center+Rotate(Quat::FromAxisAngle({0,0,1},angle),
                Mul(size,{r*std::sin(a),std::sin(b),r*std::cos(a)}));
        });
    }

    void Pomni() {
        PomniFace();
        JesterCap();
        for(float s:{-1.f,1.f}) {
            Panel(s<0?cobalt:ruby,48,48,[&](float u,float t) {
                float a=(u+(s<0?-1:0))*kPi;
                float width=40+6*std::cos(2*kPi*t)-24*std::exp(-t*24);
                return V(width*std::sin(a),155+158*t,width*.87f*std::cos(a));
            });
            Puff({s*58,282,0},{29,36,32},s*.29f,s<0?.51f:-.47f);
            Puff({s*29,165,0},{27,29,30},s*.44f,s<0?.51f:-.47f);
            gold.Oval({s*65,253,0},{21,8,23},s*.17f);
            gold.Oval({s*25,143,0},{17,7,19},-s*.24f);
            Tube(gold,{s*4,155,22},{s*26,202,43},{s*49,197,9},3,7,4);
            Panel(gold,16,16,[&](float u,float v){
                float t=s>0?u:1-u;
                return V(s*(2+31*t),276+19*t+23*v,44-11*t*t-4*v);
            });
            Tube(cream,{s*65,254,0},{s*63,223,1},{s*64,194,4},6,5.3f,6);
            gold.Oval({s*64,195,4},{15,8,16},s*.18f);
            Finish& glove=s<0?ruby:cobalt;
            glove.Oval({s*65,177,6},{16,19,14},-s*.18f);
            for(int j=0;j<3;j++) {
                V tip(s*(60+10*j),146.f+j*5,11);
                Tube(glove,{s*(57+8*j),175,9},{s*(55+9*j),153,14},tip,6,6.7f,5);
                Bead(glove,tip,5);
            }
            Line(glove,{s*55,178,15},{s*51,165,16},6);
            V knee(s*21,107,5),ankle(s<0?-41:25,52,3);
            Line(cream,{s*25,145,0},knee,6.8f);
            Line(cream,knee,ankle,6.6f);
            Tube(gold,ankle-V(0,17,0),ankle,ankle+V(0,14,0),18,12,13);
            gold.Oval(ankle+V(0,12,0),{13.5f,3,14});
            Disc(s<0?cobalt:ruby,[&](float x,float z){return V(ankle.x+23*x,0,10+34*z);});
            Disc(gold,[&](float x,float z){return ankle+V(13*x,14,-13*z);});
            Panel(s<0?cobalt:ruby,56,32,[&](float u,float t){
                float a=u*2*kPi,w=1-.43f*t*t;
                return V(ankle.x+23*w*std::sin(a),40*t,10+34*w*std::cos(a)-7*t);
            });
        }
        Bead(gold,{0,253,39},15); Bead(gold,{0,231,35},13);
    }

    void Caine() {
        // One foot on the apron, the other pulled back.
        Line(satin,{0,160,0},{69,103,5},18);
        Tube(satin,{69,103,5},{105,55,4},{128,17,9},16,14,8);
        satin.Oval({144,11,16},{30,11,19},-.16f);
        Line(satin,{-16,166,0},{-92,184,7},17);
        Line(satin,{-92,184,7},{-75,109,5},13);
        satin.Oval({-68,94,12},{12,28,19},-.09f);
        for(float s:{-1.f,1.f}) {
            Tube(wine,{s*19,219,-9},{s*36,151,-21},{s*55-34,58,-38},22,32,1);
            Tube(gold,{s*18,180,-7},{s*28-22,120,-18},{s*38-35,54,-31},13,18,1);
        }
        Tube(wine,{-6,153,0},{12,250,0},{-6,310,0},39,19,64);
        satin.Oval({-5,265,33},{42,58,17},.16f);
        cream.Oval({-4,269,45},{28,45,9},.16f);
        for(int i=0;i<3;i++) Bead(wine,{-2.f-i*2,248.f+16*i,54},3);
        for(float s:{-1.f,1.f}) {
            Tube(satin,{s*43,306,30},{s*32,248,42},{3,214,37},10,7,2);
            wine.Oval({s*14-7,291,55},{16,9,8},s*.38f);
            Tube(wine,{s*18,192,6},{s*25,173,22},{s*42,137,24},18,17,1);
        }
        Bead(ruby,{-7,291,59},7);
        Line(wine,{-48,303,1},{-98,346,2},19);
        Line(wine,{-98,346,2},{-157,356,12},16);
        Line(wine,{51,285,0},{121,209,9},17);
        Line(wine,{121,209,9},{75,203,42},15);
        Line(satin,{-238,330,32},{-110,370,23},5);
        Bead(gold,{-106,371,23},17);
        for(V hand:{V(-164,361,31),V(62,202,49)}) {
            white.Oval(hand,{27,22,18},.24f);
            for(int j=0;j<4;j++) white.Oval(hand+V(-17.f+j*10,0,12),{7,16,9},.31f);
            white.Oval(hand+V(15,9,11),{12,8,10});
        }
        // Separate gums, curved rows of teeth and mismatched irises.
        mouth.Oval({56,315,16},{97,30,67},-.25f);
        gum.Oval({56,302,15},{97,33,68},-.25f);
        gum.Oval({49,465,13},{108,39,73},.13f);
        mouth.Oval({49,452,13},{101,15,68},.13f);
        for(int j=-7;j<=7;j++) {
            float t=j*.217f,x=std::sin(t),z=std::cos(t);
            white.Oval({49+95*x,442+17*x-9*z,13+65*z},{14,24,15},.13f);
            white.Oval({56+89*x,332-24*x-20*z,16+58*z},{14,18,14},-.22f);
        }
        for(float s:{-1.f,1.f}) {
            V p(62+s*33,375+s*9,63);
            float r=s<0?37:31;
            Bead(white,p,r);
            V pupil=p+Normalize({.32f,-.5f,1})*(r-3);
            Bead(s<0?cobalt:mint,pupil,13);
            Bead(ink,pupil+V(3,-1,6),8);
            Bead(white,pupil+V(4,2,13),2.4f);
        }
        V brim(-18,501,5),up(-.34f,.94f,0);
        satin.Oval(brim,{74,15,63},.348f);
        Tube(satin,brim,brim+up*48,brim+up*97,34,37,54);
        satin.Oval(brim+up*97,{54,5,54},.348f);
        Tube(ruby,brim+up*10,brim+up*21,brim+up*31,36,38,39);
    }

    // Three intertwined strands follow each lock from the parting to its tip.
    void Yarn(V a,V b,V c,float radius,float phase) {
        auto path=[&](float t){return Lerp(Lerp(a,b,t),Lerp(b,c,t),t);};
        for(int strand=0;strand<3;strand++) {
            auto ply=[&](float t){
                V axis=Normalize(path(t+.001f)-path(t-.001f));
                V x=Normalize(Cross(axis,{0,0,1})),z=Cross(axis,x);
                float angle=phase+strand*2*kPi/3+t*8*kPi;
                return path(t)+(x*std::cos(angle)+z*std::sin(angle))*(.42f*radius);
            };
            Finish& f=strand==1?wine:thread;
            Wire(f,ply,radius*.6f,56);
            Bead(f,ply(1),radius*.6f);
        }
    }

    void DollHead() {
        tan.Oval({0,160,0},{22,21,20});
        wine.Oval({0,161,-6},{24,22,17});
        for(float s:{-1.f,1.f}) {
            for(int i=0;i<14;i++) {
                float a=2*kPi*i/14;
                V root(s*1.8f,179,6*std::sin(a));
                V bend(s*(26+5*std::cos(a)),184+4*std::cos(a),19*std::sin(a));
                V tip(s*(30+10*std::cos(a)),143+4*std::sin(a*3)+5*std::cos(a),18*std::sin(a));
                Yarn(root,bend,tip,2.32f,a);
            }
            for(int i=0;i<3;i++) {
                Yarn({0,180,3},{s*(5+7*i),183.f-i*2,17},
                     {s*(2+6*i),171.f+i,17.f-i*2},1.98f,i);
                Yarn({0,180,2},{s*17,187.f-i*2,2},{s*(29+4*i),182.f-6*i,4},1.58f,i);
            }
            Tube(periwinkle,{s*1,181,1},{s*7,187,0},{s*14,191,-1},2,6,7);
            periwinkle.Oval({s*14,191,-1},{3,7,7},s*.58f);
            Tube(patch,{s*2,181,3},{s*7,186,5},{s*13,190,6},.22f,1.3f,.12f);
            gum.Oval({s*14,154,14},{3.6f,1.9f,1.05f},.26f*s);
        }
        Bead(patch,{0,181,1},4);
        // Recessed indigo button and crossed cord.
        V button(-9,161,18.6f);
        patch.Oval(button,{8.35f,8.35f,2});
        cobalt.Oval(button+V(0,0,1),{7.6f,7.6f,1.6f});
        Wire(periwinkle,[&](float t){return button+V(7.53f*std::cos(2*kPi*t),7.53f*std::sin(2*kPi*t),1.4f);},.72f,56);
        for(float s:{-1.f,1.f}) {
            V a=button+V(-3,s*3,2.52f),b=button+V(3,-s*3,2.52f);
            Bead(ink,a,1.31f);Bead(ink,b,1.31f);
            Tube(hair,a,button+V(0,0,4.2f+s*.86f),b,.95f,1.16f,.95f);
        }
        ink.Oval({10,162,17},{6.68f,9.34f,4.21f},.14f);
        cream.Oval({10.18f,162,17.39f},{6.3f,8.91f,4.21f},.14f);
        pupil.Oval({13.5f,162,20.95f},{1.69f,3.55f,1.02f},.03f);
        Bead(white,{13.8f,163.4f,21.93f},.46f);
        Tube(hair,{4,170,18},{9,174,19},{16,168,16},.26f,.99f,.19f);
        Tube(hair,{-16,170,15},{-9,174,19},{-4,171,18},.17f,.88f,.24f);
        blush.Block({1,155.5f,19.8f},{4.2f,4.2f,2.6f},.48f);
        Tube(hair,{-3,150,17.56f},{2,149,17.7f},{6,151.2f,17.5f},.31f,.55f,.28f);
    }

    void Ragatha() {
        DollHead();
        auto skirt=[](float a,float t,float lift) {
            float r=18+26*(1-t*t)+1.14f*(1-t)*std::cos(16*a)+lift;
            return V(r*std::sin(a),36+71*t+.65f*std::sin(12*a)*(1-t),r*.8f*std::cos(a));
        };
        Panel(periwinkle,144,48,[&](float u,float v){return skirt(2*kPi*u,v,0);});
        Panel(cream,192,6,[&](float u,float v){
            return skirt(2*kPi*u,(v*4-2.2f-.91f*std::cos(48*kPi*u))/71,-.85f);
        });
        // Sew the four edges of each patch along the pleated surface.
        auto mend=[&](float a,float h,float width,float height,float slope) {
            auto piece=[&](float u,float v,float lift){
                return skirt(a+(u-.5f)*width+.064f*(v-.5f),h+(v-.5f)*height+slope*(u-.5f),lift);
            };
            Panel(patch,24,16,[&](float u,float v){return piece(u,v,.27f);});
            for(int i=0;i<7;i++) for(float side:{0.f,1.f}) {
                float t=(i+.5f)/7;
                Line(plum,piece(t,side-.029f,.46f),piece(t+.019f,side+.045f,.46f),.17f);
                Line(plum,piece(side-.024f,t,.46f),piece(side+.032f,t+.01f,.46f),.17f);
            }
        };
        mend(-.48f,.26f,.72f,.32f,.042f);
        mend(.79f,.52f,.43f,.24f,-.054f);
        mend(-2.38f,.5f,.55f,.26f,.02f);
        for(float s:{-1.f,1.f}) {
            Line(tan,{s*10,13,0},{s*10,51,0},7.5f);
            hair.Oval({s*11,8,4},{10.35f,8,15});
            satin.Oval({s*11,2.45f,4},{10,2.45f,15});
            periwinkle.Oval({s*19,126,0},{10,15,12},s*.18f);
            cream.Oval({s*21,115,2},{8,4,10},s*.16f);
            Panel(cream,12,10,[&](float u,float v){
                float t=s>0?u:1-u;
                return V(s*(1+12*t+2*v),133+7*v-3*std::sin(kPi*t),15.4f-t*t*3-v);
            });
        }
        periwinkle.Oval({0,122,0},{20,19,14});
        periwinkle.Oval({0,106,0},{20,6,15});
        patch.Block({8,123,12.45f},{10,7,2.24f},.63f,-.23f);
        patch.Block({-10,128,11.59f},{7,5,2.14f},.42f,.34f);
        // Arms fold across the waist, with one hand holding the opposite elbow.
        Tube(tan,{-21,116,3},{-25,103,17},{-16,88,27},5.8f,4.9f,3.6f);
        Tube(tan,{21,115,3},{21,104,16},{-12,105,24},5.6f,5,3.6f);
        tan.Oval({-15,105,24},{7,4.6f,5});
        tan.Oval({-15,88,27},{5.5f,6,4.8f});
        for(int i=0;i<3;i++) {
            Line(tan,{-13.f-i*2,106,27},{-19.f-i*1.3f,103.f-i*1.9f,26},1.56f);
            Line(tan,{-18.f+i*3,88,29},{-17.f+i*3,82.f+.65f*i,30},1.54f);
        }
        Line(tan,{-17,108,25},{-21,108,23},2);
        Line(tan,{-11,90,28},{-9,86,30},1.9f);
    }

    // Smooth parametric patches for the curved face, bib and shoulder straps.
    template<class Surface>
    void Panel(Finish& f, int w, int h, Surface surface) {
        f.Grid(w,h,[&](float u,float v){
            V du=surface(u+.0005f,v)-surface(u-.0005f,v);
            V dv=surface(u,v+.0005f)-surface(u,v-.0005f);
            return Finish::Point{surface(u,v),Normalize(Cross(du,dv))};
        });
    }

    void JaxFace() {
        const V center(0,231,0);
        Quat tilt=Quat::FromAxisAngle({0,0,1},.111f);
        auto local=[&](V p){return center+Rotate(tilt,p);};
        for(float s:{-1.f,1.f}) {
            V base=local({s*11,10,0}),tip=local({s*19,52,-2});
            Tube(lilac,base,local({s*15,32,0}),tip,3.65f,4.35f,5.5f);
            lilac.Oval(tip,{5.5f,8,5.5f},.111f-s*.18f);
        }
        Panel(lilac,112,64,[&](float u,float v){
            float a=2*kPi*u,b=(v-.5f)*kPi;
            return local({20*std::sin(a)*std::cos(b),15.3f*std::sin(b),15*std::cos(a)*std::cos(b)});
        });
        auto face=[&](float x,float y,float relief){
            return local({x,y,15*std::sqrt(Max(.001f,1-x*x/400-y*y/(15.3f*15.3f)))+relief});
        };
        for(float s:{-1.f,1.f}) {
            // Panel boundaries follow the skull so the pupil terminates at each lid.
            auto eye=[&](float t,float v,float size,float lift){
                float x=9.35f*s+7.62f*t*size;
                float aperture=std::pow(Max(0,1-t*t*t*t),.48f);
                float y=3.1f+s*t*.18f+size*(v-.5f)*6.55f*aperture;
                return face(x,y,lift+1.32f*(1-t*t)*4*v*(1-v));
            };
            Panel(plum,64,18,[&](float u,float v){return eye(2*u-1,v,1.057f,.13f);});
            float edge[]={-1,-.47f,.54f,1};
            for(int j=0;j<3;j++)
                Panel(j==1?pupil:lemon,32,20,[&](float u,float v){
                    return eye(Lerp(edge[j],edge[j+1],u),v,1,.38f);
                });
            for(float v:{0.f,1.f}) Wire(lilac,[&](float t){
                return eye(std::sin(kPi*(t-.5f)),v,1.082f,.15f);
            },v==0?.32f:.18f,64);
        }

        // Tapered smile, with individually curved enamel seams.
        auto smile=[&](float t,float v,float size,float lift){
            float x=t*15.25f*size;
            float top=-2.56f+1.38f*t*t;
            float height=9.5f*std::pow(Max(0,1-t*t),.56f);
            float y=top-height*(.5f+(.5f-v)*size);
            return face(x,y,lift+1.45f*(1-t*t)*4*v*(1-v));
        };
        Panel(plum,96,28,[&](float u,float v){return smile(2*u-1,v,1.055f,.21f);});
        Panel(lemon,96,32,[&](float u,float v){return smile(2*u-1,v,1,.42f);});
        for(float x:{-.64f,-.226f,.226f,.64f}) Wire(toffee,[&](float v){
            return smile(x*(.97f+.065f*std::sin(kPi*v)),v,1,.46f);
        },.075f);
        Wire(lilac,[&](float u){return smile(2*u-1,1,1.055f,.38f);},.335f,80);
    }

    void JaxGlove(float s,V wrist) {
        auto point=[&](float x,float y,float z){return wrist+V(x*s,y,z);};
        lemon.Oval(wrist,{2.5f,6.1f,5.2f},s*.42f);
        lemon.Oval(point(8,1,1),{9.2f,5.9f,4.9f},-.055f*s);
        // Three fingertips curl over the opposite forearm.
        for(int j=0;j<3;j++) {
            V a=point(8+j*2.9f,1-j*.5f,3.1f-j*2.65f);
            V b=point(14+j*3.4f,-1+j*1.f,4.4f-j*2.8f);
            V c=point(11+j*3.8f,-9+j*1.75f,3.7f-j*2.75f);
            Tube(lemon,a,b,c,3.2f,2.85f,2.08f);
            Bead(lemon,c,2.08f);
            float x=5.2f+j*2.2f;
            Wire(stitch,[&](float u){
                float dx=x+1.3f*u-8,dy=3.15f-j*.75f-.74f*u*u;
                return point(8+dx,1+dy,1+4.9f*std::sqrt(Max(0,1-dx*dx/85-dy*dy/35)));
            },.13f,12);
        }
        Tube(lemon,point(9,3,-1),point(17,7,-2),point(19,0,-3),3.3f,2.9f,2.25f);
        Bead(lemon,point(19,0,-3),2.25f);
    }

    void Jax() {
        JaxFace();
        // Continuous neck and shoulders with an elliptical torso.
        auto body=[](float a,float y) {
            float w=12.5f+2.1f*std::sin((y-169)*.056f);
            float neck=Clamp((y-188)/16,0,1);
            float blend=neck*neck*(3-2*neck);
            w=Lerp(w,3.1f,blend);
            return V(w*std::sin(a),y,w*(.68f+.32f*blend)*std::cos(a));
        };
        Panel(lilac,64,72,[&](float u,float v){return body(u*2*kPi,156+64*v);});
        for(float s:{-1.f,1.f}) {
            Tube(rose,{s*18,12,0},{s*12,73,0},{s*6,136,0},11,3.2f,7.6f);
            rose.Oval({s*18,15,0},{11.5f,3,11.5f});
            lilac.Oval({s*18,6.6f,5},{13,6.6f,15});
            for(int i=-1;i<=1;i++) lilac.Oval({s*18+7*i,5,15},{5.6f,5,8});
            V elbow(s*18,s<0?161.f:169.f,9);
            // Sweep across the shoulder and down the arm along one cubic.
            auto arm=[&](float t) {
                V a=Lerp(V(s*6,192,0),V(s*16,197,0),t);
                V b=Lerp(V(s*16,197,0),V(s*18,191,2),t);
                V c=Lerp(V(s*18,191,2),elbow,t);
                return Lerp(Lerp(a,b,t),Lerp(b,c,t),t);
            };
            Panel(lilac,36,40,[&](float u,float t){
                V axis=Normalize(arm(t+.001f)-arm(t-.001f));
                V x=Normalize(Cross(axis,{0,0,1})),z=Cross(x,axis);
                float a=2*kPi*u;
                return arm(t)+(x*std::sin(a)+z*std::cos(a))*(3.8f+2.1f*(1-t)*(1-t));
            });
            Bead(lilac,elbow,3.8f);
            V cuff(-s*9,s<0?177.f:171.f,s<0?22.f:15.f);
            Tube(lilac,elbow,{s*12,elbow.y+1,15},cuff,3.8f,4.05f,3.65f);
            JaxGlove(-s,cuff);
            // Flat ribbon rolls over the shoulder and returns to the rear bib.
            Panel(petal,14,48,[&](float u,float v){
                float t=v*kPi, x=s*(7.7f+1.3f*std::sin(t))+(u-.5f)*4.2f;
                float y=165+33.9f*std::sin(t);
                float w=12.5f+2.1f*std::sin((y-169)*.056f);
                float z=.68f*std::sqrt(Max(0,w*w-x*x))+.72f+.26f*std::sin(kPi*u);
                return V(x,y,z*std::tanh(3.25f*std::cos(t)));
            });
            Bead(gold,{s*7.6f,165,9.4f},2.35f);
        }
        rose.Oval({0,143,0},{15,22,11});
        rose.Block({0,156,0},{24,22,18},3.6f);
        petal.Block({0,153,9.1f},{13,9,1.2f},.58f);
        for(int i=0;i<6;i++) Line(rose,{-5.4f+i*2,156,9.8f},{-4.4f+i*2,156,9.8f},.12f);
    }

    // Sweep small round wires along a path in the character's local frame.
    template<class Path>
    void Wire(Finish& f,Path path,float radius,int steps=32) {
        f.Grid(12,steps,[&](float u,float t) {
            V axis=Normalize(path(t+.0005f)-path(t-.0005f));
            V right=Normalize(Cross(axis,{0,0,1}),{1,0,0});
            float a=u*2*kPi;
            V n=right*std::cos(a)+Cross(axis,right)*std::sin(a);
            return Finish::Point{path(t)+n*radius,n};
        });
    }

    void ZoobleFace() {
        V corners[]={{-55,218,0},{26,187,0},{28,239,0}};
        V depth(0,0,10);
        for(float s:{-1.f,1.f}) {
            (s>0?petal:rose).Grid(1,1,[&](float u,float v) {
                V p=Lerp(corners[0],Lerp(corners[1],corners[2],s>0?v:1-v),u);
                return Finish::Point{p+depth*s,{0,0,s}};
            });
        }
        for(int j=0;j<3;j++) {
            V a=corners[j],b=corners[(j+1)%3];
            petal.Grid(1,1,[&](float u,float v) {
                return Finish::Point{Lerp(a,b,u)+depth*(2*v-1),Normalize(Cross(b-a,depth))};
            });
            Line(rose,a+depth,b+depth,.62f);
            Line(petal,a-depth,b-depth,.62f);
            Line(petal,a-depth,a+depth,.62f);
        }
        wine.Oval({27,213,0},{.86f,2.6f,2.6f});
        ink.Oval({27.65f,213,0},{.5f,1.7f,1.7f});

        // A tilted lower lid follows the eye sphere, with a raised outer rim.
        V left(-31,214,16),right(14,213,12);
        auto eye=[&](V c,float r,float tilt) {
            Quat q=Quat::FromAxisAngle({0,0,1},tilt);
            auto normal=[&](float t,float lat) {
                return Rotate(q,{std::sin(t)*std::cos(lat),std::sin(lat),std::cos(t)*std::cos(lat)});
            };
            white.Grid(64,40,[&](float u,float v) {
                V n=normal(2*kPi*u,(v-.5f)*kPi);
                return Finish::Point{c+n*r,n};
            });
            grape.Grid(64,22,[&](float u,float v) {
                V n=normal(2*kPi*u,Lerp(-kPi*.5f,-.235f,v));
                return Finish::Point{c+n*(r+.41f),n};
            });
            Wire(grape,[&](float t){return c+normal(2*kPi*t,-.235f)*(r+.36f);},.46f,72);
        };
        eye(left,14.8f,.14f); eye(right,8.9f,.12f);
        auto spiral=[&](float t) {
            float a=t*4.95f*kPi,r=.25f+t*4.04f;
            float x=-1.2f+r*std::cos(a),y=-.53f+r*std::sin(a);
            return left+V(x,y,std::sqrt(14.85f*14.85f-x*x-y*y));
        };
        Wire(ink,spiral,.36f,138);
        Bead(ink,spiral(0),.4f);
        ink.Oval(right+V(-1.3f,-1.04f,8.65f),{2.36f,2.95f,.65f},.14f);
        Tube(ink,{-51,227,26},{-24,231,25},{-21,233,18},.06f,.51f,.66f);
        Line(ink,{-21,233,18},{-22,234.5f,18},.48f);
        Tube(ink,{4,224,16},{4,220,18},{23,222,15},.45f,.89f,.08f);
        Tube(ink,{2,223,15},{2,221,15},{3,220,15},.18f,.28f,.1f);
        Tube(ink,{4,206,16},{13,211,27},{25,209,15},.48f,.64f,.38f);
        Line(ink,{14,210,21},{13.7f,207,20},.38f);
        Tube(ink,{7,203,11},{9,201,11},{12,201,11},.15f,.33f,.06f);

        V fork(-30,244,0);
        Line(gold,{-13,223,0},fork,1.57f);
        Line(gold,fork,{-44,245,0},1.48f);
        Line(gold,fork,{-30,259,0},1.48f);
        auto curl=[](float t) {
            if(t<0) return V(16+t*18,257+90*t,1);
            float a=kPi-6.8f*t,r=13-9.5f*t;
            return V(29+r*std::cos(a),257+r*std::sin(a),1);
        };
        for(int i=-5;i<12;i++) {
            float a=i<0?i*.06f:i/12.f,b=i<0?(i+1)*.06f:(i+1)/12.f;
            Wire(i%2?cream:wine,[&](float t){return curl(Lerp(a,b,t));},1.92f,12);
        }
        Bead(wine,curl(1),1.92f);
        Tube(grape,{-6,178,0},{-1,186,0},{-11,203,0},1.7f,2,1.8f);
        white.Oval({-6,178,0},{4.5f,2.6f,4.5f});
    }

    void Zooble() {
        ZoobleFace();
        // Paint the dots on the curved bean using the same surface coordinates.
        auto bean=[](float a,float b) {
            float h=std::sin(b),w=std::cos(b)*(1-.15f*h);
            return V(-5*h-3*h*h,138+41*h,0)+V(19*w*std::sin(a),0,17*w*std::cos(a));
        };
        auto sample=[&](float a,float b,float lift) {
            V n=Normalize(Cross(bean(a+.001f,b)-bean(a-.001f,b),bean(a,b+.001f)-bean(a,b-.001f)));
            return Finish::Point{bean(a,b)+n*lift,n};
        };
        butter.Grid(72,56,[&](float u,float v){return sample(2*kPi*u,(v-.5f)*kPi,0);});
        for(int row=-2;row<=2;row++) for(int i=0;i<6;i++) {
            float a=i*kPi/3+.53f*(row%2)+.14f,b=row*.465f;
            blush.Grid(5,32,[&](float u,float v) {
                return sample(a+.308f*u*std::cos(2*kPi*v)/std::cos(b),b+.15f*u*std::sin(2*kPi*v),.105f);
            });
        }
        // Cloud-patterned wing and the separate key loop.
        auto wing=[](float u,float v) {
            float t=v*2*kPi,w=std::sin(kPi*u);
            return V(-15-48*u,165+18*u-31*u*u,0)+V(0,9*std::cos(t),5*std::sin(t))*(w+.25f*(1-u));
        };
        auto feather=[&](float u,float v,float lift) {
            V n=Normalize(Cross(wing(u+.001f,v)-wing(u-.001f,v),wing(u,v+.001f)-wing(u,v-.001f)));
            return Finish::Point{wing(u,v)+n*lift,n};
        };
        azure.Grid(48,36,[&](float u,float v){return feather(u,v,0);});
        for(V mark:{V(.33f,.17f,.14f),{.62f,.34f,.13f},{.83f,.18f,.085f}}) {
            for(int i=-1;i<=1;i++) white.Grid(4,20,[&](float u,float v){
                return feather(mark.x+i*.062f+mark.z*.72f*u*std::cos(v*2*kPi),
                    mark.y+.03f*std::abs(i)+.065f*u*std::sin(v*2*kPi),.13f);
            });
        }
        Wire(grape,[](float t){return V(-22+9*std::cos(2*kPi*t),153+11*std::sin(2*kPi*t),13);},2.6f,48);
        grape.Oval({-22,141,13},{6,7,4});
        white.Oval({9,167,5},{3,4,4});
        V joints[]={{9,167,5},{17,163,6},{18,157,7},{31,155,8},{24,145,9},{37,144,10},{35,136,11}};
        for(int j=1;j<7;j++) Line(rose,joints[j-1],joints[j],1.65f);
        // Telescoping forearm, jointed palm and pointed fingers.
        V elbow(35,136,11),wrist(6,124,23);
        for(int i=0;i<3;i++) {
            V a=Lerp(elbow,wrist,i/3.f),b=Lerp(elbow,wrist,(i+1)/3.f);
            Tube(azure,a,(a+b)*.5f,b,7-i*.65f,6.6f-i*.65f,5.9f-i*.65f);
            Bead(azure,a,6.75f-i*.65f);
        }
        Line(grape,wrist,{-9,129,25},6);
        for(int j=0;j<3;j++) {
            V base(-12.f+j*2,126+j*2.f,29+j*1.f),tip=base+V(-9+j*2.f,5+j*2.f,0);
            Line(grape,base,tip,2.4f);
            Tube(grape,tip,tip+V(-2,5,0),tip+V(-4+j*2.f,10,0),2.6f,1.1f,.04f);
        }
        Line(grape,{0,129,26},{5,136,27},2.6f);
        Tube(grape,{5,136,27},{6,142,27},{6,149,27},2.9f,1.4f,.04f);
        Line(gold,{-20,140,12},{-45,127,7},2);
        Line(gold,{-45,127,7},{-16,114,17},2);
        Bead(orange,{-16,114,17},5);
        Bead(grape,{-10,111,20},5);

        Tube(grape,{13,8,0},{29,61,0},{8,110,0},4,2,4);
        grape.Oval({21,7,3},{17,7,11});
        for(int i=0;i<3;i++) grape.Oval({28.f+i*3,7,8.f-5*i},{6,6,5});
        Line(gold,{-24,12,0},{-24,72,0},2);
        Wire(mint,[](float t){return V(-24+16*t+2.5f*std::sin(6*kPi*t),72+36*t,0);},2.8f);
        Bead(rose,{-24,72,0},7);
        white.Oval({-24,77,0},{5,2,5});
        Wire(orange,[](float t){
            float a=-7.4f*t,r=10-8*t;
            return V(-34+r*std::cos(a),11+r*std::sin(a),0);
        },2.4f,64);
    }

    explicit Cast(bool enabled) {
        if (!enabled) return;
        Pose({1.52f,0,7.25f},.00422f,-.28f,[&]{Pomni();});
        Pose({-.51f,1.595f,2.87f},.00714f,.22f,[&]{Caine();});
        Pose({-4.12f,0,1.54f},.00775f,.54f,[&]{Ragatha();});
        Pose({-6.72f,0,1.67f},.0076f,.68f,[&]{Jax();});
        Pose({-5.78f,0,1.73f},.00765f,.24f,[&]{Zooble();});
    }
};
} // namespace circus
