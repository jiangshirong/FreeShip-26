#include "studio_ui.h"
#include "studio_theme.h"
#include "studio_help_hint.h"
#include "studio_table.h"
#include "studio_flow_layout.h"
#include <QTableWidget>
#include "app/ui_language.h"
#include "layer_panel.h"
#include "hull_boundaries.h"
class QToolButton;
static QToolButton* makeLayerTreeEye();
static QToolButton* makeSymmetryButton();
#include "arrangement_editor.h"
#include "studio_numeric_pencil.h"
#include <QCheckBox>
#include "layer_color_editor.h"
#include <QDialog>
#include <QDoubleSpinBox>
#include <QDynamicPropertyChangeEvent>
#include <QFormLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QKeyEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QStyleOptionToolButton>
#include <QTimer>
#include <QToolButton>
#include <QSpinBox>
#include <QSplitter>
#include <QJsonArray>
#include <QSet>
#include <QSlider>
#include <QSignalBlocker>
#include <cmath>
#include <limits>

QDialog* createLayerPropertiesDialog(QWidget* parent,LayerPanel*& panel){
    auto* dialog=new QDialog(parent);
    setStudioWindowIcon(dialog,"Layers");
    dialog->setWindowTitle(uiText("图层","collection"));
    bindUiRefresh(dialog,[dialog]{
        dialog->setWindowTitle(dialog->property("objectPage").toBool()?uiText("对象"):uiText("图层","collection"));
    });
    const auto available=dialog->screen()->availableGeometry().size();
    const auto bounds=(available-QSize(32,64)).expandedTo(QSize(1,1));
    dialog->setMinimumSize(QSize(650,480).boundedTo(bounds));
    dialog->resize(QSize(810,510).boundedTo(bounds));
    auto* layout=new QVBoxLayout(dialog);
    layout->setContentsMargins(0,0,0,0);
    panel=new LayerPanel(dialog);
    layout->addWidget(panel,1);
    return dialog;
}

QString layerDisplayName(const fs::Layer& layer){
    return layer.defaultNameNumber?uiText(QStringLiteral("图层"))+QLatin1Char(' ')+QString::number(*layer.defaultNameNumber):layer.name;
}

namespace {
constexpr int LayerButtonWidth=28;
constexpr int LayerColorRole=Qt::UserRole+1;
class LayerVisibilityButton final : public QToolButton {
public:
    LayerVisibilityButton(){setFocusPolicy(Qt::TabFocus);setAttribute(Qt::WA_Hover);}
protected:
    void paintEvent(QPaintEvent*)override{
        // The eye alone carries the state. Native and stylesheet button panels
        // would paint a checked or disabled rectangle over the list row.
        QStyleOptionToolButton option;initStyleOption(&option);
        const auto mode=!isEnabled()?QIcon::Disabled:isDown()?QIcon::Selected:underMouse()?QIcon::Active:QIcon::Normal;
        QPainter painter(this);
        icon().paint(&painter,QStyle::alignedRect(layoutDirection(),Qt::AlignCenter,iconSize(),rect()),
                     Qt::AlignCenter,mode,isChecked()?QIcon::On:QIcon::Off);
        if(isEnabled()&&hasFocus()&&option.state.testFlag(QStyle::State_KeyboardFocusChange)){
            painter.setPen(QColor("#315f56"));
            painter.drawLine(rect().center().x()-5,height()-3,rect().center().x()+5,height()-3);
        }
    }
};
// Keep the axis visible in both states. A filled second half indicates symmetry.
class SymmetryButton final:public QToolButton {
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        p.translate(QRectF(rect()).center());
        const auto ink=studioColor(isEnabled()?0x2c6259:0x8c9b96);
        p.setPen(QPen(ink,1.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.drawLine(QPointF(0,-8),QPointF(0,8));
        QPolygonF half{{-2.5,-5.5},{-8,5.5},{-2.5,5.5}};
        p.setBrush(ink);p.drawPolygon(half);
        p.scale(-1,1);
        if(!isChecked()){p.setBrush(Qt::NoBrush);p.setOpacity(underMouse()?.9:.36);}
        p.drawPolygon(half);
        if(hasFocus()||underMouse()){p.setOpacity(1);p.drawLine(-6,9,6,9);}
    }
};

class LayerNameEdit final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;
    std::function<void()> cancel, submit;
protected:
    void keyPressEvent(QKeyEvent* event) override {
        if(event->key()==Qt::Key_Escape){event->accept();cancel();return;}
        if(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter){event->accept();submit();return;}
        QLineEdit::keyPressEvent(event);
    }
    void focusOutEvent(QFocusEvent* event)override{
        QLineEdit::focusOutEvent(event);
        if(event->reason()==Qt::MouseFocusReason||event->reason()==Qt::TabFocusReason||event->reason()==Qt::BacktabFocusReason)cancel();
    }
};
class LayerRowDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    static QRect nameRect(const QRect& rect){return rect.adjusted(24,0,-4*LayerButtonWidth,0);}
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
        if(!index.data(Qt::UserRole).toULongLong())return;
        auto content=option;
        initStyleOption(&content,index);
        const auto* style=option.widget?option.widget->style():QApplication::style();
        const auto label=nameRect(option.rect);
        const auto text=content.fontMetrics.elidedText(content.text,Qt::ElideRight,qMax(0,label.width()));
        content.text.clear();content.icon=QIcon();
        content.state&=~QStyle::State_Editing;
        style->drawControl(QStyle::CE_ItemViewItem,&content,painter,option.widget);
        painter->save();painter->setFont(content.font);
        painter->fillRect(QRect(option.rect.left()+4,option.rect.center().y()-6,14,14),index.data(LayerColorRole).value<QColor>());
        const auto group=content.state.testFlag(QStyle::State_Enabled)?QPalette::Active:QPalette::Disabled;
        painter->setPen(content.palette.color(group,QPalette::Text));
        painter->drawText(label,Qt::AlignVCenter|Qt::AlignLeft,text);
        painter->restore();
    }
};

class LayerList final : public QListWidget {
public:
    explicit LayerList(QWidget* parent=nullptr):QListWidget(parent),delegate_(new LayerRowDelegate(this)){
        setItemDelegate(delegate_);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll_.setInterval(30);
        connect(&scroll_,&QTimer::timeout,this,[this]{
            auto* bar=verticalScrollBar();
            constexpr int margin=24;
            const int y=pointer_.y();
            if(y<margin)bar->setValue(bar->value()-10);
            else if(y>=viewport()->height()-margin)bar->setValue(bar->value()+10);
            viewport()->update();
        });
    }
    std::function<void()> blankClick;
    std::function<bool()> canReorder;
    std::function<bool(fs::EntityId)> canNest;
    std::function<void(fs::EntityId)> nest;
    std::function<void(fs::EntityId,int)> onReorder;
    std::function<void()> editColor;
    std::function<void(fs::EntityId,const QString&)> onRename;
    std::function<void()> onNameEditingFinished;
    void editName(QListWidgetItem* item){
        stopNameEditing();
        editingId_=item->data(Qt::UserRole).toULongLong();
        scrollToItem(item);
        name_=new LayerNameEdit(viewport());
        name_->setObjectName("layer_inline_name");
        name_->setMaxLength(std::numeric_limits<int>::max());
        bindUiText(name_,"accessibleName","名称");
        originalName_=item->text();name_->setText(originalName_);
        name_->cancel=[this]{stopNameEditing(name_&&name_->hasFocus());};
        name_->submit=[this]{
            if(!name_)return;
            const auto text=name_->text();
            if(text==originalName_){stopNameEditing(true);return;}
            if(onRename)onRename(editingId_,text);
        };
        positionName();name_->show();name_->setFocus(Qt::OtherFocusReason);name_->selectAll();
    }
    void refreshName(){
        if(!name_||!currentItem()||currentItem()->data(Qt::UserRole).toULongLong()!=editingId_)return;
        const bool unchanged=name_->text()==originalName_;
        originalName_=currentItem()->text();
        if(unchanged&&name_->text()!=originalName_){name_->setText(originalName_);name_->selectAll();}
    }
    void stopNameEditing(bool refocus=false){
        if(!name_)return;
        auto* editor=name_;name_=nullptr;editingId_=0;editor->hide();editor->setObjectName(QString());editor->deleteLater();
        if(refocus)setFocus(Qt::OtherFocusReason);
        if(onNameEditingFinished)onNameEditingFinished();
    }
    void stopReorder(){
        scroll_.stop();source_=0;
        if(dragging_){dragging_=false;viewport()->unsetCursor();viewport()->update();}
    }
protected:
    void resizeEvent(QResizeEvent* e)override{
        QListWidget::resizeEvent(e);
        // Keep the row widgets inside the viewport on the first frame of a splitter resize.
        if(e->size().width()!=e->oldSize().width()&&count())doItemsLayout();
        positionName();
    }
    void scrollContentsBy(int dx,int dy)override{QListWidget::scrollContentsBy(dx,dy);positionName();}
    void mousePressEvent(QMouseEvent* e)override{
        const auto point=e->position().toPoint();
        stopReorder();
        if(e->button()==Qt::LeftButton){
            auto* rowItem=itemAt(point);
            source_=rowItem?rowItem->data(Qt::UserRole).toULongLong():0;
            blankPress_=!source_;
            if(blankPress_){start_=point;e->accept();return;}
            sourceRow_=row(rowItem);start_=point;
        }
        QListWidget::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        if(blankPress_){
            if(e->buttons().testFlag(Qt::LeftButton)){e->accept();return;}
            blankPress_=false;
        }
        if(source_&&e->buttons().testFlag(Qt::LeftButton)){
            pointer_=e->position().toPoint();
            if(!dragging_&&(pointer_-start_).manhattanLength()>=QApplication::startDragDistance()){
                dragging_=true;viewport()->setCursor(Qt::ClosedHandCursor);scroll_.start();
            }
            if(dragging_){viewport()->update();e->accept();return;}
        }
        QListWidget::mouseMoveEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(blankPress_&&e->button()==Qt::LeftButton){
            blankPress_=false;
            if(blankClick&&(e->position().toPoint()-start_).manhattanLength()<QApplication::startDragDistance())blankClick();
            e->accept();return;
        }
        const auto id=source_;const bool dragging=dragging_;
        const auto parent=dragging?nestTarget(e->position().toPoint()):0;
        const int slot=dragging?insertionSlot(e->position().toPoint()):-1;
        const int destination=slot>sourceRow_?slot-1:slot;
        const bool changed=destination>=0&&destination!=sourceRow_;
        stopReorder();
        if(dragging&&e->button()==Qt::LeftButton){
            // Reset the view's press state without treating the drop row as a click.
            QMouseEvent outside(QEvent::MouseButtonRelease,QPointF(-1,-1),e->globalPosition(),e->button(),e->buttons(),e->modifiers());
            QListWidget::mouseReleaseEvent(&outside);
            if(parent&&nest)nest(parent);
            else if(changed&&onReorder&&canReorder())onReorder(id,destination);
            e->accept();return;
        }
        const bool color=id&&e->button()==Qt::LeftButton&&start_.x()<21&&e->position().x()<21
            &&itemAt(e->position().toPoint())==currentItem();
        QListWidget::mouseReleaseEvent(e);
        if(color&&editColor)editColor();
    }
    void mouseDoubleClickEvent(QMouseEvent* e)override{
        const auto* item=itemAt(e->position().toPoint());
        if(e->button()==Qt::LeftButton&&(!item||!item->data(Qt::UserRole).toULongLong())){
            mousePressEvent(e);
            return;
        }
        QListWidget::mouseDoubleClickEvent(e);
    }
    void paintEvent(QPaintEvent* e)override{
        QListWidget::paintEvent(e);
        if(!dragging_)return;
        if(nestTarget(pointer_)){
            const auto box=visualItemRect(itemAt(pointer_)).adjusted(1,1,-4*LayerButtonWidth,-1);
            QPainter painter(viewport());
            const auto ink=palette().color(QPalette::Highlight);
            auto tint=ink;tint.setAlpha(40);
            painter.fillRect(box,tint);painter.setPen(QPen(ink,2));painter.drawRect(box);
            return;
        }
        if(!canReorder())return;
        const int slot=insertionSlot(pointer_);
        if(slot<0||slot==sourceRow_||slot==sourceRow_+1)return;
        QPainter painter(viewport());painter.setPen(QPen(palette().color(QPalette::Highlight),2));
        const int y=qMax(1,visualItemRect(item(slot)).top());
        painter.drawLine(1,y,viewport()->width()-2,y);
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(e->key()==Qt::Key_Escape&&source_){stopReorder();e->accept();return;}
        QListWidget::keyPressEvent(e);
    }
private:
    fs::EntityId nestTarget(QPoint point)const{
        const auto* target=itemAt(point);
        if(!target||!source_||!canNest||currentItem()!=item(sourceRow_))return 0;
        const auto rect=visualItemRect(target);
        const auto inset=rect.height()/4;
        if(!rect.adjusted(0,inset,-4*LayerButtonWidth,-inset).contains(point))return 0;
        const auto id=target->data(Qt::UserRole).toULongLong();
        return id&&id!=source_&&canNest(id)?id:0;
    }
    int insertionSlot(const QPoint& point)const{
        if(count()<2||!viewport()->rect().contains(point))return -1;
        if(auto* hit=itemAt(point)){
            const auto index=row(hit);
            if(index==count()-1)return index; // The add button is always the final row.
            const auto rect=visualItemRect(hit);
            const int inset=rect.height()/4;
            if(point.x()>rect.right()-4*LayerButtonWidth||rect.adjusted(0,inset,0,-inset).contains(point))return -1;
            return index+(point.y()>rect.center().y()?1:0);
        }
        return count()-1;
    }
    void positionName(){
        if(name_&&currentItem()&&currentItem()->data(Qt::UserRole).toULongLong()==editingId_)
            name_->setGeometry(LayerRowDelegate::nameRect(visualItemRect(currentItem())));
    }
    LayerRowDelegate* delegate_;
    LayerNameEdit* name_=nullptr;
    fs::EntityId editingId_=0;
    QString originalName_;
    QTimer scroll_;
    fs::EntityId source_=0;
    int sourceRow_=0;
    bool dragging_=false;
    bool blankPress_=false;
    QPoint start_,pointer_;
};

QColor displayColor(quint32 color) { return QColor(color & 255, (color >> 8) & 255, (color >> 16) & 255); }
quint32 storedColor(QColor color) { return quint32(color.red()) | quint32(color.green()) << 8 | quint32(color.blue()) << 16; }
class NumberEditor final : public QDoubleSpinBox {
protected:
    QString textFromValue(double value) const override {
        return locale().toString(value,'f',3);
    }
    double valueFromText(const QString& text) const override {
        // interpretText() also runs when changing layers. Never commit the
        // rounded presentation of an untouched FBM value.
        if(text==prefix()+textFromValue(value())+suffix())return value();
        return QDoubleSpinBox::valueFromText(text);
    }
};
using ColorEditor=layer_color::Editor;
QJsonObject layerValues(const fs::Layer& layer) {
    return {{"color", double(layer.color)},
        {"symmetric", layer.symmetric}, {"developable", layer.developable},
        {"use_in_hydrostatics", layer.useInHydrostatics}, {"use_for_intersections", layer.useForIntersections},
        {"show_in_linesplan", layer.showInLinesplan}, {"thickness", layer.thickness}, {"material_density", layer.materialDensity},{"alpha_blend",layer.alphaBlend}};
}
}

struct LayerPanel::State {
    std::shared_ptr<const fs::ModelSnapshot> snapshot;
    enum Kind { Insert, Remove, Replace, Arrangement };
    struct Change {
        fs::Layer layer; int index; Kind kind; fs::Layer previous{}; QJsonObject layout{},priorLayout{};
        Change inverse()const{
            if(kind==Arrangement)return Change{{},-1,Arrangement,{},priorLayout,layout};
            return kind==Replace?Change{previous,index,Replace,layer}:Change{layer,index,kind==Insert?Remove:Insert};}
    };
    int committedHigh=0, projectedHigh=0, projectedNumber=-1;
    QVector<fs::Layer> rows;
    QVector<Change> before,after,expected;
    bool listAllowed=false;
    const fs::Layer* layer(fs::EntityId id)const{for(const auto& l:rows)if(l.id==id)return &l;return nullptr;}
    // The legacy list shows edits immediately. Give the equipment controls the
    // same projected rows and the last submitted arrangement, even on big hulls.
    std::shared_ptr<const fs::ModelSnapshot> display()const{
        if(!snapshot||expected.isEmpty())return snapshot;
        auto out=std::make_shared<fs::ModelSnapshot>(*snapshot);
        out->layers=rows;
        for(auto i=expected.crbegin();i!=expected.crend();++i)if(i->kind==Arrangement){
            out->arrangement=i->layout;break;
        }
        return out;
    }
    void projectRow(const Change& change){
        if(change.kind==Remove)rows.removeAt(change.index);
        else if(change.kind==Insert)rows.insert(change.index,change.layer);
        else if(change.kind==Replace)rows[change.index]=change.layer;
        expected.append(change);
    }
    void record(const Change& op){
        // Keep a run of trash actions scoped to those deletions, as in the section editor.
        if(op.kind==Remove&&!before.isEmpty()&&before.last().kind!=Remove)before.clear();
        before.append(op);after.clear();projectRow(op);
    }
    QHash<QString, QWidget*> editors;
    QHash<QString, NumberEditor*> numbers;
    ArrangementEditor* arrangement=nullptr;
    LayerList* list = nullptr;
    QToolButton* add=nullptr;
    QHash<fs::EntityId,QToolButton*> remove, visibility, symmetry;
    QSet<fs::EntityId> occupied;
    QJsonArray boundaryLayers;
    fs::EntityId focusName=0;
    QSpinBox* transparency=nullptr;
    QCheckBox* controlNet=nullptr;
    QSet<fs::EntityId> hiddenControl;
    QTableWidget* measurements=nullptr;
    QHash<fs::EntityId,QPair<double,fs::Vec3>> measurementsByLayer;
    QWidget* properties = nullptr;
    ColorEditor* color = nullptr;

    StudioMessage *error = nullptr, *empty = nullptr;
    fs::EntityId selected = 0;
    bool loading = true, editingEnabled = true;
};

LayerPanel::LayerPanel(QWidget* parent) : QWidget(parent), state_(std::make_unique<State>()) {
    auto& s = *state_;
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    s.empty = new StudioMessage(StudioMessageRole::Explanation,uiText("未打开船模"));
    s.empty->setObjectName("LayerNoDocument");
    s.empty->setWordWrap(true); layout->addWidget(s.empty);
    s.list = new LayerList;
    s.list->canReorder=[this]{return state_->editingEnabled;};
    s.list->onReorder=[this](fs::EntityId id,int index){if(state_->editingEnabled&&onMoveLayer)onMoveLayer(id,index);};
    s.list->setObjectName("layer_list");s.list->setMinimumWidth(180);
    auto* split=new QSplitter;split->setChildrenCollapsible(false);layout->addWidget(split,1);
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame); scroll->setWidgetResizable(true);
    s.properties = new QWidget;
    auto* form = new QVBoxLayout(s.properties);
    form->setContentsMargins(8, 0, 4, 4);form->setSpacing(10);
    auto section=[form](const char* caption){
        auto* title=new QLabel;
        bindUiText(title,"text",caption);
        auto font=title->font();font.setBold(true);title->setFont(font);
        form->addWidget(title);
    };
    section("图层属性");
    scroll->setWidget(s.properties);
    auto bind = [&s](const QString& field, QWidget* editor) {
        editor->setProperty("modelField", field); editor->setObjectName("layer_" + field); s.editors.insert(field, editor);
    };
    s.color=new ColorEditor(this);bind("color",s.color);
    setStudioWindowIcon(s.color,"PickColor");
    bindUiText(s.color,"windowTitle","选择图层颜色");
    s.transparency=s.color->alpha;bind("alpha_blend",s.transparency);
    s.color->apply=[this](QColor c){
        auto& s=*state_;
        const auto* layer=s.layer(s.selected);
        if(s.loading||!layer)return;
        QJsonObject changes;
        if(layer->color!=storedColor(c))changes["color"]=double(storedColor(c));
        if(layer->alphaBlend!=c.alpha())changes["alpha_blend"]=c.alpha();
        if(!changes.empty()&&!previewValue(s.selected,changes))loadSelected();
    };
    auto* switches=new StudioFlowLayout;switches->setSpacing(12);form->addLayout(switches);
    auto addCheck = [&](const QString& field, const QString& text, const QString& tip) {
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        auto* box = new QCheckBox(row);
        bind(field, box);
        bindUiText(box, "text", text);
        bindUiText(box, "accessibleDescription", tip);
        auto* hint = new StudioHelpHint(row, 22);
        hint->setObjectName("layer_" + field + "_help");
        hint->setFocusPolicy(Qt::NoFocus);
        bindUiText(hint, "accessibleName", text);
        bindUiText(hint, "toolTip", tip);
        layout->addWidget(box);
        layout->addWidget(hint);
        switches->addWidget(row);
        connect(box, &QCheckBox::toggled, this, [this,field](bool checked) { submitProperty(field,checked); });
        return box;
    };

    addCheck("use_for_intersections", "参与剖切", "参与生成横剖线、纵剖线、水线和斜剖线");
    addCheck("hull_boundary", "作为船壳", "将此图层的曲面作为船体外壳，用于裁切平台、舱壁及确定舱室边界。")->setObjectName("layer_hull_boundary");
    s.controlNet=new QCheckBox;bindUiText(s.controlNet,"text","控制网格");
    bindUiText(s.controlNet,"toolTip","显示此图层的控制网格");
    bind("control_net_visible",s.controlNet);switches->addWidget(s.controlNet);
    connect(s.controlNet,&QCheckBox::toggled,this,[this](bool show){auto& s=*state_;if(s.loading||!s.selected)return;if(show)s.hiddenControl.remove(s.selected);else s.hiddenControl.insert(s.selected);if(onControlNetChanged)onControlNetChanged(s.selected,show);});
    auto* material=new StudioFlowLayout;material->setSpacing(8);
    for (const auto& field : {QString("thickness"), QString("material_density")}) {
        auto* number = new NumberEditor;
        StudioNumericPencil::install(number);
        number->setDecimals(12); number->setRange(0, 1e9); number->setSingleStep(0.01); number->setKeyboardTracking(false);
        s.numbers.insert(field, number); bind(field, number);
        auto* pair=new QWidget;
        auto* row=new QHBoxLayout(pair);
        row->setContentsMargins(0,0,0,0);row->setSpacing(5);
        row->addWidget(new QLabel(field=="thickness"?uiText("板厚"):uiText("材料密度")));
        row->addWidget(number);
        material->addWidget(pair);
        connect(number, &QDoubleSpinBox::valueChanged, this, [this, field](double value) {
            submitProperty(field,value);
        });
    }
    connect(s.list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* current) {
        auto& state = *state_;
        if (state.loading) return;
        const auto id=current?current->data(Qt::UserRole).toULongLong():fs::EntityId{};
        if(!id){
            if(state.layer(state.selected)){
                const QSignalBlocker block(state.list);
                setSelectedLayerId(state.selected);
            }
            return;
        }
        if(id==state.selected)return;
        state.list->stopNameEditing();
        commitText();
        state.selected = id;
        loadSelected();
        if(onSelectionChanged)onSelectionChanged();
    });
    connect(s.list,&QListWidget::itemDoubleClicked,this,[this](QListWidgetItem* item){
        if(state_->editingEnabled||state_->listAllowed)if(const auto id=item->data(Qt::UserRole).toULongLong())editLayerName(id);
    });
    s.list->onRename=[this](fs::EntityId id,const QString& text){
        auto& s=*state_;
        if(!(s.editingEnabled||s.listAllowed)||!s.layer(id))return;
        const char* warning=text.contains(QChar(0))?"图层名称中不能包含空字符。":text.toUtf8().size()>65536?"图层名称过长。":nullptr;
        if(warning){s.error->setText(uiText(warning));s.error->show();return;}
        s.list->stopNameEditing(true);
        previewValue(id,{{"name",text}});
    };
    s.measurements=new QTableWidget(1,5);
    s.measurements->setObjectName("layer_measurements_table");
    s.measurements->verticalHeader()->hide();
    s.measurements->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for(int col=0;col<5;++col){
        auto* item=new QTableWidgetItem;
        item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
        s.measurements->setItem(0,col,item);
    }
    setStudioHeaderGroups(s.measurements,{});
    configureStudioResultTable(s.measurements,true);
    s.arrangement=new ArrangementEditor(this,split,s.list,scroll,form,s.measurements,material);
    s.list->editColor=[this]{
        auto& s=*state_;
        if(!s.layer(s.selected)||!(s.editingEnabled||s.listAllowed))return;
        s.color->setProperty("editingLayer",QVariant::fromValue(s.selected));
        showStudioDialog(*s.color);s.color->raise();s.color->activateWindow();
    };
    s.arrangement->setColorHandler(s.list->editColor);
    if(auto* owner=qobject_cast<QDialog*>(window()))
        connect(owner,&QDialog::finished,s.color,&QDialog::close);
    s.list->blankClick=[this]{state_->arrangement->clearPicked();};
    s.list->canNest=[this](fs::EntityId target){return state_->arrangement->canReparent(target);};
    s.list->nest=[this](fs::EntityId target){state_->arrangement->moveToLayer(target);};
    form->addStretch(1);
    s.arrangement->submit=[this](const QJsonObject& a){
        auto& s=*state_;
        if(!onListCommand||!s.snapshot)return false;
        if(!onListCommand("update_project",{{"changes",QJsonObject{{"arrangement",a}}}}))return false;
        s.record(State::Change{{},-1,State::Arrangement,{},a,s.display()->arrangement});
        s.arrangement->sync(s.display(),s.selected);
        updateEnabledState();
        return true;
    };
    s.arrangement->symmetry=[this](fs::EntityId id,bool on){previewValue(id,{{"symmetric",on}});};
    s.arrangement->visibility=[this](fs::EntityId id,bool visible){previewValue(id,{{"visible",visible}});};
    s.arrangement->rename=[this](fs::EntityId id,const QString& text){state_->list->onRename(id,text);};
    s.error = new StudioMessage(StudioMessageRole::Warning);s.error->setObjectName("LayerWarning");layout->addWidget(s.error);
    s.list->onNameEditingFinished=[this]{state_->error->hide();};
    bindUiRefresh(this,[this]{
        auto& s=*state_;
        if(s.snapshot){
            const QSignalBlocker block(s.list);
            for(int i=0;i<s.rows.size();++i)s.list->item(i)->setText(layerDisplayName(s.rows[i]));
            s.list->refreshName();
        }
        updateMeasurements();
    });
    s.loading = false; updateEnabledState();
}

void LayerPanel::inheritObjectPerspective(const HullView& view){state_->arrangement->inheritPerspective(view);}
void LayerPanel::setObjectPage(bool objects){state_->arrangement->setObjectPage(objects);}
static QToolButton* makeSymmetryButton(){return new SymmetryButton;}
static QToolButton* makeLayerTreeEye(){return new LayerVisibilityButton;}
LayerPanel::~LayerPanel() = default;
void LayerPanel::openEquipmentDefinition(fs::EntityId,bool importFixture){
    state_->arrangement->openDefinition(importFixture);
}
void LayerPanel::selectEquipment(const QString& id,bool append){state_->arrangement->pickDevice(id,append);}
void LayerPanel::deleteSelectedObjects(){state_->arrangement->deleteSelectedObjects();}
void LayerPanel::equipmentMenu(QMenu& menu){state_->arrangement->equipmentMenu(menu);}
void LayerPanel::editLayerName(fs::EntityId id){
    setSelectedLayerId(id);
    state_->focusName=id;
    updateEnabledState();
}
void LayerPanel::finishEditing(){
    commitText();
    state_->focusName=0;
    state_->list->stopNameEditing();
}
void LayerPanel::commitText(){
    auto& s=*state_;
    if(s.loading||!(s.editingEnabled||s.listAllowed))return;
    s.transparency->interpretText();
    for(auto* number:s.numbers)number->interpretText();
}
QWidget* LayerPanel::fieldEditor(const QString& field) const { return state_->editors.value(field, nullptr); }
fs::EntityId LayerPanel::selectedLayerId() const { return state_->selected; }

void LayerPanel::setSelectedLayerId(fs::EntityId id) {
    auto& s = *state_;
    for (int i = 0; i < s.list->count(); ++i) {
        if (s.list->item(i)->data(Qt::UserRole).toULongLong() == id) { s.list->setCurrentRow(i); return; }
    }
}

void LayerPanel::setSnapshot(std::shared_ptr<const fs::ModelSnapshot> snapshot,int historyStates,int highWater) {
    auto& s = *state_;
    const bool sameDocument = s.snapshot && snapshot && s.snapshot->documentId == snapshot->documentId;
    if (!sameDocument) { s.hiddenControl.clear();s.selected = 0;s.focusName=0; }
    if(snapshot!=s.snapshot){
        s.boundaryLayers=snapshot?fs::ga::boundarySettings(*snapshot)["layers"].toArray():QJsonArray{};
        s.committedHigh=highWater;
        bool matched=false;
        if(sameDocument&&!s.expected.isEmpty()&&snapshot->revision==s.snapshot->revision+1){
            const auto& op=s.expected.front();const auto& old=s.snapshot->layers;const auto& now=snapshot->layers;
            if(op.kind==State::Arrangement){
                matched=now.size()==old.size()&&snapshot->arrangement==op.layout;
                for(int i=0;matched&&i<now.size();++i)matched=now[i].id==old[i].id;
            }else{
                const bool removing=op.kind==State::Remove, replacing=op.kind==State::Replace;
                const auto& target=removing?old:now;
                matched=op.index>=0&&op.index<target.size()&&target[op.index].id==op.layer.id
                    &&now.size()==old.size()+(replacing?0:removing?-1:1);
                for(int i=0;matched&&i<qMin(now.size(),old.size());++i)
                    matched=replacing?now[i].id==old[i].id:removing?now[i].id==old[i+(i>=op.index)].id:old[i].id==now[i+(i>=op.index)].id;
                if(matched&&!removing){const auto& actual=now[op.index];
                    matched=(op.kind!=State::Insert||op.layer.fileLayerNumber==actual.fileLayerNumber)&&actual.visible==op.layer.visible
                        &&(op.layer.defaultNameNumber||op.layer.name.isEmpty()?actual.defaultNameNumber.has_value():actual.name==op.layer.name)
                        &&(!replacing||layerValues(actual)==layerValues(op.layer));
                }
            }
        }
        if(matched){
            const bool layout=s.expected.front().kind==State::Arrangement;
            s.expected.removeFirst();s.snapshot=snapshot;
            if(layout){
                s.occupied.clear();
                for(const auto& f:snapshot->faces)s.occupied.insert(f.layer);
                const auto refs=fs::arr::references(snapshot->arrangement);
                for(const auto& l:snapshot->layers)if(l.fileLayerNumber&&refs.contains(*l.fileLayerNumber))s.occupied.insert(l.id);
            }
            if(!s.expected.isEmpty()){s.arrangement->sync(s.display(),s.selected);updateEnabledState();return;}
            if(historyStates>0&&s.before.size()>historyStates-1-s.after.size())s.before.remove(0,s.before.size()-qMax<qsizetype>(0,historyStates-1-s.after.size()));
            s.projectedHigh=highWater;s.projectedNumber=snapshot->lastLayerNumber;
            s.rows=snapshot->layers;s.measurementsByLayer.clear();
            for(int i=0;i<s.rows.size();++i)if(s.list->item(i)->text()!=layerDisplayName(s.rows[i]))s.list->item(i)->setText(layerDisplayName(s.rows[i]));
            s.list->refreshName();s.arrangement->sync(s.snapshot,s.selected);updateEnabledState();return;
        }
        if(!s.expected.isEmpty()&&onMismatch)onMismatch();
        s.before.clear();s.after.clear();s.expected.clear();s.measurementsByLayer.clear();
        s.snapshot=std::move(snapshot);s.occupied.clear();
        if(s.snapshot)for(const auto& face:s.snapshot->faces)s.occupied.insert(face.layer);
        s.projectedHigh=highWater;s.projectedNumber=s.snapshot?s.snapshot->lastLayerNumber:-1;
        s.rows=s.snapshot?s.snapshot->layers:QVector<fs::Layer>{};
    }
    if(s.snapshot){
        const auto refs=fs::arr::references(s.snapshot->arrangement);
        for(auto& l:s.rows)if(l.fileLayerNumber&&refs.contains(*l.fileLayerNumber))s.occupied.insert(l.id);
    }
    rebuildRows();
}

bool LayerPanel::canDelete(fs::EntityId id)const{
    const auto& s=*state_;
    if(!(s.editingEnabled||s.listAllowed)||s.rows.size()<=1||!s.layer(id)||s.occupied.contains(id))return false;
    const auto n=s.layer(id)->fileLayerNumber;
    for(auto it=s.expected.crbegin();n&&it!=s.expected.crend();++it)
        if(it->kind==State::Arrangement)return !fs::arr::references(it->layout).contains(*n);
    return true;
}
void LayerPanel::previewCreate(){
    auto& s=*state_;
    if(!(s.editingEnabled||s.listAllowed)||!onListCommand||!s.snapshot||!s.projectedHigh||s.projectedHigh>=2000000||s.projectedNumber==std::numeric_limits<int>::max())return;
    fs::Layer layer;layer.id=s.projectedHigh+1;layer.defaultNameNumber=s.projectedNumber+1;layer.fileLayerNumber=layer.defaultNameNumber;layer.color=s.snapshot->newLayerColor;
    if(!onListCommand("manage_layers",{{"operation","create"},{"changes",QJsonObject{}},{"requested_new_id",double(layer.id)}}))return;
    ++s.projectedHigh;++s.projectedNumber;
    const auto index=int(s.rows.size());s.record({layer,index,State::Insert});refreshRow(index,false);editLayerName(layer.id);
}
void LayerPanel::updateValueRow(int index){
    auto& s=*state_;const auto& layer=s.rows[index];auto* eye=s.visibility.value(layer.id);
    s.symmetry.value(layer.id)->setChecked(layer.symmetric);
    eye->setChecked(layer.visible);eye->setProperty("layer_visible",layer.visible);eye->setIcon(studioIcon(layer.visible?"LayerVisible":"LayerHidden"));
    s.list->item(index)->setText(layerDisplayName(layer));
    s.list->item(index)->setData(LayerColorRole,displayColor(layer.color));s.list->refreshName();
}
bool LayerPanel::previewValue(fs::EntityId id,const QJsonObject& value){
    auto& s=*state_;const auto* current=s.layer(id);if(!current)return false;
    const int index=int(current-s.rows.constData());auto next=*current;
    if(value.contains("visible"))next.visible=value["visible"].toBool();
    if(value.contains("name")){
        const auto name=value["name"].toString();
        if(name==layerDisplayName(*current))return true;
        next.name=name;next.defaultNameNumber.reset();
    }
    if(value.contains("color"))next.color=quint32(value["color"].toDouble());
    if(value.contains("alpha_blend"))next.alphaBlend=value["alpha_blend"].toInt();
    if(value.contains("developable"))next.developable=value["developable"].toBool();
    if(value.contains("use_for_intersections"))next.useForIntersections=value["use_for_intersections"].toBool();
    if(value.contains("show_in_linesplan"))next.showInLinesplan=value["show_in_linesplan"].toBool();
    if(value.contains("use_in_hydrostatics")){
        next.useInHydrostatics=value["use_in_hydrostatics"].toBool();
        // Match the document's default when a layer starts contributing to hydrostatics.
        if(next.useInHydrostatics&&!current->useInHydrostatics)next.symmetric=true;
    }
    if(value.contains("symmetric"))next.symmetric=value["symmetric"].toBool();
    if(value.contains("thickness"))next.thickness=float(value["thickness"].toDouble());
    if(value.contains("material_density"))next.materialDensity=float(value["material_density"].toDouble());
    if(!value.contains("name")&&next.visible==current->visible&&layerValues(next)==layerValues(*current))return true;
    const State::Change op{next,index,State::Replace,*current};
    const bool sent=(s.editingEnabled||s.listAllowed)&&onListCommand
        &&onListCommand("update_layer",{{"layer_id",double(id)},{"changes",value}});
    if(sent)s.record(op);
    updateValueRow(index);
    if(sent&&value.contains("visible")&&onVisibilityPreview)onVisibilityPreview();
    return sent;
}
bool LayerPanel::setLinesPlanIncluded(fs::EntityId id,bool included){
    return previewValue(id,{{"show_in_linesplan",included}});
}
bool LayerPanel::linesPlanIncluded(const fs::Layer& layer) const{
    const auto* projected=state_->layer(layer.id);
    return projected?projected->showInLinesplan:layer.showInLinesplan;
}
void LayerPanel::submitProperty(const QString& field,const QJsonValue& value){
    auto& s=*state_;
    if(s.loading||!s.selected)return;
    if(field=="hull_boundary"){
        const auto* layer=s.layer(s.selected);
        if(!layer||!layer->fileLayerNumber||!s.snapshot||!onArrangement||!s.expected.isEmpty()){loadSelected();return;}
        const auto id=*layer->fileLayerNumber;
        auto chosen=s.boundaryLayers;
        if(value.toBool()==chosen.contains(id))return;
        if(value.toBool())chosen.append(id);
        else for(int i=chosen.size()-1;i>=0;--i)if(chosen[i].toInt()==id)chosen.removeAt(i);
        auto a=s.snapshot->arrangement;
        auto g=fs::ga::boundarySettings(*s.snapshot);
        g["layers"]=chosen;g["explicit_layers"]=true;
        a["version"]=1;a["general"]=g;
        if(!onArrangement(*s.snapshot,a))loadSelected();
        return;
    }
    if(!previewValue(s.selected,{{field,value}})){loadSelected();return;}
    updateMeasurements();
}
void LayerPanel::previewDelete(fs::EntityId id){
    auto& s=*state_;if(!canDelete(id)||!onListCommand)return;
    int index=int(s.layer(id)-s.rows.constData());State::Change op{s.rows.at(index),index,State::Remove};
    if(!onListCommand("manage_layers",{{"operation","delete"},{"layer_id",double(id)}}))return;
    s.record(op);refreshRow(index,true);
}
bool LayerPanel::previewHistory(bool redo){
    auto& s=*state_;if(s.before.isEmpty()&&s.after.isEmpty()&&s.expected.isEmpty())return false;
    auto& from=redo?s.after:s.before;auto& to=redo?s.before:s.after;
    if(from.isEmpty()||!onListCommand||!onListCommand(redo?"redo":"undo",{}))return true;
    const auto original=from.takeLast();to.append(original);const auto op=redo?original:original.inverse();
    s.projectRow(op);
    if(op.kind==State::Arrangement){
        s.arrangement->sync(s.display(),s.selected);
        updateEnabledState();
        return true;
    }
    if(op.kind==State::Replace)updateValueRow(op.index);else refreshRow(op.index,op.kind==State::Remove);
    if(op.kind==State::Replace){
        if(op.layer.id==s.selected&&layerValues(op.layer)!=layerValues(op.previous))loadSelected();
        if(op.previous.visible!=op.layer.visible&&onVisibilityPreview)onVisibilityPreview();
    }
    return true;
}
void LayerPanel::discardPredictions(){
    auto& s=*state_;if(s.expected.isEmpty())return;
    s.expected.clear();s.before.clear();s.after.clear();s.projectedHigh=s.committedHigh;s.projectedNumber=s.snapshot->lastLayerNumber;s.rows=s.snapshot->layers;rebuildRows();
    if(onVisibilityPreview)onVisibilityPreview();
}
QSet<fs::EntityId> LayerPanel::projectedVisibilityChanges() const {
    const auto& s=*state_;QSet<fs::EntityId> result;
    // Only occupied layers can change the existing hull drawing. Collapse pending
    // toggles by parity, relative to the most recently acknowledged snapshot.
    for(const auto& op:s.expected)if(op.kind==State::Replace&&op.layer.visible!=op.previous.visible&&s.occupied.contains(op.layer.id)){
        if(!result.remove(op.layer.id))result.insert(op.layer.id);
    }
    if(s.snapshot&&!s.snapshot->arrangement["parents"].toObject().isEmpty()){
        auto visible=fs::arr::visibleLayers(*s.snapshot,result);
        for(const auto& l:s.snapshot->layers)if(l.fileLayerNumber){
            if(l.visible!=visible.contains(*l.fileLayerNumber))result.insert(l.id);
            else result.remove(l.id);
        }
    }
    return result;
}
namespace {
    auto rowContainer=[](QListWidgetItem* item){
        auto* row=new QHBoxLayout(new QWidget);
        row->setContentsMargins(0,0,2,0);row->setSpacing(0);
        item->setSizeHint(QSize(0,24));
        return row;
    };
    auto rowButton=[](QHBoxLayout* row,const QString& icon,const char* label,QToolButton* button=nullptr){
        if(!button)button=new QToolButton;
        button->setAutoRaise(true);button->setFixedSize(24,24);button->setIconSize(QSize(17,17));
        button->setIcon(studioIcon(icon));
        bindUiText(button,"toolTip",label);bindUiText(button,"accessibleName",label);
        row->addWidget(button);
        return button;
    };
}
void LayerPanel::insertRow(int index,const fs::Layer& layer){
    auto& s=*state_;
    auto* item = new QListWidgetItem(layerDisplayName(layer));
    s.list->insertItem(index,item);
    item->setData(Qt::UserRole, QVariant::fromValue(layer.id));
    item->setData(LayerColorRole,displayColor(layer.color));
    auto* row=rowContainer(item);
    row->addStretch();
    auto* remove=rowButton(row,"DeleteOne","删除空图层");
    remove->setProperty("layer_action","delete");remove->setProperty("layer_id",QVariant::fromValue(layer.id));
    auto* mirror=rowButton(row,"Mirror","以船体中纵剖面为镜面补出另一舷",makeSymmetryButton());
    mirror->setObjectName("layer_symmetry");mirror->setCheckable(true);mirror->setChecked(layer.symmetric);
    mirror->setProperty("layer_action","symmetry");mirror->setProperty("layer_id",QVariant::fromValue(layer.id));
    s.symmetry.insert(layer.id,mirror);
    connect(mirror,&QToolButton::clicked,this,[this,id=layer.id,mirror](bool on){
        if(!previewValue(id,{{"symmetric",on}}))mirror->setChecked(!on);
        if(id==state_->selected)updateMeasurements();
    });
    auto* visibility=rowButton(row,layer.visible?"LayerVisible":"LayerHidden","显示图层",new LayerVisibilityButton);
    visibility->setCheckable(true);visibility->setChecked(layer.visible);
    visibility->setProperty("studio_sweep_toggle",true);
    visibility->setProperty("layer_action","visibility");visibility->setProperty("layer_id",QVariant::fromValue(layer.id));
    s.visibility.insert(layer.id,visibility);
    visibility->setProperty("layer_visible",layer.visible);
    connect(visibility,&QToolButton::clicked,this,[this,id=layer.id](bool next){
        previewValue(id,{{"visible",next}});
    });
    s.list->setItemWidget(item,row->parentWidget());
    s.remove.insert(layer.id,remove);
    connect(remove,&QToolButton::clicked,this,[this,id=layer.id]{if(onDeleteLayer)onDeleteLayer(id);});
}
void LayerPanel::refreshRow(int index,bool remove){
    auto& s=*state_;s.loading=true;s.list->stopReorder();s.list->stopNameEditing();
    if(remove){
        auto* item=s.list->item(index);const auto id=item->data(Qt::UserRole).toULongLong();
        s.symmetry.remove(id);s.visibility.remove(id);s.remove.remove(id);delete s.list->takeItem(index);
    }else insertRow(index,s.rows.at(index));
    if(!s.layer(s.selected))s.list->setCurrentRow(qMin(index,int(s.rows.size())-1));
    s.selected=s.list->currentItem()?s.list->currentItem()->data(Qt::UserRole).toULongLong():0;
    s.loading=false;loadSelected();
}
void LayerPanel::rebuildRows(){
    auto& s=*state_;
    auto* focus=QApplication::focusWidget();
    const bool restoreListFocus=focus&&(focus==s.list||s.list->isAncestorOf(focus));
    s.loading = true;s.list->stopReorder();s.list->stopNameEditing();s.add=nullptr;s.remove.clear();s.symmetry.clear();s.visibility.clear();s.list->clear();
    int selectedRow = -1;
    if (s.snapshot) {
        for (const auto& layer : s.rows) {
            const int index=s.list->count();insertRow(index,layer);
            if(layer.id==s.selected)selectedRow=index;
        }
        auto* footer=new QListWidgetItem(s.list);footer->setFlags(Qt::ItemIsEnabled);
        auto* row=rowContainer(footer);s.add=rowButton(row,"AddOne","新建图层");row->addStretch();s.list->setItemWidget(footer,row->parentWidget());s.add->setProperty("layer_action","create");
        connect(s.add,&QToolButton::clicked,this,[this]{if(onCreateLayer)onCreateLayer();});
    }
    if (selectedRow < 0 && s.snapshot && !s.rows.isEmpty()) selectedRow = 0;
    s.list->setCurrentRow(selectedRow);
    s.selected = selectedRow < 0 ? 0 : s.list->item(selectedRow)->data(Qt::UserRole).toULongLong();
    s.loading = false; loadSelected();
    if(restoreListFocus&&s.list->isEnabled())s.list->setFocus(Qt::OtherFocusReason);
}

void LayerPanel::setEditingEnabled(bool enabled,bool allowList) {
    state_->listAllowed=allowList;
    state_->editingEnabled = enabled;
    if(enabled){
        // A failed request keeps the old snapshot and the old visibility.
        for(auto* button:state_->visibility){
            const bool committed=button->property("layer_visible").toBool();
            if(button->isChecked()!=committed){button->setChecked(committed);button->setIcon(studioIcon(committed?"LayerVisible":"LayerHidden"));}
        }
    }else if(!allowList)state_->list->stopNameEditing();
    updateEnabledState();
}

void LayerPanel::loadSelected() {
    auto& s = *state_;
    const auto* layer = s.snapshot ? s.layer(s.selected) : nullptr;
    if(s.color->isVisible()&&s.color->property("editingLayer").toULongLong()!=s.selected)s.color->close();
    s.loading = true;
    const auto values = layer ? layerValues(*layer) : QJsonObject{};
    const auto rgb=quint32(values["color"].toDouble());
    auto color=displayColor(rgb);color.setAlpha(values["alpha_blend"].toInt(255));
    s.color->load(color,layer?layerDisplayName(*layer):QString{});
    s.controlNet->setChecked(!s.hiddenControl.contains(s.selected));
    static_cast<QCheckBox*>(s.editors["hull_boundary"])->setChecked(
        layer&&layer->fileLayerNumber&&s.boundaryLayers.contains(*layer->fileLayerNumber));
    for (const auto key : {"use_for_intersections"})
        static_cast<QCheckBox*>(s.editors[key])->setChecked(values[key].toBool());
    const bool imperial = s.snapshot && s.snapshot->units == "imperial";
    for (auto it = s.numbers.begin(); it != s.numbers.end(); ++it) {
        it.value()->setValue(values[it.key()].toDouble());
        it.value()->setSuffix(it.key() == "thickness" ? (imperial ? " in" : " mm") : (imperial ? " lb/ft³" : " t/m³"));
    }
    s.error->hide(); s.loading = false; s.arrangement->sync(s.display(),s.selected);updateEnabledState();
}

void LayerPanel::updateEnabledState() {
    auto& s = *state_;
    const bool selected = s.snapshot && s.layer(s.selected);
    s.empty->setVisible(!s.snapshot); s.list->setVisible(s.snapshot && !s.rows.isEmpty()&&s.list->parentWidget()&&static_cast<QStackedWidget*>(s.list->parentWidget())->currentIndex()==0);
    s.arrangement->enable(s.editingEnabled||s.listAllowed);
    if(!selected)s.color->close();
    s.color->setEnabled(selected&&(s.editingEnabled||s.listAllowed));
    s.properties->setEnabled(selected && (s.editingEnabled||s.listAllowed));
    const bool editable=s.editingEnabled;
    s.editors["hull_boundary"]->setEnabled(editable&&selected&&s.expected.isEmpty()&&onArrangement&&
        s.layer(s.selected)->fileLayerNumber.has_value());
    s.list->setEnabled(editable||s.listAllowed);
    if(s.add)s.add->setEnabled((editable||s.listAllowed)&&s.projectedHigh>0&&s.projectedHigh<2000000&&s.projectedNumber<std::numeric_limits<int>::max()&&bool(onCreateLayer));
    for(auto it=s.remove.cbegin();it!=s.remove.cend();++it)
        it.value()->setEnabled((editable||s.listAllowed)&&onDeleteLayer&&s.remove.size()>1&&canDelete(it.key()));
    for(auto* button:s.symmetry)button->setEnabled((editable||s.listAllowed)&&bool(onListCommand));
    for(auto* button:s.visibility)button->setEnabled((editable||s.listAllowed)&&bool(onListCommand));
    if((editable||s.listAllowed)&&s.focusName&&(s.expected.isEmpty()||s.snapshot->arrangement.isEmpty())){
        if(s.selected==s.focusName&&s.list->currentItem()&&isVisible()&&!s.arrangement->editTreeName())s.list->editName(s.list->currentItem());
        s.focusName=0;
    }
    updateMeasurements();
}

void LayerPanel::updateMeasurements(){
    auto& s=*state_;if(!s.measurements)return;
    const auto* layer=s.snapshot?s.layer(s.selected):nullptr;
    if(!layer){for(int col=0;col<5;++col)s.measurements->item(0,col)->setText({});return;}
    const auto found=s.measurementsByLayer.constFind(s.selected);double area=0;fs::Vec3 center{};
    if(found!=s.measurementsByLayer.cend()){area=found->first;center=found->second;}else{
    if(s.occupied.contains(s.selected))for(const auto& t:s.snapshot->triangles)if(t.layer==s.selected){const auto& a=t.vertices[0];const auto& b=t.vertices[1];const auto& c=t.vertices[2];
        const fs::Vec3 u{b.x-a.x,b.y-a.y,b.z-a.z},v{c.x-a.x,c.y-a.y,c.z-a.z};
        const double n=std::hypot(u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x)*.5;
        area+=n;center.x+=n*(a.x+b.x+c.x)/3;center.y+=n*(a.y+b.y+c.y)/3;center.z+=n*(a.z+b.z+c.z)/3;
    }
    if(area>0){center.x/=area;center.y/=area;center.z/=area;}
    s.measurementsByLayer.insert(s.selected,{area,center});}
    if(layer->symmetric){area*=2;center.y=0;}
    const bool imperial=s.snapshot->units=="imperial";double weight=area*layer->thickness*layer->materialDensity/(imperial?12*2240.:1000.);
    if(layer->fileLayerNumber){
        const auto w=s.snapshot->arrangement["weights"].toObject()[QString::number(*layer->fileLayerNumber)].toObject();
        if(!w.isEmpty()){
            weight=w["kg"].toDouble()/(imperial?1016.0469088:1000.);
            const auto g=fs::arr::xyz(w,"g");const auto m=fs::arr::metres(*s.snapshot);
            center={g.x/m,g.y/m,g.z/m};
        }
    }
    const QString unit=imperial?"ft":"m";
    s.arrangement->updateReadings(area,weight,center,unit,imperial?"long ton":"t");
    setProperty("layer_measurements",QJsonObject{{"area",area},{"weight",weight},{"center",QJsonArray{center.x,center.y,center.z}},{"units",unit}});
}
