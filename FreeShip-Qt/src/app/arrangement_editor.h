// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "hull_boundaries.h"
#include "arrangement_csv.h"
#include "core/object_catalog.h"
#include "core/interior.h"
#include <QWidgetAction>
#include <QRegularExpression>
#include "point_coordinate_popup.h"
#include "mesh_details.h"
#include <QShortcut>
#include <QSlider>
#include <QThreadPool>
#include <QAction>
#include "equipment_drawing.h"
#include "equipment_source.h"
#include "equipment_library.h"
#include <map>
#include "render/hull_view.h"
#include <QScreen>
#include <QCheckBox>
#include "equipment_mount_panel.h"
#include "equipment_clearance_panel.h"
#include "studio_sliding_choice.h"
#include "studio_motion.h"
#include "studio_numeric_pencil.h"
#include "studio_table.h"
#include "studio_theme.h"
#include <QTableWidget>
#include <QTreeWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QApplication>
#include <QCheckBox>
#include <QFormLayout>
#include <QSplitter>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QPushButton>
#include <QLineEdit>
#include <QListWidget>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QHeaderView>
#include <QStackedWidget>
#include <QMenu>
#include <QUuid>
#include <QPointer>
#include <QFile>
#include <QSaveFile>
#include <QTextStream>

// Only the document service moves rows. During a gesture paint a target
// without mutating the tree or changing the selected equipment.
class ArrangementTree final:public QTreeWidget {
    QPersistentModelIndex source;
    QPoint start,pointer;
    QPointer<ObjectDragLabel> ghost;
    bool incoming=false;
    bool dragging=false;
    QTimer scroll;
    bool objectList()const{return objectName()=="object_tree";}
    void drawRow(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
        // The spanned footer contains buttons only. Leave the viewport background
        // intact so each button handles its own hover state.
        if(objectList()&&isFirstColumnSpanned(index.row(),index.parent()))return;
        QTreeWidget::drawRow(painter,option,index);
    }
    std::optional<fs::EntityId> destination()const{
        if(!source.isValid()||(!objectList()&&source!=currentIndex().siblingAtColumn(0))||
           !viewport()->rect().contains(pointer)||!canMove)return {};
        const auto index=indexAt(pointer);
        if(index.isValid()&&(index.column()!=0||!index.data(Qt::UserRole+2).toString().isEmpty()))return {};
        const auto id=index.data(Qt::UserRole+1).toULongLong();
        if(!canMove(id))return {};
        return id; // Zero denotes the top level, never an equipment target.
    }
    void updateDrag(){
        viewport()->setCursor(destination()?Qt::ClosedHandCursor:Qt::ForbiddenCursor);
        viewport()->update();
    }
public:
    std::function<void()> blankClick,editColor;
    bool blank=false;
    bool hasStructure=false;
    void updateKindColumn(){
        if(objectList()&&columnCount()==5)setColumnHidden(3,!hasStructure||width()<340);
    }
    void resizeEvent(QResizeEvent* e)override{
        QTreeWidget::resizeEvent(e);
        updateKindColumn();
    }
    std::function<bool(fs::EntityId)> canMove;
    std::function<void(fs::EntityId)> moveTo;
    ArrangementTree(){
        setVerticalScrollMode(ScrollPerPixel);
        scroll.setInterval(30);
        connect(&scroll,&QTimer::timeout,this,[this]{
            if(!source.isValid()){cancelDrag();return;}
            const int dy=pointer.y()<22?-10:pointer.y()>=viewport()->height()-22?10:0;
            if(dy&&viewport()->rect().contains(pointer)){
                auto* bar=verticalScrollBar();bar->setValue(bar->value()+dy);updateDrag();
            }
        });
    }
    std::function<void(QString)> toggleDevice;
    bool moving()const{return dragging||incoming;}
    std::optional<QString> dropFolder(QPoint global)const{
        const auto pos=viewport()->mapFromGlobal(global);
        if(!isVisible()||!isEnabled()||!viewport()->rect().contains(pos))return {};
        auto index=indexAt(pos).siblingAtColumn(0);
        if(!index.isValid()||!index.data(Qt::UserRole).isValid())return QString{};
        if(!index.data(Qt::UserRole+2).toString().isEmpty())return {};
        return index.data(Qt::UserRole).toString();
    }
    bool highlightFolder(std::optional<QPoint> global){
        incoming=global&&dropFolder(*global).has_value();
        if(incoming)pointer=viewport()->mapFromGlobal(*global);
        viewport()->update();return incoming;
    }
    void cancelDrag(){
        delete ghost.data();incoming=false;
        scroll.stop();source=QPersistentModelIndex();
        if(dragging){dragging=false;viewport()->unsetCursor();viewport()->update();}
    }
protected:
    QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index,const QEvent* event=nullptr)const override{
        if(objectList()&&event&&event->type()==QEvent::FocusIn)return QItemSelectionModel::NoUpdate;
        return QTreeWidget::selectionCommand(index,event);
    }
    void drawBranches(QPainter* painter,const QRect& rect,const QModelIndex& index)const override{
        if(!objectList())QTreeWidget::drawBranches(painter,rect,index);
    }
    void mousePressEvent(QMouseEvent* e)override{
        cancelDrag();
        start=e->position().toPoint();
        const QPersistentModelIndex row=indexAt(start);
        if(objectList()&&row.isValid()&&!QModelIndex(row).siblingAtColumn(0).data(Qt::UserRole).isValid()){e->accept();return;}
        blank=e->button()==Qt::LeftButton&&!row.isValid();if(blank){e->accept();return;}
        const auto id=row.data(Qt::UserRole+2).toString();
        if(objectList()&&row.column()==0&&id.isEmpty()&&e->button()==Qt::LeftButton&&!e->modifiers()){
            setExpanded(row,!isExpanded(row));e->accept();return;
        }
        if(row.column()==0&&!id.isEmpty()&&toggleDevice){
            if(e->button()==Qt::RightButton&&selectionModel()->isSelected(row)){e->accept();return;}
            if(e->button()==Qt::LeftButton&&e->modifiers().testFlag(Qt::ControlModifier)){
                toggleDevice(id);e->accept();return;
            }
        }
        QTreeWidget::mousePressEvent(e);
        if(e->button()==Qt::LeftButton&&row.isValid()&&row.column()==0&&(objectList()||row==currentIndex())&&
           start.x()>=visualRect(row).left()&&state()!=EditingState)source=row;
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        if(!source.isValid()||!e->buttons().testFlag(Qt::LeftButton)){
            cancelDrag();
            if(!e->buttons().testFlag(Qt::LeftButton))QTreeWidget::mouseMoveEvent(e);
            return;
        }
        pointer=e->position().toPoint();
        if(!dragging&&(pointer-start).manhattanLength()>=QApplication::startDragDistance()){
            dragging=true;scroll.start();
            if(objectList())ghost=new ObjectDragLabel(this,qvariant_cast<QIcon>(source.data(Qt::DecorationRole)),source.data().toString());
        }
        if(ghost)ghost->follow(e->globalPosition().toPoint());
        if(dragging)updateDrag();
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(blank){blank=false;if(blankClick&&(e->position().toPoint()-start).manhattanLength()<QApplication::startDragDistance())blankClick();e->accept();return;}
        if(!dragging||e->button()!=Qt::LeftButton){
            const auto pos=e->position().toPoint();
            const auto rect=visualRect(source);
            const bool color=editColor&&source.isValid()&&source.column()==0&&rect.contains(pos)
                &&start.x()-rect.left()<20&&pos.x()-rect.left()<20&&e->button()==Qt::LeftButton;
            cancelDrag();QTreeWidget::mouseReleaseEvent(e);
            if(color)editColor();
            return;
        }
        pointer=e->position().toPoint();
        const auto target=destination();
        cancelDrag();
        QMouseEvent reset(QEvent::MouseButtonRelease,QPointF(-1,-1),e->globalPosition(),e->button(),e->buttons(),e->modifiers());
        if(objectList()){
            QSignalBlocker block(this);
            QTreeWidget::mouseReleaseEvent(&reset);
        }else QTreeWidget::mouseReleaseEvent(&reset);
        e->accept();
        if(target&&moveTo)moveTo(*target);
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(e->key()==Qt::Key_Escape&&source.isValid()){cancelDrag();e->accept();return;}
        QTreeWidget::keyPressEvent(e);
    }
    void hideEvent(QHideEvent* e)override{cancelDrag();QTreeWidget::hideEvent(e);}
    void paintEvent(QPaintEvent* e)override{
        QTreeWidget::paintEvent(e);
        if(!dragging&&!incoming)return;
        if(ghost&&source.isValid()){
            QPainter clear(viewport());clear.fillRect(visualRect(source),palette().base());
        }
        const auto target=incoming?std::optional<fs::EntityId>(indexAt(pointer).siblingAtColumn(0).data(Qt::UserRole+1).toULongLong()):destination();
        if(!target)return;
        QPainter p(viewport());
        const auto ink=palette().color(QPalette::Highlight);
        auto tint=ink;tint.setAlpha(40);
        const QRect box=*target?visualRect(indexAt(pointer).siblingAtColumn(0)):
            QRect(1,qBound(0,pointer.y()-15,qMax(0,viewport()->height()-30)),viewport()->width()-2,30);
        p.fillRect(box,tint);p.setPen(QPen(ink,2));p.drawRect(box.adjusted(1,1,-1,-1));
        if(!*target){p.setPen(palette().color(QPalette::Text));p.drawText(box,Qt::AlignCenter,uiText("移到顶层"));}
    }
};

// Integrated into LayerPanel. Keep the original editable flat list (and its
// optimistic layer edits) for documents without child rows.
// Reserve the label column, then divide the field width between numeric
// columns. Studio table measurement can still grow a column for long values.
class DeviceValueTable final:public QTableWidget {
public:
    explicit DeviceValueTable(int rows):QTableWidget(rows,4){}
protected:
    void resizeEvent(QResizeEvent* event)override{
        QTableWidget::resizeEvent(event);
        const int width=maximumViewportSize().width()-1;
        int label=0;
        if(rowCount()==2){
            for(int i=0;i<2;++i)if(item(i,0))label=qMax(label,fontMetrics().horizontalAdvance(item(i,0)->text())+16);
        }
        const int count=label?3:4;
        if(width<=label)return;
        for(int col=0;col<4;++col){
            auto* heading=horizontalHeaderItem(col);
            if(!heading)continue;
            int w=label&&col==0?label:(width-label)/count;
            if(col==3)w+=(width-label)%count;
            if(heading->sizeHint().width()!=w){
                heading->setSizeHint(QSize(w,0));
                // Set the visible width before the deferred table measurement runs.
                if(qFuzzyCompare(property("studio_table_scale").toDouble(),1.))setColumnWidth(col,w);
            }
        }
    }
};

class DevicePage final:public QWidget {
    void resizeEvent(QResizeEvent* event)override{
        QWidget::resizeEvent(event);
        auto* row=static_cast<QBoxLayout*>(layout());
        const int fieldWidth=qMax(390,fontMetrics().horizontalAdvance(QString(48,'0')));
        const int minForm=340;
        // Reserve room for the four view buttons and the point editor.
        const bool narrow=width()<minForm+200;
        row->setDirection(narrow?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
        auto* form=row->itemAt(0)->widget();
        form->setMaximumWidth(narrow?QWIDGETSIZE_MAX:qMin(fieldWidth,qMax(minForm,width()-250)));
        row->setStretch(0,narrow?3:5);
        row->setStretch(1,2);
        row->setGeometry(contentsRect());
    }
};

#include "object_viewport.h"

// Keep controls on the canvas in both the geometry and inspection views.
// These siblings cover only the buttons, so empty space still takes picks.
class ObjectViewStack final:public QStackedWidget {
public:
    QList<QWidget*> controls;
    QToolButton *mode=nullptr,*sizeButton=nullptr;
    QList<QWidget*> fullscreenControls;
    void expandedIcon(bool full){
        for(auto* control:fullscreenControls)control->setVisible(full);
        QPixmap image(40,40);image.setDevicePixelRatio(2);image.fill(Qt::transparent);
        QPainter pen(&image);pen.setRenderHint(QPainter::Antialiasing);
        pen.setPen(QPen(studioColor(0x2c6259),1.65,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        pen.translate(10,10);
        for(int i=0;i<4;++i){
            pen.drawLine(QPointF(2,2),QPointF(7.5,7.5));
            const double tip=full?2:7.5,end=full?6.5:3;
            pen.drawLine(QPointF(tip,tip),QPointF(tip,end));
            pen.drawLine(QPointF(tip,tip),QPointF(end,tip));
            pen.rotate(90);
        }
        pen.end();
        sizeButton->setIcon(QIcon(image));
        sizeButton->setText(uiText(full?"退出全屏":"全屏"));
        sizeButton->setAccessibleName(sizeButton->text());
        sizeButton->resize(sizeButton->sizeHint());
        arrange();
        sizeButton->setProperty("expanded",full);
    }
    void arrange(){
        if(!currentWidget()||!mode||!sizeButton)return;
        constexpr int margin=6,minGap=10;
        const int available=qMax(1,width()-2*margin);
        int used=0,y=margin,h=0;
        QList<QWidget*> line;
        // Match StudioBar: distribute spare width cumulatively to avoid rounding drift.
        auto placeLine=[&]{
            const int extra=qMax(0,available-used),count=int(line.size());
            int x=margin;
            for(int i=0;i<count;++i){
                auto* group=line[i];
                const int spread=count>1?qRound(double(i)*extra/(count-1)):
                    (group==sizeButton?extra:0);
                group->move(x+spread,y);
                group->raise();
                x+=group->width()+minGap;
            }
            y+=h+margin;
            line.clear();used=h=0;
        };
        auto groups=controls;
        groups.prepend(mode);
        groups.append(sizeButton);
        for(auto* group:groups){
            if(group!=mode&&group!=sizeButton&&group->isHidden())continue;
            auto size=group==mode?mode->size():group->sizeHint();
            if(size.width()>available&&group->heightForWidth(available)>0)
                size=QSize(available,group->heightForWidth(available));
            group->resize(size);
            if(!line.isEmpty()&&used+minGap+group->width()>available)placeLine();
            used+=group->width()+(line.isEmpty()?0:minGap);
            h=qMax(h,group->height());
            line.append(group);
        }
        placeLine();
    }
    void resizeEvent(QResizeEvent* event)override{QStackedWidget::resizeEvent(event);arrange();}
    void showEvent(QShowEvent* event)override{QStackedWidget::showEvent(event);arrange();}
};

class DeviceViewport final:public HullView {
public:
    std::function<void(QPainter&)> drawParameters;
    void paintEvent(QPaintEvent* e)override{
        HullView::paintEvent(e);
        if(drawParameters){QPainter p(this);drawParameters(p);}
    }
    void contextMenuEvent(QContextMenuEvent*)override{}
};

class ArrangementEditor final:public QObject {
    class ActionButton final:public QPushButton {
    public:
        QSize sizeHint()const override{
            auto size=QPushButton::sizeHint();
            if(!text().isEmpty())size.setWidth(qMax(size.width(),fontMetrics().horizontalAdvance(text())+16));
            return size;
        }
    };
    LayerPanel* owner;
    QWidget *left,*right;
    QTableWidget* readings;
    std::array<QDoubleSpinBox*,4> overrides{};
    QToolButton* exportButton;
    ArrangementTree* tree;
    QStackedWidget *leftStack,*rightStack;
    QPushButton *addLayer;
    QLineEdit *model,*maker;
    static void flatTextCell(QLineEdit* field){
        field->setFrame(false);
        setStudioStyle(field,"QLineEdit { background:palette(base); border:none; border-radius:0; padding:0; }");
        field->setTextMargins(4,0,3,0);
    }
    StudioOptionButtons *fixed,*weightMode;
    QDoubleSpinBox* density;
    QLabel* calculatedMass;
    std::array<QToolButton*,3> serviceLinks{};
    // Editing preferences belong to the shared equipment definition, not the FBM geometry.
    QHash<QString,int> linkedAxes;
    QJsonObject serviceValues()const{
        return data()["types"].toObject().value(part()["type"].toString()).toObject()["service"].toObject();
    }
    void setServiceDistance(int side,double metres,bool apply){
        if(syncing||!enabled||partId.isEmpty())return;
        const bool both=serviceLinks[side/2]->isChecked();
        auto values=serviceValues();
        if(values.isEmpty())for(auto key:fs::clearance::sides)values[key]=0.;
        for(int i:{side,side^1}){
            QSignalBlocker lock(distances[i]);
            distances[i]->setValue(objectUnit.display(metres));
            values[fs::clearance::sides[i]]=metres;
            if(!both)break;
        }
        if(apply)modify("service",values,true);
    }
    static QIcon serviceIcon(bool linked){
        QPixmap image(40,40);image.setDevicePixelRatio(2);image.fill(Qt::transparent);
        QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(studioColor(linked?0x166358:0x526f66),1.6,Qt::SolidLine,Qt::RoundCap));
        painter.translate(10,10);painter.rotate(-45);
        for(int i=0;i<2;++i){
            painter.drawArc(QRectF(-9,-3.5,10,7),90*16,180*16);
            for(double y:{-3.5,3.5})painter.drawLine(QPointF(-4,y),QPointF(linked?0:-2,y));
            painter.rotate(180);
        }
        if(linked)painter.drawLine(-4,0,4,0);
        else painter.drawLine(0,-7,0,7);
        painter.end();return QIcon(image);
    }
    void syncServiceLinks(const QString& type,const QJsonObject& space){
        int mask=linkedAxes.value(type);
        for(int i=0;i<3;++i){
            // Undo of an initial equalisation can restore two different distances.
            if(space.value(fs::clearance::sides[2*i]).toDouble()!=space.value(fs::clearance::sides[2*i+1]).toDouble())
                mask&=~(1<<i);
            serviceLinks[i]->setChecked(mask&(1<<i));
        }
        if(mask)linkedAxes[type]=mask;else linkedAxes.remove(type);
    }
    QTableWidget* weightTable;
    QLabel* serviceTitle;
    ModelingLengthUnit objectUnit{"",1.};
    void syncObjectUnits(const QString& modelUnits){
        const auto unit=arrangementLengthUnit(modelUnits);
        if(unit.symbol==objectUnit.symbol)return;
        if(plateDrag.active)clearPlateHandle();
        objectUnit=unit;
        const auto suffix=QString(" (%1)").arg(unit.symbol);
        serviceTitle->setText(uiText("检修空间")+suffix);
        setStudioHeaderGroups(weightTable,{{uiText("局部重心")+suffix,1,{"X","Y","Z"}}});
        setStudioHeaderGroups(plateMass,{{uiText("全船坐标系重心")+suffix,1,{"X","Y","Z"}}});
        position->setHorizontalHeaderLabels({uiText("坐标")+suffix,"X","Y","Z"});
        for(auto* field:distances){
            const QSignalBlocker block(field);
            field->setRange(0,unit.display(1e4));
            field->setSingleStep(unit.display(.01));
        }
        for(auto key:{"gx","gy","gz"}){
            auto* field=fields[key];
            const QSignalBlocker block(field);
            field->setRange(unit.display(-1e6),unit.display(1e6));
            field->setSingleStep(unit.display(.01));
        }
        mount->setLengthUnit(unit);
        pointPopup->hide();
        preview->update();
    }
    QStackedWidget* massPages;
    QWidget *deviceTools,*densityRow;
    QTableWidget* position;
    QLabel* deviceFrame=nullptr;
    QVector<fs::ga::Frame> objectFrames;
    QString frameCaption(double x)const{
        if(objectFrames.isEmpty())return {};
        // Same preceding station and endpoint tolerance as Design::frameAt.
        auto it=std::upper_bound(objectFrames.cbegin(),objectFrames.cend(),x+1.e-8,
            [](double v,const auto& frame){return v<frame.x;});
        if(it!=objectFrames.cbegin())--it;
        const double delta=objectUnit.display(x-it->x);
        const auto label=QString("FR %1").arg(it->number);
        if(std::abs(delta)<.0005)return label;
        return label+QString(" %1 %2 %3").arg(delta<0?"−":"+").arg(std::abs(delta),0,'f',3).arg(objectUnit.symbol);
    }
    void showDeviceCoordinates(const QJsonObject& a,const QJsonObject& p){
        if(p.isEmpty()||!deviceFrame)return;
        const auto c=fs::arr::load(a,p).center;
        const auto base=fs::arr::xyz(p);
        const double values[]={base.x,base.y,base.z,c.x,c.y,c.z};
        for(int i=0;i<6;++i)position->item(i/3,i%3+1)->setText(fmt(objectUnit.display(values[i])));
        deviceFrame->setVisible(!objectFrames.isEmpty());
        deviceFrame->setText("X   "+frameCaption(base.x));
    }
    PointCoordinatePopup* pointPopup;
    bool vertexProperties=false;
    QHash<QString,QDoubleSpinBox*> fields;
    QHash<QString,QTreeWidgetItem*> itemByKey;
    QSet<QString> folded;
    QString partId,document,pendingDevice;
    EquipmentSource* source;
    EquipmentLibrary* library;
    DeviceViewport* preview;
    ObjectViewport* context;
    ObjectViewStack* viewportStack;
    QStackedWidget* fieldsStack;
    StudioOptionButtons* scope;
    QVBoxLayout* viewColumn;
    QCheckBox* snaps;
    QStringList framed;
    int previousScope=-1;
    bool editingSpace=false, inspecting=false, previewingGap=false;
    void resumeEditing(){
        if(!editingSpace&&!inspecting&&!previewingGap)return;
        editingSpace=inspecting=previewingGap=false;
        clearance->clearMark();
        updateScene();
    }
    bool eventFilter(QObject* target,QEvent* event)override{
        if(target==info){
            if(event->type()==QEvent::Resize||event->type()==QEvent::Show){
                const int width=info->layout()->contentsRect().width();
                for(auto* options:{outlineMode,plateWeight})if(width>0)
                    options->setFixedHeight(options->heightForWidth(width));
            }
            return false;
        }
        if(target==preview){
            if(event->type()==QEvent::DynamicPropertyChange&&
               static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName()=="placementPreview"&&
               !partId.isEmpty()&&previewId==partId&&snapshot&&deviceFrame){
                const auto moved=preview->property("placementPreview").toJsonObject();
                const auto a=moved.isEmpty()?data():moved;
                showDeviceCoordinates(a,a["parts"].toObject().value(partId).toObject());
            }
            if(!handleObject.isEmpty()&&plateEvent(event))return true;
            return false;
        }
        if(target->property("plateKey").isValid()){
            if(!syncing&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::FocusIn))
                selectPlateHandle(target->property("plateKey").toString());
            return false;
        }
        if(target==context&&event->type()==QEvent::KeyPress&&!context->draggingSpace()){
            auto* key=static_cast<QKeyEvent*>(event);
            if(!key->modifiers()&&preview->chooseSelectionModeByKey(key->key()))return true;
        }
        if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape
           &&(editingSpace||inspecting||previewingGap)&&!context->draggingSpace()){
            if(target==clearance->minimumField()){
                auto* field=clearance->minimumField();
                field->setValue(field->value());
            }
            resumeEditing();preview->setFocus();return true;
        }
        if(target!=context&&(event->type()==QEvent::FocusIn||event->type()==QEvent::MouseButtonPress)&&!syncing&&!partId.isEmpty()){
            if(target==clearance->minimumField()){
                if(owner->isVisible()&&!previewingGap&&selection.size()==1){
                    mount->stop();
                    clearance->clearMark();inspecting=editingSpace=false;previewingGap=true;
                    seeSurroundings();frameScene();
                }
            }
            else if(!editingSpace){
                mount->stop();
                clearance->clearMark();inspecting=previewingGap=false;editingSpace=true;
                seeSurroundings();frameScene();
            }
        }
        return QObject::eventFilter(target,event);
    }
    void updateScene(){
        if(!objectMode()||!snapshot||!catalog){context->previewClearance(0);context->setSnapshot({});framed.clear();previousScope=-1;return;}
        const auto id=selection.value(0);
        const bool editable=selection.size()==1&&!partId.isEmpty()&&id==partId;
        if(!editable)previewingGap=false;
        context->previewClearance(previewingGap?clearance->gapMm():0);
        const bool solo=scope->currentIndex()==0;
        const bool chosen=selection.size()==1&&catalog->rows.contains(id)&&!catalog->rows.value(id).group();
        if(!chosen&&expanded->isVisible())expanded->close();
        viewColumn->parentWidget()->setVisible(chosen);
        if(!chosen){
            context->setSnapshot({});preview->setDeviceEnvironment({},QString{},0);
            previousScope=-1;framed.clear();return;
        }
        const bool detail=!inspecting&&!previewingGap&&!(editable&&(editingSpace||mount->active()));
        const bool nearby=scope->currentIndex()==1;
        viewportStack->setCurrentWidget(detail?static_cast<QWidget*>(preview):context);
        snaps->setVisible(!detail&&!solo&&!mount->active());
        viewportStack->arrange();
        if(!detail)pointPopup->hide();
        expanded->setWindowTitle(selection.size()==1?catalog->rows.value(id).fields["name"].toString():uiText("对象"));
        const bool enteringChecks=!context->property("watchPlacement").toBool();
        context->checks(inspecting||previewingGap||(editable&&editingSpace));
        if(detail){
            preview->setProperty("interiorOptions",QVariant::fromValue(displayOptions));
            preview->setDeviceEnvironment(snapshot,id,scope->currentIndex());
            return;
        }
        auto opts=displayOptions;
        context->setProperty("objectOrbitScope",scope->currentIndex());
        if(solo&&!opts.ids.isEmpty())opts.mode=3;
        else if(nearby&&opts.mode==0)opts.mode=1;
        auto prev=context->snapshot();
        const bool documentChanged=!prev||prev->documentId!=snapshot->documentId;
        const bool modified=prev!=snapshot;
        if(modified)context->setSnapshot(snapshot);
        context->setProperty("interiorOptions",QVariant::fromValue(opts));
        context->setEquipmentSelection({});
        const bool serviceActive=editable&&editingSpace;
        context->space(partId,serviceActive);

        clearance->focusOn(editable?partId:QString{},enteringChecks);
        if(previousScope!=scope->currentIndex()||documentChanged||(scope->currentIndex()!=2&&selection!=framed)){
            previousScope=scope->currentIndex();framed=selection;
            QTimer::singleShot(0,this,[this]{frameScene();});
        }
    }
    void frameScene(){
        if(!context->isVisible())return;
        context->focusItems(scope->currentIndex()==2?QStringList{}:displayOptions.ids,displayOptions.scene);
    }
    void seeSurroundings(){
        if(scope->currentIndex()==0)scope->setCurrentIndex(1);
        updateScene();
    }
    QDialog* expanded;
    QString previewId;
    // Keep the same indices across edits so a selected edge/face survives publication.
    static fs::arr::EquipmentMesh editableMesh(const QJsonObject& t){
        using Mesh=fs::arr::EquipmentMesh;
        if(t["shape"]=="mesh")return Mesh::decode(t["mesh"].toString());
        Mesh mesh;
        fs::arr::equipmentBoxes(t,[&](double x,double y,double z,double l,double w,double h,QColor){
            const auto offset=quint32(mesh.points.size());
            for(int i=0;i<8;++i)mesh.points.append(Mesh::Point{x+(i&1?l:0),y+(i&2?w:0),z+(i&4?h:0)});
            for(auto face:QVector<QVector<quint32>>{{0,2,3,1},{4,5,7,6},{0,1,5,4},{1,3,7,5},{3,2,6,7},{2,0,4,6}}){
                for(auto& i:face)i+=offset;
                mesh.faces.append(face);
            }
        });
        return mesh;
    }
    static void buildControls(fs::ModelSnapshot& m,const QJsonObject& p,const QJsonObject& t){
        buildMeshControls(m,editableMesh(t),&p,t);
    }
    static void buildMeshControls(fs::ModelSnapshot& m,const fs::arr::EquipmentMesh& mesh,const QJsonObject* placement,const QJsonObject& t){
        fs::Layer layer;layer.id=1;layer.symmetric=false;m.layers.append(layer);
        m.bothSides=false;
        const auto properties=t["vertexProperties"].toObject();
        for(const auto& v:mesh.points){
            auto q=placement?fs::arr::world(*placement,{v[0]*t["length"].toDouble(),v[1]*t["width"].toDouble(),v[2]*t["height"].toDouble()}):fs::Vec3{v[0],v[1],v[2]};
            q=fs::mount::mul(q,1./fs::arr::metres(m));
            fs::ControlPoint pt;pt.id=m.points.size()+1;pt.position=q;pt.locked=!placement;
            if(!properties.isEmpty()){
                const auto info=properties.value(QString::number(pt.id)).toObject();
                pt.name=info["name"].toString();
                pt.vertexType=qBound(0,info["type"].toInt(),3);
            }
            if(m.points.empty())m.minimum=m.maximum=q;
            else{
                auto& lo=m.minimum;auto& hi=m.maximum;
                lo={qMin(lo.x,q.x),qMin(lo.y,q.y),qMin(lo.z,q.z)};
                hi={qMax(hi.x,q.x),qMax(hi.y,q.y),qMax(hi.z,q.z)};
            }
            m.points.append(pt);
        }
        QSet<quint64> edges;
        fs::EntityId next=m.points.size()+1;
        for(const auto& ring:mesh.faces){
            fs::ControlFace face;face.id=next++;face.layer=layer.id;
            auto last=ring.last();
            for(auto i:ring){
                face.points.append(i+1);
                const quint64 key=(quint64(qMin(last,i))<<32)|qMax(last,i);
                if(!edges.contains(key)){
                    edges.insert(key);m.edges.append(fs::ControlEdge{next++,last+1,i+1,true});
                }
                last=i;
            }
            m.faces.append(face);
        }
    }
    void editDevicePoints(const QVector<fs::PointMove>& moves){
        auto base=preview->snapshot();
        if(!enabled||syncing||!base||!snapshot||previewId!=partId||partId.isEmpty()||
           base->revision!=snapshot->revision||base->documentId!=snapshot->documentId||moves.empty())return;
        auto a=data(),parts=a["parts"].toObject(),types=a["types"].toObject();
        const auto p=part();
        const auto key=p["type"].toString();
        auto t=types.value(key).toObject();
        if(base->arrangement["types"].toObject().value(key)!=t)return;
        auto mesh=editableMesh(t);
        const auto inverse=fs::mount::inverseFrame(fs::mount::axes(p));
        const double unit=fs::arr::metres(*base);
        for(auto& v:mesh.points){
            v[0]*=t.value("length").toDouble();v[1]*=t.value("width").toDouble();v[2]*=t.value("height").toDouble();
        }
        for(const auto& move:moves){
            if(!move.id||move.id>quint64(mesh.points.size()))return;
            auto q=fs::mount::applyFrame(inverse,fs::mount::diff(fs::mount::mul(move.position,unit),fs::arr::xyz(p)));
            if(p["mirror"].toBool())q.y=-q.y;
            mesh.points[move.id-1]={q.x,q.y,q.z};
        }
        auto lo=mesh.points.first(),hi=lo;
        for(const auto& v:mesh.points)for(int k=0;k<3;++k){
            lo[k]=qMin(lo[k],v[k]);hi[k]=qMax(hi[k],v[k]);
        }
        const fs::Vec3 offset{(lo[0]+hi[0])*.5,(lo[1]+hi[1])*.5,lo[2]};
        const char* sizes[]={"length","width","height"};
        for(int k=0;k<3;++k){
            const double size=hi[k]-lo[k];
            if(!std::isfinite(size)||size>1e4){warning->setText(uiText("设备尺寸超出范围。"));return;}
            t[sizes[k]]=size;
            for(auto& v:mesh.points)v[k]=size?(v[k]-lo[k])/size-(k==2?0:.5):0.;
        }
        // Changing the local origin must not move untouched vertices or mounting references.
        for(auto it=parts.begin();it!=parts.end();++it){
            auto placement=it.value().toObject();
            if(placement.value("type")!=key||placement.contains("reflectionOf"))continue;
            fs::arr::put(placement,fs::arr::world(placement,offset));it.value()=placement;
        }
        if(t.contains("mount")){
            auto mount=t.value("mount").toObject();
            fs::arr::put(mount,fs::mount::diff(fs::arr::xyz(mount),offset));t["mount"]=mount;
        }
        t["shape"]="mesh";t["mesh"]=mesh.encode();
        if(t.contains("densityKgM3")){
            if(!fs::arr::applyDensity(t,t.value("densityKgM3").toDouble())){
                warning->setText(uiText("无法计算有效体积或重量，请检查模型和密度。"));return;
            }
        }else fs::arr::put(t,fs::mount::diff(fs::arr::xyz(t,"g"),offset),"g");
        types[key]=t;a["parts"]=parts;a["types"]=types;
        commit(a,partId);
    }
    QList<fs::Layer> objectLayers()const{
        // The isolated mesh uses a synthetic layer solely for rendering.
        const auto number=part()["layer"];
        if(snapshot&&number.isDouble())for(const auto& layer:snapshot->layers)
            if(layer.fileLayerNumber==number.toInt())return {layer};
        return {};
    }
    void showEntity(HullEntity kind,fs::EntityId id,QPoint at){
        const auto m=preview->snapshot();
        if(!m||viewportStack->currentWidget()!=preview||preview->selectionKind()!=kind)return;
        const auto info=meshDetails(*m,kind,id);
        pointPopup->presentEntity(kind==HullEntity::Edge,at,objectLayers(),info.count,info.crease);
    }
    void editVertexProperties(fs::EntityId id,const QString& name,int type){
        const auto base=preview->snapshot();
        if(!base||!snapshot||partId.isEmpty()||previewId!=partId||base->documentId!=snapshot->documentId||
           base->revision!=snapshot->revision||!id||id>quint64(base->points.size())||base->points[id-1].locked||
           !preview->selectedPoints().contains(id)||type<0||type>3)return;
        const auto key=part()["type"].toString();
        const auto definition=data()["types"].toObject().value(key).toObject();
        if(base->arrangement["types"].toObject().value(key)!=definition)return;
        auto properties=definition["vertexProperties"].toObject();
        if(name.isEmpty()&&!type)properties.remove(QString::number(id));
        else properties[QString::number(id)]=QJsonObject{{"name",name},{"type",type}};
        modify("vertexProperties",properties.isEmpty()?QJsonValue(QJsonValue::Undefined):QJsonValue(properties),true);
    }
    void showVertex(bool toggle=false){
        const auto ids=preview->selectedPoints();
        const auto m=preview->snapshot();
        const auto id=ids.size()==1?*ids.begin():0;
        if(!m||!id||id>quint64(m->points.size())||preview->selectionKind()!=HullEntity::Point||
           viewportStack->currentWidget()!=preview){
            vertexProperties=false;pointPopup->hide();return;
        }
        const auto& point=m->points[id-1];
        const auto pos=preview->displayedControlPoint(id).value_or(point.position);
        const auto anchor=preview->projectControlPoint(id).toPoint();
        const bool changed=pointPopup->isHidden()||pointPopup->pointId()!=id;
        if(changed)vertexProperties=false;
        if(toggle)vertexProperties=!vertexProperties;
        if(changed||toggle)
            pointPopup->present(id,pos,m->units,preview->projection(),anchor,84,false,vertexProperties,
                                point.name,point.vertexType,objectLayers());
        else pointPopup->follow(pos,anchor);
        const bool writable=enabled&&!point.locked&&!partId.isEmpty();
        pointPopup->setEditingEnabled(writable,writable,writable);
    }
    void buildDeviceView(QWidget* page,QHBoxLayout* row){
        auto* pane=new QWidget(page);
        auto* box=new QVBoxLayout(pane);box->setContentsMargins(0,0,0,0);
        viewColumn=box;
        viewportStack=new ObjectViewStack;box->addWidget(viewportStack,1);
        auto choices=[this](const char* name,std::initializer_list<std::pair<const char*,const char*>> items){
            auto* group=new StudioOptionButtons(viewportStack);
            group->setObjectName(name);group->setIconSize({20,20});
            for(auto [key,label]:items){
                addUiItem(group,label);
                group->setItemIcon(group->count()-1,studioIcon(key));
            }
            bindUiRefresh(group,[group]{
                for(int i=0;i<group->count();++i){
                    auto* button=group->option(i);
                    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                    button->setAccessibleName(group->itemText(i));
                }
            });
            for(int i=0;i<group->count();++i){
                auto* b=group->option(i);
                // A scope/projection click ends in the canvas even on the already active option.
                connect(b,&QToolButton::clicked,this,[this]{
                    viewportStack->currentWidget()->setFocus(Qt::MouseFocusReason);
                });
                b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                b->setAutoRaise(true);
                b->setAccessibleName(group->itemText(i));
                setStudioStyle(b,"QToolButton{padding:2px 0px;background:#f6f9f7;border:1px solid #c7dbd2;border-radius:4px;}"
                                 "QToolButton:checked{background:transparent;border-color:transparent;}"
                                 "QToolButton:hover,QToolButton:focus{border-color:#84aa9c;}");
            }
            group->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
            group->option(0)->parentWidget()->layout()->setSpacing(2);
            viewportStack->controls<<group;
            viewportStack->fullscreenControls<<group;
            return group;
        };
        scope=choices("object_scope",{{"Object","仅对象"},{"ObjectNearby","周围环境"},{"ObjectShip","整船"}});
        scope->setCurrentIndex(0);
        auto* direction=choices("object_projection",{{"ViewPerspective","透视图"},{"ViewPlan","俯视图"},
                                                      {"ViewProfile","侧视图"},{"ViewBody","正视图"}});
        connect(direction,&QComboBox::currentIndexChanged,this,[this](int i){
            const HullProjection modes[]={HullProjection::Perspective,HullProjection::Plan,HullProjection::Profile,HullProjection::Body};
            if(i<0||i>=4)return;
            context->setProjection(modes[i]);preview->setProjection(modes[i]);
            if(preview->isVisible()){preview->fit();pointPopup->hide();showVertex();}
            else frameScene();
        });
        snaps=new QCheckBox(uiText("吸附"),viewportStack);snaps->setChecked(true);
        snaps->setToolTip(uiText("移动时吸附到基准"));viewportStack->controls<<snaps;
        connect(snaps,&QCheckBox::toggled,this,[this](bool on){displayOptions.snap=on;notifyPicked();});
        context=new ObjectViewport;context->setObjectName("object_context");
        context->fitBackground=[this]{frameScene();};
        context->setProjection(HullProjection::Perspective);
        context->setSelectionKind(HullEntity::Equipment);context->setTransformTool(HullTransform::Move);
        context->setAnimationsEnabled(false);context->setLegendVisible(false);context->setGridVisible(false);
        context->setControlNetVisible(false);context->setHydroVisible(false);context->setStudioAppearance(true);
        context->onMountPick=[this](auto hit){if(owner->acceptMountPick)owner->acceptMountPick(hit);};
        context->linked=[this](int side){return serviceLinks[side/2]->isChecked();};
        context->field=[this](int side,double value,bool apply){setServiceDistance(side,value,apply);};
        viewportStack->addWidget(context);
        context->installEventFilter(this);
        connect(scope,&QComboBox::currentIndexChanged,this,[this](int i){
            if(i==0){
                mount->stop();resumeEditing();
            }
            updateScene();
        });
        preview=new DeviceViewport;
        preview->drawParameters=[this](QPainter& p){paintPlateHandles(p);};
        preview->installEventFilter(this);
        preview->setObjectName("device_preview");
        preview->setProperty("watchPlacement",true);
        preview->setProjection(HullProjection::Perspective);
        preview->setProperty("deviceDetail",true);
        preview->setStudioAppearance(true);
        preview->setSelectionKind(HullEntity::Point);
        preview->installSelectionModeButton([](const QString& key){return studioIcon(key);});
        // Both canvases share the actual editing selector. Environment geometry stays unpickable.
        auto* mode=viewportStack->mode=preview->findChild<QToolButton*>("HullSelectionMode");
        mode->setParent(viewportStack);mode->setEnabled(true);mode->show();
        preview->onViewSettingsChanged=[this](const QString& key){
            if(key!="selection_mode"||viewportStack->currentWidget()!=context)return;
            mount->stop();
            editingSpace=inspecting=previewingGap=false;clearance->clearMark();
            updateScene();preview->setFocus();
        };
        auto* zoom=viewportStack->sizeButton=new QToolButton(viewportStack);
        zoom->setObjectName("object_fullscreen");zoom->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        zoom->setIconSize({20,20});zoom->setAutoRaise(true);
        setStudioStyle(zoom,"QToolButton{background:#f6f9f7;border:1px solid #c7dbd2;border-radius:4px;padding:2px;}"
                           "QToolButton:hover,QToolButton:focus{background:#e5f2ec;border-color:#84aa9c;}"
                           "QToolButton:pressed{background:#d6ebe2;}");
        bindUiRefresh(zoom,[stack=viewportStack]{stack->expandedIcon(stack->sizeButton->property("expanded").toBool());});
        viewportStack->expandedIcon(false);
        preview->setAnimationsEnabled(false);
        preview->setLegendVisible(false);preview->setGridVisible(false);preview->setHydroVisible(false);
        preview->setControlNetVisible(true);
        viewportStack->addWidget(preview);row->addWidget(pane,1);
        pointPopup=new PointCoordinatePopup(preview);
        pointPopup->hide();
        pointPopup->onApply=[this](fs::EntityId id,fs::Vec3 position){
            const auto ids=preview->selectedPoints();
            if(ids.size()==1&&ids.contains(id)&&preview->selectionKind()==HullEntity::Point)
                editDevicePoints({{id,position}});
        };
        pointPopup->onHistory=[this](bool redo){
            if(!owner->previewHistory(redo)&&owner->onListCommand)owner->onListCommand(redo?"redo":"undo",{});
        };
        pointPopup->onClose=[this]{preview->setFocus();};
        pointPopup->onProperties=[this](fs::EntityId id,const QString& name,int type){editVertexProperties(id,name,type);};
        preview->onRepeatPointClick=[this](fs::EntityId){showVertex(true);};
        preview->onRepeatEntityClick=[this](HullEntity kind,fs::EntityId id,QPoint at){
            if(kind==HullEntity::Edge)showEntity(kind,id,at);
        };
        preview->onEntitySelectionChanged=[this](HullEntity kind,const QSet<fs::EntityId>& ids){
            pointPopup->hide();
            if(kind!=HullEntity::Face||ids.size()!=1)return;
            const auto m=preview->snapshot();
            if(!m)return;
            for(const auto& face:m->faces)if(face.id==*ids.begin()&&!face.points.isEmpty()){
                QPointF center;
                for(auto id:face.points)center+=preview->projectControlPoint(id);
                showEntity(kind,face.id,(center/face.points.size()).toPoint());break;
            }
        };
        preview->onPointMovePreviewChanged=[this]{if(!pointPopup->isHidden())showVertex();};
        preview->pointNudgeObstruction=[this]{return pointPopup->isVisible()?pointPopup->geometry():QRect{};};
        expanded=new QDialog(owner,Qt::Dialog|Qt::FramelessWindowHint);
        expanded->setObjectName("device_preview_large");
        expanded->setWindowIcon(studioIcon("Object"));
        auto* large=new QHBoxLayout(expanded);large->setContentsMargins(0,0,0,0);large->setSpacing(0);
        auto* rail=new QScrollArea;
        deviceTools=rail;
        rail->setFrameShape(QFrame::NoFrame);
        rail->setWidgetResizable(true);
        rail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        mount=new EquipmentMountPanel;
        rail->setFixedWidth(mount->minimumWidth()+rail->verticalScrollBar()->sizeHint().width());
        rail->setWidget(mount);
        large->addWidget(rail);
        auto focusCanvas=[this]{
            viewportStack->show();viewportStack->currentWidget()->setFocus();
            if(viewportStack->currentWidget()==preview)showVertex();
        };
        connect(zoom,&QToolButton::clicked,this,[this,large,focusCanvas]{
            if(expanded->isVisible()){expanded->close();return;}
            const QSignalBlocker hold(objects);
            viewportStack->expandedIcon(true);
            large->addWidget(viewportStack);
            expanded->setScreen(owner->screen());
            expanded->showFullScreen();focusCanvas();
        });
        connect(expanded,&QDialog::finished,this,[this,focusCanvas]{
            const QSignalBlocker hold(objects);
            mount->stop();
            updateScene();
            viewportStack->expandedIcon(false);
            viewColumn->insertWidget(0,viewportStack,1);focusCanvas();
        });
        preview->onPickEquipment=[this](const QString& id,bool append){
            if(id!=partId||id.isEmpty()){
                if(!append)preview->setEquipmentSelection({});
                return;
            }
            preview->setEquipmentSelection({id});
        };
        preview->onMoveEquipment=[this](const fs::ModelSnapshot& base,const QJsonObject& next){
            if(!enabled||syncing||!snapshot||partId.isEmpty()||previewId!=partId||
               base.documentId!=snapshot->documentId||base.revision!=snapshot->revision)return;
            auto a=data(),parts=a["parts"].toObject(),types=a["types"].toObject();
            auto p=parts.value(partId).toObject();
            const auto key=p["type"].toString();
            const auto moved=next["parts"].toObject().value(partId).toObject();
            const auto type=next["types"].toObject().value(key).toObject();
            if(key.isEmpty()||moved["type"]!=key||type.isEmpty()||base.arrangement["types"].toObject().value(key)!=types.value(key))return;
            // Keep group, layer and visibility from the document, not the isolated preview.
            for(auto k:{"x","y","z","rx","ry","rz"})if(moved.contains(k))p[k]=moved[k];
            parts[partId]=p;types[key]=type;
            a["parts"]=parts;a["types"]=types;commit(a,partId);
        };
        preview->onPointsMoved=[this](const QVector<fs::PointMove>& moves){editDevicePoints(moves);};
        preview->onSelectionChanged=[this](const auto& ids){
            if(!handleObject.isEmpty())clearPlateHandle();
            if(ids.size()==1)preview->setTransformTool(HullTransform::Move);
            showVertex();
        };
    }
    // Generated panels and room sections can be inspected without exposing
    // the surrounding ship to picking or changing the parametric design.
    void inspectStructure(const QString& id){
        const auto old=preview->snapshot();
        const bool sameObject=old&&snapshot&&previewId==id&&old->documentId==snapshot->documentId;
        auto scene=displayOptions.scene;
        if(!scene||!scene->design||!snapshot||scene->revision!=snapshot->revision){
            // Clearing the snapshot resets the camera. Keep the previous mesh
            // until this object's replacement is ready, including rapid edits.
            if(sameObject&&catalogSource==snapshot&&poll.isActive())return;
            previewId.clear();preview->setSnapshot({});return;
        }
        if(sameObject&&old->revision==snapshot->revision)return;
        fs::arr::EquipmentMesh mesh;
        std::map<std::array<double,3>,quint32> indices;
        auto polygon=[&](const QVector<fs::Vec3>& points){
            QVector<quint32> ring;
            for(const auto& q:points){
                const std::array<double,3> xyz{q.x,q.y,q.z};
                const auto [it,added]=indices.emplace(xyz,quint32(mesh.points.size()));
                if(added)mesh.points.append({q.x,q.y,q.z});
                if(ring.empty()||ring.last()!=it->second)ring.append(it->second);
            }
            if(ring.size()>1&&ring.first()==ring.last())ring.removeLast();
            if(ring.size()>=3)mesh.faces.append(ring);
        };
        for(const auto& face:scene->displayFaces)if(face.id==id)polygon(face.vertices);
        if(catalog->rows.value(id).space()){
            // A room is the union of the same finite strips used for volume.
            // Draw the longitudinal skin and only the exposed part of each
            // end cap. A stack of transverse sections vanishes in side view.
            const auto& design=*scene->design;
            QPainterPath previous;
            auto cap=[&](double x,const QPainterPath& section){
                for(const auto& path:section.toFillPolygons()){
                    QVector<fs::Vec3> points;
                    for(auto p:path)points.append({x,p.x(),p.y()});
                    polygon(points);
                }
            };
            for(const auto& strip:design.strips){
                QPainterPath section;
                for(const auto& band:strip.spaces){
                    if(band.room<0||band.room>=design.rooms.size()||design.rooms[band.room].key!=id)continue;
                    section=section.isEmpty()?band.section:section.united(band.section);
                }
                if(section!=previous){
                    cap(strip.a,previous.subtracted(section));
                    cap(strip.a,section.subtracted(previous));
                }
                for(const auto& path:section.toSubpathPolygons()){
                    auto a=path.last();
                    for(auto b:path){
                        if(a!=b)polygon({{strip.a,a.x(),a.y()},{strip.b,a.x(),a.y()},
                                         {strip.b,b.x(),b.y()},{strip.a,b.x(),b.y()}});
                        a=b;
                    }
                }
                previous=section;
            }
            if(!design.strips.isEmpty())cap(design.strips.last().b,previous);
        }
        pointPopup->hide();preview->setSelectedPoints({});preview->setSelectedEntities({});
        if(mesh.faces.empty()){previewId.clear();preview->setSnapshot({});return;}
        auto m=std::make_shared<fs::ModelSnapshot>();
        m->documentId=snapshot->documentId;m->revision=snapshot->revision;m->units=snapshot->units;
        buildMeshControls(*m,mesh,nullptr,{});
        previewId=id;preview->setSnapshot(m);
        if(!sameObject)preview->fit();
    }
    void updateDeviceView(){
        // Integration strip boundaries are not editable control edges.
        const bool room=objectMode()&&selection.size()==1&&catalog&&catalog->rows.value(selection.first()).space();
        preview->setControlNetVisible(!room);
        if(objectMode()&&selection.size()==1&&catalog&&catalog->rows.contains(selection.first())&&
           !catalog->rows.value(selection.first()).group()&&!catalog->rows.value(selection.first()).part()){
            inspectStructure(selection.first());return;
        }
        if(!objectMode()||selection.size()!=1||partId.isEmpty()||part().isEmpty()){
            pointPopup->hide();
            if(!objectMode())expanded->close();
            previewId.clear();preview->setSnapshot({});return;
        }
        auto p=part();
        const auto key=p["type"].toString();
        const auto type=data()["types"].toObject().value(key).toObject();
        const auto old=preview->snapshot();
        // The layer panel publishes pending edits under the current revision.
        // Compare the isolated geometry as well so release never paints the old pose.
        p.remove("layer");p.remove("group");p["visible"]=true;
        if(old&&previewId==partId&&old->documentId==snapshot->documentId&&old->revision==snapshot->revision&&
           old->arrangement["parts"].toObject().value(partId)==p&&old->arrangement["types"].toObject().value(key)==type)return;
        const bool refit=!old||previewId!=partId||old->documentId!=snapshot->documentId;
        if(refit)pointPopup->hide();
        previewId=partId;
        expanded->setWindowTitle(p["name"].toString());
        auto m=std::make_shared<fs::ModelSnapshot>();
        m->documentId=snapshot->documentId;m->revision=snapshot->revision;m->units=snapshot->units;
        m->arrangement={{"version",1},{"parts",QJsonObject{{partId,p}}},{"types",QJsonObject{{key,type}}}};
        buildControls(*m,p,type);
        if(refit||old->points.size()!=m->points.size()||old->faces.size()!=m->faces.size()){
            preview->setSelectedPoints({});preview->setSelectedEntities({});
        }
        preview->setSnapshot(m);
        if(refit)preview->setSelectionKind(type.contains("facePaint")?HullEntity::Face:HullEntity::Point);
        showVertex();
        if(vertexProperties&&pointPopup->pointId()&&pointPopup->pointId()<=quint64(m->points.size())){
            const auto& point=m->points[pointPopup->pointId()-1];
            pointPopup->refreshProperties(point.name,point.vertexType);
        }
        if(refit)preview->fit();
    }
    EquipmentMountPanel* mount;
    EquipmentClearancePanel* clearance;
    QPointer<QDialog> drawing;
    QToolButton* drawingButton;
    bool locating=false;

    std::array<QDoubleSpinBox*,6> distances{};
    bool deselected=false;
    QListWidget* flat=nullptr;

#include "object_panel.inc"
    void storeDevice(){
        if(!enabled||part().isEmpty())return;
        source->hide();
        try{
            auto p=part();
            auto id=equipment_library::save(p,data()["types"].toObject()[p["type"].toString()].toObject());
            library->reload(id);warning->setText(uiText("已存入本机设备库。"));
        }catch(const std::exception& e){warning->setText(uiText(QString::fromUtf8(e.what())));}
    }
    void placeDevice(const QJsonObject& row,const QString& folder){
        if(!enabled||!snapshot)return;
        auto a=data(),parts=a["parts"].toObject(),types=a["types"].toObject();
        const auto id=uuid(),type=uuid();
        const auto unit=fs::arr::metres(*snapshot);
        types[type]=row["type"];
        parts[id]=QJsonObject{{"name",row["name"]},{"type",type},
            {"x",(snapshot->minimum.x+snapshot->maximum.x)*.5*unit},{"y",0},{"z",snapshot->waterlineZ*unit},
            {"rx",0},{"ry",0},{"rz",0},{"mirror",row["mirror"]},{"visible",true}};
        a["version"]=1;a["parts"]=parts;a["types"]=types;
        attach(a,id,folder);fs::arr::checkEquipmentBudget(a);fs::arr::validate(a);
        commit(a,id);
        if(partId!=id)warning->setText(uiText("请等当前编辑完成后再试。"));
    }
    QDialog* definition;
    void useGeometry(bool file){
        if(!enabled||!snapshot)return;
        if(source->name().isEmpty()){source->warn(uiText("请填写设备名称。"));return;}
        const auto id=uuid(),type=uuid();
        try{
            if(file){
                auto updated=source->imported(*snapshot,data(),0,id,type);
                attach(updated,id,destination());commit(updated,id);
                if(partId!=id){source->warn(uiText("请等当前编辑完成后再试。"));return;}
            }else{
                const auto ids=owner->selectedEquipmentFaces?owner->selectedEquipmentFaces():QSet<fs::EntityId>{};
                if(ids.isEmpty()){source->warn(uiText("请在视图中选面。"));return;}
                QJsonArray selection;auto ordered=ids.values();std::sort(ordered.begin(),ordered.end());
                for(auto v:ordered)selection.append(double(v));
                const QJsonObject fields{{"ids",selection},{"name",source->name()},
                    {"part_id",id},{"type_id",type},{"keep_source",source->keep()}};
                if(!owner->defineEquipment||!owner->defineEquipment(*snapshot,fields)){
                    source->warn(uiText("请等当前编辑完成后再试。"));return;
                }
                pendingDevice=id;
            }
            definition->accept();source->hide();
        }catch(const std::exception& e){source->warn(uiText(QString::fromUtf8(e.what())));}
    }
    bool syncing=false,enabled=false;
    fs::EntityId selected=0;
    std::shared_ptr<const fs::ModelSnapshot> snapshot;
    QJsonObject data()const{return snapshot?snapshot->arrangement:QJsonObject{};}
    const fs::Layer* layer()const{return snapshot?snapshot->layer(selected):nullptr;}
    int number()const{return layer()->fileLayerNumber.value();}
    QString key()const{return QString::number(number());}
    static QString uuid(){return QUuid::createUuid().toString(QUuid::WithoutBraces);}
    QJsonObject part()const{return data()["parts"].toObject()[partId].toObject();}
    void commit(QJsonObject a,const QString& next){
        if(syncing||!enabled||!snapshot||!submit)return;
        if(objectMode())a=fs::objects::organized(*snapshot,a);
        a=fs::arr::syncReflections(a);
        if(objectMode()&&!next.isEmpty()&&next!=partId){selection={next};selection.append(extra);}
        bool any=a.contains("minimum_gap_mm");
        for(auto k:{"parts","parents","weights","types","general","groups"}){
            if(a.value(k).toObject().isEmpty())a.remove(k);else any=true;
        }
        if(!any)a={};else a["version"]=1;
        if(a==data())return;
        try{fs::arr::checkEquipmentBudget(a);}
        catch(const std::exception& e){warning->setText(uiText(QString::fromUtf8(e.what())));return;}
        const QString old=partId;
        partId=next;
        if(!submit(a)){partId=old;refresh();}
    }
    void modify(const QString& k,const QJsonValue& v,bool definition){
        if(syncing||!enabled||partId.isEmpty())return;
        auto a=data(),p=part();if(p.isEmpty())return;
        const QString field=definition?"types":"parts",id=definition?p["type"].toString():partId;
        auto rows=a[field].toObject(),row=rows[id].toObject();
        if(k=="densityKgM3"&&v.isNull())row.remove(k);
        else row[k]=v;
        if(definition&&row.contains("densityKgM3")&&(k=="densityKgM3"||k=="shape"||k=="length"||k=="width"||k=="height")){
            if(!fs::arr::applyDensity(row,row.value("densityKgM3").toDouble())){
                warning->setText(uiText("无法计算有效体积或重量，请检查模型和密度。"));refresh();return;
            }
        }
        rows[id]=row;a[field]=rows;commit(a,partId);
    }
    void setFixed(bool on){
        if(syncing||!enabled||!layer())return;
        auto a=data(),w=a["weights"].toObject();
        if(on){
            auto value=w[key()].toObject();
            for(auto k:{"kg","gx","gy","gz"}){
                auto* field=fields[QString("f")+k];
                if(!value.contains(k)||field->value()!=field->property("loadedValue").toDouble())
                    value[k]=field->value();
            }
            w[key()]=value;
        }else w.remove(key());
        a["weights"]=w;commit(a,{});
    }
    void create(const QString& group){
        if(!enabled||!snapshot)return;
        auto a=data(),types=a["types"].toObject(),parts=a["parts"].toObject();
        const double scale=fs::arr::metres(*snapshot);
        auto& m=*snapshot;
        auto id=uuid(),type=uuid();
        double x=(m.minimum.x+m.maximum.x)*.5*scale;
        double z=m.waterlineZ*scale;
        types[type]=QJsonObject{{"shape","box"},{"length",.5},{"width",.3},{"height",.25},
            {"kg",0},{"gx",0},{"gy",0},{"gz",.125}};
        parts[id]=QJsonObject{{"name",QString(uiText("设备"))+" "+QString::number(parts.size()+1)},{"type",type},
            {"x",x},{"y",0},{"z",z},{"rx",0},{"ry",0},{"rz",0},{"visible",true}};
        a["parts"]=parts;a["types"]=types;attach(a,id,group);commit(a,id);
    }
    static void eraseDevices(QJsonObject& a,const QSet<QString>& ids){
        auto parts=a["parts"].toObject(),types=a["types"].toObject();
        QSet<QString> removed;
        for(const auto& id:ids)if(parts.contains(id))
            removed.insert(parts.take(id).toObject()["type"].toString());
        for(const auto& key:parts.keys()){
            const auto p=parts.value(key).toObject();
            if(ids.contains(p["reflectionOf"].toString()))parts.remove(key);
            else removed.remove(p["type"].toString());
        }
        for(const auto& type:removed)types.remove(type);
        a["parts"]=parts;a["types"]=types;
    }
    void removeDevice(const QString& id){
        if(!enabled||id.isEmpty())return;
        auto a=data();
        if(!a["parts"].toObject().contains(id))return;
        eraseDevices(a,{id});
        commit(a,id==partId?QString{}:partId);
    }
    QStringList extra;
    QStringList picked()const{
        if(partId.isEmpty())return {};
        QStringList ids{partId};
        const auto parts=data()["parts"].toObject();
        for(const auto& id:extra)if(id!=partId&&parts.contains(id))ids.append(id);
        return ids;
    }
    void pickGroup(QStringList ids){
        extra.clear();
        if(ids.isEmpty()){clearPicked();return;}
        const auto first=ids.takeFirst();
        pickDevice(first);
        extra=ids;selection={first};selection.append(ids);
        refresh();
    }
    void notifyPicked(){
        const auto ids=picked();
        const QSignalBlocker guard(tree);
        if(!ids.isEmpty())tree->clearSelection();
        for(const auto& id:ids)if(auto* row=itemByKey.value(id))row->setSelected(true);
        displayOptions.ids.clear();
        if(objectMode()&&catalog)displayOptions.ids=catalog->leaves(roots()).values();
        if(displayOptions.mode==3&&displayOptions.ids.isEmpty())displayOptions.mode=0;
        updateScene();
        owner->setProperty("interiorOptions",QVariant::fromValue(displayOptions));
        if(owner->onEquipmentSelected)owner->onEquipmentSelected(ids);
    }
    void operate(const QString& action){
        const auto ids=picked();
        if(!enabled||ids.isEmpty())return;
        auto a=data(),parts=a["parts"].toObject(),types=a["types"].toObject();
        const auto target=part()["type"].toString();
        if(action=="select_group"){
            if(!catalog||ids.size()!=1)return;
            const auto parent=catalog->rows.value(ids.first()).parent();
            if(parent.isEmpty()||!nodes.contains(parent))return;
            toObjects();selection={parent};extra.clear();partId.clear();refresh();
            objects->scrollToItem(nodes.value(parent));
            if(objects->isVisible())objects->setFocus();
            return;
        }
        if(action=="related"){
            QSet<QString> keys;
            for(const auto& id:ids)keys.insert(parts.value(id).toObject()["type"].toString());
            auto group=ids;
            for(auto i=parts.constBegin();i!=parts.constEnd();++i){
                const auto row=i.value().toObject();
                if(!row.contains("reflectionOf")&&keys.contains(row["type"].toString())&&!group.contains(i.key()))group.append(i.key());
            }
            pickGroup(group);return;
        }
        if(action=="link"){
            for(const auto& id:ids)if(types.value(parts.value(id).toObject()["type"].toString())!=types.value(target)){
                if(!confirmStudioAction(owner,uiText("关联"),uiText(QStringLiteral("所选设备将共用「%1」的模型和参数，保留各自的位置和角度。")).arg(part()["name"].toString()))||a!=data())return;
                break;
            }
        }
        QStringList result;
        for(auto id:ids){
            auto p=parts.value(id).toObject();
            const auto t=p["type"].toString();
            if(action=="link")p["type"]=target;
            if(action=="detach"||action=="copy"){
                const auto newType=uuid();types[newType]=types.value(t);p["type"]=newType;
            }
            if(action=="mirror"||action=="copy"){
                id=uuid();p["name"]=p["name"].toString().left(103)+" · "+QString::number(parts.size()+1);
                if(action=="mirror")p=fs::arr::mirrored(p);
                else p["x"]=p.value("x").toDouble()+types[t].toObject()["length"].toDouble()+.05;
            }
            parts[id]=p;result.append(id);
        }
        a["parts"]=parts;a=fs::arr::syncReflections(a);
        QSet<QString> used;
        for(auto v:a["parts"].toObject())used.insert(v.toObject()["type"].toString());
        for(const auto& key:types.keys())if(!used.contains(key))types.remove(key);
        a["types"]=types;
        const auto first=result.takeFirst();extra=result;commit(a,first);
    }
    void reparent(std::optional<int> parent){
        if(!enabled||!layer())return;
        auto a=data();
        if(objectMode())return;
        auto parents=a.value("parents").toObject();
        if(parent)parents[key()]=*parent;else parents.remove(key());
        a["parents"]=parents;
        if(parent)folded.remove(QString::number(*parent));
        commit(a,partId);
    }
    void select(const QString& id,fs::EntityId parent){
        if(syncing||!snapshot)return;
        deselected=false;
        if(id!=partId&&!locating)clearance->clearMark();
        extra.clear();partId=id;
        if(selected!=parent){
            selecting=true;
            owner->setSelectedLayerId(parent);
            selecting=false;
        }
        refresh();
    }
    void refreshTree(){
        const auto a=data(),parents=a["parents"].toObject();
        const bool hierarchical=!parents.isEmpty();
        leftStack->setCurrentIndex(hierarchical?1:0);
        addLayer->setVisible(hierarchical);
        if(!hierarchical){treeSource=nullptr;tree->clear();itemByKey.clear();return;}
        if(treeSource==snapshot.get()){
            auto* current=itemByKey.value(partId.isEmpty()?(fs::arr::available(*snapshot,*layer())?key():QString("@%1").arg(selected)):partId);
            tree->setCurrentItem(current);
            if(current)tree->scrollToItem(current);
            return;
        }
        treeSource=snapshot.get();
        const int scroll=tree->verticalScrollBar()->value();
        tree->cancelDrag();tree->setUpdatesEnabled(false);tree->clear();itemByKey.clear();
        QHash<int,fs::EntityId> ids;
        auto make=[&](const QString& k,const QString& text,fs::EntityId ownerId,const QString& id,bool visible){
            auto* item=new QTreeWidgetItem;
            item->setText(0,text);item->setToolTip(0,text);
            item->setData(0,Qt::UserRole,k);item->setData(0,Qt::UserRole+1,QVariant::fromValue(ownerId));
            item->setData(0,Qt::UserRole+2,id);item->setData(0,Qt::UserRole+3,visible);
            item->setSizeHint(0,QSize(0,28));item->setFlags(item->flags()|Qt::ItemIsEditable);
            itemByKey[k]=item;return item;
        };
        QHash<int,int> occurrences;
        for(const auto& l:snapshot->layers)if(l.fileLayerNumber)++occurrences[*l.fileLayerNumber];
        auto layerKey=[&](const fs::Layer& l){return l.fileLayerNumber&&occurrences.value(*l.fileLayerNumber)==1?QString::number(*l.fileLayerNumber):QString("@%1").arg(l.id);};
        for(auto& l:snapshot->layers){
            if(l.fileLayerNumber)ids[*l.fileLayerNumber]=l.id;
            auto* item=make(layerKey(l),layerDisplayName(l),l.id,{},l.visible);
            QPixmap swatch(12,12);swatch.fill(QColor(l.color&255,(l.color>>8)&255,(l.color>>16)&255));
            item->setIcon(0,QIcon(swatch));
        }
        for(auto& l:snapshot->layers){
            const auto k=layerKey(l);auto* item=itemByKey[k];
            auto* up=parents.contains(k)?itemByKey.value(QString::number(parents[k].toInt())):nullptr;
            if(up)up->addChild(item);else tree->addTopLevelItem(item);
        }
        for(auto* item:itemByKey){
            const auto k=item->data(0,Qt::UserRole).toString();
            const auto id=item->data(0,Qt::UserRole+2).toString();
            const auto layerId=item->data(0,Qt::UserRole+1).toULongLong();
            const bool visible=item->data(0,Qt::UserRole+3).toBool();
            item->setExpanded(!folded.contains(k));
            auto* mirror=makeSymmetryButton();
            mirror->setObjectName("layer_symmetry");
            mirror->setAutoRaise(true);mirror->setIcon(studioIcon("Mirror"));mirror->setIconSize({17,17});
            mirror->setCheckable(true);mirror->setChecked(snapshot->layer(layerId)->symmetric);
            bindUiText(mirror,"toolTip","以船体中纵剖面为镜面补出另一舷");bindUiText(mirror,"accessibleName","对称");
            tree->setItemWidget(item,4,mirror);
            connect(mirror,&QToolButton::clicked,this,[this,layerId](bool on){symmetry(layerId,on);});
            auto* eye=makeLayerTreeEye();eye->setAutoRaise(true);eye->setCheckable(true);eye->setChecked(visible);eye->setFixedSize(23,23);eye->setIconSize(QSize(17,17));
            eye->setIcon(studioIcon(visible?"LayerVisible":"LayerHidden"));eye->setProperty("studio_sweep_toggle",true);
            auto* remove=new QToolButton;remove->setObjectName(id.isEmpty()?"tree_remove_layer":"equipment_delete");
            remove->setAutoRaise(true);remove->setIcon(studioIcon("DeleteOne"));remove->setIconSize(QSize(17,17));
            const auto label=id.isEmpty()?"删除空图层":"删除设备";
            bindUiText(remove,"toolTip",label);bindUiText(remove,"accessibleName",label);
            tree->setItemWidget(item,1,remove);
            connect(remove,&QToolButton::clicked,this,[this,id,layerId]{
                if(!id.isEmpty())removeDevice(id);
                else if(owner->onDeleteLayer&&owner->canDelete(layerId))owner->onDeleteLayer(layerId);
            });
            bindUiText(eye,"toolTip",id.isEmpty()?"显示图层":"显示设备");tree->setItemWidget(item,2,eye);
            connect(eye,&QToolButton::clicked,this,[this,id,layerId](bool show){
                if(id.isEmpty())visibility(layerId,show);
                else{
                    auto a=data(),parts=a["parts"].toObject(),p=parts[id].toObject();
                    p["visible"]=show;parts[id]=p;a["parts"]=parts;commit(a,partId);
                }
            });
        }
        auto* current=itemByKey.value(partId.isEmpty()?layerKey(*layer()):partId);
        tree->setCurrentItem(current);tree->verticalScrollBar()->setValue(scroll);
        if(current&&lastKey!=current->data(0,Qt::UserRole).toString()){
            lastKey=current->data(0,Qt::UserRole).toString();
            tree->scrollToItem(current);
        }
        tree->setUpdatesEnabled(true);
    }
    QString lastKey;
    bool selecting=false;
    const fs::ModelSnapshot* treeSource=nullptr;
public:
    void openDefinition(bool file){
        if(!snapshot||!enabled)return;
        // Preserve the viewport face selection until the service returns the new device.
        if(file){toObjects();refresh();}
        source->hide();source->setEnabled(true);source->toggle(file);
        definition->adjustSize();definition->open();
    }
    void clearPicked(){
        if(!snapshot)return;
        if(objectMode()){
            // Hiding the focused viewport can focus and implicitly select the first tree row.
            const QSignalBlocker hold(objects);
            if(objects->isVisible())objects->setFocus(Qt::MouseFocusReason);
            selection.clear();partId.clear();extra.clear();refresh();
            objects->clearSelection();
            return;
        }
        deselected=true;extra.clear();partId.clear();clearance->clearMark();
        flat->clearSelection();tree->clearSelection();rightStack->setEnabled(false);
        if(owner->onEquipmentSelected)owner->onEquipmentSelected({});
        if(owner->onSelectLayerGeometry)owner->onSelectLayerGeometry({});
        enable(enabled);
    }
    void showPicked(){
        if(!layer())return;
        deselected=false;rightStack->setEnabled(true);enable(enabled);
        if(!partId.isEmpty()){
            notifyPicked();
            return;
        }
        if(owner->onEquipmentSelected)owner->onEquipmentSelected({});
        QSet<fs::EntityId> ids{selected};
        if(layer()->fileLayerNumber)for(const auto& l:snapshot->layers)
            if(l.fileLayerNumber&&fs::arr::within(data()["parents"].toObject(),*l.fileLayerNumber,number()))ids.insert(l.id);
        if(owner->onSelectLayerGeometry)owner->onSelectLayerGeometry(ids);
    }
    bool canReparent(fs::EntityId target)const{
        if(!enabled||!layer()||!fs::arr::available(*snapshot,*layer())||target==selected)return false;
        const auto parents=data()["parents"].toObject();
        if(!target)return partId.isEmpty()&&parents.contains(key());
        const auto* destination=snapshot->layer(target);
        if(!destination||!fs::arr::available(*snapshot,*destination))return false;
        if(objectMode()||!partId.isEmpty())return false;
        const int parent=*destination->fileLayerNumber;
        return parents.value(key())!=parent&&!fs::arr::within(parents,parent,number());
    }
    void moveToLayer(fs::EntityId target){
        if(!canReparent(target))return;
        reparent(target?snapshot->layer(target)->fileLayerNumber:std::nullopt);
    }
    std::function<bool(const QJsonObject&)> submit;
    std::function<void(fs::EntityId,bool)> visibility,symmetry;
    std::function<void(fs::EntityId,const QString&)> rename;
    void setColorHandler(std::function<void()> handler){tree->editColor=std::move(handler);}
    ArrangementEditor(LayerPanel* panel,QSplitter* split,QListWidget* list,QScrollArea* original,QVBoxLayout* form,
                      QTableWidget* table,QLayout* material)
        :QObject(panel),owner(panel),readings(table){
        left=new QWidget;auto* col=new QVBoxLayout(left);col->setContentsMargins(0,0,4,0);
        split->addWidget(left);

        auto button=[this](QLayout* bar,const char* id,const char* label,auto click){
            auto* b=new ActionButton;b->setAutoDefault(false);b->setObjectName(id);
            if(label)bindUiText(b,"text",label);
            bar->addWidget(b);connect(b,&QPushButton::clicked,this,click);return b;
        };
        flat=list;
        connect(list,&QListWidget::itemClicked,this,[this](QListWidgetItem* row){
            if(row->data(Qt::UserRole).toULongLong())showPicked();
        });
        exportButton=new QToolButton(owner);exportButton->hide();exportButton->setObjectName("equipment_export");
        setStudioFormatButton(exportButton,"csv",uiText("导出布置清单"));
        exportButton->setToolTip({});
        connect(exportButton,&QToolButton::clicked,this,[this]{exportList();});
        drawingButton=new QToolButton(owner);drawingButton->hide();drawingButton->setObjectName("equipment_drawing");
        setStudioFormatButton(drawingButton,"pdf",uiText("设备布置图"));
        drawingButton->setToolTip({});
        connect(drawingButton,&QToolButton::clicked,this,[this]{
            if(!snapshot||snapshot->isCachedPreview()||data()["parts"].toObject().isEmpty())return;
            if(drawing&&drawing->isVisible()){drawing->raise();drawing->activateWindow();return;}
            drawing=openEquipmentDrawing(owner,snapshot);
        });
        definition=new QDialog(owner);
        definition->setWindowTitle(uiText("定义为设备"));
        definition->setWindowIcon(studioIcon("Equipment"));
        definition->setMinimumWidth(330);
        source=new EquipmentSource;
        (new QVBoxLayout(definition))->addWidget(source);
        connect(definition,&QDialog::finished,source,&QWidget::hide);
        library=new EquipmentLibrary;


        source->apply=[this](bool file){useGeometry(file);};

        leftStack=new QStackedWidget;col->addWidget(leftStack,1);leftStack->addWidget(list);
        tree=new ArrangementTree;leftStack->addWidget(tree);tree->setObjectName("layer_tree");
        tree->canMove=[this](fs::EntityId target){return canReparent(target);};
        tree->moveTo=[this](fs::EntityId target){moveToLayer(target);};
        tree->toggleDevice=[this](const QString& id){pickDevice(id,true);};
        tree->blankClick=[this]{clearPicked();};
        connect(tree,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem* row,int column){
            if(column==0&&row==tree->currentItem()){
                const auto id=row->data(0,Qt::UserRole+2).toString();
                if(id!=partId||!extra.isEmpty())select(id,row->data(0,Qt::UserRole+1).toULongLong());
                showPicked();
            }
        });
        tree->setColumnCount(5);tree->setHeaderHidden(true);tree->setIndentation(17);
        tree->header()->setStretchLastSection(false);tree->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        tree->setColumnHidden(3,true);
        tree->header()->moveSection(4,3);
        for(int column:{1,2,3,4}){
            tree->header()->setSectionResizeMode(column,QHeaderView::Fixed);tree->setColumnWidth(column,28);
        }
        tree->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tree,&QTreeWidget::customContextMenuRequested,this,[this](QPoint pos){
            auto* item=tree->itemAt(pos);
            if(!enabled||!item)return;
            const auto deviceId=item->data(0,Qt::UserRole+2).toString();
            if(!deviceId.isEmpty()){
                if(!picked().contains(deviceId))pickDevice(deviceId);
                QMenu menu(tree);equipmentMenu(menu);menu.exec(tree->viewport()->mapToGlobal(pos));return;
            }
            tree->setCurrentItem(item);
            auto* menu=new QMenu(tree);menu->setAttribute(Qt::WA_DeleteOnClose);
            const auto base=snapshot;const auto id=selected;
            if(canReparent(0)){
                auto* top=menu->addAction(uiText("移到顶层"));
                connect(top,&QAction::triggered,this,[this,base,id]{
                    if(base==snapshot&&id==selected&&partId.isEmpty())moveToLayer(0);
                });
            }
            auto* parent=item->parent()?item->parent():tree->invisibleRootItem();
            for(int direction:{-1,1}){
                auto* other=parent->child(parent->indexOfChild(item)+direction);
                if(!other||!other->data(0,Qt::UserRole+2).toString().isEmpty())continue;
                const auto target=other->data(0,Qt::UserRole+1).toULongLong();
                auto* action=menu->addAction(uiText(direction<0?"上移":"下移"));
                connect(action,&QAction::triggered,this,[this,base,id,target]{
                    if(enabled&&base==snapshot&&owner->onMoveLayer)for(int i=0;i<snapshot->layers.size();++i)
                        if(snapshot->layers[i].id==target){owner->onMoveLayer(id,i);return;}
                });
            }
            if(menu->isEmpty())menu->deleteLater();else menu->popup(tree->viewport()->mapToGlobal(pos));
        });
        tree->setExpandsOnDoubleClick(false);tree->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed);
        connect(tree,&QTreeWidget::itemCollapsed,this,[this](QTreeWidgetItem* i){if(!syncing)folded.insert(i->data(0,Qt::UserRole).toString());});
        connect(tree,&QTreeWidget::itemExpanded,this,[this](QTreeWidgetItem* i){if(!syncing)folded.remove(i->data(0,Qt::UserRole).toString());});
        connect(tree,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* i){
            if(!syncing&&i)select(i->data(0,Qt::UserRole+2).toString(),i->data(0,Qt::UserRole+1).toULongLong());
        });
        connect(tree,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem* i,int column){
            if(syncing||!enabled||column!=0)return;
            const QString text=i->text(0).trimmed();
            if(text.isEmpty()){QSignalBlocker block(tree);i->setText(0,i->toolTip(0));return;}
            const QString id=i->data(0,Qt::UserRole+2).toString();
            if(id.isEmpty())rename(i->data(0,Qt::UserRole+1).toULongLong(),text);
            else if(id==partId)modify("name",text.left(120),false);
        });
        addLayer=button(col,"tree_add_layer",nullptr,[this]{if(owner->onCreateLayer)owner->onCreateLayer();});
        bindUiText(addLayer,"accessibleName","新建图层");bindUiText(addLayer,"toolTip","新建图层");
        addLayer->setIcon(studioIcon("AddOne"));col->setAlignment(addLayer,Qt::AlignLeft);
        clearance=new EquipmentClearancePanel;
        clearance->attachPreview=[this](QDoubleSpinBox* field){
            field->installEventFilter(this);
            connect(field->findChild<QLineEdit*>(),&QLineEdit::textEdited,this,[this,field]{
                if(!previewingGap)return;
                bool valid=false;
                const auto shown=field->locale().toDouble(field->cleanText(),&valid);
                context->previewClearance(valid&&shown>=0&&shown<=field->maximum()?shown*field->property("mmPerUnit").toDouble():0);
            });
            connect(field,&QDoubleSpinBox::editingFinished,this,[this,field]{
                if(previewingGap)context->previewClearance(field->value()*field->property("mmPerUnit").toDouble());
            });
            connect(field,&QDoubleSpinBox::valueChanged,this,[this,field](double gap){
                if(previewingGap)context->previewClearance(gap*field->property("mmPerUnit").toDouble());
            });
            connect(field,&QObject::destroyed,this,[this]{if(previewingGap)resumeEditing();});
        };
        clearance->select=[this](const QString& id){mount->stop();editingSpace=previewingGap=false;inspecting=true;locating=true;pickDevice(id);locating=false;};
        clearance->mark=[this](const fs::mount::Probe& probe){
            if(owner->onMountProbe)owner->onMountProbe(probe);
            context->setMountProbe(probe);
            if(!probe.id.isEmpty()){seeSurroundings();frameScene();}
        };
        col->addWidget(clearance);
        rightStack=new QStackedWidget;rightStack->addWidget(original);
        auto* rightPane=new QWidget;
        auto* rightColumn=new QVBoxLayout(rightPane);rightColumn->setContentsMargins(0,0,0,0);
        rightColumn->addWidget(rightStack,1);
        split->addWidget(rightPane);
        split->setStretchFactor(0,0);split->setStretchFactor(1,1);split->setSizes({308,800});
        auto* scroll=new QScrollArea;scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);
        auto* devicePage=new DevicePage;
        auto* deviceRow=new QHBoxLayout(devicePage);deviceRow->setContentsMargins(0,0,0,0);
        scroll->setMinimumWidth(245);
        fieldsStack=new QStackedWidget;fieldsStack->addWidget(scroll);deviceRow->addWidget(fieldsStack,1);buildDeviceView(devicePage,deviceRow);
        rightStack->addWidget(devicePage);
        libraryDialog=new QDialog(owner,Qt::Dialog|Qt::WindowCloseButtonHint|Qt::WindowMaximizeButtonHint);
        libraryDialog->setObjectName("device_picker");libraryDialog->setWindowIcon(studioIcon("Equipment"));
        bindUiText(libraryDialog,"windowTitle","设备库");
        auto* picker=new QVBoxLayout(libraryDialog);picker->addWidget(library);library->show();
        libraryDialog->resize(QSize(820,680).boundedTo(owner->screen()->availableGeometry().size()*0.85));
        createObjectUi(col);
        
        clearance->overlay=[this](auto rows,double gap){context->results(std::move(rows),gap);};
        right=new QWidget;scroll->setWidget(right);
        auto* stack=new QVBoxLayout(right);stack->setContentsMargins(0,0,0,0);
        auto* detail=new QFormLayout;
        stack->addLayout(detail);stack->addStretch(1);
        detail->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        detail->setContentsMargins(8,0,5,5);detail->setVerticalSpacing(8);
        auto* infoTitle=new QLabel(uiText("对象信息"));
        auto bold=infoTitle->font();bold.setBold(true);infoTitle->setFont(bold);
        auto* saveRow=new QHBoxLayout;detail->addRow(saveRow);
        saveRow->addWidget(infoTitle);saveRow->addStretch();
        button(saveRow,"equipment_library_save","存入设备库",[this]{storeDevice();})->setIcon(studioIcon("Save"));
        auto parameterTable=[](const QString& id,int rows,int columns,bool header){
            auto* grid=new QTableWidget(rows,columns);grid->setObjectName(id);
            grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
            grid->setSelectionMode(QAbstractItemView::NoSelection);
            grid->setFocusPolicy(Qt::NoFocus);
            grid->verticalHeader()->hide();grid->horizontalHeader()->setVisible(header);
            grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            grid->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            return grid;
        };
        auto fitRows=[](QTableWidget* table,int rowHeight){
            auto* header=table->horizontalHeader();
            const int h=header->isHidden()?0:qMax(header->sizeHint().height(),table->fontMetrics().height()+9);
            if(h)header->setFixedHeight(h);
            table->verticalHeader()->setDefaultSectionSize(rowHeight);
            table->setFixedHeight(h+table->verticalHeader()->length()+2*table->frameWidth());
        };
        auto* metadata=parameterTable("device_metadata",2,1,false);
        metadata->verticalHeader()->show();
        metadata->setVerticalHeaderLabels({uiText("制造商"),uiText("型号")});
        metadata->verticalHeader()->setFixedWidth(metadata->verticalHeader()->sizeHint().width()+18);
        detail->addRow(metadata);
        auto field=[&](const QString& k,int row){
            auto* e=new QLineEdit;e->setObjectName("equipment_"+k);e->setMaxLength(120);
            e->setAccessibleName(metadata->verticalHeaderItem(row)->text());
            flatTextCell(e);metadata->setCellWidget(row,0,e);
            connect(e,&QLineEdit::editingFinished,this,[this,k,e]{
                if(!syncing&&e->isModified()){
                    auto s=e->text().trimmed();e->setModified(false);
                    modify(k,s,true);
                }
            });
            return e;
        };
        maker=field("maker",0);model=field("model",1);
        fitRows(metadata,qMax(34,maker->sizeHint().height()+4));
        mount->begin=[this]{
            editingSpace=inspecting=previewingGap=false;clearance->clearMark();seeSurroundings();
            updateScene();
        };
        context->gizmo.change=[this](int handle,double delta,bool finish){
            mount->adjust(handle,delta,finish);
        };
        context->reverseDirection=[this](bool on){mount->reverseDirection(on);};
        mount->showProbe=[this,canvas=QPointer<ObjectViewport>(context)](const fs::mount::Probe& probe){
            if(!canvas)return;
            context->mountIndicator(!probe.preview.isEmpty(),probe.origin,probe.destination,mount->targetNormal(),
                                    mount->handles(),mount->displayUnit());
            context->mountReverse(probe.id.isEmpty()?std::nullopt:mount->reverseAnchor(),mount->reversed());
            context->setMountProbe(probe);
            if(owner->onMountProbe)owner->onMountProbe(probe);
        };
        owner->acceptMountPick=[this](auto hit){mount->picked(hit);};
        mount->apply=[this](const QJsonObject& position){
            if(!enabled||syncing||part().isEmpty())return;
            auto a=data(),parts=a["parts"].toObject();
            parts[partId]=position;a["parts"]=parts;
            fs::arr::validate(a);
            commit(a,partId);
        };
        auto* serviceGrid=parameterTable("device_service",3,4,true);
        serviceGrid->setHorizontalHeaderLabels({uiText("局部轴"),uiText("负向 (−)"),QString(),uiText("正向 (+)")});
        auto* header=serviceGrid->horizontalHeader();
        header->setSectionResizeMode(0,QHeaderView::Fixed);
        header->setSectionResizeMode(2,QHeaderView::Fixed);
        header->resizeSection(0,header->fontMetrics().horizontalAdvance(uiText("局部轴"))+18);
        header->resizeSection(2,40);
        for(int i=0;i<3;++i){
            auto axis=QString("XYZ").mid(i,1);
            auto* label=new QTableWidgetItem(axis);label->setTextAlignment(Qt::AlignCenter);
            serviceGrid->setItem(i,0,label);
            auto* link=serviceLinks[i]=new QToolButton;
            link->setObjectName("service_link_"+axis.toLower());
            link->setIconSize({19,19});link->setCheckable(true);link->setAutoRaise(true);
            setStudioStyle(link,"QToolButton{background:transparent;border:1px solid transparent;border-radius:5px;margin:2px;}"
                                "QToolButton:hover{background:#ecf3ef;border-color:#739f90;}"
                                "QToolButton:checked{background:#d5e9df;border-color:#82b3a3;}");
            auto showState=[link,axis](bool on){
                const QString text=QString(uiText(on?"解除 %1 轴联动":"联动 %1 轴正负方向")).arg(axis);
                link->setAccessibleName(text);link->setIcon(serviceIcon(on));
            };
            showState(false);connect(link,&QToolButton::toggled,this,showState);
            serviceGrid->setCellWidget(i,2,link);
            connect(link,&QToolButton::clicked,this,[this,i](bool on){
                if(syncing||!enabled||partId.isEmpty())return;
                const auto type=part()["type"].toString();
                if(!on){linkedAxes[type]&=~(1<<i);return;}
                linkedAxes[type]|=1<<i;
                const auto values=serviceValues();
                const auto a=values.value(fs::clearance::sides[i*2]).toDouble();
                const auto b=values.value(fs::clearance::sides[i*2+1]).toDouble();
                if(a!=b)setServiceDistance(2*i,qMax(a,b),true);
            });
        }
        for(int i=0;i<6;++i){
            const auto axis=QString(i%2?"+":"−")+QString("XYZ").mid(i/2,1);
            auto* field=new QDoubleSpinBox;distances[i]=field;field->installEventFilter(this);
            field->setDecimals(3);field->setRange(0,1e7);field->setSingleStep(10);field->setKeyboardTracking(false);
            field->setButtonSymbols(QAbstractSpinBox::NoButtons);field->setAlignment(Qt::AlignRight);
            field->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            field->setProperty("studio_numeric_fixed_width",true);
            field->setObjectName(QString("service_")+fs::clearance::sides[i]);field->setAccessibleName(axis);
            StudioNumericPencil::installCell(field);
            serviceGrid->setCellWidget(i/2,i%2?3:1,field);
            // Mirror even incomplete edits (empty string, trailing decimal) without
            // interpreting the other spin box or creating a command per keystroke.
            connect(field->findChild<QLineEdit*>(),&QLineEdit::textEdited,this,[this,i](const QString& text){
                if(syncing||!enabled||partId.isEmpty()||!serviceLinks[i/2]->isChecked())return;
                auto* peer=distances[i^1]->findChild<QLineEdit*>();
                const QSignalBlocker block(peer);
                peer->setText(text);
            });
            connect(field,&QDoubleSpinBox::editingFinished,this,[this,i]{
                if(syncing||!serviceLinks[i/2]->isChecked())return;
                auto* peer=distances[i^1];
                const QSignalBlocker block(peer);
                peer->setValue(peer->value());
            });
            connect(field,&QDoubleSpinBox::valueChanged,this,[this,i](double shown){setServiceDistance(i,objectUnit.model(shown),true);});
        }
        fitRows(serviceGrid,qMax(32,distances[0]->sizeHint().height()+4));
        serviceTitle=new QLabel(uiText("检修空间"));
        auto* massTitle=new QLabel(uiText("对象重量和重心"));
        massTitle->setFont(bold);detail->addRow(massTitle);
        weightMode=new StudioOptionButtons;weightMode->setObjectName("device_weight_mode");
        addUiItems(weightMode,{"按材料密度计算","手动指定"});
        auto modePolicy=weightMode->sizePolicy();modePolicy.setVerticalPolicy(QSizePolicy::Fixed);
        weightMode->setSizePolicy(modePolicy);
        auto* choices=new QHBoxLayout;choices->addWidget(weightMode);choices->addStretch();
        detail->addRow(choices);
        auto* autoTable=parameterTable("device_density_results",1,2,true);
        autoTable->setHorizontalHeaderLabels({uiText("材料密度"),QString(uiText("重量"))+" (kg)"});
        densityRow=new QWidget;
        auto* densityLayout=new QVBoxLayout(densityRow);densityLayout->setContentsMargins(0,0,0,0);
        densityLayout->addWidget(autoTable);densityLayout->addStretch();
        density=new QDoubleSpinBox;density->setObjectName("equipment_density");
        density->setDecimals(3);density->setRange(0,1e6);density->setKeyboardTracking(false);
        density->setSuffix(" kg/m³");density->setAlignment(Qt::AlignRight);density->setButtonSymbols(QAbstractSpinBox::NoButtons);
        density->setProperty("studio_numeric_fixed_width",true);
        density->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        density->setAccessibleName(autoTable->horizontalHeaderItem(0)->text());
        StudioNumericPencil::installCell(density);
        autoTable->setCellWidget(0,0,density);
        calculatedMass=new QLabel;calculatedMass->setObjectName("equipment_calculated_mass");
        calculatedMass->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
        calculatedMass->setAlignment(Qt::AlignRight|Qt::AlignVCenter);calculatedMass->setMargin(6);
        auto ink=calculatedMass->palette();ink.setColor(QPalette::WindowText,Qt::black);calculatedMass->setPalette(ink);
        autoTable->setCellWidget(0,1,calculatedMass);
        fitRows(autoTable,density->sizeHint().height()+4);
        weightTable=new DeviceValueTable(1);weightTable->setObjectName("device_weight");
        setStudioHeaderGroups(weightTable,{});configureStudioResultTable(weightTable,true);weightTable->verticalHeader()->hide();
        weightTable->setHorizontalHeaderLabels({QString(uiText("重量"))+" (kg)","X","Y","Z"});
        weightTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        // All four fields resize together. A transient scrollbar during a resize
        // would cover the only row before the next measurement pass.
        weightTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        const QStringList massKeys{"kg","gx","gy","gz"};
        for(int col=0;col<4;++col){
            const auto k=massKeys[col];
            auto* b=new QDoubleSpinBox;
            b->setObjectName("equipment_"+k);b->setDecimals(3);b->setKeyboardTracking(false);
            b->setRange(col?-1e9:0,col?1e9:1e12);b->setSingleStep(col?10.:1.);
            b->setButtonSymbols(QAbstractSpinBox::NoButtons);b->setAlignment(Qt::AlignRight);
            b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            b->setProperty("studio_numeric_fixed_width",true);
            b->setAccessibleName(weightTable->horizontalHeaderItem(col)->text());
            StudioNumericPencil::installCell(b);
            auto* item=new QTableWidgetItem;item->setSizeHint(QSize(0,b->sizeHint().height()+2));
            weightTable->setItem(0,col,item);
            fields[k]=b;weightTable->setCellWidget(0,col,b);
            connect(b,&QDoubleSpinBox::valueChanged,this,[this,k](double value){
                if(!syncing&&weightMode->currentIndex()==1)modify(k,k=="kg"?value:objectUnit.model(value),true);
            });
        }
        weightTable->setFixedHeight(weightTable->fontMetrics().height()*3+40);
        refreshStudioDataTable(weightTable);
        massPages=new QStackedWidget;
        auto fitWeight=[this]{
            int h=weightTable->horizontalHeader()->height()+qMax(weightTable->rowHeight(0),fields["kg"]->sizeHint().height()+2)+4;
            if(weightTable->height()!=h)weightTable->setFixedHeight(h);
            if(massPages->height()!=h)massPages->setFixedHeight(h);
        };
        connect(weightTable->horizontalHeader(),&QHeaderView::geometriesChanged,this,fitWeight);
        fitWeight();
        massPages->addWidget(densityRow);massPages->addWidget(weightTable);
        densityLayout->setAlignment(Qt::AlignTop);
        connect(weightMode,&QComboBox::currentIndexChanged,massPages,&QStackedWidget::setCurrentIndex);
        massPages->setCurrentIndex(weightMode->currentIndex());
        detail->addRow(massPages);
        position=new DeviceValueTable(2);position->setObjectName("device_coordinates");
        configureStudioResultTable(position,true);position->verticalHeader()->hide();
        position->setEditTriggers(QAbstractItemView::NoEditTriggers);
        position->setHorizontalHeaderLabels({uiText("坐标"),"X","Y","Z"});
        for(int r=0;r<2;++r)for(int col=0;col<4;++col){
            auto* cell=new QTableWidgetItem;
            cell->setFlags(cell->flags()&~Qt::ItemIsEditable);
            if(col)cell->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
            else cell->setText(r?uiText("全船坐标系重心"):uiText("底面中心"));
            position->setItem(r,col,cell);
        }
        auto fitPosition=[this]{
            const auto h=position->horizontalHeader()->height()+position->verticalHeader()->length()+4;
            if(h>4&&position->height()!=h)position->setFixedHeight(h);
        };
        connect(position->horizontalHeader(),&QHeaderView::geometriesChanged,this,fitPosition);
        connect(position->verticalHeader(),&QHeaderView::geometriesChanged,this,fitPosition);
        fitPosition();
        detail->addRow(serviceTitle);
        serviceTitle->setFont(bold);
        detail->addRow(serviceGrid);
        detail->addRow(position);
        deviceFrame=new QLabel;
        deviceFrame->setObjectName("equipment_frame_x");
        deviceFrame->hide();
        detail->addRow(deviceFrame);
        connect(weightMode,&QComboBox::currentIndexChanged,this,[this](int index){
            if(syncing)return;
            if(index==1){modify("densityKgM3",QJsonValue::Null,true);return;}
            auto t=data()["types"].toObject().value(part()["type"].toString()).toObject();
            const double kg=t.value("kg").toDouble();
            if(!fs::arr::applyDensity(t,1)){
                warning->setText(uiText("无法计算有效体积或重量，请检查模型和密度。"));refresh();return;
            }
            modify("densityKgM3",kg/t.value("kg").toDouble(),true);
        });
        connect(density,&QDoubleSpinBox::valueChanged,this,[this](double value){
            if(!syncing&&weightMode->currentIndex()==0)modify("densityKgM3",value,true);
        });
        auto* title=new QLabel;bindUiText(title,"text","图层重量和重心");
        auto heading=title->font();heading.setBold(true);title->setFont(heading);
        form->addWidget(title);
        fixed=new StudioOptionButtons;fixed->setObjectName("layer_fixed_weight");
        addUiItems(fixed,{"按板厚和材料计算","手动指定"});
        bindUiRefresh(this,[this,autoTable,serviceGrid]{
            const auto suffix=QString(" (%1)").arg(objectUnit.symbol);
            serviceTitle->setText(uiText("检修空间")+suffix);
            serviceGrid->setHorizontalHeaderLabels({uiText("局部轴"),uiText("负向 (−)"),QString(),uiText("正向 (+)")});
            autoTable->setHorizontalHeaderLabels({uiText("材料密度"),QString(uiText("重量"))+" (kg)"});
            weightTable->setHorizontalHeaderLabels({QString(uiText("重量"))+" (kg)","X","Y","Z"});
            plateMass->setHorizontalHeaderLabels({uiText("重量 (kg)"),"X","Y","Z"});
            setStudioHeaderGroups(weightTable,{{uiText("局部重心")+suffix,1,{"X","Y","Z"}}});
            setStudioHeaderGroups(plateMass,{{uiText("全船坐标系重心")+suffix,1,{"X","Y","Z"}}});
            position->setHorizontalHeaderLabels({uiText("坐标")+suffix,"X","Y","Z"});
            position->item(0,0)->setText(uiText("底面中心"));
            position->item(1,0)->setText(uiText("全船坐标系重心"));
            if(snapshot)refresh();
        });
        auto weightPolicy=fixed->sizePolicy();weightPolicy.setVerticalPolicy(QSizePolicy::Fixed);
        fixed->setSizePolicy(weightPolicy);
        form->addWidget(fixed,0,Qt::AlignLeft|Qt::AlignTop);
        form->addLayout(material);
        form->addWidget(readings,0,Qt::AlignTop);
        readings->hide();
        connect(fixed,&QComboBox::currentIndexChanged,this,[this,material](int index){
            for(int i=0;i<material->count();++i)if(auto* field=material->itemAt(i)->widget())field->setVisible(index==0);
            readings->setVisible(index==1);
        });
        const QStringList keys{"fkg","fgx","fgy","fgz"};
        for(int i=0;i<keys.size();++i){
            auto* field=overrides[i]=new QDoubleSpinBox(readings->viewport());
            field->setObjectName("equipment_"+keys[i]);
            StudioNumericPencil::installCell(field);
            field->setDecimals(3);field->setKeyboardTracking(false);field->setButtonSymbols(QAbstractSpinBox::NoButtons);
            field->setRange(i?-1e6:0,i?1e6:1e12);field->setSingleStep(i?.01:1);
            field->setAlignment(Qt::AlignRight);field->setProperty("studio_numeric_fixed_width",true);
            field->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            fields[keys[i]]=field;
            field->hide();
            connect(field,&QDoubleSpinBox::valueChanged,this,[this]{if(!syncing&&fixed->currentIndex()==1)setFixed(true);});
        }
        // Keep ordinary cells intact for selection, copying and theme painting.
        // Only the manual mode overlays spin boxes on the four editable cells.
        const auto reposition=[this]{fitReadings();};
        for(auto* header:{readings->horizontalHeader(),readings->verticalHeader()}){
            connect(header,&QHeaderView::sectionResized,this,reposition);
            connect(header,&QHeaderView::geometriesChanged,this,reposition);
        }
        connect(readings->horizontalScrollBar(),&QScrollBar::valueChanged,this,reposition);
        connect(fixed,&QComboBox::currentIndexChanged,this,[this](int index){if(!syncing)setFixed(index==1);});

    }
    void fitReadings(){
        const int padding=2*readings->frameWidth()+2;
        const int width=readings->horizontalHeader()->length()+padding;
        const int header=qMax(readings->horizontalHeader()->height(),readings->fontMetrics().height()+12);
        const int row=qMax(readings->rowHeight(0),overrides.front()->sizeHint().height()+2);
        const int height=header+row+padding+(readings->width()<width-2?readings->horizontalScrollBar()->sizeHint().height():0);
        if(readings->maximumWidth()!=width)readings->setMaximumWidth(width);
        if(readings->maximumHeight()!=height)readings->setFixedHeight(height);
        for(int i=0;i<4;++i)overrides[i]->setGeometry(readings->visualItemRect(readings->item(0,i+1)));
    }
    void updateReadings(double area,double weight,fs::Vec3 center,const QString& unit,const QString& massUnit){
        const bool manual=fixed->currentIndex()==1;
        const auto length=manual?QStringLiteral("m"):unit;
        const auto mass=manual?QStringLiteral("kg"):massUnit;
        const auto title=[](const QString& label,const QString& unit){return label+" ("+unit+")";};
        readings->setHorizontalHeaderLabels({title(uiText("面积"),unit+"²"),title(uiText("重量"),mass),
            title(uiText("重心 X"),length),title(uiText("重心 Y"),length),title(uiText("重心 Z"),length)});
        const double metres=unit=="ft"?.3048:1.;
        const double kg=massUnit=="t"?1000.:1016.0469088;
        const double automatic[]{area,weight,center.x,center.y,center.z};
        for(int i=0;i<5;++i){
            double value=automatic[i];
            if(i){
                auto* editor=overrides[i-1];
                if(manual)value=editor->value();
                else{
                    const QSignalBlocker guard(editor);
                    editor->setValue(value*(i==1?kg:metres));
                }
                editor->setAccessibleName(readings->horizontalHeaderItem(i)->text());
            }
            const auto text=QString::number(value,'f',3);
            readings->item(0,i)->setText(text);
            readings->item(0,i)->setSizeHint(QSize(0,overrides.front()->sizeHint().height()+2));
            const auto metrics=overrides.front()->fontMetrics();
            readings->horizontalHeaderItem(i)->setSizeHint(QSize(qMax(metrics.horizontalAdvance("-000.000"),metrics.horizontalAdvance(text))+22,0));
        }
        setStudioHeaderGroups(readings,{{title(uiText("重心"),length),2,{"X","Y","Z"}}});
        fitReadings();
    }
    bool editTreeName(){
        if(!tree->isVisible()||!layer()||!partId.isEmpty()||!tree->currentItem())return false;
        tree->setFocus();tree->editItem(tree->currentItem(),0);return true;
    }
    void exportList();
    void equipmentMenu(QMenu& menu){
        const auto ids=picked();
        if(ids.isEmpty())return;
        const auto parts=data()["parts"].toObject();
        auto* before=menu.actions().value(0);
        auto entry=[&](const char* key,const char* label,bool available=true){
            const auto icon=QString(key)=="select_group"?"OpenFile":QString(key)=="copy"?"Copy":QString(key)=="mirror"?"Mirror":"Object";
            auto* act=new QAction(studioIcon(icon),uiText(label),&menu);
            act->setObjectName(QString("equipment_")+key);
            act->setEnabled(enabled&&available);
            menu.insertAction(before,act);
            connect(act,&QAction::triggered,this,[this,ids,op=QString(key)]{if(ids==picked())operate(op);});
        };
        bool linked=false,different=false;
        QSet<QString> types;
        for(const auto& id:ids)types.insert(parts.value(id).toObject()["type"].toString());
        different=types.size()>1;
        for(auto i=parts.begin();i!=parts.end();++i){
            const auto p=i.value().toObject();
            if(!p.contains("reflectionOf")&&!ids.contains(i.key())&&types.contains(p["type"].toString()))linked=true;
        }
        if(ids.size()==1&&catalog&&!catalog->rows.value(ids.first()).parent().isEmpty())
            entry("select_group","选中所在对象组");
        entry("related","选中关联",linked||types.size()<ids.size());
        entry("copy","复制");entry("mirror","镜像复制");
        if(ids.size()>1)entry("link","关联",different);
        else entry("detach","取消关联",linked);
        if(before)menu.insertSeparator(before);
    }
    void inheritPerspective(const HullView& view){preview->inheritObjectPerspective(view);}
    void deleteSelectedObjects(){
        if(!enabled||!objectMode()||!catalog||selection.isEmpty()||catalogSource!=snapshot)return;
        auto next=*catalog;
        QSet<QString> devices;
        for(const auto& id:selection){
            const auto row=next.rows.value(id);
            if(row.part())devices.insert(id);
            else if(row.plate())next.erase(id);
        }
        if(!devices.isEmpty())eraseDevices(next.a,devices);
        if(next.a!=catalog->a)submitObjects(next,{});
    }
    void pickDevice(const QString& id,bool append=false){
        if(append&&objectMode()&&selection.size()==1&&selection.first()==id)return;
        if(!id.isEmpty()&&catalog&&catalog->rows.contains(id)&&(append||!catalog->rows.value(id).part())){
            toObjects();
            if(!append)selection.clear();
            if(!selection.removeOne(id))selection.append(id);
            partId.clear();extra.clear();refresh();
            if(auto* item=nodes.value(id))objects->scrollToItem(item);
            return;
        }
        const auto original=data()["parts"].toObject()[id].toObject()["reflectionOf"].toString();
        if(!original.isEmpty()&&original!=id){
            const auto p=data()["parts"].toObject()[original].toObject();
            if(!p.isEmpty()&&!p.contains("reflectionOf"))pickDevice(original,append);
            return;
        }
        if(append){
            auto ids=picked();if(!ids.removeOne(id))ids.append(id);
            pickGroup(ids);return;
        }
        const auto p=data()["parts"].toObject()[id].toObject();
        if(id.isEmpty()){clearPicked();return;}
        if(p.isEmpty())return;
        toObjects();selection={id};partId=id;extra.clear();refresh();
        if(auto* item=nodes.value(id))objects->scrollToItem(item);
    }
    void sync(std::shared_ptr<const fs::ModelSnapshot> m,fs::EntityId id){
        if(drawing&&(!m||!snapshot||m->revision!=snapshot->revision||m->documentId!=snapshot->documentId||
            m->arrangement!=snapshot->arrangement||m->triangles.constData()!=snapshot->triangles.constData()))drawing->close();
        if(m)syncObjectUnits(m->units);
        clearance->sync(m);
        clearance->setVisible(objectMode()&&m&&!m->arrangement["parts"].toObject().isEmpty());
        if(!m||document!=m->documentId){
            editingSpace=inspecting=previewingGap=false;
            for(auto i=fields.begin();i!=fields.end();++i)if(i.key().startsWith("angle")||i.key().startsWith("delta"))i.value()->setValue(0);
            linkedAxes.clear();selection.clear();collapsed.clear();catalogSource.reset();displayOptions={};
            if(job)job->stop=true;
            poll.stop();job.reset();
            pendingDevice.clear();definition->reject();source->hide();showDeviceLibrary(false);expanded->close();deselected=false;
            if(m)try{library->reload();}catch(const std::exception& e){warning->setText(uiText(QString::fromUtf8(e.what())));}
            mount->sync({},{},{},0);
            extra.clear();partId.clear();folded.clear();lastKey.clear();document=m?m->documentId:QString();}
        if(selected!=id&&!selecting&&!objectMode()){extra.clear();partId.clear();deselected=false;}
        if(snapshot!=m)treeSource=nullptr;
        snapshot=m;selected=id;
        if(m&&catalogSource!=m&&(displayOptions.scene||m->arrangement.contains("general")))prepareObjects();
        if(m&&!pendingDevice.isEmpty()&&m->arrangement["parts"].toObject().contains(pendingDevice)){
            const auto next=pendingDevice;pendingDevice.clear();pickDevice(next);return;
        }
        if(!selecting)refresh();
    }
    void enable(bool on){
        enabled=on;
        const bool ok=on&&layer()&&fs::arr::available(*snapshot,*layer());
        drawingButton->setEnabled(on&&snapshot&&!snapshot->isCachedPreview()&&!snapshot->arrangement["parts"].toObject().isEmpty());
        clearance->setEnabled(on);
        rightStack->setEnabled(!deselected);
        preview->setEditingEnabled(on);
        if(!pointPopup->isHidden())pointPopup->setEditingEnabled(on&&!partId.isEmpty(),true,true);
        context->setEditingEnabled(on);context->editing=on;
        library->setEnabled(on);
        library->setTarget(on&&bool(snapshot));
        objects->setEnabled(on);info->setEnabled(on);
        source->setEnabled(on);
        exportButton->setEnabled(on);
        deviceTools->setEnabled(on);right->setEnabled(on);fixed->setEnabled(ok);
        addLayer->setEnabled(on);tree->setEnabled(on);
        if(!on)tree->cancelDrag();
        if(tree->isVisibleTo(left))for(auto* item:itemByKey){
            auto* remove=tree->itemWidget(item,1);
            if(!remove)continue;
            const auto id=item->data(0,Qt::UserRole+2).toString();
            const auto layerId=item->data(0,Qt::UserRole+1).toULongLong();
            remove->setEnabled(on&&(!id.isEmpty()||(owner->onDeleteLayer&&owner->canDelete(layerId))));
        }
    }
    void refresh(){
        if(syncing)return;
        syncing=true;
        if(!layer()&&snapshot&&selected&&leftStack->currentIndex()==1){syncing=false;return;}
        addLayer->hide();
        if(!snapshot||(!layer()&&!objectMode())){
            leftStack->setCurrentIndex(0);rightStack->setCurrentIndex(0);syncing=false;return;
        }
        refreshMode();
        const auto a=data(),p=part();
        if(p.isEmpty()||!objectMode())partId.clear();
        bool device=!partId.isEmpty();
        if(!objectMode())rightStack->setCurrentIndex(0);

        const auto w=layer()&&layer()->fileLayerNumber?a["weights"].toObject()[key()].toObject():QJsonObject{};
        fixed->setCurrentIndex(w.isEmpty()?0:1);
        if(!objectMode())refreshTree();
        const auto t=a["types"].toObject()[p["type"].toString()].toObject();
        deviceTools->setVisible(objectMode()&&selection.size()==1&&device);
        const bool automatic=device&&t.contains("densityKgM3");
        weightMode->setCurrentIndex(automatic?0:1);
        massPages->setCurrentIndex(automatic?0:1);
        density->setValue(t.value("densityKgM3").toDouble());
        calculatedMass->setText(QString::number(t.value("kg").toDouble(),'f',3));
        for(int col=0;col<4;++col){
            const auto key=QStringList{"kg","gx","gy","gz"}.at(col);
            fields[key]->setReadOnly(automatic);
            const double shown=t.value(key).toDouble()*(col?objectUnit.scale:1.);
            fields[key]->setValue(shown);
            weightTable->item(0,col)->setText(QString::number(shown,'f',3));
        }

        for(auto i=fields.begin();i!=fields.end();++i){
            if(!i.key().startsWith("f"))continue;
            i.value()->setVisible(!w.isEmpty());
            if(!w.isEmpty()){
                i.value()->setValue(w[i.key().mid(1)].toDouble());
                i.value()->setProperty("loadedValue",i.value()->value());
            }
        }

        if(!device)mount->sync({},{},{},0);
        if(device){
            model->setText(t["model"].toString());maker->setText(t["maker"].toString());
            const auto space=t["service"].toObject();
            syncServiceLinks(p["type"].toString(),space);
            for(int i=0;i<6;++i)distances[i]->setValue(objectUnit.display(space[fs::clearance::sides[i]].toDouble()));
            mount->sync(partId,p,t["mount"].toObject(),snapshot->revision);
            objectFrames=fs::ga::frameList(a.value("general").toObject());
            showDeviceCoordinates(a,p);
            refreshStudioDataTable(position);
        }
        if(deselected){flat->clearSelection();tree->clearSelection();}
        updateDeviceView();
        enable(enabled);
        notifyPicked();
        syncing=false;
    }
};

inline void ArrangementEditor::exportList(){
    const auto m=snapshot;
    if(!m)return;
    const auto path=studioSaveFile(owner,uiText("导出布置清单"),"equipment.csv","CSV (*.csv)");
    if(path.isEmpty())return;
    const auto error=saveArrangementList(m.get(),path);
    warning->setText(error.isEmpty()?uiText("布置清单已导出。"):error);
}
