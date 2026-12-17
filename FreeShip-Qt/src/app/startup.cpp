#include "app/ui_language.h"
// SPDX-License-Identifier: GPL-2.0-or-later
#include "main_window.h"
#include "document_workspace.h"
#include "studio_ui.h"
#include "recovery_dialog.h"
#include "fbm_encoding_dialog.h"
#include "document/preview_image.h"
#include <algorithm>
#include <utility>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QHash>
#include <QMimeData>
#include "view.h"
#include <QUrl>
#include <QAction>
#include <QFileInfo>
#include <QBuffer>
#include <QFile>
#include <QFutureWatcher>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPromise>
#include <QScreen>
#include <QSet>
#include <QSplitter>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
namespace {
constexpr int recentDirectoryRole=Qt::UserRole+2;
constexpr int recentFormatIconRole=Qt::UserRole+3;

class RecentDirectoriesTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;

protected:
    void mousePressEvent(QMouseEvent* event) override {
        const auto* item=itemAt(event->position().toPoint());
        if(event->button()==Qt::LeftButton&&(!item||
           (event->modifiers().testFlag(Qt::ControlModifier)&&item->isSelected()))){
            setCurrentItem(nullptr);
            event->accept();
            return;
        }
        QTreeWidget::mousePressEvent(event);
    }
};

class RecentModelCardDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
        const auto icon=qvariant_cast<QIcon>(index.data(recentFormatIconRole));
        if(icon.isNull()){
            QStyledItemDelegate::paint(painter,option,index);
            return;
        }
        QStyleOptionViewItem card(option);
        initStyleOption(&card,index);
        const auto* style=card.widget?card.widget->style():QApplication::style();
        const auto titleRect=style->subElementRect(QStyle::SE_ItemViewItemText,&card,card.widget);
        const bool enabled=card.state.testFlag(QStyle::State_Enabled);
        const bool selected=card.state.testFlag(QStyle::State_Selected);
        const auto textRole=selected?QPalette::HighlightedText:QPalette::Text;
        const auto group=!enabled?QPalette::Disabled:card.state.testFlag(QStyle::State_Active)?QPalette::Active:QPalette::Inactive;
        const auto ink=card.palette.color(group,textRole);
        // Leave the caption in the native layout, then draw the format icon and text as one centered group.
        card.palette.setColor(QPalette::Text,Qt::transparent);
        card.palette.setColor(QPalette::HighlightedText,Qt::transparent);
        style->drawControl(QStyle::CE_ItemViewItem,&card,painter,card.widget);
        painter->save();
        painter->setClipRect(card.rect,Qt::IntersectClip);
        painter->setFont(card.font);
        painter->setPen(ink);
        constexpr int iconSize=21,gap=5,inset=4;
        const auto metrics=painter->fontMetrics();
        const auto title=metrics.elidedText(card.text,card.textElideMode,
            qMax(0,card.rect.width()-2*inset-iconSize-gap));
        const int textWidth=metrics.horizontalAdvance(title);
        const QRect row(card.rect.center().x()-(iconSize+gap+textWidth)/2,titleRect.y(),
                        iconSize+gap+textWidth,titleRect.height());
        const QRect iconRect(row.left(),row.center().y()-iconSize/2,iconSize,iconSize);
        const auto textRect=QStyle::visualRect(card.direction,row,row.adjusted(iconSize+gap,0,0,0));
        icon.paint(painter,QStyle::visualRect(card.direction,row,iconRect),Qt::AlignCenter,
                   !enabled?QIcon::Disabled:selected?QIcon::Selected:QIcon::Normal);
        const int baseline=row.center().y()+(metrics.ascent()-metrics.descent()+1)/2;
        painter->drawText(QPoint(textRect.left(),baseline),title);
        painter->restore();
    }
};

QString recentDirectoryKey(const QString& directory){
#ifdef Q_OS_WIN
    return directory.toCaseFolded();
#else
    return directory;
#endif
}

QTreeWidgetItem* addRecentDirectory(const QString& directory,QTreeWidgetItem* parent,
                                    QHash<QString,QTreeWidgetItem*>& folders,const QIcon& icon){
    // Keep each Windows volume or UNC share together as a root folder.
    qsizetype rootEnd=directory.indexOf('/');
#ifdef Q_OS_WIN
    if(directory.startsWith("//")){
        const auto serverEnd=directory.indexOf('/',2);
        if(serverEnd>=0)rootEnd=directory.indexOf('/',serverEnd+1);
    }
#endif
    for(qsizetype start=0,end=rootEnd;end>=0;start=end+1,end=directory.indexOf('/',start)){
        const auto path=directory.left(end+1);
        const auto key=recentDirectoryKey(path);
        auto* folder=folders.value(key);
        if(!folder){
            const auto name=start==0?QDir::toNativeSeparators(path):directory.mid(start,end-start);
            folder=new QTreeWidgetItem(parent,{name});
            folder->setIcon(0,icon);
            folder->setData(0,Qt::UserRole,path);
            folder->setToolTip(0,"<qt>"+QDir::toNativeSeparators(path).toHtmlEscaped()+"</qt>");
            folders.insert(key,folder);
        }
        parent=folder;
    }
    return parent;
}

void compactRecentFolderBranches(QTreeWidgetItem* parent,const QSet<QTreeWidgetItem*>& modelFolders){
    for(int row=0;row<parent->childCount();++row){
        auto* folder=parent->child(row);
        while(folder->childCount()==1&&!modelFolders.contains(folder)){
            auto* child=folder->takeChild(0);
            delete parent->takeChild(row);
            parent->insertChild(row,child);
            folder=child;
        }
        compactRecentFolderBranches(folder,modelFolders);
    }
}

QImage recentThumbnail(const QString& path){
    if(QFileInfo(path).suffix().compare("fbm",Qt::CaseInsensitive)!=0)return {};
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return {};
    // The preview precedes the control mesh. Bound reads even for large models.
    const auto jpeg=fs::document::previewJpegFromFbmPrefix(file.read(4*1024*1024));
    if(jpeg.isEmpty())return {};
    QBuffer buffer;
    buffer.setData(jpeg);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer,"JPEG");
    const auto size=reader.size();
    if(size.isEmpty()||qint64(size.width())*size.height()>4*1024*1024)return {};
    reader.setScaledSize(size.scaled(400,300,Qt::KeepAspectRatio));
    return reader.read();
}

QStringList droppedModels(const QMimeData* mime){
    QStringList paths;
    for(const auto& url:mime->urls()){
        if(!url.isLocalFile())continue;
        const QFileInfo file(url.toLocalFile());const auto ext=file.suffix().toLower();
        if((ext=="fbm"||ext=="ftm") && file.isFile())paths.append(file.absoluteFilePath());
    }
    return paths;
}
}
QList<MainWindow*> MainWindow::documentWindows(){
    QList<MainWindow*> windows;
    for(auto* w:QApplication::topLevelWidgets()){
        if(auto* host=dynamic_cast<DocumentWorkspace*>(w))windows.append(host->documents());
        else if(auto* doc=dynamic_cast<MainWindow*>(w);doc&&!doc->documentClosed_)windows.append(doc);
    }
    return windows;
}
MainWindow* MainWindow::windowForFile(const QString& path) const {
    const QFileInfo target(path);
    for(auto* w:documentWindows()){
        const auto scanning=w->encodingDialog_?w->encodingDialog_->property("fbm_path").toString():QString{};
        for(const auto& p:{w->session_.sourcePath(),w->session_.pendingFilePath(),scanning})
            if(!p.isEmpty()&&QFileInfo(p)==target)return w;
    }
    return nullptr;
}
void MainWindow::activateDocument(){
    if(suspendedExitUi_)return;
    if(workspace_){workspace_->activate(this);return;}
    setWindowState(windowState() & ~Qt::WindowMinimized);raise();activateWindow();
}
MainWindow* MainWindow::destinationWindow(){
    if(!session_.model()&&!session_.busy()&&!documentClosed_&&!suspendedExitUi_)return this;
    if(workspace_)return workspace_->addDocument();
    auto* w=new MainWindow(nullptr,persistentWindow_);w->setAttribute(Qt::WA_DeleteOnClose);
    if(testAttribute(Qt::WA_DontShowOnScreen))w->setAttribute(Qt::WA_DontShowOnScreen);
    if(isMaximized())w->showMaximized();else{w->resize(size());w->show();}
    return w;
}
void MainWindow::openDocument(const QString& path){
    if(path.isEmpty())return;
    if(auto* w=windowForFile(path)){
        w->activateDocument();
        if(w->encodingDialog_&&w->encodingDialog_->isVisible()&&
           QFileInfo(w->encodingDialog_->property("fbm_path").toString())==QFileInfo(path)){
            w->encodingDialog_->raise();
            w->encodingDialog_->activateWindow();
        }
        return;
    }
    if(encodingDialog_){
        if(!deferredModelOpens_.contains(path))deferredModelOpens_.append(path);
        return;
    }
    if(QFileInfo(path).suffix().compare("fbm",Qt::CaseInsensitive)!=0){
        destinationWindow()->openModel(path);
        return;
    }
    const auto remembered=fileHistory_?fileHistory_->read().encodingFor(path):QString{};
    if(!remembered.isEmpty()){
        destinationWindow()->session_.load(path,remembered);
        return;
    }

    auto* dialog=new FbmEncodingDialog(path,this);
    encodingDialog_=dialog;
    updateDocumentTitle();
    dialog->onScanned=[this,dialog,path]{
        QPointer<MainWindow> owner=this;
        QPointer<FbmEncodingDialog> guard=dialog;
        auto encoding=dialog->automaticEncoding();
        if(!documentClosed_&&encoding.isEmpty()&&runStudioDialog(*dialog)==QDialog::Accepted&&guard)
            encoding=guard->encoding();
        if(!owner||!guard)return;
        const auto version=guard->version();
        encodingDialog_.clear();
        guard->deleteLater();
        if(documentClosed_)return;
        if(!encoding.isEmpty()){
            if(auto* already=windowForFile(path))already->activateDocument();
            else destinationWindow()->session_.load(path,encoding,&version);
        }
        updateDocumentTitle();
        const auto paths=std::exchange(deferredModelOpens_,{});
        if(!paths.isEmpty())QTimer::singleShot(0,this,[owner,paths]{
            for(const auto& path:paths){
                if(!owner||owner->documentClosed_)break;
                owner->openDocument(path);
            }
        });
    };
}
void MainWindow::dragEnterEvent(QDragEnterEvent* e){
    if(e->possibleActions().testFlag(Qt::CopyAction)&&!droppedModels(e->mimeData()).isEmpty()){e->setDropAction(Qt::CopyAction);e->accept();}else e->ignore();
}
void MainWindow::dropEvent(QDropEvent* e){
    const auto paths=droppedModels(e->mimeData());
    if(!e->possibleActions().testFlag(Qt::CopyAction)||paths.isEmpty()){e->ignore();return;}
    e->setDropAction(Qt::CopyAction);e->accept();for(const auto& path:paths)openDocument(path);
}
void MainWindow::acceptDocumentClose(QCloseEvent* event){
    documentClosed_=true;linesDialog_->close();event->accept();
    if(workspace_){workspace_->accepted(this);return;}
    if(persistentWindow_ && documentWindows().isEmpty())qApp->quit();
}
void MainWindow::installWindowMenu(QMenu* file){
    auto* menu=file->addMenu(uiText("窗口"));menu->setObjectName("DocumentWindows");
    bindUiText(menu,"title","窗口");
    connect(menu,&QMenu::aboutToShow,this,[this,menu]{
        menu->clear();auto docs=documentWindows();
        std::sort(docs.begin(),docs.end(),[](auto* a,auto* b){return a->windowTitle()<b->windowTitle();});
        for(auto* w:docs){auto title=w->windowTitle();auto* action=menu->addAction(title.replace('&',"&&"));
            action->setCheckable(true);action->setChecked(w==this);action->setEnabled(!w->suspendedExitUi_);
            connect(action,&QAction::triggered,w,&MainWindow::activateDocument);}
    });
}
void MainWindow::openRecentFiles(){
    if(recentWindow_&&recentWindow_->isVisible()){
        recentWindow_->raise();
        recentWindow_->activateWindow();
        return;
    }
    auto* dialog=new QDialog(this);
    recentWindow_=dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("RecentModelsWindow");
    dialog->setWindowTitle(uiText("最近打开"));
    setStudioWindowIcon(dialog,"History");
    auto* layout=new QVBoxLayout(dialog);
    const auto state=fileHistory_?fileHistory_->read():RecentFiles{};
    if(state.paths.isEmpty()){
        auto* empty=new QLabel(uiText("暂无最近打开的文件"),dialog);
        empty->setAlignment(Qt::AlignCenter);
        layout->addWidget(empty);
        dialog->resize(500,220);
        showStudioDialog(*dialog);
        return;
    }
    auto* splitter=new QSplitter(Qt::Horizontal,dialog);
    splitter->setChildrenCollapsible(false);
    auto* tree=new RecentDirectoriesTree(splitter);
    tree->setObjectName("RecentModelDirectories");
    bindUiText(tree,"accessibleName","目录");
    tree->setHeaderHidden(true);
    tree->setUniformRowHeights(true);
    tree->setMinimumWidth(136);
    tree->setIndentation(17);
    tree->setTextElideMode(Qt::ElideMiddle);
    applyStudioScrollbars(tree);
    const auto folderIcon=studioIcon("OpenFile");
    const auto fbmIcon=studioFormatWindowIcon("FBM");
    QHash<QString,QTreeWidgetItem*> folders;
    QSet<QTreeWidgetItem*> modelFolders;
    auto* list=new QListWidget(splitter);
    list->setObjectName("RecentModels");
    list->setAccessibleName(uiText("最近打开"));
    list->setViewMode(QListView::IconMode);
    list->setMovement(QListView::Static);
    list->setResizeMode(QListView::Adjust);
    list->setUniformItemSizes(true);
    list->setItemDelegate(new RecentModelCardDelegate(list));
    list->setIconSize(QSize(200,150));
    const QSize cardSize(228,188);
    list->setGridSize(cardSize);
    list->setTextElideMode(Qt::ElideMiddle);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    splitter->setStretchFactor(0,0);
    splitter->setStretchFactor(1,1);
    layout->addWidget(splitter);
    // Leave room for four columns, four rows, and the list's margins.
    constexpr int sidebarWidth=200;
    const QSize preferred(cardSize.width()*4+80+sidebarWidth+splitter->handleWidth(),cardSize.height()*4+40);
    const auto* screen=this->screen();
    dialog->resize(screen?preferred.boundedTo(screen->availableGeometry().size()-QSize(32,48)):preferred);
    QPixmap emptyPreview(400,300);
    emptyPreview.fill(list->palette().color(QPalette::AlternateBase));
    {
        QPainter painter(&emptyPreview);
        folderIcon.paint(&painter,QRect(164,114,72,72));
    }
    const QIcon placeholder(emptyPreview);
    for(const auto& path:state.paths){
        const QFileInfo file(path);
        auto directory=QDir::cleanPath(file.absolutePath());
        if(!directory.endsWith('/'))directory+='/';
        modelFolders.insert(addRecentDirectory(directory,tree->invisibleRootItem(),folders,folderIcon));
        const bool fbm=file.suffix().compare("fbm",Qt::CaseInsensitive)==0;
        auto name=file.fileName();
        if(fbm)name.chop(4);
        auto* item=new QListWidgetItem(placeholder,name,list);
        if(fbm)item->setData(recentFormatIconRole,fbmIcon);
        item->setData(Qt::UserRole,path);
        item->setData(recentDirectoryRole,recentDirectoryKey(directory));
        item->setSizeHint(QSize(214,176));
        item->setToolTip("<qt>"+path.toHtmlEscaped()+"</qt>");
        if(!file.isFile()){
            item->setFlags(item->flags()&~Qt::ItemIsEnabled);
            continue;
        }
        auto* watcher=new QFutureWatcher<QImage>(list);
        QPromise<QImage> preview;
        watcher->setFuture(preview.future());
        connect(watcher,&QFutureWatcher<QImage>::finished,list,[watcher,item]{
            const auto image=watcher->result();
            if(!image.isNull()){
                item->setIcon(QIcon(QPixmap::fromImage(image)));
            }
            item->setData(Qt::UserRole+1,!image.isNull());
            watcher->deleteLater();
        });
        QThreadPool::globalInstance()->start([path,preview=std::move(preview)]()mutable{
            preview.start();
            preview.addResult(recentThumbnail(path));
            preview.finish();
        });
    }
    folders.clear();
    for(int row=0;row<tree->topLevelItemCount();++row)
        compactRecentFolderBranches(tree->topLevelItem(row),modelFolders);
    tree->sortItems(0,Qt::AscendingOrder);
    tree->expandAll();
    list->setFocus();
    connect(tree,&QTreeWidget::itemSelectionChanged,dialog,[tree,list]{
        const auto selected=tree->selectedItems();
        const auto* folder=selected.isEmpty()?nullptr:selected.first();
        const auto directory=folder?recentDirectoryKey(folder->data(0,Qt::UserRole).toString()):QString{};
        list->clearSelection();
        list->setCurrentRow(-1);
        for(int row=0;row<list->count();++row){
            auto* item=list->item(row);
            item->setHidden(!item->data(recentDirectoryRole).toString().startsWith(directory));
        }
        list->scrollToTop();
    });
    const auto open=[this,dialog](QListWidgetItem* item){
        if(!dialog->isVisible()||!item||!item->flags().testFlag(Qt::ItemIsEnabled))return;
        const auto path=item->data(Qt::UserRole).toString();
        dialog->accept();
        openDocument(path);
    };
    connect(list,&QListWidget::itemClicked,dialog,open);
    connect(list,&QListWidget::itemActivated,dialog,open);
    splitter->setSizes({sidebarWidth,preferred.width()-sidebarWidth});
    showStudioDialog(*dialog);
}
void MainWindow::rememberFile(const QString& path){
    if(!fileHistory_||path.isEmpty())return;
    const auto model=session_.model();
    if(!fileHistory_->remember(path,model?model->textEncoding:QString{}))
        showStatusMessage(uiText("船模已打开或保存，但未能更新最近文件记录。"),StudioMessageRole::Warning);
}
void MainWindow::startSession(const QString& explicitFile,const std::function<void()>& reveal){
    bool revealed=false;
    const auto revealFor=[&](const QString& path){
        if(!reveal||revealed)return;
        documentPathHint_=path;
        updateDocumentTitle();
        revealed=true;
        reveal();
        documentPathHint_.clear();
    };
    if(!explicitFile.isEmpty()){
        revealFor(QFileInfo(explicitFile).absoluteFilePath());
        openDocument(explicitFile);
        return;
    }
    const auto history=fileHistory_?fileHistory_->read():RecentFiles{};
    const auto path=history.last;
    const auto restore=QFileInfo(path).isFile();
    if(!fs::recoveryEntries(session_.recoveryRoot()).isEmpty()){
        revealFor(restore?path:QString{});
        if(showRecoveries()){updateDocumentTitle();return;}
    }
    revealFor(restore?path:QString{});
    if(path.isEmpty())return;
    if(!restore){
        fileHistory_->stopRestore(path);
        showStartupRestoreWarning(QString::fromUtf8(uiText("找不到上次打开的船模，请从“打开模型”重新选择："))+"\n"+path);return;
    }
    restoringFile_=path;session_.load(path,history.lastEncoding.isEmpty()?QStringLiteral("cp1252"):history.lastEncoding);
}
bool MainWindow::showRecoveries(){
    if(session_.busy())return false;
    RecoveryDialog dialog(session_.recoveryRoot(),this);
    if(runStudioDialog(dialog)!=QDialog::Accepted||dialog.selectedId().isEmpty())return false;
    // Reclaiming the same interrupted editor is not replacing another live
    // document. A Save prompt here offers an operation the dead service cannot
    // perform. Let the session validate revision and capsule before publishing.
    if(session_.canResumeCurrent() && session_.model()->documentId==dialog.selectedId())
        return session_.recover(dialog.selectedId());
    withSavedChanges([this,id=dialog.selectedId()]{session_.recover(id);});return true;
}
