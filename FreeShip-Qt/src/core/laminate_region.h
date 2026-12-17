// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QVector>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace fs {
using LaminatePolygon=QVector<QPointF>;
using LaminateEar=std::array<int,3>;
inline constexpr int MaximumLaminateOutlinePoints=48;
inline constexpr double LaminateEpsilon=1e-10;

inline double laminateSide(QPointF a,QPointF b,QPointF p){
    const auto u=b-a, v=p-a;
    return u.x()*v.y()-u.y()*v.x();
}

inline bool laminateEdgesCross(QPointF a,QPointF b,QPointF c,QPointF d){
    const auto overlap=[](double a,double b,double c,double d){
        return std::max(std::min(a,b),std::min(c,d))<=std::min(std::max(a,b),std::max(c,d))+LaminateEpsilon;
    };
    const auto sign=[](double value){return (value>LaminateEpsilon)-(value<-LaminateEpsilon);};
    return overlap(a.x(),b.x(),c.x(),d.x())&&overlap(a.y(),b.y(),c.y(),d.y())&&
        sign(laminateSide(a,b,c))*sign(laminateSide(a,b,d))<=0&&
        sign(laminateSide(c,d,a))*sign(laminateSide(c,d,b))<=0;
}

// Counterclockwise ears share only edges. Keep original point indices so that
// the surface clip can distinguish a shared edge from the physical outline.
inline QVector<LaminateEar> triangulateLaminateOutline(const LaminatePolygon& points){
    const int n=int(points.size());
    if(n<3||n>MaximumLaminateOutlinePoints)return {};
    double area=0;
    for(int i=0;i<n;++i){
        const auto a=points[i], b=points[(i+1)%n];
        if(std::hypot((b-a).x(),(b-a).y())<LaminateEpsilon)return {};
        const auto c=points[(i+2)%n];
        if(std::abs(laminateSide(a,b,c))<=LaminateEpsilon&&QPointF::dotProduct(b-a,c-b)<=0)return {};
        area+=laminateSide({},a,b);
        for(int j=i+2;j<n;++j){
            if((j+1)%n==i)continue;
            if(laminateEdgesCross(a,b,points[j],points[(j+1)%n]))return {};
        }
    }
    if(std::abs(area)<LaminateEpsilon)return {};
    QVector<int> index;
    for(int i=0;i<n;++i)index.append(area>0?i:n-1-i);
    QVector<LaminateEar> ears;
    while(index.size()>3){
        bool found=false;
        for(int i=0;i<index.size();++i){
            const int a=index[(i+index.size()-1)%index.size()], b=index[i], c=index[(i+1)%index.size()];
            if(laminateSide(points[a],points[b],points[c])<=LaminateEpsilon)continue;
            bool occupied=false;
            for(int p:index){
                if(p==a||p==b||p==c)continue;
                if(laminateSide(points[a],points[b],points[p])>=-LaminateEpsilon&&
                   laminateSide(points[b],points[c],points[p])>=-LaminateEpsilon&&
                   laminateSide(points[c],points[a],points[p])>=-LaminateEpsilon){occupied=true;break;}
            }
            if(occupied)continue;
            ears.append(LaminateEar{a,b,c});index.removeAt(i);found=true;break;
        }
        if(!found)return {};
    }
    ears.append(LaminateEar{index[0],index[1],index[2]});
    return ears;
}

inline LaminatePolygon laminateOutline(const QJsonObject& region){
    LaminatePolygon polygon;
    for(const auto& entry:region["outline"].toArray()){
        const auto xy=entry.toArray();
        if(xy.size()!=2||!xy[0].isDouble()||!xy[1].isDouble())return {};
        const QPointF p{xy[0].toDouble(),xy[1].toDouble()};
        if(!std::isfinite(p.x())||!std::isfinite(p.y())||p.x()<0||p.x()>1||p.y()<0||p.y()>1)return {};
        polygon.append(p);
    }
    return polygon;
}

inline void validateLaminateRegion(const QJsonValue& value){
    const auto region=value.toObject();
    const auto side=region["side"].toString();
    const auto angle=region["angle"].toDouble(181);
    if(region.size()!=3||(side!="both"&&side!="positive_y"&&side!="negative_y")||
       !std::isfinite(angle)||angle<-180||angle>180||
       region["outline"].toArray().size()>MaximumLaminateOutlinePoints||
       triangulateLaminateOutline(laminateOutline(region)).isEmpty())
        throw std::invalid_argument("局部铺层轮廓无效，请勾画一个不自交的闭合区域。");
}
}
