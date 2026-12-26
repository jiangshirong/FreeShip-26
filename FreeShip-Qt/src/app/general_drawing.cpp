// SPDX-License-Identifier: GPL-2.0-or-later
#include "general_drawing.h"
#include "drawing_dimension.h"
#include "ui_language.h"
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextStream>
#include <QPageLayout>
#include <algorithm>
#include <cmath>

namespace fs::ga {
namespace {
constexpr int pageWidth=1680,pageHeight=1188,perPage=16;
QString num(double v){return QString::number(std::abs(v)<.0005?0:v,'f',3);}
QString mm(double v){return num(1000*v);}
void label(QPainter& p,QRectF box,QString value,int size,bool bold=false,int align=Qt::AlignCenter){
    auto font=p.font();font.setPixelSize(size);font.setBold(bold);
    value.replace('\n',' ');value.replace('\r',' ');
    while(size>14&&QFontMetricsF(font).horizontalAdvance(value)>box.width())font.setPixelSize(--size);
    p.setFont(font);p.setPen(Qt::black);
    p.drawText(box,align|Qt::AlignVCenter,QFontMetricsF(font).elidedText(value,Qt::ElideRight,box.width()));
}
void line(View& v,QString key,QPointF a,QPointF b,double weight=1.5,Qt::PenStyle style=Qt::SolidLine){
    v.paths.append({key,{a,b},false,weight,style});
}
void frameGrid(View& view,const Design& d,double k){
    double last=-1e30;
    const double bottom=view.ymid-view.height/2,top=view.ymid+view.height/2;
    for(auto f:d.frames){
        if(f.x<d.lo-1.e-6||f.x>d.hi+1.e-6)continue;
        line(view,"FRAMES",{f.x,bottom-7/k},{f.x,bottom-17/k},1);
        const auto id=QString::number(f.number);
        if((f.x-last)*k<std::max(35.,14.*id.size()+8.))continue;
        line(view,"FRAMES",{f.x,bottom},{f.x,top},.8,Qt::DotLine);
        view.text.append({{f.x,bottom-33/k},id,16,78});
        last=f.x;
    }
}
// Union the sampled strips along X. Draw continuous outlines, not the
// interior edges of the numerical integration cells.
template<class Limits>void span(View& v,const Design& d,const QString& name,Limits limits,double weight){
    QPolygonF upper,lower;
    auto flush=[&]{
        if(upper.isEmpty())return;
        for(auto it=lower.crbegin();it!=lower.crend();++it)upper<<*it;
        v.paths.append({name,upper,true,weight});upper.clear();lower.clear();
    };
    for(int i=0;i<d.strips.size();++i){
        const auto& s=d.strips[i];
        const auto bounds=limits(s);
        if(!bounds){flush();continue;}
        if(upper.isEmpty()){upper<<QPointF(s.a,bounds->second);lower<<QPointF(s.a,bounds->first);}
        upper<<QPointF(s.x(),bounds->second);lower<<QPointF(s.x(),bounds->first);
        if(i+1==d.strips.size()||!limits(d.strips[i+1])){
            upper<<QPointF(s.b,bounds->second);lower<<QPointF(s.b,bounds->first);
        }
    }
    flush();
}
using Range=std::optional<std::pair<double,double>>;
Range extent(const Strip& s,int deck){
    if(deck<0){auto rect=s.hull.boundingRect();return std::pair{rect.left(),rect.right()};}
    auto it=s.decks.constFind(deck);
    if(it==s.decks.cend())return {};
    return std::pair{it.value().first().x(),it.value().last().x()};
}
void addDevices(View& v,const Design& d,bool side,int deck,double k){
    QVector<const Device*> items;
    for(const auto& part:d.equipment){
        if(!part.visible||(!side&&part.floor!=deck))continue;
        for(const auto& poly:part.projection[side?0:1])v.paths.append({"EQUIPMENT",poly,true,1.9});
        items<<&part;
    }
    std::sort(items.begin(),items.end(),[](auto a,auto b){return a->mount.x<b->mount.x;});
    // Below the leader spacing limit retain the physical footprint and schedule.
    double next=v.xmid-v.width/2;
    for(auto part:items){
        auto point=QPointF(part->mount.x,side?part->mount.z:part->mount.y);
        double x=std::max(next,point.x());
        if(x>v.xmid+v.width/2)continue;
        const double y=v.ymid+v.height/2+30/k;
        line(v,"LEADERS",point,{x,y-10/k},1.15);
        v.text.append({{x,y},part->number,17,73});next=x+76/k;
    }
}
void addRooms(View& v,const Design& d,int deck,double k){
    QMap<int,QRectF> boxes;
    for(const auto& s:d.strips)for(const auto& cell:s.spaces)if(cell.room>=0&&cell.floor==deck){
        auto r=cell.section.boundingRect();
        QRectF rect(s.a,r.left(),s.b-s.a,r.width());
        boxes[cell.room]=boxes.value(cell.room).united(rect);
    }
    for(auto it=boxes.cbegin();it!=boxes.cend();++it){
        const auto& room=d.rooms[it.key()];if(!room.visible)continue;
        const auto r=it.value();QString name=room.name.isEmpty()?room.use:room.name;
        const double width=r.width()*k-6;
        if(width<44||r.height()*k<18)continue;
        if(name.isEmpty()||name.size()*19+64>width)name=room.number;
        else name=room.number+"  "+name;
        // Keep the label off equipment and bulkheads. A tapered space may
        // be much narrower at one end than its overall bounding rectangle.
        QFont font;font.setPixelSize(17);
        const double tw=(QFontMetricsF(font).horizontalAdvance(name)+10.)/k;
        const QSizeF size(std::min(tw,r.width()),24/k);
        QPointF place=r.center();
        for(double frac:{.5,.35,.65,.25,.75}){
            const double x=r.left()+r.width()*frac;
            const auto& strip=d.strips[d.nearest(x)];
            bool fits=false;
            for(const auto& b:strip.spaces)if(b.room==it.key()&&b.floor==deck){
                const auto cross=b.section.boundingRect();
                const auto y=cross.center().x();
                const QRectF label(x-size.width()/2,y-size.height()/2,size.width(),size.height());
                if(!r.contains(label)||cross.width()<size.height())continue;
                if(std::any_of(v.paths.cbegin(),v.paths.cend(),[&](const Linework& p){
                    return p.layer=="EQUIPMENT"&&p.points.boundingRect().intersects(label);
                }))continue;
                place={x,y};fits=true;break;
            }
            if(fits)break;
        }
        v.text.append({place,name,17,width});
    }
}
// Model coordinates are metres. Reserve paper space per dimension lane so
// small offsets still have legible, non-overlapping values outside the hull.
constexpr int lanes=4;
void sectionAnnotations(View& v,const QVector<DeviceCut>& cuts,int first,double k){
    const double top=v.ymid+v.height/2,bottom=v.ymid-v.height/2,right=v.width/2;
    line(v,"DATUM",{-right-12/k,0},{right+12/k,0},1.1,Qt::DashDotLine);
    v.text.append({{0,top+22/k},"CL",16,46});
    v.text.append({{-right-36/k,0},"BL",16,46});
    const int n=std::min<int>(lanes,cuts.size()-first);
    const auto labelTop=std::max(top-18/k,bottom+((n-1)*29+10)/k);
    for(int i=first;i<cuts.size()&&i<first+lanes;++i){
        const auto& cut=cuts[i];
        const int lane=i-first;
        auto draw=[&](QString layer,QPointF a,QPointF b,double width,Qt::PenStyle pen=Qt::SolidLine){
            if(a!=b)v.paths.append({layer,{a,b},false,width,pen,cut.source});
        };
        auto dim=[&](QPointF a,QPointF b){draw("DIMENSIONS",a,b,1.45);};
        auto witness=[&](QPointF a,QPointF b){draw("DIM_EXT",a,b,1,Qt::DotLine);};
        const auto p=cut.mount;
        const double y=p.x(),z=p.y();
        const double row=bottom-(23+27*lane)/k,col=right+(25+25*lane)/k;
        if(y!=0)witness({0,0},{0,row});
        if(z!=0)witness({0,0},{col,0});
        witness(p,{y,row});witness(p,{col,z});
        dimensionLines({0,row},{y,row},5/k,dim);
        dimensionLines({col,0},{col,z},5/k,dim);
        // Mark the projected installation datum even when it is off the cut surface.
        draw("MOUNT",p-QPointF(5/k,0),p+QPointF(5/k,0),1.5);
        draw("MOUNT",p-QPointF(0,5/k),p+QPointF(0,5/k),1.5);
        const double sign=y<0?-1.:1.;
        const double anchor=sign*(right+13/k);
        draw("DIMENSIONS",{y,row},{anchor,row},1.);
        v.text.append({{anchor+sign*148/k,row},cut.number+"   Y "+mm(y)+" mm",17,290,"DIM_TEXT",cut.source});
        const double level=n==1?std::clamp(z/2,bottom+10/k,std::max(bottom+10/k,labelTop)):labelTop-29*lane/k;
        const QPointF elbow(col+14/k,level);
        draw("DIMENSIONS",{col,z/2},elbow,1.);
        draw("DIMENSIONS",elbow,{right+130/k,level},1.);
        v.text.append({{right+278/k,level},cut.number+"   Z "+mm(z)+" mm",17,290,"DIM_TEXT",cut.source});
        // A leader must terminate on the actual contour, never on a bounding box.
        auto tip=cut.contours.first().first();
        for(const auto& ring:cut.contours)for(auto point:ring)
            if(point.x()<tip.x()||(point.x()==tip.x()&&point.y()>tip.y()))tip=point;
        // Use paper-space lanes for multiple IDs, leaving a gap around BL.
        const double preferred=n==1?std::clamp(tip.y()+22/k,bottom,top):v.ymid+((n-1)*.5-lane)*29/k;
        const double leaderZ=preferred+(preferred<0?-20:20)/k;
        draw("LEADERS",tip,{-right-32/k,leaderZ},1.2);
        draw("LEADERS",{-right-32/k,leaderZ},{-right-65/k,leaderZ},1.2);
        v.text.append({{-right-106/k,leaderZ},cut.number,18,76,"EQUIPMENT_ID",cut.source});
    }
}
}
Sheets::Sheets(std::shared_ptr<const Design> model,Options o,const DrawingSections& sections)
    :design(std::move(model)),settings(o){
    auto& d=*design;
    const double metresPerPage=(o.a3?.420:.297);
    double xmin=d.lo,xmax=d.hi,ymax=d.radius,zmin=std::min(0.,d.bottom),zmax=d.top;
    if(o.devices)for(const auto& item:d.equipment)if(item.visible)for(int i=0;i<2;++i)for(auto& poly:item.projection[i]){
        QRectF box=poly.boundingRect();xmin=std::min(xmin,box.left());xmax=std::max(xmax,box.right());
        if(i)ymax=std::max({ymax,std::abs(box.top()),std::abs(box.bottom())});
        else{zmin=std::min(zmin,box.top());zmax=std::max(zmax,box.bottom());}
    }
    const auto& cuts=sections.transverse;
    const bool annotate=o.section&&o.devices&&!cuts.items.isEmpty();
    if(annotate)for(const auto& cut:cuts.items){
        ymax=std::max(ymax,std::abs(cut.mount.x()));
        zmin=std::min(zmin,cut.mount.y());zmax=std::max(zmax,cut.mount.y());
        for(const auto& ring:cut.contours){
            auto box=ring.boundingRect();
            ymax=std::max({ymax,std::abs(box.left()),std::abs(box.right())});
            zmin=std::min(zmin,box.top());zmax=std::max(zmax,box.bottom());
        }
    }
    const double full=pageWidth/metresPerPage;
    minimum=full*std::max({(xmax-xmin)/1430.,2*ymax/317.,(zmax-zmin)/317.});
    const int count=annotate?std::min<int>(cuts.items.size(),lanes):0;
    if(annotate)minimum=std::max({minimum,full*2*ymax/720.,full*(zmax-zmin)/(346-27*count)});
    scale=o.ratio>0?o.ratio:std::ceil(minimum-1.e-9);
    const double k=full/std::max(scale,.00001);
    auto start=[&](bool side,QString name)->View&{
        auto& v=views.emplaceBack();v.title=name;v.xmid=(xmin+xmax)/2;v.width=xmax-xmin;
        v.ymid=side?(zmin+zmax)/2:0;v.height=side?zmax-zmin:2*ymax;
        if(o.grid)frameGrid(v,d,k);
        line(v,"DATUM",{d.lo-25/k,0},{d.hi+25/k,0},1.3,Qt::DashDotLine);
        v.text.append({{d.lo-53/k,0},side?"BL":"CL",17,48});
        return v;
    };
    // First in the sheet set and at the ship origin in model-space DXF.
    // The Z cut contains only geometry that meets this plane, on its own layers.
    if(sections.horizontal){
        const auto& plane=*sections.horizontal;
        auto& v=start(false,QString(uiText("水平剖面 Z = %1 mm")).arg(mm(plane.z)));
        for(const auto& ring:plane.hull)v.paths.append({"HULL_CUT_Z",ring,true,2.7});
        if(o.devices){
            QVector<std::pair<QPointF,const DeviceCut*>> leaders;
            for(const auto& item:plane.equipment.items){
                auto tip=item.contours.first().first();
                for(const auto& ring:item.contours){
                    v.paths.append({"EQUIPMENT_CUT_Z",ring,true,2.6,Qt::SolidLine,item.source});
                    for(auto pt:ring)if(pt.y()>tip.y())tip=pt;
                }
                leaders.append({tip,&item});
            }
            std::stable_sort(leaders.begin(),leaders.end(),[](auto a,auto b){return a.first.x()<b.first.x();});
            double next=xmin;
            for(const auto& [tip,item]:leaders){
                const double x=std::max(next,tip.x());
                if(x>xmax)break; // same spacing policy as the two projection views
                const double y=v.height/2+30/k;
                v.paths.append({"LEADERS",{tip,{x,y-10/k}},false,1.15,Qt::SolidLine,item->source});
                v.text.append({{x,y},item->number,17,73,"EQUIPMENT_ID",item->source});
                next=x+76/k;
            }
        }
    }
    if(!o.hidden.contains("profile")){
        auto& v=start(true,uiText("侧面图"));
        span(v,d,"HULL",[](const auto& s)->Range{auto r=s.hull.boundingRect();return std::pair{r.top(),r.bottom()};},2.8);
        if(d.water>=zmin&&d.water<=zmax){
            line(v,"DWL",{d.lo,d.water},{d.hi+26/k,d.water},1.2,Qt::DashDotLine);
            v.text.append({{d.hi+58/k,d.water},"DWL",16,56});
        }
        for(auto key:{"aft_perpendicular_m","forward_perpendicular_m"})if(d.principal.contains(key)){
            const double x=d.principal[key].toDouble();
            if(x>=xmin&&x<=xmax){
                line(v,"PERPENDICULARS",{x,zmin},{x,zmax+16/k},1.7,Qt::DashDotLine);
                v.text.append({{x,zmax+31/k},*key=='a'?"AP":"FP",16,50});
            }
        }
        for(int i=0;i<d.decks.size();++i){
            if(!d.decks[i].visible)continue;
            QPolygonF line;
            for(const auto& s:d.strips){
                auto at=s.decks.constFind(i);
                if(at==s.decks.cend()){
                    if(!line.isEmpty()){v.paths.append({"DECK",line,false,2});line.clear();}
                    continue;
                }
                line<<QPointF(s.x(),at.value().first().y());
            }
            if(!line.isEmpty())v.paths.append({"DECK",line,false,2});
        }
        for(int i=0;i<d.transverse.size();++i){
            if(!d.transverse[i].visible)continue;
            auto r=d.walls[i].boundingRect();
            double x=d.transverse[i].at;
            line(v,"BULKHEAD",{x,r.top()},{x,r.bottom()},2.1);
        }
        if(o.devices)addDevices(v,d,true,-1,k);
    }
    QVector<int> decks;
    for(int i=0;i<d.decks.size();++i)if(d.decks[i].visible&&!o.hidden.contains(d.decks[i].id))decks<<i;
    std::sort(decks.begin(),decks.end(),[&](int a,int b){return d.decks[a].z>d.decks[b].z;});
    if(!o.hidden.contains("bottom"))decks<<-1;
    for(int i:decks){
        const QString projection=QStringLiteral("    ")+uiText("轮廓投影");
        auto& v=start(false,i<0?QString(uiText("舱底平面图"))+projection:
            d.decks[i].name+projection+QString("    Z = %1 mm").arg(mm(d.decks[i].z)));
        span(v,d,i<0?"HULL":"DECK",[=](const auto& s){return extent(s,i);},2.7);
        for(auto& wall:d.transverse)if(wall.visible){
            auto edges=extent(d.strips[d.nearest(wall.at)],i);
            if(edges)line(v,"BULKHEAD",{wall.at,edges->first},{wall.at,edges->second},2.2);
        }
        for(auto& wall:d.longitudinal)if(wall.visible){
            for(auto& s:d.strips)if(auto r=extent(s,i);r&&wall.at>=r->first&&wall.at<=r->second)
                line(v,"BULKHEAD",{s.a,wall.at},{s.b,wall.at},2.2);
        }
        if(o.devices)addDevices(v,d,false,i,k);
        if(o.labels)addRooms(v,d,i,k);
    }
    if(o.section){
        const auto& s=d.section;
        View v;v.title=QString(uiText("横剖面 X = %1 mm")).arg(mm(s.x()));
        v.width=ymax*2;v.height=zmax-zmin;v.ymid=(zmin+zmax)/2;
        v.paths.append({"HULL",s.hull,!s.open,2.7});
        for(auto i=s.decks.begin();i!=s.decks.end();++i)if(d.decks[i.key()].visible)v.paths.append({"DECK",i.value(),false,2.3});
        for(auto i=s.walls.begin();i!=s.walls.end();++i)if(d.longitudinal[i.key()].visible)line(v,"BULKHEAD",i->p1(),i->p2(),2.2);
        line(v,"DATUM",{0,zmin-12/k},{0,zmax+8/k},1.1,Qt::DashDotLine);
        if(annotate)for(const auto& cut:cuts.items)for(const auto& ring:cut.contours)
            v.paths.append({"EQUIPMENT_CUT",ring,true,2.6,Qt::SolidLine,cut.source});
        if(o.labels)for(auto& cell:s.spaces){
            const auto box=cell.section.boundingRect();
            if(cell.room<0||!d.rooms[cell.room].visible||box.width()*k<54||box.height()*k<22)continue;
            for(double fraction:{.5,.7,.3}){
                const QPointF at(box.center().x(),box.top()+fraction*box.height());
                const QRectF label(at-QPointF(32/k,12/k),QSizeF(64/k,24/k));
                if(annotate&&std::any_of(v.paths.cbegin(),v.paths.cend(),[&](const Linework& path){
                    return path.layer=="EQUIPMENT_CUT"&&path.points.boundingRect().intersects(label);
                }))continue;
                v.text.append({at,d.rooms[cell.room].number,17,65});break;
            }
        }
        if(!annotate)views<<v;
        else for(int first=0;first<cuts.items.size();first+=lanes){
            auto& detail=views.emplaceBack(v);
            if(cuts.items.size()>lanes)detail.title+=QString("   %1/%2").arg(first/lanes+1).arg((cuts.items.size()+lanes-1)/lanes);
            sectionAnnotations(detail,cuts.items,first,k);
            detail.ymid-=(27*count-10)/(2*k);
            detail.height+=(27*count+60)/k;
        }
    }
    viewPages=(int(views.size())+1)/2;
    for(int i=0;i<viewPages;++i){
        auto shortName=[&](int j){
            return views[j].title.section("    ",0,0).section(" X =",0,0).section(" Z =",0,0);
        };
        pages<<(shortName(i*2)+(i*2+1<views.size()?" / "+shortName(i*2+1):QString{}));
    }
    roomPages=o.hidden.contains("rooms")?0:(int(d.rooms.size())+perPage-1)/perPage;
    for(int i=0;i<roomPages;++i)pages<<uiText("舱室明细");
    if(!o.hidden.contains("materials"))for(int i=0;i<d.decks.size()+d.transverse.size()+d.longitudinal.size();i+=perPage)
        pages<<uiText("构件材料清单");
    if(!o.hidden.contains("equipment"))for(int i=0;i<d.equipment.size();i+=perPage)pages<<uiText("设备明细表");
}
void Sheets::paint(QPainter& p,int page)const{
    const auto& d=*design;
    const double k=pageWidth/(settings.a3?.420:.297)/scale;
    p.save();p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::TextAntialiasing);
    p.fillRect(0,0,pageWidth,pageHeight,Qt::white);p.setBrush(Qt::NoBrush);p.setPen(QPen(Qt::black,2.2));
    p.drawRect(38,38,1604,1112);
    if(page<viewPages){
        for(int slot=0;slot<2;++slot){
            const int i=page*2+slot;if(i>=views.size())break;
            const auto& v=views[i];const double top=54+slot*476;
            label(p,{78,top,1500,42},v.title,24,true,Qt::AlignLeft);
            QTransform t(k,0,0,-k,840-k*v.xmid,top+250+k*v.ymid);
            p.save();p.setClipRect(QRectF(40,top+42,1600,430),Qt::IntersectClip);
            for(const auto& path:v.paths){
                p.setPen(QPen(path.layer=="FRAMES"?QColor(135,135,135):QColor(Qt::black),path.width,path.pen));
                if(path.closed)p.drawPolygon(t.map(path.points));else p.drawPolyline(t.map(path.points));
            }
            for(auto& c:v.text){
                auto pt=t.map(c.point);
                QRectF box(pt.x()-c.width/2,pt.y()-12,c.width,24);
                if(c.label.startsWith('C')&&c.label.size()>1&&c.label[1].isDigit()){
                    auto font=p.font();font.setBold(false);font.setPixelSize(int(c.size));
                    const double w=std::min(c.width,QFontMetricsF(font).horizontalAdvance(c.label)+6.);
                    p.fillRect(QRectF(pt.x()-w/2,pt.y()-11,w,22),Qt::white);
                }
                label(p,box,c.label,c.size);
            }
            p.restore();
        }
    }else{
        const bool rooms=page<viewPages+roomPages;
        const auto plates=d.decks+d.transverse+d.longitudinal;
        const int sheets=settings.hidden.contains("materials")?0:(plates.size()+perPage-1)/perPage;
        const bool material=!rooms&&page<viewPages+roomPages+sheets;
        const int first=(page-viewPages-(rooms?0:roomPages)-(rooms||material?0:sheets))*perPage;
        const int count=rooms?d.rooms.size():material?plates.size():d.equipment.size();
        const int x[]={64,188,482,737,978,1208,1430,1616};
        auto row=[&](QStringList items,int index){
            const double y=113+51*index;
            p.setPen(QPen(Qt::black,index?1:2));p.drawLine(64,y,1616,y);
            for(int i=0;i<7;++i)label(p,{x[i]+5.,y,x[i+1]-x[i]-10.,51},items[i],18,!index,i>=3?Qt::AlignRight:Qt::AlignLeft);
        };
        label(p,{64,50,1530,52},pages[page],25,true,Qt::AlignLeft);
        row(material?QStringList{uiText("编号"),uiText("名称"),uiText("材料"),uiText("板厚 (mm)"),uiText("密度 (kg/m³)"),uiText("面积 (m²)"),uiText("重量（kg）")}:
            rooms?QStringList{uiText("编号"),uiText("舱室名称"),uiText("用途"),uiText("起点 X (mm)"),uiText("终点 X (mm)"),uiText("估算容积 (m³)"),uiText("上界")}:
            QStringList{uiText("编号"),uiText("名称"),uiText("所在空间"),"X (mm)","Y (mm)","Z (mm)",uiText("重量（kg）")},0);
        for(int i=first;i<std::min(first+perPage,count);++i){
            if(material){
                const auto& plate=plates[i];
                row({QString("P%1").arg(i+1,3,10,QChar('0')),plate.name,plate.material+(plate.manualKg>=0?QStringLiteral(" ")+uiText("手动指定"):QString{}),mm(plate.thickness),
                    num(plate.density),num(plate.area),num(plate.kilograms())},i-first+1);
            }else if(rooms){
                auto& r=d.rooms[i];
                row({r.number,r.name,r.use,mm(r.start),mm(r.end),num(r.volume),r.open?uiText("开放"):uiText("有界")},i-first+1);
            }else{
                auto& e=d.equipment[i];
                row({e.number,e.name,e.room<0?"—":d.rooms[e.room].number,mm(e.mount.x),mm(e.mount.y),mm(e.mount.z),num(e.mass)},i-first+1);
            }
        }
    }
    p.setPen(QPen(Qt::black,1.8));
    p.drawLine(38,1004,1642,1004);p.drawLine(933,1004,933,1150);
    p.drawLine(933,1076,1642,1076);p.drawLine(1402,1004,1402,1150);
    auto dim=[&](const char* key){return d.principal.contains(key)?mm(d.principal[key].toDouble()):QString("—");};
    label(p,{63,1010,849,42},QString("L  %1     B  %2     T  %3     mm").arg(mm(d.length),mm(d.beam),mm(d.draft)),20,true,Qt::AlignLeft);
    label(p,{63,1050,849,42},QString("LPP  %1     D  %2     mm").arg(dim("length_between_perpendiculars_m"),dim("moulded_depth_m")),19,false,Qt::AlignLeft);
    label(p,{63,1094,849,42},d.open?uiText("开放空间按舷顶连线估算，未核验水密性。"):uiText("布置估算，未扣板厚及设备体积，未核验水密性。"),17,false,Qt::AlignLeft);
    label(p,{944,1004,446,72},d.title,24,true);
    label(p,{944,1076,446,74},(page<viewPages?uiText("总布置图"):pages[page])+"    "+d.number+"   "+d.revision,22,true);
    label(p,{1410,1004,224,72},page<viewPages?QString("1 : %1").arg(scale,0,'g',8):"—",22,true);
    label(p,{1410,1076,224,74},QString("FS26    %1 / %2").arg(page+1).arg(pages.size()),19);
    p.restore();
}
bool Sheets::pdf(const QString& file)const{
    QSaveFile out(file);if(!out.open(QIODevice::WriteOnly))return false;
    {
        QPdfWriter pdf(&out);pdf.setTitle(uiText("总布置图"));pdf.setResolution(300);
        pdf.setPageLayout(QPageLayout(QPageSize(settings.a3?QPageSize::A3:QPageSize::A4),QPageLayout::Landscape,{}));
        QPainter p;if(!p.begin(&pdf))return false;
        p.setWindow(0,0,pageWidth,pageHeight);
        for(int i=0;i<pages.size();++i){if(i&&!pdf.newPage())return false;paint(p,i);}
        if(!p.end())return false;
    }
    return out.commit();
}
bool Sheets::dxf(const QString& file)const{
    QSaveFile out(file);if(!out.open(QIODevice::WriteOnly))return false;
    QTextStream t(&out);t.setRealNumberNotation(QTextStream::FixedNotation);t.setRealNumberPrecision(7);
    t<<"0\nSECTION\n2\nHEADER\n9\n$ACADVER\n1\nAC1021\n9\n$INSUNITS\n70\n4\n0\nENDSEC\n0\nSECTION\n2\nTABLES\n";
    int nextHandle=0x100;
    auto handle=[&]{return QString::number(nextHandle++,16).toUpper();};
    auto table=[&](const char* name,int id,int count){
        t<<"0\nTABLE\n2\n"<<name<<"\n5\n"<<id<<"\n330\n0\n100\nAcDbSymbolTable\n70\n"<<count<<"\n";
    };
    table("APPID",1,1);
    t<<"0\nAPPID\n5\n"<<handle()<<"\n330\n1\n100\nAcDbSymbolTableRecord\n100\nAcDbRegAppTableRecord\n2\nFS26\n70\n0\n0\nENDTAB\n";
    table("LTYPE",2,3);
    auto pattern=[&](QString name,std::initializer_list<double> lengths){
        double sum=0;for(double length:lengths)sum+=std::abs(length);
        t<<"0\nLTYPE\n5\n"<<handle()<<"\n330\n2\n100\nAcDbSymbolTableRecord\n100\nAcDbLinetypeTableRecord\n2\n"<<name
         <<"\n70\n0\n3\n"<<name<<"\n72\n65\n73\n"<<lengths.size()<<"\n40\n"<<sum<<"\n";
        for(double length:lengths)t<<"49\n"<<length<<"\n74\n0\n";
    };
    pattern("CONTINUOUS",{});pattern("GA_DOT",{.25,-.75});pattern("GA_CENTER",{4,-1,.5,-1});
    QSet<QString> layers{"0","NOTES"};
    for(const auto& view:views){
        for(const auto& path:view.paths)layers.insert(path.layer);
        for(const auto& c:view.text)layers.insert(c.layer);
    }
    t<<"0\nENDTAB\n";
    table("LAYER",3,layers.size());
    auto layerNames=layers.values();std::sort(layerNames.begin(),layerNames.end());
    for(const auto& name:layerNames)
        t<<"0\nLAYER\n5\n"<<handle()<<"\n330\n3\n100\nAcDbSymbolTableRecord\n100\nAcDbLayerTableRecord\n2\n"<<name
         <<"\n70\n0\n62\n7\n6\nCONTINUOUS\n";
    t<<"0\nENDTAB\n0\nENDSEC\n0\nSECTION\n2\nENTITIES\n";
    auto source=[&](const QString& id){
        if(!id.isEmpty())t<<"1001\nFS26\n1000\n"<<id<<"\n";
    };
    double offset=0;
    const double k=pageWidth/(settings.a3?.420:.297)/scale;
    for(const auto& v:views){
        auto caption=[&](QPointF point,QString text,double size,QString layer="NOTES",QString id={}){
            text.replace('\n',' ');text.replace('\r',' ');
            t<<"0\nTEXT\n5\n"<<handle()<<"\n100\nAcDbEntity\n8\n"<<layer<<"\n100\nAcDbText\n10\n"<<1000*point.x()<<"\n20\n"<<1000*(point.y()+offset)
              <<"\n30\n0\n40\n"<<1000*size/k<<"\n1\n"<<text<<"\n72\n1\n11\n"<<1000*point.x()
              <<"\n21\n"<<1000*(point.y()+offset)<<"\n31\n0\n100\nAcDbText\n73\n2\n";
            source(id);
        };
        caption({v.xmid,v.ymid+v.height/2+62/k},v.title,20);
        for(auto& l:v.paths){
            if(l.points.size()<2)continue;
            t<<"0\nLWPOLYLINE\n5\n"<<handle()<<"\n100\nAcDbEntity\n8\n"<<l.layer<<"\n";
            if(l.pen==Qt::DotLine||l.pen==Qt::DashDotLine)
                t<<"6\n"<<(l.pen==Qt::DotLine?"GA_DOT":"GA_CENTER")<<"\n48\n"<<scale<<"\n";
            t<<"100\nAcDbPolyline\n90\n"<<l.points.size()<<"\n70\n"<<(l.closed?1:0)<<"\n";
            for(auto pt:l.points)t<<"10\n"<<1000*pt.x()<<"\n20\n"<<1000*(pt.y()+offset)<<"\n";
            source(l.source);
        }
        for(auto& c:v.text)caption(c.point,c.label,c.size*.75,c.layer,c.source);
        offset-=v.height+std::abs(v.ymid)+std::max(design->radius*2,design->top-design->bottom)+160/k;
    }
    t<<"0\nENDSEC\n0\nEOF\n";t.flush();return t.status()==QTextStream::Ok&&out.commit();
}
}
