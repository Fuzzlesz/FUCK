#pragma once

namespace ImGui::Renderer
{
	inline std::atomic initialized{ false };

	// Held while a frame's drawn and while the input hook runs, as outside paused menus the game feeds input from its job threads, so
	// the two never touch ImGui and FUCK's state at once
	inline std::recursive_mutex frameLock;

	namespace DisplayTweaks
	{
		inline float resolutionScale{ 1.0f };
		inline bool  borderlessUpscale{ false };
	}

	float GetResolutionScale();

	void LoadSettings(const CSimpleIniA& a_ini);
	void Install();

	// ImGuiVRHelper (VR overlay) client. Connect at kPostPostLoad, by which point
	// the helper has registered its handshake listener regardless of load order.
	// On flat screen / helper absent this never connects and stays inert.
	void ConnectVRHelper();
	bool IsVRHelperConnected();
}
