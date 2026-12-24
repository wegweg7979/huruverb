#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include "huruverb_dsp.h"
#include "huruverb_shared.h"

// The model behind the huruverb window: owns the preset, edits it, writes it to
// the shared file the LADSPA plugin reads, reads back the engine's spectrum and
// levels, and drives the huruverb-ctl sink chain.
class VerbModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(double space READ space NOTIFY changed)
    Q_PROPERTY(double decayRate READ decayRate NOTIFY changed)
    Q_PROPERTY(double predelay READ predelay NOTIFY changed)
    Q_PROPERTY(double character READ character NOTIFY changed)
    Q_PROPERTY(double thickness READ thickness NOTIFY changed)
    Q_PROPERTY(double distance READ distance NOTIFY changed)
    Q_PROPERTY(double brightness READ brightness NOTIFY changed)
    Q_PROPERTY(double width READ width NOTIFY changed)
    Q_PROPERTY(double ducking READ ducking NOTIFY changed)
    Q_PROPERTY(double gateHold READ gateHold NOTIFY changed)
    Q_PROPERTY(bool gateOn READ gateOn NOTIFY changed)
    Q_PROPERTY(bool freeze READ freeze NOTIFY changed)
    Q_PROPERTY(double mix READ mix NOTIFY changed)
    Q_PROPERTY(double inputDb READ inputDb NOTIFY changed)
    Q_PROPERTY(double outputDb READ outputDb NOTIFY changed)
    Q_PROPERTY(int style READ style NOTIFY changed)
    Q_PROPERTY(QString styleName READ styleName NOTIFY changed)
    Q_PROPERTY(QString roomName READ roomName NOTIFY changed)
    Q_PROPERTY(QVariantList decayBands READ decayBands NOTIFY bandsChanged)
    Q_PROPERTY(QVariantList postBands READ postBands NOTIFY bandsChanged)
    Q_PROPERTY(QVariantList decayCurve READ decayCurve NOTIFY bandsChanged)
    Q_PROPERTY(QVariantList postCurve READ postCurve NOTIFY bandsChanged)
    Q_PROPERTY(QVariantList spectrum READ spectrum NOTIFY metersChanged)
    Q_PROPERTY(double levelIn READ levelIn NOTIFY metersChanged)
    Q_PROPERTY(double levelOut READ levelOut NOTIFY metersChanged)
    Q_PROPERTY(bool pluginRunning READ pluginRunning NOTIFY metersChanged)
    Q_PROPERTY(QStringList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString presetName READ presetName NOTIFY presetChanged)
    Q_PROPERTY(bool chainOn READ chainOn NOTIFY chainChanged)
    Q_PROPERTY(bool chainBusy READ chainBusy NOTIFY chainChanged)
    Q_PROPERTY(bool chainBypassed READ chainBypassed NOTIFY chainChanged)
    Q_PROPERTY(bool racked READ racked NOTIFY chainChanged)
    Q_PROPERTY(int rackSlot READ rackSlot NOTIFY chainChanged)
    Q_PROPERTY(QStringList inputLabels READ inputLabels NOTIFY devicesChanged)
    Q_PROPERTY(QStringList outputLabels READ outputLabels NOTIFY devicesChanged)
    Q_PROPERTY(QString input READ input NOTIFY devicesChanged)
    Q_PROPERTY(QString output READ output NOTIFY devicesChanged)
    Q_PROPERTY(QString inputRaw READ inputRaw NOTIFY devicesChanged)
    Q_PROPERTY(int inputIndex READ inputIndex NOTIFY devicesChanged)
    Q_PROPERTY(int outputIndex READ outputIndex NOTIFY devicesChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString ctlPath READ ctlPath CONSTANT)
    Q_PROPERTY(QString sharedPath READ sharedPath CONSTANT)

public:
    explicit VerbModel(const QString &ctlPath = {}, QObject *parent = nullptr);
    ~VerbModel() override;

    static constexpr int kCurveN = 128;

    // scalar reads
    double space() const { return m_p.space; }
    double decayRate() const { return m_p.decay_rate; }
    double predelay() const { return m_p.predelay_ms; }
    double character() const { return m_p.character; }
    double thickness() const { return m_p.thickness; }
    double distance() const { return m_p.distance; }
    double brightness() const { return m_p.brightness; }
    double width() const { return m_p.width; }
    double ducking() const { return m_p.ducking_db; }
    double gateHold() const { return m_p.gate_hold_ms; }
    bool gateOn() const { return m_p.gate_on != 0; }
    bool freeze() const { return m_p.freeze != 0; }
    double mix() const { return m_p.mix; }
    double inputDb() const { return m_p.input_db; }
    double outputDb() const { return m_p.output_db; }
    int style() const { return m_p.style; }
    QString styleName() const;
    QString roomName() const;

    QVariantList decayBands() const;
    QVariantList postBands() const;
    QVariantList decayCurve() const;
    QVariantList postCurve() const;
    QVariantList spectrum() const;
    double levelIn() const { return m_levelIn; }
    double levelOut() const { return m_levelOut; }
    bool pluginRunning() const { return m_running; }
    QStringList presets() const { return m_presets; }
    QString presetName() const { return m_presetName; }
    bool chainOn() const { return m_chainOn; }
    bool chainBusy() const { return m_chainBusy; }
    bool chainBypassed() const { return m_chainBypassed; }
    bool racked() const { return m_racked; }
    int rackSlot() const { return m_rackSlot; }
    QStringList inputLabels() const { return m_inputLabels; }
    QStringList outputLabels() const { return m_outputLabels; }
    QString input() const
    {
        const int i = m_inputRaws.indexOf(m_inputRaw);
        return i >= 0 ? m_inputLabels.value(i) : m_inputRaw;
    }
    QString output() const
    {
        const int i = m_outputRaws.indexOf(m_outputRaw);
        if (i >= 0) return m_outputLabels.at(i);
        return m_outputRaw.isEmpty() ? QStringLiteral("(unset)") : m_outputRaw;
    }
    QString inputRaw() const { return m_inputRaw; }
    // Indexes for the in/out ComboBoxes. Binding currentIndex on a *label* is
    // both ambiguous (two devices can share a description) and dead after the
    // first activation (ComboBox assigns the property, which kills the
    // binding), so the picker binds on the index derived from the raw name.
    int inputIndex() const
    {
        const int i = m_inputRaws.indexOf(m_inputRaw);
        return i >= 0 ? i : 0;
    }
    int outputIndex() const
    {
        const int i = m_outputRaws.indexOf(m_outputRaw);
        return i >= 0 ? i : 0;
    }
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    QString status() const { return m_status; }
    QString ctlPath() const { return m_ctlPath; }
    QString sharedPath() const { return m_sharedPath; }

    // raw access for tests
    const HvPreset &preset() const { return m_p; }
    void setRawPreset(const HvPreset &p);

    // ---- invokable API used by the QML window ----
    Q_INVOKABLE void setParam(const QString &key, double value);
    Q_INVOKABLE void setStyle(int value);
    Q_INVOKABLE void setGateOn(bool on);
    Q_INVOKABLE void setFreeze(bool on);
    Q_INVOKABLE int addBand(const QString &kind, double freq, double gain);
    Q_INVOKABLE void setBand(const QString &kind, int index, const QString &field, double value);
    Q_INVOKABLE void removeBand(const QString &kind, int index);
    Q_INVOKABLE double curveFreq(int i) const;
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void loadPreset(const QString &nameOrPath);
    Q_INVOKABLE void reset();
    Q_INVOKABLE void toggleChain();
    Q_INVOKABLE void toggleChainBypass();
    Q_INVOKABLE void setInputIndex(int index);
    Q_INVOKABLE void setOutputIndex(int index);
    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void demoSeed();

signals:
    void changed();
    void bandsChanged();
    void presetChanged();
    void presetsChanged();
    void metersChanged();
    void chainChanged();
    void devicesChanged();
    void historyChanged();
    void statusChanged();

private slots:
    void pollMeters();
    void refreshChain();
    void refreshChainStatus();
    QString activeCtlPath() const;
    void runCtlAction(const QString &action, const QStringList &args, const QString &busyText);
    void startDeviceFetch(bool sources);
    void parseDevices(bool sources, const QString &out);

private:
    void commit();
    void pushUndo();
    void scanPresets();
    void loadLast();
    void saveLast() const;
    void setStatus(const QString &s);
    void onChainProcDone(QProcess *proc);
    void seedDemoDevices();

    HvPreset m_p;
    HvShared *m_shared = nullptr;
    QString m_sharedPath;
    QString m_ctlPath;
    QString m_presetName;
    QString m_status;
    QStringList m_presets;
    QString m_stateDir;
    QVector<HvPreset> m_undo, m_redo;
    QVariantList m_demoSpectrum;
    double m_levelIn = -120.0, m_levelOut = -120.0;
    bool m_running = false;
    bool m_chainOn = false, m_chainBusy = false;
    QProcess *m_ctlProc = nullptr;
    bool m_chainBypassed = false;
    // hururack slot membership (`hururack --slot-of huruverb_reverb`),
    // refreshed from the chain poll: while racked the rack owns routing.
    bool m_racked = false;
    int m_rackSlot = -1;
    QProcess *m_probeProc = nullptr;
    QString m_rackBinPath;
    QString m_rackCtlPath;
    QStringList m_inputRaws{QStringLiteral("system")};
    QStringList m_inputLabels{QStringLiteral("System audio (huruverb.sink)")};
    QStringList m_outputRaws;
    QStringList m_outputLabels;
    QString m_inputRaw = QStringLiteral("system");
    QString m_outputRaw;
    QProcess *m_devProc = nullptr;
    bool m_demo = false;
    QTimer m_meterPoll, m_chainPoll;
};
