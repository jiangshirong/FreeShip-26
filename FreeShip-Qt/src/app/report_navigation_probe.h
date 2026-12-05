// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "report_page.h"
#include <QApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMimeData>
#include <QClipboard>
#include <QWheelEvent>

inline QString reportPageText(const QScrollArea& page){
    QStringList text;
    if(!page.widget())return {};
    for(auto* child:page.widget()->children()){
        if(auto* label=qobject_cast<QLabel*>(child)){
            text.append(label->property("report_notice_text").isValid()
                        ?label->property("report_notice_text").toString():label->property("report_text").toString());
        }else if(auto* table=qobject_cast<QTableView*>(child)){
            const auto rows=spreadsheet::tableRows(*table,false,true);
            for(const auto& row:rows)
                for(const auto& cell:row)text.append(cell.toString());
        }
    }
    return text.join('\n');
}

inline QJsonObject probeReportNavigation(QScrollArea& page,const QList<QTableView*>& tables){
    if(tables.isEmpty())return {};
    const auto settle=[]{QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);};
    const auto wheel=[](QWidget* target,int steps,Qt::KeyboardModifiers modifiers){
        const auto pos=target->rect().center();
        QWheelEvent event(pos,target->mapToGlobal(pos),{},QPoint(0,120*steps),
                          Qt::NoButton,modifiers,Qt::NoScrollPhase,false);
        QApplication::sendEvent(target,&event);
    };
    auto* first=tables.first();
    settle();
    page.verticalScrollBar()->setValue(0);
    const int verticalRange=page.verticalScrollBar()->maximum();
    const auto originalFont=first->font().pointSizeF();
    const auto rows=first->model()->rowCount();
    const auto before=reportPageText(page);
    wheel(page.viewport(),-1,Qt::NoModifier);
    settle();
    const bool scrolled=page.verticalScrollBar()->value()>0;
    page.verticalScrollBar()->setValue(0);
    wheel(first->viewport(),1,Qt::ControlModifier);
    settle();
    const auto enlarged=first->font().pointSizeF();
    wheel(first->viewport(),-1,Qt::ControlModifier);
    settle();
    const auto key=[first](Qt::Key code){
        QKeyEvent event(QEvent::KeyPress,code,Qt::ControlModifier);
        QApplication::sendEvent(first,&event);
    };
    first->setCurrentIndex(first->model()->index(0,0));
    key(Qt::Key_A);
    const bool firstOnly=first->selectionModel()->hasSelection()&&std::none_of(tables.cbegin()+1,tables.cend(),
        [](auto* table){return table->selectionModel()->hasSelection();});
    key(Qt::Key_A);
    const bool secondAll=std::all_of(tables.cbegin(),tables.cend(),[](auto* table){
        return table->selectionModel()->selectedIndexes().size()==table->model()->rowCount()*table->model()->columnCount();
    });
    key(Qt::Key_C);
    const auto* copied=QApplication::clipboard()->mimeData();
    const bool copiesAll=copied&&copied->html().count("<table")==tables.size();
    QKeyEvent move(QEvent::KeyPress,Qt::Key_Left,Qt::NoModifier);
    QApplication::sendEvent(first,&move);
    first->clearSelection();
    return {{"native_tables",true},{"scrolled",scrolled},{"vertical_range",verticalRange},
            {"same_row_count",rows==first->model()->rowCount()&&before==reportPageText(page)},
            {"original_font",originalFont},{"enlarged_font",enlarged},{"restored_font",first->font().pointSizeF()},
            {"first_select_all_current_table",firstOnly},{"second_select_all_page",secondAll},{"copies_all_tables",copiesAll}};
}
