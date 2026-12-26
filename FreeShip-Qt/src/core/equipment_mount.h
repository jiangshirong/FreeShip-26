// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "mount_pick.h"
#include "arrangement_model.h"

namespace fs::mount {
using Frame=std::array<Vec3,3>;
inline Vec3 sum(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec3 diff(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Vec3 mul(Vec3 a,double s){return {a.x*s,a.y*s,a.z*s};}
inline double inner(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec3 crossProduct(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline Vec3 unitVector(Vec3 a){
    const double n=std::sqrt(inner(a,a));
    if(!(n>1e-10))throw std::invalid_argument("方向无法确定，请选择不重合且不共线的点。");
    return mul(a,1/n);
}
inline Vec3 applyFrame(const Frame& f,Vec3 v){
    return sum(sum(mul(f[0],v.x),mul(f[1],v.y)),mul(f[2],v.z));
}
inline Frame inverseFrame(const Frame& f){
    return {Vec3{f[0].x,f[1].x,f[2].x},Vec3{f[0].y,f[1].y,f[2].y},Vec3{f[0].z,f[1].z,f[2].z}};
}
inline Frame compose(const Frame& a,const Frame& b){
    return {applyFrame(a,b[0]),applyFrame(a,b[1]),applyFrame(a,b[2])};
}
inline Frame axes(const QJsonObject& angles){
    QJsonObject rot;arr::put(rot,arr::xyz(angles,"r"),"r");
    return {arr::world(rot,{1,0,0}),arr::world(rot,{0,1,0}),arr::world(rot,{0,0,1})};
}
inline Vec3 euler(const Frame& f){
    const auto& x=f[0];const auto& y=f[1];const auto& z=f[2];
    const double c=std::hypot(x.x,x.y),deg=180./std::acos(-1.);
    return {c>1e-10?std::atan2(y.z,z.z)*deg:0.,std::atan2(-x.z,c)*deg,
        (c>1e-10?std::atan2(x.y,x.x):std::atan2(-y.x,y.y))*deg};
}
inline Frame reflectedAxes(const QJsonObject& mount,bool mirror){
    auto f=axes(mount);
    // Mirror the physical X and Z directions. Reconstruct Y for a
    // right-handed frame, including on port/starboard copies.
    if(mirror){for(auto& a:f)a.y=-a.y;f[1]=mul(f[1],-1);}
    return f;
}
inline Frame fromZ(Vec3 normal){
    const auto z=unitVector(normal);
    const auto helper=std::abs(z.x)>.999999?Vec3{0,1,0}:Vec3{1,0,0};
    const auto y=unitVector(crossProduct(z,helper));
    return {crossProduct(y,z),y,z};
}
struct Placement {QJsonObject part;Frame frame;Vec3 destination;};
enum class Mate {Point,Face,Edge,Axis};

// Handles 0..2 translate along the target frame, 3..5 rotate about it.
// A point uses vessel axes. A plane uses two tangents and its normal.
struct MateHandles {
    Mate kind=Mate::Point;
    Frame basis{{{1,0,0},{0,1,0},{0,0,1}}};
    bool allows(int h)const{
        if(h<0||h>=6)return false;
        if(kind==Mate::Point)return h>=3;
        if(kind==Mate::Face)return h<2||h==5;
        return h==2||h==5;
    }
};
inline MateHandles handlesFor(Mate kind,Hit target){
    if(kind==Mate::Point)return {};
    return {kind,fromZ(target.normal)};
}
struct MateOffset {
    Vec3 slide{};
    Frame rotation{{{1,0,0},{0,1,0},{0,0,1}}};
    bool rotated=false;
    void adjust(const MateHandles& handles,int h,double amount){
        if(!handles.allows(h)||!std::isfinite(amount)||amount==0)return;
        const auto axis=handles.basis[h%3];
        if(h<3){slide=sum(slide,mul(axis,amount));return;}
        const double angle=amount*std::acos(-1.)/180.;
        const double c=std::cos(angle),s=std::sin(angle);
        for(auto& v:rotation)
            v=sum(sum(mul(v,c),mul(crossProduct(axis,v),s)),mul(axis,inner(axis,v)*(1-c)));
        rotated=true;
    }
    void applyTo(Placement& p,Vec3 local)const{
        if(!rotated&&inner(slide,slide)==0)return;
        p.destination=sum(p.destination,slide);
        if(rotated){
            p.frame=compose(rotation,p.frame);
            arr::put(p.part,euler(p.frame),"r");
        }
        // Keep the actual picked point fixed, including on mirrored devices.
        arr::put(p.part,{});
        arr::put(p.part,diff(p.destination,arr::world(p.part,local)));
    }
};

// Minimal rotation, retaining twist about the selected feature. Opposite
// vectors need a deterministic perpendicular axis instead of a zero cross.
inline Frame turnTo(Frame pose,Vec3 from,Vec3 to){
    const auto a=unitVector(from),b=unitVector(to);
    const double c=std::clamp(inner(a,b),-1.,1.);
    const auto axis=crossProduct(a,b);
    const double s=std::sqrt(inner(axis,axis));
    if(s<1e-10&&c>0)return pose;
    const auto k=s<1e-10?fromZ(a)[0]:mul(axis,1/s);
    for(auto& v:pose)
        v=sum(sum(mul(v,c),mul(crossProduct(k,v),s)),mul(k,inner(k,v)*(1-c)));
    return pose;
}
inline Placement mate(QJsonObject part,Mate kind,Hit source,Hit target,double gap,bool reverse){
    auto frame=axes(part);
    const auto delta=diff(arr::world(part,source.point),target.point);
    Vec3 direction{};
    if(kind==Mate::Point){
        if(gap!=0)direction=unitVector(delta);
    }else{
        if(part.value("mirror").toBool())source.normal.y*=-1;
        const auto current=applyFrame(frame,source.normal);
        direction=unitVector(target.normal);
        auto desired=direction;
        if(kind==Mate::Face)desired=mul(direction,-1);
        if(kind==Mate::Edge){
            if(inner(current,direction)<0)desired=mul(direction,-1);
            const auto perp=diff(delta,mul(direction,inner(delta,direction)));
            direction=inner(perp,perp)>1.e-18?unitVector(perp):fromZ(direction)[0];
        }
        if(reverse)desired=mul(desired,-1);
        frame=turnTo(frame,current,desired);
        arr::put(part,euler(frame),"r");
    }
    const auto destination=sum(target.point,mul(direction,gap));
    arr::put(part,{});
    arr::put(part,diff(destination,arr::world(part,source.point)));
    return {part,frame,destination};
}
inline Placement solve(QJsonObject part,const QJsonObject& mount,Vec3 target,Vec3 offset,
                       bool local,int orient,Vec3 normal){
    const auto basis=reflectedAxes(mount,part.value("mirror").toBool());
    auto frame=compose(axes(part),basis);
    if(orient){
        frame=orient==1?axes({}):fromZ(normal);
        arr::put(part,euler(compose(frame,inverseFrame(basis))),"r");
    }
    const auto destination=sum(target,local?applyFrame(frame,offset):offset);
    arr::put(part,{});
    arr::put(part,diff(destination,arr::world(part,arr::xyz(mount))));
    return {part,frame,destination};
}
}
