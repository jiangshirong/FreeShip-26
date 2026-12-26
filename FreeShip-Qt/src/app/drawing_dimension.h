// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QPointF>
namespace fs::ga {
template<class Draw> void dimensionLines(QPointF a,QPointF b,double size,Draw draw){
    const QPointF tick=a.x()==b.x()&&a.y()!=b.y()?QPointF(size,0):QPointF(0,size);
    if(a!=b)draw(a,b);
    draw(a-tick,a+tick);
    if(a!=b)draw(b-tick,b+tick);
}
}
