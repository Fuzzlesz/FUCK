#pragma once

#include "InputMap.h"

#include <atomic>
#include <chrono>
#include <optional>
#include <shared_mutex>
#include <vector>

namespace Input
{
	enum class DEVICE
	{
		kNone,
		kKeyboard,
		kMouse,
		kGamepadDirectX,
		kGamepadOrbis
	};

	struct Context
	{
		std::string name;
		int         priority{ 0 };
		bool        blocksLower{ true };
	};

	struct RebindContext
	{
		bool                                  active{ false };
		bool                                  disallowModifiers{ false };
		std::chrono::steady_clock::time_point startTime{};

		std::uint32_t originalKey{ 0 };
		std::int32_t  originalMod1{ -1 };
		std::int32_t  originalMod2{ -1 };

		std::set<std::uint32_t> ignoredKeys;

		void Reset()
		{
			active            = false;
			disallowModifiers = false;
			startTime         = {};
			originalKey       = 0;
			originalMod1      = -1;
			originalMod2      = -1;
			ignoredKeys.clear();
		}
	};

	struct InputEvent
	{
		explicit InputEvent(const RE::ButtonEvent& event) noexcept
			:
			eventType(event.GetEventType()),
			device(event.GetDevice()),
			keyCode(event.GetIDCode()),
			value(event.Value()),
			heldDuration(event.HeldDuration()) {}

		explicit InputEvent(const RE::ThumbstickEvent& event) noexcept
			:
			eventType(event.GetEventType()),
			device(event.GetDevice()),
			thumbstickX(event.xValue),
			thumbstickY(event.yValue) {}

		explicit InputEvent(const RE::CharEvent& event) noexcept
			:
			eventType(event.GetEventType()),
			device(event.GetDevice()),
			keyCode(event.keyCode) {}

		[[nodiscard]] bool IsPressed() const noexcept { return value > 0.0f; }
		[[nodiscard]] bool IsDown() const noexcept { return IsPressed() && heldDuration == 0.0f; }

		RE::INPUT_EVENT_TYPE eventType;
		RE::INPUT_DEVICE     device;
		std::uint32_t        keyCode{ 0 };
		float                value{ 0.0f };
		float                heldDuration{ 0.0f };
		float                thumbstickX{ 0.0f };
		float                thumbstickY{ 0.0f };
		bool                 pointerMode{ false };
		bool                 orbis{ false };
		std::uint32_t        unifiedKey{ 0 };
	};

	struct InputBatch
	{
		std::vector<InputEvent>      inputEvents;
		std::vector<DEVICE>          deviceChanges;
		std::optional<ImGuiKeyChord> modifiers;
		bool                         clearState{ false };
		bool                         clearNavState{ false };
		bool                         console{ false };
		bool                         navBlocked{ false };
		bool                         allowMenuKeys{ false };
	};

	class Manager : public REX::Singleton<Manager>
	{
	public:
		static void Register();

		void ClearState();
		void RequestClearNavState();

		DEVICE GetInputDevice() const;
		bool   IsInputKBM() const;
		bool   IsInputGamepad() const;
		bool   CanNavigateWithMouse() const;

		static void ToggleCursor(bool a_enable);
		void        ResetCursorState();

		void AddToInputBatchQueue(RE::InputEvent* const* a_events);
		void ConsumeInputBatchQueue();

		bool IsInputPressed(const RE::InputEvent* const* a_event, std::uint32_t a_unifiedKey);
		bool IsInputReleased(const RE::InputEvent* const* a_event, std::uint32_t a_unifiedKey);

		// --- Rebinding API ---
		void             StartBinding(std::uint32_t a_currentKey, std::int32_t a_currentMod1, std::int32_t a_currentMod2, bool a_disallowModifiers = false);
		FUCK::BindResult UpdateBinding(const RE::InputEvent* const* a_event, std::uint32_t* outKey, std::int32_t* outMod1, std::int32_t* outMod2);
		bool             IsBinding() const { return _rebindCtx.active; }
		void             AbortBinding() { _rebindCtx.Reset(); }
		FUCK::BindResult GetInputBind(const RE::InputEvent* const* a_event, std::uint32_t* outKey, std::int32_t* outMod1, std::int32_t* outMod2);

		bool        UpdateManagedHotkey(const RE::InputEvent* const* a_event, FUCK::ManagedHotkey& h);
		bool        ProcessManagedHotkey(const RE::InputEvent* const* a_event, FUCK::ManagedHotkey& h);
		static bool IsTyping();
		// The console open and in charge of the input, rather than under a FUCK menu opened over it
		static bool ConsoleHasInput();
		bool        IsManagedHotkeyDown(FUCK::ManagedHotkey& h);

		bool        IsInputDown(std::uint32_t a_unifiedKey) const;
		float       GetAnalogInput(std::uint32_t a_unifiedKey) const;
		bool        IsModifierPressed(FUCK::Modifier a_modifier) const;
		static bool IsUnifiedModifier(std::uint32_t a_unifiedKey);
		bool        IsCursorMovedByJoystick() const { return _cursorMovedByJoystick; }

		// The game cursor's size against ImGui's own arrow, for ImGuiStyle::MouseCursorScale
		float GetCursorScale() const { return _cursorScale; }

		// The wheel turned in the input being processed, as it has no held state
		bool IsWheelInBatch() const { return _wheelInBatch; }

		// The mouse's own movement since last taken, in cursor pixels. Unlike the cursor it doesn't stop at the screen's edge
		ImVec2 TakeRawMouseDelta();

		const char* GetKeyName(std::uint32_t a_key) const;

		// Gamepad navigation off while any plugin asks, e.g. while its window drives the pad itself, so the shoulders and face buttons
		// can't move focus to another window. Buttons still reach ImGui as keys
		void SetGamepadNavBlockedBy(const char* a_plugin, bool a_blocked);

	private:
		void UpdateInputDevice(RE::INPUT_DEVICE a_device, InputBatch& a_batch);
		void ApplyInputDevice(DEVICE a_device);
		void CacheInputState(const RE::InputEvent* const* a_events, InputBatch& a_batch);
		bool UpdateCursorScale(RE::GFxMovieView* a_movie);  // false while the cursor isn't there to measure
		void AddRawMouseMove(const RE::MouseMoveEvent* a_event);

		bool CheckModifiersStrict(const std::uint32_t* mods, size_t count, std::int32_t req1, std::int32_t req2, std::uint32_t primaryKey) const;

		DEVICE _inputDevice{ DEVICE::kNone };
		DEVICE _renderInputDevice{ DEVICE::kNone };

		RebindContext _rebindCtx;

		std::optional<bool> _cursorInit{ std::nullopt };
		bool                _cursorMovedByJoystick{ false };
		bool                _expectingSyntheticMouseMove{ false };
		float               _cursorScale{ 1.0f };

		// The cursor movie last read and what it was set to, so it's only touched when something changed, as reading it every input frame
		// walks its display list while another mod may be rebuilding it
		const RE::GFxMovieView* _cursorMovie{ nullptr };
		std::int32_t            _cursorViewW{ 0 };
		std::int32_t            _cursorViewH{ 0 };
		std::optional<bool>     _cursorHidden;

		std::mutex            _navBlockLock;
		std::set<std::string> _navBlockers;
		bool                  _wasNavBlocked{ false };

		mutable std::shared_mutex _dataLock;
		Map<std::uint32_t, float> _keyStateCache;
		bool                      _wheelInBatch{ false };
		ImVec2                    _rawMouseDelta{ 0.0f, 0.0f };

		std::vector<Context> _contexts;

		std::mutex              _inputBatchLock;
		std::vector<InputBatch> _inputBatchQueue;
	};
}
