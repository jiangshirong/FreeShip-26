// SPDX-License-Identifier: GPL-2.0-or-later
#include "main_window.h"
#include "document_workspace.h"
#include "openfoam_dialog.h"
#include <QSettings>
#include "table_number.h"
#include "openfoam_choice_table.h"
#include "calculation_plot.h"
#include "studio_sliding_choice.h"
#include "studio_ui.h"
#include "ui_language.h"

#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDoubleSpinBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QHelpEvent>
#include <QToolTip>
#include <QToolButton>
#include <QHeaderView>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QWheelEvent>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <cmath>
#include <limits>
#include <stdexcept>

void MainWindow::openOpenFoam() {
    if (!session_.ready() || session_.busy() || session_.model()->isCachedPreview()) return;
    if (!openFoamDialog_) {
        auto* dialog = new OpenFoamDialog(&session_, this, workspace_ != nullptr);
        openFoamDialog_ = dialog;
        connect(dialog,&QDialog::finished,this,[this,dialog] {
            if (openFoamDialog_ == dialog) openFoamDialog_.clear();
        });
    }
    if (workspace_) {
        workspace_->showOpenFoam(this,openFoamDialog_);
        return;
    }
    showStudioDialog(*openFoamDialog_);
    openFoamDialog_->raise();
    openFoamDialog_->activateWindow();
}

namespace {
QJsonObject jsonFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject{};
}

QString dictionaryText(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString{};
}

bool dictionaryNumber(const QString& text, const QString& field, double expected) {
    const auto pattern = QRegularExpression(QRegularExpression::escape(field) + "\\s+([^;]+);");
    const auto match = pattern.match(text);
    bool ok = false;
    const auto actual = match.captured(1).toDouble(&ok);
    return ok && std::abs(actual-expected) <= std::abs(expected)*1e-8;
}

bool until(const std::function<bool()>& condition, int milliseconds, int interval=30) {
    if (condition()) return true;
    QTimer timer;
    QEventLoop loop;
    QObject::connect(&timer,&QTimer::timeout,&loop,[&] { if(condition()) loop.quit(); });
    QTimer::singleShot(milliseconds,&loop,&QEventLoop::quit);
    timer.start(interval);
    loop.exec();
    return condition();
}

template<class T> T* widget(QWidget* parent, const char* name) {
    auto* result = dynamic_cast<T*>(parent->findChild<QWidget*>(name));
    if (!result) throw std::runtime_error(QString("Missing OpenFOAM probe control %1").arg(name).toStdString());
    return result;
}

bool showsBothConcavityLayers(QWidget* canvas) {
    if (!canvas->isVisible() || canvas->property("openfoam_surface")!="concavity") return false;
    const auto image=canvas->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const auto* legend=canvas->findChild<QLabel*>("OpenFoamMeshLegend");
    QRect legendPixels;
    if (legend && legend->isVisible()) {
        const auto dpr=image.devicePixelRatio();
        legendPixels=QRectF(QPointF(legend->pos())*dpr,QSizeF(legend->size())*dpr).toAlignedRect();
    }
    bool cells=false, faces=false;
    for (int y=0;y<image.height();++y) {
        const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x=0;x<image.width();++x) {
            if (legendPixels.contains(x,y)) continue;
            const auto pixel=row[x];
            const int red=qRed(pixel), green=qGreen(pixel), blue=qBlue(pixel);
            cells=cells || (red>160 && red>green+25 && green>blue+18);
            faces=faces || row[x]==qRgb(163,24,89);
            if (cells && faces) return true;
        }
    }
    return false;
}

bool pickPath(QObject* control,const QString& path) {
    const bool prior=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,true);
    bool handled=false;
    QPointer<QFileDialog> file;
    QTimer picker;
    QObject::connect(&picker,&QTimer::timeout,control,[&] {
        file=qobject_cast<QFileDialog*>(frontStudioDialog());
        if (!file) return;
        picker.stop();
        handled=true;
        const QFileInfo target(path);
        file->setDirectory(target.absolutePath());
        if (auto* name=file->findChild<QLineEdit*>("fileNameEdit")) name->setText(target.fileName());
        else file->selectFile(path);
        QTimer::singleShot(1000,file.data(),&QDialog::reject);
        QMetaObject::invokeMethod(file.data(),"accept",Qt::DirectConnection);
    });
    picker.start(40);
    if (auto* button=qobject_cast<QPushButton*>(control)) button->click();
    else if (auto* action=qobject_cast<QAction*>(control)) action->trigger();
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,prior);
    return handled;
}

QJsonObject sourceResults(QWidget* dialog) {
    auto* flow=widget<QWidget>(dialog,"OpenFoamFlow");
    auto* pages=widget<QTabWidget>(dialog,"OpenFoamPages");
    auto* frame=widget<QComboBox>(flow,"OpenFoamFrame");
    auto* canvas=widget<QWidget>(flow,"OpenFoamFieldCanvas");
    const auto plot=widget<CalculationPlot>(dialog,"OpenFoamPlot")->evidence();
    return {{"path",dialog->property("openfoam_case_path").toString()},
            {"frame_count",frame->count()},{"frame_index",frame->currentIndex()},
            {"surface",canvas->property("openfoam_surface").toString()},
            {"faces",canvas->property("openfoam_faces").toInt()},
            {"field",widget<OpenFoamChoiceTable>(flow,"OpenFoamField")->currentData().toInt()},
            {"metric",widget<OpenFoamChoiceTable>(dialog,"OpenFoamMetric")->currentData().toInt()},
            {"curves",plot["curves"]},{"numeric_sha256",plot["numeric_sha256"]},
            {"flow_enabled",pages->isTabEnabled(pages->indexOf(flow))},
            {"curve_enabled",pages->isTabEnabled(pages->indexOf(widget<QWidget>(dialog,"OpenFoamCurve")))}};
}
}

void MainWindow::verifyOpenFoam(const QString& request, const QString& output) {
    workflowOutput_ = QFileInfo(output).absoluteFilePath();
    workflowTimer_.start();
    try {
        if (!QDir().mkpath(workflowOutput_+"/views")) throw std::runtime_error("Cannot create probe output.");
        setUiLanguage("zh");
        const auto input = jsonFile(request);
        const auto model = input["model"].toString();
        if (!session_.load(model) || !until([this] {return !session_.busy();}, 60000) || !session_.ready())
            throw std::runtime_error("Cannot load the OpenFOAM test model.");
        if (!openFoamAction_ || !openFoamAction_->isEnabled()) throw std::runtime_error("OpenFOAM menu action is unavailable.");
        const auto associations=openFoamAction_->associatedObjects();
        workflowCase("openfoam-menu-action", openFoamAction_->property("studio_opens_dialog").toBool() &&
                     openFoamAction_->text()=="OpenFOAM" &&
                     std::count_if(associations.cbegin(),associations.cend(),[](const auto* object){
                         return qobject_cast<const QMenu*>(object)!=nullptr;
                     })==1);
        // Open the tool for an earlier document, with a following tab already present.
        auto* otherDocument=workspace_->addDocument();
        workspace_->activate(this);
        openFoamAction_->trigger();
        if (!openFoamDialog_) throw std::runtime_error("OpenFOAM action did not open its workspace.");
        auto* dialog = openFoamDialog_.data();
        auto* workspaceTabs=workspace_->tabBar();
        workflowCase("openfoam-workspace-tab", dialog->isVisible() && !dialog->isWindow() &&
            dialog->window()==workspace_ && workspaceTabs->count()==3 && workspace_->documents()==QList<MainWindow*>{this,otherDocument});
        const auto resizeWorkspace = [this](const QSize& size) {
            workspace_->resize(size);
            QApplication::processEvents();
        };
        auto* runtime = widget<QLineEdit>(dialog,"OpenFoamRuntime");
        auto* outputField = widget<QLineEdit>(dialog,"OpenFoamOutput");
        auto* layers = widget<QListWidget>(dialog,"OpenFoamLayers");
        auto* start = widget<QPushButton>(dialog,"OpenFoamStart");
        auto* stop = widget<QPushButton>(dialog,"OpenFoamStop");
        auto* duration = widget<QDoubleSpinBox>(dialog,"OpenFoamDuration");
        auto* speed = widget<QDoubleSpinBox>(dialog,"OpenFoamSpeed");
        auto* draft = widget<QDoubleSpinBox>(dialog,"OpenFoamDraft");
        auto* pages = widget<QTabWidget>(dialog,"OpenFoamPages");
        const auto snap = [this, &dialog](const QString& name) {
            if (!until([&] {
                const auto* motion=dialog->findChild<QWidget*>("StudioTabContentMotion");
                return !motion || !motion->isVisible();
            }, 800)) return false;
            QApplication::processEvents();
            return workspace_->grab().save(workflowOutput_+"/views/"+name+".png");
        };
        const auto verifyStandaloneCase=[&](const QString& path){
            DocumentWorkspace viewer(false);
            viewer.resize(1120,740);
            auto* blank=viewer.addDocument();
            viewer.show();
            auto* tabs=viewer.tabBar();
            auto* action=blank->primaryMenu_->findChild<QAction*>("StudioOpenFoamCase");
            if (!action) throw std::runtime_error("Missing OpenFOAM case menu action.");
            auto* menu=blank->primaryMenu_;
            menu->popup(blank->mapToGlobal(QPoint(8,40)));
            const bool menuDrawn=until([&]{return menu->isVisible() && menu->windowOpacity()>=.99;},800) &&
                menu->grab().save(workflowOutput_+"/views/openfoam-case-menu.png");
            menu->hide();
            workflowCase("openfoam-standalone-case-menu",action->isEnabled() &&
                action->text()==uiText("打开 OpenFOAM 算例") && action->icon().name()=="studio-menu:OpenFoamCase" &&
                !action->icon().pixmap(16,16).isNull() && studioMenuOpensDialog(action) && menuDrawn);
            workflowCase("openfoam-standalone-invalid-folder-keeps-tab",
                pickPath(action,workflowOutput_) && tabs->count()==1 && viewer.active()==blank);
            const bool picked=pickPath(action,path);
            auto* results=dynamic_cast<OpenFoamDialog*>(viewer.findChild<QWidget*>("OpenFoamDialog"));
            const auto canonical=QFileInfo(path).canonicalFilePath();
            const bool opened=picked && results && results->isVisible() && tabs->count()==2 &&
                tabs->currentIndex()==1 && !tabs->tabData(1).toBool() && viewer.active()==nullptr &&
                viewer.documents()==QList<MainWindow*>{blank} && blank->session_.sourcePath().isEmpty() &&
                results->property("openfoam_case_path")==canonical &&
                !results->findChild<QPushButton*>("OpenFoamStart") &&
                !results->findChild<QPushButton*>("OpenFoamOpenFolder");
            workflowCase("openfoam-standalone-results-from-menu",opened);
            if (!opened) return;
            auto* menuButton=widget<QToolButton>(results,"OpenFoamCaseMenuButton");
            auto* reopen=menuButton->menu()->findChild<QAction*>("StudioOpenFoamCase");
            workflowCase("openfoam-standalone-reopening-focuses-existing-tab",
                reopen && pickPath(reopen,path) && tabs->count()==2 && results->isVisible());
            const bool closed=blank->close() && until([&]{return tabs->count()==1;},800);
            auto* canvas=widget<QWidget>(results,"OpenFoamFieldCanvas");
            workflowCase("openfoam-standalone-survives-closing-last-model-tab",closed && viewer.documents().isEmpty() &&
                viewer.isVisible() && results->isVisible() && canvas->isVisible() &&
                canvas->property("openfoam_faces").toInt()>0 &&
                viewer.grab().save(workflowOutput_+"/views/standalone-openfoam-case.png"));
            viewer.close();
            workflowCase("openfoam-standalone-last-tab-closes-workspace",
                until([&]{return tabs->count()==0 && !viewer.isVisible();},800));
        };
        const auto compactMesh=[](QWidget* canvas) {
            auto* panel=canvas->parentWidget();
            const auto* display=widget<QToolButton>(panel,"OpenFoamMeshDisplay");
            const auto* exportVtk=widget<QPushButton>(panel,"OpenFoamExportVtk");
            const auto* legend=widget<QLabel>(canvas,"OpenFoamMeshLegend");
            const auto* choices=widget<OpenFoamChoiceTable>(panel,"OpenFoamMeshSurface");
            return display->isVisible() && exportVtk->isVisible() && display->y()==exportVtk->y() &&
                exportVtk->geometry().right()<=choices->geometry().right() &&
                qAbs(choices->y()-canvas->y())<=2 &&
                canvas->geometry().bottom()>=panel->contentsRect().bottom()-10 &&
                exportVtk->text().isEmpty() && exportVtk->icon().name()=="studio-format:VTK" &&
                legend->isVisible() && canvas->rect().contains(legend->geometry()) &&
                legend->text().contains(uiText("凹单元")) && legend->text().contains(uiText("凹面"));
        };
        const auto closeAt=[&](int index){
            auto* button=qobject_cast<QAbstractButton*>(workspaceTabs->tabButton(index,QTabBar::RightSide));
            return button?button:qobject_cast<QAbstractButton*>(workspaceTabs->tabButton(index,QTabBar::LeftSide));
        };
        const auto openSavedCase=[&](const QString& path) -> OpenFoamDialog* {
            auto* action=primaryMenu_->findChild<QAction*>("StudioOpenFoamCase");
            if (!action || !pickPath(action,path))
                throw std::runtime_error("Cannot open the saved OpenFOAM case from the Menu.");
            for (auto* page: workspace_->findChildren<QWidget*>("OpenFoamDialog")) {
                if (page->isVisible() && !page->findChild<QPushButton*>("OpenFoamStart")) {
                    if (auto* result=dynamic_cast<OpenFoamDialog*>(page)) return result;
                }
            }
            throw std::runtime_error("The OpenFOAM case did not open in a standalone tab.");
        };
        const auto runtimePath = input["runtime"].toString(runtime->text());
        const auto outputPath = workflowOutput_+"/工况 输出";
        if(input.contains("runtime"))runtime->setText(runtimePath);
        outputField->setText(outputPath);
        workspace_->activate(otherDocument);
        const int documentsWithTool=workspaceTabs->count();
        const bool otherActive=otherDocument->isVisible() && !dialog->isVisible() && workspace_->active()==otherDocument;
        workspace_->activate(this);
        openFoamAction_->trigger();
        workflowCase("openfoam-tab-retains-session",otherActive && dialog->isVisible() && workspace_->active()==this &&
            workspaceTabs->count()==documentsWithTool && openFoamDialog_==dialog && outputField->text()==outputPath);
        if (!otherDocument->session_.load(input["open_box"].toString()) ||
            !until([otherDocument]{return !otherDocument->session_.busy();},60000) || !otherDocument->session_.ready())
            throw std::runtime_error("Cannot load the second workspace document.");
        workspace_->activate(otherDocument);
        const int otherIndex=workspaceTabs->currentIndex();
        otherDocument->openFoamAction_->trigger();
        const QPointer<OpenFoamDialog> otherTool=otherDocument->openFoamDialog_;
        const bool otherToolActive=otherTool && otherTool->isVisible() && workspace_->active()==otherDocument &&
            workspaceTabs->count()==documentsWithTool+1;
        QApplication::processEvents();
        const auto firstModel=workspaceTabs->tabRect(0);
        const auto firstTool=workspaceTabs->tabRect(1);
        const auto secondModel=workspaceTabs->tabRect(otherIndex);
        const auto secondTool=workspaceTabs->tabRect(workspaceTabs->currentIndex());
        workflowCase("openfoam-attached-to-its-model-tab",otherIndex==2&&workspaceTabs->currentIndex()==3&&
            workspaceTabs->tabText(1)==QStringLiteral("OpenFOAM")&&workspaceTabs->tabText(3)==QStringLiteral("OpenFOAM")&&
            !workspaceTabs->tabIcon(1).isNull()&&!workspaceTabs->tabIcon(3).isNull()&&
            firstModel.right()+1==firstTool.left()&&secondModel.right()+1==secondTool.left()&&
            closeAt(0)&&closeAt(1)&&closeAt(2)&&closeAt(3)&&
            workspaceTabs->tabToolTip(1).isEmpty()&&workspaceTabs->tabToolTip(3).isEmpty()&&
            workspaceTabs->grab().save(workflowOutput_+"/views/workspace-paired-tabs.png"));
        auto* otherClose=closeAt(otherIndex);
        if(otherClose)otherClose->click();
        // The document's QWidget is deleted after its close event; the
        // associated page must disappear from the workspace immediately.
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        workflowCase("openfoam-tab-follows-document-close",otherToolActive && otherClose &&
            workspaceTabs->count()==2 && workspace_->documents()==QList<MainWindow*>{this} &&
            (!otherTool || !otherTool->isVisible()) && openFoamDialog_==dialog,
            QString("other-active=%1 tabs=%2 documents=%3 tool-alive=%4")
                .arg(otherToolActive).arg(workspaceTabs->count()).arg(workspace_->documents().size()).arg(bool(otherTool)));
        workspace_->activate(this);
        openFoamAction_->trigger();
        auto* flowModel=widget<StudioOptionButtons>(dialog,"OpenFoamFlowModel");
        auto* fieldInterval=widget<QSpinBox>(dialog,"OpenFoamFieldInterval");
        auto* waterNu=widget<QDoubleSpinBox>(dialog,"OpenFoamWaterNu");
        auto* turbulentK=widget<QDoubleSpinBox>(dialog,"OpenFoamTurbulenceK");
        auto* turbulentOmega=widget<QDoubleSpinBox>(dialog,"OpenFoamTurbulenceOmega");
        auto* turbulentNu=widget<QDoubleSpinBox>(dialog,"OpenFoamTurbulenceNut");
        auto* settingsPage=widget<QScrollArea>(dialog,"OpenFoamSettingsScroll");
        QApplication::processEvents();
        auto* stageControl=widget<StudioOptionButtons>(dialog,"OpenFoamSolver");
        // Cocoa can constrain the initial window to the runner's small screen.
        // Keep the original layout for inspection, then exercise the wide layout.
        const auto previousMinimum=workspace_->minimumSize();
        if (workspace_->width()<1280 || workspace_->height()<820) {
            snap("workspace-parameters-initial");
            workspace_->setMinimumSize(previousMinimum.expandedTo(QSize(1280,820)));
            resizeWorkspace({1280,820});
        }
        const bool wideScreenshot=snap("workspace-parameters-zh");
        const QPoint numericsBefore=flowModel->mapTo(dialog,QPoint());
        const int scrollBefore=settingsPage->verticalScrollBar()->value();
        stageControl->option(3)->click();
        QApplication::processEvents();
        const QPoint numericsAfter=flowModel->mapTo(dialog,QPoint());
        const int scrollAfter=settingsPage->verticalScrollBar()->value();
        stageControl->option(0)->click();
        QApplication::processEvents();
        auto* runActions=widget<QWidget>(dialog,"OpenFoamRunActions");
        auto* generate=widget<QPushButton>(runActions,"OpenFoamGenerateMesh");
        const auto actionsBelowHull=[&] {
            return settingsPage->isAncestorOf(start) && start->parentWidget()==stop->parentWidget() &&
                stop->parentWidget()==generate->parentWidget() &&
                runActions->mapTo(dialog,QPoint()).x()==layers->mapTo(dialog,QPoint()).x() &&
                runActions->mapTo(dialog,QPoint()).y()>draft->mapTo(dialog,QPoint(0,draft->height())).y() &&
                settingsPage->viewport()->rect().contains(QRect(start->mapTo(settingsPage->viewport(),QPoint()),start->size()));
        };
        workflowCase("openfoam-single-case-import-and-inline-run-actions",
            !dialog->findChild<QPushButton*>("OpenFoamReadCase") &&
            !dialog->findChild<QPushButton*>("OpenFoamOpenFolder") &&
            actionsBelowHull() && generate->isEnabled() && start->isEnabled() && !stop->isEnabled(),
            QString("inline=%1 generate=%2 start=%3 stop=%4").arg(actionsBelowHull())
                .arg(generate->isEnabled()).arg(start->isEnabled()).arg(stop->isEnabled()));
        workflowCase("openfoam-wide-settings-columns",numericsBefore==numericsAfter &&
            numericsBefore.x()>stageControl->mapTo(dialog,QPoint()).x()+stageControl->width() &&
            settingsPage->horizontalScrollBar()->maximum()==0 && wideScreenshot,
            QString("controls before=(%1,%2) after=(%3,%4), solver right=%5, scroll=%6/%7")
                .arg(numericsBefore.x()).arg(numericsBefore.y()).arg(numericsAfter.x()).arg(numericsAfter.y())
                .arg(stageControl->mapTo(dialog,QPoint()).x()+stageControl->width()).arg(scrollBefore).arg(scrollAfter));
        workspace_->setMinimumSize(previousMinimum);
        const auto tooltipAt=[](QWidget* target,QPoint position,const QString& expected){
            QHelpEvent hover(QEvent::ToolTip,position,target->mapToGlobal(position));
            QApplication::sendEvent(target,&hover);
            const bool visible=QToolTip::isVisible()&&QToolTip::text()==expected;
            QToolTip::hideText();
            return visible;
        };
        settingsPage->ensureWidgetVisible(outputField,0,4);
        QApplication::processEvents();
        const auto shortPath=QStringLiteral("D:/OpenFOAM/Case");
        outputField->setText(shortPath);
        const bool shortTip=tooltipAt(outputField,outputField->rect().center(),shortPath);
        outputField->setText(shortPath+QStringLiteral("/long-directory").repeated(40));
        const bool longTip=tooltipAt(outputField,outputField->rect().center(),outputField->text());
        outputField->setText(outputPath);
        workflowCase("openfoam-tooltip-path-only-when-clipped",!shortTip&&longTip,
                     QString("complete=%1 clipped=%2").arg(shortTip).arg(longTip));

        settingsPage->ensureWidgetVisible(stageControl,0,4);
        QApplication::processEvents();
        QSet<QString> icons;
        bool distinct=true;
        for(int i=0;i<stageControl->count();++i){
            auto* button=stageControl->option(i);
            icons.insert(button->icon().name());
            distinct&=button->isVisible()&&!button->icon().isNull()&&!button->text().isEmpty()&&
                button->toolTip().isEmpty()&&!button->accessibleDescription().isEmpty();
        }
#ifdef Q_OS_WIN
        constexpr int expectedMethods = 6;
#else
        constexpr int expectedMethods = 5;
#endif
        workflowCase("openfoam-solver-buttons",stageControl->count()==expectedMethods&&icons.size()==expectedMethods&&stageControl->currentIndex()==0);
        workflowCase("openfoam-tooltip-choice-only-when-needed",distinct);

        QToolButton iconOnly(dialog);
        iconOnly.setIcon(studioIcon("OpenFile"));
        iconOnly.setText(shortPath);
        iconOnly.setToolTip(shortPath);
        iconOnly.setToolButtonStyle(Qt::ToolButtonIconOnly);
        workflowCase("openfoam-tooltip-icon-action-stays-available",tooltipAt(&iconOnly,iconOnly.rect().center(),shortPath));
        const auto captureMethods=[&](StudioOptionButtons* methods,const QString& name){
            settingsPage->ensureWidgetVisible(methods,0,4);
            if(!snap(name)||methods->count()!=expectedMethods)return false;
            for(int i=0;i<methods->count();++i){
                const auto* b=methods->option(i);
                if(!methods->rect().contains(QRect(b->mapTo(methods,QPoint()),b->size())))return false;
            }
            return true;
        };
        workflowCase("solver-buttons-fit",captureMethods(stageControl,"solver-methods"));
        const auto captureOptionButtons=[&](StudioOptionButtons* choice,const QString& name) {
            settingsPage->ensureWidgetVisible(choice,0,4);
            if (!snap(name) || choice->count()!=2) return false;
            const auto* first=choice->option(0);
            const auto* second=choice->option(1);
            const auto bounds=choice->rect();
            return first->isVisible() && second->isVisible() &&
                first->geometry().top()==second->geometry().top() &&
                bounds.contains(QRect(first->mapTo(choice,QPoint()),first->size())) &&
                bounds.contains(QRect(second->mapTo(choice,QPoint()),second->size())) &&
                first->isChecked()==(choice->currentIndex()==0) &&
                second->isChecked()==(choice->currentIndex()==1);
        };
        stageControl->option(stageControl->findData(QStringLiteral("propellerDisk")))->click();
        auto* rpmChoice=widget<StudioOptionButtons>(dialog,"OpenFoamPropellerRpmMode");
        auto* coeffChoice=widget<StudioOptionButtons>(dialog,"OpenFoamPropellerCoefficientMode");
        workflowCase("rpm-buttons",captureOptionButtons(rpmChoice,"rpm-options"));
        rpmChoice->option(1)->click();
        workflowCase("coefficient-buttons",captureOptionButtons(coeffChoice,"coefficient-options")&&
            widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerMinRPM")->isVisibleTo(dialog)&&
            !widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerRPM")->isVisibleTo(dialog));
        coeffChoice->option(1)->click();
        workflowCase("curve-buttons",widget<QTableWidget>(dialog,"OpenFoamPropellerCurve")->isVisibleTo(dialog)&&
            !widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerKt")->isVisibleTo(dialog));
        coeffChoice->option(0)->click();
        rpmChoice->option(0)->click();
        stageControl->option(0)->click();
        const fs::OpenFoamRequest defaults;
        const auto closeTo=[](double actual,double expected) {
            return std::abs(actual-expected)<=std::abs(expected)*1e-8;
        };
        workflowCase("openfoam-default-flow-and-time-step",flowModel->currentData().toString()=="laminar" &&
            fieldInterval->value()==1 && fieldInterval->minimum()==1 &&
            closeTo(waterNu->value()*1e-6,defaults.waterKinematicViscosity) && !turbulentK->isEnabled());
        const auto pendingResults=[&] {
            for (int i=1;i<pages->count();++i)
                if (pages->isTabEnabled(i)) return false;
            return pages->currentIndex()==0;
        };
        workflowCase("openfoam-results-disabled-before-computation",pendingResults());
        const auto checkSourcePreserved=[&](const QString& source,const QJsonObject& before,const QJsonObject& during){
            const auto after=sourceResults(dialog);
            workflowArtifacts_["source_results"]=QJsonObject{{"before",before},{"during",during},{"after",after}};
            workflowCase("sampling-keeps-source-results",before["path"].toString()==QFileInfo(source).canonicalFilePath() &&
                before["frame_count"].toInt()>0 && before["faces"].toInt()>0 && !before["curves"].toArray().isEmpty() &&
                !before["numeric_sha256"].toString().isEmpty() && before["flow_enabled"].toBool() &&
                before["curve_enabled"].toBool() && before==during && before==after);
        };
        const auto acceptance=input["acceptance"].toObject();
        if (!acceptance["line_source"].toString().isEmpty() || !acceptance["slice_source"].toString().isEmpty()) {
            QSettings settings;
            settings.setValue("OpenFOAM/installationDirectory",runtimePath);
            settings.setValue("OpenFOAM/outputDirectory",outputPath);
        }
        if (const auto source=acceptance["line_source"].toString(); !source.isEmpty()) {
            dialog=openSavedCase(source);
            pages=widget<QTabWidget>(dialog,"OpenFoamPages");
            workflowCase("line-load-source",
                dialog->property("openfoam_case_path").toString()==QFileInfo(source).canonicalFilePath());
            pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamSampling"));
            auto* types=widget<StudioOptionButtons>(dialog,"OpenFoamSamplingType");
            auto* times=widget<OpenFoamChoiceTable>(dialog,"OpenFoamSliceTime");
            auto* count=widget<QSpinBox>(dialog,"OpenFoamLineSamples");
            auto* sample=widget<QPushButton>(dialog,"OpenFoamSampleSlice");
            const auto time=acceptance["line_time"].toString();
            const auto start=acceptance["line_start_m"].toArray(), end=acceptance["line_end_m"].toArray();
            const auto samples=acceptance["line_samples"].toInt();
            types->setCurrentIndex(types->findData(1));
            times->selectRow(times->findData(time));
            const auto setEndpoints=[&](const QJsonArray& last) {
                for (int axis=0; axis<3; ++axis) {
                    const auto suffix=QByteArray(1,'X'+axis);
                    widget<QDoubleSpinBox>(dialog,("OpenFoamLineStart"+suffix).constData())->setValue(start.at(axis).toDouble());
                    widget<QDoubleSpinBox>(dialog,("OpenFoamLineEnd"+suffix).constData())->setValue(last.at(axis).toDouble());
                }
            };
            setEndpoints(start);
            sample->click();
            workflowCase("line-identical-endpoints-rejected", !dialog->running() &&
                dialog->property("openfoam_case_path").toString()==QFileInfo(source).canonicalFilePath());
            setEndpoints(end);
            count->setValue(samples);
            workflowCase("line-select-saved-time-and-endpoints",sample->isEnabled() &&
                types->accessibleName()==uiText("采样方式") &&
                times->horizontalHeaderItem(0)->text()==uiText("保存时间") && snap("line-settings"));
            auto* mainFrame=widget<QComboBox>(dialog,"OpenFoamFrame");
            if (mainFrame->count()>1) mainFrame->setCurrentIndex(0);
            const auto mainResults=sourceResults(dialog);
            sample->click();
            const auto during=sourceResults(dialog);
            const auto resultPath=dialog->property("openfoam_sample_path").toString();
            if (resultPath.isEmpty() || resultPath==QFileInfo(source).canonicalFilePath() || !until([&] {
                const auto state=dialog->property("openfoam_sample_state").toString();
                return state=="completed" || state=="failed";
            },60000)) throw std::runtime_error("Independent OpenFOAM line sampling timed out.");
            checkSourcePreserved(source,mainResults,during);
            const auto sampled=jsonFile(resultPath+"/run.json");
            workflowArtifacts_["line_result"]=sampled;
            workflowArtifacts_["line_case_path"]=resultPath;
            const auto data=sampled["line"].toObject();
            const auto valid=data["valid_samples"].toInt();
            workflowCase("line-native-sampling-completed",sampled["state"]=="completed" && sampled["operation"]=="line" &&
                data["start_m"].toArray()==start && data["end_m"].toArray()==end && closeTo(data["time_s"].toDouble(),time.toDouble()) &&
                data["samples"].toInt()==samples && valid>2 && (!acceptance["line_expect_gaps"].toBool() || valid<samples) &&
                !QFileInfo::exists(resultPath+"/logs/solve.log"), sampled["error"].toString());
            if (sampled["state"]!="completed") { finishWorkflow(); return; }
            auto* metrics=widget<OpenFoamChoiceTable>(dialog,"OpenFoamSampledLineMetric");
            auto* plot=widget<CalculationPlot>(dialog,"OpenFoamSampledLinePlot");
            const bool single=acceptance["solver"]=="incompressibleFluid";
            const int fieldCount=single ? 2 : 3;
            bool plotted=pages->currentWidget()==widget<QWidget>(dialog,"OpenFoamSampling") && metrics->rowCount()==fieldCount;
            const QStringList captures=QStringList{"line-pressure", "line-speed", "line-water-fraction"}.mid(0,fieldCount);
            for (int i=0; i<captures.size() && plotted; ++i) {
                metrics->selectRow(i);
                const auto rendered=snap(captures[i]);
                const auto evidence=plot->evidence();
                const auto curves=evidence["curves"].toArray();
                const auto panels=evidence["panels"].toArray();
                plotted=rendered && curves.size()==1 && curves.at(0).toObject()["points"].toInt()==samples &&
                    evidence["points"].toInt()==valid && panels.size()==1 &&
                    panels.at(0).toObject()["x_title"].toString()==uiText("距离 (m)");
                if (acceptance["line_expect_internal_gap"].toBool())
                    plotted=plotted && evidence["segments"].toInt()<valid-1;
            }
            workflowCase(single ? "line-two-distance-curves" : "line-three-distance-curves",plotted);
            const auto exported=workflowOutput_+"/custom-line.csv";
            workflowCase("line-export-csv",pickPath(widget<QPushButton>(dialog,"OpenFoamExportSampledLine"),exported) &&
                QFileInfo(exported).size()>0 && dictionaryText(exported)==dictionaryText(resultPath+"/line.csv"));
            if (acceptance["slice_coordinate_m"].isDouble()) {
                const auto lineDigest=plot->evidence().value("numeric_sha256").toString();
                auto* sliceCanvas=widget<QWidget>(dialog,"OpenFoamSampledSliceCanvas");
                types->setCurrentIndex(types->findData(0));
                auto* axes=widget<StudioOptionButtons>(dialog,"OpenFoamSliceAxis");
                axes->setCurrentIndex(axes->findData(acceptance["slice_axis"].toInt()));
                widget<QDoubleSpinBox>(dialog,"OpenFoamSliceCoordinate")->setValue(acceptance["slice_coordinate_m"].toDouble());
                sample->click();
                const auto planePath=dialog->property("openfoam_sample_path").toString();
                const bool planeCompleted=planePath!=resultPath && !planePath.isEmpty() &&
                    until([&]{
                        // The worker can finish before the workspace handles its queued result.
                        const auto state=dialog->property("openfoam_sample_state").toString();
                        return state=="completed" || state=="failed" || state=="cancelled";
                    },60000) &&
                    dialog->property("openfoam_sample_state").toString()=="completed";
                const auto faces=sliceCanvas->property("openfoam_faces").toInt();
                types->setCurrentIndex(types->findData(1));
                const bool lineRetained=plot->isVisible() && !lineDigest.isEmpty() &&
                    plot->evidence().value("numeric_sha256").toString()==lineDigest;
                types->setCurrentIndex(types->findData(0));
                const bool planeRetained=faces>0 && sliceCanvas->isVisible() &&
                    sliceCanvas->property("openfoam_faces").toInt()==faces;
                const bool mainRetained=sourceResults(dialog)==mainResults;
                workflowCase("sampling-keeps-plane-and-line",planeCompleted && lineRetained && planeRetained && mainRetained,
                    QString("plane completed=%1, faces=%2, line retained=%3, plane retained=%4, main results retained=%5")
                    .arg(planeCompleted).arg(faces).arg(lineRetained).arg(planeRetained).arg(mainRetained));
            }
            dialog->close();
            dialog=openSavedCase(resultPath);
            workflowCase("line-reopen-result",
                dialog->property("openfoam_case_path").toString()==QFileInfo(source).canonicalFilePath() &&
                widget<QWidget>(dialog,"OpenFoamSampledLinePlot")->isVisible() &&
                widget<OpenFoamChoiceTable>(dialog,"OpenFoamSampledLineMetric")->rowCount()==fieldCount &&
                widget<QSpinBox>(dialog,"OpenFoamLineSamples")->value()==samples &&
                widget<OpenFoamChoiceTable>(dialog,"OpenFoamSliceTime")->currentData().toString()==time);
            if (dialog) {
                setUiLanguage("en");
                resizeWorkspace({790,700});
                widget<QTabWidget>(dialog,"OpenFoamPages")->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamSampling"));
                QApplication::processEvents();
                auto* form=widget<QWidget>(dialog,"OpenFoamSampling")->findChild<QScrollArea*>();
                workflowCase("line-form-fits-narrow-workspace",form && form->horizontalScrollBar()->maximum()==0 &&
                    widget<QDoubleSpinBox>(dialog,"OpenFoamLineEndZ")->isVisible(),
                    QString("horizontal overflow=%1").arg(form ? form->horizontalScrollBar()->maximum() : -1));
                workflowCase("line-english-settings", widget<QPushButton>(dialog,"OpenFoamSampleSlice")->text()=="Sample line" &&
                    widget<StudioOptionButtons>(dialog,"OpenFoamSamplingType")->accessibleName()=="Sampling method" &&
                    dialog->grab().save(workflowOutput_+"/views/line-settings-en.png"));
                setUiLanguage("zh");
                dialog->close();
            }
            finishWorkflow();
            return;
        }
        if (const auto source=acceptance["slice_source"].toString(); !source.isEmpty()) {
            dialog=openSavedCase(source);
            pages=widget<QTabWidget>(dialog,"OpenFoamPages");
            workflowCase("slice-load-source",
                dialog->property("openfoam_case_path").toString()==QFileInfo(source).canonicalFilePath());
            pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamSampling"));
            auto* times=widget<OpenFoamChoiceTable>(dialog,"OpenFoamSliceTime");
            auto* axes=widget<StudioOptionButtons>(dialog,"OpenFoamSliceAxis");
            auto* coordinate=widget<QDoubleSpinBox>(dialog,"OpenFoamSliceCoordinate");
            auto* sample=widget<QPushButton>(dialog,"OpenFoamSampleSlice");
            const auto time=acceptance["slice_time"].toString();
            const auto axis=acceptance["slice_axis"].toInt();
            const auto position=acceptance["slice_coordinate_m"].toDouble();
            axes->setCurrentIndex(axes->findData(axis));
            times->selectRow(times->findData(time));
            coordinate->setValue(position);
            workflowCase("slice-select-saved-time-and-plane", sample->isEnabled() &&
                times->currentData().toString()==time && axes->currentData().toInt()==axis &&
                closeTo(coordinate->value(),position) && snap("slice-settings"));
            auto* mainFrame=widget<QComboBox>(dialog,"OpenFoamFrame");
            if (mainFrame->count()>1) mainFrame->setCurrentIndex(0);
            const auto mainResults=sourceResults(dialog);
            sample->click();
            const auto during=sourceResults(dialog);
            const auto resultPath=dialog->property("openfoam_sample_path").toString();
            if (resultPath.isEmpty() || resultPath==QFileInfo(source).canonicalFilePath() || !until([&] {
                const auto state=dialog->property("openfoam_sample_state").toString();
                return state=="completed" || state=="failed";
            },60000)) throw std::runtime_error("Independent OpenFOAM plane sampling timed out.");
            checkSourcePreserved(source,mainResults,during);
            const auto sampled=jsonFile(resultPath+"/run.json");
            workflowArtifacts_["slice_result"]=sampled;
            workflowArtifacts_["slice_case_path"]=resultPath;
            const auto data=sampled["slice"].toObject();
            workflowCase("slice-native-sampling-completed",sampled["state"]=="completed" && sampled["operation"]=="slice" &&
                data["axis"].toInt()==axis && closeTo(data["coordinate_m"].toDouble(),position) &&
                closeTo(data["time_s"].toDouble(),time.toDouble()) && !QFileInfo::exists(resultPath+"/logs/solve.log"),
                sampled["error"].toString());
            if (sampled["state"]!="completed") { finishWorkflow(); return; }
            auto* flow=widget<QWidget>(dialog,"OpenFoamSampledSlice");
            auto* field=widget<OpenFoamChoiceTable>(flow,"OpenFoamField");
            const auto hasColoredCells=[](QWidget* canvas) {
                const auto image=canvas->grab().toImage();
                const auto scale=image.devicePixelRatio();
                int colored=0;
                // Exclude the axes and legend to check the slice itself.
                for (int y=20*scale; y<image.height()-55*scale; y+=3) {
                    for (int x=59*scale; x<image.width()-123*scale; x+=3) {
                        if (image.pixelColor(x,y).saturation()>100 && ++colored>=200) return true;
                    }
                }
                return false;
            };
            auto* canvas=widget<QWidget>(flow,"OpenFoamSampledSliceCanvas");
            const bool single=acceptance["solver"]=="incompressibleFluid";
            const int fieldCount=single ? 2 : 3;
            bool fieldsRendered=pages->currentWidget()==widget<QWidget>(dialog,"OpenFoamSampling") && field->rowCount()==fieldCount &&
                widget<OpenFoamChoiceTable>(flow,"OpenFoamSurface")->currentData().toString()=="slice";
            const QStringList captures=QStringList{"slice-pressure", "slice-speed", "slice-water-fraction"}.mid(0,fieldCount);
            for (int i=0; i<captures.size(); ++i) {
                field->selectRow(i);
                fieldsRendered=fieldsRendered && canvas->property("openfoam_faces").toInt()>0 &&
                    snap(captures[i]) && hasColoredCells(canvas);
            }
            workflowCase("slice-color-result",fieldsRendered);
            const auto exported=workflowOutput_+"/custom-plane.vtk";
            workflowCase("slice-export-vtk",pickPath(widget<QPushButton>(flow,"OpenFoamExportSampledSlice"),exported) &&
                QFileInfo(exported).size()>0 && dictionaryText(exported)==dictionaryText(resultPath+"/slice.vtk"));
            dialog->close();
            dialog=openSavedCase(resultPath);
            workflowCase("slice-reopen-result",
                dialog->property("openfoam_case_path").toString()==QFileInfo(source).canonicalFilePath() &&
                widget<QWidget>(dialog,"OpenFoamSampledSliceCanvas")->isVisible() &&
                hasColoredCells(widget<QWidget>(dialog,"OpenFoamSampledSliceCanvas")) &&
                widget<OpenFoamChoiceTable>(dialog,"OpenFoamSliceTime")->currentData().toString()==time);
            if (dialog) dialog->close();
            finishWorkflow();
            return;
        }
        if (acceptance["mesh_only"].toBool()) {
            auto* generate=widget<QPushButton>(dialog,"OpenFoamGenerateMesh");
            fieldInterval->setValue(21); // Deliberately invalid for a solve. Meshing never writes flow frames.
            workflowCase("mesh-action-available",generate->isEnabled() && snap("generate-mesh"));
            auto* meshPage=widget<QWidget>(dialog,"OpenFoamMesh");
            auto* meshChoices=widget<OpenFoamChoiceTable>(meshPage,"OpenFoamMeshSurface");
            auto* canvas=widget<QWidget>(meshPage,"OpenFoamMeshCanvas");
            QElapsedTimer meshClock;
            meshClock.start();
            generate->click();
            const auto casePath=dialog->property("openfoam_case_path").toString();
            QJsonObject live;
            QHash<QString,QSet<QString>> iterations;
            QHash<QString,QSet<QString>> nativeIterations;
            QHash<QString,QImage> nativeImages;
            QJsonArray sequence;
            QVector<QByteArray> images;
            qint64 lastCapture=-50;
            int partialSurfaceFaces=0, changedNativeFrames=0;
            QHash<QString,qint64> nativePids;
            int differentBackgroundFrames=0;
            const auto nativeMesherActive=[&](qint64 pid, bool background) {
#ifdef Q_OS_WIN
                if (pid<=0) return false;
                const QString stage=background?"background_mesh":"hull_mesh";
                auto& nativePid=nativePids[stage];
                if (!nativePid) {
                    QFile log(casePath+"/logs/"+stage+".log");
                    if (!log.open(QIODevice::ReadOnly)) return false;
                    const auto header=QString::fromLatin1(log.read(2048));
                    static const QRegularExpression pidLine(R"((?:^|\n)PID\s*:\s*(\d+))");
                    if (!header.contains(background?"fs26BlockMesh.exe":"snappyHexMesh.exe")) return false;
                    nativePid=pidLine.match(header).captured(1).toLongLong();
                }
                if (nativePid!=pid) return false;
                const auto handle=OpenProcess(SYNCHRONIZE,FALSE,DWORD(pid));
                if (!handle) return false;
                const bool active=WaitForSingleObject(handle,0)==WAIT_TIMEOUT;
                CloseHandle(handle);
                return active;
#else
                Q_UNUSED(pid);
                Q_UNUSED(background);
                return false;
#endif
            };
            if (casePath.isEmpty() || !until([&] {
                const auto state=dialog->property("openfoam_state").toString();
                const auto id=canvas->property("openfoam_surface").toString();
                const auto faces=canvas->property("openfoam_faces").toInt();
                if (id=="surface" && canvas->isVisible() && faces>0 &&
                    dialog->property("openfoam_stage")=="geometry_export" &&
                    !QFileInfo::exists(casePath+"/cfd_geometry/geometry_manifest.json"))
                    partialSurfaceFaces=partialSurfaceFaces ? qMin(partialSurfaceFaces,faces) : faces;
                if (state=="running" && pendingResults() && canvas->isVisible() && !id.isEmpty() && faces>0 &&
                    !live.contains(id)) {
                    live[id]=QJsonObject{{"faces",faces},{"elapsed_ms",meshClock.elapsed()},
                                         {"stage",dialog->property("openfoam_stage").toString()}};
                    snap("mesh-live-"+id);
                }
                if (canvas->isVisible() && faces>0 && images.size()<900 && meshClock.elapsed()-lastCapture>=(id=="background"?10:40)) {
                    lastCapture=meshClock.elapsed();
                    auto image=canvas->grab().toImage().scaledToWidth(760,Qt::SmoothTransformation);
                    const auto iteration=canvas->property("openfoam_mesh_iteration").toString();
                    const auto pid=canvas->property("openfoam_mesh_worker_pid").toLongLong();
                    const bool nativeActive=state=="running" && !iteration.isEmpty() && nativeMesherActive(pid,id=="background");
                    if (state=="running" && !iteration.isEmpty()) iterations[id].insert(iteration);
                    if (nativeActive && !nativeIterations[id].contains(iteration)) {
                        if (nativeImages.contains(id) && image!=nativeImages[id]) {
                            if (id=="background") ++differentBackgroundFrames;
                            else ++changedNativeFrames;
                        }
                        nativeImages[id]=image;
                        nativeIterations[id].insert(iteration);
                    }
                    sequence.append(QJsonObject{{"ms",lastCapture},{"stage",id},{"iteration",iteration},
                        {"native_active",nativeActive},{"faces",faces},
                        {"paint_ms",canvas->property("openfoam_paint_ms").toInt()}});
                    QByteArray bytes;
                    QBuffer buffer(&bytes);
                    if (buffer.open(QIODevice::WriteOnly) && image.save(&buffer,"JPEG",90))
                        images.append(std::move(bytes));
                }
                return state=="completed" || state=="failed";
            },120000,10)) throw std::runtime_error("Mesh generation timed out.");
            const auto frameDirectory=workflowOutput_+"/views/mesh-motion";
            QDir().mkpath(frameDirectory);
            for (qsizetype i=0;i<images.size();++i) {
                QFile frame(frameDirectory+QString("/%1.jpg").arg(i,4,10,QChar('0')));
                if (!frame.open(QIODevice::WriteOnly) || frame.write(images[i])!=images[i].size())
                    throw std::runtime_error("Cannot save the mesh preview recording.");
            }
            workflowArtifacts_["live_mesh_frames"]=sequence;
            workflowCase("mesh-native-iterations-visible-while-running",
                nativeIterations["refined"].size()>=2 && nativeIterations["hull"].size()>=2 &&
                changedNativeFrames>=2);
            workflowArtifacts_["native_refinement_iterations"]=nativeIterations["refined"].size();
            workflowArtifacts_["native_snapping_iterations"]=nativeIterations["hull"].size();
            workflowArtifacts_["native_background_iterations"]=nativeIterations["background"].size();
            if (acceptance["background_live"].toBool())
                workflowCase("background-native-batches-visible-while-running",
                    nativeIterations["background"].size()>=3 && differentBackgroundFrames>=2);
            workflowArtifacts_["partial_surface_faces"]=partialSurfaceFaces;
            const auto result=jsonFile(casePath+"/run.json");
            workflowArtifacts_["openfoam_result"]=result;
            const auto mesh=result["mesh"].toObject();
            workflowArtifacts_["live_mesh_views"]=live;
            const auto surface=live["surface"].toObject();
            const auto background=live["background"].toObject();
            const auto refined=live["refined"].toObject();
            const auto hull=live["hull"].toObject();
            const auto geometry=jsonFile(casePath+"/cfd_geometry/geometry_manifest.json");
            workflowCase("mesh-surface-and-background-visible-during-run",
                partialSurfaceFaces>0 && partialSurfaceFaces<geometry["triangle_count"].toInt() &&
                surface["faces"].toInt()>0 && background["faces"].toInt()>0 &&
                surface["elapsed_ms"].toInt()<background["elapsed_ms"].toInt());
            workflowCase("mesh-refined-and-snapped-visible-during-run",
                refined["stage"]=="hull_mesh" && hull["faces"].toInt()>0 &&
                iterations["refined"].size()>=3 && iterations["hull"].size()>=3 &&
                background["elapsed_ms"].toInt()<refined["elapsed_ms"].toInt() &&
                refined["elapsed_ms"].toInt()<hull["elapsed_ms"].toInt());
            workflowCase("mesh-generated-and-checked",result["state"]=="completed" && result["operation"]=="mesh" &&
                mesh["standard_passed"].toBool() && mesh["cells"].toInt()>0 && mesh.contains("extended_passed"));
            workflowCase("mesh-operation-stops-before-initialization-and-solve",result["stage"]=="mesh_preview" &&
                !QFileInfo::exists(casePath+"/logs/initial_fields.log") && !QFileInfo::exists(casePath+"/logs/solve.log") &&
                !QFileInfo::exists(casePath+"/results/forces.csv"));
            bool noMeshTimes=true;
            for (const auto& name:QDir(casePath).entryList(QDir::Dirs|QDir::NoDotAndDotDot)) {
                bool numeric=false;
                const auto t=name.toDouble(&numeric);
                noMeshTimes=noMeshTimes && (!numeric || t==0);
            }
            workflowCase("mesh-iteration-times-retired",noMeshTimes &&
                !QFileInfo::exists(casePath+"/system/snappyPreviewDict"));
            workflowCase("mesh-result-visible",pages->currentWidget()==widget<QWidget>(dialog,"OpenFoamMesh") &&
                showsBothConcavityLayers(canvas) && compactMesh(canvas) && meshChoices->findData("concaveCells")>=0 &&
                meshChoices->findData("concaveFaces")>=0 &&
                snap("mesh-only-result"));
            const auto selectMesh=[&](const QString& id) {
                meshChoices->selectRow(meshChoices->findData(id));
                return canvas->property("openfoam_surface")==id && canvas->property("openfoam_faces").toInt()>0;
            };
            const auto fitted=[&] {
                canvas->grab();
                const auto fit=canvas->property("openfoam_mesh_fit").toRectF();
                return qAbs(fit.center().x()-0.5)<0.001 && qAbs(fit.center().y()-0.5)<0.001 &&
                    qMax(fit.width(),fit.height())>0.90 && qMax(fit.width(),fit.height())<0.96 &&
                    canvas->property("openfoam_mesh_zoom").toDouble()==1;
            };
            bool eachViewFits=meshChoices->rowCount()>=4;
            QJsonObject fits;
            for (int row=0;row<meshChoices->rowCount();++row) {
                meshChoices->selectRow(row);
                const auto id=meshChoices->currentData().toString();
                const bool fitsView=canvas->property("openfoam_surface")==id &&
                    canvas->property("openfoam_faces").toInt()>0 && fitted();
                eachViewFits=eachViewFits && fitsView;
                const auto fit=canvas->property("openfoam_mesh_fit").toRectF();
                fits[id]=QJsonArray{fit.x(),fit.y(),fit.width(),fit.height()};
                snap("mesh-fit-"+id);
            }
            workflowArtifacts_["mesh_fit"]=fits;
            workflowCase("mesh-each-view-fitted",eachViewFits);
            const auto zoom=[&] {
                const auto local=QPointF(canvas->rect().center());
                QWheelEvent wheel(local,canvas->mapToGlobal(local.toPoint()),{},QPoint(0,120),
                                  Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                QApplication::sendEvent(canvas,&wheel);
                canvas->grab();
                return canvas->property("openfoam_mesh_zoom").toDouble()>1;
            };
            const bool switched=selectMesh("background") && zoom() && selectMesh("hull") && fitted();
            const bool zoomed=zoom();
            const auto local=QPointF(canvas->rect().center());
            QMouseEvent doubleClick(QEvent::MouseButtonDblClick,local,canvas->mapToGlobal(local.toPoint()),
                                    Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(canvas,&doubleClick);
            workflowCase("mesh-switch-and-double-click-refit",switched && zoomed && fitted());
            const auto vtkPath=workflowOutput_+"/mesh-only-hull.vtk";
            workflowCase("mesh-result-export",pickPath(widget<QPushButton>(widget<QWidget>(dialog,"OpenFoamMesh"),"OpenFoamExportVtk"),vtkPath) &&
                QFileInfo(vtkPath).size()>0);
            auto* existing=openSavedCase(casePath);
            const bool reopened=
                widget<QTabWidget>(existing,"OpenFoamPages")->currentWidget()==widget<QWidget>(existing,"OpenFoamMesh") &&
                showsBothConcavityLayers(widget<QWidget>(existing,"OpenFoamMeshCanvas"));
            existing->close();
            openFoamAction_->trigger();
            workflowCase("mesh-case-reopened",reopened);
            if (reopened) {
                widget<QLineEdit>(dialog,"OpenFoamOutput")->setText(QFileInfo(casePath).absolutePath());
                auto* stopMesh=widget<QPushButton>(dialog,"OpenFoamStop");
                auto* runningCanvas=widget<QWidget>(dialog,"OpenFoamMeshCanvas");
                widget<QPushButton>(dialog,"OpenFoamGenerateMesh")->click();
                const auto stoppedCase=dialog->property("openfoam_case_path").toString();
                const bool observed=stoppedCase!=casePath && until([&] {
                    return stopMesh->isEnabled() && stopMesh->isVisible() && dialog->property("openfoam_stage")=="hull_mesh" &&
                        runningCanvas->property("openfoam_surface")!="background" &&
                        !runningCanvas->property("openfoam_mesh_iteration").toString().isEmpty();
                },30000);
                if (observed) stopMesh->click();
                const bool stopped=observed && until([&] {
                    return dialog->property("openfoam_state")=="cancelled";
                },8000);
                const auto stoppedStatus=jsonFile(stoppedCase+"/run.json");
                const bool previewDictExists=QFileInfo::exists(stoppedCase+"/system/snappyPreviewDict");
                const bool checksStarted=QFileInfo::exists(stoppedCase+"/logs/mesh_check.log");
                workflowCase("mesh-stop-during-iteration",stopped &&
                    stoppedStatus["state"]=="cancelled" && !previewDictExists && !checksStarted,
                    QString("iteration observed=%1, state=%2, stage=%3, preview dictionary=%4, check started=%5")
                        .arg(observed).arg(stoppedStatus["state"].toString(),stoppedStatus["stage"].toString())
                        .arg(previewDictExists).arg(checksStarted));
            }
            if (reopened && acceptance["mesh_reuse"].toBool()) {
                const auto hashes=result["mesh_cache"].toObject()["files"].toObject();
                const auto meshMatches=[&](const QString& path) {
                    if (hashes.size()<5) return false;
                    for (auto i=hashes.begin();i!=hashes.end();++i) {
                        QFile file(path+"/constant/polyMesh/"+i.key());
                        QCryptographicHash hash(QCryptographicHash::Sha256);
                        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file) ||
                            QString::fromLatin1(hash.result().toHex())!=i.value().toString()) return false;
                    }
                    return true;
                };
                auto* solve=widget<QPushButton>(dialog,"OpenFoamStart");
                widget<QSpinBox>(dialog,"OpenFoamFieldInterval")->setValue(1);
                widget<QDoubleSpinBox>(dialog,"OpenFoamSpeed")->setValue(1.5);
                widget<QDoubleSpinBox>(dialog,"OpenFoamDuration")->setValue(0.05);
                widget<QDoubleSpinBox>(dialog,"OpenFoamStep")->setValue(0.005);
                solve->click();
                const auto solvedPath=dialog->property("openfoam_case_path").toString();
                const bool solved=solvedPath!=casePath && until([&] {
                    const auto state=dialog->property("openfoam_state");
                    return state=="completed" || state=="failed";
                },90000);
                const auto solvedResult=jsonFile(solvedPath+"/run.json");
                workflowArtifacts_["mesh_reuse_result"]=solvedResult;
                workflowCase("mesh-reused-by-start-after-reopening",solved && solvedResult["state"]=="completed" &&
                    solvedResult["reused_mesh_case"]==QFileInfo(casePath).fileName() &&
                    solvedResult["completed_stages"].toArray().contains("mesh_reuse") &&
                    !QFileInfo::exists(solvedPath+"/logs/background_mesh.log") &&
                    !QFileInfo::exists(solvedPath+"/logs/hull_mesh.log") &&
                    QFileInfo(solvedPath+"/results/forces.csv").size()>0,
                    solvedResult["error"].toString());
                workflowCase("mesh-reuse-preserves-source-and-final-grid",meshMatches(casePath) &&
                    meshMatches(solvedPath) && jsonFile(casePath+"/run.json")==result &&
                    !QFileInfo::exists(casePath+"/logs/solve.log"));

                auto* draft=widget<QDoubleSpinBox>(dialog,"OpenFoamDraft");
                // Move the rounded refinement band, not only the initial water surface.
                draft->setValue(draft->value()+1.25);
                solve->click();
                const auto changedPath=dialog->property("openfoam_case_path").toString();
                const bool regenerating=changedPath!=solvedPath && until([&] {
                    return QFileInfo(changedPath+"/logs/background_mesh.log").size()>0;
                },30000);
                if (regenerating && widget<QPushButton>(dialog,"OpenFoamStop")->isEnabled()) {
                    widget<QPushButton>(dialog,"OpenFoamStop")->click();
                    until([&] { return dialog->property("openfoam_state")=="cancelled"; }, 8000);
                }
                workflowCase("mesh-reuse-invalidated-by-draft",regenerating &&
                    !jsonFile(changedPath+"/run.json").contains("reused_mesh_case"));
            }
            if (dialog) dialog->close();
            finishWorkflow();
            return;
        }
        if (!acceptance.isEmpty()) {
            if (acceptance["all_layers"].toBool())
                for (int i=0;i<layers->count();++i) layers->item(i)->setCheckState(Qt::Checked);
            if (acceptance.contains("draft_m")) draft->setValue(acceptance["draft_m"].toDouble());
            const auto requestedModeRow=acceptance["solver"].toString("incompressibleVoF");
            const bool waves=requestedModeRow=="regularWaveMotion";
            const bool movingDisk=requestedModeRow=="propellerDiskMotion";
            const bool motion=waves || movingDisk || requestedModeRow=="stillWaterMotion";
            const bool propulsion=movingDisk || requestedModeRow=="propellerDisk";
            const auto rpmRange=acceptance["propeller_rpm_range"].toObject();
            const auto openWater=acceptance["propeller_disk"].toObject()["curve"].toArray();
            const auto requestedSolver=motion || propulsion ? QStringLiteral("incompressibleVoF") : requestedModeRow;
            const bool single=requestedSolver=="incompressibleFluid";
            auto* solver=widget<StudioOptionButtons>(dialog,"OpenFoamSolver");
            auto* density=widget<QDoubleSpinBox>(dialog,"OpenFoamFluidDensity");
            const auto rho=acceptance["fluid_density_kg_m3"].toDouble(defaults.fluidDensity);
            const auto solverRow=solver->findData(requestedModeRow);
            if (solverRow<0) throw std::runtime_error("Unknown OpenFOAM solver.");
            solver->setCurrentIndex(solverRow);
            density->setValue(rho);
            auto* incidence=widget<QDoubleSpinBox>(dialog,"OpenFoamIncidence");
            const auto angle=acceptance["incidence_deg"].toDouble(defaults.incidenceDegrees);
            if (std::abs(angle)>fs::openFoamMaxIncidenceDegrees || (!single && angle!=0))
                throw std::runtime_error("Invalid OpenFOAM acceptance incidence.");
            incidence->setValue(angle);
            const double velocity=acceptance["speed_m_per_s"].toDouble();
            const double end=acceptance["duration_s"].toDouble();
            const double step=acceptance["step_s"].toDouble();
            const double window=acceptance["window_start_s"].toDouble();
            const int limit=acceptance["wall_timeout_s"].toInt(900);
            if (!((motion && !movingDisk ? velocity==0 : velocity>0) && step>0 && end>=step && window>=0 && window<end &&
                  limit>=30 && limit<=3600))
                throw std::runtime_error("Invalid OpenFOAM acceptance parameters.");
            if (motion) {
                const auto centre=acceptance["centre_of_mass_m"].toArray();
                const double mass=acceptance["mass_kg"].toDouble();
                const double inertia=acceptance["pitch_inertia_kg_m2"].toDouble();
                if (centre.size()!=3 || mass<=0 || inertia<=0)
                    throw std::runtime_error("Invalid OpenFOAM hull motion parameters.");
                start->click();
                workflowCase("motion-requires-mass-and-inertia",dialog->property("openfoam_case_path").toString().isEmpty() &&
                    widget<QLabel>(dialog,"OpenFoamStatus")->text()==uiText("船体质量和纵倾转动惯量必须大于零。"));
                widget<QDoubleSpinBox>(dialog,"OpenFoamHullMass")->setValue(mass);
                widget<QDoubleSpinBox>(dialog,"OpenFoamPitchInertia")->setValue(inertia);
                constexpr const char* axes[]={"OpenFoamCentreOfMassX","OpenFoamCentreOfMassY","OpenFoamCentreOfMassZ"};
                for (int axis=0;axis<3;++axis) widget<QDoubleSpinBox>(dialog,axes[axis])->setValue(centre[axis].toDouble());
            }
            if (!motion || movingDisk) speed->setValue(velocity);
            if (movingDisk) {
                auto* rpmMode=widget<StudioOptionButtons>(dialog,"OpenFoamPropellerRpmMode");
                const auto fixedMode=solver->findData(QStringLiteral("propellerDisk"));
                solver->setCurrentIndex(fixedMode);
                rpmMode->setCurrentIndex(rpmMode->findData(QStringLiteral("search")));
                solver->setCurrentIndex(solverRow);
                workflowCase("moving-propeller-prescribed-speed", speed->isVisibleTo(dialog) &&
                    widget<QDoubleSpinBox>(dialog,"OpenFoamHullMass")->isVisibleTo(dialog) &&
                    widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerRPM")->isVisibleTo(dialog) &&
                    !rpmMode->isVisibleTo(dialog) && rpmRange.isEmpty());
            }
            if (waves) {
                const auto wave=acceptance["regular_wave"].toObject();
                const double height=wave["height_m"].toDouble(), length=wave["length_m"].toDouble();
                const double direction=wave["direction_deg"].toDouble();
                if (!(height>0 && length>=height*7 && std::abs(direction)<=fs::openFoamMaxWaveDirectionDegrees))
                    throw std::runtime_error("Invalid OpenFOAM regular wave parameters.");
                auto* waveHeight=widget<QDoubleSpinBox>(dialog,"OpenFoamWaveHeight");
                auto* waveLength=widget<QDoubleSpinBox>(dialog,"OpenFoamWaveLength");
                auto* waveDirection=widget<QDoubleSpinBox>(dialog,"OpenFoamWaveDirection");
                workflowCase("wave-parameters-available", waveHeight->isVisibleTo(dialog) &&
                    waveLength->isVisibleTo(dialog) && waveDirection->isVisibleTo(dialog));
                waveLength->setValue(length);
                waveHeight->setValue(length/4);
                start->click();
                workflowCase("wave-rejects-excessive-steepness", dialog->property("openfoam_case_path").toString().isEmpty() &&
                    widget<QLabel>(dialog,"OpenFoamStatus")->text()==uiText("规则波波高不能超过波长的七分之一。"));
                waveHeight->setValue(height);
                waveDirection->setValue(direction);
            }
            if (propulsion) {
                const auto disk=acceptance["propeller_disk"].toObject();
                const auto centre=disk["centre_m"].toArray();
                if (centre.size()!=3) throw std::runtime_error("Missing propeller disk centre.");
                constexpr const char* axes[]={"OpenFoamPropellerX","OpenFoamPropellerY","OpenFoamPropellerZ"};
                for (int axis=0;axis<3;++axis) widget<QDoubleSpinBox>(dialog,axes[axis])->setValue(centre[axis].toDouble());
                auto* diameter=widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerDiameter");
                auto* hub=widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerHub");
                workflowCase("propeller-parameters-available",diameter->isVisibleTo(dialog) && hub->isVisibleTo(dialog));
                diameter->setValue(disk["diameter_m"].toDouble());
                hub->setValue(diameter->value());
                start->click();
                workflowCase("propeller-rejects-full-diameter-hub",dialog->property("openfoam_case_path").toString().isEmpty() &&
                    widget<QLabel>(dialog,"OpenFoamStatus")->text()==uiText("毂径必须小于桨径。"));
                hub->setValue(disk["hub_diameter_m"].toDouble());
                widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerRPM")->setValue(disk["rpm"].toDouble());
                if (!rpmRange.isEmpty()) {
                    auto* mode=widget<StudioOptionButtons>(dialog,"OpenFoamPropellerRpmMode");
                    mode->setCurrentIndex(mode->findData(QStringLiteral("search")));
                    auto* minimum=widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerMinRPM");
                    auto* maximum=widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerMaxRPM");
                    auto* fixed=widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerRPM");
                    workflowCase("propeller-search-range-visible",minimum->isVisibleTo(dialog) &&
                        maximum->isVisibleTo(dialog) && !fixed->isVisibleTo(dialog));
                    minimum->setValue(rpmRange["minimum_rpm"].toDouble());
                    maximum->setValue(minimum->value());
                    start->click();
                    workflowCase("propeller-search-rejects-equal-limits",dialog->property("openfoam_case_path").toString().isEmpty() &&
                        widget<QLabel>(dialog,"OpenFoamStatus")->text()==uiText("最低试算转速必须小于最高试算转速。"));
                    maximum->setValue(rpmRange["maximum_rpm"].toDouble());
                }
                if (openWater.isEmpty()) {
                    widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerKt")->setValue(disk["kt"].toDouble());
                    widget<QDoubleSpinBox>(dialog,"OpenFoamPropellerKq")->setValue(disk["kq"].toDouble());
                } else {
                    auto* mode=widget<StudioOptionButtons>(dialog,"OpenFoamPropellerCoefficientMode");
                    auto* table=widget<QTableWidget>(dialog,"OpenFoamPropellerCurve");
                    const int curveRow=mode->findData(QStringLiteral("table"));
                    const int fixedRow=mode->findData(QStringLiteral("constant"));
                    mode->setCurrentIndex(curveRow);
                    start->click();
                    workflowCase("openwater-rejects-incomplete-row",dialog->property("openfoam_case_path").toString().isEmpty());
                    table->setRowCount(openWater.size());
                    for (int row=0; row<openWater.size(); ++row) {
                        const auto point=openWater[row].toArray();
                        for (int column=0; column<3; ++column)
                            table->setItem(row,column,new QTableWidgetItem(QString::number(point[column].toDouble(),'g',17)));
                    }
                    const auto second=table->item(1,0)->text();
                    table->item(1,0)->setText(table->item(0,0)->text());
                    start->click();
                    workflowCase("openwater-rejects-duplicate-advance",dialog->property("openfoam_case_path").toString().isEmpty() &&
                        widget<QLabel>(dialog,"OpenFoamStatus")->text()==uiText("进速比 J 必须严格递增，KT、KQ 不得为负，且至少一个 KT 大于零。"));
                    table->item(1,0)->setText(second);
                    mode->setCurrentIndex(fixedRow);
                    const bool hidden=!table->isVisibleTo(dialog);
                    mode->setCurrentIndex(curveRow);
                    workflowCase("openwater-mode-retains-input",hidden && table->isVisibleTo(dialog) &&
                        table->item(1,0)->text()==second);
                    table->scrollToTop();
                }
            }
            duration->setValue(end);
            widget<QDoubleSpinBox>(dialog,"OpenFoamStep")->setValue(step);
            const auto requestedModel=acceptance["flow_model"].toString(defaults.flowModel);
            const auto requestedMode=acceptance["time_step_mode"].toString("fixed");
            const int modelRow=flowModel->findData(requestedModel);
            const int interval=acceptance["field_interval_steps"].toInt(1);
            if (modelRow<0 || requestedMode!="fixed" || interval<1 || acceptance.contains("field_interval_s"))
                throw std::runtime_error("Use a supported flow model, fixed time step and a positive field_interval_steps.");
            flowModel->setCurrentIndex(modelRow);
            fieldInterval->setValue(interval);
            const double nu=acceptance["water_kinematic_viscosity_m2_s"].toDouble(defaults.waterKinematicViscosity);
            const double k=acceptance["turbulent_kinetic_energy_m2_s2"].toDouble(defaults.turbulentKineticEnergy);
            const double omega=acceptance["specific_dissipation_rate_per_s"].toDouble(defaults.specificDissipationRate);
            const double nut=acceptance["turbulent_kinematic_viscosity_m2_s"].toDouble(defaults.turbulentKinematicViscosity);
            const bool turbulent=requestedModel=="kOmegaSST";
            waterNu->setValue(nu*1e6);
            turbulentK->setValue(k);
            turbulentOmega->setValue(omega);
            turbulentNu->setValue(nut*1e6);
            workflowCase("benchmark-parameters-accepted",start->isEnabled() &&
                turbulentK->isEnabled()==turbulent && turbulentOmega->isEnabled()==turbulent &&
                turbulentNu->isEnabled()==turbulent && fieldInterval->value()==interval &&
                density->isEnabled()==single && incidence->isVisible()==single && widget<QDoubleSpinBox>(dialog,"OpenFoamDraft")->isEnabled()!=single &&
                captureMethods(solver,"benchmark-solver") &&
                captureOptionButtons(flowModel,"benchmark-input"));
            start->click();
            const auto casePath=dialog->property("openfoam_case_path").toString();
            workflowArtifacts_["case_path"]=casePath;
            if (casePath.isEmpty()) throw std::runtime_error("Benchmark case was not created.");
            if (!until([&] {
                const auto state=dialog->property("openfoam_state").toString();
                return state=="completed" || state=="failed";
            },limit*1000)) {
                stop->click();
                until([&]{return !dialog->running();},12000);
                throw std::runtime_error("OpenFOAM acceptance run exceeded its wall time.");
            }
            const auto result=jsonFile(casePath+"/run.json");
            workflowArtifacts_["openfoam_result"]=result;
            if (acceptance["reject_open"].toBool()) {
                workflowCase("openfoam-unrepaired-opening",result["state"]=="failed" && result["stage"]=="geometry_export" &&
                    result["geometry"].toObject()["checks"].toObject()["boundary_edges"].toInt()>0 &&
                    result["mesh_preview"].toObject()["preparation"].toObject()["blocked"].toString()==
                        (single ? "submerged" : "waterline") &&
                    snap("rejected-opening"));
                finishWorkflow();
                return;
            }
            workflowCase("benchmark-solve-completed",result["state"]=="completed",
                         widget<QLabel>(dialog,"OpenFoamStatus")->text());
            if (result["state"]!="completed") {
                finishWorkflow();
                return;
            }
            const auto conditions=result["conditions"].toObject();
            workflowCase("benchmark-request-matches-result",
                std::abs(conditions["speed_m_per_s"].toDouble()-velocity)<1e-6 &&
                std::abs(conditions["end_time_s"].toDouble()-end)<1e-6 &&
                std::abs(conditions["time_step_s"].toDouble()-step)<1e-6 &&
                result["mesh"].toObject()["standard_passed"].toBool() &&
                conditions["flow_model"].toString()==requestedModel && conditions["time_step_mode"].toString()==requestedMode &&
                conditions["solver"]==requestedSolver &&
                (single ? closeTo(conditions["incidence_deg"].toDouble(),angle) : !conditions.contains("incidence_deg")) &&
                closeTo(conditions[single ? "fluid_kinematic_viscosity_m2_s" : "water_kinematic_viscosity_m2_s"].toDouble(),nu) &&
                (!single || (closeTo(conditions["fluid_density_kg_m3"].toDouble(),rho) && !conditions.contains("draft_m"))) &&
                (!turbulent || (closeTo(conditions["turbulent_kinetic_energy_m2_s2"].toDouble(),k) &&
                    closeTo(conditions["specific_dissipation_rate_per_s"].toDouble(),omega) &&
                    closeTo(conditions["turbulent_kinematic_viscosity_m2_s"].toDouble(),nut))) &&
                conditions["field_interval_steps"].toInt()==interval &&
                closeTo(conditions["field_interval_s"].toDouble(),step*interval));
            const auto control=dictionaryText(casePath+"/system/controlDict");
            const auto transport=dictionaryText(casePath+"/constant/momentumTransport");
            const auto schemes=dictionaryText(casePath+"/system/fvSchemes");
            const auto solution=dictionaryText(casePath+"/system/fvSolution");
            workflowCase("benchmark-solver-dictionaries-match-request",
                dictionaryNumber(dictionaryText(casePath+(single ? "/constant/physicalProperties" : "/constant/physicalProperties.water")),"nu",nu) &&
                (!single || (control.contains("solver incompressibleFluid;") && dictionaryNumber(control,"rhoInf",rho) &&
                    QFileInfo::exists(casePath+"/0/p") && !QFileInfo::exists(casePath+"/0/alpha.water") &&
                    !QFileInfo::exists(casePath+"/logs/initial_fields.log"))) &&
                (turbulent ? transport.contains("simulationType RAS;") && transport.contains("model kOmegaSST;") &&
                    schemes.contains("div(phi,k)") && schemes.contains("div(phi,omega)") && schemes.contains("wallDist") &&
                    solution.contains("(U|k|omega).*") &&
                    dictionaryNumber(dictionaryText(casePath+"/0/k"),"internalField uniform",k) &&
                    dictionaryNumber(dictionaryText(casePath+"/0/omega"),"internalField uniform",omega) &&
                    dictionaryNumber(dictionaryText(casePath+"/0/nut"),"internalField uniform",nut)
                    : transport.contains("simulationType laminar;") && !QFileInfo::exists(casePath+"/0/k")) &&
                control.contains("adjustTimeStep no;") && control.section("functions",0,0).contains("writeControl timeStep;") &&
                dictionaryNumber(control,"writeInterval",interval));
            if (turbulent) {
                QFile solverLog(casePath+"/logs/solve.log");
                const auto log=solverLog.open(QIODevice::ReadOnly)
                    ? QString::fromLatin1(solverLog.read(256*1024)) : QString{};
                workflowCase("benchmark-sst-solved",log.contains("Selecting RAS turbulence model kOmegaSST") &&
                    log.contains("Solving for k,") && log.contains("Solving for omega,"));
            }
            auto* frame=widget<QComboBox>(dialog,"OpenFoamFrame");
            const auto fields=result["flow_fields"].toObject();
            const auto expectedCount=qRound64(end/step)/interval;
            workflowCase("benchmark-saved-flow",frame->count()==expectedCount && expectedCount>0 &&
                closeTo(fields["time_s"].toDouble(),expectedCount*interval*step) &&
                widget<QWidget>(dialog,"OpenFoamFieldCanvas")->property("openfoam_faces").toInt()>0 &&
                snap("benchmark-flow"));
            verifyStandaloneCase(casePath);
            auto* flow=widget<QWidget>(dialog,"OpenFoamFlow");
            if (single) {
                auto* fieldsTable=widget<OpenFoamChoiceTable>(flow,"OpenFoamField");
                auto* canvas=widget<QWidget>(flow,"OpenFoamFieldCanvas");
                const auto minPressure=canvas->property("openfoam_range_min").toDouble();
                const auto maxPressure=canvas->property("openfoam_range_max").toDouble();
                const auto rawVtk=dictionaryText(casePath+'/'+fields["surfaces"].toObject()["hull"].toString());
                const QRegularExpression pressureArray(R"((?:^|\n)p 1 (\d+) (?:float|double)\s+)");
                const auto pressureMatch=pressureArray.match(rawVtk);
                bool pressureMatches=false;
                if (pressureMatch.hasMatch()) {
                    double low=std::numeric_limits<double>::infinity(), high=-low;
                    const auto count=pressureMatch.captured(1).toInt();
                    auto values=QRegularExpression(R"(\S+)").globalMatch(rawVtk,pressureMatch.capturedEnd());
                    int consumed=0;
                    while (consumed<count && values.hasNext()) {
                        bool ok=false;
                        const auto value=values.next().captured().toDouble(&ok);
                        if (!ok || !std::isfinite(value)) break;
                        low=std::min(low,value);
                        high=std::max(high,value);
                        ++consumed;
                    }
                    pressureMatches=consumed==count && closeTo(low*rho,minPressure) && closeTo(high*rho,maxPressure);
                }
                workflowCase("single-phase-pressure-in-pa",closeTo(fields["pressure_scale_pa"].toDouble(),rho) &&
                    pressureMatches && maxPressure>minPressure);
                auto* surfaces=widget<OpenFoamChoiceTable>(flow,"OpenFoamSurface");
                surfaces->selectRow(surfaces->findData(QStringLiteral("longitudinal")));
                fieldsTable->selectRow(1);
                workflowCase("single-phase-speed-and-field-selection",fieldsTable->rowCount()==2 &&
                    canvas->property("openfoam_range_min").toDouble()>=0 &&
                    canvas->property("openfoam_range_max").toDouble()>canvas->property("openfoam_range_min").toDouble() &&
                    snap("single-phase-speed"));
                surfaces->selectRow(surfaces->findData(QStringLiteral("hull")));
                fieldsTable->selectRow(0);
            }
            if (waves) {
                auto* surfaces=widget<OpenFoamChoiceTable>(flow,"OpenFoamSurface");
                auto* fieldsTable=widget<OpenFoamChoiceTable>(flow,"OpenFoamField");
                const auto water=fieldsTable->findItems(uiText("水相体积分数"),Qt::MatchExactly);
                auto* canvas=widget<QWidget>(flow,"OpenFoamFieldCanvas");
                auto* freeSurface=surfaces->item(surfaces->findData(QStringLiteral("freeSurface")),0);
                if (freeSurface && water.size()==1) {
                    surfaces->selectRow(freeSurface->row());
                    fieldsTable->selectRow(water.front()->row());
                }
                workflowCase("wave-free-surface-view",freeSurface && water.size()==1 &&
                    canvas->property("openfoam_faces").toInt()>0 && snap("wave-free-surface"));
                surfaces->selectRow(surfaces->findData(QStringLiteral("hull")));
                fieldsTable->selectRow(0);
            }
            const auto surfaceExport=workflowOutput_+"/benchmark-hull.vtk";
            workflowCase("benchmark-vtk-export",pickPath(widget<QPushButton>(flow,"OpenFoamExportVtk"),surfaceExport) &&
                QFileInfo(surfaceExport).size()>0);
            pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamMesh"));
            if (acceptance["expect_deck"].toBool()) {
                auto* choices=widget<OpenFoamChoiceTable>(dialog,"OpenFoamMeshSurface");
                choices->selectRow(choices->findData("surface"));
                auto* legend=widget<QLabel>(dialog,"OpenFoamMeshLegend");
                const auto prep=result["mesh_preview"].toObject()["preparation"].toObject();
                workflowCase("openfoam-temporary-deck",prep["applied"].toBool() && prep["deck_faces"].toInt()>0 &&
                    prep["bottom_faces"].toInt()>0 && prep["removed_degenerate"].toInt()>0 &&
                    result["geometry"].toObject()["checks"].toObject()["passed"].toBool() &&
                    legend->isVisible() && legend->text().contains(QString::number(prep["removed_degenerate"].toInt())) &&
                    snap("deck-repair"));
            }
            workflowCase("benchmark-mesh-view",
                widget<QWidget>(dialog,"OpenFoamMeshCanvas")->property("openfoam_faces").toInt()>0 &&
                snap("benchmark-mesh"));
            pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamCurve"));
            widget<QDoubleSpinBox>(dialog,"OpenFoamWindowStart")->setValue(window);
            const auto* statistics=widget<QTableWidget>(dialog,"OpenFoamWindowStatistics");
            const auto* mean=statistics->item(0,2);
            workflowCase("benchmark-resistance-curve",mean && mean->text()!="—" && snap("benchmark-force"));
            const auto csvExport=workflowOutput_+"/benchmark-force.csv";
            workflowCase("benchmark-csv-export",pickPath(widget<QPushButton>(dialog,"OpenFoamExportCsv"),csvExport) &&
                QFileInfo(csvExport).size()>0);
            const auto exportModeCurves=[&](const QString& suffix) {
                auto* metric=widget<OpenFoamChoiceTable>(dialog,"OpenFoamMetric");
                auto* stats=widget<QTableWidget>(dialog,"OpenFoamWindowStatistics");
                const auto selectsAndExports=[&](const char* name,const QString& filename,bool load=true) {
                    const auto items=metric->findItems(uiText(name),Qt::MatchExactly);
                    if (items.size()!=1) return false;
                    metric->selectRow(items.front()->row());
                    const auto path=workflowOutput_+'/'+filename+suffix+".csv";
                    metric->scrollToItem(items.front());
                    const bool ready=load ? stats->rowCount()==1 && stats->item(0,2) && stats->item(0,2)->text()!="—" : !stats->isVisible();
                    auto* button=widget<QPushButton>(dialog,"OpenFoamExportCsv");
                    if (!load && suffix.isEmpty()) snap(filename);
                    return ready && button->isEnabled() && pickPath(button,path) && QFileInfo(path).size()>0;
                };
                bool propulsionExported=true;
                if (propulsion) {
                    const auto items=metric->findItems(uiText("推进载荷"),Qt::MatchExactly);
                    if (items.size()!=1) return false;
                    metric->selectRow(items.front()->row());
                    metric->scrollToItem(items.front());
                    QApplication::processEvents();
                    const auto option=metric->visualItemRect(items.front());
                    workflowCase("propeller-metric-row-visible"+suffix,
                        metric->viewport()->rect().contains(option) &&
                        metric->viewport()->visibleRegion().contains(option.center()));
                    const auto path=workflowOutput_+"/benchmark-propulsion"+suffix+".csv";
                    const auto* net=stats->item(2,2);
                    const auto rect=net ? stats->visualItemRect(net) : QRect{};
                    const auto viewport=stats->viewport()->rect();
                    workflowCase("propeller-statistics-visible"+suffix,net && net->text()!="—" &&
                        viewport.contains(rect), QString("Cell bottom %1, viewport bottom %2").arg(rect.bottom()).arg(viewport.bottom()));
                    if (suffix.isEmpty()) snap("benchmark-propulsion");
                    propulsionExported=pickPath(widget<QPushButton>(dialog,"OpenFoamExportCsv"),path) && QFileInfo(path).size()>0;
                    if (!openWater.isEmpty()) {
                        const bool coefficients=selectsAndExports("桨盘系数","benchmark-propeller-coefficients",false);
                        const bool advance=selectsAndExports("桨盘进速比","benchmark-propeller-advance",false);
                        propulsionExported=propulsionExported && coefficients && advance;
                    }
                }
                if (motion) {
                    const bool heave=selectsAndExports("升沉位移","benchmark-heave");
                    const bool pitch=selectsAndExports("纵倾角","benchmark-pitch");
                    return heave && pitch && propulsionExported;
                }
                if (propulsion) return propulsionExported;
                const bool lift=selectsAndExports("侧向升力","benchmark-lateral-lift");
                const bool yaw=selectsAndExports("偏航力矩","benchmark-yaw-moment");
                return lift && yaw;
            };
            if (single || motion || propulsion) workflowCase("benchmark-mode-curves-exported",exportModeCurves({}));
            dialog->close();
            dialog=openSavedCase(casePath);
            const bool reopened=dialog->property("openfoam_case_path").toString()==QFileInfo(casePath).canonicalFilePath();
            workflowCase("benchmark-reopen-case",reopened);
            if (waves && reopened) {
                const auto wave=acceptance["regular_wave"].toObject();
                auto* report=widget<QTableWidget>(dialog,"OpenFoamReport");
                const auto matchesParameter=[&](const char* title,const QString& expected,const char* unit) {
                    const auto labels=report->findItems(uiText(title),Qt::MatchExactly);
                    if (labels.size()!=1 || labels.front()->column()!=0) return false;
                    const auto row=labels.front()->row();
                    return report->item(row,1)->text()==expected && report->item(row,2)->text()==unit;
                };
                workflowCase("wave-report-parameters-reopened",
                    matchesParameter("求解方式",uiText("规则波自由升沉与纵倾"),"—") &&
                    matchesParameter("波高",tableNumber::display(wave["height_m"].toDouble()),"m") &&
                    matchesParameter("波长",tableNumber::display(wave["length_m"].toDouble()),"m") &&
                    matchesParameter("波向",tableNumber::display(wave["direction_deg"].toDouble()),"°"));
            }
            if (propulsion && reopened) {
                auto* report=widget<QTableWidget>(dialog,"OpenFoamReport");
                if (movingDisk) {
                    const auto mode=report->findItems(uiText("求解方式"),Qt::MatchExactly);
                    workflowCase("moving-propeller-report-reopened", mode.size()==1 &&
                        report->item(mode.front()->row(),1)->text()==uiText("桨盘推进（自由升沉与纵倾）"));
                }
                const auto rows=report->findItems(uiText("末段纵向力平衡"),Qt::MatchExactly);
                const auto balance=result["propulsion"].toObject()["balance"].toString();
                workflowCase("propeller-balance-reopened",rows.size()==1 &&
                    report->item(rows.front()->row(),1)->text()==uiText(balance=="balanced" ? "在容差内" :
                        balance=="unbalanced" ? "超出容差" :
                        balance=="curve_out_of_range" ? "末段进速比超出敞水表范围" : "采样不足"));
                if (!openWater.isEmpty()) {
                    const auto modes=report->findItems(uiText("桨盘系数设置"),Qt::MatchExactly);
                    const auto counts=report->findItems(uiText("敞水数据点数"),Qt::MatchExactly);
                    workflowCase("openwater-reopened-report",modes.size()==1 && counts.size()==1 &&
                        report->item(modes.front()->row(),1)->text()==uiText("敞水系数表") &&
                        report->item(counts.front()->row(),1)->text()==QString::number(openWater.size()));
                }
                if (!rpmRange.isEmpty()) {
                    const auto search=result["propeller_rpm_search"].toObject();
                    const auto outcome=search["outcome"].toString();
                    const auto outcomeRows=report->findItems(uiText("转速搜索结果"),Qt::MatchExactly);
                    const auto trialRows=report->findItems(uiText("试算转速与平均净力"),Qt::MatchExactly);
                    workflowCase("propeller-search-report-reopened",outcomeRows.size()==1 &&
                        report->item(outcomeRows.front()->row(),1)->text()==uiText(outcome=="balanced" ?
                            "已找到平衡转速" : outcome=="curve_out_of_range" ? "试算末段进速比超出敞水表范围" :
                            "区间两端的平均净力未异号") &&
                        trialRows.size()==search["trials"].toArray().size());
                }
            }
            if ((single || motion || propulsion) && reopened) {
                widget<QTabWidget>(dialog,"OpenFoamPages")->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamCurve"));
                workflowCase("benchmark-mode-curves-reopened",exportModeCurves("-reopened"));
            }
            if (motion && reopened) {
                widget<QTabWidget>(dialog,"OpenFoamPages")->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamSampling"));
                auto* times=widget<OpenFoamChoiceTable>(dialog,"OpenFoamSliceTime");
                if (times->rowCount()>0) {
                    times->selectRow(times->rowCount()-1);
                    const auto time=times->currentData().toString();
                    auto* sample=widget<QPushButton>(dialog,"OpenFoamSampleSlice");
                    sample->click();
                    const auto sampledPath=dialog->property("openfoam_sample_path").toString();
                    if (sampledPath!=casePath && until([&]{return !dialog->running();},60000)) {
                        const auto sampled=jsonFile(sampledPath+"/run.json");
                        workflowCase("motion-slice-uses-deformed-mesh",sampled["state"]=="completed" &&
                            sampled["mesh_points_source"].toString()==time+"/polyMesh/points" &&
                            QFileInfo(sampledPath+"/slice.vtk").size()>0,sampled["error"].toString());
                    } else {
                        workflowCase("motion-slice-uses-deformed-mesh",false);
                    }
                } else {
                    workflowCase("motion-slice-uses-deformed-mesh",false);
                }
            }
            if (dialog) dialog->close();
            finishWorkflow();
            return;
        }
        workflowCase("openfoam-default-layer",layers->count()>0&&layers->item(0)->checkState()==Qt::Checked);
        if(layers->count()==0)throw std::runtime_error("No hull layers appeared in the dialog.");
        layers->item(0)->setCheckState(Qt::Unchecked);
        workflowCase("openfoam-explicit-layer-selection", !start->isEnabled());
        layers->item(0)->setCheckState(Qt::Checked);

        runtime->setText(workflowOutput_+"/missing-runtime");
        start->click();
        workflowCase("openfoam-invalid-runtime-feedback",
            dialog->property("openfoam_case_path").toString().isEmpty()&&
            widget<QLabel>(dialog,"OpenFoamStatus")->text().contains("OpenFOAM 14") &&
            !runtime->isVisible() && widget<QWidget>(dialog,"OpenFoamComponent")->isVisible());
        runtime->setText(runtimePath);
        speed->setValue(5);
        flowModel->option(1)->click();
        turbulentK->setValue(0.00021);
        setUiLanguage("en");
        workflowCase("openfoam-mode-switch-and-language",flowModel->currentData().toString()=="kOmegaSST" &&
            turbulentK->isEnabled() && closeTo(turbulentK->value(),0.00021) &&
            captureOptionButtons(flowModel,"flow-model-en"));
        setUiLanguage("zh");
        flowModel->option(0)->click();
        workflowCase("openfoam-laminar-mode-restoration",!turbulentK->isEnabled());
        auto* timeStep=widget<QDoubleSpinBox>(dialog,"OpenFoamStep");
        const double originalDuration=duration->value(), originalStep=timeStep->value();
        duration->setValue(10);
        const bool staysOne=fieldInterval->value()==1 && fieldInterval->suffix()==" 步";
        fieldInterval->stepUp();
        timeStep->setValue(.0125);
        duration->setValue(originalDuration);
        setUiLanguage("en");
        settingsPage->ensureWidgetVisible(fieldInterval,0,12);
        workflowCase("openfoam-field-interval-in-steps",staysOne && fieldInterval->value()==2 &&
            fieldInterval->suffix()==" steps" && snap("field-interval-en"));
        setUiLanguage("zh");
        timeStep->setValue(originalStep);
        workflowCase("openfoam-field-interval-preserves-step-count",fieldInterval->value()==2 &&
            fieldInterval->suffix()==" 步" && snap("field-interval-zh"));
        fieldInterval->setValue(21);
        start->click();
        workflowCase("openfoam-field-interval-rejects-no-output",!dialog->running() &&
            dialog->property("openfoam_case_path").toString().isEmpty() &&
            widget<QLabel>(dialog,"OpenFoamStatus")->text().contains("流场取帧间隔"));
        const int requestedSteps=input["field_interval_steps"].toInt(1);
        if (requestedSteps<1) throw std::runtime_error("Invalid flow frame step count.");
        fieldInterval->setValue(requestedSteps);
        workflowCase("openfoam-valid-interval-clears-warning",widget<QLabel>(dialog,"OpenFoamStatus")->text().isEmpty());
        workflowCase("openfoam-parameters-rendered", snap("parameters-zh"));
        start->click();
        workflowCase("openfoam-start-and-stop-controls", !start->isEnabled()&&stop->isEnabled() &&
            !flowModel->option(0)->isEnabled() && !fieldInterval->isEnabled());
        auto* runningMeshCanvas=widget<QWidget>(dialog,"OpenFoamMeshCanvas");
        QString shownDuringStage;
        bool compactDuringRun=false;
        if (!until([&] {
            if (dialog->property("openfoam_state")=="completed") return true;
            if (shownDuringStage.isEmpty() && dialog->property("openfoam_state")=="running" &&
                pendingResults() && compactMesh(runningMeshCanvas) && showsBothConcavityLayers(runningMeshCanvas)) {
                shownDuringStage=dialog->property("openfoam_stage").toString();
                compactDuringRun=snap("mesh-concavities-during-run") && compactMesh(runningMeshCanvas);
            }
            return false;
        },120000))
            throw std::runtime_error(QString("OpenFOAM did not complete. %1")
                .arg(widget<QLabel>(dialog,"OpenFoamStatus")->text()).toStdString());
        workflowCase("openfoam-mesh-defects-visible-during-run",!shownDuringStage.isEmpty(),shownDuringStage);
        workflowCase("openfoam-compact-mesh-during-run",compactDuringRun);
        const auto casePath = dialog->property("openfoam_case_path").toString();
        const auto result = jsonFile(casePath+"/run.json");
        workflowArtifacts_["openfoam_result"] = result;
        workflowCase("openfoam-solved", result["results"].toObject()["samples"].toInt()==21 &&
            result["mesh"].toObject()["standard_passed"].toBool() &&
            QFileInfo::exists(casePath+"/results/forces.csv"));
        const auto conditions=result["conditions"].toObject();
        workflowCase("openfoam-laminar-default-dictionaries", conditions["flow_model"]=="laminar" &&
            conditions["time_step_mode"]=="fixed" &&
            closeTo(conditions["water_kinematic_viscosity_m2_s"].toDouble(),defaults.waterKinematicViscosity) &&
            dictionaryText(casePath+"/constant/momentumTransport").contains("simulationType laminar;") &&
            dictionaryText(casePath+"/system/controlDict").contains("adjustTimeStep no;") &&
            !QFileInfo::exists(casePath+"/0/k"));
        auto* flow=widget<QWidget>(dialog,"OpenFoamFlow");
        auto* canvas=widget<QWidget>(dialog,"OpenFoamFieldCanvas");
        const auto noCanvasToolTip=[](QWidget* target){
            const auto pos=target->rect().center();
            QHelpEvent hover(QEvent::ToolTip,pos,target->mapToGlobal(pos));
            QApplication::sendEvent(target,&hover);
            return target->isVisible()&&target->toolTip().isEmpty()&&!hover.isAccepted();
        };
        workflowCase("openfoam-flow-canvas-no-gesture-tooltip",noCanvasToolTip(canvas));
        auto* surface=widget<OpenFoamChoiceTable>(flow,"OpenFoamSurface");
        auto* field=widget<OpenFoamChoiceTable>(flow,"OpenFoamField");
        workflowCase("openfoam-colored-hull-pressure",pages->currentWidget()==flow && canvas->isVisible() &&
            canvas->property("openfoam_faces").toInt()>1000 && surface->rowCount()==5 &&
            canvas->property("openfoam_range_max").toDouble()>canvas->property("openfoam_range_min").toDouble() &&
            snap("hull-pressure-zh"));
        auto clickChoice=[](OpenFoamChoiceTable* table,int row){
            auto* viewport=table->viewport();
            const auto pos=table->visualItemRect(table->item(row,0)).center();
            table->setFocus(Qt::MouseFocusReason);
            QMouseEvent press(QEvent::MouseButtonPress,pos,viewport->mapToGlobal(pos),
                              Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(viewport,&press);
            QMouseEvent release(QEvent::MouseButtonRelease,pos,viewport->mapToGlobal(pos),
                                Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(viewport,&release);
        };
        auto choicesSelected=[&](const QString& region,int variable){
            return surface->currentData().toString()==region && field->currentData().toInt()==variable &&
                surface->currentItem()->isSelected() && field->currentItem()->isSelected();
        };
        clickChoice(surface,surface->findData("longitudinal"));
        clickChoice(field,1);
        workflowCase("openfoam-field-keeps-region",choicesSelected("longitudinal",1));
        workflowCase("openfoam-velocity-slice",canvas->property("openfoam_faces").toInt()>100 &&
            canvas->property("openfoam_range_max").toDouble()>canvas->property("openfoam_range_min").toDouble() &&
            snap("flow-velocity-zh"));
        field->selectRow(2);
        widget<QCheckBox>(flow,"OpenFoamMeshLines")->setChecked(true);
        workflowCase("openfoam-phase-and-mesh",canvas->property("openfoam_range_min").toDouble()==0 &&
            canvas->property("openfoam_range_max").toDouble()==1 && snap("water-phase-mesh-zh"));
        clickChoice(field,1);
        clickChoice(surface,surface->findData("freeSurface"));
        workflowCase("openfoam-region-keeps-field",choicesSelected("freeSurface",1));
        widget<QCheckBox>(flow,"OpenFoamMeshLines")->setChecked(false);
        workflowCase("openfoam-free-surface",canvas->property("openfoam_faces").toInt()>100 &&
            snap("free-surface-zh"));
        auto* frame=widget<QComboBox>(dialog,"OpenFoamFrame");
        const auto frames=result["flow_fields"].toObject()["frames"].toArray();
        const auto expectedInterval=requestedSteps*originalStep;
        const auto control=dictionaryText(casePath+"/system/controlDict");
        bool evenlySaved=frames.size()==qRound(originalDuration/originalStep)/requestedSteps;
        for (qsizetype index=0;index<frames.size();++index)
            evenlySaved&=closeTo(frames.at(index).toObject()["time_s"].toDouble(),(index+1)*expectedInterval);
        workflowCase("openfoam-field-save-interval-reaches-native-results",evenlySaved &&
            closeTo(conditions["field_interval_s"].toDouble(),expectedInterval) &&
            conditions["field_interval_steps"].toInt()==requestedSteps &&
            control.section("functions",0,0).contains("writeControl timeStep;") &&
            dictionaryNumber(control,"writeInterval",requestedSteps) &&
            dictionaryNumber(control.section("pressureProbes",1),"writeInterval",.05) &&
            dictionaryNumber(control.section("waterProbes",1),"writeInterval",.05));
        frame->setCurrentIndex(0);
        workflowCase("openfoam-saved-time-selection",frames.size()>1 && frame->count()==frames.size() &&
            frame->currentText()!="0.5 s" && canvas->property("openfoam_faces").toInt()>100 &&
            snap("saved-time-zh"));
        verifyStandaloneCase(casePath);
        const auto vtkExport=workflowOutput_+"/free-surface.vtk";
        const auto vtkSource=frames.at(0).toObject()["surfaces"].toObject()["freeSurface"].toString();
        QFile exported(vtkExport), original(QDir(casePath).filePath(vtkSource));
        workflowCase("openfoam-export-selected-vtk",pickPath(widget<QPushButton>(flow,"OpenFoamExportVtk"),vtkExport) &&
            exported.open(QIODevice::ReadOnly) && original.open(QIODevice::ReadOnly) && exported.readAll()==original.readAll());
        auto* play=widget<QPushButton>(dialog,"OpenFoamPlayback");
        QElapsedTimer wall;
        QJsonArray displayedAt, paintTimes;
        const auto timing=connect(frame,&QComboBox::currentIndexChanged,dialog,[&] {
            displayedAt.append(wall.elapsed());
            paintTimes.append(canvas->property("openfoam_paint_ms").toLongLong());
        });
        wall.start();
        play->click();
        const auto simulationDurationMs=qRound((frames.size()-1)*expectedInterval*1000);
        const bool reachedEnd=until([&]{return frame->currentIndex()==frame->count()-1 && play->text()==uiText("播放");},1200);
        disconnect(timing);
        workflowArtifacts_["openfoam_playback_frame_wall_times_ms"]=displayedAt;
        workflowArtifacts_["openfoam_playback_canvas_paint_ms"]=paintTimes;
        const auto elapsed=displayedAt.isEmpty() ? 0 : displayedAt.last().toInteger();
        workflowCase("openfoam-saved-time-playback",reachedEnd && displayedAt.size()==frames.size()-1 &&
            elapsed>=simulationDurationMs-10 && elapsed<simulationDurationMs+250 && canvas->isVisible() &&
            surface->currentData()=="freeSurface" && field->currentData()==1,
            QString("%1 ms elapsed, %2 ms simulated, %3 presented frame changes")
                .arg(elapsed).arg(simulationDurationMs).arg(displayedAt.size()));
        frame->setCurrentIndex(0);
        play->click();
        play->click();
        const bool pauseHeld=!until([&]{return frame->currentIndex()!=0;},180);
        play->click();
        frame->setCurrentIndex(2);
        const bool seekHeld=!until([&]{return frame->currentIndex()!=2;},180);
        workflowCase("openfoam-playback-pause-and-manual-seek",pauseHeld && seekHeld && play->text()==uiText("播放"));
        field->selectRow(0);
        frame->setCurrentIndex(0);
        auto* meshLines=widget<QCheckBox>(flow,"OpenFoamMeshLines");
        QLabel* timeLabel=nullptr;
        for (auto* label:flow->findChildren<QLabel*>())
            if (label->text().startsWith("t = ")) timeLabel=label;
        if (!timeLabel) throw std::runtime_error("Flow playback time is unavailable.");
        const QRect timeRect=timeLabel->geometry(), meshLinesRect=meshLines->geometry();
        const auto recordings=workflowOutput_+"/views/pressure-playback";
        QDir().mkpath(recordings);
        QJsonArray pressureFrames;
        QImage firstPressureFrame;
        int changedPressureFrames=0;
        bool stableHeader=true, completePressureFrames=true;
        const auto capturePressure=[&] {
            stableHeader&=timeLabel->geometry()==timeRect && meshLines->geometry()==meshLinesRect;
            completePressureFrames&=canvas->isVisible() && canvas->property("openfoam_faces").toInt()>100 &&
                surface->currentData()=="freeSurface" && field->currentData()==0 &&
                timeLabel->text().startsWith("t = ") && timeLabel->text().endsWith(" s") &&
                closeTo(timeLabel->text().sliced(4).chopped(2).toDouble(),
                        frames.at(frame->currentIndex()).toObject()["time_s"].toDouble());
            const QRect area=QRect(canvas->mapTo(flow,QPoint()),canvas->size()).united(
                QRect(timeLabel->mapTo(flow,QPoint()),timeLabel->size())).united(
                QRect(meshLines->mapTo(flow,QPoint()),meshLines->size()));
            const auto image=flow->grab(area).toImage();
            if (firstPressureFrame.isNull()) firstPressureFrame=image;
            else if (image.copy(0,60,image.width(),image.height()-60)!=
                     firstPressureFrame.copy(0,60,image.width(),image.height()-60)) ++changedPressureFrames;
            completePressureFrames&=image.save(recordings+QString("/%1.png").arg(pressureFrames.size(),4,10,QChar('0')));
            pressureFrames.append(QJsonObject{{"time_s",frames.at(frame->currentIndex()).toObject()["time_s"]},
                {"range_min",canvas->property("openfoam_range_min").toDouble()},
                {"range_max",canvas->property("openfoam_range_max").toDouble()},
                {"time_width",timeLabel->width()},{"mesh_lines_x",meshLines->x()}});
        };
        const auto pressureCapture=connect(frame,&QComboBox::currentIndexChanged,dialog,capturePressure);
        play->click();
        const bool pressureEnded=until([&]{return frame->currentIndex()==frame->count()-1 && play->text()==uiText("播放");},6000);
        disconnect(pressureCapture);
        const auto firstPressure=pressureFrames.isEmpty()?QJsonObject{}:pressureFrames.first().toObject();
        const bool stableRange=std::all_of(pressureFrames.begin(),pressureFrames.end(),[&](const auto& item){
            const auto range=item.toObject();
            return range["range_min"]==firstPressure["range_min"] && range["range_max"]==firstPressure["range_max"];
        });
        workflowArtifacts_["free_surface_pressure_playback"]=pressureFrames;
        workflowCase("openfoam-pressure-playback-stable-header-and-range",pressureEnded && stableHeader && stableRange &&
            completePressureFrames && pressureFrames.size()==frames.size()-1 && changedPressureFrames>=2);
        pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamMesh"));
        auto* meshSurface=widget<OpenFoamChoiceTable>(dialog,"OpenFoamMeshSurface");
        auto* meshCanvas=widget<QWidget>(dialog,"OpenFoamMeshCanvas");
        const bool meshVisible=until([&]{return meshCanvas->isVisible();},800);
        workflowCase("openfoam-mesh-canvas-no-gesture-tooltip",meshVisible&&noCanvasToolTip(meshCanvas),
            QString("canvas visible=%1 tooltip=%2").arg(meshVisible).arg(meshCanvas->toolTip()));
        meshSurface->selectRow(meshSurface->findData("hull"));
        workflowCase("openfoam-real-mesh-preview",meshSurface->findData("hull")>=0 &&
            meshCanvas->property("openfoam_faces").toInt()>1000 && snap("mesh-hull-zh"));
        meshSurface->selectRow(meshSurface->findData("concaveCells"));
        workflowCase("openfoam-mesh-defect-location",meshSurface->currentData()=="concaveCells" &&
            meshCanvas->property("openfoam_faces").toInt()>0 && snap("mesh-concavities-zh"));
        auto* meshDisplay=widget<QToolButton>(meshCanvas->parentWidget(),"OpenFoamMeshDisplay");
        auto* bounds=meshDisplay->menu()->findChild<QAction*>("OpenFoamMeshBounds");
        auto* meshExport=widget<QPushButton>(meshCanvas->parentWidget(),"OpenFoamExportVtk");
        const auto exportedMesh=workflowOutput_+"/mesh-concave-cells.vtk";
        const auto sourceMesh=QDir(casePath).filePath(result["mesh_preview"].toObject()["surfaces"].toObject()["concaveCells"].toString());
        QFile originalMesh(sourceMesh), exportedFile(exportedMesh);
        workflowCase("openfoam-mesh-vtk-icon-and-export",meshExport->text().isEmpty() && meshExport->icon().name()=="studio-format:VTK" &&
            pickPath(meshExport,exportedMesh) && originalMesh.open(QIODevice::ReadOnly) &&
            exportedFile.open(QIODevice::ReadOnly) && originalMesh.size()>0 && originalMesh.readAll()==exportedFile.readAll());
        meshSurface->selectRow(meshSurface->findData("concavity"));
        const auto originalSize=workspace_->size();
        resizeWorkspace({1430,850});
        workflowCase("openfoam-compact-mesh-results",snap("mesh-compact-layout-zh") && compactMesh(meshCanvas) &&
            !meshExport->isEnabled());
        resizeWorkspace({760,620});
        workflowCase("openfoam-compact-mesh-narrow",snap("mesh-compact-narrow-zh") && compactMesh(meshCanvas));
        resizeWorkspace(originalSize);
        const auto menuSnapshot=[&](const QString& name) {
            auto* menu=meshDisplay->menu();
            menu->popup(meshDisplay->mapToGlobal(QPoint(0,meshDisplay->height())));
            const bool shown=until([&] {
                const auto progress=menu->property("studio_motion_progress");
                return menu->isVisible() && (!progress.isValid() || progress.toDouble()>=.99);
            },800);
            const bool captured=shown && menu->grab().save(workflowOutput_+"/views/"+name+".png");
            menu->hide();
            return captured;
        };
        const auto withoutBounds=meshCanvas->grab().toImage();
        const bool unchecked=bounds && bounds->isCheckable() && !bounds->isChecked() &&
            bounds->text()==uiText("计算域与水线加密区") && menuSnapshot("mesh-display-unchecked-zh");
        if (bounds) bounds->trigger();
        const bool checked=bounds && bounds->isChecked() && menuSnapshot("mesh-display-checked-zh") &&
            meshCanvas->grab().toImage()!=withoutBounds && snap("mesh-domain-zh");
        if (bounds) bounds->trigger();
        workflowCase("openfoam-mesh-display-menu-and-domain",unchecked && checked && !bounds->isChecked() &&
            meshCanvas->grab().toImage()==withoutBounds);
        pages->setCurrentWidget(widget<CalculationPlot>(dialog,"OpenFoamPlot")->parentWidget());
        workflowCase("openfoam-curve-rendered",
                     widget<CalculationPlot>(dialog,"OpenFoamPlot")->isVisible() && snap("curve-zh"));
        auto* metric=widget<OpenFoamChoiceTable>(dialog,"OpenFoamMetric");
        auto* statistics=widget<QTableWidget>(dialog,"OpenFoamWindowStatistics");
        const auto comparison=workflowOutput_+"/对照 工况";
        if (!QDir().mkpath(comparison+"/results") ||
            !QFile::copy(casePath+"/run.json",comparison+"/run.json") ||
            !QFile::copy(casePath+"/results/forces.csv",comparison+"/results/forces.csv"))
            throw std::runtime_error("Cannot stage the saved case comparison.");
        pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamCurve"));
        workflowCase("openfoam-load-comparison-from-picker",
            pickPath(widget<QPushButton>(dialog,"OpenFoamCompareCase"),comparison));
        widget<QDoubleSpinBox>(dialog,"OpenFoamWindowStart")->setValue(.25);
        workflowCase("openfoam-two-case-statistics",statistics->rowCount()==2 &&
            statistics->item(0,2)->text()!="—" && statistics->item(0,2)->text()==statistics->item(1,2)->text() &&
            snap("comparison-zh"));
        const auto csvExport=workflowOutput_+"/forces-comparison.csv";
        QFile csv(csvExport);
        workflowCase("openfoam-export-full-comparison-csv",
            pickPath(widget<QPushButton>(dialog,"OpenFoamExportCsv"),csvExport) && csv.open(QIODevice::ReadOnly) &&
            csv.readLine()=="case,series,time_s,value,unit\n" && csv.readAll().count('\n')==42);
        metric->selectRow(metric->findData(4));
        workflowCase("openfoam-water-probe-curves",metric->currentData()==4 &&
            QFileInfo(casePath+"/postProcessing/waterProbes/0/height.dat").size()>150 && snap("probes-zh"));
        workflowCase("openfoam-solver-and-line-diagnostics",metric->findData(5)>=0 && metric->findData(6)>=0 &&
            metric->findData(7)>=0 && metric->findData(8)>=0 && QFileInfo(QDir(casePath).filePath(result["line_profile"].toString())).isFile());
        auto* report = widget<QTableWidget>(dialog,"OpenFoamReport");
        pages->setCurrentWidget(report);
        const auto intervalLabels=report->findItems(uiText("流场取帧间隔"),Qt::MatchExactly);
        workflowCase("openfoam-report-visible",report->rowCount()>0 && snap("report-zh"));
        workflowCase("openfoam-report-frame-steps",intervalLabels.size()==1 &&
            report->item(intervalLabels.first()->row(),1)->text()==QString::number(requestedSteps) &&
            report->item(intervalLabels.first()->row(),2)->text()=="步");
        pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamLogPage"));
        auto* logs = widget<OpenFoamChoiceTable>(dialog,"OpenFoamLogSelector");
        logs->selectRow(logs->findData(QStringLiteral("logs/solve.log")));
        workflowCase("openfoam-solver-log-visible",widget<QPlainTextEdit>(dialog,"OpenFoamLog")->toPlainText().contains("Selecting solver incompressibleVoF"));

        const auto savedCase=input["playback_case"].toString();
        if (!savedCase.isEmpty()) {
            const QFileInfo record(savedCase+"/run.json");
            const auto published=jsonFile(record.filePath())["flow_fields"].toObject()["frames"].toArray();
            auto* existing=openSavedCase(savedCase);
            auto* frame=widget<QComboBox>(existing,"OpenFoamFrame");
            auto* canvas=widget<QWidget>(existing,"OpenFoamFieldCanvas");
            auto* play=widget<QPushButton>(existing,"OpenFoamPlayback");
            auto* pages=widget<QTabWidget>(existing,"OpenFoamPages");
            const bool reopened=existing->property("openfoam_case_path").toString()==QFileInfo(savedCase).canonicalFilePath();
            bool preserved=reopened && frame->count()==published.size() && frame->count()>1;
            for (int i=0;i<frame->count() && preserved;++i)
                preserved=frame->itemText(i).chopped(2).toDouble()==published.at(i).toObject()["time_s"].toDouble();
            bool timed=false;
            if (preserved) {
                frame->setCurrentIndex(0);
                const auto secondsAt=[&](int i){return published.at(i).toObject()["time_s"].toDouble();};
                const int firstGap=qRound((secondsAt(1)-secondsAt(0))*1000);
                wall.start();
                play->click();
                timed=until([&]{return frame->currentIndex()>0;},firstGap+500) &&
                    wall.elapsed()>=firstGap-10 && canvas->isVisible();
                const int stoppedAt=frame->currentIndex();
                pages->setCurrentWidget(widget<QTableWidget>(existing,"OpenFoamReport"));
                timed=timed && play->text()==uiText("播放") && frame->currentIndex()==stoppedAt;
            }
            workflowCase("openfoam-existing-case-original-timestamps-and-playback",preserved && timed);
            existing->close();
            openFoamAction_->trigger();
        }

        const auto diagnostic=input["analysis_samples"].toString();
        if (!diagnostic.isEmpty()) {
            const bool loaded=dialog->openCase(diagnostic+"/5415-baseline-60s") &&
                              dialog->compareCase(diagnostic+"/5415-fine-60s");
            workflowCase("openfoam-load-60-second-cases",loaded && frame->count()==4 && frame->currentText()=="60 s");
            if (loaded) {
                pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamCurve"));
                metric->selectRow(metric->findData(0));
                widget<QDoubleSpinBox>(dialog,"OpenFoamWindowStart")->setValue(30.);
                const auto read=[&](int row) {
                    const auto* item=statistics->item(row,2);
                    if (!item) return 0.;
                    auto text=item->text();
                    text.remove(QChar(',')).remove(QChar(0x202f)).remove(QChar(0x00a0)).remove(' ');
                    return text.toDouble();
                };
                workflowCase("openfoam-30-to-60-second-window",statistics->rowCount()==2 &&
                    qAbs(read(0)-463506.6432)<.1 && qAbs(read(1)-375006.0564)<.1 &&
                    snap("comparison-60s-zh"));
                const auto chart=widget<CalculationPlot>(dialog,"OpenFoamPlot")->evidence();
                const auto axis=chart["panels"].toArray().at(0).toObject();
                workflowCase("openfoam-comparison-plot-matches-time-window",
                    chart["curves"].toArray().size()==2 && axis["x_minimum"].toDouble()==30 &&
                    axis["x_maximum"].toDouble()==60);
            }
        }
        setUiLanguage("en");
        pages->setCurrentIndex(0);
        resizeWorkspace({760,620});
        settingsPage->ensureWidgetVisible(runActions,0,4);
        QApplication::processEvents();
        workflowCase("openfoam-english-and-compact-layout",
            dialog->windowTitle()=="OpenFOAM" && speed->value()==5 &&
            dialog->findChild<QLabel*>("OpenFoamSectionHeading")->text()=="Case directories" &&
            settingsPage->horizontalScrollBar()->maximum()==0 &&
            flowModel->mapTo(dialog,QPoint()).y()>stageControl->mapTo(dialog,QPoint()).y() &&
            actionsBelowHull() &&
            snap("parameters-en-compact") && captureOptionButtons(flowModel,"flow-model-en-compact"));
        pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamCurve"));
        workflowCase("openfoam-analysis-english-compact-layout",metric->currentRow()>=0 &&
            statistics->horizontalHeaderItem(2)->text().contains("Mean") &&
            dialog->rect().contains(QRect(metric->mapTo(dialog,QPoint(0,0)),metric->size())) &&
            snap("comparison-en-compact"));
        metric->selectRow(metric->findData(4));
        const bool waterPlotRendered=snap("water-level-en-compact");
        const auto panels=widget<CalculationPlot>(dialog,"OpenFoamPlot")->evidence()["panels"].toArray();
        const auto axes=panels.at(0).toObject()["axes"].toArray();
        workflowCase("openfoam-compact-water-level-axis",waterPlotRendered &&
            axes.at(0).toObject()["title"]=="Water level (m)");

        fieldInterval->setValue(1);
        duration->setValue(200);
        start->click();
        const auto cancelPath=dialog->property("openfoam_case_path").toString();
        const bool solverStarted=until([&]{
            return dialog->property("openfoam_stage").toString()=="solve" &&
                   dialog->property("openfoam_worker_pid").toLongLong()>0;
        },120000);
        if(solverStarted){
            workspace_->activate(this);
            const bool hiddenRun=dialog->running()&&!dialog->isVisible()&&isVisible();
            openFoamAction_->trigger();
            workflowCase("openfoam-running-tab-switch",hiddenRun&&dialog->isVisible()&&
                dialog->running()&&openFoamDialog_==dialog&&dialog->property("openfoam_case_path")==cancelPath);
        }
        workflowCase("openfoam-stop-visible-in-run-preview",solverStarted && stop->isVisible() &&
            dialog->rect().contains(QRect(stop->mapTo(dialog,QPoint()),stop->size())) &&
            !settingsPage->isVisible() && !start->isEnabled() && !generate->isEnabled());
        if(solverStarted) stop->click();
        workflowCase("openfoam-stop-running-solver",solverStarted && until([&]{
            return dialog->property("openfoam_state").toString()=="cancelled" && !stop->isEnabled()
                && jsonFile(cancelPath+"/run.json")["state"]=="cancelled";
        },12000));
        auto* closeButton=closeAt(workspaceTabs->currentIndex());
        if(closeButton)closeButton->click();
        workflowCase("openfoam-tab-close",closeButton && until([this]{return !openFoamDialog_;},3000) &&
            isVisible() && workspaceTabs->count()==1);
        if (!session_.load(input["open_box"].toString()) ||
            !until([this] {return !session_.busy();}, 60000) || !session_.ready())
            throw std::runtime_error("Cannot load the open hull fixture.");
        openFoamAction_->trigger();
        dialog = openFoamDialog_.data();
        if (!dialog) throw std::runtime_error("OpenFOAM did not reopen for the open hull fixture.");
        widget<QLineEdit>(dialog,"OpenFoamRuntime")->setText(runtimePath);
        widget<QLineEdit>(dialog,"OpenFoamOutput")->setText(outputPath);
        auto* strictMethod=widget<StudioOptionButtons>(dialog,"OpenFoamSolver");
        strictMethod->setCurrentIndex(strictMethod->findData("incompressibleFluid"));
        widget<QPushButton>(dialog,"OpenFoamStart")->click();
        workflowCase("openfoam-open-hull-stops-at-preflight",until([&] {
            return dialog->property("openfoam_state").toString()=="failed";
        },20000) && jsonFile(dialog->property("openfoam_case_path").toString()+"/run.json")["stage"]=="geometry_export");
        const auto failedRun=jsonFile(dialog->property("openfoam_case_path").toString()+"/run.json");
        const int openEdges=failedRun["geometry"].toObject()["checks"].toObject()["boundary_edges"].toInt();
        auto* feedback=widget<StudioMessage>(dialog,"OpenFoamStatus");
        workflowCase("openfoam-open-hull-feedback-en",openEdges>0 && feedback->text().contains(
            QStringLiteral("Full immersion requires a closed surface. Check the %1 open edges marked in red in Mesh.").arg(openEdges)));
        setUiLanguage("zh");
        workflowCase("openfoam-open-hull-feedback-zh",openEdges>0 && feedback->text().contains(
            QStringLiteral("完全浸没需要封闭表面。请检查网格中标红的 %1 条开边。").arg(openEdges)));
        pages = widget<QTabWidget>(dialog,"OpenFoamPages");
        pages->setCurrentWidget(widget<QWidget>(dialog,"OpenFoamLogPage"));
        logs = widget<OpenFoamChoiceTable>(dialog,"OpenFoamLogSelector");
        logs->selectRow(logs->findData(QStringLiteral("error")));
        workflowCase("openfoam-preflight-error-in-log",
            widget<QPlainTextEdit>(dialog,"OpenFoamLog")->toPlainText().contains("surface preflight failed"));
        dialog->close();
        finishWorkflow();
    } catch (const std::exception& error) {
        finishWorkflow(QString::fromUtf8(error.what()));
    }
}
