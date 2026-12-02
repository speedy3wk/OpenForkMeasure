/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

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

#include "asioplugin.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <future>
#include <limits>
#include <vector>
#include <QMetaType>

namespace audio
{

static_assert(ASIOSTInt16MSB == 0 && ASIOSTInt24MSB == 1 && ASIOSTInt32MSB == 2 && ASIOSTFloat32MSB == 3 &&
                  ASIOSTFloat64MSB == 4 && ASIOSTInt32MSB16 == 8 && ASIOSTInt32MSB24 == 11 && ASIOSTInt16LSB == 16 &&
                  ASIOSTInt24LSB == 17 && ASIOSTInt32LSB == 18 && ASIOSTFloat32LSB == 19 && ASIOSTFloat64LSB == 20 &&
                  ASIOSTInt32LSB16 == 24 && ASIOSTInt32LSB24 == 27,
              "asioSampleFormat() mirrors the ASIO SDK sample type values");

namespace
{

QString channelName(const ASIOChannelInfo& info, long index)
{
    // Drivers may fill all 32 name bytes without a terminator.
    const auto length = qstrnlen(info.name, sizeof(info.name));
    return length ? QString::fromLocal8Bit(info.name, qsizetype(length)) : QString::number(index);
}

} // namespace

namespace asioCallbacks
{
static ASIOPlugin* currentPlugin = nullptr;
}

bool checkASIOStatus(ASIOError result, QString message, std::list<ASIOError> goodStatuses = {ASE_OK});
#define checkASIOCall(foo, returnval, message)                                                                         \
    if (!checkASIOStatus(foo, QString(message) + " " + QString::number(__LINE__))) {                                   \
        return returnval;                                                                                              \
    };

ASIOPlugin::ASIOPlugin()
    : Plugin(), m_bufferSize(0), m_workingThread(this), m_currentDevice(), m_drivers(), m_deviceList(),
      m_outputCallbacks(), m_inputCallbacks(), m_bufferInfo(), m_currentChannelInfo(), m_inputBuffer(), m_outputBuffer()
{
    if (asioCallbacks::currentPlugin != nullptr) {
        qFatal("ASIO plugin can't be created more than once");
        return;
    }
    asioCallbacks::currentPlugin = this;

    qRegisterMetaType<const QVector<float>&>();
    connect(this, &ASIOPlugin::runInputProcessing, this,
            [this](const QVector<float>& buffer) { processInputStreams(buffer); });
    moveToThread(&m_workingThread);
    connect(&m_workingThread, &QThread::started, this, &ASIOPlugin::loadDeviceList, Qt::DirectConnection);

    m_workingThread.setObjectName("ASIO thread");
    m_workingThread.start();
    m_workingThread.setPriority(QThread::TimeCriticalPriority);
}

ASIOPlugin::~ASIOPlugin()
{
    m_workingThread.quit();
    m_workingThread.wait();
    stopCurrentDevice();
    asioCallbacks::currentPlugin = nullptr;
}

QString ASIOPlugin::name() const
{
    return "ASIO";
}

DeviceInfo::List ASIOPlugin::getDeviceInfoList() const
{
    return m_deviceList;
}

void ASIOPlugin::loadDeviceList()
{
    if (!m_currentDevice.isNull()) {
        return;
    }
    CoInitialize(NULL);
    DeviceInfo::List list = {};
    auto that = const_cast<ASIOPlugin*>(this);
    // AsioDrivers::getDriverNames copies at most 32 bytes per name without a guaranteed
    // terminator; the zeroed extra byte keeps every name terminated.
    const long driverCount = (std::max)(0L, long(m_drivers.numdrv));
    std::vector<std::array<char, 33>> nameStorage(std::size_t(driverCount), std::array<char, 33>{});
    std::vector<char*> names(static_cast<std::size_t>(driverCount));
    for (long i = 0; i < driverCount; ++i) {
        names[std::size_t(i)] = nameStorage[std::size_t(i)].data();
    }

    const auto l =
        driverCount ? (std::min)(driverCount, that->m_drivers.getDriverNames(names.data(), driverCount)) : 0L;
    for (long i = 0; i < l; ++i) {
        if (!that->m_drivers.loadDriver(names[i])) {
            qDebug() << "load" << names[i] << "failed";
            continue;
        }
        DeviceInfo info(names[i], name());
        info.setName(names[i]);

        ASIODriverInfo driverInfo = {2L, 0, "", "", nullptr};
        if (ASIOInit(&driverInfo) != ASE_OK) {
            qDebug() << info.name() << "ASIOInit";
            continue;
        }
        ASIOSampleRate sr;
        if (ASIOGetSampleRate(&sr) != ASE_OK) {
            qDebug() << info.name() << "ASIOGetSampleRate";
            continue;
        }
        info.setDefaultSampleRate(sr);

        long inputCount = 0, outputCount = 0;
        auto hr = ASIOGetChannels(&inputCount, &outputCount);
        if (hr != ASE_OK) {
            that->m_drivers.removeCurrentDriver();
            qDebug() << info.name() << " can't get ASIOGetChannels " << hr;
            continue;
        }
        if (inputCount < 0 || inputCount > 192) {
            inputCount = 0;
        }
        if (outputCount < 0 || outputCount > 192) {
            outputCount = 0;
        }
        if (!outputCount && !inputCount) {
            continue;
        }
        QStringList inputs = {}, outputs = {};
        for (long j = 0; j < inputCount; ++j) {
            ASIOChannelInfo channelInfo;
            channelInfo.channel = j;
            channelInfo.name[0] = '\0';
            channelInfo.isInput = ASIOTrue;
            channelInfo.type = ASIOSTFloat32LSB;
            ASIOGetChannelInfo(&channelInfo);
            inputs << channelName(channelInfo, j);
        }
        info.setInputChannels(inputs);
        for (long j = 0; j < outputCount; ++j) {
            ASIOChannelInfo channelInfo;
            channelInfo.channel = j;
            channelInfo.isInput = ASIOFalse;
            channelInfo.name[0] = '\0';
            ASIOGetChannelInfo(&channelInfo);
            outputs << channelName(channelInfo, j);
        }
        info.setOutputChannels(outputs);
        list << info;

        that->m_drivers.removeCurrentDriver();
        ASIOExit();
    }

    if (m_deviceList != list) {
        m_deviceList = list;
        emit deviceListChanged();
    }
    CoUninitialize();
}

DeviceInfo ASIOPlugin::deviceInfo(const DeviceInfo::Id& id) const
{
    for (auto& device : m_deviceList) {
        if (device.id() == id) {
            return device;
        }
    }
    return {};
}

DeviceInfo::Id ASIOPlugin::defaultDeviceId(const Plugin::Direction&) const
{
    return DeviceInfo::Id();
}

Format ASIOPlugin::deviceFormat(const DeviceInfo::Id& id, const Plugin::Direction& mode) const
{
    auto device = deviceInfo(id);
    const auto count =
        static_cast<unsigned int>(mode == Input ? device.inputChannels().count() : device.outputChannels().count());

    return {device.defaultSampleRate(), count};
}

Stream* ASIOPlugin::open(const DeviceInfo::Id& id, const Plugin::Direction& mode, const Format&, QIODevice* endpoint)
{
    if (!startDevice(id)) {
        stopCurrentDevice();
        return nullptr;
    }

    Format streamFormat = deviceFormat(id, mode);
    auto* stream = new Stream(streamFormat);
    stream->moveToThread(&m_workingThread);

    connect(
        stream, &Stream::closeMe, this,
        [endpoint]() {
            if (endpoint->isOpen()) {
                endpoint->close();
            }
            //don't delete Stream here
            //ASIO driver will safely remove inactive stream from callbacks and then schedule it for deletion
        },
        Qt::DirectConnection);

    switch (mode) {
    case Input:
        endpoint->open(QIODevice::WriteOnly);
        m_inputCallbacks[stream] = [endpoint, this](QVector<float> buffer) {
            if (endpoint->isWritable()) {
                endpoint->write(reinterpret_cast<char*>(buffer.data()), m_inputBuffer.size() * sizeof(float));
            }
        };
        break;

    case Output:
        endpoint->open(QIODevice::ReadOnly);
        m_outputCallbacks[stream] = [endpoint, this]() {
            if (endpoint->isReadable()) {
                endpoint->read(reinterpret_cast<char*>(m_outputBuffer.data()), m_outputBuffer.size() * sizeof(float));
            }
        };
        break;
    }

    return stream;
}

bool ASIOPlugin::startDevice(const DeviceInfo::Id& id)
{
    if (m_currentDevice == id) {
        return true;
    }
    CoInitialize(NULL);
    stopCurrentDevice();
    m_currentDevice = id;

    QByteArray ch = m_currentDevice.toLocal8Bit();
    if (!m_drivers.loadDriver(ch.data())) {
        m_currentDevice = DeviceInfo::Id();
        qCritical() << "can't load driver " << id;
        return false;
    }

    ASIODriverInfo driverInfo = {2L, 0, "", "", nullptr};
    auto initReult = ASIOInit(&driverInfo);
    checkASIOCall(initReult, false, "ASIOInit " + m_currentDevice);

    struct bufferSizes {
        long min;
        long max;
        long preferd;
        long granularity;
    } bufferSizes;
    checkASIOCall(ASIOGetBufferSize(&bufferSizes.min, &bufferSizes.max, &bufferSizes.preferd, &bufferSizes.granularity),
                  false, "ASIOGetBufferSize");

    auto sampleRate = deviceInfo(m_currentDevice).defaultSampleRate();
    checkASIOCall(ASIOSetSampleRate(sampleRate), false, "ASIOSetSampleRate");

    auto device = deviceInfo(m_currentDevice);
    const auto inputChannelCount = static_cast<int>(device.inputChannels().count());
    const auto channelCount = inputChannelCount + static_cast<int>(device.outputChannels().count());

    m_bufferSize = bufferSizes.preferd;
    m_bufferInfo.resize(channelCount);
    m_currentChannelInfo.resize(channelCount);
    m_inputBuffer.resize(device.inputChannels().count() * m_bufferSize);
    m_outputBuffer.resize(device.outputChannels().count() * m_bufferSize);

    for (int i = 0; i < device.inputChannels().count(); ++i) {
        m_bufferInfo[i].isInput = ASIOTrue;
        m_bufferInfo[i].channelNum = i;
        m_currentChannelInfo[i].channel = i;
        m_currentChannelInfo[i].isInput = ASIOTrue;
        m_currentChannelInfo[i].name[0] = '\0';
        ASIOGetChannelInfo(&m_currentChannelInfo[i]);
    }
    for (int i = inputChannelCount, j = 0; i < channelCount; ++i, ++j) {
        m_bufferInfo[i].isInput = ASIOFalse;
        m_bufferInfo[i].channelNum = j;
        m_currentChannelInfo[i].channel = j;
        m_currentChannelInfo[i].isInput = ASIOFalse;
        m_currentChannelInfo[i].name[0] = '\0';
        ASIOGetChannelInfo(&m_currentChannelInfo[i]);
    }

    m_channelFormats.resize(channelCount);
    for (int i = 0; i < channelCount; ++i) {
        m_channelFormats[i] = asioSampleFormat(m_currentChannelInfo[i].type);
        if (!m_channelFormats[i].supported()) {
            qCritical() << "ASIO device" << m_currentDevice << "uses unsupported sample type"
                        << m_currentChannelInfo[i].type << "on"
                        << (m_currentChannelInfo[i].isInput == ASIOTrue ? "input" : "output") << "channel"
                        << m_currentChannelInfo[i].channel;
            return false;
        }
    }

    static ASIOCallbacks callbacks;
    callbacks.bufferSwitch = &asioCallbacks::bufferSwitch;
    callbacks.sampleRateDidChange = &asioCallbacks::sampleRateDidChange;
    callbacks.asioMessage = &asioCallbacks::asioMessage;
    callbacks.bufferSwitchTimeInfo = &asioCallbacks::bufferSwitchTimeInfo;

    checkASIOCall(ASIOCreateBuffers(m_bufferInfo.data(), channelCount, m_bufferSize, &callbacks), false,
                  "ASIOCreateBuffers");

    ASIOOutputReady();
    checkASIOCall(ASIOStart(), false, "ASIOStart");

    return true;
}

void ASIOPlugin::stopCurrentDevice()
{
    CoInitialize(NULL);
    ASIOStop();
    ASIODisposeBuffers();
    ASIOExit();
    stopAllStreams();
    m_currentDevice = DeviceInfo::Id();
}

void ASIOPlugin::stopAllStreams()
{
    const auto inputs = m_inputCallbacks.keys();
    const auto outputs = m_outputCallbacks.keys();
    m_inputCallbacks.clear();
    m_outputCallbacks.clear();
    for (auto* stream : inputs) {
        stream->close();
        stream->deleteLater();
    }
    for (auto* stream : outputs) {
        stream->close();
        stream->deleteLater();
    }
}

void ASIOPlugin::resetDriver()
{
    if (m_currentDevice.isNull()) {
        return;
    }
    // The driver changed its configuration (buffer size, channel layout or sample format);
    // the open buffers are no longer valid. Report the loss through the stream close path and
    // re-read the driver so a reopen uses its new configuration.
    qWarning() << "ASIO driver" << m_currentDevice << "requested a reset; closing its streams";
    stopCurrentDevice();
    loadDeviceList();
}

void ASIOPlugin::processInputStreams(const QVector<float>& buffer)
{
    for (auto it = m_inputCallbacks.begin(); it != m_inputCallbacks.end();) {
        if (Q_UNLIKELY(!it.key()->active())) {
            it.key()->deleteLater();
            it = m_inputCallbacks.erase(it);
        } else {
            it.value()(buffer);
            ++it;
        }
    }
}

void ASIOPlugin::processOutputStreams()
{
    if (!m_outputCallbacks.size()) {
        std::fill(m_outputBuffer.begin(), m_outputBuffer.end(), 0.f);
        return;
    }
    for (auto it = m_outputCallbacks.begin(); it != m_outputCallbacks.end();) {
        if (Q_UNLIKELY(!it.key()->active())) {
            it.key()->deleteLater();
            it = m_outputCallbacks.erase(it);
        } else {
            it.value()();
            ++it;
        }
    }
}

void ASIOPlugin::sampleRateDidChange(ASIOSampleRate sampleRate)
{
    for (auto&& stream : m_inputCallbacks.keys()) {
        stream->setSampleRate(sampleRate);
    }
    for (auto&& stream : m_outputCallbacks.keys()) {
        stream->setSampleRate(sampleRate);
    }
}

ASIOTime* ASIOPlugin::processBuffers(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess)
{
    // directProcess == ASIOFalse only means the driver calls from a context where it would
    // prefer deferred processing; skipping the buffer would drop audio, so it is ignored like
    // PortAudio and RtAudio do. Missing time flags do not invalidate the samples either.
    Q_UNUSED(directProcess)

    processOutputStreams();
    const auto outputCount = std::size_t(m_outputBuffer.size()) / m_bufferSize;
    const auto inputCount = std::size_t(m_inputBuffer.size()) / m_bufferSize;
    for (int i = 0; i < m_bufferInfo.size(); ++i) {
        void* pASIOBuffer = m_bufferInfo[i].buffers[doubleBufferIndex];
        const auto channel = std::size_t(m_bufferInfo[i].channelNum);
        if (m_bufferInfo[i].isInput == ASIOTrue) {
            readAsioChannel(pASIOBuffer, m_channelFormats[i], m_bufferSize, m_inputBuffer.data() + channel, inputCount);
        } else {
            writeAsioChannel(pASIOBuffer, m_channelFormats[i], m_bufferSize, m_outputBuffer.constData() + channel,
                             outputCount);
        }
    }
    ASIOOutputReady();
    emit runInputProcessing(m_inputBuffer, QPrivateSignal());
    return params;
}

namespace asioCallbacks
{
void bufferSwitch(long doubleBufferIndex, ASIOBool directProcess)
{
    ASIOTime timeInfo;
    memset(&timeInfo, 0, sizeof(timeInfo));
    if (checkASIOStatus(ASIOGetSamplePosition(&timeInfo.timeInfo.samplePosition, &timeInfo.timeInfo.systemTime),
                        "ASIOGetSamplePosition")) {
        timeInfo.timeInfo.flags = kSystemTimeValid | kSamplePositionValid;
    }

    bufferSwitchTimeInfo(&timeInfo, doubleBufferIndex, directProcess);
};
void sampleRateDidChange(ASIOSampleRate sRate)
{
    if (currentPlugin) {
        currentPlugin->sampleRateDidChange(sRate);
    }
};
long asioMessage(long selector, long value, void* message, double* opt)
{
    Q_UNUSED(message)
    Q_UNUSED(opt)
    long ret = 0;
    switch (selector) {
    case kAsioSelectorSupported: {
        QList<long> values = {kAsioResetRequest,        kAsioEngineVersion,    kAsioResyncRequest,
                              kAsioLatenciesChanged,    kAsioSupportsTimeInfo, kAsioSupportsTimeCode,
                              kAsioSupportsInputMonitor};
        if (values.indexOf(value) != -1) {
            return 1;
        }
        break;
    }
    case kAsioResetRequest:
        // The SDK forbids reinitialising the driver from inside its callback.
        if (currentPlugin) {
            QMetaObject::invokeMethod(
                currentPlugin, [plugin = currentPlugin]() { plugin->resetDriver(); }, Qt::QueuedConnection);
        }
        return 1;
    case kAsioResyncRequest:
        return 1;
    case kAsioLatenciesChanged:
        return 1;
    case kAsioEngineVersion:
        return 2;
    case kAsioSupportsTimeInfo:
        return 1;
    case kAsioSupportsTimeCode:
        return 0;
    }
    return ret;
};
ASIOTime* bufferSwitchTimeInfo(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess)
{
    if (currentPlugin) {
        return currentPlugin->processBuffers(params, doubleBufferIndex, directProcess);
    }
    return nullptr;
};
}
bool checkASIOStatus(ASIOError result, QString message, std::list<ASIOError> goodStatuses)
{
    if (std::find(goodStatuses.begin(), goodStatuses.end(), result) != goodStatuses.end()) {
        return true;
    }
    QString resultDescription;
    switch (result) {
    case ASE_NotPresent:
        resultDescription = "hardware input or output is not present or available";
        break;
    case ASE_HWMalfunction:
        resultDescription = "hardware is malfunctioning (can be returned by any ASIO function)";
        break;
    case ASE_InvalidParameter:
        resultDescription = "input parameter invalid";
        break;
    case ASE_InvalidMode:
        resultDescription = "hardware is in a bad mode or used in a bad mode";
        break;
    case ASE_SPNotAdvancing:
        resultDescription = "hardware is not running when sample position is inquired";
        break;
    case ASE_NoClock:
        resultDescription = "sample clock or rate cannot be determined or is not present";
        break;
    case ASE_NoMemory:
        resultDescription = "not enough memory for completing the request";
        break;
    }

    qCritical() << message << result << resultDescription;
    return false;
}

} // namespace audio
