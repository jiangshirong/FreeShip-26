// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDataStream>
#include <QIODevice>
#include <QJsonObject>
#include <QJsonDocument>
#include <QHash>
#include <QVector>
#include <array>
#include <cmath>
#include <stdexcept>
#include <algorithm>

namespace fs::arr {
// A bounded indexed polygon mesh in local coordinates. X/Y are centred and
// Z starts at the bottom. v1 uses 16-bit indices, v2 uses 32-bit indices.
struct EquipmentMesh {
    using Point=std::array<double,3>;
    QVector<Point> points;
    QVector<QVector<quint32>> faces;
    static constexpr int byteLimit=4*1024*1024;
    static constexpr int pointLimit=100000;
    static void check(bool ok){
        if(!ok)throw std::invalid_argument("设备网格无效或超出容量，请简化模型。");
    }
    static void stream(QDataStream& s){
        s.setByteOrder(QDataStream::LittleEndian);
        s.setFloatingPointPrecision(QDataStream::SinglePrecision);
    }
    QString encode() const {
        check(points.size()>=3&&points.size()<=pointLimit&&!faces.empty()&&faces.size()<=byteLimit/8);
        QByteArray bytes;
        QDataStream s(&bytes,QIODevice::WriteOnly);stream(s);
        const bool wide=points.size()>65535;
        s<<quint32(wide?2:1)<<quint32(points.size())<<quint32(faces.size());
        for(const auto& p:points)for(double x:p)s<<float(x);
        for(const auto& f:faces){
            check(f.size()>=3&&f.size()<=65535);
            s<<quint16(f.size());
            for(auto i:f){if(wide)s<<i;else s<<quint16(i);}
            check(bytes.size()<=byteLimit);
        }
        return QString::fromLatin1(bytes.toBase64());
    }
    static EquipmentMesh decode(const QString& payload){
        check(!payload.isEmpty()&&payload.size()<=4*((byteLimit+2)/3));
        const auto raw=QByteArray::fromBase64(payload.toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
        check(raw.size()>=12&&raw.size()<=byteLimit);
        QDataStream s(raw);stream(s);
        quint32 version=0,n=0,m=0;s>>version>>n>>m;
        check((version==1||version==2)&&n>=3&&n<=(version==1?65535u:quint32(pointLimit))&&m>0&&m<=byteLimit/8&&12+12*n+8*m<=raw.size());
        EquipmentMesh mesh;mesh.points.resize(n);mesh.faces.reserve(m);
        for(auto& p:mesh.points)for(int k=0;k<3;++k){
            float x=0;s>>x;check(std::isfinite(x)&&(k==2?(x>=0&&x<=1):std::abs(x)<=.5));p[k]=x;
        }
        for(quint32 i=0;i<m;++i){
            quint16 count=0;s>>count;check(count>=3&&count<=n&&s.device()->bytesAvailable()>=(version==1?2:4)*count);
            auto& face=mesh.faces.emplaceBack(count);
            for(auto& j:face){
                if(version==2)s>>j;
                else{quint16 i=0;s>>i;j=i;}
                check(j<n);
            }
        }
        check(s.status()==QDataStream::Ok&&s.atEnd());
        return mesh;
    }
};

// Built from the original indexed control polygons, never from viewport pixels.
struct EquipmentBuilder {
    using Point=EquipmentMesh::Point;
    QHash<quint64,quint32> remap;
    EquipmentMesh mesh;
    Point lo{},hi{};
    void beginFace(){mesh.faces.emplaceBack();}
    void vertex(quint64 id,Point p){
        auto it=remap.constFind(id);
        if(it!=remap.cend()){mesh.faces.last().append(it.value());return;}
        EquipmentMesh::check(mesh.points.size()<EquipmentMesh::pointLimit);
        if(mesh.points.empty())lo=hi=p;
        for(int k=0;k<3;++k){
            EquipmentMesh::check(std::isfinite(p[k]));
            lo[k]=std::min(lo[k],p[k]);hi[k]=std::max(hi[k],p[k]);
        }
        const auto i=quint32(mesh.points.size());remap.insert(id,i);mesh.points.append(p);mesh.faces.last().append(i);
    }
    QJsonObject finish(QJsonObject a,const QString& id,const QString& type,const QString& label,int layer,
                       const Point* placement=nullptr){
        EquipmentMesh::check(!mesh.faces.empty()&&!mesh.points.empty());
        Point size{},base{};
        for(int k=0;k<3;++k){
            size[k]=hi[k]-lo[k];base[k]=lo[k]+(k==2?0:size[k]*.5);
            for(auto& p:mesh.points)p[k]=size[k]>0?(p[k]-lo[k])/size[k]-(k==2?0:.5):0;
        }
        const auto pos=placement?*placement:base;
        auto types=a["types"].toObject(),parts=a["parts"].toObject();
        EquipmentMesh::check(!types.contains(type)&&!parts.contains(id));
        types[type]=QJsonObject{{"shape","mesh"},{"mesh",mesh.encode()},
            {"length",size[0]},{"width",size[1]},{"height",size[2]},
            {"kg",0},{"gx",0},{"gy",0},{"gz",size[2]*.5}};
        parts[id]=QJsonObject{{"type",type},{"name",label.trimmed().left(120)},{"layer",layer},{"visible",true},
            {"x",pos[0]},{"y",pos[1]},{"z",pos[2]},{"rx",0},{"ry",0},{"rz",0}};
        a["version"]=1;a["types"]=types;a["parts"]=parts;
        return a;
    }
};
// Only validated geometry can use the additional space. Keep the original
// budgets for all other settings, even in a file containing large equipment.
inline constexpr qsizetype meshAllowance=15*1024*1024;
inline qsizetype meshBytes(const QJsonObject& a){
    qsizetype total=0;
    for(const auto& value:a["types"].toObject()){
        const auto type=value.toObject();
        if(type["shape"]=="mesh")total+=type["mesh"].toString().size();
    }
    return std::min(total,meshAllowance);
}
inline void checkEquipmentBudget(const QJsonObject& a){
    if(QJsonDocument(a).toJson(QJsonDocument::Compact).size()>990*1024+meshBytes(a))
        throw std::invalid_argument("设备布置超出容量，请简化模型或使用关联复制。");
}
}
