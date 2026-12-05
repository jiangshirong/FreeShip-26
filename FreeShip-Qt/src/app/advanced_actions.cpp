#include "app/ui_language.h"
#include "main_window.h"
#include "modeling_length_unit.h"
#include "layer_panel.h"
#include "studio_ui.h"
#include <QCheckBox>
#include "studio_sliding_choice.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

namespace {
class TransformNumber final : public QDoubleSpinBox {
protected:
    QString textFromValue(double value)const override {
        QString text=QDoubleSpinBox::textFromValue(value);
        if(text.contains(locale().decimalPoint())) {
            while(text.endsWith('0'))text.chop(1);
            if(text.endsWith(locale().decimalPoint()))text.chop(locale().decimalPoint().size());
        }
        return text;
    }
};
}

QSet<fs::EntityId> MainWindow::transformPoints()const{
    auto m=session_.model();if(!m)return {};
    if(selectionKind_==HullEntity::Point)return selection_;
    QSet<fs::EntityId> result;
    if(selectionKind_==HullEntity::Edge)for(const auto& e:m->edges)if(entitySelection_.contains(e.id)){result.insert(e.a);result.insert(e.b);}
    if(selectionKind_==HullEntity::Face)for(const auto& f:m->faces)if(entitySelection_.contains(f.id))for(auto p:f.points)result.insert(p);
    if(selectionKind_==HullEntity::Curve)for(const auto& c:m->controlCurves)if(entitySelection_.contains(c.id))for(auto p:c.controls)result.insert(p);
    return result;
}
void MainWindow::advancedDialog(const QString& operation){
    if(!session_.ready()||session_.busy()||transformPoints().isEmpty())return;
    endFlowline();const auto m=session_.model();
    const bool extrusion=operation=="extrude",mirror=operation=="mirror",scale=operation=="scale",rotation=operation=="rotate";
    const auto selected=selectionKind_==HullEntity::Point?selection_:entitySelection_;
    const auto kind=selectionKind_==HullEntity::Point?"point":selectionKind_==HullEntity::Edge?"edge":selectionKind_==HullEntity::Face?"face":"curve";
    auto ordered=selected.values();std::sort(ordered.begin(),ordered.end());QJsonArray ids;for(auto id:ordered)ids.append(double(id));
    QJsonObject fields{{"kind",kind},{"ids",ids}};
    QDialog dialog(this);dialog.setAttribute(Qt::WA_DontShowOnScreen,workflow_);dialog.setProperty("advanced_operation",operation);
    setStudioWindowIcon(&dialog,extrusion?"ExtrudeEdge":mirror?"Mirror":scale?"Scale":rotation?"RotateCW":"Move");
    dialog.setWindowTitle(extrusion?uiText("边挤出"):mirror?uiText("面镜像"):scale?uiText("缩放"):rotation?uiText("旋转"):uiText("移动"));
    auto* layout=new QVBoxLayout(&dialog);auto* form=new QFormLayout;
    const auto unit=modelingLengthUnit(m->units);
    std::array<QDoubleSpinBox*,3> vector{};QComboBox *axis=nullptr,*layer=nullptr;QDoubleSpinBox* distance=nullptr;QCheckBox *weld=nullptr,*markers=nullptr;
    auto number=[&](const QString& role,double initial,double minimum,double maximum){auto* value=new TransformNumber;value->setProperty("field",role);value->setDecimals(12);value->setRange(minimum,maximum);value->setValue(initial);value->setMinimumWidth(170);value->setKeyboardTracking(false);return value;};
    if(mirror){
        axis=new StudioOptionButtons;axis->setProperty("field","axis");addUiItems(axis,{"X 方向（横剖平面）","Y 方向（纵剖平面）","Z 方向（水平面）"});axis->setCurrentIndex(1);form->addRow(uiText("镜像平面"),axis);
        distance=number("distance",0,unit.display(-1e9),unit.display(1e9));form->addRow(uiText("平面坐标 (")+unit.symbol+")",distance);
        weld=new QCheckBox(uiText("合并重合的控制点"));weld->setProperty("field","weld");weld->setChecked(true);form->addRow(weld);
    }else{
        if(scale||rotation)layout->addWidget(new StudioMessage(StudioMessageRole::Explanation,uiText("以模型原点为基准。")));
        for(int i=0;i<3;++i){vector[i]=number(QString(QChar('x'+i)),scale?1:0,scale?1e-6:rotation?-360000:unit.display(-1e9),scale?1e6:rotation?360000:unit.display(1e9));
            form->addRow(QString(QChar('X'+i))+(scale?uiText(" 倍率"):rotation?" (°)":" ("+unit.symbol+")"),vector[i]);}
        if(extrusion){layer=new QComboBox;layer->setProperty("field","layer");for(const auto& l:m->layers)layer->addItem(layerDisplayName(l),QVariant::fromValue(l.id));
            auto chosen=layers_->selectedLayerId();int index=layer->findData(QVariant::fromValue(chosen));if(index>=0)layer->setCurrentIndex(index);form->addRow(uiText("新面的图层"),layer);
        }else if(transformPoints().size()==m->points.size()&&
                 std::all_of(m->points.cbegin(),m->points.cend(),[](const auto& p){return !p.locked&&p.batchMovable;})){
            markers=new QCheckBox(uiText("同步变换参考曲线"));markers->setProperty("field","adjust_markers");markers->setChecked(true);form->addRow(markers);
            if(scale)layout->addWidget(new StudioMessage(StudioMessageRole::Explanation,uiText("整船缩放将同时更新主尺度等数据。")));
        }
    }
    layout->addLayout(form);auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok);
    buttons->button(QDialogButtonBox::Ok)->setText(uiText("确定"));
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);layout->addWidget(buttons);
    if(runStudioDialog(dialog)!=QDialog::Accepted)return;
    if(!session_.ready()||session_.busy()||session_.model()!=m){showError(uiText("船模已更改，请重新打开此窗口。"));return;}
    if(mirror){fields["axis"]=axis->currentIndex();fields["distance"]=unit.model(distance->value());fields["weld"]=weld->isChecked();}
    else{
        const auto lengthOrValue=[&](int axis){const double value=vector[axis]->value();return scale||rotation?value:unit.model(value);};
        fields["vector"]=QJsonArray{lengthOrValue(0),lengthOrValue(1),lengthOrValue(2)};
        if(extrusion)fields["layer_id"]=double(layer->currentData().toULongLong());
        else {fields["adjust_markers"]=markers&&markers->isChecked();fields["skip_protected"]=true;}}
    session_.editAdvanced(operation,fields);
}
