// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "studio_motion.h"
#include "studio_theme.h"
#include <QAbstractSpinBox>
#include <QEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QStyleOptionFrame>
#include <QVariantAnimation>

// Opt in only where editable parameters sit alongside calculated values.
// The mark is decorative. It never participates in focus, hit testing or text.
class StudioNumericPencil final:public QWidget {
    QLineEdit* edit;
    QMargins original;
    QVariantAnimation motion;
    QPointF pose; // hover lift, focus stroke

    explicit StudioNumericPencil(QLineEdit* field):QWidget(field),edit(field),original(field->textMargins()){
        setObjectName("studio_numeric_pencil");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        edit->installEventFilter(this);
        motion.setEasingCurve(QEasingCurve::OutCubic);
        connect(&motion,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){
            pose=value.toPointF();update();
        });
        connect(edit,&QLineEdit::textChanged,this,[this]{layoutMark();});
        layoutMark();
    }
    void layoutMark(){
        const int size=edit->width()<94?14:16;
        const int inset=size+4;
        QStyleOptionFrame opt;
        opt.initFrom(edit);
        opt.lineWidth=edit->hasFrame()?edit->style()->pixelMetric(QStyle::PM_DefaultFrameWidth,&opt,edit):0;
        const auto contents=edit->style()->subElementRect(QStyle::SE_LineEditContents,&opt,edit);
        // Keep long values readable in narrow columns without widening the table.
        const bool showMark=!edit->isReadOnly()&&edit->isEnabled()&&
            contents.width()>=original.left()+original.right()+inset+6+edit->fontMetrics().horizontalAdvance(edit->text());
        auto margins=original;
        if(showMark)margins.setLeft(original.left()+inset);
        if(edit->textMargins()!=margins)edit->setTextMargins(margins);
        setGeometry(contents.left()+original.left()+1,(edit->height()-size)/2,size,size);
        setVisible(showMark);
    }
    bool eventFilter(QObject* target,QEvent* event)override{
        if(target!=edit)return false;
        switch(event->type()){
        case QEvent::Resize:case QEvent::FontChange:case QEvent::Show:case QEvent::StyleChange:
        case QEvent::ReadOnlyChange:case QEvent::EnabledChange:
            layoutMark();break;
        case QEvent::Enter:case QEvent::Leave:case QEvent::FocusIn:case QEvent::FocusOut:{
            const bool focus=edit->hasFocus();
            const QPointF next(!focus&&edit->underMouse()?1.:0.,focus?1.:0.);
            motion.stop();
            if(!studio_motion::enabled()||!isVisible()){pose=next;update();break;}
            motion.setDuration(210);motion.setStartValue(pose);motion.setEndValue(next);motion.start();
            break;
        }
        default:break;
        }
        return false;
    }
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        p.scale(width()/24.,height()/24.);
        const auto ink=studioColor(pose.isNull()?0x526f66:0x007e74);
        p.setPen(QPen(ink,1.75,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.save();
        p.translate(3+2*pose.y(),21);p.rotate(-10*pose.x()-6*pose.y());p.translate(-3,-21);
        QPainterPath pen;pen.moveTo(3,21);pen.lineTo(4.35,15.65);pen.lineTo(17.3,2.7);
        pen.quadTo(18.425,1.575,19.55,2.7);pen.lineTo(21.3,4.45);
        pen.quadTo(22.425,5.575,21.3,6.7);pen.lineTo(8.35,19.65);pen.closeSubpath();
        pen.moveTo(14.6,5.4);pen.lineTo(18.6,9.4);pen.moveTo(4.5,15.5);pen.lineTo(8.5,19.5);
        p.drawPath(pen);p.restore();
        if(pose.y()>0)p.drawLine(QPointF(10,21),QPointF(10+11*pose.y(),21));
    }
public:
    static constexpr int PreferredInset=20;
    static void install(QLineEdit* field){
        new StudioNumericPencil(field);
    }
    static void install(QAbstractSpinBox* box){
        if(auto* field=box->findChild<QLineEdit*>())install(field);
    }
    // A cell owns its grid lines. Cover the backing item's text when editing
    // without painting another frame or the platform's focus underline.
    static void installCell(QLineEdit* field){
        field->setFrame(false);
        setStudioStyle(field,"QLineEdit { background:palette(base); border:none; border-radius:0; padding:0; }");
        field->setTextMargins(4,0,3,0);
        install(field);
    }
    static void installCell(QAbstractSpinBox* box){
        box->setFrame(false);
        setStudioStyle(box,"QAbstractSpinBox { background:palette(base); border:none; border-radius:0; padding:0; }");
        if(auto* field=box->findChild<QLineEdit*>())installCell(field);
    }
};
