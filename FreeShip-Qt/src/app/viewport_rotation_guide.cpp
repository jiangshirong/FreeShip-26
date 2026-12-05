// SPDX-License-Identifier: GPL-2.0-or-later
#include "main_window.h"
#include "app/studio_theme.h"
#include "rotation_spotlight.h"
#include "shortcuts_dialog.h"
#include "studio_motion.h"
#include "ui_language.h"

#include <QApplication>
#include <QDialog>
#include <QEventLoop>
#include <QGraphicsOpacityEffect>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QShowEvent>
#include <QVariantAnimation>
#include <algorithm>

namespace {
constexpr auto resultKey = "tutorial/perspective_rotation";

class RotationGuide final : public QWidget {
public:
    RotationGuide(QWidget* owner, QWidget* target, RotationSpotlightTarget kind, std::function<void()> skip)
        : QWidget(owner), target_(target), skip_(std::move(skip)) {
        const bool plate = kind == RotationSpotlightTarget::Plate;
        setObjectName(plate ? "PlateRotationVeil" : "ViewportRotationVeil");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setProperty("studio_overlay", true);
        card_ = new QFrame(owner);
        card_->setObjectName(plate ? "PlateRotationGuide" : "ViewportRotationGuide");
        card_->setProperty("studio_overlay", true);
        setStudioStyle(card_,QString("QFrame#%1{background:#f8fbf9;"
                                     "border:1px solid #8fb4a6;border-radius:8px;}").arg(card_->objectName()));
        auto* layout = new QVBoxLayout(card_);
        layout->setContentsMargins(14, 10, 14, 10);
        layout->setSpacing(5);
        auto* caption = new QLabel(card_);
        caption->setWordWrap(true);
        bindUiText(caption,"text",plate ? "按住 Ctrl，用鼠标左键拖动板片即可旋转" : "按住鼠标中键拖曳即可旋转视角");
        layout->addWidget(caption);
        auto* footer = new QHBoxLayout;
        if (plate) footer->addWidget(new StudioKeycap("Ctrl",card_));
        preview_ = new ShortcutGesturePreview(plate ? ShortcutGesture::Rotate : ShortcutGesture::Orbit,
                                               uiText(plate ? "Ctrl + 左键拖动" : "鼠标中键拖动"));
        footer->addWidget(preview_);
        footer->addStretch();
        auto* skipButton = new QPushButton(card_);
        skipButton->setObjectName(plate ? "SkipPlateRotationGuide" : "SkipRotationGuide");
        bindUiText(skipButton,"text","跳过");
        footer->addWidget(skipButton);
        layout->addLayout(footer);
        connect(skipButton,&QPushButton::clicked,this,[this]{ skip_(); });
        bindUiRefresh(card_,[this]{ scheduleLayout(); });
        frameClock_.start();
        preview_->setElapsed(560);
        frames_.setInterval(32);
        connect(&frames_,&QTimer::timeout,this,[this]{
            if (card_->isVisible()) preview_->setElapsed(frameClock_.elapsed());
        });
        fade_.setDuration(studio_motion::TabMs);
        fade_.setEasingCurve(QEasingCurve::OutCubic);
        connect(&fade_,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){
            opacity_ = value.toReal();
            cardOpacity_->setOpacity(opacity_);
            update();
        });
        connect(&fade_,&QVariantAnimation::finished,this,[this]{ hide();card_->hide();deleteLater(); });
        qApp->installEventFilter(this);
        syncLayout();
    }

    ~RotationGuide() override {
        qApp->removeEventFilter(this);
        delete card_.data();
    }

    bool running() const { return !ending_ && isVisible(); }

    void finish() {
        if (ending_) return;
        ending_ = true;
        frames_.stop();
        card_->setAttribute(Qt::WA_TransparentForMouseEvents);
        if (!isVisible() || !studio_motion::enabled()) {
            hide();card_->hide();deleteLater();return;
        }
        cardOpacity_ = new QGraphicsOpacityEffect(card_);
        cardOpacity_->setOpacity(1.);
        card_->setGraphicsEffect(cardOpacity_);
        fade_.setStartValue(1.);
        fade_.setEndValue(0.);
        fade_.start();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched==target_ || watched==parentWidget()) {
            switch(event->type()) {
            case QEvent::Move: case QEvent::Resize: case QEvent::Show: case QEvent::Hide:
                scheduleLayout();break;
            default:break;
            }
        }
        if (running() && !QApplication::activePopupWidget() &&
            (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)) {
            auto* widget = qobject_cast<QWidget*>(watched);
            auto* key = static_cast<QKeyEvent*>(event);
            if (widget && widget->window()==window() &&
                (widget==parentWidget()||parentWidget()->isAncestorOf(widget)) &&
                key->key()==Qt::Key_Escape && key->modifiers()==Qt::NoModifier) {
                key->accept();
                if (event->type()==QEvent::KeyPress) skip_();
                return true;
            }
        }
        return false;
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        QPainterPath shade;
        shade.setFillRule(Qt::OddEvenFill);
        shade.addRect(rect());
        shade.addRect(spotlight_);
        painter.fillPath(shade,QColor(19,37,35,qRound(145*opacity_)));
    }

private:
    void scheduleLayout() {
        if (layoutQueued_ || ending_) return;
        layoutQueued_=true;
        QTimer::singleShot(0,this,[this]{ layoutQueued_=false;if(!ending_)syncLayout(); });
    }

    void syncLayout() {
        auto* owner=parentWidget();
        if (!target_ || !owner->isVisible() || !target_->isVisibleTo(owner)) {
            frames_.stop();hide();card_->hide();return;
        }
        setGeometry(owner->rect());
        spotlight_=QRect(target_->mapTo(owner,QPoint{}),target_->size()).intersected(rect());
        const int margin=10;
        const int cardWidth=std::max(1,std::min(330,std::max(210,spotlight_.width()-2*margin)));
        const int width=std::min(cardWidth,std::max(1,owner->width()-2*margin));
        const int height=card_->layout()->heightForWidth(width);
        const QSize size(width,height>0?height:card_->sizeHint().height());
        const int x=std::clamp(spotlight_.right()-size.width()-margin+1,margin,
                               std::max(margin,owner->width()-size.width()-margin));
        int y=spotlight_.top()+margin;
        if (size.height()+2*margin>spotlight_.height() && spotlight_.top()>size.height()+margin)
            y=spotlight_.top()-size.height()-margin;
        card_->setGeometry(QRect(QPoint(x,y),size));
        show();raise();card_->show();card_->raise();update();
        if (studio_motion::enabled()&&!frames_.isActive()) frames_.start();
    }

    QPointer<QWidget> target_;
    QPointer<QFrame> card_;
    ShortcutGesturePreview* preview_=nullptr;
    QGraphicsOpacityEffect* cardOpacity_=nullptr;
    std::function<void()> skip_;
    QTimer frames_;
    QElapsedTimer frameClock_;
    QVariantAnimation fade_;
    QRect spotlight_;
    qreal opacity_=1.;
    bool ending_=false,layoutQueued_=false;
};
}

QWidget* showRotationSpotlight(QWidget* owner, QWidget* target, RotationSpotlightTarget kind,
                               std::function<void()> skip) {
    return new RotationGuide(owner, target, kind, std::move(skip));
}

bool rotationSpotlightActive(const QWidget* guide) {
    return guide && static_cast<const RotationGuide*>(guide)->running();
}

void finishRotationSpotlight(QWidget* guide) {
    static_cast<RotationGuide*>(guide)->finish();
}

QString MainWindow::rotationGuideResult() const {
    if(!preferencesStore_)return {};
    return QSettings(preferencesStore_->filename()+".views.ini",QSettings::IniFormat).value(resultKey).toString();
}

void MainWindow::requestRotationGuide(bool replay) {
    if(!preferencesStore_||!session_.ready()||(!replay&&!rotationGuideResult().isEmpty()))return;
    if(replay){
        tabs_->setCurrentIndex(0);
        if(!viewActions_[3]->isChecked())viewActions_[3]->trigger();
    }
    rotationGuidePending_=true;
    rotationGuideReplay_=replay;
    QTimer::singleShot(0,this,&MainWindow::tryShowRotationGuide);
}

void MainWindow::tryShowRotationGuide() {
    if(!rotationGuidePending_||!isVisible()||!session_.ready()||!views_[3]->isVisibleTo(this))return;
    if(!rotationGuideReplay_&&!rotationGuideResult().isEmpty()){rotationGuidePending_=false;return;}
    if (std::any_of(views_.begin(),views_.end(),[this](const HullView* view){
            return view->isVisibleTo(this)&&view->presentationActive();
        }) ||
        QApplication::activeModalWidget() || window()->property("studio_window_motion_active").toBool()) {
        if(!rotationGuideWaiting_){
            rotationGuideWaiting_=true;
            QTimer::singleShot(50,this,[this]{rotationGuideWaiting_=false;tryShowRotationGuide();});
        }
        return;
    }
    rotationGuidePending_=false;
    for(auto* doc:documentWindows()){
        if(doc!=this && doc->rotationGuide_)delete doc->rotationGuide_.data();
    }
    delete rotationGuide_.data();
    rotationGuide_=showRotationSpotlight(this,views_[3],RotationSpotlightTarget::Perspective,[this]{finishRotationGuide(false);});
}

void MainWindow::finishRotationGuide(bool completed) {
    if(!rotationSpotlightActive(rotationGuide_))return;
    if(rotationGuideResult().isEmpty()){
        QSettings settings(preferencesStore_->filename()+".views.ini",QSettings::IniFormat);
        settings.setValue(resultKey,completed?"completed":"skipped");
    }
    finishRotationSpotlight(rotationGuide_);
}

void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if(rotationGuidePending_)QTimer::singleShot(0,this,&MainWindow::tryShowRotationGuide);
}

void MainWindow::auditRotationGuide(const QJsonObject& command) {
    const auto phase=command["phase"].toString();
    const auto active=[this]{
        return rotationSpotlightActive(rotationGuide_);
    };
    const auto waitUntil=[](const auto& ready,int timeout){
        QElapsedTimer timer;timer.start();
        while(!ready()&&timer.elapsed()<timeout){
            QEventLoop frame;
            QTimer::singleShot(16,&frame,&QEventLoop::quit);
            frame.exec(QEventLoop::ExcludeUserInputEvents);
        }
        return ready();
    };
    if(phase=="blank"){
        workflowCase("rotation-guide-waits-for-a-file",!session_.model()&&!active()&&rotationGuideResult().isEmpty());
        return;
    }
    if(phase=="remembered"){
        workflowCase("rotation-guide-remembers-dismissal",session_.ready()&&!active()&&
            !rotationGuidePending_&&rotationGuideResult()==command["result"].toString());
        return;
    }
    if(phase=="replay"){
        if(viewActions_[0]->isChecked())viewActions_[0]->trigger();
        auto* hiddenView=views_[0];
        hiddenView->restartPresentation();
        QAction* tutorial=nullptr;
        for(auto* action:findChildren<QAction*>())if(action->property("operation")=="tutorial"){tutorial=action;break;}
        if(tutorial)tutorial->trigger();
        auto* tutorialDialog=findChild<QDialog*>("TutorialGuide");
        workflowCase("tutorial-has-only-demo-replay",tutorialDialog&&tutorialDialog->isVisible()&&
            !tutorialDialog->findChild<QPushButton*>("TutorialRotationGuide")&&
            tutorialDialog->findChild<QPushButton*>("TutorialMenuReplay"));
        if(tutorialDialog)tutorialDialog->close();
        requestRotationGuide(true);
        workflowCase("rotation-guide-probe-replays",waitUntil(active,2400));
        workflowCase("rotation-guide-replay-with-hidden-view",active()&&
            !hiddenView->isVisibleTo(this)&&hiddenView->presentationActive());
        const auto original=rotationGuideResult();
        auto* skip=findChild<QPushButton*>("SkipRotationGuide");
        if(skip)skip->click();
        workflowCase("rotation-guide-skip-button-keeps-recorded-progress",skip&&
            waitUntil([&]{return !rotationGuide_;},650)&&rotationGuideResult()==original);
        return;
    }

    const bool shown=waitUntil(active,3000);
    workflowCase("rotation-guide-appears-after-the-opening-animation",shown&&
        std::none_of(views_.begin(),views_.end(),[](const HullView* view){return view->presentationActive();}));
    if(!shown)return;
    auto* card=findChild<QWidget*>("ViewportRotationGuide");
    if(!card){workflowCase("rotation-guide-card-present",false);return;}
    auto* view=views_[3];
    const QPoint start(view->width()/4,view->height()*2/3);
    const auto point=view->mapTo(this,start);
    workflowCase("rotation-guide-leaves-perspective-interactive",childAt(point)==view);
    const auto caption=command["caption"].toString();
    const auto labels=card->findChildren<QLabel*>();
    workflowCase("rotation-guide-caption",labels.size()==1&&labels.first()->text()==caption);
    const auto image=workflowOutput_+"/rotation-guide.png";
    grab().save(image);
    workflowArtifacts_["rotation_guide_image"]=image;
    if(phase=="skip"){
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QApplication::sendEvent(view,&escape);
        workflowCase("rotation-guide-escape-skips",waitUntil([&]{return !rotationGuide_;},650)&&rotationGuideResult()=="skipped");
        return;
    }

    const auto sample=view->project({1.3,.8,.65});
    auto gesture=[&](Qt::MouseButton button,QPoint end){
        QMouseEvent press(QEvent::MouseButtonPress,start,view->mapToGlobal(start),button,button,Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove,end,view->mapToGlobal(end),Qt::NoButton,button,Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease,end,view->mapToGlobal(end),button,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(view,&press);
        if(end!=start)QApplication::sendEvent(view,&move);
        QApplication::sendEvent(view,&release);
    };
    gesture(Qt::MiddleButton,start);
    workflowCase("rotation-guide-middle-click-is-not-completion",active()&&rotationGuideResult().isEmpty());
    gesture(Qt::RightButton,start+QPoint(18,8));
    workflowCase("rotation-guide-pan-is-not-completion",active()&&rotationGuideResult().isEmpty());
    const auto before=view->project({1.3,.8,.65});
    const auto model=session_.model();
    gesture(Qt::MiddleButton,start+QPoint(34,17));
    const auto after=view->project({1.3,.8,.65});
    workflowCase("rotation-guide-real-orbit-completes",after!=before&&sample!=after&&
        waitUntil([&]{return !rotationGuide_;},650)&&rotationGuideResult()=="completed");
    workflowCase("rotation-guide-preserves-resulting-camera",view->project({1.3,.8,.65})==after&&session_.model()==model);
}
