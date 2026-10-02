#include "app/background_job.h"

#include <QMetaObject>
#include <QProgressDialog>
#include <QThread>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace cre::app {

BackgroundJob::BackgroundJob(QWidget* parent, std::function<void()> done)
    : QObject(parent), m_done(std::move(done)) {}

BackgroundJob* BackgroundJob::start(QWidget* parent, const QString& title, const QString& label,
                                    bool cancellable, std::function<void(JobProgress&)> work,
                                    std::function<void()> done) {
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
    job->m_thread = QThread::create([work = std::move(work), progress] { work(*progress); });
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

void BackgroundJob::finished() {
    if (m_dialog) {
        m_dialog->reset();
        m_dialog->deleteLater();
    }
    m_thread->deleteLater();
    m_thread = nullptr;
    if (!m_abandoned && m_done) {
        m_done();
    }
    deleteLater();
}

} // namespace cre::app
