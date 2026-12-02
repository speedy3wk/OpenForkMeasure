#include "autoshotstatemachine.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "generator.h"
#include "source/sourcelist.h"
#include "autoshotanalysis.h"
#include "source/inputsource.h"
#include "source/stored.h"

namespace
{

constexpr double DISPLAY_FLOOR = -140;
constexpr double CLIP_DBFS = -1;
constexpr double MIN_REFERENCE_DBFS = -60;
constexpr double MIN_SNR_DB = 10;
constexpr double INPUT_HIGH_DBFS = -12;
constexpr double MIN_OUTPUT_DBFS = -90;
constexpr double MAX_OUTPUT_DBFS = 0;
constexpr double CLIP_BACKOFF_DB = 6;
constexpr int LEVEL_DATA_TIMEOUT_MS = 250;
constexpr int DATA_TIMEOUT_MS = 3000;
constexpr long FINDER_TOLERANCE = 2;
constexpr std::size_t FINDER_READINGS = 3;
constexpr unsigned VERIFY_READINGS = 4;
constexpr unsigned VERIFY_GOOD = 2;

double display(double value)
{
    return std::isfinite(value) ? std::max(value, DISPLAY_FLOOR) : DISPLAY_FLOOR;
}

QString decibels(double value)
{
    return QString::number(value, 'f', 1);
}

} // namespace

AutoShotStateMachine::AutoShotStateMachine(Generator* generator) : QObject(generator), m_generator(generator)
{
    m_timer.setInterval(TICK_MS);
    connect(&m_timer, &QTimer::timeout, this, &AutoShotStateMachine::tick);
    connect(generator, &Generator::gainChanged, this, &AutoShotStateMachine::generatorGain);
    connect(generator, &Generator::typeChanged, this, &AutoShotStateMachine::generatorType);
    connect(generator, &Generator::enabledChanged, this, &AutoShotStateMachine::generatorEnabled);
    connect(generator, &Generator::deviceIdChanged, this, &AutoShotStateMachine::generatorRouting);
    connect(generator, &Generator::channelsChanged, this, &AutoShotStateMachine::generatorRouting);
    connect(generator, &Generator::evenPolarityChanged, this, &AutoShotStateMachine::generatorRouting);
}

AutoShotStateMachine::~AutoShotStateMachine()
{
    stop();
}

bool AutoShotStateMachine::Config::operator==(const Config& other) const
{
    return mode == other.mode && window == other.window && averageType == other.averageType &&
           average == other.average && filtersFrequency == other.filtersFrequency && delay == other.delay &&
           polarity == other.polarity && gain == other.gain && offset == other.offset &&
           dataChannel == other.dataChannel && referenceChannel == other.referenceChannel && device == other.device &&
           calibration == other.calibration && inputFilter == other.inputFilter && sampleRate == other.sampleRate;
}

void AutoShotStateMachine::setWorkflow(int workflow)
{
    if (busy() || workflow == m_workflow || workflow < LevelCheck || workflow > EqProposal)
        return;
    m_workflow = static_cast<Workflow>(workflow);
    if (m_state == Complete || m_state == Failed) {
        m_state = Idle;
        m_message.clear();
        m_error.clear();
        m_result.clear();
    }
    emit changed();
}

QStringList AutoShotStateMachine::workflows() const
{
    return {tr("Level check"),   tr("Transfer capture"), tr("Find delay"), tr("Top/sub alignment"),
            tr("Delay speaker"), tr("Spatial average"),  tr("EQ proposal")};
}

QString AutoShotStateMachine::description() const
{
    switch (m_workflow) {
    case LevelCheck:
        return tr("Plays pink noise from silence up to the test level while showing the microphone and "
                  "reference input levels and the signal-to-noise ratio. The accepted level is used by every "
                  "other workflow in this session.");
    case Transfer:
        return tr("Plays the test level, waits until the averaged data consists of fresh noise data only and "
                  "stores the transfer function.");
    case DelayFind:
        return tr("Finds the delay with the input's delay finder, then lets you apply and verify it. "
                  "Reliable up to about 455 ms at 48 kHz and 228 ms at 96 kHz.");
    case TopSub:
        return tr("Measures top and sub separately against the same delay, then suggests the sub delay and "
                  "polarity with the best summation in the crossover band and creates a predicted sum.");
    case DelayCompare:
        return tr("Measures the arrival of the main system and of a delay speaker at the same microphone "
                  "position and reports the delay change for the delay speaker.");
    case SpatialAverage:
        return tr("Captures several microphone positions and creates their power average.");
    case EqProposal:
        return tr("Proposes bounded peaking filters against the visible target trace (or flat). Incoherent "
                  "bands, narrow dips and the broadband level are ignored. A selected stored trace is "
                  "analysed directly without playing noise.");
    }
    return {};
}

bool AutoShotStateMachine::busy() const
{
    return m_state >= Prompt && m_state <= LevelSetup;
}

bool AutoShotStateMachine::noiseActive() const
{
    return m_state == Ramping || m_state == Running || m_state == LevelSetup;
}

double AutoShotStateMachine::snr() const
{
    const auto totalPower = std::pow(10.0, m_micRms / 10.0);
    const auto noisePower = std::pow(10.0, m_noiseFloor / 10.0);
    const auto signalPower = totalPower - noisePower;
    if (!std::isfinite(signalPower) || !std::isfinite(noisePower) || signalPower <= 0 || noisePower <= 0)
        return -std::numeric_limits<double>::infinity();
    return 10.0 * std::log10(signalPower / noisePower);
}

QString AutoShotStateMachine::step() const
{
    if (!busy() || m_step >= m_steps.size())
        return {};
    return tr("Step %1 of %2: %3").arg(m_step + 1).arg(m_steps.size()).arg(m_steps[m_step].label);
}

QString AutoShotStateMachine::primaryAction() const
{
    switch (m_state) {
    case Prompt:
        return m_step < m_steps.size() && m_steps[m_step].task == Task::SetLevel ? tr("Resume") : tr("Continue");
    case LevelSetup:
        return tr("Accept level");
    case Decision:
        return m_decision == Choice::ApplyDelay ? tr("Apply delay") : tr("Measure top + sub");
    default:
        return {};
    }
}

QString AutoShotStateMachine::secondaryAction() const
{
    switch (m_state) {
    case LevelSetup:
        return tr("Recheck background noise");
    case Decision:
        return m_decision == Choice::ApplyDelay ? tr("Keep current delay") : tr("Finish");
    default:
        return {};
    }
}

void AutoShotStateMachine::setUseRecommended(bool use)
{
    if (busy() || use == m_useRecommended)
        return;
    m_useRecommended = use;
    emit changed();
}

QString AutoShotStateMachine::presetSummary() const
{
    if (m_workflow == LevelCheck)
        return tr("The level check does not change input settings.");
    if (!m_useRecommended)
        return tr("Uses the current input settings.");
    return tr("During the run: %1, Hann window, FIFO 8. The previous settings are restored afterwards.")
        .arg(m_workflow == TopSub ? tr("FFT 16") : tr("LTW (log time window)"));
}

void AutoShotStateMachine::setPositions(int positions)
{
    positions = std::clamp(positions, 2, 12);
    if (busy() || positions == m_positions)
        return;
    m_positions = positions;
    emit changed();
}

void AutoShotStateMachine::setCrossoverLow(double value)
{
    value = std::clamp(value, 20.0, 1000.0);
    if (busy() || value >= m_crossoverHigh || qFuzzyCompare(value, m_crossoverLow))
        return;
    m_crossoverLow = value;
    emit changed();
}

void AutoShotStateMachine::setCrossoverHigh(double value)
{
    value = std::clamp(value, 20.0, 1000.0);
    if (busy() || value <= m_crossoverLow || qFuzzyCompare(value, m_crossoverHigh))
        return;
    m_crossoverHigh = value;
    emit changed();
}

void AutoShotStateMachine::setEqLow(double value)
{
    value = std::clamp(value, 20.0, 20000.0);
    if (busy() || value >= m_eqHigh || qFuzzyCompare(value, m_eqLow))
        return;
    m_eqLow = value;
    emit changed();
}

void AutoShotStateMachine::setEqHigh(double value)
{
    value = std::clamp(value, 20.0, 20000.0);
    if (busy() || value <= m_eqLow || qFuzzyCompare(value, m_eqHigh))
        return;
    m_eqHigh = value;
    emit changed();
}

InputSource* AutoShotStateMachine::inputSource() const
{
    return qobject_cast<InputSource*>(m_source.get());
}

AutoShotStateMachine::Config AutoShotStateMachine::capture(const InputSource& source)
{
    return {source.mode(),
            source.windowFunctionType(),
            source.averageType(),
            source.average(),
            source.filtersFrequency(),
            source.delay(),
            source.polarity(),
            source.gain(),
            source.offset(),
            source.dataChanel(),
            source.referenceChanel(),
            source.deviceId(),
            source.calibration(),
            source.inputFilter(),
            source.sampleRate()};
}

void AutoShotStateMachine::applyConfig(const Config& config)
{
    auto* source = inputSource();
    if (!source)
        return;
    source->setMode(config.mode);
    source->setWindowFunctionType(config.window);
    source->setAverageType(config.averageType);
    source->setAverage(config.average);
    source->setFiltersFrequency(config.filtersFrequency);
}

bool AutoShotStateMachine::sourceValid() const
{
    const auto* source = inputSource();
    return m_sources && source && m_sources->getByUUid(source->uuid()) == m_source && source->active() &&
           !source->property("error").toBool() && source->sampleRate() > 0;
}

quint64 AutoShotStateMachine::analysisWindow() const
{
    const auto* source = inputSource();
    if (!source)
        return 0;
    // The log time window uses 2^16 samples for its longest (lowest-frequency) window.
    const int power = source->mode() == Meta::Input::LFT ? 16 : Meta::Input::m_FFTsizes.at(source->mode());
    return quint64(1) << power;
}

unsigned AutoShotStateMachine::requiredUpdates() const
{
    const auto* source = inputSource();
    if (!source)
        return 1;
    switch (source->averageType()) {
    case Meta::Input::FIFO:
        return std::max(1u, source->average());
    case Meta::Input::LPF: {
        double corner = 1;
        switch (source->filtersFrequency()) {
        case Filter::FourthHz:
            corner = 0.25;
            break;
        case Filter::HalfHz:
            corner = 0.5;
            break;
        case Filter::OneHz:
            corner = 1;
            break;
        }
        // About two time constants of the averaging low-pass at the transform rate.
        return unsigned(std::ceil(2.0 / corner / (InputSource::TIMER_INTERVAL / 1000.0)));
    }
    case Meta::Input::Off:
        break;
    }
    return 1;
}

QList<AutoShotStateMachine::Step> AutoShotStateMachine::plan() const
{
    switch (m_workflow) {
    case LevelCheck:
        return {{Task::SetLevel, tr("Test level"), {}}};
    case Transfer:
        return {{Task::Capture, tr("Transfer"), {}}};
    case DelayFind:
        return {{Task::FindDecide, tr("Delay"), {}}};
    case TopSub:
        return {
            {Task::FindApplyCapture, tr("Top only"),
             tr("Mute the sub so that only the top plays. Keep the microphone in place, then continue.")},
            {Task::Capture, tr("Sub only"),
             tr("Mute the top and unmute the sub. Do not move the microphone or change any delay, then continue.")}};
    case DelayCompare:
        return {
            {Task::FindApplyCapture, tr("Main only"),
             tr("Mute the delay speaker so that only the main system plays, then continue.")},
            {Task::ArrivalCapture, tr("Delay speaker only"),
             tr("Mute the main system and unmute the delay speaker. Keep the microphone in place, then continue.")}};
    case SpatialAverage: {
        QList<Step> steps;
        for (int i = 1; i <= m_positions; ++i) {
            steps.append(
                {Task::Capture, tr("Position %1 of %2").arg(i).arg(m_positions),
                 i == 1 ? tr("Place the microphone at position 1 of %1, then continue.").arg(m_positions)
                        : tr("Move the microphone to position %1 of %2, then continue.").arg(i).arg(m_positions)});
        }
        return steps;
    }
    case EqProposal:
        return {{Task::Capture, tr("EQ capture"), {}}};
    }
    return {};
}

void AutoShotStateMachine::start(SourceList* sources)
{
    if (busy())
        return;
    m_error.clear();
    m_result.clear();
    m_captures.clear();
    m_steps.clear();
    m_step = 0;
    m_decision = Choice::None;
    m_sources = sources;
    m_source = sources ? sources->selected() : Shared::Source{};

    if (m_workflow == EqProposal && m_source && !inputSource()) {
        finishAnalysis(AutoShotAnalysis::proposeEq(*sources, m_source, m_eqLow, m_eqHigh));
        return;
    }
    auto* source = inputSource();
    if (!source || !source->active() || source->property("error").toBool() || !source->sampleRate()) {
        finish(Failed, tr("Select an active local input in the source list."));
        return;
    }
    if (const auto blocker = source->configurationBlocker(); !blocker.isEmpty()) {
        finish(Failed, blocker);
        return;
    }
    if (m_workflow != LevelCheck && !m_hasSessionLevel) {
        finish(Failed, tr("Run the level check first to set the test level for this session."));
        return;
    }
    if (m_generator->getEnabled() || m_generator->channels().isEmpty()) {
        finish(Failed, tr("Turn the generator off and select its output channels before starting."));
        return;
    }
    m_pinkType = int(m_generator->getAvailableTypes().indexOf(QStringLiteral("Pink")));
    if (m_pinkType < 0) {
        finish(Failed, tr("The pink-noise generator is unavailable."));
        return;
    }

    m_originalType = m_generator->getType();
    m_originalGain = m_generator->gain();
    m_routingDevice = m_generator->deviceId();
    m_routingChannels = m_generator->channels();
    m_routingPolarity = m_generator->evenPolarity();
    if (m_pendingGains.empty() && m_pendingTypes.empty() && m_pendingEnabled.empty()) {
        m_requestedGain = m_originalGain;
        m_requestedType = m_originalType;
        m_requestedEnabled = false;
    }

    m_original = capture(*source);
    m_restore = true;
    if (m_useRecommended && m_workflow != LevelCheck) {
        auto preset = m_original;
        preset.mode = m_workflow == TopSub ? Meta::Input::FFT16 : Meta::Input::LFT;
        preset.window = WindowFunction::Hann;
        preset.averageType = Meta::Input::FIFO;
        preset.average = 8;
        applyConfig(preset);
    }
    m_expected = capture(*source);
    m_lockedSource = source->uuid().toString();
    m_targetLevel = m_hasSessionLevel ? m_sessionLevel : -30;
    m_steps = plan();
    connectAnalysis();
    m_elapsed.restart();
    m_timer.start();
    beginStep();
}

void AutoShotStateMachine::connectAnalysis()
{
    disconnect(m_analysisConnection);
    auto* source = inputSource();
    if (!source)
        return;
    // Queued updates from a previous phase must not count towards the current one.
    const auto generation = ++m_generation;
    m_analysisConnection = connect(
        source, &InputSource::analysisUpdated, this,
        [this, generation](quint64 samples, bool delayFinderUpdated, long estimated, long estimatedDelta,
                           unsigned sampleRate) {
            if (generation == m_generation)
                analysisUpdated(samples, delayFinderUpdated, estimated, estimatedDelta, sampleRate);
        },
        Qt::QueuedConnection);
}

void AutoShotStateMachine::beginStep()
{
    const auto& step = m_steps[m_step];
    if (step.instruction.isEmpty()) {
        beginNoise();
        return;
    }
    mute();
    setStatus(Prompt, step.instruction);
}

void AutoShotStateMachine::beginNoise(bool recheckNoiseFloor)
{
    mute();
    // The meters decay from loud noise with their time constant; read the floor only after it has gone.
    const auto mutedMs = m_mutedSince.isValid() ? m_mutedSince.elapsed() : std::numeric_limits<qint64>::max();
    const auto quietMs = qint64(m_noiseFloorStartMs) + m_noiseTailMs;
    m_noiseSkipMs = int(std::clamp<qint64>(quietMs - mutedMs, m_noiseFloorStartMs, quietMs));
    m_noiseListenMs = m_noiseSkipMs + std::max(0, m_listenMs - m_noiseFloorStartMs);
    m_recheckingNoiseFloor = recheckNoiseFloor;
    m_noiseEnergy = 0;
    m_noiseReadings = 0;
    m_noiseFreshSamples = 0;
    m_noiseFloor = DISPLAY_FLOOR;
    m_levelStatus = LevelUnknown;
    m_guidance.clear();
    m_phaseTimer.start();
    m_elapsed.restart();
    setStatus(Listening, tr("Measuring the background noise with the generator muted…"));
}

void AutoShotStateMachine::mute()
{
    if (m_outputLevel > DISPLAY_FLOOR)
        m_mutedSince.start();
    requestEnabled(false);
    m_outputLevel = DISPLAY_FLOOR;
    emit monitorChanged();
}

void AutoShotStateMachine::tick()
{
    if (!busy())
        return;
    if (m_state == LevelSetup && m_elapsed.elapsed() > LEVEL_DATA_TIMEOUT_MS)
        m_levelFreshSamples = 0;
    updateMonitor();
    if (!checkSafety())
        return;
    if ((m_state == Listening || m_state == Ramping || m_state == Running || m_state == LevelSetup) &&
        m_elapsed.elapsed() > DATA_TIMEOUT_MS) {
        finish(Failed, tr("The input stopped delivering fresh data."));
        return;
    }

    switch (m_state) {
    case Listening: {
        const auto elapsed = m_phaseTimer.elapsed();
        if (elapsed < m_noiseListenMs)
            break;
        if (!m_noiseReadings) {
            finish(Failed, tr("No fresh input data was received while measuring background noise."));
            return;
        }
        const auto measuredMs = std::max(0, m_noiseListenMs - m_noiseSkipMs);
        const auto requiredNoiseSamples =
            std::max<quint64>(1, quint64(inputSource()->sampleRate()) * quint64(measuredMs) / 1000);
        if (m_noiseFreshSamples < requiredNoiseSamples) {
            finish(Failed, tr("Not enough fresh input data was received to measure background noise."));
            return;
        }
        m_noiseFloor = display(10 * std::log10(m_noiseEnergy / m_noiseFreshSamples));
        const bool rechecking = m_recheckingNoiseFloor;
        m_outputLevel = std::max(m_targetLevel - m_rampStartDb, MIN_OUTPUT_DBFS);
        requestType(m_pinkType);
        requestGain(float(m_outputLevel));
        requestEnabled(true);
        m_outputConfirmed = false;
        m_phaseTimer.restart();
        m_recheckingNoiseFloor = false;
        emit monitorChanged();
        setStatus(Ramping,
                  rechecking
                      ? tr("Background noise updated. Rechecking the test level…")
                      : tr("Starting pink noise quietly and raising it to %1 dBFS…").arg(decibels(m_targetLevel)));
        break;
    }
    case Ramping:
        if (!m_outputConfirmed) {
            if (m_pendingEnabled.empty() && m_pendingTypes.empty() && m_generator->getEnabled()) {
                m_outputConfirmed = true;
            } else {
                if (m_phaseTimer.elapsed() > m_startTimeoutMs)
                    finish(Failed, tr("The generator did not start. Check its output device and channels."));
                break;
            }
        }
        m_outputLevel = std::min(m_targetLevel, m_outputLevel + m_rampDbPerSecond * TICK_MS / 1000.0);
        requestGain(float(m_outputLevel));
        emit monitorChanged();
        if (m_outputLevel < m_targetLevel)
            break;
        m_phaseTimer.restart();
        m_elapsed.restart();
        if (m_steps[m_step].task == Task::SetLevel) {
            m_interaction.restart();
            m_levelFreshSamples = 0;
            setStatus(LevelSetup, tr("Check the signal-to-noise ratio, then accept the test level. "
                                     "Microphone and reference do not need matching dBFS levels."));
            break;
        }
        switch (m_steps[m_step].task) {
        case Task::Capture:
            enterPhase(Phase::Settle, analysisWindow());
            break;
        case Task::Verify:
            enterPhase(Phase::Verify, InputSource::DELAY_FINDER_SIZE);
            break;
        default:
            enterPhase(Phase::Find, InputSource::DELAY_FINDER_SIZE);
            break;
        }
        setStatus(Running, m_phase == Phase::Find ? tr("%1: finding the delay…").arg(m_steps[m_step].label)
                           : m_phase == Phase::Verify
                               ? tr("Verifying the applied delay…")
                               : tr("%1: waiting for fresh averaged data…").arg(m_steps[m_step].label));
        break;
    case Running:
        if ((m_phase == Phase::Find || m_phase == Phase::Verify) && m_phaseTimer.elapsed() > m_findTimeoutMs) {
            finish(Failed, tr("No stable delay was found. Check the reference signal and the signal-to-noise ratio. "
                              "The delay finder is reliable up to about 455 ms at 48 kHz and 228 ms at 96 kHz."));
        }
        break;
    case LevelSetup:
        if (m_interaction.elapsed() > m_idlePauseMs) {
            mute();
            setStatus(Prompt, tr("Paused after 30 s without changes. The generator is muted."));
        }
        break;
    default:
        break;
    }
}

void AutoShotStateMachine::enterPhase(Phase phase, quint64 requiredSamples)
{
    m_phase = phase;
    m_fresh = 0;
    m_freshRequired = requiredSamples;
    m_updates = 0;
    m_readings.clear();
    m_verifyReadings = 0;
    m_verifyGood = 0;
    m_phaseStart = m_phaseTimer.elapsed();
    connectAnalysis();
}

void AutoShotStateMachine::analysisUpdated(quint64 samples, bool delayFinderUpdated, long estimated,
                                           long estimatedDelta, unsigned sampleRate)
{
    if (!samples || !busy())
        return;
    if (!sourceValid()) {
        finish(Failed, tr("The input was removed, stopped or reported an error."));
        return;
    }
    m_elapsed.restart();
    if (m_state == Listening && m_phaseTimer.elapsed() >= m_noiseSkipMs) {
        const double fast = inputSource()->level(Weighting::Z, Meter::Fast) - inputSource()->gain();
        if (std::isfinite(fast)) {
            m_noiseEnergy += std::pow(10.0, fast / 10.0) * samples;
            ++m_noiseReadings;
            m_noiseFreshSamples += samples;
        }
    } else if (m_state == LevelSetup) {
        m_levelFreshSamples += samples;
    }
    if (m_state != Running)
        return;
    updateMonitor();
    if (!checkSafety())
        return;
    m_fresh += samples;
    collectStep(delayFinderUpdated, estimated, estimatedDelta, sampleRate);
}

void AutoShotStateMachine::collectStep(bool delayFinderUpdated, long estimated, long estimatedDelta,
                                       unsigned sampleRate)
{
    auto* source = inputSource();
    const auto& step = m_steps[m_step];
    switch (m_phase) {
    case Phase::Find: {
        if (m_fresh < m_freshRequired || !delayFinderUpdated)
            return;
        // Beyond a third of the finder length the correlation peak is not reliable.
        if (std::abs(estimatedDelta) > long(InputSource::DELAY_FINDER_SIZE / 3)) {
            m_readings.clear();
            return;
        }
        if (sampleRate != m_expected.sampleRate) {
            finish(Failed, tr("The input sample rate changed during the delay search."));
            return;
        }
        m_readings.push_back(estimated);
        if (m_readings.size() > FINDER_READINGS)
            m_readings.erase(m_readings.begin());
        if (m_readings.size() < FINDER_READINGS)
            return;
        auto sorted = m_readings;
        std::sort(sorted.begin(), sorted.end());
        const auto median = sorted[sorted.size() / 2];
        if (std::any_of(sorted.begin(), sorted.end(),
                        [median](long r) { return std::abs(r - median) > FINDER_TOLERANCE; }))
            return;

        const auto delayMs = 1000.0 * median / source->sampleRate();
        if (step.task == Task::FindDecide) {
            m_foundDelay = median;
            mute();
            m_decision = Choice::ApplyDelay;
            setStatus(Decision, tr("Measured delay: %1 ms (%2 samples). The input currently uses %3 ms. "
                                   "Apply the measured delay?")
                                    .arg(QString::number(delayMs, 'f', 2))
                                    .arg(median)
                                    .arg(QString::number(1000.0 * source->delay() / source->sampleRate(), 'f', 2)));
        } else if (step.task == Task::FindApplyCapture) {
            m_foundDelay = median;
            const auto change = std::abs(median - long(source->delay()));
            if (change) {
                source->setDelay(int(median));
                m_expected.delay = int(median);
            }
            // The delay line inserts |change| zeros into the reference before data is valid again.
            enterPhase(Phase::Settle, analysisWindow() + quint64(change));
            setStatus(Running, tr("%1: delay %2 ms applied, waiting for fresh averaged data…")
                                   .arg(step.label, QString::number(delayMs, 'f', 2)));
        } else {
            m_arrival = median;
            enterPhase(Phase::Settle, analysisWindow());
            setStatus(Running, tr("%1: arrival found, waiting for fresh averaged data…").arg(step.label));
        }
        return;
    }
    case Phase::Settle:
        if (m_fresh < m_freshRequired || m_phaseTimer.elapsed() - m_phaseStart < m_settleMs)
            return;
        source->resetAverages();
        enterPhase(Phase::Collect, 0);
        return;
    case Phase::Collect:
        ++m_updates;
        if (m_updates < requiredUpdates())
            return;
        if (!storeCapture(step.label))
            return;
        mute();
        stepDone();
        return;
    case Phase::Verify:
        if (m_fresh < m_freshRequired || !delayFinderUpdated)
            return;
        ++m_verifyReadings;
        if (sampleRate != m_expected.sampleRate) {
            finish(Failed, tr("The input sample rate changed during delay verification."));
            return;
        }
        m_verifyGood = std::abs(estimatedDelta) <= FINDER_TOLERANCE ? m_verifyGood + 1 : 0;
        if (m_verifyGood >= VERIFY_GOOD) {
            mute();
            m_result += QLatin1Char('\n') +
                        tr("Verified: the remaining delay error is within ±%1 samples.").arg(FINDER_TOLERANCE);
            stepDone();
        } else if (m_verifyReadings >= VERIFY_READINGS) {
            finish(Failed, tr("The applied delay could not be verified (remaining error %1 samples). "
                              "Check whether the system or microphone changed.")
                               .arg(estimatedDelta));
        }
        return;
    }
}

void AutoShotStateMachine::stepDone()
{
    ++m_step;
    if (m_step < m_steps.size()) {
        beginStep();
        return;
    }
    switch (m_workflow) {
    case LevelCheck:
    case DelayFind:
        finish(Complete, m_result.trimmed());
        break;
    case Transfer:
        m_result = tr("Stored “%1”.").arg(m_captures.last()->name());
        finish(Complete, m_result);
        break;
    case TopSub:
        if (m_captures.size() == 2) {
            const auto outcome = AutoShotAnalysis::alignTopSub(*m_sources, m_captures.at(0), m_captures.at(1),
                                                               m_crossoverLow, m_crossoverHigh);
            if (!outcome.ok) {
                finish(Failed, outcome.text);
                break;
            }
            m_result = outcome.text;
            if (const auto* source = inputSource(); source && source->delay() != m_original.delay) {
                m_result += QLatin1Char('\n') +
                            tr("The input keeps the delay of %1 ms found with the top (it was %2 ms).")
                                .arg(QString::number(1000.0 * source->delay() / source->sampleRate(), 'f', 2))
                                .arg(QString::number(1000.0 * m_original.delay / source->sampleRate(), 'f', 2));
            }
            m_decision = Choice::CaptureSum;
            setStatus(Decision,
                      m_result + QLatin1Char('\n') +
                          tr("Apply the suggestion on the processor and measure top + sub to verify, or finish."));
        } else {
            m_result += QLatin1Char('\n') + tr("The measured top + sub is stored for comparison with the prediction.");
            finish(Complete, m_result);
        }
        break;
    case DelayCompare:
        finishAnalysis(AutoShotAnalysis::delayChange(m_captures.at(0), m_captures.at(1), m_foundDelay, m_arrival));
        break;
    case SpatialAverage:
        finishAnalysis(AutoShotAnalysis::spatialAverage(*m_sources, m_captures));
        break;
    case EqProposal:
        finishAnalysis(AutoShotAnalysis::proposeEq(*m_sources, m_captures.last(), m_eqLow, m_eqHigh));
        break;
    }
}

void AutoShotStateMachine::primary()
{
    m_interaction.restart();
    switch (m_state) {
    case Prompt:
        beginNoise();
        break;
    case LevelSetup:
        if (m_levelStatus != LevelGood && m_levelStatus != LevelWarning)
            return;
        if (m_levelFreshSamples < inputSource()->sampleRate() || m_elapsed.elapsed() > LEVEL_DATA_TIMEOUT_MS) {
            m_levelFreshSamples = 0;
            evaluateLevels();
            emit monitorChanged();
            return;
        }
        m_sessionLevel = m_targetLevel;
        m_hasSessionLevel = true;
        mute();
        m_result = tr("Test level %1 dBFS stored for this session.").arg(decibels(m_sessionLevel));
        stepDone();
        break;
    case Decision:
        if (m_decision == Choice::ApplyDelay) {
            inputSource()->setDelay(int(m_foundDelay));
            m_expected.delay = int(m_foundDelay);
            m_result = tr("Delay %1 ms applied to the input.")
                           .arg(QString::number(1000.0 * m_foundDelay / inputSource()->sampleRate(), 'f', 2));
            m_steps.append({Task::Verify, tr("Verify delay"), {}});
        } else {
            m_steps.append({Task::Capture, tr("Top + sub"),
                            tr("Apply the suggested sub delay and polarity on the processor, unmute top and sub, "
                               "then continue.")});
        }
        m_decision = Choice::None;
        ++m_step;
        beginStep();
        break;
    default:
        break;
    }
}

void AutoShotStateMachine::secondary()
{
    m_interaction.restart();
    switch (m_state) {
    case Prompt:
        stop();
        break;
    case LevelSetup:
        beginNoise(true);
        break;
    case Decision:
        if (m_decision == Choice::ApplyDelay) {
            finish(Complete, tr("Delay not applied. Measured delay: %1 ms.")
                                 .arg(QString::number(1000.0 * m_foundDelay / inputSource()->sampleRate(), 'f', 2)));
        } else {
            finish(Complete, m_result);
        }
        break;
    default:
        break;
    }
}

void AutoShotStateMachine::stop()
{
    if (busy())
        finish(Idle, tr("Stopped. Completed captures remain in the source list."));
}

void AutoShotStateMachine::adjustLevel(double deltaDb)
{
    if (m_state != LevelSetup && !(m_state == Ramping && m_outputConfirmed && m_steps[m_step].task == Task::SetLevel))
        return;
    m_interaction.restart();
    const auto target = std::clamp(m_targetLevel + deltaDb, MIN_OUTPUT_DBFS, MAX_OUTPUT_DBFS);
    if (qFuzzyCompare(target, m_targetLevel))
        return;
    m_targetLevel = target;
    m_levelFreshSamples = 0;
    if (target < m_outputLevel) {
        // Lowering the level is always safe and applies immediately.
        m_outputLevel = target;
        requestGain(float(target));
        m_phaseTimer.restart();
    } else if (m_state == LevelSetup) {
        m_levelStatus = LevelUnknown;
        setStatus(Ramping, tr("Raising the test level to %1 dBFS…").arg(decibels(target)));
    }
    emit monitorChanged();
    emit changed();
}

void AutoShotStateMachine::requestGain(float gain)
{
    if (qFuzzyCompare(gain, m_requestedGain))
        return;
    m_requestedGain = gain;
    m_pendingGains.push_back(gain);
    m_generator->setGain(gain);
}

void AutoShotStateMachine::requestType(int type)
{
    if (type == m_requestedType)
        return;
    m_requestedType = type;
    m_pendingTypes.push_back(type);
    m_generator->setType(type);
}

void AutoShotStateMachine::requestEnabled(bool enabled)
{
    if (enabled == m_requestedEnabled)
        return;
    m_requestedEnabled = enabled;
    m_pendingEnabled.push_back(enabled);
    m_generator->setEnabled(enabled);
}

void AutoShotStateMachine::generatorGain(float gain)
{
    const auto match = std::find_if(m_pendingGains.begin(), m_pendingGains.end(),
                                    [gain](float pending) { return qFuzzyCompare(pending, gain); });
    if (match != m_pendingGains.end())
        m_pendingGains.erase(m_pendingGains.begin(), match + 1);
    else if (busy()) {
        m_requestedGain = gain;
        finish(Failed, tr("The generator level was changed outside the automation."));
    }
}

void AutoShotStateMachine::generatorType()
{
    const auto type = m_generator->getType();
    const auto match = std::find(m_pendingTypes.begin(), m_pendingTypes.end(), type);
    if (match != m_pendingTypes.end())
        m_pendingTypes.erase(m_pendingTypes.begin(), match + 1);
    else if (busy()) {
        m_requestedType = type;
        finish(Failed, tr("The generator signal type was changed outside the automation."));
    }
}

void AutoShotStateMachine::generatorEnabled(bool enabled)
{
    const auto match = std::find(m_pendingEnabled.begin(), m_pendingEnabled.end(), enabled);
    if (match != m_pendingEnabled.end()) {
        m_pendingEnabled.erase(m_pendingEnabled.begin(), match + 1);
    } else if (busy()) {
        // Keep the request state in sync so that the restore below is not skipped.
        m_requestedEnabled = enabled;
        finish(Failed, enabled ? tr("The generator was started outside the automation.")
                               : tr("The generator stopped (output device error or manual stop)."));
    }
}

void AutoShotStateMachine::generatorRouting()
{
    if (!busy())
        return;
    if (m_generator->deviceId() != m_routingDevice || m_generator->channels() != m_routingChannels ||
        m_generator->evenPolarity() != m_routingPolarity)
        finish(Failed, tr("The generator output routing changed during the run."));
}

void AutoShotStateMachine::updateMonitor()
{
    const auto* source = inputSource();
    if (!source)
        return;
    m_micRms = display(source->level(Weighting::Z, Meter::Slow) - source->gain());
    m_micPeak = display(source->rawInputPeak());
    m_referenceRms = display(source->referenceLevel() - source->offset());
    m_referencePeak = display(source->referencePeak() - source->offset());
    evaluateLevels();
    emit monitorChanged();
}

void AutoShotStateMachine::evaluateLevels()
{
    m_guidance.clear();
    if ((m_state != LevelSetup && m_state != Running) || m_phaseTimer.elapsed() < m_levelSettleMs) {
        m_levelStatus = LevelUnknown;
        return;
    }
    const auto* source = inputSource();
    if (m_state == LevelSetup && (!source || m_levelFreshSamples < source->sampleRate())) {
        m_levelStatus = LevelUnknown;
        return;
    }
    bool bad = false, warning = false;
    if (m_referenceRms < MIN_REFERENCE_DBFS) {
        bad = true;
        m_guidance << tr("No reference signal: check the loopback cable and the reference channel.");
    }
    if (snr() < MIN_SNR_DB) {
        bad = true;
        m_guidance
            << tr("Signal-to-noise ratio %1 dB is below 10 dB: raise the test level or reduce the background noise.")
                   .arg(decibels(snr()));
    }
    if (m_micRms > INPUT_HIGH_DBFS) {
        warning = true;
        m_guidance
            << tr("Microphone input at %1 dBFS: reduce the hardware input gain or test level for more peak headroom.")
                   .arg(decibels(m_micRms));
    }
    if (m_referenceRms > INPUT_HIGH_DBFS) {
        warning = true;
        m_guidance
            << tr("Reference input at %1 dBFS: reduce its hardware input gain or the test level for more peak headroom.")
                   .arg(decibels(m_referenceRms));
    }
    m_levelStatus = bad ? LevelBad : warning ? LevelWarning : LevelGood;
}

bool AutoShotStateMachine::checkSafety()
{
    if (!sourceValid()) {
        finish(Failed, tr("The input was removed, stopped or reported an error."));
        return false;
    }
    auto* source = inputSource();
    if (!(capture(*source) == m_expected)) {
        finish(Failed, tr("The input settings were changed during the run."));
        return false;
    }
    const bool checkInputPeaks = noiseActive() || m_recheckingNoiseFloor;
    if (!noiseActive() && m_state != Listening && !m_recheckingNoiseFloor)
        return true;

    const float levels[] = {source->level(Weighting::Z, Meter::Slow), source->rawInputPeak(), source->referenceLevel(),
                            source->referencePeak()};
    if (std::any_of(std::begin(levels), std::end(levels), [](float value) { return std::isnan(value); })) {
        finish(Failed, tr("The input delivered invalid (NaN) levels."));
        return false;
    }
    if (!checkInputPeaks)
        return true;

    if (source->rawInputPeak() >= CLIP_DBFS || m_referencePeak >= CLIP_DBFS) {
        if (m_steps[m_step].task == Task::SetLevel) {
            m_targetLevel = std::max(m_targetLevel - CLIP_BACKOFF_DB, MIN_OUTPUT_DBFS);
            mute();
            setStatus(Prompt, tr("Input clipped (peak at or above −1 dBFS), the noise was stopped. Lower the input "
                                 "gain; the test level was reduced to %1 dBFS. Resume when ready.")
                                  .arg(decibels(m_targetLevel)));
        } else {
            finish(Failed,
                   tr("Input clipped (peak at or above −1 dBFS). Lower the input gain or repeat the level check."));
        }
        return false;
    }
    if (m_state == Running && m_phaseTimer.elapsed() > m_levelSettleMs) {
        if (m_referenceRms < MIN_REFERENCE_DBFS) {
            finish(Failed, tr("The reference signal is missing. Check the loopback cable and the reference channel."));
            return false;
        }
        if (snr() < MIN_SNR_DB) {
            finish(Failed, tr("The signal-to-noise ratio dropped to %1 dB (minimum 10 dB).").arg(decibels(snr())));
            return false;
        }
    }
    return true;
}

void AutoShotStateMachine::setStatus(State state, const QString& message)
{
    const bool announce = state != m_state || message != m_message;
    m_state = state;
    m_message = message;
    emit changed();
    if (announce)
        emit announcement(message);
}

void AutoShotStateMachine::finish(State state, const QString& message)
{
    auto text = message;
    m_timer.stop();
    disconnect(m_analysisConnection);
    ++m_generation;
    if (m_restore) {
        requestEnabled(false);
        requestType(m_originalType);
        requestGain(m_originalGain);
        if (auto* source = inputSource()) {
            applyConfig(m_original);
            // Only a completed run keeps the delay it found; otherwise the previous delay returns.
            if (state != Complete && source->delay() != m_original.delay) {
                source->setDelay(m_original.delay);
                text += QLatin1Char('\n') + tr("The previous input delay was restored.");
            }
            source->resetAverage();
        }
        m_restore = false;
    }
    if (m_outputLevel > DISPLAY_FLOOR)
        m_mutedSince.start();
    m_outputLevel = DISPLAY_FLOOR;
    m_levelStatus = LevelUnknown;
    m_guidance.clear();
    m_recheckingNoiseFloor = false;
    m_lockedSource.clear();
    m_decision = Choice::None;
    m_source.reset();
    m_sources.clear();
    m_state = state;
    m_error = state == Failed ? text : QString();
    m_message = text;
    emit changed();
    emit monitorChanged();
    emit announcement(text);
}

Shared::Source AutoShotStateMachine::storeCapture(const QString& label)
{
    auto stored = inputSource()->store();
    if (!stored) {
        finish(Failed, tr("The capture could not be stored."));
        return {};
    }
    stored->setName(QStringLiteral("%1: %2").arg(workflows().at(m_workflow), label));
    stored->setActive(true);
    m_sources->appendItem(stored, true);
    m_captures.append(stored);
    return stored;
}

void AutoShotStateMachine::finishAnalysis(const AutoShotAnalysis::Outcome& outcome)
{
    if (outcome.ok)
        m_result = outcome.text;
    finish(outcome.ok ? Complete : Failed, outcome.text);
}
