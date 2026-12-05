// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <functional>

class QTableView;
class QContextMenuEvent;
namespace spreadsheet {
// Views may supply an unrounded value independently of the display text.
constexpr int ValueRole=Qt::UserRole+40;
using Rows=QList<QList<QVariant>>;
struct Sheet {QString name;Rows rows;};

void installClipboard();
void acceptTablePaste(QTableView* table,std::function<void(const QString&)> paste);
bool tableMenu(QTableView& table,QContextMenuEvent& event);
Rows tableRows(const QTableView& table,bool selected,bool headers);
QList<QStringList> parseTsv(const QString& text);
QString writeWorkbook(const QString& path,const QList<Sheet>& sheets);
}
