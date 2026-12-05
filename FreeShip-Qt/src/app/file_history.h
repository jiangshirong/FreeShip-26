// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QHash>
#include <QStringList>
struct RecentFiles {
    QString last;
    QStringList paths;
    QString lastEncoding;
    QHash<QString,QString> encodings;
    QString encodingFor(const QString& path) const;
};
class FileHistory {
public:
    explicit FileHistory(QString filename);
    static QString defaultFilename();
    RecentFiles read()const;
    bool remember(const QString& filename,const QString& encoding={});
    bool stopRestore(const QString& failedFilename);
    QString filename()const{return filename_;}
private:
    bool change(const QString& filename,bool remember,const QString& encoding={});
    QString filename_;
};
