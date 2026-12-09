#pragma once

#include <QList>
#include <QString>
#include <QtGlobal>

#include <optional>

// OBS's record timecode, "HH:MM:SS.mmm" (GetRecordStatus.outputTimecode), in
// milliseconds. Hours may run past two digits.
std::optional<qint64> parseRecordTimecode(const QString& timecode);
QString formatRecordTimecode(qint64 milliseconds);

struct RecordTimecodeSample {
    // The probe's own clock, taken halfway between sending GetRecordStatus and
    // its response arriving.
    qint64 wallMilliseconds = 0;
    // What OBS said the recording's length was at that moment.
    qint64 timecodeMilliseconds = 0;
};

// How far OBS's reported record timecode lags the record clock (wall time since
// the RecordStateChanged STARTED event). Each sample's lag is
// "(wall - started) - timecode".
//
// Measured 10/29/2026 against OBS 33 with NVENC: the reported timecode sits
// near 0 for the first ~0.6 s (it counts frames that have come out of the
// encoder), then lags by a steady ~0.59 s. The recording itself matched the
// wall clock to about one frame. So the start-up lag is excluded from the
// "settled" numbers, which are what says whether the lag is steady.
struct RecordClockSummary {
    int sampleCount = 0;
    qint64 spanMilliseconds = 0;  // wall time from the first sample to the last
    qint64 firstLagMilliseconds = 0;

    // Samples taken at least settleMilliseconds after the start.
    int settledSampleCount = 0;
    qint64 settledMedianLagMilliseconds = 0;  // the lower median
    qint64 settledMinimumLagMilliseconds = 0;
    qint64 settledMaximumLagMilliseconds = 0;
    // Last settled lag minus the first. Positive: the lag grows over time.
    qint64 settledChangeMilliseconds = 0;
};

inline constexpr qint64 kDefaultSettleMilliseconds = 1000;

// Nullopt without samples.
std::optional<RecordClockSummary> summarizeRecordClock(qint64 startedWallMilliseconds,
                                                       const QList<RecordTimecodeSample>& samples,
                                                       qint64 settleMilliseconds = kDefaultSettleMilliseconds);

// The record clock: wall time since the RecordStateChanged STARTED event, which
// is what every event and decision gets stamped with. OBS's own timecode is
// kept as samples, to measure how far it lags.
class RecordClock {
public:
    // Forgets the previous recording's samples.
    void recordingStarted(qint64 wallMilliseconds);
    // Keeps the samples, so a summary can still be made.
    void recordingStopped();
    void addSample(const RecordTimecodeSample& sample);

    bool isRecording() const { return recording_; }
    qint64 startedWallMilliseconds() const { return startedWallMilliseconds_; }
    const QList<RecordTimecodeSample>& samples() const { return samples_; }

    // Nullopt when not recording; otherwise wall time since the start.
    std::optional<qint64> elapsed(qint64 wallMilliseconds) const;

    std::optional<RecordClockSummary> summary() const;

private:
    bool recording_ = false;
    qint64 startedWallMilliseconds_ = 0;
    QList<RecordTimecodeSample> samples_;
};
