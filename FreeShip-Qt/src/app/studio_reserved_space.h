// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "studio_ui.h"
#include <QLabel>
#include <QScrollArea>

inline void retainStudioSpace(QWidget& widget) {
    auto policy=widget.sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    widget.setSizePolicy(policy);
}

// Give transient text a fixed viewport and keep longer messages readable by scrolling.
class StudioMessageSlot final : public QScrollArea {
public:
    explicit StudioMessageSlot(QLabel* message,int lines,int padding=0)
        :message_(message),lines_(lines),padding_(padding) {
        setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setWidget(message);
        message->setAutoFillBackground(false);
        viewport()->setAutoFillBackground(false);
        setFocusPolicy(Qt::NoFocus);
        message->setAlignment(Qt::AlignLeft|Qt::AlignTop);
        message->setWordWrap(true);
        if(message->text().isEmpty())message->hide();
        applyStudioScrollbars(this);
    }

    QSize sizeHint() const override {return {preferredWidth_,minimumSizeHint().height()};}
    QSize minimumSizeHint() const override {
        return {0,lines_*message_->fontMetrics().lineSpacing()+padding_};
    }
    void setLineCount(int lines) {
        if(lines_==lines)return;
        lines_=lines;
        updateGeometry();
    }
    void setPreferredWidth(int width) {
        if(preferredWidth_==width)return;
        preferredWidth_=width;
        updateGeometry();
    }

private:
    QLabel* message_;
    int lines_;
    int padding_;
    int preferredWidth_=0;
};
