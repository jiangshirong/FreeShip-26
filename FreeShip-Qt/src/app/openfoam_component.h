// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/openfoam_runtime.h"
#include <QCryptographicHash>
#include <QEventLoop>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <memory>
#ifdef Q_OS_LINUX
#include <QLibrary>
#endif

namespace fs::foam14 {
// Pin the original upstream artifacts. Neither mirrors nor offline files supply a digest.
#ifdef Q_OS_LINUX
// The upstream alias redirects to plain HTTP. Start at its HTTPS mirror selector
// so Qt can keep rejecting insecure redirects on every download.
inline constexpr auto url = "https://downloads.sourceforge.net/project/foam/foam/ubuntu/dists/noble/main/binary-amd64/openfoam14_20261008_amd64.deb";
inline constexpr auto digest = "99fe066c827f2834474692d63c2a3c45ef094a7253d115841635ba35acbb0067";
inline constexpr qint64 bytes = 125569880;
inline constexpr auto filter = "OpenFOAM 14 (*.deb)";
#else
inline constexpr auto url = "https://github.com/dhanninacs/foamWin/releases/download/v14.0.0-win.10/OF14-win.zip";
inline constexpr auto digest = "ef5f143e438609f2eefe337ce48937b16488895eb26f82424467281c2553e706";
inline constexpr qint64 bytes = 197485352;
inline constexpr auto filter = "FoamWin 14 (*.zip)";
#endif
inline QString parentPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/FreeShip26/OpenFOAM";
}
inline QString managedPath() { return parentPath() + '/' + folder + '-' + QString::fromLatin1(digest,12); }

// All disk, network and child-process work runs on the installer thread.
// Read result fields only after finished(). Never write into a configured runtime.
class Installer final : public QThread {
public:
    explicit Installer(QString base = parentPath()) : base_(std::move(base)) {}
    QString offline, installed, error;
    std::atomic<int> percent{0};
    static constexpr auto invalid = "组件包版本或校验值不匹配，请重新下载。";
    static constexpr auto storage = "无法写入仿真组件，请检查可用空间和目录权限。";
    static constexpr auto unpack = "无法解压仿真组件，请检查系统解压工具和可用空间。";
    static constexpr auto network = "组件下载失败，请重试或选择离线包。";
private:
    const QString base_;
    bool cancelled() const { return isInterruptionRequested(); }
    void fetch(QFile& output) {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        auto append = [&](const QByteArray& data) {
            if (data.isEmpty() || data.size() > bytes - output.pos()) throw invalid;
            if (output.write(data) != data.size()) throw storage;
            hash.addData(data);
            percent = int(output.pos()*100/bytes);
        };
        if (!offline.isEmpty()) {
            QFile source(offline);
            if (!source.open(QIODevice::ReadOnly) || source.size()!=bytes) throw invalid;
            while (!cancelled() && !source.atEnd()) append(source.read(1024*1024));
        } else {
            QNetworkAccessManager manager;
            for (int attempt=0; attempt<4 && output.pos()<bytes && !cancelled(); ++attempt) {
                QNetworkRequest request{QUrl(QString::fromLatin1(url))};
                request.setTransferTimeout(30000);
                request.setAttribute(QNetworkRequest::Http2AllowedAttribute,false);
                request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);
                request.setRawHeader("Accept-Encoding","identity");
#ifdef Q_OS_LINUX
                request.setRawHeader("User-Agent","FreeShip26-OpenFOAM/1.0 (Linux x86_64)");
#endif
                const auto offset=output.pos();
                if (offset) request.setRawHeader("Range","bytes="+QByteArray::number(offset)+"-");
                std::unique_ptr<QNetworkReply> reply(manager.get(request));
                QEventLoop loop;
                QTimer stop;
                connect(&stop,&QTimer::timeout,&loop,[&]{ if (cancelled()) reply->abort(); });
                stop.start(100);
                const char* failure = nullptr;
                bool accepted=false;
                auto drain = [&] {
                    if (failure || cancelled()) return;
                    const int status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                    if (status!=200 && status!=206) return;
                    try {
                        if (!accepted) {
                            if (status==206 && !reply->rawHeader("Content-Range").startsWith(
                                "bytes "+QByteArray::number(offset)+"-")) throw network;
                            if (status==200 && offset) {
                                if (!output.resize(0) || !output.seek(0)) throw storage;
                                hash.reset();
                            }
                            accepted=true;
                        }
                        while (reply->bytesAvailable()>0) append(reply->read(1024*1024));
                    } catch (const char* problem) { failure=problem; reply->abort(); }
                };
                connect(reply.get(),&QNetworkReply::readyRead,&loop,drain);
                connect(reply.get(),&QNetworkReply::finished,&loop,&QEventLoop::quit);
                if (!reply->isFinished()) loop.exec();
                if (!cancelled() && reply->isOpen()) drain();
                if (failure) throw failure;
                if (reply->error()==QNetworkReply::SslHandshakeFailedError) throw network;
                if (reply->error()==QNetworkReply::NoError && accepted && output.pos()==bytes) break;
                if (attempt==3 || output.pos()==bytes) throw network;
            }
        }
        if (cancelled()) return;
        if (!output.flush()) throw storage;
        if (output.size()!=bytes || hash.result().toHex()!=digest) throw invalid;
        output.close();
    }
    void waitChild(QProcess& child) {
        for (int i=0; !cancelled() && i<1800; ++i) {
            if (child.state()==QProcess::NotRunning || child.waitForFinished(100)) {
                if (child.error()!=QProcess::FailedToStart && child.exitStatus()==QProcess::NormalExit && !child.exitCode()) return;
                break;
            }
        }
        child.kill();
        child.waitForFinished(3000);
        throw unpack;
    }
#ifdef Q_OS_LINUX
    // Read only the data member of the pinned Debian package. No dpkg, root,
    // maintainer scripts or host filesystem access are required in Flatpak.
    void extractLinux(QProcess& tar, const QString& archive) {
        QFile deb(archive);
        if (!deb.open(QIODevice::ReadOnly) || deb.read(8)!="!<arch>\n") throw invalid;
        qint64 left=0;
        while (!deb.atEnd()) {
            auto header=deb.read(60);
            if (header.size()!=60) throw invalid;
            const auto n=header.mid(48,10).trimmed().toLongLong();
            if (n<=0 || n>deb.bytesAvailable()) throw invalid;
            if (header.startsWith("data.tar.zst ")) { left=n; break; }
            if (!deb.seek(deb.pos()+n+(n&1))) throw invalid;
        }
        if (!left) throw invalid;
        // The runtime provides libzstd, but may omit its command line program.
        QLibrary zstd("libzstd.so.1");
        struct Buffer { void* data; size_t size, pos; };
        auto create=reinterpret_cast<void*(*)()>(zstd.resolve("ZSTD_createDStream"));
        auto init=reinterpret_cast<size_t(*)(void*)>(zstd.resolve("ZSTD_initDStream"));
        auto release=reinterpret_cast<size_t(*)(void*)>(zstd.resolve("ZSTD_freeDStream"));
        auto decode=reinterpret_cast<size_t(*)(void*,Buffer*,Buffer*)>(zstd.resolve("ZSTD_decompressStream"));
        auto failed=reinterpret_cast<unsigned(*)(size_t)>(zstd.resolve("ZSTD_isError"));
        if (!create || !init || !release || !decode || !failed) throw unpack;
        std::unique_ptr<void,decltype(release)> stream(create(),release);
        if (!stream || failed(init(stream.get()))) throw unpack;
        tar.start("/usr/bin/tar",{"-ixf","-","--no-same-owner","--strip-components=3","./opt/openfoam14"});
        if (!tar.waitForStarted()) throw unpack;
        QByteArray out(512*1024,Qt::Uninitialized);
        size_t more=1;
        while (left>0 && !cancelled()) {
            auto input=deb.read(qMin<qint64>(left,128*1024));
            if (input.isEmpty()) throw invalid;
            left-=input.size();
            Buffer from{input.data(),size_t(input.size()),0};
            while (from.pos<from.size && !cancelled()) {
                Buffer to{out.data(),size_t(out.size()),0};
                more=decode(stream.get(),&to,&from);
                if (failed(more) || tar.write(out.constData(),to.pos)!=qint64(to.pos)) throw unpack;
                while (tar.bytesToWrite()>1024*1024 && !cancelled())
                    if (!tar.waitForBytesWritten(3000)) throw unpack;
            }
        }
        tar.closeWriteChannel();
        if (more) throw unpack;
    }
#endif
    void run() override {
        try {
            if (!QDir().mkpath(base_)) throw storage;
            QLockFile lock(base_+"/install.lock");
            lock.setStaleLockTime(0);
            if (!lock.tryLock()) throw "另一个窗口正在安装仿真组件，请稍后重试。";
            const auto target=QDir(base_).filePath(QFileInfo(managedPath()).fileName());
            if (available(target)) { installed=target; return; }
            if (QFileInfo::exists(target)) throw "已有组件目录不完整，请检查后重试。";
            if (QStorageInfo(base_).bytesAvailable()<1024LL*1024*1024)
                throw "安装仿真组件需要至少 1 GiB 可用空间。";
            QTemporaryDir tmp(base_+"/install-XXXXXX");
            if (!tmp.isValid()) throw storage;
            QFile archive(tmp.filePath("download"));
            if (!archive.open(QIODevice::WriteOnly|QIODevice::NewOnly)) throw storage;
            fetch(archive);
            if (cancelled()) return;
            percent=101;
            const auto stage=tmp.filePath("runtime");
            if (!QDir().mkdir(stage)) throw storage;
            QProcess tar;
            tar.setWorkingDirectory(stage);
#ifdef Q_OS_LINUX
            extractLinux(tar,archive.fileName());
#else
            const auto system=QStandardPaths::findExecutable("tar.exe",{qEnvironmentVariable("SystemRoot")+"/System32"});
            if (system.isEmpty()) throw unpack;
            tar.start(system,{"-xf",archive.fileName()});
#endif
            waitChild(tar);
            if (cancelled()) return;
            if (!available(stage)) throw invalid;
#ifdef Q_OS_LINUX
            QProcess probe;
            probe.setWorkingDirectory(stage);
            probe.setProcessEnvironment(environment(stage,stage));
            probe.start(stage+'/'+platform()+"/bin/foamRun",{"-help"});
            try { waitChild(probe); }
            catch (const char*) { throw "当前系统无法运行此版本的 OpenFOAM 14。"; }
#endif
            if (cancelled()) return;
            if (!QDir().rename(stage,target)) throw storage;
            installed=target;
        } catch (const char* message) { if (!cancelled()) error=QString::fromUtf8(message); }
          catch (...) { error=storage; }
    }
};
}
