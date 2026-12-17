#include <QToolButton>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "main_window.h"
#include "core/arrangement_model.h"
#include "core/object_catalog.h"
#include <QTreeWidget>
#include "layer_panel.h"
#include <QAbstractItemView>
#include <QUuid>
#include "document_workspace.h"
#include "preferences_dialog.h"
#include "performance_dialog.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QApplication>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QCursor>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QFileDialog>
#include <QPlainTextEdit>
#include <QShortcut>
#include <QSettings>
#include <QScopedValueRollback>
#include <QAction>
#include <QStatusBar>
#include <QTextEdit>
#include <QTimer>
#include <stdexcept>

void MainWindow::loadPreferences(const QString& filename){
    preferencesStore_=std::make_unique<PreferencesStore>(filename);
    try{auto values=preferencesStore_->read();auto error=validatePreferences(values);
        if(!error.isEmpty())throw std::runtime_error(error.toStdString());
        preferences_=values;session_.setPreferences(nativePreferenceOptions(values),values.value("directories").toObject()["temporary"].toString());
        updatePreferenceAppearance();
        const auto path=preferencesStore_->filename()+".views.ini";
        QSettings settings(path,QSettings::IniFormat);
        for(auto* view:views_){
            view->setPointNudgeStep(settings.value("modeling/nudge_step_metres",.01).toDouble());
            const auto prefix="projection/"+QString::number(int(view->projection()))+"/";
            const auto value=[&](const QString& key){return settings.value(prefix+key);};
            view->onViewSettingsChanged={};
            const int selection=value("selection_mode").toInt();
            if(selection>=int(HullEntity::Point)&&selection<=int(HullEntity::Equipment))
                view->setSelectionKind(HullEntity(selection));
            view->restoreDisplayMode(value("mode").toString());
            view->setCoordinateAxis(value("axis").toInt());
            view->setFocalLength(value("lens").toInt());
            const auto components=value("light").toList();
            if(components.size()==6){
                HullLight light;
                light.direction={components[0].toDouble(),components[1].toDouble(),components[2].toDouble()};
                light.ambient=components[3].toInt();light.intensity=components[4].toInt();light.enabled=components[5].toBool();
                view->setLight(light);
            }
            view->onViewSettingsChanged=[this,path,prefix,view](const QString& key){
                QVariant setting;
                if(key=="mode")setting=view->displayModeKey();
                else if(key=="selection_mode")setting=int(view->preferredSelectionKind());
                else if(key=="axis")setting=view->coordinateAxis();
                else if(key=="lens")setting=view->focalLength();
                else if(key=="light"){
                    refreshLightDialog(view);
                    const auto l=view->light();
                    setting=QVariantList{l.direction.x,l.direction.y,l.direction.z,l.ambient,l.intensity,l.enabled};
                }else return;
                QSettings(path,QSettings::IniFormat).setValue(prefix+key,setting);
            };
        }
        for(auto* action:findChildren<QAction*>()){
            const auto key=action->property("viewPreference").toString();
            if(key.isEmpty())continue;
            const auto saved=settings.value(key);
            if(saved.isValid()){
                action->setChecked(saved.toBool());
                // File-provided overlay defaults apply until the first explicit choice.
                if(key=="overlay_grid")for(auto* v:views_)v->setGridVisible(saved.toBool());
            }
            if(!action->property("viewPreferenceBound").toBool()){
                action->setProperty("viewPreferenceBound",true);
                connect(action,&QAction::triggered,this,[this,key,action]{
                    QSettings(preferencesStore_->filename()+".views.ini",QSettings::IniFormat).setValue(key,action->isChecked());
                });
            }
        }
        if(std::none_of(viewActions_.begin(),viewActions_.end(),[](auto* a){return a->isChecked();}))
            viewActions_.back()->setChecked(true);
        layoutViews();
    }catch(const std::exception& e){showStatusMessage(QString::fromUtf8(e.what()),StudioMessageRole::Warning);}
}
void MainWindow::updatePreferenceAppearance(){
    const auto requested=preferences_.value("ui_language").toString("zh");
    if(requested!=uiLanguage()){
        const auto error=setUiLanguage(requested);
        if(!error.isEmpty())showStatusMessage(error,StudioMessageRole::Warning);
    }
    if(languageShortcut_)languageShortcut_->setEnabled(preferences_.value("quick_language_enabled").toBool());
    activatePreferences(preferences_);selectStudioTheme(preferences_.value("theme").toString());
    const auto colors=preferenceAppearance(preferences_);
    for(auto* view:views_)view->setGraphicPreferences(colors);
    if(stationCanvas_)stationCanvas_->setGraphicPreferences(colors);
    if(studioBar_)studioBar_->setIconSize(preferences_.value("tool_icon_size").toInt(20));
}
// Keep CAD data local to the model. Text editors and tables own the system clipboard.
bool MainWindow::copyModelSelection(bool fromLayerList){
    const auto m=session_.model();
    if(!m||session_.busy())return false;
    modelClip_={};
    QJsonObject clip{{"document",m->documentId},{"units",m->units}};
    const double unit=fs::arr::metres(*m);
    fs::Vec3 lo{},hi{};
    bool located=false;
    auto include=[&](fs::Vec3 p){
        if(!located){lo=hi=p;located=true;}
        lo={qMin(lo.x,p.x),qMin(lo.y,p.y),qMin(lo.z,p.z)};
        hi={qMax(hi.x,p.x),qMax(hi.y,p.y),qMax(hi.z,p.z)};
    };
    const auto a=m->arrangement,parts=a["parts"].toObject(),types=a["types"].toObject();
    auto deviceAnchor=[&](QJsonObject p){
        auto q=fs::arr::xyz(p);include({q.x/unit,q.y/unit,q.z/unit});
    };
    auto* tree=layers_?layers_->findChild<QTreeWidget*>("object_tree"):nullptr;
    QSet<QString> roots;
    if(tree&&!tree->isHidden()&&!fromLayerList&&(!selectedDevices_.isEmpty()||tree->hasFocus()||selectionKind_==HullEntity::Equipment))
        for(auto* item:tree->selectedItems())roots.insert(item->data(0,Qt::UserRole).toString());
    if(!roots.isEmpty()&&std::any_of(roots.begin(),roots.end(),[&](const auto& id){
        return !parts.contains(id);
    })){
        fs::objects::Catalog catalog(*m);
        for(auto id:roots)if(!catalog.rows.contains(id))return false;
        for(auto id:catalog.leaves(roots)){
            const auto row=catalog.rows.value(id);
            if(row.part())deviceAnchor(row.fields);
            else if(row.kind=="decks")include({(row.fields["x0"].toDouble()+row.fields["x1"].toDouble())/(2*unit),
                row.fields["offset"].toDouble()/unit,row.fields["z"].toDouble()/unit});
            else if(row.kind=="transverse")include({row.fields["at"].toDouble()/unit,0,0});
            else if(row.kind=="longitudinal")include({0,row.fields["at"].toDouble()/unit,0});
        }
        clip["object_roots"]=QJsonArray::fromStringList(roots.values());
        clip["source"]=catalog.a;
    }else if(!selectedDevices_.isEmpty()){
        QJsonObject rows,definitions,peers;
        for(const auto& id:selectedDevices_){
            const auto p=parts.value(id).toObject();
            if(p.isEmpty())return false;
            const auto key=p["type"].toString();
            definitions[key]=types.value(key);rows[id]=p;deviceAnchor(p);
        }
        for(auto it=parts.begin();it!=parts.end();++it){
            const auto source=it.value().toObject()["reflectionOf"].toString();
            if(rows.contains(source))peers[source]=true;
        }
        clip["devices"]=rows;clip["definitions"]=definitions;clip["peers"]=peers;
    }else if(fromLayerList||!selectedLayerRoots_.isEmpty()){
        auto roots=selectedLayerRoots_;
        if(fromLayerList)roots={layers_->selectedLayerId()};
        QJsonArray ids;QSet<int> numbers;
        for(auto id:roots){
            const auto* layer=m->layer(id);
            if(!layer||!layer->fileLayerNumber)return false;
            ids.append(double(id));numbers.insert(*layer->fileLayerNumber);
        }
        const auto parents=a["parents"].toObject();
        auto inside=[&](int n){return std::any_of(numbers.begin(),numbers.end(),[&](int root){return fs::arr::within(parents,n,root);});};
        QSet<fs::EntityId> scope;
        for(const auto& l:m->layers)if(l.fileLayerNumber&&inside(*l.fileLayerNumber))scope.insert(l.id);
        for(const auto& f:m->faces)if(scope.contains(f.layer))
            for(auto id:f.points)if(auto p=m->point(id))include(p->position);
        for(auto v:parts){auto p=v.toObject();if(p.contains("layer")&&inside(p["layer"].toInt())&&!p.contains("reflectionOf"))deviceAnchor(p);}
        if(!located)include({});
        clip["layer_ids"]=ids;
    }else{
        QSet<fs::EntityId> vertices;
        QVector<const fs::ControlFace*> faces;
        if(selectionKind_==HullEntity::Point)vertices=selection_;
        if(selectionKind_==HullEntity::Edge)for(const auto& e:m->edges)if(entitySelection_.contains(e.id)){
            vertices.insert(e.a);vertices.insert(e.b);
        }
        if(selectionKind_==HullEntity::Face)for(const auto& f:m->faces)if(entitySelection_.contains(f.id)){
            faces.append(&f);for(auto id:f.points)vertices.insert(id);
        }
        QHash<fs::EntityId,int> index;
        QJsonArray points,edges,polygons;
        for(const auto& p:m->points)if(vertices.contains(p.id)){
            const auto v=p.position;include(v);index[p.id]=points.size();
            points.append(QJsonObject{{"p",QJsonArray{v.x,v.y,v.z}},{"type",p.vertexType},{"locked",p.locked}});
        }
        if(!located||index.size()!=vertices.size())return false;
        QSet<QPair<int,int>> boundary;
        for(auto* f:faces){
            QJsonArray polygon;int prev=index.value(f->points.last());
            for(auto id:f->points){
                int i=index.value(id);polygon.append(i);boundary.insert({qMin(i,prev),qMax(i,prev)});prev=i;
            }
            polygons.append(QJsonObject{{"vertices",polygon},{"layer",double(f->layer)}});
        }
        for(const auto& e:m->edges){
            const int i=index.value(e.a,-1),j=index.value(e.b,-1);
            if((selectionKind_==HullEntity::Edge&&entitySelection_.contains(e.id))||boundary.contains({qMin(i,j),qMax(i,j)}))
                edges.append(QJsonArray{i,j,e.crease});
        }
        clip["vertices"]=points;clip["segments"]=edges;clip["polygons"]=polygons;
    }
    fs::arr::put(clip,{(lo.x+hi.x)/2,(lo.y+hi.y)/2,(lo.z+hi.z)/2});
    modelClip_=clip;return true;
}

bool MainWindow::pasteModelSelection(HullView* view,QPointF pixel){
    const auto m=session_.model();
    if(!view||!m||session_.busy()||modelClip_.isEmpty()||modelClip_["document"]!=m->documentId||modelClip_["units"]!=m->units)return false;
    const auto shift=view->pasteOffset(fs::arr::xyz(modelClip_),pixel);
    if(!shift)return false;
    const double unit=fs::arr::metres(*m);
    const fs::Vec3 delta{shift->x*unit,shift->y*unit,shift->z*unit};
    if(modelClip_.contains("layer_ids"))
        return session_.editTopology("layer_transform",{{"action","copy"},{"layer_ids",modelClip_["layer_ids"]},
            {"values",QJsonArray{delta.x,delta.y,delta.z}}});
    if(modelClip_.contains("object_roots")){
        auto original=*m;
        original.arrangement=modelClip_["source"].toObject();
        fs::objects::Catalog next(original);
        next.a=fs::objects::organized(*m,m->arrangement);
        QSet<QString> roots;
        for(auto id:modelClip_["object_roots"].toArray())roots.insert(id.toString());
        const auto groups=next.a["groups"].toObject();
        for(auto id:roots){
            auto& row=next.rows[id];
            if(!groups.contains(row.parent()))row.fields.remove(row.group()?"parent":"group");
        }
        if(next.translate(roots,delta,true,&original.arrangement).isEmpty())return false;
        auto a=fs::arr::syncReflections(next.a);a["version"]=1;
        try{fs::arr::validate(a);fs::arr::checkEquipmentBudget(a);}
        catch(const std::exception&){return false;}
        return layers_->onArrangement(*m,a);
    }
    if(modelClip_.contains("devices")){
        auto a=m->arrangement,parts=a["parts"].toObject(),types=a["types"].toObject();
        auto uuid=[](){return QUuid::createUuid().toString(QUuid::WithoutBraces);};
        QHash<QString,QString> copied;
        const auto rows=modelClip_["devices"].toObject();
        for(auto it=rows.begin();it!=rows.end();++it){
            auto p=it.value().toObject();const auto t=p["type"].toString();
            if(!copied.contains(t)){
                copied[t]=uuid();types[copied[t]]=modelClip_["definitions"].toObject().value(t);
            }
            p["type"]=copied[t];auto pos=fs::arr::xyz(p);
            fs::arr::put(p,{pos.x+delta.x,pos.y+delta.y,pos.z+delta.z});
            const auto id=uuid();parts[id]=p;
            if(modelClip_["peers"].toObject().contains(it.key()))parts[uuid()]=QJsonObject{{"reflectionOf",id}};
        }
        a["parts"]=parts;a["types"]=types;
        return layers_->onArrangement(*m,fs::arr::syncReflections(a));
    }
    return session_.editTopology("paste_geometry",{{"vertices",modelClip_["vertices"]},{"segments",modelClip_["segments"]},
        {"polygons",modelClip_["polygons"]},{"delta",QJsonArray{shift->x,shift->y,shift->z}}});
}

bool MainWindow::eventFilter(QObject* watched,QEvent* event){
    // Each open document installs a filter. Resolve the receiver's owner before
    // claiming Save, including separate windows and reparented tool tabs.
    if(save_&&(event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress)&&
       !QApplication::activePopupWidget()){
        auto* key=static_cast<QKeyEvent*>(event);
        auto* receiver=qobject_cast<QWidget*>(watched);
        if(receiver&&save_->shortcuts().contains(QKeySequence(key->keyCombination()))){
            MainWindow* owner=nullptr;
            for(QWidget* p=receiver;p;p=p->parentWidget()){
                if(qobject_cast<QFileDialog*>(p)||qobject_cast<QMessageBox*>(p))break;
                if(auto* doc=dynamic_cast<MainWindow*>(p)){owner=doc;break;}
                if(auto* host=dynamic_cast<DocumentWorkspace*>(p)){owner=host->active();break;}
            }
            if(owner==this&&session_.ready()&&save_->isEnabled()){
                key->accept();
                if(event->type()==QEvent::ShortcutOverride||key->isAutoRepeat())return true;
                const auto document=session_.model()->documentId;
                // Finish an active cell or numeric entry before serializing the document.
                if(auto* focus=QApplication::focusWidget();focus&&focus->window()==receiver->window()&&
                   (qobject_cast<QLineEdit*>(focus)||qobject_cast<QAbstractSpinBox*>(focus)))
                    focus->clearFocus();
                if(!session_.ready()||session_.model()->documentId!=document)return true;
                if(!session_.busy())save_->trigger();
                else if(session_.pendingFilePath().isEmpty())save_->setProperty("save_after_edit",document);
                return true;
            }
        }
    }
    const auto viewportFor=[this](const QWidget* widget)->HullView*{
        if(stationCanvas_&&widget&&stationCanvas_->isVisible()&&
           (widget==stationCanvas_||stationCanvas_->isAncestorOf(widget)))return stationCanvas_;
        for(const auto* at=widget;at&&at->window()==window();at=at->parentWidget())
            for(auto* view:views_)if(view&&view==at&&view->isVisibleTo(this))return view;
        return nullptr;
    };
    if(event->type()==QEvent::FocusIn){
        if(auto* view=viewportFor(qobject_cast<QWidget*>(watched));view&&view!=stationCanvas_)lastSelectionView_=view;
    }
    if(event->type()==QEvent::KeyPress&&!QApplication::activePopupWidget()){
        auto* key=static_cast<QKeyEvent*>(event);
        auto* focus=qobject_cast<QWidget*>(watched);
        if(focus&&key->key()==Qt::Key_Delete&&key->modifiers()==Qt::NoModifier&&layers_){
            auto* canvas=viewportFor(focus);
            if(canvas&&focus==canvas&&canvas!=stationCanvas_&&canvas->selectionKind()==HullEntity::Equipment){
                if(!key->isAutoRepeat()&&!session_.busy())layers_->deleteSelectedObjects();
                key->accept();return true;
            }
        }
        if(focus&&key->key()==Qt::Key_Delete&&!key->isAutoRepeat()&&layers_&&focus->objectName()=="object_tree"){
            auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
            if(tree&&!tree->isHidden()&&!tree->selectedItems().isEmpty()){
                if(tree->selectedItems().size()==1){
                    auto* del=qobject_cast<QToolButton*>(tree->itemWidget(tree->selectedItems().first(),1));
                    if(del&&del->isEnabled())del->click();
                }else showStatusMessage(uiText("请单选要删除的对象。"));
                key->accept();return true;
            }
        }
        if(focus&&(key->matches(QKeySequence::Copy)||key->matches(QKeySequence::Paste))){
            const bool copy=key->matches(QKeySequence::Copy);
            const bool list=layerDialog_&&focus->window()==layerDialog_&&
                (focus->objectName()=="layer_tree"||focus->objectName()=="layer_list");
            auto* canvas=viewportFor(focus);
            const bool objects=layerDialog_&&focus->window()==layerDialog_&&focus->objectName()=="object_tree";
            if(objects&&copy&&qobject_cast<QTreeWidget*>(focus)->selectedItems().isEmpty())return false;
            if((list||objects||(canvas&&focus==canvas&&canvas!=stationCanvas_))&&!key->isAutoRepeat()){
                if(copy&&copyModelSelection(list)){key->accept();return true;}
                if(!copy&&!modelClip_.isEmpty()){
                    const auto cursor=QCursor::pos();
                    for(auto* v:views_)if(v->isVisible()&&v->rect().contains(v->mapFromGlobal(cursor))){
                        if(!pasteModelSelection(v,v->mapFromGlobal(cursor)))showStatusMessage(uiText("无法在当前位置粘贴。"));
                        key->accept();return true;
                    }
                }
            }
        }
        const bool station=focus&&stationEditor_&&focus->window()==stationEditor_;
        if(key->modifiers()==Qt::NoModifier&&key->key()>=Qt::Key_1&&key->key()<=(station?Qt::Key_2:Qt::Key_7)&&
           focus&&(station||(focus->window()==window()&&isAncestorOf(focus)))){
            bool typing=false;
            for(auto* at=focus;at&&at!=this;at=at->parentWidget())
                if(qobject_cast<QLineEdit*>(at)||qobject_cast<QAbstractSpinBox*>(at)||qobject_cast<QTextEdit*>(at)||
                   qobject_cast<QPlainTextEdit*>(at)||qobject_cast<QComboBox*>(at)){typing=true;break;}
            auto* keyboardView=viewportFor(focus);
            auto* target=viewportFor(QApplication::widgetAt(QCursor::pos()));
            if(!target||target->window()!=focus->window())target=keyboardView;
            if(!typing&&target&&(!keyboardView||keyboardView->canChooseSelectionMode())&&
               target->canChooseSelectionMode()){
                if(!key->isAutoRepeat()){
                    target->chooseSelectionModeByKey(key->key());
                    if(!station)lastSelectionView_=target;
                    target->setFocus(Qt::ShortcutFocusReason);
                }
                key->accept();
                return true;
            }
        }
    }
    // Qt can block a shortcut owned by the main window while a modal child is active.
    // Handle the same binding at the focused widget, without intercepting other keys.
    if(languageShortcut_&&languageShortcut_->isEnabled()&&
       (event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress)){
        const auto* key=static_cast<QKeyEvent*>(event);
        if(QKeySequence(key->keyCombination())==languageShortcut_->key()){
            for(auto* owner=watched;owner;owner=owner->parent())if(owner==this){
                event->accept();
                if(event->type()==QEvent::KeyPress&&!key->isAutoRepeat())switchUiLanguage();
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched,event);
}
void MainWindow::switchUiLanguage(){
    if(!preferencesStore_||preferencesPending_)return;
    try{
        // Read again so changes saved by another window/component are retained.
        auto values=preferencesStore_->read();
        if(!values.value("quick_language_enabled").toBool())return;
        values["ui_language"]=uiLanguage();
        const auto [current,next]=quickUiLanguages(values);
        const auto error=checkUiLanguage(next);
        if(!error.isEmpty()){showError(error);return;}
        values["ui_language"]=next;
        values["quick_language_first"]=next;
        values["quick_language_second"]=current;
        preferencesStore_->save(values);
        // Language changes have no backend request, document revision or undo item.
        preferences_["ui_language"]=next;
        preferences_["quick_language_first"]=next;
        preferences_["quick_language_second"]=current;
        storedPreferences_=values;
        if(preferencesDialog_)preferencesDialog_->setLanguageValue(next,current);
        activatePreferences(values);
        const auto issue=setUiLanguage(next);
        if(!issue.isEmpty())showError(issue);
        else for(auto* view:views_)view->update();
    }catch(const std::exception& e){showError(QString::fromUtf8(e.what()));}
}
void MainWindow::editPreferences(){
    if(preferencesDialog_){preferencesDialog_->raise();preferencesDialog_->activateWindow();return;}
    if(session_.busy())return;
    try{
        if(!preferencesStore_)throw std::runtime_error(uiText("偏好设置的保存位置不可用。"));
        storedPreferences_=preferencesStore_->read();
        // Verification uses its private settings and must not read legacy user QSettings.
        const auto solverDefault=workflow_?QString{}:PerformanceDialog::defaultSolverDirectory();
        QJsonObject underwaterDefaults;
        if(const auto model=session_.model())
            underwaterDefaults={{"shade",model->shadeUnderwater},{"color",qint64(model->underwaterColor)}};
        PreferencesDialog dialog(storedPreferences_,this,solverDefault,underwaterDefaults);preferencesDialog_=&dialog;
        dialog.setAttribute(Qt::WA_DontShowOnScreen,workflow_);
        dialog.onApply=[this](const QJsonObject& values){applyPreferences(values);};
        runStudioDialog(dialog);preferencesDialog_=nullptr;
        if(preferencesWorkflow_)QTimer::singleShot(0,this,[this]{preferencesStep("closed");});
    }catch(const std::exception& e){preferencesDialog_=nullptr;showError(QString::fromUtf8(e.what()));}
}
void MainWindow::applyPreferences(const QJsonObject& values){
    if(!preferencesDialog_||preferencesPending_)return;
    if(values==storedPreferences_){preferencesDialog_->saved();return;}
    const auto error=validatePreferences(values);if(!error.isEmpty()){preferencesDialog_->showFailure(error);return;}
    const auto languageError=checkUiLanguage(values.value("ui_language").toString("zh"));
    if(!languageError.isEmpty()){preferencesDialog_->showFailure(languageError);return;}
    if(values.value("quick_language_enabled").toBool()){
        const auto [first,second]=quickUiLanguages(values);
        for(const auto& id:{first,second}){
            const auto issue=checkUiLanguage(id);
            if(!issue.isEmpty()){preferencesDialog_->showFailure(issue);return;}
        }
        if(first==second){
            preferencesDialog_->showFailure(uiText("请选择两种不同的语言。"));return;
        }
    }
    // Persist first; a rejected backend publication rolls the file back. This
    // avoids applying a setting that could not be saved (full disk/conflict).
    try{preferencesStore_->save(values);}catch(const std::exception& e){preferencesDialog_->showFailure(QString::fromUtf8(e.what()));return;}
    pendingPreferences_=values;preferencesPending_=true;preferencesDialog_->setBusy(true);
    if(session_.ready()&&nativePreferenceOptions(values)!=nativePreferenceOptions(preferences_)){
        if(!session_.configurePreferences(nativePreferenceOptions(values))&&preferencesPending_)preferencesFinished(uiText("设置未能提交，请稍后重试。"));
    }else preferencesFinished();
}
void MainWindow::preferencesFinished(const QString& error){
    if(!preferencesPending_)return;
    preferencesPending_=false;
    if(!error.isEmpty()){
        auto message=error;try{preferencesStore_->save(storedPreferences_);}catch(const std::exception& e){message+=uiText("\n原设置文件未能恢复：")+QString::fromUtf8(e.what());}
        if(preferencesDialog_)preferencesDialog_->showFailure(message);
        return;
    }
    preferences_=pendingPreferences_;storedPreferences_=preferences_;
    session_.setPreferences(nativePreferenceOptions(preferences_),preferences_.value("directories").toObject()["temporary"].toString());
    updatePreferenceAppearance();
    if(workspace_)for(auto* document:workspace_->documents()){
        if(document==this||!document->preferencesStore_||document->preferencesPending_||
           document->preferencesStore_->filename()!=preferencesStore_->filename())continue;
        document->preferences_=preferences_;
        document->session_.setPreferences(nativePreferenceOptions(preferences_),preferences_.value("directories").toObject()["temporary"].toString());
        document->updatePreferenceAppearance();
    }
    updateState();showStatusMessage(uiText("偏好设置已保存。"));
    if(preferencesDialog_)preferencesDialog_->saved();
}
