// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "arrangement_model.h"
#include "general_design.h"
#include <QUuid>

namespace fs::objects {
inline QString uid(){return QUuid::createUuid().toString(QUuid::WithoutBraces);}
inline QString legacy(int n){
    return QUuid::createUuidV5(QUuid("{157cbeca-80b9-45db-9b03-fc985eacd659}"),QByteArray::number(n)).toString(QUuid::WithoutBraces);
}
// Old FBMs keep their original bytes until the user edits the object catalogue.
// Create only the occupied paths. Never infer layer 0 from an absent layer key.
inline QJsonObject organized(const ModelSnapshot& m,QJsonObject a){
    auto parts=a.value("parts").toObject(),groups=a.value("groups").toObject();
    const auto parents=a.value("parents").toObject();
    bool changed=false;
    for(const auto& id:parts.keys()){
        auto p=parts.value(id).toObject();
        if(!p.contains("layer"))continue;
        changed=true;
        int n=p.take("layer").toInt();
        p["group"]=legacy(n);parts[id]=p;
        for(int depth=0;depth<64&&!groups.contains(legacy(n));++depth){
            QString name=QString::number(n);
            for(auto& l:m.layers)if(l.fileLayerNumber&&*l.fileLayerNumber==n&&!l.name.isEmpty())name=l.name;
            QJsonObject row{{"name",name.left(120)},{"originLayer",n}};
            auto next=parents.value(QString::number(n));
            if(next.isDouble())row["parent"]=legacy(next.toInt());
            groups[legacy(n)]=row;
            if(!next.isDouble())break;
            n=next.toInt();
        }
    }
    // Flatten only generated folders. A user-created folder may share its name.
    QSet<QString> skip;
    for(auto i=groups.begin();i!=groups.end();++i){
        const auto g=i.value().toObject();
        if(!g.contains("originLayer"))continue;
        const int n=g.value("originLayer").toInt();
        if(i.key()!=legacy(n))continue;
        const auto name=g.value("name").toString().trimmed();
        const auto number=QString::number(n);
        bool automatic=name==number||name=="图层 "+number||name=="图层"+number||
            name=="Layer "+number||name=="Layer"+number;
        for(const auto& l:m.layers)if(l.fileLayerNumber==n&&l.defaultNameNumber&&l.name==name)automatic=true;
        if(automatic)skip.insert(i.key());
    }
    if(!skip.isEmpty()){
        auto lift=[&](QJsonObject row,QString key){
            auto id=row.value(key).toString();
            if(!skip.contains(id))return row;
            for(int depth=0;depth<64&&skip.contains(id);++depth)id=groups.value(id).toObject().value("parent").toString();
            if(id.isEmpty())row.remove(key);else row[key]=id;
            return row;
        };
        for(auto key:groups.keys())if(!skip.contains(key))groups[key]=lift(groups.value(key).toObject(),"parent");
        for(auto key:parts.keys())parts[key]=lift(parts.value(key).toObject(),"group");
        auto general=a.value("general").toObject();
        for(auto k:{"decks","transverse","longitudinal"}){
            auto plates=general.value(k).toArray();
            for(int j=0;j<plates.size();++j)plates[j]=lift(plates.at(j).toObject(),"group");
            if(!plates.isEmpty())general[k]=plates;
        }
        auto rooms=general.value("rooms").toObject();
        for(auto id:rooms.keys())rooms[id]=lift(rooms.value(id).toObject(),"group");
        if(!rooms.isEmpty())general["rooms"]=rooms;
        if(!general.isEmpty())a["general"]=general;
        for(auto id:skip)groups.remove(id);
        changed=true;
    }
    if(changed){
        if(groups.isEmpty())a.remove("groups");else a["groups"]=groups;
        if(!parts.isEmpty())a["parts"]=parts;
    }
    return a;
}
struct Entry {
    QString kind;
    QJsonObject fields;
    arr::Load weight;
    double area=0;
    QString parent()const{return fields.value(kind=="groups"?"parent":"group").toString();}
    bool group()const{return kind=="groups";}
    bool space()const{return kind=="rooms";}
    bool part()const{return kind=="parts";}
    bool plate()const{return !group()&&!space()&&!part();}
};
struct Catalog {
    QJsonObject a;
    QMap<QString,Entry> rows;
    QMap<QString,ga::Room> spaces;
    explicit Catalog(const ModelSnapshot& model,const ga::Design* design=nullptr):a(organized(model,model.arrangement)){
        const auto g=a.value("general").toObject();
        for(auto key:{"groups","parts"}){
            const auto items=a.value(key).toObject();
            for(auto i=items.begin();i!=items.end();++i){
                auto p=i.value().toObject();
                if(!p.contains("reflectionOf"))rows[i.key()]={key,p,{}};
            }
        }
        const auto parts=a.value("parts").toObject();
        for(auto it=parts.begin();it!=parts.end();++it){
            const auto p=it.value().toObject();
            const auto id=p.value("reflectionOf").toString(it.key());
            const auto l=arr::load(a,p);
            if(rows.contains(id))rows[id].weight.add(l.kg,l.center);
        }
        for(auto k:{"decks","transverse","longitudinal"})for(auto v:g.value(k).toArray()){
            auto p=v.toObject();rows[p["id"].toString()]={k,p,{}};
        }
        if(!design)return;
        for(auto list:{&design->decks,&design->transverse,&design->longitudinal})for(auto& plate:*list){
            auto& row=rows[plate.id];row.area=plate.area;
            row.weight={plate.kilograms(),plate.gravity()};
        }
        for(auto& room:design->rooms){
            const auto id=room.key;spaces[id]=room;
            rows[id]={"rooms",QJsonObject{{"name",room.name},{"use",room.use}},{}};
            const auto saved=g.value("rooms").toObject().value(id).toObject();
            if(!saved.isEmpty())rows[id].fields=saved;
        }
    }
    bool within(QString id,const QSet<QString>& roots)const{
        for(int d=0;d<=64&&!id.isEmpty();++d){
            if(roots.contains(id))return true;
            const auto it=rows.constFind(id);if(it==rows.cend())break;
            id=it->parent();
        }
        return false;
    }
    QSet<QString> leaves(const QSet<QString>& roots)const{
        QSet<QString> ids;
        for(auto i=rows.begin();i!=rows.end();++i)if(!i->group()&&within(i.key(),roots))ids.insert(i.key());
        return ids;
    }
    void write(const QString& id,Entry row){
        const auto key=row.kind;
        if(row.group()||row.part()){
            auto map=a.value(key).toObject();map[id]=row.fields;a[key]=map;
        }else{
            auto g=a.value("general").toObject();
            if(row.space()){
                auto rooms=g.value(key).toObject();rooms[id]=row.fields;g[key]=rooms;
            }else{
                auto plates=g.value(key).toArray();int i=0;
                while(i<plates.size()&&plates[i].toObject()["id"]!=id)++i;
                if(i==plates.size())plates.append(row.fields);else plates[i]=row.fields;
                g[key]=plates;
            }
            a["general"]=g;
        }
        rows[id]=row;
    }
    bool canMove(const QSet<QString>& roots,const QString& target)const{
        if(!target.isEmpty()&&(!rows.value(target).group()||within(target,roots)))return false;
        for(auto id:roots)if(rows.contains(id)&&rows.value(id).parent()!=target&&!within(rows.value(id).parent(),roots))return true;
        return false;
    }
    void move(const QSet<QString>& roots,const QString& target){
        if(!canMove(roots,target))return;
        for(auto id:roots){
            auto row=rows.value(id);if(row.kind.isEmpty()||within(row.parent(),roots))continue;
            const auto k=row.group()?"parent":"group";
            if(target.isEmpty())row.fields.remove(k);else row.fields[k]=target;
            write(id,row);
        }
    }
    void erase(const QString& id){
        auto row=rows.value(id);
        if(row.group()){
            const auto parent=row.parent();
            for(const auto& child:rows.keys())if(rows.value(child).parent()==id)move({child},parent);
            auto groups=a.value("groups").toObject();groups.remove(id);a["groups"]=groups;
            auto g=a.value("general").toObject(),labels=g.value("rooms").toObject();
            for(auto key:labels.keys()){
                auto r=labels.value(key).toObject();
                if(r.value("group")==id){if(parent.isEmpty())r.remove("group");else r["group"]=parent;labels[key]=r;}
            }
            if(!labels.isEmpty()){g["rooms"]=labels;a["general"]=g;}
        }else if(row.plate()){
            auto g=a.value("general").toObject();auto items=g.value(row.kind).toArray();
            for(int i=0;i<items.size();++i)if(items[i].toObject()["id"]==id){items.removeAt(i);break;}
            g[row.kind]=items;a["general"]=g;
        }
    }
    // A group is a selection of physical members. Generated spaces are never
    // translated or cloned. Retain each shared definition once per copied batch.
    QStringList translate(const QSet<QString>& roots,Vec3 delta,bool copy,const QJsonObject* source=nullptr){
        QMap<QString,QString> clones,linked;
        const auto old=(source?*source:a).value("parts").toObject();
        QStringList result;
        if(copy)for(auto it=rows.begin();it!=rows.end();++it)
            if(!it->space()&&within(it.key(),roots))clones[it.key()]=uid();
        for(const auto& id:rows.keys()){
            auto e=rows.value(id);auto& p=e.fields;
            if(!within(id,roots)||e.space()||(!copy&&e.group()))continue;
            auto shift=[&](QString field,double d){
                if(d==0)return;
                p[field]=p.value(field).toDouble()+d;p.remove(field+"_fr");
            };
            if(e.part()){shift("x",delta.x);shift("y",delta.y);shift("z",delta.z);}
            if(e.kind=="decks"){shift("x0",delta.x);shift("x1",delta.x);shift("z",delta.z);const int side=ga::platformSide(p);
                double dy=delta.y;
                if(side){
                    const double inset=p.value("inset").toDouble();
                    p["inset"]=std::max(0.,inset-side*dy);
                    dy=side*(inset-p.value("inset").toDouble());
                }else if(p.value("width").toDouble()>0)shift("offset",dy);
                else dy=0;
                ga::translatePlate(p,{delta.x,dy,delta.z});}
            if(e.kind=="transverse"){shift("at",delta.x);ga::translatePlate(p,{delta.x,0,0});}
            if(e.kind=="longitudinal"){shift("at",delta.y);ga::translatePlate(p,{0,delta.y,0});}
            if(copy){
                p["name"]=p.value("name").toString().left(74)+" (2)";
                if(clones.contains(e.parent()))p[e.group()?"parent":"group"]=clones.value(e.parent());
                if(e.plate())p["id"]=clones[id];
                if(e.part()){
                    auto types=a.value("types").toObject();const auto t=p.value("type").toString();
                    if(!linked.contains(t)){linked[t]=uid();types[linked[t]]=source?source->value("types").toObject().value(t):types.value(t);a["types"]=types;}
                    p["type"]=linked[t];
                }
                if(roots.contains(id))result<<clones[id];
            }
            write(copy?clones[id]:id,e);
        }
        if(copy){
            auto parts=a.value("parts").toObject();
            for(auto v:old){
                const auto src=v.toObject().value("reflectionOf").toString();
                if(clones.contains(src))parts[uid()]=QJsonObject{{"reflectionOf",clones[src]}};
            }
            if(!parts.isEmpty())a["parts"]=parts;
        }
        return result;
    }
};
}
