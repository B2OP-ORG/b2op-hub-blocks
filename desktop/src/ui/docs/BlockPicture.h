#pragma once

#include "base/Result.h"
#include "blocks/BlockPainter.h"
#include "blocks/Codegen.h"
#include "blocks/Layout.h"
#include "blocks/Library.h"
#include "blocks/Model.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace b2op::ui
{

/// A Python program as blocks, one stack below the other, to look at. Drawn by the painter of the
/// block editor, so it is sharp at every size and looks as blocks look there.
class BlockPicture
{
  public:
    /// Fails when a part of the program has no block.
    static base::Result<std::shared_ptr<BlockPicture>> make(std::string_view python, const blocks::CodegenContext& context,
                                                            const std::shared_ptr<const blocks::Library>& library);

    /// Size on a page at scale 1: that of the block editor at 100 %.
    ImVec2 size() const { return m_size; }
    /// `scale`: pixels for one unit of size().
    void draw(ImDrawList& draw, ImVec2 at, float scale, const ImRect& clip, bool dark);

  private:
    BlockPicture(const blocks::CodegenContext& context, const std::shared_ptr<const blocks::Library>& library);

    std::shared_ptr<const blocks::Library> m_library;
    blocks::CodegenContext m_context;
    std::shared_ptr<BlockTextMeasurer> m_text;
    blocks::Workspace m_workspace;
    blocks::LayoutCache m_layouts;
    BlockPainter m_painter;
    ImVec2 m_size;
};

/// The block pictures of the guides, made when they are first shown.
class BlockPictures
{
  public:
    /// `sources`: src/docs/pictures/sources or its copy in the resources.
    explicit BlockPictures(std::filesystem::path sources) : m_sources(std::move(sources)) {}
    /// "blocks/motor-run" in a language; null when there is none, which is logged.
    std::shared_ptr<BlockPicture> find(const std::string& name, const std::string& language);

  private:
    /// The scenes and the controller of the other pictures: what the programs use.
    const blocks::CodegenContext& context();

    std::filesystem::path m_sources;
    std::optional<blocks::CodegenContext> m_context;
    std::map<std::pair<std::string, std::string>, std::shared_ptr<BlockPicture>> m_made;
};

} // namespace b2op::ui
