// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/model_file_save.h"
#include <QDialog>
#include <functional>

class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class StudioMessage;

class FbmEncodingDialog final : public QDialog {
public:
    FbmEncodingDialog(const QString& path,QWidget* parent);
    QString encoding() const;
    QString automaticEncoding() const {return automaticEncoding_;}
    std::function<void()> onScanned;
    const fs::ModelFileVersion& version() const {return version_;}
private:
    void refreshText();
    void updatePreview();
    QListWidget* choices_;
    QPlainTextEdit* preview_;
    QPushButton* open_;
    StudioMessage* status_;
    const char* statusSource_="正在识别文字编码…";
    QString automaticEncoding_;
    bool scanning_=true;
    bool warning_=false;
    fs::ModelFileVersion version_;
};
