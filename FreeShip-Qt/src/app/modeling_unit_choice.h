// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "modeling_length_unit.h"
#include "ui_language.h"
#include <QComboBox>

inline QString modelingUnitChoice(const QString& modelUnits) {
    return modelUnits=="metric"&&metricModelingInMillimetres()?QStringLiteral("metric-mm"):modelUnits;
}

inline ModelingLengthUnit modelingLengthForChoice(const QString& choice) {
    if(choice=="metric-mm")return {QStringLiteral("mm"),1000.};
    if(choice=="imperial")return {QStringLiteral("ft"),1.};
    return {QStringLiteral("m"),1.};
}

inline void fillModelingUnitChoices(QComboBox* combo,const QString& modelUnits) {
    addUiItem(combo,QStringLiteral("length-unit-choice\x04米"),"metric");
    addUiItem(combo,QStringLiteral("length-unit-choice\x04毫米"),"metric-mm");
    addUiItem(combo,QStringLiteral("length-unit-choice\x04英尺"),"imperial");
    combo->setCurrentIndex(combo->findData(modelingUnitChoice(modelUnits)));
}
