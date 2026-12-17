// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QWidget>
#include <array>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

class ManufacturingPackagePage final : public QWidget {
public:
    explicit ManufacturingPackagePage(QWidget* parent);
    void setSource(const QString& path, const QByteArray& sha, bool saved);
    void refreshLanguage();
private:
    struct File {
        QString path;
        QByteArray sha;
        QByteArray modelSha;
        QString revision;
        bool matches = false;
    };
    void chooseFile();
    void checkFiles();
    void openPackage();
    void issuePackage();
    void refresh();
    void showMessage(const QString& message);

    std::array<File,8> files_;
    QString modelPath_;
    QByteArray modelSha_;
    bool saved_ = false;
    bool diskMatches_ = true;
    QLineEdit* revision_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* attach_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* issue_ = nullptr;
};
