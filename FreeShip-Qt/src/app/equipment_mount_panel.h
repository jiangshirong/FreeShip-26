// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "modeling_length_unit.h"
#include "core/equipment_mount.h"
#include "studio_sliding_choice.h"
#include "ui_language.h"
#include <QDoubleSpinBox>
#include <QLabel>
#include <QKeyEvent>
#include <QPushButton>
#include <QFormLayout>
#include <QCheckBox>
#include <QHideEvent>
#include <QShowEvent>
#include <functional>

// A picked feature is temporary. Never overwrite a linked type's datum.
class EquipmentMountPanel final: public QWidget {
    using V=fs::Vec3;
    using Pick=fs::mount::Pick;
    using Hit=fs::mount::Hit;
    using Mate=fs::mount::Mate;
    StudioOptionButtons* mode;
    QDoubleSpinBox* gap;
    QLabel* gapLabel;
    double gapMetres=0.;
    ModelingLengthUnit lengthUnit{"mm",1000.};
    QCheckBox* reverse;
    QPushButton *sourceButton,*targetButton,*align;
    QLabel *notice;
    Pick picking=Pick::None;
    QString id;
    quint64 revision=0;
    QJsonObject part,stored;
    std::optional<Hit> source,target;
    std::optional<fs::mount::Placement> placement;
    Mate kind()const{return Mate(mode->currentIndex());}
    Hit origin()const{
        if(source)return *source;
        auto up=fs::mount::axes(stored)[2];
        return {fs::arr::xyz(stored),kind()==Mate::Face?fs::mount::mul(up,-1):up};
    }
    void reset(){
        picking=Pick::None;source.reset();target.reset();placement.reset();
        const QSignalBlocker a(gap),b(reverse);
        gapMetres=0.;gap->setValue(0);reverse->setChecked(false);
    }
    void refresh(){
        namespace mt=fs::mount;
        if(!isVisible()||id.isEmpty())return;
        const auto k=kind();
        const bool edge=k==Mate::Edge,point=k==Mate::Point;
        const auto feature=point?mt::Feature::Vertex:edge?mt::Feature::Midpoint:mt::Feature::Face;
        sourceButton->setText(point?uiText("选设备点"):edge?uiText("选设备边"):k==Mate::Axis?uiText("选设备端面"):uiText("选设备面"));
        targetButton->setText(point?uiText("选目标点"):edge?uiText("选目标边"):k==Mate::Axis?uiText("选目标端面"):uiText("选目标面"));
        sourceButton->setChecked(picking==Pick::Origin);
        targetButton->setChecked(picking==Pick::Target);
        targetButton->setEnabled(!edge||source.has_value());
        reverse->setVisible(!point);
        const auto local=origin();
        const auto at=fs::arr::world(part,local.point);
        QString text;
        if(picking!=Pick::None){
            text=point?uiText("单击顶点，Esc 取消。"):edge?uiText("单击边中点，Esc 取消。"):
                k==Mate::Axis?uiText("单击轴端面的中心，Esc 取消。"):uiText("单击面中心，Esc 取消。");
        }else if(edge&&!source)text=uiText("先选设备边，再选目标边。");
        else if(!target)text=source?uiText("已选设备特征，请选目标。"):
            stored.isEmpty()?uiText("默认使用底面中心，可直接选目标。"):uiText("默认使用已保存的安装基准，可直接选目标。");
        placement.reset();
        if(target&&picking==Pick::None){
            try{
                placement=mt::mate(part,k,local,*target,gapMetres,reverse->isChecked());
                text=uiText("预览中，应用后仅移动当前设备。");
            }catch(const std::invalid_argument&){text=uiText("方向无法确定，请重新选择。");}
        }
        align->setEnabled(placement.has_value());
        notice->setText(text);
        const auto frame=mt::compose(mt::axes(part),mt::reflectedAxes(stored,part.value("mirror").toBool()));
        mt::Probe probe{id,picking,feature,at,placement?placement->destination:at,frame,{}};
        if(placement)probe.preview=placement->part;
        if(showProbe)showProbe(probe);
    }
    void hideEvent(QHideEvent* e)override{
        reset();if(showProbe)showProbe({});QWidget::hideEvent(e);
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(e->key()==Qt::Key_Escape&&picking!=Pick::None){picked(std::nullopt);e->accept();return;}
        QWidget::keyPressEvent(e);
    }
    void showEvent(QShowEvent* e)override{QWidget::showEvent(e);refresh();}
public:
    std::function<void(const fs::mount::Probe&)> showProbe;
    std::function<void(const QJsonObject&)> apply;
    V targetNormal()const{
        if(!target||fs::mount::inner(target->normal,target->normal)<1e-20)return {};
        return fs::mount::mul(fs::mount::unitVector(target->normal),reverse->isChecked()?-1:1);
    }
    EquipmentMountPanel(){
        setObjectName("equipment_mount");hide();
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        auto* box=new QVBoxLayout(this);box->setContentsMargins(0,3,0,6);
        mode=new StudioOptionButtons;mode->setObjectName("mount_mode");
        addUiItems(mode,{"点对齐","面贴合","边对齐","轴线对齐"});
        bindUiRefresh(this,[this]{
            gapLabel->setText(QString(uiText("间距 (mm)")).replace("mm",lengthUnit.symbol));
            refresh();
        });
        mode->setCurrentIndex(0);box->addWidget(mode);
        auto* picks=new QHBoxLayout;box->addLayout(picks);
        auto button=[this,picks](const char* key,Pick action){
            auto* b=new QPushButton;b->setObjectName(key);
            b->setCheckable(true);b->setAutoDefault(false);picks->addWidget(b);
            connect(b,&QPushButton::clicked,this,[this,action]{
                picking=picking==action?Pick::None:action;refresh();
            });return b;
        };
        sourceButton=button("mount_pick_origin",Pick::Origin);
        targetButton=button("mount_pick_target",Pick::Target);
        targetButton->setToolTip(uiText("可选船体、平台、舱壁或其他设备。"));
        auto* line=new QHBoxLayout;box->addLayout(line);
        gapLabel=new QLabel;line->addWidget(gapLabel);
        gap=new QDoubleSpinBox;gap->setObjectName("mount_gap");gap->setDecimals(3);
        gap->setRange(-1.e7,1.e7);gap->setSingleStep(1);gap->setKeyboardTracking(false);
        gap->setButtonSymbols(QAbstractSpinBox::NoButtons);
        gap->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);gap->setMinimumWidth(96);
        gap->setToolTip(uiText("点沿两点连线，面沿目标法线，边沿垂直方向，轴沿目标轴。负值反向。"));
        line->addWidget(gap,1);
        reverse=new QCheckBox(uiText("反转方向"));reverse->setObjectName("mount_reverse");line->addWidget(reverse);
        align=new QPushButton(uiText("应用"));align->setObjectName("mount_align");align->setAutoDefault(false);line->addWidget(align);
        notice=new QLabel;notice->setWordWrap(true);notice->setMinimumHeight(fontMetrics().lineSpacing()*2+4);
        box->addWidget(notice);
        connect(mode,&QComboBox::currentIndexChanged,this,[this]{reset();refresh();});
        connect(reverse,&QCheckBox::toggled,this,[this]{refresh();});
        connect(gap,&QDoubleSpinBox::valueChanged,this,[this](double shown){gapMetres=lengthUnit.model(shown);refresh();});
        connect(align,&QPushButton::clicked,this,[this]{
            if(!placement||!apply)return;
            const auto next=placement->part;
            if(next==part){notice->setText(uiText("当前位置已对齐。"));return;}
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
        if(next!=id)hide();
        if(next!=id||part!=p||stored!=frame||revision!=current)reset();
        revision=current;
        id=next;part=p;stored=frame;refresh();
    }
    void picked(const std::optional<Hit>& hit){
        if(!isVisible()||picking==Pick::None)return;
        if(hit){
            if(picking==Pick::Origin){source=hit;if(!target){picking=Pick::Target;refresh();return;}}
            else target=hit;
        }
        picking=Pick::None;refresh();
    }
};
