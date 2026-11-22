#pragma once

#include <QList>
#include <QMutex>
#include <QObject>
#include <QWaitCondition>
#include <functional>
#include <memory>

/// @brief A ControllerEngineThreadControl can be used to orchestrate thread
/// pausing on a ControllerScriptEngineBase. Pausing is required by the
/// rendering thread (https://doc.qt.io/qt-6/qquickrendercontrol.html#sync).
/// This offscreen render thread is used to pause the main "GUI thread" for onboard
/// screens.
/// The Qt documentation isn't completely clear about this, but after
/// testing, it appears that the "GUI main thread" is the thread where the QML
/// engine lives in (also the main thread if we were using a
/// QMLApplication, which isn't the case here)
class ControllerEngineThreadControl : public QObject {
    Q_OBJECT
  public:
    explicit ControllerEngineThreadControl(QObject* parent = nullptr);

  public slots:
    // The following slots may be used by the rendering engine to pause the thread.
    // They must be called from a different thread than ControllerEngineThreadControl's.
    bool pause();
    void resume();

  public:
    // Like pause(), but the engine thread first runs `task`, then stays paused
    // until resume(). For work that must happen on the thread that owns the
    // QML items, such as QQuickRenderControl::polishItems(): polishing can
    // create items (ListView delegates, Loaders), which must belong to the
    // QML engine's thread. Must be called from a different thread. Returns
    // false, and the task does not run, if pausing is disabled or times out.
    bool pauseAndRun(std::function<void()> task);

  public slots:

    // Change whether or not it is possible to pause the thread. Should be
    // called from the same thread as ControllerEngineThreadControl.
    void setCanPause(bool canPause);
  private slots:
    // Used to effectively pause the thread. Must be called from the same thread
    // as ControllerEngineThreadControl.
    void doPause();

  signals:
    void pauseRequested();

  private:
    struct Task {
        std::function<void()> function;
        bool running{false};
        bool done{false};
    };

    QList<std::shared_ptr<Task>> m_tasks; // waiting to run on the engine thread
    QWaitCondition m_isPausedCondition;
    QMutex m_pauseMutex;
    int m_pauseCount{0};
    bool m_isPaused{false};
    bool m_canPause{false};
};
