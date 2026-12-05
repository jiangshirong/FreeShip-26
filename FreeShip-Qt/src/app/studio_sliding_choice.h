// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "studio_motion.h"
#include "studio_flow_layout.h"
#include "studio_theme.h"
#include "ui_language.h"
#include <QButtonGroup>
#include <QAbstractItemModel>
#include <QComboBox>
#include <QHBoxLayout>
#include <QPainter>
#include <QPointer>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <algorithm>
#include <functional>

class StudioSlidingChoice : public QWidget {
public:
    explicit StudioSlidingChoice(const QStringList& labels, QWidget* parent=nullptr, bool wrap=false)
        : QWidget(parent), slide_(this) {
        setStudioStyle(this,
            "QToolButton{color:#315d57;background:transparent;"
            "border:1px solid #d7e3dd;border-radius:5px;padding:5px 10px;}"
            "QToolButton:checked{color:#174d42;border-color:transparent;}"
            "QToolButton:hover,QToolButton:focus{border-color:#739f90;}"
            "QToolButton:disabled{color:#8d9994;}");
        setLayout(wrap?static_cast<QLayout*>(new StudioFlowLayout):new QHBoxLayout);
        layout()->setContentsMargins(0,0,0,0);
        layout()->setSpacing(6);
        setOptionCount(int(labels.size()));
        for(int i=0;i<count_;++i)bindUiText(option(i),"text",labels[i]);
        slide_.setDuration(studio_motion::TabMs);
        slide_.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&slide_,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){
            position_=value.toReal();
            update();
        });
        connect(&options_,&QButtonGroup::idToggled,this,[this](int index,bool selected){
            if(!selected)return;
            moveHighlight(index);
            if(onChanged)onChanged();
        });
    }

    QToolButton* option(int index) const { return static_cast<QToolButton*>(options_.button(index)); }
    void setOptionCount(int count) {
        if(count==count_)return;
        if(count<count_){
            slide_.stop();
            for(int i=count_;i>count;--i)delete option(i-1);
            position_=currentIndex();
        }
        for(int i=count_;i<count;++i){
            auto* button=new QToolButton(this);
            button->setCheckable(true);
            button->setFocusPolicy(Qt::StrongFocus);
            button->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
            options_.addButton(button,i);
            if(auto* row=qobject_cast<QHBoxLayout*>(layout()))row->addWidget(button,1);
            else layout()->addWidget(button);
        }
        count_=count;
        setFocusProxy(option(0));
        updateGeometry();
        update();
    }
    int currentIndex() const { return options_.checkedId(); }
    void setCurrentIndex(int index) {
        auto* target=option(index);
        if(index==currentIndex()||(!target&&index!=-1))return;
        const QSignalBlocker block(&options_);
        if(target)target->setChecked(true);
        else if(auto* selected=options_.checkedButton()){
            options_.setExclusive(false);
            selected->setChecked(false);
            options_.setExclusive(true);
        }
        moveHighlight(index);
    }

    std::function<void()> onChanged;

protected:
    void paintEvent(QPaintEvent*) override {
        if(position_<0)return;
        const int first=int(position_);
        const QRectF a=option(first)->geometry(),b=option(std::min(first+1,count_-1))->geometry();
        const qreal phase=position_-first;
        const QRectF highlight(a.topLeft()+(b.topLeft()-a.topLeft())*phase,
                               a.size()+(b.size()-a.size())*phase);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(studioColor(isEnabled()?0x82b3a3:0xc0d0c9));
        painter.setBrush(studioColor(isEnabled()?0xd5e9df:0xe6eee9));
        painter.drawRoundedRect(highlight.adjusted(.5,.5,-.5,-.5),5,5);
    }

private:
    void moveHighlight(int index) {
        slide_.stop();
        if(position_>=0&&index>=0&&position_!=index&&isVisible()&&studio_motion::enabled()){
            {
                const QSignalBlocker configure(&slide_);
                slide_.setStartValue(position_);
                slide_.setEndValue(qreal(index));
                slide_.setCurrentTime(0);
            }
            slide_.start();
        }else{
            position_=index;
            update();
        }
    }

    int count_=0;
    QButtonGroup options_;
    QVariantAnimation slide_;
    qreal position_=-1.;
};

// Keep the existing item model, IDs and signals for settings that used a combo.
class StudioOptionButtons final : public QComboBox {
public:
    explicit StudioOptionButtons(QWidget* parent=nullptr)
        : QComboBox(parent), buttons_(new StudioSlidingChoice({},this,true)) {
        auto* row=new QVBoxLayout(this);
        row->setContentsMargins(0,0,0,0);
        row->addWidget(buttons_);
        auto policy=QSizePolicy(QSizePolicy::Preferred,QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setProperty("studio_option_buttons",true);
        buttons_->onChanged=[this]{
            const int index=buttons_->currentIndex();
            const auto caption=itemText(index);
            const QPointer<StudioOptionButtons> self(this);
            setCurrentIndex(index);
            if(self)emit activated(index);
            if(self)emit textActivated(caption);
        };
        const auto refresh=[this]{syncItems();};
        connect(model(),&QAbstractItemModel::rowsInserted,this,refresh);
        connect(model(),&QAbstractItemModel::rowsRemoved,this,refresh);
        connect(model(),&QAbstractItemModel::modelReset,this,refresh);
        connect(model(),&QAbstractItemModel::dataChanged,this,refresh);
        connect(this,&QComboBox::currentIndexChanged,this,[this](int index){buttons_->setCurrentIndex(index);});
    }

    QToolButton* option(int index) const { return buttons_->option(index); }
    int heightForWidth(int width) const override {return buttons_->layout()->heightForWidth(width);}
    QSize sizeHint() const override {
        int width=std::max(0,count()-1)*buttons_->layout()->spacing();
        for(int i=0;i<count();++i)if(auto* button=option(i))width+=button->sizeHint().width();
        return {width,heightForWidth(width)};
    }
    QSize minimumSizeHint() const override {
        int width=0,height=0;
        for(int i=0;i<count();++i)if(auto* button=option(i)){
            const auto size=button->sizeHint();
            width=std::max(width,size.width());
            height=std::max(height,size.height());
        }
        return {width,height};
    }
    void showPopup() override {
        if(auto* button=option(currentIndex()))button->setFocus();
    }

protected:
    void paintEvent(QPaintEvent*) override {buttons_->setCurrentIndex(currentIndex());}
    void wheelEvent(QWheelEvent* event) override {event->ignore();}

private:
    void syncItems(){
        buttons_->setOptionCount(count());
        for(int i=0;i<count();++i){
            auto* button=option(i);
            button->setText(itemText(i));
            button->setToolTip(itemData(i,Qt::ToolTipRole).toString());
            button->setIcon(itemIcon(i));
            button->setIconSize(iconSize());
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            button->setEnabled(model()->flags(model()->index(i,modelColumn(),rootModelIndex())).testFlag(Qt::ItemIsEnabled));
        }
        setFocusProxy(option(0));
        buttons_->setCurrentIndex(currentIndex());
        updateGeometry();
    }

    StudioSlidingChoice* buttons_;
};
