// Persistent hidden production workflow; native desktop acceptance is separate.
#include "studio_ui.h"
#include "main_window.h"
#include "plates_dialog.h"
#include "rotation_spotlight.h"
#include <QKeyEvent>
#include <QSettings>
#include <QPainterPath>
#include "pdf_preview_probe.h"
#include "studio_automatic_number.h"
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QMenu>
#include <QToolButton>
#include "plate_assembly.h"
#include "plate_depth_buffer.h"
#include <QPainter>
#include "layer_panel.h"
#include "ui_language.h"
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QSlider>
#include <QMouseEvent>
#include <QPushButton>
#include <QTreeWidget>
#include <QStyleOptionViewItem>
#include <QGraphicsView>
#include <QGraphicsSimpleTextItem>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLayout>
#include <QThread>
#include <QLabel>
#include <QTableWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QApplication>
#include <QStyle>
#include <QStyleOptionSpinBox>
#include <QEventLoop>
#include <algorithm>
void MainWindow::verifyPlates(const QString& request,const QString& output){
    workflow_=true;platesWorkflow_=true;workflowOutput_=QFileInfo(output).absoluteFilePath();workflowTimer_.start();
    QFile f(request);if(!f.open(QIODevice::ReadOnly)){finishWorkflow("Cannot read plate request");return;}
    platesRequest_=QJsonDocument::fromJson(f.readAll()).object();QDir().mkpath(workflowOutput_+"/views");
    ensurePolished();if(centralWidget()->layout())centralWidget()->layout()->activate();openModel(platesRequest_["model"].toString());
}
void MainWindow::platesStep(const QString& operation){
    if(operation=="closed"){captureWorkflow("after");workflowCase("plates.readonly",!session_.modified()&&!session_.canUndo()&&double(session_.model()->revision)==workflowArtifacts_["before_revision"].toDouble());finishWorkflow();return;}
    if(operation!="load")return;
    captureWorkflow("original");workflowArtifacts_["before_revision"]=double(session_.model()->revision);
    if(platesRequest_.contains("render_fixture")){
        QFile fixture(platesRequest_["render_fixture"].toString());if(!fixture.open(QIODevice::ReadOnly)){finishWorkflow("Cannot read private plate fixture");return;}
        PlatesDialog dialog(session_,true,this);dialog.resize(1500,1000);dialog.show();
        auto input=QJsonDocument::fromJson(fixture.readAll()).object();
        const auto id=session_.model()->layers.front().id;
        auto rows=input["plates"].toArray();
        for(qsizetype i=0;i<rows.size();++i){
            auto row=rows[i].toObject();
            row["name_fields"]=QJsonObject{{"layer_id",qint64(id)}};
            rows[i]=row;
        }
        input["plates"]=rows;
        dialog.layerOverrides_.insert(id,true);
        dialog.rebuildLayerTree();
        dialog.receive(input);
        if(!dialog.hasResult()){finishWorkflow(dialog.failure());return;}
        workflowArtifacts_["drag_measurement"]=dialog.measureDrag();
        for(auto* canvas:dialog.findChildren<QGraphicsView*>()){
            canvas->scale(8,8);QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            const auto image=workflowOutput_+"/views/plate-canvas-zoomed.png";
            workflowCase("drag.zoomed-canvas-picture",dialog.grab().save(image));workflowArtifacts_["canvas_zoom_image"]=image;
        }
        for(const auto* format:{"json","dxf","txt","png","pdf"})workflowCase("drag.export."+QString(format),dialog.exportFile(workflowOutput_+"/drag."+format,format).isEmpty());
        dialog.reject();captureWorkflow("after");workflowCase("drag.document-unchanged",!session_.modified());finishWorkflow();return;
    }

    QList<QAction*> candidates;for(auto*a:findChildren<QAction*>())if(a->property("operation")=="develop_plates")candidates<<a;
    if(candidates.size()!=1||!candidates[0]->isEnabled()){workflowCases_.append(QJsonObject{{"name","plate-entry"},{"status","not_run"}});finishWorkflow();return;}
    auto* timer=new QTimer(this);timer->setInterval(10);auto stage=std::make_shared<int>(0);
    connect(timer,&QTimer::timeout,this,[this,timer,stage]{
        if(!platesDialog_||session_.busy())return;
        auto* task=calculationSession("plates:develop");
        auto end=[this,timer]{timer->stop();timer->deleteLater();platesDialog_->reject();};
        if(*stage==0){
            QStringList actions;
            for(auto* button:platesDialog_->findChildren<QPushButton*>()){
                const auto action=button->property("plates_action").toString();
                if(!action.isEmpty())actions.append(action);
            }
            workflowCase("plates.toolbar-only-export",actions==QStringList{"dxf","txt","json","png","pdf","paper_model"},actions.join(", "));
            *stage=1;
        }
        if(task&&task->busy())return;
        if(*stage==2){workflowCase("plates.cancel-preserves-result",!platesDialog_->failure().isEmpty()&&platesDialog_->result()==workflowArtifacts_["plate_data"].toObject());end();return;}
        if(!platesDialog_->failure().isEmpty()){
            const auto failure=platesDialog_->failure();workflowCase("plates.expected-failure",platesRequest_["expect_failure"].toBool(),failure);
            auto* label=platesDialog_->findChild<QLabel*>("PlateStatus");workflowCase("plates.failure-warning-style",label&&label->property("studio_message_role")=="warning");
            end();return;
        }
        if(!platesDialog_->hasResult())return;
        if(platesRequest_.contains("paper_model")){
            auto* plates=platesDialog_;
            const auto controls=plates->findChildren<QPushButton*>();
            const auto entry=std::find_if(controls.cbegin(),controls.cend(),[](const auto* button){
                return button->property("plates_action")=="paper_model"&&button->isEnabled();
            });
            if(entry==controls.cend()){
                workflowCases_.append(QJsonObject{{"name","paper-model-entry"},{"status","not_run"}});
                end();return;
            }
            timer->stop();
            const bool native=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,true);
            const auto requested=platesRequest_["paper_model"].toObject();
            if(requested["english"].toBool())setUiLanguage("en");
            const QString output=workflowOutput_+"/paper-model.pdf";
            QTimer drive;
            QElapsedTimer elapsed;elapsed.start();
            bool changed=false;
            connect(&drive,&QTimer::timeout,this,[&]{
                auto* current=frontStudioDialog();
                if(elapsed.elapsed()>45000){
                    if(current&&current!=plates)current->reject();
                    return;
                }
                if(auto* chooser=qobject_cast<QFileDialog*>(current)){
                    chooser->setDirectory(workflowOutput_);
                    if(auto* name=chooser->findChild<QLineEdit*>("fileNameEdit"))name->setText("paper-model.pdf");
                    else chooser->selectFile(output);
                    QMetaObject::invokeMethod(chooser,"accept",Qt::DirectConnection);
                    return;
                }
                if(!current||current->objectName()!="PaperModelPdfSettings")return;
                if(!changed){
                    changed=true;
                    current->findChild<QComboBox*>("PaperModelJoint")->setCurrentIndex(requested["strips"].toBool()?1:0);
                    current->findChild<QDoubleSpinBox*>("PaperModelDenominator")->setValue(requested["denominator"].toDouble(20));
                    current->findChild<QCheckBox*>("PaperModelSupports")->setChecked(requested["supports"].toBool(true));
                    auto* fit=pdfScaleControls(current);
                    fit->setFitSinglePage(requested["fit"].toBool());
                    if(const int narrow=requested["width"].toInt();narrow>0)current->resize(narrow,current->height());
                    return;
                }
                auto* accept=current->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
                if(!accept->isEnabled())return;
                workflowCase("paper-model-export-icon",accept->isVisible()&&accept->text().isEmpty()&&
                    accept->property("studio_format_button").toBool()&&!accept->icon().isNull()&&
                    accept->toolTip()==uiText("导出 PDF")&&accept->accessibleName()==accept->toolTip());
                const auto* fit=pdfScaleControls(current);
                const auto* manual=current->findChild<QDoubleSpinBox*>("PaperModelDenominator");
                const auto* computed=current->findChild<QLineEdit*>("PaperModelComputedRatio");
                workflowCase("paper-model-scale-mode",fit&&fit->isVisible()&&
                    (fit->fitsSinglePage()?(computed&&computed->isVisible()&&computed->text().contains(u':')):
                     (manual&&manual->isVisible()&&manual->value()==requested["denominator"].toDouble(20))));
                auto* list=current->findChild<QTableWidget*>("PdfPreviewPages");
                auto* preview=current->findChild<QWidget*>("PdfFirstPagePreview");
                workflowCase("paper-model-page-list",list&&list->isVisible()&&
                    (fit->fitsSinglePage()?list->rowCount()==1:list->rowCount()>1));
                if(list&&preview&&list->rowCount()>1) {
                    const auto first=preview->grab().toImage();
                    list->setCurrentCell(1,0);
                    workflowCase("paper-model-page-list-changes-preview",
                        list->currentRow()==1&&first!=preview->grab().toImage());
                    list->setCurrentCell(0,0);
                }
                current->grab().save(workflowOutput_+"/views/paper-model-settings.png");
                accept->click();
            });
            drive.start(30);
            (*entry)->click();
            drive.stop();
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,native);
            workflowCase("paper-model-export-created",changed&&QFileInfo(output).size()>0);
            workflowArtifacts_["paper_model"]=output;
            end();return;
        }
        workflowCase("plates.generated-on-open",task&&platesDialog_->hasResult());
        if(platesRequest_["rotation_guide"].toBool()){
            timer->stop();
            auto* dialog=platesDialog_;
            const QString settingsPath=workflowOutput_+"/rotation-guide.ini";
            QSettings settings(settingsPath,QSettings::IniFormat);
            const auto key="tutorial/plate_rotation";
            dialog->rotationGuideSettings_=settingsPath;
            dialog->refreshState();
            const auto settle=[&]{
                QEventLoop loop;
                QTimer::singleShot(250,&loop,&QEventLoop::quit);
                loop.exec(QEventLoop::ExcludeUserInputEvents);
            };
            settle();
            auto* view=dialog->view_;
            auto* canvas=view->viewport();
            auto* card=dialog->findChild<QWidget*>("PlateRotationGuide");
            const auto active=[&]{return rotationSpotlightActive(dialog->rotationGuide_);};
            workflowCase("plates.rotation-guide-on-first-result",active()&&card&&settings.value(key).isNull());
            if(!active()||!card){end();return;}
            const auto image=workflowOutput_+"/views/plate-rotation-guide.png";
            workflowCase("plates.rotation-guide-evidence",dialog->grab().save(image));
            workflowArtifacts_["plate_rotation_guide_image"]=image;
            const auto pane=canvas->rect().adjusted(24,24,-24,-24);
            int row=-1;QPoint start,center;
            for(int y=pane.top();y<pane.bottom()&&row<0;y+=7)
                for(int x=pane.left();x<pane.right()&&row<0;x+=7){
                    const QPoint point(x,y);
                    if(card->geometry().contains(canvas->mapTo(dialog,point)))continue;
                    const int hit=dialog->plateAt(point);
                    if(hit<0)continue;
                    const auto* item=dialog->items_[hit];
                    const auto pivot=view->mapFromScene(item->mapToScene(item->boundingRect().center()));
                    if((point-pivot).manhattanLength()<35)continue;
                    row=hit;start=point;center=pivot;
                }
            workflowCase("plates.rotation-guide-canvas-interactive",row>=0&&dialog->childAt(canvas->mapTo(dialog,start))==canvas);
            if(row<0){end();return;}
            const auto mouse=[&](QEvent::Type type,QPoint p,Qt::MouseButton button,Qt::MouseButtons buttons){
                QMouseEvent event(type,p,canvas->mapToGlobal(p),button,buttons,Qt::ControlModifier);
                QApplication::sendEvent(canvas,&event);
            };
            mouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease,start,Qt::LeftButton,Qt::NoButton);
            workflowCase("plates.rotation-guide-click-keeps-guide",active()&&settings.value(key).isNull());
            const auto before=dialog->data_->plates[row].rotation;
            const QPoint arm=start-center;
            const QPoint target=start+QPoint(-arm.y(),arm.x())/5;
            mouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseMove,target,Qt::NoButton,Qt::LeftButton);
            const auto after=dialog->data_->plates[row].rotation;
            workflowCase("plates.rotation-guide-rotates-before-release",after!=before&&active());
            mouse(QEvent::MouseButtonRelease,target,Qt::LeftButton,Qt::NoButton);
            settle();
            workflowCase("plates.rotation-guide-completes-after-release",!active()&&settings.value(key)=="completed"&&
                         dialog->data_->plates[row].rotation==after);
            dialog->hide();
            dialog->show();
            settle();
            workflowCase("plates.rotation-guide-stays-dismissed-on-reopen",!active()&&settings.value(key)=="completed");
            settings.remove(key);
            dialog->rotationGuideSettings_=settingsPath;
            dialog->refreshState();
            settle();
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(canvas,&escape);
            settle();
            workflowCase("plates.rotation-guide-escape-skips",!active()&&dialog->isVisible()&&settings.value(key)=="skipped");
            end();return;
        }
        if(platesRequest_["layer_tree"].toBool()){
            timer->stop();
            auto* dialog=platesDialog_;
            auto* tree=dialog->layerTree_;
            auto* first=tree->topLevelItem(0);
            auto* second=tree->topLevelItem(1);
            auto* empty=tree->topLevelItem(2);
            const int initialCount=dialog->plateRows_.size();
            const bool initial=first&&second&&empty&&first->childCount()>=2&&second->childCount()==0&&
                empty->childCount()==0&&first->checkState(0)==Qt::Checked&&second->checkState(0)==Qt::Unchecked;
            workflowCase("plates.layer-tree-uses-initial-scope-and-all-roots",initial);
            if(!initial){end();return;}
            bool captionsOnly=first->toolTip(0).isEmpty()&&second->toolTip(0).isEmpty();
            for(int i=0;i<first->childCount();++i)captionsOnly&=first->child(i)->toolTip(0).isEmpty();
            workflowCase("plates.layer-tree-omits-repeated-name-tooltips",
                captionsOnly&&empty->toolTip(0)==uiText("无控制面"));
            auto* viewport=tree->viewport();
            const auto point=[&](QTreeWidgetItem* row,bool check){
                tree->scrollToItem(row);
                QStyleOptionViewItem option;
                option.initFrom(tree);option.widget=tree;option.rect=tree->visualItemRect(row);
                option.features=QStyleOptionViewItem::HasCheckIndicator;
                const auto rect=tree->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator,&option,tree);
                return check?rect.center():QPoint(rect.right()+12,rect.center().y());
            };
            const auto mouse=[viewport](QEvent::Type type,QPoint at){
                QMouseEvent event(type,at,viewport->mapToGlobal(at),
                    type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(viewport,&event);
            };
            const auto click=[&](QTreeWidgetItem* item,bool check){
                const auto at=point(item,check);
                mouse(QEvent::MouseButtonPress,at);
                mouse(QEvent::MouseButtonRelease,at);
            };
            const int initialPlate=dialog->currentPlate();
            click(first,false);
            const bool collapsed=!first->isExpanded();
            click(first,false);
            workflowCase("plates.layer-name-toggles-branch-only",collapsed&&first->isExpanded()&&
                first->checkState(0)==Qt::Checked&&dialog->currentPlate()==initialPlate);
            workflowCase("plates.layer-tree-has-more-vertical-space",tree->isVisible()&&tree->height()>300,QString::number(tree->height()));
            auto* child=first->child(0);
            auto* sibling=first->child(1);
            const auto start=point(child,true),stop=point(sibling,true);
            mouse(QEvent::MouseButtonPress,start);
            mouse(QEvent::MouseMove,stop);
            mouse(QEvent::MouseMove,start);
            mouse(QEvent::MouseButtonRelease,stop);
            workflowCase("plates.tree-child-checkboxes-support-sweep",child->checkState(0)==Qt::Unchecked&&
                sibling->checkState(0)==Qt::Unchecked&&first->isExpanded());
            click(sibling,true);
            const auto shown=dialog->plateIndex(sibling);
            dialog->data_->plates[shown].rotation=12;
            dialog->placePlate(shown);
            const auto before=dialog->result()["layout"].toArray();
            click(first,true);
            click(child,true);
            workflowCase("plates.unchecked-layer-disables-and-hides-children",first->checkState(0)==Qt::Unchecked&&
                first->isExpanded()&&child->isDisabled()&&sibling->isDisabled()&&child->checkState(0)==Qt::Unchecked&&
                !dialog->items_[shown]->isVisible()&&!dialog->result()["layout"].toArray()[shown].toObject()["visible"].toBool());
            dialog->grab().save(workflowOutput_+"/views/plate-layer-tree-disabled.png");
            click(first,true);
            workflowCase("plates.reenabled-layer-restores-layout-and-individual-checks",!child->isDisabled()&&
                child->checkState(0)==Qt::Unchecked&&sibling->checkState(0)==Qt::Checked&&
                dialog->result()["layout"].toArray()==before);
            const auto secondId=second->data(0,Qt::UserRole).toULongLong();
            click(second,true);
            QElapsedTimer elapsed;elapsed.start();
            while(dialog->plateRows_.size()==initialCount&&dialog->failure().isEmpty()&&elapsed.elapsed()<45000){
                QEventLoop turn;QTimer::singleShot(10,&turn,&QEventLoop::quit);turn.exec();
            }
            auto* loaded=dialog->layerRows_.value(secondId);
            const auto after=dialog->result()["layout"].toArray();
            bool preserved=after.size()>before.size();
            for(qsizetype i=0;i<before.size();++i)preserved&=after[i]==before[i];
            workflowCase("plates.lazy-layer-load-preserves-existing-plates",loaded&&loaded->childCount()>0&&
                loaded->isExpanded()&&preserved&&dialog->failure().isEmpty(),dialog->failure());
            dialog->grab().save(workflowOutput_+"/views/plate-layer-tree.png");
            end();return;
        }
        if(platesRequest_["assembly"].toBool()){
            timer->stop();
            const auto before=platesDialog_->result();
            const auto beforeFile=workflowOutput_+"/before.dxf",afterFile=workflowOutput_+"/after.dxf";
            workflowCase("assembly.before-export",platesDialog_->exportFile(beforeFile,"dxf").isEmpty());
            const auto flatPng=workflowOutput_+"/unselected.png";
            workflowCase("assembly.unselected-png",platesDialog_->exportFile(flatPng,"png").isEmpty());
            PlateDepthBuffer depth;
            for(bool reverse:{false,true}){
                depth.clear(QSize(32,32),Qt::white);
                auto triangle=[&](bool slope){
                    depth.triangle({{1,1},slope?.6f:1.f,{}},{{30,1},slope?1.5f:1.f,{}},
                                   {{1,30},slope?.6f:1.f,{}},slope?qRgb(220,30,20):qRgb(10,60,200));
                };
                triangle(reverse);triangle(!reverse);
                workflowCase(reverse?"depth.reversed-order":"depth.crossing-surfaces",
                    depth.image.pixel(4,4)==qRgb(10,60,200)&&depth.image.pixel(23,3)==qRgb(220,30,20)&&
                    !depth.visible({4,4},.7f)&&depth.visible({23,3},1.4f));
            }
            QTimer::singleShot(0,this,[this]{
                auto* preview=qobject_cast<QDialog*>(frontStudioDialog());
                if(!preview){workflowCase("assembly.modal",false);return;}
                auto* canvas=preview->findChild<QWidget*>("PlateAssemblyCanvas");
                auto* combo=preview->findChild<QComboBox*>("PlateAssemblySeams");
                auto* info=preview->findChild<QLabel*>("PlateAssemblyMeasurement");
                auto* slider=preview->findChild<QSlider*>();auto* all=preview->findChild<QCheckBox*>();
                auto* play=preview->findChild<QPushButton*>();
                if(!canvas||!combo||!slider||!info||!all||!play){workflowCase("assembly.controls",false);preview->reject();return;}
                const int seam=combo->findText("Bottom (SB) ↔ Sides (SB)");
                workflowCase("assembly.starboard-chine",seam>0);
                workflowCase("assembly.port-chine",combo->findText("Bottom (P) ↔ Sides (P)")>0);
                workflowCase("assembly.no-cross-side-chine",combo->findText("Bottom (SB) ↔ Sides (P)")<0);
                // Sample the same projected vertices that are passed to the painter.
                // One new panel enters per step; every previously seated vertex stays put.
                bool sequential=true,anchored=true,rewind=true;
                QVector<QPolygonF> priorEnd,firstFrame;
                QImage strip(540*5,270*9,QImage::Format_RGB32);strip.fill(Qt::white);
                QPainter stripPainter(&strip);
                for(int stage=0;stage<5;++stage) {
                    slider->setValue(stage*200+18);
                    auto early=plateAssemblyScreenGeometry(canvas);
                    slider->setValue(stage*200+144);
                    auto late=plateAssemblyScreenGeometry(canvas);
                    int moving=0,visible=0;
                    for(int p=0;p<early.size();++p){
                        if(early[p].isEmpty())continue;
                        ++visible;if(early[p]!=late[p])++moving;
                        if(!priorEnd.isEmpty()&&!priorEnd[p].isEmpty())
                            anchored &= early[p]==priorEnd[p]&&late[p]==priorEnd[p];
                    }
                    sequential &= visible==stage+2&&moving==1;
                    slider->setValue(stage*200+180);
                    priorEnd=plateAssemblyScreenGeometry(canvas);
                    if(stage==0)firstFrame=early;
                    for(int sub=0;sub<9;++sub){
                        slider->setValue(stage==4&&sub==8?slider->maximum():stage*200+sub*24);
                        auto frame=canvas->grab().scaled(540,270,Qt::KeepAspectRatio,Qt::SmoothTransformation);
                        frame.setDevicePixelRatio(1);
                        const int i=stage*9+sub;
                        stripPainter.drawPixmap((i%5)*540+(540-frame.width())/2,(i/5)*270+(270-frame.height())/2,frame);
                    }
                }
                stripPainter.end();strip.save(workflowOutput_+"/views/sequence-frames.png");
                slider->setValue(18);rewind=plateAssemblyScreenGeometry(canvas)==firstFrame;
                workflowCase("assembly.one-panel-per-step",sequential);
                workflowCase("assembly.installed-vertices-screen-stationary",anchored);
                workflowCase("assembly.scrub-restores-stage",rewind);
                bool hit=false,hoverVisible=false;
                // Include the entire hull when searching its selectable boundary.
                for(int y=4;y<canvas->height() && !hit;y+=4) {
                    slider->setValue(270); // interacting while the starboard chine is exposed
                    QPointF pt(canvas->width()/2.,y);
                    const int previousChoice=combo->currentIndex();
                    QMouseEvent move(QEvent::MouseMove,pt,QPointF(canvas->mapToGlobal(pt.toPoint())),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(canvas,&move);
                    const auto region=canvas->grab(QRect(pt.toPoint()-QPoint(9,9),QSize(19,19))).toImage();
                    bool localHover=false;
                    for(int row=0;row<region.height();++row)for(int col=0;col<region.width();++col)
                        localHover|=region.pixelColor(col,row)==plateHoverColor;
                    const bool hoverOnly=localHover&&combo->currentIndex()==previousChoice;
                    for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                        QMouseEvent ev(type,pt,QPointF(canvas->mapToGlobal(pt.toPoint())),Qt::LeftButton,
                            type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(canvas,&ev);
                    }
                    hit=seam>0&&combo->currentIndex()==seam;
                    if(hit)hoverVisible=hoverOnly;else combo->setCurrentIndex(0);
                }
                workflowCase("assembly.click-pairs-two-plates",hit&&!all->isChecked());
                workflowCase("assembly.preview-hover-before-click",hoverVisible);
                const auto measurement=info->text();workflowArtifacts_["measurement"]=measurement;
                workflowCase("assembly.millimetres",measurement.contains("4363.19")&&measurement.contains("4362.17")&&measurement.contains("1.02"));
                preview->grab().save(workflowOutput_+"/views/pair-flat.png");
                play->click();QEventLoop tick;QTimer::singleShot(240,&tick,&QEventLoop::quit);tick.exec();play->click();
                workflowCase("assembly.play-pause",slider->value()>0&&slider->value()<1000);
                const auto paused=slider->value();QEventLoop wait;QTimer::singleShot(65,&wait,&QEventLoop::quit);wait.exec();
                workflowCase("assembly.paused-position",slider->value()==paused);
                slider->setValue(770);preview->grab().save(workflowOutput_+"/views/pair-closing.png");
                const auto pairFrame=canvas->grab().toImage();
                slider->setValue(1000);
                workflowCase("assembly.measurement-retained",info->text()==measurement);
                all->setChecked(true);preview->grab().save(workflowOutput_+"/views/whole-hull.png");
                const auto wholeFrame=canvas->grab().toImage();
                workflowCase("assembly.scrub-and-whole-hull",wholeFrame!=pairFrame);
                const QPointF start=canvas->rect().center(),finish=start+QPointF(95,30);
                QMouseEvent press(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QMouseEvent drag(QEvent::MouseMove,finish,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease,finish,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                for(auto* event:{&press,&drag,&release})QApplication::sendEvent(canvas,event);
                workflowCase("assembly.rotate-keeps-seam",canvas->grab().toImage()!=wholeFrame&&combo->currentIndex()==seam);
                preview->reject();
            });
            platesDialog_->previewAssembly();
            auto* sheet=platesDialog_->findChild<QGraphicsView*>();
            auto* message=platesDialog_->findChild<QLabel*>("PlateStatus");
            auto hasPair=[&]{return message&&message->text().contains("Bottom (SB)")&&message->text().contains("Sides (SB)")&&message->text().contains("1.02");};
            workflowCase("assembly.preview-selection-to-sheet",hasPair());
            if(sheet&&message){
                auto sendMouse=[&](QEvent::Type type,QPoint pos,Qt::MouseButtons buttons,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
                    QMouseEvent event(type,QPointF(pos),QPointF(sheet->viewport()->mapToGlobal(pos)),
                        type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,buttons,modifiers);
                    QApplication::sendEvent(sheet->viewport(),&event);
                };
                auto tap=[&](QPoint pos){
                    sendMouse(QEvent::MouseButtonPress,pos,Qt::LeftButton);
                    sendMouse(QEvent::MouseButtonRelease,pos,Qt::NoButton);
                };
                auto* layers=platesDialog_->layerTree_;
                auto cleared=[&]{return platesDialog_->currentPlate()<0&&sheet->scene()->selectedItems().isEmpty();};
                auto locatePair=[&]{
                    for(int y=2;y<sheet->viewport()->height()&&!hasPair();y+=2)tap({sheet->viewport()->width()/2,y});
                };
                tap({2,2});
                workflowCase("assembly.sheet-clears-selection",!hasPair());
                locatePair();
                workflowCase("assembly.sheet-clicks-paired-edge",hasPair()&&cleared());
                if(hasPair()){
                    const int index=platesDialog_->seam_;
                    const auto& pair=platesDialog_->seams_[index];
                    const auto& plates=platesDialog_->data_->plates;
                    bool corresponding=pair.longitudinal&&pair.ends.size()==2;
                    for(const auto [a,b]:pair.ends)
                        corresponding &= plates[pair.left].original[a]==plates[pair.right].original[b];
                    workflowCase("assembly.corresponding-ends",corresponding&&
                        plates[pair.left].original[pair.ends.first().first].x()<plates[pair.left].original[pair.ends.last().first].x());
                    auto sample=[&](int plate,bool right){
                        const auto& model=platesDialog_->data_->plates[plate];
                        const auto indices=pair.segments[pair.segments.size()/2];
                        const auto& edge=model.edges[right?indices.second:indices.first];
                        const QPointF mid=(model.points[edge.a]+model.points[edge.b])/2;
                        return sheet->mapFromScene(platesDialog_->items_[plate]->mapToScene({mid.x(),-mid.y()}));
                    };
                    const auto left=sample(pair.left,false),right=sample(pair.right,true);
                    auto nearColor=[](const QImage& img,QPoint logical,QColor color){
                        const QPoint pt=(logical*img.devicePixelRatio());
                        for(int y=pt.y()-2;y<=pt.y()+2;++y)for(int x=pt.x()-2;x<=pt.x()+2;++x)
                            if(img.valid(x,y)&&img.pixelColor(x,y)==color)return true;
                        return false;
                    };
                    auto image=sheet->viewport()->grab().toImage();
                    workflowCase("assembly.sheet-both-strokes",left!=right&&nearColor(image,left,plateSeamColor)&&nearColor(image,right,plateSeamColor));
                    image.save(workflowOutput_+"/views/sheet-seam.png");
                    tap({2,2});sendMouse(QEvent::MouseMove,left,Qt::NoButton);
                    image=sheet->viewport()->grab().toImage();
                    workflowCase("assembly.hover-local-only",platesDialog_->hovered_.seam==index&&platesDialog_->seam_<0&&cleared()&&
                        nearColor(image,left,plateHoverColor)&&!nearColor(image,right,plateHoverColor));
                    sendMouse(QEvent::MouseMove,{2,2},Qt::NoButton);
                    workflowCase("assembly.leave-edge",!platesDialog_->hovered_.valid());
                    // Probe both sides of the visible outline, then a point in the body.
                    auto* item=platesDialog_->items_[pair.left];
                    QPoint inside,outside,body;bool foundIn=false,foundOut=false,foundBody=false;
                    for(int d=1;d<35;++d)for(int sign:{-1,1}){
                        const QPoint pos=left+QPoint(0,sign*d);
                        const bool within=item->contains(item->mapFromScene(sheet->mapToScene(pos)));
                        const auto hit=platesDialog_->edgeAt(pos);
                        if(within&&!foundBody&&!hit.valid()){body=pos;foundBody=true;}
                        if(hit.plate!=pair.left||hit.seam!=index)continue;
                        if(within&&!foundIn){inside=pos;foundIn=true;}
                        if(!within&&!foundOut){outside=pos;foundOut=true;}
                    }
                    if(foundBody)tap(body);
                    workflowCase("assembly.body-selects-only-plate",foundBody&&platesDialog_->currentPlate()==pair.left&&
                        item->isSelected()&&platesDialog_->seam_<0);
                    if(foundIn)tap(inside);
                    workflowCase("assembly.inside-rim-exclusive",foundIn&&cleared()&&hasPair());
                    tap({2,2});
                    if(foundOut)tap(outside);
                    workflowCase("assembly.outside-rim-exclusive",foundOut&&cleared()&&hasPair());
                    tap({2,2});const auto original=item->pos();
                    sendMouse(QEvent::MouseButtonPress,left,Qt::LeftButton);
                    const auto displaced=left+QPoint(2*QApplication::startDragDistance(),5);
                    sendMouse(QEvent::MouseMove,displaced,Qt::LeftButton);
                    sendMouse(QEvent::MouseButtonRelease,displaced,Qt::NoButton);
                    workflowCase("assembly.edge-drag-never-moves-plate",cleared()&&platesDialog_->seam_<0&&item->pos()==original);
                }
                const auto bottoms=layers->findItems("Bottom (SB)",Qt::MatchExactly|Qt::MatchRecursive);
                if(!bottoms.isEmpty()){
                    layers->setCurrentItem(bottoms.front());
                    const int row=platesDialog_->currentPlate();
                    auto* item=platesDialog_->items_[row];
                    auto& plate=platesDialog_->data_->plates[row];
                    const double angle=plate.rotation;const bool flipped=plate.mirrored;
                    const QPointF localCenter(plate.bounds.center().x(),-plate.bounds.center().y());
                    const QPointF center=item->mapToScene(localCenter);
                    const auto offset=plate.offset;
                    auto* presets=platesDialog_->rotationPresets_;
                    sheet->viewport()->grab();
                    const auto originalName=platesDialog_->namePlacements_.value(row);
                    bool nameClearDuringDrag=true,nameLeaderFollowsPlate=false;
                    workflowCase("assembly.presets-initially-hidden",presets->isHidden());
                    auto dragSide=[&](int side){
                        const QPoint start=sheet->mapFromScene(item->mapToScene(localCenter+QPointF(side*plate.bounds.width()*.20,0)));
                        const QPoint finish=start+QPoint(0,18);
                        sendMouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::ControlModifier);
                        sendMouse(QEvent::MouseMove,finish,Qt::LeftButton,Qt::ControlModifier);
                        const auto frame=sheet->viewport()->grab();
                        const auto name=platesDialog_->namePlacements_.value(row);
                        QPainterPath box;box.addRect(name.rect);
                        const auto screen=item->deviceTransform(sheet->viewportTransform());
                        nameClearDuringDrag&=!name.rect.isEmpty()&&!name.backed&&
                            !item->shape().intersects(screen.inverted().map(box));
                        nameLeaderFollowsPlate|=!originalName.rect.isEmpty()&&
                            QLineF(name.leader,originalName.leader).length()>1;
                        if(side>0)frame.save(workflowOutput_+"/views/rotation-name.png");
                        sendMouse(QEvent::MouseButtonRelease,finish,Qt::NoButton,Qt::ControlModifier);
                        return plate.rotation-angle;
                    };
                    const auto leftAngle=dragSide(-1);
                    plate.rotation=angle;platesDialog_->placePlate(row);
                    const auto rightAngle=dragSide(1);
                    workflowCase("assembly.ctrl-rotate-opposite-sides",leftAngle>0&&rightAngle<0);
                    workflowCase("assembly.name-avoids-rotating-plate",nameClearDuringDrag&&nameLeaderFollowsPlate);
                    workflowCase("assembly.ctrl-rotate-fixed-center",QLineF(item->mapToScene(localCenter),center).length()<1e-8&&plate.offset==offset);
                    const auto rotated=plate.rotation;
                    bool exact=presets->isVisibleTo(platesDialog_);
                    QPushButton* zero=nullptr;
                    const auto buttons=presets->findChildren<QPushButton*>();
                    for(auto* button:buttons){
                        const auto value=button->property("plate_angle").toInt();
                        if(value==0&&button->property("plate_angle").isValid())zero=button;
                        button->click();button->click();
                        exact &= plate.rotation==value&&plate.offset==offset&&
                            QLineF(item->mapToScene(localCenter),center).length()<1e-8;
                    }
                    workflowCase("assembly.presets-set-absolute-angle",exact);
                    plate.rotation=rotated;platesDialog_->placePlate(row);
                    if(zero)zero->click();
                    workflowCase("assembly.zero-restores-angle",zero&&rotated!=0.&&plate.rotation==0.&&
                                 plate.offset==offset&&plate.mirrored==flipped&&
                                 QLineF(item->mapToScene(localCenter),center).length()<1e-8);
                    platesDialog_->grab().save(workflowOutput_+"/views/rotation-presets.png");
                    plate.rotation=rotated;platesDialog_->placePlate(row);
                    const auto rightMouse=[&](QEvent::Type type,QPoint pos,Qt::MouseButtons held){
                        QMouseEvent event(type,pos,sheet->viewport()->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::RightButton,held,Qt::NoModifier);
                        QApplication::sendEvent(sheet->viewport(),&event);
                    };
                    const auto activeMenu=[&]()->QMenu*{
                        auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                        return menu&&menu->objectName()=="PlateContextMenu"?menu:nullptr;
                    };
                    const auto flipAt=[&](QPoint pos,bool capture=false){
                        rightMouse(QEvent::MouseButtonPress,pos,Qt::RightButton);
                        rightMouse(QEvent::MouseButtonRelease,pos,Qt::NoButton);
                        auto* menu=activeMenu();
                        if(!menu)return false;
                        const auto actions=menu->actions();
                        const bool ok=actions.size()==1&&actions.front()->property("plate_operation")=="mirror";
                        if(ok){
                            if(capture)menu->grab().save(workflowOutput_+"/views/plate-mirror-menu.png");
                            actions.front()->trigger();
                        }
                        menu->hide();return ok;
                    };
                    const auto transformBefore=item->transform();
                    bool noOldControl=true;for(auto* field:platesDialog_->findChildren<QCheckBox*>())noOldControl&=field->property("plate_field")!="mirror";
                    const bool selectedFlip=flipAt({2,2})&&plate.mirrored!=flipped&&item->transform()!=transformBefore;
                    workflowCase("assembly.mirror-selected-plate",noOldControl&&selectedFlip&&plate.offset==offset&&plate.rotation==rotated);
                    const bool restored=flipAt({2,2})&&plate.mirrored==flipped&&item->transform()==transformBefore;
                    platesDialog_->fit();
                    // Edge inspection clears the plate selection, unlike a blank
                    // canvas click which may preserve the sidebar's current row.
                    for(int y=2;y<sheet->viewport()->height()&&!cleared();y+=2){
                        const QPoint at(sheet->viewport()->width()/2,y);
                        if(platesDialog_->edgeAt(at).valid())tap(at);
                    }
                    const bool unselected=cleared();
                    QPoint mirrorPoint(-1,-1);
                    const auto area=sheet->mapFromScene(item->sceneBoundingRect()).boundingRect().intersected(sheet->viewport()->rect());
                    for(int y=area.top();y<=area.bottom()&&mirrorPoint.x()<0;y+=3)
                        for(int x=area.left();x<=area.right();x+=3)
                            if(platesDialog_->plateAt({x,y})==row&&item->contains(item->mapFromScene(sheet->mapToScene(QPoint(x,y))))){mirrorPoint={x,y};break;}
                    const bool directMenu=mirrorPoint.x()>=0&&flipAt(mirrorPoint,true);
                    const bool directFlip=unselected&&directMenu&&plate.mirrored!=flipped&&platesDialog_->currentPlate()==row;
                    workflowCase("assembly.mirror-direct-hit",restored&&directFlip,
                        QStringLiteral("restored=%1 unselected=%2 point=(%3,%4) menu=%5 row=%6 target=%7")
                            .arg(restored).arg(unselected).arg(mirrorPoint.x()).arg(mirrorPoint.y()).arg(directMenu).arg(platesDialog_->currentPlate()).arg(row));
                    const auto cameraOrigin=sheet->mapToScene(QPoint());
                    const bool mirrorBeforePan=plate.mirrored;
                    rightMouse(QEvent::MouseButtonPress,{2,2},Qt::RightButton);
                    rightMouse(QEvent::MouseMove,{44,35},Qt::RightButton);
                    rightMouse(QEvent::MouseButtonRelease,{44,35},Qt::NoButton);
                    const bool panned=sheet->mapToScene(QPoint())!=cameraOrigin;
                    workflowCase("assembly.right-drag-pans-without-menu",panned&&!activeMenu()&&plate.mirrored==mirrorBeforePan);
                    rightMouse(QEvent::MouseButtonPress,{44,35},Qt::RightButton);
                    rightMouse(QEvent::MouseMove,{2,2},Qt::RightButton);
                    rightMouse(QEvent::MouseButtonRelease,{2,2},Qt::NoButton);
                    tap({2,2});
                    workflowCase("assembly.presets-dismissed",presets->isHidden());
                    bool foundTransformed=false;
                    for(int i=0;i<platesDialog_->seams_.size();++i){
                        const auto& pair=platesDialog_->seams_[i];
                        const auto& plates=platesDialog_->data_->plates;
                        if(plates[pair.left].name!="Bottom (SB)"||plates[pair.right].name!="Sides (SB)")continue;
                        const auto& bottom=plates[pair.left];
                        const auto& e=bottom.edges[pair.segments[pair.segments.size()/2].first];
                        const auto mid=(bottom.points[e.a]+bottom.points[e.b])/2;
                        tap(sheet->mapFromScene(platesDialog_->items_[pair.left]->mapToScene({mid.x(),-mid.y()})));
                        foundTransformed=platesDialog_->seam_==i&&hasPair();
                        break;
                    }
                    workflowCase("assembly.transformed-sheet-pick",foundTransformed);
                    if(!bottoms.isEmpty())layers->setCurrentItem(bottoms.front());
                    plate.rotation=angle;plate.mirrored=flipped;platesDialog_->placePlate(row);locatePair();
                }
                QTimer::singleShot(0,this,[this]{
                    auto* d=qobject_cast<QDialog*>(frontStudioDialog());
                    if(!d){workflowCase("assembly.sheet-selection-to-preview",false);return;}
                    // Refreshing the sheet can write its implicitly shared plate array
                    // while the preview snapshot is still alive.
                    platesDialog_->data_->plates.detach();
                    auto* choice=d->findChild<QComboBox*>("PlateAssemblySeams");
                    workflowCase("assembly.sheet-selection-to-preview",choice&&choice->currentText()=="Bottom (SB) ↔ Sides (SB)");
                    d->reject();
                });platesDialog_->previewAssembly();
                auto highlighted=workflowOutput_+"/selected.png";
                workflowCase("assembly.print-excludes-highlights",platesDialog_->exportFile(highlighted,"png").isEmpty()&&QImage(flatPng)==QImage(highlighted));
            }
            workflowCase("assembly.layout-preserved",before==platesDialog_->result());
            workflowCase("assembly.after-export",platesDialog_->exportFile(afterFile,"dxf").isEmpty());
            QFile a(beforeFile),b(afterFile);
            workflowCase("assembly.dxf-unchanged",a.open(QIODevice::ReadOnly)&&b.open(QIODevice::ReadOnly)&&a.readAll()==b.readAll());
            end();return;
        }
        if(platesRequest_["verify_names"].toBool()){
            const auto originalLanguage=uiLanguage();
            QJsonObject observed;
            for(const auto& language:supportedUiLanguageIds()){
                if(!setUiLanguage(language).isEmpty()){finishWorkflow("Plate language catalog unavailable");return;}
                QJsonArray rows,canvas;
                for(const auto* row:platesDialog_->plateRows_)if(row)rows.append(row->text(0));
                if(auto* view=platesDialog_->findChild<QGraphicsView*>())
                    for(auto* item:view->scene()->items())
                        if(auto* label=dynamic_cast<QGraphicsSimpleTextItem*>(item);label&&label->isVisible())canvas.append(label->text());
                observed[language]=QJsonObject{{"list",rows},{"canvas",canvas}};
            }
            setUiLanguage(originalLanguage);
            workflowArtifacts_["plate_names_by_language"]=observed;
            end();return;
        }
        if(platesRequest_["check_edge_error_legend"].toBool()&&!workflowArtifacts_.contains("edge_error_legend")){
            auto* button=platesDialog_->findChild<QToolButton*>("PlateViewButton");
            auto* menu=button?button->menu():nullptr;
            QAction* errors=nullptr;
            QSet<QString> fields;
            if(menu)for(auto* action:menu->actions()){
                const auto field=action->property("plate_display").toString();
                if(!field.isEmpty()&&action->isCheckable())fields.insert(field);
                if(field=="errors")errors=action;
            }
            workflowCase("plates.view-menu-toggles",button&&button->isEnabled()&&fields.size()==11&&errors);
            auto* legend=platesDialog_->findChild<QWidget*>("PlateEdgeErrorLegend");
            auto* sheet=platesDialog_->findChild<QGraphicsView*>();
            if(errors&&legend&&sheet){
                const bool initiallyHidden=legend->isHidden();
                const auto camera=sheet->viewportTransform();
                const auto viewportRect=sheet->viewport()->geometry();
                errors->trigger();
                sheet->viewport()->layout()->activate();
                legend->layout()->activate();
                const auto legendRect=legend->geometry();
                const bool visible=!legend->isHidden()&&legend->parentWidget()==sheet->viewport()&&
                    legendRect.left()>button->geometry().right()&&
                    qAbs(legendRect.center().y()-button->geometry().center().y())<=1&&sheet->viewport()->rect().contains(legendRect);
                const bool fixed=sheet->viewportTransform()==camera&&sheet->viewport()->geometry()==viewportRect;
                const auto image=workflowOutput_+"/views/plate-edge-error-legend.png";
                const auto preview=sheet->viewport()->grab().toImage();
                preview.save(image);
                const auto ratio=preview.devicePixelRatio();
                const QRect region((legendRect.topLeft()*ratio),(legendRect.size()*ratio));
                const auto pixels=region.intersected(preview.rect());
                bool red=false,blue=false;
                for(int y=pixels.top();y<=pixels.bottom();++y)
                    for(int x=pixels.left();x<=pixels.right();++x){
                        const auto color=preview.pixel(x,y);
                        red|=color==qRgb(216,57,44);
                        blue|=color==qRgb(20,100,202);
                    }
                errors->trigger();
                workflowCase("plates.edge-error-legend-follows-toggle",initiallyHidden&&visible&&fixed&&red&&blue&&legend->isHidden());
                workflowArtifacts_["edge_error_legend"]=image;
            }
        }
        if(!workflowArtifacts_.contains("plate_message_styles")){
            QJsonArray messages;for(auto* label:platesDialog_->findChildren<QLabel*>())if(label->property("studio_message_role").isValid())messages.append(QJsonObject{{"role",label->property("studio_message_role").toString()},{"text",label->text()}});
            auto* status=platesDialog_->findChild<QLabel*>("PlateStatus");auto* table=platesDialog_->findChild<QTableWidget*>("PlateMetrics");QJsonArray cells;
            if(table)for(int row=0;row<table->rowCount();++row){QJsonArray values;for(int col=0;col<table->columnCount();++col)values.append(table->item(row,col)->text());cells.append(values);}
            workflowArtifacts_["plate_message_styles"]=QJsonObject{{"messages",messages},{"metrics",cells}};
            workflowCase("plates.success-feedback-style",status&&status->property("studio_message_role")=="feedback");
            workflowCase("plates.metrics-are-result-table",table&&table->columnCount()==3&&table->property("studio_content_role")=="result_data");
            const auto& metric=platesDialog_->data_->plates[platesDialog_->currentPlate()].metrics;
            const double expected=100*metric["signed_area_error"].toDouble()/metric["reference_area"].toDouble();
            bool percentMatches=false;
            if(table)for(int row=0;row<table->rowCount();++row)if(table->item(row,2)->text()=="%"){
                bool numeric=false;
                const double fullValue=table->item(row,1)->toolTip().toDouble(&numeric);
                percentMatches=numeric&&std::abs(fullValue-expected)<1e-12;
            }
            workflowCase("plates.relative-area-matches-developed-minus-original",percentMatches);
            workflowCase("plates.explanation-separate-from-feedback",std::any_of(messages.begin(),messages.end(),[](const QJsonValue& value){return value.toObject()["role"]=="explanation";}));
        }
        if(platesRequest_["drag_benchmark"].toBool()){
            workflowArtifacts_["drag_measurement"]=platesDialog_->measureDrag();
            for(const auto* format:{"json","dxf","txt","png","pdf"})workflowCase("drag.export."+QString(format),platesDialog_->exportFile(workflowOutput_+"/drag."+format,format).isEmpty());
            end();return;
        }
        workflowCase("plates.generated",!platesRequest_["expect_failure"].toBool());workflowArtifacts_["raw_plate_data"]=platesDialog_->result();
        // Exercise the export fixture at its historical placement; pointer rotation
        // and ordinary dragging are exercised by the interaction workflows.
        if(!platesRequest_["pdf_default_layout"].toBool()){
            auto& firstPlate=platesDialog_->data_->plates[0];
            firstPlate.rotation=37;firstPlate.offset={1.25,-2.5};firstPlate.mirrored=true;platesDialog_->placePlate(0);
            const auto layout=platesDialog_->result()["layout"].toArray()[0].toObject();
            workflowCase("plates.transform",layout["rotation"]==37&&layout["mirrored"].toBool());
        }
        workflowArtifacts_["plate_data"]=platesDialog_->result();
        auto before=platesDialog_->result();for(auto*v:platesDialog_->findChildren<QGraphicsView*>()){v->scale(15,15);v->translate(350,-450);}
        workflowCase("plates.camera-readonly",platesDialog_->result()==before);
        platesDialog_->fit();platesDialog_->grab().save(workflowOutput_+"/views/plates.png");
        if (platesRequest_["check_grid_input"].toBool()) {
            auto* input = platesDialog_->gridInputs_[0];
            for (auto* scroll : platesDialog_->findChildren<QScrollArea*>())
                if (scroll->widget() && scroll->widget()->isAncestorOf(input)) scroll->ensureWidgetVisible(input);
            auto* value = input->value;
            // Render a strip above the plates in fixed scene coordinates so
            // sidebar reflow and viewport focus cannot affect the comparison.
            auto* scene = platesDialog_->view_->scene();
            const auto bounds = scene->itemsBoundingRect();
            const QRectF sample(bounds.left(), bounds.top() - bounds.height() * .12,
                                bounds.width(), bounds.height() * .06);
            const auto gridPixels = [scene, sample] {
                QImage image(600, 36, QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                scene->render(&painter, QRectF(image.rect()), sample, Qt::IgnoreAspectRatio);
                painter.end();
                return image;
            };
            const auto baseline = gridPixels();
            const auto point = value->rect().center();
            QMouseEvent press(QEvent::MouseButtonPress, point, value->mapToGlobal(point),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(value, &press);
            value->selectAll();
            for (const QChar digit : QStringLiteral("0.5")) {
                QKeyEvent key(QEvent::KeyPress, 0, Qt::NoModifier, QString(digit));
                QApplication::sendEvent(value, &key);
            }
            workflowCase("plates.manual-grid-visible", !input->isAutomatic() && value->text()=="0.5" &&
                         gridPixels()!=baseline);
            workflowCase("plates.grid-field-fits-text", value->height()>=value->fontMetrics().height()+6 &&
                         input->automatic->height()>=input->automatic->fontMetrics().height()+6);
            QEventLoop animation;
            QTimer::singleShot(220, &animation, &QEventLoop::quit);
            animation.exec(QEventLoop::ExcludeUserInputEvents);
            platesDialog_->grab().save(workflowOutput_+"/views/plate-grid-number.png");
            input->automatic->click();
            workflowCase("plates.grid-off-hides-lines", input->isAutomatic() && value->text().isEmpty() &&
                         gridPixels()==baseline);
            QApplication::sendEvent(value, &press);
            workflowCase("plates.grid-retains-spacing", value->text()=="0.5");
            input->automatic->click();
        }
        // Show the result/notice area, not just the controls at the top of the
        // sidebar. Only this private dialog's scroll position is changed.
        if(auto* table=platesDialog_->findChild<QTableWidget*>("PlateMetrics"))for(auto* scroll:platesDialog_->findChildren<QScrollArea*>())
            if(scroll->widget()&&scroll->widget()->isAncestorOf(table)){
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                const int previous=scroll->verticalScrollBar()->value();scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                platesDialog_->grab().save(workflowOutput_+"/views/plate-messages.png");
                QJsonArray widths;for(int col=0;col<table->columnCount();++col)widths.append(table->columnWidth(col));
                workflowArtifacts_["plate_metric_layout"]=QJsonObject{{"width",table->width()},{"height",table->height()},{"columns",widths},
                    {"horizontal_scroll",table->horizontalScrollBar()->maximum()},{"vertical_scroll",table->verticalScrollBar()->maximum()}};
                scroll->verticalScrollBar()->setValue(previous);break;
            }
        bool outsideReadable=true;
        for(auto*v:platesDialog_->findChildren<QGraphicsView*>())for(auto*i:v->scene()->items())if(auto*label=dynamic_cast<QGraphicsSimpleTextItem*>(i))
            if(label->parentItem()&&!label->parentItem()->shape().contains(label->pos()))outsideReadable&=label->brush().color().lightness()<128;
        workflowCase("plates.labels-outside-fill-readable",outsideReadable);
        for(const auto* format:{"dxf","txt","json","png","pdf"}){auto path=workflowOutput_+"/plates."+format;auto error=platesDialog_->exportFile(path,format);workflowCase("plates.export."+QString(format),error.isEmpty()&&QFileInfo(path).size()>0,error);}
        // Printing at a declared physical scale is checked independently by the
        // PDF reader, including feet-to-mm conversion and page tiling.
        QTimer::singleShot(0,this,[this]{
            auto* dialog=frontStudioDialog();
            if(!dialog||dialog->objectName()!="PlatePdfSettings"){
                workflowCase("plates.pdf-scale-fields",false);return;
            }
            auto* fit=pdfScaleControls(dialog);
            auto* automatic=dialog->findChild<QToolButton*>("PdfFitSinglePage");
            auto* ratio=dialog->findChild<QLineEdit*>("PlatePdfComputedRatio");
            auto* a=dialog->findChild<QDoubleSpinBox*>("PlatePdfNumerator");
            auto* b=dialog->findChild<QDoubleSpinBox*>("PlatePdfDenominator");
            const bool fitted=fit&&fit->fitsSinglePage()&&a&&b&&!a->isVisible()&&!b->isVisible();
            auto* preview=dialog->findChild<QWidget*>("PdfFirstPagePreview");
            if(fitted&&preview&&automatic&&ratio){
                auto* buttons=dialog->findChild<QDialogButtonBox*>();
                auto* warning=dialog->findChild<QLabel*>("PlatePdfWarning");
                const bool preparing=buttons&&!buttons->button(QDialogButtonBox::Ok)->isEnabled();
                const auto clickRatio=[&]{
                    const auto pos=ratio->rect().center();
                    QMouseEvent press(QEvent::MouseButtonPress,pos,ratio->mapToGlobal(pos),
                        Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(ratio,&press);
                };
                clickRatio();
                const auto step=[&](QStyle::SubControl arrow){
                    QStyleOptionSpinBox option;option.initFrom(b);option.frame=b->hasFrame();
                    option.buttonSymbols=b->buttonSymbols();
                    const auto rect=b->style()->subControlRect(QStyle::CC_SpinBox,&option,arrow,b);
                    if(rect.isEmpty()||!b->rect().contains(rect.center()))return false;
                    const auto pos=rect.center();
                    for(const auto eventType:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                        QMouseEvent event(eventType,pos,b->mapToGlobal(pos),Qt::LeftButton,
                            eventType==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(b,&event);
                    }
                    return true;
                };
                const double saved=b->value();b->setValue(2.5);
                const bool editWhilePreparing=preparing&&a->isVisible()&&a->isEnabled()&&b->isVisible()&&b->isEnabled()&&
                    step(QStyle::SC_SpinBoxUp)&&b->value()==3.5&&step(QStyle::SC_SpinBoxDown)&&b->value()==2.5;
                b->setValue(saved);
                automatic->click();
                workflowCase("plates.pdf-settings-responsive-before-preview",editWhilePreparing);
                workflowCase("plates.pdf-warning-outside-preview",warning&&warning->isVisible()&&!preview->isAncestorOf(warning));
                workflowCase("plates.pdf-fit-exposes-computed-ratio",ratio&&ratio->isVisible()&&!ratio->text().isEmpty());
                const auto displayed=ratio->text().section(':',1).trimmed();
                workflowCase("plates.pdf-ratio-uses-three-decimals",
                    a->decimals()==3&&b->decimals()==3&&a->minimum()==.001&&b->minimum()==.001&&
                    displayed.section(ratio->locale().decimalPoint(),1).size()==3);
                if(ratio)workflowArtifacts_["plate_pdf_computed_ratio"]=ratio->locale().toDouble(ratio->text().section(':',1).trimmed());
                QElapsedTimer wait;wait.start();
                while(buttons&&!buttons->button(QDialogButtonBox::Ok)->isEnabled()&&wait.elapsed()<3000)waitForPdfPreview(10);
                dialog->grab().save(workflowOutput_+"/plate-pdf-fit-settings.png");
                const auto originalLanguage=uiLanguage();
                const bool chineseLoaded=setUiLanguage("zh").isEmpty();
                waitForPdfPreview(20);
                const auto chinesePreview=preview->grab().toImage();
                const bool englishLoaded=setUiLanguage("en").isEmpty();
                waitForPdfPreview(20);
                const auto switchedPreview=preview->grab().toImage();
                const bool englishTitle=dialog->windowTitle()==QString(uiText("板材展开"))+" · PDF";
                const bool keptFit=fit->fitsSinglePage()&&!a->isVisible()&&!b->isVisible()&&ratio&&ratio->isVisible();
                dialog->grab().save(workflowOutput_+"/plate-pdf-after-language-switch.png");
                fit->setFitSinglePage(false);
                fit->setFitSinglePage(true);
                waitForPdfPreview(350);
                const auto freshEnglish=preview->grab().toImage();
                workflowCase("plates.pdf-fit-preview-retranslated",
                    chineseLoaded&&englishLoaded&&keptFit&&chinesePreview!=switchedPreview&&switchedPreview==freshEnglish);
                workflowCase("plates.pdf-window-title-retranslated",englishTitle);
                workflowCase("plates.pdf-export-after-language-switch",
                    platesDialog_->exportFile(workflowOutput_+"/fit-after-language-switch.pdf","pdf").isEmpty());
                setUiLanguage(originalLanguage);
                waitForPdfPreview(20);
                b->setValue(150.5);a->setValue(1.5);
                const auto previewBounds=preview->geometry();
                const auto modeBounds=fit->geometry();
                workflowCase("plates.pdf-scale-preview-animates",observePdfPreviewMotion(dialog,clickRatio));
                workflowCase("plates.pdf-ratio-click-restores-manual-values",
                    automatic->isVisible()&&!automatic->isChecked()&&ratio->isHidden()&&
                    a->isVisible()&&b->isVisible()&&a->value()==1.5&&b->value()==150.5);
                workflowCase("plates.pdf-scale-switch-keeps-layout",
                    preview->geometry()==previewBounds&&fit->geometry()==modeBounds,
                    QStringLiteral("Preview x,width %1,%2 → %3,%4; mode width %5 → %6")
                        .arg(previewBounds.x()).arg(previewBounds.width()).arg(preview->x())
                        .arg(preview->width()).arg(modeBounds.width()).arg(fit->width()));
                dialog->grab().save(workflowOutput_+"/plate-pdf-fixed-settings.png");
                auto* pages=dialog->findChild<QTableWidget*>("PdfPreviewPages");
                const int selectedPage=pages->currentRow(),pageCount=pages->rowCount();
                const auto mouse=[](QWidget* view,QEvent::Type type,QPoint point,Qt::MouseButton button,Qt::MouseButtons held){
                    QMouseEvent event(type,point,view->mapToGlobal(point),button,held,Qt::NoModifier);
                    QApplication::sendEvent(view,&event);
                };
                QApplication::setActiveWindow(dialog);
                b->setFocus();
                const bool hadFocus=b->hasFocus();
                mouse(dialog,QEvent::MouseButtonPress,QPoint(8,dialog->height()-44),Qt::LeftButton,Qt::LeftButton);
                mouse(dialog,QEvent::MouseButtonRelease,QPoint(8,dialog->height()-44),Qt::LeftButton,Qt::NoButton);
                workflowCase("plates.pdf-click-away-releases-ratio-focus",hadFocus&&!b->hasFocus());
                const auto navigate=[&](QWidget* view){
                    const auto point=view->rect().center();
                    const auto original=view->grab().toImage();
                    QWheelEvent wheel(point,view->mapToGlobal(point),QPoint(),QPoint(0,240),Qt::NoButton,
                        Qt::NoModifier,Qt::NoScrollPhase,false);
                    QApplication::sendEvent(view,&wheel);
                    const auto zoomed=view->grab().toImage();
                    mouse(view,QEvent::MouseButtonPress,point,Qt::RightButton,Qt::RightButton);
                    mouse(view,QEvent::MouseMove,point+QPoint(42,24),Qt::NoButton,Qt::RightButton);
                    mouse(view,QEvent::MouseButtonRelease,point+QPoint(42,24),Qt::RightButton,Qt::NoButton);
                    return wheel.isAccepted()&&original!=zoomed&&zoomed!=view->grab().toImage();
                };
                workflowCase("plates.pdf-embedded-preview-wheel-and-pan",navigate(preview));
                const auto overview=preview->grab().toImage();
                const auto doubleClick=[&](QWidget* view){
                    mouse(view,QEvent::MouseButtonDblClick,view->rect().center(),Qt::LeftButton,Qt::LeftButton);
                };
                doubleClick(preview);
                auto* expanded=dialog->findChild<QDialog*>("PdfExpandedPreview");
                auto* canvas=expanded?expanded->findChild<QWidget*>("PdfExpandedPreviewCanvas"):nullptr;
                const auto expected=dialog->screen()->availableGeometry().size()*.75;
                const bool expandedOk=expanded&&canvas&&expanded->isVisible()&&expanded->isWindow()&&
                    expanded->size().width()>=expected.width()-2&&expanded->size().height()>=expected.height()-2;
                workflowCase("plates.pdf-expanded-preview-wheel-and-pan",expandedOk&&navigate(canvas));
                if(expandedOk){
                    expanded->grab().save(workflowOutput_+"/plate-pdf-detail-settings.png");
                    doubleClick(canvas);
                }
                workflowCase("plates.pdf-preview-double-click-round-trip",
                    expandedOk&&!expanded->isVisible()&&preview->grab().toImage()==overview&&pages->currentRow()==selectedPage&&
                    pages->rowCount()==pageCount&&a->value()==1.5&&b->value()==150.5);
            }
            const bool fixed=a&&b&&a->isVisible()&&b->isVisible()&&a->buttonSymbols()==QAbstractSpinBox::UpDownArrows&&b->buttonSymbols()==QAbstractSpinBox::UpDownArrows;
            workflowCase("plates.pdf-scale-fields",fitted&&fixed&&preview&&preview->isVisible());
            if(auto* box=dialog->findChild<QDialogButtonBox*>())box->button(QDialogButtonBox::Ok)->click();
            if(dialog->isVisible())dialog->reject();
        });
        std::shared_ptr<PlatesDialog::PdfSheet> settings;
        const bool accepted=platesDialog_->selectPdfSettings(settings);
        workflowCase("plates.scaled-pdf",accepted&&platesDialog_->exportFile(workflowOutput_+"/scaled.pdf","pdf").isEmpty());
        platesDialog_->pdfNumerator_=1;platesDialog_->pdfDenominator_=10;
        workflowCase("plates.tiled-pdf",platesDialog_->exportFile(workflowOutput_+"/tiled.pdf","pdf").isEmpty());
        platesDialog_->pdfNumerator_=1000;platesDialog_->pdfDenominator_=1;
        auto path=workflowOutput_+"/failed-print.pdf";
        QFile keep(path);keep.open(QIODevice::WriteOnly);keep.write("previous");keep.close();
        const auto oversizeError=platesDialog_->exportFile(path,"pdf");keep.open(QIODevice::ReadOnly);
        workflowCase("plates.excess-pages-preserve-file",!oversizeError.isEmpty()&&keep.readAll()=="previous");
        keep.close();
        platesDialog_->pdfNumerator_=1;platesDialog_->pdfDenominator_=0;
        if(auto* row=platesDialog_->plateRows_.value(0)){
            row->setCheckState(0,Qt::Unchecked);workflowArtifacts_["hidden_plate_data"]=platesDialog_->result();
            const auto error=platesDialog_->exportFile(workflowOutput_+"/hidden.dxf","dxf");
            workflowCase("plates.hidden-export",platesDialog_->plateRows_.size()==1?!error.isEmpty():error.isEmpty());
            row->setCheckState(0,Qt::Checked);
        }
        auto protectedPath=workflowOutput_+"/protected.txt";QFile f(protectedPath);f.open(QIODevice::WriteOnly);f.write("keep");f.close();auto error=platesDialog_->exportFile(protectedPath,"bad");f.open(QIODevice::ReadOnly);workflowCase("plates.failed-export-preserves-file",!error.isEmpty()&&f.readAll()=="keep");f.close();
        if(platesRequest_["cancel"].toBool()){
            if(task){
                auto* opened=platesDialog_;
                const auto before=opened->result();
                platesWorkflow_=false;
                opened->reject();
                platesWorkflow_=true;
                openPlates();
                workflowCase("plates.reopen-keeps-current-layout",platesDialog_==opened&&!task->busy()&&opened->result()==before);
                // Diagnostic workflow only: hold Qt dispatch until the real
                // worker publishes its result, then cancel the pending UI
                // request. This makes the late-success race reproducible.
                const QDir workspace(QFileInfo(QFileInfo(task->modelPath()).absolutePath()).absolutePath());
                const auto previous=workspace.entryList({"request-*"},QDir::Dirs|QDir::NoDotAndDotDot);
                if(!task->developPlates()){workflowCase("plates.diagnostic-restart",false);end();return;}
                *stage=2;
                if(platesRequest_["late_cancel"].toBool()){
                    QElapsedTimer deadline;deadline.start();bool produced=false;
                    while(!produced && deadline.elapsed()<3000){
                        for(const auto &name:workspace.entryList({"request-*"},QDir::Dirs|QDir::NoDotAndDotDot))
                            if(!previous.contains(name) && QFileInfo::exists(workspace.filePath(name+"/plates.json")))produced=true;
                        if(!produced)QThread::msleep(1);
                    }
                    workflowCase("plates.late-result-produced-before-cancel",produced&&task->busy());
                }
                task->cancelPlates();return;
            }
        }
        end();
    });timer->start();candidates[0]->trigger();
}
