// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/openfoam_component.h"
#include <QCoreApplication>
#include <QTextStream>

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    using namespace fs::foam14;
    QTemporaryDir scratch(QDir::currentPath()+"/foam-XXXXXX");
    if (!scratch.isValid()) return 1;
    const auto base=scratch.path();
    const auto invalidFile=scratch.filePath("invalid.zip");
    QFile data(invalidFile);
    if (!data.open(QIODevice::WriteOnly) || !data.resize(bytes)) return 2;
    data.close();
    Installer bad(base);
    bad.offline=invalidFile;
    bad.start();
    bad.wait();
    if (bad.error!=Installer::invalid || !bad.installed.isEmpty()) return 3;
    QTextStream(stdout)<<"digest pass"<<Qt::endl;
    Installer cancel(base);
    cancel.offline=invalidFile;
    cancel.start();
    cancel.requestInterruption();
    cancel.wait();
    if (!cancel.error.isEmpty() || !cancel.installed.isEmpty()) return 4;
    if (!QFile::remove(invalidFile) || !QDir(base).isEmpty()) return 5;
    QTextStream(stdout)<<"cancel pass"<<Qt::endl;
    Installer real(base);
    real.offline=qEnvironmentVariable("FREESHIP_TEST_COMPONENT_ARCHIVE");
    real.start();
    real.wait();
    if (!available(real.installed)) {
        QTextStream(stderr)<<real.error<<" progress="<<real.percent.load()<<Qt::endl;
        return 6;
    }
    QTextStream(stdout)<<"install pass"<<Qt::endl;
    const auto root=project(real.installed).absolutePath();
    QProcess probe;
    probe.setWorkingDirectory(base);
    probe.setProcessEnvironment(environment(root,base));
    probe.start(root+'/'+platform()+"/bin/foamRun"+suffix,{"-help"});
    if (!probe.waitForFinished() || probe.exitCode() || probe.exitStatus()!=QProcess::NormalExit) {
        QTextStream(stderr)<<probe.readAllStandardError()<<Qt::endl;
        return 7;
    }
    QTextStream(stdout)<<"solver pass"<<Qt::endl;
    Installer reuse(base);
    reuse.offline=invalidFile;
    reuse.start();
    reuse.wait();
    if (reuse.installed!=real.installed) return 8;
    QTextStream(stdout)<<"reuse pass"<<Qt::endl;
}
