// SPDX-License-Identifier: GPL-2.0-or-later
#include "openfoam_view.h"
#include "openfoam_choice_table.h"
#include "studio_motion.h"
#include "studio_ui.h"
#include "table_number.h"
#include "ui_language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QPromise>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QByteArrayView>
#include <QSignalBlocker>
#include <QStackedLayout>
#include <QToolButton>
#include <QToolTip>
#include <QThreadPool>
#include <QTimer>
#include <QtEndian>
#include <QVector3D>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {
constexpr auto fieldNames = std::array{"压力", "流速大小", "水相体积分数"};
constexpr auto fieldUnits = std::array{"Pa", "m/s", "α"};
constexpr auto vtkNames = std::array{"p", "U", "alpha.water"};
struct SurfaceLabel { const char* id; const char* label; };
constexpr SurfaceLabel surfaceNames[] = {
    {"hull", "船体表面"}, {"freeSurface", "自由液面"},
    {"longitudinal", "纵向切面"}, {"waterline", "设计水线切面"}, {"transverse", "横向切面"},
    {"slice", "自定义切面"},
};
constexpr SurfaceLabel meshNames[] = {
    {"surface", "船体三角面"}, {"background", "背景网格"}, {"refined", "局部加密"},
    {"hull", "贴体网格"}, {"concavity", "扩展网格检查"},
    {"concaveCells", "凹单元"}, {"concaveFaces", "凹面"},
    {"warpedFaces", "翘曲面"}, {"skewFaces", "偏斜面"}, {"nonOrthoFaces", "非正交面"},
};
constexpr std::array issueKeys{"boundary_edges","non_manifold_edges","degenerate_triangles"};
constexpr std::array issueColors{"#d22e38","#9823a6","#f38c12"};
constexpr std::array issueNames{"开边","非流形边","退化三角形"};
constexpr std::array concavityLayers{"hull", "concaveCells", "concaveFaces"};
constexpr std::array concavityColors{"#c6d6db", "#dc742a", "#a31859"};
const std::array<QColor, 6> ramp = {QColor("#273c8c"), QColor("#2684cf"), QColor("#20b6a3"),
    QColor("#b5db65"), QColor("#fbd34d"), QColor("#c93132")};

QString caseSurfacePath(const QString& root,const QString& relative) {
    if (root.isEmpty() || relative.isEmpty() || QDir::isAbsolutePath(relative)) return {};
    const auto path=QFileInfo(QDir(root).filePath(relative)).canonicalFilePath();
    return path.startsWith(root+'/') ? path : QString{};
}

QString flowTimeText(double seconds,int decimals) {
    const auto number=decimals<0 ? QString::number(seconds,'g',12) : QString::number(seconds,'f',decimals);
    return QString(uiText("t = %1 s")).arg(number);
}

QColor valueColor(double normalized) {
    const double position = std::clamp(normalized, 0., 1.) * (ramp.size()-1);
    const auto index = std::min<size_t>(size_t(position), ramp.size()-2);
    const auto t = position-index;
    const auto a = ramp[index], b = ramp[index+1];
    return QColor::fromRgbF(a.redF()*(1-t)+b.redF()*t,
                            a.greenF()*(1-t)+b.greenF()*t, a.blueF()*(1-t)+b.blueF()*t);
}

class VtkAsciiTokens {
public:
    explicit VtkAsciiTokens(const QByteArray& data) : remaining_(data.constData(),data.size()) {}

    std::string_view next() {
        constexpr auto whitespace=" \t\r\n\v\f";
        const auto start=remaining_.find_first_not_of(whitespace);
        if (start==std::string_view::npos) {
            remaining_={};
            return {};
        }
        remaining_.remove_prefix(start);
        const auto end=remaining_.find_first_of(whitespace);
        const auto token=remaining_.substr(0,end);
        remaining_.remove_prefix(token.size());
        return token;
    }

    template<class T> bool number(T& result) {
        auto token=next();
        if (!token.empty() && token.front()=='+') token.remove_prefix(1);
        if (token.empty()) return false;
        // The macOS 15 SDK has only the integral overloads of from_chars.
        // QByteArrayView parses a bounded token in the C locale.
        if constexpr (std::is_floating_point_v<T>) {
            const QByteArrayView text(token.data(),qsizetype(token.size()));
            bool ok=false;
            if constexpr (std::is_same_v<T,float>) result=text.toFloat(&ok);
            else result=text.toDouble(&ok);
            return ok;
        } else {
            const auto end=token.data()+token.size();
            const auto parsed=std::from_chars(token.data(),end,result);
            return parsed.ec==std::errc{} && parsed.ptr==end;
        }
    }

private:
    std::string_view remaining_;
};
}

struct OpenFoamView::Surface {
    QVector<QVector3D> vertices;
    QVector<QVector<int>> faces;
    QVector<quint8> previewLayers;
    std::array<QVector<double>, 3> fields;
    QVector3D centre;

    static std::shared_ptr<const Surface> concavityOverlay(
        const std::array<std::shared_ptr<const Surface>,3>& layers) {
        if (!layers[1] && !layers[2]) return {};
        auto data=std::make_shared<Surface>();
        for (size_t layer=0;layer<layers.size();++layer) {
            if (!layers[layer]) continue;
            const auto& source=*layers[layer];
            const auto offset=data->vertices.size();
            if (offset==0) data->centre=source.centre;
            data->vertices.append(source.vertices);
            for (auto face:source.faces) {
                for (auto& vertex:face) vertex+=offset;
                data->faces.append(std::move(face));
                data->previewLayers.append(quint8(layer));
            }
        }
        return data;
    }

    static std::shared_ptr<const Surface> read(const QString& path, bool geometryOnly, double pressureScale) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 48*1024*1024) return {};
        if (!file.readLine().startsWith("# vtk DataFile")) return {};
        file.readLine();
        const auto encoding = file.readLine().trimmed();
        if (file.readLine().trimmed()!="DATASET POLYDATA") return {};
        if (encoding=="BINARY" && geometryOnly) return readBinary(file);
        if (encoding!="ASCII") return {};
        const auto bytes=file.readAll();
        VtkAsciiTokens tokens(bytes);
        auto data = std::make_shared<Surface>();
        int count = 0, faceCount = 0, size = 0;
        if (tokens.next()!="POINTS" || !tokens.number(count) || tokens.next().empty() || count<3 || count>400000) return {};
        data->vertices.reserve(count);
        QVector3D low, high;
        for (int i=0; i<count; ++i) {
            float x,y,z;
            if (!tokens.number(x) || !tokens.number(y) || !tokens.number(z) ||
                !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return {};
            data->vertices.append({x,y,z});
            if (!i) low=high={x,y,z};
            low={std::min(x,low.x()),std::min(y,low.y()),std::min(z,low.z())};
            high={std::max(x,high.x()),std::max(y,high.y()),std::max(z,high.z())};
        }
        data->centre = 0.5f*(low+high);
        if (tokens.next()!="POLYGONS" || !tokens.number(faceCount) || !tokens.number(size) ||
            faceCount<1 || faceCount>400000 || size<4*faceCount || size>3000000) return {};
        data->faces.reserve(faceCount);
        for (int i=0; i<faceCount; ++i) {
            int corners=0;
            if (!tokens.number(corners) || corners<3 || corners>128 || size<corners+1) return {};
            QVector<int> face;
            face.reserve(corners);
            for (int next=0; next<corners; ++next) {
                int vertex;
                if (!tokens.number(vertex) || vertex<0 || vertex>=count) return {};
                face.append(vertex);
            }
            size-=corners+1;
            data->faces.append(std::move(face));
        }
        if (size) return {};
        if (geometryOnly) return data;
        int tuples=0, fieldCount=0;
        if (tokens.next()!="CELL_DATA" || !tokens.number(tuples) || tuples!=faceCount ||
            tokens.next()!="FIELD" || tokens.next().empty() || !tokens.number(fieldCount) || fieldCount!=(pressureScale>0?2:3)) return {};
        for (int i=0;i<fieldCount;++i) {
            int components=0;
            const auto name=tokens.next();
            if (!tokens.number(components) || !tokens.number(tuples) || tokens.next().empty() || tuples!=faceCount) return {};
            const auto entry=std::find(vtkNames.begin(),vtkNames.end(),name);
            if (entry==vtkNames.end()) return {};
            const auto field=std::distance(vtkNames.begin(),entry);
            auto& values=data->fields[field];
            if (!values.isEmpty() || components!=(field==1?3:1)) return {};
            values.reserve(faceCount);
            for (int face=0;face<faceCount;++face) {
                double x,y=0,z=0;
                if (!tokens.number(x) || (components==3 && (!tokens.number(y) || !tokens.number(z)))) return {};
                const auto value=field==0 && pressureScale>0 ? x*pressureScale :
                    components==3 ? std::hypot(x,y,z) : x;
                if (!std::isfinite(value)) return {};
                values.append(value);
            }
        }
        if (data->fields[0].isEmpty() || data->fields[1].isEmpty() ||
            (pressureScale<=0 && data->fields[2].isEmpty())) return {};
        return data;
    }

    static std::shared_ptr<const Surface> readBinary(QFile& file) {
        auto header = file.readLine().simplified().split(' ');
        if (header.size()!=3 || header[0]!="POINTS" || header[2]!="float") return {};
        const auto count = header[1].toInt();
        if (count<3 || count>400000) return {};
        const auto coordinates = file.read(qint64(count)*12);
        if (coordinates.size()!=count*12 || !file.readLine().trimmed().isEmpty()) return {};
        header=file.readLine().simplified().split(' ');
        if (header.size()!=3 || header[0]!="POLYGONS") return {};
        const auto faces = header[1].toInt(), entries = header[2].toInt();
        if (faces<1 || faces>400000 || entries<4*faces || entries>3000000) return {};
        const auto topology = file.read(qint64(entries)*4);
        if (topology.size()!=entries*4) return {};
        auto data=std::make_shared<Surface>();
        QVector3D low, high;
        data->vertices.reserve(count);
        const auto readFloat=[](const char* value) {
            const auto bits=qFromBigEndian<quint32>(value);
            float number=0;
            static_assert(sizeof(bits)==sizeof(number));
            std::memcpy(&number,&bits,sizeof(number));
            return number;
        };
        for (int i=0;i<count;++i) {
            const auto* p=coordinates.constData()+12*i;
            const auto x=readFloat(p), y=readFloat(p+4), z=readFloat(p+8);
            if (!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)) return {};
            data->vertices.append({x,y,z});
            if (!i) low=high={x,y,z};
            low={std::min(x,low.x()),std::min(y,low.y()),std::min(z,low.z())};
            high={std::max(x,high.x()),std::max(y,high.y()),std::max(z,high.z())};
        }
        data->centre=0.5f*(low+high);
        data->faces.reserve(faces);
        int cursor=0;
        for (int i=0;i<faces;++i) {
            if (cursor>=entries) return {};
            const auto corners=qFromBigEndian<qint32>(topology.constData()+4*cursor++);
            if (corners<3 || corners>128 || corners>entries-cursor) return {};
            QVector<int> face;
            face.reserve(corners);
            for (int j=0;j<corners;++j) {
                const auto vertex=qFromBigEndian<qint32>(topology.constData()+4*cursor++);
                if (vertex<0 || vertex>=count) return {};
                face.append(vertex);
            }
            data->faces.append(std::move(face));
        }
        return cursor==entries?data:std::shared_ptr<const Surface>{};
    }
};

class OpenFoamView::Canvas final : public QWidget {
public:
    explicit Canvas(QWidget* parent,bool preview):QWidget(parent),preview_(preview) {
        setObjectName("OpenFoamFieldCanvas");
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(170);
        setAttribute(Qt::WA_OpaquePaintEvent);
        if (preview_) {
            auto* overlay=new QGridLayout(this);
            overlay->setContentsMargins(12,12,12,12);
            legend_=new QLabel(this);
            legend_->setObjectName("OpenFoamMeshLegend");
            legend_->setMargin(5);
            legend_->setBackgroundRole(QPalette::Base);
            legend_->setAutoFillBackground(true);
            legend_->setAttribute(Qt::WA_TransparentForMouseEvents);
            overlay->addWidget(legend_,0,0,Qt::AlignLeft|Qt::AlignTop);
            legend_->hide();
        }
    }

    void setMeshLegend(bool cells,bool faces,bool surface) {
        QStringList entries;
        if (surface) {
            const auto info=property("geometryPreparation").toJsonObject();
            for (size_t i=0;i<issueKeys.size();++i) {
                const auto count=info["counts"].toObject()[issueKeys[i]].toInt();
                if (count) entries<<QString("<span style='color:%1'>■</span> %2 %3")
                    .arg(QString::fromLatin1(issueColors[i]),QString::fromUtf8(uiText(issueNames[i])).toHtmlEscaped()).arg(count);
            }
            if (info["applied"].toBool()) entries<<uiText("原始位置（计算副本已修复）");
        }
        if (cells) entries<<QString("<span style='color:%1'>■</span> %2")
            .arg(QString::fromLatin1(concavityColors[1]),QString::fromUtf8(uiText("凹单元")).toHtmlEscaped());
        if (faces) entries<<QString("<span style='color:%1'>■</span> %2")
            .arg(QString::fromLatin1(concavityColors[2]),QString::fromUtf8(uiText("凹面")).toHtmlEscaped());
        const auto text=entries.join(surface ? "<br>" : "&nbsp;&nbsp; ");

        if (legend_->text()!=text) legend_->setText(text);
        legend_->setVisible(!text.isEmpty());
    }

    void setSurface(const QString& id,std::shared_ptr<const Surface> data,int sliceAxis,int field,
                    std::optional<FieldRanges> ranges={}) {
        ranges_=std::move(ranges);
        if (id_==id && data_==data && sliceAxis_==sliceAxis) {
            setField(field);
            return;
        }
        const bool resetView=!data_ || id_!=id || sliceAxis_!=sliceAxis;
        if (data && (resetView || (preview_ && !cameraMoved_))) centre_=data->centre;
        if (preview_ && !cameraMoved_) fit_=0;
        meshImage_={};
        id_=id;
        data_=std::move(data);
        sliceAxis_=sliceAxis;
        setProperty("openfoam_faces",data_?data_->faces.size():0);
        setProperty("openfoam_surface",id_);
        if (resetView) reset();
        setField(field);
    }
    void reset() {
        constexpr auto rad = 0.017453292519943295;
        yaw_ = id_=="transverse"?90*rad:(preview_||id_=="hull")?-18*rad:0;
        pitch_ = preview_||id_=="hull"?28*rad:(id_=="waterline"||id_=="freeSurface")?73*rad:0;
        if (id_=="slice") {
            yaw_ = sliceAxis_==0 ? 90*rad : 0;
            pitch_ = sliceAxis_==2 ? 90*rad : 0;
        }
        pan_={};
        zoom_=1;
        fit_=0;
        cameraMoved_=false;
        update();
    }
    void setField(int index) {
        if(index<0||index>=int(fieldNames.size())) return;
        field_=index;
        if(data_ && !preview_ && !data_->fields[field_].isEmpty()) {
            const auto& values=data_->fields[field_];
            if (field_==2) {
                low_=0;
                high_=1;
            } else if (ranges_) {
                std::tie(low_,high_)=(*ranges_)[field_];
            } else {
                const auto range=std::minmax_element(values.cbegin(), values.cend());
                low_=*range.first;
                high_=*range.second;
            }
            setProperty("openfoam_range_min",low_);
            setProperty("openfoam_range_max",high_);
        }
        update();
    }
    void acknowledgeBackgroundOnPaint(QString path, int count) {
        if (acknowledgementPath_!=path || acknowledgementCount_!=count) {
            acknowledgementPath_=std::move(path);
            acknowledgementCount_=count;
            backgroundAcknowledged_=false;
        }
    }
    void setMesh(bool enabled) { mesh_=enabled; update(); }
    void setBounds(QJsonArray domain,QJsonArray band) {
        if (domain_==domain && band_==band) return;
        domain_=std::move(domain);
        band_=std::move(band);
        if (boundsVisible_) fit_=0;
        update();
    }
    void showBounds(bool visible) { boundsVisible_=visible; fit_=0; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QElapsedTimer paintTime;
        paintTime.start();
        QPainter painter(this);
        painter.fillRect(rect(),palette().base());
        if(!data_) return;
        const QRectF plot=plotRect();
        if(plot.width()<10||plot.height()<10) return;

        const auto cy=std::cos(yaw_), sy=std::sin(yaw_);
        const auto cp=std::cos(pitch_), sp=std::sin(pitch_);
        const auto rotate=[=](QVector3D point) {
            const double front=sy*point.x()+cy*point.y();
            return QVector3D(cy*point.x()-sy*point.y(),-cp*point.z()-sp*front,sp*point.z()-cp*front);
        };
        QVector<QVector3D> projected;
        projected.reserve(data_->vertices.size());
        for (const auto& point : data_->vertices) projected.append(rotate(point-centre_));
        const auto wireBox=[&](const QJsonArray& bounds) {
            QVector<QVector3D> points;
            if (bounds.size()!=6) return points;
            for (int i=0;i<8;++i) {
                const QVector3D point(bounds[i&1?3:0].toDouble(),bounds[i&2?4:1].toDouble(),bounds[i&4?5:2].toDouble());
                points.append(rotate(point-centre_));
            }
            return points;
        };
        const auto domain=boundsVisible_ || (preview_ && id_=="background") ? wireBox(domain_) : QVector<QVector3D>{};
        const auto band=boundsVisible_ ? wireBox(band_) : QVector<QVector3D>{};
        if (fit_<=0) {
            double left=std::numeric_limits<double>::infinity(), right=-left;
            double top=left, bottom=right;
            const auto include=[&](const QVector3D& point) {
                left=std::min(left,double(point.x()));
                right=std::max(right,double(point.x()));
                top=std::min(top,double(point.y()));
                bottom=std::max(bottom,double(point.y()));
            };
            if (preview_) {
                for (const auto& face:data_->faces)
                    for (const auto vertex:face) include(projected[vertex]);
            } else {
                for (const auto& point:projected) {
                    include(point);
                    include(-point);
                }
            }
            for (const auto& point:domain) include(point);
            for (const auto& point:band) include(point);
            const double margin=preview_?1.07:1.09;
            fit_=std::min(plot.width()/std::max(1e-6,margin*(right-left)),
                          plot.height()/std::max(1e-6,margin*(bottom-top)));
            fitCentre_={(left+right)*0.5,(top+bottom)*0.5};
            if (preview_) {
                const double w=(right-left)*fit_/plot.width(), h=(bottom-top)*fit_/plot.height();
                setProperty("openfoam_mesh_fit",QRectF((1-w)*0.5,(1-h)*0.5,w,h));
            }
        }
        const auto scale=fit_*zoom_;
        const auto origin=plot.center()+pan_-fitCentre_*scale;
        painted_.clear();
        painter.save();
        painter.setClipRect(plot);
        const auto paintSurface=[&](QPainter& target) {
            const bool wire=preview_ && id_=="background";
            QVector<int> order(data_->faces.size());
            QVector<float> depths(data_->faces.size());
            std::iota(order.begin(),order.end(),0);
            for (qsizetype i=0;i<data_->faces.size();++i) {
                const auto& face=data_->faces[i];
                for (const auto vertex:face) depths[i]+=projected[vertex].z();
                depths[i]/=face.size();
            }
            const auto& layers=data_->previewLayers;
            std::sort(order.begin(),order.end(),[&](int a,int b) {
                if (!layers.isEmpty() && layers[a]!=layers[b]) return layers[a]<layers[b];
                return depths[a]<depths[b];
            });
            target.setPen(wire?QPen(QColor(62,110,147,110),0.65):
                           mesh_||preview_?QPen(QColor(16,42,55,116),0.6):QPen(Qt::NoPen));
            const QColor meshColor(id_=="concaveCells"?concavityColors[1]:id_=="concaveFaces"?concavityColors[2]:
                                   id_=="surface"?"#80a3b4":id_=="refined"?"#d8a26b":id_=="hull"?"#5f9f9c":"#cf693e");
            if (preview_) target.setBrush(wire?QBrush(Qt::NoBrush):QBrush(meshColor));
            QPolygonF polygon;
            int paintedLayer=-1;
            for (const int index:order) {
                polygon.clear();
                for (const auto vertex:data_->faces[index]) {
                    const auto point=projected[vertex];
                    polygon.append(origin+QPointF(point.x()*scale,point.y()*scale));
                }
                if (!plot.intersects(polygon.boundingRect())) continue;
                if (!layers.isEmpty() && paintedLayer!=layers[index]) {
                    paintedLayer=layers[index];
                    target.setOpacity(paintedLayer==1 ? 0.48 : 1);
                    target.setBrush(QColor(concavityColors[paintedLayer]));
                    target.setPen(paintedLayer==0 ? QPen(QColor(66,104,115,145),0.65) :
                                  paintedLayer==1 ? QPen(QColor("#95431e"),0.65) : QPen(QColor("#781043"),1.35));
                }
                const auto scalar=preview_?0:data_->fields[field_][index];
                if (!preview_) target.setBrush(valueColor(high_>low_?(scalar-low_)/(high_-low_):0.5));
                target.drawPolygon(polygon);
                if (!preview_) painted_.append({polygon,scalar});
            }
            target.setOpacity(1);
        };
        if (preview_ && data_->faces.size()>7000) {
            const std::array view{yaw_,pitch_,scale,origin.x(),origin.y(),double(width()),double(height()),devicePixelRatioF()};
            if (view!=meshImageView_ || meshImage_.isNull()) {
                meshImageView_=view;
                meshImage_=QImage((QSizeF(size())*devicePixelRatioF()).toSize(),QImage::Format_ARGB32_Premultiplied);
                meshImage_.setDevicePixelRatio(devicePixelRatioF());
                meshImage_.fill(Qt::transparent);
                QPainter layer(&meshImage_);
                layer.setClipRect(plot);
                paintSurface(layer);
            }
            painter.drawImage(QPointF(0,0),meshImage_);
        } else {
            paintSurface(painter);
        }
        if (preview_ && id_=="surface") {
            const auto info=property("geometryPreparation").toJsonObject();
            auto screen=[&](const QJsonArray& v) {
                auto p=rotate(QVector3D(v[0].toDouble(),v[1].toDouble(),v[2].toDouble())-centre_);
                return origin+QPointF(p.x()*scale,p.y()*scale);
            };
            painter.setRenderHint(QPainter::Antialiasing);
            for (size_t i=0;i<issueKeys.size();++i) {
                const auto lines=info[issueKeys[i]].toArray();
                painter.setPen(QPen(QColor(issueColors[i]),i==1?5:2.5,Qt::SolidLine,Qt::RoundCap));
                for (const auto& line:lines) {
                    const auto ends=line.toArray();
                    if (ends.size()!=2) continue;
                    painter.drawLine(screen(ends[0].toArray()),screen(ends[1].toArray()));
                }
            }
        }
        const auto drawBox=[&](const QVector<QVector3D>& points,const QColor& color,Qt::PenStyle style) {
            if (points.size()!=8) return;
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(color,1.25,style));
            for (int i=0;i<8;++i) for (int bit : {1,2,4}) {
                if (i&bit) continue;
                const auto a=points[i], b=points[i|bit];
                painter.drawLine(origin+QPointF(a.x(),a.y())*scale,origin+QPointF(b.x(),b.y())*scale);
            }
        };
        if (boundsVisible_) {
            drawBox(domain,QColor("#507f99"),Qt::SolidLine);
            drawBox(band,QColor("#b67820"),Qt::DashLine);
        }
        painter.restore();

        const auto ink=palette().text().color();
        const QPointF axle(plot.left()+28,plot.bottom()-28);
        painter.setRenderHint(QPainter::Antialiasing);
        const std::array<QVector3D,3> axes={QVector3D(1,0,0),QVector3D(0,1,0),QVector3D(0,0,1)};
        const std::array<QColor,3> axisColors={QColor("#bf4b47"),QColor("#29844f"),QColor("#3982c4")};
        for (int i=0;i<3;++i) {
            const auto v=rotate(axes[i]);
            const auto offset=QPointF(v.x(),v.y())*20;
            if(std::hypot(offset.x(),offset.y())<3) continue;
            painter.setPen(QPen(axisColors[i],2));
            painter.drawLine(axle,axle+offset);
            painter.drawText(axle+offset*1.25+QPointF(-3,4), QString(QChar('X'+i)));
        }

        if (preview_) {
            setProperty("openfoam_mesh_zoom",zoom_);
            setProperty("openfoam_paint_ms",paintTime.elapsed());
            if (!backgroundAcknowledged_ && acknowledgementCount_>0 && isVisible()) {
                const QDir directory(acknowledgementPath_);
                if (directory.exists("background.raw")) {
                    QFile receipt(directory.filePath("background.seen"));
                    const auto value=QByteArray::number(acknowledgementCount_);
                    backgroundAcknowledged_=receipt.open(QIODevice::WriteOnly) && receipt.write(value)==value.size()
                        && receipt.flush();
                }
            }
            return;
        }
        const QRectF bar(plot.right()+15,plot.top()+30,13,qMax(35.,plot.height()-56));
        QLinearGradient gradient(bar.bottomLeft(),bar.topLeft());
        for (size_t i=0;i<ramp.size();++i) gradient.setColorAt(double(i)/(ramp.size()-1),ramp[i]);
        painter.fillRect(bar,gradient);
        painter.setPen(ink);
        painter.drawText(QPointF(bar.left(),bar.top()-9),QString::fromUtf8(fieldUnits[field_]));
        const auto tickText=[](double value) {
            return QString::number(value,'g',4);
        };
        for (int i=0;i<=4;++i) {
            const auto fraction=i/4.;
            const auto y=bar.bottom()-fraction*bar.height();
            painter.drawLine(QPointF(bar.right(),y),QPointF(bar.right()+4,y));
            painter.drawText(QPointF(bar.right()+8,y+4),tickText(low_+(high_-low_)*fraction));
        }
        setProperty("openfoam_paint_ms",paintTime.elapsed());
    }
    void resizeEvent(QResizeEvent* event) override { fit_=0; QWidget::resizeEvent(event); }
    void mousePressEvent(QMouseEvent* event) override {
        previous_=event->position();
        if(event->button()==Qt::MiddleButton||event->button()==Qt::RightButton) {
            setCursor(Qt::ClosedHandCursor);event->accept();return;
        }
        if(event->button()==Qt::LeftButton) {
            for(auto it=painted_.crbegin();it!=painted_.crend();++it) {
                if(!it->first.containsPoint(event->position(),Qt::OddEvenFill)) continue;
                QToolTip::showText(event->globalPosition().toPoint(),QString("%1 %2")
                    .arg(tableNumber::display(it->second),QString::fromUtf8(fieldUnits[field_])),this);
                break;
            }
        }
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        const auto delta=event->position()-previous_;
        previous_=event->position();
        if(event->buttons() & Qt::MiddleButton) {
            yaw_+=delta.x()*0.008;
            pitch_=std::clamp(pitch_+delta.y()*0.008,-1.56,1.56);
        } else if(event->buttons() & Qt::RightButton) pan_+=delta;
        else return;
        cameraMoved_=true;
        update();
    }
    void mouseReleaseEvent(QMouseEvent*) override { unsetCursor(); }
    void mouseDoubleClickEvent(QMouseEvent*) override { reset(); }
    void wheelEvent(QWheelEvent* event) override {
        cameraMoved_=true;
        const auto old=zoom_;
        zoom_=std::clamp(zoom_*std::pow(1.17,event->angleDelta().y()/120.),0.3,30.);
        const auto centre=plotRect().center();
        pan_=event->position()-centre+(centre+pan_-event->position())*(zoom_/old);
        update();
        event->accept();
    }

private:
    QRectF plotRect() const {
        const int rightMargin=preview_ ? 9 : qMax(111,45+fontMetrics().horizontalAdvance("-9.999e+999"));
        return QRectF(rect()).adjusted(9,8,-rightMargin,-11);
    }

    const bool preview_;
    QLabel* legend_=nullptr;
    QImage meshImage_;
    QString acknowledgementPath_;
    int acknowledgementCount_=0;
    bool backgroundAcknowledged_=false;
    std::array<double,8> meshImageView_{};
    QString id_;
    QJsonArray domain_, band_;
    std::shared_ptr<const Surface> data_;
    std::optional<FieldRanges> ranges_;
    QVector<std::pair<QPolygonF,double>> painted_;
    QPointF previous_,pan_,fitCentre_;
    QVector3D centre_;
    int sliceAxis_=-1;
    double yaw_=0,pitch_=0,zoom_=1,fit_=0,low_=0,high_=1;
    int field_=0;
    bool mesh_=false,boundsVisible_=false,cameraMoved_=false;
};

OpenFoamView::OpenFoamView(QWidget* parent,bool meshPreview, bool samplePreview) : QWidget(parent), meshPreview_(meshPreview), samplePreview_(samplePreview) {
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(9,8,9,8);
    surface_=new OpenFoamChoiceTable(this);
    surface_->setObjectName(meshPreview_?"OpenFoamMeshSurface":"OpenFoamSurface");
    field_=new OpenFoamChoiceTable(this);
    field_->setObjectName(meshPreview_?"OpenFoamMeshField":"OpenFoamField");
    // Both choices describe the active plot, independent of keyboard focus.
    surface_->setProperty("studio_persistent_choice",true);
    field_->setProperty("studio_persistent_choice",true);
    for(int i=0;i<int(fieldNames.size());++i) field_->addItem(uiText(fieldNames[i]),i);
    field_->selectRow(0);
    time_=new QLabel(this);
    if (!meshPreview_ && !samplePreview_) {
        auto font=time_->font();
        font.setFeature("tnum",1);
        time_->setFont(font);
        time_->setAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    }
    if (!meshPreview_) {
        mesh_=new QCheckBox(this);
        mesh_->setObjectName("OpenFoamMeshLines");
        bindUiText(mesh_,"text","网格线");
        auto* bar=new QHBoxLayout;
        bar->addStretch(1);
        bar->addWidget(mesh_);
        bar->addWidget(time_);
        layout->addLayout(bar);
    }
    auto* content=new QHBoxLayout;
    auto* choices=new QVBoxLayout;
    surface_->setFixedWidth(170);
    field_->setFixedWidth(samplePreview_?145:170);
    if (samplePreview_) surface_->hide();
    else choices->addWidget(surface_);
    if (meshPreview_) field_->hide();
    else choices->addWidget(field_);
    content->addLayout(choices);
    stack_=new QStackedLayout;
    canvas_=new Canvas(this,meshPreview_);
    if (meshPreview_) canvas_->setObjectName("OpenFoamMeshCanvas");
    if (samplePreview_) canvas_->setObjectName("OpenFoamSampledSliceCanvas");
    empty_=new QLabel(this);
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignCenter);
    stack_->addWidget(empty_);
    stack_->addWidget(canvas_);
    content->addLayout(stack_,1);
    layout->addLayout(content,1);
    if (mesh_) connect(mesh_,&QCheckBox::toggled,canvas_,&Canvas::setMesh);
    connect(field_,&QTableWidget::currentCellChanged,canvas_,&Canvas::setField);
    if (meshPreview_) {
        meshDisplay_=new QToolButton(this);
        meshDisplay_->setObjectName("OpenFoamMeshDisplay");
        meshDisplay_->setMinimumHeight(32);
        bindUiText(meshDisplay_,"text","显示");
        auto* menu=new QMenu(meshDisplay_);
        auto* bounds=menu->addAction(QString{});
        bounds->setIcon(studioIcon("Wireframe"));
        bounds->setObjectName("OpenFoamMeshBounds");
        bounds->setCheckable(true);
        bindUiText(bounds,"text","计算域与水线加密区");
        connect(bounds,&QAction::toggled,canvas_,&Canvas::showBounds);
        studio_motion::installMenu(menu);
        meshDisplay_->setMenu(menu);
        meshDisplay_->setPopupMode(QToolButton::InstantPopup);

        meshLoader_=new QFutureWatcher<SurfaceData>(this);
        connect(meshLoader_,&QFutureWatcherBase::finished,this,[this] {
            const auto path=std::exchange(meshLoadingPath_,{});
            if (!liveMeshStage_.isEmpty() && loadingFrame_["stage"]==liveMeshStage_ &&
                loadingFrame_["directory"]==directory_) {
                meshLoadedPath_=path;
                loadedFrame_=loadingFrame_;
                liveMesh_=meshLoader_->result();
                showSurface();
            }
            preloadMesh();
        });
    }
    connect(surface_,&QTableWidget::currentCellChanged,this,[this] {
        if (meshPreview_) followMesh_=surface_->currentData().toString()==latestMesh_;
        playbackEnded_=false;
        stopPlayback();
        showSurface();
    });
    auto* actions=new QHBoxLayout;
    if (!meshPreview_ && !samplePreview_) {
        frame_=new QComboBox(this);
        frame_->setObjectName("OpenFoamFrame");
        bindUiText(frame_,"accessibleName","保存时间");
        play_=new QPushButton(this);
        play_->setObjectName("OpenFoamPlayback");
        play_->setAutoDefault(false);
        playback_=new QTimer(this);
        playback_->setTimerType(Qt::PreciseTimer);
        playback_->setSingleShot(true);
        preload_=new QFutureWatcher<SurfaceData>(this);
        rangeLoader_=new QFutureWatcher<std::optional<FieldRanges>>(this);
        connect(rangeLoader_,&QFutureWatcherBase::finished,this,[this] {
            const auto region=std::exchange(rangeRegion_,{});
            if (!rangeLoader_->isCanceled()) {
                const auto ranges=rangeLoader_->result();
                if (ranges) playbackRanges_.insert(region,*ranges);
                else if (playing_ && surface_->currentData()==region) {
                    stopPlayback();
                    return;
                }
            }
            if (!playbackClock_.isValid()) preparePlayback();
        });
        connect(preload_,&QFutureWatcherBase::finished,this,[this] {
            preloadInFlight_=false;
            if (preloadJobGeneration_!=preloadGeneration_) {
                preloadNextFrame();
                return;
            }
            nextSurface_=preload_->result();
            nextReady_=true;
            if (waitingForFrame_) advancePlayback();
        });
        connect(frame_,&QComboBox::currentIndexChanged,this,[this] {
            if (!advancing_) {
                playbackEnded_=false;
                stopPlayback();
            }
            selectFrame();
        });
        connect(play_,&QPushButton::clicked,this,[this] {
            if (playing_) {
                stopPlayback();
                return;
            }
            if (frame_->count()<2) return;
            if (playbackEnded_ || frame_->currentIndex()==frame_->count()-1) frame_->setCurrentIndex(0);
            playing_=true;
            play_->setText(uiText("暂停"));
            preparePlayback();
        });
        connect(playback_,&QTimer::timeout,this,&OpenFoamView::advancePlayback);
        actions->addWidget(frame_);
        actions->addWidget(play_);
    }
    export_=new QPushButton(this);
    export_->setObjectName(samplePreview_?"OpenFoamExportSampledSlice":"OpenFoamExportVtk");
    export_->setAutoDefault(false);
    if (meshPreview_) {
        actions->addWidget(meshDisplay_);
        actions->addWidget(export_);
        actions->addStretch();
        choices->addLayout(actions);
        choices->addWidget(time_);
        time_->hide();
    } else {
        actions->addStretch();
        actions->addWidget(export_);
        layout->addLayout(actions);
    }
    choices->addStretch(1);
    connect(export_,&QPushButton::clicked,this,[this] {
        const auto input=surfacePath();
        if (input.isEmpty()) return;
        const auto filename=studioSaveFile(this,uiText("导出当前视图 VTK"),QFileInfo(input).fileName(),"VTK (*.vtk)");
        if (filename.isEmpty()) return;
        const auto failed=[this] {
            time_->setText(uiText("导出失败。"));
            time_->show();
        };
        updateTime();
        QFile source(input);
        QSaveFile out(filename);
        if (!source.open(QIODevice::ReadOnly)||!out.open(QIODevice::WriteOnly)) {
            failed();
            return;
        }
        while (!source.atEnd()) {
            const auto block=source.read(1024*1024);
            if (block.isEmpty() || out.write(block)!=block.size()) { failed(); return; }
        }
        if (!out.commit()) failed();
    });
    bindUiRefresh(this,[this]{translate();});
    setCase({}, {});
}

void OpenFoamView::setCase(const QString& directory,const QJsonObject& fields,bool failed,int sliceAxis,bool meshRunning) {
    stopPlayback();
    const bool sameCase=directory_==directory;
    const auto nextFiles=fields["surfaces"].toObject();
    if (frame_) {
        playbackEnded_=false;
        playbackRanges_.clear();
    }
    if (!meshPreview_ || !sameCase) loaded_.clear();
    else {
        for (auto it=loaded_.begin();it!=loaded_.end();) {
            if (files_[it.key()]!=nextFiles[it.key()]) it=loaded_.erase(it);
            else ++it;
        }
        for (const auto* layer:concavityLayers) {
            if (files_[layer]==nextFiles[layer]) continue;
            loaded_.remove("concavity");
            break;
        }
    }
    if (!sameCase) canvas_->setSurface({}, {}, -1, 0);
    if (meshPreview_ && !sameCase) {
        followMesh_=true;
        displayedMeshPath_.clear();
        meshLoadedPath_.clear();
        loadedFrame_={};
        liveMesh_.reset();
    }
    directory_=directory;
    sliceAxis_=sliceAxis;
    pressureScale_=fields["pressure_scale_pa"].toDouble();
    files_=nextFiles;
    failed_=failed;
    timeSeconds_=fields["time_s"].toDouble();
    if (meshPreview_) {
        canvas_->setProperty("geometryPreparation",fields["preparation"].toObject());
        meshRunning_=meshRunning;
        latestMesh_=fields["latest_surface"].toString(files_.contains("hull") ? QStringLiteral("hull") : QString{});
        if (files_.contains("concaveCells") || files_.contains("concaveFaces")) latestMesh_="concavity";
        liveFrame_=meshRunning_ ? fields["live"].toObject() : QJsonObject{};
        liveMeshPath_=surfacePath(liveFrame_["path"].toString());
        liveMeshStage_=liveMeshPath_.isEmpty()?QString{}:liveFrame_["stage"].toString();
        if (!liveMeshStage_.isEmpty()) latestMesh_=liveMeshStage_;
        preloadMesh();
        canvas_->setBounds(fields["domain"].toArray(),fields["refinement"].toArray());
    }
    else if (frame_) {
        frames_=fields["frames"].toArray();
        if (frames_.isEmpty() && !files_.isEmpty()) frames_.append(fields);
        const QSignalBlocker block(frame_);
        frame_->clear();
        timeDecimals_=0;
        for (const auto& frame:frames_) {
            const auto number=QString::number(frame.toObject()["time_s"].toDouble(),'g',12);
            frame_->addItem(number+" s");
            const auto point=number.indexOf('.');
            if (number.contains('e')) timeDecimals_=-1;
            if (timeDecimals_>=0 && point>=0) timeDecimals_=qMax(timeDecimals_,int(number.size()-point-1));
        }
        frame_->setCurrentIndex(frame_->count()-1);
        frame_->setEnabled(frame_->count()>1);
        play_->setEnabled(frame_->count()>1);
    }
    translate();
}

void OpenFoamView::selectFrame() {
    if (frame_->currentIndex()<0 || frame_->currentIndex()>=frames_.size()) return;
    const auto current=frames_.at(frame_->currentIndex()).toObject();
    const auto oldRegions=files_.keys();
    files_=current["surfaces"].toObject();
    timeSeconds_=current["time_s"].toDouble();
    loaded_.clear();
    const auto id=surface_->currentData().toString();
    if (advancing_ && nextReady_ && !id.isEmpty() && nextPath_==surfacePath())
        loaded_.insert(id,nextSurface_);
    if (oldRegions!=files_.keys()) translate();
    else {
        updateTime();
        showSurface();
    }
}

void OpenFoamView::hideEvent(QHideEvent* event) {
    stopPlayback();
    QWidget::hideEvent(event);
}

void OpenFoamView::stopPlayback() {
    if (!playback_) return;
    playback_->stop();
    playbackClock_.invalidate();
    if (!rangeRegion_.isEmpty()) rangeLoader_->cancel();
    ++preloadGeneration_;
    playing_=waitingForFrame_=nextReady_=false;
    nextSurface_.reset();
    nextPath_.clear();
    play_->setText(uiText("播放"));
}

void OpenFoamView::preparePlayback() {
    if (!playing_) return;
    const auto region=surface_->currentData().toString();
    if (region.isEmpty()) {
        stopPlayback();
        return;
    }
    if (playbackRanges_.contains(region)) {
        showSurface();
        playbackStartTime_=timeSeconds_;
        playbackClock_.start();
        scheduleNextFrame(frame_->currentIndex()+1);
        return;
    }
    if (!rangeRegion_.isEmpty()) return;
    rangeRegion_=region;
    auto promise=std::make_shared<QPromise<std::optional<FieldRanges>>>();
    rangeLoader_->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise,region,frames=frames_,directory=directory_,pressureScale=pressureScale_] {
        promise->start();
        const auto root=QFileInfo(directory).canonicalFilePath();
        std::optional<FieldRanges> ranges;
        for (const auto& frame:frames) {
            if (promise->isCanceled()) break;
            const auto path=caseSurfacePath(root,frame.toObject()["surfaces"].toObject()[region].toString());
            if (path.isEmpty()) continue;
            const auto data=Surface::read(path,false,pressureScale);
            if (!data) continue;
            FieldRanges current{};
            for (size_t field=0;field<current.size();++field) {
                const auto& values=data->fields[field];
                if (values.isEmpty()) continue;
                const auto [low,high]=std::minmax_element(values.cbegin(),values.cend());
                current[field]={*low,*high};
            }
            if (!ranges) ranges=current;
            else for (size_t field=0;field<current.size();++field) {
                auto& [low,high]=(*ranges)[field];
                low=std::min(low,current[field].first);
                high=std::max(high,current[field].second);
            }
        }
        promise->addResult(ranges);
        promise->finish();
    });
}

void OpenFoamView::scheduleNextFrame(int index) {
    const auto region=surface_->currentData().toString();
    for (;index<frames_.size();++index) {
        nextPath_=surfacePath(frames_.at(index).toObject()["surfaces"].toObject()[region].toString());
        if (!nextPath_.isEmpty()) break;
    }
    if (index>=frames_.size()) {
        playbackEnded_=true;
        stopPlayback();
        return;
    }
    nextFrame_=index;
    const auto delayMs=(frames_.at(index).toObject()["time_s"].toDouble()-playbackStartTime_)*1000.-playbackClock_.elapsed();
    nextSurface_.reset();
    nextReady_=false;
    waitingForFrame_=false;
    playback_->start(int(std::clamp(std::round(delayMs),1.,double(std::numeric_limits<int>::max()))));
    preloadNextFrame();
}

void OpenFoamView::preloadNextFrame() {
    if (!playing_ || nextReady_ || preloadInFlight_) return;
    preloadInFlight_=true;
    preloadJobGeneration_=preloadGeneration_;
    auto promise=std::make_shared<QPromise<SurfaceData>>();
    preload_->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise,path=nextPath_,pressureScale=pressureScale_] {
        promise->start();
        promise->addResult(Surface::read(path,false,pressureScale));
        promise->finish();
    });
}

void OpenFoamView::preloadMesh() {
    if (!meshLoader_ || liveMeshPath_.isEmpty() || meshLoadedPath_==liveMeshPath_ || !meshLoadingPath_.isEmpty())
        return;
    meshLoadingPath_=liveMeshPath_;
    loadingFrame_=liveFrame_;
    loadingFrame_["directory"]=directory_;
    auto promise=std::make_shared<QPromise<SurfaceData>>();
    meshLoader_->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise,path=meshLoadingPath_] {
        promise->start();
        auto data=Surface::read(path,true,0);
        if (data && QFileInfo(path).fileName().startsWith("changedFaces_") && data->faces.size()>4800) {
            // Uniformly sample the ordered face set for the interactive canvas.
            // Export continues to use the complete OpenFOAM face set.
            auto sampled=std::make_shared<Surface>();
            sampled->vertices=data->vertices;
            sampled->centre=data->centre;
            sampled->faces.reserve(4800);
            for (qsizetype i=0;i<4800;++i) sampled->faces.append(data->faces[i*data->faces.size()/4800]);
            data=std::move(sampled);
        }
        promise->addResult(std::move(data));
        promise->finish();
    });
}

void OpenFoamView::advancePlayback() {
    if (!playing_) return;
    if (!nextReady_) {
        waitingForFrame_=true;
        return;
    }
    if (!nextSurface_) {
        scheduleNextFrame(nextFrame_+1);
        return;
    }
    const QScopedValueRollback advance(advancing_,true);
    frame_->setCurrentIndex(nextFrame_);
    if (playing_) scheduleNextFrame(frame_->currentIndex()+1);
}

void OpenFoamView::translate() {
    const auto id=meshPreview_ && followMesh_ ? latestMesh_ : surface_->currentData().toString();
    const QSignalBlocker block(surface_);
    surface_->clearChoices();
    surface_->setHeading(uiText("显示区域"));
    const auto add=[this](const auto& names) {
        for(const auto& surface:names) {
            const auto key=QString::fromLatin1(surface.id);
            if (files_.contains(key) || key==liveMeshStage_ || (latestMesh_=="concavity" && key=="concavity")) {
                const auto label=pressureScale_>0 && key=="waterline" ? "水平切面" : surface.label;
                surface_->addItem(uiText(label),key);
            }
        }
    };
    if (meshPreview_) add(meshNames);
    else add(surfaceNames);
    const auto restored=surface_->findData(id);
    surface_->selectRow(qMax(0,restored));
    surface_->fitRows();
    field_->setHeading(uiText("流场变量"));
    const int selectedField=field_->currentData().toInt();
    const int fieldCount=pressureScale_>0 ? 2 : int(fieldNames.size());
    {
        const QSignalBlocker fieldsBlock(field_);
        field_->clearChoices();
        for (int i=0;i<fieldCount;++i) field_->addItem(uiText(fieldNames[i]),i);
        field_->selectRow(selectedField<fieldCount ? selectedField : 0);
    }
    field_->fitRows();
    const auto exportDescription=uiText(pressureScale_>0 ? "导出 VTK（p 为运动学压力，单位 m²/s²）" : "导出当前视图 VTK");
    setStudioFormatButton(export_,"VTK",exportDescription);
    if (play_) play_->setText(uiText(playing_?"暂停":"播放"));
    if (frame_) {
        const auto metrics=time_->fontMetrics();
        int width=metrics.horizontalAdvance(uiText("导出失败。"));
        for (const auto& frame:frames_)
            width=qMax(width,metrics.horizontalAdvance(flowTimeText(frame.toObject()["time_s"].toDouble(),timeDecimals_)));
        time_->setFixedWidth(width+2);
    }
    updateTime();
    showSurface();
}

void OpenFoamView::updateTime() {
    if (meshPreview_) time_->hide();
    else time_->setText(files_.isEmpty()?QString{}:flowTimeText(timeSeconds_,timeDecimals_));
}

void OpenFoamView::showSurface() {
    const auto id=surface_->currentData().toString();
    const bool useLive=meshRunning_ && followMesh_ && !liveMeshStage_.isEmpty() && id==liveMeshStage_;
    const bool live=useLive && loadedFrame_["stage"]==id && bool(liveMesh_);
    if (useLive && !live && meshLoadedPath_!=liveMeshPath_) return;
    const auto load=[this](const QString& key) {
        if (!loaded_.contains(key))
            loaded_.insert(key,Surface::read(surfacePath(files_[key].toString()),meshPreview_,pressureScale_));
        return loaded_.value(key);
    };
    const bool concavity=meshPreview_ && id=="concavity";
    if (concavity && !loaded_.contains(id)) {
        std::array<SurfaceData,3> layers;
        for (size_t layer=0;layer<layers.size();++layer)
            if (files_.contains(concavityLayers[layer])) layers[layer]=load(concavityLayers[layer]);
        loaded_.insert(id,Surface::concavityOverlay(layers));
    }
    const auto data=live?liveMesh_:id.isEmpty()?SurfaceData{}:load(id);
    if (meshPreview_) {
        displayedMeshPath_=live?meshLoadedPath_:surfacePath(files_[id].toString());
        canvas_->setProperty("openfoam_mesh_iteration",live?loadedFrame_["time"].toString():QString{});
        canvas_->setProperty("openfoam_mesh_worker_pid",live?loadedFrame_["worker_pid"].toInteger():0);
        canvas_->setMeshLegend(concavity && loaded_.value("concaveCells"),
                                    concavity && loaded_.value("concaveFaces"),id=="surface");
    }
    const bool enabled=bool(data);
    if (samplePreview_) setProperty("openfoam_sample_ready",enabled);
    surface_->setEnabled(surface_->rowCount()>0);
    field_->setEnabled(enabled);
    if (mesh_) mesh_->setEnabled(enabled);
    if (meshDisplay_) meshDisplay_->setEnabled(enabled);
    export_->setEnabled(enabled && !concavity);
    empty_->setText(meshPreview_?uiText("网格生成后显示预览。"):
        (failed_||!id.isEmpty())?uiText("流场数据不可用，请查看采样日志。"):uiText(samplePreview_?"采样后显示切面。":"计算完成后显示彩色流场。"));
    stack_->setCurrentWidget(enabled?static_cast<QWidget*>(canvas_):empty_);
    canvas_->acknowledgeBackgroundOnPaint(live && id=="background" ? QFileInfo(meshLoadedPath_).absolutePath() : QString{},
        live && id=="background" ? loadedFrame_["time"].toString().toInt() : 0);
    const auto ranges=playbackRanges_.constFind(id);
    canvas_->setSurface(id,data,sliceAxis_,field_->currentData().toInt(),
        ranges==playbackRanges_.cend() ? std::nullopt : std::optional<FieldRanges>(*ranges));
}

QString OpenFoamView::surfacePath() const {
    if (meshPreview_) return displayedMeshPath_;
    return surfacePath(files_[surface_->currentData().toString()].toString());
}

QString OpenFoamView::surfacePath(const QString& relative) const {
    if (directory_.isEmpty()) return {};
    return caseSurfacePath(QFileInfo(directory_).canonicalFilePath(),relative);
}
