/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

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
#include "tcpreciever.h"
#include <QTimer>
#include <QtEndian>
#include <array>
#include <cstring>

namespace remote {

TCPReciever::TCPReciever(QTcpSocket *socket) : QObject(socket), m_data(), m_timer(this)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(TIMEOUT);
    connect(&m_timer, &QTimer::timeout, this, &TCPReciever::timeOut);

    if (socket) {
        setSocket(socket);
    }
}

void TCPReciever::setSocket(QTcpSocket *socket)
{
    setParent(socket);
    connect(socket, &QTcpSocket::readyRead, this, &TCPReciever::socketReadyRead);

    m_timer.start();

}

const QByteArray &TCPReciever::data() const noexcept
{
    return m_data;
}

std::array<char, 4> TCPReciever::makeHeader(const QByteArray &data)
{
    std::array<char, 4> a{};
    if (data.size() > MAX_FRAME_SIZE) {
        return a;
    }
    const quint32 size = qToLittleEndian<quint32>(static_cast<quint32>(data.size()));
    std::memcpy(a.data(), &size, sizeof(size));
    return a;
}

void TCPReciever::socketReadyRead()
{
    auto *source = socket();
    if (!source || !source->isReadable()) {
        return;
    }

    while (source->bytesAvailable() > 0) {
        if (m_headerSize < static_cast<qsizetype>(m_header.size())) {
            const auto remaining = static_cast<qint64>(m_header.size()) - m_headerSize;
            const auto read = source->read(m_header.data() + m_headerSize, remaining);
            if (read <= 0) {
                return;
            }
            m_headerSize += read;
            if (m_headerSize < static_cast<qsizetype>(m_header.size())) {
                return;
            }

            quint32 size = 0;
            std::memcpy(&size, m_header.data(), sizeof(size));
            size = qFromLittleEndian(size);
            if (size == 0 || size > static_cast<quint32>(MAX_FRAME_SIZE)) {
                emit frameError();
                return;
            }
            m_expectedSize = static_cast<qint32>(size);
            m_data.reserve(m_expectedSize);
        }

        const auto remaining = static_cast<qint64>(m_expectedSize) - m_data.size();
        const auto chunk = source->read(remaining);
        if (chunk.isEmpty()) {
            return;
        }
        m_data.append(chunk);
        if (m_data.size() == m_expectedSize) {
            m_timer.stop();
            emit readyRead();
            return;
        }
    }
}

QTcpSocket *TCPReciever::socket() const noexcept
{
    return static_cast<QTcpSocket *>(parent());
}

} // namespace remote
