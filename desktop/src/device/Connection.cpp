#include "Connection.h"

#include <algorithm>
#include <utility>

namespace b2op::device
{

void Connection::listen(std::function<void(HubNews)> listener)
{
    m_listener = std::move(listener);
    if (m_listener)
        deliver();
}

void Connection::announce(std::unique_lock<std::mutex> lock)
{
    const bool first = !std::exchange(m_announced, true);
    lock.unlock();
    if (!first)
        return;
    m_queue.post([weak = weak_from_this()] {
        if (const std::shared_ptr<Connection> self = weak.lock())
            self->deliver();
    });
}

void Connection::deliver()
{
    if (!m_listener)
        return; // kept for listen()
    HubNews news;
    {
        const std::lock_guard lock(m_mutex);
        news = std::exchange(m_news, {});
        m_text = 0;
        m_announced = false;
    }
    const std::function<void(HubNews)> listener = m_listener; // it may replace itself
    listener(std::move(news));
}

void Connection::add(HubEvent event)
{
    std::unique_lock lock(m_mutex);
    m_news.events.push_back(std::move(event));
    announce(std::move(lock));
}

void Connection::addText(HubOutput::Kind kind, std::string_view text)
{
    std::unique_lock lock(m_mutex);
    auto* last = m_news.events.empty() ? nullptr : std::get_if<HubOutput>(&m_news.events.back());
    if (last && last->kind == kind && last->text.size() < kMaxText / 8)
        last->text += text;
    else
        m_news.events.push_back(HubOutput{kind, std::string(text)});
    m_text += text.size();
    while (m_text > kMaxText)
    {
        // The oldest text goes, the other events stay.
        const auto oldest = std::ranges::find_if(
            m_news.events, [](const HubEvent& event) { return std::holds_alternative<HubOutput>(event); });
        m_text -= std::get<HubOutput>(*oldest).text.size();
        m_news.events.erase(oldest);
        m_news.skipped = true;
    }
    announce(std::move(lock));
}

void Connection::onOutput(OutputStream stream, std::string_view text)
{
    addText(stream == OutputStream::Output ? HubOutput::Kind::Output : HubOutput::Kind::Error, text);
}

void Connection::onEcho(const Frame& frame)
{
    addText(HubOutput::Kind::Echo, formatEcho(frame) + "\n");
}

void Connection::onLive(const LiveFrame& frame)
{
    ++m_liveMessages;
    std::unique_lock lock(m_mutex);
    m_news.live.merge(frame);
    announce(std::move(lock));
}

void Connection::onLost()
{
    std::unique_lock lock(m_mutex);
    m_news.lost = true;
    announce(std::move(lock));
}

} // namespace b2op::device
