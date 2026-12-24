// QML wiring: load the real Main.qml offscreen and drive the canvas with mouse
// events, asserting the band model changed.
#include <QtTest>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include "verbmodel.h"
#include "theme.h"

static QQuickItem *findByName(QQuickItem *root, const QString &name)
{
    if (!root) return nullptr;
    if (root->objectName() == name) return root;
    for (QQuickItem *c : root->childItems()) {
        if (QQuickItem *f = findByName(c, name)) return f;
    }
    return nullptr;
}

class QmlWiringTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dragMovesDecayBand();
    void wheelChangesQ();
    void bandButtonsAndChainButton();
    void devicePickersFollowModel();
    void rackedLocksPickers();
};

void QmlWiringTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    // Keep the window tests off the user's live rack unless a test opts in.
    qputenv("HURUVERB_RACK_BIN", "/nonexistent/hururack");
    qputenv("HURUVERB_RACK_CTL", "/nonexistent/hururack-ctl");
}

static QString writeScript(const QString &dir, const QString &name, const QString &body)
{
    const QString path = dir + '/' + name;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    QTextStream(&f) << body;
    f.close();
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner |
                                  QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther);
    return path;
}

static bool loadWindow(VerbModel &eq, Theme &theme, QQmlApplicationEngine &engine, QQuickWindow *&window)
{
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("eq"), &eq);
    engine.load(QUrl::fromLocalFile(QStringLiteral(HURUVERB_SOURCE_DIR "/src/gui/Main.qml")));
    if (engine.rootObjects().isEmpty()) return false;
    window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!window) return false;
    window->resize(1220, 800);
    window->show();
    QTest::qWait(350);
    return true;
}

void QmlWiringTests::dragMovesDecayBand()
{
    QTemporaryDir tmp;
    qputenv("XDG_CONFIG_HOME", (tmp.path() + "/config").toUtf8());
    qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
    qputenv("XDG_STATE_HOME", (tmp.path() + "/state").toUtf8());
    qunsetenv("HURUVERB_SHARED");
    qputenv("HURUVERB_CTL", "/nonexistent/huruverb-ctl");

    VerbModel eq;
    eq.addBand("decay", 1000.0, 3.0);

    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");
    QQuickItem *canvas = findByName(window->contentItem(), QStringLiteral("verbCanvas"));
    QVERIFY2(canvas, "verbCanvas not found");
    QVERIFY(findByName(window->contentItem(), QStringLiteral("chainButton")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("bypassButton")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("inputPicker")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("outputPicker")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("devicesRefresh")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("decayAdd")));
    QVERIFY(findByName(window->contentItem(), QStringLiteral("bandRemove")));

    const QPointF origin = canvas->mapToScene(QPointF(0, 0));
    const double w = canvas->width(), h = canvas->height();
    auto pos = [&](double freq, double gain) {
        const double x = w * std::log(freq / 20.0) / std::log(20000.0 / 20.0);
        const double y = h * 0.40 - gain * (h * 0.28 / 18.0);
        return QPoint(int(origin.x() + x), int(origin.y() + y));
    };
    const QPoint p0 = pos(1000.0, 3.0), p1 = pos(2500.0, 9.0);
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, p0);
    QTest::qWait(40);
    QTest::mouseMove(window, p1);
    QTest::qWait(40);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, p1);
    QTest::qWait(100);

    QCOMPARE(eq.decayBands().size(), 1);
    const QVariantMap b = eq.decayBands()[0].toMap();
    QVERIFY2(qAbs(b.value("freq").toDouble() - 2500.0) < 200.0,
             qPrintable(QString("freq %1").arg(b.value("freq").toDouble())));
    QVERIFY2(qAbs(b.value("gain").toDouble() - 9.0) < 1.0,
             qPrintable(QString("gain %1").arg(b.value("gain").toDouble())));
    QVERIFY(eq.canUndo());
}

void QmlWiringTests::wheelChangesQ()
{
    QTemporaryDir tmp;
    qputenv("XDG_CONFIG_HOME", (tmp.path() + "/config").toUtf8());
    qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
    qputenv("XDG_STATE_HOME", (tmp.path() + "/state").toUtf8());
    qunsetenv("HURUVERB_SHARED");
    qputenv("HURUVERB_CTL", "/nonexistent/huruverb-ctl");

    VerbModel eq;
    eq.addBand("decay", 1000.0, 3.0);

    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");
    QQuickItem *canvas = findByName(window->contentItem(), QStringLiteral("verbCanvas"));
    QVERIFY(canvas);
    const QPointF origin = canvas->mapToScene(QPointF(0, 0));
    const double w = canvas->width(), h = canvas->height();
    const QPoint hp(int(origin.x() + w * std::log(1000.0 / 20.0) / std::log(20000.0 / 20.0)),
                    int(origin.y() + h * 0.40 - 3.0 * (h * 0.28 / 18.0)));
    QWheelEvent we(QPointF(hp), QPointF(window->mapToGlobal(hp)), QPoint(0, 0), QPoint(0, 120),
                   Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(window, &we);
    QTest::qWait(100);
    QVERIFY2(eq.decayBands()[0].toMap().value("q").toDouble() > 1.25,
             qPrintable(QString("q %1").arg(eq.decayBands()[0].toMap().value("q").toDouble())));
}

void QmlWiringTests::bandButtonsAndChainButton()
{
    QTemporaryDir tmp;
    qputenv("XDG_CONFIG_HOME", (tmp.path() + "/config").toUtf8());
    qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
    qputenv("XDG_STATE_HOME", (tmp.path() + "/state").toUtf8());
    qunsetenv("HURUVERB_SHARED");
    qputenv("HURUVERB_CTL", "/nonexistent/huruverb-ctl");

    VerbModel eq;
    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");

    QQuickItem *add = findByName(window->contentItem(), QStringLiteral("decayAdd"));
    QVERIFY(add);
    const QPointF c = add->mapToScene(QPointF(add->width() / 2, add->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(int(c.x()), int(c.y())));
    QTest::qWait(120);
    QCOMPARE(eq.decayBands().size(), 1);

    QQuickItem *rm = findByName(window->contentItem(), QStringLiteral("bandRemove"));
    QVERIFY(rm);
    const QPointF rc = rm->mapToScene(QPointF(rm->width() / 2, rm->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(int(rc.x()), int(rc.y())));
    QTest::qWait(120);
    QCOMPARE(eq.decayBands().size(), 0);
}

// The pickers must follow the model through the index, not through the label
// text: activate once (QML sets currentIndex as a JS assignment, which kills a
// plain `currentIndex:` binding) and then prove a later devicesChanged still
// re-syncs the widget.
void QmlWiringTests::devicePickersFollowModel()
{
    QTemporaryDir tmp;
    qputenv("XDG_CONFIG_HOME", (tmp.path() + "/config").toUtf8());
    qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
    qputenv("XDG_STATE_HOME", (tmp.path() + "/state").toUtf8());
    qunsetenv("HURUVERB_SHARED");
    qputenv("HURUVERB_CTL", "/nonexistent/huruverb-ctl");

    VerbModel eq;
    eq.demoSeed();  // seeds the pickers; no host session is queried
    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");

    QQuickItem *inPicker = findByName(window->contentItem(), QStringLiteral("inputPicker"));
    QQuickItem *outPicker = findByName(window->contentItem(), QStringLiteral("outputPicker"));
    QVERIFY2(inPicker && outPicker, "device pickers not found");
    QCOMPARE(inPicker->property("count").toInt(), eq.inputLabels().size());
    QCOMPARE(outPicker->property("count").toInt(), eq.outputLabels().size());
    QCOMPARE(inPicker->property("currentIndex").toInt(), eq.inputIndex());
    QCOMPARE(outPicker->property("currentIndex").toInt(), eq.outputIndex());
    QVERIFY2(outPicker->property("count").toInt() > 0, "demo output picker is empty");

    // The write goes through JS on purpose: that is what a ComboBox does on
    // activation, and a JS assignment is what kills a `currentIndex:` binding.
    // (A C++ setProperty would not reproduce it — the test would pass either
    // way, which is exactly the trap.)
    QQmlExpression assign(engine.rootContext(), inPicker, QStringLiteral("currentIndex = 2"));
    assign.evaluate();
    QCOMPARE(inPicker->property("currentIndex").toInt(), 2);
    eq.refreshDevices();  // demo mode: re-seeds the lists and emits devicesChanged
    QCOMPARE(inPicker->property("currentIndex").toInt(), eq.inputIndex());
}

// While huruverb_reverb is a hururack slot (stub `hururack` answering slot
// 0), the real pickers from Main.qml must be disabled and dimmed, the rack
// hint visible, and the refresh button disabled. A stub exiting 1 leaves
// them enabled, exactly as today.
void QmlWiringTests::rackedLocksPickers()
{
    QTemporaryDir tmp;
    qputenv("XDG_CONFIG_HOME", (tmp.path() + "/config").toUtf8());
    qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
    qputenv("XDG_STATE_HOME", (tmp.path() + "/state").toUtf8());
    qunsetenv("HURUVERB_SHARED");

    const QString bin = tmp.path() + "/bin";
    QVERIFY(QDir().mkpath(bin));
    const QString rackBin = writeScript(bin, "hururack",
        "#!/bin/sh\nif [ \"$1\" = --slot-of ]; then echo 0; exit 0; fi\nexit 1\n");
    const QString rackCtl = writeScript(bin, "hururack-ctl",
        "#!/bin/sh\ncase \"$1\" in\n"
        "  status) printf 'conf: /tmp/90-hururack-sink.conf\\ntarget: dryrun.sink\\ninput: system\\nbypassed: no\\n' ;;\n"
        "  sources|sinks) exit 0 ;;\n"
        "esac\n");
    const QString ctl = writeScript(bin, "huruverb-ctl",
        "#!/bin/sh\ncase \"$1\" in\n"
        "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\n' ;;\n"
        "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
        "  status) printf 'conf: (none)\\ntarget: dryrun.sink\\ninput: system\\nbypassed: no\\n' ;;\n"
        "esac\n");
    QVERIFY(!rackBin.isEmpty() && !rackCtl.isEmpty() && !ctl.isEmpty());
    qputenv("HURUVERB_RACK_BIN", rackBin.toUtf8());
    qputenv("HURUVERB_RACK_CTL", rackCtl.toUtf8());
    qputenv("HURUVERB_CTL", ctl.toUtf8());

    VerbModel eq;
    Theme theme(QStringLiteral("/nonexistent"));
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QVERIFY2(loadWindow(eq, theme, engine, window), "Main.qml failed to load");

    QQuickItem *inPicker = findByName(window->contentItem(), QStringLiteral("inputPicker"));
    QQuickItem *outPicker = findByName(window->contentItem(), QStringLiteral("outputPicker"));
    QQuickItem *refresh = findByName(window->contentItem(), QStringLiteral("devicesRefresh"));
    QQuickItem *hint = findByName(window->contentItem(), QStringLiteral("rackHint"));
    QVERIFY2(inPicker && outPicker && refresh && hint, "picker row not found");

    QTRY_VERIFY_WITH_TIMEOUT(eq.racked(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!inPicker->property("enabled").toBool(), 3000);
    QVERIFY(!outPicker->property("enabled").toBool());
    QVERIFY(!refresh->property("enabled").toBool());
    QVERIFY(qAbs(inPicker->property("opacity").toDouble() - 0.45) < 0.01);
    QVERIFY(hint->property("visible").toBool());
    QVERIFY2(hint->property("text").toString().contains(QStringLiteral("slot 1")),
             qPrintable(hint->property("text").toString()));
    QVERIFY2(hint->property("text").toString().contains(QStringLiteral("hururack")),
             qPrintable(hint->property("text").toString()));

    QVERIFY(!writeScript(bin, "hururack", "#!/bin/sh\nexit 1\n").isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!eq.racked(), 6000);
    QTRY_VERIFY_WITH_TIMEOUT(inPicker->property("enabled").toBool(), 3000);
    QVERIFY(outPicker->property("enabled").toBool());
    QVERIFY(refresh->property("enabled").toBool());
    QVERIFY(!hint->property("visible").toBool());
}

QTEST_MAIN(QmlWiringTests)
#include "qml_wiring_tests.moc"
