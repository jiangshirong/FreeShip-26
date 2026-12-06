// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/model_snapshot.h"
#include "modeling_length_unit.h"
#include <QFrame>
#include <QPoint>
#include <array>
#include <functional>
#include <memory>
enum class HullProjection;
class QDoubleSpinBox;
class QLineEdit;class QComboBox;class QLabel;class QTimer;class QVariantAnimation;

// An inline view overlay: does not resize the document workspace or create a
// native window. The host owns revision validation and the actual model edit.
class PointCoordinatePopup final:public QFrame {
public:
    explicit PointCoordinatePopup(QWidget* parent);
    void present(fs::EntityId id,fs::Vec3 position,const QString& units,HullProjection projection,const QPoint& anchor,int clearance,bool focusField,bool properties,const QString& name,int type,QList<fs::Layer> layers);
    void presentEntity(bool edge,const QPoint& anchor,QList<fs::Layer> layers,int count,bool crease);
    void follow(fs::Vec3 position,const QPoint& anchor);
    void refreshProperties(const QString& name,int type);
    fs::EntityId pointId()const{return id_;}
    void setEditingEnabled(bool enabled,bool movable,bool typeEditable);
    std::function<void(fs::EntityId,const QString&,int)> onProperties;
    std::function<void(fs::EntityId,fs::Vec3)> onApply;
    std::function<void(bool redo)> onHistory;
    std::function<void()> onClose;
    std::shared_ptr<const fs::ModelSnapshot> editBase;
    bool undoQueued=false;
protected:
    bool eventFilter(QObject*,QEvent*)override;
private:
    enum class Page { Coordinates, PointProperties, EntityProperties };
    std::array<QWidget*,3> pages_{};
    Page page_=Page::Coordinates;
    QLineEdit* name_;QComboBox* type_;QLabel* heading_;QLabel *pointLayers_,*entityLayers_,*countTitle_,*countIcon_,*countValue_,*creaseValue_;
    QWidget* pageWidget(Page page)const{return pages_[static_cast<int>(page)];}
    void showPage(Page page);
    void fitContent(bool preserveEditor=true);
    void place(bool preserveEditor=true);
    void updatePlacementEvidence();
    bool hasPendingEdit()const;
    void applyEdit();
    void refreshLayerNames();
    QList<fs::Layer> layers_;
    std::array<QDoubleSpinBox*,3> fields_{};
    std::array<bool,3> changed_{};
    fs::EntityId id_=0;fs::Vec3 original_{};
    ModelingLengthUnit unit_{QStringLiteral("m"),1.};
    int clearance_=12;QPoint anchor_;QTimer* editTimer_;QVariantAnimation* positionMotion_;bool loading_=false;
};
