// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "spreadsheet_transfer.h"

#include "core/curve_import.h"
#include "app/studio_theme.h"
#include "feedback_text.h"
#include "render/hull_view.h"
#include "render/viewport_camera.h"
#include "studio_motion.h"
#include "studio_ui.h"
#include "ui_language.h"

#include <QButtonGroup>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPromise>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

class CurveImportCanvas final : public QWidget {
public:
    using Source=QVector<QVector<fs::Vec3>>;
    using Fits=QVector<fs::exchange::TextCurveComparison>;
    CurveImportCanvas() {
        setObjectName("CurveImportCanvas");
        setMinimumSize(360,220);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setMouseTracking(true);
        setAccessibleName(uiText("曲线拟合预览"));
        scrollEnd_.setSingleShot(true);
        scrollEnd_.setInterval(100);
        connect(&scrollEnd_,&QTimer::timeout,this,qOverload<>(&QWidget::update));
    }
    void setCurves(Source source,Fits fits) {
        if(source.isEmpty())cameras_={};
        source_=std::move(source);fits_=std::move(fits);hovered_=-1;perspectiveFitScale_=0;rebuild();
    }
    void setView(HullProjection view) {
        if(view==view_)return;
        scrollEnd_.stop();gesture_=Gesture::None;hovered_=-1;view_=view;rebuild();
    }
    void highlight(int row,QSet<int> fixed) {
        if(row==active_&&fixed==fixed_)return;
        raster_={};
        active_=row;fixed_=std::move(fixed);update();
    }
    QJsonObject navigationEvidence()const{
        return {{"projections",projectionBuilds_},{"vertices",vertexCount_},{"raster_builds",rasterBuilds_},{"raster_hits",rasterHits_},
                {"zoom",camera().zoom},{"pan_x",camera().pan.x()},{"pan_y",camera().pan.y()},
                {"fitted_paths",int(std::count_if(fitted_.cbegin(),fitted_.cend(),[](const auto& path){return !path.isEmpty();}))}};
    }
    std::function<void(int)> onPick;

protected:
    void resizeEvent(QResizeEvent* event)override {
        perspectiveFitScale_=0;
        QWidget::resizeEvent(event);rebuild();
    }
    void paintEvent(QPaintEvent*)override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QColor("#c8dcd5"));p.setBrush(QColor("#edf3f0"));
        const auto panel=QRectF(rect()).adjusted(.5,.5,-.5,-.5);
        p.drawRoundedRect(panel,6,6);
        if(raw_.isEmpty()){
            p.setPen(QColor("#46625c"));p.drawText(rect(),Qt::AlignCenter,uiText("选择 TXT 文件后预览曲线"));
            return;
        }
        QPainterPath clip;clip.addRoundedRect(panel.adjusted(1,1,-1,-1),5,5);
        p.setClipPath(clip);
        if(vertexCount_>=20000&&(gesture_==Gesture::Pan||scrollEnd_.isActive())&&drawMovingLayer(p))return;
        drawCurves(p,rect(),true);
    }
    void drawCurves(QPainter& p,QRectF viewport,bool showHovered)const {
        const auto transform=navigation();
        const auto visible=transform.inverted().mapRect(viewport.adjusted(-4,-4,4,4));
        p.save();p.setWorldTransform(transform,true);
        p.setBrush(Qt::NoBrush);
        const qreal dpr=p.device()->devicePixelRatioF();
        const auto pen=[dpr](QColor color,double width){
            QPen result(color,width*dpr);result.setCosmetic(true);return result;
        };
        const auto inView=[&](const QPainterPath& path){
            return path.controlPointRect().adjusted(-1,-1,1,1).intersects(visible);
        };
        for(int i=0;i<raw_.size();++i){
            if(i>=fitted_.size()||!inView(fitted_[i]))continue;
            const bool selected=i==active_||fixed_.contains(i);
            p.setPen(pen(selected?QColor("#087c6c"):QColor("#9bc4b8"),selected?2.2:1.15));
            p.drawPath(fitted_[i]);
        }
        for(int pass=0;pass<2;++pass)for(int i=0;i<raw_.size();++i){
            const bool selected=i==active_||(showHovered&&i==hovered_)||fixed_.contains(i);
            if(selected!=bool(pass)||!inView(raw_[i]))continue;
            auto stroke=pen(selected?QColor("#214d88"):QColor("#647b9b"),selected?1.8:1.);
            stroke.setDashPattern({4,3});p.setPen(stroke);p.drawPath(raw_[i]);
        }
        p.restore();
        if(active_>=0&&active_<source_.size()){
            p.setPen(Qt::NoPen);p.setBrush(QColor("#27578a"));
            const auto& selected=source_[active_];
            const qsizetype stride=std::max<qsizetype>(1,selected.size()/60);
            for(qsizetype i=0;i<selected.size();i+=stride)p.drawEllipse(transform.map(pixel(selected[i])),2.4,2.4);
        }
    }
    void mousePressEvent(QMouseEvent* event)override {
        if(event->button()==Qt::RightButton&&!raw_.isEmpty()){
            last_=event->position();gesture_=Gesture::Pan;
            hovered_=-1;setCursor(Qt::ClosedHandCursor);event->accept();update();return;
        }
        if(event->button()==Qt::MiddleButton&&canOrbit()&&gesture_!=Gesture::Pan){
            press_=last_=event->position();
            gesture_=Gesture::ReadyToOrbit;
            showHover(press_,true);
            event->accept();return;
        }
        if(event->button()!=Qt::LeftButton){event->ignore();return;}
        if(gesture_==Gesture::Pan){event->accept();return;}
        press_=last_=event->position();
        gesture_=event->modifiers().testFlag(Qt::ControlModifier)?Gesture::None:Gesture::Pick;
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent* event)override {
        const auto position=event->position();
        if(gesture_==Gesture::Pan){
            if(event->buttons().testFlag(Qt::RightButton)){
                camera().pan+=position-last_;last_=position;update();return;
            }
            gesture_=Gesture::None;update();
        }
        const bool orbiting=gesture_==Gesture::ReadyToOrbit||gesture_==Gesture::Orbit;
        if(!event->buttons().testFlag(orbiting?Qt::MiddleButton:Qt::LeftButton))gesture_=Gesture::None;
        const auto fromPress=position-press_;
        if(gesture_==Gesture::Pick&&fromPress.manhattanLength()>=3)gesture_=Gesture::None;
        if(gesture_==Gesture::ReadyToOrbit&&fromPress.manhattanLength()>=3){
            gesture_=Gesture::Orbit;
            setCursor(Qt::ClosedHandCursor);
        }
        if(gesture_==Gesture::Orbit){
            const auto delta=position-last_;
            last_=position;
            const double radiansPerPixel=fs::presentation::orbitRadiansPerPixel(perspectiveFitScale_,scale_*camera().zoom);
            constexpr double pitchLimit=.48*Pi;
            yaw_=std::remainder(yaw_-delta.x()*radiansPerPixel,2*Pi);
            pitch_=std::clamp(pitch_+delta.y()*radiansPerPixel,-pitchLimit,pitchLimit);
            rebuild();
        }else{
            showHover(position,gesture_==Gesture::ReadyToOrbit||event->modifiers().testFlag(Qt::ControlModifier));
        }
    }
    void mouseReleaseEvent(QMouseEvent* event)override {
        if(event->button()==Qt::RightButton&&gesture_==Gesture::Pan){
            gesture_=Gesture::None;
            showHover(event->position(),event->modifiers().testFlag(Qt::ControlModifier));
            event->accept();update();return;
        }
        if(gesture_==Gesture::Pan){event->accept();return;}
        if(event->button()==Qt::MiddleButton&&(gesture_==Gesture::ReadyToOrbit||gesture_==Gesture::Orbit)){
            gesture_=Gesture::None;
            showHover(event->position(),false);
            event->accept();return;
        }
        if(event->button()!=Qt::LeftButton){event->ignore();return;}
        const auto gesture=std::exchange(gesture_,Gesture::None);
        if(gesture==Gesture::Pick&&(event->position()-press_).manhattanLength()<3){
            const int row=hit(event->position());
            if(row>=0&&onPick)onPick(row);
        }
        showHover(event->position(),event->modifiers().testFlag(Qt::ControlModifier));
        event->accept();
    }
    void wheelEvent(QWheelEvent* event)override {
        const double delta=fs::presentation::wheelDelta(*event);
        if(!raw_.isEmpty()&&delta!=0){
            gesture_=Gesture::None;hovered_=-1;unsetCursor();
            auto& nav=camera();
            const auto next=fs::presentation::viewportZoomScale(scale_*nav.zoom,fs::presentation::wheelZoomFactor(delta),extent_)/scale_;
            const QPointF center=rect().center();
            nav.pan=fs::presentation::zoomedViewportOffset(center+nav.pan,event->position(),next/nav.zoom)-center;
            nav.zoom=next;
            scrollEnd_.start();update();
        }
        event->accept();
    }
    void mouseDoubleClickEvent(QMouseEvent* event)override {
        if(event->button()==Qt::LeftButton&&event->modifiers()==Qt::NoModifier&&hit(event->position())<0){
            gesture_=Gesture::None;scrollEnd_.stop();camera()={};perspectiveFitScale_=0;
            rebuild();event->accept();return;
        }
        mousePressEvent(event);
    }
    void leaveEvent(QEvent*)override {hovered_=-1;update();}

private:
    static constexpr double Pi=3.14159265358979323846;
    enum class Gesture {None,Pick,ReadyToOrbit,Orbit,Pan};
    struct Navigation {QPointF pan;double zoom=1;};
    Navigation& camera(){return cameras_[int(view_)];}
    const Navigation& camera()const{return cameras_[int(view_)];}
    QTransform navigation()const{
        const auto& nav=camera();
        const QPointF origin=nav.pan+QPointF(rect().center())*(1-nav.zoom);
        return QTransform(nav.zoom,0,0,nav.zoom,origin.x(),origin.y());
    }
    bool drawMovingLayer(QPainter& p){
        const auto nav=navigation();
        const double ratio=nav.m11()/rasterTransform_.m11();
        const auto origin=QPointF(nav.dx(),nav.dy())-QPointF(rasterTransform_.dx(),rasterTransform_.dy())*ratio;
        auto mapped=QRectF(origin+rasterBounds_.topLeft()*ratio,rasterBounds_.size()*ratio);
        const double dpr=devicePixelRatioF();
        if(raster_.isNull()||raster_.devicePixelRatio()!=dpr||ratio<.8||ratio>1.25||!mapped.contains(QRectF(rect()))){
            constexpr int margin=150;
            rasterBounds_=QRectF(rect()).adjusted(-margin,-margin,margin,margin);
            const QSize size(qCeil(rasterBounds_.width()*dpr),qCeil(rasterBounds_.height()*dpr));
            if(size.width()>4096||size.height()>4096)return false;
            raster_=QImage(size,QImage::Format_ARGB32_Premultiplied);
            if(raster_.isNull())return false;
            raster_.setDevicePixelRatio(dpr);raster_.fill(Qt::transparent);
            QPainter layer(&raster_);
            layer.setRenderHint(QPainter::Antialiasing);
            layer.translate(-rasterBounds_.topLeft());
            drawCurves(layer,rasterBounds_,false);
            rasterTransform_=nav;mapped=rasterBounds_;++rasterBuilds_;
        }else ++rasterHits_;
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(mapped,raster_);
        return true;
    }
    bool canOrbit()const{return view_==HullProjection::Perspective&&!raw_.isEmpty();}
    void showHover(QPointF position,bool control){
        const int row=control?-1:hit(position);
        const auto shape=control&&canOrbit()?Qt::OpenHandCursor:row>=0?Qt::PointingHandCursor:Qt::ArrowCursor;
        if(cursor().shape()!=shape)setCursor(shape);
        if(row!=hovered_){hovered_=row;update();}
    }
    QPointF projected(fs::Vec3 p)const {
        switch(view_){
        case HullProjection::Plan:return {p.x,-p.y};
        case HullProjection::Body:return {p.y,-p.z};
        case HullProjection::Profile:return {p.x,-p.z};
        case HullProjection::Perspective:break;
        }
        const auto dot=[&](fs::Vec3 axis){
            return (p.x-origin_.x)*axis.x+(p.y-origin_.y)*axis.y+(p.z-origin_.z)*axis.z;
        };
        const double w=1-dot(depth_)/cameraDistance_;
        return {dot(right_)/w,-dot(up_)/w};
    }
    QPointF pixel(fs::Vec3 p)const{return QPointF(rect().center())+(projected(p)-center_)*scale_;}
    void rebuild() {
        raster_={};++projectionBuilds_;vertexCount_=0;
        raw_.clear();fitted_.clear();
        if(source_.isEmpty()){update();return;}
        const bool perspective=view_==HullProjection::Perspective;
        if(perspective){
            const auto cy=std::cos(yaw_),sy=std::sin(yaw_),cp=std::cos(pitch_),sp=std::sin(pitch_);
            right_={cy,sy,0};up_={-sy*sp,cy*sp,cp};depth_={sy*cp,-cy*cp,sp};
        }
        if(perspective&&perspectiveFitScale_==0){
            auto low=source_.front().front(),high=low;
            const auto measure=[&](const auto& curve){
                for(const auto& p:curve){
                    low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
                    high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
                }
            };
            for(const auto& curve:source_)measure(curve);
            for(const auto& fit:fits_)measure(fit.fitted);
            origin_={(low.x+high.x)*.5,(low.y+high.y)*.5,(low.z+high.z)*.5};
            cameraDistance_=3*std::max({high.x-low.x,high.y-low.y,high.z-low.z,1e-9});
        }
        const auto start=projected(source_[0][0]);
        auto left=start.x(),right=left,top=start.y(),bottom=top;
        const auto expand=[&](const auto& points){
            for(auto point:points){
                const auto p=projected(point);
                left=std::min(left,p.x());right=std::max(right,p.x());
                top=std::min(top,p.y());bottom=std::max(bottom,p.y());
            }
        };
        for(const auto& c:source_)expand(c);
        for(const auto& c:fits_)expand(c.fitted);
        center_={(left+right)/2,(top+bottom)/2};
        const double span=std::max({right-left,bottom-top,1e-9});
        extent_=perspective?cameraDistance_/3:span;
        scale_=std::min(std::max(1,width()-64)/std::max(span*.01,right-left),
                        std::max(1,height()-56)/std::max(span*.01,bottom-top));
        if(perspective){
            if(perspectiveFitScale_==0)perspectiveFitScale_=scale_;
            scale_=std::min(scale_,perspectiveFitScale_);
        }
        const auto path=[&](const auto& points){
            QPainterPath result;
            if(points.isEmpty())return result;
            vertexCount_+=points.size();
            result.reserve(points.size());
            result.moveTo(pixel(points[0]));
            for(qsizetype i=1;i<points.size();++i)result.lineTo(pixel(points[i]));
            return result;
        };
        for(const auto& c:source_)raw_.append(path(c));
        for(const auto& c:fits_)fitted_.append(path(c.fitted));
        update();
    }
    int hit(QPointF point)const {
        const double radius=7/camera().zoom;
        point=navigation().inverted().map(point);
        int row=-1;double best=radius*radius;
        for(int i=0;i<raw_.size();++i){
            const auto& path=raw_[i];
            if(!path.controlPointRect().adjusted(-radius,-radius,radius,radius).contains(point))continue;
            for(int n=1;n<path.elementCount();++n){
                const auto a=QPointF(path.elementAt(n-1)), d=QPointF(path.elementAt(n))-a;
                const double length=QPointF::dotProduct(d,d);
                if(length==0)continue;
                const auto delta=point-a-d*std::clamp(QPointF::dotProduct(point-a,d)/length,0.,1.);
                const auto squared=QPointF::dotProduct(delta,delta);
                if(squared<best){row=i;best=squared;}
            }
        }
        return row;
    }
    Source source_;
    Fits fits_;
    QVector<QPainterPath> raw_,fitted_;
    std::array<Navigation,4> cameras_{};
    QTimer scrollEnd_;
    QImage raster_;
    QTransform rasterTransform_;
    QRectF rasterBounds_;
    int projectionBuilds_=0,vertexCount_=0,rasterBuilds_=0,rasterHits_=0;
    QSet<int> fixed_;
    QPointF center_,press_,last_;
    fs::Vec3 origin_,right_,up_,depth_;
    double scale_=1,cameraDistance_=1,perspectiveFitScale_=0,extent_=1;
    double yaw_=-20*Pi/180,pitch_=25*Pi/180;
    int active_=-1,hovered_=-1;
    Gesture gesture_=Gesture::None;
    HullProjection view_=HullProjection::Perspective;
};

class CurveImportPanel final : public QWidget {
public:
    using Options=fs::exchange::Options;
    using Preview=fs::exchange::TextCurvePreview;
    explicit CurveImportPanel(QString format):format_(std::move(format)) {
        setObjectName("CurveImportPanel");
        auto* outer=new QGridLayout(this);outer->setContentsMargins(0,0,0,0);
        outer->setHorizontalSpacing(16);outer->setVerticalSpacing(8);
        outer->setColumnStretch(0,3);outer->setColumnStretch(1,6);outer->setRowStretch(1,1);
        auto* curveTools=new QHBoxLayout;
        auto* viewTools=new QHBoxLayout;
        viewTools->setSpacing(4);
        auto addTitle=[](QHBoxLayout* bar,const char* caption){
            auto* title=new QLabel;
            bindUiText(title,"text",caption);
            auto font=title->font();font.setBold(true);title->setFont(font);
            bar->addWidget(title);bar->addStretch();
        };
        addTitle(curveTools,"曲线");
        addTitle(viewTools,"曲线预览");
        outer->addLayout(curveTools,0,0);
        outer->addLayout(viewTools,0,1);
        canvas_=new CurveImportCanvas;
        auto* views=new QButtonGroup(this);
        const struct View {HullProjection id;const char* caption;const char* icon;} projections[]={
            {HullProjection::Perspective,"透视图","ViewPerspective"},
            {HullProjection::Plan,"俯视图","ViewPlan"},
            {HullProjection::Profile,"纵剖面","ViewProfile"},
            {HullProjection::Body,"横剖面","ViewBody"}
        };
        for(const auto& view:projections){
            auto* button=studio_motion::toolButton(this);
            button->setIcon(studioIcon(view.icon));
            button->setCheckable(true);
            button->setFixedSize(30,30);
            button->setProperty("curvePreviewProjection",view.icon);
            bindUiText(button,"toolTip",view.id==HullProjection::Perspective?
                "透视图 · 鼠标中键拖动旋转":view.caption);
            bindUiText(button,"accessibleName",view.caption);
            views->addButton(button,int(view.id));
            button->setChecked(view.id==HullProjection::Perspective);
            viewTools->addWidget(button);
        }
        connect(views,&QButtonGroup::idClicked,canvas_,[this](int view){canvas_->setView(HullProjection(view));});
        outer->addWidget(canvas_,1,1);
        auto* legend=new QLabel;
        const auto refreshLegend=[legend]{
            legend->setText(QStringLiteral("<span style='color:#214d88'>┄ %1</span>　<span style='color:#087c6c'>━ %2</span>")
                .arg(QString(uiText("原始曲线")).toHtmlEscaped(),QString(uiText("拟合结果")).toHtmlEscaped()));
        };
        refreshLegend();bindUiRefresh(legend,refreshLegend);
        outer->addWidget(legend,2,1);

        table_=new QTableWidget(0,3);
        table_->setObjectName("CurveFitTable");
        table_->setHorizontalHeaderLabels({uiText("固定"),uiText("名称"),uiText("最大偏差（mm）")});
        table_->horizontalHeaderItem(0)->setToolTip(uiText("船面必须经过 TXT 中的每一段直线"));
        table_->verticalHeader()->hide();
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->setMinimumSize(255,180);
        table_->setShowGrid(false);
        setStudioStyle(table_,"QTableWidget#CurveFitTable{background:#f9fbfa;"
                              "border:1px solid #c8dcd5;border-radius:6px;}");
        table_->horizontalHeaderItem(2)->setToolTip(uiText("TXT 采样点到拟合结果的最远距离"));
        table_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
        table_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
        table_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
        outer->addWidget(table_,1,0);
        connect(table_,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){
            if(item->column()!=0)return;
            if(item->checkState()==Qt::Checked)fixed_.insert(item->row());else fixed_.remove(item->row());
            schedule(true);
        });
        connect(table_,&QTableWidget::currentCellChanged,this,[this]{updateHighlight();});
        canvas_->onPick=[this](int row){table_->setCurrentCell(row,1);};
        if(format_=="surface"){
            guideButton_=new QPushButton;
            bindUiText(guideButton_,"text","另载参考曲线…");
            bindUiText(guideButton_,"toolTip","从另一个 TXT 加入曲线。勾选固定后，船面必须经过它。");
            guideButton_->setAutoDefault(false);
            curveTools->addWidget(guideButton_);
            connect(guideButton_,&QPushButton::clicked,this,[this]{
                const auto path=studioOpenFile(this,uiText("另载参考曲线…"),path_,QStringLiteral("TXT (*.txt)"));
                if(!path.isEmpty())setGuide(path);
            });
            auto* remove=new QPushButton;
            bindUiText(remove,"text","移除");
            remove->setAutoDefault(false);remove->setObjectName("RemoveCurveGuide");
            curveTools->addWidget(remove);
            connect(remove,&QPushButton::clicked,this,[this]{setGuide({});});
            removeGuide_=remove;
        }
        status_=new StudioMessage(StudioMessageRole::Feedback);
        status_->setObjectName("CurveFitStatus");
        status_->setProperty("studio_message_fixed_slot",true);
        auto* statusArea=new QScrollArea;
        statusArea->setFrameShape(QFrame::NoFrame);
        statusArea->viewport()->setAutoFillBackground(false);
        statusArea->setWidgetResizable(true);
        statusArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        // Reserve two lines plus the StudioMessage border and vertical padding.
        statusArea->setFixedHeight(qMax(40,status_->fontMetrics().lineSpacing()*2+22));
        auto* statusContents=new QWidget;
        statusLayout_=new QVBoxLayout(statusContents);
        statusLayout_->setContentsMargins(0,0,0,0);
        statusLayout_->addWidget(status_);
        statusLayout_->addStretch();
        statusArea->setWidget(statusContents);
        applyStudioScrollbars(statusArea);
        outer->addWidget(statusArea,3,0,1,2);
        timer_.setSingleShot(true);
        connect(&timer_,&QTimer::timeout,this,[this]{calculate();});
        busyTimer_.setSingleShot(true);
        busyTimer_.setInterval(300);
        connect(&busyTimer_,&QTimer::timeout,this,[this]{
            status_->setMessage(uiText("正在计算曲线预览…"),StudioMessageRole::Feedback,true);
        });
        bindUiRefresh(this,[this]{
            const QSignalBlocker block(table_);
            table_->setHorizontalHeaderLabels({uiText("固定"),uiText("名称"),uiText("最大偏差（mm）")});
            table_->horizontalHeaderItem(0)->setToolTip(uiText("船面必须经过 TXT 中的每一段直线"));
            table_->horizontalHeaderItem(2)->setToolTip(uiText("TXT 采样点到拟合结果的最远距离"));
            for(int row=0;row<table_->rowCount();++row)
                table_->item(row,1)->setText(curveCaption(row));
            if(!previewError_.isEmpty())
                status_->setMessage(uiDiagnosticText(previewError_),StudioMessageRole::Warning);
            else if(status_->property("studio_message_busy").toBool())
                status_->setMessage(uiText("正在计算曲线预览…"),StudioMessageRole::Feedback,true);
            canvas_->update();
        });
        schedule();
    }
    ~CurveImportPanel()override {if(cancel_)cancel_->store(true);}
    void addImportStatus(StudioMessage* message) {
        message->setProperty("studio_message_fixed_slot",true);
        statusLayout_->insertWidget(0,message);
    }
    void setInput(QString path,const Options& options) {
        if(path!=path_){
            path_=std::move(path);guide_.clear();fixed_.clear();loadedPath_.clear();loadedGuide_.clear();
            source_={};guides_={};rebuildRows();
        }else if(options_.textCurveUnits!=options.textCurveUnits){
            loadedPath_.clear();source_={};
        }else if(options_.columns==options.columns&&options_.rows==options.rows&&options_.symmetric==options.symmetric)return;
        options_=options;schedule();
    }
    void reload(){loadedPath_.clear();loadedGuide_.clear();fixed_.clear();rebuildRows();schedule();}
    void setGuide(const QString& path) {
        if(format_!="surface"||path==guide_)return;
        guide_=path;loadedGuide_.clear();guides_={};
        for(auto it=fixed_.begin();it!=fixed_.end();)
            if(*it>=source_.curves.size())it=fixed_.erase(it);else ++it;
        rebuildRows();schedule();
    }
    bool requiresPreview()const{return !fixed_.isEmpty()||!guide_.isEmpty()||(preview_&&!previewCurrent_);}
    bool ready()const{return previewCurrent_;}
    const fs::exchange::Document& document()const{return preview_->document;}
    std::function<void()> changed;

private:
    using Source=fs::exchange::TextCurveSource;
    struct Work {Source source,guides;std::optional<Preview> preview;QString error;};
    void rebuildRows() {
        const QSignalBlocker block(table_);
        table_->verticalHeader()->setDefaultSectionSize(std::max(26,table_->fontMetrics().height()+8));
        const int active=table_->currentRow();
        table_->clearContents();table_->setRowCount(source_.curves.size()+guides_.curves.size());
        for(int row=0;row<table_->rowCount();++row){
            auto* check=new QTableWidgetItem;
            check->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsUserCheckable);
            check->setCheckState(fixed_.contains(row)?Qt::Checked:Qt::Unchecked);table_->setItem(row,0,check);
            auto* caption=new QTableWidgetItem(curveCaption(row));
            table_->setItem(row,1,caption);
            auto* error=new QTableWidgetItem(QStringLiteral("—"));error->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
            table_->setItem(row,2,error);
        }
        if(active>=0&&active<table_->rowCount())table_->setCurrentCell(active,1);
    }
    QString curveCaption(int row)const {
        return row>=source_.curves.size()?QString(uiText("约束曲线 %1")).arg(row-source_.curves.size()+1):
            QString(uiText(format_=="chines"?"折角线 %1":"曲线 %1")).arg(row+1);
    }
    void updateHighlight(){canvas_->highlight(table_->currentRow(),fixed_);}
    void updateCanvas() {
        auto raw=source_.curves;
        const double factor=guides_.units==source_.units?1.:guides_.units=="ft"?.3048:1./.3048;
        for(auto curve:guides_.curves){
            for(auto& p:curve)p={p.x*factor,p.y*factor,p.z*factor};
            raw.append(std::move(curve));
        }
        canvas_->setCurves(std::move(raw),preview_?preview_->comparisons:CurveImportCanvas::Fits{});
        updateHighlight();
    }
    void updateDeviations() {
        const QSignalBlocker block(table_);
        for(int i=0;i<table_->rowCount();++i){
            auto* item=table_->item(i,2);
            item->setText(preview_?QLocale().toString(preview_->comparisons[i].maximumMm,'f',3):QStringLiteral("—"));
            item->setData(spreadsheet::ValueRole,preview_?QVariant(preview_->comparisons[i].maximumMm):QVariant{});
        }
    }
    void schedule(bool preservePreview = false) {
        if(cancel_)cancel_->store(true);
        timer_.stop();previewCurrent_=false;previewError_.clear();
        if(guideButton_)guideButton_->setEnabled(!path_.isEmpty());
        if(removeGuide_)removeGuide_->setVisible(!guide_.isEmpty());
        const bool keepPreview=preservePreview&&preview_;
        if(keepPreview)updateHighlight();
        else{
            preview_.reset();
            updateDeviations();
            updateCanvas();
        }
        if(path_.isEmpty()){
            busyTimer_.stop();status_->clear();
        }else{
            if(!status_->property("studio_message_busy").toBool()){
                status_->clear();
                if(!busyTimer_.isActive())busyTimer_.start();
            }
            timer_.start(keepPreview?0:100);
        }
        if(changed)changed();
    }
    void calculate() {
        const auto path=path_,guide=guide_,format=format_;
        const auto options=options_;
        const auto fixed=fixed_;
        const auto cached=loadedPath_==path?source_:Source{};
        const auto cachedGuides=loadedGuide_==guide?guides_:Source{};
        const auto cancel=std::make_shared<std::atomic_bool>(false);cancel_=cancel;
        auto* watcher=new QFutureWatcher<Work>(this);
        const auto publishSource=[this,guide,path](Work& result){
            const bool reload=loadedPath_!=path||loadedGuide_!=guide;
            if(!result.source.curves.isEmpty()){loadedPath_=path;source_=std::move(result.source);}
            if(guide.isEmpty()||!result.guides.curves.isEmpty()){loadedGuide_=guide;guides_=std::move(result.guides);}
            if(reload){rebuildRows();updateCanvas();}
        };
        connect(watcher,&QFutureWatcher<Work>::resultReadyAt,this,[watcher,cancel,publishSource](int index){
            if(index==0&&!cancel->load()){auto raw=watcher->resultAt(0);publishSource(raw);}
        });
        connect(watcher,&QFutureWatcher<Work>::finished,this,[this,watcher,cancel,publishSource]{
            auto result=watcher->resultAt(1);watcher->deleteLater();
            if(cancel->load())return;
            publishSource(result);
            preview_=std::move(result.preview);
            previewCurrent_=bool(preview_);
            updateDeviations();
            busyTimer_.stop();
            previewError_=std::move(result.error);
            if(previewError_.isEmpty())status_->clear();
            else status_->setMessage(uiDiagnosticText(previewError_),StudioMessageRole::Warning);
            updateCanvas();if(changed)changed();
        });
        QPromise<Work> promise;
        watcher->setFuture(promise.future());
        QThreadPool::globalInstance()->start([path,guide,format,options,fixed,cached,cachedGuides,cancel,
                                             promise=std::move(promise)]()mutable{
            promise.start();
            Work result;
            try{
                result.source=cached.curves.isEmpty()?fs::exchange::readTextCurveSource(path,options.textCurveUnits):cached;
                if(!guide.isEmpty())result.guides=cachedGuides.curves.isEmpty()?fs::exchange::readTextCurveSource(guide):cachedGuides;
            }catch(const std::exception& e){result.error=QString::fromUtf8(e.what());}
            promise.addResult(result);
            if(result.error.isEmpty()&&!cancel->load()){
                try{result.preview=fs::exchange::previewTextCurves(path,format,options,result.source,result.guides,fixed,cancel.get());}
                catch(const std::exception& e){result.error=QString::fromUtf8(e.what());}
            }
            promise.addResult(std::move(result));promise.finish();
        });
    }
    QString format_,path_,guide_,loadedPath_,loadedGuide_;
    Options options_;
    Source source_,guides_;
    QString previewError_;
    QSet<int> fixed_;
    std::optional<Preview> preview_;
    bool previewCurrent_=false;
    std::shared_ptr<std::atomic_bool> cancel_;
    QTimer timer_,busyTimer_;
    CurveImportCanvas* canvas_=nullptr;
    QTableWidget* table_=nullptr;
    QPushButton *guideButton_=nullptr,*removeGuide_=nullptr;
    StudioMessage* status_=nullptr;
    QVBoxLayout* statusLayout_=nullptr;
};
