// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <cmath>
#include <stdexcept>

namespace fs::ga {
// The FBM extension stores input parameters only, in metres and SI units.
// Hull sections, plate outlines and room volumes are regenerated per revision.
inline void validate(const QJsonValue& value){
    if(value.isUndefined())return;
    const auto g=value.toObject();
    auto check=[](bool ok){if(!ok)throw std::invalid_argument("总布置参数无效，请检查范围、编号和尺寸。");};
    auto number=[&](QJsonValue v,double limit=1e6){
        check(v.isDouble()&&std::abs(v.toDouble())<=limit);return v.toDouble();
    };
    auto label=[&](QJsonValue v){check(v.isString()&&v.toString().size()<=80);};
    check(g["version"]==1&&g["layers"].isArray()&&g["rooms"].isObject());
    number(g["origin"]);
    for(auto v:g["layers"].toArray())check(v.isDouble()&&v.toInt()==v.toDouble());
    QSet<QString> ids;
    for(auto key:{"frames","decks","transverse","longitudinal"}){
        const auto list=g[key].toArray();
        check(g[key].isArray()&&list.size()<=64);
        int last=0,count=0;
        QSet<double> positions;
        for(auto v:list){
            const auto a=v.toObject();
            if(QLatin1String(key)=="frames"){
                const int first=a["first"].toInt(),end=a["end"].toInt();
                check(number(a["first"])==first&&number(a["end"])==end&&end>first&&
                      (!count||first==last)&&number(a["pitch"],1000)>=.0001);
                last=end;count+=end-first;check(count<=20000);continue;
            }
            const auto id=a["id"].toString();
            check(!QUuid(id).isNull()&&!ids.contains(id));ids.insert(id);
            label(a["name"]);check(!a["name"].toString().trimmed().isEmpty());
            label(a["material"]);
            check(number(a["thickness"],10)>=0&&number(a["density"],1e6)>=0);
            if(a.contains("manualKg")){
                check(number(a["manualKg"],1e12)>=0);
                for(auto field:{"cgX","cgY","cgZ"})number(a[field]);
            }
            if(QLatin1String(key)=="decks"){
                check(number(a["x1"])-number(a["x0"])>=1.e-5);number(a["z"]);
                number(a["crown"]);number(a["rise"]);
                if(a.contains("width"))check(number(a["width"])>=0);
                if(a.contains("offset"))number(a["offset"]);
                if(a.contains("side")){
                    check((a["side"]=="port"||a["side"]=="starboard")&&number(a["width"])>0);
                    check(number(a["inset"])>=0);
                }
            }else{
                const auto p=number(a["at"]);check(!positions.contains(p));positions.insert(p);
            }
        }
    }
    const auto rooms=g["rooms"].toObject();
    check(rooms.size()<=1024);
    for(auto it=rooms.begin();it!=rooms.end();++it){
        check(it.key().size()<=200);
        const auto room=it.value().toObject();label(room["name"]);label(room["use"]);
    }
    for(auto k:{"title","drawing","revision"})if(g.contains(k))label(g[k]);
}
}
