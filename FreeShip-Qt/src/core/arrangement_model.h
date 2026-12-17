// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model_snapshot.h"
#include "arrangement.h"
#include <QHash>

namespace fs::arr {
inline double metres(const ModelSnapshot& m){return m.units=="imperial"?.3048:1.;}
inline Vec3 xyz(const QJsonObject& data,const QString& prefix={}){
    return {data[prefix+"x"].toDouble(),data[prefix+"y"].toDouble(),data[prefix+"z"].toDouble()};
}
inline void put(QJsonObject& o,const Vec3& p,const QString& prefix={}){
    o[prefix+"x"]=p.x;o[prefix+"y"]=p.y;o[prefix+"z"]=p.z;
}
inline Vec3 world(const QJsonObject& p,Vec3 v){
    // Mirror local Y before rotating about X,Y,Z around the base centre.
    if(p["mirror"].toBool())v.y=-v.y;
    const auto r=xyz(p,"r"),o=xyz(p);
    auto rotate=[](double& a,double& b,double degrees){
        const double t=degrees*.017453292519943295,c=std::cos(t),s=std::sin(t);
        const double x=a*c-b*s;b=a*s+b*c;a=x;
    };
    rotate(v.y,v.z,r.x);rotate(v.z,v.x,r.y);rotate(v.x,v.y,r.z);
    return {o.x+v.x,o.y+v.y,o.z+v.z};
}
inline QJsonObject mirrored(QJsonObject p){
    for(auto k:{"y","rx","rz"})p[k]=-p.value(k).toDouble();
    p["mirror"]=!p.value("mirror").toBool();
    return p;
}
// Materialize the opposite side so weight, exports and clearance use the same geometry.
inline QJsonObject syncReflections(QJsonObject a){
    auto parts=a["parts"].toObject();
    for(const auto& id:parts.keys()){
        const auto peer=parts.value(id).toObject()["reflectionOf"].toString();
        if(peer.isEmpty())continue;
        const auto source=parts.value(peer).toObject();
        if(source.isEmpty()||source.contains("reflectionOf")){parts.remove(id);continue;}
        auto p=mirrored(source);
        p["reflectionOf"]=peer;
        parts[id]=p;
    }
    if(a.contains("parts"))a["parts"]=parts;
    return a;
}
inline bool available(const ModelSnapshot& m,const Layer& layer){
    if(!layer.fileLayerNumber)return false;
    int count=0;
    for(auto& l:m.layers)if(l.fileLayerNumber==layer.fileLayerNumber)++count;
    return count==1;
}
struct Load {
    double kg=0;
    Vec3 center{};
    void add(double m,Vec3 c){
        if(m<=0)return;
        const auto f=m/(kg+m);
        center.x+=(c.x-center.x)*f;center.y+=(c.y-center.y)*f;center.z+=(c.z-center.z)*f;
        kg+=m;
    }
};
inline Load load(const QJsonObject& a,const QJsonObject& part){
    const auto type=a["types"].toObject()[part["type"].toString()].toObject();
    return {type["kg"].toDouble(),world(part,xyz(type,"g"))};
}
inline QSet<int> visibleLayers(const ModelSnapshot& m,const QSet<EntityId>& flips={}){
    QSet<int> visible;
    for(auto& l:m.layers)if(l.fileLayerNumber&&(l.visible!=flips.contains(l.id)))visible.insert(*l.fileLayerNumber);
    auto result=visible;
    const auto parents=m.arrangement["parents"].toObject();
    for(int n:visible){
        auto p=parents.value(QString::number(n));
        for(int d=0;p.isDouble()&&d<=64;++d){
            if(!visible.contains(p.toInt())){result.remove(n);break;}
            p=parents.value(QString::number(p.toInt()));
        }
    }
    return result;
}
// Each override replaces only that layer's surface mass. Child layers and
// installed equipment remain separate. Visibility is never a loading condition.
inline Load totals(const QJsonObject& a,std::optional<int> root={}){
    Load total;
    const auto parents=a["parents"].toObject(),weights=a["weights"].toObject();
    for(auto i=weights.begin();i!=weights.end();++i){
        if(root&&!within(parents,i.key().toInt(),*root))continue;
        const auto w=i.value().toObject();total.add(w["kg"].toDouble(),xyz(w,"g"));
    }
    for(auto v:a["parts"].toObject()){
        const auto p=v.toObject();
        if(root&&(!p.contains("layer")||!within(parents,p["layer"].toInt(),*root)))continue;
        auto l=load(a,p);total.add(l.kg,l.center);
    }
    return total;
}
}
