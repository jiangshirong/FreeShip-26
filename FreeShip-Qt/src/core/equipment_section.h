// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "general_design.h"
#include <QLineF>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>

namespace fs::ga {
using Facet = std::array<Vec3,3>;
constexpr double sectionTolerance=1.e-9; // metres

// Shared with the installation sheets. Keep ship axes here, flip Z only on paper.
inline int intersectX(const Facet& tri,double x,std::array<QPointF,3>& points){
    int n=0;
    for(int k=0;k<3;++k){
        const auto a=tri[k],b=tri[(k+1)%3];
        const auto u=a.x-x,v=b.x-x;
        if(std::abs(u)<=sectionTolerance)points[n++]={a.y,a.z};
        else if(std::abs(v)>sectionTolerance&&u*v<0){
            const auto t=u/(u-v);
            points[n++]={a.y+t*(b.y-a.y),a.z+t*(b.z-a.z)};
        }
    }
    return n;
}

struct DeviceCut {
    QString source,number;
    QPointF mount;
    QVector<QPolygonF> contours; // independent closed rings, no repeated endpoint
};
struct DeviceSections {
    QVector<DeviceCut> items;
    QStringList unreliable;
};
struct HorizontalCut {
    double z=0; // absolute ship Z in metres, not an offset from a platform
    QVector<QPolygonF> hull;
    DeviceSections equipment;
};
struct DrawingSections {
    DeviceSections transverse;
    std::optional<HorizontalCut> horizontal;
};
std::shared_ptr<Design> buildDrawing(const ModelSnapshot&,const QJsonObject&,const std::atomic_bool&,
                                     double,std::optional<double>,DrawingSections&);

// The intersection kernel cuts the first coordinate and outputs the other two.
// Cyclic permutation keeps the resulting horizontal contours in ship X,Y order.
enum class CutAxis {X,Z};
inline Facet sectionFrame(Facet f,CutAxis axis){
    if(axis==CutAxis::Z)for(auto& v:f)v={v.z,v.x,v.y};
    return f;
}

namespace section_detail {
using Key=std::pair<qint64,qint64>;
struct Use {int sides=0;bool crossing=false;};
inline double cross(QPointF a,QPointF b){return a.x()*b.y()-b.x()*a.y();}

// Empty is a genuine miss or point contact. Never close an open or branched
// intersection by inventing a chord. Discard the entire result on ambiguity.
inline bool rings(const Facet* begin,const Facet* end,double x,const std::atomic_bool& stop,
                  QVector<QPolygonF>& result,CutAxis axis=CutAxis::X){
    constexpr double step=1.e-8;
    auto key=[](QPointF p)->Key{return {qRound64(p.x()/step),qRound64(p.y()/step)};};
    std::map<Key,QPointF> points;
    std::map<std::pair<Key,Key>,Use> edges;
    std::set<std::array<Key,3>> patches;
    for(auto it=begin;it!=end;++it){
        if(stop)return false;
        const auto f=sectionFrame(*it,axis);
        for(auto v:f)if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)||
            std::abs(v.y)>1.e9||std::abs(v.z)>1.e9)return false;
        std::array<QPointF,3> p;
        const int n=intersectX(f,x,p);
        if(n<2)continue;
        if(!std::all_of(p.begin(),p.begin()+n,[](QPointF a){return std::isfinite(a.x())&&std::isfinite(a.y());}))return false;
        if(n==3){
            std::array<Key,3> face{key(p[0]),key(p[1]),key(p[2])};
            std::sort(face.begin(),face.end());
            if(!patches.insert(face).second)continue;
        }
        for(int i=0;i<(n==3?3:1);++i){
            auto a=p[i],b=p[(i+1)%3];
            auto u=key(a),v=key(b);
            if(u==v)return false;
            if(v<u){std::swap(u,v);std::swap(a,b);}
            points.emplace(u,a);points.emplace(v,b);
            auto& edge=edges[{u,v}];
            if(n==2)edge.crossing=true;
            else{
                // Opposite third vertices identify a triangulation seam,
                // independent of facet winding. The rim may also meet a side face.
                const auto area=cross(b-a,p[(i+2)%3]-a);
                if(std::abs(area)<=step*QLineF(a,b).length())return false;
                const int side=area>0?1:2;
                if(edge.sides&side)return false;
                edge.sides|=side;
            }
        }
        if(edges.size()>200000)return false;
    }
    std::map<Key,QVector<Key>> graph;
    for(const auto& [pair,use]:edges){
        if(use.sides==3){if(use.crossing)return false;continue;}
        const auto& [a,b]=pair;
        graph[a]<<b;graph[b]<<a;
    }
    for(const auto& node:graph)if(node.second.size()!=2)return false;
    QVector<QLineF> segments;
    while(!graph.empty()){
        if(stop)return false;
        const auto first=graph.begin()->first;
        auto current=first,previous=first;
        QPolygonF ring;
        do{
            const auto row=graph.find(current);
            if(row==graph.end())return false;
            const auto& next=row->second;
            const auto target=next[0]==previous?next[1]:next[0];
            ring<<points.at(current);
            graph.erase(row);previous=current;current=target;
        }while(current!=first);
        QPolygonF clean;
        for(int i=0;i<ring.size();++i){
            const auto a=ring[(i+ring.size()-1)%ring.size()],b=ring[i],c=ring[(i+1)%ring.size()];
            if(std::abs(cross(b-a,c-b))<=step*QLineF(a,c).length()){
                if(QPointF::dotProduct(b-a,c-b)<=0)return false;
                continue;
            }
            clean<<b;
        }
        if(clean.size()<3)return false;
        for(int i=0;i<clean.size();++i)segments.append({clean[i],clean[(i+1)%clean.size()]});
        result<<clean;
    }
    // Reject self-intersections, crossing rings and overlapping collinear runs.
    std::sort(segments.begin(),segments.end(),[](QLineF a,QLineF b){
        return std::min(a.x1(),a.x2())<std::min(b.x1(),b.x2());
    });
    int budget=2000000;
    for(int i=0;i<segments.size();++i){
        const auto a=segments[i];
        for(int j=i+1;j<segments.size();++j){
            const auto b=segments[j];
            if(std::min(b.x1(),b.x2())>std::max(a.x1(),a.x2()))break;
            if(--budget<0||stop)return false;
            if(a.p1()==b.p1()||a.p1()==b.p2()||a.p2()==b.p1()||a.p2()==b.p2())continue;
            if(std::max(a.y1(),a.y2())<std::min(b.y1(),b.y2())||
               std::max(b.y1(),b.y2())<std::min(a.y1(),a.y2()))continue;
            if(a.intersects(b,nullptr)==QLineF::BoundedIntersection)return false;
            if(std::abs(cross(a.p2()-a.p1(),b.p1()-a.p1()))<step*a.length()&&
               std::abs(cross(a.p2()-a.p1(),b.p2()-a.p1()))<step*a.length())return false;
        }
    }
    return true;
}
}

// Built-in shapes are a union of boxes. Section each component before the
// planar union, so a seat/back contact does not become a branch in the mesh.
inline std::optional<QVector<QPolygonF>> deviceContours(const QVector<Facet>& faces,double x,
                                                       bool boxes,const std::atomic_bool& stop,CutAxis axis=CutAxis::X){
    QVector<QPolygonF> rings;
    constexpr int boxTriangles=6*2; // clearance::makeBox
    if(!std::isfinite(x)||faces.isEmpty()||(boxes&&faces.size()%boxTriangles))return {};
    if(!boxes||faces.size()==boxTriangles){
        if(!section_detail::rings(faces.constData(),faces.constData()+faces.size(),x,stop,rings,axis))return {};
        return rings;
    }
    QPainterPath merged;
    for(int i=0;i<faces.size();i+=boxTriangles){
        QVector<QPolygonF> component;
        auto first=faces.constData()+i;
        if(!section_detail::rings(first,first+boxTriangles,x,stop,component,axis))return {};
        for(const auto& ring:component){
            QPainterPath path;path.addPolygon(ring);path.closeSubpath();
            merged=merged.united(path);
            if(merged.isEmpty())return {};
        }
    }
    for(auto ring:merged.toSubpathPolygons()){
        if(ring.isClosed())ring.removeLast();
        if(ring.size()<3)return {};
        rings<<ring;
    }
    return rings;
}
}
