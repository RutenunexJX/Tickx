#pragma once

#include "wave/widgets_export.h"

#include "wave/commands.h"
#include "wave/model.h"

#include <QFutureWatcher>
#include <QByteArray>
#include <QMainWindow>
#include <QJsonObject>
#include <QUuid>
#include <QPair>

#include <QStringList>
#include <QString>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>

class QAction;
class QCloseEvent;
class QComboBox;
class QEvent;
class QCheckBox;
class QFileSystemWatcher;
class QFrame;
class QPoint;
class QLabel;
class QLineEdit;
class QMenu;
class QProgressBar;
class QPushButton;
class QSplitter;
class QTableWidget;
class QTabWidget;
class QToolButton;
class QTimer;
class QWidget;
class QTreeWidget;

namespace wave {

class WaveCanvas;

[[nodiscard]] WAVEWIDGETS_API QString preferredProjectLoadPath(
    const QString& requestedPath);
[[nodiscard]] WAVEWIDGETS_API QString preferredProjectLoadPath(
    const QString& requestedPath, const QString& recoveryScope);
[[nodiscard]] WAVEWIDGETS_API bool isDeskGridNodeKey(const QString& key);
[[nodiscard]] WAVEWIDGETS_API QString untitledRecoveryPath();

class WAVEWIDGETS_API MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(
        Project project,
        QString projectFile = {},
        QWidget* parent = nullptr,
        std::optional<std::size_t> initialScenarioIndex = std::nullopt,
        QString recoveryScope = {});
    ~MainWindow() override;

    [[nodiscard]] const Project& project() const noexcept;
    void revealLocation(const QString& laneId, Tick tick);
    void revealMarker(const QString& markerId);
    void openEditMenuPreview();
    bool openSuiteProject(const QString& path);
    [[nodiscard]] QString automationSessionId() const { return automationSessionId_; }
    [[nodiscard]] QJsonObject automationSessionState() const;
    [[nodiscard]] QJsonObject presentationState() const;
    QJsonObject executeSessionCommand(const QString& command, const QJsonObject& arguments);

signals:
    void closeAccepted();

protected:
    void resizeEvent(QResizeEvent* event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#endif
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void newProject();
    void openProject();
    void saveProject();
    void saveProjectAs();
    void undo();
    void redo();
    void markEdited();
    void updateSelection(const QString& laneId, qint64 tick);
    void updateCommandActions();
    void showHiddenLanes();
    void showHiddenLane(const QString& laneId);
    void addGroup();
    void removeSelectedLane();
    void moveSelectedLaneUp();
    void moveSelectedLaneDown();
    void editSelectedClock();
    void addEvent();
    void removeSelectedEvent();
    void eventCellChanged(int row, int column);
    void revealSelectedEvent();
    void selectEventRow(const QString& eventId);
    void selectRelationRow(const QString& relationId);
    void revealValidationIssue(int row, int column);
    void relationCellChanged(int row, int column);
    void removeSelectedRelation();
    void exportArtifacts();
    void exportPinloomEntry();
    void startAutosave();
    void finishAutosave();

private:
    const QString automationSessionId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    struct ProjectFileRevision {
        enum class State {
            Missing,
            Present,
            Unreadable,
        };

        State state{State::Missing};
        QByteArray sha256;
    };
    [[nodiscard]] ProjectFileRevision readRecoveryBaseRevision(Project& snapshot) const;
    void addRecoveryBaseRevision(Project& snapshot) const;

    struct ExternalProjectChangeSummary {
        int operationCount{0};
        int addedLaneCount{0};
        int changedLaneCount{0};
        int removedLaneCount{0};
        QStringList highlightedLaneIds;
    };

    struct PendingExternalProjectUpdate {
        ProjectFileRevision revision;
        std::optional<Project> project;
        QStringList warnings;
        QString error;
        ExternalProjectChangeSummary summary;
        bool migrated{false};
        std::uint64_t eventGeneration{0};
    };

    struct ScenarioHistoryTransition {
        std::uint64_t beforeStateId{0};
        std::string beforeActiveScenarioId;
        std::string afterActiveScenarioId;
    };

    [[nodiscard]] static ProjectFileRevision projectFileRevision(
        const QString& path,
        QByteArray* contents = nullptr);
    [[nodiscard]] static bool sameProjectFileRevision(
        const ProjectFileRevision& left,
        const ProjectFileRevision& right) noexcept;
    [[nodiscard]] static ExternalProjectChangeSummary
    summarizeExternalProjectChange(
        const Project& before,
        const Project& after);
    void initializeProjectFileMonitoring();
    void resetProjectFileMonitoring();
    void configureProjectFileWatcher();
    void scheduleExternalProjectInspection(const QString& changedPath = {});
    void inspectExternalProjectFile();
    [[nodiscard]] bool hasActiveInlineEditor() const;
    void tryApplyPendingExternalProjectUpdate();
    void applyPendingExternalProjectUpdate(bool userRequested);
    void showExternalProjectConflict();
    void clearExternalProjectConflict();
    void keepCurrentProjectVersion();
    void reloadExternalProjectVersion();
    void flashExternalUpdateLanes(const QStringList& laneIds);
    [[nodiscard]] QString externalProjectUpdateSummary(
        const ExternalProjectChangeSummary& summary) const;
    void createActions();
    void createToolBars();
    void populateScenarioSelector();
    void createScenario();
    void duplicateScenario();
    void renameScenario();
    void deleteScenario();
    void moveScenarioEarlier();
    void moveScenarioLater();
    void showScenarioSelectorContextMenu(const QPoint& position);
    bool executeScenarioLifecycleCommand(
        std::unique_ptr<EditCommand> command,
        const std::string& beforeActiveScenarioId,
        const std::string& afterActiveScenarioId,
        const QString& completionMessage,
        bool copyViewContext = false);
    bool restoreScenarioAfterLifecycle(
        const std::string& preferredScenarioId);
    void updateScenarioLifecycleActions();
    bool switchActiveScenario(std::size_t index, bool announce = true);
    void switchAdjacentScenario(bool forward);
    bool selectScenarioForHistoryState(std::uint64_t stateId);
    void updateScenarioNavigationActions();
    void rememberActiveScenario();
    void scheduleActiveScenarioLocationMemory();
    void rememberActiveScenarioLocation();
    [[nodiscard]] std::optional<QString> restoreActiveScenarioLocation();
    [[nodiscard]] std::optional<std::size_t>
    rememberedActiveScenarioIndex();
    [[nodiscard]] QString scenarioPreferenceKey() const;
    [[nodiscard]] QString scenarioLocationPreferenceKey() const;
    [[nodiscard]] QString activeScenarioLabel() const;
    void showSignalFind();
    void closeSignalFind(bool announce = true);
    void updateSignalFind();
    void stepSignalFind(int direction);
    [[nodiscard]] QStringList matchingVisibleSignals(const QString& query) const;
    void activateSignalFindMatch(const QStringList& matches, int index, bool wrapped);
    void showGoToTime();
    void closeGoToTime(bool announce = true);
    void submitGoToTime();
    void syncGoToTimeEditor(bool replaceInput);
    void createDocks();
    void populateSignalTree();
    void populateClockTree();
    void populateGroupTree();
    void populateLinkedResources();
    void populateBottomTables();
    void populateRelationTable();
    void populateValidationTable();
    [[nodiscard]] QString selectedLaneIdForEditing() const;
    [[nodiscard]] bool commitPendingEdits();
    void addQuickLane(LaneKind kind);
    void completeQuickLaneSetup(
        const QString& laneId,
        const QString& name,
        const QString& parameter,
        const QString& clockId);
    void cancelQuickLaneSetup(const QString& laneId);
    void completeLaneRename(const QString& laneId, const QString& name);
    void changeScenarioDuration(const QString& value);
    [[nodiscard]] Tick latestContentTick(const Scenario& scenario) const noexcept;
    void duplicateSelectedLane();
    void duplicateLaneById(const QString& laneId);
    void duplicateLanesById(const QStringList& laneIds);
    void renameLaneById(const QString& laneId);
    void removeLaneById(const QString& laneId);
    void removeLanesById(const QStringList& laneIds);
    void setLaneGroupById(const QString& laneId, const QString& groupId);
    void setLanesGroupById(const QStringList& laneIds, const QString& groupId);
    void createGroupWithLane(const QString& laneId);
    void createGroupWithLanes(const QStringList& laneIds);
    void showLaneContextMenu(const QString& laneId, const QPoint& globalPosition);
    void editClockForLane(const QString& laneId);
    void moveSelectedLaneBy(int offset);
    [[nodiscard]] std::optional<std::size_t>
    batchLaneStepInsertionSlot(
        const Scenario& scenario,
        const QStringList& laneIds,
        int offset) const;
    void updateLaneOrderActions();
    void updateWaveContext();
    void updateSegmentActions();
    void scheduleAutosave();
    [[nodiscard]] QString synchronizeDirtyState();
    void resetEditTracking(bool clean);
    void updateWindowTitle();
    void updateRecentProjectsMenu();
    void rememberProjectPath(const QString& path);
    void openRecentProject(const QString& path);
    void openProjectPath(const QString& path);
    [[nodiscard]] QString projectDialogDirectory() const;
    bool loadFromPath(const QString& path, bool preferRecovery = true, QString* automationError = nullptr, const QString& expectedSha256 = {});
    bool writeToPath(const QString& path, QString* automationError = nullptr);
    void isolateAbandonedRecoverySnapshotsAfterReload();
    bool discardRecoverySnapshots();
    bool confirmDiscardChanges();
    [[nodiscard]] Scenario* activeScenario() noexcept;
    [[nodiscard]] const Scenario* activeScenario() const noexcept;
    void editClockById(const std::string& clockId);
    Project project_;
    QString projectFile_;
    const QString recoveryScope_;
    std::size_t activeScenarioIndex_{0};
    bool dirty_{false};
    bool recoveryLoaded_{false};
    bool quickLaneDirtyBefore_{false};
    std::size_t pendingQuickCommandSize_{0};
    QString pendingQuickLaneId_;
    CommandStack commandStack_;
    std::optional<std::uint64_t> cleanCommandStateId_;
    std::uint64_t observedCommandStateId_{0};
    std::map<std::uint64_t, std::string> commandScenarioIds_;
    std::map<std::uint64_t, ScenarioHistoryTransition>
        scenarioHistoryTransitions_;
    std::uint64_t externalRevision_{0};
    std::uint64_t cleanExternalRevision_{0};
    WaveCanvas* canvas_{nullptr};
    QTreeWidget* signalTree_{nullptr};
    QTreeWidget* clockTree_{nullptr};
    QTreeWidget* groupTree_{nullptr};
    QTreeWidget* resourceTree_{nullptr};
    QTreeWidget* inspectorTree_{nullptr};
    QTableWidget* eventTable_{nullptr};
    QTableWidget* relationTable_{nullptr};
    QTableWidget* validationTable_{nullptr};
    QTabWidget* bottomTabs_{nullptr};
    QLabel* scenarioSelectorLabel_{nullptr};
    QComboBox* scenarioSelector_{nullptr};
    QAction* scenarioSelectorLabelAction_{nullptr};
    QAction* scenarioSelectorAction_{nullptr};
    QAction* scenarioSelectorSeparatorAction_{nullptr};
    QAction* undoAction_{nullptr};
    QAction* redoAction_{nullptr};
    QAction* previousScenarioAction_{nullptr};
    QAction* nextScenarioAction_{nullptr};
    QAction* createScenarioAction_{nullptr};
    QAction* duplicateScenarioAction_{nullptr};
    QAction* renameScenarioAction_{nullptr};
    QAction* deleteScenarioAction_{nullptr};
    QAction* moveScenarioEarlierAction_{nullptr};
    QAction* moveScenarioLaterAction_{nullptr};
    QAction* cutRangeAction_{nullptr};
    QAction* duplicateLaneAction_{nullptr};
    QAction* removeLaneAction_{nullptr};
    QAction* moveLaneUpAction_{nullptr};
    QAction* moveLaneDownAction_{nullptr};
    QAction* showHiddenLanesAction_{nullptr};
    QAction* showRelationsAction_{nullptr};
    QWidget* signalFindWidget_{nullptr};
    QLineEdit* signalFindEdit_{nullptr};
    int signalFindMatchIndex_{-1};
    QWidget* goToTimeWidget_{nullptr};
    QLabel* goToTimeLabel_{nullptr};
    QLineEdit* goToTimeEdit_{nullptr};
    QComboBox* goToTimeUnit_{nullptr};
    QTimer* windowFitTimer_{nullptr};
    [[nodiscard]] QString timeInputNumber(Tick tick) const;
    QLabel* goToTimeRangeLabel_{nullptr};
    QToolButton* goToTimeOtherEdgeButton_{nullptr};
    QToolButton* goToTimeGoButton_{nullptr};
    QToolButton* goToTimeCloseButton_{nullptr};
    QAction* goToTimeWidgetAction_{nullptr};
    bool goToTimeEditsRange_{false};
    bool goToTimeEditsRangeWidth_{false};
    bool preparingNavigation_{false};
    QAction* selectAction_{nullptr};
    QAction* drawAction_{nullptr};
    QAction* markerAction_{nullptr};
    QAction* asyncTimingAction_{nullptr};
    QAction* selectSegmentAtCursorAction_{nullptr};
    QAction* previousSegmentAction_{nullptr};
    QAction* nextSegmentAction_{nullptr};
    QAction* moveSegmentEarlierAction_{nullptr};
    QAction* moveSegmentLaterAction_{nullptr};
    QAction* expandSegmentStartAction_{nullptr};
    QAction* trimSegmentStartAction_{nullptr};
    QAction* expandSegmentEndAction_{nullptr};
    QAction* trimSegmentEndAction_{nullptr};
    QAction* rangeEditPaletteAction_{nullptr};
    QAction* relationAction_{nullptr};
    QAction* exportAction_{nullptr};
    QMenu* editMenu_{nullptr};
    QMenu* segmentMenu_{nullptr};
    QMenu* recentProjectsMenu_{nullptr};
    QAction* signalFindAction_{nullptr};
    QAction* goToTimeAction_{nullptr};
    QAction* pinloomAction_{nullptr};
    bool populatingTables_{false};
    QTimer* scenarioLocationMemoryTimer_{nullptr};
    QTimer* autosaveTimer_{nullptr};
    QFutureWatcher<QPair<quint64, QString>>* autosaveWatcher_{nullptr};
    quint64 autosaveGeneration_{0};
    QString autosaveInFlightPath_;
    std::set<QString> discardedAutosavePaths_;
    bool autosavePending_{false};
    QFileSystemWatcher* projectFileWatcher_{nullptr};
    QTimer* projectFileDebounceTimer_{nullptr};
    QTimer* pendingExternalRetryTimer_{nullptr};
    QFrame* externalProjectConflictBar_{nullptr};
    QLabel* externalProjectConflictLabel_{nullptr};
    QPushButton* externalProjectReloadButton_{nullptr};
    QPushButton* externalProjectKeepButton_{nullptr};
    QPushButton* externalProjectSaveAsButton_{nullptr};
    std::optional<PendingExternalProjectUpdate> pendingExternalProjectUpdate_;
    QByteArray ignoredExternalProjectSha_;
    std::uint64_t projectFileWatchGeneration_{0};
    std::uint64_t externalProjectEventGeneration_{0};
    std::uint64_t scheduledProjectFileWatchGeneration_{0};
    std::uint64_t externalLaneHighlightGeneration_{0};
    int transientProjectFileRetryCount_{0};
    QString pendingRevealLaneId_;
    std::optional<Tick> pendingRevealTick_;
    ProjectFileRevision loadedProjectRevision_;
};

} // namespace wave
