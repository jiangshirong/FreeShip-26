// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QCoreApplication>
#include <QJsonObject>
#include <QVariant>

// Model revisions, file I/O and worker requests still use the FBM units.
struct ModelingLengthUnit {
    QString symbol;
    double scale;

    double display(double stored) const { return stored * scale; }
    double model(double shown) const { return shown / scale; }
    QString suffix() const { return QStringLiteral(" ") + symbol; }
};

inline bool metricModelingInMillimetres(const QJsonObject& preferences) {
    return preferences.value(QStringLiteral("metric_modeling_length")).toString() == QStringLiteral("mm");
}

inline bool metricModelingInMillimetres() {
    return metricModelingInMillimetres(QCoreApplication::instance()->property("freeship.preferences").toJsonObject());
}

inline ModelingLengthUnit modelingLengthUnit(const QString& modelUnits) {
    if (modelUnits == QStringLiteral("imperial")) return {QStringLiteral("ft"), 1.};
    if (metricModelingInMillimetres()) return {QStringLiteral("mm"), 1000.};
    return {QStringLiteral("m"), 1.};
}

// Equipment and arrangement dimensions are stored in metres, even in an
// imperial FBM whose editable hull coordinates are stored in feet.
inline ModelingLengthUnit arrangementLengthUnit(const QString& modelUnits) {
    if(modelUnits=="imperial")return {QStringLiteral("ft"),1./.3048};
    return modelingLengthUnit(modelUnits);
}
