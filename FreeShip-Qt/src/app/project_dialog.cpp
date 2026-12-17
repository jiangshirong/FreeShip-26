#include "app/ui_language.h"
#include "app/studio_theme.h"
#include "project_dialog.h"
#include "modeling_unit_choice.h"
#include "studio_ui.h"
#include "studio_sliding_choice.h"
#include "core/principal_dimensions.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDynamicPropertyChangeEvent>
#include <QTimer>
#include <QFormLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <cmath>
#include <limits>
#include <utility>

namespace {
constexpr double Foot = 0.3048;
constexpr double DensityFactor = 1000.0 * Foot * Foot * Foot / 0.45359237;
constexpr int PerpendicularApplyDelay = 180;
constexpr const char* Perpendiculars[]{"aft_perpendicular","forward_perpendicular"};
bool perpendicularField(const QString& field){
    return field==Perpendiculars[0]||field==Perpendiculars[1];
}
enum class Quantity { None, Length, Density };
QJsonObject projectValues(const fs::ModelSnapshot& snapshot){
    QJsonObject values{{"name",snapshot.name},{"designer",snapshot.designer},{"comment",snapshot.comment},{"created_by",snapshot.createdBy},
        {"units",snapshot.units},{"length",snapshot.length},{"beam",snapshot.beam},{"draft",snapshot.draft},{"water_density",snapshot.waterDensity},
        {"appendage_coefficient",snapshot.appendageCoefficient},{"split_section_location",snapshot.splitSectionLocation},
        {"use_default_split_section_location",snapshot.useDefaultSplitSectionLocation},{"simplify_intersections",snapshot.simplifyIntersections},
        {"precision",snapshot.precision},
        {"coefficient_basis",snapshot.coefficientBasis},{"arrangement",snapshot.arrangement}};
    values["principal_dimensions"]=snapshot.principalDimensions;
    values["has_perpendiculars"]=snapshot.principalDimensions.contains("aft_perpendicular_m");
    values["has_moulded_depth"]=snapshot.principalDimensions.contains("moulded_depth_m");
    for(const auto* key:{"aft_perpendicular","forward_perpendicular","length_between_perpendiculars","moulded_depth"})
        values[key]=snapshot.principalDimensions[QString(key)+"_m"].toDouble()/(snapshot.units=="imperial"?Foot:1.);
    return values;
}
double factor(Quantity quantity, const QString& units) {
    if (units != "imperial") return 1;
    return quantity == Quantity::Length ? 1 / Foot : quantity == Quantity::Density ? DensityFactor : 1;
}
class NumberEditor final : public QDoubleSpinBox {
protected:
    QString textFromValue(double value) const override {
        QString text = QDoubleSpinBox::textFromValue(value);
        if (text.contains(locale().decimalPoint())) {
            while (text.endsWith('0')) text.chop(1);
            if (text.endsWith(locale().decimalPoint())) text.chop(locale().decimalPoint().size());
        }
        return text;
    }
};

}

struct ProjectDialog::State {
    struct Number {
        NumberEditor* widget = nullptr;
        Quantity quantity = Quantity::None;
        double original = 0, metricDraft = 0;
        bool edited = false;
    };
    QJsonObject original;
    QString document;
    quint64 revision=0;
    QHash<QString, QWidget*> editors;
    QHash<QString, QString> displayedText;
    QHash<QString, Number> numbers;
    QHash<QString, QWidget*> numberLabels;
    QString initialUnits, units;
    ModelingLengthUnit displayUnit;
    QComboBox *unitBox = nullptr, *coefficientBasis = nullptr;
    StudioSlidingChoice* precision = nullptr;
    QCheckBox* defaultSplit = nullptr;
    QCheckBox *perpendiculars = nullptr, *depth = nullptr;
    QDoubleSpinBox* minimumGap = nullptr;
    double minimumGapMm=0.;
    StudioMessage* error = nullptr;
    QTabWidget* tabs = nullptr;
    QTimer* apply = nullptr;
    StudioMessage* waiting = nullptr;
    QJsonObject submittedPerpendiculars;
    bool resumePerpendicularEdits=false, closeAfterApply=false;
    bool editingEnabled = true;
    bool loading = true, splitWasDefault = true, manualSplitInitialized = false;
};

ProjectDialog::ProjectDialog(const fs::ModelSnapshot& snapshot, QWidget* parent)
    : QDialog(parent), state_(std::make_unique<State>()) {
    setWindowTitle(uiText("工程设置"));
    setStudioWindowIcon(this,"ProjectSettings");
    resize(960, 720);
    setMinimumSize(500, 360);

    auto& s = *state_;
    s.initialUnits = s.units = snapshot.units;
    s.displayUnit = modelingLengthUnit(s.units);
    s.original=projectValues(snapshot);s.document=snapshot.documentId;s.revision=snapshot.revision;
    auto* layout = new QVBoxLayout(this);
    auto* tabs = new QTabWidget;
    s.tabs=tabs;
    layout->addWidget(tabs, 1);
    auto page = [tabs](const QString& title) {
        auto* widget = new QWidget;
        auto* column = new QVBoxLayout(widget);
        column->setContentsMargins(0, 0, 0, 0);
        auto* form = new QFormLayout;
        column->addLayout(form);
        column->addStretch();
        form->setContentsMargins(18, 18, 18, 18);
        form->setVerticalSpacing(14);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        auto* scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setWidget(widget);
        tabs->addTab(scroll, title);
        return form;
    };
    auto bind = [&s](const QString& field, QWidget* editor) {
        editor->setProperty("modelField", field);
        editor->setObjectName("project_" + field);
        s.editors.insert(field, editor);
    };
    auto* general = page(uiText("常规"));
    for (const auto& item : {qMakePair(QString("name"), QString(uiText("工程名称"))), qMakePair(QString("designer"), QString(uiText("设计者"))), qMakePair(QString("created_by"), QString(uiText("文件创建者")))}) {
        auto* editor = new QLineEdit;
        editor->setMaxLength(std::numeric_limits<int>::max()); editor->setText(s.original[item.first].toString());
        bind(item.first, editor); general->addRow(item.second, editor);
        s.displayedText.insert(item.first, editor->text());
    }
    auto* comment = new QPlainTextEdit(snapshot.comment);
    comment->setMinimumHeight(96); comment->setMaximumHeight(150);
    bind("comment", comment); general->addRow(uiText("备注"), comment);
    // Qt normalizes line endings and paragraph separators for display. An
    // untouched text control must not rewrite the original file's text.
    s.displayedText.insert("comment", comment->toPlainText());
    auto* dimensions = page(uiText("主尺度"));
    dimensions->setProperty("studio_numeric_compact",true);
    auto* hydrostatics = page(uiText("静水力"));
    s.unitBox = new StudioOptionButtons;
    fillModelingUnitChoices(s.unitBox,s.units);
    bind("units", s.unitBox); general->addRow(uiText("单位"), s.unitBox);
    auto addNumber = [&](QFormLayout* form, const QString& field, const QString& label, Quantity quantity, double minimum) {
        auto* editor = new NumberEditor;
        editor->setRange(minimum, 1e9); editor->setDecimals(12); editor->setSingleStep(0.01); editor->setKeyboardTracking(false);
        const double value = s.original[field].toDouble();
        s.numbers.insert(field, {editor, quantity, value, value / factor(quantity, s.units), false});
        editor->setValue(value); bind(field, editor); form->addRow(label, editor);
        s.numberLabels.insert(field,form->labelForField(editor));
        const bool optionalDimension = perpendicularField(field)||
            field=="length_between_perpendiculars"||field=="moulded_depth";
        if (optionalDimension)
            setStudioStyle(s.numberLabels[field],"QLabel:disabled {color:#7b8581;}");
        connect(editor, &QDoubleSpinBox::valueChanged, this, [this, field](double value) {
            auto& state = *state_;
            if (state.loading) return;
            auto& number = state.numbers[field];
            number.edited = true;
            const double stored=number.quantity==Quantity::Length?state.displayUnit.model(value):value;
            number.metricDraft = stored / factor(number.quantity, state.units);
            if (field == "split_section_location") state.manualSplitInitialized = true;
            if (field == "length") updateSplitState();
        });
    };
    addNumber(dimensions, "length", uiText("船长"), Quantity::Length, 0);
    addNumber(dimensions, "beam", uiText("型宽"), Quantity::Length, 0);
    addNumber(dimensions, "draft", uiText("设计吃水"), Quantity::Length, 0);
    s.perpendiculars=new QCheckBox(uiText("设置艏艉垂线"));bind("has_perpendiculars",s.perpendiculars);
    s.perpendiculars->setChecked(s.original["has_perpendiculars"].toBool());dimensions->addRow(s.perpendiculars);
    addNumber(dimensions,"aft_perpendicular",uiText("艉垂线 X"),Quantity::Length,-1e9);
    addNumber(dimensions,"forward_perpendicular",uiText("艏垂线 X"),Quantity::Length,-1e9);
    addNumber(dimensions,"length_between_perpendiculars",uiText("垂线间长 LPP"),Quantity::Length,0);
    s.numbers["length_between_perpendiculars"].widget->setReadOnly(true);
    s.numbers["length_between_perpendiculars"].widget->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s.depth=new QCheckBox(uiText("设置型深"));bind("has_moulded_depth",s.depth);
    s.depth->setChecked(s.original["has_moulded_depth"].toBool());dimensions->addRow(s.depth);
    addNumber(dimensions,"moulded_depth",uiText("型深 D"),Quantity::Length,0);
    for(const auto* key:{"aft_perpendicular","forward_perpendicular"})
        connect(s.numbers[key].widget,&QDoubleSpinBox::valueChanged,this,[this]{updatePrincipalState();});
    connect(s.perpendiculars,&QCheckBox::toggled,this,[this]{updatePrincipalState();});
    connect(s.depth,&QCheckBox::toggled,this,[this]{updatePrincipalState();});
    addNumber(hydrostatics, "water_density", uiText("水密度"), Quantity::Density, 0);
    addNumber(hydrostatics, "appendage_coefficient", uiText("附体系数"), Quantity::None, 0);

    s.precision = new StudioSlidingChoice({"低", "中", "高", "很高"});
    s.precision->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Fixed);
    bindUiText(s.precision,"accessibleName","细分精度");
    s.precision->setCurrentIndex(snapshot.precision);
    bind("precision", s.precision); general->addRow(uiText("细分精度"), s.precision);
    auto addCheck = [&](QFormLayout* form, const QString& field, const QString& label) {
        auto* box = new QCheckBox(label);
        box->setChecked(s.original[field].toBool()); bind(field, box); form->addRow(box); return box;
    };
    s.coefficientBasis=new StudioOptionButtons;
    addUiItems(s.coefficientBasis,{"工程设置中的主尺度","实际水下船体尺度"});
    s.coefficientBasis->setCurrentIndex(snapshot.coefficientBasis);
    bind("coefficient_basis",s.coefficientBasis);hydrostatics->addRow(uiText("系数计算依据"),s.coefficientBasis);
    s.defaultSplit = addCheck(dimensions, "use_default_split_section_location", uiText("横剖视图分界取船长中点"));
    s.splitWasDefault = snapshot.useDefaultSplitSectionLocation;
    s.manualSplitInitialized = !snapshot.useDefaultSplitSectionLocation;
    addNumber(dimensions, "split_section_location", uiText("横剖视图分界位置"), Quantity::Length, -1e9);
    auto* alignBaseline=new QPushButton(studioIcon("Move"),uiText("将船底移至基线（Z = 0）"));
    alignBaseline->setAutoDefault(false);
    alignBaseline->setToolTip(uiText("整体平移船体、参考曲线和剖面，吃水保持不变。含锁定点或约束点时须先解除限制。"));
    bind("align_to_baseline",alignBaseline);auto* actions=new QHBoxLayout;
    actions->addWidget(alignBaseline);actions->addStretch();
    dimensions->addRow(actions);
    connect(alignBaseline,&QPushButton::clicked,this,[this]{applyChanges(true);});
    addCheck(general, "simplify_intersections", uiText("简化交线"));
    s.minimumGap=new QDoubleSpinBox;
    s.minimumGap->setDecimals(3);
    s.minimumGapMm=snapshot.arrangement["minimum_gap_mm"].toDouble();
    connect(s.minimumGap,&QDoubleSpinBox::valueChanged,this,[this](double shown){
        auto& s=*state_;
        if(!s.loading)s.minimumGapMm=shown*s.minimumGap->property("mmPerUnit").toDouble();
    });
    bind("minimum_gap_mm",s.minimumGap);general->addRow(uiText("全船最小间距"),s.minimumGap);
    connect(s.unitBox, &QComboBox::currentIndexChanged, this, [this] { switchUnits(state_->unitBox->currentData().toString()); });
    connect(s.defaultSplit, &QCheckBox::toggled, this, &ProjectDialog::updateSplitState);
    s.error = new StudioMessage(StudioMessageRole::Warning);s.error->setObjectName("ProjectWarning");layout->addWidget(s.error);
    s.waiting=new StudioMessage(StudioMessageRole::Feedback,uiText("正在应用上一项修改"));s.waiting->hide();layout->addWidget(s.waiting);
    s.apply=new QTimer(this);s.apply->setSingleShot(true);
    connect(s.apply,&QTimer::timeout,this,[this]{applyChanges();});
    const auto queue=[this]{scheduleApply();};
    s.precision->onChanged=queue;
    for(auto it=s.editors.cbegin();it!=s.editors.cend();++it){
        auto* widget=it.value();
        if(auto* box=qobject_cast<QCheckBox*>(widget))connect(box,&QCheckBox::toggled,this,queue);
        else if(auto* combo=qobject_cast<QComboBox*>(widget))connect(combo,&QComboBox::currentIndexChanged,this,queue);
        else if(auto* number=qobject_cast<QDoubleSpinBox*>(widget);number&&!number->isReadOnly()){
            const int delay=perpendicularField(it.key())?PerpendicularApplyDelay:0;
            connect(number,&QDoubleSpinBox::valueChanged,this,[this,delay]{scheduleApply(delay);});
        }
        else if(auto* number=qobject_cast<QSpinBox*>(widget))connect(number,&QSpinBox::valueChanged,this,queue);
        else if(auto* line=qobject_cast<QLineEdit*>(widget)){
            connect(line,&QLineEdit::editingFinished,this,queue);
        }else if(auto* text=qobject_cast<QPlainTextEdit*>(widget)){
            text->installEventFilter(this);
        }
    }
    s.minimumGap->setKeyboardTracking(false);
    s.loading = false;
    switchUnits(s.unitBox->currentData().toString());
}

ProjectDialog::~ProjectDialog() = default;
bool ProjectDialog::eventFilter(QObject* watched,QEvent* event){
    if(watched==state_->editors.value("comment")&&event->type()==QEvent::FocusOut)scheduleApply();
    return QDialog::eventFilter(watched,event);
}
void ProjectDialog::scheduleApply(int delay){
    auto& s=*state_;
    if(onApply&&!s.loading&&s.editingEnabled)s.apply->start(delay);
}
QWidget* ProjectDialog::fieldEditor(const QString& field) const { return state_->editors.value(field, nullptr); }
void ProjectDialog::setEditingEnabled(bool enabled){
    auto& s=*state_;
    s.editingEnabled=enabled;
    if(!enabled)s.apply->stop();
    const bool stepping=!s.submittedPerpendiculars.isEmpty();
    s.tabs->setEnabled(enabled||stepping);
    for(auto it=s.editors.cbegin();it!=s.editors.cend();++it){
        if(!perpendicularField(it.key())&&it.key()!="length_between_perpendiculars"&&it.key()!="moulded_depth")
            it.value()->setEnabled(enabled);
    }
    s.waiting->setVisible(!enabled&&!stepping);
    setProperty("project_waiting",!enabled);
    updateSplitState();
    updatePrincipalState();
    if(enabled&&std::exchange(s.closeAfterApply,false))QTimer::singleShot(0,this,[this]{reject();});
    else if(enabled&&std::exchange(s.resumePerpendicularEdits,false))scheduleApply(PerpendicularApplyDelay);
}
bool ProjectDialog::matchesDocument(const fs::ModelSnapshot& snapshot)const{return snapshot.documentId==state_->document;}
bool ProjectDialog::matchesRevision(const fs::ModelSnapshot& snapshot)const{return matchesDocument(snapshot)&&snapshot.revision==state_->revision;}
void ProjectDialog::refreshSnapshot(const fs::ModelSnapshot& snapshot){
    auto& s=*state_;s.apply->stop();
    const auto submitted=std::exchange(s.submittedPerpendiculars,{});
    QHash<QString,double> newer;
    if(!submitted.isEmpty()&&snapshot.revision>s.revision){
        for(const auto* field:Perpendiculars){
            auto& number=s.numbers[field];
            number.widget->interpretText();
            if(number.edited&&number.metricDraft!=submitted.value(QString(field)+"_m").toDouble())
                newer.insert(field,number.metricDraft);
        }
    }
    s.resumePerpendicularEdits=!newer.isEmpty();
    s.loading=true;s.original=projectValues(snapshot);s.document=snapshot.documentId;s.revision=snapshot.revision;s.initialUnits=s.units=snapshot.units;
    for(const auto& key:QStringList{"name","designer","created_by","comment"}){
        auto* editor=s.editors[key];const QSignalBlocker block(editor);const auto value=s.original[key].toString();
        if(auto* line=qobject_cast<QLineEdit*>(editor))line->setText(value);
        else if(auto* text=qobject_cast<QPlainTextEdit*>(editor))text->setPlainText(value);
        s.displayedText[key]=key=="comment"?static_cast<QPlainTextEdit*>(editor)->toPlainText():value;
    }
    for(auto it=s.numbers.begin();it!=s.numbers.end();++it){it->original=s.original[it.key()].toDouble();it->metricDraft=it->original/factor(it->quantity,s.units);it->edited=false;}
    for(auto it=newer.cbegin();it!=newer.cend();++it){auto& number=s.numbers[it.key()];number.metricDraft=it.value();number.edited=true;}
    for(auto it=s.editors.begin();it!=s.editors.end();++it)if(auto* box=qobject_cast<QCheckBox*>(it.value())){const QSignalBlocker block(box);box->setChecked(s.original[it.key()].toBool());}
    {const QSignalBlocker block(s.unitBox);s.unitBox->setCurrentIndex(s.unitBox->findData(modelingUnitChoice(s.units)));}
    s.precision->setCurrentIndex(snapshot.precision);
    {const QSignalBlocker block(s.coefficientBasis);s.coefficientBasis->setCurrentIndex(snapshot.coefficientBasis);}
    s.minimumGapMm=snapshot.arrangement["minimum_gap_mm"].toDouble();
    s.splitWasDefault=snapshot.useDefaultSplitSectionLocation;s.manualSplitInitialized=!s.splitWasDefault;s.error->hide();
    s.loading=false;switchUnits(s.unitBox->currentData().toString());
}

void ProjectDialog::refreshLengthUnit(){
    const auto choice=modelingUnitChoice(state_->units);
    const QSignalBlocker block(state_->unitBox);
    state_->unitBox->setCurrentIndex(state_->unitBox->findData(choice));
    switchUnits(choice);
}
void ProjectDialog::switchUnits(const QString& choice) {
    auto& s = *state_;
    if (choice != "metric" && choice != "metric-mm" && choice != "imperial") return;
    const auto units=choice=="imperial"?QStringLiteral("imperial"):QStringLiteral("metric");
    const auto displayUnit=modelingLengthForChoice(choice);
    // A shortcut can change units before a numeric editor loses focus.
    // Commit its text using the old units before replacing the display.
    if (units != s.units || displayUnit.symbol != s.displayUnit.symbol)
        for (auto it = s.numbers.begin(); it != s.numbers.end(); ++it) it->widget->interpretText();
    s.loading = true;
    s.units = units;
    s.displayUnit = displayUnit;
    {
        const QSignalBlocker block(s.minimumGap);
        const double mmPerUnit=units=="imperial"?304.8:1000./displayUnit.scale;
        s.minimumGap->setProperty("mmPerUnit",mmPerUnit);
        s.minimumGap->setSuffix(displayUnit.suffix());
        s.minimumGap->setRange(0,1.e7/mmPerUnit);
        s.minimumGap->setSingleStep(5./mmPerUnit);
        s.minimumGap->setValue(s.minimumGapMm/mmPerUnit);
    }
    for (auto it = s.numbers.begin(); it != s.numbers.end(); ++it) {
        auto& n = it.value();
        double value = n.edited ? n.metricDraft * factor(n.quantity, units) :
            n.original * factor(n.quantity, units) / factor(n.quantity, s.initialUnits);
        // The service stores converted quantities in the legacy Single type.
        // This is a display preview only; untouched values are never submitted.
        if (!n.edited && units != s.initialUnits && it.key()!="aft_perpendicular"&&it.key()!="forward_perpendicular"&&it.key()!="length_between_perpendiculars"&&it.key()!="moulded_depth") value = double(float(value));
        if (n.quantity == Quantity::Length) {
            const bool signedLength=it.key()=="split_section_location"||it.key()=="aft_perpendicular"||it.key()=="forward_perpendicular";
            n.widget->setRange(signedLength?s.displayUnit.display(-1e9):0.,s.displayUnit.display(1e9));
            n.widget->setSingleStep(s.displayUnit.display(.01));
            n.widget->setSuffix(s.displayUnit.suffix());
            value=s.displayUnit.display(value);
        }else if (n.quantity == Quantity::Density) n.widget->setSuffix(units == "imperial" ? " lb/ft³" : " t/m³");
        if(n.widget->value()!=value)n.widget->setValue(value);
    }
    s.loading = false;
    updateSplitState();
    updatePrincipalState();
}

void ProjectDialog::updatePrincipalState(){
    auto& s=*state_;if(!s.perpendiculars||!s.depth)return;
    const auto enable=[&](const char* key,bool selected){
        const bool stepping=!s.submittedPerpendiculars.isEmpty()&&
            (perpendicularField(key)||qstrcmp(key,"length_between_perpendiculars")==0);
        const bool enabled=(s.editingEnabled||stepping)&&selected;
        s.numbers[key].widget->setEnabled(enabled);
        s.numberLabels[key]->setEnabled(enabled);
    };
    for(const auto* key:{"aft_perpendicular","forward_perpendicular","length_between_perpendiculars"})
        enable(key,s.perpendiculars->isChecked());
    enable("moulded_depth",s.depth->isChecked());
    auto* length=s.numbers["length_between_perpendiculars"].widget;const QSignalBlocker block(length);
    length->setValue(std::max(0.,s.numbers["forward_perpendicular"].widget->value()-s.numbers["aft_perpendicular"].widget->value()));
}

QJsonObject ProjectDialog::principalDimensions()const{
    const auto& s=*state_;QJsonObject result;
    const auto metres=[&](const char* key){const auto& n=s.numbers[key];return n.edited?n.metricDraft:n.original/factor(n.quantity,s.initialUnits);};
    if(s.perpendiculars->isChecked()){
        const double aft=metres("aft_perpendicular"),fore=metres("forward_perpendicular");
        result["aft_perpendicular_m"]=aft;result["forward_perpendicular_m"]=fore;result["length_between_perpendiculars_m"]=fore-aft;
    }
    if(s.depth->isChecked())result["moulded_depth_m"]=metres("moulded_depth");
    return result;
}

void ProjectDialog::updateSplitState() {
    auto& s = *state_;
    if (!s.defaultSplit || !s.numbers.contains("split_section_location")) return;
    auto& split = s.numbers["split_section_location"];
    const bool automatic = s.defaultSplit->isChecked();
    const bool priorLoading = s.loading;
    s.loading = true;
    if (automatic) {
        const auto& length = s.numbers["length"];
        const double value = length.edited ? length.metricDraft * factor(length.quantity, s.units) :
            length.original * factor(length.quantity, s.units) / factor(length.quantity, s.initialUnits);
        split.widget->setValue(s.displayUnit.display(value) / 2);
    } else {
        if (s.splitWasDefault && !s.manualSplitInitialized) {
            split.metricDraft = s.displayUnit.model(split.widget->value()) / factor(Quantity::Length, s.units);
            s.manualSplitInitialized = true;
        }
        split.widget->setValue(s.displayUnit.display(split.metricDraft * factor(Quantity::Length, s.units)));
    }
    split.widget->setEnabled(s.editingEnabled&&!automatic);
    split.widget->setButtonSymbols(automatic ? QAbstractSpinBox::NoButtons : QAbstractSpinBox::UpDownArrows);
    s.splitWasDefault = automatic;
    s.loading = priorLoading;
}

QJsonObject ProjectDialog::changes() const {
    const auto& s = *state_;
    QJsonObject result;
    for (const auto field : {"name", "designer", "created_by"}) {
        const QString value = static_cast<QLineEdit*>(s.editors[field])->text();
        if (value != s.displayedText[field]) result.insert(field, value);
    }
    const auto comment = static_cast<QPlainTextEdit*>(s.editors["comment"])->toPlainText();
    if (comment != s.displayedText["comment"]) result.insert("comment", comment);
    if (s.units != s.initialUnits) result.insert("units", s.units);
    for (auto it = s.numbers.cbegin(); it != s.numbers.cend(); ++it) {
        const auto& n = it.value();
        if(it.key()=="aft_perpendicular"||it.key()=="forward_perpendicular"||it.key()=="length_between_perpendiculars"||it.key()=="moulded_depth")continue;
        if (it.key() == "split_section_location" && s.defaultSplit->isChecked()) continue;
        const bool needsManualSplit = it.key() == "split_section_location" &&
            s.original["use_default_split_section_location"].toBool() && !s.defaultSplit->isChecked();
        if (!n.edited && !needsManualSplit) continue;
        const double value = n.metricDraft * factor(n.quantity, s.units);
        const double expected = n.original * factor(n.quantity, s.units) / factor(n.quantity, s.initialUnits);
        if (needsManualSplit || float(value) != float(expected)) result.insert(it.key(), value);
    }
    for (const auto field : {"use_default_split_section_location", "simplify_intersections"}) {
        const bool value = static_cast<QCheckBox*>(s.editors[field])->isChecked();
        if (value != s.original[field].toBool()) result.insert(field, value);
    }
    if (s.precision->currentIndex() != s.original["precision"].toInt()) result.insert("precision", s.precision->currentIndex());
    if(s.coefficientBasis->currentIndex()!=s.original["coefficient_basis"].toInt())result["coefficient_basis"]=s.coefficientBasis->currentIndex();
    auto arrangement=s.original["arrangement"].toObject();
    const double gap=s.minimumGapMm;
    if(gap!=arrangement["minimum_gap_mm"].toDouble()){
        if(gap>0){arrangement["version"]=1;arrangement["minimum_gap_mm"]=gap;}
        else{
            arrangement.remove("minimum_gap_mm");
            if(arrangement.size()==1&&arrangement.contains("version"))arrangement={};
        }
        result["arrangement"]=arrangement;
    }
    const auto principal=principalDimensions();if(principal!=s.original["principal_dimensions"].toObject())result["principal_dimensions"]=principal;
    return result;
}

QString ProjectDialog::validationError() const {
    const auto& s = *state_;
    const auto edits = changes();
    try{fs::validatePrincipalDimensions(principalDimensions());}
    catch(const std::exception& ex){return uiText(QString::fromUtf8(ex.what()));}
    for (const auto field : {"name", "designer", "comment", "created_by"}) {
        if (!edits.contains(field)) continue;
        const QString text = edits[field].toString();
        if (text.contains(QChar(0))) return uiText("文字中不能包含空字符。");
        if (text.toUtf8().size() > 65536) return uiText("文字过长，请缩短名称或备注。");
    }
    for (auto it = s.numbers.cbegin(); it != s.numbers.cend(); ++it) {
        const auto& n = it.value();
        if(it.key()=="aft_perpendicular"||it.key()=="forward_perpendicular"||it.key()=="length_between_perpendiculars"||it.key()=="moulded_depth")continue;
        if (it.key() == "split_section_location" && s.defaultSplit->isChecked()) continue;
        if (!edits.contains(it.key()) && (s.units == s.initialUnits || n.quantity == Quantity::None)) continue;
        const double value = edits.contains(it.key()) ? edits[it.key()].toDouble() :
            n.original * factor(n.quantity, s.units) / factor(n.quantity, s.initialUnits);
        if (!std::isfinite(value) || std::abs(value) > 1e9 || (it.key() != "split_section_location" && value < 0)) return uiText("数值超出可用范围。");
    }
    return {};
}

void ProjectDialog::applyChanges(bool alignBaseline){
    auto& s=*state_;
    s.apply->stop();
    if(!onApply||!s.editingEnabled)return;
    for(auto& number:s.numbers)number.widget->interpretText();
    s.minimumGap->interpretText();
    s.apply->stop();
    const auto error=validationError();
    s.error->setMessage(error,StudioMessageRole::Warning);
    if(!error.isEmpty())return;
    if(s.units=="metric"&&onMetricDisplayUnit&&(s.displayUnit.scale==1000.)!=metricModelingInMillimetres()){
        const auto failure=onMetricDisplayUnit(s.displayUnit.symbol);
        if(!failure.isEmpty()){s.error->setMessage(failure,StudioMessageRole::Warning);return;}
    }
    auto patch=changes();
    if(alignBaseline)patch["align_to_baseline"]=true;
    if(patch.isEmpty())return;
    const auto previous=s.original["principal_dimensions"].toObject();
    const auto principal=patch.value("principal_dimensions").toObject();
    // This request changes only the two positions and their derived length.
    // The remaining fields still wait for the current revision to publish.
    if(patch.size()==1&&previous.contains("aft_perpendicular_m")&&principal.contains("aft_perpendicular_m")&&
       previous.value("moulded_depth_m")==principal.value("moulded_depth_m"))
        s.submittedPerpendiculars=principal;
    if(!onApply(patch))s.submittedPerpendiculars={};
}

void ProjectDialog::reject(){
    auto& s=*state_;
    if(!s.submittedPerpendiculars.isEmpty()){
        for(const auto* field:Perpendiculars)s.numbers[field].widget->interpretText();
        if(principalDimensions()!=s.submittedPerpendiculars){s.closeAfterApply=true;return;}
    }
    applyChanges();
    QDialog::reject();
}
