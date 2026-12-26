// SPDX-License-Identifier: GPL-2.0-or-later
#include "interior.h"
#include "arrangement_model.h"
#include "equipment_clearance.h"
#include "equipment_section.h"
#include <QRegularExpression>
#include <QCryptographicHash>
#include <algorithm>
#include <map>
#include <set>
#include <numeric>

namespace fs::ga {
namespace {
void check(bool valid,const char* message){if(!valid)throw std::invalid_argument(message);}
constexpr double eps=1.e-8;
QVector<Part> parts(const QJsonArray& rows){
    QVector<Part> out;
    for(auto v:rows){
        const auto a=v.toObject();
        out.append({a["id"].toString(),a["name"].toString(),a["material"].toString(),
            a["thickness"].toDouble(),a["density"].toDouble(),0,
            a["x0"].toDouble(),a["x1"].toDouble(),a["z"].toDouble(),
            a["rise"].toDouble(),a["crown"].toDouble(),a["at"].toDouble()});
        out.last().width=a["width"].toDouble();
        out.last().offset=a["offset"].toDouble();
        out.last().side=platformSide(a);
        out.last().inset=a["inset"].toDouble();
        if(a.contains("manualKg")){
            out.last().manualKg=a["manualKg"].toDouble();
            out.last().manualCenter={a["cgX"].toDouble(),a["cgY"].toDouble(),a["cgZ"].toDouble()};
        }
        out.last().visible=a["visible"].toBool(true);
    }
    return out;
}
// Each slice is stitched by its edge endpoints. A single open chain may
// terminate at the two gunwales. A virtual straight rim bounds the open air
// for the planning integral only. Do not bridge holes or branch points.
QPolygonF stitch(const QVector<QLineF>& segments,bool& open,double tolerance){
    using Key=std::pair<qint64,qint64>;
    auto key=[=](QPointF p){return Key{qRound64(p.x()/tolerance),qRound64(p.y()/tolerance)};};
    std::map<Key,QVector<Key>> edges;
    std::map<Key,QPointF> points;
    for(auto l:segments){
        const auto a=key(l.p1()),b=key(l.p2());
        if(a==b||edges[a].contains(b))continue;
        edges[a].append(b);edges[b].append(a);
        points[a]=l.p1();points[b]=l.p2();
    }
    if(edges.empty())return {};
    auto pos=edges.begin()->first;
    int ends=0;
    for(auto& [k,list]:edges){
        if(list.size()==1){pos=k;++ends;}
        check(list.size()<=2&&ends<=2,"剖面存在分支或多个缺口，请仅选择连续的单体船壳。");
    }
    open=ends>0;
    QPolygonF path;
    std::set<Key> seen;
    while(!seen.count(pos)){
        seen.insert(pos);path<<points[pos];
        const auto& next=edges.at(pos);
        if(!seen.count(next.front()))pos=next.front();
        else if(next.size()==2)pos=next.back();
        else break;
    }
    check(seen.size()==edges.size(),"剖面包含多条独立轮廓，请检查船壳图层。");
    if(path.size()<3)return {};
    if(open){
        auto a=path.first(),b=path.last();
        const auto r=path.boundingRect();
        check(std::abs(a.x()-b.x())>tolerance&&std::min(a.y(),b.y())>r.top()+.45*r.height(),
              "开口不在舷顶，请检查船壳缺口与图层对称设置。");
    }
    return path;
}
QPainterPath polygon(const QPolygonF& points){
    QPainterPath p;p.addPolygon(points);p.closeSubpath();return p;
}
struct Moment {double area=0,y=0,z=0;};
Moment moment(const QPainterPath& p){
    Moment m;
    for(const auto& poly:p.toFillPolygons()){
        double sum=0,y=0,z=0;
        for(int i=1;i<poly.size();++i){
            const auto a=poly[i-1],b=poly[i];
            const double k=a.x()*b.y()-a.y()*b.x();
            sum+=k;y+=k*(a.x()+b.x());z+=k*(a.y()+b.y());
        }
        if(std::abs(sum)>1.e-14){
            m.area+=std::abs(sum)*.5;
            m.y+=(sum<0?-y:y)/6;m.z+=(sum<0?-z:z)/6;
        }
    }
    return m;
}
// A single connected deck span on a transverse section. Intersection
// endpoints lie on actual shell edges, not on the vessel bounding box.
QPolygonF clipLine(const QPolygonF& shape,const QPolygonF& line,bool includeRim=false){
    QPolygonF out;
    for(int i=1;i<line.size();++i){
        const QLineF segment(line[i-1],line[i]);
        QVector<QPointF> pts{segment.p1(),segment.p2()};
        for(int j=0;j<shape.size();++j){
            QPointF pt;
            if(segment.intersects({shape[j],shape[(j+1)%shape.size()]},&pt)==QLineF::BoundedIntersection)pts<<pt;
        }
        std::sort(pts.begin(),pts.end(),[&](QPointF a,QPointF b){
            return QPointF::dotProduct(a-b,segment.p2()-segment.p1())<0;
        });
        for(int j=1;j<pts.size();++j){
            const auto a=pts[j-1],b=pts[j];
            if(QLineF(a,b).length()<eps)continue;
            const QPointF mid=(a+b)/2;
            if(!shape.containsPoint(mid,Qt::OddEvenFill)){
                if(!includeRim)continue;
                bool onEdge=false;
                for(int k=0;k<shape.size()&&!onEdge;++k){
                    const auto start=shape[k],delta=shape[(k+1)%shape.size()]-start;
                    const auto length2=QPointF::dotProduct(delta,delta);
                    if(length2<eps*eps)continue;
                    const double u=QPointF::dotProduct(mid-start,delta)/length2;
                    onEdge=u>=0&&u<=1&&QLineF(mid,start+delta*u).length()<eps;
                }
                if(!onEdge)continue;
            }
            if(out.isEmpty())out<<a;
            check(QLineF(out.last(),a).length()<1.e-6,"构件在同一剖面有多个分离区间，请检查船壳或调整位置。");
            out<<b;
        }
    }
    return out;
}
// Determine the two landings at the edge elevation first. Camber is
// measured from that chord, even for an offset or side-mounted platform.
struct DeckSection {
    QPolygonF full,span,profile;
};
DeckSection deckSection(const Strip& strip,const Part& plate,double x,double radius){
    DeckSection out;
    const double z=plate.edgeHeight(x);
    out.profile={{-radius,z},{radius,z}};
    out.full=clipLine(strip.hull,out.profile,true);
    if(out.full.size()<2)return out;
    double left=out.full.first().x(),right=out.full.last().x();
    if(plate.width>0){
        const double start=plate.side>0?right-plate.inset-plate.width:
            plate.side<0?left+plate.inset:plate.offset-plate.width*.5;
        left=std::max(left,start);right=std::min(right,start+plate.width);
    }
    if(right-left<=eps)return out;
    if(plate.crown==0){
        out.span={{left,z},{right,z}};
        return out;
    }
    constexpr int intervals=48;
    out.span.reserve(intervals+1);
    for(int k=0;k<=intervals;++k){
        const double fraction=double(k)/intervals;
        out.span<<QPointF(left+(right-left)*fraction,z+plate.crown*4*fraction*(1.-fraction));
    }
    // The segment between open gunwales is only a volume boundary.
    // Enclose the air above it for the physical shell test. Keep the
    // original unmodified contour for compartment integration.
    auto limit=strip.hull;
    if(strip.open&&plate.crown>0){
        const double top=std::max(limit.boundingRect().bottom(),z+plate.crown)+1.;
        limit<<QPointF(strip.hull.last().x(),top)<<QPointF(strip.hull.first().x(),top);
    }
    const auto clipped=clipLine(limit,out.span,true);
    check(!clipped.isEmpty()&&clipped.first().x()<=left+eps&&clipped.last().x()>=right-eps,
          "拱面超出船壳，请调整拱高或标高。");
    out.profile=out.span;
    // At a landing on the hull, cross the shell with the last segment
    // instead of placing a path vertex exactly on the clipping edge.
    // Qt can otherwise discard a whole band at a coincident vertex.
    // This continuation is used only for cutting the volume.
    if(left==out.full.first().x())out.profile.first()+=(out.span.first()-out.span[1])*.001;
    if(right==out.full.last().x())out.profile.last()+=(out.span.last()-out.span[intervals-1])*.001;
    out.profile.prepend({-radius-1.,z});
    out.profile.append({radius+1.,z});
    return out;
}
double profileHeight(const QPolygonF& line,double y){
    auto hi=std::lower_bound(line.cbegin(),line.cend(),y,[](QPointF p,double at){return p.x()<at;});
    if(hi==line.cbegin())return hi->y();
    if(hi==line.cend())return line.last().y();
    const auto lo=std::prev(hi);
    return lo->y()+(hi->y()-lo->y())*((y-lo->x())/(hi->x()-lo->x()));
}
void checkOrder(const QPolygonF& low,const QPolygonF& high){
    for(const auto& point:low)
        check(profileHeight(high,point.x())>point.y()+eps,"平台相交或标高重复，请检查起止位置、拱高及舷弧。");
    for(const auto& point:high)
        check(profileHeight(low,point.x())<point.y()-eps,"平台相交或标高重复，请检查起止位置、拱高及舷弧。");
}
struct Pieces {
    QVector<int> roots;
    int add(){int i=roots.size();roots<<i;return i;}
    int root(int i){
        while(roots[i]!=i){roots[i]=roots[roots[i]];i=roots[i];}
        return i;
    }
    void join(int a,int b){a=root(a);b=root(b);if(a!=b)roots[std::max(a,b)]=std::min(a,b);}
};
bool joins(const Strip& a,const Band& l,const Strip& b,const Band& r){
    if(l.column!=r.column)return false;
    // A sloping deck must not connect the spaces on its opposite sides.
    if((l.roof>=0&&l.roof==r.floor)||(l.floor>=0&&l.floor==r.roof))return false;
    if(l.floor==r.floor&&l.roof==r.roof)return true;
    if(l.floor!=r.floor&&a.decks.contains(r.floor)&&b.decks.contains(l.floor))return false;
    if(l.roof!=r.roof&&a.decks.contains(r.roof)&&b.decks.contains(l.roof))return false;
    return moment(l.section.intersected(r.section)).area>1.e-10;
}
QString identity(const Design& d,const Band& b,int zone){
    // Ordered adjacent part IDs make room labels independent of row order,
    // sampling density, frame spacing and longitudinal repositioning.
    QStringList bounds;
    auto id=[](const auto& parts,int i){return i>=0&&i<parts.size()?parts[i].id:QString("-");};
    bounds<<id(d.transverse,zone-1)<<id(d.transverse,zone)
        <<id(d.longitudinal,b.column-1)<<id(d.longitudinal,b.column)
        <<id(d.decks,b.floor)<<id(d.decks,b.roof);
    return QCryptographicHash::hash(bounds.join('/').toUtf8(),QCryptographicHash::Sha256).toHex();
}
double verticalBound(const Design& d){
    double bound=std::max(std::abs(d.top),std::abs(d.bottom))+10;
    for(const auto& plate:d.decks)bound=std::max(bound,std::abs(plate.z)+std::abs(plate.rise)+std::abs(plate.crown)+10);
    return bound;
}
void clipLongitudinal(Part& wall,Strip& s,const QPolygonF& hull,int index,double bound){
    const double y=wall.at;
    const auto side=clipLine(hull,{{y,-bound},{y,bound}});
    if(side.isEmpty())return;
    const QLineF line(side.first(),side.last());
    s.walls.insert(index,line);
    wall.addArea(line.length()*(s.b-s.a),{s.x(),y,line.center().y()});
}
void measureDecks(Design& d,const std::atomic_bool& stop){
    // Integrate the loft at fixed fractions of each local span. A sloping
    // side edge changes the surface normal when the section is cambered.
    for(int n=0;n<d.strips.size();++n){
        if(stop)return;
        const auto& s=d.strips.at(n);
        for(auto it=s.decks.cbegin();it!=s.decks.cend();++it){
            auto& deck=d.decks[it.key()];
            const auto& span=it.value();
            const auto& prev=n&&d.strips.at(n-1).decks.contains(it.key())?d.strips.at(n-1):s;
            const auto& next=n+1<d.strips.size()&&d.strips.at(n+1).decks.contains(it.key())?d.strips.at(n+1):s;
            const auto a=prev.decks.value(it.key()),b=next.decks.value(it.key());
            const double dx=next.x()-prev.x();
            const double slope=4*deck.rise*(2*(s.x()-deck.x0)/(deck.x1-deck.x0)-1)/(deck.x1-deck.x0);
            for(int k=1;k<span.size();++k){
                const auto v=span[k]-span[k-1],midpoint=(span[k]+span[k-1])*.5;
                const double drift=dx>eps?((b[k].x()-a[k].x())+(b[k-1].x()-a[k-1].x()))/(2*dx):0.;
                deck.addArea((s.b-s.a)*std::hypot(std::hypot(v.x(),v.y()),slope*v.x()-drift*v.y()),
                             {s.x(),midpoint.x(),midpoint.y()});
            }
        }
    }
}
QMap<EntityId,bool> hullLayers(const ModelSnapshot& m,const QJsonObject& g){
    const auto selected=g["layers"].toArray();
    QMap<EntityId,bool> layers;
    for(const auto& l:m.layers)if(l.fileLayerNumber&&selected.contains(*l.fileLayerNumber))layers.insert(l.id,l.symmetric);
    return layers;
}
std::vector<QVector<QLineF>> sliceLines(const ModelSnapshot& m,const QMap<EntityId,bool>& layers,
                                        const std::vector<double>& cuts,const std::atomic_bool& stop){
    const double unit=arr::metres(m);
    std::vector<QVector<QLineF>> lines(cuts.size());
    int budget=4000000;
    for(const auto& f:m.triangles){
        if(stop)return {};
        if(!layers.contains(f.layer))continue;
        const auto& v=f.vertices;
        auto [lo,hi]=std::minmax({v[0].x,v[1].x,v[2].x});
        if(lo==hi)continue;
        const bool sym=layers.value(f.layer);
        // A centre-plane patch of a mirrored half hull has no enclosed
        // breadth. Its reflection coincides with it and its section would
        // leave a dangling edge at the keel. Keep real off-plane branches.
        if(sym&&v[0].y==0.&&v[1].y==0.&&v[2].y==0.)continue;
        for(auto it=std::lower_bound(cuts.begin(),cuts.end(),lo*unit);it!=cuts.end()&&*it<hi*unit;++it){
            QPointF q[2];int n=0;
            for(int j=0;j<3;++j){
                const auto a=v[j],b=v[(j+1)%3];
                if((a.x*unit>*it)==(b.x*unit>*it))continue;
                const double t=(*it-a.x*unit)/((b.x-a.x)*unit);
                q[n++]=QPointF(a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t)*unit;
            }
            if(n!=2)continue;
            check(--budget>=0,"船壳剖切数据过多，请减少所选图层或降低细分精度。");
            auto& group=lines[it-cuts.begin()];
            group<<QLineF(q[0],q[1]);
            if(sym)group<<QLineF(-q[0].x(),q[0].y(),-q[1].x(),q[1].y());
        }
    }
    return lines;
}
void addTransverse(Design& d,Part& wall,const QPolygonF& contour){
    const auto m=moment(polygon(contour));
    if(m.area>eps)wall.addArea(m.area,{wall.at,m.y/m.area,m.z/m.area});
    check(wall.area>eps,"横舱壁与船壳无有效交线。");d.walls<<contour;
}
void divide(Design& d,const QJsonObject& labels,const std::atomic_bool& stop){
    Pieces sets;
    QVector<int> zones;
    int zone=0;
    const double w=d.radius+1;
    const double bound=verticalBound(d);
    const Strip* previous=nullptr;
    for(auto& s:d.strips){
        if(stop)return;
        while(zone<d.transverse.size()&&d.transverse[zone].at<=s.a+eps)++zone;
        if(s.hull.isEmpty()){previous=nullptr;continue;}
        const auto x=s.x();
        const auto body=polygon(s.hull);
        QVector<int> active;
        for(int i=0;i<d.decks.size();++i)if(d.decks[i].x0<x&&x<d.decks[i].x1)active<<i;
        std::sort(active.begin(),active.end(),[&](int a,int b){return d.decks[a].edgeHeight(x)<d.decks[b].edgeHeight(x);});
        QVector<QPolygonF> profiles,landings;
        profiles<<QPolygonF{{-d.radius,-bound},{d.radius,-bound}};
        for(auto i:active){
            const auto section=deckSection(s,d.decks[i],x,d.radius);
            if(profiles.size()>1)checkOrder(profiles.last(),section.profile);
            profiles<<section.profile;landings<<section.full;
            const auto& span=section.span;
            if(!span.isEmpty())s.decks.insert(i,span);
        }
        profiles<<QPolygonF{{-d.radius,bound},{d.radius,bound}};
        for(int col=0;col<=d.longitudinal.size();++col){
            const double left=col?d.longitudinal[col-1].at:-w;
            const double right=col<d.longitudinal.size()?d.longitudinal[col].at:w;
            if(col)clipLongitudinal(d.longitudinal[col-1],s,s.hull,col-1,bound);
            QPainterPath column;column.addRect(left,-bound,right-left,2*bound);
            const auto slab=body.intersected(column);
            if(slab.isEmpty())continue;
            for(int level=0;level+1<profiles.size();++level){
                QPolygonF boundary=profiles[level];
                for(auto it=profiles[level+1].crbegin();it!=profiles[level+1].crend();++it)boundary<<*it;
                auto section=slab.intersected(polygon(boundary));
                if(moment(section).area<1.e-10)continue;
                const int floor=level?active[level-1]:-1,roof=level<active.size()?active[level]:-1;
                auto& cell=s.spaces.emplaceBack(Band{floor,roof,col,sets.add(),section});
                zones<<zone;
                // Open sides of a partial platform join the bands above and below.
                if(floor>=0&&d.decks[floor].width>0){
                    const auto actual=s.decks.value(floor);
                    const auto& full=landings[level-1];
                    if(!full.isEmpty()&&(actual.isEmpty()||std::max(left,full.first().x())+eps<std::min({right,full.last().x(),actual.first().x()})||
                        std::max({left,full.first().x(),actual.last().x()})+eps<std::min(right,full.last().x()))){
                        for(const auto& other:s.spaces)if(other.column==col&&other.roof==floor)sets.join(other.room,cell.room);
                    }
                }
                if(previous)for(const auto& other:previous->spaces)
                    if(zones[other.room]==zone&&joins(*previous,other,s,cell))sets.join(other.room,cell.room);
            }
        }
        previous=&s;
    }
    measureDecks(d,stop);
    if(stop)return;
    // Keep unpartitioned cells for locating equipment relative to the deck.
    // The connected interior of a bare hull is not a compartment object.
    int components=0;
    for(int i=0;i<sets.roots.size();++i)
        if(sets.roots[i]==i&&++components==2)break;
    if(components<2){
        for(auto& strip:d.strips)for(auto& cell:strip.spaces)cell.room=-1;
        return;
    }
    QMap<int,int> ids;
    QSet<QString> keys;
    for(auto& s:d.strips)for(auto& band:s.spaces){
        const int root=sets.root(band.room);
        if(!ids.contains(root)){
            check(ids.size()<1024,"舱室数量过多，请减少同时贯通的舱壁和平台。");
            const int i=d.rooms.size();
            ids[root]=i;auto& room=d.rooms.emplaceBack();
            room.start=s.a;room.key=identity(d,band,zones[band.room]);
            if(keys.contains(room.key))room.key+="/"+QString::number(i);
            keys.insert(room.key);
            const auto a=labels[room.key].toObject();
            room.number=QString("C%1").arg(i+1,3,10,QChar('0'));
            room.visible=a["visible"].toBool(true);room.name=a["name"].toString();room.use=a["use"].toString();
        }
        auto& boundaries=d.rooms[ids[root]].boundaries;
        auto include=[&](const auto& list,int i){
            if(i>=0&&i<list.size()&&!boundaries.contains(list[i].name))boundaries<<list[i].name;
        };
        include(d.transverse,zones[band.room]-1);include(d.transverse,zones[band.room]);
        include(d.longitudinal,band.column-1);include(d.longitudinal,band.column);
        include(d.decks,band.floor);include(d.decks,band.roof);
        band.room=ids[root];
        auto& r=d.rooms[band.room];
        const auto m=moment(band.section);
        const auto dx=s.b-s.a;
        r.end=s.b;r.volume+=m.area*dx;
        r.center.x+=s.x()*m.area*dx;r.center.y+=m.y*dx;r.center.z+=m.z*dx;
        if(s.open){
            const QLineF rim(s.hull.first(),s.hull.last());
            const auto rect=band.section.boundingRect();
            auto y=std::clamp(rect.center().x(),std::min(rim.x1(),rim.x2()),std::max(rim.x1(),rim.x2()));
            auto edge=rim.pointAt((y-rim.x1())/rim.dx());
            if(band.section.contains(edge-QPointF(0,1.e-7))&&
                (band.roof<0||!s.decks.contains(band.roof)||
                 y<s.decks.value(band.roof).first().x()||y>s.decks.value(band.roof).last().x()||
                 profileHeight(s.decks.value(band.roof),y)<edge.y()-eps))r.open=true;
        }
    }
    for(auto& r:d.rooms){r.center.x/=r.volume;r.center.y/=r.volume;r.center.z/=r.volume;}
}
// Project the actual meshes. Keep only the silhouette in each drawing view.
void assign(Design& d,const ModelSnapshot& m,const std::atomic_bool& stop,DrawingSections* cuts){
    auto shapes=clearance::drawingGeometry(m,stop,&d.invalidEquipment);
    const auto parts=m.arrangement["parts"].toObject(),types=m.arrangement["types"].toObject();
    for(auto it=parts.begin();it!=parts.end();++it){
        if(stop)return;
        const auto part=it.value().toObject(),type=types[part["type"].toString()].toObject();
        auto& device=d.equipment.emplaceBack();
        device.number=QString("E%1").arg(d.equipment.size(),3,10,QChar('0'));
        device.visible=part["visible"].toBool(true);device.name=part["name"].toString();device.mass=type["kg"].toDouble();
        const auto pos=arr::world(part,arr::xyz(type["mount"].toObject()));
        device.mount=pos;
        if(pos.x>=d.lo&&pos.x<=d.hi){
            auto& s=d.strips[d.nearest(pos.x)];
            for(auto& cell:s.spaces)if(cell.section.contains({pos.y,pos.z+1.e-7})){
                device.room=cell.room;device.floor=cell.floor;
                if(cell.room>=0)d.rooms[cell.room].equipment<<device.number;
                break;
            }
        }
        const auto mesh=shapes.take(it.key());
        if(cuts&&device.visible){
            auto section=[&](DeviceSections& out,CutAxis axis,double at,QPointF mount){
                auto contours=deviceContours(mesh.solid,at,type["shape"]!="mesh",stop,axis);
                if(!contours)out.unreliable<<device.number;
                else if(!contours->isEmpty())
                    out.items.append({it.key(),device.number,mount,std::move(*contours)});
            };
            if(!d.section.hull.isEmpty())section(cuts->transverse,CutAxis::X,d.section.x(),{pos.y,pos.z});
            if(cuts->horizontal&&!stop)
                section(cuts->horizontal->equipment,CutAxis::Z,cuts->horizontal->z,{pos.x,pos.y});
            if(stop)return;
        }
        for(int view=0;view<2;++view){
            QPainterPath path;path.setFillRule(Qt::WindingFill);
            QVector<QPointF> points;
            for(auto& face:mesh.solid){
                QPolygonF tri;
                for(auto v:face)tri<<QPointF(v.x,view?v.y:v.z);
                const auto a=tri[1]-tri[0],b=tri[2]-tri[0];
                if(a.x()*b.y()<a.y()*b.x())std::swap(tri[1],tri[2]);
                points+=tri;
                if(mesh.solid.size()<300){path.addPolygon(tri);path.closeSubpath();}
            }
            if(!path.isEmpty())device.projection[view]=path.simplified().toSubpathPolygons();
            if(device.projection[view].isEmpty()&&!points.isEmpty()){
                // Bounded projected convex envelope for dense equipment.
                std::sort(points.begin(),points.end(),[](auto a,auto b){return a.x()!=b.x()?a.x()<b.x():a.y()<b.y();});
                QPolygonF hull;
                for(int pass=0;pass<2;++pass){
                    int base=hull.size();
                    for(auto p:points){
                        while(hull.size()>base+1){
                            const auto a=hull.last()-hull[hull.size()-2],b=p-hull.last();
                            if(a.x()*b.y()>a.y()*b.x())break;
                            hull.removeLast();
                        }
                        hull<<p;
                    }
                    hull.removeLast();std::reverse(points.begin(),points.end());
                }
                device.projection[view]<<hull;
            }
        }
    }
}
}
namespace {
// Adjacent strips share a section. Keep one copy of that section so the
// object editor sees identical coordinates on both sides of every seam.
void displayLoft(Interior& out,int first,const std::atomic_bool& cancelled){
    const auto& faces=std::as_const(out.faces);
    const int end=faces.size();
    while(first<end){
        if(cancelled)return;
        const auto& start=faces[first];
        const int n=start.vertices.size()/2;
        int last=first;
        while(last+1<end&&faces[last+1].vertices.size()==2*n&&
              faces[last].vertices.last().x==faces[last+1].vertices.first().x)++last;
        const int count=last-first+1;
        auto point=[&](int row,int col)->const Vec3&{
            return row==0?start.vertices[col]:faces[first+row-1].vertices[2*n-1-col];
        };
        // Every row is the same parabola translated in Z and scaled in Y.
        // Choose a stride dividing each half so both edges and the apex stay.
        int stride=1;
        const double budget=n>2?deckDisplayTolerance*.5:deckDisplayTolerance;
        if(n>2){
            const int half=(n-1)/2;
            const double crown=std::abs(point(0,half).z-point(0,0).z);
            for(int step=half;step>1;--step){
                if(half%step!=0)continue;
                const auto fraction=double(step)/(n-1);
                if(crown*fraction*fraction<=budget){stride=step;break;}
            }
        }
        // At a fixed span fraction the longitudinal interpolation error
        // is affine across the width, so its maximum is at one of the edges.
        QVector<QPair<int,int>> pending{{0,count}};
        while(!pending.empty()){
            if(cancelled)return;
            const auto [a,b]=pending.takeLast();
            const double x=point(a,0).x,dx=point(b,0).x-x;
            int split=-1;
            double worst=budget*budget;
            for(int k=a+1;k<b;++k){
                const double t=(point(k,0).x-x)/dx;
                for(int col:{0,n-1}){
                    const auto& left=point(a,col);
                    const auto& right=point(b,col);
                    const auto& v=point(k,col);
                    const double y=v.y-(left.y+t*(right.y-left.y));
                    const double z=v.z-(left.z+t*(right.z-left.z));
                    const double err=y*y+z*z;
                    if(err>worst){worst=err;split=k;}
                }
            }
            if(split>=0){
                pending.append({split,b});pending.append({a,split});
                continue;
            }
            auto& panel=out.displayFaces.emplaceBack();
            panel.id=start.id;panel.edge=false;
            panel.vertices.reserve(2*((n-1)/stride+1));
            for(int j=0;j<n;j+=stride)panel.vertices.append(point(a,j));
            for(int j=n-1;j>=0;j-=stride)panel.vertices.append(point(b,j));
        }
        first=last+1;
    }
}
}
// Interpolate adjacent station profiles at cell boundaries. Never bridge an absent slice.
InteriorPtr interior(const ModelSnapshot& m,std::shared_ptr<const Design> d,const std::atomic_bool& cancelled,bool display){
    auto out=std::make_shared<Interior>();
    out->design=d;out->document=m.documentId;out->revision=m.revision;
    auto add=[&](const Part& p,QString kind){out->panels.insert(p.id,p);out->kinds.insert(p.id,kind);};
    for(int i=0;i<d->transverse.size();++i){
        const auto& p=d->transverse[i];add(p,"transverse");
        auto& face=out->faces.emplaceBack();face.id=p.id;
        for(auto q:d->walls[i])face.vertices<<Vec3{p.at,q.x(),q.y()};
    }
    auto loft=[&](const Part& p,auto line){
        for(int i=0;i<d->strips.size();++i){
            if(cancelled)return;
            const auto& strip=d->strips[i];
            const auto middle=line(strip);
            if(middle.size()<2)continue;
            auto end=[&](int j,double x){
                auto a=middle;
                if(j>=0&&j<d->strips.size()){
                    const auto& n=d->strips[j];
                    const auto b=line(n);
                    if(b.size()>=2)for(int k=0;k<a.size();++k){
                        const double t=double(k)*(b.size()-1)/(a.size()-1);
                        const int l=std::min(int(t),int(b.size())-2);
                        a[k]+=(b[l]+(b[l+1]-b[l])*(t-l)-a[k])*((x-strip.x())/(n.x()-strip.x()));
                    }
                }
                return a;
            };
            auto a=end(i-1,strip.a),b=end(i+1,strip.b);
            QVector<Vec3> face;
            for(auto pt:a)face<<Vec3{strip.a,pt.x(),pt.y()};
            for(auto k=b.crbegin();k!=b.crend();++k)face<<Vec3{strip.b,k->x(),k->y()};
            out->faces.append({p.id,face,false});
        }
    };
    if(display)out->displayFaces=out->faces;
    for(int k=0;k<d->decks.size();++k){
        auto& p=d->decks[k];add(p,"decks");
        const int first=out->faces.size();
        loft(p,[k](const Strip& s){return s.decks.value(k);});
        if(display&&!cancelled)displayLoft(*out,first,cancelled);
    }
    for(int k=0;k<d->longitudinal.size();++k){
        auto& p=d->longitudinal[k];add(p,"longitudinal");
        const int first=out->faces.size();
        loft(p,[k](const Strip& s){
            auto v=s.walls.value(k);
            return v.isNull()?QPolygonF{}:QPolygonF{v.p1(),v.p2()};
        });
        if(display&&!cancelled)displayLoft(*out,first,cancelled);
    }
    return out;
}
// Reclip just the edited panel against the cached hull. The regular loft
// interpolates these spans exactly as it does for a committed design.
InteriorPtr previewDeck(const ModelSnapshot& m,const Design& source,const Part& plate){
    auto d=std::make_shared<Design>();
    auto& deck=d->decks.emplaceBack(plate);
    deck.area=0;deck.center={};
    d->strips.reserve(source.strips.size());
    for(const auto& original:source.strips){
        const double a=std::max(plate.x0,original.a),b=std::min(plate.x1,original.b);
        if(b<=a)continue;
        auto& s=d->strips.emplaceBack();
        s.a=a;s.b=b;
        if(original.hull.isEmpty())continue;
        auto section=deckSection(original,plate,s.x(),source.radius);
        for(auto it=original.decks.cbegin();it!=original.decks.cend();++it){
            const auto& other=source.decks[it.key()];
            if(other.id==plate.id)continue;
            if(other.edgeHeight(s.x())<plate.edgeHeight(s.x()))checkOrder(it.value(),section.profile);
            else checkOrder(section.profile,it.value());
        }
        if(!section.span.isEmpty())s.decks.insert(0,std::move(section.span));
    }
    measureDecks(*d,std::atomic_bool{false});
    return interior(m,d,std::atomic_bool{false});
}
// Recut only the moving wall. X needs one exact hull section, while a Y
// plane can reuse the existing stations, including gaps in the loft.
InteriorPtr previewWall(const ModelSnapshot& m,const QJsonObject& general,const Design& source,Part wall,bool transverse){
    auto d=std::make_shared<Design>();
    wall.area=0;wall.center={};
    if(transverse){
        const auto lines=sliceLines(m,hullLayers(m,general),{wall.at},std::atomic_bool{false});
        bool open=false;
        addTransverse(*d,wall,stitch(lines.front(),open,std::max(1.e-8,(source.hi-source.lo)*1.e-9)));
        d->transverse.append(wall);
    }else{
        const double bound=verticalBound(source);
        d->strips.reserve(source.strips.size());
        for(const auto& original:source.strips){
            auto& s=d->strips.emplaceBack();
            s.a=original.a;s.b=original.b;
            if(!original.hull.isEmpty())clipLongitudinal(wall,s,original.hull,0,bound);
        }
        check(wall.area>eps,"纵舱壁与船壳无有效交线。");
        d->longitudinal.append(wall);
    }
    return interior(m,d,std::atomic_bool{false});
}
int Design::nearest(double x)const{
    return std::min(int(strips.size())-1,int(std::lower_bound(strips.begin(),strips.end(),x,
        [](const Strip& s,double v){return s.b<=v;})-strips.begin()));
}
QString Design::frameAt(double x)const{
    if(frames.isEmpty())return "—";
    auto it=std::upper_bound(frames.begin(),frames.end(),x+eps,[](double v,auto f){return v<f.x;});
    if(it!=frames.begin())--it;
    const double mm=1000*(x-it->x);
    return QString("FR %1").arg(it->number)+(std::abs(mm)<.0005?QString{}:
        QString(" %1 %2 mm").arg(mm<0?"−":"+").arg(std::abs(mm),0,'f',3));
}

double resolveFrame(const QVector<Frame>& frames,const QString& raw){
    static const QRegularExpression ref(R"(^FR\s*(-?\d+)(?:\s*([+-])\s*(\d+(?:\.\d+)?))?\s*(?:mm)?$)",QRegularExpression::CaseInsensitiveOption);
    const auto match=ref.match(QString(raw).replace(QChar(0x2212),'-'));
    bool ok=false;const auto no=match.captured(1).toInt(&ok);
    const qint64 index=frames.isEmpty()?-1:qint64(no)-frames.first().number;
    if(!ok||raw.size()>80||index<0||index>=frames.size())
        throw std::invalid_argument("找不到指定肋位，请检查肋号或输入毫米坐标。");
    return frames[index].x+match.captured(3).toDouble()*(match.captured(2)=="-"?-.001:.001);
}
QVector<Frame> frameList(const QJsonObject& g){
    QVector<Frame> frames;
    double x=g["origin"].toDouble();
    for(auto item:g["frames"].toArray()){
        const auto row=item.toObject();
        if(frames.isEmpty())frames.append({row["first"].toInt(),x});
        for(int i=row["first"].toInt()+1;i<=row["end"].toInt();++i){
            x+=row["pitch"].toDouble();frames.append({i,x});
        }
    }
    return frames;
}
// Cut the selected tessellated shell, including symmetric half-hulls. Never
// infer XY from the extrema of the longitudinal integration strips.
static void horizontalHull(const ModelSnapshot& m,const QMap<EntityId,bool>& layers,
                           HorizontalCut& cut,const std::atomic_bool& stop){
    const double unit=arr::metres(m);
    QVector<Facet> candidates;
    for(const auto& face:m.triangles){
        if(stop)return;
        auto layer=layers.constFind(face.layer);
        if(layer==layers.cend())continue;
        auto tri=face.vertices;
        const auto [lo,hi]=std::minmax({tri[0].z,tri[1].z,tri[2].z});
        if(cut.z<lo*unit-sectionTolerance||cut.z>hi*unit+sectionTolerance)continue;
        if(layer.value()&&tri[0].y==0&&tri[1].y==0&&tri[2].y==0)continue;
        for(auto& p:tri)p={p.x*unit,p.y*unit,p.z*unit};
        candidates<<tri;
        if(layer.value()){
            for(auto& p:tri)p.y=-p.y;
            candidates<<tri;
        }
        check(candidates.size()<=400000,"船壳剖切数据过多，请减少所选图层或降低细分精度。");
    }
    if(candidates.isEmpty())return;
    if(!section_detail::rings(candidates.constData(),candidates.constData()+candidates.size(),
                              cut.z,stop,cut.hull,CutAxis::Z))cut.hull.clear();
}
static std::shared_ptr<Design> buildImpl(const ModelSnapshot& m,const QJsonObject& g,
                                         const std::atomic_bool& stop,double sectionX,DrawingSections* deviceCuts){
    validate(g);
    auto model=std::make_shared<Design>();auto& d=*model;
    d.title=g["title"].toString().trimmed();if(d.title.isEmpty())d.title=m.name;
    d.number=g["drawing"].toString();d.revision=g["revision"].toString();
    d.principal=m.principalDimensions;
    const double unit=arr::metres(m);
    d.water=m.waterlineZ*unit;d.length=m.length*unit;d.beam=m.beam*unit;d.draft=m.draft*unit;
    d.frames=frameList(g);
    d.decks=parts(g["decks"].toArray());d.longitudinal=parts(g["longitudinal"].toArray());
    d.transverse=parts(g["transverse"].toArray());
    for(auto list:{&d.transverse,&d.longitudinal})
        std::sort(list->begin(),list->end(),[](const auto& a,const auto& b){return a.at<b.at;});
    check((1+d.decks.size())*(1+d.longitudinal.size())*(1+d.transverse.size())<=1024,
        "舱室数量过多，请减少同时贯通的舱壁和平台。");
    const auto layers=hullLayers(m,g);
    d.lo=d.bottom=1.e20;d.hi=d.top=-1.e20;
    for(const auto& f:m.triangles)if(layers.contains(f.layer)){
        if(stop)return {};
        for(auto v:f.vertices){
            d.lo=std::min(d.lo,v.x*unit);d.hi=std::max(d.hi,v.x*unit);
            d.bottom=std::min(d.bottom,v.z*unit);d.top=std::max(d.top,v.z*unit);
            d.radius=std::max(d.radius,std::abs(v.y)*unit);
        }
    }
    if(!(d.hi>d.lo+eps&&d.radius>eps&&d.top>d.bottom+eps))throw HullExtentError();
    const double length=d.hi-d.lo,tol=std::max(1.e-8,length*1.e-9);
    std::set<double> breaks{d.lo,d.hi};
    for(auto& part:d.transverse){
        check(part.at>d.lo+tol&&part.at<d.hi-tol,"横舱壁须位于船壳两端之间。");
        breaks.insert(part.at);
    }
    for(auto& part:d.longitudinal)check(std::abs(part.at)<d.radius-tol,"纵舱壁超出船壳宽度。");
    for(auto& plate:d.decks){
        check(std::isfinite(plate.width)&&plate.width>=0&&plate.width<1e6&&std::abs(plate.offset)<1e6,"请检查平台宽度与横向偏移。");
        if(plate.x0>d.lo&&plate.x0<d.hi)breaks.insert(plate.x0);
        if(plate.x1>d.lo&&plate.x1<d.hi)breaks.insert(plate.x1);
    }
    std::vector<double> cuts;
    for(auto it=std::next(breaks.begin());it!=breaks.end();++it){
        const double a=*std::prev(it),width=*it-a;
        check(width>tol,"构件边界过于接近，请统一相邻位置。");
        const int count=std::max(1,int(std::ceil(256.*width/length)));
        for(int j=0;j<count;++j){
            auto& s=d.strips.emplaceBack();
            s.a=a+width*j/count;s.b=j+1==count?*it:a+width*(j+1)/count;
            cuts.push_back(s.x());
        }
    }
    for(auto& wall:d.transverse)cuts.push_back(wall.at);
    const bool hasCut=sectionX>=d.lo&&sectionX<=d.hi;
    // At a transom use the interior limit of the section, excluding the end face.
    const double cutX=sectionX==d.hi?std::nextafter(d.hi,d.lo):sectionX;
    if(hasCut)cuts.push_back(cutX);
    std::sort(cuts.begin(),cuts.end());
    const auto lines=sliceLines(m,layers,cuts,stop);
    if(stop)return {};
    auto slice=[&](double x,bool& open){return stitch(lines[std::lower_bound(cuts.begin(),cuts.end(),x)-cuts.begin()],open,tol);};
    for(auto& s:d.strips){
        if(stop)return {};
        s.hull=slice(s.x(),s.open);d.open|=s.open;
        check(!s.hull.isEmpty(),"船壳纵向不连续，请核对所选图层。");
    }
    for(auto& wall:d.transverse){
        bool open=false;auto contour=slice(wall.at,open);
        addTransverse(d,wall,contour);
    }
    divide(d,g["rooms"].toObject(),stop);
    if(hasCut&&!stop){
        // Keep a user-selected drawing plane independent of the volume quadrature.
        // Project its cell labels from the adjacent integration strip.
        Design plane;
        plane.radius=d.radius;plane.bottom=d.bottom;plane.top=d.top;
        plane.decks=d.decks;plane.longitudinal=d.longitudinal;
        auto& cut=plane.strips.emplaceBack();
        cut.hull=slice(cutX,cut.open);
        if(!cut.hull.isEmpty()){
            cut.a=cutX-.5;cut.b=cutX+.5;
            divide(plane,{},stop);
            const auto& source=d.strips[d.nearest(cutX)];
            for(auto& cell:cut.spaces){
                cell.room=-1;
                for(const auto& item:source.spaces)
                    if(item.column==cell.column&&item.floor==cell.floor&&item.roof==cell.roof){
                        cell.room=item.room;break;
                    }
            }
            cut.a=cut.b=sectionX;
            d.section=std::move(cut);
        }
    }
    if(stop)return {};
    for(auto& plate:d.decks)check(plate.area>eps,"平台未切入船壳，请调整标高或起止位置。");
    for(auto& plate:d.longitudinal)check(plate.area>eps,"纵舱壁与船壳无有效交线。");
    if(deviceCuts&&deviceCuts->horizontal){
        horizontalHull(m,layers,*deviceCuts->horizontal,stop);
        if(stop)return {};
    }
    assign(d,m,stop,deviceCuts);
    return stop?nullptr:model;
}
std::shared_ptr<Design> build(const ModelSnapshot& m,const QJsonObject& g,const std::atomic_bool& stop,double x){
    return buildImpl(m,g,stop,x,nullptr);
}
std::shared_ptr<Design> buildDrawing(const ModelSnapshot& m,const QJsonObject& g,const std::atomic_bool& stop,
                                     double x,std::optional<double> z,DrawingSections& cuts){
    cuts={};
    if(z)cuts.horizontal.emplace().z=*z;
    return buildImpl(m,g,stop,x,&cuts);
}
}
