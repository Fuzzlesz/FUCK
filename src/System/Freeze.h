#pragma once

namespace Freeze
{
	// Holds actors still for plugins, e.g. to pose them.
	// An actor stays frozen while any plugin holds it, so plugins can't release each other's
	class Manager final : public REX::Singleton<Manager>
	{
	public:
		// a_holdPhysics: keep FSMP and CBPC paused with the game, as they can't be held for a single actor
		void SetFrozen(const char* a_pluginName, RE::Actor* a_actor, bool a_frozen, bool a_holdPhysics = true);
		bool IsFrozen(RE::Actor* a_actor) const;
		bool HoldsPhysics() const;

		// Keeps frozen actors from blinking
		void OnFrame();

		// Releases everything before a save loads, in case a plugin didn't get to
		void ReleaseAll();

	private:
		static void Apply(RE::Actor* a_actor, bool a_frozen);
		static void HoldEyes(RE::Actor* a_actor);

		struct Hold
		{
			RE::ActorHandle       actor;
			StringMap<bool> plugins;  // the plugins holding it, and whether each holds physics too
		};

		Map<std::uint32_t, Hold> _frozen;  // by the actor's handle
	};
}
