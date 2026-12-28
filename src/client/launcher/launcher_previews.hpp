#pragma once

// The only part of the launcher that opens and decodes images

#include "launcher_view.hpp"

#include <wincodec.h>
#include <wrl/client.h>

namespace launcher {
class preview_loader {
public:
  // `folder` is where the game keeps its cached previews
  explicit preview_loader(std::filesystem::path folder);

  // For drawing. If the preview isn't loaded yet, remembers that it is wanted.
  preview find(size_t item, const std::string &id);

  // Loads one wanted preview, scaled down to cover `area`. Returns whether
  // there was one. Only call this between frames: it can release a texture that
  // the current frame still uses.
  bool load_next(ID3D11Device *device, image_size area);

  // Releases the textures, so that they are loaded again when needed
  void clear();

private:
  struct loaded_preview {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texture;
    image_size size;
  };

  std::filesystem::path folder_;
  Microsoft::WRL::ComPtr<IWICImagingFactory> factory_;
  recent_cache<loaded_preview> loaded_;
  std::unordered_set<size_t> missing_;
  std::optional<std::pair<size_t, std::string>> wanted_;

  std::optional<loaded_preview> load(ID3D11Device *device,
                                     const std::string &id, image_size area);
};
} // namespace launcher
