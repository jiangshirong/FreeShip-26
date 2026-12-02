// SPDX-License-Identifier: GPL-2.0-or-later
#include "surface_analysis.h"
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <stdexcept>

namespace {
using fs::Vec3;
Vec3 sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
double dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 unit(Vec3 a){const double n=std::hypot(a.x,a.y,a.z);return n>1e-30?Vec3{a.x/n,a.y/n,a.z/n}:Vec3{};}
quint64 edge(int a,int b){return (quint64(quint32(std::min(a,b)))<<32)|quint32(std::max(a,b));}
}
QColor gaussianColor(double value,double minimum,double maximum){
    const QColor zero("#dce8df");
    if(std::abs(value)<1e-4)return zero;
    const QColor end=value>0?QColor("#af3f2f"):QColor("#2452a0");
    const double bound=value>0?maximum:minimum;
    const double ratio=bound!=0?std::clamp(value/bound,0.,1.):0;
    const double strength=std::pow(ratio,.35);
    const auto blend=[strength](int start,int stop){return qRound(start+(stop-start)*strength);};
    return {blend(zero.red(),end.red()),blend(zero.green(),end.green()),blend(zero.blue(),end.blue())};
}
std::shared_ptr<const SurfaceAnalysis> analyzeSurface(const fs::ModelSnapshot& snapshot){
    if(!snapshot.surfaceTopology)throw std::runtime_error("Surface topology is unavailable");
    // Four cameras share one immutable analysis for a given topology and unit system.
    struct Entry {std::weak_ptr<const fs::SurfaceTopology> owner;std::weak_ptr<const SurfaceAnalysis> analysis;};
    static std::array<std::map<const fs::SurfaceTopology*,Entry>,2> caches;
    const bool imperial=snapshot.units=="imperial";
    auto& cache=caches[imperial];
    for(auto it=cache.begin();it!=cache.end();)if(it->second.owner.expired()||it->second.analysis.expired())it=cache.erase(it);else ++it;
    const auto key=snapshot.surfaceTopology.get();auto found=cache.find(key);
    if(found!=cache.end()&&found->second.owner.lock()==snapshot.surfaceTopology)if(auto old=found->second.analysis.lock())return old;
    const auto& mesh=*key;auto result=std::make_shared<SurfaceAnalysis>();auto& out=*result;
    const auto n=mesh.points.size();out.angleDefect.fill(0,n);out.normals.resize(n);out.valid.fill(true,n);
    QVector<int> incident(n),boundary(n),invalid(n);QVector<QVector<int>> fans(n);
    QVector<double> vertexAreas(n,0.);
    QVector<double> angles;
    const double pi=std::acos(-1.);
    struct Edge {
        int count=0,orientation=0;
        std::array<int,2> faces{};
        bool crease=false;
    };
    QHash<quint64,Edge> edges;
    for(const auto& crease:mesh.creases)edges[edge(crease.points[0],crease.points[1])].crease=true;
    for(int faceIndex=0;faceIndex<mesh.faces.size();++faceIndex){
        const auto& face=mesh.faces[faceIndex];
        Vec3 area{};for(int j=2;j<face.size();++j)area=add(area,cross(sub(mesh.points[face[j-1]],mesh.points[face[0]]),sub(mesh.points[face[j]],mesh.points[face[0]])));
        const bool degenerate=std::hypot(area.x,area.y,area.z)<=1e-30;
        // A twisted quad can have four polygon-edge angles that hide its
        // angular defect. Use the same diagonal as the display mesh.
        angles.fill(0.,face.size());
        for(qsizetype j=2;j<face.size();++j){
            const auto a=mesh.points[face[0]],b=mesh.points[face[j-1]],c=mesh.points[face[j]];
            const auto ab=sub(b,a),ac=sub(c,a),bc=sub(c,b),normal=cross(ab,ac);
            const double sine=std::hypot(normal.x,normal.y,normal.z);
            // Subtract reversed fan triangles for concave polygon corners.
            const double sign=dot(area,normal)<0?-1.:1.;
            // Each corner owns one third of its triangle, with the same fan sign as its angle.
            const double areaShare=sign*sine/6.;
            vertexAreas[face[0]]+=areaShare;
            vertexAreas[face[j-1]]+=areaShare;
            vertexAreas[face[j]]+=areaShare;
            angles[0]+=sign*std::atan2(sine,dot(ab,ac));
            angles[j-1]+=sign*std::atan2(sine,-dot(ab,bc));
            angles[j]+=sign*std::atan2(sine,dot(ac,bc));
        }
        for(int j=0;j<face.size();++j){const int p=face[j],prev=face[(j+face.size()-1)%face.size()],next=face[(j+1)%face.size()];
            auto& e=edges[edge(p,next)];
            if(e.count<2)e.faces[e.count]=faceIndex;
            ++e.count;
            e.orientation+=p<next?1:-1;
            fans[p].append(prev);fans[p].append(next);if(degenerate)invalid[p]=1;
            auto a=sub(mesh.points[prev],mesh.points[p]),b=sub(mesh.points[next],mesh.points[p]);
            const double la=std::hypot(a.x,a.y,a.z),lb=std::hypot(b.x,b.y,b.z);++incident[p];
            if(la<=1e-30||lb<=1e-30){invalid[p]=1;continue;}
            a={a.x/la,a.y/la,a.z/la};b={b.x/lb,b.y/lb,b.z/lb};
            out.angleDefect[p]+=angles[j]<-1e-12?angles[j]+2*pi:std::max(angles[j],0.);
            // Use actual vector addition. The old AddPoint helper incorrectly
            // clamped negative Y on normals; that would distort zebra bands.
            out.normals[p]=add(out.normals[p],unit(cross(b,a)));
        }
    }
    // Only the developability view partitions existing plate regions at creases.
    QVector<int> faceRegions(mesh.faces.size()),regionSizes(mesh.faces.size(),1);
    std::iota(faceRegions.begin(),faceRegions.end(),0);
    const auto regionRoot=[&](int face){
        while(faceRegions[face]!=face){
            faceRegions[face]=faceRegions[faceRegions[face]];
            face=faceRegions[face];
        }
        return face;
    };
    for(auto it=edges.cbegin();it!=edges.cend();++it){
        if(it->count==0)continue;
        const int a=int(it.key()>>32),b=int(quint32(it.key()));
        if(it->count==1){boundary[a]=boundary[b]=1;continue;}
        if(it->count!=2||it->orientation!=0){invalid[a]=invalid[b]=1;continue;}
        const auto [first,second]=it->faces;
        if(it->crease||mesh.plateRegions.value(first,0)!=mesh.plateRegions.value(second,0))continue;
        int left=regionRoot(first),right=regionRoot(second);
        if(left==right)continue;
        if(regionSizes[left]<regionSizes[right])std::swap(left,right);
        faceRegions[right]=left;
        regionSizes[left]+=regionSizes[right];
    }
    QVector<int> regionAtPoint(n,-1);
    QVector<bool> plateBoundary(n,false),ambiguousCrease(n,false);
    for(int i=0;i<mesh.faces.size();++i){
        const int region=faceRegions[i]=regionRoot(i);
        for(int point:mesh.faces[i]){
            if(regionAtPoint[point]<0)regionAtPoint[point]=region;
            else if(regionAtPoint[point]!=region)plateBoundary[point]=true;
        }
    }
    for(const auto& crease:mesh.creases){
        const auto [a,b]=crease.points;
        const auto it=edges.constFind(edge(a,b));
        if(it->count!=2||it->orientation!=0)continue;
        const auto [first,second]=it->faces;
        if(faceRegions[first]==faceRegions[second]){
            // The faces still meet around the end of this crease. A single
            // region color here would mix both sides of the fold.
            plateBoundary[a]=plateBoundary[b]=true;
            ambiguousCrease[a]=ambiguousCrease[b]=true;
        }
    }
    out.developableEvaluated.fill(false,n);
    QVector<ShadeClass> developability(n,ShadeClass::Unknown);
    constexpr double metersPerFoot=0.3048;
    const double toSquareMeters=imperial?metersPerFoot*metersPerFoot:1.;
    for(int p=0;p<n;++p){
        // A bow-tie vertex may have two closed fans despite manifold edges.
        const auto& fan=fans[p];QHash<int,QVector<int>> links;
        for(int j=0;j+1<fan.size();j+=2){links[fan[j]].append(fan[j+1]);links[fan[j+1]].append(fan[j]);}
        QSet<int> reached;QVector<int> pending;if(!fan.isEmpty())pending.append(fan.front());
        while(!pending.isEmpty()){int v=pending.takeLast();if(reached.contains(v))continue;reached.insert(v);for(int next:links.value(v))if(!reached.contains(next))pending.append(next);}
        if(reached.size()!=links.size())invalid[p]=1;
        out.normals[p]=unit(out.normals[p]);out.valid[p]=incident[p]>0&&!boundary[p]&&!invalid[p];
        if(boundary[p])++out.boundary;else if(incident[p]&&invalid[p])++out.invalid;
        if(out.valid[p]&&!plateBoundary[p]){
            const double areaM2=vertexAreas[p]*toSquareMeters;
            if(areaM2>0&&std::isfinite(areaM2)){
                const double curvature=std::abs(2*pi-out.angleDefect[p])/areaM2;
                if(std::isfinite(curvature)){
                    out.developableEvaluated[p]=true;
                    developability[p]=curvature<developabilityCurvatureLimit?ShadeClass::NearZero:ShadeClass::Nonzero;
                }
            }
        }
        out.angleDefect[p]=out.valid[p]?360-out.angleDefect[p]*180/pi:0;
        if(out.valid[p]){out.minimum=std::min(out.minimum,out.angleDefect[p]);out.maximum=std::max(out.maximum,out.angleDefect[p]);}
    }
    // Angle deficit needs a complete neighborhood. For display, carry nearby
    // evaluated colors to an open edge or plate seam on that side alone.
    // The extension never supplies a measurement or crosses an invalid vertex.
    struct BoundaryShade {
        QVector<int> neighbors;
        int distance=-1,count=0;
        double nonzero=0;
        quint8 classes=0;
    };
    QHash<quint64,int> boundaryIndices;
    QVector<BoundaryShade> boundaryShades;
    const auto boundaryKey=[](int region,int p){return (quint64(quint32(region))<<32)|quint32(p);};
    const auto boundaryIndex=[&](int region,int p){
        if(invalid[p]||ambiguousCrease[p]||(!boundary[p]&&!plateBoundary[p]))return -1;
        const auto key=boundaryKey(region,p);
        auto it=boundaryIndices.constFind(key);
        if(it!=boundaryIndices.cend())return it.value();
        const int index=int(boundaryShades.size());
        boundaryIndices.insert(key,index);
        boundaryShades.append(BoundaryShade{});
        return index;
    };
    for(int i=0;i<mesh.faces.size();++i){
        const auto& face=mesh.faces[i];
        const int region=faceRegions[i];
        for(int j=0;j<face.size();++j){
            const int a=face[j],b=face[(j+1)%face.size()];
            const int ia=boundaryIndex(region,a),ib=boundaryIndex(region,b);
            if(ia>=0&&ib>=0){
                boundaryShades[ia].neighbors.append(ib);
                boundaryShades[ib].neighbors.append(ia);
            }else{
                const int index=ia>=0?ia:ib;
                const int sample=ia>=0?b:a;
                if(index<0||!out.developableEvaluated[sample])continue;
                auto& shade=boundaryShades[index];
                const auto kind=developability[sample];
                shade.nonzero+=kind==ShadeClass::Nonzero;
                shade.classes|=shadeBit(kind);
                ++shade.count;
            }
        }
    }
    QVector<int> queue;
    for(int i=0;i<boundaryShades.size();++i)if(boundaryShades[i].count){
        boundaryShades[i].distance=0;
        queue.append(i);
    }
    for(int i=0;i<queue.size();++i){
        const auto& from=boundaryShades[queue[i]];
        for(int index:from.neighbors){
            auto& to=boundaryShades[index];
            if(to.distance<0){to.distance=from.distance+1;queue.append(index);}
            if(to.distance!=from.distance+1)continue;
            to.nonzero+=from.nonzero/from.count;
            to.classes|=from.classes;
            ++to.count;
        }
    }
    const auto unknown=developableDisplayColor(ShadeClass::Unknown);
    const auto nearZero=developableDisplayColor(ShadeClass::NearZero);
    const auto nonzero=developableDisplayColor(ShadeClass::Nonzero);
    const auto boundaryColor=[&](double weight){
        const auto mix=[weight](int a,int b){return qRound(a+(b-a)*weight);};
        return QColor(mix(nearZero.red(),nonzero.red()),mix(nearZero.green(),nonzero.green()),
                      mix(nearZero.blue(),nonzero.blue()));
    };
    for(int i=0;i<mesh.faces.size();++i){
        const auto& face=mesh.faces[i];
        const int region=faceRegions[i];
        for(int j=2;j<face.size();++j){
            const int indices[]{face[0],face[j-1],face[j]};
            SurfaceShadeTriangle triangle;
            const auto flat=unit(cross(sub(mesh.points[indices[1]],mesh.points[indices[0]]),
                                       sub(mesh.points[indices[2]],mesh.points[indices[0]])));
            for(int k=0;k<3;++k){
                const int p=indices[k];
                auto& v=triangle[k];
                v.normal=(mesh.types[p]==0||mesh.types[p]==2)?out.normals[p]:flat;
                const auto sign=std::abs(out.angleDefect[p])>=1e-4
                    ?(out.angleDefect[p]>0?ShadeClass::Positive:ShadeClass::Negative)
                    :ShadeClass::NearZero;
                v.gaussian=out.valid[p]?gaussianColor(out.angleDefect[p],out.minimum,out.maximum):unknown;
                v.gaussianClasses=shadeBit(out.valid[p]?sign:ShadeClass::Unknown);
                if(out.developableEvaluated[p]){
                    const auto kind=developability[p];
                    v.developable=developableDisplayColor(kind);
                    v.developableClasses=shadeBit(kind);
                }else{
                    const int index=boundaryIndices.value(boundaryKey(region,p),-1);
                    const auto* shade=index>=0?&boundaryShades[index]:nullptr;
                    v.developable=shade&&shade->count?boundaryColor(shade->nonzero/shade->count):unknown;
                    v.developableClasses=shade&&shade->count?shade->classes:shadeBit(ShadeClass::Unknown);
                }
            }
            out.triangles.append(triangle);
        }
    }
    if(out.triangles.size()!=snapshot.triangles.size())throw std::runtime_error("Analysis triangle count mismatch");
    cache[key]={snapshot.surfaceTopology,result};return result;
}
