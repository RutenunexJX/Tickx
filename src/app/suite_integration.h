#pragma once

#include "wave/widgets_export.h"

#include <QJsonObject>
#include <QObject>
#include <QTimer>

#include <memory>

class QLockFile;

namespace SuiteApp {
class Provider;
struct RuntimeStartOptions;
}

namespace wave {

class MainWindow;

class WAVEWIDGETS_API WaveSuiteIntegration final : public QObject {
public:
    explicit WaveSuiteIntegration(MainWindow* window,
                                  QObject* parent = nullptr);
    ~WaveSuiteIntegration() override;

    bool start(QString* failureReason = nullptr);
    bool start(const SuiteApp::RuntimeStartOptions& runtimeOptions,
               QString* failureReason = nullptr);
    bool isRegistered() const;

    static QJsonObject appDescriptor(const QString& version,
                                     const QString& endpoint = {});
    QJsonObject processRequestForTesting(const QJsonObject& request);

private:
    bool tryStartCompatibilityProvider(QString* reason);
    QJsonObject processRequest(const QJsonObject& request);

    MainWindow* window_ = nullptr;
    QString runtimeEndpoint_;
    // Provider::stop unregisters by appId alone. Release the lock only afterwards.
    std::unique_ptr<QLockFile> compatibilityLock_;
    std::unique_ptr<SuiteApp::Provider> provider_;
    std::unique_ptr<SuiteApp::Provider> sessionProvider_;
    QTimer retry_;
};

} // namespace wave
