// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "render/hull_view.h"

struct MeshDetails {QList<fs::Layer> layers;int count=0;bool crease=false;};
inline MeshDetails meshDetails(const fs::ModelSnapshot& model,HullEntity kind,fs::EntityId id){
    MeshDetails result;QSet<fs::EntityId> layerIds;fs::EntityId a=0,b=0;
    if(kind==HullEntity::Edge)for(const auto& edge:model.edges)if(edge.id==id){a=edge.a;b=edge.b;result.crease=edge.crease;break;}
    for(const auto& face:model.faces){
        if(kind==HullEntity::Point){if(face.points.contains(id))layerIds.insert(face.layer);}
        else if(kind==HullEntity::Face){if(face.id==id){layerIds.insert(face.layer);result.count=face.points.size();break;}}
        else for(qsizetype i=0;i<face.points.size();++i){const auto x=face.points[i],y=face.points[(i+1)%face.points.size()];
            if((x==a&&y==b)||(x==b&&y==a)){layerIds.insert(face.layer);++result.count;break;}}
    }
    for(const auto& layer:model.layers)if(layerIds.contains(layer.id))result.layers.append(layer);
    return result;
}
