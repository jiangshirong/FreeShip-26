// SPDX-License-Identifier: GPL-2.0-or-later
#include "mold_tooling.h"
#include <QLocale>
#include <QSaveFile>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

namespace fs::mold {
namespace {
constexpr double pi = 3.14159265358979323846;
constexpr double radians = pi / 180;
Vec3 operator+(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
Vec3 operator*(Vec3 a, double k) { return {a.x*k, a.y*k, a.z*k}; }
double dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
double cross(QPointF a, QPointF b) { return a.x()*b.y() - a.y()*b.x(); }
QPointF planar(Vec3 p) { return {p.x, p.y}; }

double length(QPointF p) { return std::hypot(p.x(), p.y()); }

struct EdgeUse {
    int count = 0;
    int from = -1;
    int to = -1;
    bool opposite = false;
};

struct Box {
    double left, bottom, right, top;
    void include(const Box& other) {
        left = std::min(left, other.left);
        bottom = std::min(bottom, other.bottom);
        right = std::max(right, other.right);
        top = std::max(top, other.top);
    }
    bool overlaps(const Box& other, double tolerance) const {
        return std::min(right, other.right) - std::max(left, other.left) > tolerance &&
               std::min(top, other.top) - std::max(bottom, other.bottom) > tolerance;
    }
};

using Triangle = std::array<QPointF, 3>;
Box bounds(const Triangle& p) {
    return {std::min({p[0].x(), p[1].x(), p[2].x()}), std::min({p[0].y(), p[1].y(), p[2].y()}),
            std::max({p[0].x(), p[1].x(), p[2].x()}), std::max({p[0].y(), p[1].y(), p[2].y()})};
}

bool separated(const Triangle& a, const Triangle& b, double tolerance) {
    // Triangle edge axes detect interior overlap, excluding boundary contact.
    for (int i = 0; i < 3; ++i) {
        const auto edge = a[(i+1)%3] - a[i];
        const double size = length(edge);
        if (size <= tolerance) continue;
        const auto axis = edge / size;
        auto interval = [&](const Triangle& points) {
            const double p = cross(axis, points[0] - a[i]);
            const double q = cross(axis, points[1] - a[i]);
            const double r = cross(axis, points[2] - a[i]);
            return std::pair{std::min({p,q,r}), std::max({p,q,r})};
        };
        const auto [aMin, aMax] = interval(a);
        const auto [bMin, bMax] = interval(b);
        if (std::min(aMax,bMax) - std::max(aMin,bMin) <= tolerance) return true;
    }
    return false;
}

class ProjectionIndex {
public:
    ProjectionIndex(const Result& result, double tolerance, const std::atomic_bool& canceled)
        : tolerance_(tolerance), canceled_(canceled) {
        triangles_.reserve(result.faces.size());
        for (const auto& face : result.faces) {
            Triangle p;
            for (int i = 0; i < 3; ++i) p[i] = planar(result.projected[face.vertices[i]]);
            triangles_.append(p);
            boxes_.append(bounds(p));
        }
        // Zero-width projection has no interior. Draft still checks vertical faces.
        for (int i = 0; i < triangles_.size(); ++i) {
            const auto& p = triangles_[i];
            const double edge = std::max({length(p[1]-p[0]),length(p[2]-p[1]),length(p[0]-p[2])});
            if (std::abs(cross(p[1]-p[0],p[2]-p[0])) > tolerance * edge) order_.append(i);
        }
        if (!order_.isEmpty()) makeNode(0, int(order_.size()));
    }

    void mark(Result& result) const {
        for (const int face : order_) {
            if (canceled_) return;
            if (overlapsOther(0, face)) {
                result.faces[face].interference = true;
                ++result.interference;
            }
        }
    }
private:
    struct Node { Box box; int begin, end, firstChild = -1, secondChild = -1; };
    int makeNode(int begin, int end) {
        auto box = boxes_[order_[begin]];
        for (int i = begin+1; i < end; ++i) box.include(boxes_[order_[i]]);
        const int index = int(nodes_.size());
        nodes_.append({box, begin, end});
        if (end-begin <= 8 || canceled_) return index;
        const bool alongU = box.right-box.left >= box.top-box.bottom;
        auto midpoint = [&](int face) {
            const auto& b = boxes_[face];
            return alongU ? b.left+b.right : b.bottom+b.top;
        };
        const int middle = (begin+end)/2;
        std::nth_element(order_.begin()+begin, order_.begin()+middle, order_.begin()+end,
                         [&](int a, int b) { return midpoint(a) < midpoint(b); });
        const int first = makeNode(begin, middle);
        const int second = makeNode(middle, end);
        nodes_[index].firstChild = first;
        nodes_[index].secondChild = second;
        return index;
    }
    bool overlapsOther(int index, int face) const {
        if (canceled_) return false;
        const auto& node = nodes_[index];
        const auto& box = boxes_[face];
        if (!node.box.overlaps(box, tolerance_)) return false;
        if (node.firstChild >= 0)
            return overlapsOther(node.firstChild, face) || overlapsOther(node.secondChild, face);
        for (int i = node.begin; i < node.end; ++i) {
            const int other = order_[i];
            if (other == face || !box.overlaps(boxes_[other], tolerance_)) continue;
            const auto& a = triangles_[face];
            const auto& b = triangles_[other];
            if (!separated(a,b,tolerance_) && !separated(b,a,tolerance_)) return true;
        }
        return false;
    }
    const double tolerance_;
    const std::atomic_bool& canceled_;
    QVector<Triangle> triangles_;
    QVector<Box> boxes_;
    QVector<int> order_;
    QVector<Node> nodes_;
};

bool buildRim(Result& result, const std::atomic_bool& canceled) {
    QVector<int> component(result.vertices.size());
    std::iota(component.begin(),component.end(),0);
    auto root = [&](int index) {
        while (component[index] != index) {
            component[index] = component[component[index]];
            index = component[index];
        }
        return index;
    };
    std::map<std::pair<int,int>,EdgeUse> edges;
    for (const auto& face : result.faces) {
        if (canceled) { result.error = Error::Canceled; return false; }
        for (int i = 0; i < 3; ++i) {
            const int from = face.vertices[i], to = face.vertices[(i+1)%3];
            component[root(from)] = root(to);
            auto& use = edges[{std::min(from,to),std::max(from,to)}];
            ++use.count;
            if (use.count == 1) {
                use.from = from;
                use.to = to;
            } else {
                use.opposite = use.from == to && use.to == from;
            }
        }
    }
    const int connectedRoot = root(0);
    for (int i = 1; i < component.size(); ++i) if (root(i) != connectedRoot) {
        result.error = Error::IrregularShell;
        return false;
    }
    QVector<int> next(result.vertices.size(), -1), incoming(result.vertices.size(), 0);
    int start = -1, borderEdges = 0;
    for (const auto& entry : edges) {
        const auto& edge = entry.second;
        if (edge.count > 2 || (edge.count == 2 && !edge.opposite)) {
            result.error = Error::IrregularShell;
            return false;
        }
        if (edge.count != 1) continue;
        if (next[edge.from] >= 0 || ++incoming[edge.to] != 1) {
            result.error = Error::NoSingleRim;
            return false;
        }
        next[edge.from] = edge.to;
        start = edge.from;
        ++borderEdges;
    }
    if (start >= 0) {
        int index = start;
        do {
            result.rim.append(index);
            index = next[index];
        } while (index >= 0 && index != start && result.rim.size() <= borderEdges);
        if (index == start && result.rim.size() == borderEdges && borderEdges >= 3) return true;
    }
    result.error = Error::NoSingleRim;
    return false;
}

void orientCavity(Result& result, double tolerance) {
    // Close the rim with a fan about the origin to identify cavity-facing normals.
    // Each cap triangle passes through the origin, so its signed volume is zero.
    const Vec3 origin = result.vertices[result.rim.first()];
    double volume = 0, area = 0;
    for (const auto& face : result.faces) {
        const auto [i,j,k] = face.vertices;
        const auto a = result.vertices[i] - origin;
        const auto n = cross(result.vertices[j]-result.vertices[i],result.vertices[k]-result.vertices[i]);
        volume += dot(a,n);
        area += std::sqrt(dot(n,n));
    }
    if (area == 0 || std::abs(volume) <= area*tolerance) {
        result.error = Error::IrregularShell;
        return;
    }
    const double sign = volume > 0 ? -1 : 1;
    if (sign < 0) {
        for (auto& face : result.faces) std::swap(face.vertices[1],face.vertices[2]);
        std::reverse(result.rim.begin(),result.rim.end());
    }
}

void calculateDraft(Result& result, Vec3 direction) {
    for (int faceIndex = 0; faceIndex < result.shellFaces; ++faceIndex) {
        auto& face = result.faces[faceIndex];
        const auto [i,j,k] = face.vertices;
        const auto n = cross(result.vertices[j]-result.vertices[i],result.vertices[k]-result.vertices[i]);
        face.draft = std::asin(std::clamp(dot(n,direction)/std::sqrt(dot(n,n)), -1.0, 1.0))/radians;
        result.minimumDraft = std::min(result.minimumDraft,face.draft);
        if (face.draft < -1e-7) ++result.reverseDraft;
        else if (face.draft < result.draftLimit) ++result.lowDraft;
    }
}

bool addFlange(Result& result, Vec3 u, Vec3 v, double width, double tolerance) {
    double area = 0;
    const auto& rim = result.rim;
    const QPointF origin = planar(result.projected[rim.first()]);
    for (qsizetype i = 0; i < rim.size(); ++i) {
        const auto a = planar(result.projected[rim[i]]) - origin;
        const auto b = planar(result.projected[rim[(i+1)%rim.size()]]) - origin;
        area += cross(a,b);
    }
    if (std::abs(area) <= tolerance*tolerance) return false;
    const double direction = area > 0 ? 1 : -1;
    QVector<QPointF> offsets;
    offsets.reserve(rim.size());
    for (qsizetype i = 0; i < rim.size(); ++i) {
        const auto at = planar(result.projected[rim[i]]);
        const auto before = at-planar(result.projected[rim[(i+rim.size()-1)%rim.size()]]);
        const auto after = planar(result.projected[rim[(i+1)%rim.size()]])-at;
        if (length(before) <= tolerance || length(after) <= tolerance) return false;
        const QPointF a = QPointF(before.y(),-before.x())*(direction/length(before));
        const QPointF b = QPointF(after.y(),-after.x())*(direction/length(after));
        const double cosine = QPointF::dotProduct(a,b);
        // Reject corners that would require an unbounded miter.
        if (1+cosine <= 1e-6) return false;
        offsets.append((a+b)*(width/(1+cosine)));
    }
    for (qsizetype i = 0; i < rim.size(); ++i) {
        const auto offset = offsets[i];
        const auto p = result.projected[rim[i]];
        result.flange.append(int(result.vertices.size()));
        result.vertices.append(result.vertices[rim[i]]+u*offset.x()+v*offset.y());
        result.projected.append({p.x+offset.x(),p.y+offset.y(),p.z});
    }
    for (qsizetype i = 0; i < rim.size(); ++i) {
        const auto next = (i+1)%rim.size();
        result.faces.append(Face{{rim[next],rim[i],result.flange[i]}});
        result.faces.append(Face{{rim[next],result.flange[i],result.flange[next]}});
    }
    return true;
}

Vec3 unit(Vec3 vector) {
    const double length = std::sqrt(dot(vector,vector));
    return length > 0 ? vector*(1/length) : Vec3{};
}

QVector<Vec3> cavityNormals(const Result& result) {
    QVector<Vec3> normals(result.vertices.size());
    for (const auto& face : result.faces) {
        const auto [a,b,c] = face.vertices;
        const auto normal = unit(cross(result.vertices[b]-result.vertices[a],result.vertices[c]-result.vertices[a]));
        for (int corner = 0; corner < 3; ++corner) {
            const int vertex = face.vertices[corner];
            const auto first = result.vertices[face.vertices[(corner+1)%3]]-result.vertices[vertex];
            const auto next = result.vertices[face.vertices[(corner+2)%3]]-result.vertices[vertex];
            const auto axis = cross(first,next);
            const double angle = std::atan2(std::sqrt(dot(axis,axis)),dot(first,next));
            normals[vertex] = normals[vertex]+normal*angle;
        }
    }
    for (auto& normal : normals) normal = unit(normal);
    return normals;
}

Vec3 faceNormal(const QVector<Vec3>& vertices, const Face& face) {
    const auto [a,b,c] = face.vertices;
    return cross(vertices[b]-vertices[a],vertices[c]-vertices[a]);
}

QVector<Vec3> offsetSurface(const Result& result, const QVector<Vec3>& normals, double distance,
                            const std::atomic_bool& canceled) {
    if (distance == 0) return result.vertices;
    QVector<Vec3> surface;
    surface.reserve(result.vertices.size());
    for (qsizetype i = 0; i < result.vertices.size(); ++i) {
        if (canceled || dot(normals[i],normals[i]) == 0) return {};
        surface.append(result.vertices[i]+normals[i]*distance);
    }
    for (const auto& face : result.faces) {
        if (canceled || dot(faceNormal(result.vertices,face),faceNormal(surface,face)) <= 0) return {};
    }
    return surface;
}

bool offsetCavity(Result& result, const Parameters& parameters, const std::atomic_bool& canceled) {
    if (parameters.clearance == 0 && parameters.stock == 0) return true;
    const auto normals = cavityNormals(result);
    auto finished = offsetSurface(result,normals,-parameters.clearance,canceled);
    if (finished.isEmpty()) return false;
    if (parameters.stock > 0) {
        result.rough = offsetSurface(result,normals,parameters.stock-parameters.clearance,canceled);
        if (result.rough.isEmpty()) return false;
    }
    result.vertices = std::move(finished);
    return true;
}

bool isAxialSurface(const Result& result, const QVector<Vec3>& surface, Vec3 direction) {
    return std::all_of(result.faces.cbegin(),result.faces.cend(),[&](const Face& face) {
        const auto normal = faceNormal(surface,face);
        return dot(normal,direction) > std::sqrt(dot(normal,normal))*1e-9;
    });
}
}

bool Result::hasFinding(int face, Finding finding) const {
    const auto& item = faces[face];
    if (finding == Finding::Interference) return item.interference;
    if (face >= shellFaces) return false;
    if (finding == Finding::ReverseDraft) return item.draft < -1e-7;
    return item.draft >= -1e-7 && item.draft < draftLimit;
}

Result build(const ModelSnapshot& source, const Parameters& parameters, const std::atomic_bool& canceled) {
    Result result;
    result.draftLimit = parameters.minimumDraft;
    result.clearance = parameters.clearance;
    result.thickness = parameters.thickness;
    result.stock = parameters.stock;
    if (!std::isfinite(parameters.clearance) || !std::isfinite(parameters.thickness) ||
        !std::isfinite(parameters.stock) || parameters.clearance < 0 || parameters.thickness < 0 ||
        parameters.stock < 0 || (parameters.stock > 0 && parameters.thickness == 0)) {
        result.error = Error::InvalidStock;
        return result;
    }
    QSet<EntityId> symmetric;
    for (const auto& layer : source.layers) if (layer.symmetric) symmetric.insert(layer.id);
    const double scale = source.units == "imperial" ? .3048 : 1.;
    std::map<std::tuple<double,double,double>,int> vertices;
    Vec3 minimum, maximum;
    auto addVertex = [&](Vec3 p) {
        const auto [entry, inserted] = vertices.emplace(std::make_tuple(p.x,p.y,p.z), int(result.vertices.size()));
        if (inserted) {
            if (result.vertices.isEmpty()) minimum = maximum = p;
            minimum = {std::min(minimum.x,p.x),std::min(minimum.y,p.y),std::min(minimum.z,p.z)};
            maximum = {std::max(maximum.x,p.x),std::max(maximum.y,p.y),std::max(maximum.z,p.z)};
            result.vertices.append(p);
        }
        return entry->second;
    };
    for (const auto& triangle : source.triangles) {
        if (canceled) { result.error = Error::Canceled; return result; }
        if (!parameters.layers.contains(triangle.layer)) continue;
        const auto& [a,b,c] = triangle.vertices;
        const bool mirror = symmetric.contains(triangle.layer);
        // A face lying wholly on the symmetry plane is a seam/cap, not one
        // of the physical sides. Keeping it would join three faces at the seam.
        if (mirror && a.y == 0 && b.y == 0 && c.y == 0) continue;
        const auto normal = cross(b-a,c-a);
        if (dot(normal,normal) == 0) continue;
        result.faces.append(Face{{addVertex(a*scale),addVertex(b*scale),addVertex(c*scale)}});
        if (mirror) {
            auto reflect = [scale](Vec3 p) { return Vec3{p.x*scale,-p.y*scale,p.z*scale}; };
            result.faces.append(Face{{addVertex(reflect(a)),addVertex(reflect(c)),addVertex(reflect(b))}});
        }
    }
    if (result.faces.isEmpty()) { result.error = Error::NoSurface; return result; }
    result.shellFaces = int(result.faces.size());
    if (!buildRim(result,canceled)) return result;
    const auto dimensions = maximum-minimum;
    const double tolerance = std::max(1e-9, std::sqrt(dot(dimensions,dimensions))*1e-8);
    const double tilt = parameters.tilt*radians, azimuth = parameters.azimuth*radians;
    const Vec3 direction{std::sin(tilt)*std::cos(azimuth),std::sin(tilt)*std::sin(azimuth),std::cos(tilt)};
    // Rotate the XY plane to the lift direction, preserving XY at zero tilt.
    const Vec3 side{-std::sin(azimuth),std::cos(azimuth),0};
    const Vec3 tilted{std::cos(tilt)*std::cos(azimuth),std::cos(tilt)*std::sin(azimuth),-std::sin(tilt)};
    const auto u = tilted*std::cos(azimuth)-side*std::sin(azimuth);
    const auto v = tilted*std::sin(azimuth)+side*std::cos(azimuth);
    orientCavity(result,tolerance);
    if (result.error != Error::None) return result;
    result.projected.reserve(result.vertices.size()+result.rim.size());
    for (const auto vertex : result.vertices) result.projected.append({dot(vertex,u),dot(vertex,v),dot(vertex,direction)});
    if (parameters.flange > 0 && !addFlange(result,u,v,parameters.flange,tolerance)) {
        result.error = Error::InvalidFlange;
        calculateDraft(result,direction);
        return result;
    }
    if (!offsetCavity(result,parameters,canceled)) {
        result.back.clear();
        result.rough.clear();
        result.error = canceled ? Error::Canceled : Error::InvalidOffset;
        return result;
    }
    for (qsizetype i = 0; i < result.vertices.size(); ++i) {
        const auto vertex = result.vertices[i];
        result.projected[i] = {dot(vertex,u),dot(vertex,v),dot(vertex,direction)};
    }
    calculateDraft(result,direction);
    if (!canceled) ProjectionIndex(result,tolerance,canceled).mark(result);
    if (canceled) {
        result.error = Error::Canceled;
        return result;
    }
    if (parameters.thickness > 0) {
        if (result.interference || !isAxialSurface(result,result.vertices,direction) ||
            (!result.rough.isEmpty() && !isAxialSurface(result,result.rough,direction))) {
            result.error = Error::InvalidBodyDirection;
            return result;
        }
        result.back.reserve(result.vertices.size());
        const auto depth = direction*parameters.thickness;
        for (const auto vertex : result.vertices) result.back.append(vertex-depth);
    }
    return result;
}

Support cutSupport(const Result& result, double x, double baseZ) {
    constexpr double tolerance = 1e-9; // metres
    if (result.error != Error::None || result.back.isEmpty() ||
        !std::isfinite(x) || !std::isfinite(baseZ)) return {};

    // Each cut endpoint belongs to a mesh vertex or an undirected mesh edge.
    // Shared triangles therefore produce identical endpoints, including at an exact station vertex.
    using Key = std::pair<int,int>;
    struct Node {
        QPointF point;
        std::set<Key> neighbors;
    };
    std::map<Key,Node> nodes;
    for (const auto& face : result.faces) {
        std::array<int,3> sides{};
        for (int i = 0; i < 3; ++i) {
            const double distance = result.back[face.vertices[i]].x-x;
            sides[i] = (distance > tolerance) - (distance < -tolerance);
        }
        if (sides[0] && sides[0] == sides[1] && sides[1] == sides[2]) continue;
        if (!sides[0] && !sides[1] && !sides[2]) return {SupportError::IrregularCut};
        std::array<Key,3> endpoints{};
        int count = 0;
        for (int i = 0; i < 3; ++i) {
            const int j = (i+1)%3;
            const int a = face.vertices[i], b = face.vertices[j];
            if (!sides[i]) endpoints[count++] = {a,a};
            if (sides[i]*sides[j] < 0) endpoints[count++] = std::minmax(a,b);
        }
        if (count != 2) continue;
        for (int i = 0; i < 2; ++i) {
            auto [entry, inserted] = nodes.try_emplace(endpoints[i]);
            if (inserted) {
                const auto [a,b] = endpoints[i];
                const Vec3 p = result.back[a];
                const Vec3 q = result.back[b];
                const auto cut = a == b ? p : p + (q-p)*((x-p.x)/(q.x-p.x));
                entry->second.point = {cut.y*1000,cut.z*1000};
            }
            entry->second.neighbors.insert(endpoints[1-i]);
        }
    }
    if (nodes.empty()) return {};
    std::vector<Key> ends;
    for (const auto& [key,node] : nodes) {
        if (node.neighbors.size() == 1) ends.push_back(key);
        else if (node.neighbors.size() != 2) return {SupportError::IrregularCut};
    }
    if (ends.size() != 2) return {SupportError::IrregularCut};
    if (nodes.at(ends[0]).point.x() > nodes.at(ends[1]).point.x()) std::swap(ends[0],ends[1]);
    const double base = baseZ*1000;
    Support support;
    Key previous{-1,-1}, current = ends[0];
    while (true) {
        const auto& node = nodes.at(current);
        if (support.outline.size() >= qsizetype(nodes.size()) ||
            (!support.outline.isEmpty() && node.point.x() <= support.outline.last().x()))
            return {SupportError::IrregularCut};
        if (node.point.y() <= base+1000*tolerance) return {SupportError::BaseTooHigh};
        support.outline.append(node.point);
        if (current == ends[1]) break;
        auto next = node.neighbors.begin();
        if (*next == previous) ++next;
        previous = current;
        current = *next;
    }
    if (support.outline.size() != qsizetype(nodes.size())) return {SupportError::IrregularCut};
    support.contactPoints = support.outline.size();
    support.outline << QPointF(support.outline.last().x(),base)
                    << QPointF(support.outline.first().x(),base) << support.outline.first();
    support.error = SupportError::None;
    return support;
}

namespace {
// Clip in XY, carrying the interpolated height on every intercepted edge.
QList<Vec3> clipFootprint(QList<Vec3> polygon, const QRectF& footprint) {
    const std::array<double,4> limits{footprint.left(),footprint.right(),footprint.top(),footprint.bottom()};
    for (int edge = 0; edge < 4 && !polygon.isEmpty(); ++edge) {
        const auto distance = [edge,limit=limits[edge]](Vec3 p) {
            const double coordinate = edge < 2 ? p.x : p.y;
            return (coordinate-limit)*(edge%2 ? -1 : 1);
        };
        QList<Vec3> clipped;
        auto a = polygon.last();
        for (const auto b : polygon) {
            const double da = distance(a), db = distance(b);
            if ((da >= 0) != (db >= 0)) clipped.append(a+(b-a)*(da/(da-db)));
            if (db >= 0) clipped.append(b);
            a = b;
        }
        polygon = std::move(clipped);
    }
    return polygon;
}

bool reachesRail(const QList<Vec3>& polygon, const QRectF& footprint, double top) {
    const auto clipped = clipFootprint(polygon,footprint);
    return std::any_of(clipped.cbegin(),clipped.cend(),[top](auto p) { return p.z <= top; });
}

double heightAt(QPointF a, QPointF b, double y) {
    return a.y()+(b.y()-a.y())*std::clamp((y-a.x())/(b.x()-a.x()),0.,1.);
}

QPolygonF faceDeviation(const QPolygonF& center, const QPolygonF& face) {
    QPolygonF curve;
    qsizetype i = 0, j = 0;
    while (i+1 < center.size() && j+1 < face.size()) {
        const auto a = center[i], b = center[i+1], c = face[j], d = face[j+1];
        const double lo = std::max(a.x(),c.x()), hi = std::min(b.x(),d.x());
        if (lo <= hi) {
            for (const double y : {lo,hi})
                if (curve.isEmpty() || y > curve.last().x())
                    curve.append({y,heightAt(c,d,y)-heightAt(a,b,y)});
        }
        if (b.x() <= d.x()) ++i;
        if (d.x() <= b.x()) ++j;
    }
    return curve;
}

void checkSupportFit(const Result& mold, AssemblySupport& support, double halfThickness,
                     double sectionBase, const std::atomic_bool& canceled) {
    constexpr double geometricTolerance = 1e-6; // mm, suppress floating-point noise only.
    const QPolygonF center(support.cut.outline.mid(0,support.cut.contactPoints));
    const auto boundary = mold.flange.isEmpty() ? mold.rim : mold.flange;
    for (size_t side = 0; side < support.fit.size(); ++side) {
        auto& fit = support.fit[side];
        const double outsideX = support.x + (side ? halfThickness : -halfThickness);
        const double start = std::min(support.x,outsideX)/1000;
        const double length = halfThickness/1000;
        const auto cut = cutSupport(mold,outsideX/1000,sectionBase);
        if (cut.error == SupportError::None)
            fit.faceDeviation = faceDeviation(center,QPolygonF(cut.outline.mid(0,cut.contactPoints)));
        fit.limitedCoverage = fit.faceDeviation.isEmpty() ||
            fit.faceDeviation.first().x() > center.first().x()+geometricTolerance ||
            fit.faceDeviation.last().x() < center.last().x()-geometricTolerance;
        // A projected mold edge inside the plate footprint indicates a region
        // without an opposing surface. Ignore mere contact with its perimeter.
        const double inset = geometricTolerance/1000;
        const QRectF interior(start+inset,center.first().x()/1000+inset,
                             length-2*inset,(center.last().x()-center.first().x())/1000-2*inset);
        if (!fit.limitedCoverage && interior.isValid()) {
            for (qsizetype i = 0; i < boundary.size(); ++i) {
                if (!clipFootprint({mold.back[boundary[i]],mold.back[boundary[(i+1)%boundary.size()]]},
                                   interior).isEmpty()) {
                    fit.limitedCoverage = true;
                    break;
                }
            }
        }
        for (const auto& face : mold.faces) {
            if (canceled) return;
            const auto [i,j,k] = face.vertices;
            const auto a = mold.back[i], b = mold.back[j], c = mold.back[k];
            if (std::min({a.x,b.x,c.x}) > start+length || std::max({a.x,b.x,c.x}) < start) continue;
            const double yMin = 1000*std::min({a.y,b.y,c.y}), yMax = 1000*std::max({a.y,b.y,c.y});
            auto upper = std::upper_bound(center.cbegin(),center.cend(),yMin,
                                          [](double y, QPointF p) { return y < p.x(); });
            if (upper == center.cbegin()) ++upper;
            // Over each centerline segment the height difference is affine.
            // The extrema are at vertices of the clipped triangle, including
            // interior mesh vertices and intersections with profile breaks.
            for (; upper != center.cend() && (upper-1)->x() <= yMax; ++upper) {
                const auto p = *(upper-1), q = *upper;
                const QRectF strip(start,p.x()/1000,length,(q.x()-p.x())/1000);
                for (const auto vertex : clipFootprint({a,b,c},strip)) {
                    const double y = vertex.y*1000;
                    const FitDeviation point{vertex.x*1000,y,vertex.z*1000-heightAt(p,q,y)};
                    if (point.z < fit.interference.z-geometricTolerance) fit.interference = point;
                    if (point.z > fit.gap.z+geometricTolerance) fit.gap = point;
                }
            }
        }
    }
}
}

Assembly buildAssembly(const Result& mold, AssemblyParameters parameters, const std::atomic_bool& canceled) {
    Assembly result;
    if (parameters.stations.size() < 2) return result;
    const auto finitePositive = [](double n) { return std::isfinite(n) && n > 0; };
    if (!std::isfinite(parameters.baseZ) || !finitePositive(parameters.supportThickness) ||
        !finitePositive(parameters.railWidth) || !finitePositive(parameters.railDepth) ||
        !finitePositive(parameters.railSpacing) || parameters.railSpacing <= parameters.railWidth ||
        !std::all_of(parameters.stations.cbegin(),parameters.stations.cend(),[](double x) { return std::isfinite(x); })) {
        result.error = AssemblyError::InvalidDimensions;
        return result;
    }
    std::sort(parameters.stations.begin(),parameters.stations.end());
    result.parameters = parameters;
    const double halfThickness = parameters.supportThickness/2;
    result.startX = parameters.stations.first()-halfThickness;
    result.endX = parameters.stations.last()+halfThickness;
    const double outerY = (parameters.railSpacing+parameters.railWidth)/2;
    for (int i = 0; i < parameters.stations.size(); ++i) {
        if (canceled) {
            result.error = AssemblyError::Canceled;
            return result;
        }
        const double x = parameters.stations[i];
        result.problemSupport = i;
        if (i && x-parameters.stations[i-1] <= parameters.supportThickness) {
            result.error = AssemblyError::OverlappingSupports;
            return result;
        }
        auto support = cutSupport(mold,x/1000,parameters.baseZ/1000);
        if (support.error != SupportError::None) {
            result.supports.append({x,std::move(support),{}});
            result.error = AssemblyError::InvalidSupport;
            return result;
        }
        const auto bounds = support.outline.boundingRect();
        result.supports.append({x,std::move(support),{}});
        if (bounds.left() > -outerY || bounds.right() < outerY) {
            result.error = AssemblyError::UnseatedRail;
            return result;
        }
    }
    result.problemSupport = -1;
    const double innerY = (parameters.railSpacing-parameters.railWidth)/2;
    const double top = parameters.baseZ/1000;
    const double start = result.startX/1000, length = (result.endX-result.startX)/1000;
    const std::array footprints{QRectF(start,-outerY/1000,length,parameters.railWidth/1000),
                              QRectF(start,innerY/1000,length,parameters.railWidth/1000)};
    for (const auto& face : mold.faces) {
        if (canceled) {
            result.error = AssemblyError::Canceled;
            return result;
        }
        const auto [a,b,c] = face.vertices;
        const auto p = mold.back[a], q = mold.back[b], r = mold.back[c];
        if (std::min({p.z,q.z,r.z}) > top) continue;
        for (const auto& footprint : footprints) if (reachesRail({p,q,r},footprint,top)) {
            result.error = AssemblyError::RailInterference;
            return result;
        }
    }
    const auto lowest = std::min_element(mold.back.cbegin(),mold.back.cend(),
                                        [](Vec3 a, Vec3 b) { return a.z < b.z; });
    for (auto& support : result.supports) {
        checkSupportFit(mold,support,halfThickness,lowest->z-1,canceled);
        if (canceled) {
            result.error = AssemblyError::Canceled;
            return result;
        }
    }
    result.error = AssemblyError::None;
    return result;
}

bool exportMesh(const Result& result, const QString& path, QString* error, bool rough) {
    if (result.error != Error::None || result.faces.isEmpty() || (rough && result.rough.isEmpty())) return false;
    const auto& front = rough ? result.rough : result.vertices;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly|QIODevice::Text)) { if (error) *error = file.errorString(); return false; }
    QTextStream out(&file);
    out.setLocale(QLocale::c());
    out.setRealNumberPrecision(15);
    out << "# FreeShip 26 mold review mesh. Model coordinates in metres.\n"
        << "# Low draft faces: " << result.lowDraft << ", reverse draft faces: " << result.reverseDraft
        << ", projected overlap faces: " << result.interference << '\n';
    if (result.clearance > 0 || result.thickness > 0)
        out << "# Clearance mm: " << result.clearance*1000 << ", pull-axis thickness mm: " << result.thickness*1000
            << ", cavity stock mm: " << (rough ? result.stock*1000 : 0) << '\n';
    auto writeVertices = [&](const QVector<Vec3>& vertices) {
        for (const auto p : vertices) out << "v " << p.x << ' ' << p.y << ' ' << p.z << '\n';
    };
    auto face = [&](int a, int b, int c) { out << "f " << a+1 << ' ' << b+1 << ' ' << c+1 << '\n'; };
    writeVertices(front);
    writeVertices(result.back);
    if (rough) writeVertices(result.vertices);
    out << "o Cavity\n";
    for (int i = 0; i < result.faces.size(); ++i) {
        if (i == result.shellFaces) out << "o Flange\n";
        const auto [a,b,c] = result.faces[i].vertices;
        face(a,b,c);
    }
    if (!result.back.isEmpty()) {
        const int offset = int(front.size());
        out << "o Mold_back\n";
        for (const auto& panel : result.faces) {
            const auto [a,b,c] = panel.vertices;
            face(a+offset,c+offset,b+offset);
        }
        out << "o Mold_edge\n";
        const auto& edge = result.flange.isEmpty() ? result.rim : result.flange;
        for (qsizetype i = 0; i < edge.size(); ++i) {
            const int a = edge[i], b = edge[(i+1)%edge.size()];
            face(b,a,a+offset);
            face(b,a+offset,b+offset);
        }
    }
    const int trimOffset = rough ? int(front.size()+result.back.size()) : 0;
    out << "o Trim_line\nl";
    for (const int index : result.rim) out << ' ' << index+1+trimOffset;
    out << ' ' << result.rim.first()+1+trimOffset << '\n';
    out.flush();
    if (out.status() != QTextStream::Ok || !file.commit()) { if (error) *error = file.errorString(); return false; }
    return true;
}
}
