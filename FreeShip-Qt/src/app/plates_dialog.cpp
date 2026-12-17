#include "layer_panel.h"
#include "app/studio_theme.h"
#include "app/ui_language.h"
#include "preferences_store.h"
#include "plates_dialog.h"
#include "spreadsheet_transfer.h"
#include "pdf_scale_inputs.h"
#include "pdf_export_dialog.h"
#include "paper_model_pdf.h"
#include "core/paper_tiles.h"
#include "plate_assembly.h"
#include "table_number.h"
#include "text_style.h"
#include "model_session.h"
#include "studio_ui.h"
#include "studio_motion.h"
#include <QToolButton>
#include <QAction>
#include "studio_automatic_number.h"
#include "studio_read_ui.h"
#include "studio_reserved_space.h"
#include "studio_sliding_choice.h"
#include "rotation_spotlight.h"
#include "render/winding_contours.h"
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QDoubleValidator>
#include "feedback_text.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QFormLayout>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QPersistentModelIndex>
#include <QFutureWatcher>
#include <QPromise>
#include <QThreadPool>
#include <QTableWidget>
#include <QHeaderView>
#include <QTreeWidget>
#include <QStyleOptionViewItem>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QBuffer>
#include <QPushButton>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSettings>
#include <QSplitter>
#include <QTimer>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyle>
#include <QElapsedTimer>
#include <QPaintEvent>
#include <QTemporaryDir>
#include <QApplication>
#include <QJsonArray>
#include <cmath>
#include <stdexcept>
#include <optional>
#include <limits>
#include <QtMath>

namespace {
constexpr auto plateRotationGuideKey = "tutorial/plate_rotation";
const QColor plateLongerEdge(216,57,44);
const QColor plateShorterEdge(20,100,202);
class PlateLayerTree final : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
protected:
    void mousePressEvent(QMouseEvent* event) override {
        if(event->button()==Qt::LeftButton){
            const auto at=event->position().toPoint();
            auto* row=itemAt(at);
            if(row&&!row->parent()){
                QStyleOptionViewItem option;
                initViewItemOption(&option);
                option.widget=this;
                option.rect=visualItemRect(row);
                option.features=QStyleOptionViewItem::HasCheckIndicator;
                const auto indicator=style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator,&option,this);
                if(at.x()>indicator.right()&&option.rect.contains(at)){
                    headerPress_=indexFromItem(row);
                    event->accept();
                    return;
                }
            }
        }
        QTreeWidget::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if(event->button()==Qt::LeftButton&&headerPress_.isValid()){
            auto* row=itemFromIndex(headerPress_);
            headerPress_=QModelIndex{};
            if(row==itemAt(event->position().toPoint()))row->setExpanded(!row->isExpanded());
            event->accept();
            return;
        }
        QTreeWidget::mouseReleaseEvent(event);
    }
private:
    QPersistentModelIndex headerPress_;
};
QPointF plateScreen(QPointF p){return {p.x(),-p.y()};}
class PlateView:public QGraphicsView {
    QPoint last_,press_;bool pan_=false,moved_=false;
    std::optional<QPointF> pivot_;
    QPointF previousArm_;
    bool rotated_=false;
    void turnTo(QPoint pos){
        const auto arm=QPointF(pos)-viewportTransform().map(*pivot_);
        if(QLineF({},arm).length()<4){previousArm_={};return;}
        if(!previousArm_.isNull()){
            const double cross=previousArm_.y()*arm.x()-previousArm_.x()*arm.y();
            const double degrees=qRadiansToDegrees(std::atan2(cross,QPointF::dotProduct(previousArm_,arm)));
            if(degrees!=0){
                rotateBy(degrees);
                rotated_=true;
            }
        }
        previousArm_=arm;
    }
    PlateEdgeHit pressedEdge_;
public:
    std::function<PlateEdgeHit(QPoint)> hitTest;
    std::function<void(PlateEdgeHit)> hover,picked;
    std::function<void(QPainter*)> overlay;
    std::function<std::optional<QPointF>(QPoint)> rotationCenter;
    std::function<void(double)> rotateBy;
    std::function<void()> rotationCompleted;
    std::function<void()> preparePaint;
    std::function<void(QPoint,QPoint)> plateMenu;
    void cancelRotation(){pivot_.reset();rotated_=false;}
    explicit PlateView(QGraphicsScene* scene,QWidget* parent):QGraphicsView(scene,parent){
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setProperty("studio_canvas_kind","plates");
        setMouseTracking(true);
    }
protected:
    void paintEvent(QPaintEvent* event)override{
        if(preparePaint)preparePaint();
        QGraphicsView::paintEvent(event);
    }
    void drawForeground(QPainter* painter,const QRectF& rect)override{
        QGraphicsView::drawForeground(painter,rect);
        if(overlay)overlay(painter);
    }
    void wheelEvent(QWheelEvent* e)override{
        const auto before=mapToScene(e->position().toPoint());double factor=std::pow(1.0015,e->angleDelta().y());
        double next=transform().m11()*factor;if(next>1e-6&&next<1e7){scale(factor,factor);const auto after=mapToScene(e->position().toPoint());translate(after.x()-before.x(),after.y()-before.y());hover(hitTest(e->position().toPoint()));}e->accept();
    }
    void leaveEvent(QEvent* e)override{if(hover)hover({});QGraphicsView::leaveEvent(e);}
    void mousePressEvent(QMouseEvent* e)override{
        press_=e->pos();moved_=false;
        if(e->button()==Qt::RightButton){pan_=true;last_=press_;hover({});setCursor(Qt::ClosedHandCursor);e->accept();return;}
        if(e->button()==Qt::LeftButton){
            if(e->modifiers().testFlag(Qt::ControlModifier)){
                pivot_=rotationCenter(press_);
                if(pivot_){previousArm_={};turnTo(press_);hover({});e->accept();return;}
            }
            pressedEdge_=hitTest(press_);
            if(pressedEdge_.valid()){hover(pressedEdge_);e->accept();return;}
            picked({});hover({});
        }
        QGraphicsView::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        if(pivot_&&e->buttons().testFlag(Qt::LeftButton)){turnTo(e->pos());e->accept();return;}
        if(e->buttons()&&(e->pos()-press_).manhattanLength()>=QApplication::startDragDistance())moved_=true;
        if(pan_){if(!moved_){e->accept();return;}auto delta=mapToScene(e->pos())-mapToScene(last_);translate(delta.x(),delta.y());last_=e->pos();e->accept();return;}
        if(pressedEdge_.valid()){if(moved_)hover({});e->accept();return;}
        if(!e->buttons())hover(hitTest(e->pos()));
        QGraphicsView::mouseMoveEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(e->button()==Qt::LeftButton&&pivot_){
            turnTo(e->pos());
            const bool completed=rotated_;
            cancelRotation();
            hover(hitTest(e->pos()));
            if(completed&&rotationCompleted)rotationCompleted();
            e->accept();return;
        }
        if(e->button()==Qt::RightButton&&pan_){
            pan_=false;unsetCursor();hover(hitTest(e->pos()));
            if(!moved_&&(e->pos()-press_).manhattanLength()<QApplication::startDragDistance()&&plateMenu)
                plateMenu(e->pos(),e->globalPosition().toPoint());
            e->accept();return;
        }
        if(e->button()==Qt::LeftButton&&pressedEdge_.valid()){
            const auto hit=hitTest(e->pos());
            if(!moved_&&(e->pos()-press_).manhattanLength()<QApplication::startDragDistance()&&pressedEdge_.sameStroke(hit))picked(hit);
            pressedEdge_={};hover(hit);e->accept();return;
        }
        QGraphicsView::mouseReleaseEvent(e);
    }
};
struct PlateStyle {bool fill=true,interior=false,errors=false,dimensions=false,names=true,submerged=true,boxes=false;std::array<bool,4> sections{true,true,true,true};};
void paintPlateBackground(QPainter& painter,const QRectF& rect,double gridX,double gridY){
    painter.fillRect(rect,Qt::white);QPen pen(QColor(220,225,232));pen.setCosmetic(true);painter.setPen(pen);
    if(gridX>0&&rect.width()/gridX<500){double first=std::ceil(rect.left()/gridX)*gridX;for(int i=0;i<501;++i){double x=first+i*gridX;if(x>rect.right())break;painter.drawLine(QPointF(x,rect.top()),QPointF(x,rect.bottom()));}}
    if(gridY>0&&rect.height()/gridY<500){double first=std::ceil(rect.top()/gridY)*gridY;for(int i=0;i<501;++i){double y=first+i*gridY;if(y>rect.bottom())break;painter.drawLine(QPointF(rect.left(),y),QPointF(rect.right(),y));}}
}
class PlateScene:public QGraphicsScene {
public:
    using QGraphicsScene::QGraphicsScene;
    double gridX=0,gridY=0;
    bool recordGeometry=false;
    bool exportNames=false;
protected:
    void drawBackground(QPainter* painter,const QRectF& rect)override{
        if(!recordGeometry)paintPlateBackground(*painter,rect,gridX,gridY);
    }
};

class PlateNameItem final:public QGraphicsSimpleTextItem {
public:
    PlateNameItem(const QString& name,QGraphicsItem* plate,const PlateScene& sheet)
        :QGraphicsSimpleTextItem(name,plate),sheet_(sheet){setAcceptedMouseButtons(Qt::NoButton);}
    void paint(QPainter* painter,const QStyleOptionGraphicsItem* option,QWidget* widget)override{
        if(sheet_.exportNames)QGraphicsSimpleTextItem::paint(painter,option,widget);
    }
private:
    const PlateScene& sheet_;
};

// A low-resolution coverage mask keeps placement queries independent of the
// number of segments in the unfolded mesh, including exposed section curves.
class PlateNameSpace {
public:
    explicit PlateNameSpace(QSize viewport)
        :mask_((viewport.width()+step-1)/step,(viewport.height()+step-1)/step,QImage::Format_RGB32){mask_.fill(Qt::black);}
    void add(QPainter& painter,const QTransform& transform,const QPainterPath& outline,
             const QVector<QLineF>& boundary,const QVector<fs::PlateCurve>& curves,const PlateStyle& style){
        painter.setWorldTransform(transform*QTransform::fromScale(1./step,1./step));
        painter.fillPath(outline,Qt::white);
        painter.drawLines(boundary);
        for(const auto& curve:curves)if(style.sections[curve.kind-1])painter.drawPolyline(curve.points);
        if(style.boxes)painter.drawRect(outline.boundingRect());
    }
    void measure(){
        const int pitch=mask_.width()+1;
        coverage_.fill(0,pitch*(mask_.height()+1));
        for(int y=0;y<mask_.height();++y){
            const auto* row=reinterpret_cast<const QRgb*>(mask_.constScanLine(y));
            int count=0;
            for(int x=0;x<mask_.width();++x){
                count+=qRed(row[x])!=0;
                coverage_[(y+1)*pitch+x+1]=coverage_[y*pitch+x+1]+count;
            }
        }
    }
    bool clear(const QRectF& box)const{
        const int l=qFloor(box.left()/step),r=qCeil(box.right()/step);
        const int t=qFloor(box.top()/step),b=qCeil(box.bottom()/step),pitch=mask_.width()+1;
        return l>=0&&t>=0&&r<=mask_.width()&&b<=mask_.height()&&
               coverage_[b*pitch+r]-coverage_[t*pitch+r]-coverage_[b*pitch+l]+coverage_[t*pitch+l]==0;
    }
    QImage& mask(){return mask_;}
private:
    static constexpr int step=4;
    QImage mask_;
    QVector<int> coverage_;
};

class PlateItem:public QGraphicsItem {
public:
    quint64 paintCalls=0;
    bool exactGeometry=false;
    fs::DevelopedPlate& plate;PlateStyle style;QPainterPath fill,under,screenFill,screenUnder;QVector<QLineF> boundary,inner,positive,negative;
    QColor underwaterColor;QVector<fs::PlateCurve> screenCurves;
    QVector<int> boundaryIndices;
    QHash<int,int> seamByEdge;
    std::function<void()> changed,selected;
    QRectF nameInkBounds;
    PlateItem(fs::DevelopedPlate& p,double waterline,QColor waterColor):plate(p),underwaterColor(waterColor){
        setFlags(ItemIsMovable|ItemIsSelectable|ItemSendsGeometryChanges);
        setCacheMode(DeviceCoordinateCache);
        screenCurves=p.curves;for(auto& curve:screenCurves)for(auto& point:curve.points)point=plateScreen(point);
        fs::WindingContours outline,wetOutline;QVector<QPointF> vertices;vertices.reserve(p.points.size());
        for(auto point:p.points)vertices.append(plateScreen(point));
        std::map<std::pair<int,int>,int> crossings;
        auto crossing=[&](int a,int b){if(a>b)std::swap(a,b);const std::pair<int,int> key{a,b};
            auto found=crossings.find(key);if(found!=crossings.end())return found->second;
            const double za=p.original[a].z()-waterline,zb=p.original[b].z()-waterline;
            const int id=vertices.size();vertices.append(plateScreen(p.points[a]+(p.points[b]-p.points[a])*(za/(za-zb))));crossings.emplace(key,id);return id;};
        for(const auto& face:p.faces){QPolygonF poly;for(int i:face)poly<<plateScreen(p.points[i]);fill.addPolygon(poly);fill.closeSubpath();
            outline.add(face);
            // Clip each original face at the design waterline in its affine
            // unfolded coordinates. This is display shading only.
            for(int t=2;t<face.size();++t){QVector<QPair<QPointF,double>> polygon;
                const QVector<int> triangle{face[0],face[t-1],face[t]};QVector<int> wet;
                for(int j=0;j<3;++j){const int a=triangle[j],b=triangle[(j+1)%3];const double za=p.original[a].z()-waterline,zb=p.original[b].z()-waterline;
                    if(za<=0)wet.append(a);if((za<0&&zb>0)||(za>0&&zb<0))wet.append(crossing(a,b));}
                if(wet.size()>=3)wetOutline.add(wet);
                for(int i:{face[0],face[t-1],face[t]})polygon.append({p.points[i],p.original[i].z()-waterline});
                QPolygonF clipped;for(int j=0;j<polygon.size();++j){auto a=polygon[j],b=polygon[(j+1)%polygon.size()];
                    if(a.second<=0)clipped<<plateScreen(a.first);
                    if((a.second<0&&b.second>0)||(a.second>0&&b.second<0))clipped<<plateScreen(a.first+(b.first-a.first)*(a.second/(a.second-b.second)));}
                if(clipped.size()>=3){under.addPolygon(clipped);under.closeSubpath();}
            }
        }
        fill.setFillRule(Qt::WindingFill);under.setFillRule(Qt::WindingFill);
        screenFill=outline.path(vertices);screenUnder=wetOutline.path(vertices);
        for(int i=0;i<p.edges.size();++i){const auto& e=p.edges[i];if(e.boundary)boundaryIndices.append(i);QLineF line(plateScreen(p.points[e.a]),plateScreen(p.points[e.b]));(e.boundary?boundary:inner).append(line);
            if(e.error>1e-7)positive.append(line);else if(e.error< -1e-7)negative.append(line);}
        nameInkBounds=screenFill.boundingRect();
        for(const auto& curve:screenCurves)nameInkBounds=nameInkBounds.united(curve.points.boundingRect());
    }
    QRectF boundingRect()const override{return fill.boundingRect();}
    QPainterPath shape()const override{return fill;}
    void paint(QPainter* painter,const QStyleOptionGraphicsItem*,QWidget*)override{
        ++paintCalls;painter->setRenderHint(QPainter::Antialiasing);painter->setPen(Qt::NoPen);
        // Screen contours retain identical winding while omitting cancelling internal edges.
        if(style.fill){painter->fillPath(exactGeometry?fill:screenFill,plate.color);if(style.submerged)painter->fillPath(exactGeometry?under:screenUnder,underwaterColor);}
        auto lines=[&](const QVector<QLineF>& ls,QColor c,double width){QPen pen(c);pen.setWidthF(width);pen.setCosmetic(true);painter->setPen(pen);painter->drawLines(ls);};
        if(style.interior)lines(inner,QColor(174,183,194),.7);
        lines(boundary,isSelected()?QColor(0,117,190):QColor(39,55,73),isSelected()?2:1);
        if(style.errors){lines(positive,plateLongerEdge,1.4);lines(negative,plateShorterEdge,1.4);}
        for(const auto& c:screenCurves)if(style.sections[c.kind-1]){QPen pen(c.color);pen.setCosmetic(true);painter->setPen(pen);painter->drawPolyline(c.points);}
        if(style.boxes){QPen pen(QColor(140,150,165),1,Qt::DashLine);pen.setCosmetic(true);painter->setPen(pen);painter->setBrush(Qt::NoBrush);painter->drawRect(boundingRect());}
    }
    QVariant itemChange(GraphicsItemChange change,const QVariant& value)override{
        if(change==ItemPositionHasChanged){plate.offset={pos().x(),-pos().y()};if(changed)changed();}
        if(change==ItemSelectedHasChanged&&value.toBool()&&selected)selected();
        return QGraphicsItem::itemChange(change,value);
    }
};

// Print and exports draw the original paths at the destination resolution.
class UncachedPlateRender {
    QVector<QPair<PlateItem*,QGraphicsItem::CacheMode>> saved_;
public:
    explicit UncachedPlateRender(const QVector<QGraphicsItem*>& items){
        for(auto* item:items){
            auto* plate=static_cast<PlateItem*>(item);
            saved_.append({plate,plate->cacheMode()});
            plate->exactGeometry=true;
            plate->setCacheMode(QGraphicsItem::NoCache);
        }
    }
    ~UncachedPlateRender(){
        for(const auto& [plate,mode]:saved_){
            plate->exactGeometry=false;
            plate->setCacheMode(mode);
        }
    }
};
}
PlatesDialog::PlatesDialog(ModelSession& session,bool hidden,QWidget* parent):QDialog(parent),session_(session),hidden_(hidden){
    if(!hidden_)rotationGuideSettings_=PreferencesStore::defaultFilename()+".views.ini";
    setStudioWindowIcon(this,"Face");
    setProperty("calculation_title_source",QStringLiteral("板材展开"));setWindowTitle(uiText("板材展开"));resize(1320,850);if(hidden)setAttribute(Qt::WA_DontShowOnScreen);
    auto* layout=new QVBoxLayout(this);auto* tools=new QHBoxLayout;layout->addLayout(tools);
    auto button=[&](QString text,QString op,std::function<void()> fn){auto*b=new QPushButton(text,this);b->setProperty("plates_action",op);connect(b,&QPushButton::clicked,this,fn);tools->addWidget(b);return b;};
    for(const auto& pair:QVector<QPair<QString,QString>>{{"展开图","dxf"},{"坐标表","txt"},{"展开数据","json"},{"图片","png"},{"展开图","pdf"}}){
        auto* control=button(uiText(pair.first),pair.second,[this,format=pair.second]{chooseExport(format);});
        const auto refreshFormat=[control,pair]{setStudioFormatButton(control,pair.second,uiText("导出 ")+uiText(pair.first)+" ("+pair.second.toUpper()+")");};
        refreshFormat();bindUiRefresh(control,refreshFormat);
    }
    auto* paperModel=button(uiText("纸模纸样"),"paper_model",[this]{choosePaperModel();});
    paperModel->setIcon(studioFormatWindowIcon("PDF"));
    bindUiText(paperModel,"text","纸模纸样");
    tools->addStretch();
    rotationPresets_=new QWidget(this);
    auto* presetLayout=new QHBoxLayout(rotationPresets_);presetLayout->setContentsMargins(0,0,0,0);
    for(int angle:{-90,-5,-1,0,1,5,90}){
        auto* preset=new QPushButton(QString::number(angle)+QChar(0x00b0),rotationPresets_);
        preset->setFixedWidth(preset->fontMetrics().horizontalAdvance(QStringLiteral("-90°"))+20);
        preset->setAutoDefault(false);preset->setProperty("plate_angle",angle);
        presetLayout->addWidget(preset);
        connect(preset,&QPushButton::clicked,this,[this,angle]{
            const int row=currentPlate();
            if(!data_||row<0||session_.busy()||!data_->plates[row].visible)return;
            data_->plates[row].rotation=angle;placePlate(row);
        });
    }
    tools->addWidget(rotationPresets_);rotationPresets_->hide();tools->addStretch();
    connect(this,&QDialog::finished,rotationPresets_,&QWidget::hide);
    auto* splitter=new QSplitter(this);layout->addWidget(splitter,1);
    auto* sidebarSplit=new QSplitter(Qt::Vertical,splitter);
    sidebarSplit->setChildrenCollapsible(false);
    sidebarSplit->setMinimumWidth(330);
    auto* layerPanel=new QFrame;
    layerPanel->setObjectName("PlateLayerSelection");
    setStudioStyle(layerPanel,"QFrame#PlateLayerSelection{background:#fafcfa;border:1px solid #a8c0b5;border-radius:6px;}"
        "QTreeWidget#PlateLayerTree{background:#fafcfa;border:0;}"
        "QTreeView#PlateLayerTree::item{min-height:24px;}"
        "QTreeView#PlateLayerTree::item:selected{background:#e0eee6;color:#234d42;}"
        "QTreeView#PlateLayerTree::item:disabled{background:transparent;color:#7c8e85;}");
    auto* layersLayout=new QVBoxLayout(layerPanel);layersLayout->setContentsMargins(12,10,8,8);
    auto* layerHeading=new QLabel;
    layerHeading->setProperty("studio_content_role","section_heading");
    bindUiText(layerHeading,"text","选择图层");layersLayout->addWidget(layerHeading);
    layerTree_=new PlateLayerTree;
    layerTree_->setObjectName("PlateLayerTree");
    layerTree_->setHeaderHidden(true);
    layerTree_->setUniformRowHeights(true);
    layerTree_->setExpandsOnDoubleClick(false);
    layerTree_->setTextElideMode(Qt::ElideNone);
    layerTree_->header()->setStretchLastSection(false);
    layerTree_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layerTree_->setMinimumHeight(170);
    layerTree_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    applyStudioScrollbars(layerTree_);
    layersLayout->addWidget(layerTree_,1);
    sidebarSplit->addWidget(layerPanel);
    auto* sidebar=new QWidget;auto* side=new QVBoxLayout(sidebar);
    side->setSizeConstraint(QLayout::SetMinimumSize);
    auto* gridForm=new QFormLayout;side->addLayout(gridForm);
    for (int axis = 0; axis < 2; ++axis) {
        const QString caption = axis ? "网格间距 Y" : "网格间距 X";
        auto* input = new StudioAutomaticNumber("不显示", caption);
        input->manualFallback = QStringLiteral("1");
        auto* validator = new QDoubleValidator(0.000001, 1e9, 6, input->value);
        validator->setNotation(QDoubleValidator::StandardNotation);
        auto numericLocale = QLocale::c();
        numericLocale.setNumberOptions(QLocale::RejectGroupSeparator);
        validator->setLocale(numericLocale);
        input->value->setValidator(validator);
        input->setProperty("plate_field", axis ? "grid_y" : "grid_x");
        gridInputs_[axis] = input;
        gridUnits_[axis] = new QLabel;
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        row->addWidget(input, 1);
        row->addWidget(gridUnits_[axis]);
        auto* label = new QLabel;
        bindUiText(label, "text", caption);
        gridForm->addRow(label, row);
        input->modeChanged = [this] { updateGrid(); };
        connect(input->value, &QLineEdit::textEdited, this, [this, input, axis] {
            if (!input->value->hasAcceptableInput()) return;
            gridSpacing_[axis] = input->value->text().toDouble();
            updateGrid();
        });
    }
    fontSize_=new QSpinBox;fontSize_->setRange(6,36);fontSize_->setValue(10);
    fontSize_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    gridForm->addRow(uiText("标注字号"),fontSize_);connect(fontSize_,qOverload<int>(&QSpinBox::valueChanged),this,[this]{updateItems();});
    metrics_=new QTableWidget(7,3);metrics_->setObjectName("PlateMetrics");metrics_->setProperty("studio_content_role","result_data");
    const auto refreshHeaders=[this]{metrics_->setHorizontalHeaderLabels({uiText("参数"),uiText("数值"),uiText("单位")});};
    refreshHeaders();bindUiRefresh(metrics_,refreshHeaders);metrics_->verticalHeader()->hide();
    metrics_->setEditTriggers(QAbstractItemView::NoEditTriggers);metrics_->setSelectionMode(QAbstractItemView::NoSelection);
    metrics_->setItemDelegate(new StudioWidgetCellDelegate(metrics_));metrics_->setAlternatingRowColors(false);metrics_->setShowGrid(false);
    metrics_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);metrics_->horizontalHeader()->setStretchLastSection(false);
    metrics_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);metrics_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setStudioStyle(metrics_,"QTableWidget#PlateMetrics{background:#ffffff;border:1px solid #d8e2dc;border-radius:6px;color:#24463d} QTableWidget#PlateMetrics::item{border:0;border-bottom:1px solid #edf1ee;padding:5px 7px;} QTableWidget#PlateMetrics QHeaderView::section{background:#eef3f0;border:0;padding:6px;color:#365e50;}");
    metrics_->hide();side->addWidget(metrics_);
    diagnosticNote_=new StudioMessage(StudioMessageRole::Warning);diagnosticNote_->hide();side->addWidget(diagnosticNote_);
    plateNote_=new StudioMessage(StudioMessageRole::Explanation,uiText("展开误差不等于材料成形余量。"));side->addWidget(plateNote_);
    auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(sidebar);scroll->setMinimumHeight(125);
    applyStudioScrollbars(scroll);sidebarSplit->addWidget(scroll);
    sidebarSplit->setSizes({490,260});
    scene_=new PlateScene(this);view_=new PlateView(scene_,this);view_->setTransformationAnchor(QGraphicsView::NoAnchor);view_->setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing);splitter->addWidget(view_);splitter->setSizes({400,900});
    status_=new StudioMessage(StudioMessageRole::Feedback);status_->enableMathNotation();status_->setObjectName("PlateStatus");layout->addWidget(status_);
    auto* sheetView=static_cast<PlateView*>(view_);
    sheetView->preparePaint=[this]{
        const auto camera=view_->viewportTransform();
        const auto viewport=view_->viewport()->size();
        for(auto* item:items_){
            auto* plate=static_cast<PlateItem*>(item);
            if(!plate->isVisible()||plate->exactGeometry)continue;
            const auto bounds=plate->deviceTransform(camera).mapRect(plate->boundingRect()).toAlignedRect();
            // Qt scrolls partial item pixmaps for plates larger than the
            // viewport. At fractional DPI their exposed strips can leave gaps.
            const bool fits=bounds.width()+2<=viewport.width()&&bounds.height()+2<=viewport.height();
            const auto mode=fits?QGraphicsItem::DeviceCoordinateCache:QGraphicsItem::NoCache;
            if(plate->cacheMode()!=mode)plate->setCacheMode(mode);
        }
    };
    auto* overlayLayout=new QVBoxLayout(view_->viewport());
    overlayLayout->setContentsMargins(10,10,10,10);
    auto* viewRow=new QHBoxLayout;
    viewRow->setSpacing(8);
    overlayLayout->addLayout(viewRow);
    overlayLayout->setSizeConstraint(QLayout::SetNoConstraint);
    viewButton_=new QToolButton(view_->viewport());
    viewButton_->setObjectName("PlateViewButton");
    viewButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    viewButton_->setIcon(studioIcon("Observe"));
    viewButton_->setMinimumHeight(32);
    setStudioStyle(viewButton_,"QToolButton#PlateViewButton::menu-indicator { image:none; width:0; height:0; }");
    bindUiText(viewButton_,"text","视图");
    auto* menu=new QMenu(viewButton_);
    menu->setObjectName("PlateViewMenu");
    auto toggle=[this,menu](const char* label,const char* icon,const char* field,bool checked){
        auto* action=menu->addAction(studioIcon(icon),QString{});
        bindUiText(action,"text",label);
        action->setProperty("plate_display",QString::fromLatin1(field));
        action->setCheckable(true);
        action->setChecked(checked);
        connect(action,&QAction::toggled,this,[this]{updateItems();});
        return action;
    };
    fill_=toggle("填色","FillColor","fill",true);
    submerged_=toggle("水下着色","Waterlines","submerged",true);
    interior_=toggle("内部边","InteriorEdges","interior",false);
    errors_=toggle("边长误差","CheckEdges","errors",false);
    names_=toggle("板片名称","PartName","names",true);
    dimensions_=toggle("角点坐标（当前布局）","Dimensions","dimensions",false);
    boxes_=toggle("包围框","CropFrame","boxes",false);
    sections_[0]=toggle("横剖线","Stations","section1",true);
    sections_[1]=toggle("纵剖线","Buttocks","section2",true);
    sections_[2]=toggle("水线","Waterlines","section3",true);
    sections_[3]=toggle("斜剖线","Diagonals","section4",true);
    studio_motion::installMenu(menu);
    viewButton_->setMenu(menu);
    viewButton_->setPopupMode(QToolButton::InstantPopup);
    viewRow->addWidget(viewButton_,0,Qt::AlignVCenter);
    auto* errorLegend=new QFrame(view_->viewport());
    errorLegend_=errorLegend;
    errorLegend->setObjectName("PlateEdgeErrorLegend");
    errorLegend->setAttribute(Qt::WA_TransparentForMouseEvents);
    setStudioStyle(errorLegend,"QFrame#PlateEdgeErrorLegend { background:#ffffff; border:1px solid #d8e2dc; border-radius:5px; }");
    auto* legendRow=new QHBoxLayout(errorLegend);
    legendRow->setContentsMargins(8,4,8,4);
    legendRow->setSpacing(6);
    legendRow->setSizeConstraint(QLayout::SetFixedSize);
    for(const auto& [color,caption]:{std::pair{plateLongerEdge,"展开后变长"},std::pair{plateShorterEdge,"展开后变短"}}){
        if(legendRow->count())legendRow->addSpacing(6);
        auto* swatch=new QLabel(errorLegend);
        swatch->setFixedSize(24,3);
        QPixmap line(24,3);
        line.fill(color);
        swatch->setPixmap(line);
        legendRow->addWidget(swatch,0,Qt::AlignVCenter);
        auto* label=new QLabel(errorLegend);
        bindUiText(label,"text",caption);
        legendRow->addWidget(label);
    }
    viewRow->addWidget(errorLegend,0,Qt::AlignVCenter);
    viewRow->addStretch();
    overlayLayout->addStretch();
    errorLegend->setVisible(errors_->isChecked());
    connect(errors_,&QAction::toggled,errorLegend,&QWidget::setVisible);
    const auto openPlateMenu=[this](int row,QPoint global){
        if(!data_||session_.busy())return;
        if(row<0)row=currentPlate();
        if(row<0||row>=data_->plates.size()||!data_->plates[row].visible)return;
        setCurrentPlate(row);
        const QPersistentModelIndex target(layerTree_->indexFromItem(plateRows_[row]));
        auto* menu=new QMenu(view_);
        menu->setObjectName("PlateContextMenu");
        auto* mirror=menu->addAction(studioIcon("Mirror"),uiText("镜像翻转"));
        mirror->setProperty("plate_operation","mirror");
        connect(mirror,&QAction::triggered,this,[this,target]{
            const int row=plateIndex(layerTree_->itemFromIndex(target));
            if(!target.isValid()||!data_||session_.busy()||row<0||row>=data_->plates.size()||!data_->plates[row].visible)return;
            auto& plate=data_->plates[row];
            plate.mirrored=!plate.mirrored;placePlate(row);
        });
        connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
        menu->popup(global);
    };
    sheetView->plateMenu=[this,openPlateMenu](QPoint pos,QPoint global){openPlateMenu(plateAt(pos),global);};
    layerTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(layerTree_,&QTreeWidget::customContextMenuRequested,this,[this,openPlateMenu](QPoint pos){
        const int row=plateIndex(layerTree_->itemAt(pos));
        if(row>=0)openPlateMenu(row,layerTree_->viewport()->mapToGlobal(pos));
    });
    sheetView->rotationCenter=[this](QPoint pos)->std::optional<QPointF>{
        if(!data_||session_.busy())return {};
        const int row=plateAt(pos);
        if(row<0)return {};
        setCurrentPlate(row);
        return items_[row]->mapToScene(plateScreen(data_->plates[row].bounds.center()));
    };
    sheetView->rotateBy=[this](double degrees){
        const int row=currentPlate();
        if(!data_||row<0||degrees==0)return;
        data_->plates[row].rotation=std::remainder(data_->plates[row].rotation+degrees,360.);
        placePlate(row);
        rotationPresets_->show();
    };
    sheetView->rotationCompleted=[this]{finishRotationGuide(true);};
    sheetView->hitTest=[this](QPoint pos){return edgeAt(pos);};
    sheetView->hover=[this](PlateEdgeHit hit){
        if(hovered_.sameStroke(hit))return;
        hovered_=hit;view_->viewport()->update();
    };
    sheetView->picked=[this](PlateEdgeHit hit){
        rotationPresets_->hide();
        if(!hit.valid()&&seam_<0&&!singleEdge_.valid())return;
        highlightSeam(hit.seam,hit.valid()&&hit.seam<0);
        if(hit.valid()&&hit.seam<0)singleEdge_=hit;
    };
    sheetView->overlay=[this](QPainter* painter){
        const int row=currentPlate();
        if(data_&&row>=0&&row<items_.size()&&items_[row]->isVisible()){
            const auto& plate=data_->plates[row];
            if(plate.metrics["max_face_area_error"].toDouble()>plate.metrics["reference_area"].toDouble()*1e-7){
                painter->save();
                QPen pen(QColor(189,100,11),2);pen.setCosmetic(true);
                painter->setPen(pen);painter->setBrush(QColor(246,155,41,75));
                for(int face:plate.worstFaces){
                    QPolygonF outline;
                    for(int vertex:plate.faces[face])outline.append(items_[row]->mapToScene(plateScreen(plate.points[vertex])));
                    painter->drawPolygon(outline);
                }
                painter->restore();
            }
        }
        drawPlateNames(*painter);
        if(seam_<0&&!hovered_.valid()&&!singleEdge_.valid())return;
        painter->save();painter->setRenderHint(QPainter::Antialiasing);
        auto draw=[&](PlateEdgeHit hit,QColor color,double width){
            const int index=hit.plate;
            auto* item=items_[index];if(!item->isVisible())return;
            const auto& p=data_->plates[index];QVector<QLineF> lines;
            auto append=[&](int edge){
                const auto& e=p.edges[edge];
                lines.append(QLineF(item->mapToScene(plateScreen(p.points[e.a])),item->mapToScene(plateScreen(p.points[e.b]))));
            };
            if(hit.seam<0)append(hit.edge);
            else {
                const auto& s=seams_[hit.seam];for(auto [a,b]:s.segments)append(index==s.left?a:b);
            }
            QPen pen(Qt::white,width+2,Qt::SolidLine,Qt::RoundCap);pen.setCosmetic(true);
            painter->setPen(pen);painter->drawLines(lines);
            pen.setColor(color);pen.setWidthF(width);
            painter->setPen(pen);painter->drawLines(lines);
        };
        if(seam_>=0){
            for(int plate:{seams_[seam_].left,seams_[seam_].right})
                draw({plate,-1,seam_},plateSeamColor,3);
        }
        if(singleEdge_.valid())draw(singleEdge_,plateSeamColor,3);
        if(hovered_.valid()){
            bool selected=(hovered_.seam>=0&&seam_==hovered_.seam)||hovered_.sameStroke(singleEdge_);
            draw(hovered_,selected?plateSeamColor:plateHoverColor,selected?4:2.5);
        }
        if(seam_>=0){
            const auto& seam=seams_[seam_];
            const auto sceneToView=painter->worldTransform();
            painter->resetTransform();
            const QRectF viewport=view_->viewport()->rect();
            QVector<QRectF> occupied{viewButton_->geometry()};
            if(!errorLegend_->isHidden())occupied.append(errorLegend_->geometry());
            for(const auto& name:namePlacements_)occupied.append(name.rect);
            for(int plate:{seam.left,seam.right}){
                if(!items_[plate]->isVisible())continue;
                for(int end=0;end<seam.ends.size();++end){
                    const auto [left,right]=seam.ends[end];
                    const int vertex=plate==seam.left?left:right;
                    const auto local=plateScreen(data_->plates[plate].points[vertex]);
                    const auto anchor=sceneToView.map(items_[plate]->mapToScene(local));
                    if(!viewport.contains(anchor))continue;
                    painter->setBrush(plateSeamColor);
                    painter->setPen(QPen(Qt::white,1));
                    painter->drawEllipse(anchor,3.5,3.5);
                    const QString label=seam.endLabel(end);
                    const QFontMetricsF metrics(painter->font());
                    const QSizeF size(metrics.horizontalAdvance(label)+8,metrics.height()+2);
                    auto freeSpace=[&](const QRectF& box){
                        const auto margin=box.adjusted(-2,-2,2,2);
                        if(!viewport.contains(margin))return false;
                        for(const auto& used:occupied)if(used.intersects(margin))return false;
                        for(auto* entry:items_){
                            const auto* item=static_cast<PlateItem*>(entry);
                            if(!item->isVisible())continue;
                            const auto t=item->deviceTransform(sceneToView);
                            if(!t.mapRect(item->boundingRect()).intersects(margin))continue;
                            QPainterPath rect;rect.addRect(margin);
                            if(item->screenFill.intersects(t.inverted().map(rect)))return false;
                        }
                        return true;
                    };
                    QRectF chosen;
                    // Try nearby white space first, then the nearest free cell on the sheet.
                    for(double gap:{6.,14.,24.,40.,64.}){
                        for(const QPointF dir:{QPointF(0,-1),{0,1},{-1,0},{1,0},{-1,-1},{1,-1},{-1,1},{1,1}}){
                            QRectF box({},size);
                            box.moveCenter(anchor+QPointF(dir.x()*(gap+size.width()/2),dir.y()*(gap+size.height()/2)));
                            if(freeSpace(box)){chosen=box;break;}
                        }
                        if(!chosen.isEmpty())break;
                    }
                    if(chosen.isEmpty()){
                        double nearest=std::numeric_limits<double>::infinity();
                        for(double y=3;y+size.height()+2<viewport.height();y+=size.height()+2)
                            for(double x=3;x+size.width()+2<viewport.width();x+=size.width()+2){
                                const QRectF box(QPointF(x,y),size);
                                const double distance=QLineF(anchor,box.center()).length();
                                if(distance<nearest&&freeSpace(box)){nearest=distance;chosen=box;}
                            }
                    }
                    if(chosen.isEmpty())continue;
                    occupied.append(chosen);
                    painter->setPen(QPen(plateSeamColor,1));
                    painter->drawLine(anchor,chosen.center());
                    painter->setBrush(Qt::white);
                    painter->drawRoundedRect(chosen,3,3);
                    painter->drawText(chosen,Qt::AlignCenter,label);
                }
            }
        }
        painter->restore();
    };
    connect(layerTree_,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item){
        if(!updating_)select(plateIndex(item));
    });
    connect(layerTree_,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem* item){
        if(updating_)return;
        if(item->parent()){
            const int index=plateIndex(item);
            if(item->isDisabled())return;
            if(item->checkState(0)==Qt::Checked)hiddenPlates_.remove(index);
            else hiddenPlates_.insert(index);
            syncPlateVisibility();
        }else{
            layerOverrides_.insert(item->data(0,Qt::UserRole).toULongLong(),item->checkState(0)==Qt::Checked);
            failure_.clear();
            syncPlateVisibility();
            QTimer::singleShot(0,this,&PlatesDialog::generateIfNeeded);
        }
    });
    refreshState();
}
int PlatesDialog::plateIndex(const QTreeWidgetItem* item){
    return item&&item->parent()?item->data(0,Qt::UserRole).toInt():-1;
}
int PlatesDialog::currentPlate() const{
    return plateIndex(layerTree_->currentItem());
}
void PlatesDialog::setCurrentPlate(int index){
    auto* item=index>=0?plateRows_.value(index):nullptr;
    if(item&&item->isDisabled())item=nullptr;
    if(item)item->parent()->setExpanded(true);
    layerTree_->setCurrentItem(item);
}
void PlatesDialog::rebuildLayerTree(){
    const QSignalBlocker block(layerTree_);
    const auto model=session_.model();
    if(model&&treeModel_&&model->documentId!=treeModel_->documentId)layerOverrides_.clear();
    treeModel_=model;
    const int current=currentPlate();
    QHash<fs::EntityId,bool> expanded;
    for(auto it=layerRows_.cbegin();it!=layerRows_.cend();++it)
        if(it.value()->childCount())expanded.insert(it.key(),it.value()->isExpanded());

    layerRows_.clear();plateRows_.clear();layerTree_->clear();occupiedLayers_.clear();
    if(!model)return;
    for(const auto& face:model->faces)occupiedLayers_.insert(face.layer);
    const bool marked=std::any_of(model->layers.cbegin(),model->layers.cend(),[this](const auto& layer){
        return layer.developable&&occupiedLayers_.contains(layer.id);
    });
    for(const auto& layer:model->layers){
        auto* row=new QTreeWidgetItem(layerTree_,{layerDisplayName(layer)});
        row->setFlags(Qt::ItemIsEnabled|Qt::ItemIsUserCheckable);
        row->setData(0,Qt::UserRole,qulonglong(layer.id));
        const bool occupied=occupiedLayers_.contains(layer.id);
        if(!occupied)row->setToolTip(0,uiText("无控制面"));
        row->setCheckState(0,layerOverrides_.value(layer.id,occupied&&(!marked||layer.developable))?Qt::Checked:Qt::Unchecked);
        layerRows_.insert(layer.id,row);
    }
    if(!data_)return;
    for(int i=0;i<data_->plates.size();++i){
        const auto& plate=data_->plates[i];
        auto* parent=layerRows_.value(plate.layerId);
        auto* row=parent?new QTreeWidgetItem(parent,{plate.name}):nullptr;
        plateRows_.append(row);
        if(!row)continue;
        row->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsUserCheckable|Qt::ItemNeverHasChildren);
        row->setData(0,Qt::UserRole,i);
        const bool enabled=parent->checkState(0)==Qt::Checked;
        row->setDisabled(!enabled);
        row->setCheckState(0,enabled&&!hiddenPlates_.contains(i)?Qt::Checked:Qt::Unchecked);
    }
    for(auto it=layerRows_.cbegin();it!=layerRows_.cend();++it)
        it.value()->setExpanded(expanded.value(it.key(),it.value()->checkState(0)==Qt::Checked));
    if(auto* row=plateRows_.value(current);row&&!row->isDisabled())layerTree_->setCurrentItem(row);
}
void PlatesDialog::syncPlateVisibility(){
    if(!data_)return;
    const QSignalBlocker block(layerTree_);
    static_cast<PlateView*>(view_)->cancelRotation();
    hovered_={};
    for(int i=0;i<data_->plates.size();++i){
        auto* row=plateRows_.value(i);
        if(!row)continue;
        const bool enabled=row->parent()->checkState(0)==Qt::Checked;
        const bool visible=enabled&&!hiddenPlates_.contains(i);
        row->setDisabled(!enabled);
        row->setCheckState(0,visible?Qt::Checked:Qt::Unchecked);
        data_->plates[i].visible=visible;
        if(i<items_.size())items_[i]->setVisible(visible);
    }
    if(const int active=currentPlate();active>=0&&!data_->plates[active].visible){
        setCurrentPlate(-1);
        select(-1);
    }else{
        if(seam_>=0&&(!data_->plates[seams_[seam_].left].visible||!data_->plates[seams_[seam_].right].visible))
            highlightSeam(-1);
        if(singleEdge_.valid()&&!data_->plates[singleEdge_.plate].visible)singleEdge_={};
        refreshState();
        refreshDiagnosticFaces();
    }
    nameLayoutDirty_=true;
    view_->viewport()->update();
}
void PlatesDialog::generateIfNeeded(){
    if(session_.busy()||!session_.model())return;
    if(treeModel_!=session_.model())rebuildLayerTree();
    QSet<fs::EntityId> cached;
    if(data_&&session_.calculationSnapshotCurrent()&&resultModel_&&resultModel_->revision==treeModel_->revision)
        for(const auto& plate:data_->plates)cached.insert(plate.layerId);
    QJsonArray ids;
    bool chosen=false;
    requestLayers_.clear();
    for(const auto& layer:treeModel_->layers){
        if(!occupiedLayers_.contains(layer.id)||layerRows_.value(layer.id)->checkState(0)!=Qt::Checked)continue;
        chosen=true;
        if(cached.contains(layer.id))continue;
        ids.append(qint64(layer.id));requestLayers_.insert(layer.id);
    }
    if(ids.isEmpty()){
        if(!chosen)status_->setMessage(uiText("没有可展开的板片。请确认所选图层含有曲面。"),StudioMessageRole::Explanation);
        else if(failure_.isEmpty()&&!completionMessage_.isEmpty())status_->setMessage(completionMessage_,StudioMessageRole::Feedback);
        refreshState();
        return;
    }
    failure_.clear();
    status_->setMessage(uiText("正在生成展开图…"),StudioMessageRole::Feedback,true);
    if(!session_.developPlates(ids))requestLayers_.clear();
    refreshState();
}
void PlatesDialog::previewAssembly(){
    if(!data_)return;
    auto* snapshot=data_.get();
    const int chosen=showPlateAssembly(*data_,seams_,seam_,this);
    if(snapshot==data_.get())highlightSeam(chosen);
}
void PlatesDialog::reject(){if(session_.isCalculationSession()){QDialog::reject();return;}if(session_.busy()){session_.cancelPlates();status_->setMessage(uiText("正在取消…"),StudioMessageRole::Feedback,true);return;}QDialog::reject();}
void PlatesDialog::refreshState(){
    if(treeModel_!=session_.model())rebuildLayerTree();
    const bool idle=!session_.busy(),result=hasResult();
    const bool visible=result&&std::any_of(data_->plates.cbegin(),data_->plates.cend(),[](const auto& p){return p.visible;});
    const int row=currentPlate();
    const bool selected=result&&row>=0&&row<data_->plates.size()&&data_->plates[row].visible;
    if(!idle||!selected)rotationPresets_->hide();
    if(session_.calculationQueued())status_->setMessage(uiText("排队中")+QString(" · %1").arg(session_.calculationQueuePosition()),StudioMessageRole::Feedback);
    else if(!idle&&property("calculation_was_queued").toBool())status_->setMessage(uiText("正在生成展开图…"),StudioMessageRole::Feedback,true);
    setProperty("calculation_was_queued",session_.calculationQueued());
    for(auto* button:findChildren<QPushButton*>()){
        if(const auto action=button->property("plates_action");action.isValid())
            button->setEnabled(idle&&visible&&(action!="paper_model"||session_.calculationSnapshotCurrent()));
    }
    for(auto* widget:findChildren<QWidget*>()){
        const auto field=widget->property("plate_field").toString();
        if(!field.isEmpty())widget->setEnabled(idle&&result);
    }
    viewButton_->setEnabled(idle&&result);
    fontSize_->setEnabled(idle&&result);
    refreshRotationGuide(idle&&visible);
}
void PlatesDialog::refreshRotationGuide(bool canRotate){
    if(rotationGuideSettings_.isEmpty())return;
    if(!canRotate||!isVisible()){
        delete rotationGuide_.data();
        return;
    }
    if(rotationGuide_||rotationGuideQueued_)return;
    rotationGuideQueued_=true;
    QTimer::singleShot(0,this,[this]{
        rotationGuideQueued_=false;
        if(!isVisible()||session_.busy()||!data_||
           std::none_of(data_->plates.cbegin(),data_->plates.cend(),[](const auto& plate){return plate.visible;}))return;
        QSettings settings(rotationGuideSettings_,QSettings::IniFormat);
        if(settings.contains(plateRotationGuideKey)){
            rotationGuideSettings_.clear();
            return;
        }
        rotationGuide_=showRotationSpotlight(this,view_->viewport(),RotationSpotlightTarget::Plate,
                                             [this]{finishRotationGuide(false);});
    });
}
void PlatesDialog::finishRotationGuide(bool completed){
    if(!rotationSpotlightActive(rotationGuide_))return;
    QSettings settings(rotationGuideSettings_,QSettings::IniFormat);
    if(!settings.contains(plateRotationGuideKey))
        settings.setValue(plateRotationGuideKey,completed?"completed":"skipped");
    finishRotationSpotlight(rotationGuide_);
}
void PlatesDialog::showFailure(const QString& text){requestLayers_.clear();failure_=text;status_->setMessage(uiText(text),StudioMessageRole::Warning);refreshState();}
void PlatesDialog::receive(const QJsonObject& object){
    try{
        auto next=std::make_unique<fs::DevelopedPlates>(fs::DevelopedPlates::parse(object));
        const auto model=session_.model();
        for(auto& plate:next->plates){
            if(!plate.layerId){
                // Older results contain the layer name only.
                for(const auto& layer:model->layers)if(layer.name==plate.layerName||layerDisplayName(layer)==plate.layerName){
                    if(plate.layerId)throw std::runtime_error("展开数据格式或模型版本不一致。");
                    plate.layerId=layer.id;
                }
            }
            if(!model->layer(plate.layerId))throw std::runtime_error("展开数据格式或模型版本不一致。");
        }
        const bool requested=!requestLayers_.isEmpty();
        requestLayers_.clear();
        const bool append=requested&&data_&&resultModel_&&resultModel_->documentId==model->documentId&&
            resultModel_->revision==model->revision;
        const int active=append?currentPlate():-1;
        static_cast<PlateView*>(view_)->cancelRotation();
        namePlacements_.clear();
        scene_->clear();items_.clear();
        if(append){
            // Place new plates below the existing layout, including temporarily hidden plates.
            double bottom=0;
            for(const auto& plate:data_->plates){
                const auto bounds=plate.placement().mapRect(plate.bounds);
                bottom=std::min(bottom,bounds.top()-.025*std::hypot(bounds.width(),bounds.height()));
            }
            for(auto& plate:next->plates)plate.offset.ry()+=bottom;
            auto rows=data_->source["plates"].toArray();
            for(const auto& row:next->source["plates"].toArray())rows.append(row);
            data_->source["plates"]=rows;
            data_->plates.append(std::move(next->plates));
        }else{
            hiddenPlates_.clear();
            data_=std::move(next);
            submerged_->setChecked(data_->shadeSubmerged);
        }
        resultModel_=model;
        translatePlateNames();
        rebuildLayerTree();
        buildScene();
        syncPlateVisibility();
        // The choices may have changed while the job ran.
        int initial=active;
        if(initial<0){
            const auto at=std::find_if(data_->plates.cbegin(),data_->plates.cend(),[](const auto& plate){return plate.visible;});
            if(at!=data_->plates.cend())initial=int(at-data_->plates.cbegin());
        }
        if(currentPlate()!=initial)setCurrentPlate(initial);
        select(currentPlate());
        fit();
        failure_.clear();
        completionMessage_=completionText(data_->plates.size(),"已展开 %1 块板片。");
        status_->setMessage(completionMessage_,StudioMessageRole::Feedback);
        if(requested)QTimer::singleShot(0,this,&PlatesDialog::generateIfNeeded);
    }catch(const std::exception&e){showFailure(QString::fromUtf8(e.what()));}
}
void PlatesDialog::translatePlateNames(){
    for(auto& plate:data_->plates){
        if(plate.layerName.isEmpty())continue;
        const auto* layer=session_.model()->layer(plate.layerId);
        const auto name=layer?layerDisplayName(*layer):plate.layerName;
        if(plate.partNumber>0)
            plate.name=QString(uiText("%1 部件 %2")).arg(name,QString::number(plate.partNumber))+plate.sideSuffix;
        else if(!name.isEmpty())plate.name=name+plate.sideSuffix;
    }
}
void PlatesDialog::changeEvent(QEvent* event){
    QDialog::changeEvent(event);
    if(event->type()!=QEvent::LanguageChange)return;
    if(data_)translatePlateNames();
    rebuildLayerTree();
    if(!data_)return;
    updateItems();
    select(currentPlate());
    if(!completionMessage_.isEmpty()&&status_->text()==completionMessage_){
        completionMessage_=completionText(data_->plates.size(),"已展开 %1 块板片。");
        status_->setMessage(completionMessage_,StudioMessageRole::Feedback);
    }
}
void PlatesDialog::hideEvent(QHideEvent* event){
    QDialog::hideEvent(event);
    delete rotationGuide_.data();
    if(onDiagnosticFaces)onDiagnosticFaces({},0,{});
}
void PlatesDialog::showEvent(QShowEvent* event){
    QDialog::showEvent(event);
    refreshDiagnosticFaces();
    refreshState();
}
void PlatesDialog::refreshDiagnosticFaces(){
    view_->viewport()->update();
    if(!onDiagnosticFaces)return;
    QVector<QVector<fs::Vec3>> polygons;
    const int row=currentPlate();
    if(isVisible()&&resultModel_&&row>=0&&row<items_.size()&&items_[row]->isVisible()){
        const auto& plate=data_->plates[row];
        if(plate.metrics["max_face_area_error"].toDouble()>plate.metrics["reference_area"].toDouble()*1e-7){
            for(int face:plate.worstFaces){
                QVector<fs::Vec3> polygon;
                for(int vertex:plate.faces[face]){
                    const auto p=plate.original[vertex];
                    polygon.append({p.x(),p.y(),p.z()});
                }
                polygons.append(std::move(polygon));
            }
        }
    }
    if(polygons.isEmpty())onDiagnosticFaces({},0,{});
    else onDiagnosticFaces(resultModel_->documentId,resultModel_->revision,polygons);
}
void PlatesDialog::buildScene(){
    seam_=-1;hovered_={};singleEdge_={};seams_=collectPlateSeams(*data_);
    updating_=true;
    for(int i=0;i<data_->plates.size();++i){auto& p=data_->plates[i];
        auto* item=new PlateItem(p,data_->waterline,data_->underwaterColor);scene_->addItem(item);items_.append(item);
        item->selected=[this,i]{if(!updating_)setCurrentPlate(i);};
        item->changed=[this,i]{positionChanged(i);};}
    for(int i=0;i<seams_.size();++i){
        const auto& s=seams_[i];for(auto [a,b]:s.segments){
            static_cast<PlateItem*>(items_[s.left])->seamByEdge.insert(a,i);
            static_cast<PlateItem*>(items_[s.right])->seamByEdge.insert(b,i);
        }
    }
    for (auto* unit : gridUnits_) unit->setText(data_->lengthUnit());
    updating_=false;updateItems();
}
void PlatesDialog::highlightSeam(int index,bool unpaired){
    seam_=index;singleEdge_={};
    if(index>=0||unpaired){
        scene_->clearSelection();setCurrentPlate(-1);layerTree_->clearSelection();metrics_->hide();
        refreshState();
    }
    if(index>=0)status_->setMessage(plateSeamMeasurement(*data_,seams_[index]),StudioMessageRole::Feedback);
    else status_->setMessage(unpaired?uiText("这条边没有唯一的配对板片"):completionMessage_,StudioMessageRole::Feedback);
    view_->viewport()->update();
}
PlateEdgeHit PlatesDialog::edgeAt(QPoint pos)const{
    if(!data_)return {};
    double best=36.;PlateEdgeHit hit;
    const auto scenePoint=view_->mapToScene(pos);
    const QRectF region=view_->mapToScene(QRect(pos-QPoint(8,8),QSize(17,17))).boundingRect();
    for(int i=items_.size()-1;i>=0;--i){
        auto* item=static_cast<PlateItem*>(items_[i]);if(!item->isVisible()||!item->sceneBoundingRect().intersects(region))continue;
        const bool inside=item->screenFill.contains(item->mapFromScene(scenePoint));
        const auto& p=data_->plates[i];const auto transform=item->deviceTransform(view_->viewportTransform());
        for(int j:item->boundaryIndices){
            const auto& e=p.edges[j];
            const QPointF a=transform.map(plateScreen(p.points[e.a])),v=transform.map(plateScreen(p.points[e.b]))-a;
            const double t=std::clamp(QPointF::dotProduct(pos-a,v)/std::max(1e-15,QPointF::dotProduct(v,v)),0.,1.);
            const QPointF delta=pos-(a+t*v);const double d=QPointF::dotProduct(delta,delta);
            if(d<best&&(!inside||d<=9.)){best=d;hit={i,j,item->seamByEdge.value(j,-1)};}
        }
        if(inside)break; // The visible plate interior occludes boundaries below it.
    }
    return hit;
}
int PlatesDialog::plateAt(QPoint pos)const{
    for(auto* hit:view_->items(pos)){
        while(hit->parentItem())hit=hit->parentItem();
        const int row=items_.indexOf(hit);
        if(row>=0)return row;
    }
    return edgeAt(pos).plate;
}
void PlatesDialog::select(int row){
    rotationPresets_->hide();
    if(!data_||row<0||row>=data_->plates.size()){scene_->clearSelection();metrics_->hide();diagnosticNote_->hide();refreshState();refreshDiagnosticFaces();return;}
    if(seam_>=0||singleEdge_.valid())highlightSeam(-1);
    updating_=true;auto&p=data_->plates[row];
    for(int i=0;i<items_.size();++i)items_[i]->setSelected(i==row);
    const auto m=p.metrics;double multiplier=p.joinedMirror?2:1;QString unit=data_->lengthUnit();
    const QStringList keys{"min_edge_error","max_edge_error","signed_area_error","area_percent","absolute_area_error","reference_area","normalized_error"};
    const QStringList labels{uiText("最小边长误差"),uiText("最大边长误差"),uiText("展开面积 − 原表面积"),uiText("面积差占原表面积"),uiText("面积差绝对值之和"),uiText("原表面积"),uiText("无量纲误差")};
    const QStringList units{unit,unit,unit+QChar(0x00b2),"%",unit+QChar(0x00b2),unit+QChar(0x00b2),{}};
    for(int row=0;row<keys.size();++row){
        const double value=row==3?100*m["signed_area_error"].toDouble()/m["reference_area"].toDouble():
            m[keys[row]].toDouble()*(row>=2&&row<=5?multiplier:1);
        const QStringList cells{labels[row],tableNumber::display(value),units[row]};
        for(int col=0;col<3;++col){auto* item=new QTableWidgetItem(cells[col]);item->setTextAlignment(col==1?Qt::AlignRight|Qt::AlignVCenter:Qt::AlignLeft|Qt::AlignVCenter);if(col==1){item->setToolTip(QString::number(value,'g',17));item->setData(spreadsheet::ValueRole,value);}metrics_->setItem(row,col,item);}
        metrics_->setRowHeight(row,44);
    }
    const int scrollHeight=metrics_->style()->pixelMetric(QStyle::PM_ScrollBarExtent,nullptr,metrics_);
    metrics_->setFixedHeight(metrics_->rowCount()*44+metrics_->horizontalHeader()->height()+scrollHeight+4);metrics_->show();
    QStringList warnings;
    if(p.flippedTriangles)warnings.append(uiText("展开图中有三角面翻转。"));
    if(p.collapsedTriangles)warnings.append(uiText("展开图中有三角面退化。"));
    if(p.overlapArea>0)warnings.append(uiText("展开图中有区域重叠。"));
    diagnosticNote_->setText(warnings.join('\n'));diagnosticNote_->setVisible(!warnings.isEmpty());
    plateNote_->setText(QString(uiText("展开误差不等于材料成形余量。"))+"\n\n"+uiText("边长误差为展开长度减原长度。")+(p.joinedMirror?"\n"+QString(uiText("本板含对称的两半；DXF 分别保留两侧闭合轮廓。")):QString{}));updating_=false;refreshState();refreshDiagnosticFaces();
}
void PlatesDialog::positionChanged(int row){
    if(updating_||!data_||row<0||row>=data_->plates.size())return;
    updating_=true;const auto& plate=data_->plates[row];
    if(dimensions_->isChecked())for(auto* child:items_[row]->childItems())if(child->data(0).isValid()){
        auto* label=static_cast<QGraphicsSimpleTextItem*>(child);const auto v=plate.placement().map(plate.points[child->data(0).toInt()]);
        label->setText(QString("%1, %2").arg(v.x(),0,'g',6).arg(v.y(),0,'g',6));
    }
    updating_=false;
    nameLayoutDirty_=true;
    if(names_->isChecked())view_->viewport()->update();
}
void PlatesDialog::placePlate(int row){
    const auto& p=data_->plates[row];auto* item=items_[row];
    const auto c=plateScreen(p.bounds.center());QTransform tr;
    tr.translate(c.x(),c.y());tr.rotate(-p.rotation);tr.scale(1,p.mirrored?-1:1);tr.translate(-c.x(),-c.y());
    item->setTransform(tr);item->setPos(plateScreen(p.offset));positionChanged(row);
}
PlatesDialog::~PlatesDialog() {
    for (auto* input : gridInputs_) input->modeChanged = {};
}

void PlatesDialog::updateGrid() {
    if (!scene_) return;
    auto* scene = static_cast<PlateScene*>(scene_);
    scene->gridX = gridInputs_[0]->isAutomatic() ? 0. : gridSpacing_[0];
    scene->gridY = gridInputs_[1]->isAutomatic() ? 0. : gridSpacing_[1];
    scene->invalidate(scene->sceneRect(), QGraphicsScene::BackgroundLayer);
}

void PlatesDialog::drawPlateNames(QPainter& painter){
    if(!data_||!names_->isChecked()){namePlacements_.clear();return;}
    const QTransform sceneToView=painter.worldTransform();
    const QSize size=view_->viewport()->size();
    if(size.width()<16||size.height()<16)return;
    const QRectF viewport(QPointF(6,6),QSizeF(size.width()-12,size.height()-12));
    QFont nameFont=font();nameFont.setPointSize(fontSize_->value());
    const QFontMetricsF metrics(nameFont,painter.device());
    if(nameLayoutDirty_||sceneToView!=nameViewTransform_||size!=nameViewportSize_){
        const auto previous=std::move(namePlacements_);
        namePlacements_.clear();
        QVector<int> visible;
        QRectF visibleArea(QPointF{},size);
        QVector<QRectF> occupied{viewButton_->geometry()};
        if(!errorLegend_->isHidden())occupied.append(errorLegend_->geometry());
        PlateNameSpace space(size);
        {
            QPainter mask(&space.mask());
            mask.setPen(QPen(Qt::white,0));
            for(int row=0;row<items_.size();++row){
                const auto* item=static_cast<const PlateItem*>(items_[row]);
                if(!item->isVisible())continue;
                const auto transform=item->deviceTransform(sceneToView);
                if(!transform.mapRect(item->nameInkBounds).intersects(visibleArea))continue;
                space.add(mask,transform,item->screenFill,item->boundary,item->screenCurves,item->style);
                if(transform.mapRect(item->boundingRect()).intersects(visibleArea))visible.append(row);
                if(dimensions_->isChecked())for(auto* child:item->childItems())if(child->data(0).isValid())
                    occupied.append(child->deviceTransform(sceneToView).mapRect(child->boundingRect()));
            }
        }
        space.measure();
        const int active=currentPlate();
        if(const auto i=visible.indexOf(active);i>0)visible.move(i,0);
        for(int row:visible){
            const auto* item=static_cast<const PlateItem*>(items_[row]);
            const auto transform=item->deviceTransform(sceneToView);
            const QRectF bounds=transform.mapRect(item->boundingRect()).intersected(viewport);
            if(bounds.isEmpty())continue;
            const QPointF anchor=bounds.center();
            const QString text=metrics.elidedText(item->plate.name,Qt::ElideRight,qMax(1.,viewport.width()-12));
            const QSizeF labelSize(metrics.horizontalAdvance(text)+8,metrics.height()+4);
            if(labelSize.height()>viewport.height())continue;
            const auto centered=[&](QPointF center){
                QRectF box(QPointF{},labelSize);box.moveCenter(center);return box;
            };
            const auto available=[&](const QRectF& box,bool avoidPlate){
                const auto margin=box.adjusted(-2,-2,2,2);
                if(!viewport.contains(margin)||(avoidPlate&&!space.clear(margin)))return false;
                return std::none_of(occupied.cbegin(),occupied.cend(),[&](const QRectF& used){return used.intersects(margin);});
            };
            QVector<QLineF> screenEdges;
            screenEdges.reserve(item->boundary.size());
            for(const auto& edge:item->boundary)screenEdges.append(transform.map(edge));
            const auto nearestEdge=[&](QPointF point){
                QPointF nearest=anchor;
                double best=std::numeric_limits<double>::infinity();
                for(const auto& edge:screenEdges){
                    const auto delta=edge.p2()-edge.p1();
                    const double length=QPointF::dotProduct(delta,delta);
                    if(length<=0)continue;
                    const auto p=edge.p1()+delta*qBound(0.,QPointF::dotProduct(point-edge.p1(),delta)/length,1.);
                    const auto d=p-point;const double distance=QPointF::dotProduct(d,d);
                    if(distance<best){best=distance;nearest=p;}
                }
                return nearest;
            };
            const auto labelEdge=[](const QRectF& box,QPointF point){
                return QPointF(qBound(box.left(),point.x(),box.right()),qBound(box.top(),point.y(),box.bottom()));
            };
            QRectF chosen;
            const auto last=previous.value(row);
            const auto retained=centered(last.rect.center()+anchor-last.anchor);
            if(!last.rect.isEmpty()&&!last.backed&&available(retained,true)){
                const auto edge=nearestEdge(retained.center());
                if(QLineF(edge,labelEdge(retained,edge)).length()<38)chosen=retained;
            }
            double best=std::numeric_limits<double>::infinity();
            const bool retainedPosition=!chosen.isEmpty();
            for(double gap:{8.,22.,42.,72.,112.,168.,244.}){
                if(retainedPosition||gap>best+64)break;
                for(const QPointF direction:{QPointF(0,-1),{0,1},{-1,0},{1,0},{-1,-1},{1,-1},{-1,1},{1,1}}){
                    const auto box=centered(anchor+QPointF(direction.x()*(gap+labelSize.width()/2),
                                                           direction.y()*(gap+labelSize.height()/2)));
                    if(!available(box,true))continue;
                    const auto edge=nearestEdge(box.center());
                    const double score=QLineF(edge,labelEdge(box,edge)).length()+gap*.2;
                    if(score<best){best=score;chosen=box;}
                }
            }
            if(chosen.isEmpty()){
                double best=std::numeric_limits<double>::infinity();
                for(double y=viewport.top()+2;y+labelSize.height()+2<=viewport.bottom();y+=12)
                    for(double x=viewport.left()+2;x+labelSize.width()+2<=viewport.right();x+=12){
                        const QRectF box(QPointF(x,y),labelSize);
                        const auto delta=box.center()-anchor;
                        const double distance=QPointF::dotProduct(delta,delta);
                        if(distance<best&&available(box,true)){best=distance;chosen=box;}
                    }
            }
            const bool backed=chosen.isEmpty();
            if(backed){
                for(double shift:{0.,-1.,1.,-2.,2.,-3.,3.}){
                    const auto fallback=centered(anchor+QPointF(0,shift*(labelSize.height()+4)));
                    if(available(fallback,false)){chosen=fallback;break;}
                }
            }
            if(chosen.isEmpty())continue;
            occupied.append(chosen);
            namePlacements_.insert(row,{chosen,anchor,backed?anchor:nearestEdge(chosen.center()),backed});
        }
        nameViewTransform_=sceneToView;
        nameViewportSize_=size;
        nameLayoutDirty_=false;
    }
    painter.save();painter.resetTransform();painter.setFont(nameFont);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#8c9fa2"),1));
    for(const auto& label:namePlacements_)if(!label.backed){
        const QPointF end(qBound(label.rect.left(),label.leader.x(),label.rect.right()),
                          qBound(label.rect.top(),label.leader.y(),label.rect.bottom()));
        painter.drawLine(label.leader,end);
    }
    for(auto it=namePlacements_.cbegin();it!=namePlacements_.cend();++it){
        const auto& label=it.value();
        if(label.backed)painter.fillRect(label.rect,Qt::white);
        painter.setPen(QColor(44,58,73));
        painter.drawText(label.rect,Qt::AlignCenter,
            metrics.elidedText(data_->plates[it.key()].name,Qt::ElideRight,qMax(1.,viewport.width()-12)));
    }
    painter.restore();
}

void PlatesDialog::updateItems(){if(!data_||updating_)return;hovered_={};updating_=true;
    for(int i=0;i<items_.size();++i){auto* item=static_cast<PlateItem*>(items_[i]);auto&p=data_->plates[i];item->setVisible(p.visible);auto c=plateScreen(p.bounds.center());placePlate(i);
        item->style={fill_->isChecked(),interior_->isChecked(),errors_->isChecked(),dimensions_->isChecked(),names_->isChecked(),submerged_->isChecked(),boxes_->isChecked(),{}};
        for(int k=0;k<4;++k)item->style.sections[k]=sections_[k]->isChecked();
        for(auto* child:item->childItems())delete child;
        auto label=[&](QString text,QPointF pt,bool name=false){auto* l=name?new PlateNameItem(text,item,*static_cast<PlateScene*>(scene_)):new QGraphicsSimpleTextItem(text,item);QFont font=this->font();font.setPointSize(fontSize_->value());l->setFont(font);l->setFlag(QGraphicsItem::ItemIgnoresTransformations);
            QColor background=fill_->isChecked()&&item->fill.contains(pt)?(submerged_->isChecked()&&item->under.contains(pt)?data_->underwaterColor:p.color):QColor(Qt::white);
            l->setBrush(background.lightness()<128?QColor(Qt::white):QColor(44,58,73));l->setPos(pt);return l;};
        if(names_->isChecked())label(p.name,c,true);
        if(dimensions_->isChecked())for(int k:p.corners){auto v=p.placement().map(p.points[k]);label(QString("%1, %2").arg(v.x(),0,'g',6).arg(v.y(),0,'g',6),plateScreen(p.points[k]))->setData(0,k);}
        item->update();}
    updateGrid();
    updating_=false;
    nameLayoutDirty_=true;
    view_->viewport()->update();
}
void PlatesDialog::fit(){if(!data_)return;hovered_={};QRectF rect;for(auto*i:items_)if(i->isVisible())rect=rect.united(i->sceneBoundingRect());if(rect.isEmpty())return;
    const auto d=qMax(rect.width(),rect.height())*.04;
    // Reserve the overlay row even when the error key is off. Toggling
    // it then leaves the camera unchanged and the upper edge accessible.
    const auto size=view_->viewport()->size();
    const int top=qMin(size.height()/3,18+qMax(viewButton_->sizeHint().height(),errorLegend_->sizeHint().height()));
    const auto unitsPerPixel=qMax((rect.width()+2*d)/qMax(1,size.width()-4),
                                  (rect.height()+2*d)/qMax(1,size.height()-top-4));
    scene_->setSceneRect(rect.adjusted(-d,-d-top*unitsPerPixel,d,d));
    view_->fitInView(scene_->sceneRect(),Qt::KeepAspectRatio);
}
QJsonObject PlatesDialog::result()const{return data_?data_->json():QJsonObject{};}
QJsonObject PlatesDialog::measureDrag(){
    // Only called by the private --verify-plates workflow on an isolated desktop.
    if(!data_||items_.isEmpty())return {};
    QApplication::processEvents();fit();select(0);
    const auto before=result();const auto dxf=data_->dxf({true,true,true,true}),text=data_->text();
    auto* item=static_cast<PlateItem*>(items_[0]);const auto position=item->pos(),modelOffset=item->plate.offset;
    auto* viewport=view_->viewport();QImage image(viewport->size(),QImage::Format_ARGB32_Premultiplied);
    auto render=[&]{image.fill(Qt::white);QPainter painter(&image);viewport->render(&painter);};
    QElapsedTimer timer;timer.start();render();const auto first=timer.nsecsElapsed()/1e6;
    QJsonArray modes;
    for(bool coordinates:{false,true}){
        dimensions_->setChecked(coordinates);render();const auto paints=item->paintCalls;
        const QPoint start=view_->mapFromScene(item->mapToScene(item->boundingRect().center()));
        auto mouse=[&](QEvent::Type type,QPoint pt,Qt::MouseButton button,Qt::MouseButtons buttons){
            QMouseEvent event(type,QPointF(pt),QPointF(viewport->mapToGlobal(pt)),button,buttons,Qt::NoModifier);QApplication::sendEvent(viewport,&event);
        };
        mouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
        QJsonArray frames,events;bool moved=false;
        for(int i=0;i<32;++i){const QPoint pt=start+QPoint(i<16?i+1:31-i,(i<16?i+1:31-i)/2);
            timer.restart();mouse(QEvent::MouseMove,pt,Qt::NoButton,Qt::LeftButton);const auto eventMs=timer.nsecsElapsed()/1e6;
            moved|=item->pos()!=position;render();frames.append(timer.nsecsElapsed()/1e6);events.append(eventMs);
        }
        mouse(QEvent::MouseButtonRelease,start,Qt::LeftButton,Qt::NoButton);item->setPos(position);
        // QGraphicsItem suppresses near-equal setPos calls. Restore the test
        // model exactly as well, so a sub-ULP pointer round trip is not an export change.
        item->plate.offset=modelOffset;
        modes.append(QJsonObject{{"coordinates",coordinates},{"frames_ms",frames},{"events_ms",events},{"paint_calls",qint64(item->paintCalls-paints)},{"moved",moved}});
    }
    dimensions_->setChecked(false);
    QJsonArray navigation;
    fit();
    for(double factor:{1.,20.,.2,40.}){
        fit();view_->scale(factor,factor);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);render();
        const auto transformBefore=view_->transform();const auto plateBefore=result();
        const auto anchor=viewport->rect().center();const auto point=view_->mapToScene(anchor);const auto start=view_->mapFromScene(point);
        auto mouse=[&](QEvent::Type type,QPoint pt,Qt::MouseButton button,Qt::MouseButtons buttons){QMouseEvent event(type,QPointF(pt),QPointF(viewport->mapToGlobal(pt)),button,buttons,Qt::NoModifier);QApplication::sendEvent(viewport,&event);};
        mouse(QEvent::MouseButtonPress,anchor,Qt::RightButton,Qt::RightButton);
        mouse(QEvent::MouseMove,anchor+QPoint(35,22),Qt::NoButton,Qt::RightButton);
        mouse(QEvent::MouseButtonRelease,anchor+QPoint(35,22),Qt::RightButton,Qt::NoButton);render();
        const auto moved=view_->mapFromScene(point)-start;
        navigation.append(QJsonObject{{"factor",factor},{"horizontal_hidden",!view_->horizontalScrollBar()->isVisibleTo(view_)},
            {"vertical_hidden",!view_->verticalScrollBar()->isVisibleTo(view_)},{"horizontal_policy_off",view_->horizontalScrollBarPolicy()==Qt::ScrollBarAlwaysOff},
            {"vertical_policy_off",view_->verticalScrollBarPolicy()==Qt::ScrollBarAlwaysOff},{"dx",moved.x()},{"dy",moved.y()},
            {"zoom_unchanged_by_pan",std::abs(view_->transform().m11()-transformBefore.m11())<1e-10},
            {"model_unchanged_by_pan",result()==plateBefore},{"viewport_width",viewport->width()},{"view_width",view_->contentsRect().width()},
            {"viewport_height",viewport->height()},{"view_height",view_->contentsRect().height()}});
    }
    fit();
    QJsonArray cameras;
    for(bool wheel:{false,true}){
        fit();render();QJsonArray frames;const QPoint anchor=viewport->rect().center();
        auto mouse=[&](QEvent::Type type,QPoint pt,Qt::MouseButton button,Qt::MouseButtons buttons){QMouseEvent event(type,QPointF(pt),QPointF(viewport->mapToGlobal(pt)),button,buttons,Qt::NoModifier);QApplication::sendEvent(viewport,&event);};
        if(!wheel)mouse(QEvent::MouseButtonPress,anchor,Qt::RightButton,Qt::RightButton);
        for(int i=0;i<12;++i){timer.restart();
            if(wheel){QWheelEvent event(QPointF(anchor),QPointF(viewport->mapToGlobal(anchor)),QPoint{},QPoint(0,i<6?120:-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(viewport,&event);}
            else mouse(QEvent::MouseMove,anchor+QPoint((i<6?i+1:11-i)*3,2),Qt::NoButton,Qt::RightButton);
            render();frames.append(timer.nsecsElapsed()/1e6);
        }
        if(!wheel)mouse(QEvent::MouseButtonRelease,anchor,Qt::RightButton,Qt::NoButton);
        cameras.append(QJsonObject{{"kind",wheel?"wheel":"pan"},{"frames_ms",frames}});
    }
    // Reproduce the reported sequence with native-DPI frames and several
    // small drags. Full-size single snapshots skip the pixmap's scroll history.
    fit();
    const bool showedNames=names_->isChecked(), showedErrors=errors_->isChecked();
    names_->setChecked(false);
    errors_->setChecked(true);
    const QPoint anchor=viewport->rect().center();
    const qreal ratio=viewport->devicePixelRatioF();
    auto capture=[&]{
        QImage frame(QSize(qCeil(viewport->width()*ratio),qCeil(viewport->height()*ratio)),QImage::Format_RGB32);
        frame.setDevicePixelRatio(ratio);
        QPainter painter(&frame);
        viewport->render(&painter,QPoint(),QRegion(),QWidget::DrawWindowBackground);
        return frame;
    };
    const auto panMouse=[&](QEvent::Type type,QPoint pos,Qt::MouseButton button,Qt::MouseButtons buttons){
        QMouseEvent event(type,pos,viewport->mapToGlobal(pos),button,buttons,Qt::NoModifier);
        QApplication::sendEvent(viewport,&event);
    };
    qint64 panWhitePixels=0, panScannedPixels=0;
    int zoomPanFrames=0, clippedFrames=0;
    const auto measureWhiteGaps=[&](const QImage& frame){
        QVector<QPoint> candidates;
        QVector<int> run(frame.width());
        const auto white=qRgb(255,255,255);
        for(int y=0;y<=frame.height();++y){
            const auto* row=y<frame.height()?reinterpret_cast<const QRgb*>(frame.constScanLine(y)):nullptr;
            for(int x=1;x+1<frame.width();++x){
                if(row&&row[x]==white&&row[x-1]!=white&&row[x+1]!=white){++run[x];continue;}
                if(run[x]>=8)
                    for(int at=y-run[x];at<y;++at)candidates.append(QPoint(x,at));
                run[x]=0;
            }
        }
        panScannedPixels+=candidates.size();
        if(candidates.isEmpty())return;
        const UncachedPlateRender exact(items_);
        const auto reference=capture();
        for(const QPoint p:candidates)if(reference.pixel(p)!=qRgb(255,255,255))++panWhitePixels;
    };
    for(int steps:{3,6,10}){
        fit();
        for(int step=0;step<steps;++step){
            QWheelEvent wheel(anchor,viewport->mapToGlobal(anchor),QPoint{},QPoint(0,120),Qt::NoButton,
                              Qt::NoModifier,Qt::NoScrollPhase,false);
            QApplication::sendEvent(viewport,&wheel);
        }
        capture();
        panMouse(QEvent::MouseButtonPress,anchor,Qt::RightButton,Qt::RightButton);
        for(const QPoint delta:{QPoint(16,5),QPoint(33,12),QPoint(39,1),QPoint(51,-4),
                                 QPoint(37,2),QPoint(23,5),QPoint(-10,-4),QPoint(-37,-13)}){
            panMouse(QEvent::MouseMove,anchor+delta,Qt::NoButton,Qt::RightButton);
            const auto frame=capture();
            ++zoomPanFrames;
            const auto bounds=view_->viewportTransform().mapRect(item->sceneBoundingRect());
            if(bounds.width()>viewport->width()*1.2||bounds.height()>viewport->height()*1.2)
                ++clippedFrames;
            measureWhiteGaps(frame);
        }
        panMouse(QEvent::MouseButtonRelease,anchor+QPoint(-37,-13),Qt::RightButton,Qt::NoButton);
    }
    errors_->setChecked(showedErrors);
    names_->setChecked(showedNames);
    fit();
    QTemporaryDir images;const auto a=images.filePath("cached.png"),b=images.filePath("uncached.png");
    const auto firstError=exportFile(a,"png");
    qint64 interiorPixels=0,missingPixels=0;
    for(double factor:{.3,1.,6.,30.,1.}){
        fit();view_->scale(factor,factor);view_->translate(25,-15);render();const QImage cachedScreen=image.copy();
        {UncachedPlateRender reference(items_);render();}
        for(int y=1;y+1<image.height();++y)for(int x=1;x+1<image.width();++x){
            const auto color=image.pixel(x,y);if(color!=data_->underwaterColor.rgb()&&color!=item->plate.color.rgb()&&color!=qRgb(255,255,255))continue;
            bool interior=true;for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)interior&=image.pixel(x+dx,y+dy)==color;
            if(interior){++interiorPixels;if(cachedScreen.pixel(x,y)!=color)++missingPixels;}
        }
    }
    fit();
    QString secondError;{UncachedPlateRender reference(items_);secondError=exportFile(b,"png");}
    const bool rasterEqual=firstError.isEmpty()&&secondError.isEmpty()&&QImage(a)==QImage(b);
    return {{"canvas_navigation",navigation},{"screen_interior_pixels",interiorPixels},{"screen_missing_pixels",missingPixels},{"png_cache_and_camera_independent",rasterEqual},{"first_render_ms",first},{"modes",modes},{"faces",item->plate.faces.size()},{"viewport_width",viewport->width()},{"viewport_height",viewport->height()},
        {"zoom_pan_frames",zoomPanFrames},{"zoom_pan_clipped_frames",clippedFrames},{"zoom_pan_white_pixels",panWhitePixels},
        {"zoom_pan_white_candidates",panScannedPixels},{"device_pixel_ratio",ratio},
        {"camera_modes",cameras},{"before_layout",before["layout"]},{"after_layout",result()["layout"]},{"data_restored",result()==before},{"dxf_restored",data_->dxf({true,true,true,true})==dxf},{"text_restored",data_->text()==text}};
}
struct PlatesDialog::PdfSheet {
    struct Ink { QPainterPath path; QColor color; double width=0; bool dashed=false,outline=false; };
    QVector<Ink> inks;
    struct Part {
        QTransform transform;
        QRectF bounds;
        PlateStyle style;
        QColor color,waterColor;
        QPainterPath fill,under;
        QVector<QLineF> boundary,inner,positive,negative;
        QVector<fs::PlateCurve> curves;
    };
    QVector<Part> parts;
    struct Label { QPointF anchor; QString text; QFont font; QColor color; };
    QVector<Label> labels;
    QRectF bounds,target;
    QRect page,physicalPaper;
    QFont font;
    QString unit;
    double pixelsPerMm=1,unitsToPixels=1,gridX=0,gridY=0;

    static void configure(QPdfWriter& pdf) {
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setPageOrientation(QPageLayout::Landscape);
        pdf.setPageMargins(QMarginsF(0,0,0,0),QPageLayout::Millimeter);
        pdf.setResolution(144);
    }
    double scale(double numerator,double denominator) const {
        return denominator==0?qMin(target.width()/bounds.width(),target.height()/bounds.height()):
            unitsToPixels*numerator/denominator;
    }
    QPair<int,int> tiles(double k) const {
        const fs::paper::Tiles layout(fs::paper::a4InkMm,bounds.size()*(k/pixelsPerMm));
        if(layout.count()>fs::paper::maximumPages)return {};
        return {layout.columns,layout.rows};
    }
    QString caption(double numerator,double denominator) const {
        return denominator==0?uiText(" · 适合单页"):QStringLiteral(" · %1:%2").arg(numerator,0,'g',15).arg(denominator,0,'g',15);
    }
    QVector<Ink> prepareInk() const {
        QVector<Ink> result;
        for(const auto& part:parts){
            const auto ink=[&](const QPainterPath& path,QColor color,double width=0,bool dashed=false,bool outline=false){
                if(!path.isEmpty())result.push_back({part.transform.map(path),color,width,dashed,outline});
            };
            const auto lines=[&](const QVector<QLineF>& edges,QColor color,double width,bool outline=false){
                QPainterPath path;for(const auto& edge:edges){path.moveTo(edge.p1());path.lineTo(edge.p2());}ink(path,color,width,false,outline);
            };
            if(part.style.fill){ink(part.fill,part.color);if(part.style.submerged)ink(part.under,part.waterColor);}
            if(part.style.interior)lines(part.inner,QColor(174,183,194),.7);
            lines(part.boundary,QColor(39,55,73),1,true);
            if(part.style.errors){lines(part.positive,plateLongerEdge,1.4);lines(part.negative,plateShorterEdge,1.4);}
            for(const auto& curve:part.curves)if(part.style.sections[curve.kind-1]){QPainterPath path;path.addPolygon(curve.points);ink(path,curve.color,1);}
            if(part.style.boxes){QPainterPath path;path.addRect(part.bounds);ink(path,QColor(140,150,165),1,true);}
        }
        return result;
    }
    void paint(QPainter& p,int col,int row,double k,QPair<int,int> grid,const QString& caption) {
        const auto [columns,rows]=grid;
        const fs::paper::Tiles layout{fs::paper::a4InkMm,bounds.size()*(k/pixelsPerMm)};
        const auto offset=layout.offset(col,row)*pixelsPerMm;
        p.setFont(font);p.setPen(Qt::black);
        p.drawText(QRectF(target.left(),2*pixelsPerMm,target.width(),10*pixelsPerMm),Qt::AlignLeft|Qt::AlignVCenter,
            QString(uiText("FreeShip 26 板材展开 · %1 · %2 / %3%4")).arg(unit).arg(row*columns+col+1).arg(rows*columns).arg(caption));
        p.save();p.setClipRect(target,Qt::IntersectClip);
        p.translate(target.topLeft()-offset);p.scale(k,k);
        p.translate(-bounds.topLeft());
        paintPlateBackground(p,QRectF(bounds.topLeft()+offset/k,
            target.size()/k),gridX,gridY);
        p.restore();p.save();p.setClipRect(target,Qt::IntersectClip);
        const QPointF pageOrigin=target.topLeft()-offset-bounds.topLeft()*k;
        QTransform toPaper(k,0,0,k,pageOrigin.x(),pageOrigin.y());
        const QRectF visible=toPaper.inverted().mapRect(target.adjusted(-2,-2,2,2));
        QPainterPath protectedOutline;
        for(const Ink& ink:inks){
            const auto rect=ink.path.controlPointRect();
            if(rect.right()<visible.left()||rect.left()>visible.right()||rect.bottom()<visible.top()||rect.top()>visible.bottom())continue;
            const auto path=toPaper.map(ink.path);
            if(ink.outline&&(col||row))protectedOutline.addPath(path);
            if(!ink.width){p.fillPath(path,ink.color);continue;}
            QPen pen(ink.color,ink.width,ink.dashed?Qt::DashLine:Qt::SolidLine,Qt::FlatCap);
            p.strokePath(path,pen);
        }
        for(const auto& label:labels){
            p.setFont(label.font);p.setPen(label.color);
            const QPointF origin=target.topLeft()-offset;
            p.drawText(origin+(label.anchor-bounds.topLeft())*k+QPointF(0,p.fontMetrics().ascent()),label.text);
        }
        p.restore();
        p.save();p.scale(pixelsPerMm,pixelsPerMm);
        fs::paper::ruler(p,{(297.-100.)/2,15});
        QPainterPathStroker clearance;clearance.setWidth(2.);
        fs::paper::trimAndAlign(p,layout,col,row,{297,210},
            clearance.createStroke(QTransform::fromScale(1/pixelsPerMm,1/pixelsPerMm).map(protectedOutline)));
        p.restore();
    }
    QString write(const QString& path,double numerator,double denominator) {
        const double k=scale(numerator,denominator);
        const auto grid=tiles(k);
        if(!grid.first)return uiText("当前比例超过 500 页，请调小比例。");
        QSaveFile file(path);if(!file.open(QIODevice::WriteOnly))return file.errorString();
        {
            QPdfWriter pdf(&file);configure(pdf);
            QPainter p;if(!p.begin(&pdf))return uiText("无法创建打印页面。");
            const auto title=caption(numerator,denominator);
            for(int row=0;row<grid.second;++row)for(int col=0;col<grid.first;++col){
                if((row||col)&&!pdf.newPage())return uiText("无法创建下一页。");
                paint(p,col,row,k,grid,title);
            }
            if(!p.end())return uiText("无法写入 PDF 页面。");
        }
        return file.commit()?QString():file.errorString();
    }
};

std::shared_ptr<PlatesDialog::PdfSheet> PlatesDialog::pdfSheet(bool prepare) {
    if(!data_)throw std::runtime_error(uiText("尚未生成展开图。"));
    auto sheet=std::make_shared<PdfSheet>();
    for(const auto* item:items_)if(item->isVisible()){
        const auto* plate=static_cast<const PlateItem*>(item);
        const auto transform=plate->sceneTransform();
        // A rotated local bounding box can extend far beyond a tapered plate.
        // Use the placed outline, so empty corners do not reduce the print scale.
        const auto bounds=transform.type()<=QTransform::TxScale?plate->sceneBoundingRect():
            transform.map(plate->fill).boundingRect();
        sheet->bounds=sheet->bounds.united(bounds);
    }
    if(sheet->bounds.isEmpty())throw std::runtime_error(uiText("没有可见板片。"));
    QBuffer buffer;QPdfWriter device(&buffer);PdfSheet::configure(device);
    sheet->page=device.pageLayout().paintRectPixels(device.logicalDpiX());
    sheet->physicalPaper=device.pageLayout().fullRectPixels(device.logicalDpiX());
    sheet->pixelsPerMm=device.logicalDpiX()/25.4;
    sheet->unitsToPixels=(data_->units==0?1000.:304.8)*device.logicalDpiX()/25.4;
    sheet->unit=data_->lengthUnit();
    sheet->font=studioTextFont(QFont("Microsoft YaHei UI",10));
    if(sheet->font.pointSizeF()>0)sheet->font.setPixelSize(qRound(sheet->font.pointSizeF()*device.logicalDpiY()/72.));
    sheet->target=QTransform::fromScale(sheet->pixelsPerMm,sheet->pixelsPerMm).mapRect(fs::paper::a4InkMm);
    auto* plateScene=static_cast<PlateScene*>(scene_);
    sheet->gridX=plateScene->gridX;sheet->gridY=plateScene->gridY;
    // Store model geometry only. Stroke it in paper coordinates, so even a
    // vanishingly short edge at a pointed deck end cannot acquire a model-sized cap.
    for(auto* item:items_)if(item->isVisible()){
        const auto* plate=static_cast<PlateItem*>(item);
        sheet->parts.push_back({plate->sceneTransform(),plate->boundingRect(),plate->style,plate->plate.color,plate->underwaterColor,
            plate->fill,plate->under,plate->boundary,plate->inner,plate->positive,plate->negative,plate->screenCurves});
        for(auto* child:plate->childItems())if(auto* text=qgraphicsitem_cast<QGraphicsSimpleTextItem*>(child);text&&text->isVisible()){
            QFont font=text->font();font.setPixelSize(qMax(1,qRound(font.pointSizeF()*device.logicalDpiY()/72.)));
            sheet->labels.push_back({text->scenePos(),text->text(),font,text->brush().color()});
        }
    }
    if(prepare){sheet->inks=sheet->prepareInk();sheet->parts.clear();}
    return sheet;
}

void PlatesDialog::choosePaperModel() {
    using namespace fs::paper_model;
    if(!data_||!resultModel_||!session_.calculationSnapshotCurrent()||hasPendingStudioDialog(this))return;
    PdfExportDialog options(this);
    options.setObjectName("PaperModelPdfSettings");
    options.setWindowTitle(uiText("纸模纸样"));
    setStudioFormatButton(options.confirm(),"PDF",uiText("导出 PDF"));
    bindUiText(options.confirm(),"toolTip","导出 PDF");
    bindUiText(options.confirm(),"accessibleName","导出 PDF");
    const auto revision=resultModel_->revision;
    const auto document=resultModel_->documentId;
    const auto source=std::make_shared<const fs::DevelopedPlates>(*data_);
    const auto path=QFileInfo(session_.modelPath()).dir().filePath("native-input.json");
    auto current=[&]{
        return session_.calculationSnapshotCurrent()&&resultModel_&&resultModel_->documentId==document&&resultModel_->revision==revision;
    };

    QLabel paperSize(QStringLiteral("A4 · 297 × 210 mm"));
    QLabel paperLabel(uiText("纸张"));
    options.pageOptions.addRow(&paperLabel,&paperSize);
    StudioOptionButtons joint(&options);
    joint.setObjectName("PaperModelJoint");
    joint.addItem(uiText("折舌"),0);
    joint.addItem(uiText("内贴纸条"),1);
    QLabel jointLabel(uiText("接缝"));
    options.pageOptions.addRow(&jointLabel,&joint);
    QDoubleSpinBox width,stock;
    width.setObjectName("PaperModelJointWidth");
    stock.setObjectName("PaperModelStock");
    width.setRange(1,30);width.setDecimals(1);width.setValue(5);
    stock.setRange(.05,5);stock.setDecimals(2);stock.setValue(.25);
    for(auto* field:{&width,&stock})field->setKeyboardTracking(false);
    QLabel widthLabel(uiText("折舌宽度 (mm)"));
    options.pageOptions.addRow(&widthLabel,&width);
    QCheckBox supports(uiText("横向撑板"));
    supports.setObjectName("PaperModelSupports");
    supports.setChecked(true);
    options.pageOptions.addRow(&supports);
    QLabel stockLabel(uiText("纸板厚度 (mm)"));
    options.pageOptions.addRow(&stockLabel,&stock);
    PdfScaleInputs ratio(QStringLiteral("PaperModel"));
    ratio.denominator.setValue(20);
    options.addScale(&ratio);
    QLabel pages;
    options.scaleOptions.addRow(uiText("页数"),&pages);
    auto* status=new StudioMessage(StudioMessageRole::Feedback);
    options.addPreviewFooter(new StudioMessageSlot(status,4,10));
    std::shared_ptr<Sheets> sheet;
    std::shared_ptr<std::atomic_bool> token;
    QTimer debounce;
    debounce.setSingleShot(true);
    debounce.setInterval(180);
    const auto refreshPage=[&]{
        if(!sheet||!sheet->count())return;
        options.preview.showPage(QSizeF(Sheets::width,Sheets::height),1.,0,
            [result=sheet,page=options.previewPage()](QPainter& painter,QSizeF,double){result->paint(painter,page);});
    };
    const auto queue=[&]{
        if(token)token->store(true);
        ratio.showFitRatio(sheet?sheet->scaleDivisor():0.);
        options.confirm()->setEnabled(false);
        status->setMessage(uiText("正在生成预览…"),StudioMessageRole::Feedback,true);
        debounce.start();
    };
    using Result=std::pair<std::shared_ptr<Sheets>,QString>;
    connect(&debounce,&QTimer::timeout,&options,[&]{
        const Settings settings{ratio.numerator.value(),ratio.denominator.value(),width.value(),stock.value(),
                                joint.currentIndex()==1?Joint::Strips:Joint::Tabs,supports.isChecked(),
                                ratio.fitsSinglePage()};
        token=std::make_shared<std::atomic_bool>(false);
        auto cancel=token;
        auto* watcher=new QFutureWatcher<Result>(&options);
        connect(watcher,&QFutureWatcher<Result>::finished,&options,[&,watcher,cancel]{
            watcher->deleteLater();
            if(cancel->load())return;
            const auto [result,error]=watcher->result();
            if(!error.isEmpty()||!current()){
                const auto message=error.isEmpty()?uiText("船模版本已更改，请重新展开板片。"):uiText(error);
                status->setMessage(message,StudioMessageRole::Warning);
                sheet.reset();pages.clear();options.setPageCount(0);options.preview.clearPage();
                ratio.showFitRatio(0.);
                return;
            }
            sheet=result;
            ratio.showFitRatio(sheet->scaleDivisor());
            options.setPageCount(sheet->count());
            pages.setText(options.locale().toString(sheet->count()));
            options.confirm()->setEnabled(sheet->count()>0);
            if(sheet->warning().isEmpty())status->hide();
            else status->setMessage(sheet->warning(),StudioMessageRole::Warning);
            refreshPage();
        });
        auto promise=std::make_shared<QPromise<Result>>();
        watcher->setFuture(promise->future());
        QThreadPool::globalInstance()->start([source,path,document,revision,settings,cancel,promise]{
            promise->start();
            Result result;
            try{result.first=prepare(*source,path,document,revision,settings,*cancel);}
            catch(const std::exception& e){result.second=QString::fromUtf8(e.what());}
            promise->addResult(std::move(result));
            promise->finish();
        });
    });
    double tabWidth=5,stripWidth=10;
    int previous=0;
    connect(&joint,&StudioOptionButtons::currentIndexChanged,&options,[&](int index){
        if(previous==0)tabWidth=width.value();
        else stripWidth=width.value();
        previous=index;
        const QSignalBlocker block(&width);
        width.setValue(index?stripWidth:tabWidth);
        widthLabel.setText(index?uiText("纸条总宽 (mm)"):uiText("折舌宽度 (mm)"));
        queue();
    });
    connect(&supports,&QCheckBox::toggled,&options,[&](bool value){stock.setEnabled(value);queue();});
    for(auto* field:std::array<QDoubleSpinBox*,4>{&width,&stock,&ratio.numerator,&ratio.denominator})
        connect(field,&QDoubleSpinBox::valueChanged,&options,queue);
    ratio.onFitChanged=queue;
    connect(&options.pageList,&QTableWidget::currentCellChanged,&options,refreshPage);
    bindUiRefresh(&options,[&]{
        options.setWindowTitle(uiText("纸模纸样"));
        paperLabel.setText(uiText("纸张"));
        jointLabel.setText(uiText("接缝"));
        joint.setItemText(0,uiText("折舌"));
        joint.setItemText(1,uiText("内贴纸条"));
        widthLabel.setText(joint.currentIndex()==1?uiText("纸条总宽 (mm)"):uiText("折舌宽度 (mm)"));
        supports.setText(uiText("横向撑板"));
        stockLabel.setText(uiText("纸板厚度 (mm)"));
        options.setPageCount(sheet?sheet->count():0);
        refreshPage();
    });
    queue();
    const bool accepted=runStudioDialog(options)==QDialog::Accepted;
    if(token)token->store(true);
    if(!accepted||!sheet)return;
    auto target=studioSaveFile(this,uiText("保存纸模纸样"),preferenceFileLocation("export",uiText("纸模纸样.pdf")),"PDF (*.pdf)");
    if(target.isEmpty())return;
    if(QFileInfo(target).suffix().isEmpty())target+=".pdf";
    const auto error=current()?sheet->write(target):uiText("船模版本已更改，请重新展开板片。");
    status_->setMessage(error.isEmpty()?uiText("已保存到：")+target:error,
                        error.isEmpty()?StudioMessageRole::Feedback:StudioMessageRole::Warning);
}

void PlatesDialog::chooseExport(const QString& format){
    if(!data_)return;
    std::shared_ptr<PdfSheet> sheet;
    if(format=="pdf") {
        if(!selectPdfSettings(sheet))return;
    }
    auto path=studioSaveFile(this,uiText("保存展开图"),preferenceFileLocation("export",QString(uiText("展开图.%1")).arg(format)),QString("%1 (*.%1)").arg(format));
    if(path.isEmpty())return;
    if(sheet&&QFileInfo(path).suffix().isEmpty())path+=".pdf";
    auto error=sheet?sheet->write(path,pdfNumerator_,pdfDenominator_):exportFile(path,format);
    status_->setMessage(error.isEmpty()?uiText("已保存到：")+path:error,error.isEmpty()?StudioMessageRole::Feedback:StudioMessageRole::Warning);
}

bool PlatesDialog::selectPdfSettings(std::shared_ptr<PdfSheet>& sheet) {
    PdfExportDialog options(this);options.setObjectName("PlatePdfSettings");
    if(hasPendingStudioDialog(this))return false;
    try {sheet=pdfSheet(false);}catch(const std::exception& e){status_->setMessage(uiText(e.what()),StudioMessageRole::Warning);return false;}
    PdfScaleInputs fields(QStringLiteral("PlatePdf"),100000);
    fields.numerator.setValue(pdfNumerator_);
    fields.denominator.setValue(pdfDenominator_==0?pdfFixedDenominator_:pdfDenominator_);
    fields.setFitSinglePage(pdfDenominator_==0);
    options.setPageDimensions(QSizeF(297,210));
    options.addScale(&fields);
    StudioMessage warning(StudioMessageRole::Warning,uiText("展开图不包含材料成形余量；请检查边长和面积误差。"));
    warning.setObjectName("PlatePdfWarning");options.addPreviewFooter(&warning);
    StudioMessage progress(StudioMessageRole::Feedback);
    progress.setMessage(uiText("正在生成预览…"),StudioMessageRole::Feedback,true);
    options.addPreviewFooter(&progress);
    bool ready=false;
    QLabel pages;pages.setObjectName("PlatePdfPageCount");
    options.scaleOptions.addRow(uiText("页数"),&pages);
    auto refresh=[&]{
        options.setWindowTitle(QString(uiText("板材展开"))+" · PDF");
        const bool fit=fields.fitsSinglePage();
        const double numerator=fields.numerator.value(),denominator=fit?0:fields.denominator.value();
        const double k=sheet->scale(numerator,denominator);const auto grid=sheet->tiles(k);
        fields.showFitRatio(sheet->unitsToPixels/k);
        options.confirm()->setEnabled(ready&&grid.first>0);
        pages.setText(grid.first?options.locale().toString(grid.first*grid.second):uiText("超过 500 页"));
        options.setPageCount(grid.first*grid.second);
        if(!ready||!grid.first){options.preview.clearPage();return;}
        const auto caption=sheet->caption(numerator,denominator);
        const int page=options.previewPage();
        options.preview.showPage(sheet->physicalPaper.size(),k,0,[sheet,grid,caption,page](QPainter& p,QSizeF,double factor){
            p.translate(sheet->page.topLeft()-sheet->physicalPaper.topLeft());
            sheet->paint(p,page%grid.first,page/grid.first,factor,grid,caption);
        });
    };
    fields.onFitChanged=refresh;
    connect(&options.pageList,&QTableWidget::currentCellChanged,&options,refresh);
    connect(&fields.numerator,&QDoubleSpinBox::valueChanged,&options,refresh);
    connect(&fields.denominator,&QDoubleSpinBox::valueChanged,&options,refresh);
    bindUiRefresh(&options,refresh);
    refresh();
    using Prepared=QVector<PdfSheet::Ink>;
    auto* watcher=new QFutureWatcher<Prepared>(&options);
    connect(watcher,&QFutureWatcher<Prepared>::finished,&options,[&]{
        if(!watcher->future().resultCount()){
            progress.setMessage(uiText("无法创建 PDF。"),StudioMessageRole::Warning);return;
        }
        sheet->inks=watcher->result();sheet->parts.clear();ready=true;
        progress.hide();refresh();
    });
    auto promise=std::make_shared<QPromise<Prepared>>();
    watcher->setFuture(promise->future());
    QTimer::singleShot(0,&options,[snapshot=sheet,promise]{
        QThreadPool::globalInstance()->start([snapshot,promise]{
            promise->start();
            try{promise->addResult(snapshot->prepareInk());}catch(const std::exception&){}
            promise->finish();
        });
    });
    if(runStudioDialog(options)!=QDialog::Accepted||!ready)return false;
    pdfNumerator_=fields.numerator.value();pdfFixedDenominator_=fields.denominator.value();
    pdfDenominator_=fields.fitsSinglePage()?0:pdfFixedDenominator_;
    return true;
}
QString PlatesDialog::exportFile(const QString& path,const QString& format){
    try{if(!data_)throw std::runtime_error(uiText("尚未生成展开图。"));bool visible=false;for(const auto&p:data_->plates)visible|=p.visible;if(!visible)throw std::runtime_error(uiText("没有可见的板片可供导出。"));
        if(!QStringList{"dxf","txt","json","png","pdf"}.contains(format))throw std::runtime_error(uiText("不支持的导出格式。"));
        if(format=="pdf")return pdfSheet()->write(path,pdfNumerator_,pdfDenominator_);
        QSaveFile file(path);if(!file.open(QIODevice::WriteOnly))return file.errorString();
        if(format=="png"){QScopedValueRollback exportNames(static_cast<PlateScene*>(scene_)->exportNames,true);UncachedPlateRender vectorRender(items_);QImage image(2400,1600,QImage::Format_RGB32);image.fill(Qt::white);QPainter painter(&image);scene_->clearSelection();QRectF bounds;for(auto*i:items_)if(i->isVisible())bounds=bounds.united(i->sceneBoundingRect());scene_->render(&painter,QRectF(40,40,2320,1520),bounds,Qt::KeepAspectRatio);painter.end();select(currentPlate());if(!image.save(&file,"PNG"))throw std::runtime_error(uiText("图片写入失败。"));}
        else{std::array<bool,4> sections;for(int i=0;i<4;++i)sections[i]=sections_[i]->isChecked();auto bytes=format=="dxf"?data_->dxf(sections):format=="txt"?data_->text():QJsonDocument(data_->json()).toJson();if(file.write(bytes)!=bytes.size())return file.errorString();}
        if(!file.commit())return file.errorString();
        return {};
    }catch(const std::exception&e){return QString::fromUtf8(e.what());}
}
