// SPDX-License-Identifier: GPL-2.0-or-later
    using Catalog=fs::objects::Catalog;
    using Entry=fs::objects::Entry;
    fs::ga::ViewOptions displayOptions;
    struct Work {
        fs::ga::InteriorPtr scene;
        std::shared_ptr<fs::ga::Design> plan;
        std::atomic_bool ready=false,stop=false;
        QString error;
        bool missingHull=false;
    };
    std::shared_ptr<Work> job;
    QTimer poll;
    bool showingObjects=false;
    ArrangementTree* objects;
    QDialog* libraryDialog;
    void showDeviceLibrary(bool on){
        if(!on){libraryDialog->hide();return;}
        libraryDialog->show();libraryDialog->raise();libraryDialog->activateWindow();
        library->findChild<QLineEdit*>("library_search")->setFocus();
    }
    QWidget *info;
    QTableWidget *parameters,*plateMaterial,*plateMass;
    QLabel *objectTitle,*plateTitle;
    QPointer<QComboBox> materialChoice;
    // The tessellation is regenerated after every edit. Handles edit the
    // defining parameters, never individual vertices of that tessellation.
    QString handleObject,handleKey;
    static QString structureIconKey(const QString& kind){
        if(kind=="transverse")return "TransverseBulkhead";
        if(kind=="longitudinal")return "LongitudinalBulkhead";
        return "Platform";
    }
    struct PlateAxis {
        QString key;
        int axis=0;
        QPointF origin,tip,perMetre;
        double gain=1.;
    };
    struct PlateDrag {
        bool active=false;
        PlateAxis handle;
        QPointF press;
        QString before;
        double initial=0,delta=0;
        fs::ga::Part original;
    } plateDrag;
    static int valueColumn(QTableWidget* grid,int i){
        return grid->columnCount()==4&&grid->cellWidget(i,1)&&grid->cellWidget(i,1)->property("positionMode").toBool()?2:1;
    }
    static QString frameAtX(int number,double delta){
        return QString("FR %1 %2 %3").arg(number).arg(delta<0?"-":"+").arg(std::abs(delta)*1000.,0,'f',12);
    }
    void positionRow(int i,const QString& key,double x,const QString& ref,const QVector<fs::ga::Frame>& frames){
        auto* grid=parameters;
        auto* mode=new StudioOptionButtons;
        mode->setProperty("positionMode",true);
        mode->setObjectName("position_mode_"+key);
        addUiItems(mode,{"坐标","肋位"});
        mode->setCurrentIndex(ref.isEmpty()?0:1);
        for(int n=0;n<2;++n){
            auto* button=mode->option(n);
            setStudioStyle(button,"QToolButton { padding:3px 4px; }");
        }
        if(frames.isEmpty()){
            bindUiRefresh(mode,[mode]{
                mode->option(1)->setEnabled(false);
                mode->option(1)->setToolTip(uiText("请先设置施工肋位"));
            });
            mode->option(1)->setEnabled(false);
            mode->option(1)->setToolTip(uiText("请先设置施工肋位"));
        }
        grid->setColumnWidth(1,qMax(106,mode->sizeHint().width()+4));
        grid->setCellWidget(i,1,mode);
        connect(mode,&QComboBox::activated,this,[this,key,x,frames,i,mode,ref](int index){
            if(syncing||parameters->cellWidget(i,1)!=mode||bool(index)==!ref.isEmpty())return;
            if(!index){editObject(selection.first(),key,QString::number(objectUnit.display(x),'g',17));return;}
            if(frames.isEmpty())return;
            const auto& f=*std::min_element(frames.begin(),frames.end(),[x](auto a,auto b){return std::abs(a.x-x)<std::abs(b.x-x);});
            editObject(selection.first(),key,frameAtX(f.number,x-f.x),-1.,true);
        });
        if(ref.isEmpty()){
            grid->setSpan(i,2,1,2);
            if(!frames.isEmpty()){
                grid->insertRow(i+1);grid->setSpan(i+1,0,1,4);
                auto* hint=new QTableWidgetItem(frameCaption(x));
                hint->setFlags(Qt::ItemIsEnabled);
                hint->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
                hint->setData(Qt::UserRole,key);
                grid->setItem(i+1,0,hint);
            }
            return;
        }
        const auto match=QRegularExpression(R"(^FR\s*(-?\d+))",QRegularExpression::CaseInsensitiveOption).match(ref);
        const auto no=match.captured(1).toInt();
        auto* box=new QComboBox;
        box->setObjectName("position_frame_"+key);
        box->setFrame(false);box->setEditable(true);box->setInsertPolicy(QComboBox::NoInsert);
        box->setCompleter(nullptr);
        for(auto f:frames)box->addItem("FR "+QString::number(f.number),f.x);
        box->setCurrentText("FR "+QString::number(no));
        grid->setCellWidget(i,2,box);
        auto* offset=new QLineEdit;
        offset->setObjectName("position_offset_"+key);
        offset->setAlignment(Qt::AlignRight);
        offset->setProperty("plateKey",key);offset->installEventFilter(this);
        StudioNumericPencil::installCell(offset);
        grid->setCellWidget(i,3,offset);
        auto* actual=new QTableWidgetItem;
        grid->insertRow(i+1);grid->setSpan(i+1,0,1,4);
        grid->setItem(i+1,0,actual);
        actual->setFlags(Qt::ItemIsEnabled);
        actual->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
        actual->setData(Qt::UserRole,key);
        const int idx=box->findText("FR "+QString::number(no));
        const double base=idx<0?x:box->itemData(idx).toDouble();
        offset->setProperty("frameBase",base);offset->setProperty("frameNumber",no);
        updateFrameDisplay(i,x);
        auto commit=[this,box,offset,key,i,no,base,x]{
            if(syncing||parameters->cellWidget(i,2)!=box||box->property("submitting").toBool())return;
            auto text=box->currentText().trimmed();
            text.remove(QRegularExpression("^FR\\s*",QRegularExpression::CaseInsensitiveOption));
            bool ok=false;
            const int number=text.toInt(&ok);
            if(!ok||box->findText("FR "+QString::number(number))<0){
                warning->setText(uiText("找不到指定肋位，请检查肋号或输入坐标。"));
                box->setCurrentText("FR "+QString::number(no));return;
            }
            if(number==no&&!offset->isModified())return;
            double delta=x-base;
            if(offset->isModified()){
                auto raw=offset->text().trimmed().replace(QChar(0x2212),'-');
                double n=raw.toDouble(&ok);
                if(!ok)n=QLocale().toDouble(raw,&ok);
                if(!ok||!std::isfinite(n)){updateFrameDisplay(i,x);warning->setText(uiText("请检查表格中的数值。"));return;}
                delta=objectUnit.model(n);
            }
            offset->setModified(false);
            box->setProperty("submitting",true);
            editObject(selection.first(),key,frameAtX(number,delta),-1.,true);
        };
        connect(box,&QComboBox::activated,this,commit);
        connect(box->lineEdit(),&QLineEdit::editingFinished,this,commit);
        connect(offset,&QLineEdit::editingFinished,this,commit);
    }
    void updateFrameDisplay(int i,double x){
        auto* edit=qobject_cast<QLineEdit*>(parameters->cellWidget(i,3));
        const auto delta=objectUnit.display(x-edit->property("frameBase").toDouble());
        edit->setText((delta>=.0005?QString("+"):QString{})+fmt(delta));
        parameters->item(i+1,0)->setText(QString(uiText("实际 X"))+"   "+fmt(objectUnit.display(x))+" "+objectUnit.symbol);
    }
    QLineEdit* parameterEditor(const QString& key)const{
        for(int i=0;i<parameters->rowCount();++i)
            if(parameters->item(i,0)&&parameters->item(i,0)->data(Qt::UserRole)==key){
                const int col=valueColumn(parameters,i);
                return qobject_cast<QLineEdit*>(parameters->cellWidget(i,parameters->cellWidget(i,3)?3:col));
            }
        return nullptr;
    }
    void markPlateField(const QString& key){
        handleKey=key;
        QSignalBlocker block(parameters);
        for(int i=0;i<parameters->rowCount();++i){
            auto* label=parameters->item(i,0);
            if(label)label->setBackground(!key.isEmpty()&&label->data(Qt::UserRole)==key?
                QBrush(studioColor(0xdcebe3)):QBrush{});
        }
    }
    QString plateNotice;
    void clearPlateNotice(){
        if(!plateNotice.isEmpty()&&warning->text()==plateNotice)warning->clear();
        plateNotice.clear();
    }
    // Preview and commit use the same translation for a user-specified centre.
    static fs::Vec3 plateShift(const QString& kind,const QJsonObject& fields,const QString& key,double d){
        if(key=="at")return kind=="transverse"?fs::Vec3{d,0,0}:fs::Vec3{0,d,0};
        return {(key=="x0"||key=="x1")?d*.5:0.,
            key=="offset"?d:key=="inset"?-fs::ga::platformSide(fields)*d:0.,key=="z"?d:0.};
    }
    static QString fmt(double x){return QString::number(std::abs(x)<.0005?0.:x,'f',3);}
    void showPlateValues(const QString& key,const QString& text,const fs::ga::Part& plate){
        // Keep the backing item and its inline editor in sync without submitting
        // a document edit for each mouse move.
        const QSignalBlocker fields(parameters),mass(plateMass);
        auto set=[](QTableWidget* table,int row,int col,const QString& value){
            auto* item=table->item(row,col);
            if(!item)return;
            if(item->text()!=value)item->setText(value);
            if(auto* edit=qobject_cast<QLineEdit*>(table->cellWidget(row,col));edit&&edit->text()!=value){
                const QSignalBlocker block(edit);
                edit->setText(value);
            }
        };
        for(int i=0;i<parameters->rowCount();++i){
            const int col=valueColumn(parameters,i);
            auto* item=parameters->item(i,col);
            if(!item)continue;
            const auto name=item->data(Qt::UserRole).toString();
            if(name==key){
                if(parameters->cellWidget(i,3))updateFrameDisplay(i,key=="at"?plate.at:key=="x0"?plate.x0:plate.x1);
                else{
                    set(parameters,i,col,text);
                    if(col==2&&!objectFrames.isEmpty()){
                        const double x=key=="at"?plate.at:key=="x0"?plate.x0:plate.x1;
                        parameters->item(i+1,0)->setText(frameCaption(x));
                    }
                }
            }
            if(name=="area")set(parameters,i,1,plate.area>0?fmt(plate.area):QString("—"));
        }
        const auto cg=plate.gravity();
        const double values[]{plate.kilograms(),cg.x,cg.y,cg.z};
        for(int col=0;col<4;++col)
            set(plateMass,0,col,plate.area>0||plate.manualKg>=0?fmt(values[col]*(col?objectUnit.scale:1.)):QString("—"));
    }
    void restorePlatePreview(const PlateDrag& drag){
        showPlateValues(drag.handle.key,drag.before,drag.original);
        preview->setDeckPreview({});preview->setPendingPointMoves({});preview->update();
    }
    void clearPlateHandle(){
        clearPlateNotice();
        if(plateDrag.active){
            restorePlatePreview(plateDrag);plateDrag={};
        }
        markPlateField({});preview->update();
    }
    void selectPlateHandle(const QString& key){
        if(handleObject.isEmpty()||!parameterEditor(key)||key=="name")return;
        markPlateField(key);
        preview->setSelectedPoints({});preview->setSelectedEntities({});
        pointPopup->hide();preview->update();
    }
    double handleStart(const QString& key)const{
        const auto value=catalog->rows.value(handleObject).fields.value(key).toDouble();
        if(key!="x0"&&key!="x1")return value;
        // An older file can extend beyond the selected hull. Keep its handle
        // reachable without rewriting its saved coordinates on selection.
        const auto& d=*displayOptions.scene->design;
        return std::clamp(value,d.lo,d.hi);
    }
    QVector<PlateAxis> plateAxes()const{
        QVector<PlateAxis> axes;
        const auto mesh=preview->snapshot();
        if(!mesh||mesh->points.isEmpty()||!enabled||!catalog||!snapshot||!objectMode()||
           handleObject.isEmpty()||handleObject!=previewId||selection.size()!=1||selection.first()!=handleObject||
           mesh->revision!=snapshot->revision||!displayOptions.scene||!displayOptions.scene->design)return axes;
        if(plateDrag.active){
            auto h=plateDrag.handle;
            const auto shift=h.perMetre*plateDrag.delta;
            h.origin+=shift;h.tip+=shift;axes.append(h);return axes;
        }
        const auto entry=catalog->rows.value(handleObject);
        const auto& p=entry.fields;
        const double unit=fs::arr::metres(*mesh);
        const int side=fs::ga::platformSide(p);
        const double x0=p["x0"].toDouble(),x1=p["x1"].toDouble();
        const auto lo=mesh->minimum,hi=mesh->maximum;
        const auto mid=fs::mount::mul(fs::Vec3{lo.x+hi.x,lo.y+hi.y,lo.z+hi.z},.5);
        auto add=[&](QString key,fs::Vec3 at){
            PlateAxis h;h.key=key;
            if(key=="x0"||key=="x1"||(key=="at"&&entry.kind=="transverse"))h.axis=0;
            else if(key=="width"||key=="offset"||key=="inset"||key=="at")h.axis=1;
            else h.axis=2;
            if(key=="inset")h.gain=-side;
            if(key=="width")h.gain=side?-side:.5;
            h.origin=preview->project(at);
            auto end=at;
            (h.axis==0?end.x:h.axis==1?end.y:end.z)+=.01/unit;
            h.perMetre=(preview->project(end)-h.origin)*(100.*h.gain);
            // When looking exactly down an axis, provide a vertical drag
            // with the same scale as an in-plane axis.
            double length=std::hypot(h.perMetre.x(),h.perMetre.y());
            if(length<1.){
                double scale=1.;
                for(auto v:{fs::Vec3{1,0,0},fs::Vec3{0,1,0},fs::Vec3{0,0,1}}){
                    auto next=fs::Vec3{at.x+v.x*.01/unit,at.y+v.y*.01/unit,at.z+v.z*.01/unit};
                    scale=qMax(scale,QLineF(h.origin,preview->project(next)).length()*100.);
                }
                h.perMetre={0,-scale};length=scale;
            }
            h.tip=h.origin+h.perMetre*(64./length);
            axes.append(h);
        };
        if(!handleKey.isEmpty()){
            auto anchor=mid;
            if(entry.kind=="decks"){
                if(handleKey=="x0")anchor.x=handleStart("x0")/unit;
                if(handleKey=="x1"||handleKey=="rise")anchor.x=handleStart("x1")/unit;
                const auto span=displayOptions.scene->design->deckSpanAt(handleObject,anchor.x*unit);
                const double left=span.isEmpty()?lo.y:span.first().x()/unit;
                const double right=span.isEmpty()?hi.y:span.last().x()/unit;
                anchor.y=(left+right)*.5;
                if(handleKey=="width")anchor.y=side>0?left:right;
                if(handleKey=="inset")anchor.y=side>0?right:left;
                const double u=2.*(anchor.x*unit-x0)/(x1-x0)-1.;
                const double factor=handleKey=="crown"?1.:fs::ga::crownFactor(span,anchor.y*unit);
                anchor.z=(p["z"].toDouble()+p["rise"].toDouble()*u*u+p["crown"].toDouble()*factor)/unit;
            }
            add(handleKey,anchor);
        }else if(preview->selectionKind()==HullEntity::Point&&preview->selectedPoints().size()==1){
            const auto point=*preview->selectedPoints().begin();
            if(!point||point>quint64(mesh->points.size()))return axes;
            const auto q=mesh->points[point-1].position;
            if(entry.kind=="decks"){
                add("z",q);
                if(std::abs(q.x*unit-x0)<1.e-5)add("x0",q);
                else if(std::abs(q.x*unit-x1)<1.e-5)add("x1",q);
                if(p["width"].toDouble()>0)add(side?"inset":"offset",q);
            }else add("at",q);
        }
        return axes;
    }
    void paintPlateHandles(QPainter& painter){
        const auto axes=plateAxes();
        preview->setProperty("plateHandle",axes.isEmpty()?QString{}:axes.first().key);
        if(axes.isEmpty())return;
        preview->setProperty("plateTip",axes.first().tip);preview->setProperty("plateOrigin",axes.first().origin);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor colors[]{QColor("#c22d41"),QColor("#107756"),QColor("#2261ad")};
        for(const auto& h:axes){
            const auto ink=colors[h.axis];
            const auto along=(h.tip-h.origin)/64.;
            const QPointF normal(-along.y(),along.x());
            const auto neck=h.tip-along*14.;
            for(int w:{6,3}){
                painter.setPen(QPen(w==6?QColor(Qt::white):ink,w,Qt::SolidLine,Qt::RoundCap));
                painter.drawLine(h.origin+along*7.,neck);
            }
            painter.setBrush(ink);painter.setPen(QPen(Qt::white,1.6));
            painter.drawPolygon(QPolygonF{h.tip,neck+normal*6.,neck-normal*6.});
            const auto label=h.tip+along*14.;
            painter.drawEllipse(label,10,10);
            painter.drawText(QRectF(label-QPointF(10,10),QSizeF(20,20)),Qt::AlignCenter,QString("XYZ").mid(h.axis,1));
        }
        painter.setPen(QPen(Qt::white,2));painter.setBrush(QColor("#28706b"));
        painter.drawEllipse(axes.first().origin,6,6);
    }
    void previewPlateDelta(QPointF cursor){
        auto& drag=plateDrag;
        const auto& axis=drag.handle;
        const auto key=axis.key;
        const auto mesh=preview->snapshot();
        auto* field=parameterEditor(key);
        if(!field||!mesh||!displayOptions.scene||!displayOptions.scene->design){clearPlateHandle();return;}
        auto p=catalog->rows.value(handleObject).fields;
        const double x0=p["x0"].toDouble(),x1=p["x1"].toDouble();
        const double unit=fs::arr::metres(*mesh);
        double delta=QPointF::dotProduct(cursor-drag.press,axis.perMetre)/QPointF::dotProduct(axis.perMetre,axis.perMetre);
        if(key=="width")delta=std::max(delta,.00001-drag.initial);
        if(key=="inset")delta=std::max(delta,-drag.initial);
        const auto& scene=*displayOptions.scene;
        if(key=="x0"||key=="x1"){
            const auto& d=*scene.design;
            // Leave the 0.01 mm minimum span intact after decimal rounding.
            constexpr double gap=.000011;
            const double lo=key=="x0"?d.lo:std::max(d.lo,x0+gap);
            const double hi=key=="x1"?d.hi:std::min(d.hi,x1-gap);
            if(lo>hi)return;
            delta=std::clamp(drag.initial+delta,lo,hi)-drag.initial;
        }
        const auto kind=scene.kinds.value(handleObject);
        if(key=="at"){
            const auto& d=*scene.design;
            const bool transverse=kind=="transverse";
            const double margin=std::max(.000001,(d.hi-d.lo)*2.e-9);
            const double lo=transverse?d.lo:-d.radius,hi=transverse?d.hi:d.radius;
            if(hi-lo<=2*margin)return;
            delta=std::clamp(drag.initial+delta,lo+margin,hi-margin)-drag.initial;
        }
        if(delta==drag.delta){clearPlateNotice();return;}
        auto plate=drag.original;
        const double value=drag.initial+delta;
        if(key=="at")plate.at=value;
        else if(key=="x0")plate.x0=value;
        else if(key=="x1")plate.x1=value;
        else if(key=="z")plate.z=value;
        else if(key=="rise")plate.rise=value;
        else if(key=="crown")plate.crown=value;
        else if(key=="width")plate.width=value;
        else if(key=="inset")plate.inset=value;
        else if(key=="offset")plate.offset=value;
        if(plate.manualKg>=0){
            const auto shift=plateShift(kind,p,key,value-p.value(key).toDouble());
            plate.manualCenter.x+=shift.x;plate.manualCenter.y+=shift.y;plate.manualCenter.z+=shift.z;
        }
        try{
            const auto live=key=="at"?
                fs::ga::previewWall(*snapshot,catalog->a.value("general").toObject(),*scene.design,plate,kind=="transverse"):
                fs::ga::previewDeck(*snapshot,*scene.design,plate);
            preview->setDeckPreview(live);
            showPlateValues(key,fmt(objectUnit.display(value)),live->panels.value(handleObject));
            clearPlateNotice();
        }catch(const std::invalid_argument& e){
            plateNotice=uiText(QString::fromUtf8(e.what()))+uiText("已保留上一次有效值。");
            warning->setText(plateNotice);
            return;
        }
        drag.delta=delta;
        // Only the point readout needs an old vertex ID for a re-clipped panel.
        const auto selected=preview->selectedPoints();
        if(selected.isEmpty())return;
        QVector<fs::PointMove> moved;moved.reserve(selected.size());
        for(const auto& point:mesh->points){
            if(!selected.contains(point.id))continue;
            auto q=point.position;
            if(key=="at")(axis.axis==0?q.x:q.y)+=delta/unit;
            else{
                const double u=(q.x*unit-x0)/(x1-x0);
                if(key=="x0"||key=="x1")q.x+=(key=="x0"?1.-u:u)*delta/unit;
                else if(key=="rise")q.z+=delta*(2*u-1)*(2*u-1)/unit;
                else if(key=="crown")q.z+=delta*fs::ga::crownFactor(scene.design->deckSpanAt(handleObject,q.x*unit),q.y*unit)/unit;
                else if(key=="z")q.z+=delta/unit;
                else if(key=="width"){
                    const double pivot=fs::ga::platformSide(p)>0?mesh->maximum.y:
                        fs::ga::platformSide(p)<0?mesh->minimum.y:p["offset"].toDouble()/unit;
                    q.y+=(q.y-pivot)*delta/drag.initial;
                }else q.y+=delta*axis.gain/unit;
            }
            moved.append({point.id,q});
        }
        preview->setPendingPointMoves(moved);showVertex();
    }
    bool plateEvent(QEvent* event){
        if(plateDrag.active&&(event->type()==QEvent::Hide||event->type()==QEvent::WindowDeactivate||
            (event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape))){
            const auto key=handleKey;
            clearPlateHandle();markPlateField(key);showVertex();return event->type()==QEvent::KeyPress;
        }
        if(event->type()==QEvent::MouseButtonPress){
            auto* e=static_cast<QMouseEvent*>(event);
            if(plateDrag.active){clearPlateHandle();showVertex();return true;}
            if(e->button()!=Qt::LeftButton)return false;
            for(const auto& h:plateAxes()){
                const auto segment=h.tip-h.origin;
                const double t=qBound(.10,QPointF::dotProduct(e->position()-h.origin,segment)/4096.,1.25);
                if(QLineF(e->position(),h.origin+segment*t).length()>9.)continue;
                auto* field=parameterEditor(h.key);if(!field)return false;
                plateDrag={true,h,e->position(),field->text(),handleStart(h.key),0,displayOptions.scene->panels.value(handleObject)};
                preview->setFocus();return true;
            }
            clearPlateHandle();
        }else if(plateDrag.active&&event->type()==QEvent::MouseMove){
            previewPlateDelta(static_cast<QMouseEvent*>(event)->position());return true;
        }else if(plateDrag.active&&event->type()==QEvent::MouseButtonRelease){
            const auto drag=plateDrag;plateDrag={};
            if(std::abs(drag.delta)<.0000005){
                restorePlatePreview(drag);showVertex();return true;
            }
            markPlateField(drag.handle.key);
            const double shown=objectUnit.display(drag.initial+drag.delta);
            auto* field=parameterEditor(handleKey);
            if(field&&field->property("frameBase").isValid())
                editObject(handleObject,handleKey,frameAtX(field->property("frameNumber").toInt(),
                    drag.initial+drag.delta-field->property("frameBase").toDouble()),-1.,true);
            else editObject(handleObject,handleKey,QString::number(shown,'g',17));
            return true;
        }
        return false;
    }

    static void sizePropertyGrid(QTableWidget* grid){
        const int h=qMax(34,grid->fontMetrics().height()+16)+(grid->objectName()=="plate_material"?4:0);
        grid->verticalHeader()->setDefaultSectionSize(h);
        grid->setFixedHeight(grid->rowCount()*h+2*grid->frameWidth()+
            (grid->horizontalHeader()->isHidden()?0:grid->horizontalHeader()->height()));
    }
    void propertyCell(QTableWidget* grid,int i,int col,const QString& label,const QString& key,
                      const QString& value,bool editable,bool numeric){
        auto* item=new QTableWidgetItem(value);
        item->setData(Qt::UserRole,key);
        item->setFlags(Qt::ItemIsEnabled);
        if(numeric)item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
        if(grid==plateMass)item->setSizeHint(QSize(qMax(1,(grid->maximumViewportSize().width()-1)/4),34));
        grid->setItem(i,col,item);
        if(!editable)return;
        if(key=="material"){
            auto* box=new QComboBox;
            materialChoice=box;
            box->setObjectName("plate_material_choice");
            box->setFrame(false);
            setStudioStyle(box,"QComboBox { background:palette(base); border:0; border-radius:0; padding-left:4px; }");
            box->setAccessibleName(label);
            addUiItem(box,"自定义",-1.);
            addUiItem(box,"碳钢",7850.);
            addUiItem(box,"铝合金",2700.);
            addUiItem(box,"不锈钢",7900.);
            int n=value.isEmpty()?0:box->findText(value);
            if(n<0){n=box->count();box->addItem(value,-1.);}
            box->setCurrentIndex(n);
            grid->setCellWidget(i,col,box);
            connect(box,&QComboBox::activated,this,[this,box](int index){
                if(syncing||box!=materialChoice||box->currentText()==uiText("多个值"))return;
                editObject(selection.value(0),"material",index?box->currentText():QString{},box->currentData().toDouble());
            });
            return;
        }
        auto* field=new QLineEdit(value);
        field->setObjectName("object_value_"+key);field->setAccessibleName(label);
        field->setMaxLength(numeric?60:80);
        if(!numeric)flatTextCell(field);
        if(numeric){
            field->setAlignment(Qt::AlignRight);
            if(grid==plateMass){
                // Keep enough space for the pencil even with millimetre coordinates.
                auto font=grid->font();
                font.setStretch(88);
                field->setFont(font);
            }
            StudioNumericPencil::installCell(field);
        }
        field->setCursorPosition(0);
        grid->setCellWidget(i,col,field);
        if(grid==parameters&&numeric&&selection.size()==1){
            field->setProperty("plateKey",key);
            field->installEventFilter(this);
        }
        connect(field,&QLineEdit::editingFinished,this,[this,grid,i,col,field,key,ids=selection]{
            if(syncing||!field->isModified()||ids!=selection||grid->cellWidget(i,col)!=field)return;
            field->setModified(false);
            grid->item(i,col)->setText(field->text());
        });
    }
    QTableWidget* propertyGrid(const char* name,int columns){
        QTableWidget* grid=columns==4?new DeviceValueTable(0):new QTableWidget(0,columns);
        grid->setObjectName(name);
        grid->verticalHeader()->hide();grid->horizontalHeader()->hide();
        grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
        grid->setSelectionMode(QAbstractItemView::NoSelection);
        grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        grid->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        if(columns==2){
            grid->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed);
            grid->setColumnWidth(0,qMax(140,grid->fontMetrics().horizontalAdvance(uiText("横向偏移 (mm)"))+20));
        }
        connect(grid,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){
            const auto key=item->data(Qt::UserRole).toString();
            if(!syncing&&!key.isEmpty())editObject(selection.value(0),key,item->text());
        });
        return grid;
    }
    StudioOptionButtons *outlineMode,*plateWeight;
    void setPlateOption(bool outline,int index){
        if(syncing||!enabled||!catalog||selection.size()!=1||index<0)return;
        const auto id=selection.first();
        auto next=*catalog;
        auto row=next.rows.value(id);
        if(!row.plate()||(outline&&row.kind!="decks"))return;
        auto& p=row.fields;
        if(!outline&&p.contains("manualKg")==bool(index))return;
        if(outline){
            const int currentSide=fs::ga::platformSide(p);
            if(index==(currentSide>0?1:currentSide<0?2:p.value("width").toDouble()>0?3:0))return;
            const auto width=p.value("width").toDouble();
            if(!index&&width>0)p["savedWidth"]=width;
            p["width"]=!index?0.:width>0?width:std::max(.001,p.value("savedWidth").toDouble(
                std::abs(snapshot->maximum.y-snapshot->minimum.y)*fs::arr::metres(*snapshot)*.5));
            if(index==1||index==2){
                p["side"]=index==1?"port":"starboard";
                if(!p.contains("inset"))p["inset"]=0.;
            }else p.remove("side");
        }else if(index){
            if(!p.contains("savedKg")){
                if(row.area<=0){objectDetails();return;}
                const auto center=row.weight.center;
                p["cgX"]=center.x;p["cgY"]=center.y;p["cgZ"]=center.z;
            }
            p["manualKg"]=p.value("savedKg").toDouble(row.weight.kg);
            p.remove("savedKg");
        }else if(p.contains("manualKg")){
            p["savedKg"]=p.take("manualKg");
        }
        next.write(id,row);submitObjects(next,selection);
    }
    QLabel *summary,*warning,*emptySelection;


    std::shared_ptr<const fs::ModelSnapshot> catalogSource;
    std::unique_ptr<Catalog> catalog;
    QHash<QString,QTreeWidgetItem*> nodes;
    QStringList targets,selection;
    QSet<QString> collapsed;
    bool objectMode()const{return showingObjects;}
    QSet<QString> roots()const{return QSet<QString>(selection.begin(),selection.end());}
    QString destination()const{
        if(selection.size()!=1||!catalog)return {};
        const auto row=catalog->rows.value(selection.first());
        return objectMode()&&row.group()?selection.first():QString{};
    }
    void toObjects(){
        showingObjects=true;deselected=false;
    }
    void attach(QJsonObject& a,const QString& id,const QString& parent){
        auto parts=a.value("parts").toObject(),p=parts.value(id).toObject();
        p.remove("layer");
        if(!parent.isEmpty()){p["group"]=parent;collapsed.remove(parent);}
        parts[id]=p;a["parts"]=parts;
        toObjects();selection={id};extra.clear();
    }
    void submitObjects(Catalog next,QStringList selected){
        if(!enabled||!objectMode()||!snapshot)return;
        auto a=fs::arr::syncReflections(next.a);
        a["version"]=1;
        try{fs::arr::validate(a);fs::arr::checkEquipmentBudget(a);}
        catch(const std::exception&){preview->setDeckPreview({});preview->setPendingPointMoves({});warning->setText(uiText("请检查对象名称、分组层级和构件尺寸。"));objectDetails();return;}
        selection=selected;partId.clear();extra.clear();commit(a,{});
    }
    void membersVisible(QSet<QString> ids,bool on){
        auto next=*catalog;
        for(auto id:next.leaves(ids)){
            auto row=next.rows[id];row.fields["visible"]=on;next.write(id,row);
        }
        submitObjects(next,selection);
    }
    void fillObjects(){
        QSignalBlocker block(objects);
        const int scroll=objects->verticalScrollBar()->value();
        objects->cancelDrag();objects->setUpdatesEnabled(false);
        // The tree deletes its row widgets on reset. Keep both export actions alive.
        for(auto* action:{exportButton,drawingButton})action->setParent(objects);
        objects->clear();nodes.clear();targets={QString{}};
        QSet<QString> reflected;
        for(auto v:catalog->a.value("parts").toObject())if(v.toObject().contains("reflectionOf"))
            reflected.insert(v.toObject().value("reflectionOf").toString());
        for(auto i=catalog->rows.begin();i!=catalog->rows.end();++i){
            const auto row=i.value();const auto id=i.key();
            auto* item=new QTreeWidgetItem;
            nodes[id]=item;
            auto name=row.fields.value("name").toString();
            if(row.space()&&name.isEmpty())name=catalog->spaces.value(id).number;
            item->setText(0,name);item->setData(0,Qt::UserRole+3,name);item->setData(0,Qt::UserRole,id);
            item->setData(0,Qt::UserRole+1,targets.size());targets<<id;
            if(!row.group())item->setData(0,Qt::UserRole+2,id);
            item->setFlags(item->flags()|Qt::ItemIsEditable);
            item->setIcon(0,studioIcon(row.part()?"Equipment":row.group()?"OpenFile":row.space()?"Compartment":structureIconKey(row.kind)));
            if(row.space()){
                const auto hint=uiText("程序识别出的封闭空间会生成舱壁");
                item->setToolTip(0,hint);
                item->setToolTip(3,hint);
            }
            item->setText(3,kindLabel(row));item->setSizeHint(0,QSize(60,28));
        }
        // Only structural items need a text column to distinguish their types.
        objects->hasStructure=std::any_of(catalog->rows.cbegin(),catalog->rows.cend(),
            [](const Entry& item){return !item.group()&&!item.part();});
        objects->updateKindColumn();
        auto order=targets.mid(1);
        std::sort(order.begin(),order.end(),[&](const QString& x,const QString& y){
            const auto& l=catalog->rows[x];const auto& r=catalog->rows[y];
            if(l.group()!=r.group())return l.group();
            if(l.space()!=r.space())return r.space();
            if(l.kind!=r.kind)return l.kind<r.kind;
            return nodes[x]->text(0)<nodes[y]->text(0);
        });
        for(const auto& id:order){
            if(id.isEmpty())continue;
            auto* node=nodes[id];auto row=catalog->rows.value(id);
            if(auto* up=nodes.value(row.parent()))up->addChild(node);else objects->addTopLevelItem(node);
        }
        for(auto i=nodes.begin();i!=nodes.end();++i){
            auto* node=i.value();const auto id=i.key();const auto row=catalog->rows.value(id);
            node->setExpanded(!collapsed.contains(id));
            auto icon=[&](int col,const char* object,const char* pic,const char* label,QToolButton* b=nullptr){
                if(!b)b=new QToolButton;
                b->setObjectName(object);b->setAutoRaise(true);b->setIcon(studioIcon(pic));b->setIconSize({17,17});
                bindUiText(b,"toolTip",label);bindUiText(b,"accessibleName",label);objects->setItemWidget(node,col,b);return b;
            };
            if(!row.space()){
                auto* del=icon(1,row.part()?"equipment_delete":"object_delete","DeleteOne",row.group()?"解散组并保留成员":"删除");
                connect(del,&QToolButton::clicked,this,[this,id]{
                    if(!catalog||!catalog->rows.contains(id))return;
                    selection.removeAll(id);
                    if(catalog->rows[id].part()){removeDevice(id);return;}
                    auto next=*catalog;next.erase(id);submitObjects(next,selection);
                });
            }
            if(row.part()){
                auto* mirror=icon(4,"equipment_symmetry","Mirror","以船体中纵剖面为镜面补出另一舷",makeSymmetryButton());
                mirror->setCheckable(true);mirror->setChecked(reflected.contains(id));
                connect(mirror,&QToolButton::clicked,this,[this,id](bool on){
                    auto a=data(),parts=a.value("parts").toObject();
                    if(on)parts[uuid()]=QJsonObject{{"reflectionOf",id}};
                    else for(auto k:parts.keys())if(parts.value(k).toObject()["reflectionOf"]==id)parts.remove(k);
                    a["parts"]=parts;commit(a,partId);
                });
            }
            auto ids=row.group()?catalog->leaves({id}):QSet<QString>{id};
            bool visible=false;
            for(auto k:ids)if(catalog->rows[k].fields.value("visible").toBool(true)){visible=true;break;}
            auto* eye=icon(2,"object_eye",visible?"LayerVisible":"LayerHidden","切换对象显示",makeLayerTreeEye());
            eye->setEnabled(!ids.isEmpty());eye->setCheckable(true);eye->setChecked(visible);
            connect(eye,&QToolButton::clicked,this,[this,id](bool on){membersVisible(selection.contains(id)?roots():QSet<QString>{id},on);});
        }
        auto* footer=new QTreeWidgetItem(objects);
        footer->setFlags(Qt::ItemIsEnabled);
        footer->setFirstColumnSpanned(true);
        auto* cell=new QWidget;
        auto* line=new QHBoxLayout(cell);line->setContentsMargins(0,0,0,0);
        line->setSpacing(4);
        auto creation=[line](const char* id,const char* icon,const char* label){
            auto* button=new QToolButton;
            button->setObjectName(id);button->setAutoRaise(true);
            button->setIcon(studioIcon(icon));button->setIconSize({22,22});
            button->setMinimumSize(32,30);button->setCursor(Qt::PointingHandCursor);
            bindUiText(button,"accessibleName",label);
            line->addWidget(button);return button;
        };
        auto* plus=creation("object_add","AddObjectGroup","新建对象组");
        auto* addObject=creation("object_add_item","AddObject","添加对象");
        connect(addObject,&QToolButton::clicked,this,[this,addObject]{
            if(!enabled||!catalog||!objectMode())return;
            auto* menu=new QMenu(objects);
            menu->setObjectName("object_create_menu");
            menu->setAttribute(Qt::WA_DeleteOnClose);
            auto* browse=menu->addAction(studioIcon("Equipment"),uiText("设备库"));
            browse->setProperty("studio_opens_dialog",true);
            browse->setObjectName("object_library");
            connect(browse,&QAction::triggered,this,[this]{showDeviceLibrary(true);});
            auto structure=[this,menu](QString key,const char* label){
                auto* action=menu->addAction(studioIcon(structureIconKey(key)),uiText(label));
                action->setObjectName("add_object_"+key);
                connect(action,&QAction::triggered,this,[this,key]{library->place(key);});
            };
            structure("platform","平台");
            structure("transverse","横舱壁");structure("longitudinal","纵舱壁");
            menu->popup(addObject->mapToGlobal(QPoint(0,addObject->height())));
        });
        line->addSpacing(16);
        for(auto* action:{exportButton,drawingButton}){
            line->addWidget(action);
            action->show();
        }
        line->addStretch();
        footer->setSizeHint(0,QSize(80,cell->sizeHint().height()));
        objects->setItemWidget(footer,0,cell);
        connect(plus,&QToolButton::clicked,this,[this]{
            if(!enabled||!catalog||!objectMode())return;
            showDeviceLibrary(false);
            auto next=*catalog;QString id=uuid();
            QJsonObject row{{"name",QString(uiText("对象组"))+" "+QString::number(next.a.value("groups").toObject().size()+1)}};
            auto parent=destination();if(!parent.isEmpty()){row["parent"]=parent;collapsed.remove(parent);}
            next.write(id,{"groups",row,{}});submitObjects(next,{id});
        });
        objects->setUpdatesEnabled(true);objects->verticalScrollBar()->setValue(scroll);
    }
    QString kindLabel(const Entry& row)const{
        if(row.group())return uiText("对象组");
        if(row.space())return uiText("舱室");
        if(row.part())return uiText("设备");
        // "decks" is the FBM collection for both legacy decks and platforms.
        if(row.kind=="decks")return uiText("平台");
        return row.kind=="transverse"?uiText("横舱壁"):uiText("纵舱壁");
    }
    // A local edit and its committed snapshot arrive separately. Keep the
    // published rooms and shared surface buffers through both notifications.
    bool syncEquipmentMass(){
        if(!catalogSource||!displayOptions.scene||!job||poll.isActive()||!job->ready||!job->plan)return false;
        const auto& old=*catalogSource;
        const auto& next=*snapshot;
        if(old.documentId!=next.documentId||old.units!=next.units||
           old.triangles.constData()!=next.triangles.constData()||old.layers.size()!=next.layers.size()||
           old.principalDimensions!=next.principalDimensions||old.waterlineZ!=next.waterlineZ||
           old.length!=next.length||old.beam!=next.beam||old.draft!=next.draft||old.name!=next.name)return false;
        for(int i=0;i<old.layers.size();++i){
            const auto& l=old.layers[i];const auto& r=next.layers[i];
            if(l.id!=r.id||l.fileLayerNumber!=r.fileLayerNumber||l.symmetric!=r.symmetric||
               l.visible!=r.visible||l.name!=r.name||l.defaultNameNumber!=r.defaultNameNumber)return false;
        }
        auto a=old.arrangement,b=next.arrangement;
        const auto before=a.take("types").toObject(),after=b.take("types").toObject();
        if(a!=b||before.size()!=after.size())return false;
        for(auto it=before.begin();it!=before.end();++it){
            if(!after.contains(it.key()))return false;
            if(it.value()==after[it.key()])continue;
            auto l=it.value().toObject(),r=after[it.key()].toObject();
            for(auto key:{"kg","gx","gy","gz","densityKgM3"}){l.remove(key);r.remove(key);}
            if(l!=r)return false;
        }
        const auto parts=b.value("parts").toObject();
        if(job->plan->equipment.size()!=parts.size())return false;
        // Match ga::assign's part order, including reflected instances.
        auto plan=std::make_shared<fs::ga::Design>(*job->plan);
        int index=0;
        for(auto it=parts.begin();it!=parts.end();++it)
            plan->equipment[index++].mass=after[it.value().toObject()["type"].toString()].toObject()["kg"].toDouble();
        auto scene=std::make_shared<fs::ga::Interior>(*displayOptions.scene);
        scene->revision=next.revision;scene->design=plan;
        job->plan=plan;job->scene=scene;displayOptions.scene=scene;
        catalogSource=snapshot;
        catalog=std::make_unique<Catalog>(next,plan.get());
        return true;
    }
    void prepareObjects(){
        if(catalogSource==snapshot||syncEquipmentMass())return;
        if(job)job->stop=true;
        poll.stop();job.reset();warning->clear();clearance->setLayoutIssue({});
        catalogSource=snapshot;displayOptions.scene.reset();
        catalog=std::make_unique<Catalog>(*snapshot);
        fillObjects();
        const auto g=data().value("general").toObject();
        if(g.isEmpty())return;
        job=std::make_shared<Work>();
        QThreadPool::globalInstance()->start([state=job,m=snapshot,g]{
            try{
                state->plan=fs::ga::build(*m,g,state->stop,g["origin"].toDouble());
                if(state->plan&&!state->stop)state->scene=fs::ga::interior(*m,state->plan,state->stop);
            }
            catch(const fs::ga::HullExtentError&){state->missingHull=fs::ga::hasPanels(g);}
            catch(const std::exception& e){state->error=QString::fromUtf8(e.what());}
            catch(...){state->error="无法生成总布置图。";}
            state->ready=true;
        });
        poll.start(50);
    }
    // Stored frame offsets use millimetres. A bare offset in the property
    // editor follows the same unit as the neighbouring numeric coordinates.
    QString frameReference(const QString& text,bool storing)const{
        static const QRegularExpression pattern(
            R"(^([Ff][Rr]\s*-?\d+\s*[+−-]\s*)(\d+(?:\.\d+)?)\s*(mm|m|ft)?$)",
            QRegularExpression::CaseInsensitiveOption);
        const auto match=pattern.match(text.trimmed());
        if(!match.hasMatch())return text;
        const auto suffix=match.captured(3).toLower();
        const double value=match.captured(2).toDouble();
        if(!storing)return match.captured(1)+QString::number(objectUnit.display(value*.001),'f',3);
        const double mm=suffix=="mm"?value:suffix=="ft"?value*304.8:
                        suffix=="m"?value*1000.:objectUnit.model(value)*1000.;
        auto amount=QString::number(mm,'f',12);
        while(amount.endsWith('0'))amount.chop(1);
        if(amount.endsWith('.'))amount.chop(1);
        return match.captured(1)+amount;
    }
    void objectDetails(){
        const auto ids=catalog->leaves(roots());
        QStringList devices;bool structures=false;
        fs::arr::Load total;
        for(auto id:ids){
            const auto& row=catalog->rows[id];
            if(row.part())devices<<id;
            if(row.space())continue;
            if(row.plate())structures=true;
            total.add(row.weight.kg,row.weight.center);
        }
        if(devices.removeOne(partId))devices.prepend(partId);
        partId=devices.isEmpty()?QString{}:devices.takeFirst();extra=devices;
        const auto id=selection.value(0);
        const bool single=selection.size()==1&&catalog->rows.contains(id);
        const auto row=catalog->rows.value(id);
        const bool device=single&&row.part();
        rightStack->setCurrentIndex(1);fieldsStack->setCurrentIndex(device?0:1);
        const auto kg=QString::number(total.kg,'f',3);
        const auto center=total.kg>0?QString("%1, %2, %3 %4").arg(fmt(objectUnit.display(total.center.x)),fmt(objectUnit.display(total.center.y)),fmt(objectUnit.display(total.center.z)),objectUnit.symbol):QString("—");
        const bool group=single&&row.group();
        summary->setVisible(!selection.isEmpty()&&!device&&!row.space());
        summary->setText(selection.isEmpty()||device?QString{}:
            structures&&(!job||!job->ready||!job->plan)?uiText("构件重量尚未计算"):
            uiText(QStringLiteral("%1 个对象    %2 kg    重心 %3")).arg(ids.size()).arg(kg,center));
        emptySelection->setVisible(std::none_of(catalog->rows.cbegin(),catalog->rows.cend(),[](const auto& r){return !r.group();}));
        const bool deck=single&&row.kind=="decks";
        const int side=fs::ga::platformSide(row.fields);
        const bool plate=single&&row.plate();
        const bool manual=plate&&row.fields.contains("manualKg");
        const int mode=side>0?1:side<0?2:row.fields.value("width").toDouble()>0?3:0;
        if(handleObject!=id||!plate){clearPlateHandle();handleObject=plate?id:QString{};}
        if(device)return;
        QSignalBlocker block(parameters),materialBlock(plateMaterial),massBlock(plateMass);
        for(auto* grid:{parameters,plateMaterial,plateMass})grid->setRowCount(0);
        const bool batch=!single&&selection.size()>1&&!row.group()&&std::all_of(selection.begin(),selection.end(),
            [&](const QString& k){return catalog->rows.value(k).kind==row.kind;});
        const bool batchPlate=batch&&row.plate()&&std::all_of(selection.begin(),selection.end(),
            [&](const QString& k){return !catalog->rows.value(k).fields.contains("manualKg");});
        const bool positioning=plate&&(deck||row.kind=="transverse");
        parameters->clearSpans();
        parameters->setColumnCount(positioning?4:2);
        parameters->horizontalHeader()->setVisible(positioning);
        parameters->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        if(positioning){
            parameters->setHorizontalHeaderLabels({uiText("属性"),uiText("定位方式"),uiText("数值"),uiText("偏移量")});
            for(int col:{2,3})parameters->horizontalHeaderItem(col)->setToolTip(objectUnit.symbol);
            parameters->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Fixed);
            parameters->setColumnWidth(1,106);
        }else{
            parameters->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed);
            parameters->setColumnWidth(0,140);
        }
        objectFrames=fs::ga::frameList(catalog->a.value("general").toObject());
        parameters->setVisible(batch||(single&&!group));
        objectTitle->setVisible(batch||(single&&!group));
        outlineMode->setVisible(deck);
        plateTitle->setVisible(plate||batchPlate);
        plateWeight->setVisible(plate);
        plateMaterial->setVisible((plate&&!manual)||batchPlate);
        plateMass->setVisible(plate);
        if(deck)outlineMode->setCurrentIndex(mode);
        if(plate){
            plateWeight->setCurrentIndex(manual?1:0);
            plateWeight->option(1)->setEnabled(manual||row.area>0||row.fields.contains("savedKg"));
            summary->hide();
        }
        if(!batch&&(!single||group)){info->layout()->activate();return;}
        auto* grid=parameters;
        auto add=[&](QString label,QString key,QString value,bool editable,bool numeric=false){
            if(batch){
                if(!editable||key=="name"||key=="at"||key=="z")return;
                auto field=[&](QString k){
                    const auto e=catalog->rows.value(k);
                    if(e.part())return catalog->a["types"].toObject().value(e.fields["type"].toString()).toObject().value(key);
                    return e.fields.contains(key+"_fr")?e.fields.value(key+"_fr"):e.fields.value(key);
                };
                for(auto k:selection)if(field(k)!=field(id)){value=uiText("多个值");break;}
            }
            int i=grid->rowCount();grid->insertRow(i);
            auto* first=new QTableWidgetItem(label);first->setFlags(Qt::ItemIsEnabled);
            const int unitStart=label.lastIndexOf(" (");
            if(positioning&&grid==parameters&&unitStart>0&&label.endsWith(')')){
                first->setText(label.left(unitStart));
                first->setToolTip(label);
            }
            first->setData(Qt::UserRole,key);
            if(key=="crown")first->setToolTip(label+"\n"+uiText("每个横剖面上，板面中点相对两侧边缘的高度。正值向上拱，负值向下凹。"));
            grid->setItem(i,0,first);
            if(positioning&&grid==parameters){
                if(key=="x0"||key=="x1"||key=="at"){
                    const auto ref=row.fields.value(key+"_fr").toString();
                    propertyCell(grid,i,2,label,key,value,ref.isEmpty(),true);
                    positionRow(i,key,row.fields.value(key).toDouble(),ref,objectFrames);
                    return;
                }
                grid->setSpan(i,1,1,3);
            }
            propertyCell(grid,i,1,label,key,value,editable,numeric);
        };
        if(batch&&row.part()){
            auto t=catalog->a["types"].toObject().value(row.fields["type"].toString()).toObject();
            add(uiText("制造商"),"maker",t["maker"].toString(),true);
            add(uiText("型号"),"model",t["model"].toString(),true);
        }
        if(row.space()){
            auto room=catalog->spaces[id];
            add(uiText("用途"),"use",room.use,true);add(uiText("估算容积 (m³)"),{},fmt(room.volume),false);
            add(QString(uiText("体积形心 (mm)")).replace("(mm)","("+objectUnit.symbol+")"),{},QString("%1, %2, %3").arg(fmt(objectUnit.display(room.center.x)),fmt(objectUnit.display(room.center.y)),fmt(objectUnit.display(room.center.z))),false);
            add(uiText("上界"),{},room.open?uiText("开放"):uiText("有界"),false);
            add(uiText("设备"),{},room.equipment.join(", "),false);
            add(uiText("边界构件"),{},room.boundaries.join("、"),false);
        }
        if(row.plate()){
            auto dim=[&](const char* field,const char* label,double factor=0.){
                const auto ref=row.fields.value(QString(field)+"_fr").toString();
                const auto title=QString(uiText(label)).replace("(mm)","("+objectUnit.symbol+")");
                const double shown=row.fields.value(field).toDouble()*(factor?factor:objectUnit.scale);
                add(title,field,ref.isEmpty()?fmt(shown):frameReference(ref,false),true,true);
            };
            if(row.kind=="decks"){
                dim("x0","起点 X (mm)");dim("x1","终点 X (mm)");dim("z","标高 Z (mm)");dim("crown","拱高 (mm)");dim("rise","端部升高 (mm)");
                if(!batch&&mode)dim("width","宽度 (mm)");
                if(!batch&&mode==3)dim("offset","横向偏移 (mm)");
                if(!batch&&side)dim("inset","离舷距离 (mm)");
            }else dim("at",row.kind=="transverse"?"X (mm)":"Y (mm)");
            if((plate&&!manual)||batchPlate){
                grid=plateMaterial;
                add(uiText("材料"),"material",row.fields.value("material").toString(),true);
                dim("thickness","板厚 (mm)");
                dim("density","密度 (kg/m³)",1.);
            }
            if(plate){
                grid=parameters;
                add(uiText("面积 (m²)"),"area",row.area>0?fmt(row.area):"—",false,true);
                plateMass->setRowCount(1);
                const QStringList keys{"manualKg","cgX","cgY","cgZ"};
                const double values[]{row.weight.kg,row.weight.center.x,row.weight.center.y,row.weight.center.z};
                for(int col=0;col<4;++col){
                    const auto key=keys[col];
                    const double factor=col?objectUnit.scale:1.;
                    const auto value=manual?fmt(row.fields.value(key).toDouble()*factor):
                        row.area>0?fmt(values[col]*factor):QString("—");
                    propertyCell(plateMass,0,col,plateMass->horizontalHeaderItem(col)->text(),key,value,manual,true);
                }
            }
        }
        refreshStudioDataTable(plateMass);
        for(auto* table:{parameters,plateMaterial,plateMass})sizePropertyGrid(table);
        if(!handleKey.isEmpty()){
            if(!parameterEditor(handleKey))clearPlateHandle();
            else markPlateField(handleKey);
        }
    }
    void editObject(const QString& id,const QString& key,const QString& value,double preset=-1.,bool storedFrame=false){
        if(!catalog||!catalog->rows.contains(id)||!enabled)return;
        auto next=*catalog;
        const auto ids=key=="name"?QStringList{id}:selection;
        for(const auto& target:ids){
        auto row=next.rows.value(target);
        if(row.kind!=next.rows.value(id).kind)return;
        if(key=="model"||key=="maker"){
            auto types=next.a["types"].toObject();auto type=row.fields["type"].toString();
            auto t=types[type].toObject();t[key]=value.trimmed();types[type]=t;next.a["types"]=types;
            continue;
        }
        if(key=="name"||key=="material"||key=="use"){
            row.fields[key]=value.trimmed();
            if(key=="material"&&preset>=0)row.fields["density"]=preset;
        }
        else{
            const auto raw=value.trimmed();
            if((key=="x0"||key=="x1"||(key=="at"&&row.kind=="transverse"))&&raw.startsWith("FR",Qt::CaseInsensitive)){
                try{
                    const auto frames=fs::ga::frameList(next.a.value("general").toObject());
                    const auto stored=storedFrame?raw:frameReference(raw,true);
                    row.fields[key]=fs::ga::resolveFrame(frames,stored);
                    row.fields[key+"_fr"]=stored;
                }catch(...){warning->setText(uiText("找不到指定肋位，请检查肋号或输入坐标。"));objectDetails();return;}
            }else{
                bool ok=false;double number=raw.toDouble(&ok);if(!ok)number=QLocale().toDouble(raw,&ok);
                if(!ok||!std::isfinite(number)){warning->setText(uiText("请检查表格中的数值。"));objectDetails();return;}
                if((key=="width"&&number<=0)||((key=="inset"||key=="manualKg")&&number<0)){
                    warning->setText(uiText("宽度须大于零，离舷距离和重量不能为负。"));objectDetails();return;
                }
                row.fields[key]=number/((key=="density"||key=="manualKg")?1.:objectUnit.scale);row.fields.remove(key+"_fr");
            }
        }
        if(row.kind=="decks"||key=="at"){
            const double d=row.fields.value(key).toDouble()-next.rows.value(target).fields.value(key).toDouble();
            fs::ga::translatePlate(row.fields,plateShift(row.kind,row.fields,key,d));
        }
        next.write(target,row);
        }
        submitObjects(next,selection);
    }
    void createStructure(QString key,const QString& folder){
        auto next=*catalog;
        const auto& m=*snapshot;
        auto g=next.a.value("general").toObject();
        if(g.isEmpty())g=fs::ga::boundarySettings(m);
        const double unit=fs::arr::metres(m);
        const double lo=m.minimum.x*unit,hi=m.maximum.x*unit;
        if(key=="platform")key="decks";
        auto items=g.value(key).toArray();
        const auto id=uuid();
        const QString label=key=="decks"?uiText("平台"):key=="transverse"?uiText("横舱壁"):uiText("纵舱壁");
        QJsonObject row{{"id",id},{"name",label+" "+QString::number(items.size()+1)},
                        {"material",""},{"density",0},{"thickness",0}};
        if(!folder.isEmpty()){row["group"]=folder;collapsed.remove(folder);}
        for(int n=items.size();n<=128;++n){
            const double fraction=n==0?.5:n%2?.5-.5*(n+1)/(n+3):.5+.5*n/(n+2);
            const double value=key=="decks"?(m.minimum.z+fraction*(m.maximum.z-m.minimum.z))*unit:
                key=="transverse"?lo+fraction*(hi-lo):(fraction-.5)*m.beam*unit;
            const auto field=key=="decks"?"z":"at";
            row[field]=value;
            if(std::none_of(items.cbegin(),items.cend(),[&](auto item){
                return std::abs(item.toObject().value(field).toDouble()-value)<1e-7;
            }))break;
        }
        if(key=="decks"){
            row["kind"]="platform";
            row["x0"]=lo+.25*(hi-lo);row["x1"]=lo+.75*(hi-lo);
            row["width"]=std::abs(m.maximum.y-m.minimum.y)*unit*.5;
            row["offset"]=0;row["crown"]=0;row["rise"]=0;
        }
        items.append(row);g[key]=items;next.a["general"]=g;
        submitObjects(next,{id});
    }
    void createObjectUi(QVBoxLayout* col){
        objects=new ArrangementTree;objects->setObjectName("object_tree");leftStack->addWidget(objects);
        objects->setMinimumWidth(300);objects->setColumnCount(5);objects->setHeaderHidden(true);objects->setIndentation(17);objects->setRootIsDecorated(false);
        objects->setSelectionMode(QAbstractItemView::ExtendedSelection);
        objects->header()->setStretchLastSection(false);objects->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        objects->header()->moveSection(3,1);objects->header()->moveSection(4,3);
        for(int c=1;c<5;++c){
            objects->header()->setSectionResizeMode(c,QHeaderView::Fixed);
            objects->setColumnWidth(c,c==3?80:28);
        }
        library->hover=[this](std::optional<QPoint> pos){return objects->highlightFolder(pos);};
        library->insert=[this](QString key,QJsonObject record,std::optional<QPoint> pos){
            if(!enabled||!snapshot||!catalog||!objectMode())return;
            const auto folder=pos?objects->dropFolder(*pos):std::optional<QString>(destination());
            if(!folder||(!folder->isEmpty()&&!catalog->rows.value(*folder).group()))return;
            showDeviceLibrary(false);
            if(key=="device")create(*folder);
            else if(key=="library")placeDevice(record,*folder);
            else createStructure(key,*folder);
        };
        objects->setExpandsOnDoubleClick(false);
        objects->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed);
        objects->canMove=[this](fs::EntityId i){
            return enabled&&catalog&&catalog->canMove(roots(),targets.value(int(i)));
        };
        objects->moveTo=[this](fs::EntityId i){
            auto next=*catalog;const auto parent=targets.value(int(i));collapsed.remove(parent);
            next.move(roots(),parent);submitObjects(next,selection);
        };
        objects->blankClick=[this]{showDeviceLibrary(false);};
        connect(objects,&QTreeWidget::itemClicked,this,[this]{resumeEditing();});
        connect(objects,&QTreeWidget::itemSelectionChanged,this,[this]{
            if(syncing||!objectMode())return;
            if(objects->selectedItems().isEmpty()&&!selection.isEmpty()){syncObjectSelection();return;}
            showDeviceLibrary(false);
            selection.clear();for(auto* item:objects->selectedItems())selection<<item->data(0,Qt::UserRole).toString();
            deselected=false;extra.clear();partId.clear();refresh();
        });
        connect(objects,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem* row,int col){
            if(syncing||col||!objectMode())return;
            const QString id=row->data(0,Qt::UserRole).toString(),text=row->text(0).trimmed();
            if(text==row->data(0,Qt::UserRole+3).toString())return;
            {QSignalBlocker block(objects);row->setText(0,row->data(0,Qt::UserRole+3).toString());}
            if(!text.isEmpty())editObject(id,"name",text);
        });
        connect(objects,&QTreeWidget::itemCollapsed,this,[this](QTreeWidgetItem* i){collapsed.insert(i->data(0,Qt::UserRole).toString());});
        connect(objects,&QTreeWidget::itemExpanded,this,[this](QTreeWidgetItem* i){collapsed.remove(i->data(0,Qt::UserRole).toString());});
        objects->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(objects,&QTreeWidget::customContextMenuRequested,this,[this](QPoint p){
            if(!objects->itemAt(p)||!objects->itemAt(p)->data(0,Qt::UserRole).isValid()||!enabled)return;
            auto* menu=new QMenu(objects);menu->setAttribute(Qt::WA_DeleteOnClose);
            if(std::all_of(selection.begin(),selection.end(),[&](auto id){return catalog->rows[id].part();}))equipmentMenu(*menu);
            if(selection.size()==1&&!partId.isEmpty()){
                const auto type=data()["types"].toObject()[part()["type"].toString()].toObject();
                const auto current=type["shape"].toString();
                if(current!="mesh"){
                    auto* shape=menu->addMenu(studioIcon("Equipment"),uiText("形状"));
                    auto choice=[&](const char* label,QString value){
                        auto* entry=shape->addAction(uiText(label),this,[this,value,id=partId]{
                            if(enabled&&partId==id)modify("shape",value,true);
                        });
                        entry->setCheckable(true);entry->setChecked(current==value);
                    };
                    choice("箱体","box");choice("座椅","seat");choice("蓄电池","battery");choice("横梁","beam");
                }
            }
            if(catalog->canMove(roots(),{}))menu->addAction(uiText("移到顶层"),this,[this]{objects->moveTo(0);});
            if(menu->isEmpty())menu->deleteLater();else menu->popup(objects->viewport()->mapToGlobal(p));
        });

        warning=new QLabel;warning->setWordWrap(true);warning->setObjectName("object_notice");col->addWidget(warning);
        auto* scroll=new QScrollArea;scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);
        info=new QWidget;scroll->setWidget(info);fieldsStack->addWidget(scroll);
        auto* layout=new QVBoxLayout(info);layout->setSpacing(8);
        layout->setContentsMargins(8,0,4,4);
        emptySelection=new QLabel(uiText("无对象"));
        emptySelection->setWordWrap(true);layout->addWidget(emptySelection);
        summary=new QLabel;summary->setObjectName("object_summary");summary->setWordWrap(true);layout->addWidget(summary);
        outlineMode=new StudioOptionButtons;outlineMode->setObjectName("platform_outline");
        for(auto text:{"全宽","贴合左舷","贴合右舷","自由布置"})addUiItem(outlineMode,text);
        outlineMode->setToolTip(uiText("沿船宽方向量取宽度和离舷距离。超出船壳的部分自动裁剪。"));
        plateWeight=new StudioOptionButtons;plateWeight->setObjectName("platform_weight_mode");
        for(auto text:{"按材料密度计算","手动指定"})addUiItem(plateWeight,text);
        plateWeight->setToolTip(uiText("按面积、板厚和密度估算板重，或指定整块构件的重量和全船坐标系重心。"));
        auto title=[layout](const char* label){
            auto* text=new QLabel(uiText(label));auto font=text->font();font.setBold(true);text->setFont(font);
            layout->addWidget(text);return text;
        };
        for(auto buttons:{outlineMode,plateWeight})
            connect(buttons,&QComboBox::activated,this,[this,buttons](int i){setPlateOption(buttons==outlineMode,i);});
        objectTitle=title("对象信息");
        layout->addWidget(outlineMode);
        parameters=propertyGrid("object_fields",2);
        layout->addWidget(parameters);
        connect(parameters,&QTableWidget::cellPressed,this,[this](int row,int){
            selectPlateHandle(parameters->item(row,0)->data(Qt::UserRole).toString());
        });
        plateTitle=title("对象重量和重心");
        layout->addWidget(plateWeight);
        plateMaterial=propertyGrid("plate_material",2);layout->addWidget(plateMaterial);
        plateMass=propertyGrid("plate_mass",4);
        setStudioHeaderGroups(plateMass,{});
        configureStudioResultTable(plateMass,true);
        plateMass->setHorizontalHeaderLabels({uiText("重量 (kg)"),"X","Y","Z"});
        auto* header=plateMass->horizontalHeader();
        header->show();
        connect(header,&QHeaderView::geometriesChanged,this,[this]{sizePropertyGrid(plateMass);});
        layout->addWidget(plateMass);layout->addStretch();
        info->installEventFilter(this);
        connect(&poll,&QTimer::timeout,this,[this]{
            if(!job||!job->ready)return;
            if(objects->moving()||objects->findChild<QLineEdit*>()||plateDrag.active)return;
            if(auto* field=qobject_cast<QLineEdit*>(QApplication::focusWidget());
                field&&info->isAncestorOf(field)&&field->isModified())return;
            if(materialChoice&&materialChoice->view()->isVisible())return;
            poll.stop();
            if(snapshot!=catalogSource){catalogSource.reset();return;}
            displayOptions.scene=job->scene;
            if(job->missingHull)warning->setText(panelHullHint());
            else if(!job->plan){
                warning->setText(uiText(job->error));
                clearance->setLayoutIssue(job->error);
            }
            else if(!job->plan->invalidEquipment.empty())warning->setText(uiText("设备几何异常，请在「对象」中点击检查记录定位。")+job->plan->invalidEquipment.join("、"));
            catalog=std::make_unique<Catalog>(*snapshot,job->plan.get());
            fillObjects();refresh();
        });
    }
public:
    void setObjectPage(bool objectsPage){
        if(showingObjects==objectsPage&&(!objectsPage||(!selection.isEmpty()&&owner->window()->isVisible())))return;
        showingObjects=objectsPage;
        extra.clear();partId.clear();selection.clear();deselected=false;
        if(objectMode()&&snapshot){
            prepareObjects();
            QTreeWidgetItem* first=nullptr;
            for(QTreeWidgetItemIterator it(objects);*it;++it){
                const auto id=(*it)->data(0,Qt::UserRole).toString();
                if(!catalog->rows.contains(id)||catalog->rows.value(id).group())continue;
                if(!first)first=*it;
                if(!(*it)->parent()){first=*it;break;}
            }
            if(first){
                for(auto* parent=first->parent();parent;parent=parent->parent())parent->setExpanded(true);
                selection<<first->data(0,Qt::UserRole).toString();
            }
        }
        refresh();
        if(objectMode()&&objects->currentItem())objects->scrollToItem(objects->currentItem());
    }
private:
    void refreshMode(){
        auto* dialog=owner->window();
        if(dialog->property("objectPage").toBool()!=objectMode()){
            const auto available=dialog->screen()->availableGeometry();
            const auto bounds=(available.size()-QSize(32,64)).expandedTo(QSize(1,1));
            const auto preset=objectMode()?QSize(qMax(1080,qRound(available.width()*.84)),
                                                 qMax(720,qRound(available.height()*.86))):QSize(810,510);
            if(!dialog->isMaximized()){
                const auto last=objectMode()?"layerSize":"objectSize";
                dialog->setProperty(last,dialog->size());
                auto size=dialog->property(objectMode()?"objectSize":"layerSize").toSize();
                if(!size.isValid())size=preset;
                auto center=dialog->isVisible()?dialog->geometry().center():available.center();
                size=size.boundedTo(bounds);
                QRect box(QPoint(),size);box.moveCenter(center);
                box.moveLeft(qBound(available.left(),box.left(),available.right()-size.width()+1));
                box.moveTop(qBound(available.top()+32,box.top(),qMax(available.top()+32,available.bottom()-size.height()+1)));
                dialog->setGeometry(box);
            }
            dialog->setProperty("objectPage",objectMode());
            setStudioWindowIcon(dialog,objectMode()?"Object":"Layers");
            dialog->setWindowTitle(objectMode()?uiText("对象"):uiText("图层","collection"));
        }
        const bool on=objectMode();
        clearance->setVisible(on&&snapshot&&!snapshot->arrangement["parts"].toObject().isEmpty());
        if(!on)editingSpace=inspecting=previewingGap=false;
        if(!on)showDeviceLibrary(false);
        warning->setVisible(on);
        if(!on)return;
        leftStack->setCurrentWidget(objects);prepareObjects();
        syncObjectSelection();
        objectDetails();
    }
    void syncObjectSelection(){
        const QSignalBlocker block(objects);
        objects->clearSelection();
        objects->setCurrentItem(nodes.value(selection.value(0)),0,QItemSelectionModel::NoUpdate);
        for(auto id:selection)if(auto* item=nodes.value(id))item->setSelected(true);
    }
    ~ArrangementEditor()override{if(job)job->stop=true;}
