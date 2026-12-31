#pragma once

// Hides the item menus' 3D preview and item cards while any plugin asks, e.g. when the item's shown on the player instead
namespace ItemPreview
{
	// Tracked per plugin, so letting go only affects its own. Hiding clears what's shown now, and both come back with the next item
	void SetHidden(const char* a_plugin, FUCK::ItemMenus a_preview, FUCK::ItemMenus a_card);
}
