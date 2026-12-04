// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model_exchange.h"
#include <QHash>
#include <QSet>
namespace fs::exchange {
// Source curves are retained as markers; these inputs define a fitted surface,
// not a lossless exchange of an already evaluated subdivision mesh.
Document readCurveFile(const QByteArray& bytes,const QString& format,const Options& options);
int defaultSurfaceColumns(const QByteArray& bytes);

struct TextCurveSource {
    QString units;
    QVector<QVector<Vec3>> curves;
};
struct TextCurveComparison {
    QVector<Vec3> fitted;
    double maximumMm=0;
    bool fixed=false;
};
struct TextCurvePreview {
    Document document;
    QVector<TextCurveComparison> comparisons;
};
QString textCurveFileUnitHint(const QString& path);
TextCurveSource readTextCurveSource(const QString& path,const QString& units = {});
TextCurveSource textCurveSource(const QByteArray& bytes,const QString& units = {});
TextCurvePreview previewTextCurves(const QString& path,const QString& format,const Options& options,
                                  const TextCurveSource& source,const TextCurveSource& guides,
                                  const QSet<int>& fixed,const std::atomic_bool* cancel=nullptr);
Document buildFixedCurveHull(const TextCurveSource& source,const QVector<QVector<Vec3>>& curves,
                             bool chines,const Options& options,const QSet<int>& fixed,QHash<int,int>& attached,
                             const std::atomic_bool* cancel);
QVector<TextCurveComparison> compareCurveSamples(const Document& document,const QVector<QVector<Vec3>>& curves,
                                                 bool chines,const QHash<int,int>& attached,const std::atomic_bool* cancel);
}
