// GPL-2.0-or-later. File interpretation and construction adapted from Plus
// FreeEdit.File_ImportCarene/Chines/Hull/Surface and FreeShip.ImportChines.
// Original FREE!ship/Plus authorship applies; see NOTICE.md.
#include "curve_import.h"
#include "native/geometry.h"
#include "native/subdivision.h"
#include <QFile>
#include <QHash>
#include <QSet>
#include "exchange_text.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <tuple>

namespace fs::exchange {
namespace {
using Curve=QVector<Vec3>;
[[noreturn]] void bad(const QString& why){throw std::invalid_argument(("曲线导入："+why).toUtf8().constData());}
double stored(double x){volatile float f=float(x);if(!std::isfinite(f)||std::abs(f)>1e9)bad("坐标超出范围。");return f;}
double value(const QString& text, bool allowDecimalComma = false) {
    QString number = text.trimmed();
    if (allowDecimalComma)
        number.replace(',', '.');
    bool ok = false;
    const double result = number.toDouble(&ok);
    if (!ok || !std::isfinite(result) || std::abs(result) > 1e9)
        bad("无效数字：" + text.left(40));
    return result;
}
int count(QString text,int low,int high){bool ok=false;int n=text.trimmed().toInt(&ok);if(!ok||n<low||n>high)bad("数量或单位标识无效："+text.left(40));return n;}
double scale(const QString& u){if(u=="m"||u=="ft")return 1;if(u=="mm")return .001;if(u=="cm")return .01;if(u=="in")return .0254;bad("未知单位。");}
QString unitFromHeader(const QString& line) {
    bool ok = false;
    const int code = line.trimmed().toInt(&ok);
    if (ok && code == 0) return QStringLiteral("m");
    if (ok && code == 1) return QStringLiteral("ft");
    return {};
}
Vec3 point(QString line,double factor,bool fullPrecision,bool allowDecimalComma){
    auto fields=line.simplified().split(' ',Qt::SkipEmptyParts);if(fields.size()!=3)bad("每行必须有 X Y Z 三个坐标。");
    auto coordinate=[&](int at){const double v=value(fields[at],allowDecimalComma)*factor;return fullPrecision?v:stored(v);};
    return {coordinate(0),coordinate(1),coordinate(2)};
}
struct Reader {
    QStringList lines;int at=0;
    explicit Reader(const QByteArray& bytes){
        if(bytes.count('\n')>400000)bad("文件行数超过 400000。");
        const QString text=decodeExchangeText(bytes);
        lines=text.split('\n');for(auto& s:lines){if(s.endsWith('\r'))s.chop(1);if(s.size()>16384)bad("单行记录过长。");}
    }
    QString next(){if(at>=lines.size())bad("文件被截断。");return lines[at++];}
    void end(){while(at<lines.size())if(!next().trimmed().isEmpty())bad("文件末尾有多余数据。");}
};
struct Parsed {QVector<Curve> curves;QVector<double> stations;QString units="m",name,designer;int columns=8;double density=1.025;};
void appendCurve(Parsed& p,Curve& curve){
    if(curve.isEmpty())return;
    if(curve.size()<2)bad("每条曲线至少需要两个点。");
    bool distinct=false;for(int i=1;i<curve.size();++i){
        const auto a=curve[i-1],b=curve[i];
        if(a.x==b.x&&a.y==b.y&&a.z==b.z)bad("曲线中有连续重复点。");
        distinct|=a.x!=b.x||a.y!=b.y||a.z!=b.z;
    }
    if(!distinct||p.curves.size()>=256)bad("曲线退化或数量超过 256。");
    p.curves.append(std::move(curve));curve.clear();
}
Parsed parse(Reader& r,const QString& format,const Options& o,bool fullPrecision=false){
    Parsed p;p.columns=o.columns?o.columns:8;int total=0;
    const bool allowDecimalComma = format == "chines" || format == "surface";
    auto add=[&](Curve& curve,QString line,double factor){if(++total>100000)bad("输入坐标超过 100000 个。");curve.append(point(line,factor,fullPrecision,allowDecimalComma));};
    if(format=="hull"){
        p.units="ft";p.density=1.0;
        const int chines=count(r.next(),2,256);QVector<Curve> basic(chines),intermediate(chines);
        auto block=[&](QVector<Curve>& curves,int rows){
            for(int row=0;row<rows;++row)for(auto& curve:curves){
                const auto y=stored(stored(value(r.next()))/12),z=stored(stored(value(r.next()))/12),x=stored(stored(value(r.next()))/12);
                curve.append({x,y,z});
            }
        };
        block(basic,5);r.next(); // HUL separates the two fixed station tables by one record.
        block(intermediate,13);p.curves=o.intermediateBulkheads?intermediate:basic;p.columns=o.intermediateBulkheads?13:5;
        double maxX=p.curves[0][0].x;for(const auto& curve:p.curves)for(auto v:curve)maxX=std::max(maxX,v.x);
        for(auto& curve:p.curves)for(auto& v:curve)v.x=stored(maxX-v.x);
        // Both tables and all station offsets are inches. Preserve the old
        // final imperial project, converting directly to feet instead of first
        // converting to metres and scaling the whole project again. The old
        // 0.024 station multiplier differed from the correct point multiplier.
        for(int i=0;i<8;++i)p.stations.append(stored(maxX-stored(stored(value(r.next()))/12)));
        for(int i=0;i<9;++i)r.next(); // Rig data is not part of the hull geometry.
        p.designer=r.next().trimmed();p.name=r.next().trimmed();r.end();
    }else if(format=="carene"){
        p.name=r.next().left(18).trimmed();p.units=o.units;const auto factor=scale(o.units);
        Curve curve;bool active=false;
        while(r.at<r.lines.size()){
            auto line=r.next().trimmed();
            if(line.startsWith("LINE")){
                appendCurve(p,curve);active=true;r.next(); // Carene's line heading record.
            }else if(line.isEmpty()){appendCurve(p,curve);active=false;}
            else {if(!active)bad("坐标须在 LINE 段落中，不能跳过未知记录。");add(curve,line,factor);}
        }
        appendCurve(p,curve);
    }else{
        const QString header = unitFromHeader(r.lines.first());
        if (!header.isEmpty()) r.next();
        const QString units = o.textCurveUnits.isEmpty() ? (header.isEmpty() ? QStringLiteral("m") : header)
                                                       : o.textCurveUnits;
        p.units = units == "ft" ? "ft" : "m";
        const double factor = scale(units);
        Curve curve;
        while(r.at<r.lines.size()){
            auto line=r.next().trimmed();
            if(line.compare("EOF",Qt::CaseInsensitive)==0){appendCurve(p,curve);r.end();break;}
            if(line.isEmpty())appendCurve(p,curve);else add(curve,line,factor);
        }
        appendCurve(p,curve);
    }
    if(p.curves.size()<(fullPrecision?1:2))bad(fullPrecision?"至少需要一条曲线。":"至少需要两条曲线。");
    // HUL tables also need the same zero-length/repeated-sample checks.
    if(format=="hull"){Parsed checked;for(auto curve:p.curves)appendCurve(checked,curve);}
    if(p.name.size()>256||p.designer.size()>256)bad("名称或设计者字段过长。");
    return p;
}
Curve sample(const Curve& curve,int n){
    std::vector<native_geometry::Vec3> points;for(auto p:curve)points.push_back({float(p.x),float(p.y),float(p.z)});
    native_geometry::Spline spline(std::move(points));Curve result;result.reserve(n);
    for(int i=0;i<n;++i){auto p=spline.value(double(i)/(n-1));result.append({stored(p.x),stored(p.y),stored(p.z)});}return result;
}
Curve fit(const Curve& samples,int& clipped){
    // Solve C[i-1] + 4*C[i] + C[i+1] = 6*S[i], with fixed endpoints.
    // The system is strictly diagonally dominant. O(n) elimination avoids the
    // old dense inverse and Single inverse coefficients; store only the final
    // control coordinates as Single, as required by the model format.
    const int n=samples.size();Curve rhs=samples;QVector<double> diagonal(n,4);diagonal[0]=diagonal[n-1]=1;
    for(int i=1;i<n-1;++i){rhs[i].x*=6;rhs[i].y*=6;rhs[i].z*=6;}
    for(int i=1;i<n-1;++i){const double f=1/diagonal[i-1];if(i>1)diagonal[i]-=f;rhs[i].x-=f*rhs[i-1].x;rhs[i].y-=f*rhs[i-1].y;rhs[i].z-=f*rhs[i-1].z;}
    for(int i=n-2;i>0;--i){rhs[i].x=(rhs[i].x-rhs[i+1].x)/diagonal[i];rhs[i].y=(rhs[i].y-rhs[i+1].y)/diagonal[i];rhs[i].z=(rhs[i].z-rhs[i+1].z)/diagonal[i];}
    for(int i=0;i<n;++i){auto& p=rhs[i];p={stored(p.x),stored(p.y),stored(p.z)};
        if(samples[i].y>=0&&p.y<0){p.y=0;++clipped;}
    }
    return rhs;
}
using Edge=std::pair<EntityId,EntityId>;
Edge edge(EntityId a,EntityId b){return std::minmax(a,b);}
struct Builder {
    Document d;std::map<std::tuple<double,double,double>,EntityId> points;
    std::map<Edge,int> uses;QSet<Edge> creases;
    QSet<EntityId> pinned;
    EntityId add(Vec3 p){
        const auto key=std::make_tuple(p.x,p.y,p.z);auto i=points.find(key);if(i!=points.end())return i->second;
        if(d.model.points.size()>=100000)bad("控制点数量超限。");
        ControlPoint c;c.id=d.model.points.size()+1;c.position=p;d.model.points.append(c);points.emplace(key,c.id);return c.id;
    }
    EntityId layer(QString name,bool symmetric,bool developable){Layer l;l.id=d.model.layers.size()+1;l.name=name;l.color=0xb4b4b4;l.symmetric=symmetric;l.developable=developable;d.model.layers.append(l);return l.id;}
    void face(QVector<EntityId> ids,EntityId layerId){
        QVector<EntityId> unique;for(auto id:ids)if(!unique.contains(id))unique.append(id);if(unique.size()<3)return;
        for(int i=0;i<unique.size();++i)++uses[edge(unique[i],unique[(i+1)%unique.size()])];
        d.model.faces.append({EntityId(d.model.faces.size()+1),layerId,std::move(unique)});
    }
    void finish(const Parsed& p,int precision,bool symmetric,int clipped){
        auto& m=d.model;QHash<EntityId,int> incidentFaces,incidentCreases;
        for(auto f:m.faces)for(auto id:f.points)++incidentFaces[id];
        // Remove only construction points/layers with no face, then remap all
        // retained curve and face references. Source markers remain untouched.
        QHash<EntityId,EntityId> ids,layers;QVector<ControlPoint> kept;
        for(auto point:m.points)if(incidentFaces[point.id]){ids[point.id]=kept.size()+1;point.id=kept.size()+1;kept.append(point);}
        m.points=std::move(kept);QSet<EntityId> usedLayers;for(auto f:m.faces)usedLayers.insert(f.layer);
        QVector<Layer> keptLayers;for(auto layer:m.layers)if(usedLayers.contains(layer.id)){layers[layer.id]=keptLayers.size()+1;layer.id=keptLayers.size()+1;keptLayers.append(layer);}m.layers=std::move(keptLayers);
        for(auto& f:m.faces){f.layer=layers[f.layer];for(auto& id:f.points)id=ids[id];}
        for(auto& curve:d.controlCurves){for(auto& id:curve){if(!ids.contains(id))bad("控制曲线含无面点。");id=ids[id];}}
        for(auto [key,n]:uses){const bool crease=n!=2||creases.contains(key);const auto a=ids[key.first],b=ids[key.second];
            m.edges.append({EntityId(m.edges.size()+1),a,b,crease});if(crease){++incidentCreases[a];++incidentCreases[b];}}
        incidentFaces.clear();for(auto f:m.faces)for(auto id:f.points)++incidentFaces[id];
        using native_geometry::VertexType;
        QSet<EntityId> fixedIds;
        for(auto id:pinned)if(ids.contains(id))fixedIds.insert(ids[id]);
        for(auto& point:m.points){
            const int n=incidentCreases[point.id];
            const auto type=fixedIds.contains(point.id)||incidentFaces[point.id]<2||n>=3?VertexType::Corner:
                n==2?VertexType::Crease:n==1?VertexType::Dart:VertexType::Regular;
            point.vertexType=int(type);
        }
        m.units=p.units=="ft"?"imperial":"metric";m.precision=precision;m.name=p.name;m.designer=p.designer;
        m.waterDensity=stored(p.density);if(p.units=="ft")m.waterDensity=stored(m.waterDensity*1000*.3048*.3048*.3048/.45359237);
        if(m.points.isEmpty())bad("曲线没有生成有效曲面。");
        auto lo=m.points[0].position,hi=lo;
        for(auto point:m.points){const auto v=point.position;lo.x=std::min(lo.x,v.x);lo.y=std::min(lo.y,v.y);lo.z=std::min(lo.z,v.z);hi.x=std::max(hi.x,v.x);hi.y=std::max(hi.y,v.y);hi.z=std::max(hi.z,v.z);}
        m.length=stored(hi.x-lo.x);m.beam=stored(symmetric?2*std::max(std::abs(lo.y),std::abs(hi.y)):hi.y-lo.y);m.draft=0;
        d.markers=p.curves;d.stations=p.stations;
        d.notes<<"请在工程设置中填写设计吃水。";
        if(clipped)d.notes<<QString("已将 %1 个越过中心面的拟合坐标限制到 Y=0；请核对原曲线。").arg(clipped);
        d.validate();
    }
};

void chineFaces(Builder& b,const QVector<QVector<EntityId>>& ids){
    const int c=ids.size(),n=ids.front().size();
    QVector<EntityId> layers;
    for(int i=0;i<c-1;++i)layers.append(b.layer("Strake "+QString::number(i+1),true,true));
    for(int j=1;j<n;++j)for(int i=1;i<c;++i)b.face({ids[i][j],ids[i][j-1],ids[i-1][j-1],ids[i-1][j]},layers[i-1]);
    for(const auto& curve:ids)for(int j=1;j<n;++j)if(curve[j]!=curve[j-1])b.creases.insert(edge(curve[j-1],curve[j]));
    for(int i=1;i<c;++i)b.creases.insert(edge(ids[i-1].back(),ids[i].back()));
    QVector<EntityId> boundary,centre;
    for(int i=c-1;i>0;--i)boundary.append(ids[i].back());
    for(int j=n-1;j>=0;--j)boundary.append(ids[0][j]);
    for(int i=1;i<c;++i)boundary.append(ids[i][0]);
    for(auto id:boundary){auto p=b.d.model.points[id-1].position;p.y=0;centre.append(b.add(p));}
    const auto closing=b.layer("Close hull",true,false);
    for(int i=1;i<boundary.size();++i)b.face({centre[i],centre[i-1],boundary[i-1],boundary[i]},closing);
}

Vec3 subtract(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
double dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 mix(Vec3 a,Vec3 b,double factor){return {a.x+(b.x-a.x)*factor,a.y+(b.y-a.y)*factor,a.z+(b.z-a.z)*factor};}
Vec3 quantize(Vec3 p){return {stored(p.x),stored(p.y),stored(p.z)};}
QVector<double> uniform(int count){
    QVector<double> knots;knots.reserve(count);
    for(int i=0;i<count;++i)knots.append(double(i)/(count-1));
    return knots;
}
void sortKnots(QVector<double>& knots){
    std::sort(knots.begin(),knots.end());
    knots.erase(std::unique(knots.begin(),knots.end()),knots.end());
}
// Interpolate between consecutive TXT coordinates without fitting a spline
// through them. Additional mesh knots can only split those same segments.
struct Polyline {
    Curve points;
    QVector<double> knots;
    Vec3 at(double t)const{
        const auto i=std::lower_bound(knots.cbegin(),knots.cend(),t)-knots.cbegin();
        if(i==0)return points.front();
        if(i==knots.size())return points.back();
        if(t==knots[i])return points[i];
        return mix(points[i-1],points[i],(t-knots[i-1])/(knots[i]-knots[i-1]));
    }
    double closest(Vec3 target)const{
        double closest=0,best=std::numeric_limits<double>::infinity();
        for(int i=1;i<points.size();++i){
            const auto delta=subtract(points[i],points[i-1]);
            const double length=dot(delta,delta);
            const double fraction=length?std::clamp(dot(subtract(target,points[i-1]),delta)/length,0.,1.):0;
            const auto error=subtract(target,mix(points[i-1],points[i],fraction));
            const double distance=dot(error,error);
            if(distance<best){best=distance;closest=knots[i-1]+(knots[i]-knots[i-1])*fraction;}
        }
        return closest;
    }
};
Polyline exactPolyline(const Curve& points){
    QVector<double> knots{0};knots.reserve(points.size());
    for(int i=1;i<points.size();++i){
        const auto delta=subtract(points[i],points[i-1]);
        knots.append(knots.back()+std::sqrt(dot(delta,delta)));
    }
    const double length=knots.back();
    for(auto& t:knots)t/=length;
    return {points,std::move(knots)};
}

QString fixedName(int index,int sourceCount,bool chines){
    return chines?QString("折角线 %1").arg(index+1):
        index>=sourceCount?QString("约束曲线 %1").arg(index-sourceCount+1):QString("曲线 %1").arg(index+1);
}
[[noreturn]] void cannotFix(int index,int sourceCount,bool chines,const QString& why){
    bad(QString("无法固定%1。%2").arg(fixedName(index,sourceCount,chines),why));
}
void checkFixedSize(qsizetype rows,qsizetype columns,int precision){
    if(qint64(rows-1)*(columns-1)*8*(qint64(1)<<(2*precision))>1000000)
        bad("保留固定曲线的全部坐标后，细分面数超过限制。请减少拟合点数或将输入拆分为几段。");
}
void checkCancelled(const std::atomic_bool* cancel){
    if(cancel&&cancel->load(std::memory_order_relaxed))bad("已取消。");
}
QVector<EntityId> compact(QVector<EntityId> points){
    points.erase(std::unique(points.begin(),points.end()),points.end());return points;
}
void pin(Builder& b,const QVector<EntityId>& chain,int index,int count,bool chines){
    QSet<EntityId> seen;
    if(chain.size()<2)cannotFix(index,count,chines,"曲线在船模坐标精度下退化。");
    for(int i=0;i<chain.size();++i){
        const auto id=chain[i];
        if(seen.contains(id))cannotFix(index,count,chines,"曲线重复经过同一控制点。");
        seen.insert(id);b.pinned.insert(id);
        if(i){
            const auto key=edge(chain[i-1],id);
            const auto use=b.uses.find(key);
            if(use==b.uses.end()||use->second>2)cannotFix(index,count,chines,"该线段无法接入有效的船面。");
            b.creases.insert(key);
        }
    }
}

Document fixedChineHull(Parsed parsed,const Options& options,const QSet<int>& fixed,QHash<int,int>& attached,
                        const std::atomic_bool* cancel){
    Builder b;
    const int n=options.columns?options.columns:8,c=parsed.curves.size();
    if(n<2||n>100)bad("每条折角线的拟合点数须在 2–100 之间。");
    auto knots=uniform(n);
    int clipped=0;
    QVector<Polyline> paths;
    for(int i=0;i<c;++i){
        checkCancelled(cancel);
        const auto& curve=parsed.curves[i];
        for(auto p:curve)if(p.y<0)bad("折角线输入应为 Y≥0 的半船，请先核对坐标方向。");
        if(fixed.contains(i)){
            paths.append(exactPolyline(curve));
            knots.append(paths.back().knots);
        }else paths.append({fit(sample(curve,n),clipped),uniform(n)});
    }
    sortKnots(knots);
    checkFixedSize(c+1,knots.size(),2);
    QVector<QVector<EntityId>> ids(c);
    for(int i=0;i<c;++i){
        checkCancelled(cancel);
        for(double t:knots)ids[i].append(b.add(quantize(paths[i].at(t))));
    }
    chineFaces(b,ids);
    for(int i=0;i<c;++i){
        auto chain=compact(ids[i]);
        if(fixed.contains(i)){pin(b,chain,i,c,true);attached.insert(i,b.d.controlCurves.size());}
        if(chain.size()<2)bad("有折角线未形成有效的船体边。");
        b.d.controlCurves.append(std::move(chain));
    }
    b.finish(parsed,2,true,clipped);
    return std::move(b.d);
}

struct Station { double position; int curve; Polyline profile; };
struct Guide { int curve; Polyline path; double order; };
bool samePoint(Vec3 a,Vec3 b){
    const auto delta=subtract(a,b);
    const double magnitude=std::max({std::abs(a.x),std::abs(a.y),std::abs(a.z),std::abs(b.x),std::abs(b.y),std::abs(b.z),1e-6});
    const double rounding=4*std::numeric_limits<float>::epsilon()*magnitude;
    return dot(delta,delta)<=rounding*rounding;
}
bool atStation(const Curve& curve){return std::all_of(curve.begin(),curve.end(),[&](Vec3 p){return p.x==curve.front().x;});}
struct GridSection {
    Polyline profile;
    QVector<double> bands;
    Curve anchors;
    int fixedCurve=-1;
};

Document fixedSurfaceHull(Parsed parsed,int sourceCount,const Options& options,const QSet<int>& fixed,
                          QHash<int,int>& attached,const std::atomic_bool* cancel){
    const int rows=options.rows,columns=options.columns?options.columns:std::max(3,sourceCount);
    if(rows<3||rows>100||columns<3||columns>100)bad("曲面网格的行数、列数须在 3–100 之间。");
    QVector<Station> stations;
    QVector<Guide> guides;
    const auto guideIndex=std::find_if(fixed.cbegin(),fixed.cend(),[=](int i){return i>=sourceCount;});
    const bool hasGuide=guideIndex!=fixed.cend();
    const double direction=hasGuide&&parsed.curves.front().front().x>parsed.curves[sourceCount-1].front().x?-1.:1.;
    for(int i=0;i<sourceCount;++i){
        const auto& points=parsed.curves[i];
        const double u=hasGuide?direction*points.front().x:double(i);
        if(hasGuide&&(!atStation(points)||(!stations.isEmpty()&&u<=stations.back().position)))
            cannotFix(*guideIndex,sourceCount,false,"外加曲线需要按 X 连续排列的横剖线。");
        stations.append({u,i,exactPolyline(points)});
    }
    const double first=stations.front().position,last=stations.back().position;
    QVector<double> across;
    for(double t:uniform(columns)){
        const double index=t*(sourceCount-1);
        const int left=std::min(sourceCount-2,int(index));
        across.append(stations[left].position+(stations[left+1].position-stations[left].position)*(index-left));
    }
    for(int i=sourceCount;i<parsed.curves.size();++i)if(fixed.contains(i)){
        checkCancelled(cancel);
        auto points=parsed.curves[i];
        for(auto& p:points){
            const double u=direction*p.x;
            if(u<first&&stored(u)==stored(first))p.x=direction*first;
            if(u>last&&stored(u)==stored(last))p.x=direction*last;
        }
        if(atStation(points)){
            const double u=direction*points.front().x;
            if(u<first||u>last)cannotFix(i,sourceCount,false,"横剖线位于船体范围之外。");
            const auto at=std::lower_bound(stations.begin(),stations.end(),u,[](const Station& s,double v){return s.position<v;});
            const Station station{u,i,exactPolyline(points)};
            if(at!=stations.end()&&at->position==u){
                if(fixed.contains(at->curve))cannotFix(i,sourceCount,false,"同一站位有两条固定横剖线。");
                *at=station;
            }else stations.insert(at,station);
        }else{
            Polyline path{points,{}};
            if(direction*path.points.front().x>direction*path.points.back().x)std::reverse(path.points.begin(),path.points.end());
            for(auto p:path.points){
                const double u=direction*p.x;
                if(!path.knots.isEmpty()&&u<=path.knots.back())
                    cannotFix(i,sourceCount,false,"外加纵向曲线的 X 坐标需连续递增或递减。");
                if(u<first||u>last)cannotFix(i,sourceCount,false,"曲线伸出船体的艏艉范围。");
                path.knots.append(u);
            }
            across.append(path.knots);
            guides.append({i,std::move(path),0});
        }
    }
    for(const auto& station:stations)if(fixed.contains(station.curve))across.append(station.position);
    sortKnots(across);
    const auto regular=uniform(rows);
    const auto profileAt=[&](double u){
        const auto it=std::lower_bound(stations.cbegin(),stations.cend(),u,[](const Station& s,double v){return s.position<v;});
        if(it!=stations.cend()&&u==it->position&&fixed.contains(it->curve))return GridSection{it->profile,{},{},it->curve};
        const auto right=it==stations.cbegin()?it+1:std::min(it,stations.cend()-1);
        const auto left=right-1;
        const double fraction=(u-left->position)/(right->position-left->position);
        Curve section;section.reserve(rows);
        for(double t:regular)section.append(mix(left->profile.at(t),right->profile.at(t),fraction));
        return GridSection{{std::move(section),regular},{},{},-1};
    };
    for(auto& guide:guides){
        const double u=(guide.path.knots.front()+guide.path.knots.back())*.5;
        guide.order=profileAt(u).profile.closest(guide.path.at(u));
    }
    std::sort(guides.begin(),guides.end(),[](const Guide& a,const Guide& b){return std::tie(a.order,a.curve)<std::tie(b.order,b.curve);});
    const int bands=guides.size()+1;
    auto along=regular;
    along.append(uniform(bands+1));
    QVector<GridSection> sections;
    for(double u:across){
        checkCancelled(cancel);
        auto section=profileAt(u);
        section.bands.append(0);section.anchors.append(section.profile.points.front());
        for(const auto& guide:guides){
            const double closestU=std::clamp(u,guide.path.knots.front(),guide.path.knots.back());
            const auto point=guide.path.at(closestU);
            const double t=section.profile.closest(point);
            const auto onProfile=section.profile.at(t);
            if(closestU==u&&section.fixedCurve>=0&&!samePoint(onProfile,point))
                cannotFix(guide.curve,sourceCount,false,QString("与%1在同一站位的坐标不一致。").arg(fixedName(section.fixedCurve,sourceCount,false)));
            const auto anchor=closestU==u?point:onProfile;
            if(t<section.bands.back()||(t==section.bands.back()&&!samePoint(anchor,section.anchors.back()))||
               (t==1&&!samePoint(anchor,section.profile.points.back())))
                cannotFix(guide.curve,sourceCount,false,"曲线在横剖线上的位置发生交叉或越过边界。");
            section.bands.append(t);section.anchors.append(anchor);
        }
        section.bands.append(1);section.anchors.append(section.profile.points.back());
        if(section.fixedCurve>=0)for(double t:section.profile.knots){
            const auto upper=std::upper_bound(section.bands.cbegin(),section.bands.cend(),t)-section.bands.cbegin();
            if(upper==section.bands.size())continue;
            const double left=section.bands[upper-1],right=section.bands[upper];
            along.append((upper-1+(t-left)/(right-left))/bands);
        }
        sections.append(std::move(section));
    }
    sortKnots(along);
    checkFixedSize(along.size(),across.size(),1);
    Builder b;
    const auto layer=b.layer("Surface",options.symmetric,false);
    QVector<QVector<EntityId>> grid;
    for(const auto& section:sections){
        checkCancelled(cancel);
        QVector<EntityId> column;
        for(double t:along){
            const double offset=t*bands;
            const int band=std::min(bands-1,int(offset));
            const double fraction=offset-band;
            const double left=section.bands[band],right=section.bands[band+1];
            auto p=section.profile.at(left+(right-left)*fraction);
            const auto shift=mix(subtract(section.anchors[band],section.profile.at(left)),
                                 subtract(section.anchors[band+1],section.profile.at(right)),fraction);
            p=add(p,shift);
            if(options.symmetric&&p.y<0){
                if(section.fixedCurve>=0)cannotFix(section.fixedCurve,sourceCount,false,"半船镜像要求固定曲线位于 Y≥0。");
                p.y=0;
            }
            column.append(b.add(quantize(p)));
        }
        grid.append(std::move(column));
    }
    for(int u=1;u<grid.size();++u)for(int v=1;v<along.size();++v)
        b.face({grid[u-1][v-1],grid[u][v-1],grid[u][v],grid[u-1][v]},layer);
    const auto attach=[&](int index,QVector<EntityId> chain){
        chain=compact(std::move(chain));
        pin(b,chain,index,sourceCount,false);
        attached.insert(index,b.d.controlCurves.size());
        b.d.controlCurves.append(std::move(chain));
    };
    for(int u=0;u<sections.size();++u)if(sections[u].fixedCurve>=0)attach(sections[u].fixedCurve,grid[u]);
    for(int g=0;g<guides.size();++g){
        const auto& guide=guides[g];
        const auto v=std::lower_bound(along.cbegin(),along.cend(),double(g+1)/bands)-along.cbegin();
        QVector<EntityId> chain;
        for(int u=0;u<across.size();++u)if(across[u]>=guide.path.knots.front()&&across[u]<=guide.path.knots.back())chain.append(grid[u][v]);
        if(direction*parsed.curves[guide.curve].front().x>direction*parsed.curves[guide.curve].back().x)std::reverse(chain.begin(),chain.end());
        attach(guide.curve,std::move(chain));
    }
    b.finish(parsed,1,options.symmetric,0);
    return std::move(b.d);
}
}
static int surfaceColumns(qsizetype curveCount) { return std::max(3, int(curveCount)); }

int defaultSurfaceColumns(const QByteArray& bytes) {
    Reader reader(bytes);
    return surfaceColumns(parse(reader, "surface", {}).curves.size());
}

QString textCurveFileUnitHint(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return unitFromHeader(QString::fromUtf8(file.readLine(16386)));
}

TextCurveSource textCurveSource(const QByteArray& bytes,const QString& units) {
    Reader reader(bytes);
    Options options;
    options.textCurveUnits = units;
    auto data=parse(reader,"surface",options,true);
    return {data.units,std::move(data.curves)};
}

Document buildFixedCurveHull(const TextCurveSource& source,const QVector<QVector<Vec3>>& curves,
                             bool chines,const Options& options,const QSet<int>& fixed,QHash<int,int>& attached,
                             const std::atomic_bool* cancel){
    const int count=source.curves.size();
    if(count<2)bad("至少需要两条曲线。");
    for(int index:fixed){
        if(index<0||index>=curves.size()||(chines&&index>=count))bad("固定的曲线已改变，请重新选择。");
        if(options.symmetric&&std::any_of(curves[index].cbegin(),curves[index].cend(),[](Vec3 p){return p.y<0;}))
            cannotFix(index,count,chines,"半船镜像要求固定曲线位于 Y≥0。");
    }
    Parsed parsed;parsed.units=source.units;parsed.curves=curves;
    if(chines)return fixedChineHull(std::move(parsed),options,fixed,attached,cancel);
    return fixedSurfaceHull(std::move(parsed),count,options,fixed,attached,cancel);
}

Document readCurveFile(const QByteArray& bytes,const QString& format,const Options& options){
    Reader r(bytes);auto parsed=parse(r,format,options);Builder b;int clipped=0;
    if(format=="surface"){
        const int rows=options.rows,columns=options.columns?options.columns:surfaceColumns(parsed.curves.size());
        if(rows<3||rows>100||columns<3||columns>100)bad("曲面网格的行数、列数须在 3–100 之间。");
        QVector<Curve> sampled;for(const auto& curve:parsed.curves)sampled.append(sample(curve,rows));
        QVector<Curve> grid;
        for(int row=0;row<rows;++row){Curve across;for(const auto& curve:sampled)across.append(curve[row]);grid.append(fit(sample(across,columns),clipped));}
        for(int column=0;column<columns;++column){Curve vertical;for(const auto& row:grid)vertical.append(row[column]);vertical=fit(vertical,clipped);for(int row=0;row<rows;++row)grid[row][column]=vertical[row];}
        const auto layer=b.layer("Surface",options.symmetric,false);QVector<EntityId> ids;
        for(const auto& row:grid)for(auto p:row)ids.append(b.add(p));
        for(int row=1;row<rows;++row)for(int col=1;col<columns;++col)b.face({ids[(row-1)*columns+col-1],ids[(row-1)*columns+col],ids[row*columns+col],ids[row*columns+col-1]},layer);
        b.finish(parsed,1,options.symmetric,clipped);
    }else{
        const int n=parsed.columns,c=parsed.curves.size();if(n<2||n>100)bad("每条折角线的拟合点数须在 2–100 之间。");
        QVector<QVector<EntityId>> ids(c);
        for(int i=0;i<c;++i){
            for(auto p:parsed.curves[i])if(p.y<0)bad("折角线输入应为 Y≥0 的半船，请先核对坐标方向。");
            for(auto p:fit(sample(parsed.curves[i],n),clipped))ids[i].append(b.add(p));
            QVector<EntityId> curve;for(auto id:ids[i])if(curve.isEmpty()||curve.back()!=id)curve.append(id);
            if(curve.size()>1)b.d.controlCurves.append(curve);
        }
        chineFaces(b,ids);
        b.finish(parsed,2,true,clipped);
    }
    return std::move(b.d);
}
}
