// Jobs and failures on the StrokeWorker thread (sculpt/stroke_worker.h; M4 review B1, F3):
// a job queued while a stroke is open runs only after that stroke has ended (a render
// thread that restarts mid-stroke asks for the paint to be sent again, and that job must not
// change what the open stroke is using), jobs keep their order, and nothing a stroke or a
// job throws leaves the thread: it becomes the outcome's failure and the worker goes on.

#include "sculpt/stroke_worker.h"

#include "core/multires/multires_mesh.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

// Records what happens, in order, from the worker thread (read after waitUntilIdle()).
struct Log {
    std::mutex mutex;
    std::vector<std::string> events;
    void add(std::string event) {
        const std::lock_guard lock(mutex);
        events.push_back(std::move(event));
    }
};

// A WorkerStroke that logs its calls and, if asked, throws from add().
class LoggingStroke final : public WorkerStroke {
  public:
    LoggingStroke(Log& log, bool throwOnAdd) : m_log(log), m_throw(throwOnAdd) {}
    bool begin(WorkerPool&) override {
        m_log.add("begin");
        return true;
    }
    void add(const input::PointerSample&, Vec2) override {
        m_log.add("sample");
        if (m_throw) {
            throw std::bad_alloc();
        }
    }
    std::unique_ptr<Command> finish(std::string) override {
        m_log.add("finish");
        return nullptr;
    }
    void flush(uint64_t) override {}
    StrokeStats stats() const override { return {}; }

  private:
    Log& m_log;
    bool m_throw = false;
};

StrokeSample sample() { return StrokeSample{input::PointerSample{}, kViewport, 0}; }

} // namespace

TEST_CASE("A job queued during an open stroke runs after the stroke ends and jobs keep their order",
          "[sculpt][worker][jobs]") {
    auto mesh = std::make_shared<MultiresMesh>(goldenSphere(1));
    Log log;
    StrokeWorker worker(nullptr, [&](StrokeOutcome&) { log.add("finished"); });
    worker.run([&] { log.add("job 1"); }, nullptr, nullptr);
    worker.beginStroke(std::make_unique<LoggingStroke>(log, false), mesh, 0, nullptr);
    worker.addSample(sample());
    // The render thread restarted: the paint is to be sent again, mid-stroke.
    worker.run([&] { log.add("job 2"); }, nullptr, nullptr);
    worker.addSample(sample());
    worker.run([&] { log.add("job 3"); }, nullptr, nullptr);
    worker.endStroke("stroke");
    worker.run([&] { log.add("job 4"); }, nullptr, nullptr);
    worker.waitUntilIdle();
    const std::vector<std::string> expected = {"job 1",    "begin", "sample", "sample", "finish",
                                               "finished", "job 2", "job 3",  "job 4"};
    CHECK(log.events == expected);
    CHECK_FALSE(worker.strokeInProgress());
}

TEST_CASE("A stroke that runs out of memory is ended with the failure and the worker goes on",
          "[sculpt][worker][jobs]") {
    auto mesh = std::make_shared<MultiresMesh>(goldenSphere(1));
    Log log;
    std::vector<StrokeOutcome> outcomes;
    std::mutex outcomesMutex;
    StrokeWorker worker(nullptr, [&](StrokeOutcome& outcome) {
        const std::lock_guard lock(outcomesMutex);
        outcomes.push_back(std::move(outcome));
    });
    worker.beginStroke(std::make_unique<LoggingStroke>(log, true), mesh, 0, nullptr);
    worker.addSample(sample());
    worker.addSample(sample()); // not taken: the stroke stopped at the first
    worker.endStroke("stroke");
    worker.run([] { throw std::runtime_error("a job broke"); }, nullptr, nullptr);
    worker.beginStroke(std::make_unique<LoggingStroke>(log, false), mesh, 0, nullptr);
    worker.addSample(sample());
    worker.endStroke("next");
    worker.waitUntilIdle(); // returns: every stroke and job was counted done
    const std::vector<std::string> expected = {"begin", "sample", "finish", "begin", "sample", "finish"};
    CHECK(log.events == expected);
    REQUIRE(outcomes.size() == 3);
    CHECK(outcomes[0].failure.kind == ThreadFailure::Kind::OutOfMemory);
    CHECK(outcomes[0].started); // it had begun: what it did is recorded
    CHECK_FALSE(outcomes[0].job);
    CHECK(outcomes[1].job);
    CHECK(outcomes[1].failure.describe() == "a job broke");
    CHECK_FALSE(outcomes[2].failure.failed());
}
