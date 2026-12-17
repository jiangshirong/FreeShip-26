// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/openfoam_run.h"
#include <QDialog>
#include <QJsonArray>
#include <QPointer>
#include <QVector>
#include <array>

class CalculationPlot;
class ModelSession;
class OpenFoamView;
class OpenFoamChoiceTable;
class StudioOptionButtons;
class StudioMessage;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QSpinBox;
class QStackedWidget;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTimer;
class QVBoxLayout;

class OpenFoamDialog final : public QDialog {
public:
    explicit OpenFoamDialog(ModelSession* session, QWidget* parent, bool embedded = false, QMenu* menu = nullptr);
    ~OpenFoamDialog() override;
    bool running() const;
    void stop();
    void reject() override;
    bool openCase(const QString& directory);
    bool showCase(const QString& directory,const QJsonObject& record);
    bool compareCase(const QString& directory);
    void showCaseOpenWarning();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void addPage(QWidget* page, const char* title);
    void buildParameters();
    void refreshParameters(bool busy);
    QString runtimePath() const;
    QString outputPath() const;
    void populateLayers(const fs::ModelSnapshot& model);
    void startRun(bool meshOnly);
    void beginRun(bool sampling);
    void startSampling();
    void refreshSliceSource();
    void clearSamples();
    bool showSample(const QString& directory,const QJsonObject& record,bool restoreInputs);
    void refreshLineSample();
    void exportLineSample();
    void refreshSliceCoordinate();
    void readProgress();
    void finishRun();
    void refreshActions();
    void refreshReport();
    void refreshLogs();
    void readLog();
    void readCurve();
    void resetCurveWindow();
    void refreshCurves();
    void exportCurve();
    void showMesh();
    void translate();

    struct Series { QString name; QVector<QPointF> points; };
    using SeriesGroup = std::array<QVector<Series>,19>;
    static SeriesGroup loadSeries(const QString& directory, const QJsonObject& result);
    static QJsonObject caseRecord(const QString& directory);
    ModelSession* const session_;
    const QString document_;
    quint64 revision_=0;
    double draftScale_=1;
    bool stopping_=false, closeAfterRun_=false;
    QString casePath_;
    QJsonObject status_;
    QString referencePath_;
    QJsonObject referenceConditions_;
    SeriesGroup series_, reference_;
    QPointer<fs::OpenFoamRun> run_;
    QTimer* poll_=nullptr;
    QTabWidget* pages_=nullptr;
    QWidget* parameters_=nullptr;
    std::array<QWidget*,3> parameterSections_{};
    QWidget *runningPreview_=nullptr, *runActions_=nullptr;
    QVBoxLayout* runActionsHome_=nullptr;
    QWidget* meshPage_=nullptr;
    QStackedWidget* parameterContent_=nullptr;
    QWidget* sampling_=nullptr;
    StudioOptionButtons *samplingType_=nullptr, *sliceAxis_=nullptr;
    OpenFoamChoiceTable* sliceTime_=nullptr;
    QDoubleSpinBox* sliceCoordinate_=nullptr;
    std::array<QDoubleSpinBox*,3> lineStart_{}, lineEnd_{};
    QSpinBox* lineSamples_=nullptr;
    QPushButton *sampleSlice_=nullptr, *sampleStop_=nullptr;
    QStackedWidget* sampleResults_=nullptr;
    OpenFoamView* sampledSlice_=nullptr;
    CalculationPlot* sampledLinePlot_=nullptr;
    OpenFoamChoiceTable* sampledLineMetric_=nullptr;
    QLabel *sampledLineEmpty_=nullptr, *sampledLineSummary_=nullptr;
    QPushButton* sampledLineExport_=nullptr;
    QString sampleRunPath_, lineResultPath_;
    QJsonObject sampleStatus_, lineResult_;
    SeriesGroup lineSeries_;
    bool samplingRun_=false;
    QString sliceSource_;
    QJsonArray sliceDomain_;
    double sliceWaterline_=0;
    QLineEdit *runtime_=nullptr, *output_=nullptr;
    QDoubleSpinBox *speed_=nullptr, *draft_=nullptr, *duration_=nullptr, *step_=nullptr;
    QSpinBox* fieldInterval_=nullptr;
    QFormLayout* conditionForm_=nullptr;
    QWidget* centreOfMassRow_=nullptr;
    std::array<QDoubleSpinBox*,3> centreOfMass_{};
    QDoubleSpinBox *mass_=nullptr, *pitchInertia_=nullptr;
    QWidget* propellerCentreRow_=nullptr;
    std::array<QDoubleSpinBox*,3> propellerCentre_{};
    StudioOptionButtons* propellerRpmMode_=nullptr;
    StudioOptionButtons* propellerCoefficientMode_=nullptr;
    QWidget* propellerCurveRow_=nullptr;
    QTableWidget* propellerCurve_=nullptr;
    QDoubleSpinBox *propellerMinRpm_=nullptr, *propellerMaxRpm_=nullptr;
    QDoubleSpinBox *propellerDiameter_=nullptr, *propellerHub_=nullptr, *propellerRpm_=nullptr;
    QDoubleSpinBox *propellerKt_=nullptr, *propellerKq_=nullptr;
    QDoubleSpinBox *waveHeight_=nullptr, *waveLength_=nullptr, *waveDirection_=nullptr;
    QComboBox* solver_=nullptr;
    StudioOptionButtons* flowModel_=nullptr;
    QDoubleSpinBox *density_=nullptr, *incidence_=nullptr, *waterNu_=nullptr, *turbulentK_=nullptr, *turbulentOmega_=nullptr, *turbulentNu_=nullptr;
    QListWidget* layers_=nullptr;
    QPushButton *start_=nullptr, *generateMesh_=nullptr, *stop_=nullptr, *compare_=nullptr, *saveCurve_=nullptr;
    StudioMessage* feedback_=nullptr;
    CalculationPlot* plot_=nullptr;
    OpenFoamView *flow_=nullptr, *meshView_=nullptr;
    QTableWidget* report_=nullptr;
    OpenFoamChoiceTable* logs_=nullptr;
    QPlainTextEdit* log_=nullptr;
    QLabel *curveEmpty_=nullptr, *referenceAreaLabel_=nullptr;
    OpenFoamChoiceTable* metric_=nullptr;
    QWidget* timeWindow_=nullptr;
    QDoubleSpinBox *windowStart_=nullptr, *windowEnd_=nullptr, *referenceArea_=nullptr;
    QTableWidget* statistics_=nullptr;
};
