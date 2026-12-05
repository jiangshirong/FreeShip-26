#include "lines_pdf.h"
#include "lines_reference.h"
#include "pdf_scale_inputs.h"
#include "pdf_export_dialog.h"
#include "core/paper_tiles.h"
#include "scene.h"
#include "studio_ui.h"
#include "ui_language.h"
#include "studio_sliding_choice.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QPushButton>
#include <algorithm>
#include <cmath>
#include <optional>

namespace {
constexpr double pointsPerMm=72./25.4;
constexpr double margin=10*pointsPerMm;
constexpr double footerHeight=14;
QRectF tilesArea(QSizeF paperMm){
    return {10,20,paperMm.width()-20,paperMm.height()-42};
}
std::optional<Scene> bodyplan(const Scene& full) {
    if(full.bodyplanViews.size()!=full.primitives.size())return {};
    Scene output;
    double right=0;
    for(int view:{1,2}){
        QVector<Primitive> primitives;
        QRectF bounds;
        bool first=true;
        for(qsizetype i=0;i<full.primitives.size();++i){
            if(full.bodyplanViews.at(i)!=view)continue;
            const auto& primitive=full.primitives.at(i);
            for(auto point:primitive.points){
                if(first){bounds=QRectF(point,point);first=false;}
                bounds.setCoords(std::min(bounds.left(),point.x()),std::min(bounds.top(),point.y()),
                                 std::max(bounds.right(),point.x()),std::max(bounds.bottom(),point.y()));
            }
            primitives.append(primitive);
        }
        if(primitives.isEmpty())continue;
        const double dx=right-bounds.left();
        for(auto& primitive:primitives){
            for(auto& point:primitive.points)point.rx()+=dx;
            output.primitives.append(std::move(primitive));
        }
        bounds.translate(dx,0);
        const double gap=std::max(.05,std::max(bounds.width(),bounds.height())*.12);
        Primitive label;label.kind=3;label.pixels=12;
        label.text=view==1?uiText("艉部"):uiText("艏部");
        label.points.append(QPointF(bounds.center().x(),bounds.bottom()+gap*.35));
        output.primitives.append(label);
        bounds.setBottom(label.points.front().y());
        output.bounds=output.bounds.isValid()?output.bounds.united(bounds):bounds;
        right=bounds.right()+gap;
    }
    if(!output.bounds.isValid())return {};
    output.compile();
    return output;
}
struct Label { QPointF anchor; QString text; QColor ink; QSizeF size; bool numeric; };
struct Sheet {
    QRectF bounds;
    QSizeF labelSpace{0,0};
    QVector<Label> labels;
    QFont font;

    explicit Sheet(const Scene& scene):bounds(scene.bounds){
        font.setFamily("Arial");font.setPixelSize(9);
        const QFontMetricsF metrics(font);
        auto include=[&](QPointF point){
            bounds.setCoords(std::min(bounds.left(),point.x()),std::min(bounds.top(),point.y()),
                             std::max(bounds.right(),point.x()),std::max(bounds.bottom(),point.y()));
        };
        for(const auto& batch:scene.batches){include(batch.bounds.topLeft());include(batch.bounds.bottomRight());}
        for(int index:scene.labels){
            const auto& item=scene.primitives[index];
            const auto text=linesReferenceText(item.text,uiText("基线 %1"),uiText("中心线"));
            if(text.isEmpty())continue;
            include(item.points[0]);
            const QSizeF extent(metrics.horizontalAdvance(text)+2,metrics.height()+2);
            labelSpace=labelSpace.expandedTo(extent);
            labels.append({item.points[0],text,legacyColor(item.color),extent,
                           text.front().isDigit()||text.front()=='-'||text.front()=='+'});
        }
    }
    double fit(QSizeF paper)const{
        return std::min((paper.width()-2*margin-labelSpace.width())/bounds.width(),
                        (paper.height()-2*margin-footerHeight-labelSpace.height())/bounds.height());
    }
    fs::paper::Tiles tiles(QSizeF paperMm,double scale)const{
        return {tilesArea(paperMm),(bounds.size()*scale+labelSpace)/pointsPerMm};
    }
    void paint(QPainter& p,const Scene& scene,QSizeF paper,QSizeF paperMm,double scale,bool fill,
               const QString& caption,int page)const{
        const bool single=scale<=fit(paper);
        const auto layout=tiles(paperMm,scale);
        const int column=single?0:page%layout.columns,row=single?0:page/layout.columns;
        const QRectF area=QTransform::fromScale(pointsPerMm,pointsPerMm).mapRect(layout.ink);
        const QPointF center((paper.width()-labelSpace.width())/2,(paper.height()-footerHeight-labelSpace.height())/2);
        const QPointF topLeft=single?center-QPointF(bounds.width(),bounds.height())*scale/2:
            area.topLeft()-layout.offset(column,row)*pointsPerMm;
        const QTransform project(scale,0,0,-scale,topLeft.x()-scale*bounds.left(),topLeft.y()+scale*bounds.bottom());
        if(!single){
            p.save();p.scale(pointsPerMm,pointsPerMm);
            fs::paper::trimAndAlign(p,layout,column,row,paperMm);
            p.restore();
        }
        p.save();
        if(!single)p.setClipRect(area,Qt::IntersectClip);
        p.save();p.setTransform(project,true);
        for(const auto& batch:scene.batches){
            if(batch.fill&&!fill)continue;
            if(!single&&!project.mapRect(batch.bounds).adjusted(-1,-1,1,1).intersects(area))continue;
            if(batch.fill){p.setPen(Qt::NoPen);p.setBrush(batch.color);}
            else {p.setBrush(Qt::NoBrush);p.setPen(QPen(batch.color,.5/scale));}
            p.drawPath(batch.path);
        }
        p.restore();p.setFont(font);
        QVector<QRectF> occupied;
        for(bool numeric:{false,true})for(const auto& label:labels){
            if(label.numeric!=numeric)continue;
            const QRectF box(project.map(label.anchor),label.size);
            if(std::any_of(occupied.cbegin(),occupied.cend(),[&](const QRectF& other){return box.intersects(other);}))continue;
            occupied.append(box);p.setPen(label.ink);
            p.drawText(box,Qt::AlignLeft|Qt::AlignTop|Qt::TextSingleLine,label.text);
        }
        p.restore();
        p.setFont(font);
        p.setPen(Qt::black);
        const auto footer=single?caption:caption+QStringLiteral("    %1 / %2").arg(page+1).arg(layout.count());
        p.drawText(QRectF(margin,paper.height()-margin-footerHeight,paper.width()-2*margin,footerHeight),
                   Qt::AlignRight|Qt::AlignVCenter,footer);
        p.save();p.scale(pointsPerMm,pointsPerMm);
        fs::paper::ruler(p,{10,paperMm.height()-7});
        p.restore();
    }
};
}

QString exportLinesPdf(QWidget* parent,const Scene& scene,bool imperial,bool fill,const QString& suggestedPath){
    const Sheet fullSheet(scene);
    const bool canChooseBody=scene.bodyplanViews.contains(char(1))||scene.bodyplanViews.contains(char(2));
    std::optional<Scene> body;
    std::optional<Sheet> bodySheet;
    const double pointsPerUnit=(imperial?304.8:1000.)*pointsPerMm;
    PdfExportDialog options(parent);options.setObjectName("LinesPdfSettings");
    options.setWindowTitle(QString(uiText("型线图"))+" · PDF");
    StudioOptionButtons paper;
    StudioOptionButtons content;
    content.setObjectName("LinesPdfContent");
    const auto drawing=[&]() -> const Scene& {return content.currentIndex()==1&&body?*body:scene;};
    const auto sheet=[&]() -> const Sheet& {return content.currentIndex()==1&&bodySheet?*bodySheet:fullSheet;};
    if(canChooseBody){
        addUiItems(&content,{QStringLiteral("完整型线图"),QStringLiteral("艏艉横剖图")});
        options.pageOptions.addRow(uiText("图纸内容"),&content);
    }
    PdfScaleInputs scale(QStringLiteral("LinesPdf"));
    paper.setObjectName("LinesPdfPaper");
    for(auto id:{QPageSize::A4,QPageSize::A3,QPageSize::A2,QPageSize::A1,QPageSize::A0}){
        QPageSize page(id);auto mm=page.size(QPageSize::Millimeter).transposed();
        paper.addItem(page.key(),int(id));
        paper.setItemData(paper.count()-1,QString("%1 × %2 mm").arg(mm.width()).arg(mm.height()),Qt::ToolTipRole);
    }
    options.pageOptions.addRow(uiText("纸张样式"),&paper);options.addScale(&scale);
    auto pageLayout=[&]{return QPageLayout(QPageSize(QPageSize::PageSizeId(paper.currentData().toInt())),
                                           QPageLayout::Landscape,QMarginsF(),QPageLayout::Point);};
    const auto pageFit=[&]{return sheet().fit(pageLayout().fullRect(QPageLayout::Point).size());};
    const auto factor=[&]{return options.fit.isChecked()?pageFit():pointsPerUnit*scale.numerator.value()/scale.denominator.value();};
    const auto caption=[&]{return options.fit.isChecked()?QString(uiText("适合单页")):
        QStringLiteral("%1 : %2").arg(scale.numerator.value(),0,'g',15).arg(scale.denominator.value(),0,'g',15);};
    const auto defaultDenominator=[&]{
        const double fit=pageFit();
        return fit>0?int(std::clamp(std::ceil(pointsPerUnit/fit),1.,double(PdfScaleInputs::maximum)))
                    :PdfScaleInputs::maximum;
    };
    int suggestedDenominator=defaultDenominator();
    scale.denominator.setValue(suggestedDenominator);
    StudioMessage scaleWarning(StudioMessageRole::Warning);
    scaleWarning.setMessage(uiText("当前比例超过 500 页，请调小比例。"),StudioMessageRole::Warning);
    options.scaleOptions.addRow(&scaleWarning);
    QLabel pages;pages.setObjectName("LinesPdfPageCount");
    options.scaleOptions.addRow(uiText("页数"),&pages);
    const auto count=[&](double k){
        return k<=pageFit()?1:sheet().tiles(pageLayout().fullRect(QPageLayout::Millimeter).size(),k).count();
    };
    const auto validate=[&]{
        const auto page=pageLayout();
        const auto size=page.fullRect(QPageLayout::Point).size();
        const auto mm=page.fullRect(QPageLayout::Millimeter).size();
        options.setPageDimensions(mm);
        const auto drawingScale=factor();
        const int total=count(drawingScale);
        const bool valid=drawingScale>0&&total<=fs::paper::maximumPages;
        options.scaleOptions.setRowVisible(&scaleWarning,!valid);
        options.confirm()->setEnabled(valid);
        options.setPageCount(valid?total:0);
        pages.setText(valid?options.locale().toString(total):QStringLiteral("—"));
        if(!valid){options.preview.clearPage();return;}
        scale.showFitRatio(options.fit.isChecked(),pointsPerUnit/drawingScale);
        const auto title=content.currentIndex()==1?QString(uiText("艏艉横剖图")):QString(uiText("型线图"));
        const auto text=title+QStringLiteral("    ")+caption();
        const auto index=options.pageNumber.value()-1;
        options.preview.showPage(size,drawingScale,content.currentIndex(),[&,text,mm,index](QPainter& p,QSizeF page,double k){
            sheet().paint(p,drawing(),page,mm,k,fill,text,index);
        });
    };
    QObject::connect(&paper,&QComboBox::currentIndexChanged,&options,[&]{
        const bool usingDefault=scale.numerator.value()==1&&scale.denominator.value()==suggestedDenominator;
        suggestedDenominator=defaultDenominator();
        if(usingDefault)scale.denominator.setValue(suggestedDenominator);
        validate();
    });
    QObject::connect(&content,&QComboBox::currentIndexChanged,&options,[&]{
        if(content.currentIndex()==1&&!body){
            body=bodyplan(scene);
            if(body)bodySheet.emplace(*body);
            else {content.setCurrentIndex(0);return;}
        }
        const bool usingDefault=scale.numerator.value()==1&&scale.denominator.value()==suggestedDenominator;
        suggestedDenominator=defaultDenominator();
        if(usingDefault)scale.denominator.setValue(suggestedDenominator);
        options.pageNumber.setValue(1);
        validate();
    });
    QObject::connect(&scale.numerator,&QDoubleSpinBox::valueChanged,&options,validate);
    QObject::connect(&scale.denominator,&QDoubleSpinBox::valueChanged,&options,validate);
    QObject::connect(&options.fit,&QCheckBox::toggled,&options,validate);
    QObject::connect(&options.pageNumber,&QSpinBox::valueChanged,&options,validate);
    validate();
    if(runStudioDialog(options)!=QDialog::Accepted)return {};
    auto path=studioSaveFile(parent,options.windowTitle(),suggestedPath,"PDF (*.pdf)");
    if(path.isEmpty())return {};
    if(QFileInfo(path).suffix().isEmpty())path+=".pdf";
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly))return QString(uiText("无法写入文件："))+file.errorString();
    {
        QPdfWriter pdf(&file);pdf.setResolution(720);
        const auto page=pageLayout();
        if(!pdf.setPageLayout(page))return uiText("无法设置 PDF 纸张尺寸。");
        const auto size=page.fullRect(QPageLayout::Point).size();
        const auto mm=page.fullRect(QPageLayout::Millimeter).size();
        const double drawingScale=factor();
        const int total=count(drawingScale);
        if(total>fs::paper::maximumPages)return uiText("当前比例超过 500 页，请调小比例。");
        QPainter painter;
        if(!painter.begin(&pdf))return uiText("无法写入 PDF 页面。");
        const auto title=content.currentIndex()==1?QString(uiText("艏艉横剖图")):QString(uiText("型线图"));
        for(int index=0;index<total;++index){
            if(index&&!pdf.newPage())return uiText("无法创建下一页。");
            painter.save();painter.scale(pdf.resolution()/72.,pdf.resolution()/72.);
            sheet().paint(painter,drawing(),size,mm,drawingScale,fill,title+QStringLiteral("    ")+caption(),index);
            painter.restore();
        }
        if(!painter.end())return uiText("无法写入 PDF 页面。");
    }
    if(!file.commit())return QString(uiText("无法写入文件："))+file.errorString();
    return {};
}
