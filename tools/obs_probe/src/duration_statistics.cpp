#include "duration_statistics.h"

#include <algorithm>

std::optional<DurationStatistics> summarizeDurations(QList<qint64> microseconds) {
    if (microseconds.isEmpty()) {
        return std::nullopt;
    }
    std::sort(microseconds.begin(), microseconds.end());

    DurationStatistics statistics;
    statistics.count = static_cast<int>(microseconds.size());
    statistics.minimumMicroseconds = microseconds.first();
    statistics.medianMicroseconds = microseconds.at((microseconds.size() - 1) / 2);
    statistics.maximumMicroseconds = microseconds.last();
    return statistics;
}

QString formatDurationStatistics(const DurationStatistics& statistics) {
    return QStringLiteral("n=%1, min %2, median %3, max %4")
        .arg(statistics.count)
        .arg(formatMilliseconds(statistics.minimumMicroseconds),
             formatMilliseconds(statistics.medianMicroseconds),
             formatMilliseconds(statistics.maximumMicroseconds));
}

QString formatMilliseconds(qint64 microseconds) {
    return QStringLiteral("%1 ms").arg(static_cast<double>(microseconds) / 1000.0, 0, 'f', 2);
}
