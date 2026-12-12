#include "suite_integration.h"

#include "wave/model.h"
#include "wave/project_io.h"

#include <suiteapp/protocol.h>

#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <QtTest>

class WaveSuiteAppIntegrationTest final : public QObject {
    Q_OBJECT

private slots:
    void publishesNativeSurfaceContract()
    {
        const QJsonObject descriptor =
            wave::WaveSuiteIntegration::appDescriptor(
                QStringLiteral("1.2.3"), QStringLiteral("test.wave"));
        QString reason;
        QVERIFY2(SuiteApp::validateAppDescriptor(descriptor, &reason),
                 qPrintable(reason));
        QVERIFY(SuiteApp::descriptorOwnsAction(
            descriptor, QStringLiteral("wave.project.open")));
        QVERIFY(SuiteApp::descriptorOwnsSurface(
            descriptor, QStringLiteral("wave.waveform")));
        const QJsonObject surface = descriptor
            .value(QStringLiteral("surfaces")).toArray().first().toObject();
        QCOMPARE(surface.value(QStringLiteral("mode")).toString(),
                 QStringLiteral("native"));
        QCOMPARE(surface.value(QStringLiteral("native")).toObject()
                     .value(QStringLiteral("abi")).toInt(), 1);
    }

    void resolvesProjectThroughProjectIo_data()
    {
        QTest::addColumn<QString>("method");
        QTest::addColumn<qint64>("duration");
        for (const auto& method : {QStringLiteral("resource.resolve"), QStringLiteral("surface.describe")}) {
            for (qint64 duration : {200000LL, 9007199254740993LL, 9007199254740995LL, 9223372036854775807LL})
                QTest::newRow(qPrintable(method + QString::number(duration))) << method << duration;
        }
    }

    void resolvesProjectThroughProjectIo()
    {
        QFETCH(QString, method);
        QFETCH(qint64, duration);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        wave::Project project = wave::makeDemonstrationProject();
        project.scenarios.front().duration = duration;
        const QString path = directory.filePath(QStringLiteral("demo.wave.json"));
        QString error;
        QVERIFY2(wave::saveProjectFileAtomic(project, path, &error),
                 qPrintable(error));

        QUrl uri;
        uri.setScheme(QStringLiteral("wave"));
        uri.setHost(QStringLiteral("project"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("file"), path);
        uri.setQuery(query);

        wave::WaveSuiteIntegration integration(nullptr);
        const QJsonObject response = integration.processRequestForTesting(
            SuiteApp::makeRequest(
                method, {{QStringLiteral("uri"), uri.toString()},
                         {QStringLiteral("surfaceId"), QStringLiteral("wave.waveform")}}));
        QVERIFY(response.value(QStringLiteral("ok")).toBool());
        const auto wire = QJsonDocument(response).toJson(QJsonDocument::Compact);
        auto model = QJsonDocument::fromJson(wire).object().value("result").toObject();
        if (method == "surface.describe") model = model.value("model").toObject();
        QCOMPARE(model.value("kind").toString(), QStringLiteral("wave-project"));
        const auto value = model.value("scenarios").toArray().first().toObject().value("duration");
        QVERIFY(value.isDouble());
        QCOMPARE(value.toInteger(), duration);
    }
};

QTEST_APPLESS_MAIN(WaveSuiteAppIntegrationTest)

#include "suiteapp_integration_test.moc"
