// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "studio_ui.h"
#include "studio_theme.h"
#include "ui_language.h"
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QDialog>
#include <QDynamicPropertyChangeEvent>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTabBar>
#include <QToolButton>

namespace layer_color {
inline QColor unpack(quint32 c){return QColor(c&255,(c>>8)&255,(c>>16)&255);}
inline quint32 pack(QColor c){return c.red()|(c.green()<<8)|(c.blue()<<16);}

inline void marker(QPainter& p,QPointF at,QColor fill,bool circle){
    p.setBrush(fill);
    for(int i:{3,2}){
        p.setPen(QPen(i==3?QColor(0,0,0,120):QColor(Qt::white),i));
        if(circle)p.drawEllipse(at,7,7);
        else p.drawRoundedRect(QRectF(at-QPointF(6,10),QSizeF(12,20)),4,4);
    }
}

class Spectrum final:public QWidget {
public:
    bool hueOnly;
    QColor color;
    int hue=0;
    std::function<void(int,int,int,bool)> change;
    explicit Spectrum(bool strip):hueOnly(strip){
        setMinimumSize(260,strip?26:175);
        if(strip)setFixedHeight(26);
        setCursor(Qt::CrossCursor);
    }
    QRectF field()const{return QRectF(rect()).adjusted(9,stripInset(),-9,-stripInset());}
    int stripInset()const{return hueOnly?6:9;}
    void paintEvent(QPaintEvent*) override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const auto r=field();
        QLinearGradient g(r.topLeft(),r.topRight());
        QPainterPath path;path.addRoundedRect(r,6,6);
        if(hueOnly){
            for(int i=0;i<=6;++i)g.setColorAt(i/6.,QColor::fromHsv((60*i)%360,255,255));
            p.fillPath(path,g);
            marker(p,{r.left()+r.width()*hue/359.,r.center().y()},QColor::fromHsv(hue,255,255),false);
        }else{
            g.setColorAt(0,Qt::white);g.setColorAt(1,QColor::fromHsv(hue,255,255));p.fillPath(path,g);
            QLinearGradient shade(r.topLeft(),r.bottomLeft());
            shade.setColorAt(0,Qt::transparent);shade.setColorAt(1,Qt::black);p.fillPath(path,shade);
            marker(p,{r.left()+color.hsvSaturationF()*r.width(),r.bottom()-color.valueF()*r.height()},color,true);
        }
    }
    void drag(QMouseEvent* e,bool done){
        auto r=field();
        double x=qBound(0.,(e->position().x()-r.left())/r.width(),1.);
        double y=qBound(0.,(r.bottom()-e->position().y())/r.height(),1.);
        change(hueOnly?qRound(x*359):hue,hueOnly?color.hsvSaturation():qRound(x*255),
               hueOnly?color.value():qRound(y*255),done);
    }
    void mousePressEvent(QMouseEvent* e)override{if(e->button()==Qt::LeftButton)drag(e,false);}
    void mouseMoveEvent(QMouseEvent* e)override{if(e->buttons()&Qt::LeftButton)drag(e,false);}
    void mouseReleaseEvent(QMouseEvent* e)override{if(e->button()==Qt::LeftButton)drag(e,true);}
};

class Transparency final:public QSlider {
public:
    QColor color;
    Transparency():QSlider(Qt::Horizontal){setRange(0,100);setMinimumSize(96,28);}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        QRectF r(8,height()/2-8,width()-16,16);
        QPainterPath path;path.addRoundedRect(r,6,6);p.save();p.setClipPath(path);
        p.fillRect(r,Qt::white);
        for(int y=0;y<2;++y)for(int x=y*8;x<width();x+=16)
            p.fillRect(8+x,int(r.top())+8*y,8,8,QColor(207,217,215));
        QLinearGradient g(r.topLeft(),r.topRight());
        QColor end=color;end.setAlpha(0);g.setColorAt(0,color);g.setColorAt(1,end);
        p.fillRect(r,g);p.restore();
        marker(p,{8+r.width()*value()/100.,r.center().y()},color,false);
    }
    void moveTo(QMouseEvent* e){setSliderPosition(qBound(0,qRound((e->position().x()-8)*100/(width()-16)),100));}
    void mousePressEvent(QMouseEvent* e)override{if(e->button()==Qt::LeftButton){setSliderDown(true);moveTo(e);}}
    void mouseMoveEvent(QMouseEvent* e)override{if(isSliderDown())moveTo(e);}
    void mouseReleaseEvent(QMouseEvent* e)override{if(isSliderDown()){moveTo(e);setSliderDown(false);}}
};

// A fixed sample keeps the comparison meaningful even for empty or hidden layers.
class Sample final:public QWidget {
public:
    QColor color;
    QString layer;
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const auto& t=studioTheme();
        QPainterPath bg;bg.addRoundedRect(rect(),7,7);p.setClipPath(bg);
        p.fillRect(rect(),studioBlend(t.page,t.chrome,.62));
        p.setPen(studioBlend(t.page,t.secondary,.12));
        for(int x=0;x<width();x+=16)p.drawLine(x,0,x,height());
        for(int y=0;y<height();y+=16)p.drawLine(0,y,width(),y);
        p.setPen(QColor(t.secondary));
        p.drawText(10,19,fontMetrics().elidedText(layer,Qt::ElideRight,width()-20));
        p.translate(width()/2.,height()/2.+5);double k=qMin(width()/327.,height()/137.);
        p.scale(k,k);p.translate(-164,-69);
        p.setBrush(QColor(t.field));
        p.drawPolygon(QPolygonF{{60,77},{92,68},{117,44},{173,44},{200,60},{240,69}});
        p.drawLine(145,44,145,24);p.drawLine(135,31,156,31);p.drawLine(103,43,185,43);
        p.setBrush(QColor(t.secondary));
        p.drawPolygon(QPolygonF{{105,62},{119,48},{138,48},{138,61}});
        p.drawPolygon(QPolygonF{{144,61},{144,48},{171,48},{191,60}});
        p.drawLine(29,59,101,59);p.drawLine(229,54,300,45);
        for(int i=0;i<4;++i){p.drawLine(29+i*22,59,29+i*22,76);p.drawLine(229+i*23,54-i*3,229+i*23,70-i*3);}
        QPainterPath hull;hull.moveTo(24,76);hull.quadTo(173,82,304,58);
        hull.lineTo(278,93);hull.quadTo(266,107,239,107);hull.lineTo(57,107);hull.lineTo(33,96);hull.closeSubpath();
        p.save();p.setClipPath(hull);
        for(int x=42;x<300;x+=18)p.drawLine(x,60,x-6,110);
        p.drawLine(24,88,300,80);p.restore();
        p.setBrush(color);p.drawPath(hull);
        p.save();p.setClipPath(hull);p.fillRect(20,88,285,25,QColor(0,0,0,35));
        p.setPen(QPen(QColor(255,255,255,160),2));p.drawLine(25,81,150,84);p.drawLine(150,84,300,65);p.restore();
        p.setBrush(QColor(t.field));for(int x:{252,265})p.drawEllipse(QPoint(x,75),3,3);
        p.setPen(QPen(QColor(t.accent),1,Qt::DashDotLine));p.drawLine(10,97,317,97);
    }
};

class Editor final:public QDialog {
    Spectrum *area=new Spectrum(false),*strip=new Spectrum(true);
    Sample* sample=new Sample;
    QLineEdit* hex=new QLineEdit;
    QTabBar* tabs=new QTabBar;
    QSpinBox* fields[3];
    QToolButton *undo,*redo,*reset,*manage;
    QLabel* chip=new QLabel;
    QGridLayout* custom=new QGridLayout;
    QStringList saved;
    QList<QRgb> history;
    int index=0,hue=0;
    QColor current=Qt::white;
    bool picking=false,dragging=false;
    static QToolButton* tool(const char* icon,const char* label){
        auto* b=new QToolButton;
        b->setAutoRaise(true);
        if(icon){b->setIcon(studioIcon(icon));b->setIconSize({18,18});}
        else bindUiText(b,"text",label);
        bindUiText(b,"accessibleName",label);b->setMinimumSize(32,32);
        return b;
    }
    QToolButton* swatch(QColor c,bool user){
        auto* b=new QToolButton;b->setAutoRaise(true);b->setFixedSize(34,34);
        b->setAccessibleName(c.name());
        QPixmap pix(64,64);pix.setDevicePixelRatio(2);pix.fill(Qt::transparent);
        QPainter p(&pix);p.setRenderHint(QPainter::Antialiasing);p.setPen(QColor(0,0,0,32));
        p.setBrush(c);p.drawRoundedRect(QRectF(.5,.5,31,31),5,5);
        const bool remove=user&&manage->isChecked();
        if(remove){
            p.setPen(QPen(c.lightness()<135?Qt::white:Qt::black,2));
            p.drawLine(11,11,21,21);p.drawLine(11,21,21,11);
        }
        p.end();b->setIcon(QIcon(pix));b->setIconSize({32,32});
        connect(b,&QToolButton::clicked,this,[this,c,remove]{
            if(remove){saved.removeAll(c.name());save();return;}
            setRgb(c);commit();
        });
        return b;
    }
    void save(){
        QSettings("FreeShip26","LayerColors").setValue("palette",saved);
        rebuild();
    }
    void rebuild(){
        while(auto* item=custom->takeAt(0)){item->widget()->hide();item->widget()->deleteLater();delete item;}
        int n=0;
        for(auto name:saved){custom->addWidget(swatch(QColor(name),true),n/16,n%16);++n;}
        if(!manage->isChecked()&&n<32){
            auto* add=tool(nullptr,"+");bindUiText(add,"accessibleName","添加到自定义颜色");add->setFixedSize(34,34);
            custom->addWidget(add,n/16,n%16);
            connect(add,&QToolButton::clicked,this,[this]{saved.removeAll(current.name());saved.append(current.name());save();});
        }
    }
    void setRgb(QColor c){
        c.setAlpha(current.alpha());current=c;
        if(c.hsvHue()>=0)hue=c.hsvHue();
    }
    void render(){
        for(auto* f:{area,strip}){f->color=current;f->hue=hue;f->update();}
        sample->color=current;sample->update();
        auto solid=current;solid.setAlpha(255);
        slider->color=solid;slider->update();
        setProperty("sample",solid.toRgb());
        setProperty("colorValue",pack(current));
        QPixmap tile(40,34);tile.fill(solid);chip->setPixmap(tile);
        hex->setText(current.name().toUpper());
        const bool hsv=tabs->currentIndex()==1;
        const int values[]={current.red(),current.green(),current.blue(),hue,current.hsvSaturation(),current.value()};
        for(int i=0;i<3;++i){
            QSignalBlocker block(fields[i]);
            fields[i]->setPrefix(QString(hsv?"HSV":"RGB").mid(i,1)+"   ");
            fields[i]->setRange(0,hsv&&!i?359:255);
            fields[i]->setValue(values[i+(hsv?3:0)]);
        }
        QSignalBlocker first(alpha),second(slider);
        int pct=qRound((255-current.alpha())*100./255);
        alpha->setValue(pct);slider->setValue(pct);
        undo->setEnabled(index>0);redo->setEnabled(index+1<history.size());
        reset->setEnabled(!history.empty()&&current.rgba()!=history.front());
    }
    void commit(bool record=true){
        const auto rgba=current.rgba();
        if(record&&!history.empty()&&history[index]==rgba){render();return;}
        if(record){
            history.resize(index+1);history.append(rgba);++index;
        }
        render();
        if(apply)apply(current);
    }
    void stopPick(){
        if(!picking)return;
        picking=false;releaseMouse();releaseKeyboard();
    }
public:
    QSpinBox* alpha=new QSpinBox;
    Transparency* slider=new Transparency;
    std::function<void(QColor)> apply;
    void load(QColor c,QString name){
        sample->layer=name;
        if(dragging||slider->isSliderDown())return;
        if(history.empty()||current.rgba()!=c.rgba()){
            current=c;setRgb(c);history={c.rgba()};index=0;render();
        }
        sample->update();
    }
    explicit Editor(QWidget* owner):QDialog(owner){
        auto* root=new QVBoxLayout(this);root->setContentsMargins(16,10,20,18);root->setSpacing(10);
        auto* bar=new QHBoxLayout;root->addLayout(bar);
        auto* title=new QLabel;bindUiText(title,"text","选择图层颜色");
        auto font=title->font();font.setBold(true);title->setFont(font);
        bar->addSpacing(8);bar->addWidget(title);bar->addStretch();
        bar->addWidget(undo=tool("Undo","撤销"));bar->addWidget(redo=tool("Redo","重做"));
        bar->addWidget(reset=tool(nullptr,"重置"));
        undo->setObjectName("color_undo");redo->setObjectName("color_redo");reset->setObjectName("color_reset");
        undo->setShortcut(QKeySequence::Undo);redo->setShortcut(QKeySequence::Redo);
        connect(undo,&QToolButton::clicked,this,[this]{current=QColor::fromRgba(history[--index]);setRgb(current);commit(false);});
        connect(redo,&QToolButton::clicked,this,[this]{current=QColor::fromRgba(history[++index]);setRgb(current);commit(false);});
        connect(reset,&QToolButton::clicked,this,[this]{current=QColor::fromRgba(history.front());setRgb(current);commit();});
        auto* body=new QHBoxLayout;body->setSpacing(16);root->addLayout(body,1);
        auto* left=new QVBoxLayout;body->addLayout(left,7);
        left->addWidget(area,1);left->addWidget(strip);
        area->change=strip->change=[this](int h,int s,int v,bool done){
            dragging=!done;hue=h;current=QColor::fromHsv(h,s,v,current.alpha());
            if(done)commit();else render();
        };
        auto* basic=new QLabel;bindUiText(basic,"text","基础色");basic->setIndent(9);left->addWidget(basic);
        auto* tiles=new QGridLayout;tiles->setContentsMargins(8,0,8,0);tiles->setSpacing(4);left->addLayout(tiles);
        int hues[]={0,23,45,85,142,172,201,230,270,323};
        const char* neutral[]={"#151f1f","#6c8081","#bcc8c7","#ffffff"};
        for(int i=0;i<20;++i){
            QColor c=i>=16?QColor(neutral[i-16]):QColor::fromHsv(hues[i%10],i<10?191:138,i<10?230:163);
            tiles->addWidget(swatch(c,false),i/10,i%10,Qt::AlignCenter);
        }
        auto* right=new QVBoxLayout;body->addLayout(right,6);right->setContentsMargins(0,9,0,0);right->setSpacing(12);
        sample->setMinimumSize(310,136);right->addWidget(sample,2);
        auto* row=new QHBoxLayout;right->addLayout(row);row->addWidget(chip);
        hex->setObjectName("layer_hex");hex->setAccessibleName("HEX");hex->setMaxLength(7);hex->setFixedWidth(115);
        row->addWidget(hex);auto* copy=tool("Copy","复制");row->addWidget(copy);row->addStretch();
        auto* pick=tool("PickColor","屏幕取色");row->addWidget(pick);
        connect(pick,&QToolButton::clicked,this,[this]{grabMouse(Qt::CrossCursor);grabKeyboard();picking=true;});
        connect(copy,&QToolButton::clicked,this,[this]{QApplication::clipboard()->setText(current.name().toUpper());});
        connect(hex,&QLineEdit::editingFinished,this,[this]{
            auto s=hex->text().trimmed();if(!s.startsWith('#'))s.prepend('#');
            QColor c(s);if(c.isValid()&&s.size()==7&&current.rgb()!=c.rgb()){setRgb(c);commit();}
            else hex->setText(current.name().toUpper());
        });
        tabs->addTab("RGB");tabs->addTab("HSV");tabs->setExpanding(false);tabs->setDocumentMode(true);
        right->addWidget(tabs);
        auto* numbers=new QHBoxLayout;right->addLayout(numbers);
        for(int i=0;i<3;++i){
            auto* field=fields[i]=new QSpinBox;
            field->setProperty("studio_numeric_fixed_width",true);
            field->setKeyboardTracking(false);field->setButtonSymbols(QSpinBox::NoButtons);
            field->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            numbers->addWidget(field,1);
            connect(field,&QSpinBox::valueChanged,this,[this]{
                int a=fields[0]->value(),b=fields[1]->value(),c=fields[2]->value();
                if(tabs->currentIndex()){hue=a;current=QColor::fromHsv(a,b,c,current.alpha());}
                else setRgb(QColor(a,b,c));
                commit();
            });
        }
        connect(tabs,&QTabBar::currentChanged,this,[this]{render();});
        right->addStretch(1);
        auto* transparency=new QHBoxLayout;right->addLayout(transparency);
        auto* label=new QLabel;bindUiText(label,"text","透明度");transparency->addWidget(label);
        bindUiText(slider,"accessibleName","透明度");transparency->addWidget(slider,1);
        alpha->setRange(0,100);alpha->setButtonSymbols(QSpinBox::NoButtons);alpha->setKeyboardTracking(false);
        alpha->setProperty("studio_numeric_fixed_width",true);alpha->setFixedWidth(60);transparency->addWidget(alpha);transparency->addWidget(new QLabel("%"));
        connect(slider,&QSlider::valueChanged,alpha,&QSpinBox::setValue);
        connect(alpha,&QSpinBox::valueChanged,this,[this](int pct){
            current.setAlpha(qRound((100-pct)*255./100));
            if(slider->isSliderDown())render();else commit();
        });
        connect(slider,&QSlider::sliderReleased,this,[this]{commit();});
        auto* line=new QFrame;line->setFrameShape(QFrame::HLine);root->addWidget(line);
        auto* head=new QHBoxLayout;root->addLayout(head);head->addSpacing(8);
        auto* caption=new QLabel;bindUiText(caption,"text","自定义颜色");head->addWidget(caption);head->addStretch();
        manage=tool(nullptr,"管理");manage->setCheckable(true);head->addWidget(manage);
        connect(manage,&QToolButton::toggled,this,[this](bool on){bindUiText(manage,"text",on?"完成":"管理");rebuild();});
        custom->setSpacing(6);custom->setContentsMargins(8,0,0,0);custom->setAlignment(Qt::AlignLeft);
        root->addLayout(custom);
        QSettings settings("FreeShip26","LayerColors");
        saved=settings.value("palette").toStringList();
        if(!settings.contains("palette")){
            for(int i=0;i<QColorDialog::customCount();++i){
                auto c=QColorDialog::customColor(i);if(c!=Qt::white&&!saved.contains(c.name()))saved.append(c.name());
            }
        }
        rebuild();resize(790,545);
    }
protected:
    void showEvent(QShowEvent* e)override{
        history={current.rgba()};index=0;manage->setChecked(false);render();QDialog::showEvent(e);
    }
    void hideEvent(QHideEvent* e)override{
        stopPick();dragging=false;QDialog::hideEvent(e);
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(!picking){QDialog::mousePressEvent(e);return;}
        stopPick();if(e->button()!=Qt::LeftButton)return;
        auto pos=e->globalPosition().toPoint();
        if(auto* screen=QGuiApplication::screenAt(pos)){
            pos-=screen->geometry().topLeft();
            auto image=screen->grabWindow(0,pos.x(),pos.y(),1,1).toImage();
            if(!image.isNull()){setRgb(image.pixelColor(0,0));commit();}
        }
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(picking){if(e->key()==Qt::Key_Escape)stopPick();return;}
        if(e->key()!=Qt::Key_Return&&e->key()!=Qt::Key_Enter)QDialog::keyPressEvent(e);
    }
    bool event(QEvent* e)override{
        if(e->type()==QEvent::DynamicPropertyChange&&static_cast<QDynamicPropertyChangeEvent*>(e)->propertyName()=="colorValue"){
            auto value=property("colorValue").toUInt();
            if(pack(current)!=value){setRgb(unpack(value));commit();}
        }
        return QDialog::event(e);
    }
};
} // namespace layer_color
