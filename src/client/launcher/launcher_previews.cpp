#include <std_include.hpp>

#include "launcher_previews.hpp"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

// The pictures come from strangers. The game has already decoded each one and
// written its own PNG, and only those copies are read here, never a file inside
// a map or mod. They still count as untrusted, because another program could
// have changed them.

namespace launcher {
namespace {
using Microsoft::WRL::ComPtr;

// About 10 cards are visible at once
constexpr size_t MAX_LOADED_PREVIEWS = 24;

constexpr size_t BYTES_PER_PIXEL = 4;

bool is_plain_folder(const std::filesystem::path &folder) {
  const DWORD attributes = GetFileAttributesW(folder.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

// The whole file, or nothing if it is a link, not a plain file or too large
std::optional<std::vector<BYTE>>
read_plain_file(const std::filesystem::path &path) {
  // FILE_FLAG_OPEN_REPARSE_POINT opens a link itself instead of its target.
  // Everything below uses this one handle, so the file that was checked is the
  // file that is read, even if something replaces it in between.
  const HANDLE file = CreateFileW(
      path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
      FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return std::nullopt;
  }
  const auto _ = gsl_lite::finally([file] { CloseHandle(file); });

  BY_HANDLE_FILE_INFORMATION info{};
  if (GetFileType(file) != FILE_TYPE_DISK ||
      !GetFileInformationByHandle(file, &info) ||
      (info.dwFileAttributes &
       (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0 ||
      info.nNumberOfLinks != 1) {
    return std::nullopt;
  }
  const uint64_t size =
      (uint64_t{info.nFileSizeHigh} << 32) | info.nFileSizeLow;
  if (!is_preview_file_size_allowed(size)) {
    return std::nullopt;
  }

  std::vector<BYTE> data(static_cast<size_t>(size));
  DWORD read = 0;
  if (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read,
                nullptr) ||
      read != data.size()) {
    return std::nullopt;
  }
  return data;
}

struct grey_image {
  image_size size;
  std::vector<BYTE> pixels;
};

std::optional<grey_image> decode_png(IWICImagingFactory *factory,
                                     std::vector<BYTE> &data,
                                     const image_size area) {
  ComPtr<IWICStream> stream;
  if (FAILED(factory->CreateStream(&stream)) ||
      FAILED(stream->InitializeFromMemory(data.data(),
                                          static_cast<DWORD>(data.size())))) {
    return std::nullopt;
  }

  // Asks for the PNG decoder by name. Letting Windows choose by the file's
  // content would reach every image format installed on this PC.
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(CoCreateInstance(CLSID_WICPngDecoder, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&decoder))) ||
      FAILED(
          decoder->Initialize(stream.Get(), WICDecodeMetadataCacheOnDemand)) ||
      FAILED(decoder->GetFrame(0, &frame))) {
    return std::nullopt;
  }

  // Checked before any pixel is decoded: a tiny file can claim to be a huge
  // image
  UINT width = 0;
  UINT height = 0;
  if (FAILED(frame->GetSize(&width, &height)) ||
      !is_preview_size_allowed(width, height)) {
    return std::nullopt;
  }

  grey_image result;
  result.size = scale_to_cover({width, height}, area);

  // Premultiplied, so transparent parts turn dark
  ComPtr<IWICFormatConverter> converter;
  ComPtr<IWICBitmapScaler> scaler;
  if (FAILED(factory->CreateFormatConverter(&converter)) ||
      FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom)) ||
      FAILED(factory->CreateBitmapScaler(&scaler)) ||
      FAILED(scaler->Initialize(converter.Get(), result.size.width,
                                result.size.height,
                                WICBitmapInterpolationModeFant))) {
    return std::nullopt;
  }

  const size_t row_size = result.size.width * BYTES_PER_PIXEL;
  result.pixels.resize(row_size * result.size.height);
  if (FAILED(scaler->CopyPixels(nullptr, static_cast<UINT>(row_size),
                                static_cast<UINT>(result.pixels.size()),
                                result.pixels.data()))) {
    return std::nullopt;
  }

  // Grey, so that drawing can give it any theme's color
  for (size_t i = 0; i < result.pixels.size(); i += BYTES_PER_PIXEL) {
    BYTE *const pixel = &result.pixels[i];
    const auto grey = static_cast<BYTE>(
        ((pixel[2] * 54) + (pixel[1] * 183) + (pixel[0] * 19)) / 256);
    pixel[0] = pixel[1] = pixel[2] = grey;
    pixel[3] = 0xFF;
  }
  return result;
}
} // namespace

preview_loader::preview_loader(std::filesystem::path folder)
    : folder_(std::move(folder)), loaded_(MAX_LOADED_PREVIEWS) {
  // Without it there are no previews, which is no reason to stop
  CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                   IID_PPV_ARGS(&factory_));
}

preview preview_loader::find(const size_t item, const std::string &id) {
  if (id.empty() || missing_.contains(item)) {
    return {};
  }
  if (const loaded_preview *found = loaded_.find(item)) {
    return {preview_state::ready,
            reinterpret_cast<ImTextureID>(found->texture.Get()), found->size};
  }
  if (!wanted_) {
    wanted_.emplace(item, id);
  }
  return {preview_state::loading, ImTextureID_Invalid, {}};
}

bool preview_loader::load_next(ID3D11Device *device, const image_size area) {
  if (!wanted_) {
    return false;
  }
  const auto [item, id] = *std::exchange(wanted_, std::nullopt);
  if (std::optional<loaded_preview> result = load(device, id, area)) {
    loaded_.insert(item, std::move(*result));
  } else {
    missing_.insert(item);
  }
  return true;
}

void preview_loader::clear() {
  loaded_.clear();
  missing_.clear();
  wanted_.reset();
}

std::optional<preview_loader::loaded_preview>
preview_loader::load(ID3D11Device *device, const std::string &id,
                     const image_size area) {
  // find_preview_id has checked the ID already. Checked again right where it
  // becomes a path, so that no later change can skip it.
  if (!factory_ || !utils::content_id::is_valid(id) ||
      !is_plain_folder(folder_.parent_path()) || !is_plain_folder(folder_)) {
    return std::nullopt;
  }
  std::optional<std::vector<BYTE>> data =
      read_plain_file(folder_ / (id + ".png"));
  if (!data) {
    return std::nullopt;
  }
  const std::optional<grey_image> image =
      decode_png(factory_.Get(), *data, area);
  if (!image) {
    return std::nullopt;
  }

  D3D11_TEXTURE2D_DESC description{};
  description.Width = image->size.width;
  description.Height = image->size.height;
  description.MipLevels = 1;
  description.ArraySize = 1;
  description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  description.SampleDesc.Count = 1;
  description.Usage = D3D11_USAGE_IMMUTABLE;
  description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA pixels{};
  pixels.pSysMem = image->pixels.data();
  pixels.SysMemPitch = static_cast<UINT>(image->size.width * BYTES_PER_PIXEL);

  ComPtr<ID3D11Texture2D> texture;
  loaded_preview result;
  result.size = image->size;
  if (FAILED(device->CreateTexture2D(&description, &pixels, &texture)) ||
      FAILED(device->CreateShaderResourceView(texture.Get(), nullptr,
                                              &result.texture))) {
    return std::nullopt;
  }
  return result;
}
} // namespace launcher
