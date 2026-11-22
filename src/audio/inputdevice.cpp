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
#include "audio/inputdevice.h"

InputDevice::InputDevice(QObject *parent) : QIODevice(parent)
{
}

qint64 InputDevice::writeData(const char *buffer, qint64 size)
{
    if (m_packetCallback)
        m_packetCallback(buffer, size, {});
    if (m_callback) {
        m_callback(buffer, size);
    }
    return size;
}

qint64 InputDevice::writePacket(const char *buffer, qint64 size, const audio::InputTiming &timing)
{
    if (!isWritable()) {
        qWarning("Cannot deliver an audio input packet to a closed or non-writable endpoint.");
        return -1;
    }
    if (m_packetCallback)
        m_packetCallback(buffer, size, timing);
    if (m_callback)
        m_callback(buffer, size);
    return size;
}

qint64 InputDevice::readData(char *data, qint64 maxlen)
{
    Q_UNUSED(data);
    Q_UNUSED(maxlen);

    return -1;
}

void InputDevice::setCallback(const std::function<void(const char *buffer, qint64 size)> &callback)
{
    m_callback = callback;
}

void InputDevice::setPacketCallback(
    const std::function<void(const char *, qint64, const audio::InputTiming &)> &callback)
{
    m_packetCallback = callback;
}
