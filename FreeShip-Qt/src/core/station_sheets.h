// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "station_templates.h"
class QPainter;
namespace fs::frames {
inline constexpr int maximumPdfPages=500;
enum class PdfLayout { A4Tiles, A4EdgeToEdge, WholeStation };
struct PdfScale { double numerator=1, denominator=1; bool fit=false; };
struct PdfPage {
    int station=0,row=0,column=0,sheets=1;
    bool guide=false;
};
QRectF plotBounds(const Station& station);
double pdfDivisor(const QList<Station>& stations,PdfScale scale,PdfLayout layout);
QSizeF firstPdfPaper(const Station& station,PdfLayout layout,double divisor,bool fit);
int pdfPageCount(const QList<Station>& stations,PdfScale scale,PdfLayout layout); // saturates at maximumPdfPages + 1
struct SheetLabels {
    QString heading;
    QString station;
    QString guideTitle,cut,align,datum,contour,joinEdges,spine,centreline,templateCut,shellReference;
    bool interlocking=false;
    QString baseline;
    QString fitScale;
    QString title(const Station& sheet) const;
};
QList<PdfPage> pdfPages(const QList<Station>& stations,PdfLayout layout,double divisor);
void paintPdfPage(QPainter& p,const Station& station,const SheetLabels& labels,PdfLayout layout,
                  double divisor,QSizeF paper,const QString& caption,const PdfPage& page);
void writePdf(const QString& path,const QList<Station>& stations,const SheetLabels& labels,
              PdfLayout layout,PdfScale scale,const std::atomic_bool& cancelled);
void writeDxf(const QString& path,const QList<Station>& stations,double thickness,const std::atomic_bool& cancelled);
void writeMoldSupportDxf(const QString& path,const Station& station);
QString writeSeparateDxf(const QString& folder,const QString& name,const QList<Station>& stations,
                        double thickness,const std::atomic_bool& cancelled);
}

