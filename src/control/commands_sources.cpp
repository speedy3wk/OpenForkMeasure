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

bool safeSourceLink(const Shared::Source& target, const Shared::Source& candidate)
{
    if (!candidate)
        return true;
    constexpr int maxGraphSteps = 8192;
    QVector<QPair<Shared::Source, bool>> pending{{candidate, false}};
    QSet<const Abstract::Source*> visiting, visited;
    int steps = 0;
    while (!pending.isEmpty()) {
        if (++steps > maxGraphSteps)
            return false;
        const auto frame = pending.takeLast();
        const auto node = frame.first;
        if (!node)
            continue;
        if (frame.second) {
            visiting.remove(node.get());
            visited.insert(node.get());
            continue;
        }
        if (node == target || visiting.contains(node.get()))
            return false;
        if (visited.contains(node.get()))
            continue;
        visiting.insert(node.get());
        pending.append({node, true});
        if (const auto composite = std::dynamic_pointer_cast<Union>(node)) {
            for (const auto& input : composite->sources()) {
                if (pending.size() >= maxGraphSteps)
                    return false;
                pending.append({input, false});
            }
        } else if (const auto window = std::dynamic_pointer_cast<Windowing>(node)) {
            pending.append({window->source(), false});
        }
    }
    if (std::dynamic_pointer_cast<Union>(target)) {
        QVector<Shared::Source> unions{candidate};
        steps = 0;
        while (!unions.isEmpty()) {
            if (++steps > maxGraphSteps)
                return false;
            const auto node = unions.takeLast();
            if (const auto composite = std::dynamic_pointer_cast<Union>(node)) {
                for (const auto& input : composite->sources()) {
                    if (++steps > maxGraphSteps)
                        return false;
                    if (std::dynamic_pointer_cast<Union>(input)) {
                        if (unions.size() >= maxGraphSteps)
                            return false;
                        unions.append(input);
                    }
                }
            }
        }
    }
    return true;
}

bool linkableSource(const Shared::Source& target, const Shared::Source& candidate)
{
    return candidate && !std::dynamic_pointer_cast<remote::Item>(candidate) &&
           !std::dynamic_pointer_cast<Source::Group>(candidate) && safeSourceLink(target, candidate);
}

std::optional<bool> applyCommonSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    if (field == "name" && value.isString() && !value.toString().trimmed().isEmpty() &&
        value.toString().size() <= 200) {
        if (const auto filter = std::dynamic_pointer_cast<FilterSource>(target))
            filter->setAutoName(false);
        if (const auto composite = std::dynamic_pointer_cast<Union>(target))
            composite->setAutoName(false);
        target->setName(value.toString().trimmed());
        return true;
    }
    if (field == "color" && value.isString() && QColor(value.toString()).isValid()) {
        target->setColor(QColor(value.toString()));
        return true;
    }
    if (field == "active" && value.isBool()) {
        target->setActive(value.toBool());
        return true;
    }
    return std::nullopt;
}

std::optional<bool> applyStoredSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto stored = std::dynamic_pointer_cast<Stored>(target);
    if (!stored)
        return std::nullopt;
    if (field == "notes" && value.isString() && value.toString().size() <= 4096)
        stored->setNotes(value.toString());
    else if (field == "polarity" && value.isBool())
        stored->setPolarity(value.toBool());
    else if (field == "inverse" && value.isBool())
        stored->setInverse(value.toBool());
    else if (field == "ignoreCoherence" && value.isBool())
        stored->setIgnoreCoherence(value.toBool());
    else if (field == "gain" && realIn(value, -30, 30))
        stored->setGain(float(value.toDouble()));
    else if (field == "delay" && realIn(value, -100, 100))
        stored->setDelay(float(value.toDouble()));
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyFilterSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto filter = std::dynamic_pointer_cast<FilterSource>(target);
    if (!filter)
        return std::nullopt;
    if (field == "type" && integerIn(value, 0, filter->getAvailableTypes().size() - 1))
        filter->setType(static_cast<Meta::Filter::Type>(value.toInt()));
    else if (field == "mode" && !filter->limited() &&
             integerIn(value, 0, filter->getAvailableModes().size() - 1))
        filter->setMode(static_cast<Meta::Input::Mode>(value.toInt()));
    else if (field == "order" && integerIn(value, 1, 10) && filter->getAvailableOrders().contains(value.toInt()))
        filter->setOrder(value.toInt());
    else if (field == "cornerFrequency" && realIn(value, 1, 96000))
        filter->setCornerFrequency(float(value.toDouble()));
    else if (field == "gain" && filter->isGainAvailable() && realIn(value, -90, 90))
        filter->setGain(float(value.toDouble()));
    else if (field == "q" && filter->isQAvailable() && realIn(value, 0.1, 20))
        filter->setQ(float(value.toDouble()));
    else if (field == "delay" && !filter->limited() && realIn(value, -100, 100))
        filter->setDelay(float(value.toDouble()));
    else if (field == "polarity" && !filter->limited() && value.isBool())
        filter->setPolarity(value.toBool());
    else if (field == "autoName" && value.isBool())
        filter->setAutoName(value.toBool());
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyUnionParameter(const std::shared_ptr<Union>& composite, const QString& field,
                                        const QJsonValue& value)
{
    if (field == "operation" && integerIn(value, 0, 6)) {
        composite->setOperation(static_cast<Union::Operation>(value.toInt()));
        if (value.toInt() == int(Union::Apply))
            composite->setType(Union::Vector);
    } else if (field == "type" && composite->operation() != Union::Apply && integerIn(value, 0, 3)) {
        composite->setType(static_cast<Union::Type>(value.toInt()));
    } else if (field == "count" && integerIn(value, 2, 10)) {
        composite->setCount(value.toInt());
    } else if (field == "autoName" && value.isBool()) {
        composite->setAutoName(value.toBool());
    } else {
        return std::nullopt;
    }
    return true;
}

std::optional<bool> applyWindowingParameter(const std::shared_ptr<Windowing>& window, const QString& field,
                                            const QJsonValue& value)
{
    if (field == "domain" && integerIn(value, 0, 1))
        window->setDomain(static_cast<Meta::Windowing::SourceDomain>(value.toInt()));
    else if (field == "mode" && integerIn(value, 0, window->domain() == Meta::Windowing::Frequency ? 8 : 11))
        window->setMode(static_cast<Meta::Windowing::Mode>(value.toInt()));
    else if (field == "window" && integerIn(value, 0, window->getAvailableWindowTypes().size() - 1))
        window->setWindowFunctionType(static_cast<WindowFunction::Type>(value.toInt()));
    else if (field == "wide" && realIn(value, 0.1, 10000))
        window->setWide(float(value.toDouble()));
    else if (field == "offset" && realIn(value, -2000, 2000))
        window->setOffset(float(value.toDouble()));
    else if (field == "minFrequency" && realIn(value, 0, window->maxFrequency()))
        window->setMinFrequency(float(value.toDouble()));
    else if (field == "maxFrequency" && realIn(value, window->minFrequency(), 96000))
        window->setMaxFrequency(float(value.toDouble()));
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyStandardSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto standard = std::dynamic_pointer_cast<StandardLine>(target);
    if (!standard)
        return std::nullopt;
    if (field == "mode" && integerIn(value, 0, standard->getAvailableModes().size() - 1))
        standard->setMode(value.toInt());
    else if (field == "transformMode" &&
             integerIn(value, 0, standard->getAvailableTransformModes().size() - 1))
        standard->setTransformMode(static_cast<Meta::Input::Mode>(value.toInt()));
    else if (field == "loudness" && realIn(value, 20, 100))
        standard->setLoudness(float(value.toDouble()));
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applyEqualizerSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(target);
    if (!equalizer)
        return std::nullopt;
    if (field == "mode" && integerIn(value, 0, equalizer->getAvailableModes().size() - 1))
        equalizer->setMode(static_cast<Meta::Input::Mode>(value.toInt()));
    else if (field == "size" && integerIn(value, 1, 32))
        equalizer->setSize(value.toInt());
    else
        return std::nullopt;
    return true;
}

std::optional<bool> applySampleRateSetting(const Shared::Source& target, const QString& field, const QJsonValue& value)
{
    const bool hasSampleRate = std::dynamic_pointer_cast<FilterSource>(target) ||
                               std::dynamic_pointer_cast<StandardLine>(target) ||
                               std::dynamic_pointer_cast<Source::Equalizer>(target);
    if (!hasSampleRate || field != "sampleRate" || !integerIn(value, 44100, 192000) ||
        !(value.toInt() == 44100 || value.toInt() == 48000 || value.toInt() == 96000 || value.toInt() == 192000))
        return std::nullopt;
    target->setSampleRate(value.toInt());
    return true;
}

bool applyInputParameter(InputSource& source, const QString& field, const QJsonValue& value)
{
    if (field == "polarity" && value.isBool())
        source.setPolarity(value.toBool());
    else if (field == "gain" && realIn(value, -90, 90)) {
        source.setGain(float(value.toDouble()));
        return source.configurationError().isEmpty();
    } else if (field == "offset" && realIn(value, -90, 90))
        source.setOffset(float(value.toDouble()));
    else if (field == "delay" && integerIn(value, -96000, 96000))
        source.setDelay(value.toInt());
    else if (field == "average" && integerIn(value, 1, 100))
        source.setAverage(value.toInt());
    else if (field == "mode" && integerIn(value, 0, source.getAvailableModes().size() - 1))
        source.setMode(QVariant(value.toInt()));
    else if (field == "averageType" && integerIn(value, 0, 2))
        source.setAverageType(QVariant(value.toInt()));
    else if (field == "levelResponse" && integerIn(value, 0, 1))
        source.setLevelResponse(QVariant(value.toInt()));
    else if (field == "filtersFrequency" && integerIn(value, 0, 2))
        source.setFiltersFrequency(QVariant(value.toInt()));
    else if (field == "window" && integerIn(value, 0, source.getAvailableWindowTypes().size() - 1))
        source.setWindowFunctionType(QVariant(value.toInt()));
    else if (field == "inputFilter" && integerIn(value, 0, source.getAvailableInputFilters().size() - 1))
        source.setInputFilter(QVariant(value.toInt()));
    else if (field == "calibration" && value.isBool() && (!value.toBool() || source.calibrationLoaded()))
        source.setCalibration(value.toBool());
    else if (field == "resetAverage" && value.isNull())
        source.resetAverage();
    else if (field == "autoGain" && realIn(value, -140, 0)) {
        source.applyAutoGain(float(value.toDouble()));
        return source.configurationError().isEmpty();
    } else
        return false;
    return true;
}

} // namespace

Shared::Source Commands::sourceSettingTarget(const QJsonObject& arguments, const QUuid& sourceId) const
{
    auto target = m_sources->getByUUid(sourceId);
    if (!arguments.contains("bandIndex"))
        return target;
    const auto parent = std::dynamic_pointer_cast<Source::Equalizer>(target);
    const auto band = arguments.value("bandIndex");
    const auto bandIndex = band.toInt(-1);
    const QSet<QString> fields{"name", "color", "active", "type", "order", "cornerFrequency", "gain", "q", "autoName"};
    if (!parent || !band.isDouble() || band.toDouble() != double(bandIndex) || bandIndex < 0 ||
        bandIndex >= int(parent->size()) || !fields.contains(argString(arguments, "field")))
        return {};
    return parent->sourceList()->get_ref(bandIndex);
}

bool Commands::frozenByPreparation(const QUuid& sourceId) const
{
    bool frozen = false;
    for (const auto& entry : m_workspace->measurements()) {
        const auto measurement = entry.toMap();
        if (measurement.value("state").toString() != "preparing" &&
            measurement.value("state").toString() != "recording-requested")
            continue;
        for (const auto& point : measurement.value("points").toList())
            frozen |= QUuid(point.toMap().value("snapshot").toMap().value("sourceId").toString()) == sourceId;
    }
    return frozen;
}

QString Commands::sourceChangeBlocker(const QJsonObject& arguments, const Shared::Source& target,
                                          bool frozen) const
{
    const auto statusTime = QDateTime::fromString(m_worker->lastUpdateUtc(), Qt::ISODateWithMs);
    if (!target || std::dynamic_pointer_cast<remote::Item>(target))
        return tr("Select an existing local host source.");
    if (!confirmed(arguments))
        return tr("Source changes require explicit confirmation.");
    if (m_worker->connectionState() != "ready" || !statusTime.isValid() ||
        statusTime.msecsTo(QDateTime::currentDateTimeUtc()) > 5000 ||
        !m_worker->statusSnapshot().hasActiveMeasurements)
        return tr("A current worker status is required for source changes.");
    if (m_worker->statusSnapshot().activeMeasurements != 0 || frozen)
        return tr("Source changes are locked by an active capture or frozen preparation.");
    return {};
}

bool Commands::storeSourceCopy(Abstract::Source& source) const
{
    const auto saved = source.store();
    if (!saved)
        return false;
    saved->setActive(true);
    m_sources->appendItem(saved, true);
    return true;
}

std::optional<bool> Commands::applyUnionSetting(const Shared::Source& target, const QString& field,
                                                    const QJsonValue& value, QString& error) const
{
    const auto composite = std::dynamic_pointer_cast<Union>(target);
    if (!composite)
        return std::nullopt;
    if (const auto handled = applyUnionParameter(composite, field, value))
        return handled;
    if (field != "input" || !value.isObject())
        return std::nullopt;
    const auto input = value.toObject();
    const auto index = input.value("index").toInt(-1);
    const auto inputId = input.value("sourceId").toString();
    const auto id = QUuid(inputId);
    const auto candidate = id.isNull() ? Shared::Source() : m_sources->getByUUid(id);
    bool linked = false;
    if (input.value("sourceId").isString() && index >= 0 && index < composite->count() &&
        (inputId.isEmpty() || linkableSource(target, candidate)))
        linked = composite->setSource(index, candidate);
    if (!linked)
        error = tr("Select an available host source without a cycle or an overly complex source graph.");
    return linked;
}

std::optional<bool> Commands::applyWindowingSetting(const Shared::Source& target, const QString& field,
                                                        const QJsonValue& value, QString& error) const
{
    const auto window = std::dynamic_pointer_cast<Windowing>(target);
    if (!window)
        return std::nullopt;
    if (const auto handled = applyWindowingParameter(window, field, value))
        return handled;
    if (field != "input" || !value.isString())
        return std::nullopt;
    const auto candidate = m_sources->getByUUid(QUuid(value.toString()));
    const bool linked = value.toString().isEmpty() || linkableSource(target, candidate);
    if (linked)
        window->setSource(candidate);
    else
        error = tr("Select an available host source without a cycle or an overly complex source graph.");
    return linked;
}

bool Commands::applyInputSetting(const std::shared_ptr<InputSource>& source, const QString& field,
                                     const QJsonValue& value) const
{
    if (applyInputParameter(*source, field, value))
        return true;
    if (field == "store" && value.isNull())
        return storeSourceCopy(*source);
    if (field == "deviceId" && value.isString()) {
        for (const auto& device : devices()) {
            if (device.id() == value.toString() && !device.inputChannels().isEmpty()) {
                source->setDeviceId(device.id());
                return source->deviceId() == device.id();
            }
        }
    } else if ((field == "dataChanel" || field == "referenceChanel") && value.isDouble()) {
        for (const auto& device : devices()) {
            if (device.id() == source->deviceId() && integerIn(value, 0, device.inputChannels().size())) {
                if (field == "dataChanel")
                    source->setDataChanel(value.toInt());
                else
                    source->setReferenceChanel(value.toInt());
                return true;
            }
        }
    }
    return false;
}

CommandResult Commands::applySourceSetting(const Shared::Source& target, const QString& field,
                                                             const QJsonValue& value) const
{
    QString error;
    const auto source = std::dynamic_pointer_cast<InputSource>(target);
    std::optional<bool> handled = applyCommonSetting(target, field, value);
    if (!handled)
        handled = applyStoredSetting(target, field, value);
    if (!handled)
        handled = applyFilterSetting(target, field, value);
    if (!handled)
        handled = applyUnionSetting(target, field, value, error);
    if (!handled)
        handled = applyWindowingSetting(target, field, value, error);
    if (!handled)
        handled = applyStandardSetting(target, field, value);
    if (!handled)
        handled = applyEqualizerSetting(target, field, value);
    if (!handled)
        handled = applySampleRateSetting(target, field, value);
    if (!handled && field == "store" && value.isNull() &&
        (std::dynamic_pointer_cast<FilterSource>(target) || std::dynamic_pointer_cast<Windowing>(target) ||
         std::dynamic_pointer_cast<Union>(target)))
        handled = storeSourceCopy(*target);
    const bool ok = handled ? *handled : source ? applyInputSetting(source, field, value) : false;
    if (ok)
        return commandCompleted();
    if (error.isEmpty()) {
        if (!handled && !source)
            error = tr("This host source does not support that control.");
        else
            error = ((field == "gain" || field == "autoGain") && source &&
                      !source->configurationError().isEmpty())
                        ? source->configurationError()
                        : tr("Invalid or unavailable source setting. Calibration files and archives must be managed locally on the host.");
    }
    return commandFailed(error);
}

CommandResult Commands::commandSetSource(const QJsonObject& arguments) const
{
    if (!m_sources || !m_worker || !m_workspace)
        return commandFailed(tr("Workspace unavailable."));
    const auto sourceId = QUuid(argString(arguments, "sourceId"));
    const auto target = sourceSettingTarget(arguments, sourceId);
    const auto blocker = sourceChangeBlocker(arguments, target, frozenByPreparation(sourceId));
    if (!blocker.isEmpty())
        return commandFailed(blocker);
    return applySourceSetting(target, argString(arguments, "field"), arguments.value("value"));
}


} // namespace control
