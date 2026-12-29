// SPDX-License-Identifier: GPL-2.0-or-later
#include "laminate_region_view.h"
#include "core/model_snapshot.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <limits>
#include <QtMath>

namespace {
using fs::Vec3;
using fs::HullTriangle;
using Polygon=fs::LaminatePolygon;

QPointF profilePoint(const Vec3& point,const QRectF& bounds){
    return {(point.x-bounds.left())/bounds.width(),(point.z-bounds.top())/bounds.height()};
}

QPointF toDrawing(QPointF point,const QRectF& rect){
    return {rect.left()+point.x()*rect.width(),rect.bottom()-point.y()*rect.height()};
}

Polygon clip(const Polygon& input,const std::array<double,3>& plane){
    if(input.isEmpty())return {};
    const auto distance=[&](QPointF p){return plane[0]+(plane[1]-plane[0])*p.x()+(plane[2]-plane[0])*p.y();};
    Polygon output;
    output.reserve(input.size()+1);
    auto previous=input.last();
    auto before=distance(previous);
    for(auto point:input){
        const auto after=distance(point);
        if((before<0)!=(after<0))output.append(previous+(point-previous)*(before/(before-after)));
        if(after>=0)output.append(point);
        previous=point;before=after;
    }
    return output;
}

Polygon sideOfTriangle(const HullTriangle& triangle,const fs::Layer& layer,const QString& side){
    const Polygon whole{{0,0},{1,0},{0,1}};
    if(layer.symmetric||side=="both")return whole;
    const double sign=side=="positive_y"?1.:-1.;
    const auto& [a,b,c]=triangle.vertices;
    if(sign<0&&a.y==0&&b.y==0&&c.y==0)return {};
    return clip(whole,{a.y*sign,b.y*sign,c.y*sign});
}

template<class Points>
QRectF extent(const Points& points){
    if(points.empty())return {};
    auto x0=points.front().x(), x1=x0, y0=points.front().y(), y1=y0;
    for(auto p:points){x0=std::min(x0,p.x());x1=std::max(x1,p.x());y0=std::min(y0,p.y());y1=std::max(y1,p.y());}
    return {QPointF(x0,y0),QPointF(x1,y1)};
}

bool overlaps(const QRectF& a,const QRectF& b){
    return a.left()<=b.right()&&b.left()<=a.right()&&a.top()<=b.bottom()&&b.top()<=a.bottom();
}

double areaFraction(const Polygon& polygon){
    double area=0;
    for(int i=0;i<polygon.size();++i)area+=fs::laminateSide({},polygon[i],polygon[(i+1)%polygon.size()]);
    return std::abs(area);
}

QImage silhouette(const fs::ModelSnapshot& model,const fs::Layer& layer,const QRectF& profile,const QString& side){
    const int height=std::clamp(qRound(1400.*profile.height()/profile.width()),64,1400);
    QImage image(1400,height,QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#e0e8ef"));
    const QRectF target(1,1,image.width()-2,image.height()-2);
    for(const auto& triangle:model.triangles){
        if(triangle.layer!=layer.id)continue;
        const auto& [a,b,c]=triangle.vertices;
        const auto p=profilePoint(a,profile), q=profilePoint(b,profile), r=profilePoint(c,profile);
        QPolygonF path;
        for(auto uv:sideOfTriangle(triangle,layer,side))path.append(toDrawing(p+(q-p)*uv.x()+(r-p)*uv.y(),target));
        painter.drawPolygon(path);
    }
    return image;
}
}

QRectF laminateLayerProfile(const fs::ModelSnapshot& model,const fs::Layer& layer){
    double x0=INFINITY, x1=-INFINITY, z0=INFINITY, z1=-INFINITY;
    for(const auto& triangle:model.triangles){
        if(triangle.layer!=layer.id)continue;
        for(const auto& p:triangle.vertices){
            x0=std::min(x0,p.x);x1=std::max(x1,p.x);z0=std::min(z0,p.z);z1=std::max(z1,p.z);
        }
    }
    return x1>x0&&z1>z0?QRectF(QPointF(x0,z0),QPointF(x1,z1)):QRectF();
}

double laminateRegionArea(const fs::ModelSnapshot& model,const fs::Layer& layer,
                         const QRectF& profile,const QJsonObject& region){
    if(profile.isEmpty())return 0;
    const auto outline=fs::laminateOutline(region);
    const auto ears=fs::triangulateLaminateOutline(outline);
    if(ears.isEmpty())return 0;
    const auto outlineBounds=extent(outline);
    const int n=int(outline.size());
    struct ClipEdge{QPointF from,to;bool ownsCoincidentTriangle;};
    struct ClipPart{std::array<ClipEdge,3> edges;QRectF bounds;};
    QVector<ClipPart> parts;
    for(const auto& ear:ears){
        ClipPart part;
        for(int i=0;i<3;++i){
            const int a=ear[i], b=ear[(i+1)%3];
            const bool boundary=(a+1)%n==b||(b+1)%n==a;
            part.edges[i]={outline[a],outline[b],boundary||a<b};
        }
        part.bounds=extent(std::array{outline[ear[0]],outline[ear[1]],outline[ear[2]]});
        parts.append(part);
    }
    const QString side=region["side"].toString();
    double area=0;
    for(const auto& triangle:model.triangles){
        if(triangle.layer!=layer.id)continue;
        const auto& [a,b,c]=triangle.vertices;
        const std::array projected{profilePoint(a,profile),profilePoint(b,profile),profilePoint(c,profile)};
        const auto box=extent(projected);
        if(!overlaps(box,outlineBounds))continue;
        const auto domain=sideOfTriangle(triangle,layer,side);
        double fraction=0;
        for(const auto& part:parts){
            if(!overlaps(box,part.bounds))continue;
            Polygon clipped=domain;
            for(const auto& edge:part.edges){
                std::array<double,3> plane;
                for(int i=0;i<3;++i){
                    const double value=fs::laminateSide(edge.from,edge.to,projected[i]);
                    plane[i]=std::abs(value)<=fs::LaminateEpsilon?0:value;
                }
                if(!edge.ownsCoincidentTriangle&&plane==std::array{0.,0.,0.}){clipped.clear();break;}
                clipped=clip(clipped,plane);
                if(clipped.isEmpty())break;
            }
            fraction+=areaFraction(clipped);
        }
        // Clipping in the triangle's own coordinates also handles edge-on faces.
        const Vec3 u{b.x-a.x,b.y-a.y,b.z-a.z},v{c.x-a.x,c.y-a.y,c.z-a.z};
        area+=std::min(fraction,1.)*std::hypot(u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x)*.5;
    }
    if(layer.symmetric&&side=="both")area*=2;
    return area*(model.units=="imperial"?.3048*.3048:1.);
}

LaminateRegionView::LaminateRegionView(QWidget* parent):QWidget(parent){
    setObjectName("LaminateOutlineView");
    setMinimumHeight(130);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
}

void LaminateRegionView::setPreviewOnly(){
    previewOnly_=true;
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    update();
}

void LaminateRegionView::setSurface(std::shared_ptr<const fs::ModelSnapshot> model,const fs::Layer* layer,
                                    const QRectF& profile,const QString& side){
    if(model_==model&&layer_==layer&&profile_==profile&&side_==side)return;
    model_=std::move(model);layer_=layer;profile_=profile;side_=side;
    silhouette_=model_&&layer_&&!profile_.isEmpty()?silhouette(*model_,*layer_,profile_,side_):QImage();
    update();
}

void LaminateRegionView::setOutline(const fs::LaminatePolygon& outline,double angle,bool complete){
    movingPoint_=-1;outline_=outline;angle_=angle;closed_=complete;update();
}

void LaminateRegionView::clearOutline(){
    outline_.clear();closed_=false;update();
    if(onOutlineChanged)onOutlineChanged();
}

void LaminateRegionView::removeLastPoint(){
    if(outline_.isEmpty())return;
    outline_.removeLast();closed_=false;update();
    if(onOutlineChanged)onOutlineChanged();
}

QRectF LaminateRegionView::fitted(const QRectF& target)const{
    QSizeF size=profile_.size();
    if(size.isEmpty())return {};
    size.scale(target.size(),Qt::KeepAspectRatio);
    return {target.center()-QPointF(size.width(),size.height())*.5,size};
}

QPointF LaminateRegionView::projectedPoint(QPointF point)const{
    return toDrawing(point,fitted(QRectF(rect()).adjusted(12,12,-12,-12)));
}

void LaminateRegionView::draw(QPainter& painter,const QRectF& target,bool preview)const{
    if(silhouette_.isNull())return;
    const auto box=fitted(target);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(box,silhouette_);
    if(!preview){
        painter.setPen(QPen(QColor("#667b8c"),1,Qt::DashLine));
        painter.drawRect(box);
    }
    QPolygonF contour;
    for(auto point:outline_)contour.append(toDrawing(point,box));
    const QColor outlineColor("#146970");
    painter.setPen(QPen(outlineColor,2));
    if(closed_&&contour.size()>=3){
        QImage covered(silhouette_.size(),QImage::Format_ARGB32_Premultiplied);
        covered.fill(Qt::transparent);
        {
            QPainter mask(&covered);
            mask.setRenderHint(QPainter::Antialiasing);
            mask.setPen(Qt::NoPen);mask.setBrush(QColor(31,136,140,105));
            QPolygonF boundary;
            for(auto point:outline_)boundary.append(toDrawing(point,QRectF(0,0,covered.width(),covered.height())));
            mask.drawPolygon(boundary);
            mask.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            mask.drawImage(0,0,silhouette_);
        }
        painter.drawImage(box,covered);
        painter.setBrush(Qt::NoBrush);
        painter.drawPolygon(contour);
        const double rad=qDegreesToRadians(angle_);
        const auto line=QPointF(std::cos(rad),-std::sin(rad));
        QPointF center;
        for(auto point:contour)center+=point;
        center/=contour.size();
        if(!contour.containsPoint(center,Qt::OddEvenFill))center=contour.first();
        painter.setBrush(Qt::NoBrush);
        const double length=std::clamp(box.width()*.03,8.,24.);
        const QPointF tip=center+line*length;
        const auto normal=QPointF(-line.y(),line.x());
        painter.drawLine(center-line*length,tip);
        painter.drawPolyline(QPolygonF{tip-line*(length*.32)+normal*(length*.22),tip,tip-line*(length*.32)-normal*(length*.22)});
    }else{
        painter.drawPolyline(contour);
    }
    painter.setBrush(Qt::white);
    if(!preview)
        for(auto point:contour)painter.drawEllipse(point,2.5,2.5);
    painter.restore();
}

void LaminateRegionView::paintEvent(QPaintEvent*){
    QPainter painter(this);
    painter.fillRect(rect(),palette().base());
    draw(painter,QRectF(rect()).adjusted(12,12,-12,-12),previewOnly_);
    if(!previewOnly_){
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(QColor("#146970"));
        painter.setPen(QPen(Qt::white,1.3));
        for(auto point:outline_)painter.drawEllipse(projectedPoint(point),4,4);
    }
}

void LaminateRegionView::mousePressEvent(QMouseEvent* event){
    const auto box=fitted(QRectF(rect()).adjusted(12,12,-12,-12));
    if(event->button()!=Qt::LeftButton||!layer_||box.isEmpty())return;
    for(qsizetype i=0;i<outline_.size();++i){
        const auto offset=toDrawing(outline_[i],box)-event->position();
        if(QPointF::dotProduct(offset,offset)<=64){movingPoint_=i;return;}
    }
    if(!box.contains(event->position())||outline_.size()>=fs::MaximumLaminateOutlinePoints)return;
    // Append to a new outline, or insert on the nearest edge of an existing one.
    const auto p=event->position();
    const QPointF normalized((p.x()-box.left())/box.width(),(box.bottom()-p.y())/box.height());
    if(closed_&&outline_.size()>=3){
        qsizetype next=outline_.size();
        double nearest=std::numeric_limits<double>::max();
        for(qsizetype i=0;i<outline_.size();++i){
            const auto a=toDrawing(outline_[i],box);
            const auto d=toDrawing(outline_[(i+1)%outline_.size()],box)-a;
            const auto length=QPointF::dotProduct(d,d);
            const auto t=length>0?std::clamp(QPointF::dotProduct(p-a,d)/length,0.,1.):0.;
            const auto delta=p-(a+t*d);
            const auto distance=QPointF::dotProduct(delta,delta);
            if(distance<nearest){nearest=distance;next=i+1;}
        }
        outline_.insert(next,normalized);
    }else outline_.append(normalized);
    update();
    if(onOutlineChanged)onOutlineChanged();
}

void LaminateRegionView::mouseMoveEvent(QMouseEvent* event){
    if(movingPoint_<0||movingPoint_>=outline_.size()||!event->buttons().testFlag(Qt::LeftButton))return;
    const auto box=fitted(QRectF(rect()).adjusted(12,12,-12,-12));
    if(box.isEmpty())return;
    const auto p=event->position();
    outline_[movingPoint_]={std::clamp((p.x()-box.left())/box.width(),0.,1.),
                           std::clamp((box.bottom()-p.y())/box.height(),0.,1.)};
    update();
    if(onOutlineChanged)onOutlineChanged();
}

void LaminateRegionView::mouseReleaseEvent(QMouseEvent* event){
    if(event->button()==Qt::LeftButton)movingPoint_=-1;
}

void LaminateRegionView::keyPressEvent(QKeyEvent* event){
    if(event->key()==Qt::Key_Backspace){removeLastPoint();return;}
    QWidget::keyPressEvent(event);
}
