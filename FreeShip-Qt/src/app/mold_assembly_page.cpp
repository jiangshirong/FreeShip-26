// SPDX-License-Identifier: GPL-2.0-or-later
#include "mold_assembly_page.h"
#include "spreadsheet_transfer.h"
#include "studio_motion.h"
#include "studio_numeric.h"
#include "studio_row_actions.h"
#include "studio_table.h"
#include "studio_ui.h"
#include "ui_language.h"

#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLineEdit>
#include <QPainter>
#include <QPdfWriter>
#include <QPointer>
#include <QPromise>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTabWidget>
#include <QThreadPool>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
using fs::mold::Assembly;
using fs::mold::AssemblyError;

QString number(double value) { return QLocale().toString(value,'f',3); }
QString supportId(int index) { return QStringLiteral("S%1").arg(index+1,2,10,QChar('0')); }
QString railId(int rail) { return rail == 0 ? QStringLiteral("L01") : QStringLiteral("L02"); }
QString holeId(int index) { return QStringLiteral("H%1").arg(index+1,2,10,QChar('0')); }

struct Joint {
    QString support, rail;
    double x, y, z;
    QString id() const { return support+QStringLiteral("–")+rail; }
};

Joint frameJoint(const Assembly& assembly,int row) {
    const int rail = row%2;
    return {supportId(row/2),railId(rail),assembly.supports[row/2].x,
            (rail ? 0.5 : -0.5)*assembly.parameters.railSpacing,assembly.parameters.baseZ};
}

struct JointHole {
    QPointF offset;
    double diameter;
};

class JointHoleEditor final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget* createEditor(QWidget* parent,const QStyleOptionViewItem&,const QModelIndex&) const override {
        auto* editor = new QDoubleSpinBox(parent);
        editor->setDecimals(3);
        editor->setRange(-100000,100000);
        editor->setKeyboardTracking(false);
        return editor;
    }
};

QList<JointHole> jointHoles(const QTableWidget& table) {
    QList<JointHole> holes;
    for (int row = 0; row < table.rowCount(); ++row)
        holes.append({{table.item(row,1)->data(Qt::EditRole).toDouble(),
                       table.item(row,2)->data(Qt::EditRole).toDouble()},
                      table.item(row,3)->data(Qt::EditRole).toDouble()});
    return holes;
}

struct Part {
    QString id, name;
    int count;
    QVariant x, length;
    double width, height;
    QVariant thickness;
};

QList<Part> frameParts(const Assembly& assembly) {
    QList<Part> parts;
    for (int i = 0; i < assembly.supports.size(); ++i) {
        const auto& support = assembly.supports[i];
        const auto bounds = support.cut.outline.boundingRect();
        parts.append({supportId(i),uiText("横撑"),1,support.x,{},bounds.width(),bounds.height(),
                      assembly.parameters.supportThickness});
    }
    parts.append({QStringLiteral("L01 / L02"),uiText("纵梁"),2,{},assembly.endX-assembly.startX,
                  assembly.parameters.railWidth,assembly.parameters.railDepth,{}});
    return parts;
}

QString assemblyMessage(const Assembly& assembly) {
    const auto station = [&] { return number(assembly.parameters.stations.at(assembly.problemSupport)); };
    switch (assembly.error) {
    case AssemblyError::None: return uiText("横撑与纵梁的几何布置已检查。");
    case AssemblyError::TooFewStations: return uiText("至少勾选两个横撑站位。");
    case AssemblyError::InvalidDimensions: return uiText("纵梁中心距须大于单根纵梁的宽度。");
    case AssemblyError::OverlappingSupports:
        return QString(uiText("X = %1 mm 处的横撑与前一横撑相碰。")).arg(station());
    case AssemblyError::InvalidSupport:
        if (assembly.supports.last().cut.error == fs::mold::SupportError::BaseTooHigh)
            return QString(uiText("X = %1 mm 处的底边高于或碰到模背。")).arg(station());
        return QString(uiText("X = %1 mm 处无法生成横撑轮廓。")).arg(station());
    case AssemblyError::UnseatedRail:
        return QString(uiText("X = %1 mm 处的横撑底边盖不住两根纵梁。")).arg(station());
    case AssemblyError::RailInterference: return uiText("纵梁顶面碰到或高于模背。请降低底边 Z。");
    case AssemblyError::Canceled: return {};
    case AssemblyError::CalculationFailed: return uiText("无法完成背架布置检查。");
    }
    return {};
}

void paintLayout(QPainter& painter,const QRectF& area,const Assembly& assembly,const QPalette& palette) {
    const auto& params = assembly.parameters;
    const auto ink = palette.color(QPalette::Text);
    auto supportFill = palette.color(QPalette::Highlight);
    supportFill.setAlpha(78);
    const QColor railFill = palette.color(QPalette::Midlight);
    const double centerY = params.railSpacing/2;
    const double bottomZ = params.baseZ-params.railDepth;
    const double length = assembly.endX-assembly.startX;
    QRectF transverse;
    for (const auto& station : assembly.supports) transverse = transverse.united(station.cut.outline.boundingRect());
    const double lineHeight = painter.fontMetrics().height()+4;
    const double sideHeight = transverse.bottom()-bottomZ;
    const double availableHeight = area.height()-4*lineHeight-20;
    if (availableHeight <= 0 || area.width() <= 24) return;
    const double scale = std::min((area.width()-24)/length,availableHeight/(transverse.width()+sideHeight));
    const double spareHeight = availableHeight-(transverse.width()+sideHeight)*scale;
    const qreal x0 = area.center().x()-length*scale/2;
    const auto xAt = [&](double x) { return x0+(x-assembly.startX)*scale; };
    const auto yAt = [&](double y) { return area.top()+lineHeight+5+(transverse.right()-y)*scale; };
    const double sideTitleY = area.top()+2*lineHeight+10+transverse.width()*scale+spareHeight/2;
    const auto zAt = [&](double z) { return sideTitleY+lineHeight+5+(transverse.bottom()-z)*scale; };
    painter.setPen(ink);
    painter.drawText(QRectF(area.left(),area.top(),area.width(),lineHeight), Qt::AlignLeft | Qt::AlignVCenter,uiText("俯视图 · X/Y"));
    painter.drawText(QRectF(area.left(),sideTitleY,area.width(),lineHeight), Qt::AlignLeft | Qt::AlignVCenter,uiText("侧视图 · X/Z"));
    painter.setBrush(railFill);
    for (const double y : {-centerY,centerY})
        painter.drawRect(QRectF(x0,yAt(y+params.railWidth/2),length*scale,params.railWidth*scale));
    painter.drawRect(QRectF(x0,zAt(params.baseZ),length*scale,params.railDepth*scale));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(palette.color(QPalette::Mid),1,Qt::DashLine));
    if (transverse.left() <= 0 && transverse.right() >= 0)
        painter.drawLine(QPointF(x0,yAt(0)),QPointF(xAt(assembly.endX),yAt(0)));
    painter.setPen(ink);
    painter.setBrush(supportFill);
    qreal lastLabel = area.left()-100;
    const qreal planBottom = yAt(transverse.left());
    for (int i = 0; i < assembly.supports.size(); ++i) {
        const auto& station = assembly.supports[i];
        const auto bounds = station.cut.outline.boundingRect();
        const double left = xAt(station.x-params.supportThickness/2);
        const double thickness = params.supportThickness*scale;
        painter.drawRect(QRectF(left,yAt(bounds.right()),thickness,bounds.width()*scale));
        painter.drawRect(QRectF(left,zAt(bounds.bottom()),thickness,bounds.height()*scale));
        for (const double y : {-centerY,centerY})
            painter.drawEllipse(QPointF(xAt(station.x),yAt(y)),2,2);
        const QString id = supportId(i);
        const qreal labelWidth = painter.fontMetrics().horizontalAdvance(id)+6;
        const qreal labelX = std::clamp(xAt(station.x)-labelWidth/2,area.left(),area.right()-labelWidth);
        if (labelX > lastLabel+3) {
            painter.drawLine(QPointF(xAt(station.x),yAt(bounds.left())),QPointF(xAt(station.x),planBottom+3));
            painter.drawText(QRectF(labelX,planBottom+3,labelWidth,lineHeight),Qt::AlignCenter,id);
            lastLabel = labelX+labelWidth;
        }
    }
    painter.setBrush(Qt::NoBrush);
    for (int rail = 0; rail < 2; ++rail) {
        const auto joint = frameJoint(assembly,rail);
        const auto y = yAt(joint.y);
        const double end = xAt(assembly.endX);
        painter.drawLine(QPointF(end,y),QPointF(end+10,y));
        const double labelLeft = std::min(end+13,area.right()-38);
        const double labelTop = rail ? y-lineHeight : y;
        painter.drawText(QRectF(labelLeft,labelTop,38,lineHeight),Qt::AlignLeft | Qt::AlignVCenter,joint.rail);
    }
}

QString railSchedule(const Assembly& assembly) {
    const auto& p = assembly.parameters;
    return QString(uiText("纵梁 2 根 · 每根 %1 × %2 × %3 mm · 中心距 %4 mm"))
        .arg(number(assembly.endX-assembly.startX),number(p.railWidth),number(p.railDepth),number(p.railSpacing));
}

bool writeDrawing(const QString& path,const QString& name,const Assembly& assembly) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    bool ok = false;
    {
        QPdfWriter pdf(&file);
        pdf.setResolution(144);
        pdf.setPageLayout(QPageLayout(QPageSize(QPageSize::A4),QPageLayout::Landscape,QMarginsF(10,10,10,10)));
        pdf.setTitle(uiText("模具背架装配图"));
        QPainter painter(&pdf);
        if (!painter.isActive()) return false;
        const auto page = pdf.pageLayout().paintRectPixels(pdf.resolution());
        const double scale = page.width()/1000.;
        const double pageHeight = page.height()/scale;
        const auto regular = painter.font();
        auto font = regular;
        const auto drawText = [&](QRectF box,const QString& value,int pixels,bool bold = false,
                                  Qt::Alignment horizontal = Qt::AlignLeft) {
            font.setPixelSize(pixels);
            font.setBold(bold);
            painter.setFont(font);
            painter.drawText(box,Qt::AlignVCenter | horizontal,value);
        };
        QPalette paper;
        paper.setColor(QPalette::Text,QColor("#17353c"));
        paper.setColor(QPalette::Highlight,QColor("#00887a"));
        paper.setColor(QPalette::Midlight,QColor("#e3e8ec"));
        paper.setColor(QPalette::Mid,QColor("#6e7880"));
        const QStringList headers{uiText("横撑"),uiText("站位 X"),uiText("与前站中心距"),
                                  uiText("Y 最小"),uiText("Y 最大"),uiText("高度")};
        const double widths[]{95,180,200,175,175,175};
        qsizetype next = 0;
        ok = true;
        int pageNumber = 1;
        do {
            painter.save();
            painter.scale(scale,scale);
            painter.setPen(paper.color(QPalette::Text));
            drawText({0,0,820,36},uiText("模具背架装配图"),27,true);
            drawText({865,0,135,36},QString(uiText("第 %1 页")).arg(pageNumber),15);
            drawText({0,38,1000,26},painter.fontMetrics().elidedText(name,Qt::ElideRight,990),17);
            double tableTop = 72;
            if (pageNumber == 1) {
                font.setPixelSize(15);
                font.setBold(false);
                painter.setFont(font);
                paintLayout(painter,{12,72,976,289},assembly,paper);
                const auto& p = assembly.parameters;
                drawText({0,364,1000,26},railSchedule(assembly),16);
                drawText({0,391,1000,26},
                    QString(uiText("纵梁端点 X %1 / %2 mm · 纵梁底面 Z %3 mm · 横撑底边 Z %4 mm"))
                    .arg(number(assembly.startX),number(assembly.endX),number(p.baseZ-p.railDepth),number(p.baseZ)),16);
                drawText({0,418,1000,26},
                    QString(uiText("横撑板厚 %1 mm · 纵梁中心 Y ±%2 mm · 尺寸以标注为准"))
                    .arg(number(p.supportThickness),number(p.railSpacing/2)),16);
                tableTop = 456;
            }
            drawText({0,tableTop,1000,23},uiText("横撑定位与尺寸（mm）"),16,true);
            auto row = [&](double y,const QStringList& cells,bool heading) {
                if (heading) painter.fillRect(QRectF(0,y,1000,24),QColor("#dcece9"));
                else {
                    painter.setPen(QColor("#cad9d8"));
                    painter.drawLine(QPointF(0,y+24),QPointF(1000,y+24));
                    painter.setPen(paper.color(QPalette::Text));
                }
                double x = 0;
                for (int i=0;i<cells.size();++i) {
                    drawText({x+7,y,widths[i]-14,24},cells[i],15,heading,
                             i ? Qt::AlignRight : Qt::AlignLeft);
                    x += widths[i];
                }
            };
            row(tableTop+24,headers,true);
            double y = tableTop+48;
            while (next < assembly.supports.size() && y+24 <= pageHeight-28) {
                const auto& support = assembly.supports[next];
                const auto bounds = support.cut.outline.boundingRect();
                row(y,{supportId(int(next)),number(support.x),
                       next ? number(support.x-assembly.supports[next-1].x) : QStringLiteral("—"),
                       number(bounds.left()),number(bounds.right()),number(bounds.height())},false);
                ++next;
                y += 24;
            }
            drawText({0,pageHeight-24,1000,24},uiText("接点号由横撑和纵梁件号组成，例如 S01–L01。"),14);
            painter.restore();
            ++pageNumber;
            if (next < assembly.supports.size()) ok = pdf.newPage();
        } while (ok && next < assembly.supports.size());
        ok = painter.end() && ok;
    }
    return ok && file.commit();
}

void paintContactSheet(QPainter& painter,const QRect& page,const QString& name,quint64 revision,
                       const Assembly& assembly,int index) {
    constexpr double width = 1000;
    const double scale = page.width()/width;
    const double height = page.height()/scale;
    painter.resetTransform();
    painter.scale(scale,scale);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor ink("#17353c"), muted("#4c646d"), rule("#c5d5d6");
    const std::array<QColor,2> colors{QColor("#00796e"),QColor("#a14819")};
    const auto text = [&](QRectF box,const QString& value,int size = 15,bool bold = false,
                          Qt::Alignment align = Qt::AlignLeft,bool wrap = false) {
        auto font = painter.font();
        font.setPixelSize(size);
        font.setBold(bold);
        painter.setFont(font);
        painter.setPen(ink);
        const auto shown = wrap ? value : painter.fontMetrics().elidedText(value,Qt::ElideRight,int(box.width()));
        const int flags = int(align) | (wrap ? int(Qt::AlignTop) | int(Qt::TextWordWrap) : int(Qt::AlignVCenter));
        painter.drawText(box,flags,shown);
    };
    const auto line = [&](QPointF from,QPointF to,const QColor& color,double weight = 1,
                          Qt::PenStyle style = Qt::SolidLine) {
        painter.setPen(QPen(color,weight,style));
        painter.drawLine(from,to);
    };
    const auto& support = assembly.supports[index];
    const auto& outline = support.cut.outline;
    const auto& parameters = assembly.parameters;
    const auto id = supportId(index);
    const auto faceX = [&](int side) { return support.x+(side ? 1 : -1)*parameters.supportThickness/2; };
    text({0,0,770,41},uiText("横撑接触边详图"),30,true);
    text({785,0,215,41},id,30,true,Qt::AlignRight);
    text({0,43,670,24},name,16,true);
    text({675,43,325,24},QString(uiText("船模修订 %1 · %2 / %3 页")).arg(revision).arg(index+1).arg(assembly.supports.size()),
         15,false,Qt::AlignRight);
    text({0,72,1000,24},QString(uiText("站中心 X %1 mm · 横撑板厚 %2 mm · 底边 Z %3 mm"))
         .arg(number(support.x),number(parameters.supportThickness),number(parameters.baseZ)),17);
    line({0,106},{1000,106},rule);

    text({0,115,620,26},uiText("站中心轮廓 · Y/Z"),18,true);
    const QRectF outlineBox(48,149,552,146);
    const auto bounds = outline.boundingRect();
    const double contourScale = std::min(outlineBox.width()/bounds.width(),outlineBox.height()/bounds.height());
    const auto contourPoint = [&](QPointF yz) {
        return QPointF(outlineBox.center().x()+(yz.x()-bounds.center().x())*contourScale,
                       outlineBox.center().y()-(yz.y()-bounds.center().y())*contourScale);
    };
    QPolygonF contour;
    for (const auto& point : outline) contour.append(contourPoint(point));
    painter.setPen(QPen(ink,1.4));
    painter.setBrush(Qt::NoBrush);
    painter.drawPolyline(contour);
    const auto datum = contourPoint({0,parameters.baseZ});
    if (bounds.left() <= 0 && bounds.right() >= 0) {
        line(datum+QPointF(0,-15),datum+QPointF(0,10),muted,1,Qt::DashLine);
        text({datum.x()-45,datum.y()+11,90,23},QStringLiteral("Y = 0"),14,false,Qt::AlignHCenter);
    }
    text({0,314,616,25},uiText("板厚两侧偏差 · ΔZ（mm）"),18,true);
    const QRectF graph(84,361,516,163);
    const double extent = std::max({.01,support.fit[0].gap.z,support.fit[1].gap.z,
                                   -support.fit[0].interference.z,-support.fit[1].interference.z});
    const auto graphPoint = [&](double y,double dz) {
        return QPointF(graph.left()+(y-bounds.left())*graph.width()/bounds.width(),
                       graph.center().y()-.45*graph.height()*dz/extent);
    };
    for (double z : {extent,0.,-extent}) {
        const double y = graphPoint(bounds.left(),z).y();
        line({graph.left(),y},{graph.right(),y},z == 0 ? muted : rule,1,z == 0 ? Qt::DashLine : Qt::SolidLine);
        text({0,y-10,76,20},number(z),14,false,Qt::AlignRight);
    }
    for (int i = 0; i <= 4; ++i) {
        const double y = bounds.left()+i*bounds.width()/4;
        const double x = graphPoint(y,0).x();
        line({x,graph.top()},{x,graph.bottom()},rule);
        text({x-53,graph.bottom()+3,106,19},number(std::abs(y) < .0005 ? 0. : y),14,false,Qt::AlignHCenter);
    }
    text({245,549,248,20},uiText("横向位置 Y（mm）"),14,false,Qt::AlignHCenter);

    text({639,115,361,26},uiText("半板厚内的最大偏差（mm）"),18,true);
    const std::array<QString,3> heading{QStringLiteral("X"),QStringLiteral("Y"),QStringLiteral("ΔZ")};
    for (int side = 0; side < 2; ++side) {
        const auto& fit = support.fit[side];
        const auto sideId = side ? QStringLiteral("B") : QStringLiteral("A");
        const auto style = side ? Qt::DashLine : Qt::SolidLine;
        const double top = 149+side*120;
        line({640,top+11},{667,top+11},colors[side],2.3,style);
        text({675,top,325,22},QString(uiText("%1 · 板面 X %2 · %3"))
             .arg(sideId,number(faceX(side)),uiText(fit.limitedCoverage ? "部分覆盖" : "完整覆盖")),15,true);
        for (int col = 0; col < 3; ++col)
            text({742.+col*86,top+24,80,21},heading[col],14,false,Qt::AlignRight);
        line({639,top+45},{1000,top+45},rule);
        int row = 0;
        for (const auto& peak : {fit.interference,fit.gap}) {
            const double y = top+46+row*23;
            text({640,y,103,23},uiText(row == 0 ? "干涉" : "间隙"));
            const bool exists = peak.z != 0;
            const auto dash = QStringLiteral("—");
            text({742,y,80,23},exists ? number(peak.x) : dash,14,false,Qt::AlignRight);
            text({828,y,80,23},exists ? number(peak.y) : dash,14,false,Qt::AlignRight);
            text({914,y,80,23},exists && peak.z > 0 ? '+'+number(peak.z) : number(peak.z),14,false,Qt::AlignRight);
            ++row;
        }
        QPolygonF curve;
        for (const auto& point : fit.faceDeviation) curve.append(graphPoint(point.x(),point.y()));
        painter.setPen(QPen(colors[side],2.3,style));
        painter.drawPolyline(curve);
        for (const auto& peak : {fit.interference,fit.gap}) {
            if (peak.z == 0) continue;
            painter.setPen(QPen(colors[side],1.8));
            painter.setBrush(peak.z < 0 ? QBrush(colors[side]) : QBrush(Qt::white));
            painter.drawEllipse(graphPoint(peak.y,peak.z),4,4);
        }
    }

    text({639,391,361,25},uiText("试件复测"),18,true);
    text({639,420,361,56},uiText("按横撑板厚制作局部试件。以站中心定位，分别在图列 X、Y 处检查接触和间隙。"),15,
         false,Qt::AlignLeft,true);
    text({639,484,361,22},uiText("试件编号"));
    line({718,507},{994,507},rule);
    text({639,520,361,22},uiText("修削量／垫片厚度与复测结果"));
    line({640,560},{994,560},rule);
    line({640,587},{994,587},rule);
    text({0,574,618,46},uiText("实心点为最大干涉，空心点为最大间隙。点可落在板厚内部。零线以下核对修削量，零线以上核对垫片厚度。"),15,
         false,Qt::AlignLeft,true);
    line({0,height-57},{1000,height-57},rule);
    text({0,height-49,1000,44},uiText("以标注尺寸为准。部分覆盖处仅列有模背的范围。加工余量、承载及连接方式需结合实物复核。"),
         15,false,Qt::AlignLeft,true);
}

bool writeContactSheets(const QString& path,const QString& name,quint64 revision,const Assembly& assembly) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    bool ok = false;
    {
        QPdfWriter pdf(&file);
        pdf.setResolution(144);
        pdf.setPageLayout(QPageLayout(QPageSize(QPageSize::A4),QPageLayout::Landscape,QMarginsF(10,10,10,10),
                                      QPageLayout::Millimeter));
        pdf.setTitle(uiText("横撑接触边详图"));
        QPainter painter(&pdf);
        if (!painter.isActive()) return false;
        const auto page = pdf.pageLayout().paintRectPixels(pdf.resolution());
        ok = true;
        for (int index = 0; ok && index < assembly.supports.size(); ++index) {
            if (index) ok = pdf.newPage();
            if (ok) paintContactSheet(painter,page,name,revision,assembly,index);
        }
        ok = painter.end() && ok;
    }
    return ok && file.commit();
}
}

void paintJoint(QPainter& painter,const QRectF& area,const Assembly& assembly,const Joint& joint,
                const QList<JointHole>& holes,const QPalette& palette) {
    const auto& p = assembly.parameters;
    const QRectF inset = area.adjusted(28,16,-28,-16);
    if (inset.width() <= 0 || inset.height() <= 0) return;
    const double scale = std::min(inset.width()/(2*p.supportThickness),inset.height()/(2*p.railWidth));
    const double halfX = p.supportThickness*scale/2;
    const double halfY = p.railWidth*scale/2;
    const QPointF center = inset.center();
    const QRectF cross(center-QPointF(halfX,halfY),center+QPointF(halfX,halfY));
    const auto ink = palette.color(QPalette::Text);
    const auto accent = palette.color(QPalette::Highlight);
    painter.save();
    painter.setClipRect(area);
    painter.setPen(QPen(ink,1));
    painter.setBrush(palette.color(QPalette::Midlight));
    const double railLeft = std::max(inset.left(),center.x()+(assembly.startX-joint.x)*scale);
    const double railRight = std::min(inset.right(),center.x()+(assembly.endX-joint.x)*scale);
    painter.drawRect(QRectF(QPointF(railLeft,cross.top()),QPointF(railRight,cross.bottom())));
    auto fill = accent;
    fill.setAlpha(78);
    painter.setBrush(fill);
    painter.drawRect(QRectF(QPointF(cross.left(),inset.top()),QPointF(cross.right(),inset.bottom())));
    painter.setPen(QPen(ink,1,Qt::DashLine));
    painter.drawLine(QPointF(inset.left(),center.y()),QPointF(inset.right(),center.y()));
    painter.drawLine(QPointF(center.x(),inset.bottom()),QPointF(center.x(),inset.top()));
    painter.setPen(ink);
    painter.drawText(QRectF(inset.right()-30,center.y()-24,28,21),Qt::AlignRight,QStringLiteral("+X"));
    painter.drawText(QRectF(cross.right()+5,inset.top(),38,21),Qt::AlignLeft,QStringLiteral("+Y"));
    painter.drawText(QRectF(railLeft+4,cross.top()+2,44,21),Qt::AlignLeft,joint.rail);
    painter.drawText(QRectF(cross.left()-48,inset.bottom()-22,44,21),Qt::AlignRight,joint.support);
    painter.setBrush(Qt::NoBrush);
    painter.drawLine(center-QPointF(4,0),center+QPointF(4,0));
    painter.drawLine(center-QPointF(0,4),center+QPointF(0,4));
    painter.setPen(QPen(accent,1.5));
    painter.setBrush(palette.color(QPalette::Base));
    for (const auto& hole : holes) {
        const QPointF point = center+QPointF(hole.offset.x(),-hole.offset.y())*scale;
        painter.drawEllipse(point,hole.diameter*scale/2,hole.diameter*scale/2);
    }
    painter.restore();
}

constexpr auto jointExportLabel = "导出横撑与纵梁连接详图";

bool writeJointSheets(const QString& path,const QString& name,quint64 revision,const Assembly& assembly,
                      const QString& method,const QList<JointHole>& holes,const spreadsheet::Rows& hardware) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    bool ok = true;
    {
        QPdfWriter pdf(&file);
        pdf.setResolution(144);
        pdf.setPageLayout(QPageLayout(QPageSize(QPageSize::A4),QPageLayout::Landscape,QMarginsF(10,10,10,10)));
        pdf.setTitle(uiText("横撑与纵梁连接详图"));
        QPainter painter(&pdf);
        if (!painter.isActive()) return false;
        const auto page = pdf.pageLayout().paintRectPixels(pdf.resolution());
        const double scale = page.width()/1000.;
        const double height = page.height()/scale;
        const QColor ink("#17353c");
        const auto regular = painter.font();
        QPalette paper;
        paper.setColor(QPalette::Text,ink);
        paper.setColor(QPalette::Base,Qt::white);
        paper.setColor(QPalette::Highlight,QColor("#00887a"));
        paper.setColor(QPalette::Midlight,QColor("#e3e8ec"));
        int pageNumber = 0;
        const auto text = [&](QRectF box,const QString& value,int pixels,bool bold = false) {
            auto font = regular;
            font.setPixelSize(pixels);
            font.setBold(bold);
            painter.setFont(font);
            painter.setPen(ink);
            painter.drawText(box,Qt::AlignLeft | Qt::AlignVCenter,value);
        };
        for (int i = 0; ok && i < 2*assembly.supports.size(); ++i) {
            const auto joint = frameJoint(assembly,i);
            const auto& p = assembly.parameters;
            QStringList lines;
            for (int h = 0; h < holes.size(); ++h) {
                const auto& hole = holes[h];
                lines.append(QStringLiteral("%1   X %2   Y %3   Ø %4")
                    .arg(holeId(h),number(joint.x+hole.offset.x()),number(joint.y+hole.offset.y()),number(hole.diameter)));
            }
            for (int part = 1; part < hardware.size(); ++part) {
                const auto& row = hardware[part];
                lines.append(QString(uiText("%1 · 每处 %2 件")).arg(row[0].toString(),row[2].toString()));
                if (!row[1].toString().trimmed().isEmpty()) lines.append(row[1].toString());
            }
            int next = 0;
            do {
                if (pageNumber && !(ok = pdf.newPage())) break;
                painter.save();
                painter.scale(scale,scale);
                text({0,0,835,38},uiText("横撑与纵梁连接详图"),27,true);
                text({870,0,130,38},QString(uiText("第 %1 页")).arg(++pageNumber),16);
                text({0,43,680,26},painter.fontMetrics().elidedText(name,Qt::ElideRight,625),17);
                text({690,43,310,26},QString(uiText("文档修订号 %1")).arg(revision),16);
                text({0,81,300,33},joint.id(),25,true);
                text({0,117,560,26},QStringLiteral("X %1   Y %2   Z %3 mm")
                    .arg(number(joint.x),number(joint.y),number(joint.z)),18);
                text({0,146,545,24},uiText("俯视图 · 从 +Z 观察"),16,true);
                text({570,81,430,34},uiText("连接做法"),19,true);
                auto font = regular;
                font.setPixelSize(16);
                painter.setFont(font);
                painter.setPen(ink);
                painter.drawText(QRectF(570,116,430,94),Qt::AlignTop | Qt::TextWrapAnywhere,
                                 method.isEmpty() ? QString(uiText("待填写")) : method);
                text({570,218,430,25},uiText("竖向孔位（mm）与连接件"),16,true);
                paintJoint(painter,{0,166,545,276},assembly,joint,holes,paper);
                text({0,447,555,24},QString(uiText("横撑板厚 %1 mm · 纵梁宽度 %2 mm"))
                    .arg(number(p.supportThickness),number(p.railWidth)),15);
                text({0,477,555,24},QString(uiText("纵梁起点至接点 %1 mm · 纵梁高 %2 mm"))
                    .arg(number(joint.x-assembly.startX),number(p.railDepth)),15);
                double y = 248;
                font.setPixelSize(15);
                painter.setFont(font);
                for (; next < lines.size() && y+24 <= height-78; ++next) {
                    constexpr int flags = Qt::AlignLeft | Qt::AlignTop | Qt::TextWrapAnywhere;
                    const auto box = QRectF(570,y,430,height-78-y);
                    const auto extent = painter.boundingRect(box,flags,lines[next]);
                    if (extent.height() > box.height() && y > 248) break;
                    painter.save();
                    painter.setClipRect(box);
                    painter.drawText(box,flags,lines[next]);
                    painter.restore();
                    y += std::max(24.,extent.height()+4);
                }
                text({0,height-66,1000,26},uiText("质检记录填写接点号、实测偏差、处理及复检结果。"),15);
                text({0,height-35,1000,26},uiText("尺寸以标注为准。施工前复核工艺、孔深、边距及承载。"),14);
                painter.restore();
            } while (next < lines.size());
        }
        ok = painter.end() && ok;
    }
    return ok && file.commit();
}
class MoldAssemblyView final : public QWidget {
public:
    explicit MoldAssemblyView(QWidget* parent) : QWidget(parent) { setMinimumSize(230,200); }
    std::shared_ptr<const Assembly> assembly;
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(),palette().base());
        if (!assembly || assembly->error != AssemblyError::None) return;
        painter.setRenderHint(QPainter::Antialiasing);
        paintLayout(painter,QRectF(rect()).adjusted(12,8,-12,-54),*assembly,palette());
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QRectF(8,height()-50,width()-16,46),Qt::AlignCenter|Qt::TextWordWrap,railSchedule(*assembly));
    }
};

class MoldSupportFitView final : public QWidget {
public:
    explicit MoldSupportFitView(QWidget* parent) : QWidget(parent) { setMinimumSize(230,180); }
    std::shared_ptr<const Assembly> assembly;
    int station = -1;
    int side = 0;
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(),palette().base());
        painter.setRenderHint(QPainter::Antialiasing);
        const auto ink = palette().color(QPalette::Text);
        painter.setPen(ink);
        if (!assembly || station < 0) {
            painter.drawText(rect().adjusted(12,10,-12,-10),Qt::AlignCenter|Qt::TextWordWrap,
                             uiText("选择一个已计算的横撑站位。"));
            return;
        }
        const auto& support = assembly->supports[station];
        const auto& fit = support.fit[side];
        const auto& outline = support.cut.outline;
        const double lowY = outline.first().x();
        const double highY = outline[support.cut.contactPoints-1].x();
        const double extent = std::max({0.001,-fit.interference.z,fit.gap.z})*1.12;
        const QRectF graph = QRectF(rect()).adjusted(78,50,-25,-47);
        if (!graph.isValid()) return;
        const auto screen = [&](double y,double dz) {
            return QPointF(graph.left()+(y-lowY)*graph.width()/(highY-lowY),
                            graph.center().y()-dz*graph.height()/(2*extent));
        };
        const double faceX = support.x+(side ? 1 : -1)*assembly->parameters.supportThickness/2;
        painter.drawText(QRectF(8,3,width()-16,30),Qt::AlignCenter,
            QString(uiText("%1 · 板面 X = %2 mm")).arg(supportId(station),number(faceX)));
        painter.drawText(QRectF(8,30,width()-16,20),Qt::AlignHCenter|Qt::AlignTop,
                         uiText("Z 向偏差（mm）"));
        const auto grid = palette().color(QPalette::Midlight);
        for (double z : {-extent/1.12,0.0,extent/1.12}) {
            const double py = screen(lowY,z).y();
            painter.setPen(QPen(grid,1,z == 0 ? Qt::DashLine : Qt::SolidLine));
            painter.drawLine(QPointF(graph.left(),py),QPointF(graph.right(),py));
            painter.setPen(ink);
            painter.drawText(QRectF(2,py-11,graph.left()-8,22),Qt::AlignRight|Qt::AlignVCenter,number(z));
        }
        painter.setPen(ink);
        painter.drawText(QRectF(0,graph.bottom()+2,width(),24),Qt::AlignCenter,uiText("横向位置 Y（mm）"));
        painter.drawText(QRectF(graph.left(),graph.bottom()+24,graph.width(),20),Qt::AlignLeft,number(lowY));
        painter.drawText(QRectF(graph.left(),graph.bottom()+24,graph.width(),20),Qt::AlignRight,number(highY));
        painter.setPen(QPen(palette().color(QPalette::Highlight),2));
        QPolygonF curve;
        for (const auto& point : fit.faceDeviation) curve.append(screen(point.x(),point.y()));
        painter.drawPolyline(curve);
        const auto mark = [&](const fs::mold::FitDeviation& peak) {
            if (std::abs(peak.z) < 1e-6) return;
            const auto pos = screen(peak.y,peak.z);
            painter.setPen(QPen(ink,1.5,Qt::DotLine));
            painter.drawLine(pos,screen(peak.y,0));
            painter.setPen(QPen(ink,1.5));
            painter.setBrush(peak.z < 0 ? QBrush(ink) : palette().base());
            painter.drawEllipse(pos,4,4);
        };
        mark(fit.interference);
        mark(fit.gap);
    }
};

class MoldJointView final : public QWidget {
public:
    explicit MoldJointView(QWidget* parent) : QWidget(parent) { setMinimumHeight(180); }
    std::shared_ptr<const Assembly> assembly;
    std::optional<Joint> selected;
    QList<JointHole> holes;
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(),palette().brush(QPalette::Base));
        if (!assembly || !selected) return;
        painter.setRenderHint(QPainter::Antialiasing);
        paintJoint(painter,rect(),*assembly,*selected,holes,palette());
    }
};

MoldAssemblyPage::MoldAssemblyPage(QDoubleSpinBox* sharedBase,StudioMessage* message,QWidget* parent)
    : QWidget(parent), message_(message) {
    auto* layout = new QVBoxLayout(this);
    auto* columns = new QHBoxLayout;
    layout->addLayout(columns,1);
    auto* controls = new QWidget(this);
    auto* inputs = new QVBoxLayout(controls);
    inputs->setContentsMargins(0,0,0,0);
    auto* form = new QFormLayout;
    inputs->addLayout(form);
    auto numberInput = [&](const char* id,const char* caption,double minimum,double maximum,double value) {
        auto* spin = new QDoubleSpinBox(controls);
        spin->setObjectName(id);
        spin->setDecimals(3);
        spin->setRange(minimum,maximum);
        spin->setValue(value);
        spin->setSuffix(" mm");
        spin->setKeyboardTracking(false);
        auto* label = new QLabel(controls);
        bindUiText(label,"text",caption);
        label->setBuddy(spin);
        form->addRow(label,spin);
        return spin;
    };
    base_ = numberInput("MoldAssemblyBase","底边 Z",sharedBase->minimum(),sharedBase->maximum(),sharedBase->value());
    thickness_ = numberInput("MoldAssemblyThickness","横撑板厚",.001,1000,18);
    spacing_ = numberInput("MoldAssemblyRailSpacing","纵梁中心距",.001,100000,300);
    width_ = numberInput("MoldAssemblyRailWidth","纵梁宽度",.001,10000,40);
    depth_ = numberInput("MoldAssemblyRailDepth","纵梁高度",.001,10000,60);
    bindUiText(base_,"toolTip","横撑底边与纵梁顶面共用标高。");
    configureStudioNumericForms(controls);
    stations_ = new QTableWidget(0,3,controls);
    stations_->setObjectName("MoldAssemblyStations");
    stations_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    stations_->verticalHeader()->hide();
    stations_->setProperty("studio_first_column_control_width",
                           stations_->style()->pixelMetric(QStyle::PM_IndicatorWidth,nullptr,stations_)+8);
    configureStudioDataTable(stations_);
    inputs->addWidget(stations_,1);
    columns->addWidget(controls);
    resultTabs_ = new QTabWidget(this);
    resultTabs_->setObjectName("MoldAssemblyResults");
    view_ = new MoldAssemblyView(resultTabs_);
    resultTabs_->addTab(view_,{});
    resultTabs_->addTab(makeMaterialsPage(),{});
    auto* fitPage = new QWidget(resultTabs_);
    auto* fitLayout = new QHBoxLayout(fitPage);
    auto* graphColumn = new QVBoxLayout;
    fitLayout->addLayout(graphColumn,3);
    fitTable_ = new QTableWidget(2,4,fitPage);
    fitTable_->setObjectName("MoldSupportFitSides");
    fitTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fitTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    fitTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    fitTable_->verticalHeader()->hide();
    configureStudioResultTable(fitTable_);
    fitTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    fitTable_->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    fitView_ = new MoldSupportFitView(fitPage);
    fitView_->setObjectName("MoldSupportFitView");
    graphColumn->addWidget(fitView_,1);
    auto* fitLegend = new QLabel(fitPage);
    fitLegend->setWordWrap(true);
    bindUiText(fitLegend,"text","曲线为板面的偏差。实心点标出半板厚内的最大干涉，空心点标出最大间隙。");
    graphColumn->addWidget(fitLegend);
    auto* readings = new QVBoxLayout;
    auto* readingTitle = new QLabel(fitPage);
    bindUiText(readingTitle,"text","板面读数");
    readings->addWidget(readingTitle);
    readings->addWidget(fitTable_);
    readings->addStretch();
    fitLayout->addLayout(readings,2);
    resultTabs_->addTab(fitPage,{});
    jointPage_ = makeJointPage();
    resultTabs_->addTab(jointPage_,{});
    studio_motion::installTabs(resultTabs_);
    columns->addWidget(resultTabs_,1);
    auto* actions = new QHBoxLayout;
    actions->addStretch();
    export_ = new QPushButton(this);
    export_->setObjectName("MoldAssemblyExport");
    export_->setEnabled(false);
    actions->addWidget(export_);
    exportMaterials_ = new QPushButton(this);
    exportMaterials_->setObjectName("MoldMaterialsExport");
    exportMaterials_->setEnabled(false);
    actions->addWidget(exportMaterials_);
    layout->addLayout(actions);
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(120);
    connect(debounce_,&QTimer::timeout,this,&MoldAssemblyPage::calculate);
    connect(base_,&QDoubleSpinBox::valueChanged,sharedBase,&QDoubleSpinBox::setValue);
    connect(sharedBase,&QDoubleSpinBox::valueChanged,base_,&QDoubleSpinBox::setValue);
    for (auto* field : {base_,thickness_,spacing_,width_,depth_})
        connect(field,&QDoubleSpinBox::valueChanged,this,&MoldAssemblyPage::schedule);
    connect(stations_,&QTableWidget::itemChanged,this,[this](auto*) { schedule(); });
    connect(stations_,&QTableWidget::currentCellChanged,this,[this] { refreshFit(); });
    connect(fitTable_,&QTableWidget::currentCellChanged,this,[this] {
        fitView_->side = std::max(0,fitTable_->currentRow());
        fitView_->update();
    });
    connect(resultTabs_,&QTabWidget::currentChanged,this,[this] { refreshDrawingButton(); });
    connect(export_,&QPushButton::clicked,this,&MoldAssemblyPage::saveDrawing);
    connect(exportMaterials_,&QPushButton::clicked,this,&MoldAssemblyPage::saveMaterials);
}

MoldAssemblyPage::~MoldAssemblyPage() { if (task_) *task_ = true; }

void MoldAssemblyPage::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    if (active_ && result_) showResult();
    else if (active_) schedule();
}

void MoldAssemblyPage::setSource(std::shared_ptr<const fs::mold::Result> source,const QString& modelName,quint64 revision) {
    modelName_ = modelName;
    revision_ = revision;
    if (source_ == source) return;
    source_ = std::move(source);
    schedule();
}

void MoldAssemblyPage::setStations(const QList<double>& stations,bool sameDocument) {
    originalStations_ = stations;
    if (!sameDocument) {
        customStations_.clear();
        const QSignalBlocker blocker(stations_);
        stations_->setRowCount(0);
        connectors_->clearRowButtons();
        connectors_->setRowCount(0);
        jointHoles_->clearRowButtons();
        jointHoles_->setRowCount(0);
        jointMethod_->clear();
        jointView_->selected.reset();
    }
    updateStations();
}

void MoldAssemblyPage::includeStation(double x) {
    if (!originalStations_.contains(x) && !customStations_.contains(x)) {
        customStations_.append(x);
        updateStations();
    }
    for (int row = 0; row < stations_->rowCount(); ++row) {
        if (stations_->item(row,1)->data(Qt::UserRole).toDouble() != x) continue;
        stations_->item(row,0)->setCheckState(Qt::Checked);
        stations_->scrollToItem(stations_->item(row,0));
        break;
    }
}

void MoldAssemblyPage::updateStations() {
    const QSignalBlocker blocker(stations_);
    QSet<double> checked;
    for (int row = 0; row < stations_->rowCount(); ++row)
        if (stations_->item(row,0)->checkState() == Qt::Checked)
            checked.insert(stations_->item(row,1)->data(Qt::UserRole).toDouble());
    auto positions = originalStations_+customStations_;
    std::sort(positions.begin(),positions.end());
    positions.erase(std::unique(positions.begin(),positions.end()),positions.end());
    stations_->setRowCount(0);
    stations_->setRowCount(positions.size());
    for (int row = 0; row < positions.size(); ++row) {
        auto* check = new QTableWidgetItem;
        check->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsUserCheckable);
        check->setCheckState(checked.contains(positions[row]) ? Qt::Checked : Qt::Unchecked);
        stations_->setItem(row,0,check);
        for (int col : {1,2}) {
            auto* cell = new QTableWidgetItem;
            cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            stations_->setItem(row,col,cell);
        }
        stations_->item(row,1)->setData(Qt::UserRole,positions[row]);
        stations_->item(row,1)->setText(number(positions[row]));
    }
    schedule();
}

void MoldAssemblyPage::refreshLanguage() {
    stations_->setHorizontalHeaderLabels({uiText("横撑"),uiText("X（mm）"),uiText("站距（mm）")});
    refreshDrawingButton();
    setStudioFormatButton(exportMaterials_,"xlsx",uiText("导出背架材料清单"));
    resultTabs_->setTabText(0,uiText("装配预览"));
    resultTabs_->setTabText(1,uiText("材料清单"));
    resultTabs_->setTabText(2,uiText("板厚贴合"));
    resultTabs_->setTabText(3,uiText("连接详图"));
    fitTable_->setHorizontalHeaderLabels({uiText("检查范围"),uiText("干涉（mm）"),uiText("间隙（mm）"),uiText("模背覆盖")});
    refreshFit();
    parts_->setHorizontalHeaderLabels({uiText("部件"),uiText("数量"),uiText("成件尺寸（mm）")});
    connectors_->setHorizontalHeaderLabels({uiText("名称"),uiText("规格"),uiText("每处用量"),uiText("总数")});
    jointTable_->setHorizontalHeaderLabels({uiText("接点号"),uiText("X（mm）"),uiText("Y（mm）"),uiText("Z（mm）")});
    jointHoles_->setHorizontalHeaderLabels({uiText("孔号"),uiText("ΔX（mm）"),uiText("ΔY（mm）"),uiText("孔径（mm）")});
    refreshJointInputs();
    refreshMaterials();
    view_->update();
    if (active_ && result_) showResult();
}

void MoldAssemblyPage::schedule() {
    if (task_) *task_ = true;
    task_.reset();
    debounce_->stop();
    result_.reset();
    refreshFit();
    refreshJoints();
    export_->setEnabled(false);
    refreshMaterials();
    const QSignalBlocker blocker(stations_);
    int selected = 0;
    double previous = 0;
    for (int row = 0; row < stations_->rowCount(); ++row) {
        auto* item = stations_->item(row,0);
        item->setToolTip({});
        auto* spacing = stations_->item(row,2);
        if (item->checkState() != Qt::Checked) {
            item->setText({});
            spacing->setText({});
            continue;
        }
        const double x = stations_->item(row,1)->data(Qt::UserRole).toDouble();
        item->setText(supportId(selected));
        spacing->setText(selected ? number(x-previous) : QStringLiteral("—"));
        previous = x;
        ++selected;
    }
    if (!source_ || selected < 2) {
        view_->assembly.reset();
        view_->update();
    }
    if (!active_) return;
    if (!source_ || selected < 2) showResult();
    else debounce_->start();
}

void MoldAssemblyPage::calculate() {
    fs::mold::AssemblyParameters parameters;
    parameters.baseZ = base_->value();
    parameters.supportThickness = thickness_->value();
    parameters.railSpacing = spacing_->value();
    parameters.railWidth = width_->value();
    parameters.railDepth = depth_->value();
    for (int row = 0; row < stations_->rowCount(); ++row)
        if (stations_->item(row,0)->checkState() == Qt::Checked)
            parameters.stations.append(stations_->item(row,1)->data(Qt::UserRole).toDouble());
    auto promise = std::make_shared<QPromise<std::shared_ptr<const Assembly>>>();
    task_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<std::shared_ptr<const Assembly>>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,token=task_] {
        watcher->deleteLater();
        if (task_ != token) return;
        task_.reset();
        result_ = watcher->result();
        showResult();
    });
    promise->start();
    watcher->setFuture(promise->future());
    if (active_) message_->setMessage(uiText("正在检查背架布置…"),StudioMessageRole::Explanation,true);
    QThreadPool::globalInstance()->start([source=source_,parameters,token=task_,promise] {
        try {
            if (!*token) promise->addResult(std::make_shared<Assembly>(fs::mold::buildAssembly(*source,parameters,*token)));
        } catch (const std::exception&) {
            auto error = std::make_shared<Assembly>();
            error->error = AssemblyError::CalculationFailed;
            promise->addResult(std::move(error));
        }
        promise->finish();
    });
}

void MoldAssemblyPage::showResult() {
    const bool ready = result_ && result_->error == AssemblyError::None;
    view_->assembly = ready ? result_ : nullptr;
    view_->update();
    export_->setEnabled(ready);
    refreshFit();
    refreshJoints();
    refreshMaterials();
    if (!active_) return;
    const auto message = !source_ ? QString(uiText("先生成沿 +Z 脱模的带厚度成品模。")) :
        result_ ? assemblyMessage(*result_) : QString(uiText("至少勾选两个横撑站位。"));
    message_->setMessage(message,result_ && !ready ? StudioMessageRole::Warning : StudioMessageRole::Explanation);
    if (result_ && result_->problemSupport >= 0) {
        const QSignalBlocker blocker(stations_);
        const auto id = supportId(result_->problemSupport);
        for (int row = 0; row < stations_->rowCount(); ++row)
            if (stations_->item(row,0)->text() == id) stations_->item(row,0)->setToolTip(message);
    }
}

void MoldAssemblyPage::refreshFit() {
    const bool ready = result_ && result_->error == AssemblyError::None;
    fitView_->assembly = ready ? result_ : nullptr;
    fitView_->station = -1;
    const int selected = stations_->currentRow();
    const auto* station = selected < 0 ? nullptr : stations_->item(selected,1);
    if (ready) {
        const double x = station ? station->data(Qt::UserRole).toDouble() : result_->supports.first().x;
        for (int i = 0; i < result_->supports.size(); ++i)
            if (result_->supports[i].x == x) { fitView_->station = i; break; }
    }
    const QSignalBlocker blocker(fitTable_);
    for (int side = 0; side < fitTable_->rowCount(); ++side) {
        for (int col = 0; col < fitTable_->columnCount(); ++col)
            if (!fitTable_->item(side,col)) fitTable_->setItem(side,col,new QTableWidgetItem);
        fitTable_->item(side,0)->setText(uiText(side ? "X 较大一侧" : "X 较小一侧"));
        const auto* fit = fitView_->station < 0 ? nullptr : &result_->supports[fitView_->station].fit[side];
        for (int col : {1,2}) {
            auto* cell = fitTable_->item(side,col);
            cell->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
            const auto point = !fit ? fs::mold::FitDeviation{} : col == 1 ? fit->interference : fit->gap;
            cell->setText(fit ? number(std::abs(point.z)) : QStringLiteral("—"));
            cell->setToolTip(point.z == 0 ? QString{} : QStringLiteral("X %1 mm · Y %2 mm").arg(number(point.x),number(point.y)));
            cell->setData(Qt::UserRole,fit ? QVariantList{point.x,point.y,point.z} : QVariantList{});
        }
        auto* coverage = fitTable_->item(side,3);
        coverage->setText(fit ? uiText(fit->limitedCoverage ? "部分覆盖" : "完整覆盖") : QStringLiteral("—"));
        coverage->setData(Qt::UserRole,fit && fit->limitedCoverage);
    }
    if (fitTable_->currentRow() < 0) fitTable_->setCurrentCell(0,0);
    fitTable_->setFixedHeight(fitTable_->horizontalHeader()->height()+
                              fitTable_->verticalHeader()->length()+2*fitTable_->frameWidth()+
                              fitTable_->style()->pixelMetric(QStyle::PM_ScrollBarExtent,nullptr,fitTable_)+12);
    fitView_->update();
}

void MoldAssemblyPage::refreshDrawingButton() {
    const bool contact = resultTabs_->currentWidget() == fitTable_->parentWidget();
    const bool joints = resultTabs_->currentWidget() == jointPage_;
    setStudioFormatButton(export_,"pdf",uiText(joints ? jointExportLabel :
                                              contact ? "导出横撑接触边详图" : "导出背架装配图"));
    export_->setEnabled(result_ && result_->error == AssemblyError::None &&
                        (!joints || (jointHolesValid_ && exportMaterials_->isEnabled())));
}

void MoldAssemblyPage::saveDrawing() {
    const auto ready = result_;
    if (!ready || !export_->isEnabled()) return;
    const bool contact = resultTabs_->currentWidget() == fitTable_->parentWidget();
    const bool joints = resultTabs_->currentWidget() == jointPage_;
    const auto name = modelName_;
    const auto revision = revision_;
    const auto method = jointMethod_->text().trimmed();
    const auto holes = jointHoles(*jointHoles_);
    const auto hardware = joints ? spreadsheet::tableRows(*connectors_,false,true) : spreadsheet::Rows{};
    const auto suffix = joints ? "-frame-joints.pdf" : contact ? "-support-contact.pdf" : "-mold-frame.pdf";
    const QPointer<MoldAssemblyPage> live(this);
    auto path = studioSaveFile(this,uiText(joints ? jointExportLabel : contact ? "导出横撑接触边详图" : "导出背架装配图"),
                               QFileInfo(name).completeBaseName()+suffix,
                               uiText("PDF 文件 (*.pdf)"));
    if (!live || path.isEmpty() || ready != result_ || revision != revision_) return;
    if (!path.endsWith(".pdf",Qt::CaseInsensitive)) path += ".pdf";
    const bool ok = joints ? writeJointSheets(path,name,revision,*ready,method,holes,hardware)
                           : contact ? writeContactSheets(path,name,revision,*ready) : writeDrawing(path,name,*ready);
    const char* label = joints ? (ok ? "已导出横撑与纵梁连接详图。" : "无法导出横撑与纵梁连接详图。")
                        : contact ? (ok ? "已导出横撑接触边详图。" : "无法导出横撑接触边详图。")
                                : (ok ? "已导出背架装配图。" : "无法导出背架装配图。");
    message_->setMessage(uiText(label),
                         ok ? StudioMessageRole::Feedback : StudioMessageRole::Warning);
}

QWidget* MoldAssemblyPage::makeJointPage() {
    auto* page = new QWidget(resultTabs_);
    auto* layout = new QVBoxLayout(page);
    jointTable_ = new QTableWidget(0,4,page);
    jointTable_->setObjectName("MoldJointPositions");
    jointTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    jointTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    jointTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    jointTable_->verticalHeader()->hide();
    configureStudioResultTable(jointTable_);
    layout->addWidget(jointTable_,2);
    jointView_ = new MoldJointView(page);
    layout->addWidget(jointView_,3);
    auto* method = new QFormLayout;
    auto* caption = new QLabel(page);
    bindUiText(caption,"text","连接做法");
    jointMethod_ = new QLineEdit(page);
    jointMethod_->setObjectName("MoldJointMethod");
    jointMethod_->setMaxLength(120);
    caption->setBuddy(jointMethod_);
    method->addRow(caption,jointMethod_);
    layout->addLayout(method);
    jointNotice_ = new QLabel(page);
    jointNotice_->setWordWrap(true);
    jointNotice_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(jointNotice_);
    jointHoles_ = new RowActionsTable(4,true);
    jointHoles_->setObjectName("MoldJointHoles");
    jointHoles_->verticalHeader()->hide();
    jointHoles_->setEditTriggers(QAbstractItemView::CurrentChanged | QAbstractItemView::AnyKeyPressed |
                                 QAbstractItemView::SelectedClicked);
    configureStudioDataTable(jointHoles_);
    jointHoles_->setItemDelegate(new JointHoleEditor(jointHoles_));
    auto* add = jointHoles_->addHeaderButton("添加竖向孔位");
    add->setObjectName("MoldJointAddHole");
    layout->addWidget(jointHoles_,2);
    connect(jointTable_,&QTableWidget::currentCellChanged,this,&MoldAssemblyPage::refreshJointSelection);
    connect(jointHoles_,&QTableWidget::itemChanged,this,&MoldAssemblyPage::refreshJointInputs);
    connect(add,&QToolButton::clicked,this,&MoldAssemblyPage::addJointHole);
    return page;
}

void MoldAssemblyPage::refreshJoints() {
    const bool ready = result_ && result_->error == AssemblyError::None;
    const auto previous = jointView_->selected;
    const QSignalBlocker blocker(jointTable_);
    jointTable_->setRowCount(0);
    int selected = 0;
    if (ready) {
        jointTable_->setRowCount(2*result_->supports.size());
        for (int row = 0; row < jointTable_->rowCount(); ++row) {
            const auto joint = frameJoint(*result_,row);
            jointTable_->setItem(row,0,new QTableWidgetItem(joint.id()));
            const double coordinates[]{joint.x,joint.y,joint.z};
            for (int col = 1; col < 4; ++col) {
                auto* cell = new QTableWidgetItem(number(coordinates[col-1]));
                cell->setData(Qt::UserRole,coordinates[col-1]);
                cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                jointTable_->setItem(row,col,cell);
            }
            if (previous && previous->x == joint.x && previous->rail == joint.rail) selected = row;
        }
        jointTable_->setCurrentCell(selected,0);
    }
    refreshJointInputs();
}

void MoldAssemblyPage::refreshJointSelection() {
    const int row = jointTable_->currentRow();
    jointView_->assembly = row >= 0 ? result_ : nullptr;
    if (jointView_->assembly) {
        jointView_->selected = frameJoint(*result_,row);
        jointView_->setAccessibleName(jointView_->selected->id());
    }
    jointView_->update();
}

void MoldAssemblyPage::refreshJointInputs() {
    const auto holes = jointHoles(*jointHoles_);
    const bool ready = result_ && result_->error == AssemblyError::None;
    jointHolesValid_ = true;
    const QSignalBlocker blocker(jointHoles_);
    for (int row = 0; row < holes.size(); ++row) {
        const auto& hole = holes[row];
        jointHoles_->item(row,0)->setText(holeId(row));
        bool valid = std::isfinite(hole.offset.x()) && std::isfinite(hole.offset.y()) &&
                     std::isfinite(hole.diameter) && hole.diameter > 0;
        QString reason;
        if (!valid) reason = uiText("请填写有效的偏移和正孔径。");
        if (valid && ready) {
            const auto& p = result_->parameters;
            const auto radius = hole.diameter/2;
            if (std::abs(hole.offset.x())+radius >= p.supportThickness/2 ||
                std::abs(hole.offset.y())+radius >= p.railWidth/2)
                reason = uiText("孔碰到或超出贴合边界。");
            for (int other = 0; reason.isEmpty() && other < holes.size(); ++other) {
                if (row != other && QLineF(hole.offset,holes[other].offset).length() <= (hole.diameter+holes[other].diameter)/2)
                    reason = uiText("孔与另一孔相碰。");
            }
        }
        jointHolesValid_ &= reason.isEmpty();
        for (int col = 0; col < jointHoles_->columnCount(); ++col)
            jointHoles_->item(row,col)->setToolTip(reason);
    }
    jointNotice_->setText(uiText(jointHolesValid_ ?
        "竖向孔位可选。偏移自接点沿船模 X、Y 量取，同一布置用于各接点。" :
        "请检查孔位，悬停可查看原因。"));
    jointView_->holes = jointHolesValid_ ? holes : QList<JointHole>{};
    refreshJointSelection();
    refreshConnectorQuantities();
}

void MoldAssemblyPage::addJointHole() {
    const int row = jointHoles_->rowCount();
    {
        const QSignalBlocker blocker(jointHoles_);
        jointHoles_->insertRow(row);
        for (int col = 0; col < 4; ++col) {
            auto* item = new QTableWidgetItem;
            if (col == 0) item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);
            else {
                item->setData(Qt::EditRole,0.);
                item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            }
            jointHoles_->setItem(row,col,item);
        }
        refreshJointHoleButtons();
    }
    refreshJointInputs();
    jointHoles_->scrollToItem(jointHoles_->item(row,0));
    jointHoles_->setCurrentCell(row,1);
    jointHoles_->editItem(jointHoles_->item(row,1));
}

void MoldAssemblyPage::refreshJointHoleButtons() {
    jointHoles_->clearRowButtons();
    for (int row = 0; row < jointHoles_->rowCount(); ++row) {
        auto* remove = RowActionsTable::actionButton("DeleteOne","删除孔位",jointHoles_->viewport());
        const QPersistentModelIndex index(jointHoles_->model()->index(row,0));
        connect(remove,&QToolButton::clicked,this,[this,index] {
            if (!index.isValid()) return;
            const QSignalBlocker blocker(jointHoles_);
            jointHoles_->removeRow(index.row());
            refreshJointHoleButtons();
            refreshJointInputs();
        });
        jointHoles_->appendRowButton(remove);
    }
    jointHoles_->placeButtons();
}

QWidget* MoldAssemblyPage::makeMaterialsPage() {
    auto* page = new QWidget(resultTabs_);
    auto* layout = new QVBoxLayout(page);
    auto* dimensions = new QLabel(page);
    dimensions->setWordWrap(true);
    bindUiText(dimensions,"text","横撑 宽 × 高 × 厚　　纵梁 长 × 宽 × 高");
    layout->addWidget(dimensions);
    parts_ = new QTableWidget(0,3,page);
    parts_->setObjectName("MoldMaterialsParts");
    parts_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    parts_->verticalHeader()->hide();
    configureStudioResultTable(parts_);
    layout->addWidget(parts_,3);
    joints_ = new QLabel(page);
    joints_->setWordWrap(true);
    layout->addWidget(joints_);
    connectors_ = new RowActionsTable(4,true);
    connectors_->setObjectName("MoldMaterialsConnectors");
    connectors_->setEditTriggers(QAbstractItemView::CurrentChanged | QAbstractItemView::AnyKeyPressed |
                                 QAbstractItemView::SelectedClicked);
    connectors_->verticalHeader()->hide();
    configureStudioDataTable(connectors_);
    auto* add = connectors_->addHeaderButton("添加连接件");
    add->setObjectName("MoldMaterialsAddConnector");
    connect(add,&QToolButton::clicked,this,&MoldAssemblyPage::addConnector);
    connect(connectors_,&QTableWidget::itemChanged,this,[this](auto*) { refreshConnectorQuantities(); });
    layout->addWidget(connectors_,2);
    return page;
}

void MoldAssemblyPage::addConnector() {
    const QSignalBlocker blocker(connectors_);
    const int row = connectors_->rowCount();
    connectors_->insertRow(row);
    for (int col = 0; col < 4; ++col) connectors_->setItem(row,col,new QTableWidgetItem);
    connectors_->item(row,2)->setData(Qt::EditRole,1);
    connectors_->item(row,2)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connectors_->item(row,3)->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    connectors_->item(row,3)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    refreshConnectorButtons();
    refreshConnectorQuantities();
    connectors_->scrollToItem(connectors_->item(row,0));
    connectors_->setCurrentCell(row,0);
    connectors_->editItem(connectors_->item(row,0));
}

void MoldAssemblyPage::refreshConnectorButtons() {
    connectors_->clearRowButtons();
    for (int row = 0; row < connectors_->rowCount(); ++row) {
        auto* remove = RowActionsTable::actionButton("DeleteOne","删除连接件",connectors_->viewport());
        remove->setObjectName("MoldMaterialsDeleteConnector");
        const QPersistentModelIndex index(connectors_->model()->index(row,0));
        connect(remove,&QToolButton::clicked,this,[this,index] {
            if (!index.isValid()) return;
            const QSignalBlocker blocker(connectors_);
            connectors_->removeRow(index.row());
            refreshConnectorButtons();
            refreshConnectorQuantities();
        });
        connectors_->appendRowButton(remove);
    }
    connectors_->placeButtons();
}

void MoldAssemblyPage::refreshMaterials() {
    parts_->setRowCount(0);
    if (result_ && result_->error == AssemblyError::None) {
        const auto parts = frameParts(*result_);
        parts_->setRowCount(parts.size());
        for (int row = 0; row < parts.size(); ++row) {
            const auto& part = parts[row];
            const QString dims = part.thickness.isValid() ?
                QStringLiteral("%1 × %2 × %3").arg(number(part.width),number(part.height),number(part.thickness.toDouble())) :
                QStringLiteral("%1 × %2 × %3").arg(number(part.length.toDouble()),number(part.width),number(part.height));
            parts_->setItem(row,0,new QTableWidgetItem(part.id+QStringLiteral("  ")+part.name));
            auto* count = new QTableWidgetItem;
            count->setData(Qt::EditRole,part.count);
            count->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            parts_->setItem(row,1,count);
            parts_->setItem(row,2,new QTableWidgetItem(dims));
        }
    }
    refreshConnectorQuantities();
}

void MoldAssemblyPage::refreshConnectorQuantities() {
    const bool ready = result_ && result_->error == AssemblyError::None;
    const qint64 jointCount = ready ? 2*result_->supports.size() : 0;
    joints_->setText(ready ? QString(uiText("连接件 · %1 处支承交点")).arg(jointCount) : QString(uiText("连接件")));
    const QSignalBlocker blocker(connectors_);
    bool complete = true;
    for (int row = 0; row < connectors_->rowCount(); ++row) {
        auto* name = connectors_->item(row,0);
        auto* quantity = connectors_->item(row,2);
        bool numeric = false;
        const int count = quantity->data(Qt::EditRole).toInt(&numeric);
        const bool hasName = !name->text().trimmed().isEmpty();
        const bool hasCount = numeric && count > 0;
        name->setToolTip(hasName ? QString() : QString(uiText("请填写连接件名称。")));
        quantity->setToolTip(hasCount ? QString() : QString(uiText("每处用量须为正整数。")));
        connectors_->item(row,3)->setData(Qt::EditRole,ready && hasCount ? QVariant(jointCount*count) : QVariant());
        complete &= hasName && hasCount;
    }
    exportMaterials_->setEnabled(ready && complete && jointHolesValid_);
    exportMaterials_->setToolTip(!jointHolesValid_ ? uiText("请检查连接详图中的孔位。") :
                                ready && !complete ? uiText("请检查连接件名称和每处用量。") :
                                                     uiText("导出背架材料清单"));
    refreshDrawingButton();
}

void MoldAssemblyPage::saveMaterials() {
    const auto ready = result_;
    if (!ready || !exportMaterials_->isEnabled()) return;
    const auto revision = revision_;
    const auto method = jointMethod_->text().trimmed();
    const auto holes = jointHoles(*jointHoles_);
    const auto hardware = spreadsheet::tableRows(*connectors_,false,true);
    spreadsheet::Rows parts{{uiText("件号"),uiText("部件"),uiText("数量"),uiText("X（mm）"),uiText("长度（mm）"),
                            uiText("宽度（mm）"),uiText("高度（mm）"),uiText("厚度（mm）")}};
    for (const auto& p : frameParts(*ready))
        parts.append({p.id,p.name,p.count,p.x,p.length,p.width,p.height,p.thickness});
    const auto& params = ready->parameters;
    spreadsheet::Rows joints{{uiText("接点号"),uiText("横撑"),uiText("纵梁"),uiText("X（mm）"),uiText("Y（mm）"),
                              uiText("Z（mm）"),uiText("距纵梁起点（mm）"),uiText("连接做法")}};
    spreadsheet::Rows holeRows{{uiText("接点号"),uiText("孔号"),uiText("X（mm）"),uiText("Y（mm）"),uiText("孔径（mm）")}};
    for (int row = 0; row < 2*ready->supports.size(); ++row) {
        const auto joint = frameJoint(*ready,row);
        joints.append({joint.id(),joint.support,joint.rail,joint.x,joint.y,joint.z,joint.x-ready->startX,method});
        for (int h = 0; h < holes.size(); ++h) {
            const auto& hole = holes[h];
            holeRows.append({joint.id(),holeId(h),joint.x+hole.offset.x(),joint.y+hole.offset.y(),hole.diameter});
        }
    }
    const spreadsheet::Rows basis{
        {uiText("参数"),uiText("数值")},
        {uiText("船模"),modelName_},
        {uiText("文档修订号"),QString::number(revision_)},
        {uiText("横撑数量"),ready->supports.size()},
        {uiText("支承交点数"),2*ready->supports.size()},
        {uiText("横撑底边 Z（mm）"),params.baseZ},
        {uiText("纵梁底面 Z（mm）"),params.baseZ-params.railDepth},
        {uiText("纵梁中心距（mm）"),params.railSpacing},
        {uiText("纵梁起点 X（mm）"),ready->startX},
        {uiText("纵梁终点 X（mm）"),ready->endX},
        {uiText("连接件计数"),uiText("填写的每处用量乘以支承交点数。")}
    };
    const QPointer<MoldAssemblyPage> live(this);
    auto path = studioSaveFile(this,uiText("导出背架材料清单"),
        QFileInfo(modelName_).completeBaseName()+"-mold-frame.xlsx",uiText("Excel 工作簿 (*.xlsx)"));
    if (!live || path.isEmpty() || ready != result_ || revision != revision_ ||
        !exportMaterials_->isEnabled() || hardware != spreadsheet::tableRows(*connectors_,false,true)) return;
    if (!path.endsWith(".xlsx",Qt::CaseInsensitive)) path += ".xlsx";
    QList<spreadsheet::Sheet> sheets{{uiText("背架部件"),parts},{uiText("连接件"),hardware},
                                     {uiText("装配依据"),basis},{uiText("支承交点"),joints}};
    if (!holes.isEmpty()) sheets.append({uiText("竖向孔位"),holeRows});
    const auto error = spreadsheet::writeWorkbook(path,sheets);
    message_->setMessage(error.isEmpty() ? QString(uiText("背架材料清单已导出。")) : error,
                         error.isEmpty() ? StudioMessageRole::Feedback : StudioMessageRole::Warning);
}
