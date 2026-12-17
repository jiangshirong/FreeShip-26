// SPDX-License-Identifier: GPL-2.0-or-later
#include "equipment_drawing.h"
#include "arrangement_csv.h"
#include "core/equipment_clearance.h"
#include "pdf_export_dialog.h"
#include <QCheckBox>
#include <QTableWidget>
#include <QFileDialog>
#include <QPageLayout>
#include <QPdfWriter>
#include <QThreadPool>
#include <QTimer>
#include <map>
#include "core/general_design.h"
#include <optional>
#include <algorithm>
#include <QPainterPath>
#include <QPaintEngine>

namespace {
using fs::Vec3;
using Tri=std::array<Vec3,3>;
constexpr int width=1680,height=1188,perSheet=12;
const QColor ink("#171717"),teal("#222222"),faint("#555555"),rule("#aaaaaa"),amber("#444444");
const QColor pale("#f3f3f3");
QString mm(double value){return QString::number(std::abs(value)<.000005?0:value*1000,'f',2);}
QString kg(double value){return QString::number(value,'f',3);}
QString triple(Vec3 p){return mm(p.x)+"   /   "+mm(p.y)+"   /   "+mm(p.z);}
struct Extent {
    double x0=1e30,y0=1e30,x1=-1e30,y1=-1e30;
    void add(QPointF p){
        x0=std::min(x0,p.x());y0=std::min(y0,p.y());
        x1=std::max(x1,p.x());y1=std::max(y1,p.y());
    }
    QRectF rect()const{
        return {x0,y0,std::max(.001,x1-x0),std::max(.001,y1-y0)};
    }
};
struct Frame {
    QPointF center;
    double scale;
    Frame(QRectF target,QRectF world){
        scale=std::min(target.width()/world.width(),target.height()/world.height());
        center=target.center()-world.center()*scale;
    }
    QPointF operator()(QPointF p)const{return center+p*scale;}
};
QPointF project(Vec3 v,int view){
    return view==0?QPointF(v.x,-v.y):view==1?QPointF(v.x,-v.z):QPointF(v.y,-v.z);
}
struct Part {
    QString id,number,name,layer;
    QJsonObject type,placement;
    Vec3 mount;
    fs::clearance::Geometry geometry;
    std::optional<fs::ga::Frame> frame;
};
// All installation points and frame positions are in metres in ship axes.
// Prefer the smaller X for ties, including round-off in accumulated pitches.
std::optional<fs::ga::Frame> nearestFrame(const QVector<fs::ga::Frame>& frames,double x){
    if(frames.isEmpty())return std::nullopt;
    const auto next=std::lower_bound(frames.cbegin(),frames.cend(),x,
        [](const auto& frame,double at){return frame.x<at;});
    if(next==frames.cbegin())return *next;
    const auto prev=std::prev(next);
    if(next==frames.cend()||x-prev->x<=next->x-x+1e-9)return *prev;
    return *next;
}
QString longitudinalLabel(const Part& item){
    if(!item.frame)return "X = "+mm(item.mount.x)+" mm";
    const auto dx=item.mount.x-item.frame->x;
    return QString("FR %1   ΔX %2%3 mm").arg(item.frame->number)
        .arg(dx>=.000005?"+":"").arg(mm(dx));
}
struct Section {
    QVector<QLineF> hull;
    QMap<int,QVector<QLineF>> parts;
};
struct Book {
    QString title;
    QVector<Part> items;
    double mass=0;
    std::map<double,Section> sections;
    std::array<QImage,2> hull;
    std::array<Extent,2> extents,withSpaces;
    QMap<double,int> stations;
    Vec3 design;
    bool surface=false;
};
struct Options {
    bool spaces=false,details=true,grid=true;
};
int sheets(const Book& b){return (int(b.items.size())+perSheet-1)/perSheet;}
int pages(const Book& b,const Options& o){return 2*sheets(b)+(o.details?int(b.items.size()):0);}

// Section curves come from crossing each actual triangle at the mount X.
// Process all requested planes together so a ship mesh is never rescanned per page.
void cut(Book& book,const Tri& tri,int device,int& budget){
    const auto [lo,hi]=std::minmax({tri[0].x,tri[1].x,tri[2].x});
    for(auto it=book.sections.lower_bound(lo-1.e-9);it!=book.sections.end()&&it->first<=hi+1.e-9;++it){
        const double x=it->first;
        auto line=[&](QPointF a,QPointF b){
            if(QLineF(a,b).length()<1.e-10)return;
            if(--budget<0)throw std::length_error("cuts");
            auto& out=device<0?it->second.hull:it->second.parts[device];
            out.emplaceBack(a,b);
        };
        std::array<QPointF,4> points;
        int n=0;
        for(int k=0;k<3;++k){
            const auto a=tri[k],b=tri[(k+1)%3];
            const double u=a.x-x,v=b.x-x;
            if(std::abs(u)<=1.e-9)points[n++]=project(a,2);
            else if(std::abs(v)>1.e-9&&u*v<0)
                points[n++]=project(a,2)+(project(b,2)-project(a,2))*(u/(u-v));
        }
        if(n==2)line(points[0],points[1]);
        if(n==3)for(int k=0;k<3;++k)line(points[k],points[(k+1)%3]);
    }
}
void polygon(QPainter& p,const Frame& f,const Tri& t,int view){
    QPointF pts[3];
    for(int j=0;j<3;++j)pts[j]=f(project(t[j],view));
    if(std::abs((pts[1].x()-pts[0].x())*(pts[2].y()-pts[0].y())-
                (pts[2].x()-pts[0].x())*(pts[1].y()-pts[0].y()))<1.e-9){
        p.save();p.setPen(QPen(p.brush().color(),1.5));p.drawPolyline(pts,3);p.restore();
    }else p.drawConvexPolygon(pts,3);
}
// Cache projected hull coverage at print resolution. This avoids a triangle
// soup in the PDF and keeps pan/zoom independent of the subdivision count.
void outline(QImage& image,QRgb edge){
    const QImage mask=image;
    image.detach();
    for(int y=0;y<image.height();++y){
        auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));
        for(int x=0;x<image.width();++x){
            if(!row[x])continue;
            if(x==0||y==0||x+1==image.width()||y+1==image.height()||
               x<2||y<2||x+2>=image.width()||y+2>=image.height()||
               !mask.pixel(x-1,y)||!mask.pixel(x+1,y)||!mask.pixel(x,y-1)||!mask.pixel(x,y+1)||
               !mask.pixel(x-2,y)||!mask.pixel(x+2,y)||!mask.pixel(x,y-2)||!mask.pixel(x,y+2))row[x]=edge;
        }
    }
}
Book prepare(const fs::ModelSnapshot& m,const std::atomic_bool& stop){
    Book book;book.title=m.name;
    const auto parts=m.arrangement["parts"].toObject(),types=m.arrangement["types"].toObject();
    const auto codes=equipmentDrawingNumbers(parts);
    const auto frames=fs::ga::frameList(m.arrangement.value("general").toObject());
    auto geometry=fs::clearance::drawingGeometry(m,stop);
    QMap<int,QString> layers;
    QSet<fs::EntityId> mirrors;
    for(auto& l:m.layers){
        if(l.fileLayerNumber)layers[*l.fileLayerNumber]=l.name;
        if(l.symmetric)mirrors.insert(l.id);
    }
    int budget=2000000;
    if(parts.isEmpty())throw std::invalid_argument("empty drawing");
    for(auto it=parts.begin();it!=parts.end();++it){
        if(stop)return {};
        const auto p=it.value().toObject(),t=types[p["type"].toString()].toObject();
        const auto point=fs::arr::world(p,fs::arr::xyz(t["mount"].toObject()));
        auto& item=book.items.emplaceBack(Part{it.key(),codes[it.key()],p["name"].toString(),
            p.contains("layer")?layers.value(p["layer"].toInt()):m.arrangement["groups"].toObject().value(p["group"].toString()).toObject().value("name").toString("—"),t,p,point,geometry.take(it.key()),nearestFrame(frames,point.x)});
        book.mass+=t["kg"].toDouble();book.sections.try_emplace(point.x);
        for(int i=0;i<2;++i){
            book.extents[i].add(project(point,i));
            for(auto& face:item.geometry.solid)for(auto v:face)book.extents[i].add(project(v,i));

        }
    }
    for(int i=0;i<book.items.size();++i)
        for(auto& t:book.items[i].geometry.solid){if(stop)return {};cut(book,t,i,budget);}
    const auto unit=fs::arr::metres(m);
    book.design={m.length*unit,m.beam*unit,m.draft*unit};
    for(const auto& s:m.sections)if(s.kind==1)book.stations.insert(s.distance*unit,s.index+1);
    auto eachFacet=[&](auto draw){
        for(auto& facet:m.triangles){
            if(stop)return;
            auto t=facet.vertices;
            for(auto& v:t){v.x*=unit;v.y*=unit;v.z*=unit;}
            draw(t);
            if(mirrors.contains(facet.layer)&&(t[0].y||t[1].y||t[2].y)){
                for(auto& v:t)v.y=-v.y;
                draw(t);
            }
        }
    };
    eachFacet([&](const Tri& t){
        book.surface=true;
        for(auto v:t)for(int i=0;i<2;++i)book.extents[i].add(project(v,i));
        cut(book,t,-1,budget);
    });
    for(int i=0;i<2;++i){
        book.extents[i].add({0,0});
        book.withSpaces[i]=book.extents[i];
        for(const auto& item:book.items)for(const auto& box:item.geometry.spaces)
            for(auto v:box)book.withSpaces[i].add(project(v,i));
        auto& img=book.hull[i];
        img=QImage(3200,820,QImage::Format_ARGB32_Premultiplied);
        if(img.isNull())throw std::bad_alloc();
        img.fill(Qt::transparent);
        Frame f(img.rect(),book.extents[i].rect());
        QPainter p(&img);p.setPen(Qt::NoPen);p.setBrush(QColor("#ffffff"));
        eachFacet([&](const Tri& t){polygon(p,f,t,i);});
        p.end();if(stop)return {};
        outline(img,qRgb(15,15,15));
    }
    return book;
}

void line(QPainter& p,QPointF a,QPointF b,QColor c,double w=1.7,Qt::PenStyle style=Qt::SolidLine){
    p.setPen(QPen(c,w,style));p.drawLine(a,b);
}
void text(QPainter& p,QRectF r,QString s,int px=20,QColor color=ink,bool bold=false,int align=Qt::AlignLeft){
    auto font=p.font();font.setPixelSize(px);font.setBold(bold);
    s.replace('\n',' ');s.replace('\r',' ');
    while(px>15&&QFontMetricsF(font).horizontalAdvance(s)>r.width())font.setPixelSize(--px);
    p.setFont(font);p.setPen(color);
    p.drawText(r,align|Qt::AlignVCenter,QFontMetricsF(font).elidedText(s,Qt::ElideRight,int(r.width())));
}
void marker(QPainter& p,QPointF pos){
    p.setBrush(Qt::white);p.setPen(QPen(amber,3));p.drawEllipse(pos,6,6);
    line(p,pos-QPointF(12,0),pos+QPointF(12,0),amber,2);
    line(p,pos-QPointF(0,12),pos+QPointF(0,12),amber,2);
}
void space(QPainter& p,const Frame& f,const std::array<Vec3,8>& corners,int view){
    for(int i=0;i<8;++i)for(int bit:{1,2,4})if(!(i&bit))
        line(p,f(project(corners[i],view)),f(project(corners[i|bit],view)),amber,2,Qt::DashLine);
}
void panel(QPainter& p,QRectF r,QString caption,QString detail){
    p.setBrush(Qt::NoBrush);p.setPen(QPen(rule,1.3));p.drawRect(r);
    p.fillRect(QRectF(r.left(),r.top(),r.width(),44),pale);
    text(p,{r.left()+16,r.top(),r.width()*.52,44},caption,21,teal,true);
    text(p,{r.left()+r.width()*.54,r.top(),r.width()*.46-15,44},detail,18,faint,false,Qt::AlignRight);
}
void axes(QPainter& p,const Frame& f,QRectF r,double reference=0){
    const auto origin=f({reference,0});
    line(p,{r.left(),origin.y()},{r.right(),origin.y()},faint,1.5,Qt::DashDotLine);
    line(p,{origin.x(),r.top()},{origin.x(),r.bottom()},faint,1.5,Qt::DashDotLine);
}
void dimension(QPainter& p,QPointF a,QPointF b,QPointF label,QString caption,double halfWidth=95){
    line(p,a,b,teal,2);
    const bool vertical=a.x()==b.x()&&a.y()!=b.y();
    const QPointF tick=vertical?QPointF(7,0):QPointF(0,7);
    for(auto point:{a,b})line(p,point-tick,point+tick,teal,2);
    const QRectF rect(label.x()-halfWidth,label.y()-15,2*halfWidth,30);
    p.fillRect(rect,Qt::white);text(p,rect,caption,19,teal,true,Qt::AlignCenter);
}
// Both views have the same paper area and longitudinal datum. Round
// the denominator up so that the stated scale fits the printed A4 frame.
constexpr double paperUnitsPerMetre=1000.*width/297.;
QRectF boundsFor(const Book& b,const Options& o,int view,double datumX=0){
    auto bounds=(o.spaces?b.withSpaces:b.extents)[view];
    bounds.add({datumX,0});
    return bounds.rect();
}
double denominator(const Book& b,const Options& o,QRectF plot){
    const double fit=std::min(Frame(plot,boundsFor(b,o,0)).scale,Frame(plot,boundsFor(b,o,1)).scale);
    const double minimum=std::max(1.,paperUnitsPerMetre/fit);
    const double decade=std::pow(10.,std::floor(std::log10(minimum)));
    for(double step:{1.,1.25,1.5,2.,2.5,3.,4.,5.,6.,7.5,8.,10.})
        if(step*decade>=minimum)return std::ceil(step*decade);
    return std::ceil(minimum);
}
QRectF overviewPlot(QRectF area){return area.adjusted(32,100,-32,-55);}
void stationGrid(QPainter& p,const Book& b,const Frame& f,QRectF plot){
    double next=plot.left()-28;
    for(auto it=b.stations.cbegin();it!=b.stations.cend();++it){
        const double x=f({it.key(),0}).x();
        if(x<plot.left()-.01||x>plot.right()+.01)continue;
        line(p,{x,plot.bottom()},{x,plot.bottom()+8},faint,1);
        if(x<next)continue;
        line(p,{x,plot.top()},{x,plot.bottom()},rule,1,Qt::DotLine);
        text(p,{x-30,plot.bottom()+9,60,28},QString::number(it.value()),18,ink,false,Qt::AlignCenter);
        next=x+std::max(32.,12.*QString::number(it.value()).size()+8.);
    }
}
void elevation(QPainter& p,const Book& b,const Options& o,int view,QRectF area,int group,int focus=-1){
    const bool single=focus>=0;
    const double datumX=single&&b.items[focus].frame?b.items[focus].frame->x:0.;
    const auto title=view?uiText("侧视图"):uiText("俯视图");
    const auto datum=view?uiText("基线 Z = 0  ·  +Z ↑"):uiText("中纵剖面 Y = 0  ·  +Y ↑");
    if(single)panel(p,area,title,datum);
    else{
        text(p,{area.left()+16,area.top(),420,40},title,23,ink,true);
        text(p,{area.right()-520,area.top(),504,40},datum,18,faint,false,Qt::AlignRight);
    }
    const auto bounds=boundsFor(b,o,view,datumX);
    const auto plot=single?area.adjusted(27,58,-27,-76):overviewPlot(area);
    Frame f(plot,bounds);
    if(!single){
        f.scale=paperUnitsPerMetre/denominator(b,o,plot);
        f.center=plot.center()-bounds.center()*f.scale;
    }
    p.save();p.setClipRect(area.adjusted(1,single?45:40,-1,-1),Qt::IntersectClip);
    const auto& img=b.hull[view];
    const Frame cached(img.rect(),b.extents[view].rect());
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF target(f.center-cached.center*(f.scale/cached.scale),QSizeF(img.size())*(f.scale/cached.scale));
    // Bilinear sampling can skip a two-pixel outline on small previews.
    // Area-average the raster preview only. Keep the full source in the PDF.
    const auto pixels=p.deviceTransform().mapRect(target).size();
    if(p.paintEngine()->type()==QPaintEngine::Raster&&pixels.width()<img.width()*.5)
        p.drawImage(target,img.scaledToWidth(std::max(1,qCeil(pixels.width())),Qt::SmoothTransformation));
    else p.drawImage(target,img);
    if(o.grid&&!single)stationGrid(p,b,f,plot);
    axes(p,f,plot,datumX);
    QVector<int> labels;
    for(int pass=0;pass<2;++pass)for(int i=0;i<b.items.size();++i){
        if(single&&i!=focus)continue;
        if((single||i/perSheet==group)!=(pass==1))continue;
        const auto& item=b.items[i];
        const bool active=single||i/perSheet==group;
        if(active)labels.append(i);
        // Each piece is filled once, even when several faces project on
        // top of one another. Dense meshes are rasterized at print resolution.
        const auto& faces=item.geometry.solid;
        if(faces.size()>400){
            QImage layer((area.size()*2).toSize(),QImage::Format_ARGB32_Premultiplied);
            if(layer.isNull())throw std::bad_alloc();
            layer.fill(Qt::transparent);
            QPainter paint(&layer);paint.scale(2,2);paint.translate(-area.topLeft());
            paint.setPen(Qt::NoPen);paint.setBrush(active?QColor(Qt::white):QColor("#dddddd"));
            for(const auto& t:faces)polygon(paint,f,t,view);
            paint.end();outline(layer,active?ink.rgb():faint.rgb());p.drawImage(area,layer);
        }else{
            QPainterPath path;path.setFillRule(Qt::WindingFill);
            for(auto& t:faces){
                auto a=f(project(t[0],view)),c=f(project(t[1],view)),d=f(project(t[2],view));
                if((c.x()-a.x())*(d.y()-a.y())<(c.y()-a.y())*(d.x()-a.x()))std::swap(c,d);
                path.moveTo(a);path.lineTo(c);path.lineTo(d);path.closeSubpath();
            }
            p.setBrush(active?QColor("#ffffff"):QColor("#dddddd"));
            p.setPen(QPen(active?teal:faint,2));
            // A sheet seen edge-on has no filled area. Retain its linework.
            auto filled=path.simplified();
            p.drawPath(filled.isEmpty()?path:filled);
        }
        if(o.spaces&&active)for(auto& box:item.geometry.spaces)space(p,f,box,view);
    }
    if(single){
        const auto& item=b.items[focus];
        const auto pos=f(project(item.mount,view)),origin=f({datumX,0});
        const double baseline=area.bottom()-48;
        line(p,pos,{pos.x(),baseline},teal,1,Qt::DashLine);
        line(p,origin,{origin.x(),baseline},teal,1,Qt::DashLine);
        dimension(p,{origin.x(),baseline},{pos.x(),baseline},
            {std::clamp((origin.x()+pos.x())/2,area.left()+157,area.right()-157),baseline+21},
            longitudinalLabel(item),154);
        marker(p,pos);
    }else{
        std::stable_sort(labels.begin(),labels.end(),[&](int x,int y){return b.items[x].mount.x<b.items[y].mount.x;});
        // Keep identifiers near their actual X. Preserve left-to-right
        // ordering when several devices occupy the same station.
        QVector<double> labelX;
        double next=plot.left()+44;
        for(int index:labels){
            const auto x=std::max(next,f(project(b.items[index].mount,view)).x());
            labelX.append(x);next=x+106;
        }
        next=plot.right()-44;
        for(int j=int(labelX.size())-1;j>=0;--j){
            labelX[j]=std::min(next,labelX[j]);next=labelX[j]-106;
        }
        for(int j=0;j<labels.size();++j){
            const auto& item=b.items[labels[j]];
            const auto pos=f(project(item.mount,view));
            const double x=labelX[j],y=area.top()+62;
            line(p,{x,y+16},pos,teal,1.7);
            p.setBrush(Qt::white);p.setPen(QPen(teal,2));p.drawEllipse(pos,4,4);
            const QRectF label{x-43,y-16,86,32};
            p.drawRoundedRect(label,16,16);text(p,label,item.number,19,ink,true,Qt::AlignCenter);
        }
    }
    p.restore();
}
void section(QPainter& p,const Book& b,const Options& o,int index,QRectF area){
    const auto& part=b.items[index];
    const auto& s=b.sections.at(part.mount.x);
    panel(p,area,uiText("安装基准横剖面"),"X = "+mm(part.mount.x)+" mm");
    Extent bounds;bounds.add({0,0});bounds.add(project(part.mount,2));
    for(auto& l:s.hull){bounds.add(l.p1());bounds.add(l.p2());}
    for(auto& lines:s.parts)for(auto& l:lines){bounds.add(l.p1());bounds.add(l.p2());}
    if(o.spaces)for(auto& box:part.geometry.spaces)for(auto& v:box)bounds.add(project(v,2));
    auto plot=area.adjusted(42,80,-108,-100);
    Frame f(plot,bounds.rect());
    axes(p,f,plot);
    for(auto& l:s.hull)line(p,f(l.p1()),f(l.p2()),ink,3);
    for(auto it=s.parts.cbegin();it!=s.parts.cend();++it)
        for(auto& l:it.value())line(p,f(l.p1()),f(l.p2()),it.key()==index?teal:rule,it.key()==index?4:2);
    if(o.spaces)for(auto& box:part.geometry.spaces)space(p,f,box,2);
    auto pos=f(project(part.mount,2)),base=f({0,0});
    double y=plot.bottom()+24,x=plot.right()+17;
    for(auto point:{pos,base}){
        line(p,point,{point.x(),y},faint,1,Qt::DotLine);
        line(p,point,{x,point.y()},faint,1,Qt::DotLine);
    }
    dimension(p,{base.x(),y},{pos.x(),y},{std::clamp((pos.x()+base.x())/2,area.left()+102,area.right()-102),y+19},"Y  "+mm(part.mount.y));
    p.save();p.translate(x,(pos.y()+base.y())/2);p.rotate(-90);
    const double d=(pos.y()-base.y())/2;
    dimension(p,{d,0},{-d,0},{0,27},"Z  "+mm(part.mount.z));p.restore();
    marker(p,pos);
    QStringList notes;
    if(s.hull.empty())notes<<uiText("该处无船体截线");
    if(!s.parts.contains(index))notes<<uiText("该处无本件截线");
    if(o.spaces&&!part.geometry.spaces.empty())notes<<uiText("虚线为检修空间投影");
    text(p,{area.left()+12,area.bottom()-40,area.width()-24,32},notes.join("  ·  "),17,amber,false,Qt::AlignCenter);
}

void schedule(QPainter& p,const Book& b,int group){
    const QStringList heads{uiText("编号"),uiText("名称"),uiText("分组"),uiText("制造商 / 型号"),
        uiText("长 × 宽 × 高（mm）"),"X (mm)","Y (mm)","Z (mm)",uiText("重量（kg）")};
    const int xs[]{56,145,353,498,710,1006,1164,1322,1480,1624};
    const int first=group*perSheet,end=std::min(first+perSheet,int(b.items.size()));
    p.fillRect(QRectF(56,168,1568,60),teal);
    auto cells=[&](const QStringList& values,int y,bool header){
        for(int c=0;c<values.size();++c)
            text(p,{xs[c]+7.,double(y),xs[c+1]-xs[c]-14.,60},values[c],18,
                header?Qt::white:(c?ink:teal),header||c==0,c>=5?Qt::AlignRight:Qt::AlignLeft);
    };
    cells(heads,168,true);
    for(int i=first;i<end;++i){
        const auto& item=b.items[i];const auto& t=item.type;
        const int y=228+(i-first)*64;
        if((i-first)%2==0)p.fillRect(QRectF(56,y,1568,64),pale);
        QStringList description;
        for(auto k:{"maker","model"})if(!t[k].toString().isEmpty())description<<t[k].toString();
        cells({item.number,item.name,item.layer,description.isEmpty()?QString("—"):description.join(" / "),
            mm(t["length"].toDouble())+" × "+mm(t["width"].toDouble())+" × "+mm(t["height"].toDouble()),
            mm(item.mount.x),mm(item.mount.y),mm(item.mount.z),kg(t["kg"].toDouble())},y+2,false);
        line(p,{56.,y+64.},{1624.,y+64.},rule,1);
    }
    text(p,{56,1010,1568,55},uiText(QStringLiteral("全船设备合计   %1 件     /     %2 kg")).arg(b.items.size()).arg(kg(b.mass)),25,teal,true,Qt::AlignRight);
}
void detail(QPainter& p,const Book& b,const Options& o,int index){
    const auto& item=b.items[index];const auto& t=item.type;
    elevation(p,b,o,0,{56,158,838,299},0,index);
    elevation(p,b,o,1,{56,477,838,299},0,index);
    section(p,b,o,index,{914,158,710,618});
    const double pitch=o.spaces?55:69;
    auto field=[&](int col,int row,QString label,QString value){
        const double rowPitch=(!col&&!item.frame)?pitch*4/3:pitch;
        const double x=56+col*790,y=801+row*rowPitch;
        p.fillRect(QRectF(x,y,778,rowPitch-4),row%2?QColor("#fafafa"):pale);
        text(p,{x+14,y,215,rowPitch-4},label,19,faint);
        text(p,{x+233,y,530,rowPitch-4},value.isEmpty()?QStringLiteral("—"):value,20,ink,true);
    };
    field(0,0,t.contains("mount")?uiText("安装基准 X/Y/Z"):uiText("底面中心 X/Y/Z"),triple(item.mount));
    if(item.frame)field(0,1,uiText("最近施工肋位"),longitudinalLabel(item));
    const auto rotation=fs::arr::xyz(item.placement,"r");
    field(0,item.frame?2:1,uiText("设备旋转 X/Y/Z"),QString("%1°   /   %2°   /   %3°").arg(rotation.x).arg(rotation.y).arg(rotation.z)
        +(item.placement["mirror"].toBool()?uiText("（镜像）"):""));
    field(0,item.frame?3:2,uiText("单件重量"),kg(t["kg"].toDouble())+" kg");
    field(1,0,uiText("制造商"),t["maker"].toString());
    field(1,1,uiText("型号"),t["model"].toString());
    field(1,2,uiText("分组"),item.layer);
    field(1,3,uiText("外形长 / 宽 / 高"),triple({t["length"].toDouble(),t["width"].toDouble(),t["height"].toDouble()}));
    if(o.spaces){
        const auto service=t["service"].toObject();
        p.fillRect(QRectF(56,1021,1568,55),pale);
        text(p,{70,1021,210,55},uiText("检修空间"),19,ink,true);
        for(int i=0;i<3;++i){
            const double x=289+i*445;
            const auto axis=QStringLiteral("XYZ").mid(i,1);
            text(p,{x,1021,111,55},"−"+axis+" / +"+axis,19,faint);
            text(p,{x+115,1021,310,55},mm(service[fs::clearance::sides[2*i]].toDouble())+
                "   /   "+mm(service[fs::clearance::sides[2*i+1]].toDouble())+" mm",20,ink,true);
        }
    }
}
void render(QPainter& p,const Book& b,const Options& o,int page){
    const int n=sheets(b);
    const auto idx=page-2*n;
    QString title=page<n?uiText("设备布置图"):page<2*n?uiText("设备明细表"):uiText("设备安装图");
    if(idx>=0)title+="    "+b.items[idx].number+"   /   "+b.items[idx].name;
    p.save();p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::TextAntialiasing);
    p.fillRect(QRectF(0,0,width,height),Qt::white);
    p.setPen(QPen(ink,2));p.setBrush(Qt::NoBrush);p.drawRect(QRectF(38,38,1604,1112));
    if(page>=n){
    p.fillRect(QRectF(56,54,8,70),teal);
    text(p,{84,46,1140,54},title,35,ink,true);
    text(p,{84,98,1070,35},b.title.isEmpty()?QString("FreeShip 26"):b.title,19,faint);
    text(p,{1220,48,404,42},QString("FS26    /    %1   —   %2").arg(page+1,2,10,QChar('0')).arg(pages(b,o),2,10,QChar('0')),23,teal,true,Qt::AlignRight);
    text(p,{1120,91,504,38},uiText("安装点全船坐标（mm）"),20,ink,false,Qt::AlignRight);
    }
    if(page<n){
        const QRectF side(56,50,1568,466);
        elevation(p,b,o,1,side,page);
        elevation(p,b,o,0,side.translated(0,480),page);
        const int first=page*perSheet,last=std::min(first+perSheet,int(b.items.size()))-1;
        QString info=b.items[first].number+"  —  "+b.items[last].number+"     "+uiText("引线指向安装基准或底面中心");
        if(o.spaces&&std::any_of(b.items.begin()+first,b.items.begin()+last+1,[](const auto& v){return !v.geometry.spaces.empty();}))
            info+="     /     "+QString(uiText("虚线为检修空间投影"));
        line(p,{38,1012},{1642,1012},ink,2);
        line(p,{1000,1012},{1000,1150},ink,2);
        line(p,{1000,1082},{1642,1082},ink,1.5);
        line(p,{1404,1012},{1404,1150},ink,1.5);
        auto value=[](double v){return v>0?mm(v):QStringLiteral("—");};
        text(p,{64,1020,912,40},QString(uiText("设计主尺度（mm）   L %1     B %2     T %3"))
            .arg(value(b.design.x),value(b.design.y),value(b.design.z)),21,ink,true);
        QString note=QString(uiText("全船坐标"))+"   X = 0 mm";
        if(o.grid&&!b.stations.isEmpty())note+="      /      "+QString(uiText("站号对应船模横剖站"));
        text(p,{64,1062,912,40},note,19);
        text(p,{64,1104,912,38},info,18,faint);
        text(p,{1014,1012,376,70},b.title.isEmpty()?QString("FreeShip 26"):b.title,22,ink,true,Qt::AlignCenter);
        text(p,{1014,1082,376,68},title,27,ink,true,Qt::AlignCenter);
        text(p,{1414,1012,218,70},QString("1 : %1").arg(denominator(b,o,overviewPlot(side)),0,'f',0),22,ink,true,Qt::AlignCenter);
        text(p,{1414,1082,218,68},QString("FS26   %1 / %2").arg(page+1).arg(pages(b,o)),20,ink,false,Qt::AlignCenter);
        p.restore();return;
    }else if(idx<0)schedule(p,b,page-n);
    else detail(p,b,o,idx);
    line(p,{56,1098},{1624,1098},teal,2);
    text(p,{56,1105,1100,40},uiText("尺寸单位 mm   ·   各视图自适应纸面，请按标注尺寸定位"),18,faint);
    text(p,{1160,1105,464,40},uiText(QStringLiteral("设备共 %1 件")).arg(b.items.size()),18,teal,true,Qt::AlignRight);
    p.restore();
}
bool save(const QString& path,const Book& book,const Options& options){
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly))return false;
    {
        QPdfWriter pdf(&file);
        pdf.setPageLayout(QPageLayout(QPageSize(QPageSize::A4),QPageLayout::Landscape,QMarginsF(0,0,0,0)));
        pdf.setResolution(300);pdf.setTitle(uiText("设备布置图"));pdf.setCreator("FreeShip 26");
        QPainter p;
        if(!p.begin(&pdf))return false;
        p.setWindow(0,0,width,height);
        for(int page=0;page<pages(book,options);++page){
            if(page&&!pdf.newPage())return false;
            render(p,book,options,page);
        }
        if(!p.end())return false;
    }
    return file.commit();
}

struct Job {
    Book book;
    std::atomic_bool stop{false},ready{false};
    bool failed=false;
};
class Controller final:public QObject {
    PdfExportDialog* dialog;
    QCheckBox *spaces,*details,*grid;
    int sidebarWidth=250;
    StudioMessage* status;
    QMap<int,QString> layerNames;
    std::shared_ptr<Job> task=std::make_shared<Job>();
    QTimer timer;
    Options options()const{
        return {spaces->isChecked(),details->isChecked(),grid->isChecked()};
    }
    void refresh(){
        if(!task->ready||task->failed||task->stop||task->book.items.empty())return;
        const auto o=options();const auto& b=task->book;
        if(b.surface)status->clear();
        else status->setMessage(uiText("当前船模没有可绘制的船体曲面，仅绘制设备。"),StudioMessageRole::Warning);
        // Keep the page list intact when only the drawing changes.
        if(dialog->pageList.rowCount()!=pages(b,o)){
            QStringList labels;
            for(const auto* title:{"设备布置图","明细表"}){
                for(int i=0;i<sheets(b);++i){
                    QString label=uiText(title);
                    if(sheets(b)>1)label+="  "+b.items[i*perSheet].number+" – "+b.items[std::min((i+1)*perSheet,int(b.items.size()))-1].number;
                    labels<<label;
                }
            }
            if(o.details)for(const auto& item:b.items)labels<<item.number+"   "+item.name;
            const int page=dialog->previewPage();
            dialog->setPageCount(int(labels.size()),labels,page<labels.size()?page:0);
            dialog->pageList.setHorizontalHeaderLabels({uiText("页码"),uiText("图纸")});
            dialog->pageList.setFixedWidth(sidebarWidth);
        }
        int page=dialog->previewPage();
        dialog->preview.showPage({width,height},1,page,[data=task,o,page](QPainter& p,QSizeF,double){
            render(p,data->book,o,page);
        });
        dialog->confirm()->setEnabled(true);
    }
    void exportFile(){
        const auto o=options();
        auto* picker=new QFileDialog(dialog,uiText("导出设备布置图"),{},"PDF (*.pdf)");
        picker->setObjectName("equipment_drawing_path");
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setAcceptMode(QFileDialog::AcceptSave);picker->setFileMode(QFileDialog::AnyFile);
        picker->setDefaultSuffix("pdf");picker->selectFile("equipment.pdf");
        connect(picker,&QFileDialog::fileSelected,this,[this,o](const QString& path){
            if(task->stop||path.isEmpty())return;
            bool ok=false;
            try{ok=save(path,task->book,o);}catch(const std::exception&){}
            dialog->setProperty("exportOk",ok);
            status->setMessage(ok?uiText("设备布置图已导出。"):uiText("无法保存设备布置图，请检查文件和输出目录。"),
                ok?StudioMessageRole::Feedback:StudioMessageRole::Warning);
        });
        showStudioDialog(*picker);
    }
public:
    Controller(PdfExportDialog* d,std::shared_ptr<const fs::ModelSnapshot> model):QObject(d),dialog(d){
        dialog->setObjectName("equipment_drawing_dialog");
        bindUiText(dialog,"windowTitle","设备布置图");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->resize(1140,670);
        dialog->setPageDimensions({297,210});
        dialog->confirm()->setObjectName("equipment_drawing_save");
        QObject::disconnect(&dialog->buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
        setStudioFormatButton(dialog->confirm(),"pdf",uiText("导出设备布置图"));
        dialog->confirm()->setEnabled(false);
        connect(dialog->confirm(),&QPushButton::clicked,this,&Controller::exportFile);
        for(auto& l:model->layers)if(l.fileLayerNumber)layerNames[*l.fileLayerNumber]=layerDisplayName(l);
        details=new QCheckBox;spaces=new QCheckBox;
        bindUiText(details,"text","逐件安装图");bindUiText(spaces,"text","检修空间");
        details->setObjectName("equipment_include_install");spaces->setObjectName("equipment_include_service");
        grid=new QCheckBox;bindUiText(grid,"text","横剖站");grid->setObjectName("equipment_station_grid");
        grid->setEnabled(std::any_of(model->sections.begin(),model->sections.end(),[](const auto& s){return s.kind==1;}));
        for(auto* box:{details,grid,spaces}){
            box->setChecked(box!=spaces&&box->isEnabled());
            connect(box,&QCheckBox::toggled,this,&Controller::refresh);
        }
        dialog->scaleOptions.addRow(details);
        auto* overlays=new QHBoxLayout;
        overlays->setSpacing(18);overlays->addWidget(grid);overlays->addWidget(spaces);overlays->addStretch();
        dialog->scaleOptions.addRow(overlays);
        sidebarWidth=std::max(250,dialog->scaleOptions.sizeHint().width());
        dialog->pageList.setFixedWidth(sidebarWidth);
        dialog->pageList.setWordWrap(false);
        status=new StudioMessage(StudioMessageRole::Explanation,uiText("正在生成设备布置图…"));
        dialog->addPreviewFooter(status);
        connect(&dialog->pageList,&QTableWidget::currentCellChanged,this,&Controller::refresh);
        connect(dialog,&QDialog::finished,this,[this]{task->stop=true;});
        connect(&timer,&QTimer::timeout,this,[this]{
            if(!task->ready)return;
            timer.stop();
            if(task->failed||task->book.items.empty()){
                status->setMessage(uiText("无法生成图纸，请检查设备网格、检修空间或剖切数量。"),StudioMessageRole::Warning);
                return;
            }
            for(auto& item:task->book.items)
                if(item.placement.contains("layer"))if(const auto name=layerNames.value(item.placement["layer"].toInt());!name.isEmpty())item.layer=name;
            refresh();
        });
        QThreadPool::globalInstance()->start([job=task,model]{
            try{job->book=prepare(*model,job->stop);}catch(...){job->failed=true;}
            job->ready=true;
        });
        timer.start(30);
    }
    ~Controller()override{task->stop=true;}
};
}

QDialog* openEquipmentDrawing(QWidget* owner,std::shared_ptr<const fs::ModelSnapshot> model){
    auto* dialog=new PdfExportDialog(owner,PdfExportDialog::Navigation::SheetSidebar);
    new Controller(dialog,std::move(model));
    showStudioDialog(*dialog);
    return dialog;
}
