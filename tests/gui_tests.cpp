// Model tests for huruverb-gui: preset interaction, bands, undo/redo, shared
// mmap hand-off, presets on disk, and the chain toggle against a fake ctl.
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>

#include "verbmodel.h"
#include "huruverb_shared.h"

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

class GuiTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();

    void defaultsAndScalarEditing();
    void sharedMmapHandoff();
    void bandsAddEditRemoveAndCurves();
    void undoRedo();
    void loadPresetFromDisk();
    void chainToggleWithFakeCtl();
    void rackedLocksRouting();
    void demoSeedHasSpectrum();

private:
    static int kTopIdx() { return VerbModel::kCurveN - 1; }
    QTemporaryDir *m_tmp = nullptr;
    QString m_oldRuntime, m_oldConfig, m_oldState, m_oldCtl;
};

void GuiTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    // Keep every test out of the real rack unless a test opts in.
    qputenv("HURUVERB_RACK_BIN", "/nonexistent/hururack");
    qputenv("HURUVERB_RACK_CTL", "/nonexistent/hururack-ctl");
}

void GuiTests::init()
{
    m_tmp = new QTemporaryDir;
    QVERIFY(m_tmp->isValid());
    m_oldRuntime = QString::fromLocal8Bit(qgetenv("XDG_RUNTIME_DIR"));
    m_oldConfig = QString::fromLocal8Bit(qgetenv("XDG_CONFIG_HOME"));
    m_oldState = QString::fromLocal8Bit(qgetenv("XDG_STATE_HOME"));
    m_oldCtl = QString::fromLocal8Bit(qgetenv("HURUVERB_CTL"));
    qputenv("XDG_RUNTIME_DIR", m_tmp->path().toUtf8());
    qputenv("XDG_CONFIG_HOME", (m_tmp->path() + "/config").toUtf8());
    qputenv("XDG_STATE_HOME", (m_tmp->path() + "/state").toUtf8());
}

void GuiTests::cleanup()
{
    qunsetenv("HURUVERB_SHARED");
    if (m_oldRuntime.isEmpty()) qunsetenv("XDG_RUNTIME_DIR"); else qputenv("XDG_RUNTIME_DIR", m_oldRuntime.toUtf8());
    if (m_oldConfig.isEmpty()) qunsetenv("XDG_CONFIG_HOME"); else qputenv("XDG_CONFIG_HOME", m_oldConfig.toUtf8());
    if (m_oldState.isEmpty()) qunsetenv("XDG_STATE_HOME"); else qputenv("XDG_STATE_HOME", m_oldState.toUtf8());
    if (m_oldCtl.isEmpty()) qunsetenv("HURUVERB_CTL"); else qputenv("HURUVERB_CTL", m_oldCtl.toUtf8());
    delete m_tmp;
    m_tmp = nullptr;
}

void GuiTests::defaultsAndScalarEditing()
{
    VerbModel eq;
    QVERIFY(qAbs(eq.space() - 0.45) < 1e-5);
    QCOMPARE(eq.decayRate(), 1.0);
    QCOMPARE(eq.style(), int(HV_MODERN));
    QVERIFY(eq.presetName().isEmpty());

    eq.setParam("space", 0.8);
    QVERIFY(qAbs(eq.space() - 0.8) < 1e-5);
    QCOMPARE(eq.roomName(), QStringLiteral("Concert Hall"));
    eq.setParam("decayRate", 2.5);
    QVERIFY(qAbs(eq.decayRate() - 2.5) < 1e-5);
    eq.setParam("width", 9.0); // clamped
    QCOMPARE(eq.width(), 2.0);
    eq.setStyle(HV_PLATE);
    QCOMPARE(eq.style(), int(HV_PLATE));
    QCOMPARE(eq.styleName(), QStringLiteral("plate"));
    eq.setGateOn(true);
    QVERIFY(eq.gateOn());
    eq.setFreeze(true);
    QVERIFY(eq.freeze());
    QVERIFY(eq.canUndo());
}

void GuiTests::sharedMmapHandoff()
{
    VerbModel eq;
    QVERIFY(!eq.sharedPath().isEmpty());
    eq.setParam("mix", 0.42);
    eq.setParam("predelay", 33.0);
    eq.addBand("decay", 1200.0, 4.0);

    HvShared *sh = hv_shared_open(eq.sharedPath().toLocal8Bit().constData(), 0);
    QVERIFY2(sh, "shared file was not created by the model");
    HvPreset got;
    QVERIFY(hv_shared_read_params(sh, &got));
    QCOMPARE(got.mix, 0.42f);
    QCOMPARE(got.predelay_ms, 33.0f);
    QVERIFY(got.decay_eq[0].enabled);
    QCOMPARE(got.decay_eq[0].freq, 1200.0f);
    hv_shared_close(sh);
}

void GuiTests::bandsAddEditRemoveAndCurves()
{
    VerbModel eq;
    const QVariantList flatDecay = eq.decayCurve();
    const QVariantList flatPost = eq.postCurve();
    const int slot = eq.addBand("decay", 1000.0, 6.0);
    QCOMPARE(slot, 0);
    QCOMPARE(eq.decayBands().size(), 1);
    QCOMPARE(eq.decayBands()[0].toMap().value("freq").toDouble(), 1000.0);
    const QVariantList boosted = eq.decayCurve();
    // curve at ~1 kHz is +6 dB, at the top it is near flat
    int near1k = 72, nearTop = GuiTests::kTopIdx();
    QVERIFY(boosted[near1k].toDouble() > flatDecay[near1k].toDouble() + 2.0);
    QVERIFY(qAbs(boosted[nearTop].toDouble() - flatDecay[nearTop].toDouble()) < 2.0);

    eq.setBand("decay", 0, "freq", 2500.0);
    eq.setBand("decay", 0, "gain", 3.0);
    eq.setBand("decay", 0, "q", 2.5);
    eq.setBand("decay", 0, "shape", HV_DECAY_HIGH_SHELF);
    const QVariantMap b = eq.decayBands()[0].toMap();
    QVERIFY(qAbs(b.value("freq").toDouble() - 2500.0) < 1e-3);
    QCOMPARE(b.value("shape").toInt(), int(HV_DECAY_HIGH_SHELF));

    // fill all 6, seventh refused
    for (int i = 1; i < HV_MAX_BANDS; ++i) QVERIFY(eq.addBand("decay", 200.0 * (i + 1), -1.5) >= 0);
    QCOMPARE(eq.decayBands().size(), HV_MAX_BANDS);
    QCOMPARE(eq.addBand("decay", 500.0, 1.0), -1);
    QVERIFY(eq.status().contains("6 bands"));

    // remove slot 0: remaining bands compact to the front
    eq.removeBand("decay", 0);
    QCOMPARE(eq.decayBands().size(), int(HV_MAX_BANDS) - 1);
    QVERIFY(eq.decayBands()[0].toMap().value("freq").toDouble() < 1000.0);

    // post EQ
    QCOMPARE(eq.addBand("post", 8000.0, -6.0), 0);
    QCOMPARE(eq.postBands().size(), 1);
    eq.setBand("post", 0, "shape", HV_POST_HIGH_SHELF);
    const QVariantList pcur = eq.postCurve();
    QVERIFY2(qAbs(pcur[GuiTests::kTopIdx()].toDouble() - flatPost[GuiTests::kTopIdx()].toDouble()) > 2.0,
             qPrintable(QString("top %1 vs %2").arg(pcur[GuiTests::kTopIdx()].toDouble()).arg(flatPost[GuiTests::kTopIdx()].toDouble())));
    eq.setBand("post", 0, "shape", HV_POST_HIGH_CUT);
    eq.removeBand("post", 0);
    QCOMPARE(eq.postBands().size(), 0);
}

void GuiTests::undoRedo()
{
    VerbModel eq;
    eq.setParam("decayRate", 2.0);
    eq.setParam("mix", 0.5);
    QVERIFY(eq.canUndo());
    eq.undo();
    QVERIFY(qAbs(eq.decayRate() - 2.0) < 1e-5);
    QVERIFY(qAbs(eq.mix() - 0.25) < 1e-5);
    QVERIFY(eq.canRedo());
    eq.redo();
    QVERIFY(qAbs(eq.mix() - 0.5) < 1e-5);
    const int slot = eq.addBand("decay", 900.0, 2.0);
    QVERIFY(slot >= 0);
    eq.undo();
    QCOMPARE(eq.decayBands().size(), 0);
    eq.setParam("space", 0.1); // new edit drops redo
    QVERIFY(!eq.canRedo());
}

void GuiTests::loadPresetFromDisk()
{
    VerbModel eq;
    const QString path = QStringLiteral(HURUVERB_SOURCE_DIR "/presets/hall.verb");
    eq.loadPreset(path);
    QCOMPARE(eq.presetName(), QStringLiteral("hall"));
    QVERIFY(qAbs(eq.space() - 0.62) < 1e-5);
    QCOMPARE(eq.style(), int(HV_MODERN));
    QVERIFY(qAbs(eq.decayRate() - 1.2) < 1e-6);
    QCOMPARE(eq.decayBands().size(), 1);
    QCOMPARE(eq.postBands().size(), 1);
    eq.loadPreset(QStringLiteral(HURUVERB_SOURCE_DIR "/presets/plate.verb"));
    QCOMPARE(eq.style(), int(HV_PLATE));
    QCOMPARE(eq.presetName(), QStringLiteral("plate"));

    // editing clears the loaded preset name
    eq.setParam("character", 0.6);
    QVERIFY(eq.presetName().isEmpty());

    // last.verb remembers the state for the next window start
    eq.loadPreset(path);
    eq.setParam("mix", 0.11);
    VerbModel again;
    QVERIFY(qAbs(again.mix() - 0.11) < 1e-6);
    QVERIFY(qAbs(again.space() - 0.62) < 1e-5);
}

void GuiTests::chainToggleWithFakeCtl()
{
    const QString confDir = m_tmp->path() + "/config/pipewire/pipewire.conf.d";
    QDir().mkpath(confDir);
    const QString conf = confDir + "/90-huruverb-sink.conf";
    const QString log = m_tmp->path() + "/ctl.log";
    const QString ctl = writeScript(m_tmp->path(), "huruverb-ctl",
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> '%1'\n"
                       "case \"$1\" in\n"
                       "  status)\n"
                       "    echo 'plugin:   /tmp/huruverb.so'\n"
                       "    echo \"conf:     $(if [ -f '%2' ]; then echo '%2'; else echo '(none)'; fi)\"\n"
                       "    echo 'target:   dryrun.sink'\n"
                       "    inp=system; [ -f \"$(dirname '%2')/input.marker\" ] && inp=$(cat \"$(dirname '%2')/input.marker\"); echo \"input:    $inp\"\n"
                       "    byp=no; [ -f \"$(dirname '%2')/bypassed.marker\" ] && byp=yes; echo \"bypassed: $byp\"\n"
                       "    ;;\n"
                       "  on)  rm -f \"$(dirname '%2')/bypassed.marker\"; echo 'chain enabled' > '%2'; echo 'huruverb chain enabled (target: dryrun.sink)' ;;\n"
                       "  off) rm -f '%2' \"$(dirname '%2')/bypassed.marker\"; echo 'removed huruverb config' ;;\n"
                       "  bypass) touch \"$(dirname '%2')/bypassed.marker\"; echo 'bypassed: all streams go straight to hardware' ;;\n"
                       "  use) rm -f \"$(dirname '%2')/bypassed.marker\"; echo 'default sink -> huruverb' ;;\n"
                       "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\n' ;;\n"
                       "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
                       "  input) printf '%s' \"$2\" > \"$(dirname '%2')/input.marker\"; echo \"input -> $2 (chain restarting)\" ;;\n"
                       "  output) echo \"output -> $2 (chain restarting)\" ;;\n"
                       "esac\n").arg(log, conf));
    QVERIFY(!ctl.isEmpty());

    VerbModel eq(ctl);
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainOn(), 3000);
    eq.toggleChain();
    QVERIFY(eq.chainBusy());
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QVERIFY2(QFile::exists(conf), "fake ctl on did not write the config");
    QVERIFY2(eq.status().contains("enabled"), qPrintable(eq.status()));
    QTRY_VERIFY_WITH_TIMEOUT(eq.chainOn(), 5000);
    // true chain bypass toggle + device pickers (fake ctl handles both)
    eq.toggleChainBypass();
    QTRY_VERIFY_WITH_TIMEOUT(eq.chainBypassed() && !eq.chainBusy(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(eq.inputLabels().size() >= 2 && eq.outputLabels().size() >= 1, 5000);
    QCOMPARE(eq.inputLabels().value(0), QStringLiteral("System audio (huruverb.sink)"));
    QCOMPARE(eq.input(), QStringLiteral("System audio (huruverb.sink)"));
    QCOMPARE(eq.inputIndex(), 0);
    QCOMPARE(eq.inputRaw(), QStringLiteral("system"));
    eq.setInputIndex(1);
    QCOMPARE(eq.input(), QStringLiteral("Built-in Microphone"));
    QCOMPARE(eq.inputIndex(), 1); // the ComboBox binds on this, not on the label
    QCOMPARE(eq.inputRaw(), QStringLiteral("alsa_input.pci.hw-mic"));
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QVERIFY2(eq.status().contains(QStringLiteral("input -> alsa_input.pci.hw-mic")),
             qPrintable(eq.status()));
    eq.setOutputIndex(0); // already selected: no command, no restart
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    eq.setInputIndex(0);
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QCOMPARE(eq.input(), QStringLiteral("System audio (huruverb.sink)"));
    QCOMPARE(eq.inputIndex(), 0);
    eq.toggleChain();
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainBusy(), 5000);
    QVERIFY(!QFile::exists(conf));
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainOn(), 5000);
    QFile f(log);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString calls = QString::fromLatin1(f.readAll());
    QVERIFY(calls.contains("status"));
    QVERIFY(calls.contains("on"));
    QVERIFY(calls.contains("off"));
}

void GuiTests::demoSeedHasSpectrum()
{
    VerbModel eq;
    eq.demoSeed();
    QCOMPARE(eq.spectrum().size(), int(HV_BINS));
    QCOMPARE(eq.presetName(), QStringLiteral("hall"));
    QVERIFY(eq.decayBands().size() >= 2);
    QVERIFY(eq.pluginRunning());
}

// While huruverb_reverb is a hururack slot the rack owns routing: the
// model must report racked (slot 0 from the stub `hururack`), so Main.qml
// disables the pickers and the ctl refuses input/output/retarget
// (ctl-check covers the refusal). A stub exiting 1 (--slot-of rc 1, or the
// binary absent) must leave the model exactly as today.
void GuiTests::rackedLocksRouting()
{
    const QString dir = m_tmp->path() + "/rackbin";
    QVERIFY(QDir().mkpath(dir));
    const QString rackBin = writeScript(dir, "hururack",
        "#!/bin/sh\nif [ \"$1\" = --slot-of ]; then echo 0; exit 0; fi\nexit 1\n");
    const QString rackCtl = writeScript(dir, "hururack-ctl",
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "  status) printf 'conf:     /tmp/90-hururack-sink.conf\\ntarget:   dryrun.sink\\ninput:    system\\nbypassed: no\\n' ;;\n"
        "esac\n");
    QVERIFY(!rackBin.isEmpty() && !rackCtl.isEmpty());
    qputenv("HURUVERB_RACK_BIN", rackBin.toUtf8());
    qputenv("HURUVERB_RACK_CTL", rackCtl.toUtf8());

    VerbModel eq;
    QTRY_VERIFY_WITH_TIMEOUT(eq.racked(), 3000);
    QCOMPARE(eq.rackSlot(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(eq.chainOn(), 3000);

    // The stub now says "not a slot": the next poll must clear the lock.
    QVERIFY(!writeScript(dir, "hururack", "#!/bin/sh\nexit 1\n").isEmpty());
    const QString ctl = writeScript(dir, "huruverb-ctl",
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "  status) printf 'conf:     (none)\\ntarget:   dryrun.sink\\ninput:    system\\nbypassed: no\\n' ;;\n"
        "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\n' ;;\n"
        "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
        "esac\n");
    QVERIFY(!ctl.isEmpty());
    qputenv("HURUVERB_CTL", ctl.toUtf8());
    QTRY_VERIFY_WITH_TIMEOUT(!eq.racked(), 5000);
    QCOMPARE(eq.rackSlot(), -1);
    QTRY_VERIFY_WITH_TIMEOUT(!eq.chainOn(), 3000);
}

QTEST_MAIN(GuiTests)
#include "gui_tests.moc"
