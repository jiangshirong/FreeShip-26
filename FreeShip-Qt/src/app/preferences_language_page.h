// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QJsonObject>
#include <QWidget>
#include <functional>

class QCheckBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QScrollArea;

class PreferencesLanguagePage final : public QWidget {
public:
    PreferencesLanguagePage(QJsonObject& draft, std::function<void()> commit, QWidget* parent);
    void refresh();
protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched,QEvent* event) override;
private:
    struct Tile {
        QString id, name, source;
        int regions;
        QPushButton* button;
        QLabel *subtitle, *check;
    };
    struct Target {
        QPushButton* button;
        QLabel *caption, *value;
    };
    void selectRegion(int region);
    void arrange();
    QJsonObject& draft_;
    std::function<void()> commit_;
    QList<Tile> tiles_;
    QList<Target> targets_;
    QList<QPushButton*> filters_;
    QWidget* targetRow_;
    QCheckBox* quick_;
    QScrollArea* listScroll_=nullptr;
    QGridLayout* grid_=nullptr;
    QString target_="ui_language";
    int region_=0,columns_=0;
};
