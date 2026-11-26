#pragma once

// A long file job (open, save, map extraction, export) on a worker thread with a progress
// dialog (ARCHITECTURE §7 "Job pool: ... baking ... cancellable jobs with progress"; PRD
// M4 map extraction; the .cumadh format, ADR-020).
//
// The work runs on its own QThread and reports a fraction through JobProgress; the
// dialog (window-modal, so the window takes no commands, strokes or shortcuts meanwhile)
// appears after half a second and has a Cancel button when the job can stop, which sets
// JobProgress::cancel for the work to see. When the work returns, `done` runs on the UI
// thread and the job deletes itself. An exception the work throws (running out of memory
// on a hostile or huge file) does not end the application: it is caught on the thread
// (core/math/run_catching.h) and `done` gets it as a translated sentence, empty when the
// work returned normally (M4 review B1). cancelAndWait() is for shutdown: it asks the work to
// stop and joins the thread (the window calls it before its children are destroyed,
// ADR-011 "Lifetime").

#include "core/math/run_catching.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

class QProgressDialog;
class QThread;
class QWidget;

namespace cumadh::app {

struct JobProgress {
    std::atomic<bool> cancel = false;
    // Thread-safe: posts the fraction (0-1) to the dialog.
    std::function<void(double fraction)> report;
};

class BackgroundJob final : public QObject {
    Q_OBJECT

  public:
    // Starts `work` now. `parent` owns the dialog (and the job).
    // `done(failure)`: `failure` is empty, or says why the work threw.
    static BackgroundJob* start(QWidget* parent, const QString& title, const QString& label, bool cancellable,
                                std::function<void(JobProgress&)> work,
                                std::function<void(const QString& failure)> done);

    // The sentence `done` gets for what a job's work threw (empty: nothing).
    static QString failureText(const ThreadFailure& failure);

    ~BackgroundJob() override; // joins the work if it still runs

    // Asks the work to stop and waits for it; `done` does not run.
    void cancelAndWait();
    // Whether the user asked to stop.
    bool cancelRequested() const { return m_progress->cancel.load(); }

  private:
    BackgroundJob(QWidget* parent, std::function<void(const QString&)> done);
    void finished();

    std::shared_ptr<JobProgress> m_progress = std::make_shared<JobProgress>();
    std::shared_ptr<std::atomic<int>> m_permille = std::make_shared<std::atomic<int>>(-1);
    std::function<void(const QString&)> m_done;
    std::shared_ptr<ThreadFailure> m_failure = std::make_shared<ThreadFailure>(); // set by the thread
    QThread* m_thread = nullptr;
    QPointer<QProgressDialog> m_dialog;
    bool m_abandoned = false;
};

} // namespace cumadh::app
