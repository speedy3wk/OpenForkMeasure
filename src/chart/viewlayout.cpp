#include "viewlayout.h"

#include "common/settings.h"
#include "model/metertablemodel.h"
#include "source/sourcelist.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <functional>

namespace Chart
{

ViewLayoutNode::ViewLayoutNode(const QJsonObject& node, QObject* parent)
    : QObject(parent), m_kind(node.value(QStringLiteral("kind")).toString()),
      m_id(node.value(QStringLiteral("id")).toString()),
      m_orientation(node.value(QStringLiteral("orientation")).toString()),
      m_ratio(node.value(QStringLiteral("ratio")).toDouble())
{
    const auto first = node.value(QStringLiteral("first")).toObject();
    const auto second = node.value(QStringLiteral("second")).toObject();
    if (!first.isEmpty())
        m_first = new ViewLayoutNode(first, this);
    if (!second.isEmpty())
        m_second = new ViewLayoutNode(second, this);
}

ViewLayoutOptions ViewLayoutOptions::fromJson(const QJsonObject& options)
{
    ViewLayoutOptions result;
    result.historyNavigatorHeight = options.value(QStringLiteral("historyNavigatorHeight")).toDouble();
    return result;
}

ViewLayoutPreset ViewLayoutPreset::fromVariantMap(const QVariantMap& preset)
{
    ViewLayoutPreset result;
    result.rawMap = preset;
    result.id = preset.value("id").toString();
    result.name = preset.value("name").toString();
    result.builtin = preset.value("builtin").toBool();
    result.node = QJsonObject::fromVariantMap(preset.value("node").toMap());
    result.charts = QJsonArray::fromVariantList(preset.value("charts").toList());
    return result;
}

QVariantMap ViewLayoutPreset::toVariantMap() const
{
    if (!rawMap.isEmpty())
        return rawMap;
    return {{"id", id},
            {"name", name},
            {"builtin", builtin},
            {"node", node.toVariantMap()},
            {"charts", charts.toVariantList()}};
}

bool ViewLayoutPreset::operator==(const ViewLayoutPreset& other) const
{
    return id == other.id && name == other.name && builtin == other.builtin && node == other.node &&
           charts == other.charts && rawMap == other.rawMap;
}
namespace
{

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QJsonObject chartNode(const QString& id = newId())
{
    return {{"kind", "chart"}, {"id", id}};
}

QJsonObject splitNode(const QString& orientation, const QJsonObject& first, const QJsonObject& second,
                      double ratio = 0.5)
{
    return {{"kind", "split"}, {"id", newId()},  {"orientation", orientation},
            {"ratio", ratio},  {"first", first}, {"second", second}};
}

QByteArray json(const QJsonValue& value)
{
    return value.isArray() ? QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)
                           : QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
}

bool validateNode(const QJsonObject& node, QSet<QString>& ids, QStringList& charts, int depth = 0)
{
    const auto id = node.value("id").toString();
    if (depth > 128 || QUuid(id).isNull() || ids.contains(id))
        return false;
    ids.insert(id);
    const auto kind = node.value("kind").toString();
    if (kind == "chart") {
        charts.append(id);
        return true;
    }
    const auto orientation = node.value("orientation").toString();
    const auto ratio = node.value("ratio");
    if (kind != "split" || (orientation != "horizontal" && orientation != "vertical") || !ratio.isDouble() ||
        !std::isfinite(ratio.toDouble()) || ratio.toDouble() <= 0 || ratio.toDouble() >= 1 ||
        !node.value("first").isObject() || !node.value("second").isObject())
        return false;
    return validateNode(node.value("first").toObject(), ids, charts, depth + 1) &&
           validateNode(node.value("second").toObject(), ids, charts, depth + 1);
}

QStringList layoutCharts(const QJsonObject& layout)
{
    QSet<QString> ids;
    QStringList charts;
    if (!validateNode(layout, ids, charts))
        return {};
    return charts;
}

bool replaceChart(QJsonObject& node, const QString& id,
                  const std::function<QJsonObject(const QJsonObject&)>& replacement)
{
    if (node.value("kind") == "chart") {
        if (node.value("id").toString() != id)
            return false;
        node = replacement(node);
        return true;
    }
    for (const auto* key : {"first", "second"}) {
        auto child = node.value(QLatin1String(key)).toObject();
        if (replaceChart(child, id, replacement)) {
            node[QLatin1String(key)] = child;
            return true;
        }
    }
    return false;
}

bool removeChartNode(QJsonObject& node, const QString& id, QJsonObject& removed)
{
    if (node.value("kind") == "chart") {
        if (node.value("id").toString() != id)
            return false;
        removed = node;
        node = {};
        return true;
    }
    for (const auto* key : {"first", "second"}) {
        auto child = node.value(QLatin1String(key)).toObject();
        if (removeChartNode(child, id, removed)) {
            if (child.isEmpty())
                node = node.value(QLatin1String(QLatin1String(key) == QLatin1String("first") ? "second" : "first"))
                           .toObject();
            else
                node[QLatin1String(key)] = child;
            return true;
        }
    }
    return false;
}

bool updateRatio(QJsonObject& node, const QString& id, double ratio)
{
    if (node.value("kind") != "split")
        return false;
    if (node.value("id").toString() == id) {
        node["ratio"] = ratio;
        return true;
    }
    for (const auto* key : {"first", "second"}) {
        auto child = node.value(QLatin1String(key)).toObject();
        if (updateRatio(child, id, ratio)) {
            node[QLatin1String(key)] = child;
            return true;
        }
    }
    return false;
}

QString chartGroup(const QString& prefix, const QString& id)
{
    return prefix + QStringLiteral("/charts/") + id;
}

QString factoryPrefix()
{
    return QStringLiteral("factory:");
}

// Factory chart ids are derived from the scope, so a factory layout always
// addresses the same chart settings and re-applying it restores them.
bool expandFactoryNode(const QVariantMap& node, const QString& seed, const QVariantList& charts, QJsonObject& result,
                       QJsonObject& settings, int depth = 0)
{
    static const QUuid space(QStringLiteral("{8f8b2a0c-6a4e-4f0e-9d55-0f7c5b8e1a31}"));
    const auto id = QUuid::createUuidV5(space, seed).toString(QUuid::WithoutBraces);
    if (depth > 16)
        return false;
    if (node.contains(QStringLiteral("chart"))) {
        bool ok = false;
        const int index = node.value(QStringLiteral("chart")).toInt(&ok);
        if (!ok || index < 0 || index >= charts.size() || settings.contains(id))
            return false;
        result = chartNode(id);
        settings.insert(id, QJsonObject::fromVariantMap(charts.at(index).toMap()));
        return true;
    }
    QJsonObject first;
    QJsonObject second;
    if (!expandFactoryNode(node.value(QStringLiteral("first")).toMap(), seed + QStringLiteral("/1"), charts, first,
                           settings, depth + 1) ||
        !expandFactoryNode(node.value(QStringLiteral("second")).toMap(), seed + QStringLiteral("/2"), charts, second,
                           settings, depth + 1))
        return false;
    result = {{"kind", "split"},
              {"id", id},
              {"orientation", node.value(QStringLiteral("orientation")).toString()},
              {"ratio", node.value(QStringLiteral("ratio"), 0.5).toDouble()},
              {"first", first},
              {"second", second}};
    return true;
}

} // namespace

ViewLayout::ViewLayout(QObject* parent, const QString& prefix)
    : QObject(parent), m_layout(chartNode()), m_prefix(prefix)
{
}

Settings* ViewLayout::settings() const
{
    return m_settings;
}

void ViewLayout::setSettingsPrefix(const QString& prefix)
{
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_-]+(?:/[A-Za-z0-9_-]+)*$"));
    if (!valid.match(prefix).hasMatch()) {
        fail(tr("Invalid chart layout settings scope."));
        return;
    }
    if (m_prefix == prefix)
        return;
    emit aboutToReplaceLayout();
    m_prefix = prefix;
    emit settingsPrefixChanged();
    auto* settings = m_settings;
    m_settings = nullptr;
    setSettings(settings);
}

void ViewLayout::setFixedSources(bool fixed)
{
    if (m_fixedSources == fixed)
        return;
    m_fixedSources = fixed;
    emit fixedSourcesChanged();
}

void ViewLayout::setSettings(Settings* settings)
{
    if (m_settings == settings)
        return;
    m_settings = settings;
    m_layout = chartNode();
    m_options = {};
    m_presets = {};
    m_currentPresetId.clear();
    m_fresh = false;
    if (m_settings) {
        const auto savedOptions = m_settings->value(m_prefix + "/options").toByteArray();
        if (!savedOptions.isEmpty()) {
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(savedOptions, &error);
            if (error.error != QJsonParseError::NoError || !document.isObject())
                fail(tr("The saved layout options are invalid."));
            else
                m_options = document.object();
        }
        const auto savedLayout = m_settings->value(m_prefix + "/layout").toByteArray();
        if (!savedLayout.isEmpty()) {
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(savedLayout, &error);
            if (error.error != QJsonParseError::NoError || !document.isObject() ||
                layoutCharts(document.object()).isEmpty()) {
                fail(tr("The saved layout is invalid; a new layout was opened."));
            } else {
                m_layout = document.object();
            }
        } else if (!m_settings->setPersistentValue(m_prefix + "/layout", json(m_layout))) {
            fail(tr("Could not save the initial layout."));
        } else {
            m_fresh = true;
        }
        const auto savedPresets = m_settings->value(m_prefix + "/presets").toByteArray();
        if (!savedPresets.isEmpty()) {
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(savedPresets, &error);
            if (error.error != QJsonParseError::NoError || !document.isArray())
                fail(tr("The saved layouts could not be read."));
            else
                m_presets = document.array();
        }
        const auto current = m_settings->value(m_prefix + "/currentPreset").toString();
        // Factory layouts may arrive after the scope; they are checked once
        // the deferred load step runs.
        if (builtinPreset(current) || !findPreset(current).isEmpty())
            m_currentPresetId = current;
    }
    m_quickIds.clear();
    if (m_settings) {
        const auto savedQuickIds = m_settings->value(m_prefix + "/quickIds").toStringList();
        QSet<QUuid> seen;
        for (const auto& id : savedQuickIds) {
            const QUuid uuid(id);
            if (uuid.isNull() || seen.contains(uuid)) {
                m_quickIds.clear();
                fail(tr("The saved quick layouts are invalid."));
                break;
            }
            seen.insert(uuid);
            m_quickIds.append(id);
        }
    }
    for (const auto& id : chartIds())
        if (!m_quickIds.contains(id))
            m_quickIds.append(id);
    saveQuickIds();
    syncLayoutEntry();
    emit settingsChanged();
    emit layoutChanged();
    emit optionsChanged();
    emit structureChanged();
    emit presetsChanged();
    emit currentPresetChanged();
    scheduleFactoryCheck();
}

void ViewLayout::scheduleFactoryCheck()
{
    const auto generation = ++m_loadGeneration;
    QMetaObject::invokeMethod(
        this,
        [this, generation]() {
            if (generation != m_loadGeneration || !m_settings)
                return;
            // A fresh scope waits for its factory layouts, which may arrive later
            // than the scope; any layout change by the user ends the wait.
            if (m_fresh && !m_factorySpec.isEmpty())
                applyFactoryDefault();
            else if (!m_fresh && builtinPreset(m_currentPresetId) && findPreset(m_currentPresetId).isEmpty())
                setCurrentPresetId({});
        },
        Qt::QueuedConnection);
}

void ViewLayout::setFactoryPresets(const QVariantList& presets)
{
    if (m_factorySpec == presets)
        return;
    m_factorySpec = presets;
    emit factoryPresetsChanged();
    emit presetsChanged();
    if (m_settings)
        scheduleFactoryCheck();
}

QJsonArray ViewLayout::factoryLayouts() const
{
    static const QRegularExpression validId(QStringLiteral("^[A-Za-z0-9_-]+$"));
    QJsonArray result;
    for (const auto& entry : m_factorySpec) {
        const auto spec = entry.toMap();
        const auto id = spec.value(QStringLiteral("id")).toString();
        QJsonObject layout;
        QJsonObject charts;
        if (!validId.match(id).hasMatch() ||
            !expandFactoryNode(spec.value(QStringLiteral("node")).toMap(), m_prefix + QLatin1Char('/') + id,
                               spec.value(QStringLiteral("charts")).toList(), layout, charts) ||
            layoutCharts(layout).isEmpty()) {
            qWarning().noquote() << "Chart layout: ignoring the invalid factory layout" << id;
            continue;
        }
        result.append(
            QJsonObject{{"id", factoryPrefix() + id},
                        {"name", spec.value(QStringLiteral("name")).toString()},
                        {"layout", layout},
                        {"charts", charts},
                        {"options", QJsonObject::fromVariantMap(spec.value(QStringLiteral("options")).toMap())}});
    }
    return result;
}

QList<ViewLayoutPreset> ViewLayout::presetEntries() const
{
    QList<ViewLayoutPreset> result;
    const auto values = presets();
    result.reserve(values.size());
    for (const auto& value : values)
        result.append(ViewLayoutPreset::fromVariantMap(value.toMap()));
    return result;
}

QList<ViewLayoutPreset> ViewLayout::factoryPresetEntries() const
{
    QList<ViewLayoutPreset> result;
    result.reserve(m_factorySpec.size());
    for (const auto& value : m_factorySpec)
        result.append(ViewLayoutPreset::fromVariantMap(value.toMap()));
    return result;
}

void ViewLayout::setFactoryPresetEntries(const QList<ViewLayoutPreset>& presets)
{
    QVariantList result;
    result.reserve(presets.size());
    for (const auto& preset : presets)
        result.append(preset.toVariantMap());
    setFactoryPresets(result);
}

QJsonObject ViewLayout::findPreset(const QString& id) const
{
    if (id.isEmpty())
        return {};
    if (id.startsWith(factoryPrefix())) {
        for (const auto& entry : factoryLayouts())
            if (entry.toObject().value("id").toString() == id)
                return entry.toObject();
        return {};
    }
    const int index = presetIndex(id);
    return index < 0 ? QJsonObject{} : m_presets.at(index).toObject();
}

bool ViewLayout::builtinPreset(const QString& id) const
{
    return id.startsWith(factoryPrefix());
}

SourceList* ViewLayout::sources() const
{
    return m_sources;
}

void ViewLayout::setSources(SourceList* sources)
{
    if (m_sources == sources)
        return;
    m_sources = sources;
    emit sourcesChanged();
}

QVariantMap ViewLayout::layout() const
{
    return m_layout.toVariantMap();
}
QVariantMap ViewLayout::options() const
{
    return m_options.toVariantMap();
}
ViewLayoutOptions ViewLayout::optionEntries() const
{
    return ViewLayoutOptions::fromJson(m_options);
}
int ViewLayout::count() const
{
    return static_cast<int>(chartIds().size());
}
QStringList ViewLayout::chartIds() const
{
    return layoutCharts(m_layout);
}
QString ViewLayout::currentPresetId() const
{
    return m_currentPresetId;
}
QString ViewLayout::lastError() const
{
    return m_error;
}

QVariantList ViewLayout::presets() const
{
    QVariantList result;
    for (const auto& value : factoryLayouts()) {
        const auto preset = value.toObject();
        result.append(QVariantMap{
            {"id", preset.value("id").toString()}, {"name", preset.value("name").toString()}, {"builtin", true}});
    }
    for (const auto& value : m_presets) {
        const auto preset = value.toObject();
        result.append(QVariantMap{
            {"id", preset.value("id").toString()}, {"name", preset.value("name").toString()}, {"builtin", false}});
    }
    return result;
}

bool ViewLayout::fail(const QString& message)
{
    qWarning().noquote() << "Chart layout:" << message;
    if (m_error != message) {
        m_error = message;
        emit lastErrorChanged();
    }
    return false;
}

void ViewLayout::clearError()
{
    if (!m_error.isEmpty()) {
        m_error.clear();
        emit lastErrorChanged();
    }
}

bool ViewLayout::commitLayout(const QJsonObject& layout, bool structure)
{
    if (!m_settings)
        return fail(tr("Layout settings are unavailable."));
    if (layoutCharts(layout).isEmpty())
        return fail(tr("The layout is invalid."));
    if (layout == m_layout)
        return true;
    if (!m_settings->setPersistentValue(m_prefix + "/layout", json(layout)))
        return fail(tr("Could not save the layout."));
    m_fresh = false;
    m_layout = layout;
    syncLayoutEntry();
    emit layoutChanged();
    if (structure)
        emit structureChanged();
    return true;
}

bool ViewLayout::splitChart(const QString& chartId, const QString& direction)
{
    clearError();
    if (direction != "right" && direction != "below")
        return fail(tr("Choose a horizontal or vertical split."));
    auto next = m_layout;
    const auto added = chartNode();
    const auto orientation = direction == "right" ? QStringLiteral("horizontal") : QStringLiteral("vertical");
    if (!replaceChart(next, chartId,
                      [&](const QJsonObject& current) { return splitNode(orientation, current, added); }))
        return fail(tr("The selected chart is no longer available."));
    if (!commitLayout(next, true))
        return false;
    m_quickIds.append(added.value("id").toString());
    saveQuickIds();
    return true;
}

bool ViewLayout::moveChart(const QString& chartId, const QString& targetId, const QString& edge)
{
    clearError();
    if (chartId == targetId)
        return true;
    if (!chartIds().contains(chartId) || !chartIds().contains(targetId))
        return fail(tr("A chart being moved is no longer available."));
    auto next = m_layout;
    if (edge == "center") {
        const auto temporary = newId();
        replaceChart(next, chartId, [&](const QJsonObject&) { return chartNode(temporary); });
        replaceChart(next, targetId, [&](const QJsonObject&) { return chartNode(chartId); });
        replaceChart(next, temporary, [&](const QJsonObject&) { return chartNode(targetId); });
    } else {
        if (edge != "left" && edge != "right" && edge != "top" && edge != "bottom")
            return fail(tr("Choose a valid chart drop position."));
        QJsonObject moved;
        if (!removeChartNode(next, chartId, moved))
            return fail(tr("The chart could not be moved."));
        const auto orientation =
            edge == "left" || edge == "right" ? QStringLiteral("horizontal") : QStringLiteral("vertical");
        const bool before = edge == "left" || edge == "top";
        if (!replaceChart(next, targetId, [&](const QJsonObject& target) {
                return before ? splitNode(orientation, moved, target) : splitNode(orientation, target, moved);
            }))
            return fail(tr("The chart drop target is no longer available."));
    }
    return commitLayout(next, true);
}

bool ViewLayout::removeChart(const QString& chartId)
{
    clearError();
    if (count() <= 1)
        return fail(tr("At least one chart is required."));
    auto next = m_layout;
    QJsonObject removed;
    if (!removeChartNode(next, chartId, removed))
        return fail(tr("The selected chart is no longer available."));
    if (!commitLayout(next, true))
        return false;
    m_quickIds.removeAll(chartId);
    saveQuickIds();
    return true;
}

bool ViewLayout::quickLayout(int requested)
{
    clearError();
    if (requested < 1 || requested > 3)
        return fail(tr("The quick layout supports one to three charts."));
    auto quickIds = m_quickIds;
    for (const auto& id : chartIds())
        if (!quickIds.contains(id))
            quickIds.append(id);
    while (quickIds.size() < requested)
        quickIds.append(newId());
    auto next = chartNode(quickIds.at(requested - 1));
    for (int i = requested - 2; i >= 0; --i)
        next = splitNode("vertical", chartNode(quickIds.at(i)), next, 1.0 / (requested - i));
    if (!commitLayout(next, true))
        return false;
    m_quickIds = quickIds;
    saveQuickIds();
    return true;
}

bool ViewLayout::setRatios(const QVariantMap& ratios)
{
    clearError();
    auto next = m_layout;
    for (auto it = ratios.cbegin(); it != ratios.cend(); ++it) {
        bool ok = false;
        const double ratio = it.value().toDouble(&ok);
        if (!ok || !std::isfinite(ratio) || ratio <= 0 || ratio >= 1 || !updateRatio(next, it.key(), ratio))
            return fail(tr("A split size is invalid."));
    }
    return commitLayout(next, false);
}

bool ViewLayout::setOption(const QString& key, const QVariant& value)
{
    static const QRegularExpression validKey(QStringLiteral("^[A-Za-z0-9_]+$"));
    clearError();
    if (!m_settings)
        return fail(tr("Layout settings are unavailable."));
    const auto entry = QJsonValue::fromVariant(value);
    const bool finite = !entry.isDouble() || std::isfinite(entry.toDouble());
    if (!validKey.match(key).hasMatch() || !finite || !(entry.isDouble() || entry.isBool() || entry.isString()))
        return fail(tr("A layout option is invalid."));
    auto next = m_options;
    next.insert(key, entry);
    if (next == m_options)
        return true;
    if (!m_settings->setPersistentValue(m_prefix + "/options", json(next)))
        return fail(tr("Could not save the layout options."));
    m_options = next;
    emit optionsChanged();
    return true;
}

int ViewLayout::presetIndex(const QString& id) const
{
    if (id.isEmpty())
        return -1;
    for (int i = 0; i < m_presets.size(); ++i)
        if (m_presets.at(i).toObject().value("id").toString() == id)
            return i;
    return -1;
}

bool ViewLayout::validPresetName(const QString& name, const QString& exceptId)
{
    if (name.trimmed().isEmpty())
        return fail(tr("Enter a name for the layout."));
    for (const auto& entry : factoryLayouts())
        if (entry.toObject().value("name").toString().compare(name.trimmed(), Qt::CaseInsensitive) == 0)
            return fail(tr("A layout with that name already exists."));
    for (const auto& entry : m_presets) {
        const auto preset = entry.toObject();
        if (preset.value("id").toString() != exceptId &&
            preset.value("name").toString().compare(name.trimmed(), Qt::CaseInsensitive) == 0)
            return fail(tr("A layout with that name already exists."));
    }
    return true;
}

QJsonObject ViewLayout::presetSnapshot(const QString& id, const QString& name) const
{
    QJsonObject charts;
    for (const auto& chartId : chartIds()) {
        auto values = m_settings->groupValues(chartGroup(m_prefix, chartId));
        if (m_fixedSources) {
            values.remove(QStringLiteral("selectedSources"));
            const auto keys = values.keys();
            for (const auto& key : keys)
                if (key.endsWith(QLatin1StringView("/source")))
                    values.remove(key);
        }
        charts.insert(chartId, QJsonObject::fromVariantMap(values));
    }
    return {{"id", id}, {"name", name.trimmed()}, {"layout", m_layout}, {"charts", charts}, {"options", m_options}};
}

bool ViewLayout::writePresets(const QJsonArray& presets)
{
    if (!m_settings || !m_settings->setPersistentValue(m_prefix + "/presets", json(presets)))
        return fail(tr("Could not save the layouts."));
    m_presets = presets;
    emit presetsChanged();
    return true;
}

void ViewLayout::setCurrentPresetId(const QString& id)
{
    if (m_currentPresetId == id)
        return;
    m_currentPresetId = id;
    m_settings->setValue(m_prefix + "/currentPreset", id);
    emit currentPresetChanged();
}

void ViewLayout::saveQuickIds()
{
    if (m_settings)
        m_settings->setValue(m_prefix + "/quickIds", m_quickIds);
}

bool ViewLayout::savePreset(const QString& name)
{
    clearError();
    if (!m_settings)
        return fail(tr("Layout settings are unavailable."));
    if (!validPresetName(name))
        return false;
    const auto id = newId();
    auto next = m_presets;
    next.append(presetSnapshot(id, name));
    if (!writePresets(next))
        return false;
    setCurrentPresetId(id);
    return true;
}

bool ViewLayout::updatePreset(const QString& id)
{
    clearError();
    if (builtinPreset(id))
        return fail(tr("Built-in layouts cannot be changed. Save the layout under a new name."));
    const int index = presetIndex(id);
    if (index < 0)
        return fail(tr("The layout no longer exists."));
    auto next = m_presets;
    next[index] = presetSnapshot(id, next.at(index).toObject().value("name").toString());
    if (!writePresets(next))
        return false;
    setCurrentPresetId(id);
    return true;
}

bool ViewLayout::renamePreset(const QString& id, const QString& name)
{
    clearError();
    if (builtinPreset(id))
        return fail(tr("Built-in layouts cannot be renamed."));
    const int index = presetIndex(id);
    if (index < 0)
        return fail(tr("The layout no longer exists."));
    if (!validPresetName(name, id))
        return false;
    auto next = m_presets;
    auto preset = next.at(index).toObject();
    preset["name"] = name.trimmed();
    next[index] = preset;
    return writePresets(next);
}

bool ViewLayout::deletePreset(const QString& id)
{
    clearError();
    if (builtinPreset(id))
        return fail(tr("Built-in layouts cannot be deleted."));
    const int index = presetIndex(id);
    if (index < 0)
        return fail(tr("The layout no longer exists."));
    auto next = m_presets;
    next.removeAt(index);
    if (!writePresets(next))
        return false;
    if (m_currentPresetId == id)
        setCurrentPresetId({});
    return true;
}

void ViewLayout::clearPresetSelection()
{
    clearError();
    if (!m_settings) {
        fail(tr("Layout settings are unavailable."));
        return;
    }
    if (m_currentPresetId.isEmpty())
        return;
    // Going back to the current layout restores the state it had when another
    // layout was selected, as the working state is not a saved layout.
    const auto saved = m_settings->value(m_prefix + "/current").toByteArray();
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(saved, &error);
    if (!saved.isEmpty() &&
        (error.error != QJsonParseError::NoError || !document.isObject() || !applySnapshot(document.object())))
        fail(tr("The previous current layout could not be restored; the shown layout is now the current layout."));
    setCurrentPresetId({});
}

bool ViewLayout::storeCurrentSnapshot()
{
    if (!m_currentPresetId.isEmpty())
        return true;
    if (!m_settings->setPersistentValue(m_prefix + "/current", json(presetSnapshot({}, {}))))
        return fail(tr("Could not keep the current layout."));
    return true;
}

bool ViewLayout::applyFactoryDefault()
{
    m_fresh = false;
    const auto factory = factoryLayouts();
    if (factory.isEmpty())
        return false;
    if (!applySnapshot(factory.first().toObject()))
        return false;
    setCurrentPresetId({});
    m_settings->setValue(m_prefix + "/current", QByteArray());
    return true;
}

bool ViewLayout::resetLayout()
{
    clearError();
    if (!m_settings)
        return fail(tr("Layout settings are unavailable."));
    if (!m_factorySpec.isEmpty())
        return applyFactoryDefault();
    const auto id = newId();
    if (!applySnapshot(QJsonObject{{"layout", chartNode(id)}, {"charts", QJsonObject{{id, QJsonObject{}}}}}))
        return false;
    setCurrentPresetId({});
    m_settings->setValue(m_prefix + "/current", QByteArray());
    return true;
}

bool ViewLayout::copyFrom(ViewLayout* other)
{
    clearError();
    if (!m_settings || !other || other == this || !other->m_settings)
        return fail(tr("Layout settings are unavailable."));
    if (!applySnapshot(other->presetSnapshot({}, {})))
        return false;
    m_fresh = false;
    setCurrentPresetId({});
    return true;
}

bool ViewLayout::validateReferences(const QJsonObject& preset)
{
    const auto layout = preset.value("layout").toObject();
    const auto ids = layoutCharts(layout);
    const auto charts = preset.value("charts").toObject();
    if (!preset.value("options").isUndefined() && !preset.value("options").isObject())
        return fail(tr("The saved layout has invalid options."));
    if (ids.isEmpty() || charts.size() != ids.size())
        return fail(tr("The saved layout has an invalid structure."));

    for (const auto& id : ids) {
        if (!charts.value(id).isObject())
            return fail(tr("The saved layout is missing chart settings."));
        const auto values = charts.value(id).toObject();
        const auto selection = values.value("selectedSources").toString();
        if (!selection.isEmpty()) {
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(selection.toUtf8(), &error);
            if (error.error != QJsonParseError::NoError || !document.isArray())
                return fail(tr("The saved layout has an invalid trace selection."));
            for (const auto& source : document.array()) {
                const QUuid sourceId(source.toString());
                if (!source.isString() || sourceId.isNull() || !m_sources || !m_sources->getByUUid(sourceId))
                    return fail(tr("A trace used by this layout is unavailable. The current layout was not changed."));
            }
        }
        if (values.value("type").toString() == "Numeric") {
            const int rows = values.value("rows").toInt(MeterTableModel::DefaultRows);
            const int columns = values.value("columns").toInt(MeterTableModel::DefaultColumns);
            if (rows < 1 || columns < 1)
                return fail(tr("The saved layout has an invalid numeric meter grid."));
            for (auto it = values.begin(); it != values.end(); ++it) {
                static const QRegularExpression sourceKey(QStringLiteral("^(\\d+)/(\\d+)/source$"));
                const auto match = sourceKey.match(it.key());
                if (!match.hasMatch())
                    continue;
                bool validRow = false;
                bool validColumn = false;
                const int row = match.captured(1).toInt(&validRow);
                const int column = match.captured(2).toInt(&validColumn);
                if (!validRow || !validColumn || row >= rows || column >= columns)
                    continue;
                const QUuid sourceId(it.value().toString());
                if (!sourceId.isNull() && (!m_sources || !m_sources->getByUUid(sourceId)))
                    return fail(tr(
                        "A numeric meter source used by this layout is unavailable. The current layout was not changed."));
            }
        }
    }
    return true;
}

bool ViewLayout::applyPreset(const QString& id)
{
    clearError();
    if (!m_settings)
        return fail(tr("Layout settings are unavailable."));
    const auto preset = findPreset(id);
    if (preset.isEmpty())
        return fail(tr("The layout no longer exists."));
    if (!validateReferences(preset) || !storeCurrentSnapshot() || !applySnapshot(preset))
        return false;
    setCurrentPresetId(id);
    return true;
}

bool ViewLayout::applySnapshot(const QJsonObject& preset)
{
    if (!validateReferences(preset))
        return false;
    const auto nextLayout = preset.value("layout").toObject();
    const auto charts = preset.value("charts").toObject();
    QMap<QString, QVariantMap> groups;
    QMap<QString, QVariantMap> previous;
    for (const auto& chartId : layoutCharts(nextLayout)) {
        const auto group = chartGroup(m_prefix, chartId);
        groups.insert(group, charts.value(chartId).toObject().toVariantMap());
        previous.insert(group, m_settings->groupValues(group));
    }
    if (!m_settings->replaceGroups(groups))
        return fail(tr("Could not restore the chart settings."));
    const auto nextOptions = preset.value("options").toObject();
    if (!m_settings->setPersistentValue(m_prefix + "/options", json(nextOptions)) ||
        !m_settings->setPersistentValue(m_prefix + "/layout", json(nextLayout))) {
        if (!m_settings->replaceGroups(previous) ||
            !m_settings->setPersistentValue(m_prefix + "/options", json(m_options)))
            qWarning("Could not roll back chart settings.");
        return fail(tr("Could not restore the layout."));
    }
    emit aboutToReplaceLayout();
    const bool optionsDiffer = m_options != nextOptions;
    m_options = nextOptions;
    m_layout = nextLayout;
    syncLayoutEntry();
    m_quickIds = chartIds();
    saveQuickIds();
    emit layoutChanged();
    if (optionsDiffer)
        emit optionsChanged();
    emit structureChanged();
    return true;
}

void ViewLayout::syncLayoutEntry()
{
    auto* previous = m_layoutEntry;
    m_layoutEntry = new ViewLayoutNode(m_layout, this);
    if (previous)
        previous->deleteLater();
}

} // namespace Chart
