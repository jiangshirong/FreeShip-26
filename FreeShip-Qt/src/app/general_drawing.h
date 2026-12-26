// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/equipment_section.h"
#include <QPageSize>
#include <QPainter>
namespace fs::ga {
struct Options {
    bool a3=false,grid=true,devices=true,labels=true,section=false;
    double x=0,ratio=0;
    QSet<QString> hidden;
};
struct Linework {
    QString layer;
    QPolygonF points;
    bool closed=false;
    double width=2;
    Qt::PenStyle pen=Qt::SolidLine;
    QString source={}; // arrangement part ID, independent of display numbering
};
struct Caption {
    QPointF point;
    QString label;
    double size,width;
    QString layer="NOTES",source={};
};
struct View {
    QString title;
    QVector<Linework> paths;
    QVector<Caption> text;
    double xmid=0,ymid=0,width=0,height=0;
};
struct Sheets {
    std::shared_ptr<const Design> design;
    Options settings;
    QVector<View> views;
    QStringList pages;
    double scale=1,minimum=1;
    int viewPages=0,roomPages=0;
    Sheets(std::shared_ptr<const Design> model,Options o,const DrawingSections& cuts);
    void paint(QPainter& p,int page)const;
    bool pdf(const QString& file)const;
    bool dxf(const QString& file)const;
};
}
