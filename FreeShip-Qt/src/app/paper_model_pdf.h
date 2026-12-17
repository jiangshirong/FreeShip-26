// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/developed_plates.h"
#include "core/paper_tiles.h"
#include "core/station_templates.h"
#include <memory>

namespace fs::paper_model {
enum class Joint { Tabs, Strips };
struct Settings {
    double numerator=1,denominator=20;
    double jointWidth=5,stock=.25; // Physical millimetres on the paper model.
    Joint joint=Joint::Tabs;
    bool supports=true;
    bool fitSinglePage=false;
    double ratio() const { return numerator/denominator; }
};

class Sheets {
public:
    static constexpr double width=297, height=210;
    int count() const { return pages_.size(); }
    QString warning() const { return warning_; }
    double scaleDivisor() const { return settings_.denominator/settings_.numerator; }
    void paint(QPainter& painter,int page) const;
    QString write(const QString& path) const;
private:
    friend std::shared_ptr<Sheets> prepare(DevelopedPlates, const QString&, const QString&,
                                         quint64, const Settings&, const std::atomic_bool&);
    static std::shared_ptr<Sheets> atScale(DevelopedPlates,const QString&,const QString&,
                                           quint64,const Settings&,const std::atomic_bool&);
    struct Mark { QPointF point; QPointF anchor; QString text; };
    struct Part {
        QString name;
        QPainterPath cuts,folds,guides;
        QVector<Mark> marks;
        QRectF bounds;
    };
    struct Placement { int part; QTransform transform; QRectF caption; };
    struct Page {
        QVector<Placement> placements;
        QPointF offset;
        int column=0,row=0;
        paper::Tiles tiles{paper::a4InkMm,QSizeF(0,0)};
    };
    QVector<Part> parts_;
    QVector<Page> pages_;
    QString warning_;
    Settings settings_;
};
std::shared_ptr<Sheets> prepare(DevelopedPlates plates, const QString& nativeInput,
                               const QString& documentId, quint64 revision,
                               const Settings& settings,const std::atomic_bool& cancelled);
}
