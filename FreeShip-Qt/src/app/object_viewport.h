// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "clearance_diagnosis.h"
#include "clearance_shell.h"
#include "core/equipment_mount.h"
#include "mount_gizmo.h"
#include "render/hull_view.h"
#include "ui_language.h"
#include "studio_theme.h"
#include <QToolButton>
#include <QSignalBlocker>
#include <QPainter>
#include <QMouseEvent>
#include <QThreadPool>
#include <QTimer>
#include <QDynamicPropertyChangeEvent>

// Uses vessel coordinates in metres, independently of the document's display units.
class ObjectViewport final:public HullView {
    using V=fs::Vec3;
    using Finding=fs::clearance::Finding;
    double unit=1.;
    QPointF screen(V p)const{return project(fs::mount::mul(p,1./unit));}
    QString partId;
    QToolButton* reverseButton=nullptr;
    std::optional<V> reverseAt;
    void positionReverseButton(QPainter& painter){
        if(!reverseAt){reverseButton->hide();return;}
        const auto anchor=screen(*reverseAt);
        if(!QRectF(rect()).contains(anchor)){reverseButton->hide();return;}
        const auto size=reverseButton->sizeHint();
        const int top=qMin(72,qMax(8,height()-size.height()-8));
        const auto pivot=screen(target);
        const auto radius=MountGizmo::clearance;
        const QRect available=rect().adjusted(8,top,-8,-8);
        const int x=std::clamp(qRound(anchor.x())-size.width()/2,8,qMax(8,width()-8-size.width()));
        const int y=std::clamp(qRound(anchor.y())-size.height()/2,top,qMax(top,height()-8-size.height()));
        QRect box;
        const auto place=[&](int left,int upper){
            const QRect candidate(QPoint(left,upper),size);
            if(available.contains(candidate)&&!gizmo.overlaps(pivot,candidate))box=candidate;
        };
        // The original target and the movable placement can be far apart.
        const int ax=qRound(anchor.x());
        place(ax+55,y);
        if(box.isEmpty())place(ax-55-size.width(),y);
        if(box.isEmpty())place(qCeil(pivot.x()+radius),y);
        if(box.isEmpty())place(qFloor(pivot.x()-radius)-size.width(),y);
        const auto vertical=radius+(gizmo.dragging()?22.:0.);
        if(box.isEmpty())place(x,qCeil(pivot.y()+vertical));
        if(box.isEmpty())place(x,qFloor(pivot.y()-vertical)-size.height());
        if(box.isEmpty()){
            for(int side:{8,width()-8-size.width()})
                for(int row:{height()-8-size.height(),top})
                    if(box.isEmpty())place(side,row);
        }
        if(box.isEmpty()){reverseButton->hide();return;}
        reverseButton->setGeometry(box);
        reverseButton->show();
        reverseButton->raise();
        const QPointF end(qBound(box.left(),ax,box.right()),
                          qBound(box.top(),qRound(anchor.y()),box.bottom()));
        painter.setPen(QPen(studioColor(0x398474),1.25));
        painter.drawLine(anchor,end);
        painter.setBrush(studioColor(0xfafcfa));painter.drawEllipse(anchor,3,3);
    }
    QTimer delay,poll;
    struct LiveJob {
        std::atomic_bool stop{false},ready{false};
        QVector<Finding> rows;
        bool failed=false;
    };
    std::shared_ptr<LiveJob> active;
    QJsonObject pose;
    bool showLive=false,failed=false;
    QVector<Finding> saved;
    void invalidate(){
        if(active)active->stop=true;
        active.reset();poll.stop();delay.stop();failed=false;
    }
    void preview(const QJsonObject& proposed){
        if(!snapshot()||!showLive)return;
        invalidate();
        if(pose.isEmpty())saved=findings;
        pose=proposed;
        findings=pose.isEmpty()?saved:QVector<Finding>{};
        if(!pose.isEmpty())delay.start(105);
        update();
    }
    void live(){
        if(!snapshot()||pose.isEmpty()||!showLive)return;
        auto job=std::make_shared<LiveJob>();active=job;
        QThreadPool::globalInstance()->start([job,source=snapshot(),a=pose,gap=minimum,focus=partId]{
            try{
                auto m=*source;m.arrangement=fs::arr::syncReflections(a);
                const auto report=fs::clearance::check(m,gap*.001,job->stop);
                for(const auto& row:report.rows){
                    if(!focus.isEmpty()&&focus!=row.device&&focus!=row.other)continue;
                    job->rows.append(row);
                    if(job->rows.size()==48)break;
                }
            }catch(...){job->failed=true;}
            job->ready=true;
        });
        poll.start(35);
    }
    QJsonObject part;
    V lo{},hi{};
    std::array<double,6> reserve{};
    std::array<QPointF,6> handles{};
    int dragging=-1;
    QPointF start,direction;
    double initial=0.;
    bool visibleSpace=false;
    V target{},normal{},anchor{};
    bool aligned=false;
    QVector<Finding> findings;
    QString missing;
    void label(QPainter& p,QPointF point,const QString& text,QColor ink){
        auto box=QRectF(p.fontMetrics().boundingRect(text)).adjusted(-5,-3,5,3);
        box.moveTopLeft(point+QPointF(8,6));
        if(box.right()>width()-3)box.moveRight(width()-3);
        if(box.bottom()>height()-3)box.moveBottom(height()-3);
        if(box.left()<2)box.moveLeft(2);
        if(box.top()<2)box.moveTop(2);
        p.setPen(Qt::NoPen);p.setBrush(QColor(255,255,255,224));p.drawRoundedRect(box,3,3);
        p.setPen(ink);p.drawText(box,Qt::AlignCenter,text);
    }
    V face(int i,double distance)const{
        const int axis=i/2;
        V mid=fs::mount::mul(fs::mount::sum(lo,hi),.5);
        auto side=i%2?hi:lo;
        auto shift=(i%2?1.:-1.)*distance;
        if(axis==0)mid.x=side.x+shift;
        if(axis==1)mid.y=side.y+shift;
        if(axis==2)mid.z=side.z+shift;
        const auto moved=pose.value("parts").toObject().value(partId);
        return fs::arr::world(moved.isObject()?moved.toObject():part,mid);
    }
    void service(QPainter& painter){
        QColor edge("#0e796b");
        const auto placed=pose.value("parts").toObject().value(partId).toObject(part);
        for(int i=0;i<6;++i){
            int k=i/2;
            auto a=lo,b=hi;
            double* low[]={&a.x,&a.y,&a.z};double* high[]={&b.x,&b.y,&b.z};
            if(i%2){*low[k]=*high[k];*high[k]+=reserve[i];}
            else{*high[k]=*low[k];*low[k]-=reserve[i];}
            auto tip=screen(face(i,reserve[i]));
            handles[i]=tip;
            if(reserve[i]<=0)continue;
            QPointF corners[8];
            for(int j=0;j<8;++j)corners[j]=screen(fs::arr::world(placed,{j&1?b.x:a.x,j&2?b.y:a.y,j&4?b.z:a.z}));
            painter.setPen(QPen(edge,1.3,Qt::DashLine));painter.setBrush(QColor(9,171,146,24));
            int base=(i%2)<<k,u=1<<((k+1)%3),v=1<<((k+2)%3);
            painter.drawPolygon(QPolygonF{corners[base],corners[base|u],corners[base|u|v],corners[base|v]});
            for(int j=0;j<8;++j)if(!(j&(1<<k)))painter.drawLine(corners[j],corners[j|(1<<k)]);
        }
        for(int i=0;i<6;++i){
            const auto h=handles[i];painter.setBrush(i==dragging?QColor("#f69b27"):Qt::white);
            painter.setPen(QPen(edge,2));painter.drawEllipse(h,5,5);
            QString text=QString(i%2?"+":"−")+QString("XYZ").mid(i/2,1);
            if(reserve[i]>0||dragging==i)text+=" "+QString::number(reserve[i]*1000 ,'f',3)+" mm";
            auto center=screen(fs::arr::world(placed,fs::mount::mul(fs::mount::sum(lo,hi),.5)));
            const auto d=h-center;
            label(painter,h+QPointF(d.x()<0?-painter.fontMetrics().horizontalAdvance(text)-27:0,d.y()<0?-38:0),text,edge);
        }
    }
    void conflict(QPainter& p,const Finding& row,bool annotate){
        using K=fs::clearance::Kind;
        const bool gap=row.kind==K::Gap;
        const QColor color=row.kind==K::Blocked?QColor("#cc8a00"):gap?QColor("#d65a00"):
            row.kind==K::Touch?QColor("#14799e"):QColor("#cf2424");
        const auto first=screen(row.a),second=screen(row.b);
        QColor fill=color;fill.setAlpha(107);p.setPen(Qt::NoPen);p.setBrush(fill);
        for(const auto& t:row.contact.patches)p.drawPolygon(QPolygonF{screen(t[0]),screen(t[1]),screen(t[2])});
        p.setPen(QPen(color,2.3,gap?Qt::DashLine:Qt::SolidLine));
        for(const auto& line:row.contact.segments)p.drawLine(screen(line[0]),screen(line[1]));
        p.drawLine(first,second);p.setBrush(Qt::white);p.drawEllipse(first,4,4);
        if(row.kind>K::Gap){p.setBrush(Qt::NoBrush);p.drawEllipse(first,10,10);}
        if(gap)p.drawEllipse(second,4,4);
        if(annotate){
            const QStringList titles{uiText("设备碰撞"),uiText("穿透曲面"),uiText("检修受阻"),uiText("接触"),uiText("间距不足")};
            auto title=row.kind>K::Gap?problemTitle(row.kind):titles.value(int(row.kind));
            if(gap)title+=QString("  %1 / %2 mm").arg(row.metres*1000,0 ,'f',3).arg(minimum,0 ,'f',3);
            if(row.contact.truncated)title+=QStringLiteral(" · ")+uiText("仅显示部分交线");
            label(p,(first+second)/2,title,color);
        }
    }
    double minimum=0;
    fs::clearancePreview::Shell shell;
    double previewGap=0;
protected:
    bool event(QEvent* e)override{
        if(e->type()==QEvent::DynamicPropertyChange&&
           static_cast<QDynamicPropertyChangeEvent*>(e)->propertyName()=="placementPreview"){
            preview(property("placementPreview").toJsonObject());
        }
        return HullView::event(e);
    }
    void paintEvent(QPaintEvent* event)override{
        HullView::paintEvent(event);
        if(!snapshot())return;
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        if(previewGap>0&&!part.isEmpty()){
            const auto placed=pose.value("parts").toObject().value(partId).toObject(part);
            const auto spec=snapshot()->arrangement.value("types").toObject().value(placed["type"].toString()).toObject();
            const auto result=shell.draw(p,overlayCamera(),placed,spec,unit,previewGap,size());
            const bool ready=result==fs::clearancePreview::Shell::Result::Ready;
            if(property("clearanceShellReady").toBool()!=ready)setProperty("clearanceShellReady",ready);
            if(result==fs::clearancePreview::Shell::Result::Failed)
                label(p,{6.,height()-46.},uiText("无法预览间距范围"),QColor("#875b08"));
        }
        if(visibleSpace)service(p);
        if(aligned){
            const QColor ink("#ab5307");
            auto b=screen(target),a=screen(anchor);
            auto n=screen(fs::mount::sum(target,fs::mount::mul(normal,.01)))-b;
            if(!axialSlide&&std::hypot(n.x(),n.y())>.0001){
                n/=std::hypot(n.x(),n.y());
                auto tangent=QPointF(n.y(),-n.x());
                p.setPen(QPen(ink,1.5,Qt::DashLine));
                p.drawLine(b,b+n*38);
                p.setPen(QPen(ink,1.5));
                p.drawPolyline(QPolygonF{b+n*31+tangent*4,b+n*39,b+n*31-tangent*4});
            }
            const auto v=fs::mount::diff(target,anchor);
            if(QLineF(a,b).length()>24&&!gizmo.dragging()){
                const auto length=arrangementLengthUnit(snapshot()->units);
                const auto value=length.display(std::sqrt(fs::mount::inner(v,v)));
                label(p,{4.,height()-38.},uiText(QStringLiteral("移动 %1 mm")).replace("mm",length.symbol).arg(value,0,'f',3),ink);
            }
        }
        if(!pose.isEmpty()&&(delay.isActive()||active||failed))
            label(p,{6.,height()-24.},uiText(failed?"检查未完成":"正在检查设备与曲面…"),QColor("#875b08"));
        if(previewGap<=0||previewGap==minimum)
            for(int i=0;i<findings.size();++i)conflict(p,findings[i],i==0);
        positionReverseButton(p);
        gizmo.draw(p,target,[this](V at){return screen(at);});
    }
public:
    std::function<void()> fitBackground;
protected:
    void mouseDoubleClickEvent(QMouseEvent* e)override{
        if(e->button()==Qt::LeftButton&&!e->modifiers()&&fitBackground&&!entityAt(e->position())){
            fitBackground();e->accept();return;
        }
        HullView::mouseDoubleClickEvent(e);
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(e->button()==Qt::LeftButton&&gizmo.press(e->position())){e->accept();return;}
        if(gizmo.cancel()){e->accept();return;}
        if(visibleSpace&&e->button()==Qt::LeftButton&&editing){
            for(int i=0;i<6;++i)if(QLineF(handles[i],e->position()).length()<10){
                auto delta=screen(face(i,reserve[i]+.01))-screen(face(i,reserve[i]));
                if(QPointF::dotProduct(delta,delta)<1.e-5)continue;
                start=e->position();direction=delta/.01;initial=reserve[i];dragging=i;
                setFocus();e->accept();return;
            }
        }
        if(dragging>=0){cancelSpace();e->accept();return;}
        HullView::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        if((gizmo.dragging()||!e->buttons())&&gizmo.move(e->position())){e->accept();return;}
        if(dragging<0){HullView::mouseMoveEvent(e);return;}
        reserve[dragging]=std::clamp(initial+QPointF::dotProduct(e->position()-start,direction)/QPointF::dotProduct(direction,direction),0.,10000.);
        if(linked(dragging))reserve[dragging^1]=reserve[dragging];
        field(dragging,reserve[dragging],false);
        auto a=snapshot()->arrangement;
        auto types=a["types"].toObject();auto key=part["type"].toString();auto type=types[key].toObject();
        auto space=type["service"].toObject();
        if(space.isEmpty())for(auto key:fs::clearance::sides)space[key]=0.;
        space[fs::clearance::sides[dragging]]=reserve[dragging];
        if(linked(dragging))space[fs::clearance::sides[dragging^1]]=reserve[dragging];
        type["service"]=space;
        types[key]=type;a["types"]=types;preview(a);update();e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(e->button()==Qt::LeftButton&&gizmo.release(e->position())){e->accept();return;}
        if(dragging<0){HullView::mouseReleaseEvent(e);return;}
        const int side=dragging;dragging=-1;
        preview({});field(side,reserve[side],std::abs(reserve[side]-initial)>1.e-9);update();e->accept();
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(e->key()==Qt::Key_Escape&&gizmo.cancel()){e->accept();return;}
        if(dragging>=0&&e->key()==Qt::Key_Escape){cancelSpace();e->accept();return;}
        HullView::keyPressEvent(e);
    }
    void hideEvent(QHideEvent* e)override{gizmo.cancel();cancelSpace();HullView::hideEvent(e);}
    void contextMenuEvent(QContextMenuEvent*)override{}
    void cancelSpace(){
        if(dragging<0)return;
        const int i=dragging;dragging=-1;reserve[i]=initial;
        if(linked(i))reserve[i^1]=initial;
        preview({});field(i,initial,false);update();
    }
public:
    bool draggingSpace()const{return dragging>=0;}
    ObjectViewport():shell(this){
        reverseButton=new QToolButton(this);
        reverseButton->setObjectName("mount_reverse");
        reverseButton->setCheckable(true);
        reverseButton->setCursor(Qt::PointingHandCursor);
        bindUiText(reverseButton,"text","反转方向");
        bindUiRefresh(reverseButton,[this]{
            reverseButton->setStyleSheet(QStringLiteral(
                "QToolButton#mount_reverse{background:%1;color:%2;border:1px solid %3;"
                "border-radius:8px;padding:6px 11px;}"
                "QToolButton#mount_reverse:hover{background:%4;}"
                "QToolButton#mount_reverse:checked{background:%5;border-color:%6;}")
                .arg(studioColor(0xfafcfa).name(),studioColor(0x1e3532).name(),
                     studioColor(0x84aa9c).name(),studioColor(0xe0efe9).name(),
                     studioColor(0xd6ebe2).name(),studioColor(0x398474).name()));
        });
        reverseButton->hide();
        connect(reverseButton,&QToolButton::toggled,this,[this](bool on){
            if(reverseDirection)reverseDirection(on);
        });
        delay.setSingleShot(true);
        connect(&delay,&QTimer::timeout,this,&ObjectViewport::live);
        connect(&poll,&QTimer::timeout,this,[this]{
            if(!active||!active->ready)return;
            findings=std::move(active->rows);failed=active->failed;
            active.reset();poll.stop();update();
        });
    }
    ~ObjectViewport()override{invalidate();}
    void previewClearance(double mm){
        if(previewGap==mm)return;
        previewGap=mm;
        if(mm<=0)shell.clear();
        setProperty("clearanceShellReady",false);
        update();
    }
    std::function<void(bool)> reverseDirection;
    void mountReverse(std::optional<V> at,bool reversed){
        reverseAt=at;
        const QSignalBlocker block(reverseButton);
        reverseButton->setChecked(reversed);
        if(!at)reverseButton->hide();
        update();
    }
    MountGizmo gizmo{this};
    bool axialSlide=false;
    void mountIndicator(bool on,V at,V to,V axis,fs::mount::MateHandles handles,ModelingLengthUnit length){
        axialSlide=handles.allows(2);
        gizmo.set(on,handles,length);
        aligned=on;anchor=at;target=to;normal=axis;update();
    }
    void checks(bool on){
        if(on==showLive)return;
        showLive=on;
        setProperty("watchPlacement",on);
        if(!on){invalidate();findings.clear();pose={};saved.clear();update();}
    }
    bool editing=false;
    std::function<bool(int)> linked;
    std::function<void(int,double,bool)> field;
    void space(const QString& id,bool on){
        if(!snapshot())return;
        unit=fs::arr::metres(*snapshot());
        if(dragging>=0&&partId==id&&on)return;
        cancelSpace();
        partId=id;
        auto a=snapshot()->arrangement;
        part=a["parts"].toObject()[id].toObject();
        visibleSpace=on&&!part.isEmpty();
        if(visibleSpace){
            auto t=a["types"].toObject()[part["type"].toString()].toObject();
            hi={t["length"].toDouble()/2,t["width"].toDouble()/2,t["height"].toDouble()};
            lo={-hi.x,-hi.y,0};
            for(int i=0;i<6;++i)reserve[i]=t["service"].toObject().value(fs::clearance::sides[i]).toDouble();
        }
        update();
    }
    void results(QVector<Finding> rows,double gap){
        if(!showLive)return;
        if(rows.size()==1&&rows.first().kind>fs::clearance::Kind::Gap)
            focusItems({rows.first().device},{});
        setProperty("conflictCount",int(rows.size()));
        if(pose.isEmpty())findings=std::move(rows);else saved=std::move(rows);
        minimum=gap;update();
    }
    void focusItems(const QStringList& ids,const fs::ga::InteriorPtr& scene){
        if(!snapshot()||!isVisible())return;
        fit();
        if(ids.isEmpty())return;
        bool begun=false;QRectF bounds;
        auto add=[&](V point){
            auto q=screen(point);
            if(!begun){bounds=QRectF(q,q);begun=true;}
            bounds.setCoords(qMin(q.x(),bounds.left()),qMin(q.y(),bounds.top()),qMax(q.x(),bounds.right()),qMax(q.y(),bounds.bottom()));
        };
        auto a=snapshot()->arrangement;
        const auto parts=a["parts"].toObject(),types=a["types"].toObject();
        for(const auto& id:ids){
            const auto p=parts.value(id).toObject(),t=types.value(p["type"].toString()).toObject();
            if(!p.isEmpty()){
                double x=t["length"].toDouble()*.5,y=t["width"].toDouble()*.5,z=t["height"].toDouble();
                for(int k=0;k<8;++k)add(fs::arr::world(p,{k&1?x:-x,k&2?y:-y,k&4?z:0}));
            }
        }
        if(visibleSpace)for(int i=0;i<6;++i)add(face(i,reserve[i]));
        if(scene)for(const auto& f:scene->displayFaces)if(ids.contains(f.id))for(auto q:f.vertices)add(q);
        if(!begun)return;
        auto point=bounds.center();
        const auto factor=qMin(width()/qMax(1.,bounds.width()),height()/qMax(1.,bounds.height()))*(ids.size()==1&&parts.contains(ids.first())?.34:.75);
        zoomAt(point,qBound(.65,factor,250.));panBy(rect().center()-point);
    }
};
