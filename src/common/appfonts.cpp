/**
 *  OpenForkMeasure
 *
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
#include "appfonts.h"

#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>

namespace appfonts {

bool install()
{
    bool loaded = true;
    for (const auto* file : {":/fonts/Roboto/Regular.ttf", ":/fonts/Roboto/Bold.ttf", ":/fonts/Roboto/BoldItalic.ttf",
                             ":/fonts/Roboto/Italic.ttf", ":/fonts/osm.ttf"})
        loaded = QFontDatabase::addApplicationFont(QString::fromLatin1(file)) >= 0 && loaded;
    QFont font = QGuiApplication::font();
    font.setFamilies({QStringLiteral("Roboto")});
    QGuiApplication::setFont(font);
    return loaded;
}

} // namespace appfonts
