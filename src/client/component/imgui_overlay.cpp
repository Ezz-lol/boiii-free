#include <std_include.hpp>

#include "scheduler.hpp"
#include <loader/component_loader.hpp>

#include "gpu.hpp"
#include "imgui_overlay.hpp"

#include <utils/concurrency.hpp>
#include <utils/hook.hpp>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

// Declared in imgui_impl_win32.cpp but guarded by #if 0 in the header
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                              WPARAM wParam, LPARAM lParam);

namespace imgui_overlay {
namespace {
utils::hook::detour present_hook{};
bool imgui_initialized{false};
HWND game_hwnd{nullptr};
WNDPROC original_wndproc{nullptr};

// Confirmation dialog state
struct confirm_state {
  bool active{false};
  std::string title;
  std::string message;
  std::function<void()> on_yes;
  std::function<void()> on_no;
};
utils::concurrency::container<confirm_state> confirm_{};

// Forward declaration
LRESULT CALLBACK wndproc_stub(HWND hwnd, UINT msg, WPARAM wparam,
                              LPARAM lparam);

void apply_cod_theme() {
  auto &style = ImGui::GetStyle();

  // Rounding & spacing
  style.WindowRounding = 4.0f;
  style.FrameRounding = 3.0f;
  style.GrabRounding = 2.0f;
  style.WindowPadding = ImVec2(16.f, 12.f);
  style.FramePadding = ImVec2(8.f, 5.f);
  style.ItemSpacing = ImVec2(10.f, 8.f);
  style.WindowBorderSize = 1.0f;
  style.FrameBorderSize = 0.0f;
  style.WindowTitleAlign = ImVec2(0.5f, 0.5f);

  // BO3-inspired orange palette
  constexpr auto orange_hi = ImVec4(0.91f, 0.46f, 0.07f, 1.00f); // #E87512
  constexpr auto orange_mid = ImVec4(0.80f, 0.40f, 0.05f, 1.00f);
  constexpr auto orange_lo = ImVec4(0.65f, 0.32f, 0.04f, 1.00f);
  constexpr auto orange_dim = ImVec4(0.40f, 0.20f, 0.03f, 1.00f);

  constexpr auto bg_dark = ImVec4(0.06f, 0.06f, 0.07f, 0.94f);
  constexpr auto bg_panel = ImVec4(0.09f, 0.09f, 0.10f, 1.00f);
  constexpr auto bg_frame = ImVec4(0.12f, 0.12f, 0.14f, 1.00f);
  constexpr auto border_col = ImVec4(0.30f, 0.18f, 0.06f, 0.60f);

  constexpr auto text_main = ImVec4(0.93f, 0.93f, 0.93f, 1.00f);
  constexpr auto text_dim = ImVec4(0.55f, 0.55f, 0.55f, 1.00f);

  auto *c = style.Colors;

  // Backgrounds
  c[ImGuiCol_WindowBg] = bg_dark;
  c[ImGuiCol_PopupBg] = bg_panel;
  c[ImGuiCol_ChildBg] = ImVec4(0.f, 0.f, 0.f, 0.f);

  // Title bar
  c[ImGuiCol_TitleBg] = ImVec4(0.10f, 0.08f, 0.06f, 1.00f);
  c[ImGuiCol_TitleBgActive] = ImVec4(0.18f, 0.12f, 0.05f, 1.00f);
  c[ImGuiCol_TitleBgCollapsed] = ImVec4(0.06f, 0.06f, 0.06f, 0.80f);

  // Borders
  c[ImGuiCol_Border] = border_col;
  c[ImGuiCol_BorderShadow] = ImVec4(0.f, 0.f, 0.f, 0.f);

  // Text
  c[ImGuiCol_Text] = text_main;
  c[ImGuiCol_TextDisabled] = text_dim;

  // Frames (input boxes, progress bar bg)
  c[ImGuiCol_FrameBg] = bg_frame;
  c[ImGuiCol_FrameBgHovered] = ImVec4(0.16f, 0.14f, 0.12f, 1.00f);
  c[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.16f, 0.10f, 1.00f);

  // Buttons
  c[ImGuiCol_Button] = orange_lo;
  c[ImGuiCol_ButtonHovered] = orange_mid;
  c[ImGuiCol_ButtonActive] = orange_hi;

  // Headers (collapsing, selectable)
  c[ImGuiCol_Header] = orange_dim;
  c[ImGuiCol_HeaderHovered] = orange_lo;
  c[ImGuiCol_HeaderActive] = orange_mid;

  // Scroll bar
  c[ImGuiCol_ScrollbarBg] = ImVec4(0.05f, 0.05f, 0.05f, 0.60f);
  c[ImGuiCol_ScrollbarGrab] = orange_dim;
  c[ImGuiCol_ScrollbarGrabHovered] = orange_lo;
  c[ImGuiCol_ScrollbarGrabActive] = orange_mid;

  // Separator
  c[ImGuiCol_Separator] = ImVec4(0.30f, 0.20f, 0.08f, 0.50f);
  c[ImGuiCol_SeparatorHovered] = orange_lo;
  c[ImGuiCol_SeparatorActive] = orange_mid;

  // Check / slider
  c[ImGuiCol_CheckMark] = orange_hi;
  c[ImGuiCol_SliderGrab] = orange_mid;
  c[ImGuiCol_SliderGrabActive] = orange_hi;

  // Progress bar fill uses PlotHistogram
  c[ImGuiCol_PlotHistogram] = orange_hi;
  c[ImGuiCol_PlotHistogramHovered] = ImVec4(1.00f, 0.55f, 0.10f, 1.00f);

  // Resize grip
  c[ImGuiCol_ResizeGrip] = orange_dim;
  c[ImGuiCol_ResizeGripHovered] = orange_lo;
  c[ImGuiCol_ResizeGripActive] = orange_mid;

  // Tabs (override default blue)
  c[ImGuiCol_Tab] = ImVec4(0.14f, 0.11f, 0.08f, 1.00f);
  c[ImGuiCol_TabHovered] = orange_mid;
  c[ImGuiCol_TabSelected] = orange_lo;
  c[ImGuiCol_TabDimmed] = ImVec4(0.10f, 0.08f, 0.06f, 1.00f);
  c[ImGuiCol_TabDimmedSelected] = ImVec4(0.16f, 0.12f, 0.08f, 1.00f);

  // Nav / selection highlight
  c[ImGuiCol_NavHighlight] = orange_hi;
  c[ImGuiCol_NavWindowingHighlight] = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
  c[ImGuiCol_NavWindowingDimBg] = ImVec4(0.80f, 0.80f, 0.80f, 0.20f);

  // Modal dim
  c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.55f);

  // Plot lines
  c[ImGuiCol_PlotLines] = orange_mid;
  c[ImGuiCol_PlotLinesHovered] = orange_hi;

  // Drag/drop target
  c[ImGuiCol_DragDropTarget] = orange_hi;
  c[ImGuiCol_TextSelectedBg] = ImVec4(0.91f, 0.46f, 0.07f, 0.35f);
}

void render_confirmation() {
  const auto cstate = confirm_.copy();
  if (!cstate.active)
    return;

  const auto &io = ImGui::GetIO();
  if (io.DisplaySize.x <= 0.f || io.DisplaySize.y <= 0.f)
    return;

  ImGui::SetNextWindowPos(
      ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
      ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(560.f, 0.f), ImGuiCond_Always);

  constexpr ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
      ImGuiWindowFlags_AlwaysAutoResize;

  if (!ImGui::Begin(cstate.title.c_str(), nullptr, flags)) {
    ImGui::End();
    return;
  }

  ImGui::TextWrapped("%s", cstate.message.c_str());
  ImGui::Spacing();
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  ImGui::Spacing();

  const float button_width =
      (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) *
      0.5f;
  const float btn_h = 32.f;

  // Yes — bright orange (action)
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.43f, 0.06f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        ImVec4(0.95f, 0.52f, 0.10f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        ImVec4(0.70f, 0.35f, 0.04f, 1.f));
  if (ImGui::Button("Yes", ImVec2(button_width, btn_h))) {
    const auto cb = cstate.on_yes;
    confirm_.access([](confirm_state &s) { s = {}; });
    if (cb)
      cb();
  }
  ImGui::PopStyleColor(3);

  ImGui::SameLine();

  // No — muted dark gray (dismiss)
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.22f, 0.24f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        ImVec4(0.32f, 0.32f, 0.34f, 1.f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        ImVec4(0.16f, 0.16f, 0.18f, 1.f));
  if (ImGui::Button("No", ImVec2(button_width, btn_h))) {
    const auto no_cb = cstate.on_no;
    confirm_.access([](confirm_state &s) { s = {}; });
    if (no_cb)
      no_cb();
  }
  ImGui::PopStyleColor(3);

  ImGui::End();
}

LRESULT CALLBACK wndproc_stub(HWND hwnd, UINT msg, WPARAM wparam,
                              LPARAM lparam) {
  if (imgui_initialized) {
    if (confirmation_active()) {
      if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) {
        return TRUE;
      }
    }
  }
  return CallWindowProcA(original_wndproc, hwnd, msg, wparam, lparam);
}

HRESULT __stdcall present_stub(IDXGISwapChain *swap_chain, UINT sync_interval,
                               UINT flags) {
  if (!imgui_initialized) {
    ID3D11Device *device = nullptr;
    if (SUCCEEDED(swap_chain->GetDevice(IID_PPV_ARGS(&device)))) {
      ID3D11DeviceContext *context = nullptr;
      device->GetImmediateContext(&context);
      gpu::check_device(device);

      DXGI_SWAP_CHAIN_DESC desc{};
      swap_chain->GetDesc(&desc);

      ImGui::CreateContext();
      ImGui::GetIO().IniFilename = nullptr;
      ImGui::GetIO().LogFilename = nullptr;
      ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

      apply_cod_theme();

      ImGui_ImplWin32_Init(desc.OutputWindow);
      ImGui_ImplDX11_Init(device, context);

      // Hook WndProc so mouse/keyboard reach ImGui (needed for the buttons)
      game_hwnd = desc.OutputWindow;
      original_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(
          game_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(wndproc_stub)));

      device->Release();
      context->Release();
      imgui_initialized = true;
    }
  }

  if (imgui_initialized) {
    // Ensure DisplaySize is always correct by reading from the swap chain
    DXGI_SWAP_CHAIN_DESC sc_desc{};
    if (SUCCEEDED(swap_chain->GetDesc(&sc_desc))) {
      ImGui::GetIO().DisplaySize =
          ImVec2(static_cast<float>(sc_desc.BufferDesc.Width),
                 static_cast<float>(sc_desc.BufferDesc.Height));
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    render_confirmation();
    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
  }

  return present_hook.invoke<HRESULT>(swap_chain, sync_interval, flags);
}

void setup_present_hook() {
  // Create a tiny invisible window just for vtable theft —
  // GetDesktopWindow() is not a valid swap chain output.
  WNDCLASSEXA wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = DefWindowProcA;
  wc.hInstance = GetModuleHandleA(nullptr);
  wc.lpszClassName = "DX11Dummy_DO";
  RegisterClassExA(&wc);

  HWND dummy_hwnd =
      CreateWindowExA(0, wc.lpszClassName, nullptr, WS_OVERLAPPED, 0, 0, 1, 1,
                      nullptr, nullptr, wc.hInstance, nullptr);
  if (!dummy_hwnd) {
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    return;
  }

  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 1;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = dummy_hwnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;

  ID3D11Device *dummy_device = nullptr;
  ID3D11DeviceContext *dummy_context = nullptr;
  IDXGISwapChain *dummy_chain = nullptr;
  D3D_FEATURE_LEVEL fl{};

  const HRESULT hr = D3D11CreateDeviceAndSwapChain(
      nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
      &sd, &dummy_chain, &dummy_device, &fl, &dummy_context);

  DestroyWindow(dummy_hwnd);
  UnregisterClassA(wc.lpszClassName, wc.hInstance);

  if (FAILED(hr))
    return;

  // vtable index 8 = IDXGISwapChain::Present
  void **vtable = *reinterpret_cast<void ***>(dummy_chain);
  present_hook.create(vtable[8], present_stub);

  dummy_chain->Release();
  dummy_device->Release();
  dummy_context->Release();
}
} // namespace

void show_confirmation(const std::string &title, const std::string &message,
                       std::function<void()> on_yes,
                       std::function<void()> on_no) {
  std::function<void()> replaced{};
  confirm_.access([&](confirm_state &cstate) {
    if (cstate.active) {
      replaced = std::move(cstate.on_no);
    }
    cstate.active = true;
    cstate.title = title;
    cstate.message = message;
    cstate.on_yes = std::move(on_yes);
    cstate.on_no = std::move(on_no);
  });
  if (replaced) {
    replaced();
  }
}

bool confirmation_active() {
  return confirm_.access<bool>(
      [](const confirm_state &cstate) { return cstate.active; });
}

struct component final : client_component {
  DEFINE_COMPONENT_NAME("imgui_overlay");

  void post_unpack() override {
    scheduler::once(setup_present_hook, scheduler::pipeline::async);
  }

  void pre_destroy() override {
    if (imgui_initialized) {
      // Restore original WndProc before shutting down
      if (game_hwnd && original_wndproc)
        SetWindowLongPtrA(game_hwnd, GWLP_WNDPROC,
                          reinterpret_cast<LONG_PTR>(original_wndproc));

      imgui_initialized = false;
      present_hook.disable();

      ImGui_ImplDX11_Shutdown();
      ImGui_ImplWin32_Shutdown();
      ImGui::DestroyContext();
    }
  }
};
} // namespace imgui_overlay

REGISTER_COMPONENT(imgui_overlay::component)
