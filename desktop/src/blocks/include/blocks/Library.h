#pragma once

#include "base/Json.h"
#include "base/Result.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Block definitions, texts, toolbox, board rules and colours as the web app exports them to
// data/generated/blocks/ (npm run export-desktop). No GUI.
namespace b2op::blocks
{

using base::Json;

enum class InputType
{
    Value,
    Statement,
    Dummy,
    EndRow,
};

enum class Align
{
    Left,
    Centre,
    Right,
};

/// Every kind of field a block may have. A kind the exported data names that is not here
/// makes loading the library fail.
enum class FieldKind
{
    Label,
    /// A label whose text is saved.
    LabelSerializable,
    Text,
    Number,
    Dropdown,
    Checkbox,
    Variable,
    Image,
    /// A GPIO of the board (the project's own dropdowns).
    Pin,
    RemoteName,
    SceneRef,
    HubName,
};

/// Types of values a connection accepts or gives; nothing means any.
using Check = std::optional<std::vector<std::string>>;

struct FieldSpec
{
    FieldKind kind = FieldKind::Label;
    // Number
    std::optional<double> min;
    std::optional<double> max;
    std::optional<double> precision;
    // Variable: no list means every type.
    std::optional<std::vector<std::string>> variableTypes;
    std::string defaultType;
    // Pin
    bool adc = false;
    // RemoteName: "control", "indicator" or "any"; valueKind "number", "bool", "text" or empty.
    std::string role;
    std::string valueKind;
    // SceneRef: "scene" or "widget"; kinds of widgets (src/blocks/defs/scene.ts).
    std::string what;
    std::string kinds;
    // Image
    float width = 0;
    float height = 0;
};

/// One thing in an input's row: plain text, a named field, or a picture such as a quote.
struct RowItem
{
    enum class Kind
    {
        Label,
        Field,
        Image,
    };
    Kind kind = Kind::Label;
    /// The label's text, the field's name, or the image's replacement text.
    std::string text;
    float width = 0;
    float height = 0;
};

/// An input of a new block, in the language of the library.
struct RowSpec
{
    InputType type = InputType::Dummy;
    std::string name;
    Align align = Align::Left;
    std::vector<RowItem> items;
};

struct ConnectionSpec
{
    Check check;
};

/// What a block shows when the mouse rests on it: fixed, or chosen by a dropdown's value.
struct Tooltip
{
    std::string text;
    std::string field;
    std::map<std::string, std::string> byValue;
};

using Options = std::vector<std::pair<std::string, std::string>>;

struct BlockType
{
    std::string name;
    std::optional<ConnectionSpec> output;
    std::optional<ConnectionSpec> previous;
    std::optional<ConnectionSpec> next;
    std::optional<int> outputShape;
    /// Nothing: chosen by the renderer.
    std::optional<bool> inputsInline;
    std::string style;
    std::string hat;
    /// Inputs with a connection, by name.
    std::map<std::string, std::pair<InputType, Check>> inputs;
    std::map<std::string, FieldSpec> fields;
    /// Values of the fields in a new block (language-free ones and the language's).
    std::map<std::string, Json> values;
    bool hasExtraState = false;
    /// What a new block saves as its extra state; null for nothing.
    Json extraState;
    std::string mutator;
    std::vector<std::string> extensions;
    bool contextMenu = true;
    // In the library's language:
    std::vector<RowSpec> rows;
    std::map<std::string, Options> options;
    Tooltip tooltip;
    std::string helpUrl;

    bool hasExtension(std::string_view extension) const;
};

/// sRGB with alpha, 0–255.
struct Colour
{
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
    friend bool operator==(const Colour&, const Colour&) = default;
};
/// "#rgb", "#rrggbb" or "#rrggbbaa".
std::optional<Colour> parseColour(std::string_view text);

struct BlockStyle
{
    Colour primary;
    Colour secondary;
    Colour tertiary;
    std::string hat;
};

struct Theme
{
    std::map<std::string, BlockStyle> blockStyles;
    std::map<std::string, Colour> categoryStyles;
    /// Blockly's component colours by name (workspaceBackgroundColour, …).
    std::map<std::string, Colour> components;
    std::map<std::string, float> componentNumbers;
    float fontSize = 13;
    int fontWeight = 600;
    bool startHats = false;
    float gridSpacing = 25;
    float gridLength = 3;
    Colour gridColour;
    float zoomStart = 1;
    float zoomMin = 0.4f;
    float zoomMax = 2;

    /// The style of a block; an unknown name gives Blockly's black.
    const BlockStyle& style(std::string_view name) const;
};

struct ToolboxCategory
{
    bool separator = false;
    std::string id;
    /// Key of its name in the app's catalogs.
    std::string nameKey;
    std::optional<Colour> colour;
    std::string style;
    /// Contents made by the app when it opens (variables, functions, …); empty for fixed contents.
    std::string custom;
    bool advancedOnly = false;
    /// Blockly JSON of each block. Texts given as {"key": …} are catalog keys.
    std::vector<Json> contents;
};

struct Toolbox
{
    std::vector<ToolboxCategory> categories;
    std::vector<std::string> advanced;
    /// Shadows particular inputs get (src/blocks/toolbox.ts INPUT_DEFAULTS), by type and input.
    std::map<std::string, std::map<std::string, Json>, std::less<>> defaultShadows;
};

struct FeatureGroup
{
    std::vector<std::string> features;
    /// What the warning names when none of them is there.
    std::vector<std::string> report;
};

struct FeatureRule
{
    std::vector<std::string> all;
    std::vector<FeatureGroup> any;
};

struct Features
{
    /// Every feature a board can have; "pins" stands for free GPIOs.
    std::vector<std::string> names;
    std::map<std::string, FeatureRule> blocks;
    std::map<std::string, FeatureRule> categories;
};

/// What the generator and Python → blocks need from the web app's generators (generators.json).
struct GeneratorInfo
{
    /// Block types in the order the web app registered their generators.
    std::vector<std::string> order;
    /// Widget kinds each kind of scene field lists; nothing for every kind.
    std::map<std::string, std::optional<std::vector<std::string>>, std::less<>> sceneFieldKinds;
    /// Types the toolbox offers (preferred when two blocks write the same code).
    std::vector<std::string> toolboxTypes;
    /// RGB as Python code ("0xFF0000") for each name in lpf2.color.
    std::map<std::string, std::string, std::less<>> colors;
};

/// Everything about blocks for one language.
class Library
{
  public:
    /// Reads `dir` (resources/generated/blocks) in `language`, English if that one is missing.
    static base::Result<std::shared_ptr<const Library>> load(const std::filesystem::path& dir, std::string_view language);

    const BlockType* type(std::string_view name) const;
    const std::map<std::string, BlockType, std::less<>>& types() const { return m_types; }
    /// One of Blockly's own messages (Blockly.Msg); empty if unknown.
    const std::string& message(std::string_view key) const;
    /// A message with Blockly's %{BKY_…} references replaced.
    std::string resolve(std::string_view text) const;

    const Theme& theme() const { return m_theme; }
    const Toolbox& toolbox() const { return m_toolbox; }
    const Features& features() const { return m_features; }
    const GeneratorInfo& generators() const { return m_generators; }
    /// A copy with more block types (the placeholders of Python → blocks).
    std::shared_ptr<const Library> withTypes(std::vector<BlockType> types) const
    {
        auto copy = std::make_shared<Library>(*this);
        for (BlockType& t : types)
            copy->m_types[t.name] = std::move(t);
        return copy;
    }
    const std::string& language() const { return m_language; }
    const std::string& blocklyVersion() const { return m_blocklyVersion; }

  private:
    std::map<std::string, BlockType, std::less<>> m_types;
    std::unordered_map<std::string, std::string> m_messages;
    Theme m_theme;
    Toolbox m_toolbox;
    Features m_features;
    GeneratorInfo m_generators;
    std::string m_language;
    std::string m_blocklyVersion;
};

} // namespace b2op::blocks
