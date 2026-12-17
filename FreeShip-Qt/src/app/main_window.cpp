#include "core/interior.h"
#include "core/arrangement_model.h"
#include "studio_question.h"
#include "move_section_preview.h"
#include "app/studio_theme.h"
#include "app/ui_language.h"
#include "feedback_text.h"
#include "main_window.h"
#include "laminate_dialog.h"
#include "mold_tooling_dialog.h"
#include "general_dialog.h"
#include "openfoam_dialog.h"
#include "modeling_length_unit.h"
#include "document_workspace.h"
#include "section_dialog.h"
#include "history_shortcuts.h"
#include "project_dialog.h"
#include "equipment_clearance_panel.h"
#include "layer_panel.h"
#include "calculation_layers.h"
#include "lines_pdf.h"
#include "studio_ui.h"
#include "studio_caption.h"
#include "point_coordinate_popup.h"
#include "studio_view_grid.h"
#include "hydro_dialog.h"
#include "hydro_task_ball.h"
#include "studio_motion.h"
#include "performance_dialog.h"
#include "plates_dialog.h"
#include "exchange_dialog.h"
#include "core/cad_export.h"
#include "render/model_preview.h"
#include "render/curve_edit_motion.h"
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QShortcut>
#include <QSettings>
#include <QTableWidget>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include "station_comparison_dialog.h"
#include "station_template_dialog.h"
#include <QSplitter>
#include "data_motion.h"
#include "message_motion.h"
#include <QStatusBar>
#include <QTabWidget>
#include <QTabBar>
#include <QTextDocument>
#include <QTextEdit>
#include <QtMath>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
QByteArray contents(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read verification evidence");
    return file.readAll();
}
bool samePoint(fs::Vec3 a, fs::Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
struct SelectionLimits {qsizetype found=0,lockedCount=0,movableCount=0;bool locked=false,constrained=false;};
SelectionLimits selectionLimits(const fs::ModelSnapshot* model,const QSet<fs::EntityId>& ids){
    SelectionLimits result;if(!model||ids.isEmpty())return result;
    auto visit=[&](const auto& p){++result.found;result.lockedCount+=p.locked;result.movableCount+=!p.locked&&p.batchMovable;result.locked|=p.locked;result.constrained|=!p.batchMovable;};
    if(ids.size()==1){if(auto* p=model->point(*ids.cbegin()))visit(*p);}
    else for(const auto& p:model->points)if(ids.contains(p.id))visit(p);
    return result;
}
}

// Canvas notices use the same layout for every message role. The height
// animation used by layout-managed StudioMessage labels must not constrain
// an independently positioned overlay.
class CanvasNotice final : public QWidget {
public:
    explicit CanvasNotice(QWidget* host, bool startup = false)
        : QWidget(host), body_(new QTextEdit(this)), close_(new QToolButton(this)) {
        setObjectName(startup ? "StartupRestoreNotice" : "ShellStatusNotice");
        setProperty("studio_overlay",true);
        body_->setObjectName(objectName()+"Text");
        auto face=body_->font();
        face.setPointSizeF(qMax(9.5,face.pointSizeF()));
        body_->setFont(face);
        body_->setReadOnly(true);
        body_->setFocusPolicy(Qt::NoFocus);
        body_->setFrameShape(QFrame::NoFrame);
        body_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        body_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        body_->document()->setDocumentMargin(0);
        close_->setObjectName(objectName()+"Close");
        close_->setText(QStringLiteral("×"));
        close_->setCursor(Qt::PointingHandCursor);
        timer_.setSingleShot(true);
        connect(&timer_,&QTimer::timeout,this,&CanvasNotice::dismiss);
        connect(close_,&QToolButton::clicked,this,&CanvasNotice::dismiss);
        host->installEventFilter(this);
    }
    void present(const QString& message, StudioMessageRole role) {
        timer_.stop();
        if(message.isEmpty()){dismiss();return;}
        role_=role;
        const auto style=studioMessageStyle(role_);
        setProperty("studio_message_role",style.name);
        body_->setStyleSheet(QString("QTextEdit { color:%1; background:transparent; border:0; padding:0; }")
            .arg(style.foreground.name()));
        close_->setStyleSheet(QString("QToolButton { color:%1; background:transparent; border:0; border-radius:4px; font-size:18px; padding:0; }"
                                     "QToolButton:hover,QToolButton:focus { background:%2; }")
            .arg(style.foreground.name(),style.border.name()));
        close_->setAccessibleName(uiText("关闭"));
        body_->setPlainText(message);
        show();
        fitToCanvas();
        body_->verticalScrollBar()->setValue(0);
        raise();
        if(!underMouse())timer_.start(interval());
    }
    void dismiss() { timer_.stop(); hide(); }
protected:
    bool eventFilter(QObject* object,QEvent* event) override {
        if(object==parentWidget()&&(event->type()==QEvent::Resize||event->type()==QEvent::Show)&&!isHidden())
            fitToCanvas();
        return QWidget::eventFilter(object,event);
    }
    void changeEvent(QEvent* event) override {
        QWidget::changeEvent(event);
        if(event->type()==QEvent::FontChange&&!isHidden())fitToCanvas();
    }
    void enterEvent(QEnterEvent* event) override { timer_.stop(); QWidget::enterEvent(event); }
    void leaveEvent(QEvent* event) override { if(isVisible())timer_.start(interval()); QWidget::leaveEvent(event); }
    void paintEvent(QPaintEvent*) override {
        const auto style=studioMessageStyle(role_);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(style.border);
        painter.setBrush(style.background);
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),6,6);
        painter.translate(12,12);
        paintStudioMessageMark(painter,role_);
    }
private:
    int interval() const {
        if(interactive_)return 12000;
        return role_==StudioMessageRole::Explanation?7000:1200;
    }
    void fitToCanvas() {
        const auto area=parentWidget()->contentsRect();
        const int width=qBound(1,area.width()-32,480);
        const int heightLimit=qMax(1,area.height()-32);
        auto* scroll=body_->verticalScrollBar();
        const int scrollPosition=scroll->value();
        body_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        const auto textWidth=[width](bool controls){return qMax(1,width-38-(controls?36:12));};
        const auto preferredHeight=[&](bool controls){
            // Measure the displayed document itself at the intended width;
            // a separately constructed document can use different font metrics.
            body_->setGeometry(38,11,textWidth(controls),qMax(1,heightLimit-22));
            return qMax(40,qCeil(body_->document()->size().height())+22);
        };
        const bool wasInteractive=interactive_;
        interactive_=role_==StudioMessageRole::Warning;
        int preferred=preferredHeight(interactive_);
        if(!interactive_&&preferred>heightLimit){interactive_=true;preferred=preferredHeight(true);}
        const int height=qMin(heightLimit,preferred);
        setGeometry(area.x()+qMax(0,area.width()-width-16),area.y()+qMax(0,area.height()-height-16),width,height);
        setAttribute(Qt::WA_TransparentForMouseEvents,!interactive_);
        body_->setGeometry(38,11,textWidth(interactive_),qMax(1,height-22));
        body_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setValue(scrollPosition);
        if(interactive_!=wasInteractive&&timer_.isActive())timer_.start(interval());
        close_->setGeometry(width-30,8,22,24);
        close_->setVisible(interactive_);
    }
    QTextEdit* body_;
    QToolButton* close_;
    QTimer timer_;
    StudioMessageRole role_=StudioMessageRole::Explanation;
    bool interactive_=false;
};

MainWindow::MainWindow(QWidget* parent,bool rememberFiles) : QMainWindow(parent), session_(this) {
    workspace_=dynamic_cast<DocumentWorkspace*>(parent);
    persistentWindow_=rememberFiles;
    setAcceptDrops(true);
    session_.setProperty("defer_startup_drawing",rememberFiles);
    if(rememberFiles)fileHistory_=std::make_unique<FileHistory>(FileHistory::defaultFilename());
    if(rememberFiles){
        session_.setRecoveryRoot(fs::defaultRecoveryRoot());
        if(!fs::defaultRecoveryRoot().isEmpty())session_.setLinesCacheRoot(QFileInfo(fs::defaultRecoveryRoot()).dir().filePath("linesplan-cache-v1"));
    }
    static const bool themeInstalled=[] { applyStudioTheme(); return true; }();
    Q_UNUSED(themeInstalled);
    if(!workspace_)enableStudioMinimizeCaption(this);
    setStudioWindowIcon(this,"brand");
    setWindowTitle(uiText("未命名船模")); resize(1440, 960);
    // Keep a hidden diagnostic channel for the existing workflow observers.
    // It takes no layout space; user-facing feedback is a short-lived overlay.
    statusBar()->setSizeGripEnabled(false);statusBar()->hide();
    auto* file = primaryMenu_ = new QMenu(this);
    open_ = file->addAction(uiText("打开模型…"), QKeySequence::Open, this, [this] {
        const auto paths = studioOpenFiles(this, uiText("打开船模"), preferenceFileLocation("open",session_.sourcePath()), uiText("FreeShip 船模 (*.fbm *.ftm)"));
        for (const auto& path : paths) openDocument(path);
    });
    if (workspace_) file->addAction(workspace_->createOpenFoamCaseAction(file));
    save_ = file->addAction(uiText("保存"), QKeySequence::Save, this, [this] { saveModel(); });
    saveAs_ = file->addAction(uiText("另存副本"), QKeySequence::SaveAs, this, [this] { saveModel(true); });
    for(auto* action:{open_,saveAs_})action->setProperty("studio_opens_dialog",true);
    open_->setProperty("file_operation","open");save_->setProperty("file_operation","save");saveAs_->setProperty("file_operation","save_as");
    for(auto* action:{open_,save_,saveAs_})action->setProperty("shortcut_target","当前船模");
    saveAs_->setIcon(studioIcon("SaveAs"));
    if(!workspace_)installWindowMenu(file);
    auto* recover=file->addAction(uiText("恢复未保存的船模…"),this,[this]{showRecoveries();});
    recover->setProperty("studio_opens_dialog",true);
    recover->setIcon(studioIcon("Restore"));
    recover->setProperty("file_operation","recover");
    auto* resume=file->addAction(uiText("恢复当前工作"),this,[this]{session_.resumeCurrent();});
    resume->setProperty("file_operation","resume_current");
    resume->setIcon(studioIcon("Restore"));
    resume->setEnabled(false);
    for(bool importing:{true,false}){
        auto* menu=file->addMenu(importing?uiText("导入模型"):uiText("导出模型"));
        menu->setIcon(studioIcon(importing?"ImportFile":"ExportFile"));
        menu->menuAction()->setProperty("file_operation",importing?"import_model":"export_model");
        QStringList formats{"obj","stl","fef"};if(importing)formats<<"polycad"<<"hull"<<"carene"<<"chines"<<"surface"<<"vrml"<<"part"<<"waves";else formats<<"iges"<<"dxf3d"<<"dxfmesh"<<"offsets"<<"coordinates"<<"ghs"<<"arch_hll"<<"arch_app"<<"pam"<<"part"<<"michlet"<<"addmass"<<"offset_table"<<"dxfcrease";
        for(const QString& format:formats){
            auto* a=menu->addAction(uiText(fs::cad::title(format))+"…",this,[this,importing,format]{openExchange(importing,format);});
            bindUiRefresh(a,[a,format]{a->setText(uiText(fs::cad::title(format))+"…");});
            setStudioFormatMenuAction(menu,a,fs::cad::extension(format),importing);
            a->setProperty("operation",(importing?"import_":"export_")+format);a->setProperty("importing",importing);exchangeActions_.append(a);
        }
    }
    auto* quit = new QShortcut(QKeySequence::Quit, this);
    quit->setProperty("shortcut_source","退出程序");
    quit->setProperty("shortcut_target","程序");
    connect(quit,&QShortcut::activated,this,[this]{window()->close();});
    undo_ = new QAction(uiText("撤销"), this);
    redo_ = new QAction(uiText("重做"), this);
    const auto previewLayerHistory=[this](bool redo){
        auto* active=QApplication::activeWindow();
        const bool linesEditing=active==linesDialog_&&session_.editingLayerList();
        const bool detail=active&&active==layers_->findChild<QDialog*>("device_preview_large");
        if(!active||(active!=layerDialog_&&!detail&&!linesEditing)||!layers_->previewHistory(redo))return false;
        if(linesDialog_->isVisible())linesLayers_->restoreLinesPlanChecks();
        return true;
    };
    connect(undo_, &QAction::triggered, this, [this,previewLayerHistory] {
        if(previewLayerHistory(false))return;
        if(sections_&&sections_->kind()&&QApplication::activeWindow()==sections_){sections_->previewHistory(false);return;}
        if(session_.busy()&&pointPopup_&&pointPopup_->editBase){
            pointPopup_->undoQueued=true;
            updateState();
        }else if(!undoPlacement())session_.undo();
    });
    connect(redo_, &QAction::triggered, this, [this,previewLayerHistory] { if(previewLayerHistory(true))return; if(sections_&&sections_->kind()&&QApplication::activeWindow()==sections_)sections_->previewHistory(true);else session_.redo(); });
    bindHistoryShortcut(this, undo_, QKeySequence(Qt::CTRL | Qt::Key_Z));
    bindHistoryShortcut(this, redo_, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
    project_ = new QAction(studioIcon("ProjectSettings"), uiText("工程设置"), this);
    project_->setProperty("studio_opens_dialog",true);
    project_->setProperty("document_operation","project_settings");
    connect(project_, &QAction::triggered, this, &MainWindow::editProject);
    preferencesAction_ = new QAction(studioIcon("Preferences"), uiText("首选项"), this);
    preferencesAction_->setProperty("studio_opens_dialog",true);
    preferencesAction_->setProperty("operation", "preferences");
    connect(preferencesAction_, &QAction::triggered, this, &MainWindow::editPreferences);
    languageShortcut_=new QShortcut(this);
    languageShortcut_->setKey(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
    languageShortcut_->setContext(Qt::ApplicationShortcut);
    languageShortcut_->setAutoRepeat(false);
    languageShortcut_->setEnabled(false);
    languageShortcut_->setProperty("shortcut_source","切换语言");
    languageShortcut_->setProperty("shortcut_target","界面语言");
    connect(languageShortcut_,&QShortcut::activated,this,&MainWindow::switchUiLanguage);
    qApp->installEventFilter(this);
    tabs_ = new QTabWidget; tabs_->setDocumentMode(true);
    tabs_->tabBar()->hide();
    auto* hulls = new QWidget; auto* grid = new QGridLayout(hulls);
    viewGrid_=grid;grid->setContentsMargins(0,0,0,0);grid->setSpacing(2);
    const std::array<HullProjection, 4> projections{
        HullProjection::Profile, HullProjection::Body, HullProjection::Plan, HullProjection::Perspective};
    auto *sectionPreview=new MoveSectionPreview(this,[this](auto model,auto sections,DragSections pairs,DragShell shell,const QJsonObject& timings,const auto& raster,std::optional<int> station){
        if(!timings.isEmpty())setProperty("drag_geometry_timings",timings);
        if(station){
            const auto* row=stationTable_->item(stationTable_->currentRow(),0);
            if(stationEditor_->isVisible()&&row&&row->data(Qt::UserRole+1).toInt()==*station&&
               (!model||stationCanvas_->snapshot()==model))
                stationCanvas_->setMoveSectionPreview(sections);
            return;
        }
        for(size_t i=0;i<views_.size();++i){
            auto* canvas=views_[i];
            if(canvas&&(!model||(canvas->snapshot()&&canvas->snapshot()->documentId==model->documentId&&canvas->snapshot()->revision==model->revision))){
                canvas->setMoveSectionPreview(sections);canvas->setDragSectionComparison(pairs,shell,raster[i]);
            }
        }
        if(stationEditor_&&stationEditor_->isVisible()&&(!model||stationCanvas_->snapshot()==model))
            stationCanvas_->setMoveSectionPreview(sections);
    },[this](bool originalOnly){
        MoveSectionPreview::RasterJobs jobs;
        if(property("use_synchronous_drag_raster").toBool())return jobs;
        for(size_t i=0;i<views_.size();++i)if(views_[i])jobs[i]=views_[i]->dragRasterJob(originalOnly);
        return jobs;
    });
    sectionPreview->setObjectName("move_section_preview");
    for (size_t i = 0; i < views_.size(); ++i) {
        auto* frame = new QFrame;viewFrames_[i]=frame;frame->setFrameShape(QFrame::NoFrame);
        auto* layout = new QVBoxLayout(frame); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(0);
        auto* view = new HullView; views_[i] = view; view->setProjection(projections[i]); view->setMinimumSize(200, 160);
        view->setStudioAppearance(true);view->setFillVisible(false);
        // The five document flags now govern hydrostatic labels in the main views.
        view->setHydroVisible(true);
        view->installDisplayModeButton(studioIcon);
        view->installSelectionModeButton(studioIcon);
        layout->addWidget(view, 1); grid->addWidget(frame, int(i / 2), int(i % 2));
        configureEditableView(view,sectionPreview);
    }
    studio_view_grid::install(grid,{viewFrames_[0],viewFrames_[1],viewFrames_[2],viewFrames_[3]});
    tabs_->addTab(hulls, uiText("四视图"));
    linesDialog_=new QDialog(this,Qt::Window|Qt::WindowCloseButtonHint);
    setStudioWindowIcon(linesDialog_,"LinesPlan");
    linesDialog_->setObjectName("LinesPlanWindow");linesDialog_->setWindowTitle(uiText("型线图"));
    linesDialog_->setModal(false);linesDialog_->resize(1100,760);
    auto* linesLayout=new QVBoxLayout(linesDialog_);linesLayout->setContentsMargins(0,0,0,0);linesLayout->setSpacing(0);
    auto* linesTools=new QToolBar(linesDialog_);linesTools->setIconSize(QSize(44,24));
    linesTools->setToolButtonStyle(Qt::ToolButtonIconOnly);linesLayout->addWidget(linesTools);
    auto* linesContent=new QHBoxLayout;
    linesContent->setContentsMargins(10,8,0,0);
    linesContent->setSpacing(10);
    linesLayers_=new CalculationLayers(CalculationLayers::LinesPlan,linesDialog_);
    linesLayers_->setFixedWidth(194);
    linesContent->addWidget(linesLayers_);
    lines_=new LinesView(linesDialog_);linesContent->addWidget(lines_,1);
    linesLayout->addLayout(linesContent,1);
    linesLayers_->linesPlanIncluded=[this](const fs::Layer& layer){return layers_->linesPlanIncluded(layer);};
    linesLayers_->linesPlanChanged=[this](fs::EntityId id,bool checked){
        layers_->setLinesPlanIncluded(id,checked);
        linesLayers_->restoreLinesPlanChecks();
    };
    bindHistoryShortcut(linesDialog_,undo_,QKeySequence(Qt::CTRL | Qt::Key_Z));
    bindHistoryShortcut(linesDialog_,redo_,QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
    lines_->setReferenceCaptions(uiText("基线 %1"),uiText("中心线"));
    auto* fill=linesTools->addAction(studioIcon("ShowFillColor"),uiText("填色"));fill->setCheckable(true);fill->setChecked(true);
    connect(fill,&QAction::toggled,lines_,&LinesView::setFill);
    if(auto* button=qobject_cast<QToolButton*>(linesTools->widgetForAction(fill))){
        button->setObjectName("LinesFillToggle");
        button->setIconSize(QSize(24,24));
        setStudioStyle(button,
            "QToolButton#LinesFillToggle {background:transparent; border:1px solid transparent; border-radius:5px; padding:3px 6px;}"
            "QToolButton#LinesFillToggle:hover {background:#f0f7f3;}"
            "QToolButton#LinesFillToggle:checked {background:#e5f2ec; border-color:#a2c5b4;}"
            "QToolButton#LinesFillToggle:checked:hover {background:#d8ede3;}"
            "QToolButton#LinesFillToggle:pressed {background:#cde7db;}"
            "QToolButton#LinesFillToggle:focus {border-color:#5b957f;}");
    }
    linesTools->addSeparator();
    linesPng_ = linesTools->addAction(studioFormatIcon("png"), "PNG", this, &MainWindow::exportLinesImage);
    linesPng_->setToolTip(uiText("保存图片…"));
    auto* pdf=linesTools->addAction(studioFormatIcon("pdf"),"PDF");
    pdf->setToolTip(QString(uiText("导出 "))+"PDF");
    connect(linesPng_,&QAction::changed,pdf,[this,pdf]{pdf->setEnabled(linesPng_->isEnabled());});
    connect(pdf,&QAction::triggered,this,[this,pdf,fill]{
        if(!session_.ready()||session_.busy())return;
        const auto scene=session_.scene();
        if(!scene){afterDrawing_=[pdf]{pdf->trigger();};if(!session_.ensureDrawing())afterDrawing_={};return;}
        const QFileInfo source(session_.sourcePath());
        const auto name=(source.completeBaseName().isEmpty()?QStringLiteral("Linesplan"):source.completeBaseName())+".pdf";
        const auto target=preferenceFileLocation("export",source.dir().filePath(name));
        const auto error=exportLinesPdf(linesDialog_,*scene,session_.model()->units=="imperial",fill->isChecked(),target);
        if(!error.isEmpty())showError(error);
    });
    dxf_ = linesTools->addAction(studioFormatIcon("dxf"), "DXF", this, &MainWindow::exportDxf);
    dxf_->setToolTip(uiText("导出型线图 DXF…"));
    connect(linesDialog_,&QDialog::finished,this,[this]{views_.front()->setFocus();});
    auto* inspector = new QWidget;
    auto* properties = new QVBoxLayout(inspector); properties->setContentsMargins(14, 14, 14, 14);
    auto* heading = new QLabel(uiText("控制点")); QFont font = heading->font(); font.setBold(true); heading->setFont(font);
    properties->addWidget(heading);
    pointLabel_ = new StudioMessage(StudioMessageRole::Explanation,uiText("在视图中点击一个控制点"));pointLabel_->setObjectName("PointSelectionNotice");properties->addWidget(pointLabel_);
    auto* form = new QFormLayout;
    for (size_t i = 0; i < coordinates_.size(); ++i) {
        auto* number = new QDoubleSpinBox; coordinates_[i] = number;
        number->setRange(-1e9, 1e9); number->setDecimals(3); number->setSingleStep(0.01);
        number->setKeyboardTracking(false); number->setMinimumWidth(150);
        auto* label = new QLabel(QString(QChar('X' + int(i)))); coordinateLabels_[i] = label;
        form->addRow(label, number);
        connect(number, &QDoubleSpinBox::valueChanged, this, [this, i] {
            if (!fillingCoordinates_) coordinatesChanged_[i] = true;
        });
    }
    properties->addLayout(form); apply_ = new QPushButton(uiText("应用坐标"));
    connect(apply_, &QPushButton::clicked, this, &MainWindow::applyCoordinates); properties->addWidget(apply_);
    properties->addStretch();
    auto* side = new QTabWidget;inspector_=side;side->setMinimumWidth(270);side->setMaximumWidth(390);data_motion::installProperties(inspector_);
    side->addTab(inspector, uiText("控制点"));
    layerDialog_=createLayerPropertiesDialog(this,layers_);
    bindHistoryShortcut(layerDialog_, undo_, QKeySequence(Qt::CTRL | Qt::Key_Z));
    bindHistoryShortcut(layerDialog_, redo_, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
    if(auto* detail=layers_->findChild<QDialog*>("device_preview_large")){
        bindHistoryShortcut(detail,undo_,QKeySequence(Qt::CTRL|Qt::Key_Z));
        bindHistoryShortcut(detail,redo_,QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_Z));
    }
    connect(layerDialog_,&QDialog::finished,layers_,&LayerPanel::finishEditing);
    layers_->onCreateLayer=[this]{createLayer();};
    layers_->onListCommand=[this](const QString& method,QJsonObject fields){return session_.layerListCommand(method,fields);};
    layers_->onArrangement=[this](const fs::ModelSnapshot& base,const QJsonObject& a){
        const auto m=session_.model();
        return m&&session_.ready()&&!session_.busy()&&base.documentId==m->documentId&&base.revision==m->revision&&
               session_.updateProject({{"arrangement",a}});
    };
    layers_->selectedEquipmentFaces=[this]()->QSet<fs::EntityId>{
        if(selectionKind_==HullEntity::Face||selectionKind_==HullEntity::Layer)return entitySelection_;
        return {};
    };
    layers_->defineEquipment=[this](const fs::ModelSnapshot& base,QJsonObject fields){
        const auto m=session_.model();
        return m&&session_.ready()&&!session_.busy()&&base.documentId==m->documentId&&base.revision==m->revision&&
            session_.editTopology("define_equipment",fields);
    };
    layers_->onTransformLayers=[this](const fs::ModelSnapshot& base,QJsonObject fields){
        const auto m=session_.model();
        if(m&&session_.ready()&&base.documentId==m->documentId&&base.revision==m->revision){
            fields["operation"]="layer_transform";
            session_.layerListCommand("topology",fields);
        }
    };
    layers_->onMountProbe=[this](const fs::mount::Probe& probe){
        for(auto* view:views_)view->setMountProbe(probe);
    };
    layers_->onEquipmentSelected=[this](const QStringList& id){
        selectedDevices_=id;
        if(!id.isEmpty()&&(!selection_.isEmpty()||!entitySelection_.isEmpty()))selectEntities(selectionKind_,{});
        const auto value=layers_->property("interiorOptions");
        auto opts=value.value<fs::ga::ViewOptions>();
        auto all=id;
        if(opts.scene)for(auto& key:opts.ids)if(opts.scene->panels.contains(key))all.append(key);
        for(auto* view:views_){view->setProperty("interiorOptions",value);view->setEquipmentSelection(all);}
    };
    layers_->onSelectLayerGeometry=[this](const QSet<fs::EntityId>& layers){
        selectedLayerRoots_.clear();
        const auto m=session_.model();if(!m||(session_.busy()&&!session_.editingLayerList()))return;
        QSet<fs::EntityId> faces;
        for(const auto& f:m->faces)if(layers.contains(f.layer))faces.insert(f.id);
        if(faces.isEmpty()){selectEntities(selectionKind_,{});if(!layers.isEmpty())selectedLayerRoots_.insert(layers_->selectedLayerId());return;}
        if(selectionKind_!=HullEntity::Face)setSelectionKind(HullEntity::Face);
        selectEntities(HullEntity::Face,faces);
        selectedLayerRoots_.insert(layers_->selectedLayerId());
    };
    for(auto* view:views_){
        view->linkPlacementViews(views_);
        view->onMountPick=[this](std::optional<fs::mount::Hit> hit){
            if(layers_->acceptMountPick)layers_->acceptMountPick(hit);
        };
        view->onPickEquipment=[this](const QString& id,bool append){
            if(id.isEmpty()&&layerDialog_&&layerDialog_->isVisible()&&layerDialog_->property("objectPage").toBool())return;
            layers_->selectEquipment(id,append);
        };
        view->onMoveEquipment=[this](const fs::ModelSnapshot& base,const QJsonObject& a){
            layers_->onArrangement(base,fs::arr::syncReflections(a));
        };
    }
    layers_->onVisibilityPreview=[this]{
        const auto changes=layers_->projectedVisibilityChanges();
        for(auto* view:views_)view->setLayerVisibilityPreview(changes);
        if(stationCanvas_)stationCanvas_->setLayerVisibilityPreview(changes);
    };
    layers_->onMismatch=[this]{session_.dropQueuedLayerCommands();};
    layers_->onDeleteLayer=[this](fs::EntityId id){deleteLayer(id);};
    layers_->onMoveLayer=[this](fs::EntityId id,int index){session_.manageLayers("move",{{"layer_id",double(id)},{"index",index}});};
    layers_->onControlNetChanged=[this](fs::EntityId id,bool show){
        if(show)hiddenControlLayers_.remove(id);else hiddenControlLayers_.insert(id);
        for(auto* view:views_)view->setHiddenControlLayers(hiddenControlLayers_);
        if(stationCanvas_)stationCanvas_->setHiddenControlLayers(hiddenControlLayers_);
        selectPoints(views_[0]->selectedPoints());
    };
    auto* split = new QSplitter; split->addWidget(tabs_); split->addWidget(side);
    split->setStretchFactor(0, 1); split->setStretchFactor(1, 0); split->setSizes({1140, 300}); setCentralWidget(split);
    side->hide();buildStudioShell();layoutViews();
    session_.onFirstFrame=[this](std::shared_ptr<const fs::ModelSnapshot> model){
        loadDisplayDefaults();
        const auto shown=withDisplayDefaults(model);
        for(auto* view:views_)view->setSnapshot(model,shown);
    };
    session_.onBatchHistoryPreview=[this,sectionPreview](std::shared_ptr<const fs::ModelSnapshot> target){
        if(suspendedExitUi_||!submittedDisplay_.isEmpty()||!queuedDisplay_.isEmpty()||views_.front()->snapshot()!=session_.model())return;
        if(std::any_of(views_.begin(),views_.end(),[](auto* v){return !v->editingEnabled();}))return;
        sectionPreview->hold();releasedCurvePositions_.clear();
        for(auto* v:views_){v->setPendingPointMoves({});v->setMoveSectionPreview({});}
        historyPreview_=std::move(target);
        curveEditMotion_.reset();
        for(auto* view:views_){view->setEditingEnabled(false);view->setCurveEditMotion({});view->setSnapshot(historyPreview_,withDisplayDefaults(historyPreview_),false,layers_->projectedVisibilityChanges());}
    };
    session_.drawingOnDemand=[this,rememberFiles]{return (rememberFiles||property("defer_edit_drawing").toBool())&&
        !linesDialog_->isVisible();};
    session_.onUpdated = [this,sectionPreview] {
        if(suspendedExitUi_){deferredExitRefresh_=true;return;}
        if(session_.property("publishing_startup_annotations").toBool()){
            const auto model=session_.model();
            const auto presentation=displayModel();
            for(auto* view:views_)view->setStartupAnnotations(model,presentation);
            if(stationCanvas_&&stationEditor_->isVisible())refreshStationEditor();
            return;
        }
        if(session_.waitingForMoveUndo()&&historyPreview_)return;
        updateModel();
        if(session_.ready())sectionPreview->setSource(QFileInfo(session_.modelPath()).dir().filePath("native-input.json"),
            session_.model(),!property("disable_drag_preparation").toBool(),!property("disable_drag_original_preparation").toBool());
        else sectionPreview->setSource({}, {}, false);
    };
    session_.onStateChanged = [this] {
        if(!suspendedExitUi_)updateState();
        if(!session_.busy()&&save_->property("save_after_edit").isValid()){
            // Allow publication and any queued edits to finish. Multiple keypresses
            // while editing represent one save of this particular document.
            QTimer::singleShot(0,this,[this]{
                if(session_.busy())return;
                const auto document=save_->property("save_after_edit").toString();
                save_->setProperty("save_after_edit",{});
                if(!document.isEmpty()&&session_.ready()&&session_.model()->documentId==document)
                    save_->trigger();
            });
        }
        const bool publishing=session_.busy()&&session_.publishingPointEdit();
        for(auto* view:views_)view->setHandlePublicationPending(publishing);
        if(stationCanvas_)stationCanvas_->setHandlePublicationPending(publishing);
        if(!session_.busy()){
            for(auto* view:views_)view->resumePointNudge();
            if(stationCanvas_)stationCanvas_->resumePointNudge();
        }
        if(!session_.busy()&&(documentExit_==DocumentExit::Save||documentExit_==DocumentExit::Discard))
            QTimer::singleShot(0,this,&MainWindow::continueDocumentExit);
    };
    session_.onError = [this,sectionPreview](const QString& message) {
        save_->setProperty("save_after_edit",{});
        if(pointPopup_&&std::exchange(pointPopup_->editBase,{})){
            pointPopup_->undoQueued=false;
            if(const auto model=session_.model())
                if(const auto* point=model->point(pointPopup_->pointId()))
                    pointPopup_->refreshProperties(point->name,point->vertexType);
        }
        appendageSource_.reset();
        if(auto done=std::exchange(faceRepairResult_,{}))done(false);
        if(historyPreview_){updateModel();}
        sectionPreview->hold();
        releasedCurvePositions_.clear();
        for(auto* view:views_){view->discardDeferredHandle();view->cancelPointNudge();view->setPendingPointMoves({});view->setMoveSectionPreview({});}
        if(stationCanvas_){stationCanvas_->discardDeferredHandle();stationCanvas_->cancelPointNudge();stationCanvas_->setPendingPointMoves({});stationCanvas_->setMoveSectionPreview({});}
        followPointPopup();
        const bool restoreUndoPopup=placementUndos_&&pointPopup_&&pointPopup_->property("placement_undo_hidden").toBool()&&pointPopup_->pointId()==selected_;
        placedTail_.clear();placementUndos_=0;placementUndoRunning_=false;
        cancelDocumentExit();pendingNewPointAfter_=0;placementSource_.reset();pendingPointView_.clear();waitingPlacements_.clear();submittingPlacement_.reset();updatePlacementPreview();
        if(restoreUndoPopup&&selectedPointView_&&selected_&&session_.ready()&&!pointPopup_->isVisible())showPointPopup(selectedPointView_,selected_);
        if(layers_)layers_->discardPredictions();
        if(linesDialog_->isVisible())linesLayers_->restoreLinesPlanChecks();
        if(sections_)sections_->discardPending();showError(message,true);
    };
    session_.onCompleted = [this](const QString& method) { operationCompleted(method); };
    session_.onFileCommitted=[this](const QString& path){if(!workflow_)rememberFile(path);};
    session_.makeSavePreview=[this](std::shared_ptr<const fs::ModelSnapshot> model){return modelPreview(std::move(model),preferenceAppearance(preferences_));};
    session_.onHydroDefaults=[this](const QJsonObject& defaults){
        if(hydroMode_=="cross"){
            if(!stabilityDialog_){
                stabilityDialog_=new HydroDialog(session_,hydroMode_,defaults,workflow_,this);
                stabilityDocument_=session_.model()->documentId;stabilityRevision_=session_.model()->revision;
                stabilityDialog_->onBackground=[this]{QTimer::singleShot(0,this,[this]{updateStabilityBall(true);});};
            }
            showStability();return;
        }
        HydroDialog dialog(session_,hydroMode_,defaults,workflow_,this);hydroDialog_=&dialog;
        if(hydroMode_=="table")dialog.addAction(save_);
        runStudioDialog(dialog);hydroDialog_=nullptr;
        if(hydroWorkflow_)QTimer::singleShot(0,this,[this]{hydroStep("closed");});
    };
    session_.onHydrostatics=[this](const QJsonObject& result){
        if(result["mode"]=="cross"&&stabilityDialog_){
            stabilityDialog_->receive(result);stabilityUnread_=!stabilityDialog_->isVisible();stabilityFailed_=result["cancelled"].toBool();updateStabilityBall();
        }else if(hydroDialog_)hydroDialog_->receive(result);
    };
    session_.onHydroProgress=[this](const QJsonObject& progress){if(stabilityDialog_&&session_.hydroRunningMode()=="cross"){stabilityDialog_->showProgress(progress);updateStabilityBall();}};
    session_.onPlates=[this](const QJsonObject& result){if(platesDialog_)platesDialog_->receive(result);};
    session_.onCad=[this](const QJsonObject& result){if(exchangeDialog_)exchangeDialog_->receiveCad(result);};
    session_.onPerformance=[this](const QJsonObject& result,bool defaults){
        if(performanceDialog_){performanceDialog_->receive(result,defaults);return;}
        if(!defaults)return;
        PerformanceDialog dialog(session_,result,workflow_,this);performanceDialog_=&dialog;
        runStudioDialog(dialog);performanceDialog_=nullptr;
        if(!workflow_)preferences_=QCoreApplication::instance()->property("freeship.preferences").toJsonObject();
        if(performanceWorkflow_)QTimer::singleShot(0,this,[this]{performanceStep("closed");});
    };
    updateState(); updateCoordinates();
    bindUiRefresh(this,[this]{refreshCalculationIdentity();updateCalculationBalls();});
    if(rememberFiles)loadPreferences(PreferencesStore::defaultFilename());
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    delete openFoamDialog_.data();
    for(const auto& task:calculationWindows_){
        if(task->session){task->session->onCompleted={};task->session->onStateChanged={};task->session->onError={};
            task->session->onHydroDefaults={};task->session->onHydrostatics={};task->session->onHydroProgress={};task->session->onPerformance={};task->session->onPlates={};}
        delete task->dialog.data();delete task->ball.data();delete task->session.data();
    }
    calculationWindows_.clear();hydroDialog_=nullptr;performanceDialog_=nullptr;platesDialog_=nullptr;stabilityDialog_=nullptr;stabilityBall_=nullptr;
    session_.onBatchHistoryPreview={};session_.onFirstFrame={};session_.onUpdated = {}; session_.onStateChanged = {}; session_.onError = {}; session_.onCompleted = {};session_.onFileCommitted={};
    session_.onHydroDefaults={};session_.onHydrostatics={};session_.onHydroProgress={};
    session_.onPerformance={};session_.onPlates={};session_.onCad={};
}
QJsonObject MainWindow::dragPreparationState() const {
    const auto* preview=dynamic_cast<MoveSectionPreview*>(findChild<QObject*>("move_section_preview"));
    return preview?preview->preparation():QJsonObject{};
}
void MainWindow::configureEditableView(HullView* view,MoveSectionPreview* sectionPreview){
    view->onSelectionChanged = [this,view](QSet<fs::EntityId> ids) {
        repeatOpensProperties_=selectedPointView_==view && pointPopup_ && pointPopup_->isVisible();
        if(!repeatOpensProperties_)pointPropertiesPage_=false;
        selectedLayerRoots_.clear();
        if(selectionKind_!=HullEntity::Point){selectionKind_=HullEntity::Point;entitySelection_.clear();for(auto* canvas:views_)canvas->setSelectedEntities({});}
        selectPoints(std::move(ids),view);
    };
    view->onRepeatPointClick=[this,view](fs::EntityId id){
        if(!repeatOpensProperties_||id!=selected_||selectionKind_!=HullEntity::Point||session_.busy())return;
        pointPropertiesPage_=!pointPropertiesPage_;showPointPopup(view,id);
    };
    view->onTransformPreview=[this,view,sectionPreview](const QVector<fs::PointMove>& points){
        const QString path=QFileInfo(session_.modelPath()).dir().filePath("native-input.json");
        const bool measure=property("measure_drag_preview").toBool();
        if(view==stationCanvas_){
            if(const auto* row=stationTable_->item(stationTable_->currentRow(),0))
                sectionPreview->request(path,view->snapshot(),points,1,row->data(Qt::UserRole).toDouble(),
                                        false,{},measure,!view->keyboardPointMove(),row->data(Qt::UserRole+1).toInt());
            return;
        }
        const auto p=view->pointMoveAnchor();const auto projection=view->projection();
        const int kind=projection==HullProjection::Profile?2:projection==HullProjection::Plan?3:1;
        sectionPreview->request(path,view->snapshot(),points,kind,kind==2?p.y:kind==3?p.z:p.x,
                                view->axisPointMove(),view->selectedPoints(),measure,!view->keyboardPointMove());
        const bool deferPaint=!view->keyboardPointMove();
        for(auto* other:views_)if(other&&other!=view)other->setPendingPointMoves(points,deferPaint);
        if(stationCanvas_&&stationCanvas_!=view&&stationEditor_->isVisible())stationCanvas_->setPendingPointMoves(points);
    };
    view->onDragRasterTargetChanged=[this,view,sectionPreview]{
        if(view!=stationCanvas_)sectionPreview->originalTargetChanged();
    };
    view->onPointMovePreviewChanged=[this]{followPointPopup();};
    view->canSubmitPointNudge=[this]{return session_.ready()&&!session_.busy()&&documentExit_==DocumentExit::None;};
    view->onPointNudgeStepChanged=[this](double metres){
        for(auto* canvas:views_)canvas->setPointNudgeStep(metres);
        if(stationCanvas_)stationCanvas_->setPointNudgeStep(metres);
        if(!preferencesStore_)return;
        QSettings settings(preferencesStore_->filename()+".views.ini",QSettings::IniFormat);
        settings.setValue("modeling/nudge_step_metres",metres);
        settings.sync();
        if(settings.status()!=QSettings::NoError)
            showStatusMessage(uiText("无法保存微调步长。"),StudioMessageRole::Warning);
    };
    view->pointNudgeObstruction=[this,view]{
        return pointPopup_&&pointPopup_->isVisible()&&pointPopup_->window()==view->window()
            ?QRect(view->mapFromGlobal(pointPopup_->mapToGlobal(QPoint())),pointPopup_->size()):QRect{};
    };
    view->onPointsMoved = [this,view,sectionPreview](QVector<fs::PointMove> moves) {
        if(session_.busy()||!session_.ready()||!view->snapshot()||view->snapshot()->documentId!=session_.model()->documentId ||
           view->snapshot()->revision!=session_.model()->revision){
            sectionPreview->hold();
            for(auto* canvas:views_){canvas->setPendingPointMoves({});canvas->setMoveSectionPreview({});}
            if(stationCanvas_){stationCanvas_->setPendingPointMoves({});stationCanvas_->setMoveSectionPreview({});}
            followPointPopup();
            return;
        }
        // Drop the gesture overlay now; ignore any in-flight preview for this gesture.
        sectionPreview->hold();
        for(auto* canvas:views_){canvas->retainReleasedCreases();canvas->setDragSectionComparison({});}
        // Keep the released control net on screen while the worker rebuilds the hull.
        for(const auto& move:moves)releasedCurvePositions_.insert(move.id,move.position);
        for(auto* canvas:views_)canvas->setPendingPointMoves(moves);
        if(stationCanvas_){stationCanvas_->setPendingPointMoves(moves);stationCanvas_->setMoveSectionPreview({});}
        followPointPopup();
        if(!session_.movePoints(moves)){
            sectionPreview->hold();
            releasedCurvePositions_.clear();
            for(auto* canvas:views_){canvas->setPendingPointMoves({});canvas->setMoveSectionPreview({});}
            if(stationCanvas_)stationCanvas_->setPendingPointMoves({});
            followPointPopup();
        }
    };
    view->onEditRejected = [this](const QString& message) { showStatusMessage(message,StudioMessageRole::Warning); };
    view->onRepeatEntityClick=[this,view](HullEntity kind,fs::EntityId id,QPoint at){showEntityPopup(view,kind,id,at);};
    view->onEntitySelectionChanged=[this,view](HullEntity kind,QSet<fs::EntityId> ids){
        selectEntities(kind,std::move(ids));
        selectedLayerRoots_.clear();
        if(kind==HullEntity::Face&&view->selectionKind()==HullEntity::Layer)
            if(auto model=session_.model())for(const auto& face:model->faces)
                if(entitySelection_.contains(face.id))selectedLayerRoots_.insert(face.layer);
        delete_->setData(kind==HullEntity::Face&&view->selectionKind()==HullEntity::Layer&&!entitySelection_.isEmpty());
    };
    view->onBackgroundAction=[this,view](const QString& operation,QPointF position){backgroundAction(view,operation,position);};
    view->onBackgroundChanged=[this,view](const QJsonObject& changes){
        if(view->snapshot()==session_.model()&&session_.ready()&&!session_.busy())session_.editBackground(view->backgroundView(),"update",{{"changes",changes}});
    };
    view->onFlowPlacementEnded=[this]{endFlowline();};
    view->onPointPlacementEnded=[this]{endPointPlacement();};
    view->onPointCreationRequested=[this,view](fs::Vec3 p){
        if(placementUndos_||!session_.ready())return;
        if(session_.busy()){
            if(submittingPlacement_ && placementSource_ && placementSource_->documentId==session_.model()->documentId){waitingPlacements_.append({view,p});updatePlacementPreview();}
            return;
        }
        submitPlacement(view,p);
    };
    view->onViewAction=[this,view](const QString& action){viewAction(view,action);};
    view->onViewSettingsChanged=[this,view](const QString&){refreshLightDialog(view);};
    if(view->projection()==HullProjection::Perspective)
        view->onOrbitGestureCompleted=[this]{finishRotationGuide(true);};
    view->onFlowRequested=[this](int projection,QPointF source){session_.editAuxiliary("create_flow",{{"view",projection},{"source",QJsonArray{source.x(),source.y()}}});};
}

void MainWindow::updateModel() {
    const auto changed=coordinatesChanged_;
    const std::array<double,3> draft{coordinates_[0]->value(),coordinates_[1]->value(),coordinates_[2]->value()};
    const auto model = session_.model(); const bool fresh = shownDocument_ != model->documentId;
    if(laminateDialog_)laminateDialog_->setModel(model);
    if(moldToolingDialog_)moldToolingDialog_->setModel(model,session_.sourcePath());
    for(auto* dialog:findChildren<QDialog*>(QStringLiteral("StationComparison")))
        if(auto* comparison=dynamic_cast<StationComparisonDialog*>(dialog))
            comparison->updateCurrentHull(model,QFileInfo(session_.modelPath()).dir().filePath("native-input.json"),
                                          session_.calculationStatePath());
    if(sections_&&shownUnits_!=model->units)
        for(auto* dialog:sections_->findChildren<QDialog*>(QStringLiteral("StationTemplates")))
            if(auto* templates=dynamic_cast<StationTemplateDialog*>(dialog))templates->updateProjectUnits(*model);
    if(!calculationWindows_.contains("hydro:cross")&&stabilityDialog_&&!hasPendingStudioDialog(stabilityDialog_)&&
       (stabilityDocument_!=model->documentId||stabilityRevision_!=model->revision)){
        if(hydroDialog_==stabilityDialog_)hydroDialog_=nullptr;
        stabilityDialog_->onBackground={};stabilityDialog_->hide();stabilityDialog_->deleteLater();stabilityDialog_=nullptr;
        stabilityUnread_=false;if(stabilityBall_)stabilityBall_->dismiss();
    }
    refreshCalculationIdentity();
    if(pointPopup_&&pointPopup_->isVisible()){
        if(pointPopupDocument_!=model->documentId||!model->point(pointPopup_->pointId()))pointPopup_->hide();
        else if(pointPopupRevision_!=model->revision){
            const auto before=views_.front()->snapshot();
            if(selectedPointView_&&pointPopup_->pointId()==selected_&&before&&before->revision==pointPopupRevision_&&
               (session_.publishingPointEdit()||pointPopup_->editBase)){
                pointPopupRevision_=model->revision;
                const auto* point=model->point(selected_);
                pointPopup_->refreshProperties(point->name,point->vertexType);
            }else pointPopup_->hide();
        }
    }
    if (fresh) {loadDisplayDefaults();selection_.clear();selectionOrder_.clear();pointSelectionHasBatchOrder_=false;hiddenControlLayers_.clear();endFlowline();endPointPlacement();clearDisplayChanges();}
    // The committed import enables reference curves in this document. A restored
    // local setting must not mask that change, and its stored value stays intact.
    if(session_.publishingReferenceCurveImport()&&model->showMarkers)restoredDisplay_.remove("show_markers");
    const auto presentation=displayModel();
    layers_->setSnapshot(model,session_.historyStates(),session_.layerIdHighWater());
    const auto changes=layers_->projectedVisibilityChanges();
    const auto previous=views_.front()->snapshot();
    const bool confirmedPreview=historyPreview_&&previous==historyPreview_&&model->sameDrawing(*previous)&&session_.lastLoadTimings()["ui_batch_history_reused"].toBool();
    const bool replaying=bool(historyPreview_);historyPreview_.reset();
    if(replaying)for(auto* view:views_)view->setEditingEnabled(true);
    const bool pointEdit=!replaying&&previous&&session_.publishingPointEdit()&&fs::curveEdit::onlyPointPositionsChanged(*previous,*model);
    const bool referencesMoved=!replaying&&previous&&fs::curveEdit::horizontalReferencesChanged(*previous,*model);
    const bool retainedDrag=pointEdit&&!releasedCurvePositions_.isEmpty();
    bool startCurveMotion=false;
    if(!retainedDrag&&(pointEdit||referencesMoved)&&std::any_of(views_.begin(),views_.end(),[](const HullView* view){return view->curveEditMotionEnabled();})){
        const auto displayedSections=views_.front()->moveSectionPreview();
        if(displayedSections && pointEdit){auto shown=*previous;shown.sections=*displayedSections;
            curveEditMotion_=fs::curveEdit::Motion::between(shown,*model,releasedCurvePositions_,{},true);
        }else curveEditMotion_=fs::curveEdit::Motion::between(*previous,*model,releasedCurvePositions_,curveEditMotion_,pointEdit);
        startCurveMotion=bool(curveEditMotion_);
    }else if(retainedDrag||fresh||!session_.drawingUnchanged())curveEditMotion_.reset();
    releasedCurvePositions_.clear();
    for(auto* view:views_){
        view->setSnapshot(model,presentation,confirmedPreview||session_.drawingUnchanged(),changes);
        view->setCurveEditMotion(curveEditMotion_);
    }
    if (!fresh) selection_ = views_.front()->selectedPoints();
    fs::EntityId createdPoint=0;
    if(pendingNewPointAfter_){
        if(placementSource_ && placementSource_->documentId==model->documentId && model->points.size()==placementSource_->points.size()+1){
            // The topology backend appends the new point; never guess its identity from its coordinates.
            const auto id=model->points.back().id;if(!placementSource_->point(id))createdPoint=id;
        }
        submittingPlacement_.reset();if(!createdPoint)waitingPlacements_.clear();
        if(createdPoint){placedTail_.append(createdPoint);while(placedTail_.size()>512)placedTail_.removeFirst();selection_={createdPoint};}
        pendingNewPointAfter_=0;placementSource_.reset();
    }
    if(!createdPoint && (fresh||!previous||previous->revision!=model->revision)){
        if(!fresh&&placementUndoRunning_&&!placedTail_.isEmpty()&&!model->point(placedTail_.last())){
            placedTail_.removeLast();--placementUndos_;placementUndoRunning_=false;
        }else{placedTail_.clear();placementUndos_=0;placementUndoRunning_=false;}
    }
    updatePlacementPreview();
    lines_->setScene(session_.scene(), fresh || shownUnits_ != model->units);
    if(linesDialog_->isVisible())linesLayers_->setModel(model);
    shownDocument_ = model->documentId; shownUnits_ = model->units;
    if(sections_)sections_->setSnapshot(model,session_.historyStates());
    if(stationEditor_&&stationEditor_->isVisible())refreshStationEditor();
    selectPoints(selection_);
    if(createdPoint&&pendingPointView_){selectedPointView_.clear();if(!placementUndos_&&waitingPlacements_.isEmpty()&&pendingPointView_->pointPlacement()){selectedPointView_=pendingPointView_;showPointPopup(pendingPointView_,createdPoint);}pendingPointView_.clear();}
    else followPointPopup();
    if(selectionKind_!=HullEntity::Point){
        const bool pickedByLayer=!fresh&&delete_->data().toBool();
        selectEntities(selectionKind_,fresh?QSet<fs::EntityId>{}:entitySelection_);
        delete_->setData(pickedByLayer&&!entitySelection_.isEmpty());
    }
    if(appendageSource_)selectGeneratedAppendage(*model);
    if(preferencesPending_){for(size_t i=0;i<3;++i){QSignalBlocker block(coordinates_[i]);coordinates_[i]->setValue(draft[i]);}coordinatesChanged_=changed;}
    if(startCurveMotion)curveEditMotion_->start();
}
void MainWindow::updateState() {
    save_->setProperty("studio_opens_dialog",session_.sourcePath().isEmpty());
    for (auto* action : findChildren<QAction*>()) {
        if (action->property("file_operation") == "resume_current") {
            const bool canResume = session_.canResumeCurrent();
            action->setVisible(canResume);
            action->setEnabled(canResume);
        }
    }
    if(preferencesAction_)preferencesAction_->setEnabled(!session_.busy());
    if(exchangeDialog_)exchangeDialog_->refreshState();
    for(auto* a:exchangeActions_)a->setEnabled(!session_.busy()&&(a->property("importing").toBool()||session_.ready()));
    if(performanceDialog_)performanceDialog_->refreshState();
    if(platesDialog_)platesDialog_->refreshState();
    if(platesAction_)platesAction_->setEnabled(session_.ready());
    const bool laminateReady=session_.ready()&&!session_.model()->isCachedPreview();
    if(laminateAction_)laminateAction_->setEnabled(laminateReady);
    if(auto* a=findChild<QAction*>("GeneralDesignAction",Qt::FindChildrenRecursively)){
        a->setEnabled(laminateReady&&!session_.busy());
        syncGeneralDesign(this,session_);
        if(sections_)syncConstructionFrames(sections_,session_);
    }
    if(laminateDialog_)laminateDialog_->setAvailable(laminateReady&&!session_.busy());
    if(moldToolingAction_)moldToolingAction_->setEnabled(laminateReady&&!session_.busy());
    if(moldToolingDialog_){
        if(!session_.ready())moldToolingDialog_->setModel({});
        moldToolingDialog_->setAvailable(laminateReady&&!session_.busy());
        moldToolingDialog_->setPackageSource(session_.sourcePath(),session_.sourceFileSha256(),
                                            laminateReady&&!session_.busy()&&!session_.modified());
    }
    for(auto* action:performanceActions_)action->setEnabled(session_.ready());
    if(openFoamAction_)openFoamAction_->setEnabled(session_.ready()&&!session_.busy()&&!session_.model()->isCachedPreview());
    if(hydroDialog_)hydroDialog_->refreshState();
    updateStabilityBall();
    for(auto* action:hydroActions_)action->setEnabled(session_.ready());
    const bool ready = session_.ready(), idle = !session_.busy(); open_->setEnabled(true);
    if(placePoint_)placePoint_->setEnabled(ready&&idle);
    // The dialog can show the last committed snapshot while an edit is pending.
    // Mutation controls are enabled independently after publication.
    if(layerProperties_)layerProperties_->setEnabled(ready);
    project_->setEnabled(ready); layers_->setEditingEnabled(ready && idle,ready&&session_.canQueueLayerEdits());
    if(activeProject_){
        const auto model=session_.model();
        if(model&&!activeProject_->matchesDocument(*model)){
            activeProject_->QDialog::reject();
        }else if(ready&&idle){
            if(!activeProject_->matchesRevision(*model)||activeProject_->property("project_waiting").toBool()){
                activeProject_->refreshSnapshot(*model);activeProject_->setEditingEnabled(true);
            }
        }else if(!activeProject_->property("project_waiting").toBool())activeProject_->setEditingEnabled(false);
    }
    if(sections_)sections_->setEditingEnabled(ready&&(idle||session_.canQueueSectionEdits()));
    if(sectionsAction_)sectionsAction_->setEnabled(ready);
    compareModels_->setEnabled(ready && idle);
    updateDisplayControls();
    if(addCurve_)addCurve_->setEnabled(ready&&idle&&selectionKind_==HullEntity::Edge&&!entitySelection_.isEmpty());
    if(addFlow_)addFlow_->setEnabled(ready&&idle);
    const auto transformed=transformPoints();
    updateModelingActions();
    const auto limits=selectionLimits(ready&&idle?session_.model().get():nullptr,selection_);
    const auto group=selectionKind_==HullEntity::Point?limits:selectionLimits(ready&&idle?session_.model().get():nullptr,transformed);
    for(int i=0;i<5;++i)if(auto* action=advancedActions_[i])action->setEnabled(
        ready&&idle&&group.movableCount>0&&(i<3||(group.movableCount==transformed.size()&&
        ((i==3&&selectionKind_==HullEntity::Edge)||(i==4&&selectionKind_==HullEntity::Face)))));
    undo_->setEnabled((!idle&&pointPopup_&&pointPopup_->editBase&&!pointPopup_->undoQueued)||session_.canUndoMovingBatch()||
                      canUndoPlacement()||(idle&&session_.canUndo())||session_.editingSections()||session_.editingLayerList());
    redo_->setEnabled((idle&&session_.canRedo())||session_.editingSections()||session_.editingLayerList());
    if(linesAction_)linesAction_->setEnabled(bool(session_.model()));
    linesPng_->setEnabled(ready&&idle); dxf_->setEnabled(ready && idle);
    linesLayers_->setEnabled(ready&&(idle||session_.editingLayerList()));
    if(idle&&linesDialog_->isVisible())linesLayers_->restoreLinesPlanChecks();
    const bool editable=ready&&idle&&(selection_.size()==1?limits.found==1&&!limits.locked:limits.movableCount>0);
    for (auto* coordinate : coordinates_) coordinate->setEnabled(editable);
    if(pointPopup_){const auto* p=ready?session_.model()->point(pointPopup_->pointId()):nullptr;pointPopup_->setEditingEnabled(idle&&p,p&&!p->locked,p&&p->batchMovable);}
    apply_->setEnabled(editable);
    if(addFace_) {
        addFace_->setEnabled(ready&&idle&&selectionOrder_.size()>=3);
        crease_->setEnabled(ready&&idle&&selectionKind_==HullEntity::Edge&&!entitySelection_.isEmpty());
        smooth_->setEnabled(crease_->isEnabled());
        assignLayer_->setEnabled(ready&&idle&&selectionKind_==HullEntity::Face&&!entitySelection_.isEmpty());
        delete_->setEnabled(ready&&idle&&(selectionKind_==HullEntity::Point?!selection_.isEmpty():!entitySelection_.isEmpty()));
        const bool pointSelection=ready&&idle&&selectionKind_==HullEntity::Point;
        lock_->setEnabled(pointSelection&&limits.found>limits.lockedCount);
        unlock_->setEnabled(pointSelection&&limits.locked);
    }
    updateStationEditorActions();
    updateDocumentTitle();
    if (session_.busy()) statusBar()->showMessage(uiText(session_.model() ? "正在更新模型…" : "正在打开船模…"));
}
QString MainWindow::documentDisplayPath() const {
    if(!session_.sourcePath().isEmpty())return session_.sourcePath();
    if(!session_.recoveryOrigin().isEmpty())return session_.recoveryOrigin();
    if(!session_.pendingFilePath().isEmpty())return session_.pendingFilePath();
    if(encodingDialog_)return encodingDialog_->property("fbm_path").toString();
    return documentPathHint_;
}
void MainWindow::updateDocumentTitle(){
    QString name=QDir::toNativeSeparators(documentDisplayPath());
    if(session_.sourcePath().isEmpty()&&!session_.recoveryOrigin().isEmpty())name+=uiText("（恢复副本）");
    if (name.isEmpty()) name = uiText("未命名船模");
    setWindowTitle(name + (session_.modified() ? " *" : ""));
}
void MainWindow::selectPoint(fs::EntityId id) {
    selectPoints(id ? QSet<fs::EntityId>{id} : QSet<fs::EntityId>{});
}
void MainWindow::showStatusMessage(const QString& message){showStatusMessage(message,StudioMessageRole::Feedback);}
QWidget* MainWindow::workspaceOverlayHost()const{
    // QSplitter automatically turns direct child widgets into panes. Overlay
    // children belong to the existing canvas page, never the outer splitter.
    return tabs_?(tabs_->currentWidget()?tabs_->currentWidget():tabs_):nullptr;
}
void MainWindow::showStartupRestoreWarning(const QString& message){
    statusBar()->showMessage(message);
    auto* host=workspaceOverlayHost();if(!host)return;
    if(statusNotice_)statusNotice_->dismiss();
    if(!startupRestoreNotice_)startupRestoreNotice_=new CanvasNotice(host,true);
    startupRestoreNotice_->present(message,StudioMessageRole::Warning);
}
void MainWindow::showStatusMessage(const QString& message,StudioMessageRole role){
    statusBar()->showMessage(message);
    if(startupRestoreNotice_)startupRestoreNotice_->dismiss();
    auto* host=workspaceOverlayHost();if(!host)return;
    if(!statusNotice_)statusNotice_=new CanvasNotice(host);
    statusNotice_->present(message,role);
}
void MainWindow::resizeEvent(QResizeEvent* event){QMainWindow::resizeEvent(event);QTimer::singleShot(0,this,[this]{updateStabilityBall();});}
void MainWindow::selectPoints(QSet<fs::EntityId> ids,HullView* source) {
    const auto old=selected_;
    // Group handles and the group dialog select members together. Selecting an
    // individual point must still allow editing its own coordinates/properties.
    // The views filter hidden and missing points without emitting callbacks.
    views_.front()->setSelectedPoints(std::move(ids)); selection_ = views_.front()->selectedPoints();
    if(selection_.size()<2)pointSelectionHasBatchOrder_=false;
    selectionOrder_.erase(std::remove_if(selectionOrder_.begin(),selectionOrder_.end(),[this](auto id){return !selection_.contains(id);}),selectionOrder_.end());
    if(selectionOrder_.size()!=selection_.size()){
        auto added=(selection_-QSet<fs::EntityId>(selectionOrder_.cbegin(),selectionOrder_.cend())).values();
        if(added.size()>1)pointSelectionHasBatchOrder_=true;
        std::sort(added.begin(),added.end());selectionOrder_.append(added);
    }
    selected_ = selection_.size() == 1 ? *selection_.begin() : 0;
    if(old!=selected_||!selected_)pointPropertiesPage_=false;
    if(!selected_){selectedPointView_.clear();if(pointPopup_)pointPopup_->hide();}
    for (auto* view : views_) view->setSelectedPoints(selection_);
    if(stationCanvas_&&stationEditor_->isVisible())stationCanvas_->setSelectedPoints(selection_);
    if(auto* preview=dynamic_cast<MoveSectionPreview*>(findChild<QObject*>("move_section_preview")))
        preview->setOriginalSelection(selection_);
    updateCoordinates(); updateState();
    const bool selectedInView=source&&(source!=selectedPointView_||!pointPopup_||!pointPopup_->isVisible());
    if(selected_ && selectionKind_==HullEntity::Point && !pendingPointView_ && (selectedInView || old!=selected_)){
        selectedPointView_=source?source:views_[3];showPointPopup(selectedPointView_,selected_);
    }
}
void MainWindow::editProject() {
    if (!session_.ready()) return;
    if(activeProject_){activeProject_->raise();activeProject_->activateWindow();return;}
    ProjectDialog dialog(*session_.model(), this);
    if(auto* checks=dynamic_cast<EquipmentClearancePanel*>(layers_->findChild<QWidget*>("object_clearance_panel")))
        checks->bindProject(dialog.findChild<QDoubleSpinBox*>("project_minimum_gap_mm"));
    dialog.setAttribute(Qt::WA_DontShowOnScreen,workflow_||startupProbe_);
    activeProject_=&dialog;dialog.setEditingEnabled(!session_.busy());
    dialog.onApply=[this,&dialog](const QJsonObject& patch){
        return session_.ready()&&!session_.busy()&&dialog.matchesRevision(*session_.model())&&session_.updateProject(patch);
    };
    dialog.onMetricDisplayUnit=[this](const QString& symbol){return saveMetricModelingLengthUnit(symbol);};
    runStudioDialog(dialog);
    activeProject_.clear();
}
QString MainWindow::saveMetricModelingLengthUnit(const QString& symbol){
    if(!preferencesStore_)return uiText("偏好设置的保存位置不可用。");
    try{
        PreferencesStore store(preferencesStore_->filename());
        auto values=store.read();
        values["metric_modeling_length"]=symbol;
        store.save(values);
        activatePreferences(values);
        preferences_["metric_modeling_length"]=symbol;
        refreshModelingLengthUnit();
        if(workspace_)for(auto* document:workspace_->documents()){
            if(document==this||!document->preferencesStore_||
               document->preferencesStore_->filename()!=store.filename())continue;
            document->preferences_["metric_modeling_length"]=symbol;
            document->refreshModelingLengthUnit();
        }
        return {};
    }catch(const std::exception& error){
        return QString::fromUtf8(error.what());
    }
}
void MainWindow::refreshModelingLengthUnit(){
    updateCoordinates();
    if(activeProject_)activeProject_->refreshLengthUnit();
    if(layers_&&session_.model())layers_->setSnapshot(session_.model(),session_.historyStates(),session_.layerIdHighWater());
    if(sections_)sections_->refreshLengthUnit();
    for(auto* dialog:findChildren<QDialog*>(QString{},Qt::FindDirectChildrenOnly)){
        if(auto* hydro=dynamic_cast<HydroDialog*>(dialog))hydro->refreshLengthUnit();
        else if(auto* performance=dynamic_cast<PerformanceDialog*>(dialog))performance->refreshLengthUnit();
    }
    for(auto* dialog:findChildren<QDialog*>(QStringLiteral("StationComparison")))
        if(auto* comparison=dynamic_cast<StationComparisonDialog*>(dialog))comparison->refreshLengthUnit();
    if(sections_)for(auto* dialog:sections_->findChildren<QDialog*>(QStringLiteral("StationTemplates")))
        if(auto* templates=dynamic_cast<StationTemplateDialog*>(dialog))templates->refreshLengthUnit();
    if(stationEditor_&&stationEditor_->isVisible())refreshStationEditor();
    if(pointPopup_&&pointPopup_->isVisible()&&selectedPointView_&&pointPopup_->pointId()==selected_&&selected_)
        showPointPopup(selectedPointView_,selected_);
}
void MainWindow::updateCoordinates() {
    const auto model = session_.model(); const auto* point = model ? model->point(selected_) : nullptr;
    const bool multiple = selection_.size() > 1;
    const auto limits=selectionLimits(model.get(),selection_);
    const bool locked=limits.locked,constrained=limits.constrained;
    const QString restriction = locked ? uiText(" · 含锁定点") : constrained ? uiText(" · 含约束点") : "";
    pointLabel_->setMessage(multiple ? QString(uiText("已选 %1 个控制点%2")).arg(selection_.size()).arg(restriction) :
        point ? QString(uiText("控制点 %1%2")).arg(selected_).arg(point->locked ? uiText(" · 已锁定") : "") : uiText("在视图中点击或框选控制点"),
        locked||constrained?StudioMessageRole::Warning:point||multiple?StudioMessageRole::Feedback:StudioMessageRole::Explanation);
    apply_->setText(multiple ? uiText("移动所选控制点") : uiText("应用坐标"));
    const auto pos = point ? point->position : fs::Vec3{}; const std::array<double, 3> values{pos.x, pos.y, pos.z};
    const auto unit=modelingLengthUnit(model?model->units:QString{});
    fillingCoordinates_ = true;
    for (size_t i = 0; i < coordinates_.size(); ++i) {
        coordinateLabels_[i]->setText((multiple ? QString("Δ") : QString()) + QChar('X' + int(i)));
        coordinates_[i]->setRange(unit.display(-1e9),unit.display(1e9));
        coordinates_[i]->setSingleStep(unit.display(.01));
        coordinates_[i]->setSuffix(unit.suffix());
        coordinates_[i]->setValue(unit.display(values[i])); coordinatesChanged_[i] = false;
    }
    fillingCoordinates_ = false;
    QStringList identity;auto sorted=selection_.values();std::sort(sorted.begin(),sorted.end());for(auto id:sorted)identity.append(QString::number(id));
    data_motion::pulseProperties(inspector_,"point:"+identity.join(','));
}
void MainWindow::applyCoordinates() {
    if (!session_.ready() || session_.busy()) return;
    for (auto* coordinate : coordinates_) coordinate->interpretText();
    const auto unit=modelingLengthUnit(session_.model()->units);
    if (selection_.size() > 1) {
        QVector<fs::PointMove> moves; auto ids = selection_.values(); std::sort(ids.begin(), ids.end());
        for (auto id : ids) {
            const auto* p = session_.model()->point(id); if (!p || p->locked || !p->batchMovable) continue;
            auto position = p->position;
            if (coordinatesChanged_[0]) position.x += unit.model(coordinates_[0]->value());
            if (coordinatesChanged_[1]) position.y += unit.model(coordinates_[1]->value());
            if (coordinatesChanged_[2]) position.z += unit.model(coordinates_[2]->value());
            moves.append({id, position});
        }
        if(!moves.isEmpty())session_.movePoints(moves); return;
    }
    const auto* point = session_.model()->point(selected_); if (!point || point->locked) return;
    auto position = point->position;
    // Decimal display must not round any coordinate the user did not edit.
    if (coordinatesChanged_[0]) position.x = unit.model(coordinates_[0]->value());
    if (coordinatesChanged_[1]) position.y = unit.model(coordinates_[1]->value());
    if (coordinatesChanged_[2]) position.z = unit.model(coordinates_[2]->value());
    session_.movePoint(selected_, position);
}
int MainWindow::askSaveChanges(bool exitingBusy) {
    StudioQuestion question(uiText("保存修改"),exitingBusy ? uiText("退出前要保存船模吗？") : uiText("当前船模有未保存的修改，要先保存吗？"),this);
    question.setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
    if(testAttribute(Qt::WA_DontShowOnScreen)){question.setWindowOpacity(0);question.setAttribute(Qt::WA_ShowWithoutActivating);}
    question.addChoice(uiText("保存"),QMessageBox::Save);
    question.addChoice(uiText("不保存"),QMessageBox::Discard);
    if(documentExit_==DocumentExit::Choosing)exitQuestion_=&question;
    return runStudioDialog(question);
}
void MainWindow::withSavedChanges(std::function<void()> next) {
    if (session_.busy()) return;
    if (!session_.modified()&&calculationDrafts().isEmpty()) { next(); return; }
    const auto model=session_.model();
    const auto result=askSaveChanges();
    if(result==QDialog::Rejected)return;
    if(session_.busy()||model!=session_.model()){
        showError(uiText("船模已更改，请重新打开此窗口。"));return;
    }
    if (result == QMessageBox::Discard) { afterSave_ = {}; next(); }
    else if (result == QMessageBox::Save) { afterSave_ = std::move(next); saveModel(); }
    else afterSave_ = {};
}
void MainWindow::openModel(const QString& path) {
    if (!path.isEmpty()) withSavedChanges([this,path]{session_.load(path);});
}
void MainWindow::saveModel(bool saveAs) {
    save_->setProperty("save_after_edit",{});
    if (!session_.ready() || session_.busy()) {
        afterSave_ = {};
        showError(session_.busy() ? uiText("当前模型操作尚未完成。") : uiText("计算组件不可用，无法保存当前修改。请保留已保存的文件。"));
        return;
    }
    QString path = session_.sourcePath();
    if(QFileInfo(path).suffix().compare("ftm",Qt::CaseInsensitive)==0){
        const QFileInfo source(path);path=source.absolutePath()+'/'+source.completeBaseName()+".fbm";saveAs=true;
    }
    if (saveAs || path.isEmpty()) {
        const auto document=session_.model()->documentId;
        if(path.isEmpty()&&!session_.recoveryOrigin().isEmpty()){
            const QFileInfo original(session_.recoveryOrigin());path=original.absolutePath()+'/'+original.completeBaseName()+uiText("-恢复.fbm");
        }
        auto suggestion=preferenceFileLocation("save",path);
        for(;;){
            path=studioSaveFile(this,uiText("保存船模"),suggestion,uiText("FreeShip 船模 (*.fbm)"));
            if(path.isEmpty()||!QFileInfo(path).suffix().isEmpty()||!fs::isSingleDocumentGrant(path))break;
            // The grant covers the exact chosen name. Confirm the suffixed name with the host.
            suggestion=path+".fbm";
        }
        if(path.isEmpty()){afterSave_={};return;}
        if(!session_.ready()||session_.busy()||session_.model()->documentId!=document){
            afterSave_={};showError(uiText("船模已更改，请重新打开此窗口。"));return;
        }
        if (QFileInfo(path).suffix().isEmpty()) path += ".fbm";
    }
    if(auto* other=windowForFile(path);other && other!=this){
        afterSave_={};showError(uiText("文件已在其他窗口打开：") + path);return;
    }
    pendingCalculationDrafts_=calculationDrafts(true);
    if (!session_.save(path,pendingCalculationDrafts_)){afterSave_={};pendingCalculationDrafts_={};}
}
void MainWindow::openLinesWindow() {
    if(!session_.model())return;
    linesLayers_->setModel(session_.model());
    linesLayers_->restoreLinesPlanChecks();
    if(linesDialog_->isMinimized())linesDialog_->showNormal();else linesDialog_->show();
    linesDialog_->raise();linesDialog_->activateWindow();lines_->setFocus();
    if(!session_.scene()&&!session_.busy())session_.ensureDrawing();
}

void MainWindow::exportLinesImage() {
    if (!session_.ready()||session_.busy()) return;
    if(!session_.scene()){afterDrawing_=[this]{exportLinesImage();};if(!session_.ensureDrawing())afterDrawing_={};return;}
    auto path = studioSaveFile(linesDialog_, uiText("保存当前视图图片"), preferenceFileLocation("export",QFileInfo(session_.sourcePath()).path()), uiText("PNG 图片 (*.png)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += ".png";
    const QImage pixels = lines_->image();
    QSaveFile target(path); target.setDirectWriteFallback(false);
    if (!target.open(QIODevice::WriteOnly) || !pixels.save(&target, "PNG") || !target.commit())
        showError(uiText("图片保存失败，原文件未被替换：") + target.errorString());
    else showStatusMessage(uiText("图片已保存：") + path);
}
void MainWindow::exportDxf() {
    if (!session_.ready() || session_.busy()) return;
    if(!session_.scene()){afterDrawing_=[this]{exportDxf();};if(!session_.ensureDrawing())afterDrawing_={};return;}
    auto path = studioSaveFile(linesDialog_, uiText("导出型线图 DXF"), preferenceFileLocation("export",QFileInfo(session_.sourcePath()).path()), "DXF (*.dxf)");
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += ".dxf";
    try { ModelSession::atomicCopy(session_.dxfPath(), path); showStatusMessage(uiText("DXF 已导出：") + path); }
    catch (const std::exception& ex) { showError(QString::fromUtf8(ex.what())); }
}
void MainWindow::showError(const QString& sourceMessage,bool sessionError) {
    afterDrawing_={};
    const QString exchangePrefix=QStringLiteral("模型交接：");
    const QString translatedPrefix=uiText(exchangePrefix);
    const QString message=sourceMessage.startsWith(exchangePrefix)
        ?translatedPrefix+(translatedPrefix==exchangePrefix?QString{}:QStringLiteral(" "))
            +uiDiagnosticText(sourceMessage.mid(exchangePrefix.size()))
        :uiDiagnosticText(sourceMessage);
    if(!submittedDisplay_.isEmpty()||!queuedDisplay_.isEmpty())clearDisplayChanges();
    closingAfterRecoveryDiscard_=false;
    if(preferencesPending_){preferencesFinished(message);return;}
    if(exchangeDialog_&&exchangeDialog_->handlesSessionError()){exchangeDialog_->showFailure(message);return;}
    if(sessionError&&!calculationWindows_.contains("hydro:cross")&&stabilityDialog_&&!stabilityDialog_->property("hydro_finished").toBool()&&stabilityDialog_->property("hydro_finished").isValid()){
        stabilityDialog_->showFailure(message,!session_.hydroRunning());stabilityFailed_=true;stabilityUnread_=!stabilityDialog_->isVisible();updateStabilityBall();return;
    }
    if(hydroDialog_&&hydroDialog_!=stabilityDialog_&&!hydroDialog_->property("calculation_task_key").isValid()){hydroDialog_->showFailure(message);return;}
    if(performanceDialog_&&!performanceDialog_->property("calculation_task_key").isValid()){performanceDialog_->showFailure(message);return;}
    if(platesDialog_&&!platesDialog_->property("calculation_task_key").isValid()){platesDialog_->showFailure(message);return;}
    pendingNewPointAfter_=0;
    if(!restoringFile_.isEmpty()){
        if(fileHistory_)fileHistory_->stopRestore(restoringFile_);
        restoringFile_.clear();afterSave_={};
        showStartupRestoreWarning(QString::fromUtf8(uiText("上次的船模未能打开，请从“打开模型”重新选择。"))+"\n"+message);
        if(startupProbe_)startupStep("error",message);
        return;
    }
    if(startupProbe_){afterSave_={};statusBar()->showMessage(message);startupStep("error",message);return;}
    afterSave_ = {}; statusBar()->showMessage(uiText("操作未完成。当前画面已保留。"));
    if(sections_&&QApplication::activeWindow()==sections_&&!workflow_){sections_->setSnapshot(session_.model());sections_->showError(message);return;}
    if (workflow_) finishWorkflow(message); else {
        QMessageBox dialog(QMessageBox::Warning,uiText("操作未完成"),message,QMessageBox::Ok,this);
        dialog.setOption(QMessageBox::Option::DontUseNativeDialog);runStudioDialog(dialog);
    }
}
void MainWindow::submitPlacement(HullView* view,fs::Vec3 p){
    pendingNewPointAfter_=1;pendingPointView_=view;placementSource_=session_.model();
    submittingPlacement_=p;updatePlacementPreview();
    if(!session_.editTopology("add_point",{{"position",QJsonArray{p.x,p.y,p.z}}})){pendingNewPointAfter_=0;pendingPointView_.clear();placementSource_.reset();waitingPlacements_.clear();submittingPlacement_.reset();updatePlacementPreview();}
}
bool MainWindow::canUndoPlacement() const{
    if(!session_.ready()||(session_.busy()&&!submittingPlacement_&&!placementUndoRunning_))return false;
    const int pending=int(waitingPlacements_.size())+int(submittingPlacement_.has_value());
    return pending+(session_.canUndo()?placedTail_.size():0)>placementUndos_;
}
bool MainWindow::undoPlacement(){
    if(!canUndoPlacement())return false;
    ++placementUndos_;updatePlacementPreview();submitPlacementUndo();updateState();return true;
}
void MainWindow::submitPlacementUndo(){
    if(!placementUndos_||placementUndoRunning_||session_.busy()||submittingPlacement_||!waitingPlacements_.isEmpty())return;
    placementUndoRunning_=true;
    if(placedTail_.isEmpty()||!session_.undo()){
        placementUndoRunning_=false;placementUndos_=0;placedTail_.clear();updatePlacementPreview();
    }
}
void MainWindow::updatePlacementPreview(){
    QVector<fs::Vec3> points;if(submittingPlacement_)points.append(*submittingPlacement_);
    for(const auto &p:waitingPlacements_)points.append(p.position);
    // The confirmed tail plus the FIFO of outstanding clicks is the order of document history.
    // Hide newest clicks first, even while an earlier creation is being published.
    const int omit=std::min<int>(placementUndos_,points.size());points.resize(points.size()-omit);
    QSet<fs::EntityId> hidden;for(int i=0;i<std::min<int>(placementUndos_-omit,placedTail_.size());++i)hidden.insert(placedTail_.at(placedTail_.size()-1-i));
    if(pointPopup_&&pointPopup_->isVisible()&&hidden.contains(pointPopup_->pointId())){pointPopup_->setProperty("placement_undo_hidden",true);pointPopup_->hide();}
    for(auto *view:views_)if(view){view->setPlacementUndoPreview(hidden);view->setPendingPlacements(points);}
    if(stationCanvas_){
        stationCanvas_->setPlacementUndoPreview(hidden);
        stationCanvas_->setPendingPlacements(points);
    }
}
void MainWindow::operationCompleted(const QString& method) {
    if(method=="modeling"){
        if(auto done=std::exchange(faceRepairResult_,{})){
            done(true);
            if(modelingWorkflow_&&faceOrientationWindow_)return;
        }
    }
    if(method=="topology"&&!waitingPlacements_.isEmpty()&&!session_.busy()){
        const auto next=waitingPlacements_.takeFirst();
        if(next.view && next.view->pointPlacement())submitPlacement(next.view,next.position);
        else {waitingPlacements_.clear();updatePlacementPreview();}
    }
    if(method=="topology"||method=="undo")submitPlacementUndo();
    if(method=="move_point"||method=="move_points")
    {
        releasedCurvePositions_.clear();
        for(auto* view:views_){view->setPendingPointMoves({});view->setMoveSectionPreview({});}
    }
    if(pointPopup_&&pointPopup_->editBase){
        const auto base=std::exchange(pointPopup_->editBase,{});
        if(std::exchange(pointPopup_->undoQueued,false)){
            const auto current=session_.model();
            if(current&&current->documentId==base->documentId&&current->revision==base->revision+1&&session_.undo())
                return;
        }
    }
    if(method=="display"){
        rememberDisplayChanges(submittedDisplay_);
        submittedDisplay_={};
        submitDisplayChanges();
    }
    if(method=="discard_recovery"&&closingAfterRecoveryDiscard_){
        // Discard removes the recovery checkpoint, not the document's dirty flag.
        // Carry the user's close decision through the second close event.
        closingAfterRecoveryDiscard_=false;finishDocumentExit();return;
    }
    if(method=="configure_preferences"&&preferencesPending_){preferencesFinished();return;}
    if((method=="import_model"||method=="append_model")&&exchangeDialog_)exchangeDialog_->imported();
    if((method=="load"||method=="recover")&&startupRestoreNotice_)startupRestoreNotice_->dismiss();
    restoringFile_.clear();
    updateState();
    if(method=="load"&&!session_.sourcePath().isEmpty()&&
       ((!workflow_&&!startupProbe_)||property("observe_rotation_guide").toBool()))
        requestRotationGuide(false);
    if(method=="save"){
        for(const auto& task:calculationWindows_){
            const auto key=calculationInputKey(*task);
            if(task->inputDocument==session_.model()->documentId&&pendingCalculationDrafts_.contains(key))
                task->savedInputs=pendingCalculationDrafts_[key].toObject();
        }
        pendingCalculationDrafts_={};
        message_motion::confirmation(findChild<QWidget*>("StudioCaptionTitle"));
    }
    statusBar()->showMessage(method == "save" ? uiText("船模已保存：") + session_.sourcePath() +
        (session_.lastBackupPath().isEmpty()?QString{}:uiText("；上一版备份：")+session_.lastBackupPath()) :
        QString(uiText("%1 · %2 个控制点")).arg(QFileInfo(session_.sourcePath()).fileName())
            .arg(session_.model()->points.size()));
    if(!workflow_&&(method=="load"||method=="save"))rememberFile(session_.sourcePath());
    if(!session_.recoveryError().isEmpty())showStatusMessage(uiText("自动恢复副本未更新：")+session_.recoveryError(),StudioMessageRole::Warning);
    else if(method=="load"&&session_.modified()&&session_.sourcePath().isEmpty())showStatusMessage(uiText("船模已恢复，请另存为文件。"),StudioMessageRole::Explanation);
    // Real save continuations also apply to isolated production probes. Do not
    // let workflow routing swallow "save, then close" after the file is written.
    if(method=="save"&&documentExit_==DocumentExit::Saving){
        // mark_saved has verified the destination and removed this document's checkpoint.
        if(session_.recoveryError().isEmpty()){finishDocumentExit();return;}
        documentExit_=DocumentExit::Discard; // Retry only a reported checkpoint cleanup failure.
        QTimer::singleShot(0,this,&MainWindow::continueDocumentExit);return;
    }
    if(method=="save"&&afterSave_){
        auto next=std::move(afterSave_);afterSave_={};QTimer::singleShot(0,this,std::move(next));return;
    }
    if(startupProbe_){
        if(activeProject_&&activeProject_->property("project_probe_live").toBool())return;
        startupStep(method);return;
    }
    if(preferencesWorkflow_){preferencesStep(method);return;}
    if(modelUiWorkflow_){modelUiStep();return;}
    if(viewportWorkflow_){viewportStep();return;}
    if(shadingWorkflow_){shadingStep();return;}
    if (workflow_) { if(exchangeWorkflow_)exchangeStep(method);else if(platesWorkflow_)platesStep(method);else if(performanceWorkflow_)performanceStep(method);else if(hydroWorkflow_)hydroStep(method);else if(modelingWorkflow_)modelingStep(method);else if(advancedWorkflow_)advancedStep(method);else if(auxiliaryWorkflow_)auxiliaryStep(method);else if(displayWorkflow_)displayStep(method);else if(backgroundWorkflow_)backgroundStep(method);else if(overlayWorkflow_)overlayStep(method);else if(sectionsWorkflow_)sectionsStep(method);else if(topologyWorkflow_)topologyStep(method);else if (editingWorkflow_) editingStep(method); else workflowStep(method); return; }
    if(method=="snapshot"&&afterDrawing_){auto next=std::move(afterDrawing_);afterDrawing_={};QTimer::singleShot(0,this,std::move(next));}
    else if(method!="snapshot"&&linesDialog_->isVisible()&&!session_.scene()&&!session_.busy())
        session_.ensureDrawing();
}
ModelSession* MainWindow::calculationSession(const QString& key)const{
    const auto task=calculationWindows_.value(key);return task?task->session.data():nullptr;
}
QDialog* MainWindow::calculationDialog(const QString& key)const{
    const auto task=calculationWindows_.value(key);return task?task->dialog.data():nullptr;
}
bool MainWindow::calculationsBusy()const{
    if(openFoamDialog_&&openFoamDialog_->running())return true;
    for(const auto& task:calculationWindows_)if(task->session&&(task->initializing||task->session->busy()))return true;
    return false;
}
void MainWindow::openHydro(const QString& mode){hydroMode_=mode;openCalculation("hydro",mode);}
void MainWindow::openPerformance(const QString& method){openCalculation("performance",method);}
QString MainWindow::calculationInputKey(const CalculationWindow& task){
    if(task.kind=="hydro")return QString("hydro_")+task.method;
    if(task.kind=="performance")return task.method;
    return {};
}
QJsonObject MainWindow::calculationInputs(const CalculationWindow& task){
    if(auto* dialog=dynamic_cast<HydroDialog*>(task.dialog.data()))return dialog->savedInputs();
    if(auto* dialog=dynamic_cast<PerformanceDialog*>(task.dialog.data()))
        if(!dialog->usingDevelopmentSample())return dialog->inputs()["values"].toObject();
    return {};
}
QJsonObject MainWindow::calculationDrafts(bool commitEditors)const{
    QJsonObject drafts;
    if(!session_.model())return drafts;
    const auto model=session_.model();
    for(const auto& task:calculationWindows_){
        if(!task->dialog||task->inputDocument!=model->documentId||task->inputUnits!=model->units)continue;
        const auto key=calculationInputKey(*task);
        if(key.isEmpty())continue;
        if(commitEditors)for(auto* field:task->dialog->findChildren<QDoubleSpinBox*>())
            if(field->hasFocus())field->interpretText();
        const auto inputs=calculationInputs(*task);
        if(!inputs.isEmpty()&&inputs!=task->savedInputs)drafts[key]=inputs;
    }
    return drafts;
}
void MainWindow::openCalculation(const QString& kind,const QString& method){
    if(calculationExitPending_)return;
    const auto key=kind+":"+method;
    if(const auto task=calculationWindows_.value(key)){
        // Units and captions must be rebuilt together before accepting values
        // for a different unit system. Active tasks retain their old snapshot.
        const bool reset=task->session&&!task->session->busy()&&!task->initializing&&session_.ready()&&
            (!task->session->ready()||task->inputDocument!=session_.model()->documentId||
             task->inputUnits!=session_.model()->units);
        if(!reset||hasPendingStudioDialog(task->dialog)){
            if(session_.ready()&&task->session&&!task->session->busy())
                if(auto* dialog=dynamic_cast<PerformanceDialog*>(task->dialog.data()))dialog->syncPrincipalDimensions(session_.model()->principalDimensions);
            showCalculation(key);
            if(auto* dialog=dynamic_cast<PlatesDialog*>(task->dialog.data()))dialog->generateIfNeeded();
            return;
        }
        if(hydroDialog_==task->dialog)hydroDialog_=nullptr;
        if(performanceDialog_==task->dialog)performanceDialog_=nullptr;
        if(platesDialog_==task->dialog)platesDialog_=nullptr;
        if(stabilityDialog_==task->dialog){stabilityDialog_=nullptr;stabilityBall_=nullptr;}
        task->session->onCompleted={};task->session->onStateChanged={};task->session->onError={};
        task->session->onHydroDefaults={};task->session->onHydrostatics={};task->session->onHydroProgress={};task->session->onPerformance={};task->session->onPlates={};
        delete task->dialog.data();delete task->ball.data();delete task->session.data();calculationWindows_.remove(key);
    }
    if(!session_.ready())return;
    auto task=std::make_shared<CalculationWindow>();task->key=key;task->kind=kind;task->method=method;
    task->session=new ModelSession(this);task->session->setProperty("calculation_task_key",key);
    calculationWindows_.insert(key,task);
    auto bindDialog=[this,task](QDialog* dialog){
        task->dialog=dialog;task->title=dialog->property("calculation_title_source").toString();task->initializing=false;
        const auto model=task->session->model();
        task->inputDocument=model->documentId;task->inputUnits=model->units;task->savedInputs=calculationInputs(*task);
        dialog->setProperty("calculation_task_key",task->key);
        dialog->setProperty("calculation_session",QVariant::fromValue<QObject*>(task->session.data()));
        dialog->setModal(false);dialog->setWindowModality(Qt::NonModal);
        dialog->addAction(save_);
        connect(dialog,&QDialog::finished,this,[this,task]{
            if(hydroDialog_==task->dialog)hydroDialog_=nullptr;
            if(performanceDialog_==task->dialog)performanceDialog_=nullptr;
            if(platesDialog_==task->dialog)platesDialog_=nullptr;
            QTimer::singleShot(0,this,[this,task]{updateCalculationBalls(task->key);});
            if(task->kind=="hydro"&&hydroWorkflow_)QTimer::singleShot(0,this,[this]{hydroStep("closed");});
            if(task->kind=="performance"&&performanceWorkflow_)QTimer::singleShot(0,this,[this]{performanceStep("closed");});
            if(task->kind=="plates"&&platesWorkflow_)QTimer::singleShot(0,this,[this]{platesStep("closed");});
        });
        if(task->key=="hydro:cross")stabilityDialog_=static_cast<HydroDialog*>(dialog);
        if(!calculationExitPending_){
            showCalculation(task->key);
            if(auto* plates=dynamic_cast<PlatesDialog*>(dialog))plates->generateIfNeeded();
        }
    };
    task->session->onCompleted=[this,task,bindDialog](const QString& operation){
        if(operation=="calculation_ready"&&!task->dialog){
            if(task->kind=="hydro")task->session->hydroDefaults();
            else if(task->kind=="performance")task->session->performanceDefaults({{"calculator",task->method},{"auto_extract",true}});
            else {
                auto* dialog=new PlatesDialog(*task->session,workflow_,this);
                dialog->onDiagnosticFaces=[this](const QString& document,quint64 revision,const QVector<QVector<fs::Vec3>>& faces){
                    for(auto* view:views_)view->setPlateDiagnosticFaces(document,revision,faces);
                };
                bindDialog(dialog);
            }
        }
    };
    task->session->onStateChanged=[this,task]{
        if(auto* d=dynamic_cast<HydroDialog*>(task->dialog.data()))d->refreshState();
        if(auto* d=dynamic_cast<PerformanceDialog*>(task->dialog.data()))d->refreshState();
        if(auto* d=dynamic_cast<PlatesDialog*>(task->dialog.data()))d->refreshState();
        if(task->session&&task->session->busy()){task->failed=false;task->unread=false;}
        updateCalculationBalls();refreshCalculationIdentity();
    };
    task->session->onHydroDefaults=[this,task,bindDialog](const QJsonObject& defaults){
        if(task->dialog)return;
        auto* dialog=new HydroDialog(*task->session,task->method,defaults,workflow_,this);
        bindDialog(dialog);
    };
    task->session->onHydrostatics=[this,task](const QJsonObject& result){
        if(auto* dialog=dynamic_cast<HydroDialog*>(task->dialog.data())){
            dialog->receive(result);task->unread=!dialog->isVisible();task->failed=result["cancelled"].toBool();
            for(const auto& value:result["rows"].toArray())if(value.toObject()["status"]!="ok")task->failed=true;
            if(!result["cancelled"].toBool()){const auto model=task->session->model();task->resultDocument=model->documentId;task->resultRevision=model->revision;task->resultName=model->name;}
        }
        updateCalculationBalls();refreshCalculationIdentity();
    };
    task->session->onHydroProgress=[this,task](const QJsonObject& progress){
        if(auto* dialog=dynamic_cast<HydroDialog*>(task->dialog.data()))dialog->showProgress(progress);
        updateCalculationBalls();
    };
    task->session->onPerformance=[this,task,bindDialog](const QJsonObject& result,bool defaults){
        if(auto* dialog=dynamic_cast<PerformanceDialog*>(task->dialog.data())){
            dialog->receive(result,defaults);if(!defaults){task->unread=!dialog->isVisible();task->failed=false;
                const auto model=task->session->model();task->resultDocument=model->documentId;task->resultRevision=model->revision;task->resultName=model->name;
                if(task->method!="acceleration"){
                    if(auto* acceleration=dynamic_cast<PerformanceDialog*>(calculationDialog("performance:acceleration")))
                        acceleration->refreshState();
                }
            }
        }else if(defaults)bindDialog(new PerformanceDialog(*task->session,result,workflow_,this));
        updateCalculationBalls();refreshCalculationIdentity();
    };
    task->session->onPlates=[this,task](const QJsonObject& result){
        if(auto* dialog=dynamic_cast<PlatesDialog*>(task->dialog.data())){dialog->receive(result);task->unread=!dialog->isVisible();task->failed=!dialog->failure().isEmpty();
            if(!task->failed){const auto model=task->session->model();task->resultDocument=model->documentId;task->resultRevision=model->revision;task->resultName=model->name;}}
        updateCalculationBalls();refreshCalculationIdentity();
    };
    task->session->onError=[this,task](const QString& message){
        task->initializing=false;task->failed=true;task->unread=!task->dialog||!task->dialog->isVisible();
        if(auto* dialog=dynamic_cast<HydroDialog*>(task->dialog.data()))dialog->showFailure(message,!task->session->busy());
        else if(auto* dialog=dynamic_cast<PerformanceDialog*>(task->dialog.data()))dialog->showFailure(message);
        else if(auto* dialog=dynamic_cast<PlatesDialog*>(task->dialog.data()))dialog->showFailure(message);
        else {showStatusMessage(message,StudioMessageRole::Warning);calculationWindows_.remove(task->key);task->session->deleteLater();}
        updateCalculationBalls();
    };
    if(!task->session->loadCalculationSnapshot(session_)&&calculationWindows_.value(key)==task&&task->initializing){
        task->initializing=false;calculationWindows_.remove(key);task->session->deleteLater();
        showStatusMessage(uiText("请等待模型更新完成后再计算。"),StudioMessageRole::Warning);
    }
}
void MainWindow::showCalculation(const QString& key){
    const auto task=calculationWindows_.value(key);if(!task||!task->dialog)return;
    task->unread=false;if(task->ball)task->ball->dismiss();
    if(auto* dialog=dynamic_cast<HydroDialog*>(task->dialog.data())){
        hydroMode_=task->method;hydroDialog_=dialog;dialog->refreshState();
        if(task->session->hydroRunning())dialog->showProgress(task->session->hydroProgress());
    }else if(auto* dialog=dynamic_cast<PerformanceDialog*>(task->dialog.data())){performanceDialog_=dialog;dialog->refreshState();}
    else if(auto* dialog=dynamic_cast<PlatesDialog*>(task->dialog.data())){platesDialog_=dialog;dialog->refreshState();}
    refreshCalculationIdentity();task->dialog->show();task->dialog->raise();task->dialog->activateWindow();
}
void MainWindow::showStability(){showCalculation("hydro:cross");}
void MainWindow::updateStabilityBall(bool animate){updateCalculationBalls(animate?QStringLiteral("hydro:cross"):QString{});}
void MainWindow::refreshCalculationIdentity(){
    for(const auto& task:calculationWindows_){
        if(!task->dialog||!task->session)continue;
        const auto model=task->session->model();
        const bool oldResult=model&&!task->session->busy()&&task->resultRevision&&
            (task->resultDocument!=model->documentId||task->resultRevision!=model->revision);
        const bool current=task->session->calculationSnapshotCurrent()&&!oldResult;
        task->dialog->setProperty("calculation_snapshot_current",current);
        // The calculation worker reloads the owner snapshot only AFTER the request
        // has been assembled. Use the live weights when preparing that request.
        if(auto live=session_.model();live&&model&&!task->session->busy()&&
           live->documentId==model->documentId&&live->units==model->units)
            if(auto* hydro=dynamic_cast<HydroDialog*>(task->dialog.data()))
                hydro->syncArrangement(live->arrangement);
        const auto name=oldResult?task->resultName:model?model->name:QString{};
        const auto revision=oldResult?task->resultRevision:model?model->revision:0;
        task->dialog->setWindowTitle(uiText(task->title)+(!current?QString(" — %1 · %2 %3").arg(name.isEmpty()?uiText("未命名船模"):name,uiText("版本")).arg(revision):QString{}));
    }
}
void MainWindow::updateCalculationBalls(const QString& animateKey){
    int dockIndex=0;
    for(const auto& task:calculationWindows_){
        if(!task->session||!task->dialog)continue;
        const bool queued=task->session->calculationQueued();
        const bool running=task->session->busy()&&!queued;
        const bool needed=!task->dialog->isVisible()&&(running||queued||task->unread);
        if(!needed){if(task->ball)task->ball->dismiss();continue;}
        if(!task->ball){
            task->ball=new HydroTaskBall(this);
            task->ball->setObjectName(task->key=="hydro:cross"?"HydroTaskBall":"CalculationTaskBall");
            task->ball->setProperty("calculation_task_key",task->key);
            task->ball->setTaskIcon(task->dialog->windowIcon());
            connect(task->ball,&QAbstractButton::clicked,this,[this,key=task->key]{showCalculation(key);});
            if(task->key=="hydro:cross")stabilityBall_=task->ball;
        }
        const int position=task->session->calculationQueuePosition();
        const auto label=uiText(task->title)+(queued?QString(" — %1 · %2").arg(uiText("排队中")).arg(position):QString{});
        task->ball->setToolTip(label);task->ball->setAccessibleName(label);
        task->ball->setState(running,task->unread,task->failed,queued,position);
        const int firstY=std::clamp(height()/2,80,std::max(80,height()-58));
        const int rows=std::max(1,(height()-58-firstY)/56+1);const int column=dockIndex/rows,row=dockIndex%rows;++dockIndex;
        const QPoint target(std::max(0,width()-58-column*56),firstY+row*56);
        QPoint start=mapFromGlobal(task->dialog->frameGeometry().center())-QPoint(24,24);
        start.setX(std::clamp(start.x(),0,std::max(0,width()-48)));start.setY(std::clamp(start.y(),0,std::max(0,height()-48)));
        task->ball->dock(target,start,task->key==animateKey&&studio_motion::enabled());
    }
}
void MainWindow::openLaminate(){
    if(!session_.ready()||session_.model()->isCachedPreview())return;
    if(!laminateDialog_){
        laminateDialog_=new LaminateDialog(this);
        laminateDialog_->onApply=[this](const fs::ModelSnapshot& source,const QJsonObject& plan){
            const auto current=session_.model();
            return session_.ready()&&!session_.busy()&&current->documentId==source.documentId&&
                current->revision==source.revision&&session_.updateProject({{"laminate",plan}});
        };
    }
    laminateDialog_->setModel(session_.model());
    laminateDialog_->setAvailable(!session_.busy());
    if(workspace_){
        workspace_->showManufacturingTool(this,laminateDialog_,"FiberglassLaminate","铺层与备料");
        return;
    }
    showStudioDialog(*laminateDialog_);
    laminateDialog_->raise();
    laminateDialog_->activateWindow();
}

void MainWindow::openMoldTooling(){
    if(!session_.ready()||session_.busy()||session_.model()->isCachedPreview())return;
    if(!moldToolingDialog_)moldToolingDialog_=new MoldToolingDialog(this);
    moldToolingDialog_->setModel(session_.model(),session_.sourcePath());
    moldToolingDialog_->setPackageSource(session_.sourcePath(),session_.sourceFileSha256(),!session_.modified());
    moldToolingDialog_->setAvailable(true);
    if(workspace_){
        workspace_->showManufacturingTool(this,moldToolingDialog_,"MoldRelease","模具与脱模");
        return;
    }
    showStudioDialog(*moldToolingDialog_);
    moldToolingDialog_->raise();
    moldToolingDialog_->activateWindow();
}

void MainWindow::openPlates(){
    openCalculation("plates","develop");
}
void MainWindow::stopCalculationsAndClose(){
    calculationExitPending_=true;session_.pauseCalculationQueue(true);
    if(openFoamDialog_)openFoamDialog_->stop();
    // Freeze dispatch before cancelling: releasing a running slot must not start
    // a queued solver while the user is exiting.
    for(const auto& task:calculationWindows_)if(task->session){
        task->session->cancelHydrostatics();task->session->cancelPerformance();task->session->cancelPlates();
    }
    suspendExitUi();
    auto* poll=new QTimer(this);poll->setInterval(25);
    auto elapsed=std::make_shared<QElapsedTimer>();elapsed->start();
    connect(poll,&QTimer::timeout,this,[this,poll,elapsed]{
        bool busy=false;
        for(const auto& task:calculationWindows_)if(task->session){
            if(elapsed->elapsed()>=2000&&task->session->busy())task->session->abortCalculationForExit();
            busy|=task->session->busy();
        }
        if(busy||session_.busy()||session_.recordingCalculationParameters()||
           (openFoamDialog_&&openFoamDialog_->running()))return;
        poll->stop();poll->deleteLater();
        for(const auto& task:calculationWindows_)task->initializing=false;
        calculationExitPending_=false;session_.pauseCalculationQueue(false);
        if(!session_.modified()&&calculationDrafts().isEmpty()){finishDocumentExit();return;}
        resumeExitUi();close();
    });poll->start();
}
void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if(event->type()==QEvent::LanguageChange&&lines_)
        lines_->setReferenceCaptions(uiText("基线 %1"),uiText("中心线"));
}
void MainWindow::suspendExitUi(){
    if(suspendedExitUi_)return;
    suspendedExitUi_=true;
    if(!persistentWindow_){previousQuitOnLast_=qApp->quitOnLastWindowClosed();qApp->setQuitOnLastWindowClosed(false);}
    // Hiding is reversible; closing a tool dialog may commit/cancel its editors.
    if(isVisible())exitWindows_.append(this);
    for(auto* w:QApplication::topLevelWidgets()){
        if(w==this||!w->isVisible()||!qobject_cast<QDialog*>(w))continue;
        for(auto* owner=w->parentWidget();owner;owner=owner->parentWidget())
            if(owner==this){exitWindows_.append(w);break;}
    }
    for(auto i=exitWindows_.crbegin();i!=exitWindows_.crend();++i)if(*i)(*i)->hide();
}
void MainWindow::resumeExitUi(){
    if(!suspendedExitUi_)return;
    suspendedExitUi_=false;
    if(deferredExitRefresh_&&session_.model()){deferredExitRefresh_=false;updateModel();}
    updateState();
    for(const auto& w:exitWindows_)if(w)w->show();
    exitWindows_.clear();if(!persistentWindow_)qApp->setQuitOnLastWindowClosed(previousQuitOnLast_);
}
void MainWindow::finishDocumentExit(){
    closeApproved_=true;
    QTimer::singleShot(0,this,[this]{close();if(!workspace_ && !persistentWindow_ && documentWindows().isEmpty())qApp->quit();});
}
void MainWindow::cancelDocumentExit(){
    if(documentExit_==DocumentExit::None)return;
    documentExit_=DocumentExit::None;
    if(exitQuestion_)exitQuestion_->reject();
    resumeExitUi();
    if(workspace_)workspace_->cancelled();
}
void MainWindow::continueDocumentExit(){
    if(closingAfterRecoveryDiscard_||closeApproved_||session_.busy()||(documentExit_!=DocumentExit::Save&&documentExit_!=DocumentExit::Discard))return;
    if(documentExit_==DocumentExit::Save&&(session_.modified()||!calculationDrafts().isEmpty())){
        documentExit_=DocumentExit::Saving;
        saveModel();
        if(documentExit_==DocumentExit::Saving&&!session_.busy())cancelDocumentExit(); // Save As cancelled.
        return;
    }
    closingAfterRecoveryDiscard_=true;
    if(!session_.discardRecovery()){closingAfterRecoveryDiscard_=false;cancelDocumentExit();}
}
void MainWindow::closeEvent(QCloseEvent* event) {
    // An embedded OpenFOAM page can own a directory or export picker even
    // while the model tab is selected. Unwind the picker before deleting it.
    if(openFoamDialog_&&hasPendingStudioDialog(openFoamDialog_)){
        event->ignore();
        openFoamDialog_->close();
        QTimer::singleShot(0,this,[this]{close();});
        return;
    }
    for(auto* tool:{static_cast<QDialog*>(laminateDialog_.data()),static_cast<QDialog*>(moldToolingDialog_.data())}){
        if(!hasPendingStudioDialog(tool))continue;
        event->ignore();
        if(auto* picker=frontStudioDialog();picker&&tool->isAncestorOf(picker))picker->raise();
        if(workspace_)workspace_->cancelled();
        return;
    }
    if(moldToolingDialog_&&!moldToolingDialog_->flushWorkshop()){
        if(workspace_){workspace_->cancelled();workspace_->showManufacturingTool(this,moldToolingDialog_,"MoldRelease","模具与脱模");}
        event->ignore();
        return;
    }
    if(closeApproved_){acceptDocumentClose(event);return;}
    if(calculationExitPending_||calculationClosePrompt_||documentExit_!=DocumentExit::None||closingAfterRecoveryDiscard_){event->ignore();return;}
    if(calculationsBusy()||session_.recordingCalculationParameters()){
        event->ignore();QScopedValueRollback<bool> prompting(calculationClosePrompt_,true);
        StudioQuestion question(uiText("退出软件"),
            uiText("退出将取消正在运行和排队的计算，未完成的结果不会保留。是否退出？"),this);
        question.setObjectName("CalculationExitConfirmation");
        question.addChoice(uiText("退出"));
        if(runStudioDialog(question)==QDialog::Accepted)stopCalculationsAndClose();
        return;
    }
    if(session_.busy()||session_.modified()||!calculationDrafts().isEmpty()){
        event->ignore();
        documentExit_=DocumentExit::Choosing;
        const auto choice=askSaveChanges(session_.busy());
        if(documentExit_!=DocumentExit::Choosing)return; // An operation failed during the dialog.
        if(choice!=QMessageBox::Save&&choice!=QMessageBox::Discard){cancelDocumentExit();return;}
        afterSave_={};
        documentExit_=choice==QMessageBox::Save?DocumentExit::Save:DocumentExit::Discard;
        suspendExitUi();
        if(documentExit_==DocumentExit::Discard){
            // Only drop edits that have not been sent. A request in flight (including
            // an atomic save) finishes normally before the recovery lease is cleared.
            session_.dropQueuedLayerCommands();session_.dropQueuedSectionCommands();queuedDisplay_={};
        }
        QTimer::singleShot(0,this,&MainWindow::continueDocumentExit);
    } else {acceptDocumentClose(event);}
}
void MainWindow::workflowCase(const QString& name, bool pass, const QString& message) {
    workflowCases_.append(QJsonObject{{"name", name}, {"status", pass ? "pass" : "fail"}, {"message", message}});
}
void MainWindow::verifyWorkflow(const QString& path, const QString& output) {
    workflow_ = true; workflowOutput_ = QFileInfo(output).absoluteFilePath(); workflowTimer_.start();
    if (!QDir().mkpath(workflowOutput_ + "/views")) { finishWorkflow("Cannot create workflow output"); return; }
    ensurePolished(); if (centralWidget()->layout()) centralWidget()->layout()->activate();
    if(!modelUiWorkflow_)for (auto* view : views_) view->resize(640, 400);
    lines_->resize(1280, 800);
    QTimer::singleShot(0, this, [this, path] { session_.load(path); });
    QTimer::singleShot(300000, this, [this] { if (!workflowFinished_) finishWorkflow("Workflow timed out"); });
}
void MainWindow::captureWorkflow(const QString& phase,const MainWindow* document) {
    const auto* source=document?document:this;
    const auto& session=source->session_;
    const QString folder = workflowOutput_ + '/' + phase;
    if (!QDir().mkpath(folder)) throw std::runtime_error("Cannot create workflow stage");
    const std::array<std::pair<QString, QString>, 5> sources{{
        {"model", session.modelPath()}, {"scene", session.scenePath()}, {"dxf", session.dxfPath()},
        {"native", QFileInfo(session.scenePath()).absolutePath()+"/native-report.json"},
        {"sections", QFileInfo(session.scenePath()).absolutePath()+"/sections.json"}}};
    for (const auto& item : sources) {
        const QString destination = folder + '/' + QFileInfo(item.second).fileName();
        ModelSession::atomicCopy(item.second, destination); workflowArtifacts_.insert(phase + '_' + item.first, destination);
    }
    workflowTimings_.insert(phase + "_operation_ms", session.lastOperationMs());
    workflowCase(phase + "_shared_snapshot", std::all_of(source->views_.begin(), source->views_.end(), [&session](HullView* view) {
        return view->snapshot() == session.model();
    }));
}
void MainWindow::workflowStep(const QString& method) {
    if (workflowFinished_) return;
    try {
        const auto model = session_.model();
        switch (workflowStage_++) {
        case 0: {
            if (method != "load") throw std::runtime_error("Expected initial model load");
            captureWorkflow("original"); workflowOriginalDigest_ = contents(session_.scenePath());
            for (size_t i = 0; i < views_.size(); ++i) {
                views_[i]->fit();
                if (!views_[i]->image().save(workflowOutput_ + "/views/view-" + QString::number(i) + ".png"))
                    throw std::runtime_error("Cannot save four-view evidence");
            }
            lines_->fit();
            if (!lines_->image().save(workflowOutput_ + "/views/linesplan.png")) throw std::runtime_error("Cannot save linesplan evidence");
            if (!grab().save(workflowOutput_ + "/views/main-window.png")) throw std::runtime_error("Cannot save hidden window evidence");
            const auto point = std::find_if(model->points.begin(), model->points.end(), [](const auto& p) { return !p.locked; });
            if (point == model->points.end()) throw std::runtime_error("Workflow fixture has no editable point");
            workflowPoint_ = point->id; workflowOriginalPoint_ = point->position; selectPoint(workflowPoint_);
            coordinates_[2]->setValue(point->position.z + 0.01); apply_->click(); break;
        }
        case 1: {
            if (method != "move_point") throw std::runtime_error("Expected point move");
            captureWorkflow("moved"); workflowMovedDigest_ = contents(session_.scenePath());
            const auto* point = model->point(workflowPoint_);
            workflowCase("move_coordinates", point && point->position.x == workflowOriginalPoint_.x &&
                point->position.y == workflowOriginalPoint_.y && point->position.z != workflowOriginalPoint_.z);
            workflowCase("move_dirty_history", session_.modified() && session_.canUndo() && !session_.canRedo()); undo_->trigger(); break;
        }
        case 2: {
            if (method != "undo") throw std::runtime_error("Expected undo");
            captureWorkflow("undo");
            const auto* point = model->point(workflowPoint_);
            workflowCase("undo_exact_point", point && samePoint(point->position, workflowOriginalPoint_));
            workflowCase("undo_exact_scene", contents(session_.scenePath()) == workflowOriginalDigest_);
            workflowCase("undo_clean_history", !session_.modified() && !session_.canUndo() && session_.canRedo()); redo_->trigger(); break;
        }
        case 3: {
            if (method != "redo") throw std::runtime_error("Expected redo");
            captureWorkflow("redo");
            workflowCase("redo_exact_scene", contents(session_.scenePath()) == workflowMovedDigest_);
            workflowCase("redo_dirty_history", session_.modified() && session_.canUndo() && !session_.canRedo());
            const QString saved = workflowOutput_ + "/saved.fbm"; workflowArtifacts_.insert("saved_file", saved); session_.save(saved); break;
        }
        case 4: {
            if (method != "save") throw std::runtime_error("Expected save");
            const QString saved = workflowArtifacts_.value("saved_file").toString();
            workflowCase("save_committed", !session_.modified() && QFileInfo(saved).size() > 0 && session_.sourcePath() == saved);
            workflowTimings_.insert("save_operation_ms", session_.lastOperationMs()); session_.load(saved); break;
        }
        case 5:
            if (method != "load") throw std::runtime_error("Expected saved-model reload");
            captureWorkflow("reopened");
            workflowCase("reopen_clean_history", !session_.modified() && !session_.canUndo() && !session_.canRedo());
            workflowCases_.append(QJsonObject{{"name", "desktop_acceptance"}, {"status", "not_run"},
                {"message", "Hidden Qt objects and offscreen images; real desktop interaction is not exercised."}});
            finishWorkflow(); break;
        default: throw std::runtime_error("Unexpected workflow callback");
        }
    } catch (const std::exception& ex) { finishWorkflow(QString::fromUtf8(ex.what())); }
}
void MainWindow::finishWorkflow(const QString& error) {
    if (workflowFinished_) return;
    workflowFinished_ = true;
    bool failed = !error.isEmpty();
    for (const auto& item : workflowCases_) failed = failed || item.toObject().value("status").toString() == "fail";
    const QJsonObject report{{"status", !error.isEmpty() ? "error" : (failed ? "fail" : "partial")}, {"error", error},
        {"cases", workflowCases_}, {"artifacts", workflowArtifacts_}, {"timings", workflowTimings_}, {"total_ms", workflowTimer_.elapsed()},
        {"scope", "Hidden production window, actions, persistent model service and atomic save. No desktop input."}};
    QFile file(workflowOutput_ + "/report.json");
    if (file.open(QIODevice::WriteOnly)) file.write(QJsonDocument(report).toJson()); else failed = true;
    QCoreApplication::exit(failed ? 1 : 0);
}
