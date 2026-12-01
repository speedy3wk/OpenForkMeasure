/**
 *  OpenForkMeasure
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef TESTQMLHELPERS_H
#define TESTQMLHELPERS_H

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QUrl>

#include "common/appearance.h"
#include "common/qmlservices.h"
#include "common/settings.h"

// Helpers shared by the QML UI tests. Each test binary embeds its own QML
// resources, so the qrc prefix is set once per test in initTestCase.
namespace TestQmlHelpers {

enum class MeasurementPage {
    Overview,
    Live,
    Setup,
    History,
    Events,
    Summary,
    Recording
};

inline QString &qrcPrefix()
{
    static QString prefix = QStringLiteral("tst_commonui");
    return prefix;
}

// Returns a qrc URL for a test QML file embedded in the running test binary.
inline QUrl inlineUrl(const QString &name)
{
    return QUrl(QStringLiteral("qrc:/") + qrcPrefix() + QLatin1Char('/') + name);
}

// Provides a test Appearance service with the given dark mode setting.
inline void provideTestAppearance(bool darkMode)
{
    static auto *settings = new Settings("qmlTest/appearance");
    static auto *appearance = new Appearance(settings);
    appearance->setDarkMode(darkMode);
    qmlservices::provide(appearance);
}

// Recursively finds a visual child by objectName.
inline QObject *findVisual(QQuickItem *item, const QString &name, bool visibleOnly = false)
{
    if (item->objectName() == name && (!visibleOnly || item->isVisible()))
        return item;
    for (auto *child : item->childItems()) {
        if (auto *found = findVisual(child, name, visibleOnly))
            return found;
    }
    return nullptr;
}

} // namespace TestQmlHelpers

// A numeric meter tile model the QML tests drive directly.
class NumericMeterFixture : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString title MEMBER title CONSTANT)
    Q_PROPERTY(QString value MEMBER value CONSTANT)
    Q_PROPERTY(QString sourceName MEMBER sourceName CONSTANT)
    Q_PROPERTY(QString statusText MEMBER statusText CONSTANT)
    Q_PROPERTY(QString previewText MEMBER previewText CONSTANT)
    Q_PROPERTY(QString previewVerdict MEMBER previewVerdict CONSTANT)
    Q_PROPERTY(QString budget MEMBER budget CONSTANT)
    Q_PROPERTY(QString indication MEMBER indication CONSTANT)
    Q_PROPERTY(float threshold MEMBER threshold CONSTANT)
public:
    QString title = "LAeq Raster 30 min";
    QString value;
    QString sourceName = "Input";
    QString statusText;
    QString previewText;
    QString previewVerdict;
    QString budget;
    QString indication;
    float threshold = 99;
};

#endif // TESTQMLHELPERS_H
