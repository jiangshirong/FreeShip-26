// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/loading_book_editor.h"
#include "app/spreadsheet_transfer.h"
#include "app/studio_table.h"
#include "app/studio_ui.h"
#include "app/ui_language.h"
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollArea>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextTable>
#include <QToolTip>
#include <QVBoxLayout>
#include <cmath>

namespace {
QRectF renderedMenuContent(QMenu& menu,QAction& action){
    const auto snapshot=menu.grab(menu.actionGeometry(&action));
    const auto image=snapshot.toImage();
    const auto scale=snapshot.devicePixelRatio();
    int left=image.width(),right=-1;
    // Measure the rendered content away from the status gutter.
    for(int y=int(5*scale);y<image.height()-5*scale;++y){
        const auto background=image.pixel(int(4*scale),y);
        for(int x=int(6*scale);x<image.width()-26*scale;++x){
            if(image.pixel(x,y)==background)continue;
            left=qMin(left,x);
            right=qMax(right,x);
        }
    }
    return right>left?QRectF(left/scale,0,(right-left+1)/scale,1):QRectF{};
}
}

int main(int argc,char** argv){
    QApplication app(argc,argv);
    if(argc!=2||QApplication::platformName()!="offscreen")return 3;
    QLocale::setDefault(QLocale::c());
    app.setProperty("studio_motion_enabled",false);
    applyStudioTheme();
    spreadsheet::installClipboard();
    QJsonArray cases;
    bool all=true;
    const auto check=[&](const char* name,bool ok){
        cases.append(QJsonObject{{"id",name},{"status",ok?"pass":"fail"}});
        all&=ok;
    };
    const auto key=[](QWidget& widget,int k){
        QKeyEvent event(QEvent::KeyPress,k,Qt::ControlModifier);
        QApplication::sendEvent(&widget,&event);
    };
    const QString output=QString::fromUtf8(argv[1]);
    QTableWidget table(3,4);
    table.setHorizontalHeaderLabels({"Draft (m)","Excluded","LCB","Code"});
    setStudioHeaderGroups(&table,{{"Centre of buoyancy (m)",2,{"X"}}});
    constexpr double precise=1.01234567890123;
    auto* draft=new QTableWidgetItem("1.0123");
    draft->setData(spreadsheet::ValueRole,precise);table.setItem(0,0,draft);
    table.setItem(0,1,new QTableWidgetItem("Layer 0"));
    table.setItem(0,2,new NumericTableItem(-2.5));
    table.setItem(0,3,new QTableWidgetItem("=12+4"));
    table.setItem(1,0,new NumericTableItem(2.));
    table.setItem(1,2,new NumericTableItem(-3.25));
    table.setItem(2,1,new QTableWidgetItem("Unselected row"));
    configureStudioDataTable(&table);table.show();
    table.selectionModel()->select(QItemSelection(table.model()->index(0,0),table.model()->index(1,0)),QItemSelectionModel::Select);
    table.selectionModel()->select(table.model()->index(0,2),QItemSelectionModel::Select);
    table.selectionModel()->select(table.model()->index(0,3),QItemSelectionModel::Select);
    key(table,Qt::Key_C);
    auto* clipboard=QApplication::clipboard();
    auto pasted=spreadsheet::parseTsv(clipboard->text());
    check("selected-columns-and-units-included",pasted.size()==3&&pasted.first()==QStringList{"Draft (m)","Centre of buoyancy (m) X","Code"});
    check("numeric-value-keeps-precision-and-holes",pasted.size()==3&&pasted[1].value(0).toDouble()==precise&&
          pasted[1].value(1)=="-2.5"&&pasted[2].value(1).isEmpty()&&pasted[2].size()==3);
    check("clipboard-has-html-and-literal-text",clipboard->mimeData()->html().contains("x:num=")&&
          pasted.size()==3&&pasted[1].value(2)=="'=12+4");
    const auto formats=clipboard->mimeData()->formats();
    const auto styled=clipboard->mimeData()->html();
    check("styled-table-precedes-plain-text",formats.indexOf("text/html")>=0&&
        formats.indexOf("text/plain")>formats.indexOf("text/html"));
    check("windows-html-fragment-contains-the-entire-styled-table",
        styled.contains("<body><!--StartFragment--><table")&&styled.contains("</table><!--EndFragment--></body>")&&
        styled.contains("border-bottom:1px solid #D6E3DD")&&styled.contains("x:num=\"-2.5\" align=\"right\""));
    check("office-cells-store-the-same-heading-and-text-they-display",
        styled.contains("x:str=\"Draft (m)\"")&&styled.contains("x:str=\"Centre of buoyancy (m) X\"")&&
        styled.contains("x:str=\"=12+4\"")&&!styled.contains("x:str=\"\"")&&
        styled.contains("<font color=\"#FFFFFF\">Draft (m)</font>"));
    QTextDocument richTable;
    richTable.setHtml(styled);
    QTextTable* pastedTable=nullptr;
    for(auto* frame:richTable.rootFrame()->childFrames())if((pastedTable=qobject_cast<QTextTable*>(frame)))break;
    check("rich-paste-renders-header-and-preserves-the-selection",
        pastedTable&&pastedTable->rows()==3&&pastedTable->columns()==3&&
        pastedTable->cellAt(0,0).format().background().color()==QColor("#265B50")&&
        pastedTable->cellAt(0,0).firstCursorPosition().block().text()=="Draft (m)");
    const auto local=table.visualRect(table.model()->index(0,1)).center();
    const auto openMenu=[&]{
        const auto global=table.viewport()->mapToGlobal(local);
        QMouseEvent press(QEvent::MouseButtonPress,local,global,Qt::RightButton,Qt::RightButton,Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease,local,global,Qt::RightButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(table.viewport(),&press);
        QApplication::sendEvent(table.viewport(),&release);
        QContextMenuEvent context(QContextMenuEvent::Mouse,local,global);
        QApplication::sendEvent(table.viewport(),&context);
        for(auto* menu:table.findChildren<QMenu*>(Qt::FindDirectChildrenOnly))
            if(menu->isVisible())return menu;
        return static_cast<QMenu*>(nullptr);
    };
    QPointer<QMenu> menu=openMenu();
    check("right-clicking-an-unselected-cell-preserves-the-highlighted-range",
          table.selectionModel()->selectedIndexes().size()==4&&
          !table.selectionModel()->isSelected(table.model()->index(0,1)));
    auto* dataOnly=menu?menu->findChild<QAction*>("SpreadsheetCopyData"):nullptr;
    auto* withHeaders=menu&&!menu->actions().isEmpty()?menu->actions().first():nullptr;
    const auto plainInk=dataOnly?renderedMenuContent(*menu,*dataOnly):QRectF();
    const auto headedInk=withHeaders?renderedMenuContent(*menu,*withHeaders):QRectF();
    check("table-menu-left-aligns-copy-captions",!plainInk.isEmpty()&&!headedInk.isEmpty()&&
          plainInk.left()<=16&&std::abs(plainInk.left()-headedInk.left())<=2);
    check("data-only-command-is-labelled-copy",dataOnly&&dataOnly->text()==uiText("复制"));
    if(dataOnly)dataOnly->trigger();
    check("copy-data-only-skips-headings",dataOnly&&spreadsheet::parseTsv(clipboard->text()).size()==2&&
          spreadsheet::parseTsv(clipboard->text()).first().value(0).toDouble()==precise);
    const auto valuesOnly=clipboard->mimeData()->html();
    check("copy-data-only-keeps-body-style-without-header",
        valuesOnly.contains("border-bottom:1px solid #D6E3DD")&&!valuesOnly.contains("bgcolor=\"#265B50\"")&&
        !valuesOnly.contains("x:str=\"Draft (m)\""));
    QAction* excelExport=nullptr;
    if(menu){
        for(auto* action:menu->actions()){
            if(action->toolTip().contains("Excel"))excelExport=action;
        }
    }
    check("table-menu-uses-icon-only-xlsx-export",excelExport&&excelExport->isEnabled()&&
          excelExport->icon().name()=="studio-format:XLSX"&&
          excelExport->property("studio_menu_icon_only").toBool()&&
          excelExport->property("studio_opens_dialog").toBool()&&
          !excelExport->menu()&&excelExport->objectName()=="SpreadsheetExportSelection");
    if(excelExport){
        const auto ink=renderedMenuContent(*menu,*excelExport);
        check("table-menu-centers-rendered-xlsx-icon",!ink.isEmpty()&&
              std::abs(ink.center().x()-menu->actionGeometry(excelExport).width()/2.)<=3);
        const auto hover=menu->actionGeometry(excelExport).center();
        QHelpEvent help(QEvent::ToolTip,hover,menu->mapToGlobal(hover));
        QApplication::sendEvent(menu,&help);
        check("table-menu-xlsx-hover-identifies-excel-export",QToolTip::isVisible()&&
              QToolTip::text()==excelExport->toolTip());
        QToolTip::hideText();
        menu->grab().save(output+"/table-menu.png");
    }
    const auto exportThroughMenu=[](QAction* action,const QString& path){
        if(!action||!action->isEnabled())return false;
        QTimer choose;
        choose.setSingleShot(true);
        QObject::connect(&choose,&QTimer::timeout,&choose,[&]{
            if(auto* picker=qobject_cast<QFileDialog*>(frontStudioDialog())){
                if(auto* fileName=picker->findChild<QLineEdit*>("fileNameEdit")){
                    fileName->setText(path);
                    QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
                }
            }
        });
        QTimer::singleShot(1500,&choose,[]{
            if(auto* dialog=frontStudioDialog())dialog->reject();
        });
        choose.start(30);
        action->trigger();
        return QFile::exists(path);
    };
    check("xlsx-icon-directly-saves-the-selection",exportThroughMenu(excelExport,output+"/selected.xlsx"));
    if(menu)menu->close();
    table.clearSelection();
    menu=openMenu();
    auto* noSelection=menu?menu->findChild<QAction*>("SpreadsheetExportSelection"):nullptr;
    check("opening-menu-without-selection-does-not-select-or-enable-export",noSelection&&
          !noSelection->isEnabled()&&!table.selectionModel()->hasSelection());
    if(menu)menu->close();
    QMenu formatsMenu;
    auto* objImport=formatsMenu.addAction("Wavefront OBJ");
    auto* dxfExport=formatsMenu.addAction("DXF");
    setStudioFormatMenuAction(&formatsMenu,objImport,"obj",true);
    setStudioFormatMenuAction(&formatsMenu,dxfExport,"dxf");
    formatsMenu.popup(table.mapToGlobal(QPoint(15,15)));
    formatsMenu.setActiveAction(nullptr);
    const auto importInk=renderedMenuContent(formatsMenu,*objImport);
    const auto exportInk=renderedMenuContent(formatsMenu,*dxfExport);
    check("format-menu-left-aligns-icons-with-captions",!importInk.isEmpty()&&!exportInk.isEmpty()&&
          std::abs(importInk.left()-12)<=3&&std::abs(exportInk.left()-importInk.left())<=1);
    formatsMenu.close();
    const QString path=output+"/table.xlsx";
    const QString longNote=QStringLiteral("静水力计算沿用当前模型的几何和单位。").repeated(15);
    check("writes-workbook",spreadsheet::writeWorkbook(path,{{"Results",spreadsheet::tableRows(table,false,true)},
        {"Conditions",{{"Parameter","Value","Unit"},{"Density",1.025,"t/m³"},
                       {"Calculation description",longNote+"\nSecond line",QString()}}}}).isEmpty());
    check("quoted-and-empty-tsv-fields",spreadsheet::parseTsv("\"A\tB\"\t\"C\"\"D\"\t\r\n")==QList<QStringList>{{"A\tB","C\"D",""}});

    {
        QTabWidget tabs;
        auto* scroll=new QScrollArea;
        auto* page=new QWidget;
        auto* layout=new QVBoxLayout(page);
        auto* first=new QTableWidget(2,2,page);
        auto* second=new QTableWidget(2,2,page);
        auto* hidden=new QTableWidget(2,2,page);
        for(auto* grid:{first,second,hidden}){
            configureStudioDataTable(grid);
            grid->setMinimumHeight(180);
            layout->addWidget(grid);
        }
        hidden->hide();
        first->setHorizontalHeaderLabels({"First heading","First value"});
        second->setHorizontalHeaderLabels({"Second heading","Second value"});
        first->setItem(0,0,new QTableWidgetItem("First cell"));
        second->setItem(0,0,new QTableWidgetItem("Second cell"));
        scroll->setWidget(page);
        scroll->setWidgetResizable(true);
        tabs.addTab(scroll,"Report");
        auto* inactive=new QTableWidget(2,2);
        configureStudioDataTable(inactive);
        tabs.addTab(inactive,"Other page");
        tabs.resize(500,240);
        tabs.show();
        QApplication::processEvents();

        first->setFocus();
        first->setCurrentCell(0,0);
        const auto selectionSize=[](const QTableWidget* grid){
            return grid->selectionModel()->selectedIndexes().size();
        };
        key(*first,Qt::Key_A);
        check("first-select-all-only-selects-current-table",selectionSize(first)==4&&selectionSize(second)==0);
        QKeyEvent repeat(QEvent::KeyPress,Qt::Key_A,Qt::ControlModifier,QStringLiteral("a"),true);
        QApplication::sendEvent(first,&repeat);
        check("select-all-hold-does-not-select-other-tables",selectionSize(second)==0);
        key(*first,Qt::Key_A);
        check("second-select-all-reaches-tables-below-scroll",
              second->mapTo(scroll->viewport(),QPoint()).y()>=scroll->viewport()->height()&&
              selectionSize(first)==4&&selectionSize(second)==4);
        check("page-selection-excludes-hidden-and-inactive-tables",selectionSize(hidden)==0&&selectionSize(inactive)==0);
        key(*first,Qt::Key_C);
        const auto pageText=clipboard->text();
        const auto firstHeading=pageText.indexOf("First heading");
        const auto secondHeading=pageText.indexOf("Second heading");
        check("page-selection-copy-includes-each-table-in-page-order",
              firstHeading==0&&secondHeading>0&&pageText.contains("First cell")&&pageText.contains("Second cell")&&
              pageText.contains("\r\n\r\n")&&clipboard->mimeData()->html().count("<table")==2);
        scroll->ensureWidgetVisible(second);
        const auto contextPoint=second->visualRect(second->model()->index(0,0)).center();
        QContextMenuEvent context(QContextMenuEvent::Mouse,contextPoint,second->viewport()->mapToGlobal(contextPoint));
        QApplication::sendEvent(second->viewport(),&context);
        QPointer<QMenu> pageMenu;
        for(auto* candidate:second->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)){
            if(!candidate->isVisible())continue;
            pageMenu=candidate;
            break;
        }
        auto* pageExport=pageMenu?pageMenu->findChild<QAction*>("SpreadsheetExportSelection"):nullptr;
        check("page-selection-exports-from-another-selected-table",exportThroughMenu(pageExport,output+"/selected-page.xlsx"));
        if(pageMenu)pageMenu->close();

        scroll->ensureWidgetVisible(first);
        const auto clicked=first->visualRect(first->model()->index(0,0)).center();
        QMouseEvent press(QEvent::MouseButtonPress,clicked,first->viewport()->mapToGlobal(clicked),
                          Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(first->viewport(),&press);
        key(*first,Qt::Key_A);
        check("cell-click-restarts-two-stage-selection",selectionSize(first)==4&&selectionSize(second)==0);
        key(*first,Qt::Key_A);
        tabs.setCurrentIndex(1);
        check("switching-tabs-clears-page-selection",selectionSize(first)==0&&selectionSize(second)==0);
        inactive->setCurrentCell(0,0);
        key(*inactive,Qt::Key_A);
        key(*inactive,Qt::Key_A);
        check("single-table-page-keeps-normal-selection",selectionSize(inactive)==4&&selectionSize(first)==0);
        QLineEdit input("Editable text",inactive->viewport());
        input.setCursorPosition(0);
        key(input,Qt::Key_A);
        check("select-all-in-editor-selects-editor-text",input.selectedText()=="Editable text");
    }

    QWidget host;
    QUndoStack undo;
    const QJsonObject book{{"version",4},{"cases",QJsonArray{QJsonValue(QJsonArray{"Departure",QJsonArray{}})}},
        {"shared_items",QJsonArray{fs::loading::solidItem({"Hull",10.,1.,0.,0.})}},{"criteria",QJsonArray{}}};
    std::optional<QJsonObject> saved;
    loadingEditor::Workspace editor(&host,book,undo,std::make_shared<fs::ModelSnapshot>(),{},
        [&](const auto& next){saved=next;},[](const auto&){});
    host.resize(950,650);editor.casesPage()->resize(950,650);host.show();editor.casesPage()->show();
    auto* grid=host.findChild<QTableWidget*>("load_case_items");
    if(grid){
        clipboard->setText("A\t-4\t3\t0\t0");
        key(*grid,Qt::Key_V);
        check("invalid-weight-does-not-edit",grid->rowCount()==0&&undo.count()==0&&!host.findChild<QDialog*>("LoadBookPastePreview"));
        clipboard->setText("名称\tZ (m)\t重量 (kg)\tX (mm)\tY (m)\r\nCargo\t1,5\t250\t2000\t0\r\nStores\t2\t40\t1500\t-0.5");
        key(*grid,Qt::Key_V);
        auto* dialog=host.findChild<QDialog*>("LoadBookPastePreview");
        auto* preview=dialog?dialog->findChild<QTableWidget*>():nullptr;
        check("paste-previews-mapped-and-converted-data",preview&&!dialog->isModal()&&preview->rowCount()==2&&grid->rowCount()==0&&
            preview->item(0,1)->data(spreadsheet::ValueRole).toDouble()==.25&&
            preview->item(0,2)->data(spreadsheet::ValueRole).toDouble()==2.&&
            preview->item(0,4)->data(spreadsheet::ValueRole).toDouble()==1.5);
        auto* apply=dialog?dialog->findChild<QPushButton*>("LoadBookPasteApply"):nullptr;
        if(apply)apply->click();
        const auto added=saved?saved->value("cases").toArray().at(0).toArray().at(1).toArray():QJsonArray{};
        check("two-rows-save-as-one-edit",added.size()==2&&added[0].toObject()["mass"]==.25&&
              added[1].toObject()["y"]==-.5&&grid->rowCount()==2&&undo.count()==1);
        undo.undo();
        check("single-undo-restores-draft",grid->rowCount()==0);
    }else check("find-real-load-editor",false);
    QFile report(QString::fromUtf8(argv[1])+"/report.json");
    if(!report.open(QIODevice::WriteOnly))return 3;
    report.write(QJsonDocument(QJsonObject{{"status",all?"pass":"fail"},{"cases",cases}}).toJson());
    return all?0:1;
}
