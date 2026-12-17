// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/equipment_clearance.h"
#include "ui_language.h"
#include "core/general_design.h"

inline QString problemTitle(fs::clearance::Kind kind){
    using K=fs::clearance::Kind;
    switch(kind){
    case K::Degenerate:return uiText("面面积为零或过小");
    case K::Polygon:return uiText("面无法三角化");
    case K::Reserve:return uiText("检修空间无有效体积");
    case K::Mesh:return uiText("设备网格无法读取");
    default:return {};
    }
}

inline QString panelHullHint(){
    return uiText("平台或舱壁缺少有效船壳。请在「图层」中核对哪些图层勾选了「作为船壳」。");
}
