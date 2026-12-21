#include "FUCK-Man.h"

#include "Camera/Manager.h"
#include "ImGui/Renderer.h"

#include "Hooks.h"
#include "Input.h"
#include "Journal.h"

namespace Hooks
{
	struct ProcessInputQueue
	{
		// What's kept from the game, and whether that changed this frame
		struct Block
		{
			bool on       = false;
			bool justOn   = false;
			bool justOff  = false;

			void Set(bool a_on)
			{
				justOn  = a_on && !on;
				justOff = !a_on && on;
				on      = a_on;
			}
		};
		// The keyboard has its own, as a window can let it through while it holds the rest
		static inline Block s_keyboard;
		static inline Block s_rest;
		// Tracks keys swallowed while blocking, held until physically released
		static inline Set<uint32_t> s_blockedKeys;

		// The camera's gamepad modifier (RB) released this soon is a tap, too quick to have moved the camera
		static constexpr float kModifierTapSecs = 0.25f;

		static bool IsModifier(RE::ButtonEvent* a_btn)
		{
			return Input::Keymap::GetUnifiedKey(a_btn->GetDevice(), a_btn->GetIDCode()) == Input::Keymap::kGP_RB;
		}

		static bool IsWhitelisted(RE::ButtonEvent* a_btn, bool a_allowGameMenus)
		{
			auto userEvents = RE::UserEvents::GetSingleton();
			auto cmd        = a_btn->QUserEvent();
			if (!userEvents || cmd.empty())
				return false;

			// Always allow Screenshot and Console through the block
			if (cmd == userEvents->screenshot || cmd == userEvents->console)
				return true;

			// Game menu passthrough — only relevant when a kCloseOnGameMenu window is open
			if (a_allowGameMenus) {
				return cmd == userEvents->tweenMenu  || cmd == userEvents->journal        ||
				       cmd == userEvents->map        || cmd == userEvents->quickMap       ||
				       cmd == userEvents->inventory  || cmd == userEvents->quickInventory ||
				       cmd == userEvents->quickMagic || cmd == userEvents->stats          ||
				       cmd == userEvents->quickStats || cmd == userEvents->favorites      ;
			}
			return false;
		}

		static void FilterButton(RE::ButtonEvent* a_btn, const Block& a_block, bool a_allowGameMenus)
		{
			auto&          rd     = a_btn->GetRuntimeData();
			const uint32_t device = static_cast<uint32_t>(a_btn->GetDevice());
			const uint32_t id     = a_btn->GetIDCode();
			const uint32_t hash   = (device << 16) | id;

			// Drop orphaned releases for keys the game never saw go down
			if (rd.value == 0.0f) {
				if (s_blockedKeys.contains(hash)) {
					s_blockedKeys.erase(hash);

					// A tap of the camera's modifier reaches the game as a press, so a menu's bumper still works
					if (!a_block.on && IsModifier(a_btn) && rd.heldDownSecs < kModifierTapSecs && MANAGER(Camera)->PassesModifierTaps()) {
						rd.value        = 1.0f;
						rd.heldDownSecs = 0.0f;
						return;
					}

					rd.heldDownSecs = 0.0f;
				}
				return;
			}

			if (a_block.on) {
				if (IsWhitelisted(a_btn, a_allowGameMenus))
					return;

				if (a_block.justOn && rd.heldDownSecs > 0.0f) {
					// Game already saw this key go down, send a release so it doesn't get stuck
					rd.value = 0.0f;
				} else {
					// Zero-out the event
					rd.value        = 0.0f;
					rd.heldDownSecs = 0.0f;
				}
				s_blockedKeys.insert(hash);
				return;
			}

			// Keys held across the block boundary stay swallowed until physically released
			if (a_block.justOff)
				s_blockedKeys.insert(hash);

			if (s_blockedKeys.contains(hash)) {
				rd.value        = 0.0f;
				rd.heldDownSecs = 0.0f;
			}
		}

		static void NeutraliseEvent(RE::InputEvent* a_event)
		{
			// Zero-out the event
			if (auto idEvent = a_event->AsIDEvent()) {
				if (auto thumb = idEvent->AsThumbstickEvent()) {
					thumb->xValue = 0.0f;
					thumb->yValue = 0.0f;
				} else if (auto mouse = idEvent->AsMouseMoveEvent()) {
					mouse->mouseInputX = 0;
					mouse->mouseInputY = 0;
				}
			} else if (auto charEvent = a_event->AsCharEvent()) {
				charEvent->keyCode = 0;
			}
		}

		static void thunk(RE::BSTEventSource<RE::InputEvent*>* a_dispatcher, RE::InputEvent* const* a_events)
		{
			// Up to the dispatch, which the game's own handlers run in
			{
				std::scoped_lock lock(ImGui::Renderer::frameLock);

				// Update keystate tracking
				MANAGER(Input)->ProcessInputEvents(a_events);

				auto* manager = FUCKMan::GetSingleton();

				// Do not interfere while the console has the input, rather than a FUCK menu opened over it
				const bool consoleOpen = Input::Manager::ConsoleHasInput();

				// Process menu input (may change the open/blocked state mid-frame)
				const bool consumed = manager->ProcessAsyncInput(a_events);

				// State after processing
				s_rest.Set(!consoleOpen && (manager->IsInputBlocked() || consumed));
				s_keyboard.Set(!consoleOpen && (manager->IsKeyboardBlocked() || consumed));

				if (a_events && *a_events) {
					const bool allowGameMenus = !manager->IsOpen() && manager->HasWindowWithFlag(FUCK::WindowFlags::kCloseOnGameMenu) && !ImGui::GetIO().WantTextInput;

					for (auto iter = *a_events; iter; iter = iter->next) {
						const auto& block = iter->GetDevice() == RE::INPUT_DEVICE::kKeyboard ? s_keyboard : s_rest;
						if (auto btn = iter->AsButtonEvent()) {
							FilterButton(btn, block, allowGameMenus);
						} else if (block.on) {
							NeutraliseEvent(iter);
						}
					}
				}
			}

			// Dispatch the filtered/zeroed events. Not unpaused for it: a paused game's menu has already released the player's keys, and
			// unpausing here (on the input thread) let the player's controls run mid-menu, which the game never does
			func(a_dispatcher, a_events);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	void Install()
	{
		// Same address-library ID as SE, but VR's call site sits at 0x81
		REL::Relocation<std::uintptr_t> inputUnk(RELOCATION_ID(67315, 68617), REL::Relocate(0x7B, 0x7B, 0x81));
		stl::write_thunk_call<ProcessInputQueue>(inputUnk.address());

		Journal::Install();
		Camera::Manager::InstallHooks();

		logger::info("Installed Input Hooks");
	}
}
