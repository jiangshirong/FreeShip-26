// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "general_design.h"
#include <QMetaType>
#include <QSet>
namespace fs::ga {
struct Surface {
    QString id;
    QVector<Vec3> vertices;
    bool edge=true;
};
struct Interior {
    std::shared_ptr<const Design> design;
    QVector<Surface> faces; // Original strips for installation and interference checks.
    QVector<Surface> displayFaces; // Shared by drawing, selection and object inspection.
    QHash<QString,Part> panels;
    QHash<QString,QString> kinds;
    QString document;
    quint64 revision=0;
};
using InteriorPtr=std::shared_ptr<const Interior>;
InteriorPtr previewDeck(const ModelSnapshot& m,const Design& source,const Part& plate);
InteriorPtr previewWall(const ModelSnapshot& m,const QJsonObject& general,const Design& source,Part wall,bool transverse);
struct ViewOptions {
    InteriorPtr scene;
    int mode=0;
    double cut=0;
    bool snap=true;
    QStringList ids;
};
// Maximum geometric deviation from the sampled deck, in metres.
inline constexpr double deckDisplayTolerance=.0005;
InteriorPtr interior(const ModelSnapshot& m,std::shared_ptr<const Design> d,
                     const std::atomic_bool& cancelled,bool display=true);
}
Q_DECLARE_METATYPE(fs::ga::ViewOptions)
