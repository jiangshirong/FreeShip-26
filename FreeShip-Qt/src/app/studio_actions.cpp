#include "studio_question.h"
#include "about_dialog.h"
#include "developer_mode.h"
#include "shortcuts_dialog.h"
#include "tutorial_dialog.h"
#include "update_controller.h"
#include "app/ui_language.h"
#include "core/model_checks.h"
#include "main_window.h"
#include "general_dialog.h"
#include "modeling_length_unit.h"
#include "point_coordinate_popup.h"
#include "mesh_details.h"
#include "render/hull_line_palette.h"
#include "studio_view_grid.h"
#include "section_dialog.h"
#include "station_template_dialog.h"
#include "station_comparison_dialog.h"
#include "move_section_preview.h"
#include <QDir>
#include <QFileInfo>
#include "history_shortcuts.h"
#include "layer_panel.h"
#include <QLineEdit>
#include "studio_ui.h"
#include "studio_table.h"
#include "layout_motion.h"
#include "data_motion.h"
#include "studio_caption.h"
#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDoubleValidator>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStatusBar>
#include <QSignalBlocker>
#include <QSettings>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace {
void showUniformCoordinates(QWidget* owner, QVector<fs::PointMove> points,
                            ModelingLengthUnit unit, bool hidden,
                            const std::function<bool(const QVector<fs::PointMove>&)>& commit) {
    constexpr auto dialogName = "UniformPointCoordinates";
    if (auto* previous = owner->findChild<QDialog*>(dialogName))
        previous->close();
    auto* dialog = new QDialog(owner);
    dialog->setObjectName(dialogName);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAttribute(Qt::WA_DontShowOnScreen, hidden);
    bindUiText(dialog, "windowTitle", "统一坐标");
    setStudioWindowIcon(dialog, "Point");

    auto* layout = new QVBoxLayout(dialog);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    static constexpr std::array<double fs::Vec3::*, 3> components{&fs::Vec3::x, &fs::Vec3::y, &fs::Vec3::z};
    std::array<QLineEdit*, 3> fields{};
    for (int axis = 0; axis < 3; ++axis) {
        const auto component = components[axis];
        const double first = points.first().position.*component;
        const bool common = std::all_of(points.cbegin(), points.cend(), [component, first](const auto& point) {
            return point.position.*component == first;
        });
        auto* field = new QLineEdit(dialog);
        field->setObjectName(QStringLiteral("UniformCoordinate") + QChar('X' + axis));
        auto* validator = new QDoubleValidator(unit.display(-1e9), unit.display(1e9), 12, field);
        validator->setNotation(QDoubleValidator::StandardNotation);
        validator->setLocale(field->locale());
        field->setValidator(validator);
        const auto refreshPlaceholder = [field, common, unit, first] {
            field->setPlaceholderText(common ? field->locale().toString(unit.display(first), 'f', 3)
                                             : QString{});
        };
        refreshPlaceholder();
        bindUiRefresh(field, refreshPlaceholder);
        form->addRow(QStringLiteral("%1 (%2)").arg(QChar('X' + axis)).arg(unit.symbol), field);
        fields[axis] = field;
    }
    auto* buttons = new QDialogButtonBox(dialog);
    auto* apply = buttons->addButton(QString{}, QDialogButtonBox::AcceptRole);
    apply->setObjectName("ApplyUniformCoordinates");
    bindUiText(apply, "text", "应用");
    apply->setDefault(true);
    apply->setEnabled(false);
    layout->addWidget(buttons);
    for (auto* field : fields)
        QObject::connect(field, &QLineEdit::textChanged, dialog, [fields, apply] {
            const bool entered = std::any_of(fields.begin(), fields.end(), [](auto* value) { return !value->text().isEmpty(); });
            const bool valid = std::all_of(fields.begin(), fields.end(), [](auto* value) {
                return value->text().isEmpty() || value->hasAcceptableInput();
            });
            apply->setEnabled(entered && valid);
        });
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [dialog, points, fields, unit, commit] {
        auto moves = points;
        for (int axis = 0; axis < 3; ++axis) {
            auto* field = fields[axis];
            if (field->text().isEmpty())
                continue;
            bool valid = false;
            const double parsed = field->validator()->locale().toDouble(field->text(), &valid);
            if (!field->hasAcceptableInput() || !valid)
                return;
            for (auto& move : moves)
                move.position.*components[axis] = unit.model(parsed);
        }
        if (commit(moves))
            dialog->accept();
    });
    showStudioDialog(*dialog);
    fields.front()->setFocus();
}

QIcon paletteSample(const fs::presentation::HullReviewPalette& palette) {
    QIcon icon;
    for (const int scale : {1,2,3}) {
        QPixmap image(16*scale,16*scale);
        image.setDevicePixelRatio(scale);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor::fromRgb(palette.lines.edge),.7));
        painter.setBrush(QColor::fromRgb(palette.canvas));
        painter.drawRoundedRect(QRectF(.6,.6,14.8,14.8),3,3);
        painter.setPen(QPen(QColor::fromRgb(palette.lines.section),1.2,Qt::SolidLine,Qt::RoundCap));
        painter.drawLine(QPointF(3.5,10.6),QPointF(12.5,10.6));
        painter.setPen(QPen(QColor::fromRgb(palette.lines.crease),1.6,Qt::SolidLine,Qt::RoundCap));
        painter.drawLine(QPointF(7.5,6.4),QPointF(8.8,6.4));
        painter.drawLine(QPointF(11.1,6.4),QPointF(12.5,6.4));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor::fromRgb(palette.points.regular));
        painter.drawEllipse(QPointF(4.5,6.4),1.45,1.45);
        painter.end();
        icon.addPixmap(image);
    }
    return icon;
}

using DisplayFlag=bool fs::ModelSnapshot::*;
const QHash<QString,DisplayFlag> DisplayFlags{
    {"both_sides",&fs::ModelSnapshot::bothSides},
    {"show_curvature",&fs::ModelSnapshot::showCurvature},
    {"show_control_curves",&fs::ModelSnapshot::showControlCurves},
    {"show_flowlines",&fs::ModelSnapshot::showFlowlines},
    {"show_normals",&fs::ModelSnapshot::showNormals},
    {"show_markers",&fs::ModelSnapshot::showMarkers}
};
bool hasDisplayData(const fs::ModelSnapshot* model,const QString& key){
    if(!model)return false;
    if(key=="show_markers")return !model->markers.isEmpty();
    if(key=="show_flowlines")return !model->flowlines.isEmpty();
    if(key=="show_control_curves")return !model->controlCurves.isEmpty();
    if(key=="show_normals")return !model->faces.isEmpty();
    if(key=="show_curvature"||key=="curvature_scale")return !model->controlCurves.isEmpty()||!model->sections.isEmpty();
    return !model->points.isEmpty();
}
QJsonValue displaySetting(const fs::ModelSnapshot& model,const QString& key){
    if(key=="curvature_scale")return model.curvatureScale;
    const auto flag=DisplayFlags.value(key);
    return flag?QJsonValue(model.*flag):QJsonValue{};
}
void applyDisplaySettings(fs::ModelSnapshot& preview,const QJsonObject& changes){
    for(auto item=changes.begin();item!=changes.end();++item){
        if(item.key()=="curvature_scale")preview.curvatureScale=item.value().toDouble();
        else if(const auto flag=DisplayFlags.value(item.key()))preview.*flag=item.value().toBool();
    }
}

QJsonArray ids(const QSet<fs::EntityId>& values) {
    auto ordered=values.values();std::sort(ordered.begin(),ordered.end());
    QJsonArray result;for(auto id:ordered)result.append(double(id));return result;
}
fs::EntityId chooseLayer(const fs::ModelSnapshot& model,QWidget* parent,const QString& title,bool hidden,const char* operation) {
    QDialog dialog(parent);setStudioWindowIcon(&dialog,"Layers");dialog.setWindowTitle(title);
    dialog.setProperty("modeling_operation",QString::fromLatin1(operation));
    dialog.setAttribute(Qt::WA_DontShowOnScreen,hidden);
    auto* layout=new QVBoxLayout(&dialog);auto* field=new QComboBox;
    for(const auto& layer:model.layers)field->addItem(layerDisplayName(layer),QVariant::fromValue(layer.id));
    layout->addWidget(field);auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);layout->addWidget(buttons);
    return runStudioDialog(dialog)==QDialog::Accepted?field->currentData().toULongLong():0;
}
}
bool MainWindow::canEditDisplay() const {
    return session_.ready()&&(!session_.busy()||!submittedDisplay_.isEmpty());
}
void MainWindow::loadDisplayDefaults(){
    restoredDisplay_={};
    if(!preferencesStore_)return;
    QSettings store(preferencesStore_->filename()+".views.ini",QSettings::IniFormat);
    store.beginGroup("visibility");
    for(const auto& key:store.childKeys()){
        const auto value=store.value(key);
        if(DisplayFlags.contains(key))restoredDisplay_[key]=value.toBool();
        else if(key=="curvature_scale"){
            const double scale=value.toDouble();
            if(scale>=1e-9 && scale<=1e9)restoredDisplay_[key]=scale;
        }
    }
}
void MainWindow::rememberDisplayChanges(const QJsonObject& changes){
    if(!preferencesStore_)return;
    QSettings store(preferencesStore_->filename()+".views.ini",QSettings::IniFormat);
    store.beginGroup("visibility");
    for(auto it=changes.begin();it!=changes.end();++it){
        store.setValue(it.key(),it.value().toVariant());
        // Subsequent edits and undo in this document follow its live snapshot.
        restoredDisplay_.remove(it.key());
    }
}
std::shared_ptr<const fs::ModelSnapshot> MainWindow::withDisplayDefaults(std::shared_ptr<const fs::ModelSnapshot> model)const{
    if(model)for(auto it=restoredDisplay_.begin();it!=restoredDisplay_.end();++it){
        if(displaySetting(*model,it.key())==it.value())continue;
        auto shown=std::make_shared<fs::ModelSnapshot>(*model);
        applyDisplaySettings(*shown,restoredDisplay_);
        return shown;
    }
    return model;
}
std::shared_ptr<const fs::ModelSnapshot> MainWindow::displayModel() const {
    const auto model=withDisplayDefaults(session_.model());
    if(!model||displayDocument_!=model->documentId||(submittedDisplay_.isEmpty()&&queuedDisplay_.isEmpty()))
        return model;
    // The vectors are implicitly shared. Only these display fields differ from
    // the authoritative snapshot used to validate edits and revisions.
    auto preview=std::make_shared<fs::ModelSnapshot>(*model);
    applyDisplaySettings(*preview,submittedDisplay_);
    applyDisplaySettings(*preview,queuedDisplay_);
    return preview;
}
void MainWindow::bindDisplayToggle(QAction* action) {
    const auto key=action->property("operation").toString();
    action->setCheckable(true);
    displayToggles_.append(action);
    connect(action,&QAction::triggered,this,[this,key](bool checked){requestDisplayChange(key,checked);});
}
void MainWindow::requestDisplayChange(const QString& key,const QJsonValue& value) {
    if(!canEditDisplay()||!hasDisplayData(session_.model().get(),key))return;
    displayDocument_=session_.model()->documentId;
    queuedDisplay_.insert(key,value);
    if(session_.busy())updateDisplayControls();
    else submitDisplayChanges();
}
void MainWindow::submitDisplayChanges() {
    const auto model=session_.model();
    if(!session_.ready()||displayDocument_!=model->documentId){
        clearDisplayChanges();
        return;
    }
    if(session_.busy())return;
    auto changes=std::exchange(queuedDisplay_,{});
    for(auto it=changes.begin();it!=changes.end();){
        if(it.value()==displaySetting(*model,it.key())){
            rememberDisplayChanges({{it.key(),it.value()}});
            it=changes.erase(it);
        }
        else ++it;
    }
    if(changes.isEmpty()){
        clearDisplayChanges();
        return;
    }
    submittedDisplay_=std::move(changes);
    if(!session_.editDisplay(submittedDisplay_))clearDisplayChanges();
}
void MainWindow::clearDisplayChanges() {
    submittedDisplay_={};
    queuedDisplay_={};
    displayDocument_.clear();
    updateDisplayControls();
}
void MainWindow::updateDisplayControls() {
    const auto model=displayModel();
    const bool enabled=canEditDisplay();
    for(auto* toggle:displayToggles_){
        const auto key=toggle->property("operation").toString();
        const bool placingFlowlines=key=="show_flowlines"&&addFlow_&&addFlow_->isChecked();
        toggle->setEnabled(enabled&&!placingFlowlines&&hasDisplayData(model.get(),key));
        toggle->setChecked(model&&displaySetting(*model,key).toBool());
    }
    for(auto* action:findChildren<QAction*>()){
        const auto operation=action->property("operation").toString();
        if(operation=="section_visibility"){
            const int kind=action->property("section_kind").toInt();
            action->setEnabled(model&&std::any_of(model->sections.cbegin(),model->sections.cend(),[kind](const auto& section){return section.kind==kind;}));
        }else if(operation=="curvature_menu")action->setEnabled(hasDisplayData(model.get(),"show_curvature"));
        else if(operation=="hydro_display_menu")action->setEnabled(bool(model));
        else if(const auto feature=action->property("hydro_display_feature");feature.isValid()){
            action->setEnabled(model&&session_.ready()&&!session_.busy());
            action->setChecked(model&&model->hydroFeatures[feature.toInt()]);
        }
    }
    const bool canScale=enabled&&hasDisplayData(model.get(),"curvature_scale")&&model->showCurvature;
    if(increaseCurvature_)increaseCurvature_->setEnabled(canScale&&model->curvatureScale*1.1<=1e9);
    if(decreaseCurvature_)decreaseCurvature_->setEnabled(canScale);
    // An opening view can already show a first frame while the session has no
    // committed model. Keep the saved visibility used to prepare that frame.
    if(model&&model->documentId==shownDocument_)
        for(auto* view:views_)view->setDisplayPreview(model);
}
void MainWindow::buildStudioShell() {
    auto action=[this](const QString& text,const QString& icon,const QString& operation={}) {
        auto* a=new QAction(studioIcon(icon),text,this);a->setObjectName("Studio"+icon);
        if(!operation.isEmpty())a->setProperty("operation",operation);
        static const QSet<QString> windows{"add_face","assign_layer","delete","layer_properties","object_properties",
            "translate","scale","rotate","extrude","mirror",
            "model_check","compare_models","develop_plates","sections","lines_window","shortcut_guide","tutorial"};
        if(windows.contains(operation)||operation.startsWith("hydro_")||operation.startsWith("performance_"))
            a->setProperty("studio_opens_dialog",true);
        addAction(a);return a;
    };
    auto group=[&](const QString& source,const QString& icon,QMenu*& menu,const QString& context=QString{}) {
        auto* a=action({},icon);
        menu=new QMenu(this);
        bindUiText(a,"text",source,context);
        bindUiText(menu,"title",source,context);
        a->setMenu(menu);
        return a;
    };
    auto* root=primaryMenu_;
    root->insertAction(open_,preferencesAction_);
    for(auto* child:root->actions())addAction(child);
    menuBar()->hide();auto* menu=action(uiText("菜单"),"Menu");menu->setMenu(root);
    open_->setIcon(studioIcon("Open"));save_->setIcon(studioIcon("Save"));
    QMenu *pointMenu,*edgeMenu,*faceMenu,*visibilityMenu;
    auto* edges=group("边","Edge",edgeMenu);auto* faces=group("面","Face",faceMenu);
    auto* points=group("点","Point",pointMenu);
    auto* visibility=group("视图","Observe",visibilityMenu);
    auto* transformChoices=new QActionGroup(this);
    struct ToolChoice {HullTransform tool;const char* label;const char* icon;const char* operation;};
    for(const auto& choice:{ToolChoice{HullTransform::Move,"移动","Move","gizmo_move"},
                           ToolChoice{HullTransform::Rotate,"旋转","RotateCW","gizmo_rotate"},
                           ToolChoice{HullTransform::Scale,"缩放","Scale","gizmo_scale"},
                           ToolChoice{HullTransform::RotateMidship,"绕船中旋转","RotateCW","gizmo_rotate_midship"}}){
        auto* mode=action(uiText(choice.label),choice.icon,choice.operation);
        mode->setObjectName(choice.tool==HullTransform::RotateMidship?"StudioTransformRotateMidship":
                            "StudioTransform"+QString::fromLatin1(choice.icon));
        bindUiText(mode,"text",choice.label);
        mode->setCheckable(true);
        mode->setChecked(choice.tool==HullTransform::Move);
        transformChoices->addAction(mode);
        connect(mode,&QAction::triggered,this,[this,tool=choice.tool]{
            for(auto* view:views_)view->setTransformTool(tool);
            if(stationCanvas_)stationCanvas_->setTransformTool(tool);
        });
    }
    for(const auto& [label,operation]:QList<QPair<QString,QString>>{{"全选点","select_all"},{"反选点","invert_selection"}}){
        auto* command=action(uiText(label),"SelectAll",operation);
        bindUiText(command,"text",label);
        pointMenu->addAction(command);modelingActions_.append(command);
        connect(command,&QAction::triggered,this,[this,operation]{modelingAction(operation);});
    }
    pointMenu->addSeparator();
    addCurve_=action(uiText("由所选边生成控制曲线"),"NewCurve","create_control_curve");edgeMenu->addAction(addCurve_);
    connect(addCurve_,&QAction::triggered,this,[this]{session_.editAuxiliary("create_control",{{"ids",ids(entitySelection_)}});});
    placePoint_=action(uiText("放置控制点"),"Point","place_point");placePoint_->setCheckable(true);pointMenu->addAction(placePoint_);
    connect(placePoint_,&QAction::triggered,this,[this](bool enabled){if(enabled)beginPointPlacement();else endPointPlacement();});
    lock_=action(uiText("锁定所选点"),"Lock","set_locked");unlock_=action(uiText("解锁所选点"),"Unlock","set_unlocked");
    pointMenu->addAction(lock_);pointMenu->addAction(unlock_);
    connect(lock_,&QAction::triggered,this,[this]{session_.editTopology("set_locked",{{"ids",ids(selection_)},{"locked",true}});});
    connect(unlock_,&QAction::triggered,this,[this]{session_.editTopology("set_locked",{{"ids",ids(selection_)},{"locked",false}});});
    crease_=action(uiText("设置折痕"),"CreaseEdge","set_crease");smooth_=action(uiText("取消折痕"),"CreaseEdge","clear_crease");
    edgeMenu->addAction(crease_);edgeMenu->addAction(smooth_);
    connect(crease_,&QAction::triggered,this,[this]{session_.editTopology("set_crease",{{"ids",ids(entitySelection_)},{"crease",true}});});
    connect(smooth_,&QAction::triggered,this,[this]{session_.editTopology("set_crease",{{"ids",ids(entitySelection_)},{"crease",false}});});
    addFace_=action(uiText("由所选点创建面…"),"Face","add_face");faceMenu->addAction(addFace_);
    addFace_->setToolTip(uiText("按轮廓顺序选择至少三个控制点，再创建面。"));
    connect(addFace_,&QAction::triggered,this,&MainWindow::createFace);
    assignLayer_=action(uiText("将所选面移至图层…"),"Layers","assign_layer");faceMenu->addAction(assignLayer_);
    connect(assignLayer_,&QAction::triggered,this,&MainWindow::assignFaceLayer);
    delete_=action(uiText("删除所选对象"),"DeleteSelected","delete");delete_->setShortcut(QKeySequence::Delete);
    delete_->setProperty("shortcut_target","所选对象");
    delete_->setProperty("studio_opens_dialog",true);
    connect(delete_,&QAction::triggered,this,&MainWindow::deleteSelection);
    layerProperties_=action(uiText("图层","collection"),"Layers","layer_properties");
    bindUiText(layerProperties_,"text","图层","collection");
    layerProperties_->setProperty("studio_opens_dialog",true);
    connect(layerProperties_,&QAction::triggered,this,&MainWindow::openLayers);
    auto* objects=action(uiText("对象"),"Object","object_properties");
    bindUiText(objects,"text","对象");
    objects->setEnabled(layerProperties_->isEnabled());
    connect(layerProperties_,&QAction::enabledChanged,objects,&QAction::setEnabled);
    connect(objects,&QAction::triggered,this,[this]{
        if(!session_.ready())return;
        layers_->setObjectPage(true);
        for(auto* view:views_)if(view&&view->projection()==HullProjection::Perspective){
            layers_->inheritObjectPerspective(*view);break;
        }
        layerDialog_->setAttribute(Qt::WA_DontShowOnScreen,workflow_);
        layerDialog_->show();layerDialog_->raise();layerDialog_->activateWindow();
    });
    auto* sides=action(uiText("双舷显示"),"BothSides","both_sides");bindDisplayToggle(sides);visibilityMenu->addAction(sides);
    auto* curvature=action(uiText("显示曲率梳"),"Curvature","show_curvature");bindDisplayToggle(curvature);
    auto* normals=action(uiText("法向"),"Normals","show_normals");bindDisplayToggle(normals);
    increaseCurvature_=action(uiText("增大曲率梳"),"ZoomIn","curvature_increase");
    decreaseCurvature_=action(uiText("减小曲率梳"),"ZoomOut","curvature_decrease");
    connect(increaseCurvature_,&QAction::triggered,this,[this]{requestDisplayChange("curvature_scale",double(float(displayModel()->curvatureScale*1.1)));});
    connect(decreaseCurvature_,&QAction::triggered,this,[this]{requestDisplayChange("curvature_scale",double(float(displayModel()->curvatureScale/1.1)));});
    auto* grid=action(uiText("网格"),"Grid","overlay_grid");grid->setProperty("viewPreference","overlay_grid");grid->setCheckable(true);grid->setChecked(true);visibilityMenu->addAction(grid);
    auto* legend=action({},"Legend","overlay_legend");
    bindUiText(legend,"text","图例");
    legend->setProperty("viewPreference","overlay_legend");
    legend->setCheckable(true);
    legend->setChecked(true);
    visibilityMenu->addAction(legend);
    connect(legend,&QAction::toggled,this,[this](bool visible){
        for(auto* view:views_)view->setLegendVisible(visible);
    });
    auto* combMenu=visibilityMenu->addMenu(studioIcon("Curvature"),uiText("曲率梳"));
    bindUiText(combMenu,"title","曲率梳");
    combMenu->menuAction()->setProperty("operation","curvature_menu");
    combMenu->addActions({increaseCurvature_,decreaseCurvature_,curvature});
    auto* hydroMenu=visibilityMenu->addMenu(studioIcon("Hydrostatics"),uiText("静水力数据"));
    bindUiText(hydroMenu,"title","静水力数据");
    hydroMenu->menuAction()->setProperty("operation","hydro_display_menu");
    hydroMenu->setProperty("studio_menu_has_help",true);
    // Indices follow the FBM hydrostatic feature flags in ModelSnapshot.
    constexpr struct {const char* field;const char* label;const char* icon;int index;} features[]{
        {"hydro_displacement","排水量和浮心","HydroDisplacement",0},
        {"hydro_sectional_areas","横剖面面积曲线","HydroSectionalAreas",2},
        {"hydro_metacentric_height","稳心高度 KM","HydroMetacentre",3},
        {"hydro_lcf","纵向漂心","HydroFlotation",4},
        {"hydro_lateral_area","侧投影面积和形心","HydroLateralArea",1},
    };
    for(const auto& entry:features){
        auto* option=hydroMenu->addAction(studioIcon(entry.icon),uiText(entry.label));
        bindUiText(option,"text",entry.label);
        if(entry.index==3)bindUiText(option,"studio_menu_help","以船体最低点为基准");
        option->setProperty("operation",entry.field);
        option->setProperty("hydro_display_feature",entry.index);
        option->setCheckable(true);
        connect(option,&QAction::triggered,this,[this,field=QString::fromLatin1(entry.field)](bool checked){
            if(!session_.ready()||session_.busy()||!session_.updateProject({{field,checked}}))
                updateDisplayControls();
        });
    }
    auto* curveVisible=action(uiText("控制曲线"),"NewCurve","show_control_curves");bindDisplayToggle(curveVisible);visibilityMenu->addAction(curveVisible);
    auto* flowVisible=action({},"Flowlines","show_flowlines");
    bindUiText(flowVisible,"text","流线");
    bindDisplayToggle(flowVisible);
    visibilityMenu->addAction(flowVisible);
    auto* markers=action(uiText("参考曲线"),"Markers","show_markers");bindDisplayToggle(markers);
    connect(grid,&QAction::toggled,this,[this](bool value){for(auto* view:views_)view->setGridVisible(value);});
    connect(visibilityMenu,&QMenu::aboutToShow,this,[this,grid]{
        const QSignalBlocker guard(grid);
        grid->setChecked(views_.front()->gridVisible());
    });
    const QStringList operations{"translate","scale","rotate","extrude","mirror"};
    const QStringList transformNames{uiText("移动所选对象…"),uiText("缩放所选对象…"),uiText("旋转所选对象…"),uiText("挤出所选边…"),uiText("镜像所选面…")};
    const QStringList transformIcons{"Move","Scale","RotateCW","ExtrudeEdge","Mirror"};
    for(int i=0;i<5;++i){auto* a=action(transformNames[i],transformIcons[i],operations[i]);advancedActions_[i]=a;
        if(i>=3)(i==3?edgeMenu:faceMenu)->addAction(a);
        connect(a,&QAction::triggered,this,[this,operation=operations[i]]{advancedDialog(operation);});}
    QMenu* checksMenu=nullptr;
    auto* checks=group("模型检查","ModelCheck",checksMenu);
    auto* checkModel=action(uiText("拓扑检查报告…"),"ModelCheck","model_check");
    checkModel->setProperty("studio_opens_dialog",true);
    checksMenu->addAction(checkModel);modelingActions_.append(checkModel);
    connect(checkModel,&QAction::triggered,this,&MainWindow::modelCheckDialog);
    QMenu* lightToolsMenu=nullptr;
    auto* lightTools=group("轻工具","LightTools",lightToolsMenu);
    auto* heavyTools=group("重工具","HeavyTools",toolsMenu_);
    bindUiText(undo_,"text","撤销");
    bindUiText(redo_,"text","重做");
    undo_->setIcon(studioIcon("Undo"));
    redo_->setIcon(studioIcon("Redo"));
    undo_->setProperty("operation","undo");
    redo_->setProperty("operation","redo");
    lightToolsMenu->addActions({undo_,redo_});
    addFlow_=action({},"Flowlines","create_flowline");
    bindUiText(addFlow_,"text","添加流线");
    addFlow_->setCheckable(true);
    lightToolsMenu->addAction(addFlow_);
    connect(addFlow_,&QAction::triggered,this,[this](bool checked){
        if(checked)beginFlowline();
        else addFlow_->setChecked(true);
    });
    compareModels_=action(uiText("比较船模…"),"Sections","compare_models");
    compareModels_->setObjectName("StudioCompareModels");
    connect(compareModels_,&QAction::triggered,this,[this]{openHullComparison();});
    QMenu* calculationsMenu=nullptr;auto* calculations=group("计算","Calculate",calculationsMenu,"menu");
    platesAction_=action(uiText("板材展开"),"PlatePiece","develop_plates");
    connect(platesAction_,&QAction::triggered,this,&MainWindow::openPlates);
    stationEditorAction_=action(uiText("横剖站编辑…"),"ViewBody","edit_station");
    bindUiText(stationEditorAction_,"text","横剖站编辑…");
    stationEditorAction_->setProperty("studio_opens_dialog",true);
    laminateAction_=action(uiText("玻璃钢铺层与备料"),"FiberglassLaminate","fiberglass_laminate");
    bindUiText(laminateAction_,"text","玻璃钢铺层与备料");
    laminateAction_->setProperty("studio_opens_dialog",true);
    connect(laminateAction_,&QAction::triggered,this,&MainWindow::openLaminate);
    moldToolingAction_=action(uiText("模具生成与脱模检查"),"MoldRelease","mold_tooling");
    bindUiText(moldToolingAction_,"text","模具生成与脱模检查");
    moldToolingAction_->setProperty("studio_opens_dialog",true);
    connect(moldToolingAction_,&QAction::triggered,this,&MainWindow::openMoldTooling);
    auto* design=action(uiText("总布置图"),"Sections","general_design");
    design->setObjectName("GeneralDesignAction");design->setProperty("studio_opens_dialog",true);
    bindUiText(design,"text","总布置图");
    connect(design,&QAction::triggered,this,[this]{syncGeneralDesign(this,session_,true);});
    toolsMenu_->addActions({stationEditorAction_,design,compareModels_,platesAction_});
    // Retain the unfinished manufacturing dialogs for internal workflows only.
    for(auto* tool:{laminateAction_,moldToolingAction_}){
        removeAction(tool);
        tool->setVisible(false);
    }
    connect(stationEditorAction_,&QAction::triggered,this,&MainWindow::openStationEditor);
    buildModelingActions(pointMenu,edgeMenu,faceMenu,visibilityMenu,checksMenu,lightToolsMenu);
    visibilityMenu->addActions({markers,normals});
    auto* paletteMenu=visibilityMenu->addMenu(QString{});
    bindUiText(paletteMenu,"title","点线配色审阅");
    paletteMenu->setIcon(studioIcon("FillColor"));
    auto* paletteAction=paletteMenu->menuAction();
    paletteAction->setProperty("operation","viewport_palette_review");
    auto* paletteChoices=new QActionGroup(paletteMenu);
    const auto addPalette=[&](const char* label,const char* key,fs::presentation::HullPalettePreview mode,
                              const QIcon& icon={}){
        auto* item=paletteMenu->addAction(icon,QString{});
        bindUiText(item,"text",label);
        item->setProperty("palette_preview",QString::fromLatin1(key));
        item->setCheckable(true);
        paletteChoices->addAction(item);
        connect(item,&QAction::triggered,this,[this,mode]{
            for(auto* canvas:views_)canvas->setPalettePreview(mode);
        });
        return item;
    };
    auto* currentPalette=addPalette("当前配色","current",fs::presentation::HullPalettePreview::Current);
    currentPalette->setChecked(true);
    for(const auto& palette:fs::presentation::hullReviewPalettes)
        addPalette(palette.label,palette.key,palette.id,paletteSample(palette));
    auto& developerMode=DeveloperMode::toggle();
    paletteAction->setVisible(developerMode.isChecked());
    connect(&developerMode,&QAction::toggled,this,[paletteMenu,currentPalette](bool enabled){
        if(!enabled){
            paletteMenu->hide();
            currentPalette->trigger();
        }
        paletteMenu->menuAction()->setVisible(enabled);
    });
    for(auto* view:views_){
        view->setProperty("selection_context_menu",true);
        view->onPopulateContextMenu=[this](QMenu& menu){
            if(menu.property("object_context").toBool()){layers_->equipmentMenu(menu);return;}
            const bool selectionContext=menu.property("selection_context").toBool();
            if(selectionContext&&selectionKind_==HullEntity::Point&&selection_.size()>1){
                const auto model=session_.model();
                const auto selected=selection_;
                QVector<fs::PointMove> editable;
                if(model)for(auto id:selected){
                    const auto* point=model->point(id);
                    if(point&&!point->locked&&point->batchMovable)
                        editable.append({id,point->position});
                }
                auto* entry=new QAction(studioIcon("Point"),uiText("统一坐标…"),&menu);
                entry->setObjectName("UniformPointCoordinatesAction");
                entry->setProperty("studio_opens_dialog",true);
                entry->setEnabled(session_.ready()&&!session_.busy()&&!editable.isEmpty());
                menu.addAction(entry);
                connect(entry,&QAction::triggered,this,[this,model,selected,editable]{
                    const auto matches=[this,model,selected]{
                        return session_.ready()&&!session_.busy()&&session_.model()==model&&
                               selectionKind_==HullEntity::Point&&selection_==selected;
                    };
                    if(!matches())return;
                    showUniformCoordinates(this,editable,modelingLengthUnit(model->units),workflow_,
                        [this,matches](const QVector<fs::PointMove>& moves){
                            if(matches())return session_.movePoints(moves);
                            showStatusMessage(uiText("船模已更改，请重新打开此窗口。"));
                            return true;
                        });
                },Qt::QueuedConnection);
            }
            const auto faces=layers_->selectedEquipmentFaces();
            if(!faces.isEmpty()){
                auto* entry=new QAction(studioIcon("Equipment"),uiText("定义为设备"),&menu);
                entry->setObjectName("equipment_define");
                entry->setEnabled(session_.ready()&&!session_.busy());
                menu.addAction(entry);
                connect(entry,&QAction::triggered,this,[this,faces]{
                    const auto model=session_.model();
                    if(!model||session_.busy()||faces!=layers_->selectedEquipmentFaces())return;
                    for(const auto& face:model->faces)if(faces.contains(face.id)){
                        layers_->openEquipmentDefinition(face.layer);
                        break;
                    }
                });
            }
            if(selectionContext){
                const auto addModelAction=[&menu](QAction* command){
                    if(!command->isEnabled())return;
                    if(!command->property("studio_opens_dialog").toBool()){
                        menu.addAction(command);
                        return;
                    }
                    auto* entry=menu.addAction(command->icon(),command->text());
                    entry->setProperty("studio_opens_dialog",true);
                    connect(entry,&QAction::triggered,command,&QAction::trigger,Qt::QueuedConnection);
                };
                for(auto* entry:modelingActions_)
                    if(entry->property("minimum_selection").toInt()>0)
                        addModelAction(entry);
                for(auto* entry:{lock_,unlock_,addCurve_,crease_,smooth_,advancedActions_[3],advancedActions_[4],assignLayer_,delete_})
                    addModelAction(entry);
                return;
            }
            for(auto* item:menu.actions()){
                const auto operation=item->property("view_operation").toString();
                if(operation!="save_image"&&operation!="export_pdf")continue;
                setStudioFormatMenuAction(&menu,item,operation=="save_image"?"png":"pdf");
                if(!item->icon().isNull())item->setProperty("studio_menu_icon_only",true);
            }
        };
    }
    const QStringList hydroModes{"single","table","cross"},hydroNames{uiText("设计静水力…"),uiText("静水力吃水表…"),uiText("稳性曲线与平衡…")};
    for(int i=0;i<3;++i){auto* a=action(hydroNames[i],"Hydrostatics","hydro_"+hydroModes[i]);hydroActions_.append(a);calculationsMenu->addAction(a);
        connect(a,&QAction::triggered,this,[this,mode=hydroModes[i]]{openHydro(mode);});}
    auto* resistanceMenu=calculationsMenu->addMenu(uiText("阻力计算"));auto* propellerMenu=calculationsMenu->addMenu(uiText("螺旋桨与推进"));
    resistanceMenu->setIcon(studioIcon("Resistance"));propellerMenu->setIcon(studioIcon("Propeller"));
    const auto addPerformanceAction=[this,&action](QMenu* menu,const QString& key,const QString& source,const QString& icon){
        auto* entry=action({},icon,"performance_"+key);
        bindUiText(entry,"text",source);
        performanceActions_.append(entry);
        menu->addAction(entry);
        connect(entry,&QAction::triggered,this,[this,key]{openPerformance(key);});
    };
    const QVector<QPair<QString,QString>> methods{
        {"delft","Delft 帆船阻力"},{"holtrop","Holtrop 海船阻力"},{"hollenbach","Hollenbach 阻力"},
        {"oortmerssen","van Oortmerssen 阻力"},{"fung","Fung–Leibman 阻力"},{"ost","OST 阻力"},
        {"rbhs","圆舭高速艇阻力"},{"mh","多体船阻力"},{"kaper","KAPER 独木舟及皮艇阻力"},{"planing","滑行艇阻力"},
        {"propeller1","螺旋桨优化与主机选型"},{"propeller2","主机与螺旋桨匹配"},{"propeller3","船舶推进特性图（Passport）"},{"propeller4","螺旋桨初步设计"},{"propeller5","螺旋桨系列计算"}};
    for(const auto& [key,source]:methods)
        addPerformanceAction(key.startsWith("propeller")?propellerMenu:resistanceMenu,key,source,"Resistance");
    auto* hydrodynamicsMenu=calculationsMenu->addMenu(uiText("水动力专用工具"));
    hydrodynamicsMenu->setIcon(studioIcon("Hydrostatics"));
    for(const auto& [key,source]:QVector<QPair<QString,QString>>{{"wind","空气动力特性"},{"maneuver","操纵性预估"},{"acceleration","加速与制动"},{"addmass","附加质量计算"}})
        addPerformanceAction(hydrodynamicsMenu,key,source,"Calculate");
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS) || (defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64))
    openFoamAction_=action("OpenFOAM", "Resistance", "openfoam_resistance");
    openFoamAction_->setProperty("studio_opens_dialog",true);
    calculationsMenu->addAction(openFoamAction_);
    connect(openFoamAction_,&QAction::triggered,this,&MainWindow::openOpenFoam);
#endif
    auto* sections=action(uiText("剖面线"),"Sections","sections");sectionsAction_=sections;
    sections->setProperty("studio_opens_dialog",true);
    connect(sections,&QAction::triggered,this,&MainWindow::editSections);
    const std::array<QString,4> sectionNames{uiText("横剖线"),uiText("纵剖线"),uiText("水线"),uiText("斜剖线")};
    visibilityMenu->addSeparator();
    for(int i=0;i<4;++i){auto* a=action(sectionNames[i],"Sections","section_visibility");a->setProperty("section_kind",i+1);a->setProperty("viewPreference","section_"+QString::number(i+1));a->setCheckable(true);a->setChecked(true);visibilityMenu->addAction(a);
        connect(a,&QAction::toggled,this,[this,i](bool value){for(auto* view:views_)view->setSectionVisible(i+1,value);});}
    auto* lines=action(uiText("型线图"),"LinesPlan","lines_window");linesAction_=lines;connect(lines,&QAction::triggered,this,&MainWindow::openLinesWindow);
    lines->setProperty("studio_opens_dialog",true);
    auto* recent=action(uiText("最近打开"),"History","recent_files");
    recent->setProperty("studio_opens_dialog",true);
    connect(recent,&QAction::triggered,this,&MainWindow::openRecentFiles);
    auto* net=action(uiText("控制网格"),"ControlNet");net->setProperty("viewPreference","control_net");net->setCheckable(true);net->setChecked(true);
    connect(net,&QAction::toggled,this,[this](bool value){for(auto* view:views_)view->setControlNetVisible(value);});
    const std::array<QString,4> names{uiText("纵剖面"),uiText("横剖面"),uiText("俯视图"),uiText("透视图")};
    const std::array<QString,4> icons{"ViewProfile","ViewBody","ViewPlan","ViewPerspective"};
    for(size_t i=0;i<4;++i){
        auto* a=action(names[i],icons[i]);viewActions_[i]=a;a->setProperty("viewPreference","visible_"+QString::number(i));a->setCheckable(true);a->setChecked(true);
        connect(a,&QAction::triggered,this,[this,a]{
            if(std::none_of(viewActions_.begin(),viewActions_.end(),[](auto* item){return item->isChecked();}))a->setChecked(true);
            layoutViews();
        });
    }
    auto* about=action(uiText("关于"),"Info");
    about->setProperty("studio_opens_dialog",true);
    about->setProperty("operation","about");
    installStudioUpdates(this,about,workflow_,[this](std::function<void()> action){
        if(documentWindows().size()>1){showError(uiText("请先关闭其他船模窗口，再安装更新。"));return;}
        withSavedChanges(std::move(action));});
    connect(about,&QAction::triggered,this,[this]{showFreeShipAbout(this);});
    auto* bar=new StudioBar(this);studioBar_=bar;
    auto* shortcuts=action(uiText("快捷方式"),"Shortcuts","shortcut_guide");
    shortcuts->setProperty("studio_opens_dialog",true);
    connect(shortcuts,&QAction::triggered,this,[this]{
        int activeTab = 0;
        while(showShortcutGuide(this,languageShortcut_,[this]{switchUiLanguage();},&activeTab)){}
    });
    bar->addGroup({menu,points,edges,faces,visibility,checks,lightTools,heavyTools,calculations},QColor(237,244,248));
    bar->addGroup({project_,layerProperties_,objects,sections,lines,recent},QColor(248,243,232));
    bar->addGroup({net,viewActions_[1],viewActions_[0],viewActions_[2],viewActions_[3]},QColor(229,239,223));
    auto* tutorial=action(uiText("教程"),"Tutorial","tutorial");tutorial->setProperty("studio_opens_dialog",true);
    connect(tutorial,&QAction::triggered,this,[this]{
        showTutorialGuide(this);
    });
    bar->addGroup({tutorial,shortcuts,about},QColor(241,235,243));
    auto* header=new QWidget(this);auto* headerLayout=new QVBoxLayout(header);
    headerLayout->setContentsMargins(0,0,0,0);headerLayout->setSpacing(0);
    if(!workspace_)headerLayout->addWidget(createStudioCaption(this));
    headerLayout->addWidget(bar);setMenuWidget(header);
    addToolBar(Qt::RightToolBarArea,bar->sideBar());
}
void MainWindow::layoutViews() {
    layout_motion::animateViewLayout(viewGrid_->parentWidget(),QList<QWidget*>{viewFrames_[0],viewFrames_[1],viewFrames_[2],viewFrames_[3]},[this]{
    for(auto* frame:viewFrames_)viewGrid_->removeWidget(frame);
    int count=0;for(int index:{1,0,2,3})if(viewActions_[index]->isChecked())++count;
    int at=0;for(int index:{1,0,2,3}) {
        bool visible=viewActions_[index]->isChecked();viewFrames_[index]->setVisible(visible);
        if(visible){
            viewGrid_->addWidget(viewFrames_[index],at/2,at%2);
            const bool right=at%2==0,bottom=count>2&&at<2;
            views_[index]->setDisplayModeButtonCorner(bottom?(right?Qt::BottomRightCorner:Qt::BottomLeftCorner):
                                                             (right?Qt::TopRightCorner:Qt::TopLeftCorner));
            ++at;
        }
    }
    studio_view_grid::setVisibleCount(viewGrid_,count);
    });
    QTimer::singleShot(0,this,&MainWindow::tryShowRotationGuide);
}
void MainWindow::openHullComparison(int index,QWidget* sectionEditor){
    if(!session_.ready() || session_.busy())return;
    QVector<ComparisonSource> sources;
    for(auto* other:documentWindows()){
        const auto& session=other->session_;
        if(other==this || !session.ready() || session.busy())continue;
        QString label=QFileInfo(other->documentDisplayPath()).fileName();
        if(label.isEmpty())label=uiText("未命名船模");
        if(session.modified())label+=" *";
        sources.append({label,QFileInfo(session.modelPath()).dir().filePath("native-input.json"),session.model(),session.calculationStatePath()});
    }
    QString currentName=QFileInfo(documentDisplayPath()).fileName();
    if(currentName.isEmpty())currentName=uiText("未命名船模");
    auto* dialog=new StationComparisonDialog(session_.model(),
        QFileInfo(session_.modelPath()).dir().filePath("native-input.json"),index,
        sectionEditor?sectionEditor:this,std::move(sources),!sectionEditor,session_.calculationStatePath(),currentName);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAttribute(Qt::WA_DontShowOnScreen,workflow_);
    showStudioDialog(*dialog);
}
void MainWindow::editSections(){
    if(!session_.ready())return;
    if(!sections_){
        sections_=new SectionDialog(this);sections_->setAttribute(Qt::WA_DontShowOnScreen,workflow_);
        bindHistoryShortcut(sections_,undo_,QKeySequence(Qt::CTRL | Qt::Key_Z));
        bindHistoryShortcut(sections_,redo_,QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
        connect(sections_->findChild<QTabWidget*>("SectionKinds"),&QTabWidget::currentChanged,sections_,
                [this]{syncConstructionFrames(sections_,session_);});
        sections_->onPreviewHistory=[this](bool redo){return session_.sectionPreviewHistory(redo);};
        sections_->onPredictionMismatch=[this]{session_.dropQueuedSectionCommands();};
        sections_->onEdit=[this](const QString& operation,int kind,QJsonObject fields){return session_.editSections(operation,kind,std::move(fields));};
        sections_->onSelection=[this](int kind,QSet<int> ids){for(auto* view:views_)view->highlightSections(kind,ids);};
        sections_->onComparison=[this](int index){openHullComparison(index,sections_);};
        sections_->onTemplates=[this](QSet<int> ids){
            if(!session_.ready() || session_.busy()) return;
            const auto source=QFileInfo(session_.sourcePath());
            auto* dialog=new StationTemplateDialog(session_.model(),QFileInfo(session_.modelPath()).dir().filePath("native-input.json"),
                    source.dir().filePath(source.completeBaseName()+"-stations"),ids,sections_);
            dialog->setAttribute(Qt::WA_DeleteOnClose);dialog->setAttribute(Qt::WA_DontShowOnScreen,workflow_);
            showStudioDialog(*dialog);
        };
        connect(sections_,&QDialog::finished,this,[this]{for(auto* view:views_)view->highlightSections(0,{});});
    }
    sections_->setSnapshot(session_.model());sections_->setEditingEnabled(!session_.busy()||session_.canQueueSectionEdits());sections_->show();sections_->raise();sections_->activateWindow();
}
void MainWindow::openLayers(){
    if(!session_.ready())return;
    layers_->setObjectPage(false);
    layerDialog_->setAttribute(Qt::WA_DontShowOnScreen,workflow_);layerDialog_->show();layerDialog_->raise();layerDialog_->activateWindow();
}
void MainWindow::createLayer(){
    if(session_.ready())layers_->previewCreate();
}
void MainWindow::deleteLayer(fs::EntityId id){
    if(!session_.ready()||!layers_->canDelete(id))return;
    layers_->setSelectedLayerId(id);
    layers_->previewDelete(id);
}
HullView* MainWindow::selectionModeView()const{
    if(lastSelectionView_&&lastSelectionView_->isVisibleTo(this))return lastSelectionView_;
    for(auto* view:views_)if(view&&view->isVisibleTo(this))return view;
    return nullptr;
}
void MainWindow::setSelectionKind(HullEntity kind) {
    endFlowline();endPointPlacement();
    selectionKind_=kind;entitySelection_.clear();
    delete_->setData(false);
    if(kind!=HullEntity::Point)selectPoints({});
    for(auto* view:views_)view->setSelectedEntities(kind,{});
    tabs_->setCurrentIndex(0);
    if(auto* view=selectionModeView())view->setSelectionKind(kind);
    updateState();
}
void MainWindow::selectEntities(HullEntity kind,QSet<fs::EntityId> selected) {
    selectionKind_=kind;if(!selection_.isEmpty())selectPoints({});
    entitySelection_.clear();
    for(auto* view:views_){
        view->setSelectedEntities(kind,selected);entitySelection_.unite(view->selectedEntities());
    }
    delete_->setData(false);
    if(stationCanvas_&&stationEditor_->isVisible())stationCanvas_->setSelectedEntities(kind,entitySelection_);
    updateState();
    QStringList identity;auto ids=entitySelection_.values();std::sort(ids.begin(),ids.end());for(auto id:ids)identity.append(QString::number(id));
    data_motion::pulseProperties(inspector_,QString::number(int(kind))+":"+identity.join(','));
}
void MainWindow::createFace() {
    if(!session_.ready()||session_.busy()||selectionOrder_.size()<3)return;
    const auto model=session_.model();
    auto points=pointSelectionHasBatchOrder_?fs::faceBoundaryOrder(*model,selection_):selectionOrder_;
    if(points.isEmpty()&&views_.front()->snapshot()==model){
        const auto boundary=views_.front()->selectedMissingFace(selection_);
        points=fs::faceBoundaryOrder(*model,boundary);
    }
    if(points.isEmpty()){
        showError(uiText("无法从所选点确定可补面的闭环。请选择一个缺口，或沿轮廓逐点选择。"));
        return;
    }
    QJsonArray ordered;for(auto id:points)ordered.append(double(id));
    const auto layer=chooseLayer(*model,this,uiText("新建面的图层"),workflow_,"add_face");if(!layer)return;
    if(!session_.ready()||session_.busy()||session_.model()!=model){showError(uiText("船模已更改，请重新打开此窗口。"));return;}
    session_.editTopology("add_face",{{"ids",ordered},{"layer_id",double(layer)}});
}
void MainWindow::assignFaceLayer() {
    if(!session_.ready()||session_.busy()||entitySelection_.isEmpty())return;
    const auto model=session_.model();const auto selected=ids(entitySelection_);
    const auto layer=chooseLayer(*model,this,uiText("所选面的图层"),workflow_,"assign_layer");if(!layer)return;
    if(!session_.ready()||session_.busy()||session_.model()!=model){showError(uiText("船模已更改，请重新打开此窗口。"));return;}
    session_.editTopology("assign_layer",{{"ids",selected},{"layer_id",double(layer)}});
}
void MainWindow::deleteSelection() {
    const auto kind=selectionKind_;
    const auto selected=kind==HullEntity::Point?selection_:entitySelection_;
    if(!session_.ready()||session_.busy()||selected.isEmpty())return;
    const auto model=session_.model();
    const bool pruneLayerBoundary=kind==HullEntity::Face&&delete_->data().toBool();
    const bool auxiliary=kind==HullEntity::Curve||kind==HullEntity::Flowline;
    StudioQuestion question(uiText("删除所选对象"),auxiliary?uiText("删除所选曲线？船体控制网会保留。"):uiText("删除所选对象及依赖它们的边、面？"),this);
    setStudioWindowIcon(&question,"DeleteSelected");
    question.setProperty("modeling_operation","delete");
    question.setAttribute(Qt::WA_DontShowOnScreen,workflow_);
    question.addChoice(uiText("确认"));
    if(runStudioDialog(question)!=QDialog::Accepted)return;
    if(!session_.ready()||session_.busy()||session_.model()!=model){showError(uiText("船模已更改，请重新打开此窗口。"));return;}
    if(auxiliary)session_.editAuxiliary("delete",{{"kind",kind==HullEntity::Curve?"curve":"flow"},{"ids",ids(selected)}});
    else {
        QJsonObject request{{"kind",kind==HullEntity::Point?"point":kind==HullEntity::Edge?"edge":"face"},{"ids",ids(selected)}};
        if(pruneLayerBoundary)request["prune_orphaned_boundary"]=true;
        session_.editTopology("delete",request);
    }
}
void MainWindow::beginFlowline(){
    if(!session_.ready()||session_.busy())return;
    endPointPlacement();
    tabs_->setCurrentIndex(0);
    const QJsonObject visibility{{"show_flowlines",true}};
    rememberDisplayChanges(visibility);
    restoredDisplay_["show_flowlines"]=true;
    for(auto* view:views_)view->setFlowPlacement(true);
    updateDisplayControls();
    showStatusMessage(uiText("在横剖、纵剖或俯视图连续点击流线起点。按 Esc 退出。"),StudioMessageRole::Explanation);
}
void MainWindow::endFlowline(){
    for(auto* view:views_)if(view&&view->flowPlacement())view->setFlowPlacement(false);
    if(addFlow_&&addFlow_->isChecked()){
        QSignalBlocker block(addFlow_);
        addFlow_->setChecked(false);
        updateDisplayControls();
    }
}
void MainWindow::openStationEditor(){
    if(!session_.ready()||session_.busy())return;
    if(!stationEditor_){
        auto* dialog=new QDialog(this,Qt::Window|Qt::WindowTitleHint|Qt::WindowSystemMenuHint|
            Qt::WindowMaximizeButtonHint|Qt::WindowCloseButtonHint);
        stationEditor_=dialog;
        dialog->setObjectName("StationEditor");
        dialog->setProperty("studio_caption_maximize",true);
        bindUiText(dialog,"windowTitle","横剖站编辑");
        setStudioWindowIcon(dialog,"ViewBody");
        dialog->setAttribute(Qt::WA_DontShowOnScreen,workflow_);
        dialog->setMinimumSize(620,420);
        dialog->resize(870,620);

        auto* layout=new QVBoxLayout(dialog);
        auto* edits=new QHBoxLayout;
        layout->addLayout(edits);

        auto* content=new QHBoxLayout;
        layout->addLayout(content,1);
        auto* table=stationTable_=new QTableWidget(0,2);
        table->setObjectName("StationEditorStations");
        bindUiText(table,"accessibleName","横剖站");
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setHighlightSections(false);
        applyStudioScrollbars(table);
        const auto fitTable=[table]{
            const auto* scroll=table->verticalScrollBar();
            const int scrollWidth=scroll->maximum()>0?scroll->sizeHint().width():0;
            const int width=table->horizontalHeader()->length()+scrollWidth+2*table->frameWidth()+4;
            table->setFixedWidth(qMin(width,245));
        };
        connect(table->horizontalHeader(),&QHeaderView::sectionResized,table,fitTable);
        connect(table->verticalScrollBar(),&QScrollBar::rangeChanged,table,fitTable);
        configureStudioDataTable(table,true);
        fitTable();
        content->addWidget(table);
        auto* drawing=new QVBoxLayout;
        content->addLayout(drawing,1);
        auto* canvas=new HullView;
        stationCanvas_=canvas;
        canvas->setObjectName("StationEditorCanvas");
        canvas->setProjection(HullProjection::Body);
        canvas->setStudioAppearance(true);
        canvas->setControlNetVisible(true);
        canvas->setGridVisible(false);
        canvas->setHydroVisible(false);
        canvas->setFillVisible(false);
        canvas->setSectionVisible(1,true);
        for(int kind:{2,3,4})canvas->setSectionVisible(kind,false);
        drawing->addWidget(canvas,1);
        auto* legend=new QLabel;
        legend->setObjectName("StationContourLegend");
        bindUiText(legend,"text","虚线表示船体剖线，实线和点可编辑。");
        drawing->addWidget(legend);
        stationEmpty_=new QLabel;
        bindUiText(stationEmpty_,"text","请先在「剖面线」中添加横剖站。");
        stationEmpty_->setAlignment(Qt::AlignCenter);
        drawing->addWidget(stationEmpty_,1);

        configureEditableView(canvas,dynamic_cast<MoveSectionPreview*>(findChild<QObject*>("move_section_preview")));
        updatePreferenceAppearance();
        if(preferencesStore_){
            QSettings settings(preferencesStore_->filename()+".views.ini",QSettings::IniFormat);
            canvas->setPointNudgeStep(settings.value("modeling/nudge_step_metres",.01).toDouble());
        }
        auto* viewControls=new QWidget(canvas);
        auto* viewControlRow=new QHBoxLayout(viewControls);
        viewControlRow->setContentsMargins(0,0,0,0);
        viewControlRow->setSpacing(6);
        viewControlRow->setSizeConstraint(QLayout::SetFixedSize);
        viewControls->move(6,6);
        setStudioStyle(viewControls,
            "QToolButton{background:#f6f9f7;border:1px solid #c7dbd2;border-radius:4px;padding:3px;}"
            "QToolButton:hover,QToolButton:focus{background:#e5f2ec;border-color:#84aa9c;}"
            "QToolButton:checked{border-color:#84aa9c;}"
            "QToolButton:pressed{background:#d6ebe2;border-color:#84aa9c;}"
            "QToolButton:disabled{background:#eef3f0;}"
            "QToolButton::menu-indicator{width:0;height:0;image:none;}");
        viewControlRow->addWidget(canvas->installStationSelectionModeButton(viewControls,studioIcon));
        canvas->onViewSettingsChanged=[this,canvas](const QString& setting){
            if(setting!="selection_mode")return;
            endPointPlacement();
            const auto kind=canvas->selectionKind();
            selectEntities(kind,{});
            canvas->setSelectionKind(kind);
            canvas->setSelectedPoints({});
            updateStationEditorActions();
        };

        stationPlacement_=new QAction(studioIcon("Point"),uiText("放置控制点"),dialog);
        bindUiText(stationPlacement_,"text","放置控制点");
        stationPlacement_->setObjectName("StationEditorPlacePoint");
        stationPlacement_->setCheckable(true);
        auto* placePoint=studioToggleButton(stationPlacement_,viewControls);
        placePoint->setObjectName("StationEditorPlacementButton");
        placePoint->setFixedHeight(28);
        bindUiText(placePoint,"accessibleName","放置控制点");
        viewControlRow->addWidget(placePoint);
        connect(stationPlacement_,&QAction::triggered,dialog,[this,canvas](bool checked){
            if(checked){canvas->chooseSelectionMode(HullEntity::Point);stationPlacement_->setChecked(true);}
            else endPointPlacement();
            canvas->setPointPlacement(checked);
            canvas->setFocus();
        });
        struct Command {const char* text;const char* icon;const char* operation;};
        for(const auto& item:{Command{"连接所选控制点","Edge","connect_points"},
                Command{"拆分所选边","SplitEdge","split_edges"},
                Command{"设置折痕","CreaseEdge","set_crease"},
                Command{"取消折痕","CreaseEdge","clear_crease"},
                Command{"删除所选对象","DeleteSelected","delete"}}){
            auto* command=new QAction(studioIcon(item.icon),uiText(item.text),dialog);
            bindUiText(command,"text",item.text);
            command->setProperty("station_operation",item.operation);
            stationCommands_.append(command);
            auto* button=new QToolButton(dialog);
            button->setDefaultAction(command);
            button->setIconSize({18,18});
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            edits->addWidget(button);
            connect(command,&QAction::triggered,dialog,[this,operation=QString::fromLatin1(item.operation)]{
                stationModelingAction(operation);
            },QString::fromLatin1(item.operation)=="delete"?Qt::QueuedConnection:Qt::DirectConnection);
        }
        edits->addStretch();
        auto* remove=stationCommands_.back();
        remove->setShortcut(QKeySequence::Delete);
        dialog->addAction(remove);
        canvas->onPopulateContextMenu=[this](QMenu& menu){menu.addActions(stationCommands_);};
        canvas->onViewAction=[this,canvas](const QString& operation){
            if(operation=="clear_selection"){
                canvas->setSelectedEntities({});
                canvas->setSelectedPoints({});
                selectEntities(canvas->selectionKind(),{});
                return;
            }
            viewAction(canvas,operation);
        };
        bindHistoryShortcut(dialog,undo_,QKeySequence(Qt::CTRL|Qt::Key_Z));
        bindHistoryShortcut(dialog,redo_,QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_Z));
        connect(table,&QTableWidget::currentCellChanged,dialog,[this](int row,int,int previousRow,int){
            if(row==previousRow)return;
            endPointPlacement();
            stationCanvas_->setSelectedPoints({});
            stationCanvas_->setSelectedEntities({});
            refreshStationEditor();
        });
        bindUiRefresh(dialog,[this]{refreshStationEditor();});
        connect(dialog,&QDialog::finished,this,[this]{
            if(stationCanvas_->pointPlacement())endPointPlacement();
            if(pointPopup_&&pointPopup_->parentWidget()==stationCanvas_)pointPopup_->hide();
            if(selectedPointView_==stationCanvas_)selectedPointView_.clear();
            stationCanvas_->setMoveSectionPreview({});
            stationCanvas_->setStationSnapshot({},nullptr);
        });
    }
    refreshStationEditor();
    stationEditor_->show();
    stationEditor_->raise();
    stationEditor_->activateWindow();
    stationCanvas_->setFocus();
}
void MainWindow::refreshStationEditor(){
    if(!stationEditor_)return;
    const auto model=session_.model();
    QList<const fs::Section*> stations;
    if(model)for(const auto& section:model->sections)if(section.kind==1)stations.append(&section);
    std::stable_sort(stations.begin(),stations.end(),[](auto* a,auto* b){return a->distance<b->distance;});
    const auto old=stationCanvas_->snapshot();
    const auto* current=stationTable_->item(stationTable_->currentRow(),0);
    const auto previous=current?current->data(Qt::UserRole):QVariant{};
    int selected=0;
    {
        const QSignalBlocker block(stationTable_);
        const QString label=uiText("站");
        const auto unit=modelingLengthUnit(model?model->units:QString{});
        const QString heading=QStringLiteral("X (%1)").arg(unit.symbol);
        const bool firstLayout=!stationTable_->horizontalHeaderItem(0);
        const bool changedUnit=firstLayout||stationTable_->horizontalHeaderItem(1)->text()!=heading;
        if(firstLayout||stationTable_->horizontalHeaderItem(0)->text()!=label||
           stationTable_->horizontalHeaderItem(1)->text()!=heading)
            stationTable_->setHorizontalHeaderLabels({label,heading});
        stationTable_->setRowCount(stations.size());
        for(int row=0;row<stations.size();++row){
            const auto* station=stations[row];
            if(previous.isValid()&&(!old||old->documentId==model->documentId)&&previous.toDouble()==station->distance)
                selected=row;
            const auto number=QString::number(station->index+1);
            auto* id=stationTable_->item(row,0);
            if(!changedUnit&&id&&id->text()==number&&id->data(Qt::UserRole).toDouble()==station->distance)continue;
            id=new QTableWidgetItem(number);
            id->setData(Qt::UserRole,station->distance);
            id->setData(Qt::UserRole+1,station->index);
            id->setTextAlignment(Qt::AlignCenter);
            stationTable_->setItem(row,0,id);
            auto* coordinate=new QTableWidgetItem(QString::number(unit.display(station->distance),'f',3));
            coordinate->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
            stationTable_->setItem(row,1,coordinate);
        }
        if(changedUnit)stationTable_->resizeColumnsToContents();
        if(!stations.isEmpty()&&stationTable_->currentRow()!=selected)stationTable_->selectRow(selected);
    }
    const auto* station=stations.isEmpty()?nullptr:stations[selected];
    stationCanvas_->setStationSnapshot(model,station);
    stationCanvas_->setLayerVisibilityPreview(layers_->projectedVisibilityChanges());
    stationCanvas_->setHiddenControlLayers(hiddenControlLayers_);
    stationCanvas_->setVisible(bool(station));
    stationEditor_->findChild<QLabel*>("StationContourLegend")->setVisible(bool(station));
    stationEmpty_->setVisible(!station);
    updateStationEditorActions();
}
void MainWindow::updateStationEditorActions(){
    const bool ready=session_.ready()&&!session_.busy();
    if(stationEditorAction_)stationEditorAction_->setEnabled(ready);
    if(!stationEditor_)return;
    const bool editable=ready&&stationCanvas_->snapshot()==session_.model()&&stationTable_->rowCount()>0;
    stationTable_->setEnabled(editable);
    stationPlacement_->setEnabled(editable);
    stationEditor_->findChild<QToolButton*>("StationEditorSelectionMode")->setEnabled(editable);
    for(const auto& name:{"StationEditorSelectPoint","StationEditorSelectEdge"})
        stationEditor_->findChild<QAction*>(name)->setEnabled(editable);
    const bool point=stationCanvas_->selectionKind()==HullEntity::Point;
    const auto count=point?stationCanvas_->selectedPoints().size():stationCanvas_->selectedEntities().size();
    for(auto* action:stationCommands_){
        const auto operation=action->property("station_operation").toString();
        const bool valid=operation=="connect_points"?point&&count>=2:operation=="delete"?count>0:!point&&count>0;
        action->setEnabled(editable&&valid);
    }
}
void MainWindow::stationModelingAction(const QString& operation){
    if(!session_.ready()||session_.busy()||stationCanvas_->snapshot()!=session_.model())return;
    const auto kind=stationCanvas_->selectionKind();
    if(kind==HullEntity::Point){
        const auto selected=stationCanvas_->selectedPoints();
        if(selected.isEmpty())return;
        selectionKind_=kind;
        entitySelection_.clear();
        selectPoints(selected);
    }else{
        const auto selected=stationCanvas_->selectedEntities();
        if(selected.isEmpty())return;
        selectEntities(kind,selected);
    }
    if(operation=="delete")deleteSelection();
    else if(operation=="set_crease"||operation=="clear_crease"){
        auto* action=operation=="set_crease"?crease_:smooth_;
        action->trigger();
    }else modelingAction(operation);
}
void MainWindow::beginPointPlacement(){
    if(!session_.ready()||session_.busy())return;
    if(pointPopup_)pointPopup_->hide();
    inspector_->hide();
    setSelectionKind(HullEntity::Point);
    if(placePoint_){QSignalBlocker block(placePoint_);placePoint_->setChecked(true);}
    tabs_->setCurrentIndex(0);
    for(auto* view:views_){view->setFillVisible(false);view->setPointPlacement(true);}
    showStatusMessage(uiText("主视图的横剖面在 X = 0 放点。Esc 或右键结束。"),StudioMessageRole::Explanation);
}
void MainWindow::endPointPlacement(){
    placementUndos_=std::max(0,placementUndos_-int(waitingPlacements_.size()));
    waitingPlacements_.clear();updatePlacementPreview();
    if(pointPopup_)pointPopup_->hide();
    for(auto* view:views_)if(view&&view->pointPlacement())view->setPointPlacement(false);
    if(placePoint_){QSignalBlocker block(placePoint_);placePoint_->setChecked(false);}
    if(stationCanvas_&&stationCanvas_->pointPlacement())stationCanvas_->setPointPlacement(false);
    if(stationPlacement_)stationPlacement_->setChecked(false);
}
void MainWindow::showEntityPopup(HullView* view,HullEntity kind,fs::EntityId id,QPoint at){
    const auto model=session_.model();if(!model||view->snapshot()!=model||!entitySelection_.contains(id))return;
    ensurePointPopup(view);const auto info=meshDetails(*model,kind,id);
    pointPopup_->presentEntity(kind==HullEntity::Edge,view->mapTo(pointPopup_->parentWidget(),at),info.layers,info.count,info.crease);
}
void MainWindow::ensurePointPopup(HullView* view){
    auto* host=view==stationCanvas_?static_cast<QWidget*>(view):workspaceOverlayHost();
    if(!pointPopup_){
        pointPopup_=new PointCoordinatePopup(host);
        pointPopup_->onHistory=[this](bool redo){(redo?redo_:undo_)->trigger();};
        pointPopup_->onClose=[this]{endPointPlacement();};
        pointPopup_->onProperties=[this](fs::EntityId id,const QString& name,int type){
            auto m=session_.model();if(!session_.ready()||session_.busy()||!m||m->documentId!=pointPopupDocument_||m->revision!=pointPopupRevision_||id!=selected_)return;
            const auto* p=m->point(id);if(!p)return;
            if(p->name==name&&p->vertexType==type)return;
            pointPopup_->editBase=m;
            if(!session_.editModeling("point_properties",{{"ids",QJsonArray{double(id)}},{"name",name},{"vertex_type",type}}))
                pointPopup_->editBase.reset();
        };
        pointPopup_->onApply=[this](fs::EntityId pointId,fs::Vec3 position){
            const auto model=session_.model();
            if(!session_.ready()||session_.busy()||!model||model->documentId!=pointPopupDocument_||model->revision!=pointPopupRevision_)return;
            const auto* point=model->point(pointId);if(!point||point->locked||pointId!=selected_)return;
            const bool unchanged=point->position.x==position.x&&point->position.y==position.y&&point->position.z==position.z;
            if(unchanged||!selectedPointView_)return;
            pointPopup_->editBase=model;
            selectedPointView_->onPointsMoved({{pointId,position}});
            if(!session_.busy())pointPopup_->editBase.reset();
        };
    }else if(pointPopup_->parentWidget()!=host){
        pointPopup_->setParent(host);
    }
}
void MainWindow::showPointPopup(HullView* view,fs::EntityId id){
    const auto model=session_.model();const auto* point=model?model->point(id):nullptr;if(!point||!view)return;
    ensurePointPopup(view);
    if(view->pointPlacement()||pointPopupDocument_!=model->documentId)pointPropertiesPage_=false;
    pointPopup_->setProperty("placement_undo_hidden",false);
    pointPopupDocument_=model->documentId;pointPopupRevision_=model->revision;
    const QPoint anchor=view->mapTo(pointPopup_->parentWidget(),view->projectControlPoint(id).toPoint());
    pointPopup_->present(id,view->displayedControlPoint(id).value_or(point->position),model->units,view->projection(),anchor,point->batchMovable && !point->locked?84:12,view->pointPlacement(),pointPropertiesPage_,point->name,point->vertexType,pointPropertiesPage_?meshDetails(*model,HullEntity::Point,id).layers:QList<fs::Layer>{});
    pointPopup_->setEditingEnabled(!session_.busy(),!point->locked,point->batchMovable);
}
void MainWindow::followPointPopup(){
    if(!pointPopup_||!pointPopup_->isVisible()||!selectedPointView_||pointPopup_->pointId()!=selected_)return;
    auto* view=selectedPointView_.data();
    if(const auto position=view->displayedControlPoint(selected_))
        pointPopup_->follow(*position,view->mapTo(pointPopup_->parentWidget(),view->projectControlPoint(selected_).toPoint()));
}
