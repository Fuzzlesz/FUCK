#include "Camera/Effects.h"

namespace
{
	// The cells' graph time (the world's cell update adds the frame's time), frozen under the pause. Not in CommonLib
	float WorldSceneTime()
	{
		static REL::Relocation<float*> time{ REL::VariantID(514188, 400333, 0x1F83244) };
		return *time;
	}

	// The geometry's downward pass runs a shape's property controllers only with this flag set
	constexpr std::uint32_t kPropertyControllers = 0x40000;

	using Nodes            = std::vector<RE::NiPointer<RE::NiAVObject>>;
	RE::FormID visualActor = 0;
	float      sceneTime   = 0.0f;

	// ActorMagicCaster::Update's visual steps without its cast logic, called under the paused UV-slot override
	void UpdateCasterArt(RE::Actor* a_actor, float a_dt)
	{
		using Flags = RE::ActorMagicCaster::Flags;
		for (const auto source : { RE::MagicSystem::CastingSource::kLeftHand, RE::MagicSystem::CastingSource::kRightHand }) {
			auto* const caster = static_cast<RE::ActorMagicCaster*>(a_actor->GetMagicCaster(source));
			if (!caster) {
				continue;
			}
			if (caster->castingArt) {
				if (caster->flags.none(Flags::kCastingArtAttached)) {
					caster->CheckAttachCastingArt();
				}
				continue;
			}
			// As Update builds it: the dword 0x1000000 at +0x28 is unk2B, the word 1 at +0x2C is unk2C
			RE::BSAnimationUpdateData data{};
			data.deltaTime = a_dt;
			data.unk2B     = true;
			data.unk2C     = true;
			data.unk2E     = true;
			caster->UpdateAnimationGraphManager(data);
		}
	}

	// The temp effects' own updates, which the paused world skips: a shader's membrane and particles (34913) and an art's sequences (34657).
	// An effect about to run out is held at its age, as the engine would finish it with the world running
	void UpdateTempEffects(RE::Actor* a_actor, float a_dt)
	{
		auto* const lists = RE::ProcessLists::GetSingleton();
		if (!lists) {
			return;
		}
		const auto          handle = a_actor->GetHandle();
		RE::BSSpinLockGuard guard(lists->magicEffectsLock);
		for (const auto& temp : lists->magicEffects) {
			if (!temp) {
				continue;
			}
			const auto type = temp->GetType();
			if (type != RE::TEMP_EFFECT_TYPE::kRefShader && type != RE::TEMP_EFFECT_TYPE::kRefModel &&
				type != RE::TEMP_EFFECT_TYPE::kRefDefault) {
				continue;
			}
			auto* const effect = static_cast<RE::ReferenceEffect*>(temp.get());
			if (effect->target != handle || effect->finished) {
				continue;
			}
			if (effect->lifetime >= 0.0f && effect->age + a_dt >= effect->lifetime) {
				continue;
			}
			effect->Update(a_dt);
		}
	}

	// Effects already dealt with, as finished ones stay listed until the game unpauses
	std::unordered_set<std::uint32_t> g_unlit;

	// Lights a plugin attached to an effect stay lit until the game unpauses and ends it. They can be attached to the hand rather than
	// the art, if it hadn't loaded yet, so they're found by the effect ID in their name
	void HideLightsOf(RE::NiAVObject* a_root, const std::vector<std::string>& a_ids)
	{
		if (!a_root || a_ids.empty()) {
			return;
		}
		RE::BSVisit::TraverseScenegraphLights(a_root, [&](RE::NiPointLight* a_light) {
			const std::string_view name = a_light->name.c_str();
			if (std::ranges::any_of(a_ids, [&](const auto& id) { return name.contains(id); })) {
				a_light->SetAppCulled(true);
			}
			return RE::BSVisit::BSVisitControl::kContinue;
		});
	}

	// A finished art's 3D is taken off by the world's update, which the pause stops, so each one finished in a paused menu would stay
	// where it hung, over whatever replaced it. Taken off here instead, its effect left for the world to clear
	void DetachFinished(RE::Actor* a_actor)
	{
		auto* const lists = RE::ProcessLists::GetSingleton();
		if (!lists) {
			return;
		}
		std::vector<std::string> ids;
		{
			const auto          handle = a_actor->GetHandle();
			RE::BSSpinLockGuard guard(lists->magicEffectsLock);
			for (const auto& temp : lists->magicEffects) {
				if (!temp || temp->GetType() != RE::TEMP_EFFECT_TYPE::kRefModel) {
					continue;
				}
				auto* const effect = static_cast<RE::ModelReferenceEffect*>(temp.get());
				if (effect->target != handle || !effect->finished) {
					continue;
				}
				auto* const art = effect->artObject3D.get();
				if (g_unlit.insert(effect->effectID).second) {
					ids.push_back(std::format("({})#", effect->effectID));
					HideLightsOf(art, { ids.back() });
				}
				if (art && art->parent) {
					art->parent->DetachChild(art);
				}
			}
		}
		HideLightsOf(a_actor->Get3D(false), ids);
	}

	void CollectAnimatedWorn(RE::Actor* a_actor, Nodes& a_out)
	{
		const auto& biped = a_actor->GetBiped1(false);
		if (!biped) {
			return;
		}
		const auto walk = [&](auto&& a_self, RE::NiAVObject* a_object) -> void {
			if (!a_object) {
				return;
			}
			if (a_object->GetControllers()) {
				a_out.emplace_back(a_object);
				return;
			}
			if (a_object->AsGeometry()) {
				if (a_object->GetFlags().underlying() & kPropertyControllers) {
					a_out.emplace_back(a_object);
				}
				return;
			}
			if (auto* const node = a_object->AsNode()) {
				for (auto& child : node->GetChildren()) {
					a_self(a_self, child.get());
				}
			}
		};
		std::unordered_set<RE::NiAVObject*> seen;
		for (auto& object : biped->objects) {
			auto* const clone = object.partClone.get();
			if (clone && seen.insert(clone).second) {
				walk(walk, clone);
			}
		}
	}

	void CollectVisuals(RE::Actor* actor, Nodes& nodes)
	{
		const auto handle = actor->GetHandle();
		if (auto* lists = RE::ProcessLists::GetSingleton()) {
			RE::BSSpinLockGuard guard(lists->magicEffectsLock);
			for (const auto& temp : lists->magicEffects) {
				if (!temp)
					continue;
				if (temp->GetType() == RE::TEMP_EFFECT_TYPE::kRefModel) {
					auto* effect = static_cast<RE::ModelReferenceEffect*>(temp.get());
					if (effect->target == handle && !effect->finished && effect->artObject3D)
						nodes.emplace_back(effect->artObject3D.get());
				} else if (temp->GetType() == RE::TEMP_EFFECT_TYPE::kRefShader) {
					auto* effect = static_cast<RE::ShaderReferenceEffect*>(temp.get());
					if (effect->target != handle)
						continue;
					if (effect->lastRootNode)
						nodes.emplace_back(effect->lastRootNode.get());
					for (auto& set : effect->particleShaders) {
						auto* prop = set.particleShaderProp.get();
						if (auto* geom = prop ? prop->particleShaderGeometry.get() : nullptr) {
							// a BSGeometry by single inheritance, only declared in CommonLib
							nodes.emplace_back(reinterpret_cast<RE::NiAVObject*>(geom));
						}
					}
				}
			}
		}
		CollectAnimatedWorn(actor, nodes);
		auto* root = actor->Get3D(false);
		for (const char* name : { "NPC L MagicNode [LMag]", "NPC R MagicNode [RMag]" }) {
			auto* hand = root ? root->GetObjectByName(name) : nullptr;
			if (auto* node = hand ? hand->AsNode() : nullptr) {
				for (const auto& child : node->GetChildren()) {
					if (child && child->AsNode())
						nodes.emplace_back(child.get());
				}
			}
		}
	}

	// An art's refraction layer refracts a screen the menu's render doesn't fill
	std::vector<RE::NiPointer<RE::NiAVObject>> g_hazeHidden;

	void HideHaze(RE::Actor* a_actor)
	{
		auto* const lists = RE::ProcessLists::GetSingleton();
		if (!lists) {
			return;
		}
		Nodes arts;
		{
			const auto          handle = a_actor->GetHandle();
			RE::BSSpinLockGuard guard(lists->magicEffectsLock);
			for (auto& ptr : lists->magicEffects) {
				auto* const temp = ptr.get();
				if (temp && temp->GetType() == RE::TEMP_EFFECT_TYPE::kRefModel) {
					auto* const m = static_cast<RE::ModelReferenceEffect*>(temp);
					if (m->target == handle && m->artObject3D) {
						arts.emplace_back(m->artObject3D.get());
					}
				}
			}
		}
		const auto walk = [&](auto&& a_self, RE::NiAVObject* a_object) -> void {
			if (!a_object) {
				return;
			}
			if (auto* const geom = a_object->AsGeometry()) {
				auto* const shade = geom->GetGeometryRuntimeData().shaderProperty.get();
				if (!shade) {
					return;
				}
				const bool refract = (shade->flags.underlying() &
										 static_cast<std::uint64_t>(RE::BSShaderProperty::EShaderPropertyFlag::kRefraction)) != 0;
				if (refract && !geom->GetAppCulled()) {
					geom->SetAppCulled(true);
					g_hazeHidden.emplace_back(geom);
				}
				return;
			}
			if (auto* const node = a_object->AsNode()) {
				for (auto& child : node->GetChildren()) {
					a_self(a_self, child.get());
				}
			}
		};
		for (const auto& art : arts) {
			walk(walk, art.get());
		}
	}

	void ShowHaze()
	{
		for (auto& geom : g_hazeHidden) {
			if (geom) {
				geom->SetAppCulled(false);
			}
		}
		g_hazeHidden.clear();
	}

	// A weapon equipped over a spell leaves the spell's art on the magic node. The caster's currentSpell is set only
	// mid-cast, so the hand's equipped object says what it holds. Art a live effect still holds there isn't stale, as one a plugin plays
	std::vector<RE::NiPointer<RE::NiAVObject>> g_staleHidden;

	void HideStaleHandArt(RE::Actor* a_actor)
	{
		std::unordered_set<RE::NiAVObject*> live;
		if (auto* const lists = RE::ProcessLists::GetSingleton()) {
			const auto          handle = a_actor->GetHandle();
			RE::BSSpinLockGuard guard(lists->magicEffectsLock);
			for (const auto& temp : lists->magicEffects) {
				if (temp && temp->GetType() == RE::TEMP_EFFECT_TYPE::kRefModel) {
					auto* const effect = static_cast<RE::ModelReferenceEffect*>(temp.get());
					if (effect->target == handle && !effect->finished && effect->artObject3D) {
						live.insert(effect->artObject3D.get());
					}
				}
			}
		}
		for (const auto source : { RE::MagicSystem::CastingSource::kLeftHand, RE::MagicSystem::CastingSource::kRightHand }) {
			const bool  left       = source == RE::MagicSystem::CastingSource::kLeftHand;
			auto* const caster     = static_cast<RE::ActorMagicCaster*>(a_actor->GetMagicCaster(source));
			auto* const held       = a_actor->GetEquippedObject(left);
			const bool  heldWeapon = held && !held->Is(RE::FormType::Spell) && !held->Is(RE::FormType::Scroll);
			if (!caster || !caster->magicNode || !heldWeapon) {
				continue;
			}
			if (auto* const node = caster->magicNode->AsNode()) {
				for (auto& child : node->GetChildren()) {
					if (child && !child->GetAppCulled() && !live.contains(child.get())) {
						child->SetAppCulled(true);
						g_staleHidden.emplace_back(child);
					}
				}
			}
		}
	}

	void ShowStaleHandArt()
	{
		for (auto& o : g_staleHidden) {
			if (o) {
				o->SetAppCulled(false);
			}
		}
		g_staleHidden.clear();
	}

}

namespace Effects
{
	void Advance(RE::Actor* actor, float dt, bool menuPaused)
	{
		if (!actor || !actor->Get3D(false)) {
			Reset();
			return;
		}
		if (visualActor != actor->GetFormID()) {
			ShowHaze();
			ShowStaleHandArt();
			sceneTime   = WorldSceneTime();
			visualActor = actor->GetFormID();
		}
		const float step = std::clamp(dt, 0.0f, 0.05f);
		sceneTime += step;
		DetachFinished(actor);
		Nodes nodes;
		CollectVisuals(actor, nodes);
		std::unordered_set<RE::NiAVObject*> roots;
		for (const auto& node : nodes)
			roots.insert(node.get());
		RE::NiUpdateData data{};
		data.time  = sceneTime;
		data.flags = RE::NiUpdateData::Flag::kDirty;
		// Float controllers write the other texCoordOffset slot unless this is 0, and only a running world flips
		// the read slot, so zero it for the step as the menu's 3D render does
		struct VisibleUVSlot
		{
			std::uint32_t& slot;
			std::uint32_t  saved;
			~VisibleUVSlot() { slot = saved; }
		};
		{
			auto&               flipMode = RE::BSShaderManager::State::GetSingleton().textureTransformFlipMode;
			const VisibleUVSlot restore{ flipMode, std::exchange(flipMode, 0u) };
			if (step > 0.0f) {
				UpdateTempEffects(actor, step);
			}
			for (auto* node : roots) {
				auto* ancestor = node->parent;
				while (ancestor && !roots.contains(ancestor))
					ancestor = ancestor->parent;
				if (!ancestor)
					node->Update(data);
			}
			if (step > 0.0f)
				UpdateCasterArt(actor, step);
		}
		ShowStaleHandArt();
		if (menuPaused) {
			HideHaze(actor);
			HideStaleHandArt(actor);
		} else {
			ShowHaze();
		}
	}

	void Reset()
	{
		ShowHaze();
		ShowStaleHandArt();
		g_unlit.clear();
		visualActor = 0;
	}

}
