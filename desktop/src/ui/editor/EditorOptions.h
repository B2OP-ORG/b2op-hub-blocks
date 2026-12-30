#pragma once

#include "CodeEditor.h"

namespace b2op::settings
{
class Settings;
}

namespace b2op::ui
{

/// The code editor's options from the settings.
CodeEditor::Options editorOptions(const settings::Settings& settings, bool readOnly);

} // namespace b2op::ui
