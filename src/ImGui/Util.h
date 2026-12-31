#pragma once

namespace ImGui
{
	void ExtendWindowPastBorder();
	void SeparatorThick();

	void        LeftAlignedTextImpl(const char* label);
	ImFont*     GetLabelFont();
	bool        IsRowLit(const ImRect& a_row);
	ImU32       GetLabelColour(bool a_lit);
	void        DrawRowHighlight(const ImRect& a_row);
	std::string LeftAlignedText(const char* label);
	void        CenteredText(const char* label, bool vertical = false);
	void        TextColoredWrapped(const ImVec4& col, std::string_view text);
	void        TextWrappedEx(const char* text);
	void        DrawFormattedText(const char* text);

	// Cuts a_text (up to a_end) to fit a_maxW, with "..." at the end. a_cut is whether it was cut
	std::string FitTextToWidth(const char* a_text, const char* a_end, float a_maxW, bool* a_cut = nullptr);
	void        Header(const char* label);

	void Spinner(const char* label, float radius, float thickness, const ImVec4& color);
	void HelpMarker(const char* desc);
	void SetTooltipEx(const char* fmt);
	// Puts the next tooltip beside a gamepad-focused item, so it doesn't cover it. Call before BeginTooltip()
	void PlaceTooltipBesideItem(const ImRect& a_item);

	// Shows a picture large over the text of this frame's tooltip, e.g. a hovered card's
	void  SetTooltipPicture(ImTextureID a_texture, const ImVec2& a_size);
	float DrawTooltipPicture();  // its width, or 0 without one

	ImU32  GetInteractiveColor(ImGuiCol base, ImGuiCol hovered, ImGuiCol active);
	ImVec4 GetInteractiveColorVec4(ImGuiCol base, ImGuiCol hovered, ImGuiCol active);
	ImU32  GetDynamicTextColor(bool highlighted);

	bool FramelessImageButton(const char* str_id, ImTextureID user_texture_id, const ImVec2& image_size, const ImVec2& uv0 = ImVec2(0, 0), const ImVec2& uv1 = ImVec2(1, 1), const ImVec4& bg_col = ImVec4(0, 0, 0, 0), const ImVec4& tint_col = ImVec4(1, 1, 1, 1));
	bool AlignedImage(ID3D11ShaderResourceView* texID, const ImVec2& texture_size, const ImVec2& min, const ImVec2& max, const ImVec2& align, ImU32 color);

	bool IsItemSelected();

	bool IsWidgetFocused();
	bool IsWidgetFocused(std::string_view label);
	bool IsWidgetFocused(ImGuiID id);

	bool ActivateOnHover();
	void UnfocusOnEscape();
	void ClearNavState();

	void Spacing(std::uint32_t a_numSpaces);

	ImVec2 GetNativeViewportSize();
	ImVec2 TranslateScaleformToScreen(float stageX, float stageY);

	// The gap above a row. Skipped on the same line as another item, or at the start of a window
	void AddRowSpacing();

	// Scale factor from the current font size, so custom widgets follow ImGui::PushFont and FUCK::PushScale
	inline float GetDynamicWidgetScale()
	{
		// 30.0f is FUCK's standard unscaled font size
		return ImGui::GetFontSize() / 30.0f;
	}
}
