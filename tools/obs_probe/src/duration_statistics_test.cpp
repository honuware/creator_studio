#include "duration_statistics.h"

#include <gtest/gtest.h>

TEST(DurationStatisticsTest, SummarizesUnsortedDurations) {
    const std::optional<DurationStatistics> statistics = summarizeDurations({900, 300, 1200, 500, 700});
    ASSERT_TRUE(statistics.has_value());
    EXPECT_EQ(statistics->count, 5);
    EXPECT_EQ(statistics->minimumMicroseconds, 300);
    EXPECT_EQ(statistics->medianMicroseconds, 700);
    EXPECT_EQ(statistics->maximumMicroseconds, 1200);
}

TEST(DurationStatisticsTest, EvenCountUsesTheLowerMedian) {
    const std::optional<DurationStatistics> statistics = summarizeDurations({40, 10, 30, 20});
    ASSERT_TRUE(statistics.has_value());
    EXPECT_EQ(statistics->medianMicroseconds, 20);
}

TEST(DurationStatisticsTest, OneDurationIsItsOwnSummary) {
    const std::optional<DurationStatistics> statistics = summarizeDurations({1234});
    ASSERT_TRUE(statistics.has_value());
    EXPECT_EQ(statistics->minimumMicroseconds, 1234);
    EXPECT_EQ(statistics->medianMicroseconds, 1234);
    EXPECT_EQ(statistics->maximumMicroseconds, 1234);
}

TEST(DurationStatisticsTest, NothingToSummarize) {
    EXPECT_FALSE(summarizeDurations({}).has_value());
}

TEST(DurationStatisticsTest, FormatsInMilliseconds) {
    EXPECT_EQ(formatMilliseconds(410).toStdString(), "0.41 ms");
    EXPECT_EQ(formatMilliseconds(12346).toStdString(), "12.35 ms");

    const std::optional<DurationStatistics> statistics = summarizeDurations({410, 620, 1200});
    ASSERT_TRUE(statistics.has_value());
    EXPECT_EQ(formatDurationStatistics(*statistics).toStdString(), "n=3, min 0.41 ms, median 0.62 ms, max 1.20 ms");
}
