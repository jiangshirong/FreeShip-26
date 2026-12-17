// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "studio_motion.h"
#include "studio_numeric_pencil.h"
#include "app/studio_theme.h"
#include "ui_language.h"
#include <QEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QToolButton>
#include <QValidator>
#include <QVariantAnimation>
#include <algorithm>
#include <functional>
#include <optional>

class StudioAutomaticNumber final : public QWidget {
public:
    StudioAutomaticNumber(const QString& automaticLabel, const QString& fieldLabel, bool markManual = false) {
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        setStudioStyle(this,
            "QToolButton,QLineEdit{color:#315d57;background:transparent;"
            "border:1px solid #d7e3dd;border-radius:5px;padding:5px 10px;}"
            "QToolButton:focus,QLineEdit:focus{border-color:#739f90;}"
            "QToolButton:disabled,QLineEdit:disabled{color:#8d9994;}");
        automatic = new QToolButton;
        bindUiText(automatic, "text", automaticLabel);
        automatic->setCheckable(true);
        automatic->setChecked(true);
        automatic->setFocusPolicy(Qt::StrongFocus);
        value = new QLineEdit;
        bindUiText(value, "accessibleName", fieldLabel);
        value->setPlaceholderText(QStringLiteral("—"));
        value->setReadOnly(true);
        if (markManual) StudioNumericPencil::install(value);
        value->setMinimumWidth(64);
        value->installEventFilter(this);
        layout->addWidget(automatic);
        layout->addWidget(value, 1);
        slide_.setDuration(180);
        slide_.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&slide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& phase) {
            phase_ = phase.toReal();
            update();
        });
        connect(automatic, &QToolButton::clicked, this, [this] { setAutomatic(true); });
    }
    ~StudioAutomaticNumber() override { value->removeEventFilter(this); }
    QSize minimumSizeHint() const override {
        auto size = QWidget::minimumSizeHint();
        if (automatic && value)
            size.setHeight(std::max({size.height(), automatic->sizeHint().height(), value->sizeHint().height()}));
        return size;
    }

    QToolButton* automatic = nullptr;
    QLineEdit* value = nullptr;
    QString manualFallback;
    std::function<void()> modeChanged;

    bool isAutomatic() const { return value->isReadOnly(); }
    void setEstimate(const QString& estimate, const QString& automaticText = {}) {
        estimate_ = estimate;
        automaticText_ = automaticText.isNull() ? estimate : automaticText;
        if (isAutomatic()) {
            const QSignalBlocker blocker(value);
            value->setText(automaticText_);
        }
    }
    void setAutomatic(bool on) {
        automatic->setChecked(on);
        if (on == isAutomatic()) return;
        if (on) manualValue_ = value->text();
        QString initial = estimate_;
        int position = initial.size();
        if (initial.isEmpty() || (value->validator() &&
            value->validator()->validate(initial, position) != QValidator::Acceptable))
            initial = manualFallback;
        {
            const QSignalBlocker blocker(value);
            value->setText(on ? automaticText_ : manualValue_.value_or(initial));
        }
        // ReadOnlyChange must see the final text even when textChanged is blocked.
        value->setReadOnly(on);
        const qreal end = on ? 0. : 1.;
        slide_.stop();
        if (phase_ != end && isVisible() && studio_motion::enabled()) {
            slide_.setStartValue(phase_);
            slide_.setEndValue(end);
            slide_.start();
        } else {
            phase_ = end;
            update();
        }
        if (modeChanged) modeChanged();
    }

protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        if (object == value && isAutomatic()) {
            const bool press = event->type() == QEvent::MouseButtonPress &&
                static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton;
            const bool tab = event->type() == QEvent::FocusIn &&
                (static_cast<QFocusEvent*>(event)->reason() == Qt::TabFocusReason ||
                 static_cast<QFocusEvent*>(event)->reason() == Qt::BacktabFocusReason);
            if (press || tab) setAutomatic(false);
        }
        return QWidget::eventFilter(object, event);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF a = automatic->geometry(), b = value->geometry();
        const QRectF highlight(a.topLeft() + (b.topLeft() - a.topLeft()) * phase_,
                               a.size() + (b.size() - a.size()) * phase_);
        painter.setPen(studioColor(0x82b3a3));
        painter.setBrush(studioColor(0xd5e9df));
        painter.drawRoundedRect(highlight.adjusted(.5, .5, -.5, -.5), 5, 5);
    }

private:
    QVariantAnimation slide_;
    qreal phase_ = 0.;
    QString estimate_;
    QString automaticText_;
    std::optional<QString> manualValue_;
};
