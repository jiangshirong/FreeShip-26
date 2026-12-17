// SPDX-License-Identifier: GPL-2.0-or-later
#include "laminate_dialog.h"
#include "laminate_region_view.h"
#include "core/laminate.h"
#include "core/model_snapshot.h"
#include "spreadsheet_transfer.h"
#include "studio_table.h"
#include "studio_sliding_choice.h"
#include "studio_reserved_space.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QFormLayout>
#include <QStackedWidget>
#include <QTabBar>
#include <QSplitter>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLineEdit>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QPointer>
#include <QTabWidget>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>

namespace {
enum PlyColumn { Material, Layer, Count, ArealWeight, ResinRatio, Coverage, PlyColumns };
constexpr int LayerNumberRole=Qt::UserRole;
constexpr int RegionRole=Qt::UserRole+1;

QString exportModelName(const fs::ModelSnapshot& source){
    return source.name.isEmpty()?uiText("未命名船模"):source.name;
}

class PercentInput final : public QDoubleSpinBox {
    using QDoubleSpinBox::QDoubleSpinBox;
    void wheelEvent(QWheelEvent* event) override {event->ignore();}
};

class PlyEditor final : public QStyledItemDelegate {
public:
    explicit PlyEditor(QTableWidget* table,const QStringList& names,const QList<int>& numbers)
        : QStyledItemDelegate(table), names_(names), numbers_(numbers) {}
    void initStyleOption(QStyleOptionViewItem* option,const QModelIndex& index) const override {
        QStyledItemDelegate::initStyleOption(option,index);
        if(index.column()==ArealWeight||index.column()==ResinRatio)
            option->text=option->locale.toString(index.data(Qt::EditRole).toDouble(),'f',3);
    }
    QWidget* createEditor(QWidget* parent,const QStyleOptionViewItem&,const QModelIndex& index) const override {
        if(index.column()==Layer){
            if(!index.siblingAtColumn(Coverage).data(RegionRole).toJsonObject().isEmpty())return nullptr;
            auto* list=new QComboBox(parent);
            for(qsizetype row=0;row<numbers_.size();++row)list->addItem(names_[row],numbers_[row]);
            return list;
        }
        if(index.column()==Material){auto* text=new QLineEdit(parent);text->setMaxLength(120);return text;}
        if(index.column()==Count){auto* count=new QSpinBox(parent);count->setRange(1,fs::MaximumPlyCount);return count;}
        auto* number=new QDoubleSpinBox(parent);
        const bool areal=index.column()==ArealWeight;
        number->setDecimals(3);
        number->setRange(areal?0.001:0,areal?fs::MaximumArealWeight:fs::MaximumResinRatio);
        return number;
    }
    void setEditorData(QWidget* editor,const QModelIndex& index) const override {
        if(auto* list=qobject_cast<QComboBox*>(editor)){
            list->setCurrentIndex(list->findData(index.data(LayerNumberRole)));return;
        }
        QStyledItemDelegate::setEditorData(editor,index);
    }
    void setModelData(QWidget* editor,QAbstractItemModel* model,const QModelIndex& index) const override {
        if(auto* list=qobject_cast<QComboBox*>(editor)){
            if(list->currentIndex()<0)return;
            model->setItemData(index,{{Qt::DisplayRole,list->currentText()},{LayerNumberRole,list->currentData()}});
            return;
        }
        QStyledItemDelegate::setModelData(editor,model,index);
    }
private:
    const QStringList& names_;
    const QList<int>& numbers_;
};

void writeQuantity(QTableWidget* table,int row,int column,const QVariant& value){
    auto* item=new QTableWidgetItem;
    if(value.metaType().id()==QMetaType::Double){
        item->setText(QLocale().toString(value.toDouble(),'f',3));
        item->setData(spreadsheet::ValueRole,value);
        item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
    }else item->setText(value.toString());
    table->setItem(row,column,item);
}

double surfaceArea(const fs::HullTriangle& triangle){
    const auto& [a,b,c]=triangle.vertices;
    const fs::Vec3 u{b.x-a.x,b.y-a.y,b.z-a.z}, v{c.x-a.x,c.y-a.y,c.z-a.z};
    return std::hypot(u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x)*0.5;
}
}

LaminateDialog::LaminateDialog(QWidget* parent):QDialog(parent){
    setObjectName("StudioLaminate");
    setAttribute(Qt::WA_DeleteOnClose);
    setStudioWindowIcon(this,"FiberglassLaminate");
    resize(1160,730);
    auto* layout=new QVBoxLayout(this);
    auto* tools=new QWidget;
    auto* header=new QHBoxLayout(tools);
    header->setContentsMargins(0,0,0,0);
    reload_=new QPushButton;
    exportDrawings_=new QPushButton;
    exportDrawings_->setObjectName("LaminateExportDrawings");
    apply_=new QPushButton;
    apply_->setObjectName("LaminateApply");
    for(auto* button:{reload_,exportDrawings_,apply_})header->addWidget(button);

    quantities_=new QTabWidget;
    quantities_->setObjectName("LaminatePages");
    quantities_->setCornerWidget(tools,Qt::TopRightCorner);
    layout->addWidget(quantities_,1);

    planPage_=new QWidget;
    auto* planLayout=new QVBoxLayout(planPage_);
    auto* columns=new QSplitter(Qt::Horizontal,planPage_);
    columns->setChildrenCollapsible(false);
    planLayout->addWidget(columns);
    auto* editor=new QWidget(columns);
    auto* editorLayout=new QVBoxLayout(editor);
    editorLayout->setContentsMargins(0,0,0,0);
    auto* actions=new QHBoxLayout;
    add_=new QPushButton;
    add_->setObjectName("LaminateAddPly");
    remove_=new QPushButton;
    actions->addWidget(add_);
    actions->addWidget(remove_);
    actions->addStretch(1);
    editorLayout->addLayout(actions);
    plies_=new QTableWidget(0,PlyColumns);
    plies_->setObjectName("LaminatePlies");
    plies_->setSelectionMode(QAbstractItemView::SingleSelection);
    plies_->verticalHeader()->hide();
    configureStudioDataTable(plies_);
    plies_->setColumnHidden(ResinRatio,true);
    plies_->setItemDelegate(new PlyEditor(plies_,layerChoices_,layerNumbers_));
    editorLayout->addWidget(plies_,1);
    auto* detail=new QFormLayout;
    editorLayout->addLayout(detail);
    auto field=[&](const char* title,QDoubleSpinBox*& spin,double min,double max,int decimals,int column){
        spin=new PercentInput;
        spin->setRange(min,max);spin->setDecimals(decimals);spin->setKeyboardTracking(false);
        spin->setMaximumWidth(112);
        auto* label=new QLabel;
        bindUiText(label,"text",title);
        label->setBuddy(spin);
        detail->addRow(label,spin);
        connect(spin,&QDoubleSpinBox::valueChanged,this,[this,column](double value){
            if(auto* item=plies_->item(plies_->currentRow(),column))
                item->setData(Qt::EditRole,column==Count?QVariant(int(value)):QVariant(value));
        });
    };
    field("层数",count_,1,fs::MaximumPlyCount,0,Count);
    field("单层布重（g/m²）",weight_,.001,fs::MaximumArealWeight,3,ArealWeight);
    field("树脂与纤维质量比",ratio_,0,fs::MaximumResinRatio,3,ResinRatio);
    editRegion_=new QPushButton;
    editRegion_->setObjectName("LaminateEditRegion");
    editorLayout->addWidget(editRegion_,0,Qt::AlignLeft);
    auto* previewColumn=new QWidget(columns);
    auto* previewLayout=new QVBoxLayout(previewColumn);
    previewLayout->setContentsMargins(4,0,0,0);
    auto* previewLabel=new QLabel;
    bindUiText(previewLabel,"text","船壳预览");
    previewLayout->addWidget(previewLabel);
    preview_=new LaminateRegionView(previewColumn);
    preview_->setObjectName("LaminatePlanPreview");
    preview_->setPreviewOnly();
    preview_->setMaximumHeight(340);
    previewLayout->addWidget(preview_,1);
    previewLayout->addStretch();
    columns->addWidget(editor);
    columns->addWidget(previewColumn);
    columns->setSizes({600,470});
    columns->setStretchFactor(0,6);
    columns->setStretchFactor(1,4);
    quantities_->addTab(planPage_,{});

    stockPage_=new QWidget;
    auto* stockLayout=new QVBoxLayout(stockPage_);
    auto* stockHeader=new QHBoxLayout;
    quantityMode_=new StudioOptionButtons;
    quantityMode_->setObjectName("LaminateQuantityMode");
    stockHeader->addWidget(quantityMode_);
    stockHeader->addStretch();
    wasteLabel_=new QLabel;
    stockHeader->addWidget(wasteLabel_);
    waste_=new PercentInput;
    waste_->setObjectName("LaminateWaste");
    waste_->setDecimals(2);
    waste_->setRange(0,fs::MaximumLaminateWaste);
    waste_->setKeyboardTracking(false);
    wasteLabel_->setBuddy(waste_);
    stockHeader->addWidget(waste_);
    export_=new QPushButton;
    export_->setObjectName("LaminateExport");
    stockHeader->addWidget(export_);
    stockLayout->addLayout(stockHeader);
    quantityPages_=new QStackedWidget;
    results_=new QTableWidget(0,7);
    results_->setObjectName("LaminateMaterials");
    results_->verticalHeader()->hide();
    configureStudioResultTable(results_);
    stock_=new QTableWidget(0,5);
    stock_->setObjectName("LaminateStock");
    stock_->verticalHeader()->hide();
    configureStudioResultTable(stock_);
    quantityPages_->addWidget(results_);
    quantityPages_->addWidget(stock_);
    stockLayout->addWidget(quantityPages_,1);
    totals_=new QTableWidget(2,5);
    totals_->setObjectName("LaminateTotals");
    totals_->verticalHeader()->hide();
    configureStudioResultTable(totals_);
    totals_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    stockLayout->addWidget(totals_);
    quantities_->addTab(stockPage_,{});
    connect(quantityMode_,&QComboBox::currentIndexChanged,quantityPages_,&QStackedWidget::setCurrentIndex);

    regionPage_=new QWidget;
    auto* regionLayout=new QVBoxLayout(regionPage_);
    auto* regionActions=new QHBoxLayout;
    back_=new QPushButton;
    back_->setObjectName("LaminateBackToPlan");
    regionActions->addWidget(back_);
    regionActions->addStretch();
    useRegion_=new QPushButton;
    useRegion_->setObjectName("LaminateUseRegion");
    regionActions->addWidget(useRegion_);
    regionLayout->addLayout(regionActions);
    auto* regionColumns=new QHBoxLayout;
    regionLayout->addLayout(regionColumns,1);
    outline_=new LaminateRegionView(regionPage_);
    regionColumns->addWidget(outline_,1);
    auto* inspector=new QWidget;
    auto* inspectorLayout=new QVBoxLayout(inspector);
    inspector->setMaximumWidth(300);
    regionColumns->addWidget(inspector);
    regionHint_=new QLabel;
    regionHint_->setWordWrap(true);
    inspectorLayout->addWidget(regionHint_);
    sideLabel_=new QLabel;
    side_=new StudioOptionButtons;
    side_->setObjectName("LaminateRegionSide");
    sideLabel_->setBuddy(side_);
    inspectorLayout->addWidget(sideLabel_);
    inspectorLayout->addWidget(side_);
    angleLabel_=new QLabel;
    angle_=new PercentInput;
    angle_->setObjectName("LaminateRegionAngle");
    angle_->setRange(-180,180);
    angle_->setDecimals(1);
    angle_->setSuffix("°");
    angle_->setKeyboardTracking(false);
    angleLabel_->setBuddy(angle_);
    auto* angleRow=new QHBoxLayout;
    angleRow->addWidget(angleLabel_);
    angleRow->addWidget(angle_);
    angleRow->addStretch();
    inspectorLayout->addLayout(angleRow);
    clearOutline_=new QPushButton;
    undoOutline_=new QPushButton;
    useLayer_=new QPushButton;
    for(auto* button:{undoOutline_,clearOutline_,useLayer_})inspectorLayout->addWidget(button,0,Qt::AlignLeft);
    inspectorLayout->addStretch();
    quantities_->addTab(regionPage_,{});
    quantities_->tabBar()->setTabVisible(2,false);
    message_=new StudioMessage(StudioMessageRole::Explanation);
    retainStudioSpace(*message_);
    message_->setWordWrap(true);
    message_->setFixedHeight(message_->fontMetrics().lineSpacing()*2+26);
    layout->addWidget(message_);
    for(auto* button:{add_,remove_,reload_,export_,exportDrawings_,apply_,undoOutline_,clearOutline_,useLayer_,useRegion_,editRegion_,back_})
        button->setAutoDefault(false);
    connect(editRegion_,&QPushButton::clicked,this,[this]{quantities_->setCurrentWidget(regionPage_);});
    connect(back_,&QPushButton::clicked,this,[this]{quantities_->setCurrentWidget(planPage_);});
    connect(add_,&QPushButton::clicked,this,&LaminateDialog::addPly);
    connect(remove_,&QPushButton::clicked,this,&LaminateDialog::removePly);
    connect(reload_,&QPushButton::clicked,this,&LaminateDialog::loadSavedPlan);
    connect(export_,&QPushButton::clicked,this,&LaminateDialog::exportWorkbook);
    connect(apply_,&QPushButton::clicked,this,&LaminateDialog::applyPlan);
    connect(exportDrawings_,&QPushButton::clicked,this,&LaminateDialog::exportDrawings);
    connect(undoOutline_,&QPushButton::clicked,outline_,&LaminateRegionView::removeLastPoint);
    connect(clearOutline_,&QPushButton::clicked,outline_,&LaminateRegionView::clearOutline);
    connect(useLayer_,&QPushButton::clicked,this,[this]{setRegion({});});
    connect(useRegion_,&QPushButton::clicked,this,[this]{
        QJsonArray points;
        for(auto point:outline_->outline())points.append(QJsonArray{point.x(),point.y()});
        const QJsonObject region{{"outline",points},{"side",side_->currentData().toString()},{"angle",angle_->value()}};
        try{fs::validateLaminateRegion(region);}catch(const std::invalid_argument& e){
            message_->setMessage(uiText(QString::fromUtf8(e.what())),StudioMessageRole::Warning);return;
        }
        setRegion(region);
    });
    outline_->onOutlineChanged=[this]{regionDirty_=true;refreshRegionControls();};
    connect(side_,&QComboBox::currentIndexChanged,this,[this]{
        regionDirty_=true;refreshRegionControls();
    });
    connect(angle_,&QDoubleSpinBox::valueChanged,this,[this]{
        regionDirty_=true;
        outline_->setAngle(angle_->value());
        refreshRegionControls();
    });
    connect(quantities_,&QTabWidget::currentChanged,this,[this,tools]{
        const bool editing=quantities_->currentWidget()==regionPage_;
        quantities_->tabBar()->setVisible(!editing);
        tools->setVisible(!editing);
        exportDrawings_->setVisible(quantities_->currentWidget()==planPage_);
        if(editing)loadRegion();
        else if(quantities_->currentWidget()==planPage_)refreshPlyDetails();
    });
    connect(plies_,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){
        if(filling_)return;
        if(item->row()==plies_->currentRow()&&item->column()==Layer&&
           item->data(LayerNumberRole).toInt()!=regionLayer_)loadRegion();
        refreshResults();
    });
    connect(plies_,&QTableWidget::currentCellChanged,this,[this](int row){
        if(!filling_&&row!=regionRow_)loadRegion();
        if(!filling_)refreshPlyDetails();
        remove_->setEnabled(available_&&row>=0);
    });
    connect(plies_,&QTableWidget::cellDoubleClicked,this,[this](int,int column){
        if(column==Coverage)quantities_->setCurrentWidget(regionPage_);
    });
    connect(waste_,&QDoubleSpinBox::valueChanged,this,[this]{if(!filling_)refreshResults();});
    bindUiRefresh(this,[this]{refreshLanguage();});
    refreshLanguage();
}

QString LaminateDialog::layerLabel(int number) const {
    if(layerNames_.contains(number))return layerNames_.value(number);
    return QString(uiText("图层 %1 不可用")).arg(number);
}

void LaminateDialog::setModel(std::shared_ptr<const fs::ModelSnapshot> model){
    if(!model||model->isCachedPreview()||snapshot_==model)return;
    const bool fresh=!snapshot_||snapshot_->documentId!=model->documentId;
    const auto draft=draftPlan();
    const bool clean=draft==draftBase_;
    const auto previous=savedPlan_;
    snapshot_=std::move(model);
    savedPlan_=snapshot_->laminate;
    areaByNumber_.clear();layerNames_.clear();layerChoices_.clear();layerNumbers_.clear();
    layersByNumber_.clear();layerProfiles_.clear();regionAreas_.clear();
    QHash<int,int> counts;
    QHash<QString,int> nameCounts;
    for(const auto& layer:snapshot_->layers)if(layer.fileLayerNumber){
        ++counts[*layer.fileLayerNumber];++nameCounts[layer.name];
    }
    QHash<fs::EntityId,double> areaByEntity;
    for(const auto& triangle:snapshot_->triangles)areaByEntity[triangle.layer]+=surfaceArea(triangle);
    const double scale=snapshot_->units=="imperial"?0.3048*0.3048:1.;
    for(qsizetype i=0;i<snapshot_->layers.size();++i){
        const auto& layer=snapshot_->layers[i];
        if(!layer.fileLayerNumber||counts.value(*layer.fileLayerNumber)!=1)continue;
        const int number=*layer.fileLayerNumber;
        const auto label=nameCounts.value(layer.name)>1?QString("%1  [%2]").arg(layer.name).arg(number):layer.name;
        layerNames_.insert(number,label);
        const double area=areaByEntity.value(layer.id)*scale*(layer.symmetric?2.:1.);
        if(area<=0)continue;
        areaByNumber_.insert(number,area);
        layersByNumber_.insert(number,i);
        layerChoices_.append(label);layerNumbers_.append(number);
    }
    if(fresh)regionRow_=-1;
    if(fresh||draft==savedPlan_||(clean&&previous!=savedPlan_)){loadSavedPlan();return;}
    refreshLanguage();
}

void LaminateDialog::setAvailable(bool available){
    if(available_==available)return;
    available_=available;
    refreshResults();
}

void LaminateDialog::loadSavedPlan(){
    {
        QScopedValueRollback guard(filling_,true);
        plies_->setRowCount(0);
        waste_->setValue(savedPlan_.value("waste_percent").toDouble());
        for(const auto& ply:savedPlan_.value("plies").toArray())appendPly(ply.toObject());
        draftBase_=savedPlan_;
        if(plies_->rowCount())plies_->setCurrentCell(std::clamp(regionRow_,0,plies_->rowCount()-1),Material);
    }
    loadRegion();
    refreshResults();
}

void LaminateDialog::appendPly(const QJsonObject& ply){
    const int row=plies_->rowCount();
    plies_->insertRow(row);
    const int number=ply["layer"].toInt();
    const QVariant cells[]{ply["material"].toString(),layerLabel(number),ply["count"].toInt(),
        ply["areal_weight"].toDouble(),ply["resin_ratio"].toDouble(),coverageLabel(ply["region"].toObject())};
    for(int column=0;column<PlyColumns;++column){
        auto* item=new QTableWidgetItem;
        item->setData(Qt::EditRole,cells[column]);
        if(column==Layer)item->setData(LayerNumberRole,number);
        if(column==Coverage){
            item->setFlags(item->flags()&~Qt::ItemIsEditable);
            item->setData(RegionRole,ply["region"].toObject());
            item->setToolTip(uiText("双击打开局部铺层。"));
        }
        if(column>=Count&&column<Coverage)item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
        plies_->setItem(row,column,item);
    }
}

void LaminateDialog::addPly(){
    if(!available_||layerNumbers_.isEmpty()||plies_->rowCount()>=fs::MaximumLaminateRows)return;
    {
        QScopedValueRollback guard(filling_,true);
        const int selected=plies_->currentRow();
        const int number=selected>=0?plies_->item(selected,Layer)->data(LayerNumberRole).toInt():layerNumbers_.first();
        appendPly({{"material",uiText("玻纤布")},{"layer",areaByNumber_.contains(number)?number:layerNumbers_.first()},
                   {"count",1},{"areal_weight",300.},{"resin_ratio",1.5}});
        plies_->setCurrentCell(plies_->rowCount()-1,Material);
    }
    loadRegion();
    refreshResults();
}

void LaminateDialog::removePly(){
    if(!available_||plies_->currentRow()<0)return;
    {
        QScopedValueRollback guard(filling_,true);
        plies_->removeRow(plies_->currentRow());
    }
    loadRegion();
    refreshResults();
}

QJsonObject LaminateDialog::draftPlan() const {
    QJsonArray rows;
    for(int row=0;row<plies_->rowCount();++row){
        const auto edit=[&](int column){return plies_->item(row,column)->data(Qt::EditRole);};
        QJsonObject ply{{"material",edit(Material).toString().trimmed()},
            {"layer",plies_->item(row,Layer)->data(LayerNumberRole).toInt()},{"count",edit(Count).toInt()},
            {"areal_weight",edit(ArealWeight).toDouble()},{"resin_ratio",edit(ResinRatio).toDouble()}};
        const auto region=plies_->item(row,Coverage)->data(RegionRole).toJsonObject();
        if(!region.isEmpty())ply["region"]=region;
        rows.append(ply);
    }
    if(rows.isEmpty()&&waste_->value()==0)return {};
    return {{"waste_percent",waste_->value()},{"plies",rows}};
}

void LaminateDialog::refreshLanguage(){
    setWindowTitle(uiText("玻璃钢铺层与备料"));
    wasteLabel_->setText(uiText("备料加成（%）"));
    add_->setText(uiText("添加铺层"));remove_->setText(uiText("删除选中铺层"));
    apply_->setText(uiText("应用到船模"));reload_->setText(uiText("还原表格"));
    setStudioFormatButton(export_,"XLSX",uiText("导出材料清单"));
    setStudioFormatButton(exportDrawings_,"PDF",uiText("导出铺层图"));
    quantities_->setTabText(0,uiText("铺层方案"));
    quantities_->setTabText(1,uiText("备料清单"));
    quantities_->setTabText(2,uiText("局部铺层"));
    editRegion_->setText(uiText("编辑范围"));
    back_->setText(uiText("返回铺层表"));
    const int mode=std::max(0,quantityMode_->currentIndex());
    {
        const QSignalBlocker block(quantityMode_);
        quantityMode_->clear();
        quantityMode_->addItem(uiText("净用量"));
        quantityMode_->addItem(uiText("采购量"));
        quantityMode_->setCurrentIndex(mode);
    }
    quantityPages_->setCurrentIndex(mode);
    outline_->setAccessibleName(uiText("铺层范围"));
    preview_->setAccessibleName(uiText("船壳预览"));
    sideLabel_->setText(uiText("范围"));angleLabel_->setText(uiText("方向"));
    angle_->setToolTip(uiText("侧视图中从 +X 逆时针量取的纤维方向角。"));
    undoOutline_->setText(uiText("撤回一点"));clearOutline_->setText(uiText("重画轮廓"));
    useLayer_->setText(uiText("使用整图层"));useRegion_->setText(uiText("使用此轮廓"));
    {
        const QSignalBlocker block(side_);
        const auto side=side_->currentData().toString();
        side_->clear();
        side_->addItem(uiText("两舷"),"both");
        side_->addItem(uiText("+Y 舷"),"positive_y");
        side_->addItem(uiText("−Y 舷"),"negative_y");
        side_->setCurrentIndex(std::max(0,side_->findData(side)));
    }
    plies_->setHorizontalHeaderLabels({uiText("纤维材料"),uiText("图层"),uiText("层数"),
        uiText("单层布重（g/m²）"),uiText("树脂与纤维质量比"),uiText("铺层范围")});
    results_->setHorizontalHeaderLabels({uiText("纤维材料"),uiText("铺层位置"),uiText("覆盖面积（m²）"),
        uiText("铺层面积（m²）"),uiText("干纤维（kg）"),uiText("树脂（kg）"),uiText("铺层估重（kg）")});
    stock_->setHorizontalHeaderLabels({uiText("纤维材料"),uiText("铺层位置"),uiText("布料（m²）"),
        uiText("干纤维（kg）"),uiText("树脂（kg）")});
    totals_->setHorizontalHeaderLabels({uiText("合计"),uiText("布料（m²）"),uiText("干纤维（kg）"),
        uiText("树脂（kg）"),uiText("铺层估重（kg）")});
    {
        const QSignalBlocker block(plies_);
        for(int row=0;row<plies_->rowCount();++row){
            auto* item=plies_->item(row,Layer);
            item->setText(layerLabel(item->data(LayerNumberRole).toInt()));
            auto* region=plies_->item(row,Coverage);
            const auto definition=region->data(RegionRole).toJsonObject();
            region->setText(coverageLabel(definition));
            region->setToolTip(uiText("双击打开局部铺层。"));
            item->setToolTip(definition.isEmpty()?QString():uiText("更换图层前，请先选择「使用整图层」。"));
        }
    }
    refreshResults();
}

void LaminateDialog::refreshResults(){
    const auto draft=draftPlan();
    const bool conflict=draftBase_!=savedPlan_;
    QString issue;
    try{fs::validateLaminate(draft);}catch(const std::invalid_argument& e){issue=uiText(QString::fromUtf8(e.what()));}
    const auto rows=draft["plies"].toArray();
    double cloth=0,fiber=0,resin=0;
    bool hasRegion=false;
    const double factor=1+waste_->value()/100.;
    results_->setRowCount(int(rows.size()));
    stock_->setRowCount(int(rows.size()));
    for(int row=0;row<rows.size();++row){
        const auto ply=rows[row].toObject();
        const int number=ply["layer"].toInt();
        const auto region=ply["region"].toObject();
        hasRegion|=!region.isEmpty();
        const double area=coverageArea(number,region), netCloth=area*ply["count"].toInt();
        const auto location=region.isEmpty()?layerLabel(number):QString("%1 · %2").arg(layerLabel(number),coverageLabel(region));
        const double netFiber=netCloth*ply["areal_weight"].toDouble()/1000.;
        const double netResin=netFiber*ply["resin_ratio"].toDouble();
        const QString dash=QStringLiteral("—");
        writeQuantity(results_,row,0,ply["material"].toString());
        writeQuantity(results_,row,1,location);
        const double values[]{area,netCloth,netFiber,netResin,netFiber+netResin};
        for(int col=0;col<5;++col)writeQuantity(results_,row,col+2,area>0?QVariant(values[col]):QVariant(dash));
        writeQuantity(stock_,row,0,ply["material"].toString());
        writeQuantity(stock_,row,1,location);
        const double purchase[]{netCloth*factor,netFiber*factor,netResin*factor};
        for(int col=0;col<3;++col)writeQuantity(stock_,row,col+2,area>0?QVariant(purchase[col]):QVariant(dash));
        if(area<=0&&issue.isEmpty())issue=region.isEmpty()?uiText("请为每组铺层选择有船壳面积的图层。"):
            uiText("局部轮廓未覆盖所选舷的船壳面积，请检查范围和图层。");
        cloth+=netCloth;fiber+=netFiber;resin+=netResin;
    }
    const bool calculated=issue.isEmpty()&&!rows.isEmpty();
    writeQuantity(totals_,0,0,uiText("净用量"));writeQuantity(totals_,1,0,uiText("含备料加成"));
    const double quantities[]{cloth,fiber,resin};
    for(int column=0;column<3;++column){
        writeQuantity(totals_,0,column+1,calculated?QVariant(quantities[column]):QVariant(QStringLiteral("—")));
        writeQuantity(totals_,1,column+1,calculated?QVariant(quantities[column]*factor):QVariant(QStringLiteral("—")));
    }
    writeQuantity(totals_,0,4,calculated?QVariant(fiber+resin):QVariant(QStringLiteral("—")));
    writeQuantity(totals_,1,4,QStringLiteral("—"));
    totals_->setFixedHeight(totals_->horizontalHeader()->sizeHint().height()+2*totals_->verticalHeader()->defaultSectionSize()+24);
    add_->setEnabled(available_&&!layerNumbers_.isEmpty()&&rows.size()<fs::MaximumLaminateRows);
    remove_->setEnabled(available_&&plies_->currentRow()>=0);
    plies_->setEditTriggers(available_?QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed|QAbstractItemView::AnyKeyPressed:QAbstractItemView::NoEditTriggers);
    waste_->setEnabled(available_);
    reload_->setEnabled(available_&&(draft!=savedPlan_||conflict));
    apply_->setEnabled(available_&&issue.isEmpty()&&!conflict&&draft!=savedPlan_);
    export_->setEnabled(available_&&!conflict&&draft==savedPlan_&&calculated);
    exportDrawings_->setEnabled(export_->isEnabled()&&hasRegion);
    refreshRegionControls();
    refreshPlyDetails();
    if(conflict)issue=uiText("船模中的铺层已更改。请还原表格，载入当前方案。");
    if(issue.isEmpty())message_->setMessage(rows.isEmpty()?QString{}:draft==savedPlan_?
        uiText("铺层方案已应用。"):uiText("铺层方案有未应用的修改。"),StudioMessageRole::Explanation);
    else message_->setMessage(issue,StudioMessageRole::Warning);
}

void LaminateDialog::applyPlan(){
    if(!apply_->isEnabled()||!snapshot_||!onApply)return;
    if(!onApply(*snapshot_,draftPlan()))message_->setMessage(uiText("船模状态已变化，请重试。"),StudioMessageRole::Warning);
}

void LaminateDialog::exportWorkbook(){
    if(!export_->isEnabled()||!snapshot_)return;
    const auto source=snapshot_;
    const QPointer<LaminateDialog> live(this);
    const QString path=studioSaveFile(this,uiText("导出材料清单"),uiText("玻璃钢材料清单.xlsx"),uiText("Excel 工作簿 (*.xlsx)"));
    if(!live||path.isEmpty())return;
    if(snapshot_!=source||!export_->isEnabled()){
        message_->setMessage(uiText("船模状态已变化，请重试。"),StudioMessageRole::Warning);return;
    }
    const spreadsheet::Rows basis{{uiText("参数"),uiText("数值")},{uiText("船模"),exportModelName(*source)},
        {uiText("文档修订号"),QString::number(source->revision)},
        {uiText("备料加成（%）"),waste_->value()}};
    const QString output=QFileInfo(path).suffix().isEmpty()?path+".xlsx":path;
    const auto error=spreadsheet::writeWorkbook(output,{{uiText("材料清单"),spreadsheet::tableRows(*results_,false,true)},
        {uiText("备料用量"),spreadsheet::tableRows(*stock_,false,true)},
        {uiText("合计"),spreadsheet::tableRows(*totals_,false,true)},
        {uiText("铺层方案"),spreadsheet::tableRows(*plies_,false,true)},{uiText("计算基准"),basis}});
    if(!error.isEmpty())message_->setMessage(error,StudioMessageRole::Warning);
    else message_->setMessage(uiText("材料清单已导出。"),StudioMessageRole::Feedback);
}

const fs::Layer* LaminateDialog::surfaceLayer(int number) const {
    const auto position=layersByNumber_.constFind(number);
    return snapshot_&&position!=layersByNumber_.cend()?&snapshot_->layers[*position]:nullptr;
}

QRectF LaminateDialog::layerProfile(int number){
    if(!layerProfiles_.contains(number)){
        const auto* layer=surfaceLayer(number);
        layerProfiles_.insert(number,layer?laminateLayerProfile(*snapshot_,*layer):QRectF());
    }
    return layerProfiles_.value(number);
}

double LaminateDialog::coverageArea(int number,const QJsonObject& region){
    if(region.isEmpty())return areaByNumber_.value(number);
    const auto* layer=surfaceLayer(number);
    if(!layer)return 0;
    auto& cache=regionAreas_[number];
    const QJsonObject coverage{{"outline",region["outline"]},{"side",region["side"]}};
    const auto key=QJsonDocument(coverage).toJson(QJsonDocument::Compact);
    if(const auto it=cache.constFind(key);it!=cache.cend())return *it;
    if(cache.size()>=2*fs::MaximumLaminateRows)cache.clear();
    const double area=laminateRegionArea(*snapshot_,*layer,layerProfile(number),region);
    cache.insert(key,area);
    return area;
}

QString LaminateDialog::coverageLabel(const QJsonObject& region) const {
    if(region.isEmpty())return uiText("整图层");
    const auto side=region["side"].toString();
    const QString label=side=="positive_y"?uiText("+Y 舷"):side=="negative_y"?uiText("−Y 舷"):uiText("两舷");
    return QString(uiText("局部 · %1 · %2°")).arg(label,QLocale().toString(region["angle"].toDouble(),'f',1));
}

void LaminateDialog::loadRegion(){
    regionRow_=plies_->currentRow();
    auto* cell=plies_->item(regionRow_,Coverage);
    const auto region=cell?cell->data(RegionRole).toJsonObject():QJsonObject();
    regionLayer_=cell?plies_->item(regionRow_,Layer)->data(LayerNumberRole).toInt():0;
    const QSignalBlocker blockSide(side_), blockAngle(angle_);
    side_->setCurrentIndex(std::max(0,side_->findData(region["side"].toString())));
    angle_->setValue(region["angle"].toDouble());
    outline_->setOutline(fs::laminateOutline(region),angle_->value(),!region.isEmpty());
    regionDirty_=false;
    refreshRegionControls();
}

void LaminateDialog::refreshPlyDetails(){
    const int row=plies_->currentRow();
    const auto* cover=plies_->item(row,Coverage);
    editRegion_->setEnabled(available_&&cover);
    for(auto [field,column]:std::initializer_list<std::pair<QDoubleSpinBox*,int>>{{count_,Count},{weight_,ArealWeight},{ratio_,ResinRatio}}){
        const QSignalBlocker block(field);
        const auto* item=plies_->item(row,column);
        field->setEnabled(available_&&item);
        if(item)field->setValue(item->data(Qt::EditRole).toDouble());
        if(!item)field->clear();
    }
    const auto* layerCell=plies_->item(row,Layer);
    const int number=layerCell?layerCell->data(LayerNumberRole).toInt():-1;
    const auto* layer=layerCell?surfaceLayer(number):nullptr;
    const auto region=cover?cover->data(RegionRole).toJsonObject():QJsonObject();
    if(quantities_->currentWidget()==planPage_){
        preview_->setSurface(snapshot_,layer,layer?layerProfile(number):QRectF{},region.value("side").toString("both"));
        preview_->setOutline(fs::laminateOutline(region),region.value("angle").toDouble(),!region.isEmpty());
    }
}

void LaminateDialog::refreshRegionControls(){
    if(quantities_->currentWidget()!=regionPage_)return;
    const auto* cell=plies_->item(regionRow_,Coverage);
    const auto* layer=cell?surfaceLayer(regionLayer_):nullptr;
    const auto bounds=layer?layerProfile(regionLayer_):QRectF();
    const bool canDraw=available_&&!bounds.isEmpty();
    outline_->setSurface(snapshot_,layer,bounds,side_->currentData().toString());
    outline_->setEnabled(canDraw);
    side_->setEnabled(canDraw);angle_->setEnabled(canDraw);
    undoOutline_->setEnabled(canDraw&&!outline_->outline().isEmpty());
    clearOutline_->setEnabled(canDraw&&!outline_->outline().isEmpty());
    useRegion_->setEnabled(canDraw&&regionDirty_&&outline_->outline().size()>=3);
    useLayer_->setEnabled(available_&&cell&&!cell->data(RegionRole).toJsonObject().isEmpty());
    regionHint_->setText(!cell?uiText("先在表格中选中一组铺层。"):
        bounds.isEmpty()?uiText("所选图层没有可绘制的侧视范围。"):
        uiText("单击加点，拖动调整轮廓。"));
}

void LaminateDialog::setRegion(QJsonObject region){
    auto* item=plies_->item(regionRow_,Coverage);
    if(!available_||!item)return;
    if(!region.isEmpty()&&coverageArea(regionLayer_,region)<=0){
        message_->setMessage(uiText("局部轮廓未覆盖所选舷的船壳面积，请检查范围和图层。"),StudioMessageRole::Warning);return;
    }
    {
        const QSignalBlocker block(plies_);
        item->setData(RegionRole,region);
        item->setText(coverageLabel(region));
        auto* layer=plies_->item(regionRow_,Layer);
        layer->setToolTip(region.isEmpty()?QString():uiText("更换图层前，请先选择「使用整图层」。"));
    }
    quantities_->setCurrentWidget(planPage_);
    loadRegion();
    refreshResults();
}

void LaminateDialog::exportDrawings(){
    if(!exportDrawings_->isEnabled()||!snapshot_)return;
    const auto source=snapshot_;
    const QPointer<LaminateDialog> live(this);
    const QString path=studioSaveFile(this,uiText("导出铺层图"),uiText("玻璃钢铺层图.pdf"),uiText("PDF 文件 (*.pdf)"));
    if(!live||path.isEmpty())return;
    if(snapshot_!=source||!exportDrawings_->isEnabled()){
        message_->setMessage(uiText("船模状态已变化，请重试。"),StudioMessageRole::Warning);return;
    }
    QSaveFile file(QFileInfo(path).suffix().isEmpty()?path+".pdf":path);
    bool ok=file.open(QIODevice::WriteOnly);
    if(ok){
        QPdfWriter pdf(&file);
        pdf.setResolution(144);
        pdf.setPageLayout(QPageLayout(QPageSize(QPageSize::A4),QPageLayout::Landscape,QMarginsF(16,16,16,16)));
        pdf.setTitle(uiText("玻璃钢铺层图"));
        QPainter painter;
        ok=painter.begin(&pdf);
        if(ok){
            const auto page=QRectF(pdf.pageLayout().paintRectPixels(pdf.resolution()));
            const auto baseFont=painter.font();
            QFont titleFont=baseFont;
            titleFont.setPointSize(18);
            titleFont.setBold(true);
            const auto plies=savedPlan_["plies"].toArray();
            bool first=true;
            LaminateRegionView preview;
            for(int index=0;index<plies.size();++index){
                const auto ply=plies[index].toObject(), region=ply["region"].toObject();
                if(region.isEmpty())continue;
                if(!first&&!pdf.newPage()){ok=false;break;}
                first=false;
                const int number=ply["layer"].toInt();
                qreal y=0;
                const auto drawLine=[&](const QString& text){
                    const int flags=Qt::AlignLeft|Qt::AlignTop|Qt::TextWrapAnywhere;
                    const QRectF box(0,y,page.width(),page.height()-y);
                    const auto bounds=painter.boundingRect(box,flags,text);
                    painter.drawText(box,flags,text);
                    y+=bounds.height()+18;
                };
                painter.setFont(titleFont);drawLine(uiText("玻璃钢铺层图"));
                painter.setFont(baseFont);
                drawLine(QString(uiText("%1 · 文档修订 %2")).arg(exportModelName(*source),QString::number(source->revision)));
                drawLine(QString(uiText("铺层 %1 · %2 · %3 层 · %4")).arg(index+1).arg(ply["material"].toString())
                         .arg(ply["count"].toInt()).arg(layerLabel(number)));
                drawLine(QString(uiText("%1 · 覆盖面积 %2 m²")).arg(coverageLabel(region),QLocale().toString(coverageArea(number,region),'f',3)));
                preview.setSurface(source,surfaceLayer(number),layerProfile(number),region["side"].toString());
                preview.setOutline(fs::laminateOutline(region),region["angle"].toDouble(),true);
                preview.draw(painter,QRectF(10,y+20,page.width()-20,std::max(0.,page.height()-y-95)));
                y=page.height()-45;
                drawLine(uiText("侧视定位图 · 水平 +X · 竖直 +Z · 方向角由 +X 逆时针量取"));
            }
            ok=painter.end()&&ok;
        }
    }
    if(ok)ok=file.commit();
    message_->setMessage(ok?uiText("铺层图已导出。"):uiText("无法导出铺层图。"),ok?StudioMessageRole::Feedback:StudioMessageRole::Warning);
}
