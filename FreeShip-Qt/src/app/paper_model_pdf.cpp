// SPDX-License-Identifier: GPL-2.0-or-later
#include "paper_model_pdf.h"
#include "plate_assembly.h"
#include "ui_language.h"
#include "text_style.h"
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QPdfWriter>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace fs::paper_model {
namespace {
void checkCancelled(const std::atomic_bool& cancelled) {
    if(cancelled.load())throw std::runtime_error("正在取消…");
}
void appendPath(QPainterPath& target,const QPolygonF& points,bool close=false) {
    if(points.size()<2)return;
    target.moveTo(points.first());
    for(qsizetype i=1;i<points.size();++i)target.lineTo(points[i]);
    if(close)target.closeSubpath();
}
QString id(char prefix,int number) {
    return QString(QChar::fromLatin1(prefix))+QString::number(number);
}
QFont captionFont() {
    auto font=studioTextFont(QGuiApplication::font());
    font.setPixelSize(3);
    return font;
}
constexpr int captionFlags=Qt::AlignHCenter|Qt::AlignTop|Qt::TextWordWrap|Qt::TextWrapAnywhere;

// The engine may lay both symmetric halves into one display item. Its JSON
// still contains a separate closed boundary and distinct local vertices per half.
QVector<DevelopedPlate> separatePieces(QVector<DevelopedPlate> input) {
    QVector<DevelopedPlate> pieces;
    for(auto& plate:input) {
        if(!plate.visible)continue;
        if(!plate.joinedMirror) {
            pieces.append(std::move(plate));
            continue;
        }
        const int count=plate.points.size()/2;
        for(int half=0;half<2;++half) {
            DevelopedPlate piece;
            const int first=half*count;
            piece.points=plate.points.mid(first,count);
            piece.original=plate.original.mid(first,count);
            piece.name=plate.name+QStringLiteral(" ")+(half?QStringLiteral("(P)"):QStringLiteral("(S)"));
            piece.layerId=plate.layerId;
            piece.rotation=plate.rotation;
            piece.mirrored=plate.mirrored;
            for(auto edge:plate.edges)if(edge.a>=first&&edge.a<first+count&&edge.b>=first&&edge.b<first+count) {
                edge.a-=first;
                edge.b-=first;
                piece.edges.append(edge);
            }
            for(auto loop:plate.loops)if(!loop.isEmpty()&&loop.front()>=first&&loop.front()<first+count) {
                for(auto& index:loop)index-=first;
                piece.loops.append(std::move(loop));
            }
            for(int i=half;i<plate.curves.size();i+=2)piece.curves.append(plate.curves[i]);
            pieces.append(std::move(piece));
        }
    }
    return pieces;
}

struct Segment {
    int edge[2];
    QLineF on[2];
    QVector3D first,last;
    double distance,length;
    bool forward;
};
struct JointPath {
    QVector<Segment> segments;
    double length=0;

    JointPath(const PlateSeam& seam,const DevelopedPlate& a,const DevelopedPlate& b) {
        int start=a.edges[seam.segments.front().first].a;
        if(seam.segments.size()>1) {
            const auto& second=a.edges[seam.segments[1].first];
            if(start==second.a||start==second.b)start=a.edges[seam.segments.front().first].b;
        }
        for(const auto& [left,right]:seam.segments) {
            const auto& ea=a.edges[left];
            const auto& eb=b.edges[right];
            const bool forward=ea.a==start;
            const int end=forward?ea.b:ea.a;
            const QLineF first(a.points[start],a.points[end]);
            const QLineF second(b.points[forward?eb.a:eb.b],b.points[forward?eb.b:eb.a]);
            const double size=(first.length()+second.length())*.5;
            if(size>1e-7) {
                segments.append({{left,right},{first,second},a.original[start],a.original[end],length,size,forward});
                length+=size;
            }
            start=end;
        }
    }
    const Segment& at(double distance) const {
        const auto found=std::lower_bound(segments.cbegin(),segments.cend(),distance,[](const Segment& s,double value){
            return s.distance+s.length<value;
        });
        return found==segments.cend()?segments.last():*found;
    }
    QPointF point(double distance,int side) const {
        const auto& s=at(distance);
        return s.on[side].pointAt(std::clamp((distance-s.distance)/s.length,0.,1.));
    }
    QVector3D hull(double distance) const {
        const auto& s=at(distance);
        return s.first+(s.last-s.first)*float(std::clamp((distance-s.distance)/s.length,0.,1.));
    }
    QPolygonF trace(double begin,double end,int side) const {
        QPolygonF points{point(begin,side)};
        for(auto* s=&at(begin);s!=segments.constData()+segments.size()&&s->distance+s->length<end;++s)
            if(s->distance+s->length>begin)points.append(s->on[side].p2());
        points.append(point(end,side));
        return points;
    }
};

QPointF outward(const QPainterPath& outline,const QLineF& segment) {
    const auto direction=segment.unitVector().p2()-segment.p1();
    const QPointF normal(direction.y(),-direction.x());
    return outline.contains(segment.center()+normal*.08)?-normal:normal;
}
double deviation(QPointF a,QPointF b,QPointF m) {
    const auto d=b-a;
    const double len=std::hypot(d.x(),d.y());
    return len>1e-8?std::abs(d.x()*(m.y()-a.y())-d.y()*(m.x()-a.x()))/len:0.;
}
// Split sharply curving seams into shorter pieces. The samples measure both
// flat copies and the original spatial seam, in physical paper millimetres.
double segmentEnd(const JointPath& path,double from,double requested,double factor) {
    double size=std::min(requested,path.length-from);
    while(size>5.) {
        double sag=0;
        const auto start=path.hull(from);
        const auto delta=path.hull(from+size)-start;
        for(double f:{.25,.5,.75}) {
            const double d=from+size*f;
            for(int side=0;side<2;++side)
                sag=std::max(sag,deviation(path.point(from,side),path.point(from+size,side),path.point(d,side)));
            if(delta.lengthSquared()>1e-20)
                sag=std::max(sag,double(QVector3D::crossProduct(delta.normalized(),path.hull(d)-start).length())*factor);
        }
        if(sag<=.6)break;
        size*=.6;
    }
    return from+size;
}
}

std::shared_ptr<Sheets> Sheets::atScale(DevelopedPlates data,const QString& nativeInput,const QString& documentId,
                                quint64 revision,const Settings& settings,const std::atomic_bool& cancelled) {
    auto sheets=std::make_shared<Sheets>();
    sheets->settings_=settings;
    const double factor=(data.units?304.8:1000.)*settings.ratio();
    if(!std::isfinite(factor)||factor<=0)throw std::runtime_error("出图比例无效。");
    const bool suspect=std::any_of(data.plates.cbegin(),data.plates.cend(),[](const auto& p){
        return p.visible && (p.flippedTriangles||p.collapsedTriangles||p.overlapArea>0);
    });
    data.plates=separatePieces(std::move(data.plates));
    const auto count=data.plates.size();
    if(!count)throw std::runtime_error("没有可见的板片可供导出。");
    if(count>paper::maximumPages*50)throw std::runtime_error("超过 500 页");
    const auto seams=collectPlateSeams(data);
    sheets->parts_.resize(count);
    QVector<QPainterPath> outlines(count),tabs(count);
    QVector<QHash<int,QVector<QPair<double,double>>>> folds(count);
    QSet<quint64> includedLayers;
    for(int i=0;i<count;++i) {
        checkCancelled(cancelled);
        auto& plate=data.plates[i];
        includedLayers.insert(plate.layerId);
        auto& part=sheets->parts_[i];
        part.name=id('P',i+1)+QStringLiteral("  ")+plate.name;
        // Honor a plate's handedness and rotation. The paper layout packs the
        // pieces independently of their on-screen translation.
        QTransform transform;
        transform.scale(factor,-factor);
        transform.rotate(plate.rotation);
        transform.scale(1,plate.mirrored?-1:1);
        const auto bounds=transform.map(plate.points).boundingRect();
        if(settings.fitSinglePage && (bounds.width()>paper::a4InkMm.width() ||
                                     bounds.height()>paper::a4InkMm.height()))return {};
        if(paper::Tiles(paper::a4InkMm,bounds.size()).count()>paper::maximumPages)
            throw std::runtime_error("超过 500 页");
        for(auto& point:plate.points)point=transform.map(point)-bounds.topLeft();
        for(const auto& loop:plate.loops) {
            QPolygonF polygon;
            for(int index:loop)polygon.append(plate.points[index]);
            appendPath(outlines[i],polygon,true);
        }
        for(const auto& curve:plate.curves)if(curve.kind==1)
            appendPath(part.guides,transform.map(curve.points).translated(-bounds.topLeft()));
    }
    bool unplacedTab=false, mismatch=false;
    for(int i=0;i<seams.size();++i) {
        checkCancelled(cancelled);
        const auto& seam=seams[i];
        const int partIndices[]{seam.left,seam.right};
        const JointPath path(seam,data.plates[seam.left],data.plates[seam.right]);
        if(path.segments.isEmpty())continue;
        mismatch|=std::abs(seam.length[0]-seam.length[1])>.5;
        const auto tag=id('S',i+1);
        for(int side=0;side<2;++side) {
            const int index=partIndices[side];
            const double inset=std::min(7.,path.length*.24);
            for(int end=0;end<2;++end) {
                const double position=end?path.length-inset:inset;
                const auto& edge=path.at(position).on[side];
                const auto at=path.point(position,side);
                const auto inward=-outward(outlines[index],edge);
                const auto n=outlines[index].contains(at+6*inward)?6.:2.;
                sheets->parts_[index].marks.append({at+inward*n,at,tag+(end?QStringLiteral("B"):QStringLiteral("A"))});
            }
        }
        int strip=0;
        for(double start=0;start<path.length-1e-5;) {
            checkCancelled(cancelled);
            const bool strips=settings.joint==Joint::Strips;
            const double end=segmentEnd(path,start,strips?45.:14.,factor);
            if(strips) {
                if(sheets->parts_.size()>=paper::maximumPages*50)throw std::runtime_error("超过 500 页");
                Sheets::Part part;
                const double width=settings.jointWidth;
                part.cuts.addRect(QRectF(0,0,end-start,width));
                appendPath(part.folds,{{0,width*.5},{end-start,width*.5}});
                part.name=tag+QStringLiteral("-%1").arg(++strip);
                sheets->parts_.append(std::move(part));
                if(start>0)for(int side=0;side<2;++side) {
                    const auto index=partIndices[side];
                    const auto position=path.point(start,side);
                    const auto inward=-outward(outlines[index],path.at(start).on[side]);
                    if(outlines[index].contains(position+inward*2))
                        appendPath(sheets->parts_[index].guides,{position,position+inward*2});
                }
            } else if(end-start>=4.) {
                const double a=start+1,b=end-1;
                bool placed=false;
                for(int side=0;side<2&&!placed;++side) {
                    const int index=partIndices[side];
                    const auto root=path.trace(a,b,side);
                    const QLineF chord(root.first(),root.last());
                    if(chord.length()<1.8)continue;
                    const auto tangent=chord.unitVector().p2()-chord.p1();
                    const auto normal=outward(outlines[index],path.at((a+b)*.5).on[side]);
                    const auto step=std::min(1.2,chord.length()*.22)*tangent;
                    for(double depth:{settings.jointWidth,settings.jointWidth*.6}) {
                        const QPointF tip1=chord.p1()+step+normal*depth,tip2=chord.p2()-step+normal*depth;
                        QPainterPath check;
                        auto moved=root;
                        moved.translate(normal*.04);
                        moved.append(tip2);moved.append(tip1);
                        appendPath(check,moved,true);
                        if(outlines[index].intersects(check)||tabs[index].intersects(check))continue;
                        appendPath(tabs[index],moved,true);
                        appendPath(sheets->parts_[index].folds,root);
                        appendPath(sheets->parts_[index].cuts,{chord.p1(),tip1,tip2,chord.p2()});
                        for(auto* s=&path.at(a);s!=path.segments.constData()+path.segments.size()&&s->distance<b;++s) {
                            const double t0=std::max(0.,(a-s->distance)/s->length);
                            const double t1=std::min(1.,(b-s->distance)/s->length);
                            if(t1-t0>1e-8)folds[index][s->edge[side]].append(
                                s->forward?QPair{t0,t1}:QPair{1-t1,1-t0});
                        }
                        placed=true;
                        break;
                    }
                }
                unplacedTab|=!placed;
            }else if(start==0)unplacedTab=true;
            start=end;
        }
    }
    for(int i=0;i<count;++i) {
        const auto& plate=data.plates[i];
        for(int j=0;j<plate.edges.size();++j) {
            const auto& edge=plate.edges[j];
            if(!edge.boundary)continue;
            const QLineF line(plate.points[edge.a],plate.points[edge.b]);
            auto gaps=folds[i].value(j);
            std::sort(gaps.begin(),gaps.end());
            double start=0;
            for(const auto& gap:gaps) {
                if(gap.first>start)appendPath(sheets->parts_[i].cuts,{line.pointAt(start),line.pointAt(gap.first)});
                start=std::max(start,gap.second);
            }
            if(start<1)appendPath(sheets->parts_[i].cuts,{line.pointAt(start),line.p2()});
        }
    }
    QStringList warnings;
    if(suspect)warnings.append(uiText("部分板片的展开有翻转、退化或重叠，请先试合。"));
    if(mismatch)warnings.append(uiText("部分接缝的两边在出图比例下相差超过 0.5 mm。"));
    if(seams.isEmpty())warnings.append(uiText("可见板片之间没有找到成对接缝。"));
    if(unplacedTab)warnings.append(uiText("部分接缝放不下折舌，可改用内贴纸条。"));
    if(settings.supports) {
        QFile file(nativeInput);
        if(!file.open(QIODevice::ReadOnly)||file.size()>256*1024*1024)
            throw std::runtime_error("无法读取当前船模几何。");
        auto input=native_geometry::DocumentInput::read(QJsonDocument::fromJson(file.readAll()).object());
        if(input.documentId!=documentId||input.revision!=revision)
            throw std::runtime_error("船模版本已更改，请重新展开板片。");
        if(input.layerIds.size()==input.geometry.layers.size())
            for(size_t i=0;i<input.layerIds.size();++i)
                input.geometry.layers[i].useForIntersections=includedLayers.contains(input.layerIds[i]);
        frames::Options options;
        options.closeSheer=true;
        options.thickness=settings.stock/settings.ratio();
        for(const auto& section:input.sections)if(section.kind==1)options.indices.insert(section.order);
        if(options.indices.isEmpty())warnings.append(uiText("船模没有横剖站，纸样仅包含外壳。"));
        else {
            QStringList skipped;
            for(const auto& station:frames::sectionTemplates(input,options,cancelled)) {
                const bool closed=std::all_of(station.outlines.cbegin(),station.outlines.cend(),[](const auto& p){
                    return p.size()>=4&&QLineF(p.first(),p.last()).length()<.01;
                });
                if(!station.error.isEmpty()||station.outlines.isEmpty()||!closed) {
                    skipped.append(QString::number(station.number));
                    continue;
                }
                Sheets::Part part;
                part.name=id('X',station.number)+"  "+uiText("横向撑板");
                const auto transform=QTransform::fromScale(settings.ratio(),-settings.ratio());
                for(const auto& outline:station.outlines)appendPath(part.cuts,transform.map(outline),true);
                sheets->parts_.append(std::move(part));
                const double x=station.x/(data.units?304.8:1000.);
                for(int i=0;i<count;++i) {
                    const auto& plate=data.plates[i];
                    QPolygonF crossings;
                    for(const auto& segment:plate.edges) {
                        if(!segment.boundary)continue;
                        const double a=plate.original[segment.a].x(),b=plate.original[segment.b].x();
                        if(!((a<=x&&x<b)||(b<=x&&x<a)))continue;
                        crossings.append(QLineF(plate.points[segment.a],plate.points[segment.b]).pointAt((x-a)/(b-a)));
                    }
                    if(crossings.size()>=2) {
                        const auto range=std::minmax_element(crossings.cbegin(),crossings.cend(),[](auto a,auto b){
                            return a.y()<b.y() || (a.y()==b.y()&&a.x()<b.x());
                        });
                        const auto middle=(*range.first+*range.second)*.5;
                        if(outlines[i].contains(middle))sheets->parts_[i].marks.append({middle,middle,id('X',station.number)});
                    }
                }
            }
            if(!skipped.isEmpty())warnings.append(QString(uiText("以下站位无法生成撑板：%1")).arg(skipped.join(", ")));
        }
    }
    checkCancelled(cancelled);
    sheets->warning_=warnings.join(QStringLiteral("\n"));
    constexpr double padding=4,labelGap=1.5;
    const auto ink=paper::a4InkMm;
    const QFontMetricsF captionMetrics(captionFont());
    int packed=-1;
    QPointF cursor=ink.topLeft();
    double rowHeight=0;
    for(int i=0;i<sheets->parts_.size();++i) {
        auto& part=sheets->parts_[i];
        part.bounds=part.cuts.boundingRect();
        if(!part.folds.isEmpty())part.bounds=part.bounds.united(part.folds.boundingRect());
        const double labelWidth=std::min(ink.width()-padding,
            std::ceil(captionMetrics.horizontalAdvance(part.name))+1.);
        const double labelHeight=std::ceil(captionMetrics.boundingRect(
            QRectF(0,0,labelWidth,ink.height()),captionFlags,part.name).height())+.5;
        const double labelBand=labelGap+labelHeight;
        const QSizeF size(std::max(part.bounds.width(),labelWidth)+padding,
                          part.bounds.height()+labelBand+padding);
        if(size.width()>ink.width()+1e-8||size.height()>ink.height()+1e-8) {
            if(settings.fitSinglePage)return {};
            const QTransform turn=QTransform().rotate(90);
            const QSizeF rotated(std::max(part.bounds.height(),labelWidth)+padding,
                                 part.bounds.width()+labelBand+padding);
            const paper::Tiles flat(ink,size),vertical(ink,rotated);
            const bool rotate=vertical.count()<flat.count();
            const auto tiles=rotate?vertical:flat;
            if(tiles.count()+sheets->pages_.size()>paper::maximumPages)throw std::runtime_error("超过 500 页");
            QTransform transform=rotate?turn:QTransform{};
            const auto origin=transform.mapRect(part.bounds).topLeft();
            transform=transform*QTransform::fromTranslate(ink.left()-origin.x()+padding/2,
                                                         ink.top()-origin.y()+labelBand+padding/2);
            for(int row=0;row<tiles.rows;++row)for(int col=0;col<tiles.columns;++col){
                const QRectF label=row==0&&col==0?
                    QRectF(ink.topLeft()+QPointF(padding/2,padding/2),QSizeF(labelWidth,labelHeight)):QRectF{};
                sheets->pages_.append({{{i,transform,label}},tiles.offset(col,row),col,row,tiles});
            }
            packed=-1;
            continue;
        }
        if(cursor.x()+size.width()>ink.right()+1e-8) {
            cursor={ink.left(),cursor.y()+rowHeight};
            rowHeight=0;
        }
        if(packed<0||cursor.y()+size.height()>ink.bottom()+1e-8) {
            if(settings.fitSinglePage && packed>=0)return {};
            if(sheets->pages_.size()>=paper::maximumPages)throw std::runtime_error("超过 500 页");
            packed=sheets->pages_.size();
            sheets->pages_.append(Sheets::Page{});
            cursor=ink.topLeft();
            rowHeight=0;
        }
        const QPointF partStart(cursor.x()+(size.width()-part.bounds.width())*.5,cursor.y()+padding/2);
        const auto origin=partStart-part.bounds.topLeft();
        // Anchor the label to the bottom of the actual outline, including
        // diagonal pieces whose lowest point sits near one end of the cell.
        double anchor=part.bounds.center().x();
        double nearest=part.bounds.width();
        for(int element=0;element<part.cuts.elementCount();++element){
            const auto point=part.cuts.elementAt(element);
            const double distance=std::abs(point.x-part.bounds.center().x());
            if(point.y>=part.bounds.bottom()-.3&&distance<=nearest){
                anchor=point.x;
                nearest=distance;
            }
        }
        const double labelLeft=cursor.x()+padding/2;
        const double labelX=std::clamp(origin.x()+anchor-labelWidth*.5,labelLeft,
            labelLeft+std::max(0.,part.bounds.width()-labelWidth));
        const QRectF label(labelX,partStart.y()+part.bounds.height()+labelGap,labelWidth,labelHeight);
        sheets->pages_[packed].placements.append({i,QTransform::fromTranslate(origin.x(),origin.y()),label});
        cursor.rx()+=size.width();
        rowHeight=std::max(rowHeight,size.height());
    }
    return sheets;
}

std::shared_ptr<Sheets> prepare(DevelopedPlates data,const QString& nativeInput,const QString& documentId,
                                quint64 revision,const Settings& settings,const std::atomic_bool& cancelled) {
    if(!settings.fitSinglePage)
        return Sheets::atScale(std::move(data),nativeInput,documentId,revision,settings,cancelled);

    // Regenerate joints and supports at each candidate scale so their physical
    // widths and thickness stay the values entered in the print settings.
    double low=0.,high=1.;
    double longest=0.;
    for(const auto& plate:data.plates) {
        if(!plate.visible)continue;
        for(const auto& edge:plate.edges)
            longest=std::max(longest,QLineF(plate.points[edge.a],plate.points[edge.b]).length());
    }
    if(longest>0.)high=std::hypot(paper::a4InkMm.width(),paper::a4InkMm.height())/
                                (longest*(data.units?304.8:1000.));
    auto candidate=settings;
    candidate.numerator=1.;
    std::shared_ptr<Sheets> best;
    for(int step=0;step<18;++step) {
        checkCancelled(cancelled);
        const double scale=(low+high)/2.;
        candidate.denominator=1./scale;
        if(auto result=Sheets::atScale(data,nativeInput,documentId,revision,candidate,cancelled)) {
            best=std::move(result);
            low=scale;
        } else high=scale;
        if(low>0. && (high-low)/low<.002)break;
    }
    if(!best)throw std::runtime_error("纸样无法排进一张 A4。请点击比例输入框调整比例。");
    return best;
}

void Sheets::paint(QPainter& p,int number) const {
    const auto& page=pages_[number];
    const auto ink=paper::a4InkMm;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    auto font=studioTextFont(p.font());font.setPixelSize(4);p.setFont(font);
    p.setPen(Qt::black);
    const auto header=QStringLiteral("%1:%2  ·  %3 / %4")
        .arg(settings_.numerator,0,'g',8).arg(settings_.denominator,0,'g',8).arg(number+1).arg(count());
    p.drawText(QPointF(10,10),header);
    font=captionFont();p.setFont(font);
    paper::ruler(p,{152,198});
    p.save();
    p.setClipRect(ink);
    p.translate(-page.offset);
    QPainterPath protectedInk;
    for(const auto& item:page.placements) {
        const auto& part=parts_[item.part];
        p.setPen(QPen(QColor(82,96,109),.19,Qt::DotLine,Qt::FlatCap));
        p.drawPath(item.transform.map(part.guides));
        p.setPen(QPen(QColor(39,84,127),.22,Qt::DashLine,Qt::FlatCap));
        p.drawPath(item.transform.map(part.folds));
        p.setPen(QPen(Qt::black,.24,Qt::SolidLine,Qt::FlatCap,Qt::RoundJoin));
        p.drawPath(item.transform.map(part.cuts));
        p.setPen(Qt::black);
        QVector<QRectF> occupied;
        const auto bounds=item.transform.mapRect(part.bounds).adjusted(.6,.6,-.6,-.6);
        const QFontMetricsF metrics(font);
        for(const auto& mark:part.marks) {
            const auto preferred=item.transform.map(mark.point);
            const auto anchor=item.transform.map(mark.anchor);
            const QSizeF size(metrics.horizontalAdvance(mark.text)+.8,metrics.height());
            if(bounds.width()<size.width()||bounds.height()<size.height())continue;
            QRectF best;
            for(double radius:{0.,3.,6.,10.,15.,24.}) {
                const QPointF steps[]{{0,0},{0,radius},{0,-radius},{radius,0},{-radius,0},
                                      {radius,radius},{-radius,radius},{radius,-radius},{-radius,-radius}};
                for(const auto& offset:steps) {
                    const auto pos=preferred+offset-QPointF(size.width()*.5,size.height()*.5);
                    const QRectF candidate(QPointF(std::clamp(pos.x(),bounds.left(),bounds.right()-size.width()),
                                                   std::clamp(pos.y(),bounds.top(),bounds.bottom()-size.height())),size);
                    if(std::none_of(occupied.cbegin(),occupied.cend(),[&](auto r){return r.intersects(candidate);})) {
                        best=candidate;
                        break;
                    }
                }
                if(best.isValid())break;
            }
            if(!best.isValid())continue;
            occupied.append(best.adjusted(-.35,-.35,.35,.35));
            const QPointF near(std::clamp(anchor.x(),best.left(),best.right()),
                               std::clamp(anchor.y(),best.top(),best.bottom()));
            if(QLineF(anchor,near).length()>2.) {
                p.setPen(QPen(QColor(90,100,109),.16));
                p.drawLine(QLineF(anchor,near));
                p.setPen(Qt::black);
            }
            p.drawText(best,Qt::AlignCenter,mark.text);
        }
        if(item.caption.isValid())p.drawText(item.caption,captionFlags,part.name);
        protectedInk.addPath(item.transform.map(part.cuts).translated(-page.offset));
    }
    p.restore();
    QPainterPathStroker stroke;stroke.setWidth(1.4);
    auto protectedMarks=stroke.createStroke(protectedInk);
    for(const auto& item:page.placements)if(item.caption.isValid())
        protectedMarks.addRect(item.caption.translated(-page.offset));
    protectedMarks.addRect(QRectF(0,0,width,18));
    paper::trimAndAlign(p,page.tiles,page.column,page.row,QSizeF(width,height),protectedMarks);
    p.restore();
}

QString Sheets::write(const QString& path) const {
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly))return file.errorString();
    {
        QPdfWriter pdf(&file);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setPageOrientation(QPageLayout::Landscape);
        pdf.setPageMargins(QMarginsF(),QPageLayout::Millimeter);
        pdf.setResolution(254);
        pdf.setTitle(uiText("纸模纸样"));
        QPainter painter;
        if(!painter.begin(&pdf))return uiText("无法创建 PDF。");
        painter.scale(10,10);
        for(int page=0;page<count();++page) {
            if(page&&!pdf.newPage())return uiText("无法创建 PDF。");
            paint(painter,page);
        }
        if(!painter.end())return uiText("无法创建 PDF。");
    }
    return file.commit()?QString{}:file.errorString();
}
}
