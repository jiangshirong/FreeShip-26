// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "modeling_length_unit.h"
#include "clearance_diagnosis.h"
#include "core/mount_pick.h"
#include "ui_language.h"
#include <QDoubleSpinBox>
#include <QHideEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <cstring>

class EquipmentClearancePanel final: public QWidget {
    using Model=std::shared_ptr<const fs::ModelSnapshot>;
    struct Job {
        std::atomic_bool stop{false},ready{false};
        fs::clearance::Report report;
        QString issue;
        std::optional<fs::clearance::Finding> problem;
        enum {Success,Limit,Invalid,MissingHull} status=Success;
    };
    Model model;
    std::shared_ptr<Job> job;
    QTimer poll,refresh;
    QString filter;
    void present(){
        if(!overlay)return;
        QVector<fs::clearance::Finding> marks;
        if(job&&job->ready)for(const auto& row:job->report.rows){
            if(!filter.isEmpty()&&row.device!=filter&&row.other!=filter)continue;

            marks.append(row);if(marks.size()==48)break;
        }
        overlay(marks,minimumMm);
    }
    QLabel *message,*position;
    QPointer<QDoubleSpinBox> minimum;
    double minimumMm=0;
    QPushButton* locateProblem;
    void status(const QString& text={}){
        message->setText(text);
        message->setVisible(!text.isEmpty());
    }

    QString layoutIssue;
    bool marked=false;
    QString coordinates(fs::Vec3 p)const{
        const double scale=arrangementLengthUnit(model->units).scale;
        return QString("%1, %2, %3").arg(p.x*scale,0,'f',3).arg(p.y*scale,0,'f',3).arg(p.z*scale,0,'f',3);
    }
    void cancel(){
        if(job)job->stop=true;
        job.reset();poll.stop();refresh.stop();if(overlay)overlay({},0);
        locateProblem->hide();clearMark();status();
    }
    void invalidate(){
        cancel();if(isVisible())refresh.start(250);
    }
    void finish(){
        if(!job||!job->ready)return;
        poll.stop();
        if(job->status==Job::Limit){
            status(uiText("检查超出容量，请减少设备或简化网格。"));return;
        }
        if(job->status==Job::MissingHull){
            status(uiText("检查中止。无法生成平台或舱壁，请在「图层」中核对「作为船壳」选项。"));return;
        }
        if(job->status==Job::Invalid){
            if(!job->problem){
                if(!layoutIssue.isEmpty()&&layoutIssue==job->issue){status();return;}
                status(!job->issue.isEmpty()?
                    uiText(QStringLiteral("检查中止。%1")).arg(uiText(job->issue)):
                    uiText(QStringLiteral("干涉检查发生内部错误，请重新检查。")));
                return;
            }
            const auto& row=*job->problem;
            auto name=model->arrangement["parts"].toObject()[row.device].toObject()["name"].toString();
            const QStringList axes{"−X","+X","−Y","+Y","−Z","+Z"};
            auto reason=problemTitle(row.kind);
            if(row.side>=0)reason=axes.at(row.side)+" "+reason;
            status(uiText(QStringLiteral("检查中止。「%1」%2。")).arg(name,reason));
            locateProblem->show();
            return;
        }
        status();
        present();
    }
    void locate(){
        if(!isEnabled()||!job||!job->ready||!job->problem)return;
        const auto row=*job->problem;
        const auto selected=row.device;
        const auto current=job;
        select(selected);
        if(current!=job)return;
        fs::mount::Probe probe;
        probe.id=selected;probe.origin=row.a;probe.destination=row.b;probe.reserved=row.reserved;
        mark(probe);marked=true;
        if(overlay)overlay({row},minimumMm);
        auto text=uiText(QStringLiteral("位置 X/Y/Z（mm）  %1")).replace("mm",arrangementLengthUnit(model->units).symbol).arg(coordinates(row.a));
        position->setText(text);position->show();
    }
protected:
    void showEvent(QShowEvent* e)override{QWidget::showEvent(e);if(!job)invalidate();else present();}
    void hideEvent(QHideEvent* e)override{if(!job||!job->ready)cancel();else clearMark();QWidget::hideEvent(e);}
public:
    std::function<void(const QString&)> select;
    std::function<void(const fs::mount::Probe&)> mark;
    std::function<void(QVector<fs::clearance::Finding>,double)> overlay;
    void focusOn(const QString& id,bool entering=false){
        if(filter==id&&!entering)return;
        filter=id;if(job&&job->ready)present();
    }
    std::function<void(QDoubleSpinBox*)> attachPreview;
    double gapMm()const{return minimumMm;}
    void bindProject(QDoubleSpinBox* field){
        minimum=field;
        connect(field,&QDoubleSpinBox::valueChanged,this,[this,field](double shown){
            minimumMm=shown*field->property("mmPerUnit").toDouble();invalidate();
        });
        attachPreview(field);
    }
    QDoubleSpinBox* minimumField()const{return minimum;}
    const fs::clearance::Report* report()const{
        return job&&job->ready&&job->status==Job::Success?&job->report:nullptr;
    }
    EquipmentClearancePanel(){
        refresh.setSingleShot(true);
        connect(&refresh,&QTimer::timeout,this,[this]{if(isVisible())start();});
        hide();
        auto* col=new QVBoxLayout(this);col->setContentsMargins(0,0,0,0);
        setObjectName("object_clearance_panel");
        message=new QLabel;message->setTextFormat(Qt::PlainText);message->setWordWrap(true);message->setObjectName("clearance_status");
        col->addWidget(message);message->hide();
        locateProblem=new QPushButton(uiText("定位异常设备"));locateProblem->setObjectName("clearance_locate");
        col->addWidget(locateProblem,0,Qt::AlignLeft);locateProblem->hide();
        position=new QLabel;position->setWordWrap(true);position->setTextInteractionFlags(Qt::TextSelectableByMouse);
        col->addWidget(position);position->hide();
        connect(locateProblem,&QPushButton::clicked,this,&EquipmentClearancePanel::locate);

        connect(&poll,&QTimer::timeout,this,&EquipmentClearancePanel::finish);
    }
    ~EquipmentClearancePanel()override{if(job)job->stop=true;}
    void clearMark(){
        if(marked){marked=false;mark({});}
        position->hide();
    }
    static bool sameInputs(const fs::ModelSnapshot& a,const fs::ModelSnapshot& b){
        if(a.documentId!=b.documentId||a.isCachedPreview()!=b.isCachedPreview()||a.units!=b.units||
           a.layers.size()!=b.layers.size()||a.triangles.size()!=b.triangles.size())return false;
        for(int i=0;i<a.layers.size();++i){
            const auto& x=a.layers[i];const auto& y=b.layers[i];
            if(x.id!=y.id||x.symmetric!=y.symmetric||x.fileLayerNumber!=y.fileLayerNumber||x.name!=y.name)return false;
        }
        if(a.arrangement!=b.arrangement){
            for(auto key:{"parts","types"}){
                const auto old=a.arrangement[key].toObject(),now=b.arrangement[key].toObject();
                if(old.size()!=now.size())return false;
                for(auto it=old.begin();it!=old.end();++it){
                    auto x=it.value().toObject(),y=now.value(it.key()).toObject();
                    if(x==y)continue;
                    for(auto field:{"visible","group","maker","model","color","facePaint","mount","mass","weight","density"}){
                        x.remove(field);y.remove(field);
                    }
                    if(x!=y)return false;
                }
            }
            auto x=a.arrangement["general"].toObject(),y=b.arrangement["general"].toObject();
            if((fs::ga::hasPanels(x)||fs::ga::hasPanels(y))&&x!=y)return false;
        }
        return a.triangles.constData()==b.triangles.constData()||a.triangles.isEmpty()||
            std::memcmp(a.triangles.constData(),b.triangles.constData(),size_t(a.triangles.size())*sizeof(fs::HullTriangle))==0;
    }
    // The layout and interference workers can finish in either order.
    void setLayoutIssue(const QString& issue){
        layoutIssue=issue;
        if(!issue.isEmpty()&&job&&job->ready&&job->status==Job::Invalid&&job->issue==issue)
            status();
    }
    void sync(Model m){
        if(m==model)return;
        const double gap=m?m->arrangement["minimum_gap_mm"].toDouble():0.;
        const bool changed=gap!=minimumMm||!m||!model||!sameInputs(*model,*m);
        minimumMm=gap;
        model=std::move(m);
        if(changed&&(isVisible()||job||refresh.isActive()))invalidate();
    }
    void start(){
        cancel();
        if(!model||model->isCachedPreview()){status(uiText("船模仍在加载，请稍后检查。"));return;}
        if(model->arrangement["parts"].toObject().isEmpty()){status(uiText("请先添加设备。"));return;}
        job=std::make_shared<Job>();
        setProperty("checkRuns",property("checkRuns").toInt()+1);
        QTimer::singleShot(450,this,[this,pending=std::weak_ptr<Job>(job)]{
            if(job&&pending.lock()==job&&!job->ready)status(uiText("正在检查设备与曲面…"));
        });
        QThreadPool::globalInstance()->start([state=job,m=model,gap=minimumMm*.001]{
            try{state->report=fs::clearance::check(*m,gap,state->stop);}
            catch(const std::length_error&){state->status=Job::Limit;}
            catch(const std::bad_alloc&){state->status=Job::Limit;}
            catch(const fs::clearance::GeometryError& e){
                state->status=Job::Invalid;state->problem=e.location;
            }
            catch(const fs::ga::HullExtentError&){state->status=Job::MissingHull;}
            catch(const std::invalid_argument& e){
                state->status=Job::Invalid;state->issue=QString::fromUtf8(e.what());
            }
            catch(...){state->status=Job::Invalid;}
            state->ready=true;
        });
        poll.start(30);
    }
};
