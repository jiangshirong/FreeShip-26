// SPDX-License-Identifier: GPL-2.0-or-later
#include "spreadsheet_transfer.h"
#include "studio_table.h"
#include "studio_ui.h"
#include "preferences_store.h"
#include "ui_language.h"
#include <QApplication>
#include <QAbstractButton>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDataStream>
#include <QFocusEvent>
#include <QFontMetricsF>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QSaveFile>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTableView>
#include <QTextLayout>
#include <QXmlStreamWriter>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace spreadsheet {
namespace {
bool number(const QVariant& v){
    switch(v.typeId()){
    case QMetaType::Int:case QMetaType::UInt:case QMetaType::LongLong:case QMetaType::ULongLong:
    case QMetaType::Double:case QMetaType::Float:return std::isfinite(v.toDouble());
    default:return false;
    }
}
QVariant cell(const QModelIndex& i){
    const auto exact=i.data(ValueRole);
    if(exact.isValid())return exact;
    const auto edit=i.data(Qt::EditRole);
    if(number(edit))return edit;
    const auto display=i.data();
    if(!display.isValid()&&i.data(Qt::CheckStateRole).isValid())
        return i.data(Qt::CheckStateRole).toInt()!=Qt::Unchecked;
    if(display.toString()==QStringLiteral("—"))return {};
    return display;
}
QString quoted(QString text){
    if(!text.contains('\t')&&!text.contains('\n')&&!text.contains('\r')&&!text.contains('"'))return text;
    return '"'+text.replace('"',"\"\"")+'"';
}

QWidget* tablePage(QTableView& table){
    for(QWidget* child=&table;child!=table.window();child=child->parentWidget())
        if(qobject_cast<QStackedWidget*>(child->parentWidget()))return child;
    return table.window();
}
bool canSelectAll(const QTableView& table){
    return table.isEnabled()&&table.model()&&table.selectionModel()&&
        table.selectionMode()!=QAbstractItemView::NoSelection&&table.selectionMode()!=QAbstractItemView::SingleSelection&&
        table.model()->rowCount(table.rootIndex())>0&&table.model()->columnCount(table.rootIndex())>0;
}

struct TableSelection {
    QPointer<QTableView> first;
    QPointer<QWidget> page;
    QList<QPointer<QTableView>> selected;

    void reset(QTableView* keep=nullptr){
        const auto previous=std::exchange(selected,QList<QPointer<QTableView>>{});
        first.clear();page.clear();
        for(const auto& table:previous)
            if(table&&table!=keep)table->clearSelection();
    }

    void selectAll(QTableView& table){
        const auto root=tablePage(table);
        if(first!=&table||page!=root||!table.selectionModel()->hasSelection()){
            reset(&table);
            table.selectAll();
            first=&table;page=root;
            return;
        }
        auto tables=root->findChildren<QTableView*>();
        tables.erase(std::remove_if(tables.begin(),tables.end(),[root](auto* view){
            return !view->isVisibleTo(root)||tablePage(*view)!=root||!canSelectAll(*view);
        }),tables.end());
        if(tables.size()<2)return;
        std::stable_sort(tables.begin(),tables.end(),[root](auto* a,auto* b){
            const auto left=a->mapTo(root,QPoint{}),right=b->mapTo(root,QPoint{});
            return left.y()==right.y()?left.x()<right.x():left.y()<right.y();
        });
        selected.clear();
        for(auto* view:tables){
            view->selectAll();
            selected.append(view);
        }
    }

    QList<QTableView*> tablesFor(QTableView& table)const{
        if(!selected.contains(&table)||!page)return {&table};
        QList<QTableView*> tables;
        for(const auto& view:selected)
            if(view&&view->isVisibleTo(page)&&canSelectAll(*view)&&view->selectionModel()->hasSelection())
                tables.append(view);
        return tables;
    }
};
TableSelection& tableSelection(){static TableSelection selection;return selection;}

QStringList appendClipboardTable(QString& html,const Rows& rows,bool headings){
    QStringList lines;
    html+=QStringLiteral("<table cellspacing=\"0\" cellpadding=\"4\" style=\"border-collapse:collapse;\">");
    QLocale locale;
    locale.setNumberOptions(locale.numberOptions()|QLocale::OmitGroupSeparator);
    for(qsizetype index=0;index<rows.size();++index){
        const bool heading=headings&&index==0;
        QStringList fields;
        html+="<tr>";
        for(const auto& value:rows[index]){
            const bool numeric=number(value);
            const bool boolean=value.typeId()==QMetaType::Bool;
            QString text;
            if(numeric){
                fields.append(locale.toString(value.toDouble(),'g',17));
                text=fields.last();
            }else if(boolean){
                text=value.toBool()?"TRUE":"FALSE";
                fields.append(text);
            }else{
                text=value.toString();
                const auto prefix=text.trimmed().left(1);
                fields.append(quoted(!prefix.isEmpty()&&QStringLiteral("=+-@").contains(prefix)?"'"+text:text));
            }
            text.replace(QStringLiteral("\r\n"),QStringLiteral("\n")).replace('\r','\n');
            const auto escaped=text.toHtmlEscaped();
            html+=heading?QStringLiteral("<td bgcolor=\"#265B50\" align=\"left\""):QStringLiteral("<td");
            if(numeric)html+=QStringLiteral(" x:num=\"")+QString::number(value.toDouble(),'g',17)+'"';
            else if(!boolean&&!text.isEmpty()){
                // Office's HTML importer can read the stored string separately
                // from the rendered text. Keep the two representations equal.
                auto stored=escaped;
                html+=QStringLiteral(" x:str=\"")+stored.replace('\n',"&#10;").replace('\t',"&#9;")+'"';
            }
            if(numeric&&!heading)html+=QStringLiteral(" align=\"right\"");
            html+=QStringLiteral(" style=\"font-family:Calibri, sans-serif;font-size:11pt;vertical-align:middle;");
            if(heading)html+=QStringLiteral("background-color:#265B50;color:#FFFFFF;font-weight:bold;text-align:left;");
            else{
                html+=QStringLiteral("color:#20332E;border-bottom:1px solid #D6E3DD;");
                html+=numeric?QStringLiteral("text-align:right;"):QStringLiteral("text-align:left;");
            }
            if(!numeric&&!boolean)html+=QStringLiteral("mso-number-format:'\\@';");
            html+=QStringLiteral("\">");
            if(heading)html+=QStringLiteral("<b><font color=\"#FFFFFF\">");
            auto visible=escaped;
            html+=visible.replace('\n',"<br>");
            if(heading)html+=QStringLiteral("</font></b>");
            html+=QStringLiteral("</td>");
        }
        lines.append(fields.join('\t'));
        html+="</tr>";
    }
    html+="</table>";
    return lines;
}
void copy(QTableView& table,bool headings){
    QStringList text;
    // Inline cell styles travel with the fragment when the receiver discards the surrounding document.
    QString html=QStringLiteral(
        "<html xmlns:x=\"urn:schemas-microsoft-com:office:excel\"><head><meta charset=\"utf-8\"></head>"
        "<body><!--StartFragment-->");
    for(auto* view:tableSelection().tablesFor(table)){
        const auto rows=tableRows(*view,true,headings);
        if(rows.isEmpty())continue;
        if(!text.isEmpty())html+="<br>";
        text.append(appendClipboardTable(html,rows,headings).join("\r\n"));
    }
    if(text.isEmpty())return;
    auto* data=new QMimeData;
    data->setHtml(html+"<!--EndFragment--></body></html>");
    data->setText(text.join("\r\n\r\n"));
    QApplication::clipboard()->setMimeData(data);
}
class PasteHandler final:public QObject {
public:
    PasteHandler(QTableView* owner,std::function<void(const QString&)> call):QObject(owner),apply(std::move(call)){
        setObjectName("SpreadsheetPaste");
    }
    std::function<void(const QString&)> apply;
};
PasteHandler* pasteFor(const QTableView& table){
    return static_cast<PasteHandler*>(table.findChild<QObject*>(QStringLiteral("SpreadsheetPaste"),Qt::FindDirectChildrenOnly));
}
// A click on a label or on empty space need not move Qt keyboard focus.
// Clear the highlight without changing the current row or committing an editor.
void leaveTables(QWidget* target,QTableView* keep){
    auto* window=target->window();
    if(window->windowType()==Qt::Popup||qobject_cast<QMenu*>(window))return;
    for(auto* w=target;w;w=w->parentWidget()){
        if(qobject_cast<QAbstractButton*>(w)||qobject_cast<QScrollBar*>(w))return;
        if(w==window)break;
    }
    QList<QPointer<QTableView>> previous;
    for(auto* view:window->findChildren<QTableView*>()){
        if(view==keep||view->property("studio_persistent_choice").toBool()||view->window()!=window||!view->isVisible()||view->isAncestorOf(target))continue;
        if(view->selectionModel()&&view->selectionModel()->hasSelection()&&
           (!keep||view->selectionModel()!=keep->selectionModel()))previous.append(view);
    }
    tableSelection().reset(keep);
    for(const auto& view:previous)if(view)view->clearSelection();
}

class TableClipboard final:public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* receiver,QEvent* event)override{
        auto* widget=qobject_cast<QWidget*>(receiver);
        if(!widget)return false;
        const auto type=event->type();
        auto& selection=tableSelection();
        if(type==QEvent::Hide&&(widget==selection.page.data()||widget==selection.first.data()))selection.reset();
        if(type==QEvent::Show){
            if(auto* table=qobject_cast<QTableView*>(widget);table&&table->selectionMode()==QAbstractItemView::NoSelection)
                table->setSelectionMode(QAbstractItemView::ExtendedSelection);
            return false;
        }
        if(type!=QEvent::ShortcutOverride&&type!=QEvent::KeyPress&&type!=QEvent::FocusIn&&
           type!=QEvent::ContextMenu&&type!=QEvent::MouseButtonPress&&type!=QEvent::MouseButtonRelease)return false;
        auto* table=qobject_cast<QTableView*>(widget);
        for(auto* parent=widget->parentWidget();!table&&parent&&parent->window()==widget->window();parent=parent->parentWidget())
            table=qobject_cast<QTableView*>(parent);
        if(type==QEvent::FocusIn){
            const auto reason=static_cast<QFocusEvent*>(event)->reason();
            if(reason==Qt::TabFocusReason||reason==Qt::BacktabFocusReason)leaveTables(widget,table);
            return false;
        }
        if(type==QEvent::MouseButtonPress){
            const auto button=static_cast<QMouseEvent*>(event)->button();
            // Ignore events propagated from a child to a containing panel.
            if(button!=Qt::RightButton&&!widget->childAt(static_cast<QMouseEvent*>(event)->position().toPoint()))
                leaveTables(widget,table);
        }
        const bool tableFocus=table&&(widget==table||widget==table->viewport());
        if(type==QEvent::KeyPress){
            const auto* key=static_cast<QKeyEvent*>(event);
            const bool modifier=key->key()==Qt::Key_Control||key->key()==Qt::Key_Shift||
                key->key()==Qt::Key_Alt||key->key()==Qt::Key_Meta;
            if(!modifier&&!(tableFocus&&(key->matches(QKeySequence::SelectAll)||key->matches(QKeySequence::Copy))))
                selection.reset(key->key()==Qt::Key_Escape?nullptr:table);
        }
        if(!table||!table->model()||!table->selectionModel())return false;
        if(type==QEvent::ContextMenu){
            return tableFocus&&!table->property("studio_table_navigation").toBool()&&
                tableMenu(*table,*static_cast<QContextMenuEvent*>(event));
        }
        if(type==QEvent::MouseButtonPress||type==QEvent::MouseButtonRelease){
            const auto* mouse=static_cast<QMouseEvent*>(event);
            if(widget==table->viewport()&&mouse->button()==Qt::RightButton&&
               table->contextMenuPolicy()==Qt::DefaultContextMenu&&!table->property("studio_table_navigation").toBool())
                return true;
            auto* header=table->horizontalHeader();
            const bool multi=table->selectionMode()==QAbstractItemView::ExtendedSelection||
                             table->selectionMode()==QAbstractItemView::MultiSelection;
            if(!multi||widget!=header->viewport()||mouse->button()!=Qt::LeftButton||
               !mouse->modifiers().testFlag(Qt::ControlModifier)||
               table->selectionBehavior()!=QAbstractItemView::SelectItems)return false;
            const int c=header->logicalIndexAt(mouse->position().toPoint());
            const int last=table->model()->rowCount(table->rootIndex())-1;
            if(c<0||last<0)return false;
            if(type==QEvent::MouseButtonPress)return true;
            const auto first=table->model()->index(0,c,table->rootIndex());
            table->selectionModel()->select(QItemSelection(first,table->model()->index(last,c,table->rootIndex())),
                table->selectionModel()->isColumnSelected(c,table->rootIndex())?QItemSelectionModel::Deselect:QItemSelectionModel::Select);
            table->setFocus();
            return true;
        }
        auto* key=static_cast<QKeyEvent*>(event);
        const bool apply=type==QEvent::KeyPress;
        if(tableFocus&&key->matches(QKeySequence::SelectAll)&&canSelectAll(*table)){
            if(apply&&!key->isAutoRepeat())selection.selectAll(*table);
        }else if(key->matches(QKeySequence::Paste)){
            auto* handler=pasteFor(*table);
            if(!handler)return false;
            const auto text=QApplication::clipboard()->text();
            if(!text.contains('\t')&&!text.contains('\n'))return false;
            if(apply)handler->apply(text);
        }else if(tableFocus&&key->matches(QKeySequence::Copy)){
            if(apply){
                copy(*table,true);
                if(selection.selected.isEmpty())selection.reset(table);
            }
        }else return false;
        event->accept();
        return true;
    }
};

QString columnName(int i){
    QString name;
    do{name.prepend(QChar('A'+i%26));i=i/26-1;}while(i>=0);
    return name;
}
constexpr auto packageRel="http://schemas.openxmlformats.org/package/2006/relationships";
constexpr auto officeRel="http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr auto sheetNs="http://schemas.openxmlformats.org/spreadsheetml/2006/main";
// Widths use the digit width of the Normal style (Calibri 11 at 96 DPI).
// Allow extra room for fallback fonts, cell padding, and rounded dimensions.
constexpr double digitPixels=7;
constexpr double widthPadding=16;
constexpr double fallbackAllowance=1.12;
constexpr double minimumWidth=10;
constexpr double maximumWidth=78;
constexpr double maximumRowHeight=409;

const QByteArray workbookStyles=R"xml(<?xml version="1.0" encoding="UTF-8"?>
<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
  <fonts count="2">
    <font><sz val="11"/><color rgb="FF20332E"/><name val="Calibri"/></font>
    <font><b/><sz val="11"/><color rgb="FFFFFFFF"/><name val="Calibri"/></font>
  </fonts>
  <fills count="3">
    <fill><patternFill patternType="none"/></fill>
    <fill><patternFill patternType="gray125"/></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FF265B50"/><bgColor indexed="64"/></patternFill></fill>
  </fills>
  <borders count="2">
    <border><left/><right/><top/><bottom/><diagonal/></border>
    <border><left/><right/><top/><bottom style="thin"><color rgb="FFD6E3DD"/></bottom><diagonal/></border>
  </borders>
  <cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>
  <cellXfs count="4">
    <xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>
    <xf numFmtId="0" fontId="1" fillId="2" borderId="0" xfId="0" applyFont="1" applyFill="1" applyAlignment="1">
      <alignment horizontal="left" vertical="center" wrapText="1"/>
    </xf>
    <xf numFmtId="0" fontId="0" fillId="0" borderId="1" xfId="0" applyBorder="1" applyAlignment="1">
      <alignment horizontal="left" vertical="center" wrapText="1"/>
    </xf>
    <xf numFmtId="0" fontId="0" fillId="0" borderId="1" xfId="0" applyBorder="1" applyAlignment="1">
      <alignment horizontal="right" vertical="center"/>
    </xf>
  </cellXfs>
  <cellStyles count="1"><cellStyle name="Normal" xfId="0" builtinId="0"/></cellStyles>
</styleSheet>)xml";

QStringList displayLines(const QVariant& value){
    auto text=value.toString();
    text.replace(QStringLiteral("\r\n"),QStringLiteral("\n")).replace('\r','\n');
    return text.split('\n');
}
QList<double> worksheetWidths(const Rows& rows,const QFont& normal,const QFont& header){
    const QFontMetricsF bodyMetrics(normal),headerMetrics(header);
    QList<double> widths;
    for(qsizetype row=0;row<rows.size();++row){
        const auto& cells=rows[row];
        while(widths.size()<cells.size())widths.append(minimumWidth);
        for(qsizetype col=0;col<cells.size();++col){
            const auto& cell=cells[col];
            if(cell.isNull()||widths[col]>=maximumWidth)continue;
            const auto& metrics=row==0?headerMetrics:bodyMetrics;
            double pixels=0;
            if(number(cell)){
                // Include the full stored number when estimating space for General format.
                pixels=QString::number(cell.toDouble(),'g',17).size()*metrics.horizontalAdvance('0');
            }else for(const auto& line:displayLines(cell))
                pixels=std::max(pixels,metrics.horizontalAdvance(line));
            const double width=std::ceil((pixels*fallbackAllowance+widthPadding)/digitPixels);
            widths[col]=std::clamp(width,widths[col],maximumWidth);
        }
    }
    return widths;
}
double worksheetRowHeight(const QList<QVariant>& row,const QList<double>& widths,const QFont& font,bool heading){
    const QFontMetricsF metrics(font);
    int lines=1;
    for(qsizetype col=0;col<row.size();++col){
        const auto& cell=row[col];
        if(cell.isNull()||number(cell)||cell.typeId()==QMetaType::Bool)continue;
        const qreal available=(widths[col]*digitPixels-widthPadding)/fallbackAllowance;
        int wrapped=0;
        for(const auto& line:displayLines(cell)){
            if(metrics.horizontalAdvance(line)<=available){++wrapped;continue;}
            QTextLayout layout(line,font);
            QTextOption option;
            option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            layout.setTextOption(option);
            layout.beginLayout();
            for(auto next=layout.createLine();next.isValid();next=layout.createLine()){
                next.setLineWidth(available);
                ++wrapped;
            }
            layout.endLayout();
        }
        lines=std::max(lines,wrapped);
    }
    // XLSX row heights are points. Reserve more leading than the nominal font
    // requires so multi-line cells also fit in Excel with a substitute font.
    const double linePoints=std::max(16.,metrics.lineSpacing()*.75);
    return std::clamp(std::ceil(linePoints*lines+5),heading?25.:21.,maximumRowHeight);
}

QByteArray xml(const std::function<void(QXmlStreamWriter&)>& write){
    QByteArray bytes;QXmlStreamWriter out(&bytes);
    out.writeStartDocument();write(out);out.writeEndDocument();
    return out.hasError()?QByteArray{}:bytes;
}
quint32 crc(const QByteArray& data){
    static const auto table=[]{
        std::array<quint32,256> values{};
        for(quint32 i=0;i<256;++i){
            quint32 n=i;
            for(int bit=0;bit<8;++bit)n=(n>>1)^((n&1)?0xedb88320u:0);
            values[i]=n;
        }
        return values;
    }();
    quint32 value=0xffffffffu;
    for(unsigned char c:data)value=(value>>8)^table[(value^c)&255];
    return value^0xffffffffu;
}
// XLSX uses an OPC package. Store the six small XML part types without
// compression so the same writer works with every supported Qt deployment.
class Package {
public:
    explicit Package(QIODevice& device):device_(device),out_(&device){out_.setByteOrder(QDataStream::LittleEndian);}
    bool part(QByteArray name,const QByteArray& bytes){
        if(bytes.isEmpty()||quint64(device_.pos())+bytes.size()+name.size()+30>0xffffffffu)return false;
        const auto offset=quint32(device_.pos()),size=quint32(bytes.size()),checksum=crc(bytes);
        out_<<quint32(0x04034b50)<<quint16(20)<<quint16(0)<<quint16(0)<<quint16(0)<<quint16(33)
            <<checksum<<size<<size<<quint16(name.size())<<quint16(0);
        if(out_.writeRawData(name.constData(),name.size())!=name.size()||
           out_.writeRawData(bytes.constData(),bytes.size())!=bytes.size())return false;
        QDataStream central(&directory_,QIODevice::Append);
        central.setByteOrder(QDataStream::LittleEndian);
        central<<quint32(0x02014b50)<<quint16(20)<<quint16(20)<<quint16(0)<<quint16(0)<<quint16(0)<<quint16(33)
            <<checksum<<size<<size<<quint16(name.size())<<quint16(0)<<quint16(0)
            <<quint16(0)<<quint16(0)<<quint32(0)<<offset;
        central.writeRawData(name.constData(),name.size());
        ++count_;
        return out_.status()==QDataStream::Ok;
    }
    bool finish(){
        const auto pos=device_.pos();
        if(quint64(pos)+directory_.size()+22>0xffffffffu)return false;
        if(out_.writeRawData(directory_.constData(),directory_.size())!=directory_.size())return false;
        out_<<quint32(0x06054b50)<<quint16(0)<<quint16(0)<<count_<<count_
            <<quint32(directory_.size())<<quint32(pos)<<quint16(0);
        return out_.status()==QDataStream::Ok;
    }
private:
    QIODevice& device_;
    QDataStream out_;
    QByteArray directory_;
    quint16 count_=0;
};
}

void installClipboard(){qApp->installEventFilter(new TableClipboard(qApp));}
void acceptTablePaste(QTableView* table,std::function<void(const QString&)> paste){
    if(auto* handler=pasteFor(*table))handler->apply=std::move(paste);
    else new PasteHandler(table,std::move(paste));
}
bool tableMenu(QTableView& table,QContextMenuEvent& event){
    if(table.contextMenuPolicy()!=Qt::DefaultContextMenu||!table.model()||!table.selectionModel())return false;
    const auto index=table.indexAt(table.viewport()->mapFromGlobal(event.globalPos()));
    auto* selection=table.selectionModel();
    const bool hasSelection=selection->hasSelection();
    if(!hasSelection&&index.isValid())selection->setCurrentIndex(index,QItemSelectionModel::NoUpdate);
    const bool canCopy=selection->hasSelection()||table.currentIndex().isValid();
    const bool hasRows=table.model()->rowCount(table.rootIndex())>0;
    auto* handler=pasteFor(table);
    if(!canCopy&&!hasRows&&!handler)return false;
    auto* menu=new QMenu(&table);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if(canCopy){
        menu->addAction(uiText("复制（含表头）"),&table,[&table]{copy(table,true);});
        menu->addAction(uiText("复制"),&table,[&table]{copy(table,false);})->setObjectName("SpreadsheetCopyData");
    }
    if(hasRows){
        const auto caption=uiText("导出选区为 Excel…");
        auto* action=menu->addAction(caption,&table,[view=QPointer<QTableView>(&table)]{
            if(!view||!view->selectionModel()||!view->selectionModel()->hasSelection())return;
            // The file dialog can run while the selection or model changes.
            const auto tables=tableSelection().tablesFor(*view);
            const QString baseName=uiText("表格数据");
            QList<Sheet> sheets;
            for(auto* table:tables){
                auto rows=tableRows(*table,true,true);
                if(rows.isEmpty())continue;
                const auto name=tables.size()==1?baseName:baseName+" "+QString::number(sheets.size()+1);
                sheets.append({name,std::move(rows)});
            }
            if(sheets.isEmpty())return;
            const auto path=studioSaveFile(view,uiText("导出 Excel"),preferenceFileLocation("export"),"Excel (*.xlsx)");
            if(path.isEmpty()||!view)return;
            const auto error=writeWorkbook(path,sheets);
            if(error.isEmpty())return;
            auto* message=new QMessageBox(QMessageBox::Warning,uiText("导出 Excel"),error,QMessageBox::Ok,view);
            message->setAttribute(Qt::WA_DeleteOnClose);showStudioDialog(*message);
        });
        action->setObjectName("SpreadsheetExportSelection");
        action->setEnabled(hasSelection);
        setStudioFormatMenuAction(menu,action,"xlsx");
        action->setProperty("studio_menu_icon_only",true);
        action->setToolTip(caption);
        menu->setToolTipsVisible(true);
    }
    if(handler){
        auto* action=menu->addAction(uiText("粘贴重量项目…"),handler,[handler]{handler->apply(QApplication::clipboard()->text());});
        action->setEnabled(!QApplication::clipboard()->text().isEmpty());
    }
    menu->popup(event.globalPos());
    return true;
}

Rows tableRows(const QTableView& table,bool selected,bool headers){
    const auto* model=table.model();
    if(!model||!table.selectionModel())return {};
    const auto root=table.rootIndex();
    const auto* selection=table.selectionModel();
    const auto current=table.currentIndex();
    const auto ranges=selection->selection();
    const bool useCurrent=ranges.isEmpty()&&current.isValid();
    QList<int> rows,columns;
    for(int i=0;i<table.verticalHeader()->count();++i){
        const int row=table.verticalHeader()->logicalIndex(i);
        if(table.isRowHidden(row))continue;
        if(!selected||(useCurrent&&current.row()==row)||std::any_of(ranges.begin(),ranges.end(),
            [=](const auto& range){return row>=range.top()&&row<=range.bottom();}))rows.append(row);
    }
    for(int i=0;i<table.horizontalHeader()->count();++i){
        const int col=table.horizontalHeader()->logicalIndex(i);
        if(table.isColumnHidden(col))continue;
        if(!selected||(useCurrent&&current.column()==col)||std::any_of(ranges.begin(),ranges.end(),
            [=](const auto& range){return col>=range.left()&&col<=range.right();}))columns.append(col);
    }
    if(rows.isEmpty()||columns.isEmpty())return {};
    const bool includeRowLabels=!selected&&!table.verticalHeader()->isHidden()&&
        model->headerData(rows.first(),Qt::Vertical,ValueRole).isValid();
    Rows result;
    if(headers){
        QList<QVariant> names;
        if(includeRowLabels)names.append(uiText("行"));
        for(int col:columns)names.append(studioSpreadsheetHeading(&table,col));
        result.append(std::move(names));
    }
    for(int row:rows){
        QList<QVariant> values;values.reserve(columns.size());
        if(includeRowLabels)values.append(model->headerData(row,Qt::Vertical,ValueRole));
        for(int col:columns){
            const auto index=model->index(row,col,root);
            values.append(!selected||(useCurrent&&index==current)||selection->isSelected(index)?cell(index):QVariant{});
        }
        result.append(std::move(values));
    }
    return result;
}

QList<QStringList> parseTsv(const QString& text){
    QList<QStringList> result;
    QStringList row;
    QString value;
    bool quote=false,closed=false;
    for(qsizetype i=0;i<text.size();++i){
        const QChar c=text[i];
        if(quote){
            if(c!='"')value+=c;
            else if(i+1<text.size()&&text[i+1]=='"'){value+='"';++i;}
            else {quote=false;closed=true;}
        }else if(c=='\t'||c=='\r'||c=='\n'){
            row.append(value);value.clear();closed=false;
            if(c!='\t'){
                result.append(row);row.clear();
                if(c=='\r'&&i+1<text.size()&&text[i+1]=='\n')++i;
            }
        }else if(closed)return {};
        else if(c=='"'&&value.isEmpty())quote=true;
        else value+=c;
    }
    if(quote)return {};
    if(!row.isEmpty()||!value.isEmpty()||closed){row.append(value);result.append(row);}
    return result;
}

QString writeWorkbook(const QString& path,const QList<Sheet>& sheets){
    const auto failed=[] {return uiText("无法写入 Excel 工作簿。");};
    if(sheets.isEmpty()||sheets.size()>1000)return failed();
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly))return file.errorString();
    Package zip(file);
    const auto part=[&](const QByteArray& name,const auto& contents){return zip.part(name,xml(contents));};
    const auto relation=[](QXmlStreamWriter& w,const QString& id,const QString& type,const QString& target){
        w.writeEmptyElement("Relationship");w.writeAttribute("Id",id);
        w.writeAttribute("Type",QString(officeRel)+'/'+type);w.writeAttribute("Target",target);
    };
    const auto id=[](int i){return "rId"+QString::number(i+1);};
    const auto sheetPath=[](int i){return QString("worksheets/sheet%1.xml").arg(i+1);};
    if(!part("[Content_Types].xml",[&](auto& w){
        w.writeStartElement("Types");w.writeDefaultNamespace("http://schemas.openxmlformats.org/package/2006/content-types");
        w.writeEmptyElement("Default");w.writeAttribute("Extension","rels");w.writeAttribute("ContentType","application/vnd.openxmlformats-package.relationships+xml");
        const auto override=[&](const QString& path,const QString& type){
            w.writeEmptyElement("Override");w.writeAttribute("PartName",path);w.writeAttribute("ContentType",type);
        };
        override("/xl/workbook.xml","application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml");
        override("/xl/styles.xml","application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml");
        for(int i=0;i<sheets.size();++i)override("/xl/"+sheetPath(i),"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml");
        w.writeEndElement();
    })||!part("_rels/.rels",[&](auto& w){
        w.writeStartElement("Relationships");w.writeDefaultNamespace(packageRel);relation(w,id(0),"officeDocument","xl/workbook.xml");w.writeEndElement();
    })||!part("xl/_rels/workbook.xml.rels",[&](auto& w){
        w.writeStartElement("Relationships");w.writeDefaultNamespace(packageRel);
        for(int i=0;i<sheets.size();++i)relation(w,id(i),"worksheet",sheetPath(i));
        relation(w,id(sheets.size()),"styles","styles.xml");
        w.writeEndElement();
    })||!part("xl/workbook.xml",[&](auto& w){
        w.writeStartElement("workbook");w.writeDefaultNamespace(sheetNs);w.writeNamespace(officeRel,"r");
        w.writeStartElement("bookViews");w.writeEmptyElement("workbookView");w.writeEndElement();
        w.writeStartElement("sheets");
        for(int i=0;i<sheets.size();++i){
            w.writeEmptyElement("sheet");w.writeAttribute("name",sheets[i].name);
            w.writeAttribute("sheetId",QString::number(i+1));w.writeAttribute("r:id",id(i));
        }
        w.writeEndElement();w.writeEndElement();
    })||!zip.part("xl/styles.xml",workbookStyles))return failed();
    QFont normal("Calibri");normal.setPixelSize(15);
    QFont header=normal;header.setBold(true);
    for(int i=0;i<sheets.size();++i){
        const auto& rows=sheets[i].rows;
        if(rows.size()>1048576||std::any_of(rows.begin(),rows.end(),[](const auto& row){return row.size()>16384;}))return failed();
        const auto widths=worksheetWidths(rows,normal,header);
        if(!part(("xl/"+sheetPath(i)).toLatin1(),[&](auto& w){
            w.writeStartElement("worksheet");w.writeDefaultNamespace(sheetNs);
            if(!widths.isEmpty()){
                w.writeStartElement("sheetViews");w.writeStartElement("sheetView");w.writeAttribute("workbookViewId","0");
                w.writeEmptyElement("pane");w.writeAttribute("ySplit","1");w.writeAttribute("topLeftCell","A2");
                w.writeAttribute("activePane","bottomLeft");w.writeAttribute("state","frozen");
                w.writeEmptyElement("selection");w.writeAttribute("pane","bottomLeft");
                w.writeAttribute("activeCell","A2");w.writeAttribute("sqref","A2");
                w.writeEndElement();w.writeEndElement();
                w.writeStartElement("cols");
                for(int col=0;col<widths.size();++col){
                    const auto column=QString::number(col+1);
                    w.writeEmptyElement("col");w.writeAttribute("min",column);w.writeAttribute("max",column);
                    w.writeAttribute("width",QString::number(widths[col]));w.writeAttribute("customWidth","1");
                }
                w.writeEndElement();
            }
            w.writeStartElement("sheetData");
            for(int row=0;row<rows.size();++row){
                const bool heading=row==0;
                w.writeStartElement("row");w.writeAttribute("r",QString::number(row+1));
                w.writeAttribute("ht",QString::number(worksheetRowHeight(rows[row],widths,heading?header:normal,heading)));
                w.writeAttribute("customHeight","1");
                for(int col=0;col<rows[row].size();++col){
                    const auto& value=rows[row][col];
                    if(value.isNull())continue;
                    w.writeStartElement("c");w.writeAttribute("r",columnName(col)+QString::number(row+1));
                    w.writeAttribute("s",heading?"1":number(value)?"3":"2");
                    if(number(value))w.writeTextElement("v",QString::number(value.toDouble(),'g',17));
                    else if(value.typeId()==QMetaType::Bool){
                        w.writeAttribute("t","b");w.writeTextElement("v",value.toBool()?"1":"0");
                    }
                    else{
                        w.writeAttribute("t","inlineStr");w.writeStartElement("is");w.writeStartElement("t");
                        w.writeAttribute("xml:space","preserve");w.writeCharacters(value.toString());
                        w.writeEndElement();w.writeEndElement();
                    }
                    w.writeEndElement();
                }
                w.writeEndElement();
            }
            w.writeEndElement();w.writeEndElement();
        }))return failed();
    }
    return zip.finish()&&file.commit()?QString{}:failed();
}
}
