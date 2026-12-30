#pragma once

#include "blocks/Layout.h"
#include "blocks/Library.h"

#include "base/Json.h"

#include <filesystem>
#include <memory>
#include <string>

namespace b2op::blocks::test
{

/// The exported block data in the source tree.
inline std::filesystem::path dataDir()
{
    return std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "blocks";
}

/// The library in a language, loaded once.
std::shared_ptr<const Library> library(const std::string& language = "en");

base::Json readSample(const std::string& name);

/// Text of a fixed width per character, as the exporter measures it when Blockly lays out the
/// samples in jsdom (blockLayouts.json gives the numbers).
class FakeText final : public TextMeasurer
{
  public:
    FakeText(double charWidth, double height, double baseline) : m_charWidth(charWidth), m_height(height), m_baseline(baseline) {}
    double width(std::string_view text) const override
    {
        double chars = 0;
        for (unsigned char c : text)
            chars += (c & 0xC0) != 0x80;
        return chars * m_charWidth;
    }
    double height() const override { return m_height; }
    double baseline() const override { return m_baseline; }

  private:
    double m_charWidth, m_height, m_baseline;
};

} // namespace b2op::blocks::test
