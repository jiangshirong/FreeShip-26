// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace fs::paper {
inline constexpr double overlapMm=10.;
inline constexpr int maximumPages=500;
inline const QRectF a4InkMm(10,20,277,168);

inline int tileCount(double extent,double span,double lap) {
    // Physical conversions can land just above an exact page boundary.
    const double count=1+std::ceil(std::max(0.,extent-span-1e-9)/(span-lap));
    return std::isfinite(count)&&count<=maximumPages?int(count):maximumPages+1;
}

// All geometry is in paper millimetres. The last tile uses the same stride
// as the others, so the physical overlap never changes at the far edge.
struct Tiles {
    QRectF ink;
    int columns=1, rows=1;
    Tiles(QRectF area,const QSizeF& drawing):ink(area),
        columns(tileCount(drawing.width(),area.width(),overlapMm)),
        rows(tileCount(drawing.height(),area.height(),overlapMm)){}
    int count() const {return columns*rows;}
    QPointF offset(int col,int row) const {
        return {col*(ink.width()-overlapMm),row*(ink.height()-overlapMm)};
    }
};

inline void cross(QPainter& painter,QPointF point) {
    painter.drawLine(point-QPointF(2,0),point+QPointF(2,0));
    painter.drawLine(point-QPointF(0,2),point+QPointF(0,2));
}

inline void scissors(QPainter& painter,QPointF point,bool vertical,QColor color) {
    painter.save();painter.translate(point);
    if(vertical)painter.rotate(-90);
    painter.setPen(QPen(color,.30));painter.setBrush(Qt::NoBrush);
    for(double side:{-1.,1.}){
        painter.drawEllipse(QPointF(-1.75,side*.95),.78,.68);
        painter.drawLine(QPointF(-1.1,side*.65),QPointF(2.3,-side*1.0));
    }
    painter.restore();
}

inline void ruler(QPainter& painter,QPointF start) {
    painter.save();
    painter.setPen(QPen(Qt::black,.2));
    const auto end=start+QPointF(100,0);
    painter.drawLine(start,end);
    painter.drawLine(start-QPointF(0,2),start+QPointF(0,2));
    painter.drawLine(end-QPointF(0,2),end+QPointF(0,2));
    auto font=painter.font();font.setPixelSize(3);painter.setFont(font);
    painter.drawText(QRectF(end.x()+3,end.y()-5,24,10),Qt::AlignLeft|Qt::AlignVCenter,QStringLiteral("100 mm"));
    painter.restore();
}

inline void trimAndAlign(QPainter& painter,const Tiles& tiles,int col,int row,QSizeF paper,
                         const QPainterPath& protectedInk={}) {
    if(tiles.count()<=1)return;
    painter.save();
    const auto area=tiles.ink;
    QPainterPath space;space.addRect(QRectF(QPointF(),paper));
    if(!protectedInk.isEmpty())painter.setClipPath(space.subtracted(protectedInk),Qt::IntersectClip);
    const QColor grey(110,110,110);
    const auto cut=[&](bool vertical){
        QPen pen(grey,.16,Qt::CustomDashLine,Qt::FlatCap);pen.setDashPattern({12,8});
        painter.setPen(pen);
        if(vertical){
            const double x=area.left()+overlapMm/2;
            painter.drawLine(QLineF(x,6,x,paper.height()-6));
            scissors(painter,{x+3,paper.height()-11},true,grey);
        }else{
            const double y=area.top()+overlapMm/2;
            painter.drawLine(QLineF(6,y,paper.width()-6,y));
            scissors(painter,{8,y-3},false,grey);
        }
    };
    if(col>0)cut(true);
    if(row>0)cut(false);
    painter.restore();
    painter.save();painter.setPen(QPen(grey,.25));
    for(double y:{area.top()-4,area.bottom()+4}){
        if(col>0)cross(painter,{area.left()+overlapMm/2,y});
        if(col+1<tiles.columns)cross(painter,{area.right()-overlapMm/2,y});
    }
    for(double x:{area.left()-4,area.right()+4}){
        if(row>0)cross(painter,{x,area.top()+overlapMm/2});
        if(row+1<tiles.rows)cross(painter,{x,area.bottom()-overlapMm/2});
    }
    painter.restore();
}
}
