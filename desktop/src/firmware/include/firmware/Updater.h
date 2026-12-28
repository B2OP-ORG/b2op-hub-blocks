#pragma once

#include "base/MainQueue.h"
#include "base/Result.h"
#include "firmware/Catalog.h"
#include "firmware/Esptool.h"
#include "firmware/Store.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace b2op::device
{
class DeviceManager;
} // namespace b2op::device

// One firmware update, from the start to the hub running the new firmware:
//
//   1. a connected hub on the port lets go of it (its program stops, it is disconnected);
//   2. the firmware is downloaded (or taken from the cache or a folder) and checked;
//   3. esptool asks the chip what it is: it must be the manifest's chip;
//   4. esptool writes the parts (all of the flash erased first only when asked);
//   5. the board restarts; the port comes back, the hub is connected and its version compared.
//
// Belongs to the main thread; downloads and esptool run on a thread of their own. A failure can
// be repeated: writing never touches the chip's own bootloader in ROM.
namespace b2op::firmware
{

class Updater
{
  public:
    using Clock = std::chrono::steady_clock;
    struct Needs
    {
        device::DeviceManager& devices;
        base::MainQueue& queue;
        Store& store;
        /// Prepares, on the main thread, a search for esptool that runs on the worker.
        std::function<std::function<base::Result<Esptool>(std::stop_token)>()> findEsptool;
    };
    /// How long a board may take to come back after writing.
    static constexpr std::chrono::seconds kReturnTime{30};

    explicit Updater(Needs needs);
    ~Updater();
    Updater(const Updater&) = delete;
    Updater& operator=(const Updater&) = delete;

    struct Job
    {
        Entry entry;
        std::string version;
        std::string port;
        int baud = 460800;
        bool eraseAll = false;
        /// Files from this folder instead of the server.
        std::optional<std::filesystem::path> folder;
        /// The hub connected on the port: freed first, connected again at the end.
        std::string hubKey;
        /// How long the board may take to come back after writing.
        std::chrono::milliseconds returnTime = kReturnTime;
    };

    enum class Phase
    {
        Idle,
        Freeing,
        Downloading,
        Checking,
        Writing,
        Restarting,
        Reconnecting,
        Done,
        Failed,
        Cancelled,
    };
    void start(Job job);
    /// Ends what runs (esptool too). Writing is cut off: the board then needs another try.
    void cancel();
    /// Moves the steps that wait for hubs or ports along. Call it often.
    void tick(Clock::time_point now = Clock::now());

    Phase phase() const { return m_phase; }
    bool running() const { return m_phase != Phase::Idle && m_phase != Phase::Done && m_phase != Phase::Failed && m_phase != Phase::Cancelled; }
    /// 0 to 1 of the current phase (downloading, writing); nothing when unknown.
    std::optional<double> fraction() const;
    /// Every line: what was done, esptool's output.
    std::vector<std::string> log() const;
    const std::optional<base::Error>& error() const { return m_error; }
    /// The firmware was checked against the server's checksums.
    bool verified() const { return m_verified; }
    /// What the hub reports after the update; empty when it did not come back.
    const std::string& newVersion() const { return m_newVersion; }
    const Job& job() const { return m_job; }


  private:
    void note(std::string line);
    void failWith(base::Error error);
    void startWork();
    void reconnect();

    Needs m_needs;
    Job m_job;
    Phase m_phase = Phase::Idle;
    std::optional<base::Error> m_error;
    bool m_verified = false;
    std::string m_newVersion;
    std::optional<Clock::time_point> m_deadline;
    bool m_connecting = false;

    // Shared with the worker.
    struct Shared
    {
        mutable std::mutex mutex;
        std::vector<std::string> log;
        std::optional<double> fraction;
        Phase phase = Phase::Idle;
    };
    std::shared_ptr<Shared> m_shared = std::make_shared<Shared>();
    std::jthread m_worker;
    std::shared_ptr<Updater*> m_self = std::make_shared<Updater*>(this);
};

} // namespace b2op::firmware
