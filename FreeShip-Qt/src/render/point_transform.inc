// Interactive transforms share the existing, atomic point-move submission path.
namespace {
class NudgeStepField final : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;
protected:
    QString textFromValue(double value) const override {
        auto text=QDoubleSpinBox::textFromValue(value);
        const auto decimal=locale().decimalPoint();
        const auto zero=locale().zeroDigit();
        if(text.contains(decimal)){
            while(text.endsWith(zero))text.chop(zero.size());
            if(text.endsWith(decimal))text.chop(decimal.size());
        }
        return text;
    }
    void wheelEvent(QWheelEvent* event) override {event->accept();}
    void keyPressEvent(QKeyEvent* event) override {
        QDoubleSpinBox::keyPressEvent(event);
        if(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter){
            parentWidget()->parentWidget()->setFocus(Qt::OtherFocusReason);
            event->accept();
        }
    }
};
double transformDisplayFactor(HullTransform tool,bool imperial,bool object){
    if(tool==HullTransform::Move&&object&&!imperial)return modelingLengthUnit("metric").scale;
    if(tool==HullTransform::Scale)return 100.;
    if(isRotationTransform(tool))return 180./Pi;
    return imperial?1.:1000.;
}
class TransformValueField final : public QDoubleSpinBox {
public:
    explicit TransformValueField(QWidget* parent):QDoubleSpinBox(parent){
        connect(lineEdit(),&QLineEdit::textEdited,this,[this]{edited_=hasAcceptableInput();});
    }
    bool takeEdit(){return std::exchange(edited_,false);}
    QLineEdit* input() const {return lineEdit();}
    std::function<void()> cancel;
protected:
    QString textFromValue(double value) const override {
        auto format=locale();format.setNumberOptions(format.numberOptions()|QLocale::OmitGroupSeparator);
        auto text=format.toString(value,'f',decimals());
        if(text.contains(locale().decimalPoint())){
            while(text.endsWith(locale().zeroDigit()))text.chop(locale().zeroDigit().size());
            if(text.endsWith(locale().decimalPoint()))text.chop(locale().decimalPoint().size());
        }
        return text;
    }
    void wheelEvent(QWheelEvent* event) override {event->accept();}
    void stepBy(int steps) override {
        const double before=value();
        QDoubleSpinBox::stepBy(steps);
        edited_|=value()!=before;
    }
    void keyPressEvent(QKeyEvent* event) override {
        if(event->key()==Qt::Key_Escape){
            edited_=false;
            lineEdit()->setText(textFromValue(value()));
            if(cancel)cancel();
            event->accept();return;
        }
        QDoubleSpinBox::keyPressEvent(event);
    }
private:
    bool edited_=false;
};
}

static ModelingLengthUnit nudgeLengthUnit(const QString& units,bool object){
    if(!object&&units!="imperial")return {"m",1.};
    return arrangementLengthUnit(units);
}
void HullView::setPointNudgeStep(double metres) {
    if(!std::isfinite(metres)||metres<=0)return;
    auto& nudge=state_->nudge;
    nudge.metres=metres;
    if(nudge.field&&state_->snapshot){
        const auto unit=nudgeLengthUnit(state_->snapshot->units,state_->deviceDetail);
        const QSignalBlocker block(nudge.field);
        nudge.field->setSuffix(unit.suffix());
        nudge.field->setRange(unit.display(.000001),unit.display(1e6));
        nudge.field->setValue(unit.display(metres));
    }
}

bool HullView::pressNudgeKey(QKeyEvent* event) {
    auto& s=*state_;
    auto& nudge=s.nudge;
    const int key=event->key();
    if(key<Qt::Key_Left||key>Qt::Key_Down||
       (event->modifiers()&~Qt::KeyboardModifiers(Qt::KeypadModifier))!=Qt::NoModifier||
       !s.editingEnabled||!s.snapshot||!s.display||
       s.backgroundMode!=BackgroundMode::None||s.flowPlacement||s.pointPlacement||
       (!nudge.preview&&s.gesture!=State::Gesture::None)||
       (!nudge.awaitingRevision&&(!s.pendingPointPositions.isEmpty()||(canSubmitPointNudge&&!canSubmitPointNudge()))))return false;
    if(event->isAutoRepeat()||nudge.keys.contains(key))return true;
    if(nudge.keys.isEmpty()&&!nudge.preview){
        fs::Vec3 center;
        if(!s.transformCenter(center))return false;
        s.pivot=center;
    }
    nudge.keys.insert(key);
    nudge.settle.stop();
    nudge.initialPulse=true;
    // A short first-pulse window combines direction keys pressed together.
    nudge.pulse.start(12);
    return true;
}

void HullView::advanceNudge() {
    auto& s=*state_;
    auto& nudge=s.nudge;
    if(nudge.keys.isEmpty())return;
    const double step=nudge.metres/(s.snapshot->units=="imperial"?.3048:1.);
    const double horizontal=step*(int(nudge.keys.contains(Qt::Key_Right))-int(nudge.keys.contains(Qt::Key_Left)));
    const double vertical=step*(int(nudge.keys.contains(Qt::Key_Up))-int(nudge.keys.contains(Qt::Key_Down)));
    if(horizontal||vertical){
        fs::Vec3 right,up,depth;
        s.basis(right,up,depth);
        // The aft half of the split body plan is reflected on screen.
        if(s.splitBody()&&s.pivot.x<=fs::presentation::splitLocation(*s.snapshot))right.y=-right.y;
        nudge.delta.x+=horizontal*right.x+vertical*up.x;
        nudge.delta.y+=horizontal*right.y+vertical*up.y;
        nudge.delta.z+=horizontal*right.z+vertical*up.z;
        previewNudge();
    }
    const int delay=nudge.initialPulse?240:40;
    nudge.initialPulse=false;
    nudge.pulse.start(delay);
}

void HullView::previewNudge() {
    auto& s=*state_;
    auto& nudge=s.nudge;
    if(!s.snapshot||!s.display||!s.editingEnabled||!s.pendingPointPositions.isEmpty()||
       (canSubmitPointNudge&&!canSubmitPointNudge()))return;
    if(nudge.preview&&samePosition(s.dragDelta,nudge.delta))return;
    const bool moved=!samePosition(nudge.delta,{});
    if(!nudge.preview){
        if(!moved||s.gesture!=State::Gesture::None||!s.transformCenter(s.pivot))return;
        finishPresentation();
        s.dragStarts.clear();
        for(auto id:s.transformPoints()){
            const auto index=s.display->pointIndices.constFind(id);
            if(index==s.display->pointIndices.cend())continue;
            const auto& point=s.display->points[*index];
            if(!point.locked&&point.batchMovable)s.dragStarts.append({id,point.position});
        }
        nudge.preview=true;
        s.gesture=State::Gesture::Move;
    }
    s.dragDelta=nudge.delta;
    s.moved=moved;
    if(onTransformPreview)onTransformPreview(transformMoves());
    if(onPointMovePreviewChanged)onPointMovePreviewChanged();
    if(s.transformEditor.panel&&!s.transformEditor.panel->isHidden())refreshTransformEditor();
    positionNudgeEditor(moved);
    update();
}

void HullView::commitNudge() {
    auto& s=*state_;
    auto& nudge=s.nudge;
    if(!nudge.keys.isEmpty()||nudge.awaitingRevision||!s.pendingPointPositions.isEmpty()||
       (canSubmitPointNudge&&!canSubmitPointNudge()))return;
    previewNudge();
    if(!nudge.preview)return;
    const auto revision=s.snapshot->revision;
    finishTransform();
    if(!s.pendingPointPositions.isEmpty())nudge.awaitingRevision=revision+1;
    positionNudgeEditor();
}

void HullView::resumePointNudge() {
    auto& nudge=state_->nudge;
    if(!nudge.awaitingRevision)return;
    const auto expected=*nudge.awaitingRevision;
    QTimer::singleShot(0,this,[this,expected]{
        auto& s=*state_;
        if(s.nudge.awaitingRevision!=expected||(canSubmitPointNudge&&!canSubmitPointNudge()))return;
        if(!s.snapshot||s.snapshot->revision!=expected){cancelPointNudge();return;}
        s.nudge.awaitingRevision.reset();
        if(s.nudge.keys.isEmpty()&&!s.nudge.settle.isActive())commitNudge();
        else previewNudge();
        positionNudgeEditor();
    });
}

void HullView::cancelPointNudge() {
    auto& nudge=state_->nudge;
    if(nudge.preview||!nudge.keys.isEmpty()||!samePosition(nudge.delta,{}))cancelGesture();
    nudge.awaitingRevision.reset();
    hideNudgeEditor();
}

void HullView::hideNudgeEditor() {
    if(auto* editor=state_->nudge.editor)editor->hide();
}

void HullView::positionNudgeEditor(bool show) {
    auto& s=*state_;
    auto& nudge=s.nudge;
    if(!show&&(!nudge.editor||nudge.editor->isHidden()))return;
    if(!s.display||!s.snapshot)return;
    fs::Vec3 center;
    if(nudge.preview)center=s.movedPosition(s.pivot);
    else if(!s.transformCenter(center))return;
    if(!nudge.editor){
        auto* panel=new QFrame(this);
        panel->setObjectName("NudgeStepEditor");
        panel->setProperty("studio_overlay",true);
        setStudioStyle(panel,"QFrame#NudgeStepEditor{background:#f8fbf8;border:1px solid #adc7bc;border-radius:5px;}"
                             "QFrame#NudgeStepEditor QLabel{color:#24463d;border:0;}");
        auto* row=new QHBoxLayout(panel);
        row->setContentsMargins(6,3,5,3);row->setSpacing(5);
        auto* label=new QLabel;
        bindUiText(label,"text","步长");
        row->addWidget(label);
        auto* field=new NudgeStepField;
        field->setObjectName("NudgeStep");
        bindUiText(field,"accessibleName","方向键微调步长");
        field->setDecimals(10);field->setRange(.000001,1e6);
        field->setKeyboardTracking(false);
        field->setButtonSymbols(QAbstractSpinBox::NoButtons);
        field->setFixedWidth(field->fontMetrics().horizontalAdvance("0.0000000000 ft")+18);
        label->setBuddy(field);
        row->addWidget(field);
        nudge.editor=panel;nudge.field=field;
        setPointNudgeStep(nudge.metres);
        connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){
            if(!state_->snapshot)return;
            const double metres=nudgeLengthUnit(state_->snapshot->units,state_->deviceDetail).model(value);
            setPointNudgeStep(metres);
            if(onPointNudgeStepChanged)onPointNudgeStepChanged(metres);
        });
    }else if(nudge.field->suffix()!=nudgeLengthUnit(s.snapshot->units,s.deviceDetail).suffix()){
        setPointNudgeStep(nudge.metres);
    }
    auto* panel=nudge.editor;
    if(panel->layout()->activate()||panel->isHidden())panel->adjustSize();
    const QPoint anchor=project(s.handlePosition(center)).toPoint();
    const auto available=rect().adjusted(6,6,-6,-6);
    const auto blocked=pointNudgeObstruction?pointNudgeObstruction():QRect{};
    const QRect axes(anchor-QPoint(78,78),QSize(157,157));
    const int w=panel->width(),h=panel->height();
    const QPoint candidates[]{anchor+QPoint(-w/2,84),anchor+QPoint(-w/2,-h-84),
        anchor+QPoint(-w-84,-h/2),anchor+QPoint(84,-h/2)};
    QPoint best;
    double lowest=std::numeric_limits<double>::max();
    for(auto at:candidates){
        at.setX(std::clamp(at.x(),available.left(),std::max(available.left(),available.right()-w+1)));
        at.setY(std::clamp(at.y(),available.top(),std::max(available.top(),available.bottom()-h+1)));
        const QRect position(at,panel->size());
        const QRect overlap=position.intersected(blocked),axesOverlap=position.intersected(axes);
        const double score=10.*overlap.width()*overlap.height()+2.*axesOverlap.width()*axesOverlap.height()+
            (position.center()-anchor).manhattanLength();
        if(score<lowest){lowest=score;best=at;}
    }
    if(panel->pos()!=best)panel->move(best);
    if(show&&panel->isHidden()){panel->show();panel->raise();}
}

bool HullView::showsTransformHandles() const {
    const auto &s=*state_;
    return s.snapshot && s.display && s.controlNetVisible &&
        (!s.transformPoints().isEmpty()||!s.equipmentIds.isEmpty()) &&
        !s.flowPlacement && s.backgroundMode==BackgroundMode::None;
}
bool HullView::canTransform() const {
    return showsTransformHandles()&&state_->editingEnabled&&!state_->handlePublicationPending&&state_->pendingPointPositions.isEmpty();
}

void HullView::setTransformTool(HullTransform tool){
    if(state_->transformTool==tool)return;
    state_->deferredHandle.reset();
    if(state_->nudge.preview)commitNudge();
    if(state_->precise)cancelGesture();
    state_->transformEditor.lastDrag.reset();
    state_->transformTool=tool;
    state_->hoverAxis=0;
    refreshTransformEditor();
    update();
}

bool HullView::beginTransform(int axis,QPointF origin,bool handle,HullTransform tool) {
    if(!canTransform())return false;
    auto &s=*state_;fs::Vec3 center;
    if(!s.allowsStationAxis(tool,axis)||!s.transformPivot(tool,center,true))return false;
    cancelGesture();s.pivot=center;
    hideNudgeEditor();
    s.dragTool=tool;
    s.precise=true;s.axis=axis;s.fromHandle=handle;s.press=s.last=origin;s.radius=std::max(s.display->mesh.extent*.15,1e-6);
    s.gesture=State::Gesture::Move;s.dragBodySign=s.equipmentIds.isEmpty()&&s.splitBody()&&s.pivot.x<=fs::presentation::splitLocation(*s.snapshot)?-1:1;
    finishPresentation();rebuildInfluence();setCursor(Qt::CrossCursor);refreshTransformEditor();update();return true;
}

void HullView::applyTransformEditorWidth(int width){
    auto& editor=state_->transformEditor;
    if(editor.fieldWidth==width)return;
    editor.fieldWidth=width;
    const auto previous=editor.panel->geometry();
    for(auto* field:editor.fields)field->setFixedWidth(width);
    editor.panel->adjustSize();
    if(editor.panel->isHidden())return;

    // Keep the edge next to the handles in place while the panel expands.
    int x=editor.expandLeft?previous.right()-editor.panel->width()+1:previous.left();
    x=std::clamp(x,6,std::max(6,this->width()-editor.panel->width()-6));
    editor.panel->move(x,previous.top());
}

void HullView::updateTransformEditorWidth(){
    auto& s=*state_;
    auto& editor=s.transformEditor;
    int required=48;
    for(auto* field:editor.fields){
        if(field->isHidden())continue;
        const auto* input=static_cast<TransformValueField*>(field)->input();
        QStyleOptionSpinBox option;
        option.initFrom(field);
        option.frame=field->hasFrame();
        option.buttonSymbols=field->buttonSymbols();
        option.rect=QRect(0,0,1000,field->height());
        const auto content=field->style()->subControlRect(QStyle::CC_SpinBox,&option,QStyle::SC_SpinBoxEditField,field);
        const auto margins=input->textMargins();
        const QFontMetrics metrics(input->font());
        const int textWidth=metrics.horizontalAdvance(input->text());
        required=std::max(required,textWidth+1000-content.width()+margins.left()+margins.right()+18);
    }
    const auto* grid=static_cast<QGridLayout*>(editor.panel->layout());
    const auto margins=grid->contentsMargins();
    const int surroundings=12+margins.left()+margins.right()+2*grid->horizontalSpacing()+
        editor.axes.front()->sizeHint().width()+editor.units.front()->minimumWidth();
    const int limit=std::max(48,width()-surroundings);
    const int target=std::min(required,limit);
    auto* motion=editor.widthMotion;
    if(!editor.panel->isVisible()||editor.fieldWidth>limit||!s.animations||!hullMotionEnabled()){
        motion->stop();
        editor.targetWidth=target;
        applyTransformEditorWidth(target);
    }else if(target!=editor.targetWidth){
        motion->stop();
        editor.targetWidth=target;
        {
            const QSignalBlocker configure(motion);
            motion->setStartValue(editor.fieldWidth);
            motion->setEndValue(target);
            motion->setCurrentTime(0);
        }
        motion->start();
    }
}

void HullView::refreshTransformEditor(){
    auto& s=*state_;auto& editor=s.transformEditor;
    const bool focused=hasFocus()||s.transformEditorContains(QApplication::focusWidget());
    const bool directMove=!s.precise&&s.gesture==State::Gesture::Move&&s.moved&&!s.nudge.preview;
    const bool active=s.precise||directMove;
    const auto tool=active?s.dragTool:editor.lastDrag?editor.lastDrag->tool:s.transformTool;
    const bool singlePointMove=s.equipmentIds.isEmpty()&&tool==HullTransform::Move&&s.entities.isEmpty()&&s.selection.size()==1;
    fs::Vec3 center;
    if(!s.studio||singlePointMove||(!active&&!focused)||!showsTransformHandles()||
       (!active&&(s.nudge.preview||!s.transformPivot(tool,center)))){
        if(editor.panel){editor.widthMotion->stop();editor.panel->hide();}
        return;
    }
    if(!editor.panel){
        auto* panel=new QFrame(this);
        panel->setObjectName("TransformValueEditor");
        panel->setProperty("studio_overlay",true);
        setStudioStyle(panel,
            "QFrame#TransformValueEditor{background:#f8fbf8;border:1px solid #adc7bc;border-radius:5px;}");
        auto* grid=new QGridLayout(panel);
        grid->setContentsMargins(5,3,5,3);
        grid->setHorizontalSpacing(5);
        grid->setVerticalSpacing(3);
        editor.panel=panel;
        for(int i=0;i<3;++i){
            const QString label(QChar('X'+i));
            auto* field=new TransformValueField(panel);
            editor.fields[i]=field;
            field->setProperty("studio_numeric_fixed_width",true);
            field->setObjectName(QStringLiteral("TransformDelta")+label);
            field->setAccessibleName(label);
            field->setDecimals(8);
            field->setGroupSeparatorShown(false);
            field->setAlignment(Qt::AlignRight);
            field->setButtonSymbols(QAbstractSpinBox::NoButtons);
            field->setKeyboardTracking(false);
            field->cancel=[this]{setFocus(Qt::OtherFocusReason);refreshTransformEditor();};
            auto* axis=new QLabel(label,panel);
            editor.axes[i]=axis;
            axis->setBuddy(field);
            auto* unit=new QLabel(panel);
            unit->setObjectName(QStringLiteral("TransformUnit")+label);
            const QFontMetrics unitMetrics(unit->font());
            unit->setMinimumWidth(std::max({unitMetrics.horizontalAdvance(QStringLiteral("mm")),
                unitMetrics.horizontalAdvance(QStringLiteral("ft")),unitMetrics.horizontalAdvance(QStringLiteral("%")),
                unitMetrics.horizontalAdvance(QStringLiteral("°"))}));
            editor.units[i]=unit;
            grid->addWidget(axis,i,0);
            grid->addWidget(field,i,1);
            grid->addWidget(unit,i,2);
            connect(field->input(),&QLineEdit::textEdited,this,[this]{updateTransformEditorWidth();});
            connect(field,&QDoubleSpinBox::valueChanged,this,[this]{updateTransformEditorWidth();});
            connect(field,&QDoubleSpinBox::editingFinished,this,[this,field,i]{
                if(!field->takeEdit()||field->isReadOnly()||!state_->snapshot)return;
                const double value=field->value();
                auto& editor=state_->transformEditor;
                const auto mode=editor.lastDrag?editor.lastDrag->tool:state_->transformTool;
                const QSignalBlocker block(field);
                if(value==0.||!beginTransform(i+1,{},false,mode)){
                    field->setValue(editor.lastDrag?editor.lastDrag->deltas[i]*
                        transformDisplayFactor(mode,state_->snapshot->units=="imperial",state_->deviceDetail):0.);
                    updateTransformEditorWidth();
                    return;
                }
                editor.lastDrag.reset();
                std::array<double,3> deltas{};
                deltas[i]=value/transformDisplayFactor(mode,state_->snapshot->units=="imperial",state_->deviceDetail);
                applyTransformDeltas(deltas);
                finishTransform();
                field->setValue(0.);
                updateTransformEditorWidth();
            });
        }
        editor.widthMotion=new QVariantAnimation(panel);
        editor.widthMotion->setDuration(160);
        editor.widthMotion->setEasingCurve(QEasingCurve::OutCubic);
        connect(editor.widthMotion,&QVariantAnimation::valueChanged,panel,[this](const QVariant& value){
            applyTransformEditorWidth(value.toInt());
        });
        panel->installEventFilter(this);
        for(auto* child:panel->findChildren<QWidget*>())child->installEventFilter(this);
        connect(qApp,&QApplication::focusChanged,panel,[this](QWidget* old,QWidget* now){
            if(state_->transformEditorContains(old)&&!state_->transformEditorContains(now)&&now!=this){
                if(state_->precise)cancelGesture();
                refreshTransformEditor();
            }
        });
    }
    const bool imperial=s.snapshot->units=="imperial";
    const auto unit=isRotationTransform(tool)?QStringLiteral("°"):tool==HullTransform::Scale?QStringLiteral("%"):
        s.deviceDetail?modelingLengthUnit(s.snapshot->units).symbol:imperial?QStringLiteral("ft"):QStringLiteral("mm");
    const bool unitChanged=editor.units[0]->text()!=unit;
    const double minimum=tool==HullTransform::Scale?-99.9999:isRotationTransform(tool)?-360000.:-1e12;
    const double maximum=tool==HullTransform::Scale?99999900.:isRotationTransform(tool)?360000.:1e12;
    const double factor=transformDisplayFactor(tool,imperial,s.deviceDetail);
    const auto deltas=active?s.transformDeltas():editor.lastDrag?editor.lastDrag->deltas:std::array<double,3>{};
    for(int i=0;i<3;++i){
        auto* field=editor.fields[i];
        const QSignalBlocker block(field);
        const bool available=s.allowsStationAxis(tool,i+1);
        if(s.stationX){
            editor.axes[i]->setVisible(available);
            editor.units[i]->setVisible(available);
            field->setVisible(available);
        }
        const bool readOnly=active||!available;
        if(field->isReadOnly()!=readOnly)field->setReadOnly(readOnly);
        if(unitChanged)editor.units[i]->setText(unit);
        if(field->minimum()!=minimum||field->maximum()!=maximum)field->setRange(minimum,maximum);
        // Preserve the text and caret while a value is being typed in the field.
        const double value=deltas[i]*factor;
        if((active||!field->hasFocus())&&std::abs(field->value()-value)>1e-8)field->setValue(value);
    }
    editor.panel->setEnabled(s.editingEnabled&&s.pendingPointPositions.isEmpty());
    updateTransformEditorWidth();
    const auto pointPopup=pointNudgeObstruction?pointNudgeObstruction():QRect{};
    const bool covered=editor.panel->geometry().intersects(pointPopup);
    if(!active||editor.panel->isHidden()||unitChanged||covered){
        if(active)center=s.movedPosition(s.pivot);
        editor.panel->adjustSize();
        const auto anchor=project(s.handlePosition(center)).toPoint();
        const auto size=editor.panel->size();
        auto available=rect().adjusted(6,6,-6,-6);
        const auto corner=s.legendBounds.united(s.cornerControls());
        // Keep the full bottom row clear for the legend and mode button.
        if(!corner.isEmpty()&&corner.center().y()>height()/2&&corner.top()-available.top()>=size.height()+4)
            available.setBottom(std::min(available.bottom(),corner.top()-4));
        const QRect axes(anchor-QPoint(83,83),QSize(167,167));
        const QPoint choices[]{anchor+QPoint(87,-size.height()/2),anchor+QPoint(-87-size.width(),-size.height()/2),
                               anchor+QPoint(-size.width()/2,87),anchor+QPoint(-size.width()/2,-87-size.height()),
                               available.topLeft(),available.topRight()-QPoint(size.width()-1,0),
                               available.bottomLeft()-QPoint(0,size.height()-1),available.bottomRight()-QPoint(size.width()-1,size.height()-1)};
        QPoint best;
        auto cost=std::pair{std::numeric_limits<int>::max(),std::numeric_limits<int>::max()};
        for(auto position:choices){
            position.setX(std::clamp(position.x(),available.left(),std::max(available.left(),available.right()-size.width()+1)));
            position.setY(std::clamp(position.y(),available.top(),std::max(available.top(),available.bottom()-size.height()+1)));
            const QRect bounds(position,size);
            const auto area=[&](const QRect& blocked){const auto overlap=bounds.intersected(blocked);return overlap.width()*overlap.height();};
            const auto score=std::pair{area(pointPopup),4*area(axes)+8*(area(s.legendBounds)+area(s.cornerControls()))+
                (bounds.center()-anchor).manhattanLength()};
            if(score<cost){cost=score;best=position;}
        }
        editor.expandLeft=best.x()+size.width()<=anchor.x();
        if(editor.panel->pos()!=best)editor.panel->move(best);
    }
    if(editor.panel->isHidden()){editor.panel->show();editor.panel->raise();}
}

void HullView::rebuildInfluence(){
    auto &s=*state_;s.weights.clear();s.dragStarts.clear();
    if(!s.equipmentIds.isEmpty())return;
    auto ids=s.transformPoints().values();
    ids.removeIf([&](auto id){
        const auto i=s.display->pointIndices.constFind(id);
        return i==s.display->pointIndices.cend()||s.display->points[*i].locked||!s.display->points[*i].batchMovable;
    });
    std::sort(ids.begin(),ids.end());
    for(auto id:ids){s.weights[id]=1;s.dragStarts.append({id,s.display->points[s.display->pointIndices[id]].position});}
    if(!s.soft)return;
    // Graph distance on visible control edges, not straight-line distance through the hull.
    using Id=fs::EntityId;using Entry=std::pair<double,Id>;
    struct Link{double length;Id other;bool crease;};
    QHash<Id,QVector<Link>> links;QSet<Id> chines;
    for(const auto &e:s.display->edges){auto d=subtract(s.display->points[e.ia].position,s.display->points[e.ib].position);
        double length=std::hypot(d.x,d.y,d.z);links[e.a].append({length,e.b,e.crease});links[e.b].append({length,e.a,e.crease});
        if(e.crease){chines.insert(e.a);chines.insert(e.b);}}
    std::priority_queue<Entry,std::vector<Entry>,std::greater<Entry>> queue;QHash<Id,double> distance;
    for(auto id:ids){distance[id]=0;queue.emplace(0,id);}
    while(!queue.empty()){auto [d,id]=queue.top();queue.pop();if(d!=distance[id])continue;
        for(const auto &[length,other,crease]:std::as_const(links[id])){double next=d+length;
            if(next>=s.radius || next>=distance.value(other,std::numeric_limits<double>::infinity()))continue;
            const auto &p=s.display->points[s.display->pointIndices[other]];
            if(p.locked||!p.batchMovable||p.vertexType==3||(chines.contains(other)&&!crease)||std::abs(p.position.y)<1e-8)continue;
            distance[other]=next;queue.emplace(next,other);
        }
    }
    auto affected=distance.keys();std::sort(affected.begin(),affected.end());
    for(auto id:affected)if(!s.transformPoints().contains(id)){double t=1-distance[id]/s.radius;
        s.weights[id]=t*t*(3-2*t);s.dragStarts.append({id,s.display->points[s.display->pointIndices[id]].position});}
}

namespace {
// Unsuffixed metric input is in mm, unsuffixed imperial input is in feet.
bool transformDistance(QString text,bool imperial,bool object,double &amount){
    double metres=imperial?.3048:object?modelingLengthUnit("metric").model(1.):.001;
    for(const auto &[suffix,factor]:std::initializer_list<std::pair<QString,double>>{{"mm",.001},{"cm",.01},{"ft",.3048},{"in",.0254},{"m",1.}}){
        if(text.endsWith(suffix)){text.chop(suffix.size());metres=factor;break;}}
    bool ok=false;amount=text.toDouble(&ok)*metres/(imperial?.3048:1.);
    return ok&&std::isfinite(amount);
}
}
bool HullView::typedTransformValue(double& amount)const{
    const auto& s=*state_;
    if(s.dragTool==HullTransform::Move)return transformDistance(s.digits,s.snapshot->units=="imperial",s.deviceDetail,amount);
    bool ok=false;
    amount=s.digits.toDouble(&ok);
    if(isRotationTransform(s.dragTool)){
        if(std::abs(amount)>360000.)return false;
        amount*=Pi/180.;
    }else if(amount<.000001||amount>1e6)return false;
    return ok&&std::isfinite(amount);
}
void HullView::previewTransform(QPointF cursor){
    auto &s=*state_;const auto previous=s.last;s.last=cursor;const auto total=cursor-s.press;
    double amount=0.;
    const auto pivot=s.handlePosition(s.pivot);
    if(isRotationTransform(s.dragTool)){
        State::RotationRing ring;
        if(!s.rotationRing(s.axis,s.pivot,ring))return;
        if(QLineF(cursor,ring.center).length()<3.){s.last=previous;return;}
        const double delta=std::remainder(ring.angleAt(cursor)-ring.angleAt(previous),2.*Pi);
        amount=s.axisDeltas[s.axis-1]+delta;
    }else if(s.dragTool==HullTransform::Scale){
        const auto direction=s.axis==4?s.press-s.projectPoint(pivot).pixel:s.axisVector(s.axis,s.pivot);
        const auto length=std::hypot(direction.x(),direction.y());
        if(length<=0.)return;
        const auto pixels=QPointF::dotProduct(total,direction)/length;
        amount=std::exp2(std::clamp(pixels/64.,-10.,10.));
    }else{
        const double inverse=s.projectPoint(pivot).reciprocalW;
        const double pixelScale=s.scale*inverse;
        if(s.axis==4){
            fs::Vec3 right,up,depth;
            s.basis(right,up,depth);
            const double x=total.x()/pixelScale,y=-total.y()/pixelScale;
            const double side=s.projection==HullProjection::Body?s.dragBodySign:1.;
            applyTransformDeltas({x*right.x+y*up.x,side*(x*right.y+y*up.y),x*right.z+y*up.z});
            return;
        }
        const auto direction=s.axisVector(s.axis,s.pivot);
        const double lengthSquared=QPointF::dotProduct(direction,direction);
        if(lengthSquared>pixelScale*pixelScale*.0001){
            amount=QPointF::dotProduct(total,direction)/lengthSquared;
            // Undo perspective foreshortening at the target depth.
            if(s.projection==HullProjection::Perspective){
                fs::Vec3 right,up,depth;
                s.basis(right,up,depth);
                const double dz=s.axis==1?depth.x:s.axis==2?depth.y:depth.z;
                const double denom=1.+amount*dz*inverse/(s.cameraExtent*s.cameraDistanceFactor());
                amount=denom>.001?amount/denom:0.;
            }
        }
    }
    applyTransformValue(amount);
}
void HullView::applyTransformValue(double amount){
    const auto& s=*state_;
    std::array<double,3> deltas{};
    if(s.dragTool==HullTransform::Scale){
        if(s.axis==4)deltas.fill(amount-1.);
        else if(s.axis>=1&&s.axis<=3)deltas[s.axis-1]=amount-1.;
    }else if(s.axis>=1&&s.axis<=3)deltas[s.axis-1]=amount;
    applyTransformDeltas(deltas);
}
void HullView::applyTransformDeltas(const std::array<double,3>& requested){
    auto& s=*state_;
    auto deltas=requested;
    for(int i=0;i<3;++i)if(!s.allowsStationAxis(s.dragTool,i+1))deltas[i]=0.;
    if(s.dragTool==HullTransform::Move){
        s.dragDelta={deltas[0],deltas[1],deltas[2]};
        s.moved=!samePosition(s.dragDelta,{});
    }else{
        s.axisDeltas=deltas;
        s.moved=false;
        for(int i=0;i<3;++i){
            double value=deltas[i];
            if(isRotationTransform(s.dragTool)){
                value=std::remainder(value,2.*Pi);
                s.rotationSin[i]=std::sin(value);
                s.rotationCos[i]=std::cos(value);
            }
            s.moved|=std::abs(value)>1e-9;
        }
    }
    publishTransformPreview();
}
void HullView::linkPlacementViews(const std::array<HullView*,4>& views){
    state_->placementPeers.clear();
    for(auto* view:views)if(view&&view!=this)state_->placementPeers.append(view);
}
void HullView::sharePlacementPreview(const QJsonObject& placement,fs::ga::InteriorPtr panels){
    auto present=[&](HullView* view){
        auto& s=*view->state_;
        s.equipmentPreview=placement;s.placementPanels=panels;
        if(view->property("watchPlacement").toBool()){
            view->setProperty("placementPreview",placement);
            view->setProperty("previewPlateCount",panels?int(panels->panels.size()):0);
        }
        s.viewFrame={};view->update();
    };
    present(this);
    for(const auto& peer:state_->placementPeers)
        if(peer&&peer->state_->committedSnapshot==state_->committedSnapshot)present(peer);
}
void HullView::publishTransformPreview(){
    if(!state_->equipmentIds.isEmpty()){
        const auto next=state_->moved?state_->transformedEquipment():QJsonObject{};
        try{
            sharePlacementPreview(next,state_->clippedPlacement(next));
        }catch(const std::invalid_argument&){
            // A plane beyond the hull has no section. Retain the last valid cut.
            return;
        }
        refreshTransformEditor();return;
    }
    if(onTransformPreview)onTransformPreview(transformMoves());
    if(onPointMovePreviewChanged)onPointMovePreviewChanged();
    refreshTransformEditor();
    update();
}
QVector<fs::PointMove> HullView::transformMoves()const{
    QVector<fs::PointMove> out;if(!state_->moved)return out;out.reserve(state_->dragStarts.size());
    for(const auto &p:state_->dragStarts){auto next=state_->movedPosition(p.position,p.id);if(!samePosition(next,p.position))out.append({p.id,next});}return out;
}
void HullView::finishTransform(){
    if(!state_->digits.isEmpty()){double amount;if(!typedTransformValue(amount))return;}
    if(!state_->equipmentIds.isEmpty()){
        const auto base=state_->snapshot;
        const auto next=state_->equipmentPreview;
        if(state_->moved&&state_->fromHandle)state_->rememberTransformDrag();
        cancelGesture();
        if(base&&!next.isEmpty()&&next!=base->arrangement&&onMoveEquipment)onMoveEquipment(*base,next);
        refreshTransformEditor();return;
    }
    auto moves=transformMoves();
    // A confirmed preview stays on screen while the normal revision is rebuilt.
    if(!moves.isEmpty()&&onPointsMoved){
        if(state_->fromHandle)state_->rememberTransformDrag();
        else state_->transformEditor.lastDrag.reset();
        state_->precise=false;cancelGesture(true);onPointsMoved(std::move(moves));
    }
    else cancelGesture();
    refreshTransformEditor();
}
void HullView::drawTransform(QPainter &p)const{
    auto &s=*state_;if(!s.precise && (!showsTransformHandles() ||
        (s.gesture!=State::Gesture::None&&s.gesture!=State::Gesture::Move)))return;
    fs::Vec3 base;if(s.precise)base=s.movedPosition(s.pivot);else if(!s.handleCenter(base))return;
    const auto tool=s.precise?s.dragTool:s.transformTool;
    p.save();p.setRenderHint(QPainter::Antialiasing);
    for(const auto &pt:s.dragStarts)if(!s.transformPoints().contains(pt.id)){
        auto at=project(s.handlePosition(s.movedPosition(pt.position,pt.id)));p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(23,141,149),1.5));p.drawEllipse(at,4.,4.);}
    const QColor colors[]={QColor("#ac3244"),QColor("#16734b"),QColor("#285fa9")};
    const QColor highlights[]={QColor("#ed384e"),QColor("#12a75d"),QColor("#297df5")};
    const int active=s.axis?s.axis:s.hoverAxis;
    p.save();auto font=p.font();font.setBold(true);font.setPixelSize(12);p.setFont(font);
    const bool midship=tool==HullTransform::RotateMidship;
    const auto pivotPixel=project(s.handlePosition(base));
    const QColor pivotInk("#835b25");
    if(midship){
        fs::Vec3 selectedCenter;
        if(s.transformCenter(selectedCenter)){
            const QLineF radius(pivotPixel,project(s.handlePosition(selectedCenter)));
            if(radius.length()>12.){
                p.setPen(QPen(Qt::white,3.,Qt::DashLine));p.drawLine(radius);
                p.setPen(QPen(pivotInk,1.5,Qt::DashLine));p.drawLine(radius);
            }
        }
    }
    std::array<std::optional<QPointF>,3> labels;
    auto axisPaint=[&](int a){
        const bool hot=a==active;const QColor ink=hot?highlights[a-1]:colors[a-1];
        const double shaft=hot?5.:3.;
        if(isRotationTransform(tool)){
            State::RotationRing ring;if(!s.rotationRing(a,base,ring))return;
            labels[a-1]=ring.label(a);
            for(const auto& path:ring.paths(midship)){
                p.setPen(QPen(Qt::white,shaft+2.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPolyline(path);
                p.setPen(QPen(ink,shaft,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPolyline(path);
            }
        }else{
            const bool scale=tool==HullTransform::Scale;
            State::Handle h;if(!s.axisHandle(a,base,h,21.))return;
            labels[a-1]=h.label;
            const auto end=scale?h.tip:h.neck;
            p.setPen(QPen(Qt::white,shaft+2.8,Qt::SolidLine,Qt::RoundCap));p.drawLine(h.start,end);
            p.setPen(QPen(ink,shaft,Qt::SolidLine,Qt::RoundCap));p.drawLine(h.start,end);
            p.setBrush(ink);p.setPen(QPen(Qt::white,1.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            if(scale){
                const double side=hot?14.:11.;
                p.drawRoundedRect(QRectF(h.tip-QPointF(side/2.,side/2.),QSizeF(side,side)),1.,1.);
            }else{
                const double head=hot?7.:5.;
                p.drawPolygon(QPolygonF{h.tip,h.neck+h.side*head,h.neck-h.side*head});
            }
        }
    };
    for(int a=1;a<=3;++a)if(a!=active)axisPaint(a);
    if(active>0&&active<=3)axisPaint(active);
    if(midship){
        const QLineF cross[]{QLineF(pivotPixel-QPointF(10,0),pivotPixel+QPointF(10,0)),
                            QLineF(pivotPixel-QPointF(0,10),pivotPixel+QPointF(0,10))};
        p.setBrush(Qt::white);
        p.setPen(QPen(Qt::white,4.,Qt::SolidLine,Qt::RoundCap));p.drawLines(cross,2);
        p.setPen(QPen(pivotInk,1.7,Qt::SolidLine,Qt::RoundCap));p.drawLines(cross,2);
        p.drawEllipse(pivotPixel,4.,4.);
    }else if(!isRotationTransform(tool)){
        const auto center=project(s.handlePosition(base));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white,active==4?7.:5.));p.drawEllipse(center,14.,14.);
        p.setPen(QPen(active==4?QColor("#173f54"):QColor("#4c626a"),active==4?3.5:2.));
        p.drawEllipse(center,14.,14.);
    }
    const auto badgePaint=[&](int a){
        const auto& label=labels[a-1];if(!label)return;
        const bool hot=a==active;const auto ink=hot?highlights[a-1]:colors[a-1];
        const double r=hot?10.:8.5;const QRectF badge(*label-QPointF(r,r),QSizeF(2*r,2*r));
        p.setBrush(hot?Qt::white:ink);p.setPen(QPen(hot?ink:QColor(Qt::white),hot?2.5:1.4));p.drawEllipse(badge);
        p.setPen(hot?colors[a-1]:QColor(Qt::white));p.drawText(badge,Qt::AlignCenter,QString(QChar('X'+a-1)));
    };
    for(int a=1;a<=3;++a)if(a!=active)badgePaint(a);
    if(active>0&&active<=3)badgePaint(active);
    p.restore();
    if(s.deviceDetail||!s.precise||(s.transformEditor.panel&&!s.transformEditor.panel->isHidden()&&s.dragTool!=HullTransform::Move)){
        p.restore();return;
    }
    const bool imperial=s.snapshot->units=="imperial";const QString unit=imperial?"ft":"mm";
    const double component=s.axis>=1&&s.axis<=3?s.transformDeltas()[s.axis-1]:0.;
    const QString axis=s.axis>0&&s.axis<=3?QString(QChar('X'+s.axis-1)):QString{};
    QString hint;
    if(isRotationTransform(tool))hint=axis+QString("  %1°  ·  Esc").arg(component*180./Pi,0,'f',1);
    else if(tool==HullTransform::Scale)hint=axis+QString("  ×%1  ·  Esc").arg(1.+(s.axis==4?s.axisDeltas[0]:component),0,'g',4);
    else{
        const bool readout=s.transformEditor.panel&&!s.transformEditor.panel->isHidden()&&s.digits.isEmpty();
        if(!readout){
            hint=s.axis>=1&&s.axis<=3?QString("%1: %2 %3").arg(axis).arg(s.digits.isEmpty()?QString::number(component*(imperial?1:1000),'g',6):s.digits,(!s.digits.isEmpty()&&s.digits.back().isLetter())?QString{}:unit):QString(uiText("移动：选择 X / Y / Z 轴"));
            hint+="   ·   ";
        }
        hint+=QString(uiText("O 邻点随动"));if(s.soft)hint+=QString("  %1 %2  ↕").arg(s.radius*(imperial?1:1000),0,'g',4).arg(unit);
        hint+="   ·   ↵ / Esc";
    }
    const auto area=rect().adjusted(6,6,-6,-6);
    auto box=p.fontMetrics().boundingRect(area.adjusted(3,2,-3,-2),Qt::AlignLeft|Qt::TextWordWrap,hint).adjusted(-3,-2,3,2);
    box.moveBottomLeft(area.bottomLeft());
    constexpr int gap=4;
    const auto corner=s.legendBounds.united(s.cornerControls()).adjusted(-gap,-gap,gap,gap);
    if(box.intersects(corner)){
        const auto above=area.intersected(QRect(area.topLeft(),QPoint(area.right(),corner.top()-1)));
        const auto below=area.intersected(QRect(QPoint(area.left(),corner.bottom()+1),area.bottomRight()));
        const auto freeArea=above.height()>=box.height()||above.height()>=below.height()?above:below;
        box.moveBottomLeft(freeArea.bottomLeft());
        p.setClipRect(freeArea,Qt::IntersectClip);
    }
    p.fillRect(box,QColor(250,252,252,235));p.setPen(QColor(32,50,60));p.drawText(box.adjusted(3,2,-3,-2),Qt::AlignLeft|Qt::TextWordWrap,hint);p.restore();
}
