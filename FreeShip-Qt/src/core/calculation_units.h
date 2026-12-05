// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QSet>
#include <QJsonObject>
#include <QString>

namespace fs {
inline bool usesLegacyResistanceSolver(const QString& method,const QJsonObject& values){
    if(method=="oortmerssen")return values["ComboBox"].toInt()!=0||values["OortSolver"].toInt()!=0;
    if(method=="hollenbach")return values["HolSolver"].toInt()!=0;
    return method=="fung"&&values["FungSolver"].toInt()!=0;
}

inline QString calculationInputUnits(const QString& method,const QString& projectUnits){
    static const QSet<QString> metricInputs{"holtrop","ost","rbhs","mh","planing",
        "propeller1","propeller2","propeller3","propeller4","propeller5",
        "wind","maneuver","acceleration","addmass"};
    return metricInputs.contains(method)?QStringLiteral("metric"):projectUnits;
}
}
