#pragma once

#include "ProjectUi.h"
#include "ui/EditorHost.h"
#include "ui/Textures.h"

#include <imgui.h>

#include <memory>
#include <optional>
#include <string>

namespace b2op::ui
{

/// A file of an open project in an editor tab: plain text with undo, or an image. Blocks and
/// scene files show their Python only, read-only, until their editors exist.
class FileDocument final : public Document
{
  public:
    FileDocument(ProjectUi& ui, std::string id, int project, std::string path)
        : m_ui(ui), m_id(std::move(id)), m_project(project), m_path(std::move(path))
    {
    }

    std::string id() const override { return m_id; }
    std::string title() const override;
    const char* icon() const override;
    /// Not on disk yet; it saves itself soon.
    bool isModified() const override;
    bool asksBeforeClosing() const override { return false; }
    void draw() override;

    int project() const { return m_project; }
    const std::string& path() const { return m_path; }
    void setPath(std::string path) { m_path = std::move(path); }

  private:
    void drawText(const project::OpenProject& open, const project::ProjectFile& file);
    void drawImage(const project::ProjectFile& file);
    void undoOrRedo(bool redo);
    static int callback(ImGuiInputTextCallbackData* data);

    ProjectUi& m_ui;
    std::string m_id;
    int m_project;
    std::string m_path;

    /// The text as edited: "\n" between lines, also for files with "\r\n".
    std::string m_buffer;
    bool m_crlf = false;
    unsigned m_revision = 0;
    std::string m_shownPath;
    /// The field must take the buffer anew, and put the cursor here.
    bool m_reload = false;
    std::optional<int> m_cursor;
    int m_extraSpaces = 0;
    int m_tabSize = 4;

    std::unique_ptr<Texture> m_image;
    std::string m_imageError;
    std::string m_imageHash;
    float m_zoom = 0; // 0: fit
};

} // namespace b2op::ui
