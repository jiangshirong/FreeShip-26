// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
class ModelSession;
class QWidget;
void syncGeneralDesign(QWidget* parent,ModelSession& session,bool open=false);
void syncConstructionFrames(QWidget* owner,ModelSession& session);
