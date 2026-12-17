// GPL-2.0-or-later. Actual application callbacks in hidden Windows widgets.
#include "studio_question.h"
#include "main_window.h"
#include "document_workspace.h"
#include "ui_language.h"
#include "exchange_dialog.h"
#include "curve_import_panel.h"
#include "obj_import_layer_tree.h"
#include "studio_ui.h"
#include "studio_automatic_number.h"
#include <cmath>
#include "exchange_save_probe.h"
#include <QApplication>
#include "grid_preview_panel.h"
#include "print_hull_panel.h"
#include <QDoubleSpinBox>
#include <QListWidget>
#include <QSlider>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QPushButton>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTabWidget>
#include <QThread>
#include <QToolButton>
#include <QVariantAnimation>

namespace {
QJsonArray observeCurveNavigation(CurveImportPanel& panel,bool dense){
    auto* canvas=dynamic_cast<CurveImportCanvas*>(panel.findChild<QWidget*>("CurveImportCanvas"));
    if(!canvas)return {};
    const auto mouse=[canvas](QEvent::Type type,QPoint p,Qt::MouseButton button,Qt::MouseButtons buttons){
        QMouseEvent event(type,p,canvas->mapToGlobal(p),button,buttons,Qt::NoModifier);
        QApplication::sendEvent(canvas,&event);
    };
    QJsonArray evidence;
    const auto buttons=panel.findChildren<QToolButton*>();
    QToolButton* initial=nullptr;
    for(auto* button:buttons)if(button->property("curvePreviewProjection").isValid()&&button->isChecked())initial=button;
    for(auto* button:buttons){
        const auto projection=button->property("curvePreviewProjection");
        if(!projection.isValid())continue;
        button->click();
        const auto before=canvas->grab().toImage();
        const auto start=canvas->rect().center();
        const auto baseline=canvas->navigationEvidence();
        mouse(QEvent::MouseButtonPress,start,Qt::RightButton,Qt::RightButton);
        canvas->grab(); // Prime the moving layer as a press paint would.
        QJsonArray frames;
        const int moves=dense?24:1;
        for(int i=1;i<=moves;++i){
            QElapsedTimer timer;timer.start();
            mouse(QEvent::MouseMove,start+QPoint(i*3,i*2),Qt::NoButton,Qt::RightButton);
            canvas->grab();
            frames.append(timer.nsecsElapsed()/1e6);
        }
        const auto during=canvas->navigationEvidence();
        mouse(QEvent::MouseButtonRelease,start+QPoint(moves*3,moves*2),Qt::RightButton,Qt::NoButton);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(canvas,&leave);
        const auto afterPan=canvas->grab().toImage();
        const auto anchor=start+QPoint(24,-28);
        QWheelEvent wheel(anchor,canvas->mapToGlobal(anchor),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(canvas,&wheel);
        const auto afterZoom=canvas->grab().toImage();
        const auto zoomed=canvas->navigationEvidence();
        for(const QPoint corner:{QPoint(4,4),QPoint(canvas->width()-5,4),QPoint(4,canvas->height()-5),
                                 QPoint(canvas->width()-5,canvas->height()-5)}){
            mouse(QEvent::MouseMove,corner,Qt::NoButton,Qt::NoButton);
            if(canvas->cursor().shape()!=Qt::ArrowCursor)continue;
            mouse(QEvent::MouseButtonDblClick,corner,Qt::LeftButton,Qt::LeftButton);
            break;
        }
        const auto reset=canvas->navigationEvidence();
        evidence.append(QJsonObject{{"view",projection.toString()},{"moved",before!=afterPan},{"enlarged",afterPan!=afterZoom},
            {"base",baseline},{"pan",during},{"zoom",zoomed},{"reset",reset},{"frame_ms",frames}});
        if(dense)break;
    }
    if(initial)initial->click();
    return evidence;
}

bool manualMarkVisible(QLineEdit* value) {
    const auto* mark=value->findChild<QWidget*>("studio_numeric_pencil");
    return mark&&mark->isVisibleTo(value)&&value->textMargins().left()>=mark->width();
}
void clickNumberInput(QLineEdit* value) {
    const auto point = value->rect().center();
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent mouse(type, point, value->mapToGlobal(point), Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(value, &mouse);
    }
}

QJsonArray observeObjModeLayout(QDialog& dialog,const QString& output) {
    QMap<QString,QWidget*> controls;
    for(auto* widget:dialog.findChildren<QWidget*>()){
        const auto field=widget->property("exchange_field").toString();
        if(field=="path"||field=="units"||field=="legacy_axes"||field=="symmetric")controls.insert(field,widget);
        if(widget->property("exchange_action")=="import")controls.insert("import",widget);
    }
    for(const auto* name:{"ObjImportLayers","ObjImportMethodLabel"})
        if(auto* widget=dialog.findChild<QWidget*>(name))controls.insert(name,widget);
    QCheckBox* creases=nullptr;
    for(auto* check:dialog.findChildren<QCheckBox*>())
        if(check->property("exchange_field")=="obj_infer_creases")creases=check;
    const auto* tolerance=dialog.findChild<QLineEdit*>("ObjToleranceValue");
    const auto cards=dialog.findChildren<QToolButton*>("ObjModeCard");
    if(cards.size()!=3||!creases||!tolerance||controls.size()<6)return {};
    const QSize originalSize=dialog.size();
    QJsonArray layouts;
    for(const auto& size:{QSize(865,490),QSize(770,520)}){
        dialog.resize(size);
        for(auto* card:cards){
            card->click();
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            QJsonObject positions;
            const auto capture=[&](const QString& key,const QWidget* widget){
                const auto pos=widget->mapTo(&dialog,QPoint());
                positions[key]=QJsonArray{pos.x(),pos.y(),widget->width(),widget->height()};
            };
            for(auto item=controls.cbegin();item!=controls.cend();++item)capture(item.key(),item.value());
            const auto fits=[&](const QToolButton* button){
                return button->width()>=button->sizeHint().width()&&button->height()>=button->sizeHint().height()
                    &&button->visibleRegion().boundingRect().contains(button->rect());
            };
            for(const auto* other:cards)capture(other->property("obj_import_mode").toString(),other);
            const auto mode=card->property("obj_import_mode").toString();
            const auto path=output+QStringLiteral("/obj-%1-%2.png").arg(size.width()).arg(mode);
            dialog.grab().save(path);
            layouts.append(QJsonObject{{"requested_width",size.width()},{"actual_width",dialog.width()},{"mode",mode},
                {"controls",positions},{"cards_complete",std::all_of(cards.cbegin(),cards.cend(),fits)},
                {"creases_visible",creases->isVisible()},{"tolerance_visible",tolerance->isVisible()},{"image",path}});
        }
    }
    dialog.resize(originalSize);
    return layouts;
}
}

void MainWindow::openExchange(bool importing,const QString& format){
    if(exchangeDialog_){exchangeDialog_->raise();exchangeDialog_->activateWindow();return;}
    if(session_.busy()||(!importing&&!session_.ready()))return;
    std::unique_ptr<MainWindow> pending;
    ExchangeDialog dialog(session_,importing,format,this);exchangeDialog_=&dialog;
    MainWindow* result=this;
    QString importedPath;
    const bool append=importing&&dialog.appendsToCurrentDocument();
    if(importing&&workspace_&&!append){
        dialog.importInNewTab=[this,&dialog,&pending,&importedPath](const QJsonObject& data,const QString& path){
            importedPath=QFileInfo(path).absoluteFilePath();
            if(!session_.model()&&!session_.busy())return session_.importModel(data,false);
            // Build in an independent session before showing a new tab.
            pending=std::make_unique<MainWindow>(workspace_,persistentWindow_);
            pending->setWindowFlags(Qt::Widget);
            pending->exchangeDialog_=&dialog;
            return pending->session_.importModel(data,false);
        };
    }
    const bool checkTabs=exchangeWorkflow_&&workspace_&&importing;
    const auto original=checkTabs?session_.model():nullptr;
    const auto originalPath=checkTabs?session_.sourcePath():QString{};
    const bool originalDirty=checkTabs&&session_.modified(),originalUndo=checkTabs&&session_.canUndo();
    const auto originalTabs=checkTabs?workspace_->documents():QList<MainWindow*>{};
    if(exchangeWorkflow_){auto command=exchangeRequest_["commands"].toArray()[exchangeIndex_].toObject();if(command.contains("confirm_overwrite"))dialog.confirmOverwrite=[command](const QString& path){return QFileInfo(path).absoluteFilePath()==QFileInfo(command["path"].toString()).absoluteFilePath()&&command["confirm_overwrite"].toBool();};}
    if(!importing&&format=="part"&&selectionKind_==HullEntity::Face)dialog.faceIds=selection_.values();
    dialog.beforeImport=[this](std::function<void()> next){if(exchangeWorkflow_)next();else withSavedChanges(std::move(next));};
    runStudioDialog(dialog);exchangeDialog_=nullptr;
    if(pending)pending->exchangeDialog_=nullptr;
    if(dialog.succeeded()&&dialog.importInNewTab){
        if(pending)result=pending.release();
        result->documentPathHint_=importedPath;
        result->updateDocumentTitle();
        if(result!=this)workspace_->addDocument(result);
        else result->activateDocument();
    }
    if(exchangeWorkflow_){
        const auto command=exchangeRequest_["commands"].toArray()[exchangeIndex_].toObject();const auto key=command["name"].toString();bool expectFailure=command["expect_failure"].toBool();
        const bool declined=(command.contains("confirm_zero_faces")&&!command["confirm_zero_faces"].toBool())||
                            (command.contains("confirm_obj_fit")&&!command["confirm_obj_fit"].toBool())||
                            command["expect_curve_conflict"].toBool();
        const bool keptFile=command.contains("confirm_overwrite")&&!command["confirm_overwrite"].toBool();
        if(command["cancel"].toBool()||command["cancel_save"].toBool()||declined||keptFile)workflowCase(key+".cancelled",!dialog.succeeded()&&dialog.failure().isEmpty(),dialog.failure());
        else workflowCase(key+".completed",expectFailure?!dialog.failure().isEmpty():dialog.succeeded(),dialog.failure());
        if(dialog.printHull())workflowArtifacts_[key+"_shell_final"]=dialog.printHull()->evidence();
        if(!dialog.objFitEvidence().isEmpty())workflowArtifacts_[key+"_obj_fit"]=dialog.objFitEvidence();
        const auto& imported=result->session_;
        if(imported.ready())captureWorkflow(key,result);
        workflowArtifacts_[key+"_error"]=dialog.failure();
        if(importing&&dialog.succeeded()&&!append)workflowCase(key+".new-unsaved-document",imported.modified()&&!imported.canUndo()&&imported.sourcePath().isEmpty());
        if(checkTabs){
            const auto tabs=workspace_->documents();
            if(dialog.succeeded()&&append){
                workflowCase(key+".appended-in-current-tab",tabs==originalTabs&&workspace_->active()==this&&original&&
                    imported.model()&&imported.model()->documentId==original->documentId&&
                    imported.model()->revision>original->revision&&imported.sourcePath()==originalPath&&
                    imported.modified()&&imported.canUndo());
            }else if(dialog.succeeded()){
                workflowCase(key+".new-tab-active",tabs.size()==originalTabs.size()+(original?1:0)&&workspace_->active()==result&&
                    (original?result!=this:result==this));
                workflowCase(key+".tab-uses-source-filename",workspace_->tabBar()->tabText(workspace_->tabBar()->currentIndex())==
                    QFileInfo(importedPath).fileName().replace('&',"&&")+" *");
            }else{
                workflowCase(key+".no-tab-on-failure-or-cancel",tabs==originalTabs&&workspace_->active()==this);
            }
            if(original&&(!append||!dialog.succeeded())){
                activateDocument();
                workflowCase(key+".original-tab-and-edits-retained",workspace_->active()==this&&isVisible()&&
                    tabs.mid(0,originalTabs.size())==originalTabs&&session_.model()==original&&session_.sourcePath()==originalPath&&
                    session_.modified()==originalDirty&&session_.canUndo()==originalUndo);
            }
        }
        ++exchangeIndex_;QTimer::singleShot(0,this,[this]{exchangeStep("advance");});
    }
}
void MainWindow::verifyExchange(const QString& request,const QString& output){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,true);
    workflow_=true;exchangeWorkflow_=true;workflowOutput_=QFileInfo(output).absoluteFilePath();workflowTimer_.start();
    QFile f(request);if(!f.open(QIODevice::ReadOnly)){finishWorkflow("Cannot read exchange request");return;}
    exchangeRequest_=QJsonDocument::fromJson(f.readAll()).object();QDir().mkpath(workflowOutput_+"/views");
    if(exchangeRequest_["language"].isString()){
        const auto error=setUiLanguage(exchangeRequest_["language"].toString());
        if(!error.isEmpty()){finishWorkflow(error);return;}
    }
    if(workspace_){workspace_->resize(1000,720);workspace_->show();}
    ensurePolished();if(centralWidget()->layout())centralWidget()->layout()->activate();
    QTimer::singleShot(300000,this,[this]{if(!workflowFinished_)finishWorkflow("Exchange workflow timed out");});
    if(exchangeRequest_["model"].toString().isEmpty())exchangeStep("start");else session_.load(exchangeRequest_["model"].toString());
}
void MainWindow::exchangeStep(const QString& method){
    if(workflowFinished_||method=="append_model"||method=="cad_iges"||method=="import_model")return;
    if(method=="load"&&exchangeIndex_==0&&!workflowArtifacts_.contains("original_model")){
        captureWorkflow("original");
        if(workspace_&&exchangeRequest_["edit_original_before_import"].toBool()){
            if(session_.model()->layers.isEmpty()||!session_.updateLayer(session_.model()->layers.front().id,{{"name","QA original tab edit"}}))
                finishWorkflow("Could not edit the original tab");
            return;
        }
    }else if(workspace_&&method=="update_layer"){
        workflowCase("original-edited-before-import",session_.modified()&&session_.canUndo());
    }
    else if(method=="save"||method=="load"||method=="undo"||method=="redo"){
        const auto c=exchangeRequest_["commands"].toArray()[exchangeIndex_].toObject();captureWorkflow(c["name"].toString());++exchangeIndex_;
    }
    auto commands=exchangeRequest_["commands"].toArray();if(exchangeIndex_>=commands.size()){finishWorkflow();return;}
    auto c=commands[exchangeIndex_].toObject();auto action=c["method"].toString();auto key=c["name"].toString();
    if(action=="save"){
        if(!session_.save(c["path"].toString()))finishWorkflow(key+": save request did not start");
        return;
    }
    if(action=="reopen"){
        if(!session_.load(c["path"].toString()))finishWorkflow(key+": reopen request did not start");
        return;
    }
    if(action=="measure_dense_viewport"){
        auditViewGridResize(false);
        ++exchangeIndex_;
        QTimer::singleShot(0,this,[this]{exchangeStep("advance");});
        return;
    }
    if(action=="undo"){session_.undo();return;}if(action=="redo"){session_.redo();return;}
    const auto operation=action+'_'+c["format"].toString();QList<QAction*> entries;for(auto*a:findChildren<QAction*>())if(a->property("operation")==operation)entries.append(a);
    if(entries.size()!=1||!entries[0]->isEnabled()){workflowCases_.append(QJsonObject{{"name",key+".entry"},{"status","not_run"}});++exchangeIndex_;QTimer::singleShot(0,this,[this]{exchangeStep("advance");});return;}
    auto* timer=new QTimer(this);timer->setInterval(10);auto submitted=std::make_shared<bool>(false);
    auto previewStage=std::make_shared<int>(0);
    connect(timer,&QTimer::timeout,this,[this,c,key,timer,submitted,previewStage]{
        if(!exchangeDialog_)return;
        if(*submitted&&c["cancel"].toBool()&&exchangeDialog_->busy()){
            workflowCase(key+".responsive-during-export",true);timer->stop();timer->deleteLater();exchangeDialog_->reject();return;
        }
        if(exchangeDialog_->busy())return;
        auto* d=exchangeDialog_;
        if(*submitted && c["accept_stem_repair"].toBool() && d->printHull() && !d->failure().isEmpty()){
            for(auto* box:d->printHull()->findChildren<QCheckBox*>()){
                if(box->property("exchange_field")=="close_stem_seam" && box->isVisible() && !box->isChecked()){
                    workflowArtifacts_[key+"_before_stitch"]=d->printHull()->evidence();
                    box->click();
                    *submitted=false;
                    break;
                }
            }
        }
        if(*submitted){timer->stop();timer->deleteLater();exchangeDialog_->reject();return;}
        const auto options=c["options"].toObject();
        std::function<void(const QString&)> observeStatusLayout;
        if(*previewStage==1||*previewStage==2){auto* preview=d->gridPreview();if(preview->pending())return;
            if(*previewStage==1&&c["preview_changes"].isObject()){
                workflowArtifacts_[key+"_preview_before"]=preview->evidence();workflowCase(key+".first-preview-current",preview->current());
                auto changes=c["preview_changes"].toObject();for(auto* w:d->findChildren<QLineEdit*>()){auto field=w->property("exchange_number").toString();if(changes.contains(field))w->setText(QString::number(changes[field].toDouble(),'g',17));}
                workflowCase(key+".changed-preview-stale",!preview->current());preview->requestNow();*previewStage=2;return;
            }
            workflowArtifacts_[key+"_preview"]=preview->evidence();workflowCase(key+".preview-current",(c["preview_cancel"].toBool()||c["expect_failure"].toBool())?!preview->current():preview->current(),preview->evidence()["error"].toString());
            d->grab().save(workflowOutput_+"/views/"+key+"-preview.png");*previewStage=3;
            if (c["check_wave_switch"].isDouble()) {
                QLineEdit* field = nullptr;
                for (auto* edit : d->findChildren<QLineEdit*>())
                    if (edit->property("exchange_number") == "wave_x0") field = edit;
                auto* input = field ? dynamic_cast<StudioAutomaticNumber*>(field->parentWidget()) : nullptr;
                if (input) {
                    for (auto* tabs : d->findChildren<QTabWidget*>())
                        for (int page = 0; page < tabs->count(); ++page)
                            if (tabs->widget(page)->isAncestorOf(input)) tabs->setCurrentIndex(page);
                    const double expected = c["check_wave_switch"].toDouble();
                    workflowCase(key+".wave-default-shown", input->isAutomatic() && field->isVisible() &&
                                 field->text().toDouble()==expected);
                    clickNumberInput(field);
                    field->setText("0");
                    workflowCase(key+".wave-zero-is-manual", !field->isReadOnly() && field->text()=="0");
                    workflowCase(key+".wave-pencil-manual",manualMarkVisible(field));
                    input->automatic->click();
                    workflowCase(key+".wave-pencil-auto",!manualMarkVisible(field)&&!field->textMargins().left());
                    workflowCase(key+".wave-default-restored", input->isAutomatic() && field->text().toDouble()==expected);
                    clickNumberInput(field);
                    workflowCase(key+".wave-manual-retained", field->text()=="0");
                } else {
                    workflowCases_.append(QJsonObject{{"name",key+".wave-switch-entry"},{"status","not_run"}});
                }
            }
        }
        if(*previewStage==0){
        connect(d,&QDialog::finished,timer,[timer]{timer->stop();timer->deleteLater();});
        if(c["observe_obj_layout"].toBool()){
            const QSignalBlocker lock(timer);
            workflowArtifacts_[key+"_layout"]=observeObjModeLayout(*d,workflowOutput_+"/views");
            workflowCase(key+".obj-layout-observed",!workflowArtifacts_[key+"_layout"].toArray().isEmpty());
        }
        if(c["cancel_before_submit"].toBool()){d->reject();return;}
        bool hasPath=false;
        auto* layers=dynamic_cast<ObjImportLayerTree*>(d->findChild<QTreeWidget*>("ObjImportLayers"));
        auto* curveUnits=d->findChild<QWidget*>("CurveImportUnits");
        const auto unitButtons=curveUnits?curveUnits->findChildren<QToolButton*>("CurveImportUnitOption"):QList<QToolButton*>{};
        const auto unitButton=[&](const QString& unit)->QToolButton*{
            for(auto* button:unitButtons)if(button->property("curve_unit").toString()==unit)return button;
            return nullptr;
        };
        const bool layersBeforeSelection=layers&&layers->topLevelItemCount()>0;
        for(auto*w:d->findChildren<QLineEdit*>())if(w->property("exchange_field")=="path"){hasPath=true;w->setText(c["path"].toString());}
        workflowCase(key+".path-field-only-on-import",hasPath==(c["method"]=="import"));
        if(c.contains("expected_curve_unit")){
            QStringList checked;
            QJsonArray captions;
            for(auto* button:unitButtons)if(button->isChecked())checked.append(button->property("curve_unit").toString());
            for(auto* button:unitButtons)captions.append(button->text());
            workflowArtifacts_[key+"_unit_buttons"]=captions;
            const auto expected=c["expected_curve_unit"].toString();
            workflowCase(key+".curve-unit-preselection",unitButtons.size()==3&&
                         checked==(expected.isEmpty()?QStringList{}:QStringList{expected}));
            const auto* metres=unitButton("m");const auto* millimetres=unitButton("mm");const auto* feet=unitButton("ft");
            const auto combos=d->findChildren<QComboBox*>();
            const bool hasUnitDropdown=std::any_of(combos.cbegin(),combos.cend(),[](const auto* combo){
                return combo->isVisible()&&combo->property("exchange_field")=="units";
            });
            workflowCase(key+".curve-unit-buttons-on-one-row",metres&&millimetres&&feet&&metres->isVisible()&&
                millimetres->isVisible()&&feet->isVisible()&&metres->y()==millimetres->y()&&millimetres->y()==feet->y()&&
                metres->geometry().right()<millimetres->x()&&millimetres->geometry().right()<feet->x()&&!hasUnitDropdown);
        }
        for(auto*w:d->findChildren<QLineEdit*>()){
            auto field=w->property("exchange_number").toString();
            auto refs=options["references"].toObject();
            if(!refs.contains(field)) continue;
            if(auto* input=dynamic_cast<StudioAutomaticNumber*>(w->parentWidget())) input->setAutomatic(false);
            w->setText(refs[field].isString()?refs[field].toString():QString::number(refs[field].toDouble(),'g',17));
        }
        for(auto*w:d->findChildren<QCheckBox*>()){auto field=w->property("exchange_field").toString();if(options.contains(field))w->setChecked(options[field].toBool());}
        for(auto*w:d->findChildren<QComboBox*>()){auto field=w->property("exchange_field").toString();if(options.contains(field))w->setCurrentIndex(w->findData(options[field].toString()));}
        if(auto* button=unitButton(options["units"].toString()))button->click();
        QStringList modes;
        const auto requestedMode=options["obj_import_mode"].toString(options["control_net"].toBool()?"control":"mesh");
        for(auto* card:d->findChildren<QToolButton*>("ObjModeCard")){
            const auto mode=card->property("obj_import_mode").toString();
            if(card->isVisible()&&!card->icon().isNull())modes.append(mode);
            if(mode==requestedMode)card->click();
        }
        if(layers&&hasPath){
            QElapsedTimer wait;wait.start();
            while(!layers->isEnabled()&&wait.elapsed()<8000){
                QEventLoop loop;
                QTimer::singleShot(15,&loop,&QEventLoop::quit);
                loop.exec(QEventLoop::ExcludeUserInputEvents);
            }
        }
        if(c["check_mesh_import_modes"].toBool()){
            bool referenceAxes=false;
            for(auto* combo:d->findChildren<QComboBox*>()){
                const auto field=combo->property("exchange_field").toString();
                if(field=="reference_axes"&&combo->isVisible())referenceAxes=true;
            }
            const QStringList expected=c["format"]=="obj"?QStringList{"mesh","control","fit"}:QStringList{};
            workflowCase(key+".editable-import-only",modes==expected&&!referenceAxes,modes.join(", "));
            if(layers&&modes.size()==3){
                const auto bounds=[d](const QWidget* widget){return QRect(widget->mapTo(d,QPoint()),widget->size());};
                const auto before=bounds(layers);
                const auto dialogSize=d->size();
                bool stable=true;
                const auto cards=d->findChildren<QToolButton*>("ObjModeCard");
                QToolButton* restore=nullptr;
                for(auto* card:cards){
                    if(card->property("obj_import_mode")==requestedMode)restore=card;
                    card->click();
                    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                    stable&=bounds(layers)==before&&d->size()==dialogSize;
                }
                if(restore)restore->click();
                workflowCase(key+".obj-mode-keeps-layer-list-in-place",stable);
            }
        }
        if(c["check_obj_layer_options"].toBool()){
            workflowCase(key+".layer-options-after-file",layers&&!layersBeforeSelection&&layers->isVisible()&&
                         layers->topLevelItemCount()==1&&layers->topLevelItem(0)->childCount()==3);
        }
        if(c["split_to_default_layer"].toBool()&&layers&&layers->topLevelItemCount()==1&&layers->topLevelItem(0)->childCount()>1){
            auto* initial=layers->topLevelItem(0);
            auto* group=initial->child(1);
            layers->moveGroup(group);
            workflowArtifacts_[key+"_tree_labels"]=QJsonArray{initial->text(0),group->parent()->text(0)};
            d->grab().save(workflowOutput_+"/views/"+key+"-layers.png");
        }
        if(layers&&layers->topLevelItemCount()&&(options["obj_layer_mode"]=="groups"||options["obj_layer_assignments"].isObject())){
            const auto assignments=options["obj_layer_assignments"].toObject();
            QHash<QString,QTreeWidgetItem*> destinations;
            auto* initial=layers->topLevelItem(0);
            destinations.insert(initial->text(0),initial);
            QList<QTreeWidgetItem*> groups;
            for(int i=0;i<initial->childCount();++i)groups.append(initial->child(i));
            for(auto* group:groups){
                const auto name=group->text(0);
                const auto destination=assignments.value(name).toString(assignments.isEmpty()?name:initial->text(0));
                auto* target=destinations.value(destination,nullptr);
                layers->moveGroup(group,target);
                if(!target){
                    group->parent()->setText(0,destination);
                    destinations.insert(destination,group->parent());
                }
            }
            if(c["check_obj_layer_options"].toBool())
                d->grab().save(workflowOutput_+"/views/"+key+"-layers.png");
        }
        if(options["obj_import_mode"]=="fit"){
            auto* relative=d->findChild<QToolButton*>("ObjToleranceAuto");
            auto* value=d->findChild<QLineEdit*>("ObjToleranceValue");
            if(relative&&value){
                const auto tolerance=options["references"].toObject().value("obj_tolerance_mm");
                if(c["check_obj_tolerance_toggle"].toBool()){
                    QElapsedTimer wait;wait.start();
                    while(value->text().isEmpty()&&wait.elapsed()<3500){
                        QEventLoop loop;QTimer::singleShot(20,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
                    }
                    const auto displayed=value->text();
                    workflowArtifacts_[key+"_displayed_tolerance"]=displayed.toDouble();
                    workflowCase(key+".relative-default",relative->isChecked()&&value->isVisible()&&value->isReadOnly()&&displayed.toDouble()>0);
                    d->grab().save(workflowOutput_+"/views/"+key+"-automatic.png");
                    clickNumberInput(value);
                    workflowCase(key+".manual-enables-input",!relative->isChecked()&&value->isVisible()&&value->isEnabled()&&
                                 !value->isReadOnly()&&value->text()==displayed);
                    value->setText("2.5");
                    workflowCase(key+".obj-pencil-manual",manualMarkVisible(value));
                    QEventLoop loop;QTimer::singleShot(210,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
                    d->grab().save(workflowOutput_+"/views/"+key+"-manual.png");
                    relative->click();
                    workflowCase(key+".obj-pencil-auto",!manualMarkVisible(value)&&!value->textMargins().left());
                    workflowCase(key+".relative-restores-automatic-value",relative->isChecked()&&value->isVisible()&&
                                 value->isReadOnly()&&value->text()==displayed);
                }
                const auto fallback=tolerance.isUndefined()?"relative":"manual";
                if(options["obj_tolerance_mode"].toString(fallback)=="manual"){
                    clickNumberInput(value);
                    value->setText(tolerance.isUndefined()?QString{}:tolerance.isString()?tolerance.toString():QString::number(tolerance.toDouble(),'g',17));
                }
            }else if(c["check_obj_tolerance_toggle"].toBool()){
                workflowCases_.append(QJsonObject{{"name",key+".tolerance-toggle"},{"status","not_run"}});
            }
        }
        for(auto*w:d->findChildren<QComboBox*>()){auto key=w->property("exchange_parameter").toString();auto refs=options["references"].toObject();if(refs.contains(key))w->setCurrentIndex(w->findData(refs[key].toVariant()));}
        for(auto*w:d->findChildren<QSpinBox*>()){auto field=w->property("exchange_count").toString();if(options.contains(field))w->setValue(options[field].toInt());}
        if (c["format"] == "surface") {
            auto* automatic = d->findChild<QToolButton*>("SurfaceColumnsAuto");
            auto* value = d->findChild<QLineEdit*>("SurfaceColumnsValue");
            if (automatic && value) {
                const int expected = c["check_surface_columns"].toInt();
                if (expected) {
                    QElapsedTimer wait;
                    wait.start();
                    while (value->text().isEmpty() && wait.elapsed() < 3000) {
                        QEventLoop loop;
                        QTimer::singleShot(15, &loop, &QEventLoop::quit);
                        loop.exec(QEventLoop::ExcludeUserInputEvents);
                    }
                    const auto computed = QString::number(expected);
                    workflowCase(key+".column-count-computed", automatic->isChecked() && value->isReadOnly() &&
                                 value->text() == computed, value->text());
                    d->grab().save(workflowOutput_+"/views/"+key+"-automatic.png");
                    clickNumberInput(value);
                    workflowCase(key+".click-enables-column-editor", !automatic->isChecked() &&
                                 !value->isReadOnly() && value->text() == computed);
                    value->setText("5");
                    workflowCase(key+".manual-column-valid", value->hasAcceptableInput());
                    workflowCase(key+".surface-pencil-manual",manualMarkVisible(value));
                    automatic->click();
                    workflowCase(key+".surface-pencil-auto",!manualMarkVisible(value)&&!value->textMargins().left());
                    workflowCase(key+".back-to-curve-count", value->isReadOnly() && value->text() == computed);
                    clickNumberInput(value);
                    workflowCase(key+".manual-column-retained", value->text() == "5");
                    automatic->click();
                }
                if (const int columns = options["columns"].toInt()) {
                    clickNumberInput(value);
                    value->setText(QString::number(columns));
                    QEventLoop animation;
                    QTimer::singleShot(220, &animation, &QEventLoop::quit);
                    animation.exec(QEventLoop::ExcludeUserInputEvents);
                }
            } else if (c.contains("check_surface_columns")) {
                workflowCases_.append(QJsonObject{{"name",key+".surface-number-entry"},{"status","not_run"}});
            }
        }
        if(c["fixed_curves"].isArray()){
            auto* panel=dynamic_cast<CurveImportPanel*>(d->findChild<QWidget*>("CurveImportPanel"));
            auto* table=d->findChild<QTableWidget*>("CurveFitTable");
            auto* status=d->findChild<QLabel*>("CurveFitStatus");
            if(!panel||!table||!status){finishWorkflow("Curve preview unavailable");d->reject();return;}
            observeStatusLayout=[&,panel,table,status](const QString& stage){
                if(!c["observe_curve_status_layout"].toBool()||exchangeDialog_!=d||!d->isVisible())return;
                QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
                const auto rect=[d](QWidget* widget)->QJsonArray{
                    if(!widget||!widget->isVisible())return {};
                    const auto pos=widget->mapTo(d,QPoint{});
                    return {pos.x(),pos.y(),widget->width(),widget->height()};
                };
                QPushButton* import=nullptr;
                for(auto* button:d->findChildren<QPushButton*>())
                    if(button->property("exchange_action")=="import"){import=button;break;}
                QString importMessage;
                for(auto* label:d->findChildren<QLabel*>())
                    if(label->isVisible()&&label->property("exchange_status").toBool()){importMessage=label->text();break;}
                auto* canvas=dynamic_cast<CurveImportCanvas*>(panel->findChild<QWidget*>("CurveImportCanvas"));
                QJsonArray deviations;
                for(int i=0;i<table->rowCount();++i)deviations.append(table->item(i,2)->text());
                workflowArtifacts_[key+"_status_"+stage]=QJsonObject{
                    {"canvas",rect(canvas)},{"table",rect(table)},
                    {"notice",rect(d->findChild<QWidget*>("ExchangeNotice"))},{"import",rect(import)},
                    {"visible",status->isVisible()},{"text",status->text()},{"import_message",importMessage},
                    {"role",status->property("studio_message_role").toString()},
                    {"ready",panel->ready()},{"import_enabled",import&&import->isEnabled()},
                    {"deviations",deviations},{"drawing",canvas?canvas->navigationEvidence():QJsonObject{}}};
                d->grab().save(workflowOutput_+"/views/"+key+"-status-"+stage+".png");
            };
            const auto error=[status]{
                return status->property("studio_message_role")=="warning"?status->text():QString{};
            };
            const auto waitForPreview=[&]{
                QElapsedTimer elapsed;elapsed.start();
                while(!panel->ready()&&error().isEmpty()&&elapsed.elapsed()<12000){
                    QEventLoop loop;QTimer::singleShot(15,&loop,&QEventLoop::quit);
                    loop.exec(QEventLoop::ExcludeUserInputEvents);
                }
                return panel->ready();
            };
            if(!c["guide_path"].toString().isEmpty())panel->setGuide(c["guide_path"].toString());
            if(!waitForPreview()){finishWorkflow("Original curve preview did not complete");d->reject();return;}
            if(c.contains("curve_unit_after_preview")){
                auto* button=unitButton(c["curve_unit_after_preview"].toString());
                auto* motion=curveUnits?curveUnits->findChild<QVariantAnimation*>(QString{},Qt::FindDirectChildrenOnly):nullptr;
                const auto savedMotion=qApp->property("studio_motion_enabled");
                qApp->setProperty("studio_motion_enabled",true);
                if(button)button->click();
                workflowCase(key+".unit-change-invalidates-preview",button&&button->isChecked()&&!panel->ready());
                bool animated=false;
                if(motion&&motion->state()==QAbstractAnimation::Running){
                    const double start=motion->startValue().toDouble(),end=motion->endValue().toDouble();
                    QEventLoop loop;
                    QTimer::singleShot(68,&loop,&QEventLoop::quit);
                    loop.exec(QEventLoop::ExcludeUserInputEvents);
                    const double middle=motion->currentValue().toDouble();
                    animated=(middle-start)*(end-middle)>0;
                    if(animated)curveUnits->grab().save(workflowOutput_+"/views/"+key+"-unit-transition.png");
                }
                qApp->setProperty("studio_motion_enabled",savedMotion);
                workflowCase(key+".unit-highlight-slides",animated);
                if(!waitForPreview()){finishWorkflow("Curve preview after unit change did not complete");d->reject();return;}
            }
            observeStatusLayout("before");
            QJsonArray before,after;
            for(int i=0;i<table->rowCount();++i)before.append(table->item(i,2)->text());
            bool selected=true;
            for(auto value:c["fixed_curves"].toArray()){
                auto* item=table->item(value.toInt(-1),0);
                if(!item){selected=false;continue;}
                item->setCheckState(Qt::Checked);
                if(c["rapidly_toggle_curve"].toBool()){
                    item->setCheckState(Qt::Unchecked);
                    observeStatusLayout("unchecked");
                    item->setCheckState(Qt::Checked);
                }
                selected &= item->checkState()==Qt::Checked;
            }
            observeStatusLayout("pending");
            const bool ready=waitForPreview();
            observeStatusLayout("after");
            if(c["expect_curve_conflict"].toBool()){
                const auto buttons=d->findChildren<QPushButton*>();
                const auto button=std::find_if(buttons.cbegin(),buttons.cend(),[](auto* b){return b->property("exchange_action")=="import";});
                workflowArtifacts_[key+"_constraint_error"]=error();
                workflowCase(key+".cannot-import-conflicting-curves",!ready&&!error().isEmpty()&&button!=buttons.cend()&&!(*button)->isEnabled(),error());
                d->grab().save(workflowOutput_+"/views/"+key+".png");
                *submitted=true;d->reject();return;
            }
            if(!ready){finishWorkflow(QString("Fixed curve preview failed: %1").arg(error()));d->reject();return;}
            for(int i=0;i<table->rowCount();++i)after.append(table->item(i,2)->text());
            workflowCase(key+".fixed-curves-selected",selected);
            workflowArtifacts_[key+"_deviation_before"]=before;
            workflowArtifacts_[key+"_deviation_after"]=after;
            if(c["observe_curve_navigation"].toBool())
                workflowArtifacts_[key+"_navigation"]=observeCurveNavigation(*panel,c["dense_curve_navigation"].toBool());
            if(c["observe_curve_layout"].toBool()){
                auto* canvas=panel->findChild<QWidget*>("CurveImportCanvas");
                const auto visibleRows=[table]{
                    int count=0;
                    for(int row=0;row<table->rowCount();++row){
                        const int y=table->rowViewportPosition(row);
                        if(y>=0&&y+table->rowHeight(row)<=table->viewport()->height())++count;
                    }
                    return count;
                };
                const auto size=d->size();
                const int initial=visibleRows();
                d->resize(size+QSize(0,104));
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                const int expanded=visibleRows();
                d->resize(size);
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                QJsonArray projections;
                QList<QImage> renderedViews;
                QJsonObject orbit;
                if(canvas){
                    const auto perspective=canvas->grab().toImage();
                    QToolButton* initialView=nullptr;
                    QToolButton* planView=nullptr;
                    for(auto* button:panel->findChildren<QToolButton*>()){
                        if(!button->property("curvePreviewProjection").isValid())continue;
                        if(button->property("curvePreviewProjection")=="ViewPlan")planView=button;
                        if(!initialView&&button->isChecked()&&renderedViews.isEmpty())initialView=button;
                        button->click();
                        renderedViews.append(canvas->grab().toImage());
                        projections.append(QJsonObject{{"name",button->accessibleName()},{"icon",!button->icon().isNull()},
                            {"selected",button->isChecked()},{"matches_initial",renderedViews.back()==perspective}});
                        if(!workflowOutput_.isEmpty())
                            d->grab().save(workflowOutput_+"/views/"+key+"-"+button->property("curvePreviewProjection").toString()+".png");
                    }
                    if(initialView&&planView){
                        initialView->click();
                        const auto mouse=[canvas](QEvent::Type type,QPoint point,Qt::MouseButton button,
                                                Qt::MouseButtons buttons,Qt::KeyboardModifiers modifiers){
                            QMouseEvent event(type,point,canvas->mapToGlobal(point),button,buttons,modifiers);
                            QApplication::sendEvent(canvas,&event);
                        };
                        const auto frame=[canvas]{
                            QEvent leave(QEvent::Leave);
                            QApplication::sendEvent(canvas,&leave);
                            return canvas->grab().toImage();
                        };
                        const auto fixedState=[table]{
                            QList<Qt::CheckState> states;
                            for(int row=0;row<table->rowCount();++row)states.append(table->item(row,0)->checkState());
                            return states;
                        };
                        const auto drag=[&](QPoint delta){
                            const auto start=canvas->rect().center();
                            const auto end=start+delta;
                            mouse(QEvent::MouseButtonPress,start,Qt::MiddleButton,Qt::MiddleButton,Qt::NoModifier);
                            mouse(QEvent::MouseMove,end,Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);
                            const auto during=frame();
                            mouse(QEvent::MouseButtonRelease,end,Qt::MiddleButton,Qt::NoButton,Qt::NoModifier);
                            return during;
                        };
                        const auto original=frame();
                        const auto fixed=fixedState();
                        const auto turned=drag({88,0});
                        const auto tilted=drag({0,64});
                        orbit["yaw_changed"]=original!=turned;
                        orbit["pitch_changed"]=tilted!=turned;
                        orbit["perspective_retained_on_release"]=frame()==tilted;
                        orbit["geometry_selection_unchanged"]=fixedState()==fixed&&panel->ready();
                        planView->click();
                        const auto plan=frame();
                        orbit["orthographic_view_stable"]=drag({88,64})==plan&&frame()==plan;
                        initialView->click();
                        orbit["perspective_retained_on_switch"]=frame()==tilted;
                        if(!workflowOutput_.isEmpty())
                            d->grab().save(workflowOutput_+"/views/"+key+"-rotated.png");
                        std::optional<QPoint> target;
                        for(int y=12;y<canvas->height()&&!target;y+=8)
                            for(int x=12;x<canvas->width()&&!target;x+=8){
                                mouse(QEvent::MouseMove,{x,y},Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                                if(canvas->cursor().shape()==Qt::PointingHandCursor)target=QPoint(x,y);
                            }
                        if(target){
                            mouse(QEvent::MouseButtonPress,*target,Qt::LeftButton,Qt::LeftButton,Qt::ControlModifier);
                            mouse(QEvent::MouseButtonRelease,*target,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                            orbit["control_click_preserves_selection"]=fixedState()==fixed;
                            table->setCurrentCell(-1,-1);
                            mouse(QEvent::MouseButtonPress,*target,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                            mouse(QEvent::MouseButtonRelease,*target,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                            orbit["click_selects_row_without_fixing"]=table->currentRow()>=0&&fixedState()==fixed&&panel->ready();
                        }
                    }
                }
                bool distinct=renderedViews.size()==4;
                for(qsizetype i=0;i<renderedViews.size();++i)
                    for(qsizetype j=0;j<i;++j)distinct&=renderedViews[i]!=renderedViews[j];
                workflowArtifacts_[key+"_layout"]=QJsonObject{{"rows",table->rowCount()},
                    {"visible_rows",initial},{"expanded_rows",expanded},{"projections",projections},
                    {"distinct_projections",distinct},{"orbit",orbit}};
            }
        }
        if(options["print_shell"].toBool() && d->printHull()){
            for(auto*w:d->findChildren<QDoubleSpinBox*>()){auto field=w->property("print_value").toString();if(options.contains(field))w->setValue(options[field].toDouble());}
            for(auto*w:d->findChildren<QListWidget*>())if(w->property("print_layers").toBool()&&options.contains("layers")){
                const auto ids=options["layers"].toArray();for(int i=0;i<w->count();++i){auto* item=w->item(i);
                    item->setCheckState(ids.contains(item->data(Qt::UserRole).toInt())?Qt::Checked:Qt::Unchecked);}
            }
            workflowCase(key+".no-auto-generation",!d->printHull()->pending() && d->printHull()->evidence()["builds"].toInt()==0);
            workflowCase(key+".no-section-preview-controls",d->printHull()->findChildren<QSlider*>().isEmpty()
                         && d->printHull()->findChildren<QPushButton*>().isEmpty());
            *previewStage=3;
        }
        }
        if(c["preview"].toBool()&&*previewStage==0){auto* preview=d->gridPreview();if(!preview){workflowCases_.append(QJsonObject{{"name",key+".preview-entry"},{"status","not_run"}});timer->stop();timer->deleteLater();d->reject();return;}
            if (c["check_wave_switch"].isDouble()) {
                const double near=c["check_wave_switch"].toDouble(), far=near/1.5*5, side=far/std::sqrt(3.);
                const QMap<QString,double> expected{{"r0",near},{"r1",far},{"wave_x0",near},{"wave_x1",far},
                                                    {"wave_y0",-side},{"wave_y1",side}};
                QMap<QString,QLineEdit*> fields;
                for (auto* edit : d->findChildren<QLineEdit*>()) {
                    const auto field=edit->property("exchange_number").toString();
                    if (expected.contains(field)) fields.insert(field,edit);
                }
                for (auto* tabs : d->findChildren<QTabWidget*>())
                    for (int page=0;page<tabs->count();++page)
                        if (fields.contains("r0")&&tabs->widget(page)->isAncestorOf(fields.value("r0")))
                            tabs->setCurrentIndex(page);
                bool shown=fields.size()==expected.size();
                for (auto it=fields.cbegin();it!=fields.cend();++it) {
                    bool numeric=false;
                    const auto value=it.value()->text().toDouble(&numeric);
                    shown&=it.value()->isVisible()&&it.value()->isReadOnly()&&numeric&&
                        std::abs(value-expected.value(it.key()))<1e-8;
                }
                workflowCase(key+".automatic-wave-bounds-before-preview",shown&&preview->evidence()["launches"].toInt()==0);
                d->grab().save(workflowOutput_+"/views/"+key+"-automatic-wave-bounds.png");
            }
            for(auto* tabs:d->findChildren<QTabWidget*>())if(tabs->indexOf(preview)>=0)tabs->setCurrentWidget(preview);
            preview->requestNow();if(c["preview_cancel"].toBool())preview->cancel();*previewStage=1;return;
        }
        if (c["format"]=="fef" || c["format"]=="part" ||
            (c["method"]=="import" && (c["format"]=="hull" || c["format"]=="waves")) ||
            c["format"]=="michlet" || c["format"]=="addmass" || c["format"]=="arch_hll" ||
            c["format"]=="arch_app" || c["format"]=="pam") {
            bool label = false, choice = false;
            for (auto* field : d->findChildren<QLabel*>())
                label |= field->isVisible() && field->property("exchange_fixed_units").toBool() && !field->text().isEmpty();
            for (auto* combo : d->findChildren<QComboBox*>())
                choice |= combo->isVisible() && combo->property("exchange_field")=="units";
            workflowCase(key+".file-owned-units", label && !choice);
        }
        QList<QPushButton*> buttons;for(auto*b:d->findChildren<QPushButton*>())if(b->property("exchange_action")==c["method"].toString())buttons.append(b);
        if(buttons.size()!=1){workflowCases_.append(QJsonObject{{"name",key+".submit-entry"},{"status","not_run"}});timer->stop();timer->deleteLater();d->reject();return;}
        *submitted=true;d->grab().save(workflowOutput_+"/views/"+key+".png");
        for(auto* tabs:d->findChildren<QTabWidget*>())if(tabs->property("exchange_tabs").toBool()){int original=tabs->currentIndex();for(int i=0;i<tabs->count();++i){tabs->setCurrentIndex(i);d->grab().save(workflowOutput_+"/views/"+key+"-tab-"+QString::number(i)+".png");}tabs->setCurrentIndex(original);}
        const QDir workspace(QFileInfo(QFileInfo(session_.modelPath()).absolutePath()).absolutePath());
        const auto previous=workspace.entryList({"request-*"},QDir::Dirs|QDir::NoDotAndDotDot);
        if(c.contains("confirm_zero_faces")||c.contains("confirm_obj_fit")){
            // Separate timer: the submission timer is still dispatching while
            // the production confirmation dialog runs its nested event loop.
            auto* confirmation=new QTimer(d);confirmation->setInterval(10);
            connect(confirmation,&QTimer::timeout,d,[this,d,c,key,confirmation]{
                auto* message=dynamic_cast<StudioQuestion*>(frontStudioDialog());
                if(message&&message->parentWidget()==d&&message->isVisible()){
                    confirmation->stop();confirmation->deleteLater();
                    const bool fit=c.contains("confirm_obj_fit");
                    auto* button=message->choice(QDialog::Accepted);
                    workflowCase(key+(fit?".fit-review-no-default-commit":".zero-face-warning-no-default-commit"),
                                 button&&!button->isDefault()&&!button->autoDefault());
                    workflowArtifacts_[key+(fit?"_fit_confirmation":"_zero_face_warning")]=message->text();
                    if(button&&c[fit?"confirm_obj_fit":"confirm_zero_faces"].toBool())button->click();else message->close();
                }
            });confirmation->start();
        }
        if(c["method"]=="export")answerExchangeSaveDialog(d,c["path"].toString(),c["cancel_save"].toBool(),
            [this,key](const QString& suggested){workflowArtifacts_[key+"_suggested_file"]=suggested;});
        buttons[0]->click();
        if(observeStatusLayout)observeStatusLayout("submitted");
        if(c["late_cancel"].toBool()) {
            // Diagnostic only: delay UI dispatch until the production worker
            // commits a result, then cancel before receiveCad can write it.
            QElapsedTimer deadline;deadline.start();bool produced=false;
            while(!produced && deadline.elapsed()<3000) {
                for(const auto &name:workspace.entryList({"request-*"},QDir::Dirs|QDir::NoDotAndDotDot))
                    if(!previous.contains(name) && QFileInfo::exists(workspace.filePath(name+"/cad.json")))produced=true;
                if(!produced)QThread::msleep(1);
            }
            workflowCase(key+".result-pending-before-cancel",produced && session_.busy());d->reject();
        }
    });timer->start();entries[0]->trigger();
}
