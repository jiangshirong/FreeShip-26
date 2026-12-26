#include <QHeaderView>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "general_dialog.h"
#include "hull_boundaries.h"
#include "render/hull_view.h"
#include "core/interior.h"
#include "general_drawing.h"
#include "model_session.h"
#include "core/arrangement_model.h"
#include "studio_ui.h"
#include "studio_row_actions.h"
#include "studio_table.h"
#include "studio_sliding_choice.h"
#include "pdf_scale_inputs.h"
#include "pdf_export_dialog.h"
#include "numeric_table_item.h"
#include "ui_language.h"
#include <QFileDialog>
#include <QTabWidget>
#include <QFormLayout>
#include <QStyleOptionViewItem>
#include <QCheckBox>
#include <QPushButton>
#include <QThreadPool>
#include <QTimer>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QLineEdit>
#include <QScopedValueRollback>

namespace {
using namespace fs::ga;
using Model=std::shared_ptr<const fs::ModelSnapshot>;
QString dec(double v){return QString::number(std::abs(v)<.0005?0:v,'f',3);}
class FrameView final:public HullView{
public:
    std::shared_ptr<Design> plan;
    std::function<void(int)> pick;
    int active=-1;
    QVector<QLineF> lines;
    void paintEvent(QPaintEvent* event) override{
        HullView::paintEvent(event);lines.clear();
        if(!plan||!snapshot())return;
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const double u=fs::arr::metres(*snapshot());
        double previous=-1.e10;
        for(int i=0;i<plan->frames.size();++i){
            auto f=plan->frames[i];
            const auto a=project({f.x/u,0,plan->bottom/u}),b=project({f.x/u,0,plan->top/u});
            lines.append(QLineF(a,b));
            bool selected=active==i;
            if(!selected&&std::abs(a.x()-previous)<2)continue;
            p.setPen(QPen(selected?QColor("#dc6c10"):QColor(9,110,113,160),selected?3:1));
            p.drawLine(a,b);
            if(selected||std::abs(previous-a.x())>54){
                p.drawText(QRectF(b.x()-32,b.y()-24,64,23),Qt::AlignCenter,QString("FR %1").arg(f.number));previous=a.x();
            }
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(e->button()==Qt::LeftButton&&pick){
            int best=-1;double dx=7;
            for(int i=0;i<lines.size();++i){
                auto d=std::abs(lines[i].x1()-e->position().x());
                if(d<dx){dx=d;best=i;}
            }
            if(best>=0){pick(best);e->accept();return;}
        }
        HullView::mousePressEvent(e);
    }
};
struct Job {
    std::atomic_bool stop{false},ready{false};
    std::shared_ptr<Design> data;
    DrawingSections sections;
    QString error;
};
struct Field {QString key,label;double factor=1;};
struct Grid {
    RowActionsTable* table;
    QVector<Field> fields;
};
    static void put(QTableWidget* t,int r,int c,QString s,bool edit=false){
        auto* item=new QTableWidgetItem(s);
        if(!edit)item->setFlags(item->flags()&~Qt::ItemIsEditable);
        t->setItem(r,c,item);
    }
    static void tick(QTableWidget* t,int r,QString s,QVariant id,bool state){
        put(t,r,0,s);auto* item=t->item(r,0);item->setData(Qt::UserRole,id);
        item->setCheckState(state?Qt::Checked:Qt::Unchecked);
    }
    static QTableWidget* table(QString id,QStringList headers,bool editable=false){
        auto* t=new QTableWidget(0,headers.size());t->setObjectName("ga_"+id);
        t->verticalHeader()->hide();t->setHorizontalHeaderLabels(headers);
        if(editable)t->setEditTriggers(QAbstractItemView::CurrentChanged|QAbstractItemView::EditKeyPressed|QAbstractItemView::SelectedClicked);
        else t->setEditTriggers(QAbstractItemView::NoEditTriggers);
        configureStudioDataTable(t);applyStudioScrollbars(t);return t;
    }
    static QDoubleSpinBox* coordinate(QString key){
        auto* x=new QDoubleSpinBox;x->setDecimals(3);x->setRange(-1e9,1e9);
        x->setKeyboardTracking(false);x->setSingleStep(100);x->setSuffix(" mm");
        x->setObjectName("ga_"+key);return x;
    }
class FrameEditor final:public QObject {
    QWidget* host;
    ModelSession& session;
    Model model;
    FrameView* modelView;
    QTableWidget* stations;
    QMap<QString,Grid> grids;
    double origin=0;
    StudioMessage* status;
    QTimer delay;
    std::shared_ptr<Design> result;
    QJsonObject candidate;
    bool painting=false,dirty=false;
    void append(QString key,QJsonObject row){
        QScopedValueRollback guard(painting,true);
        auto& g=grids[key];auto* t=g.table;
        const int r=t->rowCount();t->insertRow(r);
        for(int j=0;j<g.fields.size();++j){
            auto field=g.fields[j];auto v=row.value(field.key);
            if(v.isDouble()&&field.key=="pitch")t->setItem(r,j,new NumericTableItem(v.toDouble()*field.factor));
            else put(t,r,j,v.isDouble()?QString::number(v.toInt()):v.toString(),true);
        }
        auto* del=RowActionsTable::actionButton("DeleteOne","删除",t->viewport());del->setObjectName("ga_remove_"+key);
        t->appendRowButton(del);
        connect(del,&QToolButton::clicked,this,[this,key,r]{
            auto* table=grids[key].table;
            QSignalBlocker block(table);
            QList<QList<QTableWidgetItem*>> saved;
            for(int i=0;i<table->rowCount();++i)if(i!=r){
                auto& fields=saved.emplaceBack();
                for(int j=0;j<grids[key].fields.size();++j)fields<<table->takeItem(i,j);
            }
            clearGrid(key);
            for(const auto& columns:saved){
                append(key,{});
                for(int c=0;c<columns.size();++c)table->setItem(table->rowCount()-1,c,columns[c]);
            }
            changed();
        });
        t->placeButtons();
    }
    void clearGrid(const QString& key){auto* t=grids[key].table;t->clearRowButtons();t->setRowCount(0);}
    void addRow(QString key){
        auto* t=grids[key].table;
        const auto n=t->rowCount();
        const auto begin=n?t->item(n-1,1)->text().toInt():0;
        const auto length=result?result->hi-result->lo:(model->maximum.x-model->minimum.x)*unit();
        append(key,{{"first",begin},{"end",begin+10},{"pitch",std::max(.0001,length/10)}});
        t->scrollToBottom();changed();
    }
    RowActionsTable* makeGrid(QString key,QVector<Field> fields){
        auto* t=new RowActionsTable(fields.size(),true);
        grids.insert(key,Grid{t,fields});t->setObjectName("ga_"+key);
        QStringList headers;for(const auto& f:fields)headers<<f.label;
        t->setHorizontalHeaderLabels(headers);t->verticalHeader()->hide();
        auto* add=t->addHeaderButton("添加");add->setObjectName("ga_add_"+key);
        connect(add,&QToolButton::clicked,this,[this,key]{addRow(key);});
        t->setEditTriggers(QAbstractItemView::EditKeyPressed|QAbstractItemView::AnyKeyPressed);
        connect(t,&QTableWidget::cellClicked,t,[t](int r,int c){
            auto* item=t->item(r,c);
            if(item&&(item->flags()&Qt::ItemIsEditable)&&t->selectedItems().size()==1)t->editItem(item);
        });
        t->markNumericEditorsFrom(0);
        t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        t->horizontalHeader()->setMinimumSectionSize(76);
        t->verticalHeader()->setDefaultSectionSize(34);
        applyStudioScrollbars(t);
        connect(t,&QTableWidget::cellChanged,this,[this]{changed();});
        return t;
    }
    double unit()const{return fs::arr::metres(*model);}
    QJsonObject read(){
        auto g=boundarySettings(*model);
        g["origin"]=origin;
        QJsonArray rows;
        const auto& spec=grids["frames"];
        auto* t=spec.table;
        for(int i=0;i<t->rowCount();++i){
            QJsonObject entry;
            for(int j=0;j<spec.fields.size();++j){
                const auto raw=t->item(i,j)->data(Qt::EditRole).toString().trimmed();
                bool ok=false;double v=raw.toDouble(&ok);
                if(!ok)v=QLocale().toDouble(raw,&ok);
                if(!ok||!std::isfinite(v))throw std::invalid_argument("请检查表格中的数值。");
                entry[spec.fields[j].key]=v/spec.fields[j].factor;
            }
            rows.append(entry);
        }
        g["frames"]=rows;
        for(auto key:{"decks","transverse","longitudinal"})g[key]=QJsonArray{};
        validate(g);
        const auto frames=frameList(g);
        for(auto key:{"decks","transverse","longitudinal"}){
            QJsonArray members;
            for(auto v:model->arrangement.value("general").toObject().value(key).toArray()){
                auto m=v.toObject();
                for(auto field:QStringList{"x0","x1","at"})if(m.contains(field+"_fr"))
                    m[field]=resolveFrame(frames,m.value(field+"_fr").toString());
                members.append(m);
            }
            g[key]=members;
        }
        validate(g);return g;
    }
    void load(){
        QScopedValueRollback guard(painting,true);
        candidate=boundarySettings(*model);
        dirty=false;
        origin=candidate["origin"].toDouble();
        clearGrid("frames");
        for(auto v:candidate["frames"].toArray())append("frames",v.toObject());
        calculate();
    }
    void changed(){
        if(painting)return;
        dirty=true;
        host->setProperty("ga_ready",false);
        // Let the cell delegate close before rebuilding the dependent list.
        delay.start(0);
    }
    void editOrigin(int row,double x){
        auto* field=new QLineEdit(dec(x*1000));
        field->setObjectName("frame_origin_x");
        field->setAlignment(Qt::AlignRight);
        field->setAccessibleName(QString("FR %1 X (mm)").arg(result->frames[row].number));
        StudioNumericPencil::installCell(field);
        stations->setCellWidget(row,1,field);
        connect(field,&QLineEdit::editingFinished,this,[this,field,row,x]{
            if(painting||!field->isModified()||stations->cellWidget(row,1)!=field)return;
            field->setModified(false);
            const auto text=field->text().trimmed();
            bool ok=false;
            auto mm=text.toDouble(&ok);
            if(!ok)mm=QLocale().toDouble(text,&ok);
            if(!ok||!std::isfinite(mm)||std::abs(mm)>1.e9){
                field->setText(dec(x*1000));status->show();
                status->setMessage(uiText("请检查表格中的数值。"),StudioMessageRole::Warning);
                return;
            }
            if(text==dec(x*1000))return;
            // The saved origin is the first station, which may precede FR 0.
            origin+=mm*.001-x;
            changed();
        });
    }
    void apply(){
        if(!dirty||!result||!session.ready()||session.busy()||model!=session.model())return;
        auto a=model->arrangement;
        a["version"]=1;a["general"]=candidate;
        dirty=false;
        if(a!=model->arrangement&&!session.updateProject({{"arrangement",a}})){
            dirty=true;
            status->setMessage(uiText("未能应用总布置，请稍后重试。"),StudioMessageRole::Warning);
        }
    }
    void calculate(){
        delay.stop();
        QScopedValueRollback guard(painting,true);
        const int active=modelView->active;
        host->setProperty("ga_ready",false);
        try{
            candidate=read();
            // A frame grid is a longitudinal reference, even on an open hull.
            auto plan=std::make_shared<Design>();
            plan->lo=model->minimum.x*unit();plan->hi=model->maximum.x*unit();
            plan->bottom=model->minimum.z*unit();plan->top=model->maximum.z*unit();
            plan->frames=frameList(candidate);
            result=plan;modelView->plan=plan;
            stations->setRowCount(0);
            stations->setRowCount(plan->frames.size());
            const int anchor=plan->frames.isEmpty()?0:-plan->frames.first().number;
            modelView->active=active<plan->frames.size()?active:-1;
            for(int i=0;i<plan->frames.size();++i){
                put(stations,i,0,QString::number(plan->frames[i].number));
                const double x=plan->frames[i].x;
                put(stations,i,1,dec(x*1000));
                stations->item(i,1)->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
                if(i==(anchor>=0&&anchor<plan->frames.size()?anchor:0))editOrigin(i,x);
            }
            if(modelView->active>=0)stations->selectRow(modelView->active);
            host->setProperty("ga_ready",true);host->setProperty("ga_error",QString{});
            status->hide();
        }catch(const std::exception& e){
            status->show();
            host->setProperty("ga_error",QString::fromUtf8(e.what()));
            status->setMessage(uiText(QString::fromUtf8(e.what())),StudioMessageRole::Warning);
        }
        modelView->update();
        if(host->property("ga_ready").toBool())apply();
    }
public:
    FrameEditor(QWidget* window,QWidget* page,ModelSession& s):QObject(page),host(window),session(s){
        auto* body=new QVBoxLayout(page);
        body->setContentsMargins(0,0,0,0);
        auto* row=new QHBoxLayout;
        body->addLayout(row,1);
        auto* segments=makeGrid("frames",{{"first",uiText("起始肋号")},{"end",uiText("终止肋号")},{"pitch",uiText("肋距 (mm)"),1000}});
        segments->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed);
        segments->setColumnWidth(0,110);
        segments->setMinimumWidth(268);
        segments->setMaximumWidth(340);
        stations=new QTableWidget(0,2);
        stations->setObjectName("ga_positions");
        stations->setHorizontalHeaderLabels({uiText("肋号"),"X (mm)"});
        stations->verticalHeader()->hide();
        stations->verticalHeader()->setDefaultSectionSize(34);
        stations->setEditTriggers(QAbstractItemView::NoEditTriggers);
        stations->setSelectionBehavior(QAbstractItemView::SelectRows);
        setStudioHeaderGroups(stations,{});
        stations->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed);
        stations->setColumnWidth(0,56);
        stations->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
        stations->setMinimumWidth(176);
        stations->setMaximumWidth(230);
        applyStudioScrollbars(stations);
        row->addWidget(segments,3);
        row->addWidget(stations,2);
        connect(stations,&QTableWidget::cellClicked,this,[this](int i,int){
            if(modelView&&result&&i<result->frames.size())modelView->pick(i);
        });
        modelView=new FrameView;modelView->setObjectName("frame_view");
        modelView->setProjection(HullProjection::Profile);modelView->setAnimationsEnabled(false);
        modelView->setStudioAppearance(true);modelView->setFillVisible(false);
        modelView->setControlNetVisible(false);modelView->setEditingEnabled(false);
        modelView->setHydroVisible(false);modelView->setGridVisible(false);modelView->setLegendVisible(false);
        modelView->pick=[this](int i){
            if(!result||i<0||i>=result->frames.size())return;
            stations->selectRow(i);
            modelView->active=i;modelView->update();
        };
        row->addWidget(modelView,7);
        status=new StudioMessage(StudioMessageRole::Warning);
        body->addWidget(status);
        delay.setSingleShot(true);
        connect(&delay,&QTimer::timeout,this,&FrameEditor::calculate);
    }
    void sync(QWidget* page){
        const auto current=session.model();
        const bool available=session.ready()&&current&&!current->isCachedPreview();
        page->setEnabled(available&&!session.busy());
        if(!available){delay.stop();host->setProperty("ga_ready",false);return;}
        if(current==model){
            if(dirty&&!delay.isActive()&&host->property("ga_ready").toBool())apply();
            return;
        }
        const bool keep=dirty&&model&&model->documentId==current->documentId&&model->units==current->units&&
            model->arrangement.value("general")==current->arrangement.value("general");
        model=current;modelView->setSnapshot(model);
        if(keep)calculate();else load();
    }
};
class Controller final:public QObject {
    PdfExportDialog* dlg;
    ModelSession& session;
    Model model;
    QTabWidget* tabs=new QTabWidget;
    QTableWidget* views;
    QLineEdit *title,*number,*revision;
    QDoubleSpinBox *section,*elevation;
    QCheckBox *horizontal;
    bool focusHorizontal=false;
    QCheckBox *grid,*symbols,*names,*cut;
    StudioMessage* status;
    PdfScaleInputs* ratio;
    StudioOptionButtons* paper;
    QPushButton *dxf,*remove;
    QJsonObject candidate;
    std::shared_ptr<Job> work;
    std::shared_ptr<Design> result;
    std::shared_ptr<Sheets> sheets;
    QTimer delay,poll;
    bool painting=false,enabled=false,dirty=false;
    QStringList hidden;
    void createTabs(){
        auto* basics=new QWidget;auto* box=new QHBoxLayout(basics);
        auto* form=new QFormLayout;
        auto text=[&](QString label,QString key){
            auto* edit=new QLineEdit;edit->setObjectName("ga_"+key);edit->setMaxLength(80);form->addRow(label,edit);
            connect(edit,&QLineEdit::textEdited,this,[this]{changed();});return edit;
        };
        title=text(uiText("船名"),"title");number=text(uiText("图号"),"drawing");revision=text(uiText("修订号"),"revision");
        auto* titleBox=new QWidget;titleBox->setLayout(form);box->addWidget(titleBox,2);
        tabs->addTab(basics,uiText("图签"));
        views=table("views",{uiText("出图内容"),uiText("基准")});
        QStyleOptionViewItem cell;
        cell.initFrom(views);cell.widget=views;cell.features=QStyleOptionViewItem::HasCheckIndicator;
        auto* style=views->style();
        views->setProperty("studio_first_column_control_width",
            style->subElementRect(QStyle::SE_ItemViewItemCheckIndicator,&cell,views).width()+
            2*style->pixelMetric(QStyle::PM_FocusFrameHMargin,&cell,views)+2);
        auto* content=new QWidget;
        auto* list=new QVBoxLayout(content);
        list->setContentsMargins(0,0,0,0);
        auto* row=new QHBoxLayout;
        horizontal=new QCheckBox(uiText("水平剖面"));
        horizontal->setObjectName("ga_horizontal");
        elevation=coordinate("elevation");elevation->setEnabled(false);
        auto* zLabel=new QLabel(uiText("标高 Z"));
        zLabel->setBuddy(elevation);
        row->addWidget(horizontal);row->addSpacing(12);row->addWidget(zLabel);
        row->addWidget(elevation);row->addStretch();
        list->addLayout(row);list->addWidget(views);
        tabs->addTab(content,uiText("图纸内容"));
        auto requestPlane=[this]{
            if(painting)return;
            focusHorizontal=horizontal->isChecked();
            invalidate();delay.start(120);
        };
        connect(horizontal,&QCheckBox::toggled,elevation,&QWidget::setEnabled);
        connect(horizontal,&QCheckBox::toggled,this,requestPlane);
        connect(elevation,&QDoubleSpinBox::valueChanged,this,requestPlane);
        connect(views,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){
            if(painting||item->column())return;
            QString key=item->data(Qt::UserRole).toString();hidden.removeAll(key);
            if(!item->checkState())hidden<<key;
            refresh();
        });
        tabs->setMinimumHeight(170);tabs->setMaximumHeight(285);
        static_cast<QVBoxLayout*>(dlg->layout())->insertWidget(0,tabs,2);
    }
    void load(){
        QScopedValueRollback guard(painting,true);
        candidate=boundarySettings(*model);dirty=false;
        title->setText(candidate["title"].toString());title->setPlaceholderText(model->name);
        number->setText(candidate["drawing"].toString("GA-01"));revision->setText(candidate["revision"].toString());
        if(!cut->isChecked())section->setValue(500*(model->minimum.x+model->maximum.x)*fs::arr::metres(*model));
        if(!horizontal->isChecked())elevation->setValue(500*(model->minimum.z+model->maximum.z)*fs::arr::metres(*model));
        invalidate();delay.start(0);
    }
    void invalidate(){
        if(work)work->stop=true;
        poll.stop();result.reset();sheets.reset();dlg->preview.clearPage();dlg->setProperty("ga_ready",false);
        dxf->setEnabled(false);dlg->confirm()->setEnabled(false);
        views->setEnabled(false);
    }
    void changed(){
        if(painting)return;
        dirty=true;invalidate();delay.start(170);
    }
    void error(const QString& s){
        dlg->preview.clearPage();dlg->setProperty("ga_error",s);
        dlg->confirm()->setEnabled(false);dxf->setEnabled(false);
        status->setMessage(uiText(s),StudioMessageRole::Warning);
    }
    void calculate(){
        try{
            candidate["title"]=title->text();candidate["drawing"]=number->text();candidate["revision"]=revision->text();
            validate(candidate);
            auto job=std::make_shared<Job>();work=job;
            status->setMessage(uiText("正在剖切船壳并划分舱室…"),StudioMessageRole::Feedback,true);
            std::optional<double> z;
            if(horizontal->isChecked())z=elevation->value()*.001;
            QThreadPool::globalInstance()->start([job,m=model,g=candidate,x=section->value()*.001,z]{
                try{job->data=buildDrawing(*m,g,job->stop,x,z,job->sections);}
                catch(const std::exception& e){job->error=QString::fromUtf8(e.what());}
                catch(...){job->error="无法生成总布置图。";}
                job->ready=true;
            });
            poll.start(30);
        }catch(const std::exception& e){error(QString::fromUtf8(e.what()));}
    }
    void finished(){
        if(!work||!work->ready)return;
        poll.stop();
        if(work->stop)return;
        if(!work->data){error(work->error);dlg->preview.clearPage();return;}
        QScopedValueRollback guard(painting,true);
        result=work->data;auto& d=*result;
        views->setRowCount(0);
        auto add=[&](QString key,QString name,QString ref){
            int i=views->rowCount();views->insertRow(i);
            tick(views,i,name,key,!hidden.contains(key));put(views,i,1,ref);
        };
        add("profile",uiText("侧面图"),"XZ");
        for(auto& deck:d.decks)if(deck.visible)add(deck.id,deck.name,QString(uiText("轮廓投影"))+"   Z = "+dec(deck.z*1000)+" mm");
        add("bottom",uiText("舱底平面图"),uiText("轮廓投影"));
        names->setVisible(!d.rooms.isEmpty());
        if(!d.rooms.isEmpty())add("rooms",uiText("舱室明细"),"m³");
        if(!d.decks.isEmpty()||!d.transverse.isEmpty()||!d.longitudinal.isEmpty())add("materials",uiText("构件材料清单"),"kg");
        if(!d.equipment.isEmpty())add("equipment",uiText("设备明细表"),"kg");
        views->setEnabled(true);refreshStudioDataTable(views);
        dlg->setProperty("ga_ready",true);refresh();
    }
    void refresh(){
        if(!result)return;
        dlg->setProperty("ga_error",QString{});
        dlg->confirm()->setEnabled(false);dxf->setEnabled(false);
        sheets.reset();
        if(!result->invalidEquipment.isEmpty()){
            status->setMessage(QString(uiText("设备几何异常，请在「对象」中点击检查记录定位。"))+result->invalidEquipment.join("、"),StudioMessageRole::Warning);
            dlg->preview.clearPage();return;
        }
        Options o;o.a3=paper->currentIndex()==1;
        o.grid=grid->isChecked();o.devices=symbols->isChecked();o.labels=!result->rooms.isEmpty()&&names->isChecked();
        o.section=cut->isChecked();o.x=section->value()*.001;
        if(o.section&&(o.x<result->lo||o.x>result->hi)){error("横剖面位置超出船壳范围。");return;}
        if(o.section&&result->section.hull.isEmpty()){error("指定位置没有有效的横剖面，请调整 X 坐标。");return;}
        for(auto& key:hidden)o.hidden.insert(key);
        if(!ratio->fitsSinglePage())o.ratio=ratio->denominator.value()/ratio->numerator.value();
        const auto& cuts=work->sections;
        if(cuts.horizontal){
            const auto z=cuts.horizontal->z;
            if(z<result->bottom-sectionTolerance||z>result->top+sectionTolerance){
                error("水平剖面超出船壳范围，请调整标高 Z。");return;
            }
            if(cuts.horizontal->hull.isEmpty()){
                error("无法得到闭合的船壳水平截线，请检查船壳或调整标高 Z。");return;
            }
        }
        QStringList issues;
        if(o.section)issues=cuts.transverse.unreliable;
        if(cuts.horizontal)issues+=cuts.horizontal->equipment.unreliable;
        if(o.devices&&!issues.isEmpty()){
            issues.removeDuplicates();
            const auto message=QString(uiText("无法生成图纸，请检查设备网格、检修空间或剖切数量。"))+
                " "+issues.join(", ");
            dlg->preview.clearPage();dlg->setProperty("ga_error",message);
            status->setMessage(message,StudioMessageRole::Warning);
            return;
        }
        sheets=std::make_shared<Sheets>(result,o,work->sections);
        auto& book=*sheets;
        ratio->showFitRatio(std::ceil(book.minimum-1.e-9));
        dlg->setPageDimensions(o.a3?QSizeF(420,297):QSizeF(297,210));
        dlg->setPageCount(book.pages.size(),book.pages,focusHorizontal?0:-1);
        focusHorizontal=false;
        dlg->pageList.setHorizontalHeaderLabels({uiText("页码"),uiText("图纸")});
        if(book.pages.isEmpty()){dlg->preview.clearPage();error("请至少选择一项出图内容。");return;}
        if(book.viewPages&&book.scale+1.e-8<book.minimum){
            dlg->preview.clearPage();error("视图超出纸面，请缩小比例或选择适合单页。");return;
        }
        display();
        dlg->confirm()->setEnabled(enabled);dxf->setEnabled(enabled&&!book.views.isEmpty());
        status->setMessage(QString(uiText("%1 个肋位 · %2 块平台 · %3 道舱壁 · %4 个舱室")).arg(result->frames.size())
            .arg(result->decks.size()).arg(result->longitudinal.size()+result->transverse.size()).arg(result->rooms.size())+
            (!result->rooms.isEmpty()&&result->open?QString("    ")+uiText("舷顶开放，容积按舷顶连线估算。"):QString{})+
            (dirty?QString("    ")+uiText("图签更改仅用于本次出图"):QString{}),StudioMessageRole::Explanation);
    }
    void display(){
        const int index=dlg->previewPage();
        if(!sheets||index<0||index>=sheets->pages.size())return;
        dlg->preview.showPage({1680,1188},1,index,[data=sheets,index](QPainter& p,QSizeF,double){data->paint(p,index);});
    }
    void save(bool isPdf){
        if(!sheets||!result||!enabled)return;
        auto* picker=new QFileDialog(dlg,uiText("导出总布置图"),{},isPdf?"PDF (*.pdf)":"DXF (*.dxf)");
        picker->setObjectName("ga_output_path");picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setAcceptMode(QFileDialog::AcceptSave);picker->setFileMode(QFileDialog::AnyFile);
        picker->setDefaultSuffix(isPdf?"pdf":"dxf");picker->selectFile(isPdf?"GA.pdf":"GA.dxf");
        connect(picker,&QFileDialog::fileSelected,this,[this,isPdf,book=sheets](const QString& path){
            if(path.isEmpty()||!book)return;
            if(book!=sheets||!enabled||session.busy()||session.model()!=model){error("船模或图纸已改变，请重新导出。");return;}
            const bool ok=isPdf?book->pdf(path):book->dxf(path);
            if(ok)status->setMessage(uiText("总布置图已导出。"),StudioMessageRole::Feedback);
            else error("无法保存总布置图，请检查文件和输出目录。");
        });
        showStudioDialog(*picker);
    }
public:
    Controller(PdfExportDialog* window,ModelSession& s):QObject(window),dlg(window),session(s){
        dlg->setObjectName("GeneralSheets");dlg->setWindowIcon(studioIcon("Sections"));
        dlg->setProperty("studio_window_icon","Sections");
        bindUiText(dlg,"windowTitle","总布置图");
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        QObject::disconnect(&dlg->buttons,&QDialogButtonBox::accepted,dlg,&QDialog::accept);
        createTabs();
        paper=new StudioOptionButtons;paper->addItem("A4");paper->addItem("A3");
        paper->setObjectName("ga_paper");dlg->pageOptions.addRow(paper);
        connect(paper,&QComboBox::currentIndexChanged,this,[this]{refresh();});
        auto option=[&](QString key,QString label,bool state=true){
            auto* cb=new QCheckBox(label);cb->setChecked(state);cb->setObjectName("ga_"+key);
            dlg->pageOptions.addRow(cb);
            connect(cb,&QCheckBox::toggled,this,[this]{if(!painting)refresh();});return cb;
        };
        grid=option("grid",uiText("施工肋位"));symbols=option("symbols",uiText("设备轮廓"));names=option("labels",uiText("舱室标注"));
        cut=option("cut",uiText("横剖面"),false);section=coordinate("section");dlg->pageOptions.addRow("X",section);
        section->setEnabled(false);connect(cut,&QCheckBox::toggled,section,&QWidget::setEnabled);
        connect(section,&QDoubleSpinBox::valueChanged,this,[this]{
            if(!painting){invalidate();delay.start(120);}
        });
        ratio=new PdfScaleInputs("ga_scale");ratio->setFitSinglePage(true);
        ratio->denominator.setValue(100);
        // Keep the fit controls above the ratio to leave room for the drawings.
        dlg->scaleOptions.addRow(ratio);
        ratio->onFitChanged=[this]{refresh();};
        for(auto* field:{&ratio->numerator,&ratio->denominator})connect(field,&QDoubleSpinBox::valueChanged,this,[this]{refresh();});
        status=new StudioMessage(StudioMessageRole::Explanation);
        dlg->addPreviewFooter(status);
        remove=dlg->buttons.addButton(uiText("移除总布置"),QDialogButtonBox::ResetRole);
        remove->setObjectName("ga_remove_design");
        remove->setToolTip(uiText("仅移除已应用的总布置参数，可撤销。保留原船壳、图层和设备。"));
        connect(remove,&QPushButton::clicked,this,[this]{
            if(!enabled||!session.ready()||session.busy()||model!=session.model())return;
            auto a=model->arrangement;
            a.remove("general");
            if(!session.updateProject({{"arrangement",a}}))error("未能应用总布置，请稍后重试。");
        });
        dxf=dlg->buttons.addButton(QString{},QDialogButtonBox::ActionRole);dxf->setObjectName("ga_dxf");
        dlg->confirm()->setObjectName("ga_pdf");
        setStudioFormatButton(dxf,"dxf",uiText("导出总布置图 DXF"));
        setStudioFormatButton(dlg->confirm(),"pdf",uiText("导出总布置图 PDF"));
        connect(dxf,&QPushButton::clicked,this,[this]{save(false);});
        connect(dlg->confirm(),&QPushButton::clicked,this,[this]{save(true);});
        delay.setSingleShot(true);
        connect(&delay,&QTimer::timeout,this,&Controller::calculate);
        connect(&poll,&QTimer::timeout,this,&Controller::finished);
        connect(&dlg->pageList,&QTableWidget::currentCellChanged,this,[this]{display();});
        {
            auto* settings=new QWidget;auto* options=new QGridLayout(settings);
            for(auto* widget:QList<QWidget*>{paper,grid,symbols,names,cut,section}){
                auto row=dlg->pageOptions.takeRow(widget);
                if(row.labelItem){delete row.labelItem->widget();delete row.labelItem;}
                delete row.fieldItem;
            }
            options->addWidget(paper,0,0,1,2);options->addWidget(grid,1,0);options->addWidget(symbols,1,1);
            options->addWidget(names,1,2);options->addWidget(cut,2,0);
            options->addWidget(new QLabel("X"),2,1,Qt::AlignRight);options->addWidget(section,2,2);
            options->setColumnStretch(3,1);options->setRowStretch(3,1);
            tabs->addTab(settings,uiText("图纸设置"));tabs->setCurrentIndex(1);
            tabs->setMaximumHeight(228);
        }
        dlg->resize(1160,790);
    }
    ~Controller()override{if(work)work->stop=true;}
    void sync(){
        auto current=session.model();
        if(!current||current->isCachedPreview()||(model&&current->documentId!=model->documentId)){
            dlg->close();return;
        }
        enabled=session.ready()&&!session.busy();
        tabs->setEnabled(enabled);
        remove->setVisible(current->arrangement.contains("general"));remove->setEnabled(enabled);
        if(!model||model->revision!=current->revision||model->documentId!=current->documentId){
            const bool preserve=dirty&&model&&model->arrangement["general"]==current->arrangement["general"]&&
                model->layers.size()==current->layers.size()&&model->units==current->units;
            model=current;
            if(preserve)changed();else load();
        }
        dxf->setEnabled(enabled&&bool(sheets)&&!sheets->views.isEmpty()&&dlg->property("ga_error").toString().isEmpty());
        dlg->confirm()->setEnabled(enabled&&bool(sheets)&&!sheets->pages.isEmpty()&&dlg->property("ga_error").toString().isEmpty());
    }
};
}
void syncGeneralDesign(QWidget* owner,ModelSession& session,bool open){
    auto* dialog=owner->findChild<QDialog*>("GeneralSheets",Qt::FindDirectChildrenOnly);
    if(!dialog){
        if(!open||!session.ready()||session.busy()||session.model()->isCachedPreview())return;
        auto* window=new PdfExportDialog(owner);
        new Controller(window,session);dialog=window;
    }
    for(auto* child:dialog->children())if(auto* c=dynamic_cast<Controller*>(child)){
        c->sync();break;
    }
    if(open){showStudioDialog(*dialog);dialog->raise();dialog->activateWindow();}
}
void syncConstructionFrames(QWidget* owner,ModelSession& session){
    auto* page=owner->findChild<QWidget*>("ConstructionFramePage",Qt::FindDirectChildrenOnly);
    if(!page||page->isHidden())return;
    for(auto* child:page->children())if(auto* c=dynamic_cast<FrameEditor*>(child)){
        c->sync(page);return;
    }
    (new FrameEditor(owner,page,session))->sync(page);
}
