#include "deskgrid_session.h"
#include "main_window.h"
#include "ui_controls.h"
#include "wave_canvas.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QJsonDocument>
#include <QLayout>
#include <QLoggingCategory>
#include <QWindow>
#include <qt_windows.h>
#include <utility>

namespace wave {
namespace {
Q_LOGGING_CATEGORY(sessionDiagnostics, "deskgrid.tickx.session", QtWarningMsg)
constexpr auto contract = "deskgrid.tickx/v2";
constexpr qsizetype maxCommandBytes = 8192;
// Out-of-context WinEvents arrive on the thread that installed the hook.
thread_local HWND hostedDialogOwner = nullptr;

QJsonObject hello()
{
    return {{"event", "hello"}, {"contract", contract},
        {"pid", QString::number(QCoreApplication::applicationPid())}};
}

QByteArray frame(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

HWND native(WId id) { return reinterpret_cast<HWND>(id); }
WId windowId(HWND handle) { return reinterpret_cast<WId>(handle); }

DWORD windowProcess(HWND handle)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(handle, &pid);
    return pid;
}

QString handleText(HWND hwnd) { return QString::number(windowId(hwnd)); }

QJsonObject inputQueue(DWORD thread)
{
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    const bool ok = GetGUIThreadInfo(thread, &info);
    return {{"thread", QString::number(thread)}, {"available", ok}, {"active", handleText(info.hwndActive)},
        {"focus", handleText(info.hwndFocus)}, {"capture", handleText(info.hwndCapture)}};
}

QJsonObject focusRecord(const QString& stage, HWND target)
{
    const auto* focused = QApplication::focusWidget();
    return {{"event", "focusTrace"}, {"stage", stage}, {"target", handleText(target)},
        {"targetEnabled", bool(IsWindowEnabled(target))}, {"targetVisible", bool(IsWindowVisible(target))},
        {"localFocus", handleText(GetFocus())}, {"foreground", handleText(GetForegroundWindow())},
        {"foregroundQueue", inputQueue(0)}, {"guestQueue", inputQueue(GetCurrentThreadId())},
        {"hostQueue", inputQueue(GetWindowThreadProcessId(hostedDialogOwner, nullptr))},
        {"qtFocus", focused ? focused->objectName() : QString{}},
        {"modal", QApplication::activeModalWidget() != nullptr}, {"popup", QApplication::activePopupWidget() != nullptr}};
}

std::optional<QJsonObject> focusGuest(HWND target, const char* source)
{
    const HWND before = GetFocus();
    const bool trace = sessionDiagnostics().isDebugEnabled();
    HWND previous = nullptr;
    DWORD error = ERROR_SUCCESS;
    if (before != target) {
        if (trace) SetLastError(ERROR_SUCCESS);
        previous = SetFocus(target);
        if (trace) error = GetLastError();
    }
    if (!trace) return std::nullopt;
    auto record = focusRecord(QString::fromLatin1(source), target);
    record.insert("before", handleText(before));
    record.insert("called", before != target);
    record.insert("returned", handleText(previous));
    record.insert("lastError", QString::number(error));
    return record;
}

BOOL CALLBACK collectVisibleWindow(HWND handle, LPARAM result)
{
    if (windowProcess(handle) == GetCurrentProcessId() && IsWindowVisible(handle))
        reinterpret_cast<QList<WId>*>(result)->append(windowId(handle));
    return TRUE;
}

void ownHostedDialog(HWND handle)
{
    if (!hostedDialogOwner || !IsWindow(hostedDialogOwner) || !handle
        || windowProcess(handle) != GetCurrentProcessId() || GetWindow(handle, GW_OWNER)
        || (GetWindowLongPtrW(handle, GWL_STYLE) & WS_CHILD)
        || (GetWindowLongPtrW(handle, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))) return;
    SetWindowLongPtrW(handle, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(hostedDialogOwner));
}

void CALLBACK dialogShown(HWINEVENTHOOK, DWORD, HWND handle, LONG object, LONG child, DWORD, DWORD)
{
    if (object == OBJID_WINDOW && child == CHILDID_SELF && IsWindowVisible(handle)) ownHostedDialog(handle);
}

BOOL CALLBACK detachHostedDialog(HWND handle, LPARAM result)
{
    if (windowProcess(handle) == GetCurrentProcessId() && GetWindow(handle, GW_OWNER) == hostedDialogOwner
        && SetWindowLongPtrW(handle, GWLP_HWNDPARENT, 0))
        reinterpret_cast<QList<WId>*>(result)->append(windowId(handle));
    return TRUE;
}

bool independentWindow(HWND hwnd, HWND previousSurface)
{
    return hwnd && windowProcess(hwnd) == GetCurrentProcessId() && GetAncestor(hwnd, GA_ROOT) == hwnd
        && !GetParent(hwnd) && !(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD)
        && (!previousSurface || !IsChild(previousSurface, hwnd));
}
}

DeskGridSession::DeskGridSession(MainWindow& window, const QString& endpoint)
    : window_(window), canvas_(window.findChild<WaveCanvas*>("StimulusCanvas")),
      originalFlags_(window.windowFlags()), originalMinimum_(window.minimumSize())
{
    QApplication::setQuitOnLastWindowClosed(false);
    channel_.setReadBufferSize(maxCommandBytes * 2);
    connect(&channel_, &QLocalSocket::connected, this, [this] { send(hello()); });
    connect(&channel_, &QLocalSocket::readyRead, this, &DeskGridSession::readCommands);
    connect(&channel_, &QLocalSocket::disconnected, this, [this] {
        if (phase_ == Phase::Waiting) fail(tr("The fishbone closed before Tickx attached."));
        else if (phase_ != Phase::Closed && phase_ != Phase::Released) release();
    });
    connect(&channel_, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError error) {
        if (phase_ == Phase::Waiting && error != QLocalSocket::PeerClosedError) fail(channel_.errorString());
    });
    connect(&window_, &MainWindow::closeAccepted, this, [this] {
        phase_ = Phase::Closed;
        send({{"event", "closed"}});
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    });
    startup_.setSingleShot(true);
    connect(&startup_, &QTimer::timeout, this, [this] { fail(tr("DeskGrid did not attach the waveform window.")); });
    startup_.start(15000);
    activationTimeout_.setSingleShot(true);
    connect(&activationTimeout_, &QTimer::timeout, this, [this] { finishActivation(true); });
    channel_.connectToServer(endpoint);
}

DeskGridSession::~DeskGridSession()
{
    qApp->removeNativeEventFilter(this);
    if (dialogHook_) UnhookWinEvent(static_cast<HWINEVENTHOOK>(dialogHook_));
    hostedDialogOwner = nullptr;
    channel_.disconnect(this);
    if (surface_ && window_.windowHandle() && window_.windowHandle()->parent() == surface_.get())
        window_.windowHandle()->setParent(nullptr);
}

void DeskGridSession::reportOpenError(const QString& endpoint, const QString& message)
{
    QLocalSocket socket;
    socket.connectToServer(endpoint);
    if (!socket.waitForConnected(1500)) return;
    socket.write(frame(hello()) + frame({{"event", "error"}, {"message", message}}));
    socket.flush();
    if (socket.bytesToWrite()) socket.waitForBytesWritten(1000);
}

bool DeskGridSession::reserveNode(const QString& nodeKey)
{
    const auto name = (QStringLiteral("Local\\Tickx-DeskGrid-v2-") + nodeKey).toStdWString();
    const HANDLE handle = CreateMutexW(nullptr, FALSE, name.c_str());
    if (!handle) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(handle);
        return false;
    }
    // Detached windows retain their draft ownership until the real Tickx process exits.
    QObject::connect(qApp, &QObject::destroyed, [handle] { CloseHandle(handle); });
    return true;
}

void DeskGridSession::send(QJsonObject message)
{
    if (channel_.state() != QLocalSocket::ConnectedState) return;
    channel_.write(frame(message));
    channel_.flush();
}

void DeskGridSession::fail(const QString& error)
{
    send({{"event", "error"}, {"message", error}});
    if (phase_ != Phase::Waiting) return;
    phase_ = Phase::Closed;
    startup_.stop();
    qWarning().noquote() << error;
    QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(2); });
}

void DeskGridSession::readCommands()
{
    while (channel_.canReadLine()) {
        const auto line = channel_.readLine(maxCommandBytes + 1);
        const auto document = QJsonDocument::fromJson(line);
        if (!line.endsWith('\n') || !document.isObject()) {
            fail(tr("Invalid fishbone session message."));
            channel_.disconnectFromServer();
            return;
        }
        // Close can open a modal save dialog. Its nested event loop must still receive host commands.
        QTimer::singleShot(0, this, [this, command = document.object()] { dispatch(command); });
    }
    if (channel_.bytesAvailable() > maxCommandBytes) {
        fail(tr("The fishbone session message is too large."));
        channel_.disconnectFromServer();
    }
}

void DeskGridSession::dispatch(const QJsonObject& command)
{
    if (phase_ == Phase::Closed || phase_ == Phase::Released) return;
    const auto op = command.value("op").toString();
    if (phase_ == Phase::Waiting) {
        if (op == "attach") attach(command);
        else if (op == "release") release();
        else fail(tr("Tickx needs a fishbone window before this action."));
        return;
    }
    if (op == "activate") activate();
    else if (op == "suspend") suspend();
    else if (op == "layout") { if (phase_ == Phase::Active) layout(); }
    else if (op == "state") sendState("state");
    else if (op == "close") closeApplication();
    else if (op == "release") release();
    else fail(tr("Unknown fishbone session action."));
}

void DeskGridSession::attach(const QJsonObject& command)
{
    const auto parent = native(command.value("parent").toString().toULongLong());
    const auto pid = command.value("parentPid").toString().toULong();
    const auto root = GetAncestor(parent, GA_ROOT);
    ULONG serverPid = 0;
    if (!parent || !pid || pid == GetCurrentProcessId() || !IsWindow(parent)
        || windowProcess(parent) != pid || windowProcess(root) != pid
        || !GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(channel_.socketDescriptor()), &serverPid)
        || serverPid != pid || QGuiApplication::platformName() != "windows") {
        fail(tr("The fishbone surface is not owned by this DeskGrid session."));
        return;
    }
    surface_.reset(QWindow::fromWinId(windowId(parent)));
    if (!surface_) {
        fail(tr("This Windows display cannot host the Tickx window."));
        return;
    }
    window_.setWindowFlag(Qt::FramelessWindowHint);
    window_.setMinimumSize(0, 0);
    childId_ = window_.winId();
    window_.windowHandle()->setParent(surface_.get());
    if (GetParent(native(childId_)) != parent || !(GetWindowLongPtrW(native(childId_), GWL_STYLE) & WS_CHILD)) {
        fail(tr("Windows could not place Tickx inside the fishbone."));
        return;
    }
    startup_.stop();
    phase_ = Phase::Suspended;
    hostedDialogOwner = root;
    // Shell file pickers may use a separate GUI thread and bypass Qt window events.
    dialogHook_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, dialogShown,
        GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
    qApp->installNativeEventFilter(this);
    if (canvas_) canvas_->viewport()->installEventFilter(this);
    if (IsWindowVisible(parent)) layout();
    send({{"event", "ready"}, {"hwnd", QString::number(childId_)}});
}

void DeskGridSession::layout()
{
    RECT rect{};
    if (!surface_ || !GetClientRect(native(surface_->winId()), &rect) || rect.right <= 0 || rect.bottom <= 0)
        return;
    const auto dpr = window_.devicePixelRatioF();
    window_.resize(qRound(rect.right / dpr), qRound(rect.bottom / dpr));
    SetWindowPos(native(childId_), nullptr, 0, 0, rect.right, rect.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
    if (window_.layout()) window_.layout()->activate();
}

bool DeskGridSession::nativeEventFilter(const QByteArray& eventType, void* message, qintptr*)
{
    if (phase_ != Phase::Active) return false;
    const auto* msg = static_cast<const MSG*>(message);
    if (sessionDiagnostics().isDebugEnabled() && (msg->message == WM_MOUSEACTIVATE
        || msg->message == WM_LBUTTONDOWN || msg->message == WM_POINTERDOWN
        || msg->message == WM_SETFOCUS || msg->message == WM_KILLFOCUS)) {
        auto record = focusRecord("native", msg->hwnd);
        record.insert("message", int(msg->message));
        record.insert("wParam", QString::number(qulonglong(msg->wParam)));
        record.insert("dispatch", QString::fromLatin1(eventType));
        send(std::move(record));
    }
    switch (msg->message) {
    case WM_SHOWWINDOW:
        if (msg->wParam) ownHostedDialog(msg->hwnd);
        break;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN:
    case WM_POINTERDOWN:
        // Give the native guest input before Qt assigns the pressed editor its widget focus.
        if ((msg->hwnd == native(childId_) || IsChild(native(childId_), msg->hwnd))
            && !QApplication::activeModalWidget() && !QApplication::activePopupWidget()) {
            if (auto trace = focusGuest(msg->hwnd, "mousePress.SetFocus")) send(std::move(*trace));
        }
        break;
    }
    return false;
}

bool DeskGridSession::eventFilter(QObject* watched, QEvent* event)
{
    if (phase_ == Phase::Active && event->type() == QEvent::Resize
        && canvas_ && watched == canvas_->viewport() && (activationTimeout_.isActive() || suspendedRange_))
        QTimer::singleShot(0, this, [this] { finishActivation(); });
    return QObject::eventFilter(watched, event);
}

void DeskGridSession::restoreDialogs()
{
    for (auto it = hiddenWindows_.crbegin(); it != hiddenWindows_.crend(); ++it) {
        if (windowProcess(native(*it)) == GetCurrentProcessId()) {
            ownHostedDialog(native(*it));
            ShowWindow(native(*it), SW_SHOWNA);
        }
    }
    hiddenWindows_.clear();
}

void DeskGridSession::focusContent()
{
    if (auto* modal = QApplication::activeModalWidget()) {
        modal->raise();
        modal->activateWindow();
        return;
    }
    if (QApplication::activePopupWidget()) return;
    auto* target = window_.focusWidget();
    if (!target || !target->isVisible()) target = focus_ && focus_->isVisible() ? focus_.data() : canvas_;
    if (target) {
        const auto handle = native(target->effectiveWinId());
        if (auto trace = focusGuest(handle, "focusContent.SetFocus")) send(std::move(*trace));
        target->setFocus(Qt::OtherFocusReason);
        if (sessionDiagnostics().isDebugEnabled()) send(focusRecord("focusContent.qtFocus", handle));
    }
}

void DeskGridSession::activate()
{
    const bool resume = phase_ == Phase::Suspended;
    phase_ = Phase::Active;
    activationTimeout_.start(400);
    if (!window_.isVisible()) layout();
    window_.show();
    ShowWindow(native(childId_), SW_SHOWNA);
    layout();
    if (resume) restoreDialogs();
    focusContent();
    QTimer::singleShot(0, this, [this] { finishActivation(); });
}

void DeskGridSession::finishActivation(bool allowSmallViewport)
{
    if (phase_ != Phase::Active) return;
    const bool drawable = !canvas_ || (canvas_->viewport()->width() > canvas_->signalHeaderWidth()
                                       && canvas_->viewport()->height() > 0);
    if (drawable && canvas_ && suspendedRange_) {
        if (canvas_->visibleTimeRange() != *suspendedRange_)
            canvas_->setVisibleTimeRange(suspendedRange_->first, suspendedRange_->second);
        suspendedRange_.reset();
    }
    if (!allowSmallViewport && (!drawable || !activationTimeout_.isActive())) return;
    activationTimeout_.stop();
    sendState("activated");
}

void DeskGridSession::suspend()
{
    if (phase_ == Phase::Active) {
        phase_ = Phase::Suspended;
        activationTimeout_.stop();
        if (canvas_ && !suspendedRange_) {
            const auto range = canvas_->visibleTimeRange();
            if (range.second > range.first) suspendedRange_ = range;
        }
        focus_ = window_.focusWidget();
        if (auto* popup = QApplication::activePopupWidget()) popup->close();
        // Native visibility preserves a pending QDialog::exec() and its input until reactivation.
        EnumWindows(collectVisibleWindow, reinterpret_cast<LPARAM>(&hiddenWindows_));
        for (const auto id : std::as_const(hiddenWindows_)) ShowWindow(native(id), SW_HIDE);
        ShowWindow(native(childId_), SW_HIDE);
    }
    sendState("suspended");
}

void DeskGridSession::sendState(const QString& event)
{
    auto state = window_.presentationState();
    state.insert("event", event);
    const auto* modal = QApplication::activeModalWidget();
    const auto* focused = QApplication::focusWidget();
    state.insert("modal", modal ? modal->windowTitle() : QString{});
    state.insert("focus", focused ? focused->objectName() : QString{});
    if (canvas_) {
        const auto* viewport = canvas_->viewport();
        const QPoint offset = viewport->mapTo(&window_, QPoint{});
        const auto dpr = window_.devicePixelRatioF();
        POINT origin{qRound(dpr * offset.x()), qRound(dpr * offset.y())};
        ClientToScreen(native(childId_), &origin);
        state.insert("canvas", QJsonObject{{"x", int(origin.x)}, {"y", int(origin.y)},
            {"width", qRound(dpr * viewport->width())}, {"height", qRound(dpr * viewport->height())},
            {"header", qRound(dpr * canvas_->signalHeaderWidth())}});
    }
    send(state);
}

void DeskGridSession::closeApplication()
{
    if (closing_) return;
    if (QApplication::activeModalWidget()) {
        send({{"event", "closeCanceled"}, {"message", tr("Finish the open Tickx dialog first.")}});
        return;
    }
    if (phase_ == Phase::Suspended) activate();
    closing_ = true;
    if (!window_.close()) send({{"event", "closeCanceled"}});
    closing_ = false;
}

void DeskGridSession::release()
{
    const bool wasAttached = phase_ != Phase::Waiting;
    const auto state = window_.presentationState();
    QPointer<QDialog> modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    const bool needsWindow = modal || state.value("dirty").toBool() || state.value("activeEditor").toBool() || closing_;
    const HWND previousSurface = surface_ ? native(surface_->winId()) : nullptr;
    phase_ = Phase::Released;
    startup_.stop();
    activationTimeout_.stop();
    if (dialogHook_) UnhookWinEvent(static_cast<HWINEVENTHOOK>(std::exchange(dialogHook_, nullptr)));
    QList<WId> independentDialogs;
    if (hostedDialogOwner) EnumWindows(detachHostedDialog, reinterpret_cast<LPARAM>(&independentDialogs));
    hostedDialogOwner = nullptr;
    qApp->setProperty("waveworkbench.hostedWindow", false);
    if (wasAttached) {
        if (auto* handle = window_.windowHandle()) {
            // An abruptly destroyed host can leave Qt's platform window referring to an expired HWND.
            if (windowProcess(native(childId_)) != GetCurrentProcessId()) handle->destroy();
            window_.hide();
            handle->setParent(nullptr);
        }
        surface_.reset();
        window_.setWindowFlags(originalFlags_);
        window_.setMinimumSize(originalMinimum_);
    }
    if (needsWindow) ui::installTitleMenus(&window_);
    HWND independent = nullptr;
    if (wasAttached || needsWindow) {
        independent = native(window_.winId());
        if (!independentWindow(independent, previousSurface)) {
            // Recreate the platform surface, preserving the MainWindow and its live document.
            auto* handle = window_.windowHandle();
            handle->destroy();
            handle->setParent(nullptr);
            handle->create();
            independent = native(window_.winId());
        }
        if (!independentWindow(independent, previousSurface)) {
            send({{"event", "error"}, {"message", tr("Tickx could not restore its independent window.")}});
            return;
        }
    }
    if (needsWindow) {
        window_.showNormal();
        for (const auto id : std::as_const(independentDialogs)) {
            if (windowProcess(native(id)) == GetCurrentProcessId() && !GetWindow(native(id), GW_OWNER))
                SetWindowLongPtrW(native(id), GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(independent));
        }
        restoreDialogs();
    }
    // The host may destroy its native surface as soon as it receives this acknowledgement.
    send({{"event", "released"}, {"hwnd", handleText(independent)}, {"retainedForUser", needsWindow}});
    QApplication::setQuitOnLastWindowClosed(true);
    if (modal) {
        modal->raise();
        modal->activateWindow();
        if (!closing_) connect(modal.data(), &QDialog::finished, this, [this] {
            QTimer::singleShot(0, this, &DeskGridSession::closeApplication);
        }, Qt::SingleShotConnection);
        return;
    }
    QTimer::singleShot(0, this, &DeskGridSession::closeApplication);
}
} // namespace wave
