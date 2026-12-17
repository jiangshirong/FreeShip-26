// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model_snapshot.h"
#include <QPainterPath>
#include <QMap>
#include <atomic>
#include <memory>
#include <stdexcept>
#include <QJsonArray>
namespace fs::ga {
struct HullExtentError final : std::invalid_argument {
    HullExtentError():std::invalid_argument("请选择具有长度、宽度和高度的船壳图层。"){}
};
inline bool hasPanels(const QJsonObject& layout){
    for(auto key:{"decks","transverse","longitudinal"})
        if(!layout.value(key).toArray().isEmpty())return true;
    return false;
}
struct Frame {int number;double x;};
inline int platformSide(const QJsonObject& row){
    const auto side=row.value("side").toString();
    return side=="port"?1:side=="starboard"?-1:0;
}
inline void translatePlate(QJsonObject& p,Vec3 delta){
    if(p.contains("manualKg")||p.contains("savedKg")){
        p["cgX"]=p.value("cgX").toDouble()+delta.x;
        p["cgY"]=p.value("cgY").toDouble()+delta.y;
        p["cgZ"]=p.value("cgZ").toDouble()+delta.z;
    }
}
struct Part {
    QString id,name,material;
    double thickness=0,density=0,area=0;
    double x0=0,x1=0,z=0,rise=0,crown=0,at=0;
    Vec3 center{};
    bool visible=true;
    double width=0,offset=0;
    int side=0; // +Y port, -Y starboard
    double inset=0,manualKg=-1;
    Vec3 manualCenter{};
    double kilograms()const{return manualKg>=0?manualKg:area*thickness*density;}
    Vec3 gravity()const{return manualKg>=0?manualCenter:center;}
    void addArea(double value,Vec3 point){
        if(value<=0)return;
        const double f=value/(area+value);area+=value;
        center.x+=f*(point.x-center.x);center.y+=f*(point.y-center.y);center.z+=f*(point.z-center.z);
    }
    double edgeHeight(double x)const{
        const double u=2*(x-x0)/(x1-x0)-1;
        return z+rise*u*u;
    }
};
inline double crownFactor(const QPolygonF& span,double y){
    if(span.size()<2)return 0.;
    const double t=qBound(0.,(y-span.first().x())/(span.last().x()-span.first().x()),1.);
    return 4*t*(1.-t);
}
struct Band {
    int floor=-1,roof=-1,column=0,room=-1;
    QPainterPath section;
};
struct Strip {
    double a=0,b=0;
    bool open=false;
    QPolygonF hull;
    QVector<Band> spaces;
    QMap<int,QPolygonF> decks;
    QMap<int,QLineF> walls;
    double x()const{return (a+b)*.5;}
};
struct Room {
    QString key,name,use,number;
    double volume=0,start=0,end=0;
    Vec3 center;
    bool open=false,visible=true;
    QStringList equipment,boundaries;
};
struct Device {
    QString number,name;
    Vec3 mount;
    double mass;
    int room=-1,floor=-1;
    bool visible=true;
    std::array<QVector<QPolygonF>,2> projection;
};
struct Design {
    QStringList invalidEquipment;
    QString title,number,revision;
    double lo=0,hi=0,radius=0,bottom=0,top=0,water=0,length=0,beam=0,draft=0;
    QJsonObject principal;
    QVector<Frame> frames;
    QVector<Part> decks,transverse,longitudinal;
    QVector<Strip> strips;
    Strip section;
    QVector<QPolygonF> walls;
    QVector<Room> rooms;
    QVector<Device> equipment;
    bool open=false;
    int nearest(double x)const;
    QPolygonF deckSpanAt(const QString& id,double x)const{
        if(strips.isEmpty())return {};
        for(int i=0;i<decks.size();++i)if(decks[i].id==id){
            const int k=nearest(x);
            const auto span=strips[k].decks.value(i);
            if(span.isEmpty()&&k>0&&x==strips[k].a)return strips[k-1].decks.value(i);
            return span;
        }
        return {};
    }
    QString frameAt(double x)const;
};
double resolveFrame(const QVector<Frame>& frames,const QString& raw);
QVector<Frame> frameList(const QJsonObject& g);
std::shared_ptr<Design> build(const ModelSnapshot& m,const QJsonObject& g,const std::atomic_bool& stop,double sectionX);
}
