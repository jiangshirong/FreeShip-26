// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QStringList>
class QTableView;
class QHeaderView;
// Presentation only. Keep model captions intact for transfer and export.
QString studioVisibleHeading(const QString& text);
QString studioHeadingHint(const QHeaderView* header,int section);
struct StudioHeaderGroup {
    QString title;
    int first;
    QStringList labels;
};
void setStudioHeaderGroups(QTableView* table,QList<StudioHeaderGroup> groups);
// The first model heading supplies two lines: column axis, then row axis.
void useStudioDiagonalCorner(QTableView* table);
QString studioHeaderCaption(const QTableView* table,int column);
QString studioSpreadsheetHeading(const QTableView* table,int column);

// Read-only data surfaces: content-sized columns, native text zoom and pan.
// Form editors and tables with embedded buttons keep their existing layouts.
void configureStudioDataTable(QTableView* table,bool matchHeaderFont=false,int wrapColumn=-1);
void configureStudioDataTable(QTableView* table,bool matchHeaderFont,int wrapColumn,bool fitRowHeaders);
void configureStudioResultTable(QTableView* table,bool matchHeaderFont=false,int wrapColumn=-1,bool fitRowHeaders=false);
void refreshStudioDataTable(QTableView* table);
