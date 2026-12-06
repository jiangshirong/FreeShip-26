// SPDX-License-Identifier: GPL-2.0-or-later
#include "point_coordinate_popup.h"
#include "app/studio_theme.h"
#include "layer_panel.h"
#include "studio_numeric.h"
#include "render/hull_view.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QAbstractItemView>
#include <QApplication>
#include "studio_sliding_choice.h"
#include "studio_motion.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>
#include <utility>

namespace {
constexpr int creasePropertyRow=2;
constexpr int typingPauseMs=180;

QGridLayout* propertyGrid(QWidget* page){
    auto* grid=new QGridLayout(page);
    grid->setContentsMargins(0,0,0,0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(10);
    grid->setColumnStretch(2,1);
    return grid;
}

class CoordinateField final:public QDoubleSpinBox {
public:
    QLineEdit* editor()const{return lineEdit();}
    bool hasDraft()const{
        return !hasAcceptableInput()||valueFromText(lineEdit()->text())!=value();
    }
};
}
PointCoordinatePopup::PointCoordinatePopup(QWidget* parent):QFrame(parent),editTimer_(new QTimer(this)),
    positionMotion_(new QVariantAnimation(this)){
    editTimer_->setSingleShot(true);
    connect(editTimer_,&QTimer::timeout,this,&PointCoordinatePopup::applyEdit);
    positionMotion_->setDuration(studio_motion::StateMs);
    positionMotion_->setEasingCurve(QEasingCurve::OutCubic);
    connect(positionMotion_,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){
        if(positionMotion_->state()!=QAbstractAnimation::Running)return;
        move(value.toPoint());
        updatePlacementEvidence();
    });
    setObjectName("PointCoordinatePopup");setProperty("studio_content_role","point_coordinates");setProperty("studio_overlay",true);
    setStudioStyle(this,"QFrame#PointCoordinatePopup{background:#f8fbf8;border:1px solid #adc7bc;border-radius:8px;}"
                  "QFrame#PointCoordinatePopup QLabel{color:#24463d;border:0;background:transparent;}");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(12,10,12,10);layout->setSpacing(8);
    auto* heading=new QHBoxLayout;auto* icon=new QLabel;icon->setObjectName("MeshEntityIcon");setStudioIconPixmap(icon,"Point",{18,18});
    heading->addWidget(icon);heading_=new QLabel;heading->addWidget(heading_);heading->addStretch();layout->addLayout(heading);
    for(auto*& page:pages_){
        page=new QWidget;
        layout->addWidget(page);
    }
    showPage(Page::Coordinates);
    auto* form=new QFormLayout(pageWidget(Page::Coordinates));form->setContentsMargins(0,0,0,0);form->setHorizontalSpacing(10);form->setVerticalSpacing(6);
    for(int axis=0;axis<3;++axis){
        auto* field=new CoordinateField;fields_[axis]=field;field->setRange(-1e9,1e9);field->setDecimals(3);
        field->setKeyboardTracking(false);field->setProperty("point_popup_axis",axis);field->setSingleStep(.01);
        form->addRow(QString(QChar('X'+axis)),field);
        connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,axis,field]{
            if(loading_||page_!=Page::Coordinates||field->isHidden())return;
            changed_[axis]=true;
            editTimer_->start(0);
        });
        connect(field->editor(),&QLineEdit::textEdited,this,[this,axis,field]{
            changed_[axis]=field->hasAcceptableInput()&&field->hasDraft();
        });
        connect(field,&QDoubleSpinBox::editingFinished,this,[this]{
            if(!loading_&&hasPendingEdit())editTimer_->start(0);
        });
    }
    const auto addIconRow=[](QGridLayout* grid,int row,QLabel* title,QWidget* field,Qt::Alignment labelAlignment){
        auto* icon=new QLabel;
        icon->setObjectName("EntityPropertyIcon");
        icon->setFixedSize(16,16);
        grid->addWidget(icon,row,0,labelAlignment);
        title->setObjectName("EntityPropertyTitle");
        title->setBuddy(field);
        grid->addWidget(title,row,1,labelAlignment);
        grid->addWidget(field,row,2,Qt::AlignTop);
        return icon;
    };
    const auto addAttribute=[&](QGridLayout* grid,int row,const char* key,QWidget* field,
                                const char* iconKey,Qt::Alignment labelAlignment=Qt::AlignTop){
        auto* title=new QLabel;
        bindUiText(title,"text",QString::fromUtf8(key));
        auto* icon=addIconRow(grid,row,title,field,labelAlignment);
        setStudioIconPixmap(icon,iconKey,{16,16});
    };
    auto* attributes=propertyGrid(pageWidget(Page::PointProperties));
    name_=new QLineEdit;name_->setObjectName("PointName");type_=new StudioOptionButtons;
    addUiItems(type_,{"普通点","折痕点","尖点","角点"});
    connect(name_,&QLineEdit::textEdited,this,[this]{editTimer_->start(typingPauseMs);});
    connect(name_,&QLineEdit::editingFinished,this,[this]{
        if(editTimer_->isActive())editTimer_->start(0);
    });
    connect(type_,qOverload<int>(&QComboBox::activated),this,[this]{editTimer_->start(0);});
    addAttribute(attributes,0,"名称",name_,"PartName",Qt::AlignVCenter);
    addAttribute(attributes,1,"点类型",type_,"PointType",Qt::AlignVCenter);
    auto value=[](const char* object){auto* label=new QLabel;label->setObjectName(object);label->setTextFormat(Qt::PlainText);label->setWordWrap(true);label->setMaximumWidth(270);return label;};
    pointLayers_=value("PointLayers");
    addAttribute(attributes,2,"所属图层",pointLayers_,"Layers");
    auto* info=propertyGrid(pageWidget(Page::EntityProperties));
    entityLayers_=value("EntityLayers");
    addAttribute(info,0,"所属图层",entityLayers_,"Layers");
    for(auto* label:{pointLayers_,entityLayers_})label->setProperty("ui_user_text",true);
    countTitle_=new QLabel;
    countValue_=value("EntityCount");
    countIcon_=addIconRow(info,1,countTitle_,countValue_,Qt::AlignTop);
    creaseValue_=value("EdgeCrease");
    addAttribute(info,creasePropertyRow,"折痕",creaseValue_,"EdgeCrease");
    bindUiRefresh(this,[this]{refreshLayerNames();});
    configureStudioNumericForms(this);qApp->installEventFilter(this);hide();
}
void PointCoordinatePopup::showPage(Page page){
    page_=page;
    for(auto* widget:pages_)widget->setVisible(widget==pageWidget(page_));
}
void PointCoordinatePopup::fitContent(bool preserveEditor){
    layout()->activate();
    adjustSize();
    place(preserveEditor);
}
void PointCoordinatePopup::refreshProperties(const QString& name,int type){
    if(name_->text()!=name)name_->setText(name);
    type_->setCurrentIndex(type);
}
void PointCoordinatePopup::refreshLayerNames(){
    if(page_==Page::Coordinates)return;
    QStringList names;
    for(const auto& layer:layers_)names.append(layerDisplayName(layer));
    auto* label=page_==Page::PointProperties?pointLayers_:entityLayers_;
    label->setText(names.isEmpty()?QString::fromUtf8(uiText("无")):names.join('\n'));
}
void PointCoordinatePopup::present(fs::EntityId id,fs::Vec3 position,const QString& units,HullProjection projection,const QPoint& anchor,int clearance,bool focusField,bool properties,const QString& name,int type,QList<fs::Layer> layers){
    editTimer_->stop();
    setStudioIconPixmap(findChild<QLabel*>("MeshEntityIcon"),"Point",{18,18});
    showPage(properties?Page::PointProperties:Page::Coordinates);refreshProperties(name,type);
    layers_=std::move(layers);refreshLayerNames();
    bindUiText(heading_,"text",properties?QStringLiteral("控制点属性"):QStringLiteral("控制点"));
    clearance_=clearance;
    id_=id;original_=position;anchor_=anchor;loading_=true;
    unit_=modelingLengthUnit(units);
    const double values[]{position.x,position.y,position.z};
    for(int axis=0;axis<3;++axis){
        fields_[axis]->setRange(unit_.display(-1e9),unit_.display(1e9));
        fields_[axis]->setSingleStep(unit_.display(.01));
        fields_[axis]->setSuffix(unit_.suffix());
        fields_[axis]->setValue(unit_.display(values[axis]));
    }
    const int hidden=projection==HullProjection::Body?0:projection==HullProjection::Profile?1:projection==HullProjection::Plan?2:-1;
    auto* form=qobject_cast<QFormLayout*>(pageWidget(Page::Coordinates)->layout());
    for(int axis=0;axis<3;++axis)form->setRowVisible(fields_[axis],axis!=hidden);
    changed_.fill(false);loading_=false;setProperty("point_id",qulonglong(id));
    fitContent(false);show();raise();
    if(focusField&&!properties)for(auto* field:fields_)if(field->isVisible()){field->setFocus(Qt::OtherFocusReason);field->selectAll();break;}
}
void PointCoordinatePopup::presentEntity(bool edge,const QPoint& anchor,QList<fs::Layer> layers,int count,bool crease){
    editTimer_->stop();
    setStudioIconPixmap(findChild<QLabel*>("MeshEntityIcon"),edge?"Edge":"Face",{18,18});showPage(Page::EntityProperties);id_=0;anchor_=anchor;clearance_=84;
    bindUiText(heading_,"text",edge?QStringLiteral("边属性"):QStringLiteral("面属性"));
    layers_=std::move(layers);refreshLayerNames();
    bindUiText(countTitle_,"text",edge?QStringLiteral("相邻面数"):QStringLiteral("顶点数"));
    setStudioIconPixmap(countIcon_,edge?"AdjacentFaces":"FaceVertices",{16,16});
    countValue_->setText(QString::number(count));
    bindUiText(creaseValue_,"text",crease?QStringLiteral("是"):QStringLiteral("否"));
    auto* info=qobject_cast<QGridLayout*>(pageWidget(Page::EntityProperties)->layout());
    for(int column=0;column<info->columnCount();++column)
        info->itemAtPosition(creasePropertyRow,column)->widget()->setVisible(edge);
    fitContent(false);show();raise();
}
void PointCoordinatePopup::follow(fs::Vec3 position,const QPoint& anchor){
    if(position.x!=original_.x||position.y!=original_.y||position.z!=original_.z){
        original_=position;loading_=true;
        const double values[]{position.x,position.y,position.z};
        for(int axis=0;axis<3;++axis)fields_[axis]->setValue(unit_.display(values[axis]));
        changed_.fill(false);loading_=false;
    }
    if(anchor!=anchor_){anchor_=anchor;place();}
}
void PointCoordinatePopup::setEditingEnabled(bool enabled,bool movable,bool typeEditable){
    for(auto* field:fields_)field->setReadOnly(!(enabled&&movable));
    name_->setReadOnly(!enabled);type_->setEnabled(enabled&&typeEditable);
}
bool PointCoordinatePopup::hasPendingEdit()const{
    return editTimer_->isActive()||(page_==Page::Coordinates&&
        std::any_of(changed_.begin(),changed_.end(),[](bool changed){return changed;}));
}
void PointCoordinatePopup::applyEdit(){
    editTimer_->stop();
    if(page_==Page::PointProperties){
        if(onProperties&&!name_->isReadOnly())onProperties(id_,name_->text(),type_->currentIndex());
        return;
    }
    if(page_!=Page::Coordinates)return;
    auto next=original_;
    double* coordinates[]{&next.x,&next.y,&next.z};
    bool edited=false;
    {
        QScopedValueRollback loading(loading_,true);
        for(int axis=0;axis<3;++axis){
            auto* field=fields_[axis];
            if(!changed_[axis]||field->isHidden()||field->isReadOnly()||!field->hasAcceptableInput())continue;
            field->interpretText();
            *coordinates[axis]=unit_.model(field->value());
            edited=true;
        }
        changed_.fill(false);
    }
    if(edited&&onApply)onApply(id_,next);
}
void PointCoordinatePopup::place(bool preserveEditor){
    const auto available=parentWidget()->rect().adjusted(8,8,-8,-8);const int w=width(),h=height();
    const auto bounded=[&](QPoint at){
        return QPoint(std::clamp(at.x(),available.left(),std::max(available.left(),available.right()-w+1)),
                      std::clamp(at.y(),available.top(),std::max(available.top(),available.bottom()-h+1)));
    };
    const auto* focus=QApplication::focusWidget();
    if(preserveEditor&&isVisible()&&page_==Page::Coordinates&&focus&&pageWidget(page_)->isAncestorOf(focus)){
        const bool animating=positionMotion_->state()==QAbstractAnimation::Running;
        const QPoint origin=animating?positionMotion_->endValue().toPoint():pos();
        QPoint next=bounded(origin);
        // During text entry the editor is the mouse target. If the moving point
        // comes under it, clear the point by the shortest in-bounds move.
        const QRect point(anchor_-QPoint(8,8),QSize(17,17));
        if(QRect(next,size()).intersects(point)){
            const std::array candidates{QPoint(point.left()-w,next.y()),QPoint(point.right()+1,next.y()),
                                        QPoint(next.x(),point.top()-h),QPoint(next.x(),point.bottom()+1)};
            int bestDistance=std::numeric_limits<int>::max();
            for(auto candidate:candidates){
                candidate=bounded(candidate);
                const int distance=(candidate-origin).manhattanLength();
                if(!QRect(candidate,size()).intersects(point)&&distance<bestDistance){
                    next=candidate;
                    bestDistance=distance;
                }
            }
        }
        if(next!=origin){
            positionMotion_->stop();
            if(studio_motion::enabled()&&next!=pos()){
                positionMotion_->setCurrentTime(0);
                positionMotion_->setStartValue(pos());
                positionMotion_->setEndValue(next);
                positionMotion_->start();
            }else move(next);
        }
        updatePlacementEvidence();
        return;
    }
    positionMotion_->stop();
    const int gap=clearance_+4;const QRect keep(anchor_-QPoint(clearance_,clearance_),QSize(2*clearance_+1,2*clearance_+1));
    const QList<QPoint> candidates{anchor_+QPoint(gap,-h/2),anchor_+QPoint(-w-gap,-h/2),anchor_+QPoint(-w/2,gap),anchor_+QPoint(-w/2,-h-gap)};
    QPoint best;double bestScore=std::numeric_limits<double>::max();
    for(auto at:candidates){at=bounded(at);
        const QRect rectangle(at,size());const auto center=rectangle.center()-anchor_;
        const double score=(double(rectangle.intersected(keep).width())*rectangle.intersected(keep).height()*1e5)+center.manhattanLength();
        if(score<bestScore){bestScore=score;best=at;}
    }move(best);
    updatePlacementEvidence();
}
void PointCoordinatePopup::updatePlacementEvidence(){
    const QRect keep(anchor_-QPoint(clearance_,clearance_),QSize(2*clearance_+1,2*clearance_+1));
    setProperty("avoids_handles",!geometry().intersects(keep));
    setProperty("anchor",anchor_);
    setProperty("avoids_anchor",!geometry().intersects(QRect(anchor_-QPoint(8,8),QSize(17,17))));
}
bool PointCoordinatePopup::eventFilter(QObject* object,QEvent* event){
    if(object==this&&event->type()==QEvent::Hide)positionMotion_->stop();
    if(!isVisible())return QFrame::eventFilter(object,event);
    if(object==this&&event->type()==QEvent::LayoutRequest)
        QTimer::singleShot(0,this,[this]{if(isVisible())fitContent();});
    auto* widget=qobject_cast<QWidget*>(object);const bool inside=widget&&(widget==this||isAncestorOf(widget));
    if(QApplication::activePopupWidget())return QFrame::eventFilter(object,event);
    if(inside&&id_&&(event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress)){
        auto* key=static_cast<QKeyEvent*>(event);
        const bool undo=key->matches(QKeySequence::Undo);
        const bool redo=key->matches(QKeySequence::Redo)||
            (key->key()==Qt::Key_Z&&key->modifiers()==(Qt::ControlModifier|Qt::ShiftModifier));
        if(undo||redo){
            // An unfinished number can still be corrected between keystrokes.
            for(auto* spin:fields_){
                auto* field=static_cast<CoordinateField*>(spin);
                if(widget==field->editor()&&field->hasDraft()&&field->editor()->isUndoAvailable())
                    return QFrame::eventFilter(object,event);
            }
            key->accept();
            if(event->type()==QEvent::KeyPress){
                if(hasPendingEdit())applyEdit();
                if(onHistory)onHistory(redo);
            }
            return true;
        }
    }
    if(inside&&event->type()==QEvent::KeyPress){auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()==Qt::Key_Escape){
            if(page_==Page::Coordinates){
                editTimer_->stop();
                changed_.fill(false);
                QScopedValueRollback loading(loading_,true);
                for(auto* field:fields_)field->setValue(field->value());
                hide();
                if(onClose)onClose();
                return true;
            }
            if(hasPendingEdit())applyEdit();
            hide();if(onClose)onClose();return true;
        }
    }
    if(widget&&!inside){
        // The view owns point selection and Escape cancellation. Ordinary keys
        // (including axis shortcuts and modifiers) are not dismissal gestures.
        if(event->type()==QEvent::MouseButtonPress){
            if(hasPendingEdit())applyEdit();
            const auto* mouse=static_cast<QMouseEvent*>(event);
            const bool pointGesture=dynamic_cast<HullView*>(widget)&&mouse->button()==Qt::LeftButton&&!mouse->modifiers();
            if(!pointGesture||page_==Page::EntityProperties)hide();
        }else if(event->type()==QEvent::Wheel){if(hasPendingEdit())applyEdit();hide();}
    }
    if(event->type()==QEvent::ApplicationDeactivate){if(hasPendingEdit())applyEdit();hide();}
    if(object==parentWidget()&&event->type()==QEvent::Resize)hide();
    return QFrame::eventFilter(object,event);
}
