#include "record_clock.h"

#include <QRegularExpression>

#include <algorithm>

std::optional<qint64> parseRecordTimecode(const QString& timecode) {
    static const QRegularExpression pattern(QStringLiteral(R"(^(\d+):([0-5]\d):([0-5]\d)\.(\d{3})$)"));
    const QRegularExpressionMatch match = pattern.match(timecode);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    const qint64 hours = match.captured(1).toLongLong();
    const qint64 minutes = match.captured(2).toLongLong();
    const qint64 seconds = match.captured(3).toLongLong();
    const qint64 milliseconds = match.captured(4).toLongLong();
    return ((hours * 60 + minutes) * 60 + seconds) * 1000 + milliseconds;
}

QString formatRecordTimecode(qint64 milliseconds) {
    const bool negative = milliseconds < 0;
    qint64 remaining = negative ? -milliseconds : milliseconds;
    const qint64 fraction = remaining % 1000;
    remaining /= 1000;
    const qint64 seconds = remaining % 60;
    remaining /= 60;
    const qint64 minutes = remaining % 60;
    const qint64 hours = remaining / 60;
    return QStringLiteral("%1%2:%3:%4.%5")
        .arg(negative ? QStringLiteral("-") : QString())
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'))
        .arg(fraction, 3, 10, QLatin1Char('0'));
}

std::optional<RecordClockSummary> summarizeRecordClock(qint64 startedWallMilliseconds,
                                                       const QList<RecordTimecodeSample>& samples,
                                                       qint64 settleMilliseconds) {
    if (samples.isEmpty()) {
        return std::nullopt;
    }

    const auto lagOf = [startedWallMilliseconds](const RecordTimecodeSample& sample) {
        return (sample.wallMilliseconds - startedWallMilliseconds) - sample.timecodeMilliseconds;
    };

    RecordClockSummary summary;
    summary.sampleCount = static_cast<int>(samples.size());
    summary.spanMilliseconds = samples.last().wallMilliseconds - samples.first().wallMilliseconds;
    summary.firstLagMilliseconds = lagOf(samples.first());

    QList<qint64> settledLags;
    for (const RecordTimecodeSample& sample : samples) {
        if (sample.wallMilliseconds - startedWallMilliseconds >= settleMilliseconds) {
            settledLags.append(lagOf(sample));
        }
    }
    if (settledLags.isEmpty()) {
        return summary;
    }

    summary.settledSampleCount = static_cast<int>(settledLags.size());
    summary.settledChangeMilliseconds = settledLags.last() - settledLags.first();
    std::sort(settledLags.begin(), settledLags.end());
    summary.settledMinimumLagMilliseconds = settledLags.first();
    summary.settledMedianLagMilliseconds = settledLags.at((settledLags.size() - 1) / 2);
    summary.settledMaximumLagMilliseconds = settledLags.last();
    return summary;
}

void RecordClock::recordingStarted(qint64 wallMilliseconds) {
    recording_ = true;
    startedWallMilliseconds_ = wallMilliseconds;
    samples_.clear();
}

void RecordClock::recordingStopped() {
    recording_ = false;
}

void RecordClock::addSample(const RecordTimecodeSample& sample) {
    samples_.append(sample);
}

std::optional<qint64> RecordClock::elapsed(qint64 wallMilliseconds) const {
    if (!recording_) {
        return std::nullopt;
    }
    return wallMilliseconds - startedWallMilliseconds_;
}

std::optional<RecordClockSummary> RecordClock::summary() const {
    return summarizeRecordClock(startedWallMilliseconds_, samples_);
}
