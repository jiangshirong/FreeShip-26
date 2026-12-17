// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/mold_tooling.h"
#include <QDialog>
#include <memory>

class QDoubleSpinBox;
class QPushButton;
class QTableWidget;
class QTabWidget;
class MoldSupportPreview;
class MoldAssemblyPage;
class StudioMessage;
class MoldPreview;
class WorkshopPage;
class ManufacturingPackagePage;
class QCloseEvent;

class MoldToolingDialog final : public QDialog {
public:
    explicit MoldToolingDialog(QWidget* parent);
    ~MoldToolingDialog() override;
    void setModel(std::shared_ptr<const fs::ModelSnapshot> model, const QString& sourcePath = {});
    void setAvailable(bool available);
    void setPackageSource(const QString& path, const QByteArray& sha, bool saved);
    bool flushWorkshop();
    const fs::mold::Result* result() const { return result_.get(); }
    void reject() override;
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    bool exportTo(const QString& path, bool rough);
    void generate();
    void resetResult();
    void refreshControls();
    void refreshResults();
    void refreshMoldStatus();
    void refreshLanguage();
    void saveMesh(bool rough);
    QWidget* makeSupportPage();
    void loadSupportStations(bool sameDocument);
    double supportPosition() const;
    void refreshSupport();
    void saveSupport();
    std::shared_ptr<const fs::ModelSnapshot> model_;
    std::shared_ptr<const fs::mold::Result> result_;
    std::shared_ptr<const fs::mold::Result> previousResult_;
    std::shared_ptr<std::atomic_bool> task_;
    QTableWidget* layers_ = nullptr;
    QTableWidget* findings_ = nullptr;
    QDoubleSpinBox* tilt_ = nullptr;
    QDoubleSpinBox* azimuth_ = nullptr;
    QDoubleSpinBox* flange_ = nullptr;
    QDoubleSpinBox* minimumDraft_ = nullptr;
    QDoubleSpinBox* clearance_ = nullptr;
    QDoubleSpinBox* thickness_ = nullptr;
    QDoubleSpinBox* stock_ = nullptr;
    QPushButton* generate_ = nullptr;
    QPushButton* export_ = nullptr;
    QPushButton* exportBlank_ = nullptr;
    StudioMessage* status_ = nullptr;
    MoldPreview* preview_ = nullptr;
    QTabWidget* previews_ = nullptr;
    QTableWidget* stations_ = nullptr;
    QDoubleSpinBox* supportX_ = nullptr;
    QDoubleSpinBox* supportBase_ = nullptr;
    QPushButton* exportSupport_ = nullptr;
    QPushButton* addSupport_ = nullptr;
    MoldSupportPreview* supportPreview_ = nullptr;
    MoldAssemblyPage* assembly_ = nullptr;
    WorkshopPage* workshop_ = nullptr;
    ManufacturingPackagePage* package_ = nullptr;
    fs::mold::Support support_;
    bool supportInitialized_ = false;
    bool available_ = false;
};
