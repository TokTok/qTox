/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/platform/stallwatchdog.h"

#include <QLibrary>
#include <QRegularExpression>
#include <QStringList>
#include <QThread>
#include <QtTest/QtTest>

#include <algorithm>
#include <mutex>
#include <tuple>
#include <utility>

namespace {
constexpr std::chrono::milliseconds stall{300};

std::mutex g_logMutex;
QStringList g_log;

void logToList(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    std::ignore = type;
    std::ignore = context;
    const std::scoped_lock<std::mutex> lock(g_logMutex);
    g_log.append(msg);
}

bool hasLogLine(const QString& prefix)
{
    const std::scoped_lock<std::mutex> lock(g_logMutex);
    return std::any_of(g_log.begin(), g_log.end(),
                       [&prefix](const QString& line) { return line.startsWith(prefix); });
}

QStringList takeLog()
{
    const std::scoped_lock<std::mutex> lock(g_logMutex);
    return std::exchange(g_log, {});
}
} // namespace

class TestStallWatchdog : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void silentWhileRunning();
    void logsStallWithStack();
    void logsStallWhileLoadingLibrary();

private:
    QtMessageHandler previousHandler{nullptr};
};

void TestStallWatchdog::init()
{
    takeLog();
    previousHandler = qInstallMessageHandler(logToList);
}

void TestStallWatchdog::cleanup()
{
    qInstallMessageHandler(previousHandler);
}

void TestStallWatchdog::silentWhileRunning()
{
    const StallWatchdog watchdog{stall};
    QTest::qWait(stall.count() * 4);
    QCOMPARE(takeLog(), QStringList{});
}

void TestStallWatchdog::logsStallWithStack()
{
    {
        const StallWatchdog watchdog{stall};
        QThread::msleep(stall.count() * 3);
        QTRY_VERIFY(hasLogLine("Event loop ran again after "));
    }
    const QStringList log = takeLog();

    QCOMPARE(log.filter("Event loop stalled for ").size(), 1);
    QVERIFY(log.first().startsWith("Event loop stalled for "));
    QVERIFY(log.last().startsWith("Event loop ran again after "));
#if defined(__GLIBC__) || defined(Q_OS_MACOS)
    // The stalled thread's stack, from where the signal interrupted it, without
    // the signal handler's frames.
    const QString stack = log.join('\n');
    QVERIFY2(!stack.contains("Stacktrace::"), qPrintable(stack));
    QVERIFY2(stack.contains(QRegularExpression("QThread::m?sleep")), qPrintable(stack));
#ifdef __GLIBC__
    // msleep() waits in nanosleep().
    QVERIFY2(stack.contains("nanosleep"), qPrintable(stack));
#endif
#endif
}

void TestStallWatchdog::logsStallWhileLoadingLibrary()
{
#ifdef SLOW_LIBRARY
    // We hold the dynamic linker's lock during the stall, which looking up the
    // names for the stack needs, too.
    const StallWatchdog watchdog{stall};
    // On Windows, no thread can start while we load a library, so we give the
    // watchdog's thread time to start first.
    QTest::qWait(stall.count());
    QLibrary library{SLOW_LIBRARY};
    QVERIFY2(library.load(), qPrintable(library.errorString()));
    const QString log = takeLog().join('\n');

    // Logged during the stall, not after it.
    QVERIFY2(log.startsWith("Event loop stalled for "), qPrintable(log));
#if defined(__GLIBC__) || defined(Q_OS_MACOS)
    QVERIFY2(log.contains("slowlibrary"), qPrintable(log));
#endif
#else
    QSKIP("Needs a library that is slow to load");
#endif
}

QTEST_GUILESS_MAIN(TestStallWatchdog)
#include "stallwatchdog_test.moc"
