// GPL-2.0-or-later. Current Plus ModelTools / Geometry_AddCylinder semantics.
#pragma once
#include "fbm_codec.h"
#include <array>
namespace fs::document {
struct ConstructionGrid {
    int columns=0, rows=0;
    bool closedStart=false, closedEnd=false, cylinder=false;
    // Column-major creation order, matching the original model and stable IDs.
    std::vector<FbmPosition> points;
};
ConstructionGrid constructionGrid(const QJsonObject& request);

struct AppendageGeometry {
    bool rudder=false;
    std::vector<FbmPosition> points;
    std::vector<std::vector<int>> faces;
    std::vector<std::array<int,2>> creases;
};
AppendageGeometry appendageGeometry(const QJsonObject& request);
}
