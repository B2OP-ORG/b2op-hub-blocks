#include "undo/Store.h"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace b2op::undo;

namespace
{

/// Appends a letter to a text; undo removes it.
class Append final : public Step
{
  public:
    Append(std::string& text, char letter, const void* owner = nullptr, std::size_t size = 0)
        : m_text(text), m_letter(letter), m_owner(owner), m_size(size)
    {
        m_text += letter;
    }
    void apply(Direction direction, Finish finish) override
    {
        if (outcome == Outcome::Done)
        {
            if (direction == Direction::Back)
                m_text.pop_back();
            else
                m_text += m_letter;
        }
        if (later)
            *later = std::move(finish);
        else
            finish(outcome);
    }
    const void* owner() const override { return m_owner; }
    std::size_t size() const override { return m_size; }

    Outcome outcome = Outcome::Done;
    Finish* later = nullptr;

  private:
    std::string& m_text;
    char m_letter;
    const void* m_owner;
    std::size_t m_size;
};

} // namespace

TEST_CASE("steps are undone and made again in order, and a new one ends redo")
{
    const auto scope = Scope::create();
    std::string text;
    CHECK_FALSE(scope->undo());
    for (const char c : {'a', 'b', 'c'})
        scope->push(std::make_shared<Append>(text, c));
    CHECK(scope->undo());
    CHECK(scope->undo());
    CHECK(text == "a");
    CHECK(scope->newest() == nullptr);
    CHECK(scope->redo());
    CHECK(text == "ab");
    scope->push(std::make_shared<Append>(text, 'x'));
    CHECK_FALSE(scope->canRedo());
    CHECK(scope->newest() == scope->previous());
    while (scope->undo())
        ;
    CHECK(text.empty());
}

TEST_CASE("a step that fails stays or goes")
{
    const auto scope = Scope::create();
    std::string text;
    scope->push(std::make_shared<Append>(text, 'a'));
    const auto step = std::make_shared<Append>(text, 'b');
    scope->push(step);
    step->outcome = Outcome::Kept;
    CHECK(scope->undo());
    CHECK(scope->previous() == step.get());
    CHECK_FALSE(scope->canRedo());
    step->outcome = Outcome::Dropped;
    CHECK(scope->undo());
    CHECK_FALSE(scope->canRedo());
    CHECK(scope->canUndo());
    CHECK(scope->previous() != step.get());
}

TEST_CASE("work that ends later: nothing else runs, new steps wait")
{
    auto scope = Scope::create();
    std::string text;
    Step::Finish finish;
    const auto slow = std::make_shared<Append>(text, 'a');
    slow->later = &finish;
    scope->push(slow);
    CHECK(scope->undo());
    CHECK(scope->isApplying());
    CHECK_FALSE(scope->canUndo());
    CHECK_FALSE(scope->canRedo());
    scope->push(std::make_shared<Append>(text, 'b'));
    CHECK(scope->previous() == slow.get());
    SUBCASE("then it ends")
    {
        finish(Outcome::Done);
        finish(Outcome::Done); // a second call does nothing
        CHECK_FALSE(scope->canRedo());
        CHECK(scope->previous() != slow.get());
        CHECK(scope->undo());
        CHECK_FALSE(scope->canUndo());
    }
    SUBCASE("the scope was cleared meanwhile")
    {
        scope->clear();
        finish(Outcome::Done);
        CHECK_FALSE(scope->canUndo());
        CHECK_FALSE(scope->canRedo());
    }
    SUBCASE("the scope is gone")
    {
        scope.reset();
        finish(Outcome::Done);
    }
}

TEST_CASE("steps of an owner can be taken out on both sides")
{
    const auto scope = Scope::create();
    std::string text;
    const int editor = 0;
    scope->push(std::make_shared<Append>(text, 'a', &editor));
    scope->push(std::make_shared<Append>(text, 'b'));
    scope->push(std::make_shared<Append>(text, 'c', &editor));
    scope->undo();
    scope->remove(&editor);
    CHECK(scope->canUndo());
    CHECK_FALSE(scope->canRedo());
    scope->undo();
    CHECK_FALSE(scope->canUndo());
}

TEST_CASE("old steps go when there are too many, or too big ones")
{
    const auto scope = Scope::create();
    std::string text;
    const auto count = [&] {
        std::size_t n = 0;
        while (scope->undo())
            ++n;
        return n;
    };
    SUBCASE("many")
    {
        for (std::size_t i = 0; i < Scope::kMaxSteps + 5; ++i)
            scope->push(std::make_shared<Append>(text, 'a'));
        CHECK(count() == Scope::kMaxSteps);
    }
    SUBCASE("big")
    {
        for (int i = 0; i < 5; ++i)
            scope->push(std::make_shared<Append>(text, 'a', nullptr, Scope::kMaxBytes / 2));
        CHECK(count() == 2);
        scope->push(std::make_shared<Append>(text, 'a', nullptr, Scope::kMaxBytes * 2));
        CHECK(count() == 1);
    }
}

TEST_CASE("undo acts on the view with the focus only")
{
    Store store;
    std::string file;
    std::string hub;
    const auto editor = store.scope("file:1:main.py");
    const auto files = store.scope("hub:A");
    editor->push(std::make_shared<Append>(file, 'a'));
    files->push(std::make_shared<Append>(hub, 'a'));
    CHECK_FALSE(store.undo());
    store.focus(editor);
    CHECK(store.undo());
    CHECK_FALSE(store.undo());
    CHECK(file.empty());
    CHECK(hub == "a");
    store.focus(files);
    files->setHeld(true);
    CHECK_FALSE(store.canUndo());
    files->setHeld(false);
    CHECK(store.canUndo());
    store.focus(nullptr);
    CHECK_FALSE(store.canUndo());

    store.rename("file:1:main.py", "file:1:robot.py");
    CHECK(store.scope("file:1:robot.py") == editor);
    CHECK_FALSE(store.find("file:1:main.py"));
    // Out of the store and back, with its steps.
    CHECK(store.take("file:1:robot.py") == editor);
    CHECK_FALSE(store.find("file:1:robot.py"));
    CHECK_FALSE(store.take("file:1:robot.py"));
    store.put("file:1:robot.py", editor);
    CHECK(store.find("file:1:robot.py") == editor);
    CHECK(editor->canRedo());
    store.forget("file:1:");
    CHECK_FALSE(store.find("file:1:robot.py"));
    CHECK_FALSE(editor->canRedo());
    CHECK(store.find("hub:A") == files);
}
