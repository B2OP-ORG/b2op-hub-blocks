#include "blocks/Model.h"

#include "Behaviours.h"
#include "blocks/Events.h"
#include "blocks/JsValue.h"
#include "blocks/Serialize.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace b2op::blocks
{

namespace
{

std::string lower(std::string_view text)
{
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

bool sameName(std::string_view a, std::string_view b)
{
    return lower(a) == lower(b);
}

// ── Connection ───────────────────────────────────────────────────────────────────────────────

Connection* Connection::targetConnection() const
{
    if (!m_target)
        return nullptr;
    if (isParentSide())
        return m_target->output() ? m_target->output() : m_target->previous();
    return m_owner->parentConnection();
}

// ── Field ────────────────────────────────────────────────────────────────────────────────────

std::unique_ptr<Field> Field::label(std::string name, std::string text)
{
    auto field = std::make_unique<Field>(std::move(name), FieldKind::Label, nullptr);
    field->m_value = std::move(text);
    return field;
}

std::unique_ptr<Field> Field::image(std::string value, float width, float height, std::string name)
{
    auto field = std::make_unique<Field>(std::move(name), FieldKind::Image, nullptr);
    field->m_value = std::move(value);
    field->m_width = width;
    field->m_height = height;
    return field;
}

std::unique_ptr<Field> Field::text(std::string name, std::string value)
{
    auto field = std::make_unique<Field>(std::move(name), FieldKind::Text, nullptr);
    field->m_value = std::move(value);
    return field;
}

// ── Input ────────────────────────────────────────────────────────────────────────────────────

Input& Input::setCheck(Check check)
{
    if (m_connection)
        m_connection->setCheck(std::move(check));
    touch();
    return *this;
}

void Input::touch()
{
    if (m_owner)
        m_owner->touch();
}

Input& Input::appendLabel(std::string text)
{
    if (text.empty())
        return *this;
    m_fields.push_back(Field::label(std::string(), std::move(text)));
    touch();
    return *this;
}

Field& Input::appendField(std::unique_ptr<Field> field)
{
    m_fields.push_back(std::move(field));
    touch();
    return *m_fields.back();
}

Field& Input::insertField(std::size_t index, std::unique_ptr<Field> field)
{
    index = std::min(index, m_fields.size());
    m_fields.insert(m_fields.begin() + static_cast<std::ptrdiff_t>(index), std::move(field));
    touch();
    return *m_fields[index];
}

void Input::removeField(std::string_view name)
{
    std::erase_if(m_fields, [&](const auto& f) { return f->name() == name; });
    touch();
}

// ── Block ────────────────────────────────────────────────────────────────────────────────────

Block::Block(Workspace& workspace, const BlockType* type, std::string typeName, std::string id)
    : m_workspace(&workspace), m_type(type), m_typeName(std::move(typeName)), m_id(std::move(id))
{
    if (m_type)
        buildFromType();
}

Block::~Block() = default;

void Block::buildFromType()
{
    const BlockType& type = *m_type;
    for (const RowSpec& row : type.rows)
    {
        Input& input = appendInput(row.type, row.name);
        input.setAlign(row.align);
        if (const auto it = type.inputs.find(row.name); it != type.inputs.end())
            input.setCheck(it->second.second);
        for (const RowItem& item : row.items)
        {
            switch (item.kind)
            {
            case RowItem::Kind::Label:
                input.appendLabel(item.text);
                break;
            case RowItem::Kind::Image:
            {
                auto field = std::make_unique<Field>(std::string(), FieldKind::Image, nullptr);
                field->m_value = item.text;
                field->m_width = item.width;
                field->m_height = item.height;
                input.appendField(std::move(field));
                break;
            }
            case RowItem::Kind::Field:
            {
                const FieldSpec& spec = type.fields.at(item.text);
                auto field = std::make_unique<Field>(item.text, spec.kind, &spec);
                if (spec.kind == FieldKind::Image)
                {
                    field->m_width = spec.width;
                    field->m_height = spec.height;
                }
                if (const auto value = type.values.find(item.text); value != type.values.end() && spec.kind != FieldKind::Variable)
                {
                    if (spec.kind == FieldKind::Number)
                    {
                        field->m_number = value->second.is_number() ? value->second.get<double>() : 0.0;
                        field->m_value = jsNumberToString(field->m_number);
                    }
                    else
                        field->m_value = jsString(value->second);
                }
                input.appendField(std::move(field));
                break;
            }
            }
        }
    }
    if (type.output)
        setOutput(true, type.output->check);
    if (type.previous)
        setPrevious(true, type.previous->check);
    if (type.next)
        setNext(true, type.next->check);
}

Input* Block::input(std::string_view name) const
{
    for (const auto& input : m_inputs)
        if (input->name() == name)
            return input.get();
    return nullptr;
}

Field* Block::field(std::string_view name) const
{
    if (name.empty())
        return nullptr;
    for (const auto& input : m_inputs)
        for (const auto& field : input->fields())
            if (field->name() == name)
                return field.get();
    return nullptr;
}

Input& Block::appendInput(InputType type, std::string name)
{
    auto input = std::make_unique<Input>(type, std::move(name));
    if (type == InputType::Value)
        input->m_connection = std::make_unique<Connection>(ConnectionType::Value, *this, std::nullopt);
    else if (type == InputType::Statement)
        input->m_connection = std::make_unique<Connection>(ConnectionType::Statement, *this, std::nullopt);
    input->m_owner = this;
    m_inputs.push_back(std::move(input));
    touch();
    return *m_inputs.back();
}

bool Block::removeInput(std::string_view name, bool quiet)
{
    const auto it = std::ranges::find_if(m_inputs, [&](const auto& i) { return i->name() == name; });
    // Blockly throws for a missing input unless `quiet`; here it is just nothing to remove.
    (void)quiet;
    if (it == m_inputs.end())
        return false;
    if (Connection* connection = (*it)->connection(); connection && connection->target())
    {
        Block* child = connection->target();
        if (child->isShadow())
            m_workspace->deleteBlock(*child);
        else
            m_workspace->disconnect(*child);
        // disconnect() may have put a shadow back.
        if (connection->target())
            m_workspace->deleteBlock(*connection->target());
    }
    m_inputs.erase(it);
    touch();
    return true;
}

void Block::moveInputBefore(std::string_view name, std::optional<std::string_view> before)
{
    const auto from = std::ranges::find_if(m_inputs, [&](const auto& i) { return i->name() == name; });
    if (from == m_inputs.end() || (before && *before == name))
        return;
    std::unique_ptr<Input> moving = std::move(*from);
    m_inputs.erase(from);
    if (!before)
    {
        m_inputs.push_back(std::move(moving));
        touch();
        return;
    }
    const auto to = std::ranges::find_if(m_inputs, [&](const auto& i) { return i->name() == *before; });
    m_inputs.insert(to, std::move(moving));
    touch();
}

namespace
{

void setConnection(std::unique_ptr<Connection>& slot, ConnectionType type, Block& owner, bool on, Check check, Workspace& workspace)
{
    if (on)
    {
        if (!slot)
            slot = std::make_unique<Connection>(type, owner, std::move(check));
        else
            slot->setCheck(std::move(check));
        return;
    }
    if (!slot)
        return;
    if (Block* other = slot->target())
    {
        if (slot->isParentSide())
            workspace.disconnect(*other);
        else
            workspace.disconnect(owner);
    }
    slot.reset();
}

} // namespace

void Block::touch()
{
    m_workspace->changed(this);
}

void Block::setCollapsed(bool collapsed)
{
    m_collapsed = collapsed;
    touch();
}

void Block::setInputsInline(bool inline_)
{
    m_inputsInline = inline_;
    touch();
}

void Block::setComment(std::optional<BlockComment> comment)
{
    m_comment = std::move(comment);
    touch();
}

void Block::setOutput(bool on, Check check)
{
    touch();
    setConnection(m_output, ConnectionType::Output, *this, on, std::move(check), *m_workspace);
}

void Block::setPrevious(bool on, Check check)
{
    touch();
    setConnection(m_previous, ConnectionType::Previous, *this, on, std::move(check), *m_workspace);
}

void Block::setNext(bool on, Check check)
{
    touch();
    setConnection(m_next, ConnectionType::Next, *this, on, std::move(check), *m_workspace);
}

Block* Block::parent() const
{
    if (m_output && m_output->target())
        return m_output->target();
    if (m_previous && m_previous->target())
        return m_previous->target();
    return nullptr;
}

Connection* Block::parentConnection() const
{
    Block* up = parent();
    if (!up)
        return nullptr;
    if (up->m_next && up->m_next->target() == this)
        return up->m_next.get();
    for (const auto& input : up->m_inputs)
        if (input->connection() && input->connection()->target() == this)
            return input->connection();
    return nullptr;
}

Block* Block::root()
{
    Block* block = this;
    while (Block* up = block->parent())
        block = up;
    return block;
}

std::vector<Block*> Block::children() const
{
    std::vector<Block*> out;
    for (const auto& input : m_inputs)
        if (input->connection() && input->connection()->target())
            out.push_back(input->connection()->target());
    if (m_next && m_next->target())
        out.push_back(m_next->target());
    return out;
}

void Block::forEachDescendant(const std::function<void(Block&)>& visit)
{
    visit(*this);
    for (Block* child : children())
        child->forEachDescendant(visit);
}

void Block::setDisabledReason(bool disabled, const std::string& reason)
{
    const auto it = std::ranges::find(m_disabledReasons, reason);
    if (disabled && it == m_disabledReasons.end())
        m_disabledReasons.push_back(reason);
    else if (!disabled && it != m_disabledReasons.end())
        m_disabledReasons.erase(it);
}

bool Block::inputsInline() const
{
    if (m_inputsInline)
        return *m_inputsInline;
    if (m_type && m_type->inputsInline)
        return *m_type->inputsInline;
    // Blockly's Block.getInputsInline() for blocks that don't say.
    for (std::size_t i = 1; i < m_inputs.size(); ++i)
        if (m_inputs[i - 1]->type() == InputType::Dummy && m_inputs[i]->type() == InputType::Dummy)
            return false;
    for (std::size_t i = 1; i < m_inputs.size(); ++i)
        if (m_inputs[i - 1]->type() == InputType::Value && m_inputs[i]->type() == InputType::Dummy)
            return true;
    for (const auto& input : m_inputs)
        if (input->type() == InputType::EndRow)
            return true;
    return false;
}

const std::string& Block::styleName() const
{
    static const std::string none;
    return m_type ? m_type->style : none;
}

bool Block::hasKeptParts() const
{
    return !m_kept.fields.empty() || !m_kept.inputs.empty() || !m_kept.blocks.empty() || !m_kept.next.is_null();
}

std::string Block::fieldValue(std::string_view name) const
{
    const Field* f = field(name);
    return f ? f->value() : std::string();
}

namespace
{

/// Blockly's doClassValidation_() of each kind of field: the value it takes, or nothing.
std::optional<Json> classValidation(const Block& block, const Field& field, const Json& value)
{
    switch (field.kind())
    {
    case FieldKind::Label:
    case FieldKind::LabelSerializable:
        if (value.is_null())
            return std::nullopt;
        return jsString(value);
    case FieldKind::Text:
        return jsString(value);
    case FieldKind::Number:
    {
        if (value.is_null())
            return std::nullopt;
        std::string text = jsString(value);
        std::string cleaned;
        for (char c : text)
        {
            if (c == 'O' || c == 'o')
                cleaned += '0';
            else if (c != ',')
                cleaned += c;
        }
        if (const auto at = lower(cleaned).find("infinity"); at != std::string::npos)
            cleaned.replace(at, 8, "Infinity");
        std::optional<double> number = jsStringToNumber(cleaned);
        if (!number)
            return std::nullopt;
        const FieldSpec& spec = *field.spec();
        double n = std::min(std::max(*number, spec.min.value_or(-INFINITY)), spec.max.value_or(INFINITY));
        if (spec.precision && *spec.precision != 0 && std::isfinite(n))
        {
            n = std::round(n / *spec.precision) * *spec.precision;
            // Blockly then cuts the digits the precision has.
            const std::string p = jsNumberToString(*spec.precision);
            const auto dot = p.find('.');
            if (dot != std::string::npos)
            {
                const int places = static_cast<int>(p.size() - dot - 1);
                const double scale = std::pow(10.0, places);
                n = std::round(n * scale) / scale;
            }
        }
        return n;
    }
    case FieldKind::Dropdown:
    {
        if (!value.is_string())
            return std::nullopt;
        const BlockType* type = block.definition();
        if (!type)
            return value;
        const auto options = type->options.find(field.name());
        if (options == type->options.end())
            return std::nullopt;
        const std::string text = value.get<std::string>();
        for (const auto& [label, v] : options->second)
            if (v == text)
                return value;
        return std::nullopt;
    }
    case FieldKind::Checkbox:
        if (value == true || value == "TRUE")
            return "TRUE";
        if (value == false || value == "FALSE")
            return "FALSE";
        return std::nullopt;
    case FieldKind::Variable:
    {
        if (!value.is_string())
            return std::nullopt;
        const Variable* variable = block.workspace().variables().byId(value.get<std::string>());
        if (!variable)
            return std::nullopt;
        const auto& types = field.spec()->variableTypes;
        if (types && std::ranges::find(*types, variable->type) == types->end())
            return std::nullopt;
        return value;
    }
    case FieldKind::Pin:
    {
        if (!value.is_string())
            return std::nullopt;
        const std::string text = value.get<std::string>();
        if (text.empty() || !std::ranges::all_of(text, [](unsigned char c) { return std::isdigit(c); }))
            return std::nullopt;
        return value;
    }
    case FieldKind::RemoteName:
    case FieldKind::SceneRef:
    case FieldKind::HubName:
        if (!value.is_string())
            return std::nullopt;
        return value;
    case FieldKind::Image:
        return std::nullopt;
    }
    return std::nullopt;
}

} // namespace

bool Block::setFieldValue(std::string_view name, const Json& value)
{
    Field* f = field(name);
    if (!f)
        return false;
    std::optional<Json> valid = classValidation(*this, *f, value);
    if (!valid)
        return false;
    // The block type's own validator: it may change the value or the block.
    std::optional<Json> local = behaviour::validate(*this, *f, *valid);
    if (!local)
        return false;
    f = field(name); // the validator may have rebuilt inputs
    if (!f)
        return false;
    if (f->kind() == FieldKind::Number)
    {
        f->m_number = local->is_number() ? local->get<double>() : 0.0;
        f->m_value = jsNumberToString(f->m_number);
    }
    else
        f->m_value = jsString(*local);
    touch();
    return true;
}

void Block::setFieldText(std::string_view name, std::string text)
{
    if (Field* f = field(name))
    {
        if (f->kind() == FieldKind::Number)
            f->m_number = jsStringToNumber(text).value_or(0);
        f->m_value = std::move(text);
        touch();
    }
}

std::string Block::fieldText(const Field& field) const
{
    switch (field.kind())
    {
    case FieldKind::Dropdown:
        if (m_type)
            if (const auto options = m_type->options.find(field.name()); options != m_type->options.end())
                for (const auto& [label, value] : options->second)
                    if (value == field.value())
                        return label;
        return field.value();
    case FieldKind::Variable:
        if (const Variable* variable = m_workspace->variables().byId(field.value()))
            return variable->name;
        return field.value();
    case FieldKind::Checkbox:
        return field.value() == "TRUE" ? "✓" : "";
    default:
        return behaviour::fieldText(*this, field);
    }
}

// ── Variables ────────────────────────────────────────────────────────────────────────────────

const Variable* VariableMap::byId(std::string_view id) const
{
    for (const auto& [type, list] : m_types)
        for (const Variable& v : list)
            if (v.id == id)
                return &v;
    return nullptr;
}

Variable* VariableMap::find(std::string_view id)
{
    for (auto& [type, list] : m_types)
        for (Variable& v : list)
            if (v.id == id)
                return &v;
    return nullptr;
}

void VariableMap::remove(std::string_view id)
{
    for (auto& [type, list] : m_types)
        std::erase_if(list, [&](const Variable& v) { return v.id == id; });
    std::erase_if(m_types, [](const auto& t) { return t.second.empty(); });
}

const Variable* VariableMap::byName(std::string_view name, std::string_view type) const
{
    for (const auto& [t, list] : m_types)
        if (t == type)
            for (const Variable& v : list)
                if (sameName(v.name, name))
                    return &v;
    return nullptr;
}

std::vector<const Variable*> VariableMap::all() const
{
    std::vector<const Variable*> out;
    for (const auto& [type, list] : m_types)
        for (const Variable& v : list)
            out.push_back(&v);
    return out;
}

std::optional<std::pair<std::size_t, std::size_t>> VariableMap::placeOf(std::string_view id) const
{
    for (std::size_t t = 0; t < m_types.size(); ++t)
        for (std::size_t i = 0; i < m_types[t].second.size(); ++i)
            if (m_types[t].second[i].id == id)
                return std::pair{t, i};
    return std::nullopt;
}

const Variable& VariableMap::add(Variable variable, std::pair<std::size_t, std::size_t> place)
{
    auto it = std::ranges::find_if(m_types, [&](const auto& t) { return t.first == variable.type; });
    if (it == m_types.end())
        it = m_types.emplace(m_types.begin() + static_cast<std::ptrdiff_t>(std::min(place.first, m_types.size())), variable.type,
                             std::vector<Variable>());
    if (it->second.capacity() == 0)
        it->second.reserve(256);
    const std::size_t index = std::min(place.second, it->second.size());
    return *it->second.insert(it->second.begin() + static_cast<std::ptrdiff_t>(index), std::move(variable));
}

const Variable& VariableMap::add(Variable variable)
{
    auto it = std::ranges::find_if(m_types, [&](const auto& t) { return t.first == variable.type; });
    if (it == m_types.end())
    {
        m_types.emplace_back(variable.type, std::vector<Variable>());
        it = std::prev(m_types.end());
    }
    // Addresses must stay valid: reserve generously, variables are few.
    if (it->second.capacity() == 0)
        it->second.reserve(256);
    it->second.push_back(std::move(variable));
    return it->second.back();
}

// ── Workspace ────────────────────────────────────────────────────────────────────────────────

Workspace::Workspace(std::shared_ptr<const Library> library) : m_library(std::move(library))
{
    std::random_device device;
    m_random = (static_cast<std::uint64_t>(device()) << 32) ^ device() ^ 0x9e3779b97f4a7c15ull;
}

Workspace::~Workspace()
{
    // Blocks point at each other: drop the links first.
    m_topBlocks.clear();
    m_byId.clear();
    m_blocks.clear();
}

std::string Workspace::newId()
{
    // Blockly's idGenerator.genUid(): 20 characters from this set.
    static constexpr std::string_view soup = "!#$%()*+,-./:;=?@[]^_`{|}~ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    for (;;)
    {
        std::string id;
        for (int i = 0; i < 20; ++i)
        {
            m_random ^= m_random << 13;
            m_random ^= m_random >> 7;
            m_random ^= m_random << 17;
            id += soup[m_random % soup.size()];
        }
        if (!m_byId.contains(id))
            return id;
    }
}

Block& Workspace::newBlock(std::string_view type, std::string_view id)
{
    std::string blockId = id.empty() || m_byId.contains(std::string(id)) ? newId() : std::string(id);
    auto block = std::make_unique<Block>(*this, m_library->type(type), std::string(type), blockId);
    Block& ref = *block;
    m_byId[blockId] = &ref;
    m_blocks.push_back(std::move(block));
    addTop(ref);
    behaviour::init(ref);
    return ref;
}

void Workspace::deleteBlock(Block& block)
{
    // Children first, then the block itself.
    for (Block* child : block.children())
        deleteBlock(*child);
    if (Block* parent = block.parent())
        parent->touch();
    if (m_removed)
        m_removed(block);
    if (Connection* up = block.parentConnection())
        up->m_target = nullptr;
    if (block.m_output)
        block.m_output->m_target = nullptr;
    if (block.m_previous)
        block.m_previous->m_target = nullptr;
    removeTop(block);
    m_byId.erase(block.id());
    std::erase_if(m_blocks, [&](const auto& b) { return b.get() == &block; });
}

Block* Workspace::blockById(std::string_view id) const
{
    const auto it = m_byId.find(std::string(id));
    return it != m_byId.end() ? it->second : nullptr;
}

void Workspace::clear()
{
    m_topBlocks.clear();
    m_byId.clear();
    m_blocks.clear();
    m_variables.clear();
    m_comments.clear();
    m_unknown = Json::object();
}

void Workspace::addTop(Block& block)
{
    if (std::ranges::find(m_topBlocks, &block) == m_topBlocks.end())
        m_topBlocks.push_back(&block);
}

void Workspace::removeTop(Block& block)
{
    std::erase(m_topBlocks, &block);
}

bool Workspace::connect(Connection& connection, Block& child)
{
    Connection* childConnection = connection.type() == ConnectionType::Value ? child.output() : child.previous();
    if (!connection.isParentSide() || !childConnection || child.parent())
        return false;
    Block* old = connection.target();
    if (old)
    {
        if (old->isShadow())
        {
            // The shadow's current state is remembered, then it goes.
            connection.m_shadowState = saveBlockState(*old, false);
            deleteBlock(*old);
            old = nullptr;
        }
        else
        {
            Event move{Event::Type::Move, old->id()};
            move.from = placeOf(*old);
            move.to.position = currentPosition(*old);
            connection.m_target = nullptr;
            if (old->m_output)
                old->m_output->m_target = nullptr;
            if (old->m_previous)
                old->m_previous->m_target = nullptr;
            addTop(*old);
            old->setPosition(move.to.position);
            if (recording())
                record(std::move(move));
        }
    }
    // Shadows come and go with their connections: their moves are not events.
    const bool recordMove = recording() && !child.isShadow();
    Event move{Event::Type::Move, child.id()};
    if (recordMove)
        move.from = placeOf(child);
    connection.m_target = &child;
    childConnection->m_target = &connection.owner();
    removeTop(child);
    connection.owner().touch();
    if (recordMove)
    {
        move.to = placeOf(child);
        record(std::move(move));
    }
    if (old)
    {
        // A statement goes below the end of the new stack; anything else stays apart.
        Block* last = &child;
        while (last->nextBlock())
            last = last->nextBlock();
        if (old->previous() && last->next() && !last->next()->target())
            connect(*last->next(), *old);
    }
    return true;
}

void Workspace::disconnect(Block& child)
{
    Connection* up = child.parentConnection();
    if (!up)
        return;
    Event move{Event::Type::Move, child.id()};
    move.from = placeOf(child);
    move.to.position = currentPosition(child);
    child.setPosition(move.to.position);
    if (recording() && !child.isShadow())
        record(std::move(move));
    up->owner().touch();
    up->m_target = nullptr;
    if (child.m_output)
        child.m_output->m_target = nullptr;
    if (child.m_previous)
        child.m_previous->m_target = nullptr;
    addTop(child);
    if (!up->m_shadowState.is_null())
        createShadow(*up);
}

void Workspace::setShadowState(Connection& connection, const Json& state)
{
    connection.m_shadowState = state;
    Block* target = connection.target();
    if (target && target->isShadow())
    {
        deleteBlock(*target);
        target = nullptr;
    }
    if (state.is_null())
        return;
    if (!target)
    {
        Block& shadow = createShadow(connection);
        connection.m_shadowState = saveBlockState(shadow, false);
    }
    else
    {
        // Covered by a real block: the state goes through a block once, as in Blockly.
        Block& shadow = loadBlockState(*this, state, nullptr, true);
        connection.m_shadowState = saveBlockState(shadow, false);
        deleteBlock(shadow);
    }
}

Block& Workspace::createShadow(Connection& connection)
{
    return loadBlockState(*this, connection.m_shadowState, &connection, true);
}

void Workspace::renameVariable(std::string_view id, std::string name)
{
    if (Variable* v = m_variables.find(id))
    {
        if (recording() && v->name != name)
            record({Event::Type::VariableRename, v->id, {}, v->name, name});
        v->name = std::move(name);
        // Blockly's VariableMap.renameVariable() tells every block.
        const std::string variableId = v->id;
        std::vector<Block*> blocks;
        for (Block* top : topBlocks())
            top->forEachDescendant([&](Block& b) { blocks.push_back(&b); });
        for (Block* b : blocks)
            behaviour::updateVarName(*b, variableId);
        changed(nullptr);
    }
}

void Workspace::record(Event event)
{
    if (recording())
        m_history->record(std::move(event));
}

bool Workspace::recording() const
{
    return m_history && m_quiet == 0 && m_history->inGroup();
}

Point Workspace::currentPosition(const Block& block) const
{
    return m_positionOf ? m_positionOf(block) : block.position();
}

const Variable& Workspace::getOrCreateVariable(std::string_view id, std::optional<std::string_view> name, std::string_view type)
{
    if (!id.empty())
        if (const Variable* v = m_variables.byId(id))
            return *v;
    if (name)
        if (const Variable* v = m_variables.byName(*name, type))
            return *v;
    Variable variable;
    variable.id = id.empty() ? newId() : std::string(id);
    variable.type = std::string(type);
    if (name && !name->empty())
        variable.name = std::string(*name);
    else
    {
        // Blockly's generateUniqueName(): i, j, k, … then i2, j2, …
        static constexpr std::string_view letters = "ijkmnopqrstuvwxyzabcdefgh";
        for (int suffix = 1; variable.name.empty(); ++suffix)
            for (char letter : letters)
            {
                std::string candidate(1, letter);
                if (suffix > 1)
                    candidate += std::to_string(suffix);
                bool used = false;
                for (const Variable* v : m_variables.all())
                    used = used || sameName(v->name, candidate);
                if (!used)
                {
                    variable.name = candidate;
                    break;
                }
            }
    }
    const Variable& added = m_variables.add(std::move(variable));
    if (recording())
        record({Event::Type::VariableCreate, added.id, {}, nullptr, Json{{"name", added.name}, {"type", added.type}}});
    return added;
}

bool Workspace::isProcedureNameUsed(std::string_view name, const Block* exclude) const
{
    for (const auto& block : m_blocks)
    {
        if (block.get() == exclude || block->isShadow())
            continue;
        if (block->type() != "procedures_defnoreturn" && block->type() != "procedures_defreturn")
            continue;
        if (sameName(block->fieldValue("NAME"), name))
            return true;
    }
    return false;
}

std::string Workspace::legalProcedureName(std::string_view name, const Block* block) const
{
    std::string legal(name);
    if (legal.empty())
    {
        legal = m_library->message("UNNAMED_KEY");
        if (legal.empty())
            legal = "unnamed";
    }
    while (isProcedureNameUsed(legal, block))
    {
        // "name" → "name2", "name2" → "name3"
        std::size_t digits = legal.size();
        while (digits > 0 && std::isdigit(static_cast<unsigned char>(legal[digits - 1])))
            --digits;
        if (digits == legal.size() || legal.size() - digits > 15)
            legal += "2";
        else
            legal = legal.substr(0, digits) + std::to_string(std::stoll(legal.substr(digits)) + 1);
    }
    return legal;
}

} // namespace b2op::blocks
