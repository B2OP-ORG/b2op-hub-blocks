#include "BlockPicture.h"

#include "base/Files.h"
#include "base/Log.h"
#include "base/Strings.h"
#include "blocks/BlockCanvas.h"
#include "blocks/PythonToBlocks.h"
#include "blocks/Serialize.h"
#include "docs/Pictures.h"
#include "programs/Programs.h"
#include "project/Project.h"
#include "scene/Codegen.h"
#include "scene/Model.h"

#include <algorithm>
#include <system_error>
#include <vector>

namespace b2op::ui
{

namespace fs = std::filesystem;

namespace
{

/// Around the blocks: their edges are lines with a width.
constexpr float kMargin = 16.0f / 3;
/// Between stacks.
constexpr double kGap = 16;

} // namespace

BlockPicture::BlockPicture(const blocks::CodegenContext& context, const std::shared_ptr<const blocks::Library>& library)
    : m_library(library), m_context(context), m_text(std::make_shared<BlockTextMeasurer>(library->theme().fontSize)), m_workspace(library),
      m_layouts(blocks::Constants::make(library->theme(), *m_text), m_text)
{
    m_workspace.providers().scenes = [this] { return m_context.scenes; };
    m_workspace.providers().remotes = [this] { return m_context.remotes; };
}

base::Result<std::shared_ptr<BlockPicture>> BlockPicture::make(std::string_view python, const blocks::CodegenContext& context,
                                                               const std::shared_ptr<const blocks::Library>& library)
{
    blocks::TranslationCheck translated = blocks::checkTranslation(std::string(python), context, library);
    if (translated.hasRaw)
        return base::fail("", "parts without a block. As blocks:\n" + translated.regen);
    // The translation always starts with one of these, also when nothing is in it.
    blocks::Json& stacks = translated.workspace["blocks"]["blocks"];
    std::erase_if(stacks.get_ref<blocks::Json::array_t&>(),
                  [](const blocks::Json& block) { return block.value("type", "") == "when_program_starts" && !block.contains("inputs"); });
    std::shared_ptr<BlockPicture> picture(new BlockPicture(context, library));
    blocks::loadWorkspace(picture->m_workspace, translated.workspace);
    // One stack below the other, whatever place they were given.
    blocks::Point size;
    for (blocks::Block* block : picture->m_workspace.topBlocks())
    {
        const blocks::Point stack = picture->m_layouts.stackSize(*block);
        block->setPosition({0, size.y > 0 ? size.y + kGap : 0});
        size = {std::max(size.x, stack.x), block->position().y + stack.y};
    }
    picture->m_size = {static_cast<float>(size.x) + 2 * kMargin, static_cast<float>(size.y) + 2 * kMargin};
    return picture;
}

void BlockPicture::draw(ImDrawList& draw, ImVec2 at, float scale, const ImRect& clip, bool dark)
{
    const BlockView view{.origin = {at.x + kMargin * scale, at.y + kMargin * scale}, .scale = scale};
    m_painter.draw(draw, m_workspace, m_layouts, view, clip, blockAreaColours(m_library->theme(), dark));
}

const blocks::CodegenContext& BlockPictures::context()
{
    if (m_context)
        return *m_context;
    project::Project project = project::newProject("Guides", project::FileMode::Python);
    std::vector<fs::path> scenes;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(m_sources / "screens", ec))
        scenes.push_back(entry.path());
    std::ranges::sort(scenes);
    for (const fs::path& file : scenes)
    {
        const base::Result<scene::SceneDoc> doc = scene::parseScene(base::readFile(file).value_or(""));
        if (doc)
            project.files.push_back({base::pathToUtf8(file.stem()) + ".py", scene::withSceneHeader(*doc, "")});
        else
            base::log::warning("Not a scene: {}", base::pathToUtf8(file));
    }
    project.files.push_back({"controller.remote", base::readFile(m_sources / "app" / "controller.remote").value_or("")});
    return m_context.emplace(programs::codegenContext(project));
}

std::shared_ptr<BlockPicture> BlockPictures::find(const std::string& name, const std::string& language)
{
    const auto [entry, isNew] = m_made.try_emplace({name, language});
    if (!isNew)
        return entry->second;
    const std::optional<fs::path> file = docs::findBlocksSource(m_sources, name);
    const base::Result<std::string> python = file ? base::readFile(*file) : base::Result<std::string>(base::fail("", "no such source"));
    const std::shared_ptr<const blocks::Library> library = blockLibrary(nullptr, language);
    if (!python || !library)
    {
        base::log::warning("No picture {}", name);
        return nullptr;
    }
    base::Result<std::shared_ptr<BlockPicture>> made = BlockPicture::make(*python, context(), library);
    if (!made)
    {
        base::log::warning("No picture {}: {}", name, made.error().detail);
        return nullptr;
    }
    return entry->second = *made;
}

} // namespace b2op::ui
