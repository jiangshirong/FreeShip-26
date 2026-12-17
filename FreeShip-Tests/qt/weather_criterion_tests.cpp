// SPDX-License-Identifier: GPL-2.0-or-later
#include "document/legacy_stability.h"
#include <cstring>
#include <iostream>

using namespace fs::document::legacyStability;

int main(){
    const Curve crossesAt42{{-10,0},{0,0},{10,1},{30,2},{54,-1},{60,-2}};
    const Curve crossesAt60{{-10,0},{0,0},{10,1},{30,2},{60,.5}};
    const Curve stopsAt30{{-10,0},{0,0},{10,1},{30,2}};
    int failures=0;
    auto check=[&](const char* name,bool ok){
        std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';
        if(!ok)++failures;
    };
    const auto verify=[&](const char* name,const Curve& curve,
                         std::optional<double> flooding,double end,double restoring,const char* limit){
        const auto result=weatherAreas(curve,-10,5,.5,flooding);
        // Independent triangle/trapezoid sums in metre-degrees.
        constexpr double degToRad=0.017453292519943295;
        constexpr double adverse=6.25;
        check(name,result && std::abs(result->end-end)<1e-12 &&
              std::abs(result->adverse-adverse*degToRad)<1e-12 &&
              std::abs(result->restoring-restoring*degToRad)<1e-12 &&
              std::abs(result->restoring/result->adverse-restoring/adverse)<1e-12 &&
              std::strcmp(result->limit,limit)==0);
    };
    verify("downflooding-first",crossesAt42,35,35,27.1875,"downflooding");
    verify("second-crossing-first",crossesAt42,65,42,30.25,"second_crossing");
    verify("50-degree-cap-first",crossesAt60,65,50,41.25,"angle_cap");
    verify("unknown-downflooding-keeps-known-limit",crossesAt42,{},42,30.25,"second_crossing");
    check("no-extrapolation",!weatherAreas(stopsAt30,-10,5,.5,{}));
    check("downflooding-before-gust-equilibrium",!weatherAreas(crossesAt42,-10,5,.5,4));
    check("upright-downflooding",!weatherAreas(crossesAt42,-10,5,.5,0));
    return failures!=0;
}
