#pragma once
#include "ui/Renderer.h"

namespace qg {

void savePreviewPng(Renderer&, const Layout&, const std::wstring& path);
Layout makeIconSheetLayout();
int renderAllPreviews(const std::wstring& directory);

} // namespace qg
