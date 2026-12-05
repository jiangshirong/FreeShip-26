// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "studio_sliding_choice.h"
#include "ui_language.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QJsonValue>
#include <QSignalBlocker>

namespace lengthPresentation {
inline QString nativeUnit(bool imperial){return imperial?QStringLiteral("ft"):QStringLiteral("m");}
inline double millimetresPerUnit(const QString& unit){
    if(unit=="m")return 1000.;
    if(unit=="ft")return 304.8;
    return 1.;
}
inline bool linear(const QString& unit){return unit=="m"||unit=="ft"||unit=="m·rad"||unit=="ft·rad";}
inline QString symbol(const QString& unit,bool mm){
    if(!mm||!linear(unit))return unit;
    return unit.endsWith(QStringLiteral("·rad"))?QStringLiteral("mm·rad"):QStringLiteral("mm");
}
inline double scale(const QString& unit,bool mm){
    if(!mm||!linear(unit))return 1.;
    return millimetresPerUnit(unit.section(QChar(0xb7),0,0));
}
inline QString symbol(const QString& unit,const QString& displayUnit){
    if(!linear(unit))return unit;
    return unit.endsWith(QStringLiteral("·rad"))?displayUnit+QStringLiteral("·rad"):displayUnit;
}
inline double scale(const QString& unit,const QString& displayUnit){
    if(!linear(unit))return 1.;
    return millimetresPerUnit(unit.section(QChar(0xb7),0,0))/millimetresPerUnit(displayUnit);
}
inline QJsonValue value(const QJsonValue& raw,const QString& unit,const QString& displayUnit){
    return raw.isDouble()?QJsonValue(raw.toDouble()*scale(unit,displayUnit)):raw;
}
inline QJsonValue value(const QJsonValue& raw,const QString& unit,bool mm){
    return raw.isDouble()?QJsonValue(raw.toDouble()*scale(unit,mm)):raw;
}
inline bool inMillimetres(const QComboBox* box){return box&&box->currentData()=="mm";}
inline QComboBox* selector(QWidget* parent,const QString& base,const char* objectName){
    auto* box=new StudioOptionButtons(parent);
    box->setObjectName(QString::fromLatin1(objectName));
    bindUiText(box,"accessibleName","长度单位");
    addUiItem(box,base=="ft"?QStringLiteral("length-unit-choice\x04英尺"):QStringLiteral("length-unit-choice\x04米"),base);
    addUiItem(box,QStringLiteral("length-unit-choice\x04毫米"),"mm");
    return box;
}
inline double editorScale(const QDoubleSpinBox& field){
    const auto factor=field.property("length_display_scale");
    return factor.isValid()?factor.toDouble():1.;
}
inline void rescaleEditor(QDoubleSpinBox& field,double factor,double exact){
    const auto previous=editorScale(field);
    if(previous==factor)return;
    const QSignalBlocker block(&field);
    const double ratio=factor/previous;
    field.setProperty("length_display_scale",factor);
    field.setRange(field.minimum()*ratio,field.maximum()*ratio);
    field.setSingleStep(field.singleStep()*ratio);
    field.setValue(exact*factor);
}
}
