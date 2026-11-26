#include "app/bench_pen.h"

#include "platform/timer_resolution.h"

#include <QGuiApplication>
#include <QMetaObject>
#include <QScreen>
#include <QStringList>

namespace cumadh::app {

void BenchPenClock::start(std::chrono::microseconds interval) {
    stop();
    const uint64_t generation = ++m_generation;
    m_running = true;
    m_thread = std::thread([this, interval, generation] {
        auto next = std::chrono::steady_clock::now();
        while (m_running) {
            next += interval;
            platform::preciseSleepUntil(next);
            if (!m_running) {
                break;
            }
            QMetaObject::invokeMethod(
                this,
                [this, generation] {
                    if (m_running && m_generation == generation) {
                        emit tick();
                    }
                },
                Qt::QueuedConnection);
        }
    });
}

void BenchPenClock::stop() {
    m_running = false;
    if (m_thread.joinable()) {
        m_thread.join(); // at most one interval
    }
}

QScreen* benchScreen(const QString& choice) {
    const QList<QScreen*> screens = QGuiApplication::screens();
    if (choice.isEmpty()) {
        QScreen* fastest = nullptr;
        for (QScreen* screen : screens) {
            if (fastest == nullptr || screen->refreshRate() > fastest->refreshRate()) {
                fastest = screen;
            }
        }
        return fastest;
    }
    bool isIndex = false;
    const int index = choice.toInt(&isIndex);
    if (isIndex) {
        return index >= 0 && index < screens.size() ? screens[index] : nullptr;
    }
    for (QScreen* screen : screens) {
        if (screen->name().contains(choice, Qt::CaseInsensitive)) {
            return screen;
        }
    }
    return nullptr;
}

QString screenList() {
    QStringList lines;
    const QList<QScreen*> screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); ++i) {
        const QScreen* screen = screens[i];
        lines << QStringLiteral("%1: %2, %3 x %4 at %5 Hz")
                     .arg(i)
                     .arg(screen->name())
                     .arg(screen->size().width())
                     .arg(screen->size().height())
                     .arg(screen->refreshRate(), 0, 'f', 1);
    }
    return lines.join(QStringLiteral("; "));
}

} // namespace cumadh::app
