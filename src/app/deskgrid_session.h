#pragma once

#include <QAbstractNativeEventFilter>
#include <QLocalSocket>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <memory>
#include <optional>

class QWindow;

namespace wave {
class MainWindow;
class WaveCanvas;

// The linked project and its editor remain owned by this Tickx process.
class DeskGridSession final : public QObject, public QAbstractNativeEventFilter {
public:
    DeskGridSession(MainWindow& window, const QString& endpoint);
    ~DeskGridSession() override;
    static bool reserveNode(const QString& nodeKey);
    static void reportOpenError(const QString& endpoint, const QString& message);

private:
    enum class Phase { Waiting, Suspended, Active, Released, Closed };
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void readCommands();
    void dispatch(const QJsonObject& command);
    void attach(const QJsonObject& command);
    void layout();
    void activate();
    void finishActivation(bool allowSmallViewport = false);
    void suspend();
    void release();
    void closeApplication();
    void fail(const QString& error);
    void send(QJsonObject message);
    void sendState(const QString& event);
    void restoreDialogs();
    void focusContent();

    MainWindow& window_;
    WaveCanvas* canvas_;
    QLocalSocket channel_;
    QTimer startup_;
    QTimer activationTimeout_;
    std::unique_ptr<QWindow> surface_;
    WId childId_{};
    void* dialogHook_{};
    Qt::WindowFlags originalFlags_;
    QSize originalMinimum_;
    QPointer<QWidget> focus_;
    QList<WId> hiddenWindows_;
    std::optional<std::pair<qint64, qint64>> suspendedRange_;
    Phase phase_{Phase::Waiting};
    bool closing_{false};
};
}
