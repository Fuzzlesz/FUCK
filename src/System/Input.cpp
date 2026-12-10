#include "FUCK-Man.h"

#include "ImGui/Audio.h"
#include "ImGui/Renderer.h"
#include "ImGui/Util.h"

#include "Camera/Manager.h"

#include "Hotkeys.h"
#include "Input.h"

namespace Input
{
	using namespace Input::Keymap;

	// Custom offsets for Stick Axis caching
	constexpr uint32_t CUSTOM_LEFT_STICK_X  = 32;
	constexpr uint32_t CUSTOM_LEFT_STICK_Y  = 33;
	constexpr uint32_t CUSTOM_RIGHT_STICK_X = 34;
	constexpr uint32_t CUSTOM_RIGHT_STICK_Y = 35;

	// Global Modifier Definitions for unified checks
	static const std::uint32_t KB_MODS[] = {
		AsKey(KEY::kLeftShift),   AsKey(KEY::kRightShift),
		AsKey(KEY::kLeftControl), AsKey(KEY::kRightControl),
		AsKey(KEY::kLeftAlt),     AsKey(KEY::kRightAlt)
	};
	static const std::uint32_t GP_MODS[] = {
		kGPBase + SKSE::InputMap::kGamepadButtonOffset_LEFT_SHOULDER,
		kGPBase + SKSE::InputMap::kGamepadButtonOffset_RIGHT_SHOULDER,
		kGPBase + SKSE::InputMap::kGamepadButtonOffset_LT,
		kGPBase + SKSE::InputMap::kGamepadButtonOffset_RT
	};

	namespace
	{
		struct MenuKey
		{
			ImGuiKey          key;
			ImGuiKey          equivalent;
			FUCK::WindowFlags flag;
			bool              redirected   = false;
			bool              physicalDown = false;
		};

		struct GamepadClick
		{
			std::uint32_t key;
			int           button;
			bool          down = false;
		};

		GamepadClick gamepadClicks[] = {
			{ kGP_A,  ImGuiMouseButton_Left },
			{ kGP_L3, ImGuiMouseButton_Left },
			{ kGP_R3, ImGuiMouseButton_Left },
			{ kGP_X,  ImGuiMouseButton_Right }
		};

		bool ForwardGamepadClick(ImGuiIO& a_io, std::uint32_t a_key, bool a_down, bool a_pressed, bool a_pointer)
		{
			for (auto& click : gamepadClicks) {
				if (click.key != a_key)
					continue;
				// Keep a press and its release on the same route if the player switches modes with it held.
				if (a_pressed)
					click.down = a_pointer;
				if (!click.down)
					return false;
				click.down = a_down;
				const bool down = std::ranges::any_of(gamepadClicks, [&](const GamepadClick& a_other) {
					return a_other.button == click.button && a_other.down;
				});
				a_io.AddMouseButtonEvent(click.button, down);
				return true;
			}
			return false;
		}

		void ReleaseGamepadClicks()
		{
			for (auto& click : gamepadClicks) {
				if (std::exchange(click.down, false) && ImGui::GetCurrentContext())
					ImGui::GetIO().AddMouseButtonEvent(click.button, false);
			}
		}

		MenuKey menuKeys[] = {
			{ ImGuiKey_W, ImGuiKey_UpArrow,    FUCK::WindowFlags::kWASDNavigation },
			{ ImGuiKey_S, ImGuiKey_DownArrow,  FUCK::WindowFlags::kWASDNavigation },
			{ ImGuiKey_A, ImGuiKey_LeftArrow,  FUCK::WindowFlags::kWASDNavigation },
			{ ImGuiKey_D, ImGuiKey_RightArrow, FUCK::WindowFlags::kWASDNavigation },
			{ ImGuiKey_E, ImGuiKey_Enter,      FUCK::WindowFlags::kEActivate }
		};

		FUCK::WindowFlags FocusedMenuKeys()
		{
			const auto& g = *ImGui::GetCurrentContext();
			if (!g.NavWindow || !g.NavWindow->Active || g.IO.WantTextInput ||
				(g.ActiveId != 0 && g.InputTextState.ID == g.ActiveId))
				return FUCK::WindowFlags::kNone;
			// The focused child or popup can be several levels inside the registered window.
			for (auto* window = g.NavWindow; window; window = window->ParentWindow) {
				if (const auto flags = window->StateStorage.GetInt(ImHashStr("##FUCK_MenuKeys")); flags != 0)
					return static_cast<FUCK::WindowFlags>(flags);
			}
			return FUCK::WindowFlags::kNone;
		}

		bool ShouldRedirect(const MenuKey& a_key, FUCK::WindowFlags a_flags)
		{
			return (a_flags & a_key.flag) && ImGui::TestKeyOwner(a_key.key, ImGuiKeyOwner_NoOwner);
		}

		void ForwardKeyboardKey(ImGuiIO& a_io, ImGuiKey a_key, bool a_down, bool a_initialPress, FUCK::WindowFlags a_flags)
		{
			// Latch the translation through key-up. An arrow and its WASD alias can be held together.
			for (auto& mapping : menuKeys) {
				if (a_key == mapping.equivalent) {
					mapping.physicalDown = a_down;
					a_io.AddKeyEvent(a_key, a_down || mapping.redirected);
					return;
				}
				if (a_key != mapping.key)
					continue;
				if (a_initialPress)
					mapping.redirected = ShouldRedirect(mapping, a_flags);
				if (mapping.redirected) {
					mapping.redirected = a_down;
					a_io.AddKeyEvent(mapping.equivalent, a_down || mapping.physicalDown);
					return;
				}
				break;
			}
			a_io.AddKeyEvent(a_key, a_down);
		}

		void StopMenuKeyRepeats(ImGuiIO& a_io, FUCK::WindowFlags a_flags)
		{
			for (auto& mapping : menuKeys) {
				if (mapping.redirected && !ShouldRedirect(mapping, a_flags)) {
					mapping.redirected = false;
					a_io.AddKeyEvent(mapping.equivalent, mapping.physicalDown);
				}
			}
		}

		void ReleaseMenuKeys()
		{
			for (auto& mapping : menuKeys) {
				if ((mapping.redirected || mapping.physicalDown) && ImGui::GetCurrentContext())
					ImGui::GetIO().AddKeyEvent(mapping.equivalent, false);
				mapping.redirected   = false;
				mapping.physicalDown = false;
			}
		}
	}

	void Manager::Register()
	{
		logger::info("Input Manager Initialized");
	}

	void Manager::ClearState()
	{
		std::scoped_lock lock(_dataLock, _inputBatchLock);
		_keyStateCache.clear();
		_rebindCtx.Reset();
		_inputBatchQueue.emplace_back().clearState = true;
	}

	void Manager::RequestClearNavState()
	{
		std::scoped_lock lock(_inputBatchLock);
		_inputBatchQueue.emplace_back().clearNavState = true;
	}

	DEVICE Manager::GetInputDevice() const
	{
		return _inputDevice;
	}

	bool Manager::IsInputKBM() const
	{
		return _inputDevice == DEVICE::kKeyboard || _inputDevice == DEVICE::kMouse;
	}

	bool Manager::IsInputGamepad() const
	{
		return _inputDevice == DEVICE::kGamepadDirectX || _inputDevice == DEVICE::kGamepadOrbis;
	}

	bool Manager::CanNavigateWithMouse() const
	{
		// The VR wand is pumped straight into ImGui's IO as a mouse, without ever
		// appearing as a keyboard/mouse RE::InputEvent or opening the CursorMenu
		if (ImGui::Renderer::IsVRHelperConnected()) {
			return true;
		}
		return IsInputKBM() || RE::UI::GetSingleton()->IsMenuOpen(RE::CursorMenu::MENU_NAME);
	}

	void Manager::ToggleCursor(bool a_enable)
	{
		SKSE::GetTaskInterface()->AddUITask([a_enable]() {
			RE::UIMessageQueue::GetSingleton()->AddMessage(RE::CursorMenu::MENU_NAME,
				a_enable ? RE::UI_MESSAGE_TYPE::kShow : RE::UI_MESSAGE_TYPE::kHide,
				nullptr);
		});
	}

	void Manager::ResetCursorState()
	{
		_cursorInit = std::nullopt;
	}

	bool Manager::IsInputPressed(const RE::InputEvent* const* a_event, std::uint32_t a_unifiedKey)
	{
		if (!a_event) {
			return false;
		}

		for (auto event = *a_event; event; event = event->next) {
			const auto button = event->AsButtonEvent();
			if (!button || !button->HasIDCode() || !button->IsPressed())
				continue;

			auto     key        = button->GetIDCode();
			uint32_t unifiedKey = Keymap::GetUnifiedKey(button->GetDevice(), key);

			if (unifiedKey == a_unifiedKey)
				return true;
		}
		return false;
	}

	bool Manager::IsInputReleased(const RE::InputEvent* const* a_event, std::uint32_t a_unifiedKey)
	{
		if (!a_event) {
			return false;
		}

		for (auto event = *a_event; event; event = event->next) {
			const auto button = event->AsButtonEvent();

			if (!button || !button->HasIDCode() || !button->IsUp())
				continue;

			auto     key        = button->GetIDCode();
			uint32_t unifiedKey = Keymap::GetUnifiedKey(button->GetDevice(), key);

			if (unifiedKey == a_unifiedKey)
				return true;
		}
		return false;
	}

	bool Manager::IsInputDown(std::uint32_t a_unifiedKey) const
	{
		std::shared_lock lock(_dataLock);
		auto             it = _keyStateCache.find(a_unifiedKey);
		return it != _keyStateCache.end() && it->second > 0.0f;
	}

	// --- Rebinding API ---
	void Manager::StartBinding(std::uint32_t k, std::int32_t m1, std::int32_t m2, bool disallowModifiers)
	{
		_rebindCtx.active            = true;
		_rebindCtx.disallowModifiers = disallowModifiers;
		_rebindCtx.startTime         = std::chrono::steady_clock::now();
		_rebindCtx.originalKey       = k;
		_rebindCtx.originalMod1      = m1;
		_rebindCtx.originalMod2      = m2;
		_rebindCtx.ignoredKeys.clear();

		// Snapshot any keys currently held down so they don't instantly register as the new keybind
		std::shared_lock lock(_dataLock);
		for (const auto& [key, value] : _keyStateCache) {
			if (value > 0.0f) {
				_rebindCtx.ignoredKeys.insert(key);
			}
		}
	}

	FUCK::BindResult Manager::UpdateBinding(const RE::InputEvent* const* a_event, std::uint32_t* outKey, std::int32_t* outMod1, std::int32_t* outMod2)
	{
		if (!_rebindCtx.active)
			return FUCK::BindResult::kNone;

		// Poll the raw input
		std::uint32_t newKey = 0;
		std::int32_t  newM1  = -1;
		std::int32_t  newM2  = -1;

		auto result = GetInputBind(a_event, &newKey, &newM1, &newM2);

		// Prevent accidental double-click capture. (de-bounce)
		if (result == FUCK::BindResult::kBound && (std::chrono::steady_clock::now() - _rebindCtx.startTime) < std::chrono::milliseconds(200)) {
			return FUCK::BindResult::kNone;
		}

		// Handle Results
		if (result == FUCK::BindResult::kCancelled) {
			// AUTOMATIC RESTORE
			if (outKey)
				*outKey = _rebindCtx.originalKey;
			if (outMod1)
				*outMod1 = _rebindCtx.originalMod1;
			if (outMod2)
				*outMod2 = _rebindCtx.originalMod2;
			_rebindCtx.Reset();
			return FUCK::BindResult::kCancelled;
		}

		if (result == FUCK::BindResult::kBound) {
			if (outKey)
				*outKey = newKey;
			if (outMod1)
				*outMod1 = newM1;
			if (outMod2)
				*outMod2 = newM2;
			_rebindCtx.Reset();
			return FUCK::BindResult::kBound;
		}

		return FUCK::BindResult::kNone;
	}

	FUCK::BindResult Manager::GetInputBind(const RE::InputEvent* const* a_event, std::uint32_t* outKey, std::int32_t* outMod1, std::int32_t* outMod2)
	{
		if (!a_event)
			return FUCK::BindResult::kNone;

		for (auto event = *a_event; event; event = event->next) {
			auto button = event->AsButtonEvent();
			if (!button || !button->HasIDCode())
				continue;

			auto     key        = button->GetIDCode();
			auto     device     = button->GetDevice();
			uint32_t unifiedKey = Keymap::GetUnifiedKey(device, key);

			// If a key is released, it is no longer ignored and can be used in future bindings
			if (button->Value() <= 0.0f) {
				_rebindCtx.ignoredKeys.erase(unifiedKey);
				continue;
			}

			// If the key was held down *before* we started binding, completely ignore it
			if (_rebindCtx.ignoredKeys.contains(unifiedKey)) {
				continue;
			}

			// BLOCKERS
			if (device == RE::INPUT_DEVICE::kMouse && (key == static_cast<uint32_t>(MOUSE::kLeftButton) || key == static_cast<uint32_t>(MOUSE::kRightButton)))
				continue;
			if (device == RE::INPUT_DEVICE::kKeyboard && (key == static_cast<uint32_t>(KEY::kLeftWin) || key == static_cast<uint32_t>(KEY::kRightWin)))
				continue;

			// MODIFIER COLLEC
			std::vector<int32_t> pressedMods;
			if (!_rebindCtx.disallowModifiers) {
				if (device == RE::INPUT_DEVICE::kKeyboard) {
					for (auto m : KB_MODS) {
						// Don't register a modifier if it is currently ignored
						if (!_rebindCtx.ignoredKeys.contains(m) && IsInputDown(m))
							pressedMods.push_back(m);
					}
				} else if (device == RE::INPUT_DEVICE::kGamepad) {
					for (auto m : GP_MODS) {
						if (!_rebindCtx.ignoredKeys.contains(m)) {
							if (m == kGP_LT || m == kGP_RT) {
								if (GetAnalogInput(m) > 0.15f)
									pressedMods.push_back(m);
							} else {
								if (IsInputDown(m))
									pressedMods.push_back(m);
							}
						}
					}
				}

				// PREVENT SELF-BIND
				auto IsSameModPair = [](uint32_t a, uint32_t b) {
					if (a > b)
						std::swap(a, b);
					return a == b ||
				       (a == AsKey(KEY::kLeftShift) && b ==		AsKey(KEY::kRightShift)) ||
				       (a == AsKey(KEY::kLeftControl) && b ==	AsKey(KEY::kRightControl)) ||
				       (a == AsKey(KEY::kLeftAlt) && b ==		AsKey(KEY::kRightAlt));
				};

				std::erase_if(pressedMods, [&](int32_t m) { return IsSameModPair(m, unifiedKey); });
			}

			// CANCEL BIND
			if (unifiedKey == Hotkeys::Manager::EscapeKey() && pressedMods.empty()) {
				ImGui::PlayAudio(ImGui::Audio::kCancel);
				return FUCK::BindResult::kCancelled;
			}

			// MODIFIER PROTEC
			if (!_rebindCtx.disallowModifiers && IsUnifiedModifier(unifiedKey)) {
				continue;
			}

			// OUT
			if (outKey)
				*outKey = unifiedKey;
			if (outMod1)
				*outMod1 = (pressedMods.size() > 0) ? pressedMods[0] : -1;
			if (outMod2)
				*outMod2 = (pressedMods.size() > 1) ? pressedMods[1] : -1;

			return FUCK::BindResult::kBound;
		}
		return FUCK::BindResult::kNone;
	}

	bool Manager::UpdateManagedHotkey(const RE::InputEvent* const* a_event, FUCK::ManagedHotkey& h)
	{
		if (!h.isBinding)
			return false;
		if (!IsBinding()) {
			h.isBinding = false;
			return false;
		}

		std::uint32_t    k;
		std::int32_t     m1, m2;
		FUCK::BindResult res = UpdateBinding(a_event, &k, &m1, &m2);

		if (res == FUCK::BindResult::kBound) {
			if (k >= Keymap::kGPBase) {
				h.gKey  = k;
				h.gMod1 = m1;
				h.gMod2 = m2;
			} else {
				h.kKey  = k;
				h.kMod1 = m1;
				h.kMod2 = m2;
			}
			h.isBinding      = false;
			h.wasTriggered   = false;  // Do not trigger immediately upon binding
			h.waitForRelease = true;   // Flag for debounce
			return true;
		} else if (res == FUCK::BindResult::kCancelled) {
			h.isBinding = false;
			return true;
		}
		return false;
	}

	bool Manager::CheckModifiersStrict(const std::uint32_t* mods, size_t count, std::int32_t req1, std::int32_t req2, std::uint32_t primaryKey) const
	{
		for (size_t i = 0; i < count; ++i) {
			std::int32_t currentMod = static_cast<std::int32_t>(mods[i]);

			// Ignore the primary key itself from the strictness check!
			if (static_cast<std::uint32_t>(currentMod) == primaryKey)
				continue;

			bool isModDown = false;
			if (currentMod > 0) {
				std::uint32_t umod = static_cast<std::uint32_t>(currentMod);
				if (umod == kGP_LT || umod == kGP_RT) {
					isModDown = GetAnalogInput(umod) > 0.15f;
				} else {
					isModDown = IsInputDown(umod);
				}
			}

			if (isModDown != (currentMod == req1 || currentMod == req2))
				return false;
		}
		return true;
	}

	// Typing in the console, a menu's search box, or a FUCK field, where a hotkey's key is a letter being typed
	bool Manager::IsTyping()
	{
		auto controlMap = RE::ControlMap::GetSingleton();
		if (controlMap && controlMap->GetRuntimeData().textEntryCount > 0)
			return true;
		auto ui = RE::UI::GetSingleton();
		return ui && ui->IsMenuOpen(RE::Console::MENU_NAME);
	}

	bool Manager::ConsoleHasInput()
	{
		auto ui = RE::UI::GetSingleton();
		return ui && ui->IsMenuOpen(RE::Console::MENU_NAME) && !FUCKMan::GetSingleton()->IsOverConsole();
	}

	namespace
	{
		// A key the console types nothing with and has no use for: the function keys, Scroll Lock and Pause
		bool ConsoleIgnores(std::uint32_t a_key)
		{
			return (a_key >= 0x3B && a_key <= 0x44) || a_key == 0x57 || a_key == 0x58 || (a_key >= 0x64 && a_key <= 0x66) ||
			       a_key == 0x46 || a_key == 0xC5;
		}

		struct TypingHold
		{
			bool keyboard{ false };
			bool pad{ false };
			[[nodiscard]] bool All() const { return keyboard && pad; }
		};

		// What typing holds back of a hotkey. The console's typing holds only a keyboard key it uses, so a hotkey on a function
		// key or a pad button still works over it, while typing anywhere else holds the lot
		TypingHold HoldFor(const FUCK::ManagedHotkey& h)
		{
			auto       ui      = RE::UI::GetSingleton();
			const bool console = ui && ui->IsMenuOpen(RE::Console::MENU_NAME);
			if (console)
				return { !ConsoleIgnores(h.kKey), false };
			const bool typing = Manager::IsTyping();
			return { typing, typing };
		}
	}

	bool Manager::IsManagedHotkeyDown(FUCK::ManagedHotkey& h)
	{
		const auto hold = HoldFor(h);
		if (h.isBinding || hold.All())
			return false;

		bool isDown = false;

		if (!hold.keyboard && h.kKey != 0 && IsInputDown(h.kKey)) {
			if (CheckModifiersStrict(KB_MODS, std::size(KB_MODS), h.kMod1, h.kMod2, h.kKey))
				isDown = true;
		}

		if (!isDown && !hold.pad && h.gKey != 0 && IsInputDown(h.gKey)) {
			if (CheckModifiersStrict(GP_MODS, std::size(GP_MODS), h.gMod1, h.gMod2, h.gKey))
				isDown = true;
		}

		if (h.waitForRelease) {
			if (!isDown) {
				h.waitForRelease = false;
			} else {
				return false;
			}
		}
		return isDown;
	}

	bool Manager::ProcessManagedHotkey(const RE::InputEvent* const* a_event, FUCK::ManagedHotkey& h)
	{
		if (h.isBinding)
			return false;

		// Held through, so a key still down as the typing ends doesn't then fire
		const auto hold = HoldFor(h);
		if (hold.All()) {
			h.wasTriggered = true;
			return false;
		}

		if (h.waitForRelease) {
			bool currentlyHeld = false;
			if (h.kKey != 0 && IsInputDown(h.kKey))
				currentlyHeld = true;
			if (h.gKey != 0 && IsInputDown(h.gKey))
				currentlyHeld = true;

			if (!currentlyHeld) {
				h.waitForRelease = false;
			} else {
				return false;
			}
		}

		bool pressed = false;

		if (!hold.keyboard && h.kKey != 0 && IsInputPressed(a_event, h.kKey)) {
			if (CheckModifiersStrict(KB_MODS, std::size(KB_MODS), h.kMod1, h.kMod2, h.kKey))
				pressed = true;
		}

		if (!pressed && !hold.pad && h.gKey != 0 && IsInputPressed(a_event, h.gKey)) {
			if (CheckModifiersStrict(GP_MODS, std::size(GP_MODS), h.gMod1, h.gMod2, h.gKey))
				pressed = true;
		}

		if (pressed) {
			if (!h.wasTriggered) {
				h.wasTriggered = true;
				return true;
			}
		} else {
			h.wasTriggered = false;
		}
		return false;
	}

	float Manager::GetAnalogInput(std::uint32_t a_unifiedKey) const
	{
		std::shared_lock lock(_dataLock);
		auto             it = _keyStateCache.find(a_unifiedKey);
		return it != _keyStateCache.end() ? it->second : 0.0f;
	}

	bool Manager::IsModifierPressed(FUCK::Modifier a_modifier) const
	{
		switch (a_modifier) {
			case FUCK::Modifier::kShift:
				return IsInputDown(AsKey(KEY::kLeftShift))
					|| IsInputDown(AsKey(KEY::kRightShift));
			case FUCK::Modifier::kCtrl:
				return IsInputDown(AsKey(KEY::kLeftControl))
					|| IsInputDown(AsKey(KEY::kRightControl));
			case FUCK::Modifier::kAlt:
				return IsInputDown(AsKey(KEY::kLeftAlt))
					|| IsInputDown(AsKey(KEY::kRightAlt));
			default:
				return false;
		}
	}

	bool Manager::IsUnifiedModifier(std::uint32_t a_unifiedKey)
	{
		return std::ranges::contains(KB_MODS, a_unifiedKey) || std::ranges::contains(GP_MODS, a_unifiedKey);
	}

	// ==================================================
	// Key Names
	// ==================================================

	const char* Manager::GetKeyName(std::uint32_t a_key) const
	{
		// Letters — QWERTY row ranges (DirectInput scancode order, not alphabetical)
		if (a_key >= AsKey(KEY::kQ) && a_key <= AsKey(KEY::kP)) {
			static const char* row1[] = { "Q","W","E","R","T","Y","U","I","O","P" };
			return row1[a_key - AsKey(KEY::kQ)];
		}
		if (a_key >= AsKey(KEY::kA) && a_key <= AsKey(KEY::kL)) {
			static const char* row2[] = { "A","S","D","F","G","H","J","K","L" };
			return row2[a_key - AsKey(KEY::kA)];
		}
		if (a_key >= AsKey(KEY::kZ) && a_key <= AsKey(KEY::kM)) {
			static const char* row3[] = { "Z","X","C","V","B","N","M" };
			return row3[a_key - AsKey(KEY::kZ)];
		}

		// Numbers — scancode order is 1-9 then 0 (0x02-0x0B)
		if (a_key >= AsKey(KEY::kNum1) && a_key <= AsKey(KEY::kNum0)) {
			static const char* nums[] = { "1","2","3","4","5","6","7","8","9","0" };
			return nums[a_key - AsKey(KEY::kNum1)];
		}

		// F-keys — F11/F12 (0x57-0x58) are not contiguous with F1-F10 (0x3B-0x44)
		if (a_key >= AsKey(KEY::kF1) && a_key <= AsKey(KEY::kF10)) {
			static const char* fkeys[] = { "F1","F2","F3","F4","F5","F6","F7","F8","F9","F10" };
			return fkeys[a_key - AsKey(KEY::kF1)];
		}
		if (a_key >= AsKey(KEY::kF11) && a_key <= AsKey(KEY::kF12)) {
			static const char* fkeys[] = { "F11","F12" };
			return fkeys[a_key - AsKey(KEY::kF11)];
		}

		// Icon-only codes
		switch (a_key) {
		case kIcon_MouseMove:
			return "Mouse";
		case kIcon_Wheel:
			return "Wheel";
		case kIcon_Triggers:
			return "LT/RT";
		case kMouse_WheelUp:
			return "WheelUp";
		case kMouse_WheelDown:
			return "WheelDown";
		}

		// Mouse
		if (a_key >= kMBBase && a_key < kMBBase + 8) {
			static const char* mouse[] = {
				"Mouse1","Mouse2","Mouse3","Mouse4","Mouse5","Mouse6","Mouse7","Mouse8"
			};
			return mouse[a_key - kMBBase];
		}

		// Gamepad
		if (a_key >= kGPBase) {
			static const Map<uint32_t, const char*> gp = {
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_A,              "A"      },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_B,              "B"      },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_X,              "X"      },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_Y,              "Y"      },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_LEFT_SHOULDER,  "LB"     },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_RIGHT_SHOULDER, "RB"     },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_LT,             "LT"     },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_RT,             "RT"     },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_LEFT_THUMB,     "LS"     },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_RIGHT_THUMB,    "RS"     },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_START,          "Start"  },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_BACK,           "Back"   },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_DPAD_UP,        "DUp"    },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_DPAD_DOWN,      "DDown"  },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_DPAD_LEFT,      "DLeft"  },
				{ kGPBase + SKSE::InputMap::kGamepadButtonOffset_DPAD_RIGHT,     "DRight" },
				{ kGP_LSX,                                                       "LStick" },
				{ kGP_LSY,                                                       "LStick" },
				{ kGP_RSX,                                                       "RStick" },
				{ kGP_RSY,                                                       "RStick" },
			};
			auto it = gp.find(a_key);
			return it != gp.end() ? it->second : "GP?";
		}

		// Everything else — irregular keyboard keys + all KP digits (non-contiguous)
		static const Map<uint32_t, const char*> kb = {
			{ AsKey(KEY::kEscape),      "Esc"       }, { AsKey(KEY::kEnter),        "Enter"    },
			{ AsKey(KEY::kSpacebar),    "Space"     }, { AsKey(KEY::kTab),          "Tab"      },
			{ AsKey(KEY::kBackspace),   "Backspace" }, { AsKey(KEY::kCapsLock),     "Caps"     },
			{ AsKey(KEY::kLeftShift),   "LShift"    }, { AsKey(KEY::kRightShift),   "RShift"   },
			{ AsKey(KEY::kLeftControl), "LCtrl"     }, { AsKey(KEY::kRightControl), "RCtrl"    },
			{ AsKey(KEY::kLeftAlt),     "LAlt"      }, { AsKey(KEY::kRightAlt),     "RAlt"     },
			{ AsKey(KEY::kLeft),        "Left"      }, { AsKey(KEY::kRight),        "Right"    },
			{ AsKey(KEY::kUp),          "Up"        }, { AsKey(KEY::kDown),         "Down"     },
			{ AsKey(KEY::kHome),        "Home"      }, { AsKey(KEY::kEnd),          "End"      },
			{ AsKey(KEY::kPageUp),      "PgUp"      }, { AsKey(KEY::kPageDown),     "PgDn"     },
			{ AsKey(KEY::kInsert),      "Insert"    }, { AsKey(KEY::kDelete),       "Delete"   },
			{ AsKey(KEY::kPrintScreen), "PrtSc"     }, { AsKey(KEY::kScrollLock),   "ScrLk"    },
			{ AsKey(KEY::kPause),       "Pause"     }, { AsKey(KEY::kNumLock),      "NumLk"    },
			{ AsKey(KEY::kMinus),       "-"         }, { AsKey(KEY::kEquals),       "="        },
			{ AsKey(KEY::kBracketLeft), "["         }, { AsKey(KEY::kBracketRight), "]"        },
			{ AsKey(KEY::kBackslash),   "\\"        }, { AsKey(KEY::kSemicolon),    ";"        },
			{ AsKey(KEY::kApostrophe),  "'"         }, { AsKey(KEY::kComma),        ","        },
			{ AsKey(KEY::kPeriod),      "."         }, { AsKey(KEY::kSlash),        "/"        },
			{ AsKey(KEY::kTilde),       "`"         },
			{ AsKey(KEY::kKP_0),        "KP0"       }, { AsKey(KEY::kKP_1),        "KP1"      },
			{ AsKey(KEY::kKP_2),        "KP2"       }, { AsKey(KEY::kKP_3),        "KP3"      },
			{ AsKey(KEY::kKP_4),        "KP4"       }, { AsKey(KEY::kKP_5),        "KP5"      },
			{ AsKey(KEY::kKP_6),        "KP6"       }, { AsKey(KEY::kKP_7),        "KP7"      },
			{ AsKey(KEY::kKP_8),        "KP8"       }, { AsKey(KEY::kKP_9),        "KP9"      },
			{ AsKey(KEY::kKP_Decimal),  "KP."       }, { AsKey(KEY::kKP_Divide),   "KP/"      },
			{ AsKey(KEY::kKP_Multiply), "KP*"       }, { AsKey(KEY::kKP_Subtract), "KP-"      },
			{ AsKey(KEY::kKP_Plus),     "KP+"       }, { AsKey(KEY::kKP_Enter),    "KPEnter"  },
		};
		auto it = kb.find(a_key);
		return it != kb.end() ? it->second : "?";
	}

	// ==================================================
	// Processing
	// ==================================================

	void Manager::CacheInputState(const RE::InputEvent* const* a_events, InputBatch& a_batch)
	{
		std::unique_lock lock(_dataLock);

		_wheelInBatch = false;

		for (auto event = *a_events; event; event = event->next) {
			// Only update input device for meaningful events, ignoring micro sensor drift
			bool meaningful = false;
			if (event->GetEventType() == RE::INPUT_EVENT_TYPE::kButton) {
				// Any press or release solidifies device mode to keep UI responsive
				meaningful = true;
			} else if (event->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {
				auto stick = event->AsThumbstickEvent();
				if (std::abs(stick->xValue) > 0.15f || std::abs(stick->yValue) > 0.15f) {
					meaningful = true;
				}
			} else if (event->GetEventType() == RE::INPUT_EVENT_TYPE::kMouseMove) {
				// Ignore mouse events entirely if we just issued a synthetic OS cursor snap
				if (!_expectingSyntheticMouseMove) {
					auto mouse = event->AsMouseMoveEvent();
					if (std::abs(mouse->mouseInputX) > 2.0f || std::abs(mouse->mouseInputY) > 2.0f) {
						meaningful = true;
					}
					AddRawMouseMove(mouse);
				}
			}

			if (meaningful) {
				UpdateInputDevice(event->GetDevice(), a_batch);
			}

			if (auto button = event->AsButtonEvent()) {
				if (button->HasIDCode()) {
					auto     key        = button->GetIDCode();
					uint32_t unifiedKey = Keymap::GetUnifiedKey(button->GetDevice(), key);

					if (button->GetDevice() == RE::INPUT_DEVICE::kMouse &&
						(key == static_cast<std::uint32_t>(MOUSE::kWheelUp) || key == static_cast<std::uint32_t>(MOUSE::kWheelDown))) {
						_wheelInBatch = true;
					}

					if (button->Value() > 0.0f) {
						_keyStateCache[unifiedKey] = button->Value();
					} else {
						_keyStateCache.erase(unifiedKey);
					}
				}
			} else if (auto stick = event->AsThumbstickEvent()) {
				uint32_t id         = stick->GetIDCode();
				uint32_t baseOffset = SKSE::InputMap::kMacro_GamepadOffset;

				if (id == 0x0B) {  // Left Stick
					_keyStateCache[baseOffset + CUSTOM_LEFT_STICK_X] = stick->xValue;
					_keyStateCache[baseOffset + CUSTOM_LEFT_STICK_Y] = stick->yValue;
				} else if (id == 0x0C) {  // Right Stick
					_keyStateCache[baseOffset + CUSTOM_RIGHT_STICK_X] = stick->xValue;
					_keyStateCache[baseOffset + CUSTOM_RIGHT_STICK_Y] = stick->yValue;
				}
			}
		}
	}

	// ImGui puts tooltips past the mouse by an offset scaled by ImGuiStyle::MouseCursorScale, which at 1 clears its own
	// 12x19 arrow. So this is how many of those the game cursor is, read from the cursor movie so a replaced cursor counts
	bool Manager::UpdateCursorScale(RE::GFxMovieView* a_movie)
	{
		RE::GFxValue cursor, width, height;
		if (!a_movie->GetVariable(&cursor, "_root.mc_Cursor") || !cursor.IsDisplayObject() ||
			!cursor.GetMember("_width", &width) || !cursor.GetMember("_height", &height) || !width.IsNumber() || !height.IsNumber()) {
			return false;
		}

		// Its size is in the movie's stage units, so scale by how much of the stage the screen shows
		RE::GViewport viewport;
		a_movie->GetViewport(&viewport);
		const auto  visible  = a_movie->GetVisibleFrameRect();
		const float visibleW = visible.right - visible.left;
		const float visibleH = visible.bottom - visible.top;
		if (visibleW <= 0.0f || visibleH <= 0.0f)
			return false;

		const float widthPx  = static_cast<float>(width.GetNumber()) * static_cast<float>(viewport.width) / visibleW;
		const float heightPx = static_cast<float>(height.GetNumber()) * static_cast<float>(viewport.height) / visibleH;

		// ImGui puts a tooltip 24 x MouseCursorScale right of the mouse, or below it when there's no room,
		// so it expects a cursor 24px across at a scale of 1
		constexpr float kImGuiCursorSize = 24.0f;
		_cursorScale                     = std::max(1.0f, std::max(widthPx, heightPx) / kImGuiCursorSize);
		return true;
	}

	static RE::Setting* FindINISetting(std::string_view a_name)
	{
		if (auto prefs = RE::INIPrefSettingCollection::GetSingleton()) {
			if (auto setting = prefs->GetSetting(a_name))
				return setting;
		}
		auto ini = RE::INISettingCollection::GetSingleton();
		return ini ? ini->GetSetting(a_name) : nullptr;
	}

	// With bBackgroundMouse the cursor follows the Windows one, which the game can't hold still
	static bool IsBackgroundMouse()
	{
		static const auto setting = FindINISetting("bBackgroundMouse:Controls");
		return setting && setting->data.b;
	}

	// Under _dataLock
	void Manager::AddRawMouseMove(const RE::MouseMoveEvent* a_event)
	{
		// Scaled as MenuCursor moves the cursor, so a drag goes as far as it did when it followed the cursor
		static const auto cursorSpeed = FindINISetting("fMouseCursorSpeed:Interface");
		const auto*       menuCursor  = RE::MenuCursor::GetSingleton();
		if (!menuCursor)
			return;

		const auto& cursor = menuCursor->GetRuntimeData();
		const float scale  = cursor.defaultMouseSpeed * cursor.cursorSensitivity * (cursorSpeed ? cursorSpeed->data.f : 1.0f);

		_rawMouseDelta.x += static_cast<float>(a_event->mouseInputX) * scale;
		_rawMouseDelta.y += static_cast<float>(a_event->mouseInputY) * scale;
	}

	ImVec2 Manager::TakeRawMouseDelta()
	{
		std::unique_lock lock(_dataLock);
		return std::exchange(_rawMouseDelta, ImVec2(0.0f, 0.0f));
	}

	void Manager::UpdateInputDevice(RE::INPUT_DEVICE a_device, InputBatch& a_batch)
	{
		const DEVICE lastInputDevice = _inputDevice;

		switch (a_device) {
		case RE::INPUT_DEVICE::kKeyboard:
			_inputDevice = DEVICE::kKeyboard;
			break;
		case RE::INPUT_DEVICE::kMouse:
			_inputDevice = DEVICE::kMouse;
			break;
		case RE::INPUT_DEVICE::kGamepad:
			if (RE::ControlMap::GetSingleton()->GetGamePadType() == RE::PC_GAMEPAD_TYPE::kOrbis)
				_inputDevice = DEVICE::kGamepadOrbis;
			else
				_inputDevice = DEVICE::kGamepadDirectX;
			break;
		default:
			break;
		}

		bool wasGamepad = (lastInputDevice == DEVICE::kGamepadDirectX || lastInputDevice == DEVICE::kGamepadOrbis);
		bool isGamepad  = (_inputDevice == DEVICE::kGamepadDirectX || _inputDevice == DEVICE::kGamepadOrbis);

		// Only reset navigation state when crossing the boundary between KBM and Gamepad
		if (wasGamepad != isGamepad || lastInputDevice == DEVICE::kNone) {
			a_batch.deviceChanges.push_back(_inputDevice);
		}
	}

	void Manager::ApplyInputDevice(DEVICE a_device)
	{
		const bool isFirstDevice = _renderInputDevice == DEVICE::kNone;
		const bool isGamepad     = (a_device == DEVICE::kGamepadDirectX || a_device == DEVICE::kGamepadOrbis);
		_renderInputDevice       = a_device;

		auto& io = ImGui::GetIO();
		io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
		io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
		io.ConfigFlags &= ~ImGuiConfigFlags_IsTouchScreen;
		io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;

		if (isGamepad) {
			io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
			io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;  // unused flag to force ImGui to update gamepad input from backend
			io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
		} else {
			io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
			if (!isFirstDevice && !(FocusedMenuKeys() & FUCK::WindowFlags::kWASDNavigation)) {
				ReleaseMenuKeys();
				ImGui::ClearNavState();
			}
		}
	}

	void Manager::SetGamepadNavBlockedBy(const char* a_plugin, bool a_blocked)
	{
		std::scoped_lock lock{ _navBlockLock };
		const std::string plugin = a_plugin ? a_plugin : "";
		if (a_blocked)
			_navBlockers.insert(plugin);
		else
			_navBlockers.erase(plugin);
	}

	void Manager::AddToInputBatchQueue(RE::InputEvent* const* a_events)
	{
		InputBatch inputBatch;

		if (a_events && *a_events) {
			CacheInputState(a_events, inputBatch);
		}

		// Keys aren't forwarded to ImGui while the console has them, rather than a FUCK menu opened over it
		if (ConsoleHasInput()) {
			inputBatch.console = true;
			std::scoped_lock lock(_inputBatchLock);
			_inputBatchQueue.emplace_back(std::move(inputBatch));
			return;
		}

		// Cursor Visibility
		const auto fuck         = FUCKMan::GetSingleton();
		const bool blockInput   = fuck->IsInputBlocked();
		const bool forceCursor  = fuck->IsCursorForced();
		const bool menuOpen     = fuck->IsOpen();
		const bool shouldRender = fuck->ShouldRender();

		// With pad nav blocked the pad drives the cursor alone, so A and X click with it wherever it is
		bool navBlocked = false;
		{
			std::scoped_lock lock{ _navBlockLock };
			navBlocked = !_navBlockers.empty();
		}

		bool shouldShowCursor = false;
		// Always show cursor if the menu is open or forced
		// otherwise restrict blockinput cursor to kbm
		if (menuOpen || forceCursor) {
			shouldShowCursor = true;
		} else if (blockInput && IsInputKBM()) {
			shouldShowCursor = true;
		}

		bool cursorCurrentlyOpen = false;
		if (auto ui = RE::UI::GetSingleton()) {
			cursorCurrentlyOpen = ui->IsMenuOpen(RE::CursorMenu::MENU_NAME);
		}

		static std::chrono::steady_clock::time_point lastCursorToggleTime{};
		const auto                                   currentTime = std::chrono::steady_clock::now();

		if (shouldShowCursor) {
			if (!_cursorInit.has_value() || (*_cursorInit == false && !cursorCurrentlyOpen)) {
				if (!cursorCurrentlyOpen) {
					ToggleCursor(true);
					_cursorInit          = true;
					lastCursorToggleTime = currentTime;
				} else {
					_cursorInit = false;
				}
			} else if (*_cursorInit == true && !cursorCurrentlyOpen) {
				// Recover the cursor if it was unexpectedly closed by the game engine
				if (currentTime - lastCursorToggleTime > std::chrono::milliseconds(100)) {
					ToggleCursor(true);
					lastCursorToggleTime = currentTime;
				}
			}
		} else {
			if (_cursorInit.has_value()) {
				if (*_cursorInit == true) {
					ToggleCursor(false);
				}
				_cursorInit = std::nullopt;
			}
		}

		// Hide visual cursor when playing with a gamepad. Forgotten while the cursor menu's gone, so a new one at the same address is set up
		if (auto ui = RE::UI::GetSingleton()) {
			const auto cursorMenu = ui->GetMenu<RE::CursorMenu>();
			if (!cursorMenu || !cursorMenu->uiMovie)
				_cursorMovie = nullptr;
			if (cursorMenu) {
				if (cursorMenu->uiMovie) {
					auto* movie = cursorMenu->uiMovie.get();
					if (movie != _cursorMovie) {
						_cursorMovie  = movie;
						_cursorHidden = std::nullopt;
						_cursorViewW  = 0;
					}

					// Shown for the pad too while a plugin forces the cursor, as its stick drives it there, and in the map, which uses it
					const bool hideVisual = IsInputGamepad() && !menuOpen && !forceCursor && !ui->IsMenuOpen(RE::MapMenu::MENU_NAME);
					if (_cursorHidden != hideVisual) {
						RE::GFxValue root;
						if (movie->GetVariable(&root, "_root")) {
							root.SetMember("_alpha", RE::GFxValue(hideVisual ? 0.0 : 100.0));
							_cursorHidden = hideVisual;
						}
					}

					// Measured again only for a new movie or screen size
					RE::GViewport viewport;
					movie->GetViewport(&viewport);
					if (viewport.width != _cursorViewW || viewport.height != _cursorViewH) {
						const bool measured = UpdateCursorScale(movie);
						_cursorViewW        = measured ? viewport.width : 0;
						_cursorViewH        = measured ? viewport.height : 0;
					}
				}
			}
		}

		// Event Forwarding
		const bool cursorMenuOpen = RE::UI::GetSingleton()->IsMenuOpen(RE::CursorMenu::MENU_NAME);

		// The camera reads the mouse through ImGui, so it gets it while the camera's controls are held, even with nothing of FUCK's drawn
		const bool cameraControls = MANAGER(Camera)->IsBlockingInput();

		const bool    isBinding              = IsBinding();
		const bool    passKeyboardAndGamepad = shouldRender && blockInput && !isBinding;
		const bool    passMouse              = (shouldRender || cameraControls) && (blockInput || forceCursor);
		ImGuiKeyChord modifiers              = 0;
		if (IsModifierPressed(FUCK::Modifier::kCtrl)) {
			modifiers |= ImGuiMod_Ctrl;
		}
		if (IsModifierPressed(FUCK::Modifier::kShift)) {
			modifiers |= ImGuiMod_Shift;
		}
		if (IsModifierPressed(FUCK::Modifier::kAlt)) {
			modifiers |= ImGuiMod_Alt;
		}
		if (IsInputDown(AsKey(KEY::kLeftWin)) || IsInputDown(AsKey(KEY::kRightWin))) {
			modifiers |= ImGuiMod_Super;
		}

		inputBatch.allowMenuKeys = passKeyboardAndGamepad && !menuOpen && !cameraControls && modifiers == 0;
		inputBatch.navBlocked    = navBlocked;

		if (a_events && *a_events) {
			for (auto event = *a_events; event; event = event->next) {
				if (const auto charEvent = event->AsCharEvent()) {
					if (passKeyboardAndGamepad) {
						inputBatch.inputEvents.emplace_back(*charEvent);
					}
				} else if (const auto buttonEvent = event->AsButtonEvent()) {
					const auto  key       = buttonEvent->GetIDCode();
					const float value     = buttonEvent->Value();
					const bool  isPressed = buttonEvent->IsPressed();

					std::uint32_t unifiedKey = Keymap::GetUnifiedKey(event->GetDevice(), key);

					switch (event->GetDevice()) {
					case RE::INPUT_DEVICE::kKeyboard:
						// Always forward KeyUp events (!isPressed) to prevent stuck keys in ImGui. Ctrl with +, - or 0 is the UI scale's, once
						if (isPressed && buttonEvent->IsDown() && FUCKMan::GetSingleton()->TakeScaleKey(static_cast<KEY>(key))) {
							break;
						}
						if (passKeyboardAndGamepad || !isPressed) {
							inputBatch.inputEvents.emplace_back(*buttonEvent);
						}
						break;
					case RE::INPUT_DEVICE::kMouse:
						if (passMouse || !isPressed) {
							switch (auto mouseKey = static_cast<MOUSE>(key)) {
							case MOUSE::kWheelUp:
								if (!FUCKMan::GetSingleton()->TakeScaleWheel(value)) {
									inputBatch.inputEvents.emplace_back(*buttonEvent);
								}
								break;
							case MOUSE::kWheelDown:
								if (!FUCKMan::GetSingleton()->TakeScaleWheel(-value)) {
									inputBatch.inputEvents.emplace_back(*buttonEvent);
								}
								break;
							default:
								inputBatch.inputEvents.emplace_back(*buttonEvent);
								break;
							}
						}
						break;
					case RE::INPUT_DEVICE::kGamepad:
						if (!passKeyboardAndGamepad && (unifiedKey == kGP_LT || unifiedKey == kGP_RT)) {
							break;
						}
						if (passKeyboardAndGamepad || !isPressed) {
							bool isDpad = (unifiedKey == kGP_Up || unifiedKey == kGP_Down || unifiedKey == kGP_Left || unifiedKey == kGP_Right);
							if (isDpad && isPressed) {
								_cursorMovedByJoystick = false;  // Revert to standard D-Pad Nav
							}

							// A hidden RaceMenu cursor can still receive stick input. Use gamepad buttons there.
							const bool pointerMode = cursorMenuOpen && (menuOpen || forceCursor) && (_cursorMovedByJoystick || navBlocked);

							auto& element       = inputBatch.inputEvents.emplace_back(*buttonEvent);
							element.pointerMode = pointerMode;
							element.orbis       = RE::ControlMap::GetSingleton()->GetGamePadType() == RE::PC_GAMEPAD_TYPE::kOrbis;
							element.unifiedKey  = unifiedKey;
						}
						break;
					default:
						break;
					}
				} else if (passMouse) {
					if (auto mouseEvent = event->AsMouseMoveEvent()) {
						// Drop the "Echo" from SetCursorPos
						if (_expectingSyntheticMouseMove) {
							_expectingSyntheticMouseMove = false;
							continue;
						}
						if (std::abs(mouseEvent->mouseInputX) > 2.0f || std::abs(mouseEvent->mouseInputY) > 2.0f) {
							_cursorMovedByJoystick = false;
						}
						// The camera's drags take the mouse's own movement (see CacheInputState), and the cursor stays where the drag began
						if (cursorMenuOpen && !(MANAGER(Camera)->IsDragging() && !IsBackgroundMouse())) {
							if (auto cursorMenu = RE::UI::GetSingleton()->GetMenu<RE::CursorMenu>()) {
								cursorMenu->AsMenuEventHandler()->ProcessMouseMove(mouseEvent);
							}
						}
					} else if (const auto thumbstickEvent = event->AsThumbstickEvent()) {
						// The left stick alone moves the cursor, and not while the camera's controls hold the sticks
						constexpr std::uint32_t LEFT_STICK  = 0x0B;
						constexpr std::uint32_t RIGHT_STICK = 0x0C;
						if (cameraControls) {
							continue;
						}
						// The right stick scrolls what's under the cursor, as a wheel would, while the pad drives the cursor
						if (thumbstickEvent->GetIDCode() == RIGHT_STICK) {
							if (_cursorMovedByJoystick || navBlocked) {
								inputBatch.inputEvents.emplace_back(*thumbstickEvent);
							}
							continue;
						}
						if (thumbstickEvent->GetIDCode() != LEFT_STICK) {
							continue;
						}
						if (std::abs(thumbstickEvent->xValue) > 0.05f || std::abs(thumbstickEvent->yValue) > 0.05f) {
							_cursorMovedByJoystick = true;
						}
						if (cursorMenuOpen && (fuck->IsOpen() || forceCursor)) {
							if (auto cursorMenu = RE::UI::GetSingleton()->GetMenu<RE::CursorMenu>()) {
								cursorMenu->AsMenuEventHandler()->ProcessThumbstick(thumbstickEvent);
							}
						}
					}
				}
			}

			// Sync modifiers to ImGui
			if (passKeyboardAndGamepad) {
				inputBatch.modifiers = modifiers;
			}

			// Sync OS hardware cursor to the virtual joystick cursor. Flat only:
			// there's no meaningful OS cursor in a headset, and warping it here
			// would fight the wand's own AddMousePosEvent pump.
			// With pad nav blocked the pad has only the cursor, so it's kept in step even when a mouse-move echo cleared the flag
			const bool padPointer = _cursorMovedByJoystick || (navBlocked && IsInputGamepad());
			if (!ImGui::Renderer::IsVRHelperConnected() && padPointer && cursorMenuOpen && passMouse) {
				if (auto mc = RE::MenuCursor::GetSingleton()) {
					ImVec2 clientPos = ImGui::TranslateScaleformToScreen(mc->GetRuntimeData().cursorPosX, mc->GetRuntimeData().cursorPosY);

					static float s_lastClientX = -1.0f;
					static float s_lastClientY = -1.0f;

					if (clientPos.x != s_lastClientX || clientPos.y != s_lastClientY) {
						s_lastClientX = clientPos.x;
						s_lastClientY = clientPos.y;

						if (HWND hwnd = ::GetActiveWindow()) {
							POINT pt = { static_cast<LONG>(clientPos.x), static_cast<LONG>(clientPos.y) };
							::ClientToScreen(hwnd, &pt);
							::SetCursorPos(pt.x, pt.y);
							_expectingSyntheticMouseMove = true;
						}
					}
				}
			}
		}

		std::scoped_lock lock(_inputBatchLock);
		_inputBatchQueue.emplace_back(std::move(inputBatch));
	}

	void Manager::ConsumeInputBatchQueue()
	{
		std::vector<InputBatch> batches;
		{
			std::scoped_lock lock(_inputBatchLock);
			batches.swap(_inputBatchQueue);
		}

		auto& io = ImGui::GetIO();
		for (const auto& batch : batches) {
			if (batch.clearState) {
				ReleaseGamepadClicks();
				ReleaseMenuKeys();
				continue;
			}
			if (batch.clearNavState) {
				ImGui::ClearNavState();
				continue;
			}

			for (const auto device : batch.deviceChanges) {
				ApplyInputDevice(device);
			}

			if (batch.console) {
				ReleaseGamepadClicks();
				ReleaseMenuKeys();
			} else {
				// Unblocked, nav starts afresh, so it isn't left holding a window that closed meanwhile
				if (_wasNavBlocked && !batch.navBlocked) {
					ImGui::ClearNavState();
				}
				_wasNavBlocked = batch.navBlocked;
				if (_renderInputDevice == DEVICE::kGamepadDirectX || _renderInputDevice == DEVICE::kGamepadOrbis) {
					if (!batch.navBlocked) {
						io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
					} else {
						io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
					}
				}
			}

			const auto menuKeyFlags = batch.allowMenuKeys ? FocusedMenuKeys() : FUCK::WindowFlags::kNone;
			StopMenuKeyRepeats(io, menuKeyFlags);
			for (const auto& event : batch.inputEvents) {
				switch (event.eventType) {
				case RE::INPUT_EVENT_TYPE::kChar:
					{
						const auto letter    = event.keyCode;
						const bool navLetter = (menuKeyFlags & FUCK::WindowFlags::kWASDNavigation) &&
						                       (letter == 'w' || letter == 'a' || letter == 's' || letter == 'd');
						const bool activateLetter = (menuKeyFlags & FUCK::WindowFlags::kEActivate) && letter == 'e';
						if (!navLetter && !activateLetter) {
							io.AddInputCharacter(letter);
						}
						break;
					}
				case RE::INPUT_EVENT_TYPE::kButton:
					{
						const auto  key       = event.keyCode;
						const float value     = event.value;
						const bool  isPressed = event.IsPressed();

						std::uint32_t unifiedKey = event.unifiedKey;

						switch (event.device) {
						case RE::INPUT_DEVICE::kKeyboard:
							ForwardKeyboardKey(io, Keymap::ToImGuiKey(static_cast<KEY>(key)), isPressed, event.IsDown(), menuKeyFlags);
							break;
						case RE::INPUT_DEVICE::kMouse:
							switch (static_cast<MOUSE>(key)) {
							case MOUSE::kWheelUp:
								io.AddMouseWheelEvent(0.0f, value);
								break;
							case MOUSE::kWheelDown:
								io.AddMouseWheelEvent(0.0f, -value);
								break;
							default:
								io.AddMouseButtonEvent(key, isPressed);
								break;
							}
							break;
						case RE::INPUT_DEVICE::kGamepad:
							if (ForwardGamepadClick(io, unifiedKey, isPressed, event.IsDown(), event.pointerMode)) {
								break;
							}
							if (unifiedKey == kGP_L3 || unifiedKey == kGP_R3) {
								io.AddKeyEvent(unifiedKey == kGP_L3 ? ImGuiKey_GamepadL3 : ImGuiKey_GamepadR3, isPressed);
							} else {
								if (event.orbis) {
									auto mapped = Keymap::ToImGuiKey(static_cast<GAMEPAD_ORBIS>(key));
									if (mapped.second) {
										io.AddKeyAnalogEvent(mapped.first, isPressed, value);
									} else {
										io.AddKeyEvent(mapped.first, isPressed);
									}
								} else {
									auto mapped = Keymap::ToImGuiKey(static_cast<GAMEPAD_DIRECTX>(key));
									if (mapped.second) {
										io.AddKeyAnalogEvent(mapped.first, isPressed, value);
									} else {
										io.AddKeyEvent(mapped.first, isPressed);
									}
								}
							}
							break;
						default:
							break;
						}
						break;
					}
				case RE::INPUT_EVENT_TYPE::kThumbstick:
					{
						constexpr float SCROLL_DEADZONE = 0.2f;
						constexpr float SCROLL_SPEED    = 0.15f;  // wheel notches per event at full tilt
						const float     x               = std::abs(event.thumbstickX) > SCROLL_DEADZONE ? event.thumbstickX : 0.0f;
						const float     y               = std::abs(event.thumbstickY) > SCROLL_DEADZONE ? event.thumbstickY : 0.0f;
						if (x != 0.0f || y != 0.0f) {
							io.AddMouseWheelEvent(-x * SCROLL_SPEED, y * SCROLL_SPEED);
						}
						break;
					}
				default:
					break;
				}
			}

			// Sync modifiers to ImGui
			if (batch.modifiers) {
				for (const auto mod : { ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super }) {
					io.AddKeyEvent(mod, (*batch.modifiers & mod) != 0);
				}
			}
		}
	}
}
