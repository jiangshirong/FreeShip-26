// GPL-2.0-or-later. Adapted from FREE!ship (Martijn van Engeland, 2005),
// Plus (Timoshenko V.F., Mark Malakanov), FreeHydrostaticCalc, FreeIntersection
// and FreeSubdivisionLayer. The bounded equilibrium solver follows the 2026
// HydrostaticsEngine adapter, not the original unchecked Balance routine.
#include "hydrostatics.h"
#include "legacy_stability.h"
#include "core/layer_scope.h"
#include "core/loading_cases.h"
#include "geometry_input.h"
#include "fbm_text.h"
#include "native/sections.h"
#include <clipper2/clipper.engine.h>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QStringList>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <QJsonDocument>

namespace fs::document {
namespace {
using namespace native_geometry;
constexpr double Pi=3.1415926535897932384626433832795;
double radians(double degrees) { return degrees*(Pi/180); }
QJsonArray summarizeRightingArms(const QJsonArray& rows) {
    using Sample = std::pair<double,double>;
    std::map<std::pair<QString,double>,std::vector<Sample>> cases;
    for(const auto& entry:rows){
        const auto row=entry.toObject();
        if(row["heel"].toDouble()<0)continue;
        cases[{row["case_name"].toString(),row["target_displacement"].toDouble()}]
            .emplace_back(row["heel"].toDouble(),row["gz"].toDouble(std::numeric_limits<double>::quiet_NaN()));
    }
    QJsonArray summaries;
    for(const auto& [condition,samples]:cases){
        QJsonObject summary{{"case_name",condition.first},{"target_displacement",condition.second}};
        auto peak=samples.end();
        for(auto i=samples.begin();i!=samples.end();++i)
            if(std::isfinite(i->second)&&(peak==samples.end()||i->second>peak->second))peak=i;
        if(peak==samples.end())continue;
        summary["sampled_max_gz"]=peak->second;
        summary["sampled_max_gz_heel"]=peak->first;
        for(auto i=peak;std::next(i)!=samples.end();++i){
            const auto [a,ga]=*i;
            const auto [b,gb]=*std::next(i);
            if(!std::isfinite(gb))break;
            if(ga>0&&gb<=0){
                summary["vanishing_angle"]=a+(b-a)*ga/(ga-gb);
                break;
            }
        }
        const auto band=[&](double lower,double upper,const char* key){
            double area=0,covered=lower;
            for(size_t i=1;i<samples.size()&&covered<upper;++i){
                const auto [a,ga]=samples[i-1];
                const auto [b,gb]=samples[i];
                if(b<=covered||a>=upper)continue;
                if(a>covered||!std::isfinite(ga)||!std::isfinite(gb))return;
                const double end=std::min(b,upper);
                const auto arm=[&](double x){return ga+(gb-ga)*((x-a)/(b-a));};
                area+=.5*(arm(covered)+arm(end))*radians(end-covered);
                covered=end;
                if(upper==30&&covered==upper)summary["gz_at_30"]=arm(upper);
            }
            if(covered==upper)summary[key]=area;
        };
        band(0,30,"gz_area_0_30");band(0,40,"gz_area_0_40");band(30,40,"gz_area_30_40");
        summaries.append(summary);
    }
    return summaries;
}
[[noreturn]] void bad(const char *message) { throw std::runtime_error(message); }
struct FloatLimit:std::runtime_error { using std::runtime_error::runtime_error; };
struct MassConvergence:std::runtime_error { using std::runtime_error::runtime_error; };
struct Cancelled:std::runtime_error { using std::runtime_error::runtime_error; };
struct Job {
    QString cancelFile;
    QElapsedTimer clock;
    int evaluations=0,sections=0,cacheHits=0,areaEvaluations=0;
    QJsonObject auxiliaryFamilyMs;
    bool timeLimit=true;
    explicit Job(QString path,bool limited=true):cancelFile(std::move(path)),timeLimit(limited) { clock.start(); }
    void check() const {
        if (!cancelFile.isEmpty() && QFileInfo::exists(cancelFile)) throw Cancelled("计算已取消。");
        if (timeLimit && clock.elapsed()>120000) throw Cancelled("计算超过两分钟，已停止；请减少工况数量。");
    }
};
double number(const QJsonObject &o,const char *key,double low,double high) {
    auto v=o[key];double n=v.toDouble();
    if (!v.isDouble() || !std::isfinite(n) || n<low || n>high) bad("缺少数值或数值超出允许范围。");
    return n;
}
std::vector<double> numbers(const QJsonObject &o,const char *key,double low,double high,int limit) {
    if (!o[key].isArray()) bad("缺少计算列表。");
    auto a=o[key].toArray();if (a.isEmpty() || a.size()>limit) bad("计算列表长度超出范围。");
    std::vector<double> out;
    for (auto v:a) {
        double n=v.toDouble();
        if (!v.isDouble() || !std::isfinite(n) || n<low || n>high || (!out.empty() && n<=out.back())) bad("计算列表必须在允许范围内严格递增。");
        out.push_back(n);
    }
    return out;
}
double finite(double n) { if (!std::isfinite(n)) bad("计算结果不是有限数，请检查模型。");return n; }
QJsonArray json(Vec3 p) { return {finite(p.x),finite(p.y),finite(p.z)}; }
QJsonArray json(const Plane &p) { QJsonArray a;for (float n:p.coefficients()) a.append(finite(n));return a; }
void bounds(Vec3 p,Vec3 &low,Vec3 &high) {
    low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
    high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
}
struct Read {
    QByteArray bytes;qsizetype at=0;
    QByteArray take(qsizetype n) { if (n<0 || n>bytes.size()-at) bad("Truncated hydrostatic settings");auto b=bytes.mid(at,n);at+=n;return b; }
    int integer() { auto b=take(4);return qFromLittleEndian<qint32>(b.constData()); }
    float real() { quint32 bits=quint32(integer());float n;std::memcpy(&n,&bits,4);return n; }
    bool flag() { return take(1)[0]!=0; }
    QByteArray string() { return take(integer()); }
    std::vector<float> list() { int n=integer();if (n<0 || n>Fbm::MaximumCollectionItems) bad("Invalid hydrostatic list");std::vector<float> a;for(int i=0;i<n;++i)a.push_back(real());return a; }
};
struct Settings {
    DocumentGeometrySettings geometry;
    QByteArray name;
    float start=0,end=1,step=.1f,trim=0,vcg=1,minMass=0,maxMass=1,massStep=.1f;
    bool freeTrim=true,increments=true;
    std::vector<float> angles{0,2,5,10,15,20,30,40,50,60,70,80,90,100,110,120,130,140,150},masses,trims{0};
    std::vector<Plane> stations,waterlines;
    explicit Settings(const Fbm &source):geometry(documentGeometrySettings(source)) {
        Read r{source.blockBytes("project_settings")};const int v=source.version();
        if(v>=2) { name=r.string();r.string();r.take(30);if(v>=6)r.take(5);if(v>=7)r.take(1);r.string();r.string(); }
        if(v>=16) { r.take(4);if(r.flag()) {r.take(8);r.take(r.integer());} }
        if(v>=18)r.take(1);
        if(v>=20) { start=r.real();end=r.real();step=r.real();trim=r.real();masses=r.list();minMass=r.real();maxMass=r.real();massStep=r.real();increments=r.flag();angles=r.list();trims=r.list();freeTrim=r.flag();vcg=r.real(); }
        if(v>=37)r.flag();if(v>=39)r.flag(); // Historical FBM option. Auxiliary reports are now explicitly requested.
        const auto readSections=[&](const char* block,std::vector<Plane>& planes){
        r={source.blockBytes(block)};const int count=r.integer();
        for(int i=0;i<count;++i) {
            const int kind=r.integer();if(v>=11)r.flag();
            const float a=r.real(),b=r.real(),c=r.real(),d=r.real();planes.emplace_back(a,b,c,d);
            r.flag();const int splines=r.integer();const int dimensions=v>=6 && kind>=1 && kind<=3 ? 2:3;
            for(int j=0;j<splines;++j)r.take(qsizetype(r.integer())*(dimensions*4+1));
        }};
        readSections("stations",stations);readSections("waterlines",waterlines);
    }
};
struct Rotation {
    float ch,sh,ct,st,keel;
    Rotation(float heel,float trim,float length,float z):keel(z) {
        // Keep the stored Single trim angle and direction convention.
        const float trimAngle=float(std::atan((-trim*std::cos(radians(heel)))/length)*180/Pi);
        ch=float(std::cos(radians(-heel)));sh=float(std::sin(radians(-heel)));
        ct=float(std::cos(radians(-trimAngle)));st=float(std::sin(radians(-trimAngle)));
    }
    Vec3 operator()(Vec3 p) const {
        p.z-=keel;
        return {p.x*ct+(p.y*sh+p.z*ch)*st,p.y*ch-p.z*sh,-p.x*st+(p.y*sh+p.z*ch)*ct};
    }
};
enum class Section { Station,Buttock,Waterline };
struct Area { float value=0;Vec3 cog{};float ix=0,iy=0; };
// Double intermediates for oriented polygon integrals. Input vertices remain
// the exact stored subdivision mesh; no spline fitting or resampling is used.
struct CutPoint { double x=0,y=0,z=0; };
struct CutSegment { CutPoint a,b; size_t root; bool checkRing=false; };
CutPoint mix(CutPoint a,CutPoint b,double t) {return {a.x+t*(b.x-a.x),a.y+t*(b.y-a.y),a.z+t*(b.z-a.z)};}
double evaluate(const Plane& p,CutPoint v) {const auto& n=p.coefficients();return n[0]*v.x+n[1]*v.y+n[2]*v.z+n[3];}
struct Volume {
    float value=0,mass=0,wetted=0,draft=0;
    Vec3 buoyancy{},subMin{},subMax{},wlMin{},wlMax{};
};
}

struct Hydrostatics::Impl {
    Settings settings;
    QJsonObject presentationRow;
    QJsonObject presentationResult,presentationVisibility,presentationContext;
    std::map<QString,QByteArray> meshSource;
    QJsonObject meshOrder;
    static std::map<QString,QByteArray> meshInputs(const Fbm &source) {
        std::map<QString,QByteArray> out;
        for(const char *key:{"header","layers","control_points","control_edges","control_faces"})out[key]=source.blockBytes(key);
        if(source.version()>=12) {
            out["control_curves"]=source.blockBytes("control_curves");
            out["curve_visibility"]=source.blockBytes("visibility").mid(18,1);
        }
        return out;
    }
    static QJsonObject orderInputs(const QJsonObject &bindings) {
        return {{"faces",bindings["faces"]},{"layer_faces",bindings["layer_faces"]}};
    }
    GeometryInput input;
    SubdivisionSurface surface;
    const SubdivisionLevel &mesh;
    SectionIndex index;
    std::vector<size_t> faces;
    struct Vertex { Vec3 point;bool leak; };
    std::vector<Vertex> vertices;
    Vec3 minimum{},maximum{};
    float keel=0;
    bool asymmetric=false,prepared=false;
    QString encoding;
    QString layerNamePrefix;
    QJsonObject principalDimensions;
    double buildMs=0;
    std::map<std::array<float,4>,std::vector<CutSegment>> fullCuts;
    size_t fullCutSegments=0;
    std::map<std::pair<std::array<float,4>,bool>,Area> projections;
    std::map<std::array<float,3>,QJsonObject> singleResults;
    std::map<QString,QJsonObject> auxiliaryResults;
    std::map<float,Volume> auxiliaryVolumes;
    // Exact stored plane / rotation values only; never quantize a solver key.
    std::map<std::array<float,6>,Volume> balanceVolumes;
    std::map<QByteArray,QJsonArray> crossResults;
    // One recent draft series, separate from the bounded single-row cache.
    QByteArray draftTableKey;
    QJsonArray draftTable;
    std::map<std::pair<std::array<float,4>,std::array<float,4>>,double> auxiliaryAreas;
    std::vector<std::vector<size_t>> layerFaces;
    bool scoped=false;
    static native_geometry::GeometryInput scopedGeometry(const Fbm& source,const QJsonObject& bindings,const QJsonValue& ids){
        auto geometry=documentGeometry(source);
        const auto keys=bindings["layers"].toArray();
        fs::setHydroLayerFlags(geometry,keys,fs::readLayerScope(ids,keys));
        return geometry;
    }
    explicit Impl(const Fbm &source,const QJsonObject &bindings,const QJsonValue& selection)
        :settings(source),input(scopedGeometry(source,bindings,selection)),surface(input),mesh(surface.level(input.desiredLevel)),index(input,mesh),scoped(!selection.isUndefined()) {
        meshSource=meshInputs(source);meshOrder=orderInputs(bindings);
        encoding=bindings.value("fbm_encoding").toString("cp1252");
        layerNamePrefix=bindings.value("layer_name_prefix").toString("Layer");
        principalDimensions=source.calculationParameters()["principal_dimensions"].toObject();
        // Layer / control-face / child order is part of Single accumulation.
        std::map<qint64,size_t> ids;auto faceIds=bindings["faces"].toArray(),orders=bindings["layer_faces"].toArray();
        for(qsizetype i=0;i<faceIds.size();++i)ids.emplace(faceIds[i].toInteger(),size_t(i));
        std::vector<std::vector<size_t>> children(input.faces.size());
        layerFaces.resize(input.layers.size());
        for(size_t f=0;f<mesh.faces.size();++f){children[mesh.faces[f].rootControlFace].push_back(f);layerFaces.at(mesh.faces[f].layer).push_back(f);}
        for(size_t l=0;l<input.layers.size();++l) if(input.layers[l].useInHydrostatics) {
            const auto firstFace=faces.size();
            if(l<size_t(orders.size())) {
                for(auto id:orders[qsizetype(l)].toArray()) {
                    auto found=ids.find(id.toInteger());if(found==ids.end())bad("Invalid hydrostatic face order");
                    const auto &child=children[found->second];faces.insert(faces.end(),child.begin(),child.end());
                }
            } else for(size_t f=0;f<mesh.faces.size();++f)if(mesh.faces[f].layer==l)faces.push_back(f);
            if(faces.size()>firstFace && !input.layers[l].symmetric)asymmetric=true;
        }
        bool first=true;
        for(auto f:faces)for(auto p:mesh.faces[f].points) {
            auto v=mesh.points[p].position;
            if(first) {minimum=maximum=v;first=false;} else bounds(v,minimum,maximum);
        }
        keel=first?mesh.minimum.z:minimum.z;
    }
    void prepare(Job &job) {
        if(prepared)return;
        // Topological edge counts cannot see separate copies of the same
        // surface (including a full hull with its mirror flag left on).
        // Reject exact coincident non-degenerate faces before integrating;
        // a coefficient threshold cannot distinguish these from valid hulls.
        // Use coordinates without rounding: nearby hulls must remain distinct.
        std::set<std::vector<std::array<float,3>>> physicalFaces;
        size_t checked=0;
        for(auto f:faces) {
            if(++checked%1024==0)job.check();
            const auto& face=mesh.faces[f];
            for(int mirror=0;mirror<(input.layers[face.layer].symmetric?2:1);++mirror) {
                std::vector<std::array<float,3>> points;points.reserve(face.points.size());
                for(auto p:face.points) {
                    const auto v=mesh.points[p].position;
                    points.push_back({v.x,mirror?-v.y:v.y,v.z});
                }
                std::sort(points.begin(),points.end());
                points.erase(std::unique(points.begin(),points.end()),points.end());
                bool nondegenerate=false;
                for(size_t i=2;i<points.size()&&!nondegenerate;++i) {
                    std::array<double,3> a,b;
                    for(int j=0;j<3;++j){a[j]=double(points[1][j])-points[0][j];b[j]=double(points[i][j])-points[0][j];}
                    nondegenerate=a[1]*b[2]!=a[2]*b[1] || a[2]*b[0]!=a[0]*b[2] || a[0]*b[1]!=a[1]*b[0];
                }
                if(nondegenerate&&!physicalFaces.insert(std::move(points)).second)
                    bad("参与静水力计算的船面存在重合面。请检查重复船面及图层对称设置。");
            }
        }
        std::vector<unsigned> masks(mesh.points.size(),0),faceMasks(mesh.faces.size(),0);
        for(auto f:faces) {
            unsigned mask=input.layers[mesh.faces[f].layer].symmetric?3:1;faceMasks[f]=mask;
            for(auto p:mesh.faces[f].points)masks[p]|=mask;
        }
        std::vector<std::array<bool,2>> leaks(mesh.points.size(),{false,false});
        for(const auto &e:mesh.edges) {
            int count[2]{},orientation[2]{};
            for(auto f:e.faces){
                int direction=0;
                if(faceMasks[f]){const auto& loop=mesh.faces[f].points;
                    for(size_t i=0;i<loop.size();++i){auto a=loop[i],b=loop[(i+1)%loop.size()];
                        if(a==e.points[0]&&b==e.points[1])direction=1;
                        if(a==e.points[1]&&b==e.points[0])direction=-1;
                    }
                }
                for(int side=0;side<2;++side)if(faceMasks[f]&(1u<<side)){++count[side];orientation[side]+=direction;}
            }
            bool seam=std::abs(mesh.points[e.points[0]].position.y)<=1e-4 && std::abs(mesh.points[e.points[1]].position.y)<=1e-4 && count[0]==1 && count[1]==1;
            for(int side=0;side<2;++side) {
                if(count[side]>2)bad("参与计算的船体有非流形边，无法确定封闭体积。");
                if(count[side]==2 && orientation[side]!=0)bad("参与静水力计算的相邻面朝向不一致。");
                if(count[side]==1 && !seam)for(auto p:e.points)leaks[p][side]=true;
            }
        }
        std::vector<Vertex> result;
        for(size_t p=0;p<masks.size();++p) {
            if(p%1024==0)job.check();
            for(int side=0;side<2;++side)if(masks[p]&(1u<<side)) {
                auto point=mesh.points[p].position;if(side)point.y=-point.y;result.push_back({point,leaks[p][side]});
            }
        }
        vertices=std::move(result);prepared=true;
    }
    void projectedBounds(Vec3 normal,double &lo,double &hi,double &leak,Job &job) {
        prepare(job);lo=1e300;hi=-1e300;leak=1e300;
        for(const auto &v:vertices) {
            double n=double(v.point.x)*normal.x+double(v.point.y)*normal.y+double(v.point.z)*normal.z;
            lo=std::min(lo,n);hi=std::max(hi,n);if(v.leak)leak=std::min(leak,n);
        }
        if(hi<=lo)bad("参与静水力计算的船体没有有效体积范围。");
    }
    Plane waterline(float draft,float heel,float trim) const {
        const auto length=settings.geometry.length;
        Vec3 a{0,0,float(keel+(draft-.5f*trim))},b{length,0,float(keel+(draft+.5f*trim))};
        Vec3 c{length,float(std::cos(radians(-heel))),float(keel+(draft+.5f*trim)-std::sin(radians(-heel)))};
        return Plane::fromPoints(a,b,c);
    }
    Volume volume(const Plane &plane,float heel,float trim,bool detailed,Job &job,bool waterlineOnly=false,const Rotation* attitude=nullptr) {
        job.check();++job.evaluations;
        prepare(job);
        for(const auto &v:vertices)if(v.leak && plane.evaluate(v.point)<-1e-7)bad("水线以下有漏点。");
        const auto &n=plane.coefficients();const double norm=double(n[0])*n[0]+double(n[1])*n[1]+double(n[2])*n[2];
        if(norm<=0)bad("水线平面无效。");
        const double offset=-double(n[3])/norm;const CutPoint origin{offset*n[0],offset*n[1],offset*n[2]};
        const Rotation rotate=attitude?*attitude:Rotation(heel,trim,settings.geometry.length,keel);
        Volume out;out.draft=1000;bool submerged=false,firstSub=true,firstWl=true;
        // The equilibrium residual must not be dominated by Single rounding
        // over thousands of triangles. Round only the published result, never
        // intermediate clipped coordinates, tetrahedra or first moments.
        double value=0,mx=0,my=0,mz=0,wetted=0;
        std::vector<CutPoint> polygon;polygon.reserve(8);
        auto check=[&](CutPoint point,double side) {
            if(!detailed)return;
            const auto p=rotate({float(point.x),float(point.y),float(point.z)});
            if(!waterlineOnly){if(firstSub) {out.subMin=out.subMax=p;firstSub=false;} else bounds(p,out.subMin,out.subMax);}
            if(side>-1e-7 && side<1e-7) {
                if(firstWl) {out.wlMin=out.wlMax=p;firstWl=false;} else bounds(p,out.wlMin,out.wlMax);
            }
        };
        auto triangle=[&](CutPoint a,CutPoint b,CutPoint c) {
            a={a.x-origin.x,a.y-origin.y,a.z-origin.z};b={b.x-origin.x,b.y-origin.y,b.z-origin.z};c={c.x-origin.x,c.y-origin.y,c.z-origin.z};
            const double v=(a.z*(b.x*c.y-b.y*c.x)+a.y*(b.z*c.x-b.x*c.z)+a.x*(b.y*c.z-b.z*c.y))/6;
            if(v!=0) {
                value+=v;if(!waterlineOnly){mx+=(a.x+b.x+c.x)*v/4;my+=(a.y+b.y+c.y)*v/4;mz+=(a.z+b.z+c.z)*v/4;}
            }
            if(detailed&&!waterlineOnly) {
                const double x=.5*((a.y-b.y)*(a.z+b.z)+(b.y-c.y)*(b.z+c.z)+(c.y-a.y)*(c.z+a.z));
                const double y=.5*((a.z-b.z)*(a.x+b.x)+(b.z-c.z)*(b.x+c.x)+(c.z-a.z)*(c.x+a.x));
                const double z=.5*((a.x-b.x)*(a.y+b.y)+(b.x-c.x)*(b.y+c.y)+(c.x-a.x)*(c.y+a.y));
                wetted+=std::sqrt(x*x+y*y+z*z);
            }
        };
        size_t count=0;
        for(auto f:faces) {
            if(++count%1024==0)job.check();
            const auto &face=mesh.faces[f];
            for(int mirror=0;mirror<(input.layers[face.layer].symmetric?2:1);++mirror) {
              // A warped quad is not a plane. Clip its fixed mesh triangles
              // before integration so volume and section area refer to the
              // same surface, including mirrored half hulls.
              for(size_t piece=0;piece<face.points.size()-2;++piece){
                constexpr size_t size=3;
                auto point=[&](size_t i) {auto p=mesh.points[face.points[i>0?piece+i:i]].position;return CutPoint{p.x,mirror?-double(p.y):p.y,p.z};};
                const std::array<CutPoint,3> points{point(0),point(1),point(2)};
                const std::array<double,3> sides{evaluate(plane,points[0]),evaluate(plane,points[1]),evaluate(plane,points[2])};
                if(sides[0]>1e-7 && sides[1]>1e-7 && sides[2]>1e-7)continue;
                if(sides[0]<=1e-7 && sides[1]<=1e-7 && sides[2]<=1e-7) {
                    // The polygon clip would emit the same three vertices in
                    // this order. Keep the identical integration and bounds.
                    for(size_t i=0;i<size;++i){
                        out.draft=std::min(out.draft,float(sides[i]));
                        if(detailed)check(points[i],sides[i]);
                    }
                    submerged=true;
                    if(mirror)triangle(points[0],points[2],points[1]);else triangle(points[0],points[1],points[2]);
                    continue;
                }
                polygon.clear();auto a=points[size-1];double sa=sides[size-1];
                for(size_t i=0;i<size;++i) {
                    auto b=points[i];double sb=sides[i];
                    if((sa<-1e-7 && sb>1e-7)||(sa>1e-7 && sb<-1e-7)) {
                        const auto p=mix(a,b,-sa/(sb-sa));
                        polygon.push_back(p);check(p,0);
                    }
                    if(sb<=1e-7) {out.draft=std::min(out.draft,float(sb));polygon.push_back(b);check(b,sb);}
                    a=b;sa=sb;
                }
                if(polygon.size()>2)submerged=true;
                for(size_t i=2;i<polygon.size();++i)if(mirror)triangle(polygon[0],polygon[i],polygon[i-1]);else triangle(polygon[0],polygon[i-1],polygon[i]);
              }
            }
        }
        out.draft=submerged?-out.draft:0;
        if(value!=0&&!waterlineOnly)out.buoyancy=rotate({float(origin.x+mx/value),float(origin.y+my/value),float(origin.z+mz/value)});
        const auto &s=settings.geometry;
        out.mass=float(value*s.appendage*s.density/(s.imperial?2240:1));
        out.value=float(value*s.appendage);out.wetted=float(wetted);
        if(!std::isfinite(out.mass) || out.mass<0)bad("排水量无效，请检查面的朝向和船体闭合情况。");
        return out;
    }

    // Orthographic XZ silhouette of the actual clipped hydrostatic surface.
    // Neither a centreplane section nor a sum of face areas handles overlapping
    // hulls and through-holes. Union preserves both without screen rasterization.
    Area projectedArea(const Plane &water,bool above,Job &job,const Rotation* rotation=nullptr) {
        using namespace Clipper2Lib;
        const auto key=std::make_pair(water.coefficients(),above);
        job.check();if(!rotation)if(auto found=projections.find(key);found!=projections.end())return found->second;
        // For a tilted waterline use the longitudinal vertical plane in the
        // level frame; keep the existing model-side projection for other callers.
        auto level=[&](CutPoint p){
            if(!rotation)return p;
            const auto& r=*rotation;
            const double z=p.y*r.sh+(p.z-r.keel)*r.ch;
            return CutPoint{p.x*r.ct+z*r.st,p.y*r.ch-(p.z-r.keel)*r.sh,-p.x*r.st+z*r.ct+r.keel};
        };
        double span=std::max(double(maximum.x)-minimum.x,double(maximum.z)-minimum.z);
        if(rotation)span=2*std::max(span,2*std::max(std::abs(double(minimum.y)),std::abs(double(maximum.y))));
        if(!(span>0))return {};
        // Recenter before quantization. A 1e12 grid is much finer than stored
        // Single geometry, while staying below Clipper's 1e15 accuracy limit.
        const auto origin=level({(double(minimum.x)+maximum.x)*.5,0,(double(minimum.z)+maximum.z)*.5});
        const double ox=origin.x,oz=origin.z,scale=1e12/span;
        auto signedDoubleArea=[](const Path64& path) {
            long double sum=0;auto a=path.back();
            for(const auto& b:path){sum+=static_cast<long double>(a.x)*b.y-static_cast<long double>(b.x)*a.y;a=b;}
            return sum;
        };
        auto unite=[&](Paths64 paths) {
            job.check();if(paths.empty())return paths;
            Clipper64 clipper;clipper.AddSubject(paths);Paths64 result;
            if(!clipper.Execute(ClipType::Union,FillRule::NonZero,result))bad("侧投影轮廓合并失败。");
            job.check();return result;
        };
        // Reduce bounded batches, then merge them as a balanced tree. This
        // avoids one enormous overlapping input and checks cancellation between
        // operations. Intermediate holes retain their opposite orientation.
        std::vector<Paths64> bins;Paths64 batch;
        auto flush=[&]() {
            auto paths=unite(std::move(batch));batch.clear();size_t level=0;
            while(!paths.empty()) {
                if(level==bins.size())bins.emplace_back();
                if(bins[level].empty()){bins[level]=std::move(paths);break;}
                for(auto& p:bins[level])paths.push_back(std::move(p));bins[level].clear();
                paths=unite(std::move(paths));++level;
            }
        };
        size_t count=0;
        // With no transverse component in the cutting plane or the
        // projection, both sides produce the same quantized XZ polygon.
        const bool identicalProjection=water.coefficients()[1]==0&&(!rotation||rotation->sh==0);
        for(auto f:faces) {
            if(++count%256==0)job.check();const auto& face=mesh.faces[f];
            const int copies=!identicalProjection&&input.layers[face.layer].symmetric?2:1;
            for(int mirror=0;mirror<copies;++mirror) {
                auto point=[&](size_t i){const auto v=mesh.points[face.points[i]].position;return CutPoint{v.x,mirror?-double(v.y):v.y,v.z};};
                for(size_t i=2;i<face.points.size();++i) {
                    const std::array<CutPoint,3> triangle{point(0),point(i-1),point(i)};
                    Path64 path;auto a=triangle.back();double da=evaluate(water,a)*(above?-1:1);
                    auto append=[&](CutPoint p){p=level(p);path.emplace_back(std::llround((p.x-ox)*scale),std::llround((p.z-oz)*scale));};
                    for(const auto b:triangle) {
                        const double db=evaluate(water,b)*(above?-1:1);
                        if((da<0 && db>0)||(da>0 && db<0))append(mix(a,b,da/(da-db)));
                        if(db<=0)append(b);a=b;da=db;
                    }
                    if(path.size()<3)continue;const auto area=signedDoubleArea(path);if(area==0)continue;
                    // Every projected face covers material, regardless of its
                    // normal. Opposite hull sides must not cancel each other.
                    if(area<0)std::reverse(path.begin(),path.end());batch.push_back(std::move(path));
                    if(batch.size()==512)flush();
                }
            }
        }
        if(!batch.empty())flush();Paths64 paths;
        for(auto& bin:bins)for(auto& path:bin)paths.push_back(std::move(path));
        paths=unite(std::move(paths));
        long double area2=0,mx=0,mz=0;
        for(const auto& path:paths) {
            auto a=path.back();
            for(const auto b:path) {
                const long double cross=static_cast<long double>(a.x)*b.y-static_cast<long double>(b.x)*a.y;
                area2+=cross;mx+=(static_cast<long double>(a.x)+b.x)*cross;mz+=(static_cast<long double>(a.y)+b.y)*cross;a=b;
            }
        }
        Area result;
        if(area2>0){result.value=float(area2/(2*scale*scale));result.cog={float(ox+mx/(3*area2*scale)),0,float(oz+mz/(3*area2*scale))};}
        if(!rotation){if(projections.size()>=512)projections.clear();projections.emplace(key,result);}
        return result;
    }

    QJsonObject aboveWaterGeometry(float draft,float heel,float trim,Job& job) {
        const auto plane=waterline(draft,heel,trim);
        const auto& n=plane.coefficients();
        const Rotation rotate(heel,trim,settings.geometry.length,keel);
        const auto wind=projectedArea(plane,true,job,heel!=0||trim!=0?&rotate:nullptr);
        if(!(wind.value>0))return {};
        const double levelWater=double(rotate({0,0,-n[3]/n[2]}).z)+keel;
        QJsonObject result{{"wind_projection_area",wind.value},{"wind_centroid_x",wind.cog.x},
            {"wind_centroid_z",wind.cog.z},{"wind_centroid_height",double(wind.cog.z)-levelWater}};
        if(const auto fp=principalDimensions["forward_perpendicular_m"];fp.isDouble()){
            const float x=float(fp.toDouble()/(settings.geometry.imperial?0.3048:1.));
            const float z=-(n[0]*x+n[3])/n[2];
            result["wind_centroid_distance_from_fp"]=std::abs(double(rotate({x,0,z}).x)-wind.cog.x);
        }
        // FBM does not tag deck faces. Use a named deck layer and an actual
        // shared deck/shell edge; a naked boundary may be an unrelated opening.
        static const QStringList deckNames{"deck","main deck","weather deck",QStringLiteral("甲板"),QStringLiteral("主甲板")};
        std::vector<bool> deck(input.layers.size());bool haveDeck=false;
        for(size_t i=0;i<input.layers.size();++i){
            deck[i]=deckNames.contains(decodeFbmText(QByteArray::fromStdString(input.layers[i].name),encoding).simplified().toCaseFolded());
            haveDeck=haveDeck||deck[i];
        }
        if(!haveDeck)return result;
        auto height=[&](Vec3 p){return evaluate(plane,{p.x,p.y,p.z})/std::hypot(double(n[0]),double(n[1]),double(n[2]));};
        double minHeight=std::numeric_limits<double>::infinity();size_t checked=0;
        for(const auto& edge:mesh.edges){
            if(++checked%1024==0)job.check();
            if(edge.faces.size()!=2)continue;
            const auto a=mesh.faces[edge.faces[0]].layer,b=mesh.faces[edge.faces[1]].layer;
            if(deck[a]==deck[b])continue;
            const auto& shell=input.layers[deck[a]?b:a];
            if(!shell.useInHydrostatics)continue;
            const auto p=mesh.points[edge.points[0]].position,q=mesh.points[edge.points[1]].position;
            if(std::abs(p.y)<1e-7&&std::abs(q.y)<1e-7)continue;
            minHeight=std::min({minHeight,height(p),height(q)});
            if(shell.symmetric&&input.layers[deck[a]?a:b].symmetric)
                minHeight=std::min({minHeight,height({p.x,-p.y,p.z}),height({q.x,-q.y,q.z})});
        }
        if(std::isfinite(minHeight)){
            result["deck_edge_min_height"]=minHeight;
            const double hullLength=double(maximum.x)-minimum.x;
            if(hullLength>0)result["deck_edge_min_height_percent_loa"]=100*minHeight/hullLength;
        }
        return result;
    }

    std::vector<SectionCurve> curves(const Plane &plane,Job &job) {
        job.check();++job.sections;auto sections=index.intersect(plane,{true});auto result=std::move(sections.curves);
        // Match the established section policy also used by scene_builder:
        // only multi-chain cleanup warmed the old spline's chord-length cache.
        // Eager simplification of every new contour changes hydrostatic data.
        if(settings.geometry.simplifyIntersections && sections.connectedCurves.size()>1)for(auto &curve:result) {
            Spline spline(curve.points,curve.knuckles,curve.fragments);spline.simplify(2);
            curve.points=spline.points();curve.knuckles=spline.knuckles();
        }
        // Simplified/mirrored integration contours no longer map one-to-one to
        // the raw mesh segments used only for section tracing diagnostics.
        for(auto &curve:result)curve.sourceSegments.clear();
        return result;
    }
    std::vector<CutSegment> cutPlane(const Plane& plane,Job& job) {
        job.check();prepare(job);++job.sections;
        double low=1e300,high=-1e300;
        for(const auto& v:vertices){double d=evaluate(plane,{v.point.x,v.point.y,v.point.z});low=std::min(low,d);high=std::max(high,d);}
        // At a coincident vertex/edge use the positive-side limit, except at
        // the extreme end where the interior limit preserves a flat end face.
        // Coplanar triangles contribute no cut. Adjacent triangles thus never
        // double-count a shared edge, even when several contours meet the plane.
        const bool zeroInside=!(high==0 && low<0);
        std::vector<CutSegment> cuts;
        size_t count=0;
        for(auto f:faces){
            if(++count%1024==0)job.check();const auto& face=mesh.faces[f];
            for(int mirror=0;mirror<(input.layers[face.layer].symmetric?2:1);++mirror){
                auto point=[&](size_t i){const auto v=mesh.points[face.points[i]].position;return CutPoint{v.x,mirror?-double(v.y):v.y,v.z};};
                for(size_t i=2;i<face.points.size();++i){
                    std::array<CutPoint,3> triangle{point(0),point(mirror?i:i-1),point(mirror?i-1:i)};
                    std::array<double,3> side;for(int j=0;j<3;++j)side[j]=evaluate(plane,triangle[j]);
                    if(side[0]==0 && side[1]==0 && side[2]==0)continue;
                    CutPoint enter,leave;bool hasEnter=false,hasLeave=false;
                    for(int j=0;j<3;++j){const int k=(j+1)%3;
                        const bool a=side[j]<0 || (side[j]==0 && zeroInside),b=side[k]<0 || (side[k]==0 && zeroInside);
                        if(a==b)continue;
                        const auto p=mix(triangle[j],triangle[k],side[j]/(side[j]-side[k]));
                        if(a){leave=p;hasLeave=true;}else{enter=p;hasEnter=true;}
                    }
                    if(hasEnter && hasLeave && (enter.x!=leave.x || enter.y!=leave.y || enter.z!=leave.z))cuts.push_back({enter,leave,face.rootControlFace});
                }
            }
        }
        return cuts;
    }
#include "station_tip.inc"
    const std::vector<CutSegment>& fullSection(const Plane& plane,Job& job) {
        const auto key=plane.coefficients();auto cached=fullCuts.find(key);
        if(cached!=fullCuts.end())return cached->second;
        auto cuts=cutPlane(plane,job);
        if(key[0]==1 && key[1]==0 && key[2]==0)removeTerminalSlivers(cuts,-key[3],job);
        // A bounded per-revision cache also serves all Bonjean waterlines.
        if(fullCuts.size()>=1024 || fullCutSegments+cuts.size()>2000000){fullCuts.clear();fullCutSegments=0;}
        fullCutSegments+=cuts.size();return fullCuts.emplace(key,std::move(cuts)).first->second;
    }
    Area fullArea(Section kind,const Plane& section,const Plane& water,Job& job,float heel=0,float trim=0,bool areaOnly=false) {
        const auto& cuts=fullSection(section,job);job.check();Area out;
        const auto& n=section.coefficients();
        CutPoint origin{(double(minimum.x)+maximum.x)/2,(double(minimum.y)+maximum.y)/2,(double(minimum.z)+maximum.z)/2};
        if(kind==Section::Station)origin.x=-double(n[3])/n[0];
        else if(kind==Section::Buttock)origin.y=-double(n[3])/n[1];
        // For clipped vertical sections the missing closing edges lie on the
        // waterline. Place the fan origin on that line: their triangular area
        // and every moment are exactly zero. Disconnected loops and holes keep
        // their winding, so they add/subtract without artificial connectors.
        if(kind!=Section::Waterline){
            const auto& w=water.coefficients();
            const double u=kind==Section::Station?w[1]:w[0],v=w[2],den=u*u+v*v;
            if(den>0){double d=evaluate(water,origin)/den;if(kind==Section::Station)origin.y-=d*u;else origin.x-=d*u;origin.z-=d*v;}
        }
        Rotation rotate(heel,trim,settings.geometry.length,keel);
        auto xy=[&](CutPoint p)->std::pair<double,double>{
            if(kind==Section::Station)return {p.y-origin.y,p.z-origin.z};
            if(kind==Section::Buttock)return {p.x-origin.x,p.z-origin.z};
            p.x-=origin.x;p.y-=origin.y;p.z-=origin.z;
            return {p.x*rotate.ct+(p.y*rotate.sh+p.z*rotate.ch)*rotate.st,p.y*rotate.ch-p.z*rotate.sh};
        };
        double area=0,mx=0,my=0,xx=0,yy=0,absoluteArea=0;
        auto wet=[&](CutSegment& cut){
            if(kind!=Section::Waterline){
                const double a=evaluate(water,cut.a),b=evaluate(water,cut.b);
                if(a>0 && b>0)return false;
                if((a>0)!=(b>0)){const auto p=mix(cut.a,cut.b,a/(a-b));if(a>0)cut.a=p;else cut.b=p;}
            }
            return true;
        };
        bool checkRings=false;
        size_t count=0;
        for(auto cut:cuts){
            if(++count%1024==0)job.check();
            checkRings|=cut.checkRing;
            if(!wet(cut))continue;
            const auto a=xy(cut.a),b=xy(cut.b);
            const double cross=(a.first*b.second-b.first*a.second)*(kind==Section::Buttock?-1:1),da=cross/2;
            area+=da;absoluteArea+=std::abs(da);
            if(areaOnly)continue;
            mx+=cross*(a.first+b.first)/6;my+=cross*(a.second+b.second)/6;
            xx+=cross*(a.second*a.second+a.second*b.second+b.second*b.second)/12;
            yy+=cross*(a.first*a.first+a.first*b.first+b.first*b.first)/12;
        }
        const bool reversed=area< -absoluteArea*1e-12;
        if(reversed || checkRings){
            QString message=QStringLiteral("截面方向不一致，请检查参与静水力计算的面朝向。");
            QStringList details;
            if(kind==Section::Station){
                const double mm=settings.geometry.imperial?304.8:1000.;
                for(const auto& ring:stationLoops(cuts)){
                    if(!reversed && !cuts[ring.edges.front()].checkRing)continue;
                    double signedSum=0,total=0;
                    for(auto i:ring.edges){
                        auto edge=cuts[i];if(!wet(edge))continue;
                        auto a=xy(edge.a),b=xy(edge.b);
                        double v=a.first*b.second-b.first*a.second;
                        signedSum+=v;total+=std::abs(v);
                    }
                    if(signedSum>=-total*1e-12)continue;
                    QStringList names;
                    for(auto root:ring.roots){
                        const auto layer=input.faces[root].layer;
                        QString name=decodeFbmText(QByteArray::fromStdString(input.layers[layer].name),encoding);
                        names.append(name.isEmpty()?QString("#%1").arg(layer+1):name);
                    }
                    names.removeDuplicates();
                    details.append(QString("[%1: %2 × %3 mm]").arg(names.join(", ")).arg(ring.width()*mm,0,'g',5).arg(ring.height()*mm,0,'g',5));
                }
                message+=QString(" X=%1 m ").arg(origin.x*mm/1000.,0,'g',9)+details.join(" ");
            }
            if(reversed || !details.isEmpty())throw std::runtime_error(message.toUtf8().constData());
        }
        if(area<=absoluteArea*1e-12)return out;
        const double x=mx/area,y=my/area;
        out.value=float(finite(area));
        if(areaOnly)return out;
        if(kind==Section::Station)out.cog={float(origin.x),float(origin.y+x),float(origin.z+y)};
        else if(kind==Section::Buttock)out.cog={float(origin.x+x),float(origin.y),float(origin.z+y)};
        else{
            // The report uses the same horizontal, keel-relative frame as B.
            const double z=origin.z-keel;
            out.cog={float(origin.x*rotate.ct+(origin.y*rotate.sh+z*rotate.ch)*rotate.st+x),float(origin.y*rotate.ch-z*rotate.sh+y),
                float(-origin.x*rotate.st+(origin.y*rotate.sh+z*rotate.ch)*rotate.ct)};
            // origin may not lie on the waterplane; its Z is recovered from
            // an actual cut point, while translations in XY cancel above.
            if(!cuts.empty()){const auto p=cuts.front().a;out.cog.z=float(-p.x*rotate.st+(p.y*rotate.sh+(p.z-keel)*rotate.ch)*rotate.ct);}
            const double ix=xx-area*y*y,iy=yy-area*x*x;
            if(ix< -std::abs(xx)*1e-10 || iy< -std::abs(yy)*1e-10)bad("截面惯性矩无效，请检查面朝向和重叠船体。");
            out.ix=float(finite(std::max(0.,ix)));out.iy=float(finite(std::max(0.,iy)));
        }
        return out;
    }
    Area area(Section kind,const Plane &section,const Plane &water,Job &job) {return fullArea(kind,section,water,job);}
    // The legacy zero-draft crease-layout gate also depends on Single
    // cancellation. Keep it out of the physical volume/balance calculation.
    bool creaseHasVolume(const Plane &plane,Job &job) {
        const auto origin=plane.project({});if(!origin)return false;float total=0;
        for(const auto f:faces){
            job.check();const auto &face=mesh.faces[f];
            for(int mirror=0;mirror<(input.layers[face.layer].symmetric?2:1);++mirror){
                auto point=[&](size_t i){auto p=mesh.points[face.points[i]].position;if(mirror)p.y=-p.y;return p;};
                std::vector<Vec3> polygon;auto a=point(face.points.size()-1);float sa=plane.evaluate(a);
                for(size_t i=0;i<face.points.size();++i){
                    const auto b=point(i);const float sb=plane.evaluate(b);
                    if((sa<-1e-7 && sb>1e-7)||(sa>1e-7 && sb<-1e-7)){
                        const float t=-sa/(sb-sa);polygon.push_back({a.x+t*(b.x-a.x),a.y+t*(b.y-a.y),a.z+t*(b.z-a.z)});
                    }
                    if(sb<=1e-7)polygon.push_back(b);a=b;sa=sb;
                }
                for(size_t i=2;i<polygon.size();++i){
                    auto a=polygon[0],b=polygon[mirror?i:i-1],c=polygon[mirror?i-1:i];
                    for(auto p:{&a,&b,&c}){p->x-=origin->x;p->y-=origin->y;p->z-=origin->z;}
                    total+=(a.z*(b.x*c.y-b.y*c.x)+a.y*(b.z*c.x-b.x*c.z)+a.x*(b.y*c.z-b.z*c.y))/6;
                }
            }
        }
        return total*settings.geometry.appendage>0;
    }
    // Only the historical lines-plan crease split uses this sampled station
    // score. Its tie/rounding behavior controls which half of a crease is drawn.
    // Keep that visual convention isolated from every physical result below.
    float creaseStationScore(const Plane &section,const Plane &water,Job &job) {
        auto paths=curves(section,job);
        for(size_t i=paths.size();i>0;--i){auto copy=paths[i-1];for(auto &p:copy.points)p.y=-p.y;paths.push_back(std::move(copy));}
        joinSectionCurves(paths,.05f,false);float total=0;
        for(auto path:paths) {
            if(path.points.empty())continue;
            Spline original(path.points,path.knuckles,path.fragments);float signedArea=0;auto a=path.points.back();
            for(int j=0;j<=500;++j){auto b=original.value(double(j)/500);signedArea+=.5f*(b.y+a.y)*(b.z-a.z);a=b;}
            if(std::abs(signedArea)<1e-4)continue;
            if(signedArea<0){std::reverse(path.points.begin(),path.points.end());std::reverse(path.knuckles.begin(),path.knuckles.end());}
            Spline spline(path.points,path.knuckles,500);std::vector<float> parameters{0,1};IntersectionData cuts;
            if(spline.intersectPlane(water,cuts))parameters.insert(parameters.end(),cuts.parameters.begin(),cuts.parameters.end());
            std::sort(parameters.begin(),parameters.end());float t1=0,sum=0;
            for(size_t i=1;i<parameters.size();++i) {
                const float t2=parameters[i];float t=.5f*(t1+t2);
                if(water.evaluate(spline.value(t))<0)for(int j=0;j<=500;++j){
                    t=float(t1+(double(j)/500)*(t2-t1));auto b=spline.value(t);
                    if(j>0)sum+=.5f*(b.y+a.y)*(b.z-a.z);a=b;
                }
                t1=t2;
            }
            total+=sum;
        }
        return total;
    }
    float midship(const Plane &water,Job &job,bool creaseLayout=false) {
        double low=minimum.x,high=maximum.x,length=high-low,center=low+.5*length,maxArea=-1;
        float best=float(center);if(length<=0)return best;
        std::map<float,double> cached;
        auto at=[&](double x) {
            float key=float(x);auto found=cached.find(key);if(found!=cached.end())return found->second;
            const Plane section(1,0,0,-key);
            double a=creaseLayout?creaseStationScore(section,water,job):area(Section::Station,section,water,job).value;cached.emplace(key,a);
            if(a>maxArea || (a==maxArea && std::abs(double(key)-center)<std::abs(double(best)-center))) {maxArea=a;best=key;}return a;
        };
        std::vector<double> positions;for(int i=0;i<=128;++i)positions.push_back(low+length*i/128);
        for(const auto &f:input.faces)if(input.layers[f.layer].useInHydrostatics)for(auto p:f.points) {
            double x=input.points[p].position.x;if(x>=low && x<=high)positions.push_back(x);
        }
        std::sort(positions.begin(),positions.end());positions.erase(std::unique(positions.begin(),positions.end()),positions.end());
        constexpr double golden=.6180339887498949;const double tolerance=std::max(1e-6,length*1e-6);
        auto refine=[&](double left,double right) {
            double a=right-golden*(right-left),b=left+golden*(right-left),aa=at(a),ab=at(b);
            for(int i=0;i<32 && right-left>tolerance;++i) {
                if(aa<ab) {left=a;a=b;aa=ab;b=left+golden*(right-left);ab=at(b);}
                else {right=b;b=a;ab=aa;a=right-golden*(right-left);aa=at(a);}
            }
            at((left+right)*.5);
        };
        at(center);std::vector<double> areas;for(auto x:positions)areas.push_back(at(x));
        if(areas[0]>areas[1])refine(positions[0],positions[1]);
        for(size_t i=1;i+1<areas.size();++i)if(areas[i]>=areas[i-1] && areas[i]>=areas[i+1] && (areas[i]>areas[i-1] || areas[i]>areas[i+1]))refine(positions[i-1],positions[i+1]);
        if(areas.back()>areas[areas.size()-2])refine(positions[positions.size()-2],positions.back());
        return best;
    }
    std::pair<float,Vec3> gravity(float& surfaceArea) const {
        float total=0;Vec3 center{};
        for(size_t l=0;l<input.layers.size();++l) {
            float sum=0;Vec3 cog{};
            for(const auto &f:mesh.faces)if(f.layer==l)for(size_t i=2;i<f.points.size();++i) {
                auto a=mesh.points[f.points[0]].position,b=mesh.points[f.points[i-1]].position,c=mesh.points[f.points[i]].position;
                Vec3 p{(a.x+b.x+c.x)/3,(a.y+b.y+c.y)/3,(a.z+b.z+c.z)/3};
                float x=(a.y-b.y)*(a.z+b.z)+(b.y-c.y)*(b.z+c.z)+(c.y-a.y)*(c.z+a.z);
                float y=(a.z-b.z)*(a.x+b.x)+(b.z-c.z)*(b.x+c.x)+(c.z-a.z)*(c.x+a.x);
                float z=(a.x-b.x)*(a.y+b.y)+(b.x-c.x)*(b.y+c.y)+(c.x-a.x)*(c.y+a.y);
                float area=std::sqrt(x*x+y*y+z*z)*.5f;sum+=area;cog.x+=area*p.x;cog.y+=area*p.y;cog.z+=area*p.z;
            }
            if(sum!=0) {
                cog.x/=sum;cog.y/=sum;cog.z/=sum;if(input.layers[l].symmetric) {sum*=2;cog.y=0;}
                surfaceArea+=sum;
                float weight=sum*input.layers[l].thickness*input.layers[l].materialDensity;
                weight/=settings.geometry.imperial?(12*2240):1000;cog.z-=minimum.z;
                total+=weight;center.x+=weight*cog.x;center.y+=weight*cog.y;center.z+=weight*cog.z;
            }
        }
        if(total!=0) {center.x/=total;center.y/=total;center.z/=total;}return {total,center};
    }
    QJsonObject single(float draft,float heel,float trim,Job &job) {
        job.check();const std::array<float,3> key{draft,heel,trim};
        if(auto found=singleResults.find(key);found!=singleResults.end()){++job.cacheHits;return found->second;}
        auto result=computeSingle(draft,heel,trim,job);
        if(singleResults.size()>=16)singleResults.clear();
        singleResults.emplace(key,result);return result;
    }
    QJsonObject computeSingle(float draft,float heel,float trim,Job &job) {
        const auto plane=waterline(draft,heel,trim);const auto &p=plane.coefficients();double lo,hi,leak;
        projectedBounds({p[0],p[1],p[2]},lo,hi,leak,job);if(-double(p[3])>leak+1e-7)bad("水线以下有漏点。");
        const auto v=volume(plane,heel,trim,true,job);if(v.value<=0)bad("没有有效排水体积，请检查面的朝向。");
        const auto &s=settings.geometry;const float length=v.subMax.x-v.subMin.x,width=v.subMax.y-v.subMin.y,lwl=v.wlMax.x-v.wlMin.x,bwl=v.wlMax.y-v.wlMin.y;
        float mx=midship(plane,job);auto mid=area(Section::Station,Plane(1,0,0,-mx),plane,job);
        float cm=0,cwp=0,cb=0,cp=0,cvp=0;
        if(s.actualCoefficients) {if(width*draft!=0)cm=mid.value/(width*draft);}
        else if(s.beam*draft!=0)cm=mid.value/(s.beam*draft);
        auto paths=asymmetric?std::vector<SectionCurve>{}:curves(plane,job);Rotation rotate(heel,trim,s.length,keel);
        float entranceAngle=0,foremost=-1e6;
        for(auto &path:paths) {
            for(auto &point:path.points)point=rotate(point);
            Spline spline(path.points,path.knuckles,path.fragments);
            if(spline.value(0).x>spline.value(1).x) {std::reverse(path.points.begin(),path.points.end());std::reverse(path.knuckles.begin(),path.knuckles.end());}
            Spline forward(path.points,path.knuckles,path.fragments);const auto p1=forward.value(1),p2=forward.value(.96);
            if(p1.x>foremost){foremost=p1.x;entranceAngle=p1.x!=p2.x?float(std::atan(double((p2.y-p1.y)/(p1.x-p2.x)))*(180/Pi)):90;
                if(p2.y<p1.y)entranceAngle=-entranceAngle;if(entranceAngle<0)entranceAngle=-entranceAngle/2;}
        }
        const auto wl=fullArea(Section::Waterline,plane,plane,job,heel,trim);
        if(s.actualCoefficients) {
            if(width*length!=0)cwp=wl.value/(width*length);
        } else if(bwl*lwl!=0)cwp=wl.value/(bwl*lwl);
        if(draft!=0) {
            const float l=s.actualCoefficients?length:s.length,b=s.actualCoefficients?width:s.beam;
            if(b*l*draft!=0)cb=v.value/(b*l*draft);
            if(mid.value*l!=0)cp=v.value/(mid.value*l);
            if(cwp!=0)cvp=cb/cwp;
        }
        std::vector<float> sectionAreas;for(const auto &station:settings.stations)sectionAreas.push_back(area(Section::Station,station,plane,job).value);
        QJsonArray sac;for(size_t i=0;i<sectionAreas.size();++i)sac.append(QJsonArray{-settings.stations[i].coefficients()[3],finite(sectionAreas[i])});
        auto lateral=projectedArea(plane,false,job);lateral.cog.z-=minimum.z;
        float surfaceArea=0;
        auto weight=gravity(surfaceArea);
        auto bulb=area(Section::Station,Plane(1,0,0,-s.length),plane,job);bulb.cog.z-=minimum.z;
        QJsonObject out{{"status","ok"},{"buoyancy",json(v.buoyancy)},{"plane",json(plane)},{"keel_z",keel},{"draft",draft},{"heel",heel},{"trim",trim},
            {"absolute_draft",v.draft},{"volume",v.value},{"displacement",v.mass},{"lwl",lwl},{"bwl",bwl},{"wetted_area",v.wetted},
            {"cb",cb},{"cp",cp},{"cvp",cvp},{"midship_x",mx},{"midship_area",mid.value},{"cm",cm},{"waterplane_area",wl.value},{"cwp",cwp},
            {"waterplane_cog",json(wl.cog)},{"waterplane_ix",wl.ix},{"waterplane_iy",wl.iy},
            {"wl_min",json(v.wlMin)},{"wl_max",json(v.wlMax)},{"sub_min",json(v.subMin)},{"sub_max",json(v.subMax)},{"model_min",json(minimum)},
            {"entrance_angle",entranceAngle},{"bulb_area",bulb.value},{"bulb_cog",json(bulb.cog)},
            {"kmt",v.buoyancy.z+wl.ix/v.value},{"kml",v.buoyancy.z+std::abs(wl.iy)/v.value},{"lateral_area",lateral.value},{"lateral_cog",json(lateral.cog)},
            {"weight",weight.first},{"weight_cog",json(weight.second)},{"total_surface_area",surfaceArea},{"sectional_areas",sac}};
        for(auto it=out.begin();it!=out.end();++it)if(it.value().isDouble())finite(it.value().toDouble());
        out["area_method"]="oriented-mesh-sections";
        out["lateral_method"]="clipped-mesh-projection-union";
        if(asymmetric) {
            out["entrance_angle"]=QJsonValue::Null;
            out["partial"]=true;
            out["message"]="非对称船体暂不提供单侧进流角。";
        }
        return out;
    }
    // Read-only counterpart of BuildAuxiliaryReports. Each station is cut once;
    // its oriented cuts are clipped at each waterline without re-subdivision.
    QJsonObject auxiliary(const QString& report,Job &job) {
        job.check();
        if(auto found=auxiliaryResults.find(report);found!=auxiliaryResults.end()){++job.cacheHits;return found->second;}
        QJsonObject result;
        if(report=="all"){
            QJsonArray files;QStringList errors;
            for(const auto& family:{QString("sections"),QString("weights"),QString("sterns")}){
                try{
                    const auto started=job.clock.nsecsElapsed();const auto part=auxiliary(family,job);
                    job.auxiliaryFamilyMs[family]=double(job.clock.nsecsElapsed()-started)/1e6;
                    if(part["status"]=="error"){errors.append(part["message"].toString());continue;}
                    if(family=="sections")result=part;
                    if(family=="weights")result["layers"]=part["layers"];
                    if(family=="sterns"&&!result.contains("waterlines")){
                        result["waterlines"]=part["waterlines"];result["stations"]=part["stations"];
                        for(const auto* key:{"waterline_leak_z","skipped_waterlines"})if(part.contains(key))result[key]=part[key];
                    }
                    for(auto file:part["files"].toArray())files.append(file);
                }catch(const Cancelled&){throw;}catch(const std::exception& e){errors.append(QString::fromUtf8(e.what()));}
            }
            result["files"]=files;result["weight_format"]=2;result["reference"]="upright_model_z";
            if(!errors.isEmpty()){errors.removeDuplicates();result["status"]=files.isEmpty()?"error":"partial";result["message"]=errors.join('\n');}
            else if(!result.contains("status"))result["status"]="ok";
        }else result=buildAuxiliary(report,job);
        job.check();if(result["status"]!="error")auxiliaryResults.emplace(report,result);
        return result;
    }
    QJsonObject buildAuxiliary(const QString& report,Job &job) {
        const bool combined=report=="all";
        const bool includeSections=report!="weights";
        const bool includeAreas=includeSections&&report!="sterns";
        const bool includeWeights=combined||!includeSections;
        const auto& stations=settings.stations;const auto& waterlines=settings.waterlines;
        const auto number=[](double n,int width,int decimals){return QString::number(finite(n),'f',decimals).rightJustified(width,' ');};
        QStringList sac,bonjean,sterns;QJsonArray stationX,rows,skippedWaterlines;
        double leak=0;
        if(includeSections){
            if(waterlines.empty()||waterlines.size()>99||stations.size()>99)
                bad("附加表需要 1–99 条水线，肋位不超过 99 个。请在剖面线中设置。");
            if(includeAreas&&!combined&&stations.empty())bad("请在剖面线中定义横剖面后重新计算。");
            double low,high;
            projectedBounds({0,0,1},low,high,leak,job);
            QList<float> elevations;
            for(const auto& water:waterlines){
                const float z=-water.coefficients()[3];
                if(double(z)>leak+1e-7)skippedWaterlines.append(z);
                else elevations.append(z);
            }
            if(elevations.isEmpty())return {{"status","error"},{"message","所有水线均高于船体最低漏点。"},
                {"waterline_leak_z",leak},{"skipped_waterlines",skippedWaterlines},{"files",QJsonArray{}}};
            const auto header=QString::number(elevations.size()).rightJustified(3,' ')+QString::number(stations.size()).rightJustified(3,' ');
            sac={header," "};bonjean={header," "};sterns={header," "};QString headings="        ";
            for(const auto& station:stations){job.check();const float x=-station.coefficients()[3];stationX.append(x);headings+=number(x,8,3);}
            bonjean<<headings;
            for(const float z:elevations){
                job.check();const Plane plane(0,0,1,-z);
                auto cached=auxiliaryVolumes.find(z);
                Volume v;
                if(cached!=auxiliaryVolumes.end()){v=cached->second;++job.cacheHits;}
                else{v=volume(plane,0,0,true,job,true);if(auxiliaryVolumes.size()>=256)auxiliaryVolumes.clear();auxiliaryVolumes.emplace(z,v);}
                const bool dry=v.value<=0;
                // Both reports describe A(x,z); presentation/decimal precision
                // differs, never the physical area or a symmetry compensation.
                QJsonArray areas;if(includeAreas)for(const auto& station:stations){
                    if(dry){areas.append(0);continue;}
                    const auto key=std::make_pair(station.coefficients(),plane.coefficients());
                    auto found=auxiliaryAreas.find(key);double a;
                    if(found!=auxiliaryAreas.end()){a=found->second;++job.cacheHits;}
                    else{a=finite(fullArea(Section::Station,station,plane,job,0,0,true).value);++job.areaEvaluations;
                        if(auxiliaryAreas.size()>=20000)auxiliaryAreas.clear();auxiliaryAreas.emplace(key,a);}
                    areas.append(a);
                }
                sac<<number(z,10,4);QString line=number(z,8,3);
                for(qsizetype i=0;i<areas.size();++i){const double a=areas[i].toDouble();
                    line+=number(a,8,(i+1<areas.size()&&a>999)?2:3);sac<<number(stationX[i].toDouble(),10,4)+number(a,10,4);}
                sac<<" ";bonjean<<line;
                sterns<<number(z,9,3)+number(dry?0:v.wlMin.x,9,3)+number(dry?0:v.wlMax.x,9,3);
                rows.append(QJsonObject{{"waterline_z",z},{"draft",double(z)-keel},{"dry",dry},{"bonjean_areas",areas},{"sac_areas",areas},{"sac_correction",false},
                    {"aft_x",dry?QJsonValue(QJsonValue::Null):QJsonValue(v.wlMin.x)},{"fore_x",dry?QJsonValue(QJsonValue::Null):QJsonValue(v.wlMax.x)}});
            }
            sac<<"EOF ";bonjean<<"EOF ";sterns<<" "<<"EOF ";
        }
        // Weights.txt v2 fixes the old last-triangle-only child-face records.
        // Every child contributes its whole area and area-weighted centroid;
        // weights have the same physical units as the main hydrostatic report.
        const float divisor=settings.geometry.imperial?12*2240:1000;
        QStringList weights{"FreeShip 26 Weights v2",settings.geometry.imperial?"length=ft area=ft2 weight=long_ton thickness=in density=lb/ft3":"length=m area=m2 weight=t thickness=mm density=t/m3",
            "# layer child area weight x y z xmin xmax (coordinates: model origin)"};
        QJsonArray layers;size_t detailCount=0;qsizetype textSize=0;
        if(includeWeights)for(size_t l=0;l<input.layers.size();++l){
            if(scoped&&!input.layers[l].useInHydrostatics)continue;
            const auto& layer=input.layers[l];QJsonArray entries;double totalArea=0,totalWeight=0,cx=0,cy=0,cz=0;
            for(const auto f:layerFaces[l]){const auto& face=mesh.faces[f];job.check();
                if(++detailCount>250000)bad("重量明细超过 250000 个面的大小上限，未截断输出；主静水力报告仍可查看。");
                float sum=0;Vec3 cog{};float xmin=std::numeric_limits<float>::max(),xmax=-xmin;
                for(auto i:face.points){xmin=std::min(xmin,mesh.points[i].position.x);xmax=std::max(xmax,mesh.points[i].position.x);}
                for(size_t i=2;i<face.points.size();++i){
                    const auto a=mesh.points[face.points[0]].position,b=mesh.points[face.points[i-1]].position,c=mesh.points[face.points[i]].position;
                    const Vec3 p{(a.x+b.x+c.x)/3,(a.y+b.y+c.y)/3,(a.z+b.z+c.z)/3};
                    const float x=(a.y-b.y)*(a.z+b.z)+(b.y-c.y)*(b.z+c.z)+(c.y-a.y)*(c.z+a.z),
                        y=(a.z-b.z)*(a.x+b.x)+(b.z-c.z)*(b.x+c.x)+(c.z-a.z)*(c.x+a.x),
                        z=(a.x-b.x)*(a.y+b.y)+(b.x-c.x)*(b.y+c.y)+(c.x-a.x)*(c.y+a.y);
                    const float area=std::sqrt(x*x+y*y+z*z)*.5f;sum+=area;cog.x+=area*p.x;cog.y+=area*p.y;cog.z+=area*p.z;
                }
                if(sum<=0)continue;cog.x/=sum;cog.y/=sum;cog.z/=sum;if(layer.symmetric){sum*=2;cog.y=0;}
                const float mass=sum*layer.thickness*layer.materialDensity/divisor;
                entries.append(QJsonObject{{QStringLiteral("child"),double(f)},{QStringLiteral("control_face"),double(face.rootControlFace)},{QStringLiteral("area"),sum},{QStringLiteral("weight"),mass},{QStringLiteral("cog"),json(cog)},{QStringLiteral("xmin"),xmin},{QStringLiteral("xmax"),xmax}});
                totalArea+=sum;totalWeight+=mass;cx+=sum*cog.x;cy+=sum*cog.y;cz+=sum*cog.z;
                QString line;line.reserve(160);line+=QString::number(l);line+=' ';line+=QString::number(f);
                for(double value:{double(sum),double(mass),double(cog.x),double(cog.y),double(cog.z),double(xmin),double(xmax)}){
                    line+=' ';line+=QString::number(value,'g',9);
                }
                weights<<line;textSize+=line.size();if(textSize>16*1024*1024)bad("重量报表超过大小上限，未生成截断文件。");
            }
            if(entries.isEmpty())continue;
            const auto name=decodeFbmText(QByteArray::fromStdString(layer.name),encoding);
            const auto generatedName=layerNamePrefix+" "+QString::number(int(l));
            bool generated=name.isEmpty()||name==generatedName;
            for(const auto &prefix:QStringList{"图层","Layer","Слой","レイヤー","Ebene","Calque","Capa"})
                generated=generated||name==prefix+" "+QString::number(int(l));
            const QJsonArray center{cx/totalArea,cy/totalArea,cz/totalArea};
            layers.append(QJsonObject{{"index",double(l)},{"name",name},{"name_generated",generated},{"surface_area",totalArea},{"weight",totalWeight},{"cog",center},{"thickness",layer.thickness},{"density",layer.materialDensity},{"faces",entries}});
            auto label=name;label.replace('\n',' ');label.replace('\r',' ');
            weights<<QString("# total %1 %2 area=%3 weight=%4 thickness=%5 density=%6").arg(l).arg(label).arg(totalArea,0,'g',12).arg(totalWeight,0,'g',12).arg(layer.thickness,0,'g',9).arg(layer.materialDensity,0,'g',9);
        }
        QJsonArray files;const auto file=[&](QString name,const QStringList& lines){files.append(QJsonObject{{"name",name},{"text",lines.join('\n')+'\n'}});};
        if(includeSections&&!stations.empty()){
            if(combined||report=="sac"||report=="sections")file("SACs.txt",sac);
            if(combined||report=="bonjean"||report=="sections")file("Bonjean.txt",bonjean);
        }
        if(includeWeights)file("Weights.txt",weights);
        if(combined||report=="sac"||report=="sterns")file("Sterns.txt",sterns);
        const bool missingStations=combined&&stations.empty();
        const bool partial=missingStations||!skippedWaterlines.isEmpty();
        QJsonObject result{{"status",partial?"partial":"ok"},
            {"message",!skippedWaterlines.isEmpty()?"已跳过高于船体最低漏点的水线。":
                missingStations?"未定义肋位，仅生成重量和首尾水线位置表。":"计算完成"},
            {"reference","upright_model_z"},{"stations",stationX},{"waterlines",rows},{"layers",layers},{"station_cuts",double(stationX.size())},{"weight_format",2},{"files",files}};
        if(!skippedWaterlines.isEmpty()){
            result["waterline_leak_z"]=leak;
            result["skipped_waterlines"]=skippedWaterlines;
        }
        return result;
    }
    QJsonObject balance(double mass,double heel,double trim,bool freeTrim,Vec3 cg,Job &job,const loading::Case* condition=nullptr) {
        Vec3 normal{},g{};Volume v;double residual=0,offset=0;
        float finalTrim=0;const auto length=settings.geometry.length;
        double massTolerance=std::max(mass*2e-6,1e-6),lengthTolerance=std::max(length*2e-6,1e-6);
        const double heelCos=std::cos(radians(float(heel)));
        const bool onBeam=std::abs(heelCos)<1e-10;
        double pitch=0;
        // Legacy trim is a difference in centreline drafts. During the second
        // search use L*tan(pitch) instead: this coordinate is finite at 90°.
        auto solve=[&](double value,bool direct) {
            job.check();const float hValue=float(heel);
            const float parameter=float(value);
            finalTrim=direct?(onBeam?0.f:float(value/heelCos)):parameter;
            const float trimAngle=float(std::atan(-(direct?parameter:parameter*heelCos)/length)*180/Pi);
            pitch=-trimAngle;
            double h=radians(-double(hValue)),t=radians(pitch);
            Rotation attitude(hValue,0,length,keel);
            attitude.ct=float(std::cos(t));attitude.st=float(std::sin(t));
            normal={float(-std::sin(t)),float(std::sin(h)*std::cos(t)),float(std::cos(h)*std::cos(t))};
            double lo,hi,leak;projectedBounds(normal,lo,hi,leak,job);
            if(leak<hi)hi=leak-std::max(1e-6,(hi-lo)*1e-7);
            if(hi<=lo)throw FloatLimit("该横倾角下，船体在形成有效排水量之前已进水。");
            auto evaluate=[&](double d) {
                job.check();
                const std::array<float,6> key{normal.x,normal.y,normal.z,float(-d),hValue,trimAngle};
                auto found=balanceVolumes.find(key);
                if(found!=balanceVolumes.end()){++job.cacheHits;return found->second;}
                auto result=volume(Plane(key[0],key[1],key[2],key[3]),hValue,0,false,job,false,&attitude);
                if(balanceVolumes.size()>=8192)balanceVolumes.clear();
                balanceVolumes.emplace(key,result);return result;
            };
            v=evaluate(hi);if(v.mass<mass-massTolerance)throw FloatLimit("目标排水量超过当前横倾下的完整浮力范围。");
            double bestError=1e300,bestOffset=hi;
            for(int i=0;i<64;++i) {
                double mid=.5*(lo+hi);v=evaluate(mid);double error=v.mass-mass;
                if(std::abs(error)<bestError) {bestError=std::abs(error);bestOffset=mid;}
                if(std::abs(error)<=massTolerance)break;
                if(error<0)lo=mid;else hi=mid;
            }
            offset=bestOffset;v=evaluate(offset);
            if(std::abs(v.mass-mass)>massTolerance)throw MassConvergence("排水量求解未收敛，未返回近似成功值。");
            if(condition){const auto p=condition->gravity({normal.x,normal.y,normal.z});double u=settings.geometry.imperial?.3048:1.;cg={float(p.x/u),float(p.y/u),float(p.z/u)};}
            g={float(cg.x*std::cos(t)+(cg.y*std::sin(h)+(cg.z-keel)*std::cos(h))*std::sin(t)),
               float(cg.y*std::cos(h)-(cg.z-keel)*std::sin(h)),
               float(-cg.x*std::sin(t)+(cg.y*std::sin(h)+(cg.z-keel)*std::cos(h))*std::cos(t))};
            residual=v.buoyancy.x-g.x;
        };
        bool anyFloat=false, massFailure=false;
        auto sample=[&](double x,bool direct){
            try {solve(x,direct);anyFloat=true;return residual;}
            catch(const FloatLimit&){if(!freeTrim)throw;}
            catch(const MassConvergence&){if(!freeTrim)throw;massFailure=true;}
            return std::numeric_limits<double>::quiet_NaN();
        };
        auto close=[&](double r){return std::abs(r)<=lengthTolerance;};
        auto bracket=[&](double lo,double a,double hi,double b,bool direct){
            if(!(a*b<0))return false;
            for(int i=0;i<48;++i){
                const double mid=(lo+hi)*.5,r=sample(mid,direct);
                if(close(r))return true;
                if(!std::isfinite(r))return false; // Never bridge a non-floating interval.
                if(a*r>0){lo=mid;a=r;}else hi=mid;
            }
            return false;
        };
        bool found=close(sample(trim,false));
        if(freeTrim&&!found){
            // Preserve the established search for ordinary, well-conditioned cases.
            if(std::abs(heelCos)>.05){
                double prev=0,a=std::numeric_limits<double>::quiet_NaN();
                for(int i=0;i<=40&&!found;++i){double x=length*(-.5+double(i)/40),b=sample(x,false);
                    found=close(b)||bracket(prev,a,x,b,false);prev=x;a=b;}
            }
            if(!found){
                // Centred finer grid in physical pitch. At a floating/non-floating
                // boundary halve the interval towards the limit: the equilibrium
                // may lie between the last feasible sample and that boundary.
                double prev=0,a=std::numeric_limits<double>::quiet_NaN();
                for(int i=0;i<=80&&!found;++i){
                    double x=length*(-.5+double(i)/80),b=sample(x,true);
                    found=close(b)||bracket(prev,a,x,b,true);
                    if(!found&&i&&std::isfinite(a)!=std::isfinite(b)){
                        double good=std::isfinite(a)?prev:x,rg=std::isfinite(a)?a:b;
                        double badEnd=std::isfinite(a)?x:prev;
                        for(int step=0;step<14&&!found;++step){
                            double mid=.5*(good+badEnd),rm=sample(mid,true);
                            if(!std::isfinite(rm)){badEnd=mid;continue;}
                            found=close(rm)||bracket(good,rg,mid,rm,true);good=mid;rg=rm;
                        }
                    }
                    prev=x;a=b;
                }
            }
            if(!found){
                if(massFailure)bad("不可能在收敛到目标排水量的同时保持纵倾平衡");
                if(!anyFloat)bad("没有纵倾姿态的浮力可以承载目标排水量。");
                bad("已达到目标排水量，但在搜索范围内未找到纵向力矩平衡。");
            }
        }
        QJsonObject row{{"status","ok"},{"target_displacement",mass},{"heel",heel},{"trim",onBeam?QJsonValue(QJsonValue::Null):QJsonValue(finalTrim)},{"displacement",v.mass},{"volume",v.value},
            {"mass_residual",double(v.mass)-mass},{"longitudinal_residual",residual},{"mass_tolerance",massTolerance},{"length_tolerance",lengthTolerance},
            {"absolute_draft",v.draft},{"keel_z",keel},{"kn",v.buoyancy.y},{"gz",double(v.buoyancy.y)-g.y},{"buoyancy",json(v.buoyancy)},
            {"gravity_projected",json(g)},{"plane",QJsonArray{normal.x,normal.y,normal.z,-offset}},{"evaluations",job.evaluations}};
        if(onBeam)row["pitch_deg"]=pitch;
        return row;
    }
};

Hydrostatics::Hydrostatics(const Fbm &source,const QJsonObject &bindings,const QJsonValue& ids) {QElapsedTimer timer;timer.start();impl_=std::make_unique<Impl>(source,bindings,ids);impl_->buildMs=timer.nsecsElapsed()/1e6;}
Hydrostatics::~Hydrostatics()=default;
QJsonObject Hydrostatics::comparison(const ComparisonConditions& in,const QString& cancelFile) {
    auto& h=*impl_;
    auto& s=h.settings.geometry;
    const double unit=s.imperial?.3048:1.;
    const double massUnit=s.imperial?1016.0469088:1000.;
    QJsonObject values;
    try {
        Job job(cancelFile);
        if(h.faces.empty() || s.length<=0)bad("没有有效的船体几何。");
        job.check();
        double ymin=h.minimum.y,ymax=h.maximum.y;
        for(const auto f:h.faces)if(h.input.layers[h.mesh.faces[f].layer].symmetric)
            for(const auto p:h.mesh.faces[f].points){
                double y=-double(h.mesh.points[p].position.y);
                ymin=std::min(ymin,y);ymax=std::max(ymax,y);
            }
        values["length_m"]=(double(h.maximum.x)-h.minimum.x)*unit;
        values["beam_m"]=(ymax-ymin)*unit;
        const auto density=float(in.densityKgM3*unit*unit*unit/(s.imperial?.45359237:1000.));
        if(s.density!=density||s.appendage!=1||!s.actualCoefficients){
            h.singleResults.clear();
            h.balanceVolumes.clear();
            s.appendage=1;
            s.actualCoefficients=true;
            s.density=density;
        }
        h.prepare(job);
        double draft=in.draftM/unit,trim=in.trimM/unit,heel=0;
        auto draftAt=[&](const QJsonArray& plane,double x){
            return (-plane[3].toDouble()-plane[0].toDouble()*x)/plane[2].toDouble()-h.keel;
        };
        if(in.equilibrium){
            const Vec3 cg{float(in.gravityM[0]/unit),float(in.gravityM[1]/unit),float(in.gravityM[2]/unit)};
            auto solve=[&](double angle){return h.balance(in.massKg/massUnit,angle,0,true,cg,job);};
            auto eq=solve(0);
            const auto balanced=[](const QJsonObject& r){
                return std::abs(r["gz"].toDouble())<=r["length_tolerance"].toDouble();
            };
            if(!balanced(eq)){
                const double direction=eq["gz"].toDouble()<0?1.:-1.;
                double nearAngle=0;
                // Follow the upright loading branch toward the low side.
                // Each trial independently balances displacement and pitch.
                for(double end:{1.,2.,4.,8.,12.,16.,20.,25.,30.,35.,40.,45.,50.,55.,60.}){
                    heel=direction*end;eq=solve(heel);
                    if(balanced(eq))break;
                    if(direction*eq["gz"].toDouble()>0){
                        double farAngle=heel;
                        for(int i=0;i<40&&!balanced(eq);++i){
                            heel=.5*(nearAngle+farAngle);eq=solve(heel);
                            if(direction*eq["gz"].toDouble()>0)farAngle=heel;
                            else nearAngle=heel;
                        }
                        break;
                    }
                    nearAngle=heel;
                }
                if(!balanced(eq))bad("在 60° 横倾范围内未找到横向平衡。");
            }
            trim=eq["trim"].toDouble();
            draft=draftAt(eq["plane"].toArray(),.5*s.length);
        }
        const auto row=h.single(float(draft),float(heel),float(trim),job);
        values["heel_deg"]=heel;
        const auto plane=row["plane"].toArray();
        values["draft_m"]=draft*unit;values["trim_m"]=trim*unit;
        for(const char* side:{"aft","forward"}){
            const auto x=h.principalDimensions[QString(side)+"_perpendicular_m"];
            if(x.isDouble())values[QString("draft_")+side+"_m"]=draftAt(plane,x.toDouble()/unit)*unit;
        }
        values["mass_kg"]=row["displacement"].toDouble()*massUnit;
        values["volume_m3"]=row["volume"].toDouble()*unit*unit*unit;
        values["lwl_m"]=row["lwl"].toDouble()*unit;
        values["bwl_m"]=row["bwl"].toDouble()*unit;
        values["wetted_area_m2"]=row["wetted_area"].toDouble()*unit*unit;
        if(row["midship_area"].toDouble()>0 && row["cp"].toDouble()>0)values["cp"]=row["cp"];
        const Rotation attitude(float(heel),float(trim),s.length,h.keel);
        const auto center=row["buoyancy"].toArray();
        values["lcb_m"]=(center[0].toDouble()*attitude.ct-center[2].toDouble()*attitude.st)*unit;
    }catch(const std::exception& e){return {{"values",values},{"error",QString::fromUtf8(e.what())}};}
    return {{"values",values}};
}
double Hydrostatics::longitudinalSpan() const {return double(impl_->maximum.x)-impl_->minimum.x;}
void Hydrostatics::updateSectionDefinitions(const Fbm& source){
    const Settings next(source);impl_->settings.stations=next.stations;impl_->settings.waterlines=next.waterlines;
    impl_->presentationResult={};impl_->singleResults.clear();impl_->auxiliaryResults.clear();
    impl_->draftTableKey.clear();impl_->draftTable={};
}
bool Hydrostatics::updateCompatibleSource(const Fbm &source,const QJsonObject &bindings) {
    auto &h=*impl_;
    if(h.meshSource!=Impl::meshInputs(source)||h.meshOrder!=Impl::orderInputs(bindings))return false;
    Settings next(source);
    const auto numbers=[](const DocumentGeometrySettings &s){return std::array<double,11>{s.length,s.beam,s.draft,s.split,s.density,s.appendage,double(s.imperial),double(s.simplifyIntersections),double(s.defaultSplit),double(s.actualCoefficients),0};};
    const auto planes=[](const std::vector<Plane> &p){std::vector<std::array<float,4>> out;for(const auto &v:p)out.push_back(v.coefficients());return out;};
    if(numbers(next.geometry)!=numbers(h.settings.geometry)) {
        h.presentationRow={};h.presentationResult={};h.fullCuts.clear();h.fullCutSegments=0;h.projections.clear();
        h.singleResults.clear();h.auxiliaryResults.clear();h.auxiliaryVolumes.clear();h.auxiliaryAreas.clear();
        h.balanceVolumes.clear();h.crossResults.clear();
        h.draftTableKey.clear();h.draftTable={};
    }else if(planes(next.stations)!=planes(h.settings.stations)||planes(next.waterlines)!=planes(h.settings.waterlines)){
        h.presentationResult={};h.singleResults.clear();h.auxiliaryResults.clear();
        h.draftTableKey.clear();h.draftTable={};
    }
    if(h.encoding!=bindings.value("fbm_encoding").toString("cp1252"))h.auxiliaryResults.clear();
    h.principalDimensions=source.calculationParameters()["principal_dimensions"].toObject();
    h.settings=std::move(next);h.encoding=bindings.value("fbm_encoding").toString("cp1252");h.layerNamePrefix=bindings.value("layer_name_prefix").toString("Layer");return true;
}
float Hydrostatics::presentationCreaseSplit() {
    auto &h=*impl_;Job job({});float split=0;
    // The old headless design calculation has draft=0, independently of the
    // project's design draft. Keep this historical crease convention exactly.
    try {
        const auto plane=h.waterline(0,0,0);
        if(h.asymmetric?h.volume(plane,0,0,true,job).value>0:h.creaseHasVolume(plane,job))split=h.midship(plane,job,!h.asymmetric);
    } catch(const std::exception &) { /* An open/empty hull still has a drawing. */ }
    return split;
}
QJsonObject Hydrostatics::presentation(const QJsonObject &visibility,const QJsonObject &context,std::optional<float> creaseSplit) {
    auto &h=*impl_;Job job({});
    if(!h.presentationResult.isEmpty()&&h.presentationVisibility==visibility&&h.presentationContext==context)return h.presentationResult;
    const float split=creaseSplit?*creaseSplit:presentationCreaseSplit();
    QJsonObject hydro{{"available",false},{"markers",QJsonArray{}},{"areas",QJsonArray{}},{"path",QJsonArray{}}};
    try {
        QJsonObject row;
        if(h.presentationRow.isEmpty()){
            row=h.single(h.settings.geometry.draft,0,0,job);h.presentationRow=row;
        }else{
            row=h.presentationRow;QJsonArray areas;const auto plane=h.waterline(h.settings.geometry.draft,0,0);
            for(const auto& station:h.settings.stations)areas.append(QJsonArray{-station.coefficients()[3],finite(h.area(Section::Station,station,plane,job).value)});
            row["sectional_areas"]=areas;
        }
        if(row["partial"].toBool() && !h.asymmetric)bad("Incomplete hydrostatic overlay");
        QJsonArray markers,areas,path;
        const auto point=[](QJsonValue value) {auto a=value.toArray();return Vec3{float(a[0].toDouble()),float(a[1].toDouble()),float(a[2].toDouble())};};
        const auto caption=[&](QString name,float value) {
            auto number=QString::number(finite(value),'f',2);
            const auto separator=context["decimal_separator"].toString(".");
            if(separator!=".")number.replace('.',separator);
            return name+'='+number;
        };
        const auto marker=[&](const char *key,QString name,float value,Vec3 p,bool compensate) {
            if(compensate)p.z+=h.minimum.z;
            markers.append(QJsonObject{{"key",key},{"text",caption(name,value)},{"p",json(p)}});
        };
        const auto buoyancy=point(row["buoyancy"]),waterplane=point(row["waterplane_cog"]);
        if(visibility["displacement"].toBool())marker("displacement","Displ",float(row["displacement"].toDouble()),buoyancy,true);
        if(h.asymmetric || std::abs(waterplane.y)<.01) {
            const float km=float(row["kmt"].toDouble());
            if(visibility["metacentric_height"].toBool())marker("km","KM",km,{buoyancy.x,buoyancy.y,km},true);
            if(visibility["lcf"].toBool())marker("lcf","LCF",waterplane.x,waterplane,true);
        }
        const float weight=float(row["weight"].toDouble());
        if(visibility["displacement"].toBool() && weight>0)marker("weight","Weight",weight,point(row["weight_cog"]),true);
        if(visibility["lateral_area"].toBool()) {
            const float submerged=float(row["lateral_area"].toDouble());const auto cog=point(row["lateral_cog"]);
            marker("lateral",context["lateral"].toString(),submerged,cog,true);
            const auto wind=h.projectedArea(h.waterline(h.settings.geometry.draft,0,0),true,job);
            if(wind.value>0)marker("wind",context["wind"].toString(),wind.value,wind.cog,false);
        }
        if(visibility["sectional_areas"].toBool()) {
            std::vector<Vec3> points;const float bwl=float(row["bwl"].toDouble()),draft=h.settings.geometry.draft;
            for(const auto value:row["sectional_areas"].toArray()) {
                auto a=value.toArray();const float area=float(a[1].toDouble());Vec3 p{float(a[0].toDouble()),0,area};
                if(bwl*draft!=0)p.z=2*(h.maximum.z-h.minimum.z)*area/(bwl*draft);
                p.z+=h.minimum.z;points.push_back(p);areas.append(QJsonObject{{"p",json(p)},{"value",area}});
            }
            if(points.size()>1) {Spline spline(std::move(points));for(int i=0;i<=600;++i)path.append(json(spline.value(double(i)/600)));}
        }
        hydro={{"available",true},{"markers",markers},{"areas",areas},{"path",path}};
    } catch(const std::exception &) {
        // Same presentation boundary as OverlaySnapshot: retain the editable
        // hull, but never show a fabricated numerical result.
    }
    h.presentationVisibility=visibility;h.presentationContext=context;
    h.presentationResult={{"crease_split",split},{"hydro",hydro}};return h.presentationResult;
}
QJsonObject Hydrostatics::calculate(const QJsonObject &request,const QString &cancelFile,const std::function<void(int,int)> &progress) {
    auto &h=*impl_;const auto &s=h.settings.geometry;const auto mode=request["mode"].toString();
    const bool auxiliaryOnly=mode=="auxiliary";
    const auto auxiliaryReport=request["report"].toString();
    if(mode!="single"&&mode!="table"&&mode!="cross"&&!auxiliaryOnly)bad("未知静水力计算类型。");
    if(auxiliaryOnly&&auxiliaryReport!="bonjean"&&auxiliaryReport!="sac"&&auxiliaryReport!="weights"&&auxiliaryReport!="sections"&&auxiliaryReport!="sterns")bad("未知静水力附加表。");
    if(!auxiliaryOnly&&s.length<=0)bad("请先设置有效船长。");
    double trim=auxiliaryOnly?0:number(request,"trim",-s.length,s.length),heel=0;
    std::vector<double> drafts,angles,masses;Vec3 cg{};bool freeTrim=false;std::vector<loading::Case> conditions;
    const auto book=request["loading_book"].toObject();const bool named=mode=="cross"&&request["use_loading_book"].toBool();
    const auto criteriaValue=named?book.value("criteria"):request.value("gz_criteria");
    const auto criteria=criteriaValue.toArray();
    const double lengthUnit=s.imperial?.3048:1.,massUnit=s.imperial?1.0160469088:1.;
    const auto legacyValue=[&](const char* key,double max,double fallback=0.){
        return request.contains(key)?number(request,key,0,max):fallback;
    };
    const double selectedRule=mode=="cross"?legacyValue("legacy_rule",4):0;
    if(selectedRule!=std::floor(selectedRule))bad("稳性规则无效。");
    legacyStability::Condition legacy;
    legacy.rule=int(selectedRule);
    if(legacy.rule){
        const double region=legacyValue("legacy_region",5);
        if(region!=std::floor(region))bad("航区无效。");
        legacy.region=int(region);
        legacy.bilgeKeel=legacyValue("legacy_bilge_keel_area",1e9)*lengthUnit*lengthUnit;
        legacy.skeg=legacyValue("legacy_skeg_area",1e9)*lengthUnit*lengthUnit;
        legacy.windArea=legacyValue("legacy_wind_area",1e9)*lengthUnit*lengthUnit;
        legacy.windHeight=legacyValue("legacy_wind_height",1e6)*lengthUnit;
        legacy.gmReduction=legacyValue("legacy_gm_reduction",1e6)*lengthUnit;
        legacy.deckAngle=legacyValue("legacy_deck_angle",180,90);
        if(legacy.deckAngle==0)legacy.deckAngle=90;
        if(legacyStability::usesWeatherAreas(legacy.rule)){
            const double angle=legacyValue("legacy_downflooding_angle",180,-1);
            if(angle>=0)legacy.downfloodingAngle=angle;
        }
        legacy.length=s.length*lengthUnit;
        legacy.beam=s.beam*lengthUnit;
        legacy.draft=s.draft*lengthUnit;
        legacy.density=s.imperial?s.density*.00045359237/std::pow(.3048,3):s.density;
    }
    if(mode=="single") {drafts={number(request,"draft",0,1e6)};heel=number(request,"heel",-85,85);}
    else if(mode=="table") {
        double start=number(request,"start",0,1e6),end=number(request,"end",start,1e6),step=number(request,"step",1e-6,1e6);
        if((end-start)/step>199+1e-8)bad("吃水表最多包含 200 行。");
        int count=int(std::floor((end-start)/step+1e-8))+1;for(int i=0;i<count;++i)drafts.push_back(start+i*step);
    } else if(mode=="cross") {
        angles=numbers(request,"angles",-180,180,181);
        if(named){conditions=loading::parse(book);for(auto& c:conditions)masses.push_back(c.mass/massUnit);
            angles.push_back(0);
        }else{
            masses=numbers(request,"displacements",1e-6,1e9,100);
            if(!criteriaValue.isUndefined()&&!criteriaValue.isArray())bad("无效的 GZ 衡准。");
            loading::validateCriteria(criteria);
        }
        if(legacy.rule)angles.insert(angles.end(),legacyStability::requiredAngles.begin(),legacyStability::requiredAngles.end());
        if(legacy.downfloodingAngle&&*legacy.downfloodingAngle<50)angles.push_back(*legacy.downfloodingAngle);
        if(named||!criteria.isEmpty()||legacy.rule){
            for(auto v:criteria)angles.push_back(v.toArray()[0].toDouble());
            std::sort(angles.begin(),angles.end());angles.erase(std::unique(angles.begin(),angles.end()),angles.end());
        }
        if(angles.size()*masses.size()>500)bad("稳性表最多包含 500 个工况。");
        if(!named)cg={float(number(request,"lcg",-1e9,1e9)),float(number(request,"tcg",-1e9,1e9)),float(number(request,"vcg",-1e9,1e9))};
        if(!request["free_trim"].isBool())bad("缺少纵倾模式。");
        freeTrim=request["free_trim"].toBool();
    }
    Job job(cancelFile,mode!="cross");job.check();QJsonObject inputs;
    for(const char *key:{"mode","report","model_name","draft","heel","trim","start","end","step","angles","displacements","lcg","tcg","vcg","free_trim","use_loading_book","loading_book","gz_criteria"})if(request.contains(key))inputs[key]=request[key];
    if(mode=="cross")for(auto key:legacyStability::fields)if(request.contains(key))inputs[key]=request[key];
    QJsonObject out{{"schema",1},{"engine","cpp-hydrostatics"},{"mode",mode},{"keel_z",h.keel},{"units",s.imperial?"imperial":"metric"},
        {"water_density",s.density},{"appendage_coefficient",s.appendage},{"inputs",inputs},{"cancelled",false}};
    QJsonArray rows;double primaryMs=0,auxiliaryMs=0;
    const int total=mode=="cross"?int(angles.size()*masses.size()):int(drafts.size());
    const QByteArray crossKey=mode=="cross"?QJsonDocument(named?QJsonObject{{"inputs",inputs},{"perpendiculars",h.principalDimensions}}:inputs).toJson(QJsonDocument::Compact):QByteArray{};
    const auto draftKey=mode=="table"?QJsonDocument(inputs).toJson(QJsonDocument::Compact):QByteArray{};
    const auto finishCross=[&]{
        out["gz_summary"]=summarizeRightingArms(rows);
        if(!legacy.rule)return;
        if((legacy.windArea==0||legacy.windHeight==0)&&s.draft>0){
            try {
                const auto wind=h.aboveWaterGeometry(s.draft,0,0,job);
                if(legacy.windArea==0)legacy.windArea=wind["wind_projection_area"].toDouble()*lengthUnit*lengthUnit;
                if(legacy.windHeight==0)legacy.windHeight=wind["wind_centroid_height"].toDouble()*lengthUnit;
            }catch(const Cancelled&){throw;}catch(const std::exception&){}
        }
        struct Case {
            legacyStability::Curve curve;
            QJsonObject upright;
            bool discontinuous=false;
        };
        std::map<std::pair<QString,double>,Case> cases;
        for(const auto& value:rows){
            const auto row=value.toObject();
            const double angle=row["heel"].toDouble();
            if(angle<0)continue;
            auto& entry=cases[{row["case_name"].toString(),row["target_displacement"].toDouble()}];
            if(row["status"]!="ok"||!row["gz"].isDouble()){entry.discontinuous=true;continue;}
            if(entry.discontinuous)continue;
            if(angle==0)entry.upright=row;
            entry.curve.emplace_back(angle,row["gz"].toDouble()*lengthUnit);
        }
        QJsonArray checks;
        for(const auto& [key,entry]:cases){
            job.check();
            auto condition=legacy;
            condition.displacement=key.second*massUnit;
            condition.kg=(entry.upright["vcg"].toDouble(cg.z)-h.keel)*lengthUnit;
            const double tcg=entry.upright["tcg"].toDouble(cg.y);
            condition.symmetric=!h.asymmetric&&std::abs(tcg*lengthUnit)<1e-5;
            auto result=legacyStability::evaluate(condition,entry.curve);
            result["case_name"]=key.first;
            result["target_displacement"]=key.second;
            checks.append(result);
        }
        out["legacy_stability"]=checks;
    };
    if(progress)progress(0,total);
    if(mode=="cross") {
        const auto cached=h.crossResults.find(crossKey);
        if(cached!=h.crossResults.end()) {
            rows=cached->second;
            for(qsizetype i=0;i<rows.size();++i){auto row=rows[i].toObject();row["evaluations"]=0;rows[i]=row;}
        }
    }else if(mode=="table"&&draftKey==h.draftTableKey)rows=h.draftTable;
    if(!rows.isEmpty()){
        job.check();
        if(mode=="cross")finishCross();
        out["rows"]=rows;out["elapsed_ms"]=double(job.clock.elapsed());out["mesh_build_ms"]=h.buildMs;
        out["volume_evaluations"]=0;out["section_evaluations"]=0;out["cache_hits"]=rows.size();out["result_cache_hit"]=true;
        out["auxiliary_area_evaluations"]=0;out["auxiliary_family_ms"]=QJsonObject{};
        out["primary_ms"]=job.clock.nsecsElapsed()/1e6;out["auxiliary_ms"]=0;
        if(progress)progress(total,total);return out;
    }
    try {
        if(mode=="cross")for(size_t ci=0;ci<masses.size();++ci) {
            double mass=masses[ci];const auto* condition=named?&conditions[ci]:nullptr;
            bool previousValid=false;double integral=0,previousAngle=0,previousGz=0;
            for(size_t i=0;i<angles.size();++i) {
                job.check();QJsonObject row;
                try {
                    row=h.balance(mass,angles[i],trim,freeTrim,cg,job,condition);
                    if(condition){
                        const auto p=row["plane"].toArray();auto g=condition->gravity({0,0,1});
                        row["lcg"]=g.x/lengthUnit;row["tcg"]=g.y/lengthUnit;row["vcg"]=g.z/lengthUnit;
                        row["gg0"]=condition->fsm/condition->mass/lengthUnit;
                        if(std::abs(p[2].toDouble())>1e-8){for(auto key:{"aft","forward"}){
                            auto x=h.principalDimensions[QString(key)+"_perpendicular_m"];
                            if(x.isDouble())row[QString(key)+"_draft"]=(-p[3].toDouble()-p[0].toDouble()*x.toDouble()/lengthUnit)/p[2].toDouble()-h.keel;
                        }}

                    }
                    if(condition&&angles[i]==0){previousValid=false;integral=0;}
                    if(previousValid)integral+=.5*(previousGz+row["gz"].toDouble())*radians(angles[i]-previousAngle);
                    if(i==0||(condition&&angles[i]==0))previousValid=angles[i]==0;
                    row["gz_integral"]=previousValid?QJsonValue(integral):QJsonValue(QJsonValue::Null);previousAngle=angles[i];previousGz=row["gz"].toDouble();
                } catch(const Cancelled &) {throw;} catch(const std::exception &e) {
                    previousValid=false;row={{"status","error"},{"message",QString::fromUtf8(e.what())},{"heel",angles[i]},{"target_displacement",mass}};
                }
                if(condition)row["case_name"]=condition->name;
                for(auto v:criteria){auto c=v.toArray();if(c[0].toDouble()!=angles[i])continue;
                    const double req=c[1].toDouble()/lengthUnit;row["required_gz"]=req;
                    if(row["status"]=="ok")row["gz_margin"]=row["gz"].toDouble()-req;}

                rows.append(row);
                if(progress)progress(int(rows.size()),total);
            }
        } else for(double draft:drafts) {
            job.check();
            try {
                auto row=h.single(float(draft),float(heel),float(trim),job);
                // Compute this once for the design report, not for draft series,
                // resistance jobs, or other consumers of the basic hydro row.
                if(mode=="single"&&request["include_auxiliary"].toBool()&&row["status"]=="ok"){
                    const auto values=[&](const char* key){return row.value(key).toArray();};
                    const auto buoyancy=values("buoyancy");
                    const auto wlMin=values("wl_min");
                    const auto subMin=values("sub_min"),subMax=values("sub_max");
                    const auto lateral=values("lateral_cog"),bulb=values("bulb_cog");
                    const double waterlineLength=row["lwl"].toDouble();
                    if(waterlineLength>0)
                        row["lcb_percent"]=100*((buoyancy.at(0).toDouble()-wlMin.at(0).toDouble())/waterlineLength-.5);
                    row["bmt"]=row["kmt"].toDouble()-buoyancy.at(2).toDouble();
                    row["bml"]=row["kml"].toDouble()-buoyancy.at(2).toDouble();
                    row["submerged_length"]=subMax.at(0).toDouble()-subMin.at(0).toDouble();
                    row["submerged_beam"]=subMax.at(1).toDouble()-subMin.at(1).toDouble();
                    if(row["lateral_area"].toDouble()>0){
                        row["lateral_centroid_x"]=lateral.at(0);
                        row["lateral_centroid_z"]=lateral.at(2).toDouble()+h.minimum.z;
                    }
                    const double bulbArea=row["bulb_area"].toDouble(),midshipArea=row["midship_area"].toDouble();
                    if(bulbArea>0){
                        row["bulb_section_x"]=bulb.at(0);
                        row["bulb_centroid_z"]=bulb.at(2);
                        if(midshipArea>0)row["bulb_section_coefficient"]=bulbArea/midshipArea;
                    }
                    const double shellWeight=row["weight"].toDouble(),displacement=row["displacement"].toDouble();
                    const double waterplaneArea=row["waterplane_area"].toDouble();
                    const double waterDensity=s.density/(s.imperial?2240.:1.);
                    if(heel==0&&trim==0&&shellWeight>0&&displacement>0&&waterplaneArea>0&&waterDensity>0){
                        const double draftChange=(shellWeight-displacement)/(waterplaneArea*waterDensity);
                        row["shell_draft_change"]=draftChange;
                        if(draft+draftChange>=0)row["shell_estimated_draft"]=draft+draftChange;
                        if(std::abs(shellWeight/displacement-1)<.1){
                            const auto gravity=values("weight_cog");
                            const double gmt=row["kmt"].toDouble()-gravity.at(2).toDouble();
                            const double gml=row["kml"].toDouble()-gravity.at(2).toDouble();
                            row["shell_gmt"]=gmt;
                            row["shell_gml"]=gml;
                            if(gmt>1e-8)
                                row["shell_estimated_heel"]=(gravity.at(1).toDouble()-buoyancy.at(1).toDouble())/gmt*180/Pi;
                            if(gml>1e-8)
                                row["shell_estimated_trim_angle"]=(buoyancy.at(0).toDouble()-gravity.at(0).toDouble())/gml*180/Pi;
                        }
                    }
                    if(shellWeight>0&&std::abs(buoyancy.at(1).toDouble())*lengthUnit>.01){
                        const auto gravity=values("weight_cog");
                        const Rotation rotation(float(heel),float(trim),s.length,h.keel);
                        const auto projected=rotation({float(gravity.at(0).toDouble()),float(gravity.at(1).toDouble()),
                            float(gravity.at(2).toDouble()+h.minimum.z)});
                        const double longitudinal=buoyancy.at(0).toDouble()-projected.x;
                        row["shell_transverse_form_lever"]=buoyancy.at(1);
                        row["shell_transverse_righting_lever"]=buoyancy.at(1).toDouble()-projected.y;
                        row["shell_longitudinal_form_lever"]=buoyancy.at(0);
                        row["shell_longitudinal_righting_lever"]=longitudinal;
                        row["shell_longitudinal_moment"]=longitudinal*lengthUnit*displacement*massUnit*9.807;
                        const double gml=row["kml"].toDouble()-projected.z;
                        if(gml>0)row["shell_trim_increment"]=longitudinal/gml/radians(1.);
                    }
                    double port,starboard,leak;
                    h.projectedBounds({0,1,0},port,starboard,leak,job);
                    out["design_dimensions"]=QJsonObject{{"length",s.length},{"beam",s.beam},
                        {"overall_length",h.maximum.x-h.minimum.x},{"overall_beam",starboard-port}};
                    try {
                        auto geometry=h.aboveWaterGeometry(float(draft),float(heel),float(trim),job);
                        if(!geometry.isEmpty()&&std::abs(draft-s.draft)<1e-6&&heel==0&&trim==0&&waterlineLength>0){
                            const auto& control=h.surface.level(0);
                            double lowest=std::numeric_limits<double>::infinity();
                            const double hullLength=h.maximum.x-h.minimum.x;
                            for(const auto& edge:control.edges){
                                if(edge.faces.size()!=1)continue;
                                for(auto index:edge.points){
                                    const auto point=control.points[index].position;
                                    if(std::abs(point.y)>1e-4)lowest=std::min(lowest,double(point.z));
                                }
                            }
                            if(std::isfinite(lowest)&&hullLength>0){
                                const double height=lowest-h.minimum.z-draft;
                                geometry["legacy_opening_height"]=height;
                                geometry["legacy_opening_height_percent"]=100*height/hullLength;
                                geometry["legacy_stability_estimate"]=
                                    (row["bwl"].toDouble()+2*height)/waterlineLength+10*draft*lengthUnit;
                            }
                        }
                        if(!geometry.isEmpty())row["above_water_geometry"]=geometry;
                    } catch(const Cancelled&){throw;} catch(const std::exception&) {
                        // Optional geometry cannot invalidate a completed hydro result.
                    }
                }
                rows.append(row);
            }
            catch(const Cancelled &) {throw;} catch(const std::exception &e) {rows.append(QJsonObject{{"status","error"},{"message",QString::fromUtf8(e.what())},{"draft",draft},{"heel",heel},{"trim",trim}});}
            if(progress)progress(int(rows.size()),total);
        }
        primaryMs=job.clock.nsecsElapsed()/1e6;
        if(auxiliaryOnly||(mode=="single"&&request["include_auxiliary"].toBool())){
            try{
                if(!auxiliaryOnly){
                    const auto base=rows.first().toObject();
                    if(base["status"]!="ok"||(base["partial"].toBool()&&!h.asymmetric))
                        bad("本次静水力计算不完整，未生成附加表。");
                }
                out["auxiliary"]=h.auxiliary(auxiliaryOnly?auxiliaryReport:QStringLiteral("all"),job);
            }
            catch(const Cancelled&){throw;}
            catch(const std::exception& e){out["auxiliary"]=QJsonObject{{"status","error"},{"message",QString::fromUtf8(e.what())},{"files",QJsonArray{}}};}
        }
        auxiliaryMs=job.clock.nsecsElapsed()/1e6-primaryMs;
    } catch(const Cancelled &e) {out["cancelled"]=true;out["message"]=QString::fromUtf8(e.what());}
    if((mode=="cross"||mode=="table")&&!out["cancelled"].toBool()&&rows.size()==total){
        const bool complete=std::all_of(rows.cbegin(),rows.cend(),[](const QJsonValue &row){return row.toObject()["status"]=="ok";});
        if(complete&&mode=="cross"){
            if(h.crossResults.size()>=16)h.crossResults.clear();
            h.crossResults[crossKey]=rows;
        }
        if(complete&&mode=="table"&&drafts.size()*(1+h.settings.stations.size())<=20000){
            h.draftTableKey=draftKey;
            h.draftTable=rows;
        }
    }
    out["result_cache_hit"]=false;
    if(mode=="cross"&&!out["cancelled"].toBool())finishCross();
    out["rows"]=rows;out["elapsed_ms"]=double(job.clock.elapsed());out["mesh_build_ms"]=h.buildMs;
    out["volume_evaluations"]=job.evaluations;out["section_evaluations"]=job.sections;
    out["cache_hits"]=job.cacheHits;out["auxiliary_area_evaluations"]=job.areaEvaluations;
    out["auxiliary_family_ms"]=job.auxiliaryFamilyMs;out["primary_ms"]=primaryMs;out["auxiliary_ms"]=auxiliaryMs;return out;
}
QJsonObject Hydrostatics::defaults(const QString &encoding) {
    auto &h=*impl_;const auto &s=h.settings;QJsonArray angles,masses;
    for(float a:s.angles)angles.append(a);
    if(s.increments && s.massStep>0 && (s.maxMass-s.minMass)/s.massStep<=99) {
        for(int i=0;i<100 && s.minMass+i*s.massStep<=s.maxMass+1e-6;++i)if(s.minMass+i*s.massStep>0)masses.append(double(s.minMass+i*s.massStep));
    } else for(float m:s.masses)masses.append(m);
    QJsonObject out{{"start",s.start},{"end",s.end},{"step",s.step},{"trim",s.trim},{"draft",s.geometry.draft},{"keel_z",h.keel},
        {"vcg",s.vcg},{"free_trim",s.freeTrim},{"cross_trim",s.trims.empty()?0:s.trims[0]},{"length",s.geometry.length},
        {"name",decodeFbmText(s.name,encoding)},{"coefficient_basis",s.geometry.actualCoefficients?1:0},{"angles",angles},{"displacements",masses}};
    try {
        Job job({});auto plane=h.waterline(s.geometry.draft,0,0);auto p=plane.coefficients();double lo,hi,leak;
        h.projectedBounds({p[0],p[1],p[2]},lo,hi,leak,job);
        if(-double(p[3])<=leak+1e-7){
            const auto v=h.volume(plane,0,0,false,job);
            if(v.mass>0){
                out["design_displacement"]=v.mass;
                out["design_buoyancy_x"]=v.buoyancy.x;
                out["design_buoyancy_y"]=v.buoyancy.y;
            }
        }
    } catch(const std::exception &) { /* Ranges remain editable for an incomplete hull. */ }
    return out;
}
}
