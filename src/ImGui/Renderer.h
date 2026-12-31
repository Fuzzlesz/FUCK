#pragma once

namespace ImGui::Renderer
{
	inline std::atomic initialized{ false };

	// Held while drawing and while the input hook runs. Outside paused menus, the game sends input from its job threads, which would
	// otherwise touch ImGui and FUCK's state at the same time
	inline std::recursive_mutex frameLock;

	namespace DisplayTweaks
	{
		inline float resolutionScale{ 1.0f };
		inline bool  borderlessUpscale{ false };
	}

	float GetResolutionScale();

	void LoadSettings(const CSimpleIniA& a_ini);
	void Install();

	// ImGuiVRHelper (VR overlay) client. Connect at kPostPostLoad, once the helper's listening. Never connects on flat or without it
	void ConnectVRHelper();
	bool IsVRHelperConnected();
}
