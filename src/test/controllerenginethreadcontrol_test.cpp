#include "controllers/controllerenginethreadcontrol.h"

#include <gtest/gtest.h>

#include <QThread>
#include <atomic>

#include "test/mixxxtest.h"

class ControllerEngineThreadControlTest : public MixxxTest {};

namespace {

Qt::HANDLE threadIdOf(QObject* pObject) {
    Qt::HANDLE id = nullptr;
    QMetaObject::invokeMethod(
            pObject,
            [&id]() {
                id = QThread::currentThreadId();
            },
            Qt::BlockingQueuedConnection);
    return id;
}

void setCanPauseOnItsThread(ControllerEngineThreadControl* pControl, bool canPause) {
    QMetaObject::invokeMethod(
            pControl,
            [pControl, canPause]() {
                pControl->setCanPause(canPause);
            },
            Qt::BlockingQueuedConnection);
}

} // namespace

// The rendering thread polishes the QML scene through pauseAndRun(), so that
// items created while polishing (ListView delegates) belong to the engine
// thread, and then syncs while that thread stays paused.
TEST_F(ControllerEngineThreadControlTest, PauseAndRunRunsTheTaskOnTheEngineThread) {
    QThread engineThread;
    engineThread.setObjectName("TestEngineThread");
    auto* pControl = new ControllerEngineThreadControl();
    pControl->moveToThread(&engineThread);
    engineThread.start();
    const Qt::HANDLE engineThreadId = threadIdOf(pControl);
    setCanPauseOnItsThread(pControl, true);

    // Several frames in a row, as the render loop does.
    std::atomic<int> runs = 0;
    for (int frame = 0; frame < 5; ++frame) {
        Qt::HANDLE taskThreadId = nullptr;
        ASSERT_TRUE(pControl->pauseAndRun([&]() {
            taskThreadId = QThread::currentThreadId();
            ++runs;
        }));
        EXPECT_EQ(engineThreadId, taskThreadId);
        pControl->resume();
    }
    EXPECT_EQ(5, runs.load());

    // Plain pausing still works alongside it.
    EXPECT_TRUE(pControl->pause());
    pControl->resume();

    // With pausing disabled (shut-down), the task is refused and never runs.
    setCanPauseOnItsThread(pControl, false);
    bool ran = false;
    EXPECT_FALSE(pControl->pauseAndRun([&]() {
        ran = true;
    }));
    EXPECT_FALSE(ran);

    QMetaObject::invokeMethod(pControl, &QObject::deleteLater);
    engineThread.quit();
    engineThread.wait();
}
