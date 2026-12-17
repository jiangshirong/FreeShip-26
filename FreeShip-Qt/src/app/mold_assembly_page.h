// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/mold_tooling.h"
#include <QWidget>

class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTimer;
class RowActionsTable;
class StudioMessage;
class MoldAssemblyView;
class MoldSupportFitView;
class MoldJointView;

class MoldAssemblyPage final : public QWidget {
public:
    MoldAssemblyPage(QDoubleSpinBox* sharedBase, StudioMessage* message, QWidget* parent);
    ~MoldAssemblyPage() override;
    void setSource(std::shared_ptr<const fs::mold::Result> source, const QString& modelName, quint64 revision);
    void setStations(const QList<double>& stations, bool sameDocument);
    void includeStation(double x);
    void setActive(bool active);
    void refreshLanguage();
private:
    void updateStations();
    void schedule();
    void calculate();
    void showResult();
    void refreshFit();
    QWidget* makeJointPage();
    void refreshJoints();
    void refreshJointSelection();
    void refreshJointInputs();
    void addJointHole();
    void refreshJointHoleButtons();
    void refreshDrawingButton();
    void saveDrawing();
    QWidget* makeMaterialsPage();
    void addConnector();
    void refreshConnectorButtons();
    void refreshMaterials();
    void refreshConnectorQuantities();
    void saveMaterials();

    QDoubleSpinBox* base_ = nullptr;
    QDoubleSpinBox* thickness_ = nullptr;
    QDoubleSpinBox* spacing_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QDoubleSpinBox* depth_ = nullptr;
    QTableWidget* stations_ = nullptr;
    MoldAssemblyView* view_ = nullptr;
    QTabWidget* resultTabs_ = nullptr;
    QTableWidget* fitTable_ = nullptr;
    MoldSupportFitView* fitView_ = nullptr;
    QWidget* jointPage_ = nullptr;
    QTableWidget* jointTable_ = nullptr;
    MoldJointView* jointView_ = nullptr;
    QLineEdit* jointMethod_ = nullptr;
    RowActionsTable* jointHoles_ = nullptr;
    QLabel* jointNotice_ = nullptr;
    bool jointHolesValid_ = true;
    QTableWidget* parts_ = nullptr;
    RowActionsTable* connectors_ = nullptr;
    QLabel* joints_ = nullptr;
    QPushButton* export_ = nullptr;
    QPushButton* exportMaterials_ = nullptr;
    QTimer* debounce_ = nullptr;
    StudioMessage* message_ = nullptr;
    QString modelName_;
    quint64 revision_ = 0;
    QList<double> originalStations_;
    QList<double> customStations_;
    std::shared_ptr<const fs::mold::Result> source_;
    std::shared_ptr<const fs::mold::Assembly> result_;
    std::shared_ptr<std::atomic_bool> task_;
    bool active_ = false;
};
