#include "studio_question.h"
#include <QToolButton>
// Production-widget audit. Only explicitly requested private startup probes run it.
#include "studio_ui.h"
#include "ui_language.h"
#include <QFontDatabase>
#include "main_window.h"
#include "about_dialog.h"
#include "shortcuts_dialog.h"
#include "tutorial_dialog.h"
#include "exchange_dialog.h"
#include "fbm_encoding_dialog.h"
#include "performance_dialog.h"
#include "hydro_dialog.h"
#include "plates_dialog.h"
#include "calculation_layers.h"
#include "section_dialog.h"
#include "station_template_dialog.h"
#include "mold_tooling_dialog.h"
#include "project_dialog.h"
#include "preferences_dialog.h"
#include "recovery_dialog.h"
#include "light_dialog.h"
#include "window_chrome_probe.h"
#include "ui_copy_probe.h"
#include "message_lifecycle_probe.h"
#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QAbstractSpinBox>
#include <QTabWidget>
#include <QTableView>
#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QEnterEvent>
#include <QMessageBox>
#include <QMenu>
#include <QMouseEvent>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QStyleOptionButton>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QAbstractItemView>
#include <algorithm>
#include <stdexcept>

void MainWindow::auditCloseControls(){
    if(!startupProbe_||!session_.ready()||session_.busy()){finishWorkflow("Private close audit needs an idle model");return;}
    qApp->setQuitOnLastWindowClosed(false);
    MessageLifecycleProbe messageLifecycle;
    const auto original=session_.model();const bool modified=session_.modified();
    QJsonArray rows;QDir().mkpath(workflowOutput_+"/views");
    const auto clippedLabels=[](QDialog* dialog){
        QJsonArray issues;
        for(auto* label:dialog->findChildren<QLabel*>()){
            if(label->window()!=dialog||!label->isVisibleTo(dialog)||!label->wordWrap()||label->text().isEmpty()||
               label->textFormat()==Qt::RichText||(label->textFormat()==Qt::AutoText&&Qt::mightBeRichText(label->text())))continue;
            const auto room=label->contentsRect().adjusted(label->margin(),label->margin(),-label->margin(),-label->margin());
            const auto ink=label->fontMetrics().boundingRect(QRect(0,0,qMax(1,room.width()),100000),Qt::TextWordWrap,label->text());
            if(ink.height()>room.height()+2||ink.width()>room.width()+2)
                issues.append(QJsonObject{{"name",label->objectName()},{"text",label->text()},
                    {"width",room.width()},{"height",room.height()},{"text_width",ink.width()},{"text_height",ink.height()}});
        }
        return issues;
    };
    auto observe=[&](QDialog* dialog,const QString& scope,bool picture=false){
        dialog->setProperty("studio_private_window_probe",true);
        // QMessageBox::setVisible resets WA_DontShowOnScreen in Qt itself.
        // Explicitly private, transparent test message boxes still use owned HWNDs.
        if(qobject_cast<QMessageBox*>(dialog))dialog->setWindowOpacity(0);
        dialog->setAttribute(Qt::WA_DontShowOnScreen);dialog->ensurePolished();dialog->show();
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        const auto chrome=windowChromeProbe(dialog,workflowOutput_+"/icons/"+QString::number(rows.size()));
        // The native chrome probe deliberately leaves its owned window hidden.
        // Re-show on the private QA desktop before observing actual visibility.
        dialog->show();QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        if(qobject_cast<QMessageBox*>(dialog)&&
            (scope=="confirmation"||scope.startsWith("message-")))
            workflowCase("short-message-default-width-"+scope,dialog->width()>=400);
        if(scope=="station-editor"){
            auto* selection=stationCanvas_->findChild<QToolButton*>("StationEditorSelectionMode");
            auto* placement=stationCanvas_->findChild<QToolButton*>("StationEditorPlacementButton");
            auto* table=dialog->findChild<QTableView*>("StationEditorStations");
            if(selection&&placement&&selection->menu()&&table&&selection->isEnabled()){
                const auto modes=selection->menu()->actions();
                const auto point=std::find_if(modes.cbegin(),modes.cend(),[](const auto* action){
                    return action->objectName()=="StationEditorSelectPoint";
                });
                const auto edge=std::find_if(modes.cbegin(),modes.cend(),[](const auto* action){
                    return action->objectName()=="StationEditorSelectEdge";
                });
                if(point!=modes.cend()&&edge!=modes.cend()){
                    (*edge)->trigger();
                    const bool edgeActive=(*edge)->isChecked()&&stationCanvas_->selectionKind()==HullEntity::Edge&&
                        selection->icon().cacheKey()==(*edge)->icon().cacheKey();
                    (*point)->trigger();
                    workflowCase("station-editor-selection-button-switches-icon-and-mode",edgeActive&&(*point)->isChecked()&&
                        stationCanvas_->selectionKind()==HullEntity::Point&&selection->icon().cacheKey()==(*point)->icon().cacheKey());
                    const auto press=[](QWidget* target,int key){
                        const QString text(QChar(u'0'+key-Qt::Key_0));
                        QKeyEvent overrideEvent(QEvent::ShortcutOverride,key,Qt::NoModifier,text);
                        QApplication::sendEvent(target,&overrideEvent);
                        QKeyEvent event(QEvent::KeyPress,key,Qt::NoModifier,text);
                        QApplication::sendEvent(target,&event);
                    };
                    press(stationCanvas_,Qt::Key_2);
                    const bool edgeKey=(*edge)->isChecked()&&stationCanvas_->selectionKind()==HullEntity::Edge;
                    {
                        QLineEdit input(stationCanvas_);
                        input.show();
                        press(&input,Qt::Key_1);
                        workflowCase("station-editor-number-keys-respect-text-input",
                                     input.text()=="1"&&stationCanvas_->selectionKind()==HullEntity::Edge);
                    }
                    press(stationCanvas_,Qt::Key_1);
                    workflowCase("station-editor-selection-keys-on-canvas",edgeKey&&(*point)->isChecked()&&
                        stationCanvas_->selectionKind()==HullEntity::Point);
                    auto* menu=selection->menu();
                    menu->popup(selection->mapToGlobal(selection->rect().bottomLeft()));
                    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                    press(menu,Qt::Key_2);
                    const bool edgeInMenu=menu->isVisible()&&(*edge)->isChecked()&&stationCanvas_->selectionKind()==HullEntity::Edge;
                    menu->grab().save(workflowOutput_+"/views/station-selection-menu.png");
                    press(menu,Qt::Key_1);
                    workflowCase("station-editor-selection-keys-keep-menu-open",edgeInMenu&&menu->isVisible()&&
                        (*point)->isChecked()&&stationCanvas_->selectionKind()==HullEntity::Point&&
                        menu->property("studio_menu_keycaps").toBool()&&(*point)->text().endsWith("\t1")&&(*edge)->text().endsWith("\t2"));
                    menu->hide();
                }
                const bool initiallyOff=!placement->isChecked()&&placement->text()==uiText("放置控制点");
                placement->click();
                const bool enabled=placement->isChecked()&&stationCanvas_->pointPlacement()&&placement->text()==uiText("放置控制点");
                placement->grab().save(workflowOutput_+"/views/station-placement-checked.png");
                placement->click();
                workflowCase("station-editor-placement-button-toggles",initiallyOff&&enabled&&
                    !placement->isChecked()&&!stationCanvas_->pointPlacement()&&placement->text()==uiText("放置控制点"));
                const auto selectionAt=selection->mapTo(stationCanvas_,QPoint{});
                const auto placementAt=placement->mapTo(stationCanvas_,QPoint{});
                workflowCase("station-editor-mode-buttons-in-canvas-top-left",selection->isVisible()&&placement->isVisible()&&
                    selectionAt.x()>=0&&selectionAt.x()<selection->width()&&selectionAt.y()>=0&&selectionAt.y()<selection->height()&&
                    placementAt.y()==selectionAt.y()&&placementAt.x()>=selectionAt.x()+selection->width());

                int trailing=0;
                int rowY=-1;
                bool horizontal=true;
                const auto tableY=table->mapTo(dialog,QPoint{}).y();
                const auto buttons=dialog->findChildren<QToolButton*>();
                for(auto* command:stationCommands_){
                    const auto button=std::find_if(buttons.cbegin(),buttons.cend(),[command](const auto* tool){
                        return tool->defaultAction()==command;
                    });
                    if(button==buttons.cend()){horizontal=false;break;}
                    const auto at=(*button)->mapTo(dialog,QPoint{});
                    if(rowY<0)rowY=at.y();
                    horizontal=horizontal&&(*button)->isVisible()&&at.y()==rowY&&at.x()>=trailing&&
                        at.y()+(*button)->height()<=tableY;
                    trailing=at.x()+(*button)->width();
                }
                workflowCase("station-editor-edit-commands-visible-in-one-row",horizontal&&!stationCommands_.isEmpty());
            }else workflowCases_.append(QJsonObject{{"name","station-editor-controls"},{"status","not_run"},
                {"reason","The station editor does not have an editable station or matching controls."}});
        }
        if(scope=="plates"){
            auto* tree=dialog->findChild<QTreeWidget*>("PlateLayerTree");
            QSet<qulonglong> listed;
            if(tree)for(int i=0;i<tree->topLevelItemCount();++i)
                listed.insert(tree->topLevelItem(i)->data(0,Qt::UserRole).toULongLong());
            workflowCase("selection-layers-plates",tree&&tree->isVisible()&&listed.size()==original->layers.size()&&
                !listed.contains(0)&&tree->findChildren<QToolButton*>().isEmpty());
            dialog->grab().save(workflowOutput_+"/views/"+scope+"-layer-selection.png");
        }
        if(scope.startsWith("hydro-")||scope=="calculation-addmass"){
            auto* panel=dynamic_cast<CalculationLayers*>(dialog->findChild<QFrame*>("CalculationLayerSelection"));
            const auto checksOnPage=panel?panel->findChildren<QCheckBox*>():QList<QCheckBox*>{};
            QSet<qulonglong> listed;
            for(auto* check:checksOnPage)if(check->isVisible()&&!check->text().isEmpty())
                listed.insert(check->property("calculation_layer_id").toULongLong());
            workflowCase("selection-layers-"+scope,panel&&panel->isVisible()&&listed.size()==original->layers.size()&&
                !listed.contains(0)&&panel->findChildren<QPushButton*>().isEmpty()&&panel->findChildren<QToolButton*>().isEmpty());
            if(scope=="hydro-single"&&checksOnPage.size()>=2){
                auto* first=checksOnPage[0];
                auto* second=checksOnPage[1];
                const auto indicator=[](QCheckBox* check){
                    QStyleOptionButton option;
                    option.initFrom(check);
                    return check->mapToGlobal(check->style()->subElementRect(
                        QStyle::SE_CheckBoxIndicator,&option,check).center());
                };
                const auto start=indicator(first),end=indicator(second);
                const auto send=[first](QEvent::Type type,QPoint at){
                    QMouseEvent event(type,first->mapFromGlobal(at),at,
                        type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(first,&event);
                };
                const auto sweep=[&]{
                    send(QEvent::MouseButtonPress,start);
                    send(QEvent::MouseMove,end);
                    send(QEvent::MouseButtonRelease,end);
                };
                const bool a=first->isChecked(),b=second->isChecked();
                second->setEnabled(false);
                sweep();
                workflowCase("checkbox-sweep-skips-disabled",first->isChecked()!=a&&second->isChecked()==b);
                second->setEnabled(true);
                sweep();
                workflowCase("checkbox-sweep-inverts-mixed-states",first->isChecked()==a&&second->isChecked()!=b);
                second->click();
            }
            QSet<fs::EntityId> occupied;
            for(const auto& face:original->faces)occupied.insert(face.layer);
            for(auto* check:checksOnPage){
                if(occupied.contains(check->property("calculation_layer_id").toULongLong()))continue;
                const auto before=panel->selected();
                const bool wasChecked=check->isChecked();
                check->click();
                const bool toggled=check->isChecked()!=wasChecked&&panel->selected()==before;
                check->click();
                workflowCase("empty-layer-checkbox-"+scope,toggled&&check->isChecked()==wasChecked&&
                    panel->selected()==before&&check->toolTip().contains(uiText("无控制面")));
                break;
            }
            for(auto* check:checksOnPage)
                if(check->isEnabled()&&occupied.contains(check->property("calculation_layer_id").toULongLong())){
                const auto request=[&]{
                    if(auto* hydro=dynamic_cast<HydroDialog*>(dialog))return hydro->inputs();
                    return dynamic_cast<PerformanceDialog*>(dialog)->inputs();
                };
                const auto before=request()["layer_ids"].toArray();
                check->click();const auto after=request()["layer_ids"].toArray();
                check->click();
                workflowCase("selection-changes-solver-request-"+scope,after!=before&&request()["layer_ids"].toArray()==before);
                break;
            }
            dialog->grab().save(workflowOutput_+"/views/"+scope+"-layer-selection.png");
        }
        const bool nonModal=dialog->windowModality()==Qt::NonModal&&!QApplication::activeModalWidget();
        if(scope=="modeling-grid-panel"){
            QComboBox* plane=nullptr;
            for(auto* combo:dialog->findChildren<QComboBox*>())if(combo->property("field")=="plane")plane=combo;
            if(plane&&plane->count()==3){
                const auto active=QApplication::activeWindow();
                QApplication::setActiveWindow(dialog);
                plane->setCurrentIndex(1);
                const auto wheel=[](QWidget* target,int delta){
                    const QPoint position=target->rect().center();
                    QWheelEvent event(position,target->mapToGlobal(position),{},QPoint(0,delta),
                                      Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                    QApplication::sendEvent(target,&event);
                };
                plane->clearFocus();wheel(plane,-120);
                workflowCase("grid-plane-wheel-while-unfocused-keeps-value",!plane->hasFocus()&&plane->currentIndex()==1);
                plane->setCurrentIndex(1);plane->setFocus(Qt::TabFocusReason);wheel(plane,120);
                workflowCase("grid-plane-wheel-while-focused-keeps-value",plane->hasFocus()&&plane->currentIndex()==1);
                plane->setCurrentIndex(1);plane->showPopup();
                auto* view=plane->view();wheel(view->viewport(),-120);
                workflowCase("grid-plane-popup-wheel-does-not-commit-value",view->isVisible()&&plane->currentIndex()==1);
                plane->hidePopup();
                QKeyEvent down(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);
                QApplication::sendEvent(plane,&down);
                workflowCase("grid-plane-keyboard-still-selects",plane->currentIndex()==2);
                QApplication::setActiveWindow(active);
            }else workflowCase("grid-plane-wheel-probe-found-field",false);
        }
        if(scope=="export-stl"){
            QCheckBox* shell=nullptr;
            for(auto* box:dialog->findChildren<QCheckBox*>())
                if(box->property("exchange_field")=="print_shell"&&box->isVisibleTo(dialog))shell=box;
            if(shell){
                QApplication::setActiveWindow(dialog);
                shell->clearFocus();
                const auto idle=shell->grab().toImage();
                shell->setFocus(Qt::TabFocusReason);
                const auto focused=shell->grab().toImage();
                workflowCase("stl-checkbox-focus-draws-no-frame",shell->hasFocus()&&!idle.isNull()&&focused==idle);
                dialog->grab().save(workflowOutput_+"/views/stl-keyboard-focus.png");
                const bool initial=shell->isChecked();
                const auto space=[shell]{
                    QKeyEvent press(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);
                    QKeyEvent release(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier);
                    QApplication::sendEvent(shell,&press);QApplication::sendEvent(shell,&release);
                };
                space();const bool toggled=shell->isChecked()!=initial;
                space();
                workflowCase("stl-checkbox-focus-retains-keyboard-toggle",toggled&&shell->isChecked()==initial);
            }else workflowCase("stl-checkbox-focus-draws-no-frame",false,"STL shell checkbox unavailable");
        }
        if(scope.startsWith("calculation-")||scope.startsWith("hydro-")){
            const bool hydro=scope.startsWith("hydro-");
            QMap<QString,QWidget*> fields;
            QMap<QString,QLabel*> markers;
            for(auto* widget:dialog->findChildren<QWidget*>()){
                const auto key=widget->property(hydro?"field":"performance_field").toString();
                if(!key.isEmpty())fields[key]=widget;
            }
            for(auto* label:dialog->findChildren<QLabel*>()){
                const auto key=label->property("calculation_input_status").toString();
                if(!key.isEmpty())markers[key]=label;
            }
            QPushButton* run=nullptr;
            for(auto* button:dialog->findChildren<QPushButton*>())
                if(button->property(hydro?"hydro_action":"performance_action")=="calculate")run=button;
            bool ready=true,each=!fields.isEmpty()&&fields.keys()==markers.keys();
            for(auto it=markers.cbegin();it!=markers.cend();++it){
                each&=!it.value()->pixmap().isNull()&&!it.value()->accessibleName().isEmpty();
                if(hydro||(fields.contains(it.key())&&fields.value(it.key())->property("calculation_declared_visible").toBool()))
                    ready&=it.value()->property("performance_field_valid").toBool();
            }
            workflowCase("parameter-status-each-"+scope,each);
            workflowCase("calculate-follows-parameter-status-"+scope,run&&run->isEnabled()==ready);
            bool immediate=false;
            QString observedTip;
            for(auto* marker:markers){
                if(!marker->isVisible()||!marker->isEnabled()||marker->toolTip().isEmpty())continue;
                const auto point=marker->rect().center();
                QEnterEvent enter(point,marker->mapTo(dialog,point),marker->mapToGlobal(point));
                QApplication::sendEvent(marker,&enter);
                immediate=QToolTip::isVisible()&&QToolTip::text()==marker->toolTip();
                observedTip=QString("%1 popup=%2 match=%3").arg(marker->property("calculation_input_status").toString())
                    .arg(QToolTip::isVisible()).arg(QToolTip::text()==marker->toolTip());
                QEvent leave(QEvent::Leave);
                QApplication::sendEvent(marker,&leave);
                break;
            }
            workflowCase("parameter-status-tooltip-on-entry-"+scope,immediate,observedTip);
            if(scope=="hydro-table"||scope=="hydro-cross"||scope=="hydro-single"||
               scope=="calculation-addmass"||scope=="calculation-wind"||scope=="calculation-propeller5"){
                const QString key=scope=="hydro-table"?"start":scope=="hydro-cross"?"angles":
                    scope=="hydro-single"?"heel":scope=="calculation-addmass"?"stations":
                    scope=="calculation-wind"?"Edit8":"Edit2";
                auto* field=fields.value(key);
                auto* marker=markers.value(key);
                const bool originallyEnabled=run&&run->isEnabled();
                bool blocked=false;
                if(auto* number=qobject_cast<QDoubleSpinBox*>(field)){
                    if(scope=="hydro-single"||scope=="calculation-propeller5"){
                        auto* edit=number->findChild<QLineEdit*>();
                        const auto saved=edit->text();
                        edit->setText({});
                        QMetaObject::invokeMethod(edit,"textEdited",Qt::DirectConnection,Q_ARG(QString,QString{}));
                        blocked=marker&&!marker->property("performance_field_valid").toBool()&&run&&!run->isEnabled();
                        edit->setText(saved);
                        QMetaObject::invokeMethod(edit,"textEdited",Qt::DirectConnection,Q_ARG(QString,saved));
                    }else{
                        const double saved=number->value();
                        number->setValue(scope=="hydro-table"?number->maximum():scope=="calculation-addmass"?20:
                                         scope=="calculation-wind"?number->maximum():0);
                        blocked=marker&&!marker->property("performance_field_valid").toBool()&&run&&!run->isEnabled();
                        number->setValue(saved);
                    }
                }else if(scope=="hydro-cross"&&field){
                    auto* first=field->findChild<QAbstractButton*>("HydroValueBlock");
                    if(first)first->click();
                    for(auto* row:field->findChildren<QLineEdit*>()){
                        if(!row->property("hydro_list_value").toBool()||!row->isVisibleTo(field))continue;
                        row->clear();
                        blocked=marker&&!marker->property("performance_field_valid").toBool()&&run&&!run->isEnabled();
                        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                        QApplication::sendEvent(row,&escape);
                        break;
                    }
                }else if(auto* edit=qobject_cast<QLineEdit*>(field)){
                    const auto saved=edit->text();edit->setText("10, 0");
                    blocked=marker&&!marker->property("performance_field_valid").toBool()&&run&&!run->isEnabled();
                    edit->setText(saved);
                }
                workflowCase("invalid-edit-blocks-and-restores-"+scope,blocked&&run&&run->isEnabled()==originallyEnabled);
            }
        }
        if(auto* hydro=dynamic_cast<HydroDialog*>(dialog);hydro&&hydro->findChild<QWidget*>("AuxiliaryReportBar")){
            const auto oldSize=hydro->size();
            const QJsonArray files{QJsonObject{{"name","Bonjean.txt"},{"text",""}}};
            const QJsonArray skipped{6.5616798,8.2020998,9.8425198,11.48294,13.12336};
            const auto receiveWarning=[&](const QJsonArray& elevations) {
                hydro->receive(QJsonObject{{"mode","auxiliary"},{"units","imperial"},
                    {"inputs",QJsonObject{{"report","sections"}}},
                    {"auxiliary",QJsonObject{{"status","partial"},{"files",files},
                        {"waterline_leak_z",6.4829397},{"skipped_waterlines",elevations}}}});
            };
            receiveWarning(skipped);
            workflowCase("auxiliary-layout-opens-with-result",hydro->selectAuxiliary(0));
            auto* notice=hydro->findChild<QLabel*>("AuxiliaryReportNotice");
            auto* bar=hydro->findChild<QWidget*>("AuxiliaryReportBar");
            auto* tableStack=hydro->findChild<QWidget*>("AuxiliaryReportStack");
            auto* selector=hydro->findChild<QWidget*>("AuxiliaryReportSelector");
            const auto settle=[] {
                QEventLoop turn;
                QTimer::singleShot(50,&turn,&QEventLoop::quit);
                turn.exec(QEventLoop::ExcludeUserInputEvents);
            };
            for(int width:{1180,770}){
                hydro->resize(width,900);
                settle();
                const auto before=tableStack->geometry();
                const auto warning=notice->text();
                const auto visible=[&] {
                    return notice->isVisible()&&notice->text()==warning&&warning.contains("13.12336")
                        &&notice->height()>=notice->heightForWidth(notice->width())
                        &&QRegion(notice->rect()).subtracted(notice->visibleRegion()).isEmpty();
                };
                const bool initiallyVisible=visible();
                const bool switched=hydro->selectAuxiliary(2);
                settle();
                const bool hiddenInPlace=switched&&notice->isHidden()&&before==tableStack->geometry();
                const bool restored=hydro->selectAuxiliary(0);
                settle();
                workflowCase("auxiliary-warning-fully-visible-without-scrollbar-"+QString::number(width),
                    initiallyVisible&&visible()&&!qobject_cast<QScrollArea*>(bar)&&bar->findChildren<QScrollBar*>().isEmpty());
                workflowCase("auxiliary-warning-keeps-table-fixed-"+QString::number(width),before==tableStack->geometry()&&
                    hiddenInPlace&&restored);
                const QRect barBounds(bar->mapTo(hydro,QPoint()),bar->size());
                const QRect selectorBounds(selector->mapTo(hydro,QPoint()),selector->size());
                workflowCase("auxiliary-warning-stays-clear-of-controls-"+QString::number(width),
                    !barBounds.intersects(selectorBounds)&&!barBounds.intersects(QRect(tableStack->mapTo(hydro,QPoint()),tableStack->size())));
                hydro->grab().save(workflowOutput_+"/views/auxiliary-layout-"+QString::number(width)+".png");
            }
            hydro->resize(1180,900);
            auto manyWaterlines=skipped;
            for(int i=0;i<90;++i)manyWaterlines.append(14.1234567+i);
            receiveWarning(manyWaterlines);
            settle();
            workflowCase("auxiliary-long-warning-fits-in-footer",
                notice->isVisible()&&notice->text().contains("103.12346")
                &&notice->height()>=notice->heightForWidth(notice->width())
                &&QRegion(notice->rect()).subtracted(notice->visibleRegion()).isEmpty()
                &&bar->mapTo(hydro,QPoint()).y()>=tableStack->mapTo(hydro,tableStack->rect().bottomLeft()).y());
            hydro->resize(oldSize);
        }
        if(auto* hydro=dynamic_cast<HydroDialog*>(dialog);hydro&&hydro->property("hydro_dialog")=="cross"){
            QComboBox* rule=nullptr;
            QList<QWidget*> fields;
            for(auto* widget:hydro->findChildren<QWidget*>()){
                const auto key=widget->property("field").toString();
                if(key=="legacy_rule")rule=qobject_cast<QComboBox*>(widget);
                else if(key.startsWith("legacy_"))fields.append(widget);
            }
            if(rule&&rule->isVisible()&&!fields.isEmpty()){
                const auto oldSize=hydro->size();
                const int initial=rule->currentIndex();
                auto* group=rule->parentWidget()->parentWidget();
                for(int width:{1180,920}){
                    hydro->resize(width,760);
                    QRect original;
                    QHash<QWidget*,QRect> positions;
                    bool stable=true;
                    for(int index=0;index<rule->count();++index){
                        rule->setCurrentIndex(index);
                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        const QRect bounds(group->mapTo(hydro,QPoint()),group->size());
                        if(index==0)original=bounds;else stable&=bounds==original;
                        for(auto* field:fields)if(field->isVisible()){
                            const QRect pos(field->mapTo(group,QPoint()),field->size());
                            if(positions.contains(field))stable&=positions[field]==pos;
                            else positions.insert(field,pos);
                        }
                    }
                    workflowCase("stability-rule-keeps-fields-in-place-"+QString::number(width),stable&&!positions.isEmpty());
                }
                rule->setCurrentIndex(initial);
                hydro->resize(oldSize);
            }
        }
        QJsonArray dropdowns,reportExports;
        QWidget* pages=nullptr;for(auto* item:dialog->findChildren<QWidget*>())if(item->property("calculation_pages").toBool()){pages=item;break;}
        for(auto* button:dialog->findChildren<QPushButton*>())if(button->property("performance_export").isValid()){
            const auto at=button->mapTo(dialog,QPoint());
            reportExports.append(QJsonObject{{"format",button->property("performance_export").toString()},
                {"text",button->text()},{"icon",button->icon().name()},{"tooltip",button->toolTip()},{"accessible",button->accessibleName()},
                {"has_menu",bool(button->menu())},{"visible",button->isVisible()},
                {"x",at.x()},{"y",at.y()},{"width",button->width()},
                {"before_pages",pages&&at.y()+button->height()<=pages->mapTo(dialog,QPoint()).y()}});
        }
        for(auto* menu:dialog->findChildren<QMenu*>()){
            bool exports=false;for(auto* action:menu->actions())exports=exports||action->property("performance_export").isValid();
            if(!exports)continue;
            menu->setAttribute(Qt::WA_DontShowOnScreen);menu->popup({40,40});menu->setActiveAction(nullptr);
            const auto image=menu->grab().toImage();const auto ratio=image.devicePixelRatio();
            const auto picture=workflowOutput_+"/views/exports-"+QString::number(rows.size())+".png";image.save(picture);
            for(auto* action:menu->actions())if(action->property("performance_export").isValid()){
                const auto rect=menu->actionGeometry(action);
                const auto gutter=QRectF(QPointF(rect.right()-25,rect.top())*ratio,QSizeF(23,rect.height())*ratio).toAlignedRect().intersected(image.rect());
                int ink=0;for(int y=gutter.top();y<=gutter.bottom();++y)for(int x=gutter.left();x<=gutter.right();++x){
                    const auto pixel=image.pixelColor(x,y);if(pixel.lightness()<150&&pixel.green()>pixel.red()*1.15)++ink;
                }
                dropdowns.append(QJsonObject{{"text",action->text()},{"format",action->property("performance_export").toString()},
                    {"opens_dialog",studioMenuOpensDialog(action)},{"explicit_dialog",action->property("studio_opens_dialog").toBool()},
                    {"marker_ink_pixels",ink},{"image",picture}});
            }
            menu->hide();
        }
        const bool titleClose=dialog->windowFlags().testFlag(Qt::WindowCloseButtonHint);
        QJsonArray controls;int duplicates=0;
        for(auto* button:dialog->findChildren<QAbstractButton*>()){
            if(button->window()!=dialog)continue;
            auto text=button->text();text.remove('&');text=text.trimmed();
            auto* box=qobject_cast<QDialogButtonBox*>(button->parentWidget());
            const bool standardClose=box&&box->standardButton(button)==QDialogButtonBox::Close;
            const bool standardReject=box&&box->buttonRole(button)==QDialogButtonBox::RejectRole;
            const bool close=text==uiText("关闭")||text.compare("Close",Qt::CaseInsensitive)==0||standardClose||standardReject;
            if(close)++duplicates;
            controls.append(QJsonObject{{"text",text},{"visible",button->isVisibleTo(dialog)},{"close",close},{"standard_close",standardClose}});
        }
        const auto copy=uiCopyProbe(dialog);QJsonArray reportMessages;
        for(auto* document:dialog->findChildren<QTextEdit*>())if(document->window()==dialog)for(auto message:reportMessageProbe(document)){auto entry=message.toObject();entry["object"]=document->objectName();reportMessages.append(entry);}
        QJsonArray copyStates;
        if(scope=="project")for(auto* toggle:dialog->findChildren<QCheckBox*>())if(toggle->property("modelField")=="align_to_baseline"){
            const bool checked=toggle->isChecked();
            QList<QPair<QTabWidget*,int>> selected;
            for(auto* tabs:dialog->findChildren<QTabWidget*>())for(int i=0;i<tabs->count();++i)
                if(tabs->widget(i)->isAncestorOf(toggle)){selected.append({tabs,tabs->currentIndex()});tabs->setCurrentIndex(i);break;}
            for(bool enabled:{false,true,false}){
                toggle->setChecked(enabled);
                copyStates.append(QJsonObject{{"action","align_to_baseline"},{"checked",enabled},{"copy",uiCopyProbe(dialog)}});
            }
            toggle->setChecked(checked);for(const auto& tab:selected)tab.first->setCurrentIndex(tab.second);
        }
        QJsonArray expandedCopy;
        for(auto* button:dialog->findChildren<QAbstractButton*>())
            if(button->property("exchange_action")=="format_help"&&button->isVisibleTo(dialog)){
                button->click();expandedCopy=uiCopyProbe(dialog);button->click();
            }
        QJsonObject messageIcon;
        const auto* message=qobject_cast<QMessageBox*>(dialog);
        const auto* question=dynamic_cast<StudioQuestion*>(dialog);
        if(message||question){
            const auto icon=(message?message->iconPixmap():question->iconPixmap()).toImage();int blue=0,ink=0;
            for(int y=0;y<icon.height();++y)for(int x=0;x<icon.width();++x){const auto c=icon.pixelColor(x,y);if(c.alpha()>30){++ink;if(c.blue()>c.green()+15&&c.blue()>c.red()+30)++blue;}}
            messageIcon=QJsonObject{{"kind",message?message->property("studio_message_kind").toInt():int(QMessageBox::Question)},{"blue_pixels",blue},{"ink_pixels",ink}};
        }
        if(scope=="project"||scope=="hydro-single"||scope=="plates")picture=true;
        QJsonArray tableSurfaces;
        for(auto* table:dialog->findChildren<QTableView*>()){
            table->ensurePolished();
            tableSurfaces.append(QJsonObject{{"type",table->metaObject()->className()},{"object",table->objectName()},
                {"visible",table->isVisibleTo(dialog)},{"alternating",table->alternatingRowColors()},
                {"base",table->palette().color(QPalette::Base).name()},
                {"alternate",table->palette().color(QPalette::AlternateBase).name()},
                {"policy",table->property("studio_table_surface").toString()}});
        }
        QJsonArray typography;
        for(auto* control:dialog->findChildren<QWidget*>())if(control->window()==dialog&&
            (qobject_cast<QLineEdit*>(control)||qobject_cast<QComboBox*>(control)||qobject_cast<QAbstractSpinBox*>(control)||qobject_cast<QPushButton*>(control))){
            typography.append(QJsonObject{{"type",control->metaObject()->className()},{"visible",control->isVisibleTo(dialog)},
                {"point_size",control->font().pointSizeF()},{"family",control->font().family()},
                {"height",control->height()},{"text_height",control->fontMetrics().height()}});
        }
        const auto path=workflowOutput_+"/views/"+QString::number(rows.size())+".png";
        if(picture)dialog->grab().save(path);
        QJsonArray messageStates;
        const auto messages=[&](const QString& state){
            QJsonArray labels;for(auto* label:dialog->findChildren<QLabel*>()){
                const auto role=label->property("studio_message_role").toString();if(role.isEmpty()||label->window()!=dialog)continue;
                labels.append(QJsonObject{{"object",label->objectName()},{"role",role},{"text",label->text()},
                    {"visible",label->isVisibleTo(dialog)},{"busy",label->property("studio_message_busy").toBool()},
                    {"foreground",label->property("studio_message_foreground").toString()},{"background",label->property("studio_message_background").toString()},
                    {"width",label->width()},{"height",label->height()}});
            }messageStates.append(QJsonObject{{"state",state},{"labels",labels}});
        };
        messages("initial");
        const auto cropped=clippedLabels(dialog);
        if(!cropped.isEmpty()){
            auto all=workflowArtifacts_["wrapped_label_layout_issues"].toArray();
            all.append(QJsonObject{{"scope",scope},{"issues",cropped}});
            workflowArtifacts_["wrapped_label_layout_issues"]=all;
        }
        // Public production error/status handlers; no numerical request or file write.
        const QString failure="Private message-style probe";bool failed=false;
        if(auto* d=dynamic_cast<PerformanceDialog*>(dialog)){d->showFailure(failure);failed=true;}
        else if(auto* d=dynamic_cast<ExchangeDialog*>(dialog)){d->showFailure(failure);failed=true;}
        else if(auto* d=dynamic_cast<PlatesDialog*>(dialog)){d->showFailure(failure);failed=true;}
        else if(auto* d=dynamic_cast<PreferencesDialog*>(dialog)){d->showFailure(failure);failed=true;}
        else if(auto* d=dynamic_cast<SectionDialog*>(dialog)){d->showError(failure);failed=true;}
        if(failed){messages("failure");if(scope=="plates")dialog->grab().save(workflowOutput_+"/views/plates-warning.png");}
        // Calculation success feedback is exercised by the actual calculation
        // workflow; the removed manual parameter-save callback is not a state.
        if(auto* d=dynamic_cast<PreferencesDialog*>(dialog)){d->setBusy(true);messages("working-after-failure");d->setBusy(false);}
        const bool closed=dialog->close()&&!dialog->isVisible();
        rows.append(QJsonObject{{"scope",scope},{"title",dialog->windowTitle()},{"title_close",titleClose},
            {"title_maximize",dialog->windowFlags().testFlag(Qt::WindowMaximizeButtonHint)},
            {"icon_key",dialog->property("studio_window_icon").toString()},{"icon_name",dialog->windowIcon().name()},{"chrome",chrome},
            {"table_surfaces",tableSurfaces},{"close_controls",duplicates},{"buttons",controls},{"copy",copy},{"typography",typography},{"expanded_copy",expandedCopy},{"copy_states",copyStates},{"dropdowns",dropdowns},{"report_exports",reportExports},
            {"closed_by_window_close",closed},{"image",picture?path:QString{}},{"message_icon",messageIcon},{"message_states",messageStates},{"report_messages",reportMessages}});
        workflowCase("close-controls-"+scope,!titleClose||duplicates==0);
        workflowCase("nonmodal-"+scope,nonModal);
        workflowCase("title-close-"+scope,titleClose&&closed);
        workflowCase("title-double-click-"+scope,chrome["available"].toBool()&&chrome["first_double_click_toggled"].toBool()&&chrome["second_double_click_restored"].toBool());
        workflowCase("title-native-icon-"+scope,chrome["native_icon"].toBool()&&chrome["icon_pixels"].toInt()>0);
    };
    auto modal=[&](const QString& scope,const std::function<void()>& open,bool picture=false){
        bool handled=false;QTimer timer;timer.setSingleShot(true);
        connect(&timer,&QTimer::timeout,this,[&]{
            auto* dialog=qobject_cast<QDialog*>(frontStudioDialog());
            if(!dialog){finishWorkflow("Audit dialog did not open: "+scope);return;}
            if(scope=="about")for(const auto& entry:QList<QPair<QString,QString>>{{"AboutVersionToggle","about-version"},{"AboutCopyrightToggle","about-license"}}){
                QTimer childTimer;childTimer.setSingleShot(true);bool childObserved=false;
                connect(&childTimer,&QTimer::timeout,this,[&]{
                    auto* child=qobject_cast<QDialog*>(frontStudioDialog());
                    if(child&&child!=dialog){childObserved=true;observe(child,entry.second);}
                });
                auto* button=dialog->findChild<QPushButton*>(entry.first);
                if(button){childTimer.start(0);button->click();}
                workflowCase("nested-"+entry.second,childObserved);
            }
            handled=true;observe(dialog,scope,picture);
        });
        timer.start(0);open();
        if(!handled&&!workflowFinished_)finishWorkflow("Audit dialog unavailable: "+scope);
    };
    // Fetch actual backend schemas, suppressing only the probe's normal callbacks.
    // No calculations, imports, exports or saved settings are submitted here.
    auto defaults=[&](const QString& method){
        const auto completed=session_.onCompleted;const auto failed=session_.onError;const auto performance=session_.onPerformance;
        QEventLoop loop;QTimer deadline;deadline.setSingleShot(true);QJsonObject schema;QString error;
        session_.onCompleted=[](const QString&){};
        session_.onError=[&](const QString& message){error=message;loop.quit();};
        session_.onPerformance=[&](const QJsonObject& data,bool isDefaults){if(isDefaults)schema=data;loop.quit();};
        connect(&deadline,&QTimer::timeout,&loop,[&]{error="Calculation defaults timed out";loop.quit();});
        deadline.start(15000);const bool sent=session_.performanceDefaults({{"calculator",method}});
        if(sent)loop.exec();else error="Defaults request rejected";
        session_.onCompleted=completed;session_.onError=failed;session_.onPerformance=performance;
        if(!error.isEmpty()||schema.isEmpty())throw std::runtime_error((method+": "+error).toStdString());
        return schema;
    };
    try{
        setAttribute(Qt::WA_DontShowOnScreen);ensurePolished();show();QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        workflowArtifacts_["main_window_chrome"]=windowChromeProbe(this,workflowOutput_+"/icons/main");
        {FbmEncodingDialog dialog(session_.sourcePath(),this);observe(&dialog,"fbm-encoding",true);}
        for(auto* action:exchangeActions_){
            const bool importing=action->property("importing").toBool();const auto format=action->property("operation").toString().mid(7);
            ExchangeDialog dialog(session_,importing,format,this);observe(&dialog,(importing?"import-":"export-")+format,format=="fef"||format=="part"||(!importing&&format=="obj"));
        }
        QStringList methods;for(auto* action:performanceActions_){const auto op=action->property("operation").toString();if(op.startsWith("performance_"))methods.append(op.mid(12));}
        methods.removeDuplicates();
        for(const auto& method:methods){PerformanceDialog dialog(session_,defaults(method),true,this);observe(&dialog,"calculation-"+method,method=="delft");}
        for(const auto& mode:QStringList{"single","table","cross"}){HydroDialog dialog(session_,mode,{},true,this);observe(&dialog,"hydro-"+mode);}
        {PlatesDialog dialog(session_,true,this);observe(&dialog,"plates");}
        if(openFoamAction_&&openFoamAction_->isEnabled()){
            openFoamAction_->trigger();
            if(auto* dialog=findChild<QDialog*>("OpenFoamDialog")){
                observe(dialog,"openfoam-resistance",true);dialog->close();
            }
        }
        openMoldTooling();
        if(moldToolingDialog_){
            observe(moldToolingDialog_,"mold-tooling");
            moldToolingDialog_->close();
        }
        {ProjectDialog dialog(*original,this);observe(&dialog,"project");}
        {SectionDialog dialog(this);dialog.setSnapshot(original);observe(&dialog,"sections");}
        openStationEditor();
        if(stationEditor_)observe(stationEditor_,"station-editor",true);
        {StationTemplateDialog dialog(original,QFileInfo(session_.modelPath()).dir().filePath("native-input.json"),
                                      workflowOutput_+"/stations",{},this);observe(&dialog,"station-templates");}
        {PreferencesDialog dialog({},this);observe(&dialog,"preferences");}
        {RecoveryDialog dialog(workflowOutput_+"/empty-recovery",this);observe(&dialog,"recovery");}
        for(auto* action:findChildren<QAction*>())if(action->property("operation").toString()=="check_updates"){
            action->trigger();
            if(auto* dialog=findChild<QDialog*>("SoftwareUpdateDialog")){
                observe(dialog,"software-update");dialog->close();
            }
            break;
        }
        {LightDialog dialog(this);observe(&dialog,"lighting",true);}
        observe(layerDialog_,"layers",true);observe(linesDialog_,"lines-plan");
        const bool oldWorkflow=workflow_;workflow_=true;
        modal("point-groups",[this]{pointGroupsDialog();});
        modal("appendage",[this]{modelingAction("appendage");},true);
        modal("color-picker",[this]{studioChooseColor(Qt::white,this,uiText("选择颜色"));});
        layerProperties_->trigger();
        auto checkLayerHint = [&](const QString& field, const QString& label, const QString& tip) {
            const auto* box = layerDialog_->findChild<QCheckBox*>(field);
            auto* hint = layerDialog_->findChild<QToolButton*>(field + "_help");
            const bool beside = box && hint && box->parentWidget() == hint->parentWidget() &&
                                box->geometry().right() < hint->geometry().left();
            bool shown = false;
            if (hint && hint->isVisible()) {
                const auto point = hint->rect().center();
                QEnterEvent enter(point, hint->mapTo(layerDialog_, point), hint->mapToGlobal(point));
                QApplication::sendEvent(hint, &enter);
                shown = QToolTip::isVisible() && QToolTip::text() == tip;
                QEvent leave(QEvent::Leave);
                QApplication::sendEvent(hint, &leave);
            }
            workflowCase("hover-help-" + field, beside && box->text() == label && hint->text() == "?" && shown);
        };

        checkLayerHint("layer_use_for_intersections", uiText("参与剖切"), uiText("参与生成横剖线、纵剖线、水线和斜剖线"));
        const auto layerButtons=layerDialog_->findChildren<QPushButton*>();
        workflowCase("layer-properties-has-no-auto-group-button",layerDialog_->isVisible()&&
            std::none_of(layerButtons.cbegin(),layerButtons.cend(),[](auto* button){
                return button->property("layer_action")=="auto_group_layers"||button->text()==uiText("按折痕自动分组");
            }));
        layerDialog_->close();
        QAction* gridPanel=nullptr;
        for(auto* action:modelingActions_)if(action->property("operation")=="grid_panel")gridPanel=action;
        if(gridPanel&&gridPanel->isEnabled())modal("modeling-grid-panel",[gridPanel]{gridPanel->trigger();});
        else workflowCase("grid-panel-action-available",false);
        modal("model-check",[this]{modelCheckDialog();},true);
        modal("about",[this]{showFreeShipAbout(this);});
        modal("shortcuts",[this]{showShortcutGuide(this);});
        if(auto* tutorial=showTutorialGuide(this)){
            workflowCase("tutorial-allows-main-window-interaction",tutorial->windowModality()==Qt::NonModal&&
                QApplication::activeModalWidget()!=tutorial&&showTutorialGuide(this)==tutorial);
            observe(tutorial,"tutorial",true);
        }
        {StudioQuestion dialog(uiText("确认"),uiText("是否继续？"),this);dialog.addChoice(uiText("确认"));observe(&dialog,"confirmation",true);}
        for(const auto& family:QList<QPair<QMessageBox::Icon,QString>>{{QMessageBox::Information,"information"},{QMessageBox::Warning,"warning"},{QMessageBox::Critical,"error"}}){
            QMessageBox dialog(family.first,uiText("提示"),uiText("操作结果"),QMessageBox::Ok,this);observe(&dialog,"message-"+family.second,true);
        }
        const QString originalLanguage=uiLanguage();
        const auto oldKind=selectionKind_;const auto oldPoints=selection_;const auto oldEntities=entitySelection_;
        setSelectionKind(HullEntity::Point);
        for(const auto& point:original->points){selectPoint(point.id);if(!selection_.isEmpty())break;}
        if(selection_.isEmpty())throw std::runtime_error("No selectable point to audit the delete prompt");
        QJsonArray deletePrompts;
        for(const auto& entry:uiLanguages()){
            const auto id=entry.toObject()["id"].toString();
            if(!setUiLanguage(id).isEmpty())throw std::runtime_error("Unable to switch audit language");
            bool observed=false;
            QTimer timer;timer.setSingleShot(true);
            connect(&timer,&QTimer::timeout,this,[&]{
                auto* dialog=dynamic_cast<StudioQuestion*>(frontStudioDialog());
                if(!dialog)return;
                const auto title=dialog->windowTitle();
                auto* confirm=dialog->choice(QDialog::Accepted);
                if(!confirm||title!=uiText("删除所选对象")){dialog->reject();return;}
                const auto image=workflowOutput_+"/views/delete-confirm-"+id+".png";
                dialog->grab().save(image);
                const auto issues=clippedLabels(dialog);
                const int titleWidth=QFontMetrics(QFontDatabase::systemFont(QFontDatabase::TitleFont)).horizontalAdvance(title);
                const bool titleFits=dialog->width()>=titleWidth+72;
                const bool localized=confirm->text()==uiText("确认");
                deletePrompts.append(QJsonObject{{"language",id},{"title",title},{"body",dialog->text()},
                    {"width",dialog->width()},{"height",dialog->height()},{"title_fits",titleFits},
                    {"body_issues",issues},{"buttons_localized",localized},{"image",image}});
                workflowCase("delete-prompt-readable-"+id,titleFits&&issues.isEmpty()&&localized&&!confirm->isDefault()&&!confirm->autoDefault());
                workflowCase("delete-prompt-default-width-"+id,dialog->width()>=400);
                if(id=="zh"){
                    QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                    QApplication::sendEvent(dialog,&enter);
                    workflowCase("delete-prompt-enter-does-not-confirm",dialog->isVisible()&&session_.model()==original);
                }
                observed=true;dialog->close();
            });
            timer.start(0);delete_->trigger();timer.stop();
            if(!observed)throw std::runtime_error("The production delete prompt did not open");
        }
        workflowArtifacts_["delete_prompts"]=deletePrompts;
        setUiLanguage(originalLanguage);setSelectionKind(oldKind);
        if(oldKind==HullEntity::Point)selectPoints(oldPoints);else selectEntities(oldKind,oldEntities);
        workflow_=oldWorkflow;
        {
            QDialog negative(this);negative.setAttribute(Qt::WA_DontShowOnScreen);negative.ensurePolished();
            negative.setProperty("studio_caption_double_click_disabled",true);
            negative.setWindowFlag(Qt::WindowMaximizeButtonHint,false);negative.show();QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            const auto result=windowChromeProbe(&negative,workflowOutput_+"/icons/no-maximize");negative.close();
            workflowArtifacts_["chrome_no_maximize_control"]=result;
            workflowCase("native-probe-detects-disabled-title-gesture",!result["first_double_click_toggled"].toBool());
        }
        {
            QDialog negative(this);negative.setAttribute(Qt::WA_DontShowOnScreen);QPixmap empty(24,24);empty.fill(Qt::transparent);
            negative.setWindowIcon(QIcon(empty));negative.setProperty("studio_window_icon","negative-transparent");negative.show();
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            const auto result=windowChromeProbe(&negative,workflowOutput_+"/icons/blank");negative.close();
            workflowArtifacts_["chrome_blank_icon_control"]=result;
            workflowCase("native-probe-detects-blank-icon",result["icon_pixels"].toInt()==0);
        }
        workflowCase("visible-wrapped-labels-fit-in-audited-windows",workflowArtifacts_["wrapped_label_layout_issues"].toArray().isEmpty());
        workflowArtifacts_["close_controls"]=rows;
        workflowArtifacts_["unexpected_message_windows"]=messageLifecycle.unexpected;
        workflowCase("message-components-never-open-independent-windows",messageLifecycle.unexpected.isEmpty());
        workflowArtifacts_["close_calculators"]=QJsonArray::fromStringList(methods);
        workflowCase("close-audit-preserves-document",session_.model()==original&&session_.modified()==modified&&!session_.busy());
    }catch(const std::exception& error){workflowArtifacts_["close_controls"]=rows;finishWorkflow(QString::fromUtf8(error.what()));}
}
