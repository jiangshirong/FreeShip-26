// SPDX-License-Identifier: GPL-2.0-or-later
// Inside HullView::State. Store the selectable topology independently of the camera.
fs::mount::Probe mountProbe;
struct MountCandidate {
    Projected pixel;
    fs::mount::Hit hit;
    QPolygonF shape;
    QPointF axis;
};
struct MountFeature {
    fs::Vec3 center;
    fs::mount::Hit hit;
    fs::Vec3 axis;
    qsizetype first=0,size=0;
    bool sampledPanel=false;
};
struct MountScreenPoint {
    Projected at;
    qsizetype feature,next;
};
struct MountWire { qsizetype a,b; bool sampled; };
struct MountShapeRef { qsizetype feature,next; };
struct MountCell {
    qsizetype head=-1,marker=-1;
    QPointF position;
    double markerDistance=0;
};
struct MountCache {
    std::weak_ptr<const DisplayData> display;
    std::weak_ptr<const fs::ModelSnapshot> snapshot;
    std::weak_ptr<const fs::ga::Interior> interior;
    QRect viewport;
    QRect bounds;
    int columns=0,rows=0;
    quint64 camera=0;
    QPointF offset;
    double scale=0;
    bool split=false,profile=false;
    bool indexed=false;
    int isolationMode=0;
    QStringList isolatedIds;
    QSet<fs::EntityId> visibility;
    QVector<MountFeature> features;
    QVector<fs::Vec3> outlines;
    QVector<MountScreenPoint> points;
    QVector<MountCell> cells;
    QVector<QPointF> dots;
    QVector<qsizetype> outlineVertices;
    QVector<MountWire> wires;
    QVector<Projected> screenVertices;
    QVector<qsizetype> shapeHeads, largeShapes;
    QVector<MountShapeRef> shapeRefs;
    QImage wireImage;
    bool wireImageReady=false;
};
MountCache mountCache;
std::optional<MountCandidate> mountHover;
QRegion mountHoverDirty;
bool mountStepChanged=false;
bool mountPaintPending=false;
QTimer mountZoomFinish;
bool mountPressed=false;
// Picking ends at the second click. Navigation continues through the
// placement preview, even when the candidate index is no longer needed.
bool mountActive()const{
    return (mountProbe.pick!=fs::mount::Pick::None||!mountProbe.preview.isEmpty())&&snapshot&&display&&!stationX&&
        snapshot->arrangement["parts"].toObject().contains(mountProbe.id);
}
bool mountPicking()const{return mountProbe.pick!=fs::mount::Pick::None&&mountActive();}
bool mountScene(int scope)const{
    return mountActive()&&(inside.mode==1||(inside.mode==0&&scope==2));
}
bool mountCameraDragging()const{
    return gesture==Gesture::Rotate||(gesture==Gesture::Pan&&moved);
}
// The same cells bound the on-screen ink and keep exact hit testing local.
static constexpr int mountCellSize=24;
void connectMountOutlines(const QVector<std::array<fs::Vec3,2>>& sampledLines){
    auto& cache=mountCache;
    cache.outlineVertices.clear();cache.wires.clear();
    if(cache.outlines.isEmpty())return;
    struct Hash {
        size_t operator()(const std::array<double,3>& key)const{
            return qHashMulti(size_t(0),key[0],key[1],key[2]);
        }
    };
    std::unordered_map<std::array<double,3>,qsizetype,Hash> indices;
    QVector<fs::Vec3> vertices;
    cache.outlineVertices.reserve(cache.outlines.size());
    const auto identify=[&](const fs::Vec3& vertex){
        const auto [it,inserted]=indices.try_emplace({vertex.x,vertex.y,vertex.z},vertices.size());
        if(inserted)vertices.append(vertex);
        return it->second;
    };
    for(const auto& vertex:std::as_const(cache.outlines))cache.outlineVertices.append(identify(vertex));
    QHash<QPair<qsizetype,qsizetype>,qsizetype> edges;
    const bool pickingEdges=mountProbe.feature==fs::mount::Feature::Midpoint;
    for(const auto& feature:std::as_const(cache.features)){
        if(feature.sampledPanel&&!pickingEdges)continue;
        for(qsizetype i=0;i<(feature.size==2?1:feature.size);++i){
            const auto a=cache.outlineVertices[feature.first+i];
            const auto b=cache.outlineVertices[feature.first+(i+1)%feature.size];
            if(a==b)continue;
            const auto key=qMakePair(qMin(a,b),qMax(a,b));
            auto found=edges.constFind(key);
            if(found!=edges.cend()){
                if(!feature.sampledPanel)cache.wires[*found].sampled=false;
                continue;
            }
            edges.insert(key,cache.wires.size());
            cache.wires.append({a,b,feature.sampledPanel});
        }
    }
    for(const auto& line:sampledLines)cache.wires.append({identify(line[0]),identify(line[1]),true});
    cache.outlines=std::move(vertices);
}
void buildMountFeatures(){
    namespace mt=fs::mount;
    auto& cache=mountCache;
    cache.features.clear();cache.outlines.clear();cache.viewport={};
    cache.display=display;cache.snapshot=snapshot;cache.interior=inside.scene;
    cache.split=splitBody();cache.profile=projection==HullProjection::Profile;
    cache.isolationMode=inside.mode;cache.isolatedIds=inside.ids;cache.visibility=visibilityChanges;
    const bool hull=mountProbe.pick==mt::Pick::Target;
    const auto feature=mountProbe.feature;
    const auto unit=fs::arr::metres(*snapshot);
    const auto a=snapshot->arrangement;
    const auto part=a["parts"].toObject()[mountProbe.id].toObject();
    bool deviceTarget=false,mirroredTarget=false,sampledPanel=false;
    const auto origin=fs::arr::xyz(part);
    auto basis=mt::axes(part);
    if(part["mirror"].toBool())basis[1]=mt::mul(basis[1],-1);
    auto worldPosition=[&](fs::Vec3 v){
        return hull?(deviceTarget?v:controlPosition(v)):mt::mul(mt::sum(origin,mt::applyFrame(basis,v)),1/unit);
    };
    const bool surface=feature==mt::Feature::Face||feature==mt::Feature::Axis;
    auto add=[&](fs::Vec3 v,fs::Vec3 normal=fs::Vec3{},qsizetype outlineStart=0){
        if(feature!=mt::Feature::Vertex&&mt::inner(normal,normal)<1e-20)return;
        const auto center=worldPosition(v);
        const auto size=feature==mt::Feature::Vertex?0:cache.outlines.size()-outlineStart;
        fs::Vec3 axis{};
        if(feature==mt::Feature::Axis){
            constexpr double step=1e-5;
            axis=mt::mul(mt::diff(worldPosition(mt::sum(v,mt::mul(mt::unitVector(normal),step))),center),1/step);
        }
        cache.features.append({center,{hull?mt::mul(v,unit):v,normal},axis,outlineStart,size,sampledPanel});
    };
    const auto edge=[&](fs::Vec3 v,fs::Vec3 w){
        const auto normal=mt::diff(w,v);
        if(mt::inner(normal,normal)<1e-20)return;
        const auto first=cache.outlines.size();
        cache.outlines.append(worldPosition(v));
        cache.outlines.append(worldPosition(w));
        add(mt::mul(mt::sum(v,w),.5),normal,first);
    };
    const auto polygon=[&](const auto& ids,auto vertex){
        if(ids.size()<3)return;
        fs::Vec3 center{},normal{};
        const auto outlineStart=cache.outlines.size();
        const auto first=vertex(ids.front());
        auto last=vertex(ids.back());
        for(const auto index:ids){
            const auto v=vertex(index);
            if(feature==mt::Feature::Vertex)add(v);
            else if(feature==mt::Feature::Midpoint)edge(last,v);
            else{
                cache.outlines.append(worldPosition(v));
                center=mt::sum(center,v);
                normal=mt::sum(normal,mt::crossProduct(mt::diff(last,first),mt::diff(v,first)));
            }
            last=v;
        }
        if(surface){
            const auto count=cache.features.size();
            add(mt::mul(center,1./ids.size()),mirroredTarget?mt::mul(normal,-1):normal,outlineStart);
            if(count==cache.features.size())cache.outlines.resize(outlineStart);
        }
    };
    QVector<std::array<fs::Vec3,2>> sampledLines;
    if(hull){
        QHash<QString,int> stripCounts,stripNumbers;
        // A loft stores both sides of each strip. Reserve for the unique
        // vertices/edges or quads, without allocating four edges per quad.
        if(hasInterior()){
            qsizetype samples=0;
            for(const auto& face:inside.scene->faces)
                if(!face.edge&&!isolated(face.id)&&inside.scene->panels.value(face.id).visible){
                    samples+=face.vertices.size()/2;
                    ++stripCounts[face.id];
                }
            if(samples){
                cache.features.reserve(samples);
                if(feature!=mt::Feature::Vertex)cache.outlines.reserve(4*samples);
            }
        }
        const fs::ga::Surface* previous=nullptr;
        if(hasInterior())for(const auto& face:inside.scene->faces){
            if(isolated(face.id)||!inside.scene->panels.value(face.id).visible)continue;
            const auto& vertices=face.vertices;
            auto vertex=[&](int i){return mt::mul(vertices[i],1./unit);};
            sampledPanel=!face.edge;
            if(sampledPanel&&feature!=mt::Feature::Vertex){
                // Draw a connected subset of the real loft grid. This is
                // fixed in model space, so the grid does not shimmer when the
                // camera moves. The displayed edges are the available edge
                // targets. Surface picks still use the underlying cells.
                const int strip=stripNumbers[face.id]++;
                const int count=stripCounts.value(face.id);
                const int n=vertices.size(),half=n/2;
                const int rowStep=qMax(1,(count+15)/16),columnStep=qMax(1,(half+15)/16);
                const auto addLine=[&](int a,int b){
                    const auto start=vertex(a),end=vertex(b);
                    if(feature==mt::Feature::Midpoint)edge(start,end);
                    else sampledLines.append({worldPosition(start),worldPosition(end)});
                };
                for(int j=0;j<half;++j){
                    if(j%columnStep==0||j==half-1)addLine(j,n-1-j);
                    if(j==0)continue;
                    if(strip%rowStep==0)addLine(j-1,j);
                    if(strip==count-1)addLine(n-j,n-1-j);
                }
            }
            if(feature==mt::Feature::Vertex){
                // Adjacent strips repeat their seam in reverse order. Keep any
                // vertices that differ, including at a change in sampling.
                const auto count=vertices.size();
                for(qsizetype i=0;i<count;++i){
                    if(sampledPanel&&i<count/2&&previous&&previous->id==face.id&&
                       previous->vertices.size()==count&&samePosition(vertices[i],previous->vertices[count-1-i]))
                        continue;
                    add(vertex(i));
                }
                previous=&face;
            }else if(face.edge){
                QVector<int> indices;for(int i=0;i<vertices.size();++i)indices.append(i);
                polygon(indices,vertex);
                previous=nullptr;

            }else if(surface)for(int j=1,n=vertices.size();j<n/2;++j)
                polygon(std::array<int,4>{j-1,j,n-1-j,n-j},vertex);
        }
        sampledPanel=false;
        const bool reflect=!splitBody()&&projection!=HullProjection::Profile;
        if(surface){
            for(const auto& face:display->faces){
                polygon(face.points,[&](int i){return display->points[i].position;});
                if(face.mirror&&reflect){
                    auto reversed=face.points;std::reverse(reversed.begin(),reversed.end());
                    polygon(reversed,[&](int i){return mirrored(display->points[i].position);});
                }
            }
        }else{
            if(feature==mt::Feature::Vertex)for(const auto& point:display->points)add(point.position);
            for(const auto& line:display->edges){
                const auto v=display->points[line.ia].position,w=display->points[line.ib].position;
                if(feature==mt::Feature::Midpoint)edge(v,w);
                if(line.mirror&&reflect){
                    if(feature==mt::Feature::Midpoint)edge(mirrored(v),mirrored(w));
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
        const auto position=fs::arr::xyz(item);
        auto frame=mt::axes(item);
        if(item["mirror"].toBool())frame[1]=mt::mul(frame[1],-1);
        auto projectLocal=[&](fs::Vec3 p){
            return hull?mt::mul(mt::sum(position,mt::applyFrame(frame,p)),1/unit):p;
        };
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
    if(!hull){device(part);connectMountOutlines(sampledLines);return;}
    deviceTarget=true;
    const auto parts=a["parts"].toObject();
    for(auto it=parts.begin();it!=parts.end();++it){
        const auto item=it.value().toObject();
        const auto id=item["reflectionOf"].toString(it.key());
        if(id==mountProbe.id||isolated(id))continue;
        mirroredTarget=item["mirror"].toBool();
        device(item);
    }
    connectMountOutlines(sampledLines);
}
QPointF mountAxis(const MountFeature& feature,QPointF center)const{
    namespace mt=fs::mount;
    const auto step=mt::mul(feature.axis,.001/std::max(1e-9,scale));
    const auto delta=projectPoint(mt::sum(feature.center,step)).pixel-center;
    const auto length=std::hypot(delta.x(),delta.y());
    return length>.00015?delta*(45./length):QPointF{};
}
bool mountWireOnScreen(const Projected& a,const Projected& b,QRect viewport,bool sampled)const{
    const QRectF bounds=QRectF(viewport).adjusted(-2,-2,2,2);
    if(a.reciprocalW>1e4||b.reciprocalW>1e4||
       qMax(a.pixel.x(),b.pixel.x())<bounds.left()||qMin(a.pixel.x(),b.pixel.x())>bounds.right()||
       qMax(a.pixel.y(),b.pixel.y())<bounds.top()||qMin(a.pixel.y(),b.pixel.y())>bounds.bottom())return false;
    if(sampled)return (a.pixel.toPoint()-b.pixel.toPoint()).manhattanLength()>1;
    return a.pixel!=b.pixel;
}
void indexMountShapes(){
    auto& cache=mountCache;
    cache.shapeHeads.assign(cache.columns*cache.rows,-1);
    cache.shapeRefs.clear();cache.largeShapes.clear();
    const QRectF view(cache.bounds);
    const bool edge=mountProbe.feature==fs::mount::Feature::Midpoint;
    for(qsizetype i=0;i<cache.features.size();++i){
        const auto& feature=cache.features[i];
        const auto* ids=cache.outlineVertices.constData()+feature.first;
        const auto& first=cache.screenVertices[ids[0]];
        if(first.reciprocalW>1e4)continue;
        if(edge&&!mountWireOnScreen(first,cache.screenVertices[ids[1]],cache.viewport,feature.sampledPanel))
            continue;
        double left=first.pixel.x(),right=left,top=first.pixel.y(),bottom=top;
        bool clipped=false;
        for(qsizetype j=1;j<feature.size;++j){
            const auto& p=cache.screenVertices[ids[j]];
            if(p.reciprocalW>1e4){clipped=true;break;}
            left=qMin(left,p.pixel.x());right=qMax(right,p.pixel.x());
            top=qMin(top,p.pixel.y());bottom=qMax(bottom,p.pixel.y());
        }
        if(clipped)continue;
        const auto box=QRectF(QPointF(left,top),QPointF(right,bottom)).adjusted(-6,-6,6,6).intersected(view);
        if(box.isEmpty())continue;
        const auto col=[&](double x){return qMin(cache.columns-1,int((x-view.left())/mountCellSize));};
        const auto row=[&](double y){return qMin(cache.rows-1,int((y-view.top())/mountCellSize));};
        const int x0=col(box.left()),x1=col(box.right()),y0=row(box.top()),y1=row(box.bottom());
        if((x1-x0+1)*(y1-y0+1)>64){cache.largeShapes.append(i);continue;}
        for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x){
            auto& head=cache.shapeHeads[y*cache.columns+x];
            cache.shapeRefs.append({i,head});
            head=cache.shapeRefs.size()-1;
        }
    }
    cache.indexed=true;
}
void ensureMountGrid(QRect viewport,bool exact=false){
    namespace mt=fs::mount;
    auto& cache=mountCache;
    if(cache.display.lock()!=display||cache.snapshot.lock()!=snapshot||
       cache.interior.lock()!=inside.scene||cache.split!=splitBody()||
       cache.profile!=(projection==HullProjection::Profile)||cache.isolationMode!=inside.mode||
       cache.isolatedIds!=inside.ids||cache.visibility!=visibilityChanges)
        buildMountFeatures();
    const bool vertex=mountProbe.feature==mt::Feature::Vertex;
    const bool index=exact||(vertex&&!mountCameraDragging()&&!cameraMotion.active&&!mountZoomFinish.isActive());
    const bool same=cache.camera==cameraRevision&&cache.offset==offset&&cache.scale==scale&&cache.viewport==viewport;
    if(same&&(!index||cache.indexed))return;
    if(same&&!vertex){indexMountShapes();return;}
    cache.indexed=index&&vertex;
    cache.camera=cameraRevision;cache.offset=offset;cache.scale=scale;cache.viewport=viewport;
    cache.bounds=viewport.adjusted(-14,-14,14,14);
    cache.columns=(cache.bounds.width()+mountCellSize-1)/mountCellSize;
    cache.rows=(cache.bounds.height()+mountCellSize-1)/mountCellSize;
    mountHover.reset();
    const auto project=pointProjector();
    if(!vertex){
        cache.screenVertices.resize(cache.outlines.size());
        std::transform(cache.outlines.cbegin(),cache.outlines.cend(),cache.screenVertices.begin(),project);
        cache.wireImageReady=false;
        if(exact)indexMountShapes();
        return;
    }
    cache.cells.assign(cache.columns*cache.rows,MountCell{});
    cache.points.clear();
    if(index)cache.points.reserve(cache.features.size());
    cache.dots.clear();
    const QRectF view(viewport),bounds(cache.bounds);
    for(qsizetype i=0;i<cache.features.size();++i){
        const auto& feature=cache.features[i];
        const auto q=project(feature.center);
        if(q.reciprocalW>1e4||!bounds.contains(q.pixel))continue;
        const auto relative=q.pixel-bounds.topLeft();
        const int x=int(relative.x()/mountCellSize),y=int(relative.y()/mountCellSize);
        if(x>=cache.columns||y>=cache.rows)continue;
        auto& cell=cache.cells[y*cache.columns+x];
        if(index){
            cache.points.append({q,i,cell.head});
            cell.head=cache.points.size()-1;
        }
        if(!view.contains(q.pixel))continue;
        const auto delta=relative-QPointF((x+.5)*mountCellSize,(y+.5)*mountCellSize);
        const double distance=QPointF::dotProduct(delta,delta);
        if(cell.marker>=0){
            const bool sampled=cache.features[cell.marker].sampledPanel;
            if(sampled==feature.sampledPanel?distance>=cell.markerDistance:feature.sampledPanel)continue;
        }
        cell.marker=i;cell.position=q.pixel;cell.markerDistance=distance;
    }
    for(const auto& cell:std::as_const(cache.cells))
        if(cell.marker>=0)cache.dots.append(cell.position);
}
void paintMountWires(QPainter& painter,QRect viewport)const{
    const auto& cache=mountCache;
    QVector<QLineF> control;
    QVector<QLine> sampled;
    for(const auto& wire:std::as_const(cache.wires)){
        const auto& a=cache.screenVertices[wire.a];
        const auto& b=cache.screenVertices[wire.b];
        if(!mountWireOnScreen(a,b,viewport,wire.sampled))continue;
        if(wire.sampled)sampled.append({a.pixel.toPoint(),b.pixel.toPoint()});
        else control.append({a.pixel,b.pixel});
    }
    painter.setRenderHint(QPainter::Antialiasing,false);
    painter.setPen(QPen(QColor("#718b90"),0));
    painter.drawLines(sampled);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#315e6e"),1.2,Qt::SolidLine,Qt::RoundCap));
    painter.drawLines(control);
}
void drawMountWires(QPainter& painter,QRect viewport){
    auto& cache=mountCache;
    if(cache.wires.isEmpty())return;
    if(mountCameraDragging()||cameraMotion.active||mountZoomFinish.isActive()){
        // The projection changes on every camera frame. Paint the batch
        // directly and leave the retained image for stationary hover updates.
        painter.save();
        paintMountWires(painter,viewport);
        painter.restore();
        return;
    }
    const auto dpr=painter.device()->devicePixelRatioF();
    if(!cache.wireImageReady||cache.wireImage.devicePixelRatio()!=dpr){
        const auto pixels=QSize(qCeil(viewport.width()*dpr),qCeil(viewport.height()*dpr));
        if(cache.wireImage.size()!=pixels)cache.wireImage=QImage(pixels,QImage::Format_ARGB32_Premultiplied);
        if(cache.wireImage.isNull())return;
        cache.wireImage.setDevicePixelRatio(dpr);
        cache.wireImage.fill(Qt::transparent);
        QPainter ink(&cache.wireImage);
        ink.translate(-viewport.topLeft());
        paintMountWires(ink,viewport);
        cache.wireImageReady=true;
    }
    painter.drawImage(viewport.topLeft(),cache.wireImage);
}
void drawMountCandidates(QPainter& painter,QRect viewport){
    ensureMountGrid(viewport);
    if(mountProbe.feature!=fs::mount::Feature::Vertex){drawMountWires(painter,viewport);return;}
    const auto& dots=mountCache.dots;
    if(dots.isEmpty())return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(250,252,250,205),8,Qt::SolidLine,Qt::RoundCap));
    painter.drawPoints(dots.constData(),dots.size());
    painter.setPen(QPen(QColor("#167966"),6,Qt::SolidLine,Qt::RoundCap));
    painter.drawPoints(dots.constData(),dots.size());
    painter.restore();
}
std::optional<MountCandidate> mountShapeAt(QPointF cursor)const{
    const auto& cache=mountCache;
    const auto relative=cursor-cache.bounds.topLeft();
    const int x=int(std::floor(relative.x()/mountCellSize)),y=int(std::floor(relative.y()/mountCellSize));
    if(x<0||y<0||x>=cache.columns||y>=cache.rows)return {};
    const bool edge=mountProbe.feature==fs::mount::Feature::Midpoint;
    double bestDistance=edge?36.:9.,bestDepth=0;
    qsizetype best=-1;
    const auto segmentDistance=[&](QPointF a,QPointF b){
        const auto line=b-a;
        const double length=QPointF::dotProduct(line,line);
        const double t=length>0?std::clamp(QPointF::dotProduct(cursor-a,line)/length,0.,1.):0.;
        const auto delta=cursor-a-line*t;
        return std::pair<double,double>{QPointF::dotProduct(delta,delta),t};
    };
    const auto consider=[&](qsizetype i){
        const auto& feature=cache.features[i];
        const auto* ids=cache.outlineVertices.constData()+feature.first;
        const auto& start=cache.screenVertices[ids[0]];
        double distance=0,depth=start.depth;
        if(edge){
            const auto& end=cache.screenVertices[ids[1]];
            const auto [d,t]=segmentDistance(start.pixel,end.pixel);
            distance=d;depth+=t*(end.depth-depth);
        }else{
            bool inside=false,interpolated=false;
            distance=std::numeric_limits<double>::infinity();
            const auto normal=[](QPointF a,QPointF b){return a.x()*b.y()-a.y()*b.x();};
            auto prior=cache.screenVertices[ids[feature.size-1]];
            for(qsizetype j=0;j<feature.size;++j){
                const auto next=cache.screenVertices[ids[j]];
                const auto a=prior.pixel,b=next.pixel;
                if((a.y()>cursor.y())!=(b.y()>cursor.y())&&
                   cursor.x()<a.x()+(b.x()-a.x())*(cursor.y()-a.y())/(b.y()-a.y()))
                    inside=!inside;
                distance=qMin(distance,segmentDistance(a,b).first);
                if(!interpolated&&j>=2){
                    const auto u=a-start.pixel,v=b-start.pixel,w=cursor-start.pixel;
                    const auto area=normal(u,v);
                    if(qAbs(area)>1e-3){
                        depth+=(normal(w,v)*(prior.depth-start.depth)+normal(u,w)*(next.depth-start.depth))/area;
                        interpolated=true;
                    }
                }
                prior=next;
            }
            if(inside)distance=0;
        }
        // On a shared silhouette choose the closest geometry, in depth order
        // for overlapping faces or edges at the same screen distance.
        if(distance<bestDistance||(best>=0&&qAbs(distance-bestDistance)<1e-8&&
           (depth<bestDepth||(depth==bestDepth&&i<best)))){
            best=i;bestDistance=distance;bestDepth=depth;
        }
    };
    for(qsizetype k=cache.shapeHeads[y*cache.columns+x];k>=0;k=cache.shapeRefs[k].next)
        consider(cache.shapeRefs[k].feature);
    for(const auto i:cache.largeShapes)consider(i);
    if(best<0)return {};
    const auto& feature=cache.features[best];
    MountCandidate result{projectPoint(feature.center),feature.hit,{},{}};
    result.shape.reserve(feature.size);
    for(qsizetype j=0;j<feature.size;++j)
        result.shape.append(cache.screenVertices[cache.outlineVertices[feature.first+j]].pixel);
    if(mountProbe.feature==fs::mount::Feature::Axis)result.axis=mountAxis(feature,result.pixel.pixel);
    return result;
}
std::optional<MountCandidate> mountAt(QPointF cursor,QRect viewport){
    ensureMountGrid(viewport,true);
    if(mountProbe.feature!=fs::mount::Feature::Vertex)return mountShapeAt(cursor);
    const auto& cache=mountCache;
    const auto relative=cursor-cache.bounds.topLeft();
    const int x=int(std::floor(relative.x()/mountCellSize)),y=int(std::floor(relative.y()/mountCellSize));
    double distance=14*14;
    const MountScreenPoint* best=nullptr;
    for(int j=qMax(0,y-1);j<=qMin(cache.rows-1,y+1);++j)
        for(int i=qMax(0,x-1);i<=qMin(cache.columns-1,x+1);++i){
            for(qsizetype k=cache.cells[j*cache.columns+i].head;k>=0;k=cache.points[k].next){
                const auto& candidate=cache.points[k];
                const auto delta=candidate.at.pixel-cursor;
                const double d=QPointF::dotProduct(delta,delta);
                if(d<distance||(best&&d==distance&&(candidate.at.depth<best->at.depth||
                   (candidate.at.depth==best->at.depth&&candidate.feature<best->feature)))){
                    best=&candidate;distance=d;
                }
            }
        }
    if(!best)return {};
    return MountCandidate{best->at,cache.features[best->feature].hit,{},{}};
}
void drawMount(QPainter& painter,QRect viewport){
    namespace mt=fs::mount;
    if(mountProbe.id.isEmpty()||!snapshot||stationX||
       !snapshot->arrangement["parts"].toObject().contains(mountProbe.id))return;
    if(mountPicking())drawMountCandidates(painter,viewport);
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
    if(mountHover&&!mountCameraDragging()&&!cameraMotion.active){
        const auto& hit=*mountHover;
        const auto c=hit.pixel.pixel;
        const auto feature=mountProbe.feature;
        QPainterPath path;
        if(feature==mt::Feature::Vertex)path.addEllipse(c,4,4);
        else{
            path.addPolygon(hit.shape);
            if(feature!=mt::Feature::Midpoint)path.closeSubpath();
        }
        const bool point=feature==mt::Feature::Vertex;
        const bool face=feature==mt::Feature::Face||feature==mt::Feature::Axis;
        paintControlHover(painter,path,point,face);
        if(feature==mt::Feature::Axis){
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor("#008f80"),2,Qt::DashLine,Qt::RoundCap));
            if(hit.axis.isNull())painter.drawEllipse(c,7,7);
            else painter.drawLine(c-hit.axis,c+hit.axis);
        }
    }
    painter.restore();
}
