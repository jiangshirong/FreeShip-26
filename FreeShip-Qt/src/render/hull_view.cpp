#include "core/interior.h"
#include "core/equipment_shapes.h"
#include <QVector3D>
#include "core/equipment_mount.h"
#include "app/ui_language.h"
#include "app/modeling_length_unit.h"
#include "app/studio_theme.h"
#include "app/math_notation.h"
#include "hull_view.h"
#include "view_rotation_ring.h"
#include <QPointer>
#include "core/arrangement_model.h"
#include "hull_line_palette.h"
#include "viewport_camera.h"
#include "text_style.h"
#include "underwater_color.h"
#include "background_geometry.h"
#include "body_projection.h"
#include "curvature_comb.h"
#include "curve_edit_motion.h"
#include "auxiliary_geometry.h"
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QPainterPathStroker>
#include <QThreadPool>
#include <QThread>
#include <future>
#include "hull_gpu.h"
#include "view_overlay.h"
#include <QTimer>
#include <QHideEvent>
#include <QShowEvent>
#include <QJsonArray>
#include <QActionGroup>
#include <QContextMenuEvent>
#include <QMenu>
#include <QElapsedTimer>
#include <QFocusEvent>
#include <QGridLayout>
#include <QHash>
#include <QKeyEvent>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QPaintEvent>
#include <QApplication>
#include <QResizeEvent>
#include <QSet>
#include <QShortcut>
#include <QToolButton>
#include <QSignalBlocker>
#include <QWheelEvent>
#include <utility>
#include <QVarLengthArray>
#include <QAbstractAnimation>
#include <QStyleOptionSpinBox>
#include <QVariantAnimation>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>
#include <queue>
#include <tuple>

namespace {
const QCursor& flowlinePlacementCursor(){
    static const auto cursor=[]{
        QPixmap pixmap(32,32);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath lines;
        lines.moveTo(3,10);lines.lineTo(17,10);
        lines.moveTo(10,3);lines.lineTo(10,17);
        for(int y:{19,24}){
            lines.moveTo(12,y);
            lines.cubicTo(17,y-5,22,y+5,29,y-1);
        }
        painter.setPen(QPen(Qt::white,4,Qt::SolidLine,Qt::RoundCap));
        painter.drawPath(lines);
        painter.setPen(QPen(QColor("#00675c"),1.8,Qt::SolidLine,Qt::RoundCap));
        painter.drawPath(lines);
        painter.end();
        return QCursor(pixmap,10,10);
    }();
    return cursor;
}

constexpr bool isRotationTransform(HullTransform tool){
    return tool==HullTransform::Rotate||tool==HullTransform::RotateMidship;
}
struct DisplayModeEntry { const char* key; const char* text; const char* icon; HullShade shade=HullShade::Flat; };
constexpr DisplayModeEntry displayModes[]{
    {"wireframe","线框","Wireframe"}, {"fill","填色","FillColor"},
    {"shade_1","高斯曲率","GaussianCurvature",HullShade::Gaussian},
    {"shade_2","可展性检查","Developability",HullShade::Developable},
    {"shade_3","斑马纹","Zebra",HullShade::Zebra},
    {"inspect_faces","控制面分布","InspectControlFaces"},
};
const DisplayModeEntry* displayModeEntry(const QString& key){
    for(const auto& entry:displayModes)if(key==QLatin1String(entry.key))return &entry;
    return nullptr;
}
struct SelectionModeEntry {HullEntity kind;const char* text;const char* icon;};
constexpr SelectionModeEntry selectionModes[]{
    {HullEntity::Point,"选择控制点","Point"},{HullEntity::Edge,"选择边","Edge"},
    {HullEntity::Face,"选择面","Face"},{HullEntity::Equipment,"选择对象","Object"},
    {HullEntity::Layer,"选择图层","Layers"},
    {HullEntity::Curve,"选择控制曲线","NewCurve"},{HullEntity::Flowline,"选择流线","Flowlines"}
};
class SelectionModeMenu final : public QMenu {
public:
    SelectionModeMenu(HullView& view,QWidget* parent):QMenu(parent),view_(view){}

protected:
    bool event(QEvent* event) override {
        if(event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress){
            const auto* key=static_cast<QKeyEvent*>(event);
            const int row=key->key()-Qt::Key_1;
            const auto entries=actions();
            if(key->modifiers()==Qt::NoModifier&&row>=0&&row<entries.size()){
                // The popup owns these keys while open. Let its view update the
                // mode without activating a menu action that could close it.
                if(event->type()==QEvent::KeyPress&&!key->isAutoRepeat()&&
                   view_.chooseSelectionModeByKey(key->key()))
                    setActiveAction(entries.at(row));
                event->accept();
                return true;
            }
        }
        return QMenu::event(event);
    }

private:
    HullView& view_;
};
QToolButton* canvasModeButton(QWidget* parent,const char* name){
    auto* button=new QToolButton(parent);
    button->setObjectName(name);
    button->setFixedSize(28,28);
    button->setIconSize(QSize(19,19));
    button->setFocusPolicy(Qt::StrongFocus);
    setStudioStyle(button,
        "QToolButton {background:#f6f9f7;border:1px solid #c7dbd2;border-radius:4px;padding:2px;}"
        "QToolButton:hover,QToolButton:focus {background:#e5f2ec;border-color:#84aa9c;}"
        "QToolButton:pressed {background:#d6ebe2;}"
        "QToolButton:disabled {background:#eef3f0;}"
        "QToolButton::menu-indicator {width:0;height:0;image:none;}");
    button->setPopupMode(QToolButton::InstantPopup);
    return button;
}
// Rasterize the union of round-ended segments into an 8-bit coverage mask. Work
// across the narrow stroke, even for a long diagonal. All positions are physical pixels.
static void shellStroke(QImage& mask,QPointF a,QPointF b,double radius,QImage* inner=nullptr,double innerRadius=0.){
    const double margin=radius+.5;const bool steep=std::abs(b.y()-a.y())>std::abs(b.x()-a.x());
    if(steep){a={a.y(),a.x()};b={b.y(),b.x()};}if(a.x()>b.x())std::swap(a,b);
    const int width=steep?mask.height():mask.width(),height=steep?mask.width():mask.height();
    if(b.x()+margin<0||a.x()-margin>width||std::min(a.y(),b.y())-margin>height||std::max(a.y(),b.y())+margin<0)return;
    const double dx=b.x()-a.x(),dy=b.y()-a.y(),slope=dx>0?dy/dx:0;
    // The capsule extends by at most this perpendicular width on each column,
    // including the caps. The rounding below includes boundary pixels.
    const double band=margin*std::sqrt(1+slope*slope);
    const double length2=dx*dx+dy*dy,inv=length2>0?1./length2:0;
    const int lo=int(std::clamp(std::floor(a.x()-margin),0.,double(width))),hi=int(std::clamp(std::ceil(b.x()+margin),0.,double(width)));
    auto* base=mask.bits();const auto stride=mask.bytesPerLine();
    auto* innerPixels=inner?inner->bits():nullptr;
    const double innerMargin=innerRadius+.5;
    for(int x=lo;x<hi;++x){const double rx=x+.5-a.x(),cy=a.y()+std::clamp(rx,0.,dx)*slope;
        const int y0=int(std::clamp(std::floor(cy-band),0.,double(height))),y1=int(std::clamp(std::ceil(cy+band),0.,double(height)));
        for(int y=y0;y<y1;++y){
            const auto index=steep?x*stride+y:y*stride+x;
            auto& outline=base[index];
            if(outline==255&&(!innerPixels||innerPixels[index]==255))continue;
            const double ry=y+.5-a.y(),t=std::clamp((rx*dx+ry*dy)*inv,0.,1.);
            const double ex=rx-t*dx,ey=ry-t*dy,dd=ex*ex+ey*ey;
            if(dd>=margin*margin)continue;
            const double distance=std::sqrt(dd);
            outline=std::max(outline,uchar(std::min(1.,margin-distance)*255+.5));
            if(innerPixels&&distance<innerMargin){
                auto& ink=innerPixels[index];ink=std::max(ink,uchar(std::min(1.,innerMargin-distance)*255+.5));
            }
        }
    }
}
const QColor controlSelectionInk("#1455B0");
const QColor controlSelectionKeyline("#F6FAFF");
const QColor controlFaceSelectionFill(78,146,239,46);
constexpr qreal controlEdgeSelectionWidth=2.6;
constexpr qreal controlFaceSelectionWidth=1.8;
constexpr qsizetype tiledFaceThreshold=256;
bool usesControlSelectionInk(HullEntity kind){return kind==HullEntity::Edge||kind==HullEntity::Face;}
bool isCurveSelection(HullEntity kind){return kind==HullEntity::Curve||kind==HullEntity::Flowline;}
QPen controlSelectionPen(const QColor& color,qreal width){
    return {color,width,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin};
}
void updateSelectionStroke(QImage& pixels,const QImage& border,const QImage& ink,QRect area){
    if(pixels.isNull()||area.isEmpty())return;
    QRgb blue[256],halo[256];
    for(int i=0;i<256;++i){
        blue[i]=qPremultiply(qRgba(controlSelectionInk.red(),controlSelectionInk.green(),controlSelectionInk.blue(),i));
        halo[i]=qPremultiply(qRgba(controlSelectionKeyline.red(),controlSelectionKeyline.green(),controlSelectionKeyline.blue(),i));
    }
    area=area.intersected(pixels.rect());
    for(int y=area.top();y<=area.bottom();++y){
        auto* out=reinterpret_cast<QRgb*>(pixels.scanLine(y));
        const auto* borders=border.constScanLine(y);
        const auto* inks=ink.constScanLine(y);
        for(int x=area.left();x<=area.right();++x)
            out[x]=blue[inks[x]]+halo[(borders[x]*(255-inks[x])+127)/255];
    }
}
QImage selectionStrokeImage(const QImage& border,const QImage& ink,qreal dpr){
    QImage pixels(border.size(),QImage::Format_ARGB32_Premultiplied);
    pixels.setDevicePixelRatio(dpr);
    updateSelectionStroke(pixels,border,ink,pixels.rect());
    return pixels;
}
// Screen display only. Bound each replaced span's deviation from its chord.
// Chunking also caps worst-case work on noisy/self-intersecting paths.
QPolygonF screenStroke(const QPolygonF& points,double tolerance){
    if(points.size()<4)return points;
    QPolygonF result;result.append(points.first());
    const auto reduce=[&](auto&& self,int first,int last)->void{
        const auto a=points[first],delta=points[last]-a;
        const double length2=QPointF::dotProduct(delta,delta);
        int split=-1;double worst=tolerance*tolerance;
        for(int i=first+1;i<last;++i){
            const auto v=points[i]-a;
            const auto t=length2>0?std::clamp(QPointF::dotProduct(v,delta)/length2,0.,1.):0.;
            const auto diff=v-delta*t;const auto e=QPointF::dotProduct(diff,diff);
            if(e>worst){worst=e;split=i;}
        }
        if(split!=-1){self(self,first,split);self(self,split,last);}else result.append(points[last]);
    };
    for(int start=0;start<points.size()-1;start+=96)reduce(reduce,start,std::min(start+96,int(points.size()-1)));
    return result;
}
struct Projected { QPointF pixel;double depth,reciprocalW; };
void paintControlHover(QPainter& painter,const QPainterPath& shape,bool point,bool face){
    painter.setPen(QPen(QColor("#008f80"),point?2.2:3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    painter.setBrush(face?QBrush(QColor(0,143,128,30)):QBrush(Qt::NoBrush));
    painter.drawPath(shape);
}


struct FillDepth {
    std::vector<float> pixels;
    QSize size;
    bool flipped=false;
    double scale=1.,offset=0.;

    bool available() const { return !pixels.empty(); }
};

struct SectionOcclusion {
    const FillDepth& depth;
    QRectF fill,viewport;

    bool visible(QPointF point,double z) const {
        // Compare at the same camera and pixel scale as the opaque hull. Allow
        // the neighboring pixel centers for a line running along a steep face.
        if(!fill.contains(point))return true;
        const auto width=depth.size.width(),height=depth.size.height();
        const double x=(point.x()-fill.x())*width/fill.width()-.5;
        const double y=(point.y()-fill.y())*height/fill.height()-.5;
        const int left=std::clamp(int(std::floor(x)),0,width-1);
        const int top=std::clamp(int(std::floor(y)),0,height-1);
        const int right=std::min(left+1,width-1),bottom=std::min(top+1,height-1);
        const auto row=[&](int index){
            const int mapped=depth.flipped?height-1-index:index;
            return depth.pixels.data()+size_t(mapped)*size_t(width);
        };
        const auto a=row(top),b=row(bottom);
        const float surface=std::max({a[left],a[right],b[left],b[right]});
        return depth.offset+depth.scale*z<=surface+2e-6;
    }

    void paint(QPainter& painter,const QVector<Projected>& points) const {
        if(points.size()<2)return;
        const QPen pen=painter.pen();
        const bool dashed=pen.style()!=Qt::SolidLine;
        const double sampleScale=std::max(depth.size.width()/fill.width(),depth.size.height()/fill.height());
        QPolygonF run;
        double length=0.,runStart=0.;
        const auto flush=[&]{
            if(run.size()>=2){
                if(dashed){
                    auto stroke=pen;
                    stroke.setDashOffset(pen.dashOffset()+runStart/std::max(1.,pen.widthF()));
                    painter.setPen(stroke);
                }
                painter.drawPolyline(run);
            }
            run.clear();
        };
        for(qsizetype i=1;i<points.size();++i){
            const auto& a=points[i-1];
            const auto& b=points[i];
            const QPointF delta=b.pixel-a.pixel;
            const double span=std::hypot(delta.x(),delta.y());
            if(!std::isfinite(span)||span==0.)continue;
            double first=0.,last=1.;
            const auto clip=[&](double origin,double direction,double minimum,double maximum){
                if(direction==0.)return origin>=minimum&&origin<=maximum;
                const double lo=(minimum-origin)/direction,hi=(maximum-origin)/direction;
                first=std::max(first,std::min(lo,hi));last=std::min(last,std::max(lo,hi));
                return first<last;
            };
            if(clip(a.pixel.x(),delta.x(),viewport.left(),viewport.right())&&
               clip(a.pixel.y(),delta.y(),viewport.top(),viewport.bottom())){
                if(first>0.)flush();
                const int steps=qMax(1,qCeil(span*(last-first)*sampleScale));
                const auto pixel=[&](double t){return a.pixel+delta*t;};
                for(int step=0;step<steps;++step){
                    const double start=first+(last-first)*step/steps;
                    const double end=first+(last-first)*(step+1)/steps;
                    const double middle=(start+end)*.5;
                    if(visible(pixel(middle),a.depth+(b.depth-a.depth)*middle)){
                        if(run.isEmpty()){runStart=length+span*start;run.append(pixel(start));}
                        if(step+1==steps)run.append(pixel(end));
                    }else if(!run.isEmpty()){
                        run.append(pixel(start));
                        flush();
                    }
                }
                if(last<1.)flush();
            }else flush();
            length+=span;
        }
        flush();
        if(dashed)painter.setPen(pen);
    }
};

struct MotionKnot {
    QPointF numerator;
    double weight=1;
    QPointF pixel()const{return numerator/qMax(weight,1e-6);}
};
struct MotionVertex {
    MotionKnot from,to;
    QPointF pixel(double t)const{
        return (from.numerator+(to.numerator-from.numerator)*t)/qMax(from.weight+(to.weight-from.weight)*t,1e-6);
    }
};
QVector<MotionVertex> reduceMotionStroke(const QVector<MotionVertex>& vertices,double tolerance,bool perspective){
    if(vertices.size()<4)return vertices;
    struct Sample {QPointF from,to;double ratio=1;};
    QVector<Sample> samples;samples.reserve(vertices.size());
    for(const auto& vertex:vertices){
        // Do not reduce projected curves that enter the camera's clipped range.
        if(vertex.from.weight<=1e-6||vertex.to.weight<=1e-6)return vertices;
        samples.append({vertex.from.pixel(),vertex.to.pixel(),vertex.to.weight/vertex.from.weight});
    }
    const auto squared=[](QPointF p){return QPointF::dotProduct(p,p);};
    const auto weightDifference=[](double a,double b){
        return std::min(1.,std::abs(a-b)*.25/(std::min(1.,a)*std::min(1.,b)));
    };
    QVector<MotionVertex> result;result.append(vertices.front());
    const auto append=[&](auto&& self,qsizetype first,qsizetype last)->void{
        const auto& a=samples[first];const auto& b=samples[last];
        const auto fromSpan=b.from-a.from,toSpan=b.to-a.to;
        const double extent=squared(fromSpan)+squared(toSpan);
        const double leftTravel=perspective?std::sqrt(squared(a.to-a.from)):0.;
        const double rightTravel=perspective?std::sqrt(squared(b.to-b.from)):0.;
        double worst=1.;qsizetype split=-1;
        for(qsizetype i=first+1;i<last;++i){
            const auto& p=samples[i];
            const auto from=p.from-a.from,to=p.to-a.to;
            const auto along=extent>0?std::clamp((QPointF::dotProduct(from,fromSpan)+QPointF::dotProduct(to,toSpan))/extent,0.,1.):0.;
            // The same chord parameter at both endpoints bounds the entire
            // affine motion. For perspective add a bound for the difference
            // between the homogeneous interpolation weights.
            const double extra=perspective
                ?(1.-along)*leftTravel*weightDifference(p.ratio,a.ratio)+along*rightTravel*weightDifference(p.ratio,b.ratio)
                :0.;
            const double remaining=tolerance-extra;
            const double error=std::max(squared(from-fromSpan*along),squared(to-toSpan*along));
            const double score=remaining>0?error/(remaining*remaining):2.+extra/tolerance;
            if(score>worst){worst=score;split=i;}
        }
        if(split>=0){self(self,first,split);self(self,split,last);}
        else result.append(vertices[last]);
    };
    for(qsizetype start=0;start<vertices.size()-1;start+=96)
        append(append,start,std::min(start+96,vertices.size()-1));
    return result;
}
QPointF pixelPhase(QPointF origin){return {origin.x()-std::floor(origin.x()),origin.y()-std::floor(origin.y())};}
bool hullMotionEnabled(){
    if(qApp){const auto setting=qApp->property("studio_motion_enabled");if(setting.isValid())return setting.toBool();}
#ifdef Q_OS_WIN
    BOOL animate=TRUE;if(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0))return animate;
#endif
    return true;
}
qint64 interactionTime(){static QElapsedTimer clock;static const bool started=[](){clock.start();return true;}();Q_UNUSED(started);return clock.elapsed();}
double interactionEase(double t){t=std::clamp(t,0.,1.);return 1-std::pow(1-t,3);}
class InteractionDriver final:public QAbstractAnimation {
public:
    explicit InteractionDriver(std::function<void()> tick):tick_(std::move(tick)){}
    int duration()const override{return -1;}
protected:
    void updateCurrentTime(int)override{tick_();}
private:std::function<void()> tick_;
};
constexpr double Pi = 3.14159265358979323846;
const QColor Background(249, 250, 251);
fs::Vec3 subtract(fs::Vec3 a, fs::Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
double dot(fs::Vec3 a, fs::Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
fs::Vec3 cross(fs::Vec3 a, fs::Vec3 b) {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
fs::Vec3 mirrored(fs::Vec3 point) { point.y = -point.y; return point; }
QColor sourceColor(quint32 color) {
    return QColor(color & 255, (color >> 8) & 255, (color >> 16) & 255);
}
bool samePosition(fs::Vec3 a, fs::Vec3 b) { return a.x==b.x && a.y==b.y && a.z==b.z; }
fs::Vec3 weights(fs::Vec3 p,const std::array<fs::Vec3,3>& vertices){
    if(samePosition(p,vertices[0]))return {1,0,0};if(samePosition(p,vertices[1]))return {0,1,0};if(samePosition(p,vertices[2]))return {0,0,1};
    const auto a=subtract(vertices[1],vertices[0]),b=subtract(vertices[2],vertices[0]),c=subtract(p,vertices[0]);
    const double aa=dot(a,a),ab=dot(a,b),bb=dot(b,b),ac=dot(a,c),bc=dot(b,c),d=aa*bb-ab*ab;
    if(std::abs(d)<1e-30)return {1,0,0};const double v=(bb*ac-ab*bc)/d,w=(aa*bc-ab*ac)/d;return {1-v-w,v,w};
}

struct DisplayPoint { fs::EntityId id; fs::Vec3 position; bool locked,batchMovable; QString name; int vertexType; bool leak; };
constexpr int lockedPointKind=5;
int pointMarkerKind(bool locked,bool leak,int vertexType){
    return locked?lockedPointKind:leak?4:std::clamp(vertexType,0,3);
}
struct DisplayEdge { fs::EntityId a, b; bool crease, mirror; fs::EntityId id; qsizetype ia,ib;int faceCount; };
struct ControlEdgeStyle {
    const char* label;
    QPen pen;
};
std::array<ControlEdgeStyle,2> controlEdgeStyles(QColor ordinary,QColor crease){
    return {{{"非折痕边",QPen(ordinary,1.3,Qt::SolidLine,Qt::FlatCap,Qt::RoundJoin)},
             {"折痕边",QPen(crease,2,Qt::DashLine,Qt::FlatCap,Qt::RoundJoin)}}};
}
class EdgeLegendButton final : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent*) override {
        if(!isDown()&&!underMouse()&&!hasFocus())return;
        // The viewport draws the swatch and text. Add only interaction feedback.
        QPainter painter(this);
        auto ink=studioColor(0x398474);painter.setPen(ink);ink.setAlpha(28);
        painter.setBrush(isDown()?QBrush(ink):Qt::NoBrush);
        painter.drawRect(rect().adjusted(0,0,-1,-1));
    }
};
struct ControlEdgeStrokes {
    std::array<QVector<QLineF>,2> lines;
    bool visible=false;
    void add(const DisplayEdge& edge,const QLineF& line){
        lines[edge.crease].append(line);
        visible=visible||(line.dx()*line.dx()+line.dy()*line.dy()>=1.);
    }
    void paint(QPainter& painter,const std::array<ControlEdgeStyle,2>& styles)const{
        for(size_t i=0;i<lines.size();++i)if(!lines[i].isEmpty()){
            painter.setPen(styles[i].pen);
            painter.drawLines(lines[i]);
        }
    }
};
struct DisplayFace {fs::EntityId id;QVector<int> points;bool mirror;fs::EntityId layer=0;};
struct DisplayCurve {fs::EntityId id;bool flow;QColor color;QVector<fs::presentation::Cubic> cubics;fs::Vec3 source;bool hasSource=false;bool marker=false,visible=true;};
struct DisplayData {
    bool hasShadedSurface=false;
    QVector<QColor> layerFillColors,underwaterFillColors;
    mutable quint8 gaussianClasses=0,developableClasses=0;
    // A metadata-only successor can keep this display alive after its original
    // model is replaced. Keep the cache key's owner alive too; otherwise a new
    // geometry allocation could reuse that address and hit stale display data.
    std::shared_ptr<const fs::ModelSnapshot> owner;
    HullRenderMesh mesh;
    QVector<DisplayPoint> points;
    QVector<DisplayEdge> edges;
    std::array<bool,2> edgeStyles{};
    QVector<DisplayFace> faces;
    mutable std::optional<QVector<DisplayFace>> emptyCells;
    QVector<fs::presentation::Segment> surfaceCreases, mirroredSurfaceCreases;
    QHash<fs::EntityId, int> pointIndices;
    QHash<fs::EntityId, qsizetype> faceIndices;

    mutable QHash<quint64,QVector<fs::presentation::CombPoint>> combs;
    mutable QHash<fs::EntityId,QVector<fs::presentation::CombPoint>> curveCombs;
    mutable int curvatureBuilds=0,curvatureErrors=0;
    QVector<DisplayCurve> curves;
    bool translucent=false;
    mutable std::shared_ptr<const SurfaceAnalysis> analysis;
    mutable QVector<SurfaceShadeTriangle> shading;
};
// Derive display-only cells from connected model edges. Never close a gap
// between points just because they happen to coincide in the current view.
const QVector<DisplayFace>& emptyControlCells(const DisplayData& data){
    if(data.emptyCells)return *data.emptyCells;
    auto& result=data.emptyCells.emplace();
    using Pair=QPair<int,int>;
    const auto key=[](int a,int b)->Pair{return {std::min(a,b),std::max(a,b)};};
    QHash<Pair,const DisplayEdge*> edges;
    QHash<int,QVector<int>> neighbours;
    for(const auto& e:data.edges){
        const int a=e.ia,b=e.ib;
        if(a==b || edges.contains(key(a,b)))continue;
        edges.insert(key(a,b),&e);
        if(e.faceCount<=1){neighbours[a].append(b);neighbours[b].append(a);}
    }
    if(neighbours.isEmpty())return result;
    const auto position=[&](int i){return data.points[i].position;};
    const auto center=[&](const QVector<int>& ring){
        fs::Vec3 c{};
        for(int i:ring){const auto p=position(i);c.x+=p.x;c.y+=p.y;c.z+=p.z;}
        return fs::Vec3{c.x/ring.size(),c.y/ring.size(),c.z/ring.size()};
    };
    QHash<Pair,fs::Vec3> occupiedSide;
    for(const auto& face:data.faces){
        const auto& ring=face.points;
        std::optional<fs::Vec3> c;
        for(int i=0;i<ring.size();++i){
            const auto pair=key(ring[i],ring[(i+1)%ring.size()]);
            const auto* edge=edges.value(pair);
            if(edge && edge->faceCount==1){
                if(!c)c=center(ring);
                occupiedSide.insert(pair,*c);
            }
        }
    }
    const auto consider=[&](const QVector<int>& ring){
        const auto c=center(ring);
        fs::Vec3 normal{};
        bool canMirror=true,hasSupport=false,hasSteepSupport=false,hasOutwardSupport=false;
        for(int i=0;i<ring.size();++i){
            const int a=ring[i],b=ring[(i+1)%ring.size()];
            const auto pair=key(a,b);
            const auto* edge=edges.value(pair);
            const auto along=subtract(position(b),position(a));
            const auto inside=cross(along,subtract(c,position(a)));
            if(dot(inside,inside)==0)return;
            if(i==0)normal=inside;
            else if(dot(normal,inside)<=0)return; // Folded or crossing boundary.
            if(edge->faceCount==1){
                hasSupport=true;canMirror &= edge->mirror;
                const auto other=occupiedSide.constFind(pair);
                if(other==occupiedSide.cend())return;
                const auto occupied=cross(along,subtract(*other,position(a)));
                const double alignment=dot(inside,occupied);
                const double supportThreshold=.25*dot(inside,inside)*dot(occupied,occupied);
                // A near-perpendicular neighbour can be the hull side below
                // a missing deck cell. A neighbour facing into the cell in
                // its plane is still evidence that this is an outer boundary.
                if(alignment>=0&&alignment*alignment>=supportThreshold)return;
                hasSteepSupport|=alignment>=0;
                hasOutwardSupport|=alignment<0&&alignment*alignment>=supportThreshold;
            }
        }
        if(hasSteepSupport&&!hasOutwardSupport)return;
        result.append({0,ring,hasSupport && canMirror});
    };
    QSet<int> visited;
    for(auto it=neighbours.cbegin();it!=neighbours.cend();++it){
        const int start=it.key();
        if(visited.contains(start))continue;
        QVector<int> component{start};visited.insert(start);
        bool simple=true;
        for(int i=0;i<component.size();++i){
            const auto& adjacent=neighbours.constFind(component[i]).value();
            simple &= adjacent.size()==2;
            for(int v:adjacent)if(!visited.contains(v)){visited.insert(v);component.append(v);}
        }
        if(simple){
            QVector<int> ring{start};
            int prev=start,next=it.value().front();
            while(next!=start){
                ring.append(next);
                const auto& adjacent=neighbours.constFind(next).value();
                const int after=adjacent[0]==prev?adjacent[1]:adjacent[0];
                prev=next;next=after;
            }
            if(ring.size()>=3)consider(ring);
            continue;
        }
        // Adjacent empty grid cells share wire edges. Only accept elementary
        // triangles and quads here; a wider circuit could enclose several cells.
        for(int a:component)for(int b:neighbours.constFind(a).value()){
            if(b<=a)continue;
            for(int c:neighbours.constFind(b).value()){
                if(c<=a)continue;
                if(const auto* ac=edges.value(key(a,c))){
                    if(c>b && ac->faceCount<=1)consider({a,b,c});
                    continue;
                }
                for(int d:neighbours.constFind(c).value()){
                    if(d<=b || edges.contains(key(b,d)))continue;
                    const auto* ad=edges.value(key(a,d));
                    if(ad && ad->faceCount<=1)consider({a,b,c,d});
                }
            }
        }
    }
    return result;
}
void prepareAnalysis(const DisplayData& data,const fs::ModelSnapshot& snapshot){
    if(data.analysis)return;
    auto analysis=analyzeSurface(snapshot);QVector<SurfaceShadeTriangle> shades;shades.reserve(data.mesh.triangles.size());
    for(const auto& t:data.mesh.triangles){const auto& source=analysis->triangles.at(t.sourceTriangle);SurfaceShadeTriangle shade;
        const auto area=cross(subtract(t.vertices[1],t.vertices[0]),subtract(t.vertices[2],t.vertices[0]));
        const bool contributes=t.color.alpha()!=0&&dot(area,area)>0;
        for(int j=0;j<3;++j){auto original=t.vertices[j];if(t.reflected)original.y=-original.y;const auto w=weights(original,snapshot.triangles[t.sourceTriangle].vertices);const double f[]{w.x,w.y,w.z};auto& v=shade[j];double g[3]{},d[3]{};
            for(int k=0;k<3;++k){const auto& s=source[k];v.normal.x+=f[k]*s.normal.x;v.normal.y+=f[k]*s.normal.y;v.normal.z+=f[k]*s.normal.z;
                if(f[k]>1e-9){
                    v.gaussianClasses|=s.gaussianClasses;
                    v.developableClasses|=s.developableClasses;
                }
                g[0]+=f[k]*s.gaussian.red();g[1]+=f[k]*s.gaussian.green();g[2]+=f[k]*s.gaussian.blue();d[0]+=f[k]*s.developable.red();d[1]+=f[k]*s.developable.green();d[2]+=f[k]*s.developable.blue();}
            if(t.reflected)v.normal.y=-v.normal.y;auto color=[](double* rgb){return QColor(qBound(0,qRound(rgb[0]),255),qBound(0,qRound(rgb[1]),255),qBound(0,qRound(rgb[2]),255));};v.gaussian=color(g);v.developable=color(d);
            if(contributes){
                data.gaussianClasses|=v.gaussianClasses;
                data.developableClasses|=v.developableClasses;
            }
        }shades.append(shade);
    }
    data.shading=std::move(shades);data.analysis=std::move(analysis);
}

std::shared_ptr<const DisplayData> displayData(std::shared_ptr<const fs::ModelSnapshot> owner,bool bothSides,bool splitBody,const QSet<fs::EntityId>& hidden,
        const QSet<fs::EntityId>& flipped,const DisplayData* previous,const fs::Section* station,int tint) {
    const auto &snapshot=*owner;
    // Four cameras share geometry. Only live displays retain their source;
    // this weak index does not keep unused revisions alive.
    static std::map<std::tuple<const fs::ModelSnapshot*,bool,bool,std::vector<fs::EntityId>,std::vector<fs::EntityId>,int,int>, std::weak_ptr<const DisplayData>> cache;
    for (auto it=cache.begin(); it!=cache.end();) {
        if (it->second.expired()) it=cache.erase(it); else ++it;
    }
    std::vector<fs::EntityId> hiddenIds(hidden.begin(),hidden.end());std::sort(hiddenIds.begin(),hiddenIds.end());
    std::vector<fs::EntityId> flips(flipped.begin(),flipped.end());std::sort(flips.begin(),flips.end());
    auto key=std::make_tuple(&snapshot,bothSides,splitBody,hiddenIds,flips,station?station->index:-1,tint);auto found=cache.find(key);
    if (found!=cache.end()) if (auto existing=found->second.lock()) return existing;
    auto result=std::make_shared<DisplayData>();
    result->owner=std::move(owner);
    const auto onPlane=[station](fs::Vec3 p){
        return !station || std::abs(p.x-station->distance)<=
            8*std::numeric_limits<float>::epsilon()*std::max(1.,std::abs(station->distance));
    };
    if(previous)result->curves=previous->curves; // unchanged spline data, implicitly shared
    else {
    if(!station)for(bool flow:{false,true})for(const auto& curve:(flow?snapshot.flowlines:snapshot.controlCurves)){
        auto cubics=fs::presentation::splineCubics(curve.spline);
        if(splitBody)cubics=fs::presentation::splitBodyCubics(cubics,fs::presentation::splitLocation(snapshot));
        const bool hasSource=flow&&!curve.spline.points.isEmpty();auto source=hasSource?curve.spline.points[0]:fs::Vec3{};
        if(splitBody&&source.x<fs::presentation::splitLocation(snapshot))source.y=-source.y;
        result->curves.append({curve.id,flow,sourceColor(curve.color),std::move(cubics),source,hasSource});
    }
    for(const auto& marker:snapshot.markers){
        if(station&&!std::all_of(marker.spline.points.cbegin(),marker.spline.points.cend(),onPlane))continue;
        auto cubics=fs::presentation::splineCubics(marker.spline);
        if(splitBody)cubics=fs::presentation::splitBodyCubics(cubics,fs::presentation::splitLocation(snapshot));
        result->curves.append({fs::EntityId(marker.index+1),false,sourceColor(marker.color),std::move(cubics),{},false,true,marker.visible});
    }
    }
    auto& mesh=result->mesh;
    mesh.shadeUnderwater=snapshot.underwaterShadeOverride.value_or(snapshot.shadeUnderwater);
    mesh.waterlineZ=snapshot.waterlineZ;
    mesh.underwaterColor=sourceColor(snapshot.underwaterColorOverride.value_or(snapshot.underwaterColor));
    mesh.underwaterAlpha=tint;
    mesh.minimum={std::numeric_limits<double>::max(),std::numeric_limits<double>::max(),
                  std::numeric_limits<double>::max()};
    mesh.maximum={-mesh.minimum.x,-mesh.minimum.y,-mesh.minimum.z};
    bool hasBounds=false;
    auto include=[&](fs::Vec3 p) {
        hasBounds=true;
        mesh.minimum={qMin(mesh.minimum.x,p.x),qMin(mesh.minimum.y,p.y),qMin(mesh.minimum.z,p.z)};
        mesh.maximum={qMax(mesh.maximum.x,p.x),qMax(mesh.maximum.y,p.y),qMax(mesh.maximum.z,p.z)};
    };
    QHash<fs::EntityId,const fs::Layer*> layers;
    for (const auto& layer:snapshot.layers) layers.insert(layer.id,&layer);
    const auto visibleLayer=[&](const fs::Layer* layer){return layer&&(layer->visible!=flipped.contains(layer->id));};
    constexpr qsizetype fillLegendSwatchCount=4;
    const auto addFillColor=[&](QVector<QColor>& samples,QColor color){
        color.setAlpha(255);
        if(samples.size()<fillLegendSwatchCount&&!samples.contains(color))samples.append(color);
    };
    auto appendTriangle=[&](std::array<fs::Vec3,3> vertices,QColor color,int source,bool reflected) {
        auto normal=cross(subtract(vertices[1],vertices[0]),subtract(vertices[2],vertices[0]));
        const double norm=std::sqrt(dot(normal,normal));
        if (norm>0) { normal.x/=norm;normal.y/=norm;normal.z/=norm; }
        else normal={0,0,1};
        HullRenderTriangle t{vertices,normal,color};t.sourceTriangle=source;t.reflected=reflected;
        const auto& layer=*layers.value(snapshot.triangles[source].layer);
        t.useUnderwater=layer.useInHydrostatics;
        if(color.alpha()!=0&&norm>0){
            result->hasShadedSurface=true;
            // Classify the surface in model space so camera motion and occlusion
            // cannot make an entry disappear or change its representative colors.
            const bool tinted=mesh.shadeUnderwater&&mesh.underwaterAlpha>0&&t.useUnderwater;
            if(!tinted){
                addFillColor(result->layerFillColors,color);
            }else if(result->layerFillColors.size()<fillLegendSwatchCount||result->underwaterFillColors.size()<fillLegendSwatchCount){
                const auto [low,high]=std::minmax({vertices[0].z,vertices[1].z,vertices[2].z});
                if(low>=mesh.waterlineZ||high>mesh.waterlineZ)addFillColor(result->layerFillColors,color);
                if(low<mesh.waterlineZ&&result->underwaterFillColors.size()<fillLegendSwatchCount)
                    addFillColor(result->underwaterFillColors,underwaterTint(color,mesh.underwaterColor,mesh.underwaterAlpha));
            }
        }
        mesh.triangles.append(t);
        for (const auto& point:vertices) include(point);
    };
    if(!station)mesh.triangles.reserve(snapshot.triangles.size()*2);
    for (int source=0;!station&&source<snapshot.triangles.size();++source) {const auto& triangle=snapshot.triangles[source];
        const auto* layer=layers.value(triangle.layer,nullptr);
        if (!visibleLayer(layer)) continue;
        QColor color=sourceColor(layer->color);color.setAlpha(layer->alphaBlend);result->translucent|=layer->alphaBlend!=255;
        if(splitBody){
            const auto polygons=fs::presentation::bodyPolygons({triangle.vertices[0],triangle.vertices[1],triangle.vertices[2]},fs::presentation::splitLocation(snapshot));
            for(const auto& p:polygons){bool reflected=std::any_of(p.begin(),p.end(),[&](auto v){return v.x<fs::presentation::splitLocation(snapshot);});
                if(!reflected)reflected=std::all_of(triangle.vertices.begin(),triangle.vertices.end(),[&](auto v){return v.x<=fs::presentation::splitLocation(snapshot);});
                for(int i=1;i+1<p.size();++i)appendTriangle({p[0],p[i],p[i+1]},color,source,reflected);
            }
        }else appendTriangle(triangle.vertices,color,source,false);
        if (bothSides && layer->symmetric && (triangle.vertices[0].y!=0 || triangle.vertices[1].y!=0 ||
                                 triangle.vertices[2].y!=0)) {
            appendTriangle({mirrored(triangle.vertices[0]),mirrored(triangle.vertices[2]),
                            mirrored(triangle.vertices[1])},color,source,true);
        }
    }
    if (const auto& topology = snapshot.surfaceTopology;topology&&!station) {
        const double split = fs::presentation::splitLocation(snapshot);
        for (const auto& crease : topology->creases) {
            bool visible = false, symmetric = false;
            for (const auto id : crease.layers) {
                const auto* layer = layers.value(id);
                if (!visibleLayer(layer)) continue;
                visible = true;
                symmetric |= layer->symmetric;
            }
            if (!visible) continue;
            const auto a = topology->points[crease.points[0]], b = topology->points[crease.points[1]];
            if (splitBody) {
                result->surfaceCreases.append(fs::presentation::bodySegments(a,b,split));
            } else {
                result->surfaceCreases.append(fs::presentation::Segment{a,b});
                if (bothSides && symmetric && (a.y != 0 || b.y != 0))
                    result->mirroredSurfaceCreases.append(fs::presentation::Segment{mirrored(a),mirrored(b)});
            }
        }
    }
    QSet<fs::EntityId> owned,visible;
    QHash<QPair<fs::EntityId,fs::EntityId>,int> faceCounts;
    QSet<QPair<fs::EntityId,fs::EntityId>> visibleEdges,symmetricEdges;
    auto edgeKey=[](fs::EntityId a,fs::EntityId b) {return qMakePair(qMin(a,b),qMax(a,b));};
    for (const auto& face:snapshot.faces) {
        const auto* layer=layers.value(face.layer,nullptr);
        for (auto point:face.points) {
            owned.insert(point);
            if (visibleLayer(layer) && !hidden.contains(layer->id)) visible.insert(point);
        }
        if (!face.points.isEmpty()) {
            for (qsizetype i=0;i<face.points.size();++i) {
                const auto key=edgeKey(face.points[i],face.points[(i+1)%face.points.size()]);
                ++faceCounts[key];
                if (visibleLayer(layer) && !hidden.contains(layer->id)) {
                    visibleEdges.insert(key);
                    if (layer->symmetric) symmetricEdges.insert(key);
                }
            }
        }
    }
    for (const auto& point:snapshot.points) {
        if (!onPlane(point.position) || (owned.contains(point.id) && !visible.contains(point.id))) continue;
        result->pointIndices.insert(point.id,int(result->points.size()));
        result->points.append({point.id,point.position,point.locked,point.batchMovable,point.name,point.vertexType,point.leak});
        include(splitBody?fs::presentation::bodyPoint(point.position,fs::presentation::splitLocation(snapshot)):point.position);
    }
    for (const auto& edge:snapshot.edges) {
        if (!result->pointIndices.contains(edge.a) || !result->pointIndices.contains(edge.b)) continue;
        if (faceCounts.contains(edgeKey(edge.a,edge.b)) && !visibleEdges.contains(edgeKey(edge.a,edge.b))) continue;
        const bool mirror=!station&&bothSides&&symmetricEdges.contains(edgeKey(edge.a,edge.b));
        result->edges.append({edge.a,edge.b,edge.crease,mirror,edge.id,result->pointIndices.value(edge.a),result->pointIndices.value(edge.b),faceCounts.value(edgeKey(edge.a,edge.b))});
        result->edgeStyles[edge.crease]=true;
        if (mirror) {
            include(mirrored(result->points[result->pointIndices.value(edge.a)].position));
            include(mirrored(result->points[result->pointIndices.value(edge.b)].position));
        }
    }
    if(station)for(const auto& path:station->paths)for(const auto p:path){
        include(p);
        if(bothSides)include(mirrored(p));
    }
    for(const auto& face:snapshot.faces) {
        const auto* layer=layers.value(face.layer,nullptr);if(!visibleLayer(layer) || hidden.contains(layer->id))continue;
        if(station&&!std::all_of(face.points.cbegin(),face.points.cend(),[&](auto id){return result->pointIndices.contains(id);}))continue;
        DisplayFace item{face.id,{},bothSides&&layer->symmetric,face.layer};
        for(auto id:face.points)item.points.append(result->pointIndices.value(id));
        result->faceIndices.insert(item.id,result->faces.size());
        result->faces.append(std::move(item));
    }
    if(!hasBounds&&!snapshot.arrangement.isEmpty()&&
       (snapshot.maximum.x>snapshot.minimum.x||snapshot.maximum.y>snapshot.minimum.y||snapshot.maximum.z>snapshot.minimum.z)){
        include(snapshot.minimum);include(snapshot.maximum);
    }
    if (!hasBounds) { mesh.minimum={-0.5,-0.5,-0.5};mesh.maximum={0.5,0.5,0.5}; }
    mesh.center={(mesh.minimum.x+mesh.maximum.x)/2,(mesh.minimum.y+mesh.maximum.y)/2,
                 (mesh.minimum.z+mesh.maximum.z)/2};
    mesh.extent=std::max({mesh.maximum.x-mesh.minimum.x,mesh.maximum.y-mesh.minimum.y,
                         mesh.maximum.z-mesh.minimum.z});
    if (mesh.extent<=0) mesh.extent=std::max({snapshot.length,snapshot.beam,snapshot.draft,1.0});
    cache[key]=result;
    return result;
}
}

// A value-only camera and raster key. Worker jobs own copies and never touch a
// widget, QPixmap, or mutable view state. Recheck the destination at paint time.
namespace {
struct DragRasterKey {
    quint64 camera=0;
    QSize pixels;
    qreal dpr=1;
    QPointF phase;
    bool operator==(const DragRasterKey& other)const{
        return camera==other.camera&&pixels==other.pixels&&dpr==other.dpr&&phase==other.phase;
    }
    bool usable()const{return !pixels.isEmpty()&&qint64(pixels.width())*pixels.height()<=4*1024*1024;}
    QJsonObject evidence()const{
        return {{"camera",double(camera)},{"pixels",QJsonArray{pixels.width(),pixels.height()}},
                {"dpr",dpr},{"phase",QJsonArray{phase.x(),phase.y()}}};
    }
};
DragRasterKey dragRasterKey(quint64 camera,QSize size,qreal dpr,QPointF deviceOrigin){
    return {camera,{qCeil(size.width()*dpr)+1,qCeil(size.height()*dpr)+1},dpr,pixelPhase(deviceOrigin)};
}
DragRasterKey windowDragRasterKey(const QWidget& view,quint64 camera){
    const auto dpr=view.devicePixelRatioF();
    return dragRasterKey(camera,view.size(),dpr,QPointF(view.mapTo(view.window(),QPoint{}))*dpr);
}
struct DragRasterCamera {
    fs::Vec3 center,right,up,depth;
    QPointF offset;
    double scale,extent,distanceFactor,splitX;
    bool perspective,split,mirror;
    Projected projected(fs::Vec3 p)const{
        const auto r=subtract(p,center);
        const double z=dot(r,depth)/extent;
        const double inverse=1/qMax(perspective?1-z/distanceFactor:1.,1e-6);
        return {{offset.x()+scale*dot(r,right)*inverse,offset.y()-scale*dot(r,up)*inverse},-z*inverse/2,inverse};
    }
    QPointF point(fs::Vec3 p)const{
        const auto r=subtract(p,center);
        const double w=perspective?1-(dot(r,depth)/extent)/distanceFactor:1.;
        const double inverse=1/qMax(w,1e-6);
        return {offset.x()+scale*dot(r,right)*inverse,offset.y()-scale*dot(r,up)*inverse};
    }
    QPointF physicalPoint(fs::Vec3 p,const DragRasterKey& key)const{
        const auto r=subtract(p,center);
        const double w=perspective?std::max(1e-6,1-dot(r,depth)/(extent*distanceFactor)):1.;
        return (offset+QPointF(dot(r,right),-dot(r,up))*(scale/w))*key.dpr+key.phase;
    }
    QPainterPath projectCurve(const QVector<fs::presentation::Cubic>& world,bool reflected=false)const{
        using namespace fs::presentation;
        const auto spans=split?splitBodyCubics(world,splitX):world;
        return projectCubics(spans,[this,reflected](auto p){return point(reflected?mirrored(p):p);},perspective);
    }
};
QThreadPool& resizeRenderPool(){
    struct Pool : QThreadPool {
        Pool(){setMaxThreadCount(std::clamp(QThread::idealThreadCount()-1,1,4));}
    };
    static Pool pool;
    return pool;
}
QVector<QLineF> projectCreases(const QVector<fs::presentation::Segment>& creases,
                              const DragRasterCamera& camera,const QRectF& clip){
    QVector<QLineF> lines;
    lines.reserve(creases.size());
    for(const auto& segment:creases){
        const QLineF line(camera.point(segment[0]),camera.point(segment[1]));
        if(line.length()>=1.&&clip.intersects(QRectF(line.p1(),line.p2()).normalized().adjusted(-1,-1,1,1)))
            lines.append(line);
    }
    return lines;
}
QPen dragOriginalPen(){QPen pen(QColor(150,100,67,205),1.6,Qt::DashLine,Qt::RoundCap);pen.setDashPattern({4.,4.});return pen;}
QPen dragCurrentPen(){return QPen(QColor(19,115,107),2.,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);}
QPen mirrorNetPen(const fs::presentation::HullReviewPalette* palette=nullptr){
    return QPen(palette?QColor::fromRgb(palette->lines.mirror):QColor(91,112,127,145),.8,Qt::DashLine);
}
QPen dragMirroredCurrentPen(){auto pen=dragCurrentPen();pen.setWidthF(1.35);pen.setStyle(Qt::DashLine);return pen;}
void strokeDragPaths(QPainter& painter,const QPen& pen,const QVector<QPainterPath>& paths){
    painter.setPen(pen);
    for(const auto& path:paths)painter.drawPath(path);
}
}
struct HullView::DragShellRaster {
    struct ContextTrace {QPainterPath line,mirror;QRect bounds;};
    DragShell source;
    DragRasterKey key;
    QImage context,current,original;
    QVector<ContextTrace> contextTraces;
    QVector<QPainterPath> contextPaths,currentPaths,originalPaths;
    QVector<QPainterPath> mirroredContextPaths,mirroredCurrentPaths;
    QSet<QPair<fs::EntityId,fs::EntityId>> edges;
    QJsonObject timings;
    bool complete()const{return !context.isNull()&&!current.isNull()&&!original.isNull();}
};
namespace {
std::shared_ptr<const HullView::DragShellRaster> bakeDragShell(const DragShell& shell,const DragRasterCamera& camera,
    const DragRasterKey& key,const HullView::DragRasterLayer& previous,bool timed,bool inWorker,
    const HullView::DragRasterLayer& prepared={},bool originalOnly=false,const std::atomic_bool* cancelled=nullptr){
    using namespace fs::presentation;
    auto frame=std::make_shared<HullView::DragShellRaster>();
    frame->source=shell;frame->key=key;
    const auto dpr=key.dpr;
    const auto phase=key.phase;
    const auto shellPixels=key.pixels;
    const bool raster=key.usable();
    const auto original=dragOriginalPen(),current=dragCurrentPen();
    QElapsedTimer stage;
    if(timed)stage.start();
    const auto mark=[&](const char* name){if(timed){frame->timings.insert(QLatin1String(name),stage.nsecsElapsed()/1e6);stage.start();}};
    const auto& edges=shell->edges;
    const bool sameView=raster&&previous&&previous->complete()&&previous->key==key&&
        previous->source->fullContext==shell->fullContext&&previous->source->edges.size()==edges.size();
    const bool preparedContext=raster&&shell->fullContext&&prepared&&!prepared->context.isNull()&&
        prepared->key==key&&prepared->contextTraces.size()==edges.size();
    const auto* contextBase=sameView?previous.get():preparedContext?prepared.get():nullptr;
    bool keep[3]={sameView,sameView,sameView};
    // A speculative image holds its original cubic arrays alive. Check the
    // exact gesture edge set and identity of the focused, immutable curves.
    bool usePrepared=raster&&prepared&&!prepared->source->fullContext&&!prepared->original.isNull()&&
        prepared->key==key&&prepared->source->edges.size()==edges.size();
    qsizetype focusedCount=0;
    if(!originalOnly&&shell->fullContext)frame->edges.reserve(edges.size());
    for(qsizetype i=0;!originalOnly&&i<edges.size();++i){
        const auto& e=edges.at(i);
        if(!e.context)++focusedCount;
        if(shell->fullContext)frame->edges.insert({std::min(e.a,e.b),std::max(e.a,e.b)});
        if(usePrepared){
            const auto& saved=prepared->source->edges.at(i);
            usePrepared=e.a==saved.a&&e.b==saved.b&&e.context==saved.context&&
                (e.context||(e.symmetric==saved.symmetric&&e.beforeCubics.constData()==saved.beforeCubics.constData()));
        }
        if(!keep[0]&&!keep[1]&&!keep[2])continue;
        const auto& old=previous->source->edges.at(i);
        if(e.context!=old.context||e.symmetric!=old.symmetric){std::fill_n(keep,3,false);continue;}
        keep[e.context?0:1]&=e.afterCubics.constData()==old.afterCubics.constData();
        if(!e.context)keep[2]&=e.beforeCubics.constData()==old.beforeCubics.constData();
    }
    if(keep[0]){
        frame->context=previous->context;
        frame->contextTraces=previous->contextTraces;
    }
    if(keep[1])frame->current=previous->current;
    if(keep[2])frame->original=previous->original;
    else if(usePrepared){frame->original=prepared->original;keep[2]=true;}
    if(timed)frame->timings["prepainted_original"]=usePrepared;
    const auto stopped=[&]{return cancelled&&cancelled->load(std::memory_order_relaxed);};
    mark("shell_cache_check_ms");
    const auto bakeContext=[&](QImage& image){
        const QRect pixels(QPoint{},shellPixels);
        const bool incremental=contextBase&&contextBase->contextTraces.size()==edges.size();
        auto& traces=frame->contextTraces;
        if(incremental)traces=contextBase->contextTraces;
        else traces.resize(edges.size());
        QRect dirty;
        const auto bounds=[&](const QPainterPath& path){
            if(path.isEmpty())return QRect{};
            auto box=path.controlPointRect().adjusted(-3,-3,3,3);
            box=QRectF(box.topLeft()*dpr+phase,box.size()*dpr).intersected(QRectF(pixels));
            return box.toAlignedRect();
        };
        for(qsizetype i=0;i<edges.size();++i){
            if(stopped())return;
            const auto& edge=edges.at(i);
            if(incremental){
                const auto& old=contextBase->source->edges.at(i);
                if(edge.context==old.context&&(!edge.context||
                   (edge.a==old.a&&edge.b==old.b&&edge.symmetric==old.symmetric&&
                    edge.afterCubics.constData()==old.afterCubics.constData())))continue;
                dirty=dirty.united(traces.at(i).bounds);
            }
            auto& trace=traces[i];
            trace={};
            if(!edge.context)continue;
            trace.line=camera.projectCurve(edge.afterCubics);
            if(camera.mirror&&edge.symmetric)trace.mirror=camera.projectCurve(edge.afterCubics,true);
            trace.bounds=bounds(trace.line).united(bounds(trace.mirror));
            dirty=dirty.united(trace.bounds);
        }
        if(incremental&&dirty.isEmpty()){image=contextBase->context;return;}
        // Clear and replay the old and new footprints together. Preserve the
        // full pass order for translucent strokes at crossings and in the mirror.
        const bool partial=incremental&&qint64(dirty.width())*dirty.height()<
            qint64(pixels.width())*pixels.height()*3/5;
        if(partial){
            image=contextBase->context.copy();
            for(int y=dirty.top();y<=dirty.bottom();++y)
                std::fill_n(reinterpret_cast<QRgb*>(image.scanLine(y))+dirty.left(),dirty.width(),0);
        }else{
            dirty=pixels;
            image.fill(Qt::transparent);
        }
        image.setDevicePixelRatio(dpr);
        QPainter ink(&image);
        ink.setRenderHint(QPainter::Antialiasing);
        if(partial)ink.setClipRect(QRectF(QPointF(dirty.topLeft())/dpr,QSizeF(dirty.size())/dpr));
        ink.translate(phase/dpr);
        QVector<const HullView::DragShellRaster::ContextTrace*> affected;
        for(const auto& trace:std::as_const(traces))
            if(trace.bounds.intersects(dirty))affected.append(&trace);
        for(const QPen& pen:{QPen(QColor(255,255,255,155),2.4),QPen(QColor(79,100,118),1.25)}){
            ink.setPen(pen);
            for(const auto* trace:affected){
                if(stopped())return;
                ink.drawPath(trace->line);
            }
        }
        ink.setPen(mirrorNetPen());
        for(const auto* trace:affected)if(!trace->mirror.isEmpty())ink.drawPath(trace->mirror);
        if(timed)frame->timings.insert("partial_context_raster",partial);
    };
    auto bake=[&](int layer,QImage& image,QVector<QPainterPath>& fallback){if(keep[layer]&&!image.isNull())return;
        image=raster?QImage(shellPixels,QImage::Format_ARGB32_Premultiplied):QImage{};
        if(layer==0&&!shell->fullContext){
            if(!image.isNull()){image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);}
            return;
        }
        // Sparse point edits usually change a small part of the gray context.
        // Dense edits repaint most of it and are cheaper in the full pass.
        if(layer==0&&!image.isNull()&&focusedCount<=std::max<qsizetype>(32,edges.size()/8)){
            bakeContext(image);
            return;
        }
        if(layer==1&&!image.isNull()){
            // The current trace is opaque and solid: stroke all projected edges once
            // into one coverage buffer rather than constructing a QPainter stroker for each.
            QImage mask(shellPixels,QImage::Format_Grayscale8);
            if(!mask.isNull()){
                mask.fill(0);
                // In diagnostic mode batch the same segments before stroking, so
                // timing calls do not perturb each individual cubic or pixel.
                QVector<QLineF> strokes;
                if(timed)strokes.reserve(edges.size()*4);
                for(const auto& e:edges){if(e.context)continue;const auto cubics=camera.split?splitBodyCubics(e.afterCubics,camera.splitX):e.afterCubics;
                        auto projectKnot=[&](fs::Vec3 p){return camera.physicalPoint(p,key);};
                        auto mid=[](fs::Vec3 a,fs::Vec3 b){return fs::Vec3{(a.x+b.x)*.5,(a.y+b.y)*.5,(a.z+b.z)*.5};};
                        auto strokeCubic=[&](auto&& self,const fs::presentation::Cubic& c,QPointF a,QPointF b,int depth)->void{
                            const auto ab=b-a;const double len=QPointF::dotProduct(ab,ab);
                            auto flat=[&](QPointF p){auto ap=p-a;const double t=len>0?std::clamp(QPointF::dotProduct(ap,ab)/len,0.,1.):0.;const auto diff=ap-t*ab;return QPointF::dotProduct(diff,diff)<=.04;};
                            if(depth==24||(flat(projectKnot(c[1]))&&flat(projectKnot(c[2])))){
                                if(timed)strokes.append(QLineF(a,b));else shellStroke(mask,a,b,dpr);
                                return;
                            }
                            auto x=mid(c[0],c[1]),y=mid(c[1],c[2]),z=mid(c[2],c[3]),l=mid(x,y),r=mid(y,z),m=mid(l,r);auto pm=projectKnot(m);
                            self(self,{c[0],x,l,m},a,pm,depth+1);self(self,{m,r,z,c[3]},pm,b,depth+1);
                        };
                        for(const auto& c:cubics)strokeCubic(strokeCubic,c,projectKnot(c[0]),projectKnot(c[3]),0);}

                mark("shell_projection_ms");
                if(timed)for(const auto& line:std::as_const(strokes))shellStroke(mask,line.p1(),line.p2(),dpr);
                mark("shell_stroke_ms");
                if(timed)frame->timings.insert("segments",strokes.size());
                QRgb table[256];for(int a=0;a<256;++a)table[a]=qPremultiply(qRgba(19,115,107,a));
                for(int y=0;y<image.height();++y){auto* dst=reinterpret_cast<QRgb*>(image.scanLine(y));const auto* src=mask.constScanLine(y);for(int x=0;x<image.width();++x)dst[x]=table[src[x]];}
                image.setDevicePixelRatio(dpr);
                if(camera.mirror){
                    QPainter ink(&image);ink.setRenderHint(QPainter::Antialiasing);ink.translate(phase/dpr);
                    ink.setPen(dragMirroredCurrentPen());
                    for(const auto& e:edges)if(!e.context&&e.symmetric)
                        ink.drawPath(camera.projectCurve(e.afterCubics,true));
                }
                return;
            }
        }
        QVector<QPainterPath> paths,mirrors;
        paths.reserve(edges.size());
        for(const auto& e:edges){
            if(stopped())return;
            if(e.context!=(layer==0))continue;
            const auto& cubics=layer==2?e.beforeCubics:e.afterCubics;
            paths.append(camera.projectCurve(cubics));
            if(camera.mirror&&e.symmetric){
                auto reflected=camera.projectCurve(cubics,true);
                // Both poses of the original trace already use the same dashed pen.
                (layer==2?paths:mirrors).append(std::move(reflected));
            }
        }
        if(image.isNull()){
            fallback=std::move(paths);
            if(layer==0)frame->mirroredContextPaths=std::move(mirrors);
            else if(layer==1)frame->mirroredCurrentPaths=std::move(mirrors);
            return;
        }
        image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);QPainter ink(&image);ink.setRenderHint(QPainter::Antialiasing);ink.translate(phase/dpr);
        auto stroke=[&](QPen pen){ink.setPen(pen);for(const auto& p:paths){if(stopped())return;ink.drawPath(p);}};
        if(layer==0){stroke(QPen(QColor(255,255,255,155),2.4));stroke(QPen(QColor(79,100,118),1.25));strokeDragPaths(ink,mirrorNetPen(),mirrors);}
        else stroke(layer==1?current:original);
        if(layer==1)strokeDragPaths(ink,dragMirroredCurrentPen(),mirrors);
    };
    // The unchanged dashed original has its own image. Draw that whole
    // layer alongside the new shape to leave the Qt stroke coverage intact.
    std::future<double> originalJob;
    if(inWorker&&!originalOnly&&!keep[2]&&focusedCount>=512&&raster&&QThread::idealThreadCount()>=6){
        struct OriginalInkPool:QThreadPool{
            OriginalInkPool(){setMaxThreadCount(std::clamp(QThread::idealThreadCount()-4,1,4));}
        };
        static OriginalInkPool pool;
        auto task=std::make_shared<std::packaged_task<double()>>([&]{
            QElapsedTimer timer;
            timer.start();
            bake(2,frame->original,frame->originalPaths);
            return timer.nsecsElapsed()/1e6;
        });
        if(pool.tryStart([task]{(*task)();}))originalJob=task->get_future();
    }
    const auto joinOriginal=qScopeGuard([&]{if(originalJob.valid())originalJob.wait();});
    if(originalOnly&&shell->fullContext){
        bake(0,frame->context,frame->contextPaths);
    }else if(!originalOnly){
        if(timed)frame->timings.insert("prepainted_context",!sameView&&preparedContext&&
            focusedCount<=std::max<qsizetype>(32,edges.size()/8));
        bake(0,frame->context,frame->contextPaths);mark("context_layer_ms");
        bake(1,frame->current,frame->currentPaths);mark("current_layer_remainder_ms");
    }
    if(originalJob.valid()){
        const auto elapsed=originalJob.get();
        if(timed)frame->timings["original_layer_ms"]=elapsed;
    }else if(!originalOnly||!shell->fullContext){
        bake(2,frame->original,frame->originalPaths);mark("original_layer_ms");
    }
    if(stopped())return {};
    if(timed)frame->timings.insert("background_raster",inWorker);
    return frame;
}
}

struct HullView::State {
    std::shared_ptr<const fs::ModelSnapshot> committedSnapshot, snapshot;
    std::shared_ptr<const DisplayData> display;
    HullProjection projection=HullProjection::Profile;
    fs::EntityId selected=0;
    QSet<fs::EntityId> selection;
    HullEntity kind=HullEntity::Point, selectionPreference=HullEntity::Point, entityKind=HullEntity::Point;
    QSet<fs::EntityId> entities, entityPoints;
    struct EdgeSelectionLayer {
        std::weak_ptr<const DisplayData> source;
        QSet<fs::EntityId> ids;
        DragRasterKey target{};
        QImage pixels;
    };
    mutable EdgeSelectionLayer edgeSelectionLayer;
    const QSet<fs::EntityId>& transformPoints()const{return entities.isEmpty()?selection:entityPoints;}
    QString plateDiagnosticDocument;
    quint64 plateDiagnosticRevision=0;
    QVector<QVector<fs::Vec3>> plateDiagnosticFaces;
    enum class Inspection { Off, Faces } inspection=Inspection::Off;
    bool defaultFacePick=false;
    bool studio=false,fillVisible=true,controlNetVisible=true;
    mutable bool paintedHull=false;
    struct DotStamp {QPixmap image;qreal dpr=0;QColor color,halo;qreal diameter=0;};
    mutable DotStamp haloStamp,selectedStamp,netHaloStamp,netPointStamp;
    mutable std::array<DotStamp,5> styledNetStamps;
    QSet<fs::EntityId> hiddenControlLayers,visibilityChanges;
    #include "equipment_view.inc"
    auto pointProjector() const {
        fs::Vec3 right,up,depth;
        basis(right,up,depth);
        const double perspective=projection==HullProjection::Perspective?1/cameraDistanceFactor():0;
        return [=,center=cameraCenter,extent=cameraExtent,at=offset,magnification=scale](fs::Vec3 point){
            const auto relative=subtract(point,center);
            const double z=dot(relative,depth)/extent;
            const double inverse=1/qMax(1-z*perspective,1e-6);
            return Projected{{at.x()+magnification*dot(relative,right)*inverse,
                              at.y()-magnification*dot(relative,up)*inverse},-z*inverse/2,inverse};
        };
    }
    Projected projectPoint(fs::Vec3 point) const {
        return pointProjector()(point);
    }
    #include "mount_view.inc"
    std::shared_ptr<const DisplayData> previousVisibilityDisplay;
    QJsonObject preferenceColors;
    std::optional<fs::presentation::HullReviewPalette> drawingPalette;
    fs::presentation::HullPalettePreview palettePreview=fs::presentation::HullPalettePreview::Current;
    QColor preferred(const QString& key,QColor fallback)const{
        return preferenceColors.contains(key)?QColor::fromRgb(preferenceColors[key].toInt()):fallback;
    }
    const fs::presentation::HullReviewPalette* reviewPalette(bool final=false)const{
        if(!studio||stationX)return nullptr;
        if(!final)
            if(const auto* preview=fs::presentation::hullReviewPalette(palettePreview))return preview;
        return drawingPalette?&*drawingPalette:nullptr;
    }
    QColor canvasColor(const fs::presentation::HullReviewPalette* palette)const{
        if(palette)return QColor::fromRgb(palette->canvas);
        return studio?preferred("viewportcolor",QColor(232,239,236)):Background;
    }
    QColor meshEdgeColor(const fs::presentation::HullReviewPalette* palette)const{
        if(palette)return QColor::fromRgb(palette->lines.edge);
        return studio?preferred("edgecolor",QColor(102,133,125)):QColor(18,74,123);
    }
    auto wireEdgeStyles(const fs::presentation::HullReviewPalette* palette,bool reflected=false)const{
        auto styles=controlEdgeStyles(meshEdgeColor(palette),
            palette?QColor::fromRgb(palette->lines.crease):QColor(0xAC4A00));
        if(reflected){
            // The faint ink identifies the mirrored side. The edge type still
            // determines the line pattern.
            styles[0].pen.setColor(mirrorNetPen(palette).color());
            styles[0].pen.setWidthF(1);
            auto crease=styles[1].pen.color();
            crease.setAlpha(160);
            styles[1].pen.setColor(crease);
            styles[1].pen.setWidthF(1.6);
        }
        return styles;
    }
    QColor outlineColor(const fs::presentation::HullReviewPalette* palette)const{
        return palette?QColor::fromRgb(palette->lines.outline):preferred("creasecolor",Qt::black);
    }
    bool styledWireframe()const{return studio&&!fillVisible&&!stationX&&inspection==Inspection::Off;}
    QColor wireSectionColor(QColor fallback,const fs::presentation::HullReviewPalette* palette)const{
        if(palette){
            if(drawingPalette&&palette==&*drawingPalette&&fallback.isValid())return fallback;
            return QColor::fromRgb(palette->lines.section);
        }
        return styledWireframe()?QColor::fromRgb(fs::presentation::hullSectionRgb):fallback;
    }
    QColor styledCurveColor(bool flow,const fs::presentation::HullReviewPalette* palette)const{
        if(palette)return QColor::fromRgb(flow?palette->lines.flowline:palette->lines.controlCurve);
        const auto& appearance=flow?fs::presentation::hullFlowline:fs::presentation::hullControlCurve;
        return preferred(QLatin1String(appearance.key),QColor::fromRgb(appearance.rgb));
    }
    QColor pointSelectionColor(const fs::presentation::HullReviewPalette* palette)const{
        return palette?QColor::fromRgb(palette->points.selected):preferred("selectcolor",QColor(224,101,25));
    }
    std::optional<bool> gridOverride,hydroOverride;
    bool gridVisible=true,hydroVisible=true,animations=true;
    int coordinateAxis=0;
    mutable fs::presentation::Entrance entrance;

    struct SectionLayer {
        QPixmap pixels;
        std::weak_ptr<const fs::ModelSnapshot> source;
        quint64 camera=0;
        QSize size;
        std::array<bool,4> visibility{};
        int highlightedKind=0;
        QSet<int> highlightedSections;
        bool grid=false,fill=false;
    };
    mutable SectionLayer entranceSections;
    struct MovingSections {
        quint64 fillBuild=0;
        QImage pixels;
        QImage panScene;
        QPointF panOrigin;
    } movingSections;
    struct EntranceNet {
        std::weak_ptr<const DisplayData> source;
        DragRasterKey key;
        std::array<QColor,3> colors;
        bool styled=false,visible=false;
        QImage pixels;
        QVector<QPointF> points;
        QVector<QLineF> obstacles;
    };
    mutable EntranceNet entranceNet;
    struct ProjectedSection {QPolygonF line, mirror; bool initialized=false;};
    mutable std::weak_ptr<const fs::ModelSnapshot> sectionSource;
    mutable HullProjection sectionProjection=HullProjection::Profile;
    mutable fs::Vec3 sectionCenter{};
    mutable double sectionExtent=0,sectionYaw=0,sectionPitch=0,sectionCap=0;
    mutable int sectionFocal=0;
    mutable QHash<quintptr,ProjectedSection> sectionLines;
    mutable fs::presentation::RevealGraph graph;
    mutable fs::presentation::LabelLayout labels;
    QElapsedTimer clock;QTimer timer,passiveDragPaint;
    mutable QJsonObject evidence;
    mutable qint64 frameTime=0;
    std::array<bool,4> sectionVisible{true,true,true,true};
    int highlightedKind=0;QSet<int> highlightedSections;
    bool editingEnabled=true;
    bool flowPlacement=false;
    QSet<fs::EntityId> undoingPlacements;
    bool pointPlacement=false;QVector<fs::Vec3> pendingPlacements;
    std::optional<double> stationX;
    int sectionProjectionKind() const {return int(stationX?HullProjection::Perspective:projection);}
    bool allowsStationAxis(HullTransform tool,int axis) const {
        if(hasPanel()){
            if(tool!=HullTransform::Move)return false;
            for(auto& id:equipmentIds){
                const auto k=inside.scene->kinds.value(id);
                if(k=="transverse"&&axis!=1&&axis!=4)return false;
                if(k=="longitudinal"&&axis!=2&&axis!=4)return false;
                if(k=="decks"&&axis==2&&!inside.scene->panels.value(id).width)return false;
            }
        }
        return !stationX||axis==4||(isRotationTransform(tool)?axis==1:axis!=1);
    }
    struct CurvePath {QPainterPath path,hit;quint64 hitRevision=~quint64(0);};
    mutable QVector<CurvePath> curvePaths;
    mutable QTransform curvePathTransform;
    mutable QPointF curvePathOffset;
    mutable double curvePathScale=1;
    mutable quint64 curvePathRevision=std::numeric_limits<quint64>::max();
    mutable int curvePathBuilds=0;
    std::shared_ptr<fs::curveEdit::Motion> curveEditMotion;
    QMetaObject::Connection curveEditFrameConnection;
    struct AnimatedSectionStroke {
        fs::curveEdit::Key key;
        QColor color;
        double fromOpacity,toOpacity;
        QVector<MotionVertex> vertices;
    };
    struct AnimatedSectionProjection {
        quint64 camera=~quint64(0);
        qreal dpr=0;
        bool grid=false,fill=false;
        std::array<bool,4> visible{};
        QVector<AnimatedSectionStroke> strokes;
        QVector<std::pair<fs::curveEdit::Key,const fs::curveEdit::Motion::Track*>> exact;
    };
    mutable AnimatedSectionProjection animatedSections;
    struct AnimatedOverlay {
        std::weak_ptr<const fs::ModelSnapshot> model;
        quint64 camera=~quint64(0);
        bool grid=false,hydro=false;
        std::array<bool,4> visible{};
        QFont font;
        QString language;
        fs::presentation::ViewOverlay geometry;
    };
    mutable AnimatedOverlay animatedOverlay;
    double scale=1;
    double orbitFitScale=1;
    fs::Vec3 cameraCenter;
    std::optional<fs::Vec3> orbitAnchor;
    fs::Vec3 orbitCameraOffset;
    double cameraExtent=1;
    int focalLength=50;
    struct ObjectCamera {
        QString document;
        fs::Vec3 center,minimum,maximum;
        double extent,yaw,pitch;
    };
    std::optional<ObjectCamera> objectCamera;
    bool useObjectCamera()const{
        return deviceDetail&&projection==HullProjection::Perspective&&objectCamera&&snapshot&&
               objectCamera->document==snapshot->documentId;
    }
    HullLight light;
    HullShade shadeMode=HullShade::Flat;
    quint64 lightRevision=0;
    mutable quint64 fillLightRevision=std::numeric_limits<quint64>::max(),fillBuilds=0;
    mutable bool fillSoftware=false,usedGpu=false;
    mutable quint64 orbitSectionPreviews=0,panFrameReuses=0,dividerFrameReuses=0;
    double cameraDistanceFactor()const{return 3.*focalLength/50.;}
    quint64 cameraRevision=0;
    mutable quint64 fillRevision=std::numeric_limits<quint64>::max();
    mutable quint64 fillResizeRevision=std::numeric_limits<quint64>::max();
    mutable double fillScale=1;
    mutable QSize fillSize;
    mutable qreal fillDpr=0;
    mutable QImage fillImage;
    mutable FillDepth fillDepth;
    mutable qreal fillSampleDpr=1;
    mutable QJsonArray shadeLegendEvidence;
    mutable QPointF fillOrigin;
    mutable QSize fillMargin{0,0};
    // Keep the renderer with the camera. An edit changes vertices, not the GL
    // context, shaders or framebuffer; analysis attributes belong to each mesh.
    mutable std::unique_ptr<HullGpu> gpu;
    mutable std::weak_ptr<const DisplayData> gpuMesh;
    QPointF offset;
    struct ViewFrame {
        std::weak_ptr<const fs::ModelSnapshot> source;
        std::weak_ptr<const DisplayData> display;
        QImage pixels;
        QImage hull;
        QSize viewport;
        QPointF offset,phase;
        double scale=1;
        quint64 revision=0;
        quint64 zoomRevision=0;
        quint64 light=0;
        std::array<bool,4> sections{};
        bool fill=false,grid=false;
    } viewFrame;
    bool dividerDragging=false,shadedDividerDragging=false;
    bool denseSurface()const{return display&&display->mesh.triangles.size()>=32000;}
    bool denseCreases()const{
        return display&&display->surfaceCreases.size()+display->mirroredSurfaceCreases.size()>=6000;
    }
    bool denseResizePreview()const{
        return display&&(display->faces.size()>=2048||denseSurface()||denseCreases());
    }
    bool denseDividerSections() const {
        if(!display||!snapshot)return false;
        qsizetype samples=0;
        for(const auto& section:snapshot->sections){
            if(!showsSection(section.kind,sectionCombVisible(section,false)))continue;
            for(const auto& path:section.paths){
                samples+=path.size();
                if(samples>=8192)return true;
            }
        }
        return false;
    }
    bool wantsDividerPreview() const {
        return denseResizePreview() || (inspection==Inspection::Off&&denseDividerSections()) ||
               (inspection == Inspection::Faces && display && !display->faces.isEmpty());
    }
    // Resize is delivered to the four widgets before their paints. Paint independent
    // section layers concurrently, in the exact new camera, not a stretched old image.
    struct ResizeLayer {
        std::shared_future<QImage> image;
        quint64 revision=0;
        QSize size; qreal dpr=0; QPointF phase;
        bool grid=false,fill=false;
        std::array<bool,4> visible{};
        std::weak_ptr<const fs::ModelSnapshot> source;
    } resizeLayer;
    struct DragSectionInk {
        struct ScanRun {qsizetype screenOffset,sourceOffset,length;};
        struct Layer {
            QVector<QVector<fs::Vec3>> paths;
            QPen pen;
            QVector<ScanRun> runs;
            QVector<QRgb> pixels;
            qsizetype sizeInBytes()const{return runs.size()*sizeof(ScanRun)+pixels.size()*sizeof(QRgb);}
        };
        DragRasterKey target;
        std::weak_ptr<const fs::ModelSnapshot> source;
        QRectF fill;
        quint64 depthBuild=0;
        QHash<quint64,Layer> layers;
        qsizetype bytes=0;
    };
    mutable DragSectionInk dragSectionInk;
    struct ResizeWire {
        struct Raster {
            QImage creases,net;
            QVector<QPointF> points;
            QVector<QLineF> obstacles;
            bool creasesVisible=false,netVisible=false;
        };
        std::shared_future<Raster> rendered;
        std::weak_ptr<const DisplayData> source;
        DragRasterKey key{};
        QColor creaseColor,edgeColor;
    } resizeWire;
    struct DragCreaseLayer {
        std::weak_ptr<const DisplayData> source;
        DragRasterKey key;
        QColor color;
        QImage image;
        bool visible=false;
    };
    mutable std::array<DragCreaseLayer,2> dragCreaseLayers;
    void scheduleWire(QSize size,qreal dpr,QPointF phase){
        resizeWire={};
        if(!display||display->surfaceCreases.size()+display->mirroredSurfaceCreases.size()<6000||
           !styledWireframe()||entrance.active()||compareShell||releasedCreases)return;
        const auto key=dragRasterKey(cameraRevision,size,dpr,phase);
        if(!key.usable())return;
        const auto* palette=reviewPalette();
        const auto creaseColor=outlineColor(palette);
        const auto edgeColor=meshEdgeColor(palette);
        const auto styles=wireEdgeStyles(palette);
        const auto mirrorStyles=wireEdgeStyles(palette,true);
        const bool drawNet=controlNetVisible&&gesture==Gesture::None&&pendingPointPositions.isEmpty();
        auto task=std::make_shared<std::packaged_task<ResizeWire::Raster()>>(
            [data=display,camera=dragCamera(),size,key,creaseColor,styles,mirrorStyles,drawNet]{
                ResizeWire::Raster result;
                const QRectF viewport(QRect(QPoint{},size));
                const auto layer=[&](auto paint){
                    QImage pixels(key.pixels,QImage::Format_ARGB32_Premultiplied);
                    if(pixels.isNull())return pixels;
                    pixels.setDevicePixelRatio(key.dpr);
                    pixels.fill(Qt::transparent);
                    QPainter painter(&pixels);
                    painter.setRenderHint(QPainter::Antialiasing);
                    painter.translate(key.phase/key.dpr);
                    paint(painter);
                    painter.end();
                    return pixels;
                };
                result.creases=layer([&](QPainter& painter){
                    const auto clip=viewport.adjusted(-1,-1,1,1);
                    auto lines=projectCreases(data->surfaceCreases,camera,clip);
                    if(camera.mirror)lines+=projectCreases(data->mirroredSurfaceCreases,camera,clip);
                    result.creasesVisible=!lines.isEmpty();
                    painter.setPen(QPen(creaseColor,1));
                    painter.drawLines(lines);
                });
                if(drawNet)result.net=layer([&](QPainter& painter){
                    const auto clip=viewport.adjusted(-8,-8,8,8);
                    result.points.reserve(data->points.size());
                    for(const auto& point:data->points)result.points.append(camera.point(camera.split?
                        fs::presentation::bodyPoint(point.position,camera.splitX):point.position));
                    ControlEdgeStrokes edges,mirrors;
                    result.obstacles.reserve(data->edges.size());
                    for(const auto& edge:data->edges){
                        const auto visible=[&](const QLineF& segment){
                            return clip.intersects(QRectF(segment.p1(),segment.p2()).normalized().adjusted(-1,-1,1,1));
                        };
                        const auto append=[&](QLineF line){
                            result.obstacles.append(line);
                            if(visible(line))edges.add(edge,line);
                        };
                        const auto a=data->points[edge.ia].position,b=data->points[edge.ib].position;
                        if(camera.split){
                            for(const auto& segment:fs::presentation::bodySegments(a,b,camera.splitX))
                                append(QLineF(camera.point(segment[0]),camera.point(segment[1])));
                        }else append(QLineF(result.points[edge.ia],result.points[edge.ib]));
                        if(edge.mirror&&(a.y!=0||b.y!=0)){
                            const QLineF reflected(camera.point(mirrored(a)),camera.point(mirrored(b)));
                            if(visible(reflected))mirrors.add(edge,reflected);
                        }
                    }
                    result.netVisible=edges.visible||mirrors.visible;
                    mirrors.paint(painter,mirrorStyles);
                    edges.paint(painter,styles);
                });
                return result;
            });
        auto future=task->get_future().share();
        if(resizeRenderPool().tryStart([task]{(*task)();}))
            resizeWire={std::move(future),display,key,creaseColor,edgeColor};
    }
    bool layerMatches(QSize size,qreal dpr) const {
        return resizeLayer.image.valid() && resizeLayer.revision==cameraRevision &&
            resizeLayer.source.lock()==snapshot && resizeLayer.size==size && resizeLayer.dpr==dpr &&
            resizeLayer.visible==sectionVisible && resizeLayer.grid==gridVisible && resizeLayer.fill==fillVisible &&
            highlightedSections.isEmpty() && !entrance.active();
    }
    void scheduleSections(QSize size,qreal dpr,QPointF phase){
        resizeLayer={};
        const QSize pixels(qCeil(size.width()*dpr+phase.x()),qCeil(size.height()*dpr+phase.y()));
        if(fillVisible||!snapshot||snapshot->sections.size()<8||pixels.isEmpty()||qint64(pixels.width())*pixels.height()>4*1024*1024||
           entrance.active()||!highlightedSections.isEmpty()||sectionSource.lock()!=snapshot||sectionProjection!=projection||
           !samePosition(sectionCenter,cameraCenter)||sectionExtent!=cameraExtent||sectionYaw!=yaw||sectionPitch!=pitch||
           sectionFocal!=focalLength||scale*dpr>sectionCap||scale*dpr*4<sectionCap)return;
        struct Stroke {QColor color;QPolygonF path;};
        QVector<Stroke> paths;
        const auto* palette=reviewPalette();
        for(const auto& section:snapshot->sections){
            if(!sectionVisible[section.kind-1])continue;
            if(snapshot->showCurvature&&section.showCurvature&&!fillVisible)return;
            const bool dotted=(section.kind==1&&(projection==HullProjection::Profile||projection==HullProjection::Plan))||
                (section.kind==2&&(projection==HullProjection::Body||projection==HullProjection::Plan))||
                (section.kind==3&&(projection==HullProjection::Profile||projection==HullProjection::Body));
            if(dotted){if(gridVisible&&snapshot->overlay.present)continue;return;}
            const auto color=wireSectionColor(sourceColor(section.color),palette);
            for(const auto& path:section.paths){
                const auto found=sectionLines.constFind(reinterpret_cast<quintptr>(&path));
                if(found==sectionLines.cend()||!found->initialized)return;
                if(!found->line.isEmpty())paths.append({color,found->line});
                if(!found->mirror.isEmpty())paths.append({color,found->mirror});
            }
        }
        if(paths.isEmpty())return;
        const QTransform transform(scale,0,0,scale,offset.x(),offset.y());
        // Workers own their paint device and implicitly shared immutable polygons;
        // never capture a widget or model pointer. A saturated pool falls back inline.
        auto task=std::make_shared<std::packaged_task<QImage()>>([pixels,dpr,phase,transform,paths=std::move(paths)]{
            QImage image(pixels,QImage::Format_ARGB32_Premultiplied);
            if(image.isNull())return image;
            image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
            QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);painter.translate(phase/dpr);
            for(const auto& stroke:paths){painter.setPen(QPen(stroke.color,1));painter.drawPolyline(transform.map(stroke.path));}
            painter.end();return image;
        });
        auto future=task->get_future().share();
        if(resizeRenderPool().tryStart([task]{(*task)();}))
            resizeLayer={std::move(future),cameraRevision,size,dpr,phase,gridVisible,fillVisible,sectionVisible,snapshot};
    }
    struct CameraPose {double scale=1,extent=1;QPointF offset;fs::Vec3 center;};
    struct CameraVelocity {double logScale=0,extent=0;QPointF offset;fs::Vec3 center;};
    struct CameraMotion {bool active=false;CameraPose from,to;qint64 start=0;int duration=120;CameraVelocity fromVelocity,velocity;} cameraMotion;
    struct HoverMotion {fs::EntityId id=0;HullEntity kind=HullEntity::Point;double alpha=0,from=0,target=0;qint64 start=0;int duration=100;};
    QVector<HoverMotion> hoverMotion;
    fs::EntityId hovered=0;
    QSet<fs::EntityId> emphasized;HullEntity emphasizedKind=HullEntity::Point;qint64 emphasizedAt=-1000;
    QSet<fs::EntityId> announcedSelection;
    std::unique_ptr<InteractionDriver> interactionDriver;
    QRectF interactionDirty;
    CameraPose cameraPose()const{return {scale,cameraExtent,offset,cameraCenter};}
    void applyCamera(const CameraPose& pose){
        const auto revision=cameraRevision;const bool rebased=!samePosition(cameraCenter,pose.center)||cameraExtent!=pose.extent;
        scale=pose.scale;offset=pose.offset;cameraCenter=pose.center;cameraExtent=pose.extent;
        ++cameraRevision;if(rebased)curvePathRevision=~quint64(0);else reuseCurvePaths(revision);
    }
    void sampleCamera(qint64 now){
        if(!cameraMotion.active)return;
        const double time=std::clamp(double(now-cameraMotion.start)/cameraMotion.duration,0.,1.);
        const auto& a=cameraMotion.from;const auto& b=cameraMotion.to;
        const auto spring=[&](double from,double to,double velocity,double& nextVelocity){
            const double delta=from-to,carry=velocity*cameraMotion.duration+9*delta,decay=std::exp(-9*time);
            nextVelocity=(carry-9*(delta+carry*time))*decay/cameraMotion.duration;
            return to+(delta+carry*time)*decay;
        };
        const auto& initial=cameraMotion.fromVelocity;auto& velocity=cameraMotion.velocity;CameraPose value;
        const double logScale=spring(std::log(a.scale),std::log(b.scale),initial.logScale,velocity.logScale);
        const double extent=display?display->mesh.extent:1;
        value.scale=qBound(1e-4/extent,std::exp(logScale),1e7/extent);
        if(value.scale!=std::exp(logScale))velocity.logScale=0;
        value.extent=qMax(1e-12,spring(a.extent,b.extent,initial.extent,velocity.extent));
        double vx=0,vy=0;
        value.offset={spring(a.offset.x(),b.offset.x(),initial.offset.x(),vx),spring(a.offset.y(),b.offset.y(),initial.offset.y(),vy)};velocity.offset={vx,vy};
        value.center={spring(a.center.x,b.center.x,initial.center.x,velocity.center.x),spring(a.center.y,b.center.y,initial.center.y,velocity.center.y),spring(a.center.z,b.center.z,initial.center.z,velocity.center.z)};
        if(time>=1){value=b;velocity={};cameraMotion.active=false;}applyCamera(value);
    }
    QPainterPath interactionShape(HullEntity kind,fs::EntityId id)const{
        QPainterPath path;if(!display)return path;
        if(kind==HullEntity::Point){if(undoingPlacements.contains(id))return path;const auto index=display->pointIndices.constFind(id);if(index!=display->pointIndices.cend())path.addEllipse(projectPoint(controlPosition(displayedPosition(display->points[*index]))).pixel,6,6);}
        else if(kind==HullEntity::Edge){for(const auto& edge:display->edges)if(edge.id==id){for(const auto& span:selectableEdgeSpans(edge)){path.moveTo(projectPoint(span[0]).pixel);path.lineTo(projectPoint(span[1]).pixel);}break;}}
        else if(kind==HullEntity::Face){for(const auto& face:display->faces)if(face.id==id){for(const auto& polygon:faceParts(face)){QPolygonF pixels;for(auto point:polygon)pixels.append(projectPoint(point).pixel);path.addPolygon(pixels);path.closeSubpath();}break;}}
        else {prepareCurvePaths();for(int i=0;i<display->curves.size();++i)if(display->curves[i].id==id&&display->curves[i].flow==(kind==HullEntity::Flowline)){path=curvePathTransform.map(curvePaths[i].path);break;}}
        return path;
    }
    bool fitted=true;
    double yaw=-30*Pi/180,pitch=25*Pi/180;
    enum class Gesture { None, Pan, PendingRotate, Rotate, Move, Box, Stroke, BlockedMove, Background } gesture=Gesture::None;
    BackgroundMode backgroundMode=BackgroundMode::None;
    fs::BackgroundImage backgroundStart,backgroundPreview;
    bool backgroundPreviewing=false;int backgroundSide=0;
    QPointF press,last;
    QVector<fs::PointMove> dragStarts;
    std::shared_ptr<const QVector<fs::Section>> previewSections;
    DragSections compareSections;DragShell compareShell;
    std::optional<QVector<fs::presentation::Segment>> releasedCreases;
    std::shared_ptr<const DragShellRaster> shellPaint;
    std::optional<DragRasterKey> observedDragTarget;
    DragRasterCamera dragCamera()const{
        fs::Vec3 right,up,depth;basis(right,up,depth);
        const bool split=splitBody();
        return {cameraCenter,right,up,depth,offset,scale,cameraExtent,cameraDistanceFactor(),
                split?fs::presentation::splitLocation(*snapshot):0.,projection==HullProjection::Perspective,
                split,snapshot->bothSides&&projection!=HullProjection::Profile};
    }

    fs::Vec3 dragDelta;
    bool precise=false,soft=false,fromHandle=false;int axis=0,hoverAxis=0;
    HullTransform transformTool=HullTransform::Move,dragTool=HullTransform::Move;
    std::array<double,3> axisDeltas{},rotationSin{},rotationCos{};
    std::array<double,3> transformDeltas()const{
        return dragTool==HullTransform::Move?std::array{dragDelta.x,dragDelta.y,dragDelta.z}:axisDeltas;
    }
    struct TransformEditor {
        struct Readout { HullTransform tool; std::array<double,3> deltas; quint64 sourceRevision; };
        QFrame* panel=nullptr;
        std::array<QDoubleSpinBox*,3> fields{};
        std::array<QLabel*,3> axes{},units{};
        QVariantAnimation* widthMotion=nullptr;
        int fieldWidth=0;
        int targetWidth=0;
        bool expandLeft=false;
        std::optional<Readout> lastDrag;
        bool suppressRightMenu=false;
    } transformEditor;
    void rememberTransformDrag(){
        transformEditor.lastDrag=TransformEditor::Readout{dragTool,transformDeltas(),committedSnapshot->revision};
    }
    bool transformEditorContains(const QWidget* widget)const{
        if(transformEditor.panel)for(auto* at=widget;at;at=at->parentWidget())
            if(at==transformEditor.panel)return true;
        return false;
    }
    QString digits;double radius=0;fs::Vec3 pivot;QHash<fs::EntityId,double> weights;
    fs::Vec3 handlePosition(fs::Vec3 p)const{return equipmentIds.isEmpty()?controlPosition(p):p;}
    QPointF axisVector(int a,fs::Vec3 at) const {
        const double h=std::max(1e-8,cameraExtent*1e-6);auto p=handlePosition(at),q=p;
        if(a==1)q.x+=h;else if(a==2)q.y+=(equipmentIds.isEmpty() && splitBody() && at.x<=fs::presentation::splitLocation(*snapshot))?-h:h;else q.z+=h;
        return (projectPoint(q).pixel-projectPoint(p).pixel)/h;
    }
    fs::ga::InteriorPtr liveDeck;
    QHash<fs::EntityId,fs::Vec3> pendingPointPositions;
    struct DeferredHandle {
        int axis;
        HullTransform tool;
        QPointF start,last;
        bool released=false;
    };
    std::optional<DeferredHandle> deferredHandle;
    bool handlePublicationPending=false;
    double dragBodySign=1;
    QSet<fs::EntityId> boxBase,boxPreview;
    QPolygonF stroke;bool strokeAdditive=false;
    struct ProjectedFace {fs::EntityId id;QPolygonF polygon;QRectF bounds;double depth;};
    QVector<ProjectedFace> strokeFaces;
    QVector<QPair<fs::EntityId,QLineF>> strokeSegments;
    QHash<fs::EntityId,QVector<qsizetype>> strokeFaceParts;
    struct StrokePaint {
        DragRasterKey key{};
        QImage fill,border,ink,outline;
        QSet<fs::EntityId> painted;
    };
    mutable StrokePaint strokePaint;
    QVector<QVector<fs::Vec3>> faceParts(const DisplayFace& face)const{
        QVector<fs::Vec3> pts;bool offCenter=false;
        for(auto i:face.points){auto p=displayedPosition(display->points[i]);pts.append(p);offCenter|=p.y!=0;}
        auto parts=controlPolygons(pts);
        if(face.mirror&&offCenter&&projection!=HullProjection::Profile){for(auto& p:pts)p=mirrored(p);parts.append(pts);}
        return parts;
    }
    void prepareStroke(){
        if(!display)return;
        if(kind==HullEntity::Edge){
            for(const auto& edge:display->edges)for(const auto& span:selectableEdgeSpans(edge))
                strokeSegments.append({edge.id,QLineF(projectPoint(span[0]).pixel,projectPoint(span[1]).pixel)});
            return;
        }
        if(isCurveSelection(kind)){
            prepareCurvePaths();
            for(qsizetype i=0;i<display->curves.size();++i){
                const auto& curve=display->curves[i];
                if(curve.marker||curve.flow!=(kind==HullEntity::Flowline)||!curveVisible(curve))continue;
                const auto subpaths=curvePaths[i].path.toSubpathPolygons(curvePathTransform);
                for(const auto& path:subpaths)
                    for(qsizetype j=1;j<path.size();++j)
                        strokeSegments.append({curve.id,QLineF(path[j-1],path[j])});
            }
            return;
        }
        for(const auto& face:display->faces)for(const auto& part:faceParts(face)){
            QPolygonF poly;double depth=0;for(auto p:part){auto q=projectPoint(p);poly.append(q.pixel);depth+=q.depth;}
            if(poly.size()>=3)strokeFaces.append({face.id,poly,poly.boundingRect(),depth/poly.size()});
        }
        // The nearest face has the smallest projected depth. Preserve the
        // original polygon order when two faces lie at the same depth.
        std::stable_sort(strokeFaces.begin(),strokeFaces.end(),[](const auto& a,const auto& b){return a.depth<b.depth;});
        if(display->faces.size()>=tiledFaceThreshold)
            for(qsizetype i=0;i<strokeFaces.size();++i)strokeFaceParts[strokeFaces[i].id].append(i);
    }
    void extendStroke(QPointF pixel){
        QLineF line(stroke.last(),pixel);if(line.isNull())return;stroke.append(pixel);
        const auto box=QRectF(line.p1(),line.p2()).normalized().adjusted(-2,-2,2,2);
        auto nearSegment=[](QPointF p,QLineF l){auto d=l.p2()-l.p1();double n=QPointF::dotProduct(d,d);
            auto t=n?std::clamp(QPointF::dotProduct(p-l.p1(),d)/n,0.,1.):0.;return QLineF(p,l.pointAt(t)).length()<=2.;};
        for(const auto& [id,seg]:strokeSegments){if(!box.intersects(QRectF(seg.p1(),seg.p2()).normalized().adjusted(-.01,-.01,.01,.01)))continue;
            if(line.intersects(seg,nullptr)==QLineF::BoundedIntersection||nearSegment(seg.p1(),line)||nearSegment(seg.p2(),line)||nearSegment(line.p1(),seg)||nearSegment(line.p2(),seg))boxPreview.insert(id);
        }
        if(strokeFaces.isEmpty())return;
        // Split at actual polygon crossings, including narrow faces between delivered mouse events.
        // At each interval pick the front face by the same depth rule as a single click.
        QVector<double> cuts{0,1};QVector<const ProjectedFace*> candidates;
        const auto d=line.p2()-line.p1();const double n=QPointF::dotProduct(d,d);
        for(const auto& face:strokeFaces){if(!box.intersects(face.bounds))continue;candidates.append(&face);
            for(int i=0;i<face.polygon.size();++i){QPointF x;if(line.intersects({face.polygon[i],face.polygon[(i+1)%face.polygon.size()]},&x)==QLineF::BoundedIntersection)
                cuts.append(std::clamp(QPointF::dotProduct(x-line.p1(),d)/n,0.,1.));}}
        std::sort(cuts.begin(),cuts.end());for(int i=1;i<cuts.size();++i){if(cuts[i]<=cuts[i-1])continue;
            auto p=line.pointAt((cuts[i]+cuts[i-1])*.5);
            for(const auto* f:candidates)if(f->bounds.contains(p)&&f->polygon.containsPoint(p,Qt::OddEvenFill)){
                boxPreview.insert(f->id);
                break;
            }
        }
    }
    bool drawStrokeFaces(QPainter& painter,const QSet<fs::EntityId>& ids,QSize size,qreal dpr)const{
        if(strokeFaceParts.isEmpty())return false;
        const auto key=dragRasterKey(cameraRevision,size,dpr,painter.deviceTransform().map(QPointF{}));
        if(!key.usable())return false;
        auto& layer=strokePaint;
        if(!(layer.key==key)||layer.fill.isNull()){
            layer={};
            layer.key=key;
            layer.fill=QImage(key.pixels,QImage::Format_ARGB32_Premultiplied);
            layer.border=QImage(key.pixels,QImage::Format_Grayscale8);
            layer.ink=QImage(key.pixels,QImage::Format_Grayscale8);
            layer.outline=QImage(key.pixels,QImage::Format_ARGB32_Premultiplied);
            if(layer.fill.isNull()||layer.border.isNull()||layer.ink.isNull()||layer.outline.isNull()){
                layer={};return false;
            }
            layer.fill.setDevicePixelRatio(dpr);
            layer.outline.setDevicePixelRatio(dpr);
            layer.fill.fill(Qt::transparent);
            layer.outline.fill(Qt::transparent);
            layer.border.fill(0);
            layer.ink.fill(0);
        }
        if(layer.painted.size()!=ids.size()){
            QPainter target(&layer.fill);
            target.setRenderHint(QPainter::Antialiasing);
            target.translate(key.phase/dpr);
            target.setPen(Qt::NoPen);
            target.setBrush(controlFaceSelectionFill);
            QRect dirty;
            const double margin=(controlFaceSelectionWidth+1.8)*dpr/2+1.;
            // A stroke only adds hits. Update the raster for new faces and
            // retain the already drawn marks while the pointer moves.
            for(auto id:ids)if(!layer.painted.contains(id)){
                const auto parts=strokeFaceParts.constFind(id);
                if(parts==strokeFaceParts.cend())continue;
                for(auto index:*parts){
                    const auto& polygon=strokeFaces[index].polygon;
                    target.drawPolygon(polygon);
                    const auto bounds=strokeFaces[index].bounds;
                    const QRectF pixelBounds(bounds.topLeft()*dpr+key.phase,bounds.size()*dpr);
                    dirty|=pixelBounds.adjusted(-margin,-margin,margin,margin).intersected(QRectF(layer.outline.rect())).toAlignedRect();
                    auto a=polygon.back()*dpr+key.phase;
                    for(const auto& vertex:polygon){
                        const auto b=vertex*dpr+key.phase;
                        shellStroke(layer.border,a,b,(controlFaceSelectionWidth+1.8)*dpr/2,&layer.ink,controlFaceSelectionWidth*dpr/2);
                        a=b;
                    }
                }
            }
            target.end();
            layer.painted=ids;
            updateSelectionStroke(layer.outline,layer.border,layer.ink,dirty);
        }
        painter.drawImage(-key.phase/dpr,layer.fill);
        painter.drawImage(-key.phase/dpr,layer.outline);
        return true;
    }
    QString blockedReason;
    struct {
        QSet<int> keys;
        QTimer pulse,settle;
        fs::Vec3 delta;
        bool initialPulse=false,preview=false;
        std::optional<quint64> awaitingRevision;
        double metres=.01;
        QFrame* editor=nullptr;
        QDoubleSpinBox* field=nullptr;
    } nudge;
    bool moved=false,lastRightDragged=false;
    bool contextMenuOnRelease=false;
    bool splitBody()const{return snapshot&&!stationX&&!snapshot->bothSides&&projection==HullProjection::Body;}
    void rebuildDisplay(bool visibilityOnly=false){
        // Keep just the preceding visibility combination for an immediate toggle back.
        const auto next=snapshot?displayData(committedSnapshot,snapshot->bothSides,splitBody(),hiddenControlLayers,
            visibilityChanges,visibilityOnly?display.get():nullptr,stationX?&snapshot->sections.front():nullptr,
            preferenceColors.value("underwatercoloralpha").toInt(snapshot->underwaterColorAlpha)):nullptr;
        previousVisibilityDisplay=visibilityOnly?display:nullptr;display=next;
    }
    fs::Vec3 controlPosition(fs::Vec3 p)const{return splitBody()?fs::presentation::bodyPoint(p,fs::presentation::splitLocation(*snapshot)):p;}
    QVector<fs::presentation::Segment> controlSegments(fs::Vec3 a,fs::Vec3 b)const{
        return splitBody()?fs::presentation::bodySegments(a,b,fs::presentation::splitLocation(*snapshot)):QVector<fs::presentation::Segment>{{a,b}};
    }
    QVector<fs::presentation::Segment> selectableEdgeSpans(const DisplayEdge &edge)const{
        const auto a=displayedPosition(display->points[edge.ia]),b=displayedPosition(display->points[edge.ib]);
        auto spans=controlSegments(a,b);
        if(edge.mirror && (a.y!=0 || b.y!=0))spans.append(fs::presentation::Segment{mirrored(a),mirrored(b)});
        return spans;
    }
    void drawSelectedEdges(QPainter& painter,const QSet<fs::EntityId>& ids,bool final,bool stroking,
                           QSize size,qreal dpr) const {
        const auto keyline=controlSelectionPen(controlSelectionKeyline,controlEdgeSelectionWidth+1.8);
        const auto ink=controlSelectionPen(controlSelectionInk,controlEdgeSelectionWidth);
        if(final||ids.size()<256){
            QPainterPath outline;
            for(const auto& edge:display->edges)if(ids.contains(edge.id))
                for(const auto& span:selectableEdgeSpans(edge)){
                    outline.moveTo(projectPoint(span[0]).pixel);
                    outline.lineTo(projectPoint(span[1]).pixel);
                }
            painter.strokePath(outline,keyline);
            painter.strokePath(outline,ink);
            return;
        }
        const auto selectedLines=[&]{
            QVector<Projected> points,mirrors;
            projectInspectionPoints(false,points,mirrors);
            QVector<QLineF> lines;
            lines.reserve(ids.size());
            for(const auto& edge:display->edges)if(ids.contains(edge.id)){
                if(points.isEmpty()){
                    for(const auto& span:selectableEdgeSpans(edge))
                        lines.append(QLineF(projectPoint(span[0]).pixel,projectPoint(span[1]).pixel));
                }else{
                    lines.append(QLineF(points[edge.ia].pixel,points[edge.ib].pixel));
                    if(edge.mirror&&!mirrors.isEmpty()&&
                        (displayedPosition(display->points[edge.ia]).y!=0||displayedPosition(display->points[edge.ib]).y!=0))
                        lines.append(QLineF(mirrors[edge.ia].pixel,mirrors[edge.ib].pixel));
                }
            }
            return lines;
        };
        const auto key=dragRasterKey(cameraRevision,size,dpr,painter.deviceTransform().map(QPointF{}));
        const bool live=stroking||gesture==Gesture::Move||!pendingPointPositions.isEmpty();
        auto& layer=edgeSelectionLayer;
        if(!live&&!layer.pixels.isNull()&&layer.target==key&&layer.source.lock()==display&&layer.ids==ids){
            painter.drawImage(-key.phase/dpr,layer.pixels);
            return;
        }
        const auto lines=selectedLines();
        QImage pixels;
        if(key.usable()){
            QImage border(key.pixels,QImage::Format_Grayscale8),inkMask(key.pixels,QImage::Format_Grayscale8);
            if(!border.isNull()&&!inkMask.isNull()){
                // Each pass uses the union of all strokes. Shared vertices retain
                // a single pale outline below the blue ink, including during lasso selection.
                border.fill(0);
                inkMask.fill(0);
                for(const auto& line:lines){
                    const auto a=line.p1()*dpr+key.phase,b=line.p2()*dpr+key.phase;
                    shellStroke(border,a,b,keyline.widthF()*dpr/2,&inkMask,ink.widthF()*dpr/2);
                }
                pixels=selectionStrokeImage(border,inkMask,dpr);
            }
        }
        if(pixels.isNull()){
            painter.setPen(keyline);
            painter.drawLines(lines);
            painter.setPen(ink);
            painter.drawLines(lines);
        }else{
            painter.drawImage(-key.phase/dpr,pixels);
            if(!live)layer={display,ids,key,std::move(pixels)};
        }
    }
    QVector<QVector<fs::Vec3>> controlPolygons(const QVector<fs::Vec3>& p)const{
        return splitBody()?fs::presentation::bodyPolygons(p,fs::presentation::splitLocation(*snapshot)):QVector<QVector<fs::Vec3>>{p};
    }
    struct FacePatch {
        QPolygonF polygon;
        QRectF bounds;
        double depth=0;
        bool empty=false;
        fs::EntityId id=0;
        bool mirror=false;
        QVector<double> vertexDepths;
    };
    bool faceOrientationPreview=false;
    QSet<fs::EntityId> orientationConflicts, orientationFlipped;
    void projectInspectionPoints(bool final,QVector<Projected>& pixels,QVector<Projected>& reflected)const{
        if(!splitBody()){
            pixels.reserve(display->points.size());
            const bool mirror=snapshot->bothSides && projection!=HullProjection::Profile;
            if(mirror)reflected.reserve(display->points.size());
            for(const auto& point:display->points){
                const auto p=displayedPosition(point,final);
                pixels.append(projectPoint(p));
                if(mirror)reflected.append(projectPoint(mirrored(p)));
            }
        }
    }
    QVector<FacePatch> projectFacePatches(bool final,const QRectF* clip=nullptr)const{
        QVector<Projected> pixels,reflected;
        projectInspectionPoints(final,pixels,reflected);
        QVector<FacePatch> patches;
        patches.reserve(display->faces.size());
        auto collect=[&](const auto& vertices,auto projectVertex,bool empty,fs::EntityId id,bool mirror=false){
            if(vertices.size()<3)return;
            FacePatch patch;
            patch.empty=empty;
            patch.id=id;
            patch.mirror=mirror;
            QVarLengthArray<QPointF,8> polygon;
            polygon.reserve(vertices.size());
            patch.vertexDepths.reserve(vertices.size());
            double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
            for(const auto& vertex:vertices){
                const auto projected=projectVertex(vertex);
                const auto p=projected.pixel;
                polygon.append(p);
                patch.vertexDepths.append(projected.depth);
                left=std::min(left,p.x());right=std::max(right,p.x());
                top=std::min(top,p.y());bottom=std::max(bottom,p.y());
                patch.depth+=projected.depth;
            }
            patch.bounds=QRectF(QPointF(left,top),QPointF(right,bottom)).adjusted(-2,-2,2,2);
            if(clip&&!clip->intersects(patch.bounds))return;
            patch.polygon.reserve(polygon.size());
            for(auto p:polygon)patch.polygon.append(p);
            patch.depth/=vertices.size();
            patches.append(std::move(patch));
        };
        auto appendFace=[&](const DisplayFace& face,bool empty){
            if(splitBody()){
                for(const auto& part:faceParts(face))
                    collect(part,[&](auto p){return projectPoint(p);},empty,face.id);
            }else{
                collect(face.points,[&](int i){return pixels[i];},empty,face.id);
                if(face.mirror && !reflected.isEmpty())
                    collect(face.points,[&](int i){return reflected[i];},empty,face.id,true);
            }
        };
        for(const auto& cell:emptyControlCells(*display))appendFace(cell,true);
        for(const auto& face:display->faces)appendFace(face,false);
        std::stable_sort(patches.begin(),patches.end(),[](const auto& a,const auto& b){
            return a.depth>b.depth;
        });
        return patches;
    }
    void drawFaceOrientation(QPainter& painter) const {
        painter.setRenderHint(QPainter::Antialiasing);
        const QPen outline(QColor("#314b60"));
        for(const auto& patch:projectFacePatches(true)){
            if(patch.empty){
                painter.setPen(outline);
                paintFacePatch(painter,patch);
                continue;
            }
            double area=0;
            QPointF previous=patch.polygon.back();
            for(const auto& point:patch.polygon){
                area+=previous.x()*point.y()-point.x()*previous.y();
                previous=point;
            }
            const bool front=patch.mirror?area>0:area<0;
            painter.setBrush(front?QColor("#578cca"):QColor("#c7584f"));
            painter.setPen(orientationFlipped.contains(patch.id)?QPen(QColor("#0b604f"),3):outline);
            painter.drawPolygon(patch.polygon);
        }
        if(orientationConflicts.isEmpty())return;
        QVector<QLineF> lines;
        for(const auto& edge:display->edges){
            if(!orientationConflicts.contains(edge.id))continue;
            const auto& a=display->points[edge.ia].position;
            const auto& b=display->points[edge.ib].position;
            lines.append({projectPoint(a).pixel,projectPoint(b).pixel});
            if(edge.mirror&&snapshot->bothSides)
                lines.append({projectPoint(mirrored(a)).pixel,projectPoint(mirrored(b)).pixel});
        }
        painter.setPen(QPen(QColor("#573409"),5));painter.drawLines(lines);
        painter.setPen(QPen(QColor("#ffbd54"),3));painter.drawLines(lines);
    }
    template<class Patch>
    struct PanTileCache {
        std::weak_ptr<const DisplayData> display;
        quint64 camera=0;
        qreal dpr=0;
        QPointF origin;
        QVector<Patch> patches;
        QHash<QPoint,QPixmap> tiles;
    };
    using FaceTileCache=PanTileCache<FacePatch>;
    mutable FaceTileCache faceTiles,selectedFaceTiles;
    mutable QSet<fs::EntityId> tiledFaceSelection;
    struct LineStroke {QLineF line;QRectF bounds;};
    mutable PanTileCache<LineStroke> normalTiles, inspectionControlTiles;
    mutable std::weak_ptr<const fs::ModelSnapshot> normalTileSnapshot;
    mutable QSet<fs::EntityId> tiledNormalSelection;
    mutable quint64 faceProjectionBuilds=0, inspectionControlProjectionBuilds=0;
    static QColor faceFill(){return QColor(181,215,221);}
    static QColor faceStroke(){return QColor(53,86,100);}
    static QPen faceOutline(){return QPen(faceStroke(),1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);}
    static void paintFacePatch(QPainter& painter,const FacePatch& patch){
        painter.setBrush(patch.empty?QColor(Qt::white):faceFill());
        painter.drawPolygon(patch.polygon);
    }
    static constexpr int faceDepthMargin=2;
    static FillDepth rasterFaceFills(QImage& image,QPointF origin,const QVector<const FacePatch*>& patches){
        image.fill(Qt::transparent);
        FillDepth depth;
        if(patches.isEmpty())return depth;
        const qreal dpr=image.devicePixelRatio();
        // An outline can cover pixels across a tile boundary. Include depth
        // samples on both sides so a hidden edge cannot show at the seam.
        origin-=QPointF(faceDepthMargin,faceDepthMargin)/dpr;
        const int width=image.width()+2*faceDepthMargin,height=image.height()+2*faceDepthMargin;
        depth.size={width,height};
        depth.pixels.assign(size_t(width)*size_t(height),std::numeric_limits<float>::infinity());
        struct Crossing {double x,z;};
        QVarLengthArray<Crossing,8> crossings;
        for(const auto* patch:patches){
            const auto& polygon=patch->polygon;
            const QRgb color=patch->empty?qRgb(255,255,255):faceFill().rgb();
            const int top=int(std::clamp(std::floor((patch->bounds.top()-origin.y())*dpr),0.,double(height)));
            const int bottom=int(std::clamp(std::ceil((patch->bounds.bottom()-origin.y())*dpr),0.,double(height)));
            // Intersect each row with the polygon in screen space. Odd-even
            // spans also handle concave control faces and inferred white cells.
            for(int row=top;row<bottom;++row){
                const double y=origin.y()+(row+.5)/dpr;
                crossings.clear();
                for(int i=0,j=polygon.size()-1;i<polygon.size();j=i++){
                    const auto a=polygon[j],b=polygon[i];
                    if((a.y()>y)==(b.y()>y))continue;
                    const double t=(y-a.y())/(b.y()-a.y());
                    crossings.append({(a.x()+t*(b.x()-a.x())-origin.x())*dpr,
                                      patch->vertexDepths[j]+t*(patch->vertexDepths[i]-patch->vertexDepths[j])});
                }
                std::sort(crossings.begin(),crossings.end(),[](const auto& a,const auto& b){return a.x<b.x;});
                auto* pixels=row>=faceDepthMargin&&row<height-faceDepthMargin
                    ?reinterpret_cast<QRgb*>(image.scanLine(row-faceDepthMargin)):nullptr;
                auto* depths=depth.pixels.data()+size_t(row)*size_t(width);
                for(qsizetype i=0;i+1<crossings.size();i+=2){
                    const auto [left,zLeft]=crossings[i];
                    const auto [right,zRight]=crossings[i+1];
                    const int begin=int(std::clamp(std::ceil(left-.5),0.,double(width)));
                    const int end=int(std::clamp(std::ceil(right-.5),0.,double(width)));
                    if(begin>=end)continue;
                    const double step=(zRight-zLeft)/(right-left);
                    double z=zLeft+(begin+.5-left)*step;
                    for(int col=begin;col<end;++col,z+=step){
                        if(z>depths[col])continue;
                        depths[col]=float(z);
                        if(pixels&&col>=faceDepthMargin&&col<width-faceDepthMargin)
                            pixels[col-faceDepthMargin]=color;
                    }
                }
            }
        }
        return depth;
    }
    static void drawFaceBorders(QPainter& target,QRectF area,qreal dpr,const FillDepth& depth,
                                const QVector<const FacePatch*>& patches){
        if(!depth.available())return;
        target.save();
        target.setRenderHint(QPainter::Antialiasing);
        target.setPen(faceOutline());
        const qreal margin=faceDepthMargin/dpr;
        const QRectF padded=area.adjusted(-margin,-margin,margin,margin);
        const SectionOcclusion visible{depth,padded,padded};
        QVector<Projected> outline;
        for(const auto* patch:patches){
            outline.clear();
            for(int i=0;i<patch->polygon.size();++i)
                outline.append({patch->polygon[i],patch->vertexDepths[i],1.});
            outline.append(outline.front());
            visible.paint(target,outline);
        }
        target.restore();
    }
    static void rasterFacePatches(QImage& image,QPointF origin,const QVector<const FacePatch*>& patches){
        const auto depth=rasterFaceFills(image,origin,patches);
        QPainter target(&image);
        target.translate(-origin);
        drawFaceBorders(target,QRectF(origin,image.deviceIndependentSize()),image.devicePixelRatio(),depth,patches);
    }
    static void drawFaceRaster(QPainter& painter,QPointF origin,QSize pixels,qreal dpr,
                               const QVector<FacePatch>& patches){
        QImage raster(pixels,QImage::Format_ARGB32_Premultiplied);
        if(raster.isNull())return;
        raster.setDevicePixelRatio(dpr);
        const QRectF bounds(origin,raster.deviceIndependentSize());
        QVector<const FacePatch*> visible;
        for(const auto& patch:patches)
            if(bounds.intersects(patch.bounds))visible.append(&patch);
        if(painter.device()->devType()==QInternal::Picture){
            const auto depth=rasterFaceFills(raster,origin,visible);
            painter.drawImage(origin,raster);
            drawFaceBorders(painter,bounds,dpr,depth,visible);
        }else{
            rasterFacePatches(raster,origin,visible);
            painter.drawImage(origin,raster);
        }
    }
    bool drawLiveFaceRaster(QPainter& painter,QRect viewport,qreal dpr)const{
        constexpr int side=192;
        const auto key=dragRasterKey(cameraRevision,viewport.size(),dpr,painter.deviceTransform().map(QPointF{}));
        if(display->faces.size()<1024||!key.usable()||resizeRenderPool().maxThreadCount()<2)return false;
        const QRectF clip(viewport);
        const auto patches=projectFacePatches(false,&clip);
        if(patches.size()<1024){
            drawFaceRaster(painter,-key.phase/dpr,key.pixels,dpr,patches);
            return true;
        }
        struct Tile {QRect area;QVector<const FacePatch*> faces;QImage pixels;};
        const int columns=(key.pixels.width()+side-1)/side,rows=(key.pixels.height()+side-1)/side;
        std::vector<Tile> tiles(columns*rows);
        for(const auto& patch:patches){
            const auto bounds=patch.bounds.intersected(clip);
            const int left=qBound(0,qFloor((bounds.left()*dpr+key.phase.x())/side),columns-1);
            const int right=qBound(0,qFloor((bounds.right()*dpr+key.phase.x())/side),columns-1);
            const int top=qBound(0,qFloor((bounds.top()*dpr+key.phase.y())/side),rows-1);
            const int bottom=qBound(0,qFloor((bounds.bottom()*dpr+key.phase.y())/side),rows-1);
            for(int y=top;y<=bottom;++y)for(int x=left;x<=right;++x)tiles[y*columns+x].faces.append(&patch);
        }
        std::vector<Tile*> work;
        for(int y=0;y<rows;++y)for(int x=0;x<columns;++x){
            auto& tile=tiles[y*columns+x];
            if(tile.faces.isEmpty())continue;
            tile.area=QRect(x*side,y*side,side,side).intersected(QRect(QPoint{},key.pixels));
            tile.pixels=QImage(tile.area.size(),QImage::Format_ARGB32_Premultiplied);
            if(tile.pixels.isNull())return false;
            work.push_back(&tile);
        }
        // Each tile resolves visibility against all faces that touch it.
        const auto drawTile=[&](Tile& tile){
            tile.pixels.setDevicePixelRatio(dpr);
            rasterFacePatches(tile.pixels,(tile.area.topLeft()-key.phase)/dpr,tile.faces);
        };
        std::sort(work.begin(),work.end(),[](const auto* a,const auto* b){return a->faces.size()>b->faces.size();});
        std::vector<std::future<void>> jobs;
        const auto waitForTiles=qScopeGuard([&]{for(auto& job:jobs)if(job.valid())job.wait();});
        if(!work.empty()){
            jobs.reserve(work.size()-1);
            for(size_t i=1;i<work.size();++i){
                auto task=std::make_shared<std::packaged_task<void()>>([&,tile=work[i]]{drawTile(*tile);});
                jobs.push_back(task->get_future());
                resizeRenderPool().start([task]{(*task)();});
            }
            drawTile(*work.front());
            for(auto& job:jobs)job.get();
        }
        for(const auto* tile:work)painter.drawImage((tile->area.topLeft()-key.phase)/dpr,tile->pixels);
        return true;
    }
    template<class Patch,class PaintTile>
    void drawPanTiles(QPainter& painter,QRect viewport,qreal dpr,PanTileCache<Patch>& cache,PaintTile paintTile)const{
        // Work in device pixels so neighbouring tiles meet even at fractional DPI.
        constexpr int side=256;
        const QPoint shift=((offset-cache.origin)*dpr).toPoint();
        const int left=qFloor(-double(shift.x())/side),top=qFloor(-double(shift.y())/side);
        const int right=qCeil((viewport.width()*dpr-shift.x())/side);
        const int bottom=qCeil((viewport.height()*dpr-shift.y())/side);
        const QRect retained(left-1,top-1,right-left+2,bottom-top+2);
        cache.tiles.removeIf([&](QHash<QPoint,QPixmap>::iterator it){return !retained.contains(it.key());});
        struct PendingTile { QPoint position; QImage image; };
        std::vector<PendingTile> missing;
        for(int y=top;y<bottom;++y)for(int x=left;x<right;++x){
            const QPoint tile(x,y);
            if(!cache.tiles.contains(tile))
                missing.push_back({tile,QImage(side,side,QImage::Format_ARGB32_Premultiplied)});
        }
        const size_t parallel=cache.patches.size()>=1024
            ?std::min(missing.size(),size_t(resizeRenderPool().maxThreadCount())):std::min<size_t>(missing.size(),1);
        const auto fill=[&](size_t lane){
            for(size_t i=lane;i<missing.size();i+=parallel){
                auto& tile=missing[i];
                if(tile.image.isNull())continue;
                tile.image.setDevicePixelRatio(dpr);
                tile.image.fill(Qt::transparent);
                const QPointF origin=QPointF(tile.position*side)/dpr;
                QPainter target(&tile.image);
                target.setRenderHint(QPainter::Antialiasing);
                target.translate(-origin);
                paintTile(target,QRectF(origin,QSizeF(side/dpr,side/dpr)));
            }
        };
        std::vector<std::future<void>> jobs;
        jobs.reserve(parallel?parallel-1:0);
        const auto join=qScopeGuard([&]{for(auto& job:jobs)if(job.valid())job.wait();});
        for(size_t lane=1;lane<parallel;++lane){
            auto task=std::make_shared<std::packaged_task<void()>>([&,lane]{fill(lane);});
            jobs.push_back(task->get_future());
            if(!resizeRenderPool().tryStart([task]{(*task)();}))(*task)();
        }
        if(parallel)fill(0);
        for(auto& job:jobs)job.get();
        for(auto& tile:missing)
            if(!tile.image.isNull()){
                auto pixmap=QPixmap::fromImage(std::move(tile.image));
                if(!pixmap.isNull())cache.tiles.insert(tile.position,std::move(pixmap));
            }
        const QPointF translation=QPointF(shift)/dpr;
        for(int y=top;y<bottom;++y)for(int x=left;x<right;++x){
            const QPoint tile(x,y);
            const QPointF origin=QPointF(tile*side)/dpr;
            const auto found=cache.tiles.constFind(tile);
            if(found!=cache.tiles.constEnd())painter.drawPixmap(origin+translation,*found);
            else {
                const QRectF bounds(origin,QSizeF(side/dpr,side/dpr));
                painter.save();
                painter.translate(translation);
                painter.setClipRect(bounds,Qt::IntersectClip);
                paintTile(painter,bounds);
                painter.restore();
            }
        }
    }
    void drawFaceTiles(QPainter& painter,QRect viewport,qreal dpr)const{
        auto& cache=faceTiles;
        if(cache.display.lock()!=display || cache.camera!=cameraRevision || cache.dpr!=dpr){
            cache={display,cameraRevision,dpr,offset,projectFacePatches(false),{}};
            ++faceProjectionBuilds;
        }
        drawPanTiles(painter,viewport,dpr,cache,[&](QPainter& target,const QRectF& bounds){
            drawFaceRaster(target,bounds.topLeft(),QSize(qRound(bounds.width()*dpr),qRound(bounds.height()*dpr)),dpr,cache.patches);
        });
    }
    void drawLineTiles(QPainter& painter,QRect viewport,qreal dpr,PanTileCache<LineStroke>& cache,
                       const QPen& pen)const{
        drawPanTiles(painter,viewport,dpr,cache,[&](QPainter& target,const QRectF& bounds){
            QVector<QLineF> lines;
            for(const auto& stroke:std::as_const(cache.patches))
                if(bounds.intersects(stroke.bounds))lines.append(stroke.line);
            target.setPen(pen);
            target.drawLines(lines);
        });
    }
    template<class Visitor>
    void visitSelectedFacePolygons(const QSet<fs::EntityId>& ids,Visitor visit,
                                   const QRectF* clip=nullptr,bool reuseVertices=false)const{
        QVector<Projected> pixels,reflected;
        if(reuseVertices)projectInspectionPoints(false,pixels,reflected);
        const auto append=[&](const auto& vertices,auto project){
            QPolygonF polygon;
            polygon.reserve(vertices.size());
            for(const auto& vertex:vertices)polygon.append(project(vertex));
            if(!polygon.isEmpty()&&(!clip||clip->intersects(polygon.boundingRect().adjusted(-4,-4,4,4))))
                visit(std::move(polygon));
        };
        const auto projectFace=[&](const DisplayFace& face){
            if(pixels.isEmpty()){
                for(const auto& part:faceParts(face))
                    append(part,[&](auto point){return projectPoint(point).pixel;});
                return;
            }
            append(face.points,[&](int i){return pixels[i].pixel;});
            if(face.mirror&&!reflected.isEmpty()&&
               std::any_of(face.points.cbegin(),face.points.cend(),[&](int i){return displayedPosition(display->points[i]).y!=0;}))
                append(face.points,[&](int i){return reflected[i].pixel;});
        };
        if(ids.size()>=display->faces.size()/4){
            for(const auto& face:display->faces)if(ids.contains(face.id))projectFace(face);
            return;
        }
        QVarLengthArray<qsizetype,16> ordered;
        ordered.reserve(ids.size());
        for(auto id:ids){
            const auto at=display->faceIndices.constFind(id);
            if(at!=display->faceIndices.cend())ordered.append(*at);
        }
        std::sort(ordered.begin(),ordered.end());
        for(auto at:ordered)projectFace(display->faces[at]);
    }
    template<class Polygons>
    static void paintSelectedFaces(QPainter& painter,Polygons polygons){
        QPainterPath outline;
        painter.setPen(Qt::NoPen);
        painter.setBrush(controlFaceSelectionFill);
        polygons([&](const QPolygonF& polygon){
            painter.drawPolygon(polygon);
            outline.addPolygon(polygon);
            outline.closeSubpath();
        });
        painter.strokePath(outline,controlSelectionPen(controlSelectionKeyline,controlFaceSelectionWidth+1.8));
        painter.strokePath(outline,controlSelectionPen(controlSelectionInk,controlFaceSelectionWidth));
    }
    template<class Polygons>
    static void paintFaceSelectionMask(QPainter& painter,const QRectF& bounds,qreal dpr,Polygons polygons){
        const QSize size(qCeil(bounds.width()*dpr),qCeil(bounds.height()*dpr));
        QImage border(size,QImage::Format_Grayscale8),ink(size,QImage::Format_Grayscale8);
        if(border.isNull()||ink.isNull()){
            paintSelectedFaces(painter,polygons);
            return;
        }
        border.fill(0);
        ink.fill(0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(controlFaceSelectionFill);
        polygons([&](const QPolygonF& polygon){
            painter.drawPolygon(polygon);
            auto a=(polygon.back()-bounds.topLeft())*dpr;
            for(const auto& vertex:polygon){
                const auto b=(vertex-bounds.topLeft())*dpr;
                shellStroke(border,a,b,(controlFaceSelectionWidth+1.8)*dpr/2,&ink,controlFaceSelectionWidth*dpr/2);
                a=b;
            }
        });
        painter.drawImage(bounds.topLeft(),selectionStrokeImage(border,ink,dpr));
    }
    void drawLiveSelectedFaces(QPainter& painter,const QSet<fs::EntityId>& ids,QRect viewport,qreal dpr)const{
        painter.setPen(Qt::NoPen);
        painter.setBrush(controlFaceSelectionFill);
        QVector<QLineF> lines;
        lines.reserve(ids.size()*4);
        const QRectF clip(viewport);
        QRectF extent;
        const auto before=[](QPointF a,QPointF b){return a.x()==b.x()?a.y()<b.y():a.x()<b.x();};
        visitSelectedFacePolygons(ids,[&](const QPolygonF& polygon){
            painter.drawPolygon(polygon);
            extent|=polygon.boundingRect().adjusted(-3,-3,3,3);
            auto previous=polygon.back();
            for(const auto point:polygon){
                if(point!=previous)lines.append(before(previous,point)?QLineF(previous,point):QLineF(point,previous));
                previous=point;
            }
        },&clip,true);
        // Adjacent selected faces share their outline. Paint every segment,
        // but stroke each shared edge once at the current projected position.
        std::sort(lines.begin(),lines.end(),[&](const QLineF& a,const QLineF& b){
            return a.p1()==b.p1()?before(a.p2(),b.p2()):before(a.p1(),b.p1());
        });
        lines.erase(std::unique(lines.begin(),lines.end()),lines.end());
        if(lines.isEmpty())return;
        const auto area=extent.intersected(clip);
        const QRect pixels=QRectF(area.topLeft()*dpr,area.size()*dpr).toAlignedRect();
        if(qint64(pixels.width())*pixels.height()<=16'000'000){
            QImage border(pixels.size(),QImage::Format_Grayscale8),ink(pixels.size(),QImage::Format_Grayscale8);
            if(!border.isNull()&&!ink.isNull()){
                border.fill(0);
                ink.fill(0);
                const QPointF origin=pixels.topLeft();
                for(const auto& line:lines)
                    shellStroke(border,line.p1()*dpr-origin,line.p2()*dpr-origin,
                                (controlFaceSelectionWidth+1.8)*dpr/2,&ink,controlFaceSelectionWidth*dpr/2);
                painter.drawImage(origin/dpr,selectionStrokeImage(border,ink,dpr));
                return;
            }
        }
        painter.setPen(controlSelectionPen(controlSelectionKeyline,controlFaceSelectionWidth+1.8));
        painter.drawLines(lines);
        painter.setPen(controlSelectionPen(controlSelectionInk,controlFaceSelectionWidth));
        painter.drawLines(lines);
    }
    void drawSelectedFaces(QPainter& painter,const QSet<fs::EntityId>& ids,bool final,bool stroking,
                           QRect viewport,qreal dpr)const{
        const auto paintDirect=[&](const auto& selection){
            const QRectF clip(viewport);
            paintSelectedFaces(painter,[&](auto emitPolygon){visitSelectedFacePolygons(selection,emitPolygon,final?nullptr:&clip);});
        };
        if(!final&&stroking){
            if(strokeAdditive&&entityKind==HullEntity::Face&&!entities.isEmpty()&&!strokeFaceParts.isEmpty()){
                // The existing selection already has its own cached ink.
                // Only the additional faces belong to this gesture's raster.
                drawSelectedFaces(painter,entities,false,false,viewport,dpr);
                const auto added=ids-entities;
                if(!added.isEmpty()&&!drawStrokeFaces(painter,added,viewport.size(),dpr))paintDirect(added);
                return;
            }
            if(drawStrokeFaces(painter,ids,viewport.size(),dpr))return;
        }
        const bool live=stroking||gesture==Gesture::Move||gesture==Gesture::Rotate||
                        cameraMotion.active||!pendingPointPositions.isEmpty();
        if(!final&&live&&!stroking&&ids.size()>=32){
            drawLiveSelectedFaces(painter,ids,viewport,dpr);
            return;
        }
        if(final||live){
            paintDirect(ids);
            return;
        }

        // Store the projected overlay at one camera origin. A pan only changes
        // its translation, and exposed tiles reuse the same projected polygons.
        auto& cache=selectedFaceTiles;
        if(cache.display.lock()!=display||cache.camera!=cameraRevision||cache.dpr!=dpr||tiledFaceSelection!=ids){
            QVector<FacePatch> patches;
            patches.reserve(ids.size());
            visitSelectedFacePolygons(ids,[&](QPolygonF polygon){
                const auto bounds=polygon.boundingRect().adjusted(-3,-3,3,3);
                patches.append({std::move(polygon),bounds});
            });
            cache={display,cameraRevision,dpr,offset,std::move(patches),{}};
            tiledFaceSelection=ids;
        }
        drawPanTiles(painter,viewport,dpr,cache,[&](QPainter& target,const QRectF& bounds){
            paintFaceSelectionMask(target,bounds,dpr,[&](auto emitPolygon){
                for(const auto& patch:std::as_const(cache.patches))
                    if(bounds.intersects(patch.bounds))emitPolygon(patch.polygon);
            });
        });
    }
    template<class Visitor>
    void visitSelectedNormalStrokes(Visitor add)const{
        QSet<fs::EntityId> symmetric;
        if(snapshot->bothSides&&projection!=HullProjection::Profile)
            for(const auto& face:snapshot->faces)
                if(snapshot->layer(face.layer)->symmetric)symmetric.insert(face.id);
        const double length=display->mesh.extent*.025;
        for(const auto& normal:snapshot->surfaceNormals){
            if(!entities.contains(normal.face))continue;
            const auto center=normal.position,n=normal.direction;
            const fs::Vec3 tip{center.x+n.x*length,center.y+n.y*length,center.z+n.z*length};
            auto spans=controlSegments(center,tip);
            if(symmetric.contains(normal.face))spans.append({mirrored(center),mirrored(tip)});
            for(const auto& span:spans){
                const QLineF line(projectPoint(span[0]).pixel,projectPoint(span[1]).pixel);
                add(line);
                const double size=line.length();
                if(size>4){
                    const auto u=(line.p2()-line.p1())/size;
                    const QPointF v(-u.y(),u.x());
                    add(QLineF(line.p2(),line.p2()-u*5+v*2));
                    add(QLineF(line.p2(),line.p2()-u*5-v*2));
                }
            }
        }
    }
    void drawSelectedNormals(QPainter& painter,QRect viewport,qreal dpr,bool final)const{
        const QPen pen(sourceColor(snapshot->normalColor),1);
        if(final||entities.size()<tiledFaceThreshold||cameraMotion.active||gesture==Gesture::Rotate){
            const QRectF clip=QRectF(viewport).adjusted(-2,-2,2,2);
            QVector<QLineF> strokes;
            visitSelectedNormalStrokes([&](const QLineF& line){
                if(QRectF(line.p1(),line.p2()).normalized().adjusted(-1,-1,1,1).intersects(clip))
                    strokes.append(line);
            });
            painter.save();
            painter.setPen(pen);
            painter.drawLines(strokes);
            painter.restore();
            return;
        }
        // Normals here belong to the published surface. Dragging its control
        // points does not change this layer until the new surface is published.
        auto& cache=normalTiles;
        if(cache.display.lock()!=display||normalTileSnapshot.lock()!=snapshot||cache.camera!=cameraRevision||
           cache.dpr!=dpr||tiledNormalSelection!=entities){
            QVector<LineStroke> strokes;
            visitSelectedNormalStrokes([&](const QLineF& line){
                strokes.append({line,QRectF(line.p1(),line.p2()).normalized().adjusted(-1,-1,1,1)});
            });
            cache={display,cameraRevision,dpr,offset,std::move(strokes),{}};
            normalTileSnapshot=snapshot;
            tiledNormalSelection=entities;
        }
        drawLineTiles(painter,viewport,dpr,cache,pen);
    }
    bool legendVisible=true;
    mutable QRect legendBounds;
    mutable std::array<QRect,2> edgeLegendRects;
    std::array<EdgeLegendButton*,2> edgeLegendButtons{};
    void placeEdgeLegendButtons(){
        for(size_t i=0;i<edgeLegendButtons.size();++i){
            auto* button=edgeLegendButtons[i];
            if(!button)continue;
            const auto& box=edgeLegendRects[i];
            if(!box.isEmpty()&&button->geometry()!=box)button->setGeometry(box);
            button->setVisible(!box.isEmpty());
        }
    }
    mutable int legendTextHeight=0;
    QRect inspectionCornerButton;
    QRect selectionCornerButton;
    QRect cornerControls()const{return inspectionCornerButton.united(selectionCornerButton);}
    Qt::Corner inspectionCorner=Qt::BottomLeftCorner;
    void paintInspection(QPainter& painter,QRect viewport,qreal dpr,bool final)const{
        const bool liveMove=gesture==Gesture::Move && moved;
        // Rotating the view or moving control points changes the projected
        // mesh. Resolve visibility in the same independent tiles in both cases.
        const bool live=liveMove||gesture==Gesture::Rotate||!pendingPointPositions.isEmpty();
        if(!final&&live&&drawLiveFaceRaster(painter,viewport,dpr)){
            legendBounds=drawInspection(painter,viewport,false);
            return;
        }
        if(final||live){
            const QRectF clip(viewport);
            const auto key=dragRasterKey(cameraRevision,viewport.size(),dpr,painter.deviceTransform().map(QPointF{}));
            drawFaceRaster(painter,-key.phase/dpr,key.pixels,dpr,projectFacePatches(final,&clip));
        }else drawFaceTiles(painter,viewport,dpr);
        const auto bounds=drawInspection(painter,viewport,final);
        if(!final)legendBounds=bounds;
    }
    QRect drawInspection(QPainter& painter,QRect viewport,bool final)const{
        if(!legendVisible)return {};
        QVector<LegendKey> items{{uiText("已有控制面"),faceFill()}};
        if(!emptyControlCells(*display).isEmpty())items.append({uiText("无控制面"),Qt::white});
        return drawLegend(painter,viewport,final,items);
    }
    struct LegendKey {
        QString text;
        QColor color;
        qreal lineWidth=0;
        Qt::PenStyle style=Qt::SolidLine;
        QGradientStops ramp;
        int edgeType=-1;
        QVector<QColor> swatches;
    };
    static QColor legendBackground(const fs::presentation::HullReviewPalette* palette){
        return palette?QColor::fromRgb(palette->legendBackground):QColor(255,255,255,235);
    }
    static QColor legendText(const fs::presentation::HullReviewPalette* palette){
        return palette?QColor::fromRgb(palette->legendText):QColor(0x283845);
    }
    QRect drawLegend(QPainter& painter,QRect viewport,bool final,const QVector<LegendKey>& items,
                     bool compact=false,const fs::presentation::HullReviewPalette* palette=nullptr,
                     bool layoutEdgeButtons=false)const{
        if(items.isEmpty())return {};
        painter.save();painter.setClipRect(viewport,Qt::IntersectClip);
        painter.setRenderHint(QPainter::Antialiasing);
        if(!final)painter.setFont(QApplication::font("QMenu"));
        const auto fm=painter.fontMetrics();const int row=fm.height()+6;
        if(!final)legendTextHeight=fm.height();
        constexpr int gap=4;
        struct Label {int k;int width;QString text;};
        QVector<Label> labels;
        QRect bounds;
        for(int k=0;k<items.size();++k)
            labels.append({k,fm.horizontalAdvance(items[k].text)+53,items[k].text});
        const auto paintLabel=[&](const Label& label,QRect box,bool wrapped=false){
            const auto& item=items[label.k];
            painter.fillRect(box,legendBackground(palette));
            const QPoint center(box.x()+3,box.y()+box.height()/2);
            if(item.lineWidth==0){
                painter.setPen(faceStroke());
                const QRect swatch(center-QPoint(0,5),QSize(37,10));
                if(!item.swatches.isEmpty()){
                    const int count=int(item.swatches.size());
                    for(int i=0;i<count;++i){
                        const int start=swatch.width()*i/count,end=swatch.width()*(i+1)/count;
                        painter.fillRect(QRect(swatch.x()+start,swatch.y(),end-start,swatch.height()),item.swatches[i]);
                    }
                    painter.setBrush(Qt::NoBrush);
                }else if(item.ramp.isEmpty())painter.setBrush(item.color);
                else{
                    QLinearGradient gradient(center,center+QPoint(37,0));
                    gradient.setStops(item.ramp);
                    painter.setBrush(gradient);
                }
                painter.drawRect(swatch);
            }else{
                painter.setPen(QPen(item.color,item.lineWidth,item.style,Qt::FlatCap,Qt::RoundJoin));
                painter.drawLine(center,center+QPoint(40,0));
            }
            painter.setPen(legendText(palette));
            painter.drawText(box.adjusted(47,0,-(wrapped?6:0),0),Qt::AlignVCenter|Qt::AlignLeft|
                (wrapped?Qt::TextWrapAnywhere:0),label.text);
        };
        const auto button=inspectionCornerButton;
        if(!final&&!button.isEmpty()){
            const bool growLeft=inspectionCorner==Qt::TopRightCorner||inspectionCorner==Qt::BottomRightCorner;
            const bool bottom=inspectionCorner==Qt::BottomLeftCorner||inspectionCorner==Qt::BottomRightCorner;
            const int left=viewport.left()+6,right=viewport.right()+1-6;
            // Horizontal order starts at the button. Overflow wraps inward,
            // into a row clear of the button on the same side of the view.
            const int edge=growLeft?button.left()-gap:button.right()+1+gap;
            const int available=growLeft?edge-left:right-edge;
            const bool compactRows=compact&&std::all_of(labels.cbegin(),labels.cend(),
                [available](const Label& label){return label.width<=available;});
            int cursor=edge;
            int anchor=button.y()+(button.height()-row)/2+(bottom?row:0);
            int extent=row;
            bool besideButton=true,hasLabel=false;
            for(const auto& label:labels){
                if((growLeft?cursor-label.width<left:cursor+label.width>right)&&(besideButton||hasLabel)){
                    anchor+=bottom?-extent-gap:extent+gap;
                    if(besideButton&&!compactRows){
                        const auto controls=cornerControls();
                        anchor=bottom?std::min(anchor,controls.top()-gap):std::max(anchor,controls.bottom()+1+gap);
                    }
                    cursor=compactRows?edge:(growLeft?right:left);
                    extent=row;besideButton=false;hasLabel=false;
                }
                const int width=std::min(label.width,right-left);
                if(width<=53)break;
                const bool wrapped=width<label.width;
                const int height=wrapped?fm.boundingRect(QRect(0,0,width-53,0),Qt::TextWrapAnywhere,label.text).height()+6:row;
                const QRect box(growLeft?cursor-width:cursor,bottom?anchor-height:anchor,width,height);
                paintLabel(label,box,wrapped);
                const int edgeType=items[label.k].edgeType;
                if(layoutEdgeButtons&&edgeType>=0)edgeLegendRects[edgeType]=box.intersected(viewport);
                bounds=bounds.united(box);
                extent=std::max(extent,height);
                cursor+=growLeft?-(width+gap):width+gap;
                hasLabel=true;
            }
        }else{
            // Exported views keep their bottom-left legend and omit the mode control.
            QVector<QPoint> positions;int x=7,y=0;
            for(const auto& label:labels){
                if(x>7&&x+label.width>viewport.width()-4){x=7;y+=row;}
                positions.append(QPoint(x,y));x+=label.width+gap;
            }
            const int top=viewport.height()-y-row-4;
            for(int i=0;i<labels.size();++i){
                const QRect box(positions[i]+QPoint(0,top),QSize(labels[i].width,row));
                paintLabel(labels[i],box);
                bounds=bounds.united(box);
            }
        }
        painter.restore();
        return bounds.intersected(viewport);
    }
    void drawShadeLegend(QPainter& painter,QRect viewport,bool final)const{
        shadeLegendEvidence={};
        if(!legendVisible||!display||!display->hasShadedSurface||!fillVisible||
           inspection!=Inspection::Off||faceOrientationPreview)return;
        if(shadeMode!=HullShade::Flat&&!display->analysis)return;
        QVector<LegendKey> items;
        const auto add=[&](QString text,QColor color){
            items.append({text,color});
            shadeLegendEvidence.append(QJsonObject{{"text",text},{"color",color.name()}});
        };
        const auto addCurvature=[&](ShadeClass kind,QString text,int sign){
            if(!(display->gaussianClasses&shadeBit(kind)))return;
            add(text,gaussianColor(sign,-1,1));
            auto& ramp=items.last().ramp;
            for(int i=0;i<=12;++i)ramp.append({i/12.,gaussianColor(sign*i/12.,-1,1)});
        };
        switch(shadeMode){
        case HullShade::Flat: {
            if(final)return;
            const auto addFill=[&](QString text,const QVector<QColor>& colors){
                if(colors.isEmpty())return;
                items.append({text,colors.front()});
                items.last().swatches=colors;
                QJsonArray swatches;
                for(auto color:colors)swatches.append(color.name());
                shadeLegendEvidence.append(QJsonObject{{"text",text},{"color",colors.front().name()},{"colors",swatches}});
            };
            addFill(uiText("水下部分"),display->underwaterFillColors);
            addFill(uiText("非水下部分"),display->layerFillColors);
            break;
        }
        case HullShade::Gaussian:
            addCurvature(ShadeClass::Positive,uiText("正曲率"),1);
            if(display->gaussianClasses&shadeBit(ShadeClass::NearZero))
                add(uiText("曲率接近零"),gaussianColor(0,-1,1));
            addCurvature(ShadeClass::Negative,uiText("负曲率"),-1);
            if(display->gaussianClasses&shadeBit(ShadeClass::Unknown))
                add(uiText("无法评估"),developableDisplayColor(ShadeClass::Unknown));
            break;
        case HullShade::Developable: {
            const auto category=[&](ShadeClass kind,QString text){
                if(display->developableClasses&shadeBit(kind))add(text,developableDisplayColor(kind));
            };
            const auto limit=QString::number(developabilityCurvatureLimit);
            category(ShadeClass::NearZero,QStringLiteral("|K| < %1 m⁻²").arg(limit));
            category(ShadeClass::Nonzero,QStringLiteral("|K| ≥ %1 m⁻²").arg(limit));
            category(ShadeClass::Unknown,uiText("无法评估"));
            break;
        }
        case HullShade::Zebra: {
            // Reflection bands may trade places as the camera moves. Their
            // two-color palette belongs to the mode for any nonempty hull.
            const auto colors=style();
            add(uiText("斑马纹底色"),colors.zebraLight);
            add(uiText("斑马纹条带"),colors.zebra);
            break;
        }}
        const auto bounds=drawLegend(painter,viewport,final,items);
        if(!final)legendBounds=bounds;
    }
    void drawWireLegend(QPainter& painter,QRect viewport,bool final,bool layoutEdgeButtons=false)const{
        if(!legendVisible||!styledWireframe()||!display||!snapshot)return;
        const auto* palette=reviewPalette(final);
        QVector<LegendKey> items;
        if(controlNetVisible){
            const auto styles=wireEdgeStyles(palette);
            for(size_t i=0;i<styles.size();++i)if(display->edgeStyles[i]){
                const auto& style=styles[i];
                items.append({uiText(style.label),style.pen.color(),style.pen.widthF(),style.pen.style(),{},int(i)});
            }
        }
        const bool live=!final&&bool(previewSections);
        const auto& sections=live?*previewSections:snapshot->sections;
        if(std::any_of(sections.cbegin(),sections.cend(),[&](const fs::Section& section){
            if(!showsSection(section.kind,sectionCombVisible(section,live)))return false;
            return std::any_of(section.paths.cbegin(),section.paths.cend(),[&](const auto& path){
                if(path.size()<2)return false;
                const auto [original,mirror]=fs::presentation::sectionSides(*snapshot,sectionProjectionKind(),section.kind,path);
                return original||mirror;
            });
        }))items.append({uiText("剖线"),wireSectionColor({},palette),1.});
        for(const bool flow:{false,true}){
            const auto visible=[&](const DisplayCurve& curve){
                return !curve.marker&&curve.flow==flow&&!curve.cubics.isEmpty()&&curveVisible(curve);
            };
            if(std::any_of(display->curves.cbegin(),display->curves.cend(),visible)){
                const auto& appearance=flow?fs::presentation::hullFlowline:fs::presentation::hullControlCurve;
                items.append({uiText(appearance.label),styledCurveColor(flow,palette),flow?1.6:1.8,flow?Qt::DashLine:Qt::SolidLine});
            }
        }
        const auto bounds=drawLegend(painter,viewport,final,items,true,palette,layoutEdgeButtons);
        if(!final)legendBounds=bounds;
    }
    bool curveVisible(const DisplayCurve& c)const{return snapshot&&c.visible&&(c.marker?snapshot->showMarkers:c.flow?snapshot->showFlowlines:snapshot->showControlCurves);}
    void drawInspectionCurves(QPainter& painter,bool final)const{
        const auto* palette=reviewPalette(final);
        const bool stroking=!final&&gesture==Gesture::Stroke&&moved;
        const auto& picked=stroking?boxPreview:entities;
        const auto pickedKind=stroking?kind:entityKind;
        if(!isCurveSelection(kind)&&(!isCurveSelection(pickedKind)||picked.isEmpty()))return;
        prepareCurvePaths(final);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing,true);
        painter.setTransform(curvePathTransform,true);
        painter.setBrush(Qt::NoBrush);
        for(qsizetype i=0;i<display->curves.size();++i){
            const auto& curve=display->curves[i];
            const auto curveKind=curve.flow?HullEntity::Flowline:HullEntity::Curve;
            const bool selected=pickedKind==curveKind&&picked.contains(curve.id);
            if(curve.marker||(kind!=curveKind&&!selected)||!curveVisible(curve))continue;
            const auto color=palette?pointSelectionColor(palette):QColor(160,67,34);
            QPen pen(selected?color:styledCurveColor(curve.flow,palette),
                     selected?2.:1.8,curve.flow?Qt::DashLine:Qt::SolidLine);
            pen.setCosmetic(true);
            painter.setPen(pen);
            painter.drawPath(curvePaths[i].path);
        }
        painter.restore();
    }
    void reuseCurvePaths(quint64 previousRevision){
        if(curvePathRevision!=previousRevision||projection==HullProjection::Perspective)return;
        const double ratio=scale/curvePathScale;
        const auto translation=offset-curvePathOffset*ratio;
        curvePathTransform=QTransform(ratio,0,0,ratio,translation.x(),translation.y());
        curvePathRevision=cameraRevision;
    }
    void prepareCurvePaths(bool original=false)const{
        // Export keeps the original per-control-point projection and arithmetic.
        if(original&&!curvePathTransform.isIdentity())curvePathRevision=~quint64(0);
        if(curvePathRevision==cameraRevision)return;
        curvePaths.clear();
        curvePathTransform.reset();curvePathOffset=offset;curvePathScale=scale;
        if(display)for(const auto& c:display->curves){
            auto path=fs::presentation::projectCubics(c.cubics,[this](fs::Vec3 p){return projectPoint(p).pixel;},projection==HullProjection::Perspective);
            if(snapshot->bothSides&&projection!=HullProjection::Profile)path.addPath(fs::presentation::projectCubics(c.cubics,[this](fs::Vec3 p){p.y=-p.y;return projectPoint(p).pixel;},projection==HullProjection::Perspective));
            curvePaths.append({path,{}});
        }
        curvePathRevision=cameraRevision;++curvePathBuilds;
    }

    mutable double basisYaw=std::numeric_limits<double>::quiet_NaN(),basisPitch=0;
    mutable fs::Vec3 perspectiveRight,perspectiveUp,perspectiveDepth;
    void basis(fs::Vec3& right,fs::Vec3& up,fs::Vec3& depth) const {
        switch (projection) {
        case HullProjection::Profile: right={1,0,0};up={0,0,1};depth={0,1,0};break;
        case HullProjection::Plan: right={1,0,0};up={0,1,0};depth={0,0,1};break;
        case HullProjection::Body: right={0,1,0};up={0,0,1};depth={1,0,0};break;
        case HullProjection::Perspective:
            if(basisYaw!=yaw||basisPitch!=pitch){basisYaw=yaw;basisPitch=pitch;
                const auto cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
                perspectiveRight={cy,sy,0};perspectiveUp={-sy*sp,cy*sp,cp};perspectiveDepth={sy*cp,-cy*cp,sp};}
            right=perspectiveRight;up=perspectiveUp;depth=perspectiveDepth;
            break;
        }
    }
    bool transformCenter(fs::Vec3 &p,int minimum=1,bool original=false)const{
        if(!equipmentIds.isEmpty())return equipmentCenter(p);
        const auto& selection=transformPoints();
        p={};if(selection.isEmpty()||selection.intersects(undoingPlacements))return false;
        qsizetype count=0;
        for(auto id:selection){auto i=display->pointIndices.constFind(id);if(i==display->pointIndices.cend())return false;
            const auto &q=display->points[*i];if(q.locked||!q.batchMovable)continue;
            const auto current=displayedPosition(q,original);
            p.x+=current.x;p.y+=current.y;p.z+=current.z;++count;}
        if(count<minimum)return false;
        p={p.x/count,p.y/count,p.z/count};return true;
    }
    bool transformPivot(HullTransform tool,fs::Vec3& p,bool original=false)const{
        if(hasPanel()&&tool!=HullTransform::Move)return false;
        const int minimum=tool==HullTransform::Rotate||tool==HullTransform::Scale?2:1;
        if(!transformCenter(p,minimum,original))return false;
        if(tool==HullTransform::RotateMidship)p={fs::presentation::splitLocation(*snapshot),0,0};
        return true;
    }
    bool handleCenter(fs::Vec3& p)const{
        return transformPivot(transformTool,p);
    }
    struct Handle { QPointF start,neck,tip,label,side; };
    bool axisHandle(int a,fs::Vec3 base,Handle &h,double start=12.)const{
        if(hasPanel()&&!allowsStationAxis(HullTransform::Move,a))return false;
        auto dir=axisVector(a,base);const double n=std::hypot(dir.x(),dir.y());if(n<scale*.01)return false;
        dir/=n;const auto o=projectPoint(handlePosition(base)).pixel;
        h={o+dir*start,o+dir*46,o+dir*59,o+dir*72,QPointF(-dir.y(),dir.x())};return true;
    }
    using RotationRing=ViewRotationRing;
    bool rotationRing(int a,fs::Vec3 base,RotationRing& ring)const{
        auto u=axisVector(a%3+1,base),v=axisVector((a+1)%3+1,base);
        const auto uu=QPointF::dotProduct(u,u),vv=QPointF::dotProduct(v,v),uv=QPointF::dotProduct(u,v);
        const double major=std::sqrt((uu+vv+std::hypot(uu-vv,2.*uv))*.5);
        // An edge-on ring has no stable angle to drag.
        if(major<=0||std::abs(u.x()*v.y()-u.y()*v.x())<.075*major*major)return false;
        ring={projectPoint(handlePosition(base)).pixel,u*(57./major),v*(57./major)};
        return true;
    }
    static double handleDistance(QPointF pos,QPointF from,QPointF to){
        const auto d=to-from;const auto length=QPointF::dotProduct(d,d);
        const double t=length>0?std::clamp(QPointF::dotProduct(pos-from,d)/length,0.,1.):0.;
        return QLineF(pos,from+t*d).length();
    }
    int transformHandleAt(QPointF pos,fs::Vec3 base,HullTransform tool)const{
        const double radius=QLineF(pos,projectPoint(handlePosition(base)).pixel).length();
        if(!isRotationTransform(tool)&&std::abs(radius-14.)<=5.)return 4;
        if(radius<11)return 0;
        int hit=0;double best=1.;
        for(int a=1;a<=3;++a){
            double dist;
            if(isRotationTransform(tool)){
                RotationRing ring;if(!rotationRing(a,base,ring))continue;
                dist=QLineF(pos,ring.label(a)).length()/10.5;
                for(const auto& path:ring.paths(tool==HullTransform::RotateMidship))
                    for(qsizetype i=1;i<path.size();++i)
                        dist=std::min(dist,handleDistance(pos,path[i-1],path[i])/6.);
            }else{
                Handle h;if(!axisHandle(a,base,h,21.))continue;
                dist=std::min(handleDistance(pos,h.start,h.tip)/7.,QLineF(pos,h.label).length()/10.5);
            }
            if(dist<best){best=dist;hit=a;}
        }
        return hit;
    }
    // The ship camera supplies the perspective, but the pivot belongs to the
    // geometry in the current object view. Freeze it for the entire drag.
    fs::Vec3 objectOrbitCenter(int scope,QSize viewport)const{
        using V=fs::Vec3;
        namespace mt=fs::mount;
        V lo{},hi{};
        bool any=false;
        const auto include=[&](V p){
            if(!any){lo=hi=p;any=true;return;}
            lo={qMin(lo.x,p.x),qMin(lo.y,p.y),qMin(lo.z,p.z)};
            hi={qMax(hi.x,p.x),qMax(hi.y,p.y),qMax(hi.z,p.z)};
        };
        if(deviceDetail){include(snapshot->minimum);include(snapshot->maximum);}
        const auto& model=deviceDetail?environment:snapshot;
        if(!model)return any?mt::mul(mt::sum(lo,hi),.5):cameraCenter;
        V right,up,depth;basis(right,up,depth);
        const auto distance=cameraExtent*cameraDistanceFactor();
        const auto planes=[&](V p){
            const auto v=subtract(p,cameraCenter);
            const auto w=1-dot(v,depth)/distance;
            const auto x=offset.x()*w+scale*dot(v,right),y=offset.y()*w-scale*dot(v,up);
            return std::array<double,5>{w-1e-4,x,viewport.width()*w-x,y,viewport.height()*w-y};
        };
        const auto edge=[&](V a,V b){
            if(scope!=1){include(a);include(b);return;}
            // Clip in homogeneous coordinates so long hull lines contribute
            // their visible segment even when both endpoints are off screen.
            const auto u=planes(a),v=planes(b);
            double first=0,last=1;
            for(size_t i=0;i<u.size();++i){
                if(u[i]<0&&v[i]<0)return;
                if(u[i]<0)first=qMax(first,u[i]/(u[i]-v[i]));
                if(v[i]<0)last=qMin(last,u[i]/(u[i]-v[i]));
            }
            if(first>last)return;
            const auto d=subtract(b,a);
            include(mt::sum(a,mt::mul(d,first)));include(mt::sum(a,mt::mul(d,last)));
        };
        if(scope)for(const auto& e:model->edges){
            const auto* a=model->point(e.a);const auto* b=model->point(e.b);
            if(!a||!b)continue;
            edge(a->position,b->position);
            if(model->bothSides)edge(mirrored(a->position),mirrored(b->position));
        }
        const auto factor=1./fs::arr::metres(*model);
        if(hasInterior())for(const auto& f:inside.scene->displayFaces){
            if((deviceDetail&&f.id==editedObject)||isolated(f.id)||!inside.scene->panels.value(f.id).visible||f.vertices.isEmpty())continue;
            auto a=mt::mul(f.vertices.last(),factor);
            for(auto p:f.vertices){auto b=mt::mul(p,factor);edge(a,b);a=b;}
        }
        const auto visible=fs::arr::visibleLayers(*model,visibilityChanges);
        const auto parts=model->arrangement["parts"].toObject(),types=model->arrangement["types"].toObject();
        for(auto it=parts.begin();it!=parts.end();++it){
            const auto p=it.value().toObject();
            if((deviceDetail&&it.key()==editedObject)||isolated(p["reflectionOf"].toString(it.key()))||
               !p["visible"].toBool()||(p.contains("layer")&&!visible.contains(p["layer"].toInt())))continue;
            const auto t=types[p["type"].toString()].toObject();
            const auto world=[&](double x,double y,double z){
                return mt::mul(fs::arr::world(p,{x*t["length"].toDouble(),y*t["width"].toDouble(),z*t["height"].toDouble()}),factor);
            };
            if(t["shape"]=="mesh"){
                const auto* mesh=cachedEquipmentMesh(p,t);
                if(!mesh)continue;
                QVector<V> points;points.reserve(mesh->points.size());
                for(const auto& q:mesh->points)points.append(world(q[0],q[1],q[2]));
                for(const auto& face:mesh->faces){
                    auto last=face.last();
                    for(auto i:face){edge(points[last],points[i]);last=i;}
                }
            }else fs::arr::equipmentBoxes(t,[&](double x,double y,double z,double l,double w,double h,QColor){
                std::array<V,8> corners;
                for(int i=0;i<8;++i){
                    corners[i]=world(x+(i&1?l:0),y+(i&2?w:0),z+(i&4?h:0));
                    for(int bit:{1,2,4})if(i&bit)edge(corners[i^bit],corners[i]);
                }
            });
        }
        return any?mt::mul(mt::sum(lo,hi),.5):cameraCenter;
    }
    QRectF projectedMeshBounds() const {
        const auto& mesh=display->mesh;
        double left=std::numeric_limits<double>::max(),right=-left,top=left,bottom=-left;
        for(int corner=0;corner<8;++corner){
            const auto point=projectPoint({corner&1?mesh.maximum.x:mesh.minimum.x,
                corner&2?mesh.maximum.y:mesh.minimum.y,corner&4?mesh.maximum.z:mesh.minimum.z}).pixel;
            left=qMin(left,point.x());right=qMax(right,point.x());
            top=qMin(top,point.y());bottom=qMax(bottom,point.y());
        }
        return {QPointF(left,top),QPointF(right,bottom)};
    }
    QSizeF fitSpan(const QRectF& bounds) const {
        const double minimum=display->mesh.extent*.03;
        return {qMax(bounds.width()/scale,minimum),qMax(bounds.height()/scale,minimum)};
    }
    double fitScale(QSize viewport,QSizeF span) const {
        // Leave room for the dimension strings at both ends of the grid.
        const int horizontal=studio?std::min(160,viewport.width()/3):56;
        return qMin(qMax(1,viewport.width()-horizontal)/span.width(),
                    qMax(1,viewport.height()-(studio?112:72))/span.height());
    }
    bool drawDividerFill(QPainter& painter,QRect viewport,qreal dpr,bool forceSoftware,QRectF& painted) const {
        if(!shadedDividerDragging||fillImage.isNull()||fillResizeRevision!=cameraRevision||
           fillLightRevision!=lightRevision||fillDpr!=dpr||fillSoftware!=forceSoftware)
            return false;
        const double ratio=scale/fillScale;
        const QPointF margin(qRound(fillMargin.width()*dpr)/dpr,qRound(fillMargin.height()*dpr)/dpr);
        const QRectF target(offset-(fillOrigin+margin)*ratio,fillImage.deviceIndependentSize()*ratio);
        // Resizing leaves the camera orientation and perspective depths intact.
        // Rebuild if a zoomed or panned boat reveals pixels outside the old image.
        const auto needed=projectedMeshBounds().adjusted(-2,-2,2,2).intersected(QRectF(viewport));
        if(!needed.isEmpty()&&!target.contains(needed))return false;
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target,fillImage);
        painter.restore();
        painted=target;
        paintedHull=!display->mesh.triangles.isEmpty();
        return true;
    }
    void prepareAnimatedSections(const fs::curveEdit::Motion& motion,qreal dpr)const{
        const bool gridMasksSections=gridVisible&&snapshot->overlay.present;
        if(animatedSections.camera==cameraRevision&&animatedSections.dpr==dpr&&
           animatedSections.grid==gridMasksSections&&animatedSections.fill==fillVisible&&
           animatedSections.visible==sectionVisible)return;
        animatedSections={cameraRevision,dpr,gridMasksSections,fillVisible,sectionVisible,{},{}};
        const bool perspective=projection==HullProjection::Perspective;
        fs::Vec3 right,up,depth;basis(right,up,depth);
        const double inverseDistance=perspective?1./(cameraExtent*cameraDistanceFactor()):0.;
        const auto knot=[&](fs::Vec3 p,bool mirror){
            if(mirror)p.y=-p.y;
            const auto relative=subtract(p,cameraCenter);
            return MotionKnot{{scale*dot(relative,right),-scale*dot(relative,up)},1.-dot(relative,depth)*inverseDistance};
        };
        for(const auto& [key,tracks]:motion.tracks()){
            if(key.kind<1)continue;
            if(!sectionVisible[key.kind-1]||(sectionDotted(key.kind)&&gridMasksSections))continue;
            for(const auto& track:tracks){
                const auto sides=fs::presentation::sectionSides(*snapshot,int(projection),key.kind,track.from.path);
                if(fillVisible||(track.morph&&sides!=fs::presentation::sectionSides(*snapshot,int(projection),key.kind,track.to.path))){
                    animatedSections.exact.append({key,&track});continue;
                }
                for(bool mirror:{false,true}){
                    if(mirror?!sides.second:!sides.first)continue;
                    QVector<MotionVertex> vertices;vertices.reserve(track.from.path.size());
                    for(qsizetype i=0;i<track.from.path.size();++i){
                        const auto from=knot(track.from.path[i],mirror);
                        vertices.append({from,track.morph?knot(track.to.path[i],mirror):from});
                    }
                    animatedSections.strokes.append({key,track.from.color,track.from.opacity,track.to.opacity,
                        reduceMotionStroke(vertices,.20/dpr,perspective)});
                }
            }
        }
    }
    bool sectionDotted(int kind)const{
        return (kind==1&&(projection==HullProjection::Profile||projection==HullProjection::Plan))||
            (kind==2&&(projection==HullProjection::Body||projection==HullProjection::Plan))||
            (kind==3&&(projection==HullProjection::Profile||projection==HullProjection::Body));
    }
    bool sectionCombVisible(const fs::Section& section,bool live)const{
        return !live&&snapshot->showCurvature&&section.showCurvature&&!fillVisible;
    }
    bool showsSection(int kind,bool comb=false)const{
        return sectionVisible[kind-1]&&(!sectionDotted(kind)||!gridVisible||!snapshot->overlay.present||comb);
    }
    fs::presentation::ViewOverlay viewOverlay(const QFont& font,const fs::curveEdit::Motion* motion,
                                               const fs::presentation::HullReviewPalette* palette)const{
        if(!snapshot)return {};
        const bool hydro=hydroVisible&&!fillVisible;
        const auto project=[this](auto point){return projectPoint(point).pixel;};
        const auto build=[&]{return fs::presentation::makeOverlay(*snapshot,int(projection),gridVisible,hydro,
                                                                font,project,sectionVisible,palette);};
        if(!motion)return build();
        const auto language=uiLanguage();
        if(animatedOverlay.model.lock()!=snapshot||animatedOverlay.camera!=cameraRevision||
           animatedOverlay.grid!=gridVisible||animatedOverlay.hydro!=hydro||animatedOverlay.visible!=sectionVisible||
           animatedOverlay.font!=font||animatedOverlay.language!=language)
            animatedOverlay={snapshot,cameraRevision,gridVisible,hydro,sectionVisible,font,language,build()};
        if(const auto frame=motion->referenceFrame(motion->progress())){
            const auto datum=palette?QColor::fromRgb(palette->guides.datum):QColor(Qt::blue);
            fs::presentation::updateHorizontalReferences(animatedOverlay.geometry,*snapshot,int(projection),
                                                         font,project,*frame,datum);
        }
        return animatedOverlay.geometry;
    }
    QMatrix4x4 camera(QSize size,QPointF margin={},double* depthScaleOut=nullptr) const {
        fs::Vec3 right,up,depth;
        basis(right,up,depth);
        const double extent=display?display->mesh.extent:1;
        const auto origin=display?subtract(display->mesh.center,cameraCenter):fs::Vec3{};
        const double sx=2*scale*extent/qMax(1,size.width());
        const double sy=2*scale*extent/qMax(1,size.height());
        const double tx=2*(offset.x()+margin.x())/qMax(1,size.width())-1;
        const double ty=1-2*(offset.y()+margin.y())/qMax(1,size.height());
        const double perspective=projection==HullProjection::Perspective?-extent/(cameraDistanceFactor()*cameraExtent):0;
        const fs::Vec3 w={perspective*depth.x,perspective*depth.y,perspective*depth.z};
        const double w0=projection==HullProjection::Perspective?1-dot(origin,depth)/(cameraDistanceFactor()*cameraExtent):1;
        const double x0=2*scale*dot(origin,right)/qMax(1,size.width());
        const double y0=2*scale*dot(origin,up)/qMax(1,size.height());
        const double depthExtent=qMax(cameraExtent,extent+std::abs(dot(origin,depth)));
        if(depthScaleOut)*depthScaleOut=cameraExtent/(2*depthExtent);
        const double depthScale=extent/(2*depthExtent);
        QMatrix4x4 matrix;
        matrix.setRow(0,QVector4D(sx*right.x+tx*w.x,sx*right.y+tx*w.y,sx*right.z+tx*w.z,x0+tx*w0));
        matrix.setRow(1,QVector4D(sy*up.x+ty*w.x,sy*up.y+ty*w.y,sy*up.z+ty*w.z,y0+ty*w0));
        matrix.setRow(2,QVector4D(-depth.x*depthScale,-depth.y*depthScale,-depth.z*depthScale,
                                  -dot(origin,depth)/(2*depthExtent)));
        matrix.setRow(3,QVector4D(w.x,w.y,w.z,w0));
        return matrix;
    }
    HullLighting lighting()const{
        HullLighting result;result.enabled=light.enabled;result.ambient=light.ambient/255.;result.intensity=light.intensity/255.;
        if(!display)return result;
        const auto direction=light.direction;const double norm=std::hypot(direction.x,direction.y,direction.z);
        // No direction means ambient-only illumination, not a NaN or an
        // unintended point light inside the hull.
        if(norm<1e-12){result.intensity=0;return result;}
        fs::Vec3 right,up,depth;basis(right,up,depth);const auto& mesh=display->mesh;
        const double distance=7.5*std::hypot(mesh.maximum.x-mesh.minimum.x,mesh.maximum.y-mesh.minimum.y,mesh.maximum.z-mesh.minimum.z)/mesh.extent;
        const auto center=subtract(cameraCenter,mesh.center);
        result.position={center.x/mesh.extent+distance*(direction.x*depth.x+direction.y*right.x+direction.z*up.x)/norm,
            center.y/mesh.extent+distance*(direction.x*depth.y+direction.y*right.y+direction.z*up.y)/norm,
            center.z/mesh.extent+distance*(direction.x*depth.z+direction.y*right.z+direction.z*up.z)/norm};
        return result;
    }
    HullStyle style()const{
        HullStyle result;result.mode=shadeMode;result.perspective=projection==HullProjection::Perspective;
        fs::Vec3 right,up,depth;basis(right,up,depth);result.direction=depth;result.zebra=preferred("zebracolor",Qt::black);
        if(qGray(result.zebra.rgb())>=140)result.zebraLight=QColor(30,44,49);
        if(display){const auto center=subtract(cameraCenter,display->mesh.center);const double extent=display->mesh.extent,distance=cameraDistanceFactor()*cameraExtent;
            result.eye={(center.x+distance*depth.x)/extent,(center.y+distance*depth.y)/extent,(center.z+distance*depth.z)/extent};}
        return result;
    }
    fs::Vec3 movedPosition(fs::Vec3 p,fs::EntityId id=0) const {
        const double w=precise&&id?weights.value(id,0):1.;
        if(dragTool==HullTransform::Scale){
            const auto d=subtract(p,pivot);
            return {p.x+w*axisDeltas[0]*d.x,p.y+w*axisDeltas[1]*d.y,p.z+w*axisDeltas[2]*d.z};
        }
        if(isRotationTransform(dragTool)){
            const auto d=subtract(p,pivot);
            double relative[]{d.x,d.y,d.z};
            // Apply rotations about the model axes in X, Y, Z order.
            for(int i=0;i<3;++i){
                if(axisDeltas[i]==0.)continue;
                const int u=(i+1)%3,v=(i+2)%3;
                const double a=relative[u],b=relative[v];
                relative[u]=rotationCos[i]*a-rotationSin[i]*b;
                relative[v]=rotationSin[i]*a+rotationCos[i]*b;
            }
            return {p.x+w*(relative[0]-d.x),p.y+w*(relative[1]-d.y),p.z+w*(relative[2]-d.z)};
        }
        return {p.x+w*dragDelta.x,p.y+w*dragDelta.y,p.z+w*dragDelta.z};
    }
    fs::Vec3 displayedPosition(const DisplayPoint& point,bool final=false) const {
        if(final)return point.position;
        if(!pendingPointPositions.isEmpty()){
            const auto pending=pendingPointPositions.constFind(point.id);
            if(pending!=pendingPointPositions.cend())return pending.value();
        }
        if(gesture!=Gesture::Move||!moved)return point.position;
        const bool affected=nudge.preview?(transformPoints().contains(point.id)&&!point.locked&&point.batchMovable):
            precise?weights.contains(point.id):selection.contains(point.id);
        return affected?movedPosition(point.position,point.id):point.position;
    }
    static QPointF prepareDotStamp(DotStamp& cache,const QColor& color,qreal diameter,qreal dpr,
                                   const QColor& halo={}){
        if(cache.dpr!=dpr||cache.color!=color||cache.diameter!=diameter||cache.halo!=halo){
            const int side=qCeil((diameter+2)*dpr);
            cache.image=QPixmap(side,side);
            cache.image.setDevicePixelRatio(dpr);cache.image.fill(Qt::transparent);
            QPainter stamp(&cache.image);stamp.setRenderHint(QPainter::Antialiasing);stamp.setPen(Qt::NoPen);
            const qreal half=side/(2*dpr);
            const auto center=QPointF(half,half);
            if(halo.isValid()){
                stamp.setBrush(halo);stamp.drawEllipse(center,diameter*.5+.85,diameter*.5+.85);
            }
            stamp.setBrush(color);stamp.drawEllipse(center,diameter*.5,diameter*.5);
            cache.dpr=dpr;cache.color=color;cache.diameter=diameter;cache.halo=halo;
        }
        const auto half=cache.image.deviceIndependentSize()*.5;
        return {half.width(),half.height()};
    }
    static void drawDotStamps(QPainter& painter,DotStamp& cache,const QVector<QPointF>& points,const QColor& color,qreal diameter){
        if(points.isEmpty())return;
        const auto half=prepareDotStamp(cache,color,diameter,painter.device()->devicePixelRatioF());
        for(auto point:points)painter.drawPixmap(point-half,cache.image);
    }
    int styledPointRadius()const{
        const auto* model=stationX?committedSnapshot.get():snapshot.get();
        return studio&&model&&model->overlay.present?std::clamp(model->overlay.pointSize,1,100):0;
    }
    QColor lockedPointColor(const fs::presentation::HullReviewPalette* palette)const{
        return palette?QColor::fromRgb(palette->guides.label):QColor(128,128,128);
    }
    std::array<QColor,5> controlPointColors(const fs::presentation::HullReviewPalette* palette)const{
        return palette?std::array{
            QColor::fromRgb(palette->points.regular),QColor::fromRgb(palette->points.crease),
            QColor::fromRgb(palette->points.dart),QColor::fromRgb(palette->points.corner),
            QColor::fromRgb(palette->points.leak)}:std::array{
            preferred("regularpointcolor",QColor(49,93,85)),preferred("creasepointcolor",QColor(98,77,50)),
            preferred("dartpointcolor",QColor(Qt::magenta)),preferred("cornerpointcolor",QColor(82,65,58)),
            preferred("leakpointcolor",QColor(0,255,153))};
    }
    void drawControlPointMarkers(QPainter& painter,QRect viewport,const QVector<QPointF>& projected,
                                 bool final,bool showNet)const{
        const auto* palette=reviewPalette(final);
        const QColor halo=palette?canvasColor(palette):QColor();
        const auto lockedInk=lockedPointColor(palette);
        const auto pointColors=controlPointColors(palette);
        const int radius=styledPointRadius();
        const int margin=std::max(8,radius+1);
        const QRectF clip=QRectF(viewport).adjusted(-margin,-margin,margin,margin);
        const auto pointPixel=[&](int index){
            if(!projected.isEmpty())return projected[index];
            return projectPoint(controlPosition(displayedPosition(display->points[index],final))).pixel;
        };
        painter.save();painter.setRenderHint(QPainter::Antialiasing,true);
        QVector<QPointF> points;
        QVector<QRectF> locked;
        if(showNet)points.reserve(display->points.size());
        const auto& selectedIds=gesture==Gesture::Box?boxPreview:selection;
        // The opaque selection halo covers small base markers completely. Keep
        // larger markers (and all export paths) and draw selection in its usual order.
        const bool smallMarkers=radius<=3;
        const bool moving=gesture==Gesture::Move||!pendingPointPositions.isEmpty();
        const bool orbiting=gesture==Gesture::Rotate&&inspection==Inspection::Faces;
        const bool stampNet=!final&&showNet&&(palette||((moving||orbiting)&&
                            display->points.size()>=256&&!entrance.active()));
        const auto dpr=painter.device()->devicePixelRatioF();
        painter.setPen(Qt::NoPen);
        if(showNet)for (const auto& point:display->points) {
            if(!final&&smallMarkers&&!point.locked&&selectedIds.contains(point.id))continue;
            if(!final&&undoingPlacements.contains(point.id))continue;
            const auto pixel=pointPixel(int(&point-display->points.constData()));
            if (!clip.contains(pixel)) continue;
            if(!final&&!entrance.pointVisible(pixel.x()))continue;
            if(radius>0){
                const auto type=pointMarkerKind(point.locked,point.leak,point.vertexType);
                auto base=point.locked?lockedInk:pointColors[type];
                if(!final)base=entrance.pointColor(point.id,base);
                const QRectF marker(pixel-QPointF(radius,radius),QSizeF(radius*2+1,radius*2+1));
                if(point.locked)painter.fillRect(marker,base);
                else if(stampNet&&radius<=6&&!entrance.active()){
                    auto& image=styledNetStamps[type];
                    const auto half=prepareDotStamp(image,base,radius*2+1,dpr,halo);
                    painter.drawPixmap(marker.center()-half,image.image);
                }
                else{
                    if(palette){painter.setBrush(halo);painter.drawEllipse(marker.adjusted(-.85,-.85,.85,.85));}
                    painter.setBrush(base);painter.drawEllipse(marker);
                }
                continue;
            }
            if (point.locked) locked.append(QRectF(pixel-QPointF(2.5,2.5),QSizeF(5,5)));
            else points.append(pixel);
        }
        const QColor netColor=palette?pointColors[0]:studio?QColor(49,93,85):QColor(12,75,134);
        if(stampNet){
            drawDotStamps(painter,netHaloStamp,points,palette?halo:QColor(245,249,252),5.5);
            drawDotStamps(painter,netPointStamp,points,netColor,3.2);
        }else{
            painter.setPen(QPen(QColor(245,249,252),5.5,Qt::SolidLine,Qt::RoundCap));painter.drawPoints(points);
            painter.setPen(QPen(netColor,3.2,Qt::SolidLine,Qt::RoundCap));painter.drawPoints(points);
        }
        painter.setPen(QPen(QColor(69,77,84),1));painter.setBrush(QColor(236,239,242));painter.drawRects(locked);
        QVector<QPointF> selected;
        QVector<QRectF> selectedLocked;
        selected.reserve(selectedIds.size());
        for (auto id:selectedIds) {
            if(!final&&undoingPlacements.contains(id))continue;
            const auto found=display->pointIndices.constFind(id);
            if (found==display->pointIndices.cend()) continue;
            const auto& point=display->points[found.value()];
            const auto pixel=pointPixel(found.value());
            if (!clip.contains(pixel)) continue;
            if(!final&&!entrance.pointVisible(pixel.x()))continue;
            if (point.locked) selectedLocked.append(QRectF(pixel-QPointF(4,4),QSizeF(8,8)));
            else selected.append(pixel);
        }
        const QColor selectedColor=pointSelectionColor(palette);
        if(!final&&selected.size()>=64){
            // Rasterise each opaque marker once per display scale. Keep the two
            // passes separate so overlapping points have the usual shared halo.
            drawDotStamps(painter,haloStamp,selected,Qt::white,11);
            drawDotStamps(painter,selectedStamp,selected,selectedColor,8);
        }else{
            painter.setPen(QPen(QColor(255,255,255),11,Qt::SolidLine,Qt::RoundCap));painter.drawPoints(selected);
            painter.setPen(QPen(selectedColor,8,Qt::SolidLine,Qt::RoundCap));painter.drawPoints(selected);
        }
        painter.setPen(QPen(QColor(255,255,255),2));painter.setBrush(selectedColor);
        painter.drawRects(selectedLocked);
        painter.restore();
    }
    QVector<QLineF> inspectionControlEdges(bool final)const{
        if(!final)++inspectionControlProjectionBuilds;
        QVector<Projected> pixels,reflected;
        projectInspectionPoints(final,pixels,reflected);
        QVector<QLineF> wires;
        wires.reserve(display->edges.size());
        for(const auto& edge:display->edges){
            if(splitBody()){
                const auto a=displayedPosition(display->points[edge.ia],final);
                const auto b=displayedPosition(display->points[edge.ib],final);
                for(const auto& span:controlSegments(a,b))
                    wires.append({projectPoint(span[0]).pixel,projectPoint(span[1]).pixel});
            }else{
                const QLineF line(pixels[edge.ia].pixel,pixels[edge.ib].pixel);
                wires.append(line);
                if(edge.mirror&&!reflected.isEmpty()){
                    const QLineF mirror(reflected[edge.ia].pixel,reflected[edge.ib].pixel);
                    if(mirror!=line)wires.append(mirror);
                }
            }
        }
        return wires;
    }
    void drawInspectionControlEdges(QPainter& painter,QRect viewport,qreal dpr,bool final)const{
        const auto* palette=reviewPalette(final);
        const QPen pen(palette?meshEdgeColor(palette):faceStroke(),1.3,Qt::SolidLine,Qt::RoundCap);
        if(!final&&!cameraMotion.active&&pendingPointPositions.isEmpty()&&
           (gesture==Gesture::None||gesture==Gesture::Pan||gesture==Gesture::Stroke||gesture==Gesture::Box)){
            auto& cache=inspectionControlTiles;
            if(cache.display.lock()!=display||cache.camera!=cameraRevision||cache.dpr!=dpr){
                QVector<LineStroke> strokes;
                const auto wires=inspectionControlEdges(false);
                strokes.reserve(wires.size());
                for(const auto& line:wires)
                    strokes.append({line,QRectF(line.p1(),line.p2()).normalized().adjusted(-2,-2,2,2)});
                cache={display,cameraRevision,dpr,offset,std::move(strokes),{}};
            }
            drawLineTiles(painter,viewport,dpr,cache,pen);
            return;
        }
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing,true);
        painter.setPen(pen);
        painter.drawLines(inspectionControlEdges(final));
        painter.restore();
    }
    fs::curveEdit::PointPositions curvePreviewPositions()const{
        auto points=pendingPointPositions;
        if(gesture==Gesture::Move&&moved)
            for(const auto& point:dragStarts)points.insert(point.id,movedPosition(point.position,point.id));
        return points;
    }
    QPainterPath projectEditCurve(const QVector<fs::presentation::Cubic>& world,bool symmetric=true)const{
        using namespace fs::presentation;
        const auto segments=splitBody()?splitBodyCubics(world,splitLocation(*snapshot)):world;
        const bool perspective=projection==HullProjection::Perspective;
        auto path=projectCubics(segments,[this](auto p){return projectPoint(p).pixel;},perspective);
        if(symmetric&&snapshot->bothSides&&projection!=HullProjection::Profile)
            path.addPath(projectCubics(segments,[this](auto p){return projectPoint(mirrored(p)).pixel;},perspective));
        return path;
    }
    void pruneSelection() {
        for (auto it=selection.begin();it!=selection.end();) {
            if (!display || !display->pointIndices.contains(*it)) it=selection.erase(it); else ++it;
        }
        if (!selection.contains(selected))
            selected=selection.isEmpty()?0:*std::min_element(selection.cbegin(),selection.cend());
    }
    fs::EntityId hit(QPointF at) const {
        if (!display) return 0;
        const int radius=std::max(8,styledPointRadius()+1);
        double distance=radius*radius;
        double nearestDepth=std::numeric_limits<double>::max();
        fs::EntityId best=0;
        for (const auto& point:display->points) {
            if(undoingPlacements.contains(point.id))continue;
            const auto projected=projectPoint(controlPosition(point.position));
            const auto difference=projected.pixel-at;
            const double squared=QPointF::dotProduct(difference,difference);
            if (squared<distance-0.01 || (std::abs(squared-distance)<=0.01 && projected.depth<nearestDepth)) {
                distance=squared;nearestDepth=projected.depth;best=point.id;
            }
        }
        return best;
    }

    QImage softwareImage(QSize logical,qreal dpr,QPointF margin={},std::vector<float>* depth=nullptr) const {
        const QSize physical(qMax(1,qRound(logical.width()*dpr)),qMax(1,qRound(logical.height()*dpr)));
        QImage image(physical,QImage::Format_ARGB32_Premultiplied);
        if(image.isNull())return {};
        image.fill(Qt::transparent);
        if (!display || display->mesh.triangles.isEmpty()) { image.setDevicePixelRatio(dpr);return image; }
        // A depth buffer avoids the painter's ordering errors on overlapping hull
        // surfaces. This fallback uses the same original mesh and camera as GL.
        std::vector<float> temporaryDepth;
        auto& depths=depth?*depth:temporaryDepth;
        depths.assign(size_t(physical.width())*size_t(physical.height()),std::numeric_limits<float>::infinity());
        const auto& mesh=display->mesh;
        const auto illumination=lighting();const auto appearance=style();
        const auto view=dragCamera();
        struct Fragment {size_t pixel;float depth;QRgb color;int alpha;};std::vector<Fragment> fragments;
        for(int pass=0;pass<(display->translucent?2:1);++pass)for (int index=0;index<mesh.triangles.size();++index) {const auto& triangle=mesh.triangles[index];
            const int alpha=triangle.color.alpha();if(alpha==0 || (alpha<255)!=(pass==1))continue;
            const auto p0=view.projected(triangle.vertices[0]);
            const auto p1=view.projected(triangle.vertices[1]);
            const auto p2=view.projected(triangle.vertices[2]);
            const QPointF a=(p0.pixel+margin)*dpr,b=(p1.pixel+margin)*dpr,c=(p2.pixel+margin)*dpr;
            if (std::max({a.x(),b.x(),c.x()})<0 || std::min({a.x(),b.x(),c.x()})>=physical.width() ||
                std::max({a.y(),b.y(),c.y()})<0 || std::min({a.y(),b.y(),c.y()})>=physical.height()) continue;
            const double denominator=(b.y()-c.y())*(a.x()-c.x())+(c.x()-b.x())*(a.y()-c.y());
            if (std::abs(denominator)<1e-15) continue;
            const int minX=int(qBound(0.0,std::floor(std::min({a.x(),b.x(),c.x()})),double(physical.width()-1)));
            const int maxX=int(qBound(0.0,std::ceil(std::max({a.x(),b.x(),c.x()})),double(physical.width()-1)));
            const int minY=int(qBound(0.0,std::floor(std::min({a.y(),b.y(),c.y()})),double(physical.height()-1)));
            const int maxY=int(qBound(0.0,std::ceil(std::max({a.y(),b.y(),c.y()})),double(physical.height()-1)));
            fs::Vec3 center{};for(const auto& p:triangle.vertices){center.x+=(p.x-mesh.center.x)/(3*mesh.extent);center.y+=(p.y-mesh.center.y)/(3*mesh.extent);center.z+=(p.z-mesh.center.z)/(3*mesh.extent);}
            const double light=shadeMode==HullShade::Flat?illumination.factor(triangle.normal,center):1;
            std::array<QColor,3> colors;double stripe[3]{};
            if(shadeMode!=HullShade::Flat)for(int k=0;k<3;++k){const auto& v=display->shading[index][k];
                colors[k]=shadeMode==HullShade::Gaussian?v.gaussian:v.developable;
                if(shadeMode==HullShade::Zebra){const auto p=triangle.vertices[k];fs::Vec3 direction=appearance.direction;
                    if(appearance.perspective)direction={appearance.eye.x-(p.x-mesh.center.x)/mesh.extent,appearance.eye.y-(p.y-mesh.center.y)/mesh.extent,appearance.eye.z-(p.z-mesh.center.z)/mesh.extent};
                    const double length=std::hypot(direction.x,direction.y,direction.z);stripe[k]=length>1e-12?std::clamp(std::abs(dot(direction,v.normal)/length),0.,1.):0;}
            }
            auto lit=[light](QColor color) { return qRgb(qRound(color.red()*light),
                qRound(color.green()*light),qRound(color.blue()*light)); };
            const QRgb color=lit(triangle.color),underwater=lit(triangle.useUnderwater?
                underwaterTint(triangle.color,mesh.underwaterColor,mesh.underwaterAlpha):triangle.color);
            const double z0=triangle.vertices[0].z*p0.reciprocalW;
            const double z1=triangle.vertices[1].z*p1.reciprocalW;
            const double z2=triangle.vertices[2].z*p2.reciprocalW;
            for (int y=minY;y<=maxY;++y) {
                auto* scan=reinterpret_cast<QRgb*>(image.scanLine(y));
                auto* depthRow=depths.data()+size_t(y)*size_t(physical.width());
                for (int x=minX;x<=maxX;++x) {
                    const double u=((b.y()-c.y())*(x+0.5-c.x())+(c.x()-b.x())*(y+0.5-c.y()))/denominator;
                    const double v=((c.y()-a.y())*(x+0.5-c.x())+(a.x()-c.x())*(y+0.5-c.y()))/denominator;
                    const double w=1-u-v;
                    if (u<0 || v<0 || w<0) continue;
                    if(alpha<255){
                        // Half-open shared edges prevent applying opacity twice
                        // along the diagonal of two adjacent triangles.
                        auto topLeft=[&](QPointF p,QPointF q){if(denominator<0)std::swap(p,q);auto d=q-p;return d.y()<0||(d.y()==0&&d.x()>0);};
                        if((u<=1e-12&&!topLeft(b,c))||(v<=1e-12&&!topLeft(c,a))||(w<=1e-12&&!topLeft(a,b)))continue;
                    }
                    const float z=float(u*p0.depth+v*p1.depth+w*p2.depth);
                    if (z>depthRow[x]) continue;
                    if(alpha==255)depthRow[x]=z;
                    const double height=(u*z0+v*z1+w*z2)/(u*p0.reciprocalW+v*p1.reciprocalW+w*p2.reciprocalW);
                    const bool submerged=mesh.shadeUnderwater&&height<mesh.waterlineZ;
                    QRgb rgb=submerged?underwater:color;
                    if(shadeMode!=HullShade::Flat){
                        const double reciprocal=u*p0.reciprocalW+v*p1.reciprocalW+w*p2.reciprocalW;
                        const double bary[]{u*p0.reciprocalW/reciprocal,v*p1.reciprocalW/reciprocal,w*p2.reciprocalW/reciprocal};
                        if(shadeMode==HullShade::Zebra){
                            const double value=bary[0]*stripe[0]+bary[1]*stripe[1]+bary[2]*stripe[2];
                            const bool dark=int(std::floor(value*50+.5))%2;
                            rgb=(dark?appearance.zebra:appearance.zebraLight).rgb();
                        }else{
                            double red=0,green=0,blue=0;
                            for(int k=0;k<3;++k){
                                red+=bary[k]*colors[k].red();green+=bary[k]*colors[k].green();blue+=bary[k]*colors[k].blue();
                            }
                            rgb=qRgb(qBound(0,qRound(red),255),qBound(0,qRound(green),255),qBound(0,qRound(blue),255));
                        }
                    }
                    if(alpha==255)scan[x]=rgb;
                    else fragments.push_back({size_t(y)*size_t(physical.width())+size_t(x),z,rgb,alpha});
                }
            }
        }
        // Sort actual fragments, not triangle centers: intersecting translucent
        // surfaces have a different front/back order at different pixels.
        std::stable_sort(fragments.begin(),fragments.end(),[](const auto& a,const auto& b){return a.pixel!=b.pixel?a.pixel<b.pixel:a.depth>b.depth;});
        for(const auto& f:fragments){auto& dst=reinterpret_cast<QRgb*>(image.bits())[f.pixel];const int a=f.alpha,rest=255-a;
            auto channel=[&](int src,int dest){return (src*a+dest*rest+127)/255;};
            dst=qRgba(channel(qRed(f.color),qRed(dst)),channel(qGreen(f.color),qGreen(dst)),channel(qBlue(f.color),qBlue(dst)),a+(qAlpha(dst)*rest+127)/255);
        }
        image.setDevicePixelRatio(dpr);
        return image;
    }
};

HullView::HullView(QWidget* parent) : QWidget(parent),state_(std::make_unique<State>()) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    for(int axis=1;axis<=3;++axis){
        const auto key=Qt::Key(Qt::Key_1+axis-1);
        auto* shortcut=new QShortcut(QKeySequence(QKeyCombination(Qt::ControlModifier|Qt::ShiftModifier,key)),this);
        shortcut->setContext(Qt::WidgetShortcut);
        shortcut->setAutoRepeat(false);
        shortcut->setProperty("coordinate_shortcut_axis",axis);
        shortcut->setProperty("shortcut_target","当前视图");
        connect(shortcut,&QShortcut::activated,this,[this,axis]{
            if(state_->snapshot)chooseCoordinateAxis(axis==state_->coordinateAxis?0:axis);
        });
    }
    setMouseTracking(true);
    setMinimumSize(100,80);
    bindUiText(this,"accessibleName",projectionSourceKey());
    state_->clock.start();state_->timer.setInterval(16);state_->timer.setTimerType(Qt::PreciseTimer);
    connect(&state_->timer,&QTimer::timeout,this,[this]{if(isVisible())update();else state_->timer.stop();});
    state_->passiveDragPaint.setSingleShot(true);
    state_->passiveDragPaint.setInterval(64);
    connect(&state_->passiveDragPaint,&QTimer::timeout,this,[this]{if(isVisible())update();});
    state_->mountZoomFinish.setSingleShot(true);
    state_->mountZoomFinish.setInterval(120);
    connect(&state_->mountZoomFinish,&QTimer::timeout,this,[this]{if(isVisible())update();});
    state_->nudge.pulse.setSingleShot(true);
    state_->nudge.pulse.setTimerType(Qt::PreciseTimer);
    state_->nudge.settle.setSingleShot(true);
    state_->nudge.settle.setTimerType(Qt::PreciseTimer);
    connect(&state_->nudge.pulse,&QTimer::timeout,this,&HullView::advanceNudge);
    connect(&state_->nudge.settle,&QTimer::timeout,this,&HullView::commitNudge);
    state_->interactionDriver=std::make_unique<InteractionDriver>([this]{advanceInteractionMotion();});
}
HullView::~HullView(){
    if(state_->transformEditor.panel)disconnect(qApp,nullptr,state_->transformEditor.panel,nullptr);
}

void HullView::setSnapshot(std::shared_ptr<const fs::ModelSnapshot> snapshot,
                           std::shared_ptr<const fs::ModelSnapshot> presentation,bool drawingUnchanged,const QSet<fs::EntityId>& visibilityChanges) {
    if (snapshot==state_->committedSnapshot&&!state_->stationX){setLayerVisibilityPreview(visibilityChanges);return;}
    state_->equipmentPreview={};state_->placementPanels.reset();
    state_->liveDeck.reset();
    state_->releasedCreases.reset();
    const bool sameDocument=snapshot && state_->committedSnapshot && snapshot->documentId==state_->committedSnapshot->documentId;
    const bool continuingEdit=sameDocument&&state_->handlePublicationPending;
    auto deferred=std::exchange(state_->deferredHandle,std::nullopt);
    const auto selected=deferred?state_->transformPoints():QSet<fs::EntityId>{};
    const auto resume=qScopeGuard([&]{
        if(!continuingEdit||!deferred||selected!=state_->transformPoints())return;
        state_->deferredHandle=std::move(deferred);
    });
    const bool nudgePublication=sameDocument&&state_->nudge.awaitingRevision==snapshot->revision;
    if(!nudgePublication)cancelPointNudge();
    if(state_->precise)cancelGesture();
    if(state_->previewSections||state_->compareSections)setMoveSectionPreview({});
    const bool maskChanged=state_->visibilityChanges!=visibilityChanges;
    state_->visibilityChanges=visibilityChanges;
    const bool sameUnits=snapshot && state_->committedSnapshot && snapshot->units==state_->committedSnapshot->units;
    auto& readout=state_->transformEditor.lastDrag;
    if(readout&&(!sameDocument||!sameUnits||
       (snapshot->revision!=state_->committedSnapshot->revision&&
        (state_->pendingPointPositions.isEmpty()||snapshot->revision!=readout->sourceRevision+1))))
        readout.reset();
    // The document service can replace its first frame with rebuilt geometry
    // for the same revision while the opening animation is still playing.
    const bool openingPublication=sameDocument&&sameUnits&&state_->entrance.active()&&
        snapshot->revision==state_->committedSnapshot->revision;
    if(!sameDocument){state_->cameraMotion.active=false;state_->hovered=0;state_->hoverMotion.clear();state_->emphasized.clear();state_->announcedSelection.clear();state_->interactionDriver->stop();}
    if(drawingUnchanged&&sameDocument&&sameUnits&&snapshot->sameDrawing(*state_->committedSnapshot)) {
        const bool completePreview=state_->committedSnapshot->isCachedPreview()&&!snapshot->isCachedPreview();
        const auto& previous=*state_->committedSnapshot;
        const bool waterStyleChanged=
            snapshot->underwaterShadeOverride.value_or(snapshot->shadeUnderwater)!=
                previous.underwaterShadeOverride.value_or(previous.shadeUnderwater)||
            snapshot->underwaterColorOverride.value_or(snapshot->underwaterColor)!=
                previous.underwaterColorOverride.value_or(previous.underwaterColor)||
            snapshot->underwaterColorAlpha!=previous.underwaterColorAlpha;
        state_->committedSnapshot=std::move(snapshot);
        state_->snapshot=presentation?std::move(presentation):state_->committedSnapshot;
        if(completePreview||maskChanged||waterStyleChanged){state_->rebuildDisplay();++state_->cameraRevision;}
        state_->pendingPointPositions.clear();
        refreshDisplayModeButton();
        update();return;
    }
    if(!nudgePublication)cancelGesture();
    state_->committedSnapshot=std::move(snapshot);
    state_->snapshot=presentation?std::move(presentation):state_->committedSnapshot;
    if(!sameDocument){state_->flowPlacement=false;state_->pointPlacement=false;state_->hiddenControlLayers.clear();}
    if(!sameDocument||!background()||!background()->visible)state_->backgroundMode=BackgroundMode::None;
    state_->rebuildDisplay();
    state_->pendingPointPositions.clear();
    ++state_->cameraRevision;
    if (!sameDocument) {
        state_->selected=0;state_->selection.clear();state_->entities.clear();state_->entityPoints.clear();
        state_->yaw=-30*Pi/180;state_->pitch=25*Pi/180;
        if(state_->objectCamera&&state_->snapshot&&state_->snapshot->documentId==state_->objectCamera->document){
            state_->yaw=state_->objectCamera->yaw;state_->pitch=state_->objectCamera->pitch;
        }
        fit();
    } else {
        state_->pruneSelection();
        setSelectedEntities(state_->entityKind,state_->entities);
        if (!sameUnits) fit();
    }
    state_->labels.clear();
    if(!sameDocument&&state_->snapshot){
        state_->gridVisible=state_->gridOverride.value_or(state_->snapshot->overlay.grid);
        state_->hydroVisible=state_->hydroOverride.value_or(state_->snapshot->overlay.hydro);
        if(state_->studio&&state_->display&&
           (state_->snapshot->overlay.present||!state_->display->edges.isEmpty()))restartPresentation();
    }else if(!openingPublication)finishPresentation();
    refreshDisplayModeButton();
    update();
}
void HullView::setStationSnapshot(std::shared_ptr<const fs::ModelSnapshot> model,const fs::Section* station){
    if(!model||!station){
        state_->stationX.reset();
        setSnapshot({});
        return;
    }
    const bool changedStation=state_->stationX!=station->distance||
        state_->snapshot->sections.front().index!=station->index;
    if(!changedStation&&model==state_->committedSnapshot)return;
    auto shown=std::make_shared<fs::ModelSnapshot>(*model);
    shown->sections={*station};
    shown->backgrounds.clear();
    shown->overlay={};
    shown->showControlCurves=shown->showFlowlines=shown->showCurvature=shown->showNormals=false;
    state_->stationX=station->distance;
    setSnapshot(std::move(model),std::move(shown),false,state_->visibilityChanges);
    if(changedStation)fit();
}
std::shared_ptr<const fs::ModelSnapshot> HullView::snapshot() const { return state_->committedSnapshot; }
QSet<fs::EntityId> HullView::selectedMissingFace(const QSet<fs::EntityId>& selection) const {
    if(!state_->display)return {};
    const auto& display=*state_->display;
    const auto offCenter=[](const DisplayPoint& point){return std::abs(point.position.y)>1e-4;};
    QSet<fs::EntityId> sidePoints;
    for(const auto& point:display.points)
        if(selection.contains(point.id)&&offCenter(point))sidePoints.insert(point.id);
    QSet<fs::EntityId> result;
    for(const auto& cell:emptyControlCells(display)){
        QSet<fs::EntityId> boundary;
        for(auto index:cell.points){
            const auto& point=display.points[index];
            if(!selection.contains(point.id))break;
            boundary.insert(point.id);
        }
        if(boundary.size()!=cell.points.size()||!boundary.contains(sidePoints))continue;
        if(!result.isEmpty()&&result!=boundary)return {};
        result=std::move(boundary);
    }
    return result;
}
void HullView::setFaceOrientationPreview(QSet<fs::EntityId> conflicts,QSet<fs::EntityId> flipped){
    state_->faceOrientationPreview=true;
    state_->orientationConflicts=std::move(conflicts);
    state_->orientationFlipped=std::move(flipped);
    update();
}
void HullView::setPlateDiagnosticFaces(const QString& document, quint64 revision, QVector<QVector<fs::Vec3>> faces){
    if(faces.isEmpty()&&state_->plateDiagnosticFaces.isEmpty())return;
    state_->plateDiagnosticDocument=document;
    state_->plateDiagnosticRevision=revision;
    state_->plateDiagnosticFaces=std::move(faces);
    update();
}
std::shared_ptr<const QVector<fs::Section>> HullView::moveSectionPreview()const{return state_->previewSections;}
void HullView::setMoveSectionPreview(std::shared_ptr<const QVector<fs::Section>> sections){
    if(sections&&state_->stationX){
        auto filtered=std::make_shared<QVector<fs::Section>>();
        for(const auto& section:*sections)
            if(section.kind==1&&section.index==state_->snapshot->sections.front().index)filtered->append(section);
        if(filtered->isEmpty())sections.reset();else sections=std::move(filtered);
    }
    if(!sections)setDragSectionComparison({});
    if(state_->previewSections!=sections){state_->previewSections=std::move(sections);if(state_->inspection!=State::Inspection::Faces)update();}
}
void HullView::setDragSectionComparison(DragSections pairs,DragShell shell,std::shared_ptr<const DragShellRaster> raster){
    if(raster&&raster->source==shell&&raster->complete())state_->shellPaint=std::move(raster);
    if(state_->compareSections!=pairs||state_->compareShell!=shell){
        state_->compareSections=std::move(pairs);state_->compareShell=std::move(shell);
        if(!state_->compareShell){state_->shellPaint.reset();state_->dragSectionInk={};}
        if(state_->inspection!=State::Inspection::Faces)update();
    }
}
HullView::DragRasterJob HullView::dragRasterJob(bool originalOnly)const{
    if(!isVisible()||!state_->snapshot||state_->inspection!=State::Inspection::Off)return {};
    // QWidget::grab/render can paint to a different pixel origin. Capture the
    // live window target; draw() still checks its actual device transform.
    const auto key=windowDragRasterKey(*this,state_->cameraRevision);
    if(!key.usable())return {};
    return [camera=state_->dragCamera(),key,previous=originalOnly?DragRasterLayer{}:state_->shellPaint,
            timed=measureDragPaint&&!originalOnly,originalOnly](const DragShell& shell,const DragRasterLayer& original,const std::atomic_bool* cancelled){
        return bakeDragShell(shell,camera,key,previous,timed,true,original,originalOnly,cancelled);
    };
}
bool HullView::verifyDragRaster()const{
    const auto prepared=state_->shellPaint;
    if(!prepared||prepared->source!=state_->compareShell||prepared->key.camera!=state_->cameraRevision||!prepared->complete())return false;
    const auto reference=bakeDragShell(prepared->source,state_->dragCamera(),prepared->key,{},false,false);
    return reference->context==prepared->context&&reference->current==prepared->current&&reference->original==prepared->original&&reference->edges==prepared->edges;
}
// Preserve the last displayed subdivision knots in model space. The normal
// wireframe uses straight segments between these same knots, not cubic strokes.
void HullView::retainReleasedCreases(){
    auto& s=*state_;s.releasedCreases.reset();if(!s.compareShell||s.compareShell->edges.isEmpty()||!s.display)return;
    QSet<QPair<fs::EntityId,fs::EntityId>> keys;
    for(const auto& edge:s.display->edges)if(edge.faceCount && (edge.crease||edge.faceCount==1))keys.insert({std::min(edge.a,edge.b),std::max(edge.a,edge.b)});
    auto& lines=s.releasedCreases.emplace();
    for(const auto& trace:s.compareShell->edges){if(!keys.contains({std::min(trace.a,trace.b),std::max(trace.a,trace.b)}))continue;
        const auto& knots=trace.after.points;
        for(qsizetype i=1;i<knots.size();++i){const auto a=knots[i-1],b=knots[i];
            if(s.splitBody())lines+=s.controlSegments(a,b);else {lines.append(fs::presentation::Segment{a,b});
                if(s.snapshot->bothSides&&trace.symmetric&&s.projection!=HullProjection::Profile&&(a.y!=0||b.y!=0))lines.append(fs::presentation::Segment{mirrored(a),mirrored(b)});}}
    }
}
DragShell HullView::dragShellComparison()const{return state_->compareShell;}
DragSections HullView::dragSectionComparison()const{return state_->compareSections;}
fs::Vec3 HullView::pointMoveAnchor()const{return state_->pivot;}
bool HullView::axisPointMove()const{return state_->precise;}
bool HullView::keyboardPointMove()const{return state_->nudge.preview;}
void HullView::setDeckPreview(fs::ga::InteriorPtr deck){
    state_->liveDeck=std::move(deck);
    update();
}
void HullView::setPendingPointMoves(const QVector<fs::PointMove>& moves,bool deferPaint){
    auto& readout=state_->transformEditor.lastDrag;
    const bool rejected=moves.isEmpty()&&readout&&state_->committedSnapshot&&
        readout->sourceRevision==state_->committedSnapshot->revision;
    if(rejected)readout.reset();
    if(moves.isEmpty())state_->releasedCreases.reset();
    if(moves.isEmpty()&&state_->pendingPointPositions.isEmpty()&&!rejected)return;
    state_->pendingPointPositions.clear();
    state_->pendingPointPositions.reserve(moves.size());
    for(const auto& move:moves)state_->pendingPointPositions.insert(move.id,move.position);
    if(rejected)refreshTransformEditor();
    if(deferPaint&&!moves.isEmpty()){
        // Bring the passive views up to date with the next shell publication.
        // The timer also covers a slow or unavailable curve preview.
        if(!state_->passiveDragPaint.isActive())state_->passiveDragPaint.start();
    }else{
        state_->passiveDragPaint.stop();
        update();
    }
}
void HullView::setHandlePublicationPending(bool pending){
    if(state_->handlePublicationPending==pending)return;
    state_->handlePublicationPending=pending;
    if(!pending&&state_->deferredHandle)QTimer::singleShot(0,this,&HullView::resumeDeferredHandle);
}
void HullView::setStartupAnnotations(std::shared_ptr<const fs::ModelSnapshot> snapshot,
                                     std::shared_ptr<const fs::ModelSnapshot> presentation){
    if(!state_->committedSnapshot||!snapshot->sameDrawing(*state_->committedSnapshot)||
       snapshot->revision!=state_->committedSnapshot->revision)return;
    state_->committedSnapshot=std::move(snapshot);
    state_->snapshot=std::move(presentation);
    state_->labels.clear();
    update();
}
void HullView::discardDeferredHandle(){state_->deferredHandle.reset();}
bool HullView::curveEditMotionEnabled()const{return state_->animations&&hullMotionEnabled();}
void HullView::setCurveEditMotion(std::shared_ptr<fs::curveEdit::Motion> motion){
    if(!curveEditMotionEnabled())motion.reset();
    if(state_->curveEditMotion==motion)return;
    QObject::disconnect(state_->curveEditFrameConnection);
    state_->animatedSections={};
    state_->animatedOverlay={};
    state_->curveEditMotion=std::move(motion);
    if(state_->curveEditMotion)
        state_->curveEditFrameConnection=state_->curveEditMotion->onFrame(this,[this]{if(isVisible())update();});
    update();
}
void HullView::setDisplayPreview(std::shared_ptr<const fs::ModelSnapshot> presentation) {
    if(!state_->committedSnapshot)return;
    if(!presentation)presentation=state_->committedSnapshot;
    if(state_->snapshot==presentation)return;
    if(presentation->documentId!=state_->committedSnapshot->documentId||
       presentation->revision!=state_->committedSnapshot->revision)return;
    const auto& previous=*state_->snapshot;
    if(previous.bothSides==presentation->bothSides&&previous.showNormals==presentation->showNormals&&
       previous.showMarkers==presentation->showMarkers&&previous.showCurvature==presentation->showCurvature&&
       previous.showControlCurves==presentation->showControlCurves&&previous.showFlowlines==presentation->showFlowlines&&
       previous.curvatureScale==presentation->curvatureScale){
        state_->snapshot=std::move(presentation);
        return;
    }
    const bool mirrorChanged=previous.bothSides!=presentation->bothSides;
    state_->snapshot=std::move(presentation);
    if(mirrorChanged){
        cancelGesture();
        state_->rebuildDisplay();
        ++state_->cameraRevision;
        state_->labels.clear();
    }
    finishPresentation();
}
void HullView::setProjection(HullProjection projection) {
    if (state_->projection==projection) return;
    cancelGesture();
    hideNudgeEditor();
    state_->projection=projection;
    if(state_->pointPlacement)setPointPlacement(projection!=HullProjection::Perspective);
    state_->light.enabled=projection==HullProjection::Perspective;++state_->lightRevision;
    state_->rebuildDisplay();
    state_->backgroundMode=BackgroundMode::None;
    bindUiText(this,"accessibleName",projectionSourceKey());
    fit();
}
HullProjection HullView::projection() const { return state_->projection; }
void HullView::setSelectedPoint(fs::EntityId id) {
    setSelectedPoints(id?QSet<fs::EntityId>{id}:QSet<fs::EntityId>{});
}
fs::EntityId HullView::selectedPoint() const { return state_->selected; }
void HullView::setSelectedPoints(QSet<fs::EntityId> ids) {
    if (state_->selection==ids) return;
    state_->transformEditor.lastDrag.reset();
    cancelGesture();
    if(state_->kind==HullEntity::Point)hideNudgeEditor();
    const auto previous=state_->selection;state_->selection=std::move(ids);
    state_->pruneSelection();
    emphasizeSelection(previous,state_->selection,HullEntity::Point);
    refreshTransformEditor();
    update();
}
QSet<fs::EntityId> HullView::selectedPoints() const { return state_->selection; }
void HullView::setSelectionKind(HullEntity kind) {
    hideNudgeEditor();
    state_->transformEditor.lastDrag.reset();
    state_->selectionPreference=kind;
    state_->defaultFacePick=false;
    updateInteractionHover(0);cancelGesture();state_->kind=kind;state_->entities.clear();state_->entityPoints.clear();state_->edgeSelectionLayer={};state_->selectedFaceTiles={};state_->tiledFaceSelection.clear();state_->normalTiles={};state_->tiledNormalSelection.clear();state_->emphasized.clear();update();
    refreshTransformEditor();
    refreshSelectionModeButton();
}
HullEntity HullView::selectionKind() const{return state_->kind;}
HullEntity HullView::preferredSelectionKind() const{return state_->selectionPreference;}
bool HullView::canChooseSelectionMode()const{
    return selectionModeButton_&&selectionModeButton_->isEnabled()&&state_->snapshot&&state_->gesture==State::Gesture::None&&
        !state_->precise&&(!state_->pointPlacement||state_->stationX)&&!state_->flowPlacement&&state_->backgroundMode==BackgroundMode::None;
}
bool HullView::chooseSelectionMode(HullEntity kind){
    if(!canChooseSelectionMode()||(state_->stationX&&kind!=HullEntity::Point&&kind!=HullEntity::Edge))return false;
    state_->defaultFacePick=false;
    state_->selectionPreference=kind;
    if(state_->deviceDetail&&kind!=state_->kind){
        state_->equipmentIds.clear();
        setSelectedPoints({});setSelectedEntities({});state_->viewFrame={};
        notifySelectionChanged();
    }
    if(kind==HullEntity::Flowline&&state_->fillVisible)
        selectDisplayMode("wireframe");
    else refreshDisplayModeButton();
    if(onViewSettingsChanged)onViewSettingsChanged("selection_mode");
    return true;
}
bool HullView::chooseSelectionModeByKey(int key){
    return key>=Qt::Key_1&&key<=(state_->deviceDetail?Qt::Key_4:Qt::Key_7)&&chooseSelectionMode(selectionModes[key-Qt::Key_1].kind);
}
QSet<fs::EntityId> HullView::selectedEntities() const{return state_->entities;}
void HullView::setSelectedEntities(QSet<fs::EntityId> ids) {
    setSelectedEntities(state_->kind,std::move(ids));
}
void HullView::setSelectedEntities(HullEntity kind,QSet<fs::EntityId> ids) {
    QSet<fs::EntityId> valid;state_->entityPoints.clear();
    if(!ids.isEmpty()&&state_->snapshot) {
        if(kind==HullEntity::Edge && state_->display)
            for(const auto& edge:state_->display->edges)if(ids.contains(edge.id)){valid.insert(edge.id);state_->entityPoints.insert(edge.a);state_->entityPoints.insert(edge.b);}
        if(kind==HullEntity::Face && state_->display)
            for(const auto& face:state_->display->faces)if(ids.contains(face.id)){valid.insert(face.id);for(auto i:face.points)state_->entityPoints.insert(state_->display->points[i].id);}
        if(state_->display&&(kind==HullEntity::Curve||kind==HullEntity::Flowline))
            for(const auto& curve:state_->display->curves)if(!curve.marker&&curve.flow==(kind==HullEntity::Flowline)&&state_->curveVisible(curve)&&ids.contains(curve.id))valid.insert(curve.id);
    }
    const auto previous=state_->entities;
    if(previous!=valid||(!valid.isEmpty()&&state_->entityKind!=kind)){
        state_->transformEditor.lastDrag.reset();
        if(state_->precise)cancelGesture();
        cancelPointNudge();
        hideNudgeEditor();
    }
    const auto previousKind=state_->entityKind;
    state_->entityKind=kind;
    state_->entities=std::move(valid);
    if(kind!=HullEntity::Edge||previousKind!=kind||state_->entities.size()<256)state_->edgeSelectionLayer={};
    if(kind!=HullEntity::Face||previousKind!=kind||state_->entities.isEmpty()){
        state_->selectedFaceTiles={};
        state_->tiledFaceSelection.clear();
        state_->normalTiles={};
        state_->tiledNormalSelection.clear();
    }
    emphasizeSelection(previousKind==kind?previous:QSet<fs::EntityId>{},state_->entities,kind);
    refreshTransformEditor();update();
}
void HullView::setStudioAppearance(bool enabled){
    state_->studio=enabled;
    if(enabled){
        for(const auto* key:{"projection_title_text","projection_title_text_width","projection_title_available_width","projection_title_rect"})
            state_->evidence.remove(key);
    }
    bindUiText(this,"accessibleName",projectionSourceKey());
    update();
}
void HullView::setGraphicPreferences(const QJsonObject& colors){
    state_->preferenceColors=colors;
    if(state_->display&&state_->snapshot&&state_->display->mesh.underwaterAlpha!=
       colors.value("underwatercoloralpha").toInt(state_->snapshot->underwaterColorAlpha)){
        state_->rebuildDisplay();
        ++state_->cameraRevision;
    }
    using fs::presentation::HullPalettePreview;
    state_->drawingPalette.reset();
    if(const auto* preset=fs::presentation::hullReviewPalette(static_cast<HullPalettePreview>(colors["drawing_palette"].toInt()))){
        auto& palette=state_->drawingPalette.emplace(*preset);
        const auto ink=[&](const char* key,int fallback){return colors.value(QLatin1String(key)).toInt(fallback);};
        palette.canvas=ink("viewportcolor",preset->canvas);
        palette.points={ink("regularpointcolor",preset->points.regular),ink("creasepointcolor",preset->points.crease),
            ink("dartpointcolor",preset->points.dart),ink("cornerpointcolor",preset->points.corner),
            ink("leakpointcolor",preset->points.leak),ink("selectcolor",preset->points.selected)};
        palette.lines.outline=ink("creasecolor",preset->lines.outline);
        palette.lines.edge=ink("edgecolor",preset->lines.edge);
        palette.lines.crease=ink("creaseedgecolor",preset->lines.crease);
        palette.lines.section=ink("stationcolor",preset->lines.section);
        palette.lines.controlCurve=ink("controlcurvecolor",preset->lines.controlCurve);
        palette.lines.reference=ink("markercolor",preset->lines.reference);
        palette.guides.grid=ink("gridcolor",preset->guides.grid);
        palette.guides.label=ink("gridfontcolor",preset->guides.label);
        palette.guides.hydro=ink("hydrostaticsfontcolor",preset->guides.hydro);
    }
    ++state_->lightRevision;
    state_->resizeLayer={};state_->resizeWire={};state_->viewFrame={};
    state_->entranceSections={};state_->animatedOverlay={};state_->inspectionControlTiles={};
    update();
}
void HullView::setPalettePreview(fs::presentation::HullPalettePreview preview){
    if(state_->palettePreview==preview)return;
    state_->palettePreview=preview;
    state_->resizeWire={};
    state_->resizeLayer={};
    state_->viewFrame={};
    state_->entranceSections={};
    state_->animatedOverlay={};
    state_->inspectionControlTiles={};
    update();
}
void HullView::setFillVisible(bool enabled){state_->faceTiles={};state_->inspection=State::Inspection::Off;state_->defaultFacePick=false;if(enabled&&state_->precise)cancelGesture();state_->fillVisible=enabled;if(enabled){state_->shadeMode=HullShade::Flat;++state_->lightRevision;}refreshDisplayModeButton();update();}
bool HullView::setShadeMode(HullShade mode){
    if(int(mode)<0||int(mode)>3)return false;
    if(mode!=HullShade::Flat){if(!state_->snapshot||state_->snapshot->isCachedPreview()||!state_->snapshot->surfaceTopology||!state_->display)return false;
        try{prepareAnalysis(*state_->display,*state_->snapshot);}catch(const std::exception& e){if(onEditRejected)onEditRejected(QString::fromUtf8(e.what()));return false;}}
    const bool inspecting=state_->inspection!=State::Inspection::Off;state_->inspection=State::Inspection::Off;
    state_->defaultFacePick=false;
    if(!inspecting&&state_->fillVisible&&state_->shadeMode==mode)return true;state_->fillVisible=true;state_->shadeMode=mode;++state_->lightRevision;finishPresentation();refreshDisplayModeButton();update();return true;
}
HullShade HullView::shadeMode()const{return state_->shadeMode;}
bool HullView::setFocalLength(int millimeters){
    if(millimeters!=28&&millimeters!=50&&millimeters!=90&&millimeters!=130&&millimeters!=200)return false;
    if(state_->projection!=HullProjection::Perspective)return false;
    if(state_->focalLength==millimeters)return true;
    state_->focalLength=millimeters;fit();if(onViewSettingsChanged)onViewSettingsChanged("lens");return true;
}
int HullView::focalLength()const{return state_->focalLength;}
HullLight HullView::light()const{return state_->light;}
bool HullView::setLight(const HullLight& light){
    if(!light.valid())return false;if(light==state_->light)return true;
    state_->light=light;++state_->lightRevision;update();if(onViewSettingsChanged)onViewSettingsChanged("light");return true;
}
QString HullView::displayModeKey()const{
    if(state_->inspection==State::Inspection::Faces)return "inspect_faces";
    if(!state_->fillVisible)return "wireframe";
    return state_->shadeMode==HullShade::Flat?QStringLiteral("fill"):"shade_"+QString::number(int(state_->shadeMode));
}
void HullView::restoreDisplayMode(const QString& mode){
    if(mode=="fill" || mode=="wireframe" || mode=="inspect_lines")setFillVisible(mode=="fill");
    else if(mode=="inspect_faces"){
        setFillVisible(false);
        state_->inspection=State::Inspection::Faces;
    }else for(int i=1;i<=3;++i)if(mode=="shade_"+QString::number(i)){
        setFillVisible(true);
        state_->shadeMode=HullShade(i);
    }
    refreshDisplayModeButton();
}
bool HullView::selectDisplayMode(const QString& mode){
    const auto* entry=displayModeEntry(mode);
    if(!entry||!state_->snapshot)return false;
    if(mode==displayModeKey())return true;
    if(entry->shade!=HullShade::Flat){
        if(!setShadeMode(entry->shade))return false;
    }else if(mode=="inspect_faces"){
        cancelGesture();restoreDisplayMode(mode);
        state_->defaultFacePick=true;
        refreshDisplayModeButton();
        finishPresentation();update();
    }else setFillVisible(mode=="fill");
    if(onViewSettingsChanged)onViewSettingsChanged("mode");
    return true;
}
void HullView::installDisplayModeButton(const std::function<QIcon(const QString&)>& icon){
    if(displayModeButton_)return;
    auto* button=displayModeButton_=canvasModeButton(this,"HullDisplayMode");
    auto* menu=new QMenu(button);menu->setObjectName("HullDisplayModeMenu");
    menu->setProperty("menu_role","render_mode");
    button->setMenu(menu);button->setPopupMode(QToolButton::InstantPopup);
    auto* group=new QActionGroup(menu);
    for(const auto& entry:displayModes){
        auto* item=menu->addAction(icon(QLatin1String(entry.icon)),uiText(entry.text));
        const QString key=QLatin1String(entry.key);
        item->setProperty("view_operation",key);item->setCheckable(true);group->addAction(item);
        if(entry.shade!=HullShade::Flat)item->setProperty("shade_mode",int(entry.shade));
        bindUiText(item,"text",entry.text);
        connect(item,&QAction::triggered,this,[this,key]{selectDisplayMode(key);refreshDisplayModeButton();});
    }
    connect(menu,&QMenu::aboutToShow,this,[this,menu]{
        menu->setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
        refreshDisplayModeButton();
    });
    bindUiRefresh(button,[this]{refreshDisplayModeButton();});
    refreshDisplayModeButton();
    positionDisplayModeButton();
    button->show();
}
void HullView::installSelectionModeButton(const std::function<QIcon(const QString&)>& icon){
    if(selectionModeButton_)return;
    state_->deviceDetail=property("deviceDetail").toBool();
    const auto styles=controlEdgeStyles(Qt::black,Qt::black);
    for(size_t i=0;i<styles.size();++i){
        auto* legend=state_->edgeLegendButtons[i]=new EdgeLegendButton(this);
        legend->setObjectName(i==0?"HullOrdinaryEdgeLegend":"HullCreaseEdgeLegend");
        legend->setCursor(Qt::PointingHandCursor);
        legend->setAttribute(Qt::WA_Hover);
        legend->setFocusPolicy(Qt::StrongFocus);
        bindUiText(legend,"accessibleName",styles[i].label);
        legend->hide();
        connect(legend,&QToolButton::clicked,this,[this,crease=i!=0]{
            if(!state_->styledWireframe()||state_->faceOrientationPreview||!state_->controlNetVisible||
               !state_->display)return;
            QSet<fs::EntityId> ids;
            for(const auto& edge:state_->display->edges)
                if(edge.crease==crease)ids.insert(edge.id);
            if(ids.isEmpty()||!chooseSelectionMode(HullEntity::Edge))return;
            setSelectedEntities(HullEntity::Edge,std::move(ids));
            if(onEntitySelectionChanged)onEntitySelectionChanged(HullEntity::Edge,state_->entities);
        });
    }
    auto* button=createSelectionModeButton(this,icon,false);
    positionDisplayModeButton();
    button->show();
}
QToolButton* HullView::installStationSelectionModeButton(QWidget* parent,const std::function<QIcon(const QString&)>& icon){
    return createSelectionModeButton(parent,icon,true);
}
QToolButton* HullView::createSelectionModeButton(QWidget* parent,const std::function<QIcon(const QString&)>& icon,bool station){
    auto* button=selectionModeButton_=canvasModeButton(parent,station?"StationEditorSelectionMode":"HullSelectionMode");
    auto* menu=new SelectionModeMenu(*this,button);
    menu->setObjectName("HullSelectionModeMenu");
    menu->setProperty("studio_menu_keycaps",true);
    button->setMenu(menu);
    auto* group=new QActionGroup(menu);
    int number=1;
    for(const auto& entry:selectionModes){
        if((station&&number>2)||(state_->deviceDetail&&number>4))break;
        auto* item=menu->addAction(icon(QLatin1String(entry.icon)),uiText(entry.text));
        if(station)item->setObjectName(entry.kind==HullEntity::Point?"StationEditorSelectPoint":"StationEditorSelectEdge");
        item->setCheckable(true);
        item->setProperty("viewport_selection_mode",int(entry.kind));
        item->setShortcut(QKeySequence(Qt::Key_0+number));
        item->setShortcutContext(Qt::WidgetShortcut);
        group->addAction(item);
        const auto caption=[item,source=entry.text,number=number++]{
            item->setText(uiText(source)+QLatin1Char('\t')+QString::number(number));
        };
        caption();
        bindUiRefresh(item,caption);
        connect(item,&QAction::triggered,this,[this,kind=entry.kind]{
            chooseSelectionMode(kind);
            setFocus(Qt::OtherFocusReason);
        });
    }
    connect(menu,&QMenu::aboutToShow,this,[this,menu]{
        menu->setAttribute(Qt::WA_DontShowOnScreen,
            testAttribute(Qt::WA_DontShowOnScreen)||window()->testAttribute(Qt::WA_DontShowOnScreen));
        refreshSelectionModeButton();
    });
    bindUiRefresh(button,[this]{refreshSelectionModeButton();});
    refreshSelectionModeButton();
    return button;
}
void HullView::refreshSelectionModeButton(){
    if(!selectionModeButton_)return;
    if(selectionModeButton_->parentWidget()==this)selectionModeButton_->setEnabled(bool(state_->snapshot));
    selectionModeButton_->setProperty("selection_mode",int(state_->kind));
    for(auto* item:selectionModeButton_->menu()->actions()){
        const bool active=item->property("viewport_selection_mode").toInt()==int(state_->kind);
        item->setChecked(active);
        if(active){
            selectionModeButton_->setIcon(item->icon());
            selectionModeButton_->setAccessibleName(item->text().section('\t',0,0));
        }
    }
}
void HullView::refreshDisplayModeButton(){
    const auto effective=state_->defaultFacePick?HullEntity::Face:state_->selectionPreference;
    if(effective!=state_->kind){
        updateInteractionHover(0);cancelGesture();state_->kind=effective;update();
    }
    refreshTransformEditor();
    refreshSelectionModeButton();
    if(!displayModeButton_)return;
    const auto current=displayModeKey();
    displayModeButton_->setEnabled(bool(state_->snapshot));
    for(auto* action:displayModeButton_->menu()->actions()){
        action->setEnabled(state_->snapshot&&(!action->property("shade_mode").isValid()||
            (!state_->snapshot->isCachedPreview()&&state_->snapshot->surfaceTopology)));
        const bool active=action->property("view_operation")==current;
        action->setChecked(active);
        if(active){
            displayModeButton_->setIcon(action->icon());
            const auto* entry=displayModeEntry(current);
            const auto label=uiText("模式")+QStringLiteral(" · ")+uiText(entry->text);
            displayModeButton_->setAccessibleName(label);
        }
    }
    displayModeButton_->setProperty("display_mode",current);
}
void HullView::setDisplayModeButtonCorner(Qt::Corner corner){
    if(displayModeCorner_==corner)return;
    displayModeCorner_=corner;positionDisplayModeButton();
}
void HullView::positionDisplayModeButton(){
    if(state_->deviceDetail&&selectionModeButton_){
        selectionModeButton_->move(6,6);
        state_->selectionCornerButton=selectionModeButton_->geometry();
        return;
    }
    if(!displayModeButton_)return;
    const bool right=displayModeCorner_==Qt::TopRightCorner||displayModeCorner_==Qt::BottomRightCorner;
    const bool bottom=displayModeCorner_==Qt::BottomLeftCorner||displayModeCorner_==Qt::BottomRightCorner;
    constexpr int margin=6;
    displayModeButton_->move(right?width()-displayModeButton_->width()-margin:margin,
                             bottom?height()-displayModeButton_->height()-margin:margin);
    const auto reserve=displayModeButton_->geometry();
    if(selectionModeButton_){
        constexpr int gap=4;
        selectionModeButton_->move(reserve.x(),bottom?reserve.top()-gap-selectionModeButton_->height():reserve.bottom()+1+gap);
        state_->selectionCornerButton=selectionModeButton_->geometry();
    }
    if(reserve!=state_->inspectionCornerButton||displayModeCorner_!=state_->inspectionCorner){
        state_->inspectionCornerButton=reserve;
        state_->inspectionCorner=displayModeCorner_;
        update();
    }
}
QJsonObject HullView::viewSettingsEvidence()const{
    const auto& light=state_->light;
    return {{"underwater_tint",state_->display?state_->display->mesh.underwaterAlpha:-1},
        {"focal_mm",state_->focalLength},{"camera_distance_extents",state_->cameraDistanceFactor()},
        {"light_direction",QJsonArray{light.direction.x,light.direction.y,light.direction.z}},{"ambient",light.ambient},{"intensity",light.intensity},{"lighting_enabled",light.enabled},
        {"face_projection_builds",double(state_->faceProjectionBuilds)},
        {"inspection_control_projection_builds",double(state_->inspectionControlProjectionBuilds)},
        {"fill_renders",double(state_->fillBuilds)},{"gpu",state_->usedGpu},{"camera_revision",double(state_->cameraRevision)},{"curve_path_builds",state_->curvePathBuilds},
        {"orbit_section_previews",double(state_->orbitSectionPreviews)},
        {"pan_frame_reuses",double(state_->panFrameReuses)},
        {"divider_frame_reuses",double(state_->dividerFrameReuses)},
        {"shade_mode",int(state_->shadeMode)},{"analysis_built",state_->display&&bool(state_->display->analysis)},
        {"legend_enabled",state_->legendVisible},{"legend_visible",!state_->legendBounds.isEmpty()},
        {"legend_text_height",state_->legendTextHeight},
        {"shade_legend",state_->shadeLegendEvidence},{"shade_sample_dpr",state_->fillSampleDpr}};
}
void HullView::setControlNetVisible(bool enabled){
    if(state_->controlNetVisible==enabled)return;
    state_->controlNetVisible=enabled;
    if(!enabled&&state_->precise)cancelGesture();
    state_->viewFrame={};
    refreshTransformEditor();
    update();
}
void HullView::setLayerVisibilityPreview(const QSet<fs::EntityId>& changes){
    if(changes==state_->visibilityChanges)return;
    if(state_->precise||state_->gesture==State::Gesture::Stroke)cancelGesture();state_->visibilityChanges=changes;state_->rebuildDisplay(true);
    state_->pruneSelection();setSelectedEntities(state_->entityKind,state_->entities);
    // The camera and projected reference curves did not move. Only the surface
    // fill and the label obstacles depend on the newly visible geometry.
    state_->fillImage={};state_->fillDepth={};state_->labels.clear();finishPresentation();
}
void HullView::setHiddenControlLayers(const QSet<fs::EntityId>& ids){
    if(state_->hiddenControlLayers==ids)return;if(state_->precise||state_->gesture==State::Gesture::Stroke)cancelGesture();state_->hiddenControlLayers=ids;
    state_->rebuildDisplay();
    state_->pruneSelection();++state_->cameraRevision;update();
}
void HullView::setSectionVisible(int kind,bool enabled){if(kind>=1&&kind<=4){state_->sectionVisible[kind-1]=enabled;update();}}
void HullView::highlightSections(int kind,QSet<int> indices){state_->highlightedKind=kind;state_->highlightedSections=std::move(indices);update();}
void HullView::setGridVisible(bool enabled){state_->gridOverride=enabled;finishPresentation();state_->gridVisible=enabled;state_->labels.clear();update();}
void HullView::setLegendVisible(bool visible){
    if(state_->legendVisible==visible)return;
    state_->legendVisible=visible;
    if(!visible){
        state_->legendBounds={};
        state_->edgeLegendRects={};
        state_->placeEdgeLegendButtons();
        state_->shadeLegendEvidence={};
    }
    update();
}
void HullView::setHydroVisible(bool enabled){state_->hydroOverride=enabled;finishPresentation();state_->hydroVisible=enabled;state_->labels.clear();update();}
bool HullView::gridVisible()const{return state_->gridVisible;}
bool HullView::hydroVisible()const{return state_->hydroVisible;}
void HullView::setCoordinateAxis(int axis){if(axis<0||axis>3)return;finishPresentation();state_->coordinateAxis=axis;state_->labels.clear();update();}
int HullView::coordinateAxis()const{return state_->coordinateAxis;}
void HullView::chooseCoordinateAxis(int axis){
    setCoordinateAxis(axis);
    if(onViewSettingsChanged)onViewSettingsChanged("axis");
}
void HullView::setAnimationsEnabled(bool enabled){state_->animations=enabled;if(!enabled){setCurveEditMotion({});finishPresentation();finishInteractionCamera();state_->hovered=0;state_->hoverMotion.clear();state_->emphasized.clear();state_->interactionDriver->stop();update();}}
void HullView::restartPresentation(){if(!state_->animations)return;state_->labels.clear();state_->entrance.restart();state_->timer.start();update();}
void HullView::finishPresentation(){state_->entrance.finish();state_->entranceSections.pixels={};state_->timer.stop();update();}
void HullView::freezePresentation(bool frozen){if(frozen){state_->entrance.pause(state_->clock.elapsed());state_->timer.stop();}else{state_->entrance.resume(state_->clock.elapsed());if(state_->entrance.active())state_->timer.start();update();}}
bool HullView::presentationActive()const{return state_->entrance.active();}
QJsonObject HullView::overlayEvidence()const{return state_->evidence;}
QJsonObject HullView::interactionMotionEvidence()const{
    QJsonArray hovered,selected;
    for(const auto& layer:state_->hoverMotion)hovered.append(QJsonObject{{"id",double(layer.id)},{"kind",int(layer.kind)},{"opacity",layer.alpha},{"target",layer.target}});
    for(auto id:state_->emphasized)selected.append(double(id));
    const auto& camera=state_->cameraMotion;
    return {{"hover",hovered},{"selected_ids",selected},{"selected_kind",int(state_->emphasizedKind)},
        {"selection_elapsed_ms",double(interactionTime()-state_->emphasizedAt)},{"camera_active",camera.active},
        {"camera_scale",state_->scale},{"camera_target_scale",camera.active?camera.to.scale:state_->scale},
        {"camera_yaw",state_->yaw},{"camera_pitch",state_->pitch},
        {"orbit_x",state_->orbitAnchor.value_or(state_->cameraCenter).x},
        {"orbit_y",state_->orbitAnchor.value_or(state_->cameraCenter).y},
        {"orbit_z",state_->orbitAnchor.value_or(state_->cameraCenter).z},
        {"camera_offset_x",state_->offset.x()},{"camera_offset_y",state_->offset.y()},
        {"camera_log_velocity",camera.velocity.logScale},{"camera_initial_log_velocity",camera.fromVelocity.logScale},
        {"driver_running",state_->interactionDriver->state()==QAbstractAnimation::Running},
        {"motion_enabled",state_->animations&&hullMotionEnabled()}};
}
QImage HullView::presentationImageAt(qint64 milliseconds){
    state_->frameTime=milliseconds;state_->entrance.beginFrame(milliseconds,width());
    QImage result(size(),QImage::Format_ARGB32_Premultiplied);result.fill(Qt::transparent);QPainter painter(&result);draw(painter,1,false);state_->entrance.endFrame();return result;
}
void HullView::hideEvent(QHideEvent* event){hideNudgeEditor();freezePresentation(true);finishInteractionCamera();state_->hoverMotion.clear();state_->hovered=0;state_->emphasized.clear();state_->interactionDriver->stop();QWidget::hideEvent(event);}
void HullView::showEvent(QShowEvent* event){freezePresentation(false);QWidget::showEvent(event);}
void HullView::populateBackgroundMenu(QMenu* backgroundMenu){
        backgroundMenu->setProperty("menu_role","background");
        backgroundMenu->setEnabled(bool(state_->snapshot));
        const auto* b=background();
        for(const auto& item:QList<QPair<QString,QString>>{{"import",uiText("导入")},{"origin",uiText("原点")},{"scale",uiText("设置比例")},{"frame",uiText("调整图片边框")},{"transparent_color",uiText("透明色")},{"transparent",uiText("启用透明色")},{"alpha",uiText("混合")},{"tolerance",uiText("容差")},{"visible",uiText("显示")},{"export",uiText("保存")},{"remove",uiText("清除")}}){
            auto* a=backgroundMenu->addAction(item.second);a->setProperty("background_operation",item.first);
            a->setProperty("studio_opens_dialog",QStringList{"import","alpha","tolerance","export","remove"}.contains(item.first));
            const bool manipulate=item.first=="origin"||item.first=="scale"||item.first=="frame"||item.first=="transparent_color";
            a->setEnabled(state_->editingEnabled&&(item.first=="import"||(b&&(!manipulate||b->visible)&&(item.first!="tolerance"||b->transparent))));
            if(item.first=="visible"||item.first=="transparent"){a->setCheckable(true);a->setChecked(b&&(item.first=="visible"?b->visible:b->transparent));}
            connect(a,&QAction::triggered,this,[this,operation=item.first]{
                if(operation=="origin")setBackgroundMode(BackgroundMode::Origin);
                else if(operation=="frame")setBackgroundMode(BackgroundMode::Frame);
                else if(operation=="scale")setBackgroundMode(BackgroundMode::Scale);
                else if(operation=="transparent_color")setBackgroundMode(BackgroundMode::TransparentColor);
                else if(onBackgroundAction)onBackgroundAction(operation,{});
            },a->property("studio_opens_dialog").toBool()?Qt::QueuedConnection:Qt::DirectConnection);
        }
}

void HullView::contextMenuEvent(QContextMenuEvent* event){
    if(event->reason()==QContextMenuEvent::Mouse&&state_->flowPlacement){event->accept();return;}
    if(event->reason()==QContextMenuEvent::Mouse&&state_->precise){
        cancelTransformWithRightClick();
        event->accept();return;
    }
    // Some platforms request the mouse menu on press, before a drag can start.
    if(event->reason()==QContextMenuEvent::Mouse && state_->gesture==State::Gesture::Pan){
        state_->contextMenuOnRelease=true;
        event->accept();return;
    }
    if(event->reason()==QContextMenuEvent::Mouse&&state_->lastRightDragged){event->accept();return;}
    finishPresentation();
    auto* menu=new QMenu(this);menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
    const auto showSelectionMenu=[&](bool equipment){
        menu->setProperty("selection_context",true);
        menu->setProperty("object_context",equipment);
        onPopulateContextMenu(*menu);
        if(menu->isEmpty())menu->deleteLater();
        else menu->popup(event->globalPos());
        event->accept();
    };
    // Modeling selections can have their own menu anywhere in the view.
    // Equipment actions still require a hit for a mouse context menu.
    if(onPopulateContextMenu&&property("selection_context_menu").toBool()&&
       selectionKind()!=HullEntity::Equipment&&state_->equipmentIds.isEmpty()&&
       (!state_->selection.isEmpty()||!state_->entities.isEmpty())){
        showSelectionMenu(false);
        return;
    }
    if(onPopulateContextMenu&&onPickEquipment&&state_->snapshot&&
       (selectionKind()==HullEntity::Equipment||!state_->equipmentIds.isEmpty())){
        bool target=!state_->equipmentIds.isEmpty();
        if(event->reason()==QContextMenuEvent::Mouse){
            const auto hit=state_->equipmentAt(nullptr,event->pos());
            const auto id=state_->snapshot->arrangement["parts"].toObject()[hit].toObject()["reflectionOf"].toString(hit);
            target=!id.isEmpty()&&state_->equipmentIds.contains(id);
            if(!target&&!id.isEmpty()&&selectionKind()==HullEntity::Equipment&&state_->editingEnabled){
                onPickEquipment(id,false);
                target=state_->equipmentIds.contains(id);
            }
        }
        if(target){
            showSelectionMenu(true);
            return;
        }
    }
    auto add=[&](QMenu* owner,const QString& text,const QString& operation,auto callback){
        auto* action=owner->addAction(text);
        action->setProperty("view_operation",operation);
        action->setProperty("studio_opens_dialog",operation=="light_settings"||operation=="export_pdf"||operation=="save_image");
        action->setEnabled(bool(state_->snapshot));
        // A modal event loop must not run inside QMenu's mouse-release handler:
        // the closing popup may be destroyed while Qt still dispatches its event.
        connect(action,&QAction::triggered,this,callback,
                action->property("studio_opens_dialog").toBool()?Qt::QueuedConnection:Qt::DirectConnection);
        return action;
    };
    if(state_->projection==HullProjection::Perspective){
        auto* cameras=menu->addMenu(uiText("相机"));
        cameras->setProperty("menu_role","camera");
        cameras->setEnabled(bool(state_->snapshot));
        auto* lenses=new QActionGroup(cameras);
        const QStringList lensNames{uiText("广角 28 mm"),uiText("标准 50 mm"),uiText("短焦远摄 90 mm"),uiText("中焦远摄 130 mm"),uiText("远摄 200 mm")};
        int lensIndex=0;
        for(int focal:{28,50,90,130,200}){
            auto* lens=cameras->addAction(lensNames[lensIndex++]);
            lens->setProperty("focal_mm",focal);
            lens->setCheckable(true);lens->setChecked(state_->focalLength==focal);lenses->addAction(lens);
            connect(lens,&QAction::triggered,this,[this,focal]{setFocalLength(focal);});
        }
    }
    if(state_->fillVisible) add(menu,uiText("亮度"),"light_settings",[this]{if(onViewAction)onViewAction("light_settings");});
    if(!state_->stationX&&backgroundView()<3)populateBackgroundMenu(menu->addMenu(uiText("背景影像")));
    menu->addSeparator();
    add(menu,uiText("导出 ")+QStringLiteral("PDF…"),"export_pdf",[this]{if(onViewAction)onViewAction("export_pdf");});
    add(menu,uiText("保存图片"),"save_image",[this]{if(onViewAction)onViewAction("save_image");});
    if(onPopulateContextMenu)onPopulateContextMenu(*menu);
    auto* axes=menu->addMenu(uiText("显示控制点坐标"));
    axes->setProperty("menu_role","coordinates");
    axes->setEnabled(bool(state_->snapshot));
    auto* group=new QActionGroup(axes);
    const QStringList names{uiText("关闭","visibility"),"X","Y","Z"};
    for(int axis=0;axis<names.size();++axis){
        auto* action=axes->addAction(names[axis]);
        if(axis==0)bindUiText(action,"text","关闭","visibility");
        action->setCheckable(true);action->setChecked(state_->coordinateAxis==axis);
        action->setProperty("coordinate_axis",axis);group->addAction(action);
        connect(action,&QAction::triggered,this,[this,axis]{chooseCoordinateAxis(axis);});
    }
    menu->popup(event->globalPos());event->accept();
}
fs::EntityId HullView::entityAt(QPointF pixel) const {
    if(!state_->display || !state_->snapshot)return 0;
    if(state_->kind==HullEntity::Point)return state_->hit(pixel);
    if(isCurveSelection(state_->kind)){
        state_->prepareCurvePaths();
        for(int i=0;i<state_->display->curves.size();++i){const auto& c=state_->display->curves[i];
            if(c.marker||c.flow!=(state_->kind==HullEntity::Flowline)||!state_->curveVisible(c))continue;
            auto& cached=state_->curvePaths[i];if(cached.hitRevision!=state_->cameraRevision){QPainterPathStroker stroke;stroke.setWidth(14);cached.hit=stroke.createStroke(state_->curvePathTransform.map(cached.path));cached.hitRevision=state_->cameraRevision;}
            if(cached.hit.contains(pixel))return c.id;}
        return 0;
    }
    fs::EntityId result=0;
    if(state_->kind==HullEntity::Edge) {
        double nearest=7*7,nearestDepth=std::numeric_limits<double>::infinity();
        for(const auto& edge:state_->display->edges) {
            for(const auto& span:state_->selectableEdgeSpans(edge)){
            const auto pa=state_->projectPoint(span[0]);const auto pb=state_->projectPoint(span[1]);
            const auto a=pa.pixel,b=pb.pixel;
            auto delta=b-a;double length=QPointF::dotProduct(delta,delta);
            double t=length>0?std::clamp(QPointF::dotProduct(pixel-a,delta)/length,0.0,1.0):0;
            auto difference=pixel-(a+t*delta);double distance=QPointF::dotProduct(difference,difference);
            const auto depth=pa.depth+t*(pb.depth-pa.depth);
            if(distance<nearest-1e-8 || (result && std::abs(distance-nearest)<=1e-8 && depth<nearestDepth)) {
                nearest=distance;nearestDepth=depth;result=edge.id;
            }
            }
        }
    } else {
        double best=-std::numeric_limits<double>::infinity();
        for(const auto& face:state_->display->faces) {
            for(const auto& points:state_->faceParts(face)){
            QPolygonF polygon;double depth=0;
            for(const auto& p:points) {
                const auto projected=state_->projectPoint(p);
                polygon.append(projected.pixel);depth-=projected.depth;
            }
            if(polygon.containsPoint(pixel,Qt::OddEvenFill) && depth/polygon.size()>best){
                best=depth/polygon.size();result=state_->kind==HullEntity::Layer?face.layer:face.id;
            }
            }
        }
    }
    return result;
}
void HullView::notifySelectionChanged() {
    if(state_->announcedSelection!=state_->selection)state_->transformEditor.lastDrag.reset();
    emphasizeSelection(state_->announcedSelection,state_->selection,HullEntity::Point);state_->announcedSelection=state_->selection;
    if (onSelectionChanged) onSelectionChanged(state_->selection);
    else if (onPointSelected) onPointSelected(state_->selected);
    // A mouse selection already belongs to this view when the controller
    // broadcasts it, so setSelectedPoints() may not refresh the local editor.
    refreshTransformEditor();
}
void HullView::setEditingEnabled(bool enabled) {
    if(enabled&&!state_->editingEnabled){state_->backgroundPreviewing=false;state_->backgroundStart={};state_->backgroundPreview={};}
    state_->editingEnabled=enabled;
    if (!enabled && (state_->gesture==State::Gesture::Move || state_->gesture==State::Gesture::BlockedMove || state_->gesture==State::Gesture::Background)) cancelGesture();
    if(state_->transformEditor.panel)refreshTransformEditor();
}
bool HullView::editingEnabled() const { return state_->editingEnabled; }
void HullView::setFlowPlacement(bool enabled){
    state_->flowPlacement=enabled&&state_->snapshot&&state_->projection!=HullProjection::Perspective;
    if(state_->flowPlacement)state_->backgroundMode=BackgroundMode::None;
    cancelGesture();
}
bool HullView::flowPlacement()const{return state_->flowPlacement;}
void HullView::setPointPlacement(bool enabled){
    cancelGesture();state_->pointPlacement=enabled&&state_->snapshot&&state_->projection!=HullProjection::Perspective;
    if(state_->pointPlacement){state_->backgroundMode=BackgroundMode::None;setCursor(Qt::CrossCursor);}else unsetCursor();
}
void HullView::setPlacementUndoPreview(const QSet<fs::EntityId>& ids){if(state_->undoingPlacements!=ids){state_->undoingPlacements=ids;update();}}
void HullView::setPendingPlacements(const QVector<fs::Vec3>& p){if(p.isEmpty()&&state_->pendingPlacements.isEmpty())return;state_->pendingPlacements=p;update();}
bool HullView::pointPlacement()const{return state_->pointPlacement;}
QPointF HullView::flowSource(QPointF screen)const{
    // A flow source is a continuous world coordinate, independent of any
    // background image, its pixel grid, scale or calibration.
    const auto offset=(screen-project({}))/state_->scale;
    QPointF point(offset.x(),-offset.y());
    if(state_->snapshot&&state_->snapshot->bothSides&&state_->projection==HullProjection::Body)point.setX(std::abs(point.x()));
    return point;
}
int HullView::backgroundView()const{
    switch(state_->projection){case HullProjection::Body:return 0;case HullProjection::Profile:return 1;case HullProjection::Plan:return 2;case HullProjection::Perspective:return 3;}return 3;
}
const fs::BackgroundImage* HullView::background()const{return state_->snapshot?state_->snapshot->background(backgroundView()):nullptr;}
QRectF HullView::backgroundRect()const{const auto* b=background();return b?b->targetRect(project({}),state_->scale):QRectF{};}
double HullView::backgroundImportScale(int width)const{
    if(width<=0)return 1;
    if(state_->snapshot&&!state_->snapshot->backgrounds.isEmpty())return state_->snapshot->backgrounds.back().scale;
    return double(float(this->width()/(state_->scale*width)));
}
BackgroundMode HullView::backgroundMode()const{return state_->backgroundMode;}
bool HullView::setBackgroundMode(BackgroundMode mode){
    cancelGesture();finishPresentation();
    if(mode!=BackgroundMode::None&&(!state_->editingEnabled||!background()||!background()->visible)){state_->backgroundMode=BackgroundMode::None;return false;}
    state_->backgroundMode=mode;if(mode!=BackgroundMode::None)setCursor(Qt::CrossCursor);update();return true;
}
QPointF HullView::backgroundReference(QPointF screen)const{
    const auto* b=background();if(!b)return {};
    auto offset=(screen-project({}))/(state_->scale*b->scale);return {std::nearbyint(offset.x())*b->scale,-std::nearbyint(offset.y())*b->scale};
}
bool HullView::calibrateBackgroundAt(QPointF screen,QPointF coordinate){
    const auto* b=background();double scale;
    if(!state_->editingEnabled||!b||!b->visible||!fs::calibrateBackground(*b,(screen-project({}))/(state_->scale*b->scale),coordinate,scale))return false;
    if(onBackgroundChanged)onBackgroundChanged({{"scale",scale}});return true;
}
QString HullView::projectionLabel() const {return uiText(projectionSourceKey());}
QString HullView::projectionSourceKey() const {
    if(state_->studio){
        if(state_->projection==HullProjection::Body)return QStringLiteral("船体横剖面型线视图");
        if(state_->projection==HullProjection::Profile)return QStringLiteral("纵剖线图");
    }
    switch(state_->projection) {
    case HullProjection::Profile:return QStringLiteral("侧视图");
    case HullProjection::Plan:return QStringLiteral("俯视图");
    case HullProjection::Body:return QStringLiteral("正视图");
    case HullProjection::Perspective:return QStringLiteral("透视图");
    }
    return {};
}
bool HullView::gpuReady() const { return state_->display && state_->gpuMesh.lock()==state_->display && state_->gpu && state_->gpu->ready(); }

void HullView::finishInteractionCamera(){
    if(state_->cameraMotion.active){state_->applyCamera(state_->cameraMotion.to);state_->cameraMotion.active=false;state_->cameraMotion.velocity={};update();}
}
void HullView::updateInteractionHover(fs::EntityId id){
    if(state_->kind==HullEntity::Layer||state_->kind==HullEntity::Equipment)id=0;
    if(state_->hovered==id)return;
    const auto now=interactionTime();state_->hovered=id;
    for(auto& layer:state_->hoverMotion){layer.from=layer.alpha;layer.target=0;layer.start=now;layer.duration=80;}
    if(id){
        auto it=std::find_if(state_->hoverMotion.begin(),state_->hoverMotion.end(),[&](const auto& layer){return layer.id==id&&layer.kind==state_->kind;});
        if(it==state_->hoverMotion.end()){state_->hoverMotion.append({id,state_->kind,0,0,1,now,100});}
        else{it->from=it->alpha;it->target=1;it->start=now;it->duration=100;}
    }
    while(state_->hoverMotion.size()>4)state_->hoverMotion.removeFirst();
    if(!state_->animations||!hullMotionEnabled()){
        for(auto& layer:state_->hoverMotion)layer.alpha=layer.target;
        state_->hoverMotion.erase(std::remove_if(state_->hoverMotion.begin(),state_->hoverMotion.end(),[](const auto& layer){return layer.target==0;}),state_->hoverMotion.end());update();
    }else if(state_->interactionDriver->state()!=QAbstractAnimation::Running)state_->interactionDriver->start();
}
void HullView::emphasizeSelection(const QSet<fs::EntityId>& previous,const QSet<fs::EntityId>& current,HullEntity kind){
    state_->emphasized.clear();
    if(kind==HullEntity::Point)state_->announcedSelection=current;
    if(!isVisible()||!state_->animations||!hullMotionEnabled()||current.size()>16)return;
    state_->emphasized=current-previous;state_->emphasizedKind=kind;state_->emphasizedAt=interactionTime();
    if(!state_->emphasized.isEmpty()&&state_->interactionDriver->state()!=QAbstractAnimation::Running)state_->interactionDriver->start();
}
void HullView::advanceInteractionMotion(){
    if(!isVisible()){state_->interactionDriver->stop();return;}
    const auto now=interactionTime();const bool camera=state_->cameraMotion.active;state_->sampleCamera(now);
    QRectF dirty=state_->interactionDirty;bool active=state_->cameraMotion.active;
    for(auto& layer:state_->hoverMotion){
        const double time=std::clamp(double(now-layer.start)/layer.duration,0.,1.);
        layer.alpha=layer.from+(layer.target-layer.from)*interactionEase(time);active|=time<1;
        dirty=dirty.united(state_->interactionShape(layer.kind,layer.id).boundingRect().adjusted(-10,-10,10,10));
    }
    state_->hoverMotion.erase(std::remove_if(state_->hoverMotion.begin(),state_->hoverMotion.end(),[](const auto& layer){return layer.alpha<.001&&layer.target==0;}),state_->hoverMotion.end());
    if(now-state_->emphasizedAt>=240)state_->emphasized.clear();
    else for(auto id:state_->emphasized){active=true;dirty=dirty.united(state_->interactionShape(state_->emphasizedKind,id).boundingRect().adjusted(-12,-12,12,12));}
    state_->interactionDirty=dirty;
    if(camera)update();else if(!dirty.isEmpty())update(dirty.toAlignedRect().intersected(rect()));
    if(!active){state_->interactionDriver->stop();state_->interactionDirty={};}
}

void HullView::fit(){fitToViewport(false);}
void HullView::fitToViewport(bool resizing) {
    state_->sampleCamera(interactionTime());
    const auto from=state_->cameraPose();
    const auto velocity=state_->cameraMotion.active?state_->cameraMotion.velocity:State::CameraVelocity{};
    const bool animate=isVisible()&&state_->display&&!state_->fitted&&state_->animations&&hullMotionEnabled();
    state_->cameraMotion.active=false;
    if(resizing){
        // Opening a document can resize the viewport after its first paint.
        // Keep the reveal clock running and reproject it to the new size.
        state_->labels.viewportResized();
    }else{
        finishPresentation();
        state_->labels.clear();
    }
    ++state_->cameraRevision;
    if (!state_->display) {
        state_->scale=state_->orbitFitScale=1;state_->offset=QPointF(width()/2.0,height()/2.0);
        state_->fitted=true;update();return;
    }
    state_->scale=1;state_->offset={};
    const auto& mesh=state_->display->mesh;
    state_->cameraCenter=mesh.center;state_->cameraExtent=mesh.extent;
    // Crop the ship projection to the object. Recomputing camera distance
    // from its dimensions would change perspective with every selection.
    const bool shared=state_->useObjectCamera();
    if(shared){
        state_->cameraCenter=state_->objectCamera->center;
        state_->cameraExtent=state_->objectCamera->extent;
    }
    auto bounds=state_->projectedMeshBounds();
    if(const auto& hull=state_->environment){
        if(state_->environmentScope==2){
            auto lo=hull->minimum,hi=hull->maximum;
            if(shared){
                lo=state_->objectCamera->minimum;hi=state_->objectCamera->maximum;
            }else{
                if(hull->bothSides)lo.y=qMin(lo.y,-hi.y);
                state_->cameraCenter={(lo.x+hi.x)/2,(lo.y+hi.y)/2,(lo.z+hi.z)/2};
                state_->cameraExtent=std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z,mesh.extent});
            }
            bounds=state_->projectedMeshBounds();
            for(int i=0;i<8;++i){
                const auto q=state_->projectPoint({i&1?hi.x:lo.x,i&2?hi.y:lo.y,i&4?hi.z:lo.z}).pixel;
                bounds|=QRectF(q,QSizeF(1e-8,1e-8));
            }
        }
    }
    if(state_->deviceDetail&&state_->environmentScope!=2&&!state_->display->points.empty()){
        // Use the projected silhouette, not the corners of a long 3D box.
        const auto first=state_->projectPoint(state_->display->points.front().position).pixel;
        double left=first.x(),right=left,top=first.y(),bottom=top;
        for(const auto& p:state_->display->points){
            const auto q=state_->projectPoint(p.position).pixel;
            left=qMin(left,q.x());right=qMax(right,q.x());
            top=qMin(top,q.y());bottom=qMax(bottom,q.y());
        }
        bounds=QRectF(QPointF(left,top),QPointF(right,bottom));
        if(state_->environmentScope==1){
            const auto margin=bounds.size()*.12;
            bounds.adjust(-margin.width(),-margin.height(),margin.width(),margin.height());
        }
    }
    state_->scale=state_->orbitFitScale=state_->fitScale(size(),state_->fitSpan(bounds));
    state_->offset=QPointF(width()/2.0,height()/2.0+9)-bounds.center()*state_->scale;
    state_->fitted=true;
    if(animate){
        state_->cameraMotion={true,from,state_->cameraPose(),interactionTime(),240};state_->applyCamera(from);
        state_->cameraMotion.fromVelocity=velocity;state_->cameraMotion.velocity=velocity;
        if(state_->interactionDriver->state()!=QAbstractAnimation::Running)state_->interactionDriver->start();
    }
    if(state_->deviceDetail&&state_->transformEditor.panel)refreshTransformEditor();
    update();
}
void HullView::panBy(QPointF delta) {
    if (!std::isfinite(delta.x()) || !std::isfinite(delta.y())) return;
    state_->sampleCamera(interactionTime());state_->cameraMotion.active=false;
    finishPresentation();state_->labels.translate(delta);
    const auto previousRevision=state_->cameraRevision;
    state_->offset+=delta;state_->fitted=false;++state_->cameraRevision;state_->reuseCurvePaths(previousRevision);
    if(state_->faceTiles.camera==previousRevision)state_->faceTiles.camera=state_->cameraRevision;
    if(state_->selectedFaceTiles.camera==previousRevision)state_->selectedFaceTiles.camera=state_->cameraRevision;
    if(state_->normalTiles.camera==previousRevision)state_->normalTiles.camera=state_->cameraRevision;
    if(state_->inspectionControlTiles.camera==previousRevision)state_->inspectionControlTiles.camera=state_->cameraRevision;
    if(!state_->fillMargin.isEmpty()&&state_->fillRevision==previousRevision)state_->fillRevision=state_->cameraRevision;
    if(state_->transformEditor.panel&&!state_->transformEditor.panel->isHidden())refreshTransformEditor();
    update();
}
void HullView::zoomAt(QPointF anchor,double factor) {
    if (!std::isfinite(factor) || factor<=0 || !std::isfinite(anchor.x()) || !std::isfinite(anchor.y())) return;
    finishPresentation();
    state_->sampleCamera(interactionTime());const auto from=state_->cameraPose();
    const auto velocity=state_->cameraMotion.active?state_->cameraMotion.velocity:State::CameraVelocity{};
    const auto target=state_->cameraMotion.active?state_->cameraMotion.to:from;
    const double extent=state_->display?state_->display->mesh.extent:1;
    const double next=fs::presentation::viewportZoomScale(target.scale,factor,extent);
    auto to=target;to.offset=fs::presentation::zoomedViewportOffset(target.offset,anchor,next/target.scale);to.scale=next;
    state_->fitted=false;
    if(isVisible()&&state_->animations&&hullMotionEnabled()){
        state_->cameraMotion={true,from,to,interactionTime(),120};
        state_->cameraMotion.fromVelocity=velocity;state_->cameraMotion.velocity=velocity;
        if(state_->interactionDriver->state()!=QAbstractAnimation::Running)state_->interactionDriver->start();
    }else{state_->cameraMotion.active=false;state_->applyCamera(to);}
    update();
}
// Invert the camera projection on the plane through the copied anchor
// parallel to the screen. At constant depth the perspective divisor is fixed.
std::optional<fs::Vec3> HullView::pasteOffset(fs::Vec3 anchor,QPointF pixel)const{
    const auto p=state_->projectPoint(anchor);
    const auto scale=state_->scale*p.reciprocalW;
    if(!(scale>0)||!std::isfinite(scale)||p.reciprocalW>=1e6)return {};
    fs::Vec3 u,v,n;state_->basis(u,v,n);
    const auto d=(pixel-p.pixel)/scale;
    return fs::Vec3{u.x*d.x()-v.x*d.y(),u.y*d.x()-v.y*d.y(),u.z*d.x()-v.z*d.y()};
}
QPointF HullView::project(const fs::Vec3& point) const { return state_->projectPoint(point).pixel; }
HullView::OverlayCamera HullView::overlayCamera() const {
    const auto c=state_->dragCamera();
    return {c.center,c.right,c.up,c.depth,c.offset,c.scale,
            c.perspective?1./(c.extent*c.distanceFactor):0.,quint64(state_->cameraRevision)};
}
std::optional<fs::Vec3> HullView::displayedControlPoint(fs::EntityId id)const{
    if(state_->display){
        const auto found=state_->display->pointIndices.constFind(id);
        if(found!=state_->display->pointIndices.cend())return state_->displayedPosition(state_->display->points[*found]);
    }
    const auto* point=state_->snapshot&&!state_->stationX?state_->snapshot->point(id):nullptr;
    return point?std::optional{point->position}:std::nullopt;
}
QPointF HullView::projectControlPoint(fs::EntityId id)const{
    const auto point=displayedControlPoint(id);
    return point?project(state_->controlPosition(*point)):QPointF{};
}
QImage HullView::image(qreal dpr) const {
    const_cast<HullView*>(this)->finishInteractionCamera();
    if (!std::isfinite(dpr) || dpr<=0 || width()*dpr>16384 || height()*dpr>16384) return {};
    QImage image(QSize(qMax(1,qRound(width()*dpr)),qMax(1,qRound(height()*dpr))),QImage::Format_RGB32);
    image.setDevicePixelRatio(dpr);
    QPainter painter(&image);
    draw(painter,dpr);
    return image;
}

QImage HullView::softwareImage(qreal dpr)const{
    const_cast<HullView*>(this)->finishInteractionCamera();
    if(!std::isfinite(dpr)||dpr<=0||width()*dpr>16384||height()*dpr>16384)return {};
    QImage result(QSize(qMax(1,qRound(width()*dpr)),qMax(1,qRound(height()*dpr))),QImage::Format_RGB32);result.setDevicePixelRatio(dpr);QPainter painter(&result);draw(painter,dpr,true,true);return result;
}
QPicture HullView::printPicture(qreal rasterRatio)const{
    const_cast<HullView*>(this)->finishInteractionCamera();
    if(!std::isfinite(rasterRatio)||rasterRatio<=0)return QPicture{};
    // Bound only raster layers, never the vector line/text resolution.
    const qreal ratio=std::min({rasterRatio,16384./qMax(1,width()),16384./qMax(1,height()),
        std::sqrt(16e6/(qreal(qMax(1,width()))*qMax(1,height())))});
    QPicture picture;QPainter painter(&picture);painter.setFont(font());draw(painter,ratio,true,true);
    if(state_->studio){
        // Printed sheets retain their view identification; the editor canvas and PNG do not carry it.
        auto captionFont=QApplication::font();captionFont.setPointSizeF(std::max(11.,captionFont.pointSizeF()));
        painter.setFont(captionFont);painter.setPen(QColor(0,61,69));painter.setRenderHint(QPainter::TextAntialiasing,true);
        painter.drawText(QRect(12,8,std::max(1,width()-24),height()-16),Qt::AlignLeft|Qt::AlignTop|Qt::TextWordWrap,projectionLabel());
    }
    painter.end();picture.setBoundingRect(rect());return picture;
}
QImage HullView::thumbnailImage(qreal dpr)const{
    if(!std::isfinite(dpr)||dpr<=0||width()*dpr>16384||height()*dpr>16384)return {};
    QImage result(QSize(qMax(1,qRound(width()*dpr)),qMax(1,qRound(height()*dpr))),QImage::Format_RGB32);
    result.setDevicePixelRatio(dpr);result.fill(state_->preferred("viewportcolor",QColor(232,239,236)));
    QPainter painter(&result);painter.drawImage(QPoint(0,0),state_->softwareImage(size(),dpr));return result;
}
int HullView::verifyResizeSectionPixels() const {
    const auto dpr=devicePixelRatioF();
    if(!state_->layerMatches(size(),dpr))return -1;
    QImage tmp(QSize(qCeil(width()*dpr),qCeil(height()*dpr)),QImage::Format_ARGB32_Premultiplied);
    tmp.setDevicePixelRatio(dpr);QPainter painter(&tmp);painter.translate(state_->resizeLayer.phase/dpr);int result=-1;
    draw(painter,dpr,false,false,&result);return result;
}
void HullView::draw(QPainter& painter,qreal dpr,bool final,bool forceSoftware,int* verifySections,bool deferFaceLegend) const {
    QElapsedTimer drawStage;
    if(!final&&measureDragPaint)drawStage.start();
    const auto markDraw=[&](const char* key){
        if(drawStage.isValid()){dragPaintTimings.insert(QLatin1String(key),drawStage.nsecsElapsed()/1e6);drawStage.restart();}
    };
    const auto* palette=state_->reviewPalette(final);
    painter.fillRect(rect(),state_->canvasColor(palette));
    if(state_->faceOrientationPreview&&state_->display){state_->drawFaceOrientation(painter);return;}
    const auto* backgroundData=!final&&state_->backgroundPreviewing?&state_->backgroundPreview:background();
    if(backgroundData&&backgroundData->visible){
        painter.save();painter.setClipRect(rect());painter.setOpacity(backgroundData->alpha/255.0);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto target=backgroundData->targetRect(project({}),state_->scale);const auto clipped=target.intersected(QRectF(rect()));
        if(!clipped.isEmpty()){
            const double sx=backgroundData->pixels.width()/target.width(),sy=backgroundData->pixels.height()/target.height();
            const QRectF source((clipped.x()-target.x())*sx,(clipped.y()-target.y())*sy,clipped.width()*sx,clipped.height()*sy);
            painter.drawImage(clipped,backgroundData->maskedPixels(),source);
        }painter.restore();
    }
    const auto& data=state_->display;
    bool paintedPanScene=false;
    state_->shadeLegendEvidence={};
    if (data) {
        const auto snapshot=state_->snapshot;
        if(state_->inspection!=State::Inspection::Off){
            if(deferFaceLegend&&state_->inspection==State::Inspection::Faces)
                state_->drawFaceTiles(painter,rect(),dpr);
            else state_->paintInspection(painter,rect(),dpr,final);
            markDraw("inspection_surface_ms");
            if(state_->controlNetVisible&&state_->inspection==State::Inspection::Faces)
                state_->drawInspectionControlEdges(painter,rect(),dpr,final);
            markDraw("inspection_edges_ms");
            state_->drawInspectionCurves(painter,final);
            if(state_->controlNetVisible)
                state_->drawControlPointMarkers(painter,rect(),{},final,true);
            state_->paintedHull=!data->faces.isEmpty();
            markDraw("inspection_draw_ms");
        }
        else {
        const auto liveSections=final?nullptr:state_->previewSections;
        const auto* editMotion=!liveSections&&!final&&state_->curveEditMotion&&state_->curveEditMotion->active()?state_->curveEditMotion.get():nullptr;
        const bool preview=!final&&state_->entrance.preview();
        // The whole ship needs more detail than the faded surroundings.
        // Equipment, the preview and snap features stay at native resolution.
        const bool mountScene=!final&&state_->mountScene(property("objectOrbitScope").toInt());
        const bool faded=mountScene&&state_->inside.mode==1;
        const bool movingBackdrop=mountScene&&
            (state_->mountCameraDragging()||state_->cameraMotion.active||state_->mountZoomFinish.isActive());
        const bool movingHull=movingBackdrop&&state_->fillVisible&&!state_->gridVisible&&!preview&&!editMotion&&!liveSections&&
            !state_->compareShell&&state_->shadeMode==HullShade::Flat&&property("objectOrbitScope").isValid();
        const bool movingPan=movingHull&&state_->gesture==State::Gesture::Pan;
        const qreal motionDpr=faded?qMin(dpr*.5,.45):dpr*.75;
        const auto& sections=liveSections?*liveSections:snapshot->sections;
        const bool needsDepth=state_->fillVisible&&!preview&&!data->mesh.triangles.isEmpty()&&
            (editMotion||std::any_of(sections.cbegin(),sections.cend(),[&](const fs::Section& section){
                return state_->sectionVisible[section.kind-1]&&!section.paths.isEmpty();
            }));
        QRectF filled;
        if (state_->fillVisible && (final || (needsDepth&&!state_->fillDepth.available()) ||
                                  !state_->drawDividerFill(painter,rect(),dpr,forceSoftware,filled))) {
        QScopedValueRollback<HullShade> restoreShade(state_->shadeMode);
        if(state_->shadeMode!=HullShade::Flat){
            if(state_->snapshot->surfaceTopology&&!state_->snapshot->isCachedPreview())prepareAnalysis(*data,*state_->snapshot);
            else state_->shadeMode=HullShade::Flat;
        }
        if (!forceSoftware && !data->translucent && !data->mesh.triangles.isEmpty() && state_->gpuMesh.lock()!=data) {
            if(state_->gpu)state_->gpu->setMesh(data->mesh);
            else state_->gpu=std::make_unique<HullGpu>(data->mesh);
            state_->gpuMesh=data;
        }
        // Panning translates the same shaded triangles without changing depth
        // or illumination. Include a margin so small moves can reveal new pixels.
        const QSize panMargin=movingPan?QSize(width()*2/5,height()/4):QSize(160,96);
        const QSize paddedSize=size()+2*panMargin;
        const bool paddedInteraction=state_->shadedDividerDragging||
            state_->denseSurface()||
            (state_->entityKind==HullEntity::Face&&!state_->entities.isEmpty());
        const bool canPad=movingPan||(!final&&!movingBackdrop&&paddedInteraction&&
            !state_->cameraMotion.active&&(state_->gesture==State::Gesture::None||state_->gesture==State::Gesture::Pan||
                                          state_->gesture==State::Gesture::Move)&&
            double(paddedSize.width())*paddedSize.height()*dpr*dpr<=16e6);
        const QSize padding=canPad?panMargin:QSize(0,0);
        const QPointF margin(qRound(padding.width()*dpr)/dpr,qRound(padding.height()*dpr)/dpr);
        QPointF shift=canPad?state_->offset-state_->fillOrigin:QPointF{};
        const QSize rasterSize=size()+2*padding;
        // Supersample small, settled frames for crisp hull outlines and
        // reflection stripes. Keep dense and interactive frames within budget.
        const bool settled=final||(!state_->dividerDragging&&!state_->shadedDividerDragging&&!state_->cameraMotion.active&&
            (state_->gesture==State::Gesture::None||state_->gesture==State::Gesture::Move||canPad)&&!state_->entrance.active());
        const double physicalPixels=double(rasterSize.width())*rasterSize.height()*dpr*dpr;
        const double oversampling=settled&&data->mesh.triangles.size()<=160000&&physicalPixels>0?
            std::clamp(std::sqrt(2080000./physicalPixels),1.,2.):1.;
        // Avoid a second full-image resampling pass for the dimmed hull.
        const qreal sampleDpr=movingHull?motionDpr:movingBackdrop?dpr*.75:faded?dpr:oversampling*dpr;
        if (state_->fillImage.isNull() || state_->fillRevision!=state_->cameraRevision || state_->fillMargin!=padding ||
            (canPad&&(std::abs(shift.x())>padding.width()-1||std::abs(shift.y())>padding.height()-1)) ||
            state_->fillSize!=size() || state_->fillDpr!=dpr || state_->fillSampleDpr!=sampleDpr ||
            state_->fillLightRevision!=state_->lightRevision || state_->fillSoftware!=forceSoftware ||
            (needsDepth&&!state_->fillDepth.available())) {
            QImage fill;
            auto& depth=state_->fillDepth;
            if(needsDepth)depth.pixels.clear();
            else depth={};
            double gpuDepthScale=1.;
            // Keep extreme close-up coordinates in double precision on the CPU.
            if (!forceSoftware && !data->translucent && state_->gpuMesh.lock()==data && state_->gpu && state_->gpu->ready() && state_->scale*data->mesh.extent<1e6)
                if(state_->shadeMode==HullShade::Flat||state_->gpu->setAnalysis(data->shading))
                    fill=state_->gpu->render(rasterSize,sampleDpr,state_->camera(rasterSize,margin,&gpuDepthScale),
                                             state_->lighting(),state_->style(),needsDepth?&depth.pixels:nullptr);
            state_->usedGpu=!fill.isNull();
            if(fill.isNull())fill=state_->softwareImage(rasterSize,sampleDpr,margin,needsDepth?&depth.pixels:nullptr);
            if(needsDepth){
                depth.size=fill.size();depth.flipped=state_->usedGpu;
                depth.scale=state_->usedGpu?gpuDepthScale:1.;depth.offset=state_->usedGpu?.5:0.;
            }
            if(sampleDpr>dpr&&!fill.isNull()){
                const QSize pixels(qRound(rasterSize.width()*dpr),qRound(rasterSize.height()*dpr));
                fill=fill.scaled(pixels,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
                fill.setDevicePixelRatio(dpr);
            }
            state_->fillImage=std::move(fill);
            state_->fillSampleDpr=sampleDpr;
            state_->fillRevision=state_->cameraRevision;
            state_->fillResizeRevision=state_->cameraRevision;
            state_->fillScale=state_->scale;
            state_->fillLightRevision=state_->lightRevision;state_->fillSoftware=forceSoftware;++state_->fillBuilds;
            state_->fillSize=size();state_->fillDpr=dpr;state_->fillMargin=padding;
            state_->fillOrigin=state_->offset;shift={};
        }
        const QPointF origin=QPointF((shift*dpr).toPoint())/dpr-margin;
        if(movingBackdrop){
            filled=QRectF(origin,rasterSize);
            if(!movingHull||!needsDepth||!state_->fillDepth.available()){
                painter.save();
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.drawImage(filled,state_->fillImage);
                painter.restore();
            }
        }else{
            painter.drawImage(origin,state_->fillImage);
            filled={origin,state_->fillImage.deviceIndependentSize()};
        }
        if(!state_->fillImage.isNull()&&!data->mesh.triangles.isEmpty())state_->paintedHull=true;
        }

        markDraw("filled_surface_ms");
        const bool occludeSections=needsDepth&&!filled.isEmpty()&&state_->fillDepth.available();
        const bool orbitSections=!final&&occludeSections&&(movingBackdrop||
            (state_->denseSurface()&&state_->gesture==State::Gesture::Rotate));
        if(orbitSections)++state_->orbitSectionPreviews;
        const SectionOcclusion occlusion{state_->fillDepth,filled,(movingPan?filled:QRectF(rect())).adjusted(-2,-2,2,2)};
        painter.setRenderHint(QPainter::Antialiasing,true);
        using namespace fs::presentation;
        const bool shellFocus=!final&&!preview&&state_->compareShell&&
            state_->compareShell->fullContext&&!state_->compareShell->edges.isEmpty();
        QElapsedTimer sectionStage;
        if(!final&&measureDragPaint)sectionStage.start();
        const double editProgress=editMotion?editMotion->progress():0.;
        QFont annotationFont=studioTextFont(QFont("Arial",snapshot?snapshot->overlay.fontSize:9));
        const auto overlay=state_->viewOverlay(annotationFont,editMotion,palette);
        const auto annotationInk=palette?QColor::fromRgb(palette->guides.label):QColor(49,93,85);
        const auto highlightedInk=palette?state_->pointSelectionColor(palette):QColor(160,67,34);
        auto strokes=[&](const QVector<Stroke>& lines){
            QVector<QLineF> batch;
            for(qsizetype start=0;start<lines.size();){
                const auto& first=lines[start];
                batch.clear();
                do{batch.append(lines[start++].line);}
                while(start<lines.size() && lines[start].color==first.color && lines[start].width==first.width);
                painter.setPen(QPen(first.color,first.width));painter.drawLines(batch);
            }
        };
        painter.save();if(shellFocus)painter.setOpacity(.22);
        if(!preview){
            strokes(overlay.grid);
            if(final||!state_->entrance.active())strokes(overlay.wave);
            else{
                // Clip before graph construction; extreme zoom must not allocate
                // subdivisions along millions of off-screen pixels.
                QVector<Stroke> clipped;QRectF viewport=rect();
                for(auto s:overlay.wave){double lo=0,hi=1;auto l=s.line;auto cut=[&](double a,double d,double minimum,double maximum){if(std::abs(d)<1e-8)return a>=minimum&&a<=maximum;auto u=(minimum-a)/d,v=(maximum-a)/d;lo=std::max(lo,std::min(u,v));hi=std::min(hi,std::max(u,v));return lo<=hi;};
                    if(cut(l.x1(),l.dx(),viewport.left(),viewport.right())&&cut(l.y1(),l.dy(),viewport.top(),viewport.bottom())){s.line={l.pointAt(lo),l.pointAt(hi)};clipped.append(s);}}
                state_->graph.prepare(clipped,rect().center());strokes(state_->graph.visible(state_->entrance.lineFraction()));
            }
        }
        const auto sectionDotted=[&](int kind){return state_->sectionDotted(kind);};
        const auto sectionPen=[&](int kind,fs::EntityId index,bool dotted,QColor color){
            if(state_->stationX)return QPen(color.darker(130),1.6,Qt::DashLine);
            const bool selected=state_->highlightedKind==kind&&state_->highlightedSections.contains(int(index));
            const auto base=state_->wireSectionColor(dotted&&!palette?QColor(150,160,157):color,palette);
            if(movingHull&&needsDepth&&!dotted&&!selected){
                // Use the rasterizer's one-pixel stroke, preserving the
                // coverage of a logical-pixel line at preview resolution.
                auto ink=base;
                ink.setAlphaF(ink.alphaF()*motionDpr);
                return QPen(ink,0);
            }
            return QPen(selected?highlightedInk:base,selected?2:1,dotted?Qt::DotLine:Qt::SolidLine);
        };
        const auto sectionTarget=dragRasterKey(state_->cameraRevision,size(),dpr,painter.deviceTransform().map(QPointF{}));
        auto* dragInk=shellFocus&&liveSections&&liveSections->size()>=8&&sectionTarget.usable()
            ? &state_->dragSectionInk : nullptr;
        if(dragInk && (!(dragInk->target==sectionTarget)||dragInk->source.lock()!=snapshot||
           dragInk->fill!=filled||dragInk->depthBuild!=(occludeSections?state_->fillBuilds:0))){
            *dragInk={};
            dragInk->target=sectionTarget;dragInk->source=snapshot;
            dragInk->fill=filled;dragInk->depthBuild=occludeSections?state_->fillBuilds:0;
        }
        qsizetype reusedSectionLayers=0,paintedSectionLayers=0;
        const auto drawSections=[&](QPainter& painter){
            QImage sectionComposite;
            bool compositeDirty=false;
            if(dragInk){
                sectionComposite=QImage(sectionTarget.pixels,QImage::Format_ARGB32_Premultiplied);
                sectionComposite.setDevicePixelRatio(dpr);sectionComposite.fill(Qt::transparent);
            }
            const auto flushComposite=[&]{
                if(!compositeDirty)return;
                painter.save();painter.setOpacity(1.);
                painter.drawImage(-sectionTarget.phase/dpr,sectionComposite);
                painter.restore();sectionComposite.fill(Qt::transparent);compositeDirty=false;
            };
            QVector<Projected> projected;
            const auto camera=state_->dragCamera();
            const auto drawClipped=[&](const QVector<fs::Vec3>& path,bool mirror){
                projected.clear();projected.reserve(path.size());
                // During orbit, combine section samples within a screen pixel
                // before testing visibility against the full-resolution hull.
                const double pixel=(movingBackdrop&&faded?2.5:1.25)/dpr;
                for(qsizetype i=0;i<path.size();++i){
                    const auto& point=path[i];
                    const auto sample=camera.projected(mirror?mirrored(point):point);
                    if(orbitSections&&i>0&&i+1<path.size()&&
                       (projected.back().pixel-sample.pixel).manhattanLength()<pixel)continue;
                    projected.append(sample);
                }
                occlusion.paint(painter,projected);
            };
            const auto drawDragLayer=[&](const fs::Section& section,const QPen& pen){
                const quint64 id=(quint64(quint32(section.kind))<<32)|quint32(section.index);
                auto found=dragInk->layers.find(id);
                const auto samePath=[](const QVector<fs::Vec3>& a,const QVector<fs::Vec3>& b){
                    return a.size()==b.size()&&(a.constData()==b.constData()||
                        std::equal(a.cbegin(),a.cend(),b.cbegin(),samePosition));
                };
                if(found!=dragInk->layers.end()&&found->pen==pen&&
                   found->paths.size()==section.paths.size()&&
                   std::equal(found->paths.cbegin(),found->paths.cend(),section.paths.cbegin(),samePath)){
                    ++reusedSectionLayers;
                }else{
                    QVector<QVector<Projected>> paths;
                    QRectF bounds;
                    for(const auto& path:section.paths){
                        const auto sides=sectionSides(*snapshot,state_->sectionProjectionKind(),section.kind,path);
                        for(const bool mirror:{false,true}){
                            if(mirror?!sides.second:!sides.first)continue;
                            auto& points=paths.emplaceBack();
                            points.reserve(path.size());
                            for(auto p:path){
                                if(mirror)p=mirrored(p);
                                const auto sample=occludeSections?camera.projected(p):Projected{camera.point(p),0.,1.};
                                if(!std::isfinite(sample.pixel.x())||!std::isfinite(sample.pixel.y()))return false;
                                const QRectF pixel(sample.pixel,QSizeF(1,1));
                                bounds=bounds.united(pixel);
                                points.append(sample);
                            }
                        }
                    }
                    const double margin=std::max(3.,pen.widthF()*2.);
                    const auto box=bounds.adjusted(-margin,-margin,margin,margin);
                    const auto visible=QRectF(box.topLeft()*dpr+sectionTarget.phase,box.size()*dpr)
                        .intersected(QRectF(QPointF(),QSizeF(sectionTarget.pixels))).toAlignedRect();
                    if(found!=dragInk->layers.end()){
                        dragInk->bytes-=found->sizeInBytes();
                        dragInk->layers.erase(found);
                    }
                    constexpr qsizetype maxBytes=16*1024*1024;
                    State::DragSectionInk::Layer saved{section.paths,pen,{},{}};
                    if(!visible.isEmpty()){
                        QImage image(visible.size(),QImage::Format_ARGB32_Premultiplied);
                        if(image.isNull())return false;
                        image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
                        QPainter ink(&image);
                        ink.setRenderHints(painter.renderHints());ink.setOpacity(painter.opacity());
                        ink.translate((sectionTarget.phase-visible.topLeft())/dpr);
                        for(const auto& points:paths){
                            ink.setPen(pen);
                            if(occludeSections)occlusion.paint(ink,points);
                            else{
                                QPolygonF polyline;polyline.reserve(points.size());
                                for(const auto& point:points)polyline.append(point.pixel);
                                ink.drawPolyline(polyline);
                            }
                        }
                        ink.end();
                        // Keep only nontransparent runs. A contour can span the
                        // entire view while covering very few of its pixels.
                        for(int y=0;y<image.height();++y){
                            const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));
                            const auto base=qsizetype(visible.top()+y)*sectionTarget.pixels.width()+visible.left();
                            int x=0;
                            while(x<image.width()){
                                if(!row[x]){++x;continue;}
                                const int start=x;
                                while(x<image.width()&&row[x])++x;
                                const auto offset=saved.pixels.size();
                                saved.runs.append({base+start,offset,x-start});
                                saved.pixels.resizeForOverwrite(offset+x-start);
                                std::copy(row+start,row+x,saved.pixels.data()+offset);
                            }
                        }
                    }
                    if(saved.sizeInBytes()>maxBytes-dragInk->bytes)return false;
                    dragInk->bytes+=saved.sizeInBytes();
                    found=dragInk->layers.insert(id,std::move(saved));
                    ++paintedSectionLayers;
                }
                auto* destination=reinterpret_cast<QRgb*>(sectionComposite.bits());
                for(const auto& run:found->runs){
                    const auto* source=found->pixels.constData()+run.sourceOffset;
                    auto* target=destination+run.screenOffset;
                    for(qsizetype i=0;i<run.length;++i){
                        const auto pixel=source[i];
                        const unsigned inverse=255-qAlpha(pixel);
                        const auto scale=[inverse](QRgb value){
                            auto rb=(value&0x00ff00ffu)*inverse+0x00800080u;
                            auto ag=((value>>8)&0x00ff00ffu)*inverse+0x00800080u;
                            rb=(rb+((rb>>8)&0x00ff00ffu))>>8;
                            ag=(ag+((ag>>8)&0x00ff00ffu))>>8;
                            return (rb&0x00ff00ffu)|((ag&0x00ff00ffu)<<8);
                        };
                        target[i]=pixel+scale(target[i]);
                    }
                }
                compositeDirty|=!found->runs.isEmpty();
                return true;
            };
            if(!preview&&snapshot)for(const auto& section:(liveSections?*liveSections:snapshot->sections)) {
                const bool comb=state_->sectionCombVisible(section,bool(liveSections));
                if(!state_->showsSection(section.kind,comb))continue;
                if(editMotion&&editMotion->contains({section.kind,fs::EntityId(section.index)}))continue;
                const bool selected=state_->highlightedKind==section.kind&&state_->highlightedSections.contains(section.index);
                const bool dotted=sectionDotted(section.kind);
                const auto pen=sectionPen(section.kind,section.index,dotted,sourceColor(section.color));
                if(dragInk&&!sectionComposite.isNull()&&!comb&&drawDragLayer(section,pen))continue;
                flushComposite();
                painter.setPen(pen);
                for(int index=0;index<section.paths.size();++index){
                    const auto& path=section.paths[index];
                    if(occludeSections){
                        const auto sides=sectionSides(*snapshot,state_->sectionProjectionKind(),section.kind,path);
                        if(sides.first)drawClipped(path,false);
                        if(sides.second)drawClipped(path,true);
                        continue;
                    }
                    if(!liveSections&&!final&&!comb&&!dotted&&!selected&&!state_->entrance.active()){
                        // Never use a clipped screenshot: cache the full path in projected units,
                        // including geometry beyond the widget. Preserve dash and comb geometry.
                        const double pixelScale=state_->scale*dpr;
                        if(state_->sectionSource.lock()!=snapshot||state_->sectionProjection!=state_->projection||
                           !samePosition(state_->sectionCenter,state_->cameraCenter)||state_->sectionExtent!=state_->cameraExtent||
                           state_->sectionYaw!=state_->yaw||state_->sectionPitch!=state_->pitch||state_->sectionFocal!=state_->focalLength||
                           pixelScale>state_->sectionCap||pixelScale*4<state_->sectionCap){
                            state_->sectionLines.clear();state_->sectionSource=snapshot;state_->sectionProjection=state_->projection;
                            state_->sectionCenter=state_->cameraCenter;state_->sectionExtent=state_->cameraExtent;
                            state_->sectionYaw=state_->yaw;state_->sectionPitch=state_->pitch;state_->sectionFocal=state_->focalLength;
                            state_->sectionCap=pixelScale*2;
                        }
                        auto& cached=state_->sectionLines[reinterpret_cast<quintptr>(&path)];
                        if(!cached.initialized){
                            const auto sides=sectionSides(*snapshot,state_->sectionProjectionKind(),section.kind,path);
                            const auto build=[&](bool mirror){
                                QPolygonF projected;projected.reserve(path.size());
                                for(const auto& p:path)projected.append((camera.point(mirror?mirrored(p):p)-state_->offset)/state_->scale);
                                return screenStroke(projected,.15/state_->sectionCap);
                            };
                            if(sides.first)cached.line=build(false);
                            if(sides.second)cached.mirror=build(true);
                            cached.initialized=true;
                        }
                        const auto scale=state_->scale;const auto origin=state_->offset;
                        const QTransform transform(scale,0,0,scale,origin.x(),origin.y());
                        if(!cached.line.isEmpty())painter.drawPolyline(transform.map(cached.line));
                        if(!cached.mirror.isEmpty())painter.drawPolyline(transform.map(cached.mirror));
                        continue;
                    }
                    auto sides=sectionSides(*snapshot,state_->sectionProjectionKind(),section.kind,path);
                    const QVector<CombPoint>* samples=nullptr;
                    if(comb&&index<section.splines.size()){
                        const quint64 key=(quint64(section.kind*10000+section.index)<<32)|quint32(index);
                        if(!data->combs.contains(key)){
                            QVector<CombPoint> values;
                            try{values=curvatureComb(section.splines[index],snapshot->precision);}catch(const std::exception&){++data->curvatureErrors;}
                            data->combs.insert(key,std::move(values));++data->curvatureBuilds;
                        }
                        samples=&data->combs[key];
                    }
                    for(bool mirror:{false,true}){
                        if(mirror?!sides.second:!sides.first)continue;
                        auto pixel=[&](fs::Vec3 p){return camera.point(mirror?mirrored(p):p);};
                        QPolygonF pixels;
                        if(samples&&!samples->isEmpty()){
                            QPolygonF tips;QVector<QLineF> ribs;
                            for(const auto& p:*samples){auto a=pixel(p.base),b=pixel(combTip(p,float(snapshot->curvatureScale)));pixels.append(a);tips.append(b);if(p.rib)ribs.append({a,b});}
                            painter.save();painter.setPen(QPen(sourceColor(snapshot->curvatureColor),1));painter.drawLines(ribs);painter.drawPolyline(tips);painter.restore();
                        }else{pixels.reserve(path.size());for(auto p:path)pixels.append(pixel(p));}
                        painter.drawPolyline(pixels);
                    }
                }
            }
            flushComposite();
            if(preview||!snapshot||!editMotion)return;
            state_->prepareAnimatedSections(*editMotion,dpr);
            const auto visible=[&](int kind){return state_->showsSection(kind);};
            painter.save();
            QPolygonF pixels;
            for(const auto& stroke:state_->animatedSections.strokes){
                const auto& key=stroke.key;
                if(!visible(key.kind))continue;
                const double opacity=stroke.fromOpacity+(stroke.toOpacity-stroke.fromOpacity)*editProgress;
                if(opacity<=0)continue;
                painter.setOpacity(opacity);
                painter.setPen(sectionPen(key.kind,key.id,sectionDotted(key.kind),stroke.color));
                pixels.clear();pixels.reserve(stroke.vertices.size());
                for(const auto& vertex:stroke.vertices)pixels.append(state_->offset+vertex.pixel(editProgress));
                painter.drawPolyline(pixels);
            }
            for(const auto& [key,track]:state_->animatedSections.exact){
                if(!visible(key.kind))continue;
                const bool dotted=sectionDotted(key.kind);
                const auto shape=fs::curveEdit::Motion::sample(*track,editProgress);
                if(shape.opacity<=0)continue;
                const auto sides=sectionSides(*snapshot,state_->sectionProjectionKind(),key.kind,shape.path);
                painter.setOpacity(shape.opacity);
                painter.setPen(sectionPen(key.kind,key.id,dotted,shape.color));
                for(bool mirror:{false,true}){
                    if(mirror?!sides.second:!sides.first)continue;
                    if(occludeSections){drawClipped(shape.path,mirror);continue;}
                    pixels.clear();pixels.reserve(shape.path.size());
                    for(auto p:shape.path)pixels.append(project(mirror?mirrored(p):p));
                    painter.drawPolyline(pixels);
                }
            }
            painter.restore();
        };
        auto& layer=state_->entranceSections;
        const QSize pixels(qCeil(width()*dpr),qCeil(height()*dpr));
        if(sectionStage.isValid())dragPaintTimings.insert("reference_and_grid_ms",sectionStage.nsecsElapsed()/1e6);
        if(occludeSections&&movingHull){
            // The grid is off in the object context. Composite the clipped
            // sections with the hull before upscaling the surroundings once.
            auto& moving=state_->movingSections;
            if(moving.fillBuild!=state_->fillBuilds||moving.pixels.isNull()){
                moving.fillBuild=state_->fillBuilds;
                moving.panScene={};
                const QSize size=state_->fillDepth.size;
                moving.pixels=state_->fillImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                if(!moving.pixels.isNull()){
                    moving.pixels.setDevicePixelRatio(1);
                    QPainter lines(&moving.pixels);
                    lines.scale(size.width()/filled.width(),size.height()/filled.height());
                    lines.translate(-filled.topLeft());
                    lines.setRenderHint(QPainter::Antialiasing);
                    drawSections(lines);
                }
            }
            // During a pure translation the scene fits in one retained
            // layer. Preserve the regular path for other overlays.
            if(movingPan&&!moving.pixels.isNull()&&!state_->controlNetVisible&&
               (!backgroundData||!backgroundData->visible)&&state_->equipmentPreview.isEmpty()&&
               !state_->placementPanels&&filled.width()*filled.height()*dpr*dpr<=8e6&&
               std::none_of(data->curves.cbegin(),data->curves.cend(),[&](const auto& c){return state_->curveVisible(c);})){
                if(moving.panScene.isNull()){
                    const QSize extent(qCeil(filled.width()*dpr),qCeil(filled.height()*dpr));
                    moving.panScene=QImage(extent,QImage::Format_RGB32);
                    if(!moving.panScene.isNull()){
                        moving.panScene.setDevicePixelRatio(dpr);
                        moving.panScene.fill(state_->canvasColor(palette));
                        QPainter objects(&moving.panScene);
                        objects.setRenderHint(QPainter::SmoothPixmapTransform);
                        if(faded)objects.setOpacity(65./255.);
                        objects.drawImage(QRectF(QPointF(),filled.size()),moving.pixels);
                        objects.setOpacity(1.);
                        objects.translate(-filled.topLeft());
                        state_->equipmentAt(&objects);
                        moving.panOrigin=state_->offset-filled.topLeft();
                    }
                }
                if(!moving.panScene.isNull()){
                    const auto shift=state_->offset-moving.panOrigin;
                    painter.setRenderHint(QPainter::SmoothPixmapTransform,false);
                    painter.drawImage(QPointF((shift*dpr).toPoint())/dpr,moving.panScene);
                    paintedPanScene=true;
                }
                if(paintedPanScene&&state_->fillOrigin!=state_->offset)++state_->panFrameReuses;
            }
            if(!paintedPanScene){
                if(moving.pixels.isNull()){
                    painter.drawImage(filled,state_->fillImage);
                    drawSections(painter);
                }else{
                    painter.setRenderHint(QPainter::SmoothPixmapTransform);
                    painter.drawImage(filled,moving.pixels);
                }
            }
        }else if(occludeSections)drawSections(painter);
        // The wave advances underneath the stationary section lines. Rasterize
        // just those lines at the actual display resolution during the reveal.
        else if(!liveSections&&!editMotion&&!final&&!preview&&state_->entrance.active()&&snapshot&&!snapshot->sections.isEmpty()&&
           !pixels.isEmpty()&&qint64(pixels.width())*pixels.height()<=4*1024*1024){
            if(layer.pixels.isNull()||layer.source.lock()!=snapshot||layer.camera!=state_->cameraRevision||
               layer.size!=size()||layer.pixels.devicePixelRatio()!=dpr||layer.visibility!=state_->sectionVisible||
               layer.highlightedKind!=state_->highlightedKind||layer.highlightedSections!=state_->highlightedSections||
               layer.grid!=state_->gridVisible||layer.fill!=state_->fillVisible){
                layer.pixels=QPixmap(pixels);layer.pixels.setDevicePixelRatio(dpr);layer.pixels.fill(Qt::transparent);
                if(!layer.pixels.isNull()){
                    QPainter sectionPainter(&layer.pixels);sectionPainter.setRenderHints(painter.renderHints());
                    drawSections(sectionPainter);
                }
                layer.source=snapshot;layer.camera=state_->cameraRevision;layer.size=size();layer.visibility=state_->sectionVisible;
                layer.highlightedKind=state_->highlightedKind;layer.highlightedSections=state_->highlightedSections;
                layer.grid=state_->gridVisible;layer.fill=state_->fillVisible;
            }
            if(layer.pixels.isNull())drawSections(painter);else painter.drawPixmap(QPoint(),layer.pixels);
        }else if(!liveSections&&!editMotion&&!final&&!preview&&state_->layerMatches(size(),dpr)&&
                 pixelPhase(painter.deviceTransform().map(QPointF{}))==state_->resizeLayer.phase){
            const auto& image=state_->resizeLayer.image.get();
            if(verifySections&&!image.isNull()){
                QImage reference(image.size(),image.format());reference.setDevicePixelRatio(dpr);reference.fill(Qt::transparent);
                QPainter referencePainter(&reference);referencePainter.setRenderHints(painter.renderHints());
                referencePainter.translate(state_->resizeLayer.phase/dpr);drawSections(referencePainter);referencePainter.end();*verifySections=(reference==image);
            }
            // Blit on an integer physical pixel even on fractional Windows scaling.
            if(image.isNull())drawSections(painter);else painter.drawImage(-state_->resizeLayer.phase/dpr,image);
        }else{
            if(!final)layer.pixels={};
            drawSections(painter);
        }
        painter.restore();
        if(!final&&measureDragPaint){
            dragPaintTimings.insert("reused_section_layers",reusedSectionLayers);
            dragPaintTimings.insert("rasterized_section_layers",paintedSectionLayers);
            dragPaintTimings.insert("occluded_sections",occludeSections);
        }
        markDraw("view_overlay_and_sections_ms");
        // Paint comparison geometry above the straight control cage, below its handles.
        QVector<QPainterPath> beforePaths,afterPaths;
        const bool timed=!final&&measureDragPaint;
        QElapsedTimer stage;
        if(timed)stage.start();
        const auto mark=[&](const char* key){if(timed){dragPaintTimings.insert(QLatin1String(key),stage.nsecsElapsed()/1e6);stage.start();}};
        const bool comparing=!final&&!preview&&snapshot;
        const auto sectionsToDraw=state_->compareSections;
        if(comparing&&sectionsToDraw){
            const bool perspective=state_->projection==HullProjection::Perspective;
            const auto collect=[&](const fs::Section& s,QVector<QPainterPath>& out){
                if(sectionDotted(s.kind))return;
                for(qsizetype i=0;i<s.paths.size();++i){
                    const auto& samples=s.paths[i];
                    const auto sides=sectionSides(*snapshot,state_->sectionProjectionKind(),s.kind,samples);
                    const auto cubics=i<s.splines.size()?splineCubics(s.splines[i]):QVector<Cubic>{};
                    for(bool mirror:{false,true}){
                        if(mirror?!sides.second:!sides.first)continue;
                        auto pixel=[&](fs::Vec3 p){return project(mirror?mirrored(p):p);};
                        if(!cubics.isEmpty())out.append(projectCubics(cubics,pixel,perspective));
                        else if(!samples.isEmpty()){
                            QPainterPath path(pixel(samples.front()));
                            for(qsizetype j=1;j<samples.size();++j)path.lineTo(pixel(samples[j]));
                            out.append(std::move(path));
                        }
                    }
                }
            };
            for(const auto& pair:*sectionsToDraw){if(state_->compareSections)collect(pair.before,beforePaths);collect(pair.after,afterPaths);}
        }
        mark("comparison_sections_ms");
        const auto shell=comparing?state_->compareShell:DragShell{};
        const auto key=dragRasterKey(state_->cameraRevision,size(),dpr,painter.deviceTransform().map(QPointF{}));
        const auto phase=key.phase;
        const auto original=dragOriginalPen(),current=dragCurrentPen();
        std::shared_ptr<const DragShellRaster> cache;
        if(shell){
            cache=state_->shellPaint;
            if(timed&&cache)dragPaintTimings.insert("prepared_raster_key",cache->key.evidence());
            if(!cache||cache->source!=shell||!(cache->key==key)||!cache->complete()){
                cache=bakeDragShell(shell,state_->dragCamera(),key,cache,timed,false);
                // Captures at another origin use a scratch layer, without
                // evicting the window's three reusable layers mid-gesture.
                if(cache->complete()&&key==windowDragRasterKey(*this,state_->cameraRevision))state_->shellPaint=cache;
            }
            if(timed)for(auto it=cache->timings.begin();it!=cache->timings.end();++it)dragPaintTimings.insert(it.key(),it.value());
        }
        mark("shell_prepare_on_gui_ms");
        const auto drawComparison=[&]{
            if(!shell&&beforePaths.isEmpty()&&afterPaths.isEmpty())return;
            painter.save();painter.setBrush(Qt::NoBrush);
            if(cache&&!cache->context.isNull())painter.drawImage(-phase/dpr,cache->context);
            if(cache&&!cache->contextPaths.isEmpty()){
                strokeDragPaths(painter,QPen(QColor(255,255,255,155),2.4),cache->contextPaths);
                strokeDragPaths(painter,QPen(QColor(79,100,118),1.25),cache->contextPaths);
                strokeDragPaths(painter,mirrorNetPen(),cache->mirroredContextPaths);
            }
            if(shell&&!shell->edges.isEmpty())state_->paintedHull=true;
            if(timed&&cache)dragPaintTimings.insert("comparison_painted",true);
            if(cache&&!cache->current.isNull())painter.drawImage(-phase/dpr,cache->current);
            painter.setPen(current);
            for(const auto& path:afterPaths)painter.drawPath(path);
            if(cache){
                strokeDragPaths(painter,current,cache->currentPaths);
                strokeDragPaths(painter,dragMirroredCurrentPen(),cache->mirroredCurrentPaths);
            }
            if(cache&&!cache->original.isNull())painter.drawImage(-phase/dpr,cache->original);
            painter.setPen(original);for(const auto& path:beforePaths)painter.drawPath(path);
            if(cache)for(const auto& path:cache->originalPaths)painter.drawPath(path);
            painter.restore();
        };
        const auto drawAuxiliaryCurves=[&]{
            if(preview)return;
            const auto previewPoints=final?fs::curveEdit::PointPositions{}:state_->curvePreviewPositions();
            QHash<fs::EntityId,const fs::AuxiliaryCurve*> previewCurves;
            if(snapshot&&!previewPoints.isEmpty())
                for(const auto& curve:snapshot->controlCurves)
                    if(fs::curveEdit::affects(curve,previewPoints))previewCurves.insert(curve.id,&curve);
            const bool curveStroke=!final&&state_->gesture==State::Gesture::Stroke&&state_->moved&&isCurveSelection(state_->kind);
            const auto curveSelected=[&](fs::EntityId id,bool flow){
                const auto kind=flow?HullEntity::Flowline:HullEntity::Curve;
                return curveStroke ? state_->kind==kind&&state_->boxPreview.contains(id)
                                  : state_->entityKind==kind&&state_->entities.contains(id);
            };
            const auto curvePen=[&](fs::EntityId id,bool flow,QColor color){
                const bool selected=curveSelected(id,flow);
                const bool styled=state_->styledWireframe();
                const auto ink=palette||styled?state_->styledCurveColor(flow,palette):color;
                QPen pen(selected?highlightedInk:ink,
                         selected?2:styled?(flow?1.6:1.8):1,styled&&flow?Qt::DashLine:Qt::SolidLine);
                pen.setCosmetic(true);return pen;
            };
            const auto flowSource=[&](fs::Vec3 source){
                painter.setPen(QColor(65,65,65));painter.setBrush(Qt::white);painter.drawEllipse(project(source),3,3);
                if(snapshot->bothSides&&state_->projection!=HullProjection::Profile)painter.drawEllipse(project(mirrored(source)),3,3);
            };
            state_->prepareCurvePaths(final);
            for(int i=0;i<data->curves.size();++i){const auto& c=data->curves[i];if(!state_->curveVisible(c))continue;
                if(!c.marker&&editMotion&&editMotion->contains({c.flow?-1:0,c.id}))continue;
                if(!c.marker&&!c.flow)if(const auto* curve=previewCurves.value(c.id)){
                    const auto basis=fs::presentation::splineCubics(curve->spline);
                    const auto cubics=fs::curveEdit::preview(*curve,*snapshot,previewPoints,basis);
                    if(comparing&&((state_->gesture==State::Gesture::Move&&state_->moved)||state_->compareSections)){
                        beforePaths.append(state_->projectEditCurve(basis));afterPaths.append(state_->projectEditCurve(cubics));continue;
                    }
                    painter.setPen(curvePen(c.id,false,c.color));painter.setBrush(Qt::NoBrush);
                    painter.drawPath(state_->projectEditCurve(cubics));continue;
                }
                painter.save();painter.setTransform(state_->curvePathTransform,true);
                const auto referenceInk=palette?QColor::fromRgb(palette->lines.reference):c.color;
                auto pen=c.marker?QPen(referenceInk,1):curvePen(c.id,c.flow,c.color);
                pen.setCosmetic(true);
                painter.setPen(pen);painter.setBrush(Qt::NoBrush);painter.drawPath(state_->curvePaths[i].path);painter.restore();
                if(!c.marker&&!c.flow&&state_->entityKind==HullEntity::Curve&&state_->entities.contains(c.id)&&snapshot->showCurvature&&!state_->fillVisible){
                    if(!data->curveCombs.contains(c.id)){
                        QVector<CombPoint> comb;
                        for(const auto& curve:snapshot->controlCurves)if(curve.id==c.id){try{comb=curvatureComb(curve.spline,snapshot->precision);}catch(const std::exception&){++data->curvatureErrors;}break;}
                        data->curveCombs.insert(c.id,std::move(comb));++data->curvatureBuilds;
                    }
                    for(bool mirror:{false,true}){if(mirror&&(!snapshot->bothSides||state_->projection==HullProjection::Profile))continue;
                        auto pixel=[&](fs::Vec3 p){p=state_->controlPosition(p);return project(mirror?mirrored(p):p);};QPolygonF tips;QVector<QLineF> ribs;
                        for(const auto& sample:data->curveCombs[c.id]){auto tip=pixel(combTip(sample,float(snapshot->curvatureScale)));tips.append(tip);if(sample.rib)ribs.append({pixel(sample.base),tip});}
                        painter.save();painter.setPen(QPen(sourceColor(snapshot->curvatureColor),1));painter.drawLines(ribs);painter.drawPolyline(tips);painter.restore();
                    }
                }
                if(c.hasSource)flowSource(c.source);
            }
            if(snapshot&&editMotion)for(const auto& [key,tracks]:editMotion->tracks()){
                if(key.kind>0)break;
                const bool flow=key.kind<0;
                if(flow?!snapshot->showFlowlines:!snapshot->showControlCurves)continue;
                for(const auto& track:tracks){
                    auto shape=fs::curveEdit::Motion::sample(track,editProgress);
                    if(shape.opacity<=0)continue;
                    auto cubics=std::move(shape.cubics);
                    if(!flow)if(const auto* curve=previewCurves.value(key.id))
                        cubics=fs::curveEdit::preview(*curve,*snapshot,previewPoints,cubics);
                    if(cubics.isEmpty())continue;
                    painter.save();painter.setOpacity(shape.opacity);
                    painter.setPen(curvePen(key.id,flow,shape.color));painter.setBrush(Qt::NoBrush);
                    painter.drawPath(state_->projectEditCurve(cubics));
                    if(flow){
                        auto source=cubics.front().front();
                        if(state_->splitBody()&&source.x<fs::presentation::splitLocation(*snapshot))source.y=-source.y;
                        flowSource(source);
                    }
                    painter.restore();
                }
            }
        };
        const bool styledWireframe=state_->styledWireframe();
        if(!styledWireframe)drawAuxiliaryCurves();
        if(snapshot&&snapshot->showNormals&&!preview&&state_->entityKind==HullEntity::Face&&!state_->entities.isEmpty())
            state_->drawSelectedNormals(painter,rect(),dpr,final);
        mark("selected_normals_ms");
        const auto color=state_->outlineColor(palette);
        const auto& resize=state_->resizeWire;
        const State::ResizeWire::Raster* wire=nullptr;
        QPointF wireOrigin;
        if(!final&&!shellFocus&&!preview&&!state_->fillVisible&&!state_->releasedCreases&&
           resize.rendered.valid()&&resize.source.lock()==data&&resize.creaseColor==color){
            const auto key=dragRasterKey(state_->cameraRevision,size(),dpr,painter.deviceTransform().map(QPointF{}));
            if(resize.key==key){
                wire=&resize.rendered.get();
                wireOrigin=-key.phase/dpr;
            }
        }
        if (!state_->fillVisible && !preview) {
            bool painted=false;
            if(wire&&!wire->creases.isNull()){
                painter.drawImage(wireOrigin,wire->creases);
                state_->paintedHull|=wire->creasesVisible;
                painted=true;
            }
            if(!painted){
                const bool released=!final&&state_->releasedCreases.has_value();
                const auto creaseLines=[&]{
                    const auto camera=state_->dragCamera();
                    const QRectF clip=QRectF(rect()).adjusted(-1,-1,1,1);
                    auto lines=projectCreases(released?*state_->releasedCreases:data->surfaceCreases,camera,clip);
                    if(!released&&camera.mirror)lines+=projectCreases(data->mirroredSurfaceCreases,camera,clip);
                    return lines;
                };
                const auto paintCreases=[&](QPainter& target){
                    const auto lines=creaseLines();
                    if(lines.isEmpty())return false;
                    target.save();
                    if(shellFocus)target.setOpacity(.27);
                    target.setPen(QPen(color,1));
                    target.drawLines(lines);
                    target.restore();
                    return true;
                };
                const bool retainCreases=!final&&!released&&(shellFocus||state_->gesture==State::Gesture::Move||
                    !state_->pendingPointPositions.isEmpty()||state_->entrance.active());
                if(retainCreases&&key.usable()){
                    auto& layer=state_->dragCreaseLayers[shellFocus?1:0];
                    if(layer.source.lock()!=data||!(layer.key==key)||layer.color!=color){
                        layer={data,key,color,QImage(key.pixels,QImage::Format_ARGB32_Premultiplied),false};
                        if(!layer.image.isNull()){
                            layer.image.setDevicePixelRatio(dpr);
                            layer.image.fill(Qt::transparent);
                            QPainter target(&layer.image);
                            target.setRenderHints(painter.renderHints());
                            target.translate(phase/dpr);
                            layer.visible=paintCreases(target);
                        }
                    }
                    if(!layer.image.isNull()){
                        if(layer.visible){
                            painter.drawImage(-phase/dpr,layer.image);
                            state_->paintedHull=true;
                        }
                        painted=true;
                    }
                }
                if(!painted&&paintCreases(painter))state_->paintedHull=true;
            }
        }
        // The annotation collision pass uses the same unmirrored screen edges and
        // points as the control net. Collect them once, in original model order.
        QVector<QLineF> labelEdges;
        QVector<QPointF> labelPoints;
        const bool collectObstacles=state_->controlNetVisible&&!preview&&snapshot&&snapshot->overlay.present&&
            (final||state_->entrance.textOpacity(false)>0);
        mark("auxiliary_curves_ms");
        if(!state_->controlNetVisible){
            if(styledWireframe)drawAuxiliaryCurves();
            drawComparison();
        }
        bool paintOnly=false;
        if(state_->deviceDetail){
            if(const auto& hull=state_->environment){
                painter.save();
                painter.setOpacity(state_->environmentScope==2?.65:.35);
                painter.setPen(QPen(studioColor(0x47737b),1));
                for(const auto& e:hull->edges){
                    auto* a=hull->point(e.a);auto* b=hull->point(e.b);
                    if(!a||!b)continue;
                    auto line=[&](fs::Vec3 x,fs::Vec3 y){
                        const auto u=state_->projectPoint(x),v=state_->projectPoint(y);
                        if(u.reciprocalW<1e4&&v.reciprocalW<1e4)painter.drawLine(u.pixel,v.pixel);
                    };
                    auto x=a->position,y=b->position;
                    line(x,y);
                    if(hull->bothSides&&(x.y||y.y)){x.y=-x.y;y.y=-y.y;line(x,y);}
                }
                state_->equipmentAt(&painter,{},false,true);
                painter.restore();
            }
            if(!final&&state_->liveDeck){
                // A clipped span may gain or lose vertices. Suppress the old
                // control net and draw the new topology in the same camera.
                paintOnly=true;
                painter.save();
                const double factor=1./fs::arr::metres(*snapshot);
                painter.setBrush(QColor(44,159,158,92));
                painter.setPen(QPen(state_->meshEdgeColor(palette),1.3));
                QPolygonF poly;
                for(const auto& face:state_->liveDeck->displayFaces){
                    poly.clear();
                    for(const auto& v:face.vertices)poly<<project(fs::mount::mul(v,factor));
                    painter.drawPolygon(poly);
                }
                painter.restore();
            }else if(state_->kind==HullEntity::Equipment&&!snapshot->arrangement.isEmpty()){
                paintOnly=true;
                state_->equipmentAt(&painter,{},final);
            }else{
            // Paint from the live control positions, including the in-progress drag.
            painter.save();
            painter.setPen(Qt::NoPen);
            const auto types=snapshot->arrangement["types"].toObject();
            const auto colors=types.isEmpty()?QVector<QColor>{}:fs::arr::faceColors(types.constBegin().value().toObject(),snapshot->faces.size());
            if(colors.isEmpty()){
                painter.setBrush(QColor(44,159,158,92));
                QPolygonF poly;
                for(const auto& face:data->faces){
                    poly.clear();
                    for(int i:face.points)poly<<project(state_->displayedPosition(data->points[i],final));
                    painter.drawPolygon(poly);
                }
            }else{
                paintOnly=state_->kind==HullEntity::Face;
#include "device_surface.inc"
            }
            painter.restore();
            }
        }
        if(state_->controlNetVisible&&!paintOnly) {
        const QRectF clip=QRectF(rect()).adjusted(-8,-8,8,8);
        const auto edgeColor=state_->meshEdgeColor(palette);
        if(wire&&!wire->net.isNull()&&!cache&&state_->gesture==State::Gesture::None&&state_->pendingPointPositions.isEmpty()&&
           resize.edgeColor==edgeColor){
            labelPoints=wire->points;
            if(collectObstacles)labelEdges=wire->obstacles;
            painter.drawImage(wireOrigin,wire->net);
            state_->paintedHull|=wire->netVisible;
        }else{
        const auto paintNet=[&](QPainter& painter,QVector<QPointF>& labelPoints,QVector<QLineF>& labelEdges,
                                bool keepObstacles){
        if(keepObstacles)labelEdges.reserve(data->edges.size());
        QVector<QLineF> edges,creases,mirrors;
        ControlEdgeStrokes styledEdges,styledMirrors;
        labelPoints.reserve(data->points.size());
        for(const auto& point:data->points)labelPoints.append(project(state_->controlPosition(state_->displayedPosition(point,final))));
        if(!styledWireframe){edges.reserve(data->edges.size());creases.reserve(data->edges.size()/3);}
        for (const auto& edge:data->edges) {
            // Only the full mouse comparison substitutes the display grid.
            if(cache&&cache->edges.contains({std::min(edge.a,edge.b),std::max(edge.a,edge.b)}))continue;
            auto a=state_->displayedPosition(data->points[edge.ia],final);
            auto b=state_->displayedPosition(data->points[edge.ib],final);
            if(preview){auto span=std::max(1e-6,snapshot->maximum.x-snapshot->minimum.x);auto t=std::clamp(state_->entrance.previewFraction()*1.6-((a.x+b.x)*.5-snapshot->minimum.x)/span*.6,0.,1.);t=1-(1-t)*(1-t);if(t<=0)continue;b={a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t};}
            const auto appendLine=[&](QLineF line){
                if(keepObstacles)labelEdges.append(line);
                if(!clip.intersects(QRectF(line.p1(),line.p2()).normalized().adjusted(-1,-1,1,1)))return;
                if(styledWireframe)styledEdges.add(edge,line);
                else (edge.crease?creases:edges).append(line);
            };
            if(!preview&&!state_->splitBody())appendLine({labelPoints[edge.ia],labelPoints[edge.ib]});
            else for(const auto& span:state_->controlSegments(a,b))appendLine({project(span[0]),project(span[1])});
            if (edge.mirror && (a.y!=0 || b.y!=0)) {
                const QLineF mirror(project(mirrored(a)),project(mirrored(b)));
                if (clip.intersects(QRectF(mirror.p1(),mirror.p2()).normalized().adjusted(-1,-1,1,1))){
                    if(styledWireframe)styledMirrors.add(edge,mirror);
                    else mirrors.append(mirror);
                }
            }
        }
        painter.save();
        if(styledWireframe)styledMirrors.paint(painter,state_->wireEdgeStyles(palette,true));
        else{
            painter.setPen(mirrorNetPen(palette));
            painter.drawLines(mirrors);
        }
        if(shellFocus)painter.setOpacity(.3);
        const auto hasVisibleLine=[](const QVector<QLineF>& lines){return std::any_of(lines.begin(),lines.end(),[](const auto& line){return line.length()>=1.;});};
        const bool visible=styledEdges.visible||styledMirrors.visible||
            hasVisibleLine(edges)||hasVisibleLine(creases)||hasVisibleLine(mirrors);
        if(styledWireframe)styledEdges.paint(painter,state_->wireEdgeStyles(palette));
        else{
            if(!state_->studio){painter.setPen(QPen(QColor(255,255,255,155),2.5));painter.drawLines(edges);painter.drawLines(creases);}
            painter.setPen(QPen(edgeColor,state_->studio?1.3:0.95));painter.drawLines(edges);
            if(!state_->studio)painter.setPen(QPen(edgeColor,1.3));
            painter.drawLines(creases);
        }
        painter.restore();
        return visible;
        };
        auto& layer=state_->entranceNet;
        const bool retainNet=!final&&!preview&&state_->entrance.active()&&data->edges.size()>=2048&&
            !cache&&!shellFocus&&state_->gesture==State::Gesture::None&&state_->pendingPointPositions.isEmpty()&&key.usable();
        if(retainNet){
            const std::array<QColor,3> colors{edgeColor,mirrorNetPen(palette).color(),
                                            palette?QColor::fromRgb(palette->lines.crease):QColor(0xAC4A00)};
            if(layer.source.lock()!=data||!(layer.key==key)||layer.colors!=colors||layer.styled!=styledWireframe){
                layer={};
                layer.source=data;layer.key=key;layer.colors=colors;layer.styled=styledWireframe;
                layer.pixels=QImage(key.pixels,QImage::Format_ARGB32_Premultiplied);
                if(!layer.pixels.isNull()){
                    layer.pixels.setDevicePixelRatio(dpr);layer.pixels.fill(Qt::transparent);
                    QPainter target(&layer.pixels);
                    target.setRenderHints(painter.renderHints());target.translate(key.phase/dpr);
                    layer.visible=paintNet(target,layer.points,layer.obstacles,true);
                }
            }
        }
        if(retainNet&&!layer.pixels.isNull()){
            labelPoints=layer.points;
            if(collectObstacles)labelEdges=layer.obstacles;
            painter.drawImage(-key.phase/dpr,layer.pixels);
            state_->paintedHull|=layer.visible;
        }else state_->paintedHull|=paintNet(painter,labelPoints,labelEdges,collectObstacles);
        }
        if(styledWireframe)drawAuxiliaryCurves();
        drawComparison();
        state_->drawControlPointMarkers(painter,rect(),labelPoints,final,true);
        }
        mark("control_net_and_composition_ms");
        if(!preview&&snapshot&&snapshot->overlay.present){
            LabelLayout exportLayout;auto& layout=final?exportLayout:state_->labels;
            layout.begin(QRectF(rect()).adjusted(3,3,-3,-3),state_->frameTime,!final&&state_->animations);
            const bool showText=final||state_->entrance.textOpacity(false)>0;
            bool obstaclesReady=false;
            const auto prepareObstacles=[&]{
                if(obstaclesReady)return;
                obstaclesReady=true;
                const int r=snapshot->overlay.pointSize+3;
                for(auto at:std::as_const(labelPoints))layout.reserve(QRectF(at-QPointF(r,r),QSizeF(2*r+1,2*r+1)));
                for(const auto& edge:std::as_const(labelEdges))layout.segment(edge);
            };
            painter.setFont(annotationFont);QFontMetricsF metrics(annotationFont);QJsonArray evidence;
            auto annotation=[&](const Annotation& a){
                if(!showText)return;
                prepareObstacles();
                auto size=notation::size(a.text,annotationFont);auto placed=layout.place(a.key,a.text,a.anchor,a.preferred,size,a.kind);
                if(!placed.visible)return;
                const bool numeric=!a.text.isEmpty()&&(a.text[0].isDigit()||a.text[0]=='-'||a.text[0]=='+');
                painter.save();painter.setOpacity((shellFocus?.22:1.)*(final?1:state_->entrance.textOpacity(numeric)));painter.setPen(a.color);
                if(a.symbol){painter.setBrush(Qt::white);painter.drawEllipse(a.anchor,4,4);painter.setBrush(Qt::black);painter.drawPie(QRectF(a.anchor-QPointF(4,4),QSizeF(8,8)),0,90*16);painter.drawPie(QRectF(a.anchor-QPointF(4,4),QSizeF(8,8)),180*16,90*16);}
                if(a.kind==LabelKind::Point){auto end=QPointF(std::clamp(a.anchor.x(),placed.clip.left(),placed.clip.right()),std::clamp(a.anchor.y(),placed.clip.top(),placed.clip.bottom()));if(QLineF(a.anchor,end).length()>=28)painter.drawLine(a.anchor,end);}
                auto clip=placed.clip;if(!final)clip=clip.intersected(QRectF(placed.position,QSizeF(size.width()*state_->entrance.textFraction(numeric),size.height())));
                painter.setClipRect(clip);notation::drawBaseline(painter,placed.position+QPointF(0,metrics.ascent()),a.text);painter.restore();
                evidence.append(QJsonObject{{"key",a.key},{"text",a.text},{"rect",QJsonArray{placed.clip.x(),placed.clip.y(),placed.clip.width(),placed.clip.height()}},{"anchor",QJsonArray{a.anchor.x(),a.anchor.y()}}});
            };
            for(const auto& a:overlay.labels)if(a.kind==LabelKind::Named)annotation(a);
            if(state_->controlNetVisible&&!state_->fillVisible){
                for(const auto& group:snapshot->pointGroups){
                    if(group.points.isEmpty()||group.name.isEmpty())continue;
                    fs::Vec3 center{};int count=0;bool selected=false;
                    for(auto id:group.points){auto at=data->pointIndices.constFind(id);if(at==data->pointIndices.cend())continue;
                        const auto p=state_->displayedPosition(data->points[*at],final);center.x+=p.x;center.y+=p.y;center.z+=p.z;++count;selected|=state_->selection.contains(id);}
                    if(!count)continue;center.x/=count;center.y/=count;center.z/=count;
                    const auto at=project(state_->controlPosition(center));const auto color=selected?highlightedInk:annotationInk;
                    painter.setPen(color);painter.setBrush(Qt::NoBrush);painter.drawEllipse(at,2,2);painter.drawEllipse(at,4,4);
                    annotation({"group:"+QString::number(group.index),group.name,at,at+QPointF(6,3),color,LabelKind::Point,false});
                }
            }
            if(state_->controlNetVisible||state_->coordinateAxis){
                // Selected points claim coincident labels first, without copying
                // and sorting the control net on every animation frame.
                if(showText)for(bool selected:{true,false})for(const auto& p:data->points){
                    if(!final&&state_->undoingPlacements.contains(p.id))continue;
                    if((p.name.isEmpty()&&!state_->coordinateAxis)||state_->selection.contains(p.id)!=selected)continue;
                    const auto v=state_->displayedPosition(p,final);
                    const auto at=state_->controlNetVisible?labelPoints[&p-data->points.constData()]:
                        project(state_->controlPosition(v));
                    if(!rect().contains(at.toPoint())||(!final&&!state_->entrance.pointVisible(at.x())))continue;
                    QString text=p.name;if(state_->coordinateAxis){text=QString::number(state_->coordinateAxis==1?v.x:state_->coordinateAxis==2?v.y:v.z,'f',3);if(!layout.claim(at,text))continue;}
                    if(text.isEmpty())continue;
                    annotation({"point:"+QString::number(p.id),text,at,at+QPointF(snapshot->overlay.pointSize+4,3),selected?highlightedInk:annotationInk,LabelKind::Point,false});
                }
            }
            for(const auto& a:overlay.labels)if(a.kind!=LabelKind::Named)annotation(a);
            state_->evidence={{"labels",evidence},{"grid_lines",overlay.grid.size()},{"wave_lines",overlay.wave.size()},{"graph_builds",state_->graph.buildCount()},{"axis",state_->coordinateAxis},{"animation_active",state_->entrance.active()}};
        }
        } // normal hull rendering
        const auto& selectedPoints=state_->gesture==State::Gesture::Box?state_->boxPreview:state_->selection;
        if(!state_->controlNetVisible&&!selectedPoints.isEmpty())
            state_->drawControlPointMarkers(painter,rect(),{},final,false);
        markDraw("wire_and_labels_ms");
        const bool stroking=!final&&state_->gesture==State::Gesture::Stroke&&state_->moved;
        const auto& selectedInk=stroking?state_->boxPreview:state_->entities;
        const auto inkKind=stroking?state_->kind:state_->entityKind;
        if(!selectedInk.isEmpty()&&usesControlSelectionInk(inkKind)){
            painter.save();painter.setRenderHint(QPainter::Antialiasing,true);
            if(inkKind==HullEntity::Edge){
                state_->drawSelectedEdges(painter,selectedInk,final,stroking,size(),dpr);
            }else state_->drawSelectedFaces(painter,selectedInk,final,stroking,rect(),dpr);
            painter.restore();
        }
        markDraw("selection_ink_ms");
        if(!final&&!state_->plateDiagnosticFaces.isEmpty()&&snapshot->documentId==state_->plateDiagnosticDocument&&
           snapshot->revision==state_->plateDiagnosticRevision){
            painter.save();
            painter.setPen(QPen(QColor(189,100,11),2));
            painter.setBrush(QColor(246,155,41,75));
            for(const auto& face:state_->plateDiagnosticFaces){
                if(!snapshot->bothSides&&std::all_of(face.begin(),face.end(),[](auto p){return p.y<0;}))continue;
                for(const auto& part:state_->controlPolygons(face)){
                    QPolygonF polygon;
                    for(auto point:part)polygon.append(project(point));
                    painter.drawPolygon(polygon);
                }
            }
            painter.restore();
        }
        if(stroking){painter.save();painter.setBrush(Qt::NoBrush);painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(Qt::white,3));painter.drawPolyline(state_->stroke);
            painter.setPen(QPen(controlSelectionInk,1.6,Qt::DashLine));painter.drawPolyline(state_->stroke);painter.restore();}
        if (state_->gesture==State::Gesture::Box && state_->moved) {
            painter.setPen(QPen(QColor(36,106,175),1,Qt::DashLine));
            painter.setBrush(QColor(36,106,175,28));
            painter.drawRect(QRectF(state_->press,state_->last).normalized());
        }
        state_->evidence.insert("curvature_builds",data->curvatureBuilds);state_->evidence.insert("curvature_errors",data->curvatureErrors);
        state_->evidence.insert("both_sides",snapshot->bothSides);state_->evidence.insert("split_body",state_->splitBody());
        state_->evidence.insert("show_control_curves",snapshot->showControlCurves);
        state_->evidence.insert("show_flowlines",snapshot->showFlowlines);
        state_->evidence.insert("show_markers",snapshot->showMarkers);
        state_->evidence.insert("auxiliary_path_builds",state_->curvePathBuilds);state_->evidence.insert("auxiliary_curves",data->curves.size());
    }
    if(!paintedPanScene&&!final&&state_->inside.mode&&state_->snapshot&&!state_->stationX){
        auto shade=state_->canvasColor(palette);
        shade.setAlpha(state_->inside.mode==1?190:255);painter.fillRect(rect(),shade);
    }
    // Keep the surroundings before compositing equipment. A placement
    // changes depth ordering among devices but leaves this background intact.
    if(!final&&painter.device()==&state_->viewFrame.pixels&&!state_->mountProbe.id.isEmpty()&&
       !state_->mountZoomFinish.isActive()&&property("objectOrbitScope").isValid())
        state_->viewFrame.hull=state_->viewFrame.pixels.copy();
    if(!paintedPanScene&&!state_->deviceDetail)state_->equipmentAt(&painter,{},final);
    if(!final&&!state_->objectBox.isEmpty()){
        painter.save();painter.setPen(QPen(QColor("#167966"),1,Qt::DashLine));
        painter.setBrush(QColor(40,160,123,36));painter.drawRect(state_->objectBox);painter.restore();
    }
    if(!final){
        painter.save();painter.setClipRect(rect());painter.setRenderHint(QPainter::Antialiasing,true);
        for(const auto& hover:state_->hoverMotion)if(hover.alpha>.001){
            if(hover.kind==state_->entityKind&&usesControlSelectionInk(hover.kind)&&state_->entities.contains(hover.id))continue;
            painter.setOpacity(hover.alpha);
            paintControlHover(painter,state_->interactionShape(hover.kind,hover.id),
                              hover.kind==HullEntity::Point,hover.kind==HullEntity::Face);
        }
        const double pulse=std::clamp(1-double(interactionTime()-state_->emphasizedAt)/240.,0.,1.);
        if(pulse>0){
            const auto kind=state_->emphasizedKind;
            const auto selectedWidth=kind==HullEntity::Face?controlFaceSelectionWidth:controlEdgeSelectionWidth;
            const auto pen=usesControlSelectionInk(kind)?controlSelectionPen(controlSelectionInk,selectedWidth+1.4*pulse):
                QPen(QColor("#e49335"),2+2*pulse,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);
            painter.setOpacity(pulse);painter.setPen(pen);painter.setBrush(Qt::NoBrush);
            for(auto id:state_->emphasized)painter.drawPath(state_->interactionShape(kind,id));
        }
        painter.restore();
    }
    painter.setRenderHint(QPainter::Antialiasing,false);
    if(!final&&backgroundData&&backgroundData->visible&&state_->backgroundMode==BackgroundMode::Frame){
        painter.setPen(QPen(Qt::yellow,3,Qt::DashLine));painter.setBrush(Qt::NoBrush);painter.drawRect(backgroundData->targetRect(project({}),state_->scale));
    }
    if(!state_->studio&&!state_->deviceDetail){
        auto titleFont=QApplication::font();titleFont.setPointSizeF(std::max(11.,titleFont.pointSizeF()));
        titleFont.setWeight(QFont::Normal);
        titleFont.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias|QFont::PreferQuality));
        const auto title=projectionLabel();
        const QRect titleRect(12,0,width()-24,std::max(32,QFontMetrics(titleFont).height()+12));
        painter.save();painter.setRenderHint(QPainter::TextAntialiasing,true);painter.setFont(titleFont);
        painter.setPen(QColor(44,57,68));
        painter.drawText(titleRect,Qt::AlignLeft|Qt::AlignVCenter,title);painter.restore();
        state_->evidence.insert("projection_title_text",title);
        state_->evidence.insert("projection_title_text_width",QFontMetricsF(titleFont).horizontalAdvance(title));
        state_->evidence.insert("projection_title_available_width",titleRect.width());
        state_->evidence.insert("projection_title_rect",QJsonArray{titleRect.x(),titleRect.y(),titleRect.width(),titleRect.height()});
    }
    if(!deferFaceLegend){
        state_->drawShadeLegend(painter,rect(),final);
        state_->drawWireLegend(painter,rect(),final,!final&&painter.device()==this);
        painter.setPen(QColor(215,222,228));painter.setBrush(Qt::NoBrush);
        painter.drawRect(rect().adjusted(0,0,-1,-1));
    }
}

void HullView::paintEvent(QPaintEvent* event) {
    state_->passiveDragPaint.stop();
    QElapsedTimer timer;timer.start();state_->frameTime=state_->clock.elapsed();state_->entrance.beginFrame(state_->frameTime,width());
    state_->paintedHull=false;
    state_->legendBounds={};
    state_->edgeLegendRects={};
    state_->legendTextHeight=0;
    QPainter painter(this);
    const auto dpr=devicePixelRatioF();
    auto& frame=state_->viewFrame;
    const bool mounting=state_->mountActive();
    if(mounting&&(frame.light!=state_->lightRevision||frame.sections!=state_->sectionVisible||
                  frame.fill!=state_->fillVisible||frame.grid!=state_->gridVisible))frame={};
    if(!mounting||(!state_->mountCameraDragging()&&!state_->mountZoomFinish.isActive()&&!state_->cameraMotion.active))
        state_->movingSections={};
    const bool paired=mounting&&!state_->mountProbe.preview.isEmpty()&&property("objectOrbitScope").isValid();
    const bool placement=paired&&state_->mountStepChanged&&!frame.hull.isNull();
    const bool panning=state_->gesture==State::Gesture::Pan&&state_->fillVisible&&
                       (state_->denseSurface()||mounting);
    const bool overlayOnly=mounting&&(state_->gesture==State::Gesture::PendingRotate||
        state_->mountStepChanged||(paired&&state_->gesture==State::Gesture::None&&!frame.hull.isNull())||
        (!state_->mountHoverDirty.isEmpty()&&
        event->region().subtracted(state_->mountHoverDirty).isEmpty()));
    state_->mountStepChanged=false;
    state_->mountHoverDirty={};
    const auto key=dragRasterKey(state_->cameraRevision,size(),dpr,painter.deviceTransform().map(QPointF{}));
    const auto drawFrameChrome=[&]{
        if(state_->inspection==State::Inspection::Faces)state_->legendBounds=state_->drawInspection(painter,rect(),false);
        else {
            state_->drawShadeLegend(painter,rect(),false);
            state_->drawWireLegend(painter,rect(),false,true);
        }
        painter.setPen(QColor(215,222,228));painter.setBrush(Qt::NoBrush);
        painter.drawRect(rect().adjusted(0,0,-1,-1));
    };
    // Hover repaints only the old and new highlights. The retained frame
    // excludes the mount overlay, including its transient hover highlight.
    const bool reuseOverlay=overlayOnly&&frame.revision==state_->cameraRevision&&frame.viewport==size()&&
        frame.pixels.size()==key.pixels&&frame.phase==key.phase;
    const bool zooming=mounting&&state_->mountZoomFinish.isActive()&&frame.zoomRevision==state_->cameraRevision&&
        state_->scale<=frame.scale*1.6&&frame.pixels.size()==key.pixels;
    if((state_->dividerDragging||panning||reuseOverlay||zooming)&&state_->display&&frame.source.lock()==state_->snapshot&&
       frame.display.lock()==state_->display&&!frame.pixels.isNull()&&
       frame.pixels.devicePixelRatio()==dpr){
        const double ratio=state_->scale/frame.scale;
        const auto start=state_->offset-(frame.offset+frame.phase/dpr)*ratio;
        const QRectF target(start,QSizeF(frame.pixels.size())*(ratio/dpr));
        // If a panned or zoomed view exposes hull outside the retained frame,
        // paint the new viewport instead of showing a clipped mesh.
        const auto visibleHull=state_->projectedMeshBounds().adjusted(-8,-8,8,8).intersected(QRectF(rect()));
        // A camera zoom can reuse the scene only when the entire new view
        // was already covered. Draw the markers at the new projection below.
        const bool covered=zooming?target.contains(QRectF(rect())):visibleHull.isEmpty()||target.contains(visibleHull);
        if(reuseOverlay||covered){
            if(reuseOverlay&&placement){
                // Keep the untouched hull across successive drafts. Recompose
                // equipment in depth order so the previous ghost cannot remain
                // in the frame used by a subsequent pan or zoom.
                QPainter scene(&frame.pixels);
                scene.setFont(painter.font());
                scene.setCompositionMode(QPainter::CompositionMode_Source);
                scene.drawImage(QPointF(),frame.hull);
                scene.setCompositionMode(QPainter::CompositionMode_SourceOver);
                scene.translate(frame.phase/dpr);
                state_->equipmentAt(&scene);
            }
            if(reuseOverlay)painter.drawImage(-key.phase/dpr,frame.pixels);
            else if(panning&&ratio==1.){
                // Pan by a whole physical pixel to use a direct blit. The
                // selection overlay is projected independently at full precision.
                const auto origin=QPointF((start*dpr).toPoint())/dpr;
                const auto uncovered=QRegion(rect()).subtracted(QRegion(QRectF(origin,frame.pixels.deviceIndependentSize()).toAlignedRect().adjusted(1,1,-1,-1)));
                for(const auto& patch:uncovered)painter.fillRect(patch,state_->canvasColor(state_->reviewPalette()));
                painter.drawImage(origin,frame.pixels);
            }else{
                painter.fillRect(rect(),state_->canvasColor(state_->reviewPalette()));
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.drawImage(target,frame.pixels);
            }
            state_->drawMount(painter,rect());
            drawFrameChrome();
            state_->placeEdgeLegendButtons();
            if(panning)++state_->panFrameReuses;
            if(state_->dividerDragging)++state_->dividerFrameReuses;
            state_->entrance.endFrame();
            lastPaintMs=timer.nsecsElapsed()/1e6;++paintCount;
            if(zooming&&onHullFrame)onHullFrame();
            return;
        }
    }
    if(measureDragPaint)dragPaintTimings={{"paint_raster_key",dragRasterKey(state_->cameraRevision,size(),dpr,
        painter.deviceTransform().map(QPointF{})).evidence()}};
    const bool awaitingPick=!state_->mountProbe.id.isEmpty()&&state_->mountProbe.preview.isEmpty()&&
        property("objectOrbitScope").isValid();
    const bool capture=(state_->mountPicking()||paired||awaitingPick||
                       (!measureDragPaint&&property("studio_view_divider_preview").toBool()&&state_->wantsDividerPreview()))&&
                       state_->gesture==State::Gesture::None&&
                       !state_->entrance.active()&&!state_->cameraMotion.active&&!state_->precise&&
                       !state_->previewSections&&state_->pendingPointPositions.isEmpty();
    const auto drawFrame=[&](QPainter& target,bool deferLegend){
        draw(target,dpr,false,false,nullptr,deferLegend);drawTransform(target);
        for(const auto& pending:state_->pendingPlacements){
            if(state_->stationX&&pending.x!=*state_->stationX)continue;
            const auto at=project(state_->controlPosition(pending));
            target.save();target.setRenderHint(QPainter::Antialiasing);target.setPen(QPen(Qt::white,2));
            target.setBrush(QColor(27,126,106));target.drawEllipse(at,4.5,4.5);target.restore();
        }
    };
    if(capture&&key.usable()){
        frame.hull={};frame.viewport=size();
        if(frame.pixels.size()!=key.pixels)frame.pixels=QImage(key.pixels,QImage::Format_ARGB32_Premultiplied);
        if(!frame.pixels.isNull()){
            frame.pixels.setDevicePixelRatio(dpr);frame.pixels.fill(Qt::transparent);
            QPainter target(&frame.pixels);target.setFont(painter.font());target.translate(key.phase/dpr);
            drawFrame(target,true);target.end();
            frame.source=state_->snapshot;frame.display=state_->display;frame.offset=state_->offset;frame.phase=key.phase;
            frame.scale=state_->scale;frame.revision=state_->cameraRevision;frame.zoomRevision=frame.revision;
            frame.light=state_->lightRevision;frame.sections=state_->sectionVisible;
            frame.fill=state_->fillVisible;frame.grid=state_->gridVisible;
            painter.drawImage(-key.phase/dpr,frame.pixels);
            drawFrameChrome();
        }else drawFrame(painter,false);
    }else{
        if(!state_->dividerDragging&&!panning)frame={};
        drawFrame(painter,false);
    }
    state_->drawMount(painter,rect());
    state_->entrance.endFrame();
    state_->placeEdgeLegendButtons();
    if(!state_->entrance.active()){state_->entranceSections.pixels={};state_->entranceNet={};}
    if(state_->curveEditMotion&&!state_->curveEditMotion->active())setCurveEditMotion({});
    if((state_->entrance.active()||state_->labels.animating())&&!state_->entrance.frozen()){
        if(!state_->timer.isActive())state_->timer.start();
    }else state_->timer.stop();
    if(onDragRasterTargetChanged){
        const auto target=state_->snapshot&&state_->inspection==State::Inspection::Off
            ?std::optional{windowDragRasterKey(*this,state_->cameraRevision)}:std::nullopt;
        if(!(target==state_->observedDragTarget)){
            state_->observedDragTarget=target;onDragRasterTargetChanged();
        }
    }
    lastPaintMs=timer.nsecsElapsed()/1e6;++paintCount;
    if(state_->snapshot&&(!state_->entrance.preview()||state_->entrance.lineFraction()>0)&&onHullFrame)onHullFrame();
    if(state_->paintedHull&&onHullVisibleFrame)onHullVisibleFrame();
}
void HullView::setViewDividerDragging(bool dragging){
    if(dragging){
        state_->dividerDragging=state_->wantsDividerPreview();
        state_->shadedDividerDragging=state_->fillVisible&&state_->display&&
            !state_->display->mesh.triangles.isEmpty()&&!state_->entrance.active()&&!state_->cameraMotion.active;
        if(state_->fillRevision==state_->cameraRevision)state_->fillResizeRevision=state_->cameraRevision;
        if(state_->viewFrame.revision!=state_->cameraRevision)state_->viewFrame={};
    }else if(state_->dividerDragging||state_->shadedDividerDragging){
        state_->dividerDragging=state_->shadedDividerDragging=false;
        const auto dpr=devicePixelRatioF();
        const auto phase=pixelPhase(QPointF(mapTo(window(),QPoint()))*dpr);
        state_->scheduleWire(size(),dpr,phase);
        state_->scheduleSections(size(),dpr,phase);
        update();
    }
}
void HullView::resizeEvent(QResizeEvent* event) {
    positionDisplayModeButton();
    const auto previousRevision=state_->cameraRevision;
    if (state_->fitted) fitToViewport(true);
    else if(event->oldSize().isValid()){
        state_->labels.viewportResized();
        double ratio=1.;
        if(state_->display){
            const auto span=state_->fitSpan(state_->projectedMeshBounds());
            ratio=state_->fitScale(event->size(),span)/state_->fitScale(event->oldSize(),span);
        }
        const QPointF oldCenter(event->oldSize().width()/2.,event->oldSize().height()/2.);
        const QPointF newCenter(event->size().width()/2.,event->size().height()/2.);
        const auto resizePose=[&](State::CameraPose& pose){
            pose.scale*=ratio;
            pose.offset=newCenter+(pose.offset-oldCenter)*ratio;
        };
        auto pose=state_->cameraPose();
        resizePose(pose);
        state_->orbitFitScale*=ratio;
        if(auto& motion=state_->cameraMotion;motion.active){
            resizePose(motion.from);resizePose(motion.to);
            motion.fromVelocity.offset*=ratio;motion.velocity.offset*=ratio;
        }
        state_->applyCamera(pose);
    }
    if(state_->shadedDividerDragging&&state_->fillResizeRevision==previousRevision)
        state_->fillResizeRevision=state_->cameraRevision;
    if(isVisible()&&!state_->dividerDragging){
        const auto dpr=devicePixelRatioF();
        const auto phase=pixelPhase(QPointF(mapTo(window(),QPoint()))*dpr);
        state_->scheduleWire(size(),dpr,phase);
        state_->scheduleSections(size(),dpr,phase);
    }
    positionNudgeEditor();
    refreshTransformEditor();
    QWidget::resizeEvent(event);
}
#include "point_transform.inc"
void HullView::setMountProbe(const fs::mount::Probe& probe){
    if(state_->mountProbe.id.isEmpty()&&probe.id.isEmpty())return;
    const auto& old=state_->mountProbe;
    // Retain the stationary background only for the same device and camera.
    // A changed placement invalidates padded pan images that contain the ghost.
    const auto& frame=state_->viewFrame;
    const bool poseChanged=old.preview!=probe.preview;
    state_->mountStepChanged=old.id==probe.id&&
        ((old.preview.isEmpty()&&probe.preview.isEmpty()&&probe.pick!=fs::mount::Pick::None)||
         (!probe.preview.isEmpty()&&!frame.hull.isNull()&&frame.revision==state_->cameraRevision));
    if(poseChanged)state_->movingSections.panScene={};
    if(poseChanged||old.id!=probe.id||old.pick!=probe.pick||old.feature!=probe.feature){
        state_->mountZoomFinish.stop();
        state_->mountCache={};state_->mountHover.reset();
    }
    if(!state_->mountStepChanged)state_->viewFrame={};
    state_->mountProbe=probe;
    // All linked views receive the new pick immediately. A full-screen
    // object window can cover all four underlying hull canvases; avoid
    // rebuilding their grids for each click until they can be seen.
    const auto* front=QApplication::activeWindow();
    state_->mountPaintPending=false;
    if(!probe.id.isEmpty()&&front&&front!=window()&&front->isFullScreen()&&
       front->objectName()=="device_preview_large"){
        // A maximized window can extend beyond the desktop by a few pixels.
        // Only count exposed pixels on a physical screen. A linked view on
        // another monitor must still receive every preview.
        const auto bounds=QRect(mapToGlobal(QPoint{}),size()).intersected(window()->geometry());
        const auto covered=front->geometry();
        const auto screens=QGuiApplication::screens();
        state_->mountPaintPending=!screens.isEmpty()&&std::all_of(screens.cbegin(),screens.cend(),[&](QScreen* screen){
            const auto visible=bounds.intersected(screen->geometry());
            return visible.isEmpty()||covered.contains(visible);
        });
    }
    if(!state_->mountPaintPending)update();
}
void HullView::inheritObjectPerspective(const HullView& source){
    const auto& camera=*source.state_;
    if(!state_->deviceDetail||!camera.display||!camera.snapshot||camera.projection!=HullProjection::Perspective)return;
    const auto& mesh=camera.display->mesh;
    state_->objectCamera=State::ObjectCamera{camera.snapshot->documentId,camera.cameraCenter,
        mesh.minimum,mesh.maximum,camera.cameraExtent,camera.yaw,camera.pitch};
    state_->yaw=camera.yaw;state_->pitch=camera.pitch;state_->focalLength=camera.focalLength;
    if(state_->useObjectCamera())fit();
}
void HullView::setDeviceEnvironment(std::shared_ptr<const fs::ModelSnapshot> hull,const QString& active,int scope){
    auto& s=*state_;
    const bool frame=s.environmentScope!=scope||s.editedObject!=active;
    if(s.editedObject!=active)s.equipmentIds.clear();
    s.environmentScope=scope;s.editedObject=active;
    s.environment=scope?std::move(hull):nullptr;
    s.inside=property("interiorOptions").value<fs::ga::ViewOptions>();
    s.inside.mode=0;
    if(frame&&s.snapshot)fit();
    update();
}
void HullView::setEquipmentSelection(const QStringList& ids){
    const auto options=property("interiorOptions");
    const auto opts=options.value<fs::ga::ViewOptions>();
    const auto& prior=state_->inside;
    if(state_->equipmentIds==ids&&opts.scene==prior.scene&&opts.ids==prior.ids&&opts.cut==prior.cut&&opts.mode==prior.mode&&opts.snap==prior.snap)return;
    state_->inside=opts;
    if(state_->deviceDetail)state_->inside.mode=0;
    state_->mountCache={};state_->mountHover.reset();
    if(state_->precise)cancelGesture();
    state_->equipmentIds=ids;state_->transformEditor.lastDrag.reset();
    state_->viewFrame={};refreshTransformEditor();update();
}
void HullView::cancelGesture(bool committingPointMove) {
    state_->objectStart.reset();state_->objectBox={};
    if(!state_->equipmentPreview.isEmpty()||state_->placementPanels)sharePlacementPreview({},{});
    if(property("watchPlacement").toBool())setProperty("placementPreview",{});
    state_->deferredHandle.reset();
    const bool restorePointPreview=!committingPointMove&&state_->gesture==State::Gesture::Move&&state_->moved;
    repeatPoint_=0;
    if(!committingPointMove && (state_->precise||restorePointPreview) && onTransformPreview)onTransformPreview({});
    state_->precise=state_->soft=state_->fromHandle=false;state_->axis=state_->hoverAxis=0;state_->digits.clear();state_->weights.clear();
    state_->dragTool=HullTransform::Move;
    state_->axisDeltas={};
    state_->gesture=State::Gesture::None;state_->moved=false;
    state_->backgroundPreviewing=false;
    state_->backgroundStart={};state_->backgroundPreview={};
    state_->dragStarts.clear();state_->dragDelta={};state_->blockedReason.clear();
    auto& nudge=state_->nudge;
    nudge.keys.clear();nudge.delta={};nudge.initialPulse=false;nudge.preview=false;
    nudge.pulse.stop();nudge.settle.stop();
    state_->boxBase.clear();state_->boxPreview.clear();state_->stroke.clear();state_->strokeFaces.clear();state_->strokeSegments.clear();
    state_->strokeFaceParts.clear();state_->strokePaint={};
    if(restorePointPreview&&onPointMovePreviewChanged)onPointMovePreviewChanged();
    if(state_->flowPlacement)setCursor(flowlinePlacementCursor());
    else unsetCursor();
    update();
}
void HullView::cancelTransformWithRightClick(){
    state_->lastRightDragged=true;
    state_->contextMenuOnRelease=false;
    cancelGesture();
    setFocus(Qt::OtherFocusReason);
    refreshTransformEditor();
}
bool HullView::pressTransformHandle(QPointF position){
    fs::Vec3 center;
    if(!showsTransformHandles()||!state_->handleCenter(center))return false;
    const auto tool=state_->transformTool;
    const int axis=state_->transformHandleAt(position,center,tool);
    if(!axis)return false;
    if(canTransform()){
        updateInteractionHover(0);
        setFocus(Qt::MouseFocusReason);
        beginTransform(axis,position,true,tool);
    }else if(state_->handlePublicationPending){
        setFocus(Qt::MouseFocusReason);
        state_->deferredHandle=State::DeferredHandle{axis,tool,position,position};
    }
    return true;
}
void HullView::resumeDeferredHandle(){
    const auto drag=std::exchange(state_->deferredHandle,std::nullopt);
    if(!drag||!isVisible()||!hasFocus()||state_->transformTool!=drag->tool||
       (canSubmitPointNudge&&!canSubmitPointNudge()))return;
    if(drag->released&&(drag->last-drag->start).manhattanLength()<3.)return;
    if(!beginTransform(drag->axis,drag->start,true,drag->tool))return;
    if(drag->last!=drag->start)previewTransform(drag->last);
    if(drag->released)finishTransform();
}
void HullView::mousePressEvent(QMouseEvent* event) {
    const bool orbit=event->button()==Qt::MiddleButton&&state_->projection==HullProjection::Perspective&&!state_->precise;
    if(event->button()!=Qt::LeftButton&&event->button()!=Qt::RightButton&&!orbit){
        QWidget::mousePressEvent(event);return;
    }
    if(!state_->nudge.keys.isEmpty())cancelGesture();
    else if(state_->nudge.preview)commitNudge();
    hideNudgeEditor();
    if(state_->precise){
        if(event->button()==Qt::RightButton)cancelTransformWithRightClick();
        else if(!state_->fromHandle){auto &s=*state_;auto pos=event->position();const int hit=s.dragTool==HullTransform::Move
                ?s.transformHandleAt(pos,s.movedPosition(s.pivot),s.dragTool):0;
            if(hit&&!s.moved){s.axis=hit;s.fromHandle=true;s.press=s.last=pos;s.digits.clear();update();}else if(s.axis)finishTransform();}
        event->accept();return;
    }
    state_->deferredHandle.reset();
    if(state_->mountPicking()&&onMountPick&&event->button()==Qt::LeftButton){
        state_->mountPressed=true;
        if(state_->mountCameraDragging()){event->accept();return;}
        setFocus(Qt::MouseFocusReason);
        const auto hit=state_->mountAt(event->position(),rect());
        if(hit)onMountPick(hit->hit);
        event->accept();return;
    }
    if(!state_->equipmentIds.isEmpty()&&event->button()==Qt::LeftButton&&!event->modifiers()&&
       pressTransformHandle(event->position())){event->accept();return;}
    if(onPickEquipment&&event->button()==Qt::LeftButton&&state_->editingEnabled&&
       state_->backgroundMode==BackgroundMode::None&&state_->snapshot&&!state_->pointPlacement&&!state_->flowPlacement){
        if(selectionKind()==HullEntity::Equipment&&(!state_->deviceDetail||!state_->snapshot->arrangement.isEmpty())){
            setFocus(Qt::MouseFocusReason);
            const auto hit=state_->equipmentAt(nullptr,event->position());
            const auto id=state_->snapshot->arrangement["parts"].toObject()[hit].toObject()["reflectionOf"].toString(hit);
            const bool append=event->modifiers().testFlag(Qt::ControlModifier);
            if(!id.isEmpty())onPickEquipment(id,append);
            else{state_->objectStart=event->position();state_->objectBox={};}
            event->accept();return;
        }
        if(!state_->equipmentIds.isEmpty())onPickEquipment({},false);
    }
    if(event->button()==Qt::LeftButton&&!event->modifiers()&&pressTransformHandle(event->position())){
        event->accept();return;
    }
    setFocus(Qt::MouseFocusReason);
    state_->sampleCamera(interactionTime());state_->cameraMotion.active=false;updateInteractionHover(0);
    finishPresentation();
    cancelGesture();
    state_->press=state_->last=event->position();
    if(orbit){
        state_->gesture=State::Gesture::PendingRotate;
        event->accept();return;
    }
    if(state_->pointPlacement){
        if(event->button()==Qt::RightButton){setPointPlacement(false);state_->lastRightDragged=true;state_->moved=true;if(onPointPlacementEnded)onPointPlacementEnded();event->accept();return;}
        if(!state_->editingEnabled){event->accept();return;}
        const auto p=flowSource(event->position());fs::Vec3 position{};
        switch(state_->projection){case HullProjection::Profile:position={p.x(),0,p.y()};break;case HullProjection::Plan:position={p.x(),p.y(),0};break;case HullProjection::Body:{
            // Invert the same half-body projection used to draw this station.
            const double x=state_->stationX.value_or(0.);
            const auto origin=project({});auto target=event->position();
            if(event->modifiers().testFlag(Qt::ShiftModifier)){
                // Pixel distance is independent of zoom. Snap only this click;
                // never add constraints, or snap to a reference on another station.
                const auto cursor=target;double best=8.*8.;
                auto offer=[&](QPointF q){const auto d=q-cursor;const double d2=QPointF::dotProduct(d,d);if(d2<=best){best=d2;target=q;}};
                offer({origin.x(),cursor.y()});
                const double tol=8*std::numeric_limits<float>::epsilon()*std::max(1.,std::abs(x));
                if(state_->display&&state_->snapshot->showMarkers)for(const auto& c:state_->display->curves){
                    if(!c.marker||!state_->curveVisible(c)||c.cubics.isEmpty())continue;
                    bool onPlane=true;for(const auto& cubic:c.cubics)for(const auto& v:cubic)if(std::abs(v.x-x)>tol)onPlane=false;
                    if(!onPlane)continue;
                    for(bool mirror:{false,true}){if(mirror&&!state_->snapshot->bothSides)continue;
                        const auto path=fs::presentation::projectCubics(c.cubics,[&](fs::Vec3 v){return project(mirror?mirrored(v):v);},false);
                        for(const auto& line:path.toSubpathPolygons())for(qsizetype j=1;j<line.size();++j){
                            const auto a=line[j-1],ab=line[j]-a;const double len2=QPointF::dotProduct(ab,ab);
                            offer(a+ab*(len2>0?std::clamp(QPointF::dotProduct(cursor-a,ab)/len2,0.,1.):0.));
                        }
                    }
                }
            }
            position=state_->controlPosition({x,(target.x()-origin.x())/state_->scale,(origin.y()-target.y())/state_->scale});
        }break;default:event->accept();return;}
        // Placement stays active across coordinate confirmation. Esc, right
        // click or the explicit state action ends the mode.
        if(onPointCreationRequested)onPointCreationRequested(position);event->accept();return;
    }
    if(state_->flowPlacement&&event->button()==Qt::LeftButton){
        if(!state_->editingEnabled){event->accept();return;}
        const auto source=flowSource(event->position());
        if(onFlowRequested)onFlowRequested(backgroundView(),source);event->accept();return;
    }
    if(state_->backgroundMode!=BackgroundMode::None){
        if(event->button()==Qt::RightButton){state_->backgroundMode=BackgroundMode::None;state_->lastRightDragged=true;state_->moved=true;event->accept();return;}
        const auto* b=background();
        if(!state_->editingEnabled||!b||!b->visible){setBackgroundMode(BackgroundMode::None);event->accept();return;}
        if(state_->backgroundMode==BackgroundMode::Scale){state_->backgroundMode=BackgroundMode::None;if(onBackgroundAction)onBackgroundAction("scale_at",event->position());event->accept();return;}
        if(state_->backgroundMode==BackgroundMode::TransparentColor){
            auto p=b->imagePoint(event->position(),project({}),state_->scale);int x=int(std::floor(p.x())),y=int(std::floor(p.y()));
            if(b->pixels.rect().contains(x,y)){auto c=b->pixels.pixel(x,y);state_->backgroundMode=BackgroundMode::None;if(onBackgroundChanged)onBackgroundChanged({{"transparent",true},{"transparent_color",qRed(c)|(qGreen(c)<<8)|(qBlue(c)<<16)}});}
            event->accept();return;
        }
        state_->backgroundSide=state_->backgroundMode==BackgroundMode::Frame?fs::backgroundSide(backgroundRect(),event->position()):0;
        if(state_->backgroundSide>=0){state_->backgroundStart=*b;state_->backgroundPreview=*b;state_->backgroundPreviewing=true;state_->gesture=State::Gesture::Background;setCursor(Qt::SizeAllCursor);}
        event->accept();return;
    }
    if (event->button()==Qt::RightButton) {
        state_->lastRightDragged=false;
        state_->contextMenuOnRelease=false;
        if(state_->viewFrame.revision!=state_->cameraRevision)state_->viewFrame={};
        state_->gesture=State::Gesture::Pan;setCursor(Qt::ClosedHandCursor);
    } else {
        const bool additive=event->modifiers().testFlag(Qt::ControlModifier);
        if(usesControlSelectionInk(state_->kind)||isCurveSelection(state_->kind)){
            state_->gesture=State::Gesture::Stroke;state_->strokeAdditive=additive;
            state_->stroke.append(event->position());if(additive&&state_->kind==state_->entityKind)state_->boxPreview=state_->entities;
        }else selectWithLeftButton(event->position(),additive);
    }
    event->accept();
}
void HullView::selectWithLeftButton(QPointF position,bool additive) {
    if(state_->deviceDetail&&state_->kind==HullEntity::Equipment){
        QSet<fs::EntityId> faces;
        if(entityAt(position)){
            if(!additive||state_->entities.isEmpty())
                for(const auto& face:state_->display->faces)faces.insert(face.id);
        }else if(additive)return;
        setSelectedEntities(HullEntity::Face,std::move(faces));
        return;
    }
    if(state_->kind==HullEntity::Layer){
        const auto layer=entityAt(position);
        auto faces=additive&&state_->entityKind==HullEntity::Face?state_->entities:QSet<fs::EntityId>{};
        if(layer){
            QSet<fs::EntityId> group;
            for(const auto& face:state_->display->faces)if(face.layer==layer)group.insert(face.id);
            if(additive&&(group-faces).isEmpty())faces.subtract(group);
            else faces.unite(group);
        }
        setSelectedEntities(HullEntity::Face,std::move(faces));
        if(onEntitySelectionChanged)onEntitySelectionChanged(HullEntity::Face,state_->entities);
        return;
    }
    if(state_->kind!=HullEntity::Point) {
        const auto id=entityAt(position);
        const bool sameKind=state_->kind==state_->entityKind;
        const bool repeat=sameKind&&!additive&&id&&usesControlSelectionInk(state_->kind)&&state_->entities.size()==1&&state_->entities.contains(id);
        auto ids=additive&&sameKind?state_->entities:QSet<fs::EntityId>{};
        if(id){if(ids.contains(id))ids.remove(id);else ids.insert(id);}
        setSelectedEntities(ids);
        if(onEntitySelectionChanged)onEntitySelectionChanged(state_->kind,state_->entities);
        if(repeat&&onRepeatEntityClick)onRepeatEntityClick(state_->kind,id,position.toPoint());
        return;
    }
    auto id=state_->hit(position);
    QVector<fs::EntityId> groupPick;fs::Vec3 groupCenter{};
    if(!id&&state_->snapshot&&state_->display&&state_->controlNetVisible&&!state_->fillVisible){
        for(const auto& g:state_->snapshot->pointGroups){
            if(g.points.isEmpty()||g.name.isEmpty())continue;fs::Vec3 center{};bool visible=true;
            for(auto p:g.points){auto at=state_->display->pointIndices.constFind(p);if(at==state_->display->pointIndices.cend()){visible=false;break;}
                auto pos=state_->displayedPosition(state_->display->points[*at]);center.x+=pos.x;center.y+=pos.y;center.z+=pos.z;}
            if(!visible)continue;center.x/=g.points.size();center.y/=g.points.size();center.z/=g.points.size();
            if(QLineF(project(state_->controlPosition(center)),position).length()<=7){groupPick=g.points;groupCenter=center;id=g.points.first();break;}
        }
    }
    repeatPoint_=!additive && groupPick.isEmpty() && state_->selection.size()==1 && state_->selection.contains(id)?id:0;
    if (!id) {
        state_->gesture=State::Gesture::Box;
        state_->boxBase=additive?state_->selection:QSet<fs::EntityId>{};
        state_->boxPreview=state_->boxBase;
        setCursor(Qt::CrossCursor);
    } else {
        if(!groupPick.isEmpty()){
            QSet<fs::EntityId> members(groupPick.begin(),groupPick.end());
            if(!additive)state_->selection=members;
            else if((members-state_->selection).isEmpty())state_->selection.subtract(members);
            else state_->selection.unite(members);
        }else if (additive) {
            if (state_->selection.contains(id)) state_->selection.remove(id);
            else state_->selection.insert(id);
        } else if (!state_->selection.contains(id)) state_->selection={id};
        if (state_->selection.contains(id))state_->selected=id;
        state_->pruneSelection();
        notifySelectionChanged();
        // Modifier clicks toggle membership; they do not also start a move.
        if (!additive && state_->editingEnabled && state_->pendingPointPositions.isEmpty() && state_->selection.contains(id) &&
            state_->display && state_->projection!=HullProjection::Perspective) {
            auto ids=state_->selection.values();
            std::sort(ids.begin(),ids.end());
            for (auto selected:ids) {
                const auto found=state_->display->pointIndices.constFind(selected);
                if (found==state_->display->pointIndices.cend()) {
                    state_->blockedReason=QStringLiteral("所选点包含不可见点，不能整体移动。");break;
                }
                const auto& point=state_->display->points[found.value()];
                if(point.locked||(ids.size()>1&&!point.batchMovable))continue;
                state_->dragStarts.append({point.id,point.position});
            }
            if(state_->blockedReason.isEmpty()&&state_->dragStarts.isEmpty())
                state_->blockedReason=QStringLiteral("选区没有可自由移动的点。");
            if (state_->blockedReason.isEmpty()) {
                const auto* anchor=state_->snapshot->point(id);
                state_->dragBodySign=state_->splitBody()&&anchor&&anchor->position.x<=fs::presentation::splitLocation(*state_->snapshot)?-1:1;
                if(!groupPick.isEmpty())state_->dragBodySign=state_->splitBody()&&groupCenter.x<=fs::presentation::splitLocation(*state_->snapshot)?-1:1;
                state_->pivot=!groupPick.isEmpty()?groupCenter:anchor?anchor->position:state_->dragStarts.first().position;
                state_->gesture=State::Gesture::Move;setCursor(Qt::CrossCursor);
            } else {
                state_->dragStarts.clear();state_->gesture=State::Gesture::BlockedMove;
            }
        }
        update();
    }
}
void HullView::mouseMoveEvent(QMouseEvent* event) {
    if(state_->objectStart&&event->buttons().testFlag(Qt::LeftButton)){
        state_->objectBox=QRectF(*state_->objectStart,event->position()).normalized();
        state_->viewFrame={};update();event->accept();return;
    }
    if(state_->mountPicking()&&event->buttons()==Qt::NoButton&&state_->gesture==State::Gesture::None){
        if(state_->cameraMotion.active){event->accept();return;}
        const auto hit=state_->mountAt(event->position(),rect());
        auto& hover=state_->mountHover;
        if(bool(hit)!=bool(hover)||(hit&&(hit->pixel.pixel!=hover->pixel.pixel||
           hit->shape!=hover->shape||hit->axis!=hover->axis))){
            auto invalidate=[this](const auto& item){
                if(!item)return;
                const auto c=item->pixel.pixel;
                const int radius=state_->mountProbe.feature==fs::mount::Feature::Axis?50:10;
                QRectF dirty(c-QPointF(radius,radius),QSizeF(2*radius,2*radius));
                if(!item->shape.isEmpty())dirty|=item->shape.boundingRect().adjusted(-5,-5,5,5);
                const QRect region=dirty.toAlignedRect().intersected(rect());
                // Fractional device scaling can expand Qt's update region by a pixel.
                state_->mountHoverDirty+=region.adjusted(-2,-2,2,2);
                update(region);
            };
            invalidate(hover);invalidate(hit);hover=hit;
        }
        event->accept();return;
    }
    if(state_->deferredHandle&&!state_->deferredHandle->released&&event->buttons().testFlag(Qt::LeftButton)){
        state_->deferredHandle->last=event->position();event->accept();return;
    }
    if(state_->nudge.preview){event->accept();return;}
    if(repeatPoint_ && (event->position()-state_->press).manhattanLength()>=3)repeatPoint_=0;
    if(state_->precise){
        if(state_->fromHandle&&event->buttons().testFlag(Qt::LeftButton))previewTransform(event->position());
        event->accept();return;
    }
    const auto delta=event->position()-state_->last;
    switch(state_->gesture) {
    case State::Gesture::Stroke:{
        if(!state_->moved){if((event->position()-state_->press).manhattanLength()<3)break;
            state_->moved=true;setCursor(Qt::CrossCursor);state_->prepareStroke();}
        state_->extendStroke(event->position());update();break;
    }
    case State::Gesture::Background:{
        const auto total=event->position()-state_->press;fs::BackgroundCalibration next;
        if(total.manhattanLength()>=3&&fs::resizeBackground(state_->backgroundStart,project({}),state_->scale,state_->backgroundSide,total,next)){
            state_->backgroundPreview.origin=next.origin;state_->backgroundPreview.scale=next.scale;state_->moved=true;update();
        }break;
    }
    case State::Gesture::Pan:state_->moved|=(event->position()-state_->press).manhattanLength()>=3;panBy(delta);break;
    case State::Gesture::PendingRotate:
    case State::Gesture::Rotate: {
        auto rotationDelta=delta;
        if(state_->gesture==State::Gesture::PendingRotate){
            // Ignore click-sized motion before starting a camera gesture.
            rotationDelta=event->position()-state_->press;
            if(rotationDelta.manhattanLength()<3)break;
            state_->orbitAnchor.reset();
            const auto scope=property("objectOrbitScope");
            if(state_->snapshot&&(state_->deviceDetail||scope.isValid())){
                state_->orbitAnchor=state_->objectOrbitCenter(state_->deviceDetail?state_->environmentScope:scope.toInt(),size());
                fs::Vec3 r,u,d;state_->basis(r,u,d);
                const auto v=subtract(state_->cameraCenter,*state_->orbitAnchor);
                state_->orbitCameraOffset={dot(v,r),dot(v,u),dot(v,d)};
            }
            state_->gesture=State::Gesture::Rotate;setCursor(Qt::SizeAllCursor);
        }
        // Use the same gentle zoom response on both axes.
        // Keep the baseline through a drag; orbiting alone must not alter sensitivity.
        const double radiansPerPixel=fs::presentation::modelOrbitRadiansPerPixel(state_->orbitFitScale,state_->scale);
        const auto oldYaw=state_->yaw,oldPitch=state_->pitch;
        state_->yaw-=rotationDelta.x()*radiansPerPixel;
        state_->pitch=qBound(-Pi*0.48,state_->pitch+rotationDelta.y()*radiansPerPixel,Pi*0.48);
        if(state_->orbitAnchor){
            // Rotate the inherited camera about the pivot without changing
            // its initial perspective or disturbing the user's pan and zoom.
            fs::Vec3 r,u,d;state_->basis(r,u,d);
            const auto v=state_->orbitCameraOffset;
            using fs::mount::sum;using fs::mount::mul;
            state_->cameraCenter=sum(*state_->orbitAnchor,sum(sum(mul(r,v.x),mul(u,v.y)),mul(d,v.z)));
        }
        state_->moved|=oldYaw!=state_->yaw||oldPitch!=state_->pitch;
        state_->fitted=false;++state_->cameraRevision;update();break;
    }
    case State::Gesture::Move: {
        const auto total=event->position()-state_->press;
        // A selection click does not create an undo step due to small hand jitter.
        if (!state_->moved && total.manhattanLength()<3) break;
        state_->moved=true;state_->dragDelta={};
        switch(state_->projection) {
        case HullProjection::Profile:state_->dragDelta.x=total.x()/state_->scale;state_->dragDelta.z=-total.y()/state_->scale;break;
        case HullProjection::Plan:state_->dragDelta.x=total.x()/state_->scale;state_->dragDelta.y=-total.y()/state_->scale;break;
        case HullProjection::Body:state_->dragDelta.y=state_->dragBodySign*total.x()/state_->scale;state_->dragDelta.z=-total.y()/state_->scale;break;
        case HullProjection::Perspective:break;
        }
        publishTransformPreview();break;
    }
    case State::Gesture::Box: {
        const auto total=event->position()-state_->press;
        if (!state_->moved && total.manhattanLength()<3) break;
        state_->moved=true;state_->boxPreview=state_->boxBase;
        const auto box=QRectF(state_->press,event->position()).normalized().intersected(QRectF(rect()));
        if (state_->display) for (const auto& point:state_->display->points)
            if (box.contains(project(state_->controlPosition(point.position)))) state_->boxPreview.insert(point.id);
        update();break;
    }
    case State::Gesture::BlockedMove:
        if ((event->position()-state_->press).manhattanLength()>=3) {
            const auto reason=state_->blockedReason;
            cancelGesture();
            if (onEditRejected) onEditRejected(reason);
        }
        break;
    case State::Gesture::None:
        if(state_->flowPlacement)setCursor(flowlinePlacementCursor());
        else if(state_->backgroundMode!=BackgroundMode::None)setCursor(Qt::CrossCursor);
        else {
            fs::Vec3 center;const int axis=!event->modifiers() && canTransform() && state_->handleCenter(center)
                ?state_->transformHandleAt(event->position(),center,state_->transformTool):0;
            if(axis!=state_->hoverAxis){state_->hoverAxis=axis;update();}
            if(axis){updateInteractionHover(0);setCursor(Qt::PointingHandCursor);break;}
            if(state_->pointPlacement){updateInteractionHover(0);setCursor(Qt::CrossCursor);break;}
            const auto id=entityAt(event->position());updateInteractionHover(id);
            if(id)setCursor(Qt::PointingHandCursor);else unsetCursor();
        }
        break;
    }
    state_->last=event->position();event->accept();
}
void HullView::mouseReleaseEvent(QMouseEvent* event) {
    if(state_->objectStart&&event->button()==Qt::LeftButton){
        const auto box=QRectF(*state_->objectStart,event->position()).normalized();
        state_->objectStart.reset();state_->objectBox={};state_->viewFrame={};
        if(onPickEquipment&&state_->snapshot){
            const auto index=state_->objectBounds;
            const auto parts=state_->snapshot->arrangement["parts"].toObject();
            const bool append=event->modifiers().testFlag(Qt::ControlModifier);
            QSet<QString> seen;
            if(box.width()>3&&box.height()>3)for(auto i=index.begin();i!=index.end();++i)if(box.intersects(i.value())){
                auto id=parts.value(i.key()).toObject()["reflectionOf"].toString(i.key());
                if(!seen.contains(id)){onPickEquipment(id,append||!seen.isEmpty());seen.insert(id);}
            }
            if(seen.isEmpty()&&!append)onPickEquipment({},false);
        }
        update();event->accept();return;
    }
    if(state_->mountPressed&&event->button()==Qt::LeftButton){state_->mountPressed=false;event->accept();return;}
    if(state_->deferredHandle&&event->button()==Qt::LeftButton){
        state_->deferredHandle->last=event->position();
        state_->deferredHandle->released=true;
        event->accept();return;
    }
    const bool orbit=state_->gesture==State::Gesture::PendingRotate||state_->gesture==State::Gesture::Rotate;
    const auto button=event->button();
    if(orbit ? button!=Qt::MiddleButton : button!=Qt::LeftButton&&button!=Qt::RightButton){
        QWidget::mouseReleaseEvent(event);return;
    }
    if(state_->precise){if(state_->fromHandle && event->button()==Qt::LeftButton){
            if(event->position()!=state_->last)previewTransform(event->position());
            finishTransform();
        }event->accept();return;}
    // Qt can compress move messages; use the actual release position as well.
    if (state_->gesture!=State::Gesture::None && event->position()!=state_->last) mouseMoveEvent(event);
    const bool orbitCompleted=state_->gesture==State::Gesture::Rotate&&state_->moved;
    QVector<fs::PointMove> moves;
    QJsonObject backgroundChanges;
    if(state_->gesture==State::Gesture::Background&&state_->moved&&state_->editingEnabled){
        const auto& next=state_->backgroundPreview;const auto& before=state_->backgroundStart;
        if(next.origin!=before.origin)backgroundChanges.insert("origin",QJsonArray{next.origin.x(),next.origin.y()});
        if(next.scale!=before.scale)backgroundChanges.insert("scale",next.scale);
    }
    if(state_->backgroundMode==BackgroundMode::Origin)state_->backgroundMode=BackgroundMode::None;
    if (state_->editingEnabled && state_->gesture==State::Gesture::Move && state_->moved &&
        !samePosition(state_->dragDelta,{})) {
        moves.reserve(state_->dragStarts.size());
        bool anyChanged=false;
        for (const auto& point:state_->dragStarts) {
            const auto position=state_->movedPosition(point.position);
            anyChanged=anyChanged || !samePosition(point.position,position);
            moves.append({point.id,position});
        }
        if (!anyChanged) moves.clear();
    }
    if(state_->gesture==State::Gesture::Stroke&&event->button()==Qt::LeftButton){
        const bool drag=state_->moved,add=state_->strokeAdditive;
        if(drag)state_->extendStroke(event->position());
        const auto start=state_->press;auto ids=state_->boxPreview;cancelGesture();
        if(drag){setSelectedEntities(std::move(ids));if(onEntitySelectionChanged)onEntitySelectionChanged(state_->kind,state_->entities);}
        else selectWithLeftButton(start,add);event->accept();return;
    }
    const bool select=state_->gesture==State::Gesture::Box;
    const bool editorWasDragged=state_->gesture==State::Gesture::Move&&state_->moved;
    const auto acceptedBackgroundPreview=state_->backgroundPreview;
    const bool openClickMenu=event->button()==Qt::RightButton && state_->contextMenuOnRelease &&
                             state_->gesture==State::Gesture::Pan && !state_->moved;
    if(event->button()==Qt::RightButton&&state_->gesture==State::Gesture::Pan){
        state_->lastRightDragged=state_->moved;
        state_->contextMenuOnRelease=false;
    }
    const auto repeat=event->button()==Qt::LeftButton&&!event->modifiers()&&!state_->moved && (event->position()-state_->press).manhattanLength()<3?repeatPoint_:0;
    if (select) {state_->selection=state_->boxPreview;state_->pruneSelection();}
    if(!moves.isEmpty()&&(onPointsMoved||(moves.size()==1&&onPointMoved)))state_->rememberTransformDrag();
    cancelGesture(!moves.isEmpty());
    if(repeat && onRepeatPointClick)onRepeatPointClick(repeat);
    if(openClickMenu){
        QContextMenuEvent menu(QContextMenuEvent::Mouse,event->position().toPoint(),
                               event->globalPosition().toPoint(),event->modifiers());
        contextMenuEvent(&menu);
    }
    if(!backgroundChanges.isEmpty()&&onBackgroundChanged){
        // Keep the released preview until the committed snapshot arrives. A
        // failed request re-enables editing and clears it without changing data.
        state_->backgroundPreview=acceptedBackgroundPreview;state_->backgroundPreviewing=true;onBackgroundChanged(backgroundChanges);
    }
    if (select)notifySelectionChanged();
    if (!moves.isEmpty()) {
        if (onPointsMoved) onPointsMoved(std::move(moves));
        else if (moves.size()==1 && onPointMoved) onPointMoved(moves[0].id,moves[0].position);
        else if (onEditRejected) onEditRejected(QStringLiteral("当前操作入口不支持多点移动。"));
    }
    if(editorWasDragged)refreshTransformEditor();
    if(orbitCompleted&&onOrbitGestureCompleted)onOrbitGestureCompleted();
    event->accept();
}
void HullView::mouseDoubleClickEvent(QMouseEvent* event) {
    if(state_->backgroundMode!=BackgroundMode::None||state_->flowPlacement||state_->pointPlacement){event->accept();return;}
    if(event->button()==Qt::LeftButton){
        const auto modifiers=event->modifiers();
        if(modifiers.testFlag(Qt::ControlModifier)){
            mousePressEvent(event);
            return;
        }
        // Qt can send a rapid second press as a double-click.
        if(!modifiers&&!state_->precise&&pressTransformHandle(event->position())){
            event->accept();return;
        }
        if(state_->deviceDetail&&!state_->precise&&!modifiers){
            if(entityAt(event->position())){mousePressEvent(event);return;}
            if(state_->equipmentAt(nullptr,event->position()).isEmpty()&&!state_->hit(event->position())){
                cancelGesture();fit();
            }
            event->accept();return;
        }
        if(!state_->hit(event->position())&&
           (!usesControlSelectionInk(state_->kind)||!entityAt(event->position()))){
            cancelGesture();fit();event->accept();return;
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}
void HullView::wheelEvent(QWheelEvent* event) {
    const double delta=fs::presentation::wheelDelta(*event);
    if(state_->precise){if(state_->soft&&delta!=0){const double extent=std::max(state_->display->mesh.extent,1e-6);
            state_->radius=std::clamp(state_->radius*std::pow(1.25,delta/120.),extent*.00001,extent*10.);rebuildInfluence();publishTransformPreview();}event->accept();return;}
    if (delta!=0) {
        if(state_->mountActive()){
            state_->mountHover.reset();
            if(state_->mountScene(property("objectOrbitScope").toInt()))state_->mountZoomFinish.start();
        }
        const auto previous=state_->cameraRevision;
        cancelGesture();zoomAt(event->position(),fs::presentation::wheelZoomFactor(delta));
        if(state_->mountZoomFinish.isActive()&&!state_->cameraMotion.active&&state_->viewFrame.zoomRevision==previous)
            state_->viewFrame.zoomRevision=state_->cameraRevision;
    }
    event->accept();
}
bool HullView::event(QEvent* event) {
    if(state_&&state_->mountPaintPending&&
       (event->type()==QEvent::WindowActivate||event->type()==QEvent::Show||event->type()==QEvent::Enter)){
        state_->mountPaintPending=false;
        update();
    }
    if(event->type()==QEvent::ShortcutOverride&&!samePosition(state_->nudge.delta,{})&&
       static_cast<QKeyEvent*>(event)->matches(QKeySequence::Undo)){
        event->accept();
        return true;
    }
    return QWidget::event(event);
}
bool HullView::eventFilter(QObject* watched,QEvent* event){
    auto& editor=state_->transformEditor;
    const auto type=event->type();
    const bool press=type==QEvent::MouseButtonPress||type==QEvent::MouseButtonDblClick;
    if(press||type==QEvent::MouseButtonRelease){
        const bool right=static_cast<QMouseEvent*>(event)->button()==Qt::RightButton;
        if(press){
            editor.suppressRightMenu=right&&state_->precise;
            if(editor.suppressRightMenu)cancelTransformWithRightClick();
        }
        if(right&&editor.suppressRightMenu){event->accept();return true;}
    }
    if(type==QEvent::ContextMenu&&static_cast<QContextMenuEvent*>(event)->reason()==QContextMenuEvent::Mouse&&
       (state_->precise||editor.suppressRightMenu)){
        if(state_->precise)cancelTransformWithRightClick();
        editor.suppressRightMenu=true;
        event->accept();return true;
    }
    return QWidget::eventFilter(watched,event);
}
void HullView::keyPressEvent(QKeyEvent* event) {
    const auto key=event->key();
    if(state_->deviceDetail&&!event->modifiers()&&chooseSelectionModeByKey(key)){event->accept();return;}
    if(!samePosition(state_->nudge.delta,{})&&event->matches(QKeySequence::Undo)){
        cancelGesture();event->accept();return;
    }
    const bool bare=event->modifiers()==Qt::NoModifier;
    if(bare&&(key==Qt::Key_G||key==Qt::Key_S||key==Qt::Key_R)&&
       (state_->gesture==State::Gesture::None||(state_->precise&&!state_->fromHandle))&&
       !state_->pointPlacement&&!state_->flowPlacement&&state_->backgroundMode==BackgroundMode::None){
        if(!event->isAutoRepeat()){
            const bool vertex=state_->deviceDetail&&state_->selection.size()==1&&state_->entities.isEmpty();
            const auto tool=(key==Qt::Key_G||vertex)?HullTransform::Move:key==Qt::Key_S?HullTransform::Scale:
                !state_->deviceDetail&&state_->transformTool==HullTransform::Rotate?HullTransform::RotateMidship:HullTransform::Rotate;
            if(state_->precise)cancelGesture();
            setTransformTool(tool);
            if(onViewAction)onViewAction(tool==HullTransform::Move?"gizmo_move":tool==HullTransform::Scale?"gizmo_scale":
                                       tool==HullTransform::RotateMidship?"gizmo_rotate_midship":"gizmo_rotate");
            refreshTransformEditor();
        }
        event->accept();return;
    }
    if(state_->precise){auto &s=*state_;
        if(key==Qt::Key_Escape){cancelGesture();refreshTransformEditor();}
        else if(!s.fromHandle&&(key==Qt::Key_Return||key==Qt::Key_Enter)){if(s.axis)finishTransform();}
        else if(!s.fromHandle&&bare&&(key==Qt::Key_X||key==Qt::Key_Y||key==Qt::Key_Z)){
            s.axis=key-Qt::Key_X+1;s.press=s.last;s.digits.clear();
            applyTransformValue(s.dragTool==HullTransform::Scale?1.:0.);
        }
        else if(s.dragTool==HullTransform::Move&&bare&&key==Qt::Key_O){
            s.soft=!s.soft;rebuildInfluence();publishTransformPreview();
        }
        else if(!s.fromHandle&&s.axis&&(event->modifiers()&~Qt::KeyboardModifiers(Qt::KeypadModifier))==Qt::NoModifier){
            if(key==Qt::Key_Backspace)s.digits.chop(1);
            else if(key>=Qt::Key_0&&key<=Qt::Key_9&&s.digits.size()<16)s.digits+=QChar('0'+key-Qt::Key_0);
            else if((key==Qt::Key_Period||key==Qt::Key_Comma)&&!s.digits.contains('.'))s.digits+='.';
            else if(s.dragTool==HullTransform::Move&&!s.digits.isEmpty()&&s.digits.size()<18 && QStringLiteral("MCFTIN").contains(QChar(key)))s.digits+=QChar(key).toLower();
            else if(key==Qt::Key_Minus){if(s.digits.startsWith('-'))s.digits.remove(0,1);else s.digits.prepend('-');}
            else{event->accept();return;}
            if(s.digits.isEmpty())applyTransformValue(s.dragTool==HullTransform::Scale?1.:0.);
            else {double amount;if(typedTransformValue(amount))applyTransformValue(amount);}
        }
        event->accept();return;
    }
    if(pressNudgeKey(event)){event->accept();return;}
    if((key==Qt::Key_X||key==Qt::Key_Y||key==Qt::Key_Z) && event->modifiers()==Qt::NoModifier &&
       state_->gesture==State::Gesture::None && canTransform()){
        beginTransform(key-Qt::Key_X+1,mapFromGlobal(QCursor::pos()),false);event->accept();return;
    }
    if(key==Qt::Key_Escape&&state_->mountPicking()&&onMountPick){
        onMountPick(std::nullopt);event->accept();return;
    }
    if(key==Qt::Key_Escape&&state_->deferredHandle){
        discardDeferredHandle();event->accept();return;
    }
    if(key==Qt::Key_Escape){
        const bool cancelling=!state_->nudge.keys.isEmpty()||!samePosition(state_->nudge.delta,{})||
            state_->gesture!=State::Gesture::None||state_->backgroundMode!=BackgroundMode::None||state_->flowPlacement||state_->pointPlacement;
        hideNudgeEditor();
        setBackgroundMode(BackgroundMode::None);setFlowPlacement(false);setPointPlacement(false);
        if(onFlowPlacementEnded)onFlowPlacementEnded();
        if(onPointPlacementEnded)onPointPlacementEnded();
        refreshTransformEditor();
        if(!cancelling&&onViewAction)onViewAction("clear_selection");
        event->accept();
    }else QWidget::keyPressEvent(event);
}
void HullView::keyReleaseEvent(QKeyEvent* event) {
    auto& nudge=state_->nudge;
    if(!nudge.keys.contains(event->key())){QWidget::keyReleaseEvent(event);return;}
    if(!event->isAutoRepeat()){
        if(nudge.initialPulse)advanceNudge();
        nudge.keys.remove(event->key());
        if(nudge.keys.isEmpty()){
            nudge.pulse.stop();
            nudge.settle.start(180);
        }
    }
    event->accept();
}
void HullView::focusOutEvent(QFocusEvent* event) {
    // A completed tap may still be waiting out the interval between key presses.
    if(!state_->transformEditorContains(QApplication::focusWidget())&&
       (!state_->nudge.keys.isEmpty()||(!state_->nudge.preview&&samePosition(state_->nudge.delta,{}))))cancelGesture();
    QTimer::singleShot(0,this,[this]{refreshTransformEditor();});
    QWidget::focusOutEvent(event);
}
void HullView::focusInEvent(QFocusEvent* event) {
    QWidget::focusInEvent(event);
    refreshTransformEditor();
}
void HullView::leaveEvent(QEvent* event){if(state_->mountHover){state_->mountHover.reset();update();}if(state_->hoverAxis){state_->hoverAxis=0;unsetCursor();update();}updateInteractionHover(0);QWidget::leaveEvent(event);}
