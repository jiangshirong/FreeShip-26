// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "studio_ui.h"
#include "app/studio_theme.h"
#include "studio_motion.h"
#include "pdf_scale_inputs.h"
#include "ui_language.h"
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVariantAnimation>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>

// Draw in the export renderer's page coordinates. Only the display transform
// changes here; pagination, margins and geometry belong to the export path.
class PdfPagePreview final : public QWidget {
public:
    explicit PdfPagePreview(QWidget* parent=nullptr):QWidget(parent) {
        setObjectName("PdfFirstPagePreview");
        setMinimumSize(310,260);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setFocusPolicy(Qt::ClickFocus);
        animation_.setDuration(320);
        animation_.setStartValue(0.);animation_.setEndValue(1.);
        animation_.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&animation_,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){
            progress_=value.toDouble();update();
        });
        connect(&animation_,&QVariantAnimation::finished,this,[this]{previous_=QPixmap();update();});
    }
    using Paint=std::function<void(QPainter&,QSizeF,double)>;
    std::function<void()> onDoubleClick;

    void mirrorTo(PdfPagePreview* view) {
        mirror_=view;
        if(paint_)view->showPage(targetPaper_,targetFactor_,kind_,paint_);
    }

    void showPage(const QSizeF& paper,double factor,int pageKind,Paint paint) {
        if(!paper.isValid()||paper.isEmpty()||!std::isfinite(factor)||factor<=0)return;
        if(mirror_)mirror_->showPage(paper,factor,pageKind,paint);
        const bool first=!paint_;
        const bool changedKind=!first&&pageKind!=kind_;
        const bool same=!first&&paper==targetPaper_&&factor==targetFactor_&&!changedKind;
        if(same){paint_=std::move(paint);update();return;}
        QPixmap snapshot;
        if(changedKind&&isVisible())snapshot=grab();
        startPaper_=first?paper:currentPaper();startFactor_=first?factor:currentFactor();
        targetPaper_=paper;targetFactor_=factor;kind_=pageKind;paint_=std::move(paint);
        animation_.stop();previous_=std::move(snapshot);progress_=1.;
        if(!first&&isVisible()&&studio_motion::enabled())animation_.start();
        else previous_=QPixmap();
        update();
    }
    void clearPage() {
        if(mirror_)mirror_->clearPage();
        animation_.stop();previous_=QPixmap();paint_={};zoom_=1.;pan_={};update();
    }
    double currentFactor() const {return startFactor_*std::pow(targetFactor_/startFactor_,progress_);}
protected:
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if(event->button()!=Qt::LeftButton||!paint_||!onDoubleClick){
            QWidget::mouseDoubleClickEvent(event);
            return;
        }
        event->accept();
        onDoubleClick();
    }
    void mousePressEvent(QMouseEvent* event) override {
        if(!paint_||event->button()!=Qt::RightButton){
            QWidget::mousePressEvent(event);
            return;
        }
        dragPoint_=event->position();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if(!dragPoint_)return;
        pan_+=event->position()-*dragPoint_;
        dragPoint_=event->position();
        constrainPan();
        update();
        event->accept();
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if(event->button()!=Qt::RightButton||!dragPoint_){
            QWidget::mouseReleaseEvent(event);
            return;
        }
        dragPoint_.reset();
        unsetCursor();
        event->accept();
    }
    void hideEvent(QHideEvent* event) override {
        dragPoint_.reset();
        unsetCursor();
        QWidget::hideEvent(event);
    }
    void wheelEvent(QWheelEvent* event) override {
        if(!paint_){event->ignore();return;}
        const auto delta=event->angleDelta().y();
        const double steps=delta?delta/120.:event->pixelDelta().y()/40.;
        const double next=std::clamp(zoom_*std::pow(1.2,steps),.4,16.);
        const auto anchor=event->position()-previewArea().center();
        pan_=anchor+(pan_-anchor)*(next/zoom_);
        zoom_=next;
        constrainPan();
        update();
        event->accept();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::TextAntialiasing);
        p.setPen(QColor("#d8e2dc"));p.setBrush(QColor("#edf2ef"));
        p.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),8,8);
        if(!paint_)return;
        const QSizeF paper=currentPaper();
        const auto area=previewArea();
        auto page=QRectF(QPointF{},fittedSize(paper)*zoom_);
        page.moveCenter(area.center()+pan_);
        const double scale=page.width()/paper.width();
        p.setClipRect(area);
        p.fillRect(page.translated(2,3),QColor(32,58,46,27));p.fillRect(page,Qt::white);
        p.save();p.setClipRect(page,Qt::IntersectClip);p.translate(page.topLeft());p.scale(scale,scale);
        paint_(p,paper,currentFactor());p.restore();
        p.setBrush(Qt::NoBrush);p.setPen(QColor("#d3ddd7"));p.drawRect(page);
        if(!previous_.isNull()){p.setOpacity(1.-progress_);p.drawPixmap(QPoint(),previous_);}
    }
private:
    QRectF previewArea() const {return QRectF(rect()).adjusted(12,12,-12,-12);}
    QSizeF fittedSize(const QSizeF& paper) const {
        const auto area=previewArea();
        return paper*qMin(area.width()/paper.width(),area.height()/paper.height());
    }
    void constrainPan() {
        if(!paint_)return;
        const auto area=previewArea();
        const auto size=fittedSize(currentPaper())*zoom_;
        const auto limit=[](double viewport,double page){return (viewport+page)/2.-std::min({48.,viewport,page});};
        const double x=limit(area.width(),size.width()), y=limit(area.height(),size.height());
        pan_.setX(std::clamp(pan_.x(),-x,x));
        pan_.setY(std::clamp(pan_.y(),-y,y));
    }
    QSizeF currentPaper() const {return startPaper_*(1.-progress_)+targetPaper_*progress_;}
    QVariantAnimation animation_;
    QPixmap previous_;
    QSizeF startPaper_,targetPaper_;
    double startFactor_=1.,targetFactor_=1.,progress_=1.;
    int kind_=0;
    Paint paint_;
    QPointer<PdfPagePreview> mirror_;
    std::optional<QPointF> dragPoint_;
    QPointF pan_;
    double zoom_=1.;
};

class PdfExportDialog final : public QDialog {
public:
    enum class Navigation { Separate, SheetSidebar };
    explicit PdfExportDialog(QWidget* parent,Navigation nav=Navigation::Separate):QDialog(parent),preview(this),
        buttons(QDialogButtonBox::Ok,this) {
        setWindowIcon(studioFormatWindowIcon("PDF"));setProperty("studio_window_icon","format:PDF");
        resize(940,530);
        auto* box=new QVBoxLayout(this);
        auto* columns=new QHBoxLayout;box->addLayout(columns,1);
        auto* settings=new QVBoxLayout;columns->addLayout(settings);
        for(auto* form:{&pageOptions,&scaleOptions}){
            form->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
            form->setHorizontalSpacing(10);
            form->setVerticalSpacing(6);
        }
        const bool sidebar=nav==Navigation::SheetSidebar;
        pageDetail=new QLabel(this);pageDetail->setTextFormat(Qt::PlainText);
        columns->setSpacing(14);
        auto* right=previewColumn_=new QVBoxLayout;columns->addLayout(right,1);
        auto* head=new QHBoxLayout;
        if(sidebar){
            settings->addLayout(head);
            head->addWidget(pageDetail);head->addStretch();head->addWidget(&buttons);
        }else{
            right->addLayout(head);
            auto* heading=new QLabel(this);
            heading->setProperty("studio_content_role","section_heading");
            bindUiText(heading,"text","预览");
            head->addWidget(heading);head->addStretch();head->addWidget(pageDetail);
            box->addWidget(&buttons);
        }
        settings->addLayout(&pageOptions);
        divider=new QFrame(this);divider->setFrameShape(QFrame::HLine);
        setStudioStyle(divider,"color:#d8e2dc;");settings->addWidget(divider);
        settings->addLayout(&scaleOptions);
        auto* paperRow=new QHBoxLayout;
        paperRow->setSpacing(10);
        right->addLayout(paperRow,1);
        pageList.setObjectName("PdfPreviewPages");
        pageList.setAccessibleName(uiText("页码"));
        pageList.setEditTriggers(QAbstractItemView::NoEditTriggers);
        pageList.setSelectionMode(QAbstractItemView::SingleSelection);
        pageList.setSelectionBehavior(QAbstractItemView::SelectRows);
        pageList.verticalHeader()->hide();
        pageList.horizontalHeader()->setStretchLastSection(true);
        pageList.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        pageList.setFixedWidth(82);
        if(sidebar){
            divider->hide();
            settings->addWidget(&pageList,1);
        }else{
            settings->addStretch();
            paperRow->addWidget(&pageList);
        }
        paperRow->addWidget(&preview,1);
        preview.onDoubleClick=[this]{openExpandedPreview();};
        buttons.button(QDialogButtonBox::Ok)->setText(uiText("确定"));
        connect(&buttons,&QDialogButtonBox::accepted,this,&QDialog::accept);
    }
    void addScale(QWidget* fields) {
        divider->setVisible(pageOptions.rowCount()>0);
        scaleOptions.addRow(uiText("出图比例"),fields);
        scaleFields_=fields;
        qApp->installEventFilter(this);
    }
    void setPageDimensions(const QSizeF& millimetres) {
        pageDetail->setText(millimetres.isValid()?QStringLiteral("%1 × %2 mm")
            .arg(locale().toString(millimetres.width(),'f',1),locale().toString(millimetres.height(),'f',1)):QString());
    }
    void addPreviewFooter(QWidget* widget){previewColumn_->addWidget(widget);}
    int previewPage() const {return std::max(pageList.currentRow(),0);}
    void setPageCount(int count,const QStringList& stations={},int selected=-1) {
        const int page=selected<0?previewPage():selected;
        const QSignalBlocker guard(&pageList);
        pageList.setColumnCount(stations.isEmpty()?1:2);
        pageList.setHorizontalHeaderLabels({uiText("页码"),uiText("横剖站")});
        if(pageList.rowCount()!=count||stationLabels_!=stations) {
            pageList.setRowCount(count);
            for(int i=0;i<count;++i) {
                auto* number=new QTableWidgetItem(locale().toString(i+1));
                number->setTextAlignment(Qt::AlignCenter);
                pageList.setItem(i,0,number);
                if(!stations.isEmpty())pageList.setItem(i,1,new QTableWidgetItem(stations.at(i)));
            }
            stationLabels_=stations;
        }
        const QFontMetrics header(pageList.horizontalHeader()->font());
        const QFontMetrics body(pageList.font());
        const int pageWidth=std::max(header.horizontalAdvance(uiText("页码")),
                                     body.horizontalAdvance(QStringLiteral("500")))+16;
        int stationWidth=0;
        if(!stations.isEmpty()) {
            stationWidth=header.horizontalAdvance(uiText("横剖站"));
            for(const auto& label:stations)stationWidth=std::max(stationWidth,body.horizontalAdvance(label));
            stationWidth+=16;
        }
        pageList.setColumnWidth(0,pageWidth);
        pageList.setFixedWidth(pageWidth+stationWidth+
            pageList.style()->pixelMetric(QStyle::PM_ScrollBarExtent)+4);
        if(count>0)pageList.setCurrentCell(std::clamp(page,0,count-1),0);
    }
    QPushButton* confirm() const {return buttons.button(QDialogButtonBox::Ok);}
    QFormLayout pageOptions,scaleOptions;
    PdfPagePreview preview;
    QDialogButtonBox buttons;
    QTableWidget pageList;
protected:
    bool eventFilter(QObject* object,QEvent* event) override {
        if(scaleFields_&&event->type()==QEvent::MouseButtonPress){
            auto* focus=QApplication::focusWidget();
            const auto* target=qobject_cast<QWidget*>(object);
            if(focus&&scaleFields_->isAncestorOf(focus)&&target&&target->window()==this&&
                target!=scaleFields_&&!scaleFields_->isAncestorOf(target))
                focus->clearFocus();
        }
        return QDialog::eventFilter(object,event);
    }
    void done(int result) override {
        if(expanded_)expanded_->close();
        QDialog::done(result);
    }
private:
    void openExpandedPreview() {
        if(expanded_&&expanded_->isVisible()){
            expanded_->raise();
            expanded_->activateWindow();
            return;
        }
        auto* dialog=new QDialog(this);
        expanded_=dialog;
        dialog->setObjectName("PdfExpandedPreview");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
        dialog->setWindowIcon(windowIcon());
        dialog->setProperty("studio_window_icon","format:PDF");
        bindUiText(dialog,"windowTitle","预览");
        auto* layout=new QVBoxLayout(dialog);
        auto* canvas=new PdfPagePreview(dialog);
        canvas->setObjectName("PdfExpandedPreviewCanvas");
        canvas->onDoubleClick=[dialog]{dialog->close();};
        layout->addWidget(canvas);
        preview.mirrorTo(canvas);
        const QRect area=screen()->availableGeometry();
        const QSize size=area.size()*.75;
        dialog->setGeometry(QRect(area.center()-QPoint(size.width()/2,size.height()/2),size));
        showStudioDialog(*dialog);
    }

    QStringList stationLabels_;
    QPointer<QWidget> scaleFields_;
    QPointer<QDialog> expanded_;
    QVBoxLayout* previewColumn_;
    QFrame* divider;
    QLabel* pageDetail;
};
