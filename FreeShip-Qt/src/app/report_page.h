// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "report_layout.h"
#include "spreadsheet_transfer.h"
#include "studio_ui.h"
#include <QAbstractTableModel>
#include <QHeaderView>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableView>
#include <QVBoxLayout>

namespace report {
class TableModel final:public QAbstractTableModel {
public:
    TableModel(DataTable table,QObject* parent):QAbstractTableModel(parent),table_(std::move(table)){}
    int rowCount(const QModelIndex& parent={})const override{return parent.isValid()?0:int(table_.rows.size());}
    int columnCount(const QModelIndex& parent={})const override{return parent.isValid()?0:int(table_.headers.size());}
    QVariant headerData(int section,Qt::Orientation orientation,int role)const override{
        if(orientation==Qt::Horizontal&&role==Qt::DisplayRole)return table_.headers.value(section);
        return QAbstractTableModel::headerData(section,orientation,role);
    }
    QVariant data(const QModelIndex& index,int role)const override{
        if(!index.isValid())return {};
        const auto number=table_.numbers.constFind({index.row(),index.column()});
        if(role==spreadsheet::ValueRole&&number!=table_.numbers.cend())return *number;
        if(role==Qt::TextAlignmentRole)
            return int(Qt::AlignVCenter|(table_.leftColumns.contains(index.column())&&number==table_.numbers.cend()
                                        ?Qt::AlignLeft:Qt::AlignRight));
        const auto text=table_.rows.at(index.row()).value(index.column());
        if(role==Qt::DisplayRole)return text;
        if(role==Qt::ToolTipRole)return number!=table_.numbers.cend()?QString::number(*number,'g',17):text;
        return {};
    }
private:
    DataTable table_;
};

class Page:public QScrollArea {
public:
    explicit Page(QString tableName):tableName_(std::move(tableName)){
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFrameShape(QFrame::NoFrame);
        applyStudioScrollbars(this);
    }
    void setContent(Content sections){
        const int scroll=verticalScrollBar()->value();
        auto* contents=new QWidget;
        auto* layout=new QVBoxLayout(contents);
        layout->setSpacing(8);
        for(auto& block:sections){
            if(auto* table=std::get_if<DataTable>(&block))addTable(*layout,std::move(*table));
            else addText(*layout,std::get<Text>(block));
        }
        layout->addStretch();
        setWidget(contents);
        verticalScrollBar()->setValue(scroll);
    }
private:
    static void addText(QVBoxLayout& layout,const Text& text){
        if(text.value.trimmed().isEmpty())return;
        if(text.kind==Text::Notice){
            const auto message=text.title.isEmpty()?text.value:text.title+'\n'+text.value;
            auto* notice=new StudioMessage(text.role);
            notice->enableMathNotation();
            notice->setMessage(formatNumericRanges(message),text.role);
            notice->setProperty("report_notice",studioMessageStyle(text.role).name);
            notice->setProperty("report_notice_text",message);
            layout.addWidget(notice);
            return;
        }
        const auto body=text.kind==Text::Paragraph?formatNumericRanges(text.value):text.value;
        auto* label=new QLabel;
        label->setProperty("report_text",body);
        if(notation::contains(body)){
            label->setTextFormat(Qt::RichText);
            const auto size=label->font().pointSizeF();
            label->setText(notation::html(body,size>0?size:10.5).replace('\n',"<br>"));
        }else{
            label->setTextFormat(Qt::PlainText);
            label->setText(body);
        }
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setFocusPolicy(Qt::NoFocus);
        if(text.kind!=Text::Paragraph){
            auto font=label->font();
            font.setBold(true);
            if(text.kind==Text::Title&&font.pointSizeF()>0)font.setPointSizeF(font.pointSizeF()*1.25);
            label->setFont(font);
        }
        layout.addWidget(label);
    }
    void addTable(QVBoxLayout& layout,DataTable section){
        if(section.rows.isEmpty()||section.headers.isEmpty())return;
        addText(layout,{Text::Heading,section.title});
        auto* table=new QTableView;
        table->setObjectName(tableName_);
        table->setAccessibleName(section.title);
        const int maximumWidth=section.htmlWidth;
        const auto groups=section.groups;
        table->setModel(new TableModel(std::move(section),table));
        table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->verticalHeader()->hide();
        table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        if(!groups.isEmpty())setStudioHeaderGroups(table,groups);
        applyStudioScrollbars(table);
        configureStudioResultTable(table);
        const auto fitTable=[table,maximumWidth]{
            const int naturalWidth=table->horizontalHeader()->length()+2*table->frameWidth();
            const int width=maximumWidth>0?qMin(maximumWidth,naturalWidth):naturalWidth;
            if(width>0&&table->maximumWidth()!=width)table->setMaximumWidth(width);
            const int bar=table->horizontalScrollBar()->maximum()>0
                ?table->horizontalScrollBar()->sizeHint().height():0;
            const int height=table->horizontalHeader()->height()+table->verticalHeader()->length()+
                bar+2*table->frameWidth();
            if(table->minimumHeight()!=height)table->setFixedHeight(height);
        };
        connect(table->verticalHeader(),&QHeaderView::geometriesChanged,table,fitTable);
        connect(table->horizontalHeader(),&QHeaderView::geometriesChanged,table,fitTable);
        connect(table->horizontalHeader(),&QHeaderView::sectionResized,table,fitTable);
        connect(table->horizontalScrollBar(),&QScrollBar::rangeChanged,table,fitTable);
        layout.addWidget(table);
        fitTable();
    }
    QString tableName_;
};
}
