// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/equipment_mount.h"
#include "modeling_length_unit.h"
#include "render/view_rotation_ring.h"
#include <QApplication>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QPainter>
#include <functional>

// The view owns the gesture. The panel owns the uncommitted pose.
class MountGizmo final:public QObject {
    struct Handle {
        QPointF base,tip,velocity;
        ViewRotationRing ring;
        QPolygonF path;
    };
    QWidget* view;
    QDoubleSpinBox* input;
    ModelingLengthUnit unit{"m",1.};
    fs::mount::MateHandles axes;
    std::array<Handle,6> geometry{};
    Handle pressed;
    int active=-1,editing=-1,hover=-1;
    QPointF start;
    double previous=0,delta=0;
    bool moved=false,enabled=false;
    static double length(QPointF v){return std::hypot(v.x(),v.y());}
    static double distance(QPointF p,QPointF a,QPointF b){
        auto d=b-a;
        return length(p-a-d*std::clamp(QPointF::dotProduct(p-a,d)/
                    std::max(1.e-12,QPointF::dotProduct(d,d)),0.,1.));
    }
    int hit(QPointF p)const{
        int best=-1;
        double score=7.;
        for(int i=0;i<6;++i)if(axes.allows(i)){
            const auto& h=geometry[i];
            if(h.path.empty())continue;
            if((i<3||axes.kind==fs::mount::Mate::Point)&&length(h.tip-p)<9.)return i;
            for(int j=1;j<h.path.size();++j){
                double d=distance(p,h.path[j-1],h.path[j]);
                if(d<score){best=i;score=d;}
            }
        }
        return best;
    }
    bool eventFilter(QObject* obj,QEvent* e)override{
        if(obj==input&&e->type()==QEvent::KeyPress&&
           static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape){
            editing=-1;input->hide();view->setFocus();return true;
        }
        return false;
    }
    QString suffix(int h)const{return h<3?unit.suffix():QStringLiteral("°");}
    void edit(int h,QPointF at){
        input->setSuffix(suffix(h));
        input->setRange(h<3?unit.display(-10000.):-36000.,h<3?unit.display(10000.):36000.);
        input->setSingleStep(h<3?unit.display(.001):1.);
        input->setValue(0.);
        input->resize(std::min(view->width(),std::max(148,input->sizeHint().width())),input->sizeHint().height());
        input->move(std::clamp(int(at.x())+10,0,std::max(0,view->width()-input->width())),
                    std::clamp(int(at.y())+10,0,std::max(0,view->height()-input->height())));
        editing=h;input->show();input->raise();input->setFocus();input->selectAll();
    }
public:
    static constexpr double arrowLength=83.;
    static constexpr double clearance=arrowLength+9.+8.;
    bool overlaps(QPointF center,QRectF box)const{
        if(!input->isHidden()&&box.intersects(input->geometry().adjusted(-6,-6,6,6)))return true;
        if(dragging())box.adjust(0,-22,0,22);
        const QPointF nearest(qBound(box.left(),center.x(),box.right()),
                              qBound(box.top(),center.y(),box.bottom()));
        return length(nearest-center)<clearance;
    }
    std::function<void(int,double,bool)> change;
    explicit MountGizmo(QWidget* parent):view(parent),input(new QDoubleSpinBox(parent)){
        input->setObjectName("mount_handle_delta");input->hide();
        input->setDecimals(3);input->setKeyboardTracking(false);
        input->setButtonSymbols(QAbstractSpinBox::NoButtons);
        input->installEventFilter(this);
        connect(input,&QDoubleSpinBox::editingFinished,this,[this]{
            if(editing<0)return;
            const int h=editing;editing=-1;
            const double amount=h<3?unit.model(input->value()):input->value();
            input->hide();
            if(enabled&&change&&amount!=0)change(h,amount,true);
        });
    }
    void set(bool on,fs::mount::MateHandles handles,ModelingLengthUnit display){
        if(!on||axes.kind!=handles.kind||display.scale!=unit.scale){
            active=editing=hover=-1;input->hide();geometry={};
        }
        enabled=on;axes=handles;unit=display;
    }
    template<class Project>
    void draw(QPainter& p,fs::Vec3 center,Project project){
        if(!enabled)return;
        const auto b=project(center);
        QPointF velocity[3];
        for(int i=0;i<3;++i)
            velocity[i]=(project(fs::mount::sum(center,fs::mount::mul(axes.basis[i],.001)))-b)*1000.;
        const QColor colors[]{QColor("#be4232"),QColor("#168050"),QColor("#2569bf")};
        p.save();
        for(int i=5;i>=0;--i)if(axes.allows(i)){
            auto& h=geometry[i];
            int a=i%3;
            const bool hot=i==(active>=0?active:hover);
            const QColor ink=hot?colors[a].lighter(130):colors[a];
            h.base=b;
            if(i>=3){
                auto u=velocity[(a+1)%3],v=velocity[(a+2)%3];
                h.ring=ViewRotationRing::forMate(b,u,v);
                if(h.ring.u.isNull()&&h.ring.v.isNull()){h.path.clear();continue;}
                h.path=h.ring.paths(false).front();h.tip=h.ring.label(a+1);
            }else{
                h.velocity=velocity[a];
                const double scale=std::max({length(velocity[0]),length(velocity[1]),length(velocity[2]),1.e-6});
                if(length(h.velocity)<.04*scale)h.velocity=QPointF(0,-scale);
                auto d=h.velocity/length(h.velocity);
                h.tip=b+d*arrowLength;h.path={b+d*12.,b+d*(arrowLength-12.)};
            }
            p.setPen(QPen(Qt::white,hot?7.:5.,Qt::SolidLine,Qt::RoundCap));p.drawPolyline(h.path);
            p.setPen(QPen(ink,hot?4.:2.5,Qt::SolidLine,Qt::RoundCap));p.drawPolyline(h.path);
            p.setBrush(ink);p.setPen(QPen(Qt::white,1.4));
            if(i<3){
                auto d=(h.tip-b)/arrowLength,side=QPointF(-d.y(),d.x())*6.;
                p.drawPolygon(QPolygonF{h.tip,h.tip-d*14.+side,h.tip-d*14.-side});
            }else if(axes.kind==fs::mount::Mate::Point){
                p.drawEllipse(h.tip,10,10);
                p.drawText(QRectF(h.tip-QPointF(10,10),QSizeF(20,20)),Qt::AlignCenter,QString("XYZ").mid(a,1));
            }
        }
        if(active>=0&&moved){
            const QString value=QString::number(active<3?unit.display(delta):delta,'f',3)+suffix(active);
            auto box=QRectF(p.fontMetrics().boundingRect(value)).adjusted(-6,-3,6,3);
            box.moveCenter(b+QPointF(0,b.y()>105?-91:91));
            box.moveLeft(std::clamp(box.left(),0.,std::max(0.,view->width()-box.width())));
            p.setPen(Qt::NoPen);p.setBrush(Qt::white);p.drawRoundedRect(box,3,3);
            p.setPen(colors[active%3]);p.drawText(box,Qt::AlignCenter,value);
        }
        p.restore();
    }
    bool dragging()const{return active>=0;}
    bool press(QPointF pos){
        if(!enabled||!change)return false;
        active=hit(pos);
        if(active<0)return false;
        start=pos;pressed=geometry[active];moved=false;delta=0;
        if(active>=3)previous=pressed.ring.angleAt(pos);
        view->setFocus();view->update();return true;
    }
    bool move(QPointF pos){
        if(!enabled)return false;
        if(active<0){
            const int next=hit(pos);
            if(hover!=next){hover=next;view->update();}
            return next>=0;
        }
        if(!moved&&length(pos-start)<QApplication::startDragDistance())return true;
        moved=true;
        if(active<3){
            const auto v=pressed.velocity;
            delta=QPointF::dotProduct(pos-start,v)/QPointF::dotProduct(v,v);
        }else{
            const auto angle=pressed.ring.angleAt(pos);
            delta+=std::remainder((angle-previous)*180./ViewRotationRing::Pi,360.);
            previous=angle;
        }
        change(active,delta,false);return true;
    }
    bool release(QPointF pos){
        if(active<0)return false;
        move(pos);
        const int h=active;active=hover=-1;
        if(moved)change(h,delta,true);
        else edit(h,pos);
        view->update();return true;
    }
    bool cancel(){
        if(active<0)return false;
        const int h=active;active=hover=-1;
        change(h,0,false);view->update();return true;
    }
};
