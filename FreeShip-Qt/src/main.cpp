#include "app/main_window.h"
#include "app/document_workspace.h"
#include "app/document_launch.h"
#include "app/developer_mode.h"
#include <QMessageBox>
#include "app/studio_ui.h"
#include "app/ui_language.h"
#include "app/preferences_dialog.h"
#include "app/preferences_store.h"
#include "app/studio_caption.h"
#include "app/spreadsheet_transfer.h"
#include <QAbstractScrollArea>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStatusBar>
#include <QSpinBox>
#include <QTimer>
#include <QWheelEvent>

namespace {
QString installerLanguageHint(const QString& settingsFile) {
    QFile hint(QFileInfo(settingsFile).dir().filePath("installer-language.json"));
    if(!hint.open(QIODevice::ReadOnly))return {};
    const auto data=hint.read(1025);
    if(data.size()>1024)return {};
    return QJsonDocument::fromJson(data).object().value("language").toString();
}

class NumericWheelFilter final : public QObject {
    bool eventFilter(QObject* receiver,QEvent* event) override {
        if(event->type()!=QEvent::Wheel)return false;
        auto* widget=qobject_cast<QWidget*>(receiver);
        while(widget&&!qobject_cast<QSpinBox*>(widget)&&!qobject_cast<QDoubleSpinBox*>(widget))
            widget=widget->parentWidget();
        if(!widget)return false;

        // Route the original scroll delta to the containing view, including
        // when the wheel arrives at the spin box's internal line editor.
        const auto* wheel=static_cast<QWheelEvent*>(event);
        for(auto* parent=widget->parentWidget();parent;parent=parent->parentWidget()){
            auto* scroll=qobject_cast<QAbstractScrollArea*>(parent);
            if(!scroll)continue;
            auto* viewport=scroll->viewport();
            QWheelEvent forwarded(viewport->mapFromGlobal(wheel->globalPosition()),wheel->globalPosition(),
                wheel->pixelDelta(),wheel->angleDelta(),wheel->buttons(),wheel->modifiers(),
                wheel->phase(),wheel->inverted(),wheel->source(),wheel->pointingDevice());
            QApplication::sendEvent(viewport,&forwarded);
            event->setAccepted(forwarded.isAccepted());
            return true;
        }
        event->ignore();
        return true;
    }
};
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    spreadsheet::installClipboard();
    applyStudioToolTipPolicy();
    NumericWheelFilter numericWheelFilter;
    app.installEventFilter(&numericWheelFilter);
    QCoreApplication::setApplicationName("FreeShip_26 Qt"); // Stable settings identity.
    QApplication::setApplicationDisplayName("FreeShip 26");
    QCoreApplication::setOrganizationName("FreeShip26");
    auto arguments = app.arguments();
    const bool verifyDevelopment=arguments.removeAll("--development")>0;
    const bool verification=arguments.size()>1&&arguments[1].startsWith("--verify-");
#ifdef Q_OS_WIN
    // Widget-based probes select files through Qt controls. The native picker
    // probe opts in on the isolated desktop.
    if(verification)app.setAttribute(Qt::AA_DontUseNativeDialogs);
#endif
    QFile manifest(app.applicationDirPath()+"/build-manifest.json");
    const auto buildInfo=manifest.open(QIODevice::ReadOnly)&&manifest.size()<=1024*1024?
        QJsonDocument::fromJson(manifest.readAll()).object():QJsonObject{};
    const bool developmentInstall=buildInfo["local_installation_role"].toString().startsWith("development;");
#ifdef Q_OS_WIN
    // Installed releases must never clear or reuse development settings on a clean install.
    if(!developmentInstall&&buildInfo["settings_profile"].toString()=="installed")
        QCoreApplication::setOrganizationName("FreeShip26Installed");
#endif
    app.setProperty("freeship_development",developmentInstall||(verification&&verifyDevelopment));
    DocumentLaunch launches;
    const bool launchProbe=verification && arguments.value(1)=="--verify-document-windows";
    if(!verification || launchProbe){
        const auto result=launches.start(launchProbe?QStringList{}:arguments.mid(1));
        if(result==DocumentLaunch::Forwarded)return 0;
        if(result==DocumentLaunch::Failed){
            QMessageBox warning(QMessageBox::Warning,app.applicationDisplayName(),launches.error,QMessageBox::Ok);
            runStudioDialog(warning);
            return 1;
        }
    }
    DeveloperMode::toggle();
    QString languageIssue;
    // Resolve captions before constructing widgets. Probes never read user settings.
    QString settingsFile;
    const bool windowStartup=verification&&arguments[1]=="--verify-window-startup"&&
        (arguments.size()==3||arguments.size()==4);
    const bool firstLaunchProbe=verification&&arguments[1]=="--verify-first-launch"&&arguments.size()==3;
    if(!verification)settingsFile=PreferencesStore::defaultFilename();
    else if(firstLaunchProbe){
        settingsFile=QDir(arguments[2]).absoluteFilePath("preferences.json");
        if(settingsFile==PreferencesStore::defaultFilename())return 1;
    }
    else if(arguments.size()==4&&arguments[1]=="--verify-preferences"){
        QFile request(arguments[2]);
        if(request.open(QIODevice::ReadOnly)&&request.size()<1024*1024)
            settingsFile=QJsonDocument::fromJson(request.readAll()).object()["settings_file"].toString();
    }
    const bool firstRun=(!verification||firstLaunchProbe)&&!QFileInfo::exists(settingsFile);
    try{
        if(firstRun){
            const auto hint=installerLanguageHint(settingsFile);
            if(hint.isEmpty()||!setUiLanguage(hint).isEmpty())languageIssue=setUiLanguage("en");
        }else{
            const auto id=windowStartup&&arguments.size()==4?arguments[2]:
                settingsFile.isEmpty()?QString("zh"):PreferencesStore(settingsFile).read().value("ui_language").toString("zh");
            languageIssue=setUiLanguage(id);
        }
        if(!languageIssue.isEmpty()){
            // Missing packs cannot prevent startup or silently overwrite the user's choice.
            if(!setUiLanguage("en").isEmpty())setUiLanguage("zh");
        }
    }catch(const std::exception& e){languageIssue=QString::fromUtf8(e.what());setUiLanguage("zh");}
    QJsonObject initialPreferences;
    if(firstRun){
        // Closing the first-run chooser means the user has not accepted the
        // setup.  Leave the preferences file untouched and end the process.
        if(!chooseInitialLanguages(nullptr,&initialPreferences))return 0;
        PreferencesStore initialStore(settingsFile);
        initialStore.save(initialPreferences);
        const auto selectedLanguage=initialPreferences.value("ui_language").toString("zh");
        if(const auto error=setUiLanguage(selectedLanguage);!error.isEmpty())languageIssue=error;
    }
    // Each production window lives exactly as long as its document. A pending
    // save may temporarily hide every window without ending the event loop.
    std::unique_ptr<MainWindow> probe;
    std::unique_ptr<DocumentWorkspace> workspace;
    if(!verification || arguments.value(1)=="--verify-document-windows"||arguments.value(1)=="--verify-exchange-tabs"||
       arguments.value(1)=="--verify-startup-tabs"||arguments.value(1)=="--verify-openfoam"){
        app.setQuitOnLastWindowClosed(false);workspace=std::make_unique<DocumentWorkspace>(!verification);
    }else probe=std::make_unique<MainWindow>(nullptr,false);
    MainWindow& window=workspace ? *workspace->addDocument() : *probe;
    if(!languageIssue.isEmpty())window.statusBar()->showMessage(languageIssue);
    if(verification&&!workspace&&arguments[1]!="--verify-window-startup")window.setWindowState(Qt::WindowMaximized);
    const auto enableExternalOpen=[&]{
        launches.ready([&](const QStringList& paths){
            if(workspace->isMinimized())workspace->setWindowState(workspace->windowState() & ~Qt::WindowMinimized);
            workspace->raise();workspace->activateWindow();
            workspace->openDocuments(paths);
        });
    };
    if(arguments.size()==4 && arguments[1]=="--verify-document-windows"){
        enableExternalOpen();
        QTimer::singleShot(0,&window,[&]{window.verifyDocumentWindows(arguments[2],arguments[3]);});
    } else if (windowStartup) {
        verifyStudioWindowStartup(&window,arguments.last());
    } else if (arguments.size() == 4 && arguments[1] == "--verify-openfoam") {
        workspace->resize(1280,820);
        workspace->show();
        QTimer::singleShot(0, &window, [&] { window.verifyOpenFoam(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-workflow") {
        QTimer::singleShot(0, &window, [&] { window.verifyWorkflow(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && (arguments[1] == "--verify-editing" || arguments[1] == "--verify-point-transform")) {
        QTimer::singleShot(0, &window, [&] { window.verifyEditing(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-topology") {
        QTimer::singleShot(0, &window, [&] { window.verifyTopology(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-sections") {
        QTimer::singleShot(0, &window, [&] { window.verifySections(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-overlays") {
        QTimer::singleShot(0, &window, [&] { window.verifyOverlays(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-backgrounds") {
        QTimer::singleShot(0, &window, [&] { window.verifyBackgrounds(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-preferences") {
        QTimer::singleShot(0, &window, [&] { window.verifyPreferences(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && (arguments[1] == "--verify-model-ui" || arguments[1] == "--verify-layer-ui")) {
        window.setProperty("verify_layer_ui_only", arguments[1] == "--verify-layer-ui");
        QTimer::singleShot(0, &window, [&] { window.verifyModelUi(arguments[2], arguments[3]); });
    } else if (arguments.size()==6 && arguments[1]=="--verify-viewport-restart"){
        window.setProperty("viewport_test_settings",arguments[3]);
        window.setProperty("viewport_test_phase",arguments[4]);
        QTimer::singleShot(0,&window,[&]{window.verifyViewport(arguments[2],arguments[5]);});
    } else if (arguments.size() == 4 && arguments[1] == "--verify-viewport") {
        QTimer::singleShot(0, &window, [&] { window.verifyViewport(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-shading") {
        QTimer::singleShot(0, &window, [&] { window.verifyShading(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && (arguments[1] == "--verify-startup" || arguments[1] == "--verify-startup-tabs")) {
        QTimer::singleShot(0, &window, [&] { window.verifyStartup(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-display") {
        QTimer::singleShot(0, &window, [&] { window.verifyDisplay(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-auxiliary") {
        QTimer::singleShot(0, &window, [&] { window.verifyAuxiliary(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-hydro") {
        QTimer::singleShot(0, &window, [&] { window.verifyHydro(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-performance") {
        QTimer::singleShot(0, &window, [&] { window.verifyPerformance(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-plates") {
        QTimer::singleShot(0, &window, [&] { window.verifyPlates(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && (arguments[1] == "--verify-exchange" || arguments[1] == "--verify-exchange-tabs")) {
        QTimer::singleShot(0, &window, [&] { window.verifyExchange(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-modeling") {
        QTimer::singleShot(0, &window, [&] { window.verifyModeling(arguments[2], arguments[3]); });
    } else if (arguments.size() == 4 && arguments[1] == "--verify-advanced") {
        QTimer::singleShot(0, &window, [&] { window.verifyAdvanced(arguments[2], arguments[3]); });
    } else {
        const auto reveal=[&]{showStudioMainWindow(window.window());};
        if(firstLaunchProbe)reveal();
        else {
            window.startSession(arguments.value(1),reveal);
            for(int i=2;i<arguments.size();++i)window.openDocument(arguments[i]);
            if(!verification)enableExternalOpen();
        }
    }
    return app.exec();
}
