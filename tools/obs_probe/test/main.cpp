#include <QCoreApplication>
#include <QStandardPaths>
#include <gtest/gtest.h>

// A QCoreApplication: the client, the fake server and the runner all need an
// event loop, and nothing here needs a platform plugin.
int main(int argc, char* argv[]) {
    QCoreApplication::setApplicationName(QStringLiteral("obs_probe_tests"));

    // Keeps any QStandardPaths lookup away from real settings.
    QStandardPaths::setTestModeEnabled(true);

    QCoreApplication application(argc, argv);

    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
