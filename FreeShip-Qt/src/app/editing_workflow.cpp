#include "main_window.h"
#include "modeling_length_unit.h"
#include "project_dialog.h"
#include "point_coordinate_popup.h"
#include "layer_panel.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QKeyEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QMenu>
#include <QEventLoop>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
template<class T> T* editor(QWidget* field) {
    auto* value = qobject_cast<T*>(field);
    if (!value) throw std::runtime_error("Missing production property editor");
    return value;
}
QByteArray bytes(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read editing evidence");
    return file.readAll();
}
bool same(fs::Vec3 a, fs::Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
bool differentSection(const fs::Section& a,const fs::Section& b){
    if(a.paths.size()!=b.paths.size())return true;
    for(qsizetype i=0;i<a.paths.size();++i){const auto& p=a.paths[i];const auto& q=b.paths[i];if(p.size()!=q.size())return true;
        for(qsizetype j=0;j<p.size();++j)if(!same(p[j],q[j]))return true;}
    return false;
}
void waitForDragSections(HullView* view){
    if(view->dragSectionComparison())return;
    QEventLoop loop;QTimer poll;QObject::connect(&poll,&QTimer::timeout,&loop,[&]{if(view->dragSectionComparison())loop.quit();});
    QTimer::singleShot(6000,&loop,&QEventLoop::quit);poll.start(20);loop.exec(QEventLoop::ExcludeUserInputEvents);
}
class PopupHideCounter final:public QObject {
public:
    explicit PopupHideCounter(QWidget* popup):QObject(popup){popup->installEventFilter(this);}
    bool eventFilter(QObject* watched,QEvent* event)override{
        if(event->type()==QEvent::Hide)watched->setProperty("verifyHideCount",watched->property("verifyHideCount").toInt()+1);
        return false;
    }
};
void workflowPointMouse(HullView* view,QEvent::Type event,QPointF at){
    QMouseEvent e(event,at,view->mapToGlobal(at),event==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                  event==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(view,&e);
}
void workflowPointKey(HullView* view,int key,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    QKeyEvent e(QEvent::KeyPress,key,modifiers);QApplication::sendEvent(view,&e);
}
QPointF workflowAxisDirection(HullView* view,fs::Vec3 position,int axis){
    auto end=position;if(axis==1)end.y+=.001;else end.z+=.001;
    auto d=view->project(end)-view->project(position);const double length=QLineF(QPointF(),d).length();
    return length>0?d/length:QPointF();
}
bool workflowAxisInk(HullView* view,fs::EntityId id,int axis){
    const auto position=view->displayedControlPoint(id);
    if(!position)return false;
    const auto frame=view->grab();const auto pixels=frame.toImage();
    const auto offset=workflowAxisDirection(view,*position,axis)*31.;
    const auto center=((view->projectControlPoint(id)+offset)*frame.devicePixelRatio()).toPoint();
    const QColor normal(axis==1?"#16734b":"#285fa9"),hot(axis==1?"#12a75d":"#297df5");
    const auto patch=QRect(center-QPoint(3,3),QSize(7,7)).intersected(pixels.rect());
    for(int y=patch.top();y<=patch.bottom();++y)for(int x=patch.left();x<=patch.right();++x){
        const auto pixel=pixels.pixelColor(x,y);if(pixel==normal||pixel==hot)return true;
    }
    return false;
}
}

// Hidden verification uses the production widgets and command path, with all
// outputs confined to the caller's private evidence directory.
void MainWindow::verifyEditing(const QString& model, const QString& output) {
    editingWorkflow_ = true;
    if(qApp->arguments().contains("--verify-point-transform"))workflowStage_=90;
    else if(QFileInfo(model).completeBaseName().startsWith("point-popup-"))workflowStage_=200;
    else if(QFileInfo(model).completeBaseName().startsWith("handle-repeat-")){
        workflowStage_=250;
        setProperty("defer_edit_drawing",true);
    }
    verifyWorkflow(model, output);
}

void MainWindow::editingStep(const QString& method) {
    if (workflowFinished_) return;
    try {
        const auto model = session_.model();
        const auto popupFollows=[this,unit=modelingLengthUnit(model->units)](HullView* view,fs::EntityId id,fs::Vec3 expected){
            if(!pointPopup_||!pointPopup_->isVisible()||pointPopup_->pointId()!=id||
               pointPopup_->property("verifyHideCount").toInt()!=0||
               pointPopup_->property("anchor").toPoint()!=view->mapTo(pointPopup_->parentWidget(),view->projectControlPoint(id).toPoint()))return false;
            const auto displayed=view->displayedControlPoint(id);if(!displayed||!same(*displayed,expected))return false;
            const double values[]{expected.x,expected.y,expected.z};int count=0;
            for(auto* f:pointPopup_->findChildren<QDoubleSpinBox*>()){
                const int index=f->property("point_popup_axis").toInt();
                if(index<0||index>2||f->suffix()!=unit.suffix()||f->isReadOnly()!=session_.busy())return false;
                const double rounding=.5*std::pow(10.,-f->decimals());
                if(std::abs(unit.display(values[index])-f->value())>rounding+1e-9)return false;
                ++count;
            }
            return count==3;
        };
        const auto deltaPanelHidden=[](const HullView* view){
            const auto* panel=view->findChild<QWidget*>("TransformValueEditor");
            return !panel||!panel->isVisible();
        };
        const auto transformReadout=[](const HullView* view)->std::optional<std::array<double,3>>{
            std::array<double,3> values{};
            for(int i=0;i<3;++i){
                const auto* field=view->findChild<QDoubleSpinBox*>(QStringLiteral("TransformDelta")+QChar('X'+i));
                if(!field||!field->isVisible())return std::nullopt;
                values[i]=field->value();
            }
            return values;
        };
        const auto readoutIs=[&](const HullView* view,const std::array<double,3>& expected){
            const auto actual=transformReadout(view);
            return actual&&std::equal(actual->begin(),actual->end(),expected.begin(),
                [](double a,double b){return std::abs(a-b)<1e-6;});
        };
        const auto readoutDetails=[&](const HullView* view){
            const auto actual=transformReadout(view);
            return actual?QString("%1,%2,%3").arg((*actual)[0]).arg((*actual)[1]).arg((*actual)[2]):
                QString("hidden (view focus: %1)").arg(view->hasFocus());
        };
        const auto dragGizmo=[&](bool rotate,bool midship=false){
            auto* view=views_.front();
            QApplication::setActiveWindow(this);
            view->setFocus(Qt::MouseFocusReason);
            for(auto* canvas:views_)canvas->finishPresentation();
            if(!view->selectDisplayMode(rotate?"inspect_faces":"wireframe"))
                throw std::runtime_error("Display mode unavailable");
            if(!rotate)view->setSelectionKind(HullEntity::Edge);
            const auto actions=findChildren<QAction*>();
            const auto wanted=midship?"gizmo_rotate_midship":rotate?"gizmo_rotate":"gizmo_scale";
            const auto tool=std::find_if(actions.cbegin(),actions.cend(),[&](auto* action){
                return action->property("operation")==wanted;
            });
            if(tool==actions.cend()||!(*tool)->isEnabled()||editingMoves_.isEmpty())
                throw std::runtime_error("Transform tool or selection unavailable");
            if(midship){
                workflowPointKey(view,Qt::Key_G);
                workflowPointKey(view,Qt::Key_R);
                workflowPointKey(view,Qt::Key_R);
            }else (*tool)->trigger();
            fs::Vec3 center{};
            for(auto& target:editingMoves_){
                target.position=model->point(target.id)->position;
                center.x+=target.position.x;center.y+=target.position.y;center.z+=target.position.z;
            }
            const auto count=editingMoves_.size();
            center={center.x/count,center.y/count,center.z/count};
            if(midship)center={model->useDefaultSplitSectionLocation?double(float(model->length*.5)):model->splitSectionLocation,0,0};
            auto origin=view->project(center);
            view->panBy(QPointF(view->rect().center())-origin);
            origin=view->project(center);
            const auto screenUnit=[&](fs::Vec3 p){
                const auto d=view->project(p)-origin;
                return d/QLineF(QPointF{},d).length();
            };
            const auto x=screenUnit({center.x+1.,center.y,center.z});
            const auto z=screenUnit({center.x,center.y,center.z+1.});
            const double angle=.24;
            const double factor=std::sqrt(2.);
            const double start=midship?.34:0.;
            const auto atAngle=[&](double a){return (z*std::cos(a)+x*std::sin(a))*57.;};
            const auto handle=origin+(rotate?atAngle(start):x*59.);
            const auto finish=origin+(rotate?atAngle(start+angle):x*91.);
            for(auto& target:editingMoves_){
                const double dx=target.position.x-center.x,dz=target.position.z-center.z;
                target.position.x=center.x+(rotate?dx*std::cos(angle)+dz*std::sin(angle):dx*factor);
                if(rotate)target.position.z=center.z+dz*std::cos(angle)-dx*std::sin(angle);
            }
            const auto shot=midship?"midship-rotation":rotate?"rotation-rings":"scale-handles";
            (midship?view:views_.back())->grab().save(workflowOutput_+"/views/"+shot+".png");
            workflowPointMouse(view,QEvent::MouseButtonPress,handle);
            workflowPointMouse(view,QEvent::MouseMove,finish);
            const std::array<double,3> expected{rotate?0.:(factor-1.)*100.,rotate?angle*180./std::acos(-1.):0.,0.};
            const bool readout=readoutIs(view,expected);
            workflowCase(midship?"midship-rotation-shows-live-angle":rotate?"mesh-inspection-shows-live-rotation-angle":"line-inspection-shows-live-scale-delta",readout);
            view->grab().save(workflowOutput_+"/views/"+shot+"-value.png");
            bool live=(*tool)->isChecked()&&!session_.busy();
            for(const auto* canvas:views_)for(const auto& target:editingMoves_){
                const auto p=canvas->displayedControlPoint(target.id);
                live&=p&&std::hypot(p->x-target.position.x,p->y-target.position.y,p->z-target.position.z)<1e-8;
            }
            workflowCase(midship?"midship-rotation-uses-fixed-pivot-in-four-views":rotate?"rotate-tool-drags-with-four-view-preview":"scale-tool-drags-with-four-view-preview",live);
            editingOriginal_=model;
            workflowOriginalDigest_=bytes(session_.scenePath());
            workflowPointMouse(view,QEvent::MouseButtonRelease,finish);
            workflowCase(QString(shot)+"-keeps-delta-on-release",readoutIs(view,expected),readoutDetails(view));
            if(!session_.busy())throw std::runtime_error("Transform handle did not submit");
        };
        switch (workflowStage_++) {
        case 250: case 251: case 252: case 253: case 254: case 255: case 256: case 257: case 258:{
            const int step=workflowStage_-251,pass=step%3;
            const auto kind=step<3?HullEntity::Point:step<6?HullEntity::Edge:HullEntity::Face;
            const auto name=step<3?"move":step<6?"scale":"rotate";
            const auto label=QString("repeated-%1-%2").arg(name).arg(pass+1);
            auto* view=views_.front();
            if(step==0){
                setAttribute(Qt::WA_DontShowOnScreen);
                show();
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                view->setControlNetVisible(true);
                QApplication::setActiveWindow(this);
                view->setFocus();
                for(auto* canvas:views_)canvas->finishPresentation();
            }else{
                const bool applied=(method=="move_point"||method=="move_points")&&
                    model->revision==editingOriginal_->revision+1&&std::all_of(editingMoves_.cbegin(),editingMoves_.cend(),
                        [&](const auto& move){return !same(move.position,model->point(move.id)->position);});
                workflowCase(QString("handle-commit-%1").arg(step),applied);
                if(step==1){
                    workflowStage_=260;
                    workflowPointKey(view,Qt::Key_Z,Qt::ControlModifier);
                    if(!session_.busy())throw std::runtime_error("Undo shortcut did not submit");
                    const auto start=view->projectControlPoint(editingMoves_.front().id)+QPointF(57,0);
                    const auto end=start+QPointF(18,0);
                    workflowPointMouse(view,QEvent::MouseButtonPress,start);
                    workflowPointMouse(view,QEvent::MouseMove,end);
                    workflowPointMouse(view,QEvent::MouseButtonRelease,end);
                    break;
                }
                if(pass==1){
                    editingOriginal_=model;
                    for(auto& move:editingMoves_)move.position=model->point(move.id)->position;
                    QTimer::singleShot(1600,this,[this,revision=model->revision]{
                        if(!workflowFinished_&&session_.model()->revision==revision&&!session_.busy())
                            finishWorkflow("The gesture entered during publication did not commit");
                    });
                    break;
                }
            }
            if(pass==0){
                const auto movable=[&](fs::EntityId id){
                    const auto* p=model->point(id);
                    return p&&!p->locked&&p->batchMovable;
                };
                editingMoves_.clear();
                setSelectionKind(kind);
                if(kind==HullEntity::Point){
                    const auto point=std::find_if(model->points.cbegin(),model->points.cend(),
                        [&](const auto& p){return movable(p.id);});
                    if(point==model->points.cend())throw std::runtime_error("No movable point");
                    selectPoints({point->id},view);
                    editingMoves_.append({point->id,point->position});
                }else if(kind==HullEntity::Edge){
                    const auto edge=std::find_if(model->edges.cbegin(),model->edges.cend(),
                        [&](const auto& e){return movable(e.a)&&movable(e.b)&&model->point(e.a)->position.x!=model->point(e.b)->position.x;});
                    if(edge==model->edges.cend())throw std::runtime_error("No movable test edge");
                    selectEntities(kind,{edge->id});
                    for(auto id:{edge->a,edge->b})editingMoves_.append({id,model->point(id)->position});
                }else{
                    const auto face=std::find_if(model->faces.cbegin(),model->faces.cend(),
                        [&](const auto& f){return f.points.size()>=3&&std::all_of(f.points.cbegin(),f.points.cend(),movable);});
                    if(face==model->faces.cend())throw std::runtime_error("No movable test face");
                    selectEntities(kind,{face->id});
                    for(auto id:face->points)editingMoves_.append({id,model->point(id)->position});
                }
                workflowPointKey(view,step==0?Qt::Key_G:step==3?Qt::Key_S:Qt::Key_R);
            }
            fs::Vec3 pivot{};
            for(auto& move:editingMoves_){
                move.position=model->point(move.id)->position;
                pivot.x+=move.position.x;pivot.y+=move.position.y;pivot.z+=move.position.z;
            }
            const auto count=editingMoves_.size();
            pivot={pivot.x/count,pivot.y/count,pivot.z/count};
            if(pass==0)view->panBy(view->rect().center()-view->project(pivot));
            const auto origin=view->project(pivot);
            const auto handle=origin+(step<6?QPointF(57,0):QPointF(0,-57));
            const auto target=handle+QPointF(18,0);
            const auto hit=view->window()->childAt(view->mapTo(view->window(),handle.toPoint()));
            workflowCase(label+"-input-reaches-canvas",hit==view,hit?hit->objectName():QString());
            if(hit!=view)throw std::runtime_error("An overlay intercepted the next transform handle");
            editingOriginal_=model;
            workflowPointMouse(view,pass==2?QEvent::MouseButtonDblClick:QEvent::MouseButtonPress,handle);
            workflowPointMouse(view,QEvent::MouseMove,target);
            workflowPointMouse(view,QEvent::MouseButtonRelease,target);
            workflowCase(label+"-submitted",session_.busy());
            if(!session_.busy())throw std::runtime_error("Repeated transform handle did not submit");
            if(pass==0&&step!=0){
                fs::Vec3 pendingCenter{};
                for(const auto& move:editingMoves_){
                    const auto p=view->displayedControlPoint(move.id).value();
                    pendingCenter.x+=p.x;pendingCenter.y+=p.y;pendingCenter.z+=p.z;
                }
                pendingCenter={pendingCenter.x/count,pendingCenter.y/count,pendingCenter.z/count};
                const auto queued=view->project(pendingCenter)+(step<6?QPointF(57,0):QPointF(0,-57));
                workflowPointMouse(view,QEvent::MouseButtonPress,queued);
                workflowPointMouse(view,QEvent::MouseMove,queued+QPointF(18,0));
                workflowPointMouse(view,QEvent::MouseButtonRelease,queued+QPointF(18,0));
            }
            break;}
        case 260:
            workflowCase("ctrl-z-restores-the-selected-point",method=="undo"&&
                         same(model->point(editingMoves_.front().id)->position,editingMoves_.front().position));
            workflowStage_=261;
            editingOriginal_=model;
            QTimer::singleShot(1600,this,[this,revision=model->revision]{
                if(!workflowFinished_&&session_.model()->revision==revision&&!session_.busy())
                    finishWorkflow("The handle drag entered during Undo did not commit");
            });
            break;
        case 261:{
            const auto id=editingMoves_.front().id;
            const auto point=model->point(id)->position;
            workflowCase("handle-drag-during-undo-commits",method=="move_point"&&
                         model->revision==editingOriginal_->revision+1&&!same(point,editingMoves_.front().position));
            editingOriginal_=model;
            editingMoves_.front().position=point;
            workflowStage_=252;
            auto* view=views_.front();
            const auto handle=view->project(point)+QPointF(57,0),end=handle+QPointF(18,0);
            workflowPointMouse(view,QEvent::MouseButtonDblClick,handle);
            workflowPointMouse(view,QEvent::MouseMove,end);
            workflowPointMouse(view,QEvent::MouseButtonRelease,end);
            if(!session_.busy())throw std::runtime_error("Move handle did not submit after undo");
            break;}
        case 259:
            workflowCase("handle-commit-9",method=="move_points"&&model->revision==editingOriginal_->revision+1);
            finishWorkflow();
            break;
        case 200: {
            if(method!="load")throw std::runtime_error("Expected a private hull for the coordinate edit");
            setAttribute(Qt::WA_DontShowOnScreen);
            show();
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            auto* view=views_[3];
            view->setControlNetVisible(true);
            view->setSelectionKind(HullEntity::Point);
            view->finishPresentation();
            QApplication::setActiveWindow(this);
            view->setFocus();
            const auto point=std::find_if(model->points.cbegin(),model->points.cend(),[view](const auto& p){
                const auto at=view->projectControlPoint(p.id);
                return p.batchMovable&&!p.locked&&view->rect().contains(at.toPoint())&&view->entityAt(at)==p.id;
            });
            if(point==model->points.cend())throw std::runtime_error("No pickable point for the coordinate edit");
            const auto click=[view](QPointF at){
                workflowPointMouse(view,QEvent::MouseButtonPress,at);
                workflowPointMouse(view,QEvent::MouseButtonRelease,at);
            };
            click(view->projectControlPoint(point->id));
            if(!pointPopup_||!pointPopup_->isVisible()||pointPopup_->pointId()!=point->id)
                throw std::runtime_error("The selected point did not open its editor");
            auto* host=pointPopup_->parentWidget();
            const int bottom=host->rect().bottom()-8;
            const int availableTop=bottom-pointPopup_->height()+1;
            // Leave two pixels between the popup and the handle exclusion area.
            const QPoint target(view->rect().center().x(),view->mapFrom(host,QPoint(0,availableTop-86)).y());
            selectPoints({});
            view->panBy(QPointF(target)-view->projectControlPoint(point->id));
            click(view->projectControlPoint(point->id));
            if(!pointPopup_->isVisible()||pointPopup_->pointId()!=point->id)
                throw std::runtime_error("Could not select the same point after panning");
            QDoubleSpinBox* field=nullptr;
            for(auto* candidate:pointPopup_->findChildren<QDoubleSpinBox*>())
                if(candidate->isVisible()&&candidate->property("point_popup_axis").toInt()==2)field=candidate;
            auto* text=field?field->findChild<QLineEdit*>():nullptr;
            if(!text||field->isReadOnly())throw std::runtime_error("The Z editor is unavailable");
            const auto position=point->position;
            const double zStep=.001;
            const auto slope=(view->project({position.x,position.y,position.z+zStep}).y()-view->project(position).y())/zStep;
            if(std::abs(slope)<.01)throw std::runtime_error("Z does not move the tested view vertically");
            const auto display=modelingLengthUnit(model->units);
            const auto requested=field->locale().toString(display.display(position.z+5./slope),'f',field->decimals());
            text->setFocus();
            QKeyEvent select(QEvent::KeyPress,Qt::Key_A,Qt::ControlModifier);
            QApplication::sendEvent(text,&select);
            QEventLoop settle;
            QTimer::singleShot(120,&settle,&QEventLoop::quit);
            settle.exec(QEventLoop::ExcludeUserInputEvents);
            const auto anchor=pointPopup_->property("anchor").toPoint();
            const auto box=pointPopup_->geometry();
            const auto clickLocation=field->mapTo(host,field->rect().center());
            workflowArtifacts_["point_popup_before"]=QJsonObject{{"id",double(point->id)},{"axis","Z"},
                {"original_z",position.z},{"typed",requested},{"suffix",field->suffix()},{"view","perspective"},
                {"revision",double(model->revision)},{"anchor",QJsonArray{anchor.x(),anchor.y()}},
                {"box",QJsonArray{box.x(),box.y(),box.width(),box.height()}},
                {"field_center",QJsonArray{clickLocation.x(),clickLocation.y()}}};
            const auto screenshot=workflowOutput_+"/views/before.png";
            if(host->grab().save(screenshot))workflowArtifacts_["point_popup_before_image"]=screenshot;
            for(QChar ch:requested){
                QKeyEvent typing(QEvent::KeyPress,ch.unicode(),Qt::NoModifier,QString(ch));
                QApplication::sendEvent(text,&typing);
            }
            workflowCase("typed-valid-value-into-z-field",field->hasAcceptableInput()&&text->text().contains(requested));
            const auto action=QFileInfo(qApp->arguments().value(2)).completeBaseName();
            if(action!="point-popup-repro"){
                QTimer::singleShot(420,this,[this,action,field,text,id=point->id,revision=model->revision,anchor,box]{
                    if(workflowFinished_||workflowStage_!=201)return;
                    const auto snapshot=session_.model();
                    const bool paused=pointPopup_->isVisible()&&text->hasFocus()&&!session_.busy()&&
                        snapshot->revision==revision&&pointPopup_->pointId()==id&&
                        pointPopup_->property("anchor").toPoint()==anchor&&pointPopup_->geometry().topLeft()==box.topLeft();
                    workflowCase("pause-keeps-the-draft-without-moving-the-point-or-editor",paused);
                    if(action=="point-popup-escape"){
                        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                        QApplication::sendEvent(text,&escape);
                        QTimer::singleShot(300,this,[this,revision]{
                            workflowCase("escape-discards-the-uncommitted-coordinate",!session_.busy()&&
                                session_.model()->revision==revision&&!pointPopup_->isVisible());
                            finishWorkflow();
                        });
                    }else if(action=="point-popup-blur"){
                        for(auto* other:pointPopup_->findChildren<QDoubleSpinBox*>())
                            if(other!=field&&other->isVisible()){other->setFocus();break;}
                    }else{
                        QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                        QApplication::sendEvent(text,&enter);
                    }
                });
            }
            QTimer::singleShot(8000,this,[this]{if(workflowStage_==201)finishWorkflow("The typed coordinate was not applied");});
            break;
        }
        case 201: {
            const auto start=workflowArtifacts_["point_popup_before"].toObject();
            const auto id=fs::EntityId(start["id"].toDouble());
            const auto* point=model->point(id);
            if(!point||!pointPopup_||!pointPopup_->isVisible()||pointPopup_->pointId()!=id)
                throw std::runtime_error("The same editor was not visible after the typed edit");
            const auto originalAnchor=start["anchor"].toArray();
            const auto originalBox=start["box"].toArray();
            const auto originalField=start["field_center"].toArray();
            const auto anchor=pointPopup_->property("anchor").toPoint();
            const auto box=pointPopup_->geometry();
            const QPoint click(originalField[0].toInt(),originalField[1].toInt());
            const double anchorTravel=QLineF(QPointF(originalAnchor[0].toInt(),originalAnchor[1].toInt()),anchor).length();
            const double popupTravel=QLineF(QPointF(originalBox[0].toInt(),originalBox[1].toInt()),box.topLeft()).length();
            const bool applied=model->revision>start["revision"].toDouble()&&point->position.z!=start["original_z"].toDouble();
            const auto placement=[](const QRect& frame,const QPoint& point)->QString{
                if(frame.bottom()<point.y())return "above";
                if(frame.top()>point.y())return "below";
                if(frame.right()<point.x())return "left";
                if(frame.left()>point.x())return "right";
                return "overlapping";
            };
            const QRect previous(originalBox[0].toInt(),originalBox[1].toInt(),originalBox[2].toInt(),originalBox[3].toInt());
            const auto previousSide=placement(previous,{originalAnchor[0].toInt(),originalAnchor[1].toInt()});
            const auto currentSide=placement(box,anchor);
            workflowArtifacts_["point_popup_after"]=QJsonObject{{"operation",method},{"revision",double(model->revision)},
                {"applied",applied},{"z",point->position.z},{"anchor",QJsonArray{anchor.x(),anchor.y()}},
                {"box",QJsonArray{box.x(),box.y(),box.width(),box.height()}},{"anchor_travel",anchorTravel},
                {"popup_travel",popupTravel},{"previous_side",previousSide},{"current_side",currentSide},
                {"original_field_point_outside_popup",!box.contains(click)}};
            const auto screenshot=workflowOutput_+"/views/after.png";
            if(pointPopup_->parentWidget()->grab().save(screenshot))workflowArtifacts_["point_popup_after_image"]=screenshot;
            workflowCase("coordinate-saved-via-production-editor",applied);
            if(QFileInfo(qApp->arguments().value(2)).completeBaseName()=="point-popup-repro")
                workflowCase("popup-jumps-while-the-point-moves-only-a-few-pixels",
                             applied&&previousSide!=currentSide&&anchorTravel>0&&anchorTravel<20&&popupTravel>100&&!box.contains(click));
            else
                workflowCase("committed-coordinate-keeps-the-editor-in-place",
                             applied&&anchorTravel>0&&anchorTravel<20&&popupTravel<=16&&box.contains(click)&&
                             model->revision==start["revision"].toDouble()+1&&
                             pointPopup_->isAncestorOf(QApplication::focusWidget()));
            finishWorkflow();
            break;
        }
        case 90: {
            if(method!="load")throw std::runtime_error("Expected a private hull");
            editingOriginal_=model;workflowOriginalDigest_=bytes(session_.scenePath());
            // Render the normal control net and both selection states on the real Kayak.
            {
                HullView preview;preview.resize(700,380);preview.setProjection(HullProjection::Perspective);preview.setStudioAppearance(true);
                preview.setAnimationsEnabled(false);preview.setSnapshot(model);preview.setFillVisible(false);
                preview.setGridVisible(false);preview.setHydroVisible(false);preview.setControlNetVisible(true);
                preview.fit();const auto net=preview.grab();
                fs::EntityId edgeId=0,faceId=0;
                double bestEdge=0,bestFace=0;
                preview.setSelectionKind(HullEntity::Edge);
                for(const auto& edge:model->edges){
                    if(!edge.crease)continue;
                    const QLineF line(preview.projectControlPoint(edge.a),preview.projectControlPoint(edge.b));
                    const auto mid=line.center();
                    if(line.length()>bestEdge&&preview.rect().contains(mid.toPoint())&&preview.entityAt(mid)==edge.id){
                        edgeId=edge.id;bestEdge=line.length();
                    }
                }
                preview.setSelectedEntities({edgeId});const auto edge=preview.grab();
                preview.setSelectionKind(HullEntity::Face);
                for(const auto& face:model->faces){
                    if(face.points.size()<3)continue;
                    QPolygonF polygon;QPointF center;
                    for(auto id:face.points){const auto point=preview.projectControlPoint(id);polygon.append(point);center+=point;}
                    center/=face.points.size();const auto bounds=polygon.boundingRect();
                    const auto area=bounds.width()*bounds.height();
                    if(area>bestFace&&preview.rect().contains(center.toPoint())&&preview.entityAt(center)==face.id){
                        faceId=face.id;bestFace=area;
                    }
                }
                preview.setSelectedEntities({faceId});const auto face=preview.grab();
                const auto bluePixels=[](const QPixmap& frame){
                    const auto image=frame.toImage();int count=0;
                    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
                        const auto c=image.pixelColor(x,y);
                        if(c.blue()>130&&c.blue()>c.red()+90&&c.blue()>c.green()+65)++count;
                    }
                    return count;
                };
                const auto saved=net.save(workflowOutput_+"/views/control-selection-net.png")&&
                    edge.save(workflowOutput_+"/views/control-selection-edge.png")&&face.save(workflowOutput_+"/views/control-selection-face.png");
                const auto baseBlue=bluePixels(net);
                workflowCase("real-hull-control-edge-and-face-use-distinct-selection-ink",saved&&edgeId&&faceId&&
                    bluePixels(edge)>baseBlue+8&&bluePixels(face)>baseBlue+8,QString("edge=%1 face=%2").arg(edgeId).arg(faceId));

                preview.setProjection(HullProjection::Profile);
                preview.installDisplayModeButton([](const QString&){return QIcon{};});
                preview.setDisplayModeButtonCorner(Qt::BottomLeftCorner);
                const auto checkLegend=[&](const QString& mode,fs::EntityId id,int width,const QString& label){
                    preview.resize(width,340);
                    preview.selectDisplayMode(mode);
                    preview.setSelectedEntities({id});
                    preview.fit();
                    const auto before=preview.grab();
                    QKeyEvent move(QEvent::KeyPress,Qt::Key_X,Qt::NoModifier);
                    QApplication::sendEvent(&preview,&move);
                    const auto after=preview.grab();
                    const auto afterRepaint=preview.grab();
                    const auto dpr=after.devicePixelRatio();
                    const QRect strip(0,after.height()-qRound(35*dpr),after.width(),qRound(35*dpr));
                    const QRect hintRegion(0,0,qRound(30*dpr),strip.top());
                    const bool unchanged=before.copy(strip).toImage()==after.copy(strip).toImage()&&
                        before.copy(strip).toImage()==afterRepaint.copy(strip).toImage();
                    workflowCase("transform-hint-clears-corner-"+label,before.copy(hintRegion).toImage()!=after.copy(hintRegion).toImage()&&unchanged&&
                        after.save(workflowOutput_+"/views/transform-hint-"+label+".png"));
                    QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                    QApplication::sendEvent(&preview,&cancel);
                };
                checkLegend("inspect_faces",faceId,530,"faces");
                preview.selectDisplayMode("wireframe");
                preview.setSelectionKind(HullEntity::Edge);
                checkLegend("wireframe",edgeId,220,"wrapped-lines");
            }
            auto *view=views_[3];view->setControlNetVisible(true);view->setFillVisible(false);
            const fs::ControlPoint *seed=nullptr;
            for(const auto &p:model->points)if(!p.locked&&p.batchMovable&&p.position.y>0 && (!seed || p.position.y>seed->position.y))seed=&p;
            if(!seed)throw std::runtime_error("No starboard control point");editingMoves_={{seed->id,seed->position}};
            selectPoints({seed->id});const auto key=[&](int k){QKeyEvent e(QEvent::KeyPress,k,Qt::NoModifier);QApplication::sendEvent(view,&e);};
            auto enterDistance=[&]{for(int k:{Qt::Key_Y,Qt::Key_1,Qt::Key_0,Qt::Key_M,Qt::Key_M})key(k);};
            for(auto *v:views_)v->finishPresentation();
            const auto idleFrame=view->grab(); // Deliver the initial resize before projecting the handle.
            const auto center=view->project(seed->position);auto y=seed->position;y.y+=.001;
            auto d=view->project(y)-center;d/=QLineF(QPointF(),d).length();auto at=center+d*36;
            QRect patch(center.toPoint()-QPoint(99,99),QSize(198,198));
            const auto idle=idleFrame.copy(QRectF(patch.x()*idleFrame.devicePixelRatio(),patch.y()*idleFrame.devicePixelRatio(),patch.width()*idleFrame.devicePixelRatio(),patch.height()*idleFrame.devicePixelRatio()).toAlignedRect());QMouseEvent hover(QEvent::MouseMove,at,at,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(view,&hover);const auto hot=view->grab(patch);
            const bool saved=idle.save(workflowOutput_+"/views/axis-idle.png") && hot.save(workflowOutput_+"/views/axis-hover.png");
            workflowCase("perspective_axis_hover_visible",saved && idle.size()==hot.size() && idle.toImage()!=hot.toImage(),QString("%1,%2").arg(center.x()).arg(center.y()));
            enterDistance();key(Qt::Key_Escape);workflowCase("cancel_leaves_hull_clean",!session_.busy()&&!session_.modified());
            enterDistance();key(Qt::Key_O);
            QWheelEvent grow(QPointF(250,180),QPointF(250,180),{},QPoint(0,240),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(view,&grow);
            auto *poll=new QTimer(this);poll->setInterval(25);connect(poll,&QTimer::timeout,this,[this,view,poll,deadline=workflowTimer_.elapsed()+10000]{
                bool ready=std::all_of(views_.begin(),views_.end(),[](auto *v){return bool(v->moveSectionPreview());});
                if(!ready&&workflowTimer_.elapsed()<deadline)return;poll->stop();poll->deleteLater();
                workflowCase("live_sections_in_four_views",ready);
                auto pairs=view->dragSectionComparison();workflowCase("view-menu-has-no-drag-comparison-switch",!findChild<QAction*>("StudioCompareDragSections"));
                bool matches=pairs&&!pairs->isEmpty()&&pairs->size()<=2;bool changed=false;
                if(matches)for(const auto& pair:*pairs){const auto& src=editingOriginal_->sections;
                    auto it=std::find_if(src.begin(),src.end(),[&](const auto& sec){return sec.kind==1&&sec.index==pair.before.index;});
                    matches&=it!=src.end()&&!differentSection(*it,pair.before);changed|=differentSection(pair.before,pair.after);}
                workflowCase("comparison-uses-original-and-changed-stations",matches&&changed);
                auto* body=views_[1];auto sections=body->dragSectionComparison();auto shell=body->dragShellComparison();
                auto with=body->grab();body->setDragSectionComparison({});auto without=body->grab();body->setDragSectionComparison(sections,shell);
                workflowCase("drag-comparison-visible-without-menu-action",with.toImage()!=without.toImage());
                with.save(workflowOutput_+"/views/station-drag-overlay.png");without.save(workflowOutput_+"/views/station-drag-no-overlay.png");
                if(ready){auto copy=std::make_shared<fs::ModelSnapshot>(*editingOriginal_);copy->sections=*view->moveSectionPreview();editingChanged_=copy;}workflowCase("perspective_preview_saved",view->grab().save(workflowOutput_+"/views/move.png"));
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(view,&enter);
                if(!session_.busy())finishWorkflow("Viewport did not submit the move");});poll->start();break;
        }
        case 91: {
            auto seed=editingMoves_[0];double dy=.01/(model->units=="imperial"?.3048:1.);int followers=0;bool fixed=true;
            for(const auto &p:model->points){auto b=editingOriginal_->point(p.id);if(!b)throw std::runtime_error("Changed topology");fixed&=p.position.x==b->position.x&&p.position.z==b->position.z;
                if(p.id==seed.id)continue;double d=p.position.y-b->position.y;fixed&=d>=0 && d<=dy+1e-6;
                if(b->locked||!b->batchMovable||std::abs(b->position.y)<1e-8)fixed&=d==0;if(d>0)++followers;}
            auto match=[](const auto &lhs,const auto &rhs){if(lhs.size()!=rhs.size())return false;
                for(int i=0;i<lhs.size();++i){const auto &a=lhs[i].paths,&b=rhs[i].paths;if(a.size()!=b.size())return false;
                    for(int j=0;j<a.size();++j){if(a[j].size()!=b[j].size())return false;for(int k=0;k<a[j].size();++k)if(!same(a[j][k],b[j][k]))return false;}}return true;};
            workflowCase("live_sections_differ_from_original",editingChanged_&&!match(editingChanged_->sections,editingOriginal_->sections));
            workflowCase("live_sections_match_committed_points",editingChanged_&&match(editingChanged_->sections,model->sections));
            workflowCase("ten_mm_outboard",std::abs(model->point(seed.id)->position.y-seed.position.y-dy)<1e-6);
            workflowCase("model_units",model->units=="imperial");workflowCase("neighbors_follow",followers>0,QString::number(followers));
            workflowCase("longitudinal_height_and_pins_preserved",fixed);
            workflowCase("one_undo_record",method=="move_points"&&model->revision==editingOriginal_->revision+1&&session_.canUndo());
            undo_->trigger();break;
        }
        case 92:{bool restored=method=="undo";for(const auto &p:editingOriginal_->points){const auto *q=model->point(p.id);restored&=q&&same(p.position,q->position);}
            workflowCase("one_undo_restores_every_point",restored);workflowCase("undo_restores_shape",bytes(session_.scenePath())==workflowOriginalDigest_);
            setAttribute(Qt::WA_DontShowOnScreen);show();QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            selectPoints({});auto *v=views_[3];v->setFillVisible(true);
            QApplication::setActiveWindow(this);v->setFocus();v->finishPresentation();
            auto at=v->projectControlPoint(editingMoves_.first().id);
            QMouseEvent press(QEvent::MouseButtonPress,at,at,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(v,&press);
            QMouseEvent release(QEvent::MouseButtonRelease,at,at,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(v,&release);
            workflowCase("click-opens-coordinate-editor-clear-of-axes",pointPopup_&&pointPopup_->isVisible()&&pointPopup_->property("avoids_handles").toBool()&&selection_.contains(pointPopup_->pointId()),QString("selected=%1 hit=%2 popup=%3 visible=%4 clear=%5").arg(selected_).arg(v->entityAt(at)).arg(pointPopup_?pointPopup_->pointId():0).arg(pointPopup_&&pointPopup_->isVisible()).arg(pointPopup_&&pointPopup_->property("avoids_handles").toBool()));
            auto* name=pointPopup_?pointPopup_->findChild<QLineEdit*>("PointName"):nullptr;
            workflowCase("first-click-shows-coordinates",name&&!name->isVisible()&&pointPopup_->isVisible());
            workflowCase("single-point-move-selection-shows-only-coordinates",
                v->hasFocus()&&pointPopup_&&pointPopup_->isVisible()&&deltaPanelHidden(v));
            v->grab().save(workflowOutput_+"/views/single-point-move.png");
            auto click=[&]{QApplication::sendEvent(v,&press);QApplication::sendEvent(v,&release);};
            click();workflowCase("second-click-shows-properties",name&&name->isVisible()&&pointPopup_->property("avoids_handles").toBool());
            click();workflowCase("third-click-returns-to-coordinates",name&&!name->isVisible()&&pointPopup_->isVisible());
            const auto id=editingMoves_.first().id;const auto original=model->point(id)->position;
            new PopupHideCounter(pointPopup_);
            bool switchesTools=true;
            for(const auto& [shortcut,tool]:std::array{
                std::pair{Qt::Key_S,"StudioTransformScale"},std::pair{Qt::Key_R,"StudioTransformRotateCW"},
                std::pair{Qt::Key_R,"StudioTransformRotateMidship"},std::pair{Qt::Key_R,"StudioTransformRotateCW"},
                std::pair{Qt::Key_G,"StudioTransformMove"}}){
                workflowPointKey(v,shortcut);
                const auto* action=findChild<QAction*>(QLatin1String(tool));
                const QPointF cursor=at+QPointF(36,-28);
                QMouseEvent hover(QEvent::MouseMove,cursor,cursor,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(v,&hover);
                switchesTools&=action&&action->isChecked()&&!v->axisPointMove()&&!session_.busy()&&
                    same(v->displayedControlPoint(id).value_or(fs::Vec3{}),original);
            }
            workflowCase("shortcut-selects-toolbar-tool-without-transform",switchesTools);
            workflowCase("switching-back-to-single-point-move-keeps-only-coordinates",
                popupFollows(v,id,original)&&deltaPanelHidden(v));
            workflowPointKey(v,Qt::Key_Shift,Qt::ShiftModifier);workflowPointKey(v,Qt::Key_F8);
            workflowCase("ordinary-keys-keep-coordinate-popup",popupFollows(v,id,original));
            workflowPointKey(v,Qt::Key_Y);workflowPointKey(v,Qt::Key_1);
            const auto preview=v->displayedControlPoint(id);
            workflowCase("axis-key-keeps-popup-and-previews-coordinate",preview&&!same(*preview,original)&&popupFollows(v,id,*preview));
            workflowCase("single-point-axis-key-preview-hides-deltas",deltaPanelHidden(v));
            workflowPointKey(v,Qt::Key_Escape);
            workflowCase("escape-cancels-move-and-restores-coordinate-popup",!session_.busy()&&popupFollows(v,id,original));
            const auto direction=workflowAxisDirection(v,original,1);
            const auto handle=at+direction*36.;const auto target=handle+direction*18.;
            workflowPointMouse(v,QEvent::MouseButtonPress,handle);
            int visibleDeltas=0,samples=0;
            for(int px=-210;px<=210;px+=14){
                const auto mouse=handle+direction*px;
                if(!v->rect().contains(mouse.toPoint()))continue;
                workflowPointMouse(v,QEvent::MouseMove,mouse);
                ++samples;
                if(!deltaPanelHidden(v))++visibleDeltas;
            }
            workflowCase("single-point-axis-drag-hides-deltas-throughout-preview",
                samples>=12&&visibleDeltas==0,QString("%1 visible panels out of %2").arg(visibleDeltas).arg(samples));
            workflowPointMouse(v,QEvent::MouseMove,target);
            const auto moved=v->displayedControlPoint(id);
            workflowCase("axis-drag-keeps-popup-at-preview",moved&&!same(*moved,original)&&popupFollows(v,id,*moved));
            workflowStage_=97;workflowPointMouse(v,QEvent::MouseButtonRelease,target);
            workflowCase("single-point-axis-drag-hides-deltas-on-release",deltaPanelHidden(v));
            workflowCase("axis-release-keeps-popup-and-rendered-axis-while-busy",session_.busy()&&moved&&popupFollows(v,id,*moved)&&workflowAxisInk(v,id,1));
            if(!session_.busy())finishWorkflow("Axis drag did not submit a point move");
            break;}
        case 97:{
            const auto id=editingMoves_.first().id;const auto position=model->point(id)->position;auto* perspective=views_[3];
            workflowCase("axis-commit-keeps-popup-and-rendered-axis",popupFollows(perspective,id,position)&&workflowAxisInk(perspective,id,1)&&deltaPanelHidden(perspective));
            HullView* view=nullptr;
            for(auto* candidate:views_)if(candidate!=perspective){
                candidate->setControlNetVisible(true);candidate->setFillVisible(false);candidate->finishPresentation();
                const auto at=candidate->projectControlPoint(id);
                if(candidate->rect().adjusted(20,20,-20,-20).contains(at.toPoint())&&candidate->entityAt(at)==id){view=candidate;break;}
            }
            if(!view)throw std::runtime_error("No orthographic view can pick the moved point");
            const auto at=view->projectControlPoint(id),target=at+QPointF(12,24);
            workflowPointMouse(view,QEvent::MouseButtonPress,at);workflowPointMouse(view,QEvent::MouseMove,target);
            const auto moved=view->displayedControlPoint(id);
            workflowCase("direct-drag-keeps-popup-at-preview",moved&&!same(*moved,position)&&popupFollows(view,id,*moved));
            workflowCase("single-point-direct-drag-hides-deltas",deltaPanelHidden(view));
            waitForDragSections(view);auto pairs=view->dragSectionComparison();
            workflowCase("direct-mouse-drag-shows-nearby-cuts",pairs&&!pairs->isEmpty()&&pairs->size()<=2&&
                std::any_of(pairs->begin(),pairs->end(),[](const auto& pair){return differentSection(pair.before,pair.after);}),[&]{QStringList details;
                    details<<QString("point %1,%2,%3").arg(position.x).arg(position.y).arg(position.z);
                    for(const auto& s:model->sections)details<<QString("s%1:%2 (%3)").arg(s.kind).arg(s.distance).arg(s.paths.size());
                    if(pairs)for(const auto& p:*pairs)details<<QString("cut %1@%2 %3->%4").arg(p.before.kind).arg(p.before.distance).arg(p.before.paths.size()).arg(p.after.paths.size());else details<<"no cuts";
                    return details.join("; ");}());
            const auto shell=view->dragShellComparison();bool onSurface=shell&&!shell->edges.isEmpty();double bow=0,travel=0;
            if(shell)for(const auto& e:shell->edges){
                if(e.context)continue;
                onSurface&=(e.a==id||e.b==id)&&e.before.points.size()==e.after.points.size();
                if(e.before.points.size()!=e.after.points.size()||e.before.points.isEmpty())continue;
                auto start=view->project(e.before.points.front()),span=view->project(e.before.points.back())-start;
                for(int i=0;i<e.before.points.size();++i){auto p=e.before.points[i];
                    onSurface&=std::any_of(model->triangles.begin(),model->triangles.end(),[&](const auto& t){return std::any_of(t.vertices.begin(),t.vertices.end(),[&](auto v){return same(v,p);});});
                    const auto u=view->project(p)-start;
                    bow=std::max(bow,std::abs(u.x()*span.y()-u.y()*span.x())/std::max(.001,std::hypot(span.x(),span.y())));
                    travel=std::max(travel,QLineF(view->project(p),view->project(e.after.points[i])).length());
                }
            }
            if(shell){auto local=std::make_shared<DragShellFrame>();double lo=model->maximum.x,hi=model->minimum.x;
                for(const auto& edge:shell->edges){if(!edge.context){local->edges.append(edge);continue;}
                    for(auto p:edge.after.points){lo=std::min(lo,p.x);hi=std::max(hi,p.x);}}
                auto* perspective=views_[3];auto full=perspective->grab().toImage();perspective->setDragSectionComparison(pairs,local);
                auto localOnly=perspective->grab().toImage();perspective->setDragSectionComparison(pairs,shell);
                int remotePixels=0;const auto anchor=perspective->projectControlPoint(id)*full.devicePixelRatio();
                for(int y=0;y<full.height();++y)for(int x=0;x<full.width();++x)if(QLineF(anchor,QPointF(x,y)).length()>70*full.devicePixelRatio()&&full.pixelColor(x,y)==QColor(79,100,118)&&full.pixel(x,y)!=localOnly.pixel(x,y))++remotePixels;
                workflowCase("drag-shows-distant-faired-hull-in-filled-perspective",hi-lo>.7*(model->maximum.x-model->minimum.x)&&remotePixels>20,QString("%1 remote pixels").arg(remotePixels));
                full.save(workflowOutput_+"/views/whole-shell-perspective.png");}
            auto withShell=view->grab();view->setDragSectionComparison(pairs);auto oldDisplay=view->grab();view->setDragSectionComparison(pairs,shell);
            oldDisplay.save(workflowOutput_+"/views/direct-drag-section-only.png");
            workflowCase("ordinary-drag-traces-real-shell-with-no-authored-curves",model->controlCurves.isEmpty()&&onSurface&&travel>2&&withShell.toImage()!=oldDisplay.toImage(),QString("%1 edges, bow %2 px, travel %3 px").arg(shell?shell->edges.size():0).arg(bow).arg(travel));
            withShell.save(workflowOutput_+"/views/direct-drag-overlay.png");
            workflowStage_=98;workflowPointMouse(view,QEvent::MouseButtonRelease,target);
            const auto releasedImage=view->grab().toImage();
            workflowCase("single-point-direct-drag-hides-deltas-on-release",deltaPanelHidden(view));
            const auto tealPixels=[](const QImage& image){int n=0;for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(image.pixelColor(x,y)==QColor(19,115,107))++n;return n;};
            workflowCase("release-clears-teal-ink",tealPixels(withShell.toImage())>0&&tealPixels(releasedImage)==0);
            workflowCase("mouse-release-clears-comparison-in-all-views",std::none_of(views_.begin(),views_.end(),[](auto* v){return v->dragSectionComparison()||v->dragShellComparison();}));
            const int axis=view->projection()==HullProjection::Plan?1:2;
            workflowCase("direct-release-keeps-popup-and-rendered-axis-while-busy",session_.busy()&&moved&&popupFollows(view,id,*moved)&&workflowAxisInk(view,id,axis));
            if(!session_.busy())finishWorkflow("Direct drag did not submit a point move");
            break;}
        case 98:{
            const auto id=editingMoves_.first().id;auto* v=selectedPointView_.data();
            if(!v)throw std::runtime_error("Missing popup view after point drag");
            const int axis=v->projection()==HullProjection::Plan?1:2;
            workflowCase("commit-does-not-restore-drag-overlay",std::none_of(views_.begin(),views_.end(),[](auto* v){return v->dragSectionComparison()||v->dragShellComparison();}));
            workflowCase("direct-commit-keeps-popup-and-rendered-axis",popupFollows(v,id,model->point(id)->position)&&workflowAxisInk(v,id,axis)&&deltaPanelHidden(v));
            workflowPointKey(v,Qt::Key_Escape);
            workflowCase("escape-without-preview-clears-point-selection",!pointPopup_->isVisible()&&selection_.isEmpty());
            selectPoints({id},v);const auto at=v->projectControlPoint(id);
            workflowPointMouse(v,QEvent::MouseButtonPress,at);workflowPointMouse(v,QEvent::MouseButtonRelease,at);
            auto* name=pointPopup_->findChild<QLineEdit*>("PointName");
            if(!name||!name->isVisible())throw std::runtime_error("Cannot edit point name inline");
            auto* type=pointPopup_->findChild<QComboBox*>();if(!type||!type->isEnabled())throw std::runtime_error("Point type not editable");
            workflowCase("point-properties-has-no-confirm-button",pointPopup_->findChildren<QPushButton*>().isEmpty());
            type->setCurrentIndex((type->currentIndex()+1)%4);
            type->activated(type->currentIndex());
            name->selectAll();
            QInputMethodEvent input;
            input.setCommitString(QStringLiteral("左舷艏部・甲板 🚢"));
            workflowStage_=95;
            QApplication::sendEvent(name,&input);break;}
        case 95:{workflowCase("inline-unicode-rename",model->point(editingMoves_.first().id)->name==QStringLiteral("左舷艏部・甲板 🚢"));
            const auto id=editingMoves_.first().id;workflowCase("inline-type-change",model->point(id)->vertexType==(editingOriginal_->point(id)->vertexType+1)%4);
            workflowStage_=120;
            QKeyEvent key(QEvent::KeyPress,Qt::Key_Z,Qt::ControlModifier);
            QApplication::sendEvent(pointPopup_->findChild<QLineEdit*>("PointName"),&key);
            if(!session_.busy())throw std::runtime_error("Point property undo did not start");
            break;}
        case 120:{
            const auto id=editingMoves_.first().id;
            const auto* point=model->point(id);const auto* before=editingOriginal_->point(id);
            workflowCase("point-properties-ctrl-z-restores-name-and-type",point&&before&&
                         point->name==before->name&&point->vertexType==before->vertexType);
            redo_->trigger();break;}
        case 121:{
            const auto id=editingMoves_.first().id;
            workflowCase("point-properties-redo",model->point(id)->name==QStringLiteral("左舷艏部・甲板 🚢")&&
                         model->point(id)->vertexType==(editingOriginal_->point(id)->vertexType+1)%4);
            workflowStage_=93;
            beginPointPlacement();HullView *body=nullptr;for(auto *canvas:views_)if(canvas->projection()==HullProjection::Body)body=canvas;
            for(auto pos:{fs::Vec3{0,-.64,1.25},fs::Vec3{0,.83,1.55}}){auto px=body->project(pos);
                QMouseEvent p(QEvent::MouseButtonPress,px,px,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(body,&p);
                QMouseEvent r(QEvent::MouseButtonRelease,px,px,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(body,&r);}
            workflowCase("rapid-placement-feedback-before-commit",submittingPlacement_.has_value()&&waitingPlacements_.size()==1&&session_.model()->points.size()==editingOriginal_->points.size());break;}
        case 93:workflowCase("first-rapid-click-committed",model->points.size()==editingOriginal_->points.size()+1 && model->points.last().position.x==0);break;
        case 94:{bool exact=model->points.size()==editingOriginal_->points.size()+2;
            if(exact){auto a=model->points[model->points.size()-2].position,b=model->points.last().position;
                auto sign=!model->bothSides && 0<=(model->useDefaultSplitSectionLocation?model->length*.5:model->splitSectionLocation)?-1.:1.;
                exact=a.x==0&&b.x==0&&std::abs(a.y+sign*.64)<1e-5&&std::abs(b.y-sign*.83)<1e-5&&std::abs(a.z-1.25)<1e-5&&std::abs(b.z-1.55)<1e-5;}
            workflowCase("both-body-clicks-keep-screen-side-and-zero-x",exact);
            bool clean=true;for(auto* action:findChildren<QAction*>()){
                const auto op=action->property("operation").toString();
                if(op=="add_point"||(op=="extrude_points"&&action->isEnabled()))clean=false;
            }
            workflowCase("redundant-point-actions-removed",clean&&placePoint_&&placePoint_->isEnabled());
            if(!pointPopup_||!pointPopup_->isVisible()||pointPopup_->pointId()!=model->points.last().id)throw std::runtime_error("Missing placed-point coordinate editor");
            workflowStage_=96;
            for(auto* spin:pointPopup_->findChildren<QDoubleSpinBox*>())if(spin->isVisible()&&spin->property("point_popup_axis").toInt()==1)spin->setValue(2.25);
            break;}
        case 96:{
            workflowCase("placed-point-accepts-exact-inline-coordinate",model->points.last().position.y==2.25&&model->points.last().position.x==0&&model->points.size()==editingOriginal_->points.size()+2);
            beginPointPlacement();
            workflowCase("ordinary-body-placement-has-no-station-field",
                         views_[1]->pointPlacement()&&!views_[1]->findChild<QWidget*>("StationPlaneEditor"));
            endPointPlacement();
            stationEditorAction_->trigger();
            if(!stationEditor_||!stationEditor_->isVisible()||!stationTable_->rowCount())
                throw std::runtime_error("Missing station editor");
            const auto originalRevision=model->revision;
            const auto found=std::find_if(model->sections.begin(),model->sections.end(),[](const auto& s){return s.kind==1&&s.distance!=0;});
            int row=-1;
            if(found!=model->sections.end())for(int i=0;i<stationTable_->rowCount();++i)
                if(stationTable_->item(i,0)->data(Qt::UserRole).toDouble()==found->distance){row=i;break;}
            if(row<0)throw std::runtime_error("No nonzero station in the editor");
            stationTable_->scrollToItem(stationTable_->item(row,1));
            auto* viewport=stationTable_->viewport();
            const auto target=stationTable_->visualItemRect(stationTable_->item(row,1)).center();
            QMouseEvent press(QEvent::MouseButtonPress,target,viewport->mapToGlobal(target),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease,target,viewport->mapToGlobal(target),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(viewport,&press);
            QApplication::sendEvent(viewport,&release);
            const auto x=stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble();
            auto* body=stationCanvas_;
            workflowCase("station-editor-is-independent-and-modeless",
                stationEditor_->isWindow()&&!stationEditor_->isModal()&&
                stationEditor_->windowFlags().testFlag(Qt::WindowMaximizeButtonHint)&&!views_[1]->pointPlacement());
            workflowCase("station-editor-lists-existing-stations-in-model-units",
                x==found->distance&&stationTable_->columnCount()==2&&
                stationTable_->horizontalHeaderItem(1)->text()=="X (ft)"&&
                stationTable_->item(row,1)->text()==QString::number(x,'f',3)&&
                stationTable_->rowCount()==std::count_if(model->sections.begin(),model->sections.end(),[](const auto& s){return s.kind==1;}));
            workflowCase("station-table-click-selects-row-beside-canvas",
                stationTable_->currentRow()==row&&stationTable_->isVisible()&&
                stationTable_->mapTo(stationEditor_,stationTable_->rect().topRight()).x()<body->mapTo(stationEditor_,QPoint{}).x()&&
                stationEditor_->findChildren<QComboBox*>().isEmpty());
            const auto off=std::find_if(model->points.begin(),model->points.end(),[x](auto p){return std::abs(x-p.position.x)>1e-4;});
            workflowCase("off-station-control-point-is-not-editable",
                off!=model->points.end()&&!body->displayedControlPoint(off->id)&&
                body->entityAt(body->project(off->position))!=off->id);
            workflowCase("switching-stations-does-not-edit-hull",!session_.busy()&&model->revision==originalRevision);
            stationEditor_->grab().save(workflowOutput_+"/views/station-editor.png");
            stationPlacement_->trigger();
            body->panBy(QPointF(body->rect().center())-body->project({x,1.13,1.625}));
            workflowStage_=100;
            int n=0;
            for(auto pos:{fs::Vec3{x,.47,1.0625},fs::Vec3{x,1.13,1.625}}){const auto px=body->project(pos);
                workflowPointMouse(body,QEvent::MouseButtonPress,px);workflowPointMouse(body,QEvent::MouseButtonRelease,px);
                ++n;if(!submittingPlacement_||(n==2&&waitingPlacements_.size()!=1))throw std::runtime_error(QString("Station input %1 not submitted: placement=%2 enabled=%3 busy=%4 local=%5,%6").arg(n).arg(body->pointPlacement()).arg(body->editingEnabled()).arg(session_.busy()).arg(px.x()).arg(px.y()).toStdString());}
            break;}
        case 100:workflowCase("station-first-click-commits-specified-x",model->points.last().position.x==stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble());break;
        case 101:{const double x=stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble();bool exact=model->points.size()==editingOriginal_->points.size()+4;
            if(exact){const auto a=model->points.at(model->points.size()-2).position,b=model->points.last().position;
                exact=a.x==x&&b.x==x&&std::abs(a.y-.47)<1e-5&&std::abs(b.y-1.13)<1e-5&&std::abs(a.z-1.0625)<1e-5&&std::abs(b.z-1.625)<1e-5;}
            workflowCase("two-station-points-have-correct-x-and-screen-yz",exact);
            auto* body=stationCanvas_;const auto pt=model->points.last();const auto origin=body->projectControlPoint(pt.id);
            workflowCase("placed-point-draws-Z-axis",workflowAxisInk(body,pt.id,2),QString("center %1,%2 view %3,%4").arg(origin.x()).arg(origin.y()).arg(body->width()).arg(body->height()));
            workflowCase("placed-point-popup-clears-handles",pointPopup_->isVisible()&&pointPopup_->property("avoids_handles").toBool(),QString("visible %1 clearance %2").arg(pointPopup_->isVisible()).arg(pointPopup_->property("avoids_handles").toBool()));
            stationEditor_->grab().save(workflowOutput_+"/views/placed-point-axes.png");
            const auto arrow=origin-QPointF(0,35);workflowPointMouse(body,QEvent::MouseMove,arrow);
            workflowCase("placed-point-axis-hover",body->cursor().shape()==Qt::PointingHandCursor);
            workflowPointMouse(body,QEvent::MouseButtonPress,arrow);workflowPointMouse(body,QEvent::MouseMove,arrow-QPointF(0,18));
            workflowPointMouse(body,QEvent::MouseButtonRelease,arrow-QPointF(0,18));
            if(!session_.busy())throw std::runtime_error("Placed-point axis drag did not submit");
            break;}
        case 102:{
            const double x=stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble();
            const auto pt=model->points.last();workflowCase("placed-point-axis-drag-moves-only-Z-and-keeps-placement",model->points.size()==editingOriginal_->points.size()+4&&pt.position.x==x&&std::abs(pt.position.y-1.13)<1e-5&&pt.position.z>1.625&&stationCanvas_->pointPlacement()&&selection_.contains(pt.id));
            workflowPointKey(stationCanvas_,Qt::Key_Escape);
            workflowCase("escape-ends-placement-and-keeps-fixed-station",
                !stationCanvas_->pointPlacement()&&stationEditor_->isVisible()&&stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble()==x);
            // A side-on midship edge on this kayak can be nearly flat. Also pick a
            // real point in plan and pull it across the beam to inspect the curved hull.
            auto* plan=views_[2];plan->setControlNetVisible(true);plan->finishPresentation();
            bool planChanged=false;double planBow=0;int planEdges=0;
            for(const auto& pt:model->points){const auto at=plan->projectControlPoint(pt.id);
                if(pt.locked||!pt.batchMovable||pt.position.y<.3||plan->entityAt(at)!=pt.id||!plan->rect().adjusted(25,40,-25,-40).contains(at.toPoint()))continue;
                selectPoints({pt.id},plan);workflowPointMouse(plan,QEvent::MouseButtonPress,at);workflowPointMouse(plan,QEvent::MouseMove,at+QPointF(14,38));
                waitForDragSections(plan);auto traces=plan->dragShellComparison();if(traces)for(const auto& e:traces->edges){++planEdges;
                    for(const auto& shape:{e.before,e.after}){if(shape.points.size()<3)continue;
                        const auto start=plan->project(shape.points.front()),span=plan->project(shape.points.back())-start;
                        for(auto v:shape.points){auto u=plan->project(v)-start;planBow=std::max(planBow,std::abs(u.x()*span.y()-u.y()*span.x())/std::max(.001,std::hypot(span.x(),span.y())));}}}
                auto active=plan->grab();auto sections=plan->dragSectionComparison();plan->setDragSectionComparison(sections);auto old=plan->grab();
                planChanged=active.toImage()!=old.toImage();active.save(workflowOutput_+"/views/plan-shell-drag.png");old.save(workflowOutput_+"/views/plan-section-only.png");
                workflowPointKey(plan,Qt::Key_Escape);workflowPointMouse(plan,QEvent::MouseButtonRelease,at+QPointF(14,38));break;}
            workflowCase("plan-drag-shows-visible-shell-arc-and-cancels",planChanged&&planBow>1&&planEdges>0&&!plan->dragSectionComparison()&&!session_.busy(),QString("%1 edges, bow %2 px").arg(planEdges).arg(planBow));
            stationPlacement_->trigger();stationCanvas_->onPointCreationRequested({x,.77,1.34});break;}
        case 103:{
            auto* body=stationCanvas_;const auto pt=model->points.last();workflowOriginalPoint_=pt.position;workflowPoint_=pt.id;
            auto* spin=pointPopup_->findChild<QDoubleSpinBox*>();auto* text=spin?spin->findChild<QLineEdit*>():nullptr;
            if(!text||!pointPopup_->isVisible())throw std::runtime_error("No XYZ field after placement");
            const auto initial=text->text();spin->selectAll();
            QKeyEvent typeKey(QEvent::KeyPress,Qt::Key_7,Qt::NoModifier,"7");QApplication::sendEvent(text,&typeKey);
            const bool edited=text->text()!=initial;QKeyEvent revert(QEvent::KeyPress,Qt::Key_Z,Qt::ControlModifier);QApplication::sendEvent(text,&revert);
            workflowCase("placement-undo-in-edited-XYZ-reverts-only-text",edited&&text->text()==initial&&!session_.busy()&&pointPopup_->isVisible());
            const auto at=body->projectControlPoint(pt.id);auto crop=QRect(at.toPoint()-QPoint(6,6),QSize(13,13));auto before=body->grab(crop).toImage();
            QElapsedTimer elapsed;elapsed.start();QKeyEvent key(QEvent::KeyPress,Qt::Key_Z,Qt::ControlModifier);QApplication::sendEvent(text,&key);
            auto after=body->grab(crop).toImage();workflowTimings_["placement_undo_first_frame_ms"]=elapsed.nsecsElapsed()/1e6;
            workflowCase("placement-undo-removes-marker-popup-and-hit-before-backend-reply",session_.busy()&&session_.model()->point(pt.id)&&before!=after&&!pointPopup_->isVisible()&&body->entityAt(at)!=pt.id);
            if(!session_.busy())throw std::runtime_error("Undo from untouched XYZ field not submitted");break;}
        case 104:workflowTimings_["placement_undo_backend_ms"]=session_.lastOperationMs();workflowCase("placement-undo-committed-exact-id",method=="undo"&&!model->point(workflowPoint_));redo_->trigger();break;
        case 105:{const auto* restored=model->point(workflowPoint_);workflowCase("placement-redo-restores-original-point",restored&&same(restored->position,workflowOriginalPoint_));
            const double x=stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble();stationCanvas_->onPointCreationRequested({x,.51,1.24});stationCanvas_->onPointCreationRequested({x,.59,1.43});
            undo_->trigger();undo_->trigger();workflowCase("undo-accepts-both-outstanding-placement-clicks",placementUndos_==2&&waitingPlacements_.size()==1);break;}
        case 106:case 107:case 108:break;
        case 109:workflowCase("queued-undo-preserves-earlier-geometry-and-redo",method=="undo"&&model->points.size()==editingOriginal_->points.size()+5&&model->point(workflowPoint_)&&session_.canRedo()&&placementUndos_==0);redo_->trigger();break;
        case 110:workflowCase("queued-redo-first-placement",same(model->points.last().position,{stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble(),double(float(.51)),double(float(1.24))}));redo_->trigger();break;
        case 111:{
            workflowCase("queued-redo-second-placement",same(model->points.last().position,{stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble(),double(float(.59)),double(float(1.43))}));
            const auto a=model->points.at(model->points.size()-2),b=model->points.last();
            workflowPoint_=a.id;
            editingMoves_={{a.id,a.position},{b.id,b.position}};
            stationEditor_->findChild<QAction*>("StationEditorSelectPoint")->trigger();
            stationCanvas_->setSelectedPoints({a.id,b.id});
            updateStationEditorActions();
            const auto connect=std::find_if(stationCommands_.begin(),stationCommands_.end(),[](const auto* command){
                return command->property("station_operation").toString()=="connect_points";
            });
            if(connect==stationCommands_.end()||!(*connect)->isEnabled())throw std::runtime_error("Station connect action is disabled");
            workflowStage_=130;
            (*connect)->trigger();
            if(!session_.busy())throw std::runtime_error("Station connect did not submit");
            break;}
        case 130:{
            const auto a=editingMoves_.front(),b=editingMoves_.back();
            const auto connected=std::find_if(model->edges.cbegin(),model->edges.cend(),[&](auto edge){
                return (edge.a==a.id&&edge.b==b.id)||(edge.a==b.id&&edge.b==a.id);
            });
            if(connected==model->edges.cend())throw std::runtime_error("Station failed to connect two points");
            stationEditor_->findChild<QAction*>("StationEditorSelectEdge")->trigger();
            const auto middle=(stationCanvas_->projectControlPoint(a.id)+stationCanvas_->projectControlPoint(b.id))*.5;
            workflowPointMouse(stationCanvas_,QEvent::MouseButtonPress,middle);
            workflowPointMouse(stationCanvas_,QEvent::MouseButtonRelease,middle);
            workflowCase("station-edge-is-pickable-as-real-model-edge",
                stationCanvas_->selectedEntities()==QSet<fs::EntityId>{connected->id}&&entitySelection_.contains(connected->id));
            const auto split=std::find_if(stationCommands_.begin(),stationCommands_.end(),[](const auto* command){
                return command->property("station_operation").toString()=="split_edges";
            });
            if(split==stationCommands_.end()||!(*split)->isEnabled())throw std::runtime_error("Station edge split is disabled");
            (*split)->trigger();
            if(!session_.busy())throw std::runtime_error("Station edge split did not submit");
            break;}
        case 131:{
            const auto midpoint=model->points.last();
            workflowCase("station-edge-split-adds-a-point-on-the-same-station",
                midpoint.id!=editingMoves_.back().id&&midpoint.position.x==stationTable_->item(stationTable_->currentRow(),0)->data(Qt::UserRole).toDouble()&&
                stationCanvas_->displayedControlPoint(midpoint.id).has_value());
            undo_->trigger();break;}
        case 132:
            undo_->trigger();break;
        case 133:{
            workflowStage_=112;
            stationEditor_->close();
            editingOriginal_=model;
            auto* view=views_.front();
            view->setControlNetVisible(true);
            view->setPointNudgeStep(.025);
            setSelectionKind(HullEntity::Edge);
            QSet<fs::EntityId> edges,vertices;
            for(const auto& edge:model->edges){
                const auto* a=model->point(edge.a);
                const auto* b=model->point(edge.b);
                if(!a||!b||a->locked||b->locked||!a->batchMovable||!b->batchMovable)continue;
                if(!edges.isEmpty()&&!vertices.contains(edge.a)&&!vertices.contains(edge.b))continue;
                edges.insert(edge.id);vertices.insert(edge.a);vertices.insert(edge.b);
                if(edges.size()==2)break;
            }
            if(edges.size()!=2||vertices.size()!=3)throw std::runtime_error("No adjacent movable edges for nudge");
            selectEntities(HullEntity::Edge,edges);
            editingMoves_.clear();
            for(auto id:vertices)editingMoves_.append({id,model->point(id)->position});
            workflowCase("nudge-step-is-contextual",!view->findChild<QWidget*>("NudgeStepEditor"));
            const auto actions=findChildren<QAction*>();
            workflowCase("nudge-step-is-absent-from-modeling-menus",
                std::none_of(actions.cbegin(),actions.cend(),[](auto* action){return action->property("operation")=="nudge_step";}));
            const auto send=[&](QEvent::Type type,int key){QKeyEvent event(type,key,Qt::NoModifier);QApplication::sendEvent(view,&event);};
            send(QEvent::KeyPress,Qt::Key_Up);
            waitForDragSections(view);
            const auto nudgeShell=view->dragShellComparison();
            const auto changed=nudgeShell?std::count_if(nudgeShell->edges.cbegin(),nudgeShell->edges.cend(),
                [](const auto& edge){return !edge.context;}):0;
            workflowCase("nudge-uses-affected-curves-without-restyling-the-hull",nudgeShell&&!nudgeShell->fullContext&&
                changed>0&&changed<nudgeShell->edges.size());
            workflowPointKey(view,Qt::Key_Escape);
            send(QEvent::KeyRelease,Qt::Key_Up);
            send(QEvent::KeyPress,Qt::Key_Right);send(QEvent::KeyPress,Qt::Key_Up);
            send(QEvent::KeyRelease,Qt::Key_Right);send(QEvent::KeyRelease,Qt::Key_Up);
            auto* field=view->findChild<QDoubleSpinBox*>("NudgeStep");
            const double unit=model->units=="imperial"?.3048:1.;
            workflowCase("nudge-shows-editable-step-with-model-unit",field&&field->isVisible()&&field->isEnabled()&&
                std::abs(field->value()-.025/unit)<1e-9&&field->suffix()==(unit==1.?" m":" ft"));
            auto* panel=view->findChild<QWidget*>("NudgeStepEditor");
            if(panel&&panel->isVisible()) view->grab().save(workflowOutput_+"/views/nudge-step.png");
            if(field)field->setValue(.05/unit);
            send(QEvent::KeyPress,Qt::Key_Left);send(QEvent::KeyRelease,Qt::Key_Left);
            send(QEvent::KeyPress,Qt::Key_Up);send(QEvent::KeyRelease,Qt::Key_Up);
            bool preview=true;
            for(const auto& move:editingMoves_){
                const auto p=view->displayedControlPoint(move.id);
                preview&=p&&std::abs(p->x-move.position.x+.025/unit)<1e-8&&std::abs(p->z-move.position.z-.075/unit)<1e-8;
            }
            workflowCase("nudge-fast-turns-and-edited-step-show-in-preview",preview&&!session_.busy());
            break;}
        case 112:{
            const double unit=model->units=="imperial"?.3048:1.;
            auto before=editingOriginal_;
            bool exact=method=="move_points"&&model->revision==before->revision+1;
            for(const auto& point:model->points){
                const auto* source=before->point(point.id);
                const bool selected=std::any_of(editingMoves_.cbegin(),editingMoves_.cend(),[&](auto move){return move.id==point.id;});
                exact&=source&&(selected?
                    std::abs(point.position.x-source->position.x+.025/unit)<1e-6&&point.position.y==source->position.y&&
                    std::abs(point.position.z-source->position.z-.075/unit)<1e-6:same(point.position,source->position));
            }
            workflowCase("nudge-adjacent-edges-commit-once-through-document-service",exact);
            const auto* panel=views_.front()->findChild<QWidget*>("NudgeStepEditor");
            workflowCase("nudge-step-stays-accessible-after-commit",panel&&panel->isVisible());
            undo_->trigger();break;}
        case 113:{
            bool sameHull=method=="undo"&&model->points.size()==editingOriginal_->points.size();
            for(const auto& point:editingOriginal_->points){
                const auto* restored=model->point(point.id);
                sameHull&=restored&&same(point.position,restored->position);
            }
            workflowCase("undo-restores-nudged-edges-with-one-action",sameHull);
            dragGizmo(true);break;}
        case 114:case 116:case 118:{
            bool exact=method=="move_points"&&model->revision==editingOriginal_->revision+1;
            for(const auto& point:model->points){
                const auto target=std::find_if(editingMoves_.cbegin(),editingMoves_.cend(),[&](const auto& m){return m.id==point.id;});
                const auto expected=target==editingMoves_.cend()?editingOriginal_->point(point.id)->position:target->position;
                exact&=std::hypot(point.position.x-expected.x,point.position.y-expected.y,point.position.z-expected.z)<1e-5;
            }
            workflowCase(workflowStage_==119?"midship-rotation-commits-once":workflowStage_==115?"rotate-handle-commits-once":"scale-handle-commits-once",exact);
            const bool scale=workflowStage_==117;
            const std::array<double,3> expected{scale?(std::sqrt(2.)-1.)*100.:0.,scale?0.:.24*180./std::acos(-1.),0.};
            const auto tool=workflowStage_==119?"midship-rotation":scale?"scale-handles":"rotation-rings";
            workflowCase(QString(tool)+"-keeps-delta-after-commit",readoutIs(views_.front(),expected),readoutDetails(views_.front()));
            undo_->trigger();break;}
        case 115:case 117:case 119:{
            const bool rotation=workflowStage_==116;
            const bool restored=method=="undo"&&bytes(session_.scenePath())==workflowOriginalDigest_&&
                std::all_of(model->points.cbegin(),model->points.cend(),[&](const auto& point){
                    return same(point.position,editingOriginal_->point(point.id)->position);
                });
            workflowCase(workflowStage_==120?"midship-rotation-one-undo-restores-hull":rotation?"rotate-handle-one-undo-restores-hull":"scale-handle-one-undo-restores-hull",restored);
            if(rotation)dragGizmo(false);else if(workflowStage_==118)dragGizmo(true,true);else finishWorkflow();break;}
        case 0: {
            if (method != "load") throw std::runtime_error("Expected editing model load");
            captureWorkflow("original"); editingOriginal_ = model;
            const auto revision = model->revision;
            ProjectDialog cancelled(*model, this);
            editor<QLineEdit>(cancelled.fieldEditor("name"))->setText("Cancelled project");
            cancelled.reject();
            workflowCase("project_cancel_unchanged", cancelled.result() == QDialog::Rejected &&
                session_.model()->revision == revision && !session_.busy() && !session_.modified());
            ProjectDialog dialog(*model, this);
            editor<QLineEdit>(dialog.fieldEditor("name"))->setText("Qt M2 project");
            editor<QLineEdit>(dialog.fieldEditor("designer"))->setText("Qt M2 designer");
            editor<QPlainTextEdit>(dialog.fieldEditor("comment"))->setPlainText("Qt M2 comment");
            editor<QDoubleSpinBox>(dialog.fieldEditor("draft"))->setValue(model->draft + 0.125);
            if (!dialog.validationError().isEmpty()) throw std::runtime_error(dialog.validationError().toUtf8().constData());
            workflowCase("project_dialog_validated", dialog.validationError().isEmpty());
            if (!session_.updateProject(dialog.changes())) throw std::runtime_error("Project command was not submitted");
            break;
        }
        case 1: {
            if (method != "update_project") throw std::runtime_error("Expected project update");
            captureWorkflow("project"); editingChanged_ = model; workflowOriginalDigest_ = bytes(session_.scenePath());
            workflowCase("project_fields_applied", model->name == "Qt M2 project" && model->designer == "Qt M2 designer" &&
                model->comment == "Qt M2 comment" && model->draft == double(float(editingOriginal_->draft + 0.125)));
            workflowCase("project_one_revision", model->revision == editingOriginal_->revision + 1 && session_.canUndo() && session_.modified());
            ProjectDialog dialog(*model, this);
            auto* units = editor<QComboBox>(dialog.fieldEditor("units"));
            const int next = units->findData(model->units == "metric" ? "imperial" : "metric");
            if (next < 0) throw std::runtime_error("Missing alternate unit choice");
            units->setCurrentIndex(next);
            workflowCase("units_only_patch", dialog.changes().size() == 1 && dialog.changes().contains("units"));
            if (!session_.updateProject(dialog.changes())) throw std::runtime_error("Unit command was not submitted");
            break;
        }
        case 2:
            if (method != "update_project") throw std::runtime_error("Expected unit update");
            captureWorkflow("units");
            workflowCase("units_applied", model->units != editingChanged_->units && model->revision == editingChanged_->revision + 1);
            undo_->trigger(); break;
        case 3: {
            if (method != "undo") throw std::runtime_error("Expected unit undo");
            captureWorkflow("units_undo");
            workflowCase("units_undo_exact_scene", bytes(session_.scenePath()) == workflowOriginalDigest_ && model->units == editingChanged_->units);
            if (model->layers.isEmpty()) throw std::runtime_error("Fixture has no layer");
            editingLayer_ = model->layers.first().id;
            openLayers();
            layers_->editLayerName(editingLayer_);
            auto* name=editor<QLineEdit>(layers_->findChild<QLineEdit*>("layer_inline_name"));
            name->setText("Qt M2 layer");
            workflowStage_=30;
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(name,&enter);
            if(!session_.busy())throw std::runtime_error("Layer rename did not submit a command");
            break;
        }
        case 30: {
            if(method!="update_layer")throw std::runtime_error("Expected inline layer rename");
            auto* color = layers_->fieldEditor("color");
            // The color editor exposes its stored Windows RGB value for hidden
            // verification; its ordinary button still opens the color chooser.
            color->setProperty("colorValue", 0x112233);
            editor<QDoubleSpinBox>(layers_->fieldEditor("thickness"))->setValue(12.5);
            editor<QDoubleSpinBox>(layers_->fieldEditor("material_density"))->setValue(7.5);
            if (!layers_->grab().save(workflowOutput_ + "/views/layers.png")) throw std::runtime_error("Cannot save layer evidence");
            workflowStage_=4;
            if (!session_.busy()) throw std::runtime_error("Layer edits did not submit automatically");
            break;
        }
        case 4: {
            if (method != "update_layer") throw std::runtime_error("Expected layer update");
            layerDialog_->close();captureWorkflow("layer");
            const auto* layer = model->layer(editingLayer_);
            workflowCase("layer_fields_applied", layer && layer->name == "Qt M2 layer" && layer->color == 0x112233 &&
                layer->thickness == 12.5 && layer->materialDensity == 7.5);
            editingChanged_ = model; workflowOriginalDigest_ = bytes(session_.scenePath());
            QSet<fs::EntityId> ids;
            for (const auto& point : model->points) {
                if (point.locked || !point.batchMovable) continue;
                views_.front()->setSelectedPoint(point.id);
                if (views_.front()->selectedPoint() != point.id) continue;
                ids.insert(point.id); editingMoves_.append({point.id, point.position});
                if (ids.size() == 2) break;
            }
            if (ids.size() != 2) throw std::runtime_error("Fixture has fewer than two visible editable points");
            selectPoints(ids); coordinates_[2]->setValue(0.01); apply_->click();
            if (!session_.busy()) throw std::runtime_error("Batch apply did not submit a command");
            break;
        }
        case 5: {
            if (method != "move_points") throw std::runtime_error("Expected batch move");
            captureWorkflow("batch"); workflowMovedDigest_ = bytes(session_.scenePath());
            bool valid = model->revision == editingChanged_->revision + 1;
            for (const auto& original : editingMoves_) {
                const auto* p = model->point(original.id);
                valid &= p && p->position.x == original.position.x && p->position.y == original.position.y &&
                    p->position.z == double(float(original.position.z + 0.01));
            }
            workflowCase("batch_one_command_coordinates", valid); undo_->trigger(); break;
        }
        case 6: {
            if (method != "undo") throw std::runtime_error("Expected batch undo");
            captureWorkflow("batch_undo"); bool valid = true;
            for (const auto& original : editingMoves_) {
                const auto* p = model->point(original.id); valid &= p && same(p->position, original.position);
            }
            workflowCase("batch_undo_exact", valid && bytes(session_.scenePath()) == workflowOriginalDigest_);
            redo_->trigger(); break;
        }
        case 7: {
            if (method != "redo") throw std::runtime_error("Expected batch redo");
            captureWorkflow("batch_redo");
            workflowCase("batch_redo_exact_scene", bytes(session_.scenePath()) == workflowMovedDigest_);
            editingChanged_ = model;
            const QString saved = workflowOutput_ + "/saved.fbm"; workflowArtifacts_.insert("saved_file", saved);
            session_.save(saved); break;
        }
        case 8:
            if (method != "save") throw std::runtime_error("Expected editing save");
            workflowCase("save_clean", !session_.modified());
            session_.load(workflowArtifacts_.value("saved_file").toString()); break;
        case 9: {
            if (method != "load") throw std::runtime_error("Expected editing reopen");
            captureWorkflow("reopened");
            workflowCase("reopen_project_fields", model->name == editingChanged_->name && model->designer == editingChanged_->designer &&
                model->comment == editingChanged_->comment && model->draft == editingChanged_->draft && model->units == editingChanged_->units);
            const auto layer = std::find_if(model->layers.begin(), model->layers.end(), [](const auto& item) { return item.name == "Qt M2 layer"; });
            workflowCase("reopen_layer_material_fields", layer != model->layers.end() && layer->color == 0x112233 &&
                layer->thickness == 12.5 && layer->materialDensity == 7.5);
            workflowCase("reopen_exact_scene", bytes(session_.scenePath()) == workflowMovedDigest_);
            workflowCase("reopen_clean", !session_.modified() && !session_.canUndo() && !session_.canRedo());
            workflowCases_.append(QJsonObject{{"name", "desktop_acceptance"}, {"status", "not_run"},
                {"message", "Hidden production widgets only; new editing gestures need user desktop acceptance."}});
            finishWorkflow(); break;
        }
        default: throw std::runtime_error("Unexpected editing callback");
        }
    } catch (const std::exception& ex) { finishWorkflow(QString::fromUtf8(ex.what())); }
}
