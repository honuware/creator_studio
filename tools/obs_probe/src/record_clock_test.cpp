#include "record_clock.h"

#include <gtest/gtest.h>

TEST(RecordClockTest, ParsesOBSTimecodes) {
    EXPECT_EQ(parseRecordTimecode(QStringLiteral("00:00:00.000")), 0);
    EXPECT_EQ(parseRecordTimecode(QStringLiteral("00:00:05.123")), 5123);
    EXPECT_EQ(parseRecordTimecode(QStringLiteral("01:02:03.004")), 3723004);
    EXPECT_EQ(parseRecordTimecode(QStringLiteral("100:00:00.000")), 360000000);
}

TEST(RecordClockTest, RejectsMalformedTimecodes) {
    EXPECT_FALSE(parseRecordTimecode(QString()).has_value());
    EXPECT_FALSE(parseRecordTimecode(QStringLiteral("00:00:05")).has_value());
    EXPECT_FALSE(parseRecordTimecode(QStringLiteral("00:60:00.000")).has_value());
    EXPECT_FALSE(parseRecordTimecode(QStringLiteral("00:00:05.12")).has_value());
    EXPECT_FALSE(parseRecordTimecode(QStringLiteral(" 00:00:05.123")).has_value());
}

TEST(RecordClockTest, FormatsAndParsesBack) {
    EXPECT_EQ(formatRecordTimecode(0).toStdString(), "00:00:00.000");
    EXPECT_EQ(formatRecordTimecode(3723004).toStdString(), "01:02:03.004");
    EXPECT_EQ(formatRecordTimecode(-1500).toStdString(), "-00:00:01.500");
    EXPECT_EQ(parseRecordTimecode(formatRecordTimecode(987654321)), 987654321);
}

TEST(RecordClockTest, NoTimeWhileNotRecording) {
    RecordClock clock;
    EXPECT_FALSE(clock.isRecording());
    EXPECT_FALSE(clock.elapsed(1000).has_value());
}

TEST(RecordClockTest, TimeIsWallTimeSinceTheStartEvent) {
    RecordClock clock;
    clock.recordingStarted(10000);
    EXPECT_TRUE(clock.isRecording());
    EXPECT_EQ(clock.elapsed(10250), 250);
}

TEST(RecordClockTest, OBSsLaggingTimecodeDoesNotMoveTheClock) {
    // OBS's reported timecode lags the recording by its encoder latency (about
    // 0.59 s on 10/29/2026); the file itself follows the wall clock.
    RecordClock clock;
    clock.recordingStarted(10000);
    clock.addSample({11000, 410});
    EXPECT_EQ(clock.elapsed(11100), 1100);
}

TEST(RecordClockTest, StoppingEndsTheClockButKeepsSamples) {
    RecordClock clock;
    clock.recordingStarted(0);
    clock.addSample({500, 450});
    clock.recordingStopped();

    EXPECT_FALSE(clock.elapsed(600).has_value());
    ASSERT_EQ(clock.samples().size(), 1);
    ASSERT_TRUE(clock.summary().has_value());
    EXPECT_EQ(clock.summary()->sampleCount, 1);
}

TEST(RecordClockTest, StartingAgainForgetsTheOldRecording) {
    RecordClock clock;
    clock.recordingStarted(0);
    clock.addSample({500, 450});
    clock.recordingStopped();
    clock.recordingStarted(2000);

    EXPECT_TRUE(clock.samples().isEmpty());
    EXPECT_EQ(clock.startedWallMilliseconds(), 2000);
    EXPECT_FALSE(clock.summary().has_value());
}

TEST(RecordClockTest, SummarySeparatesTheStartUpLagFromTheSettledLag) {
    // The shape of the 10/29 run: the timecode holds near 0 while the encoder
    // fills, then runs at full speed about 590 ms behind. Started at wall 1000.
    const QList<RecordTimecodeSample> samples = {
        {1001, 0},     // lag 1
        {1300, 0},     // lag 300
        {1700, 110},   // lag 590 -- still inside the first second
        {2100, 510},   // lag 590 (settled from here)
        {2600, 1015},  // lag 585
        {3100, 1501},  // lag 599
        {3600, 2012},  // lag 588
    };
    const std::optional<RecordClockSummary> summary = summarizeRecordClock(1000, samples, 1000);
    ASSERT_TRUE(summary.has_value());
    EXPECT_EQ(summary->sampleCount, 7);
    EXPECT_EQ(summary->spanMilliseconds, 2599);
    EXPECT_EQ(summary->firstLagMilliseconds, 1);
    EXPECT_EQ(summary->settledSampleCount, 4);
    EXPECT_EQ(summary->settledMinimumLagMilliseconds, 585);
    EXPECT_EQ(summary->settledMedianLagMilliseconds, 588);
    EXPECT_EQ(summary->settledMaximumLagMilliseconds, 599);
    EXPECT_EQ(summary->settledChangeMilliseconds, -2);
}

TEST(RecordClockTest, ShortRecordingsHaveNoSettledSamples) {
    const std::optional<RecordClockSummary> summary = summarizeRecordClock(0, {{100, 0}, {400, 0}}, 1000);
    ASSERT_TRUE(summary.has_value());
    EXPECT_EQ(summary->sampleCount, 2);
    EXPECT_EQ(summary->settledSampleCount, 0);
}

TEST(RecordClockTest, SummaryNeedsSamples) {
    EXPECT_FALSE(summarizeRecordClock(0, {}).has_value());
}
