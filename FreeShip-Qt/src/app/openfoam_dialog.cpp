// SPDX-License-Identifier: GPL-2.0-or-later
#include "openfoam_dialog.h"
#ifdef Q_OS_MACOS
#include "core/openfoam_runtime.h"
#else
#include "openfoam_component.h"
#endif
#include <QProgressBar>
#include "openfoam_choice_table.h"
#include "calculation_plot.h"
#include "model_session.h"
#include "openfoam_view.h"
#include "modeling_length_unit.h"
#include "studio_motion.h"
#include "studio_numeric.h"
#include "studio_reserved_space.h"
#include "studio_sliding_choice.h"
#include "studio_table.h"
#include "studio_theme.h"
#include "table_number.h"
#include "ui_language.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QStackedWidget>
#include <QGridLayout>
#include <QHeaderView>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedLayout>
#include <QStandardPaths>
#include <limits>
#include <QTableWidget>
#include <QTabWidget>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <exception>

namespace {
// Keep a single set of editors. Reflow the two columns without rebuilding
// focused controls or changing any of their values.
class ParameterColumns final : public QWidget {
public:
    explicit ParameterColumns(QWidget* parent)
        : QWidget(parent), columns(new QBoxLayout(QBoxLayout::TopToBottom, this)) {
        columns->setContentsMargins(0,0,0,0);
        columns->setSpacing(24);
    }
    QBoxLayout* const columns;
protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        int required = columns->spacing();
        for (int i=0; i<columns->count(); ++i) required += columns->itemAt(i)->minimumSize().width();
        const auto direction = width() >= qMax(1040,required+20)
            ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom;
        if (columns->direction()!=direction) columns->setDirection(direction);
    }
};

constexpr auto runSetting = "OpenFOAM/installationDirectory";
constexpr auto outputSetting = "OpenFOAM/outputDirectory";
struct Stage { const char* id; const char* caption; const char* artifact; };
constexpr Stage stages[] = {
    {"geometry_export", "导出船体几何", "cfd_geometry/geometry_manifest.json"},
    {"case_setup", "准备工况", ""},
    {"surface_check", "检查船体表面", "logs/surface_check.log"},
    {"mesh_reuse", "读取已生成的网格", ""},
    {"background_mesh", "生成背景网格", "logs/background_mesh.log"},
    {"hull_mesh", "生成贴体网格", "logs/hull_mesh.log"},
    {"propeller_zone", "准备随船桨盘网格", "logs/propeller_zone.log"},
    {"mesh_check", "检查网格", "logs/mesh_check.log"},
    {"extended_mesh_check", "扩展网格检查", "logs/extended_mesh_check.log"},
    {"initial_fields", "初始化自由液面", "logs/initial_fields.log"},
    {"mesh_preview", "准备网格预览", "logs/mesh_preview.log"},
    {"propeller_rpm_search", "搜索平衡转速", ""},
    {"solve", "求解自由液面流动", "logs/solve.log"},
    {"force_extraction", "提取纵向力", ""},
    {"flow_fields", "采样流场", "logs/flow_fields.log"},
    {"slice_sampling", "切面采样", "logs/slice_sampling.log"},
    {"custom_line_sampling", "测线采样", "logs/custom_line_sampling.log"},
    {"line_sampling", "采样尾流剖面", "logs/line_sampling.log"},
};

QString stageCaption(const QString& id) {
    for (const auto& stage : stages) if (id == stage.id) return uiText(stage.caption);
    return {};
}

bool runtimeAvailable(const QString& path) { return fs::foam14::available(path); }

QString initialRuntime() {
#ifdef Q_OS_MACOS
    const auto bundled=QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../Resources/OpenFOAM-14");
    return runtimeAvailable(bundled) ? QDir::cleanPath(bundled) : QString{};
#else
    const QStringList candidates{
        QSettings().value(runSetting).toString(), qEnvironmentVariable("FREESHIP_OPENFOAM"),
        fs::foam14::managedPath(), fs::foam14::parentPath() + '/' + fs::foam14::folder,
#ifdef Q_OS_LINUX
        QStringLiteral("/opt/openfoam14"),
#endif
    };
    for (const auto& path:candidates) if (runtimeAvailable(path)) return path;
    return {};
#endif
}

#if defined(Q_OS_WIN) || (defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64))
QWidget* componentPanel(QLineEdit* runtime) {
    using namespace fs::foam14;
    auto* panel=new QWidget(runtime->parentWidget());
    panel->setObjectName("OpenFoamComponent");
    auto* box=new QVBoxLayout(panel);
    box->setContentsMargins(0,0,0,0);
    auto* info=new QLabel(panel);
    info->setWordWrap(true);
#ifdef Q_OS_LINUX
    bindUiText(info,"text","OpenFOAM 14 · 下载 120 MiB，安装约 635 MiB");
#else
    bindUiText(info,"text","OpenFOAM 14 · 下载 188 MiB，安装约 705 MiB");
#endif
    box->addWidget(info);
    auto* row=new QHBoxLayout;
    box->addLayout(row);
    auto button=[&](const char* label,const char* id) {
        auto* result=new QPushButton(panel);
        result->setObjectName(id);
        bindUiText(result,"text",label);
        row->addWidget(result);
        return result;
    };
    auto* online=button("下载并安装","OpenFoamInstall");
    auto* offline=button("选择离线包","OpenFoamOffline");
    offline->setToolTip(QString::fromLatin1(url));
    auto* progress=new QProgressBar(panel);
    row->addWidget(progress,1);
    auto* stop=button("停止安装","OpenFoamStopInstall");
    auto* status=new StudioMessage(StudioMessageRole::Warning);
    box->addWidget(status);
    status->hide();
    const auto busy=[=](bool active) {
        online->setVisible(!active);
        offline->setVisible(!active);
        progress->setVisible(active);
        stop->setVisible(active);
        stop->setEnabled(active);
    };
    busy(false);
    const auto sync=[=] { panel->setVisible(!runtimeAvailable(runtime->text())); };
    QObject::connect(runtime,&QLineEdit::textChanged,panel,sync);
    sync();
    const auto begin=[=](const QString& file) {
        if (const auto found=initialRuntime(); !found.isEmpty()) { runtime->setText(found); return; }
        auto* job=new Installer;
        job->offline=file;
        status->hide();
        busy(true);
        progress->setRange(0,100);
        progress->setValue(0);
        progress->setFormat("%p%");
        auto* timer=new QTimer(job);
        QObject::connect(timer,&QTimer::timeout,panel,[=] {
            const int value=job->percent;
            if (value<=100) progress->setValue(value);
            else { progress->setRange(0,0); progress->setFormat(uiText("正在安装…")); }
        });
        timer->start(100);
        QObject::connect(stop,&QPushButton::clicked,job,[=]{ stop->setEnabled(false); job->requestInterruption(); });
        QObject::connect(panel,&QObject::destroyed,job,[job]{job->requestInterruption();});
        QObject::connect(qApp,&QCoreApplication::aboutToQuit,job,[job]{job->requestInterruption();job->wait();});
        QObject::connect(job,&QThread::finished,panel,[=]{
            timer->stop();
            busy(false);
            if (!job->installed.isEmpty()) {
                QSettings().setValue(runSetting,job->installed);
                runtime->setText(job->installed);
            } else if (!job->error.isEmpty()) {
                status->setMessage(uiText(job->error),StudioMessageRole::Warning);
                status->show();
            }
        });
        QObject::connect(job,&QThread::finished,job,&QObject::deleteLater);
        job->start();
    };
    QObject::connect(online,&QPushButton::clicked,panel,[=]{begin({});});
    QObject::connect(offline,&QPushButton::clicked,panel,[=]{
        const auto file=studioOpenFile(panel,uiText("选择离线包"),{},QString::fromLatin1(filter));
        if (!file.isEmpty()) begin(file);
    });
    return panel;
}
#endif

QString initialOutput() {
    return QSettings().value(outputSetting,
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/FreeShip26/OpenFOAM").toString();
}
}

OpenFoamDialog::OpenFoamDialog(ModelSession* session, QWidget* parent, bool embedded, QMenu* menu)
    : QDialog(parent), session_(session), document_(session ? session->model()->documentId : QString{}) {
    setObjectName("OpenFoamDialog");
    if (embedded) setWindowFlags(Qt::Widget);
    setAttribute(Qt::WA_DeleteOnClose);
    bindUiText(this, "windowTitle", "OpenFOAM");
    if (!embedded) setStudioWindowIcon(this, "Resistance");
    resize(1240, 800);
    setMinimumSize(610, 535);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(12,8,12,6);
    outer->setSpacing(6);
    pages_ = new QTabWidget(this);
    pages_->setObjectName("OpenFoamPages");
    outer->addWidget(pages_, 1);
    runtime_=new QLineEdit(initialRuntime(),this);
    runtime_->setObjectName("OpenFoamRuntime");
    runtime_->hide();
#if defined(Q_OS_WIN) || (defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64))
    outer->insertWidget(0,componentPanel(runtime_));
#endif
    if (session_) buildParameters();

    flow_ = new OpenFoamView(pages_);
    flow_->setObjectName("OpenFoamFlow");
    addPage(flow_, "流场");

    sampling_ = new QWidget(pages_);
    sampling_->setObjectName("OpenFoamSampling");
    auto* splitSampling = new QHBoxLayout(sampling_);
    splitSampling->setContentsMargins(8, 6, 8, 8);
    splitSampling->setSpacing(16);
    auto* samplingScroll = new QScrollArea(sampling_);
    samplingScroll->setWidgetResizable(true);
    samplingScroll->setFrameShape(QFrame::NoFrame);
    samplingScroll->setMinimumWidth(280);
    samplingScroll->setMaximumWidth(360);
    applyStudioScrollbars(samplingScroll);
    auto* sampleInputs = new QWidget;
    samplingScroll->setWidget(sampleInputs);
    splitSampling->addWidget(samplingScroll, 0);
    auto* samplingLayout = new QVBoxLayout(sampleInputs);
    samplingLayout->setContentsMargins(0, 4, 8, 0);
    auto* samplingChoices = new QVBoxLayout;
    samplingType_ = new StudioOptionButtons(sampling_);
    samplingType_->setObjectName("OpenFoamSamplingType");
    bindUiText(samplingType_,"accessibleName","采样方式");
    addUiItem(samplingType_,"切面",0);
    addUiItem(samplingType_,"测线",1);
    sliceTime_ = new OpenFoamChoiceTable(sampling_);
    sliceTime_->setObjectName("OpenFoamSliceTime");
    samplingChoices->addWidget(samplingType_);
    samplingChoices->addWidget(sliceTime_);
    samplingLayout->addLayout(samplingChoices);
    auto* geometry = new QStackedWidget(sampling_);
    samplingLayout->addWidget(geometry);
    auto* planePanel = new QWidget(geometry);
    auto* planeLayout = new QVBoxLayout(planePanel);
    planeLayout->setContentsMargins(0, 0, 0, 0);
    sliceAxis_ = new StudioOptionButtons(planePanel);
    sliceAxis_->setObjectName("OpenFoamSliceAxis");
    bindUiText(sliceAxis_,"accessibleName","切面方向");
    planeLayout->addWidget(sliceAxis_);
    const char* axisChoices[] = {"横向切面（X）", "纵向切面（Y）", "水平切面（Z）"};
    for (int i=0; i<3; ++i) addUiItem(sliceAxis_,axisChoices[i],i);
    const auto translateSamplingChoices = [this] {
        sliceTime_->setHeading(uiText("保存时间"));
    };
    translateSamplingChoices();
    bindUiRefresh(sampling_, translateSamplingChoices);
    auto* sliceForm = new QFormLayout;
    auto* coordinateLabel = new QLabel(sampling_);
    bindUiText(coordinateLabel, "text", "切面坐标");
    sliceCoordinate_ = new QDoubleSpinBox(sampling_);
    sliceCoordinate_->setObjectName("OpenFoamSliceCoordinate");
    sliceCoordinate_->setDecimals(6);
    sliceCoordinate_->setSingleStep(0.05);
    sliceCoordinate_->setSuffix(" m");
    coordinateLabel->setBuddy(sliceCoordinate_);
    sliceForm->addRow(coordinateLabel, sliceCoordinate_);
    planeLayout->addLayout(sliceForm);
    geometry->addWidget(planePanel);
    auto* linePanel = new QWidget(geometry);
    auto* lineGrid = new QGridLayout(linePanel);
    lineGrid->setContentsMargins(0, 0, 0, 0);
    lineGrid->setProperty("studio_numeric_compact",true);
    auto* startLabel = new QLabel(linePanel);
    auto* endLabel = new QLabel(linePanel);
    bindUiText(startLabel, "text", "测线起点");
    bindUiText(endLabel, "text", "测线终点");
    lineGrid->addWidget(startLabel, 0, 1);
    lineGrid->addWidget(endLabel, 0, 2);
    for (int axis=0; axis<3; ++axis) {
        const auto name = QString(QChar('X'+axis));
        lineGrid->addWidget(new QLabel(name + " (m)", linePanel), axis+1, 0);
        for (auto** row : {&lineStart_[axis], &lineEnd_[axis]}) {
            const bool start = row == &lineStart_[axis];
            auto* spin = new QDoubleSpinBox(linePanel);
            spin->setObjectName((start ? "OpenFoamLineStart" : "OpenFoamLineEnd") + name);
            spin->setRange(-1000000., 1000000.);
            spin->setDecimals(6);
            spin->setSingleStep(0.05);
            const auto translateCoordinate = [spin, name, start] {
                spin->setAccessibleName(QString(uiText(start ? "测线起点" : "测线终点")) + " " + name);
            };
            translateCoordinate();
            bindUiRefresh(spin, translateCoordinate);
            *row = spin;
            spin->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            lineGrid->addWidget(spin, axis+1, start ? 1 : 2);
        }
    }
    lineGrid->setColumnStretch(1, 1);
    lineGrid->setColumnStretch(2, 1);
    lineGrid->setRowStretch(5, 1);
    auto* samplesLabel = new QLabel(linePanel);
    bindUiText(samplesLabel, "text", "采样点数");
    lineSamples_ = new QSpinBox(linePanel);
    lineSamples_->setObjectName("OpenFoamLineSamples");
    lineSamples_->setRange(2, 2001);
    lineSamples_->setValue(101);
    samplesLabel->setBuddy(lineSamples_);
    lineGrid->addWidget(samplesLabel, 4, 0, 1, 2, Qt::AlignLeft);
    lineGrid->addWidget(lineSamples_, 4, 2);
    geometry->addWidget(linePanel);
    sampleSlice_ = new QPushButton(sampling_);
    sampleSlice_->setObjectName("OpenFoamSampleSlice");
    sampleSlice_->setAutoDefault(false);
    sampleResults_ = new QStackedWidget(sampling_);
    splitSampling->addWidget(sampleResults_, 1);
    sampledSlice_ = new OpenFoamView(sampleResults_,false,true);
    sampledSlice_->setObjectName("OpenFoamSampledSlice");
    sampleResults_->addWidget(sampledSlice_);

    auto* lineResultPage = new QWidget(sampleResults_);
    auto* lineResultLayout = new QVBoxLayout(lineResultPage);
    lineResultLayout->setContentsMargins(0, 4, 0, 0);
    auto* lineResultHeader = new QHBoxLayout;
    sampledLineMetric_ = new OpenFoamChoiceTable(lineResultPage);
    sampledLineMetric_->setObjectName("OpenFoamSampledLineMetric");
    sampledLineMetric_->setFixedWidth(155);
    lineResultHeader->addWidget(sampledLineMetric_,0,Qt::AlignTop);
    sampledLineSummary_=new QLabel(lineResultPage);
    sampledLineSummary_->setWordWrap(true);
    lineResultHeader->addWidget(sampledLineSummary_,1,Qt::AlignTop);
    sampledLineExport_ = new QPushButton(lineResultPage);
    sampledLineExport_->setObjectName("OpenFoamExportSampledLine");
    sampledLineExport_->setAutoDefault(false);
    const auto translateLineExport=[this]{
        setStudioFormatButton(sampledLineExport_,"CSV",uiText("导出测线 CSV"));
    };
    translateLineExport();
    bindUiRefresh(sampledLineExport_,translateLineExport);
    lineResultHeader->addWidget(sampledLineExport_,0,Qt::AlignTop);
    lineResultLayout->addLayout(lineResultHeader);
    sampledLinePlot_ = new CalculationPlot(lineResultPage);
    sampledLinePlot_->setObjectName("OpenFoamSampledLinePlot");
    lineResultLayout->addWidget(sampledLinePlot_,1);
    sampledLineEmpty_ = new QLabel(lineResultPage);
    bindUiText(sampledLineEmpty_,"text","采样后显示测线曲线。");
    sampledLineEmpty_->setAlignment(Qt::AlignCenter);
    sampledLineEmpty_->setWordWrap(true);
    lineResultLayout->addWidget(sampledLineEmpty_,1);
    sampleResults_->addWidget(lineResultPage);
    connect(sampledLineMetric_,&QTableWidget::currentCellChanged,this,&OpenFoamDialog::refreshLineSample);
    connect(sampledLineExport_,&QPushButton::clicked,this,&OpenFoamDialog::exportLineSample);

    const auto updateSamplingType = [this, geometry] {
        const int type = samplingType_->currentData().toInt();
        geometry->setCurrentIndex(type);
        sampleResults_->setCurrentIndex(type);
        sampleSlice_->setText(uiText(type==1 ? "采样测线" : "采样切面"));
    };
    connect(samplingType_, &QComboBox::currentIndexChanged, this, updateSamplingType);
    updateSamplingType();
    bindUiRefresh(sampling_, updateSamplingType);
    auto* samplingActions = new QHBoxLayout;
    samplingActions->addWidget(sampleSlice_);
    sampleStop_ = new QPushButton(sampling_);
    sampleStop_->setObjectName("OpenFoamStopSampling");
    bindUiText(sampleStop_, "text", "停止计算");
    sampleStop_->setAutoDefault(false);
    samplingActions->addWidget(sampleStop_);
    samplingActions->addStretch();
    samplingLayout->addLayout(samplingActions);
    samplingLayout->addStretch(1);
    configureStudioNumericForms(sampling_);
    connect(sliceAxis_, &QComboBox::currentIndexChanged, this, &OpenFoamDialog::refreshSliceCoordinate);
    connect(sliceTime_, &QTableWidget::currentCellChanged, this, &OpenFoamDialog::refreshActions);
    connect(sampleSlice_, &QPushButton::clicked, this, &OpenFoamDialog::startSampling);
    connect(sampleStop_, &QPushButton::clicked, this, &OpenFoamDialog::stop);
    addPage(sampling_, "采样");
    meshPage_=new QWidget(pages_);
    meshPage_->setObjectName("OpenFoamMesh");
    auto* meshLayout=new QVBoxLayout(meshPage_);
    meshLayout->setContentsMargins(0,0,0,0);
    meshView_=new OpenFoamView(meshPage_,true);
    meshLayout->addWidget(meshView_);
    addPage(meshPage_,"网格");

    auto* curvePage = new QWidget(pages_);
    curvePage->setObjectName("OpenFoamCurve");
    auto* curveLayout = new QVBoxLayout(curvePage);
    auto* curveActions = new QHBoxLayout;
    metric_=new OpenFoamChoiceTable(curvePage);
    metric_->setObjectName("OpenFoamMetric");
    metric_->setFixedWidth(195);
    curveActions->addStretch(1);
    compare_=studioFolderButton(uiText("添加对照工况"));
    compare_->setObjectName("OpenFoamCompareCase");
    bindUiText(compare_,"text","添加对照工况");
    compare_->setAutoDefault(false);
    curveActions->addWidget(compare_);
    saveCurve_=new QPushButton("CSV",curvePage);
    saveCurve_->setObjectName("OpenFoamExportCsv");
    saveCurve_->setAutoDefault(false);
    bindUiText(saveCurve_,"toolTip","导出当前曲线 CSV");
    curveActions->addWidget(saveCurve_);
    curveLayout->addLayout(curveActions);
    timeWindow_=new QWidget(curvePage);
    auto* window=new QHBoxLayout(timeWindow_);
    window->setContentsMargins(0, 0, 0, 0);
    const auto number=[&](const char* caption,const char* name,const char* unit,double max) {
        auto* label=new QLabel(curvePage);
        bindUiText(label,"text",caption);
        auto* value=new QDoubleSpinBox(curvePage);
        value->setObjectName(name);
        value->setDecimals(4);
        value->setRange(0,max);
        value->setSuffix(unit);
        value->setKeyboardTracking(false);
        label->setBuddy(value);
        window->addWidget(label);
        window->addWidget(value);
        return value;
    };
    windowStart_=number("统计起点","OpenFoamWindowStart"," s",86400);
    windowEnd_=number("终点","OpenFoamWindowEnd"," s",86400);
    window->addStretch(1);
    curveLayout->addWidget(timeWindow_);
    auto* area=new QHBoxLayout;
    referenceAreaLabel_=new QLabel(curvePage);
    auto* areaLabel=referenceAreaLabel_;
    bindUiText(areaLabel,"text","系数参考面积");
    referenceArea_=new QDoubleSpinBox(curvePage);
    referenceArea_->setObjectName("OpenFoamReferenceArea");
    referenceArea_->setRange(0,1e8);
    referenceArea_->setDecimals(4);
    referenceArea_->setSuffix(" m²");
    referenceArea_->setKeyboardTracking(false);
    areaLabel->setBuddy(referenceArea_);
    bindUiText(referenceArea_,"toolTip","输入参考面积以计算纵向力系数。");
    area->addWidget(areaLabel);
    area->addWidget(referenceArea_);
    area->addStretch(1);
    curveLayout->addLayout(area);
    curveEmpty_ = new QLabel(curvePage);
    bindUiText(curveEmpty_, "text", "计算完成后显示纵向力曲线。");
    curveEmpty_->setAlignment(Qt::AlignCenter);
    curveEmpty_->setWordWrap(true);
    plot_ = new CalculationPlot(curvePage);
    plot_->setObjectName("OpenFoamPlot");
    plot_->setMinimumHeight(205);
    auto* graph=new QHBoxLayout;
    graph->addWidget(metric_,0,Qt::AlignTop);
    graph->addWidget(curveEmpty_,1);
    graph->addWidget(plot_,1);
    curveLayout->addLayout(graph,1);
    statistics_=new QTableWidget(curvePage);
    statistics_->setObjectName("OpenFoamWindowStatistics");
    statistics_->setColumnCount(4);
    configureStudioResultTable(statistics_);
    statistics_->setWordWrap(false);
    statistics_->setFixedHeight(92);
    curveLayout->addWidget(statistics_);
    configureStudioNumericForms(curvePage);
    addPage(curvePage, "曲线");

    report_ = new QTableWidget(pages_);
    report_->setObjectName("OpenFoamReport");
    report_->setColumnCount(3);
    configureStudioResultTable(report_);
    addPage(report_, "报告");

    auto* logPage = new QWidget(pages_);
    logPage->setObjectName("OpenFoamLogPage");
    auto* logLayout = new QHBoxLayout(logPage);
    logs_ = new OpenFoamChoiceTable(logPage);
    logs_->setObjectName("OpenFoamLogSelector");
    logs_->setFixedWidth(220);
    logLayout->addWidget(logs_);
    log_ = new QPlainTextEdit(logPage);
    log_->setObjectName("OpenFoamLog");
    log_->setReadOnly(true);
    log_->setLineWrapMode(QPlainTextEdit::NoWrap);
    applyStudioScrollbars(log_);
    logLayout->addWidget(log_, 1);
    addPage(logPage, "日志");
    pages_->tabBar()->moveTab(pages_->indexOf(meshPage_), session_ ? 1 : 0);
    studio_motion::installTabs(pages_);

    feedback_ = new StudioMessage(StudioMessageRole::Feedback);
    feedback_->setObjectName("OpenFoamStatus");
    outer->addWidget(new StudioMessageSlot(feedback_, 2, 12));
    if (menu) {
        auto* actions = new QHBoxLayout;
        auto* button=studio_motion::toolButton(this);
        button->setObjectName("OpenFoamCaseMenuButton");
        button->setIcon(studioIcon("Menu"));
        bindUiText(button,"accessibleName","菜单");
        bindUiText(button,"toolTip","菜单");
        menu->setParent(button,Qt::Popup);
        button->setMenu(menu);
        button->setPopupMode(QToolButton::InstantPopup);
        studio_motion::installMenu(menu);
        actions->addWidget(button);
        actions->addStretch();
        outer->insertLayout(0,actions);
    }
    connect(compare_,&QPushButton::clicked,this,[this] {
        const auto folder=studioChooseDirectory(this,uiText("添加对照工况"),QFileInfo(casePath_).absolutePath());
        if (!folder.isEmpty()&&!compareCase(folder))
            feedback_->setMessage(uiText("该目录没有可读取的对照结果。"),StudioMessageRole::Warning);
    });
    connect(metric_,&QTableWidget::currentCellChanged,this,&OpenFoamDialog::refreshCurves);
    for (auto* value:{windowStart_,windowEnd_,referenceArea_})
        connect(value,&QDoubleSpinBox::valueChanged,this,&OpenFoamDialog::refreshCurves);
    connect(saveCurve_,&QPushButton::clicked,this,&OpenFoamDialog::exportCurve);
    connect(logs_, &QTableWidget::currentCellChanged, this, [this] { readLog(); });
    connect(pages_, &QTabWidget::currentChanged, this, [this] { readLog(); });
    if (session_) {
        connect(layers_, &QListWidget::itemChanged, this, [this] { refreshActions(); });

        connect(output_, &QLineEdit::textChanged, this, [this] { refreshActions(); });
        populateLayers(*session_->model());
    }
    connect(runtime_, &QLineEdit::textChanged, this, [this] {
        if (!run_ && runtimeAvailable(runtimePath()) && status_.isEmpty()) feedback_->clear();
        refreshActions();
    });
    poll_ = new QTimer(this);
    poll_->setInterval(100);
    connect(poll_, &QTimer::timeout, this, &OpenFoamDialog::readProgress);
    poll_->start();
    bindUiRefresh(this, [this] { translate(); });
    translate();
}

void OpenFoamDialog::addPage(QWidget* page, const char* title) {
    pages_->addTab(page, uiText(title));
    bindUiRefresh(page, [this, page, title] { pages_->setTabText(pages_->indexOf(page), uiText(title)); });
}

void OpenFoamDialog::buildParameters() {
    parameterContent_ = new QStackedWidget(pages_);
    auto* settingsPage = new QScrollArea(parameterContent_);
    settingsPage->setObjectName("OpenFoamSettingsScroll");
    settingsPage->setWidgetResizable(true);
    settingsPage->setFrameShape(QFrame::NoFrame);
    applyStudioScrollbars(settingsPage);
    parameters_ = new QWidget;
    settingsPage->setWidget(parameters_);
    parameterContent_->addWidget(settingsPage);
    runningPreview_ = new QWidget(parameterContent_);
    auto* previewLayout = new QVBoxLayout(runningPreview_);
    previewLayout->setContentsMargins(0,0,0,6);
    parameterContent_->addWidget(runningPreview_);
    addPage(parameterContent_, "参数表");
    auto* parameterLayout = new QVBoxLayout(parameters_);
    auto* parameterScrollBar = settingsPage->verticalScrollBar();
    const auto keepParameterWidth = [parameterLayout, parameterScrollBar](int minimum, int maximum) {
        // Reserve the scrollbar width when shorter parameter groups fit without scrolling.
        const int gutter = minimum == maximum ? parameterScrollBar->sizeHint().width() : 0;
        parameterLayout->setContentsMargins(16, 12, 16 + gutter, 12);
    };
    keepParameterWidth(parameterScrollBar->minimum(), parameterScrollBar->maximum());
    connect(parameterScrollBar, &QScrollBar::rangeChanged, parameters_, keepParameterWidth);
    parameterLayout->setSpacing(16);
    const auto section = [](QBoxLayout* container, const char* title, bool expandFields = false) {
        auto* group = new QWidget;
        group->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
        auto* content = new QVBoxLayout(group);
        content->setContentsMargins(0,0,0,0);
        content->setSpacing(6);
        auto* heading = new QLabel(group);
        heading->setObjectName(QStringLiteral("OpenFoamSectionHeading"));
        auto font=heading->font();
        font.setWeight(QFont::DemiBold);
        heading->setFont(font);
        bindUiText(heading,"text",title);
        content->addWidget(heading);
        auto* fields = new QFormLayout;
        fields->setVerticalSpacing(6);
        fields->setHorizontalSpacing(12);
        fields->setFormAlignment(Qt::AlignTop|Qt::AlignLeft);
        fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
        fields->setFieldGrowthPolicy(expandFields ? QFormLayout::AllNonFixedFieldsGrow : QFormLayout::FieldsStayAtSizeHint);
        content->addLayout(fields);
        content->addStretch();
        container->addWidget(group);
        return fields;
    };
    auto* form = section(parameterLayout,"工况目录",true);
    parameterSections_[0] = form->parentWidget();
    const auto addRow = [&form](const char* text, QWidget* field) {
        auto* label = new QLabel;
        bindUiText(label, "text", text);
        label->setBuddy(field);
        form->addRow(label, field);
    };
    const auto pathRow = [this, &addRow](const char* title, const char* object, const QString& initial) {
        auto* row = new QWidget(parameters_);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* field = new QLineEdit(QDir::toNativeSeparators(initial), row);
        field->setObjectName(object);
        bindUiText(field, "accessibleName", title);
        field->setProperty("ui_user_text", true);
        field->setToolTip(field->text());
        connect(field, &QLineEdit::textChanged, field, &QLineEdit::setToolTip);
        auto* browse = studioFolderButton(uiText("选择目录"));
        bindUiText(browse, "text", "选择目录");
        layout->addWidget(field, 1);
        layout->addWidget(browse);
        addRow(title, row);
        connect(browse, &QPushButton::clicked, this, [this, field, title] {
            const auto path = studioChooseDirectory(this, uiText(title), field->text().trimmed());
            if (!path.isEmpty()) field->setText(QDir::toNativeSeparators(path));
        });
        return field;
    };
    output_ = pathRow("工况输出目录", "OpenFoamOutput", initialOutput());
    auto* columns = new ParameterColumns(parameters_);
    parameterLayout->addWidget(columns);
    parameterLayout->addStretch(1);
    auto* caseColumn = new QWidget(columns);
    auto* caseLayout = new QVBoxLayout(caseColumn);
    caseLayout->setContentsMargins(0,0,0,0);
    caseLayout->setSpacing(16);
    auto* controlsColumn = new QWidget(columns);
    auto* controlsLayout = new QVBoxLayout(controlsColumn);
    controlsLayout->setContentsMargins(0,0,0,0);
    controlsLayout->setSpacing(16);
    columns->columns->addWidget(caseColumn,1);
    columns->columns->addWidget(controlsColumn,1);
    form = conditionForm_ = section(caseLayout,"船体与工况");
    parameterSections_[1] = form->parentWidget();
    layers_ = new QListWidget(parameters_);
    layers_->setObjectName("OpenFoamLayers");
    bindUiText(layers_, "accessibleName", "船体图层");
    layers_->setSelectionMode(QAbstractItemView::NoSelection);
    applyStudioScrollbars(layers_);
    auto* layerHeading = new QLabel(parameters_);
    layerHeading->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    layers_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    bindUiText(layerHeading,"text","船体图层");
    layerHeading->setBuddy(layers_);
    form->addRow(layerHeading);
    form->addRow(layers_);

    const auto numberBox = [&](const char* object, const QString& unit, double value,
                               double minimum, double maximum, double increment, int decimals) {
        auto* spin = new QDoubleSpinBox(parameters_);
        spin->setObjectName(object);
        spin->setDecimals(decimals);
        spin->setRange(minimum, maximum);
        spin->setSingleStep(increment);
        spin->setSuffix(unit.isEmpty() ? QString{} : " " + unit);
        spin->setValue(value);
        spin->setKeyboardTracking(false);
        return spin;
    };
    const auto addNumber = [&](const char* title, const char* object, const QString& unit,
                               double value, double minimum, double maximum, double increment, int decimals=6) {
        auto* spin = numberBox(object, unit, value, minimum, maximum, increment, decimals);
        addRow(title, spin);
        return spin;
    };
    const fs::OpenFoamRequest defaults;
    using Choice = std::pair<const char*, const char*>;
    const auto addOptionButtons = [&](const char* object, const char* label, QList<Choice> choices) {
        auto* buttons = new StudioOptionButtons(parameters_);
        buttons->setObjectName(object);
        bindUiText(buttons, "accessibleName", label);
        for (const auto& [caption, value] : choices) addUiItem(buttons, caption, QString(value));
        addRow(label, buttons);
        return buttons;
    };
    auto* solverHeading=new QLabel(parameters_);
    bindUiText(solverHeading,"text","求解方式");
    form->addRow(solverHeading);
    auto* methods=new StudioOptionButtons(parameters_);
    methods->setObjectName("OpenFoamSolver");
    methods->setIconSize({22,22});
    bindUiText(methods,"accessibleName","求解方式");
    solverHeading->setBuddy(methods);
    const auto method=[methods](const char* caption,const char* value,const char* details){
        const int i=methods->count();
        addUiItem(methods,caption,QString(value));
        methods->setItemIcon(i,studioIcon("FoamSolver"+QString::number(i)));
        bindUiText(methods->option(i),"accessibleDescription",details);
    };
    method("自由液面","incompressibleVoF","自由液面（固定船体）");
    method("完全浸没","incompressibleFluid","单相不可压缩（完全浸没的固定船体）");
    method("静水运动","stillWaterMotion","静水自由升沉与纵倾");
    method("规则波运动","regularWaveMotion","规则波自由升沉与纵倾");
    method("桨盘 · 固定船体","propellerDisk","桨盘推进（固定船体）");
#ifdef Q_OS_WIN
    method("桨盘 · 自由运动","propellerDiskMotion","桨盘推进（自由升沉与纵倾）");
#endif
    // QFormLayout can allocate only the unwrapped size hint of a spanning field.
    // Reserve the actual button rows on resize and after a language change.
    auto* flow=static_cast<StudioFlowLayout*>(methods->option(0)->parentWidget()->layout());
    flow->onLayout=[methods]{
        const int height=methods->heightForWidth(methods->width());
        if(height>0&&methods->minimumHeight()!=height)methods->setMinimumHeight(height);
    };
    solver_=methods;
    form->addRow(methods);
    density_ = addNumber("流体密度", "OpenFoamFluidDensity", "kg/m³", defaults.fluidDensity, 0.001, 1e6, 1, 3);
    const auto model = session_->model();
    const auto unit = modelingLengthUnit(model->units);
    draftScale_ = unit.scale / (model->units == "imperial" ? 0.3048 : 1.);
    speed_ = addNumber("航速", "OpenFoamSpeed", "m/s", 5, 0.000001, 1000, 0.1);
    incidence_ = addNumber("攻角", "OpenFoamIncidence", "°", defaults.incidenceDegrees,
                           -fs::openFoamMaxIncidenceDegrees, fs::openFoamMaxIncidenceDegrees, 1, 2);
    bindUiText(incidence_, "toolTip", "正攻角使模型绕 +Z 轴转动，来流沿算例 −X 轴。");
    draft_ = addNumber("吃水", "OpenFoamDraft", unit.symbol, unit.display(model->draft), 0, 10000 * draftScale_, unit.display(0.1));
    mass_ = addNumber("船体质量", "OpenFoamHullMass", "kg", 0, 0, 1e12, 1, 3);
    centreOfMassRow_ = new QWidget(parameters_);
    auto* centreLayout = new QHBoxLayout(centreOfMassRow_);
    centreLayout->setContentsMargins(0,0,0,0);
    constexpr const char* axes[] = {"X", "Y", "Z"};
    constexpr const char* names[] = {"OpenFoamCentreOfMassX", "OpenFoamCentreOfMassY", "OpenFoamCentreOfMassZ"};
    for (size_t i=0; i<centreOfMass_.size(); ++i) {
        auto* coordinate = centreOfMass_[i] = numberBox(names[i], "m", 0, -100000, 100000, 0.1, 4);
        auto* axis = new QLabel(axes[i], centreOfMassRow_);
        axis->setBuddy(coordinate);
        centreLayout->addWidget(axis);
        centreLayout->addWidget(coordinate, 1);
        bindUiText(coordinate, "toolTip", "使用船模坐标系，单位为米。Z 向上为正。");
    }
    addRow("重心坐标", centreOfMassRow_);
    pitchInertia_ = addNumber("纵倾转动惯量", "OpenFoamPitchInertia", "kg·m²", 0, 0, 1e18, 1, 4);
    bindUiText(pitchInertia_, "toolTip", "绕通过重心且平行于模型 Y 轴的转动惯量。");
    waveHeight_ = addNumber("波高", "OpenFoamWaveHeight", "m", 0.1, 0.0001, 1000, 0.01, 4);
    waveLength_ = addNumber("波长", "OpenFoamWaveLength", "m", 5, 0.001, 10000, 0.1, 3);
    waveDirection_ = addNumber("波向", "OpenFoamWaveDirection", "°", 0, -fs::openFoamMaxWaveDirectionDegrees,
                               fs::openFoamMaxWaveDirectionDegrees, 1, 2);
    bindUiText(waveDirection_, "toolTip", "0° 为迎浪，波沿船模 −X 传播。正角度表示波偏向船模 +Y 传播。");
    propellerCentreRow_ = new QWidget(parameters_);
    auto* propellerLayout = new QHBoxLayout(propellerCentreRow_);
    propellerLayout->setContentsMargins(0,0,0,0);
    constexpr const char* propellerCoordinates[] = {"OpenFoamPropellerX", "OpenFoamPropellerY", "OpenFoamPropellerZ"};
    for (size_t i=0; i<propellerCentre_.size(); ++i) {
        auto* coordinate = propellerCentre_[i] = numberBox(propellerCoordinates[i], "m", 0, -100000, 100000, 0.1, 4);
        auto* axis = new QLabel(axes[i], propellerCentreRow_);
        axis->setBuddy(coordinate);
        propellerLayout->addWidget(axis);
        propellerLayout->addWidget(coordinate, 1);
        bindUiText(coordinate, "toolTip", "使用船模坐标系，桨盘须完全位于船艉后方和水线下方。");
    }
    addRow("桨盘中心", propellerCentreRow_);
    propellerDiameter_ = addNumber("桨径", "OpenFoamPropellerDiameter", "m", 1, 0.001, 1000, 0.1, 4);
    propellerHub_ = addNumber("毂径", "OpenFoamPropellerHub", "m", 0.2, 0, 1000, 0.01, 4);
    propellerRpmMode_ = addOptionButtons("OpenFoamPropellerRpmMode", "转速设置", {
        {"给定转速", "fixed"}, {"自动搜索平衡转速", "search"}});
    connect(propellerRpmMode_, &QComboBox::currentIndexChanged, this, [this] { refreshActions(); });
    propellerRpm_ = addNumber("桨转速", "OpenFoamPropellerRPM", "r/min", 300, 0.001, 100000, 10, 3);
    propellerMinRpm_ = addNumber("最低试算转速", "OpenFoamPropellerMinRPM", "r/min", 300, 0.001, 100000, 10, 3);
    propellerMaxRpm_ = addNumber("最高试算转速", "OpenFoamPropellerMaxRPM", "r/min", 450, 0.001, 100000, 10, 3);
    propellerCoefficientMode_ = addOptionButtons("OpenFoamPropellerCoefficientMode", "桨盘系数设置", {
        {"固定系数", "constant"}, {"敞水系数表", "table"}});
    connect(propellerCoefficientMode_, &QComboBox::currentIndexChanged, this, [this] { refreshActions(); });
    propellerKt_ = addNumber("推力系数 KT", "OpenFoamPropellerKt", "", 0.15, 0.000001, 10, 0.01, 6);
    propellerKq_ = addNumber("转矩系数 KQ", "OpenFoamPropellerKq", "", 0.02, 0, 10, 0.005, 6);
    for (auto* coefficient : {propellerKt_, propellerKq_})
        bindUiText(coefficient, "toolTip", "填写目标工况的敞水系数，试算中系数保持固定。");
    propellerCurveRow_ = new QWidget(parameters_);
    auto* coefficientLayout = new QVBoxLayout(propellerCurveRow_);
    coefficientLayout->setContentsMargins(0, 0, 0, 0);
    propellerCurve_ = new QTableWidget(2, 3, propellerCurveRow_);
    propellerCurve_->setObjectName("OpenFoamPropellerCurve");
    propellerCurve_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    propellerCurve_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    propellerCurve_->setFixedHeight(143);
    propellerCurve_->setTabKeyNavigation(true);
    applyStudioScrollbars(propellerCurve_);
    const auto translateCurve = [this] {
        propellerCurve_->setHorizontalHeaderLabels({uiText("进速比 J"), uiText("推力系数 KT"), uiText("转矩系数 KQ")});
        propellerCurve_->setAccessibleName(uiText("敞水系数表"));
    };
    translateCurve();
    bindUiRefresh(propellerCurve_, translateCurve);
    coefficientLayout->addWidget(propellerCurve_);
    auto* curveGuide = new QLabel(propellerCurveRow_);
    curveGuide->setWordWrap(true);
    bindUiText(curveGuide, "text", "输入至少两行，进速比 J 按升序排列。KT、KQ 填写原始系数。");
    coefficientLayout->addWidget(curveGuide);
    auto* coefficientActions = new QHBoxLayout;
    auto* addPoint = new QPushButton(propellerCurveRow_);
    auto* removePoint = new QPushButton(propellerCurveRow_);
    bindUiText(addPoint, "text", "添加数据行");
    bindUiText(removePoint, "text", "删除当前行");
    coefficientActions->addWidget(addPoint);
    coefficientActions->addWidget(removePoint);
    coefficientActions->addStretch();
    coefficientLayout->addLayout(coefficientActions);
    const auto refreshCurveActions = [this, addPoint, removePoint] {
        addPoint->setEnabled(propellerCurve_->rowCount() < fs::openFoamMaxPropellerCurvePoints);
        removePoint->setEnabled(propellerCurve_->rowCount() > 2 && propellerCurve_->currentRow() >= 0);
    };
    connect(addPoint, &QPushButton::clicked, this, [this, refreshCurveActions] {
        const int row = propellerCurve_->rowCount();
        propellerCurve_->insertRow(row);
        propellerCurve_->setCurrentCell(row, 0);
        propellerCurve_->scrollTo(propellerCurve_->currentIndex());
        propellerCurve_->setFocus();
        refreshCurveActions();
    });
    connect(removePoint, &QPushButton::clicked, this, [this, refreshCurveActions] {
        if (propellerCurve_->rowCount() > 2 && propellerCurve_->currentRow() >= 0)
            propellerCurve_->removeRow(propellerCurve_->currentRow());
        refreshCurveActions();
    });
    connect(propellerCurve_, &QTableWidget::currentCellChanged, this, refreshCurveActions);
    refreshCurveActions();
    form->addRow(propellerCurveRow_);
    runActions_ = new QWidget(caseColumn);
    runActions_->setObjectName("OpenFoamRunActions");
    runActionsHome_ = caseLayout;
    auto* runActionsLayout = new QHBoxLayout(runActions_);
    runActionsLayout->setContentsMargins(0,0,0,0);
    generateMesh_ = new QPushButton(runActions_);
    generateMesh_->setObjectName("OpenFoamGenerateMesh");
    generateMesh_->setAutoDefault(false);
    bindUiText(generateMesh_, "text", "生成网格");
    connect(generateMesh_, &QPushButton::clicked, this, [this] { startRun(true); });
    stop_ = new QPushButton(runActions_);
    stop_->setObjectName("OpenFoamStop");
    bindUiText(stop_, "text", "停止计算");
    stop_->setAutoDefault(false);
    connect(stop_, &QPushButton::clicked, this, &OpenFoamDialog::stop);
    start_ = new QPushButton(studioIcon("Calculate"), {}, runActions_);
    start_->setObjectName("OpenFoamStart");
    bindUiText(start_, "text", "开始计算");
    start_->setAutoDefault(false);
    setStudioStyle(start_,QStringLiteral(
        "QPushButton:enabled {background:#dcebe3;color:#173b37;border:1px solid #84aa9c;"
        "border-radius:5px;padding:4px 9px;}"
        "QPushButton:enabled:hover,QPushButton:focus {background:#cce8ff;}"
        "QPushButton:pressed {background:#e2eee7;}"));
    connect(start_, &QPushButton::clicked, this, [this] { startRun(false); });
    runActionsLayout->addWidget(generateMesh_);
    runActionsLayout->addWidget(stop_);
    runActionsLayout->addWidget(start_);
    runActionsLayout->addStretch();
    caseLayout->addWidget(runActions_);
    caseLayout->addStretch(1);
    form = section(controlsLayout,"求解控制");
    parameterSections_[2] = form->parentWidget();
    duration_ = addNumber("计算时长", "OpenFoamDuration", "s", 0.5, 0.000001, 86400, 0.1);
    step_ = addNumber("时间步长", "OpenFoamStep", "s", 0.025, 0.000001, 3600, 0.005);
    fieldInterval_ = new QSpinBox(parameters_);
    fieldInterval_->setObjectName("OpenFoamFieldInterval");
    fieldInterval_->setRange(1, std::numeric_limits<int>::max());
    fieldInterval_->setKeyboardTracking(false);
    fieldInterval_->setValue(defaults.fieldIntervalSteps);
    const auto translateInterval = [this] {
        fieldInterval_->setSuffix(QStringLiteral(" ") + (fieldInterval_->value()==1 ? uiText("步", "singleTimeStep") : uiText("步")));
        fieldInterval_->setToolTip(uiText("每隔指定的计算步数保存一帧流场。"));
    };
    translateInterval();
    bindUiRefresh(fieldInterval_, translateInterval);
    connect(fieldInterval_, &QSpinBox::valueChanged, this, translateInterval);
    const auto clearIntervalWarning = [this] {
        if (feedback_ && feedback_->text()==uiText("流场取帧间隔不能超过计算总步数。") &&
            fieldInterval_->value() <= std::round(duration_->value() / step_->value()))
            feedback_->clear();
    };
    connect(fieldInterval_, &QSpinBox::valueChanged, this, clearIntervalWarning);
    connect(step_, &QDoubleSpinBox::valueChanged, this, clearIntervalWarning);
    connect(duration_, &QDoubleSpinBox::valueChanged, this, clearIntervalWarning);
    addRow("流场取帧间隔", fieldInterval_);

    waterNu_ = addNumber("流体运动黏度", "OpenFoamWaterNu", "×10⁻⁶ m²/s",
                         defaults.waterKinematicViscosity*1e6, 0.000001, 1000, 0.01, 9);
    flowModel_ = addOptionButtons("OpenFoamFlowModel", "流动模型", {{"层流", "laminar"}, {"k–ω SST 湍流", "kOmegaSST"}});
    turbulentK_ = addNumber("入口湍动能 k", "OpenFoamTurbulenceK", "m²/s²",
                            defaults.turbulentKineticEnergy, 1e-9, 1e6, 1e-5, 9);
    turbulentOmega_ = addNumber("入口比耗散率 ω", "OpenFoamTurbulenceOmega", "s⁻¹",
                                defaults.specificDissipationRate, 1e-6, 1e6, 0.1);
    turbulentNu_ = addNumber("入口湍流运动黏度", "OpenFoamTurbulenceNut", "×10⁻⁶ m²/s",
                             defaults.turbulentKinematicViscosity*1e6, 1e-6, 1e6, 0.01);
    controlsLayout->addStretch(1);
    connect(solver_, &QComboBox::currentIndexChanged, this, &OpenFoamDialog::refreshActions);
    connect(flowModel_, &QComboBox::currentIndexChanged, this, &OpenFoamDialog::refreshActions);
    configureStudioNumericForms(parameters_);
}

OpenFoamDialog::~OpenFoamDialog() = default;

bool OpenFoamDialog::running() const { return run_ && !run_->isFinished(); }

void OpenFoamDialog::showCaseOpenWarning() {
    feedback_->setMessage(uiText("该目录没有可读取的 OpenFOAM 结果。"),StudioMessageRole::Warning);
}

QString OpenFoamDialog::runtimePath() const {
    return QDir::fromNativeSeparators(runtime_ ? runtime_->text().trimmed() : initialRuntime().trimmed());
}

QString OpenFoamDialog::outputPath() const {
    return QDir::fromNativeSeparators(output_ ? output_->text().trimmed() : initialOutput().trimmed());
}

void OpenFoamDialog::populateLayers(const fs::ModelSnapshot& model) {
    QHash<fs::EntityId, bool> previous;
    for (int row=0; row<layers_->count(); ++row) {
        auto* item = layers_->item(row);
        previous.insert(item->data(Qt::UserRole).toULongLong(), item->checkState() == Qt::Checked);
    }
    const QSignalBlocker blocker(layers_);
    layers_->clear();
    QSet<fs::EntityId> surface;
    for (const auto& face : model.faces) surface.insert(face.layer);
    for (const auto& layer : model.layers) {
        if (!surface.contains(layer.id)) continue;
        auto* item = new QListWidgetItem(layer.name, layers_);
        item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(layer.id));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(previous.value(layer.id, layer.visible && layer.useInHydrostatics) ? Qt::Checked : Qt::Unchecked);
    }
    if (previous.isEmpty() && layers_->count() == 1) layers_->item(0)->setCheckState(Qt::Checked);
    const auto rowHeight = qMax(layers_->sizeHintForRow(0),layers_->fontMetrics().lineSpacing()+8);
    layers_->setFixedHeight(rowHeight*qBound(1,layers_->count(),4)+2*layers_->frameWidth()+8);
    revision_ = model.revision;
}

void OpenFoamDialog::refreshParameters(bool busy) {
    for (auto* section : parameterSections_) section->setEnabled(!busy);
    const bool turbulent = flowModel_->currentData().toString() == "kOmegaSST";
    for (auto* spin : {turbulentK_, turbulentOmega_, turbulentNu_}) spin->setEnabled(!busy && turbulent);
    const auto solver = solver_->currentData().toString();
    const bool single = solver == "incompressibleFluid";
    const bool waves = solver == "regularWaveMotion";
    const bool movingDisk = solver == "propellerDiskMotion";
    const bool motion = waves || movingDisk || solver == "stillWaterMotion";
    for (auto* spin : {waveHeight_, waveLength_, waveDirection_}) conditionForm_->setRowVisible(spin, waves);
    const bool propeller = movingDisk || solver == "propellerDisk";
    conditionForm_->setRowVisible(propellerCentreRow_, propeller);
    const bool searchRpm = !movingDisk && propellerRpmMode_->currentData() == QStringLiteral("search");
    conditionForm_->setRowVisible(propellerRpmMode_, propeller && !movingDisk);
    conditionForm_->setRowVisible(propellerRpm_, propeller && !searchRpm);
    for (auto* spin : {propellerMinRpm_, propellerMaxRpm_})
        conditionForm_->setRowVisible(spin, propeller && searchRpm);
    const bool curve = propellerCoefficientMode_->currentData() == QStringLiteral("table");
    conditionForm_->setRowVisible(propellerDiameter_, propeller);
    conditionForm_->setRowVisible(propellerHub_, propeller);
    conditionForm_->setRowVisible(propellerCoefficientMode_, propeller);
    conditionForm_->setRowVisible(propellerCurveRow_, propeller && curve);
    for (auto* spin : {propellerKt_, propellerKq_})
        conditionForm_->setRowVisible(spin, propeller && !curve);
    conditionForm_->setRowVisible(speed_, !motion || movingDisk);
    conditionForm_->setRowVisible(mass_, motion);
    conditionForm_->setRowVisible(centreOfMassRow_, motion);
    conditionForm_->setRowVisible(pitchInertia_, motion);
    conditionForm_->setRowVisible(draft_, !single);
    conditionForm_->setRowVisible(density_, single);
    conditionForm_->setRowVisible(incidence_, single);
    draft_->setEnabled(!busy && !single);
    density_->setEnabled(!busy && single);
    incidence_->setEnabled(!busy && single);
    fieldInterval_->setEnabled(!busy);
    bool selected = false;
    for (int row=0; row<layers_->count(); ++row)
        selected |= layers_->item(row)->checkState() == Qt::Checked;
    const auto model = session_->model();
    const bool canStart = !busy && session_->ready() && !session_->busy() && model &&
                       model->documentId == document_ && !model->isCachedPreview() && selected &&
                       !runtime_->text().trimmed().isEmpty() && !output_->text().trimmed().isEmpty();
    start_->setEnabled(canStart);
    generateMesh_->setEnabled(canStart);
}

void OpenFoamDialog::refreshActions() {
    const bool busy = bool(run_);
    if (session_) refreshParameters(busy);
    if (stop_) stop_->setEnabled(busy && !samplingRun_ && !stopping_);
    sampleStop_->setEnabled(busy && samplingRun_ && !stopping_);
    const auto setTab=[&](QWidget* page,bool enabled){
        const int index=pages_->indexOf(page);
        if (pages_->isTabEnabled(index)!=enabled) pages_->setTabEnabled(index,enabled);
    };
    const bool computing=busy && !samplingRun_;
    const bool completed=!computing && status_["state"]=="completed";
    const auto fields=status_["flow_fields"].toObject();
    const auto mesh=status_["mesh_preview"].toObject();
    setTab(meshPage_, !computing && !mesh["surfaces"].toObject().isEmpty());
    setTab(flow_, completed && (!fields["surfaces"].toObject().isEmpty()||!fields["frames"].toArray().isEmpty()));
    setTab(plot_->parentWidget(), completed && std::any_of(series_.cbegin(),series_.cend(),[](const auto& group){return !group.isEmpty();}));
    setTab(report_, completed);
    setTab(log_->parentWidget(),!computing && logs_->rowCount()>0);
    setTab(sampling_, !computing && (sliceTime_->rowCount()>0 || !lineResultPath_.isEmpty() ||
                                    sampledSlice_->property("openfoam_sample_ready").toBool()));

    sampleSlice_->setEnabled(!busy && sliceTime_->currentRow()>=0 &&
                             !runtimePath().isEmpty() && !outputPath().isEmpty());
}

void OpenFoamDialog::startRun(bool meshOnly) {
    if (!session_ || run_ || !session_->ready() || session_->busy() || session_->model()->documentId != document_) return;
    if (session_->model()->revision != revision_) {
        populateLayers(*session_->model());
        feedback_->setMessage(uiText("船模已更新，请核对图层后再计算。"), StudioMessageRole::Warning);
        return;
    }
    for (auto* spin : {speed_, draft_, duration_, step_, density_, incidence_, waterNu_, turbulentK_, turbulentOmega_, turbulentNu_,
                       mass_, pitchInertia_, waveHeight_, waveLength_, waveDirection_}) spin->interpretText();
    fieldInterval_->interpretText();
    for (auto* coordinate : centreOfMass_) coordinate->interpretText();
    for (auto* coordinate : propellerCentre_) coordinate->interpretText();
    for (auto* spin : {propellerDiameter_, propellerHub_, propellerRpm_, propellerMinRpm_, propellerMaxRpm_,
                       propellerKt_, propellerKq_}) spin->interpretText();
    fs::OpenFoamRequest input;
    input.installationDirectory = QDir::fromNativeSeparators(runtime_->text().trimmed());
    input.outputDirectory = QDir::fromNativeSeparators(output_->text().trimmed());
    if (!runtimeAvailable(input.installationDirectory)) {
        feedback_->setMessage(uiText("请先安装 OpenFOAM 14 仿真组件。"), StudioMessageRole::Warning);
        return;
    }
    if (!QDir::isAbsolutePath(input.outputDirectory) || !QDir().mkpath(input.outputDirectory)) {
        feedback_->setMessage(uiText("无法创建工况目录，请选择可写入的位置。"), StudioMessageRole::Warning);
        output_->setFocus();
        return;
    }
    const auto solver = solver_->currentData().toString();
    input.singlePhase = solver == "incompressibleFluid";
    input.fluidDensity = density_->value();
    if (input.singlePhase) input.incidenceDegrees = incidence_->value();
    if (!input.singlePhase && draft_->value() <= 0) {
        feedback_->setMessage(uiText("吃水必须大于零。"), StudioMessageRole::Warning);
        return;
    }
    if (!meshOnly && step_->value() > duration_->value()) {
        feedback_->setMessage(uiText("时间步长不得超过计算时长。"), StudioMessageRole::Warning);
        return;
    }
    if (!meshOnly) {
        input.fieldIntervalSteps = fieldInterval_->value();
        if (input.fieldIntervalSteps > std::round(duration_->value() / step_->value())) {
            feedback_->setMessage(uiText("流场取帧间隔不能超过计算总步数。"), StudioMessageRole::Warning);
            fieldInterval_->setFocus();
            return;
        }
    }
    input.meshOnly = meshOnly;
    const bool waves = solver == "regularWaveMotion";
    const bool movingDisk = solver == "propellerDiskMotion";
    const bool motion = waves || movingDisk || solver == "stillWaterMotion";
    if (waves) {
        if (waveHeight_->value() > waveLength_->value() / 7) {
            feedback_->setMessage(uiText("规则波波高不能超过波长的七分之一。"), StudioMessageRole::Warning);
            waveHeight_->setFocus();
            return;
        }
        input.regularWave = fs::OpenFoamRegularWave{waveHeight_->value(), waveLength_->value(), waveDirection_->value()};
    }
    if (movingDisk || solver == "propellerDisk") {
        if (propellerHub_->value() >= propellerDiameter_->value()) {
            feedback_->setMessage(uiText("毂径必须小于桨径。"), StudioMessageRole::Warning);
            propellerHub_->setFocus();
            return;
        }
        const bool searchRpm = !meshOnly && !movingDisk && propellerRpmMode_->currentData() == QStringLiteral("search");
        if (searchRpm) {
            if (propellerMinRpm_->value() >= propellerMaxRpm_->value()) {
                feedback_->setMessage(uiText("最低试算转速必须小于最高试算转速。"), StudioMessageRole::Warning);
                propellerMaxRpm_->setFocus();
                return;
            }
            input.propellerRpmSearch = fs::OpenFoamRpmRange{propellerMinRpm_->value(), propellerMaxRpm_->value()};
        }
        input.propellerDisk = fs::OpenFoamPropellerDisk{
            {propellerCentre_[0]->value(), propellerCentre_[1]->value(), propellerCentre_[2]->value()},
            propellerDiameter_->value(), propellerHub_->value(), searchRpm ? propellerMinRpm_->value() : propellerRpm_->value(),
            propellerKt_->value(), propellerKq_->value(), std::nullopt};
        if (!meshOnly && propellerCoefficientMode_->currentData() == QStringLiteral("table")) {
            QVector<fs::OpenFoamPropellerPoint> points;
            for (int row = 0; row < propellerCurve_->rowCount(); ++row) {
                std::array<double, 3> values;
                for (int column = 0; column < 3; ++column) {
                    const auto* item = propellerCurve_->item(row, column);
                    auto text = item ? item->text().trimmed() : QString{};
                    text.replace(QLatin1Char(','), QLatin1Char('.'));
                    bool valid = false;
                    values[column] = text.toDouble(&valid);
                    if (!valid || !std::isfinite(values[column])) {
                        feedback_->setMessage(QString(uiText("请填写敞水系数表第 %1 行的全部数值。")).arg(row + 1),
                                              StudioMessageRole::Warning);
                        propellerCurve_->setCurrentCell(row, column);
                        propellerCurve_->setFocus();
                        return;
                    }
                }
                points.append({values[0], values[1], values[2]});
            }
            if (!fs::validOpenFoamPropellerCurve(points)) {
                feedback_->setMessage(uiText("进速比 J 必须严格递增，KT、KQ 不得为负，且至少一个 KT 大于零。"),
                                      StudioMessageRole::Warning);
                propellerCurve_->setFocus();
                return;
            }
            input.propellerDisk->curve = std::move(points);
        }
    }
    input.speedMetresPerSecond = motion && !movingDisk ? 0 : speed_->value();
    if (motion) {
        if (!meshOnly && (mass_->value()<=0 || pitchInertia_->value()<=0)) {
            feedback_->setMessage(uiText("船体质量和纵倾转动惯量必须大于零。"), StudioMessageRole::Warning);
            (mass_->value()<=0 ? mass_ : pitchInertia_)->setFocus();
            return;
        }
        input.hullMotion = fs::OpenFoamHullMotion{
            mass_->value(), {centreOfMass_[0]->value(), centreOfMass_[1]->value(), centreOfMass_[2]->value()},
            pitchInertia_->value()};
    }
    input.draftMetres = draft_->value() / draftScale_;
    input.endTimeSeconds = meshOnly ? qMax(duration_->value(), step_->value()) : duration_->value();
    input.timeStepSeconds = step_->value();
    input.flowModel = flowModel_->currentData().toString();
    input.waterKinematicViscosity = waterNu_->value()*1e-6;
    input.turbulentKineticEnergy = turbulentK_->value();
    input.specificDissipationRate = turbulentOmega_->value();
    input.turbulentKinematicViscosity = turbulentNu_->value()*1e-6;
    for (int row=0; row<layers_->count(); ++row) {
        const auto* item = layers_->item(row);
        if (item->checkState() == Qt::Checked) input.layerIds.insert(item->data(Qt::UserRole).toULongLong());
    }
    if (input.layerIds.isEmpty()) return;
    try {
        run_ = session_->startOpenFoam(input, *this);
    } catch (const std::exception& error) {
        feedback_->setMessage(QString(uiText("无法启动计算。")) + " " + QString::fromUtf8(error.what()), StudioMessageRole::Warning);
        return;
    }
    if (!QCoreApplication::arguments().value(1).startsWith("--verify-")) {
        QSettings settings;
        settings.setValue(runSetting, input.installationDirectory);
        settings.setValue(outputSetting, input.outputDirectory);
    }
    beginRun(false);
}

void OpenFoamDialog::beginRun(bool sampling) {
    samplingRun_=sampling;
    if (samplingRun_) {
        sampleRunPath_=run_->directory();
        sampleStatus_={};
        setProperty("openfoam_sample_path",sampleRunPath_);
        setProperty("openfoam_sample_state",QStringLiteral("running"));
        connect(run_,&QThread::finished,this,&OpenFoamDialog::finishRun);
        if (run_->isFinished()) QTimer::singleShot(0,this,&OpenFoamDialog::finishRun);
        readProgress();
        return;
    }
    clearSamples();
    casePath_ = run_->directory();
    setProperty("openfoam_case_path", casePath_);
    status_ = {};
    setProperty("openfoam_state",QStringLiteral("running"));
    series_={};
    reference_={};
    referencePath_.clear();
    flow_->setCase({},{});
    meshView_->setCase({},{});
    refreshSliceSource();
    refreshCurves();
    refreshReport();
    pages_->setCurrentIndex(0);
    // Facet export is short compared with native meshing. Pick up its first
    // batch without holding the exporter or replaying completed geometry.
    poll_->setInterval(25);
    connect(run_, &QThread::finished, this, &OpenFoamDialog::finishRun);
    if (run_->isFinished()) QTimer::singleShot(0, this, &OpenFoamDialog::finishRun);
    refreshActions();
    readProgress();
}

void OpenFoamDialog::refreshSliceSource() {
    const auto old = sliceTime_->currentData().toString();
    const auto candidate = status_["state"]=="completed" ? casePath_ : QString{};
    const bool changed = candidate != sliceSource_;
    sliceSource_ = candidate;
    const auto& source = status_;
    sliceDomain_ = source["mesh_preview"].toObject()["domain"].toArray();
    const auto conditions = source["conditions"].toObject();
    sliceWaterline_ = conditions["section_z_m"].toDouble(conditions["waterline_z_m"].toDouble());
    const QSignalBlocker block(sliceTime_);
    sliceTime_->clearChoices();
    for (const auto& time : fs::openFoamSamplingTimes(sliceSource_))
        sliceTime_->addItem(time + " s", time);
    const int retained = changed ? -1 : sliceTime_->findData(old);
    sliceTime_->selectRow(retained>=0 ? retained : sliceTime_->rowCount()-1);
    sliceTime_->fitRows();
    sliceTime_->setFixedHeight(qMin(sliceTime_->height(), 154));
    if (changed) {
        refreshSliceCoordinate();
        for (int axis=0; axis<3; ++axis) {
            const bool bounded = sliceDomain_.size()==6;
            const auto low = bounded ? sliceDomain_[axis].toDouble() : -1.;
            const auto high = bounded ? sliceDomain_[axis+3].toDouble() : 1.;
            lineStart_[axis]->setValue(low + (high-low)*(axis==1 ? 0.25 : 0.5));
            lineEnd_[axis]->setValue(low + (high-low)*(axis==1 ? 0.75 : 0.5));
        }
    }
    refreshActions();
}

void OpenFoamDialog::refreshSliceCoordinate() {
    const int axis = sliceAxis_->currentData().toInt();
    const bool bounded = sliceDomain_.size() == 6;
    const double low = bounded ? sliceDomain_[axis].toDouble() : -1000000.;
    const double high = bounded ? sliceDomain_[axis+3].toDouble() : 1000000.;
    sliceCoordinate_->setRange(low, high);
    sliceCoordinate_->setValue(axis==2 && bounded ? sliceWaterline_ : (low+high)*0.5);
}

void OpenFoamDialog::startSampling() {
    if (run_ || sliceTime_->currentRow()<0) return;
    const auto runtime = runtimePath();
    const auto output = outputPath();
    if (!runtimeAvailable(runtime)) {
        feedback_->setMessage(uiText("请先安装 OpenFOAM 14 仿真组件。"), StudioMessageRole::Warning);
        return;
    }
    if (!QDir::isAbsolutePath(output) || !QDir().mkpath(output)) {
        feedback_->setMessage(uiText("无法创建工况目录，请选择可写入的位置。"), StudioMessageRole::Warning);
        return;
    }
    fs::OpenFoamSamplingRequest request{sliceSource_, runtime, output, sliceTime_->currentData().toString(), {}};
    const bool lineMode = samplingType_->currentData().toInt() == 1;
    if (lineMode) {
        fs::OpenFoamLine line;
        for (int axis=0; axis<3; ++axis) {
            lineStart_[axis]->interpretText();
            lineEnd_[axis]->interpretText();
            line.start[axis] = lineStart_[axis]->value();
            line.end[axis] = lineEnd_[axis]->value();
        }
        lineSamples_->interpretText();
        line.samples = lineSamples_->value();
        if (line.start == line.end) {
            feedback_->setMessage(uiText("测线起点和终点必须不同。"), StudioMessageRole::Warning);
            return;
        }
        request.geometry = line;
    } else {
        sliceCoordinate_->interpretText();
        request.geometry = fs::OpenFoamPlane{sliceAxis_->currentData().toInt(), sliceCoordinate_->value()};
    }
    try {
        run_ = new fs::OpenFoamRun(std::move(request), *this);
    } catch (const std::exception& error) {
        feedback_->setMessage(QString(uiText(lineMode ? "无法开始测线采样。" : "无法开始切面采样。")) +
                              " " + QString::fromUtf8(error.what()), StudioMessageRole::Warning);
        return;
    }
    run_->start();
    beginRun(true);
}

void OpenFoamDialog::stop() {
    if (!running() || stopping_) return;
    stopping_ = true;
    run_->cancel();
    refreshActions();
    feedback_->setMessage(uiText("正在停止计算…"), StudioMessageRole::Feedback, true);
}

void OpenFoamDialog::keyPressEvent(QKeyEvent* event) {
    if (!isWindow() && event->key()==Qt::Key_Escape) { event->ignore(); return; }
    QDialog::keyPressEvent(event);
}

void OpenFoamDialog::reject() {
    if (run_) {
        closeAfterRun_ = true;
        stop();
        finishRun();
        return;
    }
    QDialog::reject();
}

void OpenFoamDialog::readProgress() {
    refreshActions();
    if (!run_) return;
    const auto latest = run_->progress();
    if (samplingRun_) {
        if (!latest.isEmpty()&&latest!=sampleStatus_) {
            sampleStatus_=latest;
            if (!stopping_) feedback_->setMessage(stageCaption(sampleStatus_["stage"].toString()),StudioMessageRole::Feedback,true);
        }
        return;
    }
    if (!latest.isEmpty() && latest != status_) {
        const auto previewChanged=latest["mesh_preview"]!=status_["mesh_preview"];
        status_ = latest;
        const auto stage = status_["stage"].toString();
        if (stage == "background_mesh") {
            if (poll_->interval()!=12) poll_->setInterval(12);
        }
        else if (stage != "geometry_export" && poll_->interval()!=100) poll_->setInterval(100);
        setProperty("openfoam_stage",status_["stage"].toString());
        setProperty("openfoam_worker_pid",status_["worker_pid"].toInteger());
        refreshReport();
        refreshLogs();
        if (previewChanged) {
            showMesh();
            const auto preview=status_["mesh_preview"].toObject();
            if (parameterContent_->currentWidget()!=runningPreview_ &&
                (!preview["live"].toObject().isEmpty() || !preview["surfaces"].toObject().isEmpty())) {
                auto* previewLayout = static_cast<QVBoxLayout*>(runningPreview_->layout());
                previewLayout->addWidget(meshView_,1);
                previewLayout->addWidget(runActions_);
                parameterContent_->setCurrentWidget(runningPreview_);
            }
        }
    }
    if (stopping_) return;
    const auto stage = status_["stage"].toString();
    QString caption = stageCaption(stage);
    const auto rpmSearch = status_["propeller_rpm_search"].toObject();
    if (stage == "propeller_rpm_search" && rpmSearch.contains("current_rpm")) {
        caption = QString(uiText("第 %1 次试算 · %2 r/min"))
            .arg(rpmSearch["trial"].toInt()).arg(tableNumber::display(rpmSearch["current_rpm"].toDouble()));
    }
    if (stage == "solve" || rpmSearch.contains("current_log")) {
        const auto logFile = stage == "solve" ? QStringLiteral("logs/solve.log") : rpmSearch["current_log"].toString();
        QFile log(QDir(casePath_).filePath(logFile));
        if (log.open(QIODevice::ReadOnly) && log.seek(qMax(qint64(0), log.size()-8192))) {
            const auto text = log.readAll();
            const auto start = text.lastIndexOf("\nTime = ");
            const auto end = start < 0 ? -1 : text.indexOf("s", start + 8);
            bool ok = false;
            const auto time = end < 0 ? 0 : text.mid(start+8, end-start-8).trimmed().toDouble(&ok);
            if (ok) caption += " · " + QString(uiText("仿真时间 %1 / %2 s"))
                                      .arg(tableNumber::display(time), tableNumber::display(duration_->value()));
        }
    }
    feedback_->setMessage(caption, StudioMessageRole::Feedback, true);
    readLog();
}

void OpenFoamDialog::finishRun() {
    if (!run_ || !run_->isFinished()) return;
    poll_->setInterval(100);
    run_->wait();
    const auto result=run_->result();
    run_->deleteLater();
    run_.clear();
    stopping_ = false;
    if (samplingRun_) {
        samplingRun_=false;
        sampleStatus_=result;
        setProperty("openfoam_sample_state",sampleStatus_["state"].toString());
        if (sampleStatus_["state"]=="completed") showSample(sampleRunPath_,sampleStatus_,false);
    } else {
        if (parameterContent_->currentWidget()==runningPreview_) {
            runActionsHome_->insertWidget(1,runActions_);
            parameterContent_->setCurrentIndex(0);
            meshPage_->layout()->addWidget(meshView_);
            meshView_->show();
        }
        status_=result;
        setProperty("openfoam_state",status_["state"].toString());
        if (status_["state"]=="completed") {
            readCurve();
            flow_->setCase(casePath_,status_["flow_fields"].toObject(),status_.contains("flow_fields_error"));
        }
        showMesh();
        refreshSliceSource();
        refreshLogs();
        refreshActions();
        if (pages_->isTabEnabled(pages_->indexOf(flow_))) pages_->setCurrentWidget(flow_);
        else if (pages_->isTabEnabled(pages_->indexOf(plot_->parentWidget()))) pages_->setCurrentWidget(plot_->parentWidget());
        else if (pages_->isTabEnabled(pages_->indexOf(meshPage_))) pages_->setCurrentWidget(meshPage_);
    }
    translate();
    if (closeAfterRun_) QDialog::reject();
}

void OpenFoamDialog::refreshReport() {
    const auto conditions = status_["conditions"].toObject();
    const auto geometry = status_["geometry"].toObject()["checks"].toObject();
    const auto mesh = status_["mesh"].toObject();
    const auto results = status_["results"].toObject();
    report_->setHorizontalHeaderLabels({uiText("参数"), uiText("数值"), uiText("单位")});
    report_->setRowCount(0);
    const auto row = [this](const char* title, const QString& value, const QString& unit=QStringLiteral("—")) {
        const auto index = report_->rowCount();
        report_->insertRow(index);
        report_->setItem(index, 0, new QTableWidgetItem(uiText(title)));
        auto* item = new QTableWidgetItem(value);
        item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
        report_->setItem(index, 1, item);
        report_->setItem(index, 2, new QTableWidgetItem(unit));
    };
    const auto number = [](const QJsonObject& data, const char* key) {
        return data.contains(key) ? tableNumber::display(data[key].toDouble()) : QString("—");
    };
    const auto check = [](const QJsonObject& data, const char* key) {
        return data.contains(key) ? (data[key].toBool() ? uiText("通过") : uiText("未通过")) : QString("—");
    };
    const bool single = conditions["solver"] == "incompressibleFluid";
    const auto motion = conditions["hull_motion"].toObject();
    const auto wave = conditions["regular_wave"].toObject();
    const auto propeller = conditions["propeller_disk"].toObject();
    if (!conditions.isEmpty()) row("求解方式", uiText(!propeller.isEmpty() && !motion.isEmpty() ?
        "桨盘推进（自由升沉与纵倾）" : !propeller.isEmpty() ? "桨盘推进（固定船体）" :
        !wave.isEmpty() ? "规则波自由升沉与纵倾" :
        !motion.isEmpty() ? "静水自由升沉与纵倾" :
        single ? "单相不可压缩（完全浸没的固定船体）" : "自由液面（固定船体）"));
    if (single) row("切面坐标", number(conditions, "section_z_m"), "m");
    else {
        row("吃水", number(conditions, "draft_m"), "m");
        row("水线 Z", number(conditions, "waterline_z_m"), "m");
    }
    if (!wave.isEmpty()) {
        row("波高", number(wave, "height_m"), "m");
        row("波长", number(wave, "length_m"), "m");
        row("波向", number(wave, "direction_deg"), "°");
    }
    if (status_["operation"] != "mesh") {
        row("航速", number(conditions, "speed_m_per_s"), "m/s");
        if (single) row("攻角", tableNumber::display(conditions["incidence_deg"].toDouble()), "°");
        if (!motion.isEmpty()) {
            row("船体质量", number(motion, "mass_kg"), "kg");
            const auto centre = motion["centre_of_mass_m"].toArray();
            if (centre.size()==3) row("重心坐标", QString("(%1, %2, %3)").arg(
                tableNumber::display(centre[0].toDouble()), tableNumber::display(centre[1].toDouble()),
                tableNumber::display(centre[2].toDouble())), "m");
            row("纵倾转动惯量", number(motion, "pitch_inertia_kg_m2"), "kg·m²");
        }
        row(single ? "流体密度" : "水密度", number(conditions, single ? "fluid_density_kg_m3" : "water_density_kg_m3"), "kg/m³");
        row(single ? "流体运动黏度" : "水相运动黏度", number(conditions,
            single ? "fluid_kinematic_viscosity_m2_s" : "water_kinematic_viscosity_m2_s"), "m²/s");
        const auto flowModel = conditions["flow_model"].toString();
        row("流动模型", flowModel == "laminar" ? uiText("层流") :
            flowModel == "kOmegaSST" ? uiText("k–ω SST 湍流") : QString("—"));
        if (flowModel == "kOmegaSST") {
            row("入口湍动能 k", number(conditions, "turbulent_kinetic_energy_m2_s2"), "m²/s²");
            row("入口比耗散率 ω", number(conditions, "specific_dissipation_rate_per_s"), "s⁻¹");
            row("入口湍流运动黏度", number(conditions, "turbulent_kinematic_viscosity_m2_s"), "m²/s");
        }
        const auto timeStepMode = conditions["time_step_mode"].toString();
        if (timeStepMode == "adaptive") row("步长控制", uiText("自适应步长"));
        row("时间步长", number(conditions, "time_step_s"), "s");
        if (conditions.contains("field_interval_steps"))
            row("流场取帧间隔", QString::number(conditions["field_interval_steps"].toInt()),
                conditions["field_interval_steps"].toInt()==1 ? uiText("步", "singleTimeStep") : uiText("步"));
        else if (conditions.contains("field_interval_s"))
            row("流场取帧间隔", number(conditions, "field_interval_s"), "s");
        if (timeStepMode == "adaptive") {
            row("最大 Courant 数", number(conditions, "max_courant"));
            if (!single) row("最大相界面 Courant 数", number(conditions, "max_alpha_courant"));
            row("最大时间步长", number(conditions, "max_time_step_s"), "s");
        }
    }
    row("表面预检", check(geometry, "passed"));
    row("开边", number(geometry, "boundary_edges"));
    row("退化三角形", number(geometry, "degenerate_triangles"));
    row("非流形边", number(geometry, "non_manifold_edges"));
    const auto repair=status_["mesh_preview"].toObject()["preparation"].toObject();
    if (repair["applied"].toBool()) {
        row("临时甲板三角形",number(repair,"deck_faces"));
        row("重建平底三角形",number(repair,"bottom_faces"));
        row("已移除退化三角形",number(repair,"removed_degenerate"));
    }
    row("网格单元数", number(mesh, "cells"));
    row("标准网格检查", check(mesh, "standard_passed"));
    row("扩展网格检查", check(mesh, "extended_passed"));
    row("凹单元数", number(mesh, "concave_cells"));
    row("最大非正交角", number(mesh, "max_non_orthogonality_deg"), "°");
    row("最大偏斜度", number(mesh, "max_skewness"));
    if (!propeller.isEmpty()) {
        const auto centre = propeller["centre_m"].toArray();
        if (centre.size()==3) row("桨盘中心", QString("(%1, %2, %3)").arg(
            tableNumber::display(centre[0].toDouble()), tableNumber::display(centre[1].toDouble()),
            tableNumber::display(centre[2].toDouble())), "m");
        row("桨径", number(propeller, "diameter_m"), "m");
        row("毂径", number(propeller, "hub_diameter_m"), "m");
        if (status_["operation"] != "mesh") {
            row("桨转速", number(propeller, "rpm"), "r/min");
            const auto points = propeller["curve"].toArray();
            row("桨盘系数设置", uiText(points.isEmpty() ? "固定系数" : "敞水系数表"));
            if (points.isEmpty()) {
                row("推力系数 KT", number(propeller, "kt"));
                row("转矩系数 KQ", number(propeller, "kq"));
            } else {
                row("敞水数据点数", QString::number(points.size()));
                row("敞水表进速比范围", tableNumber::display(points.first().toArray()[0].toDouble()) +
                    " – " + tableNumber::display(points.last().toArray()[0].toDouble()));
            }
        }
    }
    const auto rpmRange = conditions["propeller_rpm_range"].toObject();
    if (!rpmRange.isEmpty()) {
        row("最低试算转速", number(rpmRange, "minimum_rpm"), "r/min");
        row("最高试算转速", number(rpmRange, "maximum_rpm"), "r/min");
        const auto search = status_["propeller_rpm_search"].toObject();
        const auto outcome = search["outcome"].toString();
        if (!outcome.isEmpty()) {
            const char* caption = outcome == "balanced" ? "已找到平衡转速" :
                outcome == "no_bracket" ? "区间两端的平均净力未异号" :
                outcome == "unsteady" ? "平均净力为零，波动超出容差" :
                outcome == "insufficient" ? "采样不足" :
                outcome == "curve_out_of_range" ? "试算末段进速比超出敞水表范围" : "搜索结束，未达到平衡容差";
            row("转速搜索结果", uiText(caption));
        }
        for (const auto& entry : search["trials"].toArray()) {
            const auto trial = entry.toObject();
            row("试算转速与平均净力", number(trial, "rpm") + " r/min · " + number(trial, "mean_net_N"), "N");
        }
    }
    const auto propulsion = status_["propulsion"].toObject();
    if (!propulsion.isEmpty()) {
        const auto balance = propulsion["balance"].toString();
        row("末段纵向力平衡", uiText(balance == "balanced" ? "在容差内" :
            balance == "unbalanced" ? "超出容差" :
            balance == "curve_out_of_range" ? "末段进速比超出敞水表范围" : "采样不足"));
        if (propulsion.contains("coefficients_csv")) {
            row("超出敞水表的采样点数", number(propulsion, "outside_curve_samples"));
            row("末段超出敞水表的采样点数", number(propulsion, "outside_curve_window_samples"));
        }
        row("平衡容差", tableNumber::display(100 * propulsion["tolerance_fraction"].toDouble()), "%");
        row("统计起点", number(propulsion, "window_start_s"), "s");
        row("平均推力", number(propulsion, "mean_thrust_N"), "N");
        row("平均船体阻力", number(propulsion, "mean_resistance_N"), "N");
        row("平均净纵向力", number(propulsion, "mean_net_N"), "N");
        row("最大绝对净纵向力", number(propulsion, "peak_net_N"), "N");
    }
    if (status_["operation"] != "mesh") row("力采样点", number(results, "samples"));
    row("仿真结束时间", number(results, "end_time_s"), "s");
}

void OpenFoamDialog::refreshLogs() {
    const auto previous = logs_->currentData().toString();
    const QSignalBlocker blocker(logs_);
    logs_->clearChoices();
    logs_->setHeading(uiText("计算阶段"));
    for (const auto& stage : stages) {
        if (*stage.artifact && !casePath_.isEmpty() && QFileInfo::exists(casePath_+'/'+stage.artifact))
            logs_->addItem(uiText(stage.caption), QString::fromLatin1(stage.artifact));
    }
    if (status_.contains("error")||status_.contains("flow_fields_error"))
        logs_->addItem(uiText("错误详情"), QStringLiteral("error"));
    if (sampleStatus_.contains("error"))
        logs_->addItem(uiText("采样错误"),QStringLiteral("sample-error"));
    const auto index = logs_->findData(previous);
    if (index >= 0) logs_->selectRow(index);
    else if (logs_->rowCount()) logs_->selectRow(logs_->rowCount()-1);
    readLog();
}

void OpenFoamDialog::readLog() {
    if (pages_->currentWidget()->objectName()!="OpenFoamLogPage") return;
    const auto selected = logs_->currentData().toString();
    QString text;
    if (selected == "error") text = status_["error"].toString(status_["flow_fields_error"].toString());
    else if (selected == "sample-error") text=sampleStatus_["error"].toString();
    else if (!selected.isEmpty()) {
        QFile file(casePath_+'/'+selected);
        if (file.open(QIODevice::ReadOnly) && file.seek(qMax(qint64(0), file.size()-256*1024)))
            text = QString::fromUtf8(file.readAll());
    }
    if (text == log_->toPlainText()) return;
    const auto atEnd = log_->verticalScrollBar()->value() == log_->verticalScrollBar()->maximum();
    const auto scroll = log_->verticalScrollBar()->value();
    log_->setPlainText(text);
    log_->verticalScrollBar()->setValue(atEnd ? log_->verticalScrollBar()->maximum() : scroll);
}

void OpenFoamDialog::translate() {
    refreshReport();
    refreshLogs();
    refreshCurves();
    refreshLineSample();
    if (samplingRun_) { readProgress(); return; }
    if (!sampleStatus_.isEmpty()) {
        const auto state=sampleStatus_["state"].toString();
        const bool line=sampleStatus_["operation"]=="line";
        if (state=="completed")
            feedback_->setMessage(uiText(line?"测线采样完成。":"切面采样完成。"),StudioMessageRole::Feedback);
        else if (state=="cancelled")
            feedback_->setMessage(uiText("计算已停止。"),StudioMessageRole::Feedback);
        else if (state=="failed") {
            const bool emptyLine=line&&sampleStatus_["error"]=="The line did not intersect any saved cells.";
            feedback_->setMessage(emptyLine ? QString(uiText("测线未穿过有效流场网格。")) :
                QString(uiText("采样失败，详情见日志。")),
                StudioMessageRole::Warning);
        }
        refreshActions();
        return;
    }
    const auto state = status_["state"].toString();
    const auto stage = stageCaption(status_["stage"].toString());
    if (state == "completed") {
        const bool extended = status_["mesh"].toObject()["extended_passed"].toBool();
        const bool flowError = status_.contains("flow_fields_error");
        const bool curveOutside = status_["propulsion"].toObject()["balance"] == "curve_out_of_range" ||
            status_["propeller_rpm_search"].toObject()["outcome"] == "curve_out_of_range";
        const auto caption = curveOutside ? uiText("末段进速比超出敞水表范围，无法确认平衡。查看报告。") :
            status_["operation"] == "mesh" ?
            (extended ? uiText("网格已生成。") : uiText("网格已生成。扩展检查未通过，见报告。")) :
            flowError ? uiText("计算完成。流场采样失败，见日志。") :
            extended ? uiText("计算完成。") : uiText("计算完成。扩展网格检查未通过，见报告。");
        const auto preparation=status_["mesh_preview"].toObject()["preparation"].toObject();
        const auto note=preparation["deck_faces"].toInt()>0 && preparation["applied"].toBool()
            ? QString(uiText("计算副本已临时封闭甲板。")) : QString{};
        feedback_->setMessage(note+caption, !curveOutside && extended && !flowError ?
                              StudioMessageRole::Feedback : StudioMessageRole::Warning);
    } else if (state == "failed") {
        const auto checks = status_["geometry"].toObject()["checks"].toObject();
        const auto openEdges = checks["boundary_edges"].toInt();
        const auto error = status_["error"].toString();
        if (error == "The propeller disk must be fully submerged in the tank and entirely behind the hull.") {
            feedback_->setMessage(uiText("调整桨盘中心或桨径，使桨盘完全位于船艉后方和水线下方。"), StudioMessageRole::Warning);
            refreshActions();
            return;
        }
        if (error == "The propeller annulus is too narrow for the available mesh refinement.") {
            feedback_->setMessage(uiText("桨盘的环形区域太窄，当前网格无法解析。请核对桨径和毂径。"), StudioMessageRole::Warning);
            refreshActions();
            return;
        }
        const auto blocked=status_["mesh_preview"].toObject()["preparation"].toObject()["blocked"].toString();
        const auto caption = blocked=="submerged"
            ? QString(uiText("完全浸没需要封闭表面。请检查网格中标红的 %1 条开边。")).arg(openEdges)
            : blocked=="waterline"
            ? QString(uiText("开口位于水下或距水线过近，未自动封闭。请检查网格中标红的 %1 条开边。")).arg(openEdges)
            : status_["stage"] == "geometry_export" && openEdges > 0
            ? QString(uiText("所选船体表面未封闭，检测到 %1 条开边。请核对所选图层或补齐开口后重试。")).arg(openEdges)
            : QString(uiText("%1失败，详情见报告和日志。")).arg(stage);
        const bool emptyLine=status_["stage"]=="custom_line_sampling" &&
            status_["error"]=="The line did not intersect any saved cells.";
        feedback_->setMessage(emptyLine ? QString(uiText("测线未穿过有效流场网格。")) : caption, StudioMessageRole::Warning);
    } else if (state == "cancelled") {
        feedback_->setMessage(uiText("计算已停止。"), StudioMessageRole::Feedback);
    } else if (run_) readProgress();
    refreshActions();
}
