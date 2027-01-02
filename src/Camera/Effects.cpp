#include "Camera/Effects.h"

namespace
{
	// The cells' animation time, which stops under the pause. Not in CommonLib
	float WorldSceneTime()
	{
		static REL::Relocation<float*> time{ REL::VariantID(514188, 400333, 0x1F83244) };
		return *time;
	}

	// A shape's property controllers only run in the geometry's downward pass with this flag set
	constexpr std::uint32_t kPropertyControllers = 0x40000;

	using Nodes            = std::vector<RE::NiPointer<RE::NiAVObject>>;
	RE::FormID visualActor = 0;
	float      sceneTime   = 0.0f;

	// The visual half of ActorMagicCaster::Update, without its casting. Called under the paused UV-slot override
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
			// Same as Update builds it: 0x1000000 at +0x28 is unk2B, and 1 at +0x2C is unk2C
			RE::BSAnimationUpdateData data{};
			data.deltaTime = a_dt;
			data.unk2B     = true;
			data.unk2C     = true;
			data.unk2E     = true;
			caster->UpdateAnimationGraphManager(data);
		}
	}

	// An art effect whose model hasn't loaded yet
	bool IsLoading(RE::BSTempEffect* a_effect)
	{
		if (a_effect->GetType() != RE::TEMP_EFFECT_TYPE::kRefModel)
			return false;
		const auto* const model = static_cast<RE::ModelReferenceEffect*>(a_effect);
		return model->cloneTask && !model->artObject3D;
	}

	// Runs the temp effects' own updates, which the pause skips: a shader's membrane and particles (34913), and an art's
	// sequences (34657). Effects about to run out are held there, for the engine to finish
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
			if (effect->target != handle || (effect->finished && !IsLoading(effect))) {
				continue;
			}
			if (effect->lifetime >= 0.0f && effect->age + a_dt >= effect->lifetime) {
				continue;
			}
			if (!effect->finished) {
				effect->Update(a_dt);
				continue;
			}
			// One stopped while it's loading still has to load, so EndFinished() can end it next frame. It's hidden until then
			effect->finished = false;
			effect->Update(a_dt);
			effect->finished = true;
			if (auto* const art = effect->Get3D())
				art->SetAppCulled(true);
		}
	}

	// The game's own cleanup of finished effects stops under the pause. Without this, every spell previewed in a menu
	// would stay on screen and in memory until it closed
	void EndFinished(RE::Actor* a_actor)
	{
		auto* const lists = RE::ProcessLists::GetSingleton();
		if (!lists) {
			return;
		}
		std::vector<RE::NiPointer<RE::BSTempEffect>> ended;
		{
			const auto          handle  = a_actor->GetHandle();
			auto&               effects = lists->magicEffects;
			RE::BSSpinLockGuard guard(lists->magicEffectsLock);
			for (std::uint32_t i = 0; i < effects.size();) {
				auto* const temp   = effects[i].get();
				auto* const effect = temp && temp->GetType() == RE::TEMP_EFFECT_TYPE::kRefModel ? static_cast<RE::ModelReferenceEffect*>(temp) : nullptr;
				// Leave anything still loading
				if (!effect || effect->target != handle || !effect->finished || IsLoading(effect)) {
					++i;
					continue;
				}
				ended.push_back(effects[i]);
				effects.erase(effects.begin() + i);
			}
		}
		for (const auto& effect : ended) {
			const RE::NiPointer<RE::NiAVObject> art{ effect->Get3D() };
			effect->Detach();
			if (art && art->parent) {
				art->parent->DetachChild(art.get());
			}
		}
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
							// Inherits from BSGeometry, but CommonLib only forward declares it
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

	// Refraction needs the full screen behind it, which menus don't render
	std::vector<RE::NiPointer<RE::NiAVObject>> g_hazeHidden;

	void HideHaze(RE::Actor* a_actor)
	{
		// Drop any whose art has ended, as only we still hold them
		std::erase_if(g_hazeHidden, [](const auto& a_geom) { return a_geom->GetRefCount() == 1; });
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

	// Equipping a weapon over a spell leaves the spell's art on the magic node. currentSpell is only set mid-cast, so check
	// what's equipped. Art from a live effect isn't stale, as a plugin may be playing it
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
		EndFinished(actor);
		Nodes nodes;
		CollectVisuals(actor, nodes);
		std::unordered_set<RE::NiAVObject*> roots;
		for (const auto& node : nodes)
			roots.insert(node.get());
		RE::NiUpdateData data{};
		data.time  = sceneTime;
		data.flags = RE::NiUpdateData::Flag::kDirty;
		// Float controllers write to the other texCoordOffset slot unless this is 0, and only a running world flips it.
		// Zero it for the step, like the menu's 3D render does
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
		visualActor = 0;
	}

}
