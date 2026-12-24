#pragma once

#include "blocks/Library.h"
#include "blocks/Model.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The toolbox's contents: which categories a board gets, what their flyouts list (also the
// ones made when they open: variables, functions, NeoPixel strips, scenes, remote) and the
// block search. Ported from src/blocks/toolbox.ts, src/blocks/boardFeatures.ts and Blockly's
// Variables.flyoutCategory() / Procedures.flyoutCategory().
namespace b2op::blocks
{

/// Button keys of flyouts.
inline constexpr std::string_view kCreateVariable = "CREATE_VARIABLE";
inline constexpr std::string_view kCreateStrip = "CREATE_NEOPIXEL_STRIP";
inline constexpr std::string_view kCreateScene = "CREATE_SCENE";
inline constexpr std::string_view kCreateRemoteName = "CREATE_REMOTE_NAME";
/// Variable type of NeoPixel strips.
inline constexpr std::string_view kStripType = "NeoPixel";

/// Features of the board a block type needs and the board lacks, as the warning names them
/// (empty: it runs there, or no board is known).
std::vector<std::string> missingFeatures(const Library& library, std::string_view type, const ToolboxBoard* board);
/// The warning of a block the board can't run, or empty.
std::string boardWarning(const Library& library, std::string_view type, const ToolboxBoard* board);

/// One thing in a flyout.
struct FlyoutItem
{
    enum class Kind
    {
        Block,
        Label,
        Button,
    };
    Kind kind = Kind::Block;
    /// Blockly JSON of the block, texts in the app's language.
    Json block;
    /// Of a label or a button.
    std::string text;
    /// Of a button: kCreateVariable, kCreateStrip, kCreateScene, kCreateRemoteName.
    std::string action;
    /// Space below it in workspace units (Blockly's gap), the flyout's default when negative.
    double gap = -1;
};

/// The categories a toolbox shows, separators included.
std::vector<const ToolboxCategory*> visibleCategories(const Library& library, bool showAdvanced, const ToolboxBoard* board);

struct FlyoutOptions
{
    bool showAdvanced = true;
    const ToolboxBoard* board = nullptr;
    /// Strip the NeoPixel blocks use when it exists (the one made last), else the first by name.
    std::string preferredStrip;
};

/// What a category's flyout lists now (made again each time it opens).
std::vector<FlyoutItem> flyoutContents(const ToolboxCategory& category, const Workspace& workspace, const FlyoutOptions& options);

/// The colour of a category's chip.
Colour categoryColour(const Library& library, const ToolboxCategory& category);

/// Lower case for matching, also for the accented letters of Latin scripts.
std::string foldCase(std::string_view text);

/// Blocks of every shown category matching every word of `query` in their text (in the app's
/// language, or in English from `english`) or in their category's name; by category, with a
/// label for each category that has matches. Empty query: nothing.
std::vector<FlyoutItem> searchBlocks(std::string_view query, const Workspace& workspace, const FlyoutOptions& options,
                                     const std::shared_ptr<const Library>& english = nullptr);

} // namespace b2op::blocks
