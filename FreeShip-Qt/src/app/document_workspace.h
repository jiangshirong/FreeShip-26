// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QMainWindow>
#include <QHash>
#include <QPointer>
#include <QList>
class QAction;
class QDialog;
class MainWindow;
class OpenFoamDialog;
class QStackedWidget;
class QTabBar;

class DocumentWorkspace final : public QMainWindow {
public:
    explicit DocumentWorkspace(bool persistent);
    MainWindow* addDocument();
    void addDocument(MainWindow* doc);
    MainWindow* active() const;
    void activate(MainWindow* doc);
    void openDocuments(const QStringList& paths);
    QAction* createOpenFoamCaseAction(QObject* parent);
    void showOpenFoam(MainWindow* owner, OpenFoamDialog* page);
    void showManufacturingTool(MainWindow* owner, QDialog* page, const char* icon, const char* label);
    void accepted(MainWindow* doc);
    void cancelled();
    QList<MainWindow*> documents() const;
    QTabBar* tabBar() const {return tabs_;}
protected:
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
private:
    void chooseOpenFoamCase();
    void closeNext();
    void refresh(MainWindow* doc);
    MainWindow* toolOwner(QWidget* page) const;
    void detachManufacturingTool(QWidget* page);
    int insertPage(int at, QWidget* page, const QIcon& icon, const QString& text, bool child=false);
    void removePage(QWidget* page);
    QTabBar* tabs_;
    QStackedWidget* pages_;
    QHash<OpenFoamDialog*,MainWindow*> openFoamOwners_;
    QHash<QWidget*,MainWindow*> manufacturingOwners_;
    QHash<QString,OpenFoamDialog*> standaloneOpenFoam_;
    bool persistent_, closing_=false;
};
