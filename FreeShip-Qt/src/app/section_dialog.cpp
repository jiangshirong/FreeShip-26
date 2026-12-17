#include "studio_question.h"
#include "app/ui_language.h"
#include "section_dialog.h"
#include "studio_ui.h"
#include "data_motion.h"
#include "numeric_table_item.h"
#include <QAction>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QHBoxLayout>
#include <QScreen>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {
using Rows=QVector<fs::Section>;
Rows definitions(const fs::ModelSnapshot* model){
    Rows out;if(model){out.reserve(model->sections.size());for(const auto& s:model->sections){
        fs::Section row;row.kind=s.kind;row.index=s.index;row.distance=s.distance;row.plane=s.plane;row.showCurvature=s.showCurvature;out.append(row);
    }}return out;
}
bool sameRow(const fs::Section& a,const fs::Section& b){return a.kind==b.kind&&a.plane==b.plane&&a.distance==b.distance&&a.showCurvature==b.showCurvature;}
bool sameRows(const Rows& a,const Rows& b){return a.size()==b.size()&&std::equal(a.cbegin(),a.cend(),b.cbegin(),sameRow);}
class SectionHeader final:public QHeaderView {
public:
    SectionHeader(QTableWidget* parent,const QList<QAction*>& actions):QHeaderView(Qt::Horizontal,parent){
        setDefaultAlignment(Qt::AlignLeft|Qt::AlignVCenter);setMinimumHeight(44);
        for(auto* action:actions){auto* button=new QToolButton(viewport());button->setDefaultAction(action);
            button->setAutoRaise(true);button->setIconSize({20,20});buttons_.append(button);}
        connect(this,&QHeaderView::sectionResized,this,[this]{positionButtons();});
        connect(this,&QHeaderView::geometriesChanged,this,[this]{positionButtons();});
    }
protected:
    void resizeEvent(QResizeEvent* event)override{QHeaderView::resizeEvent(event);positionButtons();}
private:
    void positionButtons(){
        int x=sectionViewportPosition(0)+sectionSize(0)-int(buttons_.size())*30-4;
        for(auto* button:buttons_){button->setGeometry(x,(height()-28)/2,28,28);x+=30;}
    }
    QList<QToolButton*> buttons_;
};
}

SectionDialog::SectionDialog(QWidget* parent):QDialog(parent) {
    setWindowTitle(uiText("剖面线"));setStudioWindowIcon(this,"Sections");setWindowModality(Qt::NonModal);resize(760,680);setMinimumSize(620,480);
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(10,10,10,10);
    auto action=[&](const QString& name,const QString& icon,const QString& operation){
        auto* a=new QAction(studioIcon(icon),name,this);a->setProperty("section_operation",operation);return a;
    };
    addOne_=action(uiText("新增剖面线"),"AddOne","add");addRange_=action(uiText("批量新增"),"AddRange","add_range");
    clear_=action(uiText("清空当前类别"),"DeleteMany","clear");
    connect(addOne_,&QAction::triggered,this,[this]{add(false);});connect(addRange_,&QAction::triggered,this,[this]{add(true);});
    connect(clear_,&QAction::triggered,this,&SectionDialog::clearCurrent);
    tabs_=new QTabWidget;for(const auto* name:{uiText("横剖线"),uiText("纵剖线"),uiText("水线"),uiText("斜剖线")})tabs_->addTab(new QWidget,QString::fromUtf8(name));
    tabs_->setObjectName("SectionKinds");
    tabs_->addTab(new QWidget,uiText("施工肋位"));
    auto* stationActions=new QWidget;
    auto* actionRow=new QHBoxLayout(stationActions);
    actionRow->setContentsMargins(0,0,0,0);
    actionRow->setSpacing(6);
    comparison_=new QPushButton(studioIcon("Sections"),uiText("横剖线对照…"));
    comparison_->setProperty("section_operation","compare");
    templates_=new QPushButton(studioIcon("Print"),uiText("导出横剖面图…"));
    templates_->setProperty("section_operation","templates");
    actionRow->addWidget(comparison_);
    actionRow->addWidget(templates_);
    tabs_->setCornerWidget(stationActions,Qt::TopRightCorner);
    connect(templates_,&QPushButton::clicked,this,[this]{if(onTemplates)onTemplates(selectedIndices());});
    connect(comparison_,&QPushButton::clicked,this,[this]{
        const auto ids=selectedIndices();
        if(onComparison)onComparison(ids.isEmpty()?-1:*std::min_element(ids.cbegin(),ids.cend()));
    });
    // A fixed pixel cap clips the tab labels when the dialog font grows.
    tabs_->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);layout->addWidget(tabs_);
    table_=new QTableWidget(0,3);table_->setObjectName("SectionDefinitions");
    table_->setHorizontalHeader(new SectionHeader(table_,{addOne_,addRange_,clear_}));
    refreshHeaders();
    bindUiRefresh(table_,[this]{
        const QSignalBlocker guard(table_);
        refreshHeaders();
        for(int row=0;row<table_->rowCount();++row)if(auto* item=table_->item(row,2))
            item->setToolTip(uiText("显示这条剖面线的曲率梳"));
    });
    applyStudioScrollbars(table_);
    table_->verticalHeader()->hide();table_->setSelectionBehavior(QAbstractItemView::SelectRows);table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setMinimumSectionSize(55);
    table_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed);table_->setColumnWidth(0,180);
    table_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents);layout->addWidget(table_,1);
    error_=new StudioMessage(StudioMessageRole::Warning);error_->setObjectName("SectionWarning");layout->addWidget(error_);
    auto* frames=new QWidget(this);
    frames->setObjectName("ConstructionFramePage");
    layout->insertWidget(layout->indexOf(error_),frames,1);
    frames->hide();
    connect(tabs_,&QTabWidget::currentChanged,this,[this,frames]{
        const bool framing=kind()==0;
        table_->setVisible(!framing);
        frames->setVisible(framing);
        showError({});
        refill();
    });
    connect(table_,&QTableWidget::itemSelectionChanged,this,&SectionDialog::selectionChanged);
    connect(table_,&QTableWidget::cellChanged,this,[this](int row,int column){
        if(filling_||!enabled_||!model_||!onEdit)return;
        if(column==2){submit("update",kind(),{{"index",table_->item(row,0)->data(Qt::UserRole).toInt()},{"show_curvature",table_->item(row,2)->checkState()==Qt::Checked}});return;}
        if(column!=1)return;
        bool ok=false;const auto distance=unit_.model(table_->item(row,1)->data(Qt::EditRole).toString().toDouble(&ok));
        if(!ok||!std::isfinite(distance)||std::abs(distance)>1e9){refill();showError(uiText("请输入有效距离。"));return;}
        auto index=table_->item(row,0)->data(Qt::UserRole).toInt();
        for(const auto& s:draft_)if(s.kind==kind()&&s.index==index&&float(distance)==float(s.distance)){refill();return;}
        submit("update",kind(),{{"index",index},{"distance",distance}});
    });
    updateActions();
}
int SectionDialog::kind()const{return tabs_->currentIndex()==4?0:tabs_->currentIndex()+1;}
QSet<int> SectionDialog::selectedIndices()const{
    if(!kind())return {};
    QSet<int> ids;for(auto index:table_->selectionModel()->selectedRows())ids.insert(table_->item(index.row(),0)->data(Qt::UserRole).toInt());return ids;
}
void SectionDialog::setSnapshot(std::shared_ptr<const fs::ModelSnapshot> model,int historyStates){
    if(model==model_)return; // reopening a busy window is not an acknowledgement
    auto rows=definitions(model.get());
    const bool valid=!expected_.isEmpty()&&model&&model_&&model->documentId==model_->documentId&&
        model->revision==model_->revision+1&&sameRows(rows,expected_.front());
    model_=std::move(model);
    if(valid)expected_.removeFirst();
    else {
        if(!expected_.isEmpty()&&onPredictionMismatch)onPredictionMismatch();
        expected_.clear();before_.clear();after_.clear();
    }
    pending_=expected_.size();setProperty("section_pending_count",pending_);
    if(!pending_){
        // A new edit forks document history. Confirmed local redo entries then
        // account for the retained states ahead of the document cursor.
        if(historyStates>0){
            const auto available=qMax<qsizetype>(0,historyStates-1-after_.size());
            if(before_.size()>available)before_.remove(0,before_.size()-available);
        }
        draft_=std::move(rows);refill();
    }
}
void SectionDialog::discardPending(){expected_.clear();before_.clear();after_.clear();pending_=0;setProperty("section_pending_count",0);draft_=definitions(model_.get());refill();}
void SectionDialog::previewHistory(bool redo){
    auto& from=redo?after_:before_;auto& to=redo?before_:after_;
    if(!enabled_||from.isEmpty()||!onPreviewHistory||!onPreviewHistory(redo))return;
    to.append(draft_);draft_=from.takeLast();expected_.append(draft_);pending_=expected_.size();
    setProperty("section_pending_count",pending_);refill();
}
void SectionDialog::submit(const QString& operation,int sectionKind,QJsonObject fields){
    if(!enabled_||!model_||!onEdit)return;
    const auto previous=draft_;QVector<fs::Section> list;
    for(const auto& section:draft_)if(section.kind==sectionKind)list.append(section);
    auto exists=[&](float position,int except=-1){for(int i=0;i<list.size();++i)if(i!=except&&std::abs(list[i].distance-position)<1e-7)return true;return false;};
    auto position=[](fs::Section& section,float value){section.plane[3]=double(section.kind==4?-value*float(section.plane[2]):-value);section.distance=section.kind==4?double(-float(section.plane[3])/float(section.plane[2])):double(-float(section.plane[3]));};
    bool changed=false;
    if(operation=="add"){
        const auto positions=fields["positions"].toArray();
        if(positions.isEmpty()||positions.size()>512||draft_.size()+positions.size()>4096){showError(uiText("剖面线数量超过限制。"));return;}
        for(auto value:positions){const float x=float(value.toDouble());if(exists(x))continue;
            fs::Section section;section.kind=sectionKind;
            if(sectionKind==4)section.plane[1]=section.plane[2]=float(1/std::sqrt(2.0));else section.plane[sectionKind-1]=1;
            position(section,x);list.append(section);changed=true;
        }
    }else if(operation=="delete"||operation=="clear"){
        QSet<int> selected;for(auto value:fields["indices"].toArray())selected.insert(value.toInt());
        for(int i=list.size()-1;i>=0;--i)if(operation=="clear"||selected.contains(i)){list.removeAt(i);changed=true;}
    }else if(operation=="update"){
        const int index=fields["index"].toInt(-1);if(index<0||index>=list.size())return;
        if(fields.contains("distance")){
            const float x=float(fields["distance"].toDouble());
            if(exists(x,index)){refill();showError(uiText("该位置已有剖面线。"));return;}
            changed|=list[index].distance!=x;position(list[index],x);
        }
        if(fields.contains("show_curvature")){const bool value=fields["show_curvature"].toBool();changed|=list[index].showCurvature!=value;list[index].showCurvature=value;}
    }
    // Match the backend's exchange ordering, including legacy equal-plane ties.
    std::function<void(int,int)> sort=[&](int left,int right){int a=left,b=right;const double pivot=-list[(left+right)/2].plane[3];do{while(-list[a].plane[3]<pivot)++a;while(-list[b].plane[3]>pivot)--b;if(a<=b){std::swap(list[a],list[b]);++a;--b;}}while(a<=b);if(left<b)sort(left,b);if(a<right)sort(a,right);};
    if(!changed){refill();return;}
    if(list.size()>1)sort(0,list.size()-1);
    for(int i=0;i<list.size();++i)list[i].index=i;
    if(!onEdit(operation,sectionKind,fields))return;
    const auto first=std::lower_bound(previous.cbegin(),previous.cend(),sectionKind,[](const auto& s,int k){return s.kind<k;});
    const auto end=std::find_if(first,previous.cend(),[&](const auto& s){return s.kind!=sectionKind;});
    Rows ordered=previous.mid(0,first-previous.cbegin());ordered+=list;ordered+=previous.mid(end-previous.cbegin());draft_=std::move(ordered);
    before_.append(previous);after_.clear();
    expected_.append(draft_);pending_=expected_.size();
    setProperty("section_pending_count",pending_);refill();
}
void SectionDialog::setEditingEnabled(bool enabled){enabled_=enabled;table_->setEnabled(enabled);tabs_->setEnabled(enabled);updateActions();}
void SectionDialog::updateActions(){
    const bool editable=enabled_&&kind();
    addOne_->setEnabled(editable);addRange_->setEnabled(editable);clear_->setEnabled(editable&&table_->rowCount()>0);
    tabs_->cornerWidget(Qt::TopRightCorner)->setVisible(kind()==1);
    templates_->setEnabled(enabled_ && !pending_ && model_);
    comparison_->setEnabled(templates_->isEnabled() && table_->rowCount()>0);
}
void SectionDialog::selectionChanged(){updateActions();if(onSelection)onSelection(kind(),pending_?QSet<int>{}:selectedIndices());}
void SectionDialog::showError(const QString& message){error_->setText(message);error_->setVisible(!message.isEmpty());}
void SectionDialog::refreshHeaders(){
    const auto distance=uiText("距离 (")+unit_.symbol+")";
    table_->setHorizontalHeaderLabels({uiText("编号"),distance,uiText("曲率")});
}
void SectionDialog::refreshLengthUnit(){
    const auto next=modelingLengthUnit(model_?model_->units:QString{});
    if(next.symbol==unit_.symbol)return;
    unit_=next;
    const QSignalBlocker block(table_);
    refreshHeaders();
    for(int row=0;row<rendered_.size();++row)
        table_->item(row,1)->setData(Qt::EditRole,QString::number(unit_.display(rendered_[row].distance),'g',17));
}
void SectionDialog::refill(){
    if(!kind()){
        updateActions();
        if(onSelection)onSelection(1,{});
        return;
    }
    unit_=modelingLengthUnit(model_?model_->units:QString{});
    Rows next;QStringList rowIdentities;for(const auto& s:draft_)if(s.kind==kind()){
        next.append(s);rowIdentities.append(QString::number(s.kind)+":"+QString::number(s.distance,'g',17));
    }
    const bool sameKind=renderedKind_==kind();int prefix=0,suffix=0;
    if(sameKind){while(prefix<next.size()&&prefix<rendered_.size()&&sameRow(next[prefix],rendered_[prefix]))++prefix;
        while(suffix<next.size()-prefix&&suffix<rendered_.size()-prefix&&sameRow(next[next.size()-1-suffix],rendered_[rendered_.size()-1-suffix]))++suffix;}
    const int removed=rendered_.size()-prefix-suffix,inserted=next.size()-prefix-suffix;
    const QSignalBlocker block(table_);
    if(removed||inserted||!sameKind)data_motion::beginRowSplice(table_,sameKind?prefix:0,sameKind?removed:0);
    filling_=true;table_->clearSelection();showError({});
    refreshHeaders();
    for(int i=0;i<removed;++i)table_->removeRow(prefix);
    for(int row=prefix;row<prefix+inserted;++row){const auto& s=next[row];table_->insertRow(row);
        auto* number=new QTableWidgetItem(QString::number(s.index+1));number->setData(Qt::UserRole,s.index);number->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);table_->setItem(row,0,number);
        auto* cell=new QWidget;auto* controls=new QHBoxLayout(cell);controls->setContentsMargins(4,0,4,0);
        auto* caption=new QLabel(number->text());caption->setObjectName("SectionNumber");caption->setAttribute(Qt::WA_TransparentForMouseEvents);
        controls->addWidget(caption);controls->addStretch();
        auto* remove=new QToolButton;remove->setIcon(studioIcon("DeleteOne"));remove->setIconSize({18,18});remove->setAutoRaise(true);remove->setFixedSize(28,28);
        const auto refreshDelete=[remove]{
            const int index=remove->property("section_index").toInt();
            remove->setToolTip(QString(uiText("删除第 %1 条剖面线")).arg(index+1));
            remove->setAccessibleName(remove->toolTip());
        };
        bindUiRefresh(remove,refreshDelete);
        remove->setProperty("section_operation","delete");remove->setProperty("section_index",s.index);remove->setProperty("section_kind",s.kind);
        refreshDelete();controls->addWidget(remove);table_->setCellWidget(row,0,cell);table_->setRowHeight(row,36);
        connect(remove,&QToolButton::clicked,this,[this,remove,sectionKind=s.kind]{
            const int index=remove->property("section_index").toInt();
            if(enabled_&&model_&&kind()==sectionKind&&onEdit)submit("delete",sectionKind,{{"indices",QJsonArray{index}}});
        });
        table_->setItem(row,1,new NumericTableItem(unit_.display(s.distance)));
        auto* curvature=new QTableWidgetItem;curvature->setCheckState(s.showCurvature?Qt::Checked:Qt::Unchecked);
        curvature->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled|Qt::ItemIsUserCheckable);curvature->setData(Qt::UserRole,QString("show_curvature"));curvature->setToolTip(uiText("显示这条剖面线的曲率梳"));table_->setItem(row,2,curvature);
    }
    // Retained rows keep their widgets, but their revision-local indices may shift.
    if(removed!=inserted)for(int row=prefix+inserted;row<next.size();++row){
        auto* number=table_->item(row,0);const int index=next[row].index;const auto label=QString::number(index+1);
        number->setText(label);number->setData(Qt::UserRole,index);auto* cell=table_->cellWidget(row,0);
        cell->findChild<QLabel*>("SectionNumber")->setText(label);auto* b=cell->findChild<QToolButton*>();b->setProperty("section_index",index);
        b->setToolTip(QString(uiText("删除第 %1 条剖面线")).arg(index+1));b->setAccessibleName(b->toolTip());
    }
    // Normalize the active editor's text even if the parsed value did not change.
    for(int row=0;row<next.size();++row){auto* item=table_->item(row,1);auto value=QString::number(unit_.display(next[row].distance),'g',17);if(item->data(Qt::EditRole).toString()!=value)item->setData(Qt::EditRole,value);}
    renderedKind_=kind();rendered_=std::move(next);
    filling_=false;selectionChanged();
    if(removed||inserted||!sameKind)data_motion::finishRowUpdate(table_,QString::number(kind()),rowIdentities);
    const int limit=screen()?screen()->availableGeometry().height()-80:900;
    const int desired=qMin(qMax(480,limit),qMax(680,table_->rowCount()*36+110));
    if(height()<desired)resize(width(),desired);
}
void SectionDialog::add(bool range){
    if(!enabled_||!model_)return;
    const int category=kind();const auto model=model_;const auto unit=unit_;
    QDialog dialog(this);setStudioWindowIcon(&dialog,range?"AddRange":"AddOne");dialog.setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));dialog.setWindowTitle(range?uiText("批量新增剖面线"):uiText("新增剖面线"));
    auto* layout=new QVBoxLayout(&dialog);auto* form=new QFormLayout;layout->addLayout(form);
    auto field=[&](const QString& name,const QString& key,double value){auto* box=new QDoubleSpinBox;box->setProperty("section_field",key);box->setRange(unit.display(-1e9),unit.display(1e9));box->setDecimals(9);box->setValue(unit.display(value));box->setSuffix(unit.suffix());form->addRow(name,box);return box;};
    double lo=kind()==1?model_->minimum.x:kind()==2?model_->minimum.y:kind()==3?model_->minimum.z:model_->minimum.y+model_->minimum.z;
    double hi=kind()==1?model_->maximum.x:kind()==2?model_->maximum.y:kind()==3?model_->maximum.z:model_->maximum.y+model_->maximum.z;
    auto* first=field(range?uiText("起始位置"):uiText("距离"),"start",range?lo:0);QDoubleSpinBox *last=nullptr,*step=nullptr;
    if(range){last=field(uiText("结束位置"),"end",hi);step=field(uiText("间距"),"spacing",std::max((hi-lo)/10,0.001));step->setMinimum(unit.display(0.000000001));}
    auto* warning=new StudioMessage(StudioMessageRole::Warning);layout->addWidget(warning);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok);layout->addWidget(buttons);QJsonArray positions;
    buttons->button(QDialogButtonBox::Ok)->setText(uiText("确定"));
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        first->interpretText();positions={};if(!range){positions.append(unit.model(first->value()));dialog.accept();return;}
        last->interpretText();step->interpretText();const auto n=std::floor((last->value()-first->value())/step->value()+1e-9)+1;
        if(n<1||n>512){warning->setText(uiText("结束位置不能小于起始位置，每批最多 512 条。"));return;}
        for(int i=0;i<int(n);++i)positions.append(unit.model(first->value()+i*step->value()));
        dialog.accept();
    });
    if(runStudioDialog(dialog)==QDialog::Accepted&&onEdit&&enabled_&&model_&&
       model_->documentId==model->documentId&&model_->units==model->units)
        submit("add",category,{{"positions",positions}});
}
void SectionDialog::clearCurrent(){
    if(!enabled_)return;
    if(!model_||table_->rowCount()==0)return;
    const auto model=model_;const int category=kind();
    StudioQuestion dialog(uiText("删除剖面线"),uiText("清空当前类别的全部剖面线？"),this);
    setStudioWindowIcon(&dialog,"DeleteMany");dialog.addChoice(uiText("确定"));
    if(runStudioDialog(dialog)==QDialog::Accepted&&onEdit&&enabled_&&model_==model)
        submit("clear",category,{});
}
