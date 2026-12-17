// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/equipment_clearance.h"
#include "core/equipment_mount.h"
#include "render/hull_view.h"
#include <QPainter>
#include <QThreadPool>
#include <QTimer>

// The spherical offset of a triangle is the convex hull of the three
// vertex balls. Project each hull separately so holes and notches survive.
// The union mask also prevents overlapping triangles from adding opacity.
namespace fs::clearancePreview {
using Camera=HullView::OverlayCamera;
using Faces=QVector<std::array<Vec3,3>>;
struct Ellipse {
    QPointF center,radial;
    double radius;
    QPointF support(QPointF n)const{
        const double dot=QPointF::dotProduct(radial,n);
        return center+(n+radial*dot)*(radius/std::sqrt(1+dot*dot));
    }
};
inline Ellipse sphere(const Camera& view,Vec3 point,double radius){
    using namespace fs::mount;
    const auto v=diff(point,view.center);
    const double k=view.inverseDistance,w=1-k*inner(v,view.depth);
    if(w<=radius*k+1e-6)throw std::range_error("clearance near camera");
    const QPointF xy(inner(v,view.right),-inner(v,view.up));
    const double det=w*w-radius*radius*k*k;
    return {view.offset+xy*(view.scale*w/det),xy*(k/std::sqrt(det)),radius*view.scale/std::sqrt(det)};
}
inline QImage render(const Faces& faces,const Camera& view,double radius,QSize size,const std::atomic_bool& stop,bool fast=false,bool* clipped=nullptr){
    if(size.isEmpty()||radius<=0||faces.isEmpty())return {};
    QImage mask(size,QImage::Format_Grayscale8);
    if(mask.isNull())throw std::bad_alloc();
    mask.fill(0);
    QPainter painter(&mask);
    painter.setPen(Qt::NoPen);painter.setBrush(Qt::white);
    // Contact points around each projected ellipse in screen-normal order.
    const int steps=fast?32:96;
    std::array<QPointF,96> normals,outline;
    for(int i=0;i<steps;++i){
        const auto angle=i*6.283185307179586/steps;
        normals[i]={std::cos(angle),std::sin(angle)};
    }
    for(const auto& face:faces){
        if(stop)return {};
        Ellipse e[3];
        for(int j=0;j<3;++j)e[j]=sphere(view,face[j],radius);
        for(int i=0;i<steps;++i){
            const auto n=normals[i];
            auto point=e[0].support(n);
            for(int j=1;j<3;++j){
                auto other=e[j].support(n);
                if(QPointF::dotProduct(other-point,n)>0)point=other;
            }
            if(clipped&&(point.x()<1||point.y()<1||point.x()>=size.width()-1||point.y()>=size.height()-1))
                *clipped=true;
            outline[i]=point;
        }
        painter.drawConvexPolygon(outline.data(),steps);
    }
    painter.end();
    QImage image(size,QImage::Format_ARGB32_Premultiplied);
    if(image.isNull())throw std::bad_alloc();
    image.fill(Qt::transparent);
    const auto rim=qPremultiply(qRgba(213,96,11,222));
    const auto glow=qPremultiply(qRgba(245,150,37,101));
    const auto fill=qPremultiply(qRgba(250,155,37,46));
    const int stride=mask.bytesPerLine();
    const int inner=fast?1:3,outer=fast?3:7;
    for(int y=0;y<size.height();++y){
        if(stop)return {};
        auto* out=reinterpret_cast<QRgb*>(image.scanLine(y));
        const auto* row=mask.constScanLine(y);
        for(int x=0;x<size.width();++x){
            if(!row[x])continue;
            const auto near=[&](int r){
                return (x>=r&&!row[x-r])||(x+r<size.width()&&!row[x+r])
                    ||(y>=r&&!row[x-r*stride])||(y+r<size.height()&&!row[x+r*stride]);
            };
            out[x]=near(inner)?rim:near(outer)?glow:fill;
        }
    }
    return image;
}

// Cluster vertices once on the worker for the interactive pass. Keep even a
// collapsed triangle: a thin pipe still has a nonzero spherical offset.
inline Faces motionFaces(const Faces& faces,const std::atomic_bool& stop){
    constexpr int limit=1400;
    if(faces.size()<=limit)return faces;
    auto lo=faces.first()[0],hi=lo;
    for(const auto& tri:faces){
        if(stop)return {};
        for(auto p:tri){
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
    }
    for(int n:{24,16,10,6,3,2}){
        QSet<quint64> seen;
        Faces result;
        QVector<Vec3> points(n*n*n);
        QVector<bool> used(points.size(),false);
        auto cell=[n](double x,double a,double b){
            return b<=a?0:std::clamp(int((x-a)/(b-a)*n),0,n-1);
        };
        for(const auto& tri:faces){
            if(stop)return {};
            std::array<int,3> ids;
            for(int i=0;i<3;++i){
                auto p=tri[i];
                int k=cell(p.x,lo.x,hi.x)+n*(cell(p.y,lo.y,hi.y)+n*cell(p.z,lo.z,hi.z));
                if(!used[k]){points[k]=p;used[k]=true;}
                ids[i]=k;
            }
            std::sort(ids.begin(),ids.end());
            const quint64 key=(quint64(ids[0])<<32)|(quint64(ids[1])<<16)|ids[2];
            if(seen.contains(key))continue;
            seen.insert(key);
            result.append({points[ids[0]],points[ids[1]],points[ids[2]]});
            if(result.size()>limit)break;
        }
        if(result.size()<=limit)return result;
    }
    return {};
}

// Geometry belongs to the part, not to a particular camera request.
class Shell {
    struct Model {
        Faces faces,quick;
        std::atomic_bool stop{false},ready{false};
    };
    struct Frame {
        Camera camera;
        QSize logical;
        double gap;
        std::atomic_bool stop{false},ready{false};
        QImage quick,fine;
        bool quickClipped=false,fineClipped=false;
        QImage raster(const Faces& faces,bool fast,bool& clipped)const{
            const double budget=fast?420000.:6000000.;
            const double sample=std::min(fast?1.:2.,std::sqrt(budget/std::max(1.,double(logical.width())*logical.height())));
            auto view=camera;
            view.scale*=sample;view.offset*=sample;
            return render(faces,view,gap*.001,logical*sample,stop,fast,&clipped);
        }
        bool canTranslate(const Camera& view)const{
            auto same=[](Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;};
            return camera.scale==view.scale&&camera.inverseDistance==view.inverseDistance&&
                   same(camera.center,view.center)&&same(camera.right,view.right)&&
                   same(camera.up,view.up)&&same(camera.depth,view.depth);
        }
    };
    std::shared_ptr<Frame> frame;
    std::shared_ptr<Model> geometry;
    QJsonObject placement,type;
    QTimer poll,refine;
    void cancelFrame(){
        if(frame)frame->stop=true;
        frame.reset();poll.stop();refine.stop();
    }
    void prepare(const QJsonObject& part,const QJsonObject& spec){
        clear();placement=part;type=spec;
        geometry=std::make_shared<Model>();
        QThreadPool::globalInstance()->start([job=geometry,part,spec]{
            try{
                ModelSnapshot one;
                one.arrangement=QJsonObject{{"parts",QJsonObject{{"selected",part}}},
                    {"types",QJsonObject{{part["type"].toString(),spec}}}};
                auto objects=clearance::drawingGeometry(one,job->stop);
                if(job->stop)return;
                job->faces=std::move(objects["selected"].solid);
                job->quick=motionFaces(job->faces,job->stop);
            }catch(...){job->faces.clear();}
            job->ready=true;
        });
        poll.start(16);
    }
public:
    explicit Shell(QWidget* owner){
        QObject::connect(&poll,&QTimer::timeout,owner,[this,owner]{
            if(!geometry||!geometry->ready||(frame&&!frame->ready))return;
            poll.stop();owner->update();
        });
        refine.setSingleShot(true);
        QObject::connect(&refine,&QTimer::timeout,owner,[this]{
            if(!frame||!geometry)return;
            QThreadPool::globalInstance()->start([job=frame,model=geometry]{
                try{job->fine=job->raster(model->faces,false,job->fineClipped);}
                catch(...){job->fine={};}
                job->ready=true;
            });
            poll.start(16);
        });
    }
    ~Shell(){clear();}
    void clear(){
        cancelFrame();
        if(geometry)geometry->stop=true;
        geometry.reset();placement={};type={};
    }
    enum class Result {Pending,Interactive,Ready,Failed};
    Result draw(QPainter& painter,Camera view,const QJsonObject& part,const QJsonObject& spec,
                double unit,double gap,QSize logical){
        view.center=mount::mul(view.center,unit);
        view.scale/=unit;view.inverseDistance/=unit;
        if(!geometry||placement!=part||type!=spec)prepare(part,spec);
        if(!geometry->ready)return Result::Pending;
        if(geometry->faces.isEmpty())return Result::Failed;
        // A complete projection can pan as a single image. If it was clipped,
        // reproject on exposure so content can re-enter from any edge.
        const bool clipped=frame&&(frame->ready?frame->fineClipped:frame->quickClipped);
        if(!frame||frame->gap!=gap||frame->logical!=logical||!frame->canTranslate(view)||
           (clipped&&view.offset!=frame->camera.offset)){
            cancelFrame();
            frame=std::make_shared<Frame>();
            frame->camera=view;frame->logical=logical;frame->gap=gap;
            try{frame->quick=frame->raster(geometry->quick,true,frame->quickClipped);}
            catch(...){frame->quick={};}
            refine.start(65);
        }
        const bool fine=frame->ready&&!frame->fine.isNull();
        const auto& image=fine?frame->fine:frame->quick;
        if(image.isNull())return frame->ready?Result::Failed:Result::Pending;
        painter.save();painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(view.offset-frame->camera.offset,QSizeF(logical)),image);
        painter.restore();
        return fine?Result::Ready:Result::Interactive;
    }
};
}
