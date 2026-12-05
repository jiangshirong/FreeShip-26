// SPDX-License-Identifier: GPL-2.0-or-later
// Historical FreeShip Plus checks from FreeCrosscurvesDlg.pas (Timoshenko V.F.).
// Coefficient tables and rule thresholds are legacy values. Bracket curve
// intersections and integrate the actual sampled curve, without extrapolation.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <vector>

namespace fs::document::legacyStability {

inline constexpr std::array fields{"legacy_rule","legacy_region","legacy_bilge_keel_area",
    "legacy_skeg_area","legacy_wind_area","legacy_wind_height","legacy_gm_reduction","legacy_deck_angle",
    "legacy_downflooding_angle"};
inline constexpr std::array rules{"仅 GZ","俄罗斯船级社 2010","俄罗斯船级社 1996","GIMS","乌克兰船级社 2005"};
inline constexpr std::array regions{"无限航区","R1","R2","R2-RSN","R3","R3-RSN"};
inline constexpr std::array requiredAngles{0.,1.,30.,40.,50.,60.};
inline constexpr bool usesWeatherAreas(int rule){return rule==1||rule==4;}
constexpr double radiansPerDegree=3.14159265358979323846/180.;

using Point=std::pair<double,double>;
using Curve=std::vector<Point>;

struct Condition {
    int rule=0;
    int region=0;
    double length=0,beam=0,draft=0,density=0,displacement=0,kg=0;
    double bilgeKeel=0,skeg=0,windArea=0,windHeight=0,gmReduction=0,deckAngle=90;
    std::optional<double> downfloodingAngle;
    bool symmetric=false;
};

template<size_t N>
double coefficient(const std::array<double,N>& xs,const std::array<double,N>& ys,double x){
    if(x<=xs.front())return ys.front();
    if(x>=xs.back())return ys.back();
    const auto right=size_t(std::lower_bound(xs.begin(),xs.end(),x)-xs.begin());
    const auto quadratic=[&](size_t first){
        const double a=xs[first],b=xs[first+1],c=xs[first+2];
        return ys[first]*(x-b)*(x-c)/((a-b)*(a-c))+
            ys[first+1]*(x-a)*(x-c)/((b-a)*(b-c))+
            ys[first+2]*(x-a)*(x-b)/((c-a)*(c-b));
    };
    if(right==1)return quadratic(0);
    if(right==N-1)return quadratic(N-3);
    return (quadratic(right-2)+quadratic(right-1))/2;
}

inline std::optional<double> armAt(const Curve& curve,double angle){
    const auto it=std::lower_bound(curve.begin(),curve.end(),angle,
        [](const Point& point,double key){return point.first<key;});
    if(it==curve.end())return {};
    if(it->first==angle)return it->second;
    if(it==curve.begin())return {};
    const auto [a,ga]=*std::prev(it);
    const auto [b,gb]=*it;
    return ga+(gb-ga)*(angle-a)/(b-a);
}

inline std::optional<double> area(const Curve& curve,double start,double end,double offset=0){
    const auto first=armAt(curve,start),last=armAt(curve,end);
    if(!first||!last||end<=start)return {};
    double accum=0,a=start,ga=*first-offset;
    for(const auto& [b,g]:curve){
        if(b<=start)continue;
        if(b>=end)break;
        const double gb=g-offset;
        accum+=(b-a)*(ga+gb)/2;
        a=b;ga=gb;
    }
    return (accum+(end-a)*(ga+*last-offset)/2)*radiansPerDegree;
}

inline std::optional<double> risingCrossing(const Curve& curve,double offset){
    for(size_t i=1;i<curve.size();++i){
        const auto [a,ga]=curve[i-1];
        const auto [b,gb]=curve[i];
        if(a>=0&&ga<=offset&&gb>offset)return a+(b-a)*(offset-ga)/(gb-ga);
    }
    return {};
}

struct WeatherAreas {
    double end;
    double adverse;
    double restoring;
    const char* limit;
};

inline std::optional<WeatherAreas> weatherAreas(const Curve& curve,double start,double firstCrossing,
                                                double gustArm,std::optional<double> downflooding){
    // RS Part IV, 2.1.2.1.4: earliest of 50°, downflooding and the second gust crossing.
    double end=50;
    const char* limit="angle_cap";
    if(downflooding&&*downflooding<=end){end=*downflooding;limit="downflooding";}
    for(size_t i=1;i<curve.size();++i){
        const auto [a,ga]=curve[i-1];
        const auto [b,gb]=curve[i];
        if(a>=end)break;
        if(b<=firstCrossing||ga<=gustArm||gb>gustArm)continue;
        const double crossing=a+(b-a)*(ga-gustArm)/(ga-gb);
        if(crossing<end){end=crossing;limit="second_crossing";}
        break;
    }
    const auto adverse=area(curve,start,firstCrossing,gustArm);
    const auto restoring=area(curve,firstCrossing,end,gustArm);
    if(!adverse||!restoring||*adverse>=0||*restoring<=0)return {};
    return WeatherAreas{end,-*adverse,*restoring,limit};
}

inline std::optional<Point> dynamicLimit(const Curve& curve,double start){
    // Slope of the tangent drawn from the initial heel on the integrated GZ curve.
    for(size_t i=1;i<curve.size();++i){
        const double a=curve[i-1].first,b=curve[i].first;
        if(a<=0)continue;
        const auto derivative=[&](double angle){
            return *armAt(curve,angle)-*area(curve,start,angle)/((angle-start)*radiansPerDegree);
        };
        if(derivative(a)<=0||derivative(b)>0)continue;
        double lo=a,hi=b;
        for(int iteration=0;iteration<36;++iteration){
            const double mid=(lo+hi)/2;
            if(derivative(mid)>0)lo=mid;else hi=mid;
        }
        return Point{hi,*armAt(curve,hi)};
    }
    return {};
}

inline QJsonObject evaluate(const Condition& data,const Curve& positive){
    QJsonObject out{{"bilge_keel_area",data.bilgeKeel},{"skeg_area",data.skeg},{"wind_area",data.windArea},
        {"wind_height",data.windHeight},{"gm_reduction",data.gmReduction},{"deck_angle",data.deckAngle},
        {"minimum_max_gz",std::clamp(.41-.002*data.length,.20,.25)},
        {"minimum_peak_angle",data.rule==3?25:30},{"minimum_vanishing_angle",60}};
    const auto unavailable=[&](const char* reason){
        out["status"]="unavailable";out["message"]=QString::fromUtf8(reason);return out;
    };
    const auto upright=armAt(positive,0),near=armAt(positive,1);
    if(!upright||!near)return unavailable("缺少正浮或 1° 的有效 GZ。");
    const double gm=(*near-*upright)/radiansPerDegree;
    const double corrected=gm-(data.rule==2?0:data.gmReduction);
    out["initial_gm"]=gm;out["corrected_gm"]=corrected;
    if(data.rule==1){
        out["minimum_corrected_gm"]=.15;
        out["minimum_area_0_30"]=.055;
        out["minimum_area_0_40"]=.090;
        out["minimum_area_30_40"]=.030;
    }else if(data.rule==3){
        out["minimum_corrected_gm"]=.5;
    }
    if(data.rule!=3)out["minimum_weather_k"]=1;
    if(!data.symmetric)return unavailable("旧版衡准要求左右对称且重心位于中纵剖面。");
    if(!(data.windArea>0&&data.windHeight>=0&&data.draft>0&&data.displacement>0))
        return unavailable("请填写有效的受风面积、形心高度和吃水。");
    const double lever=data.windHeight+data.draft/2;
    out["wind_lever"]=data.rule==2?data.windHeight:lever;
    if(data.rule==3){
        const auto gz=armAt(positive,30);
        if(!gz||*gz<=0)return unavailable("30° 时没有正的有效 GZ。");
        const double speed=119*.6666*std::sqrt(*gz*data.displacement/((data.windHeight+data.draft/4)*data.windArea));
        out["gz_30"]=*gz;
        out["moment_30"]=*gz*data.displacement*9.81;
        out["permissible_wind_speed"]=speed;
        out["navigation_category"]=speed>=10?1:speed>=8.5?2:speed>=6?3:speed>=4?4:speed>=2?5:0;
        out["status"]="ok";
        return out;
    }
    if(!(gm>0&&corrected>0&&data.length>0&&data.beam>0&&data.density>0))
        return unavailable("初稳性高度、修正初稳性高度和主尺度须大于零。");
    const int zone=std::min(data.region,2);
    const double widthDraft=data.beam/data.draft;
    const double cb=data.displacement/(data.length*data.beam*data.draft*data.density);
    const double keelRatio=100*(data.skeg+data.bilgeKeel)/(data.length*data.beam);
    Curve curve;
    curve.reserve(2*positive.size()-1);
    for(auto it=positive.rbegin();it!=positive.rend();++it)
        if(it->first>0)curve.emplace_back(-it->first,-it->second);
    curve.insert(curve.end(),positive.begin(),positive.end());
    if(data.rule==2){
        const double x=std::sqrt(gm)/data.beam;
        const double y=zone==0?
            x<.04?24:x>=.13?36:((((((2750661700*x-1695316700)*x+426303140)*x-56031151)*x+
                4075919.4)*x-158879.9324273)*x+3048.0653733)*x+1.6925274:
            x<.04?16:x>=.13?32:((((((3024016600*x-1928761900)*x+504136380)*x-69096902)*x+
                5245882.6)*x-212994.0998629)*x+4239.7519862)*x-16.0136265;
        const double x1=widthDraft<2.4?1:widthDraft>=3.5?.8:-.177972*widthDraft+1.4275175;
        const double x2=cb<.45?.75:cb>=.7?1:(((((-4000.0023077*cb+13235.9054069)*cb-
            17928.2164944)*cb+12690.0260448)*cb-4935.7699682)*cb+997.7592868)*cb-80.9816374;
        const double a=keelRatio;
        const double k=a>=4?.7:((((((.00040336134*a-.0061699)*a+.0337255)*a-.0745802)*a+
            .0493198)*a-.0132194)*a-.0042672)*a+1.0004237;
        const double z=std::min(data.windHeight,7.);
        const double pressure=(((((.020227*z-.6353735)*z+7.3179725)*z-37.7133427)*z+
            72.6167952)*z+109.7547598)*z+554.0769231;
        const double wind=pressure*data.windHeight*data.windArea/1000*
            std::array{1.,.567,.275}[size_t(zone)];
        const double roll=y*x1*x2*k;
        out["roll_amplitude"]=roll;
        out["wind_moment"]=wind;
        if(!(wind>0)||!armAt(curve,-roll))
            return unavailable("GZ 曲线范围不足或风倾力矩为零。");
        const auto limit=dynamicLimit(curve,-roll);
        if(!limit)return unavailable("有效 GZ 曲线内未找到动态倾侧极限。");
        const double restoring=limit->second*data.displacement*9.81;
        out["dynamic_heel"]=limit->first;
        out["dynamic_moment"]=restoring;
        out["weather_k"]=restoring/wind;
        out["status"]="ok";
        return out;
    }

    const auto t=std::array{5.,6.,7.,8.,10.,12.,14.,16.,18.,20.};
    const auto s0=std::array{.1,.1,.098,.093,.079,.065,.053,.044,.038,.035};
    const auto s1=std::array{.1,.093,.083,.073,.053,.040,.035,.035,.035,.035};
    const double period=2*(.373+.023*widthDraft-.043*data.length/100)*data.beam/std::sqrt(corrected);
    const double wave=coefficient(t,zone==0?s0:s1,period);
    const double x1=coefficient(std::array{2.4,2.6,2.8,3.,3.2,3.4,3.5,3.6,4.,4.5,5.,5.5,6.,6.5},
        std::array{1.,.96,.93,.9,.86,.82,.8,.79,.78,.76,.72,.68,.64,.62},widthDraft);
    const double x2=coefficient(std::array{.45,.5,.55,.6,.65,.7},std::array{.75,.83,.89,.95,.97,1.},cb);
    const double k=coefficient(std::array{0.,1.,1.5,2.,2.5,3.,3.5,4.},
        std::array{1.,.98,.95,.88,.79,.74,.72,.7},keelRatio);
    const double r=std::min(1.,.73+.6*(data.kg-data.draft)/data.draft);
    if(!(r>0&&period>0&&wave>0))return unavailable("该工况超出旧版横摇模型的适用范围。");
    const double roll=std::round(109*k*x1*x2*std::sqrt(r*wave));
    const double wind=504*lever*data.windArea/1000*std::array{1.,.7,.5}[size_t(zone)];
    const double windArm=wind/(data.displacement*9.81);
    if(data.downfloodingAngle)out["downflooding_angle"]=*data.downfloodingAngle;
    out["wind_moment"]=wind;
    out["roll_amplitude"]=roll;
    const auto steady=risingCrossing(positive,windArm),gust=risingCrossing(positive,1.5*windArm);
    if(!steady||!gust)return unavailable("有效 GZ 曲线内未找到稳态风或阵风的平衡角。");
    out["steady_wind_heel"]=*steady;
    out["steady_wind_heel_limit"]=std::min(16.,.8*data.deckAngle);
    const double start=*steady-roll;
    if(roll-*steady<=2||!armAt(curve,start))return unavailable("有效 GZ 曲线不足以计算横摇后的风倾衡准。");
    if(data.downfloodingAngle&&*data.downfloodingAngle<=*gust)
        return unavailable("进水角早于或等于阵风平衡角，没有可积分的复原区间。");
    const auto areas=weatherAreas(curve,start,*gust,1.5*windArm,data.downfloodingAngle);
    if(!areas)return unavailable("有效 GZ 曲线未覆盖气象衡准积分区间。");
    out["weather_end_angle"]=areas->end;
    out["weather_end_reason"]=areas->limit;
    out["adverse_area"]=areas->adverse;
    out["restoring_area"]=areas->restoring;
    out["weather_k"]=areas->restoring/areas->adverse;
    out["status"]="provisional";
    out["weather_basis"]="RS 2016 §2.1.2.1.4";
    out["message"]=QString::fromUtf8(data.downfloodingAngle
        ?"积分终点参照俄船级社 2016 公开条文。所选历史版次仍待核对。"
        :"进水角未核实。按进水不早于所列终点试算，所选历史版次仍待核对。");
    return out;
}
}
