#include "ui_controls.h"
#include "ElaMenu.h"
#include "ElaAppBar.h"
#include "main_window.h"
#include "lane_editing.h"
#include "signal_style_dialog.h"
#include <QScreen>

#include "wave/export.h"
#include "wave/integration.h"
#include "wave/project_io.h"
#include "wave/validation.h"
#include "wave_canvas.h"
#include "waveform_theme.h"
#include "quick_waveform.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCheckBox>
#include <QColor>
#include <QCryptographicHash>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QFocusEvent>
#include <QFrame>
#include <QFileInfo>
#include <QJsonDocument>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QKeyEvent>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QResizeEvent>
#include <QSettings>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTreeWidgetItemIterator>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QValidator>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace wave {
namespace {

constexpr qsizetype maximumRecentProjects = 5;
constexpr int ScenarioLocationMemoryDelayMs = 400;
constexpr int AutosaveDebounceMs = 1'500;
constexpr int ExternalProjectDebounceMs = 180;
constexpr int ExternalProjectRetryMs = 200;
constexpr int ExternalProjectHighlightMs = 1'800;

void setSemanticProperty(
    QWidget* widget,
    const char* property,
    const QString& value)
{
    if (!widget || widget->property(property).toString() == value) return;
    widget->setProperty(property, value);
    if (widget->style()) {
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }
    widget->update();
}

void setSemanticState(QWidget* widget, const QString& state)
{
    setSemanticProperty(widget, "waveState", state);
}

std::optional<std::string> promptNewGroupName(
    QWidget* parent,
    const Scenario& scenario,
    const QString& title,
    const QString& description,
    const std::string_view defaultName)
{
    ui::Dialog dialog(parent);
    dialog.setObjectName(QStringLiteral("GroupNameDialog"));
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(380);
    dialog.setAccessibleName(title);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);
    auto* prompt = ui::text(description, &dialog);
    prompt->setObjectName(QStringLiteral("GroupNamePromptLabel"));
    prompt->setWordWrap(true);
    layout->addWidget(prompt);

    auto* name = ui::lineEdit(
        QString::fromStdString(std::string(defaultName)),
        &dialog);
    name->setObjectName(QStringLiteral("GroupNameEdit"));
    name->setAccessibleName(QObject::tr("Group name"));
    name->setPlaceholderText(QObject::tr("Group name"));
    name->setMaxLength(128);
    layout->addWidget(name);

    auto* error = new QLabel(&dialog);
    error->setObjectName(QStringLiteral("GroupNameErrorLabel"));
    error->setAccessibleName(QObject::tr("Group name validation"));
    error->setMinimumHeight(error->fontMetrics().height());
    error->setProperty("waveState", QStringLiteral("error"));
    layout->addWidget(error);

    auto* buttons = ui::buttonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
        &dialog);
    buttons->setObjectName(QStringLiteral("GroupNameButtonBox"));
    layout->addWidget(buttons);
    auto* accept = buttons->button(QDialogButtonBox::Ok);
    accept->setText(QObject::tr("Create"));
    accept->setDefault(true);

    const auto validate = [&scenario, name, error, accept] {
        const auto candidate = name->text().trimmed();
        if (candidate.isEmpty()) {
            error->setText(QObject::tr("Enter a group name."));
            accept->setEnabled(false);
            return;
        }
        const auto duplicate = std::any_of(
            scenario.lanes.begin(),
            scenario.lanes.end(),
            [&candidate](const Lane& lane) {
                return QString::compare(
                           candidate,
                           QString::fromStdString(lane.name),
                           Qt::CaseInsensitive)
                    == 0;
            });
        error->setText(
            duplicate
                ? QObject::tr("A signal or group already uses this name.")
                : QString{});
        accept->setEnabled(!duplicate);
    };
    QObject::connect(
        name,
        &QLineEdit::textChanged,
        &dialog,
        [validate] { validate(); });
    QObject::connect(
        buttons,
        &QDialogButtonBox::accepted,
        &dialog,
        &QDialog::accept);
    QObject::connect(
        buttons,
        &QDialogButtonBox::rejected,
        &dialog,
        &QDialog::reject);
    validate();
    name->selectAll();
    name->setFocus(Qt::OtherFocusReason);

    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return name->text().trimmed().toStdString();
}

QString actionText(const EventAction action)
{
    const auto text = toString(action);
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

QString severityText(const Severity severity)
{
    const auto text = toString(severity);
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}


std::optional<Tick> parseDelayText(
    QString text,
    const TimeBase& timeBase,
    const ClockDomain* clock,
    QString& error)
{
    text = text.trimmed().toLower();
    const QRegularExpression cycleExpression(
        QStringLiteral(R"(^(-?\d+)\s*cycles?$)"));
    const auto match = cycleExpression.match(text);
    if (match.hasMatch()) {
        if (!clock) {
            error = QObject::tr("A cycle delay requires a clock domain.");
            return std::nullopt;
        }
        bool valid = false;
        const auto cycles = match.captured(1).toLongLong(&valid);
        if (!valid || cycles < 0
            || (cycles > 0 && clock->period > std::numeric_limits<Tick>::max() / cycles)) {
            error = QObject::tr("Cycle delay is outside the integer tick range.");
            return std::nullopt;
        }
        return cycles * clock->period;
    }
    std::optional<std::int64_t> unusedCycle;
    return parseTimeText(text, timeBase, nullptr, unusedCycle, error);
}

std::optional<Tick> parseRangeWidthText(
    QString text,
    const TimeBase& timeBase,
    const ClockDomain* clock,
    std::optional<std::int64_t>& cycles,
    QString& error)
{
    text = text.trimmed().toLower();
    const QRegularExpression cycleExpression(
        QStringLiteral(R"(^(?:cycle\s+(\d+)|(\d+)\s*cycles?)$)"));
    const auto cycleMatch = cycleExpression.match(text);
    if (cycleMatch.hasMatch()) {
        if (!clock) {
            error = QObject::tr("A cycle-based width requires a clock domain.");
            return std::nullopt;
        }
        bool valid = false;
        const auto countText = cycleMatch.captured(1).isEmpty()
            ? cycleMatch.captured(2)
            : cycleMatch.captured(1);
        const auto count = countText.toLongLong(&valid);
        if (!valid || count < 0 || clock->period <= 0
            || (count > 0
                && clock->period > std::numeric_limits<Tick>::max() / count)) {
            error = QObject::tr("Cycle width is outside the integer tick range.");
            return std::nullopt;
        }
        cycles = count;
        return count * clock->period;
    }

    cycles.reset();
    std::optional<std::int64_t> unusedCycle;
    return parseTimeText(text, timeBase, nullptr, unusedCycle, error);
}

std::optional<ExportOptions> requestExportOptions(
    QWidget* parent,
    const Project& project,
    const Scenario& scenario,
    const std::optional<std::pair<Tick, Tick>>& selection)
{
    ui::Dialog dialog(parent);
    dialog.setObjectName(QStringLiteral("ExportOptionsDialog"));
    dialog.setWindowTitle(QObject::tr("Export SVG and PNG"));
    auto* layout = new ui::FormLayout(&dialog);
    auto* scope = ui::comboBox();
    scope->setObjectName(QStringLiteral("ExportScopeCombo"));
    scope->addItem(QObject::tr("Full scenario"), QStringLiteral("full"));
    scope->addItem(QObject::tr("Current selection"), QStringLiteral("selection"));
    scope->addItem(QObject::tr("Specified time range"), QStringLiteral("range"));
    if (!selection || selection->second <= selection->first) {
        scope->setItemData(1, 0, Qt::UserRole - 1);
    }
    auto* start = ui::lineEdit(QString::fromStdString(formatTick(0, project.timeBase)));
    start->setObjectName(QStringLiteral("ExportStartEdit"));
    auto* end = ui::lineEdit(
        QString::fromStdString(formatTick(scenario.duration, project.timeBase)));
    end->setObjectName(QStringLiteral("ExportEndEdit"));
    auto* width = ui::spinBox();
    width->setObjectName(QStringLiteral("ExportLogicalWidthSpin"));
    width->setRange(640, 8000);
    width->setValue(1600);
    auto* dpi = ui::spinBox();
    dpi->setObjectName(QStringLiteral("ExportPngDpiSpin"));
    dpi->setRange(72, 600);
    dpi->setValue(192);
    auto* relations = ui::checkBox(QObject::tr("Include relations"));
    relations->setObjectName(QStringLiteral("ExportRelationsCheck"));
    relations->setChecked(true);
    auto* markers = ui::checkBox(QObject::tr("Include markers"));
    markers->setObjectName(QStringLiteral("ExportMarkersCheck"));
    markers->setChecked(true);
    auto* annotations = ui::checkBox(QObject::tr("Include annotations"));
    annotations->setObjectName(QStringLiteral("ExportAnnotationsCheck"));
    annotations->setChecked(true);
    layout->addRow(QObject::tr("Scope"), scope);
    layout->addRow(QObject::tr("Start"), start);
    layout->addRow(QObject::tr("End"), end);
    layout->addRow(QObject::tr("Logical width"), width);
    layout->addRow(QObject::tr("PNG DPI"), dpi);
    layout->addRow(relations);
    layout->addRow(markers);
    layout->addRow(annotations);
    auto* error = new QLabel;
    error->setObjectName(QStringLiteral("ExportOptionsError"));
    error->setWordWrap(true);
    error->setProperty("waveState", QStringLiteral("error"));
    error->hide();
    layout->addRow(error);
    auto* buttons = ui::buttonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto updateRangeFields = [=] {
        const auto rangeMode = scope->currentData().toString() == QStringLiteral("range");
        start->setEnabled(rangeMode);
        end->setEnabled(rangeMode);
    };
    QObject::connect(scope, &QComboBox::currentIndexChanged, &dialog, [=](int) {
        error->hide();
        updateRangeFields();
    });
    QObject::connect(start, &QLineEdit::textEdited, error, &QWidget::hide);
    QObject::connect(end, &QLineEdit::textEdited, error, &QWidget::hide);
    updateRangeFields();

    std::optional<ExportOptions> acceptedOptions;
    const auto showError = [error](const QString& message, QWidget* field) {
        error->setText(message);
        error->show();
        if (!field) return;
        field->setFocus(Qt::OtherFocusReason);
        if (auto* edit = qobject_cast<QLineEdit*>(field)) edit->selectAll();
    };
    QObject::connect(
        buttons,
        &QDialogButtonBox::accepted,
        &dialog,
        [&] {
            ExportOptions options;
            options.width = width->value();
            options.pngDpi = dpi->value();
            options.includeRelations = relations->isChecked();
            options.includeMarkers = markers->isChecked();
            options.includeAnnotations = annotations->isChecked();

            const auto mode = scope->currentData().toString();
            if (mode == QStringLiteral("selection")) {
                if (!selection || selection->second <= selection->first) {
                    showError(
                        QObject::tr("No non-empty time selection exists."),
                        scope);
                    return;
                }
                options.start = selection->first;
                options.end = selection->second;
            } else if (mode == QStringLiteral("range")) {
                QString parseError;
                std::optional<std::int64_t> unusedCycle;
                const auto parsedStart = parseTimeText(
                    start->text(),
                    project.timeBase,
                    nullptr,
                    unusedCycle,
                    parseError);
                if (!parsedStart) {
                    showError(
                        parseError.isEmpty()
                            ? QObject::tr("Enter a valid export start time.")
                            : parseError,
                        start);
                    return;
                }
                parseError.clear();
                unusedCycle.reset();
                const auto parsedEnd = parseTimeText(
                    end->text(),
                    project.timeBase,
                    nullptr,
                    unusedCycle,
                    parseError);
                if (!parsedEnd) {
                    showError(
                        parseError.isEmpty()
                            ? QObject::tr("Enter a valid export end time.")
                            : parseError,
                        end);
                    return;
                }
                if (*parsedEnd <= *parsedStart) {
                    showError(
                        QObject::tr("Export end must be greater than start."),
                        end);
                    return;
                }
                options.start = *parsedStart;
                options.end = *parsedEnd;
            }

            acceptedOptions = std::move(options);
            error->hide();
            dialog.accept();
        });

    if (dialog.exec() != QDialog::Accepted || !acceptedOptions) {
        return std::nullopt;
    }
    return acceptedOptions;
}

QString normalizedProjectPath(const QString& path)
{
    return path.isEmpty()
        ? QString{}
        : QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool sameProjectPath(const QString& left, const QString& right)
{
    const auto normalizedLeft = normalizedProjectPath(left);
    const auto normalizedRight = normalizedProjectPath(right);
    return !normalizedLeft.isEmpty()
        && !normalizedRight.isEmpty()
        && QString::compare(normalizedLeft, normalizedRight, Qt::CaseInsensitive) == 0;
}

std::optional<QString> droppedProjectPath(const QMimeData* mimeData)
{
    if (!mimeData || !mimeData->hasUrls()) return std::nullopt;
    const auto urls = mimeData->urls();
    if (urls.size() != 1 || !urls.front().isLocalFile()) return std::nullopt;

    const auto path = normalizedProjectPath(urls.front().toLocalFile());
    const auto lowerPath = path.toLower();
    if (!QFileInfo(path).isFile()
        || (!lowerPath.endsWith(QStringLiteral(".json"))
            && !lowerPath.endsWith(QStringLiteral(".autosave")))) {
        return std::nullopt;
    }
    return path;
}

QStringList storedRecentProjectPaths()
{
    const auto stored = QSettings{}.value(
        QStringLiteral("files/recentProjects")).toStringList();
    QStringList result;
    for (const auto& rawPath : stored) {
        const auto path = normalizedProjectPath(rawPath);
        if (path.isEmpty()) continue;
        const auto duplicate = std::any_of(
            result.cbegin(),
            result.cend(),
            [&path](const QString& existing) {
                return sameProjectPath(existing, path);
            });
        if (!duplicate) result.push_back(path);
        if (result.size() == maximumRecentProjects) break;
    }
    return result;
}

void storeRecentProjectPaths(const QStringList& paths)
{
    QSettings settings;
    settings.setValue(QStringLiteral("files/recentProjects"), paths);
}

QString scopedUntitledRecoveryPath(const QString& scope)
{
    const QFileInfo normal(untitledRecoveryPath());
    return scope.isEmpty() ? normal.filePath() : normal.absoluteDir().filePath(
        QStringLiteral("deskgrid/") + scope + QLatin1Char('/') + normal.fileName());
}

QString autosavePathForProject(const QString& projectPath, const QString& scope)
{
    if (scope.isEmpty()) return projectPath.isEmpty() ? untitledRecoveryPath() : projectPath + QStringLiteral(".autosave");
    if (!isDeskGridNodeKey(scope)) return {};
    if (projectPath.isEmpty()) return scopedUntitledRecoveryPath(scope);
    const QFileInfo requested(projectPath);
    const auto canonical = requested.canonicalFilePath();
    const QFileInfo physical(canonical.isEmpty() ? requested.absoluteFilePath() : canonical);
    return physical.absoluteDir().filePath(QStringLiteral(".tickx-recovery/") + scope
        + QLatin1Char('/') + physical.fileName() + QStringLiteral(".autosave"));
}

struct SnapshotOrigin {
    QString projectPath;
    QString scope;
};

constexpr auto recoveryBaseKey = "_tickxDeskGridRecoveryV2";

QJsonObject recoveryRecord(const Project& snapshot, const QString& scope)
{
    const auto field = snapshot.extensions.find(recoveryBaseKey);
    if (field == snapshot.extensions.end()) return {};
    const auto record = QJsonDocument::fromJson(QByteArray::fromStdString(field->second)).object();
    return record.value("node") == scope && record.value("base").isString() ? record : QJsonObject{};
}

SnapshotOrigin snapshotOrigin(const QString& loadedPath)
{
    if (sameProjectPath(loadedPath, untitledRecoveryPath())) return {};
    const QFileInfo snapshot(loadedPath);
    auto directory = snapshot.absoluteDir();
    const auto scope = directory.dirName();
    const auto suffix = QStringLiteral(".autosave");
    if (isDeskGridNodeKey(scope)) {
        if (sameProjectPath(loadedPath, scopedUntitledRecoveryPath(scope))) return {{}, scope};
        if (directory.cdUp() && directory.dirName() == QStringLiteral(".tickx-recovery") && directory.cdUp())
            return {directory.filePath(snapshot.fileName().chopped(suffix.size())), scope};
    }
    return {loadedPath.chopped(suffix.size()), {}};
}




void selectLaneItem(QTreeWidget* tree, const QString& laneId)
{
    if (!tree || laneId.isEmpty()) return;
    QSignalBlocker blocker(tree);
    for (QTreeWidgetItemIterator iterator(tree); *iterator; ++iterator) {
        if ((*iterator)->data(0, Qt::UserRole).toString() == laneId) {
            tree->setCurrentItem(*iterator);
            tree->scrollToItem(*iterator);
            return;
        }
    }
}

} // namespace

MainWindow::ProjectFileRevision MainWindow::projectFileRevision(
    const QString& path,
    QByteArray* contents)
{
    ProjectFileRevision revision;
    if (contents) contents->clear();
    if (path.isEmpty() || !QFileInfo::exists(path)) return revision;

    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        revision.state = ProjectFileRevision::State::Unreadable;
        return revision;
    }
    auto snapshot = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        revision.state = ProjectFileRevision::State::Unreadable;
        return revision;
    }
    revision.state = ProjectFileRevision::State::Present;
    revision.sha256 = QCryptographicHash::hash(
        snapshot,
        QCryptographicHash::Sha256);
    if (contents) *contents = std::move(snapshot);
    return revision;
}

bool MainWindow::sameProjectFileRevision(
    const ProjectFileRevision& left,
    const ProjectFileRevision& right) noexcept
{
    return left.state == right.state
        && (left.state != ProjectFileRevision::State::Present
            || left.sha256 == right.sha256);
}

void MainWindow::addRecoveryBaseRevision(Project& snapshot) const
{
    if (projectFile_.isEmpty() && recoveryScope_.isEmpty()) return;
    const auto& revision = loadedProjectRevision_;
    const auto base = revision.state == ProjectFileRevision::State::Present ? QString::fromLatin1(revision.sha256.toHex())
        : revision.state == ProjectFileRevision::State::Missing ? QStringLiteral("missing") : QStringLiteral("unreadable");
    QJsonObject record{{"node", recoveryScope_}, {"base", base}};
    const auto original = snapshot.extensions.find(recoveryBaseKey);
    if (original != snapshot.extensions.end()) record.insert("original", QString::fromStdString(original->second));
    snapshot.extensions[recoveryBaseKey] = QJsonDocument(record).toJson(QJsonDocument::Compact).toStdString();
}

MainWindow::ProjectFileRevision MainWindow::readRecoveryBaseRevision(Project& snapshot) const
{
    // Older drafts have no verified baseline. Saving over an existing file requires a choice.
    const ProjectFileRevision unknown{ProjectFileRevision::State::Unreadable, {}};
    const auto record = recoveryRecord(snapshot, recoveryScope_);
    if (record.isEmpty()) return unknown;
    if (record.value("original").isString()) snapshot.extensions[recoveryBaseKey] = record.value("original").toString().toStdString();
    else snapshot.extensions.erase(recoveryBaseKey);
    const auto base = record.value("base").toString();
    if (base == QStringLiteral("missing")) return {};
    if (!isDeskGridNodeKey(base)) return unknown;
    return {ProjectFileRevision::State::Present, QByteArray::fromHex(base.toLatin1())};
}

MainWindow::ExternalProjectChangeSummary
MainWindow::summarizeExternalProjectChange(
    const Project& before,
    const Project& after)
{
    ExternalProjectChangeSummary summary;
    const auto scenarioById = [](const Project& project, const std::string& id)
        -> const Scenario* {
        if (id.empty()) return nullptr;
        const Scenario* match = nullptr;
        for (const auto& scenario : project.scenarios) {
            if (scenario.id != id) continue;
            if (match) return nullptr;
            match = &scenario;
        }
        return match;
    };
    const auto laneIndex = [](const Scenario& scenario, const std::string& id)
        -> std::optional<std::size_t> {
        for (std::size_t index = 0; index < scenario.lanes.size(); ++index) {
            if (scenario.lanes.at(index).id == id) return index;
        }
        return std::nullopt;
    };
    const auto rememberHighlight = [&summary](const std::string& laneId) {
        const auto id = QString::fromStdString(laneId);
        if (!id.isEmpty() && !summary.highlightedLaneIds.contains(id)) {
            summary.highlightedLaneIds.push_back(id);
        }
    };

    for (const auto& beforeScenario : before.scenarios) {
        const auto* afterScenario = scenarioById(after, beforeScenario.id);
        if (!afterScenario) {
            summary.removedLaneCount += static_cast<int>(
                beforeScenario.lanes.size());
            continue;
        }
        for (std::size_t beforeIndex = 0;
             beforeIndex < beforeScenario.lanes.size();
             ++beforeIndex) {
            const auto& lane = beforeScenario.lanes.at(beforeIndex);
            const auto afterIndex = laneIndex(*afterScenario, lane.id);
            if (!afterIndex) {
                ++summary.removedLaneCount;
                continue;
            }
            if (afterScenario->lanes.at(*afterIndex) != lane) {
                ++summary.changedLaneCount;
                rememberHighlight(lane.id);
            }
        }
    }
    for (const auto& afterScenario : after.scenarios) {
        const auto* beforeScenario = scenarioById(before, afterScenario.id);
        if (!beforeScenario) {
            summary.addedLaneCount += static_cast<int>(
                afterScenario.lanes.size());
            for (const auto& lane : afterScenario.lanes) {
                rememberHighlight(lane.id);
            }
            continue;
        }
        for (const auto& lane : afterScenario.lanes) {
            if (laneIndex(*beforeScenario, lane.id)) continue;
            ++summary.addedLaneCount;
            rememberHighlight(lane.id);
        }
    }
    summary.operationCount = summary.addedLaneCount
        + summary.changedLaneCount
        + summary.removedLaneCount;
    if (summary.operationCount == 0 && before != after) {
        summary.operationCount = 1;
    }
    return summary;
}

QString MainWindow::externalProjectUpdateSummary(
    const ExternalProjectChangeSummary& summary) const
{
    return tr("External/CLI update · %1 operation(s) · Lane +%2 ~%3 -%4")
        .arg(summary.operationCount)
        .arg(summary.addedLaneCount)
        .arg(summary.changedLaneCount)
        .arg(summary.removedLaneCount);
}

void MainWindow::initializeProjectFileMonitoring()
{
    projectFileWatcher_ = new QFileSystemWatcher(this);
    projectFileWatcher_->setObjectName(QStringLiteral("ProjectFileWatcher"));
    connect(
        projectFileWatcher_,
        &QFileSystemWatcher::fileChanged,
        this,
        &MainWindow::scheduleExternalProjectInspection);
    connect(
        projectFileWatcher_,
        &QFileSystemWatcher::directoryChanged,
        this,
        &MainWindow::scheduleExternalProjectInspection);

    projectFileDebounceTimer_ = new QTimer(this);
    projectFileDebounceTimer_->setObjectName(
        QStringLiteral("ProjectFileDebounceTimer"));
    projectFileDebounceTimer_->setSingleShot(true);
    projectFileDebounceTimer_->setInterval(ExternalProjectDebounceMs);
    connect(
        projectFileDebounceTimer_,
        &QTimer::timeout,
        this,
        &MainWindow::inspectExternalProjectFile);

    pendingExternalRetryTimer_ = new QTimer(this);
    pendingExternalRetryTimer_->setObjectName(
        QStringLiteral("PendingExternalProjectRetryTimer"));
    pendingExternalRetryTimer_->setSingleShot(true);
    pendingExternalRetryTimer_->setInterval(ExternalProjectRetryMs);
    connect(
        pendingExternalRetryTimer_,
        &QTimer::timeout,
        this,
        &MainWindow::tryApplyPendingExternalProjectUpdate);

    externalProjectConflictBar_ = new QFrame(centralWidget());
    externalProjectConflictBar_->setObjectName(
        QStringLiteral("ExternalProjectConflictBar"));
    externalProjectConflictBar_->setFrameShape(QFrame::StyledPanel);
    externalProjectConflictBar_->setProperty(
        "waveNotice", QStringLiteral("warning"));
    auto* conflictLayout = new QHBoxLayout(externalProjectConflictBar_);
    conflictLayout->setContentsMargins(8, 4, 4, 4);
    conflictLayout->setSpacing(4);
    externalProjectConflictLabel_ = new QLabel(externalProjectConflictBar_);
    externalProjectConflictLabel_->setObjectName(
        QStringLiteral("ExternalProjectConflictLabel"));
    externalProjectConflictLabel_->setSizePolicy(
        QSizePolicy::Expanding,
        QSizePolicy::Preferred);
    conflictLayout->addWidget(externalProjectConflictLabel_, 1);
    externalProjectReloadButton_ = ui::button(
        tr("Reload"), externalProjectConflictBar_);
    externalProjectReloadButton_->setObjectName(
        QStringLiteral("ExternalProjectReloadButton"));
    externalProjectReloadButton_->setProperty(
        "waveRole", QStringLiteral("primary"));
    externalProjectReloadButton_->setProperty(
        "waveDensity", QStringLiteral("compact"));
    externalProjectKeepButton_ = ui::button(
        tr("Keep"), externalProjectConflictBar_);
    externalProjectKeepButton_->setObjectName(
        QStringLiteral("ExternalProjectKeepButton"));
    externalProjectKeepButton_->setProperty(
        "waveDensity", QStringLiteral("compact"));
    externalProjectSaveAsButton_ = ui::button(
        tr("Save As…"), externalProjectConflictBar_);
    externalProjectSaveAsButton_->setObjectName(
        QStringLiteral("ExternalProjectSaveAsButton"));
    externalProjectSaveAsButton_->setProperty(
        "waveDensity", QStringLiteral("compact"));
    conflictLayout->addWidget(externalProjectReloadButton_);
    conflictLayout->addWidget(externalProjectKeepButton_);
    conflictLayout->addWidget(externalProjectSaveAsButton_);
    connect(
        externalProjectReloadButton_,
        &QPushButton::clicked,
        this,
        &MainWindow::reloadExternalProjectVersion);
    connect(
        externalProjectKeepButton_,
        &QPushButton::clicked,
        this,
        &MainWindow::keepCurrentProjectVersion);
    connect(
        externalProjectSaveAsButton_,
        &QPushButton::clicked,
        this,
        &MainWindow::saveProjectAs);
    if (auto* layout = qobject_cast<QVBoxLayout*>(centralWidget()->layout()))
        layout->insertWidget(0, externalProjectConflictBar_);
    externalProjectConflictBar_->hide();
    resetProjectFileMonitoring();
}

void MainWindow::configureProjectFileWatcher()
{
    if (!projectFileWatcher_) return;
    ++projectFileWatchGeneration_;
    const auto watchedFiles = projectFileWatcher_->files();
    if (!watchedFiles.isEmpty()) {
        static_cast<void>(projectFileWatcher_->removePaths(watchedFiles));
    }
    const auto watchedDirectories = projectFileWatcher_->directories();
    if (!watchedDirectories.isEmpty()) {
        static_cast<void>(
            projectFileWatcher_->removePaths(watchedDirectories));
    }

    const auto path = normalizedProjectPath(projectFile_);
    const auto directory = path.isEmpty()
        ? QString{}
        : QFileInfo(path).absoluteDir().absolutePath();
    if (!directory.isEmpty() && QFileInfo(directory).isDir()) {
        static_cast<void>(projectFileWatcher_->addPath(directory));
    }
    if (!path.isEmpty() && QFileInfo(path).isFile()) {
        static_cast<void>(projectFileWatcher_->addPath(path));
    }
    setProperty("wavewidgets.watchedProjectFile", path);
    setProperty("wavewidgets.watchedProjectDirectory", directory);
    setProperty(
        "wavewidgets.projectWatchGeneration",
        QVariant::fromValue<qulonglong>(projectFileWatchGeneration_));
}

void MainWindow::resetProjectFileMonitoring()
{
    if (projectFileDebounceTimer_) projectFileDebounceTimer_->stop();
    ignoredExternalProjectSha_.clear();
    transientProjectFileRetryCount_ = 0;
    ++externalProjectEventGeneration_;
    clearExternalProjectConflict();
    configureProjectFileWatcher();
}

void MainWindow::scheduleExternalProjectInspection(
    const QString& changedPath)
{
    if (!projectFileWatcher_ || !projectFileDebounceTimer_
        || projectFile_.isEmpty()) {
        return;
    }
    if (!changedPath.isEmpty()) {
        const auto projectPath = normalizedProjectPath(projectFile_);
        const auto directory = QFileInfo(projectPath).absoluteDir().absolutePath();
        if (!sameProjectPath(changedPath, projectPath)
            && !sameProjectPath(changedPath, directory)) {
            return;
        }
    }
    ++externalProjectEventGeneration_;
    scheduledProjectFileWatchGeneration_ = projectFileWatchGeneration_;
    projectFileDebounceTimer_->start(ExternalProjectDebounceMs);
}

void MainWindow::inspectExternalProjectFile()
{
    if (projectFile_.isEmpty()
        || scheduledProjectFileWatchGeneration_
            != projectFileWatchGeneration_) {
        return;
    }
    const auto eventGeneration = externalProjectEventGeneration_;
    QByteArray snapshot;
    const auto snapshotRevision = projectFileRevision(projectFile_, &snapshot);
    if (snapshotRevision.state != ProjectFileRevision::State::Present) {
        configureProjectFileWatcher();
        if (transientProjectFileRetryCount_ < 3) {
            ++transientProjectFileRetryCount_;
            scheduleExternalProjectInspection();
            return;
        }
        PendingExternalProjectUpdate update;
        update.revision = snapshotRevision;
        update.eventGeneration = eventGeneration;
        update.error = snapshotRevision.state
                == ProjectFileRevision::State::Missing
            ? tr("The project file is missing after an external replacement.")
            : tr("The externally replaced project file cannot be read.");
        pendingExternalProjectUpdate_ = std::move(update);
        showExternalProjectConflict();
        return;
    }

    const auto matchesLoadedRevision = sameProjectFileRevision(
        snapshotRevision, loadedProjectRevision_);
    const auto matchesIgnoredRevision = !ignoredExternalProjectSha_.isEmpty()
        && ignoredExternalProjectSha_ == snapshotRevision.sha256;
    ProjectLoadResult loaded;
    // Directory notifications also include autosaves and unrelated files. Reuse
    // known revisions without rebuilding their models, but still verify below
    // that the file and event generation stayed stable during this inspection.
    if (!matchesLoadedRevision && !matchesIgnoredRevision) {
        setProperty(
            "wavewidgets.externalProjectParseCount",
            property("wavewidgets.externalProjectParseCount").toULongLong() + 1);
        loaded = deserializeProject(snapshot);
        if (!loaded.ok() && !loaded.error.isEmpty()) {
            loaded.error = QStringLiteral("%1: %2")
                               .arg(projectFile_, loaded.error);
        }
    }
    const auto currentRevision = projectFileRevision(projectFile_);
    if (!sameProjectFileRevision(snapshotRevision, currentRevision)
        || eventGeneration != externalProjectEventGeneration_) {
        transientProjectFileRetryCount_ = 0;
        configureProjectFileWatcher();
        scheduleExternalProjectInspection();
        return;
    }
    transientProjectFileRetryCount_ = 0;
    configureProjectFileWatcher();

    if (matchesLoadedRevision) {
        ignoredExternalProjectSha_.clear();
        clearExternalProjectConflict();
        return;
    }
    if (matchesIgnoredRevision) {
        clearExternalProjectConflict();
        return;
    }

    PendingExternalProjectUpdate update;
    update.revision = snapshotRevision;
    update.eventGeneration = eventGeneration;
    update.warnings = loaded.warnings;
    update.migrated = loaded.migrated;
    if (!loaded.ok()) {
        update.error = loaded.error;
    } else {
        update.summary = summarizeExternalProjectChange(
            project_,
            *loaded.project);
        update.project = std::move(*loaded.project);
    }
    pendingExternalProjectUpdate_ = std::move(update);
    tryApplyPendingExternalProjectUpdate();
}

bool MainWindow::hasActiveInlineEditor() const
{
    if (QApplication::activeModalWidget()) return true;
    if (canvas_) {
        if (canvas_->hasQuickLaneSetup() || canvas_->hasLaneRename() || canvas_->hasActiveInteraction()) {
            return true;
        }
        const auto* busEditor = canvas_->busEditPaletteWidget();
        if (busEditor && busEditor->isVisibleTo(this)) return true;
        const auto* rangeEditor = canvas_->rangeEditPaletteWidget();
        if (rangeEditor && rangeEditor->isVisibleTo(this)) return true;
    }
    for (const auto* editor : findChildren<QLineEdit*>()) {
        if (editor->isVisibleTo(this)
            && editor->isEnabled()
            && !editor->isReadOnly()
            && editor->isModified()) {
            return true;
        }
    }
    const auto* focused = focusWidget();
    if (!focused || !focused->isVisibleTo(this) || !focused->isEnabled()) {
        return false;
    }
    if (const auto* lineEdit = qobject_cast<const QLineEdit*>(focused)) {
        return !lineEdit->isReadOnly();
    }
    if (qobject_cast<const QSpinBox*>(focused)) return true;
    const auto* combo = qobject_cast<const QComboBox*>(focused);
    return combo && combo->isEditable();
}

void MainWindow::tryApplyPendingExternalProjectUpdate()
{
    if (!pendingExternalProjectUpdate_) return;
    if (!pendingExternalProjectUpdate_->project
        || !pendingExternalProjectUpdate_->error.isEmpty()) {
        showExternalProjectConflict();
        return;
    }
    const auto currentRevision = projectFileRevision(projectFile_);
    if (!sameProjectFileRevision(
            currentRevision,
            pendingExternalProjectUpdate_->revision)) {
        scheduleExternalProjectInspection();
        return;
    }
    if (dirty_ || hasActiveInlineEditor()) {
        showExternalProjectConflict();
        if (pendingExternalRetryTimer_) {
            pendingExternalRetryTimer_->start(ExternalProjectRetryMs);
        }
        return;
    }
    applyPendingExternalProjectUpdate(false);
}

void MainWindow::showExternalProjectConflict()
{
    if (!pendingExternalProjectUpdate_ || !externalProjectConflictBar_
        || !externalProjectConflictLabel_) {
        return;
    }
    QString message;
    QString state;
    if (!pendingExternalProjectUpdate_->project
        || !pendingExternalProjectUpdate_->error.isEmpty()) {
        state = QStringLiteral("invalid");
        message = tr("External/CLI update is not valid · %1")
                      .arg(pendingExternalProjectUpdate_->error);
    } else if (dirty_) {
        state = QStringLiteral("dirty");
        message = tr("%1 · local GUI changes are unsaved")
                      .arg(externalProjectUpdateSummary(
                          pendingExternalProjectUpdate_->summary));
    } else {
        state = QStringLiteral("editing");
        message = tr("%1 · inline editing is active")
                      .arg(externalProjectUpdateSummary(
                          pendingExternalProjectUpdate_->summary));
    }
    externalProjectConflictLabel_->setText(message);
    externalProjectConflictLabel_->setToolTip(message);
    const auto semanticState = state == QStringLiteral("invalid")
        ? QStringLiteral("error")
        : QStringLiteral("warning");
    setSemanticProperty(
        externalProjectConflictBar_,
        "waveNotice",
        semanticState);
    setSemanticState(externalProjectConflictLabel_, semanticState);
    externalProjectReloadButton_->setEnabled(true);
    externalProjectConflictBar_->show();
    setProperty("wavewidgets.externalConflictState", state);
}

void MainWindow::clearExternalProjectConflict()
{
    if (pendingExternalRetryTimer_) pendingExternalRetryTimer_->stop();
    pendingExternalProjectUpdate_.reset();
    if (externalProjectConflictBar_) externalProjectConflictBar_->hide();
    setProperty("wavewidgets.externalConflictState", QStringLiteral("none"));
}

void MainWindow::keepCurrentProjectVersion()
{
    if (!pendingExternalProjectUpdate_) return;
    ignoredExternalProjectSha_ = pendingExternalProjectUpdate_->revision.sha256;
    clearExternalProjectConflict();
    statusBar()->showMessage(
        tr("Keeping the current GUI version · the external file remains unchanged"),
        8'000);
}

void MainWindow::reloadExternalProjectVersion()
{
    if (!pendingExternalProjectUpdate_) return;
    if (!pendingExternalProjectUpdate_->project
        || !pendingExternalProjectUpdate_->error.isEmpty()) {
        transientProjectFileRetryCount_ = 0;
        scheduleExternalProjectInspection();
        return;
    }
    applyPendingExternalProjectUpdate(true);
}

void MainWindow::flashExternalUpdateLanes(const QStringList& laneIds)
{
    if (!canvas_) return;
    ++externalLaneHighlightGeneration_;
    const auto generation = externalLaneHighlightGeneration_;
    canvas_->setProperty("wavewidgets.externalUpdateLaneIds", laneIds);
    canvas_->viewport()->update();
    QTimer::singleShot(
        waveReducedMotionEnabled() ? 0 : ExternalProjectHighlightMs,
        canvas_,
        [this, generation] {
            if (!canvas_ || generation != externalLaneHighlightGeneration_) {
                return;
            }
            canvas_->setProperty(
                "wavewidgets.externalUpdateLaneIds",
                QStringList{});
            canvas_->viewport()->update();
        });
}

void MainWindow::applyPendingExternalProjectUpdate(const bool userRequested)
{
    if (!pendingExternalProjectUpdate_
        || !pendingExternalProjectUpdate_->project) {
        return;
    }
    const auto currentRevision = projectFileRevision(projectFile_);
    if (!sameProjectFileRevision(
            currentRevision,
            pendingExternalProjectUpdate_->revision)) {
        scheduleExternalProjectInspection();
        return;
    }

    auto update = std::move(*pendingExternalProjectUpdate_);
    const auto scenarioIndexBefore = activeScenarioIndex_;
    const auto scenarioIdBefore = activeScenario()
        ? activeScenario()->id
        : std::string{};
    const auto selectedLaneIds = canvas_
        ? canvas_->selectedLaneIds()
        : QStringList{};
    const auto selectedLaneId = canvas_
        ? canvas_->selectedLaneId()
        : QString{};
    const auto selectedMarkerIds = canvas_
        ? canvas_->selectedMarkerIds()
        : QStringList{};
    const auto selectedRelationIds = canvas_
        ? canvas_->selectedRelationIds()
        : QStringList{};
    const auto laneHeaderSelection = canvas_
        && canvas_->hasLaneHeaderSelection();
    const auto cursorTick = canvas_ ? canvas_->cursorTick() : Tick{0};
    const auto visibleSpan = canvas_ ? canvas_->visibleTimeSpan() : Tick{0};
    const auto horizontalScroll = canvas_
        ? canvas_->horizontalScrollBar()->value()
        : 0;
    const auto verticalScroll = canvas_
        ? canvas_->verticalScrollBar()->value()
        : 0;
    auto* focusedBefore = focusWidget();
    const auto discardedLocalChanges = userRequested && dirty_;

    if (pendingExternalRetryTimer_) pendingExternalRetryTimer_->stop();
    pendingExternalProjectUpdate_.reset();
    ignoredExternalProjectSha_.clear();
    if (externalProjectConflictBar_) externalProjectConflictBar_->hide();
    setProperty("wavewidgets.externalConflictState", QStringLiteral("none"));

    rememberActiveScenarioLocation();
    if (autosaveTimer_) autosaveTimer_->stop();
    ++autosaveGeneration_;
    autosavePending_ = false;
    canvas_->setDocument(nullptr, nullptr, &commandStack_);
    pendingQuickLaneId_.clear();
    pendingQuickCommandSize_ = 0;
    quickLaneDirtyBefore_ = false;
    project_ = std::move(*update.project);
    recoveryLoaded_ = false;
    projectFile_ = normalizedProjectPath(projectFile_);
    loadedProjectRevision_ = update.revision;

    activeScenarioIndex_ = project_.scenarios.empty()
        ? std::size_t{0}
        : std::min(scenarioIndexBefore, project_.scenarios.size() - 1);
    auto activeScenarioRemoved = !scenarioIdBefore.empty();
    if (!scenarioIdBefore.empty()) {
        const auto matchingScenario = std::find_if(
            project_.scenarios.begin(),
            project_.scenarios.end(),
            [&scenarioIdBefore](const Scenario& scenario) {
                return scenario.id == scenarioIdBefore;
            });
        if (matchingScenario != project_.scenarios.end()) {
            activeScenarioIndex_ = static_cast<std::size_t>(std::distance(
                project_.scenarios.begin(),
                matchingScenario));
            activeScenarioRemoved = false;
        }
    }
    if (!projectFile_.isEmpty() && QFileInfo(projectFile_).isFile()) {
        rememberProjectPath(projectFile_);
    }
    commandStack_.clear();
    resetEditTracking(!update.migrated);
    canvas_->setDocument(&project_, activeScenario(), &commandStack_);
    populateScenarioSelector();
    rememberActiveScenario();
    closeSignalFind(false);
    closeGoToTime(false);

    if (visibleSpan > 0) {
        static_cast<void>(
            canvas_->restoreVisibleTimeSpan(visibleSpan, cursorTick));
    }
    canvas_->goToTick(cursorTick);
    if (!selectedLaneIds.isEmpty()) {
        if (laneHeaderSelection || selectedLaneIds.size() > 1) {
            canvas_->selectLaneHeaders(selectedLaneIds, selectedLaneId);
        } else if (!selectedLaneId.isEmpty()) {
            canvas_->revealLocation(selectedLaneId, cursorTick);
        }
    }
    canvas_->restoreStableObjectSelections(
        selectedMarkerIds,
        selectedRelationIds);

    updateCommandActions();
    updateWindowTitle();
    if (dirty_) scheduleAutosave();
    if (discardedLocalChanges) {
        isolateAbandonedRecoverySnapshotsAfterReload();
    }
    configureProjectFileWatcher();
    flashExternalUpdateLanes(update.summary.highlightedLaneIds);

    auto message = externalProjectUpdateSummary(update.summary)
        + tr(" · waveform reloaded");
    if (activeScenarioRemoved) {
        message += tr(" · scenario ID %1 was removed; selected waveform %2 by nearest-index fallback")
                       .arg(
                           QString::fromStdString(scenarioIdBefore),
                           activeScenarioLabel());
    }
    if (!update.warnings.isEmpty()) {
        message += tr(" · %1").arg(update.warnings.join(QStringLiteral("; ")));
    }
    statusBar()->showMessage(message, 10'000);
    setProperty("wavewidgets.lastExternalUpdateSummary", message);
    const auto reloadCount = property(
        "wavewidgets.externalReloadCount").toULongLong() + 1;
    setProperty(
        "wavewidgets.externalReloadCount",
        QVariant::fromValue<qulonglong>(reloadCount));
    setProperty(
        "wavewidgets.externalReloadGeneration",
        QVariant::fromValue<qulonglong>(update.eventGeneration));

    QTimer::singleShot(
        0,
        this,
        [this,
         horizontalScroll,
         verticalScroll,
         focusedBefore,
         userRequested] {
            if (!canvas_) return;
            canvas_->horizontalScrollBar()->setValue(horizontalScroll);
            canvas_->verticalScrollBar()->setValue(verticalScroll);
            rememberActiveScenarioLocation();
            if (!userRequested
                && focusedBefore
                && focusedBefore->isVisibleTo(this)
                && focusedBefore->isEnabled()) {
                focusedBefore->setFocus(Qt::OtherFocusReason);
            }
        });
}

QString untitledRecoveryPath()
{
    auto directory = qEnvironmentVariable("WAVEWORKBENCH_RECOVERY_DIR");
    if (directory.isEmpty()) {
        directory = QStandardPaths::writableLocation(
            QStandardPaths::AppLocalDataLocation);
        if (!directory.isEmpty()) directory += QStringLiteral("/recovery");
    }
    if (directory.isEmpty()) {
        directory = QDir::tempPath() + QStringLiteral("/WaveWorkbench/recovery");
    }
    return QDir::cleanPath(
        directory + QStringLiteral("/untitled.wave.json.autosave"));
}

QString preferredProjectLoadPath(const QString& requestedPath)
{
    return preferredProjectLoadPath(requestedPath, {});
}

bool isDeskGridNodeKey(const QString& key)
{
    return key.size() == 64 && std::all_of(key.cbegin(), key.cend(), [](QChar c) {
        return (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'));
    });
}

QString preferredProjectLoadPath(const QString& requestedPath, const QString& recoveryScope)
{
    if (!recoveryScope.isEmpty() && !isDeskGridNodeKey(recoveryScope)) return {};
    if (requestedPath.isEmpty()) {
        const auto recoveryPath = scopedUntitledRecoveryPath(recoveryScope);
        const QFileInfo recoveryInfo(recoveryPath);
        return recoveryInfo.exists()
                && recoveryInfo.isFile()
                && loadProjectFile(recoveryPath).ok()
            ? recoveryPath
            : QString{};
    }
    if (requestedPath.endsWith(
            QStringLiteral(".autosave"),
            Qt::CaseInsensitive)) {
        const auto origin = snapshotOrigin(requestedPath);
        return origin.scope == recoveryScope ? requestedPath : preferredProjectLoadPath(origin.projectPath, recoveryScope);
    }
    const auto recoveryPath = autosavePathForProject(requestedPath, recoveryScope);
    const QFileInfo recoveryInfo(recoveryPath);
    if (!recoveryInfo.exists() || !recoveryInfo.isFile()) return requestedPath;

    const auto draft = loadProjectFile(recoveryPath);
    if (!draft.ok()) return requestedPath;
    const QFileInfo projectInfo(requestedPath);
    if (recoveryScope.isEmpty() && projectInfo.exists()
        && recoveryInfo.lastModified() <= projectInfo.lastModified()
        && recoveryRecord(*draft.project, recoveryScope).isEmpty()) return requestedPath;
    return recoveryPath;
}

MainWindow::MainWindow(Project project, QString projectFile, QWidget* parent,
    const std::optional<std::size_t> initialScenarioIndex, QString recoveryScope)
    : QMainWindow(parent)
    , project_(std::move(project))
    , projectFile_(std::move(projectFile))
    , recoveryScope_(std::move(recoveryScope))

{
    ui::prepareWindow(this);
    const auto recoveredSnapshot = projectFile_.endsWith(
        QStringLiteral(".autosave"),
        Qt::CaseInsensitive);
    recoveryLoaded_ = recoveredSnapshot;
    if (recoveredSnapshot) {
        projectFile_ = snapshotOrigin(projectFile_).projectPath;
        dirty_ = true;
    }
    loadedProjectRevision_ = recoveredSnapshot ? readRecoveryBaseRevision(project_) : projectFileRevision(projectFile_);
    if (!project_.scenarios.empty()) {
        activeScenarioIndex_ = initialScenarioIndex
            ? std::min(*initialScenarioIndex, project_.scenarios.size() - 1)
            : rememberedActiveScenarioIndex().value_or(std::size_t{0});
    }
    resetEditTracking(!recoveredSnapshot);
    setObjectName(QStringLiteral("WaveWorkbenchMainWindow"));
    setMinimumSize(960, 620);
    resize(1440, 900);

    canvas_ = new WaveCanvas(this);
    windowFitTimer_ = new QTimer(this);
    windowFitTimer_->setSingleShot(true);
    windowFitTimer_->setInterval(100);
    connect(windowFitTimer_, &QTimer::timeout, canvas_, &WaveCanvas::fitScenario);
    auto* workspace = new QWidget(this);
    auto* layout = new QVBoxLayout(workspace);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(canvas_, 1);
    setCentralWidget(workspace);
    canvas_->installEventFilter(this);
    canvas_->viewport()->installEventFilter(this);
    canvas_->setSignalHeaderWidth(QSettings{}.value(
        QStringLiteral("canvas/signalHeaderWidth"),
        canvas_->signalHeaderWidth()).toInt());
    canvas_->setDocument(&project_, activeScenario(), &commandStack_);
    connect(
        canvas_,
        &WaveCanvas::signalHeaderWidthCommitted,
        this,
        [](const int width) {
            QSettings settings;
            settings.setValue(QStringLiteral("canvas/signalHeaderWidth"), width);
        });
    connect(canvas_, &WaveCanvas::addLaneRequested, this, [this](const LaneKind kind) {
        addQuickLane(kind);
    });
    connect(
        canvas_,
        &WaveCanvas::showHiddenLanesRequested,
        this,
        &MainWindow::showHiddenLanes);
    connect(
        canvas_,
        &WaveCanvas::showHiddenLaneRequested,
        this,
        &MainWindow::showHiddenLane);
    connect(
        canvas_,
        &WaveCanvas::quickLaneSetupAccepted,
        this,
        &MainWindow::completeQuickLaneSetup);
    connect(
        canvas_,
        &WaveCanvas::quickLaneSetupCanceled,
        this,
        &MainWindow::cancelQuickLaneSetup);
    connect(
        canvas_,
        &WaveCanvas::laneRenameAccepted,
        this,
        &MainWindow::completeLaneRename);
    connect(
        canvas_,
        &WaveCanvas::durationEditRequested,
        this,
        &MainWindow::changeScenarioDuration);
    connect(canvas_, &WaveCanvas::measureModeExitRequested, this, [this] {
        if (markerAction_) markerAction_->setChecked(false);
        canvas_->setTool(WaveCanvas::Tool::WaveEdit);
        updateWaveContext();
        updateSegmentActions();
        statusBar()->showMessage(tr("Direct waveform editing active"), 3'000);
    });
    connect(canvas_, &WaveCanvas::relationModeExitRequested, this, [this] {
        if (relationAction_) relationAction_->setChecked(false);
        canvas_->setTool(WaveCanvas::Tool::WaveEdit);
        updateWaveContext();
        updateSegmentActions();
        statusBar()->showMessage(tr("Direct waveform editing active"), 3'000);
    });
    connect(
        canvas_,
        &WaveCanvas::duplicateLaneRequested,
        this,
        &MainWindow::duplicateLaneById);
    connect(
        canvas_,
        &WaveCanvas::duplicateLanesRequested,
        this,
        &MainWindow::duplicateLanesById);
    connect(canvas_, &WaveCanvas::renameLaneRequested, this, &MainWindow::renameLaneById);
    connect(canvas_, &WaveCanvas::removeLaneRequested, this, &MainWindow::removeLaneById);
    connect(canvas_, &WaveCanvas::removeLanesRequested, this, &MainWindow::removeLanesById);
    connect(
        canvas_,
        &WaveCanvas::editLaneParametersRequested,
        this,
        &MainWindow::showLaneContextMenu);
    connect(canvas_, &WaveCanvas::selectionChanged, this, &MainWindow::updateSelection);
    connect(canvas_, &WaveCanvas::modelEdited, this, &MainWindow::markEdited);
    connect(canvas_, &WaveCanvas::commandAvailabilityChanged, this, &MainWindow::updateCommandActions);
    connect(canvas_, &WaveCanvas::eventSelected, this, &MainWindow::selectEventRow);
    connect(
        canvas_,
        &WaveCanvas::relationSelected,
        this,
        &MainWindow::selectRelationRow);
    connect(canvas_, &WaveCanvas::edgeNavigationFeedback, this, [this](const QString& message) {
        ui::notify(this, ui::Notice::Information, tr("Signal navigation"), message, 4000);
    });
    connect(canvas_, &WaveCanvas::statusMessage, this, [this](const QString& message) {
        updateWaveContext();
        scheduleActiveScenarioLocationMemory();
        statusBar()->showMessage(message);
    });
    connect(
        canvas_,
        &WaveCanvas::pointerStatusMessage,
        this,
        [this](const QString& message) {
            updateWaveContext();
            scheduleActiveScenarioLocationMemory();
            setProperty("pointerStatus", message);
        });
    createActions();
    ui::addAppearanceMenu(this);
    auto* styleAction = ui::addMenu(menuBar(), tr("&View"))->addAction(tr("Signal and background styles…"));
    styleAction->setObjectName(QStringLiteral("SignalStyleDefaultsAction"));
    connect(styleAction, &QAction::triggered, this, [this] {
        if (!commitPendingEdits()) return;
        SignalStyleDialog dialog(project_, false, this);
        if (dialog.exec() != QDialog::Accepted || !dialog.hasChanges()) return;
        if (commandStack_.execute(signalStyleDefaultsCommand(project_, dialog.settings()))) {
            canvas_->refreshModel(); markEdited();
        }
    });
    if (!projectFile_.isEmpty() && QFileInfo(projectFile_).isFile()) {
        rememberProjectPath(projectFile_);
    }
    createToolBars();
    if (!qApp->property("waveworkbench.hostedWindow").toBool()) ui::installTitleMenus(this);
    rememberActiveScenario();
    const auto restoredLocation = restoreActiveScenarioLocation();
    updateWaveContext();
    scenarioLocationMemoryTimer_ = new QTimer(this);
    scenarioLocationMemoryTimer_->setObjectName(
        QStringLiteral("ScenarioLocationMemoryTimer"));
    scenarioLocationMemoryTimer_->setSingleShot(true);
    scenarioLocationMemoryTimer_->setInterval(
        ScenarioLocationMemoryDelayMs);
    connect(
        scenarioLocationMemoryTimer_,
        &QTimer::timeout,
        this,
        &MainWindow::rememberActiveScenarioLocation);
    connect(
        canvas_->horizontalScrollBar(),
        &QScrollBar::valueChanged,
        this,
        [this] {
            scheduleActiveScenarioLocationMemory();
        });
    connect(
        canvas_->horizontalScrollBar(),
        &QScrollBar::rangeChanged,
        this,
        [this](const int, const int) {
            scheduleActiveScenarioLocationMemory();
        });
    autosaveTimer_ = new QTimer(this);
    autosaveTimer_->setObjectName(QStringLiteral("AutosaveTimer"));
    autosaveTimer_->setSingleShot(true);
    autosaveTimer_->setInterval(AutosaveDebounceMs);
    connect(autosaveTimer_, &QTimer::timeout, this, &MainWindow::startAutosave);
    autosaveWatcher_ = new QFutureWatcher<QPair<quint64, QString>>(this);
    autosaveWatcher_->setObjectName(QStringLiteral("AutosaveWatcher"));
    connect(
        autosaveWatcher_,
        &QFutureWatcher<QPair<quint64, QString>>::finished,
        this,
        &MainWindow::finishAutosave);
    initializeProjectFileMonitoring();
    if (recoveredSnapshot) scheduleExternalProjectInspection();
    statusBar()->hide();
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString& message) {
        static const QRegularExpression important(
            QStringLiteral("cannot|failed|invalid|unavailable|recovery snapshot|externally updated|external/CLI"),
            QRegularExpression::CaseInsensitiveOption);
        if (important.match(message).hasMatch())
            ui::notify(this, ui::Notice::Warning, tr("Waveform"), message, 7000);
    });
    updateCommandActions();
    updateWindowTitle();
    auto initialStatus = recoveredSnapshot
        ? (projectFile_.isEmpty()
               ? tr("Untitled recovery snapshot loaded; use Save to choose a project file")
               : tr("Recovery snapshot loaded; save to commit it to %1").arg(projectFile_))
        : (restoredLocation
               ? tr("Resumed %1 · no edit range restored")
                     .arg(*restoredLocation)
               : tr("Ready"));
    if (recoveredSnapshot && restoredLocation) {
        initialStatus.append(
            tr(" · resumed %1 · no edit range restored")
                .arg(*restoredLocation));
    }
    statusBar()->showMessage(initialStatus);
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    if (!parentWidget() && !qApp->property("waveworkbench.hostedWindow").toBool()
        && windowFitTimer_ && isVisible() && event->oldSize().isValid())
        windowFitTimer_->start();
}

QJsonObject MainWindow::presentationState() const
{
    const auto [start, end] = canvas_->visibleTimeRange();
    return {{"project", projectFile_.isEmpty() ? QString{} : QFileInfo(projectFile_).absoluteFilePath()},
        {"dirty", dirty_}, {"activeEditor", hasActiveInlineEditor() || canvas_->hasActiveInteraction()},
        {"cursor", QString::number(canvas_->cursorTick())},
        {"start", QString::number(start)}, {"end", QString::number(end)}};
}

#ifdef Q_OS_WIN
bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
    if (auto* bar = findChild<ElaAppBar*>(QStringLiteral("WaveTitleBar"), Qt::FindDirectChildrenOnly)) {
        const auto handled = bar->takeOverNativeEvent(eventType,message,result);
        if (handled >= 0) return bool(handled);
    }
    return QMainWindow::nativeEvent(eventType,message,result);
}
#endif

MainWindow::~MainWindow()
{
    // Child focus is cleared by QWidget after MainWindow's members/actions
    // have begun teardown. Do not run command-state callbacks at that point.
    disconnect(qApp, nullptr, this, nullptr);
}

const Project& MainWindow::project() const noexcept
{
    return project_;
}

void MainWindow::revealLocation(const QString& laneId, const Tick tick)
{
    pendingRevealLaneId_ = laneId;
    pendingRevealTick_ = tick;
    auto resolvedLaneId = laneId;
    if (resolvedLaneId.isEmpty()) {
        const auto* scenario = activeScenario();
        if (scenario && !scenario->lanes.empty()) {
            resolvedLaneId = QString::fromStdString(scenario->lanes.front().id);
        }
    }
    if (!resolvedLaneId.isEmpty()) {
        canvas_->revealLocation(resolvedLaneId, tick);
        canvas_->setFocus(Qt::OtherFocusReason);
        rememberActiveScenarioLocation();
    }
}

void MainWindow::revealMarker(const QString& markerId)
{
    if (markerId.isEmpty() || !canvas_) return;
    if (markerAction_ && !markerAction_->isChecked()) {
        markerAction_->setChecked(true);
    }
    canvas_->revealMarker(markerId);
}

void MainWindow::openEditMenuPreview()
{
    if (editMenu_) {
        editMenu_->popup(mapToGlobal(QPoint(24, 48)));
    }
}

QStringList MainWindow::matchingVisibleSignals(const QString& query) const
{
    QStringList matches;
    const auto* scenario = activeScenario();
    const auto normalized = query.trimmed();
    if (!scenario || normalized.isEmpty()) return matches;

    for (const auto& lane : scenario->lanes) {
        if (!lane.visible || lane.kind == LaneKind::Group) continue;
        const auto name = QString::fromStdString(lane.name);
        const auto id = QString::fromStdString(lane.id);
        if (name.contains(normalized, Qt::CaseInsensitive)
            || id.contains(normalized, Qt::CaseInsensitive)) {
            matches.append(id);
        }
    }
    return matches;
}

void MainWindow::showSignalFind()
{
    if (!canvas_ || !signalFindEdit_) {
        return;
    }
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before Ctrl+F finds another signal"),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;
    if (markerAction_ && markerAction_->isChecked()) {
        markerAction_->setChecked(false);
    }
    if (relationAction_ && relationAction_->isChecked()) {
        relationAction_->setChecked(false);
    }
    closeGoToTime(false);

    signalFindMatchIndex_ = -1;
    signalFindEdit_->setFocus(Qt::ShortcutFocusReason);
    signalFindEdit_->selectAll();
    updateSignalFind();
}

void MainWindow::closeSignalFind(const bool announce)
{
    if (!signalFindEdit_) return;
    if (signalFindEdit_->hasFocus() && canvas_ && canvas_->viewport()) {
        canvas_->viewport()->setFocus(Qt::OtherFocusReason);
    }
    if (!announce) return;

    QString selectedName;
    const auto selectedId = canvas_ ? canvas_->selectedLaneId() : QString{};
    if (const auto* scenario = activeScenario(); scenario && !selectedId.isEmpty()) {
        const auto selected = std::find_if(
            scenario->lanes.begin(),
            scenario->lanes.end(),
            [&selectedId](const Lane& lane) {
                return QString::fromStdString(lane.id) == selectedId;
            });
        if (selected != scenario->lanes.end()) {
            selectedName = QString::fromStdString(selected->name);
        }
    }
    statusBar()->showMessage(
        selectedName.isEmpty()
            ? tr("Signal search finished · Ctrl+F focuses the search field")
            : tr("Signal search finished · %1 remains selected · Ctrl+F finds another")
                  .arg(selectedName),
        5'000);
}

void MainWindow::activateSignalFindMatch(
    const QStringList& matches,
    const int index,
    const bool wrapped)
{
    if (!canvas_ || !signalFindEdit_
        || index < 0 || index >= matches.size()) {
        return;
    }
    if (!commitPendingEdits()) return;
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before finding another signal"), 5'000);
        return;
    }
    if (markerAction_ && markerAction_->isChecked()) markerAction_->setChecked(false);
    if (relationAction_ && relationAction_->isChecked()) relationAction_->setChecked(false);
    const auto* scenario = activeScenario();
    if (!scenario) return;
    const auto laneId = matches.at(index);
    const auto lane = std::find_if(
        scenario->lanes.begin(),
        scenario->lanes.end(),
        [&laneId](const Lane& candidate) {
            return QString::fromStdString(candidate.id) == laneId;
        });
    if (lane == scenario->lanes.end() || !lane->visible
        || lane->kind == LaneKind::Group) {
        updateSignalFind();
        return;
    }

    const auto horizontalScroll = canvas_->horizontalScrollBar()->value();
    const auto cursor = canvas_->cursorTick();
    canvas_->revealLocation(laneId, cursor);
    canvas_->horizontalScrollBar()->setValue(horizontalScroll);
    signalFindMatchIndex_ = index;
    const auto position = tr("%1/%2").arg(index + 1).arg(matches.size());
    signalFindEdit_->setProperty("searchResultPosition", position);
    signalFindEdit_->setAccessibleDescription(tr("Matching signal %1").arg(position));
    setSemanticState(signalFindEdit_, {});
    auto message = tr("Found signal %1 · %2 of %3 · Enter next · Shift+Enter previous · Esc returns to waveform")
                       .arg(QString::fromStdString(lane->name))
                       .arg(index + 1)
                       .arg(matches.size());
    if (wrapped) message.append(tr(" · wrapped"));
    signalFindEdit_->setToolTip(message);
    statusBar()->showMessage(message);
}

void MainWindow::updateSignalFind()
{
    if (!signalFindEdit_) {
        return;
    }
    const auto query = signalFindEdit_->text().trimmed();
    if (query.isEmpty()) {
        signalFindMatchIndex_ = -1;
        signalFindEdit_->setProperty("searchResultPosition", QStringLiteral("0/0"));
        signalFindEdit_->setAccessibleDescription(tr("Enter a signal name or ID"));
        setSemanticState(signalFindEdit_, {});
        signalFindEdit_->setToolTip(tr("Find visible signal by name or ID · Enter next · Shift+Enter previous · Ctrl+F focuses"));
        if (signalFindEdit_->hasFocus()) statusBar()->showMessage(signalFindEdit_->toolTip());
        return;
    }

    const auto matches = matchingVisibleSignals(query);
    if (matches.isEmpty()) {
        signalFindMatchIndex_ = -1;
        signalFindEdit_->setProperty("searchResultPosition", QStringLiteral("0/0"));
        signalFindEdit_->setAccessibleDescription(tr("No matching signal"));
        setSemanticState(signalFindEdit_, QStringLiteral("error"));
        statusBar()->showMessage(
            tr("No visible signal matches “%1” · edit the query or press Esc")
                .arg(query),
            5'000);
        return;
    }

    const auto index = signalFindMatchIndex_ >= 0
            && signalFindMatchIndex_ < matches.size()
        ? signalFindMatchIndex_
        : 0;
    activateSignalFindMatch(matches, index, false);
}

void MainWindow::stepSignalFind(const int direction)
{
    if (!signalFindEdit_) {
        return;
    }
    const auto matches = matchingVisibleSignals(signalFindEdit_->text());
    if (matches.isEmpty()) {
        updateSignalFind();
        signalFindEdit_->setFocus(Qt::OtherFocusReason);
        return;
    }

    auto current = matches.indexOf(canvas_ ? canvas_->selectedLaneId() : QString{});
    if (current < 0) current = signalFindMatchIndex_;
    auto next = 0;
    auto wrapped = false;
    if (current < 0) {
        next = direction < 0 ? matches.size() - 1 : 0;
    } else {
        const auto candidate = current + (direction < 0 ? -1 : 1);
        wrapped = candidate < 0 || candidate >= matches.size();
        next = (candidate % matches.size() + matches.size()) % matches.size();
    }
    activateSignalFindMatch(matches, next, wrapped && matches.size() > 1);
}

void MainWindow::showGoToTime()
{
    if (preparingNavigation_) return;
    const QScopedValueRollback preparing(preparingNavigation_, true);
    if (!canvas_ || !goToTimeWidgetAction_ || !goToTimeEdit_
        || !goToTimeLabel_ || !goToTimeRangeLabel_
        || !goToTimeGoButton_ || !goToTimeOtherEdgeButton_) {
        return;
    }
    if (!commitPendingEdits()) return;
    goToTimeEditsRange_ = canvas_->hasExplicitRangeSelection();
    goToTimeEditsRangeWidth_ = false;
    if (!goToTimeEditsRange_
        && markerAction_
        && markerAction_->isChecked()) {
        markerAction_->setChecked(false);
    }
    if (relationAction_ && relationAction_->isChecked()) {
        relationAction_->setChecked(false);
    }
    canvas_->dismissInlineValueEditor();
    closeSignalFind(false);

    const auto* scenario = activeScenario();
    if (!scenario) return;
    if (goToTimeEditsRange_ && rangeEditPaletteAction_) {
        rangeEditPaletteAction_->setVisible(false);
    }
    goToTimeWidgetAction_->setVisible(true);
    setSemanticState(goToTimeEdit_, {});
    syncGoToTimeEditor(true);
    goToTimeEdit_->setFocus(Qt::ShortcutFocusReason);
    goToTimeEdit_->selectAll();
    if (goToTimeEditsRange_) {
        const auto anchor = canvas_->explicitRangeAnchorTick();
        statusBar()->showMessage(
            tr("Set exact active range edge · anchor %1 · click Range edge to enter a width · Enter applies · Esc returns")
                .arg(anchor
                         ? QString::fromStdString(
                               formatTick(*anchor, project_.timeBase))
                         : QString{}));
    } else {
        statusBar()->showMessage(
            tr("Go to time · enter decimal ps/ns/us/ms, integer tick, or cycle N · Enter jumps · Esc returns to waveform"));
    }
}

QString MainWindow::timeInputNumber(const Tick tick) const
{
    const auto psPerTick = project_.timeBase.picosecondsPerTick;
    if (tick < 0 || psPerTick <= 0 || tick > std::numeric_limits<Tick>::max()/psPerTick)
        return QString::fromStdString(formatTick(tick,project_.timeBase));
    const auto unit = goToTimeUnit_ ? goToTimeUnit_->currentText() : QStringLiteral("ns");
    const qint64 scale = unit == "ps" ? 1 : unit == "us" ? 1'000'000 : unit == "ms" ? 1'000'000'000 : 1'000;
    const auto ps = tick*psPerTick;
    auto result = QString::number(ps/scale);
    if (const auto remainder = ps%scale; remainder != 0) {
        const auto digits = unit == "ps" ? 0 : unit == "us" ? 6 : unit == "ms" ? 9 : 3;
        auto fraction = QString::number(remainder).rightJustified(digits,QLatin1Char('0'));
        while (fraction.endsWith(QLatin1Char('0'))) fraction.chop(1);
        result += QLatin1Char('.') + fraction;
    }
    return result;
}

void MainWindow::syncGoToTimeEditor(const bool replaceInput)
{
    if (!canvas_ || !goToTimeLabel_ || !goToTimeEdit_
        || !goToTimeRangeLabel_ || !goToTimeOtherEdgeButton_
        || !goToTimeGoButton_) {
        return;
    }
    const auto* scenario = activeScenario();
    if (!scenario) return;
    const auto format = [this](const Tick tick) {
        return QString::fromStdString(formatTick(tick, project_.timeBase));
    };

    const auto anchor = canvas_->explicitRangeAnchorTick();
    const auto active = canvas_->explicitRangeActiveTick();
    if (goToTimeEditsRange_ && (!anchor || !active)) {
        goToTimeEditsRange_ = false;
        goToTimeEditsRangeWidth_ = false;
    }

    goToTimeLabel_->setVisible(goToTimeEditsRange_);
    goToTimeRangeLabel_->setVisible(goToTimeEditsRange_);
    goToTimeGoButton_->setVisible(goToTimeEditsRange_);
    goToTimeCloseButton_->setVisible(goToTimeEditsRange_);
    const QSignalBlocker blocker(goToTimeEdit_);
    if (goToTimeEditsRange_) {
        goToTimeLabel_->setCursor(Qt::PointingHandCursor);
        if (goToTimeEditsRangeWidth_) {
            const auto width = *active > *anchor
                ? *active - *anchor
                : *anchor - *active;
            const auto towardEnd = *active > *anchor;
            goToTimeLabel_->setText(tr("Range width ▾"));
            goToTimeLabel_->setAccessibleName(
                tr("Range width mode; click to edit the active edge"));
            goToTimeLabel_->setToolTip(
                tr("Click to switch from exact range width to exact active edge"));
            goToTimeEdit_->setPlaceholderText(tr("25 ns or cycle 3"));
            goToTimeEdit_->setAccessibleName(tr("Exact selected range width"));
            goToTimeEdit_->setToolTip(
                tr("Set a positive width from the fixed anchor using decimal ps, ns, us, or ms, an integer tick, or cycle N"));
            if (replaceInput) goToTimeEdit_->setText(timeInputNumber(width));
            goToTimeRangeLabel_->setText(
                towardEnd
                    ? tr("Anchor %1 · to End").arg(format(*anchor))
                    : tr("Anchor %1 · to 0").arg(format(*anchor)));
            goToTimeRangeLabel_->setAccessibleName(
                towardEnd
                    ? tr("Fixed range anchor %1; active edge extends toward timeline end")
                          .arg(format(*anchor))
                    : tr("Fixed range anchor %1; active edge extends toward timeline start")
                          .arg(format(*anchor)));
            goToTimeGoButton_->setText(tr("Set width"));
            goToTimeGoButton_->setAccessibleName(tr("Set exact range width"));
            goToTimeGoButton_->setToolTip(
                tr("Apply this exact width from the fixed anchor (Enter)"));
            goToTimeOtherEdgeButton_->setToolTip(
                tr("Keep the range width and switch which edge is fixed"));
        } else {
            goToTimeLabel_->setText(tr("Range edge ▾"));
            goToTimeLabel_->setAccessibleName(
                tr("Range edge mode; click to edit the range width"));
            goToTimeLabel_->setToolTip(
                tr("Click to switch from exact active edge to exact range width"));
            goToTimeEdit_->setPlaceholderText(tr("Exact active edge"));
            goToTimeEdit_->setAccessibleName(tr("Exact selected range edge"));
            goToTimeEdit_->setToolTip(
                tr("Set the active range edge using decimal ps, ns, us, or ms, an integer tick, or cycle N"));
            if (replaceInput) goToTimeEdit_->setText(timeInputNumber(*active));
            goToTimeRangeLabel_->setText(
                tr("Anchor %1 · End %2")
                    .arg(format(*anchor))
                    .arg(format(scenario->duration)));
            goToTimeRangeLabel_->setAccessibleName(
                tr("Fixed range anchor and timeline end"));
            goToTimeGoButton_->setText(tr("Set edge"));
            goToTimeGoButton_->setAccessibleName(tr("Set exact range edge"));
            goToTimeGoButton_->setToolTip(
                tr("Apply this exact time to the active range edge (Enter)"));
            goToTimeOtherEdgeButton_->setToolTip(
                tr("Keep the range and switch the exact editor to its other edge"));
        }
        goToTimeOtherEdgeButton_->setVisible(true);
    } else {
        goToTimeLabel_->setText(tr("Go to"));
        goToTimeLabel_->setAccessibleName(tr("Go to time"));
        goToTimeLabel_->setToolTip({});
        goToTimeLabel_->setCursor(Qt::ArrowCursor);
        goToTimeEdit_->setPlaceholderText(tr("2.5 ns or cycle 25"));
        goToTimeEdit_->setAccessibleName(tr("Exact timeline position"));
        goToTimeEdit_->setToolTip(
            tr("Enter a decimal ps, ns, us, or ms value, an integer tick, or a clock cycle within the scenario"));
        if (replaceInput) goToTimeEdit_->setText(timeInputNumber(canvas_->cursorTick()));
        goToTimeRangeLabel_->setText(
            tr("%1–%2").arg(format(0)).arg(format(scenario->duration)));
        goToTimeRangeLabel_->setAccessibleName(tr("Available timeline range"));
        goToTimeOtherEdgeButton_->setVisible(false);
        goToTimeGoButton_->setText(tr("Go"));
        goToTimeGoButton_->setAccessibleName(tr("Go to exact time"));
        goToTimeGoButton_->setToolTip(
            tr("Move the edit cursor to this time (Enter)"));
    }
}

void MainWindow::closeGoToTime(const bool announce)
{
    if (!goToTimeWidgetAction_ || !goToTimeWidgetAction_->isVisible()) return;
    const auto wasRangeEdit = goToTimeEditsRange_;
    goToTimeEditsRange_ = false;
    goToTimeEditsRangeWidth_ = false;
    if (wasRangeEdit && rangeEditPaletteAction_
        && canvas_ && canvas_->hasExplicitRangeSelection()) {
        rangeEditPaletteAction_->setVisible(true);
    }
    if ((announce || (goToTimeEdit_ && goToTimeEdit_->hasFocus()))
        && canvas_ && canvas_->viewport()) {
        canvas_->viewport()->setFocus(Qt::OtherFocusReason);
    }
    syncGoToTimeEditor(true);
    setSemanticState(goToTimeEdit_, {});
    if (!announce) return;

    if (wasRangeEdit && canvas_ && canvas_->selectedTimeRange()) {
        const auto [start, end] = *canvas_->selectedTimeRange();
        statusBar()->showMessage(
            tr("Exact range edit closed · selection remains %1–%2 · Ctrl+G reopens it")
                .arg(QString::fromStdString(
                    formatTick(start, project_.timeBase)))
                .arg(QString::fromStdString(
                    formatTick(end, project_.timeBase))),
            5'000);
        return;
    }
    const auto location = canvas_
        ? QString::fromStdString(formatTick(canvas_->cursorTick(), project_.timeBase))
        : QString{};
    statusBar()->showMessage(
        location.isEmpty()
            ? tr("Time entry finished · Ctrl+G focuses the time field")
            : tr("Time entry finished · edit cursor remains at %1 · Ctrl+G focuses the time field")
                  .arg(location),
        5'000);
}

void MainWindow::submitGoToTime()
{
    if (!canvas_ || !goToTimeWidgetAction_
        || !goToTimeWidgetAction_->isVisible() || !goToTimeEdit_) {
        return;
    }
    const auto* scenario = activeScenario();
    if (!scenario) return;

    if (!commitPendingEdits()) return;
    canvas_->dismissInlineValueEditor();
    const auto editingRange =
        goToTimeEditsRange_ && canvas_->hasExplicitRangeSelection();
    const ClockDomain* clock = nullptr;
    const Lane* selectedLane = nullptr;
    const auto selectedLaneId = canvas_->selectedLaneId();
    if (!selectedLaneId.isEmpty()) {
        selectedLane = findLane(*scenario, selectedLaneId.toStdString());
        if (selectedLane && !selectedLane->clockDomainId.empty()) {
            clock = findClock(project_, selectedLane->clockDomainId);
        }
    }
    if (!clock && project_.clockDomains.size() == 1) {
        clock = &project_.clockDomains.front();
    }

    auto input = goToTimeEdit_->text().trimmed();
    static const QRegularExpression number(QStringLiteral("^[+-]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)$"));
    if (number.match(input).hasMatch()) input += QLatin1Char(' ') + goToTimeUnit_->currentText();
    std::optional<std::int64_t> cycle;
    QString error;
    const auto editingWidth = editingRange && goToTimeEditsRangeWidth_;
    const auto tick = editingWidth
        ? parseRangeWidthText(
              input,
              project_.timeBase,
              clock,
              cycle,
              error)
        : parseTimeText(
              input,
              project_.timeBase,
              clock,
              cycle,
              error);
    const auto showError = [this](const QString& message) {
        setSemanticState(goToTimeEdit_, QStringLiteral("error"));
        goToTimeEdit_->setToolTip(message);
        goToTimeEdit_->setFocus(Qt::OtherFocusReason);
        statusBar()->showMessage(message, 6'000);
    };
    if (!tick) {
        showError(
            editingRange
                ? editingWidth
                    ? tr("Cannot set range width to “%1” · %2").arg(input, error)
                    : tr("Cannot set range edge to “%1” · %2").arg(input, error)
                : tr("Cannot go to “%1” · %2").arg(input, error));
        return;
    }

    const auto format = [this](const Tick value) {
        return QString::fromStdString(formatTick(value, project_.timeBase));
    };
    if (!editingWidth && (*tick < 0 || *tick > scenario->duration)) {
        showError(
            editingRange
                ? tr("Cannot set range edge to “%1” · enter a time from %2 to %3")
                      .arg(input)
                      .arg(format(0))
                      .arg(format(scenario->duration))
                : tr("Cannot go to “%1” · enter a time from %2 to %3")
                      .arg(input)
                      .arg(format(0))
                      .arg(format(scenario->duration)));
        return;
    }

    if (editingRange) {
        const auto anchor = canvas_->explicitRangeAnchorTick();
        const auto active = canvas_->explicitRangeActiveTick();
        if (!anchor || !active) {
            showError(
                editingWidth
                    ? tr("Cannot set range width · the selected range is no longer available")
                    : tr("Cannot set range edge · the selected range is no longer available"));
            return;
        }

        Tick targetTick = *tick;
        if (editingWidth) {
            if (*tick <= 0) {
                showError(
                    tr("Cannot set range width to %1 · the width must be greater than zero")
                        .arg(format(*tick)));
                return;
            }
            const auto towardEnd = *active > *anchor;
            const auto maximumWidth = towardEnd
                ? scenario->duration - *anchor
                : *anchor;
            if (*tick > maximumWidth) {
                showError(
                    tr("Cannot set range width to %1 · maximum toward %2 from anchor %3 is %4")
                        .arg(format(*tick))
                        .arg(towardEnd ? tr("End") : tr("start"))
                        .arg(format(*anchor))
                        .arg(format(maximumWidth)));
                return;
            }
            targetTick = towardEnd
                ? *anchor + *tick
                : *anchor - *tick;
        } else {
            if (*tick == *anchor) {
                showError(
                    tr("Cannot set range edge to %1 · the range must remain non-empty")
                        .arg(format(*tick)));
                return;
            }
        }
        if (!canvas_->setExplicitRangeActiveTick(targetTick)) {
            showError(
                editingWidth
                    ? tr("Cannot set range width to %1 · keep it inside the timeline")
                          .arg(format(*tick))
                    : tr("Cannot set range edge to %1 · keep it inside the timeline and away from the anchor")
                          .arg(format(*tick)));
            return;
        }
        setSemanticState(goToTimeEdit_, {});
        syncGoToTimeEditor(true);
        goToTimeEdit_->setFocus(Qt::OtherFocusReason);
        goToTimeEdit_->selectAll();

        const auto [start, end] = *canvas_->selectedTimeRange();
        auto message = editingWidth
            ? tr("Range width set to %1 · active edge %2 · selection %3–%4 · %5 signal(s) kept")
                  .arg(format(*tick))
                  .arg(format(targetTick))
                  .arg(format(start))
                  .arg(format(end))
                  .arg(canvas_->selectedLaneIds().size())
            : tr("Range edge set to %1 · selection %2–%3 · %4 signal(s) kept")
                  .arg(format(*tick))
                  .arg(format(start))
                  .arg(format(end))
                  .arg(canvas_->selectedLaneIds().size());
        if (cycle && clock) {
            message.append(
                editingWidth
                    ? tr(" · %1 cycle(s) on %2")
                          .arg(*cycle)
                          .arg(QString::fromStdString(clock->name))
                    : tr(" · cycle %1 on %2")
                          .arg(*cycle)
                          .arg(QString::fromStdString(clock->name)));
        }
        message.append(
            editingWidth
                ? tr(" · Enter sets again · Other edge reverses direction · Esc returns")
                : tr(" · Enter sets again · Other edge switches endpoints · Esc returns"));
        statusBar()->showMessage(message);
        return;
    }

    canvas_->goToTick(*tick);
    rememberActiveScenarioLocation();
    setSemanticState(goToTimeEdit_, {});
    {
        const QSignalBlocker blocker(goToTimeEdit_);
        goToTimeEdit_->setText(timeInputNumber(*tick));
    }
    goToTimeEdit_->setFocus(Qt::OtherFocusReason);
    goToTimeEdit_->selectAll();

    auto message = tr("Edit cursor moved to %1").arg(format(*tick));
    if (cycle && clock) {
        message.append(
            tr(" · cycle %1 on %2")
                .arg(*cycle)
                .arg(QString::fromStdString(clock->name)));
    }
    if (selectedLane) {
        message.append(
            tr(" · %1 remains selected")
                .arg(QString::fromStdString(selectedLane->name)));
    }
    message.append(tr(" · Enter jumps again · Esc closes"));
    statusBar()->showMessage(message);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (!commitPendingEdits()) {
        event->ignore();
        return;
    }
    if (!pendingQuickLaneId_.isEmpty()) cancelQuickLaneSetup(pendingQuickLaneId_);
    if (confirmDiscardChanges()) {
        rememberActiveScenarioLocation();
        event->accept();
        emit closeAccepted();
    } else {
        event->ignore();
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if ((watched == signalFindEdit_ || watched == goToTimeEdit_) && event
        && event->type() == QEvent::FocusIn && !preparingNavigation_) {
        const auto prepare = [this, watched] {
            if (preparingNavigation_) return;
            if (watched == signalFindEdit_ && signalFindEdit_->hasFocus()) {
                const QScopedValueRollback preparing(preparingNavigation_, true);
                if (!commitPendingEdits()) return;
                if (canvas_->hasExplicitRangeSelection()) {
                    canvas_->viewport()->setFocus(Qt::OtherFocusReason);
                    statusBar()->showMessage(
                        tr("Esc clears the selected range before finding another signal"), 5'000);
                }
            } else if (watched == goToTimeEdit_ && goToTimeEdit_->hasFocus()) {
                showGoToTime();
            }
        };
        const auto reason = static_cast<QFocusEvent*>(event)->reason();
        if (reason == Qt::MouseFocusReason || reason == Qt::ShortcutFocusReason) {
            prepare();
        } else if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason) {
            // Hiding an inline editor can briefly tab here before restoring the
            // canvas focus. Such a transfer must not commit another editor's draft.
            QTimer::singleShot(0, this, prepare);
        }
    }
    if (watched == goToTimeLabel_ && event
        && event->type() == QEvent::MouseButtonRelease) {
        const auto* mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::LeftButton
            && goToTimeEditsRange_
            && goToTimeWidgetAction_
            && goToTimeWidgetAction_->isVisible()
            && canvas_
            && canvas_->hasExplicitRangeSelection()) {
            goToTimeEditsRangeWidth_ = !goToTimeEditsRangeWidth_;
            syncGoToTimeEditor(true);
            goToTimeEdit_->setFocus(Qt::OtherFocusReason);
            goToTimeEdit_->selectAll();
            statusBar()->showMessage(
                goToTimeEditsRangeWidth_
                    ? tr("Editing exact range width from the fixed anchor · Enter applies · click Range width to return to edge entry")
                    : tr("Editing the exact active range edge · Enter applies · click Range edge to enter a width"));
            return true;
        }
    }

    if (watched == goToTimeEdit_ && event
        && event->type() == QEvent::KeyPress) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Escape) {
            closeGoToTime();
            return true;
        }
        if (keyEvent->key() == Qt::Key_Return
            || keyEvent->key() == Qt::Key_Enter) {
            submitGoToTime();
            return true;
        }
    }

    if (watched == signalFindEdit_ && event
        && event->type() == QEvent::KeyPress) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Escape) {
            closeSignalFind();
            return true;
        }
        if (keyEvent->key() == Qt::Key_Return
            || keyEvent->key() == Qt::Key_Enter) {
            stepSignalFind(
                keyEvent->modifiers().testFlag(Qt::ShiftModifier) ? -1 : 1);
            return true;
        }
        if (keyEvent->key() == Qt::Key_Up || keyEvent->key() == Qt::Key_Down) {
            stepSignalFind(keyEvent->key() == Qt::Key_Up ? -1 : 1);
            return true;
        }
    }
    const auto watchesCanvas = canvas_
        && (watched == canvas_ || watched == canvas_->viewport());
    if (watchesCanvas && event) {
        if (event->type() == QEvent::DragEnter) {
            auto* drag = static_cast<QDragEnterEvent*>(event);
            if (droppedProjectPath(drag->mimeData())) {
                drag->acceptProposedAction();
                return true;
            }
        } else if (event->type() == QEvent::DragMove) {
            auto* drag = static_cast<QDragMoveEvent*>(event);
            if (droppedProjectPath(drag->mimeData())) {
                drag->acceptProposedAction();
                return true;
            }
        } else if (event->type() == QEvent::Drop) {
            auto* drop = static_cast<QDropEvent*>(event);
            const auto path = droppedProjectPath(drop->mimeData());
            if (path) {
                drop->acceptProposedAction();
                QTimer::singleShot(0, this, [this, path = *path] {
                    openProjectPath(path);
                });
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateRecentProjectsMenu()
{
    if (!recentProjectsMenu_) return;
    recentProjectsMenu_->clear();

    const auto paths = storedRecentProjectPaths();
    if (paths.isEmpty()) {
        auto* emptyAction = recentProjectsMenu_->addAction(tr("No recent projects"));
        emptyAction->setObjectName(QStringLiteral("NoRecentProjectsAction"));
        emptyAction->setEnabled(false);
        return;
    }

    qsizetype index = 0;
    for (const auto& path : paths) {
        ++index;
        const QFileInfo info(path);
        auto fileName = info.fileName();
        auto directory = QFileInfo(info.absolutePath()).fileName();
        if (directory.isEmpty()) {
            directory = QDir::toNativeSeparators(info.absolutePath());
        }
        fileName.replace(QLatin1Char('&'), QStringLiteral("&&"));
        directory.replace(QLatin1Char('&'), QStringLiteral("&&"));
        auto* action = recentProjectsMenu_->addAction(
            tr("&%1 %2 — %3").arg(index).arg(fileName, directory));
        action->setObjectName(
            QStringLiteral("RecentProjectAction%1").arg(index));
        action->setData(path);
        action->setToolTip(QDir::toNativeSeparators(path));
        connect(action, &QAction::triggered, this, [this, path] {
            openRecentProject(path);
        });
    }
}

void MainWindow::rememberProjectPath(const QString& path)
{
    const auto normalized = normalizedProjectPath(path);
    if (normalized.isEmpty()) return;

    auto paths = storedRecentProjectPaths();
    paths.removeIf([&normalized](const QString& existing) {
        return sameProjectPath(existing, normalized);
    });
    paths.prepend(normalized);
    while (paths.size() > maximumRecentProjects) paths.removeLast();
    storeRecentProjectPaths(paths);

    QSettings settings;
    settings.setValue(
        QStringLiteral("files/lastProjectDirectory"),
        QFileInfo(normalized).absolutePath());
    QTimer::singleShot(0, this, &MainWindow::updateRecentProjectsMenu);
}

QString MainWindow::projectDialogDirectory() const
{
    if (!projectFile_.isEmpty()) {
        return QFileInfo(normalizedProjectPath(projectFile_)).absolutePath();
    }

    const auto remembered = QSettings{}.value(
        QStringLiteral("files/lastProjectDirectory")).toString();
    if (!remembered.isEmpty() && QFileInfo(remembered).isDir()) {
        return QDir::cleanPath(remembered);
    }

    const auto documents = QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation);
    return !documents.isEmpty() && QFileInfo(documents).isDir()
        ? documents
        : QDir::homePath();
}

void MainWindow::openRecentProject(const QString& path)
{
    const auto normalized = normalizedProjectPath(path);
    if (!QFileInfo(normalized).isFile()) {
        auto paths = storedRecentProjectPaths();
        paths.removeIf([&normalized](const QString& existing) {
            return sameProjectPath(existing, normalized);
        });
        storeRecentProjectPaths(paths);
        QTimer::singleShot(0, this, &MainWindow::updateRecentProjectsMenu);
        statusBar()->showMessage(
            tr("Recent project no longer exists: %1").arg(normalized),
            8'000);
        return;
    }
    openProjectPath(normalized);
}

void MainWindow::openProjectPath(const QString& path)
{
    const auto normalized = normalizedProjectPath(path);
    if (sameProjectPath(projectFile_, normalized)) {
        statusBar()->showMessage(
            tr("Already open: %1").arg(normalized),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;
    if (!pendingQuickLaneId_.isEmpty()) cancelQuickLaneSetup(pendingQuickLaneId_);
    if (!confirmDiscardChanges()) return;
    if (!loadFromPath(normalized) && dirty_) scheduleAutosave();
}

bool MainWindow::openSuiteProject(const QString& path)
{
    const QString normalized = normalizedProjectPath(path);
    if (sameProjectPath(projectFile_, normalized)) {
        scheduleExternalProjectInspection();
        if (projectFileDebounceTimer_) projectFileDebounceTimer_->stop();
        inspectExternalProjectFile();
        if (!sameProjectFileRevision(loadedProjectRevision_, projectFileRevision(normalized)))
            return false;
    } else {
        openProjectPath(normalized);
    }
    if (sameProjectPath(projectFile_, normalized)) {
        show();
        raise();
        activateWindow();
        return true;
    }
    return false;
}

void MainWindow::openProject()
{
    if (!commitPendingEdits()) return;
    if (!pendingQuickLaneId_.isEmpty()) cancelQuickLaneSetup(pendingQuickLaneId_);
    const auto path = QFileDialog::getOpenFileName(
        this,
        tr("Open Tickx project"),
        projectDialogDirectory(),
        tr("Tickx project (*.wave.json);;Recovery snapshot (*.autosave);;JSON files (*.json)"));
    if (path.isEmpty() || !confirmDiscardChanges()) return;
    if (!loadFromPath(path) && dirty_) scheduleAutosave();
}

void MainWindow::saveProject()
{
    if (!commitPendingEdits()) return;
    if (!pendingQuickLaneId_.isEmpty()) {
        canvas_->showQuickLaneSetupError(tr("Press Enter to finish this signal before saving."));
        return;
    }
    if (projectFile_.isEmpty()) {
        saveProjectAs();
        return;
    }
    if (writeToPath(projectFile_))
        ui::notify(this, ui::Notice::Success, tr("Project saved"), statusBar()->currentMessage());
}

void MainWindow::saveProjectAs()
{
    if (!commitPendingEdits()) return;
    if (!pendingQuickLaneId_.isEmpty()) {
        canvas_->showQuickLaneSetupError(tr("Press Enter to finish this signal before saving."));
        return;
    }
    const auto suggested = projectFile_.isEmpty()
        ? QDir(projectDialogDirectory()).filePath(
              QStringLiteral("project.wave.json"))
        : projectFile_;
    auto path = QFileDialog::getSaveFileName(
        this,
        tr("Save Tickx project"),
        suggested,
        tr("Tickx project (*.wave.json);;JSON files (*.json)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) {
        path += QStringLiteral(".wave.json");
    }
    if (writeToPath(path))
        ui::notify(this, ui::Notice::Success, tr("Project saved"), statusBar()->currentMessage());
}

void MainWindow::undo()
{
    if (auto* editor = qobject_cast<QLineEdit*>(focusWidget());
        editor
        && editor->isVisibleTo(this)
        && editor->isEnabled()
        && !editor->isReadOnly()) {
        if (editor->isUndoAvailable()) editor->undo();
        updateCommandActions();
        return;
    }
    if (!pendingQuickLaneId_.isEmpty()
        && commandStack_.size() > pendingQuickCommandSize_) {
        if (commandStack_.undoLastAfter(pendingQuickCommandSize_)) {
            observedCommandStateId_ = commandStack_.stateId();
            dirty_ = commandStack_.size() > pendingQuickCommandSize_
                ? true
                : quickLaneDirtyBefore_;
            if (dirty_) scheduleAutosave();
            else autosavePending_ = false;
            canvas_->refreshModel();
            updateCommandActions();
            updateWindowTitle();
            statusBar()->showMessage(
                tr("Undid the later edit · finish the signal or press Ctrl+Z again to cancel"),
                5'000);
        } else {
            canvas_->showQuickLaneSetupError(
                tr("The later edit could not be undone; finish or cancel the signal first."));
        }
        return;
    }
    if (!pendingQuickLaneId_.isEmpty()) {
        cancelQuickLaneSetup(pendingQuickLaneId_);
        return;
    }
    const auto description =
        QString::fromStdString(commandStack_.undoDescription());
    const auto historyStateBefore = commandStack_.stateId();
    const auto lifecycle = scenarioHistoryTransitions_.find(
        historyStateBefore);
    const auto lifecycleUndo = lifecycle != scenarioHistoryTransitions_.end()
        && commandStack_.undoTargetStateId()
            == std::optional<std::uint64_t>{lifecycle->second.beforeStateId};
    auto changedWaveform = false;
    if (lifecycleUndo) {
        rememberActiveScenarioLocation();
        canvas_->setDocument(&project_, nullptr, &commandStack_);
    } else {
        changedWaveform = selectScenarioForHistoryState(historyStateBefore);
    }
    if (commandStack_.undo()) {
        observedCommandStateId_ = commandStack_.stateId();
        if (lifecycleUndo) {
            changedWaveform = restoreScenarioAfterLifecycle(
                lifecycle->second.beforeActiveScenarioId);
        }
        const auto cleanupFailure = synchronizeDirtyState();
        canvas_->invalidateRangeSequenceHistoryContext();
        canvas_->refreshModel();
        const auto restoredSelection = lifecycleUndo
            ? QString{}
            : canvas_->restoreSelectionForHistoryTransition(
                  historyStateBefore,
                  commandStack_.stateId());
        updateCommandActions();
        updateWindowTitle();
        auto message = dirty_
            ? tr("Undid %1 · Ctrl+Y to redo").arg(description)
            : projectFile_.isEmpty()
                ? tr("Undid %1 · all changes undone · Ctrl+Y to redo").arg(description)
                : tr("Undid %1 · back to saved version · Ctrl+Y to redo").arg(description);
        if (!restoredSelection.isEmpty()) {
            message += tr(" · %1").arg(restoredSelection);
        }
        if (changedWaveform) {
            message += tr(" - showing %1").arg(activeScenarioLabel());
        }
        if (!cleanupFailure.isEmpty()) {
            message += tr(" · recovery snapshot remains: %1").arg(cleanupFailure);
        }
        statusBar()->showMessage(message, cleanupFailure.isEmpty() ? 5'000 : 10'000);
    }
}

void MainWindow::redo()
{
    if (auto* editor = qobject_cast<QLineEdit*>(focusWidget());
        editor
        && editor->isVisibleTo(this)
        && editor->isEnabled()
        && !editor->isReadOnly()) {
        if (editor->isRedoAvailable()) editor->redo();
        updateCommandActions();
        return;
    }
    if (!pendingQuickLaneId_.isEmpty()) {
        canvas_->showQuickLaneSetupError(tr("Finish or cancel the current signal first."));
        return;
    }
    const auto description =
        QString::fromStdString(commandStack_.redoDescription());
    const auto historyStateBefore = commandStack_.stateId();
    const auto redoTargetStateId = commandStack_.redoTargetStateId();
    const auto lifecycle = redoTargetStateId
        ? scenarioHistoryTransitions_.find(*redoTargetStateId)
        : scenarioHistoryTransitions_.end();
    const auto lifecycleRedo = lifecycle != scenarioHistoryTransitions_.end()
        && lifecycle->second.beforeStateId == historyStateBefore;
    if (lifecycleRedo) {
        rememberActiveScenarioLocation();
        canvas_->setDocument(&project_, nullptr, &commandStack_);
    }
    if (commandStack_.redo()) {
        observedCommandStateId_ = commandStack_.stateId();
        const auto changedWaveform = lifecycleRedo
            ? restoreScenarioAfterLifecycle(
                  lifecycle->second.afterActiveScenarioId)
            : selectScenarioForHistoryState(observedCommandStateId_);
        const auto cleanupFailure = synchronizeDirtyState();
        canvas_->invalidateRangeSequenceHistoryContext();
        canvas_->refreshModel();
        const auto restoredSelection = lifecycleRedo
            ? QString{}
            : canvas_->restoreSelectionForHistoryTransition(
                  historyStateBefore,
                  commandStack_.stateId());
        updateCommandActions();
        updateWindowTitle();
        auto message = dirty_
            ? tr("Redid %1 · Ctrl+Z to undo").arg(description)
            : projectFile_.isEmpty()
                ? tr("Redid %1 · all changes undone · Ctrl+Z to undo").arg(description)
                : tr("Redid %1 · back to saved version · Ctrl+Z to undo").arg(description);
        if (!restoredSelection.isEmpty()) {
            message += tr(" · %1").arg(restoredSelection);
        }
        if (changedWaveform) {
            message += tr(" - showing %1").arg(activeScenarioLabel());
        }
        if (!cleanupFailure.isEmpty()) {
            message += tr(" · recovery snapshot remains: %1").arg(cleanupFailure);
        }
        statusBar()->showMessage(message, cleanupFailure.isEmpty() ? 5'000 : 10'000);
    }
}

void MainWindow::markEdited()
{
    const auto currentStateId = commandStack_.stateId();
    if (currentStateId == observedCommandStateId_) {
        ++externalRevision_;
    } else {
        if (const auto* scenario = activeScenario()) {
            commandScenarioIds_[currentStateId] = scenario->id;
        }
    }
    observedCommandStateId_ = currentStateId;
    (void)synchronizeDirtyState();
    updateCommandActions();
    updateWindowTitle();
}

QString MainWindow::synchronizeDirtyState()
{
    const auto currentStateId = commandStack_.stateId();
    dirty_ = !cleanCommandStateId_.has_value()
        || currentStateId != *cleanCommandStateId_
        || externalRevision_ != cleanExternalRevision_;
    if (dirty_) {
        scheduleAutosave();
        return {};
    }

    if (autosaveTimer_) autosaveTimer_->stop();
    ++autosaveGeneration_;
    autosavePending_ = false;
    const auto snapshotPath = autosavePathForProject(projectFile_, recoveryScope_);
    if (snapshotPath.isEmpty()
        || snapshotPath == autosaveInFlightPath_
        || !QFileInfo::exists(snapshotPath)
        || QFile::remove(snapshotPath)) {
        return {};
    }
    return snapshotPath;
}

void MainWindow::resetEditTracking(const bool clean)
{
    observedCommandStateId_ = commandStack_.stateId();
    commandScenarioIds_.clear();
    scenarioHistoryTransitions_.clear();
    externalRevision_ = 0;
    cleanExternalRevision_ = 0;
    if (clean) {
        cleanCommandStateId_ = observedCommandStateId_;
        dirty_ = false;
    } else {
        cleanCommandStateId_.reset();
        dirty_ = true;
    }
}

void MainWindow::updateSelection(const QString& laneId, const qint64 tick)
{
    Q_UNUSED(laneId)
    Q_UNUSED(tick)
    updateLaneOrderActions();
    updateWaveContext();
    updateSegmentActions();
    scheduleActiveScenarioLocationMemory();
}

void MainWindow::updateCommandActions()
{
    const auto* editor = qobject_cast<QLineEdit*>(focusWidget());
    const auto textUndoAvailable = editor
        && editor->isVisibleTo(this)
        && editor->isEnabled()
        && !editor->isReadOnly()
        && editor->isUndoAvailable();
    const auto textRedoAvailable = editor
        && editor->isVisibleTo(this)
        && editor->isEnabled()
        && !editor->isReadOnly()
        && editor->isRedoAvailable();
    const auto textSessionActive = editor
        && editor->isVisibleTo(this)
        && editor->isEnabled()
        && !editor->isReadOnly();
    undoAction_->setEnabled(
        textSessionActive ? textUndoAvailable : commandStack_.canUndo());
    redoAction_->setEnabled(
        textSessionActive ? textRedoAvailable : commandStack_.canRedo());
    undoAction_->setText(
        textSessionActive
            ? textUndoAvailable ? tr("Undo text edit") : tr("Undo")
            : commandStack_.canUndo()
            ? tr("Undo %1").arg(QString::fromStdString(commandStack_.undoDescription()))
            : tr("Undo"));
    redoAction_->setText(
        textSessionActive
            ? textRedoAvailable ? tr("Redo text edit") : tr("Redo")
            : commandStack_.canRedo()
            ? tr("Redo %1").arg(QString::fromStdString(commandStack_.redoDescription()))
            : tr("Redo"));
    undoAction_->setToolTip(
        textSessionActive
            ? textUndoAvailable
                ? tr("Undo the last change in the active text field")
                : tr("Nothing to undo in the active text field")
            : commandStack_.canUndo()
                ? tr("Undo %1").arg(
                      QString::fromStdString(
                          commandStack_.undoDescription()))
                : tr("Nothing to undo"));
    redoAction_->setToolTip(
        textSessionActive
            ? textRedoAvailable
                ? tr("Redo the last reverted change in the active text field")
                : tr("Nothing to redo in the active text field")
            : commandStack_.canRedo()
                ? tr("Redo %1").arg(
                      QString::fromStdString(
                          commandStack_.redoDescription()))
                : tr("Nothing to redo"));
    if (showHiddenLanesAction_) {
        const auto* scenario = activeScenario();
        const auto hiddenCount = scenario
            ? static_cast<std::size_t>(std::count_if(
                  scenario->lanes.begin(),
                  scenario->lanes.end(),
                  [](const Lane& lane) { return !lane.visible; }))
            : std::size_t{0};
        showHiddenLanesAction_->setVisible(hiddenCount > 0);
        showHiddenLanesAction_->setEnabled(hiddenCount > 0);
        showHiddenLanesAction_->setText(
            hiddenCount == 1
                ? tr("Show 1 hidden item")
                : tr("Show %1 hidden items").arg(
                    static_cast<qulonglong>(hiddenCount)));
    }
    updateLaneOrderActions();
    updateWaveContext();
    updateSegmentActions();
}

void MainWindow::updateWaveContext()
{
    if (!canvas_) return;
    if (goToTimeEdit_ && !goToTimeEdit_->hasFocus() && !preparingNavigation_) {
        syncGoToTimeEditor(true);
    }

    if (asyncTimingAction_) {
        const auto asynchronous = canvas_->asynchronousEditing();
        if (asyncTimingAction_->property("waveTimingIconAsync").toBool() != asynchronous) {
            asyncTimingAction_->setIcon(ui::icon(asynchronous ? ui::Icon::Async : ui::Icon::Sync, this));
            asyncTimingAction_->setProperty("waveTimingIconAsync", asynchronous);
        }
        const auto timing = canvas_->editTimingSummary();
        const auto clockSynchronized = timing.startsWith(
            tr("Sync"), Qt::CaseInsensitive);
        asyncTimingAction_->setText(
            tr("Timing: %1").arg(timing));
        asyncTimingAction_->setToolTip(
            canvas_->asynchronousEditing()
                ? tr("Current mode: %1. Left/Right and Shift+Left/Right move one tick. Click to return to clock-aligned one-beat editing.")
                      .arg(timing)
                : clockSynchronized
                    ? tr("Current mode: %1. Left/Right and Shift+Left/Right follow this associated-clock beat. Click to allow arbitrary tick offsets with light snapping.")
                          .arg(timing)
                    : tr("Current mode: %1. This signal has no associated clock, so edits use the fixed grid. Click to allow arbitrary tick offsets with light snapping.")
                          .arg(timing));
        asyncTimingAction_->setStatusTip(
            canvas_->asynchronousEditing()
                ? tr("Async timing is active; click for clock-aligned Sync editing")
                : clockSynchronized
                    ? tr("Clock-synchronized timing is active; click for arbitrary-tick Async editing")
                    : tr("Unclocked fixed-grid timing is active; click for arbitrary-tick Async editing"));
    }
}

void MainWindow::updateSegmentActions()
{
    if (!canvas_) return;
    const auto waveEdit = canvas_->tool() == WaveCanvas::Tool::WaveEdit;
    const auto* scenario = activeScenario();
    const auto selectedLaneId = canvas_->selectedLaneId().toStdString();
    const auto* selectedLane = scenario
        ? findLane(*scenario, selectedLaneId)
        : nullptr;
    const auto segmentSelected = waveEdit
        && !canvas_->selectedSegmentId().isEmpty()
        && !canvas_->selectedSegmentLaneId().isEmpty();
    const auto navigableLane = waveEdit
        && selectedLane
        && selectedLane->kind != LaneKind::Group
        && selectedLane->kind != LaneKind::Bit;

    if (segmentMenu_) {
        segmentMenu_->setEnabled(navigableLane || segmentSelected);
    }
    if (selectSegmentAtCursorAction_) {
        selectSegmentAtCursorAction_->setEnabled(navigableLane);
    }
    if (previousSegmentAction_) previousSegmentAction_->setEnabled(navigableLane);
    if (nextSegmentAction_) nextSegmentAction_->setEnabled(navigableLane);
    const auto configureSegmentAction =
        [this, segmentSelected](
            QAction* action,
            const WaveCanvas::SegmentAction segmentAction,
            const QString& baseText) {
            if (!action) return;
            const auto state =
                canvas_->selectedSegmentActionState(segmentAction);
            auto text = baseText;
            if (state.valid && state.relationRemovalCount > 0) {
                text += tr(" ⚠%1").arg(static_cast<qulonglong>(
                    state.relationRemovalCount));
            } else if (state.valid && !state.modelChanges) {
                text += tr(" · no change");
            } else if (state.applicable && !state.valid) {
                text += tr(" · unavailable");
            }
            action->setText(text);
            action->setEnabled(
                segmentSelected
                && state.valid
                && state.modelChanges);
            action->setToolTip(state.summary);
            action->setStatusTip(state.summary);
        };
    configureSegmentAction(
        moveSegmentEarlierAction_,
        WaveCanvas::SegmentAction::MoveEarlier,
        tr("Move Segment earlier"));
    configureSegmentAction(
        moveSegmentLaterAction_,
        WaveCanvas::SegmentAction::MoveLater,
        tr("Move Segment later"));
    configureSegmentAction(
        expandSegmentStartAction_,
        WaveCanvas::SegmentAction::ExpandStart,
        tr("Expand Segment start"));
    configureSegmentAction(
        trimSegmentStartAction_,
        WaveCanvas::SegmentAction::TrimStart,
        tr("Trim Segment start"));
    configureSegmentAction(
        expandSegmentEndAction_,
        WaveCanvas::SegmentAction::ExpandEnd,
        tr("Expand Segment end"));
    configureSegmentAction(
        trimSegmentEndAction_,
        WaveCanvas::SegmentAction::TrimEnd,
        tr("Trim Segment end"));
}

bool MainWindow::commitPendingEdits()
{
    if (!canvas_ || !canvas_->commitPendingInlineEdits()) return false;
    if (pendingQuickLaneId_.isEmpty()) return true;
    canvas_->showQuickLaneSetupError(
        tr("Finish or cancel the current signal before continuing."));
    return false;
}

void MainWindow::newProject()
{
    if (!commitPendingEdits()) return;
    if (!pendingQuickLaneId_.isEmpty()) cancelQuickLaneSetup(pendingQuickLaneId_);
    if (!confirmDiscardChanges()) return;
    rememberActiveScenarioLocation();

    auto replacement = makeBlankWaveProject();

    if (autosaveTimer_) autosaveTimer_->stop();
    ++autosaveGeneration_;
    autosavePending_ = false;
    canvas_->clearDocumentContexts();
    project_ = std::move(replacement);
    activeScenarioIndex_ = 0;
    projectFile_.clear();
    loadedProjectRevision_ = {};
    recoveryLoaded_ = false;
    commandStack_.clear();
    resetEditTracking(true);
    canvas_->setDocument(&project_, activeScenario(), &commandStack_);
    populateScenarioSelector();
    closeSignalFind(false);
    closeGoToTime(false);
    canvas_->setTool(WaveCanvas::Tool::WaveEdit);
    if (markerAction_) markerAction_->setChecked(false);
    if (relationAction_) relationAction_->setChecked(false);
    updateCommandActions();
    updateWindowTitle();
    resetProjectFileMonitoring();
    statusBar()->showMessage(
        tr("Blank 200 ns waveform ready · add CLK, BIT or BUS"),
        5'000);
}

void MainWindow::showHiddenLanes()
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    if (!scenario) return;
    const auto hiddenCount = static_cast<std::size_t>(std::count_if(
        scenario->lanes.begin(),
        scenario->lanes.end(),
        [](const Lane& lane) { return !lane.visible; }));
    if (hiddenCount == 0) {
        statusBar()->showMessage(tr("No hidden items"), 3'000);
        updateCommandActions();
        return;
    }

    try {
        if (!commandStack_.execute(
                std::make_unique<ShowHiddenLanesCommand>(*scenario))) {
            statusBar()->showMessage(tr("No hidden items"), 3'000);
            updateCommandActions();
            return;
        }
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot show hidden items"),
            QString::fromUtf8(exception.what()));
        return;
    }

    canvas_->refreshModel();
    markEdited();
    statusBar()->showMessage(
        hiddenCount == 1
            ? tr("Restored 1 hidden item · Ctrl+Z to undo")
            : tr("Restored %1 hidden items · Ctrl+Z to undo")
                  .arg(static_cast<qulonglong>(hiddenCount)),
        5'000);
}

void MainWindow::showHiddenLane(const QString& laneId)
{
    if (!canvas_ || laneId.isEmpty()) return;
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before restoring and selecting a hidden item"),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;

    auto* scenario = activeScenario();
    const auto* lane = scenario ? findLane(*scenario, laneId.toStdString()) : nullptr;
    if (!lane) return;
    const auto laneName = QString::fromStdString(lane->name);
    const auto showingGroup = lane->kind == LaneKind::Group;
    if (lane->visible) {
        statusBar()->showMessage(
            showingGroup
                ? tr("Group %1 is already visible").arg(laneName)
                : tr("Signal %1 is already visible").arg(laneName),
            3'000);
        return;
    }

    try {
        if (!commandStack_.execute(std::make_unique<ShowLaneCommand>(
                *scenario,
                lane->id))) {
            statusBar()->showMessage(
                showingGroup
                    ? tr("Group %1 is already visible").arg(laneName)
                    : tr("Signal %1 is already visible").arg(laneName),
                3'000);
            return;
        }
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot restore item"),
            QString::fromUtf8(exception.what()));
        return;
    }

    canvas_->refreshModel();
    markEdited();
    canvas_->revealLane(laneId);
    selectLaneItem(signalTree_, laneId);
    selectLaneItem(groupTree_, laneId);
    const auto remaining = static_cast<std::size_t>(std::count_if(
        scenario->lanes.begin(),
        scenario->lanes.end(),
        [](const Lane& candidate) { return !candidate.visible; }));
    const auto remainder = remaining == 0
        ? tr("no hidden items remain")
        : remaining == 1
            ? tr("1 hidden item remains")
            : tr("%1 hidden items remain").arg(static_cast<qulonglong>(remaining));
    statusBar()->showMessage(
        tr("Restored %1 %2 in its original position · selected · %3 · Ctrl+Z to undo")
            .arg(showingGroup ? tr("group") : tr("signal"), laneName, remainder),
        8'000);
}

void MainWindow::addQuickLane(const LaneKind kind)
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    if (!scenario
        || (kind != LaneKind::Clock
            && kind != LaneKind::Bit
            && kind != LaneKind::Bus)) {
        return;
    }
    if (!pendingQuickLaneId_.isEmpty()) {
        canvas_->showQuickLaneSetupError(tr("Press Enter or Esc before adding another signal."));
        return;
    }

    const auto draft = makeQuickLane(project_, *scenario, kind);
    const auto& lane = draft.lane;
    try {
        commandStack_.execute(quickLaneCommand(project_, *scenario, draft));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot add lane"),
            QString::fromUtf8(exception.what()));
        return;
    }

    quickLaneDirtyBefore_ = dirty_;
    pendingQuickLaneId_ = QString::fromStdString(lane.id);
    pendingQuickCommandSize_ = commandStack_.size();
    if (autosaveTimer_) autosaveTimer_->stop();
    ++autosaveGeneration_;
    if (autosaveWatcher_ && autosaveWatcher_->isRunning()) {
        autosavePending_ = quickLaneDirtyBefore_ && !projectFile_.isEmpty();
    }
    canvas_->refreshModel();
    updateCommandActions();
    canvas_->revealLocation(pendingQuickLaneId_, canvas_->cursorTick());

    QStringList clockLabels;
    QStringList clockIds;
    if (kind != LaneKind::Clock) {
        for (const auto& clock : project_.clockDomains) {
            clockLabels.push_back(QString::fromStdString(clock.name));
            clockIds.push_back(QString::fromStdString(clock.id));
        }
    }
    QString parameter;
    if (kind == LaneKind::Clock) {
        if (const auto* clock = findClock(project_, lane.clockDomainId)) {
            parameter = QString::fromStdString(formatTick(clock->period, project_.timeBase));
        }
    } else if (kind == LaneKind::Bus) {
        parameter = QString::number(lane.width);
    }
    canvas_->beginQuickLaneSetup(
        pendingQuickLaneId_,
        kind,
        QString::fromStdString(lane.name),
        parameter,
        clockLabels,
        clockIds,
        QString::fromStdString(lane.clockDomainId));
    statusBar()->clearMessage();
}

void MainWindow::completeQuickLaneSetup(
    const QString& laneId,
    const QString& name,
    const QString& parameter,
    const QString& clockId)
{
    auto* scenario = activeScenario();
    if (!scenario || laneId != pendingQuickLaneId_) return;
    if (commandStack_.size() != pendingQuickCommandSize_ || !commandStack_.canUndo()) {
        canvas_->showQuickLaneSetupError(
            tr("Another edit interrupted signal creation; undo it before continuing."));
        return;
    }
    auto* lane = findLane(*scenario, laneId.toStdString());
    if (!lane) {
        cancelQuickLaneSetup(laneId);
        return;
    }
    bool focusParameter = false;
    try {
        commandStack_.replaceLast(completeQuickLaneCommand(
            project_, *scenario, *lane, name, parameter, clockId, focusParameter));
    } catch (const std::exception& exception) {
        canvas_->showQuickLaneSetupError(QString::fromUtf8(exception.what()), focusParameter);
        return;
    }

    pendingQuickLaneId_.clear();
    pendingQuickCommandSize_ = 0;
    quickLaneDirtyBefore_ = false;
    canvas_->finishQuickLaneSetup();
    canvas_->refreshModel();
    markEdited();
    canvas_->revealLocation(laneId, canvas_->cursorTick());
    statusBar()->showMessage(
        tr("Added %1 · Ctrl+Z to undo").arg(name.trimmed()),
        5'000);
}

void MainWindow::cancelQuickLaneSetup(const QString& laneId)
{
    if (laneId.isEmpty() || laneId != pendingQuickLaneId_) return;
    if (commandStack_.size() != pendingQuickCommandSize_ || !commandStack_.canUndo()) {
        canvas_->showQuickLaneSetupError(
            tr("Another edit interrupted signal creation; undo it before canceling."));
        return;
    }
    try {
        if (!commandStack_.discardLast()) {
            canvas_->showQuickLaneSetupError(tr("The pending signal cannot be canceled."));
            return;
        }
    } catch (const std::exception& exception) {
        canvas_->showQuickLaneSetupError(QString::fromUtf8(exception.what()));
        return;
    }
    pendingQuickLaneId_.clear();
    pendingQuickCommandSize_ = 0;
    quickLaneDirtyBefore_ = false;
    observedCommandStateId_ = commandStack_.stateId();
    const auto cleanupFailure = synchronizeDirtyState();
    canvas_->finishQuickLaneSetup();
    canvas_->refreshModel();
    updateCommandActions();
    updateWindowTitle();
    statusBar()->showMessage(
        cleanupFailure.isEmpty()
            ? tr("Signal creation canceled")
            : tr("Signal creation canceled · recovery snapshot remains: %1")
                  .arg(cleanupFailure),
        cleanupFailure.isEmpty() ? 3'000 : 10'000);
}

Tick MainWindow::latestContentTick(const Scenario& scenario) const noexcept
{
    return latestWaveContentTick(scenario);
}

void MainWindow::changeScenarioDuration(const QString& value)
{
    auto* scenario = activeScenario();
    if (!scenario) return;
    QString error;
    std::optional<std::int64_t> unusedCycle;
    const auto duration = parseTimeText(
        value,
        project_.timeBase,
        nullptr,
        unusedCycle,
        error);
    if (!duration || *duration <= 0) {
        canvas_->showDurationEditError(
            error.isEmpty() ? tr("Timeline end must be greater than zero.") : error);
        return;
    }
    const auto required = latestContentTick(*scenario);
    if (*duration < required) {
        canvas_->showDurationEditError(
            tr("Timeline cannot end before existing content at %1.")
                .arg(QString::fromStdString(formatTick(required, project_.timeBase))));
        return;
    }
    if (*duration == scenario->duration) {
        canvas_->refreshModel();
        statusBar()->showMessage(tr("Timeline end is unchanged"), 2'000);
        return;
    }
    try {
        commandStack_.execute(std::make_unique<ChangeScenarioDurationCommand>(
            *scenario,
            *duration));
    } catch (const std::exception& exception) {
        canvas_->showDurationEditError(QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    canvas_->fitScenario();
    markEdited();
    statusBar()->showMessage(
        tr("Timeline end changed to %1 · Ctrl+Z to undo")
            .arg(QString::fromStdString(formatTick(*duration, project_.timeBase))),
        5'000);
}
void MainWindow::addGroup()
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    if (!scenario) return;
    const auto defaultName = uniqueLaneName(*scenario, "Group");
    const auto name = promptNewGroupName(
        this,
        *scenario,
        tr("Create group"),
        tr("Name the empty Group. Signals can be dragged onto its header after creation."),
        defaultName);
    if (!name) {
        statusBar()->showMessage(tr("Group creation cancelled"), 3'000);
        return;
    }

    Lane group;
    group.id = makeStableId("group");
    group.name = *name;
    group.kind = LaneKind::Group;
    group.color = randomReadableLaneColor(*scenario);
    group.height = 40;
    try {
        commandStack_.execute(std::make_unique<AddLaneCommand>(
            *scenario,
            group));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot add group"),
            QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    markEdited();
    canvas_->revealLocation(
        QString::fromStdString(group.id),
        canvas_->cursorTick());
    selectLaneItem(signalTree_, QString::fromStdString(group.id));
    selectLaneItem(groupTree_, QString::fromStdString(group.id));
    statusBar()->showMessage(
        tr("Created empty group %1 · drag signals onto its header or use Move to group · Ctrl+Z to undo")
            .arg(QString::fromStdString(group.name)),
        8'000);
}

void MainWindow::duplicateSelectedLane()
{
    if (canvas_ && canvas_->hasExplicitRangeSelection()) {
        canvas_->duplicateSelectionAfter();
        return;
    }
    if (canvas_ && canvas_->hasLaneHeaderSelection()) {
        const auto laneIds = canvas_->selectedLaneIds();
        if (laneIds.size() > 1) {
            duplicateLanesById(laneIds);
            return;
        }
    }
    duplicateLaneById(selectedLaneIdForEditing());
}

void MainWindow::duplicateLaneById(const QString& laneId)
{
    if (!canvas_ || laneId.isEmpty()) return;
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before duplicating a whole signal"),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;

    auto* scenario = activeScenario();
    if (!scenario) return;
    const auto source = std::find_if(
        scenario->lanes.begin(),
        scenario->lanes.end(),
        [&laneId](const Lane& lane) {
            return lane.id == laneId.toStdString();
        });
    if (source == scenario->lanes.end()) return;
    if (source->kind == LaneKind::Group) {
        statusBar()->showMessage(
            tr("Select a signal, not a group, before duplicating"),
            4'000);
        return;
    }

    const auto sourceName = QString::fromStdString(source->name);
    const auto insertionIndex = static_cast<std::size_t>(
        std::distance(scenario->lanes.begin(), source)) + 1;
    Lane duplicate = *source;
    duplicate.id = makeStableId("lane");
    const auto duplicateBaseName = source->name + "_copy";
    duplicate.name = uniqueLaneName(*scenario, duplicateBaseName);
    duplicate.color = randomReadableLaneColor(*scenario, source->color);
    duplicate.visible = true;
    for (auto& segment : duplicate.segments) {
        segment.id = makeStableId("segment");
    }

    std::optional<ClockDomain> duplicateClock;
    if (duplicate.kind == LaneKind::Clock) {
        const auto* sourceClock = findClock(project_, source->clockDomainId);
        if (!sourceClock) {
            ui::MessageBox::warning(
                this,
                tr("Cannot duplicate clock"),
                tr("The selected clock does not reference a valid clock domain."));
            return;
        }
        duplicateClock = *sourceClock;
        duplicateClock->id = makeStableId("clock");
        duplicateClock->name = duplicate.name;
        duplicate.clockDomainId = duplicateClock->id;
    }

    try {
        if (duplicateClock) {
            commandStack_.execute(std::make_unique<DuplicateLaneCommand>(
                project_,
                *scenario,
                duplicate,
                *duplicateClock,
                insertionIndex));
        } else {
            commandStack_.execute(std::make_unique<DuplicateLaneCommand>(
                *scenario,
                duplicate,
                insertionIndex));
        }
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot duplicate signal"),
            QString::fromUtf8(exception.what()));
        return;
    }

    canvas_->refreshModel();
    markEdited();
    const auto duplicateId = QString::fromStdString(duplicate.id);
    canvas_->revealLocation(duplicateId, canvas_->cursorTick());
    selectLaneItem(signalTree_, duplicateId);
    selectLaneItem(groupTree_, duplicateId);
    auto result = tr("Duplicated %1 as %2 below the source · waveform and properties copied")
                      .arg(sourceName, QString::fromStdString(duplicate.name));
    if (duplicateClock) result.append(tr(" · independent clock settings"));
    result.append(tr(" · Ctrl+Z to undo · F2 renames"));
    statusBar()->showMessage(result, 6'000);
}

void MainWindow::duplicateLanesById(const QStringList& laneIds)
{
    if (!canvas_ || laneIds.size() < 2) {
        if (laneIds.size() == 1) duplicateLaneById(laneIds.front());
        return;
    }
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before duplicating whole signals"),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;

    auto* scenario = activeScenario();
    if (!scenario) return;
    std::vector<const Lane*> sources;
    sources.reserve(static_cast<std::size_t>(laneIds.size()));
    std::size_t insertionIndex = 0;
    for (auto index = std::size_t{0};
         index < scenario->lanes.size();
         ++index) {
        const auto& candidate = scenario->lanes[index];
        const auto candidateId = QString::fromStdString(candidate.id);
        if (!laneIds.contains(candidateId)) continue;
        if (candidate.kind == LaneKind::Group
            || !candidate.visible
            || !canvas_->isLaneDisplayed(candidateId)) {
            statusBar()->showMessage(
                tr("The selected signals changed before they could be duplicated"),
                5'000);
            updateLaneOrderActions();
            return;
        }
        sources.push_back(&candidate);
        insertionIndex = index + 1;
    }
    if (sources.size()
        != static_cast<std::size_t>(laneIds.size())) {
        statusBar()->showMessage(
            tr("The selected signals changed before they could be duplicated"),
            5'000);
        updateLaneOrderActions();
        return;
    }

    const auto activeSourceId = canvas_->selectedLaneId().toStdString();
    auto planningScenario = *scenario;
    std::vector<Lane> duplicates;
    std::vector<ClockDomain> duplicateClocks;
    QStringList duplicateIds;
    duplicates.reserve(sources.size());
    duplicateIds.reserve(laneIds.size());
    auto activeDuplicateId = QString{};
    for (const auto* source : sources) {
        Lane duplicate = *source;
        duplicate.id = makeStableId("lane");
        duplicate.name = uniqueLaneName(
            planningScenario,
            source->name + "_copy");
        duplicate.color = randomReadableLaneColor(
            planningScenario,
            source->color);
        duplicate.visible = true;
        for (auto& segment : duplicate.segments) {
            segment.id = makeStableId("segment");
        }

        if (duplicate.kind == LaneKind::Clock) {
            const auto* sourceClock =
                findClock(project_, source->clockDomainId);
            if (!sourceClock) {
                statusBar()->showMessage(
                    tr("A selected Clock no longer references valid clock settings; no signals were duplicated"),
                    6'000);
                return;
            }
            auto duplicateClock = *sourceClock;
            duplicateClock.id = makeStableId("clock");
            duplicateClock.name = duplicate.name;
            duplicate.clockDomainId = duplicateClock.id;
            duplicateClocks.push_back(std::move(duplicateClock));
        }

        const auto duplicateId =
            QString::fromStdString(duplicate.id);
        if (source->id == activeSourceId) {
            activeDuplicateId = duplicateId;
        }
        duplicateIds.push_back(duplicateId);
        planningScenario.lanes.push_back(duplicate);
        duplicates.push_back(std::move(duplicate));
    }
    if (activeDuplicateId.isEmpty()) {
        activeDuplicateId = duplicateIds.front();
    }

    const auto beforeStateId = commandStack_.stateId();
    canvas_->beginCommandSelectionTransition(beforeStateId);
    try {
        commandStack_.execute(
            std::make_unique<DuplicateLanesCommand>(
                project_,
                *scenario,
                duplicates,
                duplicateClocks,
                insertionIndex));
    } catch (const std::exception& exception) {
        canvas_->cancelCommandSelectionTransition();
        ui::MessageBox::warning(
            this,
            tr("Cannot duplicate selected signals"),
            QString::fromUtf8(exception.what()));
        return;
    }

    canvas_->refreshModel();
    canvas_->selectLaneHeaders(
        duplicateIds,
        activeDuplicateId);
    canvas_->finishCommandSelectionTransition(
        commandStack_.stateId());
    markEdited();
    selectLaneItem(signalTree_, activeDuplicateId);
    selectLaneItem(groupTree_, activeDuplicateId);
    updateLaneOrderActions();

    auto result = tr("Duplicated %1 selected signals as one block below the last source · waveforms, properties, and Group memberships copied")
                      .arg(duplicateIds.size());
    if (!duplicateClocks.empty()) {
        result.append(
            tr(" · %1 Clock signal(s) use independent settings")
                .arg(static_cast<qulonglong>(
                    duplicateClocks.size())));
    }
    result.append(
        tr(" · Event and Relation links not copied · one Undo step · Ctrl+Z to undo"));
    statusBar()->showMessage(result, 9'000);
}

void MainWindow::renameLaneById(const QString& laneId)
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    const auto* lane = scenario ? findLane(*scenario, laneId.toStdString()) : nullptr;
    if (!lane) return;
    if (!pendingQuickLaneId_.isEmpty()) {
        canvas_->showQuickLaneSetupError(tr("Press Enter or Esc before renaming another signal."));
        return;
    }
    canvas_->beginLaneRename(laneId, QString::fromStdString(lane->name));
}

void MainWindow::completeLaneRename(const QString& laneId, const QString& requestedName)
{
    auto* scenario = activeScenario();
    auto* lane = scenario ? findLane(*scenario, laneId.toStdString()) : nullptr;
    if (!lane) {
        canvas_->finishLaneRename();
        statusBar()->showMessage(tr("The item being renamed is no longer available."), 4'000);
        return;
    }
    const auto renamingGroup = lane->kind == LaneKind::Group;

    const auto name = requestedName.trimmed();
    if (name.isEmpty()) {
        canvas_->showLaneRenameError(
            renamingGroup
                ? tr("Group name cannot be empty.")
                : tr("Signal name cannot be empty."));
        return;
    }
    const auto duplicate = std::any_of(
        scenario->lanes.begin(),
        scenario->lanes.end(),
        [&laneId, &name](const Lane& candidate) {
            return candidate.id != laneId.toStdString()
                && QString::compare(
                       QString::fromStdString(candidate.name),
                       name,
                       Qt::CaseInsensitive)
                    == 0;
        });
    if (duplicate) {
        canvas_->showLaneRenameError(
            renamingGroup
                ? tr("Another lane or group already uses this name.")
                : tr("Another signal already uses this name."));
        return;
    }

    const auto previousName = QString::fromStdString(lane->name);
    if (name == previousName) {
        canvas_->finishLaneRename();
        statusBar()->showMessage(
            renamingGroup ? tr("Group name unchanged") : tr("Signal name unchanged"),
            3'000);
        return;
    }

    auto replacement = *lane;
    replacement.name = name.toStdString();
    try {
        commandStack_.execute(std::make_unique<ChangeLaneCommand>(
            project_, *scenario, lane->id, std::move(replacement)));
    } catch (const std::exception& exception) {
        canvas_->showLaneRenameError(QString::fromUtf8(exception.what()));
        return;
    }

    canvas_->finishLaneRename();
    canvas_->refreshModel();
    markEdited();
    statusBar()->showMessage(
        renamingGroup
            ? tr("Renamed group %1 to %2 · Ctrl+Z to undo").arg(previousName, name)
            : tr("Renamed %1 to %2 · Ctrl+Z to undo").arg(previousName, name),
        5'000);
}

QString MainWindow::selectedLaneIdForEditing() const
{
    const auto itemLaneId = [](const QTreeWidgetItem* item) {
        return item ? item->data(0, Qt::UserRole).toString() : QString{};
    };
    if (groupTree_ && groupTree_->hasFocus()) {
        const auto laneId = itemLaneId(groupTree_->currentItem());
        if (!laneId.isEmpty()) return laneId;
    }
    if (signalTree_ && signalTree_->hasFocus()) {
        const auto laneId = itemLaneId(signalTree_->currentItem());
        if (!laneId.isEmpty()) return laneId;
    }
    if (canvas_) {
        const auto laneId = canvas_->selectedLaneId();
        if (!laneId.isEmpty()) return laneId;
    }
    if (signalTree_) {
        const auto laneId = itemLaneId(signalTree_->currentItem());
        if (!laneId.isEmpty()) return laneId;
    }
    return groupTree_ ? itemLaneId(groupTree_->currentItem()) : QString{};
}

void MainWindow::removeSelectedLane()
{
    if (canvas_ && canvas_->hasLaneHeaderSelection()) {
        const auto laneIds = canvas_->selectedLaneIds();
        if (laneIds.size() > 1) {
            removeLanesById(laneIds);
            return;
        }
    }
    removeLaneById(selectedLaneIdForEditing());
}

void MainWindow::removeLaneById(const QString& laneId)
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    const auto* lane = scenario ? findLane(*scenario, laneId.toStdString()) : nullptr;
    if (!lane) return;

    const auto removedLaneId = lane->id;
    const auto removedLaneName = QString::fromStdString(lane->name);
    const auto removingGroup = lane->kind == LaneKind::Group;
    std::vector<std::string> removedEventIds;
    for (const auto& event : scenario->events) {
        if (event.laneId == removedLaneId) removedEventIds.push_back(event.id);
    }
    const auto removedRelationCount = static_cast<std::size_t>(std::count_if(
        scenario->relations.begin(),
        scenario->relations.end(),
        [&removedEventIds](const Relation& relation) {
            const auto removed = [&removedEventIds](const std::string& eventId) {
                return std::find(
                           removedEventIds.begin(),
                           removedEventIds.end(),
                           eventId)
                    != removedEventIds.end();
            };
            return removed(relation.sourceEventId)
                || removed(relation.targetEventId);
        }));
    const auto ungroupedMemberCount = removingGroup
        ? static_cast<std::size_t>(std::count_if(
              scenario->lanes.begin(),
              scenario->lanes.end(),
              [&removedLaneId](const Lane& candidate) {
                  return candidate.groupId == removedLaneId;
              }))
        : std::size_t{0};
    const auto quantity = [this](const std::size_t count, const QString& noun) {
        return tr("%1 %2%3")
            .arg(static_cast<qulonglong>(count))
            .arg(noun)
            .arg(count == 1 ? QString{} : QStringLiteral("s"));
    };
    QStringList removedEffects;
    if (!removedEventIds.empty()) {
        removedEffects.append(quantity(removedEventIds.size(), tr("event")));
    }
    if (removedRelationCount > 0) {
        removedEffects.append(quantity(removedRelationCount, tr("relation")));
    }

    auto message = removingGroup
        ? tr("Remove group \"%1\"?").arg(removedLaneName)
        : tr("Remove lane \"%1\"?").arg(removedLaneName);
    if (ungroupedMemberCount > 0) {
        message += tr(" %1 will remain and become ungrouped.")
                       .arg(quantity(ungroupedMemberCount, tr("member signal")));
    }
    if (!removedEffects.isEmpty()) {
        message += tr(" This also removes %1.")
                       .arg(removedEffects.join(QStringLiteral(", ")));
    }
    message += tr(" You can undo this with Ctrl+Z.");
    if (ui::MessageBox::question(
            this,
            tr("Remove lane or group"),
            message,
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel)
        != QMessageBox::Yes) {
        return;
    }
    try {
        commandStack_.execute(std::make_unique<RemoveLaneCommand>(
            project_,
            *scenario,
            removedLaneId));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot remove lane"),
            QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    updateSelection(QString{}, canvas_->cursorTick());
    markEdited();

    QStringList results;
    for (const auto& effect : removedEffects) {
        results.append(tr("%1 removed").arg(effect));
    }
    if (ungroupedMemberCount > 0) {
        results.append(tr("%1 ungrouped").arg(
            quantity(ungroupedMemberCount, tr("member signal"))));
    }
    auto result = removingGroup
        ? tr("Removed group %1").arg(removedLaneName)
        : tr("Removed %1").arg(removedLaneName);
    if (!results.isEmpty()) {
        result += tr(" · %1").arg(results.join(QStringLiteral(", ")));
    }
    result += tr(" · Ctrl+Z to undo");
    statusBar()->showMessage(result, 5'000);
}

void MainWindow::removeLanesById(const QStringList& laneIds)
{
    if (!canvas_ || laneIds.size() < 2) {
        if (laneIds.size() == 1) removeLaneById(laneIds.front());
        return;
    }
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before removing whole signals"),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;

    auto* scenario = activeScenario();
    if (!scenario) return;
    std::vector<std::string> orderedIds;
    QStringList names;
    orderedIds.reserve(static_cast<std::size_t>(laneIds.size()));
    for (const auto& lane : scenario->lanes) {
        const auto candidateId = QString::fromStdString(lane.id);
        if (lane.kind != LaneKind::Group
            && laneIds.contains(candidateId)
            && std::find(orderedIds.begin(), orderedIds.end(), lane.id)
                == orderedIds.end()) {
            orderedIds.push_back(lane.id);
            names.push_back(QString::fromStdString(lane.name));
        }
    }
    if (orderedIds.size() != static_cast<std::size_t>(laneIds.size())) {
        statusBar()->showMessage(
            tr("The selected signals changed before they could be removed"),
            5'000);
        return;
    }

    const auto selected = [&orderedIds](const std::string& laneId) {
        return std::find(orderedIds.begin(), orderedIds.end(), laneId)
            != orderedIds.end();
    };
    std::vector<std::string> removedEventIds;
    for (const auto& event : scenario->events) {
        if (selected(event.laneId)) removedEventIds.push_back(event.id);
    }
    const auto removedRelationCount = static_cast<std::size_t>(std::count_if(
        scenario->relations.begin(),
        scenario->relations.end(),
        [&removedEventIds](const Relation& relation) {
            const auto removed = [&removedEventIds](const std::string& eventId) {
                return std::find(
                           removedEventIds.begin(),
                           removedEventIds.end(),
                           eventId)
                    != removedEventIds.end();
            };
            return removed(relation.sourceEventId)
                || removed(relation.targetEventId);
        }));
    const auto quantity = [this](const std::size_t count, const QString& noun) {
        return tr("%1 %2%3")
            .arg(static_cast<qulonglong>(count))
            .arg(noun)
            .arg(count == 1 ? QString{} : QStringLiteral("s"));
    };
    QStringList removedEffects;
    if (!removedEventIds.empty()) {
        removedEffects.append(quantity(removedEventIds.size(), tr("event")));
    }
    if (removedRelationCount > 0) {
        removedEffects.append(quantity(removedRelationCount, tr("relation")));
    }

    auto message = tr("Remove %1 selected signals: %2?")
        .arg(static_cast<qulonglong>(orderedIds.size()))
        .arg(names.join(QStringLiteral(", ")));
    if (!removedEffects.isEmpty()) {
        message += tr(" This also removes %1.")
                       .arg(removedEffects.join(QStringLiteral(", ")));
    }
    message += tr(" You can undo this with Ctrl+Z.");
    if (ui::MessageBox::question(
            this,
            tr("Remove selected signals"),
            message,
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel)
        != QMessageBox::Yes) {
        return;
    }

    const auto beforeStateId = commandStack_.stateId();
    canvas_->beginCommandSelectionTransition(beforeStateId);
    try {
        commandStack_.execute(std::make_unique<RemoveLanesCommand>(
            project_,
            *scenario,
            orderedIds));
    } catch (const std::exception& exception) {
        canvas_->cancelCommandSelectionTransition();
        ui::MessageBox::warning(
            this,
            tr("Cannot remove selected signals"),
            QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    updateSelection({}, canvas_->cursorTick());
    canvas_->finishCommandSelectionTransition(commandStack_.stateId());
    markEdited();

    QStringList results;
    for (const auto& effect : removedEffects) {
        results.append(tr("%1 removed").arg(effect));
    }
    auto result = tr("Removed %1 selected signals")
        .arg(static_cast<qulonglong>(orderedIds.size()));
    if (!results.isEmpty()) {
        result += tr(" · %1").arg(results.join(QStringLiteral(", ")));
    }
    result += tr(" · Ctrl+Z to undo");
    statusBar()->showMessage(result, 8'000);
}

void MainWindow::showLaneContextMenu(
    const QString& laneId,
    const QPoint& globalPosition)
{
    const auto* scenario = activeScenario();
    const auto* lane = scenario ? findLane(*scenario, laneId.toStdString()) : nullptr;
    if (!lane) return;

    ElaMenu menu(this);
    menu.setObjectName(QStringLiteral("LaneHeaderContextMenu"));
    menu.setToolTipsVisible(true);
    if (lane->kind == LaneKind::Group) {
        const auto collapsed = canvas_->isGroupCollapsed(laneId);
        const auto collapsible = std::any_of(
            scenario->lanes.begin(),
            scenario->lanes.end(),
            [lane](const Lane& candidate) {
                return candidate.visible
                    && candidate.kind != LaneKind::Group
                    && candidate.groupId == lane->id;
            });
        auto* toggle = menu.addAction(
            collapsed ? tr("Expand group") : tr("Collapse group"));
        toggle->setObjectName(QStringLiteral("GroupCollapseExpandAction"));
        toggle->setEnabled(collapsible);
        toggle->setToolTip(
            !collapsible
                ? tr("This group has no visible member signals")
                : collapsed
                    ? tr("Show this group's visible member signals")
                    : tr("Temporarily hide this group's member signals from the canvas"));
        connect(toggle, &QAction::triggered, this, [this, laneId, collapsed] {
            canvas_->setGroupCollapsed(laneId, !collapsed);
        });
        menu.exec(globalPosition);
        return;
    }
    QStringList selectedLaneIds{laneId};
    if (canvas_) {
        const auto canvasSelection = canvas_->selectedLaneIds();
        if (canvasSelection.size() > 1 && canvasSelection.contains(laneId)) {
            selectedLaneIds.clear();
            for (const auto& candidate : scenario->lanes) {
                const auto candidateId = QString::fromStdString(candidate.id);
                if (candidate.kind != LaneKind::Group
                    && candidate.visible
                    && canvasSelection.contains(candidateId)
                    && canvas_->isLaneDisplayed(candidateId)) {
                    selectedLaneIds.push_back(candidateId);
                }
            }
        }
    }
    if (selectedLaneIds.isEmpty()) selectedLaneIds = {laneId};
    const auto batchSelection = selectedLaneIds.size() > 1;

    const auto* clipboardMime = QApplication::clipboard()->mimeData();
    if (canvas_
        && clipboardMime
        && clipboardMime->hasFormat(
            QByteArrayLiteral("application/x-wave-workbench-range+json"))) {
        const auto [pasteEnabled, pasteToolTip] =
            canvas_->selectedLanePasteAvailability();
        const auto targetLabel = batchSelection
            ? tr("%1 selected signals").arg(selectedLaneIds.size())
            : QString::fromStdString(lane->name);
        const auto pasteTime = QString::fromStdString(
            formatTick(canvas_->cursorTick(), project_.timeBase));
        auto* paste = menu.addAction(
            tr("Paste copied range into %1 at %2")
                .arg(targetLabel, pasteTime));
        paste->setObjectName(
            QStringLiteral("PasteRangeIntoLaneSelectionAction"));
        paste->setShortcut(QKeySequence::Paste);
        paste->setEnabled(pasteEnabled);
        paste->setToolTip(pasteToolTip);
        auto pasteStatusTip = pasteToolTip;
        pasteStatusTip.replace(QLatin1Char('\n'), QStringLiteral(" · "));
        paste->setStatusTip(pasteStatusTip);
        connect(
            paste,
            &QAction::triggered,
            this,
            [this] { canvas_->pasteAtCursor(); });
        menu.addSeparator();
    }

    if (lane->kind == LaneKind::Clock && !batchSelection) {
        auto* parameters = menu.addAction(tr("Clock frequency / period..."));
        parameters->setObjectName(QStringLiteral("QuickLaneParametersAction"));
        connect(parameters, &QAction::triggered, this, [this, laneId] {
            editClockForLane(laneId);
        });
        menu.addSeparator();
    }
    auto* groupMenu = menu.addMenu(
        batchSelection
            ? tr("Move selected signals to group")
            : tr("Move to group"));
    groupMenu->setObjectName(QStringLiteral("LaneGroupMenu"));
    groupMenu->setToolTipsVisible(true);
    auto* ungroup = groupMenu->addAction(tr("No group"));
    ungroup->setObjectName(QStringLiteral("RemoveLaneFromGroupAction"));
    ungroup->setCheckable(true);
    const auto allUngrouped = std::all_of(
        selectedLaneIds.begin(),
        selectedLaneIds.end(),
        [scenario](const QString& selectedId) {
            const auto* selected = findLane(*scenario, selectedId.toStdString());
            return selected && selected->groupId.empty();
        });
    const auto anyGrouped = std::any_of(
        selectedLaneIds.begin(),
        selectedLaneIds.end(),
        [scenario](const QString& selectedId) {
            const auto* selected = findLane(*scenario, selectedId.toStdString());
            return selected && !selected->groupId.empty();
        });
    ungroup->setChecked(allUngrouped);
    ungroup->setEnabled(anyGrouped);
    ungroup->setToolTip(
        allUngrouped
            ? batchSelection
                ? tr("All selected signals are already outside every group")
                : tr("This signal is already outside every group")
            : batchSelection
                ? tr("Keep signal order and remove group membership from all selected signals")
                : tr("Keep the signal at its current position and remove its group membership"));
    connect(ungroup, &QAction::triggered, this, [this, selectedLaneIds] {
        setLanesGroupById(selectedLaneIds, {});
    });

    groupMenu->addSeparator();
    for (const auto& candidate : scenario->lanes) {
        if (candidate.kind != LaneKind::Group || !candidate.visible) continue;
        auto* assign = groupMenu->addAction(
            QString::fromStdString(candidate.name));
        assign->setObjectName(QStringLiteral("AssignLaneGroupAction"));
        assign->setData(QString::fromStdString(candidate.id));
        assign->setCheckable(true);
        const auto allInCandidate = std::all_of(
            selectedLaneIds.begin(),
            selectedLaneIds.end(),
            [scenario, &candidate](const QString& selectedId) {
                const auto* selected =
                    findLane(*scenario, selectedId.toStdString());
                return selected && selected->groupId == candidate.id;
            });
        assign->setChecked(allInCandidate);
        assign->setToolTip(
            allInCandidate
                ? batchSelection
                    ? tr("All selected signals already belong to this group")
                    : tr("This signal already belongs to this group")
                : batchSelection
                    ? tr("Move all selected signals below this group's current members in one undoable step")
                    : tr("Move the signal below this group's current members in one undoable step"));
        connect(
            assign,
            &QAction::triggered,
            this,
            [this,
             selectedLaneIds,
             groupId = QString::fromStdString(candidate.id)] {
                setLanesGroupById(selectedLaneIds, groupId);
            });
    }
    if (!groupMenu->actions().last()->isSeparator()) {
        groupMenu->addSeparator();
    }
    auto* createGroup = groupMenu->addAction(
        batchSelection
            ? tr("New group with selected signals…")
            : tr("New group with this signal…"));
    createGroup->setObjectName(
        QStringLiteral("CreateGroupWithLaneAction"));
    createGroup->setToolTip(
        batchSelection
            ? tr("Name a new Group and move all selected signals into it in one undoable step")
            : tr("Name a new Group and make this signal its first member in one undoable step"));
    connect(createGroup, &QAction::triggered, this, [this, selectedLaneIds] {
        createGroupWithLanes(selectedLaneIds);
    });
    menu.addSeparator();
    auto* duplicate = menu.addAction(
        batchSelection
            ? tr("Duplicate selected signals")
            : tr("Duplicate signal"));
    duplicate->setObjectName(QStringLiteral("DuplicateLaneContextAction"));
    duplicate->setToolTip(
        batchSelection
            ? tr("Copy all selected signals and waveforms as one block below the last source")
            : tr("Copy this signal and its waveform immediately below the source"));
    connect(duplicate, &QAction::triggered, this, [this, laneId, selectedLaneIds] {
        if (selectedLaneIds.size() > 1) {
            duplicateLanesById(selectedLaneIds);
        } else {
            duplicateLaneById(laneId);
        }
    });
    auto* remove = menu.addAction(
        batchSelection
            ? tr("Remove selected signals…")
            : tr("Remove signal…"));
    remove->setObjectName(QStringLiteral("RemoveLaneContextAction"));
    remove->setToolTip(
        batchSelection
            ? tr("Preview dependencies, then remove all selected signals as one undoable edit")
            : tr("Preview dependencies, then remove this signal as one undoable edit"));
    connect(remove, &QAction::triggered, this, [this, laneId, selectedLaneIds] {
        if (selectedLaneIds.size() > 1) {
            removeLanesById(selectedLaneIds);
        } else {
            removeLaneById(laneId);
        }
    });
    menu.exec(globalPosition);
}

void MainWindow::setLaneGroupById(
    const QString& laneId,
    const QString& groupId)
{
    setLanesGroupById(QStringList{laneId}, groupId);
}

void MainWindow::setLanesGroupById(
    const QStringList& laneIds,
    const QString& groupId)
{
    if (!canvas_ || laneIds.isEmpty()) return;
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before moving whole signals"),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;

    auto* scenario = activeScenario();
    if (!scenario) return;
    std::vector<std::string> orderedIds;
    QStringList orderedLaneIds;
    orderedIds.reserve(static_cast<std::size_t>(laneIds.size()));
    for (const auto& candidate : scenario->lanes) {
        const auto candidateId = QString::fromStdString(candidate.id);
        if (candidate.kind != LaneKind::Group
            && laneIds.contains(candidateId)
            && std::find(
                   orderedIds.begin(),
                   orderedIds.end(),
                   candidate.id)
                == orderedIds.end()) {
            orderedIds.push_back(candidate.id);
            orderedLaneIds.push_back(candidateId);
        }
    }
    if (orderedIds.empty()) return;

    auto activeLaneId = canvas_->selectedLaneId();
    if (!orderedLaneIds.contains(activeLaneId)) {
        activeLaneId = orderedLaneIds.front();
    }
    const auto* activeLane =
        findLane(*scenario, activeLaneId.toStdString());
    if (!activeLane) return;
    const auto laneName = QString::fromStdString(activeLane->name);
    const auto previousGroupId = activeLane->groupId;
    const auto* previousGroup = previousGroupId.empty()
        ? nullptr
        : findLane(*scenario, previousGroupId);
    const auto previousGroupName = previousGroup
        ? QString::fromStdString(previousGroup->name)
        : tr("its previous group");

    const auto targetId = groupId.toStdString();
    const auto* targetGroup = targetId.empty()
        ? nullptr
        : findLane(*scenario, targetId);
    if (!targetId.empty()
        && (!targetGroup
            || targetGroup->kind != LaneKind::Group
            || !targetGroup->visible)) {
        statusBar()->showMessage(
            tr("The target group is no longer visible"),
            4'000);
        return;
    }
    const auto targetGroupName = targetGroup
        ? QString::fromStdString(targetGroup->name)
        : QString{};
    const auto changedSignalCount = static_cast<std::size_t>(std::count_if(
        orderedIds.begin(),
        orderedIds.end(),
        [scenario, &targetId](const std::string& selectedId) {
            const auto* selected = findLane(*scenario, selectedId);
            return selected
                && (targetId.empty()
                        ? !selected->groupId.empty()
                        : selected->groupId != targetId);
        }));
    const auto existingTargetMembers = targetGroup
        ? static_cast<std::size_t>(std::count_if(
              scenario->lanes.begin(),
              scenario->lanes.end(),
              [&targetId, &orderedIds](const Lane& candidate) {
                  return std::find(
                             orderedIds.begin(),
                             orderedIds.end(),
                             candidate.id)
                          == orderedIds.end()
                      && candidate.groupId == targetId;
              }))
        : std::size_t{0};

    bool changed = false;
    try {
        changed = commandStack_.execute(std::make_unique<SetLanesGroupCommand>(
            *scenario,
            orderedIds,
            targetId));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            orderedIds.size() == 1
                ? tr("Cannot move signal to group")
                : tr("Cannot move selected signals to group"),
            QString::fromUtf8(exception.what()));
        return;
    }
    if (!changed) {
        statusBar()->showMessage(
            orderedIds.size() > 1
                ? targetGroup
                    ? tr("All %1 selected signals are already in group %2")
                          .arg(static_cast<qulonglong>(orderedIds.size()))
                          .arg(targetGroupName)
                    : tr("All %1 selected signals are already outside every group")
                          .arg(static_cast<qulonglong>(orderedIds.size()))
                : targetGroup
                ? tr("%1 is already in group %2")
                      .arg(laneName, targetGroupName)
                : tr("%1 is already outside every group")
                      .arg(laneName),
            4'000);
        updateCommandActions();
        return;
    }

    canvas_->refreshModel();
    markEdited();
    if (orderedLaneIds.size() > 1) {
        canvas_->selectLaneHeaders(orderedLaneIds, activeLaneId);
    } else {
        canvas_->revealLocation(activeLaneId, canvas_->cursorTick());
    }
    selectLaneItem(signalTree_, activeLaneId);
    selectLaneItem(groupTree_, activeLaneId);
    if (orderedIds.size() > 1) {
        statusBar()->showMessage(
            targetGroup
                ? tr("Placed %1 selected signals in group %2 · %3 moved · %4 already there · Ctrl+Z to undo")
                      .arg(static_cast<qulonglong>(orderedIds.size()))
                      .arg(targetGroupName)
                      .arg(static_cast<qulonglong>(changedSignalCount))
                      .arg(static_cast<qulonglong>(
                          orderedIds.size() - changedSignalCount))
                : tr("Removed group membership from %1 of %2 selected signals · signal order unchanged · Ctrl+Z to undo")
                      .arg(static_cast<qulonglong>(changedSignalCount))
                      .arg(static_cast<qulonglong>(orderedIds.size())),
            8'000);
        return;
    }
    statusBar()->showMessage(
        targetGroup
            ? tr("Moved %1 to group %2 · placed after %3 existing member signal(s) · Ctrl+Z to undo")
                  .arg(laneName, targetGroupName)
                  .arg(static_cast<qulonglong>(existingTargetMembers))
            : tr("Removed %1 from group %2 · signal order unchanged · Ctrl+Z to undo")
                  .arg(laneName, previousGroupName),
        7'000);
}

void MainWindow::createGroupWithLane(const QString& laneId)
{
    createGroupWithLanes(QStringList{laneId});
}

void MainWindow::createGroupWithLanes(const QStringList& laneIds)
{
    if (!canvas_ || laneIds.isEmpty()) return;
    if (canvas_->hasExplicitRangeSelection()) {
        statusBar()->showMessage(
            tr("Esc clears the selected range before grouping whole signals"),
            5'000);
        return;
    }
    if (!commitPendingEdits()) return;

    auto* scenario = activeScenario();
    if (!scenario) return;
    std::vector<std::string> orderedIds;
    QStringList orderedLaneIds;
    orderedIds.reserve(static_cast<std::size_t>(laneIds.size()));
    for (const auto& candidate : scenario->lanes) {
        const auto candidateId = QString::fromStdString(candidate.id);
        if (candidate.kind != LaneKind::Group
            && laneIds.contains(candidateId)
            && std::find(
                   orderedIds.begin(),
                   orderedIds.end(),
                   candidate.id)
                == orderedIds.end()) {
            orderedIds.push_back(candidate.id);
            orderedLaneIds.push_back(candidateId);
        }
    }
    if (orderedIds.empty()) return;

    auto activeLaneId = canvas_->selectedLaneId();
    if (!orderedLaneIds.contains(activeLaneId)) {
        activeLaneId = orderedLaneIds.front();
    }
    const auto* lane = findLane(*scenario, activeLaneId.toStdString());
    if (!lane) return;
    const auto laneName = QString::fromStdString(lane->name);
    const auto previousGroup = lane->groupId.empty()
        ? nullptr
        : findLane(*scenario, lane->groupId);
    const auto previousGroupName = previousGroup
        ? QString::fromStdString(previousGroup->name)
        : QString{};
    std::set<std::string> previousGroupIds;
    for (const auto& selectedId : orderedIds) {
        const auto* selected = findLane(*scenario, selectedId);
        if (selected && !selected->groupId.empty()) {
            previousGroupIds.insert(selected->groupId);
        }
    }
    const auto defaultName = uniqueLaneName(
        *scenario,
        lane->name + "_group");
    auto description = orderedIds.size() == 1
        ? tr("Create a Group immediately above %1 and make this signal its first member.")
              .arg(laneName)
        : tr("Create a Group immediately above the first of %1 selected signals and move all of them into it.")
              .arg(static_cast<qulonglong>(orderedIds.size()));
    if (orderedIds.size() == 1 && previousGroup) {
        description.append(
            tr(" It will leave %1.").arg(previousGroupName));
    } else if (!previousGroupIds.empty()) {
        description.append(
            tr(" The selection will leave %1 existing group(s).")
                .arg(static_cast<qulonglong>(previousGroupIds.size())));
    }
    const auto name = promptNewGroupName(
        this,
        *scenario,
        orderedIds.size() == 1
            ? tr("Create group with %1").arg(laneName)
            : tr("Create group with %1 selected signals")
                  .arg(static_cast<qulonglong>(orderedIds.size())),
        description,
        defaultName);
    if (!name) {
        statusBar()->showMessage(
            orderedIds.size() == 1
                ? tr("Group creation cancelled · %1 unchanged").arg(laneName)
                : tr("Group creation cancelled · %1 selected signals unchanged")
                      .arg(static_cast<qulonglong>(orderedIds.size())),
            3'000);
        return;
    }

    Lane group;
    group.id = makeStableId("group");
    group.name = *name;
    group.kind = LaneKind::Group;
    group.color = randomReadableLaneColor(*scenario);
    group.height = 40;
    try {
        commandStack_.execute(
            std::make_unique<CreateGroupWithLanesCommand>(
                *scenario,
                group,
                orderedIds));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot create group"),
            QString::fromUtf8(exception.what()));
        return;
    }

    canvas_->refreshModel();
    markEdited();
    if (orderedLaneIds.size() > 1) {
        canvas_->selectLaneHeaders(orderedLaneIds, activeLaneId);
    } else {
        canvas_->revealLocation(activeLaneId, canvas_->cursorTick());
    }
    selectLaneItem(signalTree_, activeLaneId);
    selectLaneItem(groupTree_, QString::fromStdString(group.id));
    if (orderedIds.size() > 1) {
        auto message = tr("Created group %1 with %2 selected signals")
                           .arg(QString::fromStdString(group.name))
                           .arg(static_cast<qulonglong>(orderedIds.size()));
        if (!previousGroupIds.empty()) {
            message.append(
                tr(" · moved from %1 existing group(s)")
                    .arg(static_cast<qulonglong>(previousGroupIds.size())));
        }
        message.append(
            tr(" · one Undo step · Ctrl+Z to undo · drag more signals onto the group"));
        statusBar()->showMessage(message, 9'000);
        return;
    }
    auto message = tr("Created group %1 with %2 as its first member")
                       .arg(
                           QString::fromStdString(group.name),
                           laneName);
    if (previousGroup) {
        message.append(
            tr(" · moved from %1").arg(previousGroupName));
    }
    message.append(
        tr(" · Ctrl+Z to undo · drag more signals onto the group"));
    statusBar()->showMessage(message, 8'000);
}

void MainWindow::editClockForLane(const QString& laneId)
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    auto* lane = scenario ? findLane(*scenario, laneId.toStdString()) : nullptr;
    if (!lane || lane->kind != LaneKind::Clock) return;

    const auto laneName = QString::fromStdString(lane->name);
    bool changed = false;
    const auto* original = findClock(project_, lane->clockDomainId);
    if (!original) {
        ui::MessageBox::warning(
            this,
            tr("Cannot edit clock"),
            tr("The clock lane does not reference a valid clock domain."));
        return;
    }
    const auto edited = promptClockParameters(this, project_, *original);
    if (!edited) return;
    const auto& replacement = *edited;
    const auto periodLabel = QString::fromStdString(
        formatTick(replacement.period, project_.timeBase));
    try {
        changed = commandStack_.execute(std::make_unique<ChangeClockCommand>(
            project_, *scenario, original->id, replacement));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(this, tr("Cannot change clock"), QString::fromUtf8(exception.what()));
        return;
    }
    const auto resultSummary = tr("%1 · period %2 · phase %3 · duty %4/%5 · %6 edge")
        .arg(laneName, periodLabel)
        .arg(QString::fromStdString(
            formatTick(replacement.phase, project_.timeBase)))
        .arg(replacement.dutyCycle.numerator)
        .arg(replacement.dutyCycle.denominator)
        .arg(replacement.activeEdge == ClockEdge::Rising
             ? tr("rising")
             : tr("falling"));

    if (changed) {
        canvas_->refreshModel();
        markEdited();
    }
    canvas_->revealLocation(laneId, canvas_->cursorTick());
    statusBar()->showMessage(
        changed
            ? resultSummary + tr(" · Ctrl+Z to undo")
            : resultSummary + tr(" · no properties changed"),
        5'000);
}

void MainWindow::moveSelectedLaneUp()
{
    moveSelectedLaneBy(-1);
}

void MainWindow::moveSelectedLaneDown()
{
    moveSelectedLaneBy(1);
}

std::optional<std::size_t> MainWindow::batchLaneStepInsertionSlot(
    const Scenario& scenario,
    const QStringList& laneIds,
    const int offset) const
{
    if (!canvas_
        || laneIds.size() < 2
        || (offset != -1 && offset != 1)
        || scenario.lanes.empty()) {
        return std::nullopt;
    }

    std::vector<bool> selected(scenario.lanes.size(), false);
    auto selectedCount = std::size_t{0};
    for (const auto& laneId : laneIds) {
        const auto id = laneId.toStdString();
        auto matchCount = std::size_t{0};
        auto matchIndex = std::size_t{0};
        for (auto index = std::size_t{0};
             index < scenario.lanes.size();
             ++index) {
            if (scenario.lanes[index].id != id) continue;
            ++matchCount;
            matchIndex = index;
        }
        if (matchCount != 1
            || selected[matchIndex]
            || !scenario.lanes[matchIndex].visible
            || scenario.lanes[matchIndex].kind == LaneKind::Group
            || !canvas_->isLaneDisplayed(laneId)) {
            return std::nullopt;
        }
        selected[matchIndex] = true;
        ++selectedCount;
    }
    if (selectedCount != static_cast<std::size_t>(laneIds.size())) {
        return std::nullopt;
    }

    const auto first = std::find(selected.begin(), selected.end(), true);
    const auto last = std::find(selected.rbegin(), selected.rend(), true);
    if (first == selected.end() || last == selected.rend()) {
        return std::nullopt;
    }
    const auto firstIndex = static_cast<std::size_t>(
        std::distance(selected.begin(), first));
    const auto lastIndex = scenario.lanes.size() - 1
        - static_cast<std::size_t>(
            std::distance(selected.rbegin(), last));

    if (offset < 0) {
        for (auto index = firstIndex; index > 0;) {
            --index;
            if (selected[index]) continue;
            if (canvas_->isLaneDisplayed(
                    QString::fromStdString(
                        scenario.lanes[index].id))) {
                return index;
            }
        }
        return std::nullopt;
    }

    for (auto index = lastIndex + 1;
         index < scenario.lanes.size();
         ++index) {
        if (selected[index]) continue;
        if (canvas_->isLaneDisplayed(
                QString::fromStdString(
                    scenario.lanes[index].id))) {
            return index + 1;
        }
    }
    return std::nullopt;
}

void MainWindow::moveSelectedLaneBy(const int offset)
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    if (scenario
        && canvas_
        && canvas_->hasLaneHeaderSelection()
        && canvas_->selectedLaneIds().size() > 1) {
        const auto selectedLaneIds = canvas_->selectedLaneIds();
        std::vector<std::string> orderedLaneIds;
        orderedLaneIds.reserve(
            static_cast<std::size_t>(
                selectedLaneIds.size()));
        for (const auto& lane : scenario->lanes) {
            if (!selectedLaneIds.contains(
                    QString::fromStdString(lane.id))) {
                continue;
            }
            if (!lane.visible
                || lane.kind == LaneKind::Group
                || !canvas_->isLaneDisplayed(
                    QString::fromStdString(lane.id))) {
                statusBar()->showMessage(
                    tr("The selected signals changed before they could be reordered"),
                    5'000);
                updateLaneOrderActions();
                return;
            }
            orderedLaneIds.push_back(lane.id);
        }
        if (orderedLaneIds.size()
            != static_cast<std::size_t>(
                selectedLaneIds.size())) {
            statusBar()->showMessage(
                tr("The selected signals changed before they could be reordered"),
                5'000);
            updateLaneOrderActions();
            return;
        }

        const auto insertionSlot = batchLaneStepInsertionSlot(
            *scenario,
            selectedLaneIds,
            offset);
        if (!insertionSlot) {
            statusBar()->showMessage(
                offset < 0
                    ? tr("The selected signals are already at the visible top boundary")
                    : tr("The selected signals are already at the visible bottom boundary"),
                4'000);
            updateLaneOrderActions();
            return;
        }

        const auto activeLaneId = canvas_->selectedLaneId();
        const auto beforeStateId = commandStack_.stateId();
        canvas_->beginCommandSelectionTransition(beforeStateId);
        try {
            if (!commandStack_.execute(
                    std::make_unique<MoveLanesCommand>(
                        *scenario,
                        orderedLaneIds,
                        *insertionSlot))) {
                canvas_->cancelCommandSelectionTransition();
                statusBar()->showMessage(
                    tr("The selected signals already occupy that visible position"),
                    4'000);
                updateLaneOrderActions();
                return;
            }
        } catch (const std::exception& exception) {
            canvas_->cancelCommandSelectionTransition();
            ui::MessageBox::warning(
                this,
                tr("Cannot reorder selected signals"),
                QString::fromUtf8(exception.what()));
            return;
        }

        canvas_->refreshModel();
        QStringList reorderedIds;
        reorderedIds.reserve(selectedLaneIds.size());
        for (const auto& lane : scenario->lanes) {
            if (std::find(
                    orderedLaneIds.begin(),
                    orderedLaneIds.end(),
                    lane.id)
                != orderedLaneIds.end()) {
                reorderedIds.push_back(
                    QString::fromStdString(lane.id));
            }
        }
        canvas_->selectLaneHeaders(
            reorderedIds,
            activeLaneId);
        canvas_->finishCommandSelectionTransition(
            commandStack_.stateId());
        markEdited();
        selectLaneItem(signalTree_, activeLaneId);
        selectLaneItem(groupTree_, activeLaneId);
        updateLaneOrderActions();
        statusBar()->showMessage(
            offset < 0
                ? tr("Moved %1 selected signals one visible row up · relative order and Group memberships kept · Ctrl+Z to undo")
                      .arg(selectedLaneIds.size())
                : tr("Moved %1 selected signals one visible row down · relative order and Group memberships kept · Ctrl+Z to undo")
                      .arg(selectedLaneIds.size()),
            6'000);
        return;
    }

    const auto laneId = selectedLaneIdForEditing();
    if (!scenario || laneId.isEmpty() || offset == 0) return;
    const auto iterator = std::find_if(
        scenario->lanes.begin(),
        scenario->lanes.end(),
        [&laneId](const Lane& lane) {
            return lane.id == laneId.toStdString();
        });
    if (iterator == scenario->lanes.end()) return;
    const auto currentIndex = static_cast<std::ptrdiff_t>(
        std::distance(scenario->lanes.begin(), iterator));
    const auto destinationIndex = currentIndex + offset;
    const auto laneName = QString::fromStdString(iterator->name);
    if (destinationIndex < 0
        || destinationIndex >= static_cast<std::ptrdiff_t>(scenario->lanes.size())) {
        statusBar()->showMessage(tr("The selected lane is already at the display boundary."), 4'000);
        updateLaneOrderActions();
        return;
    }
    try {
        commandStack_.execute(std::make_unique<MoveLaneCommand>(
            *scenario,
            laneId.toStdString(),
            static_cast<std::size_t>(destinationIndex)));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot reorder lane"),
            QString::fromUtf8(exception.what()));
        return;
    }
    const auto tick = canvas_->cursorTick();
    canvas_->refreshModel();
    markEdited();
    canvas_->revealLocation(laneId, tick);
    selectLaneItem(signalTree_, laneId);
    selectLaneItem(groupTree_, laneId);
    updateLaneOrderActions();
    statusBar()->showMessage(
        tr("Moved %1: position %2 -> %3. Ctrl+Z to undo.")
            .arg(laneName)
            .arg(currentIndex + 1)
            .arg(destinationIndex + 1),
        5'000);
}

void MainWindow::updateLaneOrderActions()
{
    if (cutRangeAction_) {
        const auto toolTip =
            tr("Copy and clear the selected time range as one undo command");
        cutRangeAction_->setToolTip(toolTip);
        cutRangeAction_->setStatusTip(toolTip);
    }
    if (moveLaneUpAction_) {
        moveLaneUpAction_->setEnabled(false);
        moveLaneUpAction_->setText(
            tr("Move selected lane &up"));
        moveLaneUpAction_->setToolTip(
            tr("Move the selected lane or group one position earlier in display order"));
    }
    if (moveLaneDownAction_) {
        moveLaneDownAction_->setEnabled(false);
        moveLaneDownAction_->setText(
            tr("Move selected lane &down"));
        moveLaneDownAction_->setToolTip(
            tr("Move the selected lane or group one position later in display order"));
    }
    if (duplicateLaneAction_) {
        duplicateLaneAction_->setEnabled(false);
        duplicateLaneAction_->setText(
            tr("&Duplicate selected signal"));
        duplicateLaneAction_->setToolTip(
            tr("Copy the selected signal, properties, and waveform below the source"));
        duplicateLaneAction_->setStatusTip(
            duplicateLaneAction_->toolTip());
    }
    if (removeLaneAction_) {
        removeLaneAction_->setEnabled(false);
        removeLaneAction_->setText(tr("&Remove selected lane / group…"));
    }
    const auto* scenario = activeScenario();
    if (scenario
        && canvas_
        && canvas_->hasExplicitRangeSelection()) {
        if (cutRangeAction_) {
            const auto [clearEnabled, clearToolTip] =
                canvas_->selectedRangeClearAvailability();
            const auto toolTip = clearEnabled
                ? tr("Copy the selected range, then clear its source as one undo command\n%1")
                      .arg(clearToolTip)
                : tr("Copy the selected range; the source already uses implicit values, so Cut will not remove waveform values\n%1")
                      .arg(clearToolTip);
            cutRangeAction_->setToolTip(toolTip);
            auto statusTip = toolTip;
            statusTip.replace(QLatin1Char('\n'), QStringLiteral(" · "));
            cutRangeAction_->setStatusTip(statusTip);
        }
        if (duplicateLaneAction_) {
            const auto [repeatEnabled, repeatToolTip] =
                canvas_->selectedRangeRepeatAvailability();
            const auto relationRemovalCount =
                canvas_->selectedRangeRepeatRelationRemovalCount();
            duplicateLaneAction_->setEnabled(repeatEnabled);
            duplicateLaneAction_->setText(
                relationRemovalCount > 0
                    ? tr("&Duplicate selected range after · removes %1 relation(s)")
                          .arg(static_cast<qulonglong>(
                              relationRemovalCount))
                    : tr("&Duplicate selected range after"));
            duplicateLaneAction_->setToolTip(repeatToolTip);
            auto repeatStatusTip = repeatToolTip;
            repeatStatusTip.replace(
                QLatin1Char('\n'),
                QStringLiteral(" · "));
            duplicateLaneAction_->setStatusTip(repeatStatusTip);
        }
        return;
    }
    if (scenario
        && canvas_
        && canvas_->hasLaneHeaderSelection()
        && canvas_->selectedLaneIds().size() > 1) {
        const auto selectedLaneIds = canvas_->selectedLaneIds();
        const auto allVisibleSignals = std::all_of(
            selectedLaneIds.begin(),
            selectedLaneIds.end(),
            [scenario](const QString& selectedId) {
                const auto* lane =
                    findLane(*scenario, selectedId.toStdString());
                return lane
                    && lane->visible
                    && lane->kind != LaneKind::Group;
            });
        if (!allVisibleSignals) return;
        if (moveLaneUpAction_) {
            moveLaneUpAction_->setText(
                tr("Move %1 selected signals &up")
                    .arg(selectedLaneIds.size()));
            moveLaneUpAction_->setToolTip(
                tr("Move all selected signals together one visible row earlier; keep their relative order and Group memberships"));
            moveLaneUpAction_->setEnabled(
                batchLaneStepInsertionSlot(
                    *scenario,
                    selectedLaneIds,
                    -1)
                    .has_value());
        }
        if (moveLaneDownAction_) {
            moveLaneDownAction_->setText(
                tr("Move %1 selected signals &down")
                    .arg(selectedLaneIds.size()));
            moveLaneDownAction_->setToolTip(
                tr("Move all selected signals together one visible row later; keep their relative order and Group memberships"));
            moveLaneDownAction_->setEnabled(
                batchLaneStepInsertionSlot(
                    *scenario,
                    selectedLaneIds,
                    1)
                    .has_value());
        }
        if (duplicateLaneAction_) {
            duplicateLaneAction_->setEnabled(true);
            duplicateLaneAction_->setText(
                tr("&Duplicate %1 selected signals")
                    .arg(selectedLaneIds.size()));
            duplicateLaneAction_->setToolTip(
                tr("Copy the selected signals and waveforms as one block below the last source; one Ctrl+Z removes the block"));
        }
        if (removeLaneAction_) {
            removeLaneAction_->setEnabled(true);
            removeLaneAction_->setText(
                tr("&Remove %1 selected signals…").arg(
                    selectedLaneIds.size()));
        }
        return;
    }
    const auto laneId = selectedLaneIdForEditing().toStdString();
    if (!scenario || laneId.empty()) return;
    const auto iterator = std::find_if(
        scenario->lanes.begin(),
        scenario->lanes.end(),
        [&laneId](const Lane& lane) {
            return lane.id == laneId;
        });
    if (iterator == scenario->lanes.end()) return;
    if (duplicateLaneAction_) {
        duplicateLaneAction_->setEnabled(
            iterator->visible && iterator->kind != LaneKind::Group);
        duplicateLaneAction_->setText(
            tr("&Duplicate selected signal"));
        duplicateLaneAction_->setToolTip(
            tr("Copy the selected signal, properties, and waveform below the source"));
    }
    if (removeLaneAction_) {
        removeLaneAction_->setEnabled(true);
        removeLaneAction_->setText(
            iterator->kind == LaneKind::Group
                ? tr("&Remove selected group…")
                : tr("&Remove selected signal…"));
    }
    const auto index = std::distance(scenario->lanes.begin(), iterator);
    if (moveLaneUpAction_) moveLaneUpAction_->setEnabled(index > 0);
    if (moveLaneDownAction_) {
        moveLaneDownAction_->setEnabled(std::next(iterator) != scenario->lanes.end());
    }
}

void MainWindow::editSelectedClock()
{
    const auto* item = clockTree_ ? clockTree_->currentItem() : nullptr;
    if (!item) return;
    const auto clockId = item->data(0, Qt::UserRole).toString().toStdString();
    editClockById(clockId);
}

void MainWindow::editClockById(const std::string& clockId)
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    if (!scenario) return;
    const auto* original = findClock(project_, clockId);
    if (!original) return;

    ui::Dialog dialog(this);
    dialog.setWindowTitle(tr("Edit clock domain"));
    auto* layout = new ui::FormLayout(&dialog);
    auto* name = ui::lineEdit(QString::fromStdString(original->name));
    auto* period = ui::lineEdit(
        QString::fromStdString(formatTick(original->period, project_.timeBase)));
    auto* phase = ui::lineEdit(
        QString::fromStdString(formatTick(original->phase, project_.timeBase)));
    auto* numerator = ui::lineEdit(
        QString::number(original->dutyCycle.numerator));
    numerator->setObjectName(QStringLiteral("ClockDomainDutyNumeratorEdit"));
    numerator->setValidator(new PositiveInt64Validator(1, numerator));
    auto* denominator = ui::lineEdit(
        QString::number(original->dutyCycle.denominator));
    denominator->setObjectName(QStringLiteral("ClockDomainDutyDenominatorEdit"));
    denominator->setValidator(new PositiveInt64Validator(2, denominator));
    auto* edge = ui::comboBox();
    edge->addItem(tr("Rising"), static_cast<int>(ClockEdge::Rising));
    edge->addItem(tr("Falling"), static_cast<int>(ClockEdge::Falling));
    edge->setCurrentIndex(original->activeEdge == ClockEdge::Rising ? 0 : 1);
    auto* reset = ui::lineEdit(QString::fromStdString(original->resetRelation));
    layout->addRow(tr("Name"), name);
    layout->addRow(tr("Period"), period);
    layout->addRow(tr("Phase"), phase);
    layout->addRow(tr("Duty numerator"), numerator);
    layout->addRow(tr("Duty denominator"), denominator);
    layout->addRow(tr("Active edge"), edge);
    layout->addRow(tr("Reset / disable condition"), reset);
    auto* buttons = ui::buttonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;

    QString parseError;
    std::optional<std::int64_t> unusedCycle;
    const auto parsedPeriod = parseTimeText(
        period->text(),
        project_.timeBase,
        nullptr,
        unusedCycle,
        parseError);
    unusedCycle.reset();
    const auto parsedPhase = parseError.isEmpty()
        ? parseTimeText(
            phase->text(),
            project_.timeBase,
            nullptr,
            unusedCycle,
            parseError)
        : std::optional<Tick>{};
    if (!parseError.isEmpty() || !parsedPeriod || *parsedPeriod <= 0 || !parsedPhase) {
        ui::MessageBox::warning(
            this,
            tr("Invalid clock"),
            parseError.isEmpty()
                ? tr("Clock period must be positive and phase must be an exact integer tick.")
                : parseError);
        return;
    }
    bool numeratorValid = false;
    const auto parsedNumerator =
        numerator->text().trimmed().toLongLong(&numeratorValid);
    bool denominatorValid = false;
    const auto parsedDenominator =
        denominator->text().trimmed().toLongLong(&denominatorValid);
    if (!numeratorValid
        || parsedNumerator < 1
        || !denominatorValid
        || parsedDenominator < 2
        || parsedNumerator >= parsedDenominator) {
        ui::MessageBox::warning(
            this,
            tr("Invalid clock"),
            tr("Duty numerator and denominator must be positive 64-bit integers, with the numerator smaller than the denominator."));
        return;
    }

    auto replacement = *original;
    replacement.name = name->text().trimmed().toStdString();
    replacement.period = *parsedPeriod;
    replacement.phase = *parsedPhase;
    replacement.dutyCycle = {parsedNumerator, parsedDenominator};
    replacement.dutyCycle.normalize();
    replacement.activeEdge = static_cast<ClockEdge>(edge->currentData().toInt());
    replacement.resetRelation = reset->text().trimmed().toStdString();
    try {
        commandStack_.execute(std::make_unique<ChangeClockCommand>(
            project_,
            *scenario,
            clockId,
            std::move(replacement)));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(
            this,
            tr("Cannot change clock"),
            QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    markEdited();
}

void MainWindow::addEvent()
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    if (!scenario) return;
    auto* lane = findLane(*scenario, canvas_->selectedLaneId().toStdString());
    if (!lane || lane->kind == LaneKind::Clock || lane->kind == LaneKind::Group) {
        const auto iterator = std::find_if(
            scenario->lanes.begin(),
            scenario->lanes.end(),
            [](const Lane& candidate) {
                return candidate.kind != LaneKind::Clock
                    && candidate.kind != LaneKind::Group;
            });
        if (iterator == scenario->lanes.end()) return;
        lane = &*iterator;
    }

    auto value = std::string{"0"};
    const auto covering = std::find_if(
        lane->segments.begin(),
        lane->segments.end(),
        [tick = canvas_->cursorTick()](const Segment& segment) {
            return segment.start <= tick && tick < segment.end;
        });
    if (lane->kind == LaneKind::Bit) {
        value = covering != lane->segments.end() && covering->value == "0" ? "1" : "0";
    } else {
        bool accepted = false;
        const auto entered = ui::InputDialog::getText(
            this,
            tr("Add event"),
            tr("Value for %1:").arg(QString::fromStdString(lane->name)),
            QLineEdit::Normal,
            covering == lane->segments.end()
                ? QStringLiteral("0")
                : QString::fromStdString(covering->value),
            &accepted);
        if (!accepted) return;
        value = entered.toStdString();
    }

    Event event;
    event.id = makeStableId("event");
    event.laneId = lane->id;
    event.tick = canvas_->cursorTick();
    event.action = EventAction::Drive;
    event.value = std::move(value);
    event.clockDomainId = lane->clockDomainId;
    event.description = "Scenario step";
    try {
        commandStack_.execute(std::make_unique<AddEventCommand>(*scenario, event));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(this, tr("Cannot add event"), QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    markEdited();
}

void MainWindow::removeSelectedEvent()
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    const auto row = eventTable_->currentRow();
    if (!scenario || row < 0 || !eventTable_->item(row, 0)) return;
    const auto eventId = eventTable_->item(row, 0)->data(Qt::UserRole).toString();
    if (eventId.isEmpty()) return;
    try {
        commandStack_.execute(std::make_unique<RemoveEventCommand>(
            *scenario,
            eventId.toStdString()));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(this, tr("Cannot remove event"), QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    markEdited();
}

void MainWindow::eventCellChanged(const int row, const int column)
{
    if (populatingTables_) return;
    auto* scenario = activeScenario();
    if (!scenario || row < 0 || !eventTable_->item(row, 0)) return;
    const auto eventId = eventTable_->item(row, 0)->data(Qt::UserRole).toString().toStdString();
    const auto* original = findEvent(*scenario, eventId);
    if (!original) {
        populateBottomTables();
        return;
    }
    auto replacement = *original;
    const auto text = eventTable_->item(row, column)
        ? eventTable_->item(row, column)->text().trimmed()
        : QString{};
    QString error;

    switch (column) {
    case 0: {
        const auto* lane = findLane(*scenario, replacement.laneId);
        const auto* clock = !replacement.clockDomainId.empty()
            ? findClock(project_, replacement.clockDomainId)
            : lane ? findClock(project_, lane->clockDomainId) : nullptr;
        const auto tick = parseTimeText(
            text,
            project_.timeBase,
            clock,
            replacement.cycle,
            error);
        if (tick) replacement.tick = *tick;
        break;
    }
    case 1: {
        auto normalized = text.toLower();
        normalized.replace(QLatin1Char(' '), QLatin1Char('-'));
        const auto action = eventActionFromString(normalized.toStdString());
        if (!action) error = tr("Unknown event action.");
        else replacement.action = *action;
        break;
    }
    case 2: {
        const auto iterator = std::find_if(
            scenario->lanes.begin(),
            scenario->lanes.end(),
            [&text](const Lane& lane) {
                return QString::fromStdString(lane.id) == text
                    || QString::fromStdString(lane.name) == text;
            });
        if (iterator == scenario->lanes.end()) error = tr("Unknown target lane.");
        else replacement.laneId = iterator->id;
        break;
    }
    case 3:
        replacement.value = text.toStdString();
        break;
    case 4:
        replacement.expectedResult = text.toStdString();
        break;
    case 5: {
        if (text.isEmpty()) {
            replacement.clockDomainId.clear();
            replacement.cycle.reset();
            break;
        }
        const auto iterator = std::find_if(
            project_.clockDomains.begin(),
            project_.clockDomains.end(),
            [&text](const ClockDomain& clock) {
                return QString::fromStdString(clock.id) == text
                    || QString::fromStdString(clock.name) == text;
            });
        if (iterator == project_.clockDomains.end()) error = tr("Unknown clock domain.");
        else replacement.clockDomainId = iterator->id;
        break;
    }
    case 6:
        replacement.description = text.toStdString();
        break;
    default:
        return;
    }

    if (!error.isEmpty()) {
        ui::MessageBox::warning(this, tr("Invalid event edit"), error);
        populateBottomTables();
        return;
    }
    try {
        commandStack_.execute(std::make_unique<ChangeEventCommand>(
            *scenario,
            eventId,
            std::move(replacement)));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(this, tr("Invalid event edit"), QString::fromUtf8(exception.what()));
        populateBottomTables();
        return;
    }
    canvas_->refreshModel();
    markEdited();
    selectEventRow(QString::fromStdString(eventId));
}

void MainWindow::revealSelectedEvent()
{
    const auto row = eventTable_->currentRow();
    const auto* scenario = activeScenario();
    if (!scenario || row < 0 || !eventTable_->item(row, 0)) return;
    const auto id = eventTable_->item(row, 0)->data(Qt::UserRole).toString().toStdString();
    const auto* event = findEvent(*scenario, id);
    if (event && !event->laneId.empty()) {
        canvas_->revealLocation(QString::fromStdString(event->laneId), event->tick);
    }
}

void MainWindow::selectEventRow(const QString& eventId)
{
    if (!eventTable_) return;
    for (int row = 0; row < eventTable_->rowCount(); ++row) {
        const auto* item = eventTable_->item(row, 0);
        if (item && item->data(Qt::UserRole).toString() == eventId) {
            eventTable_->selectRow(row);
            eventTable_->scrollToItem(item);
            return;
        }
    }
}

void MainWindow::selectRelationRow(const QString& relationId)
{
    if (!relationTable_) return;
    populateRelationTable();
    if (relationId.isEmpty()) return;
    for (int row = 0; row < relationTable_->rowCount(); ++row) {
        const auto* item = relationTable_->item(row, 0);
        if (item
            && item->data(Qt::UserRole + 2).toString() == relationId) {
            relationTable_->selectRow(row);
            relationTable_->scrollToItem(item);
            return;
        }
    }
}

void MainWindow::revealValidationIssue(const int row, const int column)
{
    Q_UNUSED(column)
    if (!validationTable_ || row < 0 || !validationTable_->item(row, 0)) return;
    const auto* item = validationTable_->item(row, 0);
    const auto laneId = item->data(Qt::UserRole).toString();
    const auto tick = item->data(Qt::UserRole + 1).toLongLong();
    if (!laneId.isEmpty()) canvas_->revealLocation(laneId, tick);
}

void MainWindow::relationCellChanged(const int row, const int column)
{
    if (populatingTables_ || row < 0 || !relationTable_->item(row, 0)) return;
    auto* scenario = activeScenario();
    if (!scenario) return;
    const auto relationId = relationTable_->item(row, 0)
                                ->data(Qt::UserRole + 2)
                                .toString()
                                .toStdString();
    const auto* original = findRelation(*scenario, relationId);
    if (!original) {
        populateRelationTable();
        return;
    }
    if (column < 2) {
        populateRelationTable();
        return;
    }

    auto replacement = *original;
    const auto text = relationTable_->item(row, column)
        ? relationTable_->item(row, column)->text().trimmed()
        : QString{};
    QString error;
    const auto* relationClock = replacement.clockDomainId.empty()
        ? nullptr
        : findClock(project_, replacement.clockDomainId);
    switch (column) {
    case 2: {
        const auto delay = parseDelayText(text, project_.timeBase, relationClock, error);
        if (delay) replacement.minimumDelay = *delay;
        break;
    }
    case 3: {
        const auto delay = parseDelayText(text, project_.timeBase, relationClock, error);
        if (delay) replacement.maximumDelay = *delay;
        break;
    }
    case 4: {
        if (text.isEmpty()) {
            replacement.clockDomainId.clear();
            break;
        }
        const auto iterator = std::find_if(
            project_.clockDomains.begin(),
            project_.clockDomains.end(),
            [&text](const ClockDomain& clock) {
                return QString::fromStdString(clock.id) == text
                    || QString::fromStdString(clock.name) == text;
            });
        if (iterator == project_.clockDomains.end()) error = tr("Unknown clock domain.");
        else replacement.clockDomainId = iterator->id;
        break;
    }
    case 5:
        replacement.condition = text.toStdString();
        break;
    case 6: {
        const auto severity = severityFromString(text.toLower().toStdString());
        if (!severity) error = tr("Severity must be information, warning, or error.");
        else replacement.severity = *severity;
        break;
    }
    case 7:
        replacement.description = text.toStdString();
        break;
    default:
        return;
    }
    if (!error.isEmpty()) {
        ui::MessageBox::warning(this, tr("Invalid relation edit"), error);
        populateRelationTable();
        return;
    }
    try {
        commandStack_.execute(std::make_unique<ChangeRelationCommand>(
            *scenario,
            relationId,
            std::move(replacement)));
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(this, tr("Invalid relation edit"), QString::fromUtf8(exception.what()));
        populateRelationTable();
        return;
    }
    canvas_->refreshModel();
    markEdited();
}

void MainWindow::removeSelectedRelation()
{
    if (!commitPendingEdits()) return;
    auto* scenario = activeScenario();
    if (!scenario || !relationTable_ || !relationTable_->selectionModel()) {
        return;
    }
    std::vector<std::string> relationIds;
    const auto selectedRows = relationTable_->selectionModel()->selectedRows(0);
    relationIds.reserve(static_cast<std::size_t>(selectedRows.size()));
    for (const auto& selectedRow : selectedRows) {
        const auto* item = relationTable_->item(selectedRow.row(), 0);
        if (!item) continue;
        const auto relationId = item->data(Qt::UserRole + 2)
                                    .toString()
                                    .toStdString();
        if (!relationId.empty()) relationIds.push_back(relationId);
    }
    std::sort(relationIds.begin(), relationIds.end());
    relationIds.erase(
        std::unique(relationIds.begin(), relationIds.end()),
        relationIds.end());
    if (relationIds.empty()) return;
    try {
        if (relationIds.size() == 1) {
            commandStack_.execute(std::make_unique<RemoveRelationCommand>(
                *scenario,
                relationIds.front()));
        } else {
            commandStack_.execute(std::make_unique<RemoveRelationsCommand>(
                *scenario,
                relationIds));
        }
    } catch (const std::exception& exception) {
        ui::MessageBox::warning(this, tr("Cannot remove relation"), QString::fromUtf8(exception.what()));
        return;
    }
    canvas_->refreshModel();
    populateRelationTable();
    markEdited();
    statusBar()->showMessage(
        relationIds.size() == 1
            ? tr("Removed relation · Ctrl+Z to undo")
            : tr("Removed %1 relations as one edit · Ctrl+Z to undo")
                  .arg(static_cast<qulonglong>(relationIds.size())),
        5'000);
}

void MainWindow::exportArtifacts()
{
    if (!commitPendingEdits()) return;
    const auto* scenario = activeScenario();
    if (!scenario) return;
    auto options = requestExportOptions(
        this,
        project_,
        *scenario,
        canvas_->selectedTimeRange());
    if (!options) return;
    options->colorScheme = waveformColorScheme(canvas_->palette());
    if (const auto* lane = findLane(*scenario, canvas_->selectedLaneId().toStdString()))
        options->gridClockDomainId = lane->clockDomainId;

    const auto suggestedDirectory = projectFile_.isEmpty()
        ? QDir::current().filePath(QStringLiteral("exports"))
        : QFileInfo(projectFile_).absoluteDir().filePath(QStringLiteral("exports"));
    QDir().mkpath(suggestedDirectory);
    const auto directory = QFileDialog::getExistingDirectory(
        this,
        tr("Export SVG and PNG images"),
        suggestedDirectory,
        QFileDialog::ShowDirsOnly);
    if (directory.isEmpty()) return;

    const auto result = generateArtifactBundle(project_, *scenario, *options);
    if (!result.ok()) {
        ui::MessageBox::critical(this, tr("Export failed"), result.error);
        return;
    }

    QString writeError;
    if (!writeArtifactBundleAtomic(
            *result.artifacts,
            directory,
            scenarioImageBaseName(*scenario),
            &writeError)) {
        ui::MessageBox::critical(this, tr("Export failed"), writeError);
        return;
    }
    const auto message = tr("Saved SVG and PNG images to %1").arg(directory);
    statusBar()->showMessage(message, 8'000);
    ui::notify(this, ui::Notice::Success, tr("Export complete"), message);
}

void MainWindow::exportPinloomEntry()
{
    const auto* scenario = activeScenario();
    if (!scenario) return;
    const auto initialDirectory = projectFile_.isEmpty()
        ? QDir::currentPath()
        : QFileInfo(projectFile_).absoluteDir().filePath(QStringLiteral("exports"));
    const auto artifactDirectory = QFileDialog::getExistingDirectory(
        this,
        tr("Select exported artifacts for Pinloom"),
        initialDirectory,
        QFileDialog::ShowDirsOnly);
    if (artifactDirectory.isEmpty()) return;
    const auto manifestPath = QFileDialog::getSaveFileName(
        this,
        tr("Save Pinloom archive entry"),
        QDir(artifactDirectory).filePath(QStringLiteral("wave-workbench.pinloom.json")),
        tr("Pinloom archive entry (*.json)"));
    if (manifestPath.isEmpty()) return;
    const auto entry = makePinloomEntry(
        project_,
        *scenario,
        projectFile_,
        artifactDirectory,
        manifestPath);
    QSaveFile file(manifestPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(entry.document) != entry.document.size()
        || !file.commit()) {
        ui::MessageBox::critical(
            this,
            tr("Pinloom entry failed"),
            tr("Cannot safely write the archive entry: %1").arg(file.errorString()));
        return;
    }
    ui::MessageBox message(
        QMessageBox::Information,
        tr("Pinloom entry created"),
        tr("Archive entry:\n%1\n\nURI:\n%2")
            .arg(manifestPath, entry.archiveUri.toString(QUrl::FullyEncoded)),
        QMessageBox::NoButton,
        this);
    auto* openButton = message.addButton(tr("Open in Pinloom"), QMessageBox::AcceptRole);
    message.addButton(tr("Close"), QMessageBox::RejectRole);
    message.exec();
    if (message.clickedButton() == openButton
        && !QDesktopServices::openUrl(entry.archiveUri)) {
        ui::MessageBox::warning(
            this,
            tr("Cannot open Pinloom"),
            tr("No application accepted the pinloom URI. The archive entry remains available."));
    }
}

void MainWindow::scheduleAutosave()
{
    ++autosaveGeneration_;
    if (!pendingQuickLaneId_.isEmpty()) {
        autosavePending_ = dirty_;
        return;
    }
    if (!dirty_ || !autosaveTimer_) return;
    if (autosaveWatcher_
        && (autosaveWatcher_->isRunning() || !autosaveInFlightPath_.isEmpty())) {
        autosavePending_ = true;
        return;
    }
    // The previous in-flight save may have scheduled an immediate catch-up.
    // start(0) changes QTimer's interval, so restore the normal debounce here.
    autosaveTimer_->start(AutosaveDebounceMs);
}

void MainWindow::startAutosave()
{
    if (!pendingQuickLaneId_.isEmpty()) {
        autosavePending_ = dirty_;
        return;
    }
    if (!dirty_ || !autosaveWatcher_) return;
    if (autosaveWatcher_->isRunning() || !autosaveInFlightPath_.isEmpty()) {
        autosavePending_ = true;
        return;
    }
    autosavePending_ = false;
    const auto generation = autosaveGeneration_;
    auto snapshot = project_;
    addRecoveryBaseRevision(snapshot);
    const auto path = autosavePathForProject(projectFile_, recoveryScope_);
    if (path.isEmpty()) return;
    const auto directory = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(directory)) {
        statusBar()->showMessage(
            tr("Autosave recovery directory could not be created: %1").arg(directory),
            10'000);
        return;
    }
    autosaveInFlightPath_ = path;
    const auto future = QtConcurrent::run(
        [snapshot = std::move(snapshot), path, generation]() mutable {
            QString error;
            if (!saveProjectFileAtomic(snapshot, path, &error)) {
                if (error.isEmpty()) error = QObject::tr("Autosave write failed.");
            }
            return QPair<quint64, QString>{generation, error};
        });
    autosaveWatcher_->setFuture(future);
}

void MainWindow::finishAutosave()
{
    const auto result = autosaveWatcher_->result();
    const auto path = std::exchange(autosaveInFlightPath_, QString{});
    const auto stale = result.first != autosaveGeneration_;
    const auto explicitlyDiscarded = discardedAutosavePaths_.erase(path) > 0;
    if (stale) {
        if ((explicitlyDiscarded || !dirty_)
            && !path.isEmpty()
            && QFileInfo::exists(path)
            && !QFile::remove(path)) {
            statusBar()->showMessage(
                tr("Recovery snapshot could not be removed: %1").arg(path),
                10'000);
        }
    } else if (!result.second.isEmpty()) {
        statusBar()->showMessage(
            tr("Autosave recovery snapshot failed: %1").arg(result.second),
            10'000);
    } else {
        statusBar()->showMessage(tr("Autosaved recovery snapshot"), 3'000);
    }
    if ((autosavePending_ || stale) && !explicitlyDiscarded) {
        if (!pendingQuickLaneId_.isEmpty()) {
            autosavePending_ = dirty_;
            return;
        }
        autosavePending_ = false;
        if (dirty_) autosaveTimer_->start(0);
    } else if (explicitlyDiscarded) {
        autosavePending_ = false;
    }
}

void MainWindow::createActions()
{
    auto* fileMenu = ui::addMenu(menuBar(), tr("&File"));
    auto* newAction = fileMenu->addAction(
        ui::icon(ui::Icon::NewFile, this),
        tr("&New"),
        QKeySequence::New,
        this,
        &MainWindow::newProject);
    newAction->setObjectName(QStringLiteral("NewProjectAction"));
    newAction->setToolTip(tr("Create a blank waveform project"));
    auto* openAction = fileMenu->addAction(
        ui::icon(ui::Icon::Open, this),
        tr("&Open…"),
        QKeySequence::Open,
        this,
        &MainWindow::openProject);
    openAction->setToolTip(tr("Open a project.wave.json file"));
    recentProjectsMenu_ = ui::addMenu(fileMenu, tr("Open &Recent"));
    recentProjectsMenu_->setObjectName(QStringLiteral("RecentProjectsMenu"));
    connect(
        recentProjectsMenu_,
        &QMenu::aboutToShow,
        this,
        &MainWindow::updateRecentProjectsMenu);
    updateRecentProjectsMenu();
    auto* saveAction = fileMenu->addAction(
        ui::icon(ui::Icon::Save, this),
        tr("&Save"),
        QKeySequence::Save,
        this,
        &MainWindow::saveProject);
    saveAction->setToolTip(tr("Safely save the current project"));
    fileMenu->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, &MainWindow::saveProjectAs);
    exportAction_ = fileMenu->addAction(
        ui::icon(ui::Icon::Export, this),
        tr("&Export…"),
        this,
        &MainWindow::exportArtifacts);
    exportAction_->setObjectName(QStringLiteral("ExportImagesAction"));
    exportAction_->setToolTip(tr("Export SVG and PNG images using the current waveform style"));
    fileMenu->addSeparator();
    fileMenu->addAction(tr("E&xit"), QKeySequence::Quit, this, &QWidget::close);

    editMenu_ = ui::addMenu(menuBar(), tr("&Edit"));
    editMenu_->setToolTipsVisible(true);
    undoAction_ = addAction(
        ui::icon(ui::Icon::Undo, this),
        tr("Undo"),
        QKeySequence::Undo,
        this,
        &MainWindow::undo);
    undoAction_->setObjectName(QStringLiteral("UndoAction"));
    undoAction_->setToolTip(tr("Undo the last edit"));
    redoAction_ = addAction(
        ui::icon(ui::Icon::Redo, this),
        tr("Redo"),
        QKeySequence::Redo,
        this,
        &MainWindow::redo);
    redoAction_->setObjectName(QStringLiteral("RedoAction"));
    redoAction_->setToolTip(tr("Redo the last reverted edit"));
    connect(
        qApp,
        &QApplication::focusChanged,
        this,
        [this](QWidget*, QWidget* now) {
            if (auto* editor = qobject_cast<QLineEdit*>(now);
                editor && (editor->window() == this || isAncestorOf(editor))) {
                connect(
                    editor,
                    &QLineEdit::textChanged,
                    this,
                    &MainWindow::updateCommandActions,
                    Qt::UniqueConnection);
            }
            updateCommandActions();
        });
    for (auto* editor : findChildren<QLineEdit*>()) {
        connect(
            editor,
            &QLineEdit::textChanged,
            this,
            &MainWindow::updateCommandActions,
            Qt::UniqueConnection);
    }
    connect(
        editMenu_,
        &QMenu::aboutToShow,
        this,
        &MainWindow::updateCommandActions);
    previousScenarioAction_ = new QAction(tr("Previous waveform"), this);
    previousScenarioAction_->setObjectName(
        QStringLiteral("PreviousWaveformAction"));
    previousScenarioAction_->setShortcut(
        QKeySequence(Qt::CTRL | Qt::Key_PageUp));
    previousScenarioAction_->setShortcutContext(Qt::WindowShortcut);
    previousScenarioAction_->setToolTip(
        tr("Switch to the previous waveform without changing the project"));
    addAction(previousScenarioAction_);
    connect(
        previousScenarioAction_,
        &QAction::triggered,
        this,
        [this] { switchAdjacentScenario(false); });

    nextScenarioAction_ = new QAction(tr("Next waveform"), this);
    nextScenarioAction_->setObjectName(
        QStringLiteral("NextWaveformAction"));
    nextScenarioAction_->setShortcut(
        QKeySequence(Qt::CTRL | Qt::Key_PageDown));
    nextScenarioAction_->setShortcutContext(Qt::WindowShortcut);
    nextScenarioAction_->setToolTip(
        tr("Switch to the next waveform without changing the project"));
    addAction(nextScenarioAction_);
    connect(
        nextScenarioAction_,
        &QAction::triggered,
        this,
        [this] { switchAdjacentScenario(true); });

    auto* scenarioMenu = ui::addMenu(editMenu_, tr("&Scenario"));
    scenarioMenu->setObjectName(QStringLiteral("ScenarioMenu"));
    scenarioMenu->setToolTipsVisible(true);
    createScenarioAction_ = scenarioMenu->addAction(tr("&Create scenario…"));
    createScenarioAction_->setObjectName(QStringLiteral("CreateScenarioAction"));
    createScenarioAction_->setToolTip(
        tr("Create a blank scenario with a stable ID and matching timeline duration"));
    connect(
        createScenarioAction_,
        &QAction::triggered,
        this,
        &MainWindow::createScenario);
    duplicateScenarioAction_ = scenarioMenu->addAction(tr("&Duplicate scenario"));
    duplicateScenarioAction_->setObjectName(
        QStringLiteral("DuplicateScenarioAction"));
    duplicateScenarioAction_->setShortcut(
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
    duplicateScenarioAction_->setToolTip(
        tr("Duplicate the current scenario with a new stable ID and deterministic name"));
    connect(
        duplicateScenarioAction_,
        &QAction::triggered,
        this,
        &MainWindow::duplicateScenario);
    renameScenarioAction_ = scenarioMenu->addAction(tr("&Rename scenario…"));
    renameScenarioAction_->setObjectName(QStringLiteral("RenameScenarioAction"));
    connect(
        renameScenarioAction_,
        &QAction::triggered,
        this,
        &MainWindow::renameScenario);
    deleteScenarioAction_ = scenarioMenu->addAction(tr("&Delete scenario…"));
    deleteScenarioAction_->setObjectName(QStringLiteral("DeleteScenarioAction"));
    deleteScenarioAction_->setToolTip(
        tr("Delete the current scenario after confirmation; the last scenario is protected"));
    connect(
        deleteScenarioAction_,
        &QAction::triggered,
        this,
        &MainWindow::deleteScenario);
    scenarioMenu->addSeparator();
    moveScenarioEarlierAction_ = scenarioMenu->addAction(
        tr("Move scenario &earlier"));
    moveScenarioEarlierAction_->setObjectName(
        QStringLiteral("MoveScenarioEarlierAction"));
    connect(
        moveScenarioEarlierAction_,
        &QAction::triggered,
        this,
        &MainWindow::moveScenarioEarlier);
    moveScenarioLaterAction_ = scenarioMenu->addAction(
        tr("Move scenario &later"));
    moveScenarioLaterAction_->setObjectName(
        QStringLiteral("MoveScenarioLaterAction"));
    connect(
        moveScenarioLaterAction_,
        &QAction::triggered,
        this,
        &MainWindow::moveScenarioLater);
    updateScenarioLifecycleActions();
    editMenu_->addSeparator();
    cutRangeAction_ = editMenu_->addAction(tr("Cu&t range"));
    cutRangeAction_->setObjectName(QStringLiteral("CutRangeAction"));
    cutRangeAction_->setShortcut(QKeySequence::Cut);
    cutRangeAction_->setToolTip(
        tr("Copy and clear the selected time range as one undo command"));
    connect(cutRangeAction_, &QAction::triggered, this, [this] {
        if (auto* editor = qobject_cast<QLineEdit*>(focusWidget())) {
            editor->cut();
            return;
        }
        canvas_->cutSelection();
    });
    auto* copyAction = editMenu_->addAction(tr("&Copy range"));
    copyAction->setObjectName(QStringLiteral("CopyRangeAction"));
    copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setToolTip(tr("Copy the selected time range across all selected lanes"));
    connect(copyAction, &QAction::triggered, this, [this] {
        if (auto* editor = qobject_cast<QLineEdit*>(focusWidget())) {
            editor->copy();
            return;
        }
        canvas_->copySelection();
    });
    auto* pasteAction = editMenu_->addAction(tr("&Paste range"));
    pasteAction->setObjectName(QStringLiteral("PasteRangeAction"));
    pasteAction->setShortcut(QKeySequence::Paste);
    pasteAction->setToolTip(tr("Paste the copied range at the current cursor as one undo command"));
    connect(pasteAction, &QAction::triggered, this, [this] {
        if (auto* editor = qobject_cast<QLineEdit*>(focusWidget())) {
            editor->paste();
            return;
        }
        canvas_->pasteAtCursor();
    });
    duplicateLaneAction_ = editMenu_->addAction(
        tr("&Duplicate selected signal"));
    duplicateLaneAction_->setObjectName(
        QStringLiteral("DuplicateLaneAction"));
    duplicateLaneAction_->setShortcut(
        QKeySequence(Qt::CTRL | Qt::Key_D));
    duplicateLaneAction_->setToolTip(
        tr("Copy the selected signal, properties, and waveform below the source"));
    duplicateLaneAction_->setEnabled(false);
    connect(duplicateLaneAction_, &QAction::triggered, this, [this] {
        if (qobject_cast<QLineEdit*>(focusWidget())) {
            statusBar()->showMessage(
                tr("Finish or cancel the text edit before duplicating the current target"),
                4'000);
            return;
        }
        duplicateSelectedLane();
    });
    auto* selectAllAction = editMenu_->addAction(tr("Select &full signal range"));
    selectAllAction->setObjectName(QStringLiteral("SelectFullRangeAction"));
    selectAllAction->setShortcut(QKeySequence::SelectAll);
    selectAllAction->setToolTip(
        tr("Select the complete timeline for the current signal range"));
    connect(selectAllAction, &QAction::triggered, this, [this] {
        if (auto* editor = qobject_cast<QLineEdit*>(focusWidget())) {
            editor->selectAll();
            return;
        }
        canvas_->selectEntireTimeline();
    });
    signalFindAction_ = new QAction(tr("Find signal"), this);
    addAction(signalFindAction_);
    signalFindAction_->setObjectName(QStringLiteral("FindSignalAction"));
    signalFindAction_->setShortcut(QKeySequence::Find);
    signalFindAction_->setToolTip(
        tr("Find a visible signal by name or ID without changing the edit cursor"));
    connect(signalFindAction_, &QAction::triggered, this, &MainWindow::showSignalFind);

    goToTimeAction_ = new QAction(tr("Go to time"), this);
    addAction(goToTimeAction_);
    goToTimeAction_->setObjectName(QStringLiteral("GoToTimeAction"));
    goToTimeAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    goToTimeAction_->setToolTip(
        tr("Move the edit cursor, or set the active selected range edge or width exactly"));
    connect(goToTimeAction_, &QAction::triggered, this, &MainWindow::showGoToTime);

    segmentMenu_ = ui::addMenu(editMenu_, tr("&Segment"));
    segmentMenu_->setObjectName(QStringLiteral("SegmentMenu"));
    segmentMenu_->setToolTipsVisible(true);

    selectSegmentAtCursorAction_ = segmentMenu_->addAction(
        tr("Select Segment at edit cursor"));
    selectSegmentAtCursorAction_->setObjectName(
        QStringLiteral("SelectSegmentAtCursorAction"));
    selectSegmentAtCursorAction_->setShortcut(QKeySequence(Qt::Key_F6));
    selectSegmentAtCursorAction_->setToolTip(
        tr("Select the explicit Bus, Enum, or Clock Segment at the edit cursor"));
    connect(selectSegmentAtCursorAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        canvas_->selectSegmentAtCursor();
    });

    previousSegmentAction_ = segmentMenu_->addAction(tr("Previous Segment"));
    previousSegmentAction_->setObjectName(QStringLiteral("PreviousSegmentAction"));
    previousSegmentAction_->setShortcut(QKeySequence(Qt::Key_F7));
    previousSegmentAction_->setToolTip(
        tr("Select the previous explicit Segment on the current signal"));
    connect(previousSegmentAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        canvas_->selectPreviousSegment();
    });

    nextSegmentAction_ = segmentMenu_->addAction(tr("Next Segment"));
    nextSegmentAction_->setObjectName(QStringLiteral("NextSegmentAction"));
    nextSegmentAction_->setShortcut(QKeySequence(Qt::Key_F8));
    nextSegmentAction_->setToolTip(
        tr("Select the next explicit Segment on the current signal"));
    connect(nextSegmentAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        canvas_->selectNextSegment();
    });

    segmentMenu_->addSeparator();
    moveSegmentEarlierAction_ = segmentMenu_->addAction(tr("Move Segment earlier"));
    moveSegmentEarlierAction_->setObjectName(
        QStringLiteral("MoveSelectedSegmentEarlierAction"));
    moveSegmentEarlierAction_->setToolTip(
        tr("Move the selected Segment earlier by one current editing step"));
    connect(moveSegmentEarlierAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        static_cast<void>(canvas_->moveSelectedSegmentEarlier());
    });
    moveSegmentLaterAction_ = segmentMenu_->addAction(tr("Move Segment later"));
    moveSegmentLaterAction_->setObjectName(
        QStringLiteral("MoveSelectedSegmentLaterAction"));
    moveSegmentLaterAction_->setToolTip(
        tr("Move the selected Segment later by one current editing step"));
    connect(moveSegmentLaterAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        static_cast<void>(canvas_->moveSelectedSegmentLater());
    });

    segmentMenu_->addSeparator();
    expandSegmentStartAction_ = segmentMenu_->addAction(
        tr("Expand Segment start"));
    expandSegmentStartAction_->setObjectName(
        QStringLiteral("ExpandSelectedSegmentStartAction"));
    expandSegmentStartAction_->setToolTip(
        tr("Move the selected Segment start earlier by one editing step"));
    connect(expandSegmentStartAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        static_cast<void>(canvas_->expandSelectedSegmentStart());
    });
    trimSegmentStartAction_ = segmentMenu_->addAction(
        tr("Trim Segment start"));
    trimSegmentStartAction_->setObjectName(
        QStringLiteral("TrimSelectedSegmentStartAction"));
    trimSegmentStartAction_->setToolTip(
        tr("Move the selected Segment start later by one editing step"));
    connect(trimSegmentStartAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        static_cast<void>(canvas_->trimSelectedSegmentStart());
    });
    expandSegmentEndAction_ = segmentMenu_->addAction(tr("Expand Segment end"));
    expandSegmentEndAction_->setObjectName(
        QStringLiteral("ExpandSelectedSegmentEndAction"));
    expandSegmentEndAction_->setToolTip(
        tr("Move the selected Segment end later by one editing step"));
    connect(expandSegmentEndAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        static_cast<void>(canvas_->expandSelectedSegmentEnd());
    });
    trimSegmentEndAction_ = segmentMenu_->addAction(tr("Trim Segment end"));
    trimSegmentEndAction_->setObjectName(
        QStringLiteral("TrimSelectedSegmentEndAction"));
    trimSegmentEndAction_->setToolTip(
        tr("Move the selected Segment end earlier by one editing step"));
    connect(trimSegmentEndAction_, &QAction::triggered, this, [this] {
        if (!canvas_->commitPendingInlineEdits()) return;
        static_cast<void>(canvas_->trimSelectedSegmentEnd());
    });

    const auto connectSegmentPreview =
        [this](
            QAction* action,
            const WaveCanvas::SegmentAction segmentAction) {
            connect(action, &QAction::hovered, this, [this, segmentAction] {
                updateSegmentActions();
                static_cast<void>(
                    canvas_->previewSelectedSegmentAction(segmentAction));
            });
        };
    connectSegmentPreview(
        moveSegmentEarlierAction_,
        WaveCanvas::SegmentAction::MoveEarlier);
    connectSegmentPreview(
        moveSegmentLaterAction_,
        WaveCanvas::SegmentAction::MoveLater);
    connectSegmentPreview(
        expandSegmentStartAction_,
        WaveCanvas::SegmentAction::ExpandStart);
    connectSegmentPreview(
        trimSegmentStartAction_,
        WaveCanvas::SegmentAction::TrimStart);
    connectSegmentPreview(
        expandSegmentEndAction_,
        WaveCanvas::SegmentAction::ExpandEnd);
    connectSegmentPreview(
        trimSegmentEndAction_,
        WaveCanvas::SegmentAction::TrimEnd);
    const auto clearSegmentPreviewOnHover = [this](QAction* action) {
        connect(action, &QAction::hovered, this, [this] {
            canvas_->clearSelectedSegmentActionPreview();
        });
    };
    clearSegmentPreviewOnHover(selectSegmentAtCursorAction_);
    clearSegmentPreviewOnHover(previousSegmentAction_);
    clearSegmentPreviewOnHover(nextSegmentAction_);
    connect(
        segmentMenu_,
        &QMenu::hovered,
        this,
        [this](QAction* hovered) {
            const auto previewsSegment =
                hovered == moveSegmentEarlierAction_
                || hovered == moveSegmentLaterAction_
                || hovered == expandSegmentStartAction_
                || hovered == trimSegmentStartAction_
                || hovered == expandSegmentEndAction_
                || hovered == trimSegmentEndAction_;
            if (!previewsSegment) {
                canvas_->clearSelectedSegmentActionPreview();
            }
        });
    connect(
        segmentMenu_,
        &QMenu::aboutToShow,
        this,
        &MainWindow::updateSegmentActions);
    connect(
        segmentMenu_,
        &QMenu::aboutToHide,
        canvas_,
        &WaveCanvas::clearSelectedSegmentActionPreview);

    editMenu_->addSeparator();
    auto* addGroupAction = new QAction(tr("Add group…"), this);
    connect(addGroupAction, &QAction::triggered, this, &MainWindow::addGroup);
    addGroupAction->setObjectName(QStringLiteral("AddGroupAction"));
    addGroupAction->setToolTip(
        tr("Create an empty Group by name"));
    showHiddenLanesAction_ = editMenu_->addAction(
        tr("Show hidden items"),
        this,
        &MainWindow::showHiddenLanes);
    showHiddenLanesAction_->setObjectName(QStringLiteral("ShowHiddenLanesAction"));
    showHiddenLanesAction_->setToolTip(
        tr("Restore every hidden signal or group as one undoable edit"));
    showHiddenLanesAction_->setVisible(false);
    showRelationsAction_ = editMenu_->addAction(
        tr("Show relation constraints"));
    showRelationsAction_->setObjectName(
        QStringLiteral("ShowRelationsAction"));
    showRelationsAction_->setCheckable(true);
    showRelationsAction_->setChecked(false);
    showRelationsAction_->setToolTip(
        tr("Reveal event-to-event constraints; edit-impact warnings remain visible when hidden"));
    connect(
        showRelationsAction_,
        &QAction::toggled,
        canvas_,
        &WaveCanvas::setRelationsVisible);
    moveLaneUpAction_ = editMenu_->addAction(
        ui::icon(ui::Icon::Up, this),
        tr("Move selected lane &up"),
        this,
        &MainWindow::moveSelectedLaneUp);
    moveLaneUpAction_->setObjectName(
        QStringLiteral("MoveLaneUpAction"));
    moveLaneUpAction_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Up));
    moveLaneUpAction_->setToolTip(
        tr("Move the selected lane or group one position earlier in display order"));
    moveLaneDownAction_ = editMenu_->addAction(
        ui::icon(ui::Icon::Down, this),
        tr("Move selected lane &down"),
        this,
        &MainWindow::moveSelectedLaneDown);
    moveLaneDownAction_->setObjectName(
        QStringLiteral("MoveLaneDownAction"));
    moveLaneDownAction_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Down));
    moveLaneDownAction_->setToolTip(
        tr("Move the selected lane or group one position later in display order"));
    removeLaneAction_ = editMenu_->addAction(
        tr("&Remove selected lane / group…"),
        this,
        &MainWindow::removeSelectedLane);
    removeLaneAction_->setObjectName(QStringLiteral("RemoveLaneAction"));
    removeLaneAction_->setToolTip(
        tr("Remove the selected lane and dependent scenario references as one undo command"));
    removeLaneAction_->setEnabled(false);
}

QString MainWindow::scenarioPreferenceKey() const
{
    const auto path = normalizedProjectPath(projectFile_);
    if (path.isEmpty() || project_.id.empty()) return {};
    const auto identity = path.toCaseFolded()
        + QLatin1Char('\n')
        + QString::fromStdString(project_.id);
    const auto digest = QCryptographicHash::hash(
        identity.toUtf8(),
        QCryptographicHash::Sha256).toHex();
    return QStringLiteral("waveforms/lastScenario/")
        + QString::fromLatin1(digest);
}

std::optional<std::size_t> MainWindow::rememberedActiveScenarioIndex()
{
    const auto key = scenarioPreferenceKey();
    if (key.isEmpty()) return std::nullopt;
    QSettings settings;
    const auto storedId = settings.value(key).toString();
    if (storedId.isEmpty()) return std::nullopt;

    const auto matchCount = std::count_if(
        project_.scenarios.begin(),
        project_.scenarios.end(),
        [&storedId](const Scenario& scenario) {
            return scenario.id == storedId.toStdString();
        });
    if (matchCount != 1) {
        settings.remove(key);
        settings.sync();
        return std::nullopt;
    }
    const auto match = std::find_if(
        project_.scenarios.begin(),
        project_.scenarios.end(),
        [&storedId](const Scenario& scenario) {
            return scenario.id == storedId.toStdString();
        });
    return static_cast<std::size_t>(
        std::distance(project_.scenarios.begin(), match));
}

void MainWindow::rememberActiveScenario()
{
    const auto key = scenarioPreferenceKey();
    if (key.isEmpty()) return;
    QSettings settings;
    const auto* scenario = activeScenario();
    const auto uniqueIdentity = scenario
        && !scenario->id.empty()
        && std::count_if(
               project_.scenarios.begin(),
               project_.scenarios.end(),
               [scenario](const Scenario& candidate) {
                   return candidate.id == scenario->id;
               })
            == 1;
    if (project_.scenarios.size() > 1 && uniqueIdentity) {
        settings.setValue(key, QString::fromStdString(scenario->id));
    } else {
        settings.remove(key);
    }
    settings.sync();
}

void MainWindow::scheduleActiveScenarioLocationMemory()
{
    if (!scenarioLocationMemoryTimer_
        || projectFile_.isEmpty()
        || !activeScenario()
        || !pendingQuickLaneId_.isEmpty()) {
        return;
    }
    scenarioLocationMemoryTimer_->start();
}

QString MainWindow::scenarioLocationPreferenceKey() const
{
    const auto path = normalizedProjectPath(projectFile_);
    const auto* scenario = activeScenario();
    if (path.isEmpty() || project_.id.empty()
        || !scenario || scenario->id.empty()) {
        return {};
    }
    const auto identity = path.toCaseFolded()
        + QLatin1Char('\n')
        + QString::fromStdString(project_.id)
        + QLatin1Char('\n')
        + QString::fromStdString(scenario->id);
    const auto digest = QCryptographicHash::hash(
        identity.toUtf8(),
        QCryptographicHash::Sha256).toHex();
    return QStringLiteral("waveforms/lastLocation/")
        + QString::fromLatin1(digest);
}

void MainWindow::rememberActiveScenarioLocation()
{
    if (scenarioLocationMemoryTimer_) {
        scenarioLocationMemoryTimer_->stop();
    }
    if (!canvas_ || !pendingQuickLaneId_.isEmpty()) return;
    const auto key = scenarioLocationPreferenceKey();
    if (key.isEmpty()) return;

    const auto* scenario = activeScenario();
    QSettings settings;
    const auto uniqueScenario = scenario
        && std::count_if(
               project_.scenarios.begin(),
               project_.scenarios.end(),
               [scenario](const Scenario& candidate) {
                   return candidate.id == scenario->id;
               })
            == 1;
    if (!uniqueScenario) {
        settings.remove(key);
        settings.sync();
        return;
    }

    auto laneId = canvas_->selectedLaneId().toStdString();
    if (!laneId.empty()) {
        const auto laneMatches = std::count_if(
            scenario->lanes.begin(),
            scenario->lanes.end(),
            [&laneId](const Lane& lane) {
                return lane.id == laneId;
            });
        const auto* lane = laneMatches == 1
            ? findLane(*scenario, laneId)
            : nullptr;
        if (!lane || !lane->visible || lane->kind == LaneKind::Group) {
            laneId.clear();
        }
    }

    const auto tick = std::clamp<Tick>(
        canvas_->cursorTick(),
        0,
        std::max<Tick>(0, scenario->duration));
    settings.setValue(
        key + QStringLiteral("/scenarioId"),
        QString::fromStdString(scenario->id));
    settings.setValue(
        key + QStringLiteral("/laneId"),
        QString::fromStdString(laneId));
    settings.setValue(
        key + QStringLiteral("/tick"),
        QString::number(tick));
    const auto visibleSpan = canvas_->visibleTimeSpan();
    if (visibleSpan > 0) {
        settings.setValue(
            key + QStringLiteral("/visibleSpanTick"),
            QString::number(visibleSpan));
    } else {
        settings.remove(key + QStringLiteral("/visibleSpanTick"));
    }
    settings.sync();
}

std::optional<QString> MainWindow::restoreActiveScenarioLocation()
{
    if (!canvas_) return std::nullopt;
    const auto* scenario = activeScenario();
    const auto key = scenarioLocationPreferenceKey();
    if (key.isEmpty()) return std::nullopt;

    QSettings settings;
    const auto storedScenarioId =
        settings.value(key + QStringLiteral("/scenarioId")).toString();
    if (storedScenarioId.isEmpty()) return std::nullopt;
    const auto uniqueScenario = scenario
        && std::count_if(
               project_.scenarios.begin(),
               project_.scenarios.end(),
               [scenario](const Scenario& candidate) {
                   return candidate.id == scenario->id;
               })
            == 1;
    if (!uniqueScenario
        || storedScenarioId != QString::fromStdString(scenario->id)) {
        settings.remove(key);
        settings.sync();
        return std::nullopt;
    }

    bool tickValid = false;
    const auto storedTick =
        settings.value(key + QStringLiteral("/tick")).toString().toLongLong(
            &tickValid);
    if (!tickValid) {
        settings.remove(key);
        settings.sync();
        return std::nullopt;
    }
    const auto tick = std::clamp<Tick>(
        storedTick,
        0,
        std::max<Tick>(0, scenario->duration));
    if (tick != storedTick) {
        settings.setValue(
            key + QStringLiteral("/tick"),
            QString::number(tick));
    }

    const auto storedLaneId =
        settings.value(key + QStringLiteral("/laneId")).toString();
    const auto laneId = storedLaneId.toStdString();
    const auto laneMatches = laneId.empty()
        ? std::size_t{0}
        : static_cast<std::size_t>(std::count_if(
              scenario->lanes.begin(),
              scenario->lanes.end(),
              [&laneId](const Lane& lane) {
                  return lane.id == laneId;
              }));
    const auto* lane = laneMatches == 1
        ? findLane(*scenario, laneId)
        : nullptr;
    const auto restoreLane = lane
        && lane->visible
        && lane->kind != LaneKind::Group;

    canvas_->goToTick(tick);
    if (restoreLane) {
        canvas_->revealLocation(storedLaneId, tick);
    } else if (!storedLaneId.isEmpty()) {
        settings.setValue(key + QStringLiteral("/laneId"), QString{});
    }

    std::optional<Tick> restoredVisibleSpan;
    const auto visibleSpanKey =
        key + QStringLiteral("/visibleSpanTick");
    if (settings.contains(visibleSpanKey)) {
        bool visibleSpanValid = false;
        const auto storedVisibleSpan =
            settings.value(visibleSpanKey).toString().toLongLong(
                &visibleSpanValid);
        if (visibleSpanValid
            && storedVisibleSpan > 0
            && canvas_->restoreVisibleTimeSpan(
                storedVisibleSpan,
                tick)) {
            restoredVisibleSpan = std::clamp<Tick>(
                storedVisibleSpan,
                1,
                scenario->duration);
            settings.setValue(
                visibleSpanKey,
                QString::number(*restoredVisibleSpan));
        } else {
            settings.remove(visibleSpanKey);
        }
    }
    settings.sync();

    const auto time = QString::fromStdString(
        formatTick(tick, project_.timeBase));
    const auto view = restoredVisibleSpan
        ? tr(" · %1 view")
              .arg(QString::fromStdString(
                  formatTick(*restoredVisibleSpan, project_.timeBase)))
        : QString{};
    if (restoreLane) {
        return tr("%1 at %2")
                .arg(QString::fromStdString(lane->name), time)
            + view;
    }
    if (!storedLaneId.isEmpty()) {
        return tr("%1 (saved signal unavailable)").arg(time)
            + view;
    }
    return time + view;
}

QString MainWindow::activeScenarioLabel() const
{
    const auto* scenario = activeScenario();
    if (!scenario) return tr("No waveform");
    auto label = scenario->name.empty()
        ? tr("Waveform %1").arg(
              static_cast<qulonglong>(activeScenarioIndex_ + 1))
        : QString::fromStdString(scenario->name);
    const auto duplicateNameCount = scenario->name.empty()
        ? std::size_t{0}
        : static_cast<std::size_t>(std::count_if(
              project_.scenarios.begin(),
              project_.scenarios.end(),
              [scenario](const Scenario& candidate) {
                  return QString::compare(
                             QString::fromStdString(candidate.name),
                             QString::fromStdString(scenario->name),
                             Qt::CaseInsensitive)
                      == 0;
              }));
    if (duplicateNameCount > 1) {
        const auto duplicateIdCount = scenario->id.empty()
            ? std::size_t{0}
            : static_cast<std::size_t>(std::count_if(
                  project_.scenarios.begin(),
                  project_.scenarios.end(),
                  [scenario](const Scenario& candidate) {
                      return candidate.id == scenario->id;
                  }));
        const auto identity =
            scenario->id.empty() || duplicateIdCount > 1
            ? tr("#%1").arg(
                  static_cast<qulonglong>(activeScenarioIndex_ + 1))
            : QString::fromStdString(scenario->id);
        label = tr("%1 · %2").arg(label, identity);
    }
    return label;
}

void MainWindow::populateScenarioSelector()
{
    if (!scenarioSelector_) return;
    const QSignalBlocker blocker(scenarioSelector_);
    scenarioSelector_->clear();
    for (std::size_t index = 0; index < project_.scenarios.size(); ++index) {
        const auto& scenario = project_.scenarios.at(index);
        auto label = scenario.name.empty()
            ? tr("Waveform %1").arg(static_cast<qulonglong>(index + 1))
            : QString::fromStdString(scenario.name);
        const auto duplicateNameCount = std::count_if(
            project_.scenarios.begin(),
            project_.scenarios.end(),
            [&label](const Scenario& candidate) {
                return QString::compare(
                           QString::fromStdString(candidate.name),
                           label,
                           Qt::CaseInsensitive)
                    == 0;
            });
        if (duplicateNameCount > 1) {
            const auto duplicateIdCount = scenario.id.empty()
                ? std::size_t{0}
                : static_cast<std::size_t>(std::count_if(
                      project_.scenarios.begin(),
                      project_.scenarios.end(),
                      [&scenario](const Scenario& candidate) {
                          return candidate.id == scenario.id;
                      }));
            const auto identity =
                scenario.id.empty() || duplicateIdCount > 1
                ? tr("#%1").arg(static_cast<qulonglong>(index + 1))
                : QString::fromStdString(scenario.id);
            label = tr("%1 · %2").arg(label, identity);
        }
        scenarioSelector_->addItem(
            label,
            QVariant::fromValue<qulonglong>(
                static_cast<qulonglong>(index)));
        const auto id = scenario.id.empty()
            ? tr("(no stable ID)")
            : QString::fromStdString(scenario.id);
        scenarioSelector_->setItemData(
            static_cast<int>(index),
            tr("Waveform %1 of %2 · ID: %3")
                .arg(static_cast<qulonglong>(index + 1))
                .arg(static_cast<qulonglong>(project_.scenarios.size()))
                .arg(id),
            Qt::ToolTipRole);
    }
    if (!project_.scenarios.empty()) {
        activeScenarioIndex_ = std::min(
            activeScenarioIndex_,
            project_.scenarios.size() - 1);
        scenarioSelector_->setCurrentIndex(
            static_cast<int>(activeScenarioIndex_));
    }
    const auto multiple = project_.scenarios.size() > 1;
    if (scenarioSelectorLabel_) scenarioSelectorLabel_->setVisible(multiple);
    if (scenarioSelectorLabelAction_) {
        scenarioSelectorLabelAction_->setVisible(multiple);
    }
    scenarioSelector_->setVisible(multiple);
    if (scenarioSelectorAction_) scenarioSelectorAction_->setVisible(multiple);
    if (scenarioSelectorSeparatorAction_) {
        scenarioSelectorSeparatorAction_->setVisible(multiple);
    }
    scenarioSelector_->setToolTip(
        multiple
            ? tr("%1 waveforms in this project · Ctrl+PageUp/PageDown switches")
                  .arg(static_cast<qulonglong>(project_.scenarios.size()))
            : tr("This project contains one waveform"));
    updateScenarioNavigationActions();
    updateScenarioLifecycleActions();
}

bool MainWindow::executeScenarioLifecycleCommand(
    std::unique_ptr<EditCommand> command,
    const std::string& beforeActiveScenarioId,
    const std::string& afterActiveScenarioId,
    const QString& completionMessage,
    const bool copyViewContext)
{
    if (!command || !commitPendingEdits()) return false;
    if (!pendingQuickLaneId_.isEmpty()) {
        statusBar()->showMessage(
            tr("Finish or cancel the current signal before changing scenarios."),
            5'000);
        return false;
    }

    rememberActiveScenarioLocation();
    const auto beforeStateId = commandStack_.stateId();
    canvas_->setDocument(&project_, nullptr, &commandStack_);
    try {
        if (!commandStack_.execute(std::move(command))) {
            static_cast<void>(
                restoreScenarioAfterLifecycle(beforeActiveScenarioId));
            return false;
        }
    } catch (const std::exception& exception) {
        static_cast<void>(
            restoreScenarioAfterLifecycle(beforeActiveScenarioId));
        ui::MessageBox::warning(
            this,
            tr("Scenario edit"),
            QString::fromUtf8(exception.what()));
        return false;
    }

    const auto afterStateId = commandStack_.stateId();
    scenarioHistoryTransitions_[afterStateId] = {
        beforeStateId,
        beforeActiveScenarioId,
        afterActiveScenarioId,
    };
    if (copyViewContext) {
        static_cast<void>(canvas_->cloneDocumentContext(
            beforeActiveScenarioId,
            afterActiveScenarioId));
    }
    static_cast<void>(restoreScenarioAfterLifecycle(afterActiveScenarioId));
    markEdited();
    statusBar()->showMessage(
        completionMessage + tr(" · Ctrl+Z to undo"),
        5'000);
    return true;
}

bool MainWindow::restoreScenarioAfterLifecycle(
    const std::string& preferredScenarioId)
{
    if (project_.scenarios.empty()) {
        activeScenarioIndex_ = 0;
        canvas_->setDocument(&project_, nullptr, &commandStack_);
        populateScenarioSelector();
        return false;
    }
    const auto preferred = scenarioIndexByStableId(
        project_, preferredScenarioId);
    activeScenarioIndex_ = preferred.value_or(std::size_t{0});
    populateScenarioSelector();
    canvas_->setDocument(&project_, activeScenario(), &commandStack_);
    rememberActiveScenario();
    updateCommandActions();
    updateWindowTitle();
    return preferred.has_value();
}

void MainWindow::createScenario()
{
    const auto* source = activeScenario();
    if (!source) return;
    bool accepted = false;
    const auto suggested = QString::fromStdString(
        nextScenarioName(project_));
    const auto name = ui::InputDialog::getText(
        this,
        tr("Create scenario"),
        tr("Scenario name"),
        QLineEdit::Normal,
        suggested,
        &accepted).trimmed();
    if (!accepted) return;
    if (!scenarioNameAvailable(project_, name.toStdString())) {
        ui::MessageBox::warning(
            this,
            tr("Create scenario"),
            tr("Scenario names must be non-empty and unique."));
        return;
    }

    Scenario scenario;
    scenario.id = makeStableId("scenario");
    scenario.name = name.toStdString();
    scenario.duration = source->duration;
    const auto beforeId = source->id;
    const auto afterId = scenario.id;
    static_cast<void>(executeScenarioLifecycleCommand(
        std::make_unique<CreateScenarioCommand>(
            project_,
            std::move(scenario),
            activeScenarioIndex_ + 1),
        beforeId,
        afterId,
        tr("Created scenario %1").arg(name)));
}

void MainWindow::duplicateScenario()
{
    const auto* source = activeScenario();
    if (!source) return;
    const auto beforeId = source->id;
    const auto duplicateId = makeStableId("scenario");
    const auto duplicateName = nextScenarioDuplicateName(project_, *source);
    static_cast<void>(executeScenarioLifecycleCommand(
        std::make_unique<DuplicateScenarioCommand>(
            project_,
            beforeId,
            duplicateId,
            duplicateName),
        beforeId,
        duplicateId,
        tr("Duplicated scenario as %1")
            .arg(QString::fromStdString(duplicateName)),
        true));
}

void MainWindow::renameScenario()
{
    const auto* scenario = activeScenario();
    if (!scenario) return;
    bool accepted = false;
    const auto name = ui::InputDialog::getText(
        this,
        tr("Rename scenario"),
        tr("Scenario name"),
        QLineEdit::Normal,
        QString::fromStdString(scenario->name),
        &accepted).trimmed();
    if (!accepted || name == QString::fromStdString(scenario->name)) return;
    if (!scenarioNameAvailable(
            project_, name.toStdString(), scenario->id)) {
        ui::MessageBox::warning(
            this,
            tr("Rename scenario"),
            tr("Scenario names must be non-empty and unique."));
        return;
    }
    const auto scenarioId = scenario->id;
    static_cast<void>(executeScenarioLifecycleCommand(
        std::make_unique<RenameScenarioCommand>(
            project_, scenarioId, name.toStdString()),
        scenarioId,
        scenarioId,
        tr("Renamed scenario to %1").arg(name)));
}

void MainWindow::deleteScenario()
{
    const auto* scenario = activeScenario();
    if (!scenario || project_.scenarios.size() <= 1) {
        return;
    }
    const auto scenarioId = scenario->id;
    const auto scenarioName = QString::fromStdString(scenario->name);
    if (ui::MessageBox::question(
            this,
            tr("Delete scenario"),
            tr("Delete scenario '%1'? This removes its lanes, markers, and relations.")
                .arg(scenarioName)) != QMessageBox::Yes) {
        return;
    }
    const auto fallbackIndex = activeScenarioIndex_ + 1 < project_.scenarios.size()
        ? activeScenarioIndex_ + 1
        : activeScenarioIndex_ - 1;
    const auto fallbackId = project_.scenarios.at(fallbackIndex).id;
    static_cast<void>(executeScenarioLifecycleCommand(
        std::make_unique<DeleteScenarioCommand>(project_, scenarioId),
        scenarioId,
        fallbackId,
        tr("Deleted scenario %1; selected %2")
            .arg(
                scenarioName,
                QString::fromStdString(
                    project_.scenarios.at(fallbackIndex).name))));
}

void MainWindow::moveScenarioEarlier()
{
    const auto* scenario = activeScenario();
    if (!scenario || activeScenarioIndex_ == 0) return;
    const auto scenarioId = scenario->id;
    static_cast<void>(executeScenarioLifecycleCommand(
        std::make_unique<ReorderScenarioCommand>(
            project_, scenarioId, activeScenarioIndex_ - 1),
        scenarioId,
        scenarioId,
        tr("Moved scenario earlier")));
}

void MainWindow::moveScenarioLater()
{
    const auto* scenario = activeScenario();
    if (!scenario
        || activeScenarioIndex_ + 1 >= project_.scenarios.size()) {
        return;
    }
    const auto scenarioId = scenario->id;
    static_cast<void>(executeScenarioLifecycleCommand(
        std::make_unique<ReorderScenarioCommand>(
            project_, scenarioId, activeScenarioIndex_ + 1),
        scenarioId,
        scenarioId,
        tr("Moved scenario later")));
}

void MainWindow::showScenarioSelectorContextMenu(const QPoint& position)
{
    if (!scenarioSelector_) return;
    updateScenarioLifecycleActions();
    ElaMenu menu(this);
    menu.setObjectName(QStringLiteral("ScenarioSelectorContextMenu"));
    menu.addAction(createScenarioAction_);
    menu.addAction(duplicateScenarioAction_);
    menu.addAction(renameScenarioAction_);
    menu.addAction(deleteScenarioAction_);
    menu.addSeparator();
    menu.addAction(moveScenarioEarlierAction_);
    menu.addAction(moveScenarioLaterAction_);
    menu.exec(scenarioSelector_->mapToGlobal(position));
}

void MainWindow::updateScenarioLifecycleActions()
{
    const auto available = activeScenario();
    if (createScenarioAction_) createScenarioAction_->setEnabled(available);
    if (duplicateScenarioAction_) {
        duplicateScenarioAction_->setEnabled(available);
    }
    if (renameScenarioAction_) renameScenarioAction_->setEnabled(available);
    if (deleteScenarioAction_) {
        deleteScenarioAction_->setEnabled(
            available && project_.scenarios.size() > 1);
        deleteScenarioAction_->setToolTip(
            project_.scenarios.size() <= 1
                ? tr("The last scenario cannot be deleted")
                : tr("Delete the current scenario after confirmation"));
    }
    if (moveScenarioEarlierAction_) {
        moveScenarioEarlierAction_->setEnabled(
            available && activeScenarioIndex_ > 0);
    }
    if (moveScenarioLaterAction_) {
        moveScenarioLaterAction_->setEnabled(
            available
            && activeScenarioIndex_ + 1 < project_.scenarios.size());
    }
}

bool MainWindow::switchActiveScenario(
    const std::size_t index,
    const bool announce)
{
    const auto restoreSelector = [this] {
        if (!scenarioSelector_) return;
        const QSignalBlocker blocker(scenarioSelector_);
        scenarioSelector_->setCurrentIndex(
            static_cast<int>(activeScenarioIndex_));
    };
    if (index >= project_.scenarios.size()) {
        restoreSelector();
        return false;
    }
    if (index == activeScenarioIndex_) {
        restoreSelector();
        return true;
    }
    if (announce && !commitPendingEdits()) {
        restoreSelector();
        return false;
    }

    rememberActiveScenarioLocation();
    const auto targetHasSessionContext =
        canvas_->hasDocumentContext(&project_.scenarios.at(index));
    closeSignalFind(false);
    closeGoToTime(false);
    activeScenarioIndex_ = index;
    if (scenarioSelector_) {
        const QSignalBlocker blocker(scenarioSelector_);
        scenarioSelector_->setCurrentIndex(static_cast<int>(index));
    }
    canvas_->setDocument(&project_, activeScenario(), &commandStack_);
    const auto restoredLocation = targetHasSessionContext
        ? std::optional<QString>{}
        : restoreActiveScenarioLocation();
    rememberActiveScenario();
    updateCommandActions();
    updateWindowTitle();
    if (announce) {
        auto message = tr("Editing waveform %1 of %2: %3")
                           .arg(static_cast<qulonglong>(
                               activeScenarioIndex_ + 1))
                           .arg(static_cast<qulonglong>(
                               project_.scenarios.size()))
                           .arg(activeScenarioLabel());
        if (restoredLocation) {
            message.append(tr(" · resumed %1").arg(*restoredLocation));
        }
        message.append(tr(" · Ctrl+PageUp/PageDown switches"));
        statusBar()->showMessage(
            message,
            5'000);
    }
    return true;
}

void MainWindow::switchAdjacentScenario(const bool forward)
{
    if (project_.scenarios.size() <= 1) return;
    if ((!forward && activeScenarioIndex_ == 0)
        || (forward && activeScenarioIndex_ + 1 >= project_.scenarios.size())) {
        statusBar()->showMessage(
            forward
                ? tr("Already at the last waveform · Ctrl+PageUp goes back")
                : tr("Already at the first waveform · Ctrl+PageDown goes next"),
            5'000);
        return;
    }
    switchActiveScenario(
        forward ? activeScenarioIndex_ + 1 : activeScenarioIndex_ - 1);
}

void MainWindow::updateScenarioNavigationActions()
{
    const auto multiple = project_.scenarios.size() > 1;
    if (previousScenarioAction_) previousScenarioAction_->setEnabled(multiple);
    if (nextScenarioAction_) nextScenarioAction_->setEnabled(multiple);
}

bool MainWindow::selectScenarioForHistoryState(const std::uint64_t stateId)
{
    const auto owner = commandScenarioIds_.find(stateId);
    if (owner == commandScenarioIds_.end()) {
        return false;
    }
    const auto index = scenarioIndexByStableId(project_, owner->second);
    if (!index || *index == activeScenarioIndex_) return false;
    return switchActiveScenario(*index, false);
}

void MainWindow::createToolBars()
{
    auto* editBar = ui::addToolBar(this, tr("Waveform tools"));
    editBar->setObjectName(QStringLiteral("WaveformToolbar"));
    editBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    editBar->setIconSize(QSize(20, 20));
    editBar->setMovable(false);
    editBar->setFloatable(false);
    editBar->setAllowedAreas(Qt::TopToolBarArea);
    editBar->toggleViewAction()->setEnabled(false);
    editBar->toggleViewAction()->setVisible(false);

    scenarioSelectorLabel_ = ui::text(tr("Waveform"), editBar);
    scenarioSelectorLabel_->setObjectName(
        QStringLiteral("WaveformSelectorLabel"));
    scenarioSelectorLabel_->setAccessibleName(tr("Waveform selector label"));
    scenarioSelectorLabelAction_ = editBar->addWidget(
        scenarioSelectorLabel_);
    scenarioSelectorLabelAction_->setObjectName(
        QStringLiteral("WaveformSelectorLabelToolbarAction"));

    scenarioSelector_ = ui::comboBox(editBar);
    scenarioSelector_->setObjectName(QStringLiteral("WaveformSelector"));
    scenarioSelector_->setAccessibleName(tr("Waveform to edit"));
    scenarioSelector_->setMinimumWidth(150);
    scenarioSelector_->setMaximumWidth(260);
    scenarioSelector_->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    scenarioSelector_->setMinimumContentsLength(16);
    scenarioSelector_->setContextMenuPolicy(Qt::CustomContextMenu);
    scenarioSelectorAction_ = editBar->addWidget(scenarioSelector_);
    scenarioSelectorAction_->setObjectName(
        QStringLiteral("WaveformSelectorToolbarAction"));
    connect(
        scenarioSelector_,
        &QComboBox::currentIndexChanged,
        this,
        [this](const int row) {
            if (row < 0) return;
            const auto index = scenarioSelector_->itemData(row).toULongLong();
            switchActiveScenario(static_cast<std::size_t>(index));
        });
    connect(
        scenarioSelector_,
        &QWidget::customContextMenuRequested,
        this,
        &MainWindow::showScenarioSelectorContextMenu);
    scenarioSelectorSeparatorAction_ = editBar->addSeparator();
    scenarioSelectorSeparatorAction_->setObjectName(
        QStringLiteral("WaveformSelectorSeparatorAction"));
    populateScenarioSelector();

    markerAction_ = editBar->addAction(
        ui::icon(ui::Icon::Measure, this),
        tr("Measure"));
    markerAction_->setObjectName(QStringLiteral("MeasureToolAction"));
    markerAction_->setCheckable(true);
    markerAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
    markerAction_->setToolTip(
        tr("Measure time and values; Ctrl creates a saved marker, Ctrl+M toggles, Esc exits"));
    connect(markerAction_, &QAction::toggled, this, [this](const bool checked) {
        if (checked && !canvas_->commitPendingInlineEdits()) {
            const QSignalBlocker blocker(markerAction_);
            markerAction_->setChecked(false);
            return;
        }
        if (checked) {
            if (relationAction_ && relationAction_->isChecked()) {
                const QSignalBlocker blocker(relationAction_);
                relationAction_->setChecked(false);
            }
            closeSignalFind(false);
            closeGoToTime(false);
        }
        canvas_->setTool(checked ? WaveCanvas::Tool::Marker : WaveCanvas::Tool::WaveEdit);
        updateWaveContext();
        updateSegmentActions();
        statusBar()->showMessage(
            checked
                ? tr("Measure: click or drag · Ctrl locks · Shift compares · Esc exits")
                : tr("Direct waveform editing active"),
            5'000);
    });

    relationAction_ = new QAction(
        ui::icon(ui::Icon::Link, this),
        tr("Edit relations"),
        this);
    editBar->addAction(relationAction_);
    relationAction_->setObjectName(QStringLiteral("RelationToolAction"));
    relationAction_->setCheckable(true);
    relationAction_->setShortcut(
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R));
    relationAction_->setToolTip(
        tr("Create, select, retarget, or delete event relations; Esc exits"));
    connect(relationAction_, &QAction::toggled, this, [this](const bool checked) {
        if (checked && !canvas_->commitPendingInlineEdits()) {
            const QSignalBlocker blocker(relationAction_);
            relationAction_->setChecked(false);
            return;
        }
        if (checked) {
            if (markerAction_ && markerAction_->isChecked()) {
                const QSignalBlocker blocker(markerAction_);
                markerAction_->setChecked(false);
            }
            closeSignalFind(false);
            closeGoToTime(false);
            if (showRelationsAction_ && !showRelationsAction_->isChecked()) {
                showRelationsAction_->setChecked(true);
            } else {
                canvas_->setRelationsVisible(true);
            }
        }
        canvas_->setTool(
            checked
                ? WaveCanvas::Tool::Relation
                : WaveCanvas::Tool::WaveEdit);
        updateWaveContext();
        updateSegmentActions();
        statusBar()->showMessage(
            checked
                ? tr("Relations: drag between events · click a line · drag an endpoint · Delete removes · Esc exits")
                : tr("Direct waveform editing active"),
            5'000);
    });

    asyncTimingAction_ = editBar->addAction(ui::icon(ui::Icon::Sync, this), tr("Timing: Grid"));
    asyncTimingAction_->setObjectName(QStringLiteral("AsyncTimingAction"));
    asyncTimingAction_->setCheckable(true);
    asyncTimingAction_->setChecked(false);
    asyncTimingAction_->setToolTip(
        tr("Clock-associated signals use one clock beat; unclocked signals use the visible fixed grid. Click to allow asynchronous tick offsets."));
    connect(asyncTimingAction_, &QAction::toggled, this, [this](const bool enabled) {
        if (!canvas_->commitPendingInlineEdits()) {
            const QSignalBlocker blocker(asyncTimingAction_);
            asyncTimingAction_->setChecked(!enabled);
            return;
        }
        canvas_->setAsynchronousEditing(enabled);
        updateWaveContext();
        updateSegmentActions();
    });

    editBar->addSeparator();

    auto* rangeEditPalette = canvas_->rangeEditPaletteWidget();
    rangeEditPaletteAction_ = editBar->addWidget(rangeEditPalette);
    rangeEditPaletteAction_->setObjectName(QStringLiteral("RangeEditToolbarAction"));
    rangeEditPalette->ensurePolished();
    editBar->ensurePolished();
    editBar->setMinimumHeight(editBar->sizeHint().height());
    rangeEditPaletteAction_->setVisible(false);
    connect(
        canvas_,
        &WaveCanvas::rangeEditPaletteVisibilityChanged,
        rangeEditPaletteAction_,
        &QAction::setVisible);

    signalFindWidget_ = new QFrame(canvas_->viewport());
    signalFindWidget_->setObjectName(QStringLiteral("SignalFindBar"));
    auto* signalFindLayout = new QHBoxLayout(signalFindWidget_);
    signalFindLayout->setContentsMargins(0, 0, 0, 0);
    signalFindLayout->setSpacing(4);
    signalFindLayout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    signalFindEdit_ = ui::lineEdit(signalFindWidget_);
    signalFindEdit_->setObjectName(QStringLiteral("SignalFindEdit"));
    signalFindEdit_->setPlaceholderText(tr("Find signal"));
    signalFindEdit_->setAccessibleName(tr("Find visible signal"));
    signalFindEdit_->setToolTip(
        tr("Type to select a visible signal; Enter finds next, Shift+Enter finds previous"));
    signalFindEdit_->setClearButtonEnabled(true);
    signalFindEdit_->setMinimumWidth(0);
    signalFindEdit_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    signalFindEdit_->addAction(ui::icon(ui::Icon::Search, signalFindEdit_), QLineEdit::LeadingPosition);
    signalFindEdit_->setProperty("searchResultPosition", QStringLiteral("0/0"));
    signalFindEdit_->installEventFilter(this);
    signalFindLayout->addWidget(signalFindEdit_, 1);
    canvas_->setSignalHeaderWidget(signalFindWidget_);
    connect(signalFindEdit_, &QLineEdit::textChanged, this, [this] {
        signalFindMatchIndex_ = -1;
        updateSignalFind();
    });

    goToTimeWidget_ = new QFrame(editBar);
    goToTimeWidget_->setObjectName(QStringLiteral("GoToTimeBar"));
    goToTimeWidget_->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);
    auto* goToTimeLayout = new QHBoxLayout(goToTimeWidget_);
    goToTimeLayout->setContentsMargins(0, 0, 0, 0);
    goToTimeLayout->setSpacing(4);
    goToTimeLayout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    goToTimeLabel_ = ui::text(tr("Go to"), goToTimeWidget_);
    goToTimeLabel_->setObjectName(QStringLiteral("GoToTimeLabel"));
    goToTimeLabel_->installEventFilter(this);
    goToTimeLabel_->hide();
    goToTimeLayout->addWidget(goToTimeLabel_);

    goToTimeEdit_ = ui::lineEdit(goToTimeWidget_);
    goToTimeEdit_->setObjectName(QStringLiteral("GoToTimeEdit"));
    goToTimeEdit_->setPlaceholderText(tr("2.5 ns or cycle 25"));
    goToTimeEdit_->setAccessibleName(tr("Exact timeline position"));
    goToTimeEdit_->setToolTip(
        tr("Enter a decimal ps, ns, us, or ms value, an integer tick, or a clock cycle within the scenario"));
    goToTimeEdit_->setClearButtonEnabled(true);
    goToTimeEdit_->setFixedWidth(94);
    goToTimeEdit_->installEventFilter(this);
    goToTimeLayout->addWidget(goToTimeEdit_);
    goToTimeUnit_ = ui::comboBox(goToTimeWidget_);
    goToTimeUnit_->setObjectName(QStringLiteral("GoToTimeUnit"));
    goToTimeUnit_->setAccessibleName(tr("Time unit"));
    goToTimeUnit_->addItems({"ps","ns","us","ms"});
    goToTimeUnit_->setCurrentText("ns");
    goToTimeUnit_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    goToTimeUnit_->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
    goToTimeLayout->addWidget(goToTimeUnit_);
    connect(goToTimeUnit_, &QComboBox::currentIndexChanged, this, [this] {
        if (!goToTimeEdit_->isModified()) syncGoToTimeEditor(true);
    });

    goToTimeRangeLabel_ = ui::text(QStringLiteral("0 ps–0 ps"), goToTimeWidget_);
    goToTimeRangeLabel_->setObjectName(QStringLiteral("GoToTimeRangeLabel"));
    goToTimeRangeLabel_->setAlignment(Qt::AlignCenter);
    goToTimeRangeLabel_->setMinimumWidth(90);
    goToTimeRangeLabel_->setAccessibleName(tr("Available timeline range"));
    goToTimeRangeLabel_->hide();
    goToTimeLayout->addWidget(goToTimeRangeLabel_);

    const auto makeGoToTimeButton = [goToTimeLayout, this](
                                        const QString& text,
                                        const QString& objectName,
                                        const QString& accessibleName,
                                        const QString& toolTip) {
        auto* button = ui::toolButton(goToTimeWidget_);
        button->setText(text);
        button->setObjectName(objectName);
        button->setAccessibleName(accessibleName);
        button->setToolTip(toolTip);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        goToTimeLayout->addWidget(button);
        return button;
    };
    goToTimeOtherEdgeButton_ = makeGoToTimeButton(
        tr("Other edge"),
        QStringLiteral("GoToTimeOtherEdgeButton"),
        tr("Edit the other selected range edge"),
        tr("Keep the range and switch the exact editor to its other edge"));
    goToTimeOtherEdgeButton_->setVisible(false);
    goToTimeGoButton_ = makeGoToTimeButton(
        tr("Go"),
        QStringLiteral("GoToTimeGoButton"),
        tr("Go to exact time"),
        tr("Move the edit cursor to this time (Enter)"));
    goToTimeCloseButton_ = makeGoToTimeButton(
        QStringLiteral("×"),
        QStringLiteral("GoToTimeCloseButton"),
        tr("Close time navigation"),
        tr("Close time navigation (Esc)"));
    goToTimeOtherEdgeButton_->setIcon(ui::icon(ui::Icon::Swap, this));
    goToTimeGoButton_->setIcon(ui::icon(ui::Icon::GoTo, this));
    goToTimeCloseButton_->setIcon(ui::icon(ui::Icon::Close, this));
    for (auto* button : {goToTimeOtherEdgeButton_, goToTimeGoButton_, goToTimeCloseButton_}) {
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
    goToTimeCloseButton_->hide();
    goToTimeGoButton_->hide();

    goToTimeWidgetAction_ = editBar->addWidget(goToTimeWidget_);
    goToTimeWidgetAction_->setObjectName(QStringLiteral("GoToTimeToolbarAction"));
    goToTimeWidgetAction_->setVisible(true);
    connect(goToTimeEdit_, &QLineEdit::textChanged, this, [this] {
        if (!goToTimeWidgetAction_ || !goToTimeWidgetAction_->isVisible()) return;
        setSemanticState(goToTimeEdit_, {});
        statusBar()->showMessage(
            goToTimeEditsRange_
                ? goToTimeEditsRangeWidth_
                    ? tr("Enter sets the exact range width · Other edge reverses direction · Esc returns to the range")
                    : tr("Enter sets the active range edge exactly · Other edge switches endpoints · Esc returns to the range")
                : tr("Enter jumps to this exact time · Esc closes without moving"));
    });
    connect(goToTimeOtherEdgeButton_, &QToolButton::clicked, this, [this] {
        if (!goToTimeEditsRange_ || !canvas_) return;
        const auto anchor = canvas_->explicitRangeAnchorTick();
        if (!anchor) return;
        canvas_->goToTick(*anchor);
        syncGoToTimeEditor(true);
        statusBar()->showMessage(
            goToTimeEditsRangeWidth_
                ? tr("Range width direction reversed · enter an exact width · Enter applies · Esc returns")
                : tr("Editing the other range edge · enter an exact time · Enter applies · Esc returns"));
    });
    connect(goToTimeGoButton_, &QToolButton::clicked, this, [this] {
        submitGoToTime();
    });
    connect(goToTimeCloseButton_, &QToolButton::clicked, this, [this] {
        closeGoToTime();
    });
    connect(
        canvas_,
        &WaveCanvas::exactRangeTimeEditRequested,
        this,
        &MainWindow::showGoToTime);
    connect(
        canvas_,
        &WaveCanvas::busEditPaletteVisibilityChanged,
        this,
        [this](const bool visible) {
            if (visible) closeSignalFind(false);
            if (visible && goToTimeWidgetAction_
                && goToTimeWidgetAction_->isVisible()) {
                closeGoToTime(false);
            }
        });
    connect(
        canvas_,
        &WaveCanvas::rangeEditPaletteVisibilityChanged,
        this,
        [this](const bool visible) {
            if (!visible && goToTimeEditsRange_
                && goToTimeWidgetAction_
                && goToTimeWidgetAction_->isVisible()) {
                closeGoToTime(false);
            }
            if (visible) closeSignalFind(false);
            if (visible && goToTimeWidgetAction_ && goToTimeWidgetAction_->isVisible()) {
                closeGoToTime(false);
            }
        });
    auto* zoomInAction = editBar->addAction(
        ui::icon(ui::Icon::ZoomIn, this),
        tr("Zoom in"));
    zoomInAction->setObjectName(QStringLiteral("ZoomInAction"));
    zoomInAction->setShortcut(QKeySequence::ZoomIn);
    connect(zoomInAction, &QAction::triggered, canvas_, &WaveCanvas::zoomIn);
    zoomInAction->setToolTip(
        tr("Zoom in around the visible edit cursor, or the viewport center"));
    auto* zoomOutAction = editBar->addAction(
        ui::icon(ui::Icon::ZoomOut, this),
        tr("Zoom out"));
    zoomOutAction->setObjectName(QStringLiteral("ZoomOutAction"));
    zoomOutAction->setShortcut(QKeySequence::ZoomOut);
    connect(zoomOutAction, &QAction::triggered, canvas_, &WaveCanvas::zoomOut);
    zoomOutAction->setToolTip(
        tr("Zoom out around the visible edit cursor, or the viewport center"));
    auto* fitAction = editBar->addAction(
        ui::icon(ui::Icon::Fit, this),
        tr("Fit scenario"));
    fitAction->setObjectName(QStringLiteral("FitScenarioAction"));
    fitAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    fitAction->setShortcutContext(Qt::WindowShortcut);
    fitAction->setToolTip(tr("Fit the complete scenario"));
    const auto* firstAction = editBar->actions().front();
    for (auto* action : {zoomInAction,zoomOutAction,fitAction}) {
        editBar->removeAction(action);
        editBar->insertAction(const_cast<QAction*>(firstAction),action);
    }
    auto* patternAction = editBar->addAction(ui::icon(ui::Icon::WavePattern,this),tr("Quick Bit waveform"));
    patternAction->setObjectName(QStringLiteral("QuickWaveformAction"));
    patternAction->setToolTip(tr("Preview a binary sequence and drag the confirmed fragment onto a Bit signal"));
    connect(patternAction,&QAction::triggered,this,[this] {
        if (!commitPendingEdits()) return;
        if (auto* existing = findChild<QWidget*>(QStringLiteral("QuickWaveformComposer"))) {
            existing->show(); existing->raise(); return;
        }
        const auto* scenario = activeScenario();
        const auto* lane = scenario ? findLane(*scenario,canvas_->selectedLaneId().toStdString()) : nullptr;
        const auto* clock = lane ? findClock(project_,lane->clockDomainId) : nullptr;
        const auto step = clock && clock->isValid() ? clock->period
            : toTicks(10,TimeUnit::Nanosecond,project_.timeBase).value_or(Tick{1});
        createQuickWaveformComposer(project_.timeBase,step,clock && clock->isValid(),this);
    });
    auto* spacer = new QWidget(editBar);
    spacer->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    editBar->addWidget(spacer);
    editBar->addWidget(canvas_->takeDurationControl(editBar));
    connect(fitAction, &QAction::triggered, this, [this] {
        if (canvas_->hasExplicitRangeSelection()) {
            canvas_->fitSelection();
            statusBar()->showMessage(
                tr("Fitted selected range · Esc clears selection · Fit scenario returns to overview"),
                5'000);
        } else {
            canvas_->fitScenario();
            statusBar()->showMessage(tr("Fitted complete scenario"), 3'000);
        }
    });
    connect(
        canvas_,
        &WaveCanvas::rangeEditPaletteVisibilityChanged,
        fitAction,
        [this, fitAction](const bool rangeVisible) {
            fitAction->setText(
                rangeVisible
                    ? tr("Fit selection")
                    : tr("Fit scenario"));
            fitAction->setToolTip(
                rangeVisible
                    ? tr("Fit the selected time range and keep it editable")
                    : tr("Fit the complete scenario"));
        });
}
void MainWindow::createDocks()
{
    auto* navigatorTabs = ui::tabs();
    signalTree_ = ui::tree();
    signalTree_->setHeaderLabels({tr("Signal"), tr("Type")});
    signalTree_->setRootIsDecorated(false);
    signalTree_->setAlternatingRowColors(true);
    connect(
        signalTree_,
        &QTreeWidget::itemClicked,
        this,
        [this](QTreeWidgetItem* item, int) {
            const auto laneId = item ? item->data(0, Qt::UserRole).toString() : QString{};
            if (!laneId.isEmpty()) canvas_->revealLocation(laneId, canvas_->cursorTick());
        });
    clockTree_ = ui::tree();
    clockTree_->setHeaderLabels({tr("Clock"), tr("Period")});
    clockTree_->setRootIsDecorated(false);
    connect(
        clockTree_,
        &QTreeWidget::itemDoubleClicked,
        this,
        [this](QTreeWidgetItem*, int) { editSelectedClock(); });
    groupTree_ = ui::tree();
    groupTree_->setHeaderLabels({tr("Group / signal"), tr("Type")});
    groupTree_->setRootIsDecorated(true);
    groupTree_->setAlternatingRowColors(true);
    connect(
        groupTree_,
        &QTreeWidget::itemClicked,
        this,
        [this](QTreeWidgetItem* item, int) {
            const auto laneId = item ? item->data(0, Qt::UserRole).toString() : QString{};
            if (!laneId.isEmpty()) canvas_->revealLocation(laneId, canvas_->cursorTick());
        });
    navigatorTabs->addTab(signalTree_, tr("Signals"));
    navigatorTabs->addTab(clockTree_, tr("Clocks"));
    navigatorTabs->addTab(groupTree_, tr("Groups"));
    resourceTree_ = ui::tree();
    resourceTree_->setHeaderLabels({tr("Linked resource"), tr("Status")});
    resourceTree_->setRootIsDecorated(false);
    resourceTree_->setAlternatingRowColors(true);
    connect(resourceTree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        const auto path = item->data(0, Qt::UserRole).toString();
        if (!path.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });
    navigatorTabs->addTab(resourceTree_, tr("Resources"));
    auto* leftDock = new QDockWidget(tr("Project"), this);
    leftDock->setObjectName(QStringLiteral("ProjectDock"));
    leftDock->setWidget(navigatorTabs);
    leftDock->setMinimumWidth(220);
    addDockWidget(Qt::LeftDockWidgetArea, leftDock);

    inspectorTree_ = ui::tree();
    inspectorTree_->setHeaderLabels({tr("Property"), tr("Value")});
    inspectorTree_->setRootIsDecorated(false);
    inspectorTree_->setAlternatingRowColors(true);
    auto* rightDock = new QDockWidget(tr("Inspector"), this);
    rightDock->setObjectName(QStringLiteral("InspectorDock"));
    rightDock->setWidget(inspectorTree_);
    rightDock->setMinimumWidth(260);
    addDockWidget(Qt::RightDockWidgetArea, rightDock);

    bottomTabs_ = ui::tabs();
    auto* bottomTabs = bottomTabs_;
    eventTable_ = ui::table();
    eventTable_->setColumnCount(7);
    eventTable_->setHorizontalHeaderLabels({
        tr("Time / cycle"),
        tr("Action"),
        tr("Target"),
        tr("Value"),
        tr("Expected result"),
        tr("Clock domain"),
        tr("Description"),
    });
    eventTable_->horizontalHeader()->setStretchLastSection(true);
    eventTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    eventTable_->setSortingEnabled(true);
    connect(eventTable_, &QTableWidget::cellChanged, this, &MainWindow::eventCellChanged);
    connect(eventTable_, &QTableWidget::cellDoubleClicked, this, [this](int, int) {
        revealSelectedEvent();
    });
    auto* eventPanel = new QWidget;
    auto* eventLayout = new QVBoxLayout(eventPanel);
    eventLayout->setContentsMargins(0, 0, 0, 0);
    eventLayout->setSpacing(0);
    auto* eventBar = ui::toolBar();
    eventBar->setIconSize(QSize(16, 16));
    eventBar->addAction(
        ui::icon(ui::Icon::Add, this),
        tr("Add event"),
        this,
        &MainWindow::addEvent);
    eventBar->addAction(
        ui::icon(ui::Icon::Remove, this),
        tr("Remove event"),
        this,
        &MainWindow::removeSelectedEvent);
    auto* eventFilter = ui::lineEdit();
    eventFilter->setClearButtonEnabled(true);
    eventFilter->setPlaceholderText(tr("Filter events"));
    eventFilter->setMaximumWidth(240);
    eventBar->addSeparator();
    eventBar->addWidget(eventFilter);
    connect(eventFilter, &QLineEdit::textChanged, this, [this](const QString& filter) {
        for (int row = 0; row < eventTable_->rowCount(); ++row) {
            bool matches = filter.isEmpty();
            for (int column = 0; !matches && column < eventTable_->columnCount(); ++column) {
                const auto* item = eventTable_->item(row, column);
                matches = item && item->text().contains(filter, Qt::CaseInsensitive);
            }
            eventTable_->setRowHidden(row, !matches);
        }
    });
    eventLayout->addWidget(eventBar);
    eventLayout->addWidget(eventTable_);
    bottomTabs->addTab(eventPanel, tr("Events"));

    relationTable_ = ui::table();
    relationTable_->setObjectName(QStringLiteral("RelationTable"));
    relationTable_->setColumnCount(8);
    relationTable_->setHorizontalHeaderLabels({
        tr("Source"),
        tr("Target"),
        tr("Min delay"),
        tr("Max delay"),
        tr("Clock domain"),
        tr("Condition"),
        tr("Severity"),
        tr("Description"),
    });
    relationTable_->horizontalHeader()->setStretchLastSection(true);
    relationTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    relationTable_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(
        relationTable_,
        &QTableWidget::cellChanged,
        this,
        &MainWindow::relationCellChanged);
    connect(relationTable_, &QTableWidget::cellDoubleClicked, this, [this](const int row, int) {
        const auto* item = relationTable_->item(row, 0);
        if (!item) return;
        const auto laneId = item->data(Qt::UserRole).toString();
        const auto tick = item->data(Qt::UserRole + 1).toLongLong();
        if (!laneId.isEmpty()) canvas_->revealLocation(laneId, tick);
    });
    auto* relationPanel = new QWidget;
    auto* relationLayout = new QVBoxLayout(relationPanel);
    relationLayout->setContentsMargins(0, 0, 0, 0);
    relationLayout->setSpacing(0);
    auto* relationBar = ui::toolBar();
    relationBar->setIconSize(QSize(16, 16));
    relationBar->addAction(
        ui::icon(ui::Icon::Remove, this),
        tr("Remove relation"),
        this,
        &MainWindow::removeSelectedRelation);
    relationLayout->addWidget(relationBar);
    relationLayout->addWidget(relationTable_);
    bottomTabs->addTab(relationPanel, tr("Relations"));

    validationTable_ = ui::table();
    validationTable_->setColumnCount(4);
    validationTable_->setHorizontalHeaderLabels({
        tr("Severity"),
        tr("Result"),
        tr("Message"),
        tr("Location"),
    });
    validationTable_->horizontalHeader()->setStretchLastSection(false);
    validationTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    validationTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    validationTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    connect(
        validationTable_,
        &QTableWidget::cellDoubleClicked,
        this,
        &MainWindow::revealValidationIssue);
    bottomTabs->addTab(validationTable_, tr("Validation"));
    auto* bottomDock = new QDockWidget(tr("Scenario"), this);
    bottomDock->setObjectName(QStringLiteral("ScenarioDock"));
    bottomDock->setWidget(bottomTabs);
    bottomDock->setMinimumHeight(190);
    addDockWidget(Qt::BottomDockWidgetArea, bottomDock);
}

void MainWindow::populateSignalTree()
{
    signalTree_->clear();
    const auto* scenario = activeScenario();
    if (scenario) {
        for (const auto& lane : scenario->lanes) {
            auto* item = new QTreeWidgetItem({
                QString::fromStdString(lane.name),
                laneKindText(lane.kind),
            });
            item->setData(0, Qt::UserRole, QString::fromStdString(lane.id));
            item->setForeground(0, QColor(QString::fromStdString(lane.color)));
            signalTree_->addTopLevelItem(item);
        }
    }
    signalTree_->resizeColumnToContents(0);
    populateGroupTree();
}

void MainWindow::populateClockTree()
{
    clockTree_->clear();
    for (const auto& clock : project_.clockDomains) {
        auto* item = new QTreeWidgetItem({
            QString::fromStdString(clock.name),
            QString::fromStdString(formatTick(clock.period, project_.timeBase)),
        });
        item->setData(0, Qt::UserRole, QString::fromStdString(clock.id));
        item->setToolTip(
            0,
            tr("Double-click to edit period, phase, duty cycle, active edge and reset condition"));
        clockTree_->addTopLevelItem(item);
    }
    clockTree_->resizeColumnToContents(0);
}

void MainWindow::populateGroupTree()
{
    if (!groupTree_) return;
    groupTree_->clear();
    const auto* scenario = activeScenario();
    if (!scenario) return;

    std::map<std::string, QTreeWidgetItem*> groups;
    for (const auto& lane : scenario->lanes) {
        if (lane.kind != LaneKind::Group) continue;
        auto* item = new QTreeWidgetItem({
            QString::fromStdString(lane.name),
            tr("group"),
        });
        item->setData(0, Qt::UserRole, QString::fromStdString(lane.id));
        groupTree_->addTopLevelItem(item);
        groups.emplace(lane.id, item);
    }
    for (const auto& lane : scenario->lanes) {
        if (lane.kind == LaneKind::Group || lane.groupId.empty()) continue;
        auto iterator = groups.find(lane.groupId);
        if (iterator == groups.end()) {
            auto* unresolved = new QTreeWidgetItem({
                QString::fromStdString(lane.groupId),
                tr("unresolved group"),
            });
            unresolved->setForeground(1, QColor(198, 40, 40));
            groupTree_->addTopLevelItem(unresolved);
            iterator = groups.emplace(lane.groupId, unresolved).first;
        }
        auto* child = new QTreeWidgetItem({
            QString::fromStdString(lane.name),
            laneKindText(lane.kind),
        });
        child->setData(0, Qt::UserRole, QString::fromStdString(lane.id));
        child->setForeground(0, QColor(QString::fromStdString(lane.color)));
        iterator->second->addChild(child);
    }
    groupTree_->expandAll();
    groupTree_->resizeColumnToContents(0);
}

void MainWindow::populateLinkedResources()
{
    if (!resourceTree_) return;
    resourceTree_->clear();
    const auto projectDirectory = projectFile_.isEmpty()
        ? QDir::current()
        : QFileInfo(projectFile_).absoluteDir();
    for (const auto& resource : project_.linkedResources) {
        const auto label = resource.summary.empty()
            ? QString::fromStdString(resource.stableId)
            : QString::fromStdString(resource.summary);
        QString status = tr("ID reference");
        QString resolvedPath;
        if (!resource.path.empty()) {
            const auto storedPath = QString::fromUtf8(resource.path);
            resolvedPath = QFileInfo(storedPath).isAbsolute()
                ? QDir::cleanPath(storedPath)
                : projectDirectory.absoluteFilePath(storedPath);
            status = QFileInfo::exists(resolvedPath) ? tr("Resolved") : tr("Unresolved");
        }
        auto* item = new QTreeWidgetItem({label, status});
        item->setData(
            0,
            Qt::UserRole,
            status == tr("Resolved") ? resolvedPath : QString{});
        item->setToolTip(
            0,
            tr("Kind: %1\nStable ID: %2\nHash: %3\nPath: %4")
                .arg(
                    QString::fromStdString(resource.kind),
                    QString::fromStdString(resource.stableId),
                    QString::fromStdString(resource.contentHash),
                    QString::fromUtf8(resource.path)));
        if (status == tr("Unresolved")) item->setForeground(1, QColor(198, 40, 40));
        resourceTree_->addTopLevelItem(item);
    }
    resourceTree_->resizeColumnToContents(0);
}

void MainWindow::populateBottomTables()
{
    populatingTables_ = true;
    const QSignalBlocker eventBlocker(eventTable_);
    const auto sortingEnabled = eventTable_->isSortingEnabled();
    eventTable_->setSortingEnabled(false);
    eventTable_->setRowCount(0);
    const auto* scenario = activeScenario();
    if (!scenario) {
        eventTable_->setSortingEnabled(sortingEnabled);
        populatingTables_ = false;
        populateRelationTable();
        populateValidationTable();
        return;
    }
    eventTable_->setRowCount(static_cast<int>(scenario->events.size()));
    for (int row = 0; row < eventTable_->rowCount(); ++row) {
        const auto& event = scenario->events.at(static_cast<std::size_t>(row));
        const auto* lane = findLane(*scenario, event.laneId);
        const std::array<QString, 7> values{{
            event.cycle
                ? tr("cycle %1").arg(*event.cycle)
                : QString::fromStdString(formatTick(event.tick, project_.timeBase)),
            actionText(event.action),
            lane ? QString::fromStdString(lane->name) : QString::fromStdString(event.laneId),
            QString::fromStdString(event.value),
            QString::fromStdString(event.expectedResult),
            QString::fromStdString(event.clockDomainId),
            QString::fromStdString(event.description),
        }};
        for (int column = 0; column < static_cast<int>(values.size()); ++column) {
            auto* item = new QTableWidgetItem(values.at(column));
            if (column == 0) {
                item->setData(Qt::UserRole, QString::fromStdString(event.id));
                item->setData(Qt::UserRole + 1, event.tick);
            }
            eventTable_->setItem(row, column, item);
        }
    }
    eventTable_->setSortingEnabled(sortingEnabled);
    populatingTables_ = false;
    populateRelationTable();
    populateValidationTable();
}

void MainWindow::populateRelationTable()
{
    const QSignalBlocker blocker(relationTable_);
    relationTable_->setRowCount(0);
    const auto* scenario = activeScenario();
    if (!scenario) return;
    relationTable_->setRowCount(static_cast<int>(scenario->relations.size()));
    for (int row = 0; row < relationTable_->rowCount(); ++row) {
        const auto& relation = scenario->relations.at(static_cast<std::size_t>(row));
        const auto* source = findEvent(*scenario, relation.sourceEventId);
        const auto* target = findEvent(*scenario, relation.targetEventId);
        const auto* sourceLane = source ? findLane(*scenario, source->laneId) : nullptr;
        const auto* targetLane = target ? findLane(*scenario, target->laneId) : nullptr;
        const auto describeEvent = [this](const Event* event, const Lane* lane, const std::string& fallback) {
            if (!event) return QString::fromStdString(fallback);
            return tr("%1 @ %2")
                .arg(lane ? QString::fromStdString(lane->name) : QString::fromStdString(event->laneId))
                .arg(QString::fromStdString(formatTick(event->tick, project_.timeBase)));
        };
        const std::array<QString, 8> values{{
            describeEvent(source, sourceLane, relation.sourceEventId),
            describeEvent(target, targetLane, relation.targetEventId),
            QString::fromStdString(formatTick(relation.minimumDelay, project_.timeBase)),
            QString::fromStdString(formatTick(relation.maximumDelay, project_.timeBase)),
            QString::fromStdString(relation.clockDomainId),
            QString::fromStdString(relation.condition),
            severityText(relation.severity),
            QString::fromStdString(relation.description),
        }};
        for (int column = 0; column < static_cast<int>(values.size()); ++column) {
            auto* item = new QTableWidgetItem(values.at(column));
            if (column == 0) {
                item->setData(
                    Qt::UserRole,
                    source ? QString::fromStdString(source->laneId) : QString{});
                item->setData(Qt::UserRole + 1, source ? source->tick : 0);
                item->setData(Qt::UserRole + 2, QString::fromStdString(relation.id));
            }
            if (column < 2) {
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            }
            relationTable_->setItem(row, column, item);
        }
    }
}

void MainWindow::populateValidationTable()
{
    const QSignalBlocker blocker(validationTable_);
    validationTable_->setRowCount(0);
    const auto* scenario = activeScenario();
    if (!scenario) return;
    const auto issues = validateScenario(project_, *scenario);
    validationTable_->setRowCount(static_cast<int>(issues.size()));
    for (int row = 0; row < validationTable_->rowCount(); ++row) {
        const auto& issue = issues.at(static_cast<std::size_t>(row));
        const auto code = toString(issue.code);
        const auto* lane = findLane(*scenario, issue.laneId);
        const std::array<QString, 4> values{{
            severityText(issue.severity),
            QString::fromLatin1(code.data(), static_cast<qsizetype>(code.size())),
            QString::fromStdString(issue.message),
            issue.laneId.empty()
                ? QString{}
                : tr("%1 @ %2")
                    .arg(lane ? QString::fromStdString(lane->name) : QString::fromStdString(issue.laneId))
                    .arg(QString::fromStdString(formatTick(issue.tick, project_.timeBase))),
        }};
        for (int column = 0; column < static_cast<int>(values.size()); ++column) {
            auto* item = new QTableWidgetItem(values.at(column));
            if (column == 0) {
                item->setData(Qt::UserRole, QString::fromStdString(issue.laneId));
                item->setData(Qt::UserRole + 1, issue.tick);
                const QColor color = issue.severity == Severity::Error
                    ? QColor(239, 108, 115)
                    : issue.severity == Severity::Warning
                        ? QColor(255, 183, 77)
                        : QColor(100, 181, 246);
                item->setForeground(color);
            }
            validationTable_->setItem(row, column, item);
        }
    }
}

void MainWindow::updateWindowTitle()
{
    const auto name = project_.name.empty()
        ? tr("Untitled")
        : QString::fromStdString(project_.name);
    const auto displayName = project_.scenarios.size() > 1
        ? tr("%1 · %2").arg(name, activeScenarioLabel())
        : name;
    setWindowTitle(
        tr("%1%2 — Tickx")
            .arg(displayName)
            .arg(dirty_ ? QStringLiteral(" *") : QString{}));
    QString state;
    QString semanticState;
    if (recoveryLoaded_) {
        state = tr("Recovery loaded · Save required");
        semanticState = QStringLiteral("warning");
    } else if (projectFile_.isEmpty()) {
        state = dirty_ ? tr("Not saved · changes") : tr("Not saved");
        semanticState = dirty_
            ? QStringLiteral("warning")
            : QStringLiteral("empty");
    } else if (dirty_) {
        state = tr("Unsaved changes");
        semanticState = QStringLiteral("warning");
    } else {
        state = tr("Saved");
        semanticState = QStringLiteral("success");
    }
    setProperty("saveStateText",state);
    setProperty("saveStateSemantic",semanticState);
    setProperty("saveStateDetail",projectFile_.isEmpty() ? tr("This project has not been saved") : projectFile_);
}

bool MainWindow::loadFromPath(const QString& path, const bool preferRecovery, QString* automationError, const QString& expectedSha256)
{
    const auto selectedPath = preferRecovery || path.endsWith(QStringLiteral(".autosave"), Qt::CaseInsensitive)
        ? preferredProjectLoadPath(path, recoveryScope_)
        : path;
    QByteArray contents;
    const auto readRevision = projectFileRevision(selectedPath, &contents);
    if (!expectedSha256.isEmpty()
        && QString::fromLatin1(readRevision.sha256.toHex()) != expectedSha256) {
        if (automationError) *automationError = tr("Project changed while opening.");
        return false;
    }
    const auto result = deserializeProject(contents);
    if (!result.ok()) {
        if (automationError) *automationError = result.error;
        else ui::MessageBox::critical(this, tr("Open failed"), result.error);
        return false;
    }
    rememberActiveScenarioLocation();
    if (autosaveTimer_) autosaveTimer_->stop();
    ++autosaveGeneration_;
    autosavePending_ = false;
    canvas_->clearDocumentContexts();
    project_ = *result.project;
    const auto recoveredSnapshot = selectedPath.endsWith(
        QStringLiteral(".autosave"),
        Qt::CaseInsensitive);
    recoveryLoaded_ = recoveredSnapshot;
    projectFile_ = recoveredSnapshot ? snapshotOrigin(selectedPath).projectPath : selectedPath;
    loadedProjectRevision_ = recoveredSnapshot ? readRecoveryBaseRevision(project_) : readRevision;
    activeScenarioIndex_ = rememberedActiveScenarioIndex().value_or(
        std::size_t{0});
    if (!projectFile_.isEmpty() && QFileInfo(projectFile_).isFile()) {
        rememberProjectPath(projectFile_);
    }
    commandStack_.clear();
    resetEditTracking(!result.migrated && !recoveredSnapshot);
    canvas_->setDocument(&project_, activeScenario(), &commandStack_);
    populateScenarioSelector();
    rememberActiveScenario();
    const auto restoredLocation = restoreActiveScenarioLocation();
    closeSignalFind(false);
    closeGoToTime(false);
    updateCommandActions();
    updateWindowTitle();
    if (recoveredSnapshot) {
        statusBar()->showMessage(
            projectFile_.isEmpty()
                ? tr("Untitled recovery snapshot loaded; use Save to choose a project file")
                : tr("Recovery snapshot loaded; save to commit it to %1").arg(projectFile_),
            10'000);
    } else if (!result.warnings.isEmpty()) {
        statusBar()->showMessage(result.warnings.join(QStringLiteral("; ")), 10'000);
    } else {
        auto message = tr("Opened %1").arg(selectedPath);
        if (restoredLocation) {
            message.append(
                tr(" · resumed %1 · no edit range restored")
                    .arg(*restoredLocation));
        }
        statusBar()->showMessage(message, 5'000);
    }
    resetProjectFileMonitoring();
    if (recoveredSnapshot) scheduleExternalProjectInspection();
    if (dirty_) scheduleAutosave();
    return true;
}

bool MainWindow::writeToPath(const QString& path, QString* automationError)
{
    const auto previousProjectFile = projectFile_;
    const auto overwritesLoadedProject = !projectFile_.isEmpty()
        && sameProjectPath(path, projectFile_);
    if (overwritesLoadedProject) {
        const auto diskRevision = projectFileRevision(path);
        const auto unreadableRevision =
            loadedProjectRevision_.state == ProjectFileRevision::State::Unreadable
            || diskRevision.state == ProjectFileRevision::State::Unreadable;
        const auto stateChanged =
            loadedProjectRevision_.state != diskRevision.state;
        const auto contentChanged =
            loadedProjectRevision_.state == ProjectFileRevision::State::Present
            && diskRevision.state == ProjectFileRevision::State::Present
            && loadedProjectRevision_.sha256 != diskRevision.sha256;
        if (unreadableRevision || stateChanged || contentChanged) {
            if (automationError) {
                *automationError = tr("Project changed on disk; refresh or resolve the conflict first.");
                return false;
            }
            ui::MessageBox conflict(this);
            conflict.setIcon(QMessageBox::Warning);
            conflict.setWindowTitle(tr("Project changed on disk"));
            conflict.setText(
                recoveryLoaded_ && loadedProjectRevision_.state == ProjectFileRevision::State::Unreadable
                    ? tr("The recovery draft has no verified revision for the original project.")
                    : tr("Another application changed this waveform after it was opened."));
            conflict.setInformativeText(
                tr("Reload it to preserve those changes, save this version under a new name, or explicitly overwrite the external changes."));
            auto* reload = conflict.addButton(
                tr("Reload"), QMessageBox::AcceptRole);
            auto* saveAs = conflict.addButton(
                tr("Save As…"), QMessageBox::ActionRole);
            auto* overwrite = conflict.addButton(
                tr("Overwrite"), QMessageBox::DestructiveRole);
            auto* cancel = conflict.addButton(QMessageBox::Cancel);
            conflict.setDefaultButton(qobject_cast<QPushButton*>(cancel));
            conflict.setEscapeButton(cancel);
            conflict.exec();
            if (conflict.clickedButton() == reload) {
                if (loadFromPath(path, false)) {
                    isolateAbandonedRecoverySnapshotsAfterReload();
                }
                return false;
            }
            if (conflict.clickedButton() == saveAs) {
                QTimer::singleShot(0, this, [this] { saveProjectAs(); });
                return false;
            }
            if (conflict.clickedButton() != overwrite) return false;
        }
    }
    auto savedProject = project_;
    if (savedProject.name.empty() || savedProject.name == "Untitled") {
        auto inferred = QFileInfo(path).fileName();
        if (inferred.endsWith(QStringLiteral(".wave.json"), Qt::CaseInsensitive)) {
            inferred.chop(QStringLiteral(".wave.json").size());
        } else {
            inferred = QFileInfo(path).completeBaseName();
        }
        if (!inferred.trimmed().isEmpty()) savedProject.name = inferred.trimmed().toStdString();
    }

    QString error;
    QByteArray committedBytes;
    if (!saveProjectFileAtomic(savedProject, path, &error, &committedBytes)) {
        if (automationError) *automationError = error;
        else ui::MessageBox::critical(this, tr("Save failed"), error);
        return false;
    }
    project_.name.swap(savedProject.name);
    projectFile_ = path;
    loadedProjectRevision_ = {
        ProjectFileRevision::State::Present,
        QCryptographicHash::hash(committedBytes, QCryptographicHash::Sha256),
    };
    rememberProjectPath(projectFile_);
    rememberActiveScenario();
    rememberActiveScenarioLocation();
    recoveryLoaded_ = false;
    observedCommandStateId_ = commandStack_.stateId();
    cleanCommandStateId_ = observedCommandStateId_;
    cleanExternalRevision_ = externalRevision_;
    dirty_ = false;
    resetProjectFileMonitoring();
    if (autosaveTimer_) autosaveTimer_->stop();
    ++autosaveGeneration_;
    autosavePending_ = false;

    QString cleanupError;
    const auto removeRecoverySnapshot = [this, &cleanupError](const QString& projectPath) {
        const auto snapshotPath = autosavePathForProject(projectPath, recoveryScope_);
        if (snapshotPath.isEmpty()
            || !QFileInfo::exists(snapshotPath)
            || QFile::remove(snapshotPath)) {
            return;
        }
        if (!cleanupError.isEmpty()) cleanupError += QStringLiteral(", ");
        cleanupError += snapshotPath;
    };
    removeRecoverySnapshot(path);
    if (QString::compare(previousProjectFile, path, Qt::CaseInsensitive) != 0) {
        removeRecoverySnapshot(previousProjectFile);
    }

    updateWindowTitle();
    if (cleanupError.isEmpty()) {
        statusBar()->showMessage(tr("Saved %1").arg(path), 5'000);
    } else {
        statusBar()->showMessage(
            tr("Saved %1, but stale recovery snapshot remains: %2")
                .arg(path, cleanupError),
            10'000);
    }
    return true;
}

void MainWindow::isolateAbandonedRecoverySnapshotsAfterReload()
{
    const auto snapshotPath = autosavePathForProject(projectFile_, recoveryScope_);
    if (snapshotPath.isEmpty() || !QFileInfo::exists(snapshotPath)) return;

    const auto timestamp = QDateTime::currentDateTimeUtc().toString(
        QStringLiteral("yyyyMMdd-HHmmsszzz"));
    const auto isolatedPath = snapshotPath
        + QStringLiteral(".discarded-") + timestamp;
    if (QFile::rename(snapshotPath, isolatedPath)) {
        statusBar()->showMessage(
            tr("Reloaded the disk version; abandoned local recovery was preserved as %1")
                .arg(isolatedPath),
            10'000);
        return;
    }
    if (QFile::remove(snapshotPath)) {
        statusBar()->showMessage(
            tr("Reloaded the disk version; abandoned local recovery was removed"),
            8'000);
        return;
    }
    statusBar()->showMessage(
        tr("Reloaded the disk version, but its abandoned recovery snapshot could not be isolated: %1")
            .arg(snapshotPath),
        10'000);
}

bool MainWindow::discardRecoverySnapshots()
{
    if (autosaveTimer_) autosaveTimer_->stop();
    ++autosaveGeneration_;
    autosavePending_ = false;

    std::set<QString> paths;
    const auto currentPath = autosavePathForProject(projectFile_, recoveryScope_);
    if (!currentPath.isEmpty()) paths.insert(currentPath);
    const auto inFlightPath = autosaveInFlightPath_;
    if (!inFlightPath.isEmpty()) {
        paths.insert(inFlightPath);
        discardedAutosavePaths_.insert(inFlightPath);
        if (autosaveWatcher_) autosaveWatcher_->waitForFinished();
    }

    QStringList failures;
    for (const auto& path : paths) {
        if (QFileInfo::exists(path) && !QFile::remove(path)) failures.push_back(path);
    }
    if (failures.isEmpty()) return true;

    if (!inFlightPath.isEmpty()) discardedAutosavePaths_.erase(inFlightPath);
    scheduleAutosave();
    ui::MessageBox::warning(
        this,
        tr("Cannot discard recovery snapshot"),
        tr("The unsaved changes remain open because these recovery snapshots could not be removed:\n%1")
            .arg(failures.join(QLatin1Char('\n'))));
    return false;
}

bool MainWindow::confirmDiscardChanges()
{
    if (!dirty_) return true;
    const auto choice = ui::MessageBox::warning(
        this,
        tr("Unsaved changes"),
        tr("The project contains unsaved changes."),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);
    if (choice == QMessageBox::Cancel) return false;
    if (choice == QMessageBox::Discard) return discardRecoverySnapshots();
    saveProject();
    return !dirty_;
}

Scenario* MainWindow::activeScenario() noexcept
{
    return activeScenarioIndex_ < project_.scenarios.size()
        ? &project_.scenarios.at(activeScenarioIndex_)
        : nullptr;
}

const Scenario* MainWindow::activeScenario() const noexcept
{
    return activeScenarioIndex_ < project_.scenarios.size()
        ? &project_.scenarios.at(activeScenarioIndex_)
        : nullptr;
}

} // namespace wave
