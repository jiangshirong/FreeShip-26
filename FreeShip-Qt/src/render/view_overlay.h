// Read-only view annotations matching FreeShip.DrawToViewport. GPL-2.0-or-later.
#pragma once
#include "core/model_snapshot.h"
#include "label_layout.h"
#include "overlay_animation.h"
#include <QFont>
#include <functional>
namespace fs::presentation {
struct HullReviewPalette;
struct Annotation {QString key,text;QPointF anchor,preferred;QColor color;LabelKind kind=LabelKind::Point;bool symbol=false;};
struct HorizontalReferences {Vec3 minimum,maximum;double waterlineZ=0;};
struct ViewOverlay {
    struct ReferenceSlots {qsizetype stroke=-1,label=-1;};
    QVector<Stroke> grid,wave;
    QVector<Annotation> labels;
    std::array<ReferenceSlots,2> references;
};
void updateHorizontalReferences(ViewOverlay& overlay,const ModelSnapshot& model,int view,const QFont& font,
                                const std::function<QPointF(Vec3)>& project,const HorizontalReferences& frame,
                                const QColor& datumInk);
// view: 0 profile, 1 plan, 2 body, 3 perspective (HullProjection order).
ViewOverlay makeOverlay(const ModelSnapshot& model,int view,bool grid,bool hydro,const QFont& font,
                        const std::function<QPointF(Vec3)>& project,const std::array<bool,4>& kinds,
                        const HullReviewPalette* palette);
QString dimension(double value,bool imperial);
}
