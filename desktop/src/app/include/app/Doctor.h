#pragma once

#include "base/Paths.h"
#include "base/ToolLocator.h"

#include <string>

namespace b2op::app
{

/// Text for --doctor, meant to be pasted into problem reports: English, plain columns.
std::string doctorReport(const base::Paths& paths, const base::ToolLocator& tools);

} // namespace b2op::app
