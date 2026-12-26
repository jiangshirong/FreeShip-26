// SPDX-License-Identifier: GPL-2.0-or-later
// HullView::State. Simplified placement envelopes, drawn as a translucent
// overlay so interior equipment can also be placed in a shaded hull.
QStringList equipmentIds;
bool deviceDetail=false;
std::shared_ptr<const fs::ModelSnapshot> environment;
QString editedObject;
int environmentScope=0;
fs::ga::ViewOptions inside;
std::optional<QPointF> objectStart;
QRectF objectBox;
mutable QMap<QString,QRectF> objectBounds;
bool hasInterior()const{
    return snapshot&&inside.scene&&inside.scene->document==snapshot->documentId&&inside.scene->revision==snapshot->revision&&!stationX;
}
bool hasPanel()const{
    if(hasInterior())for(const auto& id:equipmentIds)if(inside.scene->panels.contains(id))return true;
    return false;
}
bool isolated(const QString& id)const{return inside.mode==3&&!inside.ids.contains(id);}
fs::Vec3 shiftPanel(const fs::ga::Part& p,const QString& kind)const{
    const double unit=fs::arr::metres(*snapshot);
    auto q=movedPosition({p.center.x/unit,p.center.y/unit,p.center.z/unit});
    fs::Vec3 delta{q.x*unit-p.center.x,q.y*unit-p.center.y,q.z*unit-p.center.z};
    if(kind=="transverse"){delta.y=delta.z=0;}
    else if(kind=="longitudinal"){delta.x=delta.z=0;}
    else if(p.width==0)delta.y=0;
    if(inside.snap&&equipmentIds.size()==1){
        const double tolerance=8.*unit/std::max(.001,scale);
        auto original=delta;
        auto snap=[&](double& d,double base,double aim){
            auto raw=&d==&delta.x?original.x:&d==&delta.y?original.y:original.z;
            if(std::abs(raw)>1e-9&&std::abs(base+raw-aim)<tolerance&&
                (d==raw||std::abs(base+raw-aim)<std::abs(raw-d)))d=aim-base;
        };
        if(kind!="longitudinal"){
            const auto x=kind=="transverse"?p.at:p.x0;
            for(auto frame:inside.scene->design->frames)snap(delta.x,x,frame.x);
            for(auto& section:snapshot->sections)if(section.kind==1)snap(delta.x,x,section.distance*unit);
        }
        if(kind=="longitudinal"||(p.width>0&&!p.side))snap(delta.y,kind=="longitudinal"?p.at:p.offset,0);
        for(auto& other:inside.scene->design->decks)if(other.id!=p.id)snap(delta.z,p.z,other.z);
    }
    if(p.side&&p.side*delta.y>p.inset)delta.y=p.side*p.inset;
    return delta;
}

struct MeshCache {QString payload;fs::arr::EquipmentMesh mesh;};
mutable QHash<QString,MeshCache> equipmentModels;
const fs::arr::EquipmentMesh* cachedEquipmentMesh(const QJsonObject& part,const QJsonObject& type)const{
    auto& entry=equipmentModels[part["type"].toString()];
    const auto payload=type["mesh"].toString();
    if(entry.payload!=payload){
        try{entry.mesh=fs::arr::EquipmentMesh::decode(payload);entry.payload=payload;}
        catch(const std::invalid_argument&){return nullptr;}
    }
    return &entry.mesh;
}
mutable QString equipmentDocument;
QJsonObject equipmentPreview;
QVector<QPointer<HullView>> placementPeers;
fs::ga::InteriorPtr placementPanels;

fs::ga::InteriorPtr clippedPlacement(const QJsonObject& next)const{
    if(next.isEmpty()||!hasPanel())return {};
    const auto general=next["general"].toObject();
    auto result=std::make_shared<fs::ga::Interior>();
    for(const auto& id:equipmentIds){
        if(!inside.scene->panels.contains(id))continue;
        auto plate=inside.scene->panels.value(id);
        const auto kind=inside.scene->kinds.value(id);
        const auto delta=shiftPanel(plate,kind);
        fs::ga::InteriorPtr live;
        if(kind=="decks"){
            plate.x0+=delta.x;plate.x1+=delta.x;plate.z+=delta.z;
            if(plate.side)plate.inset-=plate.side*delta.y;
            else plate.offset+=delta.y;
            live=fs::ga::previewDeck(*snapshot,*inside.scene->design,plate);
        }else{
            plate.at+=kind=="transverse"?delta.x:delta.y;
            live=fs::ga::previewWall(*snapshot,general,*inside.scene->design,plate,kind=="transverse");
        }
        result->panels.insert(id,live->panels.value(id));
        result->displayFaces+=live->displayFaces;
    }
    return result;
}
bool equipmentCenter(fs::Vec3& center)const{
    if(!snapshot||stationX||equipmentIds.isEmpty()||mountPicking())return false;
    const auto parts=snapshot->arrangement["parts"].toObject();
    const auto visible=fs::arr::visibleLayers(*snapshot,visibilityChanges);
    center={};
    for(const auto& id:equipmentIds){
        if(hasInterior()&&inside.scene->panels.contains(id)){
            auto panel=inside.scene->panels.value(id);if(!panel.visible)return false;
            center.x+=panel.center.x;center.y+=panel.center.y;center.z+=panel.center.z;continue;
        }
        const auto p=parts.value(id).toObject();
        if(!p["visible"].toBool()||(p.contains("layer")&&!visible.contains(p["layer"].toInt())))return false;
        const auto v=fs::arr::xyz(p);
        center.x+=v.x;center.y+=v.y;center.z+=v.z;
    }
    const double divisor=equipmentIds.size()*fs::arr::metres(*snapshot);
    center={center.x/divisor,center.y/divisor,center.z/divisor};
    return true;
}
// Recompute each preview from the committed placements, never from the previous frame.
QJsonObject transformedEquipment()const{
    auto a=snapshot->arrangement,parts=a["parts"].toObject(),types=a["types"].toObject();
    const double unit=fs::arr::metres(*snapshot);
    QSet<QString> scaled;
    if(hasPanel()){
        if(dragTool!=HullTransform::Move)return {};
        auto g=a["general"].toObject();
        for(auto key:{"decks","longitudinal","transverse"}){
            auto list=g.value(key).toArray();
            for(int i=0;i<list.size();++i){
                auto row=list.at(i).toObject();const auto id=row["id"].toString();
                if(!equipmentIds.contains(id))continue;
                const auto panel=inside.scene->panels.value(id);
                const auto d=shiftPanel(panel,key);
                auto add=[&](QString k,double v){
                    if(std::abs(v)<1e-9)return;
                    row[k]=row.value(k).toDouble()+v;row.remove(k+"_fr");
                    if(inside.snap&&(k=="x0"||k=="x1"||(k=="at"&&QString(key)=="transverse")))
                        for(auto frame:inside.scene->design->frames)if(std::abs(frame.x-row.value(k).toDouble())<1e-8)
                            row[k+"_fr"]=QString("FR %1").arg(frame.number);
                };
                if(QString(key)=="decks"){add("x0",d.x);add("x1",d.x);add("z",d.z);
                    if(panel.side)add("inset",-panel.side*d.y);else add("offset",d.y);
                }
                else add("at",QString(key)=="transverse"?d.x:d.y);
                fs::ga::translatePlate(row,d);
                list[i]=row;
            }
            g[key]=list;
        }
        a["general"]=g;
    }
    for(const auto& id:equipmentIds){
        auto p=parts.value(id).toObject();
        if(p.isEmpty()&&hasInterior()&&inside.scene->panels.contains(id))continue;
        if(p.isEmpty())return {};
        const auto v=fs::arr::xyz(p);
        auto q=movedPosition({v.x/unit,v.y/unit,v.z/unit});
        if(inside.snap&&hasInterior()&&equipmentIds.size()==1&&dragTool==HullTransform::Move){
            const auto& design=*inside.scene->design;
            const auto ref=fs::arr::world(p,fs::arr::xyz(types.value(p["type"].toString()).toObject()["mount"].toObject()));
            auto hit=fs::Vec3{ref.x+q.x*unit-v.x,ref.y+q.y*unit-v.y,ref.z+q.z*unit-v.z};
            const double tol=8*unit/std::max(.001,scale);
            auto best=fs::Vec3{tol,tol,tol};
            auto snap=[](double want,double target,double& diff){
                if(std::abs(target-want)<std::abs(diff))diff=target-want;
            };
            snap(hit.y,0,best.y);
            for(auto& fr:design.frames)snap(hit.x,fr.x,best.x);
            for(auto& s:snapshot->sections)if(s.kind==1)snap(hit.x,s.distance*unit,best.x);
            for(auto& panel:design.transverse)snap(hit.x,panel.at,best.x);
            for(auto& panel:design.longitudinal)snap(hit.y,panel.at,best.y);
            if(!design.strips.isEmpty()){
                const auto& spans=design.strips[design.nearest(hit.x)].decks;
                for(auto it=spans.cbegin();it!=spans.cend();++it){
                    const auto& panel=design.decks[it.key()];
                    const auto& span=it.value();
                    if(hit.x<panel.x0||hit.x>panel.x1||hit.y<span.first().x()||hit.y>span.last().x())continue;
                    snap(hit.z,panel.edgeHeight(hit.x)+panel.crown*fs::ga::crownFactor(span,hit.y),best.z);
                }
            }
            for(auto it=parts.begin();it!=parts.end();++it)if(it.key()!=id){
                auto other=it.value().toObject();
                auto pos=fs::arr::world(other,fs::arr::xyz(types.value(other["type"].toString()).toObject()["mount"].toObject()));
                snap(hit.x,pos.x,best.x);snap(hit.y,pos.y,best.y);snap(hit.z,pos.z,best.z);
            }
            if(std::abs(hit.x-ref.x)>1e-8&&best.x!=tol)q.x+=best.x/unit;
            if(std::abs(hit.y-ref.y)>1e-8&&best.y!=tol)q.y+=best.y/unit;
            if(std::abs(hit.z-ref.z)>1e-8&&best.z!=tol)q.z+=best.z/unit;
        }
        fs::arr::put(p,{q.x*unit,q.y*unit,q.z*unit});
        if(isRotationTransform(dragTool)){
            QJsonObject rotation;
            const double deg=180./Pi;
            fs::arr::put(rotation,{axisDeltas[0]*deg,axisDeltas[1]*deg,axisDeltas[2]*deg},"r");
            const auto frame=fs::mount::compose(fs::mount::axes(rotation),fs::mount::axes(p));
            fs::arr::put(p,fs::mount::euler(frame),"r");
        }
        parts[id]=p;
        const auto key=p["type"].toString();
        if(dragTool!=HullTransform::Scale||scaled.contains(key))continue;
        scaled.insert(key);
        auto t=types.value(key).toObject(),mount=t.value("mount").toObject();
        const char* dimensions[]={"length","width","height"};
        const char* axes[]={"x","y","z"};
        for(int i=0;i<3;++i){
            const auto k=dimensions[i];
            const double old=t[k].toDouble();
            if(old<=0)continue;
            const double size=std::clamp(old*(1.+axisDeltas[i]),t["shape"]=="mesh"?0.:.001,1.e4);
            const auto g=QString("g")+axes[i];
            if(t.contains("densityKgM3"))t["kg"]=t.value("kg").toDouble()*size/old;
            t[k]=size;t[g]=t.value(g).toDouble()*size/old;
            if(!mount.isEmpty())mount[axes[i]]=mount.value(axes[i]).toDouble()*size/old;
        }
        if(!mount.isEmpty())t["mount"]=mount;
        types[key]=t;
    }
    a["parts"]=parts;a["types"]=types;
    return fs::arr::syncReflections(a);
}

QString equipmentAt(QPainter* painter,const QPointF& hit={},bool final=false,bool backdrop=false)const {
    // The environment never enters the editable mesh, hit tests or selection bounds.
    const auto& model=backdrop?environment:snapshot;
    if(!model||stationX||model->arrangement.isEmpty())return {};
    const auto a=backdrop||final||equipmentPreview.isEmpty()?model->arrangement:equipmentPreview;
    auto parts=a["parts"].toObject();
    const auto types=a["types"].toObject();
    const QString ghost=QStringLiteral("@align-preview");
    if(painter&&!final&&!backdrop&&!mountProbe.preview.isEmpty()&&parts.contains(mountProbe.id))
        parts[ghost]=mountProbe.preview;
    if(equipmentDocument!=model->documentId){equipmentModels.clear();equipmentDocument=model->documentId;}
    for(auto i=equipmentModels.begin();i!=equipmentModels.end();)
        if(!types.contains(i.key()))i=equipmentModels.erase(i);else ++i;
    if(parts.isEmpty()&&!hasInterior())return {};
    const auto visible=fs::arr::visibleLayers(*model,visibilityChanges);
    const double unit=fs::arr::metres(*model);
    struct Side {QPolygonF polygon;double depth=0;QString id;QColor color;bool skin=false,painted=false;};
    QVector<Side> faces;
    if(!final)objectBounds.clear();
    const bool slicing=!final&&(inside.mode==4||inside.mode==5);
    auto clipped=[&](const QVector<fs::Vec3>& points){
        QVector<fs::Vec3> out;
        if(points.isEmpty())return out;
        auto dist=[&](fs::Vec3 p){return (inside.mode==4?p.x:p.z)-inside.cut;};
        auto a=points.last();
        for(auto b:points){
            const double u=dist(a),v=dist(b);
            if((u<=0)!=(v<=0)){
                const double t=u/(u-v);
                out<<fs::Vec3{a.x+t*(b.x-a.x),a.y+t*(b.y-a.y),a.z+t*(b.z-a.z)};
            }
            if(v<=0)out<<b;
            a=b;
        }
        return out;
    };
    if((backdrop||!deviceDetail)&&hasInterior()){
        const auto& scene=*inside.scene;
        const auto& design=*scene.design;
        const auto* live=final||backdrop?nullptr:placementPanels.get();
        auto drawPanel=[&](const fs::ga::Surface& f){
            if((backdrop&&f.id==editedObject)||!scene.panels.value(f.id).visible||isolated(f.id))return;
            const auto vertices=slicing?clipped(f.vertices):f.vertices;
            if(vertices.size()<2)return;
            Side face;face.id=f.id;face.skin=!f.edge;
            face.color=scene.kinds.value(f.id)=="decks"?QColor("#b9924e"):QColor("#498995");
            for(auto p:vertices){
                auto pt=projectPoint({p.x/unit,p.y/unit,p.z/unit});
                face.polygon<<pt.pixel;face.depth+=pt.depth;
            }
            face.depth*=4./vertices.size();
            if(!painter&&!face.polygon.containsPoint(hit,Qt::OddEvenFill)){
                bool closeEdge=false;auto last=face.polygon.last();
                for(auto v:face.polygon){
                    auto line=v-last;
                    const double t=std::clamp(QPointF::dotProduct(hit-last,line)/std::max(.0001,QPointF::dotProduct(line,line)),0.,1.);
                    closeEdge|=QLineF(last+line*t,hit).length()<4;last=v;
                }
                if(!closeEdge)return;
            }
            faces<<face;
        };
        for(const auto& face:scene.displayFaces)
            if(!live||!live->panels.contains(face.id))drawPanel(face);
        if(live)for(const auto& face:live->displayFaces)drawPanel(face);
        if(painter&&!final){
            painter->save();
            for(int i=0;i<design.strips.size();++i){
                const auto& s=design.strips[i];
                if(inside.mode==4&&s.a>inside.cut)break;
                auto poly=[&](const QPolygonF& path){
                    QPolygonF shape;
                    for(auto q:path)shape<<projectPoint({s.x()/unit,q.x()/unit,q.y()/unit}).pixel;
                    return shape;
                };
                if(inside.mode==4&&(i%12==0||inside.cut<=s.b)){
                    painter->setPen(QPen(QColor("#47737b"),inside.cut<=s.b?2.:.6));
                    painter->setBrush(Qt::NoBrush);painter->drawPolyline(poly(s.hull));
                }
                if(i%4==0)for(auto& band:s.spaces){
                    if(band.room<0)continue;
                    const auto& room=design.rooms[band.room];
                    if(!room.visible||!inside.ids.contains(room.key))continue;
                    painter->setPen(Qt::NoPen);painter->setBrush(QColor(37,175,144,42));
                    for(auto& line:band.section.toFillPolygons())painter->drawPolygon(poly(line));
                }
            }
            painter->restore();
        }
    }
    for(auto it=parts.begin();it!=parts.end();++it){
        const auto p=it.value().toObject();
        if(!p["visible"].toBool()||(p.contains("layer")&&!visible.contains(p["layer"].toInt())))continue;
        if(backdrop&&it.key()==editedObject)continue;
        if(it.key()!=ghost&&!final&&isolated(p.value("reflectionOf").toString(it.key())))continue;
        auto sliceDevice=[&](QVector<fs::Vec3> positions){
            const auto vertices=clipped(positions);
            if(vertices.size()<3)return;
            Side face;face.id=it.key();face.color=QColor("#4a9b9b");
            for(auto q:vertices){
                auto pt=projectPoint({q.x/unit,q.y/unit,q.z/unit});
                if(pt.reciprocalW>1e4)return;
                face.polygon<<pt.pixel;face.depth+=pt.depth;
            }
            face.depth*=4./vertices.size();
            if(painter||face.polygon.containsPoint(hit,Qt::OddEvenFill))faces<<face;
        };
        const auto t=types[p["type"].toString()].toObject();
        const double l=t["length"].toDouble(),b=t["width"].toDouble(),h=t["height"].toDouble();
        const auto box=[&](double x,double y,double z,double dx,double dy,double dz,QColor color){
            std::array<Projected,8> corners;std::array<fs::Vec3,8> world;
            for(int i=0;i<8;++i){
                const auto q=fs::arr::world(p,{(x+((i&1)?dx:0))*l,(y+((i&2)?dy:0))*b,(z+((i&4)?dz:0))*h});
                if(slicing){world[i]=q;continue;}
                corners[i]=projectPoint({q.x/unit,q.y/unit,q.z/unit});
                if(corners[i].reciprocalW>1e4)return;
            }
            static constexpr int sides[][4]={{0,2,3,1},{4,5,7,6},{0,1,5,4},{2,6,7,3},{0,4,6,2},{1,3,7,5}};
            int n=0;
            for(auto& side:sides){
                if(slicing){sliceDevice({world[side[0]],world[side[1]],world[side[2]],world[side[3]]});continue;}
                Side face;face.id=it.key();face.color=color.lighter(85+(n++%3)*15);
                for(int i:side){face.polygon<<corners[i].pixel;face.depth+=corners[i].depth;}
                const auto u=face.polygon[1]-face.polygon[0],v=face.polygon[2]-face.polygon[0];
                if((u.x()*v.y()-u.y()*v.x())*(p["mirror"].toBool()?-1.:1.)>=0)continue;
                if(!painter&&!face.polygon.containsPoint(hit,Qt::OddEvenFill))continue;
                faces.append(face);
            }
        };
        if(t["shape"]=="mesh"){
            const auto* mesh=cachedEquipmentMesh(p,t);
            if(!mesh)continue;
            QVector<fs::Vec3> world;QVector<Projected> projected;projected.reserve(mesh->points.size());
            for(const auto& v:mesh->points){
                const auto q=fs::arr::world(p,{v[0]*l,v[1]*b,v[2]*h});
                if(slicing){world<<q;continue;}
                projected.append(projectPoint({q.x/unit,q.y/unit,q.z/unit}));
            }
            const auto colors=fs::arr::faceColors(t,mesh->faces.size());
            qsizetype index=-1;
            for(const auto& poly:mesh->faces){
                ++index;
                if(slicing){QVector<fs::Vec3> points;for(auto i:poly)points<<world[i];sliceDevice(points);continue;}
                Side face;face.id=it.key();face.polygon.reserve(poly.size());
                double area=0;bool clipped=false;
                auto last=projected[poly.last()].pixel;
                for(auto i:poly){
                    const auto& q=projected[i];
                    if(q.reciprocalW>1e4){clipped=true;break;}
                    face.polygon<<q.pixel;face.depth+=q.depth;
                    area+=(q.pixel.x()-last.x())*(q.pixel.y()+last.y());last=q.pixel;
                }
                if(clipped||std::abs(area)<1e-8)continue;
                if(!painter&&!face.polygon.containsPoint(hit,Qt::OddEvenFill))continue;
                // Accept open sheets from either side, including mirrored instances.
                face.depth*=4./poly.size();
                face.color=QColor(area>0?"#4a9b9b":"#47859a");
                if(!colors.isEmpty()){
                    const auto point=[&](int i){
                        const auto& v=mesh->points[poly[i]];
                        return QVector3D(v[0]*l,v[1]*b,v[2]*h);
                    };
                    const auto n=QVector3D::normal(point(1)-point(0),point(2)-point(0));
                    face.color=fs::arr::litEquipmentColor(colors[index],.79+.22*std::abs(n.z())+.1*std::abs(n.y()));
                    face.painted=true;
                }
                faces.append(std::move(face));
            }
        }else fs::arr::equipmentBoxes(t,box);
    }
    std::stable_sort(faces.begin(),faces.end(),[](const Side& a,const Side& b){return a.depth>b.depth;});
    if(!painter)return faces.isEmpty()?QString{}:faces.last().id;
    painter->save();painter->setRenderHint(QPainter::Antialiasing);
    const bool moving=!final&&mountActive()&&(mountCameraDragging()||mountZoomFinish.isActive()||cameraMotion.active);
    const QPen outline(QColor("#284759"),moving?0.:1.);
    const QPen selectedOutline(QColor("#053f99"),2.);
    for(auto& face:faces){
        if(face.id==ghost){
            painter->setBrush(QColor(17,171,143,66));painter->setPen(QPen(QColor(12,118,104,122),0));
            painter->drawPolygon(face.polygon);continue;
        }
        bool active=!final&&equipmentIds.contains(parts.value(face.id).toObject()["reflectionOf"].toString(face.id));
        if(!final&&!backdrop)objectBounds[face.id]|=face.polygon.boundingRect().adjusted(-2,-2,2,2);
        if(face.skin){
            face.color=active?QColor(36,116,197,202):QColor(face.color.red(),face.color.green(),face.color.blue(),145);
            painter->setRenderHint(QPainter::Antialiasing,false);
            painter->setPen(Qt::NoPen);painter->setBrush(face.color);painter->drawPolygon(face.polygon);
            painter->setRenderHint(QPainter::Antialiasing,true);
            const int n=face.polygon.size();
            painter->setPen(active?selectedOutline:outline);
            painter->drawLine(face.polygon[0],face.polygon[n-1]);painter->drawLine(face.polygon[n/2-1],face.polygon[n/2]);
            continue;
        }
        if(face.painted){
            painter->setBrush(face.color);
            painter->setPen(QPen(active?QColor(27,101,180,100):face.color,0));
            painter->drawPolygon(face.polygon);
            continue;
        }
        face.color.setAlpha(active?208:156);
        painter->setBrush(face.color);
        painter->setPen(active?selectedOutline:outline);
        painter->drawPolygon(face.polygon);
    }
    painter->restore();return {};
}
