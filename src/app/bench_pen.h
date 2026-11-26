#pragma once

// What the latency benchmarks (`cumadh --bench-stroke`, `cumadh --bench-paint`) share about their
// synthetic pen and the screen they measure on (ADR-032).
//
// BenchPenClock ticks at the pen's rate from a thread of its own that sleeps with
// platform::preciseSleepUntil, and delivers each tick to the UI thread as a queued call.
// A Qt::PreciseTimer would be simpler, but on Windows it is a multimedia timer, which raises
// the whole process's timer resolution to 1 ms and with it the precision of the render
// thread's pacing wait: the benchmark would then measure a better-paced app than a student
// runs (review B1). This clock leaves the process's timer resolution alone.

#include <QObject>
#include <QString>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

class QScreen;

namespace cumadh::app {

class BenchPenClock final : public QObject {
    Q_OBJECT

  public:
    explicit BenchPenClock(QObject* parent = nullptr) : QObject(parent) {}
    ~BenchPenClock() override { stop(); }

    // Ticks every `interval` until stop(). Starting again restarts the clock.
    void start(std::chrono::microseconds interval);
    // No tick arrives after this returns (ticks already queued are dropped).
    void stop();

  signals:
    void tick();

  private:
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<uint64_t> m_generation{0};
};

// The screen to measure on: `choice` is an index into QGuiApplication::screens() or a part
// of a screen's name (`--bench-screen`); empty picks the screen with the highest refresh
// rate. Null if nothing matches.
QScreen* benchScreen(const QString& choice);
// "name, W x H at R Hz" of every screen, for an error message.
QString screenList();

} // namespace cumadh::app
