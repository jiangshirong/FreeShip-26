// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "equipment_mesh.h"
#include <QColor>
#include <QJsonObject>

namespace fs::arr {
// Consecutive faces of one finish form one 4-digit count + 6-digit RGB run.
// Mesh order is stable when editing vertices, changing units and mirroring.
inline QVector<QColor> faceColors(const QJsonObject& t,qsizetype count){
    const auto runs=t.value("facePaint").toString();
    QVector<QColor> result;
    if(runs.isEmpty()||runs.size()%10||runs.size()>count*10)return {};
    result.reserve(count);
    for(qsizetype i=0;i<runs.size();i+=10){
        bool ok=false;
        const auto n=QStringView(runs).mid(i,4).toUInt(&ok,16);
        if(!ok||!n||n>count-result.size())return {};
        const auto rgb=QStringView(runs).mid(i+4,6).toUInt(&ok,16);
        if(!ok)return {};
        const auto ink=QColor::fromRgb(rgb);
        for(unsigned k=0;k<n;++k)result.append(ink);
    }
    if(result.size()!=count)return {};
    return result;
}
inline QString encodeFaceColors(const QVector<QColor>& colors){
    QString runs;
    for(qsizetype i=0;i<colors.size();){
        auto end=i+1;
        while(end<colors.size()&&end-i<65535&&colors[end]==colors[i])++end;
        runs+=QString::number(end-i,16).rightJustified(4,'0')+colors[i].name().mid(1);
        i=end;
    }
    return runs;
}
inline QColor litEquipmentColor(QColor color,double light){
    const auto channel=[light](int c){return qBound(0,qRound(c*light),255);};
    return QColor(channel(color.red()),channel(color.green()),channel(color.blue()));
}
// Normalized boxes shared by the four hull views and the library thumbnail.
template<class DrawBox> void equipmentBoxes(const QJsonObject& t,DrawBox box){
    if(t["shape"]=="seat"){
        box(-.5,-.5,.36,1,1,.16,QColor("#68b2bc"));box(-.5,-.5,.52,.14,1,.48,QColor("#68b2bc"));
        box(-.21,-.32,0,.42,.64,.36,QColor("#8599a4"));
    }else if(t["shape"]=="battery"){
        box(-.5,-.5,0,1,1,.91,QColor("#708aa0"));
        box(-.38,-.38,.91,.13,.16,.09,QColor("#ce604c"));box(.25,-.38,.91,.13,.16,.09,QColor("#394c5c"));
    }else box(-.5,-.5,0,1,1,1,t["shape"]=="beam"?QColor("#ce9a5b"):QColor("#58a798"));
}

// Normalized solid volume and first moments. Open or inconsistently wound
// surfaces have no usable enclosed volume for the density editor.
inline bool applyDensity(QJsonObject& t,double density){
    double volume=0,mx=0,my=0,mz=0;
    if(t.value("shape")=="mesh"){
        const auto mesh=EquipmentMesh::decode(t.value("mesh").toString());
        QHash<quint64,int> edges;
        for(const auto& f:mesh.faces){
            auto last=f.last();
            for(auto i:f){
                if(i==last)return false;
                const auto key=(quint64(qMin(i,last))<<32)|qMax(i,last);
                auto& dir=edges[key];const int sign=i>last?1:-1;
                if(!dir)dir=sign;
                else if(dir==-sign)dir=2;
                else return false;
                last=i;
            }
            const auto& a=mesh.points[f.first()];
            for(int i=2;i<f.size();++i){
                const auto& b=mesh.points[f[i-1]];const auto& c=mesh.points[f[i]];
                const double v=(a[0]*(b[1]*c[2]-b[2]*c[1])+a[1]*(b[2]*c[0]-b[0]*c[2])+a[2]*(b[0]*c[1]-b[1]*c[0]))/6;
                volume+=v;mx+=v*(a[0]+b[0]+c[0])/4;my+=v*(a[1]+b[1]+c[1])/4;mz+=v*(a[2]+b[2]+c[2])/4;
            }
        }
        for(int dir:edges)if(dir!=2)return false;
    }else equipmentBoxes(t,[&](double x,double y,double z,double l,double b,double h,QColor){
        const auto v=l*b*h;
        volume+=v;mx+=v*(x+l/2);my+=v*(y+b/2);mz+=v*(z+h/2);
    });
    const double l=t.value("length").toDouble(),b=t.value("width").toDouble(),h=t.value("height").toDouble();
    const double size=std::abs(volume)*l*b*h;
    if(!(size>0)||std::abs(volume)<1e-12||!(density>=0&&density*size<=1e12))return false;
    t["densityKgM3"]=density;t["kg"]=density*size;
    t["gx"]=l*mx/volume;t["gy"]=b*my/volume;t["gz"]=h*mz/volume;
    return true;
}
}
