// SPDX-License-Identifier: GPL-2.0-or-later
// Test-only branch of MainWindow::modelUiStep in an isolated test snapshot.
// Exercise the actual action, editor, document history, PDF preview and exporters.
if(property("verify_layer_ui_only").toBool()&&QFileInfo::exists(workflowOutput_+"/../ga-cuts.json")){
    auto layout=m->arrangement;
    auto parts=layout["parts"].toObject();
    const bool curved=QFileInfo::exists(workflowOutput_+"/../ga-curved.json");
    const bool embedded=QFileInfo::exists(workflowOutput_+"/../ga-embedded.json");
    if(parts.isEmpty()||(!embedded&&!curved&&parts.size()!=1))throw std::runtime_error("Expected one equipment fixture");
    auto id=parts.keys().first();
    auto part=parts[id].toObject();
    auto change=[&]{
        parts[id]=part;layout["parts"]=parts;
        if(!session_.updateProject({{"arrangement",layout}}))throw std::runtime_error("Fixture update failed");
    };
    if(stage==0){
        using namespace fs::ga;
        // A sloping prism distinguishes a true intersection from a footprint.
        QVector<Facet> taper;
        std::array<fs::Vec3,4> low{{{-1,-1,0},{1,-1,0},{1,1,0},{-1,1,0}}};
        for(int j=0;j<4;++j){
            const auto p=low[j],q=low[(j+1)%4];
            fs::Vec3 hiP{p.x*2,p.y*3,2},hiQ{q.x*2,q.y*3,2};
            taper<<Facet{p,q,hiQ}<<Facet{p,hiQ,hiP};
        }
        std::atomic_bool active=false;
        auto taperCut=deviceContours(taper,.5,false,active,CutAxis::Z);
        workflowCase("horizontal-taper",taperCut&&taperCut->size()==1&&
            taperCut->first().boundingRect()==QRectF(-1.25,-1.5,2.5,3));
        auto wedge=taper;
        for(auto& face:wedge)for(auto& v:face)v={v.x,v.z,v.y};
        auto along=deviceContours(wedge,.5,false,active,CutAxis::Y);
        workflowCase("longitudinal-taper",along&&along->size()==1&&along->first().size()==4&&
            along->first().boundingRect()==QRectF(-1.25,-1.5,2.5,3));
        wedge.removeLast();
        workflowCase("longitudinal-gap-rejected",!deviceContours(wedge,.5,false,active,CutAxis::Y));
        taper.removeLast();
        workflowCase("horizontal-gap-rejected",!deviceContours(taper,.5,false,active,CutAxis::Z));
        const fs::Vec3 a{2,-1,0},b{2,1,0},c{2,1,2},d{2,-1,2};
        std::atomic_bool stop=false;
        auto test=[&](QVector<Facet> triangles){return deviceContours(triangles,2,false,stop);};
        const auto patch=test({{a,b,c},{a,d,c},{c,b,a},{a,b,{3,0,1}}});
        workflowCase("coplanar-reversed-duplicate-rim",patch&&patch->size()==1&&
            patch->first().size()==4&&patch->first().boundingRect()==QRectF(-1,0,2,2));
        workflowCase("open-rejected",!test({{a,b,{3,0,1}}}));
        workflowCase("collapsed-rejected",!test({{a,b,b}}));
        workflowCase("branch-rejected",!test({{a,b,c},{a,d,c},{a,{2,-2,1},{3,-2,0}}}));
        workflowCase("self-intersection-rejected",!test({{a,c,{3,0,0}},{c,b,{3,0,0}},{b,d,{3,0,0}},{d,a,{3,0,0}}}));
        auto tangent=test({{a,{3,1,2},{4,2,0}}});
        workflowCase("point-contact-empty",tangent&&tangent->isEmpty());
    }
    auto* op=action("general_design");if(!op)return;
    auto* dialog=findChild<QDialog*>("GeneralSheets");
    if(!dialog||!dialog->isVisible()){op->trigger();dialog=findChild<QDialog*>("GeneralSheets");}
    if(!dialog)throw std::runtime_error("Missing drawing");
    auto* cut=dialog->findChild<QCheckBox*>("ga_cut");
    auto* devices=dialog->findChild<QCheckBox*>("ga_symbols");
    auto* coord=dialog->findChild<QDoubleSpinBox*>("ga_section");
    auto* table=dialog->findChild<QTableWidget*>("PdfPreviewPages");
    if(!cut||!devices||!coord||!table)throw std::runtime_error("Missing controls");
    auto* horizontal=dialog->findChild<QCheckBox*>("ga_horizontal");
    auto* z=dialog->findChild<QDoubleSpinBox*>("ga_elevation");
    if(!horizontal||!z)throw std::runtime_error("Missing horizontal plane selector");
    if(stage==0)workflowCase("horizontal-entry",horizontal->isVisibleTo(dialog)&&!horizontal->isChecked()&&
        z->isVisibleTo(dialog)&&!z->isEnabled()&&z->suffix().trimmed()=="mm");
    auto* longitudinal=dialog->findChild<QCheckBox*>("ga_longitudinal");
    auto* y=dialog->findChild<QDoubleSpinBox*>("ga_offset");
    if(!longitudinal||!y)throw std::runtime_error("Missing longitudinal controls");
    if(stage==0)workflowCase("longitudinal-entry",longitudinal->isVisibleTo(dialog)&&!longitudinal->isChecked()&&
        y->isVisibleTo(dialog)&&!y->isEnabled()&&y->suffix().trimmed()=="mm"&&y->minimum()<0);
    auto capture=[&](double value,QString name){
        const bool plan=name.startsWith("z-");
        const bool along=name.startsWith("y-");
        cut->setChecked((!plan&&!along)||name=="z-both");
        // Clear the previous plane before enabling the next one, so the last
        // user action determines focus even when its coordinate is unchanged.
        if(!along&&longitudinal->isChecked())longitudinal->click();
        if(horizontal->isChecked()!=plan)horizontal->click();
        if(along&&!longitudinal->isChecked())longitudinal->click();
        if(plan)z->setValue(value);else if(along)y->setValue(value);else coord->setValue(value);
        QElapsedTimer t;t.start();
        while(!dialog->property("ga_ready").toBool()&&t.elapsed()<10000){
            QEventLoop loop;QTimer::singleShot(30,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
        }
        if(name.endsWith("-outside")||(name.endsWith("-open")&&!name.contains("excluded"))){
            workflowCase(name+"-blocked",dialog->property("ga_ready").toBool()&&
                dialog->property("ga_error").toString().contains(name.endsWith("-open")?"E001":(along?"Y":"Z"))&&
                !dialog->findChild<QPushButton*>("ga_pdf")->isEnabled()&&!dialog->findChild<QPushButton*>("ga_dxf")->isEnabled());
            return;
        }
        if(!dialog->property("ga_ready").toBool()||!dialog->property("ga_error").toString().isEmpty())
            throw std::runtime_error((name+" "+dialog->property("ga_error").toString()).toStdString());
        if(plan&&table->currentRow()!=0)throw std::runtime_error("Z section was not presented");
        if(along){
            if(!table->item(table->currentRow(),1)||!table->item(table->currentRow(),1)->text().contains("纵剖面"))
                throw std::runtime_error((name+" missing Y focus").toStdString());
        }else if(!plan)table->setCurrentCell(2,0);
        if(name=="inside"||name=="z-inside"||name=="y-inside"){
            const QString prefix=plan?"z-":along?"y-":"";
            auto* view=static_cast<PdfPagePreview*>(dialog->findChild<QWidget*>("PdfFirstPagePreview"));
            if(!view)throw std::runtime_error("No page preview");
            PdfPagePreview copy;copy.resize(1704,1212);view->mirrorTo(&copy);
            if(!copy.grab().save(workflowOutput_+"/"+prefix+"preview.png"))throw std::runtime_error("Preview save");
            QEventLoop loop;QTimer::singleShot(400,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
            view->grab().save(workflowOutput_+"/"+prefix+"actual.png");
            if(plan){
                dialog->grab().save(workflowOutput_+"/z-window.png");
                const auto old=dialog->size();
                dialog->resize(840,670);
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                dialog->grab().save(workflowOutput_+"/z-narrow.png");dialog->resize(old);
            }
        }
        for(auto format:{QString("dxf"),QString("pdf")}){
            auto* button=dialog->findChild<QPushButton*>("ga_"+format);
            if(!button||!button->isEnabled())throw std::runtime_error("Export disabled");
            button->click();
            auto* picker=dialog->findChild<QFileDialog*>("ga_output_path");
            if(!picker)throw std::runtime_error("Missing export dialog");
            picker->setObjectName("used");
            picker->selectFile(workflowOutput_+"/"+name+"."+format);
            QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
        }
    };
    if(embedded){
        auto wait=[](int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);};
        auto* pdf=dialog->findChild<QPushButton*>("ga_pdf");
        auto* dxf=dialog->findChild<QPushButton*>("ga_dxf");
        auto* fit=dialog->findChild<QToolButton*>("PdfFitSinglePage");
        auto* den=dialog->findChild<QDoubleSpinBox*>("ga_scaleDenominator");
        auto* computed=dialog->findChild<QLineEdit*>("ga_scaleComputedRatio");
        auto* view=dialog->findChild<QWidget*>("PdfFirstPagePreview");
        auto ready=[&]{
            for(int i=0;i<200&&!dialog->property("ga_ready").toBool();++i)wait(50);
            wait(420);
            if(!dialog->property("ga_ready").toBool()||!dialog->property("ga_error").toString().isEmpty())
                throw std::runtime_error(dialog->property("ga_error").toString().toStdString());
        };
        auto show=[&](QString name){
            wait(450);dialog->grab().save(workflowOutput_+"/"+name+".png");
            QJsonArray list;
            for(int i=0;i<table->rowCount();++i)list.append(table->item(i,1)->text());
            workflowArtifacts_[name]=QJsonObject{{"entries",list},{"index",table->currentRow()},
                {"auto",computed->text()},{"fit",fit->isChecked()},{"manual",den->value()},
                {"pdf",pdf->isEnabled()},{"dxf",dxf->isEnabled()}};
        };
        auto setScale=[&](int index,int value){
            table->setCurrentCell(index,0);
            if(fit->isChecked()){
                QMouseEvent click(QEvent::MouseButtonPress,QPointF(5,5),computed->mapToGlobal(QPoint(5,5)),
                                  Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(computed,&click);
            }
            den->setValue(value);
        };
        auto save=[&](QString name,bool invalid=false){
            for(auto ext:{QString("dxf"),QString("pdf")}){
                if(invalid&&ext=="pdf")continue;
                auto* button=ext=="pdf"?pdf:dxf;
                if(!button->isEnabled())throw std::runtime_error(("Disabled "+ext+" "+name).toStdString());
                button->click();auto* picker=dialog->findChild<QFileDialog*>("ga_output_path");
                if(!picker)throw std::runtime_error("Missing picker");
                picker->setObjectName("done");picker->selectFile(workflowOutput_+"/"+name+"."+ext);
                QMetaObject::invokeMethod(picker,"accept",Qt::DirectConnection);
            }
        };
        ready();
        workflowCase("paired-plane-controls",cut->isVisibleTo(dialog)&&horizontal->isVisibleTo(dialog)&&
            coord->suffix().trimmed()=="mm"&&z->suffix().trimmed()=="mm");
        horizontal->click();z->setValue(262.5);cut->click();coord->setValue(2350);ready();
        show("initial");save("initial");
        z->setValue(100);ready();show("plan");
        coord->setValue(1500);ready();show("section");save("auto");
        workflowCase("focus-cut",table->currentRow()==2);
        auto original=view->grab().toImage();
        for(int i=0;i<4;++i)dialog->findChild<QToolButton*>("ga_plus")->click();
        show("zoomed");save("zoomed");
        workflowCase("preview-zoom",view->grab().toImage()!=original);
        dialog->findChild<QToolButton*>("ga_reset")->click();wait(430);
        workflowCase("preview-fit",view->grab().toImage()==original);
        setScale(0,5);show("bad1");
        workflowCase("bad1-blocks-only-paper",!pdf->isEnabled()&&dxf->isEnabled());
        setScale(1,5);show("bad12");save("bad12",true);
        table->setCurrentCell(2,0);show("valid3");
        workflowCase("third-independent",fit->isChecked()&&!pdf->isEnabled()&&dxf->isEnabled());
        for(int i:{0,1}){table->setCurrentCell(i,0);fit->click();}
        setScale(2,5);show("manual5");
        if(pdf->isEnabled())save("manual5");
        table->setCurrentCell(0,0);table->setCurrentCell(2,0);
        workflowCase("manual-restored",!fit->isChecked()&&den->value()==5);
        auto* paper=dialog->findChild<QComboBox*>("ga_paper");
        if(!paper)throw std::runtime_error("No paper control");
        paper->setCurrentIndex(1);show("a3");save("a3");
        paper->setCurrentIndex(0);
        setScale(2,1);show("bad3");
        workflowCase("third-overflow",!pdf->isEnabled()&&dxf->isEnabled());
        table->setCurrentCell(0,0);show("valid1");
        table->setCurrentCell(2,0);fit->click();show("recovered");
        workflowCase("recovered",pdf->isEnabled()&&dxf->isEnabled());
        dialog->resize(840,680);show("narrow");
        longitudinal->click();ready();show("y-center");save("y-center");
        workflowCase("focus-longitudinal",table->currentRow()==3);
        y->setValue(100);ready();show("y-offset");save("y-offset");
        setScale(3,1);show("y-overflow");
        workflowCase("y-overflow-safe",!pdf->isEnabled()&&dxf->isEnabled()&&table->item(3,1)->text().contains("超界"));
        table->setCurrentCell(2,0);show("y-valid-x");
        table->setCurrentCell(3,0);fit->click();show("y-fit");
        workflowCase("y-restored",pdf->isEnabled()&&dxf->isEnabled());
        finishWorkflow();return;
    }
    if(curved){
        capture(180,"z-canoe-low");capture(188,"z-canoe-arch");capture(250,"z-canoe-high");
        finishWorkflow();return;
    }
    switch(stage){
    case 0:
        capture(700,"y-before");capture(1300,"y-after");
        capture(800,"y-near");capture(1200,"y-far");
        capture(-1000,"y-mirror");capture(0,"y-center");capture(3000,"y-shell");capture(3200,"y-outside");
        devices->setChecked(false);capture(1000,"y-disabled");devices->setChecked(true);
        y->setValue(100);y->setValue(-500);capture(1000,"y-inside");
        capture(9500,"before");capture(10500,"after");
        capture(9600,"end-face");capture(10400,"other-face");
        capture(10000,"inside");
        devices->setChecked(false);capture(10000,"disabled");devices->setChecked(true);
        capture(200,"z-before");capture(800,"z-after");
        capture(300,"z-bottom");capture(700,"z-top");capture(9000,"z-outside");
        capture(4000,"z-platform");capture(500,"z-both");devices->setChecked(false);capture(500,"z-disabled");
        devices->setChecked(true);
        z->setValue(300);z->setValue(800);capture(500,"z-inside");
        {
            auto* content=dialog->findChild<QTableWidget*>("ga_views");
            auto* fit=dialog->findChild<QToolButton*>("PdfFitSinglePage");
            auto* denominator=dialog->findChild<QDoubleSpinBox*>("ga_scaleDenominator");
            if(!content||!fit||!denominator)throw std::runtime_error("No manual sheet controls");
            for(int i=0;i<content->rowCount();++i)content->item(i,0)->setCheckState(Qt::Unchecked);
            auto* computed=dialog->findChild<QLineEdit*>("ga_scaleComputedRatio");
            if(!computed)throw std::runtime_error("No scale field");
            QMouseEvent click(QEvent::MouseButtonPress,QPointF(5,5),computed->mapToGlobal(QPoint(5,5)),
                              Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(computed,&click);
            denominator->setValue(150);
            capture(500,"z-only");
            fit->click();
            capture(1000,"y-only");
            for(int i=0;i<content->rowCount();++i)content->item(i,0)->setCheckState(Qt::Checked);
        }
        part["y"]=part["y"].toDouble()+.2;change();return;
    case 1:capture(900,"y-moved-out");capture(1300,"y-moved-in");capture(500,"z-moved");capture(10000,"moved");session_.undo();return;
    case 2:capture(900,"y-undo");capture(10000,"undo");capture(500,"z-undo");part["visible"]=false;change();return;
    case 3:capture(1000,"y-hidden");capture(500,"z-hidden");capture(10000,"hidden");session_.undo();return;
    case 4:capture(1000,"y-restored");capture(10000,"restored");capture(500,"z-restored");session_.save(workflowOutput_+"/saved.fbm");return;
    case 5:dialog->close();session_.load(workflowOutput_+"/saved.fbm");return;
    case 6:{
        capture(1000,"y-reopened");capture(10000,"reopened");capture(500,"z-reopened");
        part["x"]=10.25;part["z"]=.45;change();return;
    }
    case 7:capture(1000,"y-shift");session_.undo();return;
    case 8:{
        capture(1000,"y-unshift");
        auto types=layout["types"].toObject();auto key=part["type"].toString();
        auto spec=types[key].toObject();
        spec["mount"]=QJsonObject{{"x",.1},{"y",.05},{"z",.2},{"rx",0},{"ry",0},{"rz",0}};
        types[key]=spec;layout["types"]=types;
        part["rz"]=90;part["y"]=-1;
        change();return;
    }
    case 9:{
        capture(-1000,"y-rotated");capture(500,"z-rotated");capture(10000,"rotated");
        fs::arr::EquipmentMesh mesh;
        mesh.points={{-.5f,-.5f,0},{.5f,-.5f,0},{.5f,.5f,1}};
        mesh.faces={{0,1,2}};
        auto types=layout["types"].toObject();auto key=part["type"].toString();
        auto spec=types[key].toObject();spec["shape"]="mesh";spec["mesh"]=mesh.encode();
        types[key]=spec;layout["types"]=types;part["rz"]=0;change();return;
    }
    case 10:{
        QElapsedTimer timer;timer.start();
        while(!dialog->property("ga_ready").toBool()&&timer.elapsed()<10000){
            QEventLoop loop;QTimer::singleShot(30,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
        }
        workflowCase("open-section-blocks-export",dialog->property("ga_error").toString().contains("E001")&&
            !dialog->findChild<QPushButton*>("ga_pdf")->isEnabled()&&!dialog->findChild<QPushButton*>("ga_dxf")->isEnabled());
        capture(-1000,"y-open");capture(500,"z-open");devices->setChecked(false);capture(500,"z-excluded-open");capture(10000,"excluded-open");
        fs::arr::EquipmentMesh cylinder;
        constexpr unsigned sides=4096;
        for(unsigned i=0;i<sides;++i){
            const double a=i*(2*3.141592653589793/sides);
            for(float end:{-.5f,.5f})cylinder.points.push_back({end,float(.5*std::cos(a)),float(.5+.5*std::sin(a))});
            const auto next=(i+1)%sides;
            cylinder.faces<<QVector<quint32>{2*i,2*i+1,2*next+1,2*next};
            for(unsigned j=0;j<2;++j)cylinder.faces<<QVector<quint32>{2*sides+j,2*i+j,2*next+j};
        }
        cylinder.points.push_back({-.5f,0,.5f});cylinder.points.push_back({.5f,0,.5f});
        auto types=layout["types"].toObject();auto key=part["type"].toString();
        auto spec=types[key].toObject();spec["mesh"]=cylinder.encode();
        spec.remove("mount");types[key]=spec;layout["types"]=types;part["y"]=1;change();return;
    }
    case 11:{
        auto* view=dialog->findChild<QWidget*>("PdfFirstPagePreview");
        if(!view)throw std::runtime_error("No preview");
        auto wait=[]{
            QEventLoop loop;QTimer::singleShot(380,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);
        };
        auto replay=[&](QString name){
            wait();
            const auto revision=session_.model()->revision;
            // Keep geometry under the pointer through all twelve zoom steps.
            const QPointF pivot=name=="y-on"?QPointF(view->width()*.45,view->height()*.61):
                QPointF(view->width()*.50,view->height()*(name.startsWith("z-")?.225:.75));
            auto mouse=[&](QEvent::Type type,QPointF pos){
                const bool release=type==QEvent::MouseButtonRelease;
                QMouseEvent e(type,pos,view->mapToGlobal(pos),type==QEvent::MouseMove?Qt::NoButton:Qt::RightButton,
                    release?Qt::NoButton:Qt::RightButton,Qt::NoModifier);
                QApplication::sendEvent(view,&e);
            };
            auto wheel=[&](int sign){
                QWheelEvent e(pivot,view->mapToGlobal(pivot),{},QPoint(0,120*sign),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                QApplication::sendEvent(view,&e);
            };
            auto sample=[&](QString kind,int steps,auto move){
                QVector<double> values;
                QImage previous=view->grab().toImage();int changed=0;
                for(int i=1;i<=steps;++i){
                    QElapsedTimer t;t.start();move(i);
                    auto current=view->grab().toImage();values<<t.nsecsElapsed()/1.e6;
                    if(previous!=current)++changed;
                    if(i==1||i==steps/2||i==steps)
                        current.save(workflowOutput_+"/"+name+"-"+kind+"-"+QString::number(i)+".png");
                    previous=std::move(current);
                }
                const auto first=values.first();std::sort(values.begin(),values.end());
                workflowArtifacts_[name+"-"+kind]=QJsonObject{{"first_ms",first},{"median_ms",values[steps/2]},
                    {"p95_ms",values[int(std::ceil(.95*steps))-1]},{"changes",changed},{"frames",steps}};
                workflowCase(name+"-"+kind,changed==steps&&session_.model()->revision==revision&&dialog->property("ga_ready").toBool());
            };
            sample("wheel",24,[&](int i){wheel(i<=12?1:-1);});
            for(int i=0;i<6;++i)wheel(1);
            mouse(QEvent::MouseButtonPress,pivot);
            sample("pan",36,[&](int i){mouse(QEvent::MouseMove,pivot+QPointF(9,-3)*(i<=18?i:36-i));});
            QElapsedTimer t;t.start();mouse(QEvent::MouseButtonRelease,pivot);view->grab();
            workflowArtifacts_[name+"-release-ms"]=t.nsecsElapsed()/1.e6;
            for(int i=0;i<6;++i)wheel(-1);
        };
        capture(10000,"dense-off");replay("off");
        devices->setChecked(true);capture(10000,"dense");replay("on");
        devices->setChecked(false);capture(500,"z-dense-off");replay("z-off");
        devices->setChecked(true);capture(500,"z-dense");replay("z-on");
        devices->setChecked(false);capture(1000,"y-dense-off");replay("y-off");
        devices->setChecked(true);capture(1000,"y-dense");replay("y-on");
        auto g=layout["general"].toObject();
        auto decks=g["decks"].toArray(),walls=g["longitudinal"].toArray();
        auto deck=decks[0].toObject(),wall=walls[0].toObject();
        deck["z"]=4.1;wall["visible"]=false;decks[0]=deck;walls[0]=wall;
        g["decks"]=decks;g["longitudinal"]=walls;
        layout["general"]=g;change();return;
    }
    case 12:capture(4000,"z-panel-move");session_.undo();return;
    case 13:capture(4000,"z-panel-undo");finishWorkflow();return;
    default:throw std::runtime_error("Unexpected section test stage");
    }
}
