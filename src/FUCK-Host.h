#pragma once

namespace FUCK::Host
{
	FUCK_Interface* CreateInterface();

	// The child a decorated window's Draw() runs in, so SetWindowPos/Size can move the window itself
	void SetContentChild(ImGuiWindow* a_child);

	// Frees images that plugins released, once the frame's drawn
	void ReleaseLetGoImages();
}
