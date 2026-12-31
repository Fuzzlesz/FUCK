#include "FUCK-Host.h"
#include "FUCK-Man.h"

#include "Camera/Manager.h"
#include "Camera/Physics.h"

#include "Graphics.h"
#include "IconsFonts.h"
#include "Renderer.h"
#include "Styles.h"

#include "System/Freeze.h"
#include "System/Input.h"
#include "System/ModelRender.h"

#include <d3d11.h>

#include "ImGuiVRHelperClientSDK.h"

namespace ImGui::Renderer
{
	namespace
	{
		// VR overlay-helper clients. In SkyrimVR with the helper installed, FUCK draws to two flat in-scene panels:
		//  - g_vrHelper: exclusive focus, for the main menu and regular windows. The helper takes all wand/controller
		//    input while it's shown, and only shows it while it's focused.
		//  - g_vrHelperHud: an always-on HUD layer for kPassInputToGame windows. Never focused, and never takes input,
		//    the same as a HUD element on flat.
		// Without the helper both stay unconnected and everything draws as normal.
		ImGuiVRHelperPluginAPI::Client g_vrHelper;
		ImGuiVRHelperPluginAPI::Client g_vrHelperHud;
	}

	static std::atomic<bool>       s_renderedThisFrame{ false };
	static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

	void ConnectVRHelper()
	{
		if (g_vrHelper.Connect(Version::PROJECT.data(), Version::NAME.data(),
				ImGuiVRHelperPluginAPI::kClientFlag_RendersOnFocus)) {
			logger::info("ImGuiVRHelper: connected as VR overlay client");
		} else {
			logger::info("ImGuiVRHelper not present; menu stays on the flat draw");
		}

		// Loads the same fonts, icons, and style into RenderHud's private context, so windows look the same on either panel
		g_vrHelperHud.SetHudStyleCallback([]() {
			MANAGER(IconFont)->LoadIcons();
			MANAGER(IconFont)->ReloadFonts();
			Styles::GetSingleton()->LoadStyles();
		});
		if (g_vrHelperHud.Connect("FUCK-HUD", Version::NAME.data(), ImGuiVRHelperPluginAPI::kClientFlag_HUDMode)) {
			logger::info("ImGuiVRHelper: connected as VR HUD client");
		}
	}

	bool IsVRHelperConnected()
	{
		return g_vrHelper.IsConnected();
	}

	float GetResolutionScale()
	{
		// The helper's panel has a fixed size (set by ApplyPanelDisplaySize), unrelated to the HMD's resolution. Scaling by
		// GetScreenSize() here made everything too big and pushed edge chrome (e.g. the close button) off the panel
		if (g_vrHelper.IsConnected()) {
			return 1.0f;
		}
		const auto height = RE::BSGraphics::Renderer::GetScreenSize().height;
		return DisplayTweaks::borderlessUpscale ? DisplayTweaks::resolutionScale : static_cast<float>(height) / 1080.0f;
	}

	void LoadSettings(const CSimpleIniA& a_ini)
	{
		DisplayTweaks::resolutionScale   = static_cast<float>(a_ini.GetDoubleValue("Render", "ResolutionScale", static_cast<double>(DisplayTweaks::resolutionScale)));
		DisplayTweaks::borderlessUpscale = a_ini.GetBoolValue("Render", "BorderlessUpscale", DisplayTweaks::borderlessUpscale);
	}

	// ==================================================
	// HELPER
	// ==================================================

	static void UpdateTextInputState()
	{
		static bool lastWantTextInput = false;

		const bool wantTextInput = GetIO().WantTextInput;
		if (lastWantTextInput != wantTextInput) {
			if (const auto controlMap = RE::ControlMap::GetSingleton()) {
				controlMap->AllowTextInput(wantTextInput);
				lastWantTextInput = wantTextInput;
			}
		}
	}

	// Draws kPassInputToGame windows to the always-on VR HUD panel. Does nothing on flat, where Draw() handles them
	void DrawHud();

	void Draw()
	{
		if (!initialized.load()) {
			return;
		}
		std::scoped_lock lock(frameLock);

		Styles::GetSingleton()->OnStyleRefresh();
		IconFont::Manager::GetSingleton()->ProcessPendingReload();

		// Before the UI is drawn onto the frame, so captures leave it out
		if (const auto renderer = RE::BSGraphics::Renderer::GetSingleton()) {
			const auto device  = reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder);
			const auto context = reinterpret_cast<ID3D11DeviceContext*>(renderer->GetRuntimeData().context);
			Capture::OnFrame(device, context);
			::ModelRender::OnFrame(device, context);
		}

		const auto manager = FUCKMan::GetSingleton();

		// Sync the menu's open state with the helper, as its own combos can open or close us, and pass the wand to ImGui before NewFrame.
		// Update() also handles the VR keyboard as of client SDK 1.6+. Not for kPassInputToGame windows, as those use the HUD pass below
		if (g_vrHelper.IsConnected()) {
			bool menuOpen = manager->ShouldRenderExclusive();
			g_vrHelper.Update(menuOpen);
			if (menuOpen != manager->ShouldRenderExclusive()) {
				menuOpen ? manager->Open() : manager->Close();
			}
		}

		ImGui_ImplDX11_NewFrame();
		SKSE::ImGui_ImplSkyrim_NewFrame();
		// The canvas has to match the VR panel's exact pixel size (see ApplyPanelDisplaySize). Checked each frame, as the panel can be resized
		if (g_vrHelper.IsConnected()) {
			g_vrHelper.ApplyPanelDisplaySize();
		}
		NewFrame();
		{
			// disable windowing
			GImGui->NavWindowingTarget = nullptr;

			// The d-pad only moves within the focused window, so if that closes, focus the top one that's left
			if ((GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) && MANAGER(Input)->IsInputGamepad()) {
				ImGuiContext& g = *GImGui;
				if (!g.NavWindow || !g.NavWindow->WasActive) {
					for (int i = g.WindowsFocusOrder.Size - 1; i >= 0; --i) {
						ImGuiWindow* window = g.WindowsFocusOrder[i];
						if (window->WasActive && !window->Hidden &&
							!(window->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup | ImGuiWindowFlags_NoNavFocus))) {
							FocusWindow(window);
							break;
						}
					}
				}
			}

			MANAGER(Camera)->OnFrame();
			MANAGER(Freeze)->OnFrame();
			Physics::OnFrame();

			UpdateTextInputState();

			// Flat only has the one pass, so kPassInputToGame windows are drawn here too
			if (!g_vrHelper.IsConnected() ? manager->ShouldRender() : manager->ShouldRenderExclusive()) {
				manager->Draw(false);
			}
		}
		EndFrame();
		Render();
		manager->DrawClosingWindows(GetDrawData());
		// With the helper connected, only draw to its panel, never both, or a second sheared copy ends up on VR's curved HUD
		g_vrHelper.RenderFrame();

		DrawHud();
		FUCK::Host::ReleaseLetGoImages();
	}

	void DrawHud()
	{
		if (!g_vrHelperHud.IsConnected()) {
			return;
		}

		const auto renderer = RE::BSGraphics::Renderer::GetSingleton();
		if (!renderer) {
			return;
		}

		const auto manager = FUCKMan::GetSingleton();
		auto*      device  = reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder);
		auto*      context = reinterpret_cast<ID3D11DeviceContext*>(renderer->GetRuntimeData().context);

		// RenderHud has its own context and DX11 backend, and clears the panel when nothing's drawn, so it's safe to call every frame
		g_vrHelperHud.RenderHud(device, context, ImVec2(1920.0f, 1080.0f), [manager]() {
			if (manager->ShouldRenderPassthrough()) {
				manager->Draw(true);
			}
		});
	}

	// ==================================================
	// HOOKS
	// ==================================================

	struct WndProc
	{
		static LRESULT thunk(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
		{
			if (uMsg == WM_KILLFOCUS) {
				// Clear ImGui's internal key buffer
				auto& io = GetIO();
				io.ClearInputKeys();

				// Clear our Input Manager's stuck keys
				if (initialized.load()) {
					Input::Manager::GetSingleton()->ClearState();
				}
			}

			// Make sure the next WndProc in the chain is still valid before calling it
			if (func) {
				MEMORY_BASIC_INFORMATION mbi;
				if (VirtualQuery(reinterpret_cast<LPCVOID>(func), &mbi, sizeof(mbi))) {
					if (mbi.State == MEM_COMMIT &&
						(mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
						// Use CallWindowProc for proper subclass chaining
						return CallWindowProc(func, hWnd, uMsg, wParam, lParam);
					}
				}

				static bool s_LoggedCorruption = false;
				if (!s_LoggedCorruption) {
					logger::critical("WndProc chain corruption detected! Falling back to DefWindowProc.");
					s_LoggedCorruption = true;
				}
			}

			// If func is null or points to dead memory, fall back to the OS default
			return DefWindowProc(hWnd, uMsg, wParam, lParam);
		}
		static inline WNDPROC func;
	};

	// PostDisplay for every other menu, hooked per class as each one first opens. If neither the HUD nor cursor menu is
	// drawing (e.g. using a controller in RaceMenu), draw after the last menu that drew last frame. That's the menus' own
	// target, so Community Shaders converts it for HDR too
	namespace MenuHooks
	{
		struct Hooked
		{
			std::uintptr_t* vtable;
			std::uintptr_t  original;
		};

		static std::array<Hooked, 128>  s_hooked;
		static std::atomic<std::size_t> s_hookedCount{ 0 };
		static RE::IMenu*               s_lastCaller = nullptr;
		static RE::IMenu*               s_drawAfter  = nullptr;

		void Thunk(RE::IMenu* a_menu)
		{
			// 'tm' hides the menus, so the HUD or Present draws instead
			const auto ui    = RE::UI::GetSingleton();
			const bool shown = ui && ui->IsShowingMenus();

			// Keep the console above the UI. If nothing lower drew, draw just beneath it
			const auto        vtable    = *reinterpret_cast<std::uintptr_t**>(a_menu);
			static const auto console   = REL::Relocation<std::uintptr_t>{ RE::Console::VTABLE[0] }.address();
			const bool        isConsole = reinterpret_cast<std::uintptr_t>(vtable) == console;
			if (isConsole && shown && !s_renderedThisFrame.exchange(true)) {
				Draw();
			}

			const auto count = s_hookedCount.load(std::memory_order_acquire);
			for (std::size_t i = 0; i < count; ++i) {
				if (s_hooked[i].vtable == vtable) {
					reinterpret_cast<void (*)(RE::IMenu*)>(s_hooked[i].original)(a_menu);
					break;
				}
			}

			if (isConsole) {
				return;
			}
			s_lastCaller = a_menu;
			if (a_menu == s_drawAfter && shown && !s_renderedThisFrame.exchange(true)) {
				Draw();
			}
		}

		// Hooks PostDisplay once per menu class. Never hook the same class twice, as Thunk calls the original it saved first, which would
		// cut out any plugin that hooked it after us. Skyrim Load Progress does this with MistMenu, to hide the load screen
		void Scan()
		{
			const auto ui = RE::UI::GetSingleton();
			if (!ui) {
				return;
			}
			const auto hud    = REL::Relocation<std::uintptr_t>{ RE::HUDMenu::VTABLE[0] }.address();
			const auto cursor = REL::Relocation<std::uintptr_t>{ RE::CursorMenu::VTABLE[0] }.address();
			for (auto& menu : ui->menuStack) {
				if (!menu) {
					continue;
				}
				const auto vtable  = *reinterpret_cast<std::uintptr_t**>(menu.get());
				const auto address = reinterpret_cast<std::uintptr_t>(vtable);
				const auto count   = s_hookedCount.load(std::memory_order_relaxed);
				if (address == hud || address == cursor || vtable[6] == reinterpret_cast<std::uintptr_t>(&Thunk) ||
					std::any_of(s_hooked.begin(), s_hooked.begin() + count, [&](const Hooked& a_hooked) { return a_hooked.vtable == vtable; })) {
					continue;
				}
				if (count >= s_hooked.size()) {
					return;
				}
				s_hooked[count] = { vtable, vtable[6] };
				s_hookedCount.store(count + 1, std::memory_order_release);

				DWORD oldProtect;
				VirtualProtect(&vtable[6], sizeof(std::uintptr_t), PAGE_EXECUTE_READWRITE, &oldProtect);
				vtable[6] = reinterpret_cast<std::uintptr_t>(&Thunk);
				VirtualProtect(&vtable[6], sizeof(std::uintptr_t), oldProtect, &oldProtect);
			}
		}
	}

	using Present_t                  = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
	static Present_t OriginalPresent = nullptr;

	HRESULT WINAPI Present_Hook(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags)
	{
		MenuHooks::Scan();

		// Fallback for frames no menu drew (e.g. when 'tm' is used to hide menus)
		if (!s_renderedThisFrame.exchange(false)) {
			const auto renderer = RE::BSGraphics::Renderer::GetSingleton();
			auto       device   = reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder);
			auto       context  = reinterpret_cast<ID3D11DeviceContext*>(renderer->GetRuntimeData().context);

			// Cache render target view
			if (!g_mainRenderTargetView) {
				ID3D11Texture2D* pBackBuffer = nullptr;
				if (SUCCEEDED(pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<LPVOID*>(&pBackBuffer)))) {
					device->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
					pBackBuffer->Release();
				}
			}

			if (g_mainRenderTargetView) {
				// Save pipeline state. ClearState drops the viewports too, and overlays drawn after us at Present can throw without one
				ID3D11RenderTargetView* pOldRTV = nullptr;
				ID3D11DepthStencilView* pOldDSV = nullptr;
				context->OMGetRenderTargets(1, &pOldRTV, &pOldDSV);
				D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
				UINT           viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
				context->RSGetViewports(&viewportCount, viewports);

				// Clear anything still bound, as ImGui restores what it finds and it may be freed. With ENB or ReShade, that crashed on 'tm'
				context->ClearState();

				context->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);

				Draw();

				// Restore pipeline state
				context->OMSetRenderTargets(1, &pOldRTV, pOldDSV);
				context->RSSetViewports(viewportCount, viewports);
				if (pOldRTV) {
					pOldRTV->Release();
				}
				if (pOldDSV) {
					pOldDSV->Release();
				}
			}
		}

		MenuHooks::s_drawAfter = std::exchange(MenuHooks::s_lastCaller, nullptr);
		return OriginalPresent(pSwapChain, SyncInterval, Flags);
	}

	using ResizeBuffers_t                        = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
	static ResizeBuffers_t OriginalResizeBuffers = nullptr;

	HRESULT WINAPI ResizeBuffers_Hook(IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags)
	{
		// Release cached RTV to allow swap chain resizing
		if (g_mainRenderTargetView) {
			g_mainRenderTargetView->Release();
			g_mainRenderTargetView = nullptr;
		}
		return OriginalResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
	}

	struct CreateD3DAndSwapChain
	{
		static void thunk()
		{
			func();

			if (const auto renderer = RE::BSGraphics::Renderer::GetSingleton()) {
				const auto swapChain = reinterpret_cast<IDXGISwapChain*>(renderer->GetRuntimeData().renderWindows[0].swapChain);
				if (!swapChain) {
					logger::error("Failed to find SwapChain.");
					return;
				}

				DXGI_SWAP_CHAIN_DESC desc{};
				if (FAILED(swapChain->GetDesc(std::addressof(desc)))) {
					logger::error("IDXGISwapChain::GetDesc failed.");
					return;
				}

				const auto device  = reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder);
				const auto context = reinterpret_cast<ID3D11DeviceContext*>(renderer->GetRuntimeData().context);

				logger::info("Initializing ImGui..."sv);

				CreateContext();

				auto& io       = GetIO();
				io.ConfigFlags = ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NoMouseCursorChange;
				io.IniFilename = nullptr;

				if (!SKSE::ImGui_ImplSkyrim_Init(desc.OutputWindow)) {
					logger::error("ImGui initialization failed (Skyrim platform).");
					return;
				}
				if (!ImGui_ImplDX11_Init(device, context)) {
					logger::error("ImGui initialization failed (DX11)."sv);
					return;
				}

				MANAGER(IconFont)->LoadIcons();
				MANAGER(IconFont)->ReloadFonts();

				auto styles = Styles::GetSingleton();
				styles->LoadStyles();

				auto* vtable          = *reinterpret_cast<std::uintptr_t**>(swapChain);
				OriginalPresent       = reinterpret_cast<Present_t>(vtable[8]);
				OriginalResizeBuffers = reinterpret_cast<ResizeBuffers_t>(vtable[13]);

				DWORD oldProtect;

				VirtualProtect(&vtable[8], sizeof(std::uintptr_t), PAGE_EXECUTE_READWRITE, &oldProtect);
				vtable[8] = reinterpret_cast<std::uintptr_t>(Present_Hook);
				VirtualProtect(&vtable[8], sizeof(std::uintptr_t), oldProtect, &oldProtect);

				VirtualProtect(&vtable[13], sizeof(std::uintptr_t), PAGE_EXECUTE_READWRITE, &oldProtect);
				vtable[13] = reinterpret_cast<std::uintptr_t>(ResizeBuffers_Hook);
				VirtualProtect(&vtable[13], sizeof(std::uintptr_t), oldProtect, &oldProtect);

				logger::info("ImGui initialized.");

				initialized.store(true);

				WndProc::func = reinterpret_cast<WNDPROC>(
					SetWindowLongPtrA(
						desc.OutputWindow,
						GWLP_WNDPROC,
						reinterpret_cast<LONG_PTR>(WndProc::thunk)));
				if (!WndProc::func) {
					logger::error("SetWindowLongPtrA failed.");
				}
			}
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	// --- Render Hooks ---

	// IMenu::PostDisplay (HUDMenu)
	struct HUDMenu_PostDisplay
	{
		static void thunk(RE::IMenu* a_menu)
		{
			// The CursorMenu draws ImGui if it's open, but it can't while 'tm' hides the menus
			const auto ui          = RE::UI::GetSingleton();
			const bool cursorDraws = ui && ui->IsShowingMenus() && ui->IsMenuOpen(RE::CursorMenu::MENU_NAME);
			if (ui && !cursorDraws && !s_renderedThisFrame.exchange(true)) {
				Draw();
			}

			func(a_menu);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline std::size_t                      idx{ 0x6 };
	};

	// IMenu::PostDisplay (CursorMenu)
	struct CursorMenu_PostDisplay
	{
		static void thunk(RE::IMenu* a_menu)
		{
			// Render beneath the software cursor during menu navigation
			if (!s_renderedThisFrame.exchange(true)) {
				Draw();
			}

			func(a_menu);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline std::size_t                      idx{ 0x6 };
	};

	void Install()
	{
		REL::Relocation<std::uintptr_t> target{ RELOCATION_ID(75595, 77226), REL::Relocate(0x9, 0x275) };
		stl::write_thunk_call<CreateD3DAndSwapChain>(target.address());

		stl::write_vfunc<RE::HUDMenu, HUDMenu_PostDisplay>();
		stl::write_vfunc<RE::CursorMenu, CursorMenu_PostDisplay>();
	}
}
