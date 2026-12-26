#include "equipment_drawing.h"
#include "core/interior.h"
// SPDX-License-Identifier: GPL-2.0-or-later
// Private production-action probe. No desktop control or user settings writes.
#include "core/object_catalog.h"
#include "main_window.h"
#include "layer_panel.h"
#include "section_dialog.h"
#include "loading_book_editor.h"
#include "arrangement_csv.h"
#include "studio_sliding_choice.h"
#include "core/arrangement_model.h"
#include "core/equipment_mount.h"
#include "render/view_rotation_ring.h"
#include "core/equipment_shapes.h"
#include "modeling_length_unit.h"
#include "core/equipment_clearance.h"
#include "equipment_clearance_panel.h"
#include "project_dialog.h"
#include "clearance_shell.h"
#include <QTreeWidget>
#include <QScreen>
#include <QTableWidget>
#include "studio_table.h"
#include <QHeaderView>
#include <QScrollBar>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QWindow>
#include "studio_ui.h"
#include "ui_language.h"
#include "render/curve_edit_motion.h"
#include <QLineEdit>
#include <QStyleOptionFrame>
#include <QListWidget>
#include <QToolButton>
#include <QButtonGroup>
#include "point_coordinate_popup.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QKeyEvent>
#include <QImage>
#include <QLineF>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSpinBox>
#include <QSlider>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <stdexcept>
#include <algorithm>
#include <cmath>

namespace {
QJsonObject referenceFrameEvidence(HullView& view){
    const auto image=view.grab().toImage();
    QJsonObject references;
    for(const auto& value:view.overlayEvidence()["labels"].toArray()){
        const auto label=value.toObject();const auto key=label["key"].toString();
        if(key!="reference:base:start"&&key!="reference:dwl:start")continue;
        const auto y=label["anchor"].toArray()[1].toDouble();
        const auto row=qRound(y*image.devicePixelRatio());int blue=0;
        // A coincident hull outline can cover the middle of the datum; inspect its visible span.
        for(int x=0;x<image.width();++x){
            for(int dy=-1;dy<=1;++dy){
                if(!image.rect().contains(x,row+dy))continue;
                const auto color=image.pixelColor(x,row+dy);
                if(color.blue()>225&&color.red()<60&&color.green()<60){++blue;break;}
            }
        }
        references[key]=QJsonObject{{"y",y},{"line_visible",blue>30}};
    }
    return references;
}
void dragControlPoint(HullView& view,fs::EntityId id,QPointF delta){
    const auto start=view.projectControlPoint(id),end=start+delta;
    const auto send=[&](QEvent::Type type,QPointF at,Qt::MouseButton button,Qt::MouseButtons down){
        QMouseEvent event(type,at,view.mapToGlobal(at),button,down,Qt::NoModifier);
        QApplication::sendEvent(&view,&event);
    };
    send(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
    send(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
    send(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
}
QJsonObject buttonInkEvidence(const QImage& image){
    if(image.width()<16||image.height()<6)return {};
    const auto background=image.pixelColor(image.width()/2,3);
    const auto luminance=[](const QColor& color){
        const auto channel=[](double v){return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);};
        return .2126*channel(color.redF())+.7152*channel(color.greenF())+.0722*channel(color.blueF());
    };
    const double base=luminance(background);
    int legiblePixels=0;
    QColor foreground=background;
    double best=1;
    for(int y=2;y<image.height()-2;++y)for(int x=3;x<image.width()/2;++x){
        const auto color=image.pixelColor(x,y);
        const double ink=luminance(color);
        const double contrast=(std::max(base,ink)+.05)/(std::min(base,ink)+.05);
        if(contrast>=4.5)++legiblePixels;
        if(contrast>best){best=contrast;foreground=color;}
    }
    return {{"background",background.name()},{"foreground",foreground.name()},
            {"contrast",best},{"legible_pixels",legiblePixels}};
}
}

void MainWindow::verifyModelUi(const QString& model,const QString& output){
    // Isolate the library before loading the first model and its presets.
    qApp->setProperty("fs26_test_equipment_library",QFileInfo(output).absoluteFilePath()+"/device-library");
    modelUiWorkflow_=true;QApplication::setQuitOnLastWindowClosed(false);
    // An inline overlay is visible only when its canvas ancestors are shown.
    // Exercise that real hierarchy on the private desktop, without displaying
    // a window on the user's desktop or relying on grab() to initialize it.
    setAttribute(Qt::WA_DontShowOnScreen);ensurePolished();show();
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    verifyWorkflow(model,output);
}
void MainWindow::modelUiStep(){
    if(workflowFinished_)return;
    try{
        auto action=[this](const QString& operation)->QAction*{
            QList<QAction*> matches;QJsonArray observed;for(auto* a:findChildren<QAction*>())if(a->property("operation")==operation){matches.append(a);observed.append(QJsonObject{{"text",a->text()},{"enabled",a->isEnabled()}});}
            workflowArtifacts_["action_"+operation]=observed;
            if(matches.size()==1&&matches[0]->isEnabled())return matches[0];
            workflowCases_.append(QJsonObject{{"name","unavailable_"+operation},{"status","not_run"}});finishWorkflow();return nullptr;
        };
        auto* m=session_.model().get();
        const auto dragPixel=[](HullView* view,QPointF at){
            const auto img=view->grab().toImage();
            const auto pixel=(at*img.devicePixelRatio()).toPoint();
            return img.rect().contains(pixel)?img.pixelColor(pixel).name():QString{};
        };
        const auto workspace=[this]{QJsonArray result;for(auto* frame:viewFrames_){const auto r=frame->geometry();result.append(QJsonArray{r.x(),r.y(),r.width(),r.height()});}return result;};
        auto layerButton=[this](const char* action,fs::EntityId id){
            auto* list=layers_->findChild<QListWidget*>("layer_list");
            for(int row=0;row<list->count();++row){
                auto* item=list->item(row);
                if(item->data(Qt::UserRole).toULongLong()!=id)continue;
                if(auto* wrapper=list->itemWidget(item))for(auto* button:wrapper->findChildren<QToolButton*>())
                    if(button->property("layer_action")==QLatin1String(action))return button;
            }
            throw std::runtime_error("Layer row control not found");
        };
        auto eyePaint=[this](QToolButton* eye,bool gray){
            auto* viewport=layers_->findChild<QListWidget*>("layer_list")->viewport();
            const QRect area(eye->mapTo(viewport,QPoint()),eye->size());
            const auto painted=viewport->grab(area).toImage();
            eye->hide();const auto underneath=viewport->grab(area).toImage();eye->show();
            if(painted.isNull()||painted.size()!=underneath.size())return false;
            const auto glyph=QStyle::alignedRect(eye->layoutDirection(),Qt::AlignCenter,eye->iconSize(),eye->rect());
            int strokes=0,grayPixels=0;
            for(int y=0;y<painted.height();++y)for(int x=0;x<painted.width();++x){
                const auto color=painted.pixelColor(x,y);
                if(color==underneath.pixelColor(x,y))continue;
                if(!glyph.contains(QPointF(x/painted.devicePixelRatio(),y/painted.devicePixelRatio()).toPoint()))return false;
                ++strokes;
                if(qAbs(color.red()-color.green())<=1&&qAbs(color.green()-color.blue())<=1&&color.value()<160)++grayPixels;
            }
            return strokes>0&&(!gray||grayPixels>0);
        };
        const auto key=[](QWidget* target,Qt::Key code,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
            QKeyEvent press(QEvent::KeyPress,code,modifiers),release(QEvent::KeyRelease,code,modifiers);
            QApplication::sendEvent(target,&press);QApplication::sendEvent(target,&release);
        };
        auto layerHistory=[&](bool redo){
            auto* list=layers_->findChild<QListWidget*>("layer_list");
            QApplication::setActiveWindow(layerDialog_);list->setFocus();
            key(list,Qt::Key_Z,redo?Qt::ControlModifier|Qt::ShiftModifier:Qt::ControlModifier);
            if(!session_.busy())throw std::runtime_error("Layer window history shortcut did not start a revision");
        };
        const auto stage=workflowStage_++;
        if(property("verify_layer_ui_only").toBool()&&QFileInfo::exists(workflowOutput_+"/../mount-navigation.json")){
            if(stage)return;
            const auto parts=m->arrangement["parts"].toObject();
            const auto specs=m->arrangement["types"].toObject();
            QString device;
            for(auto it=parts.begin();it!=parts.end();++it){
                const auto part=it.value().toObject();
                if(part["visible"].toBool()&&specs[part["type"].toString()].toObject()["shape"]=="seat"){
                    device=it.key();break;
                }
            }
            if(device.isEmpty())throw std::runtime_error("Expected a visible seat in the assembly");
            auto* objects=action("object_properties");
            if(!objects)return;
            objects->trigger();
            layers_->selectEquipment(device);
            const auto click=[&](const char* name){
                auto* button=layers_->findChild<QAbstractButton*>(name);
                if(!button||!button->isEnabled())throw std::runtime_error(name);
                button->click();
            };
            const auto settle=[](int ms){
                QEventLoop loop;
                QTimer::singleShot(ms,&loop,&QEventLoop::quit);
                loop.exec(QEventLoop::ExcludeUserInputEvents);
            };
            click("object_fullscreen");
            auto* mode=layers_->findChild<QButtonGroup*>("mount_mode");
            mode->button(2)->click();
            click("mount_pick_origin");
            auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("object_context"));
            if(!view||!view->isVisible())throw std::runtime_error("Missing alignment view");
            settle(500);
            auto scene=view->property("interiorOptions").value<fs::ga::ViewOptions>().scene;
            qsizetype count=0;
            if(scene)for(const auto& s:scene->faces)count+=s.vertices.size();
            workflowArtifacts_["scene"]=QJsonObject{{"panels",scene?scene->panels.size():0},
                {"strip_vertices",count},{"display_faces",scene?scene->displayFaces.size():0},
                {"width",view->width()},{"height",view->height()},{"dpr",view->devicePixelRatioF()},
                {"scope",view->property("objectOrbitScope").toInt()},{"full_screen",view->window()->isFullScreen()}};
            auto* target=layers_->findChild<QToolButton*>("mount_pick_target");
            const auto send=[&](QEvent::Type type,QPointF pos,Qt::MouseButton button){
                QMouseEvent e(type,pos,view->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:button,
                              type==QEvent::MouseButtonRelease?Qt::NoButton:button,Qt::NoModifier);
                QApplication::sendEvent(view,&e);
                QApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);
            };
            const auto part=parts[device].toObject();
            const auto spec=specs[part["type"].toString()].toObject();
            QPointF source;
            double longest=0;
            fs::arr::equipmentBoxes(spec,[&](double x,double y,double z,double dx,double dy,double dz,QColor){
                const auto pixel=[&](double f){
                    const auto point=fs::arr::world(part,{(x+f*dx)*spec["length"].toDouble(),
                        y*spec["width"].toDouble(),(z+dz)*spec["height"].toDouble()});
                    return view->project(fs::mount::mul(point,1./fs::arr::metres(*m)));
                };
                const auto length=QLineF(pixel(0),pixel(1)).length();
                if(length>longest&&view->rect().contains(pixel(.2).toPoint())){
                    longest=length;source=pixel(.2);
                }
            });
            if(!longest)throw std::runtime_error("No seat edge visible");
            view->grab().save(workflowOutput_+"/mount-seat-grid.png");
            send(QEvent::MouseMove,source,Qt::NoButton);
            view->grab().save(workflowOutput_+"/mount-seat-edge.png");
            send(QEvent::MouseButtonPress,source,Qt::LeftButton);
            send(QEvent::MouseButtonRelease,source,Qt::LeftButton);
            settle(180);
            if(!target->isChecked())throw std::runtime_error("Device edge did not advance to target edge");
            using namespace fs::mount;
            const auto probe=std::make_shared<Probe>();
            const auto forwardProbe=layers_->onMountProbe;
            layers_->onMountProbe=[forwardProbe,probe](const Probe& next){*probe=next;forwardProbe(next);};
            const auto forwardHit=view->onMountPick;
            const auto hit=std::make_shared<std::optional<Hit>>();
            view->onMountPick=[forwardHit,hit](auto next){*hit=next;forwardHit(next);};
            auto* applyButton=layers_->findChild<QPushButton*>("mount_align");
            const auto paired=[&]{return probe->pick==Pick::None&&!probe->preview.isEmpty()&&applyButton->isEnabled();};
            const auto measure=[&](QString name,Qt::MouseButton button,QPointF span){
                const QPointF base=view->rect().center();
                const auto preview=probe->preview;
                const int steps=preview.isEmpty()?48:24;
                const auto revision=view->overlayCamera().revision;
                const auto startState=view->viewSettingsEvidence();
                QVector<double> times;
                int frames=0;
                const auto timed=[&](auto type,QPointF pos){
                    QElapsedTimer tick;tick.start();
                    send(type,pos,button);
                    return tick.nsecsElapsed()/1e6;
                };
                const auto press=timed(QEvent::MouseButtonPress,base);
                for(int i=1;i<=steps;++i){
                    const auto at=base+span*(2.*qMin(i,steps-i)/steps);
                    const auto before=view->paintCount;
                    times.append(timed(QEvent::MouseMove,at));
                    frames+=view->paintCount!=before;
                }
                const auto release=timed(QEvent::MouseButtonRelease,base);
                const auto endState=view->viewSettingsEvidence();
                const auto first=times.front();
                std::sort(times.begin(),times.end());
                workflowArtifacts_[name]=QJsonObject{{"frames",frames},{"press_ms",press},{"first_ms",first},
                    {"gpu",endState["gpu"]},{"scale",view->overlayCamera().scale},
                    {"fill_builds",endState["fill_renders"].toInt()-startState["fill_renders"].toInt()},
                    {"pan_reuse",endState["pan_frame_reuses"].toInt()-startState["pan_frame_reuses"].toInt()},
                    {"median_ms",times[steps/2]},{"p95_ms",times[qCeil(.95*steps)-1]},{"max_ms",times.last()},{"release_ms",release}};
                workflowCase(name,frames>=steps-2&&view->overlayCamera().revision>revision&&
                    (preview.isEmpty()?target->isChecked():paired()&&probe->preview==preview));
            };
            const auto check=[&](const QString& prefix){
                measure(prefix+"-pan",Qt::RightButton,{view->width()*.32,view->height()*.13});
                measure(prefix+"-orbit",Qt::MiddleButton,{160,60});
            };
            check("focus");
            view->fit();view->finishPresentation();settle(180);
            check("fit");
            const auto anchor=QPointF(view->rect().center());
            for(int i=0;i<6;++i){
                QWheelEvent e(anchor,view->mapToGlobal(anchor),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                QApplication::sendEvent(view,&e);
                QApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);
            }
            settle(230);
            check("zoom");
            // A separate drag checks actual edge ink without timing readback.
            view->fit();view->finishPresentation();settle(180);
            for(const auto button:{Qt::RightButton,Qt::MiddleButton}){
                send(QEvent::MouseButtonPress,anchor,button);
                send(QEvent::MouseMove,anchor+QPointF(87,34),button);
                const auto pixels=view->grab().toImage();
                int ink=0;
                for(int y=0;y<pixels.height();++y)for(int x=0;x<pixels.width();++x)
                    ink+=(pixels.pixel(x,y)&0xffffff)==0x315e6e;
                workflowCase(button==Qt::RightButton?"pan-edges":"orbit-edges",ink>40&&target->isChecked());
                send(QEvent::MouseMove,anchor,button);
                send(QEvent::MouseButtonRelease,anchor,button);
            }
            workflowCase("fullscreen-nearby",view->window()->isFullScreen()&&view->property("objectOrbitScope").toInt()==1);
            key(view,Qt::Key_Escape);
            workflowCase("cancel-edge",!target->isChecked()&&!session_.modified());
            // Follow the same interaction past the last click. A placement has
            // neither a candidate grid nor an active pick, but still has a ghost,
            // an independently projected gizmo and (except points) a reverse button.
            const auto unit=fs::arr::metres(*m);
            const auto screen=[&](fs::Vec3 p){return view->project(mul(p,1./unit));};
            const auto near=[](fs::Vec3 a,fs::Vec3 b){const auto d=diff(a,b);return inner(d,d)<1.e-12;};
            const auto fit=[&]{view->fit();view->finishPresentation();settle(170);};
            const auto flush=[](){QApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);};
            const auto tap=[&](QPointF at){
                send(QEvent::MouseMove,at,Qt::NoButton);
                send(QEvent::MouseButtonPress,at,Qt::LeftButton);
                send(QEvent::MouseButtonRelease,at,Qt::LeftButton);
            };
            const auto history=[&](bool redo){
                QKeyEvent event(QEvent::KeyPress,Qt::Key_Z,redo?Qt::ControlModifier|Qt::ShiftModifier:Qt::ControlModifier);
                QApplication::sendEvent(view,&event);flush();
            };
            const auto record=[&](QString name,QVector<double> times,int frames,double release){
                const auto first=times.front();
                std::sort(times.begin(),times.end());
                workflowArtifacts_[name]=QJsonObject{{"frames",frames},{"first_ms",first},{"median_ms",times[times.size()/2]},
                    {"p95_ms",times[qCeil(.95*times.size())-1]},{"max_ms",times.back()},{"release_ms",release}};
            };
            auto* reverse=view->findChild<QToolButton*>("mount_reverse");
            auto* gap=layers_->findChild<QDoubleSpinBox*>("mount_gap");
            auto* input=view->findChild<QDoubleSpinBox*>("mount_handle_delta");
            const auto linkedPaints=[&]{
                qint64 count=0;
                for(auto* linked:views_)count+=linked->paintCount;
                return count;
            };
            const QStringList kinds{"point","face","edge","axis"};
            for(int k=0;k<kinds.size();++k){
                const auto name="paired-"+kinds[k];
                mode->button(k)->click();
                fit();
                // Use a seat feature and a real hull feature near the view centre.
                QPointF seat;
                double span=0;
                fs::arr::equipmentBoxes(spec,[&](double x,double y,double z,double dx,double dy,double dz,QColor){
                    const auto at=[&](double f,double g){return screen(fs::arr::world(part,{
                        (x+dx*f)*spec["length"].toDouble(),(y+dy*g)*spec["width"].toDouble(),(z+dz)*spec["height"].toDouble()}));};
                    const double length=QLineF(at(0,0),at(1,0)).length();
                    // Select away from the midpoint/centroid. The whole visible
                    // edge or face must be clickable at close range.
                    const auto p=at(k==0?0:.2,k==0||k==2?0:.32);
                    if(length>span&&view->rect().contains(p.toPoint())){span=length;seat=p;}
                });
                double closest=1.e20;
                fs::Vec3 goal{};
                for(const auto& face:m->faces){
                    if(face.points.size()<3)continue;
                    fs::Vec3 center{};
                    const int n=k==0?1:k==2?2:int(face.points.size());
                    for(int i=0;i<n;++i)center=sum(center,m->point(face.points[i])->position);
                    center=mul(center,1./n);
                    const auto dist=QLineF(view->project(center),anchor).length();
                    if(dist<closest){closest=dist;goal=mul(center,unit);}
                }
                click("mount_pick_origin");flush();
                send(QEvent::MouseMove,seat,Qt::NoButton);
                if(k!=0)view->grab().save(workflowOutput_+"/"+name+"-source.png");
                tap(seat);
                const auto sourcePicked=target->isChecked();
                tap(screen(goal));settle(180);
                workflowCase(name+"-pick",sourcePicked&&paired()&&near(probe->destination,goal)&&hit->has_value()&&
                    reverse->isVisible()==(k!=0));
                if(!paired()||!hit->has_value())continue;
                const auto handles=handlesFor(Mate(k),**hit);
                const auto pose=probe->preview;
                // Double-clicking the background restores the initial equipment
                // framing, which can expose a different part of the hull on pan.
                send(QEvent::MouseButtonDblClick,{24,view->height()-72.},Qt::LeftButton);
                settle(180);
                check(name+"-focus");
                fit();
                check(name+"-fit");
                const auto pivot=screen(probe->destination);
                const auto wheel=[&](int direction){
                    QWheelEvent e(pivot,view->mapToGlobal(pivot),{},QPoint(0,direction*120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                    QApplication::sendEvent(view,&e);flush();
                };
                const auto initialScale=view->overlayCamera().scale;
                for(int dir:{1,-1}){
                    QVector<double> times;
                    int frames=0;
                    const auto startScale=view->overlayCamera().scale;
                    for(int i=0;i<8;++i){
                        const auto before=view->paintCount;
                        QElapsedTimer tick;tick.start();wheel(dir);
                        times.append(tick.nsecsElapsed()/1e6);frames+=view->paintCount!=before;
                    }
                    const auto id=name+(dir>0?"-in":"-out");
                    record(id,times,frames,0);
                    workflowCase(id,frames==8&&paired()&&probe->preview==pose&&(view->overlayCamera().scale-startScale)*dir>0&&
                        QLineF(screen(probe->destination),pivot).length()<1.);
                    settle(200);
                    if(dir>0)check(name+"-zoom");
                }
                workflowCase(name+"-scale",std::abs(view->overlayCamera().scale/initialScale-1)<1.e-6);
                fit();
                // Keep readback separate from timing. Count the actual colored
                // grips around the newly projected destination during motion.
                const auto ink=[&]{
                    const auto image=view->grab().toImage();
                    const auto b=(screen(probe->destination)*image.devicePixelRatio()).toPoint();
                    const int r=qCeil(90*image.devicePixelRatio());
                    int pixels=0;
                    for(int y=qMax(0,b.y()-r);y<=qMin(image.height()-1,b.y()+r);++y)
                        for(int x=qMax(0,b.x()-r);x<=qMin(image.width()-1,b.x()+r);++x){
                            const auto c=image.pixel(x,y)&0xffffff;
                            pixels+=c==0xbe4232||c==0x168050||c==0x2569bf;
                        }
                    return pixels>90;
                };
                for(auto button:{Qt::RightButton,Qt::MiddleButton}){
                    send(QEvent::MouseButtonPress,anchor,button);
                    send(QEvent::MouseMove,anchor+QPointF(188,73),button);
                    workflowCase(name+(button==Qt::RightButton?"-pan-ink":"-orbit-ink"),ink()&&paired());
                    send(QEvent::MouseMove,anchor,button);send(QEvent::MouseButtonRelease,anchor,button);
                }
                wheel(1);workflowCase(name+"-wheel-ink",ink()&&paired());wheel(-1);settle(210);
                if(k!=0){
                    reverse->click();flush();
                    const auto changed=probe->preview!=pose;
                    reverse->click();flush();
                    workflowCase(name+"-reverse",changed&&probe->preview==pose);
                }
                gap->setValue(20);flush();const auto positive=probe->destination;
                gap->setValue(-20);flush();const auto negative=probe->destination;
                gap->setValue(0);flush();
                workflowCase(name+"-gap",!near(positive,negative)&&probe->preview==pose);
                for(int h=0;h<6;++h)if(handles.allows(h)){
                    const auto id=name+"-handle-"+QString::number(h);
                    const auto center=screen(probe->destination);
                    const auto velocity=[&](int i){return screen(sum(probe->destination,mul(handles.basis[i],.001)))-center;};
                    const int axis=h%3;
                    const auto ring=ViewRotationRing::forMate(center,velocity((axis+1)%3),velocity((axis+2)%3));
                    const auto angle=k==0?axis*2.*ViewRotationRing::Pi/3.+.52:1.25*ViewRotationRing::Pi;
                    auto dir=velocity(axis);
                    const auto length=[](QPointF v){return QLineF({},v).length();};
                    if(length(dir)<.04*std::max({length(velocity(0)),length(velocity(1)),length(velocity(2))}))dir={0,-1};
                    dir/=length(dir);
                    const auto path=[&](double f){return h<3?center+dir*(78+f*48):ring.at(angle+1.35*f);};
                    send(QEvent::MouseMove,path(0),Qt::NoButton);
                    send(QEvent::MouseButtonPress,path(0),Qt::LeftButton);
                    send(QEvent::MouseMove,path(1),Qt::LeftButton);
                    const auto moved=probe->preview!=pose;
                    key(view,Qt::Key_Escape);send(QEvent::MouseButtonRelease,path(1),Qt::LeftButton);
                    workflowCase(id+"-cancel",moved&&probe->preview==pose);
                    send(QEvent::MouseButtonPress,path(0),Qt::LeftButton);
                    int frames=0,changes=0;
                    QVector<double> times,paint;
                    const auto linkedBefore=linkedPaints();
                    for(int i=1;i<=16;++i){
                        const auto before=view->paintCount;
                        const auto last=probe->preview;
                        QElapsedTimer tick;tick.start();
                        send(QEvent::MouseMove,path(.35+.65*i/16.),Qt::LeftButton);
                        times.append(tick.nsecsElapsed()/1e6);frames+=before!=view->paintCount;
                        paint.append(view->lastPaintMs);
                        changes+=last!=probe->preview;
                    }
                    QElapsedTimer tick;tick.start();send(QEvent::MouseButtonRelease,path(1),Qt::LeftButton);
                    record(id,times,frames,tick.nsecsElapsed()/1e6);
                    std::sort(paint.begin(),paint.end());
                    auto trace=workflowArtifacts_[id].toObject();
                    trace["median_paint_ms"]=paint[paint.size()/2];
                    trace["linked_paints"]=linkedPaints()-linkedBefore;
                    trace["preview_changes"]=changes;
                    workflowArtifacts_[id]=trace;
                    const auto movedPose=probe->preview;
                    workflowCase(id,paired()&&frames>=12&&changes>=12&&movedPose!=pose&&
                        (near(probe->destination,goal)==(h>=3)));
                    history(false);const auto undone=probe->preview==pose;
                    history(true);const auto redone=probe->preview==movedPose;
                    history(false);workflowCase(id+"-history",undone&&redone&&probe->preview==pose);
                    tap(path(0));
                    const auto editor=input&&input->isVisible();
                    if(editor){
                        input->setValue(-5.);key(input,Qt::Key_Escape);flush();
                        const auto cancelled=!input->isVisible()&&probe->preview==pose;
                        tap(path(0));input->setValue(-5.);key(input,Qt::Key_Return);flush();
                        const auto edited=probe->preview!=pose;
                        history(false);
                        workflowCase(id+"-numeric",cancelled&&edited&&probe->preview==pose);
                    }else workflowCase(id+"-numeric",false);
                }
                for(bool origin:{false,true}){
                    const auto button=origin?"mount_pick_origin":"mount_pick_target";
                    click(button);flush();
                    const bool cleared=probe->preview.isEmpty();
                    key(view,Qt::Key_Escape);flush();
                    const bool restored=probe->preview==pose;
                    click(button);flush();tap(origin?seat:screen(goal));
                    workflowCase(name+(origin?"-repick-device":"-repick-target"),cleared&&restored&&paired()&&near(probe->destination,goal));
                }
                if(k==2){
                    // Keep the two picks while changing projection and scope.
                    auto* directions=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("object_projection"));
                    auto* scopes=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("object_scope"));
                    for(int i:{1,2,3}){
                        directions->option(i)->click();settle(140);
                        measure(name+"-projection-"+QString::number(i)+"-pan",Qt::RightButton,{300.,100.});
                    }
                    directions->option(0)->click();scopes->option(2)->click();settle(200);
                    workflowCase(name+"-whole-ship",paired()&&view->property("objectOrbitScope").toInt()==2);
                    check(name+"-ship");
                    scopes->option(1)->click();settle(180);
                    workflowCase(name+"-nearby",paired()&&view->property("objectOrbitScope").toInt()==1);
                }
            }
            layers_->onMountProbe=forwardProbe;
            view->onMountPick=forwardHit;
            workflowCase("paired-preview-only",!session_.modified());
            finishWorkflow();return;
        }
        const auto objectUnits=[this](const char* symbol){
            auto pref=qApp->property("freeship.preferences").toJsonObject();
            pref["metric_modeling_length"]=symbol;
            qApp->setProperty("freeship.preferences",pref);
            refreshModelingLengthUnit();
        };
        if(property("verify_layer_ui_only").toBool()&&QFileInfo::exists(workflowOutput_+"/../general-probe.json")){
            const auto saved=m->arrangement["general"].toObject();
            auto openDesign=[&](bool sheets=false){
                QDialog* dialog=nullptr;
                if(sheets){
                    auto* op=action("general_design");
                    if(!op)throw std::runtime_error("General arrangement unavailable");
                    op->trigger();dialog=findChild<QDialog*>("GeneralSheets");
                }else{
                    editSections();dialog=sections_;
                    auto* tabs=dialog->findChild<QTabWidget*>("SectionKinds");
                    if(!tabs||tabs->count()!=5)throw std::runtime_error("Missing frame tab");
                    tabs->setCurrentIndex(4);
                }
                if(!dialog)throw std::runtime_error("Missing general arrangement window");
                QElapsedTimer timer;timer.start();
                while(!dialog->property("ga_ready").toBool()&&timer.elapsed()<9000){
                    QEventLoop loop;QTimer::singleShot(40,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
                }
                if(!dialog->property("ga_ready").toBool())throw std::runtime_error(dialog->property("ga_error").toString().toStdString());
                return dialog;
            };
            auto table=[](QDialog* d,QString key){
                auto* t=d->findChild<QTableWidget*>("ga_"+key);
                if(!t)throw std::runtime_error("Missing general arrangement table");
                return t;
            };
            switch(stage){
            case 0:{
                auto* d=openDesign();
                workflowCase("general-nonmodal",!d->isModal());
                auto* tabs=d->findChild<QTabWidget*>();
                auto add=[&](QString key){
                    auto* button=d->findChild<QToolButton*>("ga_add_"+key);
                    if(!button||!button->isEnabled())throw std::runtime_error("Missing add control");
                    button->click();
                };
                auto edit=[&](QString key,int row,int col,QString text){
                    auto* item=table(d,key)->item(row,col);
                    if(!item||!(item->flags()&Qt::ItemIsEditable))throw std::runtime_error("Non-editable cell");
                    item->setData(Qt::EditRole,text);
                };
                const bool canoe=QFileInfo::exists(workflowOutput_+"/../canoe.fbm");
                tabs->setCurrentIndex(4);
                add("frames");
                if(canoe){edit("frames",0,1,"20");edit("frames",0,2,"235");}
                else{edit("frames",0,2,"500");add("frames");edit("frames",1,1,"25");edit("frames",1,2,"1000");}
                return;
            }
            case 1:{
                auto* d=openDesign();
                auto* tabs=d->findChild<QTabWidget*>("SectionKinds");
                if(!QFileInfo::exists(workflowOutput_+"/../canoe.fbm")){
                    auto* positions=table(d,"positions");
                    workflowCase("variable-spacing",positions->rowCount()==26&&positions->item(10,1)->data(Qt::EditRole).toDouble()==5000&&
                        positions->item(25,1)->data(Qt::EditRole).toDouble()==20000);
                }
                auto* origin=qobject_cast<QLineEdit*>(table(d,"positions")->cellWidget(0,1));
                workflowCase("frame-model",origin&&origin->findChild<QWidget*>("studio_numeric_pencil")&&origin->findChild<QWidget*>("studio_numeric_pencil")->isVisible()&&
                    !d->findChild<QWidget*>("ga_apply")&&!d->findChild<QWidget*>("ga_origin")&&!d->findChild<QWidget*>("ga_lookup")&&
                    d->findChild<QWidget*>("frame_view")->isVisible()&&!d->findChild<QWidget*>("ga_pdf")&&!d->findChild<QWidget*>("ga_layers")&&
                    !d->findChild<QWidget*>("ga_decks"));
                d->resize(970,720);d->grab().save(workflowOutput_+"/frames.png");
                d->resize(620,510);d->grab().save(workflowOutput_+"/frames-narrow.png");
                tabs->setCurrentIndex(0);
                workflowCase("frame-section-separation",d->findChild<QWidget*>("SectionDefinitions")->isVisible()&&
                    !d->findChild<QWidget*>("frame_view")->isVisible());
                tabs->setCurrentIndex(4);
                auto* input=qobject_cast<QLineEdit*>(table(d,"positions")->cellWidget(0,1));
                if(!input)throw std::runtime_error("Missing editable frame zero");
                workflowArtifacts_["originalFrameOrigin"]=saved["origin"];
                input->setText("125.500");input->setModified(true);
                workflowStage_=850;
                input->editingFinished();tabs->setCurrentIndex(0);return;
            }
            case 850:{
                auto* d=openDesign();
                auto* positions=table(d,"positions");
                workflowCase("frame-zero-live",std::abs(saved["origin"].toDouble()-.1255)<1.e-9&&
                    std::abs(positions->item(1,1)->data(Qt::EditRole).toDouble()-125.5-saved["frames"].toArray().first().toObject()["pitch"].toDouble()*1000)<1.e-6);
                session_.undo();return;
            }
            case 851:
                workflowCase("frame-zero-undo",saved["origin"]==workflowArtifacts_["originalFrameOrigin"]);
                workflowStage_=2;
                workflowArtifacts_["settings"]=saved;
                if(QFileInfo::exists(workflowOutput_+"/../canoe.fbm")){workflowStage_=3;session_.save(workflowOutput_+"/settings.fbm");return;}
                workflowCase("design-applied",saved["frames"].toArray().size()==2);session_.undo();return;
            case 2:workflowCase("design-undo",saved.isEmpty()&&m->arrangement["parts"].toObject().size()==1);session_.redo();return;
            case 3:{
                workflowCase("design-redo",saved==workflowArtifacts_["settings"].toObject());
                auto g=saved;
                if(sections_)sections_->close();
                const bool canoe=QFileInfo::exists(workflowOutput_+"/../canoe.fbm");
                const auto frames=fs::ga::frameList(g);
                std::atomic_bool stop=false;
                auto build=[&]{return fs::ga::build(*m,g,stop,canoe?.85:10.);};
                auto entries=[&]{
                    QJsonArray list;
                    auto plan=build();
                    for(const auto& room:plan->rooms)
                        list.append(QJsonArray{room.number,room.name,room.use,room.open,room.start*1000,room.end*1000,room.volume,
                            room.center.x*1000,room.center.y*1000,room.center.z*1000,room.equipment.join(", ")});
                    return list;
                };
                auto cellVolume=[&]{
                    const auto plan=build();
                    double volume=0;
                    for(const auto& strip:plan->strips)for(const auto& band:strip.spaces)
                        for(const auto& poly:band.section.toFillPolygons()){
                            double sum=0;
                            for(int i=1;i<poly.size();++i)
                                sum+=poly[i-1].x()*poly[i].y()-poly[i].x()*poly[i-1].y();
                            volume+=std::abs(sum)*.5*(strip.b-strip.a);
                        }
                    return volume;
                };
                workflowArtifacts_["initial"]=entries();
                workflowArtifacts_["hullVolume"]=cellVolume();
                workflowCase("no-whole-hull-room",entries().isEmpty()&&cellVolume()>0);
                auto displayCheck=[&](QString key,std::shared_ptr<fs::ga::Design> plan){
                    const auto scene=fs::ga::interior(*m,plan,stop);
                    const auto& full=scene->faces;
                    const auto& mesh=scene->displayFaces;
                    const auto id=plan->decks.first().id;
                    int original=0,reduced=0,input=0,output=0;
                    double maxError=0;
                    for(const auto& face:mesh)if(face.id==id){++reduced;output+=face.vertices.size();}
                    for(const auto& face:full)if(face.id==id){
                        ++original;input+=face.vertices.size();
                        const int n=face.vertices.size()/2;
                        for(int k=0;k<2*n;++k){
                            const auto& p=face.vertices[k];
                            const double u=double(k<n?k:2*n-1-k)/(n-1);
                            double best=1.e10;
                            for(const auto& panel:mesh)if(panel.id==id){
                                const auto& v=panel.vertices;
                                if(p.x<v.first().x||p.x>v.last().x)continue;
                                const auto t=(p.x-v.first().x)/(v.last().x-v.first().x);
                                auto sample=[&](int j){
                                    const auto& a=v[j];const auto& b=v[v.size()-1-j];
                                    return QPointF(a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t);
                                };
                                const double col=u*(v.size()/2-1);
                                const int j=std::min(int(col),int(v.size()/2)-2);
                                const auto pos=sample(j)+(sample(j+1)-sample(j))*(col-j);
                                best=std::min(best,QLineF(pos,QPointF(p.y,p.z)).length());
                            }
                            maxError=std::max(maxError,best);
                        }
                    }
                    // Time the same projected polygon pass on an offscreen canvas.
                    // No hull reconstruction or desktop refresh is included.
                    auto paint=[&](const QVector<fs::ga::Surface>& faces){
                        QImage buffer(900,480,QImage::Format_RGB32);buffer.fill(Qt::white);
                        QPainter painter(&buffer);painter.setRenderHint(QPainter::Antialiasing);
                        painter.setPen(QPen(Qt::darkCyan,1.3));painter.setBrush(QColor(44,159,158,92));
                        const double scale=740./(plan->hi-plan->lo);
                        QPolygonF poly;
                        QVector<double> samples;
                        for(int run=0;run<13;++run){
                            QElapsedTimer timer;timer.start();
                            for(const auto& face:faces)if(face.id==id){
                                poly.clear();
                                for(const auto& v:face.vertices)poly<<QPointF(65+run+scale*(v.x-plan->lo+.22*v.y),
                                    240+scale*(v.y*.65-(v.z-plan->decks.first().z)*.7));
                                painter.drawPolygon(poly);
                            }
                            if(run)samples.append(timer.nsecsElapsed()/1.e6);
                        }
                        std::sort(samples.begin(),samples.end());return samples[samples.size()/2];
                    };
                    workflowArtifacts_[key]=QJsonObject{{"originalFaces",original},{"displayFaces",reduced},
                        {"originalCorners",input},{"displayCorners",output},{"maxErrorMm",1000*maxError},
                        {"originalPaintMs",paint(full)},{"displayPaintMs",paint(mesh)}};
                    workflowCase(key,original>0&&reduced>0&&output<input&&maxError<=fs::ga::deckDisplayTolerance+1.e-10&&
                        (key!="flat-deck"||(reduced==1&&output==4)));
                };
                auto member=[](QString name){return QJsonObject{{"id",QUuid::createUuid().toString(QUuid::WithoutBraces)},
                    {"name",name},{"material",""},{"thickness",0},{"density",0}};};
                auto deck=member(canoe?"局部平台":"Deck A");deck["kind"]=canoe?"platform":"deck";
                deck["offset"]=0;deck["width"]=0;deck["rise"]=0;deck["crown"]=0;
                auto at=[&](QJsonObject& row,QString key,QString ref){
                    row[key+"_fr"]=ref;row[key]=fs::ga::resolveFrame(frames,ref);
                };
                if(canoe){
                    auto sweep=deck;
                    sweep["x0"]=0.;sweep["z"]=.272639;
                    auto trial=g;
                    bool spans=true;
                    for(double end:{1.,1.5,2.,2.3,2.5,3.,3.525,3.6,4.,4.5,4.7,8.500786}){
                        sweep["x1"]=end;trial["decks"]=QJsonArray{sweep};
                        auto result=fs::ga::build(*m,trial,stop,.85);
                        spans&=result&&result->decks.first().area>0;
                    }
                    workflowCase("canoe-platform-end-sweep",spans);
                    auto hull=fs::ga::build(*m,trial,stop,.85);
                    auto elevated=hull->decks.first();
                    elevated.z=.18;
                    const auto live=fs::ga::previewDeck(*m,*hull,elevated);
                    sweep["z"]=elevated.z;trial["decks"]=QJsonArray{sweep};
                    const auto exact=fs::ga::interior(*m,fs::ga::build(*m,trial,stop,.85),stop);
                    bool clipped=!live->displayFaces.isEmpty()&&live->displayFaces.size()==exact->displayFaces.size();
                    for(int i=0;clipped&&i<live->displayFaces.size();++i){
                        const auto& l=live->displayFaces[i].vertices;
                        const auto& r=exact->displayFaces[i].vertices;
                        clipped=l.size()==r.size();
                        for(int k=0;clipped&&k<l.size();++k)
                            clipped=l[k].x==r[k].x&&l[k].y==r[k].y&&l[k].z==r[k].z;
                    }
                    workflowCase("canoe-plate-preview-follows-hull",clipped);
                    auto arch=sweep;arch["crown"]=.4;trial["decks"]=QJsonArray{arch};
                    auto crowned=fs::ga::build(*m,trial,stop,.85);
                    int overRim=0;
                    for(const auto& strip:crowned->strips){
                        const auto line=strip.decks.value(0);
                        if(strip.open&&!line.empty()&&line[line.size()/2].y()>std::max(strip.hull.first().y(),strip.hull.last().y()))++overRim;
                    }
                    workflowCase("canoe-crown-above-rim",overRim>10);
                    elevated.crown=.4;
                    const auto lifted=fs::ga::previewDeck(*m,*hull,elevated);
                    const auto committed=fs::ga::interior(*m,crowned,stop);
                    bool same=!lifted->displayFaces.empty()&&lifted->displayFaces.size()==committed->displayFaces.size();
                    for(int i=0;same&&i<lifted->displayFaces.size();++i){
                        const auto& l=lifted->displayFaces[i].vertices;
                        const auto& r=committed->displayFaces[i].vertices;
                        same=l.size()==r.size();
                        for(int k=0;same&&k<l.size();++k)
                            same=l[k].x==r[k].x&&l[k].y==r[k].y&&l[k].z==r[k].z;
                    }
                    workflowCase("canoe-crown-preview",same);
                    workflowCase("canoe-live-area",std::abs(lifted->design->decks.first().area-crowned->decks.first().area)<1.e-9);
                    for(bool transverse:{true,false}){
                        const QString kind=transverse?"transverse":"longitudinal";
                        auto spec=member("Wall");
                        spec["thickness"]=.004;spec["density"]=2700;
                        auto config=g;
                        bool follows=true;
                        for(double at:transverse?QList<double>{1.2,2.35,3.45}:QList<double>{-.15,0.,.22}){
                            spec["at"]=at;config[kind]=QJsonArray{spec};
                            const auto full=fs::ga::build(*m,config,stop,.85);
                            const auto& exact=transverse?full->transverse.first():full->longitudinal.first();
                            const auto moving=fs::ga::previewWall(*m,config,*hull,exact,transverse);
                            const auto current=moving->panels.value(exact.id);
                            follows&=!moving->displayFaces.empty()&&std::abs(current.area-exact.area)<1.e-8&&
                                std::abs(current.kilograms()-exact.kilograms())<1.e-7&&
                                std::abs(current.center.x-exact.center.x)+std::abs(current.center.y-exact.center.y)+
                                std::abs(current.center.z-exact.center.z)<1.e-7;
                        }
                        workflowCase("canoe-live-"+kind,follows);
                    }
                    g["title"]="A01";at(deck,"x0","FR 2");at(deck,"x1","FR 5 + 25");
                    deck["z"]=.18;deck["crown"]=.016;deck["rise"]=.01;g["decks"]=QJsonArray{deck};
                    auto aft=member("后舱壁"),fore=member("前舱壁");at(aft,"at","FR 5 + 25");at(fore,"at","FR 15");
                    g["transverse"]=QJsonArray{aft,fore};
                    workflowArtifacts_["canoe_split"]=entries();
                    workflowArtifacts_["platform_area"]=build()->decks.first().area;
                    auto original=build();
                    displayCheck("canoe-camber",original);
                    auto edge=deck;edge["width"]=.06;edge["inset"]=.005;
                    for(auto side:{"port","starboard"}){
                        edge["side"]=side;g["decks"]=QJsonArray{edge};
                        auto follow=build();
                        displayCheck(QString("canoe-")+side,follow);
                        bool correct=true;int count=0;
                        for(int k=0;k<original->strips.size();++k){
                            auto ref=original->strips[k].decks.value(0),line=follow->strips[k].decks.value(0);
                            if(ref.isEmpty()||ref.last().x()-ref.first().x()<.065)continue;
                            ++count;
                            correct&=line.size()>2&&std::abs(line[line.size()/2].y()-line.first().y()-.016)<1.e-8&&
                                std::abs(line.first().y()-line.last().y())<1.e-8&&std::abs(line.last().x()-line.first().x()-.06)<1.e-7&&
                                std::abs((QString(side)=="port"?ref.last().x()-line.last().x():line.first().x()-ref.first().x())-.005)<1.e-7;
                        }
                        workflowCase(QString("curved-")+side,correct&&count>10);
                    }
                    g["decks"]=QJsonArray{deck};
                }else{
                    g["title"]="20 m";deck["x0"]=0;deck["x1"]=12;deck["z"]=4;deck["material"]="Steel";
                    deck["thickness"]=.005;deck["density"]=7850;g["decks"]=QJsonArray{deck};
                    workflowArtifacts_["platform"]=entries();
                    workflowArtifacts_["platformVolume"]=cellVolume();
                    deck["x1"]=20;deck["width"]=2;g["decks"]=QJsonArray{deck};
                    workflowCase("walk-around-edge",entries().isEmpty()&&std::abs(build()->decks.first().area-40)<.001);
                    auto offset=deck;offset["offset"]=2.5;
                    for(const double height:{.25,-.25}){
                        offset["crown"]=height;g["decks"]=QJsonArray{offset};
                        const auto planOffset=build();
                        const auto line=planOffset->deckSpanAt(offset["id"].toString(),10.);
                        workflowCase(height>0?"offset-crown":"offset-sag",line.size()>2&&
                            std::abs(line[line.size()/2].x()-2.25)<1.e-7&&
                            std::abs(line[line.size()/2].y()-4.-height)<1.e-7&&
                            std::abs(line.first().y()-4.)<1.e-7&&std::abs(line.last().y()-4.)<1.e-7);
                    }
                    offset["crown"]=-5.;g["decks"]=QJsonArray{offset};
                    bool rejected=false;
                    try{build();}catch(const std::invalid_argument&){rejected=true;}
                    workflowCase("physical-bottom-limit",rejected);
                    auto edge=deck;edge["side"]="port";edge["inset"]=.25;
                    g["decks"]=QJsonArray{edge};
                    auto planEdge=build();auto part=planEdge->decks.first();
                    workflowCase("side-area-mass",planEdge->rooms.isEmpty()&&std::abs(part.kilograms()-1570)<.001&&std::abs(part.gravity().y-1.75)<.00001);
                    edge["manualKg"]=42.5;edge["cgX"]=8;edge["cgY"]=1;edge["cgZ"]=4.1;
                    g["decks"]=QJsonArray{edge};part=build()->decks.first();
                    workflowCase("side-override",part.kilograms()==42.5&&part.gravity().x==8&&part.gravity().y==1&&part.gravity().z==4.1&&std::abs(part.area-40)<.001);
                    deck["width"]=0;g["decks"]=QJsonArray{deck};
                    workflowArtifacts_["deck"]=entries();
                    displayCheck("flat-deck",build());
                    {
                        auto split=build();
                        const int gap=split->strips.size()/2;
                        split->strips[gap].decks.clear();
                        const auto mesh=fs::ga::interior(*m,split,stop);
                        workflowCase("preserve-deck-gap",mesh->displayFaces.size()==2&&
                            mesh->displayFaces.first().vertices.last().x==split->strips[gap].a&&
                            mesh->displayFaces.last().vertices.first().x==split->strips[gap].b);
                    }
                    auto first=build()->decks.first();
                    workflowArtifacts_["area"]=first.area;workflowArtifacts_["weight"]=first.area*first.thickness*first.density;
                    auto cross=member("横舱壁 1"),longitudinal=member("纵舱壁 1");
                    at(cross,"at","FR 13");longitudinal["at"]=0;
                    g["transverse"]=QJsonArray{cross};g["longitudinal"]=QJsonArray{longitudinal};
                    auto plan=build();
                    workflowArtifacts_["cross"]=plan->transverse.first().area;workflowArtifacts_["long"]=plan->longitudinal.first().area;
                }
                auto plan=build();QJsonObject tags;
                if(canoe){
                    QStringList labels{"后舱","乘坐区","前舱"};
                    for(int i=0;i<plan->rooms.size();++i)tags[plan->rooms[i].key]=QJsonObject{{"name",labels.value(i)},{"use",""}};
                }else tags[plan->rooms.first().key]=QJsonObject{{"name","Store"},{"use","Tools"}};
                g["rooms"]=tags;
                if(!canoe)workflowArtifacts_["split"]=entries();
                auto layout=m->arrangement;layout["general"]=g;
                if(!session_.updateProject({{"arrangement",layout}}))throw std::runtime_error("Fixture update failed");
                return;
            }
            case 4:{
                workflowArtifacts_["applied"]=saved;
                auto* d=openDesign(true);
                auto* pages=d->findChild<QTabWidget*>();
                workflowCase("sheets-only",pages->count()==3&&!d->findChild<QWidget*>("ga_frames")&&!d->findChild<QWidget*>("ga_layers")&&
                    !d->findChild<QPushButton*>("ga_apply")&&d->property("ga_ready").toBool());
                const bool canoe=QFileInfo::exists(workflowOutput_+"/../canoe.fbm");
                d->findChild<QDoubleSpinBox*>("ga_section")->setValue(canoe?850:10000);
                d->findChild<QCheckBox*>("ga_cut")->setChecked(true);
                openDesign(true);
                d->grab().save(workflowOutput_+"/sheets.png");pages->setCurrentIndex(2);d->grab().save(workflowOutput_+"/options.png");
                auto* fit=d->findChild<QToolButton*>("PdfFitSinglePage");
                auto* computed=d->findChild<QLineEdit*>("ga_scaleComputedRatio");
                if(!fit||!computed)throw std::runtime_error("Missing drawing scale");
                const auto ratioText=computed->text();
                const auto ratioSize=computed->parentWidget()->size();
                QMouseEvent click(QEvent::MouseButtonPress,QPointF(5,5),computed->mapToGlobal(QPoint(5,5)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(computed,&click);
                int marked=0;
                for(auto* pen:computed->parentWidget()->findChildren<QWidget*>("studio_numeric_pencil"))
                    if(pen->isVisibleTo(computed->parentWidget()))++marked;
                workflowCase("pdf-pencil-manual",marked==2&&!fit->isChecked()&&computed->parentWidget()->size()==ratioSize);
                d->grab().save(workflowOutput_+"/options-manual.png");
                fit->click();
                workflowCase("pdf-pencil-fit",computed->isVisibleTo(d)&&computed->text()==ratioText&&
                    !computed->findChild<QWidget*>("studio_numeric_pencil"));
                for(auto ext:{QString("pdf"),QString("dxf")}){
                    auto* button=d->findChild<QPushButton*>("ga_"+ext);
                    if(!button||!button->isEnabled())throw std::runtime_error("Disabled export");
                    button->click();
                    auto* picker=d->findChild<QFileDialog*>("ga_output_path");
                    if(!picker)throw std::runtime_error("Missing file dialog");
                    picker->setObjectName("exporting");picker->selectFile(workflowOutput_+"/GA."+ext);
                    QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                }
                d->close();session_.save(workflowOutput_+"/GA.fbm");return;
            }
            case 5:session_.load(workflowOutput_+"/GA.fbm");return;
            case 6:{
                std::atomic_bool stop=false;
                const auto plan=fs::ga::build(*m,saved,stop,saved["origin"].toDouble());
                if(QFileInfo::exists(workflowOutput_+"/../canoe.fbm")){
                    workflowCase("canoe-reopen",saved==workflowArtifacts_["applied"].toObject()&&plan->rooms.size()==3&&
                        saved["transverse"].toArray().first().toObject()["at_fr"]=="FR 5 + 25");
                    auto layout=m->arrangement,onlyPlate=saved;
                    onlyPlate["transverse"]=QJsonArray{};
                    layout["general"]=onlyPlate;
                    workflowStage_=11;
                    if(!session_.updateProject({{"arrangement",layout}}))throw std::runtime_error("Cannot remove bulkheads");
                    return;
                }
                workflowCase("reopen-rooms",saved==workflowArtifacts_["applied"].toObject()&&plan->rooms.size()==8&&
                    plan->rooms.first().name=="Store"&&plan->rooms.first().use=="Tools"&&plan->equipment.size()==1);
                openLayers();
                const auto chosen=saved["layers"].toArray();
                if(chosen.isEmpty())throw std::runtime_error("Missing hull boundary");
                for(const auto& layer:m->layers)if(layer.fileLayerNumber&&*layer.fileLayerNumber==chosen.first().toInt()){
                    layers_->setSelectedLayerId(layer.id);break;
                }
                auto* hull=qobject_cast<QCheckBox*>(layers_->fieldEditor("hull_boundary"));
                if(!hull||!hull->isEnabled()||!hull->isChecked())throw std::runtime_error("Missing hull switch");
                layerDialog_->resize(960,660);layerDialog_->grab().save(workflowOutput_+"/boundary.png");
                layerDialog_->resize(670,540);layerDialog_->grab().save(workflowOutput_+"/boundary-narrow.png");
                hull->click();return;
            }
            case 7:{
                auto expected=workflowArtifacts_["applied"].toObject();
                auto chosen=expected["layers"].toArray();chosen.removeAt(0);
                expected["layers"]=chosen;expected["explicit_layers"]=true;
                workflowCase("boundary-preserves-design",saved==expected&&
                    !qobject_cast<QCheckBox*>(layers_->fieldEditor("hull_boundary"))->isChecked());
                layerDialog_->close();workflowStage_=10;session_.undo();return;
            }
            case 10:{
                workflowCase("boundary-undo",saved==workflowArtifacts_["applied"].toObject());
                workflowStage_=8;openDesign(true)->findChild<QPushButton*>("ga_remove_design")->click();return;
            }
            case 8:workflowCase("remove-keeps-equipment",saved.isEmpty()&&m->arrangement["parts"].toObject().size()==1);session_.undo();return;
            case 11:case 12:case 13:case 14:case 15:case 16:{
                if(stage==15){session_.load(workflowOutput_+"/unpartitioned.fbm");return;}
                const bool platform=stage==11||stage==13;
                if(stage==11){openLayers();layers_->setObjectPage(true);}
                auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                if(!tree)throw std::runtime_error("Object tree unavailable");
                auto* sheets=openDesign(true);
                auto* contents=table(sheets,"views");
                bool hidden=sheets->findChild<QCheckBox*>("ga_labels")->isHidden();
                for(int i=0;i<contents->rowCount();++i)if(contents->item(i,0)->data(Qt::UserRole)=="rooms")hidden=false;
                sheets->close();
                std::atomic_bool stop=false;
                const auto plan=fs::ga::build(*m,saved,stop,.85);
                bool clear=plan->rooms.isEmpty()&&plan->decks.size()==(platform?1:0)&&plan->equipment.size()==2;
                for(const auto& device:plan->equipment)clear&=device.room<0;
                for(const auto& strip:plan->strips)for(const auto& band:strip.spaces)clear&=band.room<0;
                for(const auto& band:plan->section.spaces)clear&=band.room<0;
                QToolButton* remove=nullptr;
                for(QTreeWidgetItemIterator it(tree);*it;++it){
                    if((*it)->text(3)==uiText("舱室"))clear=false;
                    if(platform&&(*it)->data(0,Qt::UserRole)==plan->decks.first().id)
                        remove=qobject_cast<QToolButton*>(tree->itemWidget(*it,1));
                }
                workflowCase(stage==11?"platform-alone":stage==12?"delete-last-platform":
                    stage==13?"undo-platform-deletion":stage==14?"redo-platform-deletion":"bare-hull-reopen",
                    clear&&hidden&&(!platform||remove));
                if(stage==11){
                    if(!remove)throw std::runtime_error("Missing platform delete");
                    remove->click();
                    if(!session_.busy())throw std::runtime_error("Platform deletion rejected");
                }else if(stage==12)session_.undo();
                else if(stage==13)session_.redo();
                else if(stage==14)session_.save(workflowOutput_+"/unpartitioned.fbm");
                else finishWorkflow();
                return;
            }
            case 9:workflowCase("undo-removal",saved==workflowArtifacts_["applied"].toObject());finishWorkflow();return;
            }
        }
        if(stage>=100&&stage<=132){
            auto observed=workflowArtifacts_["history_toolbar"].toObject();
            const auto layerId=fs::EntityId(observed["redo_first_layer"].toDouble());
            auto* name=layers_->fieldEditor("alpha_blend");
            if(stage>100){
                const bool redone=(stage-100)%2==0;
                if(!session_.busy()&&layerProperties_->isEnabled()&&name->isEnabled()&&
                   (m->layers.front().id==layerId)==redone)
                    observed["completed"]=observed["completed"].toInt()+1;
            }
            if(stage==132){
                workflowCase("history-shortcuts-apply-32-revisions-and-restore-layer-editing",observed["completed"].toInt()==32);
                workflowCase("layer-properties-opens-readonly-during-history",observed["read_only_opens"].toInt()==32);
                workflowStage_=6;workflowArtifacts_["history_toolbar"]=observed;
                session_.save(workflowOutput_+"/layers.fbm");return;
            }
            auto* view=views_[0];QApplication::setActiveWindow(this);view->setFocus();
            const auto modifiers=(stage%2)?Qt::ControlModifier|Qt::ShiftModifier:Qt::ControlModifier;
            QKeyEvent press(QEvent::KeyPress,Qt::Key_Z,modifiers),release(QEvent::KeyRelease,Qt::Key_Z,modifiers);
            QApplication::sendEvent(view,&press);QApplication::sendEvent(view,&release);
            for(const auto key:{Qt::Key_Shift,Qt::Key_Control}){
                QKeyEvent up(QEvent::KeyRelease,key,Qt::NoModifier);QApplication::sendEvent(view,&up);
            }
            if(!session_.busy())throw std::runtime_error("History shortcut did not start a revision");
            if(layerProperties_->isEnabled())layerProperties_->trigger();
            if(layerDialog_->isVisible()&&!name->isEnabled())observed["read_only_opens"]=observed["read_only_opens"].toInt()+1;
            layerDialog_->close();workflowArtifacts_["history_toolbar"]=observed;return;
        }
        const auto dragRow=[](QAbstractItemView* view,QPoint from,QPoint to,bool cancel=false){
            auto* viewport=view->viewport();
            auto send=[&](QEvent::Type type,QPoint pos){
                QMouseEvent event(type,pos,viewport->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(viewport,&event);
            };
            send(QEvent::MouseButtonPress,from);send(QEvent::MouseMove,to);
            if(cancel){
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(view,&escape);
            }
            send(QEvent::MouseButtonRelease,to);
        };
        auto openObjectMenu=[&]{
            auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
            auto* footer=tree->topLevelItem(tree->topLevelItemCount()-1);
            auto* cell=tree->itemWidget(footer,0);
            auto* add=cell?cell->findChild<QToolButton*>("object_add_item"):nullptr;
            if(!add||!cell->findChild<QToolButton*>("object_add"))throw std::runtime_error("Missing object creation buttons");
            add->click();
            QMenu* menu=nullptr;
            for(auto* popup:tree->findChildren<QMenu*>("object_create_menu"))if(popup->isVisible())menu=popup;
            if(add->isCheckable()||!menu)throw std::runtime_error("Missing object popup");
            int count=0;QMenu* equipment=nullptr;
            for(auto* action:menu->actions()){
                if(!action->isSeparator())++count;
                if(action->menu())equipment=action->menu();
            }
            auto* platform=menu->findChild<QAction*>("add_object_platform");
            if(count!=4||equipment||!menu->findChild<QAction*>("object_library")||
               !platform||platform->text()!=uiText("平台")||menu->findChild<QAction*>("add_object_decks")||
               !menu->findChild<QAction*>("add_object_transverse")||!menu->findChild<QAction*>("add_object_longitudinal"))
                throw std::runtime_error("Expected one platform command, both bulkheads and the equipment library");
            return menu;
        };
        auto chooseObject=[&](const char* key){
            auto* menu=openObjectMenu();
            auto* action=menu->findChild<QAction*>(key);
            if(!action)throw std::runtime_error("Missing object action");
            if(QString(key)=="object_library")menu->grab().save(workflowOutput_+"/object-menu.png");
            menu->close();
            action->trigger();
        };
        auto openPalette=[&]{
            if(layers_->findChild<QTableWidget*>("library_items")->isVisible())return;
            chooseObject("object_library");
            if(!layers_->findChild<QTableWidget*>("library_items")->isVisible())throw std::runtime_error("Object picker did not open");
        };
        auto placeTemplate=[&]{
            openPalette();
            auto* table=layers_->findChild<QTableWidget*>("library_items");
            if(!table||table->currentRow()<0||table->isRowHidden(table->currentRow()))throw std::runtime_error("No template");
            table->cellDoubleClicked(table->currentRow(),0);
            if(!session_.busy())throw std::runtime_error("Template placement failed");
        };
        auto dragObject=[&](QWidget* source,QPoint from,QTreeWidget* tree,QPoint target){
            const auto to=source->mapFromGlobal(tree->viewport()->mapToGlobal(target));
            for(auto type:{QEvent::MouseButtonPress,QEvent::MouseMove,QEvent::MouseButtonRelease}){
                const auto pos=type==QEvent::MouseButtonPress?from:to;
                QMouseEvent e(type,pos,source->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(source,&e);
                if(type==QEvent::MouseMove&&!layerDialog_->findChild<QLabel*>("object_drag_preview"))
                    throw std::runtime_error("Missing drag preview");
            }
            if(!session_.busy())throw std::runtime_error("Object drop rejected");
        };
        auto addGroup=[&]{
            auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
            auto* footer=tree->topLevelItem(tree->topLevelItemCount()-1);
            auto* cell=footer?tree->itemWidget(footer,0):nullptr;
            auto* plus=cell?cell->findChild<QToolButton*>("object_add"):nullptr;
            if(!plus||!plus->isVisible()||!plus->isEnabled())throw std::runtime_error("Missing object footer");
            tree->scrollToItem(footer);plus->click();
            if(QApplication::activePopupWidget())throw std::runtime_error("Group creation opened a menu");
            if(!session_.busy())throw std::runtime_error("Object creation rejected");
        };
        if(property("verify_layer_ui_only").toBool()&&QFileInfo::exists(workflowOutput_+"/../objects.json")){
            const auto a=m->arrangement,parts=a.value("parts").toObject(),groups=a.value("groups").toObject();
            const QString original=workflowArtifacts_["legacy"].toString(),parent=workflowArtifacts_["parent"].toString();
            if(!stage){objectUnits("mm");openLayers();layerDialog_->showNormal();layerDialog_->resize(1120,760);}
            auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
            if(!tree)throw std::runtime_error("Missing object management");
            layers_->setObjectPage(true);
            auto click=[&](QString id){
                auto* b=layers_->findChild<QAbstractButton*>(id);
                if(!b||!b->isEnabled()||!b->isVisible())throw std::runtime_error(("Unavailable "+id).toStdString());
                b->click();
                if(!session_.busy())throw std::runtime_error(("Rejected "+id+" "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());
            };
            auto row=[&](QString key){
                for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->data(0,Qt::UserRole).toString()==key)return *it;
                throw std::runtime_error(("Missing row "+key).toStdString());
            };
            auto spaces=[&]{
                QElapsedTimer watch;watch.start();
                while(watch.elapsed()<6000){
                    int n=0;for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->text(3)==uiText("舱室"))++n;
                    if(n==8)return true;
                    QEventLoop loop;QTimer::singleShot(50,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
                }
                return false;
            };
            auto pick=[&](QString id){tree->setCurrentItem(row(id),0,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);};
            const auto plate=a["general"].toObject()["decks"].toArray().first().toObject();
            switch(stage){
            case 0:{
                workflowArtifacts_["legacy"]=parts.keys().first();
                auto* src=row(parts.keys().first());
                auto layers=*m;
                layers.layers[0].name="机舱";layers.layers[0].defaultNameNumber.reset();
                auto saved=fs::objects::organized(layers,a);
                const auto folder=fs::objects::legacy(0);
                auto prior=saved["groups"].toObject();
                workflowCase("legacy-group",prior.value(folder).toObject()["name"]=="机舱"&&saved["parts"].toObject().begin().value().toObject()["group"]==folder);
                auto generated=prior.value(folder).toObject();generated["name"]="图层 0";prior[folder]=generated;
                const auto own=fs::objects::uid();
                prior[own]=QJsonObject{{"name","图层 0"},{"parent",folder}};
                saved["groups"]=prior;
                const auto flat=fs::objects::organized(*m,saved);
                workflowCase("legacy-cleanup",flat["groups"].toObject().size()==1&&flat["groups"].toObject().contains(own)&&
                    !flat["groups"].toObject().value(own).toObject().contains("parent")&&!flat["parts"].toObject().begin().value().toObject().contains("group"));
                workflowCase("legacy-projection",groups.isEmpty()&&!src->parent()&&parts.begin().value().toObject().contains("layer"));
                tree->clearSelection();placeTemplate();return;
            }
            case 1:{
                auto ids=parts.keys();ids.removeAll(original);
                workflowCase("unassigned",ids.size()==1&&!parts.value(ids.first()).toObject().contains("layer")&&!parts.value(ids.first()).toObject().contains("group"));
                workflowCase("legacy-default-ungrouped",groups.isEmpty()&&!parts.value(original).toObject().contains("group")&&!parts.value(original).toObject().contains("layer"));
                workflowArtifacts_["free"]=ids.value(0);
                tree->clearSelection();workflowStage_=15;addGroup();return;
            }
            case 15:{
                const auto id=groups.keys().first();
                workflowArtifacts_["parent"]=id;
                row(id)->setText(0,"船上布置");return;
            }
            case 16:{
                workflowCase("named-folder",groups.value(parent).toObject()["name"]=="船上布置");
                pick(parent);
                workflowCase("group-summary-without-edit-fields",layers_->findChild<QLabel*>("object_summary")->isVisible()&&
                    layers_->findChild<QLabel*>("object_summary")->text().contains("0.000 kg")&&
                    !layers_->findChild<QTableWidget*>("object_fields")->isVisible());
                workflowStage_=17;placeTemplate();return;
            }
            case 17:{
                auto ids=parts.keys();ids.removeAll(original);ids.removeAll(workflowArtifacts_["free"].toString());
                workflowCase("add-to-selected-group",ids.size()==1&&parts.value(ids.first()).toObject()["group"]==parent);
                auto* folder=row(parent);
                const auto at=tree->visualItemRect(folder).center();
                auto clickGroup=[&]{
                    for(auto event:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                        QMouseEvent e(event,at,tree->viewport()->mapToGlobal(at),Qt::LeftButton,
                            event==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(tree->viewport(),&e);
                    }
                };
                clickGroup();
                workflowCase("folder-collapse",!tree->rootIsDecorated()&&!folder->isExpanded());
                clickGroup();
                workflowCase("folder-expand",folder->isExpanded());
                layerDialog_->grab().save(workflowOutput_+"/group-add.png");
                layers_->setObjectPage(false);layers_->setObjectPage(true);
                workflowCase("first-ungrouped-object",tree->currentItem()&&tree->currentItem()->isSelected()&&
                    tree->currentItem()==tree->topLevelItem(1)&&tree->topLevelItem(0)==row(parent));
                session_.undo();return;
            }
            case 18:{
                workflowCase("undo-group-device",parts.size()==2);
                workflowStage_=2;
                pick(parent);addGroup();return;
            }
            case 2:{
                auto ids=groups.keys();ids.removeAll(parent);
                workflowArtifacts_["child"]=ids.value(0);
                workflowCase("nested",ids.size()==1&&groups.value(ids.first()).toObject()["parent"]==parent);
                row(ids.first())->setText(0,"Machinery");return;
            }
            case 3:{
                spaces();
                auto* child=row(workflowArtifacts_["child"].toString());
                workflowCase("renamed",child->text(0)=="Machinery");
                pick(parent);dragRow(tree,tree->visualItemRect(row(parent)).center(),tree->visualItemRect(child).center());
                workflowCase("cycle-blocked",!session_.busy());
                pick(original);layerDialog_->grab().save(workflowOutput_+"/before-drop.png");
                tree->scrollToItem(row(original));tree->scrollToItem(child);
                const auto from=tree->visualItemRect(row(original)).center(),to=tree->visualItemRect(child).center();
                dragRow(tree,from,to,true);workflowCase("cancel",!session_.busy());
                pick(original);
                workflowArtifacts_["drop"]=QJsonArray{from.x(),from.y(),to.x(),to.y(),tree->viewport()->width(),tree->viewport()->height(),tree->indexAt(from).column(),tree->indexAt(to).column(),tree->currentIndex().column()};
                dragRow(tree,from,to);
                if(!session_.busy())throw std::runtime_error(QString("Drop failed target=%1 selected=%2 notice=%3").arg(tree->indexAt(to).data(Qt::UserRole+1).toInt()).arg(tree->selectedItems().size()).arg(layers_->findChild<QLabel*>("object_notice")->text()).toStdString());return;
            }
            case 4:{
                workflowCase("dragged",parts.value(original).toObject()["group"]==workflowArtifacts_["child"]);
                spaces();pick(plate["id"].toString());
                auto* item=row(plate["id"].toString());
                dragRow(tree,tree->visualItemRect(item).center(),tree->visualItemRect(row(parent)).center());
                if(!session_.busy())throw std::runtime_error("Plate drop failed");return;
            }
            case 5:{
                workflowCase("derived-spaces",spaces());
                auto* roomView=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                int shown=0;
                for(QTreeWidgetItemIterator it(tree);*it;++it){
                    if((*it)->text(3)!=uiText("舱室"))continue;
                    pick((*it)->data(0,Qt::UserRole).toString());
                    auto mesh=roomView->snapshot();
                    if(!mesh||!roomView->isVisible())continue;
                    bool side=false;
                    for(const auto& face:mesh->faces){
                        const double x=mesh->points[face.points.first()-1].position.x;
                        for(const auto v:face.points)if(mesh->points[v-1].position.x!=x)side=true;
                    }
                    if(side)++shown;
                    if(shown==1)layerDialog_->grab().save(workflowOutput_+"/room.png");
                }
                workflowCase("room-longitudinal-surfaces",shown==8,QString::number(shown));
                pick(parent);row(original)->setSelected(true);
                const auto text=layers_->findChild<QLabel*>("object_summary")->text();
                workflowArtifacts_["summary"]=text;
                workflowCase("sum-once",text.contains("4790.000")&&fs::arr::totals(a).kg==80);
                layerDialog_->grab().save(workflowOutput_+"/group.png");
                layerDialog_->resize(820,610);layerDialog_->grab().save(workflowOutput_+"/narrow.png");
                qobject_cast<QToolButton*>(tree->itemWidget(row(parent),2))->click();return;
            }
            case 6:
                workflowCase("hide-retains-load",!plate["visible"].toBool(true)&&!parts.value(original).toObject()["visible"].toBool(true)&&fs::arr::totals(a).kg==80);
                session_.undo();return;
            case 7:
                workflowCase("undo",plate["visible"].toBool(true)&&parts.value(original).toObject()["visible"].toBool());
                session_.redo();return;
            case 8:workflowCase("redo",!plate["visible"].toBool(true));session_.undo();return;
            case 9:{
                pick(original);QMenu menu;layers_->equipmentMenu(menu);
                auto* select=menu.findChild<QAction*>("equipment_select_group");
                if(select)select->trigger();
                workflowCase("select-parent",select&&row(workflowArtifacts_["child"].toString())->isSelected());
                pick(parent);tree->setFocus();
                QKeyEvent key(QEvent::KeyPress,Qt::Key_C,Qt::ControlModifier);
                QApplication::sendEvent(tree,&key);
                if(!modelClip_.contains("object_roots"))throw std::runtime_error("Group copy failed");
                workflowStage_=11;
                if(!pasteModelSelection(views_.front(),views_.front()->rect().center()))throw std::runtime_error("Group paste failed");
                return;
            }
            case 11:
                workflowCase("copy-structure",groups.size()==4&&parts.size()==3&&a["general"].toObject()["decks"].toArray().size()==2&&fs::arr::totals(a).kg==160);
                session_.undo();return;
            case 12:{
                if(!spaces())throw std::runtime_error("Missing rooms before mass switch");
                pick(original);
                workflowStage_=870;
                layers_->findChild<QComboBox*>("device_weight_mode")->setCurrentIndex(0);
                const auto scene=layers_->property("interiorOptions").value<fs::ga::ViewOptions>().scene;
                workflowCase("mass-preview-rooms",scene&&scene->design->rooms.size()==8);
                return;
            }
            case 870:case 871:{
                const auto scene=layers_->property("interiorOptions").value<fs::ga::ViewOptions>().scene;
                int count=0;
                for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->text(3)==uiText("舱室"))++count;
                workflowCase(stage==870?"mass-switch-rooms":"mass-undo-rooms",count==8&&scene&&
                    scene->revision==m->revision&&scene->panels.size()==3);
                if(stage==870){session_.undo();return;}
                workflowStage_=13;
                workflowArtifacts_["before"]=a;
                workflowCase("csv",saveArrangementList(m,workflowOutput_+"/objects.csv").isEmpty());
                session_.save(workflowOutput_+"/objects.fbm");return;
            }
            case 13:session_.load(workflowOutput_+"/objects.fbm");return;
            case 14:{
                workflowCase("roundtrip",a==workflowArtifacts_["before"].toObject()&&spaces()&&fs::arr::totals(a).kg==80);
                workflowCase("legacy-deck-as-platform",plate["kind"]=="deck"&&plate["name"]=="Deck A"&&
                    plate["x0"]==0&&plate["x1"]==20&&plate["width"]==0&&
                    row(plate["id"].toString())->text(3)==uiText("平台"));
                pick(plate["id"].toString());layerDialog_->resize(1120,760);layerDialog_->grab().save(workflowOutput_+"/plate.png");
                const auto viewData=views_.front()->property("interiorOptions").value<fs::ga::ViewOptions>();
                workflowCase("interior-cache",viewData.scene&&viewData.scene->panels.size()==3&&viewData.scene->faces.size()>300&&viewData.scene->displayFaces.size()<viewData.scene->faces.size()&&viewData.ids.contains(plate["id"].toString()));
                QWidget loadHost;QUndoStack history;
                const QJsonObject book{{"version",4},{"shared_items",QJsonArray{fs::loading::solidItem({"Deck A",1.,2.,0.,1.})}},
                    {"cases",QJsonArray{QJsonArray{"Case A",QJsonArray{}},QJsonArray{"Case B",QJsonArray{}}}},{"criteria",QJsonArray{}}};
                loadingEditor::Workspace loads(&loadHost,book,history,session_.model(),{},[](auto){},[](auto){});
                auto* structure=loadHost.findChild<QCheckBox*>("include_structures");
                QElapsedTimer wait;wait.start();
                while(structure&&!structure->isEnabled()&&wait.elapsed()<5000){
                    QEventLoop loop;QTimer::singleShot(30,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
                }
                if(!structure||!structure->isEnabled())throw std::runtime_error("No panel weights");
                workflowCase("plate-opt-in",loads.effectiveBook(book)==book);
                structure->click();
                auto cases=fs::loading::parse(loads.effectiveBook(book));
                workflowCase("plate-mass",cases.size()==2&&std::abs(cases.front().mass-5.71)<1e-7&&std::abs(cases.back().mass-5.71)<1e-7);
                workflowCase("plate-duplicate-notice",!loadHost.findChild<QLabel*>("structure_duplicates")->isHidden());
                structure->click();workflowCase("plate-excluded",loads.effectiveBook(book)==book);
                auto fixture=*m;auto revised=fixture.arrangement;auto placed=revised["parts"].toObject();
                auto engine=placed[original].toObject();engine["z"]=3.8;placed[original]=engine;
                revised["parts"]=placed;fixture.arrangement=revised;
                std::atomic_bool stop=false;
                auto clearance=fs::clearance::check(fixture,0.,stop);
                workflowCase("plate-interference",std::any_of(clearance.rows.begin(),clearance.rows.end(),[&](auto& finding){
                    return finding.device==original&&finding.other==plate["id"].toString()&&!finding.contact.segments.isEmpty()&&!finding.contact.patches.isEmpty();
                }));
                auto* embedded=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                workflowCase("plate-in-context",embedded&&embedded->isVisible()&&embedded->property("interiorOptions").value<fs::ga::ViewOptions>().scene==viewData.scene);
                auto badModel=fixture;
                auto bad=badModel.arrangement;auto definitions=bad["types"].toObject();
                auto typeId=engine["type"].toString();auto invalid=definitions[typeId].toObject();
                fs::arr::EquipmentMesh mesh;
                mesh.points={{-.5,-.5,0},{.5,.5,0},{-.5,.5,0},{.5,-.5,0}};
                mesh.faces={{0,1,2,3}};
                invalid["mesh"]=mesh.encode();invalid["shape"]="mesh";definitions[typeId]=invalid;
                bad["types"]=definitions;badModel.arrangement=bad;
                auto protectedPlan=fs::ga::build(badModel,bad["general"].toObject(),stop,10.);
                workflowCase("invalid-device-isolated",protectedPlan->invalidEquipment.contains("Engine")&&protectedPlan->rooms.size()==8);
                bool rejected=false;
                try{fs::clearance::check(badModel,0.,stop);}catch(const fs::clearance::GeometryError& e){
                    rejected=e.location.kind==fs::clearance::Kind::Polygon&&e.location.contact.segments.size()==4&&
                        bad["parts"].toObject()[e.location.device].toObject()["type"]==typeId;
                }
                workflowCase("invalid-check-rejected",rejected);
                {
                    LayerPanel testPanel;
                    testPanel.resize(1250,760);
                    testPanel.setObjectPage(true);
                    testPanel.setSnapshot(std::make_shared<fs::ModelSnapshot>(badModel));
                    testPanel.show();
                    auto* locate=testPanel.findChild<QPushButton*>("clearance_locate");
                    auto* status=testPanel.findChild<QLabel*>("clearance_status");
                    auto* context=testPanel.findChild<QWidget*>("object_context");
                    QElapsedTimer timer;timer.start();
                    while(locate&&!locate->isVisible()&&timer.elapsed()<5000){
                        QEventLoop wait;QTimer::singleShot(35,&wait,&QEventLoop::quit);
                        wait.exec(QEventLoop::ExcludeUserInputEvents);
                    }
                    bool found=locate&&locate->isVisible()&&status&&status->isVisible()&&context&&
                        !status->text().contains("#")&&!status->text().isEmpty();
                    if(found)locate->click();
                    workflowCase("invalid-locate",found&&context->isVisible()&&context->property("conflictCount").toInt()==1);
                    if(found){
                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        testPanel.grab().save(workflowOutput_+"/invalid-focus.png");
                        auto* panel=locate->parentWidget();
                        const int runs=panel->property("checkRuns").toInt();
                        auto revised=badModel;++revised.revision;revised.triangles.detach();
                        testPanel.setSnapshot(std::make_shared<fs::ModelSnapshot>(revised));
                        workflowCase("preserve-diagnosis",runs>0&&locate->isVisible()&&panel->property("checkRuns").toInt()==runs);
                    }
                    testPanel.setSnapshot(std::make_shared<fs::ModelSnapshot>(fixture));
                    workflowCase("invalid-clear",found&&!locate->isVisible()&&!status->isVisible()&&!context->property("conflictCount").toInt());
                }
                {
                    auto noHull=fixture;
                    auto config=noHull.arrangement["general"].toObject();
                    config["layers"]=QJsonArray{};
                    bool stopped=false;
                    noHull.arrangement["general"]=config;
                    try{fs::clearance::check(noHull,0.,stop);}catch(const std::invalid_argument&){stopped=true;}
                    workflowCase("no-hull-with-panels",stopped);
                    for(auto k:{"decks","transverse","longitudinal"})config[k]=QJsonArray{};
                    noHull.arrangement["general"]=config;
                    workflowCase("device-only-no-hull-selection",fs::clearance::check(noHull,0.,stop).devices>0);
                    auto expect=[&](QJsonObject def,fs::clearance::Kind kind){
                        auto test=noHull;auto types=test.arrangement["types"].toObject();
                        types[typeId]=def;test.arrangement["types"]=types;
                        try{fs::clearance::check(test,0.,stop);}
                        catch(const fs::clearance::GeometryError& e){return e.location.kind==kind&&(kind!=fs::clearance::Kind::Reserve||e.location.side==5);}
                        return false;
                    };
                    mesh.points={{-.5,0,0},{0,0,0},{.5,0,0}};mesh.faces={{0,1,2}};
                    invalid["mesh"]=mesh.encode();
                    workflowCase("zero-area-device",expect(invalid,fs::clearance::Kind::Degenerate));
                    invalid["shape"]="box";invalid.remove("mesh");invalid["width"]=0.;
                    invalid["service"]=QJsonObject{{"zmax",.1}};
                    workflowCase("zero-volume-service",expect(invalid,fs::clearance::Kind::Reserve));
                }
                auto* directions=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("object_projection"));
                auto* scopes=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("object_scope"));
                bool icons=directions&&scopes&&!layers_->findChild<QComboBox*>("interior_mode");
                for(auto* group:{directions,scopes})if(group)for(int i=0;i<group->count();++i){
                    auto* b=group->option(i);
                    icons&=group->isHidden()&&!b->icon().isNull()&&b->toolButtonStyle()==Qt::ToolButtonTextUnderIcon&&b->toolTip().isEmpty()&&b->text()==group->itemText(i)&&!b->text().isEmpty();
                }
                workflowCase("object-view-icons",icons);
                const auto detached=views_.front()->property("interiorOptions").value<fs::ga::ViewOptions>();
                workflowCase("shared-scene",viewData.scene&&detached.scene==viewData.scene);
                auto* plan=views_.front();auto* profile=plan;
                for(auto* view:views_){
                    if(view->projection()==HullProjection::Plan)plan=view;
                    if(view->projection()==HullProjection::Profile)profile=view;
                }
                auto select=[&](HullView* view,QPointF from,QPointF to){
                    for(auto event:{QEvent::MouseButtonPress,QEvent::MouseMove,QEvent::MouseButtonRelease}){
                        const auto pt=event==QEvent::MouseButtonPress?from:to;
                        QMouseEvent e(event,pt,view->mapToGlobal(pt),event==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                            event==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(view,&e);
                    }
                };
                plan->setSelectionKind(HullEntity::Equipment);plan->finishPresentation();
                layers_->selectEquipment({});
                const auto target=plan->project({5.,1.,4.});
                select(plan,target,target);
                workflowCase("panel-hit",row(plate["id"].toString())->isSelected());
                pick(plate["id"].toString());
                profile->setSelectionKind(HullEntity::Equipment);profile->finishPresentation();profile->setControlNetVisible(true);
                key(profile,Qt::Key_G);
                auto move=profile->onMoveEquipment;QJsonObject preview;
                profile->onMoveEquipment=[&](const fs::ModelSnapshot&,const QJsonObject& edits){preview=edits;};
                auto pivot=profile->project({10.,0.,4.});
                for(auto* v:views_)v->setProperty("watchPlacement",true);
                auto dragDeck=[&](QEvent::Type type,int dy){
                    const auto pt=pivot-QPointF(0,dy);
                    QMouseEvent e(type,pt,profile->mapToGlobal(pt),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                                  type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(profile,&e);
                };
                bool linked=true;
                dragDeck(QEvent::MouseButtonPress,39);
                double last=4.;
                for(int dy:{47,53}){
                    dragDeck(QEvent::MouseMove,dy);
                    const auto edits=profile->property("placementPreview").toJsonObject();
                    const auto z=edits["general"].toObject()["decks"].toArray().at(0).toObject()["z"].toDouble();
                    linked&=z>last;last=z;
                    for(auto* v:views_)linked&=v->property("placementPreview").toJsonObject()==edits&&
                        v->property("previewPlateCount").toInt()==1;
                }
                workflowCase("panel-drag-four-views",linked&&!session_.busy()&&preview.isEmpty());
                dragDeck(QEvent::MouseButtonRelease,53);
                bool cleared=true;
                for(auto* v:views_){
                    cleared&=v->property("placementPreview").toJsonObject().isEmpty();
                    v->setProperty("watchPlacement",false);
                }
                workflowCase("panel-drag-clear",cleared);
                profile->onMoveEquipment=move;
                auto moved=preview.value("general").toObject()["decks"].toArray();
                workflowCase("panel-drag-z",moved.size()==1&&moved.first().toObject()["z"].toDouble()>4.&&
                    moved.first().toObject()["x0"]==plate["x0"]&&preview["parts"]==a["parts"]);
                workflowCase("plate-isolated-selection",embedded->snapshot()&&embedded->snapshot()->points.size()==4&&embedded->snapshot()->faces.size()==1&&
                    embedded->snapshot()->arrangement.isEmpty()&&embedded->parentWidget()->findChild<QToolButton*>("HullSelectionMode")->isVisible());
                grab().save(workflowOutput_+"/interior.png");
                const HullProjection modes[]={HullProjection::Perspective,HullProjection::Plan,HullProjection::Profile,HullProjection::Body};
                bool projections=true;
                for(int i:{1,2,3,0}){directions->option(i)->click();projections&=embedded->projection()==modes[i];}
                workflowCase("object-view-angles",projections);
                layerDialog_->grab().save(workflowOutput_+"/object-views.png");
                workflowStage_=19;chooseObject("add_object_platform");return;
            }
            case 19:{
                const auto decks=a["general"].toObject()["decks"].toArray();
                const auto local=decks.last().toObject();
                workflowCase("create-platform",decks.size()==2&&local["kind"]=="platform"&&
                    local["x0"]==5&&local["x1"]==15&&local["width"].toDouble()>0);
                chooseObject("add_object_platform");return;
            }
            case 20:case 40:case 41:case 42:{
                const auto decks=a["general"].toObject()["decks"].toArray();
                const auto full=decks.last().toObject();
                const auto id=full["id"].toString();
                pick(id);
                if(stage==20){
                    auto* mode=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("platform_outline"));
                    if(!mode||mode->currentIndex()!=3)throw std::runtime_error("Missing platform outline");
                    workflowStage_=40;
                    mode->option(0)->click();
                }else if(stage==40||stage==41){
                    auto* fields=layers_->findChild<QTableWidget*>("object_fields");
                    for(int i=0;i<fields->rowCount();++i)if(fields->item(i,2)&&fields->item(i,2)->data(Qt::UserRole)==(stage==40?"x0":"x1")){
                        fields->item(i,2)->setText(stage==40?"0":"20000");break;
                    }
                }else{
                    workflowCase("full-length-platform",decks.size()==3&&full["kind"]=="platform"&&
                        full["x0"]==0&&full["x1"]==20&&full["width"]==0&&row(id)->text(3)==uiText("平台"));
                    workflowStage_=21;chooseObject("add_object_transverse");return;
                }
                if(!session_.busy())throw std::runtime_error("Full-length platform edit not committed");
                return;
            }
            case 21:
                workflowCase("create-transverse",a["general"].toObject()["transverse"].toArray().size()==2);
                chooseObject("add_object_longitudinal");return;
            case 22:{
                workflowCase("create-longitudinal",a["general"].toObject()["longitudinal"].toArray().size()==2);
                auto decks=a["general"].toObject()["decks"].toArray();
                pick(decks.first().toObject()["id"].toString());
                row(decks.last().toObject()["id"].toString())->setSelected(true);
                auto* grid=layers_->findChild<QTableWidget*>("plate_material");
                auto* box=qobject_cast<QComboBox*>(grid->cellWidget(0,1));
                if(!box||grid->isHidden())throw std::runtime_error("Missing common material selector");
                box->setCurrentIndex(2);box->activated(2);return;
            }
            case 23:{
                const auto d=a["general"].toObject()["decks"].toArray();
                workflowCase("common-material",d[0].toObject()["density"]==2700&&d[1].toObject()["density"]!=2700&&
                    d[2].toObject()["density"]==2700&&d[0].toObject()["material"]==d[2].toObject()["material"]&&
                    !d[2].toObject()["material"].toString().isEmpty());
                session_.undo();return;
            }
            case 24:{
                const auto d=a["general"].toObject()["decks"].toArray();
                workflowCase("common-undo",d[0].toObject()["material"]=="Steel"&&d[2].toObject()["material"]=="");
                pick(d.last().toObject()["id"].toString());
                objectUnits("m");
                auto* fields=layers_->findChild<QTableWidget*>("object_fields");
                for(int i=0;i<fields->rowCount();++i)if(fields->item(i,2)&&fields->item(i,2)->data(Qt::UserRole)=="x0"){
                    fields->item(i,2)->setText("FR 2 + 0.025");return;
                }
                throw std::runtime_error("Missing X0");
            }
            case 25:{
                auto d=a["general"].toObject()["decks"].toArray().last().toObject();
                workflowCase("inline-frame",d["x0_fr"]=="FR 2 + 25"&&std::abs(d["x0"].toDouble()-1.025)<1e-7);
                auto* frameGrid=layers_->findChild<QTableWidget*>("object_fields");
                bool ref=false;
                for(int i=0;i<frameGrid->rowCount();++i)if(frameGrid->item(i,2)&&frameGrid->item(i,2)->data(Qt::UserRole)=="x0")
                    ref=frameGrid->item(i,2)->text()=="FR 2 + 0.025"&&
                        qobject_cast<QComboBox*>(frameGrid->cellWidget(i,2))&&
                        qobject_cast<QComboBox*>(frameGrid->cellWidget(i,2))->currentText()=="FR 2"&&
                        qobject_cast<QLineEdit*>(frameGrid->cellWidget(i,3))&&
                        qobject_cast<QLineEdit*>(frameGrid->cellWidget(i,3))->text()=="+0.025";
                workflowCase("frame-offset-metres",ref);
                objectUnits("mm");
                pick(a["general"].toObject()["decks"].toArray()[1].toObject()["id"].toString());
                auto* mode=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("platform_outline"));
                objectUnits("m");
                auto* grid=layers_->findChild<QTableWidget*>("object_fields");
                QLineEdit* zField=nullptr;
                for(int i=0;i<grid->rowCount();++i)if(grid->item(i,1)&&grid->item(i,1)->data(Qt::UserRole)=="z")
                    zField=qobject_cast<QLineEdit*>(grid->cellWidget(i,1));
                layerDialog_->grab().save(workflowOutput_+"/platform-metres.png");
                workflowCase("platform-project-metres",zField&&zField->accessibleName().contains("(m)")&&
                    std::abs(zField->text().toDouble()-a["general"].toObject()["decks"].toArray()[1].toObject()["z"].toDouble())<.000501,
                    zField?zField->accessibleName()+" "+zField->text():QString("no Z field"));
                objectUnits("mm");
                workflowCase("platform-free-default",mode&&mode->isVisible()&&mode->currentIndex()==3);
                mode->option(0)->click();if(!session_.busy())throw std::runtime_error(("Platform input not committed at stage "+QString::number(stage)+" "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());return;
            }
            case 26:case 27:case 28:case 29:case 30:case 31:case 32:case 33:case 34:case 35:case 36:case 37:case 38:case 39:{
                auto p=a["general"].toObject()["decks"].toArray()[1].toObject();
                auto* mode=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("platform_outline"));
                auto* mass=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("platform_weight_mode"));
                auto* table=layers_->findChild<QTableWidget*>("object_fields");
                auto field=[&](QString key)->QTableWidgetItem*{
                    for(auto* grid:{table,layers_->findChild<QTableWidget*>("plate_material"),layers_->findChild<QTableWidget*>("plate_mass")})
                        for(int i=0;i<grid->rowCount();++i)for(int j=grid->columnCount()-1;j>=0;--j)
                            if(grid->item(i,j)&&grid->item(i,j)->data(Qt::UserRole)==key)return grid->item(i,j);
                    return nullptr;
                };
                if(stage==28||stage==31||stage==38||stage==39){
                    QElapsedTimer wait;wait.start();
                    auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                    while(wait.elapsed()<6000){
                        const auto scene=view->property("interiorOptions").value<fs::ga::ViewOptions>().scene;
                        if(scene&&scene->revision==m->revision&&mass->option(1)->isEnabled())break;
                        QEventLoop loop;QTimer::singleShot(40,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
                    }
                    auto scene=view->property("interiorOptions").value<fs::ga::ViewOptions>().scene;
                    if(!scene||scene->revision!=m->revision)
                        throw std::runtime_error(("No platform geometry: "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());
                    auto panel=scene->panels.value(p["id"].toString());
                    if(stage==28||stage==31)workflowCase(stage==28?"side-rendered":"side-manual-rendered",panel.center.y<0&&panel.area>0&&
                        (stage==28||(panel.kilograms()==57.125&&panel.gravity().y==-1.450125)));
                }
                if(stage==28||stage==31){
                    auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                    if(stage==28){
                        layerDialog_->resize(1450,930);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        const QPointF start(view->rect().center());
                        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseMove,QEvent::MouseButtonRelease}){
                            const auto pos=type==QEvent::MouseButtonPress?start:start+QPointF(39,17);
                            QMouseEvent event(type,pos,view->mapToGlobal(pos),
                                type==QEvent::MouseMove?Qt::NoButton:Qt::MiddleButton,
                                type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::MiddleButton,Qt::NoModifier);
                            QApplication::sendEvent(view,&event);
                        }
                        view->zoomAt(start,1.6);view->panBy({48.,-23.});
                    }
                    const auto state=view->interactionMotionEvidence();
                    QJsonObject camera;
                    for(auto key:{"camera_yaw","camera_pitch","camera_scale","camera_offset_x","camera_offset_y",
                                  "orbit_x","orbit_y","orbit_z"})camera[key]=state[key];
                    if(stage==28)workflowArtifacts_["platformCamera"]=camera;
                    else workflowCase("platform-fields-keep-camera",view->snapshot()&&view->snapshot()->revision==m->revision&&
                        camera==workflowArtifacts_["platformCamera"].toObject(),QString::fromUtf8(QJsonDocument(camera).toJson(QJsonDocument::Compact)));
                }
                if(stage==26){
                    workflowCase("platform-full",p["width"]==0&&!field("width")&&!field("offset"));
                    mode->option(1)->click();if(!session_.busy())throw std::runtime_error(("Platform input not committed at stage "+QString::number(stage)+" "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());return;
                }
                if(stage==27){
                    workflowCase("platform-port",p["side"]=="port"&&field("inset")&&field("width")&&!field("offset"));
                    mode->option(2)->click();if(!session_.busy())throw std::runtime_error(("Platform input not committed at stage "+QString::number(stage)+" "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());return;
                }
                if(stage==28){
                    workflowCase("platform-starboard",p["side"]=="starboard");
                    workflowCase("platform-rename-only-in-tree",!field("name")&&tree->currentItem()&&
                        tree->currentItem()->flags().testFlag(Qt::ItemIsEditable));
                    auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                    bool handles=true;
                    for(auto key:{"x0","x1","rise","crown","width","inset","z"}){
                        auto* cells=table->viewport();
                        const QPointF pos=table->visualItemRect(table->item(field(key)->row(),0)).center();
                        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                            QMouseEvent click(type,pos,cells->mapToGlobal(pos),Qt::LeftButton,
                                type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                            QApplication::sendEvent(cells,&click);
                        }
                        view->grab();
                        handles&=view->property("plateHandle").toString()==key;
                    }
                    workflowCase("platform-parameter-handles",handles&&field("density")&&!field("density")->tableWidget()->isHidden());
                    layerDialog_->grab().save(workflowOutput_+"/platform-density.png");
                    mass->option(1)->click();if(!session_.busy())throw std::runtime_error(("Platform input not committed at stage "+QString::number(stage)+" "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());return;
                }
                if(stage==29||stage==30){
                    if(stage==29)workflowCase("platform-actual-center",std::abs(p["cgY"].toDouble()+2.25)<1e-6);
                    const auto key=stage==29?"manualKg":"cgY";
                    if(!field(key))throw std::runtime_error("Manual platform fields missing");
                    field(key)->setText(stage==29?"57.125":"-1450.125");if(!session_.busy())throw std::runtime_error(("Platform input not committed at stage "+QString::number(stage)+" "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());return;
                }
                if(stage==31){
                    workflowCase("platform-input",p["manualKg"]==57.125&&p["cgY"]==-1.450125);
                    layerDialog_->resize(1450,930);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);layerDialog_->grab().save(workflowOutput_+"/platform.png");
                    layerDialog_->resize(960,640);layerDialog_->grab().save(workflowOutput_+"/platform-small.png");
                    workflowCase("platform-manual-layout",!field("thickness")&&!field("density")&&field("manualKg"));
                    layerDialog_->resize(1450,930);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                    auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                    auto drag=[&](QEvent::Type type,QPointF pos){
                        QMouseEvent event(type,pos,view->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                            type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(view,&event);
                    };
                    for(const QString kind:{"transverse","longitudinal"}){
                        auto wall=a["general"].toObject()[kind].toArray().first().toObject();
                        pick(wall["id"].toString());
                        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                        auto* at=field("at");
                        auto* cg=field(kind=="transverse"?"cgX":"cgY");
                        if(!at||!cg)throw std::runtime_error("Missing wall parameter");
                        auto* offset=qobject_cast<QLineEdit*>(table->cellWidget(at->row(),3));
                        auto* editor=offset?offset:qobject_cast<QLineEdit*>(table->cellWidget(at->row(),at->column()));
                        const auto initialText=editor?editor->text():QString{};
                        auto matches=[&]{
                            if(!editor)return false;
                            if(!offset)return editor->text()==at->text()&&cg->text()==at->text();
                            const auto actual=table->item(at->row()+1,0)->text();
                            return actual.contains(cg->text())&&
                                std::abs(offset->property("frameBase").toDouble()*1000.+offset->text().toDouble()-cg->text().toDouble())<.0011;
                        };
                        table->cellPressed(at->row(),0);view->grab();
                        const auto tip=view->property("plateTip").toPointF();
                        const auto direction=tip-view->property("plateOrigin").toPointF();
                        const auto old=at->text(),gravity=cg->text();
                        bool sync=view->property("plateHandle")=="at";
                        drag(QEvent::MouseButtonPress,tip);
                        auto previous=gravity;
                        for(double step:{.1,.2}){
                            drag(QEvent::MouseMove,tip+direction*step);
                            view->grab();
                            sync&=matches()&&
                                previous!=cg->text()&&!session_.busy();
                            previous=cg->text();
                        }
                        layerDialog_->grab().save(workflowOutput_+"/"+kind+"-drag.png");
                        workflowCase(kind+"-live-drag",sync,old+" -> "+at->text()+" / "+cg->text());
                        QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                        QApplication::sendEvent(view,&cancel);
                        workflowCase(kind+"-drag-cancel",at->text()==old&&matches()&&editor->text()==initialText&&cg->text()==gravity&&!session_.busy());
                    }
                    pick(p["id"].toString());
                    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                    view->setSelectionKind(HullEntity::Point);
                    view->setSelectedPoint(view->snapshot()->points.first().id);
                    if(view->onSelectionChanged)view->onSelectionChanged(view->selectedPoints());
                    view->grab();
                    workflowCase("platform-point-handle",!view->property("plateHandle").toString().isEmpty());
                    table->cellPressed(field("z")->row(),0);view->grab();
                    const auto tip=view->property("plateTip").toPointF();
                    const auto target=tip+(tip-view->property("plateOrigin").toPointF())*.2;
                    auto* value=qobject_cast<QLineEdit*>(table->cellWidget(field("z")->row(),1));
                    auto initial=value->text();
                    const auto oldZ=field("cgZ")->text();
                    const auto before=view->grab().toImage();
                    drag(QEvent::MouseButtonPress,tip);drag(QEvent::MouseMove,target);
                    const bool moved=value->text()!=initial;
                    workflowCase("platform-live-table",field("z")->text()==value->text()&&field("cgZ")->text()!=oldZ&&
                        std::abs(field("cgZ")->text().toDouble()-oldZ.toDouble()-value->text().toDouble()+initial.toDouble())<.0011);
                    const auto live=view->grab().toImage();
                    const auto origin=view->property("plateOrigin").toPointF();
                    const auto exclude=QRectF(origin,tip).normalized().adjusted(-45,-45,45,45);
                    int changed=0;
                    for(int y=0;y<live.height();++y)for(int x=0;x<live.width();++x)
                        if(!exclude.contains(QPointF(x,y)/live.devicePixelRatio())&&live.pixel(x,y)!=before.pixel(x,y))++changed;
                    workflowCase("platform-live-before-release",changed>100&&!session_.busy(),QString::number(changed));
                    before.save(workflowOutput_+"/plate-before.png");
                    live.save(workflowOutput_+"/plate-live.png");
                    QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(view,&escape);
                    workflowCase("platform-cancel-handle",moved&&value->text()==initial&&field("cgZ")->text()==oldZ&&!session_.busy());
                    const auto design=view->property("interiorOptions").value<fs::ga::ViewOptions>().scene->design;
                    for(const auto key:{"x0","x1"}){
                        table->cellPressed(field(key)->row(),0);view->grab();
                        const auto end=view->property("plateTip").toPointF();
                        const auto direction=end-view->property("plateOrigin").toPointF();
                        const bool start=QString(key)=="x0";
                        const auto far=direction*(start?-500.:500.);
                        const auto limit=(start?design->lo:design->hi)*1000.;
                        auto* editor=qobject_cast<QLineEdit*>(table->cellWidget(field(key)->row(),field(key)->column()));
                        const auto original=editor->text();
                        drag(QEvent::MouseButtonPress,end);drag(QEvent::MouseMove,end+far);view->grab();
                        const auto edge=view->property("plateOrigin").toPointF();
                        const bool reached=std::abs(editor->text().toDouble()-limit)<.00051;
                        drag(QEvent::MouseMove,end+far*2.);view->grab();
                        const bool pinned=view->property("plateOrigin").toPointF()==edge;
                        QApplication::sendEvent(view,&escape);
                        workflowCase(start?"platform-start-hull-limit":"platform-end-hull-limit",
                            reached&&pinned&&editor->text()==original&&!session_.busy());
                    }
                    table->cellPressed(field("z")->row(),0);view->grab();
                    workflowArtifacts_["beforePlateZ"]=p["z"];
                    drag(QEvent::MouseButtonPress,tip);drag(QEvent::MouseMove,target);drag(QEvent::MouseButtonRelease,target);
                    if(!session_.busy())throw std::runtime_error("No plate handle commit");
                    workflowStage_=37;return;
                }
                if(stage==37){
                    workflowCase("platform-drag",p["z"].toDouble()>workflowArtifacts_["beforePlateZ"].toDouble());
                    session_.undo();return;
                }
                if(stage==38){
                    workflowCase("platform-drag-undo",p["z"]==workflowArtifacts_["beforePlateZ"]);
                    table->cellPressed(field("crown")->row(),0);
                    auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                    view->grab();
                    const auto tip=view->property("plateTip").toPointF();
                    const auto to=tip+(tip-view->property("plateOrigin").toPointF())*.075;
                    auto drag=[&](QEvent::Type type,QPointF pos){
                        QMouseEvent event(type,pos,view->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                            type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(view,&event);
                    };
                    drag(QEvent::MouseButtonPress,tip);drag(QEvent::MouseMove,to);
                    auto* editor=qobject_cast<QLineEdit*>(table->cellWidget(field("crown")->row(),1));
                    workflowArtifacts_["dragCrown"]=editor->text().toDouble()*.001;
                    workflowCase("platform-crown-live",view->property("plateHandle")=="crown"&&
                        workflowArtifacts_["dragCrown"].toDouble()>p["crown"].toDouble());
                    workflowStage_=39;
                    drag(QEvent::MouseButtonRelease,to);
                    if(!session_.busy())throw std::runtime_error(("No camber handle commit: "+view->property("plateHandle").toString()+
                        " "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());
                    return;
                }
                if(stage==39){
                    workflowCase("platform-crown-commit",std::abs(p["crown"].toDouble()-workflowArtifacts_["dragCrown"].toDouble())<5.01e-7);
                    workflowArtifacts_["storedCrown"]=p["crown"];
                    workflowStage_=32;
                    mass->option(0)->click();if(!session_.busy())throw std::runtime_error(("Platform input not committed at stage "+QString::number(stage)+" "+layers_->findChild<QLabel*>("object_notice")->text()).toStdString());return;
                }
                if(stage==32){workflowCase("platform-auto",!p.contains("manualKg")&&field("density"));session_.undo();return;}
                if(stage==33){workflowCase("platform-undo",p["manualKg"]==57.125);session_.save(workflowOutput_+"/platform.fbm");return;}
                if(stage==34){session_.load(workflowOutput_+"/platform.fbm");return;}
                workflowCase("platform-crown-reopen",p["crown"]==workflowArtifacts_["storedCrown"]);
                workflowCase("platform-roundtrip",p["manualKg"]==57.125&&p["cgY"]==-1.450125&&p["side"]=="starboard");
                finishWorkflow();return;
            }
            }
        }
        if((stage>=300&&stage<400)||(stage>=700&&stage<=719)){
            auto tab=[&](int index){
                auto* entry=action(index?"object_properties":"layer_properties");
                if(!entry||!entry->isEnabled())throw std::runtime_error("Unavailable management action");
                entry->trigger();
            };
            auto mouse=[](QWidget* target,QPoint pos){
                auto global=target->mapToGlobal(pos);
                for(auto t:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                    QMouseEvent e(t,pos,global,Qt::LeftButton,t==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(target,&e);
                }
            };
            auto observe=[&](const QString& phase){
                QJsonObject info{{"busy",session_.busy()},{"canList",session_.editingLayerList()},{"selected",double(layers_->selectedLayerId())}};
                QJsonArray rows;
                for(auto& l:m->layers)rows.append(QJsonArray{double(l.id),l.name,l.fileLayerNumber.value_or(-99)});
                info["rows"]=rows;
                bool ok=true;
                for(auto id:{"layer_fixed_weight"}){
                    auto* widget=layers_->findChild<QWidget*>(id);
                    info[id]=widget&&widget->isVisible()&&widget->isEnabled();
                    ok&=info[id].toBool();
                }
                workflowArtifacts_[phase]=info;
                layerDialog_->grab().save(workflowOutput_+"/equipment-"+phase+".png");
                return ok;
            };
            auto click=[&](const char* key,bool edits=true){
                if(QStringList{"equipment_copy","equipment_mirror","equipment_detach","equipment_link","equipment_related"}.contains(key)){
                    QMenu background;views_.front()->onPopulateContextMenu(background);
                    if(background.findChild<QAction*>("equipment_copy"))throw std::runtime_error("Object command on background");
                    QMenu menu;menu.setProperty("object_context",true);views_.front()->onPopulateContextMenu(menu);
                    for(auto* action:menu.actions()){
                        if(!action->objectName().startsWith("equipment_"))throw std::runtime_error("View command on object");
                        if(QStringList{"equipment_related","equipment_detach","equipment_link"}.contains(action->objectName())&&
                            action->icon().name()!="studio-object")throw std::runtime_error("Incorrect linked object icon");
                    }
                    auto* entry=menu.findChild<QAction*>(key);
                    if(!entry||!entry->isEnabled()){
                        QStringList options;for(auto* act:menu.actions())options<<act->objectName();
                        auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                        layerDialog_->grab().save(workflowOutput_+"/menu-failure.png");
                        throw std::runtime_error(QString("Unavailable %1. Options %2, selected %3, rows %4, enabled %5, busy %6")
                            .arg(key,options.join(','),selectedDevices_.join(',')).arg(tree->selectedItems().size()).arg(tree->isEnabled()).arg(session_.busy()).toStdString());
                    }
                    entry->trigger();return;
                }
                if(QString(key)=="equipment_symmetry"){
                    auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                    auto* row=tree->currentItem();
                    auto* control=row?qobject_cast<QToolButton*>(tree->itemWidget(row,4)):nullptr;
                    if(!control||control->objectName()!=key||!control->isEnabled())throw std::runtime_error("Equipment row has no symmetry switch");
                    tree->scrollToItem(row);layerDialog_->grab().save(workflowOutput_+"/equipment-symmetry.png");
                    mouse(control,control->rect().center());
                    if(!session_.busy())throw std::runtime_error("Equipment symmetry switch ignored");
                    return;
                }
                auto* b=layers_->findChild<QAbstractButton*>(key);
                if(!b||!b->isEnabled()||!b->isVisible())throw std::runtime_error(QString("Missing arrangement action %1").arg(key).toStdString());
                b->click();
                if(edits&&!session_.busy()){
                    auto* msg=layers_->findChild<QLabel*>("mount_message");
                    throw std::runtime_error(QString("No revision for %1 (%2)").arg(key,msg&&msg->isVisible()?msg->text():QString{}).toStdString());
                }
            };
            auto number=[&](const char* k,double v){
                auto* f=layers_->findChild<QDoubleSpinBox*>(k);
                if(!f||!f->isEnabled()||!f->isVisible())throw std::runtime_error(k);
                f->setValue(v);
                if(!session_.busy())throw std::runtime_error("No revision for arrangement property");
            };
            const auto a=m->arrangement,parts=a["parts"].toObject(),types=a["types"].toObject();
            switch(stage){
            case 300:case 382:case 384:{
                if(stage==300)objectUnits("mm");
                layers_->selectEquipment({});
                selectedLayerRoots_.clear();
                if(stage==300){selectionKind_=HullEntity::Point;selectPoints({m->points.front().id});}
                else if(stage==382)selectEntities(HullEntity::Edge,{m->edges.front().id});
                else selectEntities(HullEntity::Face,{m->faces.front().id});
                if(!copyModelSelection())throw std::runtime_error("Clipboard capture failed");
                workflowArtifacts_["clipCount"]=m->points.size()+modelClip_["vertices"].toArray().size();
                workflowArtifacts_["clipFaces"]=m->faces.size()+modelClip_["polygons"].toArray().size();
                workflowArtifacts_["clipEdges"]=m->edges.size()+modelClip_["segments"].toArray().size();
                bool precise=true;
                for(auto* canvas:views_){
                    auto anchor=fs::arr::xyz(modelClip_);
                    const QPointF target=canvas->rect().center()+QPoint(17,-9);
                    const auto d=canvas->pasteOffset(anchor,target);
                    precise&=d&&QLineF(target,canvas->project({anchor.x+d->x,anchor.y+d->y,anchor.z+d->z})).length()<.001;
                }
                workflowCase(QString("paste-anchor-all-views-%1").arg(stage),precise);
                if(stage==300)workflowStage_=381;
                if(!pasteModelSelection(views_.front(),views_.front()->rect().center()+QPoint(12,-7)))throw std::runtime_error("Paste failed");
                return;
            }
            case 381:case 383:case 385:
                workflowCase(QString("geometry-paste-%1").arg(stage),m->points.size()==workflowArtifacts_["clipCount"].toInteger()&&
                    m->edges.size()==workflowArtifacts_["clipEdges"].toInteger()&&m->faces.size()==workflowArtifacts_["clipFaces"].toInteger());
                session_.undo();return;
            case 386:{
                openLayers();
                auto* list=layers_->findChild<QListWidget*>("layer_list");
                const auto from=list->visualItemRect(list->item(0)).center(),to=list->visualItemRect(list->item(1)).center();
                dragRow(list,from,to,true);
                workflowCase("layer-flat-cancel-drop",!session_.busy()&&layerDialog_->isVisible());
                auto* table=layers_->findChild<QTableWidget*>("library_items");
                auto* addDevice=layers_->findChild<QTreeWidget*>("object_tree");
                workflowCase("compact-layers",!layers_->findChild<QWidget*>("object_mode")&&
                    layerDialog_->width()<=850&&!layerDialog_->property("objectPage").toBool());
                workflowCase("layer-page-without-device-actions",!addDevice->isVisible()&&!layers_->findChild<QToolButton*>("equipment_export")->isVisible());
                tab(1);
                workflowCase("object-page-device-actions",addDevice->isVisible()&&layers_->findChild<QToolButton*>("equipment_export")->isVisible());
                workflowCase("object-library-hidden-by-default",table&&!table->isVisible());
                openPalette();
                table->window()->grab().save(workflowOutput_+"/object-picker.png");
                workflowCase("library-default-presets",table&&table->isVisible()&&table->rowCount()==26&&table->columnCount()==5&&
                    table->item(0,2)->text()=="FS26"&&table->item(25,3)->text()==uiText("FS26自带设备"));
                int colored=0;
                for(int i=4;i<table->rowCount();++i){
                    const auto row=table->item(i,0)->data(Qt::UserRole+3).toJsonObject();
                    const auto t=row["type"].toObject();
                    const auto mesh=fs::arr::EquipmentMesh::decode(t["mesh"].toString());
                    auto inks=fs::arr::faceColors(t,mesh.faces.size());
                    if(!inks.isEmpty()&&inks.size()==mesh.faces.size()&&t["kg"].toDouble()==0)++colored;
                }
                workflowCase("marine-preset-colors",colored==22);
                tab(0);workflowStage_=364;dragRow(list,from,to);
                if(!session_.busy())throw std::runtime_error("Flat layer nesting unavailable");
                return;
            }
            case 364:
                workflowCase("layer-flat-drop-nests",a["parents"].toObject().size()==1&&layers_->findChild<QTreeWidget*>("layer_tree")->isVisible());
                session_.undo();return;
            case 365:{
                workflowCase("layer-flat-drop-undo",a["parents"].toObject().isEmpty()&&layers_->findChild<QListWidget*>("layer_list")->isVisible());
                layers_->setSelectedLayerId(m->layers.back().id);workflowStage_=301;tab(1);
                openPalette();
                auto* table=layers_->findChild<QTableWidget*>("library_items");
                table->setCurrentCell(17,0);workflowStage_=700;placeTemplate();return;
            }
            case 700:{
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                const auto snap=view->snapshot();
                if(!snap||snap->faces.size()<100)throw std::runtime_error("Missing detailed equipment");
                layerDialog_->grab().save(workflowOutput_+"/marine-seat.png");
                workflowCase("marine-default-face-mode",view->selectionKind()==HullEntity::Face);
                mouse(view,view->rect().center());
                workflowCase("marine-click-face",view->selectedEntities().size()==1);
                view->setSelectedEntities({snap->faces[0].id,snap->faces[3].id});
                workflowCase("marine-no-face-color-button",!layers_->findChild<QWidget*>("device_face_color"));
                // Existing per-face finishes must still survive project edits, undo and FBM round trips.
                auto changed=a,updated=types;
                auto t=types.begin().value().toObject();
                workflowArtifacts_["originalPaint"]=t["facePaint"];
                auto colors=fs::arr::faceColors(t,snap->faces.size());
                if(colors.size()!=snap->faces.size())throw std::runtime_error("Missing mesh finishes");
                for(int i=0;i<colors.size();++i)if(view->selectedEntities().contains(snap->faces[i].id))colors[i]=QColor("#ee1e41");
                t["facePaint"]=fs::arr::encodeFaceColors(colors);updated[types.begin().key()]=t;changed["types"]=updated;
                if(!session_.updateProject({{"arrangement",changed}}))throw std::runtime_error("Mesh finish update rejected");
                return;
            }
            case 701:case 703:{
                const auto t=types.begin().value().toObject();
                const auto n=fs::arr::EquipmentMesh::decode(t["mesh"].toString()).faces.size();
                auto expected=fs::arr::faceColors(QJsonObject{{"facePaint",workflowArtifacts_["originalPaint"]}},n);
                expected[0]=expected[3]=QColor("#ee1e41");
                workflowCase(stage==701?"marine-repaint":"marine-redo",fs::arr::faceColors(t,n)==expected);
                if(stage==703&&QFileInfo::exists(workflowOutput_+"/../marine-probe.json")){
                    workflowArtifacts_["paintedType"]=t;
                    workflowStage_=706;session_.save(workflowOutput_+"/painted.fbm");return;
                }
                session_.undo();return;
            }
            case 706:session_.load(workflowOutput_+"/painted.fbm");return;
            case 707:
                workflowCase("marine-reopened",types.size()==1&&types.begin().value()==workflowArtifacts_["paintedType"]&&
                    fs::arr::totals(a).kg==0);
                workflowArtifacts_.remove("paintedType");finishWorkflow();return;
            case 702:
                workflowCase("marine-undo",types.begin().value().toObject()["facePaint"]==workflowArtifacts_["originalPaint"]);
                session_.redo();return;
            case 704:
                session_.undo();return;
            case 705:{
                openPalette();
                auto* library=layers_->findChild<QTableWidget*>("library_items");
                library->setCurrentCell(1,0);
                auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                workflowStage_=368;
                dragObject(library->viewport(),library->visualItemRect(library->item(1,0)).center(),tree,QPoint(25,tree->viewport()->height()-8));return;
            }
            case 368:{
                const auto placed=parts.begin().value().toObject();
                workflowCase("library-preset-insert",parts.size()==1&&!placed.contains("layer")&&!placed.contains("group")&&
                    types[placed["type"].toString()].toObject()["shape"]=="seat"&&fs::arr::totals(a).kg==0);
                session_.undo();return;
            }
            case 369:
                workflowCase("library-preset-undo",parts.isEmpty());
                layers_->setSelectedLayerId(m->layers.front().id);
                workflowStage_=301;layers_->findChild<QTableWidget*>("library_items")->setCurrentCell(0,0);placeTemplate();return;
            case 301:{
                auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                workflowCase("unassigned-in-object-tree",parts.size()==1&&tree->isVisible()&&tree->topLevelItemCount()==2&&tree->itemWidget(tree->topLevelItem(1),0)->findChild<QToolButton*>("object_add"));
                auto* shelf=layers_->findChild<QWidget*>("equipment_library");
                workflowCase("library-separate-window",shelf&&shelf->window()->objectName()=="device_picker"&&!shelf->isVisible());
                auto* scope=layers_->findChild<QComboBox*>("object_scope");
                auto* surroundings=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                workflowCase("object-default-context",scope&&scope->isHidden()&&scope->currentIndex()==0&&surroundings&&surroundings->isVisible()&&surroundings->projection()==HullProjection::Perspective&&
                    !layers_->findChild<QWidget*>("object_view")&&!layers_->findChild<QWidget*>("object_layout"));
                if(!scope)throw std::runtime_error("Missing object scope");
                layerDialog_->grab().save(workflowOutput_+"/nearby.png");
                const auto isolated=surroundings->snapshot();
                HullView* mainCamera=nullptr;
                for(auto* v:views_)if(v->projection()==HullProjection::Perspective)mainCamera=v;
                if(!mainCamera||!isolated||isolated->points.size()<2)throw std::runtime_error("Missing perspective comparison");
                const auto normalized=[&](HullView* view){
                    QVector<QPointF> pixels;
                    const auto first=view->project(isolated->points.first().position);
                    double radius=0;
                    for(const auto& point:isolated->points){
                        pixels.append(view->project(point.position)-first);
                        radius=qMax(radius,QLineF(QPointF{},pixels.last()).length());
                    }
                    for(auto& point:pixels)point/=qMax(radius,1.e-12);
                    return pixels;
                };
                const auto expectedView=normalized(mainCamera);
                QVector<fs::Vec3> pivots(3);
                for(int i:{1,2,0}){
                    scope->setCurrentIndex(i);
                    if(i==1){
                        surroundings->fit();
                        QRectF frame;
                        for(const auto& pt:surroundings->snapshot()->points)
                            frame|=QRectF(surroundings->project(pt.position),QSizeF(.001,.001));
                        const double coverage=qMax(frame.width()/surroundings->width(),frame.height()/surroundings->height());
                        workflowCase("nearby-object-fit",coverage>.5&&coverage<.82&&surroundings->rect().contains(frame.toAlignedRect()),QString::number(coverage));
                        surroundings->grab().save(workflowOutput_+"/nearby-fit.png");
                    }
                    const auto actualView=normalized(surroundings);
                    double deviation=0;
                    for(int j=0;j<actualView.size();++j)
                        deviation=qMax(deviation,QLineF(expectedView[j],actualView[j]).length());
                    workflowCase("object-camera-"+QString::number(i),deviation<1.e-7&&
                        surroundings->focalLength()==mainCamera->focalLength(),QString::number(deviation));
                    auto reposition=[&]{surroundings->zoomAt(surroundings->rect().center(),1.15);surroundings->panBy({15.,-7.});};
                    reposition();
                    const auto before=surroundings->interactionMotionEvidence();
                    const auto start=QPointF(surroundings->rect().center());
                    for(auto type:{QEvent::MouseButtonPress,QEvent::MouseMove,QEvent::MouseButtonRelease}){
                        const auto pos=type==QEvent::MouseButtonPress?start:start+QPointF(32,12);
                        QMouseEvent event(type,pos,surroundings->mapToGlobal(pos),
                            type==QEvent::MouseMove?Qt::NoButton:Qt::MiddleButton,
                            type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::MiddleButton,Qt::NoModifier);
                        QApplication::sendEvent(surroundings,&event);
                    }
                    const auto after=surroundings->interactionMotionEvidence();
                    workflowCase("object-orbit-response-"+QString::number(i),
                        std::abs(before["camera_yaw"].toDouble()-after["camera_yaw"].toDouble()-32*.008*std::pow(1.15,-.25))<1.e-7);
                    const fs::Vec3 center{after["orbit_x"].toDouble(),after["orbit_y"].toDouble(),after["orbit_z"].toDouble()};
                    pivots[i]=center;
                    const auto pixel=surroundings->project(center);
                    surroundings->inheritObjectPerspective(*mainCamera);
                    reposition();
                    const auto drift=QLineF(pixel,surroundings->project(center)).length();
                    workflowCase("object-orbit-scope-"+QString::number(i),
                        before["camera_yaw"]!=after["camera_yaw"]&&before["camera_pitch"]!=after["camera_pitch"]&&
                        drift<1.e-6,QString("center %1 %2 %3 drift %4").arg(center.x).arg(center.y).arg(center.z).arg(drift));
                    surroundings->inheritObjectPerspective(*mainCamera);
                    key(surroundings,Qt::Key_4);
                    auto* modes=surroundings->parentWidget()->findChild<QToolButton*>("HullSelectionMode")->menu();
                    workflowCase("device-whole-mode-"+QString::number(i),surroundings->selectionKind()==HullEntity::Equipment&&
                        modes->actions().size()==4&&modes->actions().last()->isChecked());
                    key(surroundings,Qt::Key_2);
                    workflowCase("device-modes-"+QString::number(i),surroundings->isVisible()&&
                        surroundings->snapshot()==isolated&&isolated&&isolated->points.size()==8&&
                        surroundings->selectionKind()==HullEntity::Edge&&surroundings->parentWidget()->findChild<QToolButton*>("HullSelectionMode")->isVisible());
                    key(surroundings,Qt::Key_1);
                }
                const auto center=fs::mount::mul(fs::mount::sum(isolated->minimum,isolated->maximum),.5);
                auto distance=[](fs::Vec3 a,fs::Vec3 b){return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);};
                workflowCase("object-orbit-local-center",distance(pivots[0],center)<1.e-7);
                workflowCase("object-orbit-nearby-cropped",distance(pivots[1],pivots[2])>1.e-5&&
                    distance(pivots[1],center)<distance(pivots[2],center));
                scope->setCurrentIndex(0);
                auto* viewport=layers_->findChild<QWidget*>("device_preview");
                if(!viewport||!viewport->isVisible())throw std::runtime_error("Missing device preview");
                auto* zoom=layers_->findChild<QToolButton*>("object_fullscreen");
                if(!zoom||!zoom->isVisible())throw std::runtime_error("Missing object fullscreen control");
                auto doubleClickView=[&]{
                    const auto pos=viewport->rect().bottomRight()-QPoint(12,12);
                    QMouseEvent e(QEvent::MouseButtonDblClick,pos,viewport->mapToGlobal(pos),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(viewport,&e);
                };
                layerDialog_->grab().save(workflowOutput_+"/device-properties.png");
                auto visiblePencils=[this]{
                    int count=0;
                    for(auto* mark:layers_->findChildren<QWidget*>("studio_numeric_pencil")){
                        if(!mark->isVisible())continue;
                        auto* edit=qobject_cast<QLineEdit*>(mark->parentWidget());
                        if(!edit||edit->isReadOnly()||!edit->isEnabled()||!mark->testAttribute(Qt::WA_TransparentForMouseEvents))return -1;
                        auto* box=qobject_cast<QDoubleSpinBox*>(edit->parentWidget());
                        if(box&&box->parentWidget()&&qobject_cast<QTableWidget*>(box->parentWidget()->parentWidget())&&
                           (box->hasFrame()||edit->hasFrame()))return -1;
                        QStyleOptionFrame frame;frame.initFrom(edit);
                        const auto contents=edit->style()->subElementRect(QStyle::SE_LineEditContents,&frame,edit);
                        if(mark->geometry().right()>=contents.left()+edit->textMargins().left()||
                           !edit->rect().contains(mark->geometry()))return -1;
                        ++count;
                    }
                    return count;
                };
                workflowCase("object-pencil-manual",visiblePencils()==10,QString::number(visiblePencils()));
                // Tree rebuilds defer deletion of old rows. Inspect the live footer only.
                auto* objectTree=layers_->findChild<QTreeWidget*>("object_tree");
                auto* footer=objectTree->itemWidget(objectTree->topLevelItem(objectTree->topLevelItemCount()-1),0);
                if(!footer)throw std::runtime_error("Missing object list footer");
                auto* csv=footer->findChild<QToolButton*>("equipment_export");
                auto* pdf=footer->findChild<QToolButton*>("equipment_drawing");
                auto* addItem=footer->findChild<QToolButton*>("object_add_item");
                bool quiet=true;
                for(auto* button:{csv,pdf,addItem,footer->findChild<QToolButton*>("object_add"),
                                  layers_->findChild<QToolButton*>("service_link_x"),
                                  layers_->findChild<QToolButton*>("service_link_y"),
                                  layers_->findChild<QToolButton*>("service_link_z")})
                    quiet&=button&&button->toolTip().isEmpty()&&!button->accessibleName().isEmpty();
                workflowCase("object-quiet-tools",quiet);
                workflowCase("preview-export-row",csv&&pdf&&addItem&&csv->isVisible()&&pdf->isVisible()&&addItem->isVisible()&&
                    csv->x()>addItem->geometry().right()&&pdf->x()>csv->geometry().right()&&
                    footer->rect().contains(csv->geometry())&&footer->rect().contains(pdf->geometry()));
                const auto normalSize=layerDialog_->size();
                layerDialog_->resize(820,610);
                layerDialog_->grab().save(workflowOutput_+"/device-narrow.png");
                workflowCase("object-pencil-narrow",visiblePencils()==10,QString::number(visiblePencils()));
                auto* projection=layers_->findChild<QComboBox*>("object_projection");
                workflowCase("preview-narrow-buttons",projection&&projection->isHidden()&&zoom->isVisible()&&viewport->rect().contains(zoom->geometry()));
                layerDialog_->resize(normalSize);
                surroundings->fit();
                const auto home=surroundings->projectControlPoint(1);
                surroundings->zoomAt(home,1.7);surroundings->panBy({82.,-30.});
                doubleClickView();
                workflowCase("preview-background-fit",QLineF(home,surroundings->projectControlPoint(1)).length()<.001);
                workflowCase("preview-double-click-stays-inline",viewport->window()==layerDialog_);
                auto evenToolbar=[&]{
                    auto* stack=zoom->parentWidget();
                    auto* first=stack->findChild<QToolButton*>("HullSelectionMode");
                    auto* scope=stack->findChild<QComboBox*>("object_scope");
                    if(!first||!scope||!projection||!scope->isVisible()||!projection->isVisible())return false;
                    const int a=scope->x()-first->geometry().right()-1;
                    const int b=projection->x()-scope->geometry().right()-1;
                    const int c=zoom->x()-projection->geometry().right()-1;
                    return first->x()==6&&stack->width()-zoom->geometry().right()-1==6&&
                        first->y()==zoom->y()&&std::min({a,b,c})>=10&&
                        std::max({a,b,c})-std::min({a,b,c})<=1;
                };
                workflowCase("object-fullscreen-caption",zoom->text()==uiText("全屏")&&zoom->toolTip().isEmpty()&&zoom->toolButtonStyle()==Qt::ToolButtonTextUnderIcon);
                zoom->click();
                workflowCase("preview-separated-groups",evenToolbar());
                workflowCase("object-exit-fullscreen-caption",zoom->text()==uiText("退出全屏")&&zoom->toolTip().isEmpty());
                workflowCase("device-preview-expanded",viewport->window()->objectName()=="device_preview_large"&&
                    viewport->window()->isFullScreen()&&zoom->isVisible()&&zoom->property("expanded").toBool());
                doubleClickView();
                workflowCase("preview-double-click-stays-full",viewport->window()->isFullScreen());
                viewport->window()->grab().save(workflowOutput_+"/device-large.png");
                zoom->click();
                workflowCase("device-preview-restored",viewport->window()==layerDialog_&&
                    zoom->isVisible()&&!zoom->property("expanded").toBool());
                auto* deviceView=static_cast<HullView*>(viewport);
                auto* selector=deviceView->parentWidget()->findChild<QToolButton*>("HullSelectionMode");
                workflowCase("preview-local-modes",selector&&selector->menu()->actions().size()==4&&
                    !layers_->findChild<QCheckBox*>("device_preview_net"));
                key(deviceView,Qt::Key_2);workflowCase("preview-edge-mode",deviceView->selectionKind()==HullEntity::Edge);
                key(deviceView,Qt::Key_3);workflowCase("preview-face-mode",deviceView->selectionKind()==HullEntity::Face);
                key(deviceView,Qt::Key_1);workflowCase("preview-point-mode",deviceView->selectionKind()==HullEntity::Point);
                const auto sendEdit=deviceView->onPointsMoved;
                QVector<fs::PointMove> changed;
                deviceView->onPointsMoved=[&](auto moves){changed=moves;};
                workflowCase("preview-no-selection",deviceView->selectedPoints().isEmpty()&&deviceView->selectedEntities().isEmpty());
                deviceView->setProjection(HullProjection::Plan);deviceView->fit();
                const auto pivot=deviceView->project(fs::arr::xyz(parts.begin().value().toObject()));
                const auto handle=[&](QPointF from,QPointF to){
                    changed={};
                    for(auto kind:{QEvent::MouseButtonPress,QEvent::MouseMove,QEvent::MouseButtonRelease}){
                        const auto pt=kind==QEvent::MouseButtonPress?from:to;
                        QMouseEvent e(kind,pt,deviceView->mapToGlobal(pt),kind==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                            kind==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(deviceView,&e);
                    }
                    return !changed.isEmpty();
                };
                const auto corner=deviceView->projectControlPoint(1);
                const auto opposite=deviceView->projectControlPoint(4);
                const auto mid=(corner+deviceView->projectControlPoint(2))*.5;
                key(deviceView,Qt::Key_4);
                handle(pivot,pivot);
                const auto submitObject=deviceView->onMoveEquipment;
                QJsonObject placement;
                deviceView->onMoveEquipment=[&](const auto&,const auto& next){placement=next;};
                for(auto code:{Qt::Key_G,Qt::Key_S,Qt::Key_R}){
                    placement={};key(deviceView,code);
                    if(code==Qt::Key_R)handle(pivot+QPointF(57,0),pivot+QPointF(0,57));
                    else handle(pivot+QPointF(14,0),pivot+QPointF(39,0));
                    workflowCase("device-whole-"+QString(QChar(code)),!placement.isEmpty()&&changed.isEmpty());
                }
                deviceView->onMoveEquipment=submitObject;
                key(deviceView,Qt::Key_2);
                handle(mid,mid);handle(mid,mid);
                auto* info=deviceView->findChild<QLabel*>("EntityCount");
                workflowCase("preview-edge-details",info&&info->isVisible()&&info->text()=="2");
                if(info&&info->isVisible())deviceView->grab().save(workflowOutput_+"/edge-properties.png");
                deviceView->setSelectedEntities({});
                handle(mid+QPointF(0,16),mid-QPointF(0,16));
                workflowCase("preview-edge-stroke",!deviceView->selectedEntities().empty());
                key(deviceView,Qt::Key_3);
                handle(pivot,pivot);
                workflowCase("preview-face-details",info&&info->isVisible()&&info->text()=="4");
                if(info&&info->isVisible())deviceView->grab().save(workflowOutput_+"/face-properties.png");
                deviceView->setSelectedEntities({});
                handle(pivot-QPointF(20,0),pivot+QPointF(20,0));
                workflowCase("preview-face-stroke",!deviceView->selectedEntities().empty());
                key(deviceView,Qt::Key_1);
                handle(corner,corner);
                auto* coordinates=deviceView->findChild<QWidget*>("PointCoordinatePopup");
                workflowCase("preview-point-edit",deviceView->selectedPoints().size()==1&&coordinates&&coordinates->isVisible()&&
                    coordinates->property("point_id").toULongLong()==*deviceView->selectedPoints().begin()&&
                    coordinates->findChildren<QDoubleSpinBox*>().size()==3);
                auto* ranges=layers_->findChild<QComboBox*>("object_scope");
                auto* directions=layers_->findChild<QComboBox*>("object_projection");
                auto inside=[&](QWidget* widget){return QRect(deviceView->mapFromGlobal(widget->mapToGlobal(QPoint())),widget->size());};
                workflowCase("preview-toolbar-inside",ranges&&directions&&ranges->isHidden()&&directions->isHidden()&&
                    selector->isVisible()&&zoom->isVisible()&&deviceView->rect().contains(inside(selector))&&
                    deviceView->rect().contains(inside(zoom))&&!inside(selector).intersects(inside(zoom))&&!layers_->findChild<QWidget*>("device_face_color"));
                const auto area=QRectF(corner,opposite).normalized().adjusted(-10,-10,10,10);
                handle(area.topLeft(),area.bottomRight());
                workflowCase("preview-point-box",deviceView->selectedPoints().size()==8&&coordinates&&!coordinates->isVisible());
                key(deviceView,Qt::Key_S);
                workflowCase("preview-scale",handle(pivot+QPointF(14,0),pivot+QPointF(78,0)));
                workflowCase("preview-scale-count",changed.size()==8);
                key(deviceView,Qt::Key_R);
                workflowCase("preview-rotate",handle(pivot+QPointF(57,0),pivot+QPointF(0,57)));
                key(deviceView,Qt::Key_G);
                workflowCase("preview-move",handle(pivot+QPointF(14,0),pivot+QPointF(39,0)));
                deviceView->onPointsMoved=sendEdit;
                key(deviceView,Qt::Key_S);
                workflowStage_=395;handle(pivot+QPointF(14,0),pivot+QPointF(78,0));
                if(!session_.busy())throw std::runtime_error("Scale not submitted");
                workflowCase("preview-holds-scale",deviceView->snapshot()->arrangement["types"].toObject().begin().value().toObject()["length"]==1.);
                return;
            }
            case 395:{
                workflowCase("scale-committed",types.begin().value().toObject()["length"]==1.);
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                key(view,Qt::Key_4);key(view,Qt::Key_G);
                view->fit();
                const auto origin=fs::arr::xyz(parts.begin().value().toObject());
                workflowArtifacts_["wholeBefore"]=origin.x;
                const auto pivot=view->project(origin);
                mouse(view,pivot.toPoint());
                QApplication::setActiveWindow(layerDialog_);
                auto* modes=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("object_projection"));
                auto* ranges=static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("object_scope"));
                for(auto* group:{ranges,modes})for(int i=0;i<group->count();++i){
                    auto* button=group->option(i);
                    button->setFocus();button->click();
                    bool ok=view->hasFocus();
                    for(auto code:{Qt::Key_S,Qt::Key_R,Qt::Key_G}){
                        if(view->hasFocus())key(view,code);
                        auto* unit=view->findChild<QLabel*>("TransformUnitX");
                        ok=ok&&unit&&unit->isVisible()&&unit->text()==(code==Qt::Key_R?"°":code==Qt::Key_S?"%":"mm");
                    }
                    workflowCase(group->objectName()+"-focus-"+QString::number(i),ok);
                }
                ranges->option(0)->click();modes->option(1)->click();
                view->grab().save(workflowOutput_+"/whole-object.png");
                workflowStage_=379;
                auto* field=view->findChild<QDoubleSpinBox*>("TransformDeltaX");
                if(!field||!field->isVisible())throw std::runtime_error("Missing object transform field");
                auto* panel=view->findChild<QWidget*>("TransformValueEditor");
                workflowCase("object-editor-clears-handles",panel&&!panel->geometry().intersects(QRect(pivot.toPoint()-QPoint(80,80),QSize(161,161))));
                field->setFocus();field->selectAll();
                for(auto ch:QStringLiteral("25")){
                    QKeyEvent press(QEvent::KeyPress,0,Qt::NoModifier,QString(ch));
                    QApplication::sendEvent(field,&press);
                }
                key(field,Qt::Key_Return);
                if(!session_.busy())throw std::runtime_error("Whole object move did not start");
                workflowCase("whole-object-holds-position",fs::arr::xyz(view->snapshot()->arrangement["parts"].toObject().begin().value().toObject()).x!=origin.x);
                return;
            }
            case 379:
                workflowCase("whole-object-committed",std::abs(fs::arr::xyz(parts.begin().value().toObject()).x-workflowArtifacts_["wholeBefore"].toDouble()-.025)<1e-8);
                session_.undo();return;
            case 380:
                workflowCase("whole-object-restored",fs::arr::xyz(parts.begin().value().toObject()).x==workflowArtifacts_["wholeBefore"].toDouble());
                static_cast<StudioOptionButtons*>(layers_->findChild<QComboBox*>("object_projection"))->option(0)->click();
                key(layers_->findChild<QWidget*>("device_preview"),Qt::Key_1);
                workflowArtifacts_["originalGz"]=types.begin().value().toObject()["gz"];
                workflowStage_=718;
                number("equipment_gz",103.125);return;
            case 718:{
                const auto seat=parts.begin().value().toObject();
                const auto base=fs::arr::xyz(seat),cg=fs::arr::load(a,seat).center;
                auto* coords=layers_->findChild<QTableWidget*>("device_coordinates");
                const double metres[]={base.x,base.y,base.z,cg.x,cg.y,cg.z};
                bool valid=coords->horizontalHeaderItem(0)->text().contains("(mm)");
                for(int i=0;i<6;++i)
                    valid&=std::abs(coords->item(i/3,i%3+1)->text().toDouble()-metres[i]*1000.)<.000501;
                workflowCase("device-coordinates-mm",valid);
                workflowCase("device-local-cg-mm",std::abs(types.begin().value().toObject()["gz"].toDouble()-.103125)<1.e-10&&
                    layers_->findChild<QDoubleSpinBox*>("equipment_gz")->value()==103.125);
                const auto originalSize=layerDialog_->size();
                layerDialog_->grab().save(workflowOutput_+"/object-mm.png");
                layerDialog_->resize(1100,840);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                layerDialog_->grab().save(workflowOutput_+"/object-mm-narrow.png");
                layerDialog_->resize(originalSize);
                objectUnits("m");
                workflowCase("object-metres-live",coords->horizontalHeaderItem(0)->text().contains("(m)")&&
                    std::abs(coords->item(0,3)->text().toDouble()-base.z)<.000501&&
                    layers_->findChild<QDoubleSpinBox*>("equipment_gz")->value()==.103&&!session_.busy());
                layerDialog_->grab().save(workflowOutput_+"/object-metres.png");
                objectUnits("mm");
                workflowCase("object-unit-precision",layers_->findChild<QDoubleSpinBox*>("equipment_gz")->value()==103.125&&!session_.busy());
                session_.undo();return;
            }
            case 719:
                workflowCase("device-local-cg-mm-undo",types.begin().value().toObject()["gz"]==workflowArtifacts_["originalGz"]);
                workflowStage_=396;
                layers_->findChild<QComboBox*>("device_weight_mode")->setCurrentIndex(0);return;
            case 396:
                number("equipment_density",1000.);return;
            case 397:{
                const auto t=types.begin().value().toObject();
                workflowCase("device-density",std::abs(t["kg"].toDouble()-300.)<.001&&t["gz"]==.25);
                auto* result=layers_->findChild<QLabel*>("equipment_calculated_mass");
                auto* pencil=layers_->findChild<QDoubleSpinBox*>("equipment_density")->findChild<QWidget*>("studio_numeric_pencil");
                workflowCase("object-pencil-density",pencil&&pencil->isVisible()&&result&&!result->findChild<QWidget*>("studio_numeric_pencil"));
                workflowCase("density-live-mass",result&&result->isVisible()&&result->text()=="300.000");
                workflowCase("density-only",!layers_->findChild<QTableWidget*>("device_weight")->isVisible()&&
                    layers_->findChild<QTableWidget*>("device_coordinates")->isVisible());
                layerDialog_->grab().save(workflowOutput_+"/device-density.png");
                session_.undo();return;
            }
            case 398:session_.undo();return;
            case 399:workflowStage_=712;session_.undo();return;
            case 712:{
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                view->setProjection(HullProjection::Perspective);view->fit();view->setSelectedPoints({});
                key(view,Qt::Key_1);
                const auto at=view->projectControlPoint(1).toPoint();
                mouse(view,at);mouse(view,at);
                auto* popup=view->findChild<QWidget*>("PointCoordinatePopup");
                auto* type=popup?popup->findChild<QComboBox*>():nullptr;
                if(!type||!type->isVisible()||!type->isEnabled())throw std::runtime_error("No editable object vertex type");
                workflowArtifacts_["propertyId"]=popup->property("point_id").toInt();
                view->grab().save(workflowOutput_+"/vertex-properties.png");
                type->setCurrentIndex(3);type->activated(3);return;
            }
            case 713:case 714:case 715:{
                const auto id=workflowArtifacts_["propertyId"].toInt();
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                const int expected=stage==714?0:3;
                workflowCase(stage==713?"preview-vertex-type":stage==714?"preview-vertex-type-undo":"preview-vertex-type-redo",
                    view->snapshot()&&id>0&&view->snapshot()->points.at(id-1).vertexType==expected);
                if(stage==714)session_.redo();
                else if(stage==715)session_.save(workflowOutput_+"/vertex-type.fbm");
                else session_.undo();
                return;
            }
            case 716:workflowStage_=390;session_.undo();return;
            case 717:{
                const auto id=QString::number(workflowArtifacts_["propertyId"].toInt());
                workflowCase("preview-vertex-type-reopen",types.size()==1&&
                    types.begin().value().toObject()["vertexProperties"].toObject()[id].toObject()["type"]==3);
                finishWorkflow();return;
            }
            case 390:{
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                view->setProjection(HullProjection::Perspective);view->fit();
                view->setSelectedPoints({});
                mouse(view,view->projectControlPoint(1).toPoint());
                if(view->selectedPoints().size()!=1)throw std::runtime_error("Missing vertex selection");
                const auto vertex=*view->selectedPoints().begin();
                QJsonArray old;
                for(auto pt:view->snapshot()->points)old.append(pt.position.x);
                workflowArtifacts_["vertexBefore"]=old;
                workflowArtifacts_["vertexId"]=int(vertex);
                layerDialog_->grab().save(workflowOutput_+"/device-vertex.png");
                auto* popup=view->findChild<QWidget*>("PointCoordinatePopup");
                if(!popup||!popup->isVisible())throw std::runtime_error("Missing device point coordinates");
                auto* direction=layers_->findChild<QComboBox*>("object_projection");
                bool correctAxes=true;
                for(int i:{1,2,3,0}){
                    direction->setCurrentIndex(i);
                    const int hidden[]={-1,2,1,0};
                    for(auto* f:popup->findChildren<QDoubleSpinBox*>())
                        correctAxes&=f->isVisible()==(f->property("point_popup_axis").toInt()!=hidden[i]);
                }
                workflowCase("preview-coordinate-projections",correctAxes);
                QDoubleSpinBox* x=nullptr;
                const ModelingLengthUnit unit{"mm",view->snapshot()->units=="imperial"?304.8:1000.};
                for(auto* f:popup->findChildren<QDoubleSpinBox*>())if(f->property("point_popup_axis").toInt()==0)x=f;
                if(!x||!x->isVisible()||x->isReadOnly())throw std::runtime_error("Missing editable X coordinate");
                workflowCase("preview-coordinate-value",x->suffix()==unit.suffix()&&
                    std::abs(x->value()-unit.display(old.at(vertex-1).toDouble()))<.000501);
                x->setValue(unit.display(old.at(vertex-1).toDouble()+.025));return;
            }
            case 391:{
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                auto old=workflowArtifacts_["vertexBefore"].toArray();
                bool correct=types.begin().value().toObject()["shape"]=="mesh"&&view->snapshot()->points.size()==old.size();
                for(auto pt:view->snapshot()->points){
                    const double delta=int(pt.id)==workflowArtifacts_["vertexId"].toInt()?.025:0;
                    correct&=std::abs(pt.position.x-old.at(pt.id-1).toDouble()-delta)<1e-6;
                }
                workflowCase("vertex-only-commit",correct);
                QApplication::setActiveWindow(layerDialog_);view->setFocus();
                key(view,Qt::Key_Z,Qt::ControlModifier);return;
            }
            case 392:
            case 393:{
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                const int i=workflowArtifacts_["vertexId"].toInt()-1;
                const double expected=workflowArtifacts_["vertexBefore"].toArray().at(i).toDouble()+(stage==393?.025:0);
                workflowCase(stage==392?"device-vertex-key-undo":"device-vertex-large-redo",
                    view->snapshot()&&std::abs(view->snapshot()->points.at(i).position.x-expected)<1e-6,
                    QString("window %4 snapshot %5, actual %1 expected %2, shape %3").arg(view->snapshot()?view->snapshot()->points.at(i).position.x:0).arg(expected).arg(types.begin().value().toObject()["shape"].toString()).arg(view->window()->objectName()).arg(bool(view->snapshot())));
                view->parentWidget()->findChild<QToolButton*>("object_fullscreen")->click();
                workflowCase(stage==392?"enlarged-geometry":"restored-geometry",bool(view->snapshot())&&
                    (stage==392?view->window()->objectName()=="device_preview_large":view->window()==layerDialog_),view->window()->objectName());
                QApplication::setActiveWindow(view->window());view->setFocus();
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                key(view,Qt::Key_Z,stage==392?Qt::ControlModifier|Qt::ShiftModifier:Qt::ControlModifier);
                workflowCase(stage==392?"expanded-key-start":"restored-key-start",session_.busy(),
                    QString("window %1 active %2 redo %3").arg(view->window()->objectName()).arg(view->window()->isActiveWindow()).arg(redo_->isEnabled()));
                return;
            }
            case 394:{
                auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"))->setProjection(HullProjection::Perspective);
                auto* device=tree->topLevelItem(0);
                if(!device)throw std::runtime_error("Missing device row");
                mouse(tree->viewport(),tree->viewport()->rect().bottomLeft()+QPoint(10,-6));
                workflowCase("tree-blank-keeps-object",tree->selectedItems()==QList<QTreeWidgetItem*>{device}&&
                    layers_->findChild<QWidget*>("device_preview")->isVisible());
                QApplication::setActiveWindow(window());
                for(auto* view:views_)if(view->onPickEquipment){view->onPickEquipment({},false);break;}
                workflowCase("tree-outside-keeps-object",tree->selectedItems()==QList<QTreeWidgetItem*>{device}&&
                    layers_->findChild<QWidget*>("device_preview")->isVisible());
                QApplication::setActiveWindow(layerDialog_);
                workflowCase("tree-delete-each-row",tree->itemWidget(device,1)&&tree->itemWidget(device,1)->isEnabled());
                workflowArtifacts_["before-layer-drag"]=a;
                tab(0);
                auto* trash=layerButton("delete",m->layers.front().id);
                if(!trash||!trash->isEnabled())throw std::runtime_error("Missing empty layer trash");
                workflowStage_=366;mouse(trash,trash->rect().center());
                if(!session_.busy())throw std::runtime_error("Layer delete did not start");
                return;
            }
            case 366:
                workflowCase("tree-delete-only-empty-row",m->layers.size()==1&&parts==workflowArtifacts_["before-layer-drag"].toObject()["parts"].toObject());
                session_.undo();return;
            case 367:
                workflowCase("tree-delete-empty-row-undo",m->layers.size()==2&&a==workflowArtifacts_["before-layer-drag"].toObject());
                layers_->selectEquipment(parts.keys().front());workflowStage_=302;
                number("equipment_kg",22.5);return;
            case 302:{
                const auto ids=layers_->findChild<QWidget*>("device_preview");
                const auto id=static_cast<HullView*>(ids)->snapshot()->arrangement["parts"].toObject().keys().first();
                auto next=a,placed=parts,item=placed.value(id).toObject();
                item["y"]=.6;placed[id]=item;next["parts"]=placed;
                views_.front()->onMoveEquipment(*m,next);return;
            }
            case 303:
                workflowStage_=387;
                if(!copyModelSelection()||!pasteModelSelection(views_.front(),views_.front()->rect().center()))
                    throw std::runtime_error("Device clipboard failed");
                return;
            case 387:
                workflowCase("device-clipboard",parts.size()==2&&types.size()==2);
                session_.undo();return;
            case 388:
                layers_->selectEquipment(parts.keys().first());
                workflowStage_=370;click("equipment_symmetry");return;
            case 370:{
                const auto combined=fs::arr::totals(a);
                workflowCase("equipment-symmetry-on",parts.size()==2&&combined.kg==45&&std::abs(combined.center.y)<1e-9);
                click("equipment_symmetry");return;
            }
            case 371:
                workflowCase("equipment-symmetry-off",parts.size()==1&&fs::arr::totals(a).kg==22.5);
                workflowStage_=304;click("equipment_mirror");return;
            case 304:{
                auto l=fs::arr::totals(a);
                workflowCase("equipment-mirror-shares-type",parts.size()==2&&types.size()==1&&l.kg==45&&std::abs(l.center.y)<1e-9);
                number("equipment_kg",26);return;
            }
            case 305:
                workflowCase("equipment-linked-weight",fs::arr::totals(a).kg==52);
                layerDialog_->grab().save(workflowOutput_+"/equipment.png");
                click("equipment_detach");return;
            case 306:
                workflowStage_=372;
                layers_->selectEquipment(parts.keys().first());
                layers_->selectEquipment(parts.keys().last(),true);
                workflowCase("equipment-multi-detached",types.size()==2);
                click("equipment_link");return;
            case 372:
                workflowCase("equipment-link-existing",parts.size()==2&&types.size()==1);
                layers_->selectEquipment(parts.keys().first());
                click("equipment_related",false);
                workflowCase("equipment-highlight-related",layers_->findChild<QTreeWidget*>("object_tree")->selectedItems().size()==2);
                layers_->selectEquipment(parts.keys().first());
                click("equipment_detach");return;
            case 373:workflowStage_=307;number("equipment_kg",30);return;
            case 307:
                workflowCase("equipment-detached-weight",types.size()==2&&fs::arr::totals(a).kg==56);
                click("equipment_copy");return;
            case 308:
                for(auto it=parts.begin();it!=parts.end();++it){
                    if(parts.size()==3&&it.value().toObject()["name"].toString().endsWith(" · 3"))workflowArtifacts_["duplicateId"]=it.key();
                }
                workflowCase("equipment-independent-copy",parts.size()==3&&types.size()==3);
                session_.undo();return;
            case 309:
                workflowCase("equipment-undo",parts.size()==2);
                session_.redo();return;
            case 389:
                workflowCase("viewport-delete-selection",parts.size()==1&&types.size()==1);
                workflowStage_=310;session_.undo();return;
            case 310:{
                if(!workflowArtifacts_.contains("deleteChecked")){
                    workflowCase("equipment-redo",parts.size()==3);
                    workflowArtifacts_["deleteChecked"]=true;
                    layerDialog_->hide();
                    auto* canvas=selectionModeView();
                    canvas->setSelectionKind(HullEntity::Equipment);
                    layers_->selectEquipment(parts.keys().first());
                    layers_->selectEquipment(parts.keys().last(),true);
                    workflowStage_=389;key(canvas,Qt::Key_Delete);
                    if(!session_.busy())throw std::runtime_error("Viewport Delete did not start");
                    return;
                }
                workflowCase("viewport-delete-undo",parts.size()==3&&types.size()==3);
                layerDialog_->show();
                layers_->selectEquipment({});
                auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                for(QTreeWidgetItemIterator it(tree);*it;++it){
                    if((*it)->data(0,Qt::UserRole+2).toString()!=workflowArtifacts_["duplicateId"].toString())continue;
                    auto* button=tree->itemWidget(*it,1);
                    mouse(button,button->rect().center());
                    if(!session_.busy())throw std::runtime_error("Row delete did not start");
                    return;
                }
                throw std::runtime_error("Missing duplicate device row");
            }
            case 311:{
                workflowCase("equipment-deleted-definition-cleaned",parts.size()==2&&types.size()==2);
                layers_->selectEquipment({});
                auto* view=views_.front();
                for(auto* v:views_)if(v->projection()==HullProjection::Plan)view=v;
                view->setSelectionKind(HullEntity::Equipment);view->finishPresentation();
                const auto first=parts.begin().value().toObject();
                auto p=fs::arr::xyz(first);const double u=fs::arr::metres(*m);
                auto at=view->project({p.x/u,p.y/u,p.z/u});
                auto send=[&](QEvent::Type type,QPointF pos,Qt::MouseButton btn,Qt::MouseButtons down){
                    QMouseEvent e(type,pos,view->mapToGlobal(pos),btn,down,Qt::NoModifier);
                    QApplication::sendEvent(view,&e);
                };
                const auto drag=[&](QPointF start,QPointF end){
                    send(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
                    send(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
                    send(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
                };
                view->setControlNetVisible(false);key(view,Qt::Key_G);
                drag(at,at+QPointF(9,0));
                workflowCase("equipment-body-only-selects",!session_.busy()&&selectedDevices_.size()==1);
                auto contextAt=[&](QPoint pos,bool object){
                    QContextMenuEvent event(QContextMenuEvent::Mouse,pos,view->mapToGlobal(pos));
                    QApplication::sendEvent(view,&event);
                    for(auto* popup:view->findChildren<QMenu*>(QString{},Qt::FindDirectChildrenOnly)){
                        if(!popup->isVisible())continue;
                        bool copy=false,pdf=false;
                        for(auto* action:popup->actions()){
                            copy|=action->objectName()=="equipment_copy";
                            pdf|=action->property("view_operation")=="export_pdf";
                        }
                        popup->grab().save(workflowOutput_+(object?"/object-context.png":"/background-context.png"));
                        popup->close();
                        return copy==object&&pdf!=object;
                    }
                    return false;
                };
                workflowCase("object-context-only",contextAt(at.toPoint(),true));
                workflowCase("background-context-only",contextAt({5,5},false));
                const auto ring=at+QPointF(14,0);
                drag(ring,ring+QPointF(9,0));
                workflowCase("equipment-net-off-no-handles",!session_.busy());
                layers_->selectEquipment(parts.keys().first());
                view->setControlNetVisible(true);
                drag(at,at+QPointF(9,0));
                workflowCase("equipment-body-no-move-with-net",!session_.busy());
                layers_->selectEquipment(parts.keys().first());
                auto submit=view->onMoveEquipment;
                QJsonObject preview;
                view->onMoveEquipment=[&](const fs::ModelSnapshot&,const QJsonObject& edits){preview=edits;};
                key(view,Qt::Key_S);
                view->grab().save(workflowOutput_+"/device-scale.png");
                drag(ring,ring+QPointF(64,0));
                const auto type=first["type"].toString();
                const auto size=preview["types"].toObject()[type].toObject();
                workflowCase("equipment-scale-handle",size["length"].toDouble()==2*types[type].toObject()["length"].toDouble());
                preview={};key(view,Qt::Key_R);
                view->grab().save(workflowOutput_+"/device-rotate.png");
                drag(at+QPointF(57,0),at+QPointF(0,57));
                const double angle=preview["parts"].toObject()[parts.keys().first()].toObject()["rz"].toDouble();
                workflowCase("equipment-rotation-handle",std::abs(std::abs(angle)-90)<.01);
                view->onMoveEquipment=submit;key(view,Qt::Key_G);
                view->grab().save(workflowOutput_+"/device-move.png");
                drag(ring,ring+QPointF(9,0));
                if(!session_.busy())throw std::runtime_error("Equipment move handle did not commit");
                return;
            }
            case 312:{
                const auto partsList=parts.keys();
                workflowCase("equipment-drag-one-only",parts.size()==2&&parts[partsList[0]].toObject()["x"]!=parts[partsList[1]].toObject()["x"]);
                tab(0);layers_->setSelectedLayerId(m->layers.front().id);
                layers_->findChild<QComboBox*>("layer_fixed_weight")->setCurrentIndex(1);return;
            }
            case 313:number("equipment_fkg",12);return;
            case 314:{
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                auto* readings=layers_->findChild<QTableWidget*>("layer_measurements_table");
                workflowCase("layer-center-group",studioSpreadsheetHeading(readings,2)==QString(uiText("重心"))+" (m) X"&&
                    studioSpreadsheetHeading(readings,4)==QString(uiText("重心"))+" (m) Z"&&
                    readings->horizontalHeader()->height()>=2*readings->fontMetrics().height());
                readings->setCurrentCell(0,0,QItemSelectionModel::ClearAndSelect);
                auto press=[](QWidget* target){
                    const QPointF pos(1,1);
                    QMouseEvent e(QEvent::MouseButtonPress,pos,target->mapToGlobal(pos),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(target,&e);
                };
                QToolButton button(layerDialog_);press(&button);
                workflowCase("table-button-keeps-selection",readings->selectionModel()->hasSelection());
                QLabel blank(layerDialog_);press(&blank);
                workflowCase("table-outside-clears-selection",!readings->selectionModel()->hasSelection()&&readings->currentRow()==0);
                layerDialog_->grab().save(workflowOutput_+"/layer-center.png");
                const auto normal=layerDialog_->size();
                layerDialog_->resize(820,610);
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                layerDialog_->grab().save(workflowOutput_+"/layer-center-narrow.png");
                int marks=0;
                for(auto* pen:readings->findChildren<QWidget*>("studio_numeric_pencil"))
                    if(pen->isVisibleTo(readings)){
                        auto* line=qobject_cast<QLineEdit*>(pen->parentWidget());
                        auto* box=line?qobject_cast<QDoubleSpinBox*>(line->parentWidget()):nullptr;
                        if(box&&!box->hasFrame()&&!line->hasFrame())++marks;
                    }
                workflowCase("layer-pencil-manual",marks==4,QString::number(marks));
                layerDialog_->resize(normal);
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                workflowCase("fixed-layer-and-equipment-total",fs::arr::totals(a).kg==68);
                auto* list=layers_->findChild<QListWidget*>("layer_list");
                dragRow(list,list->visualItemRect(list->item(1)).center(),list->visualItemRect(list->item(0)).center());
                if(!session_.busy())throw std::runtime_error("Failed to move child layer");
                return;
            }
            case 315:{
                auto* tree=layers_->findChild<QTreeWidget*>("layer_tree");
                auto* parent=tree->topLevelItem(0);
                auto* child=parent->child(0);
                if(!child)throw std::runtime_error("Missing nested layer");
                const auto top=tree->visualItemRect(parent).center(),sub=tree->visualItemRect(child).center();
                dragRow(tree,top,sub);
                workflowCase("layer-drop-rejects-cycle",!session_.busy());
                workflowStage_=362;dragRow(tree,sub,tree->viewport()->rect().bottomLeft()+QPoint(20,-15));
                if(!session_.busy())throw std::runtime_error("Drop to top level failed");
                return;
            }
            case 362:
                workflowCase("layer-drop-to-root",a["parents"].toObject().isEmpty());
                session_.undo();return;
            case 363:
                workflowStage_=316;
                workflowCase("layer-hierarchy-visible",layers_->findChild<QTreeWidget*>("layer_tree")->topLevelItemCount()==m->layers.size()-1);
                layers_->setSelectedLayerId(m->layers.front().id);
                workflowCase("equipment-export-csv",saveArrangementList(m,workflowOutput_+"/equipment.csv").isEmpty());
                layerDialog_->grab().save(workflowOutput_+"/equipment-tree.png");
                grab().save(workflowOutput_+"/equipment-views.png");
                workflowArtifacts_["arrangement"]=a;
                session_.save(workflowOutput_+"/equipment.fbm");return;
            case 316:session_.load(workflowOutput_+"/equipment.fbm");return;
            case 317:{
                workflowCase("equipment-survives-reopen",a==workflowArtifacts_["arrangement"]&&fs::arr::totals(a).kg==68);
                captureWorkflow("equipment-reopened");
                QWidget holder;QUndoStack history;
                const QJsonObject book{{"version",4},{"shared_items",QJsonArray{fs::loading::solidItem({"Base",1.,2.,0.,1.})}},
                    {"cases",QJsonArray{QJsonArray{"Case A",QJsonArray{}},QJsonArray{"Case B",QJsonArray{}}}},{"criteria",QJsonArray{}}};
                loadingEditor::Workspace editor(&holder,book,history,session_.model(),{},[](auto){},[](auto){});
                auto* toggle=holder.findChild<QCheckBox*>("include_arrangement");
                if(!toggle||toggle->isHidden())throw std::runtime_error("Missing load switch");
                workflowCase("equipment-loading-opt-in",editor.effectiveBook(book)==book);
                toggle->click();
                const auto cases=fs::loading::parse(editor.effectiveBook(book));
                const auto g=fs::arr::totals(a).center;
                workflowCase("equipment-loading-both-cases",cases.size()==2&&std::abs(cases.front().mass-1.068)<1e-8&&
                    std::abs(cases.back().mass-1.068)<1e-8&&std::abs(cases.front().gravity({0,0,1}).x-(2+.068*g.x)/1.068)<1e-7);
                toggle->click();workflowCase("equipment-loading-no-duplicate",editor.effectiveBook(book)==book);
                openLayers();layers_->setSelectedLayerId(m->layers.front().id);
                workflowCase("no-layer-transform-form",!layers_->findChild<QWidget*>("equipment_deltax"));
                workflowArtifacts_["start_x"]=m->points.front().position.x;
                layers_->onTransformLayers(*m,{{"action","move"},{"values",QJsonArray{1.25,0,0}},{"layer_id",double(m->layers.front().id)}});return;
            }
            case 318:{
                const auto before=fs::arr::totals(workflowArtifacts_["arrangement"].toObject());
                workflowCase("layer-move-includes-hull-child-cg",std::abs(m->points.front().position.x-workflowArtifacts_["start_x"].toDouble()-1.25)<1e-6&&
                    parts==workflowArtifacts_["arrangement"].toObject()["parts"].toObject()&&std::abs(fs::arr::totals(a).center.x-before.center.x-1.25*12/68)<1e-7);
                workflowStage_=376;
                key(layers_,Qt::Key_S,Qt::ControlModifier);
                if(!session_.busy())throw std::runtime_error("Layer window Ctrl+S did not save");
                return;
            }
            case 376:
                workflowCase("layer-window-save",!session_.modified()&&session_.sourcePath()==workflowOutput_+"/equipment.fbm");
                workflowStage_=319;session_.undo();return;
            case 319:
                layers_->setObjectPage(true);
                workflowStage_=377;
                key(layers_->findChild<QWidget*>("device_preview"),Qt::Key_S,Qt::ControlModifier);
                if(!session_.busy())throw std::runtime_error("Object canvas Ctrl+S did not save");
                return;
            case 377:
                workflowCase("object-canvas-save",!session_.modified()&&session_.sourcePath()==workflowOutput_+"/equipment.fbm");
                layers_->setObjectPage(false);workflowStage_=320;
                workflowCase("layer-move-atomic-undo",a==workflowArtifacts_["arrangement"]&&m->points.front().position.x==workflowArtifacts_["start_x"].toDouble());
                layers_->onTransformLayers(*m,{{"action","rotate"},{"values",QJsonArray{0,0,90}},{"layer_id",double(m->layers.front().id)}});return;
            case 320:{
                const auto before=fs::arr::xyz(workflowArtifacts_["arrangement"].toObject()["weights"].toObject().begin().value().toObject(),"g");
                const auto after=fs::arr::xyz(a["weights"].toObject().begin().value().toObject(),"g");
                workflowCase("object-independent-of-layer-rotation",parts==workflowArtifacts_["arrangement"].toObject()["parts"].toObject());
                workflowCase("layer-rotation-updates-cg",std::abs(before.x-after.y)<1e-7&&std::abs(before.y+after.x)<1e-7);
                session_.undo();return;
            }
            case 321:
                workflowArtifacts_["old_faces"]=int(m->faces.size());
                layers_->selectEquipment({});layers_->setSelectedLayerId(m->layers.front().id);
                if(!copyModelSelection(true)||!pasteModelSelection(views_.front(),views_.front()->rect().center()+QPoint(20,15)))
                    throw std::runtime_error("Layer clipboard failed");
                return;
            case 322:
                workflowCase("layer-copy-no-object-duplication",m->faces.size()==2*workflowArtifacts_["old_faces"].toInt()&&
                    m->layers.size()==4&&parts.size()==2&&types.size()==2&&a["parents"].toObject().size()==2&&fs::arr::totals(a).kg==80);
                session_.undo();return;
            case 323:
                workflowCase("layer-copy-undo-restores-original",a==workflowArtifacts_["arrangement"]&&m->layers.size()==2);
                layerDialog_->close();
                if(QFile::exists(workflowOutput_+"/../arrangement/A01-equipment.fbm")){
                    session_.load(workflowOutput_+"/../arrangement/A01-equipment.fbm");return;
                }
                finishWorkflow();return;
            case 324:{
                for(auto* view:views_){view->fit();view->finishPresentation();}
                openLayers();
                if(parts.size()!=2||types.size()!=1)throw std::runtime_error("A01 equipment data lost");
                layers_->setSelectedLayerId(m->layers.front().id);
                layers_->selectEquipment({});
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                auto* plate=qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("thickness"));
                auto* material=qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("material_density"));
                if(plate&&material){
                    plate->interpretText();material->interpretText();
                    workflowCase("a01-layer-full-precision",plate->cleanText()==plate->locale().toString(m->layers.front().thickness,'f',3)&&
                        material->cleanText()==material->locale().toString(m->layers.front().materialDensity,'f',3)&&
                        float(plate->value())==float(m->layers.front().thickness)&&
                        float(material->value())==float(m->layers.front().materialDensity)&&!session_.busy());
                }
                layerDialog_->grab().save(workflowOutput_+"/a01-layer-properties.png");
                layers_->selectEquipment(parts.keys().front());
                workflowCase("a01-seat-mass-and-cg",std::abs(fs::arr::totals(a).kg-2.4)<1e-8&&
                    std::abs(fs::arr::totals(a).center.x-2.35)<1e-8&&std::abs(fs::arr::totals(a).center.z-.305)<1e-8);
                workflowCase("a01-seat-manifest",saveArrangementList(m,workflowOutput_+"/equipment-a01.csv").isEmpty());
                layerDialog_->grab().save(workflowOutput_+"/equipment-a01-panel.png");
                grab().save(workflowOutput_+"/equipment-a01-views.png");
                auto* tree=layers_->findChild<QTreeWidget*>("object_tree");
                auto* parent=tree->currentItem()?tree->currentItem()->parent():nullptr;
                if(!parent)throw std::runtime_error("Missing seat layer");
                auto* eye=qobject_cast<QToolButton*>(tree->itemWidget(parent,2));
                if(!eye)throw std::runtime_error("Missing layer visibility button");
                eye->click();
                if(!session_.busy())throw std::runtime_error("Layer visibility not submitted");
                return;
            }
            case 325:
                workflowCase("a01-hide-group-keeps-both-masses",!parts.begin().value().toObject()["visible"].toBool()&&!parts.begin().value().toObject().contains("layer")&&
                    std::abs(fs::arr::totals(a).kg-2.4)<1e-8);
                session_.undo();return;
            case 326:{
                workflowCase("a01-undo-hide-layer",fs::arr::visibleLayers(*m).contains(parts.begin().value().toObject()["layer"].toInt()));
                tab(0);
                auto* list=layers_->findChild<QListWidget*>("layer_list");
                list->itemWidget(list->item(list->count()-1))->findChild<QToolButton*>()->click();return;
            }
            case 327:{
                auto* tree=layers_->findChild<QTreeWidget*>("layer_tree");
                workflowCase("a01-new-layer-in-list",layers_->findChild<QListWidget*>("layer_list")->count()==m->layers.size()+1&&layers_->selectedLayerId()==m->layers.last().id);
                workflowArtifacts_["mesh-face-count"]=int(m->faces.size());
                workflowArtifacts_["mesh-part-count"]=parts.size();
                workflowStage_=330;
                layers_->openEquipmentDefinition(layers_->selectedLayerId(),true);
                layers_->findChild<QLineEdit*>("equipment_path")->setText(workflowOutput_+"/../console.obj");
                click("equipment_source_apply");
                if(!session_.busy())throw std::runtime_error("Equipment OBJ import rejected");
                return;
            }
            case 330:{
                bool shape=false;
                for(auto v:types){
                    auto t=v.toObject();
                    if(t["shape"]!="mesh")continue;
                    const auto geo=fs::arr::EquipmentMesh::decode(t["mesh"].toString());
                    shape=geo.points.size()==6&&geo.faces.size()==5&&std::abs(t["length"].toDouble()-.6)<1e-6;
                }
                workflowCase("equipment-import-obj",shape&&parts.size()==workflowArtifacts_["mesh-part-count"].toInt()+1
                    &&m->faces.size()==workflowArtifacts_["mesh-face-count"].toInt());
                workflowCase("equipment-embedded-dimensions",!layers_->findChild<QLabel*>("equipment_mesh_info")
                    &&!layers_->findChild<QDoubleSpinBox*>("equipment_length"));
                layerDialog_->grab().save(workflowOutput_+"/equipment-embedded.png");
                grab().save(workflowOutput_+"/equipment-embedded-views.png");
                layers_->openEquipmentDefinition(layers_->selectedLayerId(),true);
                layers_->findChild<QLineEdit*>("equipment_path")->setText(workflowOutput_+"/../bracket.stl");
                layers_->findChild<QCheckBox*>("equipment_file_position")->setChecked(true);
                click("equipment_source_apply");
                if(!session_.busy())throw std::runtime_error("Equipment STL import rejected");
                return;
            }
            case 331:{
                bool correct=false;
                for(auto v:parts){
                    auto p=v.toObject(),t=types[p["type"].toString()].toObject();
                    if(p["name"]=="bracket")correct=t["shape"]=="mesh"&&std::abs(t["width"].toDouble()-.25)<1e-6
                        &&std::abs(p["x"].toDouble()-1.6)<1e-6&&std::abs(p["z"].toDouble()-.12)<1e-6;
                }
                workflowCase("equipment-import-stl-mm",correct&&m->faces.size()==workflowArtifacts_["mesh-face-count"].toInt());
                setSelectionKind(HullEntity::Face);selectEntities(HullEntity::Face,{m->faces.front().id});
                QMenu menu;
                views_.front()->onPopulateContextMenu(menu);
                auto* define=menu.findChild<QAction*>("equipment_define");
                if(!define||!define->isEnabled())throw std::runtime_error("Missing face definition command");
                workflowCase("equipment-context-only",!layers_->findChild<QPushButton*>("equipment_define")&&
                    !layers_->findChild<QPushButton*>("equipment_import")&&!define->icon().isNull());
                define->trigger();
                workflowCase("equipment-definition-preserves-selection",layers_->selectedEquipmentFaces()==QSet<fs::EntityId>{m->faces.front().id});
                layers_->findChild<QLineEdit*>("equipment_source_name")->setText("Canoe panel");
                click("equipment_source_apply");
                if(!session_.busy())throw std::runtime_error("Equipment definition rejected");
                return;
            }
            case 332:{
                bool copy=false;
                for(auto v:parts){
                    auto p=v.toObject(),t=types[p["type"].toString()].toObject();
                    if(p["name"]=="Canoe panel")copy=t["shape"]=="mesh"&&fs::arr::EquipmentMesh::decode(t["mesh"].toString()).faces.size()==1;
                }
                workflowCase("equipment-define-face",copy&&m->faces.size()==workflowArtifacts_["mesh-face-count"].toInt());
                workflowArtifacts_["mesh-layout"]=a;
                session_.save(workflowOutput_+"/embedded.fbm");return;
            }
            case 333:session_.load(workflowOutput_+"/embedded.fbm");return;
            case 334:{
                workflowCase("equipment-embedded-reopen",a==workflowArtifacts_["mesh-layout"].toObject()&&parts.size()==workflowArtifacts_["mesh-part-count"].toInt()+3);
                openLayers();
                QString console;
                for(auto i=parts.begin();i!=parts.end();++i)if(i.value().toObject()["name"]=="console")console=i.key();
                workflowArtifacts_["mount-id"]=console;
                layers_->selectEquipment(console);
                auto* rail=layers_->findChild<QWidget*>("equipment_mount");
                workflowCase("mount-embedded-hidden",rail&&!rail->isVisible()&&!layers_->findChild<QWidget*>("equipment_mount_open"));
                click("object_fullscreen",false);
                workflowCase("mount-left-rail",rail->isVisible()&&rail->mapTo(rail->window(),QPoint{}).x()<10&&rail->width()<260);
                click("mount_pick_target",false);
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                auto* view=static_cast<HullView*>(layers_->findChild<QWidget*>("object_context"));
                if(!view||!view->isVisible())throw std::runtime_error("Missing mounting viewport");
                view->fit();view->finishPresentation();
                auto* mode=layers_->findChild<QButtonGroup*>("mount_mode");
                auto probe=std::make_shared<fs::mount::Probe>();
                auto original=layers_->onMountProbe;
                layers_->onMountProbe=[probe,original](const fs::mount::Probe& p){*probe=p;original(p);};
                auto capture=[&](const char* key,fs::Vec3 pt){
                    auto* btn=layers_->findChild<QToolButton*>(key);
                    if(!btn->isChecked())click(key,false);
                    view->grab().save(workflowOutput_+QString("/mount-candidates-%1-%2.png").arg(mode->checkedId()).arg(key));
                    auto at=view->project(pt);
                    for(auto t:{QEvent::MouseMove,QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                        QMouseEvent e(t,at,view->mapToGlobal(at),t==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                            t==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(view,&e);
                        if(t==QEvent::MouseMove)view->grab().save(workflowOutput_+QString("/mount-hover-%1.png").arg(mode->checkedId()));
                    }
                    if(btn->isChecked())throw std::runtime_error(QString("Snap missed %1").arg(key).toStdString());
                };
                using namespace fs::mount;
                auto near=[](fs::Vec3 a,fs::Vec3 b){return inner(diff(a,b),diff(a,b))<1e-12;};
                const auto p=parts[console].toObject();
                // An off-centre mirrored datum must remain at the pivot even
                // when successive rotations use different vessel axes.
                {
                    auto testPart=p;testPart["mirror"]=true;
                    const Hit source{{.3,-.2,.1},{0,0,1}},target{{1,2,3},{2,-3,4}};
                    bool valid=true;
                    for(auto kind:{Mate::Point,Mate::Face,Mate::Edge,Mate::Axis}){
                        auto handles=handlesFor(kind,target);
                        auto pose=mate(testPart,kind,source,target,.025,true);
                        auto prior=pose;
                        MateOffset offset;
                        int mask=0;
                        for(int i=0;i<6;++i){
                            if(handles.allows(i))mask|=1<<i;
                            offset.adjust(handles,i,i<3?.125:33.);
                        }
                        offset.applyTo(pose,source.point);
                        valid&=mask==(kind==Mate::Point?56:kind==Mate::Face?35:36);
                        valid&=near(fs::arr::world(pose.part,source.point),pose.destination);
                        auto slide=diff(pose.destination,prior.destination);
                        if(kind==Mate::Point)valid&=near(slide,{})&&!near(axes(pose.part)[0],axes(prior.part)[0]);
                        else{
                            const auto n=unitVector(target.normal);
                            valid&=near(axes(pose.part)[2],axes(prior.part)[2]);
                            valid&=kind==Mate::Face?std::abs(inner(n,slide))<1.e-10&&inner(slide,slide)>.01:
                                near(slide,mul(n,.125));
                        }
                    }
                    workflowCase("mount-free-axes-and-mirrored-pivot",valid);
                }
                const auto face=m->faces.front();
                const auto v=m->point(face.points[0])->position,w=m->point(face.points[1])->position;
                fs::Vec3 center{};for(auto k:face.points)center=sum(center,m->point(k)->position);
                center=mul(center,1./face.points.size());
                workflowCase("mount-simple-default",mode&&mode->buttons().size()==4&&!layers_->findChild<QWidget*>("mount_orientation")&&
                    !layers_->findChild<QWidget*>("mount_origin_x")&&!layers_->findChild<QPushButton*>("mount_align")->isEnabled());
                workflowCase("mount-square-controls",mode->button(0)->width()==mode->button(0)->height()&&
                    mode->button(0)->width()>=80&&mode->button(0)->size()==layers_->findChild<QToolButton*>("mount_pick_target")->size());
                view->window()->grab().save(workflowOutput_+"/mount-point.png");
                capture("mount_pick_target",v);
                workflowCase("mount-hull-point",near(probe->destination,v)&&probe->preview["rz"]==p["rz"]);
                {
                    // Dense strips model the shared seams of a sampled platform.
                    // Only the pick data is injected; the surrounding hull is drawn as usual.
                    const auto originalOptions=view->property("interiorOptions").value<fs::ga::ViewOptions>();
                    auto options=originalOptions;
                    auto scene=originalOptions.scene?std::make_shared<fs::ga::Interior>(*originalOptions.scene)
                                                   :std::make_shared<fs::ga::Interior>();
                    if(!scene->design)scene->design=std::make_shared<fs::ga::Design>();
                    scene->document=m->documentId;scene->revision=m->revision;
                    scene->faces.clear();
                    const QString panel="dense-pick-platform";
                    scene->panels.insert(panel,fs::ga::Part{});
                    constexpr int strips=220,span=160;
                    auto sample=[&](int i,int j){
                        const double x=.08+.84*i/strips,y=.08+.84*j/span;
                        return fs::Vec3{m->minimum.x+x*(m->maximum.x-m->minimum.x),
                            m->minimum.y+y*(m->maximum.y-m->minimum.y),m->minimum.z+.19};
                    };
                    for(int i=0;i<strips;++i){
                        auto& surface=scene->faces.emplaceBack();
                        surface.id=panel;surface.edge=false;
                        for(int j=0;j<=span;++j)surface.vertices.append(sample(i,j));
                        for(int j=span;j>=0;--j)surface.vertices.append(sample(i+1,j));
                    }
                    scene->displayFaces.append({panel,{sample(0,0),sample(0,span),sample(strips,span),sample(strips,0)},false});
                    options.scene=scene;
                    view->setProperty("interiorOptions",QVariant::fromValue(options));
                    view->setEquipmentSelection({});
                    using CheckFrame=std::function<void(int)>;
                    const auto dragCamera=[&](Qt::MouseButton button,const CheckFrame& check={}) {
                        const QPointF start=view->rect().center();
                        auto send=[&](QEvent::Type type,QPointF at) {
                            QMouseEvent e(type,at,view->mapToGlobal(at),
                                type==QEvent::MouseMove?Qt::NoButton:button,
                                type==QEvent::MouseButtonRelease?Qt::NoButton:button,Qt::NoModifier);
                            QApplication::sendEvent(view,&e);
                        };
                        send(QEvent::MouseButtonPress,start);
                        QVector<double> frameMs,paintMs;
                        int painted=0;
                        QElapsedTimer tick;
                        QPointF at;
                        for(int i=1;i<=32;++i){
                            const auto step=i<=16?i:32-i;
                            at=start+QPointF(7*step,3*step);
                            const auto count=view->paintCount;
                            tick.start();
                            send(QEvent::MouseMove,at);
                            view->repaint();
                            frameMs.append(tick.nsecsElapsed()/1e6);
                            if(view->paintCount!=count){++painted;paintMs.append(view->lastPaintMs);}
                            if(check&&(i==7||i==15||i==24))check(i);
                        }
                        tick.start();
                        send(QEvent::MouseButtonRelease,at);
                        view->repaint();
                        const auto release=tick.nsecsElapsed()/1e6;
                        if(check)check(33);
                        const auto firstFrame=frameMs.front();
                        std::sort(frameMs.begin(),frameMs.end());
                        std::sort(paintMs.begin(),paintMs.end());
                        return QJsonObject{{"frames",painted},{"median_ms",frameMs[frameMs.size()/2]},
                            {"first_ms",firstFrame},{"p95_ms",frameMs[30]},{"max_ms",frameMs.back()},{"release_ms",release},
                            {"median_paint_ms",paintMs.isEmpty()?0.:paintMs[paintMs.size()/2]}};
                    };
                    const auto wheelCamera=[&](const CheckFrame& check=CheckFrame{}) {
                        const auto anchor=sample(110,80);
                        const QPointF start=view->project(anchor);
                        const double scale=view->interactionMotionEvidence()["camera_scale"].toDouble();
                        QVector<double> paints,steps;
                        QElapsedTimer tick,clock;clock.start();
                        qint64 last=-1,finished=0;
                        double first=-1;
                        int sent=0;
                        QTimer wheel;
                        wheel.setTimerType(Qt::PreciseTimer);
                        QEventLoop settle;
                        const auto onFrame=view->onHullFrame;
                        view->onHullFrame=[&] {
                            if(onFrame)onFrame();
                            if(!sent)return;
                            const auto now=clock.nsecsElapsed();
                            if(first<0)first=tick.nsecsElapsed()/1e6;
                            if(sent<24){
                                if(last>=0)steps.append((now-last)/1e6);
                                paints.append(view->lastPaintMs);
                                last=now;
                            }
                            finished=now;
                        };
                        connect(&wheel,&QTimer::timeout,&settle,[&]{
                            if(!sent)tick.start();
                            const int delta=sent<8||(sent>=16&&sent<22)?120:-120;
                            ++sent;
                            QWheelEvent event(start,view->mapToGlobal(start),{},QPoint(0,delta),
                                Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                            QApplication::sendEvent(view,&event);
                            if(check&&(sent==5||sent==13||sent==21))
                                QTimer::singleShot(12,&settle,[&,step=sent]{check(step);});
                            if(sent==24){
                                wheel.stop();
                                QTimer::singleShot(320,&settle,&QEventLoop::quit);
                            }
                        });
                        wheel.start(28);settle.exec(QEventLoop::ExcludeUserInputEvents);
                        view->onHullFrame=onFrame;
                        if(check)check(25);
                        const auto motion=view->interactionMotionEvidence();
                        const auto summarize=[](QVector<double> values){
                            if(values.isEmpty())return QJsonObject{};
                            std::sort(values.begin(),values.end());
                            return QJsonObject{{"frames",values.size()},{"median_ms",values[values.size()/2]},
                                {"p95_ms",values[(95*values.size()+99)/100-1]},{"max_ms",values.back()}};
                        };
                        return QJsonObject{{"paints",summarize(paints)},{"frame_intervals",summarize(steps)},
                            {"first_ms",first},{"input_and_settle_frame_ms",finished/1e6},
                            {"anchor_error_px",QLineF(start,view->project(anchor)).length()},
                            {"scale_ratio",motion["camera_scale"].toDouble()/scale},
                            {"settled",!motion["camera_active"].toBool()}};
                    };
                    mode->button(1)->click();mode->button(0)->click();
                    view->setMountProbe({});
                    const auto ordinaryOrbit=dragCamera(Qt::MiddleButton);
                    const auto ordinaryPan=dragCamera(Qt::RightButton);
                    const auto ordinaryZoom=wheelCamera();
                    const auto fitAndSettle=[&] {
                        view->fit();view->finishPresentation();
                        QEventLoop wait;QTimer::singleShot(300,&wait,&QEventLoop::quit);
                        wait.exec(QEventLoop::ExcludeUserInputEvents);
                    };
                    fitAndSettle();
                    const auto spec=types[p["type"].toString()].toObject();
                    std::optional<fs::Vec3> source;
                    fs::arr::equipmentBoxes(spec,[&](double x,double y,double z,double,double,double,QColor){
                        if(!source)source=fs::arr::world(p,{x*spec["length"].toDouble(),y*spec["width"].toDouble(),z*spec["height"].toDouble()});
                    });
                    if(!source)throw std::runtime_error("Missing mounting source fixture");
                    capture("mount_pick_origin",*source);
                    workflowCase("mount-target-follows-device-point",probe->pick==Pick::Target);
                    QElapsedTimer elapsed;elapsed.start();
                    const auto frame=view->grab();
                    const double first=elapsed.nsecsElapsed()/1e6;
                    frame.save(workflowOutput_+"/mount-dense-targets.png");
                    const auto before=view->viewSettingsEvidence()["camera_revision"].toDouble();
                    const auto targetOrbit=dragCamera(Qt::MiddleButton);
                    workflowCase("mount-target-orbit-frames",targetOrbit["frames"].toInt()==32&&
                        view->viewSettingsEvidence()["camera_revision"].toDouble()>before&&probe->pick==Pick::Target);
                    workflowArtifacts_["mount-target-orbit-performance"]=QJsonObject{
                        {"width",view->width()},{"height",view->height()},{"ordinary",ordinaryOrbit},{"target",targetOrbit}};
                    const auto targetPan=dragCamera(Qt::RightButton);
                    workflowCase("mount-target-pan-frames",targetPan["frames"].toInt()==32&&probe->pick==Pick::Target);
                    workflowArtifacts_["mount-target-pan-performance"]=QJsonObject{{"ordinary",ordinaryPan},{"target",targetPan}};
                    const auto targetZoom=wheelCamera();
                    workflowArtifacts_["mount-target-wheel-performance"]=QJsonObject{
                        {"width",view->width()},{"height",view->height()},{"ordinary",ordinaryZoom},{"target",targetZoom}};
                    const auto zoomValid=[](const QJsonObject& zoom){
                        return zoom["settled"].toBool()&&zoom["paints"].toObject()["frames"].toInt()>=12&&
                            zoom["anchor_error_px"].toDouble(100.)<.01&&
                            std::abs(zoom["scale_ratio"].toDouble()-std::pow(1.0015,480.))<1.e-6;
                    };
                    workflowCase("mount-target-wheel-anchor-and-pick-mode",zoomValid(ordinaryZoom)&&
                        zoomValid(targetZoom)&&probe->pick==Pick::Target);
                    view->grab().save(workflowOutput_+"/mount-dense-wheel-settled.png");
                    QVector<double> paints;
                    for(int i=0;i<16;++i){
                        const auto at=view->project(sample(35+8*i,65+i));
                        elapsed.restart();
                        QMouseEvent e(QEvent::MouseMove,at,view->mapToGlobal(at),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(view,&e);
                        (void)view->grab();
                        paints.append(elapsed.nsecsElapsed()/1e6);
                    }
                    std::sort(paints.begin(),paints.end());
                    workflowArtifacts_["mount-dense-target-performance"]=QJsonObject{
                        {"points",(strips+1)*(span+1)},{"first_ms",first},{"median_hover_ms",paints[paints.size()/2]}};
                    const auto exact=sample(127,73);
                    capture("mount_pick_target",exact);
                    workflowCase("mount-dense-exact-pick",near(probe->destination,exact));
                    // Replay separately so pixel readback does not affect the timings.
                    const auto markerInk=[&](const QImage& pixels){
                        int cells=0;
                        const auto dpr=pixels.devicePixelRatio();
                        QSet<QPair<int,int>> matchingCells;
                        for(int i=0;i<=strips;++i)for(int j=0;j<=span;++j){
                            const auto at=(view->project(sample(i,j))*dpr).toPoint();
                            if(!pixels.rect().contains(at)||matchingCells.contains({at.x()/24,at.y()/24}))continue;
                            if((pixels.pixel(at)&0x00ffffff)==0x167966){
                                matchingCells.insert({at.x()/24,at.y()/24});
                                ++cells;
                            }
                        }
                        return cells;
                    };
                    // Clear the completed pair so a source pick starts a new target step.
                    mode->button(1)->click();mode->button(0)->click();
                    fitAndSettle();
                    const auto inactiveInk=markerInk(view->grab().toImage());
                    capture("mount_pick_origin",*source);
                    const auto initialInk=markerInk(view->grab().toImage());
                    const auto verifyMarkers=[&](const char* name,int settled,auto replay){
                        QJsonArray samples;
                        bool visible=true;
                        const auto initial=view->viewSettingsEvidence()["camera_revision"].toDouble();
                        double last=initial;
                        replay(CheckFrame([&](int step){
                            const auto image=view->grab().toImage();
                            const int ink=markerInk(image);
                            const double revision=view->viewSettingsEvidence()["camera_revision"].toDouble();
                            visible&=ink>=qMax(8,inactiveInk+8)&&
                                (step==settled||revision>last)&&probe->pick==Pick::Target;
                            last=revision;
                            samples.append(QJsonObject{{"step",step},{"projected_marker_cells",ink}});
                            if(samples.size()==1)image.save(workflowOutput_+"/mount-dense-"+name+".png");
                        }));
                        workflowArtifacts_[QString("mount-target-%1-visible-markers").arg(name)]=
                            QJsonObject{{"samples",samples},{"inactive",inactiveInk},{"initial",initialInk}};
                        workflowCase(QString("mount-target-%1-visible-markers").arg(name),
                            visible&&samples.size()==4&&initialInk>=qMax(8,inactiveInk+8));
                    };
                    verifyMarkers("orbit",33,[&](const CheckFrame& check){dragCamera(Qt::MiddleButton,check);});
                    verifyMarkers("pan",33,[&](const CheckFrame& check){dragCamera(Qt::RightButton,check);});
                    verifyMarkers("wheel",25,[&](const CheckFrame& check){wheelCamera(check);});
                    // Exercise both transitions via the real buttons and canvas. Include
                    // queued repaints of linked views when timing a source/target click.
                    const auto pointer=[&](QPointF at,bool press){
                        const auto send=[&](QEvent::Type type){
                            QMouseEvent e(type,at,view->mapToGlobal(at),
                                type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                                type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                            QApplication::sendEvent(view,&e);
                        };
                        if(press){send(QEvent::MouseButtonPress);send(QEvent::MouseButtonRelease);}
                        else send(QEvent::MouseMove);
                        QApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);
                    };
                    const auto timed=[&](auto action){
                        QElapsedTimer tick;tick.start();
                        action();
                        return tick.nsecsElapsed()/1.e6;
                    };
                    const auto stats=[](QVector<double> values){
                        const auto first=values.front();
                        std::sort(values.begin(),values.end());
                        return QJsonObject{{"first_ms",first},{"median_ms",values[values.size()/2]},
                            {"p95_ms",values[(95*values.size()+99)/100-1]},{"max_ms",values.back()}};
                    };
                    for(int k:{2,1,3,0}){
                        const auto name=QStringList{"point","face","edge","axis"}[k];
                        mode->button(k)->click();
                        fitAndSettle();
                        const auto src=k==0?*source:fs::arr::world(p,{0,k==2?-.125:0.,k==2?0.:.15});
                        const auto pointerSource=k==1||k==3?fs::arr::world(p,{.13,.05,.215}):src;
                        const auto featureAt=[&](int i,int j){
                            if(k==0)return sample(i,j);
                            if(k==2){
                                // This sample has 161 grid columns. Click a retained rail,
                                // then check a deliberately omitted one on the same sheet.
                                constexpr int railSpacing=11;
                                j=j/railSpacing*railSpacing;
                                return mul(sum(sample(i,j),sample(i+1,j)),.5);
                            }
                            return mul(sum(sample(i,j),sample(i+1,j+1)),.5);
                        };
                        auto* originButton=layers_->findChild<QToolButton*>("mount_pick_origin");
                        const auto begin=timed([&]{
                            originButton->click();
                            QApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);
                        });
                        const auto srcPixel=view->project(pointerSource);
                        const auto sourceHover=timed([&]{pointer(srcPixel,false);});
                        const auto transition=timed([&]{pointer(srcPixel,true);});
                        const bool fromDevice=probe->pick==Pick::Target&&near(probe->origin,src);
                        const auto at=featureAt(127,73);
                        auto hover=[&]{
                            QVector<double> frames;
                            int paints=0;
                            for(int step=0;step<36;++step){
                                const auto px=view->project(featureAt(35+4*step,62+step));
                                const auto before=view->paintCount;
                                frames.append(timed([&]{pointer(px,false);}));
                                paints+=view->paintCount!=before;
                            }
                            auto result=stats(frames);
                            result.insert("painted",paints);
                            return result;
                        };
                        const auto move=hover();
                        view->measureDragPaint=true;
                        const auto orbit=dragCamera(Qt::MiddleButton);
                        const auto stages=view->dragPaintTimings;
                        view->measureDragPaint=false;
                        const auto pan=dragCamera(Qt::RightButton);
                        const auto zoom=wheelCamera();
                        const auto afterZoom=hover();
                        const auto pixel=view->project(at);
                        pointer(pixel,false);
                        const auto image=view->grab().toImage();
                        image.save(workflowOutput_+"/mount-hover-dense-"+name+".png");
                        const bool highlight=[&]{
                            const QPoint pos=(pixel*image.devicePixelRatio()).toPoint();
                            for(int y=-12;y<=12;++y)for(int x=-12;x<=12;++x){
                                const auto q=pos+QPoint(x,y);
                                if(image.rect().contains(q)&&(image.pixel(q)&0xffffff)==0x008f80)return true;
                            }
                            return false;
                        }();
                        const auto target=timed([&]{pointer(pixel,true);});
                        workflowArtifacts_["mount-picking-"+name]=QJsonObject{
                            {"begin_ms",begin},{"source_hover_ms",sourceHover},{"to_target_ms",transition},
                            {"hover",move},{"orbit",orbit},{"pan",pan},{"wheel",zoom},
                            {"hover_zoomed",afterZoom},{"target_click_ms",target},{"highlight",highlight},
                            {"scope",view->property("objectOrbitScope").toInt()},{"from_device",fromDevice},
                            {"release_draw",stages}};
                        workflowCase("mount-picking-"+name,fromDevice&&highlight&&zoomValid(zoom)&&
                            move["painted"].toInt()>=32&&afterZoom["painted"].toInt()>=32&&
                            orbit["frames"].toInt()==32&&pan["frames"].toInt()==32&&
                            probe->pick==Pick::None&&!probe->preview.isEmpty()&&near(probe->destination,at));
                        if(k==2){
                            // The earlier full-grid probe selected this exact
                            // edge. Column 73 is omitted by the displayed
                            // 11-column spacing. A neighbouring drawn rail
                            // within the hit radius can still be picked.
                            auto* targetButton=layers_->findChild<QToolButton*>("mount_pick_target");
                            if(!targetButton->isChecked())targetButton->click();
                            const bool targetReady=probe->pick==Pick::Target;
                            const auto omitted=mul(sum(sample(127,73),sample(128,73)),.5);
                            const auto cursor=view->project(omitted);
                            pointer(cursor,false);
                            pointer(cursor,true);
                            const bool selectedOmitted=probe->pick==Pick::None&&near(probe->destination,omitted);
                            workflowArtifacts_["mount-unpainted-edge"]=QJsonObject{
                                {"target_ready",targetReady},{"omitted_edge_picked",selectedOmitted}};
                            workflowCase("mount-unpainted-edge-cannot-be-picked",
                                targetReady&&view->rect().contains(cursor.toPoint())&&!selectedOmitted);
                        }
                    }
                    view->setProperty("interiorOptions",QVariant::fromValue(originalOptions));
                    view->setEquipmentSelection({});
                    fitAndSettle();
                }
                bool otherDevice=false;
                for(const auto& row:parts){
                    const auto other=row.toObject();
                    const auto spec=types.value(other["type"].toString()).toObject();
                    if(spec["shape"]!="seat"||!other["visible"].toBool())continue;
                    const auto point=fs::arr::world(other,{-.5*spec["length"].toDouble(),-.5*spec["width"].toDouble(),.36*spec["height"].toDouble()});
                    capture("mount_pick_target",point);
                    otherDevice=near(probe->destination,point);break;
                }
                workflowCase("mount-another-device",otherDevice);
                mode->button(2)->click();
                const auto start=fs::arr::world(p,{0,-.125,0});
                capture("mount_pick_origin",start);
                workflowCase("mount-device-midpoint",near(probe->origin,start)&&probe->pick==Pick::Target);
                auto mid=mul(sum(v,w),.5);
                auto picked=[&](const char* key){return layers_->findChild<QToolButton*>(key)->accessibleDescription()==QStringLiteral("✓");};
                workflowCase("mount-source-only",picked("mount_pick_origin")&&!picked("mount_pick_target"));
                capture("mount_pick_target",mid);
                workflowCase("mount-both-picked",picked("mount_pick_origin")&&picked("mount_pick_target"));
                workflowCase("mount-hull-midpoint",near(probe->destination,mid)&&!probe->preview.isEmpty());
                auto x=axes(probe->preview)[0];
                view->window()->grab().save(workflowOutput_+"/mount-edge.png");
                workflowCase("mount-edge-parallel",std::abs(inner(x,unitVector(diff(v,w))))>.999999);
                mode->button(3)->click();
                workflowCase("mount-mode-clears-picks",!picked("mount_pick_origin")&&!picked("mount_pick_target"));
                auto* reverse=view->findChild<QToolButton*>("mount_reverse");
                if(!reverse)throw std::runtime_error("Missing direction control");
                capture("mount_pick_origin",fs::arr::world(p,{.13,.05,.215}));
                workflowCase("mount-reverse-waits-for-pair",!reverse->isVisible());
                capture("mount_pick_target",center);
                const auto localAxis=unitVector({-.3,0,.6});
                const auto axis=applyFrame(axes(probe->preview),localAxis);
                (void)view->grab();
                workflowCase("mount-reverse-at-target",reverse->isVisible()&&
                    QLineF(reverse->geometry().center(),view->project(center)).length()<200);
                reverse->click();
                view->window()->grab().save(workflowOutput_+"/mount-axis.png");
                workflowCase("mount-axis-reverse",near(applyFrame(axes(probe->preview),localAxis),mul(axis,-1)));
                mode->button(1)->click();
                capture("mount_pick_target",center);
                workflowCase("mount-hull-face",near(probe->destination,center)&&layers_->findChild<QPushButton*>("mount_align")->isEnabled());
                layers_->findChild<QDoubleSpinBox*>("mount_gap")->setValue(50);
                workflowCase("mount-gap-mm",near(probe->destination,sum(center,mul(axes(probe->preview)[2],.05))));
                {
                    const auto before=*probe;
                    const auto basis=fromZ(axes(before.preview)[2]);
                    auto mouse=[&](QEvent::Type type,QPointF at){
                        QMouseEvent e(type,at,view->mapToGlobal(at),
                            type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                            type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(view,&e);
                    };
                    auto key=[](QWidget* w,int code){
                        QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier);
                        QApplication::sendEvent(w,&e);
                    };
                    (void)view->grab();
                    auto b=view->project(before.destination);
                    auto project=[&](int axis){return view->project(sum(before.destination,mul(basis[axis],.001)))-b;};
                    const int axis=QLineF({},project(0)).length()>QLineF({},project(1)).length()?0:1;
                    const auto dir=project(axis)/QLineF({},project(axis)).length();
                    const auto arrow=b+dir*78.;
                    mouse(QEvent::MouseButtonPress,arrow);
                    mouse(QEvent::MouseMove,arrow+dir*30.);
                    auto slide=diff(probe->destination,before.destination);
                    key(view,Qt::Key_Escape);
                    mouse(QEvent::MouseButtonRelease,arrow+dir*30.);
                    workflowCase("mount-slide-escape",inner(slide,basis[axis])>0&&
                        std::abs(inner(slide,basis[2]))<1.e-8&&probe->preview==before.preview);
                    (void)view->grab();
                    mouse(QEvent::MouseButtonPress,arrow);
                    mouse(QEvent::MouseButtonRelease,arrow);
                    auto* input=view->findChild<QDoubleSpinBox*>("mount_handle_delta");
                    if(!input||!input->isVisible())throw std::runtime_error("Missing mount handle editor");
                    input->setValue(125.);key(input,Qt::Key_Return);
                    workflowCase("mount-slide-exact",near(probe->destination,sum(before.destination,mul(basis[axis],.125))));
                    (void)view->grab();
                    const auto pivot=probe->destination;
                    b=view->project(pivot);
                    auto tangent=[&](int i){return view->project(sum(pivot,mul(basis[i],.001)))-b;};
                    const auto ring=ViewRotationRing::forMate(b,tangent(0),tangent(1));
                    // Use the quadrant away from the positive slide arrows.
                    const auto grip=ring.at(1.25*ViewRotationRing::Pi);
                    mouse(QEvent::MouseButtonPress,grip);
                    mouse(QEvent::MouseButtonRelease,grip);
                    if(!input->isVisible()||input->suffix()!=QStringLiteral("°"))
                        throw std::runtime_error("Missing mount angle editor");
                    input->setValue(90.);key(input,Qt::Key_Return);
                    workflowCase("mount-spin-exact",near(probe->destination,pivot)&&
                        near(axes(probe->preview)[2],basis[2])&&
                        near(axes(probe->preview)[0],crossProduct(basis[2],axes(before.preview)[0])));
                    (void)view->grab();
                    const auto spun=probe->preview;
                    const auto quarterBack=ring.at(.75*ViewRotationRing::Pi);
                    mouse(QEvent::MouseButtonPress,grip);
                    mouse(QEvent::MouseMove,quarterBack);
                    mouse(QEvent::MouseButtonRelease,quarterBack);
                    const auto dragged=probe->preview;
                    auto history=[&](Qt::KeyboardModifiers mods){
                        QKeyEvent event(QEvent::KeyPress,Qt::Key_Z,mods);
                        QApplication::sendEvent(view,&event);
                    };
                    history(Qt::ControlModifier);
                    workflowCase("mount-drag-undo",probe->preview==spun);
                    history(Qt::ControlModifier|Qt::ShiftModifier);
                    workflowCase("mount-drag-redo",probe->preview==dragged);
                    workflowCase("mount-spin-drag",near(probe->destination,pivot)&&
                        near(axes(probe->preview)[0],axes(before.preview)[0])&&
                        near(axes(probe->preview)[2],basis[2]));
                }
                QEventLoop settle;
                QTimer::singleShot(850,&settle,&QEventLoop::quit);settle.exec(QEventLoop::ExcludeUserInputEvents);
                view->fit();view->finishPresentation();
                workflowCase("mount-face-selected",mode->checkedId()==1&&layers_->findChild<QToolButton*>("mount_pick_target")->isVisible());
                auto* full=view->window();
                full->grab().save(workflowOutput_+"/mount-panel.png");
                full->showNormal();full->resize(860,620);
                view->fit();view->finishPresentation();
                full->grab().save(workflowOutput_+"/mount-narrow.png");
                click("object_fullscreen",false);
                workflowCase("mount-close-clears-preview",!rail->isVisible()&&probe->preview.isEmpty());
                layers_->onMountProbe=original;
                // Supply a legacy definition so the subsequent tests exercise
                // imported reference axes without reintroducing a datum editor.
                auto layout=a,defs=types;
                const auto typeId=p["type"].toString();
                auto t=defs[typeId].toObject();
                t["mount"]=QJsonObject{{"x",0},{"y",-.125},{"z",0},{"rx",0},{"ry",0},{"rz",90}};
                defs[typeId]=t;layout["types"]=defs;workflowStage_=345;
                if(!session_.updateProject({{"arrangement",layout}}))throw std::runtime_error("Missing legacy datum");
                return;
            }
            case 345:{
                const auto id=workflowArtifacts_["mount-id"].toString();
                const auto p=parts[id].toObject(),frame=types[p["type"].toString()].toObject()["mount"].toObject();
                workflowCase("mount-save-no-motion",p==workflowArtifacts_["mesh-layout"].toObject()["parts"].toObject()[id]&&
                    frame["rz"]==90&&std::abs(frame["y"].toDouble()+.125)<1.e-6);
                layers_->selectEquipment(id);
                if(!layers_->findChild<QWidget*>("equipment_mount")->isVisible())click("object_fullscreen",false);
                layers_->findChild<QButtonGroup*>("mount_mode")->button(0)->click();
                click("mount_pick_target",false);
                layers_->acceptMountPick(fs::mount::Hit{{2,.35,.25},{}});
                for(auto* view:views_)view->finishPresentation();
                grab().save(workflowOutput_+"/mount-views.png");
                click("mount_align");return;
            }
            case 346:{
                const auto id=workflowArtifacts_["mount-id"].toString();
                auto p=parts[id].toObject();
                workflowCase("mount-local-offset",std::abs(p["x"].toDouble()-2)<1e-7&&std::abs(p["y"].toDouble()-.475)<1.e-6&&
                    std::abs(p["z"].toDouble()-.25)<1.e-6);
                workflowArtifacts_["mount-aligned"]=a;session_.undo();return;
            }
            case 347:
                workflowCase("mount-undo",a["parts"]==workflowArtifacts_["mesh-layout"].toObject()["parts"]);
                session_.redo();return;
            case 348:{
                workflowCase("mount-redo",a==workflowArtifacts_["mount-aligned"].toObject());
                workflowStage_=351;
                if(!session_.updateProject({{"units","imperial"}}))throw std::runtime_error("Cannot change units");
                return;
            }
            case 351:{
                const auto id=workflowArtifacts_["mount-id"].toString();
                layers_->selectEquipment(id);
                if(!layers_->findChild<QWidget*>("equipment_mount")->isVisible())click("object_fullscreen",false);
                auto* view=views_.front();
                for(auto* v:views_)if(v->projection()==HullProjection::Perspective)view=v;
                view->fit();view->finishPresentation();
                layers_->findChild<QButtonGroup*>("mount_mode")->button(1)->click();
                click("mount_pick_target",false);
                const auto face=m->faces.front();
                fs::Vec3 center{},normal{};
                auto last=m->point(face.points.last())->position;
                for(auto i:face.points){
                    auto v=m->point(i)->position;center=fs::mount::sum(center,v);
                    normal=fs::mount::sum(normal,fs::mount::crossProduct(last,v));last=v;
                }
                center=fs::mount::mul(center,1./face.points.size());
                const auto at=view->project(center);
                for(auto t:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                    QMouseEvent e(t,at,view->mapToGlobal(at),Qt::LeftButton,
                        t==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(view,&e);
                }
                normal=fs::mount::unitVector(normal);
                workflowArtifacts_["mount-normal"]=QJsonArray{normal.x,normal.y,normal.z};
                workflowArtifacts_["mount-center"]=QJsonArray{center.x*.3048,center.y*.3048,center.z*.3048};
                auto* coords=layers_->findChild<QTableWidget*>("device_coordinates");
                const auto deviceBase=fs::arr::xyz(parts[workflowArtifacts_["mount-id"].toString()].toObject());
                workflowCase("object-feet",coords->horizontalHeaderItem(0)->text().contains("(ft)")&&
                    std::abs(coords->item(0,1)->text().toDouble()-deviceBase.x/.3048)<.000501);
                workflowCase("mount-legacy-feet-to-metres",m->units=="imperial"&&
                    layers_->findChild<QPushButton*>("mount_align")->isEnabled());
                click("mount_align");return;
            }
            case 352:{
                click("object_fullscreen",false);
                const auto id=workflowArtifacts_["mount-id"].toString();
                const auto p=parts[id].toObject();
                const auto x=fs::arr::world(p,{0,-.125,0});
                const auto up=fs::mount::diff(fs::arr::world(p,{0,0,1}),fs::arr::xyz(p));
                const auto match=[&](const char* key,fs::Vec3 v){
                    auto e=workflowArtifacts_[key].toArray();
                    return std::abs(v.x-e[0].toDouble())<1.e-6&&std::abs(v.y-e[1].toDouble())<1.e-6&&std::abs(v.z-e[2].toDouble())<1.e-6;
                };
                workflowCase("mount-actual-face-normal",match("mount-normal",up)&&match("mount-center",x));
                const auto t=types[p["type"].toString()].toObject();
                const auto frame=t["mount"].toObject();
                const auto copy=fs::arr::mirrored(p);
                const auto test=fs::mount::solve(copy,frame,{1,2,3},{.125,-.25,.5},true,1,{});
                const auto q=fs::arr::world(test.part,{0,-.125,0});
                const auto along=fs::mount::diff(fs::arr::world(test.part,{0,1,0}),fs::arr::xyz(test.part));
                workflowCase("mount-mirror-align",std::abs(q.x-1.125)<1.e-6&&std::abs(q.y-1.75)<1.e-6&&
                    std::abs(q.z-3.5)<1.e-6&&std::abs(along.x-1)<1.e-6);
                session_.undo();return;
            }
            case 353:session_.undo();return;
            case 354:{
                workflowCase("mount-return-to-metric",m->units=="metric"&&a==workflowArtifacts_["mount-aligned"].toObject());
                workflowStage_=349;
                session_.save(workflowOutput_+"/mount.fbm");return;
            }
            case 349:session_.load(workflowOutput_+"/mount.fbm");return;
            case 350:{
                workflowCase("mount-reopen",a==workflowArtifacts_["mount-aligned"].toObject());
                openLayers();
                workflowStage_=335;
                for(auto i=parts.begin();i!=parts.end();++i){
                    const auto p=i.value().toObject();
                    if(p["name"]=="console"||types[p["type"].toString()].toObject()["shape"]=="seat"){
                        layers_->selectEquipment(i.key());click("equipment_library_save",false);
                    }
                }
                auto* table=layers_->findChild<QTableWidget*>("library_items");
                workflowCase("library-save-unique",table&&table->rowCount()==29);
                click("equipment_library_save",false);
                workflowCase("library-idempotent",table&&table->rowCount()==29);
                openPalette();layers_->findChild<QLineEdit*>("library_search")->setText("console");
                layerDialog_->grab().save(workflowOutput_+"/library.png");
                key(layers_->findChild<QTableWidget*>("library_items"),Qt::Key_Escape);
                workflowCase("escape-returns-to-properties",!table->isVisible());
                for(auto it=parts.begin();it!=parts.end();++it){
                    const auto p=it.value().toObject();
                    if(types[p["type"].toString()].toObject()["shape"]=="seat"&&p["x"].toDouble()<2){
                        layers_->selectEquipment(it.key());
                        workflowArtifacts_["service-seat"]=it.key();
                        layers_->findChild<QDoubleSpinBox*>("service_zmin")->setFocus();
                        workflowStage_=708;number("service_zmin",500);return;
                    }
                }
                throw std::runtime_error("Missing test seat");
            }
            case 708:{
                auto* link=layers_->findChild<QToolButton*>("service_link_z");
                if(!link||!link->isVisible()||link->isChecked())throw std::runtime_error("Expected independent Z distances");
                link->click();return;
            }
            case 709:{
                auto* positive=layers_->findChild<QDoubleSpinBox*>("service_zmax");
                workflowCase("service-link-larger",positive->value()==500.);
                auto* negative=layers_->findChild<QDoubleSpinBox*>("service_zmin");
                for(auto* source:{negative,positive}){
                    auto* input=source->findChild<QLineEdit*>();
                    auto* peer=source==negative?positive:negative;
                    input->selectAll();input->insert("12");
                    const bool partial=peer->text()=="12";
                    input->insert("0");
                    workflowCase(source==negative?"service-live-negative":"service-live-positive",
                                 partial&&peer->text()=="120"&&!session_.busy());
                    input->selectAll();input->insert("500");source->interpretText();
                    source->editingFinished();
                    workflowCase(source==negative?"service-reset-negative":"service-reset-positive",
                                 positive->text()==negative->text()&&positive->value()==500.);
                }
                auto* env=static_cast<HullView*>(layers_->findChild<QWidget*>("object_context"));
                auto seat=parts[workflowArtifacts_["service-seat"].toString()].toObject();
                layerDialog_->grab().save(workflowOutput_+"/object-linked.png");
                auto* coords=layers_->findChild<QTableWidget*>("device_coordinates");
                workflowCase("service-coordinates-fit",coords->viewport()->height()>=coords->verticalHeader()->length()
                    &&coords->viewport()->width()>=coords->horizontalHeader()->length());
                const auto start=env->project(fs::arr::world(seat,{0,0,-.5}));
                const auto end=env->project(fs::arr::world(seat,{0,0,-.58}));
                QMouseEvent down(QEvent::MouseButtonPress,start,env->mapToGlobal(start),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QMouseEvent move(QEvent::MouseMove,end,env->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease,end,env->mapToGlobal(end),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(env,&down);QApplication::sendEvent(env,&move);
                workflowCase("service-linked-drag",positive->value()>565&&positive->value()==negative->value());
                key(env,Qt::Key_Escape);QApplication::sendEvent(env,&release);
                workflowCase("service-linked-cancel",negative->value()==500&&positive->value()==500&&!session_.busy());
                number("service_zmax",400);return;
            }
            case 710:{
                auto seat=parts[workflowArtifacts_["service-seat"].toString()].toObject();
                auto box=types[seat["type"].toString()].toObject()["service"].toObject();
                workflowCase("service-link-both",box["zmin"]==.4&&box["zmax"]==.4);
                session_.undo();return;
            }
            case 711:{
                auto* positive=layers_->findChild<QDoubleSpinBox*>("service_zmax");
                auto* negative=layers_->findChild<QDoubleSpinBox*>("service_zmin");
                workflowCase("service-link-undo",negative->value()==500.&&positive->value()==500.);
                workflowStage_=355;session_.undo();return;
            }
            case 355:{
                workflowCase("service-independent-after-undo",!layers_->findChild<QToolButton*>("service_link_z")->isChecked());
                int saved=0;
                for(auto entry:parts){
                    auto service=types[entry.toObject()["type"].toString()].toObject()["service"].toObject();
                    if(service["zmin"]==.5)++saved;
                }
                workflowCase("clearance-service-shared",saved==2);
                const auto seat=parts[workflowArtifacts_["service-seat"].toString()].toObject();
                auto* env=static_cast<HullView*>(layers_->findChild<QWidget*>("object_context"));
                auto* mm=layers_->findChild<QDoubleSpinBox*>("service_zmin");
                env->grab();
                auto first=env->project(fs::arr::world(seat,{0,0,-.5}));
                auto end=env->project(fs::arr::world(seat,{0,0,-.58}));
                auto send=[&](auto type,QPointF position){
                    QMouseEvent event(type,position,env->mapToGlobal(position),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(env,&event);
                };
                send(QEvent::MouseButtonPress,first);send(QEvent::MouseMove,end);
                workflowCase("service-drag-value",mm->value()>565&&mm->value()<595);
                key(env,Qt::Key_Escape);
                send(QEvent::MouseButtonRelease,end);
                workflowCase("service-drag-cancel",env->isVisible()&&mm->value()==500&&!session_.busy());
                send(QEvent::MouseButtonPress,first);send(QEvent::MouseMove,end);
                workflowStage_=374;send(QEvent::MouseButtonRelease,end);
                if(!session_.busy())throw std::runtime_error("No service commit");
                return;
            }
            case 374:{
                auto p=parts[workflowArtifacts_["service-seat"].toString()].toObject();
                auto v=types[p["type"].toString()].toObject()["service"].toObject()["zmin"].toDouble();
                workflowCase("service-drag-commit",v>.565&&v<.595);
                session_.undo();return;
            }
            case 375:{
                auto p=parts[workflowArtifacts_["service-seat"].toString()].toObject();
                workflowCase("service-drag-undo",types[p["type"].toString()].toObject()["service"].toObject()["zmin"].toDouble()==.5);
                workflowStage_=356;click("equipment_copy");return;
            }
            case 356:{
                const auto ids=layers_->findChild<QWidget*>("device_preview");
                const auto id=static_cast<HullView*>(ids)->snapshot()->arrangement["parts"].toObject().keys().first();
                auto next=a,placed=parts,item=placed.value(id).toObject();
                item["x"]=1.54;placed[id]=item;next["parts"]=placed;
                views_.front()->onMoveEquipment(*m,next);return;
            }
            case 357:
                workflowArtifacts_["service-layout"]=a;
                session_.save(workflowOutput_+"/clearance.fbm");return;
            case 358:layerDialog_->close();session_.load(workflowOutput_+"/clearance.fbm");return;
            case 359:{
                namespace cl=fs::clearance;
                workflowCase("clearance-reopen",a==workflowArtifacts_["service-layout"].toObject());
                openLayers();
                layers_->selectEquipment(workflowArtifacts_["service-seat"].toString());
                workflowCase("clearance-inline",layers_->findChild<QDoubleSpinBox*>("service_zmin")->isVisible()&&!layers_->findChild<QPushButton*>("equipment_service_open")&&!layers_->findChild<QPushButton*>("equipment_clearance_open"));
                ProjectDialog project(*session_.model(),this);
                project.setAttribute(Qt::WA_DontShowOnScreen);project.show();
                auto* threshold=project.findChild<QDoubleSpinBox*>("project_minimum_gap_mm");
                auto* checks=dynamic_cast<EquipmentClearancePanel*>(layers_->findChild<QWidget*>("object_clearance_panel"));
                if(!threshold||!checks)throw std::runtime_error("Missing project clearance");
                checks->bindProject(threshold);
                auto* status=layers_->findChild<QLabel*>("clearance_status");
                auto* context=layers_->findChild<QWidget*>("object_context");
                if(!checks||!status||!context)throw std::runtime_error("Missing interference controls");
                workflowCase("clearance-automatic",threshold->isVisible()&&!layers_->findChild<QPushButton*>("clearance_run"));
                QElapsedTimer elapsed;
                auto waitForChecks=[&]{
                    elapsed.restart();
                    while(!checks->report()&&elapsed.elapsed()<10000){
                        QEventLoop wait;QTimer::singleShot(35,&wait,&QEventLoop::quit);
                        wait.exec(QEventLoop::ExcludeUserInputEvents);
                    }
                };
                waitForChecks();
                workflowCase("clearance-initial-results",checks->report()&&!checks->report()->rows.isEmpty());
                workflowCase("clearance-global-field",threshold->isVisible()&&!layers_->findChild<QDoubleSpinBox*>("clearance_minimum")&&!project.findChild<QWidget*>("project_underwater_opacity_percent"));
                {
                    namespace cp=fs::clearancePreview;
                    // A flat L, viewed at 100 pixels per metre. Radius 20 pixels.
                    cp::Camera camera{{},{1,0,0},{0,1,0},{0,0,1},{50,160},100,0,0};
                    cp::Faces faces;
                    auto strip=[&](double x,double y){
                        fs::Vec3 a{},b{x,0,0},c{x,y,0},d{0,y,0};
                        faces.append({a,b,c});faces.append({a,c,d});
                    };
                    strip(1,.2);strip(.2,1);
                    std::atomic_bool stop{false};
                    const auto shell=cp::render(faces,camera,.2,{210,210},stop);
                    auto inside=[&](int x,int y){return qAlpha(shell.pixel(x,y))>0;};
                    workflowCase("clearance-shell-radius",inside(100,178)&&!inside(100,181));
                    workflowCase("clearance-shell-concave",inside(87,108)&&!inside(100,110));
                    workflowCase("clearance-shell-round",inside(37,172)&&!inside(34,176));
                    camera.inverseDistance=.25;
                    auto disk=cp::sphere(camera,{0,0,1},.2);
                    workflowCase("clearance-shell-perspective",std::abs(disk.support({1,0}).x()-50-20/std::sqrt(.56))<1e-6);
                }
                threshold->setFocus();
                mouse(threshold,threshold->rect().center());
                auto waitForShell=[&]{
                    elapsed.restart();
                    do{
                        QEventLoop wait;QTimer::singleShot(30,&wait,&QEventLoop::quit);
                        wait.exec(QEventLoop::ExcludeUserInputEvents);
                        context->grab();
                    }while(!context->property("clearanceShellReady").toBool()&&elapsed.elapsed()<3000);
                    return context->isVisible()&&context->property("clearanceShellReady").toBool();
                };
                threshold->selectAll();
                for(int digit:{5,0}){
                    QKeyEvent typed(QEvent::KeyPress,Qt::Key_0+digit,Qt::NoModifier,QString::number(digit));
                    QApplication::sendEvent(threshold,&typed);
                }
                workflowCase("clearance-shell-typing",waitForShell()&&threshold->value()==0);
                threshold->setValue(100);
                workflowCase("project-clearance-storage",project.changes()["arrangement"].toObject()["minimum_gap_mm"]==100);
                waitForChecks();
                workflowCase("clearance-shell-visible",waitForShell());
                layerDialog_->grab().save(workflowOutput_+"/clearance-shell.png");
                {
                    auto* view=static_cast<HullView*>(context);
                    auto drag=[&](Qt::MouseButton button,QPoint delta,const QString& name){
                        const auto start=view->rect().center();
                        const auto before=view->overlayCamera();
                        auto send=[&](QEvent::Type event,QPoint at){
                            QMouseEvent e(event,at,view->mapToGlobal(at),
                                event==QEvent::MouseMove?Qt::NoButton:button,
                                event==QEvent::MouseButtonRelease?Qt::NoButton:button,Qt::NoModifier);
                            QApplication::sendEvent(view,&e);
                        };
                        send(QEvent::MouseButtonPress,start);
                        int visible=0;
                        for(int i=1;i<=12;++i){
                            send(QEvent::MouseMove,start+i*delta);
                            // Capture before release, without waiting for any timer or worker.
                            const auto image=view->grab().toImage().convertToFormat(QImage::Format_RGB32);
                            int rim=0;
                            for(int y=0;y<image.height();++y){
                                const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));
                                for(int x=0;x<image.width();++x){
                                    auto rgb=row[x];
                                    if(qRed(rgb)>=206&&qRed(rgb)<=228&&qGreen(rgb)>=86&&qGreen(rgb)<=125&&qBlue(rgb)<60)++rim;
                                }
                            }
                            if(rim>20)++visible;
                            if(i==6)image.save(workflowOutput_+"/clearance-"+name+".png");
                        }
                        const auto after=view->overlayCamera();
                        send(QEvent::MouseButtonRelease,start+12*delta);
                        const bool pan=button==Qt::RightButton;
                        workflowCase("clearance-shell-"+name,visible==12&&
                            (pan?after.offset!=before.offset:after.right.x!=before.right.x||after.up.z!=before.up.z));
                        workflowArtifacts_["shell-visible-"+name]=visible;
                    };
                    drag(Qt::RightButton,{4,1},"pan");
                    drag(Qt::MiddleButton,{6,-2},"orbit");
                    workflowCase("clearance-shell-settled",waitForShell());
                }
                const auto beforeSize=layerDialog_->size();
                layerDialog_->resize(860,620);
                workflowCase("clearance-shell-narrow",waitForShell());
                layerDialog_->grab().save(workflowOutput_+"/clearance-shell-narrow.png");
                layerDialog_->resize(beforeSize);
                key(threshold,Qt::Key_Escape);
                workflowCase("clearance-shell-escape",!context->isVisible()&&!context->property("clearanceShellReady").toBool());
                threshold->setFocus();mouse(threshold,threshold->rect().center());
                workflowCase("clearance-shell-refocus",waitForShell());
                auto* selectMode=context->parentWidget()->findChild<QToolButton*>("HullSelectionMode");
                auto* range=layers_->findChild<QComboBox*>("object_scope");
                workflowCase("preview-context-selector",selectMode&&selectMode->isVisible()&&selectMode->isEnabled()&&
                    selectMode->menu()->actions().size()==4&&range->currentIndex()!=0);
                bool collision=false;QString blocked;
                if(const auto* report=checks->report())for(const auto& row:report->rows){
                    collision|=row.kind==cl::Kind::Overlap;
                    if(row.kind==cl::Kind::Blocked&&row.other.isEmpty())blocked=row.device;
                }
                workflowCase("clearance-a01",collision&&!blocked.isEmpty());
                workflowCase("clearance-view-only",!status->isVisible()&&!checks->findChild<QTableWidget*>()
                             &&!checks->findChild<QPushButton*>("clearance_locate")->isVisible());
                layerDialog_->grab().save(workflowOutput_+"/clearance-summary.png");
                if(!blocked.isEmpty()){
                    layers_->selectEquipment(blocked);
                    auto* distance=layers_->findChild<QDoubleSpinBox*>("service_zmin");
                    distance->setFocus();
                    workflowCase("clearance-service-view",context->isVisible()&&!context->property("clearanceShellReady").toBool());
                    for(auto* view:views_)view->finishPresentation();
                    auto* selectedObjects=layers_->findChild<QTreeWidget*>("object_tree");
                    workflowCase("clearance-object-focus",selectedObjects->currentItem()&&
                        selectedObjects->currentItem()->data(0,Qt::UserRole).toString()==blocked);
                    auto* metadata=layers_->findChild<QTableWidget*>("device_metadata");
                    auto* manufacturer=layers_->findChild<QLineEdit*>("equipment_maker");
                    auto* modelNumber=layers_->findChild<QLineEdit*>("equipment_model");
                    workflowCase("device-inline-metadata",metadata&&metadata->rowCount()==2&&
                        !layers_->findChild<QLineEdit*>("equipment_name")&&manufacturer&&modelNumber&&
                        !manufacturer->hasFrame()&&!modelNumber->hasFrame());
                    workflowCase("clearance-global-preserved",threshold->isVisible()&&threshold->value()==100);
                }
                workflowCase("embedded-contact",context->property("conflictCount").toInt()>0);
                layerDialog_->grab().save(workflowOutput_+"/clearance-panel.png");
                grab().save(workflowOutput_+"/clearance-views.png");
                const int priorRange=range->currentIndex();
                selectMode->menu()->actions().at(1)->trigger();
                auto* editingView=static_cast<HullView*>(layers_->findChild<QWidget*>("device_preview"));
                workflowCase("preview-context-select-edge",editingView->isVisible()&&editingView->selectionKind()==HullEntity::Edge&&
                    selectMode->isVisible()&&range->currentIndex()==priorRange);
                threshold->setFocus();mouse(threshold,threshold->rect().center());
                key(context,Qt::Key_1);
                workflowCase("preview-context-select-key",editingView->isVisible()&&editingView->selectionKind()==HullEntity::Point&&
                    range->currentIndex()==priorRange);
                threshold->setFocus();mouse(threshold,threshold->rect().center());
                threshold->setValue(0);
                workflowCase("clearance-invalidated",!checks->report()&&!context->property("conflictCount").toInt());

                click("equipment_drawing",false);
                auto* drawing=layerDialog_->findChild<QDialog*>("equipment_drawing_dialog");
                if(!drawing||!drawing->isVisible())throw std::runtime_error("Drawing dialog did not open");
                auto* exportPdf=drawing->findChild<QPushButton*>("equipment_drawing_save");
                auto* sheets=drawing->findChild<QTableWidget*>("PdfPreviewPages");
                auto* space=drawing->findChild<QCheckBox*>("equipment_include_service");
                auto* detail=drawing->findChild<QCheckBox*>("equipment_include_install");
                auto waitForPaint=[](int ms){
                    QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);
                    loop.exec(QEventLoop::ExcludeUserInputEvents);
                };
                elapsed.restart();
                while(!exportPdf->isEnabled()&&elapsed.elapsed()<12000)waitForPaint(40);
                if(!exportPdf->isEnabled())throw std::runtime_error("Could not prepare drawing");
                workflowCase("drawing-preview",!drawing->isModal()&&sheets->rowCount()==parts.size()+2&&sheets->currentRow()==0);
                workflowCase("drawing-automatic-datum",!drawing->findChild<QWidget*>("equipment_reference_station"));
                waitForPaint(380);
                drawing->grab().save(workflowOutput_+"/drawing-preview.png");
                auto* grid=drawing->findChild<QCheckBox*>("equipment_station_grid");
                workflowCase("drawing-default",grid&&grid->isChecked()&&!space->isChecked());
                const auto standard=workflowOutput_+"/drawing-standard.pdf";
                exportPdf->click();
                auto* firstPicker=drawing->findChild<QFileDialog*>("equipment_drawing_path");
                if(!firstPicker)throw std::runtime_error("Missing drawing save dialog");
                firstPicker->selectFile(standard);
                QMetaObject::invokeMethod(firstPicker,"accept",Qt::DirectConnection);
                firstPicker->setObjectName("completed_drawing_path");
                workflowCase("drawing-standard",QFileInfo(standard).size()>2000);
                grid->click();space->click();
                detail->click();workflowCase("drawing-summary",sheets->rowCount()==2);
                detail->click();
                const auto codes=equipmentDrawingNumbers(parts);
                const auto seat=workflowArtifacts_["service-seat"].toString();
                const int target=codes.keys().indexOf(seat)+2;
                sheets->setCurrentCell(target,1);
                workflowCase("drawing-installation-page",sheets->currentRow()==target&&sheets->item(target,1)->text().startsWith(codes[seat]));
                waitForPaint(380);
                const auto withSpace=drawing->grab().toImage();
                withSpace.save(workflowOutput_+"/drawing-detail.png");
                const auto normal=drawing->size();
                drawing->resize(780,510);waitForPaint(120);
                drawing->grab().save(workflowOutput_+"/drawing-narrow.png");
                workflowCase("drawing-compact",sheets->isVisible()&&sheets->width()>=250&&
                    drawing->width()<=780&&sheets->currentRow()==target&&exportPdf->isVisible());
                drawing->resize(normal);waitForPaint(120);
                space->click();waitForPaint(380);
                workflowCase("drawing-service",!space->isChecked()&&drawing->grab().toImage()!=withSpace&&sheets->currentRow()==target);
                space->click();
                workflowCase("drawing-csv",saveArrangementList(m,workflowOutput_+"/drawing.csv").isEmpty());
                const auto path=workflowOutput_+"/drawing.pdf";
                exportPdf->click();
                auto* picker=drawing->findChild<QFileDialog*>("equipment_drawing_path");
                if(!picker||!picker->isVisible())throw std::runtime_error("Missing drawing save dialog");
                picker->selectFile(path);
                QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                workflowCase("drawing-save",drawing->isVisible()&&drawing->property("exportOk").toBool()&&QFileInfo(path).size()>2000);
                drawing->close();
                {
                    auto zeroModel=std::make_shared<fs::ModelSnapshot>(*m);
                    auto types=zeroModel->arrangement["types"].toObject();
                    for(auto key:types.keys()){
                        auto type=types[key].toObject();
                        type.remove("service");types[key]=type;
                    }
                    zeroModel->arrangement["types"]=types;
                    // Unequal pitches, nonzero origin, a midpoint tie and a coincident mount.
                    auto general=zeroModel->arrangement.value("general").toObject();
                    general["origin"]=1.35;
                    general["frames"]=QJsonArray{
                        QJsonObject{{"first",7},{"end",9},{"pitch",.2}},
                        QJsonObject{{"first",9},{"end",10},{"pitch",.25}},
                        QJsonObject{{"first",10},{"end",13},{"pitch",.45}}};
                    zeroModel->arrangement["general"]=general;
                    auto* zero=openEquipmentDrawing(layerDialog_,zeroModel);
                    auto* ready=zero->findChild<QPushButton*>("equipment_drawing_save");
                    auto* toggle=zero->findChild<QCheckBox*>("equipment_include_service");
                    auto* pages=zero->findChild<QTableWidget*>("PdfPreviewPages");
                    elapsed.restart();
                    while(!ready->isEnabled()&&elapsed.elapsed()<12000)waitForPaint(40);
                    pages->setCurrentCell(target,1);
                    toggle->click();waitForPaint(400);
                    workflowCase("drawing-zero-service",ready->isEnabled()&&toggle->isChecked()&&pages->currentRow()==target);
                    zero->grab().save(workflowOutput_+"/drawing-zero.png");
                    toggle->click();
                    workflowCase("drawing-zero-service-off",!toggle->isChecked()&&pages->currentRow()==target);
                    const auto framed=workflowOutput_+"/drawing-frames.pdf";
                    ready->click();
                    auto* saveFrames=zero->findChild<QFileDialog*>("equipment_drawing_path");
                    if(!saveFrames)throw std::runtime_error("Missing framed drawing save dialog");
                    saveFrames->selectFile(framed);
                    QMetaObject::invokeMethod(saveFrames,"accept",Qt::DirectConnection);
                    workflowCase("drawing-frame-export",zero->property("exportOk").toBool()&&QFileInfo(framed).size()>2000);
                    zero->close();
                }
                layerDialog_->close();
                // Independent metric fixtures with known gaps and intersections.
                fs::ModelSnapshot fixture;
                const std::atomic_bool cancel{false};
                QJsonObject box{{"shape","box"},{"length",1},{"width",1},{"height",1}};
                QJsonObject one{{"type","A"}},two{{"type","B"},{"x",1.025},{"visible",false}};
                auto type=box;
                auto trial=[&](double mm=0,bool second=true){
                    QJsonObject items{{"a",one}};
                    if(second)items["b"]=two;
                    fixture.arrangement={{"types",QJsonObject{{"A",type},{"B",box}}},{"parts",items}};
                    return cl::check(fixture,mm*.001,cancel).rows;
                };
                auto has=[](const auto& rows,cl::Kind kind){
                    return std::any_of(rows.begin(),rows.end(),[&](const auto& row){return row.kind==kind;});
                };
                auto gaps=trial(26);
                workflowCase("clearance-gap",gaps.size()==1&&gaps.front().kind==cl::Kind::Gap&&
                    std::abs(gaps.front().metres-.025)<1e-10&&trial(25).empty());
                two["x"]=1;
                auto touching=trial();
                workflowCase("clearance-touch",touching.size()==1&&touching.front().kind==cl::Kind::Touch);
                two["x"]=.91;
                workflowCase("clearance-overlap",has(trial(),cl::Kind::Overlap));
                two["x"]=0;
                type["length"]=.15;type["width"]=.15;type["height"]=.15;one["z"]=.2;
                workflowCase("clearance-contained",has(trial(),cl::Kind::Overlap));
                type=box;one["z"]=0;one["rz"]=90;one["mirror"]=true;
                type["service"]=QJsonObject{{"ymax",.2}};
                two["x"]=1.1;
                auto reserve=trial();
                two["x"]=1.2;
                workflowCase("clearance-mirrored-space",reserve.size()==1&&reserve.front().kind==cl::Kind::Blocked&&
                    reserve.front().side==3&&reserve.front().reserved.has_value()&&trial().empty());
                type=box;one=QJsonObject{{"type","A"},{"y",-1}};
                fixture.units="imperial";fixture.bothSides=false;
                fs::Layer skin;skin.id=7;skin.visible=false;skin.symmetric=true;fixture.layers.append(skin);
                fixture.triangles.append(fs::HullTriangle{7,{fs::Vec3{0,3,1},fs::Vec3{0,4,1},fs::Vec3{0,3,2}}});
                const auto hit=trial(0,false);
                fixture.layers[0].symmetric=false;
                workflowCase("clearance-hull",hit.size()==1&&hit.front().kind==cl::Kind::Crossing&&hit.front().layer==7&&trial(0,false).empty());
                fixture.triangles.clear();fixture.units="metric";one["y"]=0;
                fs::arr::EquipmentMesh sheet;
                sheet.points={{-.5,-.5,0},{.5,-.5,0},{-.5,.5,0}};sheet.faces={{0,1,2}};
                type["shape"]="mesh";type["mesh"]=sheet.encode();type["length"]=2;type["width"]=2;
                one["z"]=.5;two["x"]=.8;two["y"]=.8;
                const bool outside=trial().empty();two["x"]=0;two["y"]=0;
                workflowCase("clearance-mesh",outside&&has(trial(),cl::Kind::Overlap));
                sheet.points={{-.5,-.5,0},{.5,-.5,0},{.5,-.1,0},{-.1,-.1,0},{-.1,.5,0},{-.5,.5,0}};
                sheet.faces={{0,1,2,3,4,5}};
                type["mesh"]=sheet.encode();two["x"]=.5;two["y"]=.5;
                auto notch=trial(201);
                workflowCase("clearance-concave",notch.size()==1&&notch.front().kind==cl::Kind::Gap&&
                    std::abs(notch.front().metres-.2)<1.e-6);
                sheet.points={{-.5,-.5,0},{.5,-.5,0},{.5,.5,0},{-.5,.5,0},
                              {-.5,-.5,1},{.5,-.5,1},{.5,.5,1},{-.5,.5,1}};
                sheet.faces={{0,1,2,3},{4,5,6,7},{0,1,5,4},{1,2,6,5},{2,3,7,6},{3,0,4,7}};
                type["height"]=2;type["mesh"]=sheet.encode();
                two["x"]=0;two["y"]=0;one["z"]=-.5;
                workflowCase("clearance-enclosed-mesh",has(trial(),cl::Kind::Overlap));
                box=type;two["z"]=-.5;
                auto coincident=trial();two["x"]=2;
                auto sharedFace=trial();
                workflowCase("clearance-coincident-mesh",has(coincident,cl::Kind::Overlap)&&
                    sharedFace.size()==1&&sharedFace.front().kind==cl::Kind::Touch);
                workflowStage_=335;
                session_.load(workflowOutput_+"/equipment.fbm");return;
            }
            case 335:{
                openLayers();tab(1);layers_->setSelectedLayerId(m->layers.front().id);
                openPalette();
                auto* search=layers_->findChild<QLineEdit*>("library_search");
                auto* table=layers_->findChild<QTableWidget*>("library_items");
                auto available=[&]{return table->currentRow()>=0&&!table->isRowHidden(table->currentRow());};
                search->setText("test works");
                const bool maker=available();
                search->setText("demo");
                workflowCase("library-maker-model-search",maker&&available()&&
                    table->rowHeight(table->currentRow())>=100&&table->columnWidth(0)>=140&&table->itemDelegateForColumn(0));
                table->window()->grab().save(workflowOutput_+"/library-seat.png");
                search->setText("no such equipment");
                workflowCase("library-no-match",!available());
                search->setText("CONSOLE");
                workflowArtifacts_["library-target"]=m->layers.front().fileLayerNumber.value();
                placeTemplate();return;
            }
            case 336:{
                bool found=false;
                for(auto v:parts){
                    const auto p=v.toObject(),t=types[p["type"].toString()].toObject();
                    if(p["name"]!="console")continue;
                    workflowCase("mount-library-reuse",t["mount"].toObject()["rz"]==90&&std::abs(t["mount"].toObject()["y"].toDouble()+.125)<1e-6);
                    found=!p.contains("layer")&&t["shape"]=="mesh"&&
                        fs::arr::EquipmentMesh::decode(t["mesh"].toString()).faces.size()==5&&
                        std::abs(p["x"].toDouble()-(m->minimum.x+m->maximum.x)*.5*fs::arr::metres(*m))<1.e-6;
                }
                workflowCase("library-cross-document",found&&parts.size()==3);
                session_.undo();return;
            }
            case 337:
                workflowCase("library-insert-undo",a==workflowArtifacts_["arrangement"].toObject());
                session_.redo();return;
            case 338:{
                workflowCase("library-insert-redo",parts.size()==3);
                openPalette();
                auto* search=layers_->findChild<QLineEdit*>("library_search");
                search->setText("console");
                auto* table=layers_->findChild<QTableWidget*>("library_items");
                auto* trash=qobject_cast<QToolButton*>(table->cellWidget(table->currentRow(),4));
                workflowCase("library-row-delete",trash&&table->columnWidth(4)>=36&&trash->width()<=table->columnWidth(4)&&!table->cellWidget(table->rowCount()-1,4));
                if(trash)trash->click();
                search->clear();
                workflowCase("library-remove-independent",layers_->findChild<QTableWidget*>("library_items")->rowCount()==28&&parts.size()==3);
                placeTemplate();return;
            }
            case 339:{
                workflowCase("library-seat-mass",std::abs(fs::arr::totals(a).kg-69.2)<1e-6);
                layers_->openEquipmentDefinition(layers_->selectedLayerId(),true);
                layers_->findChild<QLineEdit*>("equipment_path")->setText(workflowOutput_+"/../grid.obj");
                click("equipment_source_apply");return;
            }
            case 340:{
                bool correct=false;
                for(auto v:types){
                    const auto t=v.toObject();const auto raw=t["mesh"].toString();
                    if(raw.size()<=1024*1024)continue;
                    const auto geo=fs::arr::EquipmentMesh::decode(raw);
                    correct=geo.points.size()==67600&&geo.faces.size()==67081&&geo.faces.last().contains(67599);
                }
                workflowCase("library-wide-indices",correct&&parts.size()==5);
                click("equipment_library_save",false);
                layerDialog_->grab().save(workflowOutput_+"/library-large.png");
                number("equipment_kg",11.25);return;
            }
            case 341:{
                workflowCase("library-large-edit",std::abs(fs::arr::totals(a).kg-80.45)<1.e-6);
                workflowArtifacts_["library-layout-sha"]=QString::fromLatin1(QCryptographicHash::hash(
                    QJsonDocument(a).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex());
                session_.save(workflowOutput_+"/library-boat.fbm");return;
            }
            case 342:session_.load(workflowOutput_+"/library-boat.fbm");return;
            case 343:{
                workflowCase("library-reopen-independent",workflowArtifacts_["library-layout-sha"]==QString::fromLatin1(
                    QCryptographicHash::hash(QJsonDocument(a).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex()));
                openLayers();tab(1);
                layers_->findChild<QLineEdit*>("library_search")->setText("grid");
                placeTemplate();return;
            }
            case 344:{
                workflowCase("library-large-reuse",parts.size()==6&&std::abs(fs::arr::totals(a).kg-80.45)<1.e-6);
                workflowStage_=328;
                layerDialog_->close();
                if(QFile::exists(workflowOutput_+"/../layer-workshop.fbm")){
                    session_.load(workflowOutput_+"/../layer-workshop.fbm");return;
                }
                finishWorkflow();return;
            }
            case 328:{
                openLayers();tab(0);layerDialog_->showMaximized();
                QApplication::setActiveWindow(layerDialog_);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                workflowCase("5415-layer-controls-visible",observe("5415-open"));
                workflowArtifacts_["5415-start-ms"]=workflowTimer_.elapsed();
                auto* list=layers_->findChild<QListWidget*>("layer_list");
                auto* add=list->itemWidget(list->item(list->count()-1))->findChild<QToolButton*>();
                mouse(add,add->rect().center());
                if(!session_.busy())throw std::runtime_error("5415 plus did not start");
                mouse(list->viewport(),list->visualItemRect(list->item(0)).center());
                workflowCase("5415-working-during-add",observe("5415-immediate"));

                workflowCase("5415-select-bare-hull",selectionKind_==HullEntity::Face&&!m->faces.isEmpty()
                    &&entitySelection_.size()==m->faces.size()
                    &&std::all_of(m->faces.cbegin(),m->faces.cend(),[this](const auto& face){return entitySelection_.contains(face.id);}));
                workflowCase("5415-new-layer-visible",list->count()==3&&list->item(1)->data(Qt::UserRole).toULongLong()!=0);
                auto* fixed=layers_->findChild<QComboBox*>("layer_fixed_weight");
                auto* movement=fixed;
                const auto before=movement->mapTo(layers_,QPoint());
                fixed->setCurrentIndex(1);
                auto* f=layers_->findChild<QDoubleSpinBox*>("equipment_fkg");
                workflowCase("5415-fixed-pane",layers_->findChild<QTableWidget*>("layer_measurements_table")->isVisible()&&f->isVisible()&&f->isEnabled()&&fixed->currentIndex()==1);
                QApplication::setActiveWindow(layerDialog_);
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                workflowCase("layer-weight-keeps-toggle-position",movement->mapTo(layers_,QPoint())==before);
                observe("5415-input");
                workflowArtifacts_["5415-input-ms"]=workflowTimer_.elapsed()-workflowArtifacts_["5415-start-ms"].toInteger();
                tab(1);
                placeTemplate();
                if(!session_.busy())throw std::runtime_error("5415 equipment click failed");
                return;
            }
            case 329:
                workflowArtifacts_["5415-commit-ms"]=workflowTimer_.elapsed()-workflowArtifacts_["5415-start-ms"].toInteger();
                workflowCase("5415-queued-fixed-on-bare-hull",a["weights"].toObject().contains("0"));
                workflowCase("5415-independent-device",parts.size()==1&&!parts.begin().value().toObject().contains("layer"));
                layerDialog_->close();workflowStage_=717;session_.load(workflowOutput_+"/vertex-type.fbm");return;
            }
        }
        switch(stage){
        case 0:{
            QTimer::singleShot(0,this,[this]{
                auto* dialog=qobject_cast<QDialog*>(frontStudioDialog());
                if(!dialog)return;
                QComboBox* units=nullptr;
                for(auto* combo:dialog->findChildren<QComboBox*>())
                    if(combo->property("field")=="units"){units=combo;break;}
                if(!units){workflowCase("unit-buttons-hover-readable",false);dialog->reject();return;}
                auto* buttons=dynamic_cast<StudioOptionButtons*>(units);
                bool readable=buttons&&units->count()==3&&units->findData("metric-mm")>=0;
                QJsonArray hover;
                if(buttons)for(int row:{2,1,0}){
                    auto* button=buttons->option(row);
                    if(!button||!button->isVisible()){readable=false;continue;}
                    button->setAttribute(Qt::WA_UnderMouse,true);
                    QEnterEvent enter(QPointF(5,5),QPointF(5,5),button->mapToGlobal(QPoint(5,5)));QApplication::sendEvent(button,&enter);
                    const auto capture=units->grab(QRect(button->mapTo(units,QPoint()),button->size()));
                    QImage composed(capture.size(),QImage::Format_RGB32);
                    composed.setDevicePixelRatio(capture.devicePixelRatio());
                    composed.fill(dialog->palette().window().color());
                    {QPainter painter(&composed);painter.drawPixmap(0,0,capture);}
                    auto evidence=buttonInkEvidence(composed);
                    evidence["item"]=button->text();
                    readable&=!button->text().isEmpty()&&button->isEnabled()&&evidence["legible_pixels"].toInt()>4;
                    hover.append(evidence);
                    button->setAttribute(Qt::WA_UnderMouse,false);
                    QEvent leave(QEvent::Leave);QApplication::sendEvent(button,&leave);
                }
                workflowArtifacts_["unit_buttons_hover"]=hover;
                units->grab().save(workflowOutput_+"/views/unit-buttons-hover.png");
                workflowCase("unit-buttons-hover-readable",readable);
                dialog->reject();
            });
            modelingDialog("new");
            editingOriginal_=session_.model();captureWorkflow("original");if(auto* a=action("layer_properties"))a->trigger();else return;
            if(!layerDialog_||!layers_){workflowCases_.append(QJsonObject{{"name","layer_dialog_missing"},{"status","not_run"}});finishWorkflow();return;}
            QApplication::processEvents();layerDialog_->grab().save(workflowOutput_+"/layer-dialog.png");
            const auto usable=layerDialog_->screen()->availableGeometry().size();
            workflowCase("layer-window-sized-for-screen",layerDialog_->width()==qMin(810,usable.width()-32)&&
                layerDialog_->height()==qMin(510,usable.height()-64)&&!layers_->findChild<QWidget*>("object_mode"));
            const auto id=m->layers.front().id;layers_->setSelectedLayerId(id);
            auto* alpha=qobject_cast<QSpinBox*>(layers_->fieldEditor("alpha_blend"));auto* thickness=qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("thickness"));auto* density=qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("material_density"));
            if(!alpha||!thickness||!density){workflowCases_.append(QJsonObject{{"name","layer_fields_unavailable"},{"status","not_run"}});finishWorkflow();return;}
            const auto precise=[](QDoubleSpinBox* editor){
                const auto raw=editor->value();
                const bool formatted=editor->cleanText()==editor->locale().toString(raw,'f',3);
                editor->interpretText();
                return formatted&&editor->value()==raw;
            };
            workflowCase("layer-three-decimal-display-keeps-value",precise(thickness)&&precise(density)&&!session_.busy());
            auto* readings=layers_->findChild<QTableWidget*>("layer_measurements_table");
            workflowCase("automatic-layer-measurements-hidden",readings&&readings->isHidden()&&readings->columnCount()==5&&
                readings->rowCount()==1&&readings->item(0,0)&&readings->item(0,0)->text().section('.',1).size()==3);
            auto* color=layers_->fieldEditor("color");
            workflowCase("layer-color-in-picker",color&&color->isWindow()&&!color->isVisible()&&!alpha->isVisible());
            const auto normalSize=layerDialog_->size();
            layerDialog_->resize(760,560);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            layerDialog_->grab().save(workflowOutput_+"/layer-compact.png");
            for(auto* box:{thickness,density}){
                auto* mark=box->findChild<QWidget*>("studio_numeric_pencil");
                auto* edit=box->findChild<QLineEdit*>();
                workflowCase(QString("pencil-")+box->objectName(),mark&&mark->isVisible()&&edit&&
                    edit->textMargins().left()>=mark->width()&&edit->rect().contains(mark->geometry()),
                    edit?QString("%1 / %2 / %3").arg(edit->width()).arg(edit->fontMetrics().horizontalAdvance(edit->text())).arg(edit->textMargins().left()):QString());
            }
            auto* viewport=layers_->findChild<QListWidget*>("layer_list")->viewport();
            auto* trash=layerButton("delete",id);
            auto* eye=layerButton("visibility",id);
            const auto inside=[viewport](QWidget* button){
                return button&&button->isVisible()&&viewport->rect().contains(QRect(button->mapTo(viewport,QPoint()),button->size()));
            };
            workflowCase("layer-compact-row-actions",inside(trash)&&inside(eye)&&
                trash->mapTo(viewport,QPoint()).x()+trash->width()<=eye->mapTo(viewport,QPoint()).x());
            workflowCase("layer-compact-no-automatic-table",readings&&readings->isHidden()&&!readings->horizontalScrollBar()->isVisible());
            workflowCase("layer-compact-fields-together",
                thickness->isVisible()&&density->isVisible()&&thickness->mapTo(layers_,QPoint()).y()==density->mapTo(layers_,QPoint()).y());
            layerDialog_->resize(normalSize);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            auto revision=m->revision;auto* control=qobject_cast<QCheckBox*>(layers_->fieldEditor("control_net_visible"));
            if(control){control->setChecked(false);workflowCase("layer-control-net-is-display-only",m->revision==revision&&hiddenControlLayers_.contains(id));control->setChecked(true);}
            workflowCase("layer-window-has-no-apply-button",!layers_->findChild<QPushButton*>("layer_apply"));
            auto* colorList=layers_->findChild<QListWidget*>("layer_list");
            const auto swatch=QPoint(10,colorList->visualItemRect(colorList->currentItem()).center().y());
            for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                QMouseEvent e(type,swatch,viewport->mapToGlobal(swatch),Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(viewport,&e);
            }
            workflowCase("swatch-opens-color-and-transparency",color->isVisible()&&alpha->isVisible()&&alpha->window()==color);
            color->grab().save(workflowOutput_+"/layer-color.png");
            auto* slider=alpha->parentWidget()->findChild<QSlider*>();
            if(!slider)throw std::runtime_error("Layer transparency slider unavailable");
            slider->setSliderDown(true);slider->setSliderPosition(10);slider->setSliderPosition(25);
            workflowCase("slider-previews-values-without-submitting-while-held",alpha->value()==25&&!session_.busy());
            slider->setSliderDown(false);color->close();
            workflowCase("slider-release-starts-one-property-edit",session_.busy());
            auto* text=thickness->findChild<QLineEdit*>();
            if(!text)throw std::runtime_error("Thickness text editor unavailable");
            text->setText(QStringLiteral("10"));key(thickness,Qt::Key_Return);
            workflowCase("layer-enter-keeps-dialog-open",layerDialog_->isVisible());
            auto* densityText=density->findChild<QLineEdit*>();
            if(!densityText)throw std::runtime_error("Density text editor unavailable");
            densityText->setText(QStringLiteral("2"));
            layerDialog_->close(); // Closing with a complete value also leaves the editor.
            workflowArtifacts_["measurements"]=layers_->property("layer_measurements").toJsonObject();
            workflowArtifacts_["property_revision"]=double(revision+3);
            return;
        }
        case 1:{
            workflowCase("layer-changes-reach-document-without-apply",
                m->revision==quint64(workflowArtifacts_["property_revision"].toDouble())&&m->layers.front().alphaBlend==191
                &&m->layers.front().thickness==10&&m->layers.front().materialDensity==2);
            openLayers();captureWorkflow("alpha");workflowStage_=27;layerHistory(false);return;
        }
        case 27:{
            const auto* density=qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("material_density"));
            workflowCase("undo-reverts-only-last-layer-property",m->layers.front().alphaBlend==191&&m->layers.front().thickness==10
                &&m->layers.front().materialDensity==editingOriginal_->layers.front().materialDensity
                &&density->value()==m->layers.front().materialDensity);
            layerHistory(true);return;
        }
        case 28:{
            workflowCase("redo-restores-layer-property-and-control",m->layers.front().materialDensity==2
                &&qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("material_density"))->value()==2);
            auto* list=layers_->findChild<QListWidget*>("layer_list");
            auto* footer=list->itemWidget(list->item(list->count()-1));
            auto* add=footer->findChild<QToolButton*>();
            if(!add||!add->isEnabled())throw std::runtime_error("Layer add button unavailable");
            workflowCase("plus-follows-last-layer",list->count()==m->layers.size()+1&&add->geometry().left()==0&&add->icon().name()=="studio-add-one");
            if(m->layers.size()==1)workflowCase("last-layer-not-removable",!layerButton("delete",m->layers.front().id)->isEnabled());
            // Replay the drag below the rows, including a release back over a layer.
            auto* viewport=list->viewport();
            auto* explanation=layers_->findChild<QLabel*>("LayerNoDocument");
            if(!explanation)for(auto* label:layers_->findChildren<QLabel*>())
                if(label->text()==uiText("未打开船模")){explanation=label;break;}
            const auto selected=layers_->selectedLayerId();
            auto* color=layers_->fieldEditor("color");
            const auto value=color->property("colorValue");
            const auto geometry=viewport->geometry();
            const auto footerRect=list->visualItemRect(list->item(list->count()-1));
            const auto footerBottom=footerRect.bottom();
            const QPoint from(viewport->width()/3,footerBottom+20);
            const QPoint finish(viewport->width()/2,footerBottom+55);
            bool stable=explanation && selected && viewport->rect().contains(finish) && !list->itemAt(from);
            const auto send=[&](QEvent::Type type,QPoint point){
                QMouseEvent event(type,point,viewport->mapToGlobal(point),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(viewport,&event);
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                const auto* current=list->currentItem();
                stable&=explanation&&explanation->isHidden()&&layers_->selectedLayerId()==selected&&
                    current&&current->data(Qt::UserRole).toULongLong()==selected&&
                    color->isEnabled()&&color->property("colorValue")==value&&viewport->geometry()==geometry;
            };
            for(int i=0;i<3;++i){
                send(QEvent::MouseButtonPress,from);
                send(QEvent::MouseMove,i==1?QPoint(from.x(),footerRect.center().y()):finish);
                send(QEvent::MouseMove,from);
                send(QEvent::MouseButtonRelease,i==2?list->visualItemRect(list->item(0)).center():finish);
            }
            const QPoint footerBlank(from.x(),footerRect.center().y());
            send(QEvent::MouseButtonPress,footerBlank);
            send(QEvent::MouseMove,finish);
            send(QEvent::MouseButtonRelease,finish);
            workflowCase("blank-layer-drag-keeps-selection-and-properties-stable",stable&&!session_.busy()&&session_.model().get()==m);
            send(QEvent::MouseButtonPress,from);send(QEvent::MouseButtonRelease,from);
            workflowCase("flat-empty-click-clears",list->selectedItems().isEmpty()&&entitySelection_.isEmpty());
            workflowStage_=2;QApplication::setActiveWindow(layerDialog_);add->setFocus();add->click();return;
        }
        case 2:{
            const auto& added=m->layers.back();auto* name=layers_->findChild<QLineEdit*>("layer_inline_name");
            const auto expected=QStringLiteral("图层 ")+QString::number(added.defaultNameNumber.value_or(-1));
            workflowCase("inline-layer-add-selects-default-name",added.defaultNameNumber&&layers_->selectedLayerId()==added.id&&name&&
                name->selectedText()==expected,name?name->selectedText():QString());
            workflowCase("inline-layer-add-focuses-name",name&&layerDialog_->focusWidget()==name,
                layerDialog_->focusWidget()?layerDialog_->focusWidget()->objectName():QString());
            auto* list=layers_->findChild<QListWidget*>("layer_list");
            workflowCase("trash-targets-individual-layer",layerButton("delete",added.id)->isEnabled()&&
                !layerButton("delete",m->layers.front().id)->isEnabled());
            layerDialog_->grab().save(workflowOutput_+"/layer-inline-controls.png");
            const auto originalLanguage=uiLanguage();
            const auto number=QString::number(added.defaultNameNumber.value_or(-1));
            const QPair<const char*,QString> localizedNames[]={
                {"zh",QStringLiteral("图层")},{"en",QStringLiteral("Layer")},{"ru",QStringLiteral("Слой")},
                {"ja",QStringLiteral("レイヤー")},{"de",QStringLiteral("Ebene")},
                {"fr",QStringLiteral("Calque")},{"es",QStringLiteral("Capa")},
            };
            for(const auto& [locale, caption]:localizedNames){
                const bool switched=setUiLanguage(locale).isEmpty()&&uiLanguage()==QLatin1String(locale);
                const auto expectedName=caption+QLatin1Char(' ')+number;
                const auto rowName=list->item(list->count()-2)->text();
                const auto fieldName=name?name->text():QString();
                workflowCase(QStringLiteral("generated-layer-name-follows-language-")+QLatin1String(locale),
                    switched&&added.defaultNameNumber&&rowName==expectedName&&fieldName==expectedName,
                    QStringLiteral("Row: %1; name field: %2").arg(rowName,fieldName));
            }
            if(!setUiLanguage(originalLanguage).isEmpty())throw std::runtime_error("Could not restore probe language");
            editingLayer_=added.id;
            if(!name)throw std::runtime_error("Inline layer editor unavailable");
            name->insert(QStringLiteral("Uncommitted layer name"));
            key(name,Qt::Key_Z,Qt::ControlModifier);
            workflowCase("inline-name-undo-is-local-to-typing",name->text()==expected&&!session_.busy());
            key(name,Qt::Key_Escape);
            workflowCase("inline-name-escape-leaves-dialog-open-and-name-unchanged",layerDialog_->isVisible()&&!session_.busy()&&
                         !layers_->findChild<QLineEdit*>("layer_inline_name")&&list->currentItem()->text()==expected);
            workflowCase("layer-side-panel-has-no-duplicate-controls",!layers_->fieldEditor("name")&&!layers_->fieldEditor("visible"));
            auto* viewport=list->viewport();const auto click=list->visualItemRect(list->currentItem()).topLeft()+QPoint(64,12);
            auto* target=viewport->childAt(click);if(!target)target=viewport;
            for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease,QEvent::MouseButtonDblClick}){
                QMouseEvent event(type,target->mapFrom(viewport,click),viewport->mapToGlobal(click),Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(target,&event);
            }
            name=layers_->findChild<QLineEdit*>("layer_inline_name");
            workflowCase("double-click-edits-name-in-row",name&&name->isVisible()&&name->parentWidget()==viewport&&name->geometry().contains(click));
            if(!name)throw std::runtime_error("Double-click did not open the layer-name editor");
            qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("thickness"))->setValue(8.5);
            layers_->fieldEditor("color")->setProperty("colorValue",0x112233);
            workflowCase("layer-calculation-flags-removed",!layers_->fieldEditor("developable")&&!layers_->fieldEditor("use_in_hydrostatics"));
            name->setText(QStringLiteral("Edited test layer"));
            workflowStage_=23;key(name,Qt::Key_Return);
            if(!session_.busy())throw std::runtime_error("Inline rename did not start a revision");
            layers_->setSelectedLayerId(m->layers.front().id);
            workflowCase("layer-switch-loads-the-other-layers-properties",
                         qobject_cast<QDoubleSpinBox*>(layers_->fieldEditor("thickness"))->value()==10);
            return;
        }
        case 23:{
            const auto* edited=m->layer(editingLayer_);
            workflowCase("queued-properties-and-rename-stay-with-original-layer-after-switch",
                edited&&edited->name=="Edited test layer"&&edited->thickness==8.5&&edited->color==0x112233
                &&m->layers.front().thickness==10);
            layers_->setSelectedLayerId(editingLayer_);
            auto* eye=layerButton("visibility",editingLayer_);
            if(!eye||!eye->isEnabled())throw std::runtime_error("Layer visibility button unavailable");
            workflowCase("visible-layer-has-eye-icon",eye->icon().name()=="studio-menu:LayerVisible"&&eye->isChecked());
            workflowCase("visible-eye-paints-only-icon",eyePaint(eye,false));
            eye->setDown(true);workflowCase("pressed-eye-does-not-paint-a-filled-button",eyePaint(eye,false));eye->setDown(false);
            auto* otherEye=layerButton("visibility",m->layers.front().id);
            const bool otherVisible=otherEye->isChecked();
            workflowStage_=24;eye->click();
            workflowCase("other-eye-remains-interactive-during-update",session_.busy()&&otherEye->isEnabled()&&otherEye->isChecked()==otherVisible);
            otherEye->setDisabled(true);workflowCase("disabled-eye-still-paints-only-gray-icon",eyePaint(otherEye,true));otherEye->setEnabled(true);
            const auto start=eye->mapToGlobal(eye->rect().center()),end=otherEye->mapToGlobal(otherEye->rect().center());
            const auto mouse=[eye](QEvent::Type type,QPoint at){
                QMouseEvent event(type,eye->mapFromGlobal(at),at,
                    type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(eye,&event);
            };
            mouse(QEvent::MouseButtonPress,start);
            mouse(QEvent::MouseMove,end);
            mouse(QEvent::MouseMove,start);
            mouse(QEvent::MouseButtonRelease,end);
            workflowCase("layer-eye-sweep-inverts-both-states-once-before-commit",
                session_.busy()&&otherEye->isChecked()!=otherVisible&&eye->isChecked());
            eye->click();otherEye->click();
            workflowArtifacts_["eye_burst_expected_revision"]=double(m->revision+5);
            workflowArtifacts_["other_layer_visibility"]=otherVisible;
            layerDialog_->grab().save(workflowOutput_+"/layer-busy-eyes.png");
            return;
        }
        case 24:{
            workflowCase("rapid-eye-changes-all-committed",m->revision==quint64(workflowArtifacts_["eye_burst_expected_revision"].toDouble())&&m->layers.front().visible==workflowArtifacts_["other_layer_visibility"].toBool());
            auto* eye=layerButton("visibility",editingLayer_);
            workflowCase("eye-click-hides-layer-and-preserves-properties",eye&&!eye->isChecked()&&eye->icon().name()=="studio-menu:LayerHidden"&&
                         !m->layer(editingLayer_)->visible&&m->layer(editingLayer_)->thickness==8.5);
            if(!eye||!eye->isEnabled())throw std::runtime_error("Hidden layer visibility button unavailable");
            workflowCase("hidden-eye-paints-only-icon",eyePaint(eye,false));
            layerDialog_->grab().save(workflowOutput_+"/layer-hidden-eye.png");
            workflowStage_=25;eye->click();return;
        }
        case 25:{
            auto* eye=layerButton("visibility",editingLayer_);
            workflowCase("second-eye-click-shows-layer",eye&&eye->isChecked()&&eye->icon().name()=="studio-menu:LayerVisible"&&m->layer(editingLayer_)->visible);
            auto* trash=layerButton("delete",editingLayer_);
            if(!trash||!trash->isEnabled())throw std::runtime_error("Layer trash button unavailable");
            workflowArtifacts_["before_layer_delete_revision"]=double(m->revision);workflowStage_=20;
            auto* list=layers_->findChild<QListWidget*>("layer_list");
            auto listed=[&]{for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toULongLong()==editingLayer_)return true;return false;};
            QElapsedTimer timer;timer.start();trash->click();
            workflowArtifacts_["layer_delete_feedback_ms"]=timer.nsecsElapsed()/1e6;
            workflowCase("direct-delete-updates-before-publication",session_.busy()&&!listed()&&list->isEnabled());
            timer.restart();layerHistory(false);
            workflowArtifacts_["layer_undo_feedback_ms"]=timer.nsecsElapsed()/1e6;
            workflowCase("immediate-undo-restores-row-before-publication",session_.busy()&&listed()&&list->isEnabled());
            layerHistory(false);layerHistory(true);
            workflowCase("excess-undo-preserves-layer-redo",session_.busy()&&!listed()&&list->isEnabled());
            return;
        }
        case 20:
            workflowCase("queued-delete-undo-redo-commit-count",m->revision==quint64(workflowArtifacts_["before_layer_delete_revision"].toDouble())+3);
            workflowCase("trash-deletes-only-target-layer",!m->layer(editingLayer_)&&m->layers.size()==editingOriginal_->layers.size());
            layerHistory(false);return;
        case 21:
            workflowCase("undo-restores-deleted-layer",m->layer(editingLayer_)&&m->layers.back().id==editingLayer_&&m->layer(editingLayer_)->name=="Edited test layer");
            layerHistory(true);return;
        case 22:
            workflowCase("redo-removes-layer-again-from-layer-window",!m->layer(editingLayer_));
            workflowStage_=26;layerHistory(false);return;
        case 26:{
            workflowStage_=3;
            auto* list=layers_->findChild<QListWidget*>("layer_list");
            auto start=list->visualItemRect(list->item(0)).center();
            auto end=list->visualItemRect(list->item(list->count()-1)).center();
            auto* viewport=list->viewport();
            auto* target=viewport->childAt(start);
            if(!target)target=viewport;
            auto mouse=[target,viewport](QEvent::Type type,QPoint pos,Qt::MouseButton button,Qt::MouseButtons buttons){
                QMouseEvent event(type,target->mapFrom(viewport,pos),viewport->mapToGlobal(pos),button,buttons,Qt::NoModifier);
                QApplication::sendEvent(target,&event);
            };
            mouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
            if(!session_.busy())throw std::runtime_error("Layer drag did not request a reorder");
            return;
        }
        case 3:
            workflowCase("reorder-preserves-selected-stable-layer",m->layers.back().id==layers_->selectedLayerId());captureWorkflow("reordered");session_.undo();return;
        case 4:captureWorkflow("undo-reorder");session_.redo();return;
        case 5:{
            captureWorkflow("redo-reorder");layerDialog_->close();
            workflowArtifacts_["history_toolbar"]=QJsonObject{{"redo_first_layer",double(m->layers.front().id)}};
            workflowStage_=100;modelUiStep();return;
        }
        case 6:session_.load(workflowOutput_+"/layers.fbm");return;
        case 7:{
            captureWorkflow("reopened");layerDialog_->close();
            if(property("verify_layer_ui_only").toBool()){
                workflowStage_=300;modelUiStep();return;
            }
            auto* view=selectionModeView();
            if(!view||!view->chooseSelectionMode(HullEntity::Edge))throw std::runtime_error("Viewport edge selection unavailable");
            if(auto* a=action("place_point"))a->trigger();else return;
            workflowCase("point-placement-switches-from-edge-selection",selectionKind_==HullEntity::Point&&placePoint_->isChecked());
            workflowCase("viewport-selection-matches-point-placement",view->preferredSelectionKind()==HullEntity::Point);
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);workflowArtifacts_["point_workspace_before"]=workspace();
            HullView* body=nullptr;for(auto* v:views_)if(v->projection()==HullProjection::Body)body=v;if(!body)throw std::runtime_error("Missing body view");
            workflowOriginalPoint_={0,.75,1.25};workflowPoint_=m->points.size();auto screenPoint=workflowOriginalPoint_;if(!m->bothSides && screenPoint.x<=(m->useDefaultSplitSectionLocation?double(float(m->length*.5)):m->splitSectionLocation))screenPoint.y=-screenPoint.y;auto pixel=body->project(screenPoint);
            QMouseEvent press(QEvent::MouseButtonPress,pixel,pixel,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(body,&press);
            QMouseEvent release(QEvent::MouseButtonRelease,pixel,pixel,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(body,&release);return;
        }
        case 8:{
            workflowCase("view-click-adds-one-control-point",m->points.size()==qsizetype(workflowPoint_+1));
            workflowCase("placed-point-selected-in-all-views",selection_.size()==1&&std::all_of(views_.begin(),views_.end(),[this](auto* v){return v->selectedPoints()==selection_;}));
            workflowCase("placement-remains-active-after-click",placePoint_->isChecked()&&std::all_of(views_.begin(),views_.end(),[](auto* v){return v->pointPlacement()==(v->projection()!=HullProjection::Perspective);}));
            if(selection_.size()==1){const auto* p=m->point(*selection_.begin());workflowCase("body-click-uses-zero-x",p&&std::abs(p->position.x-workflowOriginalPoint_.x)<1e-6&&std::abs(p->position.y-.75)<1e-5&&std::abs(p->position.z-1.25)<1e-5);}
            workflowCase("creation-does-not-open-full-sidebar",inspector_->isHidden());
            workflowCase("creation-keeps-two-splitter-panes",qobject_cast<QSplitter*>(centralWidget())->count()==2);
            workflowCase("point-popup-preserves-four-view-layout",workspace()==workflowArtifacts_["point_workspace_before"].toArray());
            workflowCase("point-popup-represents-new-selected-point",pointPopup_&&pointPopup_->isVisible()&&selection_.contains(pointPopup_->pointId()));
            if(!pointPopup_||!pointPopup_->isVisible())throw std::runtime_error("Point popup was not presented");
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            workflowCase("point-popup-avoids-created-point",pointPopup_->property("avoids_anchor").toBool());
            bool inputsReachable=true;
            for(auto* field:pointPopup_->findChildren<QDoubleSpinBox*>()){
                if(!field->isVisible())continue;
                auto* hit=pointPopup_->parentWidget()->childAt(field->mapTo(pointPopup_->parentWidget(),field->rect().center()));
                inputsReachable&=hit&&(hit==field||field->isAncestorOf(hit));
            }
            workflowCase("point-popup-inputs-above-view-dividers",inputsReachable);
            workflowArtifacts_["placed_point_id"]=double(pointPopup_->pointId());
            workflowArtifacts_["placed_point_initial_y"]=m->point(pointPopup_->pointId())->position.y;
            grab().save(workflowOutput_+"/point-popup.png");captureWorkflow("point");
            workflowCase("point-popup-has-no-confirm-button",pointPopup_->findChildren<QPushButton*>().isEmpty());
            for(auto* field:pointPopup_->findChildren<QDoubleSpinBox*>()){
                if(field->property("point_popup_axis")!=1||!field->isVisible())continue;
                field->selectAll();
                QKeyEvent type(QEvent::KeyPress,Qt::Key_unknown,Qt::NoModifier,field->locale().toString(1.5,'f',1));
                auto* input=field->findChild<QLineEdit*>();
                QApplication::sendEvent(input,&type);
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                QApplication::sendEvent(input,&enter);
                return;
            }
            throw std::runtime_error("Point popup Y field unavailable");
        }
        case 9:{
            const auto id=fs::EntityId(workflowArtifacts_["placed_point_id"].toDouble());const auto* point=m->point(id);
            workflowCase("popup-typing-updates-the-new-point",point&&std::abs(point->position.y-1.5)<1e-6);
            workflowCase("popup-edit-keeps-selection-and-placement",selection_.contains(id)&&placePoint_->isChecked()&&inspector_->isHidden()&&pointPopup_->isVisible());
            workflowCase("popup-edit-preserves-workspace",workspace()==workflowArtifacts_["point_workspace_before"].toArray());
            captureWorkflow("edited-point");
            workflowStage_=90;
            QKeyEvent key(QEvent::KeyPress,Qt::Key_Z,Qt::ControlModifier);
            QApplication::sendEvent(pointPopup_,&key);
            if(!session_.busy())throw std::runtime_error("Point coordinate undo did not start");
            return;
        }
        case 90:{
            const auto* point=m->point(fs::EntityId(workflowArtifacts_["placed_point_id"].toDouble()));
            workflowCase("popup-ctrl-z-restores-original-coordinate",point&&point->position.y==workflowArtifacts_["placed_point_initial_y"].toDouble());
            redo_->trigger();return;
        }
        case 91:{
            const auto* point=m->point(fs::EntityId(workflowArtifacts_["placed_point_id"].toDouble()));
            workflowCase("popup-coordinate-redo",point&&std::abs(point->position.y-1.5)<1e-6);
            workflowStage_=10;
            auto* body=views_[1];const auto pixel=body->project({m->maximum.x,2,2});
            QMouseEvent press(QEvent::MouseButtonPress,pixel,pixel,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(body,&press);
            QMouseEvent release(QEvent::MouseButtonRelease,pixel,pixel,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(body,&release);return;
        }
        case 10:{
            workflowCase("continuous-placement-adds-a-second-point",m->points.size()==qsizetype(workflowPoint_+2)&&pointPopup_->isVisible()&&selection_.contains(pointPopup_->pointId()));
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(pointPopup_,&escape);
            workflowCase("popup-escape-ends-placement",!pointPopup_->isVisible()&&!placePoint_->isChecked()&&std::none_of(views_.begin(),views_.end(),[](auto* view){return view->pointPlacement();}));
            session_.undo();return;
        }
        case 11:session_.undo();return; // Undo the first point's coordinate edit.
        case 12:session_.undo();return; // Undo creation of the first point.
        case 13:captureWorkflow("undo-point");session_.redo();return;
        case 14:{
            captureWorkflow("redo-point");auto* view=views_[0];view->setAnimationsEnabled(false);
            const auto id=fs::EntityId(workflowArtifacts_["placed_point_id"].toDouble());
            if(!m->point(id))throw std::runtime_error("Missing control point for release-frame check");
            view->finishPresentation();
            selectPoints({id});
            const auto start=view->projectControlPoint(id);
            const auto preview=start+QPointF(-25,-18);
            const auto end=start+QPointF(-32,-22);
            const auto ink=dragPixel(view,start);
            const auto originalModel=view->snapshot();
            const auto mouse=[view](QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons down){
                QMouseEvent event(type,point,view->mapToGlobal(point),button,down,Qt::NoModifier);
                QApplication::sendEvent(view,&event);
            };
            mouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseMove,preview,Qt::NoButton,Qt::LeftButton);
            workflowCase("point-drag-painted-at-pointer",!ink.isEmpty()&&dragPixel(view,preview)==ink&&dragPixel(view,start)!=ink);
            mouse(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
            const auto atRelease=dragPixel(view,end),oldAtRelease=dragPixel(view,start);
            workflowCase("point-release-keeps-final-pixels-while-model-is-pending",
                session_.busy()&&view->snapshot()==originalModel&&atRelease==ink&&oldAtRelease!=ink);
            workflowArtifacts_["point_release"]=QJsonObject{{"x",end.x()},{"y",end.y()},{"ink",ink}};
            return;
        }
        case 15:{
            auto* view=views_[0];
            const auto id=fs::EntityId(workflowArtifacts_["placed_point_id"].toDouble());
            const auto release=workflowArtifacts_["point_release"].toObject();
            const QPointF end(release["x"].toDouble(),release["y"].toDouble());
            workflowCase("point-commit-matches-release-frame",
                QLineF(view->projectControlPoint(id),end).length()<.05&&dragPixel(view,end)==release["ink"].toString());
            session_.undo();return;
        }
        case 16:{
            auto* view=views_[0];
            const auto id=fs::EntityId(workflowArtifacts_["placed_point_id"].toDouble());
            const auto release=workflowArtifacts_["point_release"].toObject();
            const QPointF end(release["x"].toDouble(),release["y"].toDouble());
            selectPoints({id});
            const auto ink=release["ink"].toString();
            workflowCase("point-undo-clears-release-preview",
                m->point(id)&&QLineF(view->projectControlPoint(id),end).length()>20&&
                dragPixel(view,view->projectControlPoint(id))==ink&&dragPixel(view,end)!=ink);
            auto* perspective=views_[3];
            const auto orbit=[perspective](QPointF delta){
                const QPointF start=perspective->rect().center();
                const auto send=[perspective](QEvent::Type type,QPointF at,Qt::MouseButton button,Qt::MouseButtons down){
                    QMouseEvent event(type,at,perspective->mapToGlobal(at),button,down,Qt::NoModifier);
                    QApplication::sendEvent(perspective,&event);
                };
                send(QEvent::MouseButtonPress,start,Qt::MiddleButton,Qt::MiddleButton);
                send(QEvent::MouseMove,start+delta,Qt::NoButton,Qt::MiddleButton);
                send(QEvent::MouseButtonRelease,start+delta,Qt::MiddleButton,Qt::NoButton);
                return perspective->interactionMotionEvidence();
            };
            const auto initial=perspective->interactionMotionEvidence();
            const auto right=orbit({24,0}),down=orbit({0,20});
            workflowCase("perspective-middle-drag-reverses-horizontal-orbit",
                right["camera_yaw"].toDouble()<initial["camera_yaw"].toDouble()&&right["camera_pitch"]==initial["camera_pitch"]);
            workflowCase("perspective-middle-drag-down-increases-pitch",
                down["camera_pitch"].toDouble()>right["camera_pitch"].toDouble()&&down["camera_yaw"]==right["camera_yaw"]);
            const bool restoreMotion=down["motion_enabled"].toBool();
            perspective->setAnimationsEnabled(false);
            perspective->fit();
            const QPointF probeDelta(16,12),anchor=perspective->rect().center();
            const auto angles=[](const QJsonObject& before,const QJsonObject& after){
                return QPointF(before["camera_yaw"].toDouble()-after["camera_yaw"].toDouble(),
                    after["camera_pitch"].toDouble()-before["camera_pitch"].toDouble());
            };
            const auto sampleDrag=[&]{const auto before=perspective->interactionMotionEvidence();return angles(before,orbit(probeDelta));};
            const auto sameAngles=[](QPointF a,QPointF b){return (a-b).manhattanLength()<1e-8;};
            const auto fitted=sampleDrag();
            perspective->zoomAt(anchor,2.);
            const auto zoomed=sampleDrag();
            perspective->zoomAt(anchor,2.);
            const auto closeup=sampleDrag();
            perspective->fit();
            const auto refitted=sampleDrag();
            perspective->zoomAt(anchor,.5);
            const auto zoomedOut=sampleDrag();
            perspective->fit();perspective->setAnimationsEnabled(restoreMotion);
            workflowCase("perspective-zoom-dampens-orbit-on-both-axes",
                fitted.x()>0&&fitted.y()>0&&sameAngles(zoomed,fitted*std::pow(2.,-.25))&&sameAngles(closeup,fitted/std::sqrt(2.))&&sameAngles(refitted,fitted)&&sameAngles(zoomedOut,fitted));
            selectPoints({});
            QContextMenuEvent menuEvent(QContextMenuEvent::Mouse,{50,50},{50,50});QApplication::sendEvent(view,&menuEvent);
            QJsonArray menuItems;QList<QAction*> saves;for(auto* a:view->findChildren<QAction*>())if(a->property("view_operation").isValid()){menuItems.append(QJsonObject{{"operation",a->property("view_operation").toString()},{"text",a->text()},{"enabled",a->isEnabled()}});if(a->property("view_operation")=="save_image")saves.append(a);}
            workflowArtifacts_["view_menu"]=menuItems;for(auto* menu:view->findChildren<QMenu*>())if(menu->isVisible())menu->grab().save(workflowOutput_+"/view-menu.png");
            if(saves.size()!=1){workflowCases_.append(QJsonObject{{"name","view_export_unavailable"},{"status","not_run"}});finishWorkflow();return;}
            const auto before=view->image();const auto path=workflowOutput_+"/current-view.png";
            // Modal view actions are deliberately queued outside QMenu's
            // release handler. Observe completion after that callback returns.
            saves[0]->trigger();
            QTimer::singleShot(0,this,[this,path,before,view]{
                auto* dialog=qobject_cast<QFileDialog*>(frontStudioDialog());
                if(!dialog||dialog->property("view_operation")!="save_image_file"){finishWorkflow("Missing safe view file dialog");return;}
                dialog->selectFile(path);QMetaObject::invokeMethod(dialog,"accept",Qt::DirectConnection);
                QTimer::singleShot(50,this,[this,path,before,view]{
                    workflowCase("context-export-is-exact-current-view",QImage(path)==before);
                    for(auto* menu:view->findChildren<QMenu*>())menu->hide();
                    workflowStage_=200;modelUiStep();
                });
            });return;
        }
        case 200:{
            using namespace fs::curveEdit;
            fs::ModelSnapshot before,after;
            fs::Section oldSection;
            oldSection.kind=3;oldSection.index=2;oldSection.paths={{{0,0,1},{5,1,1},{10,0,1}}};
            before.sections={oldSection};
            auto split=oldSection;split.paths={{{0,0,1},{4,1,1}},{{6,1,1},{10,0,1}}};after.sections={split};
            auto motion=Motion::between(before,after,{},{});
            if(!motion)throw std::runtime_error("Missing section split transition");
            const Key key{3,2};
            const auto splitAt=motion->frameAt(Motion::DurationMs/2).at(key);
            workflowCase("curve-motion-split-fades-without-linking-branches",
                splitAt.size()==3&&splitAt[0].path.size()==3&&splitAt[0].opacity<1&&
                splitAt[1].path.back().x==4&&splitAt[2].path.front().x==6&&
                splitAt[1].opacity>0&&splitAt[1].opacity<1);
            motion->start();
            auto next=after;
            next.sections[0].paths[0].back().y+=2;
            const auto chained=Motion::between(after,next,{},motion);
            workflowCase("curve-motion-next-edit-reuses-live-branch-after-split",chained&&
                std::count_if(chained->tracks().at(key).begin(),chained->tracks().at(key).end(),
                    [](const auto& track){return track.morph;})==1);
            auto shifted=oldSection;
            shifted.paths={{{10,1,1},{7,2,1},{2,2,1},{0,1,1}}};
            after.sections={shifted};
            motion=Motion::between(before,after,{},{});
            if(!motion)throw std::runtime_error("Missing resampled section transition");
            const auto intermediate=motion->frameAt(Motion::DurationMs/2).at(key);
            const auto end=motion->frameAt(Motion::DurationMs).at(key);
            workflowCase("curve-motion-matches-resampled-path-and-direction",
                intermediate.size()==1&&intermediate.front().opacity==1&&
                intermediate.front().path.front().x==10&&intermediate.front().path.front().y>0&&
                intermediate.front().path.front().y<1&&end.front().path.front().y==1&&
                end.front().path.back().x==0&&end.front().path.back().y==1);

            auto wide=oldSection,dense=oldSection;
            wide.paths={{{0,1,1},{2,2,1},{4,1,1}}};
            dense.paths={QVector<fs::Vec3>{}};
            for(int i=0;i<=4800;++i){const double f=i/4800.;dense.paths[0].append({1+12*f,4+std::sin(f*3.14),1});}
            before.sections={wide};after.sections={dense};
            motion=Motion::between(before,after,{},{});
            const auto& track=motion->tracks().at(key);
            const auto path=motion->frameAt(100).at(key);
            workflowCase("curve-motion-dense-longer-branch-moves-without-fading",track.size()==1&&track[0].morph&&
                path.size()==1&&path[0].opacity==1&&path[0].path.front().x>0&&path[0].path.front().x<1&&
                path[0].path.front().y>1&&path[0].path.front().y<4);

            QSet<fs::EntityId> occupied;
            for(const auto& curve:m->controlCurves)for(const auto id:curve.controls)occupied.insert(id);
            for(const auto& edge:m->edges){
                const auto* point=m->point(edge.a);
                if(!point||point->locked||!point->batchMovable||occupied.contains(edge.a)||occupied.contains(edge.b)||
                    point->position.y<.2||point->position.z<m->maximum.z-1e-6)continue;
                workflowArtifacts_["curve_motion_point"]=double(point->id);
                if(session_.editAuxiliary("create_control",{{"ids",QJsonArray{double(edge.id)}}}))return;
                break;
            }
            throw std::runtime_error("Cannot create control curve for edit motion workflow");
        }
        case 201:{
            const double height=m->minimum.z+(m->maximum.z-m->minimum.z)*.37;
            if(!session_.editSections("add",3,{{"positions",QJsonArray{height}}}))
                throw std::runtime_error("Cannot add waterline for edit motion workflow");
            return;
        }
        case 202:{
            using namespace fs::curveEdit;
            const auto id=fs::EntityId(workflowArtifacts_["curve_motion_point"].toDouble());
            const auto* point=m->point(id);
            if(!point)throw std::runtime_error("Missing motion control point");
            const auto curve=std::find_if(m->controlCurves.begin(),m->controlCurves.end(),
                [id](const auto& curve){return curve.controls.contains(id);});
            if(curve==m->controlCurves.end())throw std::runtime_error("Missing motion control curve");
            workflowArtifacts_["curve_motion_id"]=double(curve->id);
            const auto original=point->position;
            auto target=original;target.y+=.5;
            const auto base=fs::presentation::splineCubics(curve->spline);
            const auto moved=preview(*curve,*m,PointPositions{{id,target}},base);
            const bool first=curve->controls.front()==id;
            workflowArtifacts_["curve_motion_first_endpoint"]=first;
            const auto beforeEnd=first?base.front().front():base.back().back();
            const auto liveEnd=first?moved.front().front():moved.back().back();
            workflowCase("curve-motion-live-preview-follows-connected-control",
                std::abs(liveEnd.y-beforeEnd.y-.5)<1e-6&&liveEnd.x==beforeEnd.x&&liveEnd.z==beforeEnd.z);
            for(auto* view:views_)view->setAnimationsEnabled(true);
            qApp->setProperty("studio_motion_enabled",true);
            if(!session_.movePoint(id,target))throw std::runtime_error("Cannot move section control point");
            return;
        }
        case 203:{
            using namespace fs::curveEdit;
            const Key key{0,fs::EntityId(workflowArtifacts_["curve_motion_id"].toDouble())};
            const auto motion=curveEditMotion_;
            workflowCase("curve-motion-publishes-real-control-and-waterline-edit",
                motion&&motion->contains(key)&&std::any_of(motion->frameAt(Motion::DurationMs/2).begin(),motion->frameAt(Motion::DurationMs/2).end(),
                    [](const auto& item){return item.first.kind==3;}));
            if(!motion||!motion->contains(key)){finishWorkflow("Missing curve motion on model publication");return;}
            const auto first=motion->frameAt(0).at(key);
            const auto middle=motion->frameAt(Motion::DurationMs/2).at(key);
            const auto last=motion->frameAt(Motion::DurationMs).at(key);
            const bool firstEndpoint=workflowArtifacts_["curve_motion_first_endpoint"].toBool();
            const auto endpoint=[firstEndpoint](const auto& paths){
                const auto& cubics=paths.front().cubics;
                return (firstEndpoint?cubics.front().front():cubics.back().back()).y;
            };
            const auto a=endpoint(first),b=endpoint(middle),c=endpoint(last);
            const auto curve=std::find_if(m->controlCurves.begin(),m->controlCurves.end(),[key](const auto& entry){return entry.id==key.id;});
            const auto cubics=fs::presentation::splineCubics(curve->spline);
            const auto exact=(firstEndpoint?cubics.front().front():cubics.back().back()).y;
            workflowCase("curve-motion-intermediate-and-exact-final-positions",
                first.size()==1&&middle.size()==1&&last.size()==1&&
                ((a<b&&b<c)||(a>b&&b>c))&&std::abs(c-exact)<1e-9);
            workflowArtifacts_["curve_motion_before"]=a;
            session_.undo();return;
        }
        case 204:{
            using namespace fs::curveEdit;
            const Key key{0,fs::EntityId(workflowArtifacts_["curve_motion_id"].toDouble())};
            const auto motion=curveEditMotion_;
            bool restored=false;
            if(motion&&motion->contains(key)){
                const auto& cubics=motion->frameAt(Motion::DurationMs).at(key).front().cubics;
                const bool first=workflowArtifacts_["curve_motion_first_endpoint"].toBool();
                restored=std::abs((first?cubics.front().front():cubics.back().back()).y-
                    workflowArtifacts_["curve_motion_before"].toDouble())<1e-9;
            }
            workflowCase("curve-motion-undo-reaches-original-geometry",restored);
            QTimer::singleShot(Motion::DurationMs+20,this,[this]{modelUiStep();});
            return;
        }
        case 205:{
            using namespace fs::curveEdit;
            const auto id=fs::EntityId(workflowArtifacts_["curve_motion_point"].toDouble());
            const auto curve=std::find_if(m->controlCurves.begin(),m->controlCurves.end(),
                [id](const auto& entry){return entry.controls.contains(id);});
            if(curve==m->controlCurves.end())throw std::runtime_error("Missing curve for mouse drag");
            auto* view=views_[2];view->setControlNetVisible(true);view->setFillVisible(false);
            view->fit();view->finishPresentation();setSelectionKind(HullEntity::Point);selectPoints({id});
            view->setGridVisible(false);
            dragControlPoint(*view,id,{14,-24});
            workflowArtifacts_["curve_drag_point_evidence"]=QJsonObject{{"intended",double(id)},{"selected",double(selected_)},
                {"submitted",session_.busy()},{"pending_target",releasedCurvePositions_.contains(id)}};
            if(!session_.busy()||!releasedCurvePositions_.contains(id))throw std::runtime_error("Curve point mouse move was not submitted");
            const auto cubics=preview(*curve,*m,releasedCurvePositions_,fs::presentation::splineCubics(curve->spline));
            const auto xy=view->project(workflowArtifacts_["curve_motion_first_endpoint"].toBool()?cubics.front().front():cubics.back().back());
            workflowArtifacts_["curve_drag_release_pixel"]=QJsonArray{xy.x(),xy.y()};
            return;
        }
        case 206:{
            using namespace fs::curveEdit;
            const auto motion=curveEditMotion_;
            if(!motion)throw std::runtime_error("Curve point drag published without a transition");
            const Key key{0,fs::EntityId(workflowArtifacts_["curve_motion_id"].toDouble())};
            const auto& atRelease=motion->frameAt(0);
            const auto curve=std::find_if(m->controlCurves.begin(),m->controlCurves.end(),[key](const auto& entry){return entry.id==key.id;});
            auto* view=views_[2];
            const auto cubics=motion->contains(key)?atRelease.at(key).front().cubics:fs::presentation::splineCubics(curve->spline);
            const auto end=view->project(workflowArtifacts_["curve_motion_first_endpoint"].toBool()?cubics.front().front():cubics.back().back());
            const auto release=workflowArtifacts_["curve_drag_release_pixel"].toArray();
            workflowCase("curve-motion-mouse-drag-hands-off-without-jump",QLineF(end,{release[0].toDouble(),release[1].toDouble()}).length()<.05);
            bool visibleShift=false;
            for(const auto& [section,tracks]:motion->tracks())if(section.kind==3)for(const auto& track:tracks){
                if(!track.morph||track.from.opacity!=1||track.to.opacity!=1)continue;
                const auto mid=Motion::sample(track,.5);
                for(qsizetype i=0;i<mid.path.size();++i){
                    const auto a=view->project(track.from.path[i]),b=view->project(mid.path[i]),c=view->project(track.to.path[i]);
                    if(QLineF(a,c).length()>1&&QLineF(b,(a+c)/2).length()<.01)visibleShift=true;
                }
            }
            workflowCase("curve-motion-mouse-drag-waterline-visibly-interpolates",visibleShift);
            modelUiStep();return;
        }
        case 207:{
            auto* view=views_[0];view->setControlNetVisible(true);view->setFillVisible(false);view->setGridVisible(true);
            const fs::ControlPoint* lowest=nullptr;
            for(const auto& point:m->points)if(!point.locked&&point.batchMovable&&
                (!lowest||point.position.z<lowest->position.z||(point.position.z==lowest->position.z&&point.position.y>lowest->position.y)))lowest=&point;
            if(!lowest)throw std::runtime_error("Reference animation fixture needs an editable bottom point");
            selectPoints({lowest->id});
            // Keep the coincident keel edge from covering the blue baseline in the captures.
            view->setControlNetVisible(false);
            workflowArtifacts_["datum_before"]=referenceFrameEvidence(*view);
            view->grab().save(workflowOutput_+"/baseline-before.png");
            view->setControlNetVisible(true);
            dragControlPoint(*view,lowest->id,{0,42});
            if(!session_.busy()||!releasedCurvePositions_.contains(lowest->id))throw std::runtime_error("Bottom point drag was not submitted");
            view->setControlNetVisible(false);
            return;
        }
        case 208:{
            using fs::curveEdit::Motion;
            auto* view=views_[0];
            if(!curveEditMotion_||!curveEditMotion_->referenceFrame(0))throw std::runtime_error("Missing baseline and DWL transition after point drag");
            workflowArtifacts_["datum_first"]=referenceFrameEvidence(*view);
            QTimer::singleShot(100,this,[this,view]{workflowArtifacts_["datum_middle"]=referenceFrameEvidence(*view);});
            QTimer::singleShot(Motion::DurationMs+60,this,[this,view]{
                workflowArtifacts_["datum_final"]=referenceFrameEvidence(*view);
                const auto before=workflowArtifacts_["datum_before"].toObject(),first=workflowArtifacts_["datum_first"].toObject();
                const auto middle=workflowArtifacts_["datum_middle"].toObject(),final=workflowArtifacts_["datum_final"].toObject();
                for(const auto* key:{"reference:base:start","reference:dwl:start"}){
                    const auto a=before[key].toObject(),b=first[key].toObject(),c=middle[key].toObject(),d=final[key].toObject();
                    const double y0=a["y"].toDouble(),y1=b["y"].toDouble(),ym=c["y"].toDouble(),y2=d["y"].toDouble();
                    workflowCase(QString("reference-line-and-label-interpolate-")+key,
                        a["line_visible"].toBool()&&b["line_visible"].toBool()&&c["line_visible"].toBool()&&d["line_visible"].toBool()&&
                        std::abs(y0-y1)<.05&&std::abs(y2-y0)>2&&ym>std::min(y1,y2)&&ym<std::max(y1,y2));
                }
                if(!session_.updateProject({{"draft",session_.model()->draft+.5}}))
                    finishWorkflow("Design draft change was not submitted");
            });
            return;
        }
        case 209:{
            const auto motion=curveEditMotion_;
            const auto before=motion?motion->referenceFrame(0):std::nullopt;
            const auto middle=motion?motion->referenceFrame(.5):std::nullopt;
            const auto after=motion?motion->referenceFrame(1):std::nullopt;
            workflowCase("reference-dwl-animates-after-draft-edit",before&&middle&&after&&
                motion->tracks().empty()&&after->waterlineZ==m->waterlineZ&&
                before->minimum.z==after->minimum.z&&before->waterlineZ<middle->waterlineZ&&middle->waterlineZ<after->waterlineZ);
            views_[0]->setControlNetVisible(true);
            modelUiStep();return;
        }
        case 210:{
            workflowCases_.append(QJsonObject{{"name","desktop-input-native-dialog-print-visual-acceptance"},{"status","not_run"}});
            auto before=std::make_shared<fs::ModelSnapshot>(*m),after=std::make_shared<fs::ModelSnapshot>(*m);
            before->sections.clear();after->sections.clear();
            const auto low=m->minimum,high=m->maximum;
            const auto mix=[](double a,double b,double t){return a+(b-a)*t;};
            for(int kind=1;kind<=3;++kind)for(int row=0;row<30;++row){
                fs::Section from,to;
                from.kind=kind;from.index=row;from.color=kind==1?0x805f32:kind==2?0x575faf:0x454f29;
                const double f=(row+1)/31.;
                QVector<fs::Vec3> oldPath,newPath;
                for(int i=0;i<=512;++i){
                    const double t=i/512.,rise=std::sin(t*3.141592653589793);
                    fs::Vec3 p,q;
                    const double wav=.05*std::sin(t*15.)+rise*.17;
                    if(kind==1){p={mix(low.x,high.x,f),mix(low.y,high.y,.20+wav),mix(low.z,high.z,t)};q=p;q.y+=(high.y-low.y)*rise*.12;}
                    else if(kind==2){p={mix(low.x,high.x,t),mix(low.y,high.y,f),mix(low.z,high.z,.30+wav)};q=p;q.z+=(high.z-low.z)*rise*.12;}
                    else {p={mix(low.x,high.x,t),mix(low.y,high.y,.30+wav),mix(low.z,high.z,f)};q=p;q.y+=(high.y-low.y)*rise*.12;}
                    oldPath.append(p);newPath.append(q);
                }
                to=from;from.paths={oldPath};to.paths={newPath};before->sections.append(from);after->sections.append(to);
            }
            resize(1440,900);
            for(auto* view:views_){view->setSnapshot(after);view->fit();view->finishPresentation();view->setCurveEditMotion({});}
            QTimer::singleShot(120,this,[this,before,after]{
                QElapsedTimer plan;plan.start();
                const auto motion=fs::curveEdit::Motion::between(*before,*after,{},{});
                const auto ready=plan.nsecsElapsed()/1.e6;
                if(!motion){finishWorkflow("Missing dense curve performance fixture");return;}
                auto clock=std::make_shared<QElapsedTimer>();
                auto frames=std::make_shared<std::array<QJsonArray,4>>();
                for(size_t i=0;i<views_.size();++i){
                    auto* view=views_[i];
                    view->onHullFrame=[view,frames,clock,i]{
                        const double elapsed=clock->nsecsElapsed()/1.e6;
                        if(elapsed<fs::curveEdit::Motion::DurationMs)
                            (*frames)[i].append(QJsonArray{elapsed,view->lastPaintMs});
                    };
                    view->setCurveEditMotion(motion);
                }
                clock->start();motion->start();
                QTimer::singleShot(fs::curveEdit::Motion::DurationMs+60,this,[this,frames,ready]{
                    QJsonArray views;
                    for(size_t i=0;i<views_.size();++i){
                        auto* view=views_[i];view->onHullFrame={};
                        views.append(QJsonObject{{"projection",int(view->projection())},{"frames",(*frames)[i]},
                            {"width",view->width()},{"height",view->height()}});
                    }
                    workflowArtifacts_["curve_motion_paint_benchmark"]=QJsonObject{
                        {"duration_ms",fs::curveEdit::Motion::DurationMs},{"sections",90},{"points_per_section",513},
                        {"plan_ms",ready},{"views",views}};
                    finishWorkflow();
                });
            });
            return;
        }
        }
    }catch(const std::exception& e){finishWorkflow(QString::fromUtf8(e.what()));}
}
