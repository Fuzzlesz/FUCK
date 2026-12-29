#include "FUCK-Host.h"
#include "FUCK-Man.h"

#include "Camera/Manager.h"

#include "ImGui/Graphics.h"
#include "ImGui/IconsFonts.h"
#include "System/ModelRender.h"
#include "ImGui/Overlays.h"
#include "ImGui/Renderer.h"
#include "ImGui/Styles.h"
#include "ImGui/Util.h"
#include "ImGui/Widgets.h"

#include "System/Favourites.h"
#include "System/Freeze.h"
#include "System/Hotkeys.h"
#include "System/ItemPreview.h"
#include "System/Obstructions.h"
#include "System/Input.h"
#include "System/Settings.h"
#include "System/Utils.h"

namespace FUCK::Host
{
	// ==================================================
	// Registration
	// ==================================================
	static void RegisterTool_Impl(ITool* t) { FUCKMan::GetSingleton()->RegisterTool(t); }
	static void RegisterWindow_Impl(IWindow* w) { FUCKMan::GetSingleton()->RegisterWindow(w); }
	static void UnregisterWindow_Impl(IWindow* w) { FUCKMan::GetSingleton()->UnregisterWindow(w); }

	// ==================================================
	// Display
	// ==================================================
	static float GetResolutionScale_Impl() { return ImGui::Renderer::GetResolutionScale(); }
	static float GetGlobalScale_Impl() { return ImGui::Renderer::GetResolutionScale() * FUCKMan::GetSingleton()->GetActiveScale(); }
	static float GetUserScale_Impl() { return FUCKMan::GetSingleton()->GetActiveScale(); }

	static void GetDisplaySize_Impl(float* x, float* y)
	{
		auto size = ImGui::GetIO().DisplaySize;
		if (x)
			*x = size.x;
		if (y)
			*y = size.y;
	}
	static void TranslateScaleformToScreen_Impl(float stageX, float stageY, float* screenX, float* screenY)
	{
		ImVec2 pos = ImGui::TranslateScaleformToScreen(stageX, stageY);
		if (screenX)
			*screenX = pos.x;
		if (screenY)
			*screenY = pos.y;
	}
	static ImFont* GetFont_Impl(FUCK::Font f)
	{
		auto mgr = IconFont::Manager::GetSingleton();
		switch (f) {
		case FUCK::Font::kLarge:
			return mgr->GetLargeFont();
		case FUCK::Font::kLight:
			return mgr->GetLightFont();
		case FUCK::Font::kBold:
			return mgr->GetBoldFont();
		case FUCK::Font::kGameIcons:
			return mgr->GetGameIconsFont();
		default:
			return mgr->GetRegularFont();
		}
	}
	static void PushFont_Impl(ImFont* f, float size)
	{
		// Use the combined Resolution + User scale
		float activeScale = GetGlobalScale_Impl();

		if (size <= 0.0f) {
			float defaultSize = f ? f->LegacySize : ImGui::GetStyle().FontSizeBase;
			ImGui::PushFont(f, defaultSize * activeScale);
		} else {
			// If the user explicitly defines a size via FUCK::PushFont,
			// they should use FUCK::UIScale() on their end. Pass it directly.
			ImGui::PushFont(f, size);
		}
	}
	static void PopFont_Impl() { ImGui::PopFont(); }
	static void SetWindowFontScale_Impl(float scale) { ImGui::SetWindowFontScale(scale); }

	static void SuspendRendering_Impl(bool suspend) { FUCKMan::GetSingleton()->SuspendRendering(suspend); }
	static void SetMenuOpen_Impl(bool open) { open ? FUCKMan::GetSingleton()->Open() : FUCKMan::GetSingleton()->Close(); }
	static bool IsMenuOpen_Impl() { return FUCKMan::GetSingleton()->IsOpen(); }

	// ==================================================
	// IO
	// ==================================================
	static float  GetDeltaTime_Impl() { return ImGui::GetIO().DeltaTime; }
	static double GetTime_Impl() { return ImGui::GetTime(); }

	static void GetMouseDelta_Impl(float* x, float* y)
	{
		auto d = ImGui::GetIO().MouseDelta;
		if (x)
			*x = d.x;
		if (y)
			*y = d.y;
	}
	static void GetMousePos_Impl(float* x, float* y)
	{
		auto p = ImGui::GetIO().MousePos;
		if (x)
			*x = p.x;
		if (y)
			*y = p.y;
	}
	static float GetMouseWheel_Impl() { return ImGui::GetIO().MouseWheel; }

	// ==================================================
	// Styling
	// ==================================================
	static void  PushStyleColor_Impl(ImGuiCol idx, const ImVec4& col) { ImGui::PushStyleColor(idx, col); }
	static void  PopStyleColor_Impl(int count) { ImGui::PopStyleColor(count); }
	static void  PushStyleVar_Impl(ImGuiStyleVar idx, float val) { ImGui::PushStyleVar(idx, val); }
	static void  PushStyleVarVec_Impl(ImGuiStyleVar idx, const ImVec2& val) { ImGui::PushStyleVar(idx, val); }
	static void  PopStyleVar_Impl(int count) { ImGui::PopStyleVar(count); }
	static float GetStyleVar_Impl(ImGuiStyleVar idx)
	{
		auto& style = ImGui::GetStyle();
		switch (idx) {
		case ImGuiStyleVar_Alpha:
			return style.Alpha;
		case ImGuiStyleVar_DisabledAlpha:
			return style.DisabledAlpha;
		case ImGuiStyleVar_WindowRounding:
			return style.WindowRounding;
		case ImGuiStyleVar_WindowBorderSize:
			return style.WindowBorderSize;
		case ImGuiStyleVar_ChildRounding:
			return style.ChildRounding;
		case ImGuiStyleVar_ChildBorderSize:
			return style.ChildBorderSize;
		case ImGuiStyleVar_PopupRounding:
			return style.PopupRounding;
		case ImGuiStyleVar_PopupBorderSize:
			return style.PopupBorderSize;
		case ImGuiStyleVar_FrameRounding:
			return style.FrameRounding;
		case ImGuiStyleVar_FrameBorderSize:
			return style.FrameBorderSize;
		case ImGuiStyleVar_IndentSpacing:
			return style.IndentSpacing;
		case ImGuiStyleVar_ScrollbarSize:
			return style.ScrollbarSize;
		case ImGuiStyleVar_ScrollbarRounding:
			return style.ScrollbarRounding;
		case ImGuiStyleVar_GrabMinSize:
			return style.GrabMinSize;
		case ImGuiStyleVar_GrabRounding:
			return style.GrabRounding;
		case ImGuiStyleVar_TabRounding:
			return style.TabRounding;
		default:
			return 0.0f;
		}
	}
	static void GetStyleVarVec_Impl(ImGuiStyleVar idx, float* x, float* y)
	{
		auto&  style = ImGui::GetStyle();
		ImVec2 val(0, 0);
		switch (idx) {
		case ImGuiStyleVar_WindowPadding:
			val = style.WindowPadding;
			break;
		case ImGuiStyleVar_WindowMinSize:
			val = style.WindowMinSize;
			break;
		case ImGuiStyleVar_WindowTitleAlign:
			val = style.WindowTitleAlign;
			break;
		case ImGuiStyleVar_FramePadding:
			val = style.FramePadding;
			break;
		case ImGuiStyleVar_ItemSpacing:
			val = style.ItemSpacing;
			break;
		case ImGuiStyleVar_ItemInnerSpacing:
			val = style.ItemInnerSpacing;
			break;
		case ImGuiStyleVar_CellPadding:
			val = style.CellPadding;
			break;
		case ImGuiStyleVar_ButtonTextAlign:
			val = style.ButtonTextAlign;
			break;
		case ImGuiStyleVar_SelectableTextAlign:
			val = style.SelectableTextAlign;
			break;
		case ImGuiStyleVar_SeparatorTextAlign:
			val = style.SeparatorTextAlign;
			break;
		case ImGuiStyleVar_SeparatorTextPadding:
			val = style.SeparatorTextPadding;
			break;
		default:
			break;
		}
		if (x)
			*x = val.x;
		if (y)
			*y = val.y;
	}
	static void GetStyleColorVec4_Impl(ImGuiCol idx, float* r, float* g, float* b, float* a)
	{
		const auto& col = ImGui::GetStyle().Colors[idx];
		if (r)
			*r = col.x;
		if (g)
			*g = col.y;
		if (b)
			*b = col.z;
		if (a)
			*a = col.w;
	}

	// ==================================================
	// Layout
	// ==================================================
	static void SetCursorPosX_Impl(float x) { ImGui::SetCursorPosX(x); }
	static void SetCursorPosY_Impl(float y) { ImGui::SetCursorPosY(y); }
	static void GetCursorPos_Impl(float* x, float* y)
	{
		ImVec2 p = ImGui::GetCursorPos();
		if (x)
			*x = p.x;
		if (y)
			*y = p.y;
	}
	static void SetCursorPos_Impl(float x, float y) { ImGui::SetCursorPos({ x, y }); }
	static void GetCursorScreenPos_Impl(float* x, float* y)
	{
		ImVec2 p = ImGui::GetCursorScreenPos();
		if (x)
			*x = p.x;
		if (y)
			*y = p.y;
	}
	static void SetCursorScreenPos_Impl(float x, float y) { ImGui::SetCursorScreenPos({ x, y }); }
	static void AlignTextToFramePadding_Impl()
	{
		// Where a FUCK button beside it puts its label: its padding, scaled by the font, its box centred in the row, and the
		// theme's nudge for labels. So text beside one sits level with its label and leaves the row the button's height
		ImGuiWindow* window = ImGui::GetCurrentWindow();
		if (window->SkipItems)
			return;
		const float  scale   = ImGui::GetDynamicWidgetScale();
		const float  padY    = 7.0f * scale;
		const float  fontH   = ImGui::GetFontSize();
		const float  rowH    = std::max(ImGui::GetFrameHeight(), fontH + padY * 2.0f);
		const float  boxTop  = std::floor((rowH - (fontH + padY * 2.0f)) * 0.5f);
		const float  nudge   = std::round(ImGui::Styles::GetSingleton()->user.buttonTextOffset.y * scale);
		window->DC.CurrLineSize.y         = std::max(window->DC.CurrLineSize.y, rowH);
		// Kept inside the row, so a theme's nudge down can't make the line taller than the button
		const float  base    = std::min(boxTop + padY + nudge, rowH - fontH);
		window->DC.CurrLineTextBaseOffset = std::max(window->DC.CurrLineTextBaseOffset, base);
	}
	static void GetContentRegionAvail_Impl(float* x, float* y)
	{
		ImVec2 p = ImGui::GetContentRegionAvail();
		if (x)
			*x = p.x;
		if (y)
			*y = p.y;
	}
	static float CalcItemWidth_Impl() { return ImGui::CalcItemWidth(); }
	static void  CalcTextSize_Impl(const char* text, const char* text_end, bool hide_text_after_double_hash, float wrap_width, float* x, float* y)
	{
		ImVec2 s = ImGui::CalcTextSize(text, text_end, hide_text_after_double_hash, wrap_width);
		if (x)
			*x = s.x;
		if (y)
			*y = s.y;
	}
	static void GetItemRectMin_Impl(float* x, float* y)
	{
		ImVec2 p = ImGui::GetItemRectMin();
		if (x)
			*x = p.x;
		if (y)
			*y = p.y;
	}
	static void GetItemRectMax_Impl(float* x, float* y)
	{
		ImVec2 p = ImGui::GetItemRectMax();
		if (x)
			*x = p.x;
		if (y)
			*y = p.y;
	}
	static void SetNextItemWidth_Impl(float w) { ImGui::SetNextItemWidth(w); }
	static void SetNextItemOpen_Impl(bool is_open, int cond) { ImGui::SetNextItemOpen(is_open, cond); }
	static void Dummy_Impl(float w, float h) { ImGui::Dummy(ImVec2(w, h)); }
	static void Spacing_Impl() { ImGui::Spacing(); }

	// Consumers' separators get a little room either side for readability. FUCK's own internal ones don't
	static void SeparatorPadding() { ImGui::Dummy(ImVec2(0.0f, 2.0f * ImGui::GetDynamicWidgetScale())); }

	static void Separator_Impl()
	{
		SeparatorPadding();
		ImGui::Separator();
		SeparatorPadding();
	}
	static void SeparatorThick_Impl()
	{
		SeparatorPadding();
		ImGui::SeparatorThick();
		SeparatorPadding();
	}
	// Room above to set it apart from what's before. Nothing extra below, as the row under it brings its own gap (AddRowSpacing)
	static void SeparatorText_Impl(const char* label)
	{
		ImGui::Dummy(ImVec2(0.0f, 6.0f * ImGui::GetDynamicWidgetScale()));
		ImGui::SeparatorText(label);
	}

	static float GetColumnWidth_Impl(int column_index) { return ImGui::GetColumnWidth(column_index); }

	// ==================================================
	// Metrics
	// ==================================================
	static float GetTextLineHeight_Impl() { return ImGui::GetTextLineHeight(); }
	static float GetTextLineHeightWithSpacing_Impl() { return ImGui::GetTextLineHeightWithSpacing(); }
	static float GetFrameHeight_Impl() { return ImGui::GetFrameHeight(); }
	static float GetFrameHeightWithSpacing_Impl() { return ImGui::GetFrameHeightWithSpacing(); }

	// ==================================================
	// Utils
	// ==================================================
	static void        LoadTranslation_Impl(const char* n) { Translation::Manager::GetSingleton()->LoadCustomTranslation(n); }
	static const char* GetTranslation_Impl(const char* k) { return Translation::Manager::GetSingleton()->GetTranslation(k); }
	static void        SanitizePath_Impl(char* dest, const char* source, size_t size) { Utils::SanitizePath(dest, source, size); }

	static void GetPluginConfigPath_Impl(const char* pluginName, char* dest, size_t size)
	{
		if (!pluginName || !dest || size == 0)
			return;
		std::string path = std::format(R"(Data\FUCKs\{}\)", pluginName);
		strncpy_s(dest, size, path.c_str(), _TRUNCATE);
	}

	static void LoadPluginINI_Impl(const char* pluginName, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		if (!callback || !pluginName)
			return;
		std::string defaultPath = std::format(R"(Data\FUCKs\{}\settings.ini)", pluginName);
		std::string userPath    = std::format(R"(Data\FUCKs\{}\settings_user.ini)", pluginName);

		Settings::GetSingleton()->LoadINI(defaultPath.c_str(), userPath.c_str(), [userdata, callback](CSimpleIniA& ini) {
			callback(ini, userdata);
		});
	}

	// Saves a plugin's INI or keybinds, then tells the settings listeners, so its owner can reload when another plugin saved it
	static void SavePluginFile(const char* pluginName, const char* savedBy, bool keybinds, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		if (!callback || !pluginName)
			return;
		std::string userPath = keybinds ? std::format(R"(Data\FUCKs\{}\keybinds_user.ini)", pluginName) :
		                                  std::format(R"(Data\FUCKs\{}\settings_user.ini)", pluginName);

		Settings::GetSingleton()->LoadINI(userPath.c_str(), [userdata, callback](CSimpleIniA& ini) { callback(ini, userdata); }, true);
		FUCKMan::GetSingleton()->DispatchSettingsSaved(pluginName, savedBy, keybinds);
	}

	static void SavePluginINI_Impl(const char* pluginName, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		SavePluginFile(pluginName, nullptr, false, userdata, callback);
	}

	static void LoadPluginINIDefaults_Impl(const char* pluginName, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		if (!callback || !pluginName)
			return;
		std::string defaultPath = std::format(R"(Data\FUCKs\{}\settings.ini)", pluginName);

		Settings::GetSingleton()->LoadINI(defaultPath.c_str(), [userdata, callback](CSimpleIniA& ini) {
			callback(ini, userdata);
		});
	}

	static void LoadPluginKeybinds_Impl(const char* pluginName, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		if (!callback || !pluginName)
			return;
		std::string defaultPath = std::format(R"(Data\FUCKs\{}\keybinds.ini)", pluginName);
		std::string userPath    = std::format(R"(Data\FUCKs\{}\keybinds_user.ini)", pluginName);

		Settings::GetSingleton()->LoadINI(defaultPath.c_str(), userPath.c_str(), [userdata, callback](CSimpleIniA& ini) {
			callback(ini, userdata);
		});
	}

	static void SavePluginKeybinds_Impl(const char* pluginName, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		SavePluginFile(pluginName, nullptr, true, userdata, callback);
	}

	static void LoadPluginKeybindsDefaults_Impl(const char* pluginName, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		if (!callback || !pluginName)
			return;
		std::string defaultPath = std::format(R"(Data\FUCKs\{}\keybinds.ini)", pluginName);

		Settings::GetSingleton()->LoadINI(defaultPath.c_str(), [userdata, callback](CSimpleIniA& ini) {
			callback(ini, userdata);
		});
	}

	// FUCK's ItemFlags use pre-1.91 values, so convert
	static void PushItemFlag_Impl(FUCK::ItemFlags flag, bool enabled)
	{
		ImGuiItemFlags out = ImGuiItemFlags_None;
		if (flag & FUCK::ItemFlags::kNoTabStop)
			out |= ImGuiItemFlags_NoTabStop;
		if (flag & FUCK::ItemFlags::kButtonRepeat)
			out |= ImGuiItemFlags_ButtonRepeat;
		if (flag & FUCK::ItemFlags::kDisabled)
			out |= ImGuiItemFlags_Disabled;
		if (flag & FUCK::ItemFlags::kNoNav)
			out |= ImGuiItemFlags_NoNav;
		ImGui::PushItemFlag(out, enabled);
	}
	static void PopItemFlag_Impl() { ImGui::PopItemFlag(); }

	static void PushID_Str_Impl(const char* str_id) { ImGui::PushID(str_id); }
	static void PushID_Int_Impl(int int_id) { ImGui::PushID(int_id); }
	static void PushID_Ptr_Impl(const void* ptr_id) { ImGui::PushID(ptr_id); }
	static void PopID_Impl() { ImGui::PopID(); }

	// ==================================================
	// Menu Events
	// ==================================================
	static void AddMenuListener_Impl(void* userdata, void (*callback)(const char*, bool, void*)) { FUCKMan::GetSingleton()->AddMenuListener(userdata, callback); }
	static void RemoveMenuListener_Impl(void* userdata) { FUCKMan::GetSingleton()->RemoveMenuListener(userdata); }

	// ==================================================
	// Assets
	// ==================================================
	static ID3D11ShaderResourceView* GetSRV(void* tex)
	{
		if (!tex)
			return nullptr;
		return static_cast<ImGui::Texture*>(tex)->GetSRView();
	}
	static void* LoadImage_Impl(const char* path, bool resize)
	{
		auto* tex = new ImGui::Texture(SKSE::stl::utf8_to_utf16(path).value_or(L""));
		if (tex->Load(resize)) {
			// The pixels are only needed to make the texture
			tex->image.reset();
			return tex;
		}
		delete tex;
		return nullptr;
	}

	// Requested images, shared with the loader while waiting or loading, so releasing one can't free it under a background thread
	static std::mutex                                                g_requestedLock;
	static std::unordered_map<void*, std::shared_ptr<ImGui::Texture>> g_requested;

	static void* RequestImage_Impl(const FUCK::ImageRequest* request)
	{
		if (!request || request->size == 0)
			return nullptr;

		// Read only as much as the caller's version of the struct holds, so newer options keep their defaults
		FUCK::ImageRequest options{};
		std::memcpy(&options, request, std::min<std::size_t>(request->size, sizeof(options)));
		options.size = sizeof(options);
		if (!options.path || !*options.path)
			return nullptr;

		auto texture = std::make_shared<ImGui::Texture>(SKSE::stl::utf8_to_utf16(options.path).value_or(L""));
		const ImGui::ImageOptions image{
			.scale     = options.scale,
			.maxSize   = options.maxSize,
			.crop      = options.crop,
			.mask      = options.mask,
			.backdrop  = options.backdrop,
			.cachePath = options.cachePath ? SKSE::stl::utf8_to_utf16(options.cachePath).value_or(L"") : std::wstring{},
		};

		if (options.background) {
			ImGui::ImageLoader::Queue({ texture, image, options.urgent });
		} else if (!texture->LoadWith(image)) {
			return nullptr;
		}

		std::scoped_lock lock(g_requestedLock);
		g_requested.emplace(texture.get(), texture);
		return texture.get();
	}

	static int GetImageState_Impl(void* tex)
	{
		if (!tex)
			return static_cast<int>(FUCK::ImageState::kNone);

		switch (static_cast<ImGui::Texture*>(tex)->state.load()) {
		case ImGui::Texture::State::kLoading:
			return static_cast<int>(FUCK::ImageState::kLoading);
		case ImGui::Texture::State::kFailed:
			return static_cast<int>(FUCK::ImageState::kFailed);
		default:
			return static_cast<int>(FUCK::ImageState::kReady);
		}
	}

	// Images let go of, kept until the frame's drawn (ReleaseLetGoImages). ImGui only draws at the frame's end, from the view each
	// image gave it, so a plugin that drew an image and let it go in the same frame had freed what ImGui then drew from
	static std::mutex                                   g_letGoLock;
	static std::vector<std::shared_ptr<ImGui::Texture>> g_letGo;

	static void ReleaseImage_Impl(void* tex)
	{
		if (!tex)
			return;

		std::shared_ptr<ImGui::Texture> texture;
		{
			std::scoped_lock lock(g_requestedLock);
			if (auto it = g_requested.find(tex); it != g_requested.end()) {
				ImGui::ImageLoader::Cancel(it->second.get());
				texture = std::move(it->second);
				g_requested.erase(it);
			}
		}
		if (!texture)
			texture.reset(static_cast<ImGui::Texture*>(tex));

		std::scoped_lock lock(g_letGoLock);
		g_letGo.push_back(std::move(texture));
	}

	void ReleaseLetGoImages()
	{
		std::vector<std::shared_ptr<ImGui::Texture>> letGo;
		{
			std::scoped_lock lock(g_letGoLock);
			letGo.swap(g_letGo);
		}
	}

	static void GetImageInfo_Impl(void* tex, float* w, float* h)
	{
		// Only once it's ready, as a background load sets the size as it finishes
		if (tex && static_cast<ImGui::Texture*>(tex)->GetSRView()) {
			auto* t = static_cast<ImGui::Texture*>(tex);
			if (w)
				*w = t->size.x;
			if (h)
				*h = t->size.y;
		}
	}
	static void* GetIconForKey_Impl(std::uint32_t k)
	{
		auto icon = IconFont::Manager::GetSingleton()->GetIcon(k);
		return icon ? (void*)icon : nullptr;
	}
	static void GetIconSizeForKey_Impl(std::uint32_t k, float* w, float* h)
	{
		auto icon = IconFont::Manager::GetSingleton()->GetIcon(k);
		if (icon) {
			float userIconScale = FUCKMan::GetSingleton()->IsIgnoringUserScale() ? 1.0f : ImGui::Styles::GetSingleton()->user.iconScale;

			float dynamicScale = ImGui::GetFontSize() / 30.0f;
			float baseFrameH   = 38.0f * dynamicScale;
			float targetH      = std::round(baseFrameH * userIconScale);

			float targetW = std::round(targetH * (icon->imageSize.y > 0.0f ? (icon->imageSize.x / icon->imageSize.y) : 1.0f));

			if (w)
				*w = targetW;
			if (h)
				*h = targetH;
		} else {
			if (w)
				*w = 0.0f;
			if (h)
				*h = 0.0f;
		}
	}
	static void Spinner_Impl(const char* label, float radius, float thickness, const ImVec4& color) { ImGui::Spinner(label, radius, thickness, color); }
	static void DrawOverlay_Impl(FUCK::Overlay type, float thickness, ImU32 color, float paramA, float paramB, float paramC, float paramD) { ImGui::Overlays::Draw(type, thickness, color, paramA, paramB, paramC, paramD); }

	// ==================================================
	// Game Control
	// ==================================================
	static void SetGameTimeFrozen_Impl(bool frozen)
	{
		if (auto main = RE::Main::GetSingleton())
			main->GetRuntimeData().freezeTime = frozen;
	}
	static void SetAutoVanityBlocked_Impl(bool blocked) { FUCKMan::GetSingleton()->SetVanityBlocked(blocked); }
	static void SetHardPause_Impl(bool paused) { FUCKMan::GetSingleton()->SetManualHardPause(paused); }
	static void SetSoftPause_Impl(bool paused) { FUCKMan::GetSingleton()->SetManualSoftPause(paused); }
	static void ForceCursor_Impl(bool force) { FUCKMan::GetSingleton()->SetForceCursor(force); }

	// ==================================================
	// Input
	// ==================================================
	static bool  IsInputPressed_Impl(const void* evt, std::uint32_t key) { return Input::Manager::GetSingleton()->IsInputPressed(static_cast<const RE::InputEvent* const*>(evt), key); }
	static bool  IsInputDown_Impl(std::uint32_t key) { return Input::Manager::GetSingleton()->IsInputDown(key); }
	static float GetAnalogInput_Impl(std::uint32_t key) { return Input::Manager::GetSingleton()->GetAnalogInput(key); }
	static bool  IsModifierPressed_Impl(FUCK::Modifier m) { return Input::Manager::GetSingleton()->IsModifierPressed(m); }
	static int   GetInputDevice_Impl()
	{
		auto device = Input::Manager::GetSingleton()->GetInputDevice();
		if (device == Input::DEVICE::kGamepadDirectX || device == Input::DEVICE::kGamepadOrbis)
			return static_cast<int>(FUCK::InputDevice::kGamepad);
		return static_cast<int>(FUCK::InputDevice::kMouseKeyboard);
	}
	static const char*      GetKeyName_Impl(std::uint32_t key) { return Input::Manager::GetSingleton()->GetKeyName(key); }
	static bool             IsGamepadKey_Impl(std::uint32_t k) { return k >= FUCK::Keys::kGPBase && (k < FUCK::Keys::kIconBase || k == FUCK::Keys::kIcon_Triggers); }
	static bool             IsBinding_Impl() { return Input::Manager::GetSingleton()->IsBinding(); }
	static void             AbortBinding_Impl() { Input::Manager::GetSingleton()->AbortBinding(); }
	static void             StartBinding_Impl(std::uint32_t k, std::int32_t m1, std::int32_t m2, bool disallowModifiers) { Input::Manager::GetSingleton()->StartBinding(k, m1, m2, disallowModifiers); }
	static FUCK::BindResult UpdateBinding_Impl(const void* evt, std::uint32_t* k, std::int32_t* m1, std::int32_t* m2) { return Input::Manager::GetSingleton()->UpdateBinding(static_cast<const RE::InputEvent* const*>(evt), k, m1, m2); }
	static FUCK::BindResult GetInputBind_Impl(const void* evt, std::uint32_t* k, std::int32_t* m1, std::int32_t* m2) { return Input::Manager::GetSingleton()->GetInputBind(static_cast<const RE::InputEvent* const*>(evt), k, m1, m2); }

	static bool DrawManagedHotkey_Impl(const char* label, FUCK::ManagedHotkey* h, int flags, float iconScale, float labelScale)
	{
		if (h)
			return ImGui::DrawManagedHotkey(label, *h, static_cast<FUCK::HotkeyFlags>(flags), iconScale, labelScale);
		return false;
	}
	static bool UpdateManagedHotkey_Impl(const void* evt, FUCK::ManagedHotkey* h)
	{
		return h ? Input::Manager::GetSingleton()->UpdateManagedHotkey(static_cast<const RE::InputEvent* const*>(evt), *h) : false;
	}
	static bool ProcessManagedHotkey_Impl(const void* evt, FUCK::ManagedHotkey* h)
	{
		return h ? Input::Manager::GetSingleton()->ProcessManagedHotkey(static_cast<const RE::InputEvent* const*>(evt), *h) : false;
	}
	static bool IsManagedHotkeyDown_Impl(FUCK::ManagedHotkey* h)
	{
		return h ? Input::Manager::GetSingleton()->IsManagedHotkeyDown(*h) : false;
	}

	// ==================================================
	// Interaction
	// ==================================================
	static bool IsPopupOpen_Impl(const char* str_id, int flags) { return ImGui::IsPopupOpen(str_id, static_cast<ImGuiPopupFlags>(flags)); }
	static bool IsItemHovered_Impl(int flags) { return ImGui::IsItemHovered(flags); }
	static bool IsItemClicked_Impl(int btn) { return ImGui::IsItemClicked(btn); }
	static bool IsItemActive_Impl() { return ImGui::IsItemActive(); }
	static bool IsItemFocused_Impl() { return ImGui::IsItemFocused(); }
	static bool IsItemDeactivated_Impl() { return ImGui::IsItemDeactivated(); }
	static bool IsItemDeactivatedAfterEdit_Impl() { return ImGui::IsItemDeactivatedAfterEdit(); }
	static bool IsAnyItemActive_Impl() { return ImGui::IsAnyItemActive(); }
	static bool IsAnyItemHovered_Impl() { return ImGui::IsAnyItemHovered(); }
	static bool IsWindowFocused_Impl(int flags) { return ImGui::IsWindowFocused(flags); }
	static bool IsWindowHovered_Impl(int flags) { return ImGui::IsWindowHovered(flags); }
	static bool IsMouseDown_Impl(int button) { return ImGui::IsMouseDown(button); }
	static bool IsMouseClicked_Impl(int button, bool repeat) { return ImGui::IsMouseClicked(button, repeat); }
	static bool IsMouseReleased_Impl(int button) { return ImGui::IsMouseReleased(button); }
	static bool IsKeyDown_Impl(ImGuiKey key) { return ImGui::IsKeyDown(key); }
	static bool IsKeyPressed_Impl(ImGuiKey key, bool repeat) { return !FUCKMan::GetSingleton()->IsMenuKey(key) && ImGui::IsKeyPressed(key, repeat); }
	static void SetKeyboardFocusHere_Impl(int offset) { ImGui::SetKeyboardFocusHere(offset); }
	static void SetItemDefaultFocus_Impl() { ImGui::SetItemDefaultFocus(); }

	static bool                BeginDragDropSource_Impl(int flags) { return ImGui::BeginDragDropSource(flags); }
	static bool                SetDragDropPayload_Impl(const char* type, const void* data, size_t sz, int cond) { return ImGui::SetDragDropPayload(type, data, sz, cond); }
	static void                EndDragDropSource_Impl() { ImGui::EndDragDropSource(); }
	static bool                BeginDragDropTarget_Impl() { return ImGui::BeginDragDropTarget(); }
	static const ImGuiPayload* AcceptDragDropPayload_Impl(const char* type, int flags) { return ImGui::AcceptDragDropPayload(type, flags); }
	static void                EndDragDropTarget_Impl() { ImGui::EndDragDropTarget(); }

	// ==================================================
	// Drawing Primitives
	// ==================================================
	static void DrawRect_Impl(const ImVec2& min, const ImVec2& max, const ImVec4& col, float r, float t) { ImGui::GetWindowDrawList()->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(col), r, 0, t); }
	static void DrawRectFilled_Impl(const ImVec2& min, const ImVec2& max, const ImVec4& col, float r) { ImGui::GetWindowDrawList()->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(col), r); }
	static void DrawLine_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec4& col, float t)
	{
		ImGui::GetWindowDrawList()->AddLine(p1, p2, ImGui::ColorConvertFloat4ToU32(col), t);
	}
	static void DrawImage_Impl(void* tex, const ImVec2& s, const ImVec2& u0, const ImVec2& u1, const ImVec4& tint)
	{
		if (auto srv = GetSRV(tex))
			ImGui::ImageWithBg(reinterpret_cast<ImTextureID>(srv), s, u0, u1, ImVec4(0, 0, 0, 0), tint);
	}
	static void DrawImageQuad_Impl(void* tex, const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec2& p4, const ImVec2& u1, const ImVec2& u2, const ImVec2& u3, const ImVec2& u4, const ImVec4& tint)
	{
		if (auto srv = GetSRV(tex))
			ImGui::GetWindowDrawList()->AddImageQuad(reinterpret_cast<ImTextureID>(srv), p1, p2, p3, p4, u1, u2, u3, u4, ImGui::ColorConvertFloat4ToU32(tint));
	}
	static void AddImage_Impl(void* tex, const ImVec2& min, const ImVec2& max, const ImVec2& u0, const ImVec2& u1, const ImVec4& col)
	{
		if (auto srv = GetSRV(tex))
			ImGui::GetWindowDrawList()->AddImage(reinterpret_cast<ImTextureID>(srv), min, max, u0, u1, ImGui::ColorConvertFloat4ToU32(col));
	}
	static void DrawBackgroundImage_Impl(void* tex, float alpha)
	{
		if (auto srv = GetSRV(tex))
			ImGui::GetBackgroundDrawList()->AddImage(reinterpret_cast<ImTextureID>(srv), { 0, 0 }, ImGui::GetIO().DisplaySize, { 0, 0 }, { 1, 1 }, IM_COL32(255, 255, 255, static_cast<int>(alpha * 255)));
	}
	static void DrawBackgroundLine_Impl(float x1, float y1, float x2, float y2, unsigned int col, float t) { ImGui::GetBackgroundDrawList()->AddLine({ x1, y1 }, { x2, y2 }, col, t); }
	static void DrawBackgroundRect_Impl(const ImVec2& min, const ImVec2& max, ImU32 col, float thickness) { ImGui::GetBackgroundDrawList()->AddRect(min, max, col, 0.0f, 0, thickness); }

	// ==================================================
	// Screen primitives
	// ==================================================
	static void DrawScreenRect_Impl(const ImVec2& min, const ImVec2& max, ImU32 col, float rounding, float thickness) { ImGui::GetForegroundDrawList()->AddRect(min, max, col, rounding, 0, thickness); }
	static void DrawScreenRectFilled_Impl(const ImVec2& min, const ImVec2& max, ImU32 col, float rounding) { ImGui::GetForegroundDrawList()->AddRectFilled(min, max, col, rounding); }
	static void DrawScreenLine_Impl(float x1, float y1, float x2, float y2, ImU32 col, float thickness) { ImGui::GetForegroundDrawList()->AddLine({ x1, y1 }, { x2, y2 }, col, thickness); }

	// ==================================================
	// Windows
	// ==================================================
	static void SetNextWindowPos_Impl(float x, float y, int c, float px, float py) { ImGui::SetNextWindowPos({ x, y }, c, { px, py }); }
	static void SetNextWindowSize_Impl(float x, float y, int c) { ImGui::SetNextWindowSize({ x, y }, c); }

	// A decorated window's Draw() runs in the host's content child, which can't be moved or sized itself,
	// so these apply to the window it sits in
	static ImGuiWindow* s_contentChild = nullptr;
	void                SetContentChild(ImGuiWindow* a_child) { s_contentChild = a_child; }
	static ImGuiWindow* GetTargetWindow()
	{
		ImGuiWindow* window = ImGui::GetCurrentWindow();
		return (window == s_contentChild && window->ParentWindow) ? window->ParentWindow : window;
	}

	static void GetWindowPos_Impl(float* x, float* y)
	{
		const ImVec2 p = GetTargetWindow()->Pos;
		if (x)
			*x = p.x;
		if (y)
			*y = p.y;
	}
	static void GetWindowSize_Impl(float* x, float* y)
	{
		const ImVec2 s = GetTargetWindow()->Size;
		if (x)
			*x = s.x;
		if (y)
			*y = s.y;
	}
	// What ImGui leaves where it was when a window moves while it's drawn: its rects, which the space left to items is measured to, and
	// what it's drawn so far. Moved with it, so a window placed from its own Draw() lays out and draws this frame as if it had begun there
	static void CarryWindow(ImGuiWindow* a_window, const ImVec2& a_offset)
	{
		for (ImRect* rect : { &a_window->OuterRectClipped, &a_window->InnerRect, &a_window->InnerClipRect, &a_window->WorkRect, &a_window->ParentWorkRect,
				 &a_window->ClipRect, &a_window->ContentRegionRect })
			rect->Translate(a_offset);
		a_window->DC.CursorPosPrevLine += a_offset;

		ImDrawList* list = a_window->DrawList;
		if (!list)
			return;
		for (auto& vertex : list->VtxBuffer)
			vertex.pos += a_offset;
		const ImVec4 shift(a_offset.x, a_offset.y, a_offset.x, a_offset.y);
		for (auto& cmd : list->CmdBuffer)
			cmd.ClipRect = cmd.ClipRect + shift;
		for (auto& clip : list->_ClipRectStack)
			clip = clip + shift;
		list->_CmdHeader.ClipRect = list->_CmdHeader.ClipRect + shift;
	}

	static void SetWindowPos_Impl(float x, float y, int c)
	{
		ImGuiWindow* target = GetTargetWindow();
		const ImVec2 before = target->Pos;
		ImGui::SetWindowPos(target, { x, y }, c);
		const ImVec2 offset = target->Pos - before;
		if (offset.x == 0.0f && offset.y == 0.0f)
			return;
		CarryWindow(target, offset);

		// A decorated window's content child, begun before Draw() moved the window, goes with it
		if (ImGuiWindow* current = ImGui::GetCurrentWindow(); current != target) {
			ImGui::SetWindowPos(current, current->Pos + offset, ImGuiCond_Always);
			CarryWindow(current, offset);
		}
	}
	static void SetWindowSize_Impl(float x, float y, int c) { ImGui::SetWindowSize(GetTargetWindow(), { x, y }, c); }
	// Corners follow the theme, for the host's windows and any a plugin begins itself
	static bool BeginWindow_Impl(const char* n, bool* o, int f)
	{
		const bool themed  = ImGui::PushThemedWindowBg();
		const bool visible = ImGui::Begin(n, o, f);
		ImGui::PopThemedWindowBg(themed);
		return visible;
	}
	static void EndWindow_Impl() { ImGui::End(); }
	static void ExtendWindowPastBorder_Impl() { ImGui::ExtendWindowPastBorder(); }
	static void BeginChild_Impl(const char* id, float w, float h, bool border, int flags) { ImGui::BeginChildClearOfCorners(id, ImVec2(w, h), border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None, flags); }
	static void EndChild_Impl() { ImGui::EndChild(); }
	static bool TreeNode_Impl(const char* label) { return ImGui::TreeNodeIcon(label, 0); }
	static void TreePop_Impl() { ImGui::TreePop(); }
	static bool BeginPopupContextItem_Impl(const char* str_id, int mb) { return ImGui::BeginPopupContextItem(str_id, mb); }
	static void EndPopup_Impl() { ImGui::EndPopup(); }

	// ==================================================
	// Widgets
	// ==================================================
	// Spaced as a row, so a button under a checkbox lines up with a slider or header beside it
	static bool Button_Impl(const char* label)
	{
		ImGui::AddRowSpacing();
		return ImGui::OutlineButton(label);
	}
	static bool InvisibleButton_Impl(const char* str_id, const ImVec2& size, int flags) { return ImGui::InvisibleButton(str_id, size, static_cast<ImGuiButtonFlags>(flags)); }
	static bool Checkbox_Impl(const char* label, bool* v, bool alignFar, bool labelLeft) { return ImGui::CheckBox(label, v, alignFar, labelLeft); }
	static bool Hotkey_Impl(const char* label, std::uint32_t key, std::int32_t m1, std::int32_t m2, bool alignFar, bool labelLeft, bool flashing) { return ImGui::Hotkey(label, key, m1, m2, alignFar, labelLeft, flashing); }
	static bool ToggleButton_Impl(const char* label, bool* v, bool alignFar, bool labelLeft) { return ImGui::ToggleButton(label, v, alignFar, labelLeft); }

	static bool InputText_Impl(const char* label, char* buf, size_t buf_size, int flags)
	{
		if (!buf || buf_size == 0)
			return false;
		return ImGui::InputTextStyled(label, buf, buf_size, flags);
	}

	static bool ColorEdit3_Impl(const char* label, float col[3], int flags) { return ImGui::ColorEdit3Styled(label, col, flags); }
	static bool ColorEdit4_Impl(const char* label, float col[4], int flags) { return ImGui::ColorEdit4Styled(label, col, flags); }

	static bool SliderFloat_Impl(const char* label, float* v, float min, float max, const char* fmt) { return ImGui::Slider(label, v, min, max, fmt); }
	static bool SliderInt_Impl(const char* label, int* v, int min, int max, const char* fmt) { return ImGui::Slider(label, v, min, max, fmt); }

	static bool DragInt_Impl(const char* label, int* v, float s, int min, int max, const char* fmt) { return ImGui::DragOnHover(label, v, s, min, max, fmt); }
	static bool DragFloat_Impl(const char* label, float* v, float s, float min, float max, const char* fmt) { return ImGui::DragOnHover(label, v, s, min, max, fmt); }
	static bool DragFloat2_Impl(const char* label, float v[2], float s, float min, float max, const char* fmt) { return ImGui::DragFloat2Styled(label, v, s, min, max, fmt); }
	static bool DragFloat3_Impl(const char* label, float v[3], float s, float min, float max, const char* fmt) { return ImGui::DragFloat3Styled(label, v, s, min, max, fmt); }
	static bool DragFloat4_Impl(const char* label, float v[4], float s, float min, float max, const char* fmt) { return ImGui::DragFloat4Styled(label, v, s, min, max, fmt); }

	static bool Combo_Impl(const char* label, int* current_item, const char* const* items, int items_count) { return ImGui::ComboStyled(label, current_item, items, items_count); }
	static bool ComboWithFilter_Impl(const char* label, int* current_item, const char* const* items, int items_count, int popup_max_height)
	{
		// Internal conversion from raw C-array to std::vector for ImGui::ComboWithFilter implementation
		std::vector<std::string> vecItems;
		vecItems.reserve(items_count);
		for (int i = 0; i < items_count; ++i) vecItems.emplace_back(items[i]);

		auto        favManager = FUCK::FavouritesManager::GetSingleton();
		std::string favToggled;

		std::string pluginName = FUCKMan::GetSingleton()->GetCurrentRenderingPlugin();
		if (pluginName.empty())
			pluginName = "FUCK";

		const auto& favourites = favManager->GetFavourites(pluginName, label);

		bool result = ImGui::ComboWithFilter(label, current_item, vecItems, popup_max_height, &favourites, &favToggled);

		if (!favToggled.empty()) {
			favManager->ToggleFavourite(pluginName, label, favToggled);
		}

		return result;
	}
	static bool ComboForm_Impl(const char* label, std::uint32_t* id, std::uint8_t t) { return ImGui::ComboForm(label, reinterpret_cast<RE::FormID*>(id), static_cast<RE::FormType>(t)); }

	static bool ComboFormStr_Impl(const char* label, char* buf, size_t buf_size, std::uint8_t t)
	{
		std::string edid(buf);
		if (ImGui::ComboFormStr(label, &edid, static_cast<RE::FormType>(t))) {
			strncpy_s(buf, buf_size, edid.c_str(), _TRUNCATE);
			return true;
		}
		return false;
	}

	static bool Selectable_Impl(const char* label, bool selected, int flags, const ImVec2& size) { return ImGui::SelectableStyled(label, selected, flags, size); }

	static ImGuiTableSortSpecs* GetTableSortSpecs_Impl() { return ImGui::TableGetSortSpecs(); }

	static void Header_Impl(const char* label) { ImGui::Header(label); }
	static void LeftLabel_Impl(const char* label) { ImGui::LeftAlignedTextImpl(label); }
	static void HelpMarker_Impl(const char* desc) { ImGui::HelpMarker(desc); }

	static void TextColored_Impl(const ImVec4& col, const char* text) { ImGui::TextColored(col, "%s", text); }
	static void TextColoredWrapped_Impl(const ImVec4& col, const char* text) { ImGui::TextColoredWrapped(col, text); }
	static void TextDisabled_Impl(const char* text) { ImGui::TextDisabled("%s", text); }
	static void CenteredText_Impl(const char* label, bool v) { ImGui::CenteredText(label, v); }
	static void CenteredTextWithArrows_Impl(const char* label, const char* text, bool* h, bool* l, bool* r)
	{
		auto [bH, bL, bR] = ImGui::CenteredTextWithArrows(label, text);
		if (h)
			*h = bH;
		if (l)
			*l = bL;
		if (r)
			*r = bR;
	}

	static bool ButtonIconWithLabel_Impl(const char* label, void* tex, float x, float y, bool alignFar, bool labelLeft)
	{
		ImVec2 size(x, y);
		if (auto srv = GetSRV(tex))
			return ImGui::ButtonIconWithLabelStyled(label, reinterpret_cast<void*>(srv), size, alignFar, labelLeft);
		return false;
	}
	// The picture fills the button and its corners are clipped to the theme's
	// corner shape, rounded or cut away, so it isn't shrunk inside a padded
	// frame. It's framed in the border colour, as a card is, and lit in the
	// button colours while hovered or held, so a pushed Border colour marks a
	// selected one
	static bool ImageButton_Impl(const char* str_id, void* user_texture_id, float x, float y, const ImVec4* tint)
	{
		auto* srv = GetSRV(user_texture_id);
		if (!srv)
			return false;
		const bool   pressed = ImGui::InvisibleButton(str_id, ImVec2(x, y));
		const ImVec2 mn      = ImGui::GetItemRectMin();
		const ImVec2 mx      = ImGui::GetItemRectMax();
		const float  r       = std::min(ImGui::GetStyle().FrameRounding, std::min(mx.x - mn.x, mx.y - mn.y) * 0.5f);
		const bool   lit     = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavActive);
		const ImGuiCol edge  = ImGui::IsItemActive() ? ImGuiCol_ButtonActive : lit ? ImGuiCol_ButtonHovered : ImGuiCol_Border;
		auto*        dl      = ImGui::GetWindowDrawList();
		ImGui::AddThemedImage(dl, reinterpret_cast<ImTextureID>(srv), ImRect(mn, mx), ImVec2(0, 0), ImVec2(1, 1), ImGui::ColorConvertFloat4ToU32(tint ? *tint : ImVec4(1, 1, 1, 1)), r);
		ImGui::AddThemedRect(dl, ImRect(mn, mx), ImGui::GetColorU32(edge), r, std::max(1.0f, ImGui::GetFontSize() * 0.08f));
		return pressed;
	}
	static void Stepper_Impl(const char* label, const char* text, bool* outLeft, bool* outRight) { ImGui::Stepper(label, text, outLeft, outRight); }

	static bool BeginTabBar_Impl(const char* s, int f) { return ImGui::BeginTabBarEx(s, f); }
	static void EndTabBar_Impl() { ImGui::EndTabBar(); }
	static bool BeginTabItem_Impl(const char* label, int flags) { return ImGui::BeginTabItemEx(label, static_cast<ImGuiTabItemFlags>(flags)); }
	static void EndTabItem_Impl() { ImGui::EndTabItem(); }

	static bool BeginTable_Impl(const char* id, int col, int f, const ImVec2& os, float iw) { return ImGui::BeginTable(id, col, f, os, iw); }
	static void EndTable_Impl() { ImGui::EndTable(); }
	static void TableSetupColumn_Impl(const char* label, int flags, float init_width, std::uint32_t user_id) { ImGui::TableSetupColumn(label, flags, init_width, user_id); }
	static void TableNextRow_Impl(int f, float h) { ImGui::TableNextRow(f, h); }
	static bool TableNextColumn_Impl() { return ImGui::TableNextColumn(); }
	static void TableHeadersRow_Impl() { ImGui::TableHeadersRow(); }
	static void TableSetBgColor_Impl(int t, ImU32 c, int col_n) { ImGui::TableSetBgColor(static_cast<ImGuiTableBgTarget>(t), c, col_n); }

	static void Columns_Impl(int count, const char* id, bool border) { ImGui::Columns(count, id, border); }
	static void NextColumn_Impl() { ImGui::NextColumn(); }

	static void SameLine_Impl(float offset, float spacing) { ImGui::SameLine(offset, spacing); }
	static bool CollapsingHeader_Impl(const char* label, int flags) { return ImGui::CollapsingHeaderIcon(label, flags); }
	static void BeginGroup_Impl() { ImGui::BeginGroup(); }
	static void EndGroup_Impl() { ImGui::EndGroup(); }
	static void BeginDisabled_Impl(bool disabled) { ImGui::BeginDisabled(disabled); }
	static void EndDisabled_Impl() { ImGui::EndDisabled(); }

	static bool IsWidgetFocused_Impl(const char* label) { return ImGui::IsWidgetFocused(label); }
	static void SetTooltip_Impl(const char* fmt) { ImGui::SetTooltipEx(fmt); }
	static void Indent_Impl(float w) { ImGui::Indent(w); }
	static void Unindent_Impl(float w) { ImGui::Unindent(w); }

	static void Text_Impl(const char* text) { ImGui::TextUnformatted(text); }
	static void TextWrapped_Impl(const char* text) { ImGui::TextWrappedEx(text); }
	static void TextUnformatted_Impl(const char* text, const char* text_end) { ImGui::TextUnformatted(text, text_end); }

	// ==================================================
	// Version 2
	// ==================================================
	static void SeparatorVertical_Impl()
	{
		float pad = 2.0f * ImGui::GetDynamicWidgetScale();
		ImGui::Dummy(ImVec2(pad, 0.0f));
		ImGui::SameLine(0.0f, 0.0f);
		ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
		ImGui::SameLine(0.0f, 0.0f);
		ImGui::Dummy(ImVec2(pad, 0.0f));
	}

	static void PushItemWidth_Impl(float item_width) { ImGui::PushItemWidth(item_width); }
	static void PopItemWidth_Impl() { ImGui::PopItemWidth(); }
	// Whether each open tooltip wraps at its picture, so its end can undo it
	static std::vector<bool> g_tooltipWraps;

	static bool BeginTooltip_Impl()
	{
		// Beside the item the pad's on, as FUCK's own tooltips are
		const auto* input = MANAGER(Input);
		if (input->IsInputGamepad() && !input->IsCursorMovedByJoystick() && ImGui::IsItemFocused())
			ImGui::PlaceTooltipBesideItem(GImGui->LastItemData.Rect);
		if (!ImGui::BeginTooltipThemed())
			return false;
		// Wrapped text stops at the picture's edge, as the tooltip is as wide as the picture
		const float picture = ImGui::DrawTooltipPicture();
		if (picture > 0.0f)
			ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + picture);
		g_tooltipWraps.push_back(picture > 0.0f);
		return true;
	}
	static void EndTooltip_Impl()
	{
		if (!g_tooltipWraps.empty()) {
			if (g_tooltipWraps.back())
				ImGui::PopTextWrapPos();
			g_tooltipWraps.pop_back();
		}
		ImGui::EndTooltip();
	}
	static void SetScrollHereY_Impl(float center_y_ratio) { ImGui::SetScrollHereY(center_y_ratio); }

	static bool InputTextMultiline_Impl(const char* label, char* buf, size_t buf_size, const ImVec2& size, int flags)
	{
		if (!buf || buf_size == 0)
			return false;

		ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetUserStyleColorVec4(ImGui::USER_STYLE::kComboBoxTextBox));
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetUserStyleColorVec4(ImGui::USER_STYLE::kComboBoxText));
		ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
		bool res = ImGui::InputTextMultiline(label, buf, buf_size, size, flags);
		ImGui::PopStyleColor(3);

		// Focus shows on the border, as on the other fields, drags, and sliders, rather than ImGui's nav cursor
		const ImRect bb(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
		ImGui::DrawWidgetBorder(ImGui::GetWindowDrawList(), bb, ImGui::IsItemHovered() || ImGui::IsItemActive() || ImGui::IsWidgetFocused(ImGui::GetItemID()), ImGui::GetStyle().FrameRounding);
		return res;
	}

	// ==================================================
	// Version 3
	// ==================================================
	static void SetHotkeyEnabled_Impl(bool enabled) { Hotkeys::Manager::GetSingleton()->Enable(enabled); }
	static void SetWindowFocus_Impl() { ImGui::SetWindowFocus(); }
	static void CloseCurrentPopup_Impl() { ImGui::CloseCurrentPopup(); }
	static void OpenPopup_Impl(const char* str_id, int flags) { ImGui::OpenPopup(str_id, static_cast<ImGuiPopupFlags>(flags)); }
	static bool BeginPopup_Impl(const char* str_id, int /*flags*/)
	{
		// "flags" is currently ignored to prevent FUCK::WindowFlags clashing with ImGuiWindowFlags.
		// Reserved for future translation logic.
		return ImGui::BeginPopupThemed(str_id);
	}

	static bool BeginPopupModal_Impl(const char* name, bool* p_open, int /*flags*/)
	{
		// "flags" is currently ignored for the same reason.
		// Modals size to their contents every frame, as plain popups do, so they never need a scrollbar or the resize grip, which
		// didn't work. The title bar is padded like a button, so it fits its title as the rest of FUCK's frames fit their text
		const float scale = ImGui::GetDynamicWidgetScale();
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x + 4.0f * scale, 7.0f * scale));
		const bool open = ImGui::BeginPopupModal(name, p_open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize);
		ImGui::PopStyleVar();
		return open;
	}
	static bool IsWindowAppearing_Impl() { return ImGui::IsWindowAppearing(); }
	static void PushTextWrapPos_Impl(float wrap_pos_x) { ImGui::PushTextWrapPos(wrap_pos_x); }
	static void PopTextWrapPos_Impl() { ImGui::PopTextWrapPos(); }
	static void SetNavCursorVisible_Impl(bool visible)
	{
		ImGuiContext& g    = *GImGui;
		g.NavCursorVisible = visible;
		if (visible) {
			g.NavHighlightItemUnderNav = true;
		}
	}
	static void DrawCircle_Impl(const ImVec2& center, float radius, const ImVec4& col, int num_segments, float thickness) { ImGui::GetWindowDrawList()->AddCircle(center, radius, ImGui::ColorConvertFloat4ToU32(col), num_segments, thickness); }
	static void DrawCircleFilled_Impl(const ImVec2& center, float radius, const ImVec4& col, int num_segments) { ImGui::GetWindowDrawList()->AddCircleFilled(center, radius, ImGui::ColorConvertFloat4ToU32(col), num_segments); }
	static void DrawScreenCircle_Impl(const ImVec2& center, float radius, ImU32 col, int num_segments, float thickness) { ImGui::GetForegroundDrawList()->AddCircle(center, radius, col, num_segments, thickness); }
	static void DrawScreenCircleFilled_Impl(const ImVec2& center, float radius, ImU32 col, int num_segments) { ImGui::GetForegroundDrawList()->AddCircleFilled(center, radius, col, num_segments); }

	static void DrawQuad_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec2& p4, const ImVec4& col, float t) { ImGui::GetWindowDrawList()->AddQuad(p1, p2, p3, p4, ImGui::ColorConvertFloat4ToU32(col), t); }
	static void DrawQuadFilled_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec2& p4, const ImVec4& col) { ImGui::GetWindowDrawList()->AddQuadFilled(p1, p2, p3, p4, ImGui::ColorConvertFloat4ToU32(col)); }
	static void DrawScreenQuad_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec2& p4, ImU32 col, float t) { ImGui::GetForegroundDrawList()->AddQuad(p1, p2, p3, p4, col, t); }
	static void DrawScreenQuadFilled_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec2& p4, ImU32 col) { ImGui::GetForegroundDrawList()->AddQuadFilled(p1, p2, p3, p4, col); }

	static void DrawTriangle_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec4& col, float t) { ImGui::GetWindowDrawList()->AddTriangle(p1, p2, p3, ImGui::ColorConvertFloat4ToU32(col), t); }
	static void DrawTriangleFilled_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec4& col) { ImGui::GetWindowDrawList()->AddTriangleFilled(p1, p2, p3, ImGui::ColorConvertFloat4ToU32(col)); }
	static void DrawScreenTriangle_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, ImU32 col, float t) { ImGui::GetForegroundDrawList()->AddTriangle(p1, p2, p3, col, t); }
	static void DrawScreenTriangleFilled_Impl(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, ImU32 col) { ImGui::GetForegroundDrawList()->AddTriangleFilled(p1, p2, p3, col); }

	static bool TreeNodeEx_Impl(const char* label, int flags) { return ImGui::TreeNodeIcon(label, flags); }

	// ==================================================
	// Version 4
	// ==================================================
	static bool WorldToScreenLoc_Impl(const float pos_in[3], float* pos_out_x, float* pos_out_y)
	{
		if (!pos_in || !pos_out_x || !pos_out_y)
			return false;

		RE::NiPoint3 worldLoc(pos_in[0], pos_in[1], pos_in[2]);
		float        zVal;

		auto camera = RE::Main::WorldRootCamera();
		if (!camera)
			return false;

		// CommonLibVR's instance WorldPtToScreenPt3 reads flat worldToCam (0x110) instead of VR's (0x138)
		RE::NiCamera::WorldPtToScreenPt3(
			REL::Module::IsVR() ? camera->GetVRRuntimeData().worldToCam : camera->GetRuntimeData().worldToCam,
			camera->GetRuntimeData2().port,
			worldLoc,
			*pos_out_x,
			*pos_out_y,
			zVal,
			1e-5f);
		if (zVal <= 0.0f) {
			return false;
		}

		float resX, resY;
		GetDisplaySize_Impl(&resX, &resY);

		*pos_out_x = resX * (*pos_out_x);
		*pos_out_y = resY * (1.0f - *pos_out_y);

		return true;
	}

	static void AddWindowListener_Impl(void* userdata, void (*callback)(const char*, const char*, bool, void*)) { FUCKMan::GetSingleton()->AddWindowListener(userdata, callback); }
	static void RemoveWindowListener_Impl(void* userdata) { FUCKMan::GetSingleton()->RemoveWindowListener(userdata); }
	static bool IsPluginWindowOpen_Impl(const char* pluginName, const char* windowId) { return FUCKMan::GetSingleton()->IsPluginWindowOpen(pluginName, windowId); }

	static void TableSetupScrollFreeze_Impl(int cols, int rows) { ImGui::TableSetupScrollFreeze(cols, rows); }
	static void TableSetColumnIndex_Impl(int column_n) { ImGui::TableSetColumnIndex(column_n); }
	static int  TableGetColumnIndex_Impl() { return ImGui::TableGetColumnIndex(); }
	static int  TableGetRowIndex_Impl() { return ImGui::TableGetRowIndex(); }
	static int  TableGetColumnCount_Impl() { return ImGui::TableGetColumnCount(); }

	static float GetScrollX_Impl() { return ImGui::GetScrollX(); }
	static float GetScrollY_Impl() { return ImGui::GetScrollY(); }
	static float GetScrollMaxX_Impl() { return ImGui::GetScrollMaxX(); }
	static float GetScrollMaxY_Impl() { return ImGui::GetScrollMaxY(); }
	static void  SetScrollX_Impl(float scroll_x) { ImGui::SetScrollX(scroll_x); }
	static void  SetScrollY_Impl(float scroll_y) { ImGui::SetScrollY(scroll_y); }

	static bool SliderAngle_Impl(const char* label, float* v_rad, float min, float max, const char* fmt) { return ImGui::SliderAngleStyled(label, v_rad, min, max, fmt); }
	static bool VSliderFloat_Impl(const char* label, const ImVec2& size, float* v, float min, float max, const char* fmt) { return ImGui::VSliderFloatStyled(label, size, v, min, max, fmt); }
	static bool VSliderButton_Impl(const char* str_id, const ImVec2& size, float* v, float min, float max, const char* fmt, const char* top_label, const char* bot_label, bool* out_top, bool* out_bot) { return ImGui::VSliderButtonStyled(str_id, size, v, min, max, fmt, top_label, bot_label, out_top, out_bot); }

	// ==================================================
	// Version 5
	// ==================================================
	static void PushGamepadTweakFastDisabled_Impl() { ImGui::PushGamepadTweakFastDisabled(); }
	static void PopGamepadTweakFastDisabled_Impl() { ImGui::PopGamepadTweakFastDisabled(); }
	static void PushGamepadTweakSlowDisabled_Impl() { ImGui::PushGamepadTweakSlowDisabled(); }
	static void PopGamepadTweakSlowDisabled_Impl() { ImGui::PopGamepadTweakSlowDisabled(); }

	// ==================================================
	// Version 6
	// ==================================================
	static bool ColorButton_Impl(const char* desc_id, const ImVec4& col, int flags, const ImVec2& size, bool selected) { return ImGui::ColorButtonStyled(desc_id, col, flags, size, selected); }
	static bool ColorPicker3_Impl(const char* label, float col[3], int flags) { return ImGui::ColorPicker3Styled(label, col, flags); }
	static bool ColorPicker4_Impl(const char* label, float col[4], int flags, const float* ref_col) { return ImGui::ColorPicker4Styled(label, col, flags, ref_col); }

	static bool IsItemActivated_Impl() { return ImGui::IsItemActivated(); }
	static bool IsHotkeyEnabled_Impl() { return Hotkeys::Manager::GetSingleton()->IsEnabled(); }

	static float GetWindowScale_Impl() { return FUCKMan::GetSingleton()->GetCurrentWindowScale(); }
	static float GetWindowRotation_Impl() { return FUCKMan::GetSingleton()->GetCurrentWindowRotation(); }

	static void BeginStickyList_Impl(const char* str_id, float w, float h, bool border) { ImGui::BeginStickyList(str_id, ImVec2(w, h), border); }
	static void EndStickyList_Impl() { ImGui::EndStickyList(); }
	static bool StickyHeader_Impl(const char* label, bool* open, int count, int flags) { return ImGui::StickyHeader(label, open, count, flags); }

	static void RefreshTools_Impl() { FUCKMan::GetSingleton()->RefreshTools(); }
	static bool IsGameHUDHidden_Impl() { return FUCKMan::GetSingleton()->IsGameHUDHidden(); }
	static void EnumerateHUDWidgets_Impl(void* userdata, void (*callback)(const char*, const char*, const char*, void*)) { FUCKMan::GetSingleton()->EnumerateHUDWidgets(userdata, callback); }
	static void SetWindowAlphaOverride_Impl(const char* pluginName, const char* windowId, float alpha) { FUCKMan::GetSingleton()->SetWindowAlphaOverride(pluginName, windowId, alpha); }

	// ==================================================
	// Version 7
	// ==================================================
	static bool ComboWithKeyBadges_Impl(const char* label, int* current_item, const char* const* items, int items_count, int popup_max_height, const std::uint32_t* badgeKeys, int* hovered)
	{
		std::vector<std::string> vecItems;
		vecItems.reserve(items_count);
		for (int i = 0; i < items_count; ++i) vecItems.emplace_back(items[i]);

		std::span<const std::uint32_t> badges;
		if (badgeKeys && items_count > 0)
			badges = { badgeKeys, static_cast<std::size_t>(items_count) };

		return ImGui::ComboWithFilter(label, current_item, vecItems, popup_max_height, nullptr, nullptr, badges, hovered);
	}

	static bool BeginCameraSession_Impl(const CameraSessionOptions* options) { return MANAGER(Camera)->BeginSession(options); }
	static void EndCameraSession_Impl(ICameraClient* client) { MANAGER(Camera)->EndSession(client); }
	static bool IsCameraSessionActive_Impl(ICameraClient* client) { return MANAGER(Camera)->IsActive(client); }
	static bool IsCameraSessionPaused_Impl(ICameraClient* client) { return MANAGER(Camera)->IsPaused(client); }
	static void RevertCamera_Impl(ICameraClient* client) { MANAGER(Camera)->Revert(client); }
	static void UpdateCamera_Impl(ICameraClient* client, float interval) { MANAGER(Camera)->Update(client, interval); }
	static void MoveCamera_Impl(const CameraMove* move, InputDevice device, float mult)
	{
		if (move)
			MANAGER(Camera)->Move({ .panX = move->panX, .panZ = move->panZ, .zoom = move->zoom, .orbit = move->orbit }, device, mult);
	}
	static void ResetCamera_Impl(ICameraClient* client) { MANAGER(Camera)->Reset(client); }
	static bool IsCameraModified_Impl(ICameraClient* client) { return MANAGER(Camera)->IsModified(client); }
	static void SetCameraBodyFraming_Impl(ICameraClient* client, bool framed, const CameraScreenRect* rect, float margin) { MANAGER(Camera)->SetBodyFraming(client, framed, rect, margin); }
	static bool IsCameraBodyFramed_Impl(ICameraClient* client) { return MANAGER(Camera)->IsBodyFramed(client); }
	static bool GetCameraOffsets_Impl(ICameraClient* client, CameraOffsets* offsets) { return MANAGER(Camera)->GetOffsets(client, offsets); }
	static bool SetCameraOffsets_Impl(ICameraClient* client, const CameraOffsets* offsets) { return MANAGER(Camera)->SetOffsets(client, offsets); }
	static bool GetCameraPose_Impl(ICameraClient* client, CameraPose* pose) { return MANAGER(Camera)->GetPose(client, pose); }
	static bool SetCameraPose_Impl(ICameraClient* client, const CameraPose* pose) { return MANAGER(Camera)->SetPose(client, pose); }
	static bool GetCameraFov_Impl(float* horizontal, float* vertical)
	{
		float h = 0.0f, v = 0.0f;
		if (!Camera::Core::GetCurrentFov(h, v))
			return false;
		if (horizontal)
			*horizontal = h;
		if (vertical)
			*vertical = v;
		return true;
	}

	static bool SaveCameraPreset_Impl(ICameraClient* client, const char* name, bool withSubject) { return MANAGER(Camera)->SavePreset(client, name, withSubject); }
	static bool LoadCameraPreset_Impl(ICameraClient* client, const char* name) { return MANAGER(Camera)->LoadPreset(client, name); }
	static bool DeleteCameraPreset_Impl(ICameraClient* client, const char* name) { return MANAGER(Camera)->DeletePreset(client, name); }
	static int  GetCameraPresetCount_Impl(ICameraClient* client) { return MANAGER(Camera)->GetPresetCount(client); }
	static const char* GetCameraPresetName_Impl(ICameraClient* client, int index) { return MANAGER(Camera)->GetPresetName(client, index); }

	static bool DrawCameraPresets_Impl(ICameraClient* client, float width) { return MANAGER(Camera)->DrawPresets(client, width); }
	static bool DrawCameraSettings_Impl(int flags) { return MANAGER(Camera)->DrawSettings(static_cast<CameraSettingsFlags>(flags)); }
	static void DrawCameraHelpMarker_Impl(int flags, const char* extraKBM, const char* extraGP) { MANAGER(Camera)->DrawHelpMarker(static_cast<FUCK::CameraSessionFlags>(flags), extraKBM, extraGP); }

	static void SetActorFrozen_Impl(const char* pluginName, RE::Actor* actor, bool frozen) { MANAGER(Freeze)->SetFrozen(pluginName, actor, frozen); }
	static bool IsActorFrozen_Impl(RE::Actor* actor) { return MANAGER(Freeze)->IsFrozen(actor); }

	static int GetInputCaptureState_Impl()
	{
		using enum FUCK::InputCaptureState;

		if (!ImGui::Renderer::initialized.load()) {
			return static_cast<int>(kNone);
		}

		const auto  manager = FUCKMan::GetSingleton();
		const auto& io      = ImGui::GetIO();

		auto state = kNone;
		if (manager->IsOpen())
			state |= kMenu;
		// The console keeps the game's input even then, as FUCK's input hook lets it through, unless the menu was opened over it
		if (manager->IsInputBlocked() && !Input::Manager::ConsoleHasInput())
			state |= kGameInput;
		if (io.WantCaptureKeyboard)
			state |= kKeyboard;
		if (io.WantCaptureMouse)
			state |= kMouse;
		if (io.WantTextInput)
			state |= kTextInput;
		return static_cast<int>(state);
	}

	// ==================================================
	// Version 8
	// ==================================================
	static bool IsLineClear_Impl(RE::TESObjectREFR* around, const RE::NiPoint3* from, const RE::NiPoint3* to, const RE::TESObjectREFR* const* ignore, std::uint32_t count)
	{
		return !from || !to || Obstructions::IsLineClear(around, *from, *to, std::span(ignore, ignore ? count : 0));
	}

	static void UpdateObstructions_Impl(const char* pluginName, RE::Actor* subject, RE::Actor* alsoFramed, float interval, bool upperBody)
	{
		Obstructions::Update(Obstructions::OwnerOf(pluginName), interval, subject, alsoFramed, upperBody);
	}

	static void ClearObstructions_Impl(const char* pluginName) { Obstructions::Restore(Obstructions::OwnerOf(pluginName)); }
	static bool SetCameraSubject_Impl(ICameraClient* client, RE::Actor* subject, RE::Actor* alsoFramed) { return MANAGER(Camera)->SetSubject(client, subject, alsoFramed); }
	static bool IsCameraSubject_Impl(RE::Actor* actor) { return MANAGER(Camera)->IsSubject(actor); }
	static void SetItemPreviewHidden_Impl(const char* pluginName, bool preview, bool card)
	{
		ItemPreview::SetHidden(pluginName, preview ? ItemMenus::kAll : ItemMenus::kNone, card ? ItemMenus::kAll : ItemMenus::kNone);
	}
	static void SetAutoVanityBlockedBy_Impl(const char* pluginName, bool blocked) { FUCKMan::GetSingleton()->SetVanityBlockedBy(pluginName, blocked); }
	static void SetHardPauseBy_Impl(const char* pluginName, bool paused) { FUCKMan::GetSingleton()->SetHardPauseBy(pluginName, paused); }
	static void SetSoftPauseBy_Impl(const char* pluginName, bool paused) { FUCKMan::GetSingleton()->SetSoftPauseBy(pluginName, paused); }

	static void MoveCameraEx_Impl(const CameraMoveEx* move, InputDevice device, float mult)
	{
		if (!move)
			return;

		// Only what the caller's struct holds, so an older or newer one reads safely
		CameraMoveEx copy;
		std::memcpy(&copy, move, std::min<std::size_t>(move->size, sizeof(copy)));
		copy.size = sizeof(copy);
		MANAGER(Camera)->Move(copy, device, mult);
	}

	static void SavePluginSettings_Impl(const char* pluginName, const char* savedBy, bool keybinds, void* userdata, void (*callback)(CSimpleIniA&, void*))
	{
		SavePluginFile(pluginName, savedBy, keybinds, userdata, callback);
	}

	static void AddSettingsListener_Impl(void* userdata, void (*callback)(const char*, const char*, bool, void*)) { FUCKMan::GetSingleton()->AddSettingsListener(userdata, callback); }
	static void RemoveSettingsListener_Impl(void* userdata) { FUCKMan::GetSingleton()->RemoveSettingsListener(userdata); }
	static void SetActorFrozenEx_Impl(const char* pluginName, RE::Actor* actor, bool frozen, bool holdPhysics) { MANAGER(Freeze)->SetFrozen(pluginName, actor, frozen, holdPhysics); }
	static bool FaceCameraSubject_Impl(ICameraClient* client, bool afresh) { return MANAGER(Camera)->FaceSubject(client, afresh); }

	// ==================================================
	// Version 9
	// ==================================================
	static void SetCameraPartFraming_Impl(ICameraClient* client, const char* node, float size, bool sideView) { MANAGER(Camera)->SetPartFraming(client, node, size, sideView); }
	static void SetCameraUpperBody_Impl(ICameraClient* client, bool upperBody) { MANAGER(Camera)->SetUpperBody(client, upperBody); }
	static void SetCameraFramingHeld_Impl(ICameraClient* client, bool held) { MANAGER(Camera)->SetFramingHeld(client, held); }
	static void SetCameraFramingKeepsView_Impl(ICameraClient* client, bool keep) { MANAGER(Camera)->SetFramingKeepsView(client, keep); }
	static void AddCameraListener_Impl(void* userdata, void (*callback)(int, const char*, void*)) { MANAGER(Camera)->AddListener(userdata, callback); }
	static void RemoveCameraListener_Impl(void* userdata) { MANAGER(Camera)->RemoveListener(userdata); }

	static void AddThemedImage_Impl(void* tex, const ImVec2& min, const ImVec2& max, const ImVec2& u0, const ImVec2& u1, const ImVec4& col, float r, int corners)
	{
		if (auto* srv = GetSRV(tex))
			ImGui::AddThemedImage(ImGui::GetWindowDrawList(), reinterpret_cast<ImTextureID>(srv), ImRect(min, max), u0, u1, ImGui::ColorConvertFloat4ToU32(col), r, corners);
	}

	static void DrawThemedRectFilled_Impl(const ImVec2& min, const ImVec2& max, const ImVec4& col, float r, int corners) { ImGui::AddThemedRectFilled(ImGui::GetWindowDrawList(), ImRect(min, max), ImGui::ColorConvertFloat4ToU32(col), r, corners); }
	static void DrawThemedRect_Impl(const ImVec2& min, const ImVec2& max, const ImVec4& col, float r, float t) { ImGui::AddThemedRect(ImGui::GetWindowDrawList(), ImRect(min, max), ImGui::ColorConvertFloat4ToU32(col), r, t); }

	static void GetThemeColor_Impl(int which, float* r, float* g, float* b, float* a)
	{
		// By name, so the public order doesn't follow the theme's own
		using T = FUCK::ThemeColor;
		using U = ImGui::USER_STYLE;
		U style = U::kTabBorderActive;
		switch (static_cast<T>(which)) {
		case T::kTextHovered:         style = U::kTextHovered; break;
		case T::kHeaderText:          style = U::kHeaderText; break;
		case T::kNavHighlight:        style = U::kNavHighlight; break;
		case T::kSeparator:           style = U::kSeparator; break;
		case T::kTabBorder:           style = U::kTabBorder; break;
		case T::kTabBorderActive:     style = U::kTabBorderActive; break;
		case T::kWidgetBorder:        style = U::kWidgetBorder; break;
		case T::kWidgetBorderActive:  style = U::kWidgetBorderActive; break;
		}
		const ImVec4 col = ImGui::GetUserStyleColorVec4(style);
		*r = col.x;
		*g = col.y;
		*b = col.z;
		*a = col.w;
	}

	static bool ButtonEx_Impl(const char* label, bool selected, float minTextWidth)
	{
		ImGui::AddRowSpacing();
		return ImGui::OutlineButton(label, nullptr, selected, minTextWidth);
	}

	static bool BeginTabBarWithTrailing_Impl(const char* s, float w, int f) { return ImGui::BeginTabBarWithTrailing(s, w, f); }
	static bool BeginComboStyled_Impl(const char* id, const char* preview, float width, int itemCount) { return ImGui::BeginComboStyled(id, preview, width, itemCount); }
	static void EndCombo_Impl() { ImGui::EndCombo(); }
	static bool FavouriteSelectable_Impl(const char* label, bool selected, bool* favourite, int flags, const ImVec2& size) { return ImGui::FavouriteSelectable(label, selected, favourite, flags, size); }
	static void SetGamepadNavBlockedBy_Impl(const char* pluginName, bool blocked) { MANAGER(Input)->SetGamepadNavBlockedBy(pluginName, blocked); }

	static void BeginChildEx_Impl(const char* id, float w, float h, int childFlags, int windowFlags)
	{
		ImGui::BeginChildClearOfCorners(id, ImVec2(w, h), childFlags, windowFlags);
	}

	static ImGuiID NavPaneFocusKey() { return ImHashStr("##FUCK_NavPaneFocus"); }
	static ImGuiID NavPaneRequestKey() { return ImHashStr("##FUCK_NavPaneRequest"); }

	static ImGuiID BeginNavPane_Impl()
	{
		auto*     pane           = ImGui::GetCurrentWindow();
		auto&     g              = *ImGui::GetCurrentContext();
		auto&     storage        = pane->StateStorage;
		const int requestedFrame = storage.GetInt(NavPaneRequestKey(), -1);
		if (requestedFrame == g.FrameCount && g.NavWindow && !g.ActiveId && g.OpenPopupStack.empty() &&
			!pane->SkipItems && ImGui::IsWindowChildOf(g.NavWindow, pane->RootWindow, false)) {
			auto* remembered = ImGui::FindWindowByID(static_cast<ImGuiID>(storage.GetInt(NavPaneFocusKey())));
			auto* target     = remembered && remembered->WasActive ? remembered : pane;
			ImGui::FocusWindow(target);
			ImGui::NavInitWindow(target, false);
			ImGui::SetNavCursorVisible(true);
		}
		return pane->ID;
	}

	static void NavHandoff_Impl(ImGuiID left, ImGuiID right)
	{
		auto* leftPane  = ImGui::FindWindowByID(left);
		auto* rightPane = ImGui::FindWindowByID(right);
		auto& g         = *ImGui::GetCurrentContext();
		if (!leftPane || !rightPane || !g.NavWindow || !g.OpenPopupStack.empty())
			return;

		const bool onLeft  = ImGui::IsWindowChildOf(g.NavWindow, leftPane, false);
		const bool onRight = ImGui::IsWindowChildOf(g.NavWindow, rightPane, false);
		if (!onLeft && !onRight)
			return;

		auto* from = onLeft ? leftPane : rightPane;
		auto* to   = onLeft ? rightPane : leftPane;
		from->StateStorage.SetInt(NavPaneFocusKey(), static_cast<int>(g.NavWindow->ID));

		// If filtering or a tool change removed the restored item, let the pane pick a fresh default.
		if (from->StateStorage.GetInt(NavPaneRequestKey(), -1) == g.FrameCount && g.NavId && !g.NavIdIsAlive) {
			g.NavWindow->NavLastIds[ImGuiNavLayer_Main] = 0;
			from->StateStorage.SetInt(NavPaneRequestKey(), g.FrameCount + 1);
			return;
		}

		// Let controls and local navigation handle the key first. Only cross at the inside edge.
		if (g.ActiveId || g.IO.KeyMods || g.NavLayer != ImGuiNavLayer_Main ||
			g.NavMoveDir != (onLeft ? ImGuiDir_Right : ImGuiDir_Left) ||
			!ImGui::NavMoveRequestButNoResultYet() || !to->Active || to->SkipItems ||
			!(to->DC.NavLayersActiveMaskNext & (1 << ImGuiNavLayer_Main)))
			return;

		ImGui::NavMoveRequestCancel();
		// Restore before drawing the destination next frame, so a pane without focus history can pick a default.
		to->StateStorage.SetInt(NavPaneRequestKey(), g.FrameCount + 1);
	}

	static bool Card_Impl(const FUCK::CardDesc* desc, FUCK::CardResult* out)
	{
		if (!desc || desc->size == 0)
			return false;

		// Read only as much as the caller's version of the struct holds, so newer options keep their defaults
		FUCK::CardDesc options{};
		std::memcpy(&options, desc, std::min<std::size_t>(desc->size, sizeof(options)));
		options.size = sizeof(options);

		// An image still loading or failed shows as such, unless the caller said otherwise
		auto* srv = GetSRV(options.image);
		if (!srv && options.image && options.state == FUCK::ImageState::kNone)
			options.state = static_cast<FUCK::ImageState>(GetImageState_Impl(options.image));

		FUCK::CardResult result;
		const bool       clicked = ImGui::Card(options, reinterpret_cast<ImTextureID>(srv), result);
		if (out)
			*out = result;
		return clicked;
	}

	static float GetCardHeight_Impl(float side, float aspect, bool withName) { return ImGui::GetCardHeight(side, aspect, withName); }

	static bool CaptureFrame_Impl(const FUCK::CaptureRequest* request)
	{
		if (!request || request->size == 0)
			return false;

		FUCK::CaptureRequest options{};
		std::memcpy(&options, request, std::min<std::size_t>(request->size, sizeof(options)));
		if (!options.path || !*options.path)
			return false;

		ImGui::Capture::Queue({ options.min, options.max, options.outSize, SKSE::stl::utf8_to_utf16(options.path).value_or(L""), options.path, options.userdata, options.callback });
		return true;
	}

	static bool RenderModel_Impl(const FUCK::ModelRenderRequest* request)
	{
		if (!request || request->size == 0)
			return false;

		FUCK::ModelRenderRequest options{};
		std::memcpy(&options, request, std::min<std::size_t>(request->size, sizeof(options)));
		if (!options.model || !options.path || !*options.path || options.pixels == 0 || options.pixels > 4096)
			return false;

		ModelRender::Request queued{ RE::NiPointer<RE::NiAVObject>(options.model), SKSE::stl::utf8_to_utf16(options.path).value_or(L""), options.path, options.pixels,
			options.yaw, options.pitch, std::max(options.margin, 0.5f), options.transparent, options.userdata, options.callback };
		for (std::uint32_t i = 0; options.faceTint && i < options.faceTintCount; ++i) {
			const auto& layer = options.faceTint[i];
			if (layer.mask && *layer.mask)
				queued.faceTint.push_back({ layer.mask, { layer.colour[0], layer.colour[1], layer.colour[2], layer.colour[3] } });
		}
		queued.frameFace   = options.frameFace;
		queued.supersample = options.supersample;
		if (const auto* source = options.geometrySource; source && source->root) {
			queued.geometrySource.reset(source->root);
			if (source->node)
				queued.geometrySourceNode = source->node;
			if (source->referenceBone)
				queued.geometryReferenceBone = source->referenceBone;
		}
		ModelRender::Queue(std::move(queued));
		return true;
	}

	static bool DrawMeshes_Impl(const FUCK::MeshDrawRequest* request)
	{
		if (!request || request->size == 0)
			return false;

		FUCK::MeshDrawRequest options{};
		std::memcpy(&options, request, std::min<std::size_t>(request->size, sizeof(options)));
		return ModelRender::DrawMeshes(options);
	}

	static bool ReadMeshMaterial_Impl(void* shaderProperty, void* alphaProperty, FUCK::MeshDraw* out)
	{
		// Read into one of this version's own and handed back as far as the caller's reaches, so a later MeshDraw's options never write
		// past an older caller's. A size this version never had isn't a MeshDraw it knows, e.g. one built before MeshDraw carried its size
		if (!shaderProperty || !out || out->size != sizeof(FUCK::MeshDraw))
			return false;

		FUCK::MeshDraw local;
		std::memcpy(&local, out, std::min<std::size_t>(out->size, sizeof(local)));
		if (!ModelRender::ReadMeshMaterial(static_cast<RE::NiProperty*>(shaderProperty), static_cast<RE::NiProperty*>(alphaProperty), local))
			return false;
		const std::uint32_t size = out->size;
		local.size               = size;
		std::memcpy(out, &local, std::min<std::size_t>(size, sizeof(local)));
		return true;
	}

	static bool FilterBox_Impl(const char* label, const char* hint, char* buf, size_t bufSize, int flags)
	{
		return ImGui::FilterBox(label, hint, buf, bufSize, flags);
	}

	// ==================================================
	// Version 10
	// ==================================================
	static bool SetCameraStartView_Impl(ICameraClient* client, const CameraStartView* view) { return MANAGER(Camera)->SetStartView(client, view); }

	static bool IsFavourite_Impl(const char* plugin, const char* list, const char* name) { return FUCK::FavouritesManager::GetSingleton()->IsFavourited(plugin, list, name); }
	static void SetFavourite_Impl(const char* plugin, const char* list, const char* name, bool favourite) { FUCK::FavouritesManager::GetSingleton()->SetFavourite(plugin, list, name, favourite); }
	static void ForEachFavourite_Impl(const char* plugin, const char* list, void (*callback)(const char*, void*), void* userdata)
	{
		for (const auto& name : FUCK::FavouritesManager::GetSingleton()->GetFavourites(plugin, list))
			callback(name.c_str(), userdata);
	}

	// ==================================================
	// Version 11
	// ==================================================
	static bool SetCameraSubjectPose_Impl(ICameraClient* client, const CameraSubjectPose* pose) { return MANAGER(Camera)->SetSubjectPose(client, pose); }
	static bool GetCameraView_Impl(ICameraClient* client, CameraView* view) { return MANAGER(Camera)->GetView(client, view); }
	static bool SetCameraView_Impl(ICameraClient* client, const CameraView* view, bool eased) { return MANAGER(Camera)->SetView(client, view, eased); }
	static bool SetCameraSubjectYaw_Impl(ICameraClient* client, float yaw, bool eased) { return MANAGER(Camera)->SetSubjectYaw(client, yaw, eased); }
	static void ForgetRememberedCamera_Impl(const char* context)
	{
		if (context)
			MANAGER(Camera)->ForgetCamera(context);
	}

	static void SetItemDisplayHiddenIn_Impl(const char* pluginName, int preview, int card)
	{
		ItemPreview::SetHidden(pluginName, static_cast<ItemMenus>(preview & static_cast<int>(ItemMenus::kAll)), static_cast<ItemMenus>(card & static_cast<int>(ItemMenus::kAll)));
	}

	static bool TreeNodeWithTrailing_Impl(const char* label, float trailingWidth, int flags) { return ImGui::TreeNodeIcon(label, flags, trailingWidth); }
	static bool SmallButton_Impl(const char* label) { return ImGui::SmallOutlineButton(label); }
	static bool CheckboxGrid_Impl(const char* id, const char* title, const char* const* columns, int columnCount, const char* const* rows, int rowCount, bool* values, const char* const* tooltips)
	{
		return ImGui::CheckboxGrid(id, title, columns, columnCount, rows, rowCount, values, tooltips);
	}

	// ==================================================
	// Version 12
	// ==================================================
	static bool OpenTool_Impl(const char* pluginName, const char* toolName) { return FUCKMan::GetSingleton()->OpenTool(pluginName, toolName); }
	static bool EaseCamera_Impl(ICameraClient* client, float seconds) { return MANAGER(Camera)->EaseView(client, seconds); }

	// ==================================================
	// CreateInterface
	// ==================================================
	FUCK_Interface* CreateInterface()
	{
		static FUCK_Interface api = {
			.version = FUCK_API_VERSION,
			// Registration
			.RegisterTool     = RegisterTool_Impl,
			.RegisterWindow   = RegisterWindow_Impl,
			.UnregisterWindow = UnregisterWindow_Impl,
			// Display
			.GetResolutionScale         = GetResolutionScale_Impl,
			.GetGlobalScale             = GetGlobalScale_Impl,
			.GetUserScale               = GetUserScale_Impl,
			.GetDisplaySize             = GetDisplaySize_Impl,
			.TranslateScaleformToScreen = TranslateScaleformToScreen_Impl,
			.GetFont                    = GetFont_Impl,
			.PushFont                   = PushFont_Impl,
			.PopFont                    = PopFont_Impl,
			.SuspendRendering           = SuspendRendering_Impl,
			.SetMenuOpen                = SetMenuOpen_Impl,
			.IsMenuOpen                 = IsMenuOpen_Impl,
			// IO
			.GetDeltaTime  = GetDeltaTime_Impl,
			.GetTime       = GetTime_Impl,
			.GetMouseDelta = GetMouseDelta_Impl,
			.GetMousePos   = GetMousePos_Impl,
			.GetMouseWheel = GetMouseWheel_Impl,
			// Styling
			.PushStyleColor     = PushStyleColor_Impl,
			.PopStyleColor      = PopStyleColor_Impl,
			.PushStyleVar       = PushStyleVar_Impl,
			.PushStyleVarVec    = PushStyleVarVec_Impl,
			.PopStyleVar        = PopStyleVar_Impl,
			.GetStyleVar        = GetStyleVar_Impl,
			.GetStyleVarVec     = GetStyleVarVec_Impl,
			.GetStyleColorVec4  = GetStyleColorVec4_Impl,
			.SetWindowFontScale = SetWindowFontScale_Impl,
			// Layout
			.SetCursorPosX           = SetCursorPosX_Impl,
			.SetCursorPosY           = SetCursorPosY_Impl,
			.GetCursorPos            = GetCursorPos_Impl,
			.SetCursorPos            = SetCursorPos_Impl,
			.GetCursorScreenPos      = GetCursorScreenPos_Impl,
			.SetCursorScreenPos      = SetCursorScreenPos_Impl,
			.AlignTextToFramePadding = AlignTextToFramePadding_Impl,
			.GetContentRegionAvail   = GetContentRegionAvail_Impl,
			.CalcItemWidth           = CalcItemWidth_Impl,
			.CalcTextSize            = CalcTextSize_Impl,
			.GetItemRectMin          = GetItemRectMin_Impl,
			.GetItemRectMax          = GetItemRectMax_Impl,
			.SetNextItemWidth        = SetNextItemWidth_Impl,
			.SetNextItemOpen         = SetNextItemOpen_Impl,
			.Dummy                   = Dummy_Impl,
			.Spacing                 = Spacing_Impl,
			.Separator               = Separator_Impl,
			.SeparatorThick          = SeparatorThick_Impl,
			.SeparatorText           = SeparatorText_Impl,
			.GetColumnWidth          = GetColumnWidth_Impl,
			// Metrics
			.GetTextLineHeight            = GetTextLineHeight_Impl,
			.GetTextLineHeightWithSpacing = GetTextLineHeightWithSpacing_Impl,
			.GetFrameHeight               = GetFrameHeight_Impl,
			.GetFrameHeightWithSpacing    = GetFrameHeightWithSpacing_Impl,
			// Utils
			.LoadTranslation            = LoadTranslation_Impl,
			.GetTranslation             = GetTranslation_Impl,
			.SanitizePath               = SanitizePath_Impl,
			.GetPluginConfigPath        = GetPluginConfigPath_Impl,
			.LoadPluginINI              = LoadPluginINI_Impl,
			.SavePluginINI              = SavePluginINI_Impl,
			.LoadPluginINIDefaults      = LoadPluginINIDefaults_Impl,
			.LoadPluginKeybinds         = LoadPluginKeybinds_Impl,
			.SavePluginKeybinds         = SavePluginKeybinds_Impl,
			.LoadPluginKeybindsDefaults = LoadPluginKeybindsDefaults_Impl,
			.PushItemFlag               = PushItemFlag_Impl,
			.PopItemFlag                = PopItemFlag_Impl,
			.HelpMarker                 = HelpMarker_Impl,
			.PushID_Str                 = PushID_Str_Impl,
			.PushID_Int                 = PushID_Int_Impl,
			.PushID_Ptr                 = PushID_Ptr_Impl,
			.PopID                      = PopID_Impl,
			// Menu Events
			.AddMenuListener    = AddMenuListener_Impl,
			.RemoveMenuListener = RemoveMenuListener_Impl,
			// Assets
			.LoadImage         = LoadImage_Impl,
			.ReleaseImage      = ReleaseImage_Impl,
			.GetImageInfo      = GetImageInfo_Impl,
			.GetIconForKey     = GetIconForKey_Impl,
			.GetIconSizeForKey = GetIconSizeForKey_Impl,
			.Spinner           = Spinner_Impl,
			.DrawOverlay       = DrawOverlay_Impl,
			// Game Control
			.SetGameTimeFrozen    = SetGameTimeFrozen_Impl,
			.SetAutoVanityBlocked = SetAutoVanityBlocked_Impl,
			.SetHardPause         = SetHardPause_Impl,
			.SetSoftPause         = SetSoftPause_Impl,
			.ForceCursor          = ForceCursor_Impl,
			// Input
			.IsInputPressed       = IsInputPressed_Impl,
			.IsInputDown          = IsInputDown_Impl,
			.GetAnalogInput       = GetAnalogInput_Impl,
			.IsModifierPressed    = IsModifierPressed_Impl,
			.GetInputDevice       = GetInputDevice_Impl,
			.GetKeyName           = GetKeyName_Impl,
			.IsGamepadKey         = IsGamepadKey_Impl,
			.IsBinding            = IsBinding_Impl,
			.AbortBinding         = AbortBinding_Impl,
			.StartBinding         = StartBinding_Impl,
			.UpdateBinding        = UpdateBinding_Impl,
			.GetInputBind         = GetInputBind_Impl,
			.DrawManagedHotkey    = DrawManagedHotkey_Impl,
			.UpdateManagedHotkey  = UpdateManagedHotkey_Impl,
			.ProcessManagedHotkey = ProcessManagedHotkey_Impl,
			.IsManagedHotkeyDown  = IsManagedHotkeyDown_Impl,
			// Interaction
			.IsPopupOpen                = IsPopupOpen_Impl,
			.IsItemHovered              = IsItemHovered_Impl,
			.IsItemClicked              = IsItemClicked_Impl,
			.IsItemActive               = IsItemActive_Impl,
			.IsItemFocused              = IsItemFocused_Impl,
			.IsItemDeactivated          = IsItemDeactivated_Impl,
			.IsItemDeactivatedAfterEdit = IsItemDeactivatedAfterEdit_Impl,
			.IsAnyItemActive            = IsAnyItemActive_Impl,
			.IsAnyItemHovered           = IsAnyItemHovered_Impl,
			.IsWindowFocused            = IsWindowFocused_Impl,
			.IsWindowHovered            = IsWindowHovered_Impl,
			.IsMouseDown                = IsMouseDown_Impl,
			.IsMouseClicked             = IsMouseClicked_Impl,
			.IsMouseReleased            = IsMouseReleased_Impl,
			.IsKeyDown                  = IsKeyDown_Impl,
			.IsKeyPressed               = IsKeyPressed_Impl,
			.SetKeyboardFocusHere       = SetKeyboardFocusHere_Impl,
			.SetItemDefaultFocus        = SetItemDefaultFocus_Impl,
			.BeginDragDropSource        = BeginDragDropSource_Impl,
			.SetDragDropPayload         = SetDragDropPayload_Impl,
			.EndDragDropSource          = EndDragDropSource_Impl,
			.BeginDragDropTarget        = BeginDragDropTarget_Impl,
			.AcceptDragDropPayload      = AcceptDragDropPayload_Impl,
			.EndDragDropTarget          = EndDragDropTarget_Impl,
			// Drawing Primitives
			.DrawRect            = DrawRect_Impl,
			.DrawRectFilled      = DrawRectFilled_Impl,
			.DrawLine            = DrawLine_Impl,
			.DrawImage           = DrawImage_Impl,
			.DrawImageQuad       = DrawImageQuad_Impl,
			.AddImage            = AddImage_Impl,
			.DrawBackgroundImage = DrawBackgroundImage_Impl,
			.DrawBackgroundLine  = DrawBackgroundLine_Impl,
			.DrawBackgroundRect  = DrawBackgroundRect_Impl,
			// Screen primitives
			.DrawScreenRect       = DrawScreenRect_Impl,
			.DrawScreenRectFilled = DrawScreenRectFilled_Impl,
			.DrawScreenLine       = DrawScreenLine_Impl,
			// Windows
			.SetNextWindowPos       = SetNextWindowPos_Impl,
			.SetNextWindowSize      = SetNextWindowSize_Impl,
			.GetWindowPos           = GetWindowPos_Impl,
			.GetWindowSize          = GetWindowSize_Impl,
			.SetWindowPos           = SetWindowPos_Impl,
			.SetWindowSize          = SetWindowSize_Impl,
			.BeginWindow            = BeginWindow_Impl,
			.EndWindow              = EndWindow_Impl,
			.ExtendWindowPastBorder = ExtendWindowPastBorder_Impl,
			.BeginChild             = BeginChild_Impl,
			.EndChild               = EndChild_Impl,
			.TreeNode               = TreeNode_Impl,
			.TreePop                = TreePop_Impl,
			.BeginPopupContextItem  = BeginPopupContextItem_Impl,
			.EndPopup               = EndPopup_Impl,
			// Widgets
			.Button                 = Button_Impl,
			.InvisibleButton        = InvisibleButton_Impl,
			.Checkbox               = Checkbox_Impl,
			.Hotkey                 = Hotkey_Impl,
			.ToggleButton           = ToggleButton_Impl,
			.InputText              = InputText_Impl,
			.ColorEdit3             = ColorEdit3_Impl,
			.ColorEdit4             = ColorEdit4_Impl,
			.SliderFloat            = SliderFloat_Impl,
			.SliderInt              = SliderInt_Impl,
			.DragInt                = DragInt_Impl,
			.DragFloat              = DragFloat_Impl,
			.DragFloat2             = DragFloat2_Impl,
			.DragFloat3             = DragFloat3_Impl,
			.DragFloat4             = DragFloat4_Impl,
			.Combo                  = Combo_Impl,
			.ComboWithFilter        = ComboWithFilter_Impl,
			.ComboForm              = ComboForm_Impl,
			.ComboFormStr           = ComboFormStr_Impl,
			.Selectable             = Selectable_Impl,
			.GetTableSortSpecs      = GetTableSortSpecs_Impl,
			.Header                 = Header_Impl,
			.LeftLabel              = LeftLabel_Impl,
			.TextColored            = TextColored_Impl,
			.TextColoredWrapped     = TextColoredWrapped_Impl,
			.TextDisabled           = TextDisabled_Impl,
			.CenteredText           = CenteredText_Impl,
			.CenteredTextWithArrows = CenteredTextWithArrows_Impl,
			.ButtonIconWithLabel    = ButtonIconWithLabel_Impl,
			.ImageButton            = ImageButton_Impl,
			.Stepper                = Stepper_Impl,
			.BeginTabBar            = BeginTabBar_Impl,
			.EndTabBar              = EndTabBar_Impl,
			.BeginTabItem           = BeginTabItem_Impl,
			.EndTabItem             = EndTabItem_Impl,
			.BeginTable             = BeginTable_Impl,
			.EndTable               = EndTable_Impl,
			.TableSetupColumn       = TableSetupColumn_Impl,
			.TableNextRow           = TableNextRow_Impl,
			.TableNextColumn        = TableNextColumn_Impl,
			.TableHeadersRow        = TableHeadersRow_Impl,
			.TableSetBgColor        = TableSetBgColor_Impl,
			.Columns                = Columns_Impl,
			.NextColumn             = NextColumn_Impl,
			.SameLine               = SameLine_Impl,
			.CollapsingHeader       = CollapsingHeader_Impl,
			.BeginGroup             = BeginGroup_Impl,
			.EndGroup               = EndGroup_Impl,
			.BeginDisabled          = BeginDisabled_Impl,
			.EndDisabled            = EndDisabled_Impl,
			.IsWidgetFocused        = IsWidgetFocused_Impl,
			.SetTooltip             = SetTooltip_Impl,
			.Indent                 = Indent_Impl,
			.Unindent               = Unindent_Impl,
			.Text                   = Text_Impl,
			.TextWrapped            = TextWrapped_Impl,
			.TextUnformatted        = TextUnformatted_Impl,

			// Version 2
			.SeparatorVertical  = SeparatorVertical_Impl,
			.PushItemWidth      = PushItemWidth_Impl,
			.PopItemWidth       = PopItemWidth_Impl,
			.BeginTooltip       = BeginTooltip_Impl,
			.EndTooltip         = EndTooltip_Impl,
			.SetScrollHereY     = SetScrollHereY_Impl,
			.InputTextMultiline = InputTextMultiline_Impl,

			// Version 3
			.SetHotkeyEnabled         = SetHotkeyEnabled_Impl,
			.SetWindowFocus           = SetWindowFocus_Impl,
			.CloseCurrentPopup        = CloseCurrentPopup_Impl,
			.OpenPopup                = OpenPopup_Impl,
			.BeginPopup               = BeginPopup_Impl,
			.BeginPopupModal          = BeginPopupModal_Impl,
			.IsWindowAppearing        = IsWindowAppearing_Impl,
			.PushTextWrapPos          = PushTextWrapPos_Impl,
			.PopTextWrapPos           = PopTextWrapPos_Impl,
			.SetNavCursorVisible      = SetNavCursorVisible_Impl,
			.DrawCircle               = DrawCircle_Impl,
			.DrawCircleFilled         = DrawCircleFilled_Impl,
			.DrawScreenCircle         = DrawScreenCircle_Impl,
			.DrawScreenCircleFilled   = DrawScreenCircleFilled_Impl,
			.DrawQuad                 = DrawQuad_Impl,
			.DrawQuadFilled           = DrawQuadFilled_Impl,
			.DrawScreenQuad           = DrawScreenQuad_Impl,
			.DrawScreenQuadFilled     = DrawScreenQuadFilled_Impl,
			.DrawTriangle             = DrawTriangle_Impl,
			.DrawTriangleFilled       = DrawTriangleFilled_Impl,
			.DrawScreenTriangle       = DrawScreenTriangle_Impl,
			.DrawScreenTriangleFilled = DrawScreenTriangleFilled_Impl,
			.TreeNodeEx               = TreeNodeEx_Impl,

			// Version 4
			.WorldToScreenLoc       = WorldToScreenLoc_Impl,
			.AddWindowListener      = AddWindowListener_Impl,
			.RemoveWindowListener   = RemoveWindowListener_Impl,
			.IsPluginWindowOpen     = IsPluginWindowOpen_Impl,
			.TableSetupScrollFreeze = TableSetupScrollFreeze_Impl,
			.TableSetColumnIndex    = TableSetColumnIndex_Impl,
			.TableGetColumnIndex    = TableGetColumnIndex_Impl,
			.TableGetRowIndex       = TableGetRowIndex_Impl,
			.TableGetColumnCount    = TableGetColumnCount_Impl,
			.GetScrollX             = GetScrollX_Impl,
			.GetScrollY             = GetScrollY_Impl,
			.GetScrollMaxX          = GetScrollMaxX_Impl,
			.GetScrollMaxY          = GetScrollMaxY_Impl,
			.SetScrollX             = SetScrollX_Impl,
			.SetScrollY             = SetScrollY_Impl,
			.SliderAngle            = SliderAngle_Impl,
			.VSliderFloat           = VSliderFloat_Impl,
			.VSliderButton          = VSliderButton_Impl,

			// Version 5
			.PushGamepadTweakFastDisabled = PushGamepadTweakFastDisabled_Impl,
			.PopGamepadTweakFastDisabled  = PopGamepadTweakFastDisabled_Impl,
			.PushGamepadTweakSlowDisabled = PushGamepadTweakSlowDisabled_Impl,
			.PopGamepadTweakSlowDisabled  = PopGamepadTweakSlowDisabled_Impl,

			// Version 6
			.ColorButton            = ColorButton_Impl,
			.ColorPicker3           = ColorPicker3_Impl,
			.ColorPicker4           = ColorPicker4_Impl,
			.IsItemActivated        = IsItemActivated_Impl,
			.IsHotkeyEnabled        = IsHotkeyEnabled_Impl,
			.GetWindowScale         = GetWindowScale_Impl,
			.GetWindowRotation      = GetWindowRotation_Impl,
			.BeginStickyList        = BeginStickyList_Impl,
			.EndStickyList          = EndStickyList_Impl,
			.StickyHeader           = StickyHeader_Impl,
			.RefreshTools           = RefreshTools_Impl,
			.IsGameHUDHidden        = IsGameHUDHidden_Impl,
			.EnumerateHUDWidgets    = EnumerateHUDWidgets_Impl,
			.SetWindowAlphaOverride = SetWindowAlphaOverride_Impl,

			// Version 7
			.ComboWithKeyBadges    = ComboWithKeyBadges_Impl,
			.BeginCameraSession    = BeginCameraSession_Impl,
			.EndCameraSession      = EndCameraSession_Impl,
			.IsCameraSessionActive = IsCameraSessionActive_Impl,
			.IsCameraSessionPaused = IsCameraSessionPaused_Impl,
			.RevertCamera          = RevertCamera_Impl,
			.UpdateCamera          = UpdateCamera_Impl,
			.MoveCamera            = MoveCamera_Impl,
			.ResetCamera           = ResetCamera_Impl,
			.IsCameraModified      = IsCameraModified_Impl,
			.SetCameraBodyFraming  = SetCameraBodyFraming_Impl,
			.IsCameraBodyFramed    = IsCameraBodyFramed_Impl,
			.GetCameraOffsets      = GetCameraOffsets_Impl,
			.SetCameraOffsets      = SetCameraOffsets_Impl,
			.GetCameraPose         = GetCameraPose_Impl,
			.SetCameraPose         = SetCameraPose_Impl,
			.GetCameraFov          = GetCameraFov_Impl,
			.SaveCameraPreset      = SaveCameraPreset_Impl,
			.LoadCameraPreset      = LoadCameraPreset_Impl,
			.DeleteCameraPreset    = DeleteCameraPreset_Impl,
			.GetCameraPresetCount  = GetCameraPresetCount_Impl,
			.GetCameraPresetName   = GetCameraPresetName_Impl,
			.DrawCameraPresets     = DrawCameraPresets_Impl,
			.DrawCameraSettings    = DrawCameraSettings_Impl,
			.DrawCameraHelpMarker  = DrawCameraHelpMarker_Impl,
			.SetActorFrozen        = SetActorFrozen_Impl,
			.IsActorFrozen         = IsActorFrozen_Impl,
			.RequestImage          = RequestImage_Impl,
			.GetImageState         = GetImageState_Impl,
			.GetInputCaptureState  = GetInputCaptureState_Impl,

			// Version 8
			.IsLineClear            = IsLineClear_Impl,
			.UpdateObstructions     = UpdateObstructions_Impl,
			.ClearObstructions      = ClearObstructions_Impl,
			.SetCameraSubject       = SetCameraSubject_Impl,
			.IsCameraSubject        = IsCameraSubject_Impl,
			.SetItemPreviewHidden   = SetItemPreviewHidden_Impl,
			.SetAutoVanityBlockedBy = SetAutoVanityBlockedBy_Impl,
			.SetHardPauseBy         = SetHardPauseBy_Impl,
			.SetSoftPauseBy         = SetSoftPauseBy_Impl,
			.MoveCameraEx           = MoveCameraEx_Impl,
			.SavePluginSettings     = SavePluginSettings_Impl,
			.AddSettingsListener    = AddSettingsListener_Impl,
			.RemoveSettingsListener = RemoveSettingsListener_Impl,
			.SetActorFrozenEx       = SetActorFrozenEx_Impl,
			.FaceCameraSubject      = FaceCameraSubject_Impl,

			// Version 9
			.SetCameraPartFraming      = SetCameraPartFraming_Impl,
			.SetCameraUpperBody        = SetCameraUpperBody_Impl,
			.SetCameraFramingHeld      = SetCameraFramingHeld_Impl,
			.SetCameraFramingKeepsView = SetCameraFramingKeepsView_Impl,
			.AddCameraListener         = AddCameraListener_Impl,
			.RemoveCameraListener      = RemoveCameraListener_Impl,
			.AddThemedImage            = AddThemedImage_Impl,
			.DrawThemedRectFilled      = DrawThemedRectFilled_Impl,
			.DrawThemedRect            = DrawThemedRect_Impl,
			.GetThemeColor             = GetThemeColor_Impl,
			.ButtonEx                  = ButtonEx_Impl,
			.BeginTabBarWithTrailing   = BeginTabBarWithTrailing_Impl,
			.BeginComboStyled          = BeginComboStyled_Impl,
			.EndCombo                  = EndCombo_Impl,
			.FavouriteSelectable       = FavouriteSelectable_Impl,
			.SetGamepadNavBlockedBy    = SetGamepadNavBlockedBy_Impl,
			.BeginChildEx              = BeginChildEx_Impl,
			.BeginNavPane              = BeginNavPane_Impl,
			.NavHandoff                = NavHandoff_Impl,
			.Card                      = Card_Impl,
			.GetCardHeight             = GetCardHeight_Impl,
			.CaptureFrame              = CaptureFrame_Impl,
			.RenderModel               = RenderModel_Impl,
			.DrawMeshes                = DrawMeshes_Impl,
			.ReadMeshMaterial          = ReadMeshMaterial_Impl,
			.FilterBox                 = FilterBox_Impl,

			// Version 10
			.SetCameraStartView        = SetCameraStartView_Impl,
			.IsFavourite               = IsFavourite_Impl,
			.SetFavourite              = SetFavourite_Impl,
			.ForEachFavourite          = ForEachFavourite_Impl,

			// Version 11
			.SetCameraSubjectPose      = SetCameraSubjectPose_Impl,
			.GetCameraView             = GetCameraView_Impl,
			.SetCameraView             = SetCameraView_Impl,
			.SetCameraSubjectYaw       = SetCameraSubjectYaw_Impl,
			.ForgetRememberedCamera    = ForgetRememberedCamera_Impl,
			.SetItemDisplayHiddenIn    = SetItemDisplayHiddenIn_Impl,
			.TreeNodeWithTrailing      = TreeNodeWithTrailing_Impl,
			.SmallButton               = SmallButton_Impl,
			.CheckboxGrid              = CheckboxGrid_Impl,

			// Version 12
			.OpenTool                  = OpenTool_Impl,
			.EaseCamera                = EaseCamera_Impl
		};
		return &api;
	}
}
