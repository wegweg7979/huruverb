#include "verbmodel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QSet>

#include <cmath>

namespace {
const char *kDecayShapes[] = { "bell", "low_shelf", "high_shelf", "notch" };
const char *kPostShapes[] = { "bell", "low_shelf", "high_shelf", "low_cut", "high_cut" };

QString resolveSharedPath()
{
    char buf[512];
    if (hv_shared_default_path(buf, sizeof(buf)) != 0) return {};
    return QString::fromLocal8Bit(buf);
}
} // namespace

VerbModel::VerbModel(const QString &ctlPath, QObject *parent)
    : QObject(parent)
{
    hv_preset_default(&m_p);
    const QByteArray envCtl = qgetenv("HURUVERB_CTL");
    if (!ctlPath.isEmpty()) m_ctlPath = ctlPath;
    else if (!envCtl.isEmpty()) m_ctlPath = QString::fromLocal8Bit(envCtl);
    else m_ctlPath = QStringLiteral("huruverb-ctl");
    // Rack tools (tests may override both, mirroring SPEECHFIT_RACK_*).
    {
        const QString rackBinDir = qEnvironmentVariable("HURUVERB_RACK_BIN");
        m_rackBinPath = rackBinDir.isEmpty() ? QStringLiteral("hururack") : rackBinDir;
        const QString rackCtlDir = qEnvironmentVariable("HURUVERB_RACK_CTL");
        m_rackCtlPath = rackCtlDir.isEmpty() ? QStringLiteral("hururack-ctl") : rackCtlDir;
    }

    const QByteArray stateEnv = qgetenv("XDG_STATE_HOME");
    m_stateDir = (stateEnv.isEmpty() ? QDir::homePath() + "/.local/state"
                                     : QString::fromLocal8Bit(stateEnv)) + "/huruverb";

    scanPresets();
    loadLast();

    m_sharedPath = resolveSharedPath();
    if (!m_sharedPath.isEmpty()) {
        m_shared = hv_shared_open(m_sharedPath.toLocal8Bit().constData(), 1);
        if (m_shared) {
            hv_shared_write_params(m_shared, &m_p);
            m_shared->fs = 48000;
        }
    }

    m_meterPoll.setInterval(33);
    connect(&m_meterPoll, &QTimer::timeout, this, &VerbModel::pollMeters);
    m_meterPoll.start();

    m_chainPoll.setInterval(3000);
    connect(&m_chainPoll, &QTimer::timeout, this, &VerbModel::refreshChain);
    m_chainPoll.start();
    QTimer::singleShot(0, this, &VerbModel::refreshChain);
    refreshDevices();
}

VerbModel::~VerbModel()
{
    if (m_devProc) { m_devProc->disconnect(this); m_devProc->kill(); m_devProc->waitForFinished(200); }
    if (m_ctlProc) { m_ctlProc->kill(); m_ctlProc->waitForFinished(200); }
    if (m_probeProc) { m_probeProc->disconnect(this); m_probeProc->kill(); m_probeProc->waitForFinished(200); }
    if (m_shared) hv_shared_close(m_shared);
}

QString VerbModel::styleName() const { return QString::fromLatin1(hv_style_name(m_p.style)); }

QString VerbModel::roomName() const
{
    const int idx = qBound(0, int(std::lround(double(m_p.space) * 11.0)), 11);
    return QString::fromLatin1(hv_room_name(idx));
}

QVariantList VerbModel::decayBands() const
{
    QVariantList out;
    for (int i = 0; i < HV_MAX_BANDS; ++i) {
        const HvDecayBand &b = m_p.decay_eq[i];
        if (!b.enabled) continue;
        out.append(QVariantMap{{QStringLiteral("index"), i},
                               {QStringLiteral("shape"), b.shape},
                               {QStringLiteral("shapeName"), QString::fromLatin1(kDecayShapes[b.shape])},
                               {QStringLiteral("freq"), double(b.freq)},
                               {QStringLiteral("gain"), double(b.gain_db)},
                               {QStringLiteral("q"), double(b.q)}});
    }
    return out;
}

QVariantList VerbModel::postBands() const
{
    QVariantList out;
    for (int i = 0; i < HV_MAX_BANDS; ++i) {
        const HvPostBand &b = m_p.post_eq[i];
        if (!b.enabled) continue;
        out.append(QVariantMap{{QStringLiteral("index"), i},
                               {QStringLiteral("shape"), b.shape},
                               {QStringLiteral("shapeName"), QString::fromLatin1(kPostShapes[b.shape])},
                               {QStringLiteral("freq"), double(b.freq)},
                               {QStringLiteral("gain"), double(b.gain_db)},
                               {QStringLiteral("q"), double(b.q)}});
    }
    return out;
}

double VerbModel::curveFreq(int i) const
{
    const double lo = 20.0, hi = 20000.0;
    if (i < 0) i = 0;
    if (i >= kCurveN) i = kCurveN - 1;
    return lo * std::pow(hi / lo, double(i) / double(kCurveN - 1));
}

QVariantList VerbModel::decayCurve() const
{
    QVariantList out;
    out.reserve(kCurveN);
    for (int i = 0; i < kCurveN; ++i)
        out.append(double(hv_decay_curve_db(&m_p, float(curveFreq(i)))));
    return out;
}

QVariantList VerbModel::postCurve() const
{
    QVariantList out;
    out.reserve(kCurveN);
    for (int i = 0; i < kCurveN; ++i)
        out.append(double(hv_post_curve_db(&m_p, float(curveFreq(i)))));
    return out;
}

QVariantList VerbModel::spectrum() const
{
    if (!m_demoSpectrum.isEmpty()) return m_demoSpectrum;
    QVariantList out;
    if (!m_shared) return out;
    out.reserve(HV_BINS);
    for (int b = 0; b < HV_BINS; ++b) out.append(double(m_shared->out_bins_db[b]));
    return out;
}

void VerbModel::setRawPreset(const HvPreset &p)
{
    m_p = p;
    hv_preset_clamp(&m_p);
    m_demoSpectrum.clear();
    commit();
}

void VerbModel::setStatus(const QString &s)
{
    if (m_status == s) return;
    m_status = s;
    emit statusChanged();
}

void VerbModel::pushUndo()
{
    m_undo.append(m_p);
    if (m_undo.size() > 128) m_undo.removeFirst();
    m_redo.clear();
    emit historyChanged();
}

void VerbModel::commit()
{
    hv_preset_clamp(&m_p);
    if (m_shared) hv_shared_write_params(m_shared, &m_p);
    saveLast();
    if (!m_presetName.isEmpty()) m_presetName.clear();
    emit changed();
    emit bandsChanged();
    emit presetChanged();
}

void VerbModel::setParam(const QString &key, double value)
{
    if (key == QLatin1String("space")) { pushUndo(); m_p.space = float(value); }
    else if (key == QLatin1String("decayRate") || key == QLatin1String("decay_rate")) { pushUndo(); m_p.decay_rate = float(value); }
    else if (key == QLatin1String("predelay")) { pushUndo(); m_p.predelay_ms = float(value); }
    else if (key == QLatin1String("character")) { pushUndo(); m_p.character = float(value); }
    else if (key == QLatin1String("thickness")) { pushUndo(); m_p.thickness = float(value); }
    else if (key == QLatin1String("distance")) { pushUndo(); m_p.distance = float(value); }
    else if (key == QLatin1String("brightness")) { pushUndo(); m_p.brightness = float(value); }
    else if (key == QLatin1String("width")) { pushUndo(); m_p.width = float(value); }
    else if (key == QLatin1String("ducking")) { pushUndo(); m_p.ducking_db = float(value); }
    else if (key == QLatin1String("gateHold")) { pushUndo(); m_p.gate_hold_ms = float(value); }
    else if (key == QLatin1String("mix")) { pushUndo(); m_p.mix = float(value); }
    else if (key == QLatin1String("input")) { pushUndo(); m_p.input_db = float(value); }
    else if (key == QLatin1String("output")) { pushUndo(); m_p.output_db = float(value); }
    else if (key == QLatin1String("style")) { pushUndo(); m_p.style = int(value); }
    else if (key == QLatin1String("gateOn")) { pushUndo(); m_p.gate_on = value > 0.5 ? 1 : 0; }
    else if (key == QLatin1String("freeze")) { pushUndo(); m_p.freeze = value > 0.5 ? 1 : 0; }
    else return;
    commit();
}

void VerbModel::setStyle(int value)
{
    pushUndo();
    m_p.style = qBound(0, value, int(HV_STYLE_COUNT) - 1);
    commit();
}

void VerbModel::setGateOn(bool on)
{
    pushUndo();
    m_p.gate_on = on ? 1 : 0;
    commit();
}

void VerbModel::setFreeze(bool on)
{
    pushUndo();
    m_p.freeze = on ? 1 : 0;
    commit();
}

int VerbModel::addBand(const QString &kind, double freq, double gain)
{
    const bool dec = kind != QLatin1String("post");
    HvDecayBand *db = nullptr;
    HvPostBand *pb = nullptr;
    HvPreset tmp = m_p;
    int slot = -1;
    for (int i = 0; i < HV_MAX_BANDS; ++i) {
        if (dec && !tmp.decay_eq[i].enabled) {
            db = &tmp.decay_eq[i];
            slot = i;
            db->enabled = 1;
            db->shape = HV_DECAY_BELL;
            db->freq = float(qBound(20.0, freq, 18000.0));
            db->gain_db = float(qBound(-18.0, gain, 18.0));
            db->q = 1.2f;
            break;
        }
        if (!dec && !tmp.post_eq[i].enabled) {
            pb = &tmp.post_eq[i];
            slot = i;
            pb->enabled = 1;
            pb->shape = HV_POST_BELL;
            pb->freq = float(qBound(20.0, freq, 18000.0));
            pb->gain_db = float(qBound(-24.0, gain, 24.0));
            pb->q = 1.2f;
            break;
        }
    }
    if (slot < 0) { setStatus(QStringLiteral("all 6 bands are in use")); return -1; }
    (void)db; (void)pb;
    pushUndo();
    m_p = tmp;
    commit();
    return slot;
}

void VerbModel::setBand(const QString &kind, int index, const QString &field, double value)
{
    if (index < 0 || index >= HV_MAX_BANDS) return;
    const bool dec = kind != QLatin1String("post");
    HvPreset tmp = m_p;
    if (dec) {
        HvDecayBand &b = tmp.decay_eq[index];
        if (!b.enabled) return;
        if (field == QLatin1String("freq")) b.freq = float(value);
        else if (field == QLatin1String("gain")) b.gain_db = float(value);
        else if (field == QLatin1String("q")) b.q = float(value);
        else if (field == QLatin1String("shape")) b.shape = int(value);
        else return;
    } else {
        HvPostBand &b = tmp.post_eq[index];
        if (!b.enabled) return;
        if (field == QLatin1String("freq")) b.freq = float(value);
        else if (field == QLatin1String("gain")) b.gain_db = float(value);
        else if (field == QLatin1String("q")) b.q = float(value);
        else if (field == QLatin1String("shape")) b.shape = int(value);
        else return;
    }
    pushUndo();
    m_p = tmp;
    commit();
}

void VerbModel::removeBand(const QString &kind, int index)
{
    if (index < 0 || index >= HV_MAX_BANDS) return;
    const bool dec = kind != QLatin1String("post");
    pushUndo();
    if (dec) {
        for (int i = index; i + 1 < HV_MAX_BANDS; ++i) m_p.decay_eq[i] = m_p.decay_eq[i + 1];
        m_p.decay_eq[HV_MAX_BANDS - 1].enabled = 0;
    } else {
        for (int i = index; i + 1 < HV_MAX_BANDS; ++i) m_p.post_eq[i] = m_p.post_eq[i + 1];
        m_p.post_eq[HV_MAX_BANDS - 1].enabled = 0;
    }
    commit();
}

void VerbModel::undo()
{
    if (m_undo.isEmpty()) return;
    m_redo.append(m_p);
    m_p = m_undo.takeLast();
    hv_preset_clamp(&m_p);
    if (m_shared) hv_shared_write_params(m_shared, &m_p);
    saveLast();
    m_presetName.clear();
    emit historyChanged();
    emit changed();
    emit bandsChanged();
    emit presetChanged();
}

void VerbModel::redo()
{
    if (m_redo.isEmpty()) return;
    m_undo.append(m_p);
    m_p = m_redo.takeLast();
    hv_preset_clamp(&m_p);
    if (m_shared) hv_shared_write_params(m_shared, &m_p);
    saveLast();
    m_presetName.clear();
    emit historyChanged();
    emit changed();
    emit bandsChanged();
    emit presetChanged();
}

void VerbModel::scanPresets()
{
    QSet<QString> names;
    const QString appDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                           + QStringLiteral("/huruverb/presets");
    const QStringList dirs = { QStringLiteral("presets"), appDir };
    for (const QString &d : dirs) {
        const QDir dir(d);
        for (const QString &f : dir.entryList({QStringLiteral("*.verb")}, QDir::Files)) {
            const QFileInfo fi(f);
            if (fi.completeBaseName() != QLatin1String("last"))
                names.insert(fi.completeBaseName());
        }
    }
    m_presets = names.values();
    m_presets.sort();
    emit presetsChanged();
}

void VerbModel::loadPreset(const QString &nameOrPath)
{
    QString path;
    if (nameOrPath.contains('/')) path = nameOrPath;
    else {
        const QString appDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                               + QStringLiteral("/huruverb/presets");
        for (const QString &d : { QStringLiteral("presets"), appDir }) {
            const QString cand = d + '/' + nameOrPath + QStringLiteral(".verb");
            if (QFile::exists(cand)) { path = cand; break; }
        }
    }
    if (path.isEmpty() || !QFile::exists(path)) {
        setStatus(QStringLiteral("preset '%1' not found").arg(nameOrPath));
        return;
    }
    HvPreset np;
    char err[256] = "";
    if (hv_preset_parse_file(path.toLocal8Bit().constData(), &np, err, sizeof(err)) != 0) {
        setStatus(QStringLiteral("preset: %1").arg(QString::fromLocal8Bit(err)));
        return;
    }
    pushUndo();
    m_p = np;
    m_demoSpectrum.clear();
    m_presetName = nameOrPath.contains('/') ? QFileInfo(nameOrPath).completeBaseName() : nameOrPath;
    if (m_shared) hv_shared_write_params(m_shared, &m_p);
    saveLast();
    setStatus(QStringLiteral("preset '%1'").arg(m_presetName));
    emit changed();
    emit bandsChanged();
    emit presetChanged();
}

void VerbModel::reset()
{
    pushUndo();
    hv_preset_default(&m_p);
    m_demoSpectrum.clear();
    m_presetName.clear();
    commit();
}

void VerbModel::saveLast() const
{
    QDir().mkpath(m_stateDir);
    hv_preset_save_file((m_stateDir + QStringLiteral("/last.verb")).toLocal8Bit().constData(), &m_p);
}

void VerbModel::loadLast()
{
    const QString path = m_stateDir + QStringLiteral("/last.verb");
    if (!QFile::exists(path)) return;
    HvPreset np;
    char err[256] = "";
    if (hv_preset_parse_file(path.toLocal8Bit().constData(), &np, err, sizeof(err)) == 0)
        m_p = np;
}

void VerbModel::pollMeters()
{
    if (!m_demoSpectrum.isEmpty()) return;
    if (!m_shared) return;
    const double li = m_shared->in_level_db;
    const double lo = m_shared->out_level_db;
    const bool run = m_shared->running != 0;
    bool changedMeter = (li != m_levelIn || lo != m_levelOut || run != m_running);
    m_levelIn = li;
    m_levelOut = lo;
    m_running = run;
    // spectrum moves whenever the plugin publishes new bins
    if (changedMeter) emit metersChanged();
    else emit metersChanged();
}

void VerbModel::demoSeed()
{
    HvPreset p;
    hv_preset_default(&p);
    p.space = 0.62f;
    p.decay_rate = 1.2f;
    p.predelay_ms = 24.0f;
    p.character = 0.35f;
    p.thickness = 0.55f;
    p.distance = 0.35f;
    p.brightness = 0.45f;
    p.width = 1.15f;
    p.mix = 0.3f;
    p.decay_eq[0].enabled = 1;
    p.decay_eq[0].shape = HV_DECAY_BELL;
    p.decay_eq[0].freq = 1500.0f;
    p.decay_eq[0].gain_db = 2.5f;
    p.decay_eq[0].q = 1.2f;
    p.decay_eq[1].enabled = 1;
    p.decay_eq[1].shape = HV_DECAY_HIGH_SHELF;
    p.decay_eq[1].freq = 5000.0f;
    p.decay_eq[1].gain_db = -2.0f;
    p.post_eq[0].enabled = 1;
    p.post_eq[0].shape = HV_POST_HIGH_SHELF;
    p.post_eq[0].freq = 7000.0f;
    p.post_eq[0].gain_db = -2.5f;
    p.post_eq[0].q = 0.707f;
    m_p = p;
    m_presetName = QStringLiteral("hall");
    m_demoSpectrum.clear();
    for (int b = 0; b < HV_BINS; ++b) {
        const double x = double(b) / double(HV_BINS - 1);
        m_demoSpectrum.append(-20.0 - 40.0 * x * x - 12.0 * std::sin(x * 23.0) + 8.0 * std::exp(-std::pow((x - 0.35) / 0.08, 2.0)));
    }
    m_levelIn = -14.2;
    m_levelOut = -16.8;
    m_running = true;
    m_demo = true;
    emit changed();
    emit bandsChanged();
    emit presetChanged();
    emit metersChanged();
    seedDemoDevices();
}

// ---- chain control (huruverb-ctl asynchronously, like the other windows) ----

void VerbModel::refreshChain()
{
    if (m_chainBusy || m_probeProc) return;
    // Rack membership first, so the pickers can lock while this reverb is a
    // hururack slot. rc 0 with a slot number = racked; anything else (label
    // absent, hururack not installed) = standalone. The status read below
    // then follows the matching ctl, exactly as the toggles do.
    auto *probe = new QProcess(this);
    m_probeProc = probe;
    connect(probe, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, probe](int rc, QProcess::ExitStatus status) {
                bool racked = false;
                int slot = -1;
                if (status == QProcess::NormalExit && rc == 0) {
                    bool ok = false;
                    const int v = QString::fromLocal8Bit(probe->readAllStandardOutput()).trimmed().toInt(&ok);
                    if (ok && v >= 0) { racked = true; slot = v; }
                }
                if (m_probeProc == probe) m_probeProc = nullptr;
                probe->deleteLater();
                if (racked != m_racked || slot != m_rackSlot) {
                    m_racked = racked;
                    m_rackSlot = slot;
                    emit chainChanged();
                }
                refreshChainStatus();
            });
    connect(probe, &QProcess::errorOccurred, this, [this, probe](QProcess::ProcessError err) {
        if (m_probeProc == probe) m_probeProc = nullptr;
        probe->deleteLater();
        const bool was = m_racked;
        m_racked = false;
        m_rackSlot = -1;
        if (was) emit chainChanged();
        refreshChainStatus();
    });
    probe->start(m_rackBinPath, {QStringLiteral("--slot-of"), QStringLiteral("huruverb_reverb")});
}

QString VerbModel::activeCtlPath() const
{
    return m_racked ? m_rackCtlPath : m_ctlPath;
}

void VerbModel::refreshChainStatus()
{
    if (m_chainBusy) return;
    auto *proc = new QProcess(this);
    proc->start(activeCtlPath(), {QStringLiteral("status")});
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, proc](int, QProcess::ExitStatus) {
                const QString out = QString::fromLocal8Bit(proc->readAllStandardOutput());
                bool on = false;
                bool byp = false;
                QString inp;
                QString tgt;
                for (const QString &line : out.split('\n')) {
                    if (line.startsWith(QLatin1String("conf:")) &&
                        !line.contains(QLatin1String("(none)")))
                        on = true;
            if (line.startsWith(QLatin1String("bypassed:")))
                byp = line.contains(QLatin1String("yes"));
            if (line.startsWith(QLatin1String("input:")))
                inp = line.mid(6).trimmed();
            if (line.startsWith(QLatin1String("target:")))
                tgt = line.mid(7).trimmed();
                }
                if (on != m_chainOn) {
                    m_chainOn = on;
                    emit chainChanged();
                }
        if (m_chainBypassed != byp) { m_chainBypassed = byp; emit chainChanged(); }
                bool devChanged = false;
                if (!inp.isEmpty() && inp != QStringLiteral("(unset)") && m_inputRaw != inp) { m_inputRaw = inp; devChanged = true; }
                if (m_outputRaw != tgt) { m_outputRaw = tgt; devChanged = true; }
                if (devChanged) emit devicesChanged();

                proc->deleteLater();
            });
    connect(proc, &QProcess::errorOccurred, this, [proc]() { proc->deleteLater(); });
}


// Generic ctl action (bypass/use/input/output): same async pattern and
// status reporting as toggleChain, with the action's arguments appended.
void VerbModel::runCtlAction(const QString &action, const QStringList &args, const QString &busyText)
{
    if (m_chainBusy) return;
    const QString prog = activeCtlPath();
    m_chainBusy = true;
    emit chainChanged();
    setStatus(busyText);
    QProcess *p = new QProcess(this);
    m_ctlProc = p;
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError) {
        if (m_ctlProc == p) m_ctlProc = nullptr;
        m_chainBusy = false;
        emit chainChanged();
        setStatus(QStringLiteral("%1 is not available (install it with 'make install')").arg(p->program()));
        p->deleteLater();
    });
    connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this, p, action](int rc, QProcess::ExitStatus) {
        const QString out = QString::fromLocal8Bit(p->readAllStandardOutput());
        const QString err = QString::fromLocal8Bit(p->readAllStandardError()).trimmed();
        const QStringList lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const QString last = lines.isEmpty() ? QString() : lines.last().trimmed();
        if (m_ctlProc != p) { p->deleteLater(); return; }
        m_ctlProc = nullptr;
        m_chainBusy = false;
        if (rc == 0 && action == QLatin1String("bypass")) m_chainBypassed = true;
        else if (rc == 0 && action == QLatin1String("use")) m_chainBypassed = false;
        emit chainChanged();
        if (rc != 0)
            setStatus(err.isEmpty() ? QStringLiteral("%1 %2 failed (rc %3)").arg(p->program(), action).arg(rc)
                                    : err);
        else
            setStatus(last.isEmpty() ? QStringLiteral("chain %1").arg(action) : last);
        p->deleteLater();
        QTimer::singleShot(1200, this, &VerbModel::refreshChain);
    });
    p->start(prog, QStringList{action} + args);
}

// True chain bypass (routing/mute, never a restart). Distinct from any
// DSP-level bypass the plugin itself may have.
void VerbModel::toggleChainBypass()
{
    if (m_chainBusy || !m_chainOn) return;
    if (m_chainBypassed)
        runCtlAction(QStringLiteral("use"), {},
                     QStringLiteral("routing audio back through the chain…"));
    else
        runCtlAction(QStringLiteral("bypass"), {},
                     QStringLiteral("bypassing the chain — audio goes straight to hardware, no restart…"));
}

// Input/output selection (like huruamp's pickers). Selections are applied
// optimistically; the status poll corrects them if the ctl command failed.
// Applying one restarts PipeWire — the busy text says so.
void VerbModel::setInputIndex(int index)
{
    // Only an in-flight ctl command blocks the choice: gating on m_ctlProc
    // too meant any selection that landed while the 3 s status poll owned it
    // was dropped (the ComboBox had already moved, so it silently reverted).
    if (m_chainBusy) return;
    if (index < 0 || index >= m_inputRaws.size()) return;
    const QString raw = m_inputRaws.value(index);
    if (raw == m_inputRaw) return;
    m_inputRaw = raw;
    emit devicesChanged();
    runCtlAction(QStringLiteral("input"), QStringList{raw},
                 QStringLiteral("switching chain input — PipeWire restarts, audio drops ~2 s…"));
}

void VerbModel::setOutputIndex(int index)
{
    if (m_chainBusy) return;
    if (index < 0 || index >= m_outputRaws.size()) return;
    const QString raw = m_outputRaws.value(index);
    if (raw == m_outputRaw) return;
    m_outputRaw = raw;
    emit devicesChanged();
    runCtlAction(QStringLiteral("output"), QStringList{raw},
                 QStringLiteral("switching chain output — PipeWire restarts, audio drops ~2 s…"));
}

void VerbModel::refreshDevices()
{
    if (m_devProc) return;
    if (m_demo) {  // a demo render must not depend on this machine's session
        seedDemoDevices();
        return;
    }
    startDeviceFetch(true);
}

void VerbModel::startDeviceFetch(bool sources)
{
    const QString prog = m_ctlPath;
    QProcess *p = new QProcess(this);
    m_devProc = p;
    connect(p, &QProcess::errorOccurred, this, [this, p, sources](QProcess::ProcessError) {
        if (m_devProc == p) m_devProc = nullptr;
        p->deleteLater();
        if (sources) startDeviceFetch(false);
    });
    connect(p, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this, p, sources](int rc, QProcess::ExitStatus) {
        if (m_devProc != p) { p->deleteLater(); return; }
        m_devProc = nullptr;
        if (rc == 0)
            parseDevices(sources, QString::fromLocal8Bit(p->readAllStandardOutput()));
        p->deleteLater();
        if (sources) startDeviceFetch(false);
    });
    p->start(prog, QStringList{sources ? QStringLiteral("sources") : QStringLiteral("sinks")});
}

// The ctl's sources/sinks output is "name<TAB>description" per line.
void VerbModel::parseDevices(bool sources, const QString &out)
{
    QStringList raws;
    QStringList labels;
    if (sources) {
        raws << QStringLiteral("system");
        labels << QStringLiteral("System audio (huruverb.sink)");
    }
    const QStringList lines = out.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QStringList parts = line.split(QLatin1Char('\t'));
        if (parts.isEmpty()) continue;
        const QString name = parts.value(0).trimmed();
        if (name.isEmpty()) continue;
        const QString desc = parts.value(1).trimmed();
        raws << name;
        labels << (desc.isEmpty() ? name : desc);
    }
    // Keep a selection that is no longer listed (unplugged mic, renamed sink)
    // in the list, marked, instead of silently falling back to entry 0 —
    // otherwise the picker claims "System audio" while the chain still taps
    // the missing device.
    if (sources) {
        if (!raws.contains(m_inputRaw)) {
            raws << m_inputRaw;
            labels << m_inputRaw + QStringLiteral(" (not present)");
        }
        m_inputLabels = labels;
        m_inputRaws = raws;
    } else {
        if (!m_outputRaw.isEmpty() && !raws.contains(m_outputRaw)) {
            raws << m_outputRaw;
            labels << m_outputRaw + QStringLiteral(" (not present)");
        }
        m_outputRaws = raws;
        m_outputLabels = labels;
    }
    emit devicesChanged();
}

// Placeholder in/out entries for --demo: the pickers are part of the window,
// so an offscreen render should show them filled without asking the host's
// PipeWire session for anything.
void VerbModel::seedDemoDevices()
{
    m_inputRaws = { QStringLiteral("system"),
                    QStringLiteral("alsa_input.pci-0000_00_1f.3.analog-stereo"),
                    QStringLiteral("alsa_output.pci-0000_00_1f.3.analog-stereo.monitor") };
    m_inputLabels = { QStringLiteral("System audio (huruverb.sink)"),
                      QStringLiteral("Built-in Microphone"),
                      QStringLiteral("Monitor of Built-in Speakers") };
    m_outputRaws = { QStringLiteral("alsa_output.pci-0000_00_1f.3.analog-stereo") };
    m_outputLabels = { QStringLiteral("Built-in Speakers") };
    m_inputRaw = QStringLiteral("system");
    m_outputRaw = m_outputRaws.value(0);
    emit devicesChanged();
}

void VerbModel::toggleChain()
{
    if (m_chainBusy) return;
    m_chainBusy = true;
    emit chainChanged();
    setStatus(m_chainOn ? QStringLiteral("disabling the huruverb chain — PipeWire restarts, audio drops ~2 s…")
                        : QStringLiteral("enabling the huruverb chain — PipeWire restarts, audio drops ~2 s…"));
    m_ctlProc = new QProcess(this);
    // While racked this button drives the rack chain (hururack-ctl), as
    // the sibling windows do; standalone it drives our own chain.
    m_ctlProc->start(activeCtlPath(), {m_chainOn ? QStringLiteral("off") : QStringLiteral("on")});
    connect(m_ctlProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus st) {
                QProcess *proc = m_ctlProc;
                m_ctlProc = nullptr;
                const QString out = QString::fromLocal8Bit(proc->readAllStandardOutput() + proc->readAllStandardError());
                m_chainBusy = false;
                if (st != QProcess::NormalExit || code != 0)
                    setStatus(QStringLiteral("ctl failed: ") + out.trimmed().split('\n').last());
                else
                    setStatus(out.trimmed().split('\n').last());
                if (proc) proc->deleteLater();
                emit chainChanged();
                QTimer::singleShot(1200, this, &VerbModel::refreshChain);
            });
    connect(m_ctlProc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) return;
        QProcess *proc = m_ctlProc;
        m_ctlProc = nullptr;
        m_chainBusy = false;
        if (proc) proc->deleteLater();
        setStatus(QStringLiteral("could not run %1").arg(activeCtlPath()));
        emit chainChanged();
    });
}

