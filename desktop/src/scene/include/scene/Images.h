#pragma once

#include "scene/Model.h"

#include "imaging/Imaging.h"
#include "project/Project.h"

#include <functional>
#include <map>
#include <optional>
#include <string>

// Image files of scenes (a port of src/ui/scene/imageUpload.ts): an upload keeps the full
// image as the file's original (.b2op-originals/, the manifest's "sources") and makes a PNG that
// fits the LCD; a widget's new size, or a crop, makes the PNG again from that original.
namespace b2op::scene
{

/// The bytes of an original by its hash, or nothing.
using Originals = std::function<std::optional<std::string>(const std::string& hash)>;
/// Originals to store with the project (by hash) after a change.
using NewOriginals = std::map<std::string, std::string>;

/// The original of image file `path`: its source in the manifest, or (an older or imported
/// file) the file itself, which then becomes its original. Nothing when it can't be read.
std::optional<Json> sourceOf(const project::Project& project, const std::string& path, NewOriginals& added);
/// The source's crop, or the whole original.
imaging::Crop cropOf(const Json& source);

struct AddedImage
{
    std::string path;
    /// `src` for the widget, as seen from the scene file.
    std::string src;
    int w = 0;
    int h = 0;
};
/// Upload: `bytes` (named `fileName`) as an original and a PNG fitting the screen under
/// `<scene folder>/images/`; the same PNG already there is used again.
base::Result<AddedImage> addSceneImage(project::Project& project, const std::string& scenePath, const std::string& fileName, const std::string& bytes,
                                      NewOriginals& added);
/// After image widget `uid` of `scenePath` got a new size: its image made again at that size.
/// A file other widgets show at another size gets a copy (`<name>_<w>x<h>.png`) for this one.
base::Result<> fitSceneImage(project::Project& project, const std::string& scenePath, const std::string& uid, const Originals& originals,
                             NewOriginals& added);
/// Crops image file `path` (or restores the whole original with nothing) to `size` (none: fit
/// the screen); every widget showing it takes the new size.
base::Result<> cropImageFile(project::Project& project, const std::string& path, const std::optional<imaging::Crop>& crop,
                             std::optional<std::pair<int, int>> size, imaging::Scaling scaling, const Originals& originals, NewOriginals& added);

} // namespace b2op::scene
