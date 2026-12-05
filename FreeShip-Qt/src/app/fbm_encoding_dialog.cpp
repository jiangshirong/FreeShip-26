// SPDX-License-Identifier: GPL-2.0-or-later
#include "fbm_encoding_dialog.h"
#include "document/fbm_codec.h"
#include "document/fbm_encoding_detector.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLinearGradient>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>
#include <stdexcept>
#include <utility>

namespace {
QString title(const QString& encoding){
    if(encoding=="cp1251")return uiText("西里尔文（Windows-1251）");
    if(encoding=="cp1252")return uiText("西欧（Windows-1252）");
    if(encoding=="cp936")return uiText("简体中文（GBK）");
    return "UTF-8";
}
QIcon scriptIcon(const QString& encoding){
    const bool cyrillic=encoding=="cp1251", western=encoding=="cp1252", chinese=encoding=="cp936";
    const QColor light(cyrillic?"#f3e9fa":western?"#e4f0e7":chinese?"#f9ebde":"#e7effb");
    const QColor shade(cyrillic?"#e6d4f3":western?"#d0e6d7":chinese?"#f2d9c4":"#d2e4f6");
    const QColor ink(cyrillic?"#74488f":western?"#305b46":chinese?"#905032":"#365e91");
    QIcon icon;
    for(const int size:{32,64,96}){
        QPixmap image(size,size);image.fill(Qt::transparent);
        QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(size/32.0,size/32.0);
        QLinearGradient gradient(0,0,28,30);gradient.setColorAt(0,light);gradient.setColorAt(1,shade);
        painter.setBrush(gradient);painter.setPen(QPen(ink.lighter(190),0.6));
        painter.drawRoundedRect(QRectF(1.5,1.5,29,29),7,7);
        painter.setBrush(Qt::NoBrush);painter.setPen(QPen(ink,1.45,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        if(cyrillic){
            painter.drawLine(QPointF(16,8),QPointF(16,24));
            painter.drawPolyline(QList<QPointF>{{8,9},{13,16},{8,23}});
            painter.drawPolyline(QList<QPointF>{{24,9},{19,16},{24,23}});
            painter.drawLine(QPointF(13,16),QPointF(19,16));
        }else if(western){
            painter.drawPolyline(QList<QPointF>{{22,10},{22,8.5},{11,8.5},{11,23.5},{22,23.5},{22,21.5}});
            painter.drawLine(QPointF(11,16),QPointF(19.5,16));
            painter.drawLine(QPointF(19.5,14.5),QPointF(19.5,17.5));
            painter.drawLine(QPointF(8.5,8.5),QPointF(11,8.5));
            painter.drawLine(QPointF(8.5,23.5),QPointF(11,23.5));
        }else if(chinese){
            painter.drawRoundedRect(QRectF(8,11,16,10),1,1);
            painter.drawLine(QPointF(16,7.5),QPointF(16,24.5));
        }else{
            painter.drawEllipse(QRectF(7,7,18,18));
            painter.drawEllipse(QRectF(12,7,8,18));
            painter.drawLine(QPointF(7,16),QPointF(25,16));
        }
        painter.end();image.setDevicePixelRatio(size/32.0);icon.addPixmap(image);
    }
    return icon;
}
struct Scan {
    fs::document::FbmEncodingAssessment assessment;
    fs::ModelFileVersion version;
    const char* error=nullptr;
};
void analyze(const QString& path,Scan& result){
    try{
        result.version.path=fs::modelFilePath(path);
        QFile file(result.version.path);
        if(!QFileInfo(file).isFile()||!file.open(QIODevice::ReadOnly)){
            result.error="无法完整读取船模文件。";
            return;
        }
        const auto size=file.size();
        if(size>fs::document::Fbm::MaximumBytes){
            result.error="FBM exceeds the 512 MiB document limit";
            return;
        }
        if(size<0){
            result.error="无法完整读取船模文件。";
            return;
        }
        const auto bytes=file.read(size+1);
        if(file.error()!=QFile::NoError||!file.atEnd()||bytes.size()!=size){
            result.error="无法完整读取船模文件。";
            return;
        }
        result.assessment=fs::document::assessFbmEncoding(bytes);
        result.version={result.version.path,true,bytes.size(),QCryptographicHash::hash(bytes,QCryptographicHash::Sha256)};
    }catch(const std::exception& error){
        qWarning().noquote()<<QString::fromUtf8(error.what());
        result.error="无法读取船模文字。";
    }
}
enum ItemData { EncodingRole=Qt::UserRole, PreviewRole, IdentifiedRole, AnnotationRole, UnavailableReasonRole };
}

FbmEncodingDialog::FbmEncodingDialog(const QString& path,QWidget* parent):QDialog(parent){
    setObjectName("FbmEncodingDialog");
    bindUiText(this,"windowTitle","选择船模文字编码");
    setWindowIcon(studioFormatWindowIcon("FBM",true));
    setProperty("studio_window_icon","format:FBM");
    setProperty("fbm_path",path);
    resize(720,350);

    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(20,16,20,16);layout->setSpacing(10);
    auto* filename=new QLabel(QFileInfo(path).fileName(),this);
    filename->setProperty("ui_user_text",true);
    filename->setTextFormat(Qt::PlainText);filename->setWordWrap(true);filename->setToolTip(path);
    auto font=filename->font();font.setBold(true);font.setPointSizeF(font.pointSizeF()+1);filename->setFont(font);
    layout->addWidget(filename);
    auto* columns=new QHBoxLayout;
    columns->setSpacing(14);layout->addLayout(columns,1);

    auto* optionsBox=new QVBoxLayout;
    auto* encodingLabel=new QLabel(this);
    bindUiText(encodingLabel,"text","文字编码");
    optionsBox->addWidget(encodingLabel);
    choices_=new QListWidget(this);
    choices_->setObjectName("FbmEncodingChoices");choices_->setIconSize({32,32});
    choices_->setSpacing(3);choices_->setMinimumWidth(265);choices_->setUniformItemSizes(true);
    choices_->setWordWrap(true);choices_->setTextElideMode(Qt::ElideNone);
    optionsBox->addWidget(choices_,1);columns->addLayout(optionsBox,1);
    auto* previewBox=new QVBoxLayout;
    auto* previewLabel=new QLabel(this);
    bindUiText(previewLabel,"text","文字预览");
    previewBox->addWidget(previewLabel);
    preview_=new QPlainTextEdit(this);preview_->setObjectName("FbmEncodingPreview");
    preview_->setProperty("ui_user_text",true);
    preview_->setReadOnly(true);
    previewBox->addWidget(preview_,1);columns->addLayout(previewBox,1);

    auto* controls=new QHBoxLayout;
    status_=new StudioMessage(StudioMessageRole::Feedback,{},this);
    status_->setObjectName("FbmEncodingStatus");
    auto statusPolicy=status_->sizePolicy();
    statusPolicy.setRetainSizeWhenHidden(true);status_->setSizePolicy(statusPolicy);
    status_->setWordWrap(true);controls->addWidget(status_,1);
    open_=new QPushButton(studioIcon("OpenFile"),{},this);
    bindUiText(open_,"text","打开");
    open_->setObjectName("FbmEncodingOpen");open_->setDefault(true);open_->setEnabled(false);
    controls->addWidget(open_);layout->addLayout(controls);
    connect(open_,&QPushButton::clicked,this,&QDialog::accept);
    connect(choices_,&QListWidget::currentRowChanged,this,[this]{updatePreview();});
    connect(choices_,&QListWidget::itemDoubleClicked,this,[this]{if(open_->isEnabled())accept();});
    refreshText();
    bindUiRefresh(this,[this]{refreshText();});

    const auto result=std::make_shared<Scan>();
    auto* thread=QThread::create([path,result]{analyze(path,*result);});
    connect(thread,&QThread::finished,thread,&QObject::deleteLater);
    connect(thread,&QThread::finished,this,[this,result]{
        scanning_=false;
        if(result->error){
            statusSource_=result->error;
            warning_=true;
            refreshText();
            if(auto done=std::exchange(onScanned,{}))done();
            return;
        }
        version_=result->version;
        const auto& assessment=result->assessment;
        if(assessment.declared)automaticEncoding_=assessment.identified;
        else if(assessment.equivalent)
            for(const auto& choice:assessment.choices)if(choice.available){
                automaticEncoding_=choice.encoding;
                break;
            }
        int first=-1;
        for(const auto& choice:assessment.choices){
            const bool identified=choice.encoding==assessment.identified;
            auto* row=new QListWidgetItem(scriptIcon(choice.encoding),{},choices_);
            row->setSizeHint({0,42});
            row->setData(EncodingRole,choice.encoding);
            row->setData(PreviewRole,choice.preview.join("\n"));
            row->setData(IdentifiedRole,identified);
            if(identified)row->setData(AnnotationRole,QStringLiteral("（自动识别）"));
            else if(assessment.equivalent&&choice.available&&choice.encoding=="utf-8")
                row->setData(AnnotationRole,QStringLiteral("（推荐）"));
            if(choice.available){
                if(first<0)first=choices_->row(row);
            }else{
                row->setFlags(row->flags()&~(Qt::ItemIsEnabled|Qt::ItemIsSelectable));
                row->setData(UnavailableReasonRole,assessment.declared&&choice.encoding!="utf-8"
                    ?QStringLiteral("此文件已标记为 UTF-8。"):QStringLiteral("此编码无法读取文件中的文字。"));
            }
        }
        if(first>=0&&(assessment.equivalent||!assessment.identified.isEmpty()))choices_->setCurrentRow(first);
        else choices_->setCurrentRow(-1);
        warning_=first<0;
        if(warning_)statusSource_="无法用可选编码读取船模文字。";
        else if(assessment.equivalent)statusSource_="可用编码的文字预览相同。";
        else if(assessment.identified.isEmpty())statusSource_="请选择编码并核对文字预览。";
        else statusSource_=nullptr;
        refreshText();
        updatePreview();
        if(open_->isEnabled())choices_->setFocus();
        else preview_->setFocus();
        if(auto done=std::exchange(onScanned,{}))done();
    });
    thread->start();
}
QString FbmEncodingDialog::encoding()const{
    const auto* item=choices_->currentItem();
    return item && item->flags().testFlag(Qt::ItemIsEnabled)?item->data(EncodingRole).toString():QString{};
}
void FbmEncodingDialog::refreshText(){
    for(int i=0;i<choices_->count();++i){
        auto* item=choices_->item(i);
        auto label=title(item->data(EncodingRole).toString());
        if(const auto annotation=item->data(AnnotationRole).toString();!annotation.isEmpty())
            label+=uiText(annotation);
        item->setText(label);
        const auto reason=item->data(UnavailableReasonRole).toString();
        item->setToolTip(reason.isEmpty()?label:uiText(reason));
    }
    if(statusSource_)status_->setMessage(uiText(statusSource_),warning_?StudioMessageRole::Warning:StudioMessageRole::Feedback,scanning_);
    else status_->hide();
}
void FbmEncodingDialog::updatePreview(){
    const bool valid=!encoding().isEmpty();
    open_->setEnabled(valid);
    preview_->setPlainText(valid?choices_->currentItem()->data(PreviewRole).toString():QString{});
}
