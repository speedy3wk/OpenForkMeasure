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
#ifndef MEASUREMENT_H
#define MEASUREMENT_H

#include <QtQml/qqmlregistration.h>
#include <QJsonArray>
#include <QObject>
#include <QTimer>
#include <QElapsedTimer>
#include <QThread>
#include <functional>
#include <mutex>

#include "meta/metameasurement.h"
#include "audio/deviceinfo.h"
#include "audio/plugin.h"
#include "audio/stream.h"
#include "inputdevice.h"
#include "chart/type.h"
#include "abstract/source.h"
#include "stored.h"
#include "math/meter.h"
#include "math/leq.h"
#include "math/averaging.h"
#include "math/fouriertransform.h"
#include "math/deconvolution.h"
#include "math/bessellpf.h"
#include "math/coherence.h"
#include "math/calibration.h"
#include "math/filter.h"
#include "common/settings.h"
#include "container/circular.h"

class Measurement : public Abstract::Source, public Meta::Measurement
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool polarity READ polarity WRITE setPolarity NOTIFY polarityChanged)
    //meta properties
    Q_PROPERTY(float gain READ gain WRITE setGain NOTIFY gainChanged)
    Q_PROPERTY(QVariantMap hardwareInputGain READ hardwareInputGain NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(bool hardwareInputGainAvailable READ hardwareInputGainAvailable NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(bool hardwareInputGainObservable READ hardwareInputGainObservable NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(bool hardwareInputGainSettable READ hardwareInputGainSettable NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(bool hardwareInputGainShared READ hardwareInputGainShared NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(bool hardwareInputGainHardwareProven READ hardwareInputGainHardwareProven
               NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(bool hardwareInputGainSharedControlAvailable READ hardwareInputGainSharedControlAvailable
               NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(bool hardwareInputGainCalibrationValid READ hardwareInputGainCalibrationValid
               NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(qulonglong hardwareInputGainRevision READ hardwareInputGainRevision
               NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(int hardwareInputGainChannel READ hardwareInputGainChannel NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(double hardwareInputGainMinimumDb READ hardwareInputGainMinimumDb NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(double hardwareInputGainMaximumDb READ hardwareInputGainMaximumDb NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(double hardwareInputGainDb READ hardwareInputGainDb WRITE setHardwareInputGainDb
               NOTIFY hardwareInputGainChanged FINAL)
    Q_PROPERTY(QString hardwareInputGainError READ hardwareInputGainError NOTIFY configurationErrorChanged FINAL)
    Q_PROPERTY(float offset READ offset WRITE setOffset NOTIFY offsetChanged)
    Q_PROPERTY(QVariantMap locationCorrection READ locationCorrection WRITE setLocationCorrection NOTIFY locationCorrectionChanged)
    Q_PROPERTY(QString configurationError READ configurationError NOTIFY configurationErrorChanged)
    Q_PROPERTY(int dataChanel READ dataChanel WRITE setDataChanel NOTIFY dataChanelChanged)
    Q_PROPERTY(int referenceChanel READ referenceChanel WRITE setReferenceChanel NOTIFY
               referenceChanelChanged)
    Q_PROPERTY(int delay READ delay WRITE setDelay NOTIFY delayChanged)
    Q_PROPERTY(int average READ average WRITE setAverage NOTIFY averageChanged)
    Q_PROPERTY(Meta::Measurement::Mode mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(Meta::Measurement::AverageType averageType READ averageType WRITE setAverageType NOTIFY averageTypeChanged)
    Q_PROPERTY(Meter::Response levelResponse READ levelResponse WRITE setLevelResponse NOTIFY levelResponseChanged)
    Q_PROPERTY(Filter::Frequency filtersFrequency READ filtersFrequency WRITE setFiltersFrequency NOTIFY
               filtersFrequencyChanged)
    Q_PROPERTY(WindowFunction::Type window READ windowFunctionType WRITE setWindowFunctionType NOTIFY
               windowFunctionTypeChanged)

    //constant meta properties
    Q_PROPERTY(QVariant modes READ getAvailableModes CONSTANT)
    Q_PROPERTY(QVariant inputFilters READ getAvailableInputFilters CONSTANT)
    Q_PROPERTY(QVariant windows READ getAvailableWindowTypes CONSTANT)

    //local properties
    Q_PROPERTY(QString deviceId READ deviceId WRITE setDeviceId NOTIFY deviceIdChanged REVISION NO_API_REVISION)

    //Current sound level
    Q_PROPERTY(float level READ level NOTIFY levelChanged REVISION NO_API_REVISION)
    Q_PROPERTY(float referenceLevel READ referenceLevel NOTIFY referenceLevelChanged REVISION NO_API_REVISION)

    Q_PROPERTY(float measurementPeak READ measurementPeak NOTIFY levelChanged REVISION NO_API_REVISION)
    Q_PROPERTY(float referencePeak READ referencePeak NOTIFY referenceLevelChanged REVISION NO_API_REVISION)

    Q_PROPERTY(long estimated READ estimated NOTIFY estimatedChanged)
    Q_PROPERTY(long estimatedDelta READ estimatedDelta NOTIFY estimatedChanged)

    Q_PROPERTY(bool error MEMBER m_error NOTIFY errorChanged)

    //calibration
    Q_PROPERTY(bool calibrationLoaded READ calibrationLoaded NOTIFY calibrationLoadedChanged)
    Q_PROPERTY(bool calibration READ calibration WRITE setCalibration NOTIFY calibrationChanged)

    Q_PROPERTY(Meta::Measurement::InputFilter inputFilter READ inputFilter WRITE setInputFilter NOTIFY inputFilterChanged)

public:
    explicit Measurement(QObject *parent = nullptr, bool startActive = true);
    ~Measurement() override;

    static const unsigned int TIMER_INTERVAL = 80; //ms = 12.5 per sec
    static constexpr unsigned int DELAY_FINDER_SIZE = 1u << 16;

    Shared::Source clone() const override;

    void setActive(bool newActive) final;

    Q_INVOKABLE QJsonObject toJSON() const noexcept override;
    void fromJSON(QJsonObject data, const SourceList *list = nullptr) noexcept override;

    float level(const Weighting::Curve curve = Weighting::Z, const Meter::Time time = Meter::Fast) const override;
    float peak(const Weighting::Curve curve = Weighting::Z, const Meter::Time time = Meter::Fast) const override;
    float referenceLevel() const override;
    float sampleLeq(Weighting::Curve curve, const QString &time) const override;
    math::Leq::LiveValue liveLeq(Weighting::Curve curve, const QString &time) const override;
    math::Leq::LiveValue liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const override;
    std::shared_ptr<const soundlevel::EnergyTimeline> timelineSnapshot() const override;
    Q_INVOKABLE QVariantMap liveMeasurement() const;
    QVariantMap locationCorrection() const;
    void setLocationCorrection(const QVariantMap &location);
    Q_INVOKABLE bool applyLocationCorrection(const QVariantMap &location);
    QString configurationError() const { return m_configurationError; }
    void setConfigurationGuard(const std::function<QString()> &guard);
    QString configurationBlocker() const;
    void setGain(float gain);
    bool recordVerifiedHardwareInputGainCalibration(const QJsonObject &verifiedSnapshot, QString &error);
    void restoreHardwareInputGainCalibrationSnapshot(const QJsonObject &snapshot);
    QVariantMap hardwareInputGain() const;
    bool hardwareInputGainAvailable() const;
    bool hardwareInputGainObservable() const;
    bool hardwareInputGainSettable() const;
    bool hardwareInputGainShared() const;
    bool hardwareInputGainHardwareProven() const;
    bool hardwareInputGainSharedControlAvailable() const;
    bool hardwareInputGainCalibrationValid() const;
    qulonglong hardwareInputGainRevision() const;
    int hardwareInputGainChannel() const;
    double hardwareInputGainMinimumDb() const;
    double hardwareInputGainMaximumDb() const;
    double hardwareInputGainDb() const;
    QString hardwareInputGainError() const { return m_configurationError; }
    void setHardwareInputGainDb(double valueDb);
    void setHardwareInputGainGuard(const std::function<QString(const audio::InputGainInfo &)> &guard);

    float measurementPeak() const;
    float rawInputPeak() const;
    float referencePeak() const;

    Q_INVOKABLE void resetAverage() noexcept override;
    void resetAverages() noexcept;
    Q_INVOKABLE Shared::Source store() override;

    long estimated() const noexcept;
    long estimatedDelta() const noexcept;

    bool calibration() const noexcept;
    bool calibrationLoaded() const noexcept;
    void setCalibration(bool c) noexcept;
    Q_INVOKABLE bool loadCalibrationFile(const QUrl &fileName) noexcept;

    audio::DeviceInfo::Id deviceId() const;
    void setDeviceId(const audio::DeviceInfo::Id &deviceId);
    QString deviceName() const;
    void selectDevice(const QString &name);

    Q_INVOKABLE void applyAutoGain(const float reference) override;
    Q_INVOKABLE void destroy() override final;

public slots:
    void transform();
    void onSampleRateChanged();
    void writeData(const char *data, qint64 len);
    void setError();
    void newSampleFromGenerator(float sample);
    void resetLoopBuffer();

signals:
    void analysisUpdated(quint64 freshSamples, bool delayFinderUpdated, long estimated, long estimatedDelta,
                         unsigned sampleRate);

protected slots:
    void updateFftPower();
    void updateDelay();
    void updateAverage();
    void updateWindowFunction();
    void updateFilterFrequency();
    void applyInputFilters();

private:
    mutable std::mutex m_locationMutex;
    QVariantMap m_locationCorrection;
    QList<audio::InputGainInfo> hardwareInputGainInfos() const;
    audio::InputGainInfo hardwareInputGainInfo() const;
    static QJsonArray hardwareInputGainControlsSnapshot(const QList<audio::InputGainInfo> &controls);
    static bool buildVerifiedHardwareInputGainCalibrationSnapshot(
        const QJsonObject &currentSnapshot, const QJsonObject &verifiedSnapshot,
        const QJsonObject &previousSnapshot, QJsonObject &calibrationSnapshot, QString &error);
    QJsonObject hardwareInputGainStateSnapshot() const;
    QJsonObject hardwareInputGainSnapshot() const;
    void noteHardwareInputGainChange(bool observedChange);
    std::function<QString()> m_configurationGuard;
    std::function<QString(const audio::InputGainInfo &)> m_hardwareInputGainGuard;
    QString m_configurationError;
    mutable std::mutex m_hardwareInputGainMutex;
    QJsonObject m_hardwareInputGainCalibrationSnapshot;
    QJsonObject m_hardwareInputGainLastObservedSnapshot;
    quint64 m_hardwareInputGainRevision = 0;
    bool configurationChangeAllowed();
    void applyFilterFrequency();
    std::deque<soundlevel::EnergyInterval> sampleTimelineLocked() const;
    void publishTimelineLocked();
    std::shared_ptr<const soundlevel::EnergyTimeline> m_timelineSnapshot =
        std::make_shared<const soundlevel::EnergyTimeline>();
    quint64 m_publishedTimelineGeneration = 0;
    QTimer m_timer;
    QThread m_timerThread;
    InputDevice m_input;

    audio::DeviceInfo::Id m_deviceId;
    audio::Stream *m_audioStream;
    void handleInputTiming(qint64 len, const audio::InputTiming &timing);

    Settings *m_settings;
    Mode m_currentMode;

    bool m_resetDelay;
    int m_workingDelay;
    unsigned int m_delayFinderCounter;
    long m_estimatedDelay;
    bool m_error;
    Container::Circular<float> m_data, m_reference, m_loopBuffer;
    struct Meters {
        std::unordered_map<::Abstract::LevelsData::Key, Meter, ::Abstract::LevelsData::Key::Hash> m_meters;
        std::map<Weighting::Curve, math::Leq> m_leq;
        unsigned int m_sampleRate = 48000;
        quint64 m_timelineGeneration = 1;
        Meter m_reference;
        Meter m_rawInputPeak;
        quint64 m_rawInputSamples = 0;
        QElapsedTimer m_inputUpdated;
        std::shared_ptr<math::Filter> m_filter;
        // Linear calibration gain applied to samples entering add(); changed only via setGain().
        float m_gain = 1.f;

        // Stable pointers into m_meters/m_leq so add() avoids per-sample map lookups.
        // m_meters is filled once in the constructor; m_leq lanes follow setResponse().
        struct Lane {
            Meter *fast = nullptr;
            Meter *times[std::size(Meter::allTimes)] = {};
            math::Leq *leq = nullptr;
        };
        Lane m_lanes[std::size(Weighting::allCurves)];

        Meters();
        Meters(const Meters &) = delete;
        Meters &operator=(const Meters &) = delete;
        void refreshLeqLanes();
        void setSampleRate(unsigned int sampleRate);
        void setResponse(Meter::Response response);
        void add(float value);
        void addRawInput(float value);
        void resetRawInput();
        void addToReference(const float &value);
        void setGain(float linearGain);
        void reset();
    } m_levelMeters;

    FourierTransform m_dataFT;
    Deconvolution m_deconvolution, m_delayFinder;

    Averaging<float> m_deconvAvg;
    Averaging<float> m_magnitudeAvg, m_moduleAvg;
    Averaging<Complex> m_pahseAvg;
    Coherence m_coherence;

    Container::array<Filter::BesselLPF<float>> m_moduleLPFs, m_magnitudeLPFs, m_deconvLPFs;
    Container::array<Filter::BesselLPF<Complex>> m_phaseLPFs;
    Container::array<Meter> m_meters;

    void calculateDataLength();
    void averaging();
    void resetAveragesLocked() noexcept;

    bool m_enableCalibration, m_calibrationLoaded;
    math::Calibration::Points m_calibrationList;
    QVector<float> m_calibrationGain;
    QVector<float> m_calibrationPhase;
    void applyCalibration();

    std::pair<std::shared_ptr<math::Filter>, std::shared_ptr<math::Filter>> m_inputFilters;

    void updateAudio();
    void attachAudioStream(audio::Stream &stream);
    bool updateAudioFormatLocked();
    void checkChannels();

    friend class MeterPlotTest;

signals:
    void locationCorrectionChanged();
    void configurationErrorChanged();
    void hardwareInputGainChanged();
    void audioFormatChanged();
    void deviceIdChanged(audio::DeviceInfo::Id);
    void deviceNameChanged(QString);
    void levelChanged();
    void referenceLevelChanged();
    void estimatedChanged();
    void errorChanged(bool);
    void calibrationChanged(bool);
    void calibrationLoadedChanged(bool);

    void polarityChanged(bool) override;
    void gainChanged(float) override;
    void offsetChanged(float) override;
    void modeChanged(Meta::Measurement::Mode) override;
    void averageChanged(unsigned int) override;
    void dataChanelChanged(unsigned int) override;
    void referenceChanelChanged(unsigned int) override;
    void averageTypeChanged(Meta::Measurement::AverageType) override;
    void windowFunctionTypeChanged(WindowFunction::Type) override;
    void filtersFrequencyChanged(Filter::Frequency) override;
    void delayChanged(int) override;
    void inputFilterChanged(Meta::Measurement::InputFilter) override;
    void levelResponseChanged(Meter::Response) override;
};

#endif // MEASUREMENT_H
