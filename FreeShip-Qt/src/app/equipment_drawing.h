// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/model_snapshot.h"
class QDialog;
class QWidget;
QDialog* openEquipmentDrawing(QWidget* owner,std::shared_ptr<const fs::ModelSnapshot> model);
