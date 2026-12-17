// SPDX-License-Identifier: GPL-2.0-or-later
#include "cfd_geometry.h"
#include "core/model_exchange.h"
#include "core/snapshot_sha256.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtMath>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <vector>

namespace fs::document {
namespace {
using Face = std::array<quint32, 3>;

struct Edge {
    quint32 firstFace;
    int uses = 0;
    int direction = 0;
};

Vec3 readVector(const char* data) {
    Vec3 point;
    for (double* coordinate : {&point.x, &point.y, &point.z}) {
        const auto bits = qFromLittleEndian<quint32>(data);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        if (!std::isfinite(value)) throw std::runtime_error("Non-finite CFD STL coordinate or normal");
        *coordinate = value;
        data += sizeof(value);
    }
    return point;
}

Vec3 difference(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x}; }
double dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
QJsonArray coordinates(Vec3 point) { return {point.x, point.y, point.z}; }

void rotateStlFacets(char* bytes, qsizetype size, double yawDegrees) {
    const double yaw = qDegreesToRadians(yawDegrees);
    const double cosine = std::cos(yaw), sine = std::sin(yaw);
    // Each facet stores a normal followed by three vertices. Rotation about
    // the model origin applies equally to all four vectors.
    for (qsizetype offset = 0; offset < size; offset += 50) {
        for (qsizetype component = 0; component < 48; component += 12) {
            auto* vector = bytes + offset + component;
            const auto point = readVector(vector);
            const float x = float(cosine*point.x - sine*point.y);
            const float y = float(sine*point.x + cosine*point.y);
            quint32 bits;
            std::memcpy(&bits, &x, sizeof(bits));
            qToLittleEndian(bits, vector);
            std::memcpy(&bits, &y, sizeof(bits));
            qToLittleEndian(bits, vector + sizeof(bits));
        }
    }
}

// Only the OpenFOAM copy may be capped. Keep every perimeter vertex so
// that the replacement shares the exact binary STL edges with the shell.
using Segment = std::pair<quint32,quint32>;
using Edges = std::map<Segment,Edge>;

bool horizontalPatch(const Edges& edges, const std::vector<Vec3>& points,
                     bool deck, double minZ, std::vector<Face>& result) {
    std::map<quint32,quint32> next;
    for (const auto& [ends, edge] : edges) {
        if (edge.uses!=1) continue;
        auto [a,b]=ends;
        if (points[a].z<=minZ || points[b].z<=minZ) return false;
        if (edge.direction>0) std::swap(a,b);
        if (!next.emplace(a,b).second) return false;
    }
    if (next.size()<3 || next.size()>1024) return false;
    std::vector<quint32> ring;
    auto i=next.begin()->first;
    while (next.count(i)) {
        ring.push_back(i);
        auto j=next.at(i);
        next.erase(i);
        i=j;
    }
    if (i!=ring.front() || !next.empty()) return false;
    const auto turn=[&](auto a,auto b,auto c) {
        return cross(difference(points[b],points[a]),difference(points[c],points[a])).z;
    };
    // Reject self-crossing outlines, including a vertex on a distant edge.
    const auto touches=[&](auto a,auto b,auto c) {
        const auto p=points[a],q=points[b],r=points[c];
        return turn(a,b,c)==0 && (r.x-p.x)*(r.x-q.x)<=0 && (r.y-p.y)*(r.y-q.y)<=0;
    };
    double area=0;
    const auto n=ring.size();
    for (size_t k=0;k<n;++k) {
        const auto a=ring[k],b=ring[(k+1)%n];
        area+=turn(ring[0],a,b);
        for (size_t j=0;j<n;++j) {
            const auto c=ring[j],d=ring[(j+1)%n];
            if (c!=a && c!=b && touches(a,b,c)) return false;
            if (turn(a,b,c)*turn(a,b,d)<0 && turn(c,d,a)*turn(c,d,b)<0) return false;
        }
    }
    if (area<=0) return false;
    // Clip positive ears, preferring wide ones over narrow slivers.
    while (ring.size()>=3) {
        const auto count=ring.size();
        size_t best=count;
        double score=0;
        Face triangle{};
        for (size_t k=0;k<count;++k) {
            const auto a=ring[(k+count-1)%count],b=ring[k],c=ring[(k+1)%count];
            const auto ab=difference(points[a],points[b]),bc=difference(points[b],points[c]);
            const double quality=turn(a,b,c)/(dot(ab,ab)+dot(bc,bc));
            if (!(quality>score)) continue;
            if (std::any_of(ring.begin(),ring.end(),[&](auto v) {
                return v!=a && v!=b && v!=c && turn(a,b,v)>=0 && turn(b,c,v)>=0 && turn(c,a,v)>=0;
            })) continue;
            best=k; score=quality;
            triangle=deck ? Face{a,b,c} : Face{c,b,a};
        }
        if (best==count) return false;
        result.push_back(triangle);
        ring.erase(ring.begin()+best);
    }
    return true;
}

void appendFacet(QByteArray& bytes, Vec3 a, Vec3 b, Vec3 c) {
    auto normal=cross(difference(b,a),difference(c,a));
    const double length=std::sqrt(dot(normal,normal));
    char record[50]{};
    auto out=record;
    for (auto p : {Vec3{normal.x/length,normal.y/length,normal.z/length},a,b,c}) {
        for (float value : {float(p.x),float(p.y),float(p.z)}) {
            quint32 bits;
            std::memcpy(&bits,&value,4);
            qToLittleEndian(bits,out);
            out+=4;
        }
    }
    bytes.append(record,50);
}

struct SurfacePreparation {
    double waterline, waveHeight;
    bool submerged, moving;
    QJsonObject marks;
    QByteArray candidate;
};

void prepareSurface(const std::vector<Vec3>& vertices,const std::vector<Face>& faces,
                    const Edges& edges, Vec3 low, Vec3 high, SurfacePreparation& job, bool repairable) {
    QJsonArray open, collapsed, multiple;
    const auto mark=[&](QJsonArray& lines,quint32 a,quint32 b) {
        if (lines.size()<8192) lines.append(QJsonArray{coordinates(vertices[a]),coordinates(vertices[b])});
    };
    bool keel=false;
    for (const auto& [ends,edge] : edges) {
        const auto [a,b]=ends;
        if (edge.uses==1) mark(open,a,b);
        if (edge.uses>2) {
            mark(multiple,a,b);
            if (vertices[a].y==0 && vertices[b].y==0 && vertices[a].z==low.z && vertices[b].z==low.z)
                keel=true;
        }
    }
    Edges floor;
    QByteArray clean(84,0);
    int removed=0;
    for (const auto& f:faces) {
        const auto a=vertices[f[0]],b=vertices[f[1]],c=vertices[f[2]];
        const auto normal=cross(difference(b,a),difference(c,a));
        if (dot(normal,normal)==0) {
            for (int k=0;k<3;++k) mark(collapsed,f[k],f[(k+1)%3]);
            ++removed;
            continue;
        }
        if (keel && a.z==low.z && b.z==low.z && c.z==low.z) {
            for (int k=0;k<3;++k) {
                const auto x=f[k],y=f[(k+1)%3];
                auto& e=floor[std::minmax(x,y)];
                ++e.uses;
                e.direction+=x<y?1:-1;
            }
        } else appendFacet(clean,a,b,c);
    }
    job.marks={{"boundary_edges",open},{"degenerate_triangles",collapsed},{"non_manifold_edges",multiple}};
    if (!repairable) return;
    std::vector<Face> patch;
    if (keel) {
        // Never fill a hole on the wet side. Require a single flat footprint
        // whose complete perimeter already joins the rest of the shell.
        for (const auto& [key,e] : floor)
            if (e.uses==1 && edges.at(key).uses!=2) return;
        if (!horizontalPatch(floor,vertices,false,-std::numeric_limits<double>::infinity(),patch)) return;
    }
    const int bottom=int(patch.size());
    if (!open.isEmpty()) {
        const double height=high.z-low.z;
        const double tolerance=std::max(1e-6,height*0.0001);
        const double margin=(job.moving ? 0.1 : 0.01)*height+job.waveHeight;
        if (job.submerged) {
            job.marks["blocked"]="submerged";
            return;
        }
        if (!(height>0) || !(job.waterline>low.z)) return;
        for (const auto& [key,e]:edges) {
            if (e.uses==1 && std::min(vertices[key.first].z,vertices[key.second].z)<=job.waterline+margin) {
                job.marks["blocked"]="waterline";
                return;
            }
        }
        if (!horizontalPatch(edges,vertices,true,high.z-tolerance,patch)) return;
    }
    if (!removed && patch.empty()) return;
    for (auto f:patch) appendFacet(clean,vertices[f[0]],vertices[f[1]],vertices[f[2]]);
    if (clean.size()==84) return;
    qToLittleEndian<quint32>((clean.size()-84)/50,clean.data()+80);
    job.candidate=std::move(clean);
    job.marks["deck_faces"]=int(patch.size())-bottom;
    job.marks["bottom_faces"]=bottom;
    job.marks["removed_degenerate"]=removed;
}


// Inspect the encoded vertices so the checks include the rounding in binary STL.
QJsonObject inspectStl(const QByteArray& bytes, SurfacePreparation* job=nullptr) {
    if (bytes.size() < 84) throw std::runtime_error("Incomplete CFD STL header");
    const auto count = qFromLittleEndian<quint32>(bytes.constData() + 80);
    if (!count || bytes.size() != 84 + qint64(count) * 50)
        throw std::runtime_error("Invalid CFD STL facet count");

    std::map<std::array<double, 3>, quint32> vertexIds;
    std::vector<Vec3> vertices;
    std::vector<Face> faces;
    faces.reserve(count);
    std::set<Face> uniqueFaces;
    std::map<std::pair<quint32, quint32>, Edge> edges;
    std::vector<quint32> parents(count), sizes(count, 1);
    std::iota(parents.begin(), parents.end(), 0u);
    const auto root = [&](quint32 face) {
        while (face != parents[face]) {
            parents[face] = parents[parents[face]];
            face = parents[face];
        }
        return face;
    };

    int degenerate = 0, duplicates = 0, invalidNormals = 0;
    for (quint32 index = 0; index < count; ++index) {
        const auto* record = bytes.constData() + 84 + qint64(index) * 50;
        const auto normal = readVector(record);
        Face face;
        for (int corner = 0; corner < 3; ++corner) {
            const auto point = readVector(record + 12 + corner * 12);
            const auto [entry, inserted] = vertexIds.try_emplace({point.x, point.y, point.z}, vertices.size());
            if (inserted) vertices.push_back(point);
            face[corner] = entry->second;
        }
        faces.push_back(face);
        const auto a = vertices[face[0]], b = vertices[face[1]], c = vertices[face[2]];
        const auto area = cross(difference(b, a), difference(c, a));
        if (dot(area, area) == 0) {
            ++degenerate;
            continue;
        }
        if (dot(normal, area) <= 0) ++invalidNormals;
        auto sorted = face;
        std::sort(sorted.begin(), sorted.end());
        if (!uniqueFaces.insert(sorted).second) ++duplicates;

        for (int corner = 0; corner < 3; ++corner) {
            const auto from = face[corner], to = face[(corner + 1) % 3];
            auto& edge = edges.try_emplace(std::minmax(from, to), Edge{index}).first->second;
            ++edge.uses;
            edge.direction += from < to ? 1 : -1;
            auto first = root(edge.firstFace), second = root(index);
            if (first == second) continue;
            if (sizes[first] < sizes[second]) std::swap(first, second);
            parents[second] = first;
            sizes[first] += sizes[second];
        }
    }

    int boundary = 0, nonManifold = 0, winding = 0;
    for (const auto& entry : edges) {
        const auto& edge = entry.second;
        boundary += edge.uses == 1;
        nonManifold += edge.uses > 2;
        winding += edge.uses == 2 && edge.direction != 0;
    }
    const bool closed = !degenerate && !duplicates && !boundary && !nonManifold;
    const bool volumeChecked = closed && !winding;
    int nonPositiveVolume = 0;
    if (volumeChecked) {
        std::map<quint32, double> volumes;
        for (quint32 index = 0; index < count; ++index) {
            const auto component = root(index);
            const auto origin = vertices[faces[component][0]];
            const auto& face = faces[index];
            const auto a = difference(vertices[face[0]], origin);
            const auto b = difference(vertices[face[1]], origin);
            const auto c = difference(vertices[face[2]], origin);
            volumes[component] += dot(a, cross(b, c));
        }
        for (const auto& entry : volumes) nonPositiveVolume += entry.second <= 0;
    }

    auto minimum = vertices.front(), maximum = minimum;
    for (const auto& vertex : vertices) {
        minimum = {std::min(minimum.x, vertex.x), std::min(minimum.y, vertex.y), std::min(minimum.z, vertex.z)};
        maximum = {std::max(maximum.x, vertex.x), std::max(maximum.y, vertex.y), std::max(maximum.z, vertex.z)};
    }
    if (job && (boundary || nonManifold || degenerate)) {
        prepareSurface(vertices,faces,edges,minimum,maximum,*job,!duplicates && !invalidNormals && !winding);
        job->marks["counts"]=QJsonObject{{"boundary_edges",boundary},{"non_manifold_edges",nonManifold},
                                          {"degenerate_triangles",degenerate}};
    }
    const QJsonObject checks{{"passed", volumeChecked && !nonPositiveVolume && !invalidNormals},
        {"closed_edges", closed}, {"boundary_edges", boundary}, {"non_manifold_edges", nonManifold},
        {"inconsistent_winding_edges", winding}, {"degenerate_triangles", degenerate}, {"duplicate_triangles", duplicates},
        {"invalid_facet_normals", invalidNormals}, {"outward_orientation_checked", volumeChecked},
        {"non_positive_volume_components", volumeChecked ? QJsonValue(nonPositiveVolume) : QJsonValue(QJsonValue::Null)},
        {"self_intersections_checked", false}};
    return {{"triangle_count", double(count)}, {"checks", checks},
        {"bounds_m", QJsonObject{{"minimum", coordinates(minimum)}, {"maximum", coordinates(maximum)}}}};
}
}

QJsonObject writeCfdGeometry(const ModelSnapshot& model, const QSet<EntityId>& layerIds,
                             const QString& directory, const QString& snapshotSha256,
                             double yawDegrees) {
    return writeCfdGeometry(model, layerIds, directory, snapshotSha256, yawDegrees, {}, 0, true, false, 0);
}

QJsonObject writeCfdGeometry(const ModelSnapshot& model, const QSet<EntityId>& layerIds,
                             const QString& directory, const QString& snapshotSha256, double yawDegrees,
                             const std::function<void(const QByteArray&, bool complete)>& surfacePreview,
                             double draftMetres, bool submerged, bool moving, double waveHeight) {
    ModelSnapshot selection;
    selection.units = model.units;
    QJsonArray layers;
    for (const auto& layer : model.layers) {
        if (!layerIds.contains(layer.id)) continue;
        selection.layers.append(layer);
        layers.append(QJsonObject{{"id", double(layer.id)}, {"name", layer.name}, {"symmetric", layer.symmetric}});
    }
    if (layers.size() != layerIds.size()) throw std::runtime_error("Unknown CFD layer ID");
    QSet<EntityId> populatedLayers;
    for (const auto& triangle : model.triangles) {
        if (!layerIds.contains(triangle.layer)) continue;
        selection.triangles.append(triangle);
        populatedLayers.insert(triangle.layer);
    }
    if (populatedLayers != layerIds) throw std::runtime_error("A selected CFD layer contains no surface triangles");

    QTemporaryDir stage(directory + "/.cfd-XXXXXX");
    if (!stage.isValid()) throw std::runtime_error("Cannot stage CFD geometry");
    const QString geometryName = "hull.stl", manifestName = "geometry_manifest.json";
    fs::exchange::Options options;
    options.includeHidden = true;
    QByteArray encodedFacets;
    QElapsedTimer lastPreview;
    std::function<void(const QByteArray&)> onFacet;
    if (surfacePreview) {
        onFacet = [&](const QByteArray& facet) {
            if (encodedFacets.size() >= 50 * 400000) return;
            encodedFacets.append(facet);
            if (encodedFacets.size() < 50 * 1024 || (lastPreview.isValid() && lastPreview.elapsed() < 100)) return;
            auto preview = encodedFacets;
            if (yawDegrees != 0) rotateStlFacets(preview.data(), preview.size(), yawDegrees);
            surfacePreview(preview, false);
            lastPreview.start();
        };
    }
    fs::exchange::write(stage.filePath(geometryName), "stl", selection, options, onFacet);
    QFile geometry(stage.filePath(geometryName));
    if (!geometry.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read CFD STL");
    auto bytes = geometry.readAll();
    if (geometry.error() != QFileDevice::NoError) throw std::runtime_error("Incomplete CFD STL read");
    geometry.close();

    if (bytes.size() < 84 || (bytes.size()-84)%50)
        throw std::runtime_error("Incomplete CFD STL records");
    if (yawDegrees != 0) rotateStlFacets(bytes.data() + 84, bytes.size() - 84, yawDegrees);
    const double unit = model.units == "imperial" ? 0.3048 : 1;
    SurfacePreparation job{(model.waterlineZ-model.draft)*unit+draftMetres,waveHeight,submerged,moving,{},{}};
    auto manifest = inspectStl(bytes,surfacePreview ? &job : nullptr);
    bool repaired=false;
    if (!job.candidate.isEmpty()) {
        auto verified=inspectStl(job.candidate);
        if (verified["checks"].toObject()["passed"].toBool()) {
            bytes=std::move(job.candidate);
            verified["original_checks"]=manifest["checks"];
            manifest=verified;
            repaired=true;
        }
    }
    if (!job.marks.isEmpty()) {
        job.marks["applied"]=repaired;
        manifest["preparation"]=job.marks;
    }
    if (surfacePreview)
        surfacePreview(QByteArray::fromRawData(bytes.constData() + 84, bytes.size() - 84), true);
    if (yawDegrees != 0 || repaired) {
        QSaveFile rotated(geometry.fileName());
        rotated.setDirectWriteFallback(false);
        if (!rotated.open(QIODevice::WriteOnly) || rotated.write(bytes) != bytes.size() || !rotated.commit())
            throw std::runtime_error("Cannot commit rotated CFD geometry");
        if (yawDegrees != 0) manifest["rotation_about_z_deg"] = yawDegrees;
    }
    const double scale = model.units == "imperial" ? 0.3048 : 1;
    manifest["schema_version"] = 1;
    manifest["document_id"] = model.documentId;
    manifest["revision"] = double(model.revision);
    manifest["snapshot_fbm_sha256"] = snapshotSha256;
    manifest["format"] = "binary_stl";
    manifest["units"] = "m";
    manifest["coordinate_system"] = yawDegrees == 0 ? "FS26 XYZ" : "yaw-rotated FS26 XYZ";
    manifest["symmetry"] = "expand_symmetric_layers";
    manifest["layers"] = layers;
    manifest["project_dimensions_m"] = QJsonObject{{"length", model.length * scale}, {"beam", model.beam * scale},
        {"draft", model.draft * scale}, {"waterline_z", model.waterlineZ * scale}};
    manifest["artifact"] = QJsonObject{{"file_name", geometryName}, {"size_bytes", double(bytes.size())},
        {"sha256", QString::fromLatin1(fs::snapshotSha256(bytes))}};

    QSaveFile file(stage.filePath(manifestName));
    file.setDirectWriteFallback(false);
    const auto data = QJsonDocument(manifest).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        throw std::runtime_error("Cannot commit CFD geometry manifest");
    const auto target = directory + "/cfd_geometry";
    if (!QDir().rename(stage.path(), target)) throw std::runtime_error("Cannot publish CFD geometry directory");
    stage.setAutoRemove(false);
    return {{"geometry", target + '/' + geometryName}, {"geometry_manifest", target + '/' + manifestName}};
}
}
