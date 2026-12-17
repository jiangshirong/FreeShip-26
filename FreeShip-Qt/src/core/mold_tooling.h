// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model_snapshot.h"
#include <QPolygonF>
#include <QSet>
#include <atomic>

namespace fs::mold {
enum class Error { None, NoSurface, IrregularShell, NoSingleRim, InvalidFlange, Canceled, InvalidOffset, InvalidStock, InvalidBodyDirection };
enum class Finding { LowDraft, ReverseDraft, Interference };

struct Parameters {
    QSet<EntityId> layers;
    double tilt = 0;          // degrees from +Z
    double azimuth = 0;       // degrees from +X towards +Y
    double flange = 0.05;    // metres in the projection plane
    double minimumDraft = 3; // degrees
    double clearance = 0;    // metres away from the part
    double thickness = 0;    // metres behind the finished cavity along the pull axis
    double stock = 0;        // metres left on the cavity for machining
};

struct Face {
    std::array<int, 3> vertices;
    double draft = 0;
    bool interference = false;
};

struct Result {
    Error error = Error::None;
    QVector<Vec3> vertices;  // metres in model axes
    QVector<Vec3> projected; // in-plane u, v and lift direction
    QVector<Vec3> back;      // outside of the mold body
    QVector<Vec3> rough;     // cavity of the blank with machining stock
    QVector<Face> faces;
    int shellFaces = 0;
    QVector<int> rim;
    QVector<int> flange;
    int lowDraft = 0;
    int reverseDraft = 0;
    int interference = 0;   // faces affected, including the flange
    double minimumDraft = 90;
    double draftLimit = 3;
    double clearance = 0;
    double thickness = 0;
    double stock = 0;
    bool hasFinding(int face, Finding finding) const;
};

enum class SupportError { None, NoCut, IrregularCut, BaseTooHigh };
struct Support {
    SupportError error = SupportError::NoCut;
    QPolygonF outline; // Millimetres in model Y/Z, closed. Contact edge comes first.
    qsizetype contactPoints = 0;
};
Support cutSupport(const Result& result, double x, double baseZ); // X and base Z in metres.

// Assembly coordinates and dimensions are millimetres in the model axes.
struct AssemblyParameters {
    QList<double> stations;
    double baseZ = 0;
    double supportThickness = 18;
    double railSpacing = 300; // Centre to centre, symmetric about Y=0.
    double railWidth = 40;
    double railDepth = 60;
};
enum class AssemblyError { None, TooFewStations, InvalidDimensions, OverlappingSupports,
                           InvalidSupport, UnseatedRail, RailInterference, Canceled, CalculationFailed };
struct FitDeviation {
    double x = 0;
    double y = 0;
    double z = 0; // Mold back minus the height of the square-cut plate, in mm.
};
struct SupportFit {
    FitDeviation interference;
    FitDeviation gap;
    QPolygonF faceDeviation; // Y vs. signed height difference on the outer face.
    bool limitedCoverage = false;
};
struct AssemblySupport {
    double x = 0;
    Support cut;
    std::array<SupportFit,2> fit; // Lower-X and higher-X halves of the plate.
};
struct Assembly {
    AssemblyError error = AssemblyError::TooFewStations;
    AssemblyParameters parameters;
    QList<AssemblySupport> supports;
    double startX = 0;
    double endX = 0;
    int problemSupport = -1;
};
Assembly buildAssembly(const Result& mold, AssemblyParameters parameters, const std::atomic_bool& canceled);

Result build(const ModelSnapshot& source, const Parameters& parameters, const std::atomic_bool& canceled);
bool exportMesh(const Result& result, const QString& path, QString* error, bool rough = false);
}
