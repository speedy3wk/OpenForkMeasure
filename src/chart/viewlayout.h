#ifndef CHART_VIEWLAYOUT_H
#define CHART_VIEWLAYOUT_H

#include <QtQml/qqmlregistration.h>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QVariantMap>

class Settings;
class SourceList;
Q_MOC_INCLUDE("common/settings.h")
Q_MOC_INCLUDE("sourcelist.h")

namespace Chart {

class ViewLayout : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(ViewLayout)
    Q_PROPERTY(Settings *settings READ settings WRITE setSettings NOTIFY settingsChanged)
    Q_PROPERTY(SourceList *sources READ sources WRITE setSources NOTIFY sourcesChanged)
    Q_PROPERTY(QVariantMap layout READ layout NOTIFY layoutChanged)
    //! Layout-wide values stored and restored with the layout and its presets, such as the
    //! History navigator height. Keys are letters, digits and underscores.
    Q_PROPERTY(QVariantMap options READ options NOTIFY optionsChanged FINAL)
    Q_PROPERTY(int count READ count NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged FINAL)
    Q_PROPERTY(QString currentPresetId READ currentPresetId NOTIFY currentPresetChanged FINAL)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString settingsPrefix READ settingsPrefix WRITE setSettingsPrefix NOTIFY settingsPrefixChanged)
    Q_PROPERTY(bool fixedSources READ fixedSources WRITE setFixedSources NOTIFY fixedSourcesChanged)
    Q_PROPERTY(QVariantList factoryPresets READ factoryPresets WRITE setFactoryPresets NOTIFY factoryPresetsChanged FINAL)

public:
    //! The prefix keeps the analysis and measurement layouts apart, so each
    //! view keeps its own charts and presets.
    explicit ViewLayout(QObject *parent = nullptr, const QString &prefix = QStringLiteral("analysis"));

    Settings *settings() const;
    void setSettings(Settings *settings);
    SourceList *sources() const;
    void setSources(SourceList *sources);
    QVariantMap layout() const;
    QVariantMap options() const;
    int count() const;
    QVariantList presets() const;
    QString currentPresetId() const;
    QString lastError() const;
    QString settingsPrefix() const { return m_prefix; }
    void setSettingsPrefix(const QString &prefix);
    bool fixedSources() const { return m_fixedSources; }
    void setFixedSources(bool fixed);
    QVariantList factoryPresets() const { return m_factorySpec; }
    //! Read-only layouts shipped with the app. Each entry has an id, a name,
    //! a compact layout tree ({"chart": index} or {"orientation", "ratio",
    //! "first", "second"}) and a "charts" list of chart settings. The first
    //! one is the first-start and reset layout of this scope.
    void setFactoryPresets(const QVariantList &presets);

    Q_INVOKABLE QStringList chartIds() const;
    Q_INVOKABLE bool splitChart(const QString &chartId, const QString &direction);
    Q_INVOKABLE bool moveChart(const QString &chartId, const QString &targetId, const QString &edge);
    Q_INVOKABLE bool removeChart(const QString &chartId);
    Q_INVOKABLE bool quickLayout(int count);
    Q_INVOKABLE bool setRatios(const QVariantMap &ratios);
    Q_INVOKABLE bool setOption(const QString &key, const QVariant &value);

    Q_INVOKABLE bool savePreset(const QString &name);
    Q_INVOKABLE bool updatePreset(const QString &id);
    Q_INVOKABLE bool renamePreset(const QString &id, const QString &name);
    Q_INVOKABLE bool deletePreset(const QString &id);
    Q_INVOKABLE bool applyPreset(const QString &id);
    Q_INVOKABLE void clearPresetSelection();
    //! Replaces the working layout with the first factory layout (or one
    //! empty chart) and selects it as the current layout. Saved layouts stay.
    Q_INVOKABLE bool resetLayout();
    //! Takes over the working layout and the chart settings of another view,
    //! e.g. for a new window that starts like the current one. Saved layouts stay separate.
    Q_INVOKABLE bool copyFrom(Chart::ViewLayout *other);

signals:
    void settingsChanged();
    void sourcesChanged();
    void layoutChanged();
    void optionsChanged();
    void structureChanged();
    void aboutToReplaceLayout();
    void presetsChanged();
    void currentPresetChanged();
    void lastErrorChanged();
    void settingsPrefixChanged();
    void fixedSourcesChanged();
    void factoryPresetsChanged();

private:
    bool fail(const QString &message);
    void clearError();
    bool commitLayout(const QJsonObject &layout, bool structureChanged);
    bool writePresets(const QJsonArray &presets);
    QJsonObject presetSnapshot(const QString &id, const QString &name) const;
    int presetIndex(const QString &id) const;
    QJsonArray factoryLayouts() const;
    QJsonObject findPreset(const QString &id) const;
    bool builtinPreset(const QString &id) const;
    bool applySnapshot(const QJsonObject &preset);
    bool storeCurrentSnapshot();
    bool applyFactoryDefault();
    void scheduleFactoryCheck();
    bool validPresetName(const QString &name, const QString &exceptId = {});
    bool validateReferences(const QJsonObject &preset);
    void setCurrentPresetId(const QString &id);
    void saveQuickIds();

    Settings *m_settings = nullptr;
    SourceList *m_sources = nullptr;
    QJsonObject m_layout;
    QJsonObject m_options;
    QString m_prefix;
    QJsonArray m_presets;
    QVariantList m_factorySpec;
    QStringList m_quickIds;
    QString m_currentPresetId;
    QString m_error;
    bool m_fixedSources = false;
    // No saved layout existed when this scope was loaded.
    bool m_fresh = false;
    quint64 m_loadGeneration = 0;
};

} // namespace Chart

#endif // CHART_VIEWLAYOUT_H
