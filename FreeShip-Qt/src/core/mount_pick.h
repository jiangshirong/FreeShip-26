// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model_snapshot.h"
#include <array>

namespace fs::mount {
enum class Pick {None, Origin, AxisX, PlaneXY, Target};
enum class Feature {Vertex, Midpoint, Face, Axis};
struct Hit {
    Vec3 point;                 // equipment-local or vessel coordinates, metres
    Vec3 normal{};              // face normal or edge tangent, in the point's frame
};
struct Probe {
    QString id;
    Pick pick=Pick::None;
    Feature feature=Feature::Vertex;
    Vec3 origin{},destination{};
    std::array<Vec3,3> axes{};
    std::optional<std::array<Vec3,8>> reserved;
    QJsonObject preview{};
};
}
