// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "modeling_length_unit.h"
#include "core/equipment_mount.h"
#include "studio_theme.h"
#include <QApplication>
#include <QLineEdit>
#include <QButtonGroup>
#include <QToolButton>
#include <QPainter>
#include <QStyleOptionToolButton>
#include <QGridLayout>
#include "ui_language.h"
#include <QDoubleSpinBox>
#include <QLabel>
#include <QKeyEvent>
#include <QPushButton>
#include <QFormLayout>
#include <QCheckBox>
#include <QShowEvent>
#include <functional>

// A single feature identifies a pick. Paired features identify the constraint.
class MountTile final: public QToolButton {
    using Mate=fs::mount::Mate;
    Mate shape;
    const bool pair;
    bool selected=false,defaults=false;
public:
    MountTile(Mate k,bool isMode,int side):shape(k),pair(isMode){
        setFixedSize(side,side);
        setCheckable(true);
        setFocusPolicy(Qt::StrongFocus);
        setStudioStyle(this,"QToolButton{background:transparent;border:1px solid #cbded6;border-radius:5px;}"
            "QToolButton:checked{background:#d7ebe2;border-color:#69a998;}"
            "QToolButton:hover,QToolButton:focus{border-color:#43877c;}");
    }
    void mark(Mate k,bool picked,bool active,bool useDefault){
        selected=picked;defaults=useDefault;shape=k;
        setChecked(active);
        setAccessibleDescription(selected?QStringLiteral("✓"):defaults?uiText("默认"):uiText("未选择"));
        update();
    }
protected:
    void paintEvent(QPaintEvent*)override{
        QStyleOptionToolButton opt;initStyleOption(&opt);
        opt.text.clear();opt.icon=QIcon();
        QPainter p(this);
        style()->drawComplexControl(QStyle::CC_ToolButton,&opt,&p,this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor ink=isEnabled()?QColor("#285f57"):QColor("#90a39d");
        const QColor soft=isEnabled()?QColor("#68a99a"):QColor("#b9c8c3");
        auto f=font();
        while(f.pointSizeF()>8&&QFontMetrics(f).horizontalAdvance(text())>width()-6)f.setPointSizeF(f.pointSizeF()-.5);
        p.setFont(f);p.setPen(ink);
        const int lines=QFontMetrics(f).horizontalAdvance(text())>width()-6?2:1;
        const int labelHeight=lines*QFontMetrics(f).height();
        p.drawText(rect().adjusted(2,height()-labelHeight-6,-2,-5),Qt::AlignCenter|Qt::TextWordWrap,text());
        p.save();
        p.translate(width()/2.,(height()-labelHeight)/2.+1);
        const double scale=qMin(width()*.5,(height()-labelHeight)*.68)/32.;
        p.scale(scale,scale);
        p.setPen(QPen(ink,2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        if(shape==Mate::Point){
            if(pair){
                p.drawLine(-8,0,8,0);p.drawPolyline(QPolygonF{{-3,-3},{0,0},{-3,3}});
                p.setBrush(soft);p.drawEllipse(QPoint(-11,0),4,4);
                p.setBrush(ink);p.drawEllipse(QPoint(11,0),4,4);
            }else{
                for(int i=0;i<4;++i){p.drawLine(8,0,14,0);p.rotate(90);}
                p.setBrush(ink);p.drawEllipse(QPoint(),4,4);
            }
        }else if(shape==Mate::Edge){
            auto edge=[&](int y,QColor color){
                p.setBrush(color);p.drawLine(-10,7+y,10,-7+y);
                p.drawEllipse(QPoint(-10,7+y),2,2);p.drawEllipse(QPoint(10,-7+y),2,2);
            };
            if(pair)edge(-5,soft);
            edge(pair?5:0,ink);
        }else if(shape==Mate::Face){
            QPolygonF plane{{-14,3},{-5,-6},{14,-3},{5,6}};
            if(pair){p.setBrush(soft);p.drawPolygon(plane.translated(0,6));}
            p.setBrush(QColor("#c2e5da"));p.drawPolygon(plane.translated(0,pair?-6:0));
        }else{
            p.rotate(-32);
            p.drawLine(-17,0,17,0);
            p.setBrush(Qt::NoBrush);
            if(pair)p.drawEllipse(QRectF(-12,-10,9,20));
            p.drawEllipse(QRectF(pair?3:-5,-10,10,20));
        }
        p.restore();
        if(pair)return;
        const QPoint at(width()-11,11);
        p.setPen(QPen(selected?ink:soft,1.5));
        if(defaults){
            f.setPixelSize(10);p.setFont(f);p.setPen(ink);
            p.drawText(rect().adjusted(3,3,-5,0),Qt::AlignRight|Qt::AlignTop,uiText("默认"));
        }else if(selected){
            p.setBrush(ink);p.drawEllipse(at,7,7);
            p.setPen(QPen(Qt::white,1.6));p.translate(at);
            p.drawPolyline(QPolygonF{{-4,0},{-1,3},{4,-3}});
        }else p.drawEllipse(at,5,5);
    }
};

// A picked feature is temporary. Never overwrite a linked type's datum.
class EquipmentMountPanel final: public QWidget {
    using V=fs::Vec3;
    using Pick=fs::mount::Pick;
    using Hit=fs::mount::Hit;
    using Mate=fs::mount::Mate;
    QButtonGroup* mode;
    QDoubleSpinBox* gap;
    QLabel* gapLabel;
    double gapMetres=0.;
    ModelingLengthUnit lengthUnit{"mm",1000.};
    bool reverse=false;
    MountTile *sourceButton,*targetButton;
    QPushButton* align;
    QLabel *notice;
    bool engaged=false;
    Pick picking=Pick::None;
    QString id;
    quint64 revision=0;
    QJsonObject part,stored;
    std::optional<Hit> source,target;
    std::optional<fs::mount::Placement> placement;
    fs::mount::MateOffset offset;
    fs::mount::MateHandles freedoms;
    Mate kind()const{return Mate(mode->checkedId());}
    Hit origin()const{
        if(source)return *source;
        auto up=fs::mount::axes(stored)[2];
        return {fs::arr::xyz(stored),kind()==Mate::Face?fs::mount::mul(up,-1):up};
    }
    QVector<fs::mount::MateOffset> undoOffsets,redoOffsets;
    void clearOffsets(){
        offset={};undoOffsets.clear();redoOffsets.clear();
        qApp->removeEventFilter(this);
    }
    // A pending placement has its own history even in a clean document.
    bool eventFilter(QObject* object,QEvent* event)override{
        if(event->type()!=QEvent::ShortcutOverride&&event->type()!=QEvent::KeyPress)return false;
        auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()!=Qt::Key_Z||!placement||!isVisible())return false;
        const bool redo=key->modifiers()==(Qt::ControlModifier|Qt::ShiftModifier);
        if(!redo&&key->modifiers()!=Qt::ControlModifier)return false;
        auto* w=qobject_cast<QWidget*>(object);
        if(!w||w->window()!=window()||qobject_cast<QLineEdit*>(w)||qobject_cast<QAbstractSpinBox*>(w))return false;
        auto& from=redo?redoOffsets:undoOffsets;
        if(from.isEmpty())return false;
        if(event->type()==QEvent::KeyPress){
            (redo?undoOffsets:redoOffsets).append(offset);
            offset=from.takeLast();
            refresh();
        }
        event->accept();return true;
    }
    void reset(){
        picking=Pick::None;source.reset();target.reset();placement.reset();clearOffsets();
        const QSignalBlocker a(gap);
        gapMetres=0.;gap->setValue(0);reverse=false;
    }
    void refresh(const fs::mount::MateOffset* draft=nullptr){
        namespace mt=fs::mount;
        if(!isVisible()||id.isEmpty())return;
        const auto k=kind();
        const bool edge=k==Mate::Edge,point=k==Mate::Point;
        const auto feature=point?mt::Feature::Vertex:edge?mt::Feature::Midpoint:k==Mate::Axis?mt::Feature::Axis:mt::Feature::Face;
        sourceButton->setText(point?uiText("选设备点"):edge?uiText("选设备边"):k==Mate::Axis?uiText("选设备端面"):uiText("选设备面"));
        targetButton->setText(point?uiText("选目标点"):edge?uiText("选目标边"):k==Mate::Axis?uiText("选目标端面"):uiText("选目标面"));
        sourceButton->mark(k,source.has_value(),picking==Pick::Origin,!source&&!edge);
        targetButton->mark(k,target.has_value(),picking==Pick::Target,false);
        targetButton->setEnabled(!edge||source.has_value());
        const auto local=origin();
        const auto at=fs::arr::world(part,local.point);
        QString text;
        if(picking!=Pick::None){
            text=point?uiText("单击顶点，Esc 取消。"):edge?uiText("单击边中点，Esc 取消。"):
                k==Mate::Axis?uiText("单击轴端面的中心，Esc 取消。"):uiText("单击面中心，Esc 取消。");
        }
        placement.reset();
        if(target&&picking==Pick::None){
            try{
                placement=mt::mate(part,k,local,*target,gapMetres,reverse);
                freedoms=mt::handlesFor(k,*target);
                (draft?*draft:offset).applyTo(*placement,local.point);
            }catch(const std::invalid_argument&){text=uiText("方向无法确定，请重新选择。");}
        }
        align->setEnabled(placement.has_value());
        notice->setText(text);
        notice->setVisible(!text.isEmpty());
        if(!engaged)return;
        const auto frame=mt::compose(mt::axes(part),mt::reflectedAxes(stored,part.value("mirror").toBool()));
        mt::Probe probe{id,picking,feature,at,placement?placement->destination:at,frame,{}};
        if(placement)probe.preview=placement->part;
        if(showProbe)showProbe(probe);
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(e->key()==Qt::Key_Escape&&picking!=Pick::None){picked(std::nullopt);e->accept();return;}
        QWidget::keyPressEvent(e);
    }
    void showEvent(QShowEvent* e)override{QWidget::showEvent(e);refresh();}
public:
    fs::mount::MateHandles handles()const{return freedoms;}
    ModelingLengthUnit displayUnit()const{return lengthUnit;}
    void adjust(int handle,double amount,bool finish){
        if(!placement||!freedoms.allows(handle))return;
        auto draft=offset;
        draft.adjust(freedoms,handle,amount);
        if(finish&&amount!=0){
            if(undoOffsets.isEmpty()&&redoOffsets.isEmpty())qApp->installEventFilter(this);
            undoOffsets.append(offset);redoOffsets.clear();offset=draft;
        }
        refresh(&draft);
    }
    std::function<void(const fs::mount::Probe&)> showProbe;
    std::function<void(const QJsonObject&)> apply;
    std::optional<V> reverseAnchor()const{
        if(kind()==Mate::Point||!source||!target||!placement||picking!=Pick::None)return {};
        return target->point;
    }
    bool reversed()const{return reverse;}
    void reverseDirection(bool on){reverse=on;refresh();}
    V targetNormal()const{
        if(!target||fs::mount::inner(target->normal,target->normal)<1e-20)return {};
        return fs::mount::mul(fs::mount::unitVector(target->normal),reverse?-1:1);
    }
    bool active()const{return engaged;}
    std::function<void()> begin;
    void stop(){
        const bool clearProbe=engaged;
        engaged=false;reset();
        if(clearProbe&&showProbe)showProbe({});
        refresh();
    }
    EquipmentMountPanel(){
        setObjectName("equipment_mount");
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        auto* box=new QVBoxLayout(this);box->setContentsMargins(8,10,8,8);
        box->setSpacing(8);
        const int side=qMax(80,fontMetrics().height()*4);
        const int span=2*side+6;
        setMinimumWidth(span+16);
        auto* grid=new QGridLayout;grid->setSpacing(6);
        grid->setRowMinimumHeight(2,32);
        box->addLayout(grid);
        mode=new QButtonGroup(this);mode->setObjectName("mount_mode");
        const QStringList labels{"点对齐","面贴合","边对齐","轴线对齐"};
        for(int i=0;i<labels.size();++i){
            auto* button=new MountTile(Mate(i),true,side);
            bindUiText(button,"text",labels[i]);
            mode->addButton(button,i);
            grid->addWidget(button,i/2,i%2);
        }
        mode->button(0)->setChecked(true);
        bindUiRefresh(this,[this]{
            gapLabel->setText(QString(uiText("间距 (mm)")).replace("mm",lengthUnit.symbol));
            refresh();
        });
        auto button=[this,grid,side](const char* key,Pick action){
            auto* b=new MountTile(Mate::Point,false,side);b->setObjectName(key);
            grid->addWidget(b,3,action==Pick::Origin?0:1);
            connect(b,&QToolButton::clicked,this,[this,action]{
                if(!engaged){engaged=true;if(begin)begin();}
                picking=picking==action?Pick::None:action;refresh();
            });return b;
        };
        sourceButton=button("mount_pick_origin",Pick::Origin);
        targetButton=button("mount_pick_target",Pick::Target);
        targetButton->setToolTip(uiText("可选船体、平台、舱壁或其他设备。"));
        auto* line=new QVBoxLayout;box->addLayout(line);
        gapLabel=new QLabel;line->addWidget(gapLabel);
        gap=new QDoubleSpinBox;gap->setObjectName("mount_gap");gap->setDecimals(3);
        gap->setRange(-1.e7,1.e7);gap->setSingleStep(1);gap->setKeyboardTracking(false);
        gap->setButtonSymbols(QAbstractSpinBox::NoButtons);
        gap->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);gap->setMinimumWidth(96);
        line->addWidget(gap);
        align=new QPushButton(uiText("应用"));align->setObjectName("mount_align");align->setAutoDefault(false);line->addWidget(align);
        notice=new QLabel;notice->setWordWrap(true);notice->setMinimumHeight(fontMetrics().lineSpacing()*2+4);
        notice->setObjectName("mount_message");
        box->addWidget(notice);box->addStretch();
        connect(mode,&QButtonGroup::idToggled,this,[this](int,bool on){if(on){reset();refresh();}});
        connect(gap,&QDoubleSpinBox::valueChanged,this,[this](double shown){gapMetres=lengthUnit.model(shown);refresh();});
        connect(align,&QPushButton::clicked,this,[this]{
            if(!placement||!apply)return;
            const auto next=placement->part;
            if(next==part){notice->setText(uiText("当前位置已对齐。"));notice->show();return;}
            apply(next);
        });
    }
    void setLengthUnit(ModelingLengthUnit unit){
        const QSignalBlocker block(gap);
        lengthUnit=unit;
        gapLabel->setText(QString(uiText("间距 (mm)")).replace("mm",unit.symbol));
        gap->setRange(unit.display(-1.e4),unit.display(1.e4));
        gap->setSingleStep(unit.display(.001));
        gap->setValue(unit.display(gapMetres));
    }
    void sync(const QString& next,const QJsonObject& p,const QJsonObject& frame,quint64 current){
        if(next!=id)stop();
        if(next!=id||part!=p||stored!=frame||revision!=current)reset();
        revision=current;
        id=next;part=p;stored=frame;refresh();
    }
    void picked(const std::optional<Hit>& hit){
        if(!isVisible()||picking==Pick::None)return;
        if(hit){
            clearOffsets();
            if(picking==Pick::Origin){source=hit;if(!target){picking=Pick::Target;refresh();return;}}
            else target=hit;
        }
        picking=Pick::None;refresh();
    }
};
