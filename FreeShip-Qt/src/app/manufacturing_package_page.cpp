// SPDX-License-Identifier: GPL-2.0-or-later
#include "manufacturing_package_page.h"
#include "studio_table.h"
#include "studio_ui.h"
#include "ui_language.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QVBoxLayout>

namespace {
struct Role { const char* label; const char* filename; bool required; };
constexpr std::array<Role,8> roles{{
    {"船模 FBM","hull.fbm",true},
    {"成品模 OBJ","finished-mold.obj",true},
    {"背架装配图 PDF","frame-assembly.pdf",true},
    {"背架材料清单 XLSX","frame-materials.xlsx",true},
    {"工序与质检记录 JSON","workshop-record.json",true},
    {"加工毛坯 OBJ","machining-blank.obj",false},
    {"模背横撑 DXF","support.dxf",false},
    {"质检交接表 XLSX","workshop-handoff.xlsx",false}
}};
constexpr int workshopRow = 4;
constexpr char manifestName[] = "fs26-manufacturing.json";
constexpr qint64 jsonLimit = 1024 * 1024;

QByteArray hashFile(const QString& path, QFile* destination = nullptr) {
    QFile input(path);
    if (!QFileInfo(path).isFile() || !input.open(QIODevice::ReadOnly) || input.size() <= 0)
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    for (;;) {
        const qint64 size = input.read(buffer.data(), buffer.size());
        if (size < 0) return {};
        if (size == 0) return hash.result();
        if (destination && destination->write(buffer.constData(), size) != size) return {};
        hash.addData(QByteArrayView(buffer.constData(), size));
    }
}

QJsonObject readJson(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > jsonLimit) return {};
    return QJsonDocument::fromJson(file.read(jsonLimit + 1)).object();
}

bool validRevision(const QString& revision) {
    static const QRegularExpression pattern(QStringLiteral("\\A[\\p{L}\\p{N}][\\p{L}\\p{N}_-]{0,39}\\z"));
    return pattern.match(revision).hasMatch();
}

QByteArray readHash(const QJsonValue& value) {
    const QByteArray hex = value.toString().toLatin1();
    const QByteArray sha = QByteArray::fromHex(hex);
    return sha.size() == 32 && sha.toHex() == hex ? sha : QByteArray{};
}

QString workshopRevision(const QString& path) {
    const auto record = readJson(path);
    if (record["format"] != "FreeShip26WorkshopRecord" || record["version"] != 1 ||
        !record["stages"].isObject()) return {};
    return record["drawing_revision"].toString();
}
}

ManufacturingPackagePage::ManufacturingPackagePage(QWidget* parent) : QWidget(parent) {
    setObjectName("StudioManufacturingPackagePage");
    auto* layout = new QVBoxLayout(this);
    auto* version = new QFormLayout;
    auto* label = new QLabel(this);
    bindUiText(label,"text","签发版次");
    revision_ = new QLineEdit(this);
    revision_->setObjectName("ManufacturingRevision");
    revision_->setMaxLength(40);
    label->setBuddy(revision_);
    version->addRow(label,revision_);
    layout->addLayout(version);

    table_ = new QTableWidget(int(roles.size()),3,this);
    table_->setObjectName("ManufacturingFiles");
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->verticalHeader()->hide();
    configureStudioResultTable(table_);
    table_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
    layout->addWidget(table_,1);
    auto* actions = new QHBoxLayout;
    auto button = [&](const char* id, const char* title, auto callback) {
        auto* control = new QPushButton(this);
        control->setObjectName(id);
        bindUiText(control,"text",title);
        connect(control,&QPushButton::clicked,this,callback);
        actions->addWidget(control);
        return control;
    };
    attach_ = button("ManufacturingAttach","关联文件",&ManufacturingPackagePage::chooseFile);
    remove_ = button("ManufacturingRemove","移除关联",[this] {
        const int row = table_->currentRow();
        if (row <= 0) return;
        files_[row] = {};
        refresh();
    });
    button("ManufacturingCheck","核对文件",&ManufacturingPackagePage::checkFiles);
    button("ManufacturingOpen","打开已签发包",&ManufacturingPackagePage::openPackage);
    actions->addStretch(1);
    issue_ = button("ManufacturingIssue","签发制造包",&ManufacturingPackagePage::issuePackage);
    layout->addLayout(actions);
    auto* hint = new QLabel(this);
    hint->setWordWrap(true);
    bindUiText(hint,"text","请关联当前版次的交付文件。签发时复制文件并保存校验值。质检记录中的图档版次须与签发版次一致。");
    layout->addWidget(hint);
    message_ = new QLabel(this);
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_->setMinimumHeight(message_->fontMetrics().lineSpacing()*2);
    layout->addWidget(message_);
    connect(table_,&QTableWidget::currentCellChanged,this,[this]{ refresh(); });
    connect(revision_,&QLineEdit::textChanged,this,[this]{ refresh(); });
    refreshLanguage();
}

void ManufacturingPackagePage::setSource(const QString& path, const QByteArray& sha, bool saved) {
    if (modelPath_ == path && modelSha_ == sha && saved_ == saved) return;
    if (modelPath_ != path || modelSha_ != sha) diskMatches_ = true;
    modelPath_ = path;
    modelSha_ = sha;
    saved_ = saved;
    refresh();
}

void ManufacturingPackagePage::refreshLanguage() {
    table_->setHorizontalHeaderLabels({uiText("交付项"),uiText("文件"),uiText("核对状态")});
    refresh();
}

void ManufacturingPackagePage::refresh() {
    const QString revision = revision_->text().trimmed();
    bool ready = saved_ && diskMatches_ && validRevision(revision);
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto& file = files_[row];
        const QString path = row == 0 && file.path.isEmpty() ? modelPath_ : file.path;
        const char* status = nullptr;
        if (row == 0 && file.path.isEmpty())
            status = !diskMatches_ ? "磁盘船模已变更" : saved_ ? "已保存" : "请先保存船模";
        else if (path.isEmpty()) status = roles[row].required ? "待关联" : "可选";
        else if (!file.matches) status = "文件已变更或缺失";
        else if (!saved_ || file.modelSha != modelSha_)
            status = row == 0 ? "与当前船模不同" : row == workshopRow || row == 7 ? "待复核版次" : "需重出";
        else if (row == workshopRow && file.revision != revision) status = "待复核版次";
        const std::array<QString,3> values{uiText(roles[row].label),QFileInfo(path).fileName(),
            uiText(status ? status : row == 0 ? "与当前船模一致" : "已关联")};
        for (int column = 0; column < int(values.size()); ++column) {
            auto* item = table_->item(row,column);
            if (!item) {
                item = new QTableWidgetItem;
                table_->setItem(row,column,item);
            }
            item->setText(values[column]);
            if (column == 1) item->setToolTip(path);
        }
        if (row > 0 && status && (roles[row].required || !path.isEmpty())) ready = false;
    }
    const int selected = table_->currentRow();
    attach_->setEnabled(saved_ && diskMatches_ && selected > 0);
    remove_->setEnabled(selected > 0 && !files_[selected].path.isEmpty());
    issue_->setEnabled(ready);
}

void ManufacturingPackagePage::showMessage(const QString& message) {
    message_->setText(message);
}

void ManufacturingPackagePage::chooseFile() {
    const int row = table_->currentRow();
    if (!saved_ || row <= 0) return;
    const auto sha = modelSha_;
    const auto model = modelPath_;
    const auto extension = QFileInfo(roles[row].filename).suffix();
    const QPointer self(this);
    const QString path = studioOpenFile(this,uiText("关联文件"),QFileInfo(model).absolutePath(),
        QStringLiteral("%1 (*.%2)").arg(extension.toUpper(),extension));
    if (!self || path.isEmpty() || !saved_ || modelPath_ != model || modelSha_ != sha) return;
    const auto hash = hashFile(path);
    const auto recordedRevision = row == workshopRow ? workshopRevision(path) : QString{};
    if (hash.isEmpty() || QFileInfo(path).suffix().compare(extension,Qt::CaseInsensitive) != 0 ||
        (row == workshopRow && recordedRevision.isEmpty())) {
        showMessage(uiText("无法关联此文件。请检查格式和质检记录中的图档版次。"));
        return;
    }
    files_[row] = {path,hash,sha,recordedRevision,true};
    showMessage({});
    refresh();
}

void ManufacturingPackagePage::checkFiles() {
    bool allMatch = true;
    for (auto& file : files_)
        if (!file.path.isEmpty()) {
            file.matches = hashFile(file.path) == file.sha;
            allMatch = file.matches && allMatch;
        }
    diskMatches_ = modelSha_.isEmpty() || hashFile(modelPath_) == modelSha_;
    showMessage(uiText(!diskMatches_ ? "当前船模与磁盘文件不一致。请重新打开或保存船模。" :
                       allMatch ? "已核对文件校验值。" : "有文件已变更或缺失，请查看表格。"));
    refresh();
}

void ManufacturingPackagePage::openPackage() {
    const QPointer self(this);
    const QString path = studioOpenFile(this,uiText("打开已签发包"),QFileInfo(modelPath_).absolutePath(),
        QStringLiteral("FS26 (%1)").arg(manifestName));
    if (!self || path.isEmpty()) return;
    const auto document = readJson(path);
    const auto revision = document["revision"].toString();
    const auto entries = document["files"].toObject();
    const auto source = readHash(entries[roles[0].filename]);
    if (document["format"] != "FreeShip26ManufacturingPackage" || document["version"] != 1 ||
        !validRevision(revision) || source.isEmpty()) {
        showMessage(uiText("无法读取制造包清单。"));
        return;
    }
    std::array<File,roles.size()> files;
    const QDir folder = QFileInfo(path).absoluteDir();
    for (size_t row = 0; row < roles.size(); ++row) {
        const auto hash = readHash(entries[roles[row].filename]);
        if (hash.isEmpty() && !roles[row].required && !entries.contains(roles[row].filename)) continue;
        if (hash.isEmpty()) {
            showMessage(uiText("无法读取制造包清单。"));
            return;
        }
        const auto file = folder.filePath(roles[row].filename);
        files[row] = {file,hash,source,row == workshopRow ? workshopRevision(file) : QString{},false};
    }
    files_ = std::move(files);
    revision_->setText(revision);
    checkFiles();
}

void ManufacturingPackagePage::issuePackage() {
    if (!issue_->isEnabled()) return;
    const auto model = modelPath_;
    const auto sha = modelSha_;
    const QString revision = revision_->text().trimmed();
    const QPointer self(this);
    const QString parent = studioChooseDirectory(this,uiText("选择制造包存放位置"),QFileInfo(model).absolutePath());
    if (!self || parent.isEmpty() || !saved_ || modelPath_ != model || modelSha_ != sha ||
        revision_->text().trimmed() != revision || !issue_->isEnabled()) return;
    QDir directory(parent);
    const auto folderName = QStringLiteral("FS26-%1").arg(revision);
    const auto destination = directory.filePath(folderName);
    if (QFileInfo::exists(destination)) {
        showMessage(uiText("此位置已有同版制造包。请选择新存放位置或版次。"));
        return;
    }
    QTemporaryDir stage(directory.filePath(".fs26-package-XXXXXX"));
    if (!stage.isValid()) {
        showMessage(uiText("无法在所选位置创建制造包。"));
        return;
    }
    const QDir staging(stage.path());
    QJsonObject entries;
    for (size_t row = 0; row < roles.size(); ++row) {
        const auto& file = files_[row];
        const auto path = row == 0 ? model : file.path;
        if (path.isEmpty()) continue;
        const auto expected = row == 0 ? sha : file.sha;
        QFile copy(staging.filePath(roles[row].filename));
        if (!copy.open(QIODevice::WriteOnly) || hashFile(path,&copy) != expected || !copy.flush()) {
            checkFiles();
            showMessage(QString(uiText("无法复制 %1。请核对文件与存放位置。")).arg(uiText(roles[row].label)));
            return;
        }
        copy.close();
        if (row == workshopRow && workshopRevision(copy.fileName()) != revision) {
            showMessage(uiText("质检记录中的图档版次与签发版次不一致。"));
            return;
        }
        entries.insert(roles[row].filename,QString::fromLatin1(expected.toHex()));
    }
    const QJsonObject document{{"format","FreeShip26ManufacturingPackage"},{"version",1},
        {"revision",revision},{"issued_utc",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"association","user_selected"},{"files",entries}};
    QSaveFile manifest(staging.filePath(manifestName));
    const auto data = QJsonDocument(document).toJson();
    if (!manifest.open(QIODevice::WriteOnly) || manifest.write(data) != data.size() ||
        !manifest.commit() || QFileInfo::exists(destination) ||
        !directory.rename(QFileInfo(stage.path()).fileName(),folderName)) {
        showMessage(uiText("无法完成签发。请核对存放位置和版次。"));
        return;
    }
    stage.setAutoRemove(false);
    showMessage(QString(uiText("已签发制造包至 %1")).arg(QDir::toNativeSeparators(destination)));
}
