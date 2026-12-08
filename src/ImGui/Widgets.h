#pragma once

#include "FUCK-Man.h"

#include "Audio.h"
#include "Renderer.h"
#include "Styles.h"
#include "Util.h"

namespace IconFont
{
	struct IconTexture;
}

namespace ImGui
{
	// --- Safe Type Mappers for Templates ---
	namespace detail
	{
		template <typename T>
		constexpr ImGuiDataType GetDataType()
		{
			if constexpr (std::is_same_v<T, float>)
				return ImGuiDataType_Float;
			else if constexpr (std::is_same_v<T, double>)
				return ImGuiDataType_Double;
			else if constexpr (std::is_same_v<T, int8_t>)
				return ImGuiDataType_S8;
			else if constexpr (std::is_same_v<T, uint8_t>)
				return ImGuiDataType_U8;
			else if constexpr (std::is_same_v<T, int16_t>)
				return ImGuiDataType_S16;
			else if constexpr (std::is_same_v<T, uint16_t>)
				return ImGuiDataType_U16;
			else if constexpr (std::is_same_v<T, int32_t>)
				return ImGuiDataType_S32;
			else if constexpr (std::is_same_v<T, uint32_t>)
				return ImGuiDataType_U32;
			else if constexpr (std::is_same_v<T, int64_t>)
				return ImGuiDataType_S64;
			else if constexpr (std::is_same_v<T, uint64_t>)
				return ImGuiDataType_U64;
			else
				return ImGuiDataType_S32;
		}

		template <typename T>
		constexpr const char* GetDefaultFormat()
		{
			if constexpr (std::is_floating_point_v<T>)
				return "%.2f";
			else if constexpr (std::is_signed_v<T>)
				return "%d";
			else
				return "%u";
		}
	}

	enum class IconDirection
	{
		kRight,  // >
		kDown,   // v
		kLeft,   // <
		kUp      // ^
	};

	void DrawArrowIcon(ImDrawList* drawList, ImVec2 pos, ImVec2 size, ImU32 color, IconDirection direction);

	struct ArrowIconParams
	{
		ImVec2 drawSize;  // final draw dimensions, orientation-swapped
		float  offsetY;   // vertical centring offset within rowH
	};

	inline ArrowIconParams CalcArrowIconParams(float iconAspect, bool pointsDown, float rowH,
		float baseSize = 30.0f, float userScale = 1.0f)
	{
		float scaledH = baseSize * userScale;

		// Prevent the icon from vertically overflowing the row it's placed in
		float maxH = std::max(1.0f, rowH - 4.0f);
		if (scaledH > maxH) {
			scaledH = maxH;
		}

		float scaledW = scaledH * iconAspect;

		ArrowIconParams p;
		// When pointing down/up the texture is rotated 90°, so physical W and H
		// are swapped to keep the icon from stretching.
		p.drawSize = pointsDown ? ImVec2(scaledH, scaledW) : ImVec2(scaledW, scaledH);
		p.offsetY  = (rowH - p.drawSize.y) * 0.5f;
		return p;
	}

	// Cache Management
	void ClearFormCaches();

	// Themed Corners: whether the theme turns rounded corners inwards ("Invert Corners"),
	// and AddRectFilled / AddRect that follow it. Exactly the ImDrawList versions while it's off
	bool UseInvertedCorners();
	void AddThemedRectFilled(ImDrawList* a_drawList, const ImRect& a_bb, ImU32 a_col, float a_rounding, ImDrawFlags a_flags = ImDrawFlags_None);
	void AddThemedRect(ImDrawList* a_drawList, const ImRect& a_bb, ImU32 a_col, float a_rounding, float a_thickness = 1.0f);
	// A picture clipped to the same shape, so it can fill a themed frame edge to edge rather than sit inside it
	void AddThemedImage(ImDrawList* a_drawList, ImTextureID a_tex, const ImRect& a_bb, const ImVec2& a_uv0, const ImVec2& a_uv1, ImU32 a_col, float a_rounding, ImDrawFlags a_flags = ImDrawFlags_None);

	enum class ThemedWindow
	{
		kWindow,
		kChild,
		kPopup  // Popups and tooltips, which take the popup rounding and background
	};

	// ImGui only rounds a window's corners outwards. With inverted corners, call PushThemedWindowBg() just before Begin(), BeginChild(),
	// or a popup's or tooltip's begin, with the kind of window it is, and PopThemedWindowBg() straight after it, whatever it returned. ImGui
	// then leaves the background, border, and resize grip out, and they're drawn inverted instead. Returns false when there's nothing to invert
	bool PushThemedWindowBg(ThemedWindow a_kind = ThemedWindow::kWindow);
	void PopThemedWindowBg(bool a_pushed);

	// BeginChild() whose corners follow the theme. Pair with EndChild() as usual
	bool BeginChildThemed(const char* a_id, const ImVec2& a_size = ImVec2(0, 0), ImGuiChildFlags a_childFlags = ImGuiChildFlags_None, ImGuiWindowFlags a_windowFlags = ImGuiWindowFlags_None);

	// BeginChildThemed() whose padding grows with deep cut-away corners, so a bordered child's contents stay clear of them.
	// For plugins' children and lists, whose contents don't allow for the corners themselves
	bool BeginChildClearOfCorners(const char* a_id, const ImVec2& a_size = ImVec2(0, 0), ImGuiChildFlags a_childFlags = ImGuiChildFlags_None, ImGuiWindowFlags a_windowFlags = ImGuiWindowFlags_None);

	// BeginTooltip() whose corners follow the theme. Pair with EndTooltip() as usual
	bool BeginTooltipThemed();

	// BeginPopup() whose corners follow the theme, keeping a size set with SetNextWindowSize() and scrolling within it.
	// Pair with EndPopup() as usual
	bool BeginPopupThemed(const char* a_id, ImGuiWindowFlags a_flags = ImGuiWindowFlags_None);

	// BeginCombo() whose dropdown's corners follow the theme. Pair with EndCombo() as usual
	bool BeginComboThemed(const char* a_label, const char* a_preview, ImGuiComboFlags a_flags = ImGuiComboFlags_None);
	// ComboStyled()'s box with no label, whose rows the caller draws, for a list Combo() can't hold: rows disabled or with
	// tooltips of their own. Sized for a_itemCount rows. Pair a true return with EndCombo()
	bool BeginComboStyled(const char* a_id, const char* a_preview, float a_width, int a_itemCount);

	// How far inverted corners cut into the current window's edges, so things along them can move in clear. 0 otherwise
	float GetWindowCornerInset();

	// Fills a_rect, leaving out any part of it in the current window's cut-away corners. A plain fill otherwise
	void AddRectFilledInWindow(ImDrawList* a_drawList, const ImRect& a_rect, ImU32 a_col);

	// Combo Boxes
	bool ComboStyled(const char* label, int* current_item, const char* const* items, int items_count, int popup_max_height_in_items = -1);
	// a_badgeKeys: a key per item whose icon is drawn at the row's end (0 for none). a_hovered: the hovered or focused item while open, else -1
	bool ComboWithFilter(const char* label, int* current_item, std::span<const std::string> items, int popup_max_height_in_items = -1, const Set<std::string>* a_favourites = nullptr, std::string* a_favToggled = nullptr, std::span<const std::uint32_t> a_badgeKeys = {}, int* a_hovered = nullptr);
	bool ComboForm(const char* label, RE::FormID* currentFormID, RE::FormType formType);
	bool ComboFormStr(const char* label, std::string* currentEdid, RE::FormType formType);

	// Sticky List
	void BeginStickyList(const char* str_id, const ImVec2& size = ImVec2(0, 0), bool border = true);
	bool StickyHeader(const char* label, bool* open = nullptr, int count = -1, int flags = 0);  // Draw the rows when true
	void EndStickyList();

	// Core Widgets
	bool SelectableStyled(const char* label, bool selected = false, int flags = 0, const ImVec2& size = ImVec2(0, 0));
	// SelectableStyled with a favourite star at its end, toggling *a_favourite. Returns a click on the row, not on its star
	bool FavouriteSelectable(const char* label, bool selected, bool* a_favourite, int flags = 0, const ImVec2& size = ImVec2(0, 0));

	// A row's favourite star, as the sidebar, combo rows and FavouriteSelectable draw it: where it sits, a_rightInset in from the row's
	// right end with its glyph's ink on the row's middle, and whether the mouse is on it, a little either side taking its click too.
	// Placed before drawing the row's own item, so a click there can be kept from the row
	struct FavouriteStar
	{
		ImVec2 pos;
		float  size    = 0.0f;
		float  width   = 0.0f;
		bool   hovered = false;
	};
	FavouriteStar PlaceFavouriteStar(const ImRect& a_row, float a_size, float a_rightInset, float a_hitPad, ImFont* a_font = nullptr);
	// Gold for a favourite, yellow under the mouse, else faint
	void DrawFavouriteStar(ImDrawList* a_drawList, const FavouriteStar& a_star, bool a_favourite, ImFont* a_font = nullptr);

	// FUCK::Card(), with the desc's image already turned into a texture, or none while it isn't ready
	bool  Card(const FUCK::CardDesc& a_desc, ImTextureID a_tex, FUCK::CardResult& a_out);
	float GetCardHeight(float a_side, float a_aspect, bool a_withName);
	bool  CheckBox(const char* label, bool* a_toggle, bool alignFar = true, bool labelLeft = true);
	// a_values is a_rowCount by a_columnCount, row by row, and a_tooltips one for each column or null
	bool  CheckboxGrid(const char* id, const char* title, const char* const* columns, int columnCount, const char* const* rows, int rowCount, bool* a_values, const char* const* a_tooltips = nullptr);
	bool  ToggleButton(const char* label, bool* v, bool alignFar = true, bool labelLeft = true);
	bool  ButtonIconWithLabelStyled(const char* label, void* tex, const ImVec2& size, bool alignFar = true, bool labelLeft = true);
	bool  Hotkey(const char* label, std::uint32_t key, std::int32_t modifier, std::int32_t modifier2, bool alignFar = true, bool labelLeft = true, bool flashing = false, bool alwaysHighlight = false, float iconScale = 1.0f);
	bool  DrawManagedHotkey(const char* label, FUCK::ManagedHotkey& h, FUCK::HotkeyFlags flags, float iconScale = 1.0f, float labelScale = 1.0f);

	// Specialised Inputs
	bool FilterBox(const char* label, const char* hint, char* buf, size_t buf_size, ImGuiInputTextFlags flags = 0);
	bool InputTextStyled(const char* label, char* buf, size_t buf_size, int flags = 0);
	bool ColorEdit3Styled(const char* label, float col[3], int flags = 0);
	bool ColorEdit4Styled(const char* label, float col[4], int flags = 0);
	bool ColorButtonStyled(const char* desc_id, const ImVec4& col, int flags = 0, const ImVec2& size = ImVec2(0, 0), bool selected = false);
	bool ColorPicker3Styled(const char* label, float col[3], int flags = 0);
	bool ColorPicker4Styled(const char* label, float col[4], int flags = 0, const float* ref_col = nullptr);
	void Stepper(const char* label, const char* text, bool* outLeft, bool* outRight);

	bool DragFloat2Styled(const char* label, float v[2], float speed, float min, float max, const char* fmt);
	bool DragFloat3Styled(const char* label, float v[3], float speed, float min, float max, const char* fmt);
	bool DragFloat4Styled(const char* label, float v[4], float speed, float min, float max, const char* fmt);
	bool SliderAngleStyled(const char* label, float* v_rad, float v_degrees_min = -360.0f, float v_degrees_max = +360.0f, const char* format = "%.0f deg");
	bool VSliderFloatStyled(const char* label, const ImVec2& size, float* v, float v_min, float v_max, const char* format);
	bool VSliderButtonStyled(const char* str_id, const ImVec2& slider_size, float* v, float v_min, float v_max, const char* format, const char* top_label, const char* bottom_label, bool* out_top_pressed, bool* out_bottom_pressed);

	// Gamepad Tweak Modifiers (RB = fast, LB = slow) for sliders and drags
	void PushGamepadTweakFastDisabled();
	void PopGamepadTweakFastDisabled();
	void PushGamepadTweakSlowDisabled();
	void PopGamepadTweakSlowDisabled();

	// Navigation
	bool BeginTabBarEx(const char* str_id, ImGuiTabBarFlags flags = 0);
	bool BeginTabBarWithTrailing(const char* str_id, float a_trailingWidth, ImGuiTabBarFlags flags = 0);
	bool BeginTabItemEx(const char* label, ImGuiTabItemFlags flags = 0);
	bool OutlineButton(const char* label, bool* wasFocused = nullptr, bool selected = false, float minTextWidth = 0.0f);
	// OutlineButton() as tall as a tree node's row, to sit on one, e.g. after TreeNodeIcon() with room kept for it
	bool SmallOutlineButton(const char* label);
	// a_rightReserve keeps room at the row's right end, e.g. for a count, which a long label is cut short with "..." to clear
	bool CollapsingHeaderIcon(const char* label, int flags = 0, float a_rightReserve = 0.0f, bool a_addRowSpacing = true);
	// a_trailingWidth keeps room at the row's right end for an item of your own, which SameLine() then puts there
	bool TreeNodeIcon(const char* label, int flags = 0, float a_trailingWidth = 0.0f);

	// Helpers
	std::tuple<bool, bool, bool> CenteredTextWithArrows(const char* label, std::string_view centerText);
	void                         DrawWidgetBorder(ImDrawList* drawList, const ImRect& bb, bool isActiveOrHovered, float rounding, bool allowInverted = true);
	void                         DrawTabBorder(ImDrawList* drawList, const ImRect& bb, bool isActiveOrHovered, float rounding);
	inline void                  LeftLabel(const char* label) { LeftAlignedTextImpl(label); }

	bool DragScalarEx(const char* label, ImGuiDataType data_type, void* p_data, float v_speed, const void* p_min, const void* p_max, const char* format, ImGuiSliderFlags flags);

	template <class T>
	bool DragOnHover(const char* label, T* v, float v_speed = 1.0f, T v_min = 0, T v_max = 100, const char* format = nullptr, ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp)
	{
		float scale      = ImGui::GetFontSize() / 30.0f;
		float borderSize = GetUserStyleVar(USER_STYLE::kButtonBorderSize);
		float padX       = std::max(GetStyle().FramePadding.x, borderSize + (8.0f * scale));
		float padY       = 7.0f * scale;

		PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, padY));

		const auto newLabel = LeftAlignedText(label);

		// Force black background to match Combos
		PushStyleColor(ImGuiCol_FrameBg, GetUserStyleColorU32(USER_STYLE::kComboBoxTextBox));
		PushStyleColor(ImGuiCol_FrameBgHovered, GetUserStyleColorU32(USER_STYLE::kComboBoxTextBox));
		PushStyleColor(ImGuiCol_FrameBgActive, GetUserStyleColorU32(USER_STYLE::kComboBoxTextBox));
		PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);  // Suppress Native Borders

		bool result = DragScalarEx(newLabel.c_str(), detail::GetDataType<T>(), v, v_speed, &v_min, &v_max, format ? format : detail::GetDefaultFormat<T>(), flags);
		if (result)
			PlayAudio(Audio::kPrevNext);

		ActivateOnHover();
		PopStyleVar(2);
		PopStyleColor(3);
		return result;
	}

	bool ThinSliderScalar(const char* label, ImGuiDataType data_type, void* p_data, const void* p_min, const void* p_max, const char* format, ImGuiSliderFlags flags);

	template <class T>
	bool Slider(const char* label, T* v, T v_min, T v_max, const char* format = nullptr, ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp)
	{
		float scale      = ImGui::GetFontSize() / 30.0f;
		float borderSize = GetUserStyleVar(USER_STYLE::kButtonBorderSize);
		float padX       = std::max(GetStyle().FramePadding.x, borderSize + (8.0f * scale));
		float padY       = 7.0f * scale;

		PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, padY));

		const auto newLabel = LeftAlignedText(label);

		// Force black background to match Combos
		PushStyleColor(ImGuiCol_FrameBg, GetUserStyleColorU32(USER_STYLE::kComboBoxTextBox));
		PushStyleColor(ImGuiCol_FrameBgHovered, GetUserStyleColorU32(USER_STYLE::kComboBoxTextBox));
		PushStyleColor(ImGuiCol_FrameBgActive, GetUserStyleColorU32(USER_STYLE::kComboBoxTextBox));
		PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);  // Suppress Native Borders

		bool result = ThinSliderScalar(newLabel.c_str(), detail::GetDataType<T>(), v, &v_min, &v_max, format ? format : detail::GetDefaultFormat<T>(), flags);
		if (result)
			PlayAudio(Audio::kPrevNext);

		ActivateOnHover();
		PopStyleVar(2);
		PopStyleColor(3);
		return result;
	}
}
