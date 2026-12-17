// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model_snapshot.h"
#include <atomic>
#include <stdexcept>
#include <QMap>

namespace fs::clearance {
inline constexpr const char* sides[]{"xmin","xmax","ymin","ymax","zmin","zmax"};
enum class Kind {Overlap, Crossing, Blocked, Touch, Gap, Degenerate, Polygon, Reserve, Mesh};
struct Contact {
    QVector<std::array<Vec3,3>> patches;
    QVector<std::array<Vec3,2>> segments;
    bool truncated=false;
};
struct Finding {
    Kind kind;
    QString device,other; // other is empty for a surface
    EntityId layer=0;
    int side=-1;
    double metres=0;
    Vec3 a,b;
    std::optional<std::array<Vec3,8>> reserved;
    Contact contact;
};
struct GeometryError final : std::invalid_argument {
    Finding location;
    explicit GeometryError(Finding row):std::invalid_argument("equipment geometry"),location(std::move(row)){}
};
// Drawing and interference use the same transformed triangles, including
// mirrored parts, the open faces of imported sheets and local service boxes.
struct Geometry {
    QVector<std::array<Vec3,3>> solid;
    QVector<std::array<Vec3,8>> spaces;
};
QMap<QString,Geometry> drawingGeometry(const ModelSnapshot& model,const std::atomic_bool& stop,QStringList* issues=nullptr);

struct Report {
    QVector<Finding> rows;
    int devices=0,spaces=0,openMeshes=0;
    bool noSurface=false;
};
// Checks installed geometry in metres. Visibility and display-side switches
// have no effect on the physical extent. Never return a partial pass.
Report check(const ModelSnapshot& model,double minimum,const std::atomic_bool& cancelled);
}
