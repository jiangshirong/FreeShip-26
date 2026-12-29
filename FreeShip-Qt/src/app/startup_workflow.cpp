// Retained hidden-process observation of the production startup/open/save paths.
#include "studio_question.h"
#include "main_window.h"
#include "document_workspace.h"
#include <QAbstractButton>
#include "ui_language.h"
#include "project_dialog.h"
#include "exchange_dialog.h"
#include "section_dialog.h"
#include "station_template_workflow.h"
#include "pdf_preview_probe.h"
#include "shortcuts_dialog.h"
#include "preferences_dialog.h"
#include "layer_panel.h"
#include "laminate_dialog.h"
#include "laminate_region_view.h"
#include "mold_tooling_dialog.h"
#include "calculation_layers.h"
#include "light_dialog.h"
#include <QGroupBox>
#include "plates_dialog.h"
#include "studio_caption.h"
#include "studio_ui.h"
#include <QAction>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QLayout>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMenu>
#include <QDialog>
#include <QListWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QMessageBox>
#include <QStatusBar>
#include <QSplitter>
#include <QTimer>
#include <QTableWidget>
#include <QHeaderView>
#include <QFontInfo>
#include <QFontMetrics>
#include <QLayout>
#include <QScrollBar>
#include <QScrollArea>
#include <QLabel>
#include <QShortcut>
#include <QStyleOptionMenuItem>
#include <QStyleOptionSpinBox>
#include <QStyleOptionButton>
#include <QPainter>
#include <QScopeGuard>
#include <QToolBar>
#include <QToolButton>
#include <QTextEdit>
#include "studio_motion.h"
#include "studio_sliding_choice.h"
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QTabWidget>
#include <QTabBar>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QToolTip>
#include <QWheelEvent>
#include <cmath>
#include <QFileDialog>
#include <QScreen>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QProcess>

namespace {
void answerFbmEncodingDialog(QDialog& dialog,const QString& encoding={}){
    auto* choices=dialog.findChild<QListWidget*>("FbmEncodingChoices");
    auto* open=dialog.findChild<QPushButton*>("FbmEncodingOpen");
    if(!choices||!open)return;
    for(int i=0;i<choices->count();++i){
        if(!choices->item(i)->flags().testFlag(Qt::ItemIsEnabled))continue;
        if(encoding.isEmpty()?choices->currentRow()<0:choices->item(i)->data(Qt::UserRole)==encoding){
            choices->setCurrentRow(i);break;
        }
    }
    if(open->isEnabled())open->click();
}

// Installed only by the queued-edit close probe, immediately before its decision.
class CloseDialogObserver final : public QObject {
public:
    explicit CloseDialogObserver(QObject* owner):QObject(owner){
        owner->setProperty("probe_exit_dialogs",0);
        qApp->installEventFilter(this);
    }
protected:
    bool eventFilter(QObject* object,QEvent* event) override {
        if(event->type()==QEvent::Show){
            const auto* dialog=qobject_cast<QDialog*>(object);
            if(dialog&&dialog->isWindow())parent()->setProperty("probe_exit_dialogs",++shown_);
        }
        return false;
    }
private:
    int shown_=0;
};
}
#include <QPointer>
#include <QDropEvent>
#include <QMimeData>
#include <QThread>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
// Only the explicitly requested hidden startup probe can kill its own service.
// This is an actual QProcess exit, not a simulated successful recovery reply.
struct BackendExitProbe {
    static void terminate(ModelSession& s){s.process_.kill();}
    static bool blockQueuedUndo(ModelSession& s){
        // Give the future undo transaction a directory where it must write a
        // file. This is the test session's private workspace, never a model path.
        return QDir().mkpath(s.workspace_->filePath("request-"+QString::number(s.nextId_+2)+"/model.json"));
    }
};
void MainWindow::verifyDocumentWindows(const QString& request,const QString& output){
    workflowOutput_=output;workflowTimer_.start();QFile input(request);
    if(!input.open(QIODevice::ReadOnly)){finishWorkflow("Missing request");return;}
    const auto p=QJsonDocument::fromJson(input.readAll()).object();const auto a=p["a"].toString(),b=p["b"].toString();
    if(!workspace_){finishWorkflow("Missing tab workspace");return;}
    setAttribute(Qt::WA_DeleteOnClose,false); // Keep the observer until its final report is written.
    auto* host=workspace_;auto* tabs=host->tabBar();host->resize(1000,720);host->show();
#ifdef Q_OS_WIN
    const auto cancelNativePicker=[&](auto openPicker){
        const bool wereDisabled=QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs,false);
        const auto restore=qScopeGuard([wereDisabled]{QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs,wereDisabled);});
        struct Search {HWND owner;HWND picker=nullptr;};
        Search search{reinterpret_cast<HWND>(host->winId())};
        QElapsedTimer elapsed;elapsed.start();
        QTimer poll;poll.setInterval(30);
        bool blocked=false;
        connect(&poll,&QTimer::timeout,this,[&]{
            EnumWindows([](HWND window,LPARAM data)->BOOL{
                auto& s=*reinterpret_cast<Search*>(data);
                DWORD process=0;
                GetWindowThreadProcessId(window,&process);
                if(process!=GetCurrentProcessId()||GetWindow(window,GW_OWNER)!=s.owner||!IsWindowVisible(window))
                    return TRUE;
                wchar_t name[32]={};
                GetClassNameW(window,name,32);
                if(QString::fromWCharArray(name)!="#32770")return TRUE;
                s.picker=window;
                return FALSE;
            },reinterpret_cast<LPARAM>(&search));
            if(search.picker){
                blocked=!IsWindowEnabled(search.owner);
                PostMessageW(search.picker,WM_CLOSE,0,0);
                poll.stop();
            }else if(elapsed.elapsed()>4500){
                if(auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog()))picker->reject();
                poll.stop();
            }
        });
        poll.start();
        openPicker();
        return search.picker&&blocked&&IsWindowEnabled(search.owner);
    };
    if(qEnvironmentVariableIsSet("FREESHIP_QA_DESKTOP")){
        workflowCase("native-open-picker",cancelNativePicker([&]{open_->trigger();}));
        QString directory;
        const bool native=cancelNativePicker([&]{directory=studioChooseDirectory(this,uiText("选择目录"),QFileInfo(a).absolutePath());});
        workflowCase("native-folder-picker-cancels",native&&directory.isEmpty());
    }
#endif
    auto drop=[&](const QList<QUrl>& urls){QMimeData mime;mime.setUrls(urls);
        QDragEnterEvent enter({1,1},Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(host,&enter);
        if(!enter.isAccepted())return false;
        QDropEvent drop(QPointF(1,1),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(host,&drop);return drop.isAccepted();};
    auto wait=[](auto predicate){QElapsedTimer timer;timer.start();while(!predicate()&&timer.elapsed()<20000){QCoreApplication::processEvents(QEventLoop::AllEvents,30);QThread::msleep(5);}return predicate();};
    bool testingEncoding=false;
    QTimer confirmEncoding;confirmEncoding.setInterval(30);
    connect(&confirmEncoding,&QTimer::timeout,this,[&]{
        auto* dialog=frontStudioDialog();
        if(!testingEncoding&&dialog&&dialog->objectName()=="FbmEncodingDialog")answerFbmEncodingDialog(*dialog);
    });
    confirmEncoding.start();
    for(const auto& value:p["encoding_samples"].toArray()){
        const auto sample=value.toObject();
        const auto path=sample["file"].toString(),name=sample["case"].toString();
        const auto expected=sample["expected"].toString(),expectedPreview=sample["preview"].toString();
        const auto recommended=sample["recommended"].toString();
        DocumentWorkspace sampleHost(false);
        auto* doc=sampleHost.addDocument();sampleHost.resize(920,650);sampleHost.show();
        if(const auto group=sample["history"].toString();!group.isEmpty())
            doc->fileHistory_=std::make_unique<FileHistory>(output+"/sample-history-"+group+".json");
        const bool automatic=sample["automatic"].toBool();
        const auto expectedEncoding=sample["choose"].toString();
        const bool cancel=sample["cancel"].toBool();
        bool sawDialog=false;
        QElapsedTimer scanWait;scanWait.start();
        QTimer inspect;inspect.setInterval(25);
        connect(&inspect,&QTimer::timeout,this,[&]{
            auto* dialog=frontStudioDialog();
            if(!dialog||dialog->objectName()!="FbmEncodingDialog"||dialog->property("fbm_path")!=path)return;
            if(scanWait.elapsed()>12000){inspect.stop();dialog->reject();return;}
            auto* choices=dialog->findChild<QListWidget*>("FbmEncodingChoices");
            auto* preview=dialog->findChild<QPlainTextEdit*>("FbmEncodingPreview");
            auto* open=dialog->findChild<QPushButton*>("FbmEncodingOpen");
            if(const auto failure=sample["failure"].toString();!failure.isEmpty()){
                auto* status=dialog->findChild<QLabel*>("FbmEncodingStatus");
                if(!status||status->text()!=uiText(failure))return;
                sawDialog=true;inspect.stop();
                const auto previousLanguage=uiLanguage();
                for(const auto& locale:supportedUiLanguageIds()){
                    const bool loaded=setUiLanguage(locale).isEmpty();
                    workflowCase(name+"-failure-language-"+locale,loaded&&status->text()==uiText(failure)
                        &&preview&&preview->toPlainText().isEmpty()&&open&&!open->isEnabled());
                }
                setUiLanguage(previousLanguage);
                dialog->reject();
                return;
            }
            if(!choices||choices->count()!=4||!preview||!open)return;
            sawDialog=true;inspect.stop();
            const auto* first=choices->item(0);
            QSet<qint64> icons;
            for(int i=0;i<choices->count();++i)if(!choices->item(i)->icon().isNull())icons.insert(choices->item(i)->icon().cacheKey());
            workflowCase(name+"-four-icons",icons.size()==4);
            workflowCase(name+"-non-modal-no-tab-yet",dialog->windowModality()==Qt::NonModal
                         &&sampleHost.tabBar()->count()==1&&!doc->session_.model());
            const bool isIdentified=first->data(Qt::UserRole+2).toBool();
            const bool markOk=isIdentified==!expected.isEmpty()&&(!isIdentified||
                (first->data(Qt::UserRole)==expected&&first->text().contains(uiText("（自动识别）"))));
            workflowCase(name+"-auto-label-and-order",markOk,first->text());
            if(!recommended.isEmpty())workflowCase(name+"-recommended-and-selected",
                first->data(Qt::UserRole)==recommended&&first->text().contains(uiText("（推荐）"))
                &&choices->currentItem()==first&&open->isEnabled(),first->text());
            if(!expectedPreview.isEmpty())workflowCase(name+"-preview",preview->toPlainText().contains(expectedPreview));
            if(sample["manual_required"].toBool())workflowCase(name+"-explicit-choice-required",!open->isEnabled());
            if(sample["verify_localization"].toBool()){
                const auto previousLanguage=uiLanguage();
                const auto initialPreview=preview->toPlainText();
                const auto current=choices->currentItem();
                auto* status=dialog->findChild<QLabel*>("FbmEncodingStatus");
                for(const auto& locale:supportedUiLanguageIds()){
                    const bool loaded=setUiLanguage(locale).isEmpty();
                    const QHash<QString,QString> titles{
                        {"cp1251",uiText("西里尔文（Windows-1251）")},{"cp1252",uiText("西欧（Windows-1252）")},
                        {"cp936",uiText("简体中文（GBK）")},{"utf-8","UTF-8"}};
                    bool choicesLocalized=true;
                    for(int i=0;i<choices->count();++i){
                        const auto* item=choices->item(i);
                        const auto code=item->data(Qt::UserRole).toString();
                        auto label=titles.value(code);
                        if(i==0&&!expected.isEmpty())label+=uiText("（自动识别）");
                        if(i==0&&!recommended.isEmpty())label+=uiText("（推荐）");
                        const auto tooltip=item->flags().testFlag(Qt::ItemIsEnabled)?label:uiText("此文件已标记为 UTF-8。");
                        choicesLocalized&=item->text()==label&&(expected!="utf-8"||item->toolTip()==tooltip);
                    }
                    const bool statusLocalized=recommended.isEmpty()||(status&&status->text()==uiText("可用编码的文字预览相同。"));
                    workflowCase(name+"-live-language-"+locale,loaded&&choicesLocalized&&statusLocalized
                        &&dialog->windowTitle()==uiText("选择船模文字编码")&&open->text()==uiText("打开")
                        &&choices->currentItem()==current&&preview->toPlainText()==initialPreview);
                }
                setUiLanguage(previousLanguage);
            }
            if(sample["screenshot"].toBool())dialog->grab().save(output+"/fbm-encoding-"+name+".png");
            if(cancel)dialog->reject();
            else answerFbmEncodingDialog(*dialog,expectedEncoding);
            if(dialog->isVisible())dialog->reject();
        });
        testingEncoding=true;inspect.start();doc->openDocument(path);
        const bool finished=wait([&]{return !doc->encodingDialog_&&!doc->session_.busy();});
        inspect.stop();testingEncoding=false;
        workflowCase(name+(automatic?"-opens-without-dialog":"-dialog-observed"),finished&&sawDialog!=automatic);
        if(cancel)workflowCase(name+"-cancel-keeps-empty-tab",!doc->session_.busy()&&!doc->session_.model()&&sampleHost.tabBar()->count()==1);
        else{
            const bool loaded=finished&&doc->session_.ready();
            const auto actual=loaded?doc->session_.model()->textEncoding:QString{};
            const auto defaultEncoding=recommended.isEmpty()?expected:recommended;
            const bool correct=actual.compare(expectedEncoding.isEmpty()?defaultEncoding:expectedEncoding,Qt::CaseInsensitive)==0;
            workflowCase(name+"-chosen-encoding-opens",loaded&&correct,actual);
            if(!expectedPreview.isEmpty()){
                const auto model=doc->session_.model();
                workflowCase(name+"-preview-matches-opened-model",model&&(model->name==expectedPreview||
                    std::any_of(model->layers.begin(),model->layers.end(),[&](const auto& layer){return layer.name==expectedPreview;})));
            }
        }
        sampleHost.close();
    }
    for(const QString mode:{"explicit","restored","blank"}){
        DocumentWorkspace startupHost(false);
        auto* doc=startupHost.addDocument();
        doc->session_.setRecoveryRoot(output+"/startup-recovery-"+mode);
        doc->fileHistory_=std::make_unique<FileHistory>(output+"/startup-history-"+mode+".json");
        const bool historyReady=mode!="restored"||doc->fileHistory_->remember(a);
        const auto expected=mode=="blank"?QString::fromUtf8(uiText("未命名船模")):QFileInfo(a).completeBaseName();
        QString shownName;
        bool shownWithNoLoadedModel=false;
        bool formatIconMatches=false;
        doc->startSession(mode=="explicit"?a:QString{},[&]{
            showStudioMainWindow(&startupHost);
            shownName=startupHost.tabBar()->tabText(0);
            const auto icon=startupHost.tabBar()->tabIcon(0);
            formatIconMatches=mode=="blank"?icon.isNull():icon.name()=="studio-title-format:FBM";
            shownWithNoLoadedModel=startupHost.isVisible()&&!doc->session_.model();
        });
        workflowCase("first-show-title-"+mode,historyReady&&shownWithNoLoadedModel&&shownName==expected&&formatIconMatches,shownName);
        if(mode!="blank"){
            const bool pendingName=startupHost.tabBar()->tabText(0)==expected&&QFileInfo(doc->documentDisplayPath())==QFileInfo(a);
            const bool loaded=wait([&]{return !doc->encodingDialog_&&!doc->session_.busy();})&&doc->session_.ready()&&QFileInfo(doc->session_.sourcePath())==QFileInfo(a);
            workflowCase("stable-loading-title-"+mode,pendingName&&loaded&&startupHost.tabBar()->tabText(0)==expected);
        }
        startupHost.close();
    }
    auto explorerLaunch=[&](const QString& path){
        QProcess child;child.setWorkingDirectory(QFileInfo(path).absolutePath());
        child.start(QCoreApplication::applicationFilePath(),{QFileInfo(path).fileName()});
        if(!child.waitForStarted(5000))return false;
        const bool finished=wait([&]{return child.state()==QProcess::NotRunning;});
        if(!finished){child.kill();child.waitForFinished();return false;}
        return child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0;
    };
    const auto externalPath=p["external"].toString();
    workflowCase("irrelevant-and-remote-drops-ignored",!drop({QUrl("https://example.invalid/ship.fbm"),QUrl::fromLocalFile(request)}));
    workflowCase("multi-file-drop-accepted",drop({QUrl::fromLocalFile(a),QUrl::fromLocalFile(b),QUrl::fromLocalFile(a)}));
    const bool firstName=tabs->tabText(0)==QFileInfo(a).completeBaseName();
    QPointer<MainWindow> other;
    if(!wait([&]{
        other=windowForFile(b);
        return other&&other!=this&&session_.ready()&&other->session_.ready()&&!session_.busy()&&!other->session_.busy();
    })){finishWorkflow("Both dropped models must load");return;}
    workflowCase("new-document-tabs-use-source-names",firstName&&tabs->count()==2&&
                 tabs->tabText(0)==QFileInfo(a).completeBaseName()&&tabs->tabText(1)==QFileInfo(b).completeBaseName()&&
                 tabs->tabIcon(0).name()=="studio-title-format:FBM"&&tabs->tabIcon(1).name()=="studio-title-format:FBM");
    workflowCase("independent-documents-and-deduplicated-load",documentWindows().size()==2&&windowForFile(a)==this&&session_.model()->documentId!=other->session_.model()->documentId);
    const auto id=other->session_.model()->documentId;const auto rev=other->session_.model()->revision;
    const bool edited=session_.updateLayer(session_.model()->layers.front().id,{{"name","QA temporary name"}})&&wait([&]{return !session_.busy();});
    const bool externalLaunched=explorerLaunch(externalPath);
    QPointer<MainWindow> external;
    const bool loadedExternal=externalLaunched&&wait([&]{
        external=windowForFile(externalPath);
        return external&&external->session_.ready()&&!external->session_.busy();
    });
    workflowCase("explorer-second-process-opens-new-tab",loadedExternal&&host->active()==external&&tabs->count()==3&&session_.modified());
    host->showMinimized();
    const bool repeat=explorerLaunch(b);
    workflowCase("explorer-repeat-focuses-existing-tab",repeat&&host->active()==other&&!host->isMinimized()&&tabs->count()==3&&session_.modified());
    if(external)external->close();
    openDocument(b);
    workflowCase("switch-preserves-edit-and-isolates-undo",edited&&session_.modified()&&session_.canUndo()&&!other->session_.modified()&&!other->session_.canUndo()&&other->session_.model()->revision==rev&&documentWindows().size()==2);
    workflowCase("one-frame-two-tabs",!isWindow()&&!other->isWindow()&&window()==host&&other->window()==host&&host->active()==other&&tabs->count()==2&&other->isVisible()&&!isVisible());
    workflowCase("caption-filenames-and-full-path-tooltips",host->windowTitle()=="FreeShip 26"&&tabs->tabText(0)==QFileInfo(a).completeBaseName()+" *"&&tabs->tabText(1)==QFileInfo(b).completeBaseName()&&QFileInfo(tabs->tabToolTip(0))==QFileInfo(a)&&QFileInfo(tabs->tabToolTip(1))==QFileInfo(b));
    tabs->setCurrentIndex(0);workflowCase("select-tab-restores-editor",host->active()==this&&isVisible()&&!other->isVisible());
#ifdef Q_OS_WIN
    if(qEnvironmentVariableIsSet("FREESHIP_QA_DESKTOP")){
        const auto source=session_.sourcePath();
        workflowCase("native-save-picker-cancels",cancelNativePicker([&]{saveAs_->trigger();})
            &&session_.sourcePath()==source&&session_.modified());
    }
#endif
    const auto tabPoint=tabs->tabRect(0).center();
    QWheelEvent tabWheel(tabPoint,tabs->mapToGlobal(tabPoint),{},QPoint(0,-120),
                         Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
    QApplication::sendEvent(tabs,&tabWheel);
    workflowCase("document-tab-wheel-keeps-active-model",tabs->currentIndex()==0&&host->active()==this);
    tabs->setCurrentIndex(0);
    bool cancelSeen=false;
    QTimer::singleShot(0,this,[&]{if(auto* box=dynamic_cast<StudioQuestion*>(frontStudioDialog()))cancelSeen=box->close();});
    const bool closed=host->close();
    workflowCase("cancel-close-keeps-dirty-document",cancelSeen&&!closed&&isVisible()&&session_.modified()&&documentWindows().size()==2);
    const bool undone=session_.undo()&&wait([&]{return !session_.busy();})&&session_.model()->layers.front().name!="QA temporary name";
    const bool redone=session_.redo()&&wait([&]{return !session_.busy();})&&session_.model()->layers.front().name=="QA temporary name";
    workflowCase("undo-redo-affects-only-active-document",undone&&redone&&other->session_.model()->revision==rev&&!other->session_.modified());
    const auto saved=p["saved"].toString();workflowCase("save-edited-model",session_.save(saved)&&wait([&]{return !session_.busy();})&&!session_.modified()&&QFileInfo(session_.sourcePath())==QFileInfo(saved));
    workflowCase("save-as-renames-tab",tabs->tabText(0)==QFileInfo(saved).completeBaseName()&&
                 tabs->tabIcon(0).name()=="studio-title-format:FBM"&&QFileInfo(tabs->tabToolTip(0))==QFileInfo(saved));
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    if(auto* caption=host->menuWidget()){
        const auto path=workflowOutput_+"/document-tabs.png";
        if(caption->grab().save(path))workflowArtifacts_["document_tabs_image"]="document-tabs.png";
    }
    const auto closeButton=[&](QTabBar::ButtonPosition side){return qobject_cast<QAbstractButton*>(tabs->tabButton(0,side));};
    auto* close=closeButton(QTabBar::RightSide);if(!close)close=closeButton(QTabBar::LeftSide);
    if(close)close->click();
    workflowCase("closing-first-keeps-second",close&&documentWindows().size()==1&&other->isVisible()&&other->session_.model()->documentId==id&&other->session_.ready());
    host->close();workflowCase("closed-documents-leave-registry",documentWindows().isEmpty());finishWorkflow();
}
void MainWindow::verifyStartup(const QString& request,const QString& output){
    startupProbe_=true;workflowOutput_=QFileInfo(output).absoluteFilePath();workflowTimer_.start();
    QDir().mkpath(workflowOutput_);QFile file(request);
    if(!file.open(QIODevice::ReadOnly)){finishWorkflow("Cannot read startup request");return;}
    const auto config=QJsonDocument::fromJson(file.readAll()).object();
    if(workspace_&&config.value("manufacturing_workspace").toBool()){
        workspace_->resize(1280,800);
        workspace_->show();
    }
    const auto settings=config["settings_file"].toString();
    if(!settings.isEmpty())loadPreferences(settings);
    const bool observeEntrance=config["observe_open_entrance"].toBool();
    setProperty("measure_open_without_lines",config["measure_open_without_lines"].toBool());
    const bool observeGuide=config["observe_rotation_guide"].toBool();
    if(observeEntrance||observeGuide||config["measure_first_frame"].toBool()||config["observe_restore_notice"].toBool()) {
#ifdef Q_OS_WIN
        wchar_t name[256]{};DWORD bytes=0;
        if(!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,name,sizeof(name),&bytes)||
           !QString::fromWCharArray(name).startsWith("FreeShip26-QA-")||
           QString::fromWCharArray(name)!=qEnvironmentVariable("FREESHIP_QA_DESKTOP")){
            finishWorkflow("First-frame measurement requires the isolated QA desktop");return;
        }
#endif
        if(observeGuide){
            if(settings.isEmpty()){finishWorkflow("Rotation guide requires a private settings file");return;}
            setProperty("observe_rotation_guide",true);
            if(!setUiLanguage(config["language"].toString("en")).isEmpty()){
                finishWorkflow("Rotation guide language unavailable");return;
            }
            window()->showNormal();window()->resize(1080,760);
        }else if(config["observe_restore_notice"].toBool()){
            const auto language=config["language"].toString("en");
            if(!setUiLanguage(language).isEmpty()){finishWorkflow("Notice language unavailable: "+language);return;}
            showNormal();resize(980,700);
        }else if(observeEntrance){
            auto* host=window();
            host->showNormal();host->resize(920,650);
            setProperty("observe_open_entrance",true);
            setProperty("resize_on_open_entrance",config["resize_on_open_entrance"].toBool());
            setProperty("capture_open_legend",config["capture_open_legend"].toBool());
        }else show();
    }
    session_.setProperty("disable_first_frame",config["disable_first_frame"].toBool());
    session_.setProperty("disable_startup_cache",config["disable_startup_cache"].toBool());
    session_.setProperty("defer_startup_drawing",config["defer_drawing"].toBool(config["measure_first_frame"].toBool()));
    setProperty("defer_edit_drawing",config["defer_edit_drawing"].toBool());
    setProperty("disable_drag_preparation",config["disable_drag_preparation"].toBool());
    setProperty("disable_drag_original_preparation",config["disable_drag_original_preparation"].toBool());
    if(observeEntrance&&config["rebuild_opening_frame"].toBool()){
        const auto show=session_.onFirstFrame;
        session_.onFirstFrame=[this,show](std::shared_ptr<const fs::ModelSnapshot> model){
            if(show)show(model);
            if(!model)return;
            // Exercise the renderer's full publication path for the same
            // opening revision, independently of whether this file hits cache.
            const auto rebuilt=std::make_shared<fs::ModelSnapshot>(*model);
            const auto presentation=withDisplayDefaults(rebuilt);
            for(auto* view:views_)view->setSnapshot(rebuilt,presentation,false);
            setProperty("rebuilt_opening_frame",true);
        };
    }
    if(config["abort_after_first_frame"].toBool()){
        const auto show=session_.onFirstFrame;
        session_.onFirstFrame=[this,show](std::shared_ptr<const fs::ModelSnapshot> model){
            if(show)show(model);if(model){setProperty("first_frame_abort_seen",true);BackendExitProbe::terminate(session_);}
        };
    }
    setProperty("first_hull_frame_ms",QVariant{});
    for(auto* view:views_)view->onHullFrame=[this]{if(!property("first_hull_frame_ms").isValid())setProperty("first_hull_frame_ms",workflowTimer_.elapsed());};
    for(auto* view:views_)view->onHullVisibleFrame=[this,view]{
        const auto now=workflowTimer_.elapsed();
        if(!property("first_visible_hull_ms").isValid())setProperty("first_visible_hull_ms",now);
        auto times=property("view_first_visible_ms").toJsonObject();const auto key=QString::number(int(view->projection()));
        if(!times.contains(key)){times[key]=now;setProperty("view_first_visible_ms",times);}
        if(!property("observe_open_entrance").toBool()||!view->presentationActive())return;
        auto evidence=property("open_entrance_frames").toJsonObject();
        auto sample=evidence[key].toObject();
        if(sample.isEmpty()){
            sample["first_ms"]=now;
            sample["first_visible_frame_has_legend"]=view->viewSettingsEvidence()["legend_visible"];
        }else{
            auto gaps=sample["frame_gaps_ms"].toArray();
            gaps.append(now-sample["last_ms"].toDouble());
            sample["frame_gaps_ms"]=gaps;
        }
        sample["last_ms"]=now;
        sample["count"]=sample["count"].toInt()+1;
        evidence[key]=sample;setProperty("open_entrance_frames",evidence);
        if(property("resize_on_open_entrance").toBool()&&!property("open_entrance_resize").isValid()){
            setProperty("open_entrance_resize",true);
            QTimer::singleShot(0,this,[this,view]{
                const auto sizeBefore=view->size();
                auto* host=window();
                host->resize(host->width()-100,host->height()-70);
                setProperty("open_entrance_resize_applied",view->size()!=sizeBefore);
            });
        }
    };
    fileHistory_=std::make_unique<FileHistory>(config["history_file"].toString());
    if(config.contains("recovery_root"))session_.setRecoveryRoot(config["recovery_root"].toString());
    if(config.contains("lines_cache_root"))session_.setLinesCacheRoot(config["lines_cache_root"].toString());
    connect(qApp,&QCoreApplication::aboutToQuit,this,[this]{if(startupClosing_&&!workflowFinished_)startupStep("close");});
    startupCommands_=config["commands"].toArray();startupCommand_=0;
    QTimer::singleShot(120000,this,[this]{if(!workflowFinished_)finishWorkflow("Startup workflow timed out");});
    startupStep("begin");
}
void MainWindow::startupStep(const QString& completedOperation,const QString& error){
    const auto completedAt=workflowTimer_.nsecsElapsed();
    QString operation=completedOperation;
    if(workflowFinished_)return;
    if(property("rapid_nudge_replay").toBool()&&
       (completedOperation=="move_point"||completedOperation=="move_points"))return;
    if(operation=="redo"&&property("history_wait_for_paints").toBool()){
        if(!property("history_ready_ns").isValid())setProperty("history_ready_ns",completedAt);
        if(property("history_paints").toJsonObject().size()<int(views_.size())&&
           completedAt-property("history_ready_ns").toLongLong()<2500000000LL){
            QTimer::singleShot(8,this,[this,operation,error]{startupStep(operation,error);});return;
        }
        setProperty("history_wait_for_paints",QVariant());
    }
    if(property("probe_edit_during_close").toBool()&&startupClosing_&&operation!="close"&&operation!="error")return;
    if(operation=="snapshot"&&property("deferred_startup_probe").toBool()){
        setProperty("deferred_startup_probe",false);operation="load";
        auto evidence=property("deferred_drawing_evidence").toJsonObject();
        evidence["generation_ms"]=session_.lastOperationMs();evidence["parse_background"]=session_.lastLoadTimings()["ui_parse_background"];
        QFile model(session_.modelPath());if(model.open(QIODevice::ReadOnly))evidence["model_unchanged"]=QString::fromLatin1(QCryptographicHash::hash(model.readAll(),QCryptographicHash::Sha256).toHex())==evidence["model_sha256"];
        const auto scene=session_.scene();openLinesWindow();
        evidence["reopen_reused_scene"]=session_.scene()==scene&&!session_.busy();
        evidence["view_geometry_reused"]=session_.drawingUnchanged();
        setProperty("deferred_drawing_evidence",evidence);linesDialog_->hide();
    }
    if(operation=="load"&&session_.ready()&&property("observe_open_entrance").toBool()){
        const QJsonObject menuEnabled{{"project",project_->isEnabled()},{"sections",sectionsAction_->isEnabled()},
            {"lines_plan",linesAction_->isEnabled()},{"station_editor",stationEditorAction_->isEnabled()},
            {"compare",compareModels_->isEnabled()},{"plates",platesAction_->isEnabled()},
            {"openfoam",openFoamAction_->isEnabled()}};
        const auto readyMs=workflowTimer_.elapsed();
        const bool hadAnnotations=session_.property("startup_annotations_received").toBool();
        const auto capture=[this,operation,error,menuEnabled,readyMs,hadAnnotations]{
            QJsonArray active;
            for(auto* view:views_)if(view->presentationActive())active.append(int(view->projection()));
            workflowArtifacts_["open_entrance"]=QJsonObject{
                {"views",property("open_entrance_frames").toJsonObject()},
                {"resized",property("open_entrance_resize_applied").toBool()},
                {"rebuilt_first_frame",property("rebuilt_opening_frame").toBool()},{"still_active",active}};
            auto evidence=workflowArtifacts_["open_entrance"].toObject();
            evidence["menu_enabled"]=menuEnabled;
            evidence["menu_ready_ms"]=readyMs;
            evidence["annotations_at_menu_ready"]=hadAnnotations;
            evidence["annotations_received"]=session_.property("startup_annotations_received").toBool();
            evidence["hydro_available"]=session_.model()->overlay.hydroAvailable;
            workflowArtifacts_["open_entrance"]=evidence;
            if(property("capture_open_legend").toBool()){
                const auto picture=workflowOutput_+"/opening-wireframe-legend.png";
                if(window()->grab().save(picture))workflowArtifacts_["opening_wireframe_legend"]=picture;
            }
            startupStep(operation,error);
        };
        if(property("measure_open_without_lines").toBool()&&
           session_.lastLoadTimings()["startup_annotations_pending"].toBool()){
            auto* wait=new QTimer(this);
            const auto deadline=workflowTimer_.elapsed()+60000;
            connect(wait,&QTimer::timeout,this,[this,wait,capture,deadline]{
                if(!session_.property("startup_annotations_received").toBool()&&workflowTimer_.elapsed()<deadline)return;
                wait->stop();wait->deleteLater();
                setProperty("observe_open_entrance",false);capture();
            });
            wait->start(100);
        }else QTimer::singleShot(3000,this,[this,capture]{setProperty("observe_open_entrance",false);capture();});
        return;
    }
    if(operation=="load"&&session_.ready()&&!property("startup_ready_ms").isValid())setProperty("startup_ready_ms",workflowTimer_.elapsed());
    if(operation=="load"&&session_.ready()&&!property("first_hull_frame_ms").isValid()&&property("frame_probe_waits").toInt()<60){
        setProperty("frame_probe_waits",property("frame_probe_waits").toInt()+1);
        QTimer::singleShot(16,this,[this,operation,error]{startupStep(operation,error);});return;
    }
    if(operation=="load"&&session_.ready()&&!session_.scene()&&!property("measure_open_without_lines").toBool()){
        const auto published=QFileInfo(session_.modelPath()).dir();QFile native(published.filePath("native-report.json")),model(session_.modelPath());
        QJsonObject evidence{{"no_scene_or_dxf_at_load",!QFileInfo::exists(published.filePath("scene.fslp"))&&!QFileInfo::exists(published.filePath("reference.dxf"))},
            {"load_timings",session_.lastLoadTimings()},{"operation_ms",session_.lastOperationMs()}};
        if(native.open(QIODevice::ReadOnly))evidence["native_report"]=QJsonDocument::fromJson(native.readAll()).object();
        if(model.open(QIODevice::ReadOnly))evidence["model_sha256"]=QString::fromLatin1(QCryptographicHash::hash(model.readAll(),QCryptographicHash::Sha256).toHex());
        setProperty("deferred_drawing_evidence",evidence);setProperty("deferred_startup_probe",true);
        openLinesWindow();return;
    }
    if(operation!="begin"){
        QJsonArray recent;for(const auto& path:fileHistory_->read().paths)recent.append(path);
        QJsonObject item{{"operation",operation},{"error",error},{"source",session_.sourcePath()},{"ready",session_.ready()},{"modified",session_.modified()},
            {"last",fileHistory_->read().last},{"recent",recent},{"status_text",statusBar()->currentMessage()}};
        if(property("batch_release_ns").isValid()){
            item["release_to_ready_ms"]=(completedAt-property("batch_release_ns").toLongLong())/1e6;
            item["batch_move_timings"]=session_.property("batch_move_load_timings").toJsonObject();
            setProperty("batch_release_ns",QVariant());
        }
        if(property("undo_wrong_frame").isValid()){item["undo_wrong_frame"]=property("undo_wrong_frame").toBool();setProperty("undo_wrong_frame",QVariant());}
        if(property("shell_probe").isValid()){item["shell_probe"]=property("shell_probe").toJsonObject();setProperty("shell_probe",QVariant());}
        if(property("recent_gallery").isValid()){item["recent_gallery"]=property("recent_gallery").toJsonObject();setProperty("recent_gallery",QVariant());}
        if(property("drag_preview_profile").isValid()){
            item["drag_preview_profile"]=property("drag_preview_profile").toJsonArray();setProperty("drag_preview_profile",QVariant());
            item["drag_preview_raster_matches"]=property("drag_preview_raster_matches").toJsonArray();setProperty("drag_preview_raster_matches",QVariant());
            item["drag_preparation_at_start"]=property("drag_preparation_at_start").toJsonObject();setProperty("drag_preparation_at_start",QVariant());
            item["drag_grab_raster_key"]=property("drag_grab_raster_key").toJsonObject();setProperty("drag_grab_raster_key",QVariant());
        }
        for(const char* key:{"drag_cancel_probe","drag_pan_probe","station_drag_probe","rapid_nudge_probe","perspective_nudge_probe","face_interaction_probe"})if(property(key).isValid()){
            item[key]=property(key).toJsonObject();setProperty(key,QVariant());
        }
        if(property("drag_samples").isValid()){item["drag_four_view_ms"]=property("drag_samples").toJsonArray();setProperty("drag_samples",QVariant());}
        if(property("history_paints").isValid()){
            const auto ready=property("history_ready_ns");
            item["key_to_ready_ms"]=((ready.isValid()?ready.toLongLong():completedAt)-property("history_key_start_ns").toLongLong())/1e6;
            setProperty("history_ready_ns",QVariant());
            item["history_view_ms"]=property("history_paints").toJsonObject();setProperty("history_paints",QVariant());
            for(auto* view:views_)view->onHullVisibleFrame={};
        }
        item["window_maximized"]=isMaximized();
        item["window_title"]=windowTitle();item["status_bar_visible"]=statusBar()->isVisibleTo(this);
        item["window_full_screen"]=isFullScreen();
        item["window_visible"]=isVisible();item["lines_visible"]=linesDialog_->isVisible();
        if(property("probe_close_decision_ms").isValid()){
            if(property("probe_exit_dialogs").isValid())item["dialogs_shown_after_decision"]=property("probe_exit_dialogs").toInt();
            item["decision_to_observation_ms"]=workflowTimer_.elapsed()-property("probe_close_decision_ms").toLongLong();
            item["window_enabled"]=isEnabled();
            item["decision_to_close_return_ms"]=property("probe_close_return_ms").toLongLong();
            item["main_hidden_on_close_return"]=property("probe_main_hidden").toBool();
            item["main_enabled_on_close_return"]=property("probe_main_enabled").toBool();
            item["revision_after_decision"]=session_.model()?double(session_.model()->revision)-property("probe_close_revision").toDouble():0.;
        }
        item["close_prompt_count"]=property("close_probe_prompt_count").toInt();
        item["discard_caption"]=property("close_probe_discard_caption").toString();
        item["recovery_file"]=session_.recoveryFile();item["recovery_error"]=session_.recoveryError();item["recovery_origin"]=session_.recoveryOrigin();
        item["backup_file"]=session_.lastBackupPath();
        item["can_resume_current"]=session_.canResumeCurrent();
        item["can_undo"]=session_.canUndo();item["can_redo"]=session_.canRedo();
        item["load_timings"]=session_.lastLoadTimings();
        item["startup_profile"]=session_.property("startup_profile").toJsonObject();
        item["first_frame_abort_seen"]=property("first_frame_abort_seen").toBool();
        item["preview_cleared"]=std::all_of(views_.begin(),views_.end(),[](auto* v){return !v->snapshot();});
        item["first_hull_frame_ms"]=QJsonValue::fromVariant(property("first_hull_frame_ms"));
        item["first_visible_hull_ms"]=QJsonValue::fromVariant(property("first_visible_hull_ms"));
        item["view_first_visible_ms"]=property("view_first_visible_ms").toJsonObject();
        item["operation_ms"]=session_.lastOperationMs();item["selected_points"]=selection_.size();
        item["startup_ready_ms"]=QJsonValue::fromVariant(property("startup_ready_ms"));
        item["save_preview_ms"]=session_.lastSavePreviewMs();
        if(!session_.lastBackupPath().isEmpty()&&QFileInfo(session_.lastBackupPath()).isFile()){
            const auto saved=workflowOutput_+"/backup-"+QString::number(startupCommand_)+".fbm";
            ModelSession::atomicCopy(session_.lastBackupPath(),saved);item["backup_snapshot"]=saved;
        }
        if(session_.model()){
            if(const auto* p=session_.model()->point(property("batch_frame_sample_id").toULongLong()))
                item["batch_frame_sample"]=QJsonObject{{"id",double(p->id)},{"p",QJsonArray{p->position.x,p->position.y,p->position.z}}};
            item["view_matches_model"]=std::all_of(views_.begin(),views_.end(),[&](auto* view){
                return view->snapshot()&&view->snapshot()->sameDrawing(*session_.model());
            });
            QFile native(QFileInfo(session_.modelPath()).dir().filePath("native-report.json"));
            if(native.open(QIODevice::ReadOnly))item["native_report"]=QJsonDocument::fromJson(native.readAll()).object();
            const auto target=workflowOutput_+"/model-"+QString::number(startupCommand_)+".json";
            ModelSession::atomicCopy(session_.modelPath(),target);item["model"]=target;
            const auto published=QFileInfo(session_.modelPath()).dir();
            for(const auto& artifact:{qMakePair(QString("scene"),session_.scenePath()),qMakePair(QString("dxf"),session_.dxfPath()),qMakePair(QString("surface"),published.filePath("surface.json")),qMakePair(QString("sections"),published.filePath("sections.json"))}){
                if(artifact.second.isEmpty())continue;
                const auto saved=workflowOutput_+'/'+artifact.first+'-'+QString::number(startupCommand_)+'.'+artifact.first;
                ModelSession::atomicCopy(artifact.second,saved);item[artifact.first]=saved;
            }
        }
        if(operation=="load"&&!property("deferred_drawing_evidence").toJsonObject().isEmpty()){
            const auto evidence=property("deferred_drawing_evidence").toJsonObject();item["deferred_drawing"]=evidence;
            item["deferred_native_report"]=item["native_report"];item["native_report"]=evidence["native_report"];
            item["load_timings"]=evidence["load_timings"];item["operation_ms"]=evidence["operation_ms"];
            setProperty("deferred_drawing_evidence",QVariant{});
        }
        startupObservations_.append(item);
    }
    if(startupCommand_>=startupCommands_.size()){
        QFile file(workflowOutput_+"/observations.json");if(file.open(QIODevice::WriteOnly))file.write(QJsonDocument(startupObservations_).toJson());
        workflowArtifacts_["observations"]=file.fileName();workflowCase("startup_commands_observed",true);
        workflowCases_.append(QJsonObject{{"name","desktop_acceptance"},{"status","not_run"}});finishWorkflow();return;
    }
    const auto command=startupCommands_[startupCommand_++].toObject();
    QTimer::singleShot(0,this,[this,command]{
        const auto observed=startupObservations_.size();
        const auto kind=command["kind"].toString(),path=command["path"].toString();
        if(command.contains("recovery_decision"))QTimer::singleShot(0,this,[this,command]{
            auto* dialog=qobject_cast<QDialog*>(frontStudioDialog());
            if(!dialog){finishWorkflow("Recovery dialog did not open");return;}
            const auto id=command["recovery_id"].toString();
            if(!id.isEmpty())for(auto* list:dialog->findChildren<QListWidget*>())for(int i=0;i<list->count();++i)
                if(list->item(i)->data(Qt::UserRole).toString()==id)list->setCurrentRow(i);
            QDir().mkpath(workflowOutput_+"/views");dialog->grab().save(workflowOutput_+"/views/recovery-"+QString::number(startupCommand_)+".png");
            if(command["recovery_decision"]=="later"){dialog->close();return;}
            QList<QPushButton*> found;for(auto* b:dialog->findChildren<QPushButton*>())if(b->property("recovery_action")==command["recovery_decision"].toString())found.append(b);
            if(found.size()!=1||!found[0]->isEnabled()){
                workflowCases_.append(QJsonObject{{"name","recovery_action_unavailable"},{"status","not_run"}});dialog->reject();return;
            }
            if(command["recovery_decision"]=="delete")QTimer::singleShot(0,this,[dialog,command]{
                if(auto* question=dynamic_cast<StudioQuestion*>(frontStudioDialog())){
                    if(command["confirm_delete"].toBool())question->choice(QDialog::Accepted)->click();else question->close();
                }
                QTimer::singleShot(0,dialog,&QDialog::reject);
            });
            found[0]->click();
        });
        if(kind=="station_reference_import"){
            QAction* target=nullptr;
            for(auto* action:modelingActions_)if(action->property("operation")=="add_markers")target=action;
            if(!target||!target->isEnabled()){finishWorkflow("Reference import unavailable");return;}
            const bool previous=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,true);
            const auto restore=qScopeGuard([previous]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,previous);});
            const bool cancel=command["cancel"].toBool();
            bool handled=false,accepted=false;
            QTimer choose;
            choose.setSingleShot(true);
            connect(&choose,&QTimer::timeout,this,[&]{
                auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog());
                if(!picker || picker->property("modeling_operation")!="add_markers")return;
                handled=true;
                if(cancel){picker->reject();return;}
                picker->selectFile(command["reference_file"].toString());
                QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                accepted=picker->result()==QDialog::Accepted;
                if(!accepted)picker->reject();
            });
            choose.start(20);
            target->trigger();
            if(!handled||accepted==cancel){finishWorkflow("Reference file picker did not perform the requested action");return;}
        }
        else if(kind=="station_reference_visibility"){
            const auto model=session_.model();
            QJsonArray views;
            for(auto* view:views_){
                view->grab();
                views.append(view->overlayEvidence().value("show_markers"));
            }
            for(auto* action:displayToggles_)if(action->property("operation")=="show_markers"){
                workflowArtifacts_[command["label"].toString()]=QJsonObject{{"checked",action->isChecked()},
                    {"enabled",action->isEnabled()},{"markers",model->markers.size()},
                    {"revision",double(model->revision)},{"views",views}};
            }
        }
        else if(kind=="station_templates"||kind=="station_deviation"||kind=="hull_parameters"){
            try {
                std::unique_ptr<DocumentWorkspace> referenceHost;
                if(command.contains("reference_tab")){
                    referenceHost=std::make_unique<DocumentWorkspace>(false);
                    auto* other=referenceHost->addDocument();
                    auto& session=other->session_;
                    auto waitIdle=[&]{QElapsedTimer timer;timer.start();
                        while(session.busy() && timer.elapsed()<30000)QCoreApplication::processEvents(QEventLoop::AllEvents,20);
                        if(!session.ready()||session.busy())throw std::runtime_error("Reference tab unavailable");
                    };
                    if(!session.load(command["reference_tab"].toString()))throw std::runtime_error("Cannot load reference tab");
                    waitIdle();
                    if(command.contains("reference_moves")){
                        QVector<fs::PointMove> moves;
                        for(auto v:command["reference_moves"].toArray()){
                            auto p=v.toObject();auto a=p["position"].toArray();
                            moves.append(fs::PointMove{static_cast<fs::EntityId>(p["point_id"].toInt()),{a[0].toDouble(),a[1].toDouble(),a[2].toDouble()}});
                        }
                        if(!session.movePoints(moves))throw std::runtime_error("Reference tab edit rejected");
                        waitIdle();if(!session.modified())throw std::runtime_error("Expected unsaved tab");
                    }
                }
                QJsonObject result;
                if(kind=="hull_parameters"){
                    if(!toolsMenu_->actions().contains(compareModels_)||!compareModels_->isEnabled())
                        throw std::runtime_error("Comparison unavailable in Tools");
                    compareModels_->trigger();
                    result=observeModelComparison(findChild<QDialog*>("StationComparison"),workflowOutput_,command);
                }else{
                    editSections();
                    if(!sections_)throw std::runtime_error("Section editor unavailable");
                    std::function<bool()> editCurrent;
                    const auto completed=session_.onCompleted;
                    const auto restore=qScopeGuard([&]{session_.onCompleted=completed;});
                    if(command.contains("comparison_edit")){
                        // The edit is internal to this probe. Its publication refreshes
                        // the view, but must not advance the outer command sequence.
                        session_.onCompleted=[](const QString&){};
                        editCurrent=[this,edit=command["comparison_edit"].toObject()]{
                            const auto id=fs::EntityId(edit["point_id"].toInt());const auto* p=session_.model()->point(id);
                            if(!p)return false;
                            auto position=p->position;position.y+=edit["dy"].toDouble();
                            return session_.movePoint(id,position);
                        };
                    }
                    if(command["exercise_length_unit"].toBool()&&!preferencesStore_)
                        loadPreferences(workflowOutput_+"/station-length-preferences.json");
                    const auto setLength=[this](const QString& unit){
                        const auto error=saveMetricModelingLengthUnit(unit);
                        if(!error.isEmpty())throw std::runtime_error(error.toStdString());
                    };
                    result=kind=="station_templates"?observeStationExport(*sections_,workflowOutput_,command,setLength)
                                                    :observeStationComparison(*sections_,workflowOutput_,command,editCurrent,setLength);
                }
                workflowArtifacts_[command["label"].toString()]=result;
            }catch(const std::exception& e){finishWorkflow(QString::fromUtf8(e.what()));return;}
        }
        else if(kind=="close_controls_check"){
            const auto language=command["review_language"].toString();
            if(!language.isEmpty()){
                const auto error=setUiLanguage(language);
                if(!error.isEmpty()){finishWorkflow(error);return;}
            }
            auditCloseControls();
        }
        else if(kind=="live_window_language"){
            if(!session_.model())throw std::runtime_error("Live window language probe needs a model");
            loadPreferences(command["settings"].toString());
            if(!languageShortcut_||!languageShortcut_->isEnabled())throw std::runtime_error("Live language shortcut did not load");
            const auto alternate=command["target"].toString("en");
            // The shortcut resolver uses the active widget window. Show the
            // owner too, on the runner's non-input desktop only.
#ifdef Q_OS_WIN
            wchar_t desktop[256]{};DWORD bytes=0;
            if(!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&bytes)||
               !QString::fromWCharArray(desktop).startsWith("FreeShip26-QA-")||
               QString::fromWCharArray(desktop)!=qEnvironmentVariable("FREESHIP_QA_DESKTOP"))
                throw std::runtime_error("Live language probe requires the private desktop");
#endif
            const bool wasVisible=isVisible();const auto restoreOwner=qScopeGuard([this,wasVisible]{if(!wasVisible)hide();});
            if(!wasVisible)show();
            const auto collect=[this](QDialog* dialog){
                QJsonArray labels,tooltips,values,headers,tabs,choices,sectionHints,cad;
                for(auto* widget:dialog->findChildren<QWidget*>()){
                    if(!widget->toolTip().isEmpty())tooltips.append(widget->toolTip());
                    if(auto* label=qobject_cast<QLabel*>(widget);label&&!label->text().isEmpty())labels.append(label->text());
                    if(auto* button=qobject_cast<QAbstractButton*>(widget);button&&!button->text().isEmpty())labels.append(button->text());
                    if(auto* group=qobject_cast<QGroupBox*>(widget);group&&!group->title().isEmpty())labels.append(group->title());
                    if(auto* line=qobject_cast<QLineEdit*>(widget);line&&!line->isReadOnly()){
                        if(!line->placeholderText().isEmpty())tooltips.append(line->placeholderText());
                        if(line->property("modelField").isValid()||line->property("exchange_field").isValid()||line->property("exchange_number").isValid())values.append(line->text());
                    }
                    if(auto* box=qobject_cast<QComboBox*>(widget)){
                        values.append(QJsonArray{box->currentIndex(),QJsonValue::fromVariant(box->currentData())});
                        QJsonArray list;for(int i=0;i<box->count();++i)list.append(box->itemText(i));choices.append(list);
                    }
                    if(auto* tab=qobject_cast<QTabWidget*>(widget)){
                        QJsonArray list;for(int i=0;i<tab->count();++i)list.append(tab->tabText(i));tabs.append(list);
                    }
                    if(auto* table=qobject_cast<QTableWidget*>(widget)){
                        QJsonArray list;for(int i=0;i<table->columnCount();++i)if(auto* h=table->horizontalHeaderItem(i))list.append(h->text());headers.append(list);
                        if(table->objectName()=="SectionDefinitions")for(int i=0;i<table->rowCount();++i)
                            if(auto* item=table->item(i,2)){sectionHints.append(item->toolTip());values.append(int(item->checkState()));}
                    }
                }
                if(auto* layers=dialog->findChild<QListWidget*>("layer_list");layers&&layers->count()>1)
                    values.append(layers->item(0)->text());
                for(const auto* action:exchangeActions_)cad.append(action->text());
                return QJsonObject{{"language",uiLanguage()},{"title",dialog->windowTitle()},{"labels",labels},{"tooltips",tooltips},
                    {"choices",choices},{"headers",headers},{"tabs",tabs},{"section_hints",sectionHints},{"values",values},{"exchange_actions",cad}};
            };
            auto snapshot=std::make_shared<fs::ModelSnapshot>(*session_.model());
            // A fixture with an arbitrary user caption verifies that only product text changes.
            const auto name=QStringLiteral("客户自定义船体");
            if(!snapshot->layers.isEmpty()){snapshot->layers.front().name=name;snapshot->layers.front().defaultNameNumber.reset();}
            if(std::none_of(snapshot->sections.cbegin(),snapshot->sections.cend(),[](const auto& section){return section.kind==1;})){
                fs::Section section{};section.kind=1;snapshot->sections.append(section);
            }
            const auto make=[&](const QString& kind)->std::unique_ptr<QDialog>{
                if(kind=="project")return std::make_unique<ProjectDialog>(*snapshot,this);
                if(kind=="sections"){
                    auto dialog=std::make_unique<SectionDialog>(this);dialog->setSnapshot(snapshot);dialog->setEditingEnabled(true);return dialog;
                }
                if(kind=="layer"){
                    LayerPanel* panel=nullptr;std::unique_ptr<QDialog> dialog(createLayerPropertiesDialog(this,panel));
                    // The language fixture owns an isolated snapshot without a live document session.
                    panel->onListCommand=[](const QString& command,QJsonObject args){
                        return command=="update_layer"&&args["changes"].toObject().contains("color");
                    };
                    panel->setSnapshot(snapshot);panel->setEditingEnabled(true);return dialog;
                }
                if(kind=="preferences")return std::make_unique<PreferencesDialog>(preferences_,this);
                if(kind=="plates")return std::make_unique<PlatesDialog>(session_,true,this);
                if(kind=="lighting"){
                    auto* view=views_[0];openLightDialog(view);return std::unique_ptr<QDialog>(lightDialogs_.take(view));
                }
                const bool importing=kind.startsWith("import:");
                return std::make_unique<ExchangeDialog>(session_,importing,importing?kind.mid(7):kind,this);
            };
            const auto chord=[](QWidget* window){
                auto* target=window->focusWidget();if(!target)target=window;
                QKeyEvent press(QEvent::KeyPress,Qt::Key_L,Qt::ControlModifier|Qt::ShiftModifier,"l");QApplication::sendEvent(target,&press);
                QKeyEvent release(QEvent::KeyRelease,Qt::Key_L,Qt::NoModifier);QApplication::sendEvent(target,&release);
            };
            QJsonObject colorCoverage;
            for(const auto& entry:command["color_pickers"].toArray()){
                const auto id=entry.toString();
                const auto observePicker=[&](bool switchWhileOpen){
                    auto owner=make(id);owner->show();
                    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                    QPushButton* trigger=nullptr;
                    for(auto* button:owner->findChildren<QPushButton*>()){
                        const bool matches=id=="preferences"?button->property("preference_field")=="graphic.viewportcolor":button->property("colorValue").isValid();
                        if(!matches)continue;
                        if(trigger)throw std::runtime_error("Ambiguous color-picker action");
                        trigger=button;
                    }
                    auto* layerPicker=id=="layer"?owner->findChild<QDialog*>("layer_color"):nullptr;
                    if(!layerPicker&&(!trigger||!trigger->isEnabled()))throw std::runtime_error("Missing enabled color-picker action");
                    QPointer<QPushButton> colorButton(trigger);
                    const auto currentColor=[&]{return !colorButton?QVariant{}:colorButton->property(id=="preferences"?"color":"colorValue");};
                    const auto original=currentColor();
                    QJsonObject result;
                    QTimer ready;ready.setSingleShot(true);
                    connect(&ready,&QTimer::timeout,owner.get(),[&]{
                        auto* picker=qobject_cast<QDialog*>(frontStudioDialog());
                        auto* native=qobject_cast<QColorDialog*>(picker);
                        if(!picker||(layerPicker?picker!=layerPicker:!native)){if(auto* modal=qobject_cast<QDialog*>(frontStudioDialog()))modal->reject();return;}
                        if(!layerPicker&&picker->parentWidget()!=(id=="preferences"?static_cast<QWidget*>(owner.get()):static_cast<QWidget*>(colorButton.data()))){picker->reject();return;}
                        if(layerPicker){
                            const auto originalColor=picker->property("sample").value<QColor>();
                            auto* hex=picker->findChild<QLineEdit*>("layer_hex");
                            hex->setText("#3a70a1");hex->editingFinished();
                            auto sample=[&]{return picker->property("sample").value<QColor>().name();};
                            bool valid=sample()=="#3a70a1";
                            picker->findChild<QToolButton*>("color_undo")->click();
                            valid=valid&&sample()==originalColor.name();
                            picker->findChild<QToolButton*>("color_redo")->click();
                            valid=valid&&sample()=="#3a70a1";
                            picker->findChild<QToolButton*>("color_reset")->click();
                            valid=valid&&sample()==originalColor.name();
                            picker->findChild<QToolButton*>("color_undo")->click();
                            result["hex_and_history"]=valid&&sample()=="#3a70a1";
                        }
                        else native->setCurrentColor(QColor("#3a70a1"));
                        QApplication::setActiveWindow(picker);
                        const auto frame=[&]{
                            auto surface=collect(picker);
                            surface["color"]=(layerPicker?picker->property("sample").value<QColor>():native->currentColor()).name(QColor::HexArgb);
                            return surface;
                        };
                        result["before"]=frame();
                        if(switchWhileOpen){chord(picker);result["after"]=frame();chord(picker);result["restored"]=frame();}
                        picker->reject();
                    });
                    ready.start(0);if(layerPicker)runStudioDialog(*layerPicker);else trigger->click();
                    if(layerPicker)result["close_keeps_edit"]=layerPicker->property("sample").value<QColor>().name()=="#3a70a1";
                    else result["cancel_keeps_original"]=bool(colorButton)&&original==currentColor();
                    return result;
                };
                auto observed=observePicker(true);
                if(!setUiLanguage(alternate).isEmpty())throw std::runtime_error("Cannot load color-picker target language");
                observed["fresh"]=observePicker(false).value("before");
                if(!setUiLanguage("zh").isEmpty())throw std::runtime_error("Cannot restore Chinese after color picker");
                colorCoverage[id]=observed;
            }
            workflowArtifacts_["color_picker_language"]=colorCoverage;
            QJsonObject coverage;
            for(const auto& entry:command["windows"].toArray()){
                const auto id=entry.toString();
                auto dialog=make(id);dialog->show();
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                QApplication::setActiveWindow(dialog.get());
                const auto before=collect(dialog.get());chord(dialog.get());const auto after=collect(dialog.get());chord(dialog.get());const auto restored=collect(dialog.get());
                dialog.reset();
                if(!setUiLanguage(alternate).isEmpty())throw std::runtime_error("Cannot load target language");
                auto fresh=make(id);fresh->setAttribute(Qt::WA_DontShowOnScreen);fresh->show();
                coverage[id]=QJsonObject{{"before",before},{"after",after},{"restored",restored},{"fresh",collect(fresh.get())}};
                fresh.reset();
                if(!setUiLanguage("zh").isEmpty())throw std::runtime_error("Cannot restore Chinese");
            }
            workflowArtifacts_["live_window_language"]=coverage;
        }
        else if(kind=="read_surfaces_check")auditReadSurfaces(command["copy_only"].toBool());
        else if(kind=="tutorial_language_check")auditTutorialLanguage(command["settings"].toArray());
        else if(kind=="viewport_pdf_check")auditViewportPdf();
        else if(kind=="menu_interaction_check")auditMenuInteraction();
        else if(kind=="object_lifetime_check")auditObjectLifetime();
        else if(kind=="view_reactivation_check")auditViewReactivation();
        else if(kind=="view_grid_resize_check"){
            setProperty("probe_high_precision_navigation",command["high_precision"].toBool());
            auditViewGridResize(command["frame_timing"].toBool(),command["shaded"].toBool());
            setProperty("probe_high_precision_navigation",{});
        }
        else if(kind=="dependency_fixture"){
            // Private startup verification only: real document operations,
            // without global input or changes to a user's model.
            const auto operation=command["operation"].toString();
            if(operation=="add_markers"||operation=="delete_markers")session_.editModeling(operation,command["fields"].toObject());
            else if(operation=="create_control"&&!session_.model()->edges.isEmpty())session_.editAuxiliary(operation,{{"ids",QJsonArray{double(session_.model()->edges.front().id)}}});
            else if(operation=="lock_first"&&!session_.model()->points.isEmpty())session_.editTopology("set_locked",{{"ids",QJsonArray{double(session_.model()->points.front().id)}},{"locked",command["locked"].toBool()}});
            else{finishWorkflow("Unknown dependency fixture operation");return;}
        }
        else if(kind=="dependency_action"){
            QAction* found=nullptr;for(auto* action:findChildren<QAction*>())if(action->property("operation").toString()==command["operation"].toString())found=action;
            if(!found){finishWorkflow("Missing dependency action");return;}found->trigger();
        }
        else if(kind=="data_dependencies_check"){
            if(command["select_first"].toBool()&&session_.model()&&!session_.model()->points.isEmpty())selectPoints({session_.model()->points.front().id});
            if(command["selection_kind"]=="curve")setSelectionKind(HullEntity::Curve);
            if(command["selection_kind"]=="point")setSelectionKind(HullEntity::Point);
            updateState();const auto model=session_.model();QJsonObject actions;
            for(auto* action:findChildren<QAction*>()){
                auto op=action->property("operation").toString();if(op.isEmpty())continue;
                if(op=="section_visibility")op+=QString::number(action->property("section_kind").toInt());
                actions[op]=QJsonObject{{"enabled",action->isEnabled()},{"checked",action->isChecked()}};
            }
            QJsonArray kinds;if(model)for(const auto& section:model->sections)kinds.append(section.kind);
            QJsonObject row{{"label",command["label"]},{"ready",session_.ready()},{"actions",actions},{"sections",kinds},
                {"markers",model?model->markers.size():0},{"curves",model?model->controlCurves.size():0},{"flows",model?model->flowlines.size():0},
                {"faces",model?model->faces.size():0},{"points",model?model->points.size():0},{"hydro_available",model&&model->overlay.hydroAvailable},{"revision",model?double(model->revision):0}};
            if(model&&model->markers.isEmpty()){
                const auto revision=model->revision;
                requestDisplayChange("show_markers",!model->showMarkers);
                workflowCase(command["label"].toString()+".empty-reference-request-does-not-edit",!session_.busy()&&session_.model()->revision==revision&&queuedDisplay_.isEmpty());
            }
            if(command["plates"].toBool()){
                PlatesDialog dialog(session_,true,this);
                auto controls=[&]{
                    QJsonObject states;
                    for(auto* button:dialog.findChildren<QPushButton*>())if(button->property("plates_action").isValid())
                        states[button->property("plates_action").toString()]=button->isEnabled();
                    for(auto* field:dialog.findChildren<QWidget*>())if(field->property("plate_field").isValid())
                        states[field->property("plate_field").toString()]=field->isEnabled();
                    // Mirror moved to the plate context menu; scale is in PDF settings.
                    states["mirror"]=false;
                    if(auto* item=dialog.plateRows_.value(dialog.currentPlate())){
                        auto* tree=dialog.layerTree_;
                        tree->doItemsLayout();
                        tree->customContextMenuRequested(tree->visualItemRect(item).center());
                        if(auto* menu=dialog.findChild<QMenu*>("PlateContextMenu")){
                            for(auto* a:menu->actions())if(a->property("plate_operation")=="mirror")
                                states["mirror"]=a->isEnabled();
                            menu->close();
                        }
                    }
                    return states;
                };
                row["plates_empty"]=controls();
                if(command["plate_result"].isObject()){
                    dialog.receive(command["plate_result"].toObject());row["plates_ready"]=dialog.hasResult();row["plates_populated"]=controls();
                    if(!dialog.hasResult())row["plate_fixture_error"]=dialog.failure();
                    dialog.setCurrentPlate(-1);row["plates_unselected"]=controls();
                    if(dialog.hasResult()){
                        QTimer::singleShot(0,&dialog,[&]{
                            if(auto* pdf=dialog.findChild<QDialog*>("PlatePdfSettings")){
                                auto* scale=pdf->findChild<QWidget*>("PdfScale");
                                row["pdf_scale_available"]=scale&&scale->isEnabled()&&scale->isVisibleTo(pdf);
                                pdf->reject();
                            }
                        });
                        std::shared_ptr<PlatesDialog::PdfSheet> sheet;
                        dialog.selectPdfSettings(sheet);
                    }
                }
            }
            auto rows=workflowArtifacts_["data_dependencies"].toArray();rows.append(row);workflowArtifacts_["data_dependencies"]=rows;
        }
        else if(kind=="menu_groups_check"){
            const auto reviewLanguage=command["review_language"].toString();
            if(!reviewLanguage.isEmpty()){
                const auto error=setUiLanguage(reviewLanguage);
                if(!error.isEmpty()){finishWorkflow(error);return;}
            }
            // This inventory compares final static pixels. Animated intermediate
            // frames are exercised separately by qt-ui-motion.
            const auto motionOverride=qApp->property("studio_motion_enabled");
            qApp->setProperty("studio_motion_enabled",false);
            const auto restoreMotion=qScopeGuard([motionOverride]{qApp->setProperty("studio_motion_enabled",motionOverride);});
            qApp->setQuitOnLastWindowClosed(false);QDir().mkpath(workflowOutput_+"/views");
            const auto originalModel=session_.model();const bool modified=session_.modified();
            QJsonArray menus;QSet<QMenu*> seen;int serial=0;QMenu* directPreview=nullptr;
            const auto inspect=[&](QMenu* menu,const QString& scope,bool picture){
                menu->setAttribute(Qt::WA_DontShowOnScreen);menu->popup({40,40});
                menu->setActiveAction(nullptr);
                const auto rendered=menu->grab().toImage();const auto scale=rendered.devicePixelRatio();
                QJsonArray rows;
                for(auto* action:menu->actions())if(action->isVisible()){
                    const auto rect=menu->actionGeometry(action);
                    const auto tint=action->property("studio_menu_tint").toString();int tintPixels=0;
                    if(QColor(tint).isValid()){
                        const auto pixels=QRectF(rect.topLeft()*scale,QSizeF(rect.size())*scale).toAlignedRect().intersected(rendered.rect());
                        for(int y=pixels.top();y<=pixels.bottom();++y)for(int x=pixels.left();x<=pixels.right();++x)
                            if(rendered.pixelColor(x,y)==QColor(tint))++tintPixels;
                    }
                    const bool formatIcon=action->icon().name().startsWith("studio-format:");
                    const QSize iconSize=formatIcon?QSize(44,24):QSize(16,16);
                    const auto iconRect=QRectF(QPointF(rect.left()+9,rect.center().y()-iconSize.height()/2)*scale,QSizeF(iconSize)*scale).toAlignedRect().intersected(rendered.rect());
                    int green=0,blue=0;QRect inkBounds;for(int y=iconRect.top();y<=iconRect.bottom();++y)for(int x=iconRect.left();x<=iconRect.right();++x){
                        const auto c=rendered.pixelColor(x,y);
                        const bool greenInk=c.red()<155&&c.green()>c.red()*1.15&&c.green()>c.blue()*1.1;
                        const bool blueInk=c.red()<155&&c.blue()>c.red()*1.15&&c.blue()>c.green()*1.05;
                        if(greenInk)++green;if(blueInk)++blue;if(greenInk||blueInk)inkBounds=inkBounds.united(QRect(x,y,1,1));
                    }
                    const auto markerRect=QRectF(QPointF(rect.right()-25,rect.top())*scale,QSizeF(23,rect.height())*scale).toAlignedRect().intersected(rendered.rect());
                    int markerInk=0;for(int y=markerRect.top();y<=markerRect.bottom();++y)for(int x=markerRect.left();x<=markerRect.right();++x){
                        const auto c=rendered.pixelColor(x,y);if(c.lightness()<210)++markerInk;
                    }
                    const auto help=action->property("studio_menu_help").toString();
                    QString shownHelp;
                    if(!help.isEmpty()){
                        const auto point=QPoint(rect.right()-39,rect.center().y());
                        QMouseEvent move(QEvent::MouseMove,point,menu->mapToGlobal(point),
                                         Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(menu,&move);
                        if(QToolTip::isVisible())shownHelp=QToolTip::text();
                        QEvent leave(QEvent::Leave);QApplication::sendEvent(menu,&leave);
                    }
                    rows.append(QJsonObject{{"text",action->text()},{"caption",studioMenuCaption(action->text())},
                        {"opens_dialog",studioMenuOpensDialog(action)},{"icon",action->icon().name()},{"icon_present",!action->icon().isNull()},{"icon_green_pixels",green},{"icon_blue_pixels",blue},
                        {"explicit_dialog",action->property("studio_opens_dialog").isValid()&&action->property("studio_opens_dialog").toBool()},
                        {"icon_ink_width",inkBounds.width()/scale},{"marker_ink_pixels",markerInk},{"shown_help",shownHelp},
                        {"checkable",action->isCheckable()},
                        {"checked",action->isChecked()},{"enabled",action->isEnabled()},{"submenu",bool(action->menu())},
                        {"separator",action->isSeparator()},{"y",rect.y()},{"height",rect.height()},
                        {"operation",action->property("operation").toString()},
                        {"view_operation",action->property("view_operation").toString()},
                        {"background_operation",action->property("background_operation").toString()},
                        {"file_operation",action->property("file_operation").toString()},
                        {"tint",tint},{"tint_pixels",tintPixels}});
                }
                const auto path=workflowOutput_+"/views/menu-"+QString::number(serial++)+".png";
                if(picture)menu->grab().save(path);
                const QColor background(menu->property("studio_menu_background").toString());int backgroundPixels=0;
                if(background.isValid())for(int y=0;y<rendered.height();++y)for(int x=0;x<rendered.width();++x)if(rendered.pixelColor(x,y)==background)++backgroundPixels;
                menus.append(QJsonObject{{"scope",scope},{"rows",rows},{"width",menu->width()},
                    {"height",menu->height()},{"background",background.name()},{"background_pixels",backgroundPixels},{"image",picture?path:QString{}}});menu->hide();
            };
            std::function<void(QMenu*,QString)> walk=[&](QMenu* menu,QString scope){
                if(scope=="StudioPoint")directPreview=menu;
                if(seen.contains(menu))return;seen.insert(menu);
                const auto before=menu->actions();menu->ensurePolished();
                QSet<QAction*> oldActions,newActions;
                for(auto* a:before)if(!a->isSeparator())oldActions.insert(a);
                for(auto* a:menu->actions())if(!a->isSeparator())newActions.insert(a);
                workflowCase("menu-action-identities-"+QString::number(seen.size()),oldActions==newActions);
                // aboutToShow may legitimately rebuild recent-file entries;
                // pointer identity above concerns the shared style's polish.
                inspect(menu,scope,true);
                for(auto* a:menu->actions())if(auto* child=a->menu())walk(child,scope+"/"+a->text());
            };
            QJsonArray toolbar;
            for(auto* button:studioBar_->buttons())if(auto* action=button->defaultAction())
                toolbar.append(QJsonObject{{"name",action->objectName()},{"text",action->text()},
                                           {"icon",!action->icon().isNull()},{"dropdown",bool(action->menu())}});
            workflowArtifacts_["menu_toolbar"]=toolbar;
            for(auto* button:menuWidget()->findChildren<QToolButton*>()){
                if(auto* action=button->defaultAction();action&&action->menu())walk(action->menu(),action->objectName());
                if(button->menu())walk(button->menu(),button->objectName().isEmpty()?"toolbar-overflow":button->objectName());
            }
            for(auto* view:views_){
                view->setAttribute(Qt::WA_DontShowOnScreen);view->finishPresentation();
                QContextMenuEvent event(QContextMenuEvent::Mouse,{100,100},{100,100});QApplication::sendEvent(view,&event);
                for(auto* menu:view->findChildren<QMenu*>(QString{},Qt::FindDirectChildrenOnly))if(menu->isVisible())
                    walk(menu,"viewport-"+QString::number(int(view->projection())));
            }
            QJsonArray toggleStates;
            for(auto* menu:seen)for(auto* action:menu->actions())if(action->property("operation")=="overlay_grid"){
                const bool before=action->isChecked();
                for(int i=0;i<3;++i){
                    if(i)action->trigger();
                    inspect(menu,"visibility-toggle-"+QString::number(i),true);
                    QJsonArray viewStates;for(auto* view:views_)viewStates.append(view->gridVisible());
                    toggleStates.append(QJsonObject{{"checked",action->isChecked()},{"enabled",action->isEnabled()},{"views",viewStates}});
                }
                workflowCase("menu-toggle-restored",action->isChecked()==before);
            }
            // Compare native row painting with every state in the same gutter.
            QMenu sample;sample.ensurePolished();QJsonObject marks;
            for(const auto& state:QStringList{"plain","disabled-plain","dialog","dialog-unicode","disabled-dialog","off","on","disabled-off","disabled-on","submenu"}){
                QImage image(240,32,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);QPainter p(&image);
                QStyleOptionMenuItem option;option.initFrom(&sample);option.rect={0,0,240,32};option.text="Sample";option.font=sample.font();
                const bool dialog=state.contains("dialog");
                if(dialog)option.text+=state=="dialog-unicode"?QString(QChar(0x2026)):QString("...");
                option.menuItemType=state=="submenu"?QStyleOptionMenuItem::SubMenu:QStyleOptionMenuItem::Normal;
                option.checkType=state.endsWith("plain")||state=="submenu"||dialog?QStyleOptionMenuItem::NotCheckable:QStyleOptionMenuItem::NonExclusive;
                option.checked=state.endsWith("on");option.state.setFlag(QStyle::State_Enabled,!state.startsWith("disabled"));
                sample.style()->drawControl(QStyle::CE_MenuItem,&option,&p,&sample);p.end();
                const auto path=workflowOutput_+"/views/state-"+state+".png";image.save(path);int ink=0;
                for(int y=0;y<image.height();++y)for(int x=212;x<239;++x)if(image.pixelColor(x,y)!=QColor(Qt::white))++ink;
                int darkest=255;for(int y=0;y<image.height();++y)for(int x=35;x<210;++x)darkest=qMin(darkest,image.pixelColor(x,y).lightness());
                marks[state]=QJsonObject{{"image",path},{"gutter_pixels",ink},{"text_min_lightness",darkest}};
            }
            if(directPreview){
                directPreview->popup({40,40});directPreview->setActiveAction(nullptr);
                const auto path=workflowOutput_+"/views/direct-action-menu.png";
                directPreview->grab().save(path);directPreview->hide();
                workflowArtifacts_["direct_action_menu_image"]=path;
            }
            QMenu mixed;auto* state=mixed.addAction("State");state->setCheckable(true);
            mixed.addMenu("Submenu");auto* details=mixed.addAction("Details...");mixed.addAction("Direct");
            // Match production callbacks: the controller owns the connection.
            // Qt removes QAction -> QMenu connections when detaching a row;
            // a QMenu receiver here would test that Qt behavior, not our bindings.
            int activations=0;connect(details,&QAction::triggered,this,[&]{++activations;});
            details->trigger();const int beforeActivation=activations;const bool beforeEnabled=details->isEnabled();
            mixed.setAttribute(Qt::WA_DontShowOnScreen);mixed.popup({40,40});
            QJsonArray order;for(auto* a:mixed.actions())if(!a->isSeparator())order.append(studioMenuCaption(a->text()));
            details->trigger();mixed.hide();
            workflowArtifacts_["mixed_menu_order"]=order;
            workflowArtifacts_["mixed_menu_activation"]=QJsonObject{{"before",beforeActivation},{"after",activations},{"before_enabled",beforeEnabled},{"after_enabled",details->isEnabled()}};
            workflowCase("menu-grouping-preserves-action-activation",beforeActivation==1&&activations==2);
            workflowArtifacts_["menu_groups"]=menus;workflowArtifacts_["menu_toggle_states"]=toggleStates;workflowArtifacts_["menu_marks"]=marks;
            workflowCase("menus-preserve-model",session_.model()==originalModel&&session_.modified()==modified);
        }
        else if(kind=="typography_check"){
            const auto stage=QString::number(startupCommand_);ensurePolished();resize(1536,864);
            if(layout())layout()->activate();if(menuWidget()->layout())menuWidget()->layout()->activate();
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            for(auto* view:views_){view->setAnimationsEnabled(false);view->finishPresentation();view->fit();}
            QJsonArray views;for(auto* view:views_){view->image();views.append(QJsonObject{{"title",view->projectionLabel()},{"evidence",view->overlayEvidence()}});}
            QDir().mkpath(workflowOutput_+"/views");const auto image=workflowOutput_+"/views/typography-"+stage+".png";grab().save(image);
            auto* title=findChild<QLabel*>("StudioCaptionTitle");
            QJsonObject sample{{"title",windowTitle()},{"source",session_.sourcePath()},{"modified",session_.modified()},
                {"application_font",QApplication::font().family()},{"application_point_size",QApplication::font().pointSizeF()},
                {"status_bar_hidden",statusBar()->isHidden()},{"central_bottom",centralWidget()->geometry().bottom()},{"window_bottom",rect().bottom()},
                {"caption_tooltip",title?title->parentWidget()->toolTip():QString{}},{"views",views},{"image",image}};
            if(command["feedback"].toBool()){
                showStatusMessage("Private typography feedback",StudioMessageRole::Feedback);
                auto* notice=findChild<QWidget*>("ShellStatusNotice");
                sample["notice_visible"]=notice&&!notice->isHidden();sample["notice_role"]=notice?notice->property("studio_message_role").toString():QString{};
                sample["notice_inside"]=notice&&notice->parentWidget()->contentsRect().contains(notice->geometry());
                const auto before=centralWidget()->geometry();QEventLoop wait;QTimer::singleShot(4700,&wait,&QEventLoop::quit);wait.exec();
                sample["notice_expired"]=notice&&notice->isHidden();sample["notice_did_not_reflow"]=before==centralWidget()->geometry();
            }
            auto samples=workflowArtifacts_["typography"].toArray();samples.append(sample);workflowArtifacts_["typography"]=samples;
        }
        else if(kind=="toolbar_layout_check"){
            const auto initialLanguage=uiLanguage();
            const auto initialSize=size();
            QJsonArray layouts;QDir().mkpath(workflowOutput_+"/views");
            auto* rail=studioBar_->sideBar();
            const auto rectInWindow=[this](QWidget* widget){return QRect(widget->mapTo(this,QPoint()),widget->size());};
            const auto observeRect=[](const QRect& r){return QJsonObject{{"x",r.x()},{"y",r.y()},{"width",r.width()},{"height",r.height()}};};
            const auto arrange=[&](int width,int height){
                resize(width,height);if(layout())layout()->activate();
                if(menuWidget()->layout())menuWidget()->layout()->activate();
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                studioBar_->setIconSize(studioBar_->height()-38);
                if(layout())layout()->activate();
            };
            for(const auto& info:uiLanguages()){
                const auto language=info.toObject()["id"].toString();
                if(!setUiLanguage(language).isEmpty())throw std::runtime_error("Toolbar language unavailable");
                for(const int width:{2400,1920,1600,1280,1024,680}){
                    arrange(width,900);
                    const auto toolbarImage=studioBar_->grab().toImage();
                    const auto railImage=rail->isHidden()?QImage{}:rail->grab().toImage();
                    QMap<int,QWidget*> topPanels,sidePanels;
                    QJsonArray buttons;
                    for(auto* button:studioBar_->buttons()){
                        auto* panel=button->parentWidget();
                        const bool side=rail->isAncestorOf(button);
                        const int group=panel->property("studio_toolbar_group").toInt();
                        (side?sidePanels:topPanels)[group]=panel;
                        auto row=observeRect(button->geometry());
                        row["group"]=group;row["side"]=side;row["text"]=button->text();
                        row["tooltip"]=button->toolTip();row["icon_null"]=button->icon().isNull();
                        row["visible"]=button->isVisibleTo(this);
                        const auto verticalSize=studio_motion::verticalToolButtonSize(*button);
                        row["required_width"]=side?verticalSize.width():std::max({58,button->iconSize().width()+18,
                            QFontMetrics(button->font()).horizontalAdvance(button->text())+18});
                        row["required_height"]=side?verticalSize.height():button->iconSize().height()+28;
                        row["one_character_width"]=button->iconSize().width()+button->fontMetrics().height()+22;
                        row["label_layout"]=button->property("studio_vertical_toolbar_label").toBool()?"vertical_right":
                            button->toolButtonStyle()==Qt::ToolButtonTextUnderIcon?"under_icon":"other";
                        if(auto* action=button->defaultAction(); action&&action->property("operation")=="about"){
                            const auto previous=action->property("update_available");
                            action->setProperty("update_available",false);
                            const auto idle=button->grab().toImage();
                            action->setProperty("update_available",true);
                            const auto notified=button->grab().toImage();
                            action->setProperty("update_available",previous);
                            button->update();
                            QRect changed;
                            if(idle.size()==notified.size())for(int y=0;y<idle.height();++y)for(int x=0;x<idle.width();++x){
                                const auto before=idle.pixel(x,y),after=notified.pixel(x,y);
                                if(std::max({std::abs(qRed(before)-qRed(after)),std::abs(qGreen(before)-qGreen(after)),
                                             std::abs(qBlue(before)-qBlue(after))})>8)changed|=QRect(x,y,1,1);
                            }
                            const qreal scale=notified.devicePixelRatio();
                            row["badge_pixels"]=observeRect(QRectF(QPointF(changed.topLeft())/scale,QSizeF(changed.size())/scale).toAlignedRect());
                            if(width==680||width==2400){
                                const auto path=workflowOutput_+"/views/update-dot-"+language+"-"+QString::number(width)+".png";
                                if(notified.save(path))row["badge_image"]=path;
                            }
                        }
                        buttons.append(row);
                    }
                    const auto observePanels=[&](const QMap<int,QWidget*>& panels,QWidget* surface,const QImage& pixels){
                        QJsonArray result;
                        for(auto it=panels.cbegin();it!=panels.cend();++it){
                            auto* panel=it.value();auto row=observeRect(rectInWindow(panel));
                            const auto pos=(QPointF(panel->mapTo(surface,QPoint(1,1)))*pixels.devicePixelRatio()).toPoint();
                            row["group"]=it.key();row["background"]=panel->palette().color(QPalette::Window).name();
                            if(pixels.rect().contains(pos))row["painted_background"]=pixels.pixelColor(pos).name();
                            else{
                                // A tall rail can place the next group beyond its scroll viewport.
                                const auto swatch=panel->grab(QRect(0,0,3,3)).toImage();
                                if(!swatch.isNull())row["painted_background"]=swatch.pixelColor(swatch.rect().center()).name();
                            }
                            result.append(row);
                        }
                        return result;
                    };
                    QJsonObject sample{{"language",language},{"requested_width",width},{"width",studioBar_->width()},
                        {"top",observePanels(topPanels,studioBar_,toolbarImage)},{"side",observePanels(sidePanels,rail,railImage)},
                        {"buttons",buttons},{"rail_visible",!rail->isHidden()},{"rail",observeRect(rectInWindow(rail))},
                        {"toolbar",observeRect(rectInWindow(studioBar_))},{"canvas",observeRect(rectInWindow(centralWidget()))}};
                    if((language=="ja"||language=="en"||language=="ru")&&
                       (width==2400||width==1920||width==1600||width==1280||width==1024||width==680)){
                        const auto path=workflowOutput_+"/views/toolbar-"+language+"-"+QString::number(width)+".png";
                        grab().save(path);sample["image"]=path;
                    }
                    layouts.append(sample);
                }
            }
            setUiLanguage("en");
            const bool wasVisible=isVisible();
            const bool wasOffscreen=testAttribute(Qt::WA_DontShowOnScreen);
            setAttribute(Qt::WA_DontShowOnScreen);show();
            arrange(680,460);
            auto* scroll=rail->findChild<QScrollArea*>("StudioSideScroll");
            workflowCase("toolbar.short-window-rail-can-scroll",scroll&&scroll->verticalScrollBar()->maximum()>0);
            if(scroll){
                auto* last=studioBar_->buttons().last();
                scroll->ensureWidgetVisible(last,0,2);
                workflowCase("toolbar.scroll-reaches-last-action",scroll->viewport()->rect().contains(
                    scroll->viewport()->mapFromGlobal(last->mapToGlobal(last->rect().center()))));
            }
            arrange(680,900);
            if(scroll)scroll->verticalScrollBar()->setValue(0);
            const auto buttons=studioBar_->buttons();
            const auto target=std::find_if(buttons.cbegin(),buttons.cend(),[rail](auto* button){
                return rail->isAncestorOf(button)&&button->isEnabled()&&button->defaultAction()->menu();
            });
            workflowCase("toolbar.side-menu-available",target!=buttons.cend());
            if(target!=buttons.cend()){
                auto* button=*target;auto* menu=button->defaultAction()->menu();
                const QPoint pos=button->rect().center(),global=button->mapToGlobal(pos);
                QMouseEvent move(QEvent::MouseMove,pos,global,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(button,&move);
                QEventLoop wait;QTimer::singleShot(160,&wait,&QEventLoop::quit);wait.exec();
                workflowCase("toolbar.hover-opens-side-menu",menu->isVisible());
                workflowCase("toolbar.side-menu-opens-inward",menu->isVisible()&&menu->frameGeometry().right()<=button->mapToGlobal(QPoint()).x());
                menu->close();
                QMouseEvent press(QEvent::MouseButtonPress,pos,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(button,&press);
                QMouseEvent release(QEvent::MouseButtonRelease,pos,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(button,&release);
                workflowCase("toolbar.click-opens-side-menu",menu->isVisible());menu->close();
            }
            if(!wasVisible)hide();
            setAttribute(Qt::WA_DontShowOnScreen,wasOffscreen);
            setUiLanguage(initialLanguage);
            arrange(initialSize.width(),initialSize.height());
            workflowArtifacts_["toolbar_layouts"]=layouts;
        }
        else if(kind=="overlay_language_check"){
            const auto original=session_.model();
            if(!original){finishWorkflow("Overlay language test needs a production model");return;}
            auto fixture=std::make_shared<fs::ModelSnapshot>(*original);
            fixture->overlay.present=true;
            fixture->overlay.hydroAvailable=true;
            fixture->overlay.markers.clear();
            const auto lo=fixture->minimum,hi=fixture->maximum;
            fixture->overlay.markers.append({"lateral","侧面积=12.34",{lo.x+(hi.x-lo.x)*.33,lo.y,(lo.z+hi.z)*.5}});
            fixture->overlay.markers.append({"wind","横向受风面积=56.78",{lo.x+(hi.x-lo.x)*.67,hi.y,(lo.z+hi.z)*.5}});
            const auto initialLanguage=uiLanguage();
            HullView view;
            view.setAttribute(Qt::WA_DontShowOnScreen);
            view.resize(1080,680);
            view.setAnimationsEnabled(false);
            view.setSnapshot(fixture);
            view.setFillVisible(false);
            view.setGridVisible(false);
            view.setControlNetVisible(false);
            view.setHydroVisible(true);
            QJsonObject languages;
            for(const auto& info:uiLanguages()){
                const auto language=info.toObject()["id"].toString();
                if(!setUiLanguage(language).isEmpty())throw std::runtime_error("Overlay language unavailable");
                QJsonArray projections;
                for(const auto projection:{HullProjection::Body,HullProjection::Profile,HullProjection::Plan,HullProjection::Perspective}){
                    view.setProjection(projection);
                    view.fit();
                    view.image();
                    QJsonObject markers;
                    for(const auto& value:view.overlayEvidence()["labels"].toArray()){
                        const auto label=value.toObject();
                        const auto key=label["key"].toString();
                        if(key.startsWith("hydro:"))markers[key.mid(6)]=label["text"];
                    }
                    projections.append(markers);
                }
                languages[language]=projections;
            }
            setUiLanguage(initialLanguage);
            workflowArtifacts_["overlay_marker_languages"]=languages;
        }
        else if(kind=="shortcut_input_check"){
            show();
            QApplication::setActiveWindow(this);
            auto* perspective=views_.back();
            perspective->setFocus();
            QWidget* keyTarget=perspective;
            const fs::Vec3 reference{1,2,3};
            std::array<QPointF,4> fitted;
            std::array<QPointF,4> panned;
            for(size_t i=0;i<views_.size();++i){
                views_[i]->setAnimationsEnabled(false);
                views_[i]->fit();
                fitted[i]=views_[i]->project(reference);
                views_[i]->panBy(QPointF(35,22));
                panned[i]=views_[i]->project(reference);
            }
            const auto pressKey=[&](int key,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
                QKeyEvent press(QEvent::KeyPress,key,modifiers);
                QApplication::sendEvent(keyTarget,&press);
                QKeyEvent release(QEvent::KeyRelease,key,Qt::NoModifier);
                QApplication::sendEvent(keyTarget,&release);
            };
            pressKey(Qt::Key_Home);
            workflowCase("shortcut.home-does-not-fit",panned.back()==perspective->project(reference));
            pressKey(Qt::Key_F);
            bool staysPanned=true;
            for(size_t i=0;i<views_.size();++i)
                staysPanned&=panned[i]!=fitted[i]&&views_[i]->project(reference)==panned[i];
            workflowCase("shortcut.f-keeps-all-views-panned",staysPanned);

            const QPointF blank(1,1);
            const bool startsOnBlank=!perspective->entityAt(blank);
            QMouseEvent doubleClick(QEvent::MouseButtonDblClick,blank,blank,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(perspective,&doubleClick);
            bool onlyCurrentFits=startsOnBlank&&perspective->project(reference)==fitted.back();
            for(size_t i=0;i+1<views_.size();++i)
                onlyCurrentFits&=views_[i]->project(reference)==panned[i];
            workflowCase("shortcut.blank-double-click-fits-only-current-view",onlyCurrentFits);

            const auto drag=[](HullView* view,QPointF from,QPointF to,Qt::KeyboardModifiers modifiers,Qt::MouseButton button=Qt::LeftButton,bool sendMove=true){
                QMouseEvent press(QEvent::MouseButtonPress,from,from,button,button,modifiers);
                QMouseEvent move(QEvent::MouseMove,to,to,Qt::NoButton,button,modifiers);
                QMouseEvent release(QEvent::MouseButtonRelease,to,to,button,Qt::NoButton,modifiers);
                QApplication::sendEvent(view,&press);
                if(sendMove)QApplication::sendEvent(view,&move);
                QApplication::sendEvent(view,&release);
            };
            setSelectionKind(HullEntity::Point);
            QAction* controlNet=nullptr;
            for(auto* item:findChildren<QAction*>()){
                if(item->property("viewPreference")=="control_net"){controlNet=item;break;}
            }
            for(auto* view:{views_[0],perspective}){
                if(controlNet)controlNet->setChecked(true);
                view->setFillVisible(false);view->fit();
                // Start at a blank margin and enclose visible points. Compare
                // a projected mark as well as selection to distinguish orbit.
                QPointF from(1,1),to(view->width()-2,view->height()-2);
                const auto before=view->project(reference);
                workflowCase(view==perspective?"shortcut.perspective-drag-starts-on-blank":"shortcut.orthographic-drag-starts-on-blank",!view->entityAt(from));
                drag(view,from,to,Qt::NoModifier);
                workflowCase(view==perspective?"shortcut.perspective-left-box-selects":"shortcut.orthographic-left-box-selects",
                    view->project(reference)==before&&!view->selectedPoints().isEmpty());
                const auto expected=view->selectedPoints();
                const auto name=view==perspective?QString("shortcut.perspective"):QString("shortcut.orthographic");
                if(controlNet){
                    controlNet->setChecked(false);
                    drag(view,from,from+QPointF(8,8),Qt::NoModifier);
                    workflowCase(name+"-empty-box-keeps-control-net-hidden",!controlNet->isChecked()&&view->selectedPoints().isEmpty());
                    for(auto id:expected){
                        const auto pixel=view->projectControlPoint(id);
                        if(!view->rect().adjusted(12,12,-12,-12).contains(pixel.toPoint())||view->entityAt(pixel)!=id)continue;
                        drag(view,pixel,pixel,Qt::NoModifier);
                        workflowCase(name+"-point-click-keeps-control-net-hidden",!controlNet->isChecked()&&
                            view->selectedPoints()==QSet<fs::EntityId>{id});
                        break;
                    }
                    controlNet->setChecked(false);
                    drag(view,from,to,Qt::NoModifier);
                }
                workflowCase(name+"-point-box-keeps-control-net-hidden",controlNet&&!controlNet->isChecked()&&
                    !expected.isEmpty()&&view->selectedPoints()==expected);
                drag(view,from,(from+to)*.5,Qt::NoModifier);
                const auto firstBox=view->selectedPoints();
                drag(view,from,to,Qt::ControlModifier);
                workflowCase(name+"-ctrl-box-adds-points",firstBox.size()<expected.size()&&
                    view->selectedPoints()==expected&&view->project(reference)==before);
            }
            const QPointF from(1,1),to=from+QPointF(60,20);
            const auto beforeDrag=perspective->project(reference);
            drag(perspective,from,to,Qt::AltModifier);
            workflowCase("shortcut.alt-left-does-not-rotate",perspective->project(reference)==beforeDrag);
            drag(perspective,from,QPointF(perspective->width()-2,perspective->height()-2),Qt::NoModifier);
            const auto selected=perspective->selectedPoints();
            QPointF picked;fs::EntityId hit=0;
            for(const auto& pt:session_.model()->points){
                const auto pos=perspective->project(pt.position);
                const auto id=perspective->entityAt(pos);
                if(selected.contains(id)){picked=pos;hit=id;break;}
            }
            workflowCase("shortcut.perspective-click-fixture",hit!=0);
            if(hit){
                const auto beforeClick=perspective->project(reference);
                drag(perspective,picked,picked+QPointF(1,0),Qt::NoModifier,Qt::MiddleButton);
                workflowCase("shortcut.middle-click-leaves-selection",perspective->selectedPoints()==selected&&perspective->project(reference)==beforeClick);
                auto without=selected;without.remove(hit);
                drag(perspective,picked,picked,Qt::ControlModifier);
                workflowCase("shortcut.ctrl-left-click-toggles-point-without-orbiting",perspective->selectedPoints()==without&&perspective->project(reference)==beforeClick);
                drag(perspective,picked,picked+QPointF(32,14),Qt::NoModifier,Qt::MiddleButton,false);
                workflowCase("shortcut.middle-drag-over-point-orbits-without-selecting",perspective->selectedPoints()==without&&perspective->project(reference)!=beforeClick);
            }
            const auto beforeBlankOrbit=perspective->project(reference);
            const auto beforeBlankSelection=perspective->selectedPoints();
            drag(perspective,from,to,Qt::NoModifier,Qt::MiddleButton);
            workflowCase("shortcut.middle-drag-in-blank-orbits-without-selecting",
                perspective->project(reference)!=beforeBlankOrbit&&perspective->selectedPoints()==beforeBlankSelection);
            const auto axesMatch=[&](std::array<int,4> expected){
                for(size_t index=0;index<views_.size();++index)
                    if(views_[index]->coordinateAxis()!=expected[index])return false;
                return true;
            };
            pressKey(Qt::Key_X,Qt::ControlModifier|Qt::AltModifier);
            workflowCase("shortcut.legacy-axis-binding-removed",axesMatch({0,0,0,0}));
            const auto modifiers=Qt::ControlModifier|Qt::ShiftModifier;
            pressKey(Qt::Key_1,modifiers);
            workflowCase("shortcut.coordinate-affects-only-focused-view",axesMatch({0,0,0,1}));
            keyTarget=views_[0];
            keyTarget->setFocus();
            pressKey(Qt::Key_2,modifiers);
            workflowCase("shortcut.coordinate-follows-new-focus",axesMatch({2,0,0,1}));
            pressKey(Qt::Key_3,modifiers);
            workflowCase("shortcut.coordinate-changes-axis-locally",axesMatch({3,0,0,1}));
            pressKey(Qt::Key_3,modifiers);
            workflowCase("shortcut.coordinate-repeat-hides-only-focused-view",axesMatch({0,0,0,1}));
        }
        else if(kind=="shortcuts_check"){
            qApp->setQuitOnLastWindowClosed(false);
            const auto requestedLanguage=command["language"].toString();
            const auto previousLanguage=uiLanguage();
            if(!requestedLanguage.isEmpty())setUiLanguage(requestedLanguage);
            const auto suffix=requestedLanguage.isEmpty()?QString{}:"-"+requestedLanguage;
            QTimer::singleShot(0,this,[this,suffix]{
                auto* dialog=qobject_cast<QDialog*>(frontStudioDialog());
                auto* tabs=dialog?dialog->findChild<QTabWidget*>("ShortcutGuideTabs"):nullptr;
                if(!tabs){if(dialog)dialog->reject();finishWorkflow("Shortcut guide tabs missing");return;}
                QJsonArray rows,groups,ctrlGestures,shiftGestures,headers;
                QJsonObject scopes,pageRows,scopesByPage;
                int previewCount=0,selectionPage=-1,toolsPage=-1,windowPage=-1,titleBarRow=-1;
                ShortcutGesturePreview* titleBarPreview=nullptr;
                for(int page=0;page<tabs->count();++page){
                    auto* table=qobject_cast<QTableWidget*>(tabs->widget(page));
                    if(!table){dialog->reject();finishWorkflow("Shortcut guide table missing");return;}
                    const auto caption=tabs->tabText(page);
                    groups.append(caption);
                    if(caption==uiText("选取与变换"))selectionPage=page;
                    if(caption==uiText("工具"))toolsPage=page;
                    if(caption==uiText("窗口"))windowPage=page;
                    QJsonArray pageHeaders,pageEntries;
                    QJsonObject pageScopes;
                    for(int col=0;col<table->columnCount();++col)
                        pageHeaders.append(table->horizontalHeaderItem(col)->text());
                    headers.append(pageHeaders);
                    for(int row=0;row<table->rowCount();++row){
                        const auto description=table->item(row,0)->text();
                        const auto shortcut=table->item(row,1)->text();
                        if(auto* cell=table->cellWidget(row,1)){
                            if(auto* preview=cell->findChild<QWidget*>("ShortcutGesturePreview")){
                                ++previewCount;
                                if(shortcut==uiText("双击标题栏")){
                                    titleBarRow=row;
                                    titleBarPreview=static_cast<ShortcutGesturePreview*>(preview);
                                }
                            }
                            if(auto* key=cell->findChild<QWidget*>("StudioKeycap")){
                                if(key->accessibleName()=="Ctrl")ctrlGestures.append(description);
                                if(key->accessibleName()=="Shift")shiftGestures.append(description);
                            }
                        }
                        if(auto* scope=table->cellWidget(row,2)){
                            QJsonArray icons;
                            for(auto* icon:scope->findChildren<QLabel*>("ShortcutScopeIcon"))
                                if(!icon->pixmap().isNull())icons.append(icon->property("shortcut_scope_icon").toString());
                            if(!scopes.contains(shortcut))scopes[shortcut]=icons;
                            pageScopes[description]=icons;
                        }
                        const QJsonArray cells{description,shortcut,table->item(row,2)->text()};
                        rows.append(cells);
                        pageEntries.append(cells);
                    }
                    pageRows[caption]=pageEntries;
                    scopesByPage[caption]=pageScopes;
                }
                workflowArtifacts_["shortcut_rows"+suffix]=rows;
                workflowArtifacts_["shortcut_groups"+suffix]=groups;
                workflowArtifacts_["shortcut_header_labels"+suffix]=headers;
                workflowArtifacts_["shortcut_rows_by_group"+suffix]=pageRows;
                workflowArtifacts_["shortcut_gesture_previews"+suffix]=previewCount;
                workflowArtifacts_["shortcut_scope_icons"+suffix]=scopes;
                workflowArtifacts_["shortcut_scope_icons_by_page"+suffix]=scopesByPage;
                workflowArtifacts_["shortcut_ctrl_gestures"+suffix]=ctrlGestures;
                workflowArtifacts_["shortcut_shift_gestures"+suffix]=shiftGestures;
                QDir().mkpath(workflowOutput_+"/views");
                const auto wait=[](int ms){
                    QEventLoop loop;
                    QTimer::singleShot(ms,&loop,&QEventLoop::quit);
                    loop.exec();
                };
                wait(220);
                auto* first=qobject_cast<QTableWidget*>(tabs->currentWidget());
                workflowCase("shortcut-header-visible"+suffix,first&&first->horizontalHeader()->isVisible());
                workflowCase("shortcut-guide-picture",dialog->grab().save(workflowOutput_+"/views/shortcuts"+suffix+".png"));
                if(toolsPage>=0&&(suffix.isEmpty()||suffix=="-en")){
                    tabs->setCurrentIndex(toolsPage);
                    wait(220);
                    workflowCase("shortcut-tools-picture",dialog->grab().save(workflowOutput_+"/views/shortcuts-tools"+suffix+".png"));
                    tabs->setCurrentWidget(first);
                    wait(220);
                }
                if(selectionPage>=0){
                    auto* bar=tabs->tabBar();
                    const auto center=bar->tabRect(selectionPage).center();
                    for(const auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                        QMouseEvent mouse(type,center,bar->mapToGlobal(center),Qt::LeftButton,
                            type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(bar,&mouse);
                    }
                    auto* selection=qobject_cast<QTableWidget*>(tabs->widget(selectionPage));
                    workflowCase("shortcut-click-opens-selection-page"+suffix,
                                 tabs->currentWidget()==selection&&selection->isVisible()&&!first->isVisible());
                    wait(100);
                    const auto firstFrame=selection->viewport()->grab().toImage();
                    wait(255);
                    workflowCase("shortcut-gesture-frames-change",firstFrame!=selection->viewport()->grab().toImage());
                    workflowCase("shortcut-gesture-picture",dialog->grab().save(workflowOutput_+"/views/shortcuts-gestures"+suffix+".png"));
                    if(suffix.isEmpty()||suffix=="-en"){
                        const QSize normal=dialog->size();
                        dialog->resize(dialog->minimumSize());
                        wait(80);
                        const auto sendWheel=[](QWidget* widget,const QPoint& point){
                            QWheelEvent wheel(point,widget->mapToGlobal(point),{},QPoint(0,-120),
                                Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                            QApplication::sendEvent(widget,&wheel);
                        };
                        const auto narrowCenter=bar->tabRect(selectionPage).center();
                        sendWheel(bar,narrowCenter);
                        workflowCase("shortcut-wheel-over-tabs-keeps-page"+suffix,tabs->currentWidget()==selection);
                        const auto firstPosition=first->verticalScrollBar()->value();
                        sendWheel(selection->viewport(),selection->viewport()->rect().center());
                        wait(60);
                        const auto scrolled=selection->verticalScrollBar()->value();
                        workflowCase("shortcut-table-wheel-scrolls-only-active-page"+suffix,
                            tabs->currentWidget()==selection&&scrolled>0&&first->verticalScrollBar()->value()==firstPosition);
                        tabs->setCurrentWidget(first);tabs->setCurrentWidget(selection);
                        wait(60);
                        workflowCase("shortcut-table-restores-page-scroll"+suffix,
                                     selection->verticalScrollBar()->value()==scrolled);
                        bool fits=true;
                        int measured=0;
                        for(int row=0;row<selection->rowCount();++row){
                            auto* cell=selection->cellWidget(row,1);
                            if(!cell||!selection->visualItemRect(selection->item(row,1)).intersects(selection->viewport()->rect()))continue;
                            for(auto* label:cell->findChildren<QLabel*>())if(label->wordWrap()){
                                ++measured;
                                fits&=label->height()>=label->heightForWidth(label->width());
                            }
                        }
                        workflowCase("shortcut-narrow-wrapped-gestures-fit"+suffix,measured>0&&fits);
                        workflowCase("shortcut-narrow-guide-picture"+suffix,
                            dialog->grab().save(workflowOutput_+"/views/shortcuts-narrow"+suffix+".png"));
                        dialog->resize(normal);
                    }
                }
                if(suffix.isEmpty()||suffix=="-en"){
                    tabs->setCurrentIndex(windowPage);
                    auto* table=qobject_cast<QTableWidget*>(tabs->currentWidget());
                    workflowCase("shortcut-titlebar-preview-present"+suffix,titleBarPreview!=nullptr);
                    if(titleBarPreview&&table&&windowPage>=0){
                        table->scrollToItem(table->item(titleBarRow,1),QAbstractItemView::EnsureVisible);
                        wait(60);
                        const auto frame=[&](int ms){titleBarPreview->setElapsed(ms);return titleBarPreview->grab().toImage();};
                        const auto normal=frame(180),clickOne=frame(305),clickTwo=frame(515),
                                   opening=frame(700),expanded=frame(950),
                                   restoreClickOne=frame(1905),restoreClickTwo=frame(2115),
                                   closing=frame(2300),restored=frame(2550);
                        workflowCase("shortcut-titlebar-preview-cycle"+suffix,
                                     !normal.isNull()&&normal==restored&&normal!=expanded&&
                                     clickOne!=normal&&clickTwo!=normal&&opening!=normal&&opening!=expanded&&
                                     restoreClickOne!=expanded&&restoreClickTwo!=expanded&&closing!=expanded&&closing!=restored);
                        titleBarPreview->setElapsed(180);
                        const bool normalPicture=dialog->grab().save(workflowOutput_+"/views/shortcuts-titlebar"+suffix+".png");
                        titleBarPreview->setElapsed(950);
                        const bool expandedPicture=dialog->grab().save(workflowOutput_+"/views/shortcuts-titlebar-expanded"+suffix+".png");
                        workflowCase("shortcut-titlebar-picture"+suffix,normalPicture&&expandedPicture);
                    }
                }
                if(!suffix.isEmpty()){dialog->reject();return;}
                workflowCase("shortcut.save-and-delete-bindings-retained",save_->shortcuts().contains(QKeySequence("Ctrl+S"))&&delete_->shortcut()==QKeySequence(Qt::Key_Delete));
                workflowArtifacts_["save_copy_text"]=saveAs_->text();
                workflowArtifacts_["save_copy_key"]=saveAs_->shortcut().toString(QKeySequence::PortableText);
                menuWidget()->resize(1920,menuWidget()->height());
                workflowCase("shortcut-toolbar-picture",menuWidget()->grab().save(workflowOutput_+"/views/toolbar.png"));
                QToolButton *guide=nullptr,*about=nullptr;
                for(auto* button:menuWidget()->findChildren<QToolButton*>())if(auto* a=button->defaultAction()){
                    if(a->property("operation")=="shortcut_guide")guide=button;
                    if(a->property("operation")=="about")about=button;
                }
                workflowCase("shortcut-toolbar-position",guide&&about&&guide->geometry().right()<about->geometry().left());
                workflowCase("shortcut-toolbar-icon",guide&&!guide->icon().isNull());
                if(guide){
                    const auto pixels=guide->icon().pixmap(QSize(48,48)).toImage();
                    workflowCase("shortcut-icon-transparent",!pixels.isNull()&&pixels.pixelColor(0,0).alpha()==0);
                    workflowCase("shortcut-icon-picture",pixels.save(workflowOutput_+"/views/keyboard.png"));
                }
                dialog->reject();
            });
            QList<QAction*> found;for(auto* a:findChildren<QAction*>())if(a->property("operation")=="shortcut_guide")found.append(a);
            if(found.size()!=1){finishWorkflow("Shortcut guide action missing or ambiguous");return;}
            found[0]->trigger();
            if(!requestedLanguage.isEmpty()){setUiLanguage(previousLanguage);startupStep("idle");return;}
            for(auto* menu:findChildren<QMenu*>())if(menu->actions().contains(saveAs_)){
                menu->ensurePolished();menu->resize(menu->sizeHint());
                workflowCase("file-menu-picture",menu->grab().save(workflowOutput_+"/views/file-menu.png"));
                // Compare the actual menu painter in an identical row rectangle.
                // Removing QAction bindings also changes Qt's submenu geometry.
                const auto renderRow=[menu](const QString& caption){
                    QImage image(280,32,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);
                    QPainter painter(&image);QStyleOptionMenuItem option;option.initFrom(menu);
                    option.rect=QRect(0,0,280,32);option.menuItemType=QStyleOptionMenuItem::Normal;
                    option.checkType=QStyleOptionMenuItem::NotCheckable;option.text=caption;option.font=menu->font();
                    menu->style()->drawControl(QStyle::CE_MenuItem,&option,&painter,menu);return image;
                };
                workflowCase("menu-shortcuts-hidden",renderRow("Save\tCtrl+S")==renderRow("Save"));
                for(auto* item:menu->actions())if(auto* child=item->menu())
                    if(child->styleSheet().contains("#edf3f7")){
                        child->ensurePolished();child->resize(child->sizeHint());
                        workflowCase("import-menu-picture",child->grab().save(workflowOutput_+"/views/import-menu.png"));
                    }
            }
        }
        else if(kind=="about_check"){
            qApp->setQuitOnLastWindowClosed(false);
            const auto previousLanguage=uiLanguage();
            const auto requestedLanguage=command["language"].toString();
            const auto shortcutSettings=command["shortcut_settings"].toString();
            if(!shortcutSettings.isEmpty())loadPreferences(shortcutSettings);
            if(!requestedLanguage.isEmpty()&&!setUiLanguage(requestedLanguage).isEmpty()){
                finishWorkflow("About test language unavailable");return;
            }
            QTimer::singleShot(0,this,[this,checkShortcut=!shortcutSettings.isEmpty()]{
                auto* dialog=qobject_cast<QDialog*>(frontStudioDialog());
                if(!dialog){finishWorkflow("About window missing");return;}
                auto* table=dialog->findChild<QTableWidget*>("AboutCredits");
                workflowCase("about-credits-table",table&&table->columnCount()>0);
                if(table){
                    const int yearColumn=table->property("credit_year_column").toInt(),nameColumn=table->property("credit_name_column").toInt(),workColumn=table->property("credit_work_column").toInt();
                    QJsonArray rows;
                    QJsonArray logos;
                    for(int row=0;row<table->rowCount();++row){
                        QJsonArray cells;
                        for(int column:{yearColumn,nameColumn,workColumn})
                            cells.append(table->item(row,column)?table->item(row,column)->text():QString{});
                        rows.append(cells);
                        for(int column=0;column<table->columnCount();++column){
                            const auto* cell=table->item(row,column);
                            if(!cell||cell->data(Qt::UserRole).toString().isEmpty())continue;
                            const auto image=cell->icon().pixmap(QSize(56,56)).toImage();
                            int pixels=0,inkPixels=0,purplePixels=0;QRect inkBounds;
                            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
                                {const auto pixel=image.pixelColor(x,y);if(pixel.alpha()>0)++pixels;
                                    if(pixel.alpha()>40&&qMin(pixel.red(),qMin(pixel.green(),pixel.blue()))<238){++inkPixels;inkBounds=inkBounds.united(QRect(x,y,1,1));}
                                    if(pixel.alpha()>40&&pixel.blue()>pixel.red()+30&&pixel.red()>pixel.green()+10)++purplePixels;
                                }
                            logos.append(QJsonObject{{"text",cell->text()},{"vendor",cell->data(Qt::UserRole).toString()},
                                {"width",image.width()},{"height",image.height()},{"visible_pixels",pixels},
                                {"ink_pixels",inkPixels},{"ink_width",inkBounds.width()},{"ink_height",inkBounds.height()},
                                {"ink_center_x",QRectF(inkBounds).center().x()},{"ink_center_y",QRectF(inkBounds).center().y()},{"purple_pixels",purplePixels}});
                            if(cell->data(Qt::UserRole)=="qwen"){
                                QFile resource(":/ai-vendors/qwen.png");resource.open(QIODevice::ReadOnly);
                                workflowArtifacts_["qwen_embedded_sha256"]=QString::fromLatin1(QCryptographicHash::hash(resource.readAll(),QCryptographicHash::Sha256).toHex());
                                QDir().mkpath(workflowOutput_+"/views");image.save(workflowOutput_+"/views/qwen-rendered.png");
                            }
                        }
                    }
                    workflowArtifacts_["about_credits"]=rows;
                    QJsonObject authorNames=workflowArtifacts_["about_author_names"].toObject();
                    auto* identity=table->cellWidget(table->rowCount()-1,nameColumn);
                    if(identity)for(auto* label:identity->findChildren<QLabel*>())
                        if(label->property("credit_part")=="name")authorNames[uiLanguage()]=QJsonObject{{"credit",label->text()}};
                    workflowArtifacts_["about_author_names"]=authorNames;
                    workflowArtifacts_["about_vendor_logos"]=logos;
                    QDir().mkpath(workflowOutput_+"/views");
                    // Capture the settled window, not a frame of the feature-window entrance veil.
                    {QPointer<QDialog> guard(dialog);QElapsedTimer settle;settle.start();
                        while(guard&&guard->property("studio_window_motion_active").toBool()&&settle.elapsed()<3000)
                            QCoreApplication::processEvents(QEventLoop::AllEvents,16);
                        if(!guard){finishWorkflow("About window closed during capture");return;}}
                    workflowCase("about-entrance-settled",!dialog->property("studio_window_motion_active").toBool());
                    workflowCase("about-picture",dialog->grab().save(workflowOutput_+"/views/about.png"));
                    workflowArtifacts_["about_credits_scroll_max"]=table->verticalScrollBar()->maximum();
                    workflowArtifacts_["about_headers_hidden"]=table->horizontalHeader()->isHidden();
                    QJsonArray styles;
                    int firstCredit=0;while(firstCredit<table->rowCount()&&(!table->item(firstCredit,nameColumn)||table->item(firstCredit,nameColumn)->text().isEmpty()))++firstCredit;
                    for(int column:{yearColumn,nameColumn,workColumn}){
                        const auto* cell=table->item(firstCredit,column);
                        const QFontInfo resolved(cell->font());
                        styles.append(QJsonObject{{"point_size",cell->font().pointSizeF()},{"weight",cell->font().weight()},
                            {"color",cell->foreground().color().name()},{"family",cell->font().family()},
                            {"resolved_family",resolved.family()},{"resolved_style",resolved.styleName()},
                            {"resolved_weight",resolved.weight()}});
                    }
                    workflowArtifacts_["about_column_styles"]=styles;
                    if(checkShortcut){
                        const auto frame=[&]{
                            QJsonArray entries;
                            for(int row=0;row<table->rowCount();++row)
                                entries.append(QJsonArray{table->item(row,yearColumn)->text(),
                                    table->item(row,nameColumn)->text(),table->item(row,workColumn)->text()});
                            return QJsonObject{{"language",uiLanguage()},{"rows",entries}};
                        };
                        const auto shortcut=[&]{
                            auto* focus=dialog->focusWidget();
                            if(!focus)focus=dialog;
                            QKeyEvent press(QEvent::KeyPress,Qt::Key_L,Qt::ControlModifier|Qt::ShiftModifier,"l");
                            QApplication::sendEvent(focus,&press);
                            QKeyEvent release(QEvent::KeyRelease,Qt::Key_L,Qt::NoModifier);
                            QApplication::sendEvent(focus,&release);
                        };
                        QApplication::setActiveWindow(dialog);
                        const auto initial=frame();shortcut();const auto switched=frame();
                        QApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        dialog->grab().save(workflowOutput_+"/views/about-after-shortcut.png");
                        shortcut();
                        workflowArtifacts_["about_shortcut_credits"]=QJsonObject{
                            {"before",initial},{"after",switched},{"restored",frame()}};
                    }
                }
                auto* brand=dialog->findChild<QLabel*>("AboutProductLogo");
                auto* title=dialog->findChild<QLabel*>("AboutProductName");
                workflowCase("about-product-logo",brand&&!brand->pixmap().isNull());
                if(brand&&title){
                    const auto bounds=brand->geometry().united(title->geometry());
                    workflowCase("about-masthead-centered",qAbs(bounds.center().x()-brand->parentWidget()->rect().center().x())<=1);
                }
                for(bool version:{true,false}){
                    auto* button=dialog->findChild<QPushButton*>(version?"AboutVersionToggle":"AboutCopyrightToggle");
                    workflowCase(version?"about-version-button":"about-license-button",button!=nullptr);if(!button)continue;
                    QTimer::singleShot(0,this,[this,version]{
                        auto* child=qobject_cast<QDialog*>(frontStudioDialog());
                        auto* grid=child?child->findChild<QTableWidget*>("InformationGrid"):nullptr;
                        workflowCase(version?"about-version-details":"about-license-details",grid&&grid->rowCount()==(version?6:4));
                        if(!version&&grid)if(auto* identity=grid->cellWidget(grid->rowCount()-1,0)){
                            auto names=workflowArtifacts_["about_author_names"].toObject();
                            auto current=names[uiLanguage()].toObject();
                            for(auto* label:identity->findChildren<QLabel*>())if(label->property("person_name").toBool())current["license"]=label->text();
                            names[uiLanguage()]=current;workflowArtifacts_["about_author_names"]=names;
                        }
                        if(child)child->reject();
                    });button->click();
                }
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(dialog,&escape);workflowCase("about-escape-closes",!dialog->isVisible());
            });
            QList<QAction*> found;for(auto* a:findChildren<QAction*>())if(a->property("operation")=="about")found.append(a);
            if(found.size()!=1){finishWorkflow("About action missing");return;}found[0]->trigger();
            if(!requestedLanguage.isEmpty())setUiLanguage(previousLanguage);
        }
        else if(kind=="startup"||kind=="open_document"){
            auto* choose=new QTimer(this);choose->setInterval(25);
            connect(choose,&QTimer::timeout,this,[this,choose]{
                if(auto* dialog=frontStudioDialog();dialog&&dialog->objectName()=="FbmEncodingDialog")answerFbmEncodingDialog(*dialog);
                if(!encodingDialog_)choose->deleteLater();
            });
            choose->start();
            if(kind=="startup")startSession(path);
            else openDocument(path);
        }
        else if(kind=="canvas_notice_check"){
            auto* split=qobject_cast<QSplitter*>(centralWidget());
            if(!split){finishWorkflow("Workspace splitter missing");return;}
            resize(1100,700);split->widget(1)->show();split->setSizes({830,270});
            qApp->setProperty("studio_motion_enabled",true);
            // The close workflow can now use its own confirmation. Exercise
            // the screenshot's exact translated text through the shared notice.
            showStatusMessage(uiText("请等当前模型操作完成后再关闭。"),StudioMessageRole::Warning);
            auto* notice=findChild<QWidget*>("ShellStatusNotice");
            auto* body=notice?notice->findChild<QTextEdit*>("ShellStatusNoticeText"):nullptr;
            auto* dismiss=notice?notice->findChild<QToolButton*>("ShellStatusNoticeClose"):nullptr;
            if(!notice||!body||!dismiss){workflowCase("canvas-notice-controls-present",false);return;}
            const auto endVisible=[&]{
                auto end=body->textCursor();end.movePosition(QTextCursor::End);
                return body->viewport()->rect().contains(body->cursorRect(end));
            };
            const auto fits=[&]{
                return notice->isVisible()&&notice->parentWidget()->contentsRect().contains(notice->geometry())
                    &&body->verticalScrollBar()->maximum()==0&&endVisible();
            };
            workflowCase("canvas-close-warning-text",body->toPlainText()==command["text"].toString());
            workflowCase("canvas-close-warning-fits-immediately",fits());
            if(notice->grab().save(workflowOutput_+"/close-busy-warning.png"))workflowArtifacts_["close_busy_warning"]=workflowOutput_+"/close-busy-warning.png";
            const auto wide=notice->size();
            split->setSizes({430,670});
            workflowCase("canvas-close-warning-refits-on-split",notice->width()<wide.width()&&fits());
            if(notice->grab().save(workflowOutput_+"/close-busy-warning-narrow.png"))workflowArtifacts_["close_busy_warning_narrow"]=workflowOutput_+"/close-busy-warning-narrow.png";
            const QStringList modes{"fill","wireframe","shade_1","shade_3"};
            for(size_t i=0;i<views_.size();++i)views_[i]->restoreDisplayMode(modes[i]);
            const auto flow=std::find_if(displayToggles_.cbegin(),displayToggles_.cend(),[](const auto* toggle){
                return toggle->property("operation")=="show_flowlines";
            });
            if(flow==displayToggles_.cend())throw std::runtime_error("Flowline visibility action missing");
            restoredDisplay_["show_flowlines"]=false;
            updateDisplayControls();
            const bool initiallyHidden=!(*flow)->isChecked();
            const bool canPlace=addFlow_&&addFlow_->isEnabled()&&!addFlow_->isChecked();
            if(canPlace)addFlow_->trigger();
            workflowCase("canvas-menu-action-shows-complete-hint",canPlace&&fits()&&
                body->toPlainText()==command["flow_hint"].toString());
            auto* profile=views_[0];
            QStringList actualModes;
            for(auto* view:views_)actualModes.append(view->displayModeKey());
            workflowCase("flow-placement-preserves-four-display-modes",actualModes==modes);
            bool allVisible=true,orthoCursors=true;
            for(auto* view:views_){
                view->finishPresentation();
                view->grab();
                allVisible&=view->overlayEvidence()["show_flowlines"].toBool();
                const bool custom=view->cursor().shape()==Qt::BitmapCursor;
                orthoCursors&=custom==(view->projection()!=HullProjection::Perspective);
            }
            workflowCase("flow-placement-forces-visibility",initiallyHidden&&(*flow)->isChecked()&&!(*flow)->isEnabled()&&allVisible);
            workflowCase("flow-placement-cursor-in-orthographic-views",orthoCursors);
            const auto placing=[this]{
                return addFlow_&&addFlow_->isChecked()&&std::all_of(views_.begin(),views_.end(),[](const auto* view){
                    return view->flowPlacement()==(view->projection()!=HullProjection::Perspective);
                });
            };
            const QPoint start=profile->rect().center();
            const auto mouse=[profile](QEvent::Type type,QPoint pos,Qt::MouseButton button,Qt::MouseButtons buttons){
                QMouseEvent event(type,pos,profile->mapToGlobal(pos),button,buttons,Qt::NoModifier);
                QApplication::sendEvent(profile,&event);
            };
            const auto model=session_.model();
            mouse(QEvent::MouseButtonPress,start,Qt::RightButton,Qt::RightButton);
            mouse(QEvent::MouseButtonRelease,start,Qt::RightButton,Qt::NoButton);
            QContextMenuEvent menu(QContextMenuEvent::Mouse,start,profile->mapToGlobal(start));
            QApplication::sendEvent(profile,&menu);
            workflowCase("flow-placement-right-click-stays-active",placing()&&!QApplication::activePopupWidget()&&session_.model()==model);
            const auto original=profile->project({});
            const QPoint delta(31,13);
            mouse(QEvent::MouseButtonPress,start,Qt::RightButton,Qt::RightButton);
            mouse(QEvent::MouseMove,start+delta,Qt::NoButton,Qt::RightButton);
            mouse(QEvent::MouseButtonRelease,start+delta,Qt::RightButton,Qt::NoButton);
            workflowCase("flow-placement-right-drag-pans",placing()&&
                QLineF(profile->project({})-original,QPointF(delta)).length()<.001);
            workflowCase("flow-placement-cursor-restored-after-pan",profile->cursor().shape()==Qt::BitmapCursor);
            if(placing())addFlow_->trigger();
            workflowCase("flow-placement-menu-reselection-stays-active",placing());
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(profile,&escape);
            workflowCase("flow-placement-escape-exits",!addFlow_->isChecked()&&
                std::none_of(views_.begin(),views_.end(),[](const auto* view){return view->flowPlacement();}));
            workflowCase("flow-placement-exit-keeps-visibility-and-clears-cursor",(*flow)->isChecked()&&
                std::none_of(views_.begin(),views_.end(),[](const auto* view){return view->cursor().shape()==Qt::BitmapCursor;}));
            auto* scroll=body->verticalScrollBar();
            const auto longPath=QString(460,QChar('x'))+".fbm";
            showStatusMessage(longPath,StudioMessageRole::Warning);
            workflowCase("canvas-unbroken-text-wraps",body->toPlainText()==longPath&&body->horizontalScrollBar()->maximum()==0&&fits(),
                QString("%1x%2, horizontal range %3, vertical range %4, end visible %5")
                    .arg(body->viewport()->width()).arg(body->viewport()->height()).arg(body->horizontalScrollBar()->maximum())
                    .arg(scroll->maximum()).arg(endVisible()));
            auto paragraphs=QString("Directory: %1\n").arg(longPath).repeated(12)+"End of notice.";
            showStatusMessage(paragraphs,StudioMessageRole::Feedback);
            workflowCase("canvas-oversize-scrolls-without-overflow",notice->parentWidget()->contentsRect().contains(notice->geometry())&&scroll->maximum()>0&&dismiss->isVisible());
            scroll->setValue(scroll->maximum());
            workflowCase("canvas-last-line-reachable",endVisible());
            dismiss->click();
            workflowCase("canvas-notice-dismisses",notice->isHidden());
            showStatusMessage("Saved.",StudioMessageRole::Feedback);
            workflowCase("canvas-short-feedback-does-not-block-canvas",fits()&&dismiss->isHidden()&&notice->testAttribute(Qt::WA_TransparentForMouseEvents));
        }
        else if(kind=="rotation_guide_check")auditRotationGuide(command);
        else if(kind=="hydro_display_check"){
            QAction* group=nullptr;
            for(auto* action:findChildren<QAction*>())
                if(action->property("operation")=="hydro_display_menu"){group=action;break;}
            auto* submenu=group?group->menu():nullptr;
            const auto model=session_.model();
            if(!submenu||!model){finishWorkflow("Hydrostatic display settings unavailable");return;}
            int features=0;
            QAction* displacement=nullptr;
            QAction* km=nullptr;
            QVector<QImage> icons;
            for(auto* action:submenu->actions()){
                if(action->isCheckable()&&action->property("hydro_display_feature").isValid())++features;
                if(action->property("operation")=="hydro_displacement")displacement=action;
                if(action->property("operation")=="hydro_metacentric_height")km=action;
                if(const auto icon=action->icon().pixmap(16,16).toImage();!icon.isNull()&&!icons.contains(icon))
                    icons.append(icon);
            }
            const auto label=command["label"].toString();
            workflowCase("hydro-display-menu-"+label,group->isEnabled()&&submenu->actions().size()==5&&features==5&&icons.size()==5&&displacement);
            if(label=="initial"){
                const bool caption=km&&km->text()==uiText("稳心高度 KM")&&
                    km->property("studio_menu_help")==uiText("以船体最低点为基准");
                bool shown=false,stable=false;
                if(caption){
                    const auto motion=qApp->property("studio_motion_enabled");
                    qApp->setProperty("studio_motion_enabled",false);
                    const auto restoreMotion=qScopeGuard([motion]{qApp->setProperty("studio_motion_enabled",motion);});
                    submenu->setAttribute(Qt::WA_DontShowOnScreen);
                    submenu->popup({40,40});
                    submenu->setActiveAction(nullptr);
                    submenu->grab().save(workflowOutput_+"/hydro-display-menu.png");
                    const auto row=submenu->actionGeometry(km);
                    const QPoint pos(row.right()-39,row.center().y());
                    const auto checked=km->isChecked();
                    QMouseEvent move(QEvent::MouseMove,pos,submenu->mapToGlobal(pos),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(submenu,&move);
                    shown=QToolTip::isVisible()&&QToolTip::text()==uiText("以船体最低点为基准");
                    stable=km->isChecked()==checked&&!session_.busy();
                    QEvent leave(QEvent::Leave);QApplication::sendEvent(submenu,&leave);
                    submenu->hide();
                }
                workflowCase("hydro-display-km-help",caption&&shown&&stable);
            }
            const bool visible=std::any_of(model->overlay.markers.cbegin(),model->overlay.markers.cend(),
                [](const auto& marker){return marker.key=="displacement";});
            const bool expected=command["shown"].toBool();
            workflowCase("hydro-display-overlay-"+label,displacement&&displacement->isChecked()==expected&&
                model->hydroFeatures[0]==expected&&visible==expected&&
                std::all_of(views_.begin(),views_.end(),[](auto* view){return view->hydroVisible();}));
            if(command["toggle"].toBool()&&displacement&&displacement->isEnabled())displacement->trigger();
        }
        else if(kind=="restore_notice_check"){
            auto* notice=findChild<QWidget*>("StartupRestoreNotice");
            if(command["action"]=="verify_open"){
                workflowCase("successful-model-open-dismisses-startup-notice",session_.ready()&&notice&&notice->isHidden());
            }else{
                auto* body=notice?notice->findChild<QTextEdit*>("StartupRestoreNoticeText"):nullptr;
                auto* close=notice?notice->findChild<QToolButton*>("StartupRestoreNoticeClose"):nullptr;
                if(!notice||!body||!close){workflowCase("startup-notice-controls-present",false);finishWorkflow();return;}
                QApplication::processEvents();
                const auto text=body->toPlainText();
                workflowCase("startup-notice-is-visible-and-nonmodal",notice->isVisible()&&!QApplication::activeModalWidget());
                workflowCase("startup-notice-text-and-path-complete",text==command["text"].toString());
                auto last=body->textCursor();last.movePosition(QTextCursor::End);
                workflowCase("startup-notice-wrapped-text-fits",body->viewport()->rect().contains(body->cursorRect(last))&&
                    !body->verticalScrollBar()->maximum()&&notice->parentWidget()->rect().contains(notice->geometry()));
                const auto image=workflowOutput_+"/restore-notice.png";
                if(notice->grab().save(image))workflowArtifacts_["restore_notice"]=image;
                if(command["action"]=="close"){
                    const QPoint point=close->rect().center();
                    const auto global=close->mapToGlobal(point);
                    workflowCase("startup-notice-close-receives-pointer",notice->childAt(close->mapTo(notice,point))==close);
                    QMouseEvent press(QEvent::MouseButtonPress,point,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                    QMouseEvent release(QEvent::MouseButtonRelease,point,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(close,&press);QApplication::sendEvent(close,&release);
                    workflowCase("startup-notice-dismisses-on-click",notice->isHidden());
                }else if(command["action"]=="wait"){
                    QEventLoop waiting;
                    QTimer::singleShot(13000,&waiting,&QEventLoop::quit);
                    waiting.exec();
                    workflowCase("startup-notice-dismisses-without-input",notice->isHidden());
                }
            }
        }
        else if(kind=="open")openModel(path);
        else if(kind=="toggle_lines_layer"){
            linesDialog_->setAttribute(Qt::WA_DontShowOnScreen);
            linesAction_->trigger();
            QSet<fs::EntityId> occupied;
            for(const auto& face:session_.model()->faces)occupied.insert(face.layer);
            for(auto* check:linesLayers_->findChildren<QCheckBox*>()){
                const auto id=check->property("calculation_layer_id").toULongLong();
                if(!check->isChecked()||!check->isEnabled()||!occupied.contains(id))continue;
                workflowArtifacts_["hidden_lines_layer"]=qint64(id);
                check->click();
                break;
            }
            if(!session_.busy()){finishWorkflow("Could not change the lines-plan layer from the left panel");return;}
        }
        else if(kind=="sweep_lines_layers"){
            linesDialog_->setAttribute(Qt::WA_DontShowOnScreen);
            linesAction_->trigger();
            QApplication::processEvents();
            QSet<fs::EntityId> occupied;
            for(const auto& face:session_.model()->faces)occupied.insert(face.layer);
            const auto checks=linesLayers_->findChildren<QCheckBox*>();
            QList<QCheckBox*> candidates;
            for(auto* check:checks){
                if(check->isEnabled()&&check->isChecked()&&
                   occupied.contains(check->property("calculation_layer_id").toULongLong()))
                    candidates.append(check);
            }
            if(candidates.size()<2){
                finishWorkflow("The lines-plan fixture requires two included layers with faces");return;
            }
            auto* first=candidates[0];
            auto* second=candidates[1];
            first->click();
            workflowCase("lines-layer-panel-stays-enabled-while-redrawing",session_.busy()&&
                !first->isChecked()&&first->isEnabled()&&second->isEnabled());
            first->click();
            workflowCase("lines-layer-panel-accepts-rapid-reversal",session_.busy()&&first->isChecked());
            const auto checkCenter=[](QCheckBox* box){
                QStyleOptionButton option;
                option.initFrom(box);
                option.text=box->text();
                return box->mapToGlobal(box->style()->subElementRect(QStyle::SE_CheckBoxIndicator,&option,box).center());
            };
            const auto send=[&](QEvent::Type type,QPoint position,Qt::MouseButton button,Qt::MouseButtons buttons){
                QMouseEvent event(type,first->mapFromGlobal(position),position,button,buttons,Qt::NoModifier);
                QApplication::sendEvent(first,&event);
            };
            const auto start=checkCenter(first),end=checkCenter(second);
            send(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            send(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
            send(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
            workflowCase("lines-layer-panel-sweep-works-while-redrawing",session_.busy()&&
                first->isEnabled()&&second->isEnabled()&&!first->isChecked()&&!second->isChecked());
            QJsonArray swept;
            const auto span=QRect(start,end).normalized();
            for(auto* check:checks){
                if(span.contains(checkCenter(check)))swept.append(QJsonValue::fromVariant(check->property("calculation_layer_id")));
            }
            workflowArtifacts_["swept_lines_layers"]=swept;
            workflowArtifacts_["last_swept_lines_layer"]=QJsonValue::fromVariant(second->property("calculation_layer_id"));
            const auto picture=workflowOutput_+"/lines-layer-panel-during-redraw.png";
            if(linesDialog_->grab().save(picture))workflowArtifacts_["lines_layer_panel_during_redraw"]=picture;
            if(!session_.busy()){finishWorkflow("Could not queue lines-plan layer changes");return;}
        }
        else if(kind=="lines_window_check"){
            qApp->setQuitOnLastWindowClosed(false);
            linesDialog_->setAttribute(Qt::WA_DontShowOnScreen);
            const auto originalLanguage=uiLanguage();
            if(command["localized_references"].toBool()&&!setUiLanguage("en").isEmpty()){
                finishWorkflow("Lines-plan English catalog unavailable");return;
            }
            const auto model=session_.model();const auto scene=session_.scene();
            const auto source=session_.sourcePath();const auto tab=tabs_->currentIndex();
            const auto hullCamera=views_.front()->project({1,2,3});
            workflowCase("lines-action-enabled",linesAction_&&linesAction_->isEnabled());
            linesAction_->trigger();QApplication::processEvents();
            workflowCase("lines-independent-window",linesDialog_->isWindow()&&linesDialog_->isVisible()&&!linesDialog_->isModal()&&lines_->window()==linesDialog_);
            workflowCase("lines-close-button",bool(linesDialog_->windowFlags()&Qt::WindowCloseButtonHint));
            const auto layerChecks=linesLayers_->findChildren<QCheckBox*>();
            bool defaultsMatch=layerChecks.size()==model->layers.size();
            for(auto* check:layerChecks){
                const auto* layer=model->layer(check->property("calculation_layer_id").toULongLong());
                defaultsMatch &= layer&&check->isChecked()==layer->showInLinesplan;
            }
            workflowCase("lines-layer-panel-matches-document",linesLayers_->isVisible()&&defaultsMatch);
            workflowCase("lines-layer-panel-left-of-drawing",linesLayers_->geometry().right()<lines_->geometry().left());
            const auto layersPicture=workflowOutput_+"/lines-layer-panel.png";
            if(linesDialog_->grab().save(layersPicture))workflowArtifacts_["lines_layer_panel"]=layersPicture;
            workflowCase("four-views-remain-central",tabs_->count()==1&&tabs_->currentIndex()==tab&&views_.front()->isVisibleTo(tabs_));
            auto* original=linesDialog_;linesAction_->trigger();
            workflowCase("lines-open-reuses-window",linesDialog_==original&&findChildren<QDialog*>("LinesPlanWindow").size()==1);
            lines_->panBy(QPointF(12,-7));lines_->zoomAt(lines_->rect().center(),1.1);
            const auto camera=lines_->camera();const auto image=lines_->image();
            QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
            auto* toolbar = linesDialog_->findChild<QToolBar*>();
            QList<QAction*> tools;
            QJsonArray captions;
            if (toolbar) {
                for (auto* action : toolbar->actions()) {
                    if (action->isSeparator() || !action->isVisible()) continue;
                    tools.append(action);
                    captions.append(action->text());
                }
                const auto screenshot = workflowOutput_ + "/lines-toolbar.png";
                if (toolbar->grab().save(screenshot)) workflowArtifacts_["lines_toolbar"] = screenshot;
                QList<QToolButton*> fillButtons;
                for(auto* action:tools)
                    if(action->isCheckable())
                        if(auto* button=qobject_cast<QToolButton*>(toolbar->widgetForAction(action)))fillButtons.append(button);
                if(fillButtons.size()==1){
                    auto* button=fillButtons.front();
                    const bool checked=button->isChecked();
                    const auto on=button->grab().toImage();
                    button->click();
                    const auto off=button->grab().toImage();
                    const bool switched=!button->isChecked()&&lines_->image()!=image;
                    button->click();
                    const auto path=workflowOutput_+"/lines-fill-unchecked.png";
                    if(off.save(path))workflowArtifacts_["lines_fill_unchecked"]=path;
                    int selectedPixels=0,uncheckedPixels=0;
                    for(int y=0;y<on.height();++y)for(int x=0;x<on.width();++x){
                        selectedPixels+=on.pixelColor(x,y)==QColor("#e5f2ec");
                        uncheckedPixels+=off.pixelColor(x,y)==QColor("#e5f2ec");
                    }
                    workflowCase("lines-fill-checked-mint",selectedPixels>40&&uncheckedPixels==0);
                    workflowCase("lines-fill-click-switches-render",checked&&switched&&button->isChecked()&&lines_->image()==image);
                }else workflowCases_.append(QJsonObject{{"name","lines-fill-style"},{"status","not_run"},{"message","Fill toolbar control was missing or ambiguous"}});
            }
            workflowCase("lines-toolbar-observed", toolbar != nullptr);
            workflowArtifacts_["lines_toolbar_actions"] = captions;
            const auto exportAction = [&tools](const QString& format) -> QAction* {
                for (auto* action : tools) if (action->text() == format) return action;
                return nullptr;
            };
            auto* pngAction = exportAction("PNG");
            auto* dxfAction = exportAction("DXF");
            if (!pngAction || !dxfAction || !pngAction->isEnabled() || !dxfAction->isEnabled()) {
                finishWorkflow("Missing enabled lines-plan export actions");
                return;
            }
            const auto png=workflowOutput_+"/lines-export-"+QString::number(startupCommand_)+".png";
            QTimer::singleShot(0,this,[this,png]{
                auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog());
                if(!picker){finishWorkflow("Missing lines image save dialog");return;}
                picker->selectFile(png);QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
            });
            pngAction->trigger();
            workflowCase("lines-save-exports-lines",QImage(png).convertToFormat(QImage::Format_RGBA8888)==image.convertToFormat(QImage::Format_RGBA8888));
            if(command["verify_pdf"].toBool()){
                auto* action=exportAction("PDF");
                if(!action||!action->isEnabled()){finishWorkflow("Missing PDF action");return;}
                auto exportSheet=[&](const QString& mode){
                    const auto target=workflowOutput_+"/lines-"+mode+".pdf";
                    QTimer::singleShot(0,this,[this,mode,target]{
                        auto* settings=qobject_cast<QDialog*>(frontStudioDialog());
                        if(!settings||settings->objectName()!="LinesPdfSettings"){finishWorkflow("Missing PDF settings");return;}
                        auto* paper=settings->findChild<QComboBox*>("LinesPdfPaper");
                        auto* numerator=settings->findChild<QDoubleSpinBox*>("LinesPdfNumerator");
                        auto* denominator=settings->findChild<QDoubleSpinBox*>("LinesPdfDenominator");
                        auto* footer=settings->findChild<QDialogButtonBox*>();
                        if(!paper||!numerator||!denominator||!footer){
                            settings->reject();finishWorkflow("Missing PDF controls");return;
                        }
                        auto* confirm=footer->button(QDialogButtonBox::Ok);
                        if(mode=="fit"||mode=="panned"){
                            auto* fit=pdfScaleControls(settings);
                            if(!fit){settings->reject();finishWorkflow("Missing fit selector");return;}
                            if(mode=="fit"){
                                denominator->setValue(qMin(denominator->maximum(),denominator->value()*2));
                                workflowCase("lines-pdf-fit-animates",observePdfPreviewMotion(settings,[&]{fit->setFitSinglePage(true);})
                                    &&!numerator->isVisible()&&!denominator->isVisible());
                                workflowCase("lines-pdf-preview-image",settings->grab().save(workflowOutput_+"/lines-pdf-settings.png"));
                            }else fit->setFitSinglePage(true);
                        }
                        if(mode=="fixed"){
                            paper->setCurrentIndex(1); // A3
                            const double fitted=denominator->value();
                            numerator->setValue(1.25);
                            denominator->setValue(1.25*fitted+.5);
                            workflowArtifacts_["lines_pdf_numerator"]=numerator->value();
                            workflowArtifacts_["lines_pdf_denominator"]=denominator->value();
                        }
                         if(mode=="body-fit"||mode=="body-tiles"){
                             auto* content=settings->findChild<QComboBox*>("LinesPdfContent");
                             auto* fit=pdfScaleControls(settings);
                             auto* pages=settings->findChild<QTableWidget*>("PdfPreviewPages");
                             if(!content||content->count()!=2||!fit||!pages){
                                 settings->reject();finishWorkflow("Missing body-plan controls");return;
                             }
                             content->setCurrentIndex(1);
                             const auto suggested=denominator->value();
                             if(mode=="body-fit")fit->setFitSinglePage(true);
                             else {
                                 denominator->setValue(qMax(denominator->minimum(),suggested/2.75));
                                 workflowCase("lines-pdf-body-tiles-keep-ratio",!fit->fitsSinglePage()&&confirm->isEnabled()&&pages->rowCount()>1);
                                 const auto preview=settings->findChild<QWidget*>("PdfFirstPagePreview");
                                 waitForPdfPreview(340);
                                 const auto first=preview->grab().toImage();
                                 pages->setCurrentCell(1,0);waitForPdfPreview(340);
                                 workflowCase("lines-pdf-body-tiles-page-navigation",first!=preview->grab().toImage());
                                 settings->grab().save(workflowOutput_+"/lines-body-tiles-settings.png");
                                 workflowArtifacts_["lines_body_tiles_denominator"]=denominator->value();
                                 workflowArtifacts_["lines_body_tiles_count"]=pages->rowCount();
                             }
                         }
                        if(mode=="cancel"){settings->reject();return;}
                        if(!confirm->isEnabled()){settings->reject();finishWorkflow("Selected PDF ratio cannot be exported");return;}
                        confirm->click();
                        QTimer::singleShot(0,this,[this,target]{
                            auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog());
                            if(!picker){finishWorkflow("Missing PDF destination");return;}
                            picker->selectFile(target);QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                        });
                    });
                    action->trigger();
                    workflowCase("lines-pdf-"+mode,QFileInfo::exists(target)!=(mode=="cancel"));
                };
                exportSheet("cancel");exportSheet("fit");
                const bool wasFilled=tools.front()->isChecked();
                tools.front()->setChecked(false);exportSheet("fixed");tools.front()->setChecked(wasFilled);
                 if(command["paper_output"].toBool()){exportSheet("body-fit");exportSheet("body-tiles");}
                const auto offset=lines_->offset();
                lines_->panBy({8000.,5000.});exportSheet("panned");
                // Restore the exact camera, including low bits lost when adding a large pan.
                lines_->panBy(-lines_->offset());lines_->panBy(offset);
                workflowArtifacts_["lines_pdf_units"]=model->units;
            }
            const auto dxf = workflowOutput_ + "/lines-export-" + QString::number(startupCommand_) + ".dxf";
            QTimer::singleShot(0, this, [this, dxf] {
                auto* picker = qobject_cast<QFileDialog*>(frontStudioDialog());
                if (!picker) { finishWorkflow("Missing lines DXF save dialog"); return; }
                picker->selectFile(dxf);
                QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
            });
            dxfAction->trigger();
            QFile exported(dxf), originalDxf(session_.dxfPath());
            workflowCase("lines-save-exports-dxf", exported.open(QIODevice::ReadOnly) &&
                originalDxf.open(QIODevice::ReadOnly) && exported.readAll() == originalDxf.readAll());
            workflowCase("lines-title-close",linesDialog_->close()&&!linesDialog_->isVisible());
            linesAction_->trigger();QApplication::processEvents();
            workflowCase("lines-reopen-preserves-camera",lines_->camera()==camera&&lines_->image()==image);
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(linesDialog_,&escape);
            workflowCase("lines-escape-closes",!linesDialog_->isVisible());
            workflowCase("lines-keeps-model",session_.model()==model&&session_.scene()==scene&&session_.sourcePath()==source);
            workflowCase("lines-keeps-four-view-camera",views_.front()->project({1,2,3})==hullCamera);
            // The same production view survives close/reopen and receives the
            // current immutable scene after model edits.
            LinesView expected;expected.setReferenceCaptions(uiText("基线 %1"),uiText("中心线"));expected.resize(lines_->size());expected.setScene(scene);expected.fit();lines_->fit();
            workflowCase("lines-current-scene",expected.image()==lines_->image());
            if(command["localized_references"].toBool()){
                linesAction_->trigger();QApplication::processEvents();
                const auto stableCamera=lines_->camera();
                const auto drawing=lines_->image(false,true,false);
                QJsonObject captions;
                for(const auto& locale:supportedUiLanguageIds()){
                    if(!setUiLanguage(locale).isEmpty()){finishWorkflow("Lines-plan catalog unavailable: "+locale);return;}
                    workflowCase("lines-geometry-and-camera-stable-"+locale,session_.scene()==scene&&
                        lines_->camera()==stableCamera&&lines_->image(false,true,false)==drawing);
                    captions[locale]=QJsonArray::fromStringList(lines_->screenLabelTexts());
                }
                workflowArtifacts_["lines_reference_labels"]=captions;
                workflowArtifacts_["english_lines_export"]=png;
                linesDialog_->close();
                setUiLanguage(originalLanguage);
            }
        }
        else if(kind=="save")session_.save(path);
        else if(kind=="new_hull"){
            if(!command["via_dialog"].toBool())session_.newHull(command["fields"].toObject());
            else{
                QTimer::singleShot(0,this,[this,command]{
                    auto* dialog=frontStudioDialog();
                    if(!dialog||dialog->property("modeling_operation")!="new"){finishWorkflow("New hull dialog did not open");return;}
                    QComboBox* units=nullptr;
                    for(auto* widget:dialog->findChildren<QComboBox*>())
                        if(widget->property("field")=="units")units=widget;
                    if(!units){dialog->reject();finishWorkflow("New hull unit selector missing");return;}
                    const auto dimensions=command["fields"].toObject();
                    const auto snapshot=[&]{
                        QJsonObject result;
                        for(auto* field:dialog->findChildren<QDoubleSpinBox*>()){
                            const auto name=field->property("field").toString();
                            result[name]=QJsonObject{{"suffix",field->suffix()},{"value",field->value()}};
                        }
                        return result;
                    };
                    QJsonArray choices;
                    for(int i=0;i<units->count();++i)
                        choices.append(QJsonObject{{"id",units->itemData(i).toString()},{"label",units->itemText(i)}});
                    const auto initial=units->currentData().toString();
                    QJsonObject converted;
                    for(const auto& choice:command["unit_sequence"].toArray()){
                        const auto id=choice.toString();
                        const int row=units->findData(id);
                        if(row<0){dialog->reject();finishWorkflow("New hull unit choice missing");return;}
                        if(auto* buttons=dynamic_cast<StudioOptionButtons*>(units))buttons->option(row)->click();
                        else units->setCurrentIndex(row);
                        converted[id]=snapshot();
                    }
                    for(auto* field:dialog->findChildren<QDoubleSpinBox*>()){
                        const auto name=field->property("field").toString();
                        if(dimensions.contains(name))field->setValue(dimensions[name].toDouble());
                    }
                    workflowArtifacts_["new_hull_unit_dialog"]=QJsonObject{{"choices",choices},{"initial",initial},
                        {"converted",converted},{"submitted",snapshot()}};
                    dialog->accept();
                });
                modelingDialog("new");
            }
        }
        else if(kind=="open_lines_on_demand"){
            openLinesWindow();
            if(session_.busy())return;
        }
        else if(kind=="update_project")session_.updateProject(command["changes"].toObject());
        else if(kind=="manufacturing_tab_check"){
            if(!workspace_||!session_.ready()||session_.busy()){finishWorkflow("Manufacturing workspace unavailable");return;}
            const bool closeOwner=command["close_owner"].toBool();
            auto* host=workspace_;
            auto* tabs=host->tabBar();
            const int ownerIndex=tabs->currentIndex();
            const int originalCount=tabs->count();
            laminateAction_->trigger();
            auto* ply=laminateDialog_.data();
            moldToolingAction_->trigger();
            auto* mold=moldToolingDialog_.data();
            workflowCase("manufacturing-tabs-linked-to-model",ply&&mold&&!ply->isWindow()&&!mold->isWindow()&&
                         ply->window()==host&&mold->window()==host&&tabs->count()==originalCount+2&&
                         tabs->tabData(ownerIndex+1).toBool()&&tabs->tabData(ownerIndex+2).toBool()&&
                         !tabs->tabIcon(ownerIndex+1).isNull()&&!tabs->tabIcon(ownerIndex+2).isNull()&&host->active()==this);
            if(ply&&mold){
                auto* rail=mold->findChild<QToolButton*>("MoldWorkflowStep1");
                if(rail)rail->click();
                laminateAction_->trigger();
                auto* pages=ply->findChild<QTabWidget*>("LaminatePages");
                auto* mode=dynamic_cast<StudioOptionButtons*>(ply->findChild<QComboBox*>("LaminateQuantityMode"));
                auto* table=ply->findChild<QTableWidget*>("LaminateStock");
                if(pages&&mode){
                    pages->setCurrentIndex(1);
                    if(auto* option=mode->option(1))option->click();
                }
                moldToolingAction_->trigger();
                workflowCase("manufacturing-existing-page-preserves-current-step",
                             tabs->count()==originalCount+2&&mold->isVisible()&&rail&&rail->isChecked());
                const int tabIndex=tabs->currentIndex();
                auto* close=tabs->tabButton(tabIndex,QTabBar::RightSide);
                if(!close)close=tabs->tabButton(tabIndex,QTabBar::LeftSide);
                if(auto* button=qobject_cast<QAbstractButton*>(close))button->click();
                workflowCase("manufacturing-close-child-keeps-owner",tabs->count()==originalCount+1&&
                             isVisible()&&!mold->isVisible(),
                             QString("tabs %1/%2, selected %3, owner visible %4, tool visible %5")
                                 .arg(tabs->count()).arg(originalCount+1).arg(tabs->currentIndex())
                                 .arg(isVisible()).arg(mold->isVisible()));
                laminateAction_->trigger();
                workflowCase("manufacturing-laminate-quantity-mode-persists",ply->isVisible()&&table&&
                             table->isVisible()&&mode&&mode->currentIndex()==1);
                if(pages)pages->setCurrentIndex(0);
                auto* plies=ply->findChild<QTableWidget*>("LaminatePlies");
                auto* add=ply->findChild<QPushButton*>("LaminateAddPly");
                if(plies&&add&&command.contains("layout_captures")){
                    const QSize originalSize=host->size();
                    QJsonArray observations;
                    for(auto entry:command["layout_captures"].toArray()){
                        const auto sample=entry.toObject();
                        host->resize(sample["width"].toInt(),sample["height"].toInt());
                        const int count=sample["rows"].toInt()-plies->rowCount();
                        for(int i=0;i<count&&add->isEnabled();++i)add->click();
                        QEventLoop settle;
                        QTimer::singleShot(300,&settle,&QEventLoop::quit);
                        settle.exec(QEventLoop::ExcludeUserInputEvents);
                        const auto file=sample["path"].toString();
                        observations.append(QJsonObject{{"width",host->width()},{"height",host->height()},
                            {"rows",plies->rowCount()},{"viewport_height",plies->viewport()->height()},
                            {"vertical_scroll",plies->verticalScrollBar()->isVisible()},
                            {"capture",file},{"saved",host->grab().save(file)}});
                    }
                    workflowArtifacts_["ply_table_layout"]=observations;
                    host->resize(originalSize);
                }
                const auto capture=command["capture"].toString();
                if(!capture.isEmpty()){
                    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                    workflowCase("manufacturing-laminate-captured",host->grab().save(capture));
                }
                moldToolingAction_->trigger();
                if(auto* first=mold->findChild<QToolButton*>("MoldWorkflowStep0"))first->click();
            }
            if(closeOwner){
                host->activate(this);
                workflowCase("manufacturing-close-owner-removes-children",close()&&tabs->count()==originalCount-1);
                finishWorkflow();return;
            }
        }
        else if(kind=="mold_tooling"){
            QList<QAction*> actions;
            for(auto* candidate:findChildren<QAction*>())
                if(candidate->property("operation")=="mold_tooling")actions.append(candidate);
            if(actions.size()!=1){
                workflowCases_.append(QJsonObject{{"name","mold-action-unavailable"},{"status","not_run"}});
                finishWorkflow();return;
            }
            if(command["observe_unavailable"].toBool())workflowCase("mold-disabled-without-model",!actions.first()->isEnabled());
            else{
                actions.first()->trigger();
                QPointer<MoldToolingDialog> dialog=moldToolingDialog_;
                auto* tilt=dialog?dialog->findChild<QDoubleSpinBox*>("MoldPullTilt"):nullptr;
                auto* flange=dialog?dialog->findChild<QDoubleSpinBox*>("MoldFlangeWidth"):nullptr;
                auto* generate=dialog?dialog->findChild<QPushButton*>("MoldGenerate"):nullptr;
                auto* save=dialog?dialog->findChild<QPushButton*>("MoldExport"):nullptr;
                auto* draft=dialog?dialog->findChild<QDoubleSpinBox*>("MoldDraftLimit"):nullptr;
                if(!tilt||!flange||!draft||!generate||!save){finishWorkflow("Mold controls unavailable");return;}
                tilt->setValue(command["tilt"].toDouble());
                flange->setValue(command["flange"].toDouble(50));
                draft->setValue(command["draft"].toDouble(3));
                for(const auto& [name,key]: {std::pair{"MoldClearance","clearance"},
                                             std::pair{"MoldThickness","thickness"},std::pair{"MoldStock","stock"}}){
                    if(auto* input=dialog->findChild<QDoubleSpinBox*>(name))input->setValue(command[key].toDouble());
                }
                workflowCase("mold-input-change-clears-export",!save->isEnabled());
                if(!generate->isEnabled()){finishWorkflow("Mold Generate disabled");return;}
                generate->click();
                auto* wait=new QTimer(this);
                const auto started=workflowTimer_.elapsed();
                connect(wait,&QTimer::timeout,this,[this,dialog,save,tilt,command,wait,started]{
                    if(workflowFinished_){wait->stop();wait->deleteLater();return;}
                    if(!dialog||workflowTimer_.elapsed()-started>20000){
                        wait->stop();wait->deleteLater();finishWorkflow("Mold preview timed out");return;
                    }
                    const auto* result=dialog->result();
                    if(!result)return;
                    wait->stop();wait->deleteLater();
                    auto observations=workflowArtifacts_["mold_tooling"].toArray();
                    QJsonObject row{{"non_modal",dialog->windowModality()==Qt::NonModal},
                        {"error",int(result->error)},{"shell_faces",result->shellFaces},{"rim_vertices",int(result->rim.size())},
                        {"flange_vertices",int(result->flange.size())},{"minimum_draft",result->minimumDraft},
                        {"low_draft",result->lowDraft},{"reverse_draft",result->reverseDraft},{"interference",result->interference},
                        {"export_ready",save->isEnabled()},{"elapsed_ms",workflowTimer_.elapsed()-started}};
                    row["back_vertices"]=int(result->back.size());
                    row["blank_vertices"]=int(result->rough.size());
                    const auto exportFile=[this](QPushButton* button,const QString& path){
                        if(!button||!button->isEnabled()||path.isEmpty())return false;
                        QTimer::singleShot(0,this,[path]{
                            if(auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog())){
                                picker->selectFile(path);
                                QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                            }
                        });
                        button->click();
                        return QFileInfo(path).size()>0;
                    };
                    if(command.contains("export"))row["exported"]=exportFile(save,command["export"].toString());
                    if(command.contains("export_blank"))row["blank_exported"]=exportFile(
                        dialog->findChild<QPushButton*>("MoldExportBlank"),command["export_blank"].toString());
                    if(command.contains("support_export")) {
                        auto* tabs=dialog->findChild<QTabWidget*>("MoldWorkflowPages");
                        auto* x=dialog->findChild<QDoubleSpinBox*>("MoldSupportX");
                        auto* base=dialog->findChild<QDoubleSpinBox*>("MoldSupportBaseZ");
                        auto* stations=dialog->findChild<QTableWidget*>("MoldSupportStations");
                        auto* button=dialog->findChild<QPushButton*>("MoldSupportExport");
                        if(!tabs||!x||!base||!stations||!button){finishWorkflow("Mold support controls unavailable");return;}
                        if(auto* step=dialog->findChild<QToolButton*>("MoldWorkflowStep1"))step->click();
                        row["support_workflow_page"]=tabs->currentIndex()==1&&x->isVisibleTo(dialog)&&!tilt->isVisibleTo(dialog);
                        row["support_stations"]=stations->rowCount();
                        row["support_station_ready"]=button->isEnabled();
                        x->setValue(100000);
                        row["support_outside_disabled"]=!button->isEnabled();
                        x->setValue(command["support_x"].toDouble());
                        const double defaultBase=base->value();
                        base->setValue(100000);
                        row["support_high_base_disabled"]=!button->isEnabled();
                        base->setValue(defaultBase);
                        row["support_x"]=x->value();
                        row["support_base"]=base->value();
                        row["support_exported"]=exportFile(button,command["support_export"].toString());
                        if(command.contains("support_capture"))row["support_captured"]=dialog->grab().save(command["support_capture"].toString());
                        tabs->setCurrentIndex(0);
                    }
                    const auto capture=command["capture"].toString();
                    if(!capture.isEmpty())row["captured"]=dialog->grab().save(capture);
                    const auto complete=[this,dialog,command,observations](const QJsonObject& finished) {
                        auto rows=observations;
                        rows.append(finished);
                        workflowArtifacts_["mold_tooling"]=rows;
                        if(command["close"].toBool()&&dialog)dialog->close();
                        startupStep("idle");
                    };
                    if(command.contains("assembly_export")){
                        auto* tabs=dialog->findChild<QTabWidget*>("MoldWorkflowPages");
                        auto* x=dialog->findChild<QDoubleSpinBox*>("MoldSupportX");
                        auto* add=dialog->findChild<QPushButton*>("MoldAssemblyInclude");
                        auto* button=dialog->findChild<QPushButton*>("MoldAssemblyExport");
                        auto* table=dialog->findChild<QTableWidget*>("MoldAssemblyStations");
                        if(!tabs||!x||!add||!table||!button){finishWorkflow("Assembly controls unavailable");return;}
                        tabs->setCurrentIndex(1);
                        x->setValue(2300.25);
                        if(add->isEnabled())add->click();
                        row["assembly_requires_two"]=!button->isEnabled();
                        int selected=0;
                        const auto choices=command["assembly_stations"].toArray();
                        for(int i=0;i<table->rowCount();++i){
                            auto* item=table->item(i,0);
                            const double position=table->item(i,1)->data(Qt::UserRole).toDouble();
                            if(std::abs(position-2300.25)<1e-6)row["assembly_added_custom"]=item->checkState()==Qt::Checked;
                            const bool wanted=std::any_of(choices.cbegin(),choices.cend(),[position](const auto& value){
                                return std::abs(position-value.toDouble())<.01;
                            });
                            item->setCheckState(wanted?Qt::Checked:Qt::Unchecked);
                            selected+=wanted;
                        }
                        row["assembly_selected"]=selected;
                        auto* ready=new QTimer(this);
                        const auto assembled=workflowTimer_.elapsed();
                        connect(ready,&QTimer::timeout,this,[this,dialog,ready,assembled,button,command,complete,row,exportFile]() mutable {
                            if(workflowFinished_){ready->stop();ready->deleteLater();return;}
                            if(dialog&&!button->isEnabled()&&workflowTimer_.elapsed()-assembled<10000)return;
                            ready->stop();ready->deleteLater();
                            const QString path=command["assembly_export"].toString();
                            row["assembly_exported"]=dialog&&exportFile(button,path);
                            const auto image=command["assembly_capture"].toString();
                            if(dialog&&!image.isEmpty())row["assembly_captured"]=dialog->grab().save(image);
                            if(dialog&&command.contains("fit_capture")){
                                const auto motion=qApp->property("studio_motion_enabled");
                                qApp->setProperty("studio_motion_enabled",false);
                                const auto restoreMotion=qScopeGuard([motion]{qApp->setProperty("studio_motion_enabled",motion);});
                                auto* tabs=dialog->findChild<QTabWidget*>("MoldAssemblyResults");
                                auto* stations=dialog->findChild<QTableWidget*>("MoldAssemblyStations");
                                auto* fit=dialog->findChild<QTableWidget*>("MoldSupportFitSides");
                                if(!tabs||!stations||!fit){finishWorkflow("Support fit controls unavailable");return;}
                                tabs->setCurrentWidget(fit->parentWidget());
                                QJsonArray fits;
                                for(int i=0;i<stations->rowCount();++i){
                                    if(stations->item(i,0)->checkState()!=Qt::Checked)continue;
                                    stations->setCurrentCell(i,1);
                                    QJsonArray sides;
                                    for(int side=0;side<fit->rowCount();++side){
                                        sides.append(QJsonObject{
                                            {"interference",QJsonArray::fromVariantList(fit->item(side,1)->data(Qt::UserRole).toList())},
                                            {"gap",QJsonArray::fromVariantList(fit->item(side,2)->data(Qt::UserRole).toList())},
                                            {"partial_coverage",fit->item(side,3)->data(Qt::UserRole).toBool()}
                                        });
                                    }
                                    const double x=stations->item(i,1)->data(Qt::UserRole).toDouble();
                                    if(std::abs(x-command["fit_station"].toDouble())<.01){
                                        fit->setCurrentCell(1,0);
                                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                                        fit->scrollToTop();
                                        row["fit_table_fully_visible"]=fit->horizontalScrollBar()->maximum()==0 &&
                                            fit->verticalScrollBar()->maximum()==0;
                                        row["fit_captured"]=dialog->grab().save(command["fit_capture"].toString());
                                    }
                                    fits.append(QJsonObject{{"station",x},{"sides",sides}});
                                }
                                row["fit"]=fits;
                                if(command.contains("contact_export"))
                                    row["contact_exported"]=exportFile(button,command["contact_export"].toString());
                            }
                            if(dialog&&command.contains("materials_export")){
                                auto* tabs=dialog->findChild<QTabWidget*>("MoldAssemblyResults");
                                auto* table=dialog->findChild<QTableWidget*>("MoldMaterialsConnectors");
                                auto* parts=dialog->findChild<QTableWidget*>("MoldMaterialsParts");
                                auto* add=dialog->findChild<QToolButton*>("MoldMaterialsAddConnector");
                                auto* saveMaterials=dialog->findChild<QPushButton*>("MoldMaterialsExport");
                                if(!tabs||!table||!parts||!add||!saveMaterials){finishWorkflow("Material controls unavailable");return;}
                                tabs->setCurrentWidget(table->parentWidget());
                                row["materials_parts"]=parts->rowCount();
                                row["materials_initially_ready"]=saveMaterials->isEnabled();
                                if(command.contains("joint_unconfigured_export")){
                                    auto* positions=dialog->findChild<QTableWidget*>("MoldJointPositions");
                                    if(!positions){finishWorkflow("Joint positions unavailable");return;}
                                    tabs->setCurrentWidget(positions->parentWidget());
                                    row["joint_unconfigured_exported"]=exportFile(button,command["joint_unconfigured_export"].toString());
                                    tabs->setCurrentWidget(table->parentWidget());
                                    row["materials_unconfigured_exported"]=exportFile(saveMaterials,command["materials_unconfigured_export"].toString());
                                }
                                const auto appendConnector=[&]{
                                    add->click();
                                    if(auto* editor=QApplication::focusWidget();editor&&table->isAncestorOf(editor)){
                                        QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                                        QApplication::sendEvent(editor,&cancel);
                                    }
                                };
                                appendConnector();
                                row["materials_incomplete_disabled"]=table->rowCount()==1&&!saveMaterials->isEnabled();
                                if(table->rowCount()!=1){finishWorkflow("Connector row was not added");return;}
                                table->item(0,0)->setText(command["connector_name"].toString());
                                table->item(0,1)->setText(command["connector_spec"].toString());
                                table->item(0,2)->setData(Qt::EditRole,-1);
                                row["materials_negative_disabled"]=!saveMaterials->isEnabled();
                                table->item(0,2)->setData(Qt::EditRole,command["connector_count"].toInt());
                                appendConnector();
                                for(auto* remove:table->findChildren<QToolButton*>("MoldMaterialsDeleteConnector"))
                                    if(remove->isVisible()&&table->visualItemRect(table->item(1,0)).contains(remove->geometry().center())){
                                        remove->click();
                                        break;
                                    }
                                row["materials_removed_draft"]=table->rowCount()==1;
                                row["materials_total"]=table->item(0,3)->data(Qt::EditRole).toDouble();
                                const auto capture=command["materials_capture"].toString();
                                if(!capture.isEmpty())row["materials_captured"]=dialog->grab().save(capture);
                                if(command.contains("joint_export")){
                                    auto* positions=dialog->findChild<QTableWidget*>("MoldJointPositions");
                                    auto* holes=dialog->findChild<QTableWidget*>("MoldJointHoles");
                                    auto* method=dialog->findChild<QLineEdit*>("MoldJointMethod");
                                    auto* addHole=dialog->findChild<QToolButton*>("MoldJointAddHole");
                                    if(!positions||!holes||!method||!addHole){finishWorkflow("Joint controls unavailable");return;}
                                    tabs->setCurrentWidget(positions->parentWidget());
                                    positions->setCurrentCell(1,0);
                                    QJsonArray joints;
                                    for(int i=0;i<positions->rowCount();++i){
                                        QJsonArray values{positions->item(i,0)->text()};
                                        for(int j=1;j<4;++j) values.append(positions->item(i,j)->data(Qt::UserRole).toDouble());
                                        joints.append(values);
                                    }
                                    row["joints"]=joints;
                                    method->setText(command["joint_method"].toString());
                                    const auto appendHole=[&]{
                                        addHole->click();
                                        if(auto* editor=QApplication::focusWidget();editor&&holes->isAncestorOf(editor)){
                                            QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                                            QApplication::sendEvent(editor,&cancel);
                                        }
                                    };
                                    appendHole();
                                    if(holes->rowCount()!=1){finishWorkflow("Hole row was not added");return;}
                                    row["joint_blank_diameter_disabled"]=!button->isEnabled()&&!saveMaterials->isEnabled();
                                    holes->item(0,3)->setData(Qt::EditRole,10.);
                                    holes->item(0,1)->setData(Qt::EditRole,7.);
                                    row["joint_outside_disabled"]=!button->isEnabled()&&!saveMaterials->isEnabled();
                                    holes->item(0,1)->setData(Qt::EditRole,2.);
                                    holes->item(0,2)->setData(Qt::EditRole,-1.);
                                    holes->item(0,3)->setData(Qt::EditRole,4.);
                                    appendHole();
                                    if(holes->rowCount()!=2){finishWorkflow("Second hole row was not added");return;}
                                    holes->item(1,3)->setData(Qt::EditRole,4.);
                                    row["joint_overlapping_disabled"]=!button->isEnabled()&&!saveMaterials->isEnabled();
                                    holes->item(1,1)->setData(Qt::EditRole,-2.);
                                    holes->item(1,2)->setData(Qt::EditRole,7.);
                                    row["joint_exported"]=exportFile(button,command["joint_export"].toString());
                                    const auto jointCapture=command["joint_capture"].toString();
                                    if(!jointCapture.isEmpty()){
                                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                                        row["joint_captured"]=dialog->grab().save(jointCapture);
                                    }
                                    tabs->setCurrentWidget(table->parentWidget());
                                }
                                row["materials_exported"]=exportFile(saveMaterials,command["materials_export"].toString());
                            }
                            complete(row);
                        });
                        ready->start(20);
                        return;
                    }
                    complete(row);
                });
                wait->start(15);return;
            }
        }
        else if(kind=="workshop_record"){
            QAction* action=nullptr;
            for(auto* candidate:findChildren<QAction*>())
                if(candidate->property("operation")=="mold_tooling"){action=candidate;break;}
            if(!action||!action->isEnabled()){finishWorkflow("Workshop entry unavailable");return;}
            action->trigger();
            QPointer<MoldToolingDialog> dialog=moldToolingDialog_;
            auto* tabs=dialog?dialog->findChild<QTabWidget*>("MoldWorkflowPages"):nullptr;
            auto* page=dialog?dialog->findChild<QWidget*>("StudioWorkshopPage"):nullptr;
            if(!tabs||!page){finishWorkflow("Workshop page unavailable");return;}
            tabs->setCurrentWidget(page);
            auto* rows=page->findChild<QTableWidget*>("WorkshopStages");
            auto* save=page->findChild<QPushButton*>("WorkshopSave");
            auto* spreadsheet=page->findChild<QPushButton*>("WorkshopExport");
            auto* binder=page->findChild<QLineEdit*>("WorkshopDrawingRevision");
            auto* number=page->findChild<QLineEdit*>("WorkshopBuildNumber");
            auto* evidence=page->findChild<QLineEdit*>("WorkshopEvidence");
            auto* date=page->findChild<QLineEdit*>("WorkshopDate");
            auto* recorder=page->findChild<QLineEdit*>("WorkshopRecorder");
            auto* actual=page->findChild<QPlainTextEdit*>("WorkshopActual");
            auto* followup=page->findChild<QPlainTextEdit*>("WorkshopFollowup");
            auto* result=page->findChild<QComboBox*>("WorkshopOutcome");
            const bool create=command["create"].toBool();
            auto* fileButton=page->findChild<QPushButton*>(create?"WorkshopNew":"WorkshopOpen");
            if(!rows||!save||!spreadsheet||!binder||!number||!evidence||!date||!recorder||
               !actual||!followup||!result||!fileButton){finishWorkflow("Workshop controls unavailable");return;}
            const auto choose=[this](QPushButton* button,const QString& path){
                if(!button->isEnabled()||path.isEmpty())return;
                QTimer::singleShot(0,this,[path]{
                    if(auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog())){
                        picker->selectFile(path);
                        QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                    }
                });
                button->click();
            };
            auto recordPath=command["record"].toString();
            const auto conflictPath=command["conflict_file"].toString();
            if(!conflictPath.isEmpty()){
                if(!QFile::copy(recordPath,conflictPath)){finishWorkflow("Cannot prepare workshop conflict fixture");return;}
                recordPath=conflictPath;
            }
            choose(fileButton,recordPath);
            const int trialRow=command["row"].toInt();
            rows->setCurrentCell(trialRow,0);
            if(create){
                binder->setText(command["revision"].toString());
                number->setText(command["number"].toString());
                evidence->setText(command["evidence"].toString());
                date->setText(command["date"].toString());
                recorder->setText(command["recorder"].toString());
                actual->setPlainText(command["actual"].toString());
                followup->setPlainText(command["followup"].toString());
                result->setCurrentIndex(command["outcome"].toInt());
                auto* timer=new QTimer(this);
                const auto started=workflowTimer_.elapsed();
                connect(timer,&QTimer::timeout,this,[this,dialog,timer,save,spreadsheet,started]{
                    if(workflowFinished_){timer->stop();timer->deleteLater();return;}
                    if(dialog&&save->isEnabled()&&workflowTimer_.elapsed()-started<5000)return;
                    timer->stop();timer->deleteLater();
                    workflowCase("workshop-autosaves-edited-record",dialog&&!save->isEnabled()&&spreadsheet->isEnabled());
                    if(dialog)dialog->close();
                    QTimer::singleShot(0,this,[this]{startupStep("idle");});
                });
                timer->start(20);return;
            }
            if(!conflictPath.isEmpty()){
                QSaveFile external(conflictPath);
                const QByteArray replacement("{\"external_test_change\":true}\n");
                if(!external.open(QIODevice::WriteOnly)||external.write(replacement)!=replacement.size()||
                   !external.commit()){finishWorkflow("Cannot replace workshop conflict fixture");return;}
                number->setText(command["number"].toString());
                save->click();
                QFile observed(conflictPath);
                workflowCase("workshop-external-change-preserved",save->isEnabled()&&!spreadsheet->isEnabled()&&
                             observed.open(QIODevice::ReadOnly)&&observed.readAll()==replacement);
                observed.close();
                auto* copy=page->findChild<QPushButton*>("WorkshopCopy");
                if(!copy){finishWorkflow("Workshop copy control unavailable");return;}
                choose(copy,command["recovered"].toString());
                workflowCase("workshop-conflicting-draft-saved-as-copy",!save->isEnabled()&&spreadsheet->isEnabled());
                dialog->close();
                QTimer::singleShot(0,this,[this]{startupStep("idle");});return;
            }
            const auto out=command["export"].toString();
            choose(spreadsheet,out);
            QJsonObject details{{"row_count",rows->rowCount()},{"number",number->text()},{"revision",binder->text()},
                {"evidence",evidence->text()},{"recorder",recorder->text()},{"date",date->text()},
                {"actual",actual->toPlainText()},{"followup",followup->toPlainText()},
                {"outcome",result->currentIndex()},{"exported",QFileInfo(out).size()>0}};
            QTimer::singleShot(240,this,[this,dialog,capture=command["capture"].toString(),details]() mutable {
                if(workflowFinished_)return;
                if(dialog&&!capture.isEmpty())details["captured"]=dialog->grab().save(capture);
                workflowArtifacts_["workshop_record"]=details;
                if(dialog)dialog->close();
                QTimer::singleShot(0,this,[this]{startupStep("idle");});
            });
            return;
        }
        else if(kind=="manufacturing_package"){
            openMoldTooling();
            QPointer<MoldToolingDialog> dialog=moldToolingDialog_;
            auto* tabs=dialog?dialog->findChild<QTabWidget*>("MoldWorkflowPages"):nullptr;
            auto* page=dialog?dialog->findChild<QWidget*>("StudioManufacturingPackagePage"):nullptr;
            if(!tabs||!page){finishWorkflow("Manufacturing package page unavailable");return;}
            tabs->setCurrentWidget(page);
            auto* files=page->findChild<QTableWidget*>("ManufacturingFiles");
            auto* revision=page->findChild<QLineEdit*>("ManufacturingRevision");
            auto* attach=page->findChild<QPushButton*>("ManufacturingAttach");
            auto* issue=page->findChild<QPushButton*>("ManufacturingIssue");
            auto* open=page->findChild<QPushButton*>("ManufacturingOpen");
            auto* check=page->findChild<QPushButton*>("ManufacturingCheck");
            if(!files||!revision||!attach||!issue||!open||!check){
                finishWorkflow("Manufacturing package controls unavailable");return;
            }
            const auto pick=[this](QPushButton* button,const QString& target){
                if(!button->isEnabled()||target.isEmpty())return;
                QTimer::singleShot(0,this,[target]{
                    if(auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog())){
                        picker->selectFile(target);
                        QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                    }
                });
                button->click();
            };
            const auto attachments=command["files"].toArray();
            if(!attachments.isEmpty()){
                workflowCase("manufacturing-missing-files-block-issue",!issue->isEnabled());
                const auto release=command["revision"].toString();
                revision->setText(release);
                for(int row=1;row<files->rowCount()&&row<=attachments.size();++row){
                    files->setCurrentCell(row,0);
                    pick(attach,attachments.at(row-1).toString());
                }
                revision->setText(release+"-different");
                workflowCase("manufacturing-workshop-revision-blocks-issue",!issue->isEnabled());
                revision->setText(release);
                const auto destination=command["destination"].toString();
                pick(issue,destination);
                const auto manifest=QDir(destination).filePath("FS26-"+release+"/fs26-manufacturing.json");
                QFile recorded(manifest);
                const auto bytes=recorded.open(QIODevice::ReadOnly)?recorded.readAll():QByteArray{};
                recorded.close();
                pick(issue,destination);
                workflowCase("manufacturing-duplicate-preserves-package",
                             !bytes.isEmpty()&&recorded.open(QIODevice::ReadOnly)&&recorded.readAll()==bytes);
            }
            const auto changedFile=command["changed_attachment"].toString();
            QFile changedAttachment(changedFile);
            qint64 originalSize=0;
            if(!changedFile.isEmpty()){
                const QByteArray alteration("\n# revision verification\n");
                originalSize=QFileInfo(changedFile).size();
                if(originalSize<=0||!changedAttachment.open(QIODevice::Append)||
                   changedAttachment.write(alteration)!=alteration.size()){
                    finishWorkflow("Cannot change temporary package attachment");return;
                }
                changedAttachment.close();
            }
            pick(open,command["manifest"].toString());
            check->click();
            QJsonArray states;
            for(int row=0;row<files->rowCount();++row)states.append(files->item(row,2)->text());
            if(!changedFile.isEmpty()&&!changedAttachment.resize(originalSize)){
                finishWorkflow("Cannot restore temporary package attachment");return;
            }
            QJsonObject info{{"states",states},{"ready",issue->isEnabled()},{"revision",revision->text()}};
            const auto capture=command["capture"].toString();
            const auto key=command["observation"].toString();
            QTimer::singleShot(240,this,[this,dialog,key,info,capture]() mutable {
                if(workflowFinished_)return;
                if(dialog&&!capture.isEmpty())info["captured"]=dialog->grab().save(capture);
                workflowArtifacts_[key]=info;
                if(dialog)dialog->close();
                QTimer::singleShot(0,this,[this]{startupStep("idle");});
            });
            return;
        }
        else if(kind=="laminate_action"){
            QList<QAction*> actions;
            for(auto* candidate:findChildren<QAction*>())
                if(candidate->property("operation")=="fiberglass_laminate")actions.append(candidate);
            if(actions.size()!=1){
                workflowCases_.append(QJsonObject{{"name","laminate_action_unavailable"},{"status","not_run"}});
                finishWorkflow();return;
            }
            if(command["observe_unavailable"].toBool()){
                workflowCase("laminate-disabled-without-model",!actions.first()->isEnabled());
            }else{
                actions.first()->trigger();
                auto* dialog=laminateDialog_.data();
                auto* grid=dialog?dialog->findChild<QTableWidget*>("LaminatePlies"):nullptr;
                auto* quantities=dialog?dialog->findChild<QTableWidget*>("LaminateMaterials"):nullptr;
                auto* waste=dialog?dialog->findChild<QDoubleSpinBox*>("LaminateWaste"):nullptr;
                auto* apply=dialog?dialog->findChild<QPushButton*>("LaminateApply"):nullptr;
                auto* add=dialog?dialog->findChild<QPushButton*>("LaminateAddPly"):nullptr;
                auto* exportButton=dialog?dialog->findChild<QPushButton*>("LaminateExport"):nullptr;
                if(!grid||!quantities||!waste||!apply||!add||!exportButton){finishWorkflow("Laminate controls unavailable");return;}
                if(command.contains("plies")){
                    add->click();
                    if(grid->rowCount()!=1){finishWorkflow("Laminate Add did not create a row");return;}
                    grid->item(0,2)->setData(Qt::EditRole,command["plies"].toInt());
                    waste->setValue(command["waste"].toDouble());
                }
                if(command.contains("region")){
                    const auto options=command["region"].toObject();
                    add->click();
                    const int index=grid->rowCount()-1;
                    grid->item(index,2)->setData(Qt::EditRole,options["count"].toInt());
                    auto* widget=dialog->findChild<QWidget*>("LaminateOutlineView");
                    auto* outline=dynamic_cast<LaminateRegionView*>(widget);
                    auto* side=dialog->findChild<QComboBox*>("LaminateRegionSide");
                    auto* angle=dialog->findChild<QDoubleSpinBox*>("LaminateRegionAngle");
                    auto* use=dialog->findChild<QPushButton*>("LaminateUseRegion");
                    auto* edit=dialog->findChild<QPushButton*>("LaminateEditRegion");
                    if(!outline||!side||!angle||!use||!edit){finishWorkflow("Laminate region controls unavailable");return;}
                    edit->click();
                    dialog->layout()->activate();
                    side->setCurrentIndex(side->findData(options["side"].toString()));
                    angle->setValue(options["angle"].toDouble());
                    for(auto point:options["outline"].toArray()){
                        const auto data=point.toArray();
                        // Test the same committed coordinates even when an intermediate point is dragged.
                        const double startY=data[1].toDouble()+(options["drag_first"].toBool()&&outline->outline().isEmpty()?.05:0);
                        const auto pos=outline->projectedPoint({data[0].toDouble(),startY});
                        QMouseEvent click(QEvent::MouseButtonPress,pos,outline->mapToGlobal(pos.toPoint()),
                                          Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(outline,&click);
                        if(startY!=data[1].toDouble()){
                            QApplication::sendEvent(outline,&click);
                            const auto target=outline->projectedPoint({data[0].toDouble(),data[1].toDouble()});
                            QMouseEvent drag(QEvent::MouseMove,target,outline->mapToGlobal(target.toPoint()),
                                             Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                            QApplication::sendEvent(outline,&drag);
                            QMouseEvent release(QEvent::MouseButtonRelease,target,outline->mapToGlobal(target.toPoint()),
                                                Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                            QApplication::sendEvent(outline,&release);
                        }
                    }
                    if(!use->isEnabled()){finishWorkflow("Laminate outline button disabled");return;}
                    use->click();
                    workflowCase("laminate-region-applied",grid->item(index,grid->columnCount()-1)->data(Qt::UserRole+1).toJsonObject().contains("outline"));
                }
                QJsonArray allValues;
                for(int row=0;row<quantities->rowCount();++row){
                    QJsonArray values;
                    for(int col=2;col<quantities->columnCount();++col)
                        values.append(QJsonValue::fromVariant(quantities->item(row,col)->data(Qt::UserRole+40)));
                    allValues.append(values);
                }
                QJsonArray values;
                if(quantities->rowCount())for(int i=2;i<quantities->columnCount();++i){
                    const auto* item=quantities->item(0,i);
                    values.append(QJsonValue::fromVariant(item->data(Qt::UserRole+40)));
                }
                auto observations=workflowArtifacts_["laminate"].toArray();
                observations.append(QJsonObject{{"rows",grid->rowCount()},{"values",values},
                    {"non_modal",dialog->windowModality()==Qt::NonModal},{"export_enabled",exportButton->isEnabled()},
                    {"waste",waste->value()},{"all_values",allValues}});
                workflowArtifacts_["laminate"]=observations;
                if(command.contains("plies")||command.contains("region")){
                    if(!apply->isEnabled()){finishWorkflow("Laminate Apply disabled");return;}
                    apply->click();
                }
                if(command.contains("export")||command.contains("drawing")){
                    const bool drawing=command.contains("drawing");
                    if(drawing)exportButton=dialog->findChild<QPushButton*>("LaminateExportDrawings");
                    if(!exportButton||!exportButton->isEnabled()){finishWorkflow("Laminate Export disabled");return;}
                    const auto path=command[drawing?"drawing":"export"].toString();
                    QTimer::singleShot(0,this,[this,path]{
                        auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog());
                        if(!picker){finishWorkflow("Laminate file picker did not open");return;}
                        picker->selectFile(path);QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                    });
                    exportButton->click();
                    workflowCase(drawing?"laminate-drawing-file":"laminate-export-file",QFileInfo(path).size()>0);
                }
                if(command["close"].toBool())dialog->close();
            }
        }
        else if(kind=="project_action"){
            QList<QAction*> actions;for(auto* action:findChildren<QAction*>())if(action->property("document_operation")=="project_settings")actions.append(action);
            if(actions.size()!=1||!actions[0]->isEnabled()){
                workflowCases_.append(QJsonObject{{"name","project_action_unavailable"},{"status","not_run"}});finishWorkflow();return;
            }
            QTimer::singleShot(0,this,[this,command]{
                auto* dialog=dynamic_cast<ProjectDialog*>(frontStudioDialog());
                if(!dialog){finishWorkflow("Project dialog did not open");return;}
                if(command["step_perpendiculars"].toBool()){
                    auto* aft=qobject_cast<QDoubleSpinBox*>(dialog->fieldEditor("aft_perpendicular"));
                    auto* fore=qobject_cast<QDoubleSpinBox*>(dialog->fieldEditor("forward_perpendicular"));
                    auto* lpp=qobject_cast<QDoubleSpinBox*>(dialog->fieldEditor("length_between_perpendiculars"));
                    if(!aft||!fore||!lpp){dialog->reject();finishWorkflow("Perpendicular editors not found");return;}
                    for(auto* tabs:dialog->findChildren<QTabWidget*>())for(int i=0;i<tabs->count();++i)
                        if(tabs->widget(i)->isAncestorOf(aft))tabs->setCurrentIndex(i);
                    dialog->setProperty("project_probe_live",true);
                    const auto click=[](QWidget* widget,const QPoint& point){
                        QMouseEvent press(QEvent::MouseButtonPress,point,widget->mapToGlobal(point),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                        QMouseEvent release(QEvent::MouseButtonRelease,point,widget->mapToGlobal(point),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(widget,&press);
                        QApplication::sendEvent(widget,&release);
                    };
                    QTimer::singleShot(30,dialog,[this,dialog,aft,fore,lpp,click]{
                        const int aftWidth=aft->width(),foreWidth=fore->width();
                        const double aftStart=aft->value(),foreStart=fore->value();
                        for(int i=0;i<4;++i){
                            for(auto* box:{aft,fore})if(auto* editor=box->findChild<QLineEdit*>())click(editor,{5,editor->height()/2});
                        }
                        QTimer::singleShot(30,dialog,[this,dialog,aft,fore,lpp,click,aftWidth,foreWidth,aftStart,foreStart]{
                            workflowCase("project-perpendicular-focus-keeps-width",aft->width()==aftWidth&&fore->width()==foreWidth&&
                                aft->value()==aftStart&&fore->value()==foreStart&&!session_.busy());
                            const auto step=[&](QDoubleSpinBox* box,QStyle::SubControl arrow){
                                QStyleOptionSpinBox option;option.initFrom(box);option.buttonSymbols=box->buttonSymbols();option.frame=box->hasFrame();
                                const auto hit=box->style()->subControlRect(QStyle::CC_SpinBox,&option,arrow,box);
                                if(hit.isValid())click(box,hit.center());
                            };
                            for(int i=0;i<3;++i)step(aft,QStyle::SC_SpinBoxUp);
                            workflowCase("project-perpendicular-stepping-accumulates-before-submit",!session_.busy()&&
                                std::abs(aft->value()-aftStart-3*aft->singleStep())<1e-8);
                            dialog->applyChanges();
                            workflowCase("project-perpendicular-arrows-enabled-during-submit",session_.busy()&&aft->isEnabled()&&fore->isEnabled());
                            step(aft,QStyle::SC_SpinBoxUp);
                            for(int i=0;i<2;++i)step(fore,QStyle::SC_SpinBoxDown);
                            workflowCase("project-perpendicular-lpp-updates-during-submit",
                                std::abs(aft->value()-aftStart-4*aft->singleStep())<1e-8&&
                                std::abs(fore->value()-foreStart+2*fore->singleStep())<1e-8&&
                                std::abs(lpp->value()-(fore->value()-aft->value()))<1e-8);
                            dialog->reject();
                        });
                    });
                    QTimer::singleShot(15000,dialog,[this,dialog]{
                        workflowCase("project-perpendicular-submit-timeout",false);dialog->QDialog::reject();
                    });
                    return;
                }
                if(command["observe_fields"].toBool()){
                    QJsonArray fields;
                    for(const auto* field:dialog->findChildren<QWidget*>()){
                        const auto key=field->property("modelField").toString();
                        if(!key.isEmpty())fields.append(key);
                    }
                    workflowArtifacts_["project_fields"]=fields;
                }
                const auto changes=command["changes"].toObject();
                bool align=false;
                workflowCase("project-no-confirm-footer",dialog->findChildren<QDialogButtonBox*>().isEmpty());
                for(auto it=changes.begin();it!=changes.end();++it){
                    QList<QWidget*> found;for(auto* field:dialog->findChildren<QWidget*>())if(field->property("modelField")==it.key())found.append(field);
                    if(found.size()!=1){workflowCases_.append(QJsonObject{{"name","project_field_unavailable"},{"status","not_run"}});dialog->reject();return;}
                    if(it.key()=="align_to_baseline"&&it.value().isBool()&&qobject_cast<QPushButton*>(found[0]))align=it.value().toBool();
                    else if(auto* box=qobject_cast<QCheckBox*>(found[0]);box&&it.value().isBool())box->setChecked(it.value().toBool());
                    else if(auto* box=qobject_cast<QLineEdit*>(found[0]);box&&it.value().isString())box->setText(it.value().toString());
                    else if(auto* box=qobject_cast<QComboBox*>(found[0]);box){
                        const int index=it.key()=="units"&&it.value().isString()
                            ?box->findData(it.value().toString()):it.value().toInt(-1);
                        if(index<0||index>=box->count()){
                            dialog->reject();finishWorkflow("Project choice is unavailable");return;
                        }
                        if(auto* row=dynamic_cast<StudioOptionButtons*>(box))row->option(index)->click();
                        else box->setCurrentIndex(index);
                    }
                    else if(auto* choice=dynamic_cast<StudioSlidingChoice*>(found[0]);choice&&it.value().isDouble()&&it.value().toDouble()==it.value().toInt(-1)&&choice->option(it.value().toInt())){
                        const int before=choice->currentIndex();
                        const auto motion=qApp->property("studio_motion_enabled");
                        qApp->setProperty("studio_motion_enabled",true);
                        const auto restoreMotion=qScopeGuard([motion]{qApp->setProperty("studio_motion_enabled",motion);});
                        choice->option(it.value().toInt())->click();
                        const auto* animation=choice->findChild<QVariantAnimation*>();
                        QJsonArray options;
                        for(auto* option:choice->findChildren<QToolButton*>(Qt::FindDirectChildrenOnly))
                            options.append(QJsonObject{{"text",option->text()},{"x",option->x()},{"y",option->y()},
                                                       {"visible",option->isVisible()},{"checked",option->isChecked()}});
                        const auto path=workflowOutput_+"/project-subdivision.png";
                        dialog->grab().save(path);
                        workflowArtifacts_["project_subdivision_choice"]=QJsonObject{
                            {"before",before},{"selected",choice->currentIndex()},{"options",options},
                            {"animation_started",animation&&animation->state()==QAbstractAnimation::Running&&
                                animation->startValue().toInt()==before&&animation->endValue().toInt()==choice->currentIndex()},
                            {"image",path}};
                    }
                    else if(auto* box=qobject_cast<QDoubleSpinBox*>(found[0]);box&&!box->isReadOnly()&&it.value().isDouble()&&it.value().toDouble()>=box->minimum()&&it.value().toDouble()<=box->maximum())box->setValue(it.value().toDouble());
                    else if(auto* box=qobject_cast<QSpinBox*>(found[0]);box&&it.value().isDouble()&&it.value().toDouble()==it.value().toInt()&&it.value().toInt()>=box->minimum()&&it.value().toInt()<=box->maximum())box->setValue(it.value().toInt());
                    else {dialog->reject();finishWorkflow("Project field is outside the safe probe adapter");return;}
                }
                if(command["observe_fields"].toBool()){
                    QJsonObject numbers;
                    QJsonObject choices;
                    for(auto* combo:dialog->findChildren<QComboBox*>())if(auto* row=dynamic_cast<StudioOptionButtons*>(combo)){
                        QJsonArray options;
                        for(int i=0;i<row->count();++i){
                            auto* button=row->option(i);
                            options.append(QJsonObject{{"text",button->text()},{"checked",button->isChecked()},{"enabled",button->isEnabled()}});
                        }
                        choices[row->property("modelField").toString()]=options;
                    }
                    workflowArtifacts_["project_option_buttons"]=choices;
                    for(const auto* field:dialog->findChildren<QDoubleSpinBox*>()){
                        const auto key=field->property("modelField").toString();
                        if(!key.isEmpty())numbers[key]=QJsonObject{{"value",field->value()},{"read_only",field->isReadOnly()},{"enabled",field->isEnabled()},{"suffix",field->suffix()}};
                    }
                    workflowArtifacts_["project_numbers"]=numbers;
                    workflowArtifacts_["project_validation"]=dialog->validationError();
                    auto states=workflowArtifacts_["project_field_states"].toArray();states.append(numbers);
                    workflowArtifacts_["project_field_states"]=states;
                    if(command["capture_dimensions"].toBool()){
                        auto* target=qobject_cast<QDoubleSpinBox*>(dialog->fieldEditor("aft_perpendicular"));
                        auto* depth=qobject_cast<QDoubleSpinBox*>(dialog->fieldEditor("moulded_depth"));
                        for(auto* tabs:dialog->findChildren<QTabWidget*>())for(int i=0;i<tabs->count();++i)
                            if(target&&tabs->widget(i)->isAncestorOf(target))tabs->setCurrentIndex(i);
                        const auto path=workflowOutput_+QString("/project-dimensions-%1.png").arg(states.size());
                        // Capture the actual page, not the outgoing page's
                        // temporary tab-transition animation overlay.
                        workflowCase("project-dimensions-image",target&&target->parentWidget()->grab().save(path));
                        if(target&&depth&&!target->isEnabled()&&!depth->isEnabled()){
                            const auto arrows=[](QDoubleSpinBox* field){
                                const int width=std::min(32,field->width());
                                return field->grab(QRect(field->width()-width,0,width,field->height())).toImage();
                            };
                            const auto reference=arrows(target);
                            auto matches=workflowArtifacts_["project_disabled_stepper_matches"].toArray();
                            matches.append(!reference.isNull()&&reference==arrows(depth));
                            workflowArtifacts_["project_disabled_stepper_matches"]=matches;
                        }
                    }
                }
                if(command["expect_invalid"].toBool()){
                    workflowCase("project-invalid-rejected",!dialog->validationError().isEmpty());dialog->reject();
                }else if(command["cancel"].toBool()){
                    // Some probes need to observe a temporary draft without writing the fixture.
                    dialog->refreshSnapshot(*session_.model());dialog->reject();
                }else if(command["observe_live"].toBool()){
                    // Let the same timer that applies actual field edits publish
                    // the result; verify that it does so while the dialog stays open.
                    dialog->setProperty("project_probe_live",true);
                    auto* poll=new QTimer(dialog);poll->setInterval(10);
                    const auto before=session_.model()->revision;
                    connect(poll,&QTimer::timeout,dialog,[this,dialog,before]{
                        if(session_.busy()||session_.model()->revision==before)return;
                        workflowCase("project-applied-with-window-open",dialog->isVisible()&&dialog->changes().isEmpty());
                        dialog->reject();
                    });
                    poll->start();
                    auto* author=qobject_cast<QLineEdit*>(dialog->fieldEditor("created_by"));
                    if(author&&changes.contains("created_by"))QMetaObject::invokeMethod(author,"editingFinished",Qt::DirectConnection);
                    QTimer::singleShot(15000,dialog,[this,dialog]{
                        workflowCase("project-applied-with-window-open",false,"Timed out waiting for a settings edit");
                        dialog->reject();
                    });
                }else{
                    if(align)qobject_cast<QPushButton*>(dialog->fieldEditor("align_to_baseline"))->click();
                    dialog->reject();
                }
            });
            actions[0]->trigger();
        }
        else if(kind=="save_action"){
            if(command.contains("save_dialog")){
              auto* timer=new QTimer(this);timer->setInterval(10);timer->setProperty("attempts",0);
              connect(timer,&QTimer::timeout,this,[this,command,timer]{
                if(workflowFinished_){timer->stop();timer->deleteLater();return;}
                auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog());
                if(!picker){const int n=timer->property("attempts").toInt()+1;timer->setProperty("attempts",n);if(n<200)return;
                    timer->stop();timer->deleteLater();finishWorkflow("Save file picker did not open: "+QString::fromUtf8(QJsonDocument(startupObservations_).toJson(QJsonDocument::Compact)));return;}
                const auto options=command["save_dialog"].toObject();
                workflowArtifacts_["save_dialog_options"]=options;
                if(!timer->property("visited").toBool()){
                    timer->setProperty("visited",true);
                    workflowCase("save-picker-only-fbm",picker->nameFilters().size()==1&&picker->nameFilters().first().contains("*.fbm")&&!picker->nameFilters().first().contains("*.ftm"));
                    workflowCase("save-picker-default-fbm",!picker->selectedFiles().isEmpty()&&QFileInfo(picker->selectedFiles().first()).suffix()=="fbm");
                    if(!options["cancel"].toBool()){
                        if(auto* focused=picker->focusWidget())focused->clearFocus();
                        const QFileInfo target(options["path"].toString());picker->setDirectory(target.absolutePath());picker->selectFile(target.fileName());return;
                    }
                }
                if(auto* buttons=picker->findChild<QDialogButtonBox*>()){
                    const auto role=options["cancel"].toBool()?QDialogButtonBox::Cancel:QDialogButtonBox::Save;
                    if(auto* button=buttons->button(role);button&&button->isEnabled()){
                        timer->stop();timer->deleteLater();button->click();
                    }
                }
              });timer->start();
            }
            QList<QAction*> found;for(auto* action:findChildren<QAction*>())if(action->property("file_operation")=="save")found.append(action);
            if(found.size()!=1||!found[0]->isEnabled()){
                workflowCases_.append(QJsonObject{{"name","save_action_unavailable"},{"status","not_run"}});finishWorkflow();return;
            }found[0]->trigger();
        }
        else if(kind=="station_drag_probe"){
            const auto model=session_.model();
            if(!model||session_.busy()){finishWorkflow("Station drag needs an idle model");return;}
            openStationEditor();
            auto* view=stationCanvas_;
            if(!view){finishWorkflow("Station editor did not open");return;}
            for(auto* canvas:views_)canvas->finishPresentation();
            const fs::ControlPoint* point=nullptr;
            const fs::Section* station=nullptr;
            int bestCount=0,row=-1;
            for(int i=0;i<stationTable_->rowCount();++i){
                const double x=stationTable_->item(i,0)->data(Qt::UserRole).toDouble();
                const auto cut=std::find_if(model->sections.cbegin(),model->sections.cend(),
                    [x](const auto& s){return s.kind==1&&s.distance==x&&!s.paths.isEmpty();});
                if(cut==model->sections.cend())continue;
                const fs::ControlPoint* outer=nullptr;
                int count=0;
                for(const auto& p:model->points){
                    if(p.locked||!p.batchMovable||std::abs(p.position.x-x)>8*std::numeric_limits<float>::epsilon()*std::max(1.,std::abs(x)))continue;
                    ++count;
                    if((!outer||p.position.y>outer->position.y)&&p.position.y>0.)outer=&p;
                }
                if(outer&&count>bestCount){bestCount=count;point=outer;station=&*cut;row=i;}
            }
            if(!point){finishWorkflow("No editable point lies on a station with a cut");return;}
            stationTable_->selectRow(row);
            view->finishPresentation();
            QApplication::setActiveWindow(stationEditor_);
            view->setFocus();
            view->panBy(QPointF(view->rect().center())-view->projectControlPoint(point->id));
            selectPoints({point->id},view);
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            const auto handle=view->projectControlPoint(point->id)-QPointF(0,36);
            const auto mouse=[&](QEvent::Type type,QPointF pos){
                QMouseEvent e(type,pos,view->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                              type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(view,&e);
            };
            setProperty("measure_drag_preview",true);
            mouse(QEvent::MouseButtonPress,handle);
            QJsonArray frames;
            for(int i=0;i<10;++i){
                const auto old=view->moveSectionPreview();
                const auto current=view->displayedControlPoint(point->id);
                QEventLoop wait;
                QElapsedTimer elapsed;
                QTimer timeout;timeout.setSingleShot(true);
                connect(&timeout,&QTimer::timeout,&wait,&QEventLoop::quit);
                std::array<quint64,4> paints{};
                for(size_t index=0;index<views_.size();++index)paints[index]=views_[index]->paintCount;
                double control=-1,contour=-1,paint=-1;
                view->onHullFrame=[&]{
                    const auto moved=view->displayedControlPoint(point->id);
                    if(control<0&&moved&&current&&moved->z!=current->z)control=elapsed.nsecsElapsed()/1e6;
                    if(control>=0&&view->moveSectionPreview()&&view->moveSectionPreview()!=old){
                        contour=elapsed.nsecsElapsed()/1e6;
                        paint=view->lastPaintMs;
                        wait.quit();
                    }
                };
                elapsed.start();
                mouse(QEvent::MouseMove,handle-QPointF(0,10+2*i));
                timeout.start(3500);
                wait.exec();
                view->onHullFrame={};
                int mainPaints=0;
                for(size_t index=0;index<views_.size();++index)mainPaints+=int(views_[index]->paintCount-paints[index]);
                frames.append(QJsonObject{{"control_ms",control},{"cut_ms",contour},{"paint_ms",paint},
                    {"main_paints",mainPaints},{"geometry",property("drag_geometry_timings").toJsonObject()}});
                if(contour<0)break;
            }
            const auto changed=view->displayedControlPoint(point->id);
            const auto finalCut=view->moveSectionPreview();
            const bool contourChanged=finalCut&&finalCut->size()==1&&(*finalCut)[0].index==station->index&&
                !(*finalCut)[0].paths.isEmpty()&&
                !std::equal((*finalCut)[0].paths.cbegin(),(*finalCut)[0].paths.cend(),station->paths.cbegin(),station->paths.cend(),
                    [](const auto& a,const auto& b){
                        return std::equal(a.cbegin(),a.cend(),b.cbegin(),b.cend(),[](auto p,auto q){
                            return p.x==q.x&&p.y==q.y&&p.z==q.z;
                        });
                    });
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(view,&escape);
            mouse(QEvent::MouseButtonRelease,handle);
            const auto restored=view->displayedControlPoint(point->id);
            setProperty("measure_drag_preview",QVariant());
            setProperty("drag_geometry_timings",QVariant());
            setProperty("station_drag_probe",QJsonObject{{"frames",frames},{"station",row+1},
                {"controls_at_station",bestCount},{"model_points",model->points.size()},{"contour_changed",contourChanged},
                {"stayed_on_plane",changed&&changed->x==point->position.x&&changed->z!=point->position.z},
                {"cancelled",restored&&restored->z==point->position.z&&session_.model()==model&&!view->moveSectionPreview()}});
            stationEditor_->close();
        }
        else if(kind=="drag_pan_probe"){
            auto* view=views_[3];view->finishPresentation();
            const auto model=session_.model();if(!model){finishWorkflow("No model to pan");return;}
            const auto origin=view->project({0,0,0});
            QJsonArray frames;bool exact=true;
            for(int n=0;n<24;++n){
                const QPointF delta(n%2?-8:8,0);const auto before=view->project({0,0,0});
                QElapsedTimer clock;QEventLoop loop;QTimer deadline;double elapsed=-1;
                view->onHullVisibleFrame=[&]{elapsed=clock.nsecsElapsed()/1e6;loop.quit();};
                const auto preparation=dragPreparationState();
                clock.start();view->panBy(delta);
                deadline.setSingleShot(true);connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);deadline.start(2000);
                if(elapsed<0)loop.exec();view->onHullVisibleFrame={};
                const auto after=view->project({0,0,0});
                exact&=elapsed>=0&&QLineF(after-before,delta).length()<.01&&!view->dragShellComparison();
                frames.append(QJsonObject{{"ms",elapsed},{"phase",preparation["phase"]}});
                // Let the delayed preparation begin during the pan replay.
                QEventLoop pacing;QTimer::singleShot(12,&pacing,&QEventLoop::quit);pacing.exec();
            }
            setProperty("drag_pan_probe",QJsonObject{{"exact",exact&&QLineF(origin,view->project({0,0,0})).length()<.01&&model==session_.model()}, {"frames",frames}});
        }
        else if(kind=="face_interaction_probe"){
            const auto model=session_.model();
            if(!model||model->faces.isEmpty()){finishWorkflow("Face interaction requires a hull");return;}
            for(auto* view:views_){
                view->finishPresentation();view->setAnimationsEnabled(false);
                view->selectDisplayMode("wireframe");view->setControlNetVisible(true);view->fit();
            }
            setSelectionKind(HullEntity::Face);
            const auto send=[](HullView* view,QEvent::Type type,QPointF p,Qt::MouseButton button,Qt::MouseButtons buttons){
                QMouseEvent event(type,p,view->mapToGlobal(p.toPoint()),button,buttons,Qt::NoModifier);
                QApplication::sendEvent(view,&event);
            };
            const auto& middle=model->faces.at(model->faces.size()/2);
            const auto anchor=model->point(middle.points.front())->position;
            QJsonObject results;
            for(const auto& mode:{QStringLiteral("inspect_faces"),QStringLiteral("fill"),QStringLiteral("wireframe")}){
                auto* view=views_.back();view->selectDisplayMode(mode);selectEntities(HullEntity::Face,{middle.id});
                view->fit();const QPointF center=view->rect().center();
                view->panBy(center-view->project(anchor));view->zoomAt(center,18.);
                view->repaint();
                const auto origin=view->project(anchor);
                const auto fills=view->overlayEvidence()["fill_renders"].toInt();
                send(view,QEvent::MouseButtonPress,center,Qt::RightButton,Qt::RightButton);
                QJsonArray times;bool exact=true;
                for(int i=1;i<=12;++i){
                    const QPointF delta(i*11.,i*4.);
                    const auto count=view->paintCount;
                    QElapsedTimer elapsed;elapsed.start();
                    send(view,QEvent::MouseMove,center+delta,Qt::NoButton,Qt::RightButton);view->repaint();
                    times.append(elapsed.nsecsElapsed()/1e6);
                    exact&=count!=view->paintCount&&QLineF(view->project(anchor),origin+delta).length()<1e-6;
                }
                send(view,QEvent::MouseButtonRelease,center+QPointF(132,48),Qt::RightButton,Qt::NoButton);
                results[mode]=QJsonObject{{"frames",times},{"exact",exact&&view->selectedEntities()==QSet<fs::EntityId>{middle.id}},
                    {"fill_renders",view->overlayEvidence()["fill_renders"].toInt()-fills}};
            }
            QSet<fs::EntityId> faces,points;
            for(const auto& face:model->faces)if(face.id%3!=0){
                faces.insert(face.id);
                for(const auto id:face.points){const auto* p=model->point(id);if(p&&!p->locked&&p->batchMovable)points.insert(id);}
            }
            if(points.size()<2){finishWorkflow("No movable face selection");return;}
            for(auto* canvas:views_)canvas->selectDisplayMode("wireframe");
            selectEntities(HullEntity::Face,faces);
            auto* perspective=views_.back();
            perspective->fit();
            perspective->repaint();
            const QPointF orbitStart=perspective->rect().center();
            send(perspective,QEvent::MouseButtonPress,orbitStart,Qt::MiddleButton,Qt::MiddleButton);
            QJsonArray orbitTimes,orbitStages;
            bool orbitExact=true;
            auto previous=perspective->project(anchor);
            perspective->measureDragPaint=true;
            for(int i=1;i<=12;++i){
                const auto count=perspective->paintCount;
                QElapsedTimer elapsed;elapsed.start();
                send(perspective,QEvent::MouseMove,orbitStart+QPointF(i*8,i*3),Qt::NoButton,Qt::MiddleButton);
                perspective->repaint();
                orbitTimes.append(elapsed.nsecsElapsed()/1e6);
                auto stages=perspective->dragPaintTimings;
                stages.insert("paint_ms",perspective->lastPaintMs);
                orbitStages.append(stages);
                const auto next=perspective->project(anchor);
                orbitExact&=count!=perspective->paintCount&&next!=previous&&perspective->selectedEntities()==faces;
                previous=next;
            }
            send(perspective,QEvent::MouseButtonRelease,orbitStart+QPointF(96,36),Qt::MiddleButton,Qt::NoButton);
            perspective->measureDragPaint=false;
            results["wireframe_orbit"]=QJsonObject{{"frames",orbitTimes},{"stages",orbitStages},
                {"selected_faces",faces.size()},{"exact",orbitExact&&model==session_.model()}};
            auto* view=views_.front();
            fs::Vec3 pivot{};
            for(auto id:points){const auto p=model->point(id)->position;pivot.x+=p.x;pivot.y+=p.y;pivot.z+=p.z;}
            pivot={pivot.x/points.size(),pivot.y/points.size(),pivot.z/points.size()};
            for(const auto& mode:{QStringLiteral("wireframe_gizmo_rotate"),QStringLiteral("gizmo_move"),
                                  QStringLiteral("gizmo_rotate"),QStringLiteral("gizmo_scale")}){
                const bool wireframe=mode=="wireframe_gizmo_rotate";
                const QString operation=wireframe?QStringLiteral("gizmo_rotate"):mode;
                view->selectDisplayMode(wireframe?"wireframe":"inspect_faces");
                perspective->selectDisplayMode(wireframe?"wireframe":"fill");
                for(auto* canvas:views_)canvas->fit();
                for(auto* action:findChildren<QAction*>())if(action->property("operation")==operation)action->trigger();
                for(auto* canvas:views_)canvas->repaint();
                const auto center=view->project(pivot);
                const bool rotation=operation=="gizmo_rotate";
                const auto start=center+(rotation?QPointF(0,-57):QPointF(53,0));
                auto sample=std::find_if(model->points.cbegin(),model->points.cend(),[&](const auto& p){
                    return points.contains(p.id)&&std::abs(p.position.x-pivot.x)>.1;
                });
                if(sample==model->points.cend()){finishWorkflow("No face transform sample");return;}
                send(view,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
                QJsonArray times,details;bool exact=true;
                for(auto* canvas:views_)canvas->measureDragPaint=true;
                for(int i=1;i<=12;++i){
                    const QPointF at=rotation?center+QPointF(57*std::sin(.005*i),-57*std::cos(.005*i)):start+QPointF(i,0);
                    std::array<quint64,4> paintCounts{};
                    for(size_t v=0;v<views_.size();++v)paintCounts[v]=views_[v]->paintCount;
                    QElapsedTimer elapsed;elapsed.start();
                    send(view,QEvent::MouseMove,at,Qt::NoButton,Qt::LeftButton);
                    const double input=elapsed.nsecsElapsed()/1e6;
                    QJsonArray paints;
                    for(size_t v=0;v<views_.size();++v){
                        auto* canvas=views_[v];
                        if(canvas->paintCount==paintCounts[v])canvas->repaint();
                        auto stages=canvas->dragPaintTimings;
                        stages.insert("paint_ms",canvas->lastPaintMs);
                        paints.append(stages);
                    }
                    times.append(elapsed.nsecsElapsed()/1e6);
                    details.append(QJsonObject{{"input_ms",input},{"views",paints}});
                    const auto p=view->displayedControlPoint(sample->id);
                    exact&=p.has_value()&&p->x!=sample->position.x;
                    if(p)for(auto* canvas:views_){const auto q=canvas->displayedControlPoint(sample->id);exact&=q&&q->x==p->x&&q->y==p->y&&q->z==p->z;}
                    QEventLoop pacing;QTimer::singleShot(12,&pacing,&QEventLoop::quit);pacing.exec();
                }
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(view,&escape);
                for(auto* canvas:views_)canvas->measureDragPaint=false;
                const auto restored=view->displayedControlPoint(sample->id);
                results[mode]=QJsonObject{{"frames",times},{"stages",details},{"selected_faces",faces.size()},{"vertices",points.size()},
                    {"exact",exact&&restored&&restored->x==sample->position.x&&model==session_.model()}};
            }
            setProperty("face_interaction_probe",results);
        }
        else if(kind=="perspective_nudge_selection"){
            const auto before=session_.model();
            if(!before||session_.busy()){finishWorkflow("Perspective nudge requires a ready model");return;}
            const auto group=command["entity"].toString();
            const auto entity=group=="face"?HullEntity::Face:group=="edge"?HullEntity::Edge:HullEntity::Point;
            auto* view=views_.back();
            for(auto* canvas:views_)canvas->finishPresentation();
            view->setAnimationsEnabled(false);
            view->setFillVisible(false);
            view->setControlNetVisible(true);
            view->fit();
            QApplication::setActiveWindow(this);
            view->setFocus();
            const auto cameraReference=fs::Vec3{1,2,3};
            const auto originalProjection=view->project(cameraReference);
            const QPointF from=view->rect().center();
            const auto to=from+QPointF(command["orbit_x"].toDouble(),command["orbit_y"].toDouble());
            if(from!=to){
                QMouseEvent press(QEvent::MouseButtonPress,from,view->mapToGlobal(from.toPoint()),Qt::MiddleButton,Qt::MiddleButton,Qt::NoModifier);
                QMouseEvent move(QEvent::MouseMove,to,view->mapToGlobal(to.toPoint()),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease,to,view->mapToGlobal(to.toPoint()),Qt::MiddleButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(view,&press);QApplication::sendEvent(view,&move);QApplication::sendEvent(view,&release);
            }
            const bool rotated=from==to||view->project(cameraReference)!=originalProjection;
            const auto movable=[&](fs::EntityId id){
                const auto* p=before->point(id);
                return p&&!p->locked&&p->batchMovable&&p->position.y>.1;
            };
            fs::EntityId selected=0;
            QVector<fs::EntityId> points;
            if(entity==HullEntity::Point){
                for(const auto& p:before->points)if(movable(p.id)){selected=p.id;points={p.id};break;}
            }else if(entity==HullEntity::Edge){
                for(const auto& e:before->edges)if(movable(e.a)&&movable(e.b)){selected=e.id;points={e.a,e.b};break;}
            }else{
                for(const auto& f:before->faces)
                    if(!f.points.isEmpty()&&std::all_of(f.points.cbegin(),f.points.cend(),movable)){selected=f.id;points=f.points;break;}
            }
            if(!selected){finishWorkflow("No movable perspective nudge target");return;}
            setSelectionKind(entity);
            if(entity==HullEntity::Point)selectPoints({selected},view);
            else selectEntities(entity,{selected});
            QApplication::setActiveWindow(this);view->setFocus();
            view->setPointNudgeStep(.035);
            const double step=.035/(before->units=="imperial"?.3048:1.);
            const auto send=[&](QEvent::Type type,int key){
                QKeyEvent event(type,key,Qt::NoModifier);QApplication::sendEvent(view,&event);
            };
            const auto tap=[&](int key){send(QEvent::KeyPress,key);send(QEvent::KeyRelease,key);};
            const auto sample=points.front();
            const auto start=before->point(sample)->position;
            const auto measure=[&]{
                const auto p=view->displayedControlPoint(sample).value_or(start);
                return fs::Vec3{p.x-start.x,p.y-start.y,p.z-start.z};
            };
            const auto close=[](fs::Vec3 a,fs::Vec3 b){return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z)<1e-7;};
            const auto pixelDelta=[&](fs::Vec3 d){return view->project({start.x+d.x,start.y+d.y,start.z+d.z})-view->project(start);};
            const int horizontal=group=="edge"?Qt::Key_Left:Qt::Key_Right;
            const int vertical=group=="face"?Qt::Key_Down:Qt::Key_Up;
            tap(horizontal);
            const auto dx=measure();
            tap(Qt::Key_Escape);
            const bool cancelledHorizontal=close(measure(),{})&&session_.model()==before;
            tap(vertical);
            const auto dy=measure();
            tap(Qt::Key_Escape);
            const bool cancelledVertical=close(measure(),{})&&session_.model()==before;
            const auto px=pixelDelta(dx),py=pixelDelta(dy);
            const bool horizontalExact=std::abs(std::hypot(dx.x,dx.y,dx.z)-step)<1e-7&&
                std::abs(px.y())<1e-7&&px.x()*(horizontal==Qt::Key_Right?1:-1)>0;
            const bool verticalExact=std::abs(std::hypot(dy.x,dy.y,dy.z)-step)<1e-7&&
                std::abs(py.x())<1e-7&&py.y()*(vertical==Qt::Key_Down?1:-1)>0;

            send(QEvent::KeyPress,horizontal);send(QEvent::KeyPress,vertical);
            send(QEvent::KeyRelease,horizontal);send(QEvent::KeyRelease,vertical);
            const fs::Vec3 delta{dx.x+dy.x,dx.y+dy.y,dx.z+dy.z};
            bool preview=view->keyboardPointMove()&&close(delta,measure())&&session_.model()==before;
            const auto selectedPosition=[&](const fs::ControlPoint& p){
                return fs::Vec3{p.position.x+delta.x,p.position.y+delta.y,p.position.z+delta.z};
            };
            for(auto id:points)for(auto* canvas:views_){
                const auto p=canvas->displayedControlPoint(id);
                preview&=p&&close(*p,selectedPosition(*before->point(id)));
            }
            setProperty("rapid_nudge_replay",true);
            QEventLoop loop;QTimer poll;poll.setInterval(20);
            connect(&poll,&QTimer::timeout,&loop,[&]{
                if(!session_.busy()&&session_.model()!=before)loop.quit();
            });
            QTimer::singleShot(5000,&loop,&QEventLoop::quit);poll.start();loop.exec();
            setProperty("rapid_nudge_replay",false);
            const auto after=session_.model();
            bool committed=after&&after->revision==before->revision+1;
            if(committed)for(const auto& p:before->points){
                const auto* moved=after->point(p.id);
                const auto expected=points.contains(p.id)?selectedPosition(p):p.position;
                committed&=moved&&std::hypot(moved->position.x-expected.x,moved->position.y-expected.y,
                    moved->position.z-expected.z)<1e-5;
            }
            setProperty("perspective_nudge_probe",QJsonObject{
                {"entity",group},{"rotated",rotated},{"horizontal",horizontalExact},{"vertical",verticalExact},
                {"cancelled",cancelledHorizontal&&cancelledVertical},{"combined_preview",preview},
                {"single_commit",committed},{"vertices",points.size()}});
        }
        else if(kind=="rapid_nudge_selection"){
            const auto before=session_.model();
            auto* view=views_.front();
            if(!before||session_.busy()){finishWorkflow("Rapid nudge requires a ready model");return;}
            const int steps=16, interval=std::clamp(command["interval"].toInt(95),30,250), pressTime=16;
            const int stride=command["stride"].toInt();
            QSet<fs::EntityId> ids;
            int index=0;
            for(const auto& point:before->points){
                if(point.locked||!point.batchMovable)continue;
                if(stride==0&&point.position.y>0){ids.insert(point.id);break;}
                if(stride>0&&index++%stride==0)ids.insert(point.id);
            }
            if(ids.isEmpty()){finishWorkflow("No movable point for rapid nudge");return;}
            const auto id=*ids.cbegin();
            const auto initial=before->point(id)->position;
            const double step=.01/(before->units=="imperial"?.3048:1.);
            for(auto* canvas:views_)canvas->finishPresentation();
            setSelectionKind(HullEntity::Point);
            view->setControlNetVisible(true);
            view->setPointNudgeStep(.01);
            selectPoints(ids,view);
            QApplication::setActiveWindow(this);view->setFocus();
            QEventLoop run;
            QElapsedTimer clock;clock.start();
            QVector<double> lateness,painted(steps,-1.);
            int seen=0,events=0,commitsAtEnd=0;
            DragShell observedShell;
            int comparisons=0,paintedPositions=0;
            setProperty("rapid_nudge_replay",true);
            view->onHullVisibleFrame=[&]{
                const auto shell=view->dragShellComparison();
                if(shell&&shell!=observedShell)++comparisons;
                observedShell=shell;
                const auto point=view->displayedControlPoint(id);
                if(!point)return;
                const int count=std::clamp(qRound((point->x-initial.x)/step),0,steps);
                if(count>seen)++paintedPositions;
                for(;seen<count;++seen)painted[seen]=clock.nsecsElapsed()/1e6-seen*interval;
            };
            const auto key=[view](QEvent::Type type){QKeyEvent e(type,Qt::Key_Right,Qt::NoModifier);QApplication::sendEvent(view,&e);};
            QTimer input;
            input.setSingleShot(true);input.setTimerType(Qt::PreciseTimer);
            connect(&input,&QTimer::timeout,&run,[&]{
                // Keep the press/release order of the native input queue even
                // when a slow frame lets several timestamps fall due together.
                while(events<2*steps){
                    const bool release=events%2;
                    const auto at=(events/2)*interval+(release?pressTime:0);
                    const auto wait=at-clock.elapsed();
                    if(wait>0){input.start(int(wait));return;}
                    if(!release)lateness.append(clock.nsecsElapsed()/1e6-at);
                    ++events;
                    key(release?QEvent::KeyRelease:QEvent::KeyPress);
                }
            });
            input.start(0);
            QTimer poll;poll.setInterval(20);
            connect(&poll,&QTimer::timeout,&run,[&]{
                if(events!=2*steps||session_.busy()||!session_.ready())return;
                commitsAtEnd=int(session_.model()->revision-before->revision);
                if(seen==steps&&!view->keyboardPointMove()&&commitsAtEnd>0)run.quit();
            });
            poll.start();
            // The key timing ends at the rendered control net; a busy test
            // host may take longer to publish the one committed revision.
            QTimer::singleShot(steps*interval+8000,&run,&QEventLoop::quit);
            run.exec();
            setProperty("rapid_nudge_replay",false);
            view->onHullVisibleFrame={};
            const auto after=session_.model();
            bool exact=after&&after->points.size()==before->points.size()&&!session_.busy();
            if(exact)for(const auto& point:before->points){
                const auto* moved=after->point(point.id);
                const double expected=point.position.x+(ids.contains(point.id)?steps*step:0.);
                exact&=moved&&std::abs(moved->position.x-expected)<.00005&&
                    moved->position.y==point.position.y&&moved->position.z==point.position.z;
            }
            QJsonArray presses,paints;
            for(auto ms:lateness)presses.append(ms);
            for(auto ms:painted)paints.append(ms);
            setProperty("rapid_nudge_probe",QJsonObject{{"steps",steps},{"interval_ms",interval},
                {"selected",ids.size()},{"exact",exact},{"commits",commitsAtEnd},{"comparison_frames",comparisons},
                {"painted_positions",paintedPositions},
                {"key_ms",presses},{"key_to_paint_ms",paints},{"total_ms",clock.nsecsElapsed()/1e6}});
        }
        else if(kind=="batch_move_selection"){
            const auto m=session_.model();if(!m){finishWorkflow("No model to move");return;}
            QSet<fs::EntityId> ids;int index=0;for(const auto& p:m->points)if(!p.locked&&p.batchMovable&&(index++%std::max(1,command["stride"].toInt(1)))==0)ids.insert(p.id);
            const int profileCount=std::clamp(command["profile_drag"].toInt(),0,128);
            const bool single=command["single_point"].toBool();
            const bool direct=single&&command["direct_point_drag"].toBool();
            if(single){
                const auto x=(m->minimum.x+m->maximum.x)*.5;
                const auto span=m->maximum.x-m->minimum.x;
                const fs::ControlPoint* chosen=nullptr;
                for(const auto& p:m->points)
                    if(!p.locked&&p.batchMovable&&std::abs(p.position.x-x)<span*.3&&
                       (!chosen||p.position.y>chosen->position.y))chosen=&p;
                if(!chosen){finishWorkflow("No movable point within the main-view probe");return;}
                ids={chosen->id};
            }
            if(profileCount&&command["wait_drag_preparation"].toBool()){
                QEventLoop wait;QTimer poll;poll.setInterval(10);connect(&poll,&QTimer::timeout,&wait,[this,&wait]{
                    const auto phase=dragPreparationState()["phase"].toString();
                    if(phase=="ready"||phase=="unavailable")wait.quit();
                });
                if(dragPreparationState()["phase"]!="ready"){
                    QTimer::singleShot(5000,&wait,&QEventLoop::quit);poll.start();wait.exec();
                }
                if(dragPreparationState()["phase"]!="ready"){finishWorkflow("Drag preparation did not become ready");return;}
            }
            auto* view=views_[0];view->setControlNetVisible(true);view->finishPresentation();
            if(profileCount)for(auto* canvas:views_){canvas->finishPresentation();canvas->measureDragPaint=true;}
            if(direct&&view->entityAt(view->projectControlPoint(*ids.cbegin()))!=*ids.cbegin()){
                const auto center=m->point(*ids.cbegin())->position;
                double distance=std::numeric_limits<double>::infinity();
                for(const auto& p:m->points){
                    if(p.locked||!p.batchMovable)continue;
                    const auto at=view->projectControlPoint(p.id);
                    if(!view->rect().adjusted(24,24,-24,-24).contains(at.toPoint())||view->entityAt(at)!=p.id)continue;
                    if(const double d=std::abs(p.position.x-center.x)+std::abs(p.position.z-center.z);d<distance){
                        distance=d;ids={p.id};
                    }
                }
                if(!std::isfinite(distance)){finishWorkflow("No directly pickable movable point");return;}
            }
            selectPoints(ids);
            if(profileCount&&command["wait_drag_original"].toBool()){
                QEventLoop wait;QTimer poll;poll.setInterval(10);
                connect(&poll,&QTimer::timeout,&wait,[this,&wait]{
                    const auto phase=dragPreparationState()["original_phase"].toString();
                    if(phase=="ready"||phase=="unavailable")wait.quit();
                });
                if(dragPreparationState()["original_phase"]!="ready"){
                    QTimer::singleShot(6000,&wait,&QEventLoop::quit);poll.start();wait.exec();
                }
                if(dragPreparationState()["original_phase"]!="ready"){finishWorkflow("Original curve painting did not become ready");return;}
            }
            int crop=0;
            if(profileCount&&command["grab_at_fractional_origin"].toBool()){
                const auto windowX=view->mapTo(view->window(),QPoint{}).x()*view->devicePixelRatioF();
                if(std::abs(windowX-std::round(windowX))<1e-6)crop=1;
            }
            if(crop)view->grab(view->rect().adjusted(crop,0,0,0));else view->grab();
            if(profileCount)setProperty("drag_grab_raster_key",view->dragPaintTimings.value("paint_raster_key").toObject());
            if(selection_.size()<(single?1:2)){finishWorkflow("No movable selection");return;}
            if(profileCount&&command["pan_before_drag_original"].toBool())views_.back()->panBy(QPointF(37,0));
            fs::Vec3 center{};for(const auto& p:m->points)if(selection_.contains(p.id)){
                center.x+=p.position.x;center.y+=p.position.y;center.z+=p.position.z;}
            center={center.x/selection_.size(),center.y/selection_.size(),center.z/selection_.size()};
            const auto at=direct?view->projectControlPoint(*ids.cbegin()):view->project(center)+QPointF(36,0);
            const auto to=at+QPointF(14,0);
            auto mouse=[&](QEvent::Type type,QPointF pos){QMouseEvent e(type,pos,view->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view,&e);};
            mouse(QEvent::MouseButtonPress,at);
            const int samples=command["samples"].toInt();QPointF end=to;
            if(command["verify_shell"].toBool()){
                using Key=QPair<fs::EntityId,fs::EntityId>;QSet<Key> expected,focus;
                for(const auto& f:m->faces){const auto* l=m->layer(f.layer);if(!l||!l->visible||f.points.isEmpty())continue;auto a=f.points.back();for(auto b:f.points){Key k{std::min(a,b),std::max(a,b)};expected.insert(k);if(ids.contains(a)||ids.contains(b))focus.insert(k);a=b;}}
                const int comparisonSamples=profileCount?profileCount:5;
                QJsonArray ms,paintTimes,profile;bool exact=true;int knots=0;
                if(profileCount){
                    setProperty("measure_drag_preview",true);
                    setProperty("use_synchronous_drag_raster",command["synchronous_drag_raster"].toBool());
                }
                const auto tracked=*std::min_element(ids.cbegin(),ids.cend());
                for(int j=0;j<comparisonSamples;++j){const auto old=view->dragShellComparison();QEventLoop loop;QElapsedTimer t;QSet<HullView*> painted;
                    const auto previousPoint=view->displayedControlPoint(tracked);
                    double firstControl=-1,completed=-1;
                    view->onHullFrame=[&]{
                        const auto point=view->displayedControlPoint(tracked);
                        if(firstControl<0&&point&&previousPoint&&point->x!=previousPoint->x)
                            firstControl=t.nsecsElapsed()/1e6;
                    };
                    std::array<QJsonObject,4> viewPhases;
                    std::array<double,4> viewMs{};
                    for(size_t i=0;i<views_.size();++i){
                        auto* v=views_[i];v->onHullVisibleFrame=[&,v,i]{
                            const auto layer=v->dragShellComparison();
                            if(!layer||layer==old||painted.contains(v)||
                               (profileCount&&!v->dragPaintTimings.value("comparison_painted").toBool()))return;
                            painted.insert(v);viewMs[i]=v->lastPaintMs;
                            if(profileCount){viewPhases[i]=v->dragPaintTimings;viewPhases[i].insert("paint_ms",v->lastPaintMs);}
                            if(painted.size()==4){completed=t.nsecsElapsed()/1e6;loop.quit();}
                        };
                    }
                    if(!j&&profileCount)setProperty("drag_preparation_at_start",dragPreparationState());
                    const auto location=at+QPointF(10+j,0);
                    t.start();mouse(QEvent::MouseMove,location);QTimer deadline;deadline.setSingleShot(true);connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);deadline.start(12000);if(painted.size()!=4)loop.exec();ms.append(completed);
                    QJsonArray phases;double renderMs=0;
                    for(size_t i=0;i<views_.size();++i){views_[i]->onHullVisibleFrame={};renderMs+=viewMs[i];if(profileCount)phases.append(viewPhases[i]);}
                    view->onHullFrame={};
                    paintTimes.append(renderMs);auto layer=view->dragShellComparison();
                    if(!layer||painted.size()!=4){finishWorkflow("Missing full shell frame");return;}
                    if(profileCount)end=location;
                    if(profileCount)profile.append(QJsonObject{{"complete_ms",ms.at(ms.size()-1)},{"input_view_ms",firstControl},
                        {"geometry",property("drag_geometry_timings").toJsonObject()},{"views",phases}});
                    QSet<Key> found,lit;for(const auto& e:layer->edges){Key k{std::min(e.a,e.b),std::max(e.a,e.b)};found.insert(k);if(!e.context)lit.insert(k);exact&=e.after.points.size()>=2;knots=e.after.points.size();}
                    exact&=layer->fullContext&&found==expected&&lit==focus&&found.size()==layer->edges.size();
                }
                if(profileCount){
                    setProperty("measure_drag_preview",QVariant());setProperty("drag_geometry_timings",QVariant());
                    setProperty("use_synchronous_drag_raster",QVariant());
                    QJsonArray rasterMatches;
                    for(auto* v:views_){v->measureDragPaint=false;rasterMatches.append(v->verifyDragRaster());}
                    setProperty("drag_preview_profile",profile);
                    setProperty("drag_preview_raster_matches",rasterMatches);
                }
                setProperty("shell_probe",QJsonObject{{"complete",exact},{"edges",expected.size()},{"highlighted",focus.size()},{"knots_per_edge",knots},{"four_view_ms",ms},{"paint_ms",paintTimes}});
            }
            if(command["cancel_drag"].toBool()){
                const auto sample=*std::min_element(ids.cbegin(),ids.cend());const auto p=m->point(sample)->position;
                const bool hadPreview=view->dragShellComparison()&&view->displayedControlPoint(sample)&&view->displayedControlPoint(sample)->x!=p.x;
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(view,&escape);
                mouse(QEvent::MouseButtonRelease,end);
                const bool restored=std::all_of(views_.begin(),views_.end(),[&](auto* canvas){
                    const auto point=canvas->displayedControlPoint(sample);
                    return point&&point->x==p.x&&point->y==p.y&&point->z==p.z&&!canvas->dragShellComparison()&&
                        !canvas->dragSectionComparison()&&!canvas->moveSectionPreview();
                });
                setProperty("drag_cancel_probe",QJsonObject{{"had_preview",hadPreview},{"restored",restored},
                    {"unchanged",m==session_.model()&&session_.ready()&&!session_.busy()}});
                if(session_.busy()){finishWorkflow("Cancelled drag submitted a model edit");return;}
                startupStep("idle");return;
            }
            if(samples>0){QJsonArray times;
                for(int j=0;j<samples;++j){QEventLoop loop;QElapsedTimer t;QSet<HullView*> painted;double elapsed=-1;
                    for(auto* canvas:views_)canvas->onHullVisibleFrame=[&,canvas]{painted.insert(canvas);if(painted.size()==4&&elapsed<0){elapsed=t.nsecsElapsed()/1e6;loop.quit();}};
                    end=at+QPointF(5+j,0);t.start();mouse(QEvent::MouseMove,end);
                    QTimer deadline;deadline.setSingleShot(true);connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);deadline.start(3000);
                    if(elapsed<0)loop.exec();for(auto* canvas:views_)canvas->onHullVisibleFrame={};times.append(elapsed);
                    if(elapsed<0){finishWorkflow("Missing drag frame");return;}
                }setProperty("drag_samples",times);
            }else if(!profileCount)mouse(QEvent::MouseMove,to);
            session_.setProperty("batch_move_latency_probe",true);
            session_.setProperty("batch_move_load_timings",QVariant());
            if(command["reject_queued_undo"].toBool()&&(!command["immediate_undo"].toBool()||!BackendExitProbe::blockQueuedUndo(session_))){
                finishWorkflow("Cannot create the undo write failure fixture");return;
            }
            if(command["record_frame_sample"].toBool())setProperty("batch_frame_sample_id",qulonglong(*std::min_element(ids.cbegin(),ids.cend())));
            setProperty("batch_release_ns",workflowTimer_.nsecsElapsed());
            mouse(QEvent::MouseButtonRelease,end);
            if(!session_.busy()){finishWorkflow("Batch axis drag did not submit");return;}
            if(command["immediate_undo"].toBool()){
                const auto id=*ids.cbegin();const auto original=m->point(id)->position;
                if(!undo_->isEnabled()||!view->displayedControlPoint(id)||view->displayedControlPoint(id)->x==original.x){finishWorkflow("Released batch cannot be undone");return;}
                auto clock=std::make_shared<QElapsedTimer>();setProperty("history_paints",QJsonObject{});setProperty("undo_wrong_frame",false);
                for(int i=0;i<int(views_.size());++i){auto* v=views_[i];v->onHullVisibleFrame=[this,i,v,id,original,clock]{
                    auto pos=v->displayedControlPoint(id);if(!pos||pos->x!=original.x||pos->y!=original.y||pos->z!=original.z||v->dragShellComparison()||v->dragSectionComparison()||v->moveSectionPreview()){setProperty("undo_wrong_frame",true);return;}
                    auto times=property("history_paints").toJsonObject();auto k=QString::number(i);if(!times.contains(k)){times[k]=clock->nsecsElapsed()/1e6;setProperty("history_paints",times);}
                };}
                QApplication::setActiveWindow(this);view->setFocus();setProperty("history_key_start_ns",workflowTimer_.nsecsElapsed());clock->start();
                QKeyEvent key(QEvent::KeyPress,Qt::Key_Z,Qt::ControlModifier);QApplication::sendEvent(view,&key);
                QKeyEvent up(QEvent::KeyRelease,Qt::Key_Z,Qt::ControlModifier);QApplication::sendEvent(view,&up);
                if(!session_.waitingForMoveUndo()){finishWorkflow("Immediate undo was dropped");return;}
            }
        }
        else if(kind=="rejected_batch_then_undo"){
            QVector<fs::PointMove> repeated;
            if(auto model=session_.model())for(const auto& p:model->points)if(!p.locked&&p.batchMovable){
                auto moved=p.position;moved.x+=.125;repeated={{p.id,moved},{p.id,moved}};break;
            }
            if(repeated.isEmpty()||!session_.movePoints(repeated)||!session_.undo()){
                finishWorkflow("Rejected batch fixture could not submit");return;
            }
        }
        else if(kind=="unchanged_batch_then_undo"){
            QVector<fs::PointMove> unchanged;
            if(auto model=session_.model())for(const auto& p:model->points){
                if(!p.locked&&p.batchMovable)unchanged.append({p.id,p.position});
                if(unchanged.size()==2)break;
            }
            if(unchanged.size()!=2||!session_.movePoints(unchanged)||!session_.undo()){
                finishWorkflow("Unchanged batch probe could not submit");return;
            }
        }
        else if(kind=="move"){
            if(!session_.model()){finishWorkflow("No model to edit");return;}
            const fs::ControlPoint* chosen=nullptr;
            for(const auto& point:session_.model()->points)if(!point.locked&&point.batchMovable&&(!command.contains("point_id")||point.id==command["point_id"].toInt())){chosen=&point;break;}
            if(!chosen){finishWorkflow("No movable point");return;}
            auto position=chosen->position;position.x+=command["dx"].toDouble(.125);position.y+=command["dy"].toDouble();session_.movePoint(chosen->id,position);
        }
        else if(kind=="history_fill")views_.back()->setFillVisible(true);
        else if(kind=="history_key"){
            const bool redo=command["redo"].toBool();auto* action=redo?redo_:undo_;
            auto expected=session_.batchHistoryTarget(redo?"redo":"undo");
            QJsonObject sample;
            if(redo&&command["verify_prior_batch_move"].toBool()){
                sample=startupObservations_.at(startupObservations_.size()-3).toObject()["batch_frame_sample"].toObject();
                if(sample.isEmpty()||sample==startupObservations_.last().toObject()["batch_frame_sample"].toObject()){
                    finishWorkflow("Independent redo frame sample is missing or unchanged");return;
                }
                setProperty("history_wait_for_paints",true);
            }
            if(!action->isEnabled()||(!expected&&sample.isEmpty()&&command["verify_frame"].toBool(true))){finishWorkflow("Missing history shortcut or target");return;}
            auto clock=std::make_shared<QElapsedTimer>();
            if(expected||!sample.isEmpty())setProperty("history_paints",QJsonObject{});
            if(expected||!sample.isEmpty())for(int i=0;i<int(views_.size());++i){auto* view=views_[i];view->onHullVisibleFrame=[this,i,view,expected,clock,sample]{
                if(expected&&(!view->snapshot()||!view->snapshot()->sameDrawing(*expected)))return;
                if(!sample.isEmpty()){
                    const auto id=fs::EntityId(sample["id"].toDouble());const auto p=sample["p"].toArray();
                    const auto at=view->displayedControlPoint(id);
                    if(!at||at->x!=p[0].toDouble()||at->y!=p[1].toDouble()||at->z!=p[2].toDouble())return;
                }
                auto times=property("history_paints").toJsonObject();auto key=QString::number(i);
                if(!times.contains(key)){times[key]=clock->nsecsElapsed()/1e6;setProperty("history_paints",times);}
            };}
            auto* view=views_[0];QApplication::setActiveWindow(this);view->setFocus();const auto key=QKeyCombination(redo?Qt::ControlModifier|Qt::ShiftModifier:Qt::ControlModifier,Qt::Key_Z);setProperty("history_key_start_ns",workflowTimer_.nsecsElapsed());clock->start();
            QKeyEvent press(QEvent::KeyPress,key.key(),key.keyboardModifiers());QApplication::sendEvent(view,&press);
            QKeyEvent release(QEvent::KeyRelease,key.key(),key.keyboardModifiers());QApplication::sendEvent(view,&release);
            if(!session_.busy()){finishWorkflow("History shortcut did not submit");return;}
        }
        else if(kind=="undo")session_.undo();
        else if(kind=="redo")session_.redo();
        else if(kind=="discard_recovery")session_.discardRecovery();
        else if(kind=="backend_exit"){
            if(!session_.ready()||session_.busy()){finishWorkflow("Backend exit probe requires its own idle live document");return;}
            BackendExitProbe::terminate(session_);return; // Advance on the actual process error.
        }
        else if(kind=="resume_current"){
            QList<QAction*> found;for(auto* action:findChildren<QAction*>())if(action->property("file_operation")=="resume_current")found.append(action);
            if(found.size()!=1||!found[0]->isEnabled()){
                workflowCases_.append(QJsonObject{{"name","resume_current_action_unavailable"},{"status","not_run"}});finishWorkflow();return;
            }found[0]->trigger();
        }
        else if(kind=="close"){
            startupClosing_=true;
            if(command["native_system_close"].toBool()){
                // Only this explicitly launched private process is controlled.
                // Transparent, non-activating HWNDs keep the user's desktop intact.
                setProperty("studio_probe_transparent_dialogs",true);setWindowOpacity(0);
                setAttribute(Qt::WA_DontShowOnScreen,false);setAttribute(Qt::WA_ShowWithoutActivating);showNormal();
#ifdef Q_OS_WIN
                const auto hwnd=reinterpret_cast<HWND>(winId());DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
                if(pid!=GetCurrentProcessId()){finishWorkflow("Refusing another process's close HWND");return;}
                ShowWindow(hwnd,SW_SHOWNOACTIVATE);
                if(command["owner_state"]=="minimized")ShowWindow(hwnd,SW_SHOWMINNOACTIVE);
                if(command["owner_state"]=="hidden")hide();
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
#endif
            }
            if(command["visible_window"].toBool()){
                // Logical visibility exercises QApplication's real close-all route.
                // Keep both owned test windows off the user's desktop.
                setAttribute(Qt::WA_DontShowOnScreen);show();
                if(command["with_lines"].toBool()){
                    linesDialog_->setAttribute(Qt::WA_DontShowOnScreen);openLinesWindow();
                }
            }
            auto* responder=new QTimer(this);responder->setInterval(5);
            connect(responder,&QTimer::timeout,this,[this,command,responder]{
                auto* dialog=dynamic_cast<StudioQuestion*>(frontStudioDialog());
                if(!dialog)return;
                QJsonObject evidence{{"edit_in_flight",session_.busy()},{"owner_minimized",isMinimized()},{"owner_visible",isVisible()},
                    {"dialog_frame_x",dialog->frameGeometry().x()},{"dialog_frame_y",dialog->frameGeometry().y()},
                    {"dialog_frame_w",dialog->frameGeometry().width()},{"dialog_frame_h",dialog->frameGeometry().height()},
                    {"icon_key",dialog->property("studio_window_icon").toString()},
                    {"icon_name",dialog->windowIcon().name()}};
                if(auto* monitor=screen()){
                    const auto area=monitor->availableGeometry();evidence["screen_x"]=area.x();evidence["screen_y"]=area.y();evidence["screen_w"]=area.width();evidence["screen_h"]=area.height();
                }
#ifdef Q_OS_WIN
                if(command["native_system_close"].toBool()){
                    const auto owner=reinterpret_cast<HWND>(winId()),child=reinterpret_cast<HWND>(dialog->winId());
                    DWORD ownerPid=0,childPid=0;GetWindowThreadProcessId(owner,&ownerPid);GetWindowThreadProcessId(child,&childPid);
                    evidence["native_owned"]=ownerPid==GetCurrentProcessId()&&childPid==ownerPid;evidence["native_owner_iconic"]=bool(IsIconic(owner));
                    MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);RECT frame{};
                    if(GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor)&&GetWindowRect(child,&frame)){
                        evidence["native_center_dx"]=double(frame.left+frame.right-monitor.rcWork.left-monitor.rcWork.right)/2;
                        evidence["native_center_dy"]=double(frame.top+frame.bottom-monitor.rcWork.top-monitor.rcWork.bottom)/2;
                    }
                }
#endif
                int blue=0;const auto icon=dialog->iconPixmap().toImage();
                for(int y=0;y<icon.height();++y)for(int x=0;x<icon.width();++x){const auto color=icon.pixelColor(x,y);if(color.alpha()>30&&color.blue()>color.green()+15&&color.blue()>color.red()+30)++blue;}
                evidence["blue_icon_pixels"]=blue;evidence["body_icon_present"]=!icon.isNull();
                const auto* iconLabel=dialog->findChild<QLabel*>("StudioQuestionIcon");
                const auto* body=dialog->findChild<QLabel*>("StudioQuestionText");
                if(iconLabel&&body){
                    evidence["icon_body_gap"]=body->x()-(iconLabel->x()+iconLabel->width());
                    evidence["body_width"]=body->width();
                    evidence["body_height"]=body->height();
                    evidence["body_wrapped_height"]=body->heightForWidth(body->width());
                }
                QDir().mkpath(workflowOutput_+"/views");
                const auto image=workflowOutput_+"/views/unsaved-close.png";
                workflowCase("close-prompt-picture",dialog->grab().save(image));evidence["image"]=image;
                workflowArtifacts_["close_prompt"]=evidence;
                const int count=property("close_probe_prompt_count").toInt()+1;
                setProperty("close_probe_prompt_count",count);
                if(auto* discard=dialog->choice(QMessageBox::Discard))setProperty("close_probe_discard_caption",discard->text());
                if(count>1){
                    responder->stop();dialog->close();
                    finishWorkflow("Close confirmation repeated after the user chose to continue");return;
                }
                const auto decision=command["choice"].toString(command["discard"].toBool()?"discard":"cancel");
                const int choice=decision=="discard"?int(QMessageBox::Discard):decision=="save"?int(QMessageBox::Save):int(QDialog::Rejected);
                setProperty("probe_close_decision_ms",workflowTimer_.elapsed());
                setProperty("probe_close_revision",session_.model()?double(session_.model()->revision):0.);
                if(command["queued_layers"].toInt()>0&&choice!=QDialog::Rejected)new CloseDialogObserver(this);
                if(auto* button=dialog->choice(choice))button->click();
                if(choice==QDialog::Rejected){
                    responder->stop();
                    dialog->close();
                    // DefWindowProc(SC_CLOSE) can post WM_CLOSE. Do not finish
                    // the startup workflow until that close prompt was observed.
                    if(command["native_system_close"].toBool()){
                        startupClosing_=false;QTimer::singleShot(0,this,[this]{startupStep("idle");});
                    }
                }
            });
            responder->start();
            if(command["busy_edit"].toBool()){
                // Exercise the earliest possible close: the real session has accepted
                // the edit but cannot finish it until this state callback returns.
                setProperty("probe_edit_during_close",true);
                auto previous=session_.onStateChanged;
                bool requested=false;
                session_.onStateChanged=[&,previous]{
                    previous();
                    if(!requested&&session_.busy()){
                        requested=true;
                        for(int i=0;i<command["queued_layers"].toInt();++i){
                            if(!session_.layerListCommand("update_layer",{{"layer_id",double(session_.model()->layers.front().id)},
                                    {"changes",QJsonObject{{"name",QString("close-probe-%1").arg(i)}}}})){
                                finishWorkflow("Cannot queue layer edit");return;
                            }
                        }
                        close();
                        setProperty("probe_close_return_ms",workflowTimer_.elapsed()-property("probe_close_decision_ms").toLongLong());
                        setProperty("probe_main_hidden",!isVisible());setProperty("probe_main_enabled",isEnabled());
                    }
                };
                const bool accepted=command["queued_layers"].toInt()?session_.layerListCommand("update_layer",
                    {{"layer_id",double(session_.model()->layers.front().id)},{"changes",QJsonObject{{"name","close-probe-first"}}}}):session_.updateProject({{"water_density",1.027}});
                session_.onStateChanged=previous;
                if(!accepted||!requested){finishWorkflow("Close probe did not start an edit");return;}
                if(command["choice"]=="cancel")startupClosing_=false;
                return;
            }
            if(command["native_system_close"].toBool()){
#ifdef Q_OS_WIN
                SendMessageW(reinterpret_cast<HWND>(winId()),WM_SYSCOMMAND,SC_CLOSE,0);
#else
                close();
#endif
            }else close();
            const auto decision=command["choice"].toString(command["discard"].toBool()?"discard":"cancel");
            if(command["native_system_close"].toBool())return;
            if(decision!="cancel")return; // Observe aboutToQuit, never a synthetic idle completion.
            startupClosing_=false;
        }
        else if(kind=="recover"){
            QList<QAction*> found;for(auto* action:findChildren<QAction*>())if(action->property("file_operation")=="recover")found.append(action);
            if(found.size()!=1||!found[0]->isEnabled()){
                workflowCases_.append(QJsonObject{{"name","recover_action_unavailable"},{"status","not_run"}});finishWorkflow();return;
            }found[0]->trigger();
        }
        else if(kind=="recent"){
            for(auto* action:findChildren<QAction*>()){
                if(action->property("operation")=="recent_files"){action->trigger();break;}
            }
            auto* list=recentWindow_?recentWindow_->findChild<QListWidget*>("RecentModels"):nullptr;
            QListWidgetItem* target=nullptr;
            for(int i=0;list&&i<list->count();++i){
                auto* item=list->item(i);
                if(QFileInfo(item->data(Qt::UserRole).toString())==QFileInfo(path)&&item->flags().testFlag(Qt::ItemIsEnabled)){
                    target=item;
                    break;
                }
            }
            if(!target||!recentWindow_->isVisible()){
                finishWorkflow("The recent models window did not show the requested path");
                return;
            }
            const auto directoryFilters=command["directory_filters"].toArray();
            const auto galleryLanguages=command["gallery_languages"].toArray();
            const auto activate=[this,list,target,observed,directoryFilters,galleryLanguages]{
                const auto thumbnail=target->data(Qt::UserRole+1).toBool();
                list->doItemsLayout();
                const auto viewport=list->viewport()->rect();
                const int firstRow=list->visualItemRect(list->item(0)).center().y();
                int visibleFirstRow=0;
                int visibleCards=0;
                QSet<int> visibleRows;
                for(int i=0;i<list->count();++i){
                    const auto rect=list->visualItemRect(list->item(i));
                    if(!viewport.contains(rect))continue;
                    ++visibleCards;
                    const int row=rect.center().y();
                    visibleRows.insert(row);
                    if(row==firstRow)++visibleFirstRow;
                }
                QJsonObject gallery{{"file_name",target->text()},{"thumbnail",thumbnail},{"items",list->count()},
                    {"first_row_visible",visibleFirstRow},{"visible_rows",visibleRows.size()},{"visible_cards",visibleCards},
                    {"window_width",recentWindow_->width()},{"window_height",recentWindow_->height()},{"viewport_width",viewport.width()}};
                const auto path=workflowOutput_+"/recent-models.png";
                if(thumbnail&&recentWindow_->grab().save(path))workflowArtifacts_["recent_gallery_image"]=path;
                auto* tree=recentWindow_->findChild<QTreeWidget*>("RecentModelDirectories");
                gallery["card_has_format_icon"]=!qvariant_cast<QIcon>(target->data(Qt::UserRole+3)).isNull();
                QJsonArray cards;
                for(int i=0;i<list->count();++i){
                    const auto* item=list->item(i);
                    cards.append(QJsonObject{{"path",item->data(Qt::UserRole).toString()},{"title",item->text()},
                        {"has_format_icon",!qvariant_cast<QIcon>(item->data(Qt::UserRole+3)).isNull()}});
                }
                gallery["cards"]=cards;
                if(tree&&!galleryLanguages.isEmpty()){
                    const auto originalLanguage=uiLanguage();
                    QJsonObject captions;
                    for(const auto& language:galleryLanguages){
                        const auto id=language.toString();
                        if(setUiLanguage(id).isEmpty()){
                            captions[id]=QJsonObject{{"directory",tree->accessibleName()},{"file",target->text()}};
                        }
                    }
                    setUiLanguage(originalLanguage);
                    gallery["localized_captions"]=captions;
                }
                if(tree&&!directoryFilters.isEmpty()){
                    const auto directoryPath=[](QTreeWidgetItem* folder){
                        return folder->data(0,Qt::UserRole).toString();
                    };
                    const auto visibleFiles=[list]{
                        QJsonArray paths;
                        for(int row=0;row<list->count();++row){
                            const auto* item=list->item(row);
                            if(!item->isHidden())paths.append(item->data(Qt::UserRole).toString());
                        }
                        return paths;
                    };
                    QJsonArray roots;
                    for(int i=0;i<tree->topLevelItemCount();++i)roots.append(directoryPath(tree->topLevelItem(i)));
                    gallery["directory_roots"]=roots;
                    gallery["default_directory_selected"]=!tree->selectedItems().isEmpty();
                    gallery["default_files"]=visibleFiles();
                    QJsonArray filters;
                    for(const auto& request:directoryFilters){
                        const auto directory=QDir::cleanPath(QDir::fromNativeSeparators(request.toString()));
                        QTreeWidgetItem* match=nullptr;
                        int matches=0;
                        for(QTreeWidgetItemIterator folder(tree);*folder;++folder){
                            const auto folderPath=directoryPath(*folder);
                            if(!folderPath.isEmpty()&&QDir::cleanPath(folderPath)==directory){
                                match=*folder;
                                ++matches;
                            }
                        }
                        QJsonObject filter{{"matches",matches}};
                        if(match){
                            tree->setCurrentItem(match);
                            filter["parent"]=match->parent()?directoryPath(match->parent()):QString{};
                            filter["files"]=visibleFiles();
                        }
                        filters.append(filter);
                    }
                    gallery["directory_filters"]=filters;
                    const auto press=[tree](QPoint point,Qt::KeyboardModifiers modifiers){
                        auto* viewport=tree->viewport();
                        const auto global=viewport->mapToGlobal(point);
                        QMouseEvent down(QEvent::MouseButtonPress,point,global,Qt::LeftButton,Qt::LeftButton,modifiers);
                        QApplication::sendEvent(viewport,&down);
                        QMouseEvent up(QEvent::MouseButtonRelease,point,global,Qt::LeftButton,Qt::NoButton,modifiers);
                        QApplication::sendEvent(viewport,&up);
                    };
                    const auto blank=tree->viewport()->rect().bottomLeft()+QPoint(8,-4);
                    if(!tree->itemAt(blank)){
                        press(blank,Qt::NoModifier);
                        gallery["restored_files"]=visibleFiles();
                    }
                    if(tree->topLevelItemCount()>0){
                        auto* root=tree->topLevelItem(0);
                        tree->setCurrentItem(root);
                        tree->scrollToItem(root);
                        press(tree->visualItemRect(root).center(),Qt::ControlModifier);
                        gallery["ctrl_restored_files"]=visibleFiles();
                    }
                }
                setProperty("recent_gallery",gallery);
                list->setCurrentItem(target);
                list->itemActivated(target);
                if(startupObservations_.size()==observed&&!session_.busy()&&!workflowFinished_)startupStep("idle");
            };
            const auto thumbnailsReady=[list]{
                for(int i=0;i<list->count();++i){
                    const auto* item=list->item(i);
                    if(item->flags().testFlag(Qt::ItemIsEnabled)&&!item->data(Qt::UserRole+1).isValid())return false;
                }
                return true;
            };
            if(command["expect_thumbnail"].toBool()&&!thumbnailsReady()){
                connect(list,&QListWidget::itemChanged,list,[thumbnailsReady,activate]{
                    if(thumbnailsReady())activate();
                });
                QTimer::singleShot(5000,list,[this]{finishWorkflow("Recent model thumbnails did not finish loading");});
            }else activate();
            return;
        }else{finishWorkflow("Unknown startup observation command");return;}
        // A first launch, or an absent file, intentionally starts no backend.
        if(startupObservations_.size()==observed&&!session_.busy()&&!encodingDialog_&&!workflowFinished_)startupStep("idle");
    });
}
