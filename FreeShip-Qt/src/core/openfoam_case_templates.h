// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace fs::openfoam_case {
struct CaseFile { const char* path; const char* text; };
inline constexpr const char* surfaces[] = {"hull","freeSurface","longitudinal","waterline","transverse"};

// Fixed hull, fresh water and air, with optional RAS k-omega SST and
// adjustable time stepping for the Foundation 14 incompressibleVoF solver.
inline constexpr CaseFile files[] = {
    {"system/flowVisualisation", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object flowVisualisation;
}
fs26Fields
{
    type surfaces;
    libs ("libsampling.so");
    writeControl writeTime;
    surfaceFormat vtk;
    formatOptions { vtk { format ascii; } }
    fields @RESULT_FIELDS@;
    interpolationScheme cellPoint;
    surfaces
    {
        hull { type patch; patches (hull); interpolate false; }
@FREE_SURFACE@
        longitudinal { type cutPlane; point (0 @CENTRE_Y@ 0); normal (0 1 0); interpolate false; }
        waterline { type cutPlane; point (0 0 @WATERLINE@); normal (0 0 1); interpolate false; }
        transverse { type cutPlane; point (@CENTRE_X@ 0 0); normal (1 0 0); interpolate false; }
    }
}
)dict"},
    {"system/blockMeshDict", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object blockMeshDict;
}

convertToMeters 1;
vertices
(
    (@XMIN@ @YMIN@ @ZMIN@)
    (@XMAX@ @YMIN@ @ZMIN@)
    (@XMAX@ @YMAX@ @ZMIN@)
    (@XMIN@ @YMAX@ @ZMIN@)
    (@XMIN@ @YMIN@ @ZMAX@)
    (@XMAX@ @YMIN@ @ZMAX@)
    (@XMAX@ @YMAX@ @ZMAX@)
    (@XMIN@ @YMAX@ @ZMAX@)
);
blocks (hex (0 1 2 3 4 5 6 7) (100 28 18) simpleGrading (1 1 1));
boundary
(
    inlet      { type patch; faces ((1 2 6 5)); }
    outlet     { type patch; faces ((0 4 7 3)); }
    atmosphere { type patch; faces ((4 5 6 7)); }
    @TANK_PATCHES@
);
)dict"},
    {"system/snappyHexMeshDict", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object snappyHexMeshDict;
}

castellatedMesh true;
snap true;
addLayers false;
geometry
{
    hull
    {
        type triSurfaceMesh;
        file "hull.stl";
    }
    waterlineBand
    {
        type searchableBox;
        min (@BAND_XMIN@ @BAND_YMIN@ @BAND_ZMIN@);
        max (@BAND_XMAX@ @BAND_YMAX@ @BAND_ZMAX@);
    }
@DISK_GEOMETRY@}
castellatedMeshControls
{
    maxLocalCells 450000;
    maxGlobalCells 450000;
    minRefinementCells 0;
    nCellsBetweenLevels 3;
    features ();
    refinementSurfaces
    {
        hull
        {
            level (2 2);
            patchInfo { type wall; }
        }
    }
    resolveFeatureAngle 45;
    refinementRegions
    {
        waterlineBand { mode inside; level 1; }
@DISK_REFINEMENT@    }
    locationInMesh (@SEED_X@ @SEED_Y@ @SEED_Z@);
    allowFreeStandingZoneFaces true;
}
snapControls
{
    nSmoothPatch 5;
    tolerance 2.0;
    nSolveIter 100;
    nRelaxIter 8;
    nFeatureSnapIter 10;
    implicitFeatureSnap true;
    explicitFeatureSnap false;
    multiRegionFeatureSnap false;
}
addLayersControls {}
meshQualityControls
{
    #includeEtc "caseDicts/mesh/generation/meshQualityDict.cfg"
        maxBoundarySkewness 4;
        minTetQuality 1e-9;
        minFaceFlatness 0.8;
}
mergeTolerance 1e-7;
)dict"},
    {"system/controlDict", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object controlDict;
}

@WAVE_LIBRARY@application foamRun;
solver @SOLVER@;
startFrom startTime;
startTime 0;
stopAt endTime;
endTime @END_TIME@;
deltaT @TIME_STEP@;
writeControl timeStep;
writeInterval @FIELD_INTERVAL_STEPS@;
writeFormat binary;
writePrecision 10;
timeFormat general;
timePrecision 9;
runTimeModifiable false;
@TIME_STEP_CONTROL@
functions
{
    pressureProbes
    {
        type probes;
        libs ("libsampling.so");
        writeControl runTime;
        writeInterval @PROBE_INTERVAL@;
        fields (p);
        probeLocations ((@PROBE_WAKE@ @PROBE_Y@ @PROFILE_Z@));
    }
@WATER_PROBE_BEGIN@    waterProbes
    {
        type interfaceHeight;
        libs ("libfieldFunctionObjects.so");
        writeControl runTime;
        writeInterval @PROBE_INTERVAL@;
        alpha alpha.water;
        locations ((@PROBE_WAKE@ @PROBE_Y@ @WATERLINE@)
                   (@CENTRE_X@ @PROBE_Y@ @WATERLINE@)
                   (@PROBE_INLET@ @PROBE_Y@ @WATERLINE@));
    }
@WATER_PROBE_END@@MOTION_OUTPUT@    hullForces
    {
        type forces;
        libs ("libforces.so");
        patches (hull);
        p p;
        U U;
        @FORCE_DENSITY@
        CofR (0 0 0);
        writeControl timeStep;
        writeInterval 1;
    }
}
)dict"},
    {"system/fvSchemes", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object fvSchemes;
}

ddtSchemes { default Euler; }
gradSchemes { default Gauss linear; }
divSchemes
{
    default none;
@ALPHA_SCHEME@    div(@VELOCITY_FLUX@,U) Gauss upwind;
@TURBULENCE_DIV_SCHEMES@    div(@STRESS_TERM@) Gauss linear;
}
laplacianSchemes { default Gauss linear limited 0.5; }
interpolationSchemes { default linear; }
snGradSchemes { default limited 0.5; }
@WALL_DISTANCE@)dict"},
    {"system/fvSolution", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object fvSolution;
}

solvers
{
@ALPHA_SOLVER_BEGIN@    "alpha.water.*"
    {
        nCorrectors 2;
        nSubCycles 1;
        MULESCorr yes;
        MULES { nIter 10; tolerance 0.01; }
        solver smoothSolver;
        smoother symGaussSeidel;
        tolerance 1e-8;
        relTol 0;
    }
@ALPHA_SOLVER_END@    "pcorr.*"
    {
        solver PCG;
        preconditioner DIC;
        tolerance 1e-5;
        relTol 0;
    }
    @PRESSURE@
    {
        solver GAMG;
        smoother GaussSeidel;
        tolerance 1e-6;
        relTol 0.05;
    }
    @PRESSURE@Final
    {
        $@PRESSURE@;
        relTol 0;
    }
    "@MOMENTUM_FIELDS@"
    {
        solver smoothSolver;
        smoother symGaussSeidel;
        tolerance 1e-6;
        relTol 0;
        minIter 1;
    }
}
PIMPLE
{
    momentumPredictor no;
    @OUTER_CORRECTORS@
    nCorrectors 2;
    nNonOrthogonalCorrectors 1;
}
)dict"},
    {"system/setWavesDict", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object setWavesDict;
}
alpha alpha.water;
U U;
liquid true;
)dict"},
    {"constant/waveProperties", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object waveProperties;
}
origin (0 0 @WATERLINE@);
direction (-1 0 0);
UMean constant (@FLOW_X@ 0 0);
@WAVES@
)dict"},
    {"system/lineSampling", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object lineSampling;
}
flowProfile
{
    type sets;
    libs ("libsampling.so");
    writeControl writeTime;
    interpolationScheme cellPoint;
    setFormat raw;
    fields (U);
    sets
    {
        line
        {
            type lineUniform;
            axis distance;
            start (@PROBE_WAKE@ @PROFILE_YMIN@ @PROFILE_Z@);
            end (@PROBE_WAKE@ @PROFILE_YMAX@ @PROFILE_Z@);
            nPoints 81;
        }
    }
}
)dict"},
    {"constant/phaseProperties", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object phaseProperties;
}

phases (water air);
sigma 0.072;
)dict"},
    {"constant/physicalProperties.water", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object physicalProperties.water;
}

viscosityModel constant;
nu @WATER_NU@;
rho 998.2;
)dict"},
    {"constant/physicalProperties.air", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object physicalProperties.air;
}

viscosityModel constant;
nu 1.48e-5;
rho 1.204;
)dict"},
    {"constant/momentumTransport", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object momentumTransport;
}

@MOMENTUM_TRANSPORT@
)dict"},
    {"constant/g", R"dict(FoamFile
{
    format ascii;
    class uniformDimensionedVectorField;
    object g;
}

dimensions [0 1 -2 0 0 0 0];
value (0 0 -9.81);
)dict"},
    {"constant/hRef", R"dict(FoamFile
{
    format ascii;
    class uniformDimensionedScalarField;
    object hRef;
}

dimensions [0 1 0 0 0 0 0];
value @WATERLINE@;
)dict"},
    {"0/U", R"dict(FoamFile
{
    format ascii;
    class volVectorField;
    object U;
}

dimensions [0 1 -1 0 0 0 0];
internalField uniform (@FLOW_X@ 0 0);
boundaryField
{
    inlet      { @INLET_VELOCITY@ }
    outlet     { type pressureInletOutletVelocity; value uniform (@FLOW_X@ 0 0); }
    atmosphere { @TOP_VELOCITY@ }
    tank       { type symmetry; }
    @SIDE_VELOCITY@
    hull       { @HULL_VELOCITY@ }
}
)dict"},
    {"0/p_rgh", R"dict(FoamFile
{
    format ascii;
    class volScalarField;
    object @PRESSURE@;
}

dimensions @PRESSURE_DIMENSIONS@;
internalField uniform 0;
boundaryField
{
    inlet      { @INLET_PRESSURE@ }
    outlet     { type fixedValue; value uniform 0; }
    atmosphere { @TOP_PRESSURE@ }
    tank       { type symmetry; }
    @SIDE_PRESSURE@
    hull       { type fixedFluxPressure; value uniform 0; }
}
)dict"},
    {"0/alpha.water", R"dict(FoamFile
{
    format ascii;
    class volScalarField;
    object alpha.water;
}
dimensions [];
internalField uniform 0;
boundaryField
{
    inlet      { @INLET_ALPHA@ }
    outlet     { type waveInletOutlet; inletValueAbove 0; inletValueBelow 1; }
    atmosphere { type inletOutlet; inletValue uniform 0; value uniform 0; }
    tank       { type symmetry; }
    @SIDE_ALPHA@
    hull       { type zeroGradient; }
}
)dict"},
};

inline constexpr CaseFile waveAbsorption{"constant/fvModels", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object fvModels;
}
waveAbsorption
{
    type waveForcing;
    libs ("libwaves.so");
    liquidPhase water;
    origin (@ABSORPTION_START@ 0 0);
    direction (-1 0 0);
    scale
    {
        type halfCosineRamp;
        start 0;
        duration @ABSORPTION_LENGTH@;
    }
    lambdaCoeff 5;
}
)dict"};

inline constexpr CaseFile hullMotion{
    "constant/dynamicMeshDict", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object dynamicMeshDict;
}
mover
{
    type rigidBodyMotion;
    libs ("librigidBodyMeshMotion.so"@DISK_MOTION_LIBRARY@);
    solver { type Newmark; }
    accelerationRelaxation 0.4;
    bodies
    {
        hull
        {
            type rigidBody;
            parent root;
            centreOfMass (0 0 0);
            mass @MASS@;
            inertia (@PITCH_INERTIA@ 0 0 @PITCH_INERTIA@ 0 @PITCH_INERTIA@);
            transform (1 0 0 0 1 0 0 0 1) (@CG_X@ @CG_Y@ @CG_Z@);
            joint
            {
                type composite;
                joints ({ type Pz; } { type Ry; });
            }
            patches (hull);
@DISK_MOTION_POINTS@
            innerDistance @MOTION_INNER@;
            outerDistance @MOTION_OUTER@;
        }
    }
@DISK_REACTION@
}
)dict"};

inline constexpr const char* motionOutput = R"dict(    hullMotion
    {
        type rigidBodyState;
        libs ("librigidBodyState.so");
        angleUnits [deg];
        angularVelocityUnits [deg/s];
        writeControl timeStep;
        writeInterval 1;
    }
)dict";

inline constexpr CaseFile singlePhaseProperties{
    "constant/physicalProperties", R"dict(FoamFile
{
    format ascii;
    class dictionary;
    object physicalProperties;
}
viscosityModel constant;
nu @WATER_NU@;
)dict"};

inline constexpr CaseFile sstFiles[] = {
    {"0/k", R"dict(FoamFile
{
    format ascii;
    class volScalarField;
    object k;
}
dimensions [0 2 -2 0 0 0 0];
internalField uniform @TURBULENCE_K@;
boundaryField
{
    tank       { type symmetry; }
    @SIDE_K@
    inlet      { type fixedValue; value $internalField; }
    outlet     { type inletOutlet; inletValue $internalField; }
    atmosphere { type inletOutlet; inletValue $internalField; }
    hull       { type kqRWallFunction; value $internalField; }
}
)dict"},
    {"0/omega", R"dict(FoamFile
{
    format ascii;
    class volScalarField;
    object omega;
}
dimensions [0 0 -1 0 0 0 0];
internalField uniform @TURBULENCE_OMEGA@;
boundaryField
{
    tank       { type symmetry; }
    @SIDE_OMEGA@
    inlet      { type fixedValue; value $internalField; }
    outlet     { type inletOutlet; inletValue $internalField; }
    atmosphere { type inletOutlet; inletValue $internalField; }
    hull       { type omegaWallFunction; value $internalField; }
}
)dict"},
    {"0/nut", R"dict(FoamFile
{
    format ascii;
    class volScalarField;
    object nut;
}
dimensions [0 2 -1 0 0 0 0];
internalField uniform @TURBULENCE_NUT@;
boundaryField
{
    tank       { type symmetry; }
    @SIDE_NUT@
    inlet      { type fixedValue; value $internalField; }
    outlet     { type zeroGradient; }
    atmosphere { type zeroGradient; }
    hull       { type nutkWallFunction; value $internalField; }
}
)dict"}
};
}
