// SPDX-License-Identifier: GPL-2.0-or-later
#include "file_history.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
namespace {
constexpr qsizetype recentFileLimit=16;

bool same(const QString& a,const QString& b){
#ifdef Q_OS_WIN
    return a.compare(b,Qt::CaseInsensitive)==0;
#else
    return a==b;
#endif
}
bool valid(const QString& path){return !path.isEmpty()&&path.size()<32768&&!path.contains(QChar(0))&&QFileInfo(path).isAbsolute();}
QString supportedEncoding(QString encoding){
    encoding=encoding.toLower();
    if(encoding=="utf8")return "utf-8";
    return QStringList{"utf-8","cp1251","cp1252","cp936"}.contains(encoding)?encoding:QString{};
}
QString encodingKey(const QString& path){
    const QFileInfo file(path);
    auto canonical=file.canonicalFilePath();
    if(canonical.isEmpty())canonical=QDir::cleanPath(file.absoluteFilePath());
#ifdef Q_OS_WIN
    canonical=canonical.toCaseFolded();
#endif
    return QString::fromLatin1(QCryptographicHash::hash(canonical.toUtf8(),QCryptographicHash::Sha256).toHex());
}
}
QString RecentFiles::encodingFor(const QString& path)const{
    if(path.isEmpty())return {};
    return encodings.value(encodingKey(path));
}
FileHistory::FileHistory(QString filename):filename_(std::move(filename)){}
QString FileHistory::defaultFilename(){
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return root.isEmpty()?QString{}:root+"/recent-files.json";
}
RecentFiles FileHistory::read()const{
    QFile file(filename_);RecentFiles result;
    if(file.size()>1024*1024||!file.open(QIODevice::ReadOnly))return result;
    const auto root=QJsonDocument::fromJson(file.readAll()).object();
    if(root["format"]!="FreeShipRecentFiles"||root["version"]!=1)return result;
    result.last=root["last"].toString();if(!valid(result.last))result.last.clear();
    const auto stored=root["encodings"].toObject();
    for(auto it=stored.constBegin();it!=stored.constEnd();++it){
        const auto key=it.key();
        const auto encoding=supportedEncoding(it.value().toString());
        if(!encoding.isEmpty()&&key.size()==64&&QByteArray::fromHex(key.toLatin1()).toHex()==key.toLatin1())
            result.encodings.insert(key,encoding);
    }
    if(!result.last.isEmpty()){
        result.lastEncoding=result.encodingFor(result.last);
        if(result.lastEncoding.isEmpty()){
            result.lastEncoding=supportedEncoding(root["last_encoding"].toString());
            if(!result.lastEncoding.isEmpty())result.encodings.insert(encodingKey(result.last),result.lastEncoding);
        }
    }
    for(const auto& item:root["recent"].toArray()){
        const auto path=item.toString();if(!valid(path))continue;
        bool found=false;for(const auto& old:result.paths)found|=same(old,path);
        if(!found)result.paths.append(path);if(result.paths.size()==recentFileLimit)break;
    }
    return result;
}
bool FileHistory::remember(const QString& path,const QString& encoding){return change(path,true,encoding);}
bool FileHistory::stopRestore(const QString& path){return change(path,false);}
bool FileHistory::change(const QString& path,bool remember,const QString& encoding){
    if(filename_.isEmpty()||!valid(path)||(remember&&!QFileInfo(path).isFile()))return false;
    if(!QDir().mkpath(QFileInfo(filename_).absolutePath()))return false;
    QLockFile lock(filename_+".lock");if(!lock.tryLock(0))return false;
    auto state=read();
    if(remember){
        state.last=path;
        const auto chosen=supportedEncoding(encoding);
        if(!chosen.isEmpty())state.encodings.insert(encodingKey(path),chosen);
        state.lastEncoding=state.encodingFor(path);
        for(auto it=state.paths.begin();it!=state.paths.end();)if(same(*it,path))it=state.paths.erase(it);else ++it;
        state.paths.prepend(path);while(state.paths.size()>recentFileLimit)state.paths.removeLast();
    }else{
        // Another running window may already have opened a different file.
        if(!same(state.last,path))return true;
        state.last.clear();
        state.lastEncoding.clear();
    }
    QJsonArray paths;for(const auto& recent:state.paths)paths.append(recent);
    QJsonObject encodings;
    for(auto it=state.encodings.cbegin();it!=state.encodings.cend();++it)encodings.insert(it.key(),it.value());
    const auto data=QJsonDocument(QJsonObject{{"format","FreeShipRecentFiles"},{"version",1},{"last",state.last},
        {"last_encoding",state.lastEncoding},{"recent",paths},{"encodings",encodings}}).toJson(QJsonDocument::Compact);
    if(data.size()>1024*1024)return false;
    QSaveFile output(filename_);output.setDirectWriteFallback(false);
    return output.open(QIODevice::WriteOnly)&&output.write(data)==data.size()&&output.commit();
}
