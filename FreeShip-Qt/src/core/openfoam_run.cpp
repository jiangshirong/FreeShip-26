// SPDX-License-Identifier: GPL-2.0-or-later
#include "openfoam_run.h"
#include "openfoam_runtime.h"
#include "document/cfd_geometry.h"
#include "openfoam_case_templates.h"
#include "snapshot_sha256.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QVector>
#include <array>
#include <QUuid>
#include <QtEndian>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#ifdef Q_OS_WIN
#include <winioctl.h>
#include <cstddef>
#include <string>
#endif
#include <stdexcept>
#include <utility>

namespace fs {
namespace {


constexpr auto singlePhaseSolver = "incompressibleFluid";
constexpr auto freeSurfaceSolver = "incompressibleVoF";
constexpr auto extensionFoamBuild = "14-cf21a6baebd5";
constexpr auto propellerReactionLibrary = foam14::library;

struct Cancelled {};

[[noreturn]] void fail(const QString& message) {
    throw std::runtime_error(message.toUtf8().constData());
}

void writeFile(const QString& path, const QByteArray& contents) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) fail("Cannot create " + path);
    QSaveFile output(path);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly) || output.write(contents) != contents.size() || !output.commit())
        fail("Cannot write " + path);
}

QByteArray readFile(const QString& path, qint64 maximum = 4 * 1024 * 1024) {
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly) || input.size() > maximum) fail("Cannot read " + path);
    const auto contents = input.readAll();
    if (input.error() != QFileDevice::NoError) fail("Cannot read " + path);
    return contents;
}

QString fileSha256(const QString& path) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) fail("Cannot read " + path);
    return QString::fromLatin1(hash.result().toHex());
}

constexpr auto polyMeshPath = "constant/polyMesh";

QJsonObject meshFileHashes(const QDir& mesh) {
    QJsonObject hashes;
    for (const auto& name : mesh.entryList(QDir::Files | QDir::NoSymLinks))
        hashes[name] = fileSha256(mesh.filePath(name));
    for (const auto* name : {"points", "faces", "owner", "neighbour", "boundary"})
        if (!hashes.contains(name)) fail("Incomplete OpenFOAM mesh in " + mesh.absolutePath());
    return hashes;
}

QJsonObject meshInputHashes(const QDir& folder) {
    QJsonObject hashes;
    for (const auto* name : {"constant/geometry/hull.stl", "system/blockMeshDict", "system/snappyHexMeshDict"})
        hashes[name] = fileSha256(folder.filePath(name));
    return hashes;
}

QJsonObject meshRuntimeHashes(const QDir& runtime) {
    QJsonObject hashes;
    for (const auto* name : {"blockMesh", "snappyHexMesh"}) {
        const auto path = foam14::platform() + "/bin/" + name + foam14::suffix;
        hashes[path] = fileSha256(runtime.filePath(path));
    }
    const auto* quality = "etc/caseDicts/mesh/generation/meshQualityDict.cfg";
    hashes[quality] = fileSha256(runtime.filePath(quality));
    return hashes;
}

QByteArray hullSurfaceVtk(const QByteArray& facets) {
    constexpr int limit = 400000;
    const auto count = facets.size() / 50;
    if (!count || count > limit || facets.size() % 50)
        fail("The hull surface exceeds the preview capacity or is incomplete.");
    QHash<QByteArray, quint32> vertices;
    QByteArray coordinates, polygons;
    polygons.reserve(16 * count);
    const auto appendWord = [](QByteArray& buffer, quint32 word) {
        char value[4];
        qToBigEndian(word, value);
        buffer.append(value, 4);
    };
    for (qsizetype face = 0; face < count; ++face) {
        appendWord(polygons, 3);
        for (int corner = 0; corner < 3; ++corner) {
            const auto* point = facets.constData() + 12 + 50 * face + 12 * corner;
            const auto key = QByteArray::fromRawData(point, 12);
            auto entry = vertices.find(key);
            if (entry == vertices.end()) {
                const auto index = quint32(vertices.size());
                if (index >= limit) fail("The hull surface exceeds the preview capacity.");
                entry = vertices.insert(key, index);
                for (int coordinate = 0; coordinate < 3; ++coordinate)
                    appendWord(coordinates, qFromLittleEndian<quint32>(point + 4 * coordinate));
            }
            appendWord(polygons, entry.value());
        }
    }
    return "# vtk DataFile Version 3.0\nFS26 hull STL\nBINARY\nDATASET POLYDATA\nPOINTS " +
        QByteArray::number(vertices.size()) + " float\n" + coordinates + "\nPOLYGONS " +
        QByteArray::number(count) + ' ' + QByteArray::number(4 * count) + '\n' + polygons + '\n';
}

QByteArray backgroundSurfaceVtk(const QByteArray& records) {
    constexpr int recordSize = 13 * sizeof(float);
    const auto count = records.size() / recordSize;
    QByteArray coordinates, polygons;
    coordinates.reserve(count * 48);
    polygons.reserve(count * 20);
    const auto appendWord = [](QByteArray& buffer, quint32 value) {
        char word[4];
        qToBigEndian(value, word);
        buffer.append(word, sizeof(word));
    };
    quint32 vertices = 0;
    for (qsizetype i = 0; i < count; ++i) {
        const auto* record = records.constData() + i * recordSize;
        const auto corners = qFromLittleEndian<quint32>(record);
        const int size = corners == 0x40400000 ? 3 : corners == 0x40800000 ? 4 : 0;
        if (!size) fail("Incomplete background mesh preview.");
        appendWord(polygons, size);
        for (int corner = 0; corner < size; ++corner) {
            for (int axis = 0; axis < 3; ++axis)
                appendWord(coordinates, qFromLittleEndian<quint32>(record + 4 * (1 + 3 * corner + axis)));
            appendWord(polygons, vertices++);
        }
    }
    return "# vtk DataFile Version 3.0\nFS26 OpenFOAM background mesh\nBINARY\nDATASET POLYDATA\nPOINTS " +
        QByteArray::number(vertices) + " float\n" + coordinates + "\nPOLYGONS " +
        QByteArray::number(count) + ' ' + QByteArray::number(polygons.size() / 4) + '\n' + polygons + '\n';
}

class SnappyMeshWrites {
public:
    struct Frame { QString stage, time; };
    explicit SnappyMeshWrites(const QString& path) : log_(path) {}

    QVector<Frame> read() {
        QVector<Frame> frames;
        if (!log_.isOpen() && !log_.open(QIODevice::ReadOnly)) return frames;
        static const QRegularExpression write(R"(^Writing (.*)mesh to time ([0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?)\.?$)");
        while (true) {
            const auto position = log_.pos();
            const auto line = log_.readLine();
            if (!line.endsWith('\n')) {
                log_.seek(position);
                return frames;
            }
            const auto match = write.match(QString::fromLatin1(line.trimmed()));
            if (match.hasMatch()) {
                const auto kind = match.captured(1);
                const auto time = match.captured(2);
                const auto value = time.toDouble();
                if (value > latest_) {
                    previousTime = latest_;
                    latest_ = value;
                }
                if (kind.isEmpty()) pending_ = time;
                if (kind.startsWith("refined but unbalanced ")) refinement_ = time;
                if (kind == "scaled " || kind == "patch smoothed ") motion = time;
            }
            // These messages occur after the corresponding mesh write returns.
            if (line.startsWith("After refinement ") && !refinement_.isEmpty()) {
                frames.append({"refined", std::exchange(refinement_, {})});
            }
            if ((line.startsWith("Morph iteration ") || line.startsWith("Repatching faces ")) && !motion.isEmpty()) {
                frames.append({"hull", std::exchange(motion, {})});
            }
            if (line.startsWith("Mesh refined in =")) refined = std::exchange(pending_, {});
            if (line.startsWith("Mesh snapped in =")) snapped = std::exchange(pending_, {});
        }
    }

    QString refined, snapped, motion;
    double previousTime = 0;

private:
    QFile log_;
    QString pending_, refinement_;
    double latest_ = 0;
};

QByteArray number(double value) {
    return QByteArray::number(value, 'g', 17);
}

bool positive(double value) {
    return std::isfinite(value) && value > 0;
}

double lineLength(const OpenFoamLine& line) {
    return std::hypot(line.end[0]-line.start[0], line.end[1]-line.start[1], line.end[2]-line.start[2]);
}

std::pair<QByteArray, int> lineCsv(const QByteArray& raw, const OpenFoamLine& line, double pressureScale) {
    constexpr std::array names{"distance", "p", "U_x", "U_y", "U_z", "alpha.water"};
    const auto rows = raw.split('\n');
    const auto header = rows.front().simplified().split(' ');
    std::array<qsizetype, names.size()> columns;
    const size_t fieldCount = pressureScale>0 ? names.size()-1 : names.size();
    for (size_t i=0; i<fieldCount; ++i) {
        columns[i] = header.indexOf(names[i]);
        if (columns[i] < 1) fail("OpenFOAM returned unexpected line columns.");
    }
    const auto spacing = lineLength(line)/(line.samples-1);
    QVector<QByteArray> sampled(line.samples);
    int valid = 0;
    for (qsizetype i=1; i<rows.size(); ++i) {
        const auto row = rows[i].simplified();
        if (row.isEmpty() || row.startsWith('#')) continue;
        const auto cells = row.split(' ');
        if (cells.size()+1 != header.size()) fail("OpenFOAM returned an incomplete line sample.");
        std::array<double, names.size()> values;
        for (size_t col=0; col<fieldCount; ++col) {
            bool ok = false;
            values[col] = cells[columns[col]-1].toDouble(&ok);
            if (!ok || !std::isfinite(values[col])) fail("OpenFOAM returned a non-finite line sample.");
        }
        const auto index = values[0]/spacing;
        if (index < -0.0001 || index > line.samples-1+0.0001) fail("OpenFOAM returned a sample beyond the line.");
        const auto nearest = qRound(index);
        if (std::abs(index-nearest)>0.0001 || !sampled[nearest].isEmpty()) fail("OpenFOAM returned unexpected line spacing.");
        sampled[nearest] = number(values[1]*(pressureScale>0 ? pressureScale : 1)) + ',' +
            number(std::hypot(values[2], values[3], values[4]));
        if (pressureScale<=0) sampled[nearest] += ',' + number(values[5]);
        ++valid;
    }
    if (!valid) fail("The line did not intersect any saved cells.");
    QByteArray csv = "distance_m,x_m,y_m,z_m,pressure_pa,speed_m_s";
    if (pressureScale<=0) csv += ",water_volume_fraction";
    csv += '\n';
    for (int i=0; i<line.samples; ++i) {
        const auto t = double(i)/(line.samples-1);
        csv += number(i*spacing);
        for (size_t axis=0; axis<line.start.size(); ++axis)
            csv += ',' + number(line.start[axis] + t*(line.end[axis]-line.start[axis]));
        csv += ',' + (sampled[i].isEmpty() ? QByteArray(fieldCount-4, ',') : sampled[i]) + '\n';
    }
    return {csv, valid};
}

#ifdef Q_OS_WIN
bool isOpenFoamPath(const QString& path) {
    static const QRegularExpression unsupported(QStringLiteral("[^!-~]|[;\"']"));
    return !path.contains(unsupported);
}

// FoamWin strips spaces in its fileName parser and uses narrow paths. Keep the
// real case and runtime where the user selected them and give the child an
// equivalent path. Removing the junction must never traverse its target.
class OpenFoamPath {
public:
    explicit OpenFoamPath(const QString& realPath) : path_(QDir::fromNativeSeparators(realPath)) {
        if (isOpenFoamPath(path_)) return;
        const auto full = QDir::toNativeSeparators(path_).toStdWString();
        const DWORD capacity = GetShortPathNameW(full.c_str(), nullptr, 0);
        if (capacity) {
            std::wstring buffer(capacity, L'\0');
            const DWORD length = GetShortPathNameW(full.c_str(), buffer.data(), capacity);
            if (length && length < capacity) {
                const auto shortened = QDir::fromNativeSeparators(QString::fromWCharArray(buffer.data(), length));
                if (isOpenFoamPath(shortened)) {
                    path_ = shortened;
                    return;
                }
            }
        }
        QTemporaryDir staging(QDir::tempPath() + "/fs26-foam-XXXXXX");
        if (!staging.isValid() || !isOpenFoamPath(staging.path()))
            fail("Cannot create an OpenFOAM path alias in " + QDir::tempPath());
        staging.setAutoRemove(false);
        const auto nativeAlias = QDir::toNativeSeparators(staging.path()).toStdWString();
        auto rollback = qScopeGuard([&] { RemoveDirectoryW(nativeAlias.c_str()); });
        const bool unc = full.rfind(L"\\\\", 0) == 0;
        const std::wstring target = unc ? L"\\??\\UNC\\" + full.substr(2) : L"\\??\\" + full;
        struct MountPointHeader {
            DWORD tag;
            WORD dataLength;
            WORD reserved;
            WORD substituteOffset;
            WORD substituteLength;
            WORD printOffset;
            WORD printLength;
        };
        static_assert(sizeof(MountPointHeader) == 16 && offsetof(MountPointHeader, substituteOffset) == 8);
        const auto targetBytes = (target.size() + 1) * sizeof(wchar_t);
        const auto nameBytes = (full.size() + 1) * sizeof(wchar_t);
        if (sizeof(MountPointHeader) + targetBytes + nameBytes > MAXIMUM_REPARSE_DATA_BUFFER_SIZE)
            fail("The OpenFOAM path exceeds the Windows junction limit: " + realPath);
        const MountPointHeader header{IO_REPARSE_TAG_MOUNT_POINT, WORD(8 + targetBytes + nameBytes), 0,
                                      0, WORD(targetBytes - sizeof(wchar_t)), WORD(targetBytes),
                                      WORD(nameBytes - sizeof(wchar_t))};
        QByteArray data(reinterpret_cast<const char*>(&header), sizeof(header));
        data.append(reinterpret_cast<const char*>(target.c_str()), qsizetype(targetBytes));
        data.append(reinterpret_cast<const char*>(full.c_str()), qsizetype(nameBytes));
        const auto dir = CreateFileW(nativeAlias.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (dir == INVALID_HANDLE_VALUE) fail("Cannot open an OpenFOAM path alias for " + realPath);
        DWORD returned = 0;
        const bool created = DeviceIoControl(dir, FSCTL_SET_REPARSE_POINT, data.data(), DWORD(data.size()),
                                             nullptr, 0, &returned, nullptr);
        CloseHandle(dir);
        if (!created) fail("Cannot map an OpenFOAM path alias for " + realPath);
        path_ = staging.path();
        alias_ = nativeAlias;
        rollback.dismiss();
    }

    ~OpenFoamPath() { if (!alias_.empty()) RemoveDirectoryW(alias_.c_str()); }
    OpenFoamPath(const OpenFoamPath&) = delete;
    OpenFoamPath& operator=(const OpenFoamPath&) = delete;
    const QString& path() const { return path_; }

private:
    QString path_;
    std::wstring alias_;
};
#endif

Vec3 bound(const QJsonObject& manifest, const QString& key) {
    const auto values = manifest["bounds_m"].toObject()[key].toArray();
    if (values.size() != 3) fail("Invalid CFD geometry bounds.");
    return {values[0].toDouble(), values[1].toDouble(), values[2].toDouble()};
}

QString utcNow() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

void requireSurface(const QString& text) {
    if (!text.contains("Surface is closed.") || !text.contains("Surface is not self-intersecting"))
        fail("OpenFOAM surfaceCheck did not confirm a closed surface without self-intersections.");
}

// Limit sampling to real files within the selected FS26 case.
QString caseInput(const QDir& root, const QString& relative) {
    const QFileInfo file(root.filePath(relative));
    const auto canonical = file.canonicalFilePath();
    if (!file.isFile() || !canonical.startsWith(root.absolutePath() + '/')) return {};
    return canonical;
}

double samplingPressureScale(const QDir& root) {
    const auto path = caseInput(root, "run.json");
    QFile record(path);
    if (path.isEmpty() || !record.open(QIODevice::ReadOnly) || record.size()>4*1024*1024) return 0;
    const auto conditions=QJsonDocument::fromJson(record.readAll()).object()["conditions"].toObject();
    const auto density=conditions["fluid_density_kg_m3"].toDouble();
    return conditions["solver"]==singlePhaseSolver && positive(density) ? density : 0;
}

QByteArray foamHeader(const QByteArray& object, const QByteArray& type="dictionary", const QByteArray& format="ascii") {
    return "FoamFile { version 2.0; format " + format + "; class " + type + "; object " + object + "; }\n";
}

QByteArray nativeInternalField(const QString& file, int components) {
    const auto raw = readFile(file, 256 * 1024 * 1024);
    if (!QRegularExpression(R"(\bformat\s+binary\s*;)").match(QString::fromLatin1(raw.left(1024))).hasMatch())
        fail("The saved field must use the FS26 binary format.");
    const auto start = raw.indexOf("\ninternalField");
    if (start < 0) fail("The saved field has no internal values.");
    const auto opening = raw.indexOf('(', start);
    const auto semicolon = raw.indexOf(';', start);
    if (semicolon > start && semicolon-start < 180 && (opening<0 || semicolon<opening ||
        raw.mid(start,opening-start).contains("uniform"))) {
        const auto uniform = raw.mid(start,semicolon-start+1).trimmed();
        static const QRegularExpression scalar(R"(^internalField\s+uniform\s+[+\-0-9.eE]+\s*;$)");
        static const QRegularExpression vector(R"(^internalField\s+uniform\s+\([+\-0-9.eE]+\s+[+\-0-9.eE]+\s+[+\-0-9.eE]+\)\s*;$)");
        if ((components == 1 ? scalar : vector).match(QString::fromLatin1(uniform)).hasMatch()) return uniform;
    }
    if (opening <= start || opening-start > 180) fail("Invalid binary internal field.");
    static const QRegularExpression list(R"(^internalField\s+nonuniform\s+List<(scalar|vector)>\s+(\d+)\s*\($)");
    const auto match = list.match(QString::fromLatin1(raw.mid(start+1,opening-start)));
    if (!match.hasMatch() || match.captured(1) != (components == 1 ? "scalar" : "vector"))
        fail("Invalid saved OpenFOAM field type.");
    bool valid = false;
    const auto count = match.captured(2).toLongLong(&valid);
    const auto stride = qint64(components) * 8;
    if (!valid || count < 1 || count > (raw.size()-opening-2)/stride) fail("Invalid field length.");
    const auto stop = opening + 1 + count*stride;
    if (raw.at(stop) != ')' || !raw.mid(stop+1,16).trimmed().startsWith(';')) fail("Invalid field terminator.");
    return raw.mid(start+1,stop-start) + ';';
}

}

QStringList openFoamSamplingTimes(const QString& sourceDirectory) {
    if (sourceDirectory.isEmpty()) return {};
    const auto canonical = QFileInfo(sourceDirectory).canonicalFilePath();
    if (canonical.isEmpty()) return {};
    const QDir root(canonical);
    const auto mesh = QStringLiteral("constant/polyMesh/");
    for (const auto* name : {"points", "faces", "owner", "neighbour", "boundary"})
        if (caseInput(root, mesh + name).isEmpty()) return {};
    const bool singlePhase = samplingPressureScale(root)>0;
    QMap<double, QString> ordered;
    static const QRegularExpression timeName(R"(^[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?$)");
    for (const auto& name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool ok = false;
        const auto time = name.toDouble(&ok);
        if (!ok || !positive(time) || !timeName.match(name).hasMatch()) continue;
        if (!caseInput(root, name + "/p").isEmpty() && !caseInput(root, name + "/U").isEmpty() &&
            (singlePhase || !caseInput(root, name + "/alpha.water").isEmpty())) ordered.insert(time, name);
    }
    return ordered.values();
}

bool validOpenFoamPropellerCurve(const QVector<OpenFoamPropellerPoint>& curve) {
    if (curve.size() < 2 || curve.size() > openFoamMaxPropellerCurvePoints) return false;
    double previous = -std::numeric_limits<double>::infinity();
    bool hasThrust = false;
    for (const auto& [advance, thrust, torque] : curve) {
        if (!std::isfinite(advance) || advance <= previous ||
            !std::isfinite(thrust) || thrust < 0 || !std::isfinite(torque) || torque < 0)
            return false;
        previous = advance;
        hasThrust |= thrust > 0;
    }
    return hasThrust;
}

OpenFoamRun::OpenFoamRun(OpenFoamRequest request, std::shared_ptr<const ModelSnapshot> model,
                         QByteArray snapshotFbm, const QString& sourcePath, QObject& owner)
    : QThread(&owner), request_(std::move(request)), model_(std::move(model)), snapshotFbm_(std::move(snapshotFbm)) {
    if (!model_ || snapshotFbm_.isEmpty() || model_->isCachedPreview() || request_.layerIds.isEmpty())
        fail("OpenFOAM requires a complete calculation snapshot and at least one hull layer.");
    const bool zeroInflow = request_.hullMotion && !request_.propellerDisk;
    if ((zeroInflow ? request_.speedMetresPerSecond != 0 : !positive(request_.speedMetresPerSecond)) ||
        (!request_.singlePhase && !positive(request_.draftMetres)) ||
        !positive(request_.endTimeSeconds) || !positive(request_.timeStepSeconds) ||
        request_.timeStepSeconds > request_.endTimeSeconds)
        fail("Check the OpenFOAM speed, draft, duration and time step.");
    if (request_.fieldIntervalSteps < 1 || (!request_.adaptiveTimeStep &&
        request_.fieldIntervalSteps > std::round(request_.endTimeSeconds / request_.timeStepSeconds)))
        fail("The flow frame interval must be a positive number of steps within the simulation.");
    if (request_.hullMotion) {
        const auto& motion = *request_.hullMotion;
        if (request_.singlePhase || (!request_.meshOnly &&
            (!positive(motion.massKilograms) || !positive(motion.pitchInertiaKilogramMetresSquared))) ||
            !std::all_of(motion.centreOfMassMetres.begin(), motion.centreOfMassMetres.end(),
                         [](double coordinate) { return std::isfinite(coordinate); }))
            fail("Hull motion requires a free surface, positive mass and pitch inertia, and finite centre-of-mass coordinates.");
    }
    if (request_.regularWave) {
        const auto& wave = *request_.regularWave;
        if (!request_.hullMotion || !positive(wave.heightMetres) || !positive(wave.lengthMetres) ||
            wave.heightMetres > wave.lengthMetres / 7 || !std::isfinite(wave.directionDegrees) ||
            std::abs(wave.directionDegrees) > openFoamMaxWaveDirectionDegrees)
            fail("Regular waves require hull motion, a positive height at most one seventh of the wavelength, and a direction within 45 degrees of head seas.");
    }
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    if (request_.propellerDisk && request_.hullMotion && !request_.meshOnly)
        fail("Moving propeller disks require the FS26 reaction extension, unavailable on this platform.");
#endif
    if (request_.propellerDisk) {
        const auto& disk = *request_.propellerDisk;
        if (request_.singlePhase || request_.regularWave ||
            !std::all_of(disk.centreMetres.begin(), disk.centreMetres.end(),
                         [](double coordinate) { return std::isfinite(coordinate); }) ||
            !positive(disk.diameterMetres) || !std::isfinite(disk.hubDiameterMetres) ||
            disk.hubDiameterMetres < 0 || disk.hubDiameterMetres >= disk.diameterMetres ||
            !positive(disk.revolutionsPerMinute))
            fail("Check the propeller centre, diameter, hub and rotation speed.");
        if (disk.curve ? !validOpenFoamPropellerCurve(*disk.curve) :
                !positive(disk.thrustCoefficient) || !std::isfinite(disk.torqueCoefficient) || disk.torqueCoefficient < 0)
            fail("Check the propeller coefficients.");
    }
    if (request_.propellerRpmSearch) {
        const auto [minimum, maximum] = *request_.propellerRpmSearch;
        if (!request_.propellerDisk || request_.hullMotion || !positive(minimum) || !positive(maximum) || minimum >= maximum ||
            request_.propellerDisk->revolutionsPerMinute != minimum)
            fail("Select increasing positive limits for the propeller speed search.");
    }
    if (request_.flowModel != "laminar" && request_.flowModel != "kOmegaSST")
        fail("Unsupported OpenFOAM flow model.");
    if (!positive(request_.waterKinematicViscosity) || (request_.singlePhase && !positive(request_.fluidDensity)))
        fail("Fluid viscosity and density must be positive and finite.");
    if (request_.flowModel == "kOmegaSST" &&
        (!positive(request_.turbulentKineticEnergy) || !positive(request_.specificDissipationRate) ||
         !positive(request_.turbulentKinematicViscosity)))
        fail("SST inlet turbulence values must be positive and finite.");
    if (!std::isfinite(request_.incidenceDegrees) || std::abs(request_.incidenceDegrees) > openFoamMaxIncidenceDegrees ||
        (!request_.singlePhase && request_.incidenceDegrees != 0))
        fail("Incidence must be between -45 and 45 degrees and requires a fully submerged case.");
    if (request_.adaptiveTimeStep &&
        (!positive(request_.maxCourant) || (!request_.singlePhase && !positive(request_.maxAlphaCourant)) ||
         !positive(request_.maxTimeStepSeconds) || request_.maxTimeStepSeconds < request_.timeStepSeconds ||
         request_.maxTimeStepSeconds > request_.endTimeSeconds))
        fail("Adaptive time stepping requires positive Courant limits and a maximum step between the initial step and duration.");

    if (!QDir::isAbsolutePath(request_.installationDirectory) || !QDir::isAbsolutePath(request_.outputDirectory))
        fail("Select absolute paths for the OpenFOAM installation and output directories.");
    runtimeDirectory_.setPath(QFileInfo(request_.installationDirectory).absoluteFilePath());
    if (runtimeDirectory_.exists("OpenFOAM-14/etc/configDict")) runtimeDirectory_.cd("OpenFOAM-14");

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto name = "openfoam-" + id;
    const QDir output(QFileInfo(request_.outputDirectory).absoluteFilePath());
    caseDirectory_ = QDir(output.filePath(name));
    if (!output.exists() || !output.mkdir(name)) fail("Cannot create an isolated OpenFOAM case in " + output.absolutePath());

    QJsonArray layers;
    for (const auto& layer : model_->layers)
        if (request_.layerIds.contains(layer.id)) layers.append(double(layer.id));
    status_ = {
        {"schema_version", 1}, {"run_id", id}, {"created_utc", utcNow()},
        {"model", QJsonObject{{"source", sourcePath}, {"document_id", model_->documentId},
                              {"revision", double(model_->revision)}, {"selected_layer_ids", layers}}},
        {"conditions", QJsonObject{{"speed_m_per_s", request_.speedMetresPerSecond}, {"draft_m", request_.draftMetres},
             {"velocity_m_per_s", QJsonArray{-request_.speedMetresPerSecond, 0, 0}},
             {"end_time_s", request_.endTimeSeconds}, {"time_step_s", request_.timeStepSeconds},
             {"solver", request_.singlePhase ? singlePhaseSolver : freeSurfaceSolver}, {"flow_model", request_.flowModel}, {"water_density_kg_per_m3", 998.2},
             {"water_kinematic_viscosity_m2_s", request_.waterKinematicViscosity},
             {"time_step_mode", request_.adaptiveTimeStep ? "adaptive" : "fixed"},
             {"air_density_kg_per_m3", 1.204}}},
        {"runtime", QJsonObject{{"project_directory", runtimeDirectory_.absolutePath()},
                                {"distribution", foam14::distribution}, {"mode", "serial"}}},
        {"completed_stages", QJsonArray{}}
    };
    auto conditions = status_["conditions"].toObject();
    if (request_.hullMotion) {
        const auto& motion = *request_.hullMotion;
        conditions["hull_motion"] = QJsonObject{
            {"mass_kg", motion.massKilograms},
            {"pitch_inertia_kg_m2", motion.pitchInertiaKilogramMetresSquared},
            {"centre_of_mass_m", QJsonArray{motion.centreOfMassMetres[0], motion.centreOfMassMetres[1], motion.centreOfMassMetres[2]}}};
    }
    if (request_.regularWave) {
        const auto& wave = *request_.regularWave;
        conditions["regular_wave"] = QJsonObject{{"model", "Stokes2"}, {"height_m", wave.heightMetres},
            {"length_m", wave.lengthMetres}, {"direction_deg", wave.directionDegrees}};
    }
    if (request_.singlePhase) {
        conditions.remove("draft_m");
        conditions.remove("water_density_kg_per_m3");
        conditions.remove("air_density_kg_per_m3");
        conditions.remove("water_kinematic_viscosity_m2_s");
        conditions["fluid_density_kg_m3"] = request_.fluidDensity;
        conditions["incidence_deg"] = request_.incidenceDegrees;
        conditions["fluid_kinematic_viscosity_m2_s"] = request_.waterKinematicViscosity;
    }
    if (request_.propellerDisk) {
        const auto& disk = *request_.propellerDisk;
        QJsonObject propeller{{"centre_m", QJsonArray{disk.centreMetres[0], disk.centreMetres[1], disk.centreMetres[2]}},
            {"diameter_m", disk.diameterMetres}, {"hub_diameter_m", disk.hubDiameterMetres}, {"rpm", disk.revolutionsPerMinute}};
        if (disk.curve) {
            QJsonArray points;
            for (const auto& [advance, thrust, torque] : *disk.curve) points.append(QJsonArray{advance, thrust, torque});
            propeller["curve"] = points;
        } else {
            propeller["kt"] = disk.thrustCoefficient;
            propeller["kq"] = disk.torqueCoefficient;
        }
        conditions["propeller_disk"] = propeller;
    }
    if (request_.propellerRpmSearch) {
        const auto [minimum, maximum] = *request_.propellerRpmSearch;
        conditions["propeller_rpm_range"] = QJsonObject{{"minimum_rpm", minimum}, {"maximum_rpm", maximum}};
    }
    if (request_.flowModel == "kOmegaSST") {
        conditions["turbulent_kinetic_energy_m2_s2"] = request_.turbulentKineticEnergy;
        conditions["specific_dissipation_rate_per_s"] = request_.specificDissipationRate;
        conditions["turbulent_kinematic_viscosity_m2_s"] = request_.turbulentKinematicViscosity;
    }
    if (request_.adaptiveTimeStep) {
        conditions["max_courant"] = request_.maxCourant;
        if (!request_.singlePhase) conditions["max_alpha_courant"] = request_.maxAlphaCourant;
        conditions["max_time_step_s"] = request_.maxTimeStepSeconds;
    }
    status_["conditions"] = conditions;
    status_["operation"] = request_.meshOnly ? "mesh" : "solve";
    updateStatus("queued", "geometry_export");
}

OpenFoamRun::OpenFoamRun(OpenFoamSamplingRequest request, QObject& owner)
    : QThread(&owner), sampling_(std::move(request)) {
    const auto* plane = std::get_if<OpenFoamPlane>(&sampling_.geometry);
    const auto* line = std::get_if<OpenFoamLine>(&sampling_.geometry);
    if (!openFoamSamplingTimes(sampling_.sourceDirectory).contains(sampling_.timeDirectory))
        fail("Select a saved OpenFOAM field.");
    if (plane && (plane->axis < 0 || plane->axis > 2 || !std::isfinite(plane->coordinateMetres)))
        fail("Select a valid cutting plane.");
    if (line && (!positive(lineLength(*line)) || line->samples < 2 || line->samples > 2001))
        fail("Select distinct line endpoints and between 2 and 2001 samples.");
    if (!QDir::isAbsolutePath(sampling_.installationDirectory) || !QDir::isAbsolutePath(sampling_.outputDirectory))
        fail("Select absolute paths for the OpenFOAM installation and output directories.");
    runtimeDirectory_.setPath(QFileInfo(sampling_.installationDirectory).absoluteFilePath());
    if (runtimeDirectory_.exists("OpenFOAM-14/etc/configDict")) runtimeDirectory_.cd("OpenFOAM-14");
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString operation = line ? "line" : "slice";
    const auto name = "openfoam-" + operation + '-' + id;
    const QDir output(sampling_.outputDirectory);
    if (!output.exists() || !output.mkdir(name)) fail("Cannot create the sampling output directory.");
    caseDirectory_ = QDir(output.filePath(name));
    const auto time = sampling_.timeDirectory.toDouble();
    status_ = {{"schema_version", 1}, {"run_id", id}, {"created_utc", utcNow()}, {"operation", operation},
               {"source_case", QFileInfo(sampling_.sourceDirectory).canonicalFilePath()}};
    if (line) {
        const auto coordinates=[](const auto& point) { return QJsonArray{point[0], point[1], point[2]}; };
        status_["line"] = QJsonObject{{"start_m", coordinates(line->start)}, {"end_m", coordinates(line->end)},
                                      {"samples", line->samples}, {"length_m", lineLength(*line)}, {"time_s", time}};
    } else {
        status_["slice"] = QJsonObject{{"axis", plane->axis}, {"coordinate_m", plane->coordinateMetres}, {"time_s", time}};
    }
    updateStatus("queued", line ? "custom_line_sampling" : "slice_sampling");
}

OpenFoamRun::~OpenFoamRun() {
    cancel();
    wait();
}

void OpenFoamRun::updateStatus(const QString& state, const QString& stage) {
    status_["state"] = state;
    status_["stage"] = stage;
    status_["updated_utc"] = utcNow();
    const auto path = caseDirectory_.filePath("run.json");
    const auto data = QJsonDocument(status_).toJson();
    // A Windows reader can briefly hold the old file open without delete
    // sharing. Keep the atomic replacement and retry a bounded number of times.
    for (int attempt=0; ; ++attempt) {
        try {
            writeFile(path, data);
            break;
        } catch (const std::exception&) {
            if (attempt==5) throw;
            QThread::msleep(25);
        }
    }
    const QMutexLocker guard(&progressMutex_);
    publishedProgress_ = status_;
}

QJsonObject OpenFoamRun::progress() const {
    const QMutexLocker guard(&progressMutex_);
    return publishedProgress_;
}

void OpenFoamRun::checkCancelled() const {
    if (isInterruptionRequested()) throw Cancelled{};
}

QString OpenFoamRun::runTool(const QString& command, const QString& stage, const QStringList& arguments,
                             const QString& runtimePath, const QString& casePath, const QString& logName,
                             const std::function<void()>& poll) {
    checkCancelled();
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    auto runtimeRoot = runtimePath;
    auto caseRoot = casePath;
    auto workingDirectory = casePath;
    auto toolArguments = arguments;
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    // OpenFOAM filters whitespace and non-ASCII characters out of fileName.
    // chdir resolves symlinks, so use a safe working directory and an explicit
    // -case alias. surfaceCheck accepts only the surface path, without -case.
    std::unique_ptr<QTemporaryDir> aliases;
    const auto alias = [&](const QString& target, const QString& name) {
        static const QRegularExpression unsupported(QStringLiteral("[^!-~]|[;\"']"));
        if (!target.contains(unsupported)) return target;
        if (!aliases) aliases = std::make_unique<QTemporaryDir>("/tmp/fs26-foam-XXXXXX");
        if (!aliases->isValid() || !QFile::link(target, aliases->filePath(name)))
            fail("Cannot create an OpenFOAM path alias for " + target);
        return aliases->filePath(name);
    };
    runtimeRoot = alias(runtimePath, "runtime");
    caseRoot = alias(casePath, "case");
    if (caseRoot != casePath) {
        workingDirectory = aliases->path();
        if (command == "surfaceCheck") {
            toolArguments.last() = QDir(caseRoot).filePath(toolArguments.last());
        } else {
            toolArguments.prepend(caseRoot);
            toolArguments.prepend("-case");
        }
    }
#endif
    const auto bin = runtimeRoot + '/' + foam14::platform() + "/bin";
    const bool liveBlockMesh = command == "fs26BlockMesh";
    const auto executable = liveBlockMesh ? QCoreApplication::applicationDirPath() + "/openfoam/fs26BlockMesh" + foam14::suffix
                                          : bin + '/' + command + foam14::suffix;
    if (!QFileInfo(executable).isExecutable()) fail("Missing OpenFOAM tool: " + executable);
    const auto logPath = caseDirectory_.filePath("logs/" + (logName.isEmpty() ? stage : logName) + ".log");
    auto env = foam14::environment(runtimeRoot,caseRoot);
    if (liveBlockMesh) env.insert("FS26_BLOCK_MESH_PREVIEW", "1");

#ifdef Q_OS_WIN
    struct ProcessJob {
        HANDLE handle = CreateJobObjectW(nullptr, nullptr);
        ~ProcessJob() { if (handle) CloseHandle(handle); }
    } job;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.handle || !SetInformationJobObject(job.handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        fail("Cannot create the OpenFOAM process group.");

#endif
    QProcess process;
    const auto previousWorker = status_["worker_pid"].toInteger();
    const auto restoreWorker = qScopeGuard([&] {
        if (previousWorker) status_["worker_pid"] = previousWorker;
        else status_.remove("worker_pid");
    });
    process.setProgram(executable);
    process.setArguments(toolArguments);
    process.setWorkingDirectory(workingDirectory);
    process.setProcessEnvironment(env);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.setStandardOutputFile(logPath);
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW; });
#endif
    process.start();
    try {
        while (process.state() == QProcess::Starting) {
            process.waitForStarted(50);
            checkCancelled();
        }
        if (process.error() == QProcess::FailedToStart) fail(command + " could not start: " + process.errorString());
        if (process.state() == QProcess::Running) {
            const auto pid = process.processId();
#ifdef Q_OS_WIN
            auto handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION,
                                      FALSE, DWORD(pid));
            if (handle) {
                DWORD exitCode = 0;
                const bool attached = (GetExitCodeProcess(handle, &exitCode) && exitCode != STILL_ACTIVE) ||
                                      AssignProcessToJobObject(job.handle, handle);
                CloseHandle(handle);
                if (!attached) fail("Cannot track the OpenFOAM process group.");
            } else if (!process.waitForFinished(1)) fail("Cannot track the OpenFOAM process.");
#endif
            status_["worker_pid"] = double(pid);
            updateStatus("running", stage);
        }
        while (process.state() != QProcess::NotRunning) {
            checkCancelled();
            if (poll) poll();
            process.waitForFinished(liveBlockMesh ? 8 : 75);
        }
        checkCancelled();
    } catch (...) {
        if (process.state() != QProcess::NotRunning) {
#ifdef Q_OS_WIN
            TerminateJobObject(job.handle, 1);
#endif
            process.kill();
            process.waitForFinished(3000);
        }
        throw;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        fail(command + " failed. See " + logPath);

    QFile log(logPath);
    constexpr qint64 tailSize = 64 * 1024;
    if (!log.open(QIODevice::ReadOnly) || !log.seek(std::max(qint64(0), log.size() - tailSize)))
        fail("Cannot read " + logPath);
    return QString::fromUtf8(log.readAll());
#else
    Q_UNUSED(command);
    Q_UNUSED(stage);
    Q_UNUSED(arguments);
    Q_UNUSED(runtimePath);
    Q_UNUSED(casePath);
    Q_UNUSED(logName);
    Q_UNUSED(poll);
    fail("This OpenFOAM calculation profile requires the native Windows FoamWin 14 runtime.");
#endif
}

void OpenFoamRun::prepareCase(const QJsonObject& manifest) {
    const auto minimum = bound(manifest, "minimum");
    const auto maximum = bound(manifest, "maximum");
    const auto length = maximum.x - minimum.x;
    const auto beam = maximum.y - minimum.y;
    const auto dimensions = manifest["project_dimensions_m"].toObject();
    const bool single = request_.singlePhase;
    const bool moving = request_.hullMotion.has_value() && !request_.meshOnly;
    const auto waterline = single ? (minimum.z + maximum.z)*0.5
        : dimensions["waterline_z"].toDouble() + request_.draftMetres - dimensions["draft"].toDouble();
    if (!positive(length) || !positive(beam) || !std::isfinite(waterline) || waterline <= minimum.z || waterline >= maximum.z)
        fail("The requested draft must put the waterline between the lowest and highest points of the closed hull.");

    // Use the exported SI dimensions. The upstream boundary is on the +X side.
    const double increment = std::pow(10.0, std::floor(std::log10(length)) - 2.0);
    const auto down = [increment](double value) { return std::floor(value / increment) * increment; };
    const auto up = [increment](double value) { return std::ceil(value / increment) * increment; };
    const auto side = std::max(std::abs(minimum.y), std::abs(maximum.y));
    const auto xmin = down(minimum.x - 1.325 * length);
    const auto xmax = up(maximum.x + 1.09 * length);
    const auto ymax = up(side + 2.98 * beam);
    const auto zmin = down(minimum.z - 2.05 * beam);
    const auto zmax = up(maximum.z + 1.36 * beam);
    const bool movingDisk = moving && request_.propellerDisk.has_value();
    QByteArray diskGeometry, diskRefinement, diskModel, diskZones;
    if (request_.propellerDisk) {
        const auto& disk = *request_.propellerDisk;
        const auto [x, y, z] = disk.centreMetres;
        const double radius = disk.diameterMetres / 2;
        const double halfThickness = disk.diameterMetres / 8;
        if (x + halfThickness >= minimum.x || x - halfThickness <= xmin ||
            std::abs(y) + radius >= ymax || z - radius <= zmin || z + radius >= waterline)
            fail("The propeller disk must be fully submerged in the tank and entirely behind the hull.");
        const double spacing = std::max({(xmax - xmin) / 100, 2 * ymax / 28, (zmax - zmin) / 18});
        const auto level = std::ceil(std::log2(spacing * 12 / (disk.diameterMetres - disk.hubDiameterMetres)));
        if (level > 6) fail("The propeller annulus is too narrow for the available mesh refinement.");
        const auto refinement = QByteArray::number(int(std::max(2., level)));
        const auto point = [](double px, double py, double pz) {
            return '(' + number(px) + ' ' + number(py) + ' ' + number(pz) + ')';
        };
        const auto margin = 2 * std::ldexp(spacing, -refinement.toInt());
        diskGeometry = "    diskRegion { type searchableBox; min " +
            point(x - halfThickness - margin, y - radius - margin, z - radius - margin) + "; max " +
            point(x + halfThickness + margin, y + radius + margin, z + radius + margin) + "; }\n";
        diskRefinement = "        diskRegion { mode inside; level " + refinement + "; }\n";
        QByteArray curve;
        if (disk.curve) {
            curve = "    propellerCurve\n    {\n        type table;\n        outOfBounds clamp;\n"
                    "        interpolationScheme linear;\n        values\n        (\n";
            for (const auto& [advance, thrust, torque] : *disk.curve)
                curve += "            (" + number(advance) + " (" + number(thrust) + ' ' + number(torque) + "))\n";
            curve += "        );\n    }\n";
        } else {
            curve = "    propellerCurve constant (" + number(disk.thrustCoefficient) + ' ' +
                    number(disk.torqueCoefficient) + ");\n";
        }
        const QByteArray cylinder = "{\n        type cylinder;\n        zoneType cell;\n        point1 " +
            point(x - halfThickness, y, z) + ";\n        point2 " + point(x + halfThickness, y, z) +
            ";\n        radius " + number(radius) + ";\n    }\n";
        QByteArray modelType = "    type propellerDisk;\n    libs (\"libpropellerDisk.so\");\n";
        QByteArray centre = point(x, y, z);
        QByteArray cellZone = "    cellZone\n    " + cylinder;
        if (movingDisk) {
            const auto [cx, cy, cz] = request_.hullMotion->centreOfMassMetres;
            centre = point(x - cx, y - cy, z - cz);
            modelType = "    type rigidBodyPropellerDisk;\n    libs (\"librigidBodyPropellerDisk.so\");\n    body hull;\n";
            cellZone = "    cellZone fs26DiskCells;\n";
            diskZones = foamHeader("createZonesDict") + "fs26DiskCells\n" + cylinder +
                "fs26DiskPoints\n{\n    type point;\n    fs26DiskCells { zoneType cell; }\n}\n";
        }
        diskModel = foamHeader("fvModels") + "fs26Propeller\n{\n" + modelType +
            "    centre " + centre + ";\n    normal (1 0 0);\n" + cellZone +
            "    n " + number(disk.revolutionsPerMinute / 60) + ";\n    dPropeller " + number(disk.diameterMetres) +
            ";\n    dHub " + number(disk.hubDiameterMetres) + ";\n" + curve + "    log true;\n}\n";
    }
    const auto wave = request_.regularWave;
    const bool waves = wave.has_value() && !request_.meshOnly;
    const bool oblique = wave && wave->directionDegrees != 0;
    const double absorptionStart = minimum.x - 0.3 * length;
    const double depth = waterline - zmin;
    const auto bandY = up(side + 0.8 * beam);
    const auto bandXmin = down(minimum.x - 0.245 * length);
    const auto bandXmax = up(maximum.x + 0.33 * length);
    const double amplitude = wave ? wave->heightMetres / 2 : 0;
    const auto bandZmin = down(waterline - std::max(0.25 * beam, 1.5 * amplitude));
    const auto bandZmax = up(waterline + std::max(0.20 * beam, 1.5 * amplitude));
    if (wave && (amplitude >= depth || bandZmax >= zmax))
        fail("The regular wave must fit between the tank bottom and atmosphere.");
    const auto probeWake = minimum.x - 0.20 * length;
    const auto probeInlet = xmax - 0.05 * (xmax - xmin);
    const auto probeY = side + 0.30 * beam;
    const double probeInterval = request_.adaptiveTimeStep ? request_.endTimeSeconds / 10
        : std::max(request_.timeStepSeconds, request_.endTimeSeconds / 10);
    const std::pair<const char*, double> inputs[] = {
        {"@XMIN@", xmin}, {"@XMAX@", xmax}, {"@YMIN@", -ymax}, {"@YMAX@", ymax},
        {"@ZMIN@", zmin}, {"@ZMAX@", zmax},
        {"@BAND_XMIN@", bandXmin}, {"@BAND_XMAX@", bandXmax},
        {"@BAND_YMIN@", -bandY}, {"@BAND_YMAX@", bandY},
        {"@BAND_ZMIN@", bandZmin}, {"@BAND_ZMAX@", bandZmax},
        {"@SEED_X@", 0.5 * (xmin + xmax)}, {"@SEED_Y@", 0.5 * (maximum.y + ymax)}, {"@SEED_Z@", 0.5 * (zmin + zmax)},
        {"@WATERLINE@", waterline}, {"@FLOW_X@", -request_.speedMetresPerSecond},
        {"@CENTRE_X@", 0.5 * (minimum.x + maximum.x)}, {"@CENTRE_Y@", 0.5 * (minimum.y + maximum.y)},
        {"@PROBE_WAKE@", probeWake}, {"@PROBE_INLET@", probeInlet}, {"@PROBE_Y@", probeY},
        {"@PROFILE_YMIN@", -bandY}, {"@PROFILE_YMAX@", bandY}, {"@PROFILE_Z@", 0.5 * (minimum.z + waterline)},
        {"@ABSORPTION_START@", absorptionStart}, {"@ABSORPTION_LENGTH@", absorptionStart - xmin},
        {"@PROBE_INTERVAL@", probeInterval},
        {"@END_TIME@", request_.endTimeSeconds}, {"@TIME_STEP@", request_.timeStepSeconds},
        {"@WATER_NU@", request_.waterKinematicViscosity},
        {"@TURBULENCE_K@", request_.turbulentKineticEnergy},
        {"@TURBULENCE_OMEGA@", request_.specificDissipationRate},
        {"@TURBULENCE_NUT@", request_.turbulentKinematicViscosity}
    };
    const bool turbulent = request_.flowModel == "kOmegaSST";
    const QByteArray timeControl = request_.adaptiveTimeStep
        ? QByteArray("adjustTimeStep yes;\nmaxCo ") + number(request_.maxCourant) +
          (single ? QByteArray{} : ";\nmaxAlphaCo " + number(request_.maxAlphaCourant)) +
          ";\nmaxDeltaT " + number(request_.maxTimeStepSeconds) + ";"
        : QByteArray("adjustTimeStep no;");
    const auto writeDictionary = [&](const openfoam_case::CaseFile& file) {
        checkCancelled();
        QByteArray data(file.text);
        for (const auto& [token, value] : inputs) data.replace(token, number(value));
        data.replace("@FIELD_INTERVAL_STEPS@", QByteArray::number(request_.fieldIntervalSteps));
        data.replace("@TIME_STEP_CONTROL@", timeControl);
        data.replace("@TURBULENCE_DIV_SCHEMES@", turbulent ?
            "    div(phi,k) Gauss upwind;\n    div(phi,omega) Gauss upwind;\n" : "");
        data.replace("@WALL_DISTANCE@", turbulent ? "\nwallDist { method meshWave; }\n" : "");
        data.replace("@MOMENTUM_FIELDS@", turbulent ? "(U|k|omega).*" : "U.*");
        data.replace("@MOMENTUM_TRANSPORT@", turbulent ?
            "simulationType RAS;\nRAS { model kOmegaSST; turbulence on; }" : "simulationType laminar;");
        const auto section = [&](const QByteArray& begin, const QByteArray& end) {
            const auto first = data.indexOf(begin);
            if (first < 0) return;
            if (single) data.remove(first, data.indexOf(end, first) + end.size() - first);
            else { data.replace(begin, ""); data.replace(end, ""); }
        };
        section("@ALPHA_SOLVER_BEGIN@", "@ALPHA_SOLVER_END@");
        section("@WATER_PROBE_BEGIN@", "@WATER_PROBE_END@");
        data.replace("@SOLVER@", single ? singlePhaseSolver : freeSurfaceSolver);
        data.replace("@WAVE_LIBRARY@", single ? "" : "libs (\"libwaves.so\");\n");
        data.replace("@FORCE_DENSITY@", single ? QByteArray("rho rhoInf; rhoInf ") + number(request_.fluidDensity) + ';' : QByteArray("rho rho;"));
        data.replace("@RESULT_FIELDS@", single ? "(U p)" : "(U p alpha.water)");
        data.replace("@FREE_SURFACE@", single ? "" : "        freeSurface { type isoSurface; isoField alpha.water; isoValue 0.5; interpolate false; }");
        data.replace("@ALPHA_SCHEME@", single ? "" : "    div(phi,alpha) Gauss interfaceCompression vanLeer 1;\n");
        data.replace("@VELOCITY_FLUX@", single ? "phi" : "rhoPhi");
        data.replace("@STRESS_TERM@", single ? "(nuEff*dev2(T(grad(U))))" : "((rho*nuEff)*dev2(T(grad(U))))");
        data.replace("@PRESSURE@", single ? "p" : "p_rgh");
        data.replace("@PRESSURE_DIMENSIONS@", single ? "[0 2 -2 0 0 0 0]" : "[1 -1 -2 0 0 0 0]");
        data.replace("@MOTION_OUTPUT@", moving ? openfoam_case::motionOutput : "");
        data.replace("@OUTER_CORRECTORS@", moving
            ? "nOuterCorrectors 3;\n    correctPhi yes;\n    moveMeshOuterCorrectors yes;"
            : "nOuterCorrectors 1;");
        const auto velocity = QByteArray("uniform (") + number(-request_.speedMetresPerSecond) + " 0 0);";
        const QByteArray waveVelocity("type waveVelocity; value uniform (0 0 0);");
        const QByteArray waveAlpha("type waveAlpha; value uniform 0;");
        const QByteArray fluxPressure("type fixedFluxPressure; value uniform 0;");
        data.replace("@INLET_VELOCITY@", waves ? waveVelocity : moving && !movingDisk
            ? QByteArray("type pressureInletOutletVelocity; value uniform (0 0 0);")
            : QByteArray("type fixedValue; value ") + velocity);
        data.replace("@INLET_PRESSURE@", moving && !waves && !movingDisk ? QByteArray("type fixedValue; value uniform 0;") : fluxPressure);
        data.replace("@INLET_ALPHA@", waves ? waveAlpha : moving && !movingDisk
            ? QByteArray("type waveInletOutlet; inletValueAbove 0; inletValueBelow 1;")
            : QByteArray("type fixedValue; value uniform 0;"));
        data.replace("@TANK_PATCHES@", oblique
            ? "tank { type symmetry; faces ((0 3 2 1)); }\n    sides { type patch; faces ((0 1 5 4) (3 7 6 2)); }"
            : "tank { type symmetry; faces ((0 1 5 4) (3 7 6 2) (0 3 2 1)); }");
        const auto sideBoundary = [oblique](const QByteArray& condition) -> QByteArray {
            return oblique ? "sides { " + condition + " }" : QByteArray{};
        };
        data.replace("@SIDE_VELOCITY@", sideBoundary(waveVelocity));
        data.replace("@SIDE_PRESSURE@", sideBoundary(fluxPressure));
        data.replace("@SIDE_ALPHA@", sideBoundary(waveAlpha));
        data.replace("@SIDE_K@", sideBoundary("type inletOutlet; inletValue $internalField;"));
        data.replace("@SIDE_OMEGA@", sideBoundary("type inletOutlet; inletValue $internalField;"));
        data.replace("@SIDE_NUT@", sideBoundary("type zeroGradient;"));
        if (wave && data.contains("@WAVES@")) {
            // The wave frame has axes -X and -Y. The UI uses +Y for positive headings.
            const auto angle = -qDegreesToRadians(wave->directionDegrees);
            data.replace("@WAVES@", "waves ( Stokes2 { length " + number(wave->lengthMetres) +
                "; depth " + number(depth) + "; amplitude " + number(amplitude) + "; phase 0; angle " +
                number(angle) + "; } );\nscale table ((" + number(-absorptionStart) + " 1) (" + number(-xmin) + " 0));");
        } else {
            data.replace("@WAVES@", "waves ();");
        }
        data.replace("@HULL_VELOCITY@", moving ? "type movingWallVelocity; value uniform (0 0 0);" : "type noSlip;");
        data.replace("@TOP_PRESSURE@", single ? "type zeroGradient;" : "type fixedValue; value uniform 0;");
        data.replace("@TOP_VELOCITY@", single ? "type slip;" : "type pressureInletOutletVelocity; value uniform (0 0 0);");
        data.replace("@DISK_GEOMETRY@", diskGeometry);
        data.replace("@DISK_REFINEMENT@", diskRefinement);
        if (data.contains('@')) fail("Unresolved OpenFOAM dictionary parameter.");
        const QString path = single && QByteArray(file.path)=="0/p_rgh" ? QStringLiteral("0/p") : QString::fromLatin1(file.path);
        writeFile(caseDirectory_.filePath(path), data);
    };
    const QSet<QByteArray> twoPhaseFiles{"0/alpha.water", "system/setWavesDict", "constant/waveProperties",
        "constant/phaseProperties", "constant/physicalProperties.water", "constant/physicalProperties.air", "constant/g", "constant/hRef"};
    for (const auto& file : openfoam_case::files)
        if (!single || !twoPhaseFiles.contains(file.path)) writeDictionary(file);
    if (moving) {
        const auto& motion = *request_.hullMotion;
        QByteArray data(openfoam_case::hullMotion.text);
        data.replace("@MASS@", number(motion.massKilograms));
        // Only the Y rotation is free and product moments are zero. Its
        // inertia is independent of the unused positive diagonal entries.
        data.replace("@PITCH_INERTIA@", number(motion.pitchInertiaKilogramMetresSquared));
        data.replace("@CG_X@", number(motion.centreOfMassMetres[0]));
        data.replace("@CG_Y@", number(motion.centreOfMassMetres[1]));
        data.replace("@CG_Z@", number(motion.centreOfMassMetres[2]));
        data.replace("@MOTION_INNER@", number(0.15 * beam));
        data.replace("@MOTION_OUTER@", number(0.80 * beam));
        if (movingDisk) {
            const auto extension = QDir(QCoreApplication::applicationDirPath()).filePath(
                QString("openfoam/") + propellerReactionLibrary);
            if (!QFile::copy(extension, caseDirectory_.filePath(QString("constant/") + propellerReactionLibrary)))
                fail("Cannot stage the FS26 moving propeller reaction module.");
        }
        data.replace("@DISK_MOTION_LIBRARY@", movingDisk ?
            QByteArray(" \"librigidBodyPropellerDisk.so\" \"$FOAM_CASE/constant/") + propellerReactionLibrary + "\"" :
            QByteArray());
        data.replace("@DISK_MOTION_POINTS@", movingDisk ? "            pointZones (fs26DiskPoints);" : "");
        data.replace("@DISK_REACTION@", movingDisk ?
            "    restraints\n    {\n        propellerReaction { type fs26PropellerReaction; body hull; }\n    }" : "");
        writeFile(caseDirectory_.filePath(openfoam_case::hullMotion.path), data);
    }
    if (movingDisk) writeFile(caseDirectory_.filePath("system/createZonesDict"), diskZones);
    if (!diskModel.isEmpty() && !request_.meshOnly) writeFile(caseDirectory_.filePath("constant/fvModels"), diskModel);
    if (waves) writeDictionary(openfoam_case::waveAbsorption);
    if (single) writeDictionary(openfoam_case::singlePhaseProperties);
    if (turbulent)
        for (const auto& file : openfoam_case::sstFiles) writeDictionary(file);
    auto conditions = status_["conditions"].toObject();
    conditions["field_interval_steps"] = request_.fieldIntervalSteps;
    if (!request_.adaptiveTimeStep)
        conditions["field_interval_s"] = request_.fieldIntervalSteps * request_.timeStepSeconds;
    if (single) conditions["section_z_m"] = waterline;
    else {
        conditions["waterline_z_m"] = waterline;
        conditions["water_density_kg_m3"] = 998.2;
        if (!request_.meshOnly) conditions["phase_initialization"] = "setWaves";
        conditions["phase_outlet_boundary"] = "waveInletOutlet";
        if (wave) {
            auto regularWave = conditions["regular_wave"].toObject();
            regularWave["depth_m"] = depth;
            regularWave["absorption_start_x_m"] = absorptionStart;
            conditions["regular_wave"] = regularWave;
        }
    }
    status_["conditions"] = conditions;
    auto preview = status_["mesh_preview"].toObject();
    preview["domain"] = QJsonArray{xmin, -ymax, zmin, xmax, ymax, zmax};
    preview["refinement"] = QJsonArray{bandXmin, -bandY, bandZmin, bandXmax, bandY, bandZmax};
    status_["mesh_preview"] = preview;
}

QJsonObject OpenFoamRun::extractForces(const QDir& directory) const {
    const QString source = "postProcessing/hullForces/0/forces.dat";
    QFile input(directory.filePath(source));
    if (!input.open(QIODevice::ReadOnly)) fail("OpenFOAM did not produce the hull force time series.");
    const QString csv = "results/forces.csv";
    if (!QDir().mkpath(directory.filePath("results"))) fail("Cannot create the OpenFOAM results directory.");
    QSaveFile output(directory.filePath(csv));
    output.setDirectWriteFallback(false);
    const QByteArray header = "time_s,pressure_fx_N,pressure_fy_N,pressure_fz_N,viscous_fx_N,viscous_fy_N,viscous_fz_N,"
                              "pressure_mx_Nm,pressure_my_Nm,pressure_mz_Nm,viscous_mx_Nm,viscous_my_Nm,viscous_mz_Nm,streamwise_force_N\n";
    if (!output.open(QIODevice::WriteOnly) || output.write(header) != header.size())
        fail("Cannot create the OpenFOAM force CSV.");
    double previousTime = -1;
    qsizetype count = 0;
    while (!input.atEnd()) {
        checkCancelled();
        const auto line = input.readLine(4096).trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        auto numbers = line;
        numbers.replace('(', ' ').replace(')', ' ');
        const auto columns = numbers.simplified().split(' ');
        if (columns.size() != 13) fail("Unexpected OpenFOAM force record.");
        double values[13];
        for (qsizetype i = 0; i < columns.size(); ++i) {
            bool ok = false;
            values[i] = columns[i].toDouble(&ok);
            if (!ok || !std::isfinite(values[i])) fail("Invalid OpenFOAM force value.");
        }
        if (values[0] < 0 || values[0] <= previousTime) fail("OpenFOAM force times are out of order.");
        previousTime = values[0];
        const auto streamwise = -values[1] - values[4];
        if (!std::isfinite(streamwise)) fail("Invalid OpenFOAM streamwise force.");
        const auto row = columns.join(',') + ',' + number(streamwise) + '\n';
        if (output.write(row) != row.size()) fail("Cannot write the OpenFOAM force CSV.");
        ++count;
    }
    const auto allowedStep = request_.adaptiveTimeStep ? request_.maxTimeStepSeconds : request_.timeStepSeconds;
    if (input.error() != QFileDevice::NoError || count < 2 ||
        std::abs(previousTime - request_.endTimeSeconds) > allowedStep * 0.51)
        fail("The hull force time series is incomplete.");
    checkCancelled();
    if (!output.commit()) fail("Cannot publish the OpenFOAM force CSV.");
    return {{"force_source", source}, {"force_csv", csv}, {"samples", double(count)},
            {"end_time_s", previousTime},
            {"streamwise_direction", request_.incidenceDegrees == 0 ? "-FS26 X" : "-case X"}};
}

QJsonObject OpenFoamRun::extractPropulsion(const QDir& directory, double endTime) const {
    const QString source = "postProcessing/fs26Propeller/0/propellerDisk.dat";
    QFile disk(directory.filePath(source));
    QFile hull(directory.filePath("results/forces.csv"));
    if (!disk.open(QIODevice::ReadOnly) || !hull.open(QIODevice::ReadOnly))
        fail("OpenFOAM did not produce the propeller and hull load histories.");
    hull.readLine(4096);
    const QString csv = "results/propulsion.csv";
    QSaveFile output(directory.filePath(csv));
    output.setDirectWriteFallback(false);
    const QByteArray header = "time_s,thrust_N,hull_resistance_N,net_axial_force_N,reaction_torque_Nm,advance_ratio\n";
    if (!output.open(QIODevice::WriteOnly) || output.write(header) != header.size())
        fail("Cannot create the OpenFOAM propulsion CSV.");

    const auto& curve = request_.propellerDisk->curve;
    const QString coefficientsCsv = "results/propeller-coefficients.csv";
    QSaveFile coefficients(directory.filePath(coefficientsCsv));
    const QByteArray coefficientHeader = "time_s,advance_ratio,corrected_advance_ratio,kt,kq,outside_curve\n";
    if (curve && (!coefficients.open(QIODevice::WriteOnly) || coefficients.write(coefficientHeader) != coefficientHeader.size()))
        fail("Cannot create the OpenFOAM propeller coefficient CSV.");
    const auto outsideCurve = [&curve](double advance) {
        // Allow for the native log's printed precision at the endpoints.
        const auto slack = 2e-6 * std::max({1., std::abs(advance), std::abs(curve->front().advanceRatio),
                                          std::abs(curve->back().advanceRatio)});
        return advance < curve->front().advanceRatio - slack || advance > curve->back().advanceRatio + slack;
    };
    const double windowStart = std::nextafter(0.75 * endTime, 0.);
    qsizetype samples = 0, tailSamples = 0, outsideSamples = 0, outsideTail = 0;
    double lastTime = -1, tailStart = 0;
    double previousThrust = 0, previousResistance = 0;
    double thrustIntegral = 0, resistanceIntegral = 0, peakNet = 0;
    bool loaded = false;
    while (!disk.atEnd()) {
        checkCancelled();
        auto line = disk.readLine(4096).trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        line.replace('(', ' ').replace(')', ' ');
        const auto columns = line.simplified().split(' ');
        if (columns.size() != 16) fail("Unexpected OpenFOAM propulsion record.");
        std::array<double, 16> values;
        for (size_t i = 0; i < values.size(); ++i) {
            bool ok = false;
            values[i] = columns[qsizetype(i)].toDouble(&ok);
            if (!ok || !std::isfinite(values[i])) fail("Invalid OpenFOAM propulsion value.");
        }
        auto force = hull.readLine(4096).trimmed().split(',');
        // The hull function object can write the initial load before the
        // first momentum equation has evaluated the disk source.
        if (samples == 0 && values[0] > 0 && force.size() == 14 && force.front().toDouble() == 0)
            force = hull.readLine(4096).trimmed().split(',');
        if (force.size() != 14) fail("Unexpected OpenFOAM hull load record.");
        const double time = force.front().toDouble();
        if (time <= lastTime || std::abs(time - values[0]) > 2e-6 * time)
            fail("The propeller and hull load times do not agree.");
        // The native integral is the fluid's reaction on the disk. Hull
        // resistance is positive downstream, so the net +X load is T - R.
        const double thrust = values[10];
        const double resistance = force.back().toDouble();
        const double net = thrust - resistance;
        const auto row = force.front() + ',' + number(thrust) + ',' + number(resistance) + ',' +
                         number(net) + ',' + number(values[13]) + ',' + number(values[2]) + '\n';
        if (output.write(row) != row.size()) fail("Cannot write the OpenFOAM propulsion CSV.");
        if (curve) {
            const bool outside = outsideCurve(values[2]) || outsideCurve(values[3]);
            outsideSamples += outside;
            outsideTail += outside && time >= windowStart;
            const auto coefficientRow = force.front() + ',' + number(values[2]) + ',' + number(values[3]) + ',' +
                number(values[6]) + ',' + number(values[7]) + ',' + QByteArray::number(int(outside)) + '\n';
            if (coefficients.write(coefficientRow) != coefficientRow.size())
                fail("Cannot write the OpenFOAM propeller coefficient CSV.");
        }
        if (time >= windowStart) {
            if (tailSamples == 0) tailStart = time;
            else {
                thrustIntegral += (previousThrust + thrust) * (time - lastTime) / 2;
                resistanceIntegral += (previousResistance + resistance) * (time - lastTime) / 2;
            }
            peakNet = std::max(peakNet, std::abs(net));
            ++tailSamples;
        }
        lastTime = time;
        previousThrust = thrust;
        previousResistance = resistance;
        loaded |= thrust > 0;
        ++samples;
    }
    if (disk.error() != QFileDevice::NoError || !hull.atEnd() || samples < 2 || (!loaded && !outsideTail))
        fail("The propeller history is incomplete or the disk develops no thrust. Check its position and diameter.");
    if (!output.commit()) fail("Cannot publish the OpenFOAM propulsion CSV.");
    if (curve && !coefficients.commit()) fail("Cannot publish the OpenFOAM propeller coefficient CSV.");

    constexpr double tolerance = 0.05;
    QJsonObject result{{"source", source}, {"csv", csv}, {"samples", double(samples)},
        {"window_samples", double(tailSamples)}, {"tolerance_fraction", tolerance}, {"balance", "insufficient"}};
    if (tailSamples >= 4) {
        const auto meanThrust = thrustIntegral / (lastTime - tailStart);
        const auto meanResistance = resistanceIntegral / (lastTime - tailStart);
        result["window_start_s"] = tailStart;
        result["window_end_s"] = lastTime;
        result["mean_thrust_N"] = meanThrust;
        result["mean_resistance_N"] = meanResistance;
        result["mean_net_N"] = meanThrust - meanResistance;
        result["peak_net_N"] = peakNet;
        result["balance"] = positive(meanThrust) && positive(meanResistance) &&
            peakNet <= tolerance * std::max(meanThrust, meanResistance) ? "balanced" : "unbalanced";
    }
    if (curve) {
        result["coefficients_csv"] = coefficientsCsv;
        result["outside_curve_samples"] = outsideSamples;
        result["outside_curve_window_samples"] = outsideTail;
        if (outsideTail) result["balance"] = "curve_out_of_range";
    }
    return result;
}

void OpenFoamRun::searchPropellerRpm(const QString& runtimePath) {
    constexpr auto stage = "propeller_rpm_search";
    constexpr int limit = 8;
    constexpr double resolution = 0.1;
    const auto [minimum, maximum] = *request_.propellerRpmSearch;
    const QString modelPath = "constant/fvModels";
    const auto initialModel = readFile(caseDirectory_.filePath(modelPath));
    const QByteArray initialSpeed = "\n    n " + number(minimum / 60) + ';';
    QJsonArray trials;
    QJsonObject search{{"limit", limit}, {"resolution_rpm", resolution}};
    QJsonObject bestForces, bestPropulsion;
    std::unique_ptr<QTemporaryDir> bestCase;
    double bestScore = std::numeric_limits<double>::infinity();
    double bestRpm = 0;
    QString bestLog;
    const auto modelAt = [&](double rpm) {
        auto dictionary = initialModel;
        return dictionary.replace(initialSpeed, "\n    n " + number(rpm / 60) + ';');
    };
    const auto solve = [&](double rpm) {
        checkCancelled();
        auto trial = std::make_unique<QTemporaryDir>(caseDirectory_.filePath("rpm-trial-XXXXXX"));
        if (!trial->isValid()) fail("Cannot create a propeller speed trial directory.");
        const QDir trialDirectory(trial->path());
        for (const QString& input : {QString("0"), QString("constant"), QString("system")}) {
            QDirIterator files(caseDirectory_.filePath(input), QDir::Files | QDir::NoSymLinks,
                               QDirIterator::Subdirectories);
            while (files.hasNext()) {
                checkCancelled();
                const auto source = files.next();
                const auto destination = trialDirectory.filePath(caseDirectory_.relativeFilePath(source));
                if (!trialDirectory.mkpath(QFileInfo(destination).absolutePath()) || !QFile::copy(source, destination))
                    fail("Cannot copy the starting files for a propeller speed trial.");
            }
        }
        writeFile(trialDirectory.filePath(modelPath), modelAt(rpm));
        const auto trialNumber = trials.size() + 1;
        const auto log = QString("rpm-trial-%1").arg(trialNumber);
        search["trial"] = trialNumber;
        search["current_rpm"] = rpm;
        search["current_log"] = "logs/" + log + ".log";
        status_["propeller_rpm_search"] = search;
        updateStatus("running", stage);
#ifdef Q_OS_WIN
        const OpenFoamPath casePath(trial->path());
        const auto solverLog = runTool("foamRun", stage, {}, runtimePath, casePath.path(), log);
#else
        const auto solverLog = runTool("foamRun", stage, {}, runtimePath, trial->path(), log);
#endif
        if (!solverLog.trimmed().endsWith("End"))
            fail("OpenFOAM did not finish the propeller speed trial. See logs/" + log + ".log.");
        const auto forces = extractForces(trialDirectory);
        auto propulsion = extractPropulsion(trialDirectory, forces["end_time_s"].toDouble());
        const auto evidence = QString("rpm-trials/%1/").arg(trialNumber);
        if (!caseDirectory_.mkpath(evidence)) fail("Cannot create the propeller trial evidence directory.");
        auto trialRecord = propulsion;
        trialRecord["force_source"] = forces["force_source"];
        for (const auto* field : {"source", "csv", "force_source", "coefficients_csv"}) {
            const auto relative = trialRecord[field].toString();
            if (relative.isEmpty()) continue;
            const auto target = evidence + QFileInfo(relative).fileName();
            // Both native histories and the aligned CSV are retained for every trial.
            if (!QFile::copy(trialDirectory.filePath(relative), caseDirectory_.filePath(target)))
                fail("Cannot retain the propeller trial load histories.");
            trialRecord[field] = target;
        }
        trialRecord["rpm"] = rpm;
        trialRecord["log"] = search["current_log"];
        trials.append(trialRecord);
        search["trials"] = trials;
        status_["propeller_rpm_search"] = search;
        updateStatus("running", stage);

        const auto scale = std::max(propulsion["mean_thrust_N"].toDouble(), propulsion["mean_resistance_N"].toDouble());
        const auto score = positive(scale) && propulsion.contains("peak_net_N") && propulsion["balance"] != "curve_out_of_range"
            ? propulsion["peak_net_N"].toDouble() / scale : std::numeric_limits<double>::infinity();
        if (!bestCase || propulsion["balance"] == "balanced" || score < bestScore) {
            bestCase = std::move(trial);
            bestScore = score;
            bestRpm = rpm;
            bestForces = forces;
            bestPropulsion = propulsion;
            bestLog = search["current_log"].toString();
        }
        return propulsion;
    };
    const auto outcome = [](const QJsonObject& point) { return point["balance"].toString(); };
    const auto net = [](const QJsonObject& point) { return point["mean_net_N"].toDouble(); };
    const auto brackets = [&](const QJsonObject& low, const QJsonObject& high) {
        return net(low) != 0 && net(high) != 0 && std::signbit(net(low)) != std::signbit(net(high));
    };
    double lowRpm = minimum, highRpm = maximum;
    auto low = solve(lowRpm);
    QString result = outcome(low);
    if (result == "unbalanced") {
        auto high = solve(highRpm);
        result = outcome(high);
        if (result == "unbalanced") {
            result = net(low) == 0 || net(high) == 0 ? "unsteady" : "no_bracket";
            if (brackets(low, high)) {
                result = "limit_reached";
                while (trials.size() < limit && highRpm - lowRpm > resolution) {
                    const auto rpm = lowRpm + (highRpm - lowRpm) / 2;
                    const auto midpoint = solve(rpm);
                    const auto balance = outcome(midpoint);
                    if (balance != "unbalanced") {
                        result = balance;
                        break;
                    }
                    if (net(midpoint) == 0) {
                        result = "unsteady";
                        break;
                    }
                    if (brackets(low, midpoint)) {
                        highRpm = rpm;
                    } else {
                        low = midpoint;
                        lowRpm = rpm;
                    }
                }
            }
        }
    }
    checkCancelled();
    const QDir selected(bestCase->path());
    const auto publish = [&](const QString& relative) {
        if (!caseDirectory_.mkpath(QFileInfo(caseDirectory_.filePath(relative)).absolutePath()) ||
            !QDir().rename(selected.filePath(relative), caseDirectory_.filePath(relative)))
            fail("Cannot publish the selected propeller trial output: " + relative);
    };
    for (const auto& name : selected.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool isTime = false;
        const auto time = name.toDouble(&isTime);
        if (isTime && positive(time)) publish(name);
    }
    for (const auto& name : QDir(selected.filePath("postProcessing")).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        publish("postProcessing/" + name);
    publish("results");
    if (!QFile::copy(caseDirectory_.filePath(bestLog), caseDirectory_.filePath("logs/solve.log")))
        fail("Cannot publish the selected propeller trial log.");
    writeFile(caseDirectory_.filePath(modelPath), modelAt(bestRpm));
    auto conditions = status_["conditions"].toObject();
    auto disk = conditions["propeller_disk"].toObject();
    disk["rpm"] = bestRpm;
    conditions["propeller_disk"] = disk;
    status_["conditions"] = conditions;
    status_["results"] = bestForces;
    status_["propulsion"] = bestPropulsion;
    search.remove("current_rpm");
    search.remove("current_log");
    search.remove("trial");
    search["outcome"] = result;
    search["selected_rpm"] = bestRpm;
    status_["propeller_rpm_search"] = search;
}

QJsonObject OpenFoamRun::extractMotion() const {
    const QString source = "postProcessing/hullMotion/0/hull.dat";
    QFile input(caseDirectory_.filePath(source));
    if (!input.open(QIODevice::ReadOnly | QIODevice::Text)) fail("Cannot read the OpenFOAM hull motion history.");
    QByteArray csv = "time_s,heave_m,pitch_deg,heave_velocity_m_s\n";
    const double initialZ = request_.hullMotion->centreOfMassMetres[2];
    double previousTime = -1;
    int samples = 0;
    while (!input.atEnd()) {
        checkCancelled();
        auto line = input.readLine(4096).simplified();
        if (line.isEmpty() || line.startsWith('#')) continue;
        const auto fields = line.replace('(', ' ').replace(')', ' ').simplified().split(' ');
        std::array<double, 13> row{};
        if (fields.size() != row.size()) fail("OpenFOAM returned an incomplete hull motion sample.");
        for (size_t column = 0; column < row.size(); ++column) {
            bool valid = false;
            row[column] = fields[column].toDouble(&valid);
            if (!valid || !std::isfinite(row[column])) fail("OpenFOAM returned a non-finite hull motion sample.");
        }
        if (row[0] < 0 || row[0] <= previousTime) fail("OpenFOAM returned unordered hull motion times.");
        previousTime = row[0];
        // CofR.E() maps world to body. Its Y angle is positive for
        // bow-up motion in the FS26 frame where the bow points along +X.
        csv += number(row[0]) + ',' + number(row[3]-initialZ) + ',' + number(row[5]) + ',' + number(row[9]) + '\n';
        ++samples;
    }
    if (input.error() != QFile::NoError || previousTime <= 0 || samples < 2) fail("OpenFOAM did not publish the hull motion history.");
    const QString output = "results/motion.csv";
    writeFile(caseDirectory_.filePath(output), csv);
    return {{"source", source}, {"csv", output}, {"samples", samples}};
}

void OpenFoamRun::runSampling() {
    const auto* line = std::get_if<OpenFoamLine>(&sampling_.geometry);
    const QString stage = line ? "custom_line_sampling" : "slice_sampling";
    const QString function = line ? "fs26Line" : "fs26Slice";
    try {
        updateStatus("running", stage);
        const QDir source(status_["source_case"].toString());
        const double pressureScale=samplingPressureScale(source);
        const QByteArray fieldNames=pressureScale>0 ? "(U p)" : "(U p alpha.water)";
        QTemporaryDir inputs(caseDirectory_.filePath("input-XXXXXX"));
        if (!inputs.isValid() || !caseDirectory_.mkpath("logs")) fail("Cannot prepare the sampling directory.");
        const QDir scratch(inputs.path());
        const auto mesh = QStringLiteral("constant/polyMesh/");
        if (!scratch.mkpath(mesh)) fail("Cannot prepare the sampling mesh.");
        for (const auto* name : {"points", "faces", "owner", "neighbour", "boundary"}) {
            checkCancelled();
            QString relative = mesh + name;
            if (QLatin1String(name)=="points") {
                const auto movingPoints = sampling_.timeDirectory + "/polyMesh/points";
                if (source.exists(movingPoints)) relative = movingPoints;
                status_["mesh_points_source"] = relative;
            }
            const auto file = caseInput(source, relative);
            if (file.isEmpty() || !QFile::copy(file, scratch.filePath(mesh + name))) fail("Cannot read the saved OpenFOAM mesh.");
        }
        // Cell sampling uses internal values. Recreate simple patch fields and
        // run from our own dictionaries so the source case remains read-only.
        const auto boundary = readFile(scratch.filePath(mesh + "boundary"));
        if (boundary.contains('#')) fail("Unsupported directive in saved mesh boundaries.");
        QByteArray patchFields;
        struct Patch { const char* name; const char* type; bool required = true; };
        const Patch patches[] = {
            {"inlet", "patch"}, {"outlet", "patch"}, {"atmosphere", "patch"}, {"tank", "symmetry"}, {"hull", "wall"},
            {"sides", "patch", false}
        };
        const auto definitions = QString::fromLatin1(boundary);
        for (const auto& [name, type, required] : patches) {
            const QRegularExpression patch(QStringLiteral(R"(\b%1\s*\{\s*type\s+%2\s*;)")
                                           .arg(QString::fromLatin1(name),QString::fromLatin1(type)));
            if (!patch.match(definitions).hasMatch()) {
                if (required) fail("The mesh does not have the FS26 OpenFOAM boundaries.");
                continue;
            }
            patchFields += QByteArray(name) + " { type " + (QByteArray(type)=="symmetry" ? "symmetry" : "zeroGradient") + "; }\n";
        }
        struct Field { const char* name; const char* units; int components; };
        const Field fields[] = {{"p", pressureScale>0 ? "[0 2 -2 0 0 0 0]" : "[1 -1 -2 0 0 0 0]", 1}, {"U", "[0 1 -1 0 0 0 0]", 3},
                                {"alpha.water", "[0 0 0 0 0 0 0]", 1}};
        for (const auto& field : fields) {
            if (pressureScale>0 && QByteArray(field.name)=="alpha.water") continue;
            checkCancelled();
            const auto relative = sampling_.timeDirectory + '/' + field.name;
            const auto file = caseInput(source, relative);
            const auto header = foamHeader(field.name, field.components == 1 ? "volScalarField" : "volVectorField", "binary");
            writeFile(scratch.filePath(relative), header + "dimensions " + field.units + ";\n" +
                      nativeInternalField(file, field.components) + "\nboundaryField\n{\n" + patchFields + "}\n");
        }
        writeFile(scratch.filePath("system/controlDict"), foamHeader("controlDict") +
                  "application foamRun; startFrom startTime; startTime 0; stopAt endTime; endTime 1; "
                  "deltaT 1; writeControl timeStep; writeInterval 1; writeFormat binary; runTimeModifiable false;\n");
        writeFile(scratch.filePath("system/fvSolution"), foamHeader("fvSolution") + "solvers {}\n");
        writeFile(scratch.filePath("system/fvSchemes"), foamHeader("fvSchemes") +
                  "gradSchemes { default Gauss linear; } interpolationSchemes { default linear; }\n");
        QByteArray dictionary;
        if (line) {
            const auto vector = [](const auto& xyz) { return '(' + number(xyz[0]) + ' ' + number(xyz[1]) + ' ' + number(xyz[2]) + ')'; };
            dictionary = R"dict(
fs26Line
{
    type sets;
    libs ("libsampling.so");
    writeControl writeTime;
    setFormat raw;
    fields @FIELDS@;
    interpolationScheme cell;
    sets
    {
        line
        {
            type lineUniform;
            axis distance;
            start )dict" + vector(line->start) + "; end " + vector(line->end) + "; nPoints " +
                QByteArray::number(line->samples) + ";\n        }\n    }\n}\n";
        } else {
            const auto& plane = std::get<OpenFoamPlane>(sampling_.geometry);
            std::array<QByteArray,3> point{"0", "0", "0"}, normal{"0", "0", "0"};
            point[plane.axis] = number(plane.coordinateMetres);
            normal[plane.axis] = "1";
            const auto vector = [](const auto& xyz) { return '(' + xyz[0] + ' ' + xyz[1] + ' ' + xyz[2] + ')'; };
            dictionary = R"dict(
fs26Slice
{
    type surfaces;
    libs ("libsampling.so");
    writeControl writeTime;
    surfaceFormat vtk;
    formatOptions { vtk { format ascii; } }
    fields @FIELDS@;
    interpolationScheme cellPoint;
    surfaces { slice { type cutPlane; interpolate false; point )dict" + vector(point) +
                "; normal " + vector(normal) + "; } }\n}\n";
        }
        dictionary.replace("@FIELDS@",fieldNames);
        const auto dictionaryPath = "system/" + function;
        writeFile(scratch.filePath(dictionaryPath), foamHeader(function.toLatin1()) + dictionary);
#ifdef Q_OS_WIN
        const OpenFoamPath casePath(scratch.absolutePath()), runtimePath(runtimeDirectory_.absolutePath());
        const auto sampleRoot=runtimePath.path(), sampleCase=casePath.path();
#else
        const auto sampleRoot=runtimeDirectory_.absolutePath(), sampleCase=scratch.absolutePath();
#endif
        const auto log = runTool("foamPostProcess", stage,
            {"-dict", dictionaryPath, "-time", sampling_.timeDirectory, "-fields", QString::fromLatin1(fieldNames)},
            sampleRoot, sampleCase);
        if (!log.trimmed().endsWith("End")) fail("OpenFOAM did not finish sampling.");
        checkCancelled();
        const QDir results(scratch.filePath("postProcessing/" + function + '/' + sampling_.timeDirectory));
        if (line) {
            const auto files = results.entryList({"*.xy"}, QDir::Files);
            if (files.size() != 1) fail("The line did not intersect any saved cells.");
            const auto [csv, valid] = lineCsv(readFile(results.filePath(files.front())), *line, pressureScale);
            writeFile(caseDirectory_.filePath("line.csv"), csv);
            auto metadata = status_["line"].toObject();
            metadata["valid_samples"] = valid;
            metadata["csv"] = "line.csv";
            status_["line"] = metadata;
        } else {
            const auto vtk = results.filePath("slice.vtk");
            const auto data = readFile(vtk, 128 * 1024 * 1024);
            static const QRegularExpression nonempty(R"((?:^|\n)POLYGONS\s+[1-9][0-9]*\s+)");
            if (!nonempty.match(QString::fromLatin1(data)).hasMatch() || !data.contains("CELL_DATA"))
                fail("The cutting plane did not intersect any saved cells.");
            checkCancelled();
            writeFile(caseDirectory_.filePath("slice.vtk"), data);
            QJsonObject flowFields{{"time_s", sampling_.timeDirectory.toDouble()},
                                   {"surfaces", QJsonObject{{"slice", "slice.vtk"}}}};
            if (pressureScale>0) flowFields["pressure_scale_pa"] = pressureScale;
            status_["flow_fields"] = flowFields;
        }
        status_["completed_stages"] = QJsonArray{stage};
        updateStatus("completed", stage);
    } catch (const Cancelled&) {
        updateStatus("cancelled", stage);
    } catch (const std::exception& error) {
        status_["error"] = QString::fromUtf8(error.what());
        updateStatus("failed", stage);
    }
}

void OpenFoamRun::run() {
    if (!sampling_.sourceDirectory.isEmpty()) {
        runSampling();
        return;
    }
    QString stage = "geometry_export";
    const auto beginStage = [&](const QString& next) {
        stage = next;
        checkCancelled();
        updateStatus("running", stage);
    };
    const auto completeStage = [&] {
        auto done = status_["completed_stages"].toArray();
        done.append(stage);
        status_["completed_stages"] = done;
    };
    const auto publishMesh = [&](const QString& id, const QString& path) {
        auto preview = status_["mesh_preview"].toObject();
        auto surfaces = preview["surfaces"].toObject();
        surfaces[id] = path;
        preview["surfaces"] = surfaces;
        preview["latest_surface"] = id;
        if (id == "background" || id == "hull" || preview["live"].toObject()["stage"] == id)
            preview.remove("live");
        status_["mesh_preview"] = preview;
        updateStatus("running", stage);
    };
    const auto previewError = [&](const QString& id, const std::exception& error) {
        auto errors = status_["mesh_preview_errors"].toObject();
        errors[id] = QString::fromUtf8(error.what());
        status_["mesh_preview_errors"] = errors;
    };
    const auto publishLive = [&](const QString& id, const QString& path, const QString& iteration, qint64 workerPid) {
        auto preview = status_["mesh_preview"].toObject();
        preview["live"] = QJsonObject{{"stage", id}, {"time", iteration}, {"path", path},
                                       {"worker_pid", workerPid}};
        status_["mesh_preview"] = preview;
        updateStatus("running", stage);
    };
    try {
        beginStage(stage);
        auto modelStatus = status_["model"].toObject();
        modelStatus["snapshot_fbm"] = "model/snapshot.fbm";
        const auto hash = QString::fromLatin1(snapshotSha256(snapshotFbm_));
        writeFile(caseDirectory_.filePath("model/snapshot.fbm"), snapshotFbm_);
        snapshotFbm_.clear();
        modelStatus["snapshot_fbm_sha256"] = hash;
        status_["model"] = modelStatus;
        const auto surfacePreview = [&](const QByteArray& facets, bool complete) {
            checkCancelled();
            try {
                const QString partial = QString::number(facets.size() / 50);
                const QString path = complete ? QStringLiteral("meshPreview/surface.vtk") :
                    "meshPreview/live/surface_" + partial + ".vtk";
                writeFile(caseDirectory_.filePath(path), hullSurfaceVtk(facets));
                if (complete) publishMesh("surface", path);
                else publishLive("surface", path, {}, 0);
            } catch (const std::exception& error) {
                previewError("surface", error);
            }
        };
        const auto exportResult = document::writeCfdGeometry(*model_, request_.layerIds, directory(), hash,
                                                              request_.incidenceDegrees, surfacePreview,
                                                              request_.draftMetres, request_.singlePhase,
                                                              request_.hullMotion.has_value(),
                                                              request_.regularWave ? request_.regularWave->heightMetres : 0);
        model_.reset();
        const auto manifest = QJsonDocument::fromJson(readFile(exportResult["geometry_manifest"].toString())).object();
        const auto checks = manifest["checks"].toObject();
        status_["geometry"] = QJsonObject{{"manifest", "cfd_geometry/geometry_manifest.json"}, {"checks", checks}};
        if (manifest.contains("preparation")) {
            auto preview=status_["mesh_preview"].toObject();
            preview["preparation"]=manifest["preparation"];
            status_["mesh_preview"]=preview;
        }
        if (!checks["passed"].toBool()) fail("FS26 surface preflight failed. See cfd_geometry/geometry_manifest.json.");
        completeStage();

        beginStage("case_setup");
        if (!QDir().mkpath(caseDirectory_.filePath("constant/geometry")) ||
            !QFile::copy(exportResult["geometry"].toString(), caseDirectory_.filePath("constant/geometry/hull.stl")))
            fail("Cannot stage the hull surface in the OpenFOAM case.");
        if (!QDir().mkpath(caseDirectory_.filePath("logs"))) fail("Cannot create the OpenFOAM log directory.");
        prepareCase(manifest);
        completeStage();

        beginStage("surface_check");
#ifdef Q_OS_WIN
        const OpenFoamPath casePath(directory()), runtimePath(runtimeDirectory_.absolutePath());
        const auto commandCasePath = casePath.path(), commandRuntimePath = runtimePath.path();
#else
        const auto commandCasePath = directory(), commandRuntimePath = runtimeDirectory_.absolutePath();
#endif
        const auto execute = [&](const QString& command, const QStringList& arguments = {}) {
            return runTool(command, stage, arguments, commandRuntimePath, commandCasePath);
        };
        const QStringList vtkOptions{"-noInternal", "-noPointValues", "-noFunctionObjects", "-ascii", "-fields", "()"};
        const QStringList hullPatches{"-excludePatches", "(inlet outlet tank atmosphere sides)"};
        const auto convertPreview = [&](const QString& id, const QString& time) {
            const bool background = id == "background";
            const QString patch = background ? "allPatches" : "hull";
            QStringList arguments = vtkOptions;
            arguments += background ? QStringList{"-constant", "-allPatches"} :
                QStringList{"-time", time, "-useTimeName"} + hullPatches;
            runTool("foamToVTK", stage, arguments, commandRuntimePath, commandCasePath, "preview_" + id);
            const auto source = caseDirectory_.filePath("VTK/" + patch + '/' + patch + '_' +
                                                       (background ? "0" : time) + ".vtk");
            const auto target = "meshPreview/" + id + ".vtk";
            if (!QDir().mkpath(caseDirectory_.filePath("meshPreview")) || QFileInfo(source).size() <= 0 ||
                !QFile::rename(source, caseDirectory_.filePath(target)))
                fail("Cannot publish mesh preview " + id);
            publishMesh(id, target);
        };
        requireSurface(execute("surfaceCheck", {"-checkSelfIntersection", "constant/geometry/hull.stl"}));
        const auto surfaceLog = QString::fromUtf8(readFile(caseDirectory_.filePath("logs/surface_check.log")));
        const auto build = QRegularExpression(R"((?:^|\n)Build\s*:\s*(14-\S+))").match(surfaceLog);
        if (!build.hasMatch()) fail("The selected runtime did not report an OpenFOAM Foundation 14 build.");
        auto runtime = status_["runtime"].toObject();
        runtime["build"] = build.captured(1);
        if (request_.hullMotion && request_.propellerDisk && !request_.meshOnly &&
            build.captured(1) != QString::fromLatin1(extensionFoamBuild))
            fail("The FS26 moving propeller reaction module requires FoamWin build " + QString::fromLatin1(extensionFoamBuild) + '.');
        status_["runtime"] = runtime;
        completeStage();

        const auto restoreMesh = [&](const QJsonObject& inputs, const QJsonObject& runtimeInputs) {
            const QDir output(request_.outputDirectory);
            for (const auto& entry : output.entryInfoList({"openfoam-*"},
                    QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot, QDir::Time)) {
                checkCancelled();
                const QDir source(entry.absoluteFilePath());
                const auto installed = caseDirectory_.filePath(polyMeshPath);
                QTemporaryDir scratch(caseDirectory_.filePath(".reuse-XXXXXX"));
                if (!scratch.isValid()) return false;
                const auto pending = scratch.filePath("polyMesh");
                try {
                    const auto previous = QJsonDocument::fromJson(readFile(source.filePath("run.json"))).object();
                    const auto previousMesh = previous["mesh"].toObject();
                    const auto previousRuntime = previous["runtime"].toObject();
                    if (previous["operation"] != "mesh" || previous["state"] != "completed" ||
                        !previousMesh["standard_passed"].toBool() ||
                        !previous["completed_stages"].toArray().contains("extended_mesh_check") ||
                        previousRuntime["build"] != runtime["build"] ||
                        previousRuntime["project_directory"] != runtime["project_directory"] ||
                        meshInputHashes(source) != inputs)
                        continue;

                    const auto manifest = previous["mesh_cache"].toObject();
                    const bool legacy = manifest.isEmpty();
                    if (!legacy && (manifest["inputs"].toObject() != inputs ||
                                    manifest["runtime"].toObject() != runtimeInputs))
                        continue;
                    beginStage("mesh_reuse");
                    const QDir previousMeshDirectory(source.filePath(polyMeshPath));
                    if (!QDir().mkpath(pending)) fail("Cannot stage the saved OpenFOAM mesh.");
                    for (const auto& name : previousMeshDirectory.entryList(QDir::Files | QDir::NoSymLinks)) {
                        checkCancelled();
                        if (!QFile::copy(previousMeshDirectory.filePath(name), QDir(pending).filePath(name)))
                            fail("Cannot copy saved mesh file " + name);
                    }
                    const auto copiedHashes = meshFileHashes(QDir(pending));
                    if (!legacy && manifest["files"].toObject() != copiedHashes)
                        fail("The saved OpenFOAM mesh has changed.");
                    if (!QDir().rename(pending, installed)) fail("Cannot install the saved OpenFOAM mesh.");
                    if (legacy) {
                        auto restoreOnFailure = qScopeGuard([&] {
                            if (!QDir().rename(installed, pending))
                                QDir(installed).removeRecursively();
                        });
                        const auto log = execute("checkMesh", {"-constant"});
                        if (!log.contains("Mesh OK.")) fail("The saved OpenFOAM mesh did not pass validation.");
                        restoreOnFailure.dismiss();
                    }
                } catch (const std::exception& error) {
                    if (QFileInfo::exists(installed)) throw;
                    previewError("mesh_reuse", error);
                    continue;
                }

                status_["reused_mesh_case"] = entry.fileName();
                for (const auto* id : {"background", "refined"}) {
                    const auto path = QString("meshPreview/") + id + ".vtk";
                    const QFileInfo file(source.filePath(path));
                    if (file.size() > 0 && file.isFile() && !file.isSymLink() &&
                        QDir().mkpath(caseDirectory_.filePath("meshPreview")) &&
                        QFile::copy(file.absoluteFilePath(), caseDirectory_.filePath(path)))
                        publishMesh(id, path);
                }
                completeStage();
                return true;
            }
            return false;
        };
        QJsonObject meshInputs, meshRuntime;
        try {
            meshInputs = meshInputHashes(caseDirectory_);
            meshRuntime = meshRuntimeHashes(runtimeDirectory_);
        } catch (const std::exception& error) {
            previewError("mesh_reuse", error);
        }
        const bool reused = !request_.meshOnly && !meshInputs.isEmpty() && !meshRuntime.isEmpty() &&
            restoreMesh(meshInputs, meshRuntime);
        const auto generateMesh = [&] {
            beginStage("background_mesh");
            const auto liveDirectory = caseDirectory_.filePath("meshPreview/live");
            const bool previewAvailable = build.captured(1) == extensionFoamBuild &&
                QFileInfo(QCoreApplication::applicationDirPath() + "/openfoam/fs26BlockMesh" + foam14::suffix).isFile() &&
                QDir().mkpath(liveDirectory);
            bool liveSucceeded = false;
            if (previewAvailable) {
                const auto rawPath = QDir(liveDirectory).filePath("background.raw");
                const auto cleanup = qScopeGuard([&] {
                    QFile::remove(rawPath);
                    QFile::remove(QDir(liveDirectory).filePath("background.seen"));
                });
                qsizetype lastCount = 0;
                const auto pollBackground = [&] {
                    try {
                        constexpr int recordSize = 13 * sizeof(float);
                        QFile stream(rawPath);
                        if (!stream.open(QIODevice::ReadOnly)) return;
                        const auto count = stream.size() / recordSize;
                        if (count <= lastCount || count > 20000) return;
                        const auto bytes = stream.read(count * recordSize);
                        if (bytes.size() != count * recordSize) return;
                        const auto step = QString::number(count);
                        const auto path = "meshPreview/live/background_" + step + ".vtk";
                        writeFile(caseDirectory_.filePath(path), backgroundSurfaceVtk(bytes));
                        lastCount = count;
                        publishLive("background", path, step, status_["worker_pid"].toInteger());
                    } catch (const std::exception& error) {
                        previewError("background", error);
                    }
                };
                try {
                    runTool("fs26BlockMesh", stage, {}, commandRuntimePath, commandCasePath, {}, pollBackground);
                    liveSucceeded = true;
                } catch (const std::exception& error) {
                    checkCancelled();
                    previewError("background", error);
                    QFile::rename(caseDirectory_.filePath("logs/background_mesh.log"),
                                  caseDirectory_.filePath("logs/background_mesh_live.log"));
                    auto preview = status_["mesh_preview"].toObject();
                    preview.remove("live");
                    status_["mesh_preview"] = preview;
                }
            }
            if (!liveSucceeded) execute("blockMesh");
            try {
                convertPreview("background", {});
            } catch (const std::exception& error) {
                previewError("background", error);
            }
            completeStage();
            beginStage("hull_mesh");
            const auto retireTimes = [&](double before, const QStringList& keep) {
                bool removed = true;
                static const QRegularExpression meshTime(R"(^[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?$)");
                for (const auto& name : caseDirectory_.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
                    if (!meshTime.match(name).hasMatch() || keep.contains(name)) continue;
                    const auto time = name.toDouble();
                    if (time > 0 && time < before)
                        removed = QDir(caseDirectory_.filePath(name)).removeRecursively() && removed;
                }
                for (const auto& name : caseDirectory_.entryList({"actualPatchDisplacement_*.obj"}, QDir::Files | QDir::NoSymLinks)) {
                    const auto time = name.mid(24, name.size() - 28).toDouble();
                    if (time > 0 && time < before) QFile::remove(caseDirectory_.filePath(name));
                }
                return removed;
            };
            const auto previewDict = caseDirectory_.filePath("system/snappyPreviewDict");
            const auto storage = QStorageInfo(directory());
            const auto runMesher = [&](bool liveMeshing) {
                SnappyMeshWrites writes(caseDirectory_.filePath("logs/hull_mesh.log"));
                QStringList snappyOptions{"-noOverwrite"};
                const auto removeDict = qScopeGuard([&] { if (liveMeshing) QFile::remove(previewDict); });
                if (liveMeshing) {
                    auto dict = readFile(caseDirectory_.filePath("system/snappyHexMeshDict"));
                    dict += "\ndebugFlags (mesh);\n";
                    writeFile(previewDict, dict);
                    snappyOptions += {"-dict", "system/snappyPreviewDict"};
                }
                bool refinementAttempted = false;
                double retiredThrough = 0;
                const auto pollMeshes = [&] {
                    const auto mesherPid = status_["worker_pid"].toInteger();
                    for (const auto& frame : writes.read()) {
                        if (!mesherPid || frame.time == writes.snapped) continue;
                        try {
                            const bool refinement = frame.stage == "refined";
                            const auto patch = refinement ? "changedFaces" : "hull";
                            // FoamWin can translate bytes in its legacy binary VTK stream on Windows.
                            QStringList options = vtkOptions + QStringList{"-time", frame.time, "-useTimeName"};
                            options += refinement ? QStringList{"-faceSet", patch} : hullPatches;
                            runTool("foamToVTK", stage, options, commandRuntimePath, commandCasePath, "preview_live");
                            const auto name = QString("%1_%2.vtk").arg(patch, frame.time);
                            const auto source = caseDirectory_.filePath(QString("VTK/%1/%2").arg(patch, name));
                            const auto target = "meshPreview/live/" + name;
                            if (!QDir().mkpath(caseDirectory_.filePath("meshPreview/live")) ||
                                QFileInfo(source).size() <= 0 || !QFile::rename(source, caseDirectory_.filePath(target)))
                                fail("Cannot publish an OpenFOAM mesh iteration.");
                            publishLive(frame.stage, target, frame.time, mesherPid);
                        } catch (const std::exception& error) {
                            previewError("live", error);
                        }
                    }
                    if (!refinementAttempted && !writes.refined.isEmpty()) {
                        refinementAttempted = true;
                        try {
                            convertPreview("refined", writes.refined);
                        } catch (const std::exception& error) {
                            previewError("refined", error);
                        }
                    }
                    // The most recent writes may still be open or be reused by the mesher.
                    if (liveMeshing && writes.previousTime > retiredThrough &&
                        retireTimes(writes.previousTime, {writes.refined, writes.snapped, writes.motion}))
                        retiredThrough = writes.previousTime;
                };
                runTool("snappyHexMesh", stage, snappyOptions, commandRuntimePath, commandCasePath, {}, pollMeshes);
                pollMeshes();
                if (writes.refined.isEmpty() || writes.snapped.isEmpty() || writes.refined == writes.snapped)
                    fail("OpenFOAM did not report both completed mesh writes.");
                if (!retireTimes(std::numeric_limits<double>::infinity(), {writes.refined, writes.snapped}))
                    fail("Cannot retire the temporary OpenFOAM mesh iterations.");
                return std::pair{writes.refined, writes.snapped};
            };
            std::pair<QString, QString> meshTimes;
            {
                const auto cleanCancelled = qScopeGuard([&] {
                    if (meshTimes.first.isEmpty()) retireTimes(std::numeric_limits<double>::infinity(), {});
                });
                if (storage.isReady() && storage.bytesAvailable() >= 192ll * 1024 * 1024) {
                    try {
                        meshTimes = runMesher(true);
                    } catch (const std::exception& error) {
                        previewError("live", error);
                        checkCancelled();
                        if (!retireTimes(std::numeric_limits<double>::infinity(), {})) throw;
                        QFile::rename(caseDirectory_.filePath("logs/hull_mesh.log"),
                                      caseDirectory_.filePath("logs/hull_mesh_live.log"));
                        QFile::remove(caseDirectory_.filePath("meshPreview/refined.vtk"));
                        auto preview = status_["mesh_preview"].toObject();
                        auto surfaces = preview["surfaces"].toObject();
                        surfaces.remove("refined");
                        preview["surfaces"] = surfaces;
                        preview["latest_surface"] = surfaces.contains("background") ? "background" : "surface";
                        preview.remove("live");
                        status_["mesh_preview"] = preview;
                    }
                }
                if (meshTimes.first.isEmpty()) meshTimes = runMesher(false);
            }
            // Keep meshing time directories out of the solver and sampling timelines.
            QTemporaryDir retired(caseDirectory_.filePath(".mesh-XXXXXX"));
            const auto refinedMesh = caseDirectory_.filePath(meshTimes.first);
            const auto snappedMesh = caseDirectory_.filePath(meshTimes.second);
            const auto constantMesh = caseDirectory_.filePath(polyMeshPath);
            if (!retired.isValid() || !QDir().rename(refinedMesh, retired.filePath("refined")) ||
                !QDir().rename(constantMesh, retired.filePath("background")))
                fail("Cannot retire the intermediate OpenFOAM mesh.");
            if (!QDir().rename(snappedMesh + "/polyMesh", constantMesh)) {
                if (!QDir().rename(retired.filePath("background"), constantMesh)) retired.setAutoRemove(false);
                fail("Cannot install the snapped OpenFOAM mesh.");
            }
            if (!QDir().rename(snappedMesh, retired.filePath("snapped")))
                fail("Cannot retire the OpenFOAM meshing time directory.");
            retired.remove();
            completeStage();
        };
        if (!reused) generateMesh();

        if (request_.hullMotion && request_.propellerDisk && !request_.meshOnly) {
            beginStage("propeller_zone");
            execute("createZones");
            completeStage();
        }

        beginStage("mesh_preview");
        try {
            execute("foamToVTK", QStringList{"-time", "0"} + vtkOptions + hullPatches);
            const QString path = "VTK/hull/hull_0.vtk";
            if (QFileInfo(caseDirectory_.filePath(path)).size() <= 0)
                fail("OpenFOAM did not publish the hull mesh.");
            publishMesh("hull", path);
        } catch (const std::exception& error) {
            previewError("hull", error);
        }
        completeStage();

        beginStage("mesh_check");
        const auto meshLog = execute("checkMesh");
        const bool standardPassed = meshLog.contains("Mesh OK.");
        const auto count = QRegularExpression(R"((?:^|\n)\s*cells:\s*(\d+))").match(meshLog);
        if (!count.hasMatch()) fail("OpenFOAM checkMesh did not report the mesh cell count.");
        QJsonObject mesh{{"cells", count.captured(1).toDouble()}, {"standard_passed", standardPassed}, {"log", "logs/mesh_check.log"}};
        const auto angle=QRegularExpression(R"(Mesh non-orthogonality Max:\s*([\d.eE+-]+))").match(meshLog);
        const auto skew=QRegularExpression(R"(Max skewness =\s*([\d.eE+-]+))").match(meshLog);
        if (angle.hasMatch()) mesh["max_non_orthogonality_deg"]=angle.captured(1).toDouble();
        if (skew.hasMatch()) mesh["max_skewness"]=skew.captured(1).toDouble();
        status_["mesh"] = mesh;
        completeStage();

        beginStage("extended_mesh_check");
        const auto publishCheckSurfaces = [&](bool finished) {
            auto preview = status_["mesh_preview"].toObject();
            auto files = preview["surfaces"].toObject();
            bool changed = false;
            for (const auto* name : {"concaveCells", "concaveFaces", "warpedFaces", "skewFaces", "nonOrthoFaces"}) {
                if (files.contains(name)) continue;
                const auto path = QString("postProcessing/checkMesh/constant/%1.vtk").arg(name);
                const auto absolute = caseDirectory_.filePath(path);
                if (QFileInfo(absolute).size() <= 0) continue;
                if (!finished) {
#ifdef Q_OS_WIN
                    // A result is ready once checkMesh has released its write handle.
                    const auto native = QDir::toNativeSeparators(absolute);
                    const auto handle = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (handle == INVALID_HANDLE_VALUE) continue;
                    CloseHandle(handle);
#else
                    continue;
#endif
                }
                files[name] = path;
                changed = true;
            }
            if (!changed) return;
            preview["surfaces"] = files;
            status_["mesh_preview"] = preview;
            updateStatus("running", stage);
        };
        const auto extended = runTool("checkMesh", stage,
            {"-constant", "-allTopology", "-allGeometry", "-writeSurfaces", "-surfaceFormat", "vtk"},
            commandRuntimePath, commandCasePath, {}, [&] { publishCheckSurfaces(false); });
        publishCheckSurfaces(true);
        mesh["extended_passed"] = extended.contains("Mesh OK.");
        mesh["extended_log"] = "logs/extended_mesh_check.log";
        const auto failures = QRegularExpression(R"(Failed (\d+) mesh checks?\.)").match(extended);
        const auto concave = QRegularExpression(R"(Concave cells .*number of cells:\s*(\d+))").match(extended);
        if (failures.hasMatch()) mesh["extended_failed_checks"] = failures.captured(1).toInt();
        if (concave.hasMatch()) mesh["concave_cells"] = concave.captured(1).toInt();
        status_["mesh"] = mesh;
        completeStage();
        if (!standardPassed) fail("OpenFOAM checkMesh failed. See logs/mesh_check.log.");

        if (!request_.meshOnly && !request_.singlePhase) {
            beginStage("initial_fields");
            execute("setWaves");
            completeStage();
        }
        if (request_.meshOnly) {
            checkCancelled();
            if (!meshInputs.isEmpty() && !meshRuntime.isEmpty()) {
                try {
                    status_["mesh_cache"] = QJsonObject{{"inputs", meshInputs}, {"runtime", meshRuntime},
                        {"files", meshFileHashes(QDir(caseDirectory_.filePath(polyMeshPath)))}};
                } catch (const std::exception& error) {
                    previewError("mesh_reuse", error);
                }
            }
            updateStatus("completed", "mesh_preview");
            return;
        }
        if (request_.propellerRpmSearch) {
            beginStage("propeller_rpm_search");
            searchPropellerRpm(commandRuntimePath);
            completeStage();
        } else {
            beginStage("solve");
            const auto solverLog = execute("foamRun");
            if (!solverLog.trimmed().endsWith("End")) fail("OpenFOAM did not finish normally. See logs/solve.log.");
            completeStage();

            beginStage("force_extraction");
            const auto forces = extractForces(caseDirectory_);
            status_["results"] = forces;
            if (request_.hullMotion) status_["motion"] = extractMotion();
            if (request_.propellerDisk)
                status_["propulsion"] = extractPropulsion(caseDirectory_, forces["end_time_s"].toDouble());
            completeStage();
        }
        beginStage("flow_fields");
        try {
            execute("foamPostProcess", {"-dict", "system/flowVisualisation",
                                        "-noZero", "-fields", request_.singlePhase ? "(U p)" : "(U p alpha.water)"});
            const auto directoryName = QStringLiteral("postProcessing/fs26Fields");
            const QDir fields(caseDirectory_.filePath(directoryName));
            const auto times = fields.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            QMap<double, QJsonObject> ordered;
            for (const auto& name : times) {
                bool validTime = false;
                const auto time = name.toDouble(&validTime);
                if (!validTime || !positive(time)) continue;
                QJsonObject surfaceFiles;
                for (const auto* surface : openfoam_case::surfaces) {
                    const auto relative = directoryName + '/' + name + '/' + surface + ".vtk";
                    if (QFileInfo(caseDirectory_.filePath(relative)).size() > 0) surfaceFiles[surface] = relative;
                }
                if (surfaceFiles.contains("hull"))
                    ordered.insert(time, {{"time_s", time}, {"surfaces", surfaceFiles}});
            }
            if (ordered.isEmpty()) fail("OpenFOAM did not publish a hull pressure surface.");
            QJsonArray frames;
            for (const auto& frame : ordered) frames.append(frame);
            auto published = ordered.last();
            published["frames"] = frames;
            if (request_.singlePhase) published["pressure_scale_pa"] = request_.fluidDensity;
            status_["flow_fields"] = published;
            completeStage();
        } catch (const std::exception& exception) {
            // Force extraction is already complete. Preserve it if sampling fails.
            status_["flow_fields_error"] = QString::fromUtf8(exception.what());
        }
        if (status_.contains("flow_fields")) {
            beginStage("line_sampling");
            try {
                execute("foamPostProcess", {"-dict", "system/lineSampling", "-latestTime", "-noZero", "-fields", "(U)"});
                const QDir profiles(caseDirectory_.filePath("postProcessing/flowProfile"));
                const auto times = profiles.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
                if (times.size() == 1) {
                    const auto relative = "postProcessing/flowProfile/" + times.front() + "/line.xy";
                    if (QFileInfo(caseDirectory_.filePath(relative)).size() > 0) status_["line_profile"] = relative;
                }
                completeStage();
            } catch (const std::exception&) {
                checkCancelled();
            }
        }
        checkCancelled();
        updateStatus("completed", stage);
    } catch (const Cancelled&) {
        status_["state"] = "cancelled";
    } catch (const std::exception& exception) {
        status_["state"] = "failed";
        status_["error"] = QString::fromUtf8(exception.what());
    }
    snapshotFbm_.clear();
    model_.reset();
    if (status_["state"] != "completed") {
        try {
            updateStatus(status_["state"].toString(), stage);
        } catch (const std::exception& exception) {
            status_["state"] = "failed";
            status_["status_write_error"] = QString::fromUtf8(exception.what());
        }
    }
}

}
