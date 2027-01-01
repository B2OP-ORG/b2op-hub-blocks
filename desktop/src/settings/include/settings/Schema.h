#pragma once

#include "settings/Settings.h"

#include <array>

// All settings. Names, defaults and ranges are those of src/settings/editorSettings.ts in the
// web app, without what only makes sense in a browser (language server address) or is
// replaced by the shell's own layout file (panelLayout). "monaco" is called "codeEditor" here.
namespace b2op::settings
{

namespace values
{
inline constexpr std::array<std::string_view, 3> kRenderer{"auto", "gpu", "software"};
inline constexpr std::array<std::string_view, 3> kReloadMode{"off", "delay", "focus"};
inline constexpr std::array<std::string_view, 4> kWordWrap{"off", "on", "wordWrapColumn", "bounded"};
inline constexpr std::array<std::string_view, 3> kLineNumbers{"on", "relative", "off"};
inline constexpr std::array<std::string_view, 2> kSide{"right", "left"};
inline constexpr std::array<std::string_view, 5> kWhitespace{"none", "selection", "boundary", "trailing", "all"};
inline constexpr std::array<std::string_view, 4> kLineHighlight{"line", "gutter", "all", "none"};
inline constexpr std::array<std::string_view, 6> kCursorStyle{"line",          "line-thin", "block",
                                                              "block-outline", "underline", "underline-thin"};
inline constexpr std::array<std::string_view, 5> kCursorBlinking{"blink", "smooth", "phase", "expand", "solid"};
inline constexpr std::array<std::string_view, 3> kCaretAnimation{"off", "explicit", "on"};
inline constexpr std::array<std::string_view, 4> kAutoClose{"languageDefined", "always", "beforeWhitespace", "never"};
inline constexpr std::array<std::string_view, 3> kAcceptOnEnter{"on", "smart", "off"};
inline constexpr std::array<std::string_view, 3> kPanelLabel{"auto", "icon", "name"};
inline constexpr std::array<std::string_view, 3> kBlockArea{"auto", "light", "dark"};
inline constexpr std::array<std::string_view, 2> kBlockWheel{"zoom", "scroll"};
inline constexpr std::array<std::string_view, 2> kSidebarSide{"left", "right"};
inline constexpr std::array<std::string_view, 4> kPanelPosition{"bottom", "top", "left", "right"};
inline constexpr std::array<std::string_view, 4> kPanelAlignment{"center", "justify", "left", "right"};
} // namespace values

/// A language code, or "auto" for the system's.
inline constexpr TextSetting kLanguage{"language", "auto"};
inline constexpr BoolSetting kDarkMode{"darkMode", true};
/// The user's own zoom on top of the display's scale.
inline constexpr NumberSetting kZoom{"zoom", 1, 0.5, 3, 0.1};
/// Only here: of the documentation's pages, on top of the zoom of the window.
inline constexpr NumberSetting kDocsZoom{"docsZoom", 1, 0.5, 3, 0.1};
inline constexpr ChoiceSetting kRenderer{"renderer", "auto", values::kRenderer};
inline constexpr BoolSetting kFirmwareNotifications{"firmwareNotifications", true};
/// Once a day, the latest release of the app (api.github.com).
inline constexpr BoolSetting kAppUpdateCheck{"updates.checkApp", B2OP_APP_UPDATE_CHECK_DEFAULT != 0};
/// Another firmware server, for development; empty: fw.b2op.com.
inline constexpr TextSetting kFirmwareCatalogUrl{"firmware.catalogUrl", ""};
/// Only here: what the tab of each panel shows, one of values::kPanelLabel at
/// "panelLabels.<panel id>". "auto" shows only the icon while the panel shares its tab bar.
inline constexpr std::string_view kPanelLabels = "panelLabels";
/// The × on the tab of each panel that can close. Without it, the tab menu still closes the panel.
inline constexpr BoolSetting kPanelCloseButtons{"panelCloseButtons", false};
/// Only here: the side of the primary sidebar and its activity bar, like the web app's sidebar side.
inline constexpr ChoiceSetting kSidebarSide{"layout.sidebarSide", "left", values::kSidebarSide};
/// Only here: where the panel (console, problems) is, and for bottom and top how far it reaches:
/// "center" between the sidebars, "justify" the whole width, "left" / "right" under that sidebar.
inline constexpr ChoiceSetting kPanelPosition{"layout.panelPosition", "bottom", values::kPanelPosition};
inline constexpr ChoiceSetting kPanelAlignment{"layout.panelAlignment", "center", values::kPanelAlignment};
/// Only here: the title bar of the system instead of the window buttons in the menu bar.
inline constexpr BoolSetting kSystemTitleBar{"systemTitleBar", false};

inline constexpr BoolSetting kShowAdvancedBlocks{"showAdvanced", true};
inline constexpr NumberSetting kToolboxBlockScale{"toolboxBlockScale", 0.75, 0.5, 1.5, 0.05};
/// Only here: the area behind the blocks. "auto" follows darkMode; the web app's is always light.
inline constexpr ChoiceSetting kBlockArea{"blockArea", "auto", values::kBlockArea};
/// Only here: what the plain mouse wheel does over the blocks. "zoom" as in the web app.
inline constexpr ChoiceSetting kBlockWheel{"blockWheel", "zoom", values::kBlockWheel};

inline constexpr NumberSetting kRotateNear{"rotateSnap.near", 15, 1, 90};
inline constexpr NumberSetting kRotateFar{"rotateSnap.far", 1, 1, 90};
inline constexpr NumberSetting kRotateDistance{"rotateSnap.distance", 80, 0, 500};

inline constexpr BoolSetting kAllowRoot{"allowRoot", false};
inline constexpr BoolSetting kAutoReconnect{"autoReconnect", true};
inline constexpr BoolSetting kBleEchoOverUsb{"bleEchoOverUsb", false};
/// Only here: the web app offers them in its development version.
inline constexpr BoolSetting kSimulatedHubs{"simulatedHubs", false};

/// Only here: where new projects go. Empty: "B2OP" in the documents folder.
inline constexpr TextSetting kProjectsFolder{"projects.defaultFolder", ""};

inline constexpr ChoiceSetting kReloadBlocksMode{"autoReload.blocks.mode", "off", values::kReloadMode};
inline constexpr NumberSetting kReloadBlocksDelay{"autoReload.blocks.delaySec", 1, 0, 60, 0.5};
inline constexpr ChoiceSetting kReloadScenesMode{"autoReload.scenes.mode", "off", values::kReloadMode};
inline constexpr NumberSetting kReloadScenesDelay{"autoReload.scenes.delaySec", 1, 0, 60, 0.5};
inline constexpr ChoiceSetting kReloadPythonMode{"autoReload.python.mode", "off", values::kReloadMode};
inline constexpr NumberSetting kReloadPythonDelay{"autoReload.python.delaySec", 2, 0, 60, 0.5};

inline constexpr NumberSetting kFontSize{"codeEditor.fontSize", 15, 8, 32};
inline constexpr TextSetting kFontFamily{"codeEditor.fontFamily", ""};
inline constexpr BoolSetting kFontLigatures{"codeEditor.fontLigatures", false};
/// 0 = automatic
inline constexpr NumberSetting kLineHeight{"codeEditor.lineHeight", 0, 0, 60};
inline constexpr NumberSetting kTabSize{"codeEditor.tabSize", 4, 1, 16};
inline constexpr BoolSetting kInsertSpaces{"codeEditor.insertSpaces", true};
inline constexpr BoolSetting kDetectIndentation{"codeEditor.detectIndentation", true};
inline constexpr ChoiceSetting kWordWrap{"codeEditor.wordWrap", "off", values::kWordWrap};
inline constexpr NumberSetting kWordWrapColumn{"codeEditor.wordWrapColumn", 80, 20, 300};
inline constexpr ChoiceSetting kLineNumbers{"codeEditor.lineNumbers", "on", values::kLineNumbers};
inline constexpr BoolSetting kMinimap{"codeEditor.minimap", false};
inline constexpr ChoiceSetting kMinimapSide{"codeEditor.minimapSide", "right", values::kSide};
inline constexpr ChoiceSetting kRenderWhitespace{"codeEditor.renderWhitespace", "selection", values::kWhitespace};
inline constexpr ChoiceSetting kLineHighlight{"codeEditor.renderLineHighlight", "line", values::kLineHighlight};
inline constexpr ChoiceSetting kCursorStyle{"codeEditor.cursorStyle", "line", values::kCursorStyle};
inline constexpr ChoiceSetting kCursorBlinking{"codeEditor.cursorBlinking", "blink", values::kCursorBlinking};
inline constexpr ChoiceSetting kCaretAnimation{"codeEditor.cursorSmoothCaretAnimation", "off", values::kCaretAnimation};
inline constexpr BoolSetting kSmoothScrolling{"codeEditor.smoothScrolling", false};
inline constexpr BoolSetting kScrollPastEnd{"codeEditor.scrollBeyondLastLine", false};
inline constexpr BoolSetting kWheelZoom{"codeEditor.mouseWheelZoom", false};
inline constexpr BoolSetting kBracketColours{"codeEditor.bracketPairColorization", true};
inline constexpr BoolSetting kBracketGuides{"codeEditor.bracketPairGuides", false};
inline constexpr BoolSetting kIndentGuides{"codeEditor.indentationGuides", true};
inline constexpr ChoiceSetting kAutoCloseBrackets{"codeEditor.autoClosingBrackets", "languageDefined",
                                                  values::kAutoClose};
inline constexpr ChoiceSetting kAutoCloseQuotes{"codeEditor.autoClosingQuotes", "languageDefined", values::kAutoClose};
inline constexpr BoolSetting kFolding{"codeEditor.folding", true};
inline constexpr BoolSetting kStickyScroll{"codeEditor.stickyScroll", false};
inline constexpr BoolSetting kQuickSuggestions{"codeEditor.quickSuggestions", true};
inline constexpr BoolSetting kSuggestPreview{"codeEditor.suggestPreview", true};
inline constexpr ChoiceSetting kAcceptOnEnter{"codeEditor.acceptSuggestionOnEnter", "on", values::kAcceptOnEnter};
inline constexpr BoolSetting kParameterHints{"codeEditor.parameterHints", true};

} // namespace b2op::settings
