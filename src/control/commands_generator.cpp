#include "control/commands.h"

#include "audio/client.h"
#include "generator.h"
#include "remote/item.h"
#include "source/equalizer.h"
#include "source/filtersource.h"
#include "source/group.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"
#include "source/sourcewindowing.h"
#include "source/standardline.h"
#include "source/stored.h"
#include "source/union.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <utility>

namespace control
{
namespace
{

QString argString(const QJsonObject& arguments, const char* key)
{
    return arguments.value(QLatin1String(key)).toString();
}

bool confirmed(const QJsonObject& arguments)
{
    return arguments.value("confirmed") == QJsonValue(true);
}

bool integerIn(const QJsonValue& value, qsizetype low, qsizetype high)
{
    return value.isDouble() && value.toDouble() == double(value.toInt()) && value.toInt() >= low &&
           value.toInt() <= high;
}

bool realIn(const QJsonValue& value, double low, double high)
{
    return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() >= low && value.toDouble() <= high;
}


} // namespace

QString Commands::generatorChangeBlocker(const QJsonObject& arguments) const
{
    if (!m_generator)
        return tr("The host generator is unavailable.");
    if (!confirmed(arguments))
        return tr("Generator changes require explicit confirmation.");
    const auto statusTime = QDateTime::fromString(m_worker->lastUpdateUtc(), Qt::ISODateWithMs);
    if (m_worker->connectionState() != "ready" || !m_worker->statusSnapshot().hasActiveMeasurements ||
        !statusTime.isValid() || statusTime.msecsTo(QDateTime::currentDateTimeUtc()) > 5000)
        return tr("A current worker status is required for generator changes.");
    if (m_worker->statusSnapshot().activeMeasurements != 0)
        return tr("Generator changes are unavailable during an active recording.");
    return {};
}

CommandResult Commands::setGeneratorDevice(const QString& deviceId) const
{
    bool found = false;
    for (const auto& device : devices())
        found |= device.id() == deviceId && !device.outputChannels().isEmpty();
    if (!found)
        return commandFailed(tr("Select an available host output device."));
    m_generator->setDeviceId(deviceId);
    return commandPending();
}

CommandResult Commands::setGeneratorChannels(const QJsonArray& requested) const
{
    QStringList names;
    for (const auto& device : devices())
        if (device.id() == m_generator->deviceId() && !device.outputChannels().isEmpty())
            names = device.outputChannels();
    QSet<int> channels;
    bool valid = !names.isEmpty() && requested.size() <= names.size();
    for (const auto& channel : requested) {
        const int index = channel.toInt(-1);
        if (!channel.isDouble() || channel.toDouble() != index || index < 0 || index >= names.size() ||
            channels.contains(index))
            valid = false;
        channels.insert(index);
    }
    if (!valid)
        return commandFailed(tr("Select valid, distinct channels on the current host output device."));
    m_generator->setChannels(channels);
    return commandPending();
}

CommandResult Commands::setGeneratorSweep(const QJsonObject& sweep) const
{
    const auto start = sweep.value("start");
    const auto end = sweep.value("end");
    if (!(start.isDouble() && end.isDouble() && start.toDouble() == double(start.toInt()) &&
          end.toDouble() == double(end.toInt()) && start.toInt() >= 20 && end.toInt() <= 20000 &&
          start.toInt() < end.toInt()))
        return commandFailed(tr("Invalid sweep frequency range."));
    m_generator->setStartFrequency(start.toInt());
    m_generator->setEndFrequency(end.toInt());
    return commandPending();
}

bool Commands::applyGeneratorValue(const QString& field, const QJsonValue& value) const
{
    if (field == "enabled" && value.isBool())
        m_generator->setEnabled(value.toBool());
    else if (field == "gain" && value.isDouble() && value.toDouble() >= -140 && value.toDouble() <= 0)
        m_generator->setGain(float(value.toDouble()));
    else if (field == "frequency" && integerIn(value, 0, 192000))
        m_generator->setFrequency(value.toInt());
    else if (field == "type" && integerIn(value, 0, m_generator->getAvailableTypes().size() - 1))
        m_generator->setType(value.toInt());
    else if (field == "duration" && value.isDouble() && value.toDouble() >= 0.5 && value.toDouble() <= 60)
        m_generator->setDuration(float(value.toDouble()));
    else if (field == "evenPolarity" && value.isBool())
        m_generator->setEvenPolarity(value.toBool());
    else
        return false;
    return true;
}

CommandResult Commands::commandSetGenerator(const QJsonObject& arguments)
{
    const auto blocker = generatorChangeBlocker(arguments);
    if (!blocker.isEmpty())
        return commandFailed(blocker);
    const auto field = argString(arguments, "field");
    const auto value = arguments.value("value");
    if (field == "deviceId" && value.isString())
        return setGeneratorDevice(value.toString());
    if (field == "channels" && value.isArray())
        return setGeneratorChannels(value.toArray());
    if (field == "sweep" && value.isObject())
        return setGeneratorSweep(value.toObject());
    if (applyGeneratorValue(field, value))
        return commandPending();
    return commandFailed(tr("Invalid or unsupported generator setting."));
}

} // namespace control
