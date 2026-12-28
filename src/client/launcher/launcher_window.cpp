#include <std_include.hpp>

#include "launcher_previews.hpp"
#include "launcher_window.hpp"
#include "resource.hpp"

#include <utils/nt.hpp>

#include <cmath>
#include <exception>
#include <format>

#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#pragma comment(lib, "dwmapi.lib")

// Declared in imgui_impl_win32.cpp but guarded by #if 0 in the header
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                              WPARAM wParam, LPARAM lParam);

namespace launcher {
namespace {
using Microsoft::WRL::ComPtr;

constexpr const wchar_t *WINDOW_CLASS = L"BOIII Launcher";

// ImGui needs a few frames to settle after input
constexpr int32_t FRAMES_AFTER_INPUT = 3;

constexpr float CORNER_SIZE = 30;

// The members of the classes below are released in reverse order, also when
// something throws. That is what keeps the order right: textures before the
// device, ImGui before the window, COM last.

class com_scope {
public:
  com_scope()
      : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED |
                                            COINIT_DISABLE_OLE1DDE)) {}
  // Only a call that succeeded may be undone
  ~com_scope() {
    if (SUCCEEDED(result_)) {
      CoUninitialize();
    }
  }
  com_scope(const com_scope &) = delete;
  com_scope &operator=(const com_scope &) = delete;

private:
  HRESULT result_;
};

class window_handle {
public:
  window_handle(const HINSTANCE module, const WNDPROC procedure)
      : module_(module) {
    const auto load_icon = [module](const int32_t metric) {
      const int32_t size = GetSystemMetrics(metric);
      return static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(ID_ICON),
                                           IMAGE_ICON, size, size, LR_SHARED));
    };
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.lpfnWndProc = procedure;
    description.hInstance = module;
    description.hIcon = load_icon(SM_CXICON);
    description.hIconSm = load_icon(SM_CXSMICON);
    description.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    description.hbrBackground =
        static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    description.lpszClassName = WINDOW_CLASS;
    if (!RegisterClassExW(&description)) {
      throw std::runtime_error("Failed to open the launcher window");
    }

    // On the monitor the user is looking at. The size follows once it is known
    // how that monitor is scaled.
    POINT cursor{};
    GetCursorPos(&cursor);
    window_ = CreateWindowExW(
        WS_EX_APPWINDOW, WINDOW_CLASS, L"BOIII Free Audited",
        WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, cursor.x, cursor.y,
        WINDOW_WIDTH, WINDOW_HEIGHT, nullptr, nullptr, module, nullptr);
    if (window_ == nullptr) {
      UnregisterClassW(WINDOW_CLASS, module);
      throw std::runtime_error("Failed to open the launcher window");
    }
  }
  ~window_handle() {
    SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
    DestroyWindow(window_);
    UnregisterClassW(WINDOW_CLASS, module_);
  }
  window_handle(const window_handle &) = delete;
  window_handle &operator=(const window_handle &) = delete;

  [[nodiscard]] HWND get() const { return window_; }

private:
  HINSTANCE module_;
  HWND window_ = nullptr;
};

class graphics {
public:
  explicit graphics(const HWND window) {
    DXGI_SWAP_CHAIN_DESC description{};
    description.BufferCount = 2;
    description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.OutputWindow = window;
    description.SampleDesc.Count = 1;
    description.Windowed = TRUE;
    description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    // WARP is the part of Windows that draws Direct3D without a graphics card
    constexpr D3D_FEATURE_LEVEL LEVELS[] = {D3D_FEATURE_LEVEL_11_0,
                                            D3D_FEATURE_LEVEL_10_0};
    HRESULT result = E_FAIL;
    for (const D3D_DRIVER_TYPE type :
         {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
      result = D3D11CreateDeviceAndSwapChain(
          nullptr, type, nullptr, 0, LEVELS,
          static_cast<UINT>(std::size(LEVELS)), D3D11_SDK_VERSION, &description,
          swap_chain_.ReleaseAndGetAddressOf(),
          device_.ReleaseAndGetAddressOf(), nullptr,
          context_.ReleaseAndGetAddressOf());
      if (SUCCEEDED(result)) {
        break;
      }
    }
    if (FAILED(result)) {
      throw std::runtime_error(std::format(
          "The launcher window needs Direct3D 11, which could not start "
          "(error {:#010x}).\n\nUpdating the graphics driver may help. To "
          "start the game without the launcher, run boiii.exe with -launch.",
          static_cast<uint32_t>(result)));
    }

    // Alt+Enter would switch the launcher to full screen
    ComPtr<IDXGIFactory> factory;
    if (SUCCEEDED(swap_chain_->GetParent(IID_PPV_ARGS(&factory)))) {
      factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER |
                                                 DXGI_MWA_NO_WINDOW_CHANGES);
    }
  }

  ~graphics() {
    // Direct3D releases some objects late, unless it is told to finish
    if (context_) {
      target_.Reset();
      context_->ClearState();
      context_->Flush();
    }
  }
  graphics(const graphics &) = delete;
  graphics &operator=(const graphics &) = delete;

  [[nodiscard]] ID3D11Device *device() const { return device_.Get(); }
  [[nodiscard]] ID3D11DeviceContext *context() const { return context_.Get(); }

  void resize() {
    target_.Reset();
    swap_chain_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
  }

  void begin() {
    if (!target_) {
      ComPtr<ID3D11Texture2D> buffer;
      if (SUCCEEDED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer)))) {
        device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_);
      }
    }
    constexpr float BLACK[4] = {0, 0, 0, 1};
    if (target_) {
      context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
      context_->ClearRenderTargetView(target_.Get(), BLACK);
    }
  }

  // Returns false if the graphics card is gone, for example after a driver
  // update
  bool present() {
    const HRESULT result = swap_chain_->Present(1, 0);
    return result != DXGI_ERROR_DEVICE_REMOVED &&
           result != DXGI_ERROR_DEVICE_RESET;
  }

private:
  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> context_;
  ComPtr<IDXGISwapChain> swap_chain_;
  ComPtr<ID3D11RenderTargetView> target_;
};

// ImGui itself and its connection to the window
class imgui_scope {
public:
  explicit imgui_scope(const HWND window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    configure_imgui();
    if (!ImGui_ImplWin32_Init(window)) {
      ImGui::DestroyContext();
      throw std::runtime_error("Failed to set up the launcher window");
    }
  }
  ~imgui_scope() {
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
  }
  imgui_scope(const imgui_scope &) = delete;
  imgui_scope &operator=(const imgui_scope &) = delete;
};

// ImGui's connection to Direct3D
class imgui_renderer {
public:
  explicit imgui_renderer(const graphics &output) {
    if (!ImGui_ImplDX11_Init(output.device(), output.context())) {
      throw std::runtime_error("Failed to set up the launcher window");
    }
  }
  ~imgui_renderer() { ImGui_ImplDX11_Shutdown(); }
  imgui_renderer(const imgui_renderer &) = delete;
  imgui_renderer &operator=(const imgui_renderer &) = delete;
};

// Everything that is lost together with the graphics card
struct renderer {
  explicit renderer(const HWND window) : output(window), imgui(output) {}

  graphics output;
  imgui_renderer imgui;
};

fonts load_fonts() {
  std::filesystem::path folder;
  PWSTR path = nullptr;
  // Asks Windows instead of assuming C:\Windows, or trusting an environment
  // variable that anyone starting this program can set
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Fonts, 0, nullptr, &path))) {
    folder = path;
  }
  CoTaskMemFree(path);

  ImFontAtlas *const atlas = ImGui::GetIO().Fonts;
  const auto load = [&](const wchar_t *name) -> ImFont * {
    std::error_code error;
    const std::filesystem::path file = folder / name;
    if (folder.empty() || !std::filesystem::is_regular_file(file, error)) {
      return nullptr;
    }
    return atlas->AddFontFromFileTTF(to_utf8(file).c_str());
  };
  fonts result;
  result.regular = load(L"consola.ttf");
  if (result.regular == nullptr) {
    result.regular = atlas->AddFontDefaultVector();
  }
  result.bold = load(L"consolab.ttf");
  if (result.bold == nullptr) {
    result.bold = result.regular;
  }
  return result;
}

class launcher_window {
public:
  launcher_window(view_state &state, const window_callbacks &callbacks)
      : state_(state), callbacks_(callbacks),
        window_(utils::nt::library::get_by_address(window_procedure),
                window_procedure),
        imgui_(window_.get()), fonts_(load_fonts()),
        previews_(game::get_appdata_path() / "cache" / "mod_previews") {
    // From here on the window's messages reach this object
    SetWindowLongPtrW(window_.get(), GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(this));
    place_on_monitor(MonitorFromWindow(window_.get(), MONITOR_DEFAULTTONEAREST),
                     nullptr);
    // After the final size is set, so the image buffers have it from the start
    renderer_.emplace(window_.get());
  }
  // Runs before the members are released, so that no message that arrives in
  // the meantime reaches a half-released object
  ~launcher_window() { SetWindowLongPtrW(window_.get(), GWLP_USERDATA, 0); }
  launcher_window(const launcher_window &) = delete;
  launcher_window &operator=(const launcher_window &) = delete;

  bool run() {
    ShowWindow(window_.get(), SW_SHOW);
    SetForegroundWindow(window_.get());
    request_frames();

    MSG message{};
    while (!finished_ && GetMessageW(&message, nullptr, 0, 0) > 0) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
      // Now no Windows callback is running, so exceptions may pass
      if (error_) {
        std::rethrow_exception(error_);
      }
      handle_result();
    }
    return start_game_;
  }

private:
  view_state &state_;
  const window_callbacks &callbacks_;
  com_scope com_;
  window_handle window_;
  imgui_scope imgui_;
  fonts fonts_;
  std::optional<renderer> renderer_;
  preview_loader previews_;

  float scale_ = 1;
  int32_t frames_left_ = 0;
  bool drawing_ = false;
  bool finished_ = false;
  bool start_game_ = false;
  view_result result_;
  std::exception_ptr error_;

  void request_frames() {
    frames_left_ = FRAMES_AFTER_INPUT;
    InvalidateRect(window_.get(), nullptr, FALSE);
  }

  // What the user asked for in the last frame or with Escape. Not done while
  // drawing, because a message box runs its own message loop.
  void handle_result() {
    const view_result result = std::exchange(result_, {});
    if (result.look_changed) {
      callbacks_.look_changed();
    }
    if (result.exit) {
      finished_ = true;
    } else if (result.launch) {
      const launch_result launched = callbacks_.launch(window_.get());
      start_game_ = launched == launch_result::start_game;
      finished_ = launched != launch_result::stay_open;
      request_frames();
    } else if (result.minimize) {
      ShowWindow(window_.get(), SW_MINIMIZE);
    }
  }

  // Centers the window on the monitor, or moves it to `position`, with a size
  // that suits the monitor's scaling and fits beside the taskbar
  void place_on_monitor(const HMONITOR monitor, const POINT *position) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
      return;
    }
    const RECT &area = info.rcWork;
    const window_size size =
        fit_window(ImGui_ImplWin32_GetDpiScaleForHwnd(window_.get()),
                   static_cast<int32_t>(area.right - area.left),
                   static_cast<int32_t>(area.bottom - area.top));
    scale_ = size.scale;
    POINT target{(area.left + area.right - size.width) / 2,
                 (area.top + area.bottom - size.height) / 2};
    if (position != nullptr) {
      target = *position;
    }
    SetWindowPos(window_.get(), nullptr, target.x, target.y, size.width,
                 size.height, SWP_NOZORDER | SWP_NOACTIVATE);
    round_corners(size);
    // The textures were scaled for the old size
    previews_.clear();
    request_frames();
  }

  void round_corners(const window_size &size) const {
    // Windows 11 rounds them itself. Before that, cut them off.
    const DWM_WINDOW_CORNER_PREFERENCE preference = DWMWCP_ROUND;
    if (FAILED(DwmSetWindowAttribute(window_.get(),
                                     DWMWA_WINDOW_CORNER_PREFERENCE,
                                     &preference, sizeof(preference)))) {
      const auto corner = static_cast<int32_t>(CORNER_SIZE * size.scale);
      // The window owns the region from here on
      SetWindowRgn(window_.get(),
                   CreateRoundRectRgn(0, 0, size.width + 1, size.height + 1,
                                      corner, corner),
                   TRUE);
    }
  }

  void draw() {
    ValidateRect(window_.get(), nullptr);
    // A message box can ask for a frame while this one isn't done
    if (drawing_ || !renderer_ || IsIconic(window_.get())) {
      return;
    }
    drawing_ = true;
    const auto _ = gsl_lite::finally([this] { drawing_ = false; });

    const image_size preview_area{
        static_cast<uint32_t>(std::ceil(PREVIEW_AREA.x * scale_)),
        static_cast<uint32_t>(std::ceil(PREVIEW_AREA.y * scale_))};
    if (previews_.load_next(renderer_->output.device(), preview_area)) {
      frames_left_ = FRAMES_AFTER_INPUT;
    }

    renderer_->output.begin();
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    const view_result result =
        draw_view(state_, fonts_, scale_, [this](const size_t item) {
          return previews_.find(item, state_.items[item].preview_id);
        });
    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    result_.launch |= result.launch;
    result_.exit |= result.exit;
    result_.minimize |= result.minimize;
    result_.look_changed |= result.look_changed;

    if (!renderer_->output.present()) {
      // Start again with a new device. If there is none, this throws.
      previews_.clear();
      renderer_.reset();
      renderer_.emplace(window_.get());
      frames_left_ = FRAMES_AFTER_INPUT;
    }
    if (--frames_left_ > 0) {
      InvalidateRect(window_.get(), nullptr, FALSE);
    }
  }

  [[nodiscard]] LRESULT hit_test(const LPARAM lparam) const {
    // Signed, because a monitor can be left of or above the main one
    POINT point{static_cast<int16_t>(LOWORD(lparam)),
                static_cast<int16_t>(HIWORD(lparam))};
    ScreenToClient(window_.get(), &point);
    return is_drag_area(static_cast<float>(point.x) / scale_,
                        static_cast<float>(point.y) / scale_)
               ? HTCAPTION
               : HTCLIENT;
  }

  LRESULT handle_message(const UINT message, const WPARAM wparam,
                         const LPARAM lparam) {
    const HWND window = window_.get();
    switch (message) {
    case WM_PAINT:
      draw();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_CLOSE:
      result_.exit = true;
      return 0;
    case WM_NCHITTEST:
      return hit_test(lparam);
    case WM_SYSCOMMAND:
      // Alt would open a menu this window doesn't have, and wait for it
      if ((wparam & 0xFFF0) == SC_KEYMENU) {
        return 0;
      }
      break;
    case WM_KEYDOWN:
      if (wparam == VK_RETURN || wparam == VK_ESCAPE) {
        // The previous-state bit is set while a key is held down, for example
        // since the user opened the launcher with it
        if ((HIWORD(lparam) & KF_REPEAT) == 0) {
          if (wparam == VK_ESCAPE) {
            result_.exit = true;
          } else {
            ImGuiIO &io = ImGui::GetIO();
            io.AddKeyEvent(LAUNCH_KEY, true);
            io.AddKeyEvent(LAUNCH_KEY, false);
            request_frames();
          }
        }
        return 0;
      }
      break;
    case WM_SIZE:
      if (wparam != SIZE_MINIMIZED && renderer_) {
        renderer_->output.resize();
        request_frames();
      }
      return 0;
    case WM_DPICHANGED: {
      const RECT &suggested = *reinterpret_cast<const RECT *>(lparam);
      const POINT position{suggested.left, suggested.top};
      place_on_monitor(MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST),
                       &position);
      return 0;
    }
    case WM_DISPLAYCHANGE:
      place_on_monitor(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST),
                       nullptr);
      break;
    default:
      break;
    }

    if ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
        (message >= WM_KEYFIRST && message <= WM_KEYLAST) ||
        message == WM_MOUSELEAVE || message == WM_NCMOUSEMOVE ||
        message == WM_SETFOCUS || message == WM_KILLFOCUS) {
      request_frames();
    }
    if (const LRESULT result =
            ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) {
      return result;
    }
    return DefWindowProcW(window, message, wparam, lparam);
  }

  static LRESULT CALLBACK window_procedure(const HWND window,
                                           const UINT message,
                                           const WPARAM wparam,
                                           const LPARAM lparam) {
    launcher_window *const self = reinterpret_cast<launcher_window *>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self != nullptr && !self->error_) {
      // An exception must not leave a function that Windows calls. Keep it for
      // run(), which can pass it on safely.
      try {
        return self->handle_message(message, wparam, lparam);
      } catch (...) {
        self->error_ = std::current_exception();
        // Wakes the message loop
        PostMessageW(window, WM_NULL, 0, 0);
      }
    }
    return DefWindowProcW(window, message, wparam, lparam);
  }
};
} // namespace

bool show_window(view_state &state, const window_callbacks &callbacks) {
  return launcher_window(state, callbacks).run();
}
} // namespace launcher
