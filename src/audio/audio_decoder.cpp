#include "src/audio/audio_decoder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include <cmath>

#ifdef _WIN32
#include <windows.h>
#endif

namespace rpsu {

namespace {

#ifdef _WIN32
QString moduleDirectory() {
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&moduleDirectory), &module)) {
    return {};
  }

  wchar_t buffer[MAX_PATH] = {0};
  const DWORD length = GetModuleFileNameW(module, buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return {};
  }

  return QFileInfo(QString::fromWCharArray(buffer)).absolutePath();
}
#else
QString moduleDirectory() {
  return QCoreApplication::applicationDirPath();
}
#endif

QString resolveFfmpegExecutable(QString* errorMessage) {
  const QStringList candidates = {
    QDir(moduleDirectory()).filePath(QStringLiteral("ffmpeg.exe")),
    QDir(moduleDirectory()).filePath(QStringLiteral("rp_soundboard_ultimate/ffmpeg.exe")),
    QStandardPaths::findExecutable(QStringLiteral("ffmpeg.exe")),
    QStandardPaths::findExecutable(QStringLiteral("ffmpeg"))
  };

  for (const QString& candidate : candidates) {
    if (!candidate.isEmpty() && QFileInfo::exists(candidate)) {
      return candidate;
    }
  }

  if (errorMessage) {
    *errorMessage = QStringLiteral("ffmpeg.exe was not found. The plugin package should include it.");
  }
  return {};
}

}  // namespace

bool AudioDecoder::decodeFile(const QString& path, DecodedBuffer& output, QString* errorMessage) {
  if (WavDecoder::decodeFile(path, output, nullptr)) {
    return true;
  }

  QString ffmpegError;
  const QString ffmpegPath = resolveFfmpegExecutable(&ffmpegError);
  if (ffmpegPath.isEmpty()) {
    if (errorMessage) {
      *errorMessage = ffmpegError;
    }
    return false;
  }

  QTemporaryFile tempFile(QDir::temp().filePath(QStringLiteral("rpsu_decode_XXXXXX.wav")));
  tempFile.setAutoRemove(false);
  if (!tempFile.open()) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Could not create a temporary decode file.");
    }
    return false;
  }

  const QString tempPath = tempFile.fileName();
  tempFile.close();

  QProcess process;
  process.setProgram(ffmpegPath);
  process.setArguments({
    QStringLiteral("-y"),
    QStringLiteral("-i"),
    path,
    QStringLiteral("-vn"),
    QStringLiteral("-ac"),
    QStringLiteral("1"),
    QStringLiteral("-ar"),
    QStringLiteral("48000"),
    QStringLiteral("-f"),
    QStringLiteral("wav"),
    tempPath
  });
  process.setProcessChannelMode(QProcess::MergedChannels);
  process.start();
  if (!process.waitForStarted()) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("Could not start ffmpeg.exe.");
    }
    QFile::remove(tempPath);
    return false;
  }

  if (!process.waitForFinished(-1) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    if (errorMessage) {
      const QString outputText = QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
      *errorMessage = outputText.isEmpty()
                        ? QStringLiteral("ffmpeg.exe failed to decode the sound file.")
                        : QStringLiteral("ffmpeg.exe failed to decode the sound file: %1").arg(outputText);
    }
    QFile::remove(tempPath);
    return false;
  }

  const bool decoded = WavDecoder::decodeFile(tempPath, output, errorMessage);
  QFile::remove(tempPath);
  return decoded;
}

QVector<float> AudioDecoder::computePeaks(const QString& path, int startMs, int endMs, int bins) {
  const QString ffmpegPath = resolveFfmpegExecutable(nullptr);
  if (ffmpegPath.isEmpty() || bins <= 0) {
    return {};
  }

  // 8 kHz mono is plenty for an envelope and keeps a 10 minute song at ~10 MB.
  QStringList args{QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-nostdin")};
  if (startMs > 0) {
    args << QStringLiteral("-ss") << QString::number(startMs / 1000.0, 'f', 3);
  }
  args << QStringLiteral("-i") << path;
  if (endMs > startMs) {
    args << QStringLiteral("-t") << QString::number((endMs - startMs) / 1000.0, 'f', 3);
  }
  args << QStringLiteral("-vn") << QStringLiteral("-ac") << QStringLiteral("1")
       << QStringLiteral("-ar") << QStringLiteral("8000")
       << QStringLiteral("-f") << QStringLiteral("s16le") << QStringLiteral("-");

  QProcess process;
  process.setProgram(ffmpegPath);
  process.setArguments(args);
  process.start();
  if (!process.waitForStarted() || !process.waitForFinished(60000)) {
    process.kill();
    process.waitForFinished(1000);
    return {};
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    return {};
  }

  const QByteArray pcm = process.readAllStandardOutput();
  const auto* samples = reinterpret_cast<const qint16*>(pcm.constData());
  const qint64 count = pcm.size() / static_cast<qint64>(sizeof(qint16));
  if (count <= 0) {
    return {};
  }

  QVector<float> peaks(bins, 0.0f);
  float loudest = 0.0f;
  for (int bin = 0; bin < bins; ++bin) {
    const qint64 from = count * bin / bins;
    const qint64 to = qMin(count, qMax(from + 1, count * (bin + 1) / bins));
    double sumSquares = 0.0;
    for (qint64 i = from; i < to; ++i) {
      const double s = samples[i] / 32768.0;
      sumSquares += s * s;
    }
    const float rms = to > from ? static_cast<float>(std::sqrt(sumSquares / (to - from))) : 0.0f;
    peaks[bin] = rms;
    loudest = qMax(loudest, rms);
  }

  if (loudest <= 0.0f) {
    return peaks;
  }
  // Normalise to the loudest bin, then lift quiet passages so speech and
  // fades stay visible next to a loud drop.
  for (float& value : peaks) {
    value = std::pow(value / loudest, 0.6f);
  }
  return peaks;
}

}  // namespace rpsu
