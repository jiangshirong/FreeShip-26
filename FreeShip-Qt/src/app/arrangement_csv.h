// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "layer_panel.h"
#include "core/arrangement_model.h"
#include <QSaveFile>
#include <QMap>
#include <QTextStream>

// A drawing set and its companion CSV always use the same order. The UUID
// remains the persistent key if the set of installed devices changes.
inline QMap<QString,QString> equipmentDrawingNumbers(const QJsonObject& parts){
    QMap<QString,QString> result;
    for(const auto& key:parts.keys())result.insert(key,QString("E%1").arg(result.size()+1,3,10,QChar('0')));
    return result;
}

inline QString saveArrangementList(const fs::ModelSnapshot* m,const QString& path){
    QSaveFile file(path);
    if(file.open(QIODevice::WriteOnly)){
        file.write("\xef\xbb\xbf");
        QTextStream out(&file);
        auto quote=[](QString s){
            if(!s.isEmpty()&&QString("=+-@\t\r").contains(s[0]))s.prepend('\'');
            return '"'+s.replace("\"","\"\"")+'"';
        };
        out<<"Layer,Name,Manufacturer,Model,Mass_kg,CG_X_m,CG_Y_m,CG_Z_m,Item_ID,Definition_ID,Layer_No,Parent_No,Shape,Length_m,Width_m,Height_m,Base_X_m,Base_Y_m,Base_Z_m,RX_deg,RY_deg,RZ_deg,Mirrored,Drawing_No,Mount_X_mm,Mount_Y_mm,Mount_Z_mm,Group_Path\r\n";
        const auto a=m->arrangement,parts=a["parts"].toObject(),types=a["types"].toObject();
        const auto codes=equipmentDrawingNumbers(parts);
        auto write=[&](const fs::Layer* l,QString label,QJsonObject t,fs::arr::Load load,QString id,QString type){
            out<<quote(l?layerDisplayName(*l):QString{})<<','<<quote(label)<<','<<quote(t["maker"].toString())<<','<<quote(t["model"].toString());
            for(double x:{load.kg,load.center.x,load.center.y,load.center.z})out<<','<<QString::number(x,'g',15);
            const auto key=l?QString::number(*l->fileLayerNumber):QString{};
            out<<','<<quote(id)<<','<<quote(type)<<','<<key<<','<<a["parents"].toObject()[key].toVariant().toString();
            const auto p=parts.value(id).toObject();
            out<<','<<quote(t["shape"].toString());
            for(auto k:{"length","width","height"})out<<','<<t.value(k).toVariant().toString();
            for(auto k:{"x","y","z","rx","ry","rz"})out<<','<<p.value(k).toVariant().toString();
            out<<','<<(p.isEmpty()?QString{}:p["mirror"].toBool()?QStringLiteral("1"):QStringLiteral("0"))<<',';
            if(p.isEmpty())out<<",,,";
            else{
                const auto origin=fs::arr::world(p,fs::arr::xyz(t.value("mount").toObject()));
                out<<codes.value(id);
                for(double value:{origin.x,origin.y,origin.z})out<<','<<QString::number(value*1000,'f',2);
            }
            QStringList path;auto parent=p.value("group").toString();
            while(!parent.isEmpty()&&path.size()<64){
                auto g=a.value("groups").toObject().value(parent).toObject();
                path.prepend(g.value("name").toString());parent=g.value("parent").toString();
            }
            out<<','<<quote(path.join(" / "))<<"\r\n";
        };
        for(const auto& l:m->layers)if(l.fileLayerNumber){
            const int n=*l.fileLayerNumber;
            auto w=a["weights"].toObject()[QString::number(n)].toObject();
            if(!w.isEmpty())write(&l,layerDisplayName(l),{},{w["kg"].toDouble(),fs::arr::xyz(w,"g")},QString::number(n),{});
        }
        for(auto i=parts.begin();i!=parts.end();++i){
            const auto p=i.value().toObject();const fs::Layer* source=nullptr;
            if(p.contains("layer"))for(auto& l:m->layers)if(l.fileLayerNumber==p["layer"].toInt()){source=&l;break;}
            const auto type=p["type"].toString();
            write(source,p["name"].toString(),types[type].toObject(),fs::arr::load(a,p),i.key(),type);
        }
        out.flush();if(out.status()==QTextStream::Ok&&file.commit())return {};
    }
    return file.errorString();
}
