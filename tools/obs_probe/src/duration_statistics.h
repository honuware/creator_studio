#pragma once

#include <QList>
#include <QString>
#include <QtGlobal>

#include <optional>

// Min / median / max of a set of measured durations, in microseconds: a scene
// switch on localhost can take well under a millisecond.
struct DurationStatistics {
    int count = 0;
    qint64 minimumMicroseconds = 0;
    // The lower median for an even count, so it is always a measured value.
    qint64 medianMicroseconds = 0;
    qint64 maximumMicroseconds = 0;
};

// Nullopt for no durations.
std::optional<DurationStatistics> summarizeDurations(QList<qint64> microseconds);

// "n=7, min 0.41 ms, median 0.62 ms, max 1.20 ms"
QString formatDurationStatistics(const DurationStatistics& statistics);

// "0.41 ms"
QString formatMilliseconds(qint64 microseconds);
