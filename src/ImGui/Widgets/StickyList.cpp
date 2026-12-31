#include "ImGui/Util.h"
#include "ImGui/Widgets.h"

namespace ImGui
{
	namespace
	{
		struct Section
		{
			std::string label;
			int         count    = -1;       // Drawn on the right of the header. Negative for none
			ImGuiID     stateId  = 0;        // Where CollapsingHeaderIcon stores the open state
			bool*       userOpen = nullptr;  // The caller's own open state, if they passed one
			ImVec2      min;                 // Top left of the header
			float       height = 0.0f;

			// The caller can pop these before EndStickyList() draws the pinned copy
			ImFont* font         = nullptr;
			float   fontSizeBase = 0.0f;
			ImVec2  framePadding;
			ImVec2  itemInnerSpacing;
			float   frameRounding = 0.0f;
		};

		struct StickyList
		{
			ImGuiWindow* window  = nullptr;
			float        viewTop = 0.0f;  // Top of the visible area, where a stuck header goes

			// Section being drawn
			Section current;
			bool    inSection  = false;
			bool    canStick   = false;  // Open, with its header scrolled past the top
			bool    clipPushed = false;
			float   indent     = 0.0f;  // Undone when the section ends

			// The section whose header is stuck, drawn last by EndStickyList()
			Section stuck;
			float   stuckBottom = 0.0f;  // Where its rows end, so the next header can push it up
			bool    hasStuck    = false;
		};

		// A stack, so lists can be nested
		std::vector<StickyList> s_lists;

		// Must match CollapsingHeaderIcon's height
		float CalcHeaderHeight(const char* a_label)
		{
			return std::max(GetFrameHeight(), CalcTextSize(a_label).y + 14.0f * GetDynamicWidgetScale());
		}

		// Must match CollapsingHeaderIcon's side padding
		float CalcHeaderPadX()
		{
			return std::max(GImGui->Style.FramePadding.x, 10.0f * GetDynamicWidgetScale());
		}

		// Room for the count at the end of a header, so its label can be cut to fit
		float CountReserve(int a_count)
		{
			if (a_count < 0)
				return 0.0f;
			char buf[16];
			snprintf(buf, sizeof(buf), "%d", a_count);
			return CalcTextSize(buf).x + GImGui->Style.ItemInnerSpacing.x;
		}

		// Draws a dimmed count on the right of the last header. It's not part of the label, so the ID never changes
		void DrawCount(int a_count)
		{
			if (a_count < 0)
				return;

			char buf[16];
			snprintf(buf, sizeof(buf), "%d", a_count);

			const ImVec2 min  = GetItemRectMin();
			const ImVec2 max  = GetItemRectMax();
			const ImVec2 size = CalcTextSize(buf);
			const ImVec2 pos(std::floor(max.x - CalcHeaderPadX() - size.x), std::floor(min.y + (max.y - min.y - size.y) * 0.5f));

			GetWindowDrawList()->AddText(pos, GetColorU32(ImGuiCol_TextDisabled), buf);
		}

		void EndSection(StickyList& a_list)
		{
			if (!a_list.inSection)
				return;

			PopID();

			if (a_list.indent > 0.0f) {
				Unindent(a_list.indent);
				a_list.indent = 0.0f;
			}

			if (a_list.clipPushed) {
				PopClipRect();
				a_list.clipPushed = false;
			}

			// The next item starts here, so a header pushed up by the next one sits flush against it
			const float bottom = a_list.window->DC.CursorPos.y;
			if (a_list.canStick && bottom > a_list.viewTop) {
				a_list.stuck       = std::move(a_list.current);
				a_list.stuckBottom = bottom;
				a_list.hasStuck    = true;
			}

			a_list.inSection = false;
		}

		// ImGui can scroll a focused row to where it's under the stuck header, so scroll until it clears. Skips the stuck header itself
		void KeepNavItemClear(ImGuiWindow* a_window, float a_coveredTo, ImGuiID a_stuckId)
		{
			ImGuiContext& g = *GImGui;
			if (g.NavWindow != a_window || g.NavJustMovedToId == 0 || g.NavJustMovedToId != g.NavId || g.NavId == a_stuckId)
				return;

			// Rounded up, as scrolling uses whole pixels
			const ImRect rect = WindowRectRelToAbs(a_window, a_window->NavRectRel[g.NavLayer]);
			if (rect.Min.y < a_coveredTo)
				SetScrollY(a_window, a_window->Scroll.y - ImCeil(a_coveredTo - rect.Min.y));
		}

		void DrawStuckHeader(StickyList& a_list)
		{
			ImGuiWindow*   window  = a_list.window;
			ImGuiStorage*  storage = window->DC.StateStorage;
			const Section& sec     = a_list.stuck;

			// Stay at the top until the next header pushes it up
			const float y = std::min(a_list.viewTop, a_list.stuckBottom - sec.height);

			// Drawn last to be on top and take the clicks. The layout's then put back as if nothing was drawn
			auto&        dc           = window->DC;
			const ImVec2 cursor       = dc.CursorPos;
			const ImVec2 cursorMax    = dc.CursorMaxPos;
			const ImVec2 prevLinePos  = dc.CursorPosPrevLine;
			const ImVec2 prevLineSize = dc.PrevLineSize;
			const ImVec2 currLineSize = dc.CurrLineSize;
			const float  prevBase     = dc.PrevLineTextBaseOffset;
			const float  currBase     = dc.CurrLineTextBaseOffset;
			const bool   isSameLine   = dc.IsSameLine;

			dc.CursorPos = ImVec2(sec.min.x, y);

			PushFont(sec.font, sec.fontSizeBase);
			PushStyleVar(ImGuiStyleVar_FramePadding, sec.framePadding);
			PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, sec.itemInnerSpacing);
			PushStyleVar(ImGuiStyleVar_FrameRounding, sec.frameRounding);

			// Has its own ID, as the real header may still be partly visible. The copy's always open, and closing it closes the real section
			PushID("StuckHeader");
			const ImGuiID stuckId = GetID(sec.label.c_str());
			KeepNavItemClear(window, y + sec.height, stuckId);
			storage->SetInt(stuckId, 1);
			const bool stillOpen = CollapsingHeaderIcon(sec.label.c_str(), 0, CountReserve(sec.count), false);
			DrawCount(sec.count);
			PopID();

			PopStyleVar(3);
			PopFont();

			dc.CursorPos              = cursor;
			dc.CursorMaxPos           = cursorMax;
			dc.CursorPosPrevLine      = prevLinePos;
			dc.PrevLineSize           = prevLineSize;
			dc.CurrLineSize           = currLineSize;
			dc.PrevLineTextBaseOffset = prevBase;
			dc.CurrLineTextBaseOffset = currBase;
			dc.IsSameLine             = isSameLine;

			if (!stillOpen) {
				storage->SetInt(sec.stateId, 0);
				if (sec.userOpen)
					*sec.userOpen = false;

				// The rows are gone after collapsing, so scroll back to the header
				SetScrollY(window, window->Scroll.y - (a_list.viewTop - sec.min.y));
			}
		}
	}

	void BeginStickyList(const char* str_id, const ImVec2& size, bool border)
	{
		BeginChildClearOfCorners(str_id, size, border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None);

		auto& list   = s_lists.emplace_back();
		list.window  = GetCurrentWindow();
		list.viewTop = list.window->ClipRect.Min.y;
		// With cut-away corners, start where the contents do, as the clip only covers half the padding
		if (UseInvertedCorners())
			list.viewTop = std::max(list.viewTop, std::floor(list.window->Pos.y + list.window->WindowPadding.y));
	}

	bool StickyHeader(const char* label, bool* open, int count, int flags)
	{
		ImGuiWindow* window = GetCurrentWindow();

		// Outside a list, it's just a collapsing header
		if (s_lists.empty() || s_lists.back().window != window) {
			if (open)
				SetNextItemOpen(*open);
			const bool result = CollapsingHeaderIcon(label, flags, CountReserve(count));
			DrawCount(count);
			if (open)
				*open = result;
			return result;
		}

		auto& list = s_lists.back();
		EndSection(list);

		ImGuiContext& g       = *GImGui;
		ImGuiStorage* storage = window->DC.StateStorage;
		const ImGuiID id      = window->GetID(label);

		// Get the open state first, to know whether to clip the header. Goes by the caller's bool, SetNextItemOpen, then the last frame's
		if (open) {
			storage->SetInt(id, *open);
			g.NextItemData.HasFlags &= ~ImGuiNextItemDataFlags_HasOpen;
		} else if (g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasOpen) {
			storage->SetInt(id, g.NextItemData.OpenVal);
			g.NextItemData.HasFlags &= ~ImGuiNextItemDataFlags_HasOpen;
		}

		const bool isLeaf = (flags & ImGuiTreeNodeFlags_Leaf) != 0;
		const bool isOpen = storage->GetInt(id, (flags & ImGuiTreeNodeFlags_DefaultOpen) != 0) != 0;

		// Measure the header after its row gap, as a pinned one doesn't have it
		AddRowSpacing();
		Section& sec         = list.current;
		sec.label            = label;
		sec.count            = count;
		sec.stateId          = id;
		sec.userOpen         = open;
		sec.min              = window->DC.CursorPos;
		sec.height           = CalcHeaderHeight(label);
		sec.font             = GetFont();
		sec.fontSizeBase     = g.FontSizeBase;
		sec.framePadding     = g.Style.FramePadding;
		sec.itemInnerSpacing = g.Style.ItemInnerSpacing;
		sec.frameRounding    = g.Style.FrameRounding;

		list.inSection = true;
		list.canStick  = isOpen && !isLeaf && sec.min.y < list.viewTop;

		// Clip the section below the stuck copy, header included, so rows don't show through or take its clicks
		if (list.canStick) {
			PushClipRect(ImVec2(window->ClipRect.Min.x, list.viewTop + sec.height), window->ClipRect.Max, true);
			list.clipPushed = true;
		}

		const bool result = CollapsingHeaderIcon(label, flags, CountReserve(count), false);
		DrawCount(count);
		if (open)
			*open = result;

		// Indent the rows, and scope their IDs to this section, so the same text in two sections doesn't clash
		if (result) {
			list.indent = g.Style.IndentSpacing;
			Indent(list.indent);
		}
		PushID(static_cast<int>(id));

		return result;
	}

	void EndStickyList()
	{
		IM_ASSERT(!s_lists.empty() && "EndStickyList() called without a matching BeginStickyList()");
		if (s_lists.empty())
			return;

		auto& list = s_lists.back();
		EndSection(list);

		if (list.hasStuck && !list.window->SkipItems)
			DrawStuckHeader(list);

		s_lists.pop_back();
		EndChild();
	}
}
