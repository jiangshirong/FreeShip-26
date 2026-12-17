// SPDX-License-Identifier: GPL-2.0-or-later
#include "mold_tooling_dialog.h"
#include "mold_assembly_page.h"
#include "workshop_page.h"
#include "manufacturing_package_page.h"
#include "layer_panel.h"
#include "core/station_sheets.h"
#include "studio_reserved_space.h"
#include "studio_theme.h"
#include "studio_numeric.h"
#include "studio_table.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QDoubleSpinBox>
#include <QButtonGroup>
#include <QTabBar>
#include <QToolButton>
#include <QCloseEvent>
#include <QEvent>
#include <algorithm>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPromise>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <cmath>
#include <QThreadPool>
#include <QVBoxLayout>

namespace {
using fs::mold::Error;
using fs::mold::Finding;
constexpr std::array<const char*,5> moldSteps{"模面与脱模","模背横撑","背架装配","工序与质检","制造包签发"};
constexpr std::array findings{Finding::LowDraft, Finding::ReverseDraft, Finding::Interference};
const std::array<QColor,3> findingColors{QColor("#A95C00"),QColor("#C42638"),QColor("#7B45B1")};
const auto* title = "模具生成与脱模检查";

QString failure(Error error) {
    switch (error) {
    case Error::NoSurface: return uiText("所选图层没有可用的船壳曲面。");
    case Error::IrregularShell: return uiText("船壳曲面不连续、面朝向不一致或存在重叠边。请检查所选图层。");
    case Error::NoSingleRim: return uiText("找不到唯一的闭合舷口。请选择组成开口船壳的图层，并检查破口。");
    case Error::InvalidFlange: return uiText("此脱模方向无法生成翻边。可调整方向，或将翻边宽度设为 0 后检查船壳。");
    case Error::InvalidOffset: return uiText("曲面偏移后出现退化或翻面。请减小间隙或加工余量。");
    case Error::InvalidStock: return uiText("生成加工毛坯前须设置模厚。");
    case Error::InvalidBodyDirection: return uiText("模体要求模面沿脱模方向无重叠和反拔模。请检查方向、间隙及加工余量。");
    default: return {};
    }
}
}

class MoldPreview final : public QWidget {
public:
    explicit MoldPreview(QWidget* parent) : QWidget(parent) {
        setMinimumSize(350,330);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    }
    void setResult(std::shared_ptr<const fs::mold::Result> result, int row) {
        result_ = std::move(result);
        row_ = row;
        cache_ = {};
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        const QSize pixels = size()*devicePixelRatioF();
        if (cache_.size() != pixels) {
            cache_ = QImage(pixels,QImage::Format_ARGB32_Premultiplied);
            cache_.setDevicePixelRatio(devicePixelRatioF());
            cache_.fill(palette().color(QPalette::Base));
            if (result_ && !result_->projected.isEmpty()) {
                QPainter painter(&cache_);
                for (int view = 0; view < 2; ++view) {
                    const QRectF panel(0,view*height()/2.,width(),height()/2.);
                    const int header = paintHeader(painter,panel,view == 0);
                    paintSurface(painter,panel.adjusted(16,header,-16,-12),view == 0);
                }
                painter.setPen(palette().color(QPalette::Mid));
                painter.drawLine(0,height()/2,width(),height()/2);
            }
        }
        QPainter painter(this);
        painter.drawImage(QPoint(0,0),cache_);
    }
    void changeEvent(QEvent* event) override {
        if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange) {
            cache_ = {};
            update();
        }
        QWidget::changeEvent(event);
    }
private:
    QColor backColor() const {
        return palette().color(QPalette::Base).lightnessF() > .5 ? QColor("#526979") : QColor("#829AAA");
    }
    int paintHeader(QPainter& painter, const QRectF& panel, bool plan) const {
        const auto ink = palette().color(QPalette::Text);
        const QString caption = plan ? uiText("沿脱模方向看") : uiText("船体侧视");
        const auto metrics = painter.fontMetrics();
        const int lineHeight = metrics.height()+6;
        int right = width()-12;
        int y = qRound(panel.top())+6;
        painter.setPen(ink);
        painter.drawText(12,y+metrics.ascent(),caption);
        int edge = 12+metrics.horizontalAdvance(caption)+16;
        auto key = [&](const QString& text, Qt::PenStyle style) {
            const int sample = style == Qt::NoPen ? 12 : 26;
            const int length = sample+6+metrics.horizontalAdvance(text);
            if (right-length < edge) {
                y += lineHeight;
                edge = 12;
                right = width()-12;
            }
            const int x = right-length;
            const int center = y+metrics.height()/2;
            if (style == Qt::NoPen) {
                painter.fillRect(x,center-6,12,12,backColor());
            } else {
                painter.setPen(QPen(ink,2,style));
                painter.drawLine(x,center,x+sample,center);
            }
            painter.setPen(ink);
            painter.drawText(x+sample+6,y+metrics.ascent(),text);
            right = x-16;
        };
        if (plan) {
            if (!result_->flange.isEmpty()) key(uiText("翻边外缘"),Qt::DashLine);
            if (!result_->rim.isEmpty()) key(uiText("舷口修边线"),Qt::SolidLine);
        } else if (!result_->back.isEmpty()) {
            key(uiText("模背"),Qt::NoPen);
        }
        return y-qRound(panel.top())+lineHeight;
    }
    void paintSurface(QPainter& painter, QRectF panel, bool plan) const {
        const auto& data = *result_;
        if (panel.isEmpty() || data.projected.isEmpty()) return;
        const bool showBack = !plan && !data.back.isEmpty();
        auto viewPoint = [&](int index, bool back = false) {
            const auto& p = plan ? data.projected[index] : (back ? data.back[index] : data.vertices[index]);
            return QPointF(p.x,plan ? -p.y : -p.z);
        };
        QPointF low = viewPoint(0), high = low;
        for (int i = 1; i < data.vertices.size(); ++i) {
            const auto p = viewPoint(i);
            low = {std::min(low.x(),p.x()),std::min(low.y(),p.y())};
            high = {std::max(high.x(),p.x()),std::max(high.y(),p.y())};
        }
        if (showBack) for (int i = 0; i < data.back.size(); ++i) {
            const auto p = viewPoint(i,true);
            low = {std::min(low.x(),p.x()),std::min(low.y(),p.y())};
            high = {std::max(high.x(),p.x()),std::max(high.y(),p.y())};
        }
        const double scale = std::min(panel.width()/std::max(1e-9,high.x()-low.x()),
                                      panel.height()/std::max(1e-9,high.y()-low.y()));
        auto onCanvas = [&](int index, bool back = false) { return panel.center()+(viewPoint(index,back)-(low+high)/2)*scale; };
        painter.setPen(Qt::NoPen);
        auto drawFace = [&](const fs::mold::Face& face, bool back = false) {
            const auto [a,b,c] = face.vertices;
            const QPointF points[]{onCanvas(a,back),onCanvas(b,back),onCanvas(c,back)};
            painter.drawConvexPolygon(points,3);
        };
        const QColor background = palette().color(QPalette::Base);
        if (showBack) {
            painter.setBrush(backColor());
            for (const auto& face : data.faces) drawFace(face,true);
        }
        painter.setBrush(background.lightnessF() > .5 ? QColor("#A2BBB9") : QColor("#517471"));
        for (int i = 0; i < data.shellFaces; ++i) drawFace(data.faces[i]);
        painter.setBrush(background.lightnessF() > .5 ? QColor("#CAE2EE") : QColor("#45647B"));
        for (qsizetype i = data.shellFaces; i < data.faces.size(); ++i) drawFace(data.faces[i]);
        auto drawLoop = [&](const QVector<int>& loop, Qt::PenStyle style) {
            if (loop.isEmpty()) return;
            QPolygonF line;
            for (const int index : loop) line.append(onCanvas(index));
            line.append(line.first());
            painter.setPen(QPen(palette().color(QPalette::Text),1.,style));
            painter.drawPolyline(line);
        };
        drawLoop(data.flange,Qt::DashLine);
        drawLoop(data.rim,Qt::SolidLine);
        painter.setPen(Qt::NoPen);
        for (int j = 0; j < int(findings.size()); ++j) {
            if (row_ > 0 && j != row_-1) continue;
            painter.setBrush(findingColors[j]);
            for (int i = 0; i < data.faces.size(); ++i) if (data.hasFinding(i,findings[j])) drawFace(data.faces[i]);
        }
    }
    std::shared_ptr<const fs::mold::Result> result_;
    QImage cache_;
    int row_ = 0;
};

class MoldSupportPreview final : public QWidget {
public:
    explicit MoldSupportPreview(QWidget* parent) : QWidget(parent) { setMinimumSize(230,200); }
    void setSupport(const fs::mold::Support& support) { support_ = support; update(); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(),palette().base());
        if (support_.outline.isEmpty() || width() <= 44 || height() <= 72) return;
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF bounds = support_.outline.boundingRect();
        const QRectF area = QRectF(rect()).adjusted(22,16,-22,-56);
        const double scale = std::min(area.width()/bounds.width(),area.height()/bounds.height());
        QPolygonF screen;
        for (const auto& point : support_.outline) {
            const auto offset = (point-bounds.center())*scale;
            screen << area.center()+QPointF(offset.x(),-offset.y());
        }
        QColor fill = palette().color(QPalette::Highlight);
        fill.setAlpha(38);
        painter.setBrush(fill);
        painter.setPen(QPen(palette().color(QPalette::Text),1.2));
        painter.drawPolygon(screen);
        painter.setPen(QPen(palette().color(QPalette::Highlight),2.5));
        painter.drawPolyline(screen.constData(),int(support_.contactPoints));
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QRectF(4,height()-52,width()-8,48),Qt::AlignCenter | Qt::TextWordWrap,
            QString(uiText("宽 %1 mm × 高 %2 mm")).arg(locale().toString(bounds.width(),'f',3),
                                                       locale().toString(bounds.height(),'f',3)));
    }
private:
    fs::mold::Support support_;
};

MoldToolingDialog::MoldToolingDialog(QWidget* parent) : QDialog(parent) {
    setObjectName("StudioMoldTooling");
    setAttribute(Qt::WA_DeleteOnClose);
    setStudioWindowIcon(this,"MoldRelease");
    resize(1210,760);
    auto* layout = new QVBoxLayout(this);
    status_ = new StudioMessage(StudioMessageRole::Explanation,{},this);
    status_->setWordWrap(true);
    status_->setMinimumHeight(status_->fontMetrics().lineSpacing()*2+10);
    auto* work = new QHBoxLayout;
    layout->addLayout(work,1);
    auto* rail = new QWidget(this);
    rail->setObjectName("MoldWorkflowRail");
    auto* railLayout = new QVBoxLayout(rail);
    railLayout->setContentsMargins(6,8,6,8);
    auto* nav = new QButtonGroup(this);
    nav->setExclusive(true);
    const std::array<const char*,5> icons{"MoldRelease","HydroSectionalAreas","Develop","ResultsTable","Save"};
    for(int i=0;i<int(moldSteps.size());++i){
        auto* button=new QToolButton(rail);
        button->setObjectName(QString("MoldWorkflowStep%1").arg(i));
        button->setCheckable(true);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setIcon(studioIcon(icons[i]));
        button->setSizePolicy(QSizePolicy::MinimumExpanding,QSizePolicy::Fixed);
        setStudioStyle(button,"QToolButton {text-align:left;padding:7px 8px;border:1px solid transparent;border-radius:5px;} "
                              "QToolButton:hover {background:#edf5f1;} "
                              "QToolButton:checked {background:#d8eee6;border-color:#a8c8ba;}");
        bindUiText(button,"text",moldSteps[i]);
        nav->addButton(button,i);
        if(i==3)railLayout->addSpacing(14);
        railLayout->addWidget(button);
    }
    railLayout->addStretch();
    work->addWidget(rail);
    previews_ = new QTabWidget(this);
    previews_->setObjectName("MoldWorkflowPages");
    previews_->tabBar()->hide();
    work->addWidget(previews_,1);
    auto* surfacePage = new QWidget(previews_);
    auto* surfaceLayout = new QVBoxLayout(surfacePage);
    auto* split = new QSplitter(Qt::Horizontal,surfacePage);
    split->setChildrenCollapsible(false);
    auto* controls = new QWidget(split);
    auto* parameters = new QVBoxLayout(controls);
    parameters->setContentsMargins(0,0,0,0);
    layers_ = new QTableWidget(0,1,controls);
    layers_->setObjectName("MoldShellLayers");
    layers_->setSelectionMode(QAbstractItemView::NoSelection);
    configureStudioDataTable(layers_);
    layers_->verticalHeader()->hide();
    parameters->addWidget(layers_,1);
    auto* form = new QFormLayout;
    parameters->addLayout(form);
    auto spin = [&](const char* text,const char* name,double min,double max,double value,const QString& suffix) {
        auto* input = new QDoubleSpinBox(controls);
        input->setObjectName(name);
        input->setDecimals(2);
        input->setRange(min,max);
        input->setValue(value);
        input->setSuffix(suffix);
        input->setKeyboardTracking(false);
        auto* label = new QLabel(controls);
        label->setBuddy(input);
        bindUiText(label,"text",text);
        form->addRow(label,input);
        connect(input,&QDoubleSpinBox::valueChanged,this,[this] { resetResult(); });
        return input;
    };
    tilt_ = spin("脱模倾角","MoldPullTilt",0,180,0,"°");
    azimuth_ = spin("脱模方位角","MoldPullAzimuth",-180,180,0,"°");
    flange_ = spin("翻边宽度","MoldFlangeWidth",0,10000,50," mm");
    minimumDraft_ = spin("最小拔模角","MoldDraftLimit",0,90,3,"°");
    clearance_ = spin("脱模间隙","MoldClearance",0,100,0," mm");
    thickness_ = spin("脱模方向厚度","MoldThickness",0,1000,0," mm");
    stock_ = spin("加工余量","MoldStock",0,100,0," mm");
    bindUiText(clearance_,"toolTip","成品模面沿网格顶点法线让开船壳的距离。");
    bindUiText(thickness_,"toolTip","沿脱模方向量取成品模面与模背的距离。填 0 时仅导出模面。");
    bindUiText(stock_,"toolTip","毛坯在成品模面上多留的材料，切除后得到成品模面。需先设置模厚。");
    bindUiText(tilt_,"toolTip","从 +Z 量起。0° 向上，180° 向下。");
    bindUiText(azimuth_,"toolTip","在 XY 平面中从 +X 向 +Y 量取。");
    bindUiText(flange_,"toolTip","在垂直于脱模方向的平面内量取。设为 0 时只生成基础模面。");
    auto* actions = new QHBoxLayout;
    actions->addStretch();
    generate_ = new QPushButton(surfacePage);
    generate_->setObjectName("MoldGenerate");
    bindUiText(generate_,"text","生成并检查");
    export_ = new QPushButton(surfacePage);
    export_->setObjectName("MoldExport");
    exportBlank_ = new QPushButton(surfacePage);
    exportBlank_->setObjectName("MoldExportBlank");
    actions->addWidget(export_);
    actions->addWidget(exportBlank_);
    actions->addWidget(generate_);
    surfaceLayout->addLayout(actions);
    surfaceLayout->addWidget(split,1);
    findings_ = new QTableWidget(4,2,controls);
    findings_->setObjectName("MoldFindings");
    findings_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    findings_->setSelectionMode(QAbstractItemView::SingleSelection);
    findings_->setSelectionBehavior(QAbstractItemView::SelectRows);
    configureStudioResultTable(findings_);
    findings_->verticalHeader()->hide();
    parameters->addWidget(findings_,2);
    preview_ = new MoldPreview(split);
    split->addWidget(controls);
    split->addWidget(preview_);
    split->setSizes({350,580});
    split->setStretchFactor(0,2);
    split->setStretchFactor(1,3);
    previews_->addTab(surfacePage,{});
    previews_->addTab(makeSupportPage(),{});
    assembly_ = new MoldAssemblyPage(supportBase_,status_,previews_);
    previews_->addTab(assembly_,{});
    workshop_ = new WorkshopPage(status_,previews_);
    previews_->addTab(workshop_,{});
    package_ = new ManufacturingPackagePage(previews_);
    previews_->addTab(package_,{});
    retainStudioSpace(*status_);
    status_->setFixedHeight(status_->fontMetrics().lineSpacing()*2+26);
    layout->addWidget(status_);
    nav->button(0)->setChecked(true);
    connect(nav,&QButtonGroup::idClicked,previews_,&QTabWidget::setCurrentIndex);
    connect(previews_,&QTabWidget::currentChanged,this,[this,nav](int tab) {
        if(auto* button=nav->button(tab))button->setChecked(true);
        status_->setMessage(QString{},StudioMessageRole::Explanation);
        assembly_->setActive(tab == 2);
        workshop_->setActive(tab == 3);
        if (tab == 0) refreshMoldStatus();
        if (tab == 1) refreshSupport();
    });
    connect(layers_,&QTableWidget::itemChanged,this,[this] { resetResult(); });
    connect(findings_,&QTableWidget::currentCellChanged,this,[this](int row) { preview_->setResult(result_?result_:previousResult_,row); });
    connect(generate_,&QPushButton::clicked,this,&MoldToolingDialog::generate);
    connect(export_,&QPushButton::clicked,this,[this] { saveMesh(false); });
    connect(exportBlank_,&QPushButton::clicked,this,[this] { saveMesh(true); });
    bindUiText(this,"windowTitle",title);
    bindUiRefresh(this,[this] { refreshLanguage(); });
    refreshLanguage();
    refreshControls();
}

MoldToolingDialog::~MoldToolingDialog() {
    if (task_) *task_ = true;
}

bool MoldToolingDialog::flushWorkshop() {
    if (workshop_->flush()) return true;
    previews_->setCurrentWidget(workshop_);
    if(isWindow()){show();raise();activateWindow();}
    return false;
}

void MoldToolingDialog::closeEvent(QCloseEvent* event) {
    if (flushWorkshop()) QDialog::closeEvent(event);
    else event->ignore();
}

void MoldToolingDialog::reject() {
    if (flushWorkshop()) QDialog::reject();
}

void MoldToolingDialog::refreshLanguage() {
    const auto layerWidth = layers_->horizontalHeaderItem(0) ? layers_->horizontalHeaderItem(0)->sizeHint() : QSize();
    layers_->setHorizontalHeaderLabels({uiText("船壳图层")});
    if (layerWidth.isValid()) layers_->horizontalHeaderItem(0)->setSizeHint(layerWidth);
    findings_->setHorizontalHeaderLabels({uiText("检查项"),uiText("面数")});
    int labelWidth = 0;
    for (const auto* label : {"全部检查项","拔模角不足","反拔模","投影干涉"})
        labelWidth = std::max(labelWidth,findings_->fontMetrics().horizontalAdvance(uiText(label)));
    findings_->horizontalHeaderItem(0)->setSizeHint({labelWidth+38,0});
    previews_->setTabText(0,uiText("模面与脱模"));
    previews_->setTabText(1,uiText("模背横撑"));
    previews_->setTabText(2,uiText("背架装配"));
    previews_->setTabText(3,uiText("工序与质检"));
    previews_->setTabText(4,uiText("制造包签发"));
    package_->refreshLanguage();
    workshop_->refreshLanguage();
    assembly_->refreshLanguage();
    stations_->setHorizontalHeaderLabels({uiText("横剖站 X（mm）")});
    setStudioFormatButton(exportSupport_,"dxf",uiText("导出横撑 DXF"));
    setStudioFormatButton(export_,"obj",uiText("导出模具网格"));
    setStudioFormatButton(exportBlank_,"obj",uiText("导出毛坯网格"));
    refreshResults();
    refreshSupport();
}

void MoldToolingDialog::setPackageSource(const QString& path, const QByteArray& sha, bool saved) {
    package_->setSource(path,sha,saved && !path.isEmpty() && sha.size() == 32);
}

void MoldToolingDialog::setModel(std::shared_ptr<const fs::ModelSnapshot> model,const QString& sourcePath) {
    workshop_->setModelSource(model && !model->isCachedPreview() ? model->name : QString(),sourcePath);
    if (model_ == model) return;
    const bool sameDocument = model && model_ && model->documentId == model_->documentId;
    QHash<fs::EntityId,Qt::CheckState> previous;
    if (sameDocument) for (int row = 0; row < layers_->rowCount(); ++row) {
        const auto* item = layers_->item(row,0);
        previous.insert(item->data(Qt::UserRole).toULongLong(),item->checkState());
    }
    model_ = std::move(model);
    if (!sameDocument) { supportInitialized_ = false; result_.reset(); previousResult_.reset(); }
    loadSupportStations(sameDocument);
    const QSignalBlocker blocker(layers_);
    layers_->setRowCount(0);
    if (model_ && !model_->isCachedPreview()) {
        QSet<fs::EntityId> surfaceLayers;
        for (const auto& face : model_->faces) surfaceLayers.insert(face.layer);
        const bool hasHullLayer = std::any_of(model_->layers.begin(),model_->layers.end(),[&](const auto& layer) {
            return layer.visible && layer.useInHydrostatics && surfaceLayers.contains(layer.id);
        });
        for (const auto& layer : model_->layers) {
            if (!surfaceLayers.contains(layer.id)) continue;
            const int row = layers_->rowCount();
            layers_->insertRow(row);
            auto* item = new QTableWidgetItem(layerDisplayName(layer));
            item->setFlags(Qt::ItemIsUserCheckable|Qt::ItemIsSelectable|Qt::ItemIsEnabled);
            item->setData(Qt::UserRole,QVariant::fromValue(layer.id));
            item->setCheckState(previous.value(layer.id,layer.visible && (!hasHullLayer || layer.useInHydrostatics)
                                                       ? Qt::Checked : Qt::Unchecked));
            layers_->setItem(row,0,item);
        }
    }
    int nameWidth = 0;
    for (int row = 0; row < layers_->rowCount(); ++row) {
        auto* item = layers_->item(row,0);
        item->setToolTip(item->text());
        nameWidth = std::max(nameWidth,layers_->fontMetrics().horizontalAdvance(item->text()));
    }
    layers_->horizontalHeaderItem(0)->setSizeHint({std::min(300,nameWidth+42),0});
    resetResult();
}

void MoldToolingDialog::setAvailable(bool available) {
    available_ = available;
    refreshControls();
}

void MoldToolingDialog::resetResult() {
    if (task_) *task_ = true;
    task_.reset();
    if(result_&&result_->error==Error::None)previousResult_=result_;
    result_.reset();
    refreshResults();
    refreshControls();
}

void MoldToolingDialog::refreshControls() {
    bool hasLayers = false;
    for (int i = 0; i < layers_->rowCount(); ++i) if (layers_->item(i,0)->checkState() == Qt::Checked) hasLayers = true;
    generate_->setEnabled(available_ && hasLayers && !task_);
    const bool exportReady = available_ && result_ && result_->error == Error::None;
    export_->setEnabled(exportReady);
    exportBlank_->setEnabled(exportReady && !result_->rough.isEmpty());
    stock_->setEnabled(thickness_->value() > 0);
    azimuth_->setEnabled(tilt_->value() > 0 && tilt_->value() < 180);
    const bool supportReady = exportReady && !result_->back.isEmpty() && tilt_->value() == 0;
    if (supportReady && !supportInitialized_) {
        supportInitialized_ = true;
        const auto& back = result_->back;
        const auto lowest = std::min_element(back.cbegin(),back.cend(),[](auto a,auto b) { return a.z < b.z; });
        supportBase_->setValue(std::floor(lowest->z*1000)-20);
        if (!stations_->item(stations_->currentRow(),0)) {
            const auto ends = std::minmax_element(back.cbegin(),back.cend(),[](auto a,auto b) { return a.x < b.x; });
            supportX_->setValue((ends.first->x+ends.second->x)*500);
        }
    }
    assembly_->setSource(supportReady ? result_ : nullptr,model_ ? model_->name : QString(),model_ ? model_->revision : 0);
    refreshSupport();
}

void MoldToolingDialog::refreshResults() {
    const QSignalBlocker blocker(findings_);
    const std::array<const char*,4> labels{"全部检查项","拔模角不足","反拔模","投影干涉"};
    for (int i = 0; i < int(labels.size()); ++i) {
        auto* item = new QTableWidgetItem(uiText(labels[i]));
        if (i) {
            QPixmap key(10,10);
            key.fill(findingColors[i-1]);
            item->setIcon(QIcon(key));
        }
        findings_->setItem(i,0,item);
    }
    const bool checked = result_ && !result_->projected.isEmpty();
    for (int i = 0; i < 4; ++i) {
        QString value = QStringLiteral("—");
        if (i && checked) {
            const std::array counts{result_->lowDraft,result_->reverseDraft,result_->interference};
            value = locale().toString(counts[i-1]);
        }
        findings_->setItem(i,1,new QTableWidgetItem(value));
    }
    findings_->selectRow(0);
    preview_->setResult(result_?result_:previousResult_,0);
    if (previews_->currentIndex() == 0) refreshMoldStatus();
}

void MoldToolingDialog::refreshMoldStatus() {
    if (task_) status_->setMessage(uiText("正在生成模面并检查脱模…"),StudioMessageRole::Explanation,true);
    else if (!result_&&previousResult_) status_->setMessage(uiText("参数已修改。重新生成后可导出。"),StudioMessageRole::Warning);
    else if (!result_) status_->setMessage(uiText("请选择组成开口船壳的图层。"),StudioMessageRole::Explanation);
    else if (result_->error != Error::None) status_->setMessage(failure(result_->error),StudioMessageRole::Warning);
    else {
        const bool review = result_->lowDraft || result_->reverseDraft || result_->interference;
        const auto message = review ? uiText("最低拔模角 %1°。请复核图中标记。") : uiText("最低拔模角 %1°。未发现投影干涉。");
        status_->setMessage(QString(message).arg(locale().toString(result_->minimumDraft,'f',2)),
                            review ? StudioMessageRole::Warning : StudioMessageRole::Explanation);
    }
}

void MoldToolingDialog::generate() {
    if (!generate_->isEnabled() || !model_) return;
    fs::mold::Parameters parameters;
    for (int i = 0; i < layers_->rowCount(); ++i) {
        const auto* item = layers_->item(i,0);
        if (item->checkState() == Qt::Checked) parameters.layers.insert(item->data(Qt::UserRole).toULongLong());
    }
    parameters.tilt = tilt_->value();
    parameters.azimuth = azimuth_->isEnabled() ? azimuth_->value() : 0;
    parameters.flange = flange_->value()/1000;
    parameters.minimumDraft = minimumDraft_->value();
    parameters.clearance = clearance_->value()/1000;
    parameters.thickness = thickness_->value()/1000;
    parameters.stock = stock_->isEnabled() ? stock_->value()/1000 : 0;
    task_ = std::make_shared<std::atomic_bool>(false);
    auto promise = std::make_shared<QPromise<std::shared_ptr<const fs::mold::Result>>>();
    auto* watcher = new QFutureWatcher<std::shared_ptr<const fs::mold::Result>>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,token=task_] {
        watcher->deleteLater();
        if (task_ != token) return;
        task_.reset();
        result_ = watcher->result();
        previousResult_.reset();
        refreshResults();
        refreshControls();
    });
    promise->start();
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([source=model_,parameters,token=task_,promise] {
        try {
            promise->addResult(std::make_shared<fs::mold::Result>(fs::mold::build(*source,parameters,*token)));
        } catch (const std::exception&) {
            auto failure = std::make_shared<fs::mold::Result>();
            failure->error = Error::IrregularShell;
            promise->addResult(std::move(failure));
        }
        promise->finish();
    });
    refreshResults();
    refreshControls();
}

void MoldToolingDialog::saveMesh(bool rough) {
    const auto source = result_;
    if (!source || !(rough ? exportBlank_ : export_)->isEnabled()) return;
    const auto suffix = rough ? "-mold-blank.obj" : "-mold.obj";
    const auto path = studioSaveFile(this,uiText(rough ? "导出毛坯网格" : "导出模具网格"),
                                     QFileInfo(model_->name).completeBaseName()+suffix,uiText("Wavefront OBJ (*.obj)"));
    if (path.isEmpty() || result_ != source) return;
    exportTo(path.endsWith(".obj",Qt::CaseInsensitive) ? path : path+".obj",rough);
}

bool MoldToolingDialog::exportTo(const QString& path, bool rough) {
    if (!(rough ? exportBlank_ : export_)->isEnabled() || !result_) return false;
    QString error;
    if (fs::mold::exportMesh(*result_,path,&error,rough)) {
        status_->setMessage(QString(uiText("已导出模具网格。坐标单位为米。")),StudioMessageRole::Explanation);
        return true;
    }
    status_->setMessage(QString(uiText("无法导出模具网格。%1")).arg(error),StudioMessageRole::Warning);
    return false;
}
QWidget* MoldToolingDialog::makeSupportPage() {
    auto* page = new QWidget(previews_);
    auto* layout = new QVBoxLayout(page);
    auto* columns = new QHBoxLayout;
    layout->addLayout(columns,1);
    auto* controls = new QWidget(page);
    auto* inputs = new QVBoxLayout(controls);
    inputs->setContentsMargins(0,0,0,0);
    auto* form = new QFormLayout;
    inputs->addLayout(form);
    auto input = [&](const char* name,const char* label) {
        auto* spin = new QDoubleSpinBox(controls);
        spin->setObjectName(name);
        spin->setDecimals(3);
        spin->setRange(-1e9,1e9);
        spin->setSuffix(" mm");
        spin->setKeyboardTracking(false);
        auto* caption = new QLabel(controls);
        bindUiText(caption,"text",label);
        caption->setBuddy(spin);
        form->addRow(caption,spin);
        return spin;
    };
    supportX_ = input("MoldSupportX","站位 X");
    supportBase_ = input("MoldSupportBaseZ","底边 Z");
    bindUiText(supportBase_,"toolTip","横撑底边相对船模基线的高度。初值比成品模背最低点低至少 20 mm，可按工装底座调整。");
    configureStudioNumericForms(controls);
    stations_ = new QTableWidget(0,1,controls);
    stations_->setObjectName("MoldSupportStations");
    stations_->setSelectionMode(QAbstractItemView::SingleSelection);
    stations_->setSelectionBehavior(QAbstractItemView::SelectRows);
    stations_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    stations_->verticalHeader()->hide();
    configureStudioResultTable(stations_);
    inputs->addWidget(stations_,1);
    columns->addWidget(controls);
    supportPreview_ = new MoldSupportPreview(page);
    columns->addWidget(supportPreview_,1);
    exportSupport_ = new QPushButton(page);
    exportSupport_->setObjectName("MoldSupportExport");
    auto* actions = new QHBoxLayout;
    addSupport_ = new QPushButton(page);
    addSupport_->setObjectName("MoldAssemblyInclude");
    bindUiText(addSupport_,"text","加入背架");
    actions->addStretch();
    actions->addWidget(addSupport_);
    actions->addWidget(exportSupport_);
    layout->addLayout(actions);
    connect(stations_,&QTableWidget::currentCellChanged,this,[this](int row) {
        const auto* item = stations_->item(row,0);
        if (!item) return;
        const QSignalBlocker blocker(supportX_);
        supportX_->setValue(item->data(Qt::UserRole).toDouble());
        refreshSupport();
    });
    connect(supportX_,&QDoubleSpinBox::valueChanged,this,[this] {
        stations_->setCurrentCell(-1,-1);
        refreshSupport();
    });
    connect(supportBase_,&QDoubleSpinBox::valueChanged,this,&MoldToolingDialog::refreshSupport);
    connect(exportSupport_,&QPushButton::clicked,this,&MoldToolingDialog::saveSupport);
    connect(addSupport_,&QPushButton::clicked,this,[this] {
        assembly_->includeStation(supportPosition());
        previews_->setCurrentWidget(assembly_);
    });
    return page;
}

void MoldToolingDialog::loadSupportStations(bool sameDocument) {
    const QSignalBlocker blocker(stations_);
    const auto* selected = stations_->item(stations_->currentRow(),0);
    const auto previous = selected ? selected->data(Qt::UserRole) : QVariant{};
    stations_->setRowCount(0);
    QList<double> stations;
    if (model_) {
        const double scale = model_->units == "imperial" ? 304.8 : 1000.;
        for (const auto& section : model_->sections) if (section.kind == 1) stations.append(section.distance*scale);
    }
    assembly_->setStations(stations,sameDocument);
    std::sort(stations.begin(),stations.end());
    stations_->setRowCount(stations.size());
    int rowToSelect = supportInitialized_ ? -1 : stations.size()/2;
    for (int row = 0; row < stations.size(); ++row) {
        const double x = stations[row];
        auto* item = new QTableWidgetItem(locale().toString(x,'f',3));
        item->setData(Qt::UserRole,x);
        item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
        stations_->setItem(row,0,item);
        if (supportInitialized_ && previous.isValid() && previous.toDouble() == x) rowToSelect = row;
    }
    if (auto* item = stations_->item(rowToSelect,0)) {
        stations_->setCurrentCell(rowToSelect,0);
        const QSignalBlocker spinBlocker(supportX_);
        supportX_->setValue(item->data(Qt::UserRole).toDouble());
    }
}

double MoldToolingDialog::supportPosition() const {
    const auto* station = stations_->item(stations_->currentRow(),0);
    return station ? station->data(Qt::UserRole).toDouble() : supportX_->value();
}

void MoldToolingDialog::refreshSupport() {
    const bool ready = available_ && result_ && result_->error == Error::None && !result_->back.isEmpty() && tilt_->value() == 0;
    supportX_->setEnabled(ready);
    supportBase_->setEnabled(ready);
    stations_->setEnabled(ready);
    exportSupport_->setEnabled(false);
    addSupport_->setEnabled(false);
    if (previews_->currentIndex() != 1) return;
    support_ = {};
    const char* message = tilt_->value() == 0 ? "先生成带厚度的成品模。" : "横撑目前适用于沿 +Z 脱模的成品模。";
    bool warning = false;
    if (ready) {
        support_ = fs::mold::cutSupport(*result_,supportPosition()/1000,supportBase_->value()/1000);
        warning = support_.error != fs::mold::SupportError::None;
        switch (support_.error) {
        case fs::mold::SupportError::None: message = "加粗线贴合成品模背。DXF 坐标为船模 Y、Z。"; break;
        case fs::mold::SupportError::NoCut: message = "该站位未切到模背，请改选 X。"; break;
        case fs::mold::SupportError::IrregularCut: message = "该站位的模背截面不能形成单一横撑，请改选 X。"; break;
        case fs::mold::SupportError::BaseTooHigh: message = "底边须低于该站位模背截面的最低点。"; break;
        }
        exportSupport_->setEnabled(!warning);
        addSupport_->setEnabled(!warning);
    }
    supportPreview_->setSupport(support_);
    if (task_) refreshMoldStatus();
    else status_->setMessage(uiText(message),warning ? StudioMessageRole::Warning : StudioMessageRole::Explanation);
}

void MoldToolingDialog::saveSupport() {
    if (!exportSupport_->isEnabled()) return;
    const auto source = result_;
    fs::frames::Station station;
    station.number = 1;
    station.x = supportPosition();
    station.outlines.append(support_.outline);
    auto path = studioSaveFile(this,uiText("导出横撑 DXF"),
        QFileInfo(model_->name).completeBaseName()+QString("-support-X%1mm.dxf").arg(station.x,0,'f',3),
        uiText("AutoCAD DXF (*.dxf)"));
    if (path.isEmpty() || result_ != source || !exportSupport_->isEnabled() || support_.outline != station.outlines.first()) return;
    if (!path.endsWith(".dxf",Qt::CaseInsensitive)) path += ".dxf";
    try {
        fs::frames::writeMoldSupportDxf(path,station);
        status_->setMessage(uiText("已导出横撑 DXF。"),StudioMessageRole::Feedback);
    } catch (const std::exception& error) {
        status_->setMessage(QString(uiText("无法导出横撑 DXF。%1")).arg(QString::fromUtf8(error.what())),
                                   StudioMessageRole::Warning);
    }
}
