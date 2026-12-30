#include "blocks/Checks.h"

#include <algorithm>

namespace b2op::blocks
{

bool checksMatch(const Check& a, const Check& b)
{
    if (!a || !b)
        return true;
    for (const std::string& type : *a)
        if (std::ranges::find(*b, type) != b->end())
            return true;
    return false;
}

bool typesMatch(const Connection& a, const Connection& b)
{
    return checksMatch(a.check(), b.check());
}

namespace
{

bool opposite(ConnectionType a, ConnectionType b)
{
    switch (a)
    {
    case ConnectionType::Output:
        return b == ConnectionType::Value;
    case ConnectionType::Value:
        return b == ConnectionType::Output;
    case ConnectionType::Previous:
        return b == ConnectionType::Next || b == ConnectionType::Statement;
    case ConnectionType::Next:
    case ConnectionType::Statement:
        return b == ConnectionType::Previous;
    }
    return false;
}

} // namespace

bool canConnect(const Connection& a, const Connection& b)
{
    if (&a.owner() == &b.owner() || !opposite(a.type(), b.type()))
        return false;
    const Connection& parent = a.isParentSide() ? a : b;
    const Connection& child = a.isParentSide() ? b : a;
    // Blockly's REASON_SHADOW_PARENT: a shadow can't hold a real block.
    if (parent.owner().isShadow() && !child.owner().isShadow())
        return false;
    return typesMatch(a, b);
}

} // namespace b2op::blocks
