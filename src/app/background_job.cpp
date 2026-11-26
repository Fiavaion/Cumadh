#include "app/background_job.h"

#include "platform/crash_handler.h"

#include <QMetaObject>
#include <QProgressDialog>
#include <QThread>
#include <QWidget>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>

namespace cumadh::app {

BackgroundJob::BackgroundJob(QWidget* parent, std::function<void(const QString&)> done)
    : QObject(parent), m_done(std::move(done)) {}

BackgroundJob* BackgroundJob::start(QWidget* parent, const QString& title, const QString& label,
                                    bool cancellable, std::function<void(JobProgress&)> work,
                                    std::function<void(const QString& failure)> done) {
    auto* job = new BackgroundJob(parent, std::move(done));
    auto* dialog = new QProgressDialog(label, cancellable ? tr("Cancel") : QString(), 0, 1000, parent);
    dialog->setObjectName(QStringLiteral("dialog.progress"));
    dialog->setWindowTitle(title);
    dialog->setAccessibleName(title);
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setMinimumDuration(500);
    dialog->setAutoClose(false);
    dialog->setAutoReset(false);
    dialog->setValue(0);
    job->m_dialog = dialog;
    if (cancellable) {
        std::shared_ptr<JobProgress> progress = job->m_progress;
        connect(dialog, &QProgressDialog::canceled, job, [progress, dialog] {
            progress->cancel = true;
            dialog->setLabelText(tr("Stopping…"));
        });
    }

    // Progress crosses threads as a number; the dialog is updated on the UI thread, at
    // most once per change of a thousandth.
    std::shared_ptr<std::atomic<int>> permille = job->m_permille;
    QPointer<QProgressDialog> target = dialog;
    job->m_progress->report = [permille, target](double fraction) {
        const int value = static_cast<int>(std::lround(std::clamp(fraction, 0.0, 1.0) * 1000.0));
        if (permille->exchange(value) != value && target) {
            QMetaObject::invokeMethod(
                target.data(),
                [target, permille] {
                    if (target) {
                        target->setValue(permille->load());
                    }
                },
                Qt::QueuedConnection);
        }
    };
    std::shared_ptr<JobProgress> progress = job->m_progress;
    std::shared_ptr<ThreadFailure> failure = job->m_failure;
    // Read by finished() on the UI thread after QThread::finished, which orders the write.
    job->m_thread = QThread::create([work = std::move(work), progress, failure] {
        platform::prepareThreadForCrashes(); // a stack overflow here still gets a crash file (TD-045)
        *failure = runCatching([&] { work(*progress); });
    });
    connect(job->m_thread, &QThread::finished, job, &BackgroundJob::finished);
    job->m_thread->start();
    return job;
}

BackgroundJob::~BackgroundJob() {
    if (m_thread != nullptr) {
        m_progress->cancel = true;
        m_thread->wait();
        delete m_thread;
    }
}

void BackgroundJob::cancelAndWait() {
    m_abandoned = true;
    m_progress->cancel = true;
    if (m_thread != nullptr) {
        m_thread->wait();
    }
}

QString BackgroundJob::failureText(const ThreadFailure& failure) {
    switch (failure.kind) {
    case ThreadFailure::Kind::None: return {};
    case ThreadFailure::Kind::OutOfMemory: return tr("There was not enough memory to finish it.");
    case ThreadFailure::Kind::Exception:
        //: %1 the error's own (English) description
        return tr("It stopped with an unexpected error (%1).")
            .arg(QString::fromStdString(failure.describe()));
    }
    return {};
}

void BackgroundJob::finished() {
    if (m_dialog) {
        m_dialog->reset();
        m_dialog->deleteLater();
    }
    m_thread->deleteLater();
    m_thread = nullptr;
    if (m_failure->failed()) {
        spdlog::error("A background job failed: {}", m_failure->describe());
    }
    if (!m_abandoned && m_done) {
        m_done(failureText(*m_failure));
    }
    deleteLater();
}

} // namespace cumadh::app
