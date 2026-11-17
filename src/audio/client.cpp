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
#include "client.h"
#include "deviceinfo.h"
#include "inputdevice.h"
#include <QtCore>
#include <cmath>

#ifdef Q_OS_MACOS
#include "plugins/coreaudio.h"
#endif

#ifdef Q_OS_IOS
#include "plugins/audiosession.h"
#endif

#ifdef Q_OS_WINDOWS
#include "plugins/wasapi.h"
#endif

#ifdef Q_OS_ANDROID
#include "plugins/androidoboe.h"
#elif defined(Q_OS_LINUX)
#include "plugins/alsa.h"
#endif

#ifdef USE_ASIO
#include "plugins/asioplugin.h"
#endif

namespace audio {

QSharedPointer<Client> Client::m_instance = nullptr;

QSharedPointer<Client> Client::getInstance()
{
    if (!m_instance) {
        m_instance = QSharedPointer<Client>(new Client());
    }
    return m_instance;
}

DeviceInfo::Id Client::defaultInputDeviceId()
{
    return getInstance()->defaultDeviceId(Plugin::Direction::Input);
}

DeviceInfo::Id Client::defaultOutputDeviceId()
{
    return getInstance()->defaultDeviceId(Plugin::Direction::Output);
}

Client::Client() : QObject(), m_plugins(), m_deviceList()
{
    initPlugins();
    qRegisterMetaType<audio::DeviceInfo::Id>("audio::DeviceInfo::Id");
}

void Client::initPlugins()
{
#ifdef Q_OS_MACOS
    m_plugins.push_back(QSharedPointer<Plugin>(new CoreaudioPlugin()));
#endif

#ifdef Q_OS_IOS
    m_plugins.push_back(QSharedPointer<Plugin>(new AudioSessionPlugin()));
#endif

#ifdef USE_ASIO
    // Enumerating ASIO drivers can initialize them; do not touch the desktop's duplex owner.
    if (QCoreApplication::arguments().value(1) != "--soundlevel-worker")
        m_plugins.push_back(QSharedPointer<Plugin>(new ASIOPlugin()));
#endif

#ifdef Q_OS_WINDOWS
    m_plugins.push_back(QSharedPointer<Plugin>(new WasapiPlugin()));
#endif

#ifdef Q_OS_ANDROID
    m_plugins.push_back(QSharedPointer<Plugin>(new AndroidOboePlugin()));
#elif defined(Q_OS_LINUX)
    m_plugins.push_back(QSharedPointer<Plugin>(new AlsaPlugin()));
#endif

    for (auto &&plugin : m_plugins) {
        connect(plugin.data(), &Plugin::deviceListChanged, this, [this]() {
            refreshDeviceList();
        });
        connect(plugin.data(), &Plugin::inputGainChanged, this, &Client::inputGainChanged,
                Qt::QueuedConnection);
    }
    refreshDeviceList();
}

void Client::refreshDeviceList()
{
    DeviceInfo::List list;
    for (auto &&plugin : m_plugins) {
        for (auto &device : plugin->getDeviceInfoList()) {
            list.push_back(device);
        }
    }
    m_deviceList = list;
    std::sort(m_deviceList.begin(), m_deviceList.end(), [](auto a, auto b) {
        return a.name() < b.name();
    });
    emit deviceListChanged();
}

QSharedPointer<Plugin> Client::plugin(const QString &name) const
{
    auto it = std::find_if(m_plugins.begin(), m_plugins.end(), [name](const auto & e) {
        return e->name() == name;
    });

    if (it == m_plugins.end()) {
        qCritical() << "Plugin " << name << " not found";
        return nullptr;
    }
    return *it;
}

DeviceInfo::List Client::getDeviceList() const
{
    return m_deviceList;
}

DeviceInfo::Id Client::defaultDeviceId(const Plugin::Direction &mode) const
{
    for (auto &plugin : m_plugins) {
        auto device = plugin->defaultDeviceId(mode);
        if (!device.isEmpty()) {
            return device;
        }
    }
    qCritical() << "Can't get default device";
    return DeviceInfo::Id();
}

bool Client::isDevicePresent(const DeviceInfo::Id &id) const
{
    auto it = std::find_if(m_deviceList.begin(), m_deviceList.end(), [&id](const auto & e) {
        return e.id() == id;
    });
    return it != m_deviceList.end();
}

QString Client::deviceName(const DeviceInfo::Id &id) const
{
    auto it = std::find_if(m_deviceList.begin(), m_deviceList.end(), [&id](const auto & e) {
        return e.id() == id;
    });
    if (it != m_deviceList.end()) {
        return (*it).name();
    }
    return {};
}

DeviceInfo::Id Client::deviceIdByName(const QString &name, const Plugin::Direction direction) const
{
    auto it = std::find_if(m_deviceList.begin(), m_deviceList.end(), [&name, &direction](const auto & e) {
        if (
            (direction == Plugin::Input && e.inputChannels().count() > 0) ||
            (direction == Plugin::Output && e.outputChannels().count() > 0)) {
            return e.name() == name;
        }
        return false;
    });
    if (it != m_deviceList.end()) {
        return (*it).id();
    }
    return {};
}

Format Client::deviceOutputFormat(const DeviceInfo::Id &id) const
{
    auto targetPlugin = pluginForDevice(id);
    if (!targetPlugin) {
        return {};
    }
    return targetPlugin->deviceFormat(id, Plugin::Direction::Output);
}

QSharedPointer<Plugin> Client::pluginForDevice(const DeviceInfo::Id &id) const
{
    auto it = std::find_if(m_deviceList.begin(), m_deviceList.end(), [id](const auto & e) {
        return e.id() == id;
    });

    if (it == m_deviceList.end()) {
        qDebug() << "Audio device (" + id + ")not found";
        return nullptr;
    }

    return plugin(it->pluginName());
}

Stream *Client::openOutput(const DeviceInfo::Id &id, QIODevice *source, const Format &format)
{
    auto targetPlugin = pluginForDevice(id);
    if (!targetPlugin) {
        return nullptr;
    }
    return m_outputs.open(id, source, format, [targetPlugin, id](QIODevice *endpoint, const Format &requested) {
        return targetPlugin->open(id, Plugin::Direction::Output, requested, endpoint);
    });
}

bool Client::eventAudioOutputSupported(const DeviceInfo::Id &id) const
{
    return std::any_of(m_deviceList.cbegin(), m_deviceList.cend(), [&id](const auto &device) {
        return device.id() == id && !device.outputChannels().isEmpty() &&
               (device.pluginName() == "CoreAudio" || device.pluginName() == "WASAPI");
    });
}

QString Client::outputDeviceKey(const DeviceInfo::Id &id) const
{
    if (!eventAudioOutputSupported(id))
        return {};
    const auto backend = pluginForDevice(id);
    return backend ? backend->deviceKey(id) : QString{};
}

Format Client::deviceInputFormat(const DeviceInfo::Id &id) const
{
    auto targetPlugin = pluginForDevice(id);
    if (!targetPlugin) {
        return {};
    }
    return targetPlugin->deviceFormat(id, Plugin::Direction::Input);
}

Stream *Client::openInput(const DeviceInfo::Id &id, InputDevice *source, const Format &format)
{
    m_inputStarted = true;
    if (m_inputOpener && workerInputSupported(id)) {
        return m_inputs.open(id, source, format, [this, id](InputDevice *endpoint, const Format &requested) {
            return m_inputOpener(id, endpoint, requested);
        });
    }
    auto targetPlugin = pluginForDevice(id);
    if (!targetPlugin) {
        return nullptr;
    }
    return m_inputs.open(id, source, format, [targetPlugin, id](InputDevice *endpoint, const Format &requested) {
        return targetPlugin->open(id, Plugin::Direction::Input, requested, endpoint);
    });
}

InputGainInfo Client::inputGainInfo(const DeviceInfo::Id &id, int channel) const
{
    const auto targetPlugin = pluginForDevice(id);
    if (!targetPlugin || channel < 0)
        return {};
    const auto format = targetPlugin->deviceFormat(id, Plugin::Direction::Input);
    if (!format.isValid() ||
        static_cast<unsigned int>(channel) >= format.channelCount)
        return {};
    return targetPlugin->inputGainInfo(id, channel);
}

QList<InputGainInfo> Client::inputGainInfos(const DeviceInfo::Id &id, int channel) const
{
    const auto targetPlugin = pluginForDevice(id);
    if (!targetPlugin || channel < 0)
        return {};
    const auto format = targetPlugin->deviceFormat(id, Plugin::Direction::Input);
    if (!format.isValid() ||
        static_cast<unsigned int>(channel) >= format.channelCount)
        return {};
    return targetPlugin->inputGainInfos(id, channel);
}

bool Client::setInputGain(const DeviceInfo::Id &id, int channel, double valueDb, QString &error)
{
    error.clear();
    const auto targetPlugin = pluginForDevice(id);
    const auto info = inputGainInfo(id, channel);
    if (!targetPlugin || !info.available || !info.settable || !info.hardwareProven ||
        info.shared || info.channel != channel) {
        error = tr("Only a verified physical input gain dedicated to the selected channel can be changed.");
        return false;
    }
    if (!std::isfinite(valueDb) || valueDb < info.minimumDb || valueDb > info.maximumDb) {
        error = tr("The requested input gain is outside the device's available range.");
        return false;
    }
    return targetPlugin->setInputGain(id, channel, valueDb, error);
}

bool Client::workerInputSupported(const DeviceInfo::Id &id) const
{
    return std::any_of(m_deviceList.cbegin(), m_deviceList.cend(), [&id](const auto &device) {
        return device.id() == id && !device.inputChannels().isEmpty() && device.pluginName() != "ASIO";
    });
}

QString Client::inputDeviceKey(const DeviceInfo::Id &id) const
{
    const auto backend = pluginForDevice(id);
    return backend ? backend->deviceKey(id) : QString{};
}

DeviceInfo::Id Client::inputDeviceId(const QString &key) const
{
    if (!key.isEmpty()) {
        for (const auto &device : m_deviceList) {
            if (device.inputChannels().isEmpty())
                continue;
            const auto backend = plugin(device.pluginName());
            if (backend && backend->deviceKey(device.id()) == key)
                return device.id();
        }
    }
    qWarning() << "Shared audio input device key is unavailable:" << key;
    return {};
}

bool Client::setInputOpener(const InputOpener &opener)
{
    if (m_inputStarted || !opener) {
        qWarning("The input owner must be configured before opening any audio inputs.");
        return false;
    }
    m_inputOpener = opener;
    return true;
}

} // namespace audio
