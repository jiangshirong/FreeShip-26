// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/model_exchange.h"
#include "core/arrangement_model.h"
#include "studio_sliding_choice.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QFormLayout>
#include <QLineEdit>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QFileInfo>
#include <QUuid>

// Kept inside the layer window so the user can refine the face selection
// in any view without leaving the document.
class EquipmentSource final:public QWidget {
    QWidget *fileRow;
    QFormLayout *form;
    QLineEdit *path,*label;
    QCheckBox *retain,*original;
    StudioOptionButtons *units;
    QLabel *message,*scope;
    QPushButton *accept;
    bool external=false;
public:
    std::function<void(bool)> apply;
    EquipmentSource(){
        setObjectName("equipment_source");
        form=new QFormLayout(this);form->setContentsMargins(0,4,0,4);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        fileRow=new QWidget;
        auto* line=new QHBoxLayout(fileRow);line->setContentsMargins(0,0,0,0);
        path=new QLineEdit;path->setObjectName("equipment_path");path->setPlaceholderText("OBJ / STL");
        auto* browse=studioFolderButton(uiText("选择设备模型"));
        line->addWidget(path,1);line->addWidget(browse);form->addRow(uiText("模型文件"),fileRow);
        connect(browse,&QPushButton::clicked,this,[this]{
            const auto f=studioOpenFile(this,uiText("选择设备模型"),path->text(),"OBJ / STL (*.obj *.stl *.OBJ *.STL)");
            if(!f.isEmpty())path->setText(f);
        });
        units=new StudioOptionButtons;units->setObjectName("equipment_units");
        for(const char* u:{"mm","cm","m","ft","in"})units->addItem(u,u);
        form->addRow(uiText("文件单位"),units);
        label=new QLineEdit;label->setObjectName("equipment_source_name");label->setMaxLength(120);
        form->addRow(uiText("名称"),label);
        scope=new QLabel;scope->setWordWrap(true);form->addRow(scope);
        retain=new QCheckBox(uiText("保留原几何体"));retain->setObjectName("equipment_keep_source");form->addRow(retain);
        original=new QCheckBox(uiText("保留文件坐标"));original->setObjectName("equipment_file_position");form->addRow(original);
        message=new QLabel;message->setWordWrap(true);message->hide();form->addRow(message);
        accept=new QPushButton;accept->setObjectName("equipment_source_apply");accept->setAutoDefault(false);form->addRow(accept);
        connect(path,&QLineEdit::textChanged,this,[this](const QString& f){
            QFileInfo file(f);
            if(!label->isModified())label->setText(file.completeBaseName().left(120));
            units->setCurrentIndex(units->findData(file.suffix().toLower()=="stl"?"mm":"m"));
        });
        connect(retain,&QCheckBox::toggled,this,[this]{hint();});
        connect(original,&QCheckBox::toggled,this,[this]{hint();});
        connect(accept,&QPushButton::clicked,this,[this]{if(apply)apply(external);});
        hide();
    }
    void hint(){
        scope->setText(external?(original->isChecked()?uiText("按原坐标放置，Z 轴向上。"):uiText("底面中心放在船长中部的设计水线上。")):
            (retain->isChecked()?uiText("复制所选控制面，原几何体保持不变。"):uiText("转换将移除所选控制面及孤立的边和点。可一次撤销。")));
    }
    void toggle(bool file){
        if(!isHidden()&&external==file){hide();return;}
        external=file;message->hide();
        form->setRowVisible(fileRow,file);form->setRowVisible(units,file);
        form->setRowVisible(original,file);form->setRowVisible(retain,!file);
        path->clear();label->setText(file?QString{}:uiText("设备"));
        retain->setChecked(true);original->setChecked(false);hint();
        accept->setText(uiText(file?"导入设备":"定义为设备"));show();
        auto* edit=file?path:label;edit->setFocus();edit->selectAll();
    }
    void warn(const QString& text){message->setText(text);message->show();}
    QString name()const{return label->text().trimmed();}
    bool keep()const{return retain->isChecked();}
    QJsonObject imported(const fs::ModelSnapshot& model,const QJsonObject& layout,int layer,const QString& id,const QString& type)const{
        const QFileInfo file(path->text().trimmed());
        const auto format=file.suffix().toLower();
        if(!file.isFile()||(format!="obj"&&format!="stl"))throw std::invalid_argument("请选择 OBJ 或 STL 文件。");
        fs::exchange::Options options;options.units=units->currentData().toString();
        // Keep OBJ polygons intact. Splitting a quad would put a visible
        // diagonal on the device in every projection.
        options.controlNet=format=="obj";options.inferObjCreases=false;
        options.objLayerMode=fs::exchange::ObjLayerMode::Single;
        const auto doc=fs::exchange::read(file.absoluteFilePath(),format,options);
        const auto& mesh=doc.model;
        fs::arr::EquipmentBuilder builder;
        const auto unit=options.units=="ft"?.3048:1.;
        QHash<fs::EntityId,fs::Vec3> coords;
        for(const auto& v:mesh.points)coords.insert(v.id,v.position);
        for(const auto& f:mesh.faces){
            builder.beginFace();
            for(auto i:f.points){
                const auto p=coords.value(i);
                builder.vertex(i,{p.x*unit,p.y*unit,p.z*unit});
            }
        }
        const auto m=fs::arr::metres(model);
        const fs::arr::EquipmentMesh::Point base{(model.minimum.x+model.maximum.x)*.5*m,0,model.waterlineZ*m};
        auto next=builder.finish(layout,id,type,name(),layer,original->isChecked()?nullptr:&base);
        fs::arr::checkEquipmentBudget(next);
        return fs::arr::validate(next);
    }
};
