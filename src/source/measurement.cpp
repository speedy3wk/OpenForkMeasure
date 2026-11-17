/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include <QFile>
#include <QUrl>
#include <QJsonArray>
#include <QDateTime>
#include <QtMath>
#include <algorithm>
#include <utility>
#include "measurement.h"
#include "common/timelineintervaljson.h"
#include "audio/client.h"
#include "generator/generatorthread.h"
#include "math/notch.h"
#include "math/bandpass.h"
#include "math/lowpassfilter.h"
#include "assessment/assessment.h"

Measurement::Measurement(QObject *parent, bool startActive) : Abstract::Source(parent), Meta::Measurement(),
    m_timer(nullptr), m_timerThread(nullptr),
    m_input(this),
    m_deviceId(audio::Client::defaultInputDeviceId()),
    m_audioStream(nullptr),
    m_settings(nullptr),//TODO: alean and remove
    m_currentMode(Mode::FFT10),
    m_resetDelay(false), m_workingDelay(0), m_delayFinderCounter(0),
    m_estimatedDelay(0),
    m_error(false),
    m_data(65536), m_reference(65536), m_loopBuffer(65536),
    m_enableCalibration(false), m_calibrationLoaded(false), m_calibrationList(), m_calibrationGain()
{
    setName("Measurement");
    setObjectName(name());
    const auto audioClient = audio::Client::getInstance();
    connect(audioClient.get(), &audio::Client::deviceListChanged, this, [this]() {
        noteHardwareInputGainChange(false);
    });
    connect(audioClient.get(), &audio::Client::inputGainChanged, this,
            [this](const audio::DeviceInfo::Id &id, int channel) {
        if (id == m_deviceId && (channel < 0 || channel == static_cast<int>(dataChanel())))
            noteHardwareInputGainChange(true);
    });
    connect(this, &Measurement::dataChanelChanged, this, [this](unsigned int) {
        noteHardwareInputGainChange(true);
    });
    m_hardwareInputGainLastObservedSnapshot = hardwareInputGainStateSnapshot();

    if (m_settings) {
        setMode(        m_settings->reactValue<Measurement, Mode>(              "mode",         this,
                                                                                &Measurement::modeChanged,          mode()));
        setName(        m_settings->reactValue<Measurement, QString>(           "name",         this,
                                                                                &Measurement::nameChanged,          name()).toString());
        setColor(       m_settings->reactValue<Measurement, QColor>(            "color",        this,
                                                                                &Measurement::colorChanged,         color()).value<QColor>());
        setDelay(       m_settings->reactValue<Measurement, int>(      "delay",        this,
                                                                       &Measurement::delayChanged,         delay()).toInt());
        setGain(        m_settings->reactValue<Measurement, float>(             "gain",         this,
                                                                                &Measurement::gainChanged,          gain()).toFloat());
        setAverageType( m_settings->reactValue<Measurement, AverageType>(       "average/type", this,
                                                                                &Measurement::averageTypeChanged,   averageType()));
        setAverage(     m_settings->reactValue<Measurement, unsigned int>(      "average/fifo", this,
                                                                                &Measurement::averageChanged,       average()).toUInt());
        setFiltersFrequency(m_settings->reactValue<Measurement, Filter::Frequency>("average/lpf", this,
                                                                                   &Measurement::filtersFrequencyChanged, filtersFrequency()));
        setWindowFunctionType( m_settings->reactValue<Measurement, WindowFunction::Type>("window",     this,
                                                                                         &Measurement::windowFunctionTypeChanged,    m_windowFunctionType));
        setDataChanel(  m_settings->reactValue<Measurement, unsigned int>(      "route/data",   this,
                                                                                &Measurement::dataChanelChanged,    dataChanel()).toUInt());
        setReferenceChanel(m_settings->reactValue<Measurement, unsigned int>(   "route/reference", this,
                                                                                &Measurement::referenceChanelChanged, referenceChanel()).toUInt());
        setPolarity(    m_settings->reactValue<Measurement, bool>(              "polarity",     this,
                                                                                &Measurement::polarityChanged,      polarity()).toBool());
        selectDevice(   m_settings->reactValue<Measurement, QString>(           "device",       this,
                                                                                &Measurement::deviceNameChanged,        deviceName()).toString());
    }
    setTimeDomainSize(static_cast<unsigned int>(pow(2, 12)));

    updateFftPower();
    m_dataFT.setWindowFunctionType(m_windowFunctionType);
    m_moduleLPFs.resize(frequencyDomainSize());
    m_magnitudeLPFs.resize(frequencyDomainSize());
    m_phaseLPFs.resize(frequencyDomainSize());
    m_meters.resize(frequencyDomainSize());

    m_deconvolution.setSize(timeDomainSize());
    m_deconvolution.setWindowFunctionType(m_windowFunctionType);
    m_delayFinder.setSize(DELAY_FINDER_SIZE);
    m_delayFinder.setWindowFunctionType(m_windowFunctionType);
    m_impulseData.resize(timeDomainSize());
    m_deconvLPFs.resize(timeDomainSize());
    m_deconvAvg.setSize(timeDomainSize());
    m_deconvAvg.reset();
    m_coherence.setDepth(21);//Filter::BesselLPF<float>::ORDER);

    m_timer.setInterval(TIMER_INTERVAL);
    m_timer.moveToThread(&m_timerThread);
    connect(&m_timer, SIGNAL(timeout()), SLOT(transform()), Qt::DirectConnection);
    connect(&m_timerThread, SIGNAL(started()), &m_timer, SLOT(start()), Qt::DirectConnection);
    connect(&m_timerThread, SIGNAL(finished()), &m_timer, SLOT(stop()), Qt::DirectConnection);
    connect(GeneratorThread::getInstance(), &GeneratorThread::sampleOut, this, &Measurement::newSampleFromGenerator,
            Qt::DirectConnection);
    connect(GeneratorThread::getInstance(), &GeneratorThread::enabledChanged, this, &Measurement::resetLoopBuffer,
            Qt::DirectConnection);

    auto refreshDelays = [this]() {
        m_resetDelay = true;
    };
    connect(this, &Measurement::dataChanelChanged, &m_timer, refreshDelays);
    connect(this, &Measurement::referenceChanelChanged, &m_timer, refreshDelays);
    connect(this, &Measurement::deviceIdChanged, &m_timer, refreshDelays);

    connect(this, &Measurement::averageChanged, this, &Measurement::updateAverage);
    connect(this, &Measurement::windowFunctionTypeChanged, this, &Measurement::updateWindowFunction);
    connect(this, &Measurement::filtersFrequencyChanged, this, &Measurement::updateFilterFrequency);
    connect(this, &Measurement::inputFilterChanged, this, &Measurement::applyInputFilters);
    connect(this, &Measurement::levelResponseChanged, this, [this](Meter::Response response) {
        {
            std::lock_guard<std::mutex> guard(m_dataMutex);
            m_levelMeters.setResponse(response);
        }
        emit levelChanged();
        emit referenceLevelChanged();
    }, Qt::DirectConnection);
    const auto resetWeightedLevels = [this]() {
        if (levelResponse() == Meter::Exponential) {
            std::lock_guard<std::mutex> guard(m_dataMutex);
            m_levelMeters.reset();
        }
    };
    connect(this, &Measurement::gainChanged, this, [this]() {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        m_levelMeters.setGain(m_gain);
    }, Qt::DirectConnection);
    m_levelMeters.setGain(m_gain);
    connect(this, &Measurement::dataChanelChanged, this, resetWeightedLevels, Qt::DirectConnection);
    connect(this, &Measurement::referenceChanelChanged, this, resetWeightedLevels, Qt::DirectConnection);
    connect(this, &Measurement::inputFilterChanged, this, resetWeightedLevels, Qt::DirectConnection);
    const auto resetRawInput = [this]() {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        m_levelMeters.resetRawInput();
    };
    connect(this, &Measurement::dataChanelChanged, this, resetRawInput, Qt::DirectConnection);
    connect(this, &Measurement::deviceIdChanged, this, resetRawInput, Qt::DirectConnection);

    m_timerThread.start();
    if (startActive)
        this->setActive(true);
}
Measurement::~Measurement()
{
    // Owners such as SourceList may already be half destroyed; teardown must not notify observers.
    const QSignalBlocker blocker(this);
    if (active())
        setActive(false);
    else
        updateAudio();

    m_timerThread.quit();
    m_timerThread.wait();
}
QJsonObject Measurement::toJSON() const noexcept
{
    auto data = Abstract::Source::toJSON();
    data["delay"]           = static_cast<int>(delay());
    data["gain"]            = gain();
    data["offset"]          = offset();
    const auto location = locationCorrection();
    if (!location.isEmpty())
        data["locationCorrection"] = QJsonObject::fromVariantMap(location);
    data["averageType"]     = averageType();
    data["average"]         = static_cast<int>(average());
    data["filtersFrequency"] = static_cast<int>(filtersFrequency());
    data["window.type"]     = m_windowFunctionType;
    data["dataChanel"]      = static_cast<int>(dataChanel());
    data["referenceChanel"] = static_cast<int>(referenceChanel());
    data["polarity"]        = polarity();
    data["deviceName"]      = deviceName();
    auto inputGainSnapshot = hardwareInputGainStateSnapshot();
    {
        std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
        inputGainSnapshot["revision"] = QString::number(m_hardwareInputGainRevision);
        data["hardwareInputGainSnapshot"] = inputGainSnapshot;
        data["hardwareInputGainCalibrationSnapshot"] = m_hardwareInputGainCalibrationSnapshot;
    }
    data["mode"]            = mode();
    data["inputFilters"]    = static_cast<int>(inputFilter());
    data["levelResponse"]   = static_cast<int>(levelResponse());

    QJsonObject calibration;
    calibration["enabled"] = m_enableCalibration;

    QJsonArray calibrationListJson;
    for (const auto &calibrationPoint : m_calibrationList) {
        QJsonArray calibrationRowJson{};
        calibrationRowJson.append(static_cast<double>(calibrationPoint.frequency));
        calibrationRowJson.append(static_cast<double>(calibrationPoint.gainDb));
        calibrationRowJson.append(static_cast<double>(calibrationPoint.phaseDegrees));
        calibrationListJson.append(calibrationRowJson);
    }
    calibration["list"] = calibrationListJson;


    data["calibration"] = calibration;
    return data;
}
void Measurement::fromJSON(QJsonObject data, const SourceList *list) noexcept
{
    Abstract::Source::fromJSON(data, list);

    auto castUInt = [](const QJsonValue & value, unsigned int defaultValue = 0) {
        return static_cast<unsigned int>(value.toInt(static_cast<int>(defaultValue)));
    };

    setGain(                      data["gain"].toDouble(    gain()));
    setOffset(                    data["offset"].toDouble(  offset()));
    setLocationCorrection(data.value("locationCorrection").toObject().toVariantMap());
    setDelay(            castUInt(data["delay"           ], delay()));
    setAverage(          castUInt(data["average"         ], average()));
    setDataChanel(       castUInt(data["dataChanel"      ], dataChanel()));
    setReferenceChanel(  castUInt(data["referenceChanel" ], referenceChanel()));

    setMode(             data["mode"             ].toInt(mode()));
    setAverageType(      data["averageType"      ].toInt(averageType()));
    setFiltersFrequency( data["filtersFrequency" ].toInt(filtersFrequency()));
    setWindowFunctionType(data["window.type"     ].toInt(m_windowFunctionType));
    setPolarity(         data["polarity"         ].toBool(polarity()));
    selectDevice(        data["deviceName"       ].toString(deviceName()));
    const auto sourceGainSnapshot = data.value("hardwareInputGainSnapshot").toObject();
    bool revisionOk = false;
    const auto savedRevision = sourceGainSnapshot.value("revision").toString().toULongLong(&revisionOk);
    const auto currentGainSnapshot = hardwareInputGainStateSnapshot();
    {
        std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
        if (revisionOk)
            m_hardwareInputGainRevision = savedRevision;
        m_hardwareInputGainCalibrationSnapshot =
            data.value("hardwareInputGainCalibrationSnapshot").toObject();
        m_hardwareInputGainLastObservedSnapshot = currentGainSnapshot;
    }
    emit hardwareInputGainChanged();
    setInputFilter(      data["inputFilters"     ].toInt(inputFilter()));
    setLevelResponse(data.contains("levelResponse") ? data.value("levelResponse").toVariant() :
                     QVariant::fromValue(Meter::RollingWindow));

    QJsonObject calibration = data["calibration"].toObject();
    if (!calibration.isEmpty()) {
        QJsonArray calibrationListJson = calibration["list"].toArray();
        m_calibrationList.clear();
        for (auto calibrationRowRef : calibrationListJson) {
            auto calibrationRowJson = calibrationRowRef.toArray();
            float
            frequency   = static_cast<float>(calibrationRowJson[0].toDouble(0.0)),
            gain        = static_cast<float>(calibrationRowJson[1].toDouble(0.0)),
            phase       = static_cast<float>(calibrationRowJson[2].toDouble(0.0));
            m_calibrationList.append({frequency, gain, phase});
        }

        m_calibrationLoaded = !m_calibrationList.isEmpty();
        emit calibrationLoadedChanged(m_calibrationLoaded);
        applyCalibration();

        setCalibration(calibration["enabled"].toBool());
    }
}

void Measurement::setConfigurationGuard(const std::function<QString()> &guard)
{
    m_configurationGuard = guard;
}

QString Measurement::configurationBlocker() const
{
    return m_configurationGuard ? m_configurationGuard() : QString();
}

bool Measurement::configurationChangeAllowed()
{
    m_configurationError = m_configurationGuard ? m_configurationGuard() : QString();
    emit configurationErrorChanged();
    if (!m_configurationError.isEmpty())
        qWarning().noquote() << "Measurement configuration:" << m_configurationError;
    return m_configurationError.isEmpty();
}

void Measurement::setGain(float gain)
{
    if (qFuzzyCompare(gain, this->gain())) {
        if (!m_configurationError.isEmpty()) {
            m_configurationError.clear();
            emit configurationErrorChanged();
        }
        return;
    }
    if (!std::isfinite(gain) || gain < -90 || gain > 90) {
        m_configurationError = tr("Calibration gain must be finite and between -90 and 90 dB.");
        emit configurationErrorChanged();
        qWarning().noquote() << m_configurationError;
        return;
    }
    if (configurationChangeAllowed()) {
        Meta::Measurement::setGain(gain);
        emit hardwareInputGainChanged();
    }
}

bool Measurement::recordVerifiedHardwareInputGainCalibration(const QJsonObject &verifiedSnapshot, QString &error)
{
    error.clear();
    if (!configurationChangeAllowed()) {
        error = m_configurationError;
        return false;
    }
    const auto currentSnapshot = hardwareInputGainSnapshot();
    QJsonObject calibrationSnapshot;
    QJsonObject previousSnapshot;
    {
        std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
        previousSnapshot = m_hardwareInputGainCalibrationSnapshot;
    }
    if (!buildVerifiedHardwareInputGainCalibrationSnapshot(currentSnapshot, verifiedSnapshot,
            previousSnapshot, calibrationSnapshot, error))
        return false;
    {
        std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
        if (currentSnapshot.value("revision").toString() != QString::number(m_hardwareInputGainRevision) ||
            m_hardwareInputGainCalibrationSnapshot != previousSnapshot) {
            error = tr("The input-gain state changed after the verified calibration capture.");
            return false;
        }
        m_hardwareInputGainCalibrationSnapshot = calibrationSnapshot;
    }
    emit hardwareInputGainChanged();
    return true;
}

void Measurement::restoreHardwareInputGainCalibrationSnapshot(const QJsonObject &snapshot)
{
    {
        std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
        m_hardwareInputGainCalibrationSnapshot = snapshot;
    }
    emit hardwareInputGainChanged();
}

QList<audio::InputGainInfo> Measurement::hardwareInputGainInfos() const
{
    return audio::Client::getInstance()->inputGainInfos(m_deviceId, static_cast<int>(dataChanel()));
}

audio::InputGainInfo Measurement::hardwareInputGainInfo() const
{
    return audio::Client::getInstance()->inputGainInfo(m_deviceId, static_cast<int>(dataChanel()));
}

QJsonArray Measurement::hardwareInputGainControlsSnapshot(const QList<audio::InputGainInfo> &controls)
{
    auto sortedControls = controls;
    std::sort(sortedControls.begin(), sortedControls.end(), [](const auto &left, const auto &right) {
        if (left.shared != right.shared)
            return left.shared < right.shared;
        if (left.channel != right.channel)
            return left.channel < right.channel;
        return left.controlId < right.controlId;
    });

    QJsonArray snapshot;
    for (const auto &info : sortedControls) {
        if (!info.available)
            continue;
        snapshot.append(QJsonObject{
            {"controlId", info.controlId},
            {"controlType", info.controlType},
            {"hardwareProven", info.hardwareProven},
            {"shared", info.shared},
            {"channel", info.channel},
            {"settable", info.settable && info.hardwareProven && !info.shared && info.channel >= 0},
            {"backendSettable", info.settable},
            {"observable", info.observable},
            {"minimumDb", info.minimumDb},
            {"maximumDb", info.maximumDb},
            {"valueDb", info.valueDb}
        });
    }
    return snapshot;
}

bool Measurement::buildVerifiedHardwareInputGainCalibrationSnapshot(
    const QJsonObject &currentSnapshot, const QJsonObject &verifiedSnapshot,
    const QJsonObject &previousSnapshot, QJsonObject &calibrationSnapshot, QString &error)
{
    error.clear();
    calibrationSnapshot = {};
    if (verifiedSnapshot.isEmpty() || currentSnapshot != verifiedSnapshot) {
        error = Measurement::tr("The input-gain state changed after the verified calibration capture.");
        return false;
    }

    const bool currentAvailable = currentSnapshot.value("available").toBool();
    if (!currentAvailable) {
        calibrationSnapshot = previousSnapshot;
        return true;
    }

    if (!currentSnapshot.value("observable").toBool()) {
        calibrationSnapshot = previousSnapshot;
        return true;
    }

    if (currentSnapshot.value("deviceKey").toString().isEmpty() ||
        !currentSnapshot.value("controls").isArray() ||
        currentSnapshot.value("controls").toArray().isEmpty()) {
        error = Measurement::tr("The current input control cannot be verified for calibration.");
        return false;
    }
    calibrationSnapshot = currentSnapshot;
    return true;
}

QJsonObject Measurement::hardwareInputGainStateSnapshot() const
{
    const auto client = audio::Client::getInstance();
    const auto info = hardwareInputGainInfo();
    auto controls = hardwareInputGainInfos();
    if (controls.isEmpty() && info.available)
        controls.append(info);
    const auto controlSnapshot = hardwareInputGainControlsSnapshot(controls);
    const auto available = info.available || !controlSnapshot.isEmpty();
    const auto observable = !controlSnapshot.isEmpty() &&
        std::all_of(controls.cbegin(), controls.cend(), [](const auto &control) {
            return !control.available || control.observable;
        });
    const auto sharedControlAvailable = std::any_of(controls.cbegin(), controls.cend(), [](const auto &control) {
        return control.available && control.shared;
    });
    const auto settable = info.available && info.settable && info.hardwareProven &&
        !info.shared && info.channel == static_cast<int>(dataChanel());
    return {
        {"available", available},
        {"settable", settable},
        {"observable", observable},
        {"shared", info.shared},
        {"sharedControlAvailable", sharedControlAvailable},
        {"hardwareProven", info.available && info.hardwareProven},
        {"channel", info.channel},
        {"controlType", info.controlType},
        {"minimumDb", info.minimumDb},
        {"maximumDb", info.maximumDb},
        {"valueDb", info.valueDb},
        {"controlId", info.controlId},
        {"deviceKey", client->inputDeviceKey(m_deviceId)},
        {"controls", controlSnapshot}
    };
}

QJsonObject Measurement::hardwareInputGainSnapshot() const
{
    auto snapshot = hardwareInputGainStateSnapshot();
    std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
    snapshot["revision"] = QString::number(m_hardwareInputGainRevision);
    return snapshot;
}

void Measurement::noteHardwareInputGainChange(bool observedChange)
{
    const auto currentSnapshot = hardwareInputGainStateSnapshot();
    {
        std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
        if (observedChange || currentSnapshot != m_hardwareInputGainLastObservedSnapshot) {
            ++m_hardwareInputGainRevision;
            m_hardwareInputGainLastObservedSnapshot = currentSnapshot;
        }
    }
    emit hardwareInputGainChanged();
}

bool Measurement::hardwareInputGainAvailable() const
{
    return hardwareInputGainStateSnapshot().value("available").toBool();
}

bool Measurement::hardwareInputGainObservable() const
{
    return hardwareInputGainStateSnapshot().value("observable").toBool();
}

bool Measurement::hardwareInputGainSettable() const
{
    return hardwareInputGainStateSnapshot().value("settable").toBool();
}

bool Measurement::hardwareInputGainShared() const { return hardwareInputGainInfo().shared; }
bool Measurement::hardwareInputGainHardwareProven() const { return hardwareInputGainInfo().hardwareProven; }
bool Measurement::hardwareInputGainSharedControlAvailable() const
{
    return hardwareInputGainStateSnapshot().value("sharedControlAvailable").toBool();
}

bool Measurement::hardwareInputGainCalibrationValid() const
{
    const auto currentSnapshot = hardwareInputGainStateSnapshot();
    const auto currentAvailable = currentSnapshot.value("available").toBool();
    QJsonObject calibratedSnapshot;
    quint64 revision;
    {
        std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
        calibratedSnapshot = m_hardwareInputGainCalibrationSnapshot;
        revision = m_hardwareInputGainRevision;
    }
    const auto calibratedAvailable = calibratedSnapshot.value("available").toBool();
    if (!currentAvailable && !calibratedAvailable)
        return true;
    if (!currentAvailable || !calibratedAvailable || !currentSnapshot.value("observable").toBool() ||
        currentSnapshot.value("deviceKey").toString().isEmpty())
        return false;
    const auto calibrationRevision = calibratedSnapshot.value("revision").toString();
    if (calibrationRevision.isEmpty() || calibrationRevision != QString::number(revision))
        return false;
    calibratedSnapshot.remove("revision");
    return currentSnapshot == calibratedSnapshot;
}

qulonglong Measurement::hardwareInputGainRevision() const
{
    std::lock_guard<std::mutex> guard(m_hardwareInputGainMutex);
    return static_cast<qulonglong>(m_hardwareInputGainRevision);
}

int Measurement::hardwareInputGainChannel() const { return hardwareInputGainInfo().channel; }
double Measurement::hardwareInputGainMinimumDb() const { return hardwareInputGainInfo().minimumDb; }
double Measurement::hardwareInputGainMaximumDb() const { return hardwareInputGainInfo().maximumDb; }
double Measurement::hardwareInputGainDb() const { return hardwareInputGainInfo().valueDb; }

QVariantMap Measurement::hardwareInputGain() const
{
    return hardwareInputGainStateSnapshot().toVariantMap();
}

void Measurement::setHardwareInputGainDb(double valueDb)
{
    if (!configurationChangeAllowed())
        return;
    if (m_hardwareInputGainGuard) {
        const auto error = m_hardwareInputGainGuard(hardwareInputGainInfo());
        if (!error.isEmpty()) {
            m_configurationError = error;
            emit configurationErrorChanged();
            qWarning().noquote() << "Measurement input gain:" << error;
            return;
        }
    }
    QString error;
    if (!audio::Client::getInstance()->setInputGain(m_deviceId, static_cast<int>(dataChanel()),
                                                     valueDb, error)) {
        m_configurationError = error;
        emit configurationErrorChanged();
        qWarning().noquote() << "Measurement input gain:" << error;
        return;
    }
    m_configurationError.clear();
    emit configurationErrorChanged();
    noteHardwareInputGainChange(true);
}

void Measurement::setHardwareInputGainGuard(
    const std::function<QString(const audio::InputGainInfo &)> &guard)
{
    m_hardwareInputGainGuard = guard;
}

QVariantMap Measurement::locationCorrection() const
{
    std::lock_guard<std::mutex> guard(m_locationMutex);
    return m_locationCorrection;
}

void Measurement::setLocationCorrection(const QVariantMap &location)
{
    applyLocationCorrection(location);
}

bool Measurement::applyLocationCorrection(const QVariantMap &location)
{
    if (location == locationCorrection()) {
        if (!m_configurationError.isEmpty()) {
            m_configurationError.clear();
            emit configurationErrorChanged();
        }
        return true;
    }
    if (!configurationChangeAllowed())
        return false;
    const auto problem = location.isEmpty() ? QString() :
        soundlevel::Assessment::validateAudienceLocation(QJsonObject::fromVariantMap(location));
    if (!problem.isEmpty()) {
        m_configurationError = problem;
        emit configurationErrorChanged();
        qWarning().noquote() << "Measurement location correction:" << problem;
        return false;
    }
    {
        std::lock_guard<std::mutex> guard(m_locationMutex);
        m_locationCorrection = location;
    }
    const bool enabled = location.value("enabled", true).toBool();
    setSplCorrections(enabled ? location.value("correctionADb").toFloat() : 0,
                      enabled ? location.value("correctionCDb").toFloat() : 0);
    emit locationCorrectionChanged();
    emit levelChanged();
    return true;
}

float Measurement::level(const Weighting::Curve curve, const Meter::Time time) const
{
    if (m_levelMeters.m_meters.find({curve, time}) == m_levelMeters.m_meters.end()) {
        Q_ASSERT(false);
        return 0;
    }
    return m_levelMeters.m_meters.at({curve, time}).dB();
}

float Measurement::peak(const Weighting::Curve curve, const Meter::Time time) const
{
    if (m_levelMeters.m_meters.find({curve, time}) == m_levelMeters.m_meters.end()) {
        Q_ASSERT(false);
        return 0;
    }
    return m_levelMeters.m_meters.at({curve, time}).peakdB();
}
float Measurement::referenceLevel() const
{
    return m_levelMeters.m_reference.dB();
}
float Measurement::sampleLeq(Weighting::Curve curve, const QString &time) const
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    const auto it = m_levelMeters.m_leq.find(curve);
    return levelResponse() == Meter::Exponential && it != m_levelMeters.m_leq.end() ?
        it->second.sampleValue(time) : std::numeric_limits<float>::quiet_NaN();
}
math::Leq::LiveValue Measurement::liveLeq(Weighting::Curve curve, const QString &time) const
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    const auto it = m_levelMeters.m_leq.find(curve);
    return active() && levelResponse() == Meter::Exponential && it != m_levelMeters.m_leq.end() ?
        it->second.livePreview(time) : math::Leq::LiveValue{};
}

math::Leq::LiveValue Measurement::liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    const auto it = m_levelMeters.m_leq.find(curve);
    return active() && levelResponse() == Meter::Exponential && it != m_levelMeters.m_leq.end() ?
        it->second.liveWindow(minutes) : math::Leq::LiveValue{};
}

std::shared_ptr<const soundlevel::EnergyTimeline> Measurement::timelineSnapshot() const
{
    return std::atomic_load_explicit(&m_timelineSnapshot, std::memory_order_acquire);
}

void Measurement::publishTimelineLocked()
{
    const auto rate = sampleRate();
    const auto aTimeline = m_levelMeters.m_leq.find(Weighting::A);
    static const std::deque<soundlevel::EnergyInterval> empty;
    const auto &intervals = aTimeline == m_levelMeters.m_leq.end()
        ? empty : aTimeline->second.sampleTimeline();
    const auto previous = timelineSnapshot();
    const bool changed = m_publishedTimelineGeneration != m_levelMeters.m_timelineGeneration ||
        previous->sampleRate != rate ||
        previous->intervals.empty() != intervals.empty() ||
        (!intervals.empty() && !previous->intervals.empty() &&
         (previous->intervals.back().firstSample != intervals.back().firstSample ||
          previous->intervals.back().sampleCount != intervals.back().sampleCount));
    if (changed) {
        auto next = std::make_shared<soundlevel::EnergyTimeline>();
        next->sampleRate = rate;
        next->intervals = sampleTimelineLocked();
        std::atomic_store_explicit(&m_timelineSnapshot,
            std::shared_ptr<const soundlevel::EnergyTimeline>(std::move(next)), std::memory_order_release);
        m_publishedTimelineGeneration = m_levelMeters.m_timelineGeneration;
    }
}

std::deque<soundlevel::EnergyInterval> Measurement::sampleTimelineLocked() const
{
    const auto it = m_levelMeters.m_leq.find(Weighting::A);
    if (it == m_levelMeters.m_leq.end())
        return {};

    auto result = it->second.sampleTimeline();
    for (auto &interval : result) {
        interval.a.available = interval.invalidSampleCount == 0 && interval.sampleCount != 0 &&
            std::isfinite(interval.sumSquaredFullScale);
        interval.a.sumSquaredFullScale = interval.sumSquaredFullScale;
    }

    const auto c = m_levelMeters.m_leq.find(Weighting::C);
    if (c != m_levelMeters.m_leq.end()) {
        const auto &cTimeline = c->second.sampleTimeline();
        auto cInterval = cTimeline.cbegin();
        for (auto &interval : result) {
            while (cInterval != cTimeline.cend() && cInterval->firstSample < interval.firstSample)
                ++cInterval;
            if (cInterval == cTimeline.cend() || cInterval->firstSample != interval.firstSample ||
                cInterval->sampleCount != interval.sampleCount)
                continue;
            interval.c.available = cInterval->invalidSampleCount == 0 && cInterval->sampleCount != 0 &&
                std::isfinite(cInterval->sumSquaredFullScale);
            interval.c.sumSquaredFullScale = cInterval->sumSquaredFullScale;
        }
    }
    return result;
}

QVariantMap Measurement::liveMeasurement() const
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    const auto a = m_levelMeters.m_leq.find(Weighting::A);
    const auto c = m_levelMeters.m_leq.find(Weighting::C);
    if (!active() || m_error || levelResponse() != Meter::Exponential ||
        a == m_levelMeters.m_leq.end() || c == m_levelMeters.m_leq.end())
        return {{"available", false}, {"reason", tr("Observe an active Measurement with exponential Fast/Slow.")}};
    const auto db = [](double value) -> QVariant {
        if (value == -std::numeric_limits<double>::infinity())
            return QString("-inf");
        return std::isfinite(value) ? QVariant(value + math::Calibration::splOffsetDb) : QVariant();
    };
    const auto live = a->second.livePreview("  1 min");
    const auto history = sampleTimelineLocked();
    QVariantList timeline;
    const auto count = history.size();
    const auto stride = std::max<std::size_t>(1, (count + 359) / 360);
    for (std::size_t begin = 0; begin < count;) {
        auto end = begin;
        double sumA = 0, sumC = 0;
        quint64 invalidSamples = 0;
        bool valid = true;
        while (end < count && end - begin < stride) {
            const auto &interval = history[end];
            if (end > begin &&
                (interval.firstSample != history[end - 1].firstSample + history[end - 1].sampleCount ||
                 (interval.quality & soundlevel::EnergyInterval::GapBefore) != 0))
                break;
            valid &= interval.a.available && interval.c.available;
            sumA += interval.a.sumSquaredFullScale;
            sumC += interval.c.sumSquaredFullScale;
            invalidSamples += interval.invalidSampleCount;
            ++end;
        }
        const auto &first = history[begin];
        const auto &last = history[end - 1];
        const auto samplesPerSecond = std::max(1u, sampleRate());
        const auto gapBefore = begin > 0 &&
            (first.firstSample != history[begin - 1].firstSample + history[begin - 1].sampleCount ||
             (first.quality & soundlevel::EnergyInterval::GapBefore) != 0);
        soundlevel::EnergyInterval bucket;
        bucket.firstSample = first.firstSample;
        bucket.sampleCount = last.firstSample + last.sampleCount - first.firstSample;
        bucket.a.available = valid;
        bucket.a.sumSquaredFullScale = sumA;
        bucket.c.available = valid;
        bucket.c.sumSquaredFullScale = sumC;
        bucket.invalidSampleCount = invalidSamples;
        bucket.utcStartMs = first.utcStartMs;
        bucket.quality = gapBefore ? soundlevel::EnergyInterval::GapBefore : 0;
        timeline.append(soundlevel::timelineIntervalToJson(bucket, samplesPerSecond).toVariantMap());
        if (timeline.size() > 360)
            timeline.removeFirst();
        begin = end;
    }
    return {{"available", true}, {"observation", true}, {"sourceId", uuid().toString(QUuid::WithoutBraces)},
        {"audienceLocation", locationCorrection()},
        {"sourceName", name()}, {"updatedUtc", live.sampleUtcMs > 0 ?
            QDateTime::fromMSecsSinceEpoch(live.sampleUtcMs, QTimeZone::UTC).toString(Qt::ISODateWithMs) : QString()},
        {"leqADb", db(a->second.sampleValue("  1 min"))}, {"shortLeqADb", db(a->second.sampleValue("  1 min"))},
        {"fastADb", db(level(Weighting::A, Meter::Fast))}, {"slowADb", db(level(Weighting::A, Meter::Slow))},
        {"fastCDb", db(level(Weighting::C, Meter::Fast))}, {"slowCDb", db(level(Weighting::C, Meter::Slow))},
        {"shortLeqWindowMinutes", 1},
        {"sampleRate", sampleRate()}, {"timeline", timeline}};
}
float Measurement::measurementPeak() const
{
    return m_levelMeters.m_meters.at({Weighting::Z, Meter::Slow}).peakdB();
}
float Measurement::rawInputPeak() const
{
    return m_levelMeters.m_rawInputPeak.peakdB();
}
float Measurement::referencePeak() const
{
    return m_levelMeters.m_reference.peakdB();
}
//this calls from timer thread
//should be called while mutex locked
void Measurement::updateFftPower()
{
    if (Q_LIKELY(m_mode == m_currentMode)) return;
    m_currentMode = m_mode;

    switch (m_currentMode) {
    case Mode::LFT:
        m_dataFT.setType(FourierTransform::Log);
        setTimeDomainSize(pow(2, m_FFTsizes.at(FFT12)));
        break;

    default:
        m_dataFT.setSize(pow(2, m_FFTsizes.at(m_currentMode)));
        m_dataFT.setType(FourierTransform::Fast);

        setTimeDomainSize(pow(2, m_FFTsizes.at(m_currentMode)));
    }
    m_dataFT.setSampleRate(sampleRate());
    m_dataFT.prepare();
    calculateDataLength();

    m_moduleAvg.setSize(frequencyDomainSize());
    m_magnitudeAvg.setSize(frequencyDomainSize());
    m_pahseAvg.setSize(frequencyDomainSize());
    m_coherence.setSize(frequencyDomainSize());

    m_moduleLPFs.resize(frequencyDomainSize());
    m_magnitudeLPFs.resize(frequencyDomainSize());
    m_phaseLPFs.resize(frequencyDomainSize());
    m_meters.resize(frequencyDomainSize());

    // Deconvolution:
    m_deconvolution.setSize(timeDomainSize());
    m_deconvLPFs.resize(timeDomainSize());
    m_deconvAvg.setSize(timeDomainSize());
    m_deconvAvg.reset();

    // Reallocated filters start at the BesselLPF default frequency.
    applyFilterFrequency();
}
void Measurement::updateFilterFrequency()
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    applyFilterFrequency();
}
void Measurement::applyFilterFrequency()
{
    auto setFrequency = [&m_filtersFrequency = m_filtersFrequency](Filter::BesselLPF<float> *f) {
        f->setFrequency(m_filtersFrequency);
    };

    m_moduleLPFs.each(setFrequency);
    m_magnitudeLPFs.each(setFrequency);
    m_deconvLPFs.each(setFrequency);
    m_phaseLPFs.each([&m_filtersFrequency = m_filtersFrequency](Filter::BesselLPF<Complex> *f) {
        f->setFrequency(m_filtersFrequency);
    });
}

void Measurement::applyInputFilters()
{
    switch (m_inputFilter) {
    case InputFilter::A:
        std::atomic_store(&m_inputFilters.first,  std::shared_ptr<math::Filter>(new Weighting(Weighting::Curve::A,
                                                                                              sampleRate())));
        std::atomic_store(&m_inputFilters.second, std::shared_ptr<math::Filter>(new Weighting(Weighting::Curve::A,
                                                                                              sampleRate())));
        break;
    case InputFilter::C:
        std::atomic_store(&m_inputFilters.first,  std::shared_ptr<math::Filter>(new Weighting(Weighting::Curve::C,
                                                                                              sampleRate())));
        std::atomic_store(&m_inputFilters.second, std::shared_ptr<math::Filter>(new Weighting(Weighting::Curve::C,
                                                                                              sampleRate())));
        break;
    case InputFilter::Notch: {
        auto q = 3.f;// AES17-1998 says: 1 to 5
        std::atomic_store(&m_inputFilters.first,  std::shared_ptr<math::Filter>(new math::Notch(1000, q, sampleRate())));
        std::atomic_store(&m_inputFilters.second, std::shared_ptr<math::Filter>(new math::Notch(1000, q, sampleRate())));
        break;
    }
    case InputFilter::BP100: {
        auto q = 5.f;
        std::atomic_store(&m_inputFilters.first,  std::shared_ptr<math::Filter>(new math::BandPass(100, q, sampleRate())));
        std::atomic_store(&m_inputFilters.second, std::shared_ptr<math::Filter>(new math::BandPass(100, q, sampleRate())));
    }
    break;
    case InputFilter::LP200: {
        auto q = 0.5f;
        std::atomic_store(&m_inputFilters.first,  std::shared_ptr<math::Filter>(new math::LowPassFilter(200, q, sampleRate())));
        std::atomic_store(&m_inputFilters.second, std::shared_ptr<math::Filter>(new math::LowPassFilter(200, q, sampleRate())));
    }
    break;
    case InputFilter::Z:
        std::atomic_store(&m_inputFilters.first, std::shared_ptr<math::Filter>());
        std::atomic_store(&m_inputFilters.second, std::shared_ptr<math::Filter>());
        break;
    }

    if (m_inputFilter == InputFilter::Notch) {
        std::atomic_store(&m_levelMeters.m_filter, std::shared_ptr<math::Filter>(new math::Notch(1000, 3.f, sampleRate())));
    } else {
        std::atomic_store(&m_levelMeters.m_filter, std::shared_ptr<math::Filter>());
    }
}

void Measurement::onSampleRateChanged()
{
    bool changed;
    unsigned int rate;
    {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        changed = updateAudioFormatLocked();
        rate = sampleRate();
    }
    if (changed)
        emit sampleRateChanged(rate);
}

bool Measurement::updateAudioFormatLocked()
{
    if (m_audioStream) {
        const bool changed = setSampleRateWithoutNotification(m_audioStream->format().sampleRate);
        m_dataFT.setSampleRate(sampleRate());
        m_dataFT.prepare();
        m_levelMeters.setSampleRate(sampleRate());
        calculateDataLength();
        applyFilterFrequency();
        applyInputFilters();
        return changed;
    }
    return false;
}
audio::DeviceInfo::Id Measurement::deviceId() const
{
    return m_deviceId;
}
void Measurement::setDeviceId(const audio::DeviceInfo::Id &deviceId)
{
    if (!deviceId.isNull() && deviceId != m_deviceId) {
        m_error = false;
        emit errorChanged(m_error);
        m_deviceId = deviceId;
        emit deviceIdChanged(m_deviceId);
        noteHardwareInputGainChange(true);
        updateAudio();
    }
}
QString Measurement::deviceName() const
{
    return audio::Client::getInstance()->deviceName(m_deviceId);
}
void Measurement::selectDevice(const QString &name)
{
    auto id = audio::Client::getInstance()->deviceIdByName(name, audio::Plugin::Direction::Input);
    setDeviceId(id);
}

void Measurement::applyAutoGain(const float reference)
{
    QString error;
    double adjustedGain = 0;
    {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        const auto settlingSeconds = levelResponse() == Meter::Exponential ? 5u : 1u;
        if (!active() || m_error || !m_audioStream ||
            dataChanel() >= m_audioStream->format().channelCount ||
            !m_levelMeters.m_inputUpdated.isValid() || m_levelMeters.m_inputUpdated.elapsed() > 2000 ||
            m_levelMeters.m_rawInputSamples < quint64(sampleRate()) * settlingSeconds) {
            error = tr("Wait for fresh microphone input to settle before the quick SPL calibration.");
        } else if (!m_levelMeters.m_rawInputPeak.valid() ||
                   m_levelMeters.m_rawInputPeak.peakdB() >= -1 ||
                   !std::isfinite(m_levelMeters.m_rawInputPeak.dB()) || !std::isfinite(reference)) {
            error = tr("Quick SPL calibration requires a finite, unclipped calibrator signal.");
        } else {
            adjustedGain = reference - m_levelMeters.m_rawInputPeak.dB();
        }
    }
    if (!error.isEmpty()) {
        m_configurationError = error;
        emit configurationErrorChanged();
        qWarning().noquote() << error;
        return;
    }
    setGain(adjustedGain);
}

void Measurement::calculateDataLength()
{
    auto frequencyList = m_dataFT.getFrequencies();
    setFrequencyDomainSize(static_cast<unsigned int>(frequencyList.size()));
    unsigned int i = 0;
    for (auto frequency : frequencyList) {
        m_ftdata[i++].frequency = frequency;
    }
    applyCalibration();
}
void Measurement::setActive(bool newActive)
{
    {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        if (newActive == active())
            return;
        m_error = false;
        setActiveWithoutNotification(newActive);
        m_levelMeters.reset();
        publishTimelineLocked();
        m_loopBuffer.reset();
    }

    emit activeChanged();
    emit errorChanged(m_error);
    updateAudio();
    emit levelChanged();
    emit referenceLevelChanged();
}
void Measurement::setError()
{
    bool wasActive;
    {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        m_error = true;
        wasActive = setActiveWithoutNotification(false);
        m_levelMeters.reset();
        publishTimelineLocked();
    }
    if (wasActive)
        emit activeChanged();
    updateAudio();
    emit errorChanged(m_error);
    emit levelChanged();
    emit referenceLevelChanged();
}
void Measurement::newSampleFromGenerator(float sample)
{
    m_loopBuffer.write(sample);
}
void Measurement::resetLoopBuffer()
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    m_loopBuffer.reset();
}
//this calls from timer thread
void Measurement::updateDelay()
{
    if (m_resetDelay) {
        m_workingDelay = 0;
        m_reference.reset();
        m_data.reset();
        m_resetDelay = false;
    }
    if (m_workingDelay != m_delay) {
        long delta = static_cast<long>(m_workingDelay) - static_cast<long>(m_delay);
        m_workingDelay = m_delay;
        bool direction = std::signbit(static_cast<double>(delta));
        delta = std::abs(delta);
        for (long i = 0; i != delta; ++i) {
            if (direction) {
                m_reference.write(0.f);
            } else {
                m_data.write(0.f);
            }
        }
    }
}
void Measurement::updateAverage()
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    m_deconvAvg.setDepth(m_average);
    m_moduleAvg.setDepth(m_average);
    m_magnitudeAvg.setDepth(m_average);
    m_pahseAvg.setDepth(m_average);
}

void Measurement::updateWindowFunction()
{
    m_dataFT.setWindowFunctionType(m_windowFunctionType);
    m_deconvolution.setWindowFunctionType(m_windowFunctionType);
    m_delayFinder.setWindowFunctionType(m_windowFunctionType);
    {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        m_dataFT.prepare();
    }
}
void Measurement::writeData(const char *data, qint64 len)
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    auto *audioStream = m_audioStream;
    if (!audioStream || !active()) {
        return;
    }
    if (!data || len <= 0 || audioStream->format().channelCount == 0 ||
        quint64(len) % (quint64(audioStream->format().channelCount) * sizeof(float)) != 0) {
        qWarning() << "Ignoring malformed Measurement input: expected complete interleaved Float32 frames.";
        if (levelResponse() == Meter::Exponential)
            m_levelMeters.reset();
        else
            m_levelMeters.resetRawInput();
        return;
    }
    if (m_levelMeters.m_inputUpdated.isValid() && m_levelMeters.m_inputUpdated.elapsed() > 2000)
        m_levelMeters.resetRawInput();
    float sample;
    auto totalChanels = audioStream->format().channelCount;
    unsigned int currentChanel = 0;
    bool forceRef = referenceChanel() >= totalChanels;
    bool forceData = dataChanel() >= totalChanels;
    float loopSample = 0;
    bool loopAvailable = m_loopBuffer.collected() >= audioStream->depth() * len / (totalChanels * sizeof(float));
    qint64 offset = 0;
    for (auto it = data; offset < len; ) {
        if (currentChanel == 0) {
            loopSample = loopAvailable ? m_loopBuffer.read() : 0;
        }

        if (currentChanel == dataChanel()) {
            memcpy(&sample, it, sizeof(float));
            m_data.write(m_polarity ? -m_gain *sample : sample * m_gain);
            m_levelMeters.addRawInput(sample);
            m_levelMeters.add(sample * m_levelMeters.m_gain);
        }

        if (currentChanel == referenceChanel()) {
            memcpy(&sample, it, sizeof(float));
            m_reference.write(sample * m_offset);
            m_levelMeters.addToReference(sample * m_offset);
        }
        ++currentChanel;
        if (currentChanel >= totalChanels) {
            if (forceRef) {
                m_reference.write(loopSample * m_offset);
                m_levelMeters.addToReference(loopSample * m_offset);
            }
            if (forceData) {
                m_data.write(loopSample * m_gain);
                m_levelMeters.addRawInput(loopSample);
                m_levelMeters.add(loopSample * m_levelMeters.m_gain);
            }
            currentChanel = 0;
        }
        it += 4;
        offset += 4;
    }
    m_levelMeters.m_inputUpdated.restart();
}
void Measurement::transform()
{
    lock();
    if (!active() || m_error) {
        unlock();
        return;
    }

    updateFftPower();
    updateDelay();

    float d, r;
    auto filterM = m_inputFilters.first;
    auto filterR = m_inputFilters.second;

    quint64 freshSamples = 0;
    bool delayFinderUpdated = false;
    while (m_data.collected() > 0 && m_reference.collected() > 0) {
        ++freshSamples;
        d = m_data.read();
        r = m_reference.read();

        if (filterM) {
            d = filterM->operator()(d);
        }
        if (filterR) {
            r = filterR->operator()(r);
        }

        m_dataFT.add(d, r);
        m_deconvolution.add(d, r);
        m_delayFinder.add(d, r);
    }
    m_dataFT.transform();
    m_deconvolution.transform(&m_dataFT);
    if ((++m_delayFinderCounter % 25) == 0) {
        m_delayFinder.transform(nullptr);
        m_delayFinderCounter = 0;
        delayFinderUpdated = true;
    }
    averaging();
    const auto sampleRate = this->sampleRate();
    const auto delayFinderSize = static_cast<long>(m_delayFinder.size());
    const auto estimatedDelta = m_estimatedDelay > delayFinderSize / 2 ?
                                    m_estimatedDelay - delayFinderSize :
                                    m_estimatedDelay;
    const auto estimated = estimatedDelta + static_cast<long>(m_workingDelay);
    publishTimelineLocked();
    unlock();
    emit readyRead();
    if (freshSamples)
        emit analysisUpdated(freshSamples, delayFinderUpdated, estimated, estimatedDelta, sampleRate);
    emit levelChanged();
    emit referenceLevelChanged();
}
void Measurement::averaging()
{
    Complex p;
    int j;
    for (unsigned int i = 0; i < frequencyDomainSize() ; i++) {

        j = static_cast<int>(i);
        float calibratedA = M_SQRT2 * m_dataFT.af(i).abs();
        float calibratedB = M_SQRT2 * m_dataFT.bf(i).abs();
        //TODO: think and do
        //if (calibratedA < someThresholdInDb ) continue;

        if (m_enableCalibration && m_calibrationGain.size() > j) {
            calibratedA /= m_calibrationGain[j];
        }
        if (m_enableCalibration && m_calibrationGain.size() > j && !qFuzzyCompare(m_calibrationPhase[j], 0)) {
            p.polar(m_dataFT.bf(i).arg() - m_dataFT.af(i).arg() - m_calibrationPhase[j]);
        } else {
            p.polar(m_dataFT.bf(i), m_dataFT.af(i));
        }

        float magnitude = calibratedA / calibratedB;
        if (!std::isfinite(magnitude)) {
            magnitude = 0.f;
        }

        switch (averageType()) {
        case AverageType::Off:
            m_ftdata[i].magnitude = magnitude;
            m_ftdata[i].module    = calibratedA;
            m_ftdata[i].phase     = p;
            break;

        case AverageType::LPF:
            m_ftdata[i].magnitude = m_magnitudeLPFs[i](magnitude);
            m_ftdata[i].module    = m_moduleLPFs[i](calibratedA);
            m_ftdata[i].phase     = m_phaseLPFs[i](p);
            break;

        case AverageType::FIFO:
            m_magnitudeAvg.append(i, magnitude );
            m_moduleAvg.append(i,    calibratedA );
            m_pahseAvg.append(i,     p);

            m_ftdata[i].magnitude = m_magnitudeAvg.value(i);
            m_ftdata[i].module    = m_moduleAvg.value(i);
            m_ftdata[i].phase     = m_pahseAvg.value(i);
            break;
        }

        m_meters[i].add(calibratedA);
        m_ftdata[i].peakSquared = m_meters[i].peakSquared();
        m_ftdata[i].meanSquared = m_meters[i].value();
    }
    m_coherence.calculate(m_ftdata.data(), &m_dataFT);

    int t = 0;
    float kt = 1000.f / sampleRate();
    for (unsigned int i = 0, j = timeDomainSize() / 2 - 1; i < timeDomainSize(); i++, j++, t++) {

        if (t > static_cast<int>(timeDomainSize() / 2)) {
            t -= static_cast<int>(timeDomainSize());
            j -= timeDomainSize();
        }

        switch (averageType()) {
        case AverageType::Off:
            m_impulseData[j].value.real = m_deconvolution.get(i);
            break;
        case AverageType::LPF:
            m_impulseData[j].value.real = m_deconvLPFs[i](m_deconvolution.get(i));
            break;
        case AverageType::FIFO:
            m_deconvAvg.append(i, m_deconvolution.get(i));
            m_impulseData[j].value.real = m_deconvAvg.value(i);
            break;
        }
        m_impulseData[j].time  = t * kt;//ms
    }
    if (const auto maxIndex = static_cast<long>(m_delayFinder.maxIndex()); m_estimatedDelay != maxIndex) {
        m_estimatedDelay = maxIndex;
        emit estimatedChanged();
    }
}
Shared::Source Measurement::store()
{
    auto store = std::make_shared<Stored>();
    store->build( *this );
    store->setSampleRate(sampleRate());
    store->autoName(name());

    QString avg;
    switch (m_averageType) {
    case Off:
        avg = "none";
        break;
    case LPF:
        avg = "LPF ";
        switch (m_filtersFrequency) {
        case Filter::Frequency::FourthHz:
            ;
            avg += "0.25 Hz";
            break;
        case Filter::Frequency::HalfHz:
            ;
            avg += "0.5 Hz";
            break;
        case Filter::Frequency::OneHz:
            ;
            avg += "1 Hz";
            break;
        }
        break;
    case FIFO:
        avg = "FIFO " + QString::number(m_average);
        break;
    }
    QString modeNote;
    switch (mode()) {
    case LFT:
        modeNote = "FT log time window";
        break;
    default:
        modeNote = "FFT power " + modeName();
    }
    store->setNotes(
        modeNote + "\t" +
        "delay: " + QString("%1").arg(1000.0 * delay() / sampleRate(), 0, 'f', 2) + "ms " +
        "gain: " + QString("%1").arg(gain(), 0, 'f', 2) + "dB " +
        "offset: " + QString("%1").arg(offset(), 0, 'f', 2) + "dB \n" +
        deviceName() + " " +
        QString::number(sampleRate() / 1000.f, 'f', 1) + "kHz " +
        QString(" R: %1").arg(referenceChanel() + 1) +
        QString(" M: %1").arg(dataChanel() + 1) +
        (polarity() ? " polarity inversed" : "") +
        (calibration() ? " calibrated" : "") + " \n" +
        "Window: " + WindowFunction::name(m_windowFunctionType) + "\t" +
        "Average: " + avg + "\n" +
        "Date: " + QDateTime::currentDateTime().toString()

    );

    return { store };
}
Shared::Source Measurement::clone() const
{
    auto cloned = std::make_shared<Measurement>();

    cloned->setActive(false);
    cloned->setMode(mode());
    cloned->setAverageType(averageType());
    cloned->setLevelResponse(levelResponse());
    cloned->setAverage(average());
    cloned->setFiltersFrequency(filtersFrequency());
    cloned->setPolarity(polarity());
    cloned->setDataChanel(dataChanel());
    cloned->setReferenceChanel(referenceChanel());
    cloned->setWindowFunctionType(windowFunctionType());

    cloned->setCalibration(calibration());
    cloned->m_calibrationList = m_calibrationList;
    cloned->m_calibrationLoaded = m_calibrationLoaded;
    cloned->applyCalibration();

    cloned->setDelay(delay());
    cloned->setGain(gain());
    cloned->setLocationCorrection(locationCorrection());
    cloned->setDeviceId(deviceId());
    const auto clonedGainSnapshot = cloned->hardwareInputGainStateSnapshot();
    {
        std::scoped_lock guard(m_hardwareInputGainMutex, cloned->m_hardwareInputGainMutex);
        cloned->m_hardwareInputGainCalibrationSnapshot = m_hardwareInputGainCalibrationSnapshot;
        cloned->m_hardwareInputGainRevision = m_hardwareInputGainRevision;
        cloned->m_hardwareInputGainLastObservedSnapshot = clonedGainSnapshot;
    }

    cloned->setName(name());
    cloned->setActive(active());

    return std::static_pointer_cast<Abstract::Source>(cloned);
}
long Measurement::estimated() const noexcept
{
    return estimatedDelta() + static_cast<long>(m_workingDelay);
}
long Measurement::estimatedDelta() const noexcept
{
    const auto delayFinderSize = static_cast<long>(m_delayFinder.size());
    if (m_estimatedDelay > delayFinderSize / 2) {
        return m_estimatedDelay - delayFinderSize;
    }
    return m_estimatedDelay;
}
bool Measurement::calibration() const noexcept
{
    return m_enableCalibration;
}
bool Measurement::calibrationLoaded() const noexcept
{
    return m_calibrationLoaded;
}
void Measurement::setCalibration(bool c) noexcept
{
    if (c != m_enableCalibration) {
        m_enableCalibration = c;
        emit calibrationChanged(m_enableCalibration);
    }
}
bool Measurement::loadCalibrationFile(const QUrl &fileName) noexcept
{
    QFile loadFile(fileName.toLocalFile());
    if (!loadFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning("Couldn't open file");
        return false;
    }

    QTextStream in(&loadFile);
    m_calibrationList = math::Calibration::parse(in);
    loadFile.close();

    m_calibrationLoaded = !m_calibrationList.isEmpty();
    emit calibrationLoadedChanged(m_calibrationLoaded);
    applyCalibration();
    return m_calibrationLoaded;
}
void Measurement::applyCalibration()
{
    if (!m_calibrationLoaded || !m_calibrationList.size())
        return;

    m_calibrationGain.resize(static_cast<int>(frequencyDomainSize()));
    m_calibrationPhase.resize(static_cast<int>(frequencyDomainSize()));

    for (int i = 0; i < static_cast<int>(frequencyDomainSize()); ++i) {
        const auto correction = math::Calibration::correctionAt(m_calibrationList, m_ftdata[i].frequency);
        m_calibrationGain[i] = correction.gainLinear;
        m_calibrationPhase[i] = correction.phaseRadians;
    }
}
void Measurement::updateAudio()
{
    audio::Stream *oldStream = nullptr;
    {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        oldStream = m_audioStream;
        m_audioStream = nullptr;
    }

    if (oldStream) {
        oldStream->disconnect(this);
        oldStream->close();
    }

    checkChannels();
    if (active()) {
        audio::Format format = audio::Client::getInstance()->deviceInputFormat(m_deviceId);
        m_input.setPacketCallback([this](const char *, qint64 size, const audio::InputTiming &timing) {
            handleInputTiming(size, timing);
        });
        m_input.setCallback([this](const char *buffer, qint64 size) {
            writeData(buffer, size);
        });
        auto *audioStream = audio::Client::getInstance()->openInput(m_deviceId, &m_input, format);
        if (!audioStream) {
            setError();
            return;
        }
        connect(audioStream, &audio::Stream::sampleRateChanged, this, &Measurement::onSampleRateChanged);
        attachAudioStream(*audioStream);
        emit audioFormatChanged();
    }
}

void Measurement::attachAudioStream(audio::Stream &stream)
{
    auto *audioStream = &stream;
    connect(audioStream, &QObject::destroyed, this, [this, audioStream]() {
        bool lost = false;
        {
            std::lock_guard<std::mutex> guard(m_dataMutex);
            if (m_audioStream == audioStream) {
                m_audioStream = nullptr;
                lost = true;
            }
        }
        if (lost)
            setError();
    });
    bool changed;
    unsigned int rate;
    {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        m_audioStream = &stream;
        changed = updateAudioFormatLocked();
        rate = sampleRate();
    }
    if (changed)
        emit sampleRateChanged(rate);
}

void Measurement::handleInputTiming(qint64 len, const audio::InputTiming &timing)
{
    const bool discontinuity = timing.flags & (audio::InputTiming::DeviceDiscontinuity |
        audio::InputTiming::TimestampError | audio::InputTiming::InputRejectedBefore);
    if (levelResponse() == Meter::Exponential || discontinuity) {
        std::lock_guard<std::mutex> guard(m_dataMutex);
        if (discontinuity) {
            if (levelResponse() == Meter::Exponential)
                m_levelMeters.reset();
            else
                m_levelMeters.resetRawInput();
            qWarning() << "Measurement input history reset after an input discontinuity.";
        }
        if (levelResponse() == Meter::Exponential && m_audioStream && len > 0) {
            const auto format = m_audioStream->format();
            const auto frameBytes = quint64(format.channelCount) * sizeof(float);
            if (format.isValid() && quint64(len) % frameBytes == 0) {
                const auto frames = quint64(len) / frameBytes;
                const auto utcStartMs = timing.flags & audio::InputTiming::UtcTimeValid ?
                    timing.utcStartMs : QDateTime::currentMSecsSinceEpoch() -
                        qint64(frames * 1000 / format.sampleRate);
                const auto zone = QTimeZone::systemTimeZone();
                for (auto &[curve, leq] : m_levelMeters.m_leq)
                    leq.beginBlock(utcStartMs, zone);
            }
        }
    }
}

void Measurement::checkChannels()
{
    audio::Format format = audio::Client::getInstance()->deviceInputFormat(m_deviceId);
    if (m_referenceChanel > format.channelCount) {
        setReferenceChanel(format.channelCount - 1);
    }
    if (m_dataChanel > format.channelCount) {
        setDataChanel(format.channelCount - 1);
    }
}

void Measurement::destroy()
{
    setActive(false);
    Abstract::Source::destroy();
}
void Measurement::resetAverage() noexcept
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    m_dataFT.reset();
    resetAveragesLocked();
    m_loopBuffer.reset();
}

void Measurement::resetAverages() noexcept
{
    std::lock_guard<std::mutex> guard(m_dataMutex);
    resetAveragesLocked();
}

void Measurement::resetAveragesLocked() noexcept
{
    auto reset = [](auto * f) {
        f->reset();
    };
    m_deconvAvg.reset();
    m_moduleAvg.reset();
    m_magnitudeAvg.reset();
    m_pahseAvg.reset();

    m_moduleLPFs.each(reset);
    m_magnitudeLPFs.each(reset);
    m_deconvLPFs.each(reset);
    m_phaseLPFs.each(reset);

    m_meters.each(reset);
    m_loopBuffer.reset();
}

Measurement::Meters::Meters() : m_reference(Weighting::Z, Meter::Slow),
    m_rawInputPeak(Weighting::Z, Meter::Slow)
{
    for (auto &curve : Weighting::allCurves) {
        for (auto &time : Meter::allTimes) {
            ::Abstract::LevelsData::Key key     {curve, time};
            Meter       meter   {curve, time};
            m_meters[key] = meter;
        }
    }
    for (std::size_t i = 0; i < std::size(Weighting::allCurves); ++i) {
        const auto curve = Weighting::allCurves[i];
        m_lanes[i].fast = &m_meters.at({curve, Meter::Fast});
        for (std::size_t t = 0; t < std::size(Meter::allTimes); ++t)
            m_lanes[i].times[t] = &m_meters.at({curve, Meter::allTimes[t]});
    }
}

void Measurement::Meters::refreshLeqLanes()
{
    for (std::size_t i = 0; i < std::size(Weighting::allCurves); ++i) {
        const auto it = m_leq.find(Weighting::allCurves[i]);
        m_lanes[i].leq = it == m_leq.end() ? nullptr : &it->second;
    }
}

void Measurement::Meters::addToReference(const float &value)
{
    m_reference.add(value);
}

void Measurement::Meters::setGain(float linearGain)
{
    if (linearGain == m_gain)
        return;
    ++m_timelineGeneration;
    const auto factor = double(linearGain) / double(m_gain);
    m_gain = linearGain;
    if (auto filter = std::atomic_load(&m_filter)) {
        auto *biquad = dynamic_cast<math::BiQuad *>(filter.get());
        if (!biquad) {
            reset();
            return;
        }
        biquad->scaleState(float(factor));
    }
    for (auto &&meter : m_meters)
        meter.second.rescale(factor);
    // A calibration change starts a new equivalent-level interval.
    for (auto &[curve, leq] : m_leq)
        leq.reset();
}

void Measurement::Meters::setSampleRate(unsigned int sampleRate)
{
    ++m_timelineGeneration;
    m_sampleRate = sampleRate;
    m_rawInputPeak.setSampleRate(sampleRate);
    resetRawInput();
    for (auto &&meter : m_meters) {
        meter.second.setSampleRate(sampleRate);
    }
    m_reference.setSampleRate(sampleRate);
    for (auto &[curve, leq] : m_leq)
        leq.setSampleRate(sampleRate);
}

void Measurement::Meters::setResponse(Meter::Response response)
{
    ++m_timelineGeneration;
    for (auto &&meter : m_meters)
        meter.second.setResponse(response);
    m_reference.setResponse(response);
    m_rawInputPeak.setResponse(response);
    resetRawInput();
    if (response == Meter::RollingWindow) {
        m_leq.clear();
        refreshLeqLanes();
        return;
    }
    if (m_leq.empty()) {
        for (const auto curve : Weighting::allCurves)
            m_leq.try_emplace(curve).first->second.setSampleRate(m_sampleRate);
    }
    refreshLeqLanes();
    for (auto &[curve, leq] : m_leq)
        leq.reset();
}

void Measurement::Meters::add(float value)
{
    if (auto filter = std::atomic_load(&m_filter)) {
        value = filter->operator()(value);
    }
    for (auto &lane : m_lanes) {
        const auto weighted = lane.fast->filterSample(value);
        for (auto *meter : lane.times)
            meter->addWeighted(weighted);
        if (lane.fast->response() == Meter::Exponential)
            lane.leq->addSample(weighted);
    }
}

void Measurement::Meters::addRawInput(float value)
{
    m_rawInputPeak.addWeighted(value);
    ++m_rawInputSamples;
}

void Measurement::Meters::reset()
{
    ++m_timelineGeneration;
    for (auto &&meter : m_meters) {
        meter.second.reset();
    }
    m_reference.reset();
    resetRawInput();
    for (auto &[curve, leq] : m_leq)
        leq.reset();
}

void Measurement::Meters::resetRawInput()
{
    m_rawInputPeak.reset();
    m_rawInputSamples = 0;
    m_inputUpdated.invalidate();
}
