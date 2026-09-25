#pragma once

#include <QString>
#include <QVector>

#include "src/audio/wav_decoder.h"

namespace rpsu {

class AudioDecoder {
 public:
  static bool decodeFile(const QString& path, DecodedBuffer& output, QString* errorMessage);

  // Loudness envelope of [startMs, endMs) (endMs <= 0: to the end) as `bins`
  // values in 0..1. Empty when ffmpeg is unavailable or decoding fails.
  static QVector<float> computePeaks(const QString& path, int startMs, int endMs, int bins);
};

}  // namespace rpsu
