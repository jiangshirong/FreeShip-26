#include "calculation_layers.h"
#include "app/studio_theme.h"
#include "app/ui_language.h"
#include "preferences_store.h"
#include "hydro_dialog.h"
#include "length_presentation.h"
#include "modeling_length_unit.h"
#include "spreadsheet_transfer.h"
#include "table_number.h"
#include "loading_book_editor.h"
#include "hydro_number_list.h"
#include "studio_numeric.h"
#include "studio_sliding_choice.h"
#include "document/legacy_stability.h"
#include "core/loading_cases.h"
#include "calculation_input_status.h"
#include "calculation_plot.h"
#include "studio_ui.h"
#include "studio_reserved_space.h"
#include "studio_motion.h"
#include "data_motion.h"
#include "studio_table.h"
#include "solve_status_table.h"
#include "report_page.h"
#include "feedback_text.h"
#include "studio_read_ui.h"
#include <limits>
#include <QResizeEvent>
#include <QApplication>
#include <QStyle>
#include <QStyleOptionTab>
#include <QAbstractTableModel>
#include <QButtonGroup>
#include <QStackedWidget>
#include <QToolButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QPdfWriter>
#include <QPageLayout>
#include <QPushButton>
#include <QSaveFile>
#include <QTableWidget>
#include <QTableView>
#include <QTabBar>
#include <QTabWidget>
#include <QTextDocument>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVariantAnimation>
#include <QLocale>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

struct HydroReportTable:report::DataTable {
    HydroReportTable(report::Table table):report::DataTable(std::move(table)){}
};

class HydroReportPage final:public report::Page {
public:
    HydroReportPage():Page("HydroReportTable"){}
    void setTables(QList<HydroReportTable> tables){
        const QStringList parameterHeadings{uiText("参数"),uiText("数值"),uiText("单位")};
        report::Content content;
        for(auto& table:tables){
            if(table.headers==parameterHeadings){
                table.leftColumns={0,2};
                for(auto& row:table.rows){
                    if(row.size()<parameterHeadings.size())row.resize(parameterHeadings.size());
                    if(row[2].isEmpty())row[2]=QStringLiteral("—");
                }
            }
            content.append(report::DataTable(std::move(table)));
        }
        setContent(std::move(content));
    }
};

namespace {
class StabilityTabBar final:public QTabBar {
public:
    StabilityTabBar(){
        setExpanding(false);
        setStudioStyle(this,"QTabBar::tab:selected {border-bottom-color:transparent;}");
        motion_.setObjectName("HydroLoadingTabMotion");
        motion_.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&motion_,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){
            extension_=value.toReal();update();
        });
        connect(&motion_,&QVariantAnimation::finished,this,[this]{settle();});
    }
    void selectParameters(int index){selectedParameters_=index;update();}
    void showEditorTabs(bool visible){
        if(expanded_==visible&&isTabVisible(firstEditor)==visible)return;
        expanded_=visible;
        motion_.stop();
        const qreal target=visible?1.0:0.0;
        if(!isVisible()||!studio_motion::enabled()||qFuzzyCompare(extension_,target)){settle();return;}
        // Keep the expanded geometry until the last label has retracted.
        // Otherwise Qt shrinks the tab bar before the right tabs can move.
        setEditorTabsVisible(true);
        motion_.setDuration(qMax(1,qRound(280*std::abs(target-extension_))));
        motion_.setStartValue(extension_);motion_.setEndValue(target);
        motion_.setCurrentTime(0);motion_.start();
    }
protected:
    void mousePressEvent(QMouseEvent* event)override{
        // The two mode tabs stay under the pointer throughout the transition.
        if(motion_.state()==QAbstractAnimation::Running&&
           event->position().x()>tabRect(firstEditor-1).right()){
            event->accept();return;
        }
        QTabBar::mousePressEvent(event);
    }
    void keyPressEvent(QKeyEvent* event)override{
        if(motion_.state()==QAbstractAnimation::Running){motion_.stop();settle();}
        QTabBar::keyPressEvent(event);
    }
    void paintEvent(QPaintEvent*)override{
        QPainter painter(this);
        const bool moving=motion_.state()==QAbstractAnimation::Running;
        const int anchor=tabRect(firstEditor-1).right()+1;
        int edge=anchor;
        for(int index=firstEditor;moving&&index<pastEditors;++index){
            const auto rect=tabRect(index);
            const auto amount=std::clamp((extension_-.22*(index-firstEditor))/.78,0.0,1.0);
            const int exposed=qRound(rect.width()*amount);
            if(exposed>0)
                drawTab(painter,index,rect.translated(edge+exposed-rect.right()-1,0),QRect(edge,0,exposed,height()),true);
            edge+=exposed;
        }
        const int offset=moving?edge-tabRect(pastEditors-1).right()-1:0;
        for(int index=0;index<count();++index){
            if(!isTabVisible(index)||(moving&&index>=firstEditor&&index<pastEditors))continue;
            auto rect=tabRect(index);
            if(index>=pastEditors)rect.translate(offset,0);
            drawTab(painter,index,rect,this->rect(),moving&&index>=pastEditors);
        }
    }
private:
    static constexpr int firstEditor=2;
    static constexpr int pastEditors=firstEditor+1;
    void setEditorTabsVisible(bool visible){
        auto* tabs=static_cast<QTabWidget*>(parentWidget());
        for(int index=firstEditor;index<pastEditors;++index)tabs->setTabVisible(index,visible);
    }
    void settle(){
        extension_=expanded_?1.0:0.0;
        setEditorTabsVisible(expanded_);update();
    }
    void drawTab(QPainter& painter,int index,const QRect& rect,const QRect& clip,bool moving){
        QStyleOptionTab option;initStyleOption(&option,index);
        if(index<firstEditor){
            const bool selected=index==selectedParameters_;
            option.state.setFlag(QStyle::State_Selected,selected);
            if(!selected)option.state&=~(QStyle::State_Enabled|QStyle::State_MouseOver);
        }
        if(moving)option.state&=~QStyle::State_MouseOver;
        painter.save();painter.setClipRect(clip,Qt::IntersectClip);
        painter.translate(rect.topLeft()-option.rect.topLeft());
        style()->drawControl(QStyle::CE_TabBarTab,&option,&painter,this);
        painter.restore();
    }
    int selectedParameters_=0;
    bool expanded_=false;
    qreal extension_=0.0;
    QVariantAnimation motion_{this};
};

class StabilityTabs final:public QTabWidget {
public:
    StabilityTabs(){setTabBar(new StabilityTabBar);}
    void selectParameters(int index){
        auto* bar=static_cast<StabilityTabBar*>(tabBar());
        bar->selectParameters(index);bar->showEditorTabs(index==1);
    }
};

class AuxiliaryNoticeBar final : public QWidget {
public:
    AuxiliaryNoticeBar(QTabWidget* tabs,QWidget* page,QWidget* selector,QHBoxLayout* footer,StudioMessage* notice)
        :QWidget(page),tabs_(tabs),page_(page),selector_(selector),footer_(footer),notice_(notice),
          measure_(StudioMessageRole::Warning,{},this) {
        setObjectName("AuxiliaryReportBar");
        setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
        auto* layout=new QVBoxLayout(this);
        layout->setContentsMargins(0,0,0,0);
        layout->addWidget(notice_);
        notice_->hide();
        tabs_->installEventFilter(this);
        page_->installEventFilter(this);
        connect(tabs_,&QTabWidget::currentChanged,this,[this]{place();});
        place();
    }

    QSize sizeHint() const override {return {preferredWidth_,height()};}
    QSize minimumSizeHint() const override {return {0,minimumHeight()};}

    void setWarnings(QStringList warnings) {
        warnings.removeDuplicates();
        if(warnings_==warnings)return;
        warnings_=std::move(warnings);
        place();
    }

protected:
    bool eventFilter(QObject*,QEvent* event) override {
        if(event->type()==QEvent::Resize)place();
        return false;
    }

private:
    int heightForWarnings(int width,int reservedHeight) {
        int height=reservedHeight;
        for(const auto& warning:warnings_){
            measure_.QLabel::setText(warning);
            height=qMax(height,measure_.heightForWidth(width));
        }
        return height;
    }

    void place() {
        const auto margins=page_->layout()->contentsMargins();
        const int cornerWidth=qMin(560,tabs_->width()-16
            -qMax(tabs_->tabBar()->sizeHint().width(),selector_->sizeHint().width()+margins.left()));
        measure_.setFont(notice_->font());
        measure_.QLabel::setText(QStringLiteral("\n"));
        const int twoLines=qMax(measure_.minimumHeight(),measure_.heightForWidth(420));
        // Qt keeps the page just below the tab bar even if a tall corner widget
        // extends further. Use the footer if the warning could cover its controls.
        const bool useCorner=tabs_->currentWidget()==page_&&cornerWidth>=420
            &&heightForWarnings(cornerWidth,twoLines)==twoLines;
        const int width=useCorner?cornerWidth:0;
        if(preferredWidth_!=width){
            preferredWidth_=width;
            updateGeometry();
        }
        if(useCorner){
            setFixedHeight(twoLines);
            if(tabs_->cornerWidget()!=this){
                footer_->removeWidget(this);
                tabs_->setCornerWidget(this);
                show();
            }
        }else{
            const int available=page_->contentsRect().width()-margins.left()-margins.right()
                -footer_->itemAt(0)->sizeHint().width()-footer_->spacing();
            setFixedHeight(heightForWarnings(qMax(1,available),twoLines));
            if(footer_->indexOf(this)<0){
                tabs_->setCornerWidget(nullptr);
                footer_->addWidget(this,1);
                show();
            }
        }
    }
    QTabWidget* tabs_;
    QWidget* page_;
    QWidget* selector_;
    QHBoxLayout* footer_;
    StudioMessage* notice_;
    StudioMessage measure_;
    QStringList warnings_;
    int preferredWidth_=0;
};

constexpr const char* AboveWaterFile="AboveWaterGeometry.txt";
constexpr const char* AuxiliaryFiles[]{"Bonjean.txt","SACs.txt","Weights.txt","Sterns.txt",AboveWaterFile};
QStringList auxiliaryTitles(){
    return {"Bonjean",uiText("横剖面面积"),uiText("重量"),uiText("首尾水线位置"),uiText("水线上方几何")};
}
QJsonObject aboveWaterGeometry(const QJsonObject& result){
    const auto rows=result["rows"].toArray();
    return rows.isEmpty()?QJsonObject{}:rows.first().toObject()["above_water_geometry"].toObject();
}
const std::array<std::pair<const char*,const char*>,4> DesignDimensions{{
    {"length","设计船长"},{"beam","设计船宽"},{"overall_length","船体总长"},{"overall_beam","最大宽度"}}};
HydroReportTable rightingArmSummary(const QJsonObject& result,const QString& unit,double lengthScale,const QString& mass){
    HydroReportTable table({uiText("GZ 曲线摘要"),
        {uiText("工况"),QString(uiText("目标排水量"))+" ("+mass+")",uiText("参数"),uiText("数值"),uiText("单位")},{},{0,2,4}});
    const QList<std::tuple<const char*,QString,QString,double>> fields{
        {"sampled_max_gz",uiText("采样点最大 GZ"),unit,lengthScale},
        {"sampled_max_gz_heel",uiText("采样点最大 GZ 对应横倾角"),"°",1},
        {"vanishing_angle",uiText("GZ 再次降至零的横倾角（插值）"),"°",1},
        {"gz_at_30",uiText("30° 时的 GZ（插值）"),unit,lengthScale},
        {"gz_area_0_30",uiText("0–30° 的 GZ 积分"),unit+"·rad",lengthScale},
        {"gz_area_0_40",uiText("0–40° 的 GZ 积分"),unit+"·rad",lengthScale},
        {"gz_area_30_40",uiText("30–40° 的 GZ 积分"),unit+"·rad",lengthScale}};
    for(const auto& entry:result["gz_summary"].toArray()){
        const auto curve=entry.toObject();
        const auto displacement=curve["target_displacement"];
        for(const auto& [key,label,units,scale]:fields){
            const auto value=curve.value(key);
            if(!value.isDouble())continue;
            const double displayed=value.toDouble()*scale;
            table.append({curve["case_name"].toString(),tableNumber::display(displacement.toDouble()),
                          label,tableNumber::display(displayed),units},{{},displacement,{},displayed});
        }
    }
    return table;
}
HydroReportTable legacyStabilitySummary(const QJsonObject& result,const QString& native,bool mm,const QString& mass){
    HydroReportTable table({uiText("稳性衡准"),
        {uiText("工况"),QString(uiText("目标排水量"))+" ("+mass+")",uiText("参数"),uiText("数值"),uiText("单位")},{},{0,2,4}});
    const auto inputs=result["inputs"].toObject();
    const int rule=inputs["legacy_rule"].toInt();
    using namespace fs::document::legacyStability;
    if(rule<=0||rule>=int(rules.size()))return table;
    const double metresToNative=native=="ft"?1/.3048:1.;
    const auto unit=lengthPresentation::symbol(native,mm);
    const double lengthScale=metresToNative*lengthPresentation::scale(native,mm);
    const QList<std::tuple<const char*,const char*,QString,double>> fields{
        {"bilge_keel_area","舭龙骨面积",native+"²",metresToNative*metresToNative},
        {"skeg_area","艉鳍面积",native+"²",metresToNative*metresToNative},
        {"wind_area","侧向受风面积",native+"²",metresToNative*metresToNative},
        {"wind_height","受风形心距设计水线高度",unit,lengthScale},
        {"wind_lever","风倾力臂",unit,lengthScale},
        {"deck_angle","甲板边缘入水角","°",1},
        {"downflooding_angle","进水角","°",1},
        {"initial_gm","初稳性高度 GM",unit,lengthScale},
        {"gm_reduction","稳心高度减量 ΔGM",unit,lengthScale},
        {"corrected_gm","修正后的初稳性高度",unit,lengthScale},
        {"minimum_corrected_gm","修正初稳性高度要求值",unit,lengthScale},
        {"minimum_max_gz","最大 GZ 要求值",unit,lengthScale},
        {"minimum_peak_angle","最大 GZ 对应横倾角要求值","°",1},
        {"minimum_vanishing_angle","GZ 再次降至零的横倾角要求值","°",1},
        {"minimum_area_0_30","0–30° 的 GZ 积分要求值",unit+"·rad",lengthScale},
        {"minimum_area_0_40","0–40° 的 GZ 积分要求值",unit+"·rad",lengthScale},
        {"minimum_area_30_40","30–40° 的 GZ 积分要求值",unit+"·rad",lengthScale},
        {"steady_wind_heel","稳态风横倾角","°",1},
        {"steady_wind_heel_limit","稳态风横倾角上限","°",1},
        {"weather_end_angle","复原面积积分终点","°",1},
        {"roll_amplitude","横摇幅值","°",1},
        {"dynamic_heel","动态倾侧极限角","°",1},
        {"dynamic_moment","极限倾侧力矩","kN·m",1},
        {"wind_moment","风倾力矩","kN·m",1},
        {"adverse_area","倾侧力臂积分",unit+"·rad",lengthScale},
        {"restoring_area","复原力臂积分",unit+"·rad",lengthScale},
        {"weather_k","气象衡准 K",{},1},
        {"minimum_weather_k","气象衡准 K 要求值",{},1},
        {"gz_30","30° 时的复原力臂",unit,lengthScale},
        {"moment_30","30° 时的复原力矩","kN·m",1},
        {"permissible_wind_speed","允许风速","m/s",1},
        {"navigation_category","航行类别",{},1}};
    for(const auto& entry:result["legacy_stability"].toArray()){
        const auto check=entry.toObject();
        const auto name=check["case_name"].toString();
        const auto displacement=check["target_displacement"];
        const auto shownMass=tableNumber::display(displacement.toDouble());
        const auto addText=[&](const QString& label,const QString& value){
            table.append({name,shownMass,label,value,{}},{{},displacement});
        };
        addText(uiText("稳性规则"),uiText(rules[size_t(rule)]));
        const int region=inputs["legacy_region"].toInt();
        if(rule!=3&&region>=0&&region<int(regions.size()))addText(uiText("航区"),uiText(regions[size_t(region)]));
        if(check["weather_basis"].isString())addText(uiText("积分依据"),check["weather_basis"].toString());
        const auto limit=check["weather_end_reason"].toString();
        if(limit=="angle_cap")addText(uiText("积分终止条件"),uiText("达到 50°"));
        else if(limit=="downflooding")addText(uiText("积分终止条件"),uiText("达到进水角"));
        else if(limit=="second_crossing")addText(uiText("积分终止条件"),uiText("阵风倾侧力臂与 GZ 的第二交点"));
        for(const auto& [key,label,units,factor]:fields){
            const auto number=check[key];
            if(!number.isDouble())continue;
            if(rule==3&&QStringList{"bilge_keel_area","skeg_area","deck_angle"}.contains(key))continue;
            if(rule==2&&QStringList{"deck_angle","gm_reduction","corrected_gm"}.contains(key))continue;
            const double display=number.toDouble()*factor;
            if(qstrcmp(key,"navigation_category")==0&&display==0){
                addText(uiText(label),uiText("未达到最低航行类别"));
                continue;
            }
            const auto caption=check["status"]=="provisional"&&qstrcmp(key,"weather_k")==0
                ?uiText("气象衡准 K（试算）"):uiText(label);
            table.append({name,shownMass,caption,tableNumber::display(display),units},{{},displacement,{},display});
        }
        if(check["status"]!="ok")addText(uiText("求解状态"),uiText(check["message"].toString()));
    }
    return table;
}
// Keep the three reading columns together even in a maximized window.
// Unused canvas stays outside the columns; units are not stretched across it.
class SingleHydroTable final:public QTableWidget {
public:
    SingleHydroTable(){
        setObjectName("HydroSingleResult");setProperty("studio_content_role","result_data");
        setColumnCount(3);setHorizontalHeaderLabels({uiText("参数"),uiText("数值"),uiText("单位")});
        auto face=font();face.setPointSizeF(13);setFont(face);
        verticalHeader()->hide();setFrameShape(QFrame::NoFrame);
        setShowGrid(false);setWordWrap(false);
        setItemDelegate(new StudioWidgetCellDelegate(this,QColor("#e2e9e5"),0));
        auto* number=horizontalHeaderItem(1);number->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
        horizontalHeaderItem(0)->setTextAlignment(Qt::AlignLeft|Qt::AlignVCenter);
        horizontalHeaderItem(2)->setTextAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    }
};
class HydroNumber final:public QDoubleSpinBox {
    QString textFromValue(double v)const override{
        QString text=QDoubleSpinBox::textFromValue(v);
        if(text.contains(locale().decimalPoint())){
            while(text.endsWith('0'))text.chop(1);
            if(text.endsWith(locale().decimalPoint()))text.chop(locale().decimalPoint().size());
        }return text;
    }
};
QColor curveColor(int index){return QColor::fromHsl((205+137*index)%360,165,115);}
QString full(double value){return QString::number(value,'g',17);}
const QStringList HydroLengthInputs{"draft","start","end","step","trim","lcg","tcg","vcg","legacy_wind_height","legacy_gm_reduction"};
QJsonArray displayedHydroRows(const QJsonObject& result,bool mm){
    const auto rows=result["rows"].toArray();
    if(!mm)return rows;
    const auto unit=lengthPresentation::nativeUnit(result["units"]=="imperial");
    const double scale=lengthPresentation::scale(unit,true);
    const QStringList lengths{"draft","trim","lwl","bwl","midship_x","kmt","kml","kn","gz","gz_integral",
        "bmt","bml","submerged_length","submerged_beam","lateral_centroid_x","lateral_centroid_z","bulb_section_x","bulb_centroid_z",
        "shell_draft_change","shell_estimated_draft","shell_gmt","shell_gml",
        "shell_transverse_form_lever","shell_transverse_righting_lever",
        "shell_longitudinal_form_lever","shell_longitudinal_righting_lever",
        "longitudinal_residual","lcg","tcg","vcg","gg0","aft_draft","forward_draft","required_gz","gz_margin"};
    QJsonArray shown;
    for(const auto& entry:rows){
        auto row=entry.toObject();
        for(const auto& key:lengths)if(row.value(key).isDouble())row[key]=row.value(key).toDouble()*scale;
        for(const auto* key:{"buoyancy","waterplane_cog","weight_cog"})if(row.value(key).isArray()){
            auto values=row.value(key).toArray();
            for(qsizetype i=0;i<values.size();++i)
                if(values.at(i).isDouble())values.replace(i,values.at(i).toDouble()*scale);
            row[key]=values;
        }
        shown.append(row);
    }
    return shown;
}
QJsonValue displayedHydroInput(const QJsonObject& inputs,const QString& key,const QString& unit,bool mm){
    return lengthPresentation::value(inputs.value(key),unit,mm&&HydroLengthInputs.contains(key));
}
QString list(const QJsonArray& data){
    QStringList parts;for(const auto& v:data)parts<<tableNumber::display(v.toDouble());return parts.join(", ");
}
QJsonValue value(const QJsonObject& row,const QString& key){
    if(key=="gz_assessment"&&row.contains("required_gz")){
        const auto margin=row["gz_margin"];
        return !margin.isDouble()?uiText("未评估"):margin.toDouble()>=0?uiText("满足"):uiText("不满足");
    }
    const auto parts=key.split('.');if(parts.size()!=2)return row[key];const auto a=row[parts[0]].toArray();const int i=parts[1].toInt();return i<a.size()?a[i]:QJsonValue{};
}
QString hydroMessage(const QString& source){
    // The solver may group several independent diagnostics into one notice.
    auto lines=source.split('\n');
    for(auto& line:lines)if(!line.trimmed().isEmpty())line=uiText(line.trimmed());
    return lines.join('\n');
}
QString singleHydroIssue(const QJsonObject& result){
    const auto rows=result["rows"].toArray();
    const auto row=rows.isEmpty()?QJsonObject{}:rows.first().toObject();
    const auto issue=hydroMessage(row["message"].toString());
    if(!issue.isEmpty())return issue;
    if(row["status"]!="ok")return uiText("未得到有效结果");
    if(row["partial"].toBool())return uiText("部分量未提供");
    return {};
}
struct DraftTable {
    QString title;
    QStringList keys;
};
QPair<QString,QString> splitUnit(const QString& heading){
    const auto pos=heading.lastIndexOf(" (");
    if(pos<0||!heading.endsWith(')'))return {heading,{}};
    return {heading.left(pos),heading.mid(pos+2,heading.size()-pos-3)};
}
QString reportNumber(double value,const QString& key={}){
    if((key=="buoyancy.1"||key=="waterplane_cog.1")&&std::abs(value)<1e-12)return "0";
    return tableNumber::display(value);
}
QString skippedWaterlineNotice(const QJsonObject& data,const QString& unit){
    QStringList elevations;
    for(const auto& z:data["skipped_waterlines"].toArray())elevations.append(QString::number(z.toDouble(),'g',8));
    if(elevations.isEmpty())return {};
    const auto leak=QString::number(data["waterline_leak_z"].toDouble(),'g',8);
    const auto message=data["status"]=="error"?
        uiText("所有水线均高于船体最低漏点 Z = %1 %2。水线 Z = %3 %2。"):
        uiText("船体最低漏点 Z = %1 %2。已跳过水线 Z = %3 %2。");
    return QString(message).arg(leak,unit,elevations.join(", "));
}
report::Table aboveWaterTable(const QJsonObject& geometry,bool metric){
    const QString unit=metric?"m":"ft";
    report::Table table{uiText("水线上方几何"),{uiText("参数"),uiText("数值"),uiText("单位")},{},{0,1,2},{56,25,19},520};
    auto add=[&](const char* key,const QString& label,const QString& units){
        if(const auto value=geometry[key];value.isDouble())table.rows.append({label,reportNumber(value.toDouble()),units});
    };
    add("wind_projection_area",uiText("横向受风投影面积"),unit+"²");
    add("wind_centroid_height",uiText("投影形心距水线高度"),unit);
    add("deck_edge_min_height",uiText("甲板边缘距水线的最小高度"),unit);
    add("deck_edge_min_height_percent_loa",uiText("甲板边缘最小高度占船体总长"),"%");
    add("legacy_opening_height",uiText("最低敞口点距设计水线高度"),unit);
    add("legacy_opening_height_percent",uiText("最低敞口高度占船体总长"),"%");
    add("legacy_stability_estimate",uiText("旧版稳性估算系数"),{});
    add("wind_centroid_x",uiText("投影形心 X（水线坐标系）"),unit);
    add("wind_centroid_z",uiText("投影形心 Z（水线坐标系）"),unit);
    add("wind_centroid_distance_from_fp",uiText("投影形心距艏垂线的纵向距离"),unit);
    return table;
}
class AuxiliaryTable final:public QAbstractTableModel {
public:
    AuxiliaryTable(const QJsonObject& result,const QString& file,bool metric,const QStringList& layerLabels,QObject* parent)
        :QAbstractTableModel(parent),file_(file),waterlines_(result["waterlines"].toArray()),stations_(result["stations"].toArray()){
        const QString unit=metric?"m":"ft";
        const auto length=" ("+unit+")";
        if(file_==AboveWaterFile){
            auto table=aboveWaterTable(result,metric);
            headers_=std::move(table.headers);geometryRows_=std::move(table.rows);
            rowCount_=int(geometryRows_.size());
        }else if(file_=="Weights.txt"){
            headers_={uiText("图层"),uiText("面"),uiText("面积")+QString(" (")+unit+"²)",
                uiText("重量")+QString(metric?" (t)":" (long ton)"),"X"+length,"Y"+length,"Z"+length,"X min"+length,"X max"+length,
                uiText("厚度")+QString(metric?" (mm)":" (in)")};
            for(const auto& entry:result["layers"].toArray()){
                auto layer=entry.toObject();
                const auto ordinal=layer["index"].toInt(-1);
                if(layer["name_generated"].toBool())
                    layer["name"]=QString(uiText("图层"))+" "+QString::number(ordinal);
                else if(layer["name"].toString().trimmed().isEmpty())
                    layer["name"]=layerLabels.value(ordinal,QString(uiText("图层"))+" "+QString::number(ordinal));
                const auto faces=layer["faces"].toArray();
                layers_.append({layer,faces,rowCount_});
                rowCount_+=1+int(faces.size());
            }
        }else if(file_=="Bonjean.txt"){
            rowCount_=int(stations_.size());headers_<<"X"+length;
            for(const auto& row:waterlines_)headers_<<reportNumber(row.toObject()["draft"].toDouble());
        }else{
            rowCount_=int(waterlines_.size());
            const auto waterlineHeading=uiText("水线 Z")+length;
            headers_<<(file_=="SACs.txt"
                ? QString(uiText("横剖站 X (%1)")).arg(unit)+'\n'+waterlineHeading
                : waterlineHeading);
            if(file_=="Sterns.txt")headers_<<uiText("尾端 X")+length<<uiText("首端 X")+length;
            else for(const auto& station:stations_)headers_<<reportNumber(station.toDouble());
        }
    }
    int rowCount(const QModelIndex& parent={})const override{return parent.isValid()?0:rowCount_;}
    int columnCount(const QModelIndex& parent={})const override{return parent.isValid()?0:int(headers_.size());}
    QVariant headerData(int index,Qt::Orientation orientation,int role)const override{
        return role==Qt::DisplayRole&&orientation==Qt::Horizontal?QVariant(headers_.value(index)):QVariant{};
    }
    QVariant data(const QModelIndex& index,int role)const override{
        if(!index.isValid())return {};
        const int col=index.column();
        if(role==Qt::TextAlignmentRole)return int(Qt::AlignVCenter|((file_=="Weights.txt"||file_==AboveWaterFile)&&col==0?Qt::AlignLeft:Qt::AlignRight));
        if(role!=Qt::DisplayRole&&role!=Qt::ToolTipRole&&role!=spreadsheet::ValueRole)return {};
        if(file_==AboveWaterFile)return geometryRows_.at(index.row()).value(col);
        QJsonValue cell;
        if(file_=="Weights.txt"){
            const auto row=std::upper_bound(layers_.cbegin(),layers_.cend(),index.row(),[](int row,const Layer& layer){return row<layer.start;})-1;
            const bool summary=index.row()==row->start;
            const auto item=summary?row->data:row->faces[index.row()-row->start-1].toObject();
            if(col==0){
                const auto name=row->data["name"].toString();
                return name.trimmed().isEmpty()?QString(uiText("图层"))+" "+QString::number(row->data["index"].toInt()):name;
            }
            if(summary&&col==1)return QString(uiText("合计"));
            if(col==9)cell=row->data["thickness"];
            else if(col>=4&&col<=6)cell=item["cog"].toArray().at(col-4);
            else{
                static const char* keys[]{"","child","area","weight","","","","xmin","xmax"};
                cell=item[summary&&col==2?"surface_area":keys[col]];
            }
        }else if(file_=="Bonjean.txt"){
            cell=col==0?stations_[index.row()]:waterlines_[col-1].toObject()["bonjean_areas"].toArray()[index.row()];
        }else{
            const auto row=waterlines_[index.row()].toObject();
            if(col==0)cell=row["waterline_z"];
            else if(file_=="Sterns.txt")cell=row[col==1?"aft_x":"fore_x"];
            else cell=row[file_=="SACs.txt"?"sac_areas":"bonjean_areas"].toArray().at(col-1);
        }
        if(role==spreadsheet::ValueRole)return cell.toVariant();
        if(!cell.isDouble())return QStringLiteral("—");
        return role==Qt::ToolTipRole?full(cell.toDouble()):reportNumber(cell.toDouble());
    }
private:
    struct Layer{QJsonObject data;QJsonArray faces;int start;};
    QString file_;QJsonArray waterlines_,stations_;QStringList headers_;QList<Layer> layers_;QList<QStringList> geometryRows_;int rowCount_=0;
};
class StabilityRuleLayout final : public QVBoxLayout {
public:
    StabilityRuleLayout(QWidget* panel,QWidget* caption,StudioOptionButtons* choices)
        :QVBoxLayout(panel),caption_(caption),choices_(choices){
        setContentsMargins(0,0,0,0);
        auto* flow=choices_->option(0)->parentWidget()->layout();
        // Let the caption wrap with the options as the first item in their flow.
        // This keeps the same buttons and paint surface for the selection animation.
        QList<QLayoutItem*> options;
        while(auto* item=flow->takeAt(0))options.append(item);
        const int padding=std::max(0,choices_->option(0)->sizeHint().height()-caption_->sizeHint().height());
        caption_->setContentsMargins(0,padding/2,0,padding-padding/2);
        flow->addWidget(caption_);
        for(auto* item:options)flow->addItem(item);
        addWidget(choices_);
    }
    QSize minimumSize()const override{
        auto size=QVBoxLayout::minimumSize();
        const int gap=choices_->option(0)->parentWidget()->layout()->spacing();
        const int firstRow=caption_->sizeHint().width()+gap+choices_->option(0)->sizeHint().width();
        size.setWidth(std::max(size.width(),firstRow));
        for(int first=0;first+1<choices_->count();first+=2){
            const auto* left=choices_->option(first);
            const auto* right=choices_->option(first+1);
            size.setWidth(std::max(size.width(),left->sizeHint().width()+gap+right->sizeHint().width()));
        }
        return size;
    }
private:
    QWidget* caption_;
    StudioOptionButtons* choices_;
};

class HydroPlot final:public QWidget {
public:
    QJsonObject result;QString lengthUnit;
    explicit HydroPlot(QWidget* p):QWidget(p){setMinimumSize(400,280);}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),QColor(250,252,253));p.setRenderHint(QPainter::Antialiasing);
        QRectF area=QRectF(rect()).adjusted(65,35,-25,-55);double xmin=1e300,xmax=-1e300,ymin=0,ymax=0;
        const auto rows=result["rows"].toArray();
        const auto x=[](const QJsonObject& row){return row["draft"].toDouble();};
        const auto y=[](const QJsonObject& row){return row["displacement"].toDouble();};
        for(auto v:rows){auto r=v.toObject();if(r["status"]!="ok")continue;xmin=std::min(xmin,x(r));xmax=std::max(xmax,x(r));ymin=std::min(ymin,y(r));ymax=std::max(ymax,y(r));}
        if(xmin>xmax){const QString text=uiText("尚无可绘制的结果");const qreal w=qMin(460,width()-24);const qreal h=studioMessageHeight(p,text,w);paintStudioMessage(p,QRectF((width()-w)/2,(height()-h)/2,w,h),text,StudioMessageRole::Explanation);return;}
        if(xmax==xmin)xmax=xmin+1;
        if(ymax==ymin)ymax=ymin+1;
        auto map=[&](double a,double b){return QPointF(area.left()+(a-xmin)/(xmax-xmin)*area.width(),area.bottom()-(b-ymin)/(ymax-ymin)*area.height());};
        p.setPen(QColor(215,222,229));
        for(int i=0;i<=5;++i){double xx=xmin+(xmax-xmin)*i/5,yy=ymin+(ymax-ymin)*i/5;p.drawLine(map(xx,ymin),map(xx,ymax));p.drawLine(map(xmin,yy),map(xmax,yy));
            p.setPen(QColor(65,75,85));p.drawText(QRectF(map(xx,ymin)+QPointF(-35,5),QSizeF(70,20)),Qt::AlignCenter,QString::number(xx,'g',5));
            p.drawText(QRectF(0,map(xmin,yy).y()-10,60,20),Qt::AlignRight|Qt::AlignVCenter,QString::number(yy,'g',5));p.setPen(QColor(215,222,229));}
        p.setPen(QColor(45,55,65));p.drawText(QRectF(0,5,width(),25),Qt::AlignCenter,uiText("排水量 (")+(result["units"]=="metric"?QString("t"):QString("long ton"))+")");
        p.drawText(QRectF(0,height()-30,width(),25),Qt::AlignCenter,uiText("吃水 (")+lengthUnit+")");
        QPainterPath path;bool connected=false;
        p.setPen(QPen(curveColor(0),1.8));
        for(const auto& value:rows){
            const auto row=value.toObject();
            if(row["status"]!="ok"){connected=false;continue;}
            const auto point=map(x(row),y(row));
            if(connected)path.lineTo(point);else path.moveTo(point);
            connected=true;p.drawEllipse(point,2,2);
        }
        p.drawPath(path);
    }
};
}
HydroDialog::HydroDialog(ModelSession& session,const QString& mode,const QJsonObject& defaults,bool hidden,QWidget* parent)
    :QDialog(parent),session_(session),mode_(mode){
    setStudioWindowIcon(this,"Hydrostatics");
    setAttribute(Qt::WA_DontShowOnScreen,hidden);setProperty("hydro_dialog",mode);resize(1180,760);
    const QString titleSource=mode=="single"?"设计静水力":mode=="table"?"静水力吃水表":"稳性曲线与平衡";
    setProperty("calculation_title_source",titleSource);setWindowTitle(uiText(titleSource));
    auto* layout=new QVBoxLayout(this);
    const auto makeForm=[](QVBoxLayout* layout){
        auto* form=new QFormLayout;layout->addLayout(form);
        form->setVerticalSpacing(14);form->setHorizontalSpacing(16);form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        return form;
    };
    auto* parameters=new QWidget;auto* left=new QVBoxLayout(parameters);auto* form=makeForm(left);
    QWidget* loadingParameters=nullptr;QVBoxLayout* loadingLayout=nullptr;
    auto* fieldSet=&fields_;auto* labelSet=&fieldLabels_;
    const auto m=session.model();const QString unit=m->units=="metric"?"m":"ft",mass=m->units=="metric"?"t":"long ton";
    auto addField=[&](const QString& key,const QString& title,QWidget* field){
        field->setProperty("field",key);fieldSet->insert(key,field);
        if(title.isEmpty())form->addRow(calculationInput::caption(field,field,key));
        else{
            auto* label=new QLabel(title);label->setWordWrap(true);label->setBuddy(field);
            label->setProperty("hydro_field_label",key);
            labelSet->insert(key,label);
            form->addRow(calculationInput::caption(label,field,key),field);
        }
    };
    auto num=[&](QString key,QString label,double initial,double low=-1e9,double high=1e9){auto* n=new HydroNumber;n->setDecimals(12);n->setRange(low,high);n->setKeyboardTracking(false);n->setSingleStep(.1);n->setValue(initial);addField(key,label,n);};
    auto check=[&](QString key,QString label,bool initial){auto* n=new QCheckBox(label);n->setChecked(initial);addField(key,{},n);};
    const auto saved=defaults[QString("saved_")+mode+"_inputs"].toObject();
    if(mode=="single"){num("draft",uiText("吃水 (")+unit+")",saved["draft"].toDouble(m->draft),0,1e6);num("heel",uiText("横倾角 (°)"),saved["heel"].toDouble(),-85,85);}
    const auto range=mode=="table"&&saved.isEmpty()?defaults["saved_table_range"].toObject():saved;
    if(mode=="table"){
        num("start",uiText("起始吃水 (")+unit+")",range["start"].toDouble(std::max(0.,defaults["start"].toDouble())),0,1e6);
        num("end",uiText("终止吃水 (")+unit+")",range["end"].toDouble(std::max(m->draft,defaults["end"].toDouble())),0,1e6);
        const double step=defaults["step"].toDouble();
        num("step",uiText("吃水间隔 (")+unit+")",range["step"].toDouble(step>0?step:std::max(.001,m->draft/10)),.000001,1e6);
    }
    const double trim=defaults[mode=="cross"?"cross_trim":"trim"].toDouble();
    num("trim",uiText("纵倾差 (")+unit+")",range["trim"].toDouble(trim),-m->length,m->length);
    if(mode=="cross"){
        auto* history=new QUndoStack(this);
        bindDraftHistory(this,*history,[this]{return !session_.busy();});
        loadingBook_=saved["loading_book"].toObject();
        if(saved.contains("gz_criteria"))loadingBook_["criteria"]=saved["gz_criteria"];
        useLoadingBook_=saved["use_loading_book"].toBool();
        auto displacements=defaults["displacements"].toArray();if(displacements.isEmpty())displacements.append(defaults["design_displacement"].toDouble(1));
        auto angles=defaults["angles"].toArray();if(angles.isEmpty())angles=QJsonArray{0,5,10,15,20,30,40,50,60};
        const auto numberList=[&](const QString& key,const QString& title,const QJsonValue& value,const QJsonArray& fallback,int limit,double min,double max){
            auto* field=new HydroNumberList(limit,min,max,*history);
            field->setValues(value.isString()||value.isArray()?value:QJsonValue(fallback));
            field->setProperty("field",key);fieldSet->insert(key,field);
            auto* label=new QLabel(title);label->setWordWrap(true);label->setBuddy(field);
            label->setProperty("hydro_field_label",key);labelSet->insert(key,label);
            field->setCaption(calculationInput::caption(label,field,key));
            form->addRow(field);
        };
        numberList("displacements",uiText("排水量 (")+mass+")",saved["displacements"],displacements,100,1e-6,1e9);
        numberList("angles",uiText("横倾角 (°)"),saved["angles"],angles,181,-180,180);
        num("lcg",uiText("重心 X (")+unit+")",saved["lcg"].toDouble((m->minimum.x+m->maximum.x)/2));
        num("tcg",uiText("重心 Y (")+unit+")",saved["tcg"].toDouble());
        num("vcg",uiText("重心 Z (")+unit+")",saved["vcg"].toDouble(defaults["vcg"].toDouble()));
        const auto freeTrim=saved["free_trim"].toBool(defaults["free_trim"].toBool());
        check("free_trim",uiText("求解自由纵倾平衡"),freeTrim);

        loadingParameters=new QWidget;loadingLayout=new QVBoxLayout(loadingParameters);form=makeForm(loadingLayout);
        fieldSet=&loadingFields_;labelSet=&loadingFieldLabels_;
        const auto loadingSaved=saved["loading_parameters"].isObject()?saved["loading_parameters"].toObject():saved;
        num("trim",uiText("纵倾差 (")+unit+")",loadingSaved["trim"].toDouble(range["trim"].toDouble(trim)),-m->length,m->length);
        loadingEditor_=new loadingEditor::Workspace(this,loadingBook_,*history,m,defaults,
            [this](const std::optional<QJsonObject>& weights){
                bool changed=false;
                if(weights){
                    auto book=*weights;
                    book["criteria"]=loadingBook_.value("criteria").toArray();
                    changed=book!=loadingBook_;
                    if(changed)loadingBook_=book;
                }
                refreshLoadingSummary();refreshState();
                if(useLoadingBook_&&!result_.isEmpty()&&(changed||result_["inputs"].toObject()["loading_book"]!=loadingEditor_->effectiveBook(loadingBook_)))
                    status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);
            },
            [this](const std::optional<QJsonArray>& criteria){
                const bool changed=criteria&&*criteria!=loadingBook_.value("criteria").toArray();
                if(changed){
                    if(loadingBook_.contains("cases")||!criteria->isEmpty())loadingBook_["criteria"]=*criteria;
                    else loadingBook_.remove("criteria");
                }
                refreshState();
                if(changed&&!result_.isEmpty())
                    status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);
            });
        loadingSummary_=new QWidget;auto* summaryLayout=new QVBoxLayout(loadingSummary_);
        summaryLayout->setContentsMargins(0,0,0,0);summaryLayout->setSpacing(6);
        loadingSummaryTitle_=new QLabel;loadingSummaryTitle_->setWordWrap(true);
        QFont titleFont=loadingSummaryTitle_->font();titleFont.setBold(true);loadingSummaryTitle_->setFont(titleFont);
        summaryLayout->addWidget(loadingSummaryTitle_);
        loadingValues_=new QTableWidget;loadingValues_->setObjectName("HydroLoadingValues");
        loadingValues_->setColumnCount(5);loadingValues_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        loadingValues_->setSelectionMode(QAbstractItemView::SingleSelection);
        loadingValues_->verticalHeader()->hide();loadingValues_->setMinimumWidth(0);
        loadingValues_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        setStudioHeaderGroups(loadingValues_,{});
        connect(loadingValues_->horizontalHeader(),&QHeaderView::geometriesChanged,loadingValues_,[this]{
            const int height=loadingValues_->horizontalHeader()->height()
                +qMin(4,loadingValues_->rowCount())*loadingValues_->verticalHeader()->defaultSectionSize()+16;
            if(loadingValues_->maximumHeight()!=height)loadingValues_->setFixedHeight(height);
        });
        applyStudioScrollbars(loadingValues_);configureStudioResultTable(loadingValues_);
        summaryLayout->addWidget(loadingValues_);form->addRow(loadingSummary_);
        loadingNotice_=new StudioMessage(StudioMessageRole::Warning,{},this);
        loadingNotice_->setObjectName("HydroLoadingNotice");
        numberList("angles",uiText("横倾角 (°)"),loadingSaved["angles"],angles,181,-180,180);
        check("free_trim",uiText("求解自由纵倾平衡"),loadingSaved["free_trim"].toBool(freeTrim));
        translateLoadingInputs();refreshLoadingSummary();

        auto* legacyBox=new QGroupBox(uiText("稳性衡准"));
        legacyStabilityPanel_=legacyBox;
        auto* legacyLayout=new QVBoxLayout(legacyBox);
        form=makeForm(legacyLayout);
        fieldSet=&legacyFields_;
        labelSet=&legacyFieldLabels_;
        const auto populateChoice=[&](QComboBox* combo,const char* key,const auto& options){
            for(auto item:options)combo->addItem(uiText(item));
            combo->setCurrentIndex(std::clamp(saved[key].toInt(),0,combo->count()-1));
        };
        // Span the form columns so later rows can start beneath the caption.
        auto* rule=new StudioOptionButtons;
        populateChoice(rule,"legacy_rule",fs::document::legacyStability::rules);
        rule->setProperty("field","legacy_rule");
        legacyFields_.insert("legacy_rule",rule);
        auto* ruleLabel=new QLabel(uiText("稳性规则"));
        ruleLabel->setProperty("hydro_field_label","legacy_rule");
        ruleLabel->setBuddy(rule);
        legacyFieldLabels_.insert("legacy_rule",ruleLabel);
        auto* rulePanel=new QWidget;
        new StabilityRuleLayout(rulePanel,calculationInput::caption(ruleLabel,rule,"legacy_rule"),rule);
        form->addRow(rulePanel);
        const auto& regions=fs::document::legacyStability::regions;
        auto* region=regions.size()<=5?static_cast<QComboBox*>(new StudioOptionButtons):new QComboBox;
        populateChoice(region,"legacy_region",regions);
        addField("legacy_region",uiText("航区"),region);
        num("legacy_bilge_keel_area",QString(uiText("舭龙骨面积"))+" ("+unit+"²)",saved["legacy_bilge_keel_area"].toDouble(),0,1e9);
        num("legacy_skeg_area",QString(uiText("艉鳍面积"))+" ("+unit+"²)",saved["legacy_skeg_area"].toDouble(),0,1e9);
        num("legacy_wind_area",QString(uiText("侧向受风面积"))+" ("+unit+"²)",saved["legacy_wind_area"].toDouble(),0,1e9);
        num("legacy_wind_height",QString(uiText("受风形心距设计水线高度"))+" ("+unit+")",saved["legacy_wind_height"].toDouble(),0,1e6);
        num("legacy_gm_reduction",QString(uiText("稳心高度减量 ΔGM"))+" ("+unit+")",saved["legacy_gm_reduction"].toDouble(),0,1e6);
        num("legacy_deck_angle",uiText("甲板边缘入水角 (°)"),saved["legacy_deck_angle"].toDouble(90),0,180);
        num("legacy_downflooding_angle",uiText("进水角 (°)"),saved["legacy_downflooding_angle"].toDouble(-1),-1,180);
        auto* flooding=qobject_cast<QDoubleSpinBox*>(legacyFields_["legacy_downflooding_angle"]);
        flooding->setSpecialValueText(uiText("未核实"));
        flooding->setToolTip(uiText("首个可能导致进水的开口浸没时的横倾角。所选工况的进水角不同时，请分别计算。"));
        for(auto key:{"legacy_wind_area","legacy_wind_height"})
            legacyFields_[key]->setToolTip(uiText("填 0 时从设计水线以上的船体几何提取。"));
        QHash<QWidget*,QWidget*> ruleCaptions;
        for(auto* field:legacyFields_){
            if(field==rule)continue;
            auto* caption=form->labelForField(field);
            ruleCaptions.insert(field,caption);
            retainStudioSpace(*field);
            retainStudioSpace(*caption);
        }
        // QFormLayout collapses hidden rows. A grid keeps the layout items
        // and their geometry while either widget in a row is hidden.
        auto* fixedRows=new QGridLayout;
        fixedRows->setHorizontalSpacing(form->horizontalSpacing());
        fixedRows->setVerticalSpacing(form->verticalSpacing());
        fixedRows->setColumnStretch(1,1);
        for(int row=0;form->rowCount()>0;++row){
            const auto parts=form->takeRow(0);
            if(parts.labelItem)fixedRows->addItem(parts.labelItem,row,0);
            fixedRows->addItem(parts.fieldItem,row,parts.labelItem?1:0,1,parts.labelItem?1:2);
        }
        legacyLayout->removeItem(form);
        delete form;
        legacyLayout->addLayout(fixedRows);
        const auto showRuleFields=[this,ruleCaptions](int selected){
            for(auto it=legacyFields_.cbegin();it!=legacyFields_.cend();++it){
                const auto& key=it.key();
                if(key=="legacy_rule")continue;
                const bool heelRule=fs::document::legacyStability::usesWeatherAreas(selected);
                const bool visible=selected!=0&&(key!="legacy_region"||selected!=3)&&
                     ((key!="legacy_bilge_keel_area"&&key!="legacy_skeg_area")||selected!=3)&&
                     (key!="legacy_gm_reduction"||selected!=2)&&
                     ((key!="legacy_deck_angle"&&key!="legacy_downflooding_angle")||heelRule);
                it.value()->setVisible(visible);
                ruleCaptions.value(it.value())->setVisible(visible);
            }
        };
        connect(rule,qOverload<int>(&QComboBox::currentIndexChanged),legacyBox,showRuleFields);
        showRuleFields(rule->currentIndex());
        configureStudioNumericForms(legacyBox);
    }
    run_=new QPushButton(uiText("计算"));run_->setProperty("hydro_action","calculate");cancel_=new QPushButton(uiText("取消计算"));cancel_->setProperty("hydro_action","cancel");
    auto* controlsPanel=new QWidget;
    auto* controls=new QHBoxLayout(controlsPanel);controls->setContentsMargins(0,0,0,0);
    controls->addWidget(run_);controls->addWidget(cancel_);controls->addStretch();
    (useLoadingBook_?loadingLayout:left)->addWidget(controlsPanel);
    left->addStretch();
    const auto parameterScroll=[](QWidget* content){
        auto* scroll=new QScrollArea;
        scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(content);applyStudioScrollbars(scroll);
        return scroll;
    };
    layerChoice_=new CalculationLayers(CalculationLayers::Hydro);
    layerChoice_->setModel(m);
    const auto withCriteria=[](QWidget* inputs,QVBoxLayout*& criteriaHost,QVBoxLayout*& layerHost,bool criteria){
        auto* canvas=new QWidget;
        auto* columns=new QHBoxLayout(canvas);
        columns->setContentsMargins(0,0,0,0);columns->setSpacing(14);
        columns->addWidget(inputs,1);
        auto* slot=new QWidget;
        criteriaHost=new QVBoxLayout(slot);
        criteriaHost->setContentsMargins(0,0,0,0);
        criteriaHost->addStretch();
        if(criteria)columns->addWidget(slot,1);else{slot->setParent(canvas);slot->hide();}
        auto* right=new QWidget;right->setMinimumWidth(180);right->setMaximumWidth(270);
        layerHost=new QVBoxLayout(right);layerHost->setContentsMargins(0,0,0,0);
        columns->addWidget(right,1);
        return canvas;
    };
    configureStudioNumericForms(parameters);
    QVBoxLayout *manualCriteria=nullptr,*namedCriteria=nullptr;
    QVBoxLayout *manualLayers=nullptr,*namedLayers=nullptr;
    parameterPage_=parameterScroll(withCriteria(parameters,manualCriteria,manualLayers,bool(loadingParameters)));
    manualLayers->addWidget(layerChoice_);
    parameterPage_->setProperty("calculation_page","general");
    tabs_=loadingParameters?new StabilityTabs:new QTabWidget;layout->addWidget(tabs_,1);
    tabs_->addTab(parameterPage_,uiText("参数表"));
    if(loadingParameters){
        loadingLayout->addStretch();
        configureStudioNumericForms(loadingParameters);
        loadingPage_=new QWidget;
        loadingPage_->setProperty("calculation_page","loading_parameters");
        auto* namedLayout=new QVBoxLayout(loadingPage_);
        namedLayout->setContentsMargins(0,0,0,0);
        namedLayout->addWidget(parameterScroll(withCriteria(loadingParameters,namedCriteria,namedLayers,true)),1);
        namedLayout->addWidget(loadingNotice_);
        auto* criterionHost=useLoadingBook_?namedCriteria:manualCriteria;
        (useLoadingBook_?namedLayers:manualLayers)->addWidget(layerChoice_);
        if(auto* include=findChild<QCheckBox*>("include_arrangement"))
            connect(include,&QCheckBox::toggled,this,[this]{
                if(useLoadingBook_&&!result_.isEmpty())status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);
            });
        criterionHost->insertWidget(0,loadingEditor_->criteriaPanel());
        criterionHost->insertWidget(1,legacyStabilityPanel_);
        loadingEditor_->criteriaPanel()->show();
        tabs_->addTab(loadingPage_,uiText("参数表（装载工况）"));
        tabs_->addTab(loadingEditor_->casesPage(),uiText("装载工况"));
        if(useLoadingBook_)tabs_->setCurrentWidget(loadingPage_);
        static_cast<StabilityTabs*>(tabs_)->selectParameters(tabs_->currentIndex());
    }
    if(mode=="single")table_=new SingleHydroTable;
    else table_=new SolveStatusTable;
    table_->setProperty("hydro_result_table",true);table_->setProperty("calculation_page","results");
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);table_->setAlternatingRowColors(false);tabs_->addTab(table_,uiText("结果表"));
    applyStudioScrollbars(table_);
    configureStudioResultTable(table_,mode=="single",mode=="single"?0:-1);
    auto* plotPage=new QWidget;plotPage->setObjectName("HydroCurvePage");plotPage->setProperty("calculation_page","curve");
    auto* plotLayout=new QVBoxLayout(plotPage);plotLayout->setContentsMargins(0,0,0,0);
    if(mode=="cross"){
        plot_=new CalculationPlot(plotPage);
        plot_->setObjectName("HydroStabilityChart");
    }else{
        auto* plot=new HydroPlot(plotPage);plot->lengthUnit=unit;plot_=plot;
    }
    plotLayout->addWidget(plot_,1);
    tabs_->addTab(plotPage,uiText("曲线"));
    tabs_->setTabVisible(tabs_->indexOf(plotPage),mode!="single");
    reportPage_=new HydroReportPage;reportPage_->setObjectName("HydroReport");reportPage_->setProperty("calculation_page","report");tabs_->addTab(reportPage_,uiText("报告"));
    if(mode=="cross"){
        comparison_=new QTableWidget;comparison_->setObjectName("LoadingComparison");comparison_->setProperty("calculation_page","comparison");
        comparison_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        comparison_->verticalHeader()->hide();
        applyStudioScrollbars(comparison_);configureStudioResultTable(comparison_,true);
        tabs_->addTab(comparison_,uiText("工况对比"));tabs_->setTabVisible(tabs_->indexOf(comparison_),false);
        impact_=new QTableWidget;impact_->setObjectName("EquipmentImpact");
        impact_->setProperty("calculation_page","equipment_impact");
        impact_->setEditTriggers(QAbstractItemView::NoEditTriggers);impact_->verticalHeader()->hide();
        applyStudioScrollbars(impact_);configureStudioResultTable(impact_,true);
        tabs_->addTab(impact_,uiText("设备影响"));tabs_->setTabVisible(tabs_->indexOf(impact_),false);
    }
    if(mode=="single"){
        auxiliaryPage_=new QWidget;auxiliaryPage_->setProperty("calculation_page","auxiliary");auto* box=new QVBoxLayout(auxiliaryPage_);
        box->setSpacing(12);tabs_->addTab(auxiliaryPage_,uiText("附加表"));
        auxiliaryNotice_=new StudioMessage(StudioMessageRole::Warning);
        auxiliaryNotice_->setObjectName("AuxiliaryReportNotice");
        auxiliaryNotice_->setProperty("studio_message_fixed_slot",true);
        auto* selector=new QWidget;selector->setObjectName("AuxiliaryReportSelector");
        setStudioStyle(selector,
            "QWidget#AuxiliaryReportSelector {background:#eef3f0;border:1px solid #d7e3dd;border-radius:6px;}"
            "QToolButton {color:#315d57;background:transparent;border:1px solid transparent;border-radius:4px;padding:7px 14px;}"
            "QToolButton:hover {background:#e3eee8;}"
            "QToolButton:checked {color:#124f47;background:#d5e9df;border-color:#adcfc0;}"
            "QToolButton:disabled {color:#8d9994;}");
        auto* choices=new QHBoxLayout(selector);choices->setContentsMargins(3,3,3,3);choices->setSpacing(3);
        auxiliaryChoices_=new QButtonGroup(this);auxiliaryChoices_->setExclusive(true);
        auxiliaryStack_=new QStackedWidget;auxiliaryStack_->setObjectName("AuxiliaryReportStack");
        const auto titles=auxiliaryTitles();
        for(int index=0;index<titles.size();++index){
            auto* choice=new QToolButton(selector);choice->setText(titles[index]);choice->setCheckable(true);
            choice->setProperty("auxiliary_index",index);choice->setAccessibleName(titles[index]);
            auxiliaryChoices_->addButton(choice,index);choices->addWidget(choice);
            auto* view=new QTableView;
            view->setObjectName("AuxiliaryReportTable");view->setAlternatingRowColors(false);view->setWordWrap(false);
            view->setEditTriggers(QAbstractItemView::NoEditTriggers);
            applyStudioScrollbars(view);
            const auto file=QLatin1StringView(AuxiliaryFiles[index]);
            if(file=="SACs.txt")useStudioDiagonalCorner(view);
            view->verticalHeader()->hide();configureStudioResultTable(view);
            auxiliaryViews_.append(view);
            auto* page=new QWidget;
            auto* tableLayout=new QVBoxLayout(page);tableLayout->setContentsMargins(0,0,0,0);
            auto* units=new QLabel;
            if(file=="Bonjean.txt"||file=="SACs.txt")units->setObjectName("AuxiliaryAreaUnits");
            tableLayout->addWidget(units);
            tableLayout->addWidget(view,1);
            auxiliaryStack_->addWidget(page);
        }
        auxiliaryChoices_->button(0)->setChecked(true);
        box->addWidget(selector,0,Qt::AlignLeft);
        box->addWidget(auxiliaryStack_,1);
        connect(auxiliaryChoices_,&QButtonGroup::idClicked,this,[this](int index){
            auxiliaryStack_->setCurrentIndex(index);renderAuxiliaryPage();refreshState();
        });
        connect(tabs_,&QTabWidget::currentChanged,this,[this]{renderAuxiliaryPage();});
        auto* footer=new QHBoxLayout;
        box->addLayout(footer);
        auxiliarySave_=new QPushButton;setStudioFormatButton(auxiliarySave_,"txt",uiText("保存当前附加表"));
        auxiliarySave_->setProperty("hydro_action","save_auxiliary");footer->addWidget(auxiliarySave_,0,Qt::AlignBottom);
        new AuxiliaryNoticeBar(tabs_,auxiliaryPage_,selector,footer,auxiliaryNotice_);
        connect(auxiliarySave_,&QPushButton::clicked,this,[this,hidden]{
            const int index=currentAuxiliaryIndex();const auto file=auxiliaryFile(index);
            if(file.isEmpty())return;
            // Only the explicitly hidden regression flow can supply a path;
            // ordinary use always asks which file to save and confirms overwrite.
            QString path=hidden?auxiliarySave_->property("probe_save_path").toString():QString{};
            if(path.isEmpty())path=studioSaveFile(this,uiText("保存附加表"),QDir(preferenceFileLocation("export")).filePath(file["name"].toString()),uiText("文本文件 (*.txt)"));
            if(path.isEmpty())return;const auto error=exportAuxiliary(path,index);
            status_->setMessage(error.isEmpty()?uiText("报告已保存：")+path:error,error.isEmpty()?StudioMessageRole::Feedback:StudioMessageRole::Warning);
            auxiliarySave_->setProperty("export_error",error);
        });
    }
    status_=new StudioMessage(StudioMessageRole::Feedback);status_->enableMathNotation();status_->setObjectName("HydroStatus");
    if(mode=="single"||mode=="cross"){
        status_->setProperty("studio_message_fixed_slot",true);
        layout->addWidget(new StudioMessageSlot(status_,2,22));
    }else layout->addWidget(status_);
    auto edited=[this]{if(!result_.isEmpty()&&!session_.busy())status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);};
    if(loadingPage_){
        connect(tabs_,&QTabWidget::currentChanged,this,[this,left,loadingLayout,controlsPanel,manualCriteria,namedCriteria,manualLayers,namedLayers,edited](int index){
            auto* page=tabs_->widget(index);
            if(page!=parameterPage_&&page!=loadingPage_)return;
            const bool use=page==loadingPage_;
            if(use==useLoadingBook_)return;
            useLoadingBook_=use;
            static_cast<StabilityTabs*>(tabs_)->selectParameters(index);
            auto* target=use?loadingLayout:left;
            target->insertWidget(1,controlsPanel);
            controlsPanel->show();
            (use?namedLayers:manualLayers)->addWidget(layerChoice_);layerChoice_->show();
            auto* criterionHost=use?namedCriteria:manualCriteria;
            criterionHost->insertWidget(0,loadingEditor_->criteriaPanel());
            criterionHost->insertWidget(1,legacyStabilityPanel_);
            loadingEditor_->criteriaPanel()->show();
            legacyStabilityPanel_->show();
            refreshState();edited();
        });
    }
    layerChoice_->changed=[this]{
        if(!result_.isEmpty())status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);
        refreshState();
    };
    const auto watchFields=[this,edited](const QMap<QString,QWidget*>& fields,bool loading){
        const auto changed=[this,edited,loading]{
            if(useLoadingBook_!=loading)return;
            run_->setEnabled(!session_.busy()&&refreshInputValidity());edited();
        };
        for(auto* field:fields){
            calculationInput::watch(field,this,[this,loading]{
                if(useLoadingBook_==loading)run_->setEnabled(!session_.busy()&&refreshInputValidity());
            });
            if(auto* n=qobject_cast<QDoubleSpinBox*>(field))connect(n,qOverload<double>(&QDoubleSpinBox::valueChanged),this,changed);
            else if(auto* n=dynamic_cast<HydroNumberList*>(field))n->onChanged=[this,loading,edited](bool committed){
                if(useLoadingBook_!=loading)return;
                run_->setEnabled(!session_.busy()&&refreshInputValidity());
                if(committed)edited();
            };
            else if(auto* n=qobject_cast<QCheckBox*>(field))connect(n,&QCheckBox::toggled,this,changed);
        }
    };
    watchFields(fields_,false);
    watchFields(loadingFields_,true);
    const auto legacyEdited=[this,edited]{
        run_->setEnabled(!session_.busy()&&refreshInputValidity());
        edited();
    };
    for(auto* field:legacyFields_)calculationInput::watch(field,this,legacyEdited);
    auto* footer=new QHBoxLayout;layout->addLayout(footer);
    for(const auto& format:{QString("xlsx"),QString("csv"),QString("txt"),QString("json"),QString("pdf")}){
        auto* b=new QPushButton;
        const auto refreshFormat=[b,format]{setStudioFormatButton(b,format,uiText("导出 ")+format.toUpper());};
        refreshFormat();bindUiRefresh(b,refreshFormat);
        b->setProperty("hydro_export",format);exports_.append(b);footer->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,format]{const auto path=studioSaveFile(this,uiText("保存计算报告"),preferenceFileLocation("export"),format.toUpper()+" (*."+format+")");if(path.isEmpty())return;
            const auto error=exportReport(path,format);
            status_->setMessage(error.isEmpty()?uiText("报告已保存：")+path:error,error.isEmpty()?StudioMessageRole::Feedback:StudioMessageRole::Warning);});
    }
    footer->addStretch();
    connect(run_,&QPushButton::clicked,this,[this]{calculate();});connect(cancel_,&QPushButton::clicked,this,[this]{session_.cancelHydrostatics();if(session_.busy())status_->setMessage(uiText("正在取消…"),StudioMessageRole::Feedback,true);});
    refreshLengthUnit();
    refreshOutputTabs();
    refreshState();
}
void HydroDialog::refreshLengthUnit(){
    const auto model=session_.model();
    if(!model)return;
    const auto unit=modelingLengthUnit(model->units);
    const bool millimetres=unit.symbol=="mm";
    if(lengthInMillimetres_==millimetres)return;
    lengthInMillimetres_=millimetres;
    const double factor=unit.scale;
    for(const auto& key:HydroLengthInputs){
        for(auto* field:{fields_.value(key),loadingFields_.value(key),legacyFields_.value(key)}){
            auto* number=qobject_cast<QDoubleSpinBox*>(field);
            if(!number)continue;
            number->interpretText();
            const double stored=number->value()/lengthPresentation::editorScale(*number);
            lengthPresentation::rescaleEditor(*number,factor,stored);
        }
    }
    refreshFieldLabels();
    if(!result_.isEmpty())render(false);
    refreshState();
}
void HydroDialog::refreshFieldLabels(){
    const auto model=session_.model();
    const auto unit=lengthPresentation::symbol(lengthPresentation::nativeUnit(model&&model->units=="imperial"),
                                                 lengthInMillimetres_);
    const QString mass=model&&model->units=="metric"?"t":"long ton";
    auto setLabel=[this](const QString& key,const QString& value){
        if(fieldLabels_.contains(key))fieldLabels_[key]->setText(value);
    };
    if(mode_=="single"){
        setLabel("draft",uiText("吃水 (")+unit+")");
        setLabel("heel",uiText("横倾角 (°)"));
    }
    if(mode_=="table"){
        setLabel("start",uiText("起始吃水 (")+unit+")");
        setLabel("end",uiText("终止吃水 (")+unit+")");
        setLabel("step",uiText("吃水间隔 (")+unit+")");
    }
    setLabel("trim",uiText("纵倾差 (")+unit+")");
    if(mode_=="cross"){
        setLabel("displacements",uiText("排水量 (")+mass+")");
        setLabel("angles",uiText("横倾角 (°)"));
        setLabel("lcg",uiText("重心 X (")+unit+")");
        setLabel("tcg",uiText("重心 Y (")+unit+")");
        setLabel("vcg",uiText("重心 Z (")+unit+")");
        loadingFieldLabels_["trim"]->setText(uiText("纵倾差 (")+unit+")");
        loadingFieldLabels_["angles"]->setText(uiText("横倾角 (°)"));
        translateLoadingInputs();refreshLoadingSummary();
        if(legacyStabilityPanel_){
            static_cast<QGroupBox*>(legacyStabilityPanel_)->setTitle(uiText("稳性衡准"));
            const auto translateChoice=[this](const char* key,const char* label,const auto& items){
                legacyFieldLabels_[key]->setText(uiText(label));
                auto* combo=qobject_cast<QComboBox*>(legacyFields_[key]);
                const QSignalBlocker blocked(combo);
                for(size_t i=0;i<items.size();++i)combo->setItemText(int(i),uiText(items[i]));
            };
            translateChoice("legacy_rule","稳性规则",fs::document::legacyStability::rules);
            translateChoice("legacy_region","航区",fs::document::legacyStability::regions);
            const auto areaUnit=lengthPresentation::nativeUnit(model&&model->units=="imperial")+"²";
            for(const auto& [key,label,symbol]:QList<std::tuple<const char*,const char*,QString>>{
                {"legacy_bilge_keel_area","舭龙骨面积",areaUnit},{"legacy_skeg_area","艉鳍面积",areaUnit},
                {"legacy_wind_area","侧向受风面积",areaUnit},{"legacy_wind_height","受风形心距设计水线高度",unit},
                {"legacy_gm_reduction","稳心高度减量 ΔGM",unit},{"legacy_deck_angle","甲板边缘入水角","°"},
                {"legacy_downflooding_angle","进水角","°"}})
                legacyFieldLabels_[key]->setText(QString(uiText(label))+" ("+symbol+")");
            for(auto key:{"legacy_wind_area","legacy_wind_height"})
                legacyFields_[key]->setToolTip(uiText("填 0 时从设计水线以上的船体几何提取。"));
            auto* flooding=qobject_cast<QDoubleSpinBox*>(legacyFields_["legacy_downflooding_angle"]);
            flooding->setSpecialValueText(uiText("未核实"));
            flooding->setToolTip(uiText("首个可能导致进水的开口浸没时的横倾角。所选工况的进水角不同时，请分别计算。"));
        }
        if(!session_.busy())run_->setEnabled(refreshInputValidity());
    }
}
void HydroDialog::changeEvent(QEvent* event){
    QDialog::changeEvent(event);
    if(event->type()!=QEvent::LanguageChange)return;
    refreshFieldLabels();
    if(run_)run_->setText(uiText("计算"));
    if(cancel_)cancel_->setText(uiText("取消计算"));
    if(tabs_){
        tabs_->setTabText(tabs_->indexOf(parameterPage_),uiText("参数表"));
        if(loadingPage_){
            tabs_->setTabText(tabs_->indexOf(loadingPage_),uiText("参数表（装载工况）"));
            tabs_->setTabText(tabs_->indexOf(loadingEditor_->casesPage()),uiText("装载工况"));
        }
        tabs_->setTabText(tabs_->indexOf(table_),uiText("结果表"));
        const int plotIndex=tabs_->indexOf(plot_->parentWidget());
        if(plotIndex>=0)tabs_->setTabText(plotIndex,uiText("曲线"));
        if(impact_)tabs_->setTabText(tabs_->indexOf(impact_),uiText("设备影响"));
        if(comparison_)tabs_->setTabText(tabs_->indexOf(comparison_),uiText("工况对比"));
        if(reportPage_){
            const int reportIndex=tabs_->indexOf(reportPage_);
            if(reportIndex>=0)tabs_->setTabText(reportIndex,uiText("报告"));
        }
        if(auxiliaryPage_){
            const int auxiliaryIndex=tabs_->indexOf(auxiliaryPage_);
            if(auxiliaryIndex>=0)tabs_->setTabText(auxiliaryIndex,uiText("附加表"));
        }
    }
    if(auxiliaryChoices_){
        const auto titles=auxiliaryTitles();
        for(int index=0;index<titles.size();++index)
            if(auto* button=qobject_cast<QToolButton*>(auxiliaryChoices_->button(index)))button->setText(titles[index]);
    }
    if(table_){
        table_->setHorizontalHeaderLabels({uiText("参数"),uiText("数值"),uiText("单位")});
        if(!result_.isEmpty())render();
    }
    for(auto* view:auxiliaryViews_){
        if(view->model()){auto* old=view->model();view->setModel(nullptr);old->deleteLater();}
    }
    renderAuxiliaryPage();
}
static QJsonObject fieldValues(const QMap<QString,QWidget*>& fields){
    QJsonObject values;
    for(auto it=fields.cbegin();it!=fields.cend();++it){
        if(auto* n=qobject_cast<QDoubleSpinBox*>(it.value()))values[it.key()]=n->value()/lengthPresentation::editorScale(*n);
        else if(auto* n=dynamic_cast<HydroNumberList*>(it.value()))values[it.key()]=n->values();
        else if(auto* n=qobject_cast<QCheckBox*>(it.value()))values[it.key()]=n->isChecked();
        else if(auto* n=qobject_cast<QComboBox*>(it.value()))values[it.key()]=n->currentIndex();
    }
    return values;
}
QJsonObject HydroDialog::inputs()const{
    auto name=session_.model()->name;
    if(name.isEmpty())name=QFileInfo(session_.sourcePath()).completeBaseName();
    if(name.isEmpty())name=uiText("未命名船模");
    auto out=fieldValues(useLoadingBook_?loadingFields_:fields_);
    const auto legacy=fieldValues(legacyFields_);
    if(legacy["legacy_rule"].toInt()>0)
        for(auto it=legacy.constBegin();it!=legacy.constEnd();++it)
            if(it.key()!="legacy_downflooding_angle"||it.value().toDouble()>=0)out[it.key()]=it.value();
    out["mode"]=mode_;out["model_name"]=name;out["layer_ids"]=layerChoice_->selected();
    if(loadingPage_)out["use_loading_book"]=useLoadingBook_;
    if(useLoadingBook_)out["loading_book"]=loadingEditor_->effectiveBook(loadingBook_);
    else if(!loadingBook_["criteria"].toArray().isEmpty())out["gz_criteria"]=loadingBook_["criteria"];
    return out;
}
QJsonObject HydroDialog::savedInputs()const{
    auto out=fieldValues(fields_);
    const auto legacy=fieldValues(legacyFields_);
    for(auto it=legacy.constBegin();it!=legacy.constEnd();++it)out[it.key()]=it.value();
    if(loadingPage_){
        out["use_loading_book"]=useLoadingBook_;
        out["loading_parameters"]=fieldValues(loadingFields_);
        if(loadingBook_.contains("cases"))out["loading_book"]=loadingBook_;
        else if(loadingBook_.contains("criteria"))out["gz_criteria"]=loadingBook_["criteria"];
    }
    return out;
}
void HydroDialog::calculate(const QString& report){
    if(report.isEmpty()&&!refreshInputValidity())return;
    try{auto request=report.isEmpty()?inputs():QJsonObject{{"mode","auxiliary"},{"report",report},{"layer_ids",layerChoice_->selected()}};
        if(report.isEmpty()&&mode_=="single")request["include_auxiliary"]=true;
        if(report.isEmpty()&&useLoadingBook_&&request["loading_book"]!=loadingBook_)
            request["_editable_loading_book"]=loadingBook_;
        if(session_.calculateHydrostatics(request)){
            pendingImpact_=useLoadingBook_&&loadingEditor_&&loadingEditor_->comparing();
            pendingBaseline_=pendingImpact_&&loadingEditor_->hasBaseline();
            setProperty("hydro_finished",false);setProperty("hydro_cancelled",false);setProperty("hydro_error",QString{});status_->setMessage(uiText("正在计算…"),StudioMessageRole::Feedback,true);refreshState();}}
    catch(const std::exception& ex){showFailure(QString::fromUtf8(ex.what()));}
}
bool HydroDialog::refreshInputValidity(){
    QMap<QString,double> numeric;
    QMap<QString,QString> errors;
    QMap<QString,QString> hints;
    QSet<QString> pending;
    const auto model=session_.model();
    if(!model||!(model->length>0)){
        pending.insert("trim");
        hints["trim"]=uiText("待校验：请先设置船长。");
    }
    const bool named=useLoadingBook_;
    auto active=named?loadingFields_:fields_;
    for(auto it=legacyFields_.cbegin();it!=legacyFields_.cend();++it)active.insert(it.key(),it.value());
    for(auto it=active.cbegin();it!=active.cend();++it)if(auto* field=qobject_cast<QDoubleSpinBox*>(it.value())){
        if(legacyFields_.contains(it.key())&&field->isHidden())continue;
        bool valid=false;
        numeric[it.key()]=calculationInput::number(*field,valid)/lengthPresentation::editorScale(*field);
        if(it.key()=="legacy_downflooding_angle"){
            if(field->cleanText()==field->specialValueText()){
                numeric[it.key()]=-1;
                hints[it.key()]=uiText("进水角未核实时，气象衡准只提供试算值。");
                continue;
            }
            valid=valid&&numeric[it.key()]>=0;
        }
        if(!valid)errors[it.key()]=uiText("请输入范围内的数值。");
    }
    if(mode_=="table"&&!errors.contains("start")&&!errors.contains("end")&&!errors.contains("step")){
        const auto draftAt=[&](double v){
            const auto native=lengthPresentation::nativeUnit(model&&model->units=="imperial");
            const bool mm=lengthInMillimetres_;
            return QString::number(v*lengthPresentation::scale(native,mm),'g',10)+" "+lengthPresentation::symbol(native,mm);
        };
        const auto start=numeric["start"],end=numeric["end"],step=numeric["step"],span=end-start;
        if(span<0){
            errors["start"]=QString(uiText("须不大于当前%1（%2）。")).arg(uiText("终止吃水"),draftAt(end));
            errors["end"]=QString(uiText("须不小于当前%1（%2）。")).arg(uiText("起始吃水"),draftAt(start));
        }
        else if(span/step>199+1e-8){
            errors["start"]=QString(uiText("按当前终止吃水和间隔，须不低于 %1（最多 200 行）。")).arg(draftAt(end-199*step));
            errors["end"]=QString(uiText("按当前起始吃水和间隔，须不高于 %1（最多 200 行）。")).arg(draftAt(start+199*step));
            errors["step"]=QString(uiText("按当前起止吃水，须不小于 %1（最多 200 行）。")).arg(draftAt(span/199));
        }
    }
    bool editingList=false;
    if(mode_=="cross"){
        const auto count=[&](const QString& key,double min,double max,int limit){
            auto* list=static_cast<HydroNumberList*>(active.value(key));
            editingList|=list->isEditing();
            const auto values=list->validationValues();
            if(values.isEmpty()){errors[key]=uiText("请至少添加一个数值。");return values;}
            if(values.size()>limit){errors[key]=QString(uiText("此列表最多可填 %1 项。")).arg(limit);return values;}
            double previous=-std::numeric_limits<double>::infinity();
            for(int i=0;i<values.size();++i){
                const auto v=values[i];
                if(!v.isDouble()){
                    errors[key]=QString(uiText("第 %1 项：请输入一个数值。")).arg(i+1);break;
                }
                if(v.toDouble()<min||v.toDouble()>max||v.toDouble()<=previous){
                    errors[key]=QString(uiText("第 %1 项：数值须在 %2 至 %3 之间，并按顺序严格递增。"))
                        .arg(i+1).arg(min).arg(max);break;
                }
                previous=v.toDouble();
            }
            return values;
        };
        const auto displacements=named?loadingValues_->rowCount():count("displacements",1e-6,1e9,100).size();
        const auto angles=count("angles",-180,180,181);
        if(named&&!loadingError_.isEmpty())errors["use_loading_book"]=loadingError_;
        if(errors.isEmpty()){
            QSet<double> calculatedAngles;
            for(auto v:angles)calculatedAngles.insert(v.toDouble());
            if(named)calculatedAngles.insert(0);
            const int rule=fieldValues(legacyFields_)["legacy_rule"].toInt();
            if(rule>0)for(double angle:fs::document::legacyStability::requiredAngles)calculatedAngles.insert(angle);
            const double flooding=numeric.value("legacy_downflooding_angle",-1);
            if(fs::document::legacyStability::usesWeatherAreas(rule)&&flooding>=0&&flooding<50)
                calculatedAngles.insert(flooding);
            for(auto v:loadingBook_.value("criteria").toArray())calculatedAngles.insert(v.toArray()[0].toDouble());
            if(displacements*calculatedAngles.size()>500){
                if(!named)errors["displacements"]=QString(uiText("按当前横倾角项数，排水量最多可填 %1 项（最多 500 个工况）。")).arg(500/calculatedAngles.size());
                errors["angles"]=named
                    ?QString(uiText("按当前装载工况，计算用横倾角总数不得超过 %1 项（含 0° 和衡准角）。")).arg(500/displacements)
                    :QString(uiText("按当前排水量项数，横倾角最多可填 %1 项（最多 500 个工况）。")).arg(500/displacements);
            }
        }
    }
    return calculationInput::update(active,errors,hints,pending)&&!editingList&&(!loadingEditor_||(loadingEditor_->structureReady()&&loadingEditor_->criteriaValid()))&&!layerChoice_->selected().isEmpty();
}
void HydroDialog::translateLoadingInputs(){
    static_cast<QCheckBox*>(fields_.value("free_trim"))->setText(uiText("求解自由纵倾平衡"));
    static_cast<QCheckBox*>(loadingFields_.value("free_trim"))->setText(uiText("求解自由纵倾平衡"));
    loadingSummaryTitle_->setText(uiText("装载工况计算值 · 只读"));
    loadingValues_->setAccessibleName(loadingSummaryTitle_->text());
    for(auto key:{"displacements","angles"})static_cast<HydroNumberList*>(fields_.value(key))->setAccessibleLabel(fieldLabels_[key]->text());
    static_cast<HydroNumberList*>(loadingFields_["angles"])->setAccessibleLabel(loadingFieldLabels_["angles"]->text());
}
void HydroDialog::refreshLoadingSummary(){
    const bool metric=session_.model()->units=="metric";
    const bool mm=lengthInMillimetres_;
    const QString length=lengthPresentation::symbol(lengthPresentation::nativeUnit(!metric),mm),mass=metric?"t":"long ton";
    const auto column=[&](const char* key,const QString& unit){return QString(uiText(key))+" ("+unit+")";};
    loadingValues_->setHorizontalHeaderLabels({uiText("工况名称"),column("排水量",mass),
        column("重心 X",length),column("重心 Y",length),column("重心 Z",length)});
    setStudioHeaderGroups(loadingValues_,{{column("总重心",length),2,{"X","Y","Z"}}});
    loadingValues_->setRowCount(0);loadingError_.clear();
    if(!loadingEditor_->weightError().isEmpty())loadingError_=uiText(loadingEditor_->weightError());
    else if(loadingBook_.value("cases").toArray().isEmpty())loadingError_=uiText("请先编辑装载工况。");
    else try{
        const auto cases=fs::loading::parse(loadingEditor_->effectiveBook(loadingBook_));
        const double lengthUnit=mm?.001:metric?1.:.3048,massUnit=metric?1.:1.0160469088;
        for(const auto& load:cases){
            const auto g=load.gravity({0,0,1});const int row=loadingValues_->rowCount();loadingValues_->insertRow(row);
            auto* name=new QTableWidgetItem(load.name);name->setData(Qt::UserRole,load.name);
            name->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);loadingValues_->setItem(row,0,name);
            const double values[]{load.mass/massUnit,g.x/lengthUnit,g.y/lengthUnit,g.z/lengthUnit};
            for(int i=0;i<4;++i){
                auto* item=new QTableWidgetItem(tableNumber::display(values[i]));item->setData(Qt::UserRole,values[i]);item->setData(spreadsheet::ValueRole,values[i]);item->setToolTip(full(values[i]));
                item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);
                loadingValues_->setItem(row,i+1,item);
            }
        }
    }catch(const std::exception& e){loadingError_=uiText(QString::fromUtf8(e.what()));}
    auto* header=loadingValues_->horizontalHeader();
    loadingValues_->setVisible(loadingValues_->rowCount()>0);
    loadingSummary_->setVisible(loadingValues_->rowCount()>0);
    loadingNotice_->setMessage(loadingError_,StudioMessageRole::Warning);
    loadingValues_->setFixedHeight(header->height()+qMin(4,loadingValues_->rowCount())*loadingValues_->verticalHeader()->defaultSectionSize()+16);
    refreshStudioDataTable(loadingValues_);
}
void HydroDialog::syncArrangement(const QJsonObject& arrangement){
    if(loadingEditor_)loadingEditor_->syncStructure(session_.model(),arrangement);
    if(!loadingEditor_||!loadingEditor_->setArrangement(arrangement))return;
    refreshLoadingSummary();
    run_->setEnabled(!session_.busy()&&refreshInputValidity());
    if(!result_.isEmpty())status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);
}
void HydroDialog::refreshState(){
    const bool busy=session_.busy();for(auto* w:fields_)w->setEnabled(!busy);
    layerChoice_->setModel(session_.model());layerChoice_->setEnabled(!busy);
    for(auto* field:loadingFields_)field->setEnabled(!busy);
    if(loadingEditor_){
        loadingEditor_->setEnabled(!busy);
        if(auto m=session_.model();m&&!session_.isCalculationSession())loadingEditor_->syncStructure(m,m->arrangement);
        if(auto m=session_.model();m&&!session_.isCalculationSession()&&loadingEditor_->setArrangement(m->arrangement)){
            refreshLoadingSummary();
            if(!result_.isEmpty())status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);
        }
    }
    run_->setEnabled(!busy&&refreshInputValidity());
    cancel_->setEnabled(busy&&!session_.recordingHydroRange()&&(session_.isCalculationSession()||mode_!="cross"||(session_.hydroRunning()&&session_.hydroRunningMode()==mode_)));
    for(auto* b:exports_)b->setEnabled(!busy&&!result_.isEmpty());
    if(auxiliarySave_)auxiliarySave_->setEnabled(!busy&&!auxiliaryFile(currentAuxiliaryIndex()).isEmpty());
    if(session_.calculationQueued())status_->setMessage(uiText("排队中")+QString(" · %1").arg(session_.calculationQueuePosition()),StudioMessageRole::Feedback);
    else if(busy&&property("calculation_was_queued").toBool())status_->setMessage(uiText("正在计算…"),StudioMessageRole::Feedback,true);
    setProperty("calculation_was_queued",session_.calculationQueued());
    if(closing_&&!busy)QTimer::singleShot(0,this,[this]{QDialog::reject();});
}
void HydroDialog::showProgress(const QJsonObject& progress){
    setProperty("hydro_progress",progress);
    if(session_.hydroRunning()&&session_.hydroRunningMode()==mode_&&!session_.calculationQueued())
        status_->setMessage(uiText("正在计算…")+QString(" %1 / %2").arg(progress["completed"].toInt()).arg(progress["total"].toInt()),StudioMessageRole::Feedback,true);
}
void HydroDialog::showFailure(const QString& error,bool finished){status_->setMessage(error,StudioMessageRole::Warning);if(finished){setProperty("hydro_error",error);setProperty("hydro_finished",true);}refreshState();if(closing_&&finished)QDialog::reject();}
void HydroDialog::receive(const QJsonObject& result){
    setProperty("hydro_finished",true);setProperty("hydro_cancelled",result["cancelled"].toBool());
    if(result["cancelled"].toBool())status_->setMessage(hydroMessage(result["message"].toString())+
        (!result_.isEmpty()||!auxiliaryResults_.isEmpty()?uiText(" 已保留上一次完整结果。"):QString{}),StudioMessageRole::Feedback);
    else if(result["mode"]=="auxiliary"||result.contains("auxiliary")){
        const bool combined=result["mode"]!="auxiliary";
        if(combined){result_=result;render();auxiliaryResults_.clear();auxiliaryWarnings_.clear();for(auto* view:auxiliaryViews_){data_motion::beginTableUpdate(view);delete view->model();}}
        const auto data=result["auxiliary"].toObject();
        auto notice=skippedWaterlineNotice(data,result["units"]=="metric"?"m":"ft");
        if(data["status"]=="error"||(data["status"]=="partial"&&(notice.isEmpty()||data["message"]!="已跳过高于船体最低漏点的水线。"))){
            const auto message=hydroMessage(data["message"].toString());
            if(!message.isEmpty()&&!notice.contains(message))notice+=(notice.isEmpty()?QString():QString("\n"))+message;
        }
        const auto files=data["files"].toArray();
        for(const auto& entry:files){
            const auto name=entry.toObject()["name"].toString();
            auxiliaryResults_[name]=result;
            for(int index=0;index<auxiliaryViews_.size();++index){
                if(name!=AuxiliaryFiles[index])continue;
                if(auxiliaryViews_[index]->model())data_motion::beginTableUpdate(auxiliaryViews_[index]);
                delete auxiliaryViews_[index]->model();
                auxiliaryWarnings_[name]=notice;
            }
        }
        
        // Keep failed/all-skipped family warnings even when no export was produced.
        const auto report=result["inputs"].toObject()["report"].toString();
        const QStringList affected=combined?QStringList{"Bonjean.txt","SACs.txt","Weights.txt","Sterns.txt"}:report=="sections"?QStringList{"Bonjean.txt","SACs.txt"}:
            report=="weights"?QStringList{"Weights.txt"}:report=="sterns"?QStringList{"Sterns.txt"}:QStringList{};
        for(const auto& name:affected)auxiliaryWarnings_[name]=name=="Weights.txt"&&auxiliaryResults_.contains(name)?QString():notice;
        if(auxiliaryNotice_)
            static_cast<AuxiliaryNoticeBar*>(auxiliaryNotice_->parentWidget())->setWarnings(auxiliaryWarnings_.values());
        renderAuxiliaryPage();
        if(!combined||singleHydroIssue(result_).isEmpty()){
            if(!files.isEmpty())status_->setMessage(uiText("计算完成"),StudioMessageRole::Feedback);
            else status_->setMessage(notice.isEmpty()?hydroMessage(data["message"].toString()):notice,StudioMessageRole::Warning);
        }
    }else{
        resultImpact_=pendingImpact_;resultBaseline_=pendingBaseline_;
        result_=result;render();
    }
    const auto recordError=result["parameter_record_error"].toString();
    if(!recordError.isEmpty()){
        const auto issue=mode_=="single"&&!result_.isEmpty()?singleHydroIssue(result_):QString{};
        status_->setMessage(issue.isEmpty()?recordError:issue+"\n"+recordError,StudioMessageRole::Warning);
    }
    refreshOutputTabs();
    const bool changedMode=loadingPage_&&result["inputs"].toObject()["use_loading_book"].toBool()!=useLoadingBook_;
    if(!result["cancelled"].toBool()&&!changedMode&&(tabs_->currentWidget()==parameterPage_||tabs_->currentWidget()==loadingPage_)){
        const auto rows=result["rows"].toArray();
        if(std::any_of(rows.begin(),rows.end(),[](const auto& row){return row.toObject()["status"]=="ok";}))
            tabs_->setCurrentWidget(impact_&&resultImpact_&&impact_->rowCount()?impact_:table_);
    }
    if(!result["cancelled"].toBool()&&changedMode&&!result_.isEmpty())
        status_->setMessage(uiText("参数已更改，结果待更新。"),StudioMessageRole::Warning);
    refreshState();if(closing_)QDialog::reject();
}
void HydroDialog::reject(){
    if(mode_=="cross"||session_.isCalculationSession()){
        closing_=false;
        if(onBackground)onBackground();
        QDialog::reject();return;
    }
    if(!session_.busy()){QDialog::reject();return;}
    closing_=true;
    if(session_.recordingHydroRange())return;
    session_.cancelHydrostatics();
    status_->setMessage(uiText("取消计算后关闭…"),StudioMessageRole::Feedback,true);
}
void HydroDialog::refreshOutputTabs(){
    const auto enable=[this](QWidget* page,bool ready){tabs_->setTabEnabled(tabs_->indexOf(page),ready);};
    const auto rows=result_.value("rows").toArray();
    enable(table_,mode_=="single"?!rows.isEmpty()&&rows.first().toObject()["status"]=="ok":!rows.isEmpty());
    enable(reportPage_,!result_.isEmpty());
    const bool chart=mode_=="cross"?stabilityChart_&&stabilityChart_->data&&!stabilityChart_->data->curves.isEmpty()
        :mode_=="table"&&std::any_of(rows.begin(),rows.end(),[](const auto& entry){return entry.toObject()["status"]=="ok";});
    enable(plot_->parentWidget(),chart);
    if(impact_)enable(impact_,resultImpact_&&impact_->rowCount()>0);
    if(comparison_)enable(comparison_,tabs_->isTabVisible(tabs_->indexOf(comparison_))&&comparison_->rowCount()>0);
    if(auxiliaryPage_)enable(auxiliaryPage_,!auxiliaryResults_.isEmpty()||!aboveWaterGeometry(result_).isEmpty());
}
// Use raw solver rows even if the main results have switched display units.
// Match by condition and heel, never by row number or rounded displacement.
static void populateImpact(QTableWidget* table,const QJsonObject& result,bool recorded){
    data_motion::beginTableUpdate(table);
    table->clear();table->setRowCount(0);table->setColumnCount(5);
    table->setHorizontalHeaderLabels({uiText("工况名"),uiText("项目"),
        recorded?uiText("A 已记录"):uiText("A 无设备"),uiText("B 当前"),uiText("变化 B − A")});
    const bool imperial=result["units"]=="imperial";
    const double length=imperial?304.8:1000.,mass=imperial?1016.0469088:1000.;
    const auto inputs=result["inputs"].toObject();
    const auto cases=inputs["loading_book"].toObject()["cases"].toArray();
    QMap<QString,QMap<double,QJsonObject>> byCase;
    for(auto entry:result["rows"].toArray()){
        const auto row=entry.toObject();
        if(row["heel"].isDouble())byCase[row["case_name"].toString()][row["heel"].toDouble()]=row;
    }
    for(int i=0;i+1<cases.size();i+=2){
        const auto a=cases.at(i).toArray().at(0).toString().trimmed();
        const auto b=cases.at(i+1).toArray().at(0).toString().trimmed();
        auto add=[&](QString label,const char* key,double factor,double heel=0.){
            const int r=table->rowCount();table->insertRow(r);
            table->setItem(r,0,new QTableWidgetItem(a.mid(1)));
            table->setItem(r,1,new QTableWidgetItem(label));
            auto get=[&](const QString& name)->std::optional<double>{
                const auto row=byCase.value(name).value(heel);
                if(row["status"]!="ok"||!row[key].isDouble())return {};
                return row[key].toDouble()*factor;
            };
            const auto before=get(a),after=get(b);
            auto put=[&](int column,std::optional<double> value){
                auto* item=new QTableWidgetItem(QStringLiteral("—"));
                if(value){
                    const double v=*value;
                    item->setText((column==4&&v>=.0005?QString("+"):QString{})+
                        QString::number(std::abs(v)<.0005?0.:v,'f',3));
                    item->setData(spreadsheet::ValueRole,v);item->setToolTip(full(v));
                }else item->setToolTip(uiText("缺少数据或未求解成功，请查看结果表和工程主尺度。"));
                item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
                table->setItem(r,column,item);
            };
            put(2,before);put(3,after);
            put(4,before&&after?std::optional<double>(*after-*before):std::nullopt);
        };
        add(uiText("总重量（kg）"),"target_displacement",mass);
        add(uiText("纵向重心 LCG (mm)"),"lcg",length);
        add(uiText("横向重心 TCG (mm)"),"tcg",length);
        add(uiText("垂向重心 VCG (mm)"),"vcg",length);
        add(uiText("艉垂线吃水")+QStringLiteral(" (mm)"),"aft_draft",length);
        add(uiText("艏垂线吃水")+QStringLiteral(" (mm)"),"forward_draft",length);
        add((inputs["free_trim"].toBool()?uiText("平衡纵倾"):uiText("指定纵倾"))+QStringLiteral(" (mm)"),"trim",length);
        auto angles=byCase.value(a);
        for(auto entry:byCase.value(b))angles.insert(entry["heel"].toDouble(),entry);
        for(auto it=angles.cbegin();it!=angles.cend();++it)
            if(it.key()!=0)add(QString(uiText("复原力臂 GZ  %1° (mm)")).arg(it.key(),0,'g',10),"gz",length,it.key());
    }
    refreshStudioDataTable(table);
}
void HydroDialog::render(bool updateStatus){
    data_motion::beginTableUpdate(table_);
    const bool mm=lengthInMillimetres_;
    const auto native=lengthPresentation::nativeUnit(result_["units"]=="imperial");
    const auto u=lengthPresentation::symbol(native,mm);
    const QString w=result_["units"]=="metric"?"t":"long ton";
    columns_={{"draft",uiText("吃水 (")+u+")"},{"heel",uiText("横倾 (°)")},{"trim",uiText("纵倾 (")+u+")"},{"displacement",uiText("排水量 (")+w+")"},{"volume",uiText("排水体积 (")+native+"³)"}};
    if(mode_=="cross")columns_={{"target_displacement",uiText("目标排水量 (")+w+")"},{"heel",uiText("横倾 (°)")},{"trim",uiText("纵倾 (")+u+")"},{"displacement",uiText("排水量 (")+w+")"},{"kn","KN ("+u+")"},{"gz","GZ ("+u+")"},{"gz_integral",uiText("GZ 积分 (")+u+"·rad)"},{"mass_residual",uiText("排水量残差 (")+w+")"},{"longitudinal_residual",uiText("纵向平衡残差 (")+u+")"}};
    else for(auto pair:QVector<QPair<QString,QString>>{{"buoyancy.0",uiText("浮心 X")},{"buoyancy.1",uiText("浮心 Y")},{"buoyancy.2",uiText("浮心 Z")},{"lwl",uiText("水线长")},{"bwl",uiText("水线宽")},{"midship_x",uiText("中剖面 X")},{"midship_area",uiText("中剖面积")},{"waterplane_area",uiText("水线面面积")},{"wetted_area",uiText("湿表面积")},{"cb","Cb"},{"cp","Cp"},{"cvp","Cvp"},{"cm","Cm"},{"cwp","Cwp"},{"waterplane_cog.0",uiText("漂心 X")},{"waterplane_cog.1",uiText("漂心 Y")},{"waterplane_ix",uiText("水线面 Ix")},{"waterplane_iy",uiText("水线面 Iy")},{"kmt",uiText("横稳心高度 KMt")},{"kml",uiText("纵稳心高度 KMl")},{"lateral_area",uiText("侧投影面积")},{"weight",uiText("船壳材料重量")}}){
        const auto k=pair.first;QString suffix;
        if(k=="weight")suffix=w;else if(k.contains("area"))suffix=native+"²";else if(k=="waterplane_ix"||k=="waterplane_iy")suffix=native+"⁴";else if(!QStringList{"cb","cp","cvp","cm","cwp"}.contains(k))suffix=u;
        columns_.append({k,pair.second+(suffix.isEmpty()?QString{}:" ("+suffix+")")});
    }
    const auto rows=displayedHydroRows(result_,lengthInMillimetres_);
    const auto reported=[&](const QString& key){return std::any_of(rows.begin(),rows.end(),[&](const QJsonValue& r){return r.toObject().value(key).isDouble();});};
    if(mode_=="single"){
        const QList<std::tuple<const char*,QString,QString>> fields{
            {"entrance_angle",uiText("水线半进流角"),"°"},
            {"lcb_percent",uiText("纵向浮心位置 LCB（以水线中点为基准）"),"%"},
            {"bmt",uiText("横稳心半径 BMt"),u},{"bml",uiText("纵稳心半径 BMl"),u},
            {"submerged_length",uiText("水下部分总长"),u},{"submerged_beam",uiText("水下部分总宽"),u},
            {"lateral_centroid_x",uiText("水下侧投影形心 X"),u},
            {"lateral_centroid_z",uiText("水下侧投影形心 Z"),u},
            {"bulb_area",uiText("球鼻艏剖面积"),native+"²"},
            {"bulb_section_x",uiText("球鼻艏剖面 X"),u},
            {"bulb_centroid_z",uiText("球鼻艏剖面形心距船底高度"),u},
            {"bulb_section_coefficient",uiText("球鼻艏面积系数"),{}},
            {"total_surface_area",uiText("船壳总表面积"),native+"²"},
            {"weight_cog.0",uiText("船壳重心 X"),u},{"weight_cog.1",uiText("船壳重心 Y"),u},
            {"weight_cog.2",uiText("船壳重心距船底高度"),u},
            {"shell_draft_change",uiText("船壳重量估算的吃水修正"),u},
            {"shell_estimated_draft",uiText("船壳重量估算的吃水"),u},
            {"shell_gmt",uiText("船壳重量估算的 GMt"),u},{"shell_gml",uiText("船壳重量估算的 GMl"),u},
            {"shell_estimated_heel",uiText("船壳重量估算的横倾角"),"°"},
            {"shell_estimated_trim_angle",uiText("船壳重量估算的纵倾角"),"°"},
            {"shell_transverse_form_lever",uiText("横向形状稳性力臂"),u},
            {"shell_transverse_righting_lever",uiText("横向静稳性复原力臂"),u},
            {"shell_longitudinal_form_lever",uiText("纵向形状稳性力臂"),u},
            {"shell_longitudinal_righting_lever",uiText("纵向静稳性复原力臂"),u},
            {"shell_longitudinal_moment",uiText("纵向复原力矩"),"kN·m"},
            {"shell_trim_increment",uiText("纵倾角修正量"),"°"}};
        for(const auto& [key,label,unit]:fields){
            if(QString::fromLatin1(key).startsWith("bulb_")&&!reported("bulb_section_x"))continue;
            if(QString::fromLatin1(key).startsWith("shell_")&&!reported(key))continue;
            if(QString::fromLatin1(key).startsWith("weight_cog.")&&
               std::none_of(rows.cbegin(),rows.cend(),[](const auto& row){return row.toObject()["weight"].toDouble()>0;}))continue;
            columns_.append({key,unit.isEmpty()?label:label+" ("+unit+")"});
        }
    }
    if(mode_=="cross"&&reported("pitch_deg"))columns_.insert(3,{"pitch_deg",uiText("纵倾角 (°)")});
    const bool named=result_["inputs"].toObject()["use_loading_book"].toBool();
    const QVector<QPair<QString,QString>> details={{"lcg","LCG ("+u+")"},{"tcg","TCG ("+u+")"},{"vcg","VCG ("+u+")"},{"gg0",uiText("初稳性自由液面修正")+QStringLiteral(" (")+u+")"},{"aft_draft",uiText("艉垂线吃水")+QStringLiteral(" (")+u+")"},{"forward_draft",uiText("艏垂线吃水")+QStringLiteral(" (")+u+")"},{"required_gz",uiText("要求 GZ")+QStringLiteral(" (")+u+")"},{"gz_margin",uiText("GZ 裕量")+QStringLiteral(" (")+u+")"}};
    if(named){columns_.prepend({"case_name",uiText("工况名")});columns_+=details;}
    else if(reported("required_gz"))columns_+=details.mid(details.size()-2);
    if(reported("required_gz"))columns_.append(QPair<QString,QString>{"gz_assessment",uiText("判定")});
    if(impact_){
        tabs_->setTabVisible(tabs_->indexOf(impact_),named&&resultImpact_);
        if(named&&resultImpact_)populateImpact(impact_,result_,resultBaseline_);
        else impact_->setRowCount(0);
    }
    if(comparison_){
        tabs_->setTabVisible(tabs_->indexOf(comparison_),named);
        if(named){
            auto summary=details;
            summary.prepend({"case_name",uiText("工况名")});
            summary.insert(1,{"target_displacement",uiText("重量")+QStringLiteral(" (")+w+")"});
            summary.resize(summary.size()-2);
            comparison_->clear();comparison_->setRowCount(0);comparison_->setColumnCount(summary.size());
            QStringList labels;for(const auto& field:summary)labels<<field.second;
            comparison_->setHorizontalHeaderLabels(labels);
            setStudioHeaderGroups(comparison_,{
                {QString(uiText("重心 (%1)")).arg(u),2,{"X","Y","Z"}},
                {QString(uiText("垂线吃水 (%1)")).arg(u),6,{uiText("艉"),uiText("艏")}}
            });
            for(const auto& entry:rows){
                const auto row=entry.toObject();
                if(!row["heel"].isDouble()||row["heel"].toDouble()!=0)continue;
                const int index=comparison_->rowCount();comparison_->insertRow(index);
                for(int j=0;j<summary.size();++j){
                    const auto val=row[summary[j].first];
                    auto* item=new QTableWidgetItem(!j?val.toString():val.isDouble()?tableNumber::display(val.toDouble()):QStringLiteral("—"));
                    if(j)item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
                    if(val.isDouble()){item->setData(spreadsheet::ValueRole,val.toDouble());item->setToolTip(full(val.toDouble()));}
                    comparison_->setItem(index,j,item);
                }
            }
            refreshStudioDataTable(comparison_);
        }
    }
    columns_.append(QPair<QString,QString>{"message",mode_=="cross"?uiText("求解状态"):uiText("状态")});
    auto displayColumns=columns_;
    int errors=0,partial=0;
    if(mode_!="single"){
        const auto status=displayColumns.takeLast();displayColumns.prepend(status);
        table_->clear();table_->setColumnCount(displayColumns.size());
        QStringList labels;for(const auto& c:displayColumns)labels<<c.second;
        table_->setHorizontalHeaderLabels(labels);
        const QStringList optional={"aft_draft","forward_draft","required_gz","gz_margin"};
        for(int j=0;j<displayColumns.size();++j){const auto& k=displayColumns[j].first;
            table_->setColumnHidden(j,named&&optional.contains(k)&&!reported(k=="gz_margin"?QString("required_gz"):k));}
        const auto group=[&](const char* key,const char* title,const QString& unit,const QStringList& labels,QList<StudioHeaderGroup>& groups){
            auto first=std::find_if(displayColumns.cbegin(),displayColumns.cend(),[&](const auto& field){return field.first==key;});
            if(first!=displayColumns.cend())groups.append({QString(uiText(title)).arg(unit),int(first-displayColumns.cbegin()),labels});
        };
        QList<StudioHeaderGroup> groups;
        group("lcg","重心 (%1)",u,{"X","Y","Z"},groups);
        group("aft_draft","垂线吃水 (%1)",u,{uiText("艉"),uiText("艏")},groups);
        group("buoyancy.0","浮心 (%1)",u,{"X","Y","Z"},groups);
        group("waterplane_cog.0","漂心 (%1)",u,{"X","Y"},groups);
        group("waterplane_ix","水线面惯性矩 (%1)",native+"⁴",{"Ix","Iy"},groups);
        group("kmt","稳心高度 (%1)",u,{"KMt","KMl"},groups);
        setStudioHeaderGroups(table_,std::move(groups));
        table_->setRowCount(rows.size());
    }
    for(int i=0;i<rows.size();++i){const auto row=rows[i].toObject();const bool valid=row["status"]=="ok";if(!valid)++errors;if(row["partial"].toBool())++partial;
        if(mode_=="single")continue;
        for(int j=0;j<displayColumns.size();++j){const auto key=displayColumns[j].first;const auto v=value(row,key);
            if(key=="message"){
                const auto message=hydroMessage(v.toString());
                const bool incomplete=row["partial"].toBool();
                const auto status=message.isEmpty()
                    ?QString(!valid?uiText("未得到有效结果"):incomplete?uiText("部分量未提供"):
                        mode_=="cross"?uiText("已求解"):uiText("完成"))
                    :message;
                QString tooltip;
                if(!valid||incomplete||!message.isEmpty()){
                    tooltip=notation::contains(status)
                        ?QStringLiteral("<p>%1</p>").arg(notation::html(status,table_->font().pointSizeF()).replace('\n',"<br>"))
                        :status;
                }
                static_cast<SolveStatusTable*>(table_)->setSolveStatus(i,valid,status,tooltip);
                continue;
            }
            QString s=v.isDouble()?reportNumber(v.toDouble(),key):v.toString();
            if(v.isNull()&&valid)s=(key=="trim"&&row.contains("pitch_deg"))?uiText("不适用"):uiText("未提供");
            auto* item=new QTableWidgetItem(s);
            if(v.isDouble())item->setData(spreadsheet::ValueRole,v.toDouble());
            item->setToolTip(v.isDouble()?full(v.toDouble()):s);
            if(mode_=="table"&&v.isDouble())item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
            table_->setItem(i,j,item);
        }
    }
    const auto singleRow=mode_=="single"&&!rows.isEmpty()?rows.first().toObject():QJsonObject{};
    if(mode_=="single")renderSingleResult(singleRow);
    refreshStudioDataTable(table_);
    renderCurve(rows,u,w);
    reportPage_->setTables(reportTables(false));
    data_motion::finishTableUpdate(table_,"hydro:"+mode_);
    if(!updateStatus)return;
    const auto issue=mode_=="single"?singleHydroIssue(result_):QString{};
    if(!issue.isEmpty()){
        status_->setMessage(issue,StudioMessageRole::Warning);
        return;
    }
    status_->setMessage(hydroFeedbackText(rows.size(),errors,partial,result_["elapsed_ms"].toDouble()),
        errors||partial?StudioMessageRole::Warning:StudioMessageRole::Feedback);
}
void HydroDialog::renderCurve(const QJsonArray& rows,const QString& lengthUnit,const QString& massUnit){
    if(mode_!="cross"){
        auto* plot=static_cast<HydroPlot*>(plot_);
        plot->result=result_;plot->result["rows"]=rows;plot->lengthUnit=lengthUnit;plot->update();return;
    }
    auto data=std::make_shared<CalculationChartData>();
    data->method="hydro_cross";data->captionLanguage=uiLanguage();
    QMap<QString,int> groups;
    QVector<QJsonArray> points;
    const QString xTitle=uiText("横倾角 (°)"),yTitle=QStringLiteral("GZ (")+lengthUnit+")";
    for(const auto& entry:rows){
        const auto row=entry.toObject();
        const auto mass=row["target_displacement"];
        if(!mass.isDouble())continue;
        const auto name=row["case_name"].toString();
        const auto key=full(mass.toDouble())+"|"+name;
        auto found=groups.constFind(key);
        int index;
        if(found==groups.cend()){
            index=data->curves.size();groups.insert(key,index);
            CalculationCurve curve;
            curve.source=key;
            const auto displacement=tableNumber::display(mass.toDouble())+" "+massUnit;
            if(!name.isEmpty())curve.legendSuffix=" · "+displacement;
            curve.name=name.isEmpty()?displacement:name+curve.legendSuffix;
            curve.xTitle=xTitle;curve.yTitle=yTitle;curve.axis=yTitle;
            curve.color=curveColor(index);curve.width=1.8;curve.markers=true;
            data->curves.append(std::move(curve));
            points.append(QJsonArray{});
        }else index=found.value();
        const auto y=row["gz"];
        points[index].append(QJsonArray{row["heel"],row["status"]=="ok"&&y.isDouble()?y:QJsonValue(QJsonValue::Null)});
    }
    QJsonArray series;
    for(const auto& values:points)series.append(QJsonObject{{"points",values}});
    data->decodeNumeric(QJsonObject{{"series",series}});
    data->curves.removeIf([](const auto& curve){return curve.finitePoints==0;});
    auto next=std::make_shared<CalculationChartState>();next->data=data;next->selected=-1;
    QMap<QString,bool> previous;
    if(stabilityChart_&&stabilityChart_->data){
        for(int i=0;i<stabilityChart_->data->curves.size();++i)
            previous[stabilityChart_->data->curves[i].source]=stabilityChart_->visible.value(i,true);
    }
    for(const auto& curve:data->curves)next->visible.append(previous.value(curve.source,true));
    stabilityChart_=next;
    static_cast<CalculationPlot*>(plot_)->setState(std::move(next));
}
void HydroDialog::renderSingleResult(const QJsonObject& row){
    table_->clearSpans();table_->setRowCount(0);
    const QList<QPair<QString,QStringList>> groups{
        {uiText("浮态"),{"draft","heel","trim"}},
        {uiText("排水与船型系数"),{"displacement","volume","submerged_length","submerged_beam","wetted_area","cb","cp","cvp","cm"}},
        {uiText("浮心"),{"buoyancy.0","lcb_percent","buoyancy.1","buoyancy.2"}},
        {uiText("水线面"),{"lwl","bwl","waterplane_area","cwp","entrance_angle","waterplane_cog.0","waterplane_cog.1","waterplane_ix","waterplane_iy"}},
        {uiText("初稳性"),{"kmt","kml","bmt","bml"}},
        {uiText("中横剖面"),{"midship_x","midship_area"}},
        {uiText("球鼻艏"),{"bulb_area","bulb_section_x","bulb_centroid_z","bulb_section_coefficient"}},
        {uiText("水下侧投影"),{"lateral_area","lateral_centroid_x","lateral_centroid_z"}},
        {uiText("船壳材料"),{"total_surface_area","weight","weight_cog.0","weight_cog.1","weight_cog.2"}},
        {uiText("船壳重量估算"),{"shell_draft_change","shell_estimated_draft","shell_gmt","shell_gml",
                                "shell_estimated_heel","shell_estimated_trim_angle","shell_transverse_form_lever",
                                "shell_transverse_righting_lever","shell_longitudinal_form_lever",
                                "shell_longitudinal_righting_lever","shell_longitudinal_moment","shell_trim_increment"}}
    };
    for(const auto& group:groups){
        int heading=-1;
        for(const auto& key:group.second){
            const auto field=std::find_if(columns_.cbegin(),columns_.cend(),[&](const auto& field){return field.first==key;});
            if(field==columns_.cend())continue;
            if(heading<0){
                heading=table_->rowCount();table_->insertRow(heading);auto* label=new QTableWidgetItem(group.first);
                label->setData(Qt::UserRole,"section");label->setFlags(Qt::ItemIsEnabled);
                QFont face;face.setWeight(QFont::DemiBold);label->setFont(face);
                label->setForeground(QColor("#225e55"));label->setBackground(QColor("#e5efea"));
                table_->setItem(heading,0,label);table_->setSpan(heading,0,1,3);
            }
            const auto [name,unit]=splitUnit(field->second);const auto v=value(row,key);
            const QString display=v.isDouble()?reportNumber(v.toDouble(),key):v.isString()?v.toString():QStringLiteral("—");
            const int at=table_->rowCount();table_->insertRow(at);
            const QStringList cells{name,display,unit.isEmpty()?QStringLiteral("—"):unit};
            for(int col=0;col<3;++col){
                auto* cell=new QTableWidgetItem(cells[col]);cell->setData(Qt::UserRole,key);
                cell->setTextAlignment(Qt::AlignVCenter|(col==1&&v.isDouble()?Qt::AlignRight:Qt::AlignLeft));
                if(col==1){cell->setToolTip(v.isDouble()?full(v.toDouble()):display);if(v.isDouble()){cell->setData(Qt::UserRole+1,v.toDouble());cell->setData(spreadsheet::ValueRole,v.toDouble());}}
                table_->setItem(at,col,cell);
            }
        }
    }
}
QByteArray HydroDialog::csv()const{
    auto quote=[](QString s){return '"'+s.replace('"',"\"\"")+'"';};QStringList lines,heads;
    for(auto c:columns_)heads<<quote(c.second);
    lines<<heads.join(',');
    for(const auto& entry:displayedHydroRows(result_,lengthInMillimetres_)){
        const auto values=entry.toObject();QStringList row;
        for(const auto& column:columns_){
            const auto field=value(values,column.first);
            row<<(field.isDouble()?full(field.toDouble()):
                  quote(column.first=="message"?hydroMessage(field.toString()):field.toString()));
        }
        lines<<row.join(',');
    }
    return QByteArray("\xEF\xBB\xBF")+(lines.join("\r\n")+"\r\n").toUtf8();
}
QString HydroDialog::reportText(bool html,const report::PdfTableLayout* pdf)const{
    QString text=report::heading("FreeShip 26 — "+windowTitle(),html,true);
    for(const auto& table:reportTables(pdf!=nullptr))text+=report::render(table,html,pdf);
    return text;
}
QList<HydroReportTable> HydroDialog::reportTables(bool printLayout)const{
    if(mode_=="table")return draftReportTables(printLayout);
    QList<HydroReportTable> tables;
    const bool metric=result_["units"]=="metric";
    const bool mm=lengthInMillimetres_;
    const auto native=lengthPresentation::nativeUnit(!metric);
    const QString unit=lengthPresentation::symbol(native,mm),mass=metric?"t":"long ton";
    const auto inputs=result_["inputs"].toObject();
    const QStringList headings{uiText("参数"),uiText("数值"),uiText("单位")};
    const QList<int> columnWidths{42,34,24};
    HydroReportTable conditions({uiText("计算基准"),headings,{}, {0,1,2},columnWidths,480});
    const double keel=result_["keel_z"].toDouble()*lengthPresentation::scale(native,mm);
    const double density=result_["water_density"].toDouble(),appendage=result_["appendage_coefficient"].toDouble();
    conditions.append({uiText("模型"),inputs["model_name"].toString(),{}});
    conditions.append({uiText("船体最低点 Z"),reportNumber(keel),unit},{{},keel});
    conditions.append({uiText("水密度"),tableNumber::display(density),metric?"t/m³":"lb/ft³"},{{},density});
    conditions.append({uiText("附体系数"),tableNumber::display(appendage),{}},{{},appendage});
    const auto design=result_["design_dimensions"].toObject();
    for(const auto& [key,label]:DesignDimensions){
        const auto length=lengthPresentation::value(design.value(key),native,mm);
        if(length.isDouble())conditions.append({uiText(label),reportNumber(length.toDouble()),unit},{{},length});
    }
    HydroReportTable parameters({uiText("输入"),headings,{}, {0,1,2},columnWidths,480});
    const QList<QPair<QString,QString>> fields{
        {"draft",uiText("吃水 (")+unit+")"},{"heel",uiText("横倾角 (°)")},{"trim",uiText("纵倾差 (")+unit+")"},
        {"angles",uiText("横倾角 (°)")},{"displacements",uiText("排水量 (")+mass+")"},{"lcg",uiText("重心 X (")+unit+")"},
        {"tcg",uiText("重心 Y (")+unit+")"},{"vcg",uiText("重心 Z (")+unit+")"},{"free_trim",uiText("自由纵倾")}};
    for(const auto& field:fields){
        if(inputs["use_loading_book"].toBool()&&QStringList{"displacements","lcg","tcg","vcg"}.contains(field.first))continue;
        const auto v=displayedHydroInput(inputs,field.first,native,mm);if(v.isUndefined()||v.isNull())continue;
        const auto [label,units]=splitUnit(field.second);
        const auto display=v.isBool()?QString(v.toBool()?uiText("是"):uiText("否")):
            v.isArray()?list(v.toArray()):reportNumber(v.toDouble());
        parameters.append({label,display,units},{{},v});
    }
    tables<<std::move(conditions)<<std::move(parameters);
    if(mode_=="cross"){
        auto summary=rightingArmSummary(result_,unit,lengthPresentation::scale(native,mm),mass);
        if(!summary.rows.isEmpty())tables.append(std::move(summary));
        auto legacy=legacyStabilitySummary(result_,native,mm,mass);
        if(!legacy.rows.isEmpty())tables.append(std::move(legacy));
    }
    if(inputs["use_loading_book"].toBool()){
        using namespace fs::loading;
        const auto book=unifiedBook(inputs["loading_book"].toObject(),uiText("货物"));
        const auto appendWeights=[&](const QString& title,const QJsonArray& items){
            if(items.isEmpty())return;
            HydroReportTable table({title,{},{},{}});
            if(printLayout)table.leftColumns={0,1};
            struct WeightColumn {int field; bool tankCoordinate=false;};
            std::vector<WeightColumn> columns;
            for(int col=Name;col<ColumnCount;++col){
                if(printLayout&&col==X){
                    for(const bool tank:{false,true}){
                        const bool hasKind=std::any_of(items.begin(),items.end(),[tank](const auto& item){
                            return (itemShape(item.toObject()["kind"].toString())>=0)==tank;
                        });
                        if(!hasKind)continue;
                        table.groups.append({QString(uiText(tank?"底部中心 (%1)":"重心 (%1)")).arg("m"),
                                             int(columns.size()),{"X","Y","Z"}});
                        for(int axis=X;axis<=Z;++axis){
                            table.headers.append(uiText(itemFields[axis].title));
                            columns.push_back({axis,tank});
                        }
                    }
                    col=Z;
                    continue;
                }
                if(std::none_of(items.begin(),items.end(),[col](const auto& item){
                    return usesItemColumn(item.toObject()["kind"].toString(),ItemColumn(col));
                }))continue;
                table.headers.append(uiText(itemFields[col].title));
                columns.push_back({col});
            }
            for(auto entry:items){
                const auto item=entry.toObject();const auto kind=item["kind"].toString();
                QStringList cells;
                QList<QJsonValue> raw;
                for(const auto& column:columns){
                    const int col=column.field;
                    const auto v=item[itemFields[col].key];
                    if(col==Kind)cells<<uiText(itemTitle(kind));
                    else if(!usesItemColumn(kind,ItemColumn(col)))cells<<QStringLiteral("—");
                    else if(printLayout&&col>=X&&col<=Z&&column.tankCoordinate!=(itemShape(kind)>=0))cells<<QStringLiteral("—");
                    else cells<<(v.isDouble()?tableNumber::display(v.toDouble()):v.toString());
                    raw.append(cells.last()==QStringLiteral("—")?QJsonValue():v);
                }
                table.append(std::move(cells),raw);
            }
            tables.append(std::move(table));
        };
        appendWeights(uiText("所有工况都具有的重量项"),book["shared_items"].toArray());
        for(auto entry:book["cases"].toArray()){
            const auto row=entry.toArray();
            appendWeights(row.at(0).toString()+" · "+uiText("重量项"),row.at(1).toArray());
        }
    }
    const auto rows=displayedHydroRows(result_,lengthInMillimetres_);
    const auto cell=[](const QJsonObject& row,const QString& key){
        const auto v=value(row,key);
        if(v.isDouble())return reportNumber(v.toDouble(),key);
        if(key=="message"){
            if(!v.toString().isEmpty())return hydroMessage(v.toString());
            return QString(row["status"]=="ok"&&!row["partial"].toBool()?uiText("完成"):uiText("未得到有效结果"));
        }
        return v.isString()?v.toString():QStringLiteral("—");
    };
    if(mode_=="single"){
        const auto row=rows.isEmpty()?QJsonObject{}:rows.first().toObject();
        HydroReportTable results({uiText("结果"),headings,{}, {0,1,2},columnWidths,480});
        for(const auto& field:columns_){
            const auto [label,units]=splitUnit(field.second);
            if(row["status"]!="ok"&&value(row,field.first).isUndefined()&&field.first!="message")continue;
            results.append({label,cell(row,field.first),units},{{},value(row,field.first)});
        }
        tables.append(std::move(results));
        const auto above=aboveWaterGeometry(result_);
        if(!above.isEmpty()){
            HydroReportTable opening({uiText("设计水线上方的旧版估算"),headings,{}, {0,1,2},columnWidths,480});
            const auto scale=lengthPresentation::scale(native,mm);
            for(const auto& [key,label,symbol,factor]:QList<std::tuple<const char*,const char*,QString,double>>{
                {"legacy_opening_height","最低敞口点距设计水线高度",unit,scale},
                {"legacy_opening_height_percent","最低敞口高度占船体总长","%",1},
                {"legacy_stability_estimate","旧版稳性估算系数",{},1}}){
                if(const auto v=above[key];v.isDouble()){
                    const double number=v.toDouble()*factor;
                    opening.append({uiText(label),reportNumber(number),symbol},{{},number});
                }
            }
            if(!opening.rows.isEmpty())tables.append(std::move(opening));
        }
    }else{
        if(inputs["use_loading_book"].toBool()){
            const auto book=inputs["loading_book"].toObject();
            for(auto c:book["cases"].toArray()){
                const auto name=c.toArray()[0].toString().trimmed();
                HydroReportTable eq({name+" · "+uiText("正浮角 0°"),headings,{}, {}});
                if(printLayout){
                    eq.headers.clear();
                    eq.groups={
                        {QString(uiText("总重心"))+" ("+unit+")",1,{"X","Y","Z"}},
                        {QString(uiText("垂线吃水 (%1)")).arg(unit),5,{uiText("艉"),uiText("艏")}}
                    };
                }
                HydroReportTable curve({name+" · GZ",{uiText("横倾角 (°)"),"GZ ("+unit+")",uiText("状态")},{},{}});
                HydroReportTable criteria({uiText("自定义 GZ 衡准"),{uiText("横倾角 (°)"),uiText("要求值")+QString(" (")+unit+")",uiText("计算值")+QString(" (")+unit+")",uiText("裕量")+QString(" (")+unit+")",uiText("判定")},{},{}});
                for(auto item:rows){auto r=item.toObject();if(r["case_name"]!=name)continue;
                    if(r["heel"].toDouble()==0){
                        QStringList upright;
                        for(const auto& col:columns_){
                            if(!QStringList{"target_displacement","lcg","tcg","vcg","gg0","aft_draft","forward_draft"}.contains(col.first))continue;
                            if(printLayout){
                                if(eq.headers.size()<7)eq.headers.append(col.second);
                                upright.append(cell(r,col.first));
                            }else{
                                auto [title,u]=splitUnit(col.second);
                                eq.append({title,cell(r,col.first),u},{{},value(r,col.first)});
                            }
                        }
                        if(printLayout)eq.append(std::move(upright));
                    }
                    curve.append({cell(r,"heel"),cell(r,"gz"),cell(r,"message")},{r["heel"],r["gz"]});
                    if(r.contains("required_gz")){
                        const auto margin=r["gz_margin"];
                        criteria.append({cell(r,"heel"),cell(r,"required_gz"),cell(r,"gz"),cell(r,"gz_margin"),
                                         !margin.isDouble()?uiText("未评估"):margin.toDouble()>=0?uiText("满足"):uiText("不满足")},
                                        {r["heel"],r["required_gz"],r["gz"],margin});
                    }
                }
                tables<<std::move(eq)<<std::move(curve)<<std::move(criteria);
            }return tables;
        }
        HydroReportTable results({uiText("结果"),{},{},{int(columns_.size()-1)}});
        for(const auto& field:columns_)results.headers.append(field.second);
        for(const auto& entry:rows){
            QStringList cells;const auto row=entry.toObject();
            QList<QJsonValue> raw;
            for(const auto& field:columns_){
                cells.append(cell(row,field.first));
                raw.append(value(row,field.first));
            }
            results.append(std::move(cells),raw);
        }
        tables.append(std::move(results));
    }
    return tables;
}
QList<HydroReportTable> HydroDialog::draftReportTables(bool printLayout)const{
    const bool metric=result_["units"]=="metric";
    const bool mm=lengthInMillimetres_;
    const auto native=lengthPresentation::nativeUnit(!metric);
    const auto unit=lengthPresentation::symbol(native,mm);
    const auto inputs=result_["inputs"].toObject();
    const auto summary=tableNumber::display;
    const auto rows=displayedHydroRows(result_,lengthInMillimetres_);
    QList<DraftTable> tables{
        {uiText("排水量与水线尺度"),{"draft","displacement","volume","lwl","bwl","weight"}},
        {uiText("浮心与稳心"),{"draft","buoyancy.0","buoyancy.1","buoyancy.2","kmt","kml"}},
        {uiText("剖面与面积"),{"draft","midship_x","midship_area","waterplane_area","wetted_area","lateral_area"}},
        {uiText("水线面特性"),{"draft","waterplane_cog.0","waterplane_cog.1","waterplane_ix","waterplane_iy"}},
        {uiText("船型系数"),{"draft","cb","cp","cvp","cm","cwp"}},
    };
    const auto columnHeading=[this](const QString& key){
        for(const auto& column:columns_)if(column.first==key)return column.second;
        return key;
    };
    HydroReportTable conditions({uiText("计算基准"),{uiText("参数"),uiText("数值"),uiText("单位")},{},{0,1,2},{42,34,24},480});
    const auto addCondition=[&](const QString& label,double number,const QString& units={}){
        conditions.append({label,summary(number),units},{{},number});
    };
    const auto length=[&](const char* key){return displayedHydroInput(inputs,key,native,mm).toDouble();};
    conditions.append({uiText("模型"),inputs["model_name"].toString().simplified()});
    addCondition(uiText("起始吃水"),length("start"),unit);
    addCondition(uiText("终止吃水"),length("end"),unit);
    addCondition(uiText("吃水间隔"),length("step"),unit);
    addCondition(uiText("横倾"),0,"°");
    addCondition(uiText("纵倾差"),length("trim"),unit);
    addCondition(uiText("水密度"),result_["water_density"].toDouble(),metric?"t/m³":"lb/ft³");
    addCondition(uiText("附体系数"),result_["appendage_coefficient"].toDouble());
    QList<HydroReportTable> sections;
    sections.append(std::move(conditions));
    HydroReportTable issues({uiText("需查看的工况"),{columnHeading("draft"),columnHeading("message")},{},{1}});
    for(const auto& entry:rows){
        const auto row=entry.toObject();
        if(row["status"]=="ok"&&!row["partial"].toBool())continue;
        auto message=hydroMessage(row["message"].toString()).simplified();
        if(message.isEmpty())message=row["status"]=="ok"?uiText("部分量未提供"):uiText("未得到有效结果");
        issues.append({reportNumber(row["draft"].toDouble(),"draft"),message},{row["draft"]});
    }
    sections.append(std::move(issues));
    for(const auto& group:tables){
        HydroReportTable table({group.title,{},{},{}});
        for(const auto& key:group.keys)table.headers.append(columnHeading(key));
        if(printLayout&&group.keys.contains("buoyancy.0"))table.groups={
            {QString(uiText("浮心 (%1)")).arg(unit),1,{"X","Y","Z"}},
            {QString(uiText("稳心高度 (%1)")).arg(unit),4,{"KMt","KMl"}}
        };
        if(printLayout&&group.keys.contains("waterplane_cog.0"))table.groups={
            {QString(uiText("漂心 (%1)")).arg(unit),1,{"X","Y"}},
            {QString(uiText("水线面惯性矩 (%1)")).arg(native+"⁴"),3,{"Ix","Iy"}}
        };
        for(const auto& entry:rows){
            const auto row=entry.toObject();QStringList cells;
            QList<QJsonValue> raw;
            for(const auto& key:group.keys){
                const auto field=value(row,key);
                const bool valid=field.isDouble()&&(key=="draft"||row["status"]=="ok");
                cells.append(valid?reportNumber(field.toDouble(),key):QStringLiteral("—"));
                raw.append(valid?field:QJsonValue());
            }
            table.append(std::move(cells),raw);
        }
        sections.append(std::move(table));
    }
    return sections;
}
int HydroDialog::currentAuxiliaryIndex()const{
    return auxiliaryStack_?auxiliaryStack_->currentIndex():-1;
}
void HydroDialog::renderAuxiliaryPage(){
    if(!auxiliaryPage_)return;
    if(tabs_->currentWidget()!=auxiliaryPage_){auxiliaryNotice_->hide();return;}
    const int index=currentAuxiliaryIndex();
    if(index<0||index>=auxiliaryViews_.size())return;
    auto* table=auxiliaryViews_[index];
    const QString name=AuxiliaryFiles[index];
    if(name==AboveWaterFile){
        auxiliaryNotice_->setText({});auxiliaryNotice_->hide();
        const auto geometry=aboveWaterGeometry(result_);
        if(geometry.isEmpty()||table->model())return;
        table->setModel(new AuxiliaryTable(geometry,name,result_["units"]=="metric",{},table));
        data_motion::finishTableUpdate(table,"auxiliary:"+name);
        refreshStudioDataTable(table);
        return;
    }
    const auto notice=auxiliaryWarnings_.value(name);
    auxiliaryNotice_->setText(notice);auxiliaryNotice_->setVisible(!notice.isEmpty());
    const auto data=auxiliaryResults_.value(name);
    if(data.isEmpty()||table->model())return;
    QStringList layerLabels;for(const auto& layer:session_.model()->layers)layerLabels.append(layer.name);
    const bool metric=data["units"]=="metric";
    const QString unit=metric?"m":"ft";
    if(auto* label=table->parentWidget()->findChild<QLabel*>("AuxiliaryAreaUnits",Qt::FindDirectChildrenOnly)){
        const auto area=QString(uiText("面积 (%1)")).arg(unit+QStringLiteral("²"));
        label->setText(name=="Bonjean.txt"
            ? QString(uiText("吃水 (%1)")).arg(unit)+QStringLiteral("  ·  ")+area
            : area);
    }
    table->setModel(new AuxiliaryTable(data["auxiliary"].toObject(),name,metric,layerLabels,table));
    if(name=="Weights.txt")setStudioHeaderGroups(table,{
        {QString(uiText("面积形心 (%1)")).arg(unit),4,{"X","Y","Z"}},
        {QString(uiText("纵向范围 (%1)")).arg(unit),7,{uiText("最小 X"),uiText("最大 X")}}
    });
    else if(name=="Sterns.txt")setStudioHeaderGroups(table,{
        {QString(uiText("水线端点 X (%1)")).arg(unit),1,{uiText("艉端"),uiText("艏端")}}
    });
    data_motion::finishTableUpdate(table,"auxiliary:"+name);
    refreshStudioDataTable(table);
}
QJsonObject HydroDialog::auxiliaryFile(int index)const{
    if(index<0||index>=auxiliaryViews_.size())return {};
    const QString name=AuxiliaryFiles[index];
    if(name==AboveWaterFile){
        const auto table=aboveWaterTable(aboveWaterGeometry(result_),result_["units"]=="metric");
        if(table.rows.isEmpty())return {};
        return {{"name",name},{"text",report::render(table,false)}};
    }
    for(const auto& entry:auxiliaryResults_.value(name)["auxiliary"].toObject()["files"].toArray())
        if(entry.toObject()["name"]==name)return entry.toObject();
    return {};
}
bool HydroDialog::selectAuxiliary(int index){
    if(!auxiliaryStack_||index<0||index>=auxiliaryViews_.size()||
        !tabs_->isTabEnabled(tabs_->indexOf(auxiliaryPage_)))return false;
    auxiliaryStack_->setCurrentIndex(index);auxiliaryChoices_->button(index)->setChecked(true);
    tabs_->setCurrentWidget(auxiliaryPage_);renderAuxiliaryPage();refreshState();return true;
}
QString HydroDialog::exportAuxiliary(const QString& path,int index)const{
    const auto entry=auxiliaryFile(index);if(entry.isEmpty())return uiText("没有可保存的附加表。");
    const auto bytes=entry["text"].toString().toUtf8();QSaveFile file(path);file.setDirectWriteFallback(false);
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())return uiText("附加表保存失败，原文件未替换：")+file.errorString();
    return {};
}
QString HydroDialog::exportReport(const QString& path,const QString& format)const{
    if(result_.isEmpty())return uiText("尚无完整计算结果。");
    if(format=="xlsx"){
        const auto input=result_["inputs"].toObject();
        const bool metric=result_["units"]=="metric";
        const bool mm=lengthInMillimetres_;
        const auto native=lengthPresentation::nativeUnit(!metric);
        const QString length=lengthPresentation::symbol(native,mm),mass=metric?"t":"long ton";
        spreadsheet::Rows conditions{{uiText("参数"),uiText("数值"),uiText("单位")},
            {uiText("模型"),input["model_name"].toString()},
            {uiText("水密度"),result_["water_density"].toVariant(),metric?"t/m³":"lb/ft³"},
            {uiText("附体系数"),result_["appendage_coefficient"].toVariant()}};
        const auto design=result_["design_dimensions"].toObject();
        for(const auto& [key,label]:DesignDimensions){
            const auto value=lengthPresentation::value(design.value(key),native,mm);
            if(value.isDouble())conditions.append({uiText(label),value.toVariant(),length});
        }
        const QList<std::tuple<const char*,QString,QString>> fields{
            {"start",uiText("起始吃水"),length},{"end",uiText("终止吃水"),length},{"step",uiText("吃水间隔"),length},
            {"draft",uiText("吃水"),length},{"trim",uiText("纵倾差"),length},{"heel",uiText("横倾角"),"°"},
            {"angles",uiText("横倾角"),"°"},{"displacements",uiText("排水量"),mass},
            {"lcg","LCG",length},{"tcg","TCG",length},{"vcg","VCG",length}};
        for(const auto& [key,label,unit]:fields){
            const auto value=displayedHydroInput(input,key,native,mm);
            if(value.isUndefined()||value.isNull())continue;
            conditions.append({label,value.isArray()?QVariant(list(value.toArray())):value.toVariant(),unit});
        }
        QList<spreadsheet::Sheet> sheets{{uiText("结果表"),spreadsheet::tableRows(*table_,false,true)},
                                         {uiText("计算条件"),std::move(conditions)}};
        if(mode_=="cross"){
            const QList<HydroReportTable> summaries{
                rightingArmSummary(result_,length,lengthPresentation::scale(native,mm),mass),
                legacyStabilitySummary(result_,native,mm,mass)};
            for(const auto& summary:summaries){
                if(summary.rows.isEmpty())continue;
                spreadsheet::Rows rows;
                QVariantList headings;
                for(const auto& label:summary.headers)headings.append(label);
                rows.append(headings);
                for(qsizetype r=0;r<summary.rows.size();++r){
                    QVariantList row;
                    for(qsizetype c=0;c<summary.rows[r].size();++c){
                        const auto number=summary.numbers.constFind({r,c});
                        row.append(number!=summary.numbers.cend()?QVariant(*number):QVariant(summary.rows[r][c]));
                    }
                    rows.append(row);
                }
                sheets.append({summary.title,std::move(rows)});
            }
        }
        return spreadsheet::writeWorkbook(path,sheets);
    }
    QSaveFile file(path);file.setDirectWriteFallback(false);if(!file.open(QIODevice::WriteOnly))return uiText("无法写入报告：")+file.errorString();
    if(format=="pdf"){
        QPdfWriter writer(&file);writer.setPageSize(QPageSize(QPageSize::A4));writer.setResolution(120);
        QTextDocument doc;
        if(mode_!="single")writer.setPageOrientation(QPageLayout::Landscape);
        doc.setDefaultFont(studioTextFont(QFont("Microsoft YaHei UI",9)));
        // QTextDocument::print uses 20 mm margins for an unpaginated document.
        constexpr qreal printMarginsMm=40;
        const qreal usableMm=writer.pageLayout().fullRect(QPageLayout::Millimeter).width()-printMarginsMm;
        const int usableWidth=qFloor(usableMm*QFontMetricsF(doc.defaultFont()).fontDpi()/25.4-2*doc.documentMargin());
        const report::PdfTableLayout layout{doc.defaultFont(),usableWidth};
        report::setHtml(&doc,reportText(true,&layout));
        doc.print(&writer);
    }else{
        QByteArray bytes;if(format=="csv")bytes=csv();else if(format=="json")bytes=QJsonDocument(result_).toJson(QJsonDocument::Indented);else if(format=="txt")bytes=reportText(false).toUtf8();else return uiText("未知报告格式。");
        if(file.write(bytes)!=bytes.size())return uiText("报告写入未完成，原文件未替换。");
    }
    if(!file.commit())return uiText("无法完成报告保存：")+file.errorString();
    return {};
}
