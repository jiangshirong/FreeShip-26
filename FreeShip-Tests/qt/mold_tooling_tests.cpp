// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/mold_tooling.h"
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using fs::Vec3;
using fs::mold::Error;
void require(bool ok, const char* name) {
    if (!ok) throw std::runtime_error(name);
    std::cout << name << '\n';
}

fs::ModelSnapshot tub(double rim, double scale = 1) {
    fs::ModelSnapshot model;
    model.units = scale == 1 ? "metric" : "imperial";
    fs::Layer layer;
    layer.id = 42;
    layer.symmetric = false;
    model.layers.append(layer);
    const std::array<Vec3,8> points{{{-.6,-.6,0},{.6,-.6,0},{.6,.6,0},{-.6,.6,0},
                                    {-rim,-rim,1},{rim,-rim,1},{rim,rim,1},{-rim,rim,1}}};
    auto face = [&](int a,int b,int c) {
        auto convert = [scale](Vec3 p) { return Vec3{p.x*scale,p.y*scale,p.z*scale}; };
        model.triangles.append(fs::HullTriangle{42,{convert(points[a]),convert(points[b]),convert(points[c])}});
    };
    face(0,2,1);
    face(0,3,2);
    for (int i=0;i<4;++i) {
        const int next=(i+1)%4;
        face(i,next,next+4);
        face(i,next+4,i+4);
    }
    return model;
}
}

int main() {
    try {
        std::atomic_bool canceled{false};
        fs::mold::Parameters parameters;
        parameters.layers.insert(42);
        const auto model = tub(1.0);
        const auto normal = fs::mold::build(model,parameters,canceled);
        require(normal.error == Error::None && normal.shellFaces == 10 && normal.rim.size() == 4 &&
                normal.flange.size() == 4 && normal.faces.size() == 18,"square-rim-and-contiguous-flange");
        require(normal.lowDraft == 0 && normal.reverseDraft == 0 && normal.interference == 0 &&
                std::abs(normal.minimumDraft-std::atan(.4)*180/std::acos(-1.)) < 1e-8,"positive-draft-and-shared-boundaries");
        for (const int f : normal.flange) {
            const auto p = normal.vertices[f];
            if (std::abs(std::abs(p.x)-1.05)>1e-10 || std::abs(std::abs(p.y)-1.05)>1e-10 || p.z!=1)
                throw std::runtime_error("projected-flange-width");
        }
        require(true,"projected-flange-width");
        parameters.tilt=180;
        const auto down = fs::mold::build(model,parameters,canceled);
        require(down.error == Error::None && down.reverseDraft == 10 && down.interference == 0,"reversed-lift");
        parameters.tilt=0;
        parameters.flange=0;
        const auto undercut = fs::mold::build(tub(.4),parameters,canceled);
        require(undercut.error == Error::None && undercut.reverseDraft == 8 && undercut.interference == 10 &&
                undercut.flange.isEmpty(),"undercut-interior-overlap");
        const auto vertical = fs::mold::build(tub(.6),parameters,canceled);
        require(vertical.error == Error::None && vertical.lowDraft == 8 && vertical.interference == 0,"grazing-draft");
        auto opposite = model;
        for (auto& t : opposite.triangles) std::swap(t.vertices[0],t.vertices[1]);
        const auto flipped = fs::mold::build(opposite,parameters,canceled);
        require(flipped.error == Error::None && std::abs(flipped.minimumDraft-normal.minimumDraft)<1e-8,"winding-invariance");
        const auto imperial = fs::mold::build(tub(1,1/.3048),parameters,canceled);
        require(imperial.error == Error::None && std::abs(imperial.vertices[0].x-normal.vertices[0].x)<1e-8 &&
                std::abs(imperial.minimumDraft-normal.minimumDraft)<1e-8,"imperial-conversion");
        opposite.triangles.removeFirst();
        opposite.triangles.append(model.triangles.first());
        require(fs::mold::build(opposite,parameters,canceled).error == Error::IrregularShell,"bad-winding-rejected");
        auto closed = model;
        closed.triangles.append(fs::HullTriangle{42,{{{-1,-1,1},{1,1,1},{-1,1,1}}}});
        closed.triangles.append(fs::HullTriangle{42,{{{-1,-1,1},{1,-1,1},{1,1,1}}}});
        require(fs::mold::build(closed,parameters,canceled).error == Error::NoSingleRim,"closed-shell-has-no-trim-line");
        parameters.flange=.05;
        parameters.clearance=.001;
        parameters.thickness=.006;
        parameters.stock=.0015;
        const auto body = fs::mold::build(model,parameters,canceled);
        require(body.error == Error::None && body.back.size()==body.vertices.size() &&
                body.rough.size()==body.vertices.size(),"finished-body-and-blank-keep-matching-topology");
        auto distance = [](Vec3 a,Vec3 b) { return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z); };
        bool offsetsMatch = true;
        for (qsizetype i=0;i<body.vertices.size();++i) {
            offsetsMatch &= std::abs(distance(body.vertices[i],normal.vertices[i])-.001)<1e-10;
            const auto& front = body.vertices[i];
            const auto& back = body.back[i];
            offsetsMatch &= std::hypot(front.x-back.x,front.y-back.y)<1e-10 && std::abs(front.z-back.z-.006)<1e-10;
            offsetsMatch &= std::abs(distance(body.vertices[i],body.rough[i])-.0015)<1e-10;
        }
        require(offsetsMatch && body.vertices[0].z < normal.vertices[0].z && body.back[0].z < body.vertices[0].z &&
                body.rough[0].z > body.vertices[0].z,"clearance-thickness-and-stock-offsets-have-correct-signs");
        const auto support=fs::mold::cutSupport(body,.1,-.1);
        require(support.error==fs::mold::SupportError::None && support.outline.isClosed() &&
                support.outline.size()==support.contactPoints+3 &&
                std::abs(support.outline.boundingRect().top()+100)<1e-8,"support-closed-at-base");
        require(fs::mold::cutSupport(body,20,-.1).error==fs::mold::SupportError::NoCut,"support-outside-mold");
        require(fs::mold::cutSupport(body,.1,2).error==fs::mold::SupportError::BaseTooHigh,"support-base-intersects-mold");
        using fs::mold::AssemblyError;
        fs::mold::AssemblyParameters frame;
        frame.stations = {300,-300};
        frame.baseZ = -30;
        const auto assembly = fs::mold::buildAssembly(body,frame,canceled);
        require(assembly.error==AssemblyError::None && assembly.supports.size()==2 &&
                assembly.supports[0].x==-300 && assembly.supports[1].x==300 &&
                assembly.startX==-309 && assembly.endX==309 &&
                assembly.supports[1].cut.outline.boundingRect().top()==-30,"assembly-orders-and-centers-supports");
        frame.stations = {300,310};
        require(fs::mold::buildAssembly(body,frame,canceled).error==AssemblyError::OverlappingSupports,
                "assembly-rejects-overlapping-supports");
        frame.stations = {300,-300};
        frame.railSpacing = 3000;
        require(fs::mold::buildAssembly(body,frame,canceled).error==AssemblyError::UnseatedRail,
                "assembly-rejects-rail-beyond-support");
        frame.railSpacing = 300;
        auto dippedBack = body;
        const int next = int(dippedBack.back.size());
        // Only the rail between the stations reaches this low patch.
        dippedBack.back.append({-.12,.1,-.04});
        dippedBack.back.append({ .12,.1,-.04});
        dippedBack.back.append({0,.2,-.04});
        dippedBack.faces.append(fs::mold::Face{{next,next+1,next+2}});
        require(fs::mold::buildAssembly(dippedBack,frame,canceled).error==AssemblyError::RailInterference,
                "assembly-detects-interference-between-stations");
        fs::mold::Result steppedBack;
        const std::array<double,7> x{-1,-.009,-.005,0,.005,.009,1};
        const std::array<double,7> z{.099,.099,.103,.100,.098,.101,.101};
        for(size_t i=0;i<x.size();++i){
            const int vertex=int(steppedBack.back.size());
            steppedBack.back.append({x[i],-.5,z[i]});
            steppedBack.back.append({x[i], .5,z[i]});
            if(i){
                steppedBack.faces.append(fs::mold::Face{{vertex-2,vertex,vertex+1}});
                steppedBack.faces.append(fs::mold::Face{{vertex-2,vertex+1,vertex-1}});
            }
        }
        frame.stations={0,300};
        const auto fits=fs::mold::buildAssembly(steppedBack,frame,canceled);
        require(fits.error==AssemblyError::None,"assembly-plate-fit-fixture-is-valid");
        const auto& smallX=fits.supports[0].fit[0];
        const auto& largeX=fits.supports[0].fit[1];
        require(std::abs(smallX.interference.z+1)<1e-8 && std::abs(smallX.gap.z-3)<1e-8 &&
                std::abs(largeX.interference.z+2)<1e-8 && std::abs(largeX.gap.z-1)<1e-8,
                "assembly-fit-finds-both-signs-in-each-half");
        require(std::abs(smallX.gap.x+5)<1e-8 && std::abs(largeX.interference.x-5)<1e-8 &&
                std::abs(smallX.faceDeviation.first().y()+1)<1e-8 &&
                std::abs(largeX.faceDeviation.first().y()-1)<1e-8,
                "assembly-fit-finds-peaks-between-center-and-outer-face");
        require(!smallX.limitedCoverage && !largeX.limitedCoverage && fits.supports[1].fit[0].gap.z==0,
                "assembly-fit-flat-coverage");
        parameters.tilt=180;
        parameters.flange=0;
        parameters.clearance=0;
        parameters.stock=0;
        require(fs::mold::build(model,parameters,canceled).error == Error::InvalidBodyDirection,
                "axial-body-rejects-reverse-pull");
        parameters.tilt=0;
        parameters.stock=.0015;
        parameters.thickness=0;
        require(fs::mold::build(model,parameters,canceled).error == Error::InvalidStock,"stock-requires-thickness");
        parameters.stock=0;
        // The large outward offset folds the flange against the adjoining cavity edge.
        parameters.flange=.05;
        parameters.clearance=10;
        require(fs::mold::build(model,parameters,canceled).error == Error::InvalidOffset,"folded-offset-rejected");
        parameters.clearance=0;
        canceled = true;
        require(fs::mold::build(model,parameters,canceled).error == Error::Canceled,"canceled-build");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
