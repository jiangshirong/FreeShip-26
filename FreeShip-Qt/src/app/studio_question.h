// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QDialog>

class QLabel;
class QHBoxLayout;
class QPushButton;

class StudioQuestion final : public QDialog {
public:
    StudioQuestion(const QString& title,const QString& message,QWidget* parent);
    QPushButton* addChoice(const QString& caption,int result=QDialog::Accepted);
    QPushButton* choice(int result) const;
    QString text() const;
    QPixmap iconPixmap() const;
protected:
    void showEvent(QShowEvent* event) override;
private:
    QLabel* body_;
    QLabel* icon_;
    QHBoxLayout* choices_;
};
