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
#include "plugin.h"

namespace audio
{

Plugin::Plugin() = default;
Plugin::~Plugin() = default;

QString Plugin::deviceKey(const DeviceInfo::Id& id) const
{
    return id;
}

QJsonObject Plugin::inputGain(const DeviceInfo::Id&, int) const
{
    return {};
}

InputGainControl Plugin::inputGainControl(const DeviceInfo::Id&, int) const
{
    return {};
}

bool Plugin::setInputGain(const DeviceInfo::Id&, int, double)
{
    return false;
}

} // namespace audio
