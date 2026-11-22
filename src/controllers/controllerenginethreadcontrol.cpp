#include "controllers/controllerenginethreadcontrol.h"

#include <QCoreApplication>

#include "moc_controllerenginethreadcontrol.cpp"
#include "util/assert.h"
#include "util/logger.h"
#include "util/mutex.h"
#include "util/thread_affinity.h"

namespace {
const mixxx::Logger kLogger("ControllerEngineThreadControl");
constexpr int kMaxPauseDurationMilliseconds = 1000;
} // namespace

ControllerEngineThreadControl::ControllerEngineThreadControl(QObject* parent)
        : QObject(parent) {
}
bool ControllerEngineThreadControl::pause() {
    VERIFY_OR_DEBUG_ASSERT_THIS_QOBJECT_THREAD_ANTI_AFFINITY() {
        return false;
    }
    const auto lock = lockMutex(&m_pauseMutex);
    m_pauseCount++;

    if (m_canPause && !m_isPaused) {
        emit pauseRequested();
    }

    while (m_canPause && !m_isPaused) {
        if (!m_isPausedCondition.wait(&m_pauseMutex, kMaxPauseDurationMilliseconds)) {
            kLogger.warning() << "Pause request timed out!";
            m_pauseCount--;
            return false;
        }
    }
    return !m_canPause || m_isPaused;
}
void ControllerEngineThreadControl::resume() {
    VERIFY_OR_DEBUG_ASSERT_THIS_QOBJECT_THREAD_ANTI_AFFINITY() {
        return;
    }
    const auto lock = lockMutex(&m_pauseMutex);
    if (m_pauseCount > 0) {
        m_pauseCount--;
    }
    m_isPaused = m_pauseCount > 0;
    // Both the engine thread and other requesters may be waiting.
    m_isPausedCondition.wakeAll();
}
bool ControllerEngineThreadControl::pauseAndRun(std::function<void()> task) {
    VERIFY_OR_DEBUG_ASSERT_THIS_QOBJECT_THREAD_ANTI_AFFINITY() {
        return false;
    }
    const auto lock = lockMutex(&m_pauseMutex);
    if (!m_canPause) {
        return false;
    }
    auto pTask = std::make_shared<Task>();
    pTask->function = std::move(task);
    m_tasks.append(pTask);
    m_pauseCount++;

    if (m_isPaused) {
        // Already paused for another requester: wake it to run our task too.
        m_isPausedCondition.wakeAll();
    } else {
        emit pauseRequested();
    }

    while (m_canPause && !(pTask->done && m_isPaused)) {
        if (!m_isPausedCondition.wait(&m_pauseMutex, kMaxPauseDurationMilliseconds)) {
            if (pTask->running) {
                // Never abandon a task half-way: it uses the caller's state.
                continue;
            }
            kLogger.warning() << "Pause-and-run request timed out!";
            m_tasks.removeOne(pTask);
            if (m_pauseCount > 0) {
                m_pauseCount--;
            }
            return false;
        }
    }
    if (!pTask->done) {
        // Pausing was disabled before the task ran (setCanPause(false) also
        // reset the pause count).
        m_tasks.removeOne(pTask);
        return false;
    }
    return true;
}
void ControllerEngineThreadControl::setCanPause(bool canPause) {
    DEBUG_ASSERT_THIS_QOBJECT_THREAD_AFFINITY();
    auto lock = lockMutex(&m_pauseMutex);
    m_canPause = canPause;

    if (m_canPause) {
        connect(this,
                &ControllerEngineThreadControl::pauseRequested,
                this,
                &ControllerEngineThreadControl::doPause,
                Qt::UniqueConnection);
    } else {
        // New signals may have been queued emitted requesting for pause, so we
        // manually process the event loop now to clear and handle those, before
        // disabling pausing. Without this, thread requesting pause will stay
        // stuck waiting on the condvar.
        lock.unlock();
        QCoreApplication::processEvents();
        lock.relock();

        disconnect(this,
                &ControllerEngineThreadControl::pauseRequested,
                this,
                &ControllerEngineThreadControl::doPause);

        m_isPaused = false;
        m_pauseCount = 0;
        m_isPausedCondition.wakeAll();
    }
}
void ControllerEngineThreadControl::doPause() {
    VERIFY_OR_DEBUG_ASSERT_THIS_QOBJECT_THREAD_AFFINITY() {
        return;
    }
    auto lock = lockMutex(&m_pauseMutex);
    // Run what pauseAndRun() requesters queued, on this thread, without
    // holding the lock (a task may take a while).
    const auto runTasks = [&]() {
        while (!m_tasks.isEmpty()) {
            const std::shared_ptr<Task> pTask = m_tasks.takeFirst();
            pTask->running = true;
            lock.unlock();
            pTask->function();
            lock.relock();
            pTask->running = false;
            pTask->done = true;
        }
    };
    runTasks();
    m_isPaused = m_pauseCount > 0;
    m_isPausedCondition.wakeAll();

    while (m_canPause && m_isPaused) {
        VERIFY_OR_DEBUG_ASSERT(m_isPausedCondition.wait(
                &m_pauseMutex, kMaxPauseDurationMilliseconds)) {
            kLogger.warning() << "Engine pause timed out!";
            m_isPaused = false;
            m_pauseCount = 0;
        };
        if (!m_tasks.isEmpty()) {
            runTasks();
            m_isPausedCondition.wakeAll();
        }
    }
    m_isPausedCondition.wakeAll();
}
