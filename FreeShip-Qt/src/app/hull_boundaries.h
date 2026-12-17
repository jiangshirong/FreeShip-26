// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/arrangement_model.h"
#include <QJsonArray>
#include <QSet>

namespace fs::ga {
// Older projects may lack a selection. Match the former layer picker once,
// without tying later boundary edits to the calculation layer selection.
inline QJsonObject boundarySettings(const ModelSnapshot& model){
    auto g=model.arrangement.value("general").toObject();
    if(g.isEmpty()){
        const auto aft=model.principalDimensions["aft_perpendicular_m"].toDouble(model.minimum.x*arr::metres(model));
        g={{"version",1},{"origin",aft},{"rooms",QJsonObject{}},{"drawing","GA-01"}};
        for(auto key:{"frames","decks","transverse","longitudinal"})g[key]=QJsonArray{};
    }
    if(!g.value("layers").toArray().isEmpty()||g.value("explicit_layers").toBool())return g;
    QSet<EntityId> used;
    for(const auto& tri:model.triangles)used.insert(tri.layer);
    QJsonArray selected,available;
    for(const auto& layer:model.layers)if(layer.fileLayerNumber&&used.contains(layer.id)){
        available.append(*layer.fileLayerNumber);
        if(layer.useInHydrostatics)selected.append(*layer.fileLayerNumber);
    }
    g["layers"]=available.size()==1?available:selected;
    return g;
}
}
