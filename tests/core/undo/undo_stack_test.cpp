// UndoStack (core/undo/undo_stack.h): history, redo branch, lending a command to a
// worker, the clean marker, notifications and the memory cap, on stand-in commands that
// add to a counter.

#include "core/undo/undo_stack.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using cumadh::Command;
using cumadh::MeshChange;
using cumadh::UndoEvent;
using cumadh::UndoStack;

namespace {

struct Counter {
    int value = 0;
    std::vector<std::string> log; // "+name" on redo, "-name" on undo
};

// Adds `delta` to a counter. Its size can differ between done and undone, and two with
// the same non-zero merge key merge into one of `mergedBytes`.
class AddCommand final : public Command {
  public:
    AddCommand(Counter& counter, std::string name, int delta, std::size_t bytes)
        : m_counter(&counter), m_name(std::move(name)), m_delta(delta), m_doneBytes(bytes),
          m_undoneBytes(bytes) {}

    AddCommand& undoneBytes(std::size_t bytes) {
        m_undoneBytes = bytes;
        return *this;
    }
    AddCommand& mergeable(int key, std::size_t mergedBytes) {
        m_mergeKey = key;
        m_mergedBytes = mergedBytes;
        return *this;
    }
    AddCommand& failing() {
        m_fails = true;
        return *this;
    }

    const std::string& label() const override { return m_name; }
    bool redo() override {
        if (m_fails) {
            return false;
        }
        m_counter->value += m_delta;
        m_counter->log.push_back("+" + m_name);
        m_done = true;
        return true;
    }
    void undo() override {
        m_counter->value -= m_delta;
        m_counter->log.push_back("-" + m_name);
        m_done = false;
    }
    std::size_t byteSize() const override { return m_done ? m_doneBytes : m_undoneBytes; }
    void collectChanges(std::vector<MeshChange>&) const override {}
    std::unique_ptr<Command> coalescedWith(const Command& newer) const override {
        const auto* other = dynamic_cast<const AddCommand*>(&newer);
        if (other == nullptr || m_mergeKey == 0 || other->m_mergeKey != m_mergeKey) {
            return nullptr;
        }
        auto merged = std::make_unique<AddCommand>(*m_counter, m_name + other->m_name,
                                                   m_delta + other->m_delta, m_mergedBytes);
        merged->m_mergeKey = m_mergeKey;
        merged->m_mergedBytes = m_mergedBytes;
        merged->m_done = true;
        return merged;
    }

  private:
    Counter* m_counter;
    std::string m_name;
    int m_delta;
    std::size_t m_doneBytes;
    std::size_t m_undoneBytes;
    int m_mergeKey = 0;
    std::size_t m_mergedBytes = 0;
    bool m_fails = false;
    bool m_done = false;
};

std::unique_ptr<AddCommand> add(Counter& counter, std::string name, int delta, std::size_t bytes = 100) {
    return std::make_unique<AddCommand>(counter, std::move(name), delta, bytes);
}

// totalBytes() against the sum of what each recorded command reports now.
std::size_t sumOfEntries(const UndoStack& stack) {
    std::size_t sum = 0;
    for (std::size_t i = 0; i < stack.count(); ++i) {
        sum += stack.command(i).byteSize();
    }
    return sum;
}

} // namespace

TEST_CASE("UndoStack executes, undoes and redoes commands in order", "[undo]") {
    Counter counter;
    UndoStack stack;
    CHECK_FALSE(stack.canUndo());
    CHECK_FALSE(stack.undo());

    REQUIRE(stack.execute(add(counter, "a", 1)));
    REQUIRE(stack.execute(add(counter, "b", 10)));
    CHECK(counter.value == 11);
    CHECK(stack.count() == 2);
    CHECK(stack.index() == 2);
    CHECK_FALSE(stack.canRedo());

    REQUIRE(stack.undo());
    CHECK(counter.value == 1);
    REQUIRE(stack.undo());
    CHECK(counter.value == 0);
    CHECK_FALSE(stack.undo());
    REQUIRE(stack.redo());
    REQUIRE(stack.redo());
    CHECK_FALSE(stack.redo());
    CHECK(counter.value == 11);
    CHECK(counter.log == std::vector<std::string>{"+a", "+b", "-b", "-a", "+a", "+b"});
}

TEST_CASE("UndoStack drops a command that cannot apply", "[undo]") {
    Counter counter;
    UndoStack stack;
    REQUIRE(stack.execute(add(counter, "a", 1)));
    REQUIRE(stack.undo());
    auto failing = add(counter, "f", 5);
    failing->failing();
    CHECK_FALSE(stack.execute(std::move(failing)));
    CHECK(stack.count() == 1); // the redo branch survives a command that did nothing
    CHECK(stack.canRedo());
}

TEST_CASE("UndoStack push records an applied command without applying it again", "[undo]") {
    Counter counter;
    UndoStack stack;
    auto command = add(counter, "a", 3);
    REQUIRE(command->redo()); // the caller applied it
    REQUIRE(stack.push(std::move(command)));
    CHECK(counter.value == 3);
    REQUIRE(stack.undo());
    CHECK(counter.value == 0);
}

TEST_CASE("A new command discards the redo branch", "[undo]") {
    Counter counter;
    UndoStack stack;
    REQUIRE(stack.execute(add(counter, "a", 1, 100)));
    REQUIRE(stack.execute(add(counter, "b", 10, 200)));
    REQUIRE(stack.execute(add(counter, "c", 100, 300)));
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    CHECK(counter.value == 1);

    REQUIRE(stack.execute(add(counter, "d", 1000, 400)));
    CHECK(stack.count() == 2);
    CHECK(stack.index() == 2);
    CHECK_FALSE(stack.canRedo());
    CHECK(stack.command(1).label() == "d");
    CHECK(stack.totalBytes() == 500);
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    CHECK(counter.value == 0);
    REQUIRE(stack.redo());
    REQUIRE(stack.redo());
    CHECK(counter.value == 1001);
}

TEST_CASE("A lent command blocks every change of the stack until it is settled", "[undo]") {
    // The protocol for an undo or redo run on a worker (undo_stack.h "Threads"): while
    // the command is lent nothing on the owner's thread may destroy or replace it.
    Counter counter;
    UndoStack stack;
    std::vector<UndoEvent> events;
    stack.setListener([&events](UndoEvent event, const Command*) { events.push_back(event); });
    REQUIRE(stack.execute(add(counter, "a", 1)));
    auto b = add(counter, "b", 10, 100);
    b->undoneBytes(700); // like a level held while undone
    REQUIRE(stack.execute(std::move(b)));
    events.clear();

    Command* lent = stack.beginUndo();
    REQUIRE(lent != nullptr);
    CHECK(lent->label() == "b");
    CHECK(stack.lent());
    CHECK_FALSE(stack.canUndo());
    CHECK_FALSE(stack.canRedo());
    CHECK_FALSE(stack.undo());
    CHECK_FALSE(stack.redo());
    CHECK(stack.beginUndo() == nullptr);
    CHECK(stack.beginRedo() == nullptr);
    CHECK_FALSE(stack.push(add(counter, "c", 100)));
    CHECK_FALSE(stack.execute(add(counter, "d", 1000)));
    CHECK_FALSE(stack.clear());
    CHECK_FALSE(stack.setByteBudget(0));
    CHECK(stack.count() == 2);
    CHECK(stack.index() == 2);
    CHECK(counter.value == 11); // "d" was refused before it applied
    CHECK(events.empty());

    lent->undo(); // the worker's part
    stack.finishStep(true);
    CHECK_FALSE(stack.lent());
    CHECK(stack.index() == 1);
    CHECK(counter.value == 1);
    CHECK(stack.totalBytes() == 800);
    CHECK(stack.totalBytes() == sumOfEntries(stack));
    CHECK(events == std::vector<UndoEvent>{UndoEvent::Undone});

    lent = stack.beginRedo();
    REQUIRE(lent != nullptr);
    REQUIRE(lent->redo());
    stack.finishStep(true);
    CHECK(stack.index() == 2);
    CHECK(counter.value == 11);
    CHECK(stack.totalBytes() == 200);

    SECTION("a step that did not apply leaves the index") {
        REQUIRE(stack.beginUndo() != nullptr);
        stack.finishStep(false);
        CHECK_FALSE(stack.lent());
        CHECK(stack.index() == 2);
        CHECK(stack.canUndo());
    }
    SECTION("settling with nothing lent does nothing") {
        stack.finishStep(true);
        CHECK(stack.index() == 2);
    }
}

TEST_CASE("The clean marker follows the saved state", "[undo]") {
    Counter counter;
    UndoStack stack;
    CHECK(stack.isClean()); // nothing done yet
    REQUIRE(stack.execute(add(counter, "a", 1)));
    CHECK_FALSE(stack.isClean());
    stack.setClean();
    CHECK(stack.isClean());
    REQUIRE(stack.execute(add(counter, "b", 1)));
    CHECK_FALSE(stack.isClean());
    REQUIRE(stack.undo());
    CHECK(stack.isClean());
    REQUIRE(stack.undo());
    CHECK_FALSE(stack.isClean());
    REQUIRE(stack.redo());
    CHECK(stack.isClean());

    SECTION("a saved state on a discarded redo branch is gone") {
        REQUIRE(stack.undo());
        REQUIRE(stack.execute(add(counter, "c", 1)));
        REQUIRE(stack.undo());
        CHECK_FALSE(stack.isClean()); // state 0, but the saved state was "a" and it was cut
        REQUIRE(stack.redo());
        CHECK_FALSE(stack.isClean());
    }
    SECTION("clear forgets it") {
        stack.clear();
        CHECK(stack.count() == 0);
        CHECK_FALSE(stack.isClean());
        stack.setClean();
        CHECK(stack.isClean());
    }
}

TEST_CASE("The listener hears every change of the history", "[undo]") {
    Counter counter;
    UndoStack stack;
    std::vector<std::pair<UndoEvent, std::string>> events;
    stack.setListener([&events](UndoEvent event, const Command* command) {
        events.emplace_back(event, command != nullptr ? command->label() : std::string{});
    });
    REQUIRE(stack.execute(add(counter, "a", 1)));
    REQUIRE(stack.undo());
    REQUIRE(stack.redo());
    stack.setClean();
    stack.clear();
    const std::vector<std::pair<UndoEvent, std::string>> expected{{UndoEvent::Recorded, "a"},
                                                                  {UndoEvent::Undone, "a"},
                                                                  {UndoEvent::Redone, "a"},
                                                                  {UndoEvent::Marked, ""},
                                                                  {UndoEvent::Cleared, ""}};
    CHECK(events == expected);
}

TEST_CASE("The memory cap drops the oldest entries and keeps exact accounts", "[undo]") {
    Counter counter;
    UndoStack stack(1000);
    std::vector<UndoEvent> events;
    stack.setListener([&events](UndoEvent event, const Command*) { events.push_back(event); });
    REQUIRE(stack.execute(add(counter, "a", 1, 300)));
    REQUIRE(stack.execute(add(counter, "b", 10, 300)));
    REQUIRE(stack.execute(add(counter, "c", 100, 300)));
    CHECK(stack.totalBytes() == 900);
    CHECK(stack.count() == 3);

    REQUIRE(stack.execute(add(counter, "d", 1000, 300))); // 1200 > 1000: "a" goes
    CHECK(events.back() == UndoEvent::Trimmed);
    CHECK(stack.count() == 3);
    CHECK(stack.index() == 3);
    CHECK(stack.totalBytes() == 900);
    CHECK(stack.totalBytes() == sumOfEntries(stack));
    CHECK(stack.command(0).label() == "b");

    REQUIRE(stack.execute(add(counter, "e", 10000, 650))); // 1550: "b" and "c" go
    CHECK(stack.count() == 2);
    CHECK(stack.totalBytes() == 950);
    while (stack.undo()) {
    }
    CHECK(counter.value == 111); // the oldest state left: after "a", "b" and "c"
}

TEST_CASE("The memory cap keeps the newest command even if it alone is over budget", "[undo]") {
    Counter counter;
    UndoStack stack(1000);
    REQUIRE(stack.execute(add(counter, "a", 1, 300)));
    REQUIRE(stack.execute(add(counter, "huge", 10, 5000)));
    CHECK(stack.count() == 1);
    CHECK(stack.totalBytes() == 5000);
    REQUIRE(stack.undo());
    CHECK(counter.value == 1);
}

TEST_CASE("The memory cap merges the oldest entries when the merge is no larger than the newer", "[undo]") {
    Counter counter;
    UndoStack stack(1000);
    auto a = add(counter, "a", 1, 300);
    a->mergeable(1, 350);
    auto b = add(counter, "b", 10, 400);
    b->mergeable(1, 350);
    REQUIRE(stack.execute(std::move(a)));
    REQUIRE(stack.execute(std::move(b)));
    REQUIRE(stack.execute(add(counter, "c", 100, 400))); // 1100 > 1000

    CHECK(stack.count() == 2);
    CHECK(stack.command(0).label() == "ab");
    CHECK(stack.totalBytes() == 750);
    CHECK(stack.totalBytes() == sumOfEntries(stack));
    while (stack.undo()) {
    }
    CHECK(counter.value == 0); // the state before "a" is still reachable
    while (stack.redo()) {
    }
    CHECK(counter.value == 111);
}

TEST_CASE("The memory cap drops the oldest entry when merging would not save enough", "[undo]") {
    Counter counter;
    UndoStack stack(1000);
    auto a = add(counter, "a", 1, 300);
    a->mergeable(1, 600); // larger than "b": dropping "a" frees more
    auto b = add(counter, "b", 10, 400);
    b->mergeable(1, 600);
    REQUIRE(stack.execute(std::move(a)));
    REQUIRE(stack.execute(std::move(b)));
    REQUIRE(stack.execute(add(counter, "c", 100, 400)));

    CHECK(stack.count() == 2);
    CHECK(stack.command(0).label() == "b");
    CHECK(stack.totalBytes() == 800);
    while (stack.undo()) {
    }
    CHECK(counter.value == 1);
}

TEST_CASE("Trimming away the clean state leaves no state clean", "[undo]") {
    Counter counter;
    UndoStack stack(1000);
    REQUIRE(stack.execute(add(counter, "a", 1, 300)));
    stack.setClean(); // state 1
    REQUIRE(stack.execute(add(counter, "b", 1, 300)));
    REQUIRE(stack.execute(add(counter, "c", 1, 300)));
    REQUIRE(stack.execute(add(counter, "d", 1, 300))); // drops "a": state 1 is now the oldest, index 0
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    CHECK(stack.isClean()); // still reachable, renumbered to 0

    REQUIRE(stack.redo());
    REQUIRE(stack.redo());
    REQUIRE(stack.redo());
    stack.setByteBudget(600); // drops "b": the clean state goes with it
    CHECK(stack.count() == 2);
    while (stack.undo()) {
    }
    CHECK_FALSE(stack.isClean());
}

TEST_CASE("Lowering the budget trims applied entries only, never the redo branch", "[undo]") {
    Counter counter;
    UndoStack stack;
    REQUIRE(stack.execute(add(counter, "a", 1, 300)));
    REQUIRE(stack.execute(add(counter, "b", 10, 300)));
    REQUIRE(stack.execute(add(counter, "c", 100, 300)));
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    stack.setByteBudget(0);
    CHECK(stack.count() == 2);
    CHECK(stack.index() == 0);
    CHECK(stack.command(0).label() == "b");
    REQUIRE(stack.redo());
    REQUIRE(stack.redo());
    CHECK(counter.value == 111);
}

TEST_CASE("Accounting follows a command whose size changes when undone", "[undo]") {
    Counter counter;
    UndoStack stack;
    auto command = add(counter, "level", 1, 100);
    command->undoneBytes(5000); // like a deleted level held while undone
    REQUIRE(stack.execute(std::move(command)));
    CHECK(stack.totalBytes() == 100);
    REQUIRE(stack.undo());
    CHECK(stack.totalBytes() == 5000);
    REQUIRE(stack.redo());
    CHECK(stack.totalBytes() == 100);
}

TEST_CASE("undoBudgetForRam takes a clamped fraction of RAM", "[undo]") {
    CHECK(cumadh::undoBudgetForRam(16ull << 30, 0.125) == (2ull << 30));
    CHECK(cumadh::undoBudgetForRam(1000, 2.0) == 1000);
    CHECK(cumadh::undoBudgetForRam(1000, -1.0) == 0);
    CHECK(UndoStack{}.byteBudget() == UndoStack::kDefaultByteBudget);
}
