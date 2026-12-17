// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/model_snapshot.h"
#include <QJsonObject>
#include <QSet>
#include <functional>

namespace fs::document {
QJsonObject writeCfdGeometry(const ModelSnapshot& model, const QSet<EntityId>& layerIds,
                             const QString& directory, const QString& snapshotSha256,
                             double yawDegrees = 0);
// Each preview contains the facets encoded so far, without the STL header.
QJsonObject writeCfdGeometry(const ModelSnapshot& model, const QSet<EntityId>& layerIds,
                             const QString& directory, const QString& snapshotSha256, double yawDegrees,
                             const std::function<void(const QByteArray&, bool complete)>& surfacePreview,
                             double draftMetres, bool submerged, bool moving, double waveHeight);
}
