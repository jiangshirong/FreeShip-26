// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "equipment_mesh.h"
#include "general_parameters.h"
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QUuid>
#include <QStringList>
#include <cmath>
#include <stdexcept>

// All dimensions/positions are metres, masses kg, rotations degrees. References
// use the FBM layer number, never the mutable display order or session ID.
namespace fs::arr {
inline void require(bool ok){if(!ok)throw std::invalid_argument("Invalid layer or equipment reference");}
inline int layerNumber(QJsonValue v){
    const auto i=v.toInt();require(v.isDouble()&&v.toDouble()==i);return i;
}
inline QSet<int> references(const QJsonObject& a){
    QSet<int> refs;
    for(auto key:{"parents","weights"}){
        auto entries=a.value(key).toObject();
        for(auto it=entries.begin();it!=entries.end();++it){
            int n=it.key().toInt();require(QString::number(n)==it.key());refs.insert(n);
            if(QString(key)=="parents")refs.insert(layerNumber(it.value()));
        }
    }
    for(auto v:a["parts"].toObject())if(v.toObject().contains("layer"))refs.insert(layerNumber(v.toObject()["layer"]));
    for(auto v:a["general"].toObject()["layers"].toArray())refs.insert(layerNumber(v));
    return refs;
}
inline bool within(const QJsonObject& parents,int child,int root){
    for(int i=0;i<=64;++i){
        if(child==root)return true;
        const auto p=parents.value(QString::number(child));
        if(!p.isDouble())return false;
        child=p.toInt();
    }
    return false;
}
inline QJsonObject validate(const QJsonValue& v){
    require(v.isObject());
    const auto a=v.toObject();
    if(a.isEmpty())return {};
    require(a["version"]==1);
    fs::ga::validate(a["general"]);
    for(auto k:{"types","parts","weights","parents"})require(a[k].isUndefined()||a[k].isObject());
    const auto parents=a["parents"].toObject(),parts=a["parts"].toObject(),types=a["types"].toObject();
    references(a);
    require(!a.contains("groups")||a["groups"].isObject());
    const auto groups=a["groups"].toObject();
    auto member=[&](const QJsonObject& o){
        if(o.contains("group"))require(groups.contains(o["group"].toString())&&!o.contains("layer"));
        if(o.contains("visible"))require(o["visible"].isBool());
    };
    for(auto it=groups.begin();it!=groups.end();++it){
        auto row=it.value().toObject();
        require(!QUuid(it.key()).isNull()&&!parts.contains(it.key())&&!row["name"].toString().trimmed().isEmpty()&&row["name"].toString().size()<=120);
        auto parent=it.key();
        for(int depth=0;!parent.isEmpty();++depth){
            require(depth<64&&groups.contains(parent));
            const auto g=groups.value(parent).toObject();
            require(!g.contains("parent")||groups.contains(g["parent"].toString()));
            parent=g["parent"].toString();
        }
    }
    auto general=a["general"].toObject();
    for(auto key:{"decks","transverse","longitudinal"})for(auto v:general.value(key).toArray()){
        auto row=v.toObject();member(row);
        require(!groups.contains(row["id"].toString())&&!parts.contains(row["id"].toString()));
    }
    for(auto v:general.value("rooms").toObject())member(v.toObject());
    for(auto it=parents.begin();it!=parents.end();++it){
        auto key=it.key();
        for(int depth=0;parents.contains(key);++depth){
            require(depth<64);
            key=QString::number(parents.value(key).toInt());
        }
    }
    auto number=[](const QJsonObject& o,const char* k,double lo,double hi){
        auto x=o.value(k);require(x.isDouble()&&x.toDouble()>=lo&&x.toDouble()<=hi);
    };
    auto mass=[&](QJsonObject o){
        number(o,"kg",0,1e12);
        for(auto k:{"gx","gy","gz"})number(o,k,-1e6,1e6);
    };
    for(auto w:a["weights"].toObject())mass(w.toObject());
    QSet<QString> used;
    for(auto it=parts.begin();it!=parts.end();++it){
        auto p=it.value().toObject();
        member(p);
        auto t=p["type"].toString();
        require(!QUuid(it.key()).isNull()&&!QUuid(t).isNull()&&types.contains(t));
        require(!p.contains("mirror")||p.value("mirror").isBool());
        require(!p["name"].toString().trimmed().isEmpty()&&p["name"].toString().size()<=120&&p["visible"].isBool());
        for(auto k:{"x","y","z"})number(p,k,-1e6,1e6);
        for(auto k:{"rx","ry","rz"})number(p,k,-36000,36000);
        used.insert(t);
    }
    require(used.size()==types.size());
    for(auto v:types){
        const auto t=v.toObject();mass(t);
        for(auto k:{"maker","model"})if(t.contains(k))require(t[k].isString()&&t[k].toString().size()<=120);
        if(t.contains("service")){
            const auto service=t["service"].toObject();
            require(service.size()==6);
            for(auto k:{"xmin","xmax","ymin","ymax","zmin","zmax"})number(service,k,0,1e4);
        }
        if(t.contains("mount")){
            const auto mount=t["mount"].toObject();
            require(mount.size()==6);
            for(auto k:{"x","y","z"})number(mount,k,-1e6,1e6);
            for(auto k:{"rx","ry","rz"})number(mount,k,-36000,36000);
        }
        const bool mesh=t["shape"]=="mesh";
        if(mesh)EquipmentMesh::decode(t["mesh"].toString());
        else require(!t.contains("mesh")&&QStringList{"box","seat","battery","beam"}.contains(t["shape"].toString()));
        for(auto k:{"length","width","height"})number(t,k,mesh?0:.001,1e4);
    }
    return a;
}
}
