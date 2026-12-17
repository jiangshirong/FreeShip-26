// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "app/studio_theme.h"
#include "studio_motion.h"
#include "studio_numeric_pencil.h"
#include "studio_reserved_space.h"
#include "ui_language.h"
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QStackedLayout>
#include <QStyleOptionSpinBox>
#include <QToolButton>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <cmath>
#include <functional>

class PdfRatioValue final : public QDoubleSpinBox {
public:
    PdfRatioValue() {
        // Reserve room for the allowed ratio in both mode pages. Measuring
        // only the current text would also resize the adjacent paper preview.
        setProperty("studio_numeric_fixed_width",true);
        setDecimals(3);
        setButtonSymbols(UpDownArrows);
        setSingleStep(1.);
        StudioNumericPencil::install(this);
        setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
    }
    QSize sizeHint() const override {
        auto size=QDoubleSpinBox::sizeHint();
        QStyleOptionSpinBox option;
        initStyleOption(&option);
        option.rect=QRect(0,0,256,size.height());
        const int chrome=option.rect.width()-style()->subControlRect(
            QStyle::CC_SpinBox,&option,QStyle::SC_SpinBoxEditField,this).width();
        size.setWidth(fontMetrics().horizontalAdvance(textFromValue(maximum()))+chrome+8+StudioNumericPencil::PreferredInset);
        return size;
    }
    QSize minimumSizeHint() const override {return sizeHint();}
protected:
    StepEnabled stepEnabled() const override {
        auto enabled=QDoubleSpinBox::stepEnabled();
        if(value()-singleStep()<minimum())enabled.setFlag(StepDownEnabled,false);
        if(value()+singleStep()>maximum())enabled.setFlag(StepUpEnabled,false);
        return enabled;
    }
    void wheelEvent(QWheelEvent* e) override{e->ignore();}
    QString textFromValue(double value) const override {
        auto loc=locale();loc.setNumberOptions(loc.numberOptions()|QLocale::OmitGroupSeparator);
        auto text=loc.toString(value,'f',decimals());
        const auto decimal=locale().decimalPoint();
        if(text.contains(decimal)){
            const auto zero=locale().zeroDigit();
            while(text.endsWith(zero))text.chop(zero.size());
            if(text.endsWith(decimal))text.chop(decimal.size());
        }
        return text;
    }
};


class PdfScaleInputs final : public QWidget {
public:
    static constexpr int maximum=10000;
    explicit PdfScaleInputs(const QString& prefix,int limit=maximum) {
        setObjectName("PdfScale");
        numerator.setObjectName(prefix+QStringLiteral("Numerator"));
        denominator.setObjectName(prefix+QStringLiteral("Denominator"));
        numerator.setAccessibleName(uiText("比例分子"));
        denominator.setAccessibleName(uiText("比例分母"));
        numerator.setRange(.001,limit);
        denominator.setRange(.001,limit);
        numerator.setValue(1);
        denominator.setValue(1);
        setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
        auto* group=new QHBoxLayout(this);
        group->setContentsMargins(0,0,0,0);
        group->setSpacing(6);
        bindUiText(&automatic_,"text","适合单页");
        automatic_.setObjectName("PdfFitSinglePage");
        automatic_.setCheckable(true);
        automatic_.setFocusPolicy(Qt::StrongFocus);
        group->addWidget(&automatic_);
        auto* values=new QWidget;
        group->addWidget(values,1);
        auto* stack=new QStackedLayout(values);
        stack->setContentsMargins(0,0,0,0);
        editable_=new QWidget;
        auto* row=new QHBoxLayout(editable_);
        row->setContentsMargins(0,0,0,0);
        row->addWidget(&numerator);
        row->addWidget(new QLabel(QStringLiteral(":")));
        row->addWidget(&denominator);
        computed_.setObjectName(prefix+QStringLiteral("ComputedRatio"));
        bindUiText(&computed_,"accessibleName","出图比例");
        computed_.setReadOnly(true);
        computed_.setPlaceholderText(QStringLiteral("—"));
        setStudioStyle(this,
            "QToolButton#PdfFitSinglePage,QLineEdit[readOnly=\"true\"]{color:#315d57;background:transparent;"
            "border:1px solid #d7e3dd;border-radius:5px;padding:5px 10px;}"
            "QToolButton#PdfFitSinglePage:focus,QLineEdit[readOnly=\"true\"]:focus{border-color:#739f90;}");
        retainStudioSpace(*editable_);
        retainStudioSpace(computed_);
        stack->addWidget(editable_);
        stack->addWidget(&computed_);
        pages_=stack;
        slide_.setDuration(studio_motion::TabMs);
        slide_.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&slide_,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){
            highlight_=value.toReal();
            update();
        });
        connect(&automatic_,&QToolButton::clicked,this,[this]{setFitSinglePage(true);});
        computed_.installEventFilter(this);
    }
    ~PdfScaleInputs() override {computed_.removeEventFilter(this);}
    QSize sizeHint() const override {
        const auto button=automatic_.sizeHint();
        const auto fields=editable_->sizeHint();
        return {button.width()+layout()->spacing()+fields.width(),qMax(button.height(),fields.height())};
    }
    QSize minimumSizeHint() const override {return sizeHint();}
    void showFitRatio(double divisor) {
        auto loc=locale();loc.setNumberOptions(loc.numberOptions()|QLocale::OmitGroupSeparator);
        computed_.setText(std::isfinite(divisor)&&divisor>0?
            QStringLiteral("%1 : %2").arg(loc.toString(1),loc.toString(divisor,'f',3)):QString());
    }
    bool fitsSinglePage() const {return pages_->currentIndex()==1;}
    void setFitSinglePage(bool fit) {
        automatic_.setChecked(fit);
        if(fit==fitsSinglePage())return;
        pages_->setCurrentIndex(fit?1:0);
        const qreal target=fit?0.:1.;
        slide_.stop();
        if(isVisible()&&studio_motion::enabled()){
            slide_.setStartValue(highlight_);
            slide_.setEndValue(target);
            slide_.start();
        }else{
            highlight_=target;
            update();
        }
        if(onFitChanged)onFitChanged();
    }

    std::function<void()> onFitChanged;
    PdfRatioValue numerator,denominator;
protected:
    bool eventFilter(QObject* object,QEvent* event) override {
        if(object==&computed_){
            const bool click=event->type()==QEvent::MouseButtonPress&&
                static_cast<QMouseEvent*>(event)->button()==Qt::LeftButton;
            bool tab=false;
            if(event->type()==QEvent::FocusIn){
                const auto reason=static_cast<QFocusEvent*>(event)->reason();
                tab=reason==Qt::TabFocusReason||reason==Qt::BacktabFocusReason;
            }
            if((click||tab)&&fitsSinglePage()){
                setFitSinglePage(false);
                denominator.setFocus(click?Qt::MouseFocusReason:Qt::TabFocusReason);
                denominator.selectAll();
                return click;
            }
        }
        return QWidget::eventFilter(object,event);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF a=automatic_.geometry(), b=pages_->parentWidget()->geometry();
        const QRectF highlight(a.topLeft()+(b.topLeft()-a.topLeft())*highlight_,
                               a.size()+(b.size()-a.size())*highlight_);
        painter.setPen(studioColor(0x82b3a3));
        painter.setBrush(studioColor(0xd5e9df));
        painter.drawRoundedRect(highlight.adjusted(.5,.5,-.5,-.5),5,5);
    }
private:
    QToolButton automatic_;
    QWidget* editable_;
    QLineEdit computed_;
    QStackedLayout* pages_;
    QVariantAnimation slide_;
    qreal highlight_=1.;
};
