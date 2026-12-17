#include "interior.h"
// SPDX-License-Identifier: GPL-2.0-or-later
#include "equipment_clearance.h"
#include "equipment_mount.h"
#include "equipment_shapes.h"
#include <algorithm>
#include <QMap>
#include <vector>

namespace fs::clearance {
namespace {
using namespace fs::mount;
using Tri=std::array<Vec3,3>;
constexpr double eps=1.e-8;
double sq(Vec3 v){return inner(v,v);}
double coord(Vec3 p,int k){return k==0?p.x:k==1?p.y:p.z;}
struct Bounds {
    Vec3 lo{1e100,1e100,1e100},hi{-1e100,-1e100,-1e100};
    void add(Vec3 p){
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    bool near(const Bounds& b,double d)const{
        for(int k=0;k<3;++k)
            if(coord(lo,k)>coord(b.hi,k)+d||coord(hi,k)+d<coord(b.lo,k))return false;
        return true;
    }
};
Bounds bounds(const Tri& t){Bounds b;for(auto p:t)b.add(p);return b;}
struct Match {
    Contact contact;
    double d2=1e100;
    Vec3 a,b;
    bool overlap=false;
    void test(Vec3 u,Vec3 v){
        auto d=sq(diff(u,v));
        if(d<d2){a=u;b=v;d2=d;}
    }
    void inside(Vec3 p){overlap=true;a=b=p;d2=0;}
};
Vec3 normal(const Tri& t){return crossProduct(diff(t[1],t[0]),diff(t[2],t[0]));}
bool flat(const Tri& t){return sq(normal(t))<=1e-30;}

// For disjoint triangles the closest pair is vertex/face or edge/edge.
// Separately test edges piercing face interiors, including open OBJ sheets.
void face(const Tri& t,Vec3 p,Vec3 q,bool reverse,Match& m){
    const auto n=normal(t);
    const double len=std::sqrt(sq(n));
    auto contains=[&](Vec3 v,double margin){
        for(int i=0;i<3;++i){
            const auto edge=diff(t[(i+1)%3],t[i]);
            if(inner(n,crossProduct(edge,diff(v,t[i])))<margin*len*std::sqrt(sq(edge)))return false;
        }
        return true;
    };
    const double a=inner(diff(p,t[0]),n)/len,b=inner(diff(q,t[0]),n)/len;
    const auto projection=diff(p,mul(n,a/len));
    if(a*a<m.d2&&contains(projection,-1e-12)){
        if(reverse)m.test(projection,p);else m.test(p,projection);
    }
    if(a*b<0){
        const auto hit=sum(p,mul(diff(q,p),a/(a-b)));
        if(contains(hit,-1e-12)){
            if(std::min(std::abs(a),std::abs(b))>eps&&contains(hit,eps))m.inside(hit);
            else m.test(hit,hit);
        }
    }
}
void edges(Vec3 a,Vec3 b,Vec3 c,Vec3 d,Match& m){
    const auto u=diff(b,a),v=diff(d,c),w=diff(a,c);
    double uu=sq(u),vv=sq(v),uv=inner(u,v),uw=inner(u,w),vw=inner(v,w);
    const double det=sq(crossProduct(u,v));
    auto clip=[](double x){return std::clamp(x,0.,1.);};
    double s=det>1.e-28*uu*vv?clip((uv*vw-vv*uw)/det):0;
    double t=clip((s*uv+vw)/vv);
    s=clip((t*uv-uw)/uu);
    m.test(sum(a,mul(u,s)),sum(c,mul(v,t)));
}
void compare(const Tri& a,const Tri& b,Match& m){
    for(int i=0;i<3&&!m.overlap;++i){
        face(b,a[i],a[(i+1)%3],false,m);
        face(a,b[i],b[(i+1)%3],true,m);
        for(int j=0;j<3&&m.d2>0;++j)edges(a[i],a[(i+1)%3],b[j],b[(j+1)%3],m);
    }
}

struct Box {
    Vec3 center,half;
    Frame basis;
    // Clip against the open solid. Coplanar contact on the boundary is
    // distinct from a hull facet lying entirely inside the equipment.
    bool clips(const Tri& t,Vec3& hit,Contact* detail=nullptr)const{
        std::array<Vec3,12> points{},next{};
        std::copy(t.begin(),t.end(),points.begin());
        int size=3;
        for(int k=0;k<6;++k){
            const auto n=mul(basis[k/2],k%2?1:-1);
            auto distance=[&](Vec3 p){return inner(n,diff(p,center))-coord(half,k/2)+eps;};
            int count=0;
            for(int i=0;i<size;++i){
                const auto p=points[i],q=points[(i+1)%size];
                const double a=distance(p),b=distance(q);
                if(a<=0)next[count++]=p;
                if((a<0&&b>0)||(a>0&&b<0))next[count++]=sum(p,mul(diff(q,p),a/(a-b)));
            }
            if(!count)return false;
            points=next;size=count;
        }
        hit={};for(int i=0;i<size;++i)hit=sum(hit,points[i]);
        hit=mul(hit,1./size);
        if(detail)for(int i=2;i<size;++i){
            if(detail->patches.size()>=1536){detail->truncated=true;break;}
            detail->patches.append(Tri{points[0],points[i-1],points[i]});
        }
        return true;
    }
};

struct Node {Bounds b;int begin,end,left=-1,right=-1;};
struct Body {
    std::vector<Tri> faces;
    std::vector<Node> nodes;
    std::optional<Box> box;
    bool closed=false;
    int build(int start,int end){
        Node node{{},start,end};
        for(int i=start;i<end;++i)for(auto p:faces[i])node.b.add(p);
        const int id=int(nodes.size());nodes.push_back(node);
        if(end-start>8){
            const auto extent=diff(node.b.hi,node.b.lo);
            int k=extent.x>extent.y?0:1;if(extent.z>coord(extent,k))k=2;
            int mid=(start+end)/2;
            auto key=[&](const Tri& t){return coord(t[0],k)+coord(t[1],k)+coord(t[2],k);};
            std::nth_element(faces.begin()+start,faces.begin()+mid,faces.begin()+end,
                [&](const Tri& a,const Tri& b){return key(a)<key(b);});
            nodes[id].left=build(start,mid);nodes[id].right=build(mid,end);
        }
        return id;
    }
    const Bounds& range()const{return nodes.front().b;}
    template<class F> void visit(const Bounds& b,double gap,const F& test,int i=0)const{
        const auto& n=nodes[i];
        if(!n.b.near(b,gap))return;
        if(n.left<0){
            for(int j=n.begin;j<n.end;++j)if(bounds(faces[j]).near(b,gap))test(faces[j]);
        }else{visit(b,gap,test,n.left);visit(b,gap,test,n.right);}
    }
    bool contains(Vec3 p)const{
        if(!closed||!range().near({p,p},0))return false;
        if(box){
            for(int i=0;i<3;++i)if(std::abs(inner(diff(p,box->center),box->basis[i]))>=coord(box->half,i)-eps)return false;
            return true;
        }
        // Half-ray parity only for indexed meshes with paired edges.
        // Merge shared-edge hits and exclude points on the boundary.
        std::vector<double> hits;
        bool boundary=false;
        const Vec3 dir{1,.137913,.271828};
        const auto end=sum(p,mul(dir,range().hi.x-p.x+1));
        visit({p,end},eps,[&](const Tri& t){
            auto u=diff(t[1],t[0]),v=diff(t[2],t[0]),w=diff(p,t[0]);
            auto h=crossProduct(dir,v),g=crossProduct(w,u);
            auto det=inner(u,h);if(std::abs(det)<1e-14*std::sqrt(sq(normal(t))))return;
            const double a=inner(w,h)/det,b=inner(dir,g)/det,d=inner(v,g)/det;
            if(a<-1e-10||b<-1e-10||a+b>1+1e-10)return;
            if(std::abs(d)<=eps)boundary=true;
            else if(d>eps)hits.push_back(d);
        });
        if(boundary)return false;
        std::sort(hits.begin(),hits.end());
        int count=0;double last=-1;
        for(double d:hits)if(d>last+eps){++count;last=d;}
        return count%2;
    }
};

Body makeBox(const QJsonObject& p,Vec3 lo,Vec3 hi){
    Body body;
    auto frame=axes(p);
    if(p["mirror"].toBool())frame[1]=mul(frame[1],-1);
    body.box=Box{arr::world(p,mul(sum(lo,hi),.5)),mul(diff(hi,lo),.5),frame};
    body.closed=true;
    Vec3 v[8];
    for(int i=0;i<8;++i)v[i]=arr::world(p,{i&1?hi.x:lo.x,i&2?hi.y:lo.y,i&4?hi.z:lo.z});
    for(int k=0;k<3;++k)for(int start:{0,1<<k}){
        int u=1<<((k+1)%3),w=1<<((k+2)%3);
        body.faces.push_back({v[start],v[start+u],v[start+u+w]});
        body.faces.push_back({v[start],v[start+w],v[start+u+w]});
    }
    body.build(0,12);return body;
}

// Ear clipping in the dominant projection keeps concave cutouts open.
void tessellate(Body& body,const QVector<Vec3>& v,QVector<quint32> f){
    // CAD exporters sometimes close a face explicitly, or subdivide a straight edge.
    for(int i=f.size()-1;i>=0&&f.size()>3;--i){
        if(sq(diff(v[f[i]],v[f[(i+1)%f.size()]]))<1e-24)f.removeAt(i);
    }
    if(f.size()>1024)throw std::length_error("polygon");
    for(int i=f.size()-1;i>=0&&f.size()>3;--i){
        const auto a=diff(v[f[i]],v[f[(i+f.size()-1)%f.size()]]),b=diff(v[f[(i+1)%f.size()]],v[f[i]]);
        if(inner(a,b)>=0&&sq(crossProduct(a,b))<1e-24*sq(a)*sq(b))f.removeAt(i);
    }
    if(f.size()>3){
        Vec3 n{};
        for(int i=1;i+1<f.size();++i)n=sum(n,normal({v[f[0]],v[f[i]],v[f[i+1]]}));
        if(sq(n)<1.e-30)throw std::invalid_argument("polygon");
        int k=std::abs(n.x)>std::abs(n.y)?0:1;
        if(std::abs(n.z)>std::abs(coord(n,k)))k=2;
        auto orient=[&](int a,int b,int c){return coord(normal({v[a],v[b],v[c]}),k)*(coord(n,k)<0?-1:1);};
        while(f.size()>3){
            bool found=false;
            for(int i=0;i<f.size();++i){
                auto a=f[(i+f.size()-1)%f.size()],b=f[i],c=f[(i+1)%f.size()];
                if(orient(a,b,c)<=0)continue;
                bool clear=true;
                for(auto x:f)if(x!=a&&x!=b&&x!=c&&orient(a,b,x)>=0&&orient(b,c,x)>=0&&orient(c,a,x)>=0){clear=false;break;}
                if(clear){
                    body.faces.push_back({v[a],v[b],v[c]});
                    f.removeAt(i);found=true;break;
                }
            }
            if(!found)throw std::invalid_argument("polygon");
        }
    }
    Tri t{v[f[0]],v[f[1]],v[f[2]]};
    if(flat(t))throw std::invalid_argument("degenerate");
    body.faces.push_back(t);
}

// Clip one triangle against the opposite plane and retain the common chord.
void contactLine(const Tri& a,const Tri& b,Contact& out){
    if(out.segments.size()>=1536){out.truncated=true;return;}
    const auto na=normal(a),nb=normal(b);
    if(sq(crossProduct(na,nb))<=1e-22*sq(na)*sq(nb))return;
    Vec3 first{};bool have=false;
    auto collect=[&](const Tri& t,const Tri& target,Vec3 n){
        const double length=std::sqrt(sq(n));
        for(int i=0;i<3;++i){
            auto p=t[i],q=t[(i+1)%3];
            double u=inner(diff(p,target[0]),n)/length,v=inner(diff(q,target[0]),n)/length;
            if(std::abs(u)>eps&&u*v>=0)continue;
            auto hit=std::abs(u)<=eps?p:sum(p,mul(diff(q,p),u/(u-v)));
            bool inside=true;
            for(int j=0;j<3;++j){
                const auto edge=diff(target[(j+1)%3],target[j]);
                if(inner(n,crossProduct(edge,diff(hit,target[j]))) < -eps*length*std::sqrt(sq(edge)))inside=false;
            }
            if(!inside)continue;
            if(!have){first=hit;have=true;}
            else if(sq(diff(first,hit))>eps*eps){out.segments.append(std::array<Vec3,2>{first,hit});return true;}
        }
        return false;
    };
    if(!collect(a,b,nb))collect(b,a,na);
}
void detail(const Body& solid,const Tri& t,const Bounds& box,Match& m){
    if(!solid.range().near(box,eps)||m.contact.truncated)return;
    Vec3 unused;
    if(solid.box)solid.box->clips(t,unused,&m.contact);
    solid.visit(box,eps,[&](const Tri& other){contactLine(t,other,m.contact);});
}
struct Object {QString id;int side=-1;std::vector<Body> bodies;Bounds b;};
void inspect(const Body& solid,const Tri& t,const Bounds& b,double gap,Match& m){
    if(!solid.range().near(b,gap)||m.overlap)return;
    Vec3 hit;
    if(solid.box){
        if(solid.box->clips(t,hit)){m.inside(hit);return;}
    }else if(solid.closed){
        auto center=mul(sum(sum(t[0],t[1]),t[2]),1./3);
        if(solid.contains(center)){m.inside(center);return;}
    }
    solid.visit(b,gap,[&](const Tri& other){if(!m.overlap)compare(other,t,m);});
}
void inspect(const Body& a,const Body& b,double gap,Match& m,const std::atomic_bool& stop){
    if(m.overlap||!a.range().near(b.range(),gap))return;
    if(a.box&&b.contains(a.box->center)){m.inside(a.box->center);return;}
    if(b.box&&a.contains(b.box->center)){m.inside(b.box->center);return;}
    for(auto& t:b.faces){
        if(m.overlap||stop)return;
        inspect(a,t,bounds(t),gap,m);
    }
    // Detect containment in the other direction, including disconnected shells.
    if(!b.closed)return;
    for(auto& t:a.faces){
        if(m.overlap||stop)return;
        Vec3 p;
        if(b.box){
            if(b.box->clips(t,p))m.inside(p);
        }else{
            p=mul(sum(sum(t[0],t[1]),t[2]),1./3);
            if(b.contains(p))m.inside(p);
        }
    }
    // Coincident closed skins can share every boundary sample without
    // crossing. A common interior point distinguishes them from mere contact.
    if(!a.box&&!b.box&&a.closed&&m.d2<=eps*eps){
        for(auto& t:a.faces){
            if(stop)return;
            const auto center=mul(sum(sum(t[0],t[1]),t[2]),1./3);
            const auto n=normal(t);
            for(double sign:{-1.,1.}){
                auto p=sum(center,mul(n,sign*4*eps/std::sqrt(sq(n))));
                if(a.contains(p)&&b.contains(p)){m.inside(p);return;}
            }
        }
    }
}

std::array<Vec3,8> boxCorners(const Box& box){
    std::array<Vec3,8> corners;
    for(int i=0;i<8;++i){
        corners[i]=box.center;
        for(int k=0;k<3;++k)corners[i]=sum(corners[i],mul(box.basis[k],(i&(1<<k)?1:-1)*coord(box.half,k)));
    }
    return corners;
}

std::vector<Object> geometry(const ModelSnapshot& model,const std::atomic_bool& cancelled,Report& result,bool index,QStringList* issues=nullptr){
    const auto parts=model.arrangement["parts"].toObject(),types=model.arrangement["types"].toObject();
    result.devices=int(parts.size());
    std::vector<Object> objects;
    size_t budget=2000000;
    for(auto it=parts.begin();it!=parts.end();++it){
        if(cancelled)return {};
        const auto p=it.value().toObject(),t=types[p["type"].toString()].toObject();
        const double l=t["length"].toDouble(),w=t["width"].toDouble(),h=t["height"].toDouble();
        auto& item=objects.emplace_back();item.id=it.key();
        if(t["shape"]=="mesh"){
            auto& body=item.bodies.emplace_back();
            arr::EquipmentMesh mesh;
            try{mesh=arr::EquipmentMesh::decode(t["mesh"].toString());}
            catch(const std::invalid_argument&){
                if(issues){issues->append(p["name"].toString());continue;}
                Finding row{};row.device=it.key();row.kind=Kind::Mesh;
                row.a=row.b=arr::world(p,{0,0,0});
                throw GeometryError(std::move(row));
            }
            QVector<Vec3> vertices;
            for(auto v:mesh.points)vertices.append(arr::world(p,{v[0]*l,v[1]*w,v[2]*h}));
            QHash<quint64,int> counts;
            for(auto& f:mesh.faces){
                if(cancelled)return {};
                if(size_t(f.size()-2)>budget)throw std::length_error("mesh");
                budget-=f.size()-2;
                for(int i=0;i<f.size();++i){
                    auto u=f[i],v=f[(i+1)%f.size()];
                    ++counts[(quint64(std::min(u,v))<<32)|std::max(u,v)];
                }
                try{tessellate(body,vertices,f);}
                catch(const std::invalid_argument& e){
                    if(issues){issues->append(p["name"].toString());body.faces.clear();break;}
                    Finding row{};row.device=it.key();
                    row.kind=QString::fromUtf8(e.what())=="degenerate"?Kind::Degenerate:Kind::Polygon;
                    Vec3 center{};
                    for(int i=0;i<f.size();++i){
                        auto a=vertices[f[i]],b=vertices[f[(i+1)%f.size()]];
                        row.contact.segments.append(std::array<Vec3,2>{a,b});
                        center=sum(center,a);
                    }
                    row.a=row.b=mul(center,1./f.size());
                    throw GeometryError(std::move(row));
                }
            }
            body.closed=std::all_of(counts.cbegin(),counts.cend(),[](int n){return n==2;});
            if(!body.closed)++result.openMeshes;
            if(index)body.build(0,int(body.faces.size()));
        }else arr::equipmentBoxes(t,[&](double x,double y,double z,double dx,double dy,double dz,QColor){
            item.bodies.push_back(makeBox(p,{x*l,y*w,z*h},{(x+dx)*l,(y+dy)*w,(z+dz)*h}));
        });
        if(index)for(auto& b:item.bodies){item.b.add(b.range().lo);item.b.add(b.range().hi);}
        const auto settings=t["service"].toObject();
        for(int i=0;i<6;++i){
            const double distance=settings[sides[i]].toDouble();
            if(distance<=0)continue;
            double lo[]{-.5*l,-.5*w,0},hi[]{.5*l,.5*w,h};
            int k=i/2;
            if(i%2){lo[k]=hi[k];hi[k]+=distance;}
            else{hi[k]=lo[k];lo[k]-=distance;}
            if(lo[0]>=hi[0]||lo[1]>=hi[1]||lo[2]>=hi[2]){
                if(issues){issues->append(p["name"].toString());continue;}
                Finding row{};row.device=it.key();row.kind=Kind::Reserve;row.side=i;
                row.a=row.b=arr::world(p,{(lo[0]+hi[0])/2,(lo[1]+hi[1])/2,(lo[2]+hi[2])/2});
                throw GeometryError(std::move(row));
            }
            auto& space=objects.emplace_back();space.id=it.key();space.side=i;
            space.bodies.push_back(makeBox(p,{lo[0],lo[1],lo[2]},{hi[0],hi[1],hi[2]}));
            space.b=space.bodies.front().range();++result.spaces;
        }
    }
    return objects;
}
}

QMap<QString,Geometry> drawingGeometry(const ModelSnapshot& model,const std::atomic_bool& stop,QStringList* issues){
    Report ignored;
    QMap<QString,Geometry> output;
    for(const auto& obj:geometry(model,stop,ignored,false,issues)){
        auto& g=output[obj.id];
        for(auto& body:obj.bodies){
            if(obj.side>=0)g.spaces.append(boxCorners(*body.box));
            else for(auto& t:body.faces)g.solid.append(t);
        }
    }
    return output;
}

Report check(const ModelSnapshot& model,double minimum,const std::atomic_bool& cancelled){
    Report result;
    auto objects=geometry(model,cancelled,result,true);
    if(cancelled)return {};
    const double gap=minimum+eps;
    auto record=[&](const Object& a,const QString& other,EntityId layer,const Match& match){
        Kind kind;
        const double distance=std::sqrt(match.d2);
        if(a.side>=0){if(!match.overlap)return;kind=Kind::Blocked;}
        else if(match.overlap)kind=other.isEmpty()?Kind::Crossing:Kind::Overlap;
        else if(distance<=eps)kind=Kind::Touch;
        else if(distance+1e-10<minimum)kind=Kind::Gap;
        else return;
        if(result.rows.size()>=5000)throw std::length_error("findings");
        Finding row{kind,a.id,other,layer,a.side,distance,match.a,match.b,{},match.contact};
        if(a.side>=0)row.reserved=boxCorners(*a.bodies.front().box);
        result.rows.append(row);
    };
    // Sweep complete objects along vessel X. A pair of empty service
    // spaces may be shared; only installed geometry can obstruct a space.
    std::stable_sort(objects.begin(),objects.end(),[](auto& a,auto& b){return a.b.lo.x<b.b.lo.x;});
    for(size_t i=0;i<objects.size();++i)for(size_t j=i+1;j<objects.size();++j){
        if(cancelled)return {};
        auto* a=&objects[i];auto* b=&objects[j];
        if(b->b.lo.x>a->b.hi.x+gap)break;
        if(a->id==b->id||(a->side>=0&&b->side>=0))continue;
        if(b->side>=0)std::swap(a,b);
        const double limit=a->side>=0?eps:gap;
        if(!a->b.near(b->b,limit))continue;
        Match m;
        for(auto& left:a->bodies)for(auto& right:b->bodies)inspect(left,right,limit,m,cancelled);
        if(m.overlap)for(auto& left:a->bodies)for(auto& right:b->bodies){
            for(auto& t:right.faces){
                if(cancelled)return {};
                detail(left,t,bounds(t),m);
                if(m.contact.truncated)break;
            }
            if(right.box)for(auto& t:left.faces){
                if(cancelled)return {};
                Vec3 unused;right.box->clips(t,unused,&m.contact);
                if(m.contact.truncated)break;
            }
        }
        record(*a,b->id,0,m);
    }

    // Stream the actual subdivision once, without duplicating the hull mesh.
    const double scale=arr::metres(model);
    QSet<EntityId> symmetric;
    for(auto& l:model.layers)if(l.symmetric)symmetric.insert(l.id);
    std::vector<QMap<EntityId,Match>> matches(objects.size());
    bool anySurface=false;
    for(auto& facet:model.triangles){
        if(cancelled)return {};
        auto t=facet.vertices;
        for(auto& p:t)p=mul(p,scale);
        if(flat(t))continue;
        anySurface=true;
        const bool mirror=symmetric.contains(facet.layer)&&(t[0].y||t[1].y||t[2].y);
        for(int copy=0;copy<=(mirror?1:0);++copy){
            if(copy)for(auto& p:t)p.y=-p.y;
            const auto b=bounds(t);
            for(size_t i=0;i<objects.size();++i){
                auto& obj=objects[i];
                if(obj.b.lo.x>b.hi.x+gap)break;
                const double limit=obj.side>=0?eps:gap;
                if(!obj.b.near(b,limit))continue;
                auto& m=matches[i][facet.layer];
                for(auto& body:obj.bodies){inspect(body,t,b,limit,m);detail(body,t,b,m);}
            }
        }
    }
    const auto layout=model.arrangement.value("general").toObject();
    if(ga::hasPanels(layout)){
        auto plan=ga::build(model,layout,cancelled,model.minimum.x*scale);
        if(!plan||cancelled)return {};
        const auto scene=ga::interior(model,plan,cancelled,false);
        std::vector<QMap<QString,Match>> panels(objects.size());
        for(auto& face:scene->faces){
            if(cancelled)return {};
            auto test=[&](Vec3 a,Vec3 b,Vec3 c){
                std::array<Vec3,3> tri{a,b,c};
                if(flat(tri))return;
                auto box=bounds(tri);
                for(size_t i=0;i<objects.size();++i){
                    auto& obj=objects[i];
                    if(obj.b.lo.x>box.hi.x+gap)break;
                    const double limit=obj.side>=0?eps:gap;
                    if(!obj.b.near(box,limit))continue;
                    auto& hit=panels[i][face.id];
                    for(auto& body:obj.bodies){inspect(body,tri,box,limit,hit);detail(body,tri,box,hit);}
                }
            };
            const auto& v=face.vertices;
            if(!face.edge){
                const int n=v.size();
                for(int j=1;j<n/2;++j){
                    test(v[j-1],v[j],v[n-j]);test(v[j],v[n-1-j],v[n-j]);
                }
            }else{
                // Odd-even scan conversion avoids false contacts in concave frames.
                QVector<double> levels;
                for(auto pt:v)levels<<pt.z;
                std::sort(levels.begin(),levels.end());
                for(int j=1;j<levels.size();++j){
                    auto z=levels[j-1],top=levels[j];if(top-z<1e-10)continue;
                    QVector<QPair<double,double>> spans;
                    for(int k=0;k<v.size();++k){
                        auto a=v[k],b=v[(k+1)%v.size()];
                        if(a.z>b.z)std::swap(a,b);
                        if(a.z>z||b.z<top)continue;
                        auto y=[&](double h){return a.y+(h-a.z)*(b.y-a.y)/(b.z-a.z);};
                        spans.append({y(z),y(top)});
                    }
                    std::sort(spans.begin(),spans.end());
                    for(int k=1;k<spans.size();k+=2){
                        double x=v[0].x;
                        auto a=spans[k-1],b=spans[k];
                        test({x,a.first,z},{x,b.first,z},{x,a.second,top});
                        test({x,b.first,z},{x,b.second,top},{x,a.second,top});
                    }
                }
            }
        }
        for(size_t i=0;i<objects.size();++i)
            for(auto j=panels[i].cbegin();j!=panels[i].cend();++j)record(objects[i],j.key(),0,j.value());
    }
    result.noSurface=!anySurface;
    for(size_t i=0;i<objects.size();++i)
        for(auto it=matches[i].cbegin();it!=matches[i].cend();++it)record(objects[i],{},it.key(),it.value());
    std::stable_sort(result.rows.begin(),result.rows.end(),[](auto& a,auto& b){
        return a.kind==b.kind?a.metres<b.metres:a.kind<b.kind;
    });
    return result;
}
}
