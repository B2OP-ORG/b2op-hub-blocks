#include "i18n/RichText.h"

#include <array>
#include <utility>

namespace b2op::i18n
{

std::vector<TextSpan> parseRichText(std::string_view text)
{
    std::vector<TextSpan> spans;
    TextSpan current;
    const auto finishSpan = [&] {
        if (!current.text.empty())
            spans.push_back(current);
        current.text.clear();
    };
    /// Handles a tag without its angle brackets; false for an unknown one.
    const auto applyTag = [&](std::string_view tag) {
        if (tag == "br" || tag == "br/" || tag == "br /")
        {
            current.text += '\n';
            return true;
        }
        const bool on = !tag.starts_with('/');
        if (!on)
            tag.remove_prefix(1);
        bool* look = nullptr;
        if (tag == "b" || tag == "strong")
            look = &current.bold;
        else if (tag == "i" || tag == "em")
            look = &current.italic;
        else if (tag == "code" || tag == "kbd")
            look = &current.code;
        if (!look)
            return false;
        finishSpan();
        *look = on;
        return true;
    };
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 5> entities{{
        {"&lt;", "<"},
        {"&gt;", ">"},
        {"&amp;", "&"},
        {"&quot;", "\""},
        {"&nbsp;", " "},
    }};

    while (!text.empty())
    {
        if (text.front() == '<')
        {
            const std::size_t end = text.find('>');
            if (end != std::string_view::npos && applyTag(text.substr(1, end - 1)))
            {
                text.remove_prefix(end + 1);
                continue;
            }
        }
        else if (text.front() == '&')
        {
            bool replaced = false;
            for (const auto& [entity, character] : entities)
            {
                if (!text.starts_with(entity))
                    continue;
                current.text += character;
                text.remove_prefix(entity.size());
                replaced = true;
                break;
            }
            if (replaced)
                continue;
        }
        current.text += text.front();
        text.remove_prefix(1);
    }
    finishSpan();
    return spans;
}

} // namespace b2op::i18n
