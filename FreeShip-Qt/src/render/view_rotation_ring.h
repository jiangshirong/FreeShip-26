// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QPolygonF>
#include <cmath>

struct ViewRotationRing {
    static constexpr double Pi=3.14159265358979323846;
    QPointF center,u,v;
    static ViewRotationRing forMate(QPointF b,QPointF u,QPointF v){
        double uu=QPointF::dotProduct(u,u),vv=QPointF::dotProduct(v,v);
        double major=std::sqrt((uu+vv+std::hypot(uu-vv,2.*QPointF::dotProduct(u,v)))*.5);
        if(major<1.e-8)return {b,{},{}};
        u*=57./major;v*=57./major;
        // Keep a narrow grip when the ring is viewed edge-on.
        const double det=u.x()*v.y()-u.y()*v.x();
        if(std::abs(det)<.19*57*57){
            auto& longer=uu>=vv?u:v;
            auto& shorter=uu>=vv?v:u;
            const double correction=(std::copysign(.19*57*57,det)-det)/
                QPointF::dotProduct(longer,longer);
            shorter+=QPointF(-longer.y(),longer.x())*correction*(uu>=vv?1.:-1.);
        }
        return {b,u,v};
    }
    QPointF at(double angle)const{return center+u*std::cos(angle)+v*std::sin(angle);}
    double angleAt(QPointF pos)const{
        const auto d=pos-center;
        const double sign=u.x()*v.y()-u.y()*v.x()<0?-1.:1.;
        return std::atan2(sign*(u.x()*d.y()-u.y()*d.x()),sign*(d.x()*v.y()-d.y()*v.x()));
    }
    QPointF label(int axis)const{
        const double angle=(axis-1)*2.*Pi/3.+.52;
        return at(angle);
    }
    QVector<QPolygonF> paths(bool midship)const{
        const int pieces=midship?3:1;
        const double step=2.*Pi/pieces,gap=midship?.16:0.;
        QVector<QPolygonF> result;
        for(int piece=0;piece<pieces;++piece){
            auto& line=result.emplaceBack();
            const int samples=64/pieces;
            line.reserve(samples+1);
            for(int n=0;n<=samples;++n)
                line.append(at(piece*step+gap+n*(step-2.*gap)/samples));
        }
        return result;
    }
};
