#pragma once

#include "DeviceUi.h"
#include "hwtest/HardwareTests.h"

#include <chrono>
#include <initializer_list>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>

namespace b2op::ui
{

/// Runs the hardware tests on a hub and shows what comes out. Some of them break the
/// connection; then this goes on as soon as the hub is back.
class HardwareTestDialog
{
  public:
    explicit HardwareTestDialog(DeviceUi& ui) : m_ui(ui) {}
    ~HardwareTestDialog();
    HardwareTestDialog(const HardwareTestDialog&) = delete;
    HardwareTestDialog& operator=(const HardwareTestDialog&) = delete;

    void open(const std::string& key);
    /// Once per frame, also while the dialog is closed: the tests clean up before they end.
    void update();

  private:
    using Clock = std::chrono::steady_clock;

    enum class Phase
    {
        /// Results of the last run, or nothing yet.
        Idle,
        Testing,
        /// Until the old connection has gone.
        Closing,
        /// Until the hub is connected again.
        Connecting,
    };

    void start();
    /// Runs these tests of the last run once more; the other results stay.
    void startAgain(std::set<std::size_t> indices);
    /// Those in one of the states.
    void startAgain(std::initializer_list<hwtest::State> states);
    void stop();
    bool canStart() const;
    /// Hands the tests to the hub's session.
    void go(device::Session& session);
    void went(const base::Result<hwtest::HardwareTests::Next>& next);

    bool draw();
    void drawOptions();
    void drawResults();
    /// `reserved` stays free at the right edge.
    void drawEntry(const hwtest::Entry& entry, float reserved);
    void drawQuestion();
    bool drawButtons();
    void drawAgainMenu();

    DeviceUi& m_ui;
    std::string m_key;
    std::string m_name;
    bool m_open = false;
    hwtest::Options m_options;
    std::shared_ptr<hwtest::HardwareTests> m_tests;

    Phase m_phase = Phase::Idle;
    std::stop_source m_stop;
    /// Of the session that the tests had last.
    int m_session = 0;
    Clock::time_point m_deadline{};
    Clock::time_point m_tryAt{};

    /// Entry that was scrolled into view.
    int m_shown = -1;
    Clock::time_point m_copied{};
    /// Answers from other threads check it: they may come too late.
    std::shared_ptr<HardwareTestDialog*> m_self = std::make_shared<HardwareTestDialog*>(this);
};

} // namespace b2op::ui
