// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/model_session.h"
#include "core/openfoam_run.h"

#include <QApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <functional>
#include <limits>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

QJsonObject readStatus(const QString& directory) {
    QFile file(directory + "/run.json");
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

void waitUntil(const std::function<bool()>& done) {
    if (done()) return;
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (done()) loop.quit(); });
    poll.start(25);
    QTimer::singleShot(180000, &loop, &QEventLoop::quit);
    loop.exec();
    check(done(), "Production session or OpenFOAM case timed out.");
}

void load(ModelSession& session, const QString& model) {
    check(session.load(model), "FS26 rejected the load request.");
    waitUntil([&] { return !session.busy(); });
    check(session.ready(), "FS26 did not load the test model.");
}

}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.size() != 5) return 3;
    QJsonObject report;
    const auto openFoamInstallation = arguments[1];
    const auto hull = arguments[2];
    const auto openBox = arguments[3];
    const QDir output(arguments[4]);
    try {
        ModelSession session;
        QString error;
        session.onError = [&](const QString& message) {
            error = message;
            qWarning().noquote() << message;
        };
        QObject owner;
        load(session, hull);
        const auto model = session.model();
        QSet<fs::EntityId> layers;
        for (const auto& face : model->faces) layers.insert(face.layer);
        const fs::OpenFoamRequest input{openFoamInstallation, output.absolutePath(), layers, 5,
            model->draft * (model->units == "imperial" ? 0.3048 : 1), 0.5, 0.025};

        const auto initialCaseCount = output.entryList(QDir::Dirs | QDir::NoDotAndDotDot).size();
        const auto expectInvalid = [&](const fs::OpenFoamRequest& bad) {
            bool rejected = false;
            fs::OpenFoamRun* unexpected = nullptr;
            try { unexpected = session.startOpenFoam(bad, owner); }
            catch (const std::exception&) { rejected = true; }
            if (unexpected) {
                unexpected->cancel();
                unexpected->wait();
            }
            check(rejected, "Invalid OpenFOAM request reached a worker.");
            check(output.entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == initialCaseCount,
                "A rejected OpenFOAM request created a case directory.");
        };
        auto invalid = input;
        invalid.flowModel = "unsupported";
        expectInvalid(invalid);
        invalid = input;
        invalid.waterKinematicViscosity = 0;
        expectInvalid(invalid);
        invalid.waterKinematicViscosity = std::numeric_limits<double>::quiet_NaN();
        expectInvalid(invalid);
        invalid = input;
        invalid.flowModel = "kOmegaSST";
        invalid.turbulentKineticEnergy = 0;
        expectInvalid(invalid);
        invalid.turbulentKineticEnergy = input.turbulentKineticEnergy;
        invalid.specificDissipationRate = -1;
        expectInvalid(invalid);
        invalid.specificDissipationRate = input.specificDissipationRate;
        invalid.turbulentKinematicViscosity = std::numeric_limits<double>::infinity();
        expectInvalid(invalid);
        invalid = input;
        invalid.adaptiveTimeStep = true;
        invalid.maxTimeStepSeconds = input.timeStepSeconds / 2;
        expectInvalid(invalid);
        invalid.maxTimeStepSeconds = input.timeStepSeconds;
        invalid.maxCourant = 0;
        expectInvalid(invalid);
        report["invalid_requests_checked"] = 8;

        auto first = session.startOpenFoam(input, owner);
        auto repeatInput = input;
        const QString repeatFolder = QStringLiteral("复跑 工况");
        check(output.mkdir(repeatFolder), "Cannot create the Unicode case parent.");
        repeatInput.outputDirectory = output.filePath(repeatFolder);
        auto repeat = session.startOpenFoam(repeatInput, owner);
        auto longInput = input;
        longInput.endTimeSeconds = 200;
        auto cancelled = session.startOpenFoam(longInput, owner);
        report["first"] = first->directory();
        report["repeat"] = repeat->directory();
        report["cancelled"] = cancelled->directory();

        load(session, openBox);
        check(session.model()->documentId != model->documentId, "Opening a second model did not change the document.");
        auto openInput = input;
        check(!session.model()->faces.isEmpty(), "Validation fixture has no hull faces.");
        openInput.layerIds = {session.model()->faces.front().layer};
        auto failed = session.startOpenFoam(openInput, owner);
        report["failed"] = failed->directory();

        qint64 cancelledPid = 0;
        waitUntil([&] {
            if (cancelled->isFinished() || cancelledPid) return true;
            const auto status = readStatus(cancelled->directory());
            if (status["stage"] == "solve" && status["worker_pid"].toDouble() > 0) {
                cancelledPid = status["worker_pid"].toInteger();
                cancelled->cancel();
                return true;
            }
            return false;
        });
        check(cancelledPid > 0, "Solver exited before the cancellation probe observed a live process.");
        waitUntil([&] { return first->isFinished() && repeat->isFinished() && failed->isFinished() && cancelled->isFinished(); });
        report["observed_cancelled_pid"] = double(cancelledPid);
#ifdef Q_OS_WIN
        if (auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(cancelledPid))) {
            DWORD exitCode = STILL_ACTIVE;
            const bool exited = GetExitCodeProcess(handle, &exitCode) && exitCode != STILL_ACTIVE;
            CloseHandle(handle);
            check(exited, "Cancelled OpenFOAM process is still active.");
        }
#endif
        check(error.isEmpty(), "The live FS26 document session reported an error.");
        report["initial_document_id"] = model->documentId;
        report["later_document_id"] = session.model()->documentId;
    } catch (const std::exception& error) {
        report["probe_error"] = QString::fromUtf8(error.what());
    }
    QFile evidence(output.filePath("probe.json"));
    if (!evidence.open(QIODevice::WriteOnly) || evidence.write(QJsonDocument(report).toJson()) < 0) return 3;
    return report.contains("probe_error") ? 2 : 0;
}
