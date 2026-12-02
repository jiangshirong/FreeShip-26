// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QList>
#include <QStringList>

namespace fs::document {
struct FbmEncodingChoice {
    QString encoding;
    QStringList preview;
    bool available=false;
};
struct FbmEncodingAssessment {
    QList<FbmEncodingChoice> choices;
    QString identified;
    bool equivalent=false;
    bool declared=false;
};
FbmEncodingAssessment assessFbmEncoding(const QByteArray& bytes);
}
