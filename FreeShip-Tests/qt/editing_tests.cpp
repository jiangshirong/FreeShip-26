// M2 property controls and selection gestures, linked to the production widgets.
#include "core/model_snapshot.h"
#include "render/hull_view.h"
#include "app/project_dialog.h"
#include "app/point_coordinate_popup.h"
#include "app/preferences_store.h"
#include "app/section_dialog.h"
#include "app/layer_panel.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QEventLoop>
#include <QTimer>
#include <QTableWidget>
#include <QFocusEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QLabel>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <algorithm>
#include <cmath>
#include <stdexcept>

static std::shared_ptr<fs::ModelSnapshot> fixture() {
    auto m=std::make_shared<fs::ModelSnapshot>();
    m->documentId="cf2b168f-a3e7-4486-b667-40236769714a";m->revision=1;m->name="Independent editing fixture";
    m->units="metric";m->minimum={0,0,0};m->maximum={6,7,7};
    m->length=6.123456789;m->beam=14;m->draft=3.123456789;m->waterlineZ=m->draft;
    m->waterDensity=1.025;m->appendageCoefficient=1.0005;m->splitSectionLocation=2.25;
    m->useDefaultSplitSectionLocation=false;m->shadeUnderwater=false;
    m->points={{1,{2,3,4},false},{2,{6,1,0},false},{3,{0,7,2},false},
               {4,{1,0,7},true},{5,{5,6,6},false},{6,{3,5,1},false}};
    m->edges={{1,1,2,true},{2,2,3,false},{3,3,4,false},{4,4,1,false},{5,4,5,false},{6,5,3,false}};
    m->faces={{1,1,{1,2,3,4}},{2,2,{3,4,5}}};
    m->layers={{1,"Hull A",0x0000ff,true,false},{2,"Hidden",0x00ff00,false,false}};
    m->layers[0].thickness=12.123456789;m->layers[0].materialDensity=7.85;
    m->layers[0].useInHydrostatics=false;
    m->triangles={{1,{{m->points[0].position,m->points[1].position,m->points[2].position}}},
                  {1,{{m->points[0].position,m->points[2].position,m->points[3].position}}},
                  {2,{{m->points[2].position,m->points[3].position,m->points[4].position}}}};
    return m;
}
static void mouse(QWidget& widget,QEvent::Type type,QPointF p,Qt::MouseButton button,
                  Qt::MouseButtons buttons,Qt::KeyboardModifiers mods=Qt::NoModifier) {
    QMouseEvent event(type,p,p,button,buttons,mods);QApplication::sendEvent(&widget,&event);
}
static void click(QWidget& widget,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier) {
    mouse(widget,QEvent::MouseButtonPress,p,Qt::LeftButton,Qt::LeftButton,mods);
    mouse(widget,QEvent::MouseButtonRelease,p,Qt::LeftButton,Qt::NoButton,mods);
}
static void drag(QWidget& widget,QPointF from,QPointF to,Qt::KeyboardModifiers mods=Qt::NoModifier) {
    mouse(widget,QEvent::MouseButtonPress,from,Qt::LeftButton,Qt::LeftButton,mods);
    mouse(widget,QEvent::MouseMove,to,Qt::NoButton,Qt::LeftButton,mods);
    mouse(widget,QEvent::MouseButtonRelease,to,Qt::LeftButton,Qt::NoButton,mods);
}
static bool near(double a,double b){return std::abs(a-b)<1e-8;}
static bool near(QPointF a,QPointF b){return QLineF(a,b).length()<1e-7;}
static bool same(fs::Vec3 a,fs::Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
template<class T> static T* editor(QWidget* widget) {
    auto result=qobject_cast<T*>(widget);if(!result)throw std::runtime_error("Production field editor has unsupported type");return result;
}
static bool displayed(QDoubleSpinBox* spin,double expected) {
    return std::abs(spin->value()-expected)<=0.500001*std::pow(10.0,-spin->decimals())+1e-10*std::abs(expected);
}
static void pendingText(QDoubleSpinBox* spin,const QString& text) {
    auto line=spin->findChild<QLineEdit*>();if(!line)throw std::runtime_error("Numeric editor has no line editor");
    line->selectAll();QKeyEvent event(QEvent::KeyPress,Qt::Key_unknown,Qt::NoModifier,text);QApplication::sendEvent(line,&event);
}
int main(int argc,char**argv) {
    QApplication app(argc,argv);
    if(app.arguments().value(1)=="--modeling-length-unit") {
        int failures=0;
        auto check=[&](const char *name,bool ok){fprintf(stdout,"%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;};
        activatePreferences({{"metric_modeling_length","mm"}});
        {
            QWidget host;
            host.resize(600,400);
            host.show();
            PointCoordinatePopup popup(&host);
            constexpr double originalY=3.701218366623;
            popup.present(1,{2,originalY,4},"metric",HullProjection::Perspective,QPoint(300,200),12,false,false,{},0,{});
            const auto coord=[&](int axis)->QDoubleSpinBox*{
                for(auto* field:popup.findChildren<QDoubleSpinBox*>())
                    if(field->property("point_popup_axis").toInt()==axis)return field;
                return nullptr;
            };
            auto* x=coord(0);
            check("point-popup-mm-displays-metre-coordinate",x&&x->suffix()==" mm"&&x->value()==2000);
            fs::Vec3 edited{};
            popup.onApply=[&](fs::EntityId,fs::Vec3 position){edited=position;};
            if(x)x->setValue(2375.5);
            app.processEvents();
            check("point-popup-mm-submits-metres",near(edited.x,2.3755)&&edited.y==originalY&&edited.z==4);
            activatePreferences({});
            popup.present(1,{14,originalY,6},"metric",HullProjection::Perspective,QPoint(300,200),12,false,false,{},0,{});
            auto* y=coord(1);
            check("point-popup-m-shows-three-decimals",x&&y&&x->decimals()==3&&
                x->cleanText()==x->locale().toString(14.,'f',3)&&y->cleanText()==y->locale().toString(originalY,'f',3));
            activatePreferences({{"metric_modeling_length","mm"}});
            popup.present(1,{2,3,4},"imperial",HullProjection::Perspective,QPoint(300,200),12,false,false,{},0,{});
            check("point-popup-mm-preference-keeps-feet",x&&x->suffix()==" ft"&&x->value()==2);

            auto model=fixture();
            model->sections={fs::Section{1,0,.375}};
            SectionDialog sections;
            sections.setSnapshot(model);
            sections.setEditingEnabled(true);
            auto* table=sections.findChild<QTableWidget*>("SectionDefinitions");
            double submitted=0.;
            sections.onEdit=[&](const QString&,int,QJsonObject fields){submitted=fields["distance"].toDouble();return true;};
            check("section-editor-displays-millimetres",table&&table->horizontalHeaderItem(1)->text().endsWith("(mm)")&&
                table->item(0,1)&&table->item(0,1)->text().toDouble()==375);
            if(table&&table->item(0,1))table->item(0,1)->setData(Qt::EditRole,QStringLiteral("500.5"));
            check("section-editor-submits-metres",near(submitted,.5005));
        }
        return failures==0?0:1;
    }
    if(app.arguments().value(1)=="--point-transform") {
        int failures=0;
        auto check=[&](const char *name,bool ok){fprintf(stdout,"%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;};
        {
            HullView view;view.resize(660,460);view.setStudioAppearance(true);
            auto model=std::make_shared<fs::ModelSnapshot>();
            model->documentId="mirrored-preview-fixture";model->revision=1;model->bothSides=true;
            model->points={{1,{0,1,1},false},{2,{12,2,1},false},{3,{12,8,4},false},{4,{0,3,4},false}};
            model->edges={{1,1,2,false},{2,2,3,false},{3,3,4,false},{4,4,1,false}};
            model->faces={{1,1,{1,2,3,4}}};
            fs::Layer layer;layer.id=1;layer.symmetric=true;layer.visible=true;model->layers={layer};
            view.setSnapshot(model);view.setFillVisible(false);view.setGridVisible(false);view.setHydroVisible(false);
            const auto cubic=[](fs::Vec3 a,fs::Vec3 b){return fs::presentation::Cubic{a,a,b,b};};
            auto originA=model->points[0].position,originB=model->points[1].position;
            const auto farA=model->points[2].position,farB=model->points[3].position;
            const auto reflect=[](fs::Vec3 p){p.y=-p.y;return p;};
            for(const auto projection:{HullProjection::Plan,HullProjection::Body}){
                view.setProjection(projection);view.fit();view.finishPresentation();
                auto a=originA,b=originB;
                if(projection==HullProjection::Plan){a.y+=.8;b.y+=.8;}else {a.z+=.6;b.z+=.6;}
                const auto idle=view.grab().toImage();
                const auto pixel=[&](fs::Vec3 p){return view.project(p)*idle.devicePixelRatio();};
                const auto blank=pixel(reflect({6,9,5})).toPoint();
                const auto background=idle.pixelColor(qBound(0,blank.x(),idle.width()-1),qBound(0,blank.y(),idle.height()-1));
                auto frame=std::make_shared<DragShellFrame>();
                frame->edges.append({1,2,true,{},{},false,{cubic(originA,originB)},{cubic(a,b)}});
                frame->edges.append({3,4,true,{},{},true,{},{cubic(farA,farB)}});
                const auto originalMirror=QLineF(pixel(reflect(farA)),pixel(reflect(farB)));
                const auto currentMirror=QLineF(pixel(reflect(a)),pixel(reflect(b)));
                const auto band=[&](QLineF line){
                    const auto offset=QPointF(-line.dy(),line.dx())/line.length();
                    QVector<QPoint> samples;
                    for(int i=int(.18*line.length());i<.82*line.length();++i){
                        const auto at=line.pointAt(i/line.length());
                        for(int j=-1;j<=1;++j)samples.append((at+offset*j).toPoint());
                    }
                    return samples;
                };
                const auto ink=[&](const QImage& img,QLineF line,bool teal){
                    int marked=0,gaps=0;auto samples=band(line);
                    for(qsizetype i=0;i<samples.size();i+=3){
                        bool any=false;
                        for(qsizetype j=i;j<i+3;++j){
                            const auto color=img.pixelColor(samples[j]);
                            any|=teal?(color.green()-color.red()>25&&color.blue()-color.red()>15):color!=background;
                        }
                        if(any)++marked;else ++gaps;
                    }
                    return marked>2&&gaps>2;
                };
                const bool plan=projection==HullProjection::Plan;
                view.setDragSectionComparison({},frame);
                const auto drag=view.grab().toImage();
                check(plan?"plan-mouse-mirror-context-keeps-dash-gaps":"body-mouse-mirror-context-keeps-dash-gaps",
                      ink(idle,originalMirror,false)&&ink(drag,originalMirror,false)&&ink(drag,currentMirror,true));
                auto keyboard=std::make_shared<DragShellFrame>(*frame);
                keyboard->fullContext=false;
                view.setDragSectionComparison({},keyboard);
                const auto nudge=view.grab().toImage();
                view.setDragSectionComparison({});
                const auto released=view.grab().toImage();
                const auto distant=band(originalMirror);
                check(plan?"plan-keyboard-keeps-distant-dashes-pixel-identical":"body-keyboard-keeps-distant-dashes-pixel-identical",
                      ink(nudge,currentMirror,true)&&std::all_of(distant.cbegin(),distant.cend(),[&](QPoint p){
                          return idle.pixel(p)==nudge.pixel(p)&&nudge.pixel(p)==released.pixel(p);
                      }));
            }
        }
        // Use the production painter. An endpoint chord misses both arc crests by
        // many screen pixels; checking the crests rules out a merely changed image.
        {
            HullView view;view.resize(640,420);view.setProjection(HullProjection::Profile);
            auto hull=fixture();fs::AuxiliaryCurve curve;curve.id=9;curve.controls={1,2};
            curve.spline={{{1,2,1},{3,2,3},{5,2,1}},{true,false,true}};hull->controlCurves={curve};
            view.setSnapshot(hull);view.fit();view.finishPresentation();view.setGridVisible(false);view.setFillVisible(false);
            auto patch=[&](fs::Vec3 p){return view.grab(QRect(view.project(p).toPoint()-QPoint(7,7),QSize(15,15))).toImage();};
            auto differentAt=[&](fs::Vec3 p){auto overlay=view.dragSectionComparison();view.setDragSectionComparison({});auto off=patch(p);
                view.setDragSectionComparison(overlay);return patch(p)!=off;};
            fs::Section before;before.kind=2;before.paths={{{1,2,1},{5,2,1}}};before.splines={curve.spline};
            auto after=before;after.splines[0].points[1].z=4.;
            auto pairs=std::make_shared<QVector<DragSectionPair>>();pairs->append({before,after});view.setDragSectionComparison(pairs);
            check("section-comparison-follows-both-spline-crests-not-chord",differentAt({3,2,3})&&differentAt({3,2,4})&&!differentAt({3,2,1}));
            view.setDragSectionComparison(std::make_shared<QVector<DragSectionPair>>());
            QVector<fs::PointMove> moved;for(const auto id:{1,2}){auto p=hull->point(id)->position;auto q=p;q.z+=1.;moved.append({fs::EntityId(id),q});}
            view.setPendingPointMoves(moved);
            check("visible-control-curve-compares-original-and-moved-arc",differentAt({3,2,3})&&differentAt({3,2,4}));
            view.setDragSectionComparison({});check("released-preview-has-no-original-curve",!differentAt({3,2,3}));
        }
        {
            HullView view;view.resize(640,420);
            auto hull=fixture();hull->points[4].batchMovable=false;
            view.setSnapshot(hull);view.setPointNudgeStep(.025);view.setSelectedPoints({1});
            const auto original=hull->point(1)->position;
            int commits=0;QVector<fs::PointMove> pending;
            view.onPointsMoved=[&](auto moves){++commits;pending=moves;};
            const auto wait=[](int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();};
            const auto send=[&](QEvent::Type type,int key,bool repeat=false){
                QKeyEvent event(type,key,Qt::NoModifier,{},repeat);QApplication::sendEvent(&view,&event);
            };
            const auto down=[&](int key){send(QEvent::KeyPress,key);};
            const auto up=[&](int key){send(QEvent::KeyRelease,key);};
            const auto tap=[&](int key){down(key);up(key);};
            const auto moved=[&](fs::EntityId id,fs::Vec3 delta){
                const auto p=hull->point(id)->position;
                for(const auto& move:pending)if(move.id==id)
                    return near(move.position.x,p.x+delta.x)&&near(move.position.y,p.y+delta.y)&&near(move.position.z,p.z+delta.z);
                return false;
            };
            view.setProjection(HullProjection::Profile);tap(Qt::Key_Up);wait(220);
            check("nudge-profile-up-increases-z",commits==1&&pending.size()==1&&moved(1,{0,0,.025}));
            const auto* field=view.findChild<QDoubleSpinBox*>("NudgeStep");
            check("nudge-only-creates-inline-step-after-movement",field&&!field->parentWidget()->isHidden()&&
                  near(field->value(),.025)&&field->suffix()==" m");
            view.setProjection(HullProjection::Plan);
            down(Qt::Key_Right);wait(35);
            send(QEvent::KeyRelease,Qt::Key_Right,true);
            send(QEvent::KeyPress,Qt::Key_Right,true);
            wait(245);
            check("nudge-repeat-previews-until-release",commits==1&&view.displayedControlPoint(1)->x>original.x+.025);
            up(Qt::Key_Right);wait(220);
            check("nudge-repeat-commits-one-move",commits==2&&pending.size()==1&&pending[0].position.x>=original.x+.05);
            auto feet=std::make_shared<fs::ModelSnapshot>(*hull);
            feet->units="imperial";view.setSnapshot(feet);view.setSelectedPoints({1});
            view.setProjection(HullProjection::Plan);tap(Qt::Key_Down);wait(220);
            check("nudge-converts-physical-step-to-feet",commits==3&&pending.size()==1&&moved(1,{0,-.025/.3048,0})&&
                  field->suffix()==" ft");
            auto split=std::make_shared<fs::ModelSnapshot>(*hull);
            split->bothSides=false;split->useDefaultSplitSectionLocation=false;split->splitSectionLocation=100;
            view.setSnapshot(split);view.setSelectedPoints({1});view.setProjection(HullProjection::Body);
            tap(Qt::Key_Right);wait(220);
            check("nudge-split-body-follows-screen-direction",commits==4&&pending.size()==1&&moved(1,{0,-.025,0}));
            view.setSelectedPoints({4});tap(Qt::Key_Right);
            view.setSelectedPoints({1});down(Qt::Key_Right);down(Qt::Key_Escape);up(Qt::Key_Right);
            check("nudge-respects-lock-and-cancel",commits==4&&field->parentWidget()->isHidden());
            view.setSelectedPoints({1});view.setProjection(HullProjection::Perspective);
            const auto originalPixel=view.project(view.snapshot()->point(1)->position);
            tap(Qt::Key_Right);wait(220);
            const auto delta=pending.isEmpty()?QPointF{}:view.project(pending[0].position)-originalPixel;
            check("nudge-perspective-follows-camera-right",commits==5&&pending.size()==1&&
                  delta.x()>0&&std::abs(delta.y())<1e-8);
            view.setProjection(HullProjection::Profile);
            view.setSelectedPoints({1,2,4,5});
            tap(Qt::Key_Right);tap(Qt::Key_Up);tap(Qt::Key_Left);tap(Qt::Key_Right);wait(220);
            check("nudge-rapid-changes-count-every-tap-and-skip-pins",commits==6&&pending.size()==2&&
                  moved(1,{.025,0,.025})&&moved(2,{.025,0,.025})&&same(*view.displayedControlPoint(4),hull->point(4)->position));
            view.setSelectionKind(HullEntity::Edge);view.setSelectedEntities({1,2,3});
            down(Qt::Key_Right);down(Qt::Key_Up);up(Qt::Key_Up);up(Qt::Key_Right);wait(220);
            check("nudge-two-held-directions-sum-and-edges-share-vertices",commits==7&&pending.size()==3&&
                  moved(1,{.025,0,.025})&&moved(2,{.025,0,.025})&&moved(3,{.025,0,.025}));
            view.setSelectionKind(HullEntity::Face);view.setSelectedEntities({1,2});
            down(Qt::Key_Right);down(Qt::Key_Left);up(Qt::Key_Right);up(Qt::Key_Left);wait(220);
            check("nudge-opposing-keys-cancel-without-undo",commits==7&&field->parentWidget()->isHidden());
            down(Qt::Key_Right);down(Qt::Key_Down);up(Qt::Key_Right);up(Qt::Key_Down);
            const bool facePreview=near(view.displayedControlPoint(3)->z,hull->point(3)->position.z-.025);
            wait(220);
            check("nudge-faces-preview-and-move-only-unique-free-vertices",facePreview&&commits==8&&pending.size()==3&&
                  moved(1,{.025,0,-.025})&&moved(2,{.025,0,-.025})&&moved(3,{.025,0,-.025}));
            auto* step=view.findChild<QDoubleSpinBox*>("NudgeStep");
            double savedStep=0;
            view.onPointNudgeStepChanged=[&](double metres){savedStep=metres;};
            step->setValue(.125);tap(Qt::Key_Up);wait(220);
            check("nudge-inline-step-applies-to-following-input",near(savedStep,.125)&&commits==9&&moved(3,{0,0,.125}));
            view.setSelectionKind(HullEntity::Point);view.setSelectedPoints({1});view.setPointNudgeStep(.025);
            bool busy=false;
            view.canSubmitPointNudge=[&]{return !busy;};
            view.onPointsMoved=[&](auto moves){++commits;pending=moves;busy=true;view.setPendingPointMoves(moves);};
            tap(Qt::Key_Right);wait(220);
            const auto first=pending;
            tap(Qt::Key_Up);tap(Qt::Key_Left);wait(220);
            check("nudge-accepts-keys-while-previous-move-publishes",busy&&commits==10&&pending.size()==1&&moved(1,{.025,0,0}));
            auto confirmed=std::make_shared<fs::ModelSnapshot>(*view.snapshot());
            ++confirmed->revision;confirmed->points[0].position=first[0].position;
            view.setSnapshot(confirmed);busy=false;view.resumePointNudge();wait(35);
            check("nudge-busy-input-rebases-on-confirmed-geometry",commits==11&&pending.size()==1&&moved(1,{0,0,.025}));
        }
        {
            HullView view;view.resize(660,460);view.setProjection(HullProjection::Profile);
            view.setStudioAppearance(true);
            auto model=fixture();model->points[2].batchMovable=false;
            view.setSnapshot(model);view.setFillVisible(false);view.finishPresentation();
            view.setSelectedPoints({1,2,3,4});
            QVector<fs::PointMove> moves,preview;
            int commits=0;
            view.onPointsMoved=[&](auto changed){moves=changed;preview.clear();++commits;};
            view.onTransformPreview=[&](const auto& changed){preview=changed;};
            const fs::Vec3 pivot{4,2,2};
            const auto origin=view.project(pivot);
            const auto normal=[](QPointF v){return v/QLineF(QPointF{},v).length();};
            const auto x=normal(view.project({5,2,2})-origin),z=normal(view.project({4,2,3})-origin);
            const auto ringStart=origin+z*57, ringEnd=origin+x*57;
            const auto positionIs=[&](const auto& list,fs::EntityId id,fs::Vec3 p){
                for(const auto& at:list)if(at.id==id)
                    return near(at.position.x,p.x)&&near(at.position.y,p.y)&&near(at.position.z,p.z);
                return false;
            };
            view.setTransformTool(HullTransform::Rotate);
            const auto idleRing=view.grab().toImage();
            mouse(view,QEvent::MouseMove,ringStart,Qt::NoButton,Qt::NoButton);
            check("rotation-ring-hover-highlight",idleRing!=view.grab().toImage());
            mouse(view,QEvent::MouseButtonPress,ringStart,Qt::LeftButton,Qt::LeftButton);
            mouse(view,QEvent::MouseMove,ringEnd,Qt::NoButton,Qt::LeftButton);
            auto* xField=view.findChild<QDoubleSpinBox*>("TransformDeltaX");
            auto* yField=view.findChild<QDoubleSpinBox*>("TransformDeltaY");
            auto* zField=view.findChild<QDoubleSpinBox*>("TransformDeltaZ");
            const auto values=[&](fs::Vec3 p){
                return xField&&yField&&zField&&near(xField->value(),p.x)&&near(yField->value(),p.y)&&near(zField->value(),p.z);
            };
            auto* yUnit=view.findChild<QLabel*>("TransformUnitY");
            check("rotation-ring-shows-live-angle",values({0,90,0})&&yUnit&&yUnit->text()==QStringLiteral("°"));
            check("rotation-ring-previews-around-selection-without-moving-pins",commits==0&&preview.size()==2&&
                  positionIs(preview,1,{6,3,4})&&positionIs(preview,2,{2,1,0})&&
                  same(*view.displayedControlPoint(3),model->point(3)->position)&&same(*view.displayedControlPoint(4),model->point(4)->position));
            mouse(view,QEvent::MouseButtonRelease,ringEnd,Qt::LeftButton,Qt::NoButton);
            check("rotation-ring-release-submits-once",commits==1&&moves.size()==2&&positionIs(moves,1,{6,3,4})&&positionIs(moves,2,{2,1,0}));
            mouse(view,QEvent::MouseButtonPress,ringStart,Qt::LeftButton,Qt::LeftButton);
            mouse(view,QEvent::MouseMove,ringEnd,Qt::NoButton,Qt::LeftButton);
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(&view,&escape);
            mouse(view,QEvent::MouseButtonRelease,ringEnd,Qt::LeftButton,Qt::NoButton);
            check("rotation-escape-clears-preview-without-commit",commits==1&&preview.isEmpty()&&
                  same(*view.displayedControlPoint(1),model->point(1)->position));

            view.setSelectionKind(HullEntity::Edge);view.setSelectedEntities({1,2});
            view.setTransformTool(HullTransform::Scale);
            auto square=origin+x*59;
            drag(view,square,square+x*64);
            check("scale-square-affects-one-axis-of-shared-edge-vertices",commits==2&&moves.size()==2&&
                  positionIs(moves,1,{0,3,4})&&positionIs(moves,2,{8,1,0}));
            view.setSelectionKind(HullEntity::Face);view.setSelectedEntities({1});
            const auto diagonal=normal(x+z);
            drag(view,origin+diagonal*14,origin+diagonal*78);
            check("scale-center-ring-scales-face-on-all-axes",commits==3&&moves.size()==2&&
                  positionIs(moves,1,{0,4,6})&&positionIs(moves,2,{8,0,-2}));
            click(view,origin+diagonal*14);
            check("scale-ring-click-without-drag-does-not-commit",commits==3);
            view.setTransformTool(HullTransform::Move);
            drag(view,square,square+x*20);
            check("switching-back-to-move-restores-axis-drag",commits==4&&moves.size()==2&&
                  near(moves[0].position.x-model->point(moves[0].id)->position.x,20./QLineF(origin,view.project({5,2,2})).length()));
            auto key=[&](int k,QWidget* target=nullptr){
                QKeyEvent press(QEvent::KeyPress,k,Qt::NoModifier);QApplication::sendEvent(target?target:&view,&press);
            };
            view.selectDisplayMode("inspect_lines");
            check("line-inspection-keeps-face-selection-and-uses-edge-picker",
                  view.selectionKind()==HullEntity::Edge&&view.selectedEntities()==QSet<fs::EntityId>{1});
            key(Qt::Key_R);
            mouse(view,QEvent::MouseMove,ringEnd,Qt::NoButton,Qt::NoButton);
            check("R-selects-rotation-without-mouse-preview",!view.axisPointMove()&&preview.isEmpty()&&commits==4);
            mouse(view,QEvent::MouseButtonPress,ringStart,Qt::LeftButton,Qt::LeftButton);
            mouse(view,QEvent::MouseMove,ringEnd,Qt::NoButton,Qt::LeftButton);
            check("R-reproduces-ring-angle-in-line-inspection",values({0,90,0})&&
                  preview.size()==2&&positionIs(preview,1,{6,3,4}));
            key(Qt::Key_Escape);
            key(Qt::Key_R);
            const auto midship=view.project({2.25,0,0});
            const double quarter=std::acos(-1.)/2.;
            const auto markedArc=[&](double a){return midship+(z*std::cos(a)+x*std::sin(a))*57.;};
            const auto start=markedArc(.34),end=markedArc(.34+quarter);
            mouse(view,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            mouse(view,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
            check("second-R-rotates-about-custom-midship-and-keeps-protected-points",
                  values({0,90,0})&&preview.size()==2&&positionIs(preview,1,{6.25,3,.25})&&
                  positionIs(preview,2,{2.25,1,-3.75})&&commits==4);
            key(Qt::Key_Escape);
            check("midship-rotation-escape-discards-preview",preview.isEmpty()&&commits==4);
            view.selectDisplayMode("inspect_faces");
            key(Qt::Key_S);
            auto scaleStart=origin+diagonal*14;
            auto scaleEnd=origin+diagonal*78;
            mouse(view,QEvent::MouseMove,scaleEnd,Qt::NoButton,Qt::NoButton);
            check("S-selects-scale-without-mouse-preview",!view.axisPointMove()&&preview.isEmpty()&&commits==4);
            mouse(view,QEvent::MouseButtonPress,scaleStart,Qt::LeftButton,Qt::LeftButton);
            mouse(view,QEvent::MouseMove,scaleEnd,Qt::NoButton,Qt::LeftButton);
            check("scale-center-updates-all-three-deltas",
                  view.selectionKind()==HullEntity::Face&&commits==4&&values({100,100,100})&&
                  yUnit&&yUnit->text()=="%"&&preview.size()==2&&positionIs(preview,1,{0,4,6}));
            mouse(view,QEvent::MouseButtonRelease,scaleEnd,Qt::LeftButton,Qt::NoButton);
            check("scale-mouse-release-commits-all-vertices-once",commits==5&&moves.size()==2&&positionIs(moves,2,{8,0,-2}));
            view.setAttribute(Qt::WA_DontShowOnScreen);
            view.show();
            QApplication::setActiveWindow(&view);
            view.setFocus();
            app.processEvents();
            view.setTransformTool(HullTransform::Move);
            if(xField){
                xField->setFocus();
                pendingText(xField,"10");
            }
            check("numeric-entry-waits-for-complete-value",commits==5&&!view.axisPointMove());
            if(xField)key(Qt::Key_Return,xField);
            check("numeric-entry-applies-on-enter-once",commits==6&&moves.size()==2&&positionIs(moves,1,{2.01,3,4})&&values({0,0,0}));
            if(xField){pendingText(xField,"200");key(Qt::Key_Escape,xField);}
            check("numeric-escape-discards-unfinished-text",commits==6&&values({0,0,0}));
        }
        {
            HullView view;view.resize(660,460);view.setProjection(HullProjection::Profile);
            view.setStudioAppearance(true);view.setAttribute(Qt::WA_DontShowOnScreen);
            auto model=fixture();
            view.setSnapshot(model);view.setFillVisible(false);view.finishPresentation();
            view.setSelectedPoints({1});
            view.show();QApplication::setActiveWindow(&view);view.setFocus();app.processEvents();
            QVector<fs::PointMove> preview,committed;
            int commits=0,menus=0;
            view.onTransformPreview=[&](const auto& moves){preview=moves;};
            view.onPointsMoved=[&](auto moves){committed=std::move(moves);preview.clear();++commits;};
            view.onPopulateContextMenu=[&](QMenu&){++menus;};
            const auto key=[&](int k,QWidget* widget=nullptr){
                QKeyEvent event(QEvent::KeyPress,k,Qt::NoModifier);QApplication::sendEvent(widget?widget:&view,&event);
            };
            const auto context=[&](QWidget& widget,QPoint at){
                QContextMenuEvent event(QContextMenuEvent::Mouse,at,widget.mapToGlobal(at));
                QApplication::sendEvent(&widget,&event);
            };
            const auto rightClick=[&](QWidget& widget,bool contextOnPress){
                const auto at=widget.rect().center();
                mouse(widget,QEvent::MouseButtonPress,at,Qt::RightButton,Qt::RightButton);
                if(contextOnPress)context(widget,at);
                mouse(widget,QEvent::MouseButtonRelease,at,Qt::RightButton,Qt::NoButton);
                if(!contextOnPress)context(widget,at);
            };
            key(Qt::Key_G);
            const auto* panel=view.findChild<QWidget*>("TransformValueEditor");
            check("move-single-point-hides-delta-panel",!panel||!panel->isVisible());
            view.setSelectedPoints({1,4}); // The locked point remains selected without moving.
            auto* x=view.findChild<QDoubleSpinBox*>("TransformDeltaX");
            auto* y=view.findChild<QDoubleSpinBox*>("TransformDeltaY");
            auto* z=view.findChild<QDoubleSpinBox*>("TransformDeltaZ");
            const auto showsDeltas=[&](fs::Vec3 p){
                return x&&y&&z&&x->isVisible()&&y->isVisible()&&z->isVisible()&&
                    displayed(x,p.x)&&displayed(y,p.y)&&displayed(z,p.z);
            };
            const auto* unit=view.findChild<QLabel*>("TransformUnitX");
            check("delta-panel-reserves-unit-column-and-has-no-confirm",
                  showsDeltas({})&&unit&&unit->isVisible()&&unit->text()=="mm"&&unit->x()>x->geometry().right()&&
                  !x->parentWidget()->findChild<QToolButton*>()&&!x->parentWidget()->findChild<QComboBox*>()&&
                  x->y()<y->y()&&y->y()<z->y());
            const auto single=view.projectControlPoint(1);
            mouse(view,QEvent::MouseMove,single+QPointF(90,40),Qt::NoButton,Qt::NoButton);
            check("G-selects-move-without-mouse-preview",!view.axisPointMove()&&preview.isEmpty()&&commits==0&&showsDeltas({}));
            // A two-dimensional drag on the center ring moves both visible axes.
            const auto start=single+QPointF(0,-14),target=start+QPointF(-24,-16);
            mouse(view,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            mouse(view,QEvent::MouseMove,target,Qt::NoButton,Qt::NoButton);
            check("pressed-handle-ignores-unheld-motion",preview.isEmpty()&&showsDeltas({}));
            mouse(view,QEvent::MouseMove,target,Qt::NoButton,Qt::LeftButton);
            check("move-center-ring-updates-both-in-plane-axes",preview.size()==1&&
                  x&&z&&x->value()<0.&&z->value()>0.&&
                  near(view.displayedControlPoint(1)->y,3.)&&
                  near(view.displayedControlPoint(1)->x-2.,x->value()/1000.)&&
                  near(view.displayedControlPoint(1)->z-4.,z->value()/1000.));
            rightClick(view,false);
            check("G-right-click-cancels-without-release-menu",menus==0&&commits==0&&preview.isEmpty()&&showsDeltas({}));
            if(x&&y&&z){
                x->setFocus();pendingText(x,"250");y->setFocus();
                check("numeric-delta-applies-on-field-exit",commits==1&&committed.size()==1&&
                      same(committed.front().position,{2.25,3,4})&&showsDeltas({}));
                y->setFocus();pendingText(y,"500");key(Qt::Key_Return,y);
                check("move-delta-fields-commit-once",commits==2&&committed.size()==1&&
                      same(committed.front().position,{2,3.5,4})&&showsDeltas({}));
                view.setFocus();
            }
            drag(view,start,target);
            const auto first=committed.isEmpty()?fs::Vec3{}:committed.front().position;
            const fs::Vec3 retained{(first.x-2.)*1000.,0.,(first.z-4.)*1000.};
            check("move-release-keeps-both-axis-deltas",commits==3&&showsDeltas(retained)&&retained.x!=0.&&retained.z!=0.);
            if(x&&y){
                x->setFocus();key(Qt::Key_Return,x);y->setFocus();view.setFocus();
            }
            check("examining-retained-delta-does-not-submit-it",commits==3&&showsDeltas(retained));
            mouse(view,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            check("next-mouse-transform-starts-with-zero-deltas",view.axisPointMove()&&showsDeltas({}));
            rightClick(view,false);
            check("cancelling-next-transform-restores-retained-deltas",commits==3&&showsDeltas(retained));
            view.setSelectedPoints({1,2});
            const auto origin=view.project({4,2,2});
            const auto normal=[](QPointF v){return v/QLineF(QPointF{},v).length();};
            const auto dx=normal(view.project({5,2,2})-origin),dz=normal(view.project({4,2,3})-origin);
            for(const int tool:{Qt::Key_S,Qt::Key_R}){
                key(tool);
                const auto begin=origin+(tool==Qt::Key_S?dx*59.:dz*57.);
                const auto end=origin+dx*(tool==Qt::Key_S?91.:57.);
                mouse(view,QEvent::MouseButtonPress,begin,Qt::LeftButton,Qt::LeftButton);
                mouse(view,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
                const bool changed=!preview.isEmpty();
                rightClick(view,tool==Qt::Key_R);
                check(tool==Qt::Key_S?"S-right-click-cancels-without-menu":"R-right-click-cancels-without-menu",
                      changed&&menus==0&&commits==3&&preview.isEmpty()&&
                      same(*view.displayedControlPoint(1),model->point(1)->position));
            }
            rightClick(view,false);
            check("ordinary-right-click-still-opens-selection-menu-after-cancel",menus==1);
            for(auto* menu:view.findChildren<QMenu*>())menu->close();
        }
        HullView v;v.resize(780,520);v.setFillVisible(false);v.setProjection(HullProjection::Perspective);
        auto m=fixture();m->points[1].position={2.3,3.2,4.0};m->points[2].position={2.5,3.2,4.};
        m->points[5].position={2.05,3.01,4};m->edges[0].crease=false;v.setSnapshot(m);v.setSelectedPoints({1});v.finishPresentation();
        QVector<fs::PointMove> moves,preview;int commits=0;v.onPointsMoved=[&](auto p){moves=p;++commits;};v.onTransformPreview=[&](const auto &p){preview=p;};
        auto key=[&](int k){QKeyEvent e(QEvent::KeyPress,k,Qt::NoModifier);QApplication::sendEvent(&v,&e);};
        QKeyEvent moveKey(QEvent::KeyPress,Qt::Key_G,Qt::NoModifier);QApplication::sendEvent(&v,&moveKey);
        key(Qt::Key_Y);key(Qt::Key_2);
        check("G-selects-move-and-Y-allows-keyboard-distance",moveKey.isAccepted()&&preview.size()==1&&near(preview[0].position.y,3.002)&&commits==0);
        key(Qt::Key_Escape);
        auto input=[&]{for(int k:{Qt::Key_Y,Qt::Key_1,Qt::Key_0})key(k);};
        input();key(Qt::Key_O);QHash<fs::EntityId,fs::Vec3> shown;for(auto p:preview)shown[p.id]=p.position;
        check("unconnected-nearby-point-and-locked-point-stay",!shown.contains(6)&&!shown.contains(4));
        check("weights-decay-with-connected-distance",shown.contains(2)&&shown.contains(3)&&shown[2].y>3.2&&shown[2].y-3.2>shown[3].y-3.2&&shown[2].y-3.2<.01);
        QWheelEvent wheel({300,200},{300,200},{},{0,-720},Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(&v,&wheel);
        check("wheel-shrinks-radius",preview.size()==1);key(Qt::Key_Escape);check("escape-retracts-preview",preview.isEmpty()&&commits==0);
        input();key(Qt::Key_Return);check("metric-default-is-mm",moves.size()==1&&near(moves[0].position.y,3.01)&&commits==1);
        for(auto axis:{Qt::Key_X,Qt::Key_Z}){key(axis);key(Qt::Key_Minus);key(Qt::Key_5);key(Qt::Key_Return);
            const auto p=moves[0].position;check(axis==Qt::Key_X?"negative-longitudinal":"negative-vertical",near(p.x,axis==Qt::Key_X?1.995:2.)&&p.y==3&&near(p.z,axis==Qt::Key_Z?3.995:4.));}
        auto a=m->points[0].position,b=a;b.y+=.001;QPointF dir=v.project(b)-v.project(a);dir/=std::hypot(dir.x(),dir.y());auto tip=v.project(a)+dir*43;
        auto hover=[&](QPointF at){mouse(v,QEvent::MouseMove,at,Qt::NoButton,Qt::NoButton);};
        for(bool filled:{false,true}){
        v.setFillVisible(filled);
        if(filled){
            check("switch-to-filled-keeps-selection",v.selectedPoints()==QSet<fs::EntityId>{1});
            v.setSelectedPoints({});click(v,v.projectControlPoint(1));
            check("click-picks-point-on-filled-hull",v.selectedPoints()==QSet<fs::EntityId>{1});
        }
        for(int axis=0;axis<3;++axis){auto b=a;if(axis==0)b.x+=.001;else if(axis==1)b.y+=.001;else b.z+=.001;
            auto vec=v.project(b)-v.project(a);vec/=std::hypot(vec.x(),vec.y());auto o=v.project(a);
            const QRect patch((o+vec*72).toPoint()-QPoint(12,12),QSize(25,25));auto image=[&]{return v.grab(patch).toImage();};
            QEvent leave(QEvent::Leave);QApplication::sendEvent(&v,&leave);const auto idle=image();
            hover(o+vec*35);const auto hot=image();hover(o+vec*55);bool consistent=image()==hot;hover(o+vec*72);consistent&=image()==hot;
            QApplication::sendEvent(&v,&leave);check(filled?(axis==0?"filled-hover-X":axis==1?"filled-hover-Y":"filled-hover-Z"):(axis==0?"hover-X":axis==1?"hover-Y":"hover-Z"),hot!=idle && consistent && image()==idle);
        }
        const int previous=commits;drag(v,tip,tip+dir*19);check(filled?"filled-perspective-handle-drag":"direct-perspective-handle-drag",commits==previous+1&&moves[0].position.y>a.y&&moves[0].position.x==a.x&&moves[0].position.z==a.z);
        }
        int before=commits;v.setFillVisible(false);
        for(const auto projection:{HullProjection::Profile,HullProjection::Plan,HullProjection::Body}){
            v.setProjection(projection);v.fit();v.finishPresentation();v.setSelectedPoints({});
            auto origin=v.projectControlPoint(1);click(v,origin);
            bool direct=v.selectedPoints()==QSet<fs::EntityId>{1};
            for(int axis=1;axis<=3;++axis){
                if((projection==HullProjection::Body&&axis==1)||(projection==HullProjection::Profile&&axis==2)||(projection==HullProjection::Plan&&axis==3))continue;
                QPointF direction=axis==1?QPointF(1,0):axis==3||projection==HullProjection::Plan?QPointF(0,-1):QPointF(1,0);
                const auto start=origin+direction*40;const int previous=commits;drag(v,start,start+direction*18);
                const auto p=moves[0].position;direct &= commits==previous+1 && (axis==1?p.x>a.x:p.x==a.x) && (axis==2?p.y>a.y:p.y==a.y) && (axis==3?p.z>a.z:p.z==a.z);
            }
            check(projection==HullProjection::Profile?"select-drag-profile-XZ":projection==HullProjection::Plan?"select-drag-plan-XY":"select-drag-body-YZ",direct);
        }
        auto half=std::make_shared<fs::ModelSnapshot>(*m);half->bothSides=false;v.setSnapshot(half);v.fit();v.finishPresentation();v.setSelectedPoints({});
        const auto stern=v.projectControlPoint(1);click(v,stern);before=commits;drag(v,stern-QPointF(40,0),stern-QPointF(58,0));
        check("half-body-portward-arrow-increases-model-Y",commits==before+1&&moves[0].id==1&&moves[0].position.y>a.y&&moves[0].position.z==a.z);
        v.setSnapshot(m);v.setProjection(HullProjection::Perspective);v.setSelectedPoints({1});
        input();auto next=std::make_shared<fs::ModelSnapshot>(*m);next->revision++;v.setSnapshot(next);before=commits;key(Qt::Key_Return);check("new-revision-discards-preview",preview.isEmpty()&&commits==before);
        v.setSelectedPoints({1,4});input();key(Qt::Key_Return);
        check("mixed-lock-axis-moves-only-unlocked",commits==before+1&&moves.size()==1&&moves[0].id==1);
        auto mirror=fixture();mirror->bothSides=true;mirror->layers[0].symmetric=true;v.setSnapshot(mirror);v.setProjection(HullProjection::Plan);v.fit();v.finishPresentation();v.setSelectionKind(HullEntity::Edge);
        auto left=v.project({4,-2,2});click(v,left);check("pick-visible-mirrored-edge",v.selectedEntities()==QSet<fs::EntityId>{1});
        auto right=v.project({4,2,2});check("both-halves-resolve-to-one-edge",v.entityAt(right)==1 && v.entityAt(left)==1);
        // Normal placement is at X=0. Only the separate station view pins a chosen X.
        auto planes=fixture();planes->bothSides=true;
        fs::ReferenceMarker ref;ref.visible=true;ref.spline.points={{4,2,1},{4,2,4}};ref.spline.knuckles={true,true};planes->markers={ref};
        const fs::Section first{1,0,4,false,0,{1,0,0,-4},{{{4,0,0},{4,4,3}}},{}};
        const fs::Section second{1,1,5,false,0,{1,0,0,-5},{{{5,0,0},{5,4,3}}},{}};
        planes->sections={first,second};
        v.setSnapshot(planes);v.setProjection(HullProjection::Body);v.setSelectionKind(HullEntity::Point);v.setSelectedPoints({});v.fit();v.finishPresentation();v.setPointPlacement(true);
        QVector<fs::Vec3> placed;
        v.onPointCreationRequested=[&](fs::Vec3 p){placed.append(p);};
        click(v,v.rect().center());
        check("ordinary-body-placement-defaults-to-zero-without-station-field",
              placed.size()==1&&placed.last().x==0&&!v.findChild<QDoubleSpinBox*>("StationPlaneX"));
        placed.clear();
        v.setStationSnapshot(planes,&planes->sections[0]);
        const auto nearRef=v.project({4,2,2})+QPointF(4,0);click(v,nearRef);click(v,nearRef,Qt::ShiftModifier);
        check("station-snap-optional-and-keeps-x",placed.size()==2&&placed[0].x==4&&placed[1].x==4&&std::abs(placed[0].y-2)>.001&&near(placed[1].y,2)&&near(placed[1].z,2));
        v.setStationSnapshot(planes,&planes->sections[1]);
        click(v,v.project({5,2,2})+QPointF(4,0),Qt::ShiftModifier);
        check("no-snap-to-reference-at-another-station",placed.size()==3&&placed.last().x==5&&std::abs(placed.last().y-2)>.001);
        click(v,v.project({5,0,2})+QPointF(3,0),Qt::ShiftModifier);check("station-centerline-snap",placed.size()==4&&near(placed.last().y,0));
        v.setStationSnapshot({},nullptr);
        auto other=fixture();other->documentId="8dac5a3a-323d-4281-ac9a-fee97424c0f7";other->units="imperial";v.setSnapshot(other);v.setPointPlacement(true);
        click(v,v.rect().center());
        check("closing-station-view-clears-fixed-plane",placed.size()==5&&placed.last().x==0);
        {
            auto hull=fixture();hull->bothSides=true;hull->overlay.present=true;
            hull->sections={{1,0,0,false,0,{1,0,0,0},{},{}}};
            const QColor ink("#b521bd");
            HullView ordinary,station;
            for(auto* view:{&ordinary,&station}){
                view->resize(480,360);
                view->setProjection(HullProjection::Body);
                view->setStudioAppearance(true);
                view->setControlNetVisible(true);
                view->setGridVisible(false);
                view->setHydroVisible(false);
                view->setGraphicPreferences({{"regularpointcolor",int(ink.rgb()&0xffffff)}});
            }
            const auto countInk=[&](HullView& view){
                const auto image=view.grab().toImage();
                const auto center=(view.projectControlPoint(3)*image.devicePixelRatio()).toPoint();
                const auto patch=image.rect().intersected(QRect(center-QPoint(16,16),QSize(33,33)));
                int count=0;
                for(int y=patch.top();y<=patch.bottom();++y)for(int x=patch.left();x<=patch.right();++x)
                    if(image.pixelColor(x,y)==ink)++count;
                return count;
            };
            int small=0;
            for(int radius:{3,12}){
                auto sample=std::make_shared<fs::ModelSnapshot>(*hull);
                sample->revision=radius;sample->overlay.pointSize=radius;
                ordinary.setSnapshot(sample);station.setStationSnapshot(sample,&sample->sections.front());
                for(auto* view:{&ordinary,&station}){view->fit();view->finishPresentation();}
                const int full=countInk(ordinary),sliced=countInk(station);
                check(radius==3?"station-default-point-marker-matches-main-view":"station-custom-point-marker-matches-main-view",
                      full>10&&std::abs(full-sliced)<=std::max(4,full/8)&&(radius==3||sliced>4*small));
                if(radius==3)small=sliced;
                else check("station-large-marker-is-pickable-away-from-centre",
                           station.entityAt(station.projectControlPoint(3)+QPointF(10,0))==3);
            }
        }
        return failures?1:0;
    }
    if(app.arguments().value(1)=="--encoding-labels") {
        auto m=fixture();m->textEncoding="cp1252";
        ProjectDialog project(*m);LayerPanel layers;layers.setSnapshot(m);layers.setSelectedLayerId(1);
        for(auto* widget:{static_cast<QWidget*>(&project),static_cast<QWidget*>(&layers)})
            for(auto* label:widget->findChildren<QLabel*>())
                if(label->text().contains(m->textEncoding,Qt::CaseInsensitive))return 1;
        return 0;
    }
    if(argc!=3)return 3;
    const QString input=app.arguments()[1],out=app.arguments()[2];QDir().mkpath(out);
    QJsonArray cases;QJsonObject report;bool failed=false;
    auto check=[&](QString id,bool ok){cases.append(QJsonObject{{"id",id},{"status",ok?"pass":"fail"}});failed|=!ok;};
    try {
        auto actual=std::make_shared<fs::ModelSnapshot>(fs::ModelSnapshot::load(input));
        check("m2-reader-project-properties",std::isfinite(actual->waterDensity)&&actual->waterDensity>0&&actual->precision>=0&&actual->precision<=3);
        check("m2-reader-layer-properties",!actual->layers.isEmpty()&&actual->layers[0].thickness>=0&&actual->layers[0].materialDensity>=0);
        const HullProjection projections[]={HullProjection::Profile,HullProjection::Plan,HullProjection::Body};
        const QString names[]={"profile","plan","body"};
        for(int n=0;n<3;++n) {
            auto m=fixture();HullView view;view.resize(640,420);view.setSnapshot(m);view.setProjection(projections[n]);
            int selections=0,batches=0,legacy=0,rejections=0;QVector<fs::PointMove> submitted;
            view.onSelectionChanged=[&](QSet<fs::EntityId>){++selections;};
            view.onPointsMoved=[&](QVector<fs::PointMove> points){++batches;submitted=points;};
            view.onPointMoved=[&](fs::EntityId,fs::Vec3){++legacy;};
            view.onEditRejected=[&](QString){++rejections;};
            click(view,view.project(m->points[0].position));check(names[n]+"-single-selection",view.selectedPoints()==QSet<fs::EntityId>{1});
            click(view,view.project(m->points[1].position),Qt::ShiftModifier);
            check(names[n]+"-control-adds-selection",view.selectedPoints()==QSet<fs::EntityId>({1,2}));
            click(view,view.project(m->points[0].position),Qt::ShiftModifier);
            check(names[n]+"-shift-toggles-selection",view.selectedPoints()==QSet<fs::EntityId>{2});
            view.setSelectedPoints({1,2});const auto original1=m->points[0].position,original2=m->points[1].position;
            const auto start=view.project(original1);fs::Vec3 x=original1,y=original1;
            if(n==0){x.x+=1;y.z+=1;}if(n==1){x.x+=1;y.y+=1;}if(n==2){x.y+=1;y.z+=1;}
            const double sx=(view.project(x)-start).x(),sy=(view.project(y)-start).y();
            drag(view,start,start+QPointF(20,-15));
            check(names[n]+"-multi-drag-single-command",batches==1&&legacy==0&&submitted.size()==2);
            bool positions=submitted.size()==2;
            for(const auto& move:submitted) {
                const auto* source=m->point(move.id);if(!source||(move.id!=1&&move.id!=2)){positions=false;continue;}
                auto expected=source->position;
                if(n==0){expected.x+=20/sx;expected.z+=-15/sy;}
                if(n==1){expected.x+=20/sx;expected.y+=-15/sy;}
                if(n==2){expected.y+=20/sx;expected.z+=-15/sy;}
                positions&=near(move.position.x,expected.x)&&near(move.position.y,expected.y)&&near(move.position.z,expected.z);
                positions&=n==0?move.position.y==source->position.y:n==1?move.position.z==source->position.z:move.position.x==source->position.x;
            }
            check(names[n]+"-batch-delta-and-hidden-axes",positions);
            check(names[n]+"-batch-view-keeps-snapshot-immutable",same(m->points[0].position,original1)&&same(m->points[1].position,original2));
            view.setSelectedPoints({1,4});batches=0;rejections=0;
            drag(view,view.project(original1),view.project(original1)+QPointF(25,-20));
            check(names[n]+"-mixed-lock-drag-skips-locked-point",batches==1&&rejections==0&&submitted.size()==1&&
                  submitted[0].id==1&&view.selectedPoints()==QSet<fs::EntityId>({1,4}));
            auto related=std::make_shared<fs::ModelSnapshot>(*m);related->revision=2;related->points[1].batchMovable=false;
            view.setSnapshot(related);view.setSelectedPoints({1,2});batches=0;rejections=0;
            drag(view,view.project(original1),view.project(original1)+QPointF(25,-20));
            check(names[n]+"-mixed-drag-skips-constrained-point",batches==1&&rejections==0&&submitted.size()==1&&submitted[0].id==1);
            view.setSelectedPoints({2});batches=0;
            drag(view,view.project(original2),view.project(original2)+QPointF(25,-20));
            check(names[n]+"-related-point-single-edit-still-supported",batches==1&&submitted.size()==1&&submitted[0].id==2);
            view.setSnapshot(m);
            view.setSelectedPoints({1});batches=0;
            drag(view,{5,5},{635,415});
            check(names[n]+"-box-selects-visible-and-locked-points",view.selectedPoints()==QSet<fs::EntityId>({1,2,3,4,6}));
            check(names[n]+"-box-selection-does-not-edit",batches==0);
            view.setSelectedPoints({1});const auto p2=view.project(original2);
            drag(view,p2-QPointF(14,14),p2+QPointF(14,14),Qt::ShiftModifier);
            check(names[n]+"-control-box-appends",view.selectedPoints()==QSet<fs::EntityId>({1,2}));
            view.setSelectedPoints({1});const int notificationsBefore=selections;
            mouse(view,QEvent::MouseButtonPress,{5,5},Qt::LeftButton,Qt::LeftButton);
            mouse(view,QEvent::MouseMove,{635,415},Qt::NoButton,Qt::LeftButton);
            QFocusEvent focusOut(QEvent::FocusOut,Qt::OtherFocusReason);QApplication::sendEvent(&view,&focusOut);
            mouse(view,QEvent::MouseButtonRelease,{635,415},Qt::LeftButton,Qt::NoButton);
            check(names[n]+"-cancelled-box-keeps-selection",view.selectedPoints()==QSet<fs::EntityId>{1}&&selections==notificationsBefore);
            click(view,view.project(m->points[4].position));check(names[n]+"-hidden-point-not-pickable",!view.selectedPoints().contains(5));
            const int beforeSet=selections;view.setSelectedPoints({1,5,999});
            check(names[n]+"-selection-setter-filters-hidden-and-missing",view.selectedPoints()==QSet<fs::EntityId>{1}&&selections==beforeSet);
            view.setSelectedPoints({1,2});view.setEditingEnabled(false);batches=0;
            drag(view,view.project(original1),view.project(original1)+QPointF(20,20));
            check(names[n]+"-busy-selection-cannot-submit",batches==0);view.setEditingEnabled(true);
            auto hidden=std::make_shared<fs::ModelSnapshot>(*m);hidden->revision=2;hidden->layers[0].visible=false;
            view.setSelectedPoints({1,6});view.setSnapshot(hidden);
            check(names[n]+"-hidden-layer-removes-selection-keeps-orphan",view.selectedPoints()==QSet<fs::EntityId>{6});
            view.setSnapshot(m);view.panBy({37,21});view.zoomAt({220,160},1.4);
            auto units=std::make_shared<fs::ModelSnapshot>(*m);units->revision=3;units->units="imperial";
            for(auto& p:units->points){p.position.x/=0.3048;p.position.y/=0.3048;p.position.z/=0.3048;}
            units->maximum={6/0.3048,7/0.3048,7/0.3048};
            view.setSnapshot(units);HullView fitted;fitted.resize(640,420);fitted.setSnapshot(units);fitted.setProjection(projections[n]);
            check(names[n]+"-units-change-refits-camera",near(view.project(units->points[0].position),fitted.project(units->points[0].position)));
            view.image().save(out+"/"+names[n]+"-editing.png");
        }
        {
            auto topology=fixture();topology->points={{1,{0,0,0},false},{5,{2,0,0},false},{9,{2,2,0},false},{12,{0,2,0},false}};
            topology->edges={{4,1,5,true},{17,5,9,true},{23,9,12,true},{42,12,1,true}};
            topology->faces={{45,1,{1,5,9,12}}};topology->triangles.clear();
            HullView view;view.resize(640,420);view.setSnapshot(topology);view.setProjection(HullProjection::Plan);
            view.setSelectionKind(HullEntity::Edge);int notifications=0,moves=0;
            view.onEntitySelectionChanged=[&](HullEntity,QSet<fs::EntityId>){++notifications;};
            view.onPointsMoved=[&](QVector<fs::PointMove>){++moves;};
            const auto bottom=view.project({1,0,0}),right=view.project({2,1,0});
            check("edge-picking-sparse-id",view.entityAt(bottom)==4);
            click(view,bottom);click(view,right,Qt::ShiftModifier);
            check("edge-control-multiselect",view.selectedEntities()==QSet<fs::EntityId>({4,17})&&notifications==2&&moves==0);
            click(view,bottom,Qt::ShiftModifier);check("edge-toggle-selection",view.selectedEntities()==QSet<fs::EntityId>{17});
            view.setSelectionKind(HullEntity::Face);const auto center=view.project({1,1,0});
            check("face-picking-control-polygon",view.entityAt(center)==45);click(view,center);
            check("face-selection-does-not-move-points",view.selectedEntities()==QSet<fs::EntityId>{45}&&moves==0);
            auto hidden=std::make_shared<fs::ModelSnapshot>(*topology);hidden->revision=2;hidden->layers[0].visible=false;
            view.setSnapshot(hidden);check("hidden-face-prunes-selection",view.selectedEntities().isEmpty()&&view.entityAt(center)==0);
            view.setSnapshot(topology);view.setSelectionKind(HullEntity::Edge);view.setSelectedEntities({17});
            auto fresh=std::make_shared<fs::ModelSnapshot>(*topology);fresh->documentId="a5b50f32-e6a7-4970-919d-3e299de7a38c";
            view.setSnapshot(fresh);check("new-document-clears-edge-selection",view.selectedEntities().isEmpty());
        }
        {
            auto overlap=fixture();overlap->points.clear();overlap->edges.clear();overlap->faces.clear();overlap->triangles.clear();
            for(int side=0;side<2;++side) {
                const fs::EntityId base=100+side*10;
                overlap->points.append({base,{0,0,double(side)},false});overlap->points.append({base+1,{2,0,double(side)},false});
                overlap->edges.append({fs::EntityId(70+side),base,base+1,true});
            }
            HullView view;view.resize(640,420);view.setSnapshot(overlap);view.setProjection(HullProjection::Plan);view.setSelectionKind(HullEntity::Edge);
            check("overlapping-edges-pick-nearest-depth",view.entityAt(view.project({1,0,1}))==71);
            auto faces=fixture();faces->points.clear();faces->edges.clear();faces->faces.clear();faces->triangles.clear();
            const double yaw=-30*3.14159265358979323846/180,pitch=25*3.14159265358979323846/180;
            const fs::Vec3 right{std::cos(yaw),std::sin(yaw),0};
            const fs::Vec3 up{-std::sin(yaw)*std::sin(pitch),std::cos(yaw)*std::sin(pitch),std::cos(pitch)};
            const fs::Vec3 depth{std::sin(yaw)*std::cos(pitch),-std::cos(yaw)*std::cos(pitch),std::sin(pitch)};
            // Two parallel squares face the initial camera, far from the world
            // origin. The square closer to that camera must win, independent
            // of ID order and the GPU's normalized coordinate representation.
            for(int side=0;side<2;++side) {
                const double along=side?1.0:-1.0;QVector<fs::EntityId> ids;
                for(int i=0;i<4;++i) {
                    const double x=(i==1||i==2)?1:-1,y=i>=2?1:-1;
                    const auto id=fs::EntityId(200+side*10+i);ids.append(id);
                    faces->points.append({id,{10000+along*depth.x+x*right.x+y*up.x,
                        20000+along*depth.y+x*right.y+y*up.y,30000+along*depth.z+x*right.z+y*up.z},false});
                }
                faces->faces.append({fs::EntityId(80+side),1,ids});
            }
            view.setSnapshot(faces);view.setProjection(HullProjection::Perspective);view.setSelectionKind(HullEntity::Face);
            check("translated-perspective-faces-pick-nearest-depth",view.entityAt(view.project({10000,20000,30000}))==81);
        }
        auto m=fixture();
        {
            auto sample=*m;sample.sections={{1,0,2,false,0,{1,0,0,-2},{}}};
            QJsonObject definition{{"kind",1},{"index",0},{"plane",QJsonArray{1,0,0,-2}},
                {"paths",QJsonArray{QJsonArray{QJsonArray{2,0,0},QJsonArray{2,1,1}}}}};
            auto document=[&](QJsonArray entries){return QJsonDocument(QJsonObject{{"format","FreeShipSectionDisplay"},{"version",1},{"sections",entries}}).toJson();};
            sample.loadSectionDisplay(document({definition}));
            check("section-display-loads-world-points",sample.sections[0].paths[0][1].y==1&&sample.sections[0].paths[0][1].z==1);
            for(const QString mutation:{"plane","duplicate","missing","key","number","short"}){
                auto bad=definition;QJsonArray entries;
                if(mutation=="plane")bad["plane"]=QJsonArray{1,0,0,-3};
                if(mutation=="key")bad["kind"]=2;
                if(mutation=="number")bad["paths"]=QJsonArray{QJsonArray{QJsonArray{2,0,0},QJsonArray{"bad",1,1}}};
                if(mutation=="short")bad["paths"]=QJsonArray{QJsonArray{QJsonArray{2,0,0}}};
                if(mutation!="missing")entries.append(bad);if(mutation=="duplicate")entries.append(bad);
                bool rejected=false;try{sample.loadSectionDisplay(document(entries));}catch(const std::exception&){rejected=true;}
                check("section-display-rejects-"+mutation,rejected&&sample.sections[0].paths.size()==1&&sample.sections[0].paths[0][1].z==1);
            }
        }
        ProjectDialog untouched(*m);check("project-opening-does-not-round-model",untouched.changes().isEmpty()&&m->length==6.123456789);
        untouched.accept();check("project-unchanged-accept-keeps-empty-command",untouched.result()==QDialog::Accepted&&untouched.changes().isEmpty());
        ProjectDialog cancelled(*m);editor<QLineEdit>(cancelled.fieldEditor("name"))->setText("Cancelled change");cancelled.reject();
        check("project-cancel-keeps-model",cancelled.result()==QDialog::Rejected&&m->name=="Independent editing fixture");
        ProjectDialog units(*m);auto combo=editor<QComboBox>(units.fieldEditor("units"));
        const int imperial=combo->findData("imperial"),metric=combo->findData("metric");
        if(imperial<0||metric<0)throw std::runtime_error("Units editor lacks metric/imperial values");
        combo->setCurrentIndex(imperial);
        check("project-pure-units-command-has-no-rounded-overrides",units.changes().size()==1&&units.changes().value("units")=="imperial");
        const double densityFactor=1000*0.3048*0.3048*0.3048/0.45359237;
        check("project-units-display-length",displayed(editor<QDoubleSpinBox>(units.fieldEditor("length")),double(float(m->length/0.3048))));
        check("project-units-display-density",displayed(editor<QDoubleSpinBox>(units.fieldEditor("water_density")),double(float(m->waterDensity*densityFactor))));
        combo->setCurrentIndex(metric);check("project-unit-toggle-back-is-no-op",units.changes().isEmpty());
        editor<QDoubleSpinBox>(units.fieldEditor("length"))->setValue(8.5);
        editor<QLineEdit>(units.fieldEditor("name"))->setText("Changed project");units.accept();
        check("project-explicit-fields-one-draft",units.result()==QDialog::Accepted&&units.changes().size()==2&&units.changes()["length"].toDouble()==8.5&&units.changes()["name"]=="Changed project");
        const auto temperature=units.fieldEditor("water_temperature");
        check("project-unpersisted-temperature-not-editable",!temperature||!temperature->isEnabled()||(qobject_cast<QLineEdit*>(temperature)&&qobject_cast<QLineEdit*>(temperature)->isReadOnly()));
        auto historical=*m;historical.name=QString(5000,'A');historical.designer=QString(5000,'B');historical.comment="First\r\nSecond\r\n";
        ProjectDialog longText(historical);check("project-long-name-and-crlf-untouched",longText.changes().isEmpty());
        editor<QDoubleSpinBox>(longText.fieldEditor("water_density"))->setValue(1.1);
        check("project-unrelated-edit-does-not-rewrite-text",longText.changes().size()==1&&longText.changes().contains("water_density"));
        ProjectDialog typed(*m);pendingText(editor<QDoubleSpinBox>(typed.fieldEditor("length")),"9.25");
        auto buttons=typed.findChild<QDialogButtonBox*>();if(!buttons||!buttons->button(QDialogButtonBox::Ok))throw std::runtime_error("Project dialog lacks an OK button role");
        buttons->button(QDialogButtonBox::Ok)->click();
        check("project-ok-commits-pending-keyboard-text",typed.result()==QDialog::Accepted&&typed.changes()["length"].toDouble()==9.25);
        ProjectDialog typedUnits(*m);pendingText(editor<QDoubleSpinBox>(typedUnits.fieldEditor("length")),"9.25");
        auto typedCombo=editor<QComboBox>(typedUnits.fieldEditor("units"));typedCombo->setCurrentIndex(typedCombo->findData("imperial"));
        // An edited draft retains Double precision until the core receives it;
        // only untouched snapshot values preview the core's Single conversion.
        const double editedImperial=9.25/0.3048;
        check("project-unit-switch-keeps-pending-old-unit-input",typedUnits.changes().contains("units")&&typedUnits.changes().contains("length")&&displayed(editor<QDoubleSpinBox>(typedUnits.fieldEditor("length")),editedImperial));
        check("project-unit-switch-submits-unrounded-edited-draft",std::abs(typedUnits.changes()["length"].toDouble()-editedImperial)<1e-13);
        auto defaults=*m;defaults.useDefaultSplitSectionLocation=true;defaults.splitSectionLocation=9999;
        ProjectDialog split(defaults);editor<QCheckBox>(split.fieldEditor("use_default_split_section_location"))->setChecked(false);
        check("project-default-split-off-emits-current-midpoint",split.changes().contains("split_section_location")&&displayed(editor<QDoubleSpinBox>(split.fieldEditor("split_section_location")),m->length/2));

        LayerPanel panel;int requests=0;fs::EntityId target=0;QJsonObject changes;
        panel.onListCommand=[&](const QString& method,QJsonObject fields){
            if(method!="update_layer")return false;
            ++requests;target=fs::EntityId(fields["layer_id"].toDouble());changes=fields["changes"].toObject();return true;
        };
        panel.setSnapshot(m);panel.setSelectedLayerId(1);
        check("layer-opening-does-not-round-model",requests==0&&m->layers[0].thickness==12.123456789);
        editor<QDoubleSpinBox>(panel.fieldEditor("thickness"))->setValue(8.5);
        check("layer-change-automatically-submits-one-field",requests==1&&target==1&&changes.size()==1&&changes["thickness"].toDouble()==8.5);
        check("layer-preview-does-not-mutate-snapshot",m->layers[0].name=="Hull A"&&m->layers[0].thickness==12.123456789);
        auto updated=std::make_shared<fs::ModelSnapshot>(*m);updated->revision=2;updated->layers[0].thickness=8.5;
        panel.setSnapshot(updated);check("layer-refresh-keeps-committed-value-without-submit",requests==1&&editor<QDoubleSpinBox>(panel.fieldEditor("thickness"))->value()==8.5);
        panel.setSelectedLayerId(2);check("layer-selection-does-not-submit",requests==1&&panel.selectedLayerId()==2);
        panel.setEditingEnabled(false);editor<QDoubleSpinBox>(panel.fieldEditor("thickness"))->setValue(7.5);
        check("layer-busy-panel-cannot-submit",requests==1);
        LayerPanel hydro;hydro.setSnapshot(m);hydro.setSelectedLayerId(1);QJsonObject hydroChange;
        hydro.onListCommand=[&](const QString&,QJsonObject fields){hydroChange=fields["changes"].toObject();return true;};
        editor<QCheckBox>(hydro.fieldEditor("use_in_hydrostatics"))->setChecked(true);
        check("layer-hydro-displays-automatic-symmetry",editor<QCheckBox>(hydro.fieldEditor("symmetric"))->isChecked()&&hydroChange.value("use_in_hydrostatics").toBool()&&!hydroChange.contains("symmetric"));
        editor<QCheckBox>(hydro.fieldEditor("symmetric"))->setChecked(false);
        check("layer-explicit-symmetry-override-is-not-lost",hydroChange.contains("symmetric")&&!hydroChange.value("symmetric").toBool());
        LayerPanel typedLayer;typedLayer.setSnapshot(m);typedLayer.setSelectedLayerId(1);QJsonObject typedChange;
        typedLayer.onListCommand=[&](const QString&,QJsonObject fields){typedChange=fields["changes"].toObject();return true;};
        pendingText(editor<QDoubleSpinBox>(typedLayer.fieldEditor("thickness")),"4.75");typedLayer.setSelectedLayerId(2);
        check("layer-switch-commits-pending-keyboard-text-on-original-layer",typedChange["thickness"].toDouble()==4.75);
        cases.append(QJsonObject{{"id","real-native-mouse-keyboard-focus-and-dialog-presentation"},{"status","not_run"}});
        cases.append(QJsonObject{{"id","property-dialog-and-selection-visual-acceptance"},{"status","review"}});
        report["status"]=failed?"fail":"partial";
    }catch(const std::exception& error){report["status"]="error";report["error"]=error.what();}
    report["cases"]=cases;report["scope"]="Actual property and hull widgets, independent fixtures and synthetic Qt events; no desktop automation.";
    QFile file(out+"/report.json");file.open(QIODevice::WriteOnly);file.write(QJsonDocument(report).toJson());
    return report["status"]=="partial"?2:report["status"]=="fail"?1:3;
}
