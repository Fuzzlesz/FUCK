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
			// clang-format off
			bool on       = false;
			bool justOn   = false;
			bool justOff  = false;
			// clang-format on

			void Set(bool a_on)
			{
				justOn  = a_on && !on;
				justOff = !a_on && on;
				on      = a_on;
			}
		};
		// Separate, as windows can let the keyboard through while blocking the rest
		static inline Block s_keyboard;
		static inline Block s_rest;
		// Keys swallowed while blocking, until they're physically released
		static inline Set<uint32_t> s_blockedKeys;

		// RB is the camera's gamepad modifier. Released sooner than this, it was just a tap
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

			// Game menu passthrough. Only relevant when a kCloseOnGameMenu window is open
			if (a_allowGameMenus) {
				// clang-format off
				return cmd == userEvents->tweenMenu  || cmd == userEvents->journal        ||
				       cmd == userEvents->map        || cmd == userEvents->quickMap       ||
				       cmd == userEvents->inventory  || cmd == userEvents->quickInventory ||
				       cmd == userEvents->quickMagic || cmd == userEvents->stats          ||
				       cmd == userEvents->quickStats || cmd == userEvents->favorites      ;
				// clang-format on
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

					// Send a tap of RB on to the game, so a menu's bumper still works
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
			// Only lock up to the dispatch, as the game's own handlers run in that
			{
				std::scoped_lock lock(ImGui::Renderer::frameLock);

				// Update keystate tracking
				MANAGER(Input)->ProcessInputEvents(a_events);

				auto* manager = FUCKMan::GetSingleton();

				// Don't interfere while the console has the input
				const bool consoleOpen = Input::Manager::ConsoleHasInput();

				// Process menu input (may change the open/blocked state mid-frame)
				const bool consumed = manager->ProcessAsyncInput(a_events);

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

			// Dispatch the filtered events. Don't unpause the game for this, as it lets the player's controls run mid-menu
			func(a_dispatcher, a_events);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	void Install()
	{
		// Same address-library ID as SE, but VR's call site is at 0x81
		REL::Relocation<std::uintptr_t> inputUnk(RELOCATION_ID(67315, 68617), REL::Relocate(0x7B, 0x7B, 0x81));
		stl::write_thunk_call<ProcessInputQueue>(inputUnk.address());

		Journal::Install();
		Camera::Manager::InstallHooks();

		logger::info("Installed Input Hooks");
	}
}
