// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/model_snapshot.h"
#include <QDir>
#include <QJsonObject>
#include <QMutex>
#include <QSet>
#include <QThread>
#include <QVector>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <variant>

namespace fs {

inline constexpr double openFoamMaxIncidenceDegrees = 45;

struct OpenFoamHullMotion {
    double massKilograms = 0;
    std::array<double, 3> centreOfMassMetres{};
    double pitchInertiaKilogramMetresSquared = 0;
};

inline constexpr double openFoamMaxWaveDirectionDegrees = 45;

struct OpenFoamRegularWave {
    double heightMetres = 0;
    double lengthMetres = 0;
    double directionDegrees = 0;
};

struct OpenFoamPropellerPoint {
    double advanceRatio = 0;
    double thrustCoefficient = 0;
    double torqueCoefficient = 0;
};

inline constexpr int openFoamMaxPropellerCurvePoints = 256;
bool validOpenFoamPropellerCurve(const QVector<OpenFoamPropellerPoint>& curve);

struct OpenFoamPropellerDisk {
    std::array<double, 3> centreMetres{};
    double diameterMetres = 0;
    double hubDiameterMetres = 0;
    double revolutionsPerMinute = 0;
    double thrustCoefficient = 0;
    double torqueCoefficient = 0;
    std::optional<QVector<OpenFoamPropellerPoint>> curve;
};

struct OpenFoamRpmRange {
    double minimum = 0;
    double maximum = 0;
};

struct OpenFoamRequest {
    QString installationDirectory;
    QString outputDirectory;
    QSet<EntityId> layerIds;
    double speedMetresPerSecond = 0;
    double draftMetres = 0;
    double endTimeSeconds = 0;
    double timeStepSeconds = 0;
    int fieldIntervalSteps = 1;
    bool singlePhase = false;
    double incidenceDegrees = 0;
    std::optional<OpenFoamHullMotion> hullMotion;
    std::optional<OpenFoamRegularWave> regularWave;
    std::optional<OpenFoamPropellerDisk> propellerDisk;
    std::optional<OpenFoamRpmRange> propellerRpmSearch;
    double fluidDensity = 998.2;
    QString flowModel = "laminar";
    double waterKinematicViscosity = 1e-6;
    double turbulentKineticEnergy = 0.00015;
    double specificDissipationRate = 2;
    double turbulentKinematicViscosity = 5e-7;
    bool adaptiveTimeStep = false;
    double maxCourant = 0.35;
    double maxAlphaCourant = 0.25;
    double maxTimeStepSeconds = 0.025;
    bool meshOnly = false;
};

struct OpenFoamPlane {
    int axis = 0;
    double coordinateMetres = 0;
};

struct OpenFoamLine {
    std::array<double, 3> start{}, end{};
    int samples = 101;
};

struct OpenFoamSamplingRequest {
    QString sourceDirectory;
    QString installationDirectory;
    QString outputDirectory;
    QString timeDirectory;
    std::variant<OpenFoamPlane, OpenFoamLine> geometry;
};

QStringList openFoamSamplingTimes(const QString& sourceDirectory);

// A background run owns its copy of the validated model revision. run.json is
// the durable progress record. Read the in-memory result after finished().
class OpenFoamRun final : public QThread {
public:
    OpenFoamRun(OpenFoamRequest request, std::shared_ptr<const ModelSnapshot> model,
                QByteArray snapshotFbm, const QString& sourcePath, QObject& owner);
    OpenFoamRun(OpenFoamSamplingRequest request, QObject& owner);
    ~OpenFoamRun() override;

    QString directory() const { return caseDirectory_.absolutePath(); }
    void cancel() { requestInterruption(); }
    QJsonObject progress() const;
    const QJsonObject& result() const { return status_; }

private:
    void run() override;
    void runSampling();
    void updateStatus(const QString& state, const QString& stage);
    void checkCancelled() const;
    QString runTool(const QString& command, const QString& stage, const QStringList& arguments,
                    const QString& runtimePath, const QString& casePath, const QString& logName = {},
                    const std::function<void()>& poll = {});
    void prepareCase(const QJsonObject& manifest);
    void searchPropellerRpm(const QString& runtimePath);
    QJsonObject extractForces(const QDir& directory) const;
    QJsonObject extractMotion() const;
    QJsonObject extractPropulsion(const QDir& directory, double endTime) const;

    const OpenFoamRequest request_;
    const OpenFoamSamplingRequest sampling_;
    std::shared_ptr<const ModelSnapshot> model_;
    QByteArray snapshotFbm_;
    QDir caseDirectory_;
    QDir runtimeDirectory_;
    QJsonObject status_;
    mutable QMutex progressMutex_;
    QJsonObject publishedProgress_;
};

}
