// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "studio_ui.h"
#include "studio_theme.h"

#include <QHeaderView>
#include <QTableWidget>

class OpenFoamChoiceTable final : public QTableWidget {
public:
    explicit OpenFoamChoiceTable(QWidget* parent) : QTableWidget(0,1,parent) {
        setSelectionMode(SingleSelection);
        setSelectionBehavior(SelectRows);
        setEditTriggers(NoEditTriggers);
        setWordWrap(false);
        verticalHeader()->hide();
        verticalHeader()->setDefaultSectionSize(fontMetrics().height()+8);
        horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setStudioStyle(this,QStringLiteral(
            "QTableView::item:selected {background:#dcebe3;color:#173b37;}"
            "QTableView::item:selected:disabled {background:#eef3f0;color:#526f66;}"));
        applyStudioScrollbars(this);
    }

    void setHeading(const QString& text) {
        setHorizontalHeaderLabels({text});
        setAccessibleName(text);
    }

    void addItem(const QString& text,const QVariant& value={}) {
        const int row=rowCount();
        insertRow(row);
        auto* cell=new QTableWidgetItem(text);
        cell->setData(Qt::UserRole,value);
        cell->setToolTip(text);
        setItem(row,0,cell);
    }

    void clearChoices() { setRowCount(0); }
    QVariant currentData() const { return currentItem()?currentItem()->data(Qt::UserRole):QVariant{}; }
    int findData(const QVariant& value) const {
        for (int row=0;row<rowCount();++row)
            if (item(row,0)->data(Qt::UserRole)==value) return row;
        return -1;
    }
    void selectRow(int row) {
        setCurrentCell(rowCount()?row:-1,rowCount()?0:-1);
    }
    void fitRows(int visibleRows = 0) {
        ensurePolished();
        horizontalHeader()->ensurePolished();
        const int rowHeight=verticalHeader()->defaultSectionSize();
        int body=qMax(rowHeight,verticalHeader()->length());
        if (visibleRows>0) body=qMin(body,visibleRows*rowHeight);
        setFixedHeight(horizontalHeader()->sizeHint().height()+body+2*frameWidth());
    }
};
