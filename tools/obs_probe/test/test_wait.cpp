#include "test_wait.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>

bool waitForCondition(const std::function<bool()>& predicate, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();

    while (!predicate() && timer.elapsed() < timeoutMs) {
        // A small wait rather than a busy spin: this also lets timer-based work
        // (request timeouts, deferred delivery) actually fire.
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return predicate();
}

void pumpEventLoop(int durationMs) {
    QElapsedTimer timer;
    timer.start();

    while (timer.elapsed() < durationMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}
