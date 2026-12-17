// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QJsonObject>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTimer;
class StudioMessage;
class StudioOptionButtons;

class WorkshopPage final : public QWidget {
public:
    WorkshopPage(StudioMessage* message, QWidget* parent);
    void setModelSource(const QString& name, const QString& path);
    void setActive(bool active);
    void refreshLanguage();
    bool flush();
private:
    void startRecord();
    void openRecord();
    void saveCopy();
    void exportWorkbook();
    void showRecord();
    void showStage();
    void recordInput();
    void updateActions();
    void feedback(const QString& text, bool warning = false);
    bool writeRecord(const QString& path, const QJsonObject& record, const QByteArray* expected);

    StudioMessage* message_;
    QLabel* identity_ = nullptr;
    QLabel* stageHint_ = nullptr;
    QTableWidget* stages_ = nullptr;
    QWidget* fields_ = nullptr;
    QLineEdit *drawingRevision_ = nullptr, *buildNumber_ = nullptr, *evidence_ = nullptr;
    QLineEdit *date_ = nullptr, *recorder_ = nullptr;
    QPlainTextEdit *observations_ = nullptr, *followup_ = nullptr;
    StudioOptionButtons* outcome_ = nullptr;
    QPushButton *new_ = nullptr, *open_ = nullptr, *retry_ = nullptr, *copy_ = nullptr, *export_ = nullptr;
    QTimer* autosave_ = nullptr;
    QString modelName_, modelPath_, recordPath_;
    QByteArray savedBytes_;
    QJsonObject record_;
    bool active_ = false, loading_ = false, dirty_ = false, saveBlocked_ = false;
};
