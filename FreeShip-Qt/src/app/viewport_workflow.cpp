// SPDX-License-Identifier: GPL-2.0-or-later
// Hidden production menus, modeless light controls and current-view export.
#include "developer_mode.h"
#include "render/hull_line_palette.h"
#include "studio_ui.h"
#include "studio_numeric.h"
#include "main_window.h"
#include "point_coordinate_popup.h"
#include <QDoubleSpinBox>
#include <QLabel>
#include "layer_panel.h"
#include "ui_language.h"
#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QFileDialog>
#include <QGridLayout>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QShortcut>
#include <QPicture>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <stdexcept>

void MainWindow::verifyViewport(const QString& path,const QString& output){if(property("viewport_test_settings").isValid())loadPreferences(property("viewport_test_settings").toString());viewportWorkflow_=true;QApplication::setQuitOnLastWindowClosed(false);verifyWorkflow(path,output);}
void MainWindow::viewportStep(){
    if(workflowFinished_ || property("testing_topbar_change").toBool())return;
    try{
        if(workflowStage_++){
            workflowArtifacts_["saved_file"]=workflowOutput_+"/unchanged.fbm";
            workflowCases_.append(QJsonObject{{"name","desktop-native-dialog-print-acceptance"},{"status","not_run"}});finishWorkflow();return;
        }
        for(auto* v:views_){v->setAttribute(Qt::WA_DontShowOnScreen);v->setAnimationsEnabled(false);}
        if(!property("viewport_test_phase").isValid() && !captureStudioMenus(true)){finishWorkflow("Cannot write menu observations");return;}
        captureWorkflow("before");const auto model=session_.model();const auto modified=session_.modified(),undo=session_.canUndo(),redo=session_.canRedo();
        HullView* view=nullptr;for(auto* v:views_)if(v->projection()==HullProjection::Perspective)view=v;
        if(!view){workflowCases_.append(QJsonObject{{"name","perspective-view-unavailable"},{"status","not_run"}});finishWorkflow();return;}
        auto missing=[&](const QString& scope){workflowCases_.append(QJsonObject{{"name",scope},{"status","not_run"},{"message","Missing, ambiguous or disabled production entry."}});finishWorkflow();};
        auto menu=[&]()->QMenu*{
            for(auto* old:view->findChildren<QMenu*>())old->hide();QContextMenuEvent event(QContextMenuEvent::Mouse,{100,100},{100,100});QApplication::sendEvent(view,&event);QApplication::processEvents();
            QList<QMenu*> found;for(auto* m:view->findChildren<QMenu*>(QString{},Qt::FindDirectChildrenOnly))if(m->isVisible())found.append(m);
            if(found.size()!=1){missing("context-menu-unavailable");return nullptr;}return found[0];
        };
        auto action=[&](QMenu* root,const char* property,const QVariant& value)->QAction*{
            if(!root)return nullptr;QList<QAction*> found;QJsonArray observed;
            for(auto* a:root->findChildren<QAction*>())if(a->property(property)==value){found.append(a);observed.append(QJsonObject{{"text",a->text()},{"enabled",a->isEnabled()},{"checked",a->isChecked()}});}
            workflowArtifacts_[QString(property)+':'+value.toString()]=observed;
            if(found.size()!=1||!found[0]->isEnabled()){missing("action-unavailable:"+value.toString());return nullptr;}return found[0];
        };
        const auto switchMode=[&](HullView* canvas,const QString& mode){
            auto* button=canvas->findChild<QToolButton*>("HullDisplayMode");
            auto* entry=action(button?button->menu():nullptr,"view_operation",mode);
            if(!entry){if(!workflowFinished_)missing("corner-display-mode:"+mode);return false;}
            entry->trigger();
            return canvas->displayModeKey()==mode;
        };
        const bool reviewSample=!model->controlCurves.isEmpty()&&!model->flowlines.isEmpty()&&
            std::any_of(model->sections.cbegin(),model->sections.cend(),[](const fs::Section& s){return s.kind==4;});
        if(reviewSample){
            for(auto* canvas:views_){
                canvas->selectDisplayMode("wireframe");
                canvas->setControlNetVisible(true);
                for(int kind=1;kind<=4;++kind)canvas->setSectionVisible(kind,true);
                canvas->setGridVisible(false);
                canvas->setHydroVisible(false);
                canvas->finishPresentation();
            }
            viewGrid_->parentWidget()->grab().save(workflowOutput_+"/wireframe-color-review.png");
        }
        const auto restartPhase=property("viewport_test_phase").toString();
        if(restartPhase.isEmpty()){
            QMenu* paletteMenu=nullptr;
            for(auto* candidate:findChildren<QMenu*>())
                if(candidate->menuAction()->property("operation")=="viewport_palette_review")paletteMenu=candidate;
            if(!paletteMenu){
                workflowCases_.append(QJsonObject{{"name","developer-gates-palette-review"},{"status","not_run"}});
            }else{
                const auto toggleDeveloper=[this]{
                    QKeyEvent key(QEvent::KeyPress,Qt::Key_F12,Qt::ControlModifier|Qt::AltModifier|Qt::ShiftModifier);
                    QApplication::sendEvent(this,&key);
                };
                const auto canvasColors=[&]{
                    std::array<QColor,4> colors;
                    for(size_t i=0;i<views_.size();++i)
                        colors[i]=views_[i]->presentationImageAt(0).pixelColor(4,4);
                    return colors;
                };
                const auto printView=[&]{
                    QImage page(view->size(),QImage::Format_RGB32);
                    page.fill(Qt::white);
                    QPainter painter(&page);
                    painter.drawPicture(QPoint(),view->printPicture());
                    painter.end();
                    return page;
                };
                const auto paletteEntries=paletteMenu->actions();
                const auto findPalette=[&](const QString& key)->QAction*{
                    for(auto* item:paletteEntries)if(item->property("palette_preview")==key)return item;
                    return nullptr;
                };
                auto* current=findPalette("current");
                const auto baseline=canvasColors();
                const auto pngBefore=view->image(),pdfBefore=printView();
                const bool hidden=!paletteMenu->menuAction()->isVisible()&&!DeveloperMode::toggle().isChecked();
                const bool currentByDefault=current&&current->isChecked();
                toggleDeveloper();
                const bool visible=paletteMenu->menuAction()->isVisible()&&DeveloperMode::toggle().isChecked();
                bool matches=true,exportsUnchanged=true;
                const auto hasOrdinaryPoint=std::any_of(model->points.cbegin(),model->points.cend(),
                    [](const auto& p){return p.vertexType==0&&!p.locked&&!p.leak;});
                std::array<QImage,4> previous;
                for(const auto& palette:fs::presentation::hullReviewPalettes){
                    auto* entry=findPalette(QString::fromLatin1(palette.key));
                    if(!entry){matches=false;continue;}
                    entry->trigger();
                    const auto selected=std::count_if(paletteEntries.cbegin(),paletteEntries.cend(),
                                                       [](const auto* item){return item->isChecked();});
                    matches&=entry->isChecked()&&selected==1;
                    for(size_t i=0;i<views_.size();++i){
                        auto* canvas=views_[i];
                        auto frame=canvas->presentationImageAt(0);
                        matches&=frame.pixelColor(4,4)==QColor::fromRgb(palette.canvas);
                        if(reviewSample){
                            matches&=previous[i].isNull()||frame!=previous[i];
                            if(hasOrdinaryPoint){
                                const auto pointInk=QColor::fromRgb(palette.points.regular);
                                matches&=std::any_of(model->points.cbegin(),model->points.cend(),
                                    [&](const auto& point){
                                        if(point.locked||point.leak||point.vertexType!=0)return false;
                                        const auto pixel=canvas->projectControlPoint(point.id).toPoint();
                                        return frame.rect().contains(pixel)&&frame.pixelColor(pixel)==pointInk;
                                    });
                            }
                            previous[i]=std::move(frame);
                        }
                    }
                    exportsUnchanged&=view->image()==pngBefore&&printView()==pdfBefore;
                    const auto file=workflowOutput_+"/viewport-palette-"+QLatin1String(palette.key)+".png";
                    if(viewGrid_->parentWidget()->grab().save(file))
                        workflowArtifacts_["palette_"+QLatin1String(palette.key)]=file;
                }
                if(current)current->trigger();
                const bool restored=canvasColors()==baseline&&current&&current->isChecked();
                if(auto* last=findPalette(QString::fromLatin1(fs::presentation::hullReviewPalettes.back().key)))
                    last->trigger();
                toggleDeveloper();
                workflowCase("developer-gates-palette-review",hidden&&visible&&!paletteMenu->menuAction()->isVisible()&&
                    !DeveloperMode::toggle().isChecked());
                workflowCase("developer-palettes-recolor-all-four-views",currentByDefault&&matches);
                workflowCase("developer-palette-restores-current",restored&&canvasColors()==baseline&&current&&current->isChecked());
                workflowCase("developer-palette-keeps-export-and-document",exportsUnchanged&&session_.model()==model&&
                    session_.modified()==modified&&session_.canUndo()==undo&&session_.canRedo()==redo);
            }
        }
        if(!restartPhase.isEmpty()){
            const QStringList modes{"wireframe","inspect_faces","shade_3","fill"};
            const std::array<HullEntity,4> picks{HullEntity::Layer,HullEntity::Curve,HullEntity::Edge,HullEntity::Face};
            const QMenu* visibility=nullptr;
            for(const auto* button:studioBar_->buttons())
                if(button->defaultAction() && button->defaultAction()->objectName()=="StudioObserve")
                    visibility=button->defaultAction()->menu();
            for(auto* toggle:visibility?visibility->actions():QList<QAction*>{}){
                const auto key=toggle->property("operation").toString();
                const auto flag=key=="both_sides"?&fs::ModelSnapshot::bothSides:
                    key=="show_curvature"?&fs::ModelSnapshot::showCurvature:
                    key=="show_normals"?&fs::ModelSnapshot::showNormals:nullptr;
                if(!flag)continue;
                const bool fileValue=(*model).*flag;
                if(restartPhase=="write"){
                    setProperty("testing_topbar_change",true);
                    toggle->trigger();
                    QElapsedTimer timeout;timeout.start();
                    while(session_.busy() && timeout.elapsed()<15000)
                        QApplication::processEvents(QEventLoop::AllEvents,20);
                    setProperty("testing_topbar_change",false);
                }
                const auto shown=displayModel();
                const bool visible=(*shown).*flag;
                workflowCase("persist-topbar-"+key,toggle->isCheckable() && toggle->isEnabled() &&
                    toggle->isChecked()==!fileValue && visible==!fileValue);
            }
            if(restartPhase=="read")workflowCase("restore-keeps-model-clean",!session_.modified()&&!session_.canUndo());
            if(restartPhase=="write"){
                for(size_t i=0;i<views_.size();++i){
                    view=views_[i];
                    if(!view->chooseSelectionMode(picks[i]))return;
                    if(!switchMode(view,modes[i]))return;
                }
                auto* popup=menu();auto* lens=action(popup,"focal_mm",90);
                if(!lens)return;
                lens->trigger();popup->hide();
                popup=menu();auto* axis=action(popup,"coordinate_axis",3);
                if(!axis)return;
                axis->trigger();popup->hide();
                HullLight light;light.enabled=true;light.ambient=51;view->setLight(light);
                for(auto* a:findChildren<QAction*>())
                    if(QStringList{"visible_0","control_net","section_3","overlay_grid","overlay_legend"}.contains(a->property("viewPreference").toString()) && a->isChecked())a->trigger();
            }
            for(size_t i=0;i<views_.size();++i){
                auto* button=views_[i]->findChild<QToolButton*>("HullDisplayMode");
                workflowCase("persist-mode-"+QString::number(i),views_[i]->displayModeKey()==modes[i]&&
                             button&&button->property("display_mode")==modes[i]&&!button->icon().isNull());
                workflowCase("persist-viewport-selection-mode-"+QString::number(i),views_[i]->preferredSelectionKind()==picks[i]);
            }
            workflowCase("persist-camera-light-axis",views_.back()->focalLength()==90 && views_.back()->light().ambient==51 &&
                views_.back()->light().enabled && views_.back()->coordinateAxis()==3 && views_.front()->coordinateAxis()==0);
            for(auto* a:findChildren<QAction*>()){
                const auto key=a->property("viewPreference").toString();
                if(QStringList{"visible_0","control_net","section_3","overlay_grid","overlay_legend"}.contains(key))
                    workflowCase("persist-"+key,!a->isChecked());
            }
            workflowCase("persist-legend-on-model-load",std::all_of(views_.begin(),views_.end(),[](auto* canvas){
                return !canvas->viewSettingsEvidence()["legend_enabled"].toBool();
            }));
            workflowCase("persist-grid-on-model-load",!views_.back()->gridVisible());
            finishWorkflow();return;
        }
        {
            setAttribute(Qt::WA_DontShowOnScreen);show();QApplication::processEvents();
            const std::array<HullEntity,4> picks{HullEntity::Curve,HullEntity::Edge,HullEntity::Layer,HullEntity::Face};
            bool selectionCorners=true,selectionMenus=true,keys=true,shortcutLabels=true;
            for(size_t i=0;i<views_.size();++i){
                auto* canvas=views_[i];
                auto* picker=canvas->findChild<QToolButton*>("HullSelectionMode");
                auto* display=canvas->findChild<QToolButton*>("HullDisplayMode");
                if(!picker||!display||!picker->menu()){selectionCorners=selectionMenus=keys=shortcutLabels=false;continue;}
                const QRect selectRect=picker->geometry(),displayRect=display->geometry();
                const bool nearBottom=displayRect.center().y()>canvas->height()/2;
                selectionCorners=selectionCorners&&selectRect.x()==displayRect.x()&&
                    (nearBottom?selectRect.bottom()+5==displayRect.top():displayRect.bottom()+5==selectRect.top());
                const auto entries=picker->menu()->actions();
                selectionMenus=selectionMenus&&entries.size()==7&&
                    std::all_of(entries.begin(),entries.end(),[](const auto* entry){return entry->isCheckable()&&!entry->icon().isNull();});
                shortcutLabels&=picker->menu()->property("studio_menu_keycaps").toBool();
                for(qsizetype j=0;j<entries.size();++j){
                    const auto* entry=entries[j];
                    shortcutLabels&=!studioMenuCaption(entry->text()).isEmpty()&&
                        entry->text().section('\t',1)==QString::number(j+1)&&
                        entry->shortcut()==QKeySequence(Qt::Key_1+int(j));
                }
                if(i==3){
                    auto* popup=picker->menu();
                    QTimer capture;
                    capture.setSingleShot(true);
                    connect(&capture,&QTimer::timeout,this,[&]{
                        shortcutLabels&=popup->isVisible()&&popup->grab().save(workflowOutput_+"/selection-mode-menu.png");
                        popup->hide();
                    });
                    capture.start(180);picker->click();QApplication::processEvents();capture.stop();
                }
                if(i%2==0){
                    for(auto* entry:entries)if(entry->property("viewport_selection_mode")==int(picks[i]))entry->trigger();
                }else{
                    const int key=i==1?Qt::Key_2:Qt::Key_3;
                    QKeyEvent press(QEvent::KeyPress,key,Qt::NoModifier);
                    QApplication::sendEvent(canvas,&press);
                    keys=keys&&press.isAccepted();
                }
                keys=keys&&picker->property("selection_mode").toInt()==int(picks[i]);
            }
            workflowCase("selection-buttons-stack-inward-from-display-buttons",selectionCorners&&selectionMenus);
            workflowCase("selection-menus-display-number-shortcuts",shortcutLabels);
            workflowCase("selection-menus-and-number-keys-change-one-viewport",
                keys&&std::equal(views_.begin(),views_.end(),picks.begin(),
                    [](const auto* canvas,HullEntity kind){return canvas->selectionKind()==kind;}));
            grab().save(workflowOutput_+"/viewport-selection-modes.png");
            const std::array<HullEntity,7> numberedModes{
                HullEntity::Point,HullEntity::Edge,HullEntity::Face,HullEntity::Equipment,HullEntity::Layer,HullEntity::Curve,HullEntity::Flowline
            };
            bool popupKeys=true,popupEscape=true;
            QJsonArray keyObservations;
            for(auto* canvas:views_){
                auto* picker=canvas->findChild<QToolButton*>("HullSelectionMode");
                auto* popup=picker?picker->menu():nullptr;
                if(!popup){popupKeys=popupEscape=false;continue;}
                const auto before=std::array{
                    views_[0]->selectionKind(),views_[1]->selectionKind(),
                    views_[2]->selectionKind(),views_[3]->selectionKind()
                };
                bool sentKeys=false;
                QTimer useKeys;
                useKeys.setSingleShot(true);
                connect(&useKeys,&QTimer::timeout,this,[&]{
                    sentKeys=true;
                    popupKeys&=popup->isVisible();
                    for(int number:{2,3,4,5,6,7,1}){
                        const int key=Qt::Key_0+number;
                        const auto mode=numberedModes[number-1];
                        QKeyEvent override(QEvent::ShortcutOverride,key,Qt::NoModifier);
                        QApplication::sendEvent(popup,&override);
                        QKeyEvent press(QEvent::KeyPress,key,Qt::NoModifier,QString::number(number));
                        QApplication::sendEvent(popup,&press);
                        keyObservations.append(QJsonObject{{"view",int(canvas->projection())},{"key",number},
                            {"override",override.isAccepted()},{"visible",popup->isVisible()},
                            {"mode",int(canvas->selectionKind())}});
                        popupKeys&=override.isAccepted()&&popup->isVisible()&&
                            canvas->selectionKind()==mode&&picker->property("selection_mode").toInt()==int(mode);
                        for(auto* item:popup->actions())
                            popupKeys&=item->isChecked()==(item->property("viewport_selection_mode").toInt()==int(mode));
                        for(size_t j=0;j<views_.size();++j)
                            if(views_[j]!=canvas)popupKeys&=views_[j]->selectionKind()==before[j];
                    }
                    QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                    QApplication::sendEvent(popup,&escape);
                    popupEscape&=!popup->isVisible()&&canvas->selectionKind()==HullEntity::Point;
                    popup->hide();
                });
                useKeys.start(0);picker->click();QApplication::processEvents();useKeys.stop();
                popupKeys&=sentKeys;
                popupEscape&=sentKeys;
            }
            workflowArtifacts_["selection_popup_keys"]=keyObservations;
            workflowCase("selection-popup-number-keys-switch-repeatedly-in-own-viewport",popupKeys);
            workflowCase("selection-popup-escape-closes-and-keeps-mode",popupEscape);
            for(auto* canvas:views_)canvas->setSelectionKind(HullEntity::Point);
            const QStringList targets{"wireframe","fill","shade_3","inspect_faces"};
            const std::array<bool,4> right{false,true,true,false},bottom{true,true,false,false};
            bool corners=true,localModes=true,opens=true;
            for(size_t i=0;i<views_.size();++i){
                auto* canvas=views_[i];
                auto* button=canvas->findChild<QToolButton*>("HullDisplayMode");
                auto* popup=button?button->menu():nullptr;
                if(!button||!popup){missing("corner-mode-button-unavailable");return;}
                const auto box=button->geometry();
                corners&=button->isVisible()&&canvas->childAt(box.center())==button&&
                    (right[i]?canvas->rect().right()-box.right():box.left())==6&&
                    (bottom[i]?canvas->rect().bottom()-box.bottom():box.top())==6;
                auto* entry=action(popup,"view_operation",targets[i]);
                if(!entry)return;
                const auto nextIcon=entry->icon().cacheKey();
                QStringList before;for(auto* other:views_)before.append(other->displayModeKey());
                bool opened=false;
                QTimer choose;choose.setSingleShot(true);
                connect(&choose,&QTimer::timeout,this,[&]{
                    opened=popup->isVisible();
                    if(opened){
                        if(i==3)popup->grab().save(workflowOutput_+"/display-mode-menu.png");
                        const auto point=popup->actionGeometry(entry).center();
                        for(const auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                            QMouseEvent event(type,point,popup->mapToGlobal(point),Qt::LeftButton,
                                              type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                            QApplication::sendEvent(popup,&event);
                        }
                    }
                    popup->hide();
                });
                choose.start(0);button->click();QApplication::processEvents();choose.stop();
                opens&=opened;
                localModes&=canvas->displayModeKey()==targets[i]&&button->icon().cacheKey()==nextIcon&&
                            !entry->icon().isNull()&&entry->isChecked()&&button->accessibleName().contains(entry->text());
                for(size_t j=0;j<views_.size();++j)if(i!=j)localModes&=views_[j]->displayModeKey()==before[j];
            }
            workflowCase("mode-buttons-anchor-at-four-inner-corners",corners);
            workflowCase("click-opens-each-view-mode-popup",opens);
            workflowCase("mode-picker-updates-only-its-view-and-icon",localModes);
            viewGrid_->parentWidget()->grab().save(workflowOutput_+"/view-mode-corners.png");
            auto* mesh=views_[3];
            const bool startsOnFaces=mesh->selectionKind()==HullEntity::Face;
            bool staysOnMesh=true;
            for(size_t i=0;i<numberedModes.size();++i){
                staysOnMesh&=mesh->chooseSelectionModeByKey(Qt::Key_1+int(i))&&
                    mesh->selectionKind()==numberedModes[i]&&mesh->displayModeKey()=="inspect_faces";
            }
            mesh->chooseSelectionMode(HullEntity::Face);
            workflowCase("mesh-selects-faces-on-entry-and-keeps-display-for-all-pickers",startsOnFaces&&staysOnMesh);
            for(size_t i=0;i<views_.size();++i)
                if(!switchMode(views_[i],right[i]?"inspect_faces":"wireframe"))return;
            QApplication::processEvents();
            const auto legendImage=workflowOutput_+"/view-corner-legends.png";
            if(viewGrid_->parentWidget()->grab().save(legendImage))workflowArtifacts_["corner_legends_image"]=legendImage;
            for(size_t i=0;i<views_.size();++i){
                auto* canvas=views_[i];
                const auto* button=canvas->findChild<QToolButton*>("HullDisplayMode");
                const auto box=button->geometry();
                const auto pixels=canvas->grab().toImage().scaled(canvas->size());
                const auto inkNear=[&](QRect search,QColor target,int tolerance){
                    search=search.intersected(pixels.rect());int count=0;
                    for(int y=search.top();y<=search.bottom();++y)for(int x=search.left();x<=search.right();++x){
                        const auto c=pixels.pixelColor(x,y);
                        if(std::abs(c.red()-target.red())+std::abs(c.green()-target.green())+std::abs(c.blue()-target.blue())<=tolerance)++count;
                    }return count;
                };
                const int cy=box.center().y();
                const QRect beside=right[i]?QRect(0,cy-4,box.left()-4,9):
                    QRect(box.right()+5,cy-4,canvas->width()-box.right()-5,9);
                const bool legend=right[i]?inkNear(beside,QColor("#b5d7dd"),0)>30:
                    inkNear(beside,QColor("#ac4a00"),35)>15;
                const int oppositeY=bottom[i]?15:canvas->height()-16;
                const QRect oldRow(4,oppositeY-4,canvas->width()-8,9);
                const bool oldAbsent=bottom[i]||(right[i]?inkNear(oldRow,QColor("#b5d7dd"),0)<=30:
                    inkNear(oldRow,QColor("#ac4a00"),35)<=15);
                workflowCase("legend-along-inner-edge-"+QString::number(i),legend&&oldAbsent);
                workflowCase("legend-text-matches-display-menu-"+QString::number(i),
                    canvas->viewSettingsEvidence()["legend_text_height"].toInt()==button->menu()->fontMetrics().height());
            }
            auto* legendSwitch=findChild<QAction*>("StudioLegend");
            workflowCase("legend-default-on",legendSwitch&&legendSwitch->isCheckable()&&legendSwitch->isChecked());
            if(legendSwitch){
                for(int group=0;group<2;++group){
                    if(group){
                        const QStringList modes{"fill","shade_1","shade_2","shade_3"};
                        for(size_t i=0;i<views_.size();++i)if(!switchMode(views_[i],modes[i]))return;
                    }
                    for(bool visible:{false,true}){
                        legendSwitch->trigger();
                        QApplication::processEvents();
                        bool matches=legendSwitch->isChecked()==visible;
                        for(auto* canvas:views_){
                            canvas->grab();
                            const auto evidence=canvas->viewSettingsEvidence();
                            matches&=evidence["legend_enabled"].toBool()==visible&&evidence["legend_visible"].toBool()==visible;
                            if(!visible)for(const auto* name:{"HullOrdinaryEdgeLegend","HullCreaseEdgeLegend"}){
                                auto* edge=canvas->findChild<QToolButton*>(name);
                                matches&=edge&&!edge->isVisible();
                            }
                        }
                        workflowCase(QString("legend-toggle-%1-%2").arg(group).arg(visible),matches);
                    }
                }
            }
            for(auto* canvas:views_)if(!switchMode(canvas,"wireframe"))return;
        }
        view->selectDisplayMode("inspect_faces");
        view->setSelectionKind(HullEntity::Curve);
        view->restoreDisplayMode("inspect_lines");
        workflowCase("legacy-line-mode-restores-as-wireframe",view->displayModeKey()=="wireframe"&&
                     view->selectionKind()==HullEntity::Curve);
        view->setSelectionKind(HullEntity::Point);
        auto* root=menu();auto* axis=action(root,"coordinate_axis",2);if(!axis)return;axis->trigger();root->hide();
        const auto axisIsLocal=[&](int selected){
            for(auto* candidate:views_)if(candidate->coordinateAxis()!=(candidate==view?selected:0))return false;
            return true;
        };
        workflowCase("coordinate-menu-affects-only-invoked-view",axisIsLocal(2));
        root=menu();auto* off=action(root,"coordinate_axis",0);if(!off)return;off->trigger();root->hide();
        workflowCase("coordinate-menu-disables-only-invoked-view",axisIsLocal(0));
        if(!model->points.empty()){
            selectPoint(model->points.front().id);
            for(auto* canvas:views_){
                showPointPopup(canvas,model->points.front().id);QString axes;
                for(auto* field:pointPopup_->findChildren<QDoubleSpinBox*>())if(field->isVisible())axes+=QChar('X'+field->property("point_popup_axis").toInt());
                const auto p=canvas->projection();const QString expected=p==HullProjection::Body?"YZ":p==HullProjection::Profile?"XZ":p==HullProjection::Plan?"XY":"XYZ";
                workflowCase("point-popup-visible-axes-"+expected,axes==expected,axes);
            }
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(view,&escape);
            workflowCase("escape-clears-selection",selection_.isEmpty());
        }
        // A loose four-edge loop beside two real faces must stay empty, even
        // though all three loops look identical in wireframe.
        {
            auto* shipView=view;
            const auto orbitFaces=[&](HullView* canvas,const QString& name,int faceCount){
                const auto dpr=canvas->devicePixelRatioF();
                QImage frame(QSize(qRound(canvas->width()*dpr),qRound(canvas->height()*dpr)),QImage::Format_RGB32);
                frame.setDevicePixelRatio(dpr);
                canvas->render(&frame);
                const auto start=frame.copy();
                QPointF pos=QRectF(canvas->rect()).center();
                const auto orbit=[&](QEvent::Type type){
                    QMouseEvent event(type,pos,pos,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::ControlModifier);
                    QApplication::sendEvent(canvas,&event);
                };
                QVector<double> times,surface,markers,painting,input;
                const bool wasMeasuring=canvas->measureDragPaint;
                canvas->measureDragPaint=true;
                orbit(QEvent::MouseButtonPress);
                for(int i=0;i<32;++i){
                    pos+=QPointF(4,i<16?1:-1);
                    QElapsedTimer timer;timer.start();
                    orbit(QEvent::MouseMove);
                    input.append(timer.nsecsElapsed()/1e6);
                    canvas->render(&frame);
                    times.append(timer.nsecsElapsed()/1e6);
                    painting.append(canvas->lastPaintMs);
                    surface.append(canvas->dragPaintTimings.value("inspection_surface_ms").toDouble());
                    markers.append(canvas->dragPaintTimings.value("inspection_draw_ms").toDouble());
                }
                canvas->measureDragPaint=wasMeasuring;
                const auto live=frame.copy();
                orbit(QEvent::MouseButtonRelease);
                canvas->render(&frame);
                qint64 accumulated=0,samples=0;
                const int margin=qCeil(42*dpr);
                for(int y=margin;y<frame.height()-margin;y+=2)
                    for(int x=margin;x<frame.width()-margin;x+=2){
                        accumulated+=std::abs(qGray(frame.pixel(x,y))-qGray(live.pixel(x,y)));
                        ++samples;
                    }
                const double difference=samples?double(accumulated)/samples:255;
                std::sort(times.begin(),times.end());
                const auto median=[](QVector<double>& values){std::sort(values.begin(),values.end());return values[values.size()/2];};
                workflowCase(name+"-orbit-updates-camera",start!=live);
                workflowCase(name+"-orbit-matches-settled-frame",difference<1.5,QString::number(difference));
                workflowArtifacts_[name+"_orbit_ms"]=QJsonObject{{"faces",faceCount},{"width",canvas->width()},
                    {"height",canvas->height()},{"dpr",dpr},{"frames",times.size()},
                    {"median",times[times.size()/2]},{"p95",times[30]},{"max",times.last()},
                    {"surface_median",median(surface)},{"markers_median",median(markers)},
                    {"paint_median",median(painting)},{"input_median",median(input)},
                    {"settled_luma_difference",difference}};
            };
            for(const auto& op:{"inspect_faces","wireframe"}){if(!switchMode(view,op))return;
                view->image().save(workflowOutput_+"/"+op+".png");
                QPixmap frame(view->size());
                double cameraMs=0,repeatMs=0;
                for(int i=0;i<10;++i){
                    view->panBy({i%2?-2.:2.,0});
                    view->render(&frame);
                    cameraMs+=view->lastPaintMs;
                    view->render(&frame);
                    repeatMs+=view->lastPaintMs;
                }
                workflowArtifacts_[QString(op)+"_mean_paint_ms"]=QJsonObject{
                    {"after_pan",cameraMs/10},{"same_view",repeatMs/10},{"control_faces",model->faces.size()},
                    {"control_edges",model->edges.size()}};
                if(QLatin1String(op)=="inspect_faces")orbitFaces(view,"mesh",model->faces.size());
            }
            if(!switchMode(view,"wireframe"))return;
            HullView fixture;fixture.setAttribute(Qt::WA_DontShowOnScreen);fixture.resize(640,360);fixture.show();fixture.setAnimationsEnabled(false);
            auto sample=std::make_shared<fs::ModelSnapshot>();sample->documentId="three-bays";sample->bothSides=false;sample->layers.append(fs::Layer{1,"shell"});
            for(int z=0;z<2;++z)for(int x=0;x<4;++x)sample->points.append(fs::ControlPoint{fs::EntityId(1+x+4*z),{double(x),0,double(z)}});
            sample->faces={{101,1,{1,2,6,5}},{102,1,{2,3,7,6}}};
            sample->edges={{11,1,5},{12,2,6,true},{13,3,7},{14,4,8},{15,1,2},{16,2,3},{17,3,4},{18,5,6},{19,6,7},{20,7,8}};
            {
                auto grouped=std::make_shared<fs::ModelSnapshot>(*sample);
                grouped->layers.append(fs::Layer{2,"hidden"});
                grouped->points.append({{21,{4,0,0}},{22,{5,0,0}},{23,{5,0,1}}});
                grouped->faces.append({103,2,{21,22,23}});
                grouped->edges.append({{41,21,22},{42,22,23,true},{43,23,21}});
                HullView legends;
                legends.setAttribute(Qt::WA_DontShowOnScreen);
                legends.resize(640,360);
                legends.setStudioAppearance(true);
                legends.setAnimationsEnabled(false);
                legends.setProjection(HullProjection::Profile);
                const auto icon=[](const QString&){return QIcon{};};
                legends.installDisplayModeButton(icon);
                legends.installSelectionModeButton(icon);
                legends.setSnapshot(grouped);
                legends.setHiddenControlLayers({2});
                legends.selectDisplayMode("wireframe");
                legends.setControlNetVisible(true);
                legends.show();
                legends.fit();
                legends.finishPresentation();
                legends.grab();
                auto* ordinary=legends.findChild<QToolButton*>("HullOrdinaryEdgeLegend");
                auto* crease=legends.findChild<QToolButton*>("HullCreaseEdgeLegend");
                QSet<fs::EntityId> published;
                int updates=0;
                legends.onEntitySelectionChanged=[&](HullEntity kind,const QSet<fs::EntityId>& ids){
                    if(kind==HullEntity::Edge){published=ids;++updates;}
                };
                const auto click=[&](QToolButton* button,bool releaseInside=true){
                    if(!button||!button->isVisible()||button->geometry().isEmpty())return false;
                    const auto center=button->rect().center();
                    if(legends.childAt(button->mapTo(&legends,center))!=button)return false;
                    const auto up=releaseInside?center:QPoint(-10,-10);
                    QMouseEvent press(QEvent::MouseButtonPress,center,button->mapToGlobal(center),
                        Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                    QMouseEvent release(QEvent::MouseButtonRelease,up,button->mapToGlobal(up),
                        Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(button,&press);
                    QApplication::sendEvent(button,&release);
                    return true;
                };
                const QSet<fs::EntityId> nonCreases{11,13,14,15,16,17,18,19,20};
                workflowCase("wireframe-edge-legend-selects-visible-layer-edges-by-type",
                    legends.selectionKind()==HullEntity::Point&&click(ordinary)&&
                    legends.selectionKind()==HullEntity::Edge&&legends.selectedEntities()==nonCreases&&
                    published==nonCreases&&updates==1&&legends.snapshot()==grouped);
                // Keep the legend fixed while moving all hull geometry outside the view.
                legends.panBy({2.*legends.width(),0});
                legends.grab();
                const bool releasedOutside=click(crease,false)&&updates==1&&published==nonCreases;
                workflowCase("wireframe-edge-legend-replaces-selection-including-offscreen-edges",
                    releasedOutside&&!legends.rect().contains(legends.project({1,0,.5}).toPoint())&&
                    click(crease)&&legends.selectedEntities()==QSet<fs::EntityId>{12}&&
                    published==QSet<fs::EntityId>{12}&&updates==2);
                legends.setControlNetVisible(false);
                legends.grab();
                const bool hiddenWithNet=ordinary&&crease&&!ordinary->isVisible()&&!crease->isVisible();
                legends.setControlNetVisible(true);
                legends.selectDisplayMode("fill");
                legends.grab();
                workflowCase("wireframe-edge-legend-only-interactive-while-displayed",
                    hiddenWithNet&&!ordinary->isVisible()&&!crease->isVisible()&&updates==2);
            }
            {
                auto* active=QApplication::activeWindow();
                QJsonArray widths;
                bool stable=true,animated=false,netGate=true;
                for(auto tool:{HullTransform::Move,HullTransform::Scale,HullTransform::Rotate})
                    for(auto kind:{HullEntity::Point,HullEntity::Edge,HullEntity::Face}){
                        HullView canvas;
                        canvas.setAttribute(Qt::WA_DontShowOnScreen);
                        canvas.resize(500,350);
                        canvas.setProjection(HullProjection::Profile);
                        canvas.setAnimationsEnabled(false);
                        canvas.setStudioAppearance(true);
                        canvas.setSnapshot(sample);
                        canvas.setFillVisible(false);
                        canvas.setSelectionKind(kind);
                        canvas.setTransformTool(tool);
                        canvas.show();
                        QApplication::setActiveWindow(&canvas);
                        canvas.setFocus();
                        canvas.fit();
                        const auto click=[&](double x,double z,Qt::KeyboardModifiers keys){
                            const auto p=canvas.project({x,0,z});
                            QMouseEvent press(QEvent::MouseButtonPress,p,canvas.mapToGlobal(p),Qt::LeftButton,Qt::LeftButton,keys);
                            QMouseEvent release(QEvent::MouseButtonRelease,p,canvas.mapToGlobal(p),Qt::LeftButton,Qt::NoButton,keys);
                            QApplication::sendEvent(&canvas,&press);
                            QApplication::sendEvent(&canvas,&release);
                        };
                        if(kind==HullEntity::Point){
                            click(0,0,Qt::NoModifier);
                            click(2,1,Qt::ControlModifier);
                        }else click(kind==HullEntity::Edge?0.:.5,.5,Qt::NoModifier);
                        const auto fieldWidths=[&]{
                            QJsonArray values;
                            for(const auto axis:QStringLiteral("XYZ")){
                                const auto* field=canvas.findChild<QDoubleSpinBox*>(QStringLiteral("TransformDelta")+axis);
                                const auto* input=field?field->findChild<QLineEdit*>():nullptr;
                                values.append(QJsonArray{field&&field->isVisible()?field->width():0,
                                                        input&&input->isVisible()?input->width():0});
                            }
                            return values;
                        };
                        const auto first=fieldWidths();
                        const auto* transformEditor=canvas.findChild<QWidget*>("TransformValueEditor");
                        netGate&=transformEditor&&transformEditor->isVisible();
                        canvas.setControlNetVisible(false);
                        netGate&=transformEditor&&transformEditor->isHidden();
                        canvas.setControlNetVisible(true);
                        netGate&=transformEditor&&transformEditor->isVisible();
                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        const auto shown=fieldWidths();
                        // A Studio window's Show handler scans all descendant forms.
                        configureStudioNumericForms(&canvas);
                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        const auto afterFormFit=fieldWidths();
                        const auto key=[&](int value){
                            QKeyEvent e(QEvent::KeyPress,value,Qt::NoModifier);
                            QApplication::sendEvent(&canvas,&e);
                        };
                        key(tool==HullTransform::Move?Qt::Key_S:Qt::Key_G);
                        key(tool==HullTransform::Move?Qt::Key_G:tool==HullTransform::Scale?Qt::Key_S:Qt::Key_R);
                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        const auto switched=fieldWidths();
                        bool usable=first==shown&&shown==afterFormFit&&afterFormFit==switched;
                        for(const auto& entry:first){
                            const auto pair=entry.toArray();
                            usable&=entry==first.at(0)&&pair.at(0).toInt()>=48&&pair.at(0).toInt()<80&&pair.at(1).toInt()>=32;
                        }
                        stable&=usable;
                        QJsonObject observed{{"tool",int(tool)},{"kind",int(kind)},
                            {"first",first},{"shown",shown},{"after_form_fit",afterFormFit},{"after_shortcut",switched}};
                        if(tool==HullTransform::Rotate&&kind==HullEntity::Edge){
                            auto* panel=canvas.findChild<QWidget*>("TransformValueEditor");
                            auto* field=canvas.findChild<QDoubleSpinBox*>("TransformDeltaY");
                            auto* input=field?field->findChild<QLineEdit*>():nullptr;
                            if(panel&&input){
                                const auto savedMotion=qApp->property("studio_motion_enabled");
                                qApp->setProperty("studio_motion_enabled",true);
                                canvas.setAnimationsEnabled(true);
                                panel->grab().save(workflowOutput_+"/transform-editor-compact.png");
                                input->setFocus();
                                const auto type=[&](const QString& digits){
                                    input->selectAll();
                                    for(auto ch:digits){
                                        QKeyEvent press(QEvent::KeyPress,0,Qt::NoModifier,QString(ch));
                                        QApplication::sendEvent(input,&press);
                                    }
                                };
                                const auto wait=[](int msec){
                                    QEventLoop clock;
                                    QTimer::singleShot(msec,&clock,&QEventLoop::quit);
                                    clock.exec(QEventLoop::ExcludeUserInputEvents);
                                };
                                const QString digits="-179"+field->locale().decimalPoint()+"12345678";
                                const int compact=field->width();
                                type(digits);
                                const int initialGrow=field->width();
                                wait(48);
                                const int duringGrow=field->width();
                                wait(180);
                                const int expanded=field->width();
                                const auto expandedRows=fieldWidths();
                                const bool intact=input->text()==digits&&input->cursorPosition()==digits.size()&&
                                    input->width()>=input->fontMetrics().horizontalAdvance(digits)&&
                                    expandedRows[0]==expandedRows[1]&&expandedRows[1]==expandedRows[2];
                                panel->grab().save(workflowOutput_+"/transform-editor-expanded.png");
                                type("0");
                                const int initialShrink=field->width();
                                wait(48);
                                const int duringShrink=field->width();
                                wait(180);
                                const int settled=field->width();
                                animated=intact&&initialGrow==compact&&duringGrow>compact&&expanded>duringGrow&&
                                    initialShrink==expanded&&duringShrink<expanded&&duringShrink>compact&&settled==compact;
                                observed["animation_widths"]=QJsonArray{compact,initialGrow,duringGrow,expanded,
                                    initialShrink,duringShrink,settled};
                                qApp->setProperty("studio_motion_enabled",savedMotion);
                            }
                        }
                        widths.append(observed);
                    }
                QApplication::setActiveWindow(active);
                workflowArtifacts_["transform_editor_widths"]=widths;
                workflowCase("transform-input-width-is-stable-from-first-selection",stable);
                workflowCase("transform-input-width-animates-with-edited-text",animated);
                workflowCase("transform-editor-requires-visible-control-net",netGate);
            }
            { // Isolate the pending frame: suppress all other ink and compare the old and new crease positions.
                HullView release;release.resize(500,320);release.setProjection(HullProjection::Profile);release.setAnimationsEnabled(false);
                auto staged=std::make_shared<fs::ModelSnapshot>(*sample);auto topology=std::make_shared<fs::SurfaceTopology>();
                topology->points={{1,0,0},{1,0,1}};topology->creases.append(fs::SurfaceCrease{{0,1},{1}});staged->surfaceTopology=topology;
                release.setSnapshot(staged);release.setFillVisible(false);release.setControlNetVisible(false);release.fit();release.finishPresentation();
                auto hasInk=[&](double x){const auto im=release.grab().toImage();auto p=release.project({x,0,.42}).toPoint();p*=im.devicePixelRatio();
                    for(int i=-2;i<=2;++i)if(im.pixelColor(p+QPoint(i,0)).lightness()<160)return true;return false;};
                const bool old=hasInk(1)&&!hasInk(1.5);auto traces=std::make_shared<DragShellFrame>();DragShellEdge edge{};edge.a=2;edge.b=6;edge.after.points={{1.5,0,0},{1.5,0,1}};traces->edges.append(edge);
                release.setDragSectionComparison({},traces);release.retainReleasedCreases();release.setDragSectionComparison({});release.setPendingPointMoves({{2,{1.5,0,0}}});
                const bool pending=hasInk(1.5)&&!hasInk(1);release.setPendingPointMoves({});
                workflowCase("crease-release-paints-new-location-without-old-ink",old&&pending&&hasInk(1)&&!hasInk(1.5));
            }
            fixture.setStudioAppearance(true);
            fixture.setProjection(HullProjection::Profile);fixture.setSnapshot(sample);fixture.finishPresentation();fixture.fit();view=&fixture;
            if(!view->selectDisplayMode("inspect_faces"))return;
            const auto at=[&](double x,double z){return view->project({x,0,z});};const auto img=view->image();
            workflowCase("existing-face-filled-loose-loop-white",img.pixelColor(at(.5,.5).toPoint())==QColor("#b5d7dd")&&img.pixelColor(at(2.5,.5).toPoint())==Qt::white);
            workflowCase("coverage-outlines-cells",
                img.pixelColor(at(3,.5).toPoint()).lightness()+65<255 &&
                std::min(img.pixelColor(at(1,.5).toPoint()).lightness(),img.pixelColor(at(1,.5).toPoint()-QPoint(1,0)).lightness())+65 < img.pixelColor(at(.5,.5).toPoint()).lightness());
            img.save(workflowOutput_+"/three-bays.png");
            const auto coveredOpening=[&](double y,bool closed){
                auto overlap=std::make_shared<fs::ModelSnapshot>(*sample);
                for(int i:{2,3,7,6}){
                    auto p=sample->points[i];p.id+=20;p.position.y=y;overlap->points.append(p);
                }
                overlap->faces.append({103,1,{23,24,28,27}});
                if(!closed)overlap->edges.removeLast();
                view->setSnapshot(overlap);view->finishPresentation();view->fit();
                const QPoint middle=at(2.5,.5).toPoint();
                const auto exported=view->image();
                QImage screen(view->size(),QImage::Format_RGB32);view->render(&screen);
                if(y<0 && closed)screen.save(workflowOutput_+"/white-opening.png");
                const QColor expected=y<0 && closed?QColor(Qt::white):QColor("#b5d7dd");
                return screen.pixelColor(middle)==expected && exported.pixelColor(middle)==expected;
            };
            workflowCase("white-opening-occludes-rear-face",coveredOpening(-1,true));
            workflowCase("near-face-occludes-white-opening",coveredOpening(1,true));
            workflowCase("unclosed-wire-keeps-rear-face-visible",coveredOpening(-1,false));
            auto twoMissing=std::make_shared<fs::ModelSnapshot>(*sample);
            twoMissing->faces.removeLast();
            view->setSnapshot(twoMissing);view->finishPresentation();view->fit();
            const auto missingImage=view->image();
            workflowCase("adjacent-empty-cells-share-a-visible-edge",
                missingImage.pixelColor(at(1.5,.5).toPoint())==Qt::white &&
                missingImage.pixelColor(at(2.5,.5).toPoint())==Qt::white &&
                missingImage.pixelColor(at(2,.5).toPoint()).lightness()<190);
            view->setSnapshot(sample);view->finishPresentation();view->fit();
            workflowCase("restored-face-replaces-white-cell",view->image().pixelColor(at(1.5,.5).toPoint())==QColor("#b5d7dd"));
            {
                auto overlap=std::make_shared<fs::ModelSnapshot>(*sample);
                overlap->points.append({{21,{.25,1,.2}},{22,{1.75,1,.2}},
                                        {23,{1.75,1,.8}},{24,{.25,1,.8}}});
                overlap->faces.append({103,1,{21,22,23,24}});
                overlap->edges.append({{21,21,22},{22,22,23},{23,23,24},{24,24,21}});
                view->setSnapshot(overlap);view->finishPresentation();view->fit();
                const QPoint seam=at(1,.5).toPoint();
                view->setControlNetVisible(false);
                const auto withoutNet=view->image();
                view->setControlNetVisible(true);
                const auto withNet=view->image();
                const auto darkest=[&](const QImage& image){
                    return std::min(image.pixelColor(seam).lightness(),image.pixelColor(seam-QPoint(1,0)).lightness());
                };
                workflowCase("inspect-faces-net-shows-covered-control-edge",
                    withoutNet.pixelColor(seam)==QColor("#b5d7dd")&&darkest(withNet)+55<darkest(withoutNet));
                withNet.save(workflowOutput_+"/inspect_faces-covered-edge.png");
                for(int side:{1,-1}){
                    auto sloped=std::make_shared<fs::ModelSnapshot>(*overlap);
                    for(int i=0;i<4;++i){
                        auto& point=sloped->points[sample->points.size()+i].position;
                        const bool left=i==0||i==3;
                        point.x=left?-.75:1.75;
                        point.y=side*(left?1.2:-.6);
                    }
                    view->setSnapshot(sloped);view->finishPresentation();view->fit();view->setControlNetVisible(false);
                    const auto isDark=[&](const QImage& image){
                        const QPoint pixel=(at(1,.5)*image.devicePixelRatio()).toPoint();
                        return std::min(image.pixelColor(pixel).lightness(),
                                        image.pixelColor(pixel-QPoint(1,0)).lightness())<160;
                    };
                    const auto exported=view->image();
                    const auto deviceScale=view->devicePixelRatioF();
                    QImage screen(QSize(qRound(view->width()*deviceScale),qRound(view->height()*deviceScale)),QImage::Format_RGB32);
                    screen.setDevicePixelRatio(deviceScale);
                    view->render(&screen);
                    QImage printed(view->size(),QImage::Format_RGB32);
                    printed.fill(Qt::white);
                    {
                        QPainter painter(&printed);
                        painter.drawPicture(QPoint(0,0),view->printPicture(2.));
                    }
                    const QString detail=side>0?"near-border":"covered-border";
                    workflowCase("inspect-faces-sloped-"+detail,
                        isDark(screen)==(side>0)&&isDark(exported)==(side>0)&&isDark(printed)==(side>0));
                    screen.save(workflowOutput_+"/inspect-faces-sloped-"+detail+".png");
                }
                view->setSnapshot(sample);view->finishPresentation();view->fit();
            }
            // Do not count legend swatches: inspect the middle of each actual edge.
            auto nearColor=[&](const QImage& image,double x,double z,QColor color){const QPoint pt=(at(x,z)*image.devicePixelRatio()).toPoint();
                for(int dx=-2;dx<=2;++dx)for(int dy=-9;dy<=9;++dy){const auto c=image.pixelColor(pt+QPoint(dx,dy));
                    if(abs(c.red()-color.red())+abs(c.green()-color.green())+abs(c.blue()-color.blue())<70)return true;}return false;};
            const auto mouse=[&](QEvent::Type type,QPointF point,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
                QMouseEvent event(type,point,point,
                    type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);
                QApplication::sendEvent(view,&event);
            };
            if(!view->selectDisplayMode("wireframe"))return;
            view->setControlNetVisible(true);
            const auto linesImage=view->image(2.);
            const QColor ordinary("#66857d"),creased("#ac4a00");
            const bool boundary=nearColor(linesImage,0,.5,ordinary);
            const bool loose=nearColor(linesImage,3,.5,ordinary);
            const bool crease=nearColor(linesImage,1,.5,creased);
            workflowCase("wireframe-edge-colors-follow-crease-flag",boundary&&loose&&crease,
                         QString("boundary=%1, loose=%2, crease=%3").arg(boundary).arg(loose).arg(crease));
            {
                auto symmetric=std::make_shared<fs::ModelSnapshot>(*sample);
                symmetric->bothSides=true;
                for(auto& point:symmetric->points)
                    point.position.y=1+point.position.z;
                HullView plan;
                plan.setAttribute(Qt::WA_DontShowOnScreen);
                plan.resize(640,360);
                plan.setStudioAppearance(true);
                plan.setAnimationsEnabled(false);
                plan.setProjection(HullProjection::Plan);
                plan.setSnapshot(symmetric);
                plan.selectDisplayMode("wireframe");
                plan.setControlNetVisible(true);
                plan.setSelectionKind(HullEntity::Edge);
                plan.fit();
                plan.finishPresentation();
                const auto coverage=[&](const QImage& image,double x){
                    const auto pixel=[&](double y){return (plan.project({x,y,0})*image.devicePixelRatio()).toPoint();};
                    const auto a=pixel(-1.15),b=pixel(-1.85);
                    const auto background=image.pixelColor(4,4);
                    const int low=std::min(a.y(),b.y()),high=std::max(a.y(),b.y());
                    int painted=0;
                    for(int y=low;y<=high;++y){
                        for(int dx=-2;dx<=2;++dx){
                            const auto ink=image.pixelColor(a.x()+dx,y);
                            if(std::abs(ink.red()-background.red())+std::abs(ink.green()-background.green())+
                               std::abs(ink.blue()-background.blue())<20)continue;
                            ++painted;
                            break;
                        }
                    }
                    return double(painted)/(high-low+1);
                };
                bool patterns=true;
                QJsonObject samples;
                const auto checkPatterns=[&](const QString& key){
                    constexpr qreal dpr=2.;
                    QImage screen(plan.size()*dpr,QImage::Format_RGB32);
                    screen.setDevicePixelRatio(dpr);
                    plan.render(&screen);
                    const auto solid=coverage(screen,0),dash=coverage(screen,1);
                    samples[key]=QJsonArray{solid,dash};
                    patterns&=solid>.98&&dash>.35&&dash<.9;
                };
                checkPatterns("current");
                for(const auto& palette:fs::presentation::hullReviewPalettes){
                    plan.setPalettePreview(palette.id);
                    checkPatterns(QString::fromLatin1(palette.key));
                }
                workflowArtifacts_["mirrored_edge_ink_coverage"]=samples;
                workflowCase("wireframe-mirrored-edges-follow-crease-pattern",patterns&&
                    plan.entityAt(plan.project({0,-1.5,0}))==11&&plan.entityAt(plan.project({1,-1.5,0}))==12);
            }
            {
                for(int kind=1;kind<=4;++kind)view->setSectionVisible(kind,true);
                const auto wireframe=view->image();
                auto guides=std::make_shared<fs::ModelSnapshot>(*sample);
                ++guides->revision;
                for(int kind=1;kind<=4;++kind){
                    fs::Section section;
                    section.kind=kind;
                    section.color=0x3520d0*kind;
                    section.paths={{{.3,0,.12*kind},{2.7,0,.12*kind}}};
                    guides->sections.append(section);
                }
                const auto path=[](double z){return fs::SectionSpline{{{.3,0,z},{2.7,0,z}},{true,true}};};
                guides->showControlCurves=guides->showFlowlines=guides->showMarkers=true;
                guides->controlCurves.append(fs::AuxiliaryCurve{31,{},0x991174,path(.6)});
                guides->flowlines.append(fs::AuxiliaryCurve{32,{},0x227736,path(.72)});
                guides->markers.append(fs::ReferenceMarker{0,true,0x223973,path(.84)});
                view->setSnapshot(guides);view->finishPresentation();
                workflowCase("wireframe-still-displays-auxiliary-lines",view->image()!=wireframe);
                view->setSelectionKind(HullEntity::Edge);
                workflowCase("wireframe-keeps-boundary-crease-and-loose-edge-pickable",
                    view->entityAt(at(0,.5))==11&&view->entityAt(at(1,.5))==12&&view->entityAt(at(3,.5))==14);
                const auto colored=view->image();
                const auto sectionColor=QColor::fromRgb(fs::presentation::hullSectionRgb);
                const auto sectionRaster=view->image(3.);
                workflowCase("wireframe-shares-section-color",
                    nearColor(sectionRaster,1.65,.24,sectionColor)&&nearColor(sectionRaster,1.65,.48,sectionColor));
                const auto hasSwatch=[](const QImage& image,QColor ink){
                    const auto ratio=image.devicePixelRatio();
                    const int bottomBand=qMin(image.height(),qRound(28*ratio));
                    for(int y=image.height()-bottomBand;y<image.height();++y){
                        int run=0;
                        for(int x=0;x<image.width();++x){
                            run=image.pixelColor(x,y)==ink?run+1:0;
                            if(run>=qRound(30*ratio))return true;
                        }
                    }
                    return false;
                };
                view->setControlNetVisible(false);
                const bool swatchWithNetOff=hasSwatch(view->image(3.),sectionColor);
                for(int kind=1;kind<=4;++kind)view->setSectionVisible(kind,false);
                const bool noSwatchWithSectionsOff=!hasSwatch(view->image(3.),sectionColor);
                view->setSectionVisible(4,true);
                workflowCase("wireframe-section-legend-follows-visible-sections",
                    hasSwatch(sectionRaster,sectionColor)&&swatchWithNetOff&&noSwatchWithSectionsOff&&
                    hasSwatch(view->image(3.),sectionColor));
                for(int kind=1;kind<=4;++kind)view->setSectionVisible(kind,true);
                view->setControlNetVisible(true);
                workflowCase("wireframe-auxiliary-colors-and-sections-are-not-edges",
                    nearColor(colored,1.65,.6,QColor::fromRgb(fs::presentation::hullControlCurve.rgb))&&
                    nearColor(colored,1.65,.72,QColor::fromRgb(fs::presentation::hullFlowline.rgb))&&
                    view->entityAt(at(1.65,.24))==0&&view->entityAt(at(1.65,.6))==0&&
                    view->entityAt(at(1.65,.72))==0);
                {
                    auto classified=std::make_shared<fs::ModelSnapshot>(*guides);
                    ++classified->revision;
                    classified->overlay.present=true;
                    classified->overlay.pointSize=3;
                    classified->points[1].vertexType=1;
                    classified->points[2].vertexType=2;
                    classified->points[3].vertexType=3;
                    classified->points[4].leak=true;
                    const bool grid=view->gridVisible();
                    view->setGridVisible(false);
                    view->setSnapshot(classified);
                    view->setSelectedPoint(classified->points[5].id);
                    view->finishPresentation();view->fit();
                    for(const auto& palette:fs::presentation::hullReviewPalettes){
                        view->setPalettePreview(palette.id);
                        constexpr qreal dpr=3.;
                        QImage screen(view->size()*dpr,QImage::Format_RGB32);
                        screen.setDevicePixelRatio(dpr);
                        view->render(&screen);
                        const std::array pointInks{palette.points.regular,palette.points.crease,palette.points.dart,
                                                   palette.points.corner,palette.points.leak,palette.points.selected};
                        bool pointsMatch=true;
                        for(size_t i=0;i<pointInks.size();++i){
                            const auto p=classified->points[i].position;
                            pointsMatch&=nearColor(screen,p.x,p.z,QColor::fromRgb(pointInks[i]));
                        }
                        const auto sectionInk=QColor::fromRgb(palette.lines.section);
                        const bool edgesMatch=nearColor(screen,0,.5,QColor::fromRgb(palette.lines.edge))&&
                            nearColor(screen,1,.5,QColor::fromRgb(palette.lines.crease));
                        const bool curvesMatch=nearColor(screen,1.65,.24,sectionInk)&&
                            nearColor(screen,1.65,.60,QColor::fromRgb(palette.lines.controlCurve))&&
                            nearColor(screen,1.65,.72,QColor::fromRgb(palette.lines.flowline));
                        const bool legendMatches=hasSwatch(screen,sectionInk);
                        workflowCase("palette-inks-match-"+QString::fromLatin1(palette.key),
                            pointsMatch&&edgesMatch&&curvesMatch&&legendMatches,
                            QString("points=%1, edges=%2, curves=%3, legend=%4")
                                .arg(pointsMatch).arg(edgesMatch).arg(curvesMatch).arg(legendMatches));
                    }
                    view->setPalettePreview(fs::presentation::HullPalettePreview::Current);
                    view->setSelectedPoint(0);
                    view->setGridVisible(grid);
                }
                auto curves=std::make_shared<fs::ModelSnapshot>(*guides);
                ++curves->revision;
                curves->controlCurves.append(fs::AuxiliaryCurve{33,{},0x991174,path(.40)});
                curves->flowlines.append(fs::AuxiliaryCurve{34,{},0x227736,path(.28)});
                view->setSnapshot(curves);view->finishPresentation();view->selectDisplayMode("wireframe");
                auto stroke=[&](double from,double to,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
                    mouse(QEvent::MouseButtonPress,at(1.45,from),modifiers);
                    mouse(QEvent::MouseMove,at(1.45,(from+to)/2),modifiers);
                    mouse(QEvent::MouseButtonRelease,at(1.45,to),modifiers);
                };
                for(const auto kind:{HullEntity::Curve,HullEntity::Flowline}){
                    const bool flow=kind==HullEntity::Flowline;
                    const QString prefix=flow?"flowline-":"control-curve-";
                    const fs::EntityId upper=flow?32:31,lower=flow?34:33;
                    const double z=flow?.72:.60;
                    view->setSelectionKind(kind);
                    mouse(QEvent::MouseButtonPress,at(1.45,.12));
                    mouse(QEvent::MouseMove,at(1.45,.94));
                    const auto preview=view->grab().toImage();
                    preview.save(workflowOutput_+"/"+prefix+"stroke-preview.png");
                    const bool highlighted=nearColor(preview,2.25,z,QColor("#a04322"));
                    workflowCase(prefix+"stroke-highlight-before-release",
                        view->selectedEntities().isEmpty()&&highlighted,
                        QString("selected=%1 highlighted=%2 pixel=%3,%4").arg(view->selectedEntities().size()).arg(highlighted)
                            .arg(at(2.25,z).x()).arg(at(2.25,z).y()));
                    mouse(QEvent::MouseButtonRelease,at(1.45,.94));
                    workflowCase(prefix+"stroke-selects-only-active-curve-type",view->selectedEntities()==QSet<fs::EntityId>{upper,lower});
                    mouse(QEvent::MouseButtonPress,at(1.45,z));mouse(QEvent::MouseButtonRelease,at(1.45,z));
                    workflowCase(prefix+"click-still-selects-one",view->selectedEntities()==QSet<fs::EntityId>{upper});
                    stroke(.15,.47,Qt::ControlModifier);
                    workflowCase(prefix+"stroke-adds-to-selection",view->selectedEntities()==QSet<fs::EntityId>{upper,lower});
                    mouse(QEvent::MouseButtonPress,at(1.45,.5));mouse(QEvent::MouseMove,at(1.45,.93));
                    QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                    QApplication::sendEvent(view,&escape);
                    mouse(QEvent::MouseButtonRelease,at(1.45,.93));
                    workflowCase(prefix+"stroke-escape-preserves-selection",view->selectedEntities()==QSet<fs::EntityId>{upper,lower});
                }
                auto hidden=std::make_shared<fs::ModelSnapshot>(*curves);
                ++hidden->revision;
                hidden->showControlCurves=hidden->showFlowlines=false;
                view->setSnapshot(hidden);view->finishPresentation();
                bool hiddenIgnored=true;
                for(const auto kind:{HullEntity::Curve,HullEntity::Flowline}){
                    view->setSelectionKind(kind);stroke(.12,.94);hiddenIgnored&=view->selectedEntities().isEmpty();
                }
                workflowCase("curve-stroke-ignores-hidden-curves",hiddenIgnored);
                view->setSnapshot(sample);view->finishPresentation();
            }
            for(const auto& mode:{QStringLiteral("inspect_faces"),QStringLiteral("wireframe")}){
                view->selectDisplayMode("wireframe");
                view->setSelectionKind(HullEntity::Point);
                view->setSelectedPoints({1});
                view->setControlNetVisible(false);
                view->selectDisplayMode(mode);
                const auto withoutNet=view->image();
                workflowCase(mode+"-keeps-selected-point-with-net-off",
                    view->selectedPoints()==QSet<fs::EntityId>{1}&&nearColor(withoutNet,0,0,QColor("#e06519")));
                view->setControlNetVisible(true);
                const auto withNet=view->image();
                const auto target=at(1,1).toPoint();
                const QRect area(target-QPoint(3,3),QSize(7,7));
                workflowCase(mode+"-shows-unselected-net-points",
                    withNet.copy(area)!=withoutNet.copy(area)&&nearColor(withNet,0,0,QColor("#e06519")));
                withNet.save(workflowOutput_+"/"+mode+"-control-points.png");
                view->setSelectedPoints({});
            }
            view->selectDisplayMode("wireframe");
            view->setSelectionKind(HullEntity::Layer);
            mouse(QEvent::MouseButtonPress,at(.5,.5));mouse(QEvent::MouseButtonRelease,at(.5,.5));
            workflowCase("layer-mode-click-selects-all-visible-faces-in-layer",
                view->entityAt(at(.5,.5))==1&&view->selectedEntities()==QSet<fs::EntityId>{101,102});
            view->setSelectedEntities(HullEntity::Face,{});
            const auto sweep=[&](HullEntity kind,QSet<fs::EntityId> expected){view->selectDisplayMode(kind==HullEntity::Face?"inspect_faces":"wireframe");
                if(kind==HullEntity::Edge)view->setSelectionKind(kind);
                if(view->selectionKind()!=kind)return false;
                mouse(QEvent::MouseButtonPress,at(-.1,.5));mouse(QEvent::MouseMove,at(1.5,.5));mouse(QEvent::MouseButtonRelease,at(2.7,.65));
                return view->selectedEntities()==expected;};
            workflowCase("stroke-selects-crossed-edges-only",sweep(HullEntity::Edge,{11,12,13}));
            workflowCase("stroke-selects-crossed-faces-only",sweep(HullEntity::Face,{101,102}));
            mouse(QEvent::MouseButtonPress,at(.1,.4));mouse(QEvent::MouseMove,at(.9,.4));
            QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(view,&esc);mouse(QEvent::MouseButtonRelease,at(.9,.4));
            workflowCase("cancelled-stroke-preserves-selection",view->selectedEntities()==QSet<fs::EntityId>{101,102});
            // Both adjacent faces share vertices; an axis drag must submit each vertex once.
            auto dragAxis=[&](double x,double z,const QSet<fs::EntityId>& expected){
                QVector<fs::PointMove> moved;view->onPointsMoved=[&](auto v){moved=v;};
                const auto handle=at(x,z)+QPointF(45,0);mouse(QEvent::MouseButtonPress,handle);
                mouse(QEvent::MouseMove,handle+QPointF(24,0));mouse(QEvent::MouseButtonRelease,handle+QPointF(24,0));
                view->onPointsMoved={};QSet<fs::EntityId> ids;
                for(const auto& m:moved){ids.insert(m.id);const auto p=sample->points[int(m.id)-1].position;
                    if(m.position.x<=p.x||m.position.y!=p.y||m.position.z!=p.z)return false;}
                return moved.size()==expected.size()&&ids==expected;
            };
            view->setControlNetVisible(false);
            const auto noHandles=view->grab().toImage();
            const bool hiddenDragIgnored=dragAxis(1,.5,{});
            view->setSelectedEntities(HullEntity::Face,{101,102});
            view->setControlNetVisible(true);
            const auto withHandles=view->grab().toImage();
            const auto hasAxisInk=[&](const QImage& image){
                const auto atHandle=((at(1,.5)+QPointF(45,0))*image.devicePixelRatio()).toPoint();
                const QRect area=QRect(atHandle-QPoint(5,4),QSize(11,9)).intersected(image.rect());
                for(int y=area.top();y<=area.bottom();++y)
                    for(int x=area.left();x<=area.right();++x)
                        if(const auto ink=image.pixelColor(x,y);ink==QColor("#ac3244")||ink==QColor("#ed384e"))return true;
                return false;
            };
            workflowCase("mesh-transform-handle-requires-visible-control-net",hiddenDragIgnored&&
                !hasAxisInk(noHandles)&&hasAxisInk(withHandles));
            workflowCase("selected-faces-axis-moves-unique-vertices",dragAxis(1,.5,{1,2,3,5,6,7}));
            view->setSelectedEntities({101});
            mouse(QEvent::MouseButtonPress,at(1.25,.3),Qt::ControlModifier);
            mouse(QEvent::MouseMove,at(1.55,.3),Qt::ControlModifier);
            mouse(QEvent::MouseButtonRelease,at(1.8,.3),Qt::ControlModifier);
            workflowCase("ctrl-stroke-adds-face",view->selectedEntities()==QSet<fs::EntityId>{101,102});
            view->selectDisplayMode("wireframe");view->setSelectionKind(HullEntity::Edge);view->setSelectedEntities({11});
            workflowCase("selected-edge-axis-moves-both-ends",dragAxis(0,.5,{1,5}));
            mouse(QEvent::MouseButtonPress,at(1.25,.2),Qt::ControlModifier);
            mouse(QEvent::MouseMove,at(1.85,.2),Qt::ControlModifier);
            mouse(QEvent::MouseButtonRelease,at(2.2,.2),Qt::ControlModifier);
            workflowCase("ctrl-stroke-adds-edge",view->selectedEntities()==QSet<fs::EntityId>{11,13});
            view->selectDisplayMode("inspect_faces");
            view->selectDisplayMode("wireframe");
            workflowCase("mesh-exit-restores-picker-if-unchanged",view->selectionKind()==HullEntity::Edge);
            view->selectDisplayMode("inspect_faces");
            view->setControlNetVisible(false);
            view->setSelectionKind(HullEntity::Edge);
            mouse(QEvent::MouseButtonPress,at(0,.5));mouse(QEvent::MouseButtonRelease,at(0,.5));
            const bool pickedEdge=view->selectedEntities()==QSet<fs::EntityId>{11};
            view->setSelectedEntities(HullEntity::Edge,{});
            view->setSelectionKind(HullEntity::Point);
            mouse(QEvent::MouseButtonPress,at(0,0));mouse(QEvent::MouseButtonRelease,at(0,0));
            workflowCase("mesh-picks-edges-and-points-without-leaving-display-mode",
                pickedEdge&&view->selectedPoints()==QSet<fs::EntityId>{1}&&view->displayModeKey()=="inspect_faces");
            view->selectDisplayMode("wireframe");
            view->setControlNetVisible(true);
            view->setSelectionKind(HullEntity::Point);
            view->setSelectedPoints({1});
            mouse(QEvent::MouseButtonPress,at(.8,.2),Qt::ControlModifier);
            mouse(QEvent::MouseMove,at(1.1,.1),Qt::ControlModifier);
            mouse(QEvent::MouseButtonRelease,at(1.2,-.1),Qt::ControlModifier);
            workflowCase("ctrl-box-keeps-point-outside-box",view->selectedPoints()==QSet<fs::EntityId>{1,2});
            // Dense curved panel. Pan across tile boundaries and return along the same track.
            auto dense=std::make_shared<fs::ModelSnapshot>();
            dense->documentId="dense-pan";dense->layers.append(fs::Layer{1,"shell"});
            constexpr int cols=160,rows=64;
            for(int z=0;z<=rows;++z)for(int x=0;x<=cols;++x){
                fs::EntityId id=1+z*(cols+1)+x;
                dense->points.append(fs::ControlPoint{id,{double(x),double(z*z)/rows/5,double(z)}});
                if(z && x)dense->faces.append({id,1,{id-cols-2,id-cols-1,id,id-1}});
            }
            view->resize(960,540);view->setProjection(HullProjection::Perspective);
            view->setSnapshot(dense);view->fit();view->finishPresentation();
            if(!view->selectDisplayMode("inspect_faces"))return;
            QImage frame(view->size(),QImage::Format_RGB32);view->render(&frame);
            const QImage startFrame=frame.copy();
            const auto initialBuilds=view->viewSettingsEvidence()["face_projection_builds"].toInteger();
            const auto origin=view->project({0,0,0});
            auto pos=QPointF(200,180);
            auto rightDrag=[&](QEvent::Type type){
                QMouseEvent event(type,pos,pos,type==QEvent::MouseMove?Qt::NoButton:Qt::RightButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::RightButton,Qt::NoModifier);
                QApplication::sendEvent(view,&event);
            };
            QVector<double> times;
            rightDrag(QEvent::MouseButtonPress);
            bool shifted=false;
            double rasterDifference=0;
            for(int i=0;i<80;++i){
                pos+=(i<40?QPointF(9,3):QPointF(-9,-3));
                QElapsedTimer timer;timer.start();rightDrag(QEvent::MouseMove);view->render(&frame);
                times.append(timer.nsecsElapsed()/1e6);
                if(i==39){
                    shifted=QLineF(origin+QPointF(360,120),view->project({0,0,0})).length()<.01 && frame!=startFrame;
                    const auto dpr=view->devicePixelRatioF();
                    const auto reference=view->image(dpr);
                    QImage physical(reference.size(),QImage::Format_RGB32);physical.setDevicePixelRatio(dpr);
                    view->render(&physical);
                    int samples=0;
                    for(int y=qCeil(45*dpr);y<physical.height()-40*dpr;y+=2)for(int x=10;x<physical.width()-10;x+=2){
                        rasterDifference+=std::abs(qGray(reference.pixel(x,y))-qGray(physical.pixel(x,y)));
                        ++samples;
                    }
                    workflowArtifacts_["dense_pan_dpr"]=dpr;
                    physical.save(workflowOutput_+"/pan-cached.png");
                    reference.save(workflowOutput_+"/pan-reference.png");
                    rasterDifference/=samples;
                }
            }
            rightDrag(QEvent::MouseButtonRelease);
            workflowCase("dense-pan-reuses-face-projections",initialBuilds>0 &&
                initialBuilds==view->viewSettingsEvidence()["face_projection_builds"].toInteger());
            workflowCase("dense-pan-matches-full-render",rasterDifference<1.5,QString::number(rasterDifference));
            workflowCase("dense-coverage-pan-round-trip",shifted && frame==startFrame);
            std::sort(times.begin(),times.end());
            workflowArtifacts_["dense_coverage_pan_ms"]=QJsonObject{{"faces",dense->faces.size()},
                {"frames",times.size()},{"median",times[40]},{"p95",times[75]},{"max",times.last()}};
            orbitFaces(view,"dense",dense->faces.size());
            view=shipView;
        }
        // Production picking receives local mouse events on this private view.
        // Exercise point, edge and face selection with the same modifier.
        HullView* picking=nullptr;for(auto* v:views_)if(v->projection()==HullProjection::Body)picking=v;
        if(picking){
            picking->setControlNetVisible(true);picking->setFillVisible(false);picking->finishPresentation();picking->fit();
            const auto click=[&](QPointF p,Qt::KeyboardModifiers mods){
                QMouseEvent press(QEvent::MouseButtonPress,p,p,Qt::LeftButton,Qt::LeftButton,mods);QApplication::sendEvent(picking,&press);
                QMouseEvent release(QEvent::MouseButtonRelease,p,p,Qt::LeftButton,Qt::NoButton,mods);QApplication::sendEvent(picking,&release);
                QKeyEvent up(QEvent::KeyRelease,mods.testFlag(Qt::ShiftModifier)?Qt::Key_Shift:Qt::Key_Control,Qt::NoModifier);QApplication::sendEvent(picking,&up);
            };
            for(auto kind:{HullEntity::Point,HullEntity::Edge,HullEntity::Face}){
                setSelectionKind(kind);picking->setSelectionKind(kind);selectPoints({});bool verified=false;
                for(int y=12;y<picking->height()-12&&!verified;y+=9)for(int x=12;x<picking->width()-12&&!verified;x+=9){
                    const QPoint at(x,y);auto id=picking->entityAt(at);if(!id)continue;
                    click(at,Qt::NoModifier);click(at,Qt::NoModifier);
                    if(!pointPopup_||!pointPopup_->isVisible())continue;
                    auto* layers=pointPopup_->findChild<QLabel*>(kind==HullEntity::Point?"PointLayers":"EntityLayers");
                    auto* count=pointPopup_->findChild<QLabel*>("EntityCount");auto* crease=pointPopup_->findChild<QLabel*>("EdgeCrease");
                    if(!layers||!layers->isVisible())continue;
                    QSet<fs::EntityId> ids;int n=0;bool sharp=false;fs::EntityId a=0,b=0;
                    if(kind==HullEntity::Edge)for(const auto& e:model->edges)if(e.id==id){a=e.a;b=e.b;sharp=e.crease;break;}
                    for(const auto& f:model->faces){bool match=kind==HullEntity::Point?f.points.contains(id):kind==HullEntity::Face&&f.id==id;
                        if(kind==HullEntity::Edge){int i=f.points.indexOf(a),j=f.points.indexOf(b);match=i>=0&&j>=0&&(abs(i-j)==1||abs(i-j)==f.points.size()-1);}
                        if(match){ids.insert(f.layer);n=kind==HullEntity::Face?int(f.points.size()):n+1;}}
                    QStringList names;for(const auto& l:model->layers)if(ids.contains(l.id))names<<layerDisplayName(l);
                    verified=layers->text()==(names.isEmpty()?uiText("无"):names.join("\n"))&&(kind==HullEntity::Point||(count->isVisible()&&count->text().toInt()==n&&crease->isVisible()==(kind==HullEntity::Edge)&&(kind!=HullEntity::Edge||crease->text()==uiText(sharp?"是":"否"))));
                    if(verified&&kind==HullEntity::Point){
                        auto* type=pointPopup_->findChild<QComboBox*>();
                        auto* name=pointPopup_->findChild<QLineEdit*>("PointName");
                        const auto titles=layers->parentWidget()->findChildren<QLabel*>("EntityPropertyTitle");
                        const auto title=std::find_if(titles.cbegin(),titles.cend(),[layers](const auto* label){
                            return label->buddy()==layers;
                        });
                        if(!type||!name||title==titles.cend())throw std::runtime_error("Missing point attributes");
                        const auto previousLanguage=uiLanguage();
                        const auto previousPreferences=preferences_;
                        const auto previousShortcut=languageShortcut_->isEnabled();
                        auto previousStore=std::move(preferencesStore_);
                        preferencesStore_=std::make_unique<PreferencesStore>(workflowOutput_+"/point-language-preferences.json");
                        languageShortcut_->setEnabled(true);
                        if(!setUiLanguage("en").isEmpty())throw std::runtime_error("Cannot start the language check in English");
                        const int draftType=(type->currentIndex()+1)%4;
                        const QString draftName=QStringLiteral("Draft point name");
                        type->setCurrentIndex(draftType);
                        name->setText(draftName);
                        // Open the real combo popup and send the configured chord to its list.
                        type->showPopup();
                        for(const auto& option:uiLanguageChoices()){
                            const auto next=option.toObject()["id"].toString();
                            const auto current=uiLanguage();
                            preferencesStore_->save({{"quick_language_enabled",true},
                                {"quick_language_first",current},
                                {"quick_language_second",next}});
                            QKeyEvent press(QEvent::KeyPress,Qt::Key_L,Qt::ControlModifier|Qt::ShiftModifier,"l");
                            const bool popupOpened=type->view()->isVisible();
                            QApplication::sendEvent(type->view(),&press);
                            const QStringList keys{"普通点","折痕点","尖点","角点"};
                            bool items=type->count()==keys.size();
                            for(int i=0;i<keys.size()&&items;++i)items=type->itemText(i)==uiText(keys[i]);
                            QStringList localizedNames;
                            for(const auto& l:model->layers)if(ids.contains(l.id))localizedNames<<layerDisplayName(l);
                            const auto layerText=localizedNames.isEmpty()?QString::fromUtf8(uiText("无")):localizedNames.join('\n');
                            workflowCase("point-properties-language-"+next,uiLanguage()==next&&popupOpened&&
                                type->view()->isVisible()&&items&&type->currentIndex()==draftType&&
                                type->currentText()==uiText(keys[draftType])&&name->text()==draftName&&
                                (*title)->text()==uiText("所属图层")&&layers->text()==layerText&&
                                session_.model()==model,
                                QString("language=%1 popup=%2 selection=%3").arg(uiLanguage()).arg(type->view()->isVisible()).arg(type->currentIndex()));
                        }
                        type->hidePopup();
                        preferencesStore_=std::move(previousStore);
                        preferences_=previousPreferences;
                        languageShortcut_->setEnabled(previousShortcut);
                        activatePreferences(preferences_);
                        setUiLanguage(previousLanguage);
                        const auto* point=model->point(id);
                        pointPopup_->refreshProperties(point->name,point->vertexType);
                    }
                }
                const QString entity=kind==HullEntity::Point?"point":kind==HullEntity::Edge?"edge":"face";
                workflowCase("repeat-click-properties-"+entity,verified);
                if(verified){
                    QList<QImage> icons;
                    for(const auto* icon:pointPopup_->findChildren<QLabel*>("EntityPropertyIcon")){
                        if(icon->isVisible()&&!icon->pixmap().isNull())
                            icons.append(icon->pixmap().toImage());
                    }
                    const int expected=kind==HullEntity::Face?2:3;
                    bool distinct=icons.size()==expected;
                    for(qsizetype i=0;i<icons.size();++i)
                        for(qsizetype j=0;j<i;++j)
                            distinct&=icons[i]!=icons[j];
                    QStringList titles;
                    bool titlesFit=true;
                    QList<QRect> rows;
                    for(const auto* title:pointPopup_->findChildren<QLabel*>("EntityPropertyTitle")){
                        if(!title->isVisible())continue;
                        titles.append(title->text());
                        titlesFit&=title->fontMetrics().horizontalAdvance(title->text())<=title->contentsRect().width();
                        if(const auto* value=title->buddy())
                            rows.append(QRect(title->mapTo(pointPopup_,QPoint{}),title->size()).united(
                                QRect(value->mapTo(pointPopup_,QPoint{}),value->size())));
                    }
                    const QStringList expectedTitles=kind==HullEntity::Point
                        ?QStringList{uiText("名称"),uiText("点类型"),uiText("所属图层")}
                        :kind==HullEntity::Edge
                            ?QStringList{uiText("所属图层"),uiText("相邻面数"),uiText("折痕")}
                            :QStringList{uiText("所属图层"),uiText("顶点数")};
                    const auto image=workflowOutput_+"/"+entity+"-property-icons.png";
                    const bool captured=pointPopup_->grab().save(image);
                    workflowCase(entity+"-property-icons",distinct&&titlesFit&&titles==expectedTitles&&captured,image);
                    bool compact=rows.size()==expected;
                    int bottomPadding=pointPopup_->height();
                    if(!rows.isEmpty())bottomPadding-=rows.constLast().bottom()+1;
                    for(qsizetype row=0;row<rows.size();++row){
                        compact&=pointPopup_->rect().contains(rows[row]);
                        if(row>0)compact&=rows[row].top()-rows[row-1].bottom()-1>=8;
                    }
                    workflowCase(entity+"-property-content-fit",compact&&bottomPadding>=8&&bottomPadding<=14,
                        QStringLiteral("Height %1, bottom padding %2").arg(pointPopup_->height()).arg(bottomPadding));
                }
                if(pointPopup_)pointPopup_->hide();
            }
            for(auto kind:{HullEntity::Point,HullEntity::Edge,HullEntity::Face}){
                setSelectionKind(kind);picking->setSelectionKind(kind);QList<QPair<fs::EntityId,QPointF>> hits;
                const auto collect=[&](fs::Vec3 p){
                    const auto pixel=picking->project(p);if(!picking->rect().adjusted(8,8,-8,-8).contains(pixel.toPoint()))return;
                    const auto id=picking->entityAt(pixel);if(!id)return;
                    for(const auto& hit:hits)if(hit.first==id||QLineF(hit.second,pixel).length()<24)return;
                    hits.append({id,pixel});
                };
                if(kind==HullEntity::Point){for(const auto& point:model->points){collect(point.position);if(hits.size()==2)break;}}
                else if(kind==HullEntity::Edge)for(const auto& edge:model->edges){const auto* a=model->point(edge.a);const auto* b=model->point(edge.b);if(a&&b)collect({(a->position.x+b->position.x)/2,(a->position.y+b->position.y)/2,(a->position.z+b->position.z)/2});if(hits.size()==2)break;}
                else for(const auto& face:model->faces){
                    fs::Vec3 center{};
                    for(const auto id:face.points)if(const auto* point=model->point(id)){
                        center.x+=point->position.x/face.points.size();
                        center.y+=point->position.y/face.points.size();
                        center.z+=point->position.z/face.points.size();
                    }
                    collect(center);if(hits.size()==2)break;
                }
                const QString prefix=kind==HullEntity::Point?"point":kind==HullEntity::Edge?"edge":"face";
                if(hits.size()!=2){workflowCases_.append(QJsonObject{{"name",prefix+"-modifier-picking"},{"status","not_run"},{"message","Fixture has no two distinct pickable targets"}});continue;}
                const auto selected=[&]{return kind==HullEntity::Point?selection_:entitySelection_;};
                const auto selectFirst=[&]{if(kind==HullEntity::Point)selectPoints({hits[0].first});else selectEntities(kind,{hits[0].first});};
                selectFirst();click(hits[1].second,Qt::ControlModifier);
                workflowCase(prefix+"-ctrl-click-adds",selected()==QSet<fs::EntityId>{hits[0].first,hits[1].first});
                click(hits[1].second,Qt::ControlModifier);
                workflowCase(prefix+"-ctrl-click-removes",selected()==QSet<fs::EntityId>{hits[0].first});
                click(hits[1].second,Qt::ShiftModifier);
                workflowCase(prefix+"-shift-click-is-not-additive",selected()==QSet<fs::EntityId>{hits[1].first});
            }
            setSelectionKind(HullEntity::Point);selectPoints({});
        }
        if(!switchMode(view,"fill"))return;
        QList<QImage> otherImages;for(auto* other:views_)if(other!=view)otherImages.append(other->image());
        const auto lightBefore=view->light();root=menu();auto* wide=action(root,"focal_mm",28);if(!wide)return;wide->trigger();root->hide();
        workflowCase("wide-menu-selects-28-not-legacy-20",view->focalLength()==28);
        for(int focal:{50,90,130,200}){root=menu();auto* a=action(root,"focal_mm",focal);if(!a)return;a->trigger();root->hide();workflowCase("lens-action-"+QString::number(focal),view->focalLength()==focal);}
        view->image().save(workflowOutput_+"/before-light.png");
        root=menu();auto* open=action(root,"view_operation","light_settings");if(!open)return;open->trigger();root->hide();QApplication::processEvents();
        QList<QDialog*> candidates;for(auto* dialog:findChildren<QDialog*>())if(dialog->property("view_operation")=="light_dialog"&&dialog->property("light_projection").toInt()==int(HullProjection::Perspective))candidates.append(dialog);
        if(candidates.size()!=1){missing("light-dialog-unavailable");return;}auto* dialog=candidates[0];
        auto field=[&](const QString& key)->QWidget*{QList<QWidget*> found;for(auto* w:dialog->findChildren<QWidget*>())if(w->property("light_field")==key)found.append(w);if(found.size()!=1){missing("light-field-unavailable:"+key);return nullptr;}return found[0];};
        auto* enabled=qobject_cast<QCheckBox*>(field("enabled"));QHash<QString,QSpinBox*> fields;
        for(const auto& key:QStringList{"x","y","z","ambient","intensity"}){auto* number=qobject_cast<QSpinBox*>(field(key));if(!number){if(!workflowFinished_)missing("light-number-unavailable:"+key);return;}fields[key]=number;}
        if(!enabled){if(!workflowFinished_)missing("light-checkbox-unavailable");return;}
        workflowCase("opening-light-does-not-change-view",view->light()==lightBefore);
        workflowCase("light-fields-show-actual-values",fields["x"]->value()==lightBefore.direction.x&&fields["y"]->value()==lightBefore.direction.y&&fields["z"]->value()==lightBefore.direction.z&&fields["ambient"]->value()==lightBefore.ambient&&fields["intensity"]->value()==lightBefore.intensity&&enabled->isChecked()==lightBefore.enabled);
        dialog->grab().save(workflowOutput_+"/light-dialog.png");const auto imageBefore=view->image();
        enabled->setChecked(true);fields["x"]->setValue(0);fields["y"]->setValue(0);fields["z"]->setValue(0);fields["ambient"]->setValue(51);fields["intensity"]->setValue(153);
        auto current=view->light();workflowCase("light-fields-update-current-view",current.enabled&&current.direction.x==0&&current.direction.y==0&&current.direction.z==0&&current.ambient==51&&current.intensity==153);
        workflowCase("light-changes-rendered-image",view->image()!=imageBefore);view->image().save(workflowOutput_+"/after-light.png");dialog->grab().save(workflowOutput_+"/light-edited.png");
        const auto lit=view->image();enabled->setChecked(false);
        workflowCase("light-dialog-checkbox-disables-light",!view->light().enabled&&view->image()!=lit);enabled->setChecked(true);
        workflowCase("light-title-close-available",bool(dialog->windowFlags()&Qt::WindowCloseButtonHint));
        dialog->close();workflowCase("closing-keeps-live-light",!dialog->isVisible()&&view->light().ambient==51&&view->light().enabled);
        root=menu();open=action(root,"view_operation","light_settings");if(!open)return;open->trigger();root->hide();QApplication::processEvents();workflowCase("reopening-restores-view-values",dialog->isVisible()&&fields["ambient"]->value()==51&&fields["x"]->value()==0);dialog->close();
        int index=0;bool local=true;for(auto* other:views_)if(other!=view)local&=other->image()==otherImages[index++];workflowCase("camera-and-light-are-view-local",local);
        root=menu();auto* save=action(root,"view_operation","save_image");if(!save)return;
        root->grab().save(workflowOutput_+"/view-menu.png");const auto path=workflowOutput_+"/export.png";const auto expected=view->image();
        bool handled=false;QTimer picker;picker.setInterval(10);QElapsedTimer deadline;deadline.start();
        connect(&picker,&QTimer::timeout,this,[&]{
            auto* file=qobject_cast<QFileDialog*>(frontStudioDialog());
            if(!file||file->property("view_operation")!="save_image_file")return;
            picker.stop();handled=true;file->selectFile(path);QMetaObject::invokeMethod(file,"accept",Qt::DirectConnection);
        });picker.start();save->trigger();root->hide();
        while(!handled&&deadline.elapsed()<10000)QApplication::processEvents(QEventLoop::AllEvents,20);
        if(!handled){finishWorkflow("Missing safe viewport file dialog");return;}
        workflowCase("image-export-includes-selected-lens-and-light",QImage(path)==expected);
        workflowCase("view-settings-do-not-edit-document",session_.model()==model&&session_.modified()==modified&&session_.canUndo()==undo&&session_.canRedo()==redo);
        workflowArtifacts_["view_settings"]=view->viewSettingsEvidence();captureWorkflow("after");session_.save(workflowOutput_+"/unchanged.fbm");
    }catch(const std::exception& e){finishWorkflow(QString::fromUtf8(e.what()));}
}
