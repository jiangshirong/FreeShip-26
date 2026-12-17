// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "core/arrangement.h"
#include "core/equipment_shapes.h"
#include <QPainter>
#include <QStyledItemDelegate>
#include <QCache>
#include <QToolButton>
#include <QMouseEvent>
#include <QKeyEvent>
#include <optional>
#include <QPointer>
#include <QApplication>
#include <QVector3D>
#include "studio_table.h"
#include <QScrollBar>
#include "studio_flow_layout.h"
#include "ui_language.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>
#include <functional>

// One immutable, content-addressed record per catalogue item. The first
// line is small enough to browse without opening every mesh into memory.
namespace equipment_library {
inline QDir directory(){
    const auto isolated=QCoreApplication::instance()->property("fs26_test_equipment_library").toString();
    if(!isolated.isEmpty())return QDir(isolated);
    const auto base=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(base.isEmpty())throw std::runtime_error("无法访问本机设备库。");
    return QDir(base+"/Equipment");
}
inline QString key(const QByteArray& bytes){
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())+".fs26equipment";
}
inline void require(bool valid){
    if(!valid)throw std::runtime_error("设备库文件已损坏或不可用。");
}
inline QJsonObject header(const QByteArray& line){
    auto row=QJsonDocument::fromJson(line).object();
    require(row["version"]==1&&row["type"].isObject()&&row["mirror"].isBool()&&
        !row["name"].toString().trimmed().isEmpty()&&row["name"].toString().size()<=120);
    return row;
}
inline QJsonObject load(const QString& filename){
    QFile file(directory().filePath(filename));
    require(!QFileInfo(file).isSymLink()&&file.open(QIODevice::ReadOnly)&&file.size()<=6*1024*1024);
    const auto bytes=file.read(6*1024*1024+1);
    require(file.atEnd()&&file.error()==QFile::NoError&&key(bytes)==filename);
    const auto split=bytes.indexOf('\n');
    require(split>0&&split<16384);
    auto row=header(bytes.left(split));
    auto t=row["type"].toObject();
    require(!t.contains("mesh"));
    if(t["shape"]=="mesh"){
        auto payload=bytes.mid(split+1);
        if(row.take("paintAfterMesh").toBool()){
            const auto pos=payload.indexOf('\n');require(pos>0);
            t["facePaint"]=QString::fromLatin1(payload.mid(pos+1));payload.truncate(pos);
        }
        t["mesh"]=QString::fromLatin1(payload);
    }
    else require(bytes.size()==split+1);
    row["type"]=t;
    return row;
}
// Orthographic thumbnail. Use local coordinates so the image cannot
// depend on the camera, scale or units in the document being edited.
inline QPixmap thumbnail(const QJsonObject& record){
    const auto t=record["type"].toObject();
    const double l=t["length"].toDouble(),b=t["width"].toDouble()*(record["mirror"].toBool()?-1:1),h=t["height"].toDouble();
    require(l>=0&&l<=1e4&&std::abs(b)<=1e4&&h>=0&&h<=1e4);
    struct Face{QPolygonF path;double depth;QColor fill;};
    QVector<Face> faces;
    QRectF bounds;
    auto polygon=[&](const QVector<QVector3D>& points,QColor color){
        Face f{{},0,color};
        for(const auto& v:points){
            f.path.append(QPointF(.8*v.x()+.6*v.y(),.3*v.x()-.4*v.y()-.8660254*v.z()));
            f.depth+=.52*v.x()-.693*v.y()+.5*v.z();
        }
        const auto normal=QVector3D::normal(points[1]-points[0],points[2]-points[0]);
        f.fill=color.lighter(qRound(85+38*std::abs(normal.z())+15*std::abs(normal.y())));
        f.depth/=points.size();
        bounds|=f.path.boundingRect();
        faces.append(std::move(f));
    };
    if(t["shape"]=="mesh"){
        const auto mesh=fs::arr::EquipmentMesh::decode(t["mesh"].toString());
        const auto colors=fs::arr::faceColors(t,mesh.faces.size());
        qsizetype index=0;
        for(const auto& face:mesh.faces){
            QVector<QVector3D> v;v.reserve(face.size());
            for(auto i:face){
                const auto& p=mesh.points[i];v.append(QVector3D(p[0]*l,p[1]*b,p[2]*h));
            }
            polygon(v,colors.value(index++,QColor("#438a98")));
        }
    }else fs::arr::equipmentBoxes(t,[&](double x,double y,double z,double dx,double dy,double dz,QColor c){
        static constexpr int sides[][4]={{0,1,3,2},{4,5,7,6},{0,1,5,4},{2,3,7,6},{0,2,6,4},{1,3,7,5}};
        for(auto& side:sides){
            QVector<QVector3D> v;
            for(int i:side)v.append(QVector3D(l*(x+((i&1)?dx:0)),b*(y+((i&2)?dy:0)),h*(z+((i&4)?dz:0))));
            polygon(v,c);
        }
    });
    std::sort(faces.begin(),faces.end(),[](const Face& a,const Face& b){return a.depth<b.depth;});
    QPixmap result(192,144);result.setDevicePixelRatio(2);result.fill(Qt::transparent);
    QPainter painter(&result);painter.setRenderHint(QPainter::Antialiasing,faces.size()<10000);
    const auto scale=std::min(88/std::max(1e-9,bounds.width()),64/std::max(1e-9,bounds.height()));
    painter.translate(48,36);painter.scale(scale,scale);painter.translate(-bounds.center());
    for(const auto& f:faces){
        painter.setBrush(f.fill);
        painter.setPen(QPen(faces.size()>200?f.fill:f.fill.darker(145),0));
        painter.drawPolygon(f.path);
    }
    painter.end();return result;
}
inline QString save(const QJsonObject& part,QJsonObject type){
    const auto payload=type.take("mesh").toString().toLatin1();
    QJsonObject item{{"version",1},{"name",part["name"]},{"type",type},{"mirror",part["mirror"].toBool()}};
    auto bytes=QJsonDocument(item).toJson(QJsonDocument::Compact);
    QByteArray suffix;
    if(bytes.size()>=16384&&type.contains("facePaint")&&!payload.isEmpty()){
        suffix='\n'+type.take("facePaint").toString().toLatin1();
        item["type"]=type;item["paintAfterMesh"]=true;
        bytes=QJsonDocument(item).toJson(QJsonDocument::Compact);
    }
    require(bytes.size()<16384);
    bytes+='\n';bytes+=payload;bytes+=suffix;
    require(bytes.size()<=6*1024*1024);
    auto dir=directory();
    const auto id=key(bytes);
    if(dir.exists(id)){load(id);return id;}
    QSaveFile out(dir.filePath(id));
    if(!dir.mkpath(".")||!out.open(QIODevice::WriteOnly)||out.write(bytes)!=bytes.size()||!out.commit())
        throw std::runtime_error("无法写入本机设备库。");
    return id;
}
}

class ObjectDragLabel final:public QLabel {
public:
    ObjectDragLabel(QWidget* host,QIcon icon,QString name):QLabel(host->window()){
        setObjectName("object_drag_preview");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setTextFormat(Qt::PlainText);setText(name);
        setContentsMargins(32,5,12,5);
        setAutoFillBackground(true);
        setBackgroundRole(QPalette::Highlight);setForegroundRole(QPalette::HighlightedText);
        auto* pic=new QLabel(this);pic->setPixmap(icon.pixmap(18,18));pic->setGeometry(7,5,18,18);
        adjustSize();raise();show();
    }
    void follow(QPoint global){move(parentWidget()->mapFromGlobal(global)+QPoint(12,8));}
};

// Decode only visible records. The cache lives for one library listing.
class LibraryModelDelegate final:public QStyledItemDelegate {
    mutable QCache<QString,QPixmap> cache{80};
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void reset(){cache.clear();}
    void paint(QPainter* p,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
        QStyledItemDelegate::paint(p,option,index);
        const auto key=index.data(Qt::UserRole).toString();
        if(key.isEmpty())return;
        if(!cache.contains(key)){
            QPixmap image;
            try{
                auto record=index.data(Qt::UserRole+3).toJsonObject();
                if(record.isEmpty())record=equipment_library::load(key);
                image=equipment_library::thumbnail(record);
            }catch(const std::exception&){ /* Keep damaged entries removable. */ }
            cache.insert(key,new QPixmap(image));
        }
        const auto& image=*cache.object(key);
        if(image.isNull()){p->drawText(option.rect,Qt::AlignCenter,QStringLiteral("—"));return;}
        const auto size=image.size().scaled(option.rect.adjusted(4,4,-4,-4).size(),Qt::KeepAspectRatio);
        QRect target(QPoint(),size);target.moveCenter(option.rect.center());
        p->save();p->setRenderHint(QPainter::SmoothPixmapTransform);
        p->drawPixmap(target,image);p->restore();
    }
};

class EquipmentLibrary final:public QWidget {
    QTableWidget* table;
    QLineEdit* search;
    QLabel *status,*empty;
    LibraryModelDelegate* models;
    QPointer<QWidget> origin;
    QPointer<ObjectDragLabel> ghost;
    QPoint start;
    QString name,record;
    QIcon icon;
    void stopDrag(){
        if(ghost){delete ghost.data();if(hover)hover({});}
        if(origin)origin->unsetCursor();
        origin.clear();
    }
    bool eventFilter(QObject* watched,QEvent* event)override{
        auto* w=qobject_cast<QWidget*>(watched);
        if(!w)return false;
        if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape&&origin){
            stopDrag();return true;
        }
        if(w==table)return false;
        if(event->type()==QEvent::Hide||event->type()==QEvent::UngrabMouse){
            if(origin==w)stopDrag();
            return false;
        }
        if(event->type()!=QEvent::MouseButtonPress&&event->type()!=QEvent::MouseMove&&event->type()!=QEvent::MouseButtonRelease)return false;
        auto* mouse=static_cast<QMouseEvent*>(event);const auto global=mouse->globalPosition().toPoint();
        if(event->type()==QEvent::MouseButtonPress&&mouse->button()==Qt::LeftButton){
            stopDrag();start=global;record.clear();
            if(w==table->viewport()){
                auto index=table->indexAt(mouse->position().toPoint());
                if(!index.isValid()||index.column()==4)return false;
                auto* item=table->item(index.row(),0);
                name=table->item(index.row(),1)->text();record=item->data(Qt::UserRole).toString();
                icon=studioIcon("Equipment");
            }else return false;
            origin=w;
        }else if(origin==w&&event->type()==QEvent::MouseMove){
            if(!(mouse->buttons()&Qt::LeftButton)){stopDrag();return false;}
            if(!ghost&&(global-start).manhattanLength()>=QApplication::startDragDistance()){
                ghost=new ObjectDragLabel(this,icon,name);
            }
            if(ghost){
                ghost->follow(global);
                w->setCursor(hover&&hover(global)?Qt::ClosedHandCursor:Qt::ForbiddenCursor);
                return true;
            }
        }else if(origin==w&&mouse->button()==Qt::LeftButton&&event->type()==QEvent::MouseButtonRelease){
            const bool dragged=bool(ghost);
            stopDrag();
            if(dragged){
                if(selected()==record)place("library",global);
                return true;
            }
        }
        return false;
    }
    bool hasTarget=false;
    QString selected() const {
        const auto row=table->currentRow();
        return row<0||table->isRowHidden(row)?QString{}:table->item(row,0)->data(Qt::UserRole).toString();
    }
    QJsonObject selectedRecord()const{
        const auto preset=table->item(table->currentRow(),0)->data(Qt::UserRole+3).toJsonObject();
        return preset.isEmpty()?equipment_library::load(selected()):preset;
    }
    void filter(){
        const auto text=search->text().trimmed();
        int first=-1;
        for(int row=0;row<table->rowCount();++row){
            const bool match=table->item(row,0)->data(Qt::UserRole+2).toString().contains(text,Qt::CaseInsensitive);
            table->setRowHidden(row,!match);
            if(match&&first<0)first=row;
        }
        if(selected().isEmpty())table->setCurrentCell(first,0);
        table->doItemsLayout();
        empty->setGeometry(table->viewport()->rect());
        empty->setVisible(first<0);
    }
public:
    std::function<bool(std::optional<QPoint>)> hover;
    std::function<void(QString,QJsonObject,std::optional<QPoint>)> insert;
    void place(QString key,std::optional<QPoint> global={}){
        if(!hasTarget||!insert||(key=="library"&&selected().isEmpty()))return;
        try{insert(key,key=="library"?selectedRecord():QJsonObject{},global);}
        catch(const std::exception& e){warn(uiText(QString::fromUtf8(e.what())));}
    }
    void setTarget(bool on){hasTarget=on;}
    EquipmentLibrary(){
        setObjectName("equipment_library");
        auto* column=new QVBoxLayout(this);column->setContentsMargins(0,3,0,4);
        search=new QLineEdit;bindUiText(search,"placeholderText","搜索设备库中的名称、制造商或型号");
        search->setObjectName("library_search");search->setClearButtonEnabled(true);column->addWidget(search);
        table=new QTableWidget(0,5);table->setObjectName("library_items");
        const auto translateHeader=[this]{
            table->setHorizontalHeaderLabels({uiText("模型"),uiText("名称"),uiText("制造商"),uiText("型号"),QString{}});
        };
        translateHeader();
        bindUiRefresh(table,translateHeader);
        models=new LibraryModelDelegate(table);
        table->setItemDelegateForColumn(0,models);
        table->verticalHeader()->setMinimumSectionSize(108);
        table->verticalHeader()->setDefaultSectionSize(108);
        auto* header=table->horizontalHeader();
        header->setStretchLastSection(false);
        header->setSectionResizeMode(QHeaderView::Stretch);
        header->setMinimumSectionSize(40);
        header->setSectionResizeMode(0,QHeaderView::Fixed);table->setColumnWidth(0,156);
        header->setSectionResizeMode(4,QHeaderView::Fixed);table->setColumnWidth(4,42);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->verticalHeader()->hide();table->setMinimumHeight(105);
        table->installEventFilter(this);table->viewport()->installEventFilter(this);
        column->addWidget(table,20);
        empty=new QLabel(uiText("没有匹配的设备。"),table->viewport());
        empty->setAlignment(Qt::AlignCenter);empty->hide();
        connect(table->horizontalHeader(),&QHeaderView::geometriesChanged,this,[this]{empty->setGeometry(table->viewport()->rect());});
        status=new QLabel;status->setMinimumHeight(fontMetrics().height());status->setWordWrap(true);status->setTextFormat(Qt::PlainText);column->addWidget(status);
        connect(search,&QLineEdit::textChanged,this,[this]{filter();});
        connect(table,&QTableWidget::cellDoubleClicked,this,[this](int,int col){if(col!=4)place("library");});
        hide();
    }
    void removeRecord(const QString& id){
            const auto query=search->text();
            try{
                equipment_library::load(id);
                auto dir=equipment_library::directory();
                if(!dir.mkpath("Removed")||!dir.rename(id,"Removed/"+QUuid::createUuid().toString(QUuid::WithoutBraces)+"-"+id))
                    throw std::runtime_error("无法移出设备。");
                reload();search->setText(query);
            }catch(const std::exception& e){warn(uiText(QString::fromUtf8(e.what())));}
    }
    void warn(const QString& text){status->setText(text);status->show();}
    void reload(const QString& focus={}){
        namespace lib=equipment_library;
        const QSignalBlocker block(table);
        stopDrag();models->reset();status->clear();
        search->clear();table->setRowCount(0);
        int current=0,unreadable=0;
        const auto append=[&](const QString& id,QJsonObject row,bool preset=false){
            auto type=row["type"].toObject();
            if(preset){
                type["maker"]="FS26";type["model"]=uiText("FS26自带设备");
                row["type"]=type;
            }
            const int index=table->rowCount();
            if(id==focus)current=index;
            table->insertRow(index);
            QStringList values{row["name"].toString(),type["maker"].toString(),type["model"].toString()};
            for(int col=0;col<values.size();++col)table->setItem(index,col+1,new QTableWidgetItem(values[col]));
            table->setItem(index,0,new QTableWidgetItem);
            auto* item=table->item(index,0);
            item->setData(Qt::UserRole,id);
            item->setData(Qt::UserRole+2,values.join(' '));
            if(preset)item->setData(Qt::UserRole+3,row);
            else{
                auto* trash=new QToolButton;
                trash->setObjectName("library_remove");trash->setAutoRaise(true);
                trash->setIcon(studioIcon("DeleteOne"));trash->setIconSize({20,20});trash->setMinimumSize(28,28);
                bindUiText(trash,"toolTip","移出设备库");bindUiText(trash,"accessibleName","移出设备库");
                table->setCellWidget(index,4,trash);
                connect(trash,&QToolButton::clicked,this,[this,id]{removeRecord(id);});
            }
        };
        const auto dir=lib::directory();
        for(const auto& file:dir.entryInfoList({"*.fs26equipment"},QDir::Files|QDir::NoSymLinks,QDir::Time)){
            try{
                QFile input(file.filePath());
                lib::require(input.open(QIODevice::ReadOnly));
                append(file.fileName(),lib::header(input.readLine(16384)));
            }catch(const std::exception&){++unreadable;}
        }
        table->setColumnHidden(4,table->rowCount()==0);
        const auto preset=[&](QString shape,QString name,double length,double width,double height){
            QJsonObject type{{"shape",shape},{"length",length},{"width",width},{"height",height},
                {"kg",0},{"gx",0},{"gy",0},{"gz",height/2}};
            append("builtin:"+shape,{{"name",name},{"type",type},{"mirror",false}},true);
        };
        preset("box",uiText("箱体"),.5,.3,.25);
        preset("seat",uiText("简易座椅"),.45,.5,.8);
        preset("battery",uiText("蓄电池"),.32,.18,.23);
        preset("beam",uiText("横梁"),.1,1.2,.12);
        const auto add=[&](const char* key,const QString& name,const QString& family,const char* packed){
            static QHash<QString,QJsonObject> catalogue;
            const auto id=QStringLiteral("builtin:marine:")+QString::fromLatin1(key);
            if(!catalogue.contains(id))
                catalogue.insert(id,lib::header(qUncompress(QByteArray::fromBase64(packed))));
            auto row=catalogue.value(id);row["name"]=name;
            append(id,row,true);
            auto* cell=table->item(table->rowCount()-1,0);
            cell->setData(Qt::UserRole+2,cell->data(Qt::UserRole+2).toString()+" "+family);
        };
#include "marine_presets.inc"
        if(table->rowCount())table->setCurrentCell(current,0);
        filter();
        if(unreadable)warn(uiText(QStringLiteral("无法读取 %1 件设备。")).arg(unreadable));
    }
};
