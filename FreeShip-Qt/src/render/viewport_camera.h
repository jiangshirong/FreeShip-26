// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace fs::presentation {
inline double wheelDelta(const QWheelEvent& event){
    return event.pixelDelta().isNull()?event.angleDelta().y():event.pixelDelta().y()*2.0;
}
inline double wheelZoomFactor(double delta){return std::pow(1.0015,delta);}
inline double viewportZoomScale(double scale,double factor,double extent){
    return std::clamp(scale*factor,1e-4/extent,1e7/extent);
}
inline QPointF zoomedViewportOffset(QPointF offset,QPointF anchor,double ratio){
    return anchor+(offset-anchor)*ratio;
}
inline double orbitRadiansPerPixel(double fittedScale,double scale){
    return .008*std::min(1.,fittedScale/scale);
}
}
