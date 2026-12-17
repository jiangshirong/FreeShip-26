// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "laminate_region.h"
#include <QJsonArray>
#include <QJsonObject>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace fs {
inline constexpr int MaximumLaminateRows=128;
inline constexpr int MaximumPlyCount=1000;
inline constexpr double MaximumArealWeight=100000;
inline constexpr double MaximumResinRatio=10;
inline constexpr double MaximumLaminateWaste=100;

inline double laminateNumber(const QJsonValue& value,double minimum,double maximum){
    const auto number=value.toDouble(std::numeric_limits<double>::quiet_NaN());
    if(!std::isfinite(number)||number<minimum||number>maximum)
        throw std::invalid_argument("铺层参数超出范围。");
    return number;
}
inline int laminateInteger(const QJsonValue& value,int minimum,int maximum){
    const auto number=laminateNumber(value,minimum,maximum);
    if(number!=std::trunc(number))throw std::invalid_argument("铺层参数必须为整数。");
    return int(number);
}
// Physical inputs use SI irrespective of the FBM coordinate units. The layer
// number is the serialized FBM layer identifier, not a snapshot entity ID.
inline QJsonObject validateLaminate(const QJsonValue& value){
    if(!value.isObject())throw std::invalid_argument("无效的铺层方案。");
    const auto plan=value.toObject();
    if(plan.isEmpty())return plan;
    if(plan.size()!=2||!plan["plies"].isArray())throw std::invalid_argument("无效的铺层方案。");
    const auto plies=plan["plies"].toArray();
    if(plies.size()>MaximumLaminateRows)throw std::invalid_argument("铺层方案的行数超过上限。");
    laminateNumber(plan["waste_percent"],0,MaximumLaminateWaste);
    for(const auto& value:plies){
        const auto ply=value.toObject();
        const auto material=ply["material"].toString().trimmed();
        if(ply.size()!=(ply.contains("region")?6:5)||material.isEmpty()||material.size()>120)
            throw std::invalid_argument("请为每组铺层填写材料名称（最多 120 字）。");
        laminateInteger(ply["layer"],std::numeric_limits<int>::min(),std::numeric_limits<int>::max());
        laminateInteger(ply["count"],1,MaximumPlyCount);
        laminateNumber(ply["areal_weight"],0.001,MaximumArealWeight);
        laminateNumber(ply["resin_ratio"],0,MaximumResinRatio);
        if(ply.contains("region"))validateLaminateRegion(ply["region"]);
    }
    return plan;
}
}
