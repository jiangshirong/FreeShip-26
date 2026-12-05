// SPDX-License-Identifier: GPL-2.0-or-later
#include "preferences_language_page.h"
#include "app/studio_theme.h"
#include "studio_flow_layout.h"
#include "studio_ui.h"
#include "ui_language.h"
#include <QCheckBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace {
enum Region { All=0, Asia=1, Europe=2, Americas=4 };
constexpr int threeColumnWidth=580;
struct Language { const char *id,*source; int regions; };
constexpr Language languages[]={
    {"zh","简体中文",Asia},{"zh-TW","繁体中文（台湾）",Asia},{"ja","日语",Asia},{"ko","韩语",Asia},
    {"vi","越南语",Asia},{"id","印度尼西亚语",Asia},{"en","英语",Asia|Europe|Americas},
    {"fr","法语",Europe|Americas},{"es","西班牙语",Europe|Americas},{"pt-BR","巴西葡萄牙语",Americas},
    {"de","德语",Europe},{"nl","荷兰语",Europe|Americas},{"it","意大利语",Europe},
    {"nb","书面挪威语",Europe},{"fi","芬兰语",Europe},{"et","爱沙尼亚语",Europe},
    {"pl","波兰语",Europe},{"cs","捷克语",Europe},{"uk","乌克兰语",Europe},
    {"ru","俄语",Asia|Europe},{"el","希腊语",Europe},{"tr","土耳其语",Asia|Europe}
};
constexpr const char* targetKeys[]={"ui_language","quick_language_second"};
constexpr const char* targetLabels[]={"第一语言","第二语言"};
constexpr const char* regionLabels[]={"全部","亚洲","欧洲","美洲"};
constexpr Region regions[]={All,Asia,Europe,Americas};

QPushButton* selector(QWidget* owner){
    auto* b=new QPushButton(owner);
    b->setCheckable(true);
    b->setAutoDefault(false);
    b->setFocusPolicy(Qt::StrongFocus);
    return b;
}

class LanguageTargetTab final : public QPushButton {
public:
    explicit LanguageTargetTab(QWidget* owner):QPushButton(owner){
        setObjectName("LanguageTargetTab");
        setCheckable(true);
        setAutoDefault(false);
        setFocusPolicy(Qt::TabFocus);
    }
    QSize sizeHint() const override {
        return layout() ? layout()->sizeHint().expandedTo(QSize(104,0)) : QPushButton::sizeHint();
    }
};
}

PreferencesLanguagePage::PreferencesLanguagePage(QJsonObject& draft,std::function<void()> commit,QWidget* parent)
    :QWidget(parent),draft_(draft),commit_(std::move(commit)){
    setObjectName("PreferencesLanguagePage");
    setStudioStyle(this,QStringLiteral(
        "#PreferencesLanguagePage QPushButton {background:palette(base);border:1px solid #c6d3cb;border-radius:5px;padding:4px 8px;}"
        "#PreferencesLanguagePage QPushButton:hover:enabled {border-color:#5f9783;}"
        "#PreferencesLanguagePage QPushButton:checked {background:#e9f3ee;border-color:#39806c;color:#194e41;}"
        "#PreferencesLanguagePage QPushButton:checked QLabel {color:#194e41;}"
        "#PreferencesLanguagePage QPushButton:focus {border:2px solid #36816d;}"
        "#PreferencesLanguagePage QPushButton#LanguageTargetTab {background:transparent;"
        "border:0;border-bottom:2px solid transparent;border-radius:0;padding:0;}"
        "#PreferencesLanguagePage QPushButton#LanguageTargetTab:focus {border-bottom-color:#91b4a8;}"
        "#PreferencesLanguagePage QPushButton#LanguageTargetTab:checked {border-bottom-color:#007e74;}"
        "#PreferencesLanguagePage QPushButton#LanguageTile {padding:0;}"
        "#PreferencesLanguagePage QLabel {background:transparent;border:none;}"
        "#PreferencesLanguagePage QLabel#LanguageTargetCaption {color:#526f66;}"
        "#PreferencesLanguagePage QLabel#LanguageTargetValue {color:#173b37;font-weight:600;}"
        "#PreferencesLanguagePage QPushButton#LanguageTargetTab:checked QLabel#LanguageTargetValue {color:#007e74;}"));
    auto* page=new QVBoxLayout(this);
    page->setSpacing(7);
    targetRow_=new QWidget(this);
    auto* targetLayout=new StudioFlowLayout;
    targetLayout->setSpacing(12);
    targetRow_->setLayout(targetLayout);
    auto targetPolicy=targetRow_->sizePolicy();
    targetPolicy.setHeightForWidth(true);
    targetRow_->setSizePolicy(targetPolicy);
    page->addWidget(targetRow_);
    for(const char* key:targetKeys){
        auto* b=new LanguageTargetTab(targetRow_);
        const auto field=QString::fromLatin1(key);
        b->setProperty("preference_field",field);
        auto* caption=new QLabel(b);
        caption->setObjectName("LanguageTargetCaption");
        auto smaller=caption->font();
        if(smaller.pointSizeF()>0)smaller.setPointSizeF(qMax(8.0,smaller.pointSizeF()-1.0));
        caption->setFont(smaller);
        auto* value=new QLabel(b);
        value->setObjectName("LanguageTargetValue");
        value->setProperty("ui_user_text",true);
        auto* lines=new QVBoxLayout(b);
        lines->setContentsMargins(8,3,8,7);
        lines->setSpacing(2);
        for(auto* label:{caption,value}){
            label->setTextFormat(Qt::PlainText);
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            lines->addWidget(label);
        }
        targets_.append({b,caption,value});
        targetLayout->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,field]{
            target_=field;
            selectRegion(All);
        });
    }
    auto* filters=new QWidget(this);
    filters->setObjectName("LanguageRegionFilters");
    auto* filterLayout=new QHBoxLayout(filters);
    filterLayout->setContentsMargins(0,0,0,0);
    page->addWidget(filters);
    for(auto region:regions){
        auto* b=selector(this);
        b->setProperty("language_region",int(region));
        filters_.append(b);
        filterLayout->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,region]{selectRegion(region);});
    }
    filterLayout->addStretch();

    listScroll_=new QScrollArea(this);
    listScroll_->setObjectName("LanguageGridScroll");
    listScroll_->setFrameShape(QFrame::NoFrame);
    listScroll_->setWidgetResizable(true);
    listScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    applyStudioScrollbars(listScroll_);
    auto* list=new QWidget;
    auto* listLayout=new QVBoxLayout(list);
    listLayout->setContentsMargins(0,0,0,0);
    listLayout->setSpacing(7);
    listScroll_->setWidget(list);
    page->addWidget(listScroll_,1);
    grid_=new QGridLayout;
    grid_->setSpacing(5);
    listLayout->addLayout(grid_);
    QHash<QString,QString> names;
    const auto installed=uiLanguageChoices();
    for(const auto& row:installed){
        const auto data=row.toObject();
        names.insert(data["id"].toString(),data["name"].toString());
    }
    auto addTile=[&](const QString& id,const QString& source,int membership){
        auto* b=selector(list);
        b->setObjectName("LanguageTile");
        b->setProperty("language_id",id);
        b->setProperty("language_endonym",names.value(id));
        b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        auto* row=new QHBoxLayout(b);
        row->setContentsMargins(8,3,7,3);row->setSpacing(2);
        auto* labels=new QVBoxLayout;labels->setSpacing(0);row->addLayout(labels,1);
        auto* native=new QLabel(names.value(id),b);
        native->setProperty("ui_user_text",true);
        auto* subtitle=new QLabel(b);
        subtitle->setWordWrap(true);
        auto* check=new QLabel(QStringLiteral("✓"),b);
        for(auto* label:{native,subtitle,check}){
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            label->setTextFormat(Qt::PlainText);
        }
        auto smaller=subtitle->font();
        if(smaller.pointSizeF()>0)smaller.setPointSizeF(qMax(8.0,smaller.pointSizeF()-1.0));
        subtitle->setFont(smaller);
        labels->addWidget(native);labels->addWidget(subtitle);row->addWidget(check);
        b->setMinimumHeight(qMax(40,native->sizeHint().height()+subtitle->fontMetrics().height()+8));
        tiles_.append({id,names.value(id),source,membership,b,subtitle,check});
        b->installEventFilter(this);
        connect(b,&QPushButton::clicked,this,[this,id]{
            if(target_=="ui_language"){
                if(id==draft_["quick_language_second"].toString())
                    draft_["quick_language_second"]=draft_["ui_language"];
                draft_["quick_language_first"]=id;
            }
            draft_[target_]=id;
            refresh();
            commit_();
        });
    };
    for(const auto& spec:languages)if(names.contains(spec.id))addTile(spec.id,QString::fromUtf8(spec.source),spec.regions);
    for(const auto& entry:installed){
        const auto id=entry.toObject()["id"].toString();
        if(std::none_of(tiles_.cbegin(),tiles_.cend(),[&](const Tile& t){return t.id==id;}))addTile(id,{},All);
    }
    const auto fallback=[&](const QString& id,const QString& preferred){
        return names.contains(id)?id:names.contains(preferred)?preferred:installed.first().toObject()["id"].toString();
    };
    draft_["ui_language"]=fallback(draft_.value("ui_language").toString("zh"),uiLanguage());
    const auto pair=quickUiLanguages(draft_);
    draft_["quick_language_first"]=fallback(pair.first,"zh");
    draft_["quick_language_second"]=fallback(pair.second,"en");
    quick_=new QCheckBox(list);
    quick_->setProperty("preference_field","quick_language_enabled");
    quick_->setChecked(draft_.value("quick_language_enabled").toBool());
    listLayout->addSpacing(4);listLayout->addWidget(quick_);listLayout->addStretch();
    bindUiText(quick_,"text","启用双语言切换 (Ctrl+Shift+L)");
    connect(quick_,&QCheckBox::toggled,this,[this](bool enabled){
        draft_["quick_language_enabled"]=enabled;
        target_="ui_language";
        selectRegion(All);
        commit_();
    });
    arrange();refresh();
    bindUiRefresh(this,[this]{refresh();});
}

void PreferencesLanguagePage::refresh(){
    const auto current=draft_.value(target_).toString();
    targetRow_->setVisible(quick_->isChecked());
    for(int i=0;i<targets_.size();++i){
        const auto& target=targets_[i];
        const auto id=draft_.value(targetKeys[i]).toString();
        const auto it=std::find_if(tiles_.cbegin(),tiles_.cend(),[&](const Tile& tile){return tile.id==id;});
        const auto label=QString::fromUtf8(uiText(targetLabels[i]));
        const auto name=it==tiles_.cend()?id:it->name;
        target.caption->setText(label);
        target.value->setText(name);
        target.button->setAccessibleName(label+QStringLiteral(" · ")+name);
        target.button->setProperty("selected_language_id",id);
        target.button->setChecked(target_==targetKeys[i]);
    }
    targetRow_->layout()->invalidate();
    for(int i=0;i<filters_.size();++i){
        filters_[i]->setText(uiText(regionLabels[i],"language-filter"));
        filters_[i]->setChecked(region_==regions[i]);
    }
    const auto excluded=target_=="quick_language_second"?draft_.value("ui_language").toString():QString();
    for(const Tile& tile:tiles_){
        const bool checked=tile.id==current;
        tile.button->setChecked(checked);
        tile.check->setVisible(checked);
        tile.button->setEnabled(tile.id!=excluded);
        const auto translated=tile.source.isEmpty()?tile.name:uiText(tile.source,"language-name");
        const bool showSubtitle=tile.id!=uiLanguage()&&translated.compare(tile.name,Qt::CaseInsensitive)!=0;
        tile.subtitle->setText(translated);tile.subtitle->setVisible(showSubtitle);
        tile.button->setAccessibleName(showSubtitle?tile.name+QStringLiteral(" · ")+translated:tile.name);
    }
}

void PreferencesLanguagePage::selectRegion(int region){
    region_=region;
    arrange();
    listScroll_->verticalScrollBar()->setValue(0);
    refresh();
}

void PreferencesLanguagePage::arrange(){
    columns_=width()>=threeColumnWidth?3:2;
    while(grid_->count())delete grid_->takeAt(0);
    for(int c=0;c<3;++c)grid_->setColumnStretch(c,c<columns_?1:0);
    int pos=0;
    for(const Tile& tile:tiles_){
        const bool show=region_==All||(tile.regions&region_);
        tile.button->setVisible(show);
        if(show){grid_->addWidget(tile.button,pos/columns_,pos%columns_);++pos;}
    }
}

void PreferencesLanguagePage::resizeEvent(QResizeEvent* event){
    QWidget::resizeEvent(event);
    if(grid_&&columns_!=(width()>=threeColumnWidth?3:2))arrange();
}

bool PreferencesLanguagePage::eventFilter(QObject* watched,QEvent* event){
    if(event->type()!=QEvent::KeyPress)return QWidget::eventFilter(watched,event);
    const auto* key=static_cast<QKeyEvent*>(event);
    auto* button=qobject_cast<QPushButton*>(watched);
    if(!button||key->modifiers()!=Qt::NoModifier)return false;
    if(key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter){button->click();return true;}
    int step=0;
    switch(key->key()){
    case Qt::Key_Left:step=-1;break;
    case Qt::Key_Right:step=1;break;
    case Qt::Key_Up:step=-columns_;break;
    case Qt::Key_Down:step=columns_;break;
    default:return false;
    }
    const auto start=grid_->indexOf(button);
    for(int i=start+step;i>=0&&i<grid_->count();i+=step){
        auto* next=grid_->itemAt(i)->widget();
        if(next->isEnabled()){next->setFocus(Qt::OtherFocusReason);break;}
    }
    return true;
}
