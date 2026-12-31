#include "Camera/Manager.h"

#include "FUCK-Man.h"
#include "ImGui/Widgets.h"
#include "API/IconsFontAwesome6.h"
#include "Camera/Effects.h"
#include "System/Input.h"
#include "System/InputMap.h"
#include "System/Obstructions.h"
#include "System/Settings.h"

#define SMOOTHCAM_API_COMMONLIB
#include "API/CinemacamAPI.h"
#include "API/SmoothCamAPI.h"
#include "API/TrueDirectionalMovementAPI.h"

namespace
{
	constexpr auto SHOWN_VIEW_AGE = std::chrono::milliseconds(500);  // how lately a view was drawn to still be eased from

	// A bone that's just been rebuilt can be anywhere until its first update, which would frame a point far off and leave the camera there
	bool IsPlaced(const RE::NiAVObject& a_bone, const RE::Actor& a_actor)
	{
		constexpr float MAX_REACH = 1500.0f;  // from where they stand, enough for a dragon
		return a_bone.world.translate.GetDistance(a_actor.GetPosition()) < MAX_REACH;
	}

	// The free camera's own update and pose queries, which a kFree session moves through

	struct FreeCameraUpdate
	{
		static void thunk(RE::FreeCameraState* a_this, RE::BSTSmartPointer<RE::TESCameraState>& a_nextState)
		{
			func(a_this, a_nextState);
			MANAGER(Camera)->OnFreeCameraUpdate(a_this);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	struct FreeCameraGetRotation
	{
		static void thunk(RE::FreeCameraState* a_this, RE::NiQuaternion& a_rotation)
		{
			func(a_this, a_rotation);
			MANAGER(Camera)->OverrideFreeRotation(a_this, a_rotation);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	struct FreeCameraGetTranslation
	{
		static void thunk(RE::FreeCameraState* a_this, RE::NiPoint3& a_translation)
		{
			func(a_this, a_translation);
			MANAGER(Camera)->OverrideFreeTranslation(a_this, a_translation);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	// The third-person camera's update, which places the camera itself every frame while time runs. The horse's and dragon's cameras are
	// third-person cameras too, with updates of their own
	template <class T>
	struct ThirdPersonUpdate
	{
		static void thunk(T* a_this, RE::BSTSmartPointer<RE::TESCameraState>& a_nextState)
		{
			func(a_this, a_nextState);
			MANAGER(Camera)->OnThirdPersonUpdate(a_this);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	// The player camera's update, in any state. Other mods hook this call too
	struct PlayerCameraUpdate
	{
		static void thunk(RE::TESCamera* a_this)
		{
			MANAGER(Camera)->OnCameraUpdating();
			func(a_this);
			MANAGER(Camera)->OnCameraUpdated();
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	// The player's animation update, which sets the bones everything on them is then placed from. A subject pose goes on straight after,
	// so what hangs from the posed bones, e.g. a spell's art in a raised hand, gives off its particles from the pose, not from where the
	// animation had the hand
	struct PlayerUpdateAnimation
	{
		static void thunk(RE::PlayerCharacter* a_this, float a_delta)
		{
			func(a_this, a_delta);
			MANAGER(Camera)->OnSubjectAnimated(a_this);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline constexpr std::size_t            idx{ 0x7D };
	};

	SmoothCamAPI::IVSmoothCam2* g_smoothCam = nullptr;

	// The camera settings and their INI keys. Defaults come from Config, and only values that differ are written
	const FUCK::INI::Fields<Camera::Config> kConfigFields{ "Camera", {
		{ "KBMPanSpeed",    &Camera::Config::kbmPanSpeed     },
		{ "KBMRotSpeed",    &Camera::Config::kbmRotSpeed     },
		{ "KBMRollSpeed",   &Camera::Config::kbmRollSpeed    },
		{ "KBMFovSpeed",    &Camera::Config::kbmZoomFovSpeed },
		{ "GPPanSpeed",     &Camera::Config::gpPanSpeed      },
		{ "GPZoomSpeed",    &Camera::Config::gpZoomSpeed     },
		{ "GPRotSpeed",     &Camera::Config::gpRotSpeed      },
		{ "GPRollSpeed",    &Camera::Config::gpRollSpeed     },
		{ "GPFovSpeed",     &Camera::Config::gpFovSpeed      },
		{ "GPDeadzone",     &Camera::Config::gpDeadzone      },
		{ "Cinematic",      &Camera::Config::cinematic       },
		{ "InvertTilt",     &Camera::Config::invertTilt      },
		{ "InvertTurn",     &Camera::Config::invertTurn      },
		{ "InvertOrbit",    &Camera::Config::invertOrbit     },
	} };

	std::string GetConfigPath()
	{
		return ::Settings::Core.GetConfigDirectory() + "camera.ini";
	}

	void UpdateCameraNode(RE::NiNode* a_node)
	{
		RE::NiUpdateData ctx;
		a_node->Update(ctx);

		// The node's update doesn't cover the world to screen matrix
		if (auto* worldCam = RE::Main::WorldRootCamera()) {
			static REL::Relocation<void (*)(RE::NiCamera*)> updateWorldToScreen{ RELOCATION_ID(69271, 70641) };
			updateWorldToScreen(worldCam);
		}
	}

	// Who a session shows, the player when it was given no subject
	RE::Actor* ShownBy(const Camera::Session& a_session)
	{
		return a_session.hasSubject ? a_session.subject.get().get() : RE::PlayerCharacter::GetSingleton();
	}

	std::string_view GetName(const Camera::Session& a_session)
	{
		// Each branch returned on its own, as a ?: of the two would make a temporary copy of the context and point at that
		if (a_session.context.empty())
			return "(unnamed)";
		return a_session.context;
	}

	// Blends from one view to another, and returns the change in FOV
	float BlendView(const FUCK::CameraPose& a_from, float a_progress, RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate, float a_fov)
	{
		namespace Maths = Camera::Maths;

		const float blend = a_progress * a_progress * (3.0f - 2.0f * a_progress);
		a_translate       = a_from.position + (a_translate - a_from.position) * blend;

		float pitch, yaw, roll;
		Maths::AnglesFromRotation(a_rotate, pitch, yaw, roll);
		const auto angle = [blend](float a_start, float a_end) {
			return a_start + std::remainder(a_end - a_start, 2.0f * std::numbers::pi_v<float>) * blend;
		};
		a_rotate = Maths::RotationFromAngles(angle(a_from.pitch, pitch), angle(a_from.yaw, yaw), angle(a_from.roll, roll));

		if (a_fov <= 0.0f || a_from.fov <= 0.0f)
			return 0.0f;

		// The subject's size on screen goes by the distance times the view's width, so the width's inverse is blended, which keeps
		// them from swelling or shrinking on the way
		const float width = 1.0f / std::lerp(1.0f / Maths::TanHalf(a_from.fov), 1.0f / Maths::TanHalf(a_fov), blend);
		return Maths::FovFromTanHalf(width) - a_fov;
	}

	// KBM/GP speeds use different units, so each maps to a shared 1-20 display with the default at 10
	bool SpeedSlider(const char* a_label, float* a_value, float a_default)
	{
		return FUCK::ScaledSliderFloat(a_label, a_value, a_default / 10.0f, a_default * 2.0f, 10.0f / a_default);
	}
}

namespace Camera
{
	void Manager::InstallHooks()
	{
		// VR's TESCameraState has an extra slot at 0x03, shifting these by one
		stl::write_vfunc<RE::FreeCameraState, FreeCameraUpdate>(REL::Relocate(0x03, 0x03, 0x04));
		stl::write_vfunc<RE::FreeCameraState, FreeCameraGetRotation>(REL::Relocate(0x04, 0x04, 0x05));
		stl::write_vfunc<RE::FreeCameraState, FreeCameraGetTranslation>(REL::Relocate(0x05, 0x05, 0x06));
		stl::write_vfunc<RE::PlayerCharacter, PlayerUpdateAnimation>();

		logger::info("Installed Camera Hooks");
	}

	void Manager::InstallLateHooks()
	{
		// Once every plugin has loaded, so this wraps any other mod's hook on the same update (e.g. SmoothCam's) and always runs last
		const auto updateIdx = REL::Relocate<std::size_t>(0x03, 0x03, 0x04);
		stl::write_vfunc<RE::ThirdPersonState,  ThirdPersonUpdate<RE::ThirdPersonState>>(updateIdx);
		stl::write_vfunc<RE::HorseCameraState,  ThirdPersonUpdate<RE::HorseCameraState>>(updateIdx);
		stl::write_vfunc<RE::DragonCameraState, ThirdPersonUpdate<RE::DragonCameraState>>(updateIdx);

		if (!REL::Module::IsVR()) {
			REL::Relocation<std::uintptr_t> update{ RELOCATION_ID(49852, 50784), 0x1A6 };
			stl::write_thunk_call<PlayerCameraUpdate>(update.address());
		}

		logger::info("Installed Third-Person Camera Hook");
	}

	void Manager::RegisterSmoothCam()
	{
		bool registered = SmoothCamAPI::RegisterInterfaceLoaderCallback(SKSE::GetMessagingInterface(), [](void* a_interface, SmoothCamAPI::InterfaceVersion a_version) {
			if (a_version == SmoothCamAPI::InterfaceVersion::V2 || a_version == SmoothCamAPI::InterfaceVersion::V3) {
				g_smoothCam = reinterpret_cast<SmoothCamAPI::IVSmoothCam2*>(a_interface);
				logger::info("Camera: obtained SmoothCam's API");
			} else {
				logger::warn("Camera: SmoothCam returned an API version FUCK doesn't support");
			}
		});

		if (!registered) {
			logger::warn("Camera: couldn't listen for SmoothCam's API");
		}
	}

	void Manager::RequestSmoothCam()
	{
		// Fails quietly when SmoothCam isn't installed
		if (!SmoothCamAPI::RequestInterface(SKSE::GetMessagingInterface(), SmoothCamAPI::InterfaceVersion::V2)) {
			logger::info("Camera: SmoothCam not found");
		}
	}

	// ==================================================
	// Settings
	// ==================================================

	void Manager::LoadSettings()
	{
		::Settings::LoadINI(GetConfigPath().c_str(), [this](CSimpleIniA& ini) { kConfigFields.Load(ini, _config); });
	}

	void Manager::SaveSettings() const
	{
		::Settings::LoadINI(GetConfigPath().c_str(), [this](CSimpleIniA& ini) { kConfigFields.Save(ini, _config); }, true);
	}

	// ==================================================
	// Sessions
	// ==================================================

	bool Manager::BeginSession(const FUCK::CameraSessionOptions* a_options)
	{
		if (!a_options || a_options->size == 0)
			return false;

		// Read only as much as the caller's version of the struct holds, so newer options keep their defaults
		FUCK::CameraSessionOptions opts;
		std::memcpy(&opts, a_options, std::min<std::size_t>(a_options->size, sizeof(opts)));

		if (!opts.client)
			return false;

		StopEaseOut();

		// The same client beginning again starts over, without being told it was taken over
		if (auto existing = Find(opts.client)) {
			if (existing == _current) {
				EndCurrent(false);
			} else {
				Remove(*existing);
			}
		}

		// kContinueView: over a resumable session on the same subject and base, its camera is carried on as it is, copied before the pause
		// clears its FOV
		Session*            continued = nullptr;
		std::optional<Core> carried;
		// A session with no subject shows the player, so the two are compared by who they show
		auto* const wanted      = opts.subject ? opts.subject : RE::PlayerCharacter::GetSingleton();
		auto* const currentShow = _current ? ShownBy(*_current) : nullptr;
		if ((opts.flags & FUCK::CameraSessionFlags::kContinueView) && _current && (_current->flags & FUCK::CameraSessionFlags::kResumable) &&
			_current->base == opts.base && IsOffsetBase(opts.base) && currentShow == wanted) {
			continued = _current;
			carried.emplace(_current->core);
			logger::info("Camera session carries on {}", GetName(*_current));
		} else if (opts.flags & FUCK::CameraSessionFlags::kContinueView) {
			if (!_current)
				logger::info("Camera session has nothing to carry on: it begins as without kContinueView");
			else
				logger::info("Camera session can't carry on {} ({}): it begins as without kContinueView", GetName(*_current),
					!(_current->flags & FUCK::CameraSessionFlags::kResumable) ? "not resumable" :
					_current->base != opts.base                               ? "another base" :
					                                                            "another subject");
		}

		// kStartFromView: the view on screen. A session's as it holds it, else the game's own (a conversation camera's) as the last frame
		// drew it, as the client may already have moved the game's camera or changed its FOV to set up its base. Not when the same client
		// showed the last frame, so one beginning again (showing someone else) cuts, even past a session its end just resumed
		std::optional<FUCK::CameraPose> startView;
		auto       camera    = RE::PlayerCamera::GetSingleton();
		const bool shownLate = _shownView && std::chrono::steady_clock::now() - _shownViewAt < SHOWN_VIEW_AGE;
		const bool ownView   = shownLate && _shownViewBy == opts.client;
		if ((opts.flags & FUCK::CameraSessionFlags::kStartFromView) && !ownView && !continued) {
			if (FUCK::CameraPose view; _current && GetShownView(view))
				startView = view;
			else if (shownLate)
				startView = _shownView;
		}

		if (_current) {
			if (_current->flags & FUCK::CameraSessionFlags::kResumable) {
				PauseCurrent(continued != nullptr);
			} else {
				EndCurrent(true);
			}
		}

		auto session        = std::make_unique<Session>(*this);
		session->client     = opts.client;
		session->context    = opts.context ? opts.context : "";
		session->base       = opts.base;
		session->flags      = opts.flags;
		session->hasSubject = opts.subject != nullptr;
		session->subject    = session->hasSubject ? opts.subject->GetHandle() : RE::ActorHandle{};
		session->alsoFramed = opts.alsoFramed ? opts.alsoFramed->GetHandle() : RE::ActorHandle{};
		session->pendingPose      = startView;
		session->pendingPoseEases = startView.has_value();

		// Its camera, framing, part and facing, its held head and what it hid, so the handover can't be seen
		if (continued) {
			std::destroy_at(&session->core);
			std::construct_at(&session->core, *carried);
			session->continued       = continued;
			// Held as it was: the same part of the body framed, the pose followed the same way, turning, the head and what's hidden
			using F              = FUCK::CameraSessionFlags;
			constexpr int kShape = static_cast<int>(F::kFrameUpperBody) | static_cast<int>(F::kFollowPose) | static_cast<int>(F::kNoTurning) |
			                       static_cast<int>(F::kHoldHeadStill) | static_cast<int>(F::kHideObstructions);
			session->flags      = static_cast<FUCK::CameraSessionFlags>((static_cast<int>(session->flags) & ~kShape) | (static_cast<int>(continued->flags) & kShape));
			session->alsoFramed = continued->alsoFramed;
			session->framedPart      = continued->framedPart;
			session->partSideView    = continued->partSideView;
			session->partSize        = continued->partSize;
			session->fixedTranslate  = continued->fixedTranslate;
			session->fixedRotate     = continued->fixedRotate;
			session->fixedSubjectPos = continued->fixedSubjectPos;
			session->hasFixedBase    = continued->hasFixedBase;
			session->subjectYaw      = continued->subjectYaw;
			session->startSubjectYaw = continued->startSubjectYaw;
			session->tilt            = continued->tilt;
			if (session->flags & F::kHoldHeadStill) {
				session->heldHead        = continued->heldHead;
				session->heldHeadTracked = continued->heldHeadTracked;
				continued->heldHead      = {};
			} else {
				ReleaseHead(*continued);
			}
			RestoreSubjectPose(*continued);
			if (session->flags & F::kHideObstructions)
				Obstructions::Hand(continued->client, opts.client);
			else
				Obstructions::Restore(continued->client);
		}

		if (camera && camera->currentState) {
			session->startingState = camera->currentState->id;
		}

		_sessions.push_back(std::move(session));
		_current = _sessions.back().get();

		if (_sessions.size() == 1) {
			namespace Keys = Input::Keymap;
			_heldAtBegin.clear();
			for (const auto key : { Keys::kMouse_Right, Keys::kMouse_Middle, Keys::kGP_RB }) {
				if (FUCK::IsInputDown(key))
					_heldAtBegin.push_back(key);
			}
		}

		EnterBase(*_current);

		// The client has set the camera up by now, so this is the pose the third-person base holds, unless it's carried on
		if (_current->base == FUCK::CameraBase::kThirdPerson && !continued) {
			if (auto node = camera ? camera->cameraRoot.get() : nullptr) {
				_current->fixedTranslate = node->local.translate;
				_current->fixedRotate    = node->local.rotate;
				if (auto subject = GetSubject())
					_current->fixedSubjectPos = subject->GetPosition();
				_current->hasFixedBase   = true;
			}

			// Moved on the held base only, so the game's own camera is left as it was
			if (_current->hasFixedBase) {
				if (_current->flags & FUCK::CameraSessionFlags::kCameraToFront)
					MoveBaseToFront();
				else if (_current->flags & FUCK::CameraSessionFlags::kFreshBase)
					MoveBaseBehind();
			}
		}

		_current->presets.Open(_current->context, _current->base == FUCK::CameraBase::kFree);
		SetUpStart(opts);
		HoldHead();
		UpdateSmoothCam();
		UpdateCinemacam();
		UpdateTDM();

		// Put on the camera now, a view handed over or the start, as a client beginning after its update for the frame (SPII swapping who it
		// shows) would otherwise have a frame drawn from where it set the camera up for its base
		if (IsOffsetBase(_current->base) && IsBaseReady(*_current))
			ApplyNode();

		logger::info("Camera session began: {}", GetName(*_current));
		Notify(FUCK::CameraEvent::kBegan, _current->context);
		return true;
	}

	void Manager::EndSession(FUCK::ICameraClient* a_client)
	{
		auto session = Find(a_client);
		if (!session)
			return;

		logger::info("Camera session ended: {}", GetName(*session));
		const std::string context = session->context;

		if (session == _current) {
			EndCurrent(false);
		} else {
			Remove(*session);
		}

		TryResume();
		UpdateSmoothCam();
		UpdateCinemacam();
		UpdateTDM();

		// A camera handed back opens on the view it was left at and eases into the resumed session's own framing, put on now so no frame
		// shows the game's
		if (_current && _current->carriedBack) {
			_current->carriedBack = false;
			if (IsBaseReady(*_current))
				ApplyNode();
		}

		Notify(FUCK::CameraEvent::kEnded, context);
	}

	void Manager::AddListener(void* a_userdata, void (*a_callback)(int, const char*, void*))
	{
		if (a_callback)
			_listeners.push_back({ a_userdata, a_callback });
	}

	void Manager::RemoveListener(void* a_userdata)
	{
		std::erase_if(_listeners, [a_userdata](const Listener& l) { return l.userdata == a_userdata; });
	}

	// A copy, as a listener may add or remove one from inside its callback
	void Manager::Notify(FUCK::CameraEvent a_event, const std::string& a_context) const
	{
		auto listeners = _listeners;
		for (const auto& l : listeners)
			l.callback(std::to_underlying(a_event), a_context.c_str(), l.userdata);
	}

	bool Manager::IsPaused(const FUCK::ICameraClient* a_client) const
	{
		auto session = Find(a_client);
		return session && session->paused;
	}

	Session* Manager::Find(const FUCK::ICameraClient* a_client) const
	{
		if (!a_client)
			return nullptr;

		auto it = std::ranges::find(_sessions, a_client, [](const auto& a_session) { return a_session->client; });
		return it != _sessions.end() ? it->get() : nullptr;
	}

	void Manager::EndCurrent(bool a_takenOver)
	{
		if (!_current)
			return;

		Effects::Reset();
		auto client = _current->client;

		// Handed back to the session it carried on, if that's the one resuming, so nothing hidden shows or the head moves between them. Still
		// on the same subject, that session keeps its own camera, and opens on the view this one shows, as kStartFromView does, easing from
		// it into its own starting framing and FOV, so nothing cuts. The subject turns back to how that session had them, as this one's
		// turns were for its own look at them
		auto handBack = _current->continued;
		if (handBack && _sessions.size() > 1 && _sessions[_sessions.size() - 2].get() == handBack) {
			if (handBack->flags & FUCK::CameraSessionFlags::kHideObstructions)
				Obstructions::Hand(client, handBack->client);
			else
				Obstructions::Restore(client);
			const bool sameSubject = ShownBy(*_current) == ShownBy(*handBack);
			if ((handBack->flags & FUCK::CameraSessionFlags::kHoldHeadStill) && sameSubject) {
				handBack->heldHead        = _current->heldHead;
				handBack->heldHeadTracked = _current->heldHeadTracked;
				_current->heldHead        = {};
			}
			if (sameSubject && IsOffsetBase(_current->base) && _current->base == handBack->base) {
				if (FUCK::CameraPose view; GetShownView(view)) {
					handBack->pendingPose      = view;
					handBack->pendingPoseEases = true;
					handBack->carriedBack      = true;
				}
				// Eased rather than snapped on resume, with the camera. Its start facing when it never turned them itself
				if (const auto to = handBack->subjectYaw ? handBack->subjectYaw : handBack->startSubjectYaw)
					handBack->turnBack = Session::TurnBack{ *to };
			}
		} else {
			Obstructions::Restore(client);
		}
		ReleaseHead(*_current);
		RestoreSubjectPose(*_current);
		RememberCamera();
		LeaveBase(*_current);

		// The current session is always the newest
		_sessions.pop_back();
		_current = nullptr;

		// Lifts the session's time freeze now, in case nothing FUCK draws is open to do it
		FUCKMan::GetSingleton()->RefreshGameState();

		if (a_takenOver) {
			client->OnCameraTakenOver();
		}
	}

	void Manager::PauseCurrent(bool a_handingOver)
	{
		Effects::Reset();
		auto& session = *_current;
		session.viewEase.reset();
		session.turnBack.reset();

		// Remembered now, as the newer session owns the base camera until this one resumes. What it hid and its held head go on to a
		// session carrying on its view
		RememberCamera();
		if (!a_handingOver) {
			Obstructions::Restore(session.client);
			ReleaseHead(session);
		}
		RestoreSubjectPose(session);

		RevertNode();
		RestoreMovement(session);
		session.core.Pause();
		session.freeFinal.valid = false;
		session.paused          = true;
		_current                = nullptr;

		logger::info("Camera session paused: {}", GetName(session));
		session.client->OnCameraPaused();
	}

	void Manager::Remove(Session& a_session)
	{
		auto it = std::ranges::find(_sessions, &a_session, [](const auto& a_ptr) { return a_ptr.get(); });
		if (it == _sessions.end())
			return;

		// What it set up for the game is still in use by the sessions above it, so the next one up takes it over rather than it being undone
		auto above = std::next(it) != _sessions.end() ? std::next(it)->get() : nullptr;
		if (above) {
			if (a_session.enteredFreeCamera && !above->enteredFreeCamera) {
				above->enteredFreeCamera   = true;
				above->previousCameraState = a_session.previousCameraState;
			}
			above->disabledSaving |= a_session.disabledSaving;

			a_session.enteredFreeCamera = false;
			a_session.disabledSaving    = false;
		}

		for (const auto& other : _sessions) {
			if (other->continued == &a_session)
				other->continued = nullptr;
		}

		LeaveBase(a_session);
		_sessions.erase(it);

		FUCKMan::GetSingleton()->RefreshGameState();
	}

	void Manager::TryResume()
	{
		if (_current || _sessions.empty())
			return;

		auto& session = *_sessions.back();
		if (!IsBaseReady(session))
			return;

		session.paused = false;
		_current       = &session;

		// Another session may have turned the subject in the meantime
		if (session.subjectYaw && !session.turnBack) {
			SetSubjectYaw(*session.subjectYaw);
		}
		HoldHead();

		FUCKMan::GetSingleton()->RefreshGameState();

		logger::info("Camera session resumed: {}", GetName(session));
		session.client->OnCameraResumed();
	}

	bool Manager::IsBaseReady(const Session& a_session) const
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		if (!camera || !camera->currentState)
			return false;

		bool inFree = camera->currentState->id == RE::CameraState::kFree;
		if (a_session.base == FUCK::CameraBase::kFree)
			return inFree;

		// An offset session over a menu's camera waits for a free-camera session above it to leave the free camera
		return !inFree || a_session.startingState == RE::CameraState::kFree;
	}

	void Manager::EnterBase(Session& a_session)
	{
		if (a_session.base == FUCK::CameraBase::kFree) {
			if (auto camera = RE::PlayerCamera::GetSingleton()) {
				a_session.previousCameraState = camera->currentState ? camera->currentState->id : ThirdPersonStateID();
				a_session.enteredFreeCamera   = a_session.previousCameraState != RE::CameraState::kFree;
				if (a_session.enteredFreeCamera) {
					camera->ToggleFreeCameraMode(false);
				}
			}
		}

		// Leave it alone if it's already set, e.g. by character creation, so ending the session can't clear it
		if (a_session.flags & FUCK::CameraSessionFlags::kDisableSaving) {
			if (auto player = RE::PlayerCharacter::GetSingleton()) {
				auto& flags = player->GetPlayerRuntimeData().byCharGenFlag;
				if (!flags.any(RE::PlayerCharacter::ByCharGenFlag::kDisableSaving)) {
					flags.set(RE::PlayerCharacter::ByCharGenFlag::kDisableSaving);
					a_session.disabledSaving = true;
				}
			}
		}

		a_session.core.SetZoomAcceleration(a_session.flags & FUCK::CameraSessionFlags::kZoomAcceleration);
		a_session.core.SetKeyboardEnabled(!(a_session.flags & FUCK::CameraSessionFlags::kNoKeyboard));
		a_session.core.SetNoModifier(a_session.flags & FUCK::CameraSessionFlags::kNoModifier);
		a_session.core.SetFollowPose(a_session.flags & FUCK::CameraSessionFlags::kFollowPose);
		a_session.core.SetTurningEnabled(!(a_session.flags & FUCK::CameraSessionFlags::kNoTurning));

		FUCKMan::GetSingleton()->RefreshGameState();
	}

	void Manager::LeaveBase(Session& a_session)
	{
		if (&a_session == _current) {
			RevertNode();
		}
		RestoreMovement(a_session);

		// A paused session already gave the FOV back, and it may be another session's by now
		if (!a_session.paused) {
			a_session.core.Reset();
		}

		if (a_session.enteredFreeCamera) {
			auto camera = RE::PlayerCamera::GetSingleton();
			if (camera && camera->IsInFreeCameraMode()) {
				camera->ToggleFreeCameraMode(false);
			}
			a_session.enteredFreeCamera = false;
		}
		a_session.freeBase.valid  = false;
		a_session.freeFinal.valid = false;

		if (a_session.disabledSaving) {
			if (auto player = RE::PlayerCharacter::GetSingleton()) {
				player->GetPlayerRuntimeData().byCharGenFlag.reset(RE::PlayerCharacter::ByCharGenFlag::kDisableSaving);
			}
			a_session.disabledSaving = false;
		}

		a_session.presets.Close();
	}

	void Manager::SetUpStart(const FUCK::CameraSessionOptions& a_options)
	{
		auto& session = *_current;

		auto ui              = RE::UI::GetSingleton();
		session.turnsHeading = session.base == FUCK::CameraBase::kThirdPerson && !(ui && ui->GameIsPaused());
		if (session.base == FUCK::CameraBase::kThirdPerson)
			logger::info("Third-person camera session turns the subject's {}", session.turnsHeading ? "heading, as the game is running" : "3D, as the game is paused");

		// Carried on as it was, so nothing turns or moves
		if (session.continued)
			return;

		// The subject first, as body framing is measured from where it stands
		if (session.flags & FUCK::CameraSessionFlags::kFaceCamera) {
			RE::NiPoint3  baseTranslate;
			RE::NiMatrix3 baseRotate;
			if (GetBasePose(baseTranslate, baseRotate)) {
				SetSubjectYaw(Maths::YawOf(baseRotate) + std::numbers::pi_v<float>);
			}
		}

		// Where the subject faced as the session began, for a reset to turn it back to
		session.startSubjectYaw = GetSubjectYaw();

		if (!IsOffsetBase(session.base))
			return;

		session.tilt = a_options.startTilt;

		// The FOV it opens at, if the client gave one, which a remembered change to the FOV is made from
		if (a_options.startFov > 0.0f)
			session.core.SetStartFov(a_options.startFov);

		// Where the last session in this context left the camera, else the starting framing. Either lands at once rather than easing in
		const auto& last = session.presets.GetLast();
		if ((session.flags & FUCK::CameraSessionFlags::kRememberCamera) && last) {
			// How the subject faced too, only if asked
			auto offset = *last;
			if (!(session.flags & FUCK::CameraSessionFlags::kRememberFacing))
				offset.facingYaw.reset();
			if (offset.fovChange)
				offset.fov = 0.0f;
			// Into the client's framing area as it is now, which its layout or settings may have changed since
			if (offset.framed && a_options.startFramed) {
				offset.framingRect   = { a_options.framingRect.centreX, a_options.framingRect.centreY, a_options.framingRect.halfHeight };
				offset.framingMargin = a_options.framingMargin;
			}
			ApplyOffsets(offset);
			if (offset.fovChange)
				session.core.SetFovChange(*offset.fovChange);
			session.core.Settle();
		} else if (a_options.startFramed) {
			session.core.SetBodyFraming(true, a_options.framingRect, a_options.framingMargin);
			session.core.Settle();
		}
	}

	void Manager::RememberCamera()
	{
		if (!_current || !IsOffsetBase(_current->base) || !(_current->flags & FUCK::CameraSessionFlags::kRememberCamera))
			return;

		Preset preset;
		if (CapturePreset(false, preset) && preset.offset) {
			// The FOV as a change from where the session began, so the next opens at its own starting FOV, changed as this one was. One
			// left alone is kept as unchanged, so the next opens at its starting FOV, or the game's, even if either has changed since
			preset.offset->fov = 0.0f;
			if (_current->core.IsFovChanged())
				preset.offset->fovChange = _current->core.GetFovChange();

			// The camera only, so the subject faces however the session starts them (kFaceCamera, or as they stand), unless their facing's kept too
			if (!(_current->flags & FUCK::CameraSessionFlags::kRememberFacing))
				preset.offset->facingYaw.reset();

			_current->presets.StoreLast(*preset.offset);
		}
	}

	void Manager::UpdateSmoothCam()
	{
		// Held while any session over the third-person camera is open, paused ones included, so SmoothCam can't take it back between them
		bool wanted = std::ranges::any_of(_sessions, [](const auto& a_session) { return a_session->base == FUCK::CameraBase::kThirdPerson; });
		if (wanted == _holdsSmoothCam || !g_smoothCam)
			return;

		auto handle = SKSE::GetPluginHandle();

		if (wanted) {
			if (!g_smoothCam->IsCameraEnabled())
				return;

			auto result = g_smoothCam->RequestCameraControl(handle);
			// Without its interpolator updates, as with them it still applies its FOV offset for its state (sitting at a bench, sprinting)
			if (result == SmoothCamAPI::APIResult::OK || result == SmoothCamAPI::APIResult::AlreadyGiven) {
				_holdsSmoothCam = true;
				_smoothCamRefused = false;
				logger::info("Camera: took control from SmoothCam");
			} else if (!_smoothCamRefused) {
				// Once until it's given, as it's asked every frame
				_smoothCamRefused = true;
				logger::warn("Camera: SmoothCam refused control ({}), asking again each frame", std::to_underlying(result));
			}
		} else {
			// Straight to where SmoothCam would have the camera, as easing there from the session's view drifts the camera back after a
			// menu closes, rather than cutting back as the game does without SmoothCam
			g_smoothCam->SendToGoalPosition(handle, true, false, RE::PlayerCharacter::GetSingleton());
			g_smoothCam->ReleaseCameraControl(handle);
			_holdsSmoothCam = false;
			_smoothCamRefused = false;
			logger::info("Camera: gave control back to SmoothCam");
		}
	}

	// With a weapon or magic out, TDM turns the player to the game camera's heading, so with time running (Skyrim Souls) they turned their
	// back on the session's view. Its yaw control is held only then, standing still, and set to their own yaw each update, so only FUCK
	// turns them. Sheathed or moving it's left alone, so TDM moves them in an unpaused menu as it does outside one. Turning off its
	// directional movement instead let the game turn them
	void Manager::UpdateTDM()
	{
		static const auto tdm      = static_cast<TDM_API::IVTDM2*>(TDM_API::RequestPluginAPI(TDM_API::InterfaceVersion::V2));
		const auto        player   = RE::PlayerCharacter::GetSingleton();
		const auto        controls = RE::PlayerControls::GetSingleton();
		const bool        moving   = controls && controls->data.moveInputVec.Length() >= 0.01f;
		const bool        drawn    = player && player->AsActorState()->IsWeaponDrawn();
		const bool        wanted   = tdm && player && drawn && !moving && TurnsHeading() && GetSubject() == player;
		const auto        handle   = SKSE::GetPluginHandle();
		if (wanted != _holdsTDMYaw) {
			if (wanted) {
				_holdsTDMYaw = tdm->RequestYawControl(handle, 0.0f) == TDM_API::APIResult::OK;
			} else {
				tdm->ReleaseYawControl(handle);
				_holdsTDMYaw = false;
			}
		}
		if (_holdsTDMYaw)
			tdm->SetPlayerYaw(handle, player->GetAngleZ());
	}

	void Manager::UpdateCinemacam()
	{
		// Borrowed while any session is open, as Cinemacam otherwise moves the camera and FOV on top of ours, its menu cameras included,
		// and takes back a FOV it read mid-session once we're done
		static const auto cinemacam = Cinemacam::API::Get();
		const bool        wanted    = !_sessions.empty();
		if (wanted == _holdsCinemacam || !cinemacam)
			return;

		if (wanted)
			cinemacam.RequestCamera("FUCK");
		else
			cinemacam.ReleaseCamera("FUCK");
		_holdsCinemacam = wanted;
		logger::info("Camera: {} Cinemacam's camera", wanted ? "borrowed" : "gave back");
	}

	void Manager::RunControls(float a_interval)
	{
		auto client = _current->client;

		FUCK::CameraControlState state;

		_isUpdating     = true;
		_updateInterval = a_interval;
		client->OnCameraUpdate(state, a_interval);
		_isUpdating     = false;

		// The client may have ended its session from inside the callback
		if (!IsActive(client))
			return;

		// Kept for the input hook, which decides between frames whether the controls are in use
		_inputAllowed  = state.inputAllowed;
		_mouseLocked   = state.mouseLocked;
		_cameraMoves   = state.cameraMoves;

		UpdatePresetHotkeys(state.inputAllowed);
		std::erase_if(_heldAtBegin, [](std::uint32_t a_key) { return !FUCK::IsInputDown(a_key); });
		_current->core.Update(state, _config, a_interval);
	}

	bool Manager::ButtonDown(std::uint32_t a_key) const
	{
		return FUCK::IsInputDown(a_key) && std::ranges::find(_heldAtBegin, a_key) == _heldAtBegin.end();
	}

	bool Manager::IsBlockingInput() const
	{
		if (!_current)
			return false;

		if (_current->flags & FUCK::CameraSessionFlags::kBlockControls)
			return true;

		if (!_inputAllowed)
			return false;

		namespace Keys = Input::Keymap;

		// Blocked while the camera's controls are held, so a menu underneath doesn't act on the same keys. ImGui also only gets the mouse while input is blocked.
		// A held mouse button or RB blocks on its own, and Ctrl and Shift are then just modifiers. Right-drag and RB turn the subject, so they still block with cameraMoves off,
		// unless the session doesn't turn it
		const bool turns = !(_current->flags & FUCK::CameraSessionFlags::kNoTurning);
		bool       mouse = !_mouseLocked && ((turns && ButtonDown(Keys::kMouse_Right)) || (_cameraMoves && ButtonDown(Keys::kMouse_Middle)));
		if (mouse || ButtonDown(Keys::kGP_RB))
			return true;

		if (!_cameraMoves)
			return false;

		// Ctrl only when used with the camera's keys or the wheel, so other mods' Ctrl shortcuts still reach the game. With kNoModifier the keys
		// and wheel block on their own
		const bool ctrl = FUCK::IsModifierPressed(FUCK::Modifier::kCtrl);
		if (!ctrl && !(_current->flags & FUCK::CameraSessionFlags::kNoModifier))
			return false;

		if (Input::Manager::GetSingleton()->IsWheelInBatch())
			return true;

		// Ctrl+1-9 too when they load presets
		if (ctrl && (_current->flags & FUCK::CameraSessionFlags::kPresetHotkeys)) {
			for (int number = 0; number < 9; ++number) {
				if (FUCK::IsInputDown(static_cast<std::uint32_t>(KEY::kNum1) + number))
					return true;
			}
		}

		if (_current->flags & FUCK::CameraSessionFlags::kNoKeyboard)
			return false;

		constexpr std::array cameraKeys{ Keys::kKB_W, Keys::kKB_A, Keys::kKB_S, Keys::kKB_D, Keys::kKB_Q, Keys::kKB_E, Keys::kKB_R, Keys::kKB_F };
		return std::ranges::any_of(cameraKeys, [](std::uint32_t a_key) { return FUCK::IsInputDown(a_key); });
	}

	bool Manager::IsDragging() const
	{
		namespace Keys = Input::Keymap;

		// Checked against the buttons too, as the core only updates once a frame
		return _current && _inputAllowed && _current->core.IsDragging() &&
		       (ButtonDown(Keys::kMouse_Middle) || ButtonDown(Keys::kMouse_Right));
	}

	void Manager::Move(const FUCK::CameraMoveEx& a_move, FUCK::InputDevice a_device, float a_mult)
	{
		if (!_isUpdating || !_current)
			return;

		_current->core.Move(a_move, _config, a_device == FUCK::InputDevice::kGamepad, a_mult, _updateInterval);
	}

	void Manager::Reset(FUCK::ICameraClient* a_client)
	{
		if (IsActive(a_client)) {
			RevertNode();
			_current->pendingPose.reset();
			_current->viewEase.reset();
			_current->turnBack.reset();
			const float startFov = _current->core.GetStartFov();
			_current->core.Reset();

			// Back to the FOV the session opened at, not the game's
			if (startFov > 0.0f) {
				_current->core.SetStartFov(startFov);
				_current->core.Settle();
			}

			if (_current->startSubjectYaw) {
				SetSubjectYaw(*_current->startSubjectYaw);
			}
		}
	}

	// Where the subject faces: its heading, or its 3D where that's what turns (see TurnsHeading)
	std::optional<float> Manager::GetSubjectYaw() const
	{
		auto subject = GetSubject();
		if (!subject)
			return std::nullopt;
		if (TurnsHeading())
			return subject->data.angle.z;
		if (auto root = subject->Get3D(false))
			return Maths::YawOf(root->local.rotate);
		return std::nullopt;
	}

	bool Manager::IsModified(const FUCK::ICameraClient* a_client) const
	{
		if (!IsActive(a_client))
			return false;
		if (_current->core.IsModified(true))
			return true;

		// A turned subject counts too, as Reset turns it back
		const auto yaw = GetSubjectYaw();
		if (!yaw || !_current->startSubjectYaw)
			return false;
		const float turned = std::remainder(*yaw - *_current->startSubjectYaw, 2.0f * std::numbers::pi_v<float>);
		return std::abs(turned) > 0.01f;
	}

	void Manager::SetBodyFraming(FUCK::ICameraClient* a_client, bool a_framed, const FUCK::CameraScreenRect* a_rect, float a_margin)
	{
		if (IsActive(a_client) && a_rect) {
			_current->core.SetBodyFraming(a_framed, *a_rect, a_margin);
			LandIfInstant();
		}
	}

	bool Manager::SetSubject(FUCK::ICameraClient* a_client, RE::Actor* a_subject, RE::Actor* a_alsoFramed)
	{
		if (!IsActive(a_client))
			return false;

		// The one shown before goes back to how they faced
		auto& session = *_current;
		auto  before  = RE::NiPointer<RE::Actor>(GetSubject());
		ResetSubject();
		RestoreSubjectPose(session);

		session.subject    = a_subject ? a_subject->GetHandle() : RE::ActorHandle{};
		session.hasSubject = a_subject != nullptr;
		session.alsoFramed = a_alsoFramed ? a_alsoFramed->GetHandle() : RE::ActorHandle{};
		session.subjectYaw.reset();
		session.turnBack.reset();

		// The held third-person camera stays where it is, then follows the new subject as it followed the last
		auto after = GetSubject();
		if (before.get() != after) {
			session.viewEase.reset();
			Effects::Reset();
		}
		if (before && after) {
			session.fixedSubjectPos = session.fixedSubjectPos + (after->GetPosition() - before->GetPosition());
		}

		session.startSubjectYaw = GetSubjectYaw();
		HoldHead();
		UpdateTDM();
		session.core.Reframe(session.flags & FUCK::CameraSessionFlags::kInstantMoves);
		Notify(FUCK::CameraEvent::kSubjectChanged, session.context);
		return true;
	}

	void Manager::SetPartFraming(FUCK::ICameraClient* a_client, const char* a_node, float a_size, bool a_sideView)
	{
		if (!IsActive(a_client))
			return;

		auto&             session = *_current;
		const std::string part    = a_node ? a_node : "";
		const bool        changed = part != session.framedPart || session.partSideView != a_sideView;
		session.partSideView = a_sideView;
		// A new part is framed from the view and facing the session began with: the subject turned back and every camera move eased
		// away, as framing measures from those and a turned body or moved camera carries the part out of where it's placed
		// Unless the view's kept, as then nothing should move
		const bool reframes = changed && !session.core.KeepsView();
		if (changed)
			session.core.RequestSideView(reframes && a_sideView && !part.empty());
		if (reframes) {
			session.core.ClearMovesForFraming();
			ResetSubject();
		}
		if (changed)
			session.partHeldOffset.reset();
		session.framedPart = part;
		session.partSize   = a_size;
		session.core.Reframe(session.flags & FUCK::CameraSessionFlags::kInstantMoves);
		if (reframes && !(session.flags & FUCK::CameraSessionFlags::kInstantMoves))
			session.core.EasePartChange();
	}

	void Manager::SetUpperBody(FUCK::ICameraClient* a_client, bool a_upperBody)
	{
		if (!IsActive(a_client))
			return;

		auto& session = *_current;
		if (a_upperBody == static_cast<bool>(session.flags & FUCK::CameraSessionFlags::kFrameUpperBody))
			return;

		if (a_upperBody)
			session.flags |= FUCK::CameraSessionFlags::kFrameUpperBody;
		else
			session.flags = static_cast<FUCK::CameraSessionFlags>(static_cast<int>(session.flags) & ~static_cast<int>(FUCK::CameraSessionFlags::kFrameUpperBody));
		session.core.Reframe(session.flags & FUCK::CameraSessionFlags::kInstantMoves);
	}

	void Manager::SetFramingHeld(FUCK::ICameraClient* a_client, bool a_held)
	{
		if (IsActive(a_client))
			_current->core.HoldFraming(a_held);
	}

	void Manager::SetFramingKeepsView(FUCK::ICameraClient* a_client, bool a_keep)
	{
		if (IsActive(a_client))
			_current->core.KeepView(a_keep);
	}

	// How far down a fresh base (kFreshBase) looks at the body, about what the game's camera does when the player looks level
	constexpr float FRESH_PITCH = 6.0f * Maths::DEG2RAD;

	// Turns the subject to face the camera where it is now. a_afresh also sets the held third-person view afresh in front of them, level
	// as kFreshBase does, and frames them again
	bool Manager::FaceSubject(FUCK::ICameraClient* a_client, bool a_afresh)
	{
		if (!IsActive(a_client))
			return false;

		auto       camera  = RE::PlayerCamera::GetSingleton();
		auto       root    = camera ? camera->cameraRoot.get() : nullptr;
		auto       subject = GetSubject();
		const auto yaw     = GetSubjectYaw();
		if (!root || !subject || !yaw)
			return false;

		const auto to = root->world.translate - subject->GetPosition();
		if (to.x == 0.0f && to.y == 0.0f)
			return false;

		// Which way RotateSubject turns the yaw depends on its matrix, so it's measured rather than assumed
		RE::NiMatrix3 probe;
		probe.SetEulerAnglesXYZ(0.0f, 0.0f, -1.0f);
		const float sign   = Maths::YawOf(probe) > 0.0f ? 1.0f : -1.0f;
		const float facing = std::atan2(to.x, to.y);
		auto& session = *_current;
		const bool freshView = a_afresh && session.hasFixedBase;
		if (freshView) {
			FUCK::CameraPose shown;
			session.viewEase.reset();
			if (!(session.flags & FUCK::CameraSessionFlags::kInstantMoves) && GetShownView(shown))
				session.viewEase = Session::ViewEase{ shown };
		}

		RotateSubject(std::remainder(facing - *yaw, 2.0f * std::numbers::pi_v<float>) * sign);
		if (freshView) {
			Maths::FrontView(session.fixedTranslate, session.fixedRotate, BodyMiddle(*subject), facing, FRESH_PITCH);
			session.fixedSubjectPos = subject->GetPosition();
			session.core.Reframe(true);
		}
		return true;
	}

	// Where the camera's heading, as a save mid-ease keeps (CapturePreset), and the facing from facing the base camera, as kFaceCamera turns
	// them, so it holds wherever the base is and whatever the offsets. Written only as far as the client's struct reaches
	bool Manager::GetView(const FUCK::ICameraClient* a_client, FUCK::CameraView* a_view)
	{
		if (!a_view || a_view->size == 0 || !IsActive(a_client) || !IsOffsetBase(_current->base))
			return false;

		auto&            core    = _current->core;
		const auto       targets = core.GetTargetOffsets();
		FUCK::CameraView view;
		view.offsets.translate = targets.translate;
		view.offsets.orbit     = targets.orbit;
		view.offsets.pitch     = targets.pitch;
		view.offsets.roll      = targets.roll;
		view.fovChange         = core.GetFovChange();
		view.framed            = core.GetBodyFraming(view.framingRect, view.framingMargin);

		RE::NiPoint3  baseTranslate;
		RE::NiMatrix3 baseRotate;
		if (const auto yaw = GetSubjectYaw(); yaw && GetBasePose(baseTranslate, baseRotate)) {
			view.hasFacing = true;
			view.facing    = std::remainder(*yaw - Maths::YawOf(baseRotate) - std::numbers::pi_v<float>, 2.0f * std::numbers::pi_v<float>);
		}

		const auto size = std::min<std::size_t>(a_view->size, sizeof(view));
		view.size       = a_view->size;
		std::memcpy(a_view, &view, size);
		return true;
	}

	// Framing first, as changing it eases out the offsets (ApplyOffsets)
	bool Manager::SetView(FUCK::ICameraClient* a_client, const FUCK::CameraView* a_view, bool a_eased)
	{
		if (!a_view || a_view->size == 0 || !IsActive(a_client) || !IsOffsetBase(_current->base))
			return false;

		FUCK::CameraView view;
		std::memcpy(&view, a_view, std::min<std::size_t>(a_view->size, sizeof(view)));

		auto& core = _current->core;
		core.SetBodyFraming(view.framed, view.framingRect, view.framingMargin);

		Offsets targets;
		targets.translate = view.offsets.translate;
		targets.orbit     = view.offsets.orbit;
		targets.pitch     = view.offsets.pitch;
		targets.roll      = view.offsets.roll;
		core.SetTargetOffsets(targets);
		core.SetFovChange(view.fovChange);

		if (view.hasFacing)
			SetSubjectYaw(a_client, view.facing, a_eased);
		if (a_eased)
			LandIfInstant();
		else
			core.Land();
		return true;
	}

	// Eased as a handed-back session turns them back, at once where moves are instant, and let go if anything else turns them meanwhile
	bool Manager::SetSubjectYaw(FUCK::ICameraClient* a_client, float a_yaw, bool a_eased)
	{
		if (!IsActive(a_client) || !IsOffsetBase(_current->base) || !GetSubject())
			return false;

		RE::NiPoint3  baseTranslate;
		RE::NiMatrix3 baseRotate;
		if (!GetBasePose(baseTranslate, baseRotate))
			return false;

		const float yaw = Maths::YawOf(baseRotate) + std::numbers::pi_v<float> + a_yaw;
		if (a_eased) {
			_current->turnBack = Session::TurnBack{ yaw };
		} else {
			_current->turnBack.reset();
			SetSubjectYaw(yaw);
		}
		return true;
	}

	// From the last frame drawn, as whatever changes the view may already have moved the camera
	bool Manager::EaseView(FUCK::ICameraClient* a_client, float a_seconds)
	{
		if (!a_client || a_seconds <= 0.0f || !_shownView || std::chrono::steady_clock::now() - _shownViewAt >= SHOWN_VIEW_AGE)
			return false;

		// No session, so ease to the game's camera
		if (_sessions.empty())
			return StartEaseOut(a_seconds);

		if (!IsActive(a_client) || !IsOffsetBase(_current->base) || (_current->flags & FUCK::CameraSessionFlags::kInstantMoves))
			return false;

		_current->viewEase = Session::ViewEase{ *_shownView, a_seconds };

		// Applied now, so the next frame doesn't show the end of the ease
		if (_current->hasFixedBase && IsBaseReady(*_current))
			ApplyNode();
		return true;
	}

	// Forgotten in each session open in the context, which still keeps its own camera as it ends, else straight from its file
	void Manager::ForgetCamera(std::string_view a_context)
	{
		bool open = false;
		for (auto& session : _sessions) {
			if (session->context == a_context && session->presets.IsOpen()) {
				session->presets.ForgetLast();
				open = true;
			}
		}
		if (open)
			return;

		Presets presets;
		presets.Open(a_context, false);
		presets.ForgetLast();
	}

	bool Manager::IsSubject(const RE::Actor* a_actor) const
	{
		if (!_current || !a_actor)
			return false;
		return GetSubject() == a_actor || _current->alsoFramed.get().get() == a_actor;
	}

	bool Manager::IsBodyFramed(const FUCK::ICameraClient* a_client) const
	{
		return IsActive(a_client) && _current->core.IsBodyFramed();
	}

	bool Manager::GetOffsets(const FUCK::ICameraClient* a_client, FUCK::CameraOffsets* a_offsets) const
	{
		if (!a_offsets || !IsActive(a_client) || !IsOffsetBase(_current->base))
			return false;

		auto targets         = _current->core.GetTargetOffsets();
		a_offsets->translate = targets.translate;
		a_offsets->orbit     = targets.orbit;
		a_offsets->pitch     = targets.pitch;
		a_offsets->roll      = targets.roll;
		a_offsets->fov       = targets.fov;
		return true;
	}

	bool Manager::SetOffsets(FUCK::ICameraClient* a_client, const FUCK::CameraOffsets* a_offsets)
	{
		if (!a_offsets || !IsActive(a_client) || !IsOffsetBase(_current->base))
			return false;

		Offsets targets;
		targets.translate = a_offsets->translate;
		targets.orbit     = a_offsets->orbit;
		targets.pitch     = a_offsets->pitch;
		targets.roll      = a_offsets->roll;
		targets.fov       = a_offsets->fov;
		_current->core.SetTargetOffsets(targets);
		LandIfInstant();
		return true;
	}

	bool Manager::SetStartView(FUCK::ICameraClient* a_client, const FUCK::CameraStartView* a_view)
	{
		if (!a_view || a_view->size == 0 || !IsActive(a_client) || !IsOffsetBase(_current->base))
			return false;

		FUCK::CameraStartView view;
		std::memcpy(&view, a_view, std::min<std::size_t>(a_view->size, sizeof(view)));

		// The framing's measured at the start FOV and from the tilted base, so either changing frames the subject afresh. Landed at once,
		// with the FOV, as easing the two at their own speeds leaves the camera off the subject while it's dragged
		auto&       session = *_current;
		const float fovWas  = session.core.GetStartFov();
		session.core.SetStartFov(view.fov);
		if (session.core.GetStartFov() != fovWas || view.tilt != session.tilt) {
			session.tilt = view.tilt;
			session.core.Land();
			session.core.Reframe(true);
		}
		return true;
	}

	void Manager::LandIfInstant()
	{
		if (_current->flags & FUCK::CameraSessionFlags::kInstantMoves)
			_current->core.Land();
	}

	// The game's own switch (what papyrus SetHeadTracking sets), with any target dropped. Each update, as a head reloading (hair with
	// physics) can pick a target up again
	void Manager::HoldHead()
	{
		auto& session = *_current;
		auto  subject = GetSubject();
		if (!(session.flags & FUCK::CameraSessionFlags::kHoldHeadStill) || !subject)
			return;

		if (session.heldHead.get().get() != subject) {
			ReleaseHead(session);
			session.heldHead        = subject->GetHandle();
			session.heldHeadTracked = subject->AsActorState()->actorState2.headTracking;
		}

		subject->AsActorState()->actorState2.headTracking = false;
		auto process = subject->GetActorRuntimeData().currentProcess;
		auto high    = process ? process->high : nullptr;
		if (!high)
			return;

		using HeadTrack = RE::HighProcessData::HEAD_TRACK_TYPE;
		for (std::uint32_t i = 0; i < HeadTrack::kTotal; ++i) {
			if (high->headTrackTarget[i])
				high->ClearHeadtrackTarget(static_cast<HeadTrack>(i), false);
		}
	}

	void Manager::ReleaseHead(Session& a_session)
	{
		if (auto actor = a_session.heldHead.get())
			actor->AsActorState()->actorState2.headTracking = a_session.heldHeadTracked;
		a_session.heldHead = {};
	}

	bool Manager::SetSubjectPose(FUCK::ICameraClient* a_client, const FUCK::CameraSubjectPose* a_pose)
	{
		if (!IsActive(a_client) || !IsOffsetBase(_current->base))
			return false;

		FUCK::CameraSubjectPose pose;
		if (a_pose && a_pose->size)
			std::memcpy(&pose, a_pose, std::min<std::size_t>(a_pose->size, sizeof(pose)));
		if (!pose.bones || pose.boneSize == 0)
			pose.count = 0;

		// A new subject's bones are put back, and theirs start afresh
		auto& session = *_current;
		auto  subject = GetSubject();
		if (session.posed.get().get() != subject)
			RestoreSubjectPose(session);
		session.posed = subject ? subject->GetHandle() : RE::ActorHandle{};

		// Each bone eases from where it is: a bone the last pose held from what was last written, any other from the animation
		const auto continued = [&](Session::PosedBone& a_bone, const Session::PosedBone* a_old) {
			if (a_old && a_old->wrote) {
				a_bone.from          = a_old->written;
				a_bone.base          = a_old->base;
				a_bone.written       = a_old->written;
				a_bone.wrote         = true;
				a_bone.fromAnimation = false;
			}
		};

		std::vector<Session::PosedBone> bones;
		for (std::uint32_t i = 0; i < pose.count; ++i) {
			FUCK::CameraBonePose bone;
			std::memcpy(&bone, reinterpret_cast<const std::byte*>(pose.bones) + static_cast<std::size_t>(i) * pose.boneSize,
				std::min<std::size_t>(pose.boneSize, sizeof(bone)));
			if (!bone.node || !*bone.node)
				continue;

			Session::PosedBone posed{ .node = bone.node, .target = bone.rotate };
			auto old = std::ranges::find(session.posedBones, posed.node, &Session::PosedBone::node);
			continued(posed, old != session.posedBones.end() ? &*old : nullptr);
			bones.push_back(std::move(posed));
		}

		// Bones the last pose held and this one doesn't ease back to the animation
		for (const auto& old : session.posedBones) {
			if (old.wrote && std::ranges::find(bones, old.node, &Session::PosedBone::node) == bones.end()) {
				Session::PosedBone leaving{ .node = old.node, .leaving = true };
				continued(leaving, &old);
				bones.push_back(std::move(leaving));
			}
		}

		session.posedBones    = std::move(bones);
		session.poseWeight    = std::clamp(pose.weight, 0.0f, 1.0f);
		session.poseBlendTime = std::max(pose.blendTime, 0.0f);
		ApplySubjectPose(0.0f);
		return true;
	}

	void Manager::ApplySubjectPose(float a_interval)
	{
		auto& session = *_current;
		if (session.posedBones.empty())
			return;

		auto subject = GetSubject();
		if (!subject || session.posed.get().get() != subject) {
			RestoreSubjectPose(session);
			return;
		}
		auto root = subject->Get3D(false);
		if (!root)
			return;

		const float step = session.poseBlendTime <= 0.0f ? 1.0f : a_interval / session.poseBlendTime;

		auto same = [](const RE::NiMatrix3& a_a, const RE::NiMatrix3& a_b) {
			for (int row = 0; row < 3; ++row)
				for (int col = 0; col < 3; ++col)
					if (std::abs(a_a.entry[row][col] - a_b.entry[row][col]) > 1e-6f)
						return false;
			return true;
		};

		std::vector<RE::NiAVObject*> nodes;
		for (auto& bone : session.posedBones) {
			auto node = root->GetObjectByName(bone.node);
			if (!node)
				continue;
			// What the animation set, unless the bone's still as written last, as when nothing animates it (a paused menu) or it was
			// already posed this frame
			if (!bone.wrote || !same(node->local.rotate, bone.written))
				bone.base = node->local.rotate;

			bone.progress      = std::min(bone.progress + step, 1.0f);
			const float eased  = bone.progress * bone.progress * (3.0f - 2.0f * bone.progress);
			const auto  to     = bone.leaving ? bone.base : Maths::BlendRotation(bone.base, bone.target, session.poseWeight);
			bone.written       = Maths::BlendRotation(bone.fromAnimation ? bone.base : bone.from, to, eased);
			bone.wrote         = true;
			node->local.rotate = bone.written;
			nodes.push_back(node);
		}

		// Each posed branch once, from its top, so the children move with it
		RE::NiUpdateData ctx;
		for (auto node : nodes) {
			if (std::ranges::find(nodes, node->parent) == nodes.end())
				node->Update(ctx);
		}

		// Bones back with the animation are its own again
		std::erase_if(session.posedBones, [](const Session::PosedBone& a_bone) { return a_bone.leaving && a_bone.progress >= 1.0f; });
		if (session.posedBones.empty())
			session.posed = {};
	}

	bool Manager::IsPoseEasing()
	{
		return _current && std::ranges::any_of(_current->posedBones, [](const Session::PosedBone& a_bone) { return a_bone.progress < 1.0f; });
	}

	void Manager::OnSubjectAnimated(RE::Actor* a_actor)
	{
		if (_current && IsOffsetBase(_current->base) && !_current->posedBones.empty() && _current->posed.get().get() == a_actor)
			ApplySubjectPose(0.0f);
	}

	void Manager::RestoreSubjectPose(Session& a_session)
	{
		if (auto actor = a_session.posed.get()) {
			if (auto root = actor->Get3D(false)) {
				RE::NiUpdateData ctx;
				for (const auto& bone : a_session.posedBones) {
					if (auto node = bone.wrote ? root->GetObjectByName(bone.node) : nullptr) {
						node->local.rotate = bone.base;
						node->Update(ctx);
					}
				}
			}
		}
		a_session.posedBones.clear();
		a_session.posed = {};
	}

	void Manager::OnFrame()
	{
		Core::NoteDrawnFov();

		if (FUCK::CameraPose view; GetShownView(view)) {
			_shownView   = view;
			_shownViewAt = std::chrono::steady_clock::now();
			_shownViewBy = _current && IsOffsetBase(_current->base) ? _current->client : nullptr;
		}

		// Set again by DrawPresets() if the list is still open over an entry this frame
		_presetHovered = false;

		// A session waiting on its camera to come back, e.g. for the free camera to be left
		TryResume();

		// Taken every frame, so movement from before a session doesn't arrive all at once
		const ImVec2 drag = Input::Manager::GetSingleton()->TakeRawMouseDelta();

		if (!_current)
			return;

		if (float wheel = FUCK::GetMouseWheel(); wheel != 0.0f) {
			_current->core.AccumulateScroll(wheel);
		}
		_current->core.AccumulateDrag(drag);
	}

	// ==================================================
	// Offset base
	// ==================================================

	void Manager::Revert(FUCK::ICameraClient* a_client)
	{
		if (IsActive(a_client) && IsOffsetBase(_current->base)) {
			RevertNode();
		}
	}

	// The game times its frames in whole milliseconds, which at a high frame rate steps the camera unevenly from one to the next. Averaged,
	// the steps are even and still add up to the same time. Kept between sessions, as a menu's first frame is often a long one
	float Manager::EvenStep(float a_interval)
	{
		constexpr float AVERAGE_RATE = 0.1f;
		constexpr float MAX_STEP     = 0.1f;

		if (a_interval <= 0.0f)
			return a_interval;
		_step = std::lerp(_step, std::min(a_interval, MAX_STEP), AVERAGE_RATE);
		return _step;
	}

	void Manager::Update(FUCK::ICameraClient* a_client, float a_interval)
	{
		if (!IsActive(a_client) || !IsOffsetBase(_current->base))
			return;

		a_interval = EvenStep(a_interval);

		// SmoothCam refuses while another plugin has the camera (a conversation camera still letting go as the session begins), so it's asked
		// each frame until it's given, as SmoothCam places the camera itself till then
		UpdateSmoothCam();

		TurnSubjectBack(a_interval);
		HoldSubjectYaw();
		HoldHead();
		ApplySubjectPose(a_interval);
		TurnPlayerToView(a_interval);
		RunControls(a_interval);
		if (IsActive(a_client)) {
			ApplyNode(a_interval);
			UpdateObstructions(a_interval);
			UpdateEffects(a_interval);
		}
		UpdateTDM();
	}

	void Manager::UpdateEffects(float a_interval)
	{
		if (_current && (_current->flags & FUCK::CameraSessionFlags::kRunEffects)) {
			auto* ui = RE::UI::GetSingleton();
			auto* main = RE::Main::GetSingleton();
			const bool menuPaused = ui && ui->GameIsPaused();
			const bool frozen = main && main->GetRuntimeData().freezeTime;
			if ((menuPaused || frozen) && ui && !ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
				Effects::Advance(GetSubject(), a_interval, menuPaused);
				return;
			}
		}
		Effects::Reset();
	}

	void Manager::UpdateObstructions(float a_interval)
	{
		if (_current->flags & FUCK::CameraSessionFlags::kHideObstructions) {
			Obstructions::Update(_current->client, a_interval, GetSubject(), _current->alsoFramed.get().get(),
				_current->flags & FUCK::CameraSessionFlags::kFrameUpperBody);
		}
	}

	void Manager::ApplyNode(float a_interval)
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		auto node   = camera ? camera->cameraRoot.get() : nullptr;
		if (!node)
			return;

		// Composed from where the game left the camera, so a client that skipped RevertCamera() can't stack this frame on the last
		RevertNode();

		auto& session = *_current;

		// The third-person camera follows the subject's heading, which turning changes, so it's held as the session began, moving only as the subject moves
		const auto  baseTranslate = session.hasFixedBase ? HeldTranslate() : node->local.translate;
		const auto  baseRotate    = Tilted(session.hasFixedBase ? session.fixedRotate : node->local.rotate);

		if (session.pendingPose) {
			const auto& pose = *session.pendingPose;
			session.core.SolvePose(baseTranslate, baseRotate, pose.position, Maths::RotationFromAngles(pose.pitch, pose.yaw, pose.roll), pose.fov,
			                       session.pendingPoseEases);
			session.pendingPose.reset();
			session.pendingPoseEases = false;
		}

		// Without offsets there's nothing to apply, unless the base is held, as the game's camera may have moved from it, or the client moves it
		RE::NiPoint3  translate;
		RE::NiMatrix3 rotate;
		const bool composed = session.core.Compose(baseTranslate, baseRotate, translate, rotate);
		float      fovEase  = 0.0f;
		if (auto& ease = session.viewEase; ease) {
			const float progress = std::clamp(ease->elapsed / ease->seconds, 0.0f, 1.0f);
			if (progress >= 1.0f) {
				ease.reset();
			} else {
				session.core.ApplyFov();
				fovEase = BlendView(ease->from, progress, translate, rotate, session.core.GetFov());

				// Only the client tick advances the ease. The game can also reapply the camera between ticks.
				ease->elapsed += std::clamp(a_interval, 0.0f, 0.1f);
			}
		}
		const auto composedAt = translate;

		// The FOV with the view it's for, as it may have been held back earlier this frame till the framing could be measured, or a pose
		// has just landed with its own
		session.core.ApplyFov(fovEase);
		session.client->OnCameraFinalPosition(translate);
		if (!composed && !session.viewEase && !session.hasFixedBase && session.tilt == 0.0f && translate == composedAt)
			return;

		session.nodeOriginalTranslate = node->local.translate;
		session.nodeOriginalRotate    = node->local.rotate;

		node->local.translate         = translate;
		node->local.rotate            = rotate;
		session.nodeAppliedTranslate  = translate;
		session.nodeAppliedRotate     = rotate;
		session.nodeModifiedRoot      = node;

		// The whole branch, so the camera under the root moves too even when nothing else updates the scene, e.g. in a paused menu
		RE::NiUpdateData ctx;
		node->Update(ctx);
	}

	void Manager::RevertNode()
	{
		if (_current)
			RevertNode(*_current);
	}

	void Manager::RevertNode(Session& a_session)
	{
		const auto* appliedRoot = std::exchange(a_session.nodeModifiedRoot, nullptr);
		auto* camera = RE::PlayerCamera::GetSingleton();
		auto* node   = camera ? camera->cameraRoot.get() : nullptr;
		if (!appliedRoot || node != appliedRoot)
			return;

		// The engine can replace position and rotation separately during a camera transition.
		const bool restorePosition = node->local.translate == a_session.nodeAppliedTranslate;
		const bool restoreRotation = node->local.rotate == a_session.nodeAppliedRotate;
		if (restorePosition)
			node->local.translate = a_session.nodeOriginalTranslate;
		if (restoreRotation)
			node->local.rotate = a_session.nodeOriginalRotate;
		if (restorePosition || restoreRotation) {
			RE::NiUpdateData ctx;
			node->Update(ctx);
		}
	}

	void Manager::OnThirdPersonUpdate(RE::ThirdPersonState* a_state)
	{
		if (!IsThirdPerson())
			return;

		auto camera = RE::PlayerCamera::GetSingleton();
		if (!camera || camera->currentState.get() != a_state)
			return;

		// The game has just placed the camera, replacing anything FUCK applied, so this is the new base. ApplyNode() sets the FOV again too, as
		// a mod can change it during the game's update (ACC eases its own)
		_current->nodeModifiedRoot = nullptr;
		ApplyNode();
		MatchMovementToView(a_state);

		// The animation has just set the bones again for this frame
		ApplySubjectPose(0.0f);
	}

	bool Manager::StartEaseOut(float a_seconds)
	{
		// The camera update hook isn't installed in VR
		if (REL::Module::IsVR())
			return false;

		StopEaseOut();
		_easeOut           = std::make_unique<Session>(*this);
		_easeOut->viewEase = Session::ViewEase{ *_shownView, a_seconds };
		ApplyEaseOut(0.0f);
		return _easeOut != nullptr;
	}

	// Follows the game's camera, so the player can still move and look around
	void Manager::ApplyEaseOut(float a_interval)
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		auto node   = camera ? camera->cameraRoot.get() : nullptr;
		auto state  = camera ? camera->currentState.get() : nullptr;
		auto& ease  = *_easeOut->viewEase;
		ease.elapsed += a_interval;

		// Don't ease into first person, killcams, or the free camera
		if (!node || !state || ease.elapsed >= ease.seconds || state->id == RE::CameraState::kFirstPerson ||
			state->id == RE::CameraState::kVATS || state->id == RE::CameraState::kFree) {
			StopEaseOut();
			return;
		}

		auto& session                 = *_easeOut;
		session.nodeOriginalTranslate = node->local.translate;
		session.nodeOriginalRotate    = node->local.rotate;

		session.core.ApplyFov();
		session.core.ApplyFov(BlendView(ease.from, ease.elapsed / ease.seconds, node->local.translate, node->local.rotate, session.core.GetFov()));

		// The game's camera can jump for one frame as its state changes, so skip that frame
		if (std::exchange(_easeOutState, state->id) != state->id && ease.elapsed > 0.0f) {
			node->local.translate = session.nodeAppliedTranslate;
			node->local.rotate    = session.nodeAppliedRotate;
		}

		session.nodeAppliedTranslate = node->local.translate;
		session.nodeAppliedRotate    = node->local.rotate;
		session.nodeModifiedRoot     = node;
		UpdateCameraNode(node);
	}

	void Manager::StopEaseOut()
	{
		if (!_easeOut)
			return;

		RevertNode(*_easeOut);
		_easeOut->core.Reset();
		_easeOut.reset();
	}

	// Undo the ease before the game updates its camera
	void Manager::OnCameraUpdating()
	{
		if (_easeOut)
			RevertNode(*_easeOut);
	}

	// Runs the ease, or puts a held camera back if something moved it
	void Manager::OnCameraUpdated()
	{
		if (_easeOut) {
			auto timer = RE::BSTimer::GetSingleton();
			ApplyEaseOut(EvenStep(timer ? timer->realTimeDelta : 0.0f));
			return;
		}

		if (!_current || !_current->hasFixedBase || !IsBaseReady(*_current))
			return;

		auto& session = *_current;
		auto* camera  = RE::PlayerCamera::GetSingleton();
		auto* node    = camera ? camera->cameraRoot.get() : nullptr;
		if (!node || session.nodeModifiedRoot != node ||
			(node->local.translate == session.nodeAppliedTranslate && node->local.rotate == session.nodeAppliedRotate))
			return;

		node->local.translate = session.nodeAppliedTranslate;
		node->local.rotate    = session.nodeAppliedRotate;
		UpdateCameraNode(node);
	}

	// With the game running (Skyrim Souls), the player walks the way the game's own camera looks, which the held view has left behind. Its
	// look round the player is turned to the view's, so forward is into the screen. Only while it looks round freely (weapon sheathed), as
	// otherwise it stays behind the player (see TurnPlayerToView)
	void Manager::MatchMovementToView(RE::ThirdPersonState* a_state)
	{
		if (!TurnsHeading() || !_current->hasFixedBase || a_state->id != ThirdPersonStateID() || !a_state->freeRotationEnabled)
			return;

		auto camera = RE::PlayerCamera::GetSingleton();
		auto node   = camera ? camera->cameraRoot.get() : nullptr;
		auto player = RE::PlayerCharacter::GetSingleton();
		if (!node || !player)
			return;

		if (!_current->gameFreeRotation)
			_current->gameFreeRotation = a_state->freeRotation.x;
		a_state->freeRotation.x = std::remainder(Maths::YawOf(node->world.rotate) - player->GetAngleZ(), 2.0f * std::numbers::pi_v<float>);
	}

	// With a weapon drawn the player faces the way the game's camera looks and walks relative to that, so while they're moving they're turned
	// to the view's heading instead, easing round, and face into the screen as they would behind the camera. TDM can solve this. Standing still they're left be
	void Manager::TurnPlayerToView(float a_interval)
	{
		constexpr float TURN_SPEED = 12.0f;

		auto camera   = RE::PlayerCamera::GetSingleton();
		auto state    = camera && camera->currentState ? camera->currentState.get() : nullptr;
		auto node     = camera ? camera->cameraRoot.get() : nullptr;
		auto player   = RE::PlayerCharacter::GetSingleton();
		auto controls = RE::PlayerControls::GetSingleton();
		if (!TurnsHeading() || !_current->hasFixedBase || !state || state->id != ThirdPersonStateID() || !node || !player || !controls)
			return;
		if (static_cast<RE::ThirdPersonState*>(state)->freeRotationEnabled || controls->data.moveInputVec.Length() < 0.01f)
			return;

		const float turn = std::remainder(Maths::YawOf(node->world.rotate) - player->GetAngleZ(), 2.0f * std::numbers::pi_v<float>);
		player->data.angle.z += turn * Maths::SmoothFactor(TURN_SPEED, a_interval);
		player->Update3DPosition(true);
		if (GetSubject() == player)
			_current->subjectYaw = player->data.angle.z;
	}

	// The game's camera back behind the player as it was, rather than left looking the way the view did. Still walking, it's left looking
	// the view's way, so the direction held carries on as it was, towards the camera included
	void Manager::RestoreMovement(Session& a_session)
	{
		if (!a_session.gameFreeRotation)
			return;

		auto       camera   = RE::PlayerCamera::GetSingleton();
		auto       state    = camera && camera->currentState ? camera->currentState.get() : nullptr;
		const auto controls = RE::PlayerControls::GetSingleton();
		const bool moving   = controls && controls->data.moveInputVec.Length() >= 0.01f;
		if (state && state->id == ThirdPersonStateID() && !moving)
			static_cast<RE::ThirdPersonState*>(state)->freeRotation.x = *a_session.gameFreeRotation;
		a_session.gameFreeRotation.reset();
	}

	// ==================================================
	// Free-camera base
	// ==================================================

	RE::FreeCameraState* Manager::GetFreeState() const
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		if (!camera || !camera->currentState || camera->currentState->id != RE::CameraState::kFree)
			return nullptr;

		return static_cast<RE::FreeCameraState*>(camera->currentState.get());
	}

	bool Manager::IsFreeState(const RE::FreeCameraState* a_state) const
	{
		return a_state && IsFree() && GetFreeState() == a_state;
	}

	void Manager::OnFreeCameraUpdate(RE::FreeCameraState* a_state)
	{
		if (!IsFreeState(a_state)) {
			if (_current) {
				_current->freeFinal.valid = false;
			}
			return;
		}

		auto& session = *_current;
		if (session.pendingPose) {
			ApplyFreePose(a_state, *session.pendingPose);
			session.pendingPose.reset();
		}

		// The pose the free camera would show on its own, before FUCK's moves
		FreeCameraGetTranslation::func(a_state, session.freeBase.translate);
		FreeCameraGetRotation::func(a_state, session.freeBase.quat);
		session.freeBase.rotate = session.freeBase.quat.ToRotation();
		session.freeBase.valid  = true;

		// Real time, as the session may have frozen the game's
		auto  timer    = RE::BSTimer::GetSingleton();
		float interval = EvenStep(timer ? timer->realTimeDelta : 0.0f);

		HoldHead();
		RunControls(interval);
		if (!IsFreeState(a_state)) {
			session.freeFinal.valid = false;
			return;
		}

		session.core.Compose(session.freeBase.translate, session.freeBase.rotate, session.freeFinal.translate, session.freeFinal.rotate);
		session.freeFinal.quat  = RE::NiQuaternion(session.freeFinal.rotate);
		session.freeFinal.valid = true;
		UpdateObstructions(interval);
		UpdateEffects(interval);
	}

	void Manager::OverrideFreeRotation(const RE::FreeCameraState* a_state, RE::NiQuaternion& a_rotation) const
	{
		if (IsFreeState(a_state) && _current->freeFinal.valid) {
			a_rotation = _current->freeFinal.quat;
		}
	}

	void Manager::OverrideFreeTranslation(const RE::FreeCameraState* a_state, RE::NiPoint3& a_translation) const
	{
		if (!IsFreeState(a_state))
			return;

		if (_current->freeFinal.valid) {
			a_translation = _current->freeFinal.translate;
		}
		_current->client->OnCameraFinalPosition(a_translation);
	}

	// The view on screen. A session on an offset base gives it as it last applied it, with its own FOV, as the game's camera may have been
	// put back or moved since. Otherwise the game's camera as it is
	bool Manager::GetShownView(FUCK::CameraPose& a_view) const
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		auto node   = camera ? camera->cameraRoot.get() : nullptr;
		if (!node)
			return false;

		const bool session = _current && IsOffsetBase(_current->base);
		const bool applied = session && _current->nodeModifiedRoot == node;
		a_view.position   = applied ? _current->nodeAppliedTranslate : node->local.translate;
		Maths::AnglesFromRotation(applied ? _current->nodeAppliedRotate : node->local.rotate, a_view.pitch, a_view.yaw, a_view.roll);

		const float held = session ? _current->core.GetAppliedFov() : 0.0f;
		a_view.fov       = held > 0.0f ? held : Core::GetScreenFov();
		return true;
	}

	bool Manager::GetPose(const FUCK::ICameraClient* a_client, FUCK::CameraPose* a_pose) const
	{
		if (!a_pose || !IsActive(a_client))
			return false;

		// One still to land is where it's heading
		if (_current->pendingPose) {
			*a_pose = *_current->pendingPose;
			return true;
		}

		if (IsOffsetBase(_current->base))
			return GetShownView(*a_pose);

		const auto& pose = _current->freeFinal.valid ? _current->freeFinal : _current->freeBase;
		if (!pose.valid)
			return false;

		a_pose->position = pose.translate;
		Maths::AnglesFromRotation(pose.rotate, a_pose->pitch, a_pose->yaw, a_pose->roll);

		a_pose->fov = Core::GetScreenFov();
		return true;
	}

	bool Manager::SetPose(FUCK::ICameraClient* a_client, const FUCK::CameraPose* a_pose)
	{
		if (!a_pose || !IsActive(a_client))
			return false;

		// Offset bases land on it at the next update, solved against the base as it is then
		if (IsOffsetBase(_current->base)) {
			_current->viewEase.reset();
			_current->pendingPose      = *a_pose;
			_current->pendingPoseEases = false;
			return true;
		}

		auto state = GetFreeState();
		if (!state)
			return false;

		ApplyFreePose(state, *a_pose);
		return true;
	}

	void Manager::ApplyFreePose(RE::FreeCameraState* a_state, const FUCK::CameraPose& a_pose)
	{
		// The free camera holds position, pitch and yaw itself, while roll and FOV are FUCK's
		a_state->translation = a_pose.position;
		a_state->rotation.x  = a_pose.pitch;
		a_state->rotation.y  = a_pose.yaw;
		_current->core.SnapTo(a_pose.roll, a_pose.fov);

		// Shown as set until the next update recalculates the final pose
		_current->freeFinal.valid = false;
	}

	// ==================================================
	// Base and subject
	// ==================================================

	RE::Actor* Manager::GetSubject() const
	{
		if (_current && _current->hasSubject) {
			return _current->subject.get().get();
		}
		return RE::PlayerCharacter::GetSingleton();
	}

	// The held third-person camera, moved by however far the subject has moved since, e.g. walking with Skyrim Souls. Its turn stays held
	RE::NiPoint3 Manager::HeldTranslate() const
	{
		auto subject = GetSubject();
		return subject ? _current->fixedTranslate + (subject->GetPosition() - _current->fixedSubjectPos) : _current->fixedTranslate;
	}

	bool Manager::GetBasePose(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate)
	{
		if (!_current)
			return false;

		if (_current->base == FUCK::CameraBase::kFree) {
			if (!_current->freeBase.valid)
				return false;
			a_translate = _current->freeBase.translate;
			a_rotate    = _current->freeBase.rotate;
			return true;
		}

		if (_current->hasFixedBase) {
			a_translate = HeldTranslate();
			a_rotate    = Tilted(_current->fixedRotate);
			return true;
		}

		auto camera = RE::PlayerCamera::GetSingleton();
		auto node   = camera ? camera->cameraRoot.get() : nullptr;
		if (!node)
			return false;

		// For components we still own, the base is what was there before the offsets.
		const auto& session = *_current;
		const bool sameRoot = session.nodeModifiedRoot == node;
		a_translate = sameRoot && node->local.translate == session.nodeAppliedTranslate ?
			session.nodeOriginalTranslate : node->local.translate;
		a_rotate = Tilted(sameRoot && node->local.rotate == session.nodeAppliedRotate ?
			session.nodeOriginalRotate : node->local.rotate);
		return true;
	}

	// Looking down by the session's tilt, about the camera's own right, as FrontView pitches. The framing then places the camera to fit
	// the subject from there, so they're seen from above (or below) rather than moved off the frame
	RE::NiMatrix3 Manager::Tilted(const RE::NiMatrix3& a_rotate) const
	{
		const float tilt = _current ? _current->tilt : 0.0f;
		return tilt != 0.0f ? a_rotate * Maths::MakePitch(-tilt) : a_rotate;
	}

	std::optional<RE::NiPoint3> Manager::GetAnchor()
	{
		auto subject = GetSubject();
		return subject ? std::optional{ subject->GetPosition() } : std::nullopt;
	}

	std::optional<RE::NiPoint3> Manager::GetPivot()
	{
		if (_current && (_current->flags & FUCK::CameraSessionFlags::kPivotAtCamera)) {
			RE::NiPoint3  translate;
			RE::NiMatrix3 rotate;
			if (GetBasePose(translate, rotate))
				return translate;
		}

		Maths::BodyPoints part;
		if (GetPartPoints(part))
			return part.centre;

		auto subject = GetSubject();
		if (!subject)
			return std::nullopt;

		if (auto head = subject->GetNodeByName("NPC Head [Head]"); head && IsPlaced(*head, *subject))
			return head->world.translate;

		return subject->GetPosition();
	}

	void Manager::MoveBaseToFront()
	{
		auto subject = GetSubject();
		if (!subject)
			return;

		auto&      session = *_current;
		const auto head    = subject->GetNodeByName("NPC Head [Head]");
		const auto pelvis  = subject->GetNodeByName("NPC Pelvis [Pelv]");
		if (FUCK::IsLyingDown(subject) && head && pelvis &&
			Maths::LookAlongLyingBody(session.fixedTranslate, session.fixedRotate, head->world.translate, pelvis->world.translate))
			return;

		// On a flying mount (a dragon), the camera can start from any height and tilt, so the view is set afresh: in front of where the dragon
		// faces, a little above, looking down at the rider
		constexpr float          FLYING_MOUNT_PITCH = 15.0f * Maths::DEG2RAD;
		RE::NiPointer<RE::Actor> mount;
		const auto               race  = subject->IsOnMount() && subject->GetMount(mount) && mount ? mount->GetRace() : nullptr;
		const auto               model = mount ? mount->Get3D(false) : nullptr;
		if (race && race->data.flags.any(RE::RACE_DATA::Flag::kFlies) && model && head) {
			const auto forward = Maths::ForwardAxis(model->world.rotate);
			Maths::FrontView(session.fixedTranslate, session.fixedRotate, head->world.translate, std::atan2(forward.x, forward.y), FLYING_MOUNT_PITCH);
			return;
		}

		// Afresh at the front (kFreshBase), or the camera swung round to it, keeping its height and tilt
		if (session.flags & FUCK::CameraSessionFlags::kFreshBase) {
			Maths::FrontView(session.fixedTranslate, session.fixedRotate, BodyMiddle(*subject), subject->GetAngleZ(), FRESH_PITCH);
			return;
		}
		Maths::TurnToFront(session.fixedTranslate, session.fixedRotate, subject->GetPosition(), subject->GetAngleZ());
	}

	// kFreshBase without kCameraToFront: afresh behind the subject, a front view turned round
	void Manager::MoveBaseBehind()
	{
		if (auto subject = GetSubject())
			Maths::FrontView(_current->fixedTranslate, _current->fixedRotate, BodyMiddle(*subject), subject->GetAngleZ() + std::numbers::pi_v<float>, FRESH_PITCH);
	}

	// Halfway between the head and the pelvis, which a fresh base looks at until framing places the body
	RE::NiPoint3 Manager::BodyMiddle(RE::Actor& a_subject)
	{
		const auto head   = a_subject.GetNodeByName("NPC Head [Head]");
		const auto pelvis = a_subject.GetNodeByName("NPC Pelvis [Pelv]");
		if (head && pelvis)
			return (head->world.translate + pelvis->world.translate) * 0.5f;
		return a_subject.GetPosition() + RE::NiPoint3{ 0.0f, 0.0f, 90.0f };
	}

	// The subject, and anyone framed beside them, measured the same way. They're left out while they've no 3D
	bool Manager::GetBodyPoints(Maths::BodyPoints& a_body)
	{
		if (GetPartPoints(a_body))
			return true;

		// A part that's there but not placed yet is waited for, rather than framing the whole body
		const auto subject = GetSubject();
		if (subject && _current && !_current->framedPart.empty() && subject->GetNodeByName(_current->framedPart.c_str()))
			return false;

		if (!GetBodyPointsOf(subject, a_body))
			return false;

		Maths::BodyPoints also;
		const auto        other = _current ? _current->alsoFramed.get() : RE::NiPointer<RE::Actor>{};
		if (other && GetBodyPointsOf(other.get(), also))
			a_body = Maths::PairBodyPoints(a_body, also);
		return true;
	}

	// SetPartFraming(): the part's span round its node, or round what hangs off it (a worn or held item) by its bounds
	bool Manager::GetPartPoints(Maths::BodyPoints& a_part)
	{
		if (!_current || _current->framedPart.empty())
			return false;

		auto& session = *_current;
		auto  subject = GetSubject();
		auto  node    = subject ? subject->GetNodeByName(session.framedPart.c_str()) : nullptr;
		if (!subject)
			return false;

		// The hold is kept in the subject's own frame, so turning them turns it too rather than leaving it where they stood
		const float  heading = subject->GetAngleZ();
		const float  c = std::cos(heading), sn = std::sin(heading);
		const auto   toLocal = [&](const RE::NiPoint3& v) { return RE::NiPoint3{ v.x * c - v.y * sn, v.x * sn + v.y * c, v.z }; };
		const auto   toWorld = [&](const RE::NiPoint3& v) { return RE::NiPoint3{ v.x * c + v.y * sn, -v.x * sn + v.y * c, v.z }; };
		RE::NiPoint3 centre;
		float        half  = session.partSize * 0.5f;
		bool         found = node && IsPlaced(*node, *subject);
		if (found) {
			centre = node->world.translate;
			if (half <= 0.0f) {
				const auto& bound = node->worldBound;
				if (bound.radius >= 1.0f) {
					centre = bound.center;
					half   = bound.radius;
				} else {
					// An empty node (a sheath with nothing on it) is still a point on the body, which turns with it
					half = session.partHeldOffset ? session.partHeldHalf : 20.0f;
				}
			}
		}
		if (found) {
			session.partHeldOffset = toLocal(centre - subject->GetPosition());
			session.partHeldHalf   = half;
		} else if (session.partHeldOffset) {
			centre = subject->GetPosition() + toWorld(*session.partHeldOffset);
			half   = session.partHeldHalf;
		} else {
			return false;
		}

		// A kept head view follows changes in height without panning with the eye or head pose.
		if (session.core.KeepsView() && (session.framedPart == "NPCEyeBone" || session.framedPart == "NPC Head [Head]")) {
			const auto anchor = subject->GetPosition();
			centre.x = anchor.x;
			centre.y = anchor.y;
		}
		a_part = { centre, { centre.x, centre.y, centre.z + half }, { centre.x, centre.y, centre.z - half } };
		return true;
	}

	bool Manager::GetBodyPointsOf(RE::Actor* a_actor, Maths::BodyPoints& a_body)
	{
		if (!GetWholeBodyPoints(a_actor, a_body))
			return false;

		// kFrameUpperBody: from just below the waist up, which leaves the legs of one seated out of the frame. A rider from half as far again
		// below the saddle, taking in the horse's back, so the camera keeps lower and back from the horse's head and neck
		if (!_current || !(_current->flags & FUCK::CameraSessionFlags::kFrameUpperBody))
			return true;

		auto subject = a_actor;
		if (FUCK::IsLyingDown(subject)) {
			if (auto waist = subject->GetNodeByName("NPC Spine [Spn0]"))
				a_body = Maths::UpperBodyPoints(a_body, waist->world.translate);
			return true;
		}

		// down the spine from the head to the waist, or to the saddle for a rider, plus the room above the head
		std::vector<const char*> chain{ "NPC Head [Head]", "NPC Neck [Neck]", "NPC Spine2 [Spn2]", "NPC Spine1 [Spn1]", "NPC Spine [Spn0]" };
		const bool riding = subject->IsOnMount();
		if (riding)
			chain.push_back("NPC Pelvis [Pelv]");

		float length = 0.0f;
		RE::NiAVObject* last = nullptr;
		for (const auto name : chain) {
			auto bone = subject->GetNodeByName(name);
			if (!bone)
				return true;
			if (last)
				length += last->world.translate.GetDistance(bone->world.translate);
			last = bone;
		}
		const auto head = subject->GetNodeByName("NPC Head [Head]");
		// some room below the waist too, and more with a weapon or spell drawn, as the arms and what they hold reach out and down. A rider
		// half as far again below the saddle
		constexpr float BELOW_WAIST = 1.15f;
		constexpr float BELOW_WAIST_READY = 1.3f;
		constexpr float BELOW_SADDLE = 1.5f;
		const auto state = subject->AsActorState();
		const bool ready = state && state->IsWeaponDrawn();
		length += a_body.top.z - head->world.translate.z;
		length *= riding ? BELOW_SADDLE : (ready ? BELOW_WAIST_READY : BELOW_WAIST);

		// sneaking, the whole body is hardly taller than the upper body, so all of it is framed, which shows the stance rather than cutting it
		// off at the knees. Gone by the state rather than the pose, so an equip or draw animation dipping the body doesn't switch it
		if (!riding && subject->IsSneaking())
			return true;

		// the player's over where they stand, which no stance or idle moves, so the frame doesn't shift with every weapon or catch a lean part
		// way (a drawn weapon gets more room instead; a rider's position is the saddle). Anyone else's over their body, between the head and
		// pelvis, as an NPC's work idle (a smith at the anvil) bends them well away from where they stand, and they don't change weapons
		RE::NiPoint3 over = subject->GetPosition();
		if (!subject->IsPlayerRef()) {
			if (auto pelvis = subject->GetNodeByName("NPC Pelvis [Pelv]"))
				over = (head->world.translate + pelvis->world.translate) * 0.5f;
		}
		a_body = Maths::UpperBodyColumn(a_body, over, length);
		return true;
	}

	bool Manager::GetWholeBodyPoints(RE::Actor* a_actor, Maths::BodyPoints& a_body)
	{
		auto subject = a_actor;
		const auto pelvis = subject ? subject->GetNodeByName("NPC Pelvis [Pelv]") : nullptr;
		const auto head   = subject ? subject->GetNodeByName("NPC Head [Head]") : nullptr;
		if (!pelvis || !head || !IsPlaced(*pelvis, *subject) || !IsPlaced(*head, *subject))
			return false;

		// The feet, also used below for a dragon rider. Lying down, the body is measured from them along its length instead
		const auto leftFoot  = subject->GetNodeByName("NPC L Foot [Lft ]");
		const auto rightFoot = subject->GetNodeByName("NPC R Foot [Rft ]");
		if (FUCK::IsLyingDown(subject) && leftFoot && rightFoot) {
			a_body = Maths::MakeLyingBodyPoints(head->world.translate, (leftFoot->world.translate + rightFoot->world.translate) * 0.5f);
			return true;
		}

		// A rider's position is the saddle, so the floor is taken from the mount, framing the horse beneath them too. A flying mount (a dragon)
		// is far too big to fit, so the floor is taken this far below the rider's feet instead, showing some of the dragon around them
		constexpr float FLYING_MOUNT_ROOM = 100.0f;
		float           floor = subject->GetPosition().z;
		RE::NiPointer<RE::Actor> mount;
		if (subject->IsOnMount() && subject->GetMount(mount) && mount) {
			const auto race = mount->GetRace();
			if (!race || race->data.flags.none(RE::RACE_DATA::Flag::kFlies))
				floor = mount->GetPosition().z;
			else if (leftFoot && rightFoot)
				floor = std::min(leftFoot->world.translate.z, rightFoot->world.translate.z) - FLYING_MOUNT_ROOM;
		}

		a_body = Maths::MakeBodyPoints(pelvis->world.translate, head->world.translate, floor);
		return true;
	}

	// zoomToFocus: the head, chest, pelvis and feet. None when the camera orbits itself, as there's no subject it's looking at
	std::optional<RE::NiPoint3> Manager::GetFocusPoint(FocusPoint a_point)
	{
		if (_current && (_current->flags & FUCK::CameraSessionFlags::kPivotAtCamera))
			return std::nullopt;

		auto subject = GetSubject();
		if (!subject)
			return std::nullopt;

		auto bone = [&](const char* a_name) -> std::optional<RE::NiPoint3> {
			if (auto node = subject->GetNodeByName(a_name); node && IsPlaced(*node, *subject))
				return node->world.translate;
			return std::nullopt;
		};

		switch (a_point) {
		case FocusPoint::kHead:
			return bone("NPC Head [Head]");
		case FocusPoint::kChest:
			return bone("NPC Spine2 [Spn2]");
		case FocusPoint::kPelvis:
			return bone("NPC Pelvis [Pelv]");
		case FocusPoint::kFeet:
			{
				const auto left  = bone("NPC L Foot [Lft ]");
				const auto right = bone("NPC R Foot [Rft ]");
				if (left && right)
					return (*left + *right) * 0.5f;
				return std::nullopt;
			}
		default:
			return std::nullopt;
		}
	}

	// The face mesh's authored bound, as skinned geometry's worldBound isn't kept up. Hair is left out, as long hair would hold the camera
	// well back from the face
	bool Manager::HasWeaponOut()
	{
		auto subject = GetSubject();
		auto state   = subject ? subject->AsActorState() : nullptr;
		return state && state->GetWeaponState() != RE::WEAPON_STATE::kSheathed;
	}

	float Manager::GetHeadRadius()
	{
		constexpr float HEAD_RADIUS_FALLBACK = 12.0f;
		constexpr float HEAD_RADIUS_MIN      = 6.0f;
		constexpr float HEAD_RADIUS_MAX      = 25.0f;

		if (_current && (_current->flags & FUCK::CameraSessionFlags::kPivotAtCamera))
			return 0.0f;

		auto subject = GetSubject();
		if (!subject || !subject->GetNodeByName("NPC Head [Head]"))
			return 0.0f;

		const float scale = std::max(subject->GetScale(), 0.1f);
		auto        npc   = subject->GetActorBase();
		auto        part  = npc ? npc->GetCurrentHeadPartByType(RE::BGSHeadPart::HeadPartType::kFace) : nullptr;
		auto        face  = subject->GetFaceNodeSkinned();
		auto        mesh  = part && face && !part->formEditorID.empty() ? face->GetObjectByName(part->formEditorID) : nullptr;
		auto        geom  = mesh ? mesh->AsGeometry() : nullptr;
		if (!geom)
			return HEAD_RADIUS_FALLBACK * scale;

		const float radius = geom->GetModelData().modelBound.radius * geom->world.scale;
		return std::clamp(radius, HEAD_RADIUS_MIN * scale, HEAD_RADIUS_MAX * scale);
	}

	bool Manager::IsScrollBlocked()
	{
		return _current && _current->client->IsCameraScrollBlocked();
	}

	void Manager::RotateSubject(float a_amount)
	{
		auto subject = GetSubject();
		if (!subject || !subject->Is3DLoaded())
			return;

		if (auto root = subject->Get3D(false)) {
			RE::NiMatrix3 deltaMat;
			deltaMat.SetEulerAnglesXYZ(0.0f, 0.0f, -a_amount);

			// The heading turns on from where it was last set, as the 3D only catches up with it over the game's next updates, so turning
			// from the 3D lost part of each step
			if (TurnsHeading()) {
				const float step = std::remainder(Maths::YawOf(deltaMat * root->local.rotate) - Maths::YawOf(root->local.rotate), 2.0f * std::numbers::pi_v<float>);
				SetSubjectYaw(_current->subjectYaw.value_or(subject->GetAngleZ()) + step);
				return;
			}

			// Turns the 3D rather than the actor's heading, so head tracking keeps its target instead of following the camera
			root->local.rotate = deltaMat * root->local.rotate;

			// The whole branch, so the body follows even when its animation isn't updating, e.g. in a paused menu
			RE::NiUpdateData ctx;
			root->Update(ctx);

			if (IsThirdPerson())
				_current->subjectYaw = Maths::YawOf(root->local.rotate);
		}
	}

	void Manager::ResetSubject()
	{
		if (_current && _current->startSubjectYaw)
			SetSubjectYaw(*_current->startSubjectYaw);
	}

	// A paused third-person session turns the 3D, which the game can still put back to the heading, e.g. with a position update
	// queued as the menu opened. It's turned back, so the subject keeps the facing it was given
	void Manager::HoldSubjectYaw()
	{
		if (!IsThirdPerson() || TurnsHeading() || !_current->subjectYaw)
			return;

		auto subject = GetSubject();
		auto root    = subject ? subject->Get3D(false) : nullptr;
		if (root && std::abs(std::remainder(Maths::YawOf(root->local.rotate) - *_current->subjectYaw, 2.0f * std::numbers::pi_v<float>)) > 0.001f)
			SetSubjectYaw(*_current->subjectYaw);
	}

	// Handed back, the subject eases to the resumed session's facing alongside its camera. Before HoldSubjectYaw, which would put them
	// there at once, and before the camera's composed, so it's placed from where they face this frame. Turned at once where moves are
	// instant (a dialogue camera's cut), and let go once anything else turns them, the player's controls included
	void Manager::TurnSubjectBack(float a_interval)
	{
		auto& turn = _current->turnBack;
		if (!turn)
			return;

		constexpr float TURN_BACK_DURATION = 0.4f;
		const auto      now                = GetSubjectYaw();
		if (!now || (turn->written && std::abs(std::remainder(*now - *turn->written, 2.0f * std::numbers::pi_v<float>)) > 0.001f)) {
			turn.reset();
			return;
		}
		if (_current->flags & FUCK::CameraSessionFlags::kInstantMoves) {
			SetSubjectYaw(turn->to);
			turn.reset();
			return;
		}
		if (!turn->from)
			turn->from = now;

		turn->elapsed += std::clamp(a_interval, 0.0f, 0.1f);
		const float progress = std::clamp(turn->elapsed / TURN_BACK_DURATION, 0.0f, 1.0f);
		const float blend    = progress * progress * (3.0f - 2.0f * progress);
		SetSubjectYaw(*turn->from + std::remainder(turn->to - *turn->from, 2.0f * std::numbers::pi_v<float>) * blend);
		turn->written = GetSubjectYaw();
		if (progress >= 1.0f)
			turn.reset();
	}

	void Manager::SetSubjectYaw(float a_yaw)
	{
		auto subject = GetSubject();
		auto root    = subject ? subject->Get3D(false) : nullptr;
		if (!root)
			return;

		// The heading matches YawOf(), and moving the 3D to it also undoes any earlier 3D turn
		if (TurnsHeading()) {
			subject->data.angle.z = a_yaw;
			subject->Update3DPosition(true);
			_current->subjectYaw = a_yaw;
			return;
		}

		// Turned around world Z by the difference, keeping any tilt. A positive yaw turns the opposite way to MakeYaw
		float delta = a_yaw - Maths::YawOf(root->local.rotate);

		root->local.rotate = Maths::MakeYaw(-delta) * root->local.rotate;

		RE::NiUpdateData ctx;
		root->Update(ctx);

		if (IsThirdPerson())
			_current->subjectYaw = a_yaw;
	}

	void Manager::MoveSubject(const SubjectTransform& a_transform)
	{
		auto subject     = GetSubject();
		auto dataHandler = RE::TESDataHandler::GetSingleton();
		if (!subject || !dataHandler || a_transform.cellPlugin.empty())
			return;

		// Only within the loaded area, as Photo Mode does, since moving across cells needs a load
		auto cell = dataHandler->LookupForm<RE::TESObjectCELL>(a_transform.cellLocalID, a_transform.cellPlugin);
		if (!cell || !cell->IsAttached())
			return;

		subject->SetPosition(RE::NiPoint3{ a_transform.position[0], a_transform.position[1], a_transform.position[2] }, true);
		subject->SetAngle(RE::NiPoint3{ a_transform.angle[0], a_transform.angle[1], a_transform.angle[2] });

		if (a_transform.facingYaw) {
			SetSubjectYaw(*a_transform.facingYaw);
		}
	}

	// ==================================================
	// Presets
	// ==================================================

	bool Manager::SavePreset(FUCK::ICameraClient* a_client, const char* a_name, bool a_withSubject)
	{
		if (!IsActive(a_client) || !_current->presets.IsOpen())
			return false;

		auto& session = *_current;

		Preset preset;
		if (!CapturePreset(a_withSubject, preset))
			return false;

		if (a_name && a_name[0] != '\0') {
			preset.name = a_name;
		} else {
			// A missing translation comes back as its key, which would make a poor preset name
			std::string_view base = "$FUCK_Camera_PresetDefaultName"_T;
			preset.name           = session.presets.MakeUniqueName(base.starts_with('$') ? "Preset" : base);
		}

		session.selectedPreset = preset.name;
		session.presets.Store(std::move(preset));
		return true;
	}

	bool Manager::CapturePreset(bool a_withSubject, Preset& a_preset)
	{
		auto& session = *_current;
		auto  subject = GetSubject();

		if (IsOffsetBase(session.base)) {
			// Where the camera is heading, so a save mid-ease keeps the intended view
			OffsetPreset offset;
			auto         targets = session.core.GetTargetOffsets();
			offset.offset        = { targets.translate.x, targets.translate.y, targets.translate.z };
			offset.orbit         = targets.orbit;
			offset.pitch         = targets.pitch;
			offset.roll          = targets.roll;
			offset.fov           = targets.fov;

			FUCK::CameraScreenRect rect;
			offset.framed = session.core.GetBodyFraming(rect, offset.framingMargin);
			if (offset.framed) {
				offset.framingRect = { rect.centreX, rect.centreY, rect.halfHeight };
			}

			// Relative to the base camera, as that's placed around the subject and moves with it between cells
			RE::NiPoint3  baseTranslate;
			RE::NiMatrix3 baseRotate;
			auto          root = subject ? subject->Get3D(false) : nullptr;
			if (root && GetBasePose(baseTranslate, baseRotate)) {
				offset.facingYaw = Maths::YawOf(root->local.rotate) - Maths::YawOf(baseRotate);
			}

			a_preset.offset = offset;
			return true;
		}

		FUCK::CameraPose pose;
		if (!GetPose(session.client, &pose))
			return false;

		FreePreset free;
		free.position = { pose.position.x, pose.position.y, pose.position.z };
		free.pitch    = pose.pitch;
		free.yaw      = pose.yaw;
		free.roll     = pose.roll;
		free.fov      = pose.fov;

		if (a_withSubject && subject) {
			SubjectTransform transform;
			auto             position = subject->GetPosition();
			auto             angle    = subject->GetAngle();
			transform.position        = { position.x, position.y, position.z };
			transform.angle           = { angle.x, angle.y, angle.z };

			// Turning moves the 3D rather than the heading, so keep its facing too
			if (auto root = subject->Get3D(false)) {
				transform.facingYaw = Maths::YawOf(root->local.rotate);
			}

			if (auto cell = subject->GetParentCell()) {
				if (auto file = cell->GetFile(0)) {
					transform.cellPlugin  = file->GetFilename();
					transform.cellLocalID = cell->GetLocalFormID();
				}
			}
			free.subject = transform;
		}

		a_preset.free = free;
		return true;
	}

	bool Manager::LoadPreset(FUCK::ICameraClient* a_client, const char* a_name)
	{
		if (!IsActive(a_client) || !a_name)
			return false;

		auto preset = _current->presets.Find(a_name);
		if (!preset || !ApplyPreset(*preset))
			return false;

		LandIfInstant();
		return true;
	}

	bool Manager::ApplyPreset(const Preset& a_preset)
	{
		auto& session = *_current;

		if (IsOffsetBase(session.base) && a_preset.offset) {
			ApplyOffsets(*a_preset.offset);
		} else if (session.base == FUCK::CameraBase::kFree && a_preset.free) {
			const auto& free = *a_preset.free;

			if (free.subject) {
				MoveSubject(*free.subject);
			}

			FUCK::CameraPose pose;
			pose.position = { free.position[0], free.position[1], free.position[2] };
			pose.pitch    = free.pitch;
			pose.yaw      = free.yaw;
			pose.roll     = free.roll;
			pose.fov      = free.fov;
			if (!SetPose(session.client, &pose))
				return false;
		} else {
			// Saved from a session on the other kind of base under the same context, so it can't be loaded here
			return false;
		}

		session.selectedPreset = a_preset.name;
		return true;
	}

	void Manager::ApplyOffsets(const OffsetPreset& a_offset)
	{
		auto& core = _current->core;

		// Framing first, as changing it eases out the offsets
		FUCK::CameraScreenRect rect{ a_offset.framingRect[0], a_offset.framingRect[1], a_offset.framingRect[2] };
		core.SetBodyFraming(a_offset.framed, rect, a_offset.framingMargin);

		Offsets targets;
		targets.translate = { a_offset.offset[0], a_offset.offset[1], a_offset.offset[2] };
		targets.orbit     = a_offset.orbit;
		targets.pitch     = a_offset.pitch;
		targets.roll      = a_offset.roll;
		targets.fov       = a_offset.fov;
		core.SetTargetOffsets(targets);

		RE::NiPoint3  baseTranslate;
		RE::NiMatrix3 baseRotate;
		if (a_offset.facingYaw && GetBasePose(baseTranslate, baseRotate)) {
			SetSubjectYaw(Maths::YawOf(baseRotate) + *a_offset.facingYaw);
		}
	}

	bool Manager::DeletePreset(FUCK::ICameraClient* a_client, const char* a_name)
	{
		if (!IsActive(a_client) || !a_name || !_current->presets.Remove(a_name))
			return false;

		if (_current->selectedPreset == a_name) {
			_current->selectedPreset.clear();
		}
		return true;
	}

	int Manager::GetPresetCount(const FUCK::ICameraClient* a_client) const
	{
		return IsActive(a_client) ? static_cast<int>(_current->presets.GetAll().size()) : 0;
	}

	const char* Manager::GetPresetName(const FUCK::ICameraClient* a_client, int a_index) const
	{
		if (!IsActive(a_client))
			return nullptr;

		const auto& all = _current->presets.GetAll();
		if (a_index < 0 || a_index >= static_cast<int>(all.size()))
			return nullptr;

		return all[a_index].name.c_str();
	}

	void Manager::UpdatePresetHotkeys(bool a_allowed)
	{
		auto& session = *_current;
		bool  enabled = (session.flags & FUCK::CameraSessionFlags::kPresetHotkeys) && session.presets.IsOpen();
		bool  ctrl    = FUCK::IsModifierPressed(FUCK::Modifier::kCtrl);

		// Skipped while typing, or while the list is open over an entry, where the same keys assign instead
		bool canLoad = a_allowed && enabled && !_presetHovered && !ImGui::GetIO().WantTextInput;

		for (int number = 1; number <= 9; ++number) {
			bool down = ctrl && FUCK::IsInputDown(static_cast<std::uint32_t>(KEY::kNum1) + number - 1);
			if (down && !session.presetKeysDown[number] && canLoad) {
				if (auto preset = session.presets.FindByHotkey(number)) {
					ApplyPreset(*preset);
				}
			}
			session.presetKeysDown[number] = down;
		}
	}

	bool Manager::DrawPresets(FUCK::ICameraClient* a_client, float a_width)
	{
		if (!IsActive(a_client) || !_current->presets.IsOpen())
			return false;

		auto& session = *_current;

		float width   = a_width > 0.0f ? a_width : FUCK::GetContentRegionAvail().x;
		bool  loaded  = false;
		auto  spacing = FUCK::GetStyleVarVec(ImGuiStyleVar_ItemSpacing).x;
		auto  padding = FUCK::GetStyleVarVec(ImGuiStyleVar_FramePadding).x * 2.0f;

		// Styled buttons come out wider than their text and padding, so lay out from each one's width as last drawn
		auto buttonWidth = [&](const char* a_label, float a_measured) {
			return a_measured > 0.0f ? a_measured : FUCK::CalcTextSize(a_label).x + padding;
		};

		FUCK::PushID("FUCKCameraPresets");

		const auto& all = session.presets.GetAll();
		if (all.empty()) {
			FUCK::TextDisabled("$FUCK_Camera_PresetNone"_T);
		} else {
			std::vector<std::string>   names;
			std::vector<std::uint32_t> badges;
			Set<std::string>           favourites;
			int                        current = -1;

			names.reserve(all.size());
			badges.reserve(all.size());
			for (const auto& preset : all) {
				if (preset.name == session.selectedPreset)
					current = static_cast<int>(names.size());

				names.push_back(preset.name);
				badges.push_back(preset.hotkey > 0 ? static_cast<std::uint32_t>(KEY::kNum1) + preset.hotkey - 1 : 0);
				if (preset.favourite)
					favourites.insert(preset.name);
			}

			const char* deleteLabel = "$FUCK_Camera_PresetDelete"_T;
			float       deleteW     = buttonWidth(deleteLabel, _deleteButtonW);

			int         hovered = -1;
			std::string favToggled;
			FUCK::SetNextItemWidth(std::max(width - deleteW - spacing, 1.0f));
			if (ImGui::ComboWithFilter("##Presets", &current, names, -1, &favourites, &favToggled, badges, &hovered) && current >= 0) {
				loaded = ApplyPreset(all[current]);
			}
			if (!favToggled.empty())
				session.presets.SetFavourite(favToggled, !favourites.contains(favToggled));

			bool hotkeys = session.flags & FUCK::CameraSessionFlags::kPresetHotkeys;
			if (hotkeys && hovered < 0 && FUCK::IsItemHovered(0)) {
				FUCK::SetTooltip("$FUCK_Camera_PresetHotkeysTT"_T);
			}

			// Ctrl+1-9 on the entry under the mouse gives it that shortcut, and Ctrl+0 clears it
			_presetHovered = hotkeys && hovered >= 0;
			if (_presetHovered && ImGui::GetIO().KeyCtrl) {
				for (int number = 0; number <= 9; ++number) {
					if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_0 + number), false)) {
						session.presets.SetHotkey(names[hovered], number);
					}
				}
			}

			FUCK::SameLine(0.0f, spacing);
			FUCK::BeginDisabled(current < 0);
			bool deletePressed = FUCK::Button(deleteLabel);
			_deleteButtonW     = FUCK::GetItemRectSize().x;
			FUCK::EndDisabled();

			if (deletePressed && current >= 0) {
				DeletePreset(a_client, names[current].c_str());
			}
		}

		FUCK::Dummy(ImVec2(0.0f, FUCK::Scale(2.0f)));

		const char* saveLabel = "$FUCK_Camera_PresetSave"_T;
		float       saveW     = buttonWidth(saveLabel, _saveButtonW);

		FUCK::SetNextItemWidth(std::max(width - saveW - spacing, 1.0f));
		bool save = FUCK::InputText("##PresetName", session.presetName, sizeof(session.presetName), ImGuiInputTextFlags_EnterReturnsTrue);
		FUCK::SameLine(0.0f, spacing);
		save |= FUCK::Button(saveLabel);
		_saveButtonW = FUCK::GetItemRectSize().x;

		if (save && SavePreset(a_client, session.presetName, session.saveSubject)) {
			session.presetName[0] = '\0';
		}

		if (session.base == FUCK::CameraBase::kFree) {
			FUCK::Dummy(ImVec2(0.0f, FUCK::Scale(2.0f)));
			FUCK::Checkbox("$FUCK_Camera_PresetSubject"_T, &session.saveSubject, true, true);
		}

		FUCK::PopID();
		return loaded;
	}

	// ==================================================
	// Applets
	// ==================================================

	bool Manager::DrawSettings(FUCK::CameraSettingsFlags a_flags)
	{
		constexpr int TAB_SET_SELECTED = 2;  // ImGuiTabItemFlags_SetSelected

		bool changed   = false;
		bool isGamepad = FUCK::GetInputDevice() == FUCK::InputDevice::kGamepad;

		const Config def;

		if (!(a_flags & FUCK::CameraSettingsFlags::kNoToggles)) {
			changed |= FUCK::Checkbox("$FUCK_Camera_Cinematic"_T, &_config.cinematic, true, true);
			changed |= FUCK::Checkbox("$FUCK_Camera_InvertTilt"_T, &_config.invertTilt, true, true);
			changed |= FUCK::Checkbox("$FUCK_Camera_InvertOrbit"_T, &_config.invertOrbit, true, true);
			changed |= FUCK::Checkbox("$FUCK_Camera_InvertTurn"_T, &_config.invertTurn, true, true);
		}

		// The speeds under a node, as few want them. A fixed ID, so its state isn't the label's
		const std::string feel = std::string{ "$FUCK_Camera_Feel"_T } + "###FUCKCameraFeel";
		if ((a_flags & FUCK::CameraSettingsFlags::kSpeeds) && FUCK::TreeNode(feel.c_str())) {
			// Open on the tab for whichever device is in use
			bool selectTab = a_flags & FUCK::CameraSettingsFlags::kSelectDeviceTab;
			int  flagsKBM  = (selectTab && !isGamepad) ? TAB_SET_SELECTED : 0;
			int  flagsGP   = (selectTab && isGamepad) ? TAB_SET_SELECTED : 0;

			ImVec2 tabRowPos   = FUCK::GetCursorPos();
			float  tabRowWidth = FUCK::GetContentRegionAvail().x;
			float  tabRowTop   = FUCK::GetCursorScreenPos().y;

			// A small reset at the tab row's far end, which the bar keeps room for, resting on the bar's line as the tabs do. Drawn before
			// the bar, by its size and the line as last drawn, so the cursor's only ever put back after it, never on past what's drawn
			static ImVec2 s_resetSize{};
			static float  s_barLine     = 0.0f;  // below the row's top
			bool          resetPressed  = false;
			float         resetTrailing = 0.0f;
			if (_config.HasCustomSpeeds()) {
				if (s_resetSize.x <= 0.0f) {
					s_resetSize = ImVec2(FUCK::GetFrameHeight(), FUCK::GetFrameHeight());
				}
				FUCK::SetCursorPos(ImVec2(std::floor(tabRowPos.x + tabRowWidth - s_resetSize.x), std::floor(tabRowPos.y + std::max(0.0f, s_barLine - s_resetSize.y))));
				FUCK::PushID("FUCKCameraSpeedsReset");
				resetPressed = FUCK::SmallButton(ICON_FA_ROTATE_LEFT);
				FUCK::PopID();
				s_resetSize = FUCK::GetItemRectSize();
				FUCK::SetTooltip("$FUCK_Settings_Reset"_T);
				resetTrailing = s_resetSize.x;
				FUCK::SetCursorPos(tabRowPos);
			}

			if (FUCK::BeginTabBarWithTrailing("FUCKCameraSettingsTabs", resetTrailing, 0)) {
				// Keyboard & Mouse Tab
				if (!isGamepad) {
					if (FUCK::BeginTabItem("$FUCK_Camera_TabKBM"_T, flagsKBM)) {
						FUCK::PushID("KBM");
						FUCK::Dummy(ImVec2(0.0f, FUCK::Scale(4.0f)));

						changed |= SpeedSlider("$FUCK_Camera_SpeedPan"_T,     &_config.kbmPanSpeed,     def.kbmPanSpeed);
						changed |= SpeedSlider("$FUCK_Camera_SpeedOrbit"_T,   &_config.kbmRotSpeed,     def.kbmRotSpeed);
						changed |= SpeedSlider("$FUCK_Camera_SpeedRoll"_T,    &_config.kbmRollSpeed,    def.kbmRollSpeed);
						changed |= SpeedSlider("$FUCK_Camera_SpeedFovZoom"_T, &_config.kbmZoomFovSpeed, def.kbmZoomFovSpeed);

						FUCK::PopID();
						FUCK::EndTabItem();
					}
				}

				// Gamepad Tab. The bar's line is under it, open or not
				const bool gamepadOpen = FUCK::BeginTabItem("$FUCK_Camera_TabGP"_T, flagsGP);
				s_barLine              = FUCK::GetItemRectMax().y - tabRowTop;
				if (gamepadOpen) {
					FUCK::PushID("GP");
					FUCK::Dummy(ImVec2(0.0f, FUCK::Scale(4.0f)));

					changed |= SpeedSlider("$FUCK_Camera_SpeedPan"_T,       &_config.gpPanSpeed,     def.gpPanSpeed);
					changed |= SpeedSlider("$FUCK_Camera_SpeedZoom"_T,      &_config.gpZoomSpeed,    def.gpZoomSpeed);
					changed |= SpeedSlider("$FUCK_Camera_SpeedOrbit"_T,     &_config.gpRotSpeed,     def.gpRotSpeed);
					changed |= SpeedSlider("$FUCK_Camera_SpeedRoll"_T,      &_config.gpRollSpeed,    def.gpRollSpeed);
					changed |= SpeedSlider("$FUCK_Camera_SpeedFov"_T,       &_config.gpFovSpeed,     def.gpFovSpeed);

					changed |= FUCK::ScaledSliderFloat("$FUCK_Camera_Deadzone"_T, &_config.gpDeadzone, 0.0f, 0.5f, 40.0f);

					FUCK::PopID();
					FUCK::EndTabItem();
				}
				FUCK::EndTabBar();
			}

			if (resetPressed) {
				// Only the speeds, as the toggles sit outside the tabs
				const Config kept   = _config;
				_config             = def;
				_config.cinematic   = kept.cinematic;
				_config.invertTilt  = kept.invertTilt;
				_config.invertTurn  = kept.invertTurn;
				_config.invertOrbit = kept.invertOrbit;
				changed             = true;
			}

			FUCK::TreePop();
		}

		if (changed) {
			SaveSettings();
		}

		return changed;
	}

	void Manager::DrawHelpMarker(FUCK::CameraSessionFlags a_flags, const char* a_extraKBM, const char* a_extraGP)
	{
		// Goes by the caller's flags rather than the running session, as settings pages draw this with no session at all
		bool isGamepad = FUCK::GetInputDevice() == FUCK::InputDevice::kGamepad;
		bool keyboard  = !(a_flags & FUCK::CameraSessionFlags::kNoKeyboard);

		bool        noMod    = a_flags & FUCK::CameraSessionFlags::kNoModifier;
		const char* controls = isGamepad ? "$FUCK_Camera_Help_GP"_T :
		                       keyboard  ? (noMod ? "$FUCK_Camera_Help_KBM_NoMod"_T : "$FUCK_Camera_Help_KBM"_T) :
		                                   (noMod ? "$FUCK_Camera_Help_Mouse_NoMod"_T : "$FUCK_Camera_Help_Mouse"_T);
		const char* extra     = isGamepad ? a_extraGP : a_extraKBM;

		if (!extra || extra[0] == '\0') {
			FUCK::HelpMarker(controls);
			return;
		}

		std::string text = controls;
		text += "\n\n";
		text += extra;
		FUCK::HelpMarker(text.c_str());
	}
}
