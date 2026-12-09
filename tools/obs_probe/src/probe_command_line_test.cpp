#include "probe_command_line.h"

#include <gtest/gtest.h>

namespace {

ParsedCommandLine parse(QStringList arguments, const QString& environmentPassword = QString()) {
    arguments.prepend(QStringLiteral("obs_probe"));
    return parseProbeCommandLine(arguments, environmentPassword);
}

std::string errorFor(const QStringList& arguments) {
    const ParsedCommandLine parsed = parse(arguments);
    EXPECT_FALSE(parsed.options.has_value());
    return parsed.error.toStdString();
}

}  // namespace

TEST(ProbeCommandLineTest, DefaultsToReadOnlyListOnLocalhost) {
    const ParsedCommandLine parsed = parse({});
    ASSERT_TRUE(parsed.options.has_value());
    EXPECT_EQ(parsed.options->mode, ProbeMode::List);
    EXPECT_EQ(parsed.options->host.toStdString(), "127.0.0.1");
    EXPECT_EQ(parsed.options->port, 0);
    EXPECT_EQ(parsed.options->recordMilliseconds, 8000);
    EXPECT_EQ(parsed.options->switchCount, 6);
    EXPECT_EQ(parsed.options->watchMilliseconds, 0);
    EXPECT_FALSE(parsed.options->keepRecordFormat);
    EXPECT_FALSE(parsed.options->verbose);
}

TEST(ProbeCommandLineTest, ReadsEachMode) {
    EXPECT_EQ(parse({QStringLiteral("list")}).options->mode, ProbeMode::List);
    EXPECT_EQ(parse({QStringLiteral("run")}).options->mode, ProbeMode::Run);
    EXPECT_EQ(parse({QStringLiteral("watch")}).options->mode, ProbeMode::Watch);
}

TEST(ProbeCommandLineTest, ReadsEveryOption) {
    const ParsedCommandLine parsed = parse({
        QStringLiteral("run"),
        QStringLiteral("--host"), QStringLiteral("studio-pc"),
        QStringLiteral("--port"), QStringLiteral("4460"),
        QStringLiteral("--obs-config"), QStringLiteral("D:/obs/config.json"),
        QStringLiteral("--record-seconds"), QStringLiteral("20"),
        QStringLiteral("--switches"), QStringLiteral("0"),
        QStringLiteral("--keep-record-format"),
        QStringLiteral("--verbose"),
    });
    ASSERT_TRUE(parsed.options.has_value()) << parsed.error.toStdString();
    EXPECT_EQ(parsed.options->host.toStdString(), "studio-pc");
    EXPECT_EQ(parsed.options->port, 4460);
    EXPECT_EQ(parsed.options->obsConfigPath.toStdString(), "D:/obs/config.json");
    EXPECT_EQ(parsed.options->recordMilliseconds, 20000);
    EXPECT_EQ(parsed.options->switchCount, 0);
    EXPECT_TRUE(parsed.options->keepRecordFormat);
    EXPECT_TRUE(parsed.options->verbose);
}

TEST(ProbeCommandLineTest, WatchCanStopAfterSomeSeconds) {
    const ParsedCommandLine parsed = parse({QStringLiteral("watch"), QStringLiteral("--seconds"), QStringLiteral("30")});
    ASSERT_TRUE(parsed.options.has_value());
    EXPECT_EQ(parsed.options->watchMilliseconds, 30000);
}

TEST(ProbeCommandLineTest, PasswordComesOnlyFromTheEnvironment) {
    const ParsedCommandLine parsed = parse({QStringLiteral("list")}, QStringLiteral("from-env"));
    ASSERT_TRUE(parsed.options.has_value());
    EXPECT_EQ(parsed.options->environmentPassword.toStdString(), "from-env");

    EXPECT_FALSE(parse({QStringLiteral("--password"), QStringLiteral("x")}).options.has_value());
}

TEST(ProbeCommandLineTest, RejectsBadInput) {
    EXPECT_EQ(errorFor({QStringLiteral("record")}), "unknown mode \"record\" (use list, run or watch)");
    EXPECT_EQ(errorFor({QStringLiteral("run"), QStringLiteral("watch")}), "give one mode, not 2");
    EXPECT_EQ(errorFor({QStringLiteral("--port"), QStringLiteral("0")}), "--port must be 1-65535");
    EXPECT_EQ(errorFor({QStringLiteral("--port"), QStringLiteral("abc")}), "--port must be 1-65535");
    EXPECT_EQ(errorFor({QStringLiteral("--record-seconds"), QStringLiteral("2")}), "--record-seconds must be 3-600");
    EXPECT_EQ(errorFor({QStringLiteral("--switches"), QStringLiteral("51")}), "--switches must be 0-50");
    EXPECT_EQ(errorFor({QStringLiteral("--seconds"), QStringLiteral("0")}), "--seconds must be 1-86400");
    EXPECT_EQ(errorFor({QStringLiteral("--host"), QString()}), "--host is empty");
    EXPECT_FALSE(errorFor({QStringLiteral("--no-such-option")}).empty());
}

TEST(ProbeCommandLineTest, HelpIsAnAnswerNotAnError) {
    const ParsedCommandLine parsed = parse({QStringLiteral("--help")});
    EXPECT_TRUE(parsed.helpRequested);
    EXPECT_FALSE(parsed.options.has_value());
    EXPECT_TRUE(parsed.error.isEmpty());
    EXPECT_TRUE(parsed.helpText.contains(QStringLiteral("--record-seconds")));
    EXPECT_TRUE(parsed.helpText.contains(QStringLiteral("OBS_WEBSOCKET_PASSWORD")));
}
