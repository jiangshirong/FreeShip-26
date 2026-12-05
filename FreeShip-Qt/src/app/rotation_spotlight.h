// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <functional>

class QWidget;

enum class RotationSpotlightTarget { Perspective, Plate };

QWidget* showRotationSpotlight(QWidget* owner, QWidget* target, RotationSpotlightTarget kind,
                               std::function<void()> skip);
bool rotationSpotlightActive(const QWidget* guide);
void finishRotationSpotlight(QWidget* guide);
