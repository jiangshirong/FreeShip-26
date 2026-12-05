// SPDX-License-Identifier: GPL-2.0-or-later
// GF layout follows FREE!ship Plus File_ExportGHS; common native sections.
#include "ghs_export.h"
#include "hull_sections.h"
#include <QTextStream>
#include <cmath>
namespace fs::ghs {
namespace {
QString n(double v){if(!std::isfinite(v))throw std::runtime_error("Invalid GHS value");return QString::number(v==0?0:v,'g',17);}
}
std::vector<std::array<double,2>> sampleSection(const native_geometry::SectionCurve& c,double tolerance){return hull::sampleSection(c,tolerance);}
Result build(const native_geometry::DocumentInput& input,const ModelSnapshot& model,
             const QString& units,bool closeDeck){
    const bool offsets=units=="mm";
    if(!offsets&&units!="m"&&units!="ft")throw std::runtime_error("不支持的长度单位。");
    auto sections=hull::build(input,model,closeDeck);
    // GF always stores feet. P selects the initial display units in GHS.
    const double scale=offsets?sections.metersPerUnit*1000.:sections.metersPerUnit/.3048;
    QByteArray data;
    QTextStream stream(&data);
    stream.setEncoding(QStringConverter::Latin1);
    const auto& stations=sections.stations;
    if(offsets){
        stream<<"station_x_mm,half_breadth_mm,z_mm\r\n";
        for(auto it=stations.rbegin();it!=stations.rend();++it){
            const auto x=n(-it->x*scale);
            for(const auto& point:it->points)
                stream<<x<<','<<n(point.y*scale)<<','<<n(point.z*scale)<<"\r\n";
        }
    }else{
        auto title=model.name.toLatin1();
        for(char& c:title)if(uchar(c)<32||uchar(c)>126)c='?';
        if(title.isEmpty())title="FreeShip 26 hull";
        stream<<title.left(58)<<"\r\nL:"<<n(model.length*scale)<<"\r\nW:"<<n(model.beam*scale)
              <<"\r\nOL:FreeShip X=0\r\nOT:Centerplane\r\nOV:FreeShip Z=0\r\nP:"
              <<(units=="m"?'M':'F')<<"\r\n";
        stream<<"\\Generated with FreeShip 26\r\n\\Existing stations; symmetric hydrostatics layers only\r\n"
                "\\L=-X; T=abs(Y); V=Z; original origin preserved\r\n*\r\nHULL\r\n"<<stations.size()<<"\r\n";
        for(auto it=stations.rbegin();it!=stations.rend();++it){
            stream<<n(-it->x*scale)<<','<<it->points.size()<<"\r\n";
            for(const auto& point:it->points)
                stream<<n(point.y*scale)<<','<<n(point.z*scale)<<"\r\n";
        }
        stream<<"0,0,0\r\n**\r\nHULL.C\r\n0\r\n1.0\r\n0,0,0\r\nHULL\r\n"
                "***\r\nHULL\r\nWATER\r\n1\r\n"<<n(sections.density)<<"\r\n0,0,0\r\n1\r\nHULL.C\r\n****\r\n";
    }
    stream.flush();
    sections.diagnostics["units"]=offsets?"mm":"ft";
    if(!offsets)sections.diagnostics["preferred_units"]=units;
    return {data,sections.diagnostics};
}
}
