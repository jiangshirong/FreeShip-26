// SPDX-License-Identifier: GPL-2.0-or-later
#include "openfoam_dialog.h"
#include "openfoam_choice_table.h"
#include "studio_sliding_choice.h"
#include "calculation_plot.h"
#include "openfoam_view.h"
#include "studio_ui.h"
#include "table_number.h"
#include "ui_language.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTabWidget>
#include <algorithm>
#include <QHeaderView>
#include <QScrollBar>
#include <QSpinBox>
#include <cmath>
#include <limits>
#include <optional>

namespace {
enum Metric { Force, Components, Moment, Coefficient, Water, Courant, Residual, Profile, Probe,
              LinePressure, LineSpeed, LineWater, TransverseForce, YawMoment, Heave, Pitch, Propulsion, PropellerCoefficients, PropellerAdvance };
struct MetricLabel { const char* caption; const char* unit; };
constexpr MetricLabel metrics[] = {
    {"纵向力","N"}, {"纵向力分量","N"}, {"纵倾力矩","N·m"}, {"纵向力系数","—"},
    {"水位探针","m"}, {"Courant 数","—"}, {"压力残差","—"}, {"尾流速度剖面","m/s"},
    {"压力探针","Pa"}, {"压力","Pa"}, {"流速大小","m/s"}, {"水相体积分数","—"},
    {"侧向升力","N"}, {"偏航力矩","N·m"}, {"升沉位移","m"}, {"纵倾角","°"}, {"推进载荷","N"},
    {"桨盘系数","—"}, {"桨盘进速比","—"},
};

bool isLoadMetric(int id) { return id<=Coefficient || id==TransverseForce || id==YawMoment || id==Heave || id==Pitch || id==Propulsion; }

QString caseFile(const QString& directory,const QString& relative) {
    if (directory.isEmpty() || relative.isEmpty() || QDir::isAbsolutePath(relative)) return {};
    const auto root=QFileInfo(directory).canonicalFilePath();
    const auto path=QFileInfo(QDir(root).filePath(relative)).canonicalFilePath();
    return !root.isEmpty() && path.startsWith(root+'/') ? path : QString{};
}

bool openData(QFile& file,const QString& directory,const QString& relative,qint64 limit=96*1024*1024) {
    const auto path=caseFile(directory,relative);
    if (path.isEmpty()) return false;
    file.setFileName(path);
    return file.open(QIODevice::ReadOnly) && file.size()<=limit;
}

QVector<double> values(const QList<QByteArray>& columns) {
    QVector<double> result;
    result.reserve(columns.size());
    for (const auto& column:columns) {
        bool ok=false;
        const auto number=column.toDouble(&ok);
        if (!ok || !std::isfinite(number)) return {};
        result.append(number);
    }
    return result;
}

struct Statistics { double mean, rms; };
double interpolatedY(const QPointF& a,const QPointF& b,double x) {
    return a.y()+(b.y()-a.y())*(x-a.x())/(b.x()-a.x());
}

QVector<QPointF> pointsInWindow(const QVector<QPointF>& points,double start,double end) {
    if (points.size()<2 || end<=start) return points;
    const auto seek=[&](double x) {
        return std::lower_bound(points.cbegin(),points.cend(),x,
                                [](const QPointF& point,double time){return point.x()<time;});
    };
    const auto first=seek(start), last=seek(end);
    QVector<QPointF> clipped;
    if (first!=points.cend() && first!=points.cbegin() && first->x()>start)
        clipped.append({start,interpolatedY(*(first-1),*first,start)});
    for (auto it=first;it!=last;++it) clipped.append(*it);
    if (last!=points.cend()) {
        if (last->x()==end) clipped.append(*last);
        else if (last!=points.cbegin()) clipped.append({end,interpolatedY(*(last-1),*last,end)});
    }
    return clipped;
}

std::optional<Statistics> statistics(const QVector<QPointF>& points,double first,double last) {
    if (points.size()<2 || last<=first || first<points.front().x() || last>points.back().x()) return {};
    double integral=0,squared=0;
    for (qsizetype i=1;i<points.size();++i) {
        const auto a=points[i-1], b=points[i];
        const auto left=std::max(first,a.x()), right=std::min(last,b.x());
        if (right<=left || b.x()<=a.x()) continue;
        const auto start=interpolatedY(a,b,left), stop=interpolatedY(a,b,right);
        integral+=(start+stop)*(right-left)/2.;
        squared+=(start*start+start*stop+stop*stop)*(right-left)/3.;
    }
    const auto mean=integral/(last-first);
    return Statistics{mean,std::sqrt(std::max(0.,squared/(last-first)-mean*mean))};
}

double coefficientScale(const QJsonObject& conditions,double area) {
    const auto u=conditions["speed_m_per_s"].toDouble();
    const auto rho=conditions["fluid_density_kg_m3"].toDouble(conditions["water_density_kg_m3"].toDouble(998.2));
    return u>0 && rho>0 && area>0 ? 1/(0.5*rho*u*u*area) : 0.;
}

QByteArray csvText(QString value) {
    value.replace('"', "\"\"");
    return '"'+value.toUtf8()+'"';
}
}

QJsonObject OpenFoamDialog::caseRecord(const QString& directory) {
    QFile file;
    if (!openData(file,directory,"run.json",1024*1024)) return {};
    const auto data=QJsonDocument::fromJson(file.readAll()).object();
    return data["schema_version"].toInt()==1 && data["state"]=="completed" ? data : QJsonObject{};
}

bool OpenFoamDialog::openCase(const QString& directory) {
    if (run_) return false;
    const auto record=caseRecord(directory);
    if (record.isEmpty()) return false;
    const auto canonical=QFileInfo(directory).canonicalFilePath();
    if (record["operation"]=="slice"||record["operation"]=="line") {
        const auto source=QFileInfo(record["source_case"].toString()).canonicalFilePath();
        if (casePath_!=source) {
            const auto sourceRecord=source.isEmpty()?QJsonObject{}:caseRecord(source);
            const auto operation=sourceRecord["operation"].toString();
            // Older saved solver runs predate the operation marker.
            const bool restored=!sourceRecord.isEmpty() && (operation.isEmpty()||operation=="solve") &&
                showCase(source,sourceRecord);
            if (!restored&&!casePath_.isEmpty()) return false;
        }
        // A saved sample also remains readable even if its source was moved.
        return showSample(canonical,record,true);
    }
    return showCase(canonical,record);
}

bool OpenFoamDialog::showCase(const QString& directory,const QJsonObject& record) {
    auto data=loadSeries(directory,record);
    if (data[Force].isEmpty() && record["flow_fields"].toObject().isEmpty() &&
        record["mesh_preview"].toObject()["surfaces"].toObject().isEmpty()) return false;
    clearSamples();
    casePath_=directory;
    status_=record;
    setProperty("openfoam_case_path",casePath_);
    setProperty("openfoam_state",status_["state"].toString());
    series_=std::move(data);
    reference_={};
    referencePath_.clear();
    referenceConditions_={};
    resetCurveWindow();
    flow_->setCase(casePath_,status_["flow_fields"].toObject(),status_.contains("flow_fields_error"));
    showMesh();
    refreshSliceSource();
    translate();
    if (pages_->isTabEnabled(pages_->indexOf(flow_))) pages_->setCurrentWidget(flow_);
    else if (pages_->isTabEnabled(pages_->indexOf(plot_->parentWidget()))) pages_->setCurrentWidget(plot_->parentWidget());
    else if (pages_->isTabEnabled(pages_->indexOf(meshPage_))) pages_->setCurrentWidget(meshPage_);
    return true;
}

void OpenFoamDialog::clearSamples() {
    sampleRunPath_.clear();
    sampleStatus_={};
    lineResultPath_.clear();
    lineResult_={};
    lineSeries_={};
    sampledSlice_->setCase({},{});
    setProperty("openfoam_sample_path",QString{});
    setProperty("openfoam_sample_state",QString{});
    refreshLineSample();
}

bool OpenFoamDialog::showSample(const QString& directory,const QJsonObject& record,bool restoreInputs) {
    const bool lineMode=record["operation"]=="line";
    const auto geometry=record[lineMode?"line":"slice"].toObject();
    if (lineMode) {
        auto data=loadSeries(directory,record);
        if (data[LinePressure].isEmpty())return false;
        lineResultPath_=directory;
        lineResult_=geometry;
        lineSeries_=std::move(data);
        refreshLineSample();
    } else {
        const auto fields=record["flow_fields"].toObject();
        if (caseFile(directory,fields["surfaces"].toObject()["slice"].toString()).isEmpty())return false;
        sampledSlice_->setCase(directory,fields,false,geometry["axis"].toInt(-1));
    }
    if (restoreInputs) {
        sampleRunPath_=directory;
        sampleStatus_=record;
        setProperty("openfoam_sample_path",directory);
        setProperty("openfoam_sample_state",QStringLiteral("completed"));
        if (lineMode) {
            lineSamples_->setValue(geometry["samples"].toInt(101));
            const auto start=geometry["start_m"].toArray(),end=geometry["end_m"].toArray();
            if (start.size()==3&&end.size()==3)
                for (int axis=0;axis<3;++axis) {
                    lineStart_[axis]->setValue(start.at(axis).toDouble());
                    lineEnd_[axis]->setValue(end.at(axis).toDouble());
                }
        } else {
            sliceAxis_->setCurrentIndex(sliceAxis_->findData(geometry["axis"].toInt()));
            sliceCoordinate_->setValue(geometry["coordinate_m"].toDouble());
        }
        if (!casePath_.isEmpty()&&casePath_==QFileInfo(record["source_case"].toString()).canonicalFilePath())
            for (int row=0;row<sliceTime_->rowCount();++row)
                if (sliceTime_->item(row,0)->data(Qt::UserRole).toString().toDouble()==geometry["time_s"].toDouble()) {
                    sliceTime_->selectRow(row);
                    break;
                }
    }
    if (restoreInputs) samplingType_->setCurrentIndex(lineMode?1:0);
    refreshActions();
    if (restoreInputs) {
        pages_->setCurrentWidget(sampling_);
        translate();
    }
    return true;
}

void OpenFoamDialog::refreshLineSample() {
    const int previous=sampledLineMetric_->currentData().toInt();
    QList<int> choices;
    for (int id=LinePressure;id<=LineWater;++id)
        if (!lineSeries_[id].isEmpty()) choices.append(id);
    sampledLineMetric_->setHeading(uiText("结果变量"));
    bool changed=sampledLineMetric_->rowCount()!=choices.size();
    for (int row=0;row<choices.size()&&!changed;++row)
        changed=sampledLineMetric_->item(row,0)->data(Qt::UserRole).toInt()!=choices[row] ||
                sampledLineMetric_->item(row,0)->text()!=uiText(metrics[choices[row]].caption);
    if (changed) {
        const QSignalBlocker block(sampledLineMetric_);
        sampledLineMetric_->clearChoices();
        for(int id:choices) sampledLineMetric_->addItem(uiText(metrics[id].caption),id);
        sampledLineMetric_->selectRow(qMax(0,sampledLineMetric_->findData(previous)));
        sampledLineMetric_->fitRows();
    }
    const bool ready=sampledLineMetric_->currentRow()>=0;
    sampledLineMetric_->setVisible(ready);
    sampledLineExport_->setVisible(ready);
    sampledLineSummary_->setVisible(ready);
    if (ready) sampledLineSummary_->setText(QString(uiText("%1 s · %2 / %3 个有效采样点"))
        .arg(tableNumber::display(lineResult_["time_s"].toDouble()))
        .arg(lineResult_["valid_samples"].toInt()).arg(lineResult_["samples"].toInt()));
    sampledLinePlot_->setVisible(ready);
    sampledLineEmpty_->setVisible(!ready);
    if (!ready) {
        sampledLinePlot_->setState({});
        return;
    }
    const int id=sampledLineMetric_->currentData().toInt();
    QJsonArray xy;
    for (const auto& p:lineSeries_[id].front().points)
        xy.append(QJsonArray{p.x(),std::isfinite(p.y())?QJsonValue(p.y()):QJsonValue()});
    const QJsonObject curve{{"source","line"},{"name",uiText(metrics[id].caption)},
        {"x_title",uiText("距离 (m)")},{"y_title",QString(uiText(metrics[id].caption))+" ("+metrics[id].unit+")"},
        {"points",xy}};
    auto state=std::make_shared<CalculationChartState>();
    auto chart=CalculationChartData::read("openfoam-line",{{"series",QJsonArray{curve}}});
    if (chart->curves.isEmpty())return;
    chart->curves.front().color=QColor("#147785");
    chart->curves.front().width=2;
    chart->curves.front().markers=true;
    state->data=std::move(chart);
    state->visible={true};
    sampledLinePlot_->setState(state);
}

void OpenFoamDialog::exportLineSample() {
    if (lineResultPath_.isEmpty())return;
    const auto path=studioSaveFile(this,uiText("导出测线 CSV"),"openfoam-line.csv","CSV (*.csv)");
    if (path.isEmpty())return;
    QFile input;
    QSaveFile output(path);
    if (openData(input,lineResultPath_,lineResult_["csv"].toString(),512*1024)) {
        const auto csv=input.readAll();
        if (!csv.isEmpty()&&output.open(QIODevice::WriteOnly)&&output.write(csv)==csv.size()&&output.commit())return;
    }
    feedback_->setMessage(uiText("导出失败。"),StudioMessageRole::Warning);
}

bool OpenFoamDialog::compareCase(const QString& directory) {
    if (casePath_.isEmpty() || QFileInfo(directory).canonicalFilePath()==casePath_) return false;
    const auto record=caseRecord(directory);
    if (record.isEmpty()) return false;
    auto data=loadSeries(directory,record);
    if (data[Force].isEmpty()) return false;
    reference_=std::move(data);
    referencePath_=QFileInfo(directory).canonicalFilePath();
    referenceConditions_=record["conditions"].toObject();
    refreshCurves();
    return true;
}

void OpenFoamDialog::showMesh() {
    meshView_->setCase(casePath_,status_["mesh_preview"].toObject(),false,-1,status_["state"]=="running");
}

OpenFoamDialog::SeriesGroup OpenFoamDialog::loadSeries(const QString& directory,const QJsonObject& result) {
    SeriesGroup data;
    const bool submerged = result["conditions"].toObject()["solver"] == "incompressibleFluid";
    QFile force;
    if (openData(force,directory,"results/forces.csv")) {
        force.readLine(4096);
        QVector<QPointF> total,pressure,viscous,moment;
        QVector<QPointF> transverse, yaw;
        while (!force.atEnd()) {
            const auto row=values(force.readLine(4096).trimmed().split(','));
            if (row.size()!=14 || (!total.isEmpty() && row[0]<=total.back().x())) continue;
            total.append({row[0],row[13]});
            pressure.append({row[0],-row[1]});
            viscous.append({row[0],-row[4]});
            moment.append({row[0],row[8]+row[11]});
            if (submerged) {
                transverse.append({row[0],row[2]+row[5]});
                yaw.append({row[0],row[9]+row[12]});
            }
        }
        if (!total.isEmpty()) {
            if (result["conditions"].toObject()["speed_m_per_s"].toDouble()>0)
                data[Coefficient].append({"纵向力系数",total});
            data[Force].append({"纵向力",std::move(total)});
            data[Components].append({"压力力",std::move(pressure)});
            data[Components].append({"黏性力",std::move(viscous)});
            data[Moment].append({"纵倾力矩",std::move(moment)});
            if (submerged) {
                data[TransverseForce].append({"侧向升力",std::move(transverse)});
                data[YawMoment].append({"偏航力矩",std::move(yaw)});
            }
        }
    }
    QFile propulsion;
    if (openData(propulsion,directory,result["propulsion"].toObject()["csv"].toString()) &&
        propulsion.readLine(4096).trimmed()=="time_s,thrust_N,hull_resistance_N,net_axial_force_N,reaction_torque_Nm,advance_ratio") {
        Series thrust{"桨盘推力",{}}, resistance{"船体阻力",{}}, net{"净纵向力",{}};
        while (!propulsion.atEnd()) {
            const auto row=values(propulsion.readLine(4096).trimmed().split(','));
            if (row.size()!=6 || row[0]<0 || (!thrust.points.isEmpty() && row[0]<=thrust.points.back().x())) continue;
            thrust.points.append({row[0],row[1]});
            resistance.points.append({row[0],row[2]});
            net.points.append({row[0],row[3]});
        }
        if (!thrust.points.isEmpty()) data[Propulsion] = {std::move(thrust), std::move(resistance), std::move(net)};
    }
    QFile coefficients;
    if (openData(coefficients,directory,result["propulsion"].toObject()["coefficients_csv"].toString()) &&
        coefficients.readLine(4096).trimmed()=="time_s,advance_ratio,corrected_advance_ratio,kt,kq,outside_curve") {
        Series thrust{"推力系数 KT",{}}, torque{"转矩系数 KQ",{}};
        Series advance{"进速比 J",{}}, corrected{"修正进速比",{}};
        while (!coefficients.atEnd()) {
            const auto row=values(coefficients.readLine(4096).trimmed().split(','));
            if (row.size()!=6 || row[0]<0 || (!advance.points.isEmpty() && row[0]<=advance.points.back().x())) continue;
            advance.points.append({row[0],row[1]});
            corrected.points.append({row[0],row[2]});
            thrust.points.append({row[0],row[3]});
            torque.points.append({row[0],row[4]});
        }
        if (!advance.points.isEmpty()) {
            data[PropellerCoefficients] = {std::move(thrust), std::move(torque)};
            data[PropellerAdvance] = {std::move(advance), std::move(corrected)};
        }
    }
    QFile motion;
    if (openData(motion,directory,result["motion"].toObject()["csv"].toString()) &&
        motion.readLine(4096).trimmed()=="time_s,heave_m,pitch_deg,heave_velocity_m_s") {
        Series heave{"升沉位移",{}}, pitch{"纵倾角",{}};
        while (!motion.atEnd()) {
            const auto row=values(motion.readLine(4096).trimmed().split(','));
            if (row.size()!=4 || row[0]<0 || (!heave.points.isEmpty() && row[0]<=heave.points.back().x())) continue;
            heave.points.append({row[0],row[1]});
            pitch.points.append({row[0],row[2]});
        }
        if (!heave.points.isEmpty()) {
            data[Heave].append(std::move(heave));
            data[Pitch].append(std::move(pitch));
        }
    }
    QFile water;
    if (openData(water,directory,"postProcessing/waterProbes/0/height.dat")) {
        auto& group=data[Water];
        const double z=result["conditions"].toObject()["waterline_z_m"].toDouble();
        while (!water.atEnd()) {
            const auto line=water.readLine(8192);
            if (line.startsWith('#')) continue;
            const auto row=values(line.simplified().split(' '));
            if (row.size()<3 || row.size()%2==0 || row.size()>65) continue;
            const auto count=(row.size()-1)/2;
            if (group.isEmpty()) {
                for (int i=0;i<count;++i) group.append(Series{QString::number(i+1),{}});
            }
            if (count!=group.size()) continue;
            for (int i=0;i<count;++i) group[i].points.append({row[0],z+row[2+i*2]});
        }
    }
    QFile sampledLine;
    const auto lineHeader=openData(sampledLine,directory,result["line"].toObject()["csv"].toString(),512*1024)
        ? sampledLine.readLine().trimmed() : QByteArray{};
    const QByteArray singlePhaseHeader="distance_m,x_m,y_m,z_m,pressure_pa,speed_m_s";
    if (lineHeader==singlePhaseHeader || lineHeader==singlePhaseHeader+",water_volume_fraction") {
        const int fieldCount=lineHeader==singlePhaseHeader ? 2 : 3;
        std::array<Series,3> line = {{{"压力", {}}, {"流速大小", {}}, {"水相体积分数", {}}}};
        int valid=0;
        double previous=-1;
        while (!sampledLine.atEnd() && line.front().points.size()<2001) {
            const auto row=sampledLine.readLine(4096).trimmed().split(',');
            if (row.size()!=4+fieldCount) break;
            const auto location=values(row.mid(0,4));
            if (location.size()!=4 || location.front()<=previous) break;
            previous=location.front();
            const auto fields=row.mid(4);
            const bool missing=std::all_of(fields.cbegin(),fields.cend(),[](const QByteArray& value) { return value.isEmpty(); });
            const auto measured=values(fields);
            if (!missing && measured.size()!=fieldCount) break;
            for (int i=0; i<fieldCount; ++i) {
                const auto value = missing ? std::numeric_limits<double>::quiet_NaN() : measured[i];
                line[i].points.append({previous, value});
            }
            if (!missing) ++valid;
        }
        const auto metadata=result["line"].toObject();
        if (sampledLine.atEnd() && valid>0 && valid==metadata["valid_samples"].toInt() &&
            line.front().points.size()==metadata["samples"].toInt()) {
            for (int i=0; i<fieldCount; ++i) data[LinePressure+i].append(std::move(line[i]));
        }
    }
    QFile profile;
    if (openData(profile,directory,result["line_profile"].toString(),256*1024)) {
        Series wake{"纵向来流速度",{}};
        while (!profile.atEnd()) {
            const auto line=profile.readLine(4096);
            if (line.startsWith('#')) continue;
            const auto row=values(line.simplified().split(' '));
            if (row.size()==4) wake.points.append({row[0],-row[1]});
        }
        if (!wake.points.isEmpty()) data[Profile].append(std::move(wake));
    }
    const auto conditions=result["conditions"].toObject();
    const bool singlePhase=conditions["solver"]=="incompressibleFluid";
    const auto pressureScale=singlePhase ? conditions["fluid_density_kg_m3"].toDouble(1) : 1;
    QFile pressureProbe;
    if (openData(pressureProbe,directory,"postProcessing/pressureProbes/0/p")) {
        while (!pressureProbe.atEnd()) {
            const auto line=pressureProbe.readLine(4096);
            if (line.startsWith('#')) continue;
            const auto row=values(line.simplified().split(' '));
            if (row.size()!=2) continue;
            if (data[Probe].isEmpty()) data[Probe].append(Series{"压力探针",{}});
            data[Probe].front().points.append({row[0],row[1]*pressureScale});
        }
    }
    QFile solver;
    if (openData(solver,directory,"logs/solve.log",256*1024*1024)) {
        const QRegularExpression co(R"(^(Interface )?Courant Number mean: \S+ max: (\S+))");
        const QRegularExpression tick(R"(^Time = ([^s]+)s)");
        const QRegularExpression residual(R"(Solving for p(?:_rgh)?, Initial residual = ([^,]+))");
        Series flowCo{"Courant 数",{}}, interfaceCo{"界面 Courant 数",{}}, pressureResidual{"压力残差",{}};
        double time=-1,flow=-1,interface=-1;
        bool readPressure=false;
        while (!solver.atEnd()) {
            const auto line=QString::fromLatin1(solver.readLine(4096)).trimmed();
            if (line.startsWith("Courant Number")||line.startsWith("Interface Courant Number")) {
                const auto match=co.match(line);
                if (!match.hasMatch()) continue;
                bool ok=false;
                const auto number=match.captured(2).toDouble(&ok);
                if (ok && std::isfinite(number)) (match.captured(1).isEmpty()?flow:interface)=number;
            } else if (line.startsWith("Time = ")) {
                const auto match=tick.match(line);
                if (!match.hasMatch()) continue;
                bool ok=false;
                time=match.captured(1).toDouble(&ok);
                if (!ok || !std::isfinite(time)) { time=-1; continue; }
                if (flow>=0) flowCo.points.append({time,flow});
                if (interface>=0) interfaceCo.points.append({time,interface});
                flow=interface=-1;
                readPressure=false;
            } else if (!readPressure && time>=0) {
                const auto match=residual.match(line);
                if (!match.hasMatch()) continue;
                bool ok=false;
                const auto number=match.captured(1).toDouble(&ok);
                if (ok && std::isfinite(number)) pressureResidual.points.append({time,number});
                readPressure=true;
            }
        }
        if (!flowCo.points.isEmpty()) data[Courant].append(std::move(flowCo));
        if (!interfaceCo.points.isEmpty()) data[Courant].append(std::move(interfaceCo));
        if (!pressureResidual.points.isEmpty()) data[Residual].append(std::move(pressureResidual));
    }
    return data;
}

void OpenFoamDialog::resetCurveWindow() {
    const QSignalBlocker start(windowStart_), end(windowEnd_);
    const bool propulsion = !series_[Propulsion].isEmpty();
    const double first = propulsion ? series_[Propulsion].front().points.front().x() : 0;
    const double last = series_[Force].isEmpty() ? 0 : series_[Force].front().points.back().x();
    const bool needsMoreDigits = propulsion && (QString::number(first,'f',4).toDouble() != first ||
                                               QString::number(last,'f',4).toDouble() != last);
    windowStart_->setDecimals(needsMoreDigits ? 9 : 4);
    windowEnd_->setDecimals(needsMoreDigits ? 9 : 4);
    windowStart_->setValue(first);
    windowEnd_->setValue(last);
}

void OpenFoamDialog::readCurve() {
    series_=loadSeries(casePath_,status_);
    resetCurveWindow();
    refreshCurves();
}

void OpenFoamDialog::refreshCurves() {
    const auto old=metric_->currentData().toInt();
    metric_->setHeading(uiText("结果变量"));
    QList<int> choices;
    for (int i=0;i<int(std::size(metrics));++i) {
        if (!series_[i].isEmpty()) choices.append(i);
    }
    bool replace=metric_->rowCount()!=choices.size();
    for (int row=0;row<choices.size() && !replace;++row) {
        const auto* item=metric_->item(row,0);
        replace=item->data(Qt::UserRole).toInt()!=choices[row] ||
            item->text()!=uiText(metrics[choices[row]].caption);
    }
    if (replace) {
        const QSignalBlocker block(metric_);
        metric_->clearChoices();
        for (const int choice:choices) metric_->addItem(uiText(metrics[choice].caption),choice);
        metric_->selectRow(qMax(0,metric_->findData(old)));
        metric_->fitRows(6);
        if (metric_->currentItem()) metric_->scrollToItem(metric_->currentItem());
    }
    const int id=metric_->currentData().toInt();
    const bool saved=!series_[id].isEmpty();
    const auto coefficient=id==Coefficient;
    const auto hasValues=saved && (!coefficient || referenceArea_->value()>0);
    const auto useWindow=hasValues && isLoadMetric(id);
    referenceArea_->setVisible(saved && coefficient);
    referenceAreaLabel_->setVisible(saved && coefficient);
    plot_->setVisible(hasValues);
    curveEmpty_->setVisible(!hasValues);
    curveEmpty_->setText(uiText(saved?"输入参考面积以计算纵向力系数。":"计算完成后显示纵向力曲线。"));
    statistics_->setVisible(useWindow);
    windowStart_->setEnabled(useWindow);
    windowEnd_->setEnabled(useWindow);
    saveCurve_->setEnabled(hasValues);
    saveCurve_->setToolTip(uiText("导出当前曲线 CSV"));
    compare_->setEnabled(!series_[Force].isEmpty());
    compare_->setToolTip(referencePath_);
    if (!hasValues) return;
    const auto unit=QString::fromUtf8(metrics[id].unit);
    const auto withUnit=[&](const char* text) {
        return unit=="—"?QString(uiText(text)):QString(uiText(text))+" ("+unit+")";
    };
    statistics_->setHorizontalHeaderLabels({uiText("算例"),uiText("曲线"),withUnit("均值"),withUnit("均方根波动")});
    statistics_->setRowCount(0);
    QJsonArray curves;
    const auto write=[&](const QVector<Series>& group,const QString& folder,const char* label,
                         const QJsonObject& conditions) {
        const auto scale=coefficient?coefficientScale(conditions,referenceArea_->value()):1.;
        if (scale<=0) return;
        for (const auto& series:group) {
            const auto title=id==Water?QString(uiText("探针 %1")).arg(series.name):uiText(series.name);
            const auto runName=QString(uiText(label));
            const auto points=useWindow?pointsInWindow(series.points,windowStart_->value(),windowEnd_->value()):series.points;
            QJsonArray xy;
            const auto stride=qMax<qsizetype>(1,(points.size()+11999)/12000);
            for (qsizetype i=0;i<points.size();i+=stride) {
                const auto p=points[i];
                xy.append(QJsonArray{p.x(), std::isfinite(p.y()) ? QJsonValue(p.y()*scale) : QJsonValue()});
            }
            if (!points.isEmpty() && (points.size()-1)%stride)
                xy.append(QJsonArray{points.back().x(),points.back().y()*scale});
            const auto legend=folder.isEmpty()?title:group.size()==1?runName:runName+" · "+title;
            curves.append(QJsonObject{{"source",QString::number(curves.size())},{"name",legend},
                {"x_title",uiText(id==Profile ? "距离 (m)" : "时间 (s)")},
                {"y_title",QString(uiText(id==Water?"水位":metrics[id].caption))+" ("+unit+")"},{"points",xy}});
            if (useWindow) {
                const auto result=statistics(series.points,windowStart_->value(),windowEnd_->value());
                const auto row=statistics_->rowCount();
                statistics_->insertRow(row);
                auto* name=new QTableWidgetItem(runName);
                name->setToolTip(folder.isEmpty()?casePath_:folder);
                statistics_->setItem(row,0,name);
                statistics_->setItem(row,1,new QTableWidgetItem(title));
                statistics_->setItem(row,2,new QTableWidgetItem(result?tableNumber::display(result->mean*scale):"—"));
                statistics_->setItem(row,3,new QTableWidgetItem(result?tableNumber::display(result->rms*scale):"—"));
            }
        }
    };
    write(series_[id],referencePath_.isEmpty()?QString{}:casePath_,"当前算例",status_["conditions"].toObject());
    const auto primaryCount=curves.size();
    // Pressure and water probe positions can differ between case geometries.
    if (isLoadMetric(id) || id==Courant || id==Residual)
        write(reference_[id],referencePath_,"对照算例",referenceConditions_);
    int statisticsHeight = 92;
    if (id == Propulsion) {
        const auto* headerView = statistics_->horizontalHeader();
        const int header = qMax(headerView->sizeHint().height(), headerView->height());
        const int scrollBar = statistics_->horizontalScrollBar()->sizeHint().height();
        int rows = 0;
        for (int row=0; row<3 && row<statistics_->rowCount(); ++row) rows += statistics_->rowHeight(row);
        statisticsHeight = qMax(statisticsHeight, header + rows + scrollBar + 2 * statistics_->frameWidth());
    }
    statistics_->setFixedHeight(statisticsHeight);
    auto state=std::make_shared<CalculationChartState>();
    auto chart=CalculationChartData::read("openfoam",{{"series",curves}});
    const std::array colors{QColor("#147785"),QColor("#a5502c"),QColor("#65449e"),QColor("#32734b")};
    for (qsizetype index=0;index<chart->curves.size();++index) {
        auto& curve=chart->curves[index];
        curve.color=colors[index%colors.size()];
        curve.width=2;
        if (index>=primaryCount) curve.style=Qt::DashLine;
    }
    state->data=std::move(chart);
    state->visible=QVector<bool>(curves.size(),true);
    plot_->setState(state);
}

void OpenFoamDialog::exportCurve() {
    if (metric_->currentRow()<0) return;
    const auto id=metric_->currentData().toInt();
    const auto path=studioSaveFile(this,uiText("导出当前曲线 CSV"),"openfoam-curves.csv","CSV (*.csv)");
    if (path.isEmpty()) return;
    QSaveFile output(path);
    bool written=output.open(QIODevice::WriteOnly);
    const auto line=[&](const QByteArray& bytes) { if (written) written=output.write(bytes)==bytes.size(); };
    line(id==Profile?"case,series,distance_m,value,unit\n":"case,series,time_s,value,unit\n");
    const auto write=[&](const QVector<Series>& group,const QString& label,const QJsonObject& conditions) {
        const auto scale=id==Coefficient?coefficientScale(conditions,referenceArea_->value()):1.;
        if (scale<=0) return;
        for (const auto& series:group) {
            const auto prefix=csvText(label)+','+csvText(series.name)+',';
            const auto suffix=','+csvText(QString::fromUtf8(metrics[id].unit))+'\n';
            for (const auto& point:series.points)
                line(prefix+QByteArray::number(point.x(),'g',17)+','+QByteArray::number(point.y()*scale,'g',17)+suffix);
        }
    };
    write(series_[id],QFileInfo(casePath_).fileName(),status_["conditions"].toObject());
    if (isLoadMetric(id) || id==Courant || id==Residual)
        write(reference_[id],QFileInfo(referencePath_).fileName(),referenceConditions_);
    if (!written || !output.commit())
        feedback_->setMessage(uiText("导出失败。"),StudioMessageRole::Warning);
}
