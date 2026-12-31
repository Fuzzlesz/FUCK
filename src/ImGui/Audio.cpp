#include "ImGui/Audio.h"

namespace ImGui
{
	void PlayAudio(Audio a_action)
	{
		// Uses the game's own menu sounds, so UI sound replacers work on FUCK too
		const char* sound = nullptr;
		// clang-format off
		switch (a_action) {
		case Audio::kOk:       sound = "UIMenuOK";        break;
		case Audio::kCancel:   sound = "UIMenuCancel";    break;
		case Audio::kFocus:    sound = "UIMenuFocus";     break;
		case Audio::kPrevNext: sound = "UIMenuPrevNext";  break;
		case Audio::kTab:      sound = "UIJournalTabsSD"; break;
		}
		// clang-format on
		if (sound) {
			RE::PlaySound(sound);
		}
	}
}
