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
#include "wavfile.h"
#include <QtEndian>
#include <QtMath>
#include <QDebug>
#include <QCryptographicHash>
#include <QSaveFile>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace {
constexpr quint64 maximumWaveDataBytes = (quint64(std::numeric_limits<quint32>::max()) - 36) & ~quint64(3);
}

WavFile::WavFile() : m_header(), m_dataPosition(0)
{
}

WavFile::~WavFile()
{
    cancelWrite();
    m_file.close();
}

bool WavFile::load(const QString &fileName)
{
    if (writeDevice())
        return fail(QStringLiteral("Cannot read a WAV file while writing one."));
    m_file.setFileName(fileName);

    if (!m_file.open(QFile::ReadOnly)) {
        qDebug() << m_file.error() << "str:" << m_file.errorString();
        return false;
    }

    auto read = m_file.read(reinterpret_cast<char *>(&m_header.wave), sizeof (m_header.wave));
    if (read != sizeof (m_header.wave)) {
        return false;
    }

    //read next chunk until data
    char chunkId[4];
    unsigned int chunkSize = 0;
    while (m_file.read(chunkId, 4) == 4) {

        m_file.read(reinterpret_cast<char *>(&chunkSize), 4);
        chunkSize = qFromLittleEndian(chunkSize);
        auto qChunkId = QString::fromLocal8Bit(chunkId, 4);

        if (qChunkId == "fmt ") {
            m_file.seek(m_file.pos() - 8);
            m_file.read(reinterpret_cast<char *>(&m_header.format), sizeof (m_header.format));
        } else if (qChunkId == "data") {
            memcpy(m_header.data.id, chunkId, 4);
            m_header.data.size = qToLittleEndian(chunkSize);
            break;
        } else {
            //skip meta data
            m_file.seek(m_file.pos() + chunkSize);
        }
    }
    m_dataPosition = m_file.pos();

    return m_header.valid();
}

bool WavFile::save(const QString &fileName, int sampleRate, const QByteArray &data)
{
    if (data.size() % 4 != 0 || quint64(data.size()) > maximumWaveDataBytes)
        return fail(QStringLiteral("WAV data must contain whole Float32 samples within the RIFF size limit."));
    if (!beginWrite(fileName, sampleRate))
        return false;
    if (!appendBytes(data.constData(), data.size())) {
        cancelWrite();
        return false;
    }
    return finishWrite();
}

bool WavFile::fail(const QString &message)
{
    m_lastError = message;
    qWarning().noquote() << "WAV file:" << message;
    return false;
}

bool WavFile::beginWrite(const QString &fileName, int sampleRate)
{
    return beginWrite(fileName, sampleRate, false);
}

bool WavFile::beginExclusiveWrite(const QString &fileName, int sampleRate)
{
    return beginWrite(fileName, sampleRate, true);
}

QFileDevice *WavFile::writeDevice() const
{
    if (m_output)
        return m_output.get();
    return m_exclusiveOutput.get();
}

bool WavFile::beginWrite(const QString &fileName, int sampleRate, bool exclusive)
{
    m_lastError.clear();
    m_dataDigest.clear();
    if (writeDevice() || m_file.isOpen())
        return fail(QStringLiteral("Close the current WAV operation before starting another."));
    if (fileName.isEmpty() || sampleRate <= 0 || sampleRate > std::numeric_limits<qint32>::max() / 4)
        return fail(QStringLiteral("A WAV output path and a valid sample rate are required."));
    bool opened;
    if (exclusive) {
        m_exclusiveOutput = std::make_unique<QFile>(fileName);
        opened = m_exclusiveOutput->open(QIODevice::WriteOnly | QIODevice::NewOnly);
    } else {
        m_output = std::make_unique<QSaveFile>(fileName);
        m_output->setDirectWriteFallback(false);
        opened = m_output->open(QIODevice::WriteOnly);
    }
    auto *output = writeDevice();
    if (!opened) {
        const auto error = output->errorString();
        m_output.reset();
        m_exclusiveOutput.reset();
        return fail(QStringLiteral("Cannot open WAV output: %1").arg(error));
    }
    if (exclusive)
        m_dataHash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    prepareHeader(sampleRate);
    m_writtenBytes = 0;
    if (output->write(reinterpret_cast<const char *>(&m_header), sizeof(m_header)) != sizeof(m_header)) {
        const auto error = output->errorString();
        cancelWrite();
        return fail(QStringLiteral("Cannot write WAV header: %1").arg(error));
    }
    return true;
}

bool WavFile::appendBytes(const char *data, qint64 size)
{
    m_lastError.clear();
    auto *output = writeDevice();
    if (!output || size < 0 || size % 4 != 0 || (size > 0 && !data))
        return fail(QStringLiteral("WAV output requires an open writer and complete Float32 samples."));
    if (quint64(size) > maximumWaveDataBytes - m_writtenBytes)
        return fail(QStringLiteral("WAV output exceeds the RIFF size limit."));
    if (size > 0 && output->write(data, size) != size) {
        const auto error = output->errorString();
        cancelWrite();
        return fail(QStringLiteral("Cannot write complete WAV audio data: %1").arg(error));
    }
    if (m_dataHash && size > 0)
        m_dataHash->addData(QByteArrayView(data, size));
    m_writtenBytes += quint64(size);
    return true;
}

bool WavFile::appendSamples(const float *samples, std::size_t count)
{
    m_lastError.clear();
    if (!writeDevice() || (count > 0 && !samples))
        return fail(QStringLiteral("WAV output requires an open writer and valid samples."));
    if (count > (maximumWaveDataBytes - m_writtenBytes) / sizeof(float))
        return fail(QStringLiteral("WAV output exceeds the RIFF size limit."));
    static_assert(sizeof(float) == 4, "WAV Float32 requires four-byte float samples");
    std::array<char, 16384> bytes;
    while (count > 0) {
        const auto frames = std::min(count, bytes.size() / sizeof(float));
        for (std::size_t i = 0; i < frames; ++i)
            qToLittleEndian(samples[i], bytes.data() + i * sizeof(float));
        if (!appendBytes(bytes.data(), qint64(frames * sizeof(float))))
            return false;
        samples += frames;
        count -= frames;
    }
    return true;
}

bool WavFile::finishWrite()
{
    m_lastError.clear();
    auto *device = writeDevice();
    if (!device)
        return fail(QStringLiteral("No WAV output is open."));
    m_header.wave.chunk.size = qToLittleEndian(quint32(36 + m_writtenBytes));
    m_header.data.size = qToLittleEndian(quint32(m_writtenBytes));
    if (!device->seek(0) ||
        device->write(reinterpret_cast<const char *>(&m_header), sizeof(m_header)) != sizeof(m_header)) {
        const auto error = device->errorString();
        cancelWrite();
        return fail(QStringLiteral("Cannot finalize the WAV header: %1").arg(error));
    }
    if (m_output) {
        auto output = std::move(m_output);
        m_writtenBytes = 0;
        if (!output->commit())
            return fail(QStringLiteral("Cannot publish WAV output: %1").arg(output->errorString()));
    } else {
        auto output = std::move(m_exclusiveOutput);
        m_writtenBytes = 0;
        if (!output->flush()) {
            const auto error = output->errorString();
            output->close();
            m_dataHash.reset();
            return fail(QStringLiteral("Cannot flush exclusive WAV output: %1").arg(error));
        }
        output->close();
        m_dataDigest = m_dataHash->result();
        m_dataHash.reset();
    }
    return true;
}

void WavFile::cancelWrite() noexcept
{
    if (m_output) {
        m_output->cancelWriting();
        m_output.reset();
    }
    if (m_exclusiveOutput) {
        m_exclusiveOutput->close();
        m_exclusiveOutput.reset();
    }
    m_dataHash.reset();
    m_dataDigest.clear();
    m_writtenBytes = 0;
}

QString WavFile::lastError() const
{
    return m_lastError;
}

QByteArray WavFile::dataSha256() const
{
    return m_dataDigest;
}

bool WavFile::verifyFloat32Mono(const QString &fileName, int sampleRate, quint64 sampleCount,
                                const QByteArray &expectedDigest, QString &error)
{
    static_assert(sizeof(WaveHeader) == Float32MonoHeaderBytes, "Unexpected WAV header layout");
    error.clear();
    if (fileName.isEmpty() || sampleRate <= 0 || sampleRate > std::numeric_limits<qint32>::max() / 4 ||
        sampleCount > maximumWaveDataBytes / sizeof(float) || expectedDigest.size() != 32) {
        error = QStringLiteral("A WAV path, valid mono Float32 format, sample count and SHA-256 are required.");
        return false;
    }
    QFile input(fileName);
    if (!input.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Cannot open WAV input: %1").arg(input.errorString());
        return false;
    }
    const auto dataBytes = sampleCount * sizeof(float);
    if (input.size() != qint64(sizeof(WaveHeader) + dataBytes)) {
        error = QStringLiteral("The WAV file length does not match the recorded sample count.");
        return false;
    }
    WavFile expected;
    expected.prepareHeader(sampleRate);
    expected.m_header.wave.chunk.size = qToLittleEndian(quint32(36 + dataBytes));
    expected.m_header.data.size = qToLittleEndian(quint32(dataBytes));
    WaveHeader header;
    if (input.read(reinterpret_cast<char *>(&header), sizeof(header)) != sizeof(header) ||
        std::memcmp(&header, &expected.m_header, sizeof(header)) != 0) {
        error = QStringLiteral("The WAV header does not match the recorded mono Float32 format.");
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::array<char, 65536> buffer;
    quint64 remaining = dataBytes;
    while (remaining) {
        const auto count = qint64(std::min<quint64>(remaining, buffer.size()));
        if (input.read(buffer.data(), count) != count) {
            error = QStringLiteral("Cannot read the complete WAV sample data: %1").arg(input.errorString());
            return false;
        }
        hash.addData(QByteArrayView(buffer.data(), count));
        remaining -= quint64(count);
    }
    if (hash.result() != expectedDigest) {
        error = QStringLiteral("The WAV sample-data SHA-256 does not match.");
        return false;
    }
    return true;
}

void WavFile::prepareHeader(int sampleRate)
{
    static_assert(sizeof(WaveHeader) == 44, "Unexpected WAV header layout");
    m_header = WaveHeader{};
    std::memcpy(m_header.wave.chunk.id, "RIFF", 4);

    m_header.format.chunk.size      = qToLittleEndian(16);
    m_header.format.audioFormat     = qToLittleEndian(WaveHeader::AudioFormat::FLOAT);
    m_header.format.channels        = qToLittleEndian(1);
    m_header.format.bitsPerSample   = qToLittleEndian(32);
    m_header.format.sampleRate      = qToLittleEndian(sampleRate);
    m_header.format.blockAlign      = qToLittleEndian(qint16(4));
    m_header.format.byteRate        = qToLittleEndian(sampleRate * 4);
    m_header.wave.chunk.size        = qToLittleEndian(quint32(36));
    m_header.data.size              = 0;
}

int WavFile::sampleRate() const noexcept
{
    return qFromLittleEndian(m_header.format.sampleRate);
}

constexpr unsigned int WavFile::blockAlign() const noexcept
{
    return qFromLittleEndian(m_header.format.blockAlign);
}

constexpr unsigned int WavFile::bitsPerSample() const noexcept
{
    return qFromLittleEndian(m_header.format.bitsPerSample);
}

constexpr unsigned int WavFile::sampleType() const noexcept
{
    return qFromLittleEndian(m_header.format.audioFormat);
}

constexpr unsigned int WavFile::dataSize() const noexcept
{
    return qFromLittleEndian(m_header.data.size);
}

float WavFile::nextSample(bool loop, bool *finished) noexcept
{
    float s = NAN;

    if (!m_file.isReadable()) {
        return s;
    }

    std::vector<char> buffer;
    buffer.resize(blockAlign());
    if (m_file.pos() >= m_dataPosition + dataSize()) {
        if (loop) {
            m_file.seek(m_dataPosition);
            m_file.read(buffer.data(), blockAlign());
        } else {
            if (finished) {
                *finished = true;
            }
            return NAN;
        }
    }

    if (m_file.read(buffer.data(), blockAlign()) == 0) {
        return NAN;
    }

    switch (sampleType()) {
    case WaveHeader::AudioFormat::PCM:
        switch (bitsPerSample()) {
        case 16: {
            qint16_le value;
            memcpy(&value, buffer.data(), 2);
            s = qFromLittleEndian<float>(value) / std::numeric_limits<qint16>::max();
            break;
        }

        case 24: {
            qint32_le value(0);
            memcpy(reinterpret_cast<char *>(&value) + 1, buffer.data(), 3);
            s = qFromLittleEndian<double>(value) / std::numeric_limits<qint32>::max();
            break;
        }

        case 32: {
            qint32_le value;
            memcpy(&value, buffer.data(), 4);
            s = qFromLittleEndian<double>(value) / std::numeric_limits<qint32>::max();
            break;
        }

        default:
            Q_UNREACHABLE();
            qCritical() << "unknown bitsPerSample";
            return NAN;
        }
        break;

    case WaveHeader::AudioFormat::FLOAT: {
        float value;
        memcpy(&value, buffer.data(), 4);
        s = qFromLittleEndian<float>(value);
        break;
    }
    }

    return s;
}

QDebug operator << (QDebug dbg, const WavFile::WaveHeader &header)
{
    dbg.nospace() << "Wave file header: {:"
                  << header.wave.format             << " "
                  << header.format.channels << " "
                  << header.format.audioFormat      << " "
                  << header.format.bitsPerSample    << " "
                  << header.format.blockAlign       << " "
                  << header.format.byteRate         << " "
                  << header.format.sampleRate       << " "
                  << "}";

    return dbg.maybeSpace();
}

bool WavFile::WaveHeader::valid() const noexcept
{
    const auto type = qFromLittleEndian(format.audioFormat);
    return
        memcmp(wave.chunk.id,   "RIFF", 4) == 0 &&
        memcmp(wave.format,     "WAVE", 4) == 0 &&

        memcmp(format.chunk.id, "fmt ", 4) == 0 &&
        (type == AudioFormat::PCM || type == AudioFormat::FLOAT) &&
        qFromLittleEndian(format.channels) >= 1 &&

        memcmp(data.id, "data", 4) == 0;
}
