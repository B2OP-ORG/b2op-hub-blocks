#pragma once

#include "base/MainQueue.h"
#include "setup/Setup.h"
#include "ui/EditorHost.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>

namespace b2op::ui
{

/// "Check setup": what the program needs on this computer, whether it is there, and what to do
/// about it if not. Looks when it opens and when asked to.
class SetupPage final : public Document
{
  public:
    static constexpr const char* kId = "setup";

    struct Needs
    {
        base::MainQueue& queue;
        /// With the settings as they are now.
        std::function<setup::Needs()> setup;
        std::function<void()> openSettings;
    };
    explicit SetupPage(Needs needs);
    ~SetupPage() override;

    std::string id() const override { return kId; }
    std::string title() const override;
    const char* icon() const override;
    bool isModified() const override { return false; }
    void draw() override;

    void check();
    bool isChecking() const { return m_findings.size() < setup::allItems().size(); }
    const std::map<setup::Item, setup::Finding>& findings() const { return m_findings; }

  private:
    void drawItem(setup::Item item);

    Needs m_needs;
    std::map<setup::Item, setup::Finding> m_findings;
    /// Results of an older run are ignored.
    int m_run = 0;
    std::shared_ptr<SetupPage*> m_self = std::make_shared<SetupPage*>(this);
    /// One for each item: a slow one does not hold up the others.
    std::map<setup::Item, std::jthread> m_threads;
};

} // namespace b2op::ui
