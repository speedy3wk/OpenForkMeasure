#ifndef AUTOSHOTSTATEMACHINE_H
#define AUTOSHOTSTATEMACHINE_H

#include <deque>
#include <QObject>
#include <QTimer>
#include <QElapsedTimer>
#include <QPointer>
#include <QVariantMap>
#include <QSet>
#include "autoshotanalysis.h"
#include "shared/source_shared.h"
#include "meta/metainput.h"
#include "math/windowfunction.h"

class Generator;
class SourceList;
class InputSource;

// Automates the usual PA routines on an existing input: a guided test level, gentle noise
// ramps, delay finding, captures and the follow-up analysis using the shared OFM sources.
class AutoShotStateMachine : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AutoShotStateMachine)
    QML_UNCREATABLE("AutoShotStateMachine is owned by Generator")

    Q_PROPERTY(int workflow READ workflow WRITE setWorkflow NOTIFY changed FINAL)
    Q_PROPERTY(QStringList workflows READ workflows CONSTANT FINAL)
    Q_PROPERTY(QString description READ description NOTIFY changed FINAL)
    Q_PROPERTY(int state READ state NOTIFY changed FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
    Q_PROPERTY(bool noiseActive READ noiseActive NOTIFY changed FINAL)
    Q_PROPERTY(QString step READ step NOTIFY changed FINAL)
    Q_PROPERTY(QString message READ message NOTIFY changed FINAL)
    Q_PROPERTY(QString error READ error NOTIFY changed FINAL)
    Q_PROPERTY(QString result READ result NOTIFY changed FINAL)
    Q_PROPERTY(QString primaryAction READ primaryAction NOTIFY changed FINAL)
    Q_PROPERTY(QString secondaryAction READ secondaryAction NOTIFY changed FINAL)
    Q_PROPERTY(bool useRecommended READ useRecommended WRITE setUseRecommended NOTIFY changed FINAL)
    Q_PROPERTY(QString presetSummary READ presetSummary NOTIFY changed FINAL)
    Q_PROPERTY(bool hasSessionLevel READ hasSessionLevel NOTIFY changed FINAL)
    Q_PROPERTY(double sessionLevel READ sessionLevel NOTIFY changed FINAL)
    Q_PROPERTY(double outputLevel READ outputLevel NOTIFY monitorChanged FINAL)
    Q_PROPERTY(int positions READ positions WRITE setPositions NOTIFY changed FINAL)
    Q_PROPERTY(double crossoverLow READ crossoverLow WRITE setCrossoverLow NOTIFY changed FINAL)
    Q_PROPERTY(double crossoverHigh READ crossoverHigh WRITE setCrossoverHigh NOTIFY changed FINAL)
    Q_PROPERTY(double eqLow READ eqLow WRITE setEqLow NOTIFY changed FINAL)
    Q_PROPERTY(double eqHigh READ eqHigh WRITE setEqHigh NOTIFY changed FINAL)
    Q_PROPERTY(QString lockedSource READ lockedSource NOTIFY changed FINAL)
    Q_PROPERTY(double micRms READ micRms NOTIFY monitorChanged FINAL)
    Q_PROPERTY(double micPeak READ micPeak NOTIFY monitorChanged FINAL)
    Q_PROPERTY(double referenceRms READ referenceRms NOTIFY monitorChanged FINAL)
    Q_PROPERTY(double referencePeak READ referencePeak NOTIFY monitorChanged FINAL)
    Q_PROPERTY(double noiseFloor READ noiseFloor NOTIFY monitorChanged FINAL)
    Q_PROPERTY(double snr READ snr NOTIFY monitorChanged FINAL)
    Q_PROPERTY(int levelStatus READ levelStatus NOTIFY monitorChanged FINAL)
    Q_PROPERTY(QStringList guidance READ guidance NOTIFY monitorChanged FINAL)

public:
    enum Workflow { LevelCheck, Transfer, DelayFind, TopSub, DelayCompare, SpatialAverage, EqProposal };
    Q_ENUM(Workflow)
    enum State { Idle, Prompt, Listening, Ramping, Running, Decision, LevelSetup, Complete, Failed };
    Q_ENUM(State)
    enum LevelStatus { LevelUnknown, LevelGood, LevelWarning, LevelBad };
    Q_ENUM(LevelStatus)

    explicit AutoShotStateMachine(Generator *generator);
    ~AutoShotStateMachine() override;

    int workflow() const { return m_workflow; }
    void setWorkflow(int workflow);
    QStringList workflows() const;
    QString description() const;
    int state() const { return m_state; }
    bool busy() const;
    bool noiseActive() const;
    QString step() const;
    QString message() const { return m_message; }
    QString error() const { return m_error; }
    QString result() const { return m_result; }
    QString primaryAction() const;
    QString secondaryAction() const;
    bool useRecommended() const { return m_useRecommended; }
    void setUseRecommended(bool use);
    QString presetSummary() const;
    bool hasSessionLevel() const { return m_hasSessionLevel; }
    double sessionLevel() const { return m_sessionLevel; }
    double outputLevel() const { return m_outputLevel; }
    int positions() const { return m_positions; }
    void setPositions(int positions);
    double crossoverLow() const { return m_crossoverLow; }
    void setCrossoverLow(double value);
    double crossoverHigh() const { return m_crossoverHigh; }
    void setCrossoverHigh(double value);
    double eqLow() const { return m_eqLow; }
    void setEqLow(double value);
    double eqHigh() const { return m_eqHigh; }
    void setEqHigh(double value);
    QString lockedSource() const { return m_lockedSource; }
    double micRms() const { return m_micRms; }
    double micPeak() const { return m_micPeak; }
    double referenceRms() const { return m_referenceRms; }
    double referencePeak() const { return m_referencePeak; }
    double noiseFloor() const { return m_noiseFloor; }
    double snr() const;
    int levelStatus() const { return m_levelStatus; }
    QStringList guidance() const { return m_guidance; }

    Q_INVOKABLE void start(SourceList *sources);
    Q_INVOKABLE void primary();
    Q_INVOKABLE void secondary();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void adjustLevel(double deltaDb);

signals:
    void changed();
    void monitorChanged();
    void announcement(const QString &text);

private:
    friend class MeterPlotTest;
    friend class AutoShotTest;
    friend class AutoShotTestSupport;

    enum class Task { SetLevel, Capture, FindDecide, FindApplyCapture, ArrivalCapture, Verify };
    enum class Phase { Find, Settle, Collect, Verify };
    enum class Choice { None, ApplyDelay, CaptureSum };
    struct Step {
        Task task;
        QString label;
        QString instruction;
    };
    struct Config {
        Meta::Input::Mode mode;
        WindowFunction::Type window;
        Meta::Input::AverageType averageType;
        unsigned average;
        Filter::Frequency filtersFrequency;
        int delay;
        bool polarity;
        float gain, offset;
        unsigned dataChannel, referenceChannel;
        QString device;
        bool calibration;
        Meta::Input::InputFilter inputFilter;
        unsigned sampleRate;
        bool operator==(const Config &other) const;
    };

    InputSource *inputSource() const;
    static Config capture(const InputSource &source);
    void applyConfig(const Config &config);
    QList<Step> plan() const;
    void beginStep();
    void beginNoise(bool recheckNoiseFloor = false);
    void tick();
    void analysisUpdated(quint64 samples, bool delayFinderUpdated, long estimated, long estimatedDelta,
                         unsigned sampleRate);
    void collectStep(bool delayFinderUpdated, long estimated, long estimatedDelta, unsigned sampleRate);
    void stepDone();
    void mute();
    void requestGain(float gain);
    void requestType(int type);
    void requestEnabled(bool enabled);
    void generatorGain(float gain);
    void generatorType();
    void generatorEnabled(bool enabled);
    void generatorRouting();
    bool checkSafety();
    void updateMonitor();
    void setStatus(State state, const QString &message);
    void finish(State state, const QString &message);
    void finishAnalysis(const AutoShotAnalysis::Outcome &outcome);
    Shared::Source storeCapture(const QString &label);
    quint64 analysisWindow() const;
    unsigned requiredUpdates() const;
    bool sourceValid() const;
    void connectAnalysis();
    void enterPhase(Phase phase, quint64 requiredSamples);
    void evaluateLevels();

    Generator *m_generator;
    QPointer<SourceList> m_sources;
    Shared::Source m_source;
    QTimer m_timer;
    QMetaObject::Connection m_analysisConnection;
    QElapsedTimer m_elapsed, m_phaseTimer, m_interaction, m_mutedSince;
    Workflow m_workflow = LevelCheck;
    State m_state = Idle;
    Phase m_phase = Phase::Settle;
    Choice m_decision = Choice::None;
    QString m_message, m_error, m_result, m_lockedSource;
    QList<Step> m_steps;
    int m_step = 0;
    bool m_useRecommended = true;
    bool m_restore = false;
    Config m_original {}, m_expected {};

    int m_positions = 5;
    double m_crossoverLow = 60, m_crossoverHigh = 150, m_eqLow = 40, m_eqHigh = 16000;

    bool m_hasSessionLevel = false;
    double m_sessionLevel = -30;
    double m_targetLevel = -30;
    double m_outputLevel = -140;

    int m_originalType = 0, m_pinkType = -1;
    float m_originalGain = 0;
    float m_requestedGain = 0;
    int m_requestedType = 0;
    bool m_requestedEnabled = false;
    std::deque<float> m_pendingGains;
    std::deque<int> m_pendingTypes;
    std::deque<bool> m_pendingEnabled;
    bool m_outputConfirmed = false;

    double m_micRms = -140, m_micPeak = -140, m_referenceRms = -140, m_referencePeak = -140;
    double m_noiseFloor = -140;
    double m_noiseEnergy = 0;
    unsigned m_noiseReadings = 0;
    quint64 m_noiseFreshSamples = 0;
    bool m_recheckingNoiseFloor = false;
    quint64 m_levelFreshSamples = 0;
    int m_levelStatus = LevelUnknown;
    QStringList m_guidance;

    QString m_routingDevice;
    QSet<int> m_routingChannels;
    bool m_routingPolarity = false;

    quint64 m_fresh = 0, m_freshRequired = 0;
    qint64 m_phaseStart = 0;
    unsigned m_updates = 0, m_verifyReadings = 0, m_verifyGood = 0;
    std::vector<long> m_readings;
    long m_foundDelay = 0;
    long m_arrival = 0;
    QList<Shared::Source> m_captures;
    quint64 m_generation = 0;

    int m_listenMs = 1500;
    int m_noiseFloorStartMs = 1000;
    // Extra muted time before the background noise is read while the meters still decay from loud noise.
    int m_noiseTailMs = 1000;
    int m_noiseListenMs = 0;
    int m_noiseSkipMs = 0;
    int m_settleMs = 1000;
    int m_levelSettleMs = 3000;
    int m_idlePauseMs = 30000;
    int m_startTimeoutMs = 3000;
    int m_findTimeoutMs = 15000;
    double m_rampDbPerSecond = 15;
    double m_rampStartDb = 30;
    static constexpr int TICK_MS = 50;
};

#endif
