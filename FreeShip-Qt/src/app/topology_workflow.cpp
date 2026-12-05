#include "studio_question.h"
#include "main_window.h"
#include "studio_ui.h"
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QMouseEvent>
#include <QTabWidget>
#include <QToolButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QComboBox>
#include <stdexcept>

namespace {
QByteArray read(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error("Missing topology artifact");return f.readAll();}
}
void MainWindow::verifyTopology(const QString& model,const QString& output){
    topologyWorkflow_=true;verifyWorkflow(model,output);
}
void MainWindow::topologyStep(const QString& method){
    if(workflowFinished_)return;
    try {
        auto model=session_.model();
        auto dialogAction=[this](QAction* action,bool accept) {
            if(!action->isEnabled())throw std::runtime_error("Production dialog action is disabled");
            bool handled=false;QString error;QTimer timer;timer.setSingleShot(true);
            connect(&timer,&QTimer::timeout,this,[&]{
                auto* dialog=qobject_cast<QDialog*>(frontStudioDialog());
                if(!dialog){error="Production modal dialog not found";return;}
                if(!dialog->testAttribute(Qt::WA_DontShowOnScreen)){error="Verification dialog is not private";dialog->reject();return;}
                auto* buttons=dialog->findChild<QDialogButtonBox*>();
                if(!accept){handled=dialog->close();return;}
                auto* button=buttons?buttons->button(QDialogButtonBox::Ok):nullptr;
                if(auto* question=dynamic_cast<StudioQuestion*>(dialog))button=question->choice(QDialog::Accepted);
                if(button){handled=true;button->click();}else {error="Missing dialog button role";dialog->reject();}
            });
            timer.start(0);action->trigger();timer.stop();
            if(!handled)throw std::runtime_error(error.isEmpty()?"Production dialog was not invoked":error.toStdString());
        };
        auto newPosition=[&](int index){return fs::Vec3{editingOriginal_->maximum.x+4+(index==1?2:0),index==2?3.0:1.0,editingOriginal_->maximum.z+2};};
        auto rememberPoint=[&]{
            const fs::ControlPoint* created=nullptr;
            for(const auto& p:model->points)if(!editingChanged_->point(p.id)){if(created)throw std::runtime_error("Unexpected extra point");created=&p;}
            if(!created)throw std::runtime_error("New point missing");
            editingMoves_.append({created->id,created->position});editingChanged_=model;
        };
        switch(workflowStage_++) {
        case 0: {
            if(method!="load")throw std::runtime_error("Expected topology load");
            captureWorkflow("original");editingOriginal_=model;workflowOriginalDigest_=read(session_.scenePath());
            // QWidget::grab activates the complete hidden-window layout. Do
            // not inspect child geometry left over from the probe's initial sizes.
            const auto initialImage=grab();
            workflowCase("studio_toolbar_present",findChild<QWidget*>("StudioToolbar")!=nullptr);
            workflowCase("studio_uses_original_icons",!studioIcon("Point").isNull()&&!studioIcon("ViewBody").isNull());
            workflowCase("original_four_view_order",viewFrames_[1]->geometry().left()<viewFrames_[0]->geometry().left()&&viewFrames_[1]->geometry().top()==viewFrames_[0]->geometry().top());
            workflowCase("inspector_initially_collapsed",inspector_->isHidden());
            viewActions_[1]->trigger();workflowCase("view_toggle_hides_only_own_view",viewFrames_[1]->isHidden()&&!viewFrames_[0]->isHidden());
            viewActions_[1]->trigger();QApplication::processEvents();
            workflowCase("view_toggle_restores_view",!viewFrames_[1]->isHidden());
            auto* toolbar=findChild<QWidget*>("StudioToolbar");
            toolbar->grab().save(workflowOutput_+"/studio-toolbar.png");
            initialImage.save(workflowOutput_+"/studio-main-window.png");
            const auto originalSize=size();resize(860,640);QApplication::processEvents();
            grab().save(workflowOutput_+"/studio-narrow.png");
            auto* rail=findChild<QWidget*>("StudioSideToolbar");
            const auto buttons=rail->findChildren<QToolButton*>();
            workflowCase("narrow_toolbar_keeps_overflow_entries",rail->isVisibleTo(this)&&
                std::any_of(buttons.begin(),buttons.end(),[rail](auto* b){return b->defaultAction()&&b->isVisibleTo(rail);}));
            resize(originalSize);QApplication::processEvents();
            setSelectionKind(HullEntity::Edge);
            const fs::ControlEdge* chosen=nullptr;
            for(const auto& edge:model->edges){auto* a=model->point(edge.a);auto* b=model->point(edge.b);if(a&&b&&a->batchMovable&&b->batchMovable){chosen=&edge;break;}}
            if(!chosen)throw std::runtime_error("No editable edge");
            workflowPoint_=chosen->id;
            selectEntities(HullEntity::Edge,{chosen->id});
            workflowCase("split_action_available",splitEdge_->isEnabled());splitEdge_->trigger();break;
        }
        case 1: {
            if(method!="modeling")throw std::runtime_error("Expected the shared split-edges action");
            captureWorkflow("split");editingChanged_=model;workflowMovedDigest_=read(session_.scenePath());
            workflowCase("split_creates_one_point_and_edge",model->points.size()==editingOriginal_->points.size()+1&&model->edges.size()==editingOriginal_->edges.size()+1&&model->faces.size()==editingOriginal_->faces.size());
            bool unchanged=true;
            for(const auto& point:editingOriginal_->points){auto* p=model->point(point.id);unchanged=unchanged&&p&&p->position.x==point.position.x&&p->position.y==point.position.y&&p->position.z==point.position.z;}
            workflowCase("split_keeps_existing_point_ids_and_coordinates",unchanged);
            undo_->trigger();break;
        }
        case 2:
            captureWorkflow("undo");workflowCase("undo_restores_scene",read(session_.scenePath())==workflowOriginalDigest_);
            workflowCase("undo_restores_point_count",model->points.size()==editingOriginal_->points.size());redo_->trigger();break;
        case 3:
            captureWorkflow("redo");workflowCase("redo_restores_scene",read(session_.scenePath())==workflowMovedDigest_);
            workflowCase("redo_restores_split_point_ids",model->points.size()==editingChanged_->points.size()&&model->points.back().id==editingChanged_->points.back().id);
            if(!session_.save(workflowOutput_+"/topology-saved.fbm"))throw std::runtime_error("Save not submitted");
            break;
        case 4:
            if(method!="save")throw std::runtime_error("Expected topology save");
            workflowCase("save_clears_modified",!session_.modified());
            if(!session_.load(workflowOutput_+"/topology-saved.fbm"))throw std::runtime_error("Reopen not submitted");
            break;
        case 5:
            captureWorkflow("reopened");workflowCase("reopened_topology_counts",model->points.size()==editingChanged_->points.size()&&model->edges.size()==editingChanged_->edges.size()&&model->faces.size()==editingChanged_->faces.size());
            workflowCase("reopened_scene_exact",read(session_.scenePath())==workflowMovedDigest_);
            editingChanged_=model;editingMoves_.clear();
            placePoint_->trigger();placePoint_->trigger();
            workflowCase("new_point_cancel_preserves_document",session_.model()==model&&!session_.busy()&&!session_.modified());
            placePoint_->trigger();views_[0]->onPointCreationRequested(newPosition(0));break;
        case 6:
            rememberPoint();workflowCase("placement_callback_exact_coordinates",editingMoves_.back().position.x==float(newPosition(0).x)&&editingMoves_.back().position.y==float(newPosition(0).y)&&editingMoves_.back().position.z==float(newPosition(0).z));
            views_[0]->onPointCreationRequested(newPosition(1));break;
        case 7:
            rememberPoint();views_[0]->onPointCreationRequested(newPosition(2));break;
        case 8: {
            rememberPoint();endPointPlacement();setSelectionKind(HullEntity::Point);QSet<fs::EntityId> ordered;
            for(const auto& p:editingMoves_){ordered.insert(p.id);selectPoints(ordered);}
            dialogAction(addFace_,true);break;
        }
        case 9: {
            const fs::ControlFace* added=nullptr;
            for(const auto& face:model->faces)if(std::none_of(editingChanged_->faces.begin(),editingChanged_->faces.end(),[&](const auto& old){return old.id==face.id;}))added=&face;
            if(!added)throw std::runtime_error("New face missing");
            QVector<fs::EntityId> ordered;for(const auto& p:editingMoves_)ordered.append(p.id);
            workflowCase("new_face_keeps_click_order",added->points==ordered);
            editingLayer_=added->id;editingChanged_=model;captureWorkflow("created-face");
            setSelectionKind(HullEntity::Face);selectEntities(HullEntity::Face,{editingLayer_});
            dialogAction(assignLayer_,true);break;
        }
        case 10:
            workflowCase("assign_same_layer_is_no_op",model->revision==editingChanged_->revision);
            dialogAction(delete_,false);workflowCase("delete_cancel_preserves_model_and_history",session_.model()==model&&!session_.busy());
            dialogAction(delete_,true);break;
        case 11:
            workflowCase("delete_action_removes_selected_face",std::none_of(model->faces.begin(),model->faces.end(),[this](const auto& face){return face.id==editingLayer_;}));
            workflowCase("single_face_delete_keeps_boundary",model->points.size()==editingChanged_->points.size()&&model->edges.size()==editingChanged_->edges.size());
            captureWorkflow("deleted-face");undo_->trigger();break;
        case 12:
            workflowCase("undo_restores_deleted_face_identity",std::any_of(model->faces.begin(),model->faces.end(),[this](const auto& face){return face.id==editingLayer_;}));
            setSelectionKind(HullEntity::Point);selectPoints({editingMoves_.front().id});lock_->trigger();break;
        case 13:
            workflowCase("lock_action_updates_model",model->point(editingMoves_.front().id)&&model->point(editingMoves_.front().id)->locked);unlock_->trigger();break;
        case 14:
            workflowCase("unlock_action_updates_model",model->point(editingMoves_.front().id)&&!model->point(editingMoves_.front().id)->locked);
            captureWorkflow("complete");editingChanged_=model;workflowMovedDigest_=read(session_.scenePath());
            if(!session_.save(workflowOutput_+"/complete-topology-saved.fbm"))throw std::runtime_error("Complete save not submitted");
            break;
        case 15:
            if(!session_.load(workflowOutput_+"/complete-topology-saved.fbm"))throw std::runtime_error("Complete reopen not submitted");
            break;
        case 16:
            captureWorkflow("complete-reopened");workflowCase("complete_roundtrip_scene_exact",read(session_.scenePath())==workflowMovedDigest_);
            workflowCase("complete_roundtrip_counts",model->points.size()==editingChanged_->points.size()&&model->faces.size()==editingChanged_->faces.size());
            workflowPoint_=model->faces.back().id;
            if(!session_.manageLayers("create",{{"changes",QJsonObject{}}}))
                throw std::runtime_error("Cannot create the layer for the deletion test");
            break;
        case 17:
            editingLayer_=model->layers.back().id;
            if(!session_.editTopology("assign_layer",{{"ids",QJsonArray{double(workflowPoint_)}},{"layer_id",double(editingLayer_)}}))
                throw std::runtime_error("Cannot assign the test face to the new layer");
            break;
        case 18: {
            editingChanged_=model;
            const auto& face=model->faces.back();
            if(face.id!=workflowPoint_||face.layer!=editingLayer_||face.points.size()!=3)throw std::runtime_error("Unexpected layer deletion fixture");
            auto* view=views_[2];
            view->setControlNetVisible(true);
            view->fit();
            view->setSelectionKind(HullEntity::Layer);
            const QPointF at=(view->project(model->point(face.points[0])->position)+view->project(model->point(face.points[1])->position)+
                              view->project(model->point(face.points[2])->position))/3;
            for(const auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                QMouseEvent event(type,at,view->mapToGlobal(at),Qt::LeftButton,
                                  type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(view,&event);
            }
            workflowCase("layer_view_click_selects_face",delete_->shortcut()==QKeySequence(Qt::Key_Delete)&&
                         entitySelection_==QSet<fs::EntityId>{workflowPoint_});
            captureWorkflow("layer-delete-before");
            dialogAction(delete_,true);
            break;
        }
        case 19: {
            const auto& removed=editingChanged_->faces.back();
            const bool cleared=model->points.size()+3==editingChanged_->points.size()&&
                model->edges.size()+3==editingChanged_->edges.size()&&model->faces.size()+1==editingChanged_->faces.size()&&
                std::none_of(removed.points.begin(),removed.points.end(),[&](auto id){return model->point(id);});
            workflowCase("layer_delete_removes_face_edges_and_points",cleared);
            workflowCase("layer_delete_updates_all_view_snapshots",std::all_of(views_.begin(),views_.end(),[&](auto* view){return view->snapshot()==model;}));
            captureWorkflow("layer-delete-geometry");
            if(!cleared){finishWorkflow(QStringLiteral("Selected layer geometry remained after Delete"));break;}
            openLayers();
            for(auto* button:layerDialog_->findChildren<QToolButton*>())
                if(button->property("layer_action")=="delete"&&button->property("layer_id").toLongLong()==editingLayer_&&button->isEnabled()){
                    button->click();return;
                }
            throw std::runtime_error("Empty layer delete button is unavailable");
        }
        case 20:
            layerDialog_->close();
            workflowCase("remove_empty_layer_does_not_restore_geometry",model->layers.size()+1==editingChanged_->layers.size()&&
                         model->points.size()+3==editingChanged_->points.size()&&model->edges.size()+3==editingChanged_->edges.size());
            captureWorkflow("layer-delete-empty");
            undo_->trigger();break;
        case 21:
            workflowCase("undo_empty_layer_removal_keeps_geometry_deleted",model->layers.size()==editingChanged_->layers.size()&&
                         model->faces.size()+1==editingChanged_->faces.size());
            undo_->trigger();break;
        case 22:
            workflowCase("undo_layer_geometry_restores_points_edges_and_faces",model->points.size()==editingChanged_->points.size()&&
                         model->edges.size()==editingChanged_->edges.size()&&model->faces.size()==editingChanged_->faces.size());
            captureWorkflow("layer-delete-undone");
            finishWorkflow();break;
        default:throw std::runtime_error("Unexpected topology workflow stage");
        }
    }catch(const std::exception& error){finishWorkflow(QString::fromUtf8(error.what()));}
}
