// SPDX-License-Identifier: GPL-2.0-or-later
// Inside HullView::State. Rebuild the screen grid only for a new pick,
// a changed camera or a changed model. Hover looks up nearby cells only.
fs::mount::Probe mountProbe;
struct MountCandidate {Projected pixel;fs::mount::Hit hit;};
struct MountCache {
    std::weak_ptr<const DisplayData> display;
    std::weak_ptr<const fs::ModelSnapshot> snapshot;
    quint64 camera=0;
    QPointF offset;
    double scale=0;
    QHash<QPair<int,int>,QVector<MountCandidate>> grid;
};
MountCache mountCache;
std::optional<QPointF> mountHover;
bool mountPressed=false;
bool mountPicking()const{
    return snapshot&&display&&!stationX&&mountProbe.pick!=fs::mount::Pick::None&&
        snapshot->arrangement["parts"].toObject().contains(mountProbe.id);
}
static QPair<int,int> mountCell(QPointF p){
    return {int(std::floor(p.x()/20)),int(std::floor(p.y()/20))};
}
void buildMountGrid(){
    namespace mt=fs::mount;
    auto& cache=mountCache;cache.grid.clear();
    cache.display=display;cache.snapshot=snapshot;cache.camera=cameraRevision;
    cache.offset=offset;cache.scale=scale;
    const bool hull=mountProbe.pick==mt::Pick::Target;
    const auto feature=mountProbe.feature;
    const auto unit=fs::arr::metres(*snapshot);
    const auto a=snapshot->arrangement;
    const auto part=a["parts"].toObject()[mountProbe.id].toObject();
    bool deviceTarget=false,mirroredTarget=false;
    auto add=[&](fs::Vec3 v,fs::Vec3 normal=fs::Vec3{}){
        const auto p=hull?(deviceTarget?v:controlPosition(v)):mt::mul(fs::arr::world(part,v),1/unit);
        const auto q=projectPoint(p);
        if(q.reciprocalW>1e4||!std::isfinite(q.pixel.x())||!std::isfinite(q.pixel.y())||
           std::abs(q.pixel.x())>1e8||std::abs(q.pixel.y())>1e8)return;
        cache.grid[mountCell(q.pixel)].append(MountCandidate{q,{hull?mt::mul(v,unit):v,normal}});
    };
    const auto polygon=[&](const auto& ids,auto vertex){
        if(ids.size()<3)return;
        fs::Vec3 center{},normal{};
        const auto first=vertex(ids.front());
        auto last=vertex(ids.back());
        for(const auto index:ids){
            const auto v=vertex(index);
            if(feature==mt::Feature::Vertex)add(v);
            else if(feature==mt::Feature::Midpoint)add(mt::mul(mt::sum(last,v),.5),mt::diff(v,last));
            else{
                center=mt::sum(center,v);
                normal=mt::sum(normal,mt::crossProduct(mt::diff(last,first),mt::diff(v,first)));
            }
            last=v;
        }
        if(feature==mt::Feature::Face)add(mt::mul(center,1./ids.size()),mirroredTarget?mt::mul(normal,-1):normal);
    };
    if(hull){
        if(hasInterior())for(const auto& face:inside.scene->faces){
            if(isolated(face.id)||!inside.scene->panels.value(face.id).visible)continue;
            const auto& vertices=face.vertices;
            auto vertex=[&](int i){return mt::mul(vertices[i],1./unit);};
            if(face.edge){
                QVector<int> indices;for(int i=0;i<vertices.size();++i)indices.append(i);
                polygon(indices,vertex);
            }else for(int j=1,n=vertices.size();j<n/2;++j)
                polygon(std::array<int,4>{j-1,j,n-1-j,n-j},vertex);
        }
        const bool reflect=!splitBody()&&projection!=HullProjection::Profile;
        if(feature==mt::Feature::Face){
            for(const auto& face:display->faces){
                polygon(face.points,[&](int i){return display->points[i].position;});
                if(face.mirror&&reflect){
                    auto reversed=face.points;std::reverse(reversed.begin(),reversed.end());
                    polygon(reversed,[&](int i){return mirrored(display->points[i].position);});
                }
            }
        }else{
            if(feature==mt::Feature::Vertex)for(const auto& point:display->points)add(point.position);
            for(const auto& edge:display->edges){
                const auto v=display->points[edge.ia].position,w=display->points[edge.ib].position;
                const auto mid=mt::mul(mt::sum(v,w),.5);
                if(feature==mt::Feature::Midpoint)add(mid,mt::diff(w,v));
                if(edge.mirror&&reflect){
                    if(feature==mt::Feature::Midpoint)add(mirrored(mid),mirrored(mt::diff(w,v)));
                    else{add(mirrored(v));add(mirrored(w));}
                }
            }
        }
    }
    const auto visible=fs::arr::visibleLayers(*snapshot,visibilityChanges);
    const auto types=a["types"].toObject();
    auto device=[&](const QJsonObject& item){
        if(!item["visible"].toBool()||(item.contains("layer")&&!visible.contains(item["layer"].toInt())))return;
        const auto type=types[item["type"].toString()].toObject();
        auto projectLocal=[&](fs::Vec3 p){return hull?mt::mul(fs::arr::world(item,p),1/unit):p;};
        const double l=type["length"].toDouble(),b=type["width"].toDouble(),h=type["height"].toDouble();
        if(type["shape"]=="mesh"){
            auto& entry=equipmentModels[item["type"].toString()];
            const auto data=type["mesh"].toString();
            if(entry.payload!=data){
                try{entry.mesh=fs::arr::EquipmentMesh::decode(data);entry.payload=data;}
                catch(const std::invalid_argument&){return;}
            }
            auto point=[&](quint32 i){const auto& v=entry.mesh.points[i];return projectLocal({l*v[0],b*v[1],h*v[2]});};
            if(feature==mt::Feature::Vertex){
                for(qsizetype i=0;i<entry.mesh.points.size();++i)add(point(i));
            }else for(const auto& face:entry.mesh.faces)polygon(face,point);
        }else fs::arr::equipmentBoxes(type,[&](double x,double y,double z,double dx,double dy,double dz,QColor){
            static constexpr std::array<int,4> faces[]={{0,2,3,1},{4,5,7,6},{0,1,5,4},{3,2,6,7},{2,0,4,6},{1,3,7,5}};
            for(const auto& face:faces)polygon(face,[&](int i){
                return projectLocal({l*(x+((i&1)?dx:0)),b*(y+((i&2)?dy:0)),h*(z+((i&4)?dz:0))});
            });
        });
    };
    if(!hull){device(part);return;}
    deviceTarget=true;
    const auto parts=a["parts"].toObject();
    for(auto it=parts.begin();it!=parts.end();++it){
        const auto item=it.value().toObject();
        const auto id=item["reflectionOf"].toString(it.key());
        if(id==mountProbe.id||isolated(id))continue;
        mirroredTarget=item["mirror"].toBool();
        device(item);
    }
}
std::optional<MountCandidate> mountAt(QPointF cursor){
    auto& c=mountCache;
    if(c.display.lock()!=display||c.snapshot.lock()!=snapshot||c.camera!=cameraRevision||c.offset!=offset||c.scale!=scale)
        buildMountGrid();
    const auto cell=mountCell(cursor);
    double distance=14;
    std::optional<MountCandidate> best;
    for(int i=-1;i<=1;++i)for(int j=-1;j<=1;++j){
        const auto it=c.grid.constFind({cell.first+i,cell.second+j});
        if(it==c.grid.cend())continue;
        for(const auto& p:it.value()){
            const double d=QLineF(p.pixel.pixel,cursor).length();
            if(d<distance-1e-6||(best&&std::abs(d-distance)<1e-6&&p.pixel.depth<best->pixel.depth)){
                best=p;distance=d;
            }
        }
    }
    return best;
}
void drawMount(QPainter& painter)const{
    namespace mt=fs::mount;
    if(mountProbe.id.isEmpty()||!snapshot||stationX||
       !snapshot->arrangement["parts"].toObject().contains(mountProbe.id))return;
    const auto unit=fs::arr::metres(*snapshot);
    const auto origin=mt::mul(mountProbe.origin,1/unit);
    const auto start=projectPoint(origin);
    if(start.reciprocalW>1e4)return;
    painter.save();painter.setRenderHint(QPainter::Antialiasing);
    const auto a=start.pixel;
    const auto b=projectPoint(mt::mul(mountProbe.destination,1/unit)).pixel;
    painter.setPen(QPen(QColor("#b66800"),1.6,Qt::DashLine));
    if(mountProbe.reserved){
        QPointF projected[8];
        for(int i=0;i<8;++i)projected[i]=projectPoint(mt::mul((*mountProbe.reserved)[i],1/unit)).pixel;
        for(int i=0;i<8;++i)for(int bit:{1,2,4})if(!(i&bit))painter.drawLine(projected[i],projected[i|bit]);
    }
    if(QLineF(a,b).length()>2){
        painter.drawLine(a,b);painter.setBrush(QColor("#128067"));painter.drawRect(QRectF(b-QPointF(4,4),QSizeF(8,8)));
    }
    const QColor colors[]={QColor("#be4232"),QColor("#168050"),QColor("#2569bf")};
    for(int i=0;i<3;++i){
        const auto q=projectPoint(mt::sum(origin,mt::mul(mountProbe.axes[i],.001/std::max(1e-9,scale)))).pixel;
        auto d=q-a;const auto n=std::hypot(d.x(),d.y());
        if(n<.00015)continue;
        d/=n;painter.setPen(QPen(colors[i],2));painter.drawLine(a,a+d*31);
        painter.drawText(QRectF(a+d*41-QPointF(8,9),QSizeF(16,18)),Qt::AlignCenter,QString("XYZ").mid(i,1));
    }
    painter.setBrush(Qt::white);painter.setPen(QPen(QColor("#b66800"),2));painter.drawEllipse(a,4,4);
    if(mountHover){
        painter.setBrush(Qt::NoBrush);painter.setPen(QPen(Qt::white,5));painter.drawEllipse(*mountHover,8,8);
        painter.setPen(QPen(QColor("#e46814"),2.5));painter.drawEllipse(*mountHover,8,8);
    }
    painter.restore();
}
