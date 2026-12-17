// SPDX-License-Identifier: GPL-2.0-or-later
// Part of topology_edit.cpp. One history record for the complete layer subtree.
TopologyEdit transformLayer(const Fbm& source,const QJsonObject& bindings,const QJsonObject& r){
    const QString action=r["action"].toString();
    const bool mirror=action=="mirror",copy=mirror||action=="copy",rotate=action=="rotate";
    if(!copy&&!rotate&&action!="move")bad("Unknown layer operation");
    const auto delta=vector(r,"values");
    if(rotate&&std::max({std::abs(delta.x),std::abs(delta.y),std::abs(delta.z)})>36000)
        bad("Invalid rotation");
    if(!copy&&!delta.x&&!delta.y&&!delta.z)bad("Enter a nonzero translation or rotation");
    QJsonObject motion;
    if(mirror)motion["mirror"]=true;
    else fs::arr::put(motion,{delta.x,delta.y,delta.z},rotate?"r":"");
    const auto mapPoint=[&](fs::Vec3 v){return fs::arr::world(motion,v);};
    const auto geom=documentGeometry(source);
    const auto layerIds=bindings["layers"].toArray();
    const auto requested=r.contains("layer_ids")?r["layer_ids"].toArray():QJsonArray{r["layer_id"]};
    if(requested.isEmpty()||layerIds.size()!=int(geom.layers.size()))bad("Unknown layer ID");
    QSet<int> roots;
    for(auto id:requested){
        const auto i=std::find(layerIds.begin(),layerIds.end(),id);
        if(i==layerIds.end())bad("Unknown layer ID");
        roots.insert(geom.layers[i-layerIds.begin()].layerId);
    }
    const auto a=source.calculationParameters()["arrangement"].toObject();
    const auto parents=a["parents"].toObject(),weights=a["weights"].toObject(),parts=a["parts"].toObject();
    QHash<int,int> numbers,indices;
    std::vector<int> scope;
    for(int i=0;i<int(geom.layers.size());++i){
        const int number=geom.layers[i].layerId;
        if(std::none_of(roots.cbegin(),roots.cend(),[&](int root){return fs::arr::within(parents,number,root);}))continue;
        if(numbers.contains(number))bad("Duplicate FBM layer number");
        indices[i]=copy?int(geom.layers.size()+scope.size()):i;
        numbers[number]=number;scope.push_back(i);
    }
    TopologyEdit result=copy?duplicateLayerRecords(source,bindings,scope,numbers):TopologyEdit{source,bindings,false};
    Net net(result.document,result.bindings);
    auto& n=net.n;
    std::vector<int> faces,pointMap(n.points.size(),-1);
    for(int f=0;f<int(n.faces.size());++f){
        const int layer=std::max(0,n.faces[f].layer);
        if(!indices.contains(layer))continue;
        if(mirror&&geom.layers[layer].symmetric)bad("Disable symmetry before mirroring a layer with faces");
        faces.push_back(f);
        for(int i:n.faces[f].points)pointMap[i]=i;
    }
    const double unit=documentGeometrySettings(source).imperial?.3048:1.;
    const int oldEdges=int(n.edges.size()),oldCurves=int(n.curves.size());
    for(int i=0;i<int(pointMap.size());++i){
        if(pointMap[i]<0)continue;
        if(!copy){
            net.editable(i);
            for(int f:net.pointFaces[i])if(!indices.contains(std::max(0,n.faces[f].layer)))
                bad("Control points are shared with other layers");
            for(int e:net.pointEdges[i])if(!net.faceCount(e))bad("A control point belongs to a free edge");
        }
        const auto& p=n.points[i].value;
        const auto q=mapPoint({unit*p.x,unit*p.y,unit*p.z});
        const FbmPosition v{float(q.x/unit),float(q.y/unit),float(q.z/unit)};
        check(v);
        if(copy)pointMap[i]=net.addPoint(at(v));
        else {auto& out=n.points[i].value;out.x=v.x;out.y=v.y;out.z=v.z;}
    }
    if(copy){
        for(int f:faces){
            auto pts=n.faces[f].points;
            for(int& i:pts)i=pointMap[i];
            if(mirror)std::reverse(pts.begin(),pts.end());
            net.addFace(pts,indices.value(std::max(0,n.faces[f].layer)),false);
        }
        for(int i=0;i<oldEdges;++i){
            const auto& e=n.edges[i];const int u=pointMap[e.a],v=pointMap[e.b];
            if(u<0||v<0)continue;
            const int edge=net.edge(u,v);
            if(edge>=0)net.crease(edge,e.crease);
        }
        for(int i=0;i<int(pointMap.size());++i)if(pointMap[i]>=0){
            const int target=pointMap[i];
            if(net.pointFaces[i].size()==net.pointFaces[target].size())
                n.points[target].value.vertexType=n.points[i].value.vertexType;
        }
        for(int i=0;i<oldCurves;++i){
            auto curve=n.curves[i];curve.sourceIndex=-1;curve.selected=false;
            bool complete=true;int prev=-1;
            for(int& p:curve.points){
                p=pointMap[p];
                if(p<0||(prev>=0&&net.edge(prev,p)<0)){complete=false;break;}
                prev=p;
            }
            if(complete){n.curves.push_back(std::move(curve));net.curveLive.push_back(true);net.ids[3].push_back(0);}
        }
    }
    if(!faces.empty()){net.changed=true;result=net.finish(result.document);}
    auto newParents=parents,newWeights=weights,newParts=parts,types=a["types"].toObject();
    for(auto it=numbers.cbegin();it!=numbers.cend();++it){
        const auto old=QString::number(it.key()),key=QString::number(it.value());
        if(copy&&parents.contains(old)){
            const int parent=parents[old].toInt();newParents[key]=numbers.value(parent,parent);
        }
        if(weights.contains(old)){
            auto w=weights[old].toObject();
            fs::arr::put(w,mapPoint(fs::arr::xyz(w,"g")),"g");newWeights[key]=w;
        }
    }
    auto uuid=[](){return QUuid::createUuid().toString(QUuid::WithoutBraces);};
    QHash<QString,QString> clonedTypes,clonedParts;
    if(copy)for(auto it=parts.begin();it!=parts.end();++it)
        if(it.value().toObject().contains("layer")&&numbers.contains(it.value().toObject()["layer"].toInt()))clonedParts[it.key()]=uuid();
    for(auto i=parts.begin();i!=parts.end();++i){
        auto p=i.value().toObject();const int l=p.value("layer").toInt();if(!p.contains("layer")||!numbers.contains(l))continue;
        if(mirror)p=fs::arr::mirrored(p);
        else{
            fs::arr::put(p,mapPoint(fs::arr::xyz(p)));
            if(rotate){
                // Compose Rz Ry Rx in world coordinates, with the local mirror kept separate.
                QJsonObject basis;fs::arr::put(basis,fs::arr::xyz(p,"r"),"r");
                auto axis=[&](fs::Vec3 v){return mapPoint(fs::arr::world(basis,v));};
                const auto x=axis({1,0,0}),y=axis({0,1,0}),z=axis({0,0,1});
                const double c=std::hypot(x.x,x.y),deg=57.29577951308232;
                fs::arr::put(p,{c>1e-10?std::atan2(y.z,z.z)*deg:0.,
                    std::atan2(-x.z,c)*deg,(c>1e-10?std::atan2(x.y,x.x):std::atan2(-y.x,y.y))*deg},"r");
            }
        }
        if(copy){
            const QString type=p["type"].toString();
            if(!clonedTypes.contains(type)){clonedTypes[type]=uuid();types[clonedTypes[type]]=types.value(type);}
            p["type"]=clonedTypes.value(type);p["layer"]=numbers.value(l);
        }
        if(copy&&p.contains("reflectionOf"))p["reflectionOf"]=clonedParts.value(p["reflectionOf"].toString());
        newParts[copy?clonedParts.value(i.key()):i.key()]=p;
    }
    auto next=a;
    if(!newParents.isEmpty())next["parents"]=newParents;
    if(!newWeights.isEmpty())next["weights"]=newWeights;
    if(!newParts.isEmpty()){next["parts"]=newParts;next["types"]=types;}
    if(next!=a){
        auto meta=result.document.calculationParameters();
        meta["arrangement"]=fs::arr::validate(fs::arr::syncReflections(next));
        result.document=result.document.withCalculationParameters(meta);
        result.changed=true;
    }
    return result;
}
