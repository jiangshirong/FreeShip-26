// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/laminate_region.h"
#include <QImage>
#include <QWidget>
#include <functional>
#include <memory>

class QPainter;
namespace fs { class ModelSnapshot; struct Layer; }

QRectF laminateLayerProfile(const fs::ModelSnapshot& model,const fs::Layer& layer);
double laminateRegionArea(const fs::ModelSnapshot& model,const fs::Layer& layer,
                         const QRectF& profile,const QJsonObject& region);

class LaminateRegionView final : public QWidget {
public:
    explicit LaminateRegionView(QWidget* parent=nullptr);
    void setSurface(std::shared_ptr<const fs::ModelSnapshot> model,const fs::Layer* layer,
                    const QRectF& profile,const QString& side);
    void setOutline(const fs::LaminatePolygon& outline,double angle,bool complete);
    void setAngle(double angle){angle_=angle;update();}
    void setPreviewOnly();
    void clearOutline();
    void removeLastPoint();
    const fs::LaminatePolygon& outline()const{return outline_;}
    QPointF projectedPoint(QPointF point)const;
    void draw(QPainter& painter,const QRectF& target,bool preview=false)const;
    std::function<void()> onOutlineChanged;
protected:
    void paintEvent(QPaintEvent*)override;
    void mousePressEvent(QMouseEvent* event)override;
    void mouseMoveEvent(QMouseEvent* event)override;
    void mouseReleaseEvent(QMouseEvent* event)override;
    void keyPressEvent(QKeyEvent* event)override;
private:
    QRectF fitted(const QRectF& target)const;
    std::shared_ptr<const fs::ModelSnapshot> model_;
    const fs::Layer* layer_=nullptr;
    QString side_;
    QRectF profile_;
    QImage silhouette_;
    fs::LaminatePolygon outline_;
    double angle_=0;
    bool closed_=false;
    bool previewOnly_=false;
    qsizetype movingPoint_=-1;
};
