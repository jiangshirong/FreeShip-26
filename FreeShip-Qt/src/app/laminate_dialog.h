// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDialog>
#include <QHash>
#include <QJsonObject>
#include <QRectF>
#include <functional>
#include <memory>

class QComboBox;
class QDoubleSpinBox;
class LaminateRegionView;
class QLabel;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QStackedWidget;
class StudioMessage;
namespace fs {class ModelSnapshot; struct Layer;}

class LaminateDialog final : public QDialog {
public:
    explicit LaminateDialog(QWidget* parent);
    void setModel(std::shared_ptr<const fs::ModelSnapshot> model);
    void setAvailable(bool available);
    std::function<bool(const fs::ModelSnapshot&,const QJsonObject&)> onApply;

private:
    void loadSavedPlan();
    void addPly();
    void removePly();
    void appendPly(const QJsonObject& ply);
    QJsonObject draftPlan() const;
    void refreshLanguage();
    void refreshResults();
    void applyPlan();
    void exportWorkbook();
    void exportDrawings();
    void loadRegion();
    void refreshRegionControls();
    void refreshPlyDetails();
    void setRegion(QJsonObject region);
    const fs::Layer* surfaceLayer(int number) const;
    QRectF layerProfile(int number);
    double coverageArea(int number,const QJsonObject& region);
    QString coverageLabel(const QJsonObject& region) const;
    QString layerLabel(int number) const;

    std::shared_ptr<const fs::ModelSnapshot> snapshot_;
    QHash<int,double> areaByNumber_;
    QHash<int,qsizetype> layersByNumber_;
    QHash<int,QRectF> layerProfiles_;
    QHash<int,QHash<QByteArray,double>> regionAreas_;
    QHash<int,QString> layerNames_;
    QStringList layerChoices_;
    QList<int> layerNumbers_;
    QJsonObject savedPlan_, draftBase_;
    QDoubleSpinBox* waste_;
    QDoubleSpinBox *count_, *weight_, *ratio_;
    QTableWidget *plies_, *results_, *stock_, *totals_;
    QTabWidget* quantities_;
    QStackedWidget* quantityPages_;
    QComboBox* quantityMode_;
    QWidget *planPage_, *stockPage_;
    QLabel* wasteLabel_;
    QPushButton *add_, *remove_, *apply_, *reload_, *export_;
    StudioMessage* message_;
    QWidget* regionPage_;
    LaminateRegionView *outline_, *preview_;
    QComboBox* side_;
    QDoubleSpinBox* angle_;
    QLabel *regionHint_, *sideLabel_, *angleLabel_;
    QPushButton *clearOutline_, *undoOutline_, *useRegion_, *useLayer_, *exportDrawings_, *editRegion_, *back_;
    int regionRow_=-1;
    int regionLayer_=0;
    bool regionDirty_=false;
    bool filling_=false, available_=false;
};
