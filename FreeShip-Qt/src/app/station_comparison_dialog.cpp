// SPDX-License-Identifier: GPL-2.0-or-later
#include "station_comparison_dialog.h"
#include "length_presentation.h"
#include "modeling_length_unit.h"
#include "spreadsheet_transfer.h"
#include "core/station_pairing.h"
#include "core/station_templates.h"
#include "document/geometry_input.h"
#include "render/label_layout.h"
#include "studio_ui.h"
#include "studio_flow_layout.h"
#include "studio_block_button.h"
#include "studio_table.h"
#include "studio_reserved_space.h"
#include "ui_language.h"
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include "comparison_parameters.h"
#include <QPushButton>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPromise>
#include <QRadioButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QThreadPool>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
std::shared_ptr<const fs::document::Fbm> readModel(const QString& path){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly)||file.size()>256LL*1024*1024)throw std::runtime_error("无法读取当前船模几何。");
    return std::make_shared<fs::document::Fbm>(fs::document::Fbm::read(file.readAll()));
}
struct Prepared {
    std::shared_ptr<const fs::document::Fbm> fbm;
    std::shared_ptr<fs::native_geometry::DocumentInput> document;
    QVector<fs::StationReference> groups;
    QString error;
};
struct Comparison {
    QVector<QPolygonF> reference,model;
    std::shared_ptr<const fs::StationPairing> pairing;
    QString error;
};
fs::native_geometry::DocumentInput snapshotGeometry(const QByteArray& bytes,const fs::ModelSnapshot& model){
    auto input=fs::native_geometry::DocumentInput::read(QJsonDocument::fromJson(bytes).object());
    if(input.documentId!=model.documentId || input.revision!=model.revision || input.imperial!=(model.units=="imperial"))
        throw std::runtime_error("船模已更改，请重新打开横剖线对照。");
    return input;
}
Prepared readReference(const ComparisonSource& source,bool full){
    Prepared result;QFile file(source.path);
    if(!file.open(QIODevice::ReadOnly)||file.size()>256LL*1024*1024)throw std::runtime_error("无法读取参考船模。");
    fs::native_geometry::DocumentInput ref;
    if(source.snapshot){
        ref=snapshotGeometry(file.readAll(),*source.snapshot);
        if(full)result.fbm=readModel(source.stateFile);
    }else{
        result.fbm=std::make_shared<fs::document::Fbm>(fs::document::Fbm::read(file.readAll()));
        if(!full){
            ref.geometry=fs::document::documentGeometry(*result.fbm);
            const auto settings=fs::document::documentGeometrySettings(*result.fbm);
            ref.imperial=settings.imperial;
            ref.simplify=settings.simplifyIntersections;
            const auto planes=fs::document::documentStationPlanes(*result.fbm);
            for(size_t i=0;i<planes.size();++i)ref.sections.push_back({1,int(i),planes[i]});
        }
    }
    if(!full)result.document=std::make_shared<fs::native_geometry::DocumentInput>(std::move(ref));
    return result;
}
template<class Result,class Work,class Done>
void runGeometry(QObject* owner,Work work,Done done) {
    auto promise=std::make_shared<QPromise<Result>>();
    auto* watcher=new QFutureWatcher<Result>(owner);
    QObject::connect(watcher,&QFutureWatcher<Result>::finished,owner,[watcher,done=std::move(done)]() mutable {
        auto result=watcher->result();watcher->deleteLater();done(std::move(result));
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise,work=std::move(work)]{
        promise->start();Result result;
        try {result=work();}
        catch(const std::exception& e){result.error=QString::fromUtf8(e.what());}
        promise->addResult(std::move(result));promise->finish();
    });
}
const QColor modelColor(29,75,105), referenceColor(0,131,110), gapColor(179,73,20);

void setStationHeaders(QTableWidget& table,const QString& unit){
    table.setHorizontalHeaderLabels({uiText("序号"),QStringLiteral("X (%1)").arg(unit)});
}
void appendStation(QTableWidget& table,int id,double xMm,const QString& unit){
    const int row=table.rowCount();
    table.insertRow(row);
    auto* number=new QTableWidgetItem(QString::number(id+1));
    number->setData(spreadsheet::ValueRole,id+1);
    number->setData(Qt::UserRole,id);
    number->setData(Qt::UserRole+1,xMm);
    table.setItem(row,0,number);
    const double position=xMm/lengthPresentation::millimetresPerUnit(unit);
    auto* coordinate=new QTableWidgetItem(QString::number(position,'f',3));
    coordinate->setData(spreadsheet::ValueRole,position);
    coordinate->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
    table.setItem(row,1,coordinate);
}
const QTableWidgetItem* selectedStation(const QTableWidget& table){
    return table.item(table.currentRow(),0);
}
int stationAtX(const QTableWidget& table,double x){
    int row=-1;
    double best=fs::stationMatchToleranceMm;
    for(int i=0;i<table.rowCount();++i){
        const double distance=std::abs(table.item(i,0)->data(Qt::UserRole+1).toDouble()-x);
        if(distance<=best){best=distance;row=i;}
    }
    return row;
}
}

class ComparisonCanvas final : public QWidget {
public:
    Comparison data;
    bool modelReference=false;
    ComparisonCanvas(){setMouseTracking(true);}
    void display(Comparison next){
        clearHover();
        labelBox_={};
        data=std::move(next);
        setProperty("referenceContourCount",data.reference.size());
        setProperty("hullContourCount",data.model.size());
        const auto* d=data.pairing?&data.pairing->maximum:nullptr;
        setProperty("ready",d!=nullptr);
        setProperty("maximumMm",d?QVariant(d->maximumMm):QVariant());
        setProperty("referenceYmm",d?QVariant(d->referenceMm.x()):QVariant());
        setProperty("referenceZmm",d?QVariant(d->referenceMm.y()):QVariant());
        setProperty("modelYmm",d?QVariant(d->modelMm.x()):QVariant());
        setProperty("modelZmm",d?QVariant(d->modelMm.y()):QVariant());
        setAccessibleDescription(d?maximumLabel():QString());
        if(!data.reference.isEmpty()){
            const auto seed=data.reference.first().first();
            bounds_=QRectF(seed,seed);
            for(const auto* paths:{&data.model,&data.reference})for(const auto& path:*paths)for(const auto& pt:path){
                bounds_.setLeft(std::min(bounds_.left(),pt.x()));bounds_.setRight(std::max(bounds_.right(),pt.x()));
                bounds_.setTop(std::min(bounds_.top(),pt.y()));bounds_.setBottom(std::max(bounds_.bottom(),pt.y()));
            }
        }
        update();
    }
protected:
    void mouseMoveEvent(QMouseEvent* event) override {
        if(!data.pairing||!plotArea().contains(event->position())){clearHover();return;}
        const auto plot=plotTransform();
        const auto point=plot.inverted().map(event->position());
        const auto& reference=data.pairing->reference;
        const auto& model=data.pairing->model;
        const auto r=reference.nearest(point);
        const auto& d=data.pairing->maximum;
        const auto gap=d.modelMm-d.referenceMm;
        const double squared=QPointF::dotProduct(gap,gap);
        const double t=squared?std::clamp(QPointF::dotProduct(point-d.referenceMm,gap)/squared,0.,1.):0.;
        const auto delta=point-(d.referenceMm+gap*t);
        const double gapPixels=std::hypot(delta.x(),delta.y())*plot.m11();
        constexpr double hitPixels=7;
        if(gapPixels<=3){
            hover_.reset();
            showHover(event,maximumLabel());
        }else{
            const auto m=model.nearest(point);
            const bool onReference=r.distance<=m.distance;
            const auto& hit=onReference?r:m;
            if(hit.distance*plot.m11()>hitPixels){clearHover();return;}
            const auto pair=data.pairing->pairAt(hit,onReference);
            hover_=QLineF(pair.referenceMm,pair.modelMm);
            showHover(event,QString(uiText("此处偏差 %1 mm")).arg(pair.maximumMm,0,'f',2));
        }
    }
    void leaveEvent(QEvent* event) override {clearHover();QWidget::leaveEvent(event);}
    void resizeEvent(QResizeEvent* event) override {clearHover();QWidget::resizeEvent(event);}
    void paintEvent(QPaintEvent*) override{
        QPainter p(this);p.fillRect(rect(),Qt::white);p.setRenderHint(QPainter::Antialiasing);
        const auto labels=legendLabels();
        setProperty("legendLabels",labels);
        int legendX=12,legendY=9+fontMetrics().height()/2;
        const auto legend=[&](QColor color,Qt::PenStyle style,const QString& text){
            const auto visible=fontMetrics().elidedText(text,Qt::ElideRight,width()-legendX-43);
            p.setPen(QPen(color,2,style));p.drawLine(legendX,legendY,legendX+25,legendY);
            p.setPen(QColor(39,54,63));
            p.drawText(legendX+31,legendY+(fontMetrics().ascent()-fontMetrics().descent())/2,visible);
            legendX+=44+fontMetrics().horizontalAdvance(text);
        };
        legend(modelColor,Qt::SolidLine,labels[0]);
        if(legendWraps(labels)){legendX=12;legendY+=fontMetrics().height()+6;}
        legend(referenceColor,Qt::DashLine,labels[1]);
        if(data.reference.isEmpty())return;
        const QRectF area=plotArea();
        if(area.isEmpty())return;
        const auto plot=plotTransform();
        if(property("contourToCanvas").value<QTransform>()!=plot)setProperty("contourToCanvas",QVariant::fromValue(plot));
        p.setClipRect(QRectF(rect()).adjusted(0,18+legendHeight(),0,0));
        p.save();p.setWorldTransform(plot);
        auto draw=[&](const QVector<QPolygonF>& lines,QColor color,Qt::PenStyle style){
            QPen pen(color,2,style);pen.setCosmetic(true);p.setPen(pen);
            for(const auto& path:lines)p.drawPolyline(path);
        };
        draw(data.model,modelColor,Qt::SolidLine);
        // Continue the dash phase through separate reference paths. Imported
        // polylines can consist of many two-point records at the same station.
        QPen referencePen(referenceColor,2,Qt::CustomDashLine,Qt::FlatCap);
        referencePen.setCosmetic(true);
        referencePen.setDashPattern({4.,2.});
        double dashPhase=0;
        for(const auto& path:data.reference){
            referencePen.setDashOffset(dashPhase);p.setPen(referencePen);
            p.drawPolyline(path);
            for(qsizetype i=1;i<path.size();++i){
                const auto segment=path[i]-path[i-1];
                dashPhase=std::fmod(dashPhase+std::hypot(segment.x(),segment.y())*plot.m11()/2.,6.);
            }
        }
        p.restore();
        if(!data.pairing)return;
        const auto& d=data.pairing->maximum;
        if(hover_){
            p.setPen(QPen(QColor(179,73,20,190),1.3,Qt::DashLine));p.setBrush(Qt::NoBrush);
            const auto line=plot.map(*hover_);
            p.drawLine(line);p.drawEllipse(line.p1(),2,2);p.drawEllipse(line.p2(),2,2);
        }
        const auto r=plot.map(d.referenceMm),m=plot.map(d.modelMm);
        p.setPen(QPen(Qt::white,6));p.drawLine(r,m);p.setPen(QPen(gapColor,2.8));p.drawLine(r,m);
        p.setBrush(Qt::NoBrush);p.drawEllipse(r,6,6);p.setBrush(gapColor);p.drawEllipse(m,2,2);
        const auto anchor=(r+m)/2;
        const auto text=maximumLabel();
        const auto box=labelBox(plot,r,m,text);
        const QPointF end(std::clamp(anchor.x(),box.left(),box.right()),std::clamp(anchor.y(),box.top(),box.bottom()));
        p.setPen(QPen(Qt::white,4));p.drawLine(anchor,end);
        p.setPen(QPen(gapColor,1.2));p.drawLine(anchor,end);
        p.fillRect(box,Qt::white);p.drawText(box,Qt::AlignCenter,text);
    }
private:
    QStringList legendLabels() const{
        if(modelReference)return {uiText("横剖线（当前船模）"),uiText("横剖线（参考船模）")};
        return {uiText("横剖线","station_comparison_legend"),uiText("参考曲线")};
    }
    bool legendWraps(const QStringList& labels) const{
        const auto metrics=fontMetrics();
        return 99+metrics.horizontalAdvance(labels[0])+metrics.horizontalAdvance(labels[1])>width();
    }
    int legendHeight() const{
        const int height=fontMetrics().height();
        return height+(legendWraps(legendLabels())?height+6:0);
    }
    QRectF labelBox(const QTransform& plot,QPointF r,QPointF m,const QString& text){
        if(!labelBox_.isEmpty()&&labelCanvasSize_==size()&&labelFont_==font()&&labelText_==text)return labelBox_;
        const QFontMetricsF metrics(font());
        const QSizeF size(metrics.horizontalAdvance(text)+10,metrics.height()+6);
        const auto anchor=(r+m)/2;
        const auto labelArea=QRectF(rect()).adjusted(6,22+legendHeight(),-6,-6);
        fs::presentation::LabelLayout placement;
        placement.begin(labelArea,0,false);
        for(const auto* paths:{&data.model,&data.reference})for(const auto& path:*paths)
            for(qsizetype i=1;i<path.size();++i)placement.segment(QLineF(plot.map(path[i-1]),plot.map(path[i])));
        placement.reserve(QRectF(r,m).normalized().adjusted(-6,-6,6,6));
        const auto preferred=anchor+QPointF(-size.width()/2,19);
        const auto label=placement.place(QStringLiteral("maximumDeviation"),text,anchor,preferred,size,
                                         fs::presentation::LabelKind::Point);
        auto position=label.position;
        if(!label.visible||label.clip.size()!=size)
            position={std::clamp(preferred.x(),labelArea.left(),std::max(labelArea.left(),labelArea.right()-size.width())),
                      std::clamp(preferred.y(),labelArea.top(),std::max(labelArea.top(),labelArea.bottom()-size.height()))};
        labelCanvasSize_=this->size();labelFont_=font();labelText_=text;
        labelBox_=QRectF(position,size);
        return labelBox_;
    }
    QString maximumLabel() const {return QString(uiText("最大偏差 ≈ %1 mm")).arg(data.pairing->maximum.maximumMm,0,'f',2);}
    QRectF plotArea() const {return QRectF(rect()).adjusted(15,26+legendHeight(),-15,-35);}
    QTransform plotTransform() const {
        const auto area=plotArea();
        const double scale=std::min(area.width()/std::max(.01,bounds_.width()),area.height()/std::max(.01,bounds_.height()));
        QTransform plot;
        plot.translate(area.center().x(),area.center().y());plot.scale(scale,-scale);
        plot.translate(-bounds_.center().x(),-bounds_.center().y());
        return plot;
    }
    void showHover(QMouseEvent* event,const QString& text){
        tip_=text;
        QToolTip::showText(event->globalPosition().toPoint(),text,this);
        update();
    }
    void clearHover(){
        if(tip_.isEmpty())return;
        QToolTip::hideText();tip_.clear();hover_.reset();update();
    }
    QRectF bounds_;
    QRectF labelBox_;
    QSize labelCanvasSize_;
    QFont labelFont_;
    QString labelText_;
    QString tip_;
    std::optional<QLineF> hover_;
};

StationComparisonDialog::StationComparisonDialog(std::shared_ptr<const fs::ModelSnapshot> model,
        QString inputPath,int preferredStation,QWidget* parent,QVector<ComparisonSource> sources,bool compareModels,QString stateFile,QString currentName)
        :QDialog(parent),currentName_(std::move(currentName)),referenceSnapshot_(model),
         preferredStation_(preferredStation),models_(std::move(sources)){
    setObjectName("StationComparison");setWindowTitle(compareModels?uiText("比较船模"):uiText("横剖线对照"));setStudioWindowIcon(this,"Sections");
    if(!compareModels)setProperty("studio_caption_maximize",true);
    resize(compareModels?880:940,compareModels?650:540);
    auto* layout=new QVBoxLayout(this);
    auto* sourceBar=new QHBoxLayout;layout->addLayout(sourceBar);
    browse_=new QPushButton;
    browse_->setObjectName("ComparisonBrowse");
    const auto refreshBrowse=[button=browse_]{
        setStudioFormatButton(button,"FBM",uiText("从文件选择船模…"));
    };
    refreshBrowse();bindUiRefresh(browse_,refreshBrowse);
    browse_->setEnabled(false);
    if(compareModels){
        auto* chipPanel=new QWidget;
        chipPanel->setObjectName("ComparisonSourceChips");
        QSizePolicy policy(QSizePolicy::Expanding,QSizePolicy::Fixed);policy.setHeightForWidth(true);
        chipPanel->setSizePolicy(policy);
        chips_=new StudioFlowLayout;chipPanel->setLayout(chips_);
        sourceBar->addWidget(chipPanel,1);
        sourceBar->addWidget(browse_,0,Qt::AlignTop);
        connect(browse_,&QPushButton::clicked,this,[this]{
            const auto files=studioOpenFiles(this,uiText("打开船模"),{},QString(uiText("船模文件"))+" (*.fbm)");
            bool added=false;
            for(const auto& file:files){
                const auto existing=std::find_if(models_.cbegin(),models_.cend(),[&](const auto& source){
                    return !source.snapshot && QFileInfo(source.path)==QFileInfo(file);
                });
                if(existing!=models_.cend())continue;
                models_.append({QFileInfo(file).fileName(),file,{},{}});
                added=true;
            }
            if(added){rebuildSourceChips();loadModelSources();}
        });
        rebuildSourceChips();
        parameters_=new ComparisonParameters(currentName_,model->draft*(model->units=="imperial"?.3048:1.));
        parameters_->setObjectName("ModelComparisonParameters");
        layout->addWidget(parameters_,1);
    }else{
        auto* curveSource=new QRadioButton(uiText("参考曲线"));
        curveSource->setObjectName("ComparisonCurveSource");
        curveSource->setChecked(true);
        auto* modelSource=new QRadioButton(uiText("参考船模"));
        modelSource->setObjectName("ComparisonHullSource");
        sourceBar->addWidget(curveSource);
        sourceBar->addWidget(modelSource);
        sources_=new QComboBox;sources_->setObjectName("ComparisonSource");
        sources_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        sources_->setMinimumContentsLength(16);
        for(const auto& source:models_)sources_->addItem(source.label);
        retainStudioSpace(*sources_);
        retainStudioSpace(*browse_);
        sources_->hide();
        sourceBar->addWidget(sources_);
        browse_->hide();
        sourceBar->addWidget(browse_);
        sourceBar->addStretch(1);
        auto* content=new QHBoxLayout;
        layout->addLayout(content,1);
        const auto addTable=[&](const char* name,QLabel* title,bool reserveReferenceWidth=false){
            auto* column=new QVBoxLayout;
            auto* table=new QTableWidget(0,2);
            table->setObjectName(name);
            table->setAccessibleName(title->text());
            table->setEditTriggers(QAbstractItemView::NoEditTriggers);
            table->setSelectionBehavior(QAbstractItemView::SelectRows);
            table->setSelectionMode(QAbstractItemView::SingleSelection);
            table->verticalHeader()->hide();
            setStationHeaders(*table,modelingLengthUnit(model->units).symbol);
            table->resizeColumnsToContents();
            const auto adjustWidth=[table,title,reserveReferenceWidth]{
                const auto* scrollbar=table->verticalScrollBar();
                if(reserveReferenceWidth){
                    const auto metrics=table->fontMetrics();
                    const int number=std::max(metrics.horizontalAdvance(uiText("序号")),metrics.horizontalAdvance("8888"));
                    const int coordinate=metrics.horizontalAdvance(QStringLiteral("−888888.888"));
                    const int caption=std::max(metrics.horizontalAdvance(uiText("参考曲线")),metrics.horizontalAdvance(uiText("参考船模")));
                    table->setFixedWidth(std::max(caption,number+coordinate+scrollbar->sizeHint().width()+32));
                    return;
                }
                const int scrollbarWidth=scrollbar->maximum()>0?scrollbar->sizeHint().width():0;
                const int columnsWidth=table->horizontalHeader()->length();
                table->setFixedWidth(std::max(title->sizeHint().width(),
                                             columnsWidth+scrollbarWidth+2*table->frameWidth()+4));
            };
            connect(table->horizontalHeader(),&QHeaderView::sectionResized,table,adjustWidth);
            connect(table->verticalScrollBar(),&QScrollBar::rangeChanged,table,adjustWidth);
            bindUiRefresh(table,adjustWidth);
            adjustWidth();
            configureStudioDataTable(table,true);
            column->addWidget(title);column->addWidget(table,1);
            content->addLayout(column);
            connect(table,&QTableWidget::currentCellChanged,this,[this](int row,int,int previousRow,int){
                if(row!=previousRow)compareSelected();
            });
            return table;
        };
        hullStations_=addTable("ComparisonStation",new QLabel(uiText("当前船模")));
        referenceTitle_=new QLabel(uiText("参考曲线"));
        referenceStations_=addTable("ComparisonReferenceStation",referenceTitle_,true);
        connect(curveSource,&QRadioButton::toggled,this,[this](bool useCurves){
            sources_->setVisible(!useCurves&&sources_->count()>0);
            browse_->setVisible(!useCurves);
            changeSource(useCurves?0:(sources_->currentIndex()<0?-1:sources_->currentIndex()+1));
        });
        connect(sources_,&QComboBox::currentIndexChanged,this,[this,modelSource](int row){
            if(modelSource->isChecked())changeSource(row<0?-1:row+1);
        });
        connect(browse_,&QPushButton::clicked,this,[this]{
            const auto file=studioOpenFile(this,uiText("打开船模"),{},QString(uiText("船模文件"))+" (*.fbm)");
            if(file.isEmpty())return;
            const QSignalBlocker block(sources_);
            const auto existing=std::find_if(models_.cbegin(),models_.cend(),[&](const auto& source){
                return !source.snapshot&&QFileInfo(source.path)==QFileInfo(file);
            });
            if(existing==models_.cend()){
                models_.append({QFileInfo(file).fileName(),file,{},{}});
                sources_->addItem(models_.back().label);
                sources_->setCurrentIndex(models_.size()-1);
            }else sources_->setCurrentIndex(int(existing-models_.cbegin()));
            sources_->show();
            changeSource(sources_->currentIndex()+1);
        });
        canvas_=new ComparisonCanvas;
        canvas_->setObjectName("ComparisonCanvas");
        canvas_->setMinimumSize(300,190);
        content->addWidget(canvas_,4);
    }
    status_=new QLabel;status_->setObjectName("ComparisonStatus");status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if(compareModels)layout->addWidget(status_);
    else layout->addWidget(new StudioMessageSlot(status_,2));
    readCurrentHull(std::move(model),std::move(inputPath),std::move(stateFile));
}
void StationComparisonDialog::updateCurrentHull(std::shared_ptr<const fs::ModelSnapshot> model,
                                               const QString& path,const QString& stateFile){
    if(model->documentId!=referenceSnapshot_->documentId){close();return;}
    if(requestedModel_&&requestedModel_->revision==model->revision)return;
    readCurrentHull(std::move(model),path,stateFile);
}
void StationComparisonDialog::setStations(const fs::ModelSnapshot& model){
    stationItems_.clear();
    for(const auto& s:model.sections)if(s.kind==1)stationItems_.append({s.index,s.distance});
}
void StationComparisonDialog::refreshLengthUnit(){
    if(!document_||parameters_)return;
    refreshStations();
    refreshReferenceStations();
}
void StationComparisonDialog::readCurrentHull(std::shared_ptr<const fs::ModelSnapshot> model,QString path,QString stateFile){
    if(preparing_)preparing_->store(true);
    if(comparing_)comparing_->store(true);
    requestedModel_=model;
    document_.reset();
    if(hullStations_)hullStations_->setEnabled(false);
    if(browse_)browse_->setEnabled(false);
    showStatus(parameters_?uiText("正在读取船模…"):uiText("正在读取横剖线…"));
    preparing_=std::make_shared<std::atomic_bool>(false);
    runGeometry<Prepared>(this,[model,path=std::move(path),full=bool(parameters_),stateFile,
                               reference=referenceSnapshot_,token=preparing_]{
        Prepared result;
        if(full)result.fbm=readModel(stateFile);
        else result.groups=fs::stationReferences(reference->markers,reference->units=="imperial"?304.8:1000.,token.get());
        if(token->load())return result;
        QFile file(path);
        if(!file.open(QIODevice::ReadOnly)||file.size()>256LL*1024*1024)throw std::runtime_error("无法读取当前船模几何。");
        auto input=snapshotGeometry(file.readAll(),*model);
        result.document=std::make_shared<fs::native_geometry::DocumentInput>(std::move(input));return result;
    },[this,model,token=preparing_](Prepared result){
        if(token->load())return;
        if(!result.error.isEmpty()){showStatus(uiText(result.error),true);if(parameters_)parameters_->setModels({{currentName_,{},result.error}});return;}
        browse_->setEnabled(true);
        currentFbm_=std::move(result.fbm);
        if(parameters_){
            if(loadedSources_.isEmpty())loadModelSources();
            else {showStatus({});updateParameterModels();}
            return;
        }
        document_=std::move(result.document);
        setStations(*model);
        references_=std::move(result.groups);
        refreshStations();
        refreshReferenceStations();
        compareSelected();
    });
}
StationComparisonDialog::~StationComparisonDialog(){
    preparing_->store(true);if(comparing_)comparing_->store(true);
    if(loadingSource_)loadingSource_->store(true);
}
void StationComparisonDialog::rebuildSourceChips(){
    while(auto* item=chips_->takeAt(0)){
        item->widget()->hide();item->widget()->deleteLater();delete item;
    }
    for(int i=0;i<models_.size();++i){
        const auto& source=models_[i];
        auto* chip=new StudioBlockButton;
        chip->setObjectName("ComparisonModelChip");
        chip->setStyleSheet(
            "QToolButton#ComparisonModelChip {background:#e5efea;border:1px solid #bfd4cb;"
            "border-radius:4px;color:#225e55;padding:5px 10px}"
            "QToolButton#ComparisonModelChip:hover {background:#d0e4da}");
        chip->setText(source.label);
        chip->setToolTip(source.snapshot?source.label:source.path);
        chip->onRemove=[this,i]{
            models_.removeAt(i);
            rebuildSourceChips();loadModelSources();
        };
        chips_->addWidget(chip);
    }
}
void StationComparisonDialog::loadModelSources(){
    if(loadingSource_)loadingSource_->store(true);
    loadedSources_.clear();
    QVector<ComparisonHull> hulls{{currentName_,currentFbm_,{}}};
    for(const auto& source:models_)hulls.append({source.label,{},{}});
    parameters_->setModels(hulls,!models_.isEmpty());
    if(models_.isEmpty()){showStatus({});return;}
    showStatus(uiText("正在读取船模…"));
    struct Loaded {QVector<LoadedSource> sources;QString error;};
    loadingSource_=std::make_shared<std::atomic_bool>(false);
    runGeometry<Loaded>(this,[sources=models_,token=loadingSource_]{
        Loaded result;
        for(const auto& source:sources){
            if(token->load())break;
            try{
                auto prepared=readReference(source,true);
                result.sources.append({std::move(prepared.fbm),{}});
            }catch(const std::exception& e){result.sources.append({{},QString::fromUtf8(e.what())});}
        }
        return result;
    },[this,hulls=std::move(hulls),token=loadingSource_](Loaded result) mutable {
        if(token->load())return;
        if(!result.error.isEmpty()){
            showStatus(uiText(result.error),true);
            hulls.first().error=result.error;
            hulls.first().model.reset();
        }else{
            loadedSources_=std::move(result.sources);
            for(int i=0;i<loadedSources_.size();++i){
                hulls[i+1].model=loadedSources_[i].model;
                hulls[i+1].error=loadedSources_[i].error;
            }
        }
        parameters_->setModels(std::move(hulls));
        if(result.error.isEmpty())showStatus({});
    });
}
void StationComparisonDialog::updateParameterModels(){
    QVector<ComparisonHull> hulls{{currentName_,currentFbm_,{}}};
    for(qsizetype i=0;i<loadedSources_.size();++i)
        hulls.append({models_[i].label,loadedSources_[i].model,loadedSources_[i].error});
    parameters_->setModels(std::move(hulls));
}
void StationComparisonDialog::refreshStations(){
    const auto native=lengthPresentation::nativeUnit(requestedModel_->units=="imperial");
    const auto unit=modelingLengthUnit(requestedModel_->units).symbol;
    const double factor=lengthPresentation::millimetresPerUnit(native);
    const auto* current=selectedStation(*hullStations_);
    const auto x=current?current->data(Qt::UserRole+1):QVariant{};
    const QSignalBlocker block(hullStations_);
    hullStations_->setRowCount(0);
    setStationHeaders(*hullStations_,unit);
    int preferred=-1;
    for(int i=0;i<stationItems_.size();++i){
        const auto& [id,position]=stationItems_[i];
        appendStation(*hullStations_,id,position*factor,unit);
        if(id==preferredStation_)preferred=i;
    }
    if(x.isValid()){
        const int restored=stationAtX(*hullStations_,x.toDouble());
        if(restored>=0)preferred=restored;
    }
    if(preferred<0&&hullStations_->rowCount())preferred=0;
    hullStations_->setCurrentCell(preferred,0);
    hullStations_->setEnabled(hullStations_->rowCount()>0);
    refreshStudioDataTable(hullStations_);
}
void StationComparisonDialog::refreshReferenceStations(){
    const auto* current=selectedStation(*referenceStations_);
    const auto* hull=selectedStation(*hullStations_);
    const QVariant x=current?current->data(Qt::UserRole+1):(hull?hull->data(Qt::UserRole+1):QVariant{});
    const QSignalBlocker block(referenceStations_);
    referenceStations_->setRowCount(0);
    const auto unit=modelingLengthUnit(requestedModel_->units).symbol;
    setStationHeaders(*referenceStations_,unit);
    if(canvas_->modelReference){
        if(referenceDocument_){
            const double factor=referenceDocument_->imperial?304.8:1000.;
            QVector<StationPosition> stations;
            for(const auto& section:referenceDocument_->sections)if(section.kind==1)
                stations.append({section.order,-double(section.plane.coefficients()[3])*factor});
            std::sort(stations.begin(),stations.end(),[](const auto& a,const auto& b){return a.index<b.index;});
            for(const auto& station:stations)appendStation(*referenceStations_,station.index,station.x,unit);
        }
    }else{
        for(int i=0;i<references_.size();++i)
            appendStation(*referenceStations_,i,references_[i].xMm,unit);
    }
    if(x.isValid())referenceStations_->setCurrentCell(stationAtX(*referenceStations_,x.toDouble()),0);
    referenceStations_->setEnabled(referenceStations_->rowCount()>0);
    refreshStudioDataTable(referenceStations_);
}
void StationComparisonDialog::changeSource(int row){
    if(comparing_)comparing_->store(true);
    if(loadingSource_)loadingSource_->store(true);
    referenceDocument_.reset();
    canvas_->modelReference=row!=0;
    canvas_->display({});
    {
        const QSignalBlocker block(referenceStations_);
        referenceStations_->setRowCount(0);
    }
    referenceTitle_->setText(canvas_->modelReference?uiText("参考船模"):uiText("参考曲线"));
    referenceStations_->setAccessibleName(referenceTitle_->text());
    refreshReferenceStations();
    if(row==0){compareSelected();return;}
    if(row<0){showStatus(uiText("请选择参考船模。"));return;}
    loadingSource_=std::make_shared<std::atomic_bool>(false);
    showStatus(uiText("正在读取横剖线…"));
    runGeometry<Prepared>(this,[source=models_.at(row-1)]{
        return readReference(source,false);
    },[this,token=loadingSource_](Prepared result){
        if(token->load())return;
        if(!result.error.isEmpty()){showStatus(uiText(result.error),true);return;}
        referenceDocument_=std::move(result.document);
        refreshReferenceStations();
        compareSelected();
    });
}
void StationComparisonDialog::showStatus(const QString& text,bool error){
    if(canvas_)canvas_->setProperty("error",error?text:QString());
    status_->setText(text);
    status_->setVisible(!text.isEmpty());
}
void StationComparisonDialog::compareSelected(){
    if(comparing_)comparing_->store(true);
    if(!document_)return;
    canvas_->display({});
    if(canvas_->modelReference&&!referenceDocument_)return;
    if(referenceStations_->rowCount()==0){
        showStatus(canvas_->modelReference?uiText("参考船模没有横剖站。"):uiText("请先导入横剖参考曲线。"));
        return;
    }
    const auto* hull=selectedStation(*hullStations_);
    const auto* selected=selectedStation(*referenceStations_);
    if(!hull||!selected){showStatus(uiText("请选择横剖站。"));return;}
    const int index=hull->data(Qt::UserRole).toInt();
    const int id=selected->data(Qt::UserRole).toInt();
    const auto ref=referenceDocument_?fs::StationReference{}:references_.at(id);
    showStatus(uiText("正在读取横剖线…"));
    comparing_=std::make_shared<std::atomic_bool>(false);
    runGeometry<Comparison>(this,[index,id,ref,other=referenceDocument_,doc=document_,token=comparing_]{
        Comparison result;fs::frames::Options options;options.indices.insert(index);
        auto stations=fs::frames::sectionTemplates(*doc,options,*token);
        if(token->load())return result;
        if(stations.isEmpty())throw std::runtime_error("请选择横剖站。");
        if(!stations.first().error.isEmpty()){result.error=stations.first().error;return result;}
        if(other){
            options.indices={id};
            auto cuts=fs::frames::sectionTemplates(*other,options,*token);
            if(token->load())return result;
            if(cuts.isEmpty()||!cuts.first().error.isEmpty()||cuts.first().outlines.isEmpty()){
                result.error=cuts.isEmpty()||cuts.first().error.isEmpty()?QStringLiteral("参考船模在此位置没有横剖线。"):cuts.first().error;return result;
            }
            result.reference=std::move(cuts.first().outlines);
        }else result.reference=ref.linesMm;
        result.model=fs::clipStationToReferenceSide(stations.first().outlines,ref.side,token.get());
        const auto sides=[&](const QVector<QPolygonF>& paths)->QVector<QVector<QPolygonF>>{
            if(ref.side!=fs::ReferenceSide::Both)return {paths};
            return {fs::clipStationToReferenceSide(paths,fs::ReferenceSide::Negative,token.get()),
                    fs::clipStationToReferenceSide(paths,fs::ReferenceSide::Positive,token.get())};
        };
        auto pairing=fs::pairStationContours(sides(result.reference),sides(result.model),token.get());
        if(pairing)result.pairing=std::make_shared<fs::StationPairing>(std::move(*pairing));
        else result.error=QStringLiteral("无法配对两条轮廓。请检查两侧轮廓、折角和端点是否对应。");
        return result;
    },[this,side=ref.side,token=comparing_,revision=document_->revision](Comparison result){
        if(token->load())return;
        if(!result.pairing){
            const auto message=result.error.isEmpty()?uiText("该站没有可比较的船体轮廓。"):uiText(result.error);
            canvas_->display(std::move(result));
            showStatus(message,true);return;
        }
        const QString scope=side==fs::ReferenceSide::Both?QString():side==fs::ReferenceSide::Positive?"   (Y ≥ 0)":"   (Y ≤ 0)";
        showStatus(scope);
        canvas_->display(std::move(result));
        canvas_->setProperty("comparison_revision",revision);
    });
}
