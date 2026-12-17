// SPDX-License-Identifier: GPL-2.0-or-later
#include "workshop_page.h"
#include "spreadsheet_transfer.h"
#include "studio_sliding_choice.h"
#include "studio_table.h"
#include "studio_ui.h"
#include "ui_language.h"

#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLineEdit>
#include <QLockFile>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <array>

namespace {
struct Stage { const char* id; const char* title; const char* hint; };
constexpr std::array<Stage,11> stages{{
    {"release","几何签发","核对签发船模、型线、工装基准和交接文件。"},
    {"prepare","备模","记录模面、修边基准、脱模剂和试脱模检查。"},
    {"materials","来料与称重","记录纤维和树脂批号、有效期、面密度和配料质量。"},
    {"coupon","小样铺层","记录试片干湿重量、厚度、铺放缺陷和固化结果。"},
    {"layup","铺层","记录铺层版次、层数、各层范围、接缝和铺放缺陷。"},
    {"cure","固化","记录树脂体系、配料、温湿度、起止时间及固化检查。"},
    {"trim","修边","记录舷口修边基准、修边尺寸和边缘缺陷。"},
    {"assembly","装配","检查舷缘、座板、横撑和连接位置。检查模具背架时，按详图接点号填写实测偏差、处理和复检结果。"},
    {"weigh","完工称重","记录空艇质量、重心、关键外形尺寸和偏差。"},
    {"water","水上试验","记录装载、吃水、纵倾、干舷及试验观察。"},
    {"handoff","资料签收","记录实际使用的图档版次、偏差单、返工和签收。"}
}};
constexpr std::array<const char*,4> outcomes{"待检","待复核","通过","返工"};
constexpr qsizetype maxFileBytes=1024*1024;
constexpr int maxLongText=12000;

bool validText(const QJsonValue& value,int maximum) {
    return value.isString() && value.toString().size()<=maximum;
}

QJsonObject parseRecord(const QByteArray& bytes) {
    QJsonParseError error;
    const auto doc=QJsonDocument::fromJson(bytes,&error);
    if(error.error!=QJsonParseError::NoError || !doc.isObject())return {};
    const auto r=doc.object();
    if(r["format"]!="FreeShip26WorkshopRecord" || r["version"]!=1 || !r["stages"].isObject() ||
       !validText(r["model"],4096) || !validText(r["model_path"],10000) ||
       !validText(r["drawing_revision"],100) || !validText(r["build_number"],100))return {};
    const auto data=r["stages"].toObject();
    if(data.size()!=qsizetype(stages.size()))return {};
    for(const auto& stage:stages){
        const auto entry=data[stage.id].toObject();
        const int outcome=entry["outcome"].toInt(-1);
        if(outcome<0 || outcome>=int(outcomes.size()) || !validText(entry["actual"],maxLongText) ||
           !validText(entry["followup"],maxLongText) || !validText(entry["evidence"],500) ||
           !validText(entry["date"],32) || !validText(entry["recorder"],100))return {};
    }
    return r;
}

QString jsonPath(QString path) {
    if(!path.endsWith(".json",Qt::CaseInsensitive))path+=".fs26-workshop.json";
    return path;
}
}

WorkshopPage::WorkshopPage(StudioMessage* message,QWidget* parent) : QWidget(parent),message_(message) {
    setObjectName("StudioWorkshopPage");
    auto* layout=new QVBoxLayout(this);
    identity_=new QLabel(this);
    identity_->setTextFormat(Qt::PlainText);
    identity_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    identity_->setWordWrap(true);
    layout->addWidget(identity_);
    auto* columns=new QHBoxLayout;
    layout->addLayout(columns,1);
    stages_=new QTableWidget(int(stages.size()),2,this);
    stages_->setObjectName("WorkshopStages");
    stages_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    stages_->setSelectionMode(QAbstractItemView::SingleSelection);
    stages_->setSelectionBehavior(QAbstractItemView::SelectRows);
    stages_->verticalHeader()->hide();
    configureStudioResultTable(stages_);
    columns->addWidget(stages_,1);

    fields_=new QWidget(this);
    auto* panel=new QVBoxLayout(fields_);
    panel->setContentsMargins(0,0,0,0);
    auto* keys=new QFormLayout;
    panel->addLayout(keys);
    auto line=[&](QFormLayout* form,const char* id,const char* label,int maximum){
        auto* edit=new QLineEdit(fields_);
        edit->setObjectName(id);
        edit->setMaxLength(maximum);
        auto* caption=new QLabel(fields_);
        bindUiText(caption,"text",label);
        caption->setBuddy(edit);
        form->addRow(caption,edit);
        connect(edit,&QLineEdit::textChanged,this,[this]{recordInput();});
        return edit;
    };
    buildNumber_=line(keys,"WorkshopBuildNumber","制造编号",100);
    drawingRevision_=line(keys,"WorkshopDrawingRevision","图档版次",100);
    stageHint_=new QLabel(fields_);
    stageHint_->setWordWrap(true);
    stageHint_->setMinimumHeight(stageHint_->fontMetrics().lineSpacing()*2+4);
    panel->addWidget(stageHint_);
    auto* form=new QFormLayout;
    panel->addLayout(form);
    evidence_=line(form,"WorkshopEvidence","批号或证据编号",500);
    date_=line(form,"WorkshopDate","记录日期",32);
    date_->setPlaceholderText(QStringLiteral("YYYY-MM-DD"));
    recorder_=line(form,"WorkshopRecorder","记录人",100);
    outcome_=new StudioOptionButtons(fields_);
    outcome_->setObjectName("WorkshopOutcome");
    auto* outcomeLabel=new QLabel(fields_);
    bindUiText(outcomeLabel,"text","质检结果");
    form->addRow(outcomeLabel,outcome_);
    const auto text=[&](const char* id,const char* label){
        auto* box=new QPlainTextEdit(fields_);
        box->setObjectName(id);
        box->setMinimumHeight(48);
        applyStudioScrollbars(box);
        auto* caption=new QLabel(fields_);
        bindUiText(caption,"text",label);
        caption->setBuddy(box);
        panel->addWidget(caption);
        panel->addWidget(box,1);
        connect(box,&QPlainTextEdit::textChanged,this,[this]{recordInput();});
        return box;
    };
    observations_=text("WorkshopActual","实际数据与观察");
    followup_=text("WorkshopFollowup","返工与复检记录");
    columns->addWidget(fields_,3);

    auto* actions=new QHBoxLayout;
    layout->addLayout(actions);
    const auto button=[&](const char* id,const char* caption){
        auto* action=new QPushButton(this);
        action->setObjectName(id);
        if(caption)bindUiText(action,"text",caption);
        return action;
    };
    new_=button("WorkshopNew","新建记录…");
    open_=button("WorkshopOpen","打开记录…");
    retry_=button("WorkshopSave","保存记录");
    copy_=button("WorkshopCopy","另存记录…");
    export_=button("WorkshopExport",nullptr);
    actions->addWidget(new_);
    actions->addWidget(open_);
    actions->addStretch();
    actions->addWidget(retry_);
    actions->addWidget(copy_);
    actions->addWidget(export_);

    autosave_=new QTimer(this);
    autosave_->setSingleShot(true);
    autosave_->setInterval(500);
    connect(autosave_,&QTimer::timeout,this,[this]{flush();});
    connect(stages_,&QTableWidget::currentCellChanged,this,[this]{showStage();});
    connect(outcome_,&QComboBox::currentIndexChanged,this,[this]{recordInput();});
    connect(new_,&QPushButton::clicked,this,&WorkshopPage::startRecord);
    connect(open_,&QPushButton::clicked,this,&WorkshopPage::openRecord);
    connect(retry_,&QPushButton::clicked,this,[this]{flush();});
    connect(copy_,&QPushButton::clicked,this,&WorkshopPage::saveCopy);
    connect(export_,&QPushButton::clicked,this,&WorkshopPage::exportWorkbook);
    stages_->setCurrentCell(0,0);
    refreshLanguage();
    showRecord();
}

void WorkshopPage::setModelSource(const QString& name,const QString& path) {
    modelName_=name;
    modelPath_=path;
    updateActions();
}

void WorkshopPage::setActive(bool active) {
    active_=active;
    if(!active_)return;
    if(saveBlocked_)feedback(uiText("记录尚未保存，请重试或另存。"),true);
    else if(record_.isEmpty())feedback(uiText("为本次制造新建或打开一份记录。"));
    else feedback(QString(uiText("记录文件  %1")).arg(QFileInfo(recordPath_).fileName()));
}

void WorkshopPage::refreshLanguage() {
    QScopedValueRollback<bool> loading(loading_,true);
    const int selected=outcome_->currentIndex();
    outcome_->clear();
    for(const auto caption:outcomes)outcome_->addItem(uiText(caption));
    outcome_->setCurrentIndex(qMax(0,selected));
    stages_->setHorizontalHeaderLabels({uiText("工序"),uiText("质检结果")});
    setStudioFormatButton(export_,"xlsx",uiText("导出工序与质检记录"));
    showRecord();
}

void WorkshopPage::showRecord() {
    QScopedValueRollback<bool> loading(loading_,true);
    const auto path=record_["model_path"].toString();
    identity_->setText(record_.isEmpty()?QString():QString(uiText("记录  %1 · 船模  %2"))
        .arg(QFileInfo(recordPath_).fileName(),path.isEmpty()?record_["model"].toString():QFileInfo(path).fileName()));
    identity_->setToolTip(path);
    buildNumber_->setText(record_["build_number"].toString());
    drawingRevision_->setText(record_["drawing_revision"].toString());
    const auto data=record_["stages"].toObject();
    for(int row=0;row<int(stages.size());++row){
        stages_->setItem(row,0,new QTableWidgetItem(uiText(stages[row].title)));
        const int result=data[stages[row].id].toObject()["outcome"].toInt();
        stages_->setItem(row,1,new QTableWidgetItem(uiText(outcomes[result])));
    }
    showStage();
    updateActions();
}

void WorkshopPage::showStage() {
    const int row=stages_->currentRow();
    if(row<0 || row>=int(stages.size()))return;
    const auto& stage=stages[row];
    const auto entry=record_["stages"].toObject()[stage.id].toObject();
    QScopedValueRollback<bool> loading(loading_,true);
    stageHint_->setText(uiText(stage.hint));
    evidence_->setText(entry["evidence"].toString());
    date_->setText(entry["date"].toString());
    recorder_->setText(entry["recorder"].toString());
    outcome_->setCurrentIndex(entry["outcome"].toInt());
    observations_->setPlainText(entry["actual"].toString());
    followup_->setPlainText(entry["followup"].toString());
}

void WorkshopPage::recordInput() {
    const int row=stages_->currentRow();
    if(loading_ || record_.isEmpty() || row<0 || row>=int(stages.size()))return;
    auto data=record_["stages"].toObject();
    data[stages[row].id]=QJsonObject{{"actual",observations_->toPlainText()},
        {"followup",followup_->toPlainText()},{"evidence",evidence_->text()},{"date",date_->text()},
        {"recorder",recorder_->text()},{"outcome",outcome_->currentIndex()}};
    record_["stages"]=data;
    record_["build_number"]=buildNumber_->text();
    record_["drawing_revision"]=drawingRevision_->text();
    stages_->item(row,1)->setText(uiText(outcomes[outcome_->currentIndex()]));
    dirty_=true;
    if(!saveBlocked_)autosave_->start();
    updateActions();
}

void WorkshopPage::updateActions() {
    const bool ready=!record_.isEmpty();
    new_->setEnabled(!modelName_.isEmpty());
    fields_->setEnabled(ready);
    stages_->setEnabled(ready);
    retry_->setEnabled(dirty_);
    copy_->setEnabled(ready);
    export_->setEnabled(ready&&!dirty_);
}

void WorkshopPage::feedback(const QString& text,bool warning) {
    if(active_)message_->setMessage(text,warning?StudioMessageRole::Warning:StudioMessageRole::Explanation);
}

bool WorkshopPage::writeRecord(const QString& path,const QJsonObject& record,const QByteArray* expected) {
    const auto bytes=QJsonDocument(record).toJson(QJsonDocument::Indented);
    if(bytes.size()>maxFileBytes || parseRecord(bytes).isEmpty()){
        feedback(uiText("记录过长，请缩短实际数据或返工说明。"),true);
        return false;
    }
    QLockFile lock(path+".lock");
    if(!lock.tryLock()){
        feedback(uiText("记录文件正被占用，请重试或另存。"),true);
        return false;
    }
    if(expected){
        QFile current(path);
        if(!current.open(QIODevice::ReadOnly) || current.read(maxFileBytes+1)!=*expected){
            feedback(uiText("记录文件已在外部变更，请另存当前记录。"),true);
            return false;
        }
    }
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit()){
        feedback(uiText("无法写入记录文件，请检查保存位置。"),true);
        return false;
    }
    recordPath_=path;
    savedBytes_=bytes;
    dirty_=saveBlocked_=false;
    updateActions();
    feedback(uiText("工序与质检记录已保存。"));
    return true;
}

bool WorkshopPage::flush() {
    if(!dirty_)return true;
    autosave_->stop();
    saveBlocked_=!writeRecord(recordPath_,record_,&savedBytes_);
    return !saveBlocked_;
}

void WorkshopPage::startRecord() {
    if(!flush())return;
    const QString name=modelName_,source=modelPath_;
    const QPointer<WorkshopPage> live(this);
    const auto path=studioSaveFile(this,uiText("新建工序与质检记录"),
        QFileInfo(name).completeBaseName()+".fs26-workshop.json",uiText("工序记录 (*.json)"));
    if(!live || path.isEmpty() || !flush())return;
    QJsonObject records;
    for(const auto& stage:stages)records[stage.id]=QJsonObject{{"actual",""},{"followup",""},{"evidence",""},
                                                            {"date",""},{"recorder",""},{"outcome",0}};
    QJsonObject initial{{"format","FreeShip26WorkshopRecord"},{"version",1},{"model",name},{"model_path",source},
                        {"drawing_revision",""},{"build_number",""},{"stages",records}};
    const auto target=jsonPath(path);
    if(target!=path && QFileInfo::exists(target)){
        feedback(uiText("添加扩展名后文件已存在，请使用其他文件名。"),true);
        return;
    }
    if(!writeRecord(target,initial,nullptr))return;
    record_=std::move(initial);
    stages_->setCurrentCell(0,0);
    showRecord();
}

void WorkshopPage::openRecord() {
    if(!flush())return;
    const QPointer<WorkshopPage> live(this);
    const auto path=studioOpenFile(this,uiText("打开工序与质检记录"),recordPath_,uiText("工序记录 (*.json)"));
    if(!live || path.isEmpty() || !flush())return;
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly) || file.size()>maxFileBytes){
        feedback(uiText("无法读取工序记录文件。"),true);
        return;
    }
    const auto bytes=file.read(maxFileBytes+1);
    if(bytes.size()>maxFileBytes){
        feedback(uiText("无法读取工序记录文件。"),true);
        return;
    }
    auto data=parseRecord(bytes);
    if(data.isEmpty()){
        feedback(uiText("无法识别此工序记录的格式。"),true);
        return;
    }
    recordPath_=path;
    savedBytes_=bytes;
    record_=std::move(data);
    dirty_=saveBlocked_=false;
    stages_->setCurrentCell(0,0);
    showRecord();
    feedback(uiText("工序与质检记录已打开。"));
}

void WorkshopPage::saveCopy() {
    const QPointer<WorkshopPage> live(this);
    const auto path=studioSaveFile(this,uiText("另存工序与质检记录"),
        QFileInfo(recordPath_).completeBaseName()+"-copy.json",uiText("工序记录 (*.json)"));
    if(!live || path.isEmpty())return;
    const auto target=jsonPath(path);
    if(target!=path && QFileInfo::exists(target)){
        feedback(uiText("添加扩展名后文件已存在，请使用其他文件名。"),true);
        return;
    }
    const bool same=QFileInfo(target).absoluteFilePath()==QFileInfo(recordPath_).absoluteFilePath();
    if(writeRecord(target,record_,same?&savedBytes_:nullptr))showRecord();
}

void WorkshopPage::exportWorkbook() {
    if(!flush() || record_.isEmpty())return;
    const auto source=record_;
    const QPointer<WorkshopPage> live(this);
    auto path=studioSaveFile(this,uiText("导出工序与质检记录"),
        QFileInfo(recordPath_).completeBaseName()+".xlsx",uiText("Excel 工作簿 (*.xlsx)"));
    if(!live || path.isEmpty() || source!=record_)return;
    if(!path.endsWith(".xlsx",Qt::CaseInsensitive))path+=".xlsx";
    spreadsheet::Rows rows{{uiText("工序"),uiText("需记录的证据"),uiText("实际数据与观察"),uiText("批号或证据编号"),
                           uiText("记录日期"),uiText("记录人"),uiText("质检结果"),uiText("返工与复检记录")}};
    const auto data=source["stages"].toObject();
    for(const auto& stage:stages){
        const auto item=data[stage.id].toObject();
        rows.append({uiText(stage.title),uiText(stage.hint),item["actual"].toString(),item["evidence"].toString(),
            item["date"].toString(),item["recorder"].toString(),uiText(outcomes[item["outcome"].toInt()]),item["followup"].toString()});
    }
    const spreadsheet::Rows basis{{uiText("参数"),uiText("数值")},{uiText("船模"),source["model"].toString()},
        {uiText("船模文件"),source["model_path"].toString()},{uiText("图档版次"),source["drawing_revision"].toString()},
        {uiText("制造编号"),source["build_number"].toString()},{uiText("记录文件"),QFileInfo(recordPath_).fileName()}};
    const auto error=spreadsheet::writeWorkbook(path,{{uiText("工序与质检"),rows},{uiText("记录依据"),basis}});
    feedback(error.isEmpty()?QString(uiText("工序与质检记录已导出。")):error,!error.isEmpty());
}
