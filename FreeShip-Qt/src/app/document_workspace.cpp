// SPDX-License-Identifier: GPL-2.0-or-later
#include "document_workspace.h"
#include "app/studio_theme.h"
#include "main_window.h"
#include "openfoam_dialog.h"
#include "studio_caption.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDialog>
#include <QCloseEvent>
#include <QFileInfo>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionTab>
#include <QStylePainter>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#ifdef Q_OS_MACOS
#include "core/platform_process.h"
#include <QProcess>
#endif
#include <algorithm>

namespace {
// The tab bar still owns navigation, overflow and both close controls.
class DocumentTabBar final : public QTabBar {
    bool isTool(int index) const {
        return index>=0&&index<count()&&tabData(index).toBool();
    }
protected:
    void mousePressEvent(QMouseEvent* event) override {
        if(tabAt(event->position().toPoint())<0){event->ignore();return;}
        QTabBar::mousePressEvent(event);
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if(tabAt(event->position().toPoint())<0){event->ignore();return;}
        QTabBar::mouseDoubleClickEvent(event);
    }
    QSize minimumTabSizeHint(int index) const override {
        return isTool(index)?tabSizeHint(index):QTabBar::minimumTabSizeHint(index);
    }

    void paintEvent(QPaintEvent* event) override {
        bool hasChild=false;
        for(int i=0;i<count()&&!hasChild;++i)hasChild=isTool(i)&&isTabVisible(i);
        if(!hasChild){QTabBar::paintEvent(event);return;}
        QStylePainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        for(int i=0;i<count();++i){
            if(!isTabVisible(i)||isTool(i))continue;
            QStyleOptionTab model;
            initStyleOption(&model,i);
            if(!isTool(i+1)||!isTabVisible(i+1)){
                p.drawControl(QStyle::CE_TabBarTab,model);
                continue;
            }
            QList<QStyleOptionTab> segments{model};
            QRect group=model.rect;
            int last=i;
            while(isTool(last+1)&&isTabVisible(last+1)){
                QStyleOptionTab tool;
                initStyleOption(&tool,++last);
                segments.append(tool);
                group=group.united(tool.rect);
            }
            const QRectF pair=QRectF(group).adjusted(.5,2.5,-3.5,-2.5);
            if(!pair.intersects(rect()))continue;
            QPainterPath outline;
            outline.addRoundedRect(pair,6,6);
            const bool selected=currentIndex()>=i&&currentIndex()<=last;
            p.fillPath(outline,studioColor(selected?0xe6f0eb:0xdbe9e3));
            std::sort(segments.begin(),segments.end(),[](const auto& a,const auto& b){return a.rect.left()<b.rect.left();});
            p.save();
            p.setClipPath(outline);
            for(qsizetype s=0;s<segments.size();++s){
                const auto& segment=segments[s];
                const qreal left=s?segment.rect.left():pair.left();
                const qreal right=s+1<segments.size()?segments[s+1].rect.left():pair.right();
                const QRectF bounds(left,pair.top(),right-left,pair.height());
                if(segment.state.testFlag(QStyle::State_Selected))p.fillRect(bounds,studioColor(0xfafcfa));
                else if(segment.state.testFlag(QStyle::State_MouseOver))p.fillRect(bounds,studioColor(0xd7e7e0));
            }
            p.restore();
            p.setPen(QPen(studioColor(selected?0x84aa9c:0xa8c8ba),1));
            p.drawPath(outline);
            p.setPen(studioColor(0xa8c8ba));
            for(qsizetype s=0;s<segments.size();++s){
                const auto& segment=segments[s];
                if(s)p.drawLine(QPointF(segment.rect.left(),pair.top()+4),QPointF(segment.rect.left(),pair.bottom()-4));
                p.drawControl(QStyle::CE_TabBarTabLabel,segment);
            }
        }
    }
};

class DocumentTabCloseButton final : public QAbstractButton {
public:
    explicit DocumentTabCloseButton(QTabBar* parent):QAbstractButton(parent){
        setFixedSize(20,20);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover);
        setAccessibleName(uiText("关闭"));
    }
protected:
    bool event(QEvent* event) override{
        if(event->type()==QEvent::HoverEnter||event->type()==QEvent::HoverLeave)update();
        return QAbstractButton::event(event);
    }
    void paintEvent(QPaintEvent*) override{
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool pressed=isDown();
        const bool hovered=underMouse();
        const QRectF bounds(rect());
        if(hovered||pressed){
            painter.setPen(Qt::NoPen);
            painter.setBrush(studioColor(pressed?0xc5dbd2:0xd7e7e0));
            painter.drawRoundedRect(bounds.adjusted(1,1,-1,-1),4,4);
        }
        painter.setPen(QPen(studioColor(hovered||pressed?0x245b51:0x526f66),1.3,Qt::SolidLine,Qt::RoundCap));
        const auto center=bounds.center();
        painter.drawLine(center+QPointF(-3.5,-3.5),center+QPointF(3.5,3.5));
        painter.drawLine(center+QPointF(-3.5,3.5),center+QPointF(3.5,-3.5));
    }
};
}

DocumentWorkspace::DocumentWorkspace(bool persistent):tabs_(new DocumentTabBar),pages_(new QStackedWidget(this)),persistent_(persistent){
    setWindowTitle("FreeShip 26");setStudioWindowIcon(this,"brand");enableStudioMinimizeCaption(this);
    tabs_->setObjectName("DocumentTabs");tabs_->setExpanding(false);tabs_->setDrawBase(false);
    tabs_->setIconSize(QSize(22,22));
    tabs_->setElideMode(Qt::ElideMiddle);tabs_->setUsesScrollButtons(true);tabs_->setFocusPolicy(Qt::NoFocus);
    setStudioStyle(tabs_,QStringLiteral(
        "QTabBar#DocumentTabs::tab {background:transparent;color:#38574d;"
        "border:1px solid transparent;border-radius:6px;margin:2px 3px 2px 0;"
        "padding:2px 7px 2px 10px;min-height:20px;}"
        "QTabBar#DocumentTabs::tab:hover:!selected {background:#d7e7e0;color:#245b51;}"
        "QTabBar#DocumentTabs::tab:selected {background:#eff7f2;color:#17594e;border-color:#a8c8ba;}"));
    setMenuWidget(createStudioCaption(this,tabs_));setCentralWidget(pages_);setAcceptDrops(true);
    connect(tabs_,&QTabBar::currentChanged,this,[this](int i){if(i>=0&&i<pages_->count())pages_->setCurrentIndex(i);});
    connect(tabs_,&QTabBar::tabCloseRequested,this,[this](int i){
        if(auto* page=pages_->widget(i)){
            tabs_->setCurrentIndex(i);
            if(manufacturingOwners_.contains(page)&&hasPendingStudioDialog(page)){
                if(auto* picker=frontStudioDialog();picker&&page->isAncestorOf(picker))picker->raise();
                return;
            }
            const bool manufacturing=manufacturingOwners_.contains(page);
            if(page->close()&&manufacturing)detachManufacturingTool(page);
        }
    });
    for(int direction:{-1,1}){auto* shortcut=new QShortcut(direction>0?QKeySequence("Ctrl+Tab"):QKeySequence("Ctrl+Shift+Tab"),this);
        connect(shortcut,&QShortcut::activated,this,[this,direction]{const int n=tabs_->count();if(n>1)tabs_->setCurrentIndex((tabs_->currentIndex()+direction+n)%n);});}
    auto* closeTab=new QShortcut(QKeySequence("Ctrl+W"),this);
    connect(closeTab,&QShortcut::activated,this,[this]{emit tabs_->tabCloseRequested(tabs_->currentIndex());});
}
MainWindow* DocumentWorkspace::addDocument(){
    auto* doc=new MainWindow(this,persistent_);
    addDocument(doc);
    return doc;
}
void DocumentWorkspace::addDocument(MainWindow* doc){
    doc->setWindowFlags(Qt::Widget);doc->setAttribute(Qt::WA_DeleteOnClose);
    insertPage(pages_->count(),doc,{},QString{});
    connect(doc,&QWidget::windowTitleChanged,this,[this,doc]{refresh(doc);});refresh(doc);activate(doc);
}
void DocumentWorkspace::openDocuments(const QStringList& paths){
    if(paths.isEmpty())return;
    auto* doc=active();
    if(!doc){
        const auto models=documents();
        doc=models.isEmpty()?addDocument():models.first();
        activate(doc);
    }
    for(const auto& path:paths)doc->openDocument(path);
}
QAction* DocumentWorkspace::createOpenFoamCaseAction(QObject* parent){
    auto* action=new QAction(studioIcon("OpenFoamCase"),{},parent);
    action->setObjectName("StudioOpenFoamCase");
    action->setProperty("studio_opens_dialog",true);
    bindUiText(action,"text","打开 OpenFOAM 算例");
    connect(action,&QAction::triggered,this,&DocumentWorkspace::chooseOpenFoamCase);
    return action;
}
void DocumentWorkspace::chooseOpenFoamCase(){
    if(closing_)return;
    const auto lastPath=tabs_->tabToolTip(tabs_->currentIndex());
    const QFileInfo current(lastPath);
    const auto initial=lastPath.isEmpty()?QString{}:current.isDir()?current.absoluteFilePath():current.absolutePath();
    const auto folder=studioChooseDirectory(this,uiText("打开 OpenFOAM 算例"),initial);
    if(folder.isEmpty()||closing_)return;
    const auto path=QFileInfo(folder).canonicalFilePath();
    if(auto* existing=standaloneOpenFoam_.value(path)){
        tabs_->setCurrentIndex(pages_->indexOf(existing));
        return;
    }

    auto* menu=new QMenu(this);
    auto* openShip=menu->addAction(studioIcon("Open"),QString{});
    bindUiText(openShip,"text","打开模型…");
    openShip->setProperty("studio_opens_dialog",true);
    connect(openShip,&QAction::triggered,this,[this]{
        openDocuments(studioOpenFiles(this,uiText("打开船模"),{},uiText("FreeShip 船模 (*.fbm *.ftm)")));
    });
    menu->addAction(createOpenFoamCaseAction(menu));
    auto* page=new OpenFoamDialog(nullptr,this,true,menu);
    if(path.isEmpty()||!page->openCase(path)){
        delete page;
        if(auto* results=dynamic_cast<OpenFoamDialog*>(pages_->currentWidget()))results->showCaseOpenWarning();
        else if(auto* doc=active())
            doc->showStatusMessage(uiText("该目录没有可读取的 OpenFOAM 结果。"),StudioMessageRole::Warning);
        return;
    }
    standaloneOpenFoam_.insert(path,page);
    const auto name=QFileInfo(path).fileName().replace('&',"&&");
    const int index=insertPage(pages_->count(),page,studioIcon("OpenFoamCase"),"OpenFOAM · "+name);
    tabs_->setTabToolTip(index,QDir::toNativeSeparators(path));
    connect(page,&QDialog::finished,this,[this,page,path]{
        standaloneOpenFoam_.remove(path);
        removePage(page);
        if(!pages_->count()||closing_)QTimer::singleShot(0,this,[this]{
            if(!pages_->count())close();
            else if(closing_)closeNext();
        });
    });
    tabs_->setCurrentIndex(index);
}
int DocumentWorkspace::insertPage(int at,QWidget* page,const QIcon& icon,const QString& text,bool child){
    const QSignalBlocker blocker(tabs_);
    pages_->insertWidget(at,page);
    const int index=tabs_->insertTab(at,icon,text);
    if(child)tabs_->setTabData(index,true);
    const auto side=static_cast<QTabBar::ButtonPosition>(tabs_->style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition,nullptr,tabs_));
    auto* close=new DocumentTabCloseButton(tabs_);
    tabs_->setTabButton(index,side,close);
    connect(close,&QAbstractButton::clicked,this,[this,page]{
        const int i=pages_->indexOf(page);
        if(i>=0)emit tabs_->tabCloseRequested(i);
    });
    return index;
}
void DocumentWorkspace::showOpenFoam(MainWindow* owner,OpenFoamDialog* page){
    int index=pages_->indexOf(page);
    if(index<0){
        openFoamOwners_.insert(page,owner);
        index=insertPage(pages_->indexOf(owner)+1,page,studioIcon("Resistance"),"OpenFOAM",true);
        connect(page,&QDialog::finished,this,[this,page]{
            auto* owner=openFoamOwners_.take(page);
            const bool wasCurrent=pages_->currentWidget()==page;
            removePage(page);
            if(wasCurrent&&owner)activate(owner);
        });
    }
    tabs_->setCurrentIndex(index);
}
void DocumentWorkspace::showManufacturingTool(MainWindow* owner,QDialog* page,const char* icon,const char* label){
    const int ownerIndex=pages_->indexOf(owner);
    if(ownerIndex<0)return;
    int index=pages_->indexOf(page);
    if(index<0){
        index=ownerIndex+1;
        while(index<pages_->count()&&toolOwner(pages_->widget(index))==owner)++index;
        page->setWindowFlags(Qt::Widget);
        page->setAttribute(Qt::WA_DeleteOnClose,false);
        manufacturingOwners_.insert(page,owner);
        index=insertPage(index,page,studioIcon(icon),uiText(label),true);
        if(!page->property("studio_manufacturing_tab").toBool()){
            page->setProperty("studio_manufacturing_tab",true);
            bindUiRefresh(page,[this,page,label]{
                const int at=pages_->indexOf(page);
                if(at>=0)tabs_->setTabText(at,uiText(label));
            });
            connect(page,&QDialog::finished,this,[this,page]{detachManufacturingTool(page);});
        }
    }
    tabs_->setCurrentIndex(index);
    pages_->setCurrentWidget(page);
}
void DocumentWorkspace::detachManufacturingTool(QWidget* page){
    auto* owner=manufacturingOwners_.take(page);
    if(!owner)return;
    removePage(page);
    page->setParent(owner,Qt::Widget);
    // Reparenting resets Qt's explicit visibility state. Keep the retained tool
    // hidden when the owner page is shown again.
    page->hide();
    activate(owner);
}
void DocumentWorkspace::refresh(MainWindow* doc){
    const int i=pages_->indexOf(doc);if(i<0)return;
    const auto path=doc->documentDisplayPath();
    auto name=path.isEmpty()?QString::fromUtf8(uiText("未命名船模")):QFileInfo(path).fileName();
    const bool fbm=name.size()>4&&name.endsWith(QStringLiteral(".fbm"),Qt::CaseInsensitive);
    if(fbm)name.chop(4);
    static const QIcon fbmIcon=studioFormatWindowIcon("FBM");
    name.replace('&',"&&");
    tabs_->setTabText(i,doc->session_.modified()?name+" *":name);
    tabs_->setTabIcon(i,fbm?fbmIcon:QIcon{});
    tabs_->setTabToolTip(i,QDir::toNativeSeparators(path));
}
MainWindow* DocumentWorkspace::toolOwner(QWidget* page) const{
    if(auto* tool=dynamic_cast<OpenFoamDialog*>(page))return openFoamOwners_.value(tool);
    return manufacturingOwners_.value(page);
}
MainWindow* DocumentWorkspace::active() const{
    auto* page=pages_->currentWidget();
    if(auto* owner=toolOwner(page))return owner;
    return dynamic_cast<MainWindow*>(page);
}
QList<MainWindow*> DocumentWorkspace::documents() const{
    QList<MainWindow*> docs;
    for(int i=0;i<pages_->count();++i)
        if(auto* doc=dynamic_cast<MainWindow*>(pages_->widget(i)))docs.append(doc);
    return docs;
}
void DocumentWorkspace::activate(MainWindow* doc){
    const int i=pages_->indexOf(doc);
    if(i>=0){tabs_->setCurrentIndex(i);pages_->setCurrentWidget(doc);}
}
void DocumentWorkspace::removePage(QWidget* page){
    const int i=pages_->indexOf(page);if(i<0)return;
    const QSignalBlocker blocker(tabs_);
    pages_->removeWidget(page);
    tabs_->removeTab(i);
    if(tabs_->currentIndex()>=0)pages_->setCurrentIndex(tabs_->currentIndex());
}
void DocumentWorkspace::accepted(MainWindow* doc){
    if(pages_->indexOf(doc)<0)return;
    for(auto* page:openFoamOwners_.keys(doc)){
        openFoamOwners_.remove(page);
        removePage(page);
        // Transfer the hidden page back to its model before the model's
        // deferred deletion so its session lifetime remains explicit.
        page->setParent(doc,Qt::Widget);
    }
    for(auto* page:manufacturingOwners_.keys(doc)){
        manufacturingOwners_.remove(page);
        removePage(page);
        page->setParent(doc,Qt::Widget);
    }
    removePage(doc);
    if(!pages_->count()||closing_)QTimer::singleShot(0,this,[this]{if(!pages_->count())close();else if(closing_)closeNext();});
}
void DocumentWorkspace::cancelled(){closing_=false;
#ifdef Q_OS_MACOS
    setProperty("fs26_macos_update_report",QVariant{});
#endif
#ifdef Q_OS_LINUX
    setProperty("fs26_restart_after_close",false);
#endif
}
void DocumentWorkspace::closeNext(){
    auto* doc=active();
    if(!doc){
        const auto models=documents();
        if(!models.isEmpty()){
            doc=models.first();
            activate(doc);
        }
    }
    if(doc){
        const bool dismissingDialog=hasPendingStudioDialog(doc);
        if(!doc->close()&&!dismissingDialog&&doc->documentExit_==MainWindow::DocumentExit::None&&!doc->calculationExitPending_&&!doc->closeApproved_)cancelled();
    }else if(auto* page=pages_->currentWidget())page->close();
}
void DocumentWorkspace::closeEvent(QCloseEvent* event){
    if(!pages_->count()){
        event->accept();
#ifdef Q_OS_LINUX
        if(persistent_&&property("fs26_restart_after_close").toBool()){qApp->exit(75);return;}
#endif
#ifdef Q_OS_MACOS
        const auto report=property("fs26_macos_update_report").toString();
        if(persistent_&&!report.isEmpty()){
            setProperty("fs26_macos_update_report",QVariant{});
            if(!QProcess::startDetached(fs::platform::siblingExecutable("FreeShipUpdater"),
                {"--install","--parent",QString::number(QCoreApplication::applicationPid()),"--report",report})){
                event->ignore();closing_=false;
                auto* doc=addDocument();doc->startSession();doc->showError(uiText("无法启动更新程序"));return;
            }
        }
#endif
        if(persistent_)qApp->quit();
        return;
    }
    event->ignore();
    if(!closing_){closing_=true;closeNext();}
}
void DocumentWorkspace::dragEnterEvent(QDragEnterEvent* e){if(active())active()->dragEnterEvent(e);}
void DocumentWorkspace::dropEvent(QDropEvent* e){if(active())active()->dropEvent(e);}
