#include "Camera/Physics.h"

#include "Camera/Manager.h"
#include "System/Freeze.h"

namespace Physics
{
	namespace
	{
		// Whether the session wants physics and the pause would stop them. Not during a freeze, as physics would keep moving on a frozen actor
		bool IsWanted(RE::UI* a_ui, RE::Main* a_main)
		{
			return MANAGER(Camera)->RunsPhysics() && !MANAGER(Freeze)->HoldsPhysics() &&
			       (a_ui->GameIsPaused() || a_main->GetRuntimeData().freezeTime);
		}

		// ==================================================
		// FSMP
		// ==================================================

		// The call FSMP hooks to step its physics (its MainHooks::UpdateHook1)
		std::uintptr_t CallSite()
		{
			static const REL::Relocation<std::uintptr_t> site{ REL::VariantID(35551, 36544, 0x5B6D70), REL::VariantOffset(0x11F, 0x160, 0x11F) };
			return site.address();
		}

		// Where the call goes now, which changes with each hook on it
		std::uintptr_t CallTarget()
		{
			const auto site = CallSite();
			return site + 5 + *reinterpret_cast<const std::int32_t*>(site + 1);
		}

		// The game's own values for everything we change around FSMP's step: the pause, the frame time, and whether the weapon's sheathed
		struct Saved
		{
			bool                unpaused   = false;
			std::uint32_t       pauses     = 0;
			bool                freezeTime = false;
			float               delta      = 0.0f;
			float               realDelta  = 0.0f;
			std::optional<bool> sheathed;
		};
		std::optional<Saved> g_saved;

		std::uintptr_t g_innerTarget = 0;
		bool           g_fsmpActive  = false;  // both hooks are on, with FSMP's between them

		// Averaged frame time, in seconds. FSMP skips its step on frames much shorter than usual, e.g. right after a stutter. Its bones
		// would then be drawn without physics for that frame, as updating the subject's 3D puts them back
		float g_step = 1.0f / 60.0f;

		struct Inner
		{
			static void thunk(RE::Main* a_main)
			{
				func(a_main);

				auto ui     = RE::UI::GetSingleton();
				auto timer  = RE::BSTimer::GetSingleton();
				auto camera = RE::PlayerCamera::GetSingleton();
				if (!g_fsmpActive || !ui || !timer)
					return;

				const bool paused = IsWanted(ui, a_main);
				const bool shown  = camera && MANAGER(Camera)->IsSubject(RE::PlayerCharacter::GetSingleton());

				// Averaged even with no session, as a menu's first frame is often a long one
				constexpr float AVERAGE_RATE = 0.1f;
				constexpr float MAX_STEP     = 0.1f;
				const float     frame        = paused ? timer->realTimeDelta : timer->delta;
				if (frame > 0.0f)
					g_step = std::lerp(g_step, std::min(frame, MAX_STEP), AVERAGE_RATE);

				if (!paused && !shown)
					return;

				g_saved            = Saved{};
				g_saved->delta     = timer->delta;
				g_saved->realDelta = timer->realTimeDelta;
				if (frame > 0.0f) {
					// FSMP can be set to use either
					timer->delta         = g_step;
					timer->realTimeDelta = g_step;
				}
				if (paused) {
					auto& runtime       = a_main->GetRuntimeData();
					g_saved->unpaused   = true;
					g_saved->pauses     = ui->numPausesGame;
					g_saved->freezeTime = runtime.freezeTime;
					ui->numPausesGame   = 0;
					runtime.freezeTime  = false;
				}

				// FSMP limits how fast the player's skeleton turns with their weapon sheathed, so physics lagged behind a dragged
				// subject. Pretending it's drawn for the step avoids that
				if (shown)
					g_saved->sheathed = std::exchange(camera->GetRuntimeData2().isWeapSheathed, false);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Outer
		{
			static void thunk(RE::Main* a_main)
			{
				func(a_main);

				if (!g_saved)
					return;

				if (auto timer = RE::BSTimer::GetSingleton()) {
					timer->delta         = g_saved->delta;
					timer->realTimeDelta = g_saved->realDelta;
				}
				if (g_saved->unpaused) {
					if (auto ui = RE::UI::GetSingleton())
						ui->numPausesGame = g_saved->pauses;
					a_main->GetRuntimeData().freezeTime = g_saved->freezeTime;
				}
				if (auto camera = RE::PlayerCamera::GetSingleton(); camera && g_saved->sheathed)
					camera->GetRuntimeData2().isWeapSheathed = *g_saved->sheathed;
				g_saved.reset();
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// ==================================================
		// CBPC
		// ==================================================

		using MenuSource = RE::BSTEventSource<RE::MenuOpenCloseEvent>;
		using MenuSink   = RE::BSTEventSink<RE::MenuOpenCloseEvent>;

		std::uintptr_t g_cbpcBase    = 0;
		std::size_t    g_cbpcSize    = 0;
		bool           g_cbpcRunning = false;  // CBPC thinks RaceMenu is open

		// CBPC's sink is the one whose code lives in its DLL
		MenuSink* FindCbpcSink(MenuSource* a_source)
		{
			RE::BSSpinLockGuard locker(a_source->lock);
			for (auto sink : a_source->sinks) {
				const auto vtable = sink ? *reinterpret_cast<std::uintptr_t*>(sink) : 0;
				if (vtable >= g_cbpcBase && vtable < g_cbpcBase + g_cbpcSize)
					return sink;
			}
			return nullptr;
		}

		void TellCbpc(RE::UI* a_ui, bool a_raceMenuOpen)
		{
			auto source = static_cast<MenuSource*>(a_ui);
			auto sink   = FindCbpcSink(source);
			if (!sink)
				return;

			RE::MenuOpenCloseEvent event{};
			event.menuName = RE::RaceSexMenu::MENU_NAME;
			event.opening  = a_raceMenuOpen;
			sink->ProcessEvent(&event, source);

			g_cbpcRunning = a_raceMenuOpen;
		}
	}

	void OnPostLoad()
	{
		if (GetModuleHandleW(L"hdtSMP64.dll")) {
			stl::write_thunk_call<Inner>(CallSite());
			g_innerTarget = CallTarget();
		}

		if (const auto module = GetModuleHandleW(L"cbp.dll")) {
			const auto base = reinterpret_cast<std::uintptr_t>(module);
			const auto dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			const auto nt   = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
			g_cbpcBase      = base;
			g_cbpcSize      = nt->OptionalHeader.SizeOfImage;
			logger::info("CBPC found, so its physics run in paused camera sessions that ask for them");
		}
	}

	void OnDataLoaded()
	{
		if (!g_innerTarget)
			return;

		// Nothing hooked the call after our inner hook, so FSMP isn't there
		if (CallTarget() == g_innerTarget) {
			logger::info("FSMP didn't hook its frame call after FUCK, so its physics stay paused with the game");
			return;
		}

		stl::write_thunk_call<Outer>(CallSite());
		g_fsmpActive = true;
		logger::info("FSMP found, so its physics run in paused camera sessions that ask for them");
	}

	void OnFrame()
	{
		auto ui   = RE::UI::GetSingleton();
		auto main = RE::Main::GetSingleton();
		if (!g_cbpcBase || !ui || !main)
			return;

		// CBPC already runs in the real RaceMenu, which tells it when it closes
		if (ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME))
			return;

		const bool wanted = IsWanted(ui, main);
		if (wanted != g_cbpcRunning)
			TellCbpc(ui, wanted);
	}
}
