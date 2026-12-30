#pragma once

#include "base/Result.h"
#include "device/HubClient.h"
#include "undo/Store.h"

#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace b2op::ui
{

/// A change to the files on a hub that can be undone. The panel makes one, lets it work for the
/// first time, and puts it into the hub's undo scope if that went well.
class HubFileStep : public undo::Step, public std::enable_shared_from_this<HubFileStep>
{
  public:
    /// Runs work() on the hub, whenever that is possible.
    using Perform = std::function<void(std::shared_ptr<HubFileStep> step, undo::Direction direction, Finish finish)>;

    explicit HubFileStep(Perform perform) : m_perform(std::move(perform)) {}
    void apply(undo::Direction direction, Finish finish) override
    {
        m_perform(shared_from_this(), direction, std::move(finish));
    }

    /// The change itself, on a thread of the session; never twice at the same time.
    virtual base::Result<> work(device::HubClient& client, undo::Direction direction, const std::stop_token& stop,
                                const device::HubClient::Progress& progress) = 0;
    /// What has to be there for it.
    virtual std::string needs(undo::Direction direction) const = 0;
    /// What is not there any more after it, or empty.
    virtual std::string removes(undo::Direction direction) const = 0;

  private:
    Perform m_perform;
};

/// A file or folder has another name or place. Works without a trash.
class HubMoveStep final : public HubFileStep
{
  public:
    HubMoveStep(Perform perform, std::string from, std::string to)
        : HubFileStep(std::move(perform)), m_from(std::move(from)), m_to(std::move(to))
    {
    }
    base::Result<> work(device::HubClient& client, undo::Direction direction, const std::stop_token& stop,
                        const device::HubClient::Progress& progress) override;
    std::string needs(undo::Direction direction) const override
    {
        return direction == undo::Direction::Forward ? m_from : m_to;
    }
    std::string removes(undo::Direction direction) const override { return needs(direction); }

  private:
    const std::string m_from;
    const std::string m_to;
};

/// A file or folder was made, or deleted. What is not there is in the hub's trash meanwhile.
class HubEntryStep final : public HubFileStep
{
  public:
    using Make = std::function<base::Result<>(device::HubClient& client, const std::stop_token& stop,
                                              const device::HubClient::Progress& progress)>;

    /// `make` creates it. With `replaces`, a file that has the name goes to the trash first;
    /// firmware without a trash overwrites it.
    static std::shared_ptr<HubEntryStep> created(Perform perform, std::string path, Make make, bool replaces);
    static std::shared_ptr<HubEntryStep> deleted(Perform perform, std::string path);
    /// Brought back from the trash, to `path`.
    static std::shared_ptr<HubEntryStep> restored(Perform perform, std::string path, std::string item);

    base::Result<> work(device::HubClient& client, undo::Direction direction, const std::stop_token& stop,
                        const device::HubClient::Progress& progress) override;
    std::string needs(undo::Direction) const override { return m_path; }
    std::string removes(undo::Direction direction) const override { return appears(direction) ? "" : m_path; }

    /// For the constructor.
    enum class Kind
    {
        Created,
        Deleted,
    };
    HubEntryStep(Perform perform, Kind kind, std::string path)
        : HubFileStep(std::move(perform)), m_kind(kind), m_path(std::move(path))
    {
    }

  private:
    bool appears(undo::Direction direction) const
    {
        return (direction == undo::Direction::Forward) == (m_kind == Kind::Created);
    }
    base::Result<> putThere(device::HubClient& client, const std::stop_token& stop,
                            const device::HubClient::Progress& progress);
    base::Result<> takeAway(device::HubClient& client, const std::stop_token& stop,
                            const device::HubClient::Progress& progress);
    base::Result<> makeFirst(device::HubClient& client, const std::stop_token& stop,
                             const device::HubClient::Progress& progress);

    const Kind m_kind;
    const std::string m_path;
    /// Until it is made.
    Make m_make;
    bool m_replaces = false;
    /// It in the trash.
    std::string m_item;
    /// What had the name before, in the trash; empty while it is back, or if there was nothing.
    std::string m_former;
    bool m_hadFormer = false;
};

/// Whether something has this path already, and if it is a folder. The card does not tell upper
/// and lower case apart.
base::Result<std::optional<device::DirEntry>> findOnHub(device::HubClient& client, const std::string& path);

} // namespace b2op::ui
