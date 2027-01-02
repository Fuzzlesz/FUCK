#pragma once

#include "Camera/Core.h"
#include "Camera/Presets.h"

namespace Camera
{
	// kOffset and kThirdPerson both offset the game's camera root, so most code treats them the same
	inline bool            IsOffsetBase(FUCK::CameraBase a_base) { return a_base != FUCK::CameraBase::kFree; }
	inline RE::CameraState ThirdPersonStateID() { return REL::Module::IsVR() ? RE::CameraState::kVRThirdPerson : RE::CameraState::kThirdPerson; }

	// One client's session. Kept intact while a newer one pauses it
	struct Session
	{
		explicit Session(Host& a_host) :
			core(a_host)
		{}

		Core core;

		FUCK::ICameraClient*     client = nullptr;
		std::string              context;
		FUCK::CameraBase         base  = FUCK::CameraBase::kOffset;
		FUCK::CameraSessionFlags flags = FUCK::CameraSessionFlags::kNone;
		RE::ActorHandle          subject;
		bool                     hasSubject = false;
		RE::ActorHandle          startSubject;            // who the session began with
		bool                     startNoTurning = false;  // whether kNoTurning was on then, including from kContinueView
		bool                     ownNoTurning   = false;  // whether the client set kNoTurning itself
		RE::ActorHandle          alsoFramed;              // framed beside the subject
		bool                     partSideView = false;
		std::string              framedPart;              // SetPartFraming(): the node that's framed, or empty for the whole body
		float                    partSize = 0.0f;
		// Where the part was last found, relative to the subject. Used while a held item's 3D is swapped, so framing doesn't jump to the body
		std::optional<RE::NiPoint3> partHeldOffset;
		float                       partHeldHalf = 0.0f;

		bool            paused        = false;
		Session*        continued     = nullptr;               // kContinueView: the paused session whose view this carried on, and hands back to
		bool            carriedBack   = false;                 // its camera was just handed back, so ease on from there
		RE::CameraState startingState = ThirdPersonStateID();  // the camera it began over, which must be back before it resumes

		// Offset bases: the node's transform before and after this frame's offsets, so they can be undone
		RE::NiPoint3  nodeOriginalTranslate;
		RE::NiMatrix3 nodeOriginalRotate;
		RE::NiPoint3  nodeAppliedTranslate;
		RE::NiMatrix3 nodeAppliedRotate;
		RE::NiNode*   nodeModifiedRoot = nullptr;

		// kFree: this frame's pose before and after FUCK's moves
		struct FreePose
		{
			RE::NiPoint3     translate;
			RE::NiMatrix3    rotate;
			RE::NiQuaternion quat;
			bool             valid = false;
		};
		FreePose freeBase;
		FreePose freeFinal;

		// kThirdPerson: the camera as the session began. The game's own keeps following the subject's heading, so it can't be the base
		RE::NiPoint3  fixedTranslate;
		RE::NiMatrix3 fixedRotate;
		RE::NiPoint3  fixedSubjectPos;  // where the subject stood then, so the held camera can move with them (see HeldTranslate)
		bool          hasFixedBase = false;
		// Eases from the last displayed pose to wherever the camera is now, for when a turn stops or a client asks (EaseView)
		struct ViewEase
		{
			FUCK::CameraPose from;
			float            seconds = 0.4f;
			float            elapsed = 0.0f;
		};
		std::optional<ViewEase> viewEase;
		bool                    turnsHeading = false;  // see TurnsHeading()

		// The game camera's free look, restored after MatchMovementToView() changes it
		std::optional<float> gameFreeRotation;

		// kThirdPerson: the facing FUCK gave the subject, restored on resume in case another session turned them
		std::optional<float> subjectYaw;
		// Where the subject faced when the session began, for Reset
		std::optional<float> startSubjectYaw;
		// Eases the subject back to how this session had them, once the session that carried it on ends
		struct TurnBack
		{
			float                to = 0.0f;
			std::optional<float> from;
			std::optional<float> written;  // last yaw we set. If it no longer matches, something else turned them, so stop
			float                elapsed = 0.0f;
		};
		std::optional<TurnBack> turnBack;
		float                   tilt = 0.0f;  // offset bases: radians the camera's tilted down, from startTilt or SetCameraStartView()

		// The pose to land on at the next update, from SetCameraPose() or kStartFromView. The latter then eases to the session's start
		std::optional<FUCK::CameraPose> pendingPose;
		bool                            pendingPoseEases = false;

		// kHoldHeadStill: whose head is held, and whether it was tracking before
		RE::ActorHandle heldHead;
		bool            heldHeadTracked = false;

		// SetCameraSubjectPose(): bones held over the subject's animation, each easing in and back out. The animation's rotation is
		// kept to restore, along with what we last wrote, to tell when the animation has set the bone again
		struct PosedBone
		{
			RE::BSFixedString node;
			RE::NiMatrix3     target;
			RE::NiMatrix3     from;                   // where it eases from, unless that's the animation
			RE::NiMatrix3     base;
			RE::NiMatrix3     written;
			float             progress      = 0.0f;   // 0 to 1 over the blend time
			bool              fromAnimation = true;
			bool              leaving       = false;  // easing back to the animation
			bool              wrote         = false;
		};
		std::vector<PosedBone> posedBones;
		RE::ActorHandle        posed;  // whose bones they are
		float                  poseWeight    = 1.0f;
		float                  poseBlendTime = 0.25f;
		float                  poseInterval  = 0.0f;   // seconds since the pose last eased
		bool                   poseAnimated  = false;  // it's gone on with the animation since the last update

		Presets              presets;
		std::string          selectedPreset;
		char                 presetName[64] = {};
		bool                 saveSubject    = true;
		std::array<bool, 10> presetKeysDown{};

		RE::CameraState previousCameraState = ThirdPersonStateID();
		bool            enteredFreeCamera   = false;
		bool            disabledSaving      = false;
	};

	// Owns the camera sessions and presets, plus the settings and preset applets.
	// Sessions stack, and only the top one runs. A kResumable session waits underneath until it's back on top
	class Manager final :
		public REX::Singleton<Manager>,
		public Host
	{
	public:
		static void InstallHooks();
		static void InstallLateHooks();

		// SmoothCam shares its API through SKSE messages, so ask as plugins load
		static void RegisterSmoothCam();
		static void RequestSmoothCam();

		void LoadSettings();
		void SaveSettings() const;

		bool BeginSession(const FUCK::CameraSessionOptions* a_options);
		void EndSession(FUCK::ICameraClient* a_client);
		bool IsActive(const FUCK::ICameraClient* a_client) const { return a_client && _current && _current->client == a_client; }
		bool IsPaused(const FUCK::ICameraClient* a_client) const;

		// Offset bases: called by the client around the game's camera update
		void Revert(FUCK::ICameraClient* a_client);
		void Update(FUCK::ICameraClient* a_client, float a_interval);

		void Move(const FUCK::CameraMoveEx& a_move, FUCK::InputDevice a_device, float a_mult);

		void Reset(FUCK::ICameraClient* a_client);
		bool IsModified(const FUCK::ICameraClient* a_client) const;
		void SetBodyFraming(FUCK::ICameraClient* a_client, bool a_framed, const FUCK::CameraScreenRect* a_rect, float a_margin);
		bool SetSubject(FUCK::ICameraClient* a_client, RE::Actor* a_subject, RE::Actor* a_alsoFramed);
		void SetPartFraming(FUCK::ICameraClient* a_client, const char* a_node, float a_size, bool a_sideView);
		void SetUpperBody(FUCK::ICameraClient* a_client, bool a_upperBody);
		void SetFramingHeld(FUCK::ICameraClient* a_client, bool a_held);
		void SetFramingKeepsView(FUCK::ICameraClient* a_client, bool a_keep);
		bool IsSubject(const RE::Actor* a_actor) const;  // or framed beside them
		bool FaceSubject(FUCK::ICameraClient* a_client, bool a_afresh);
		bool GetView(const FUCK::ICameraClient* a_client, FUCK::CameraView* a_view);
		bool SetView(FUCK::ICameraClient* a_client, const FUCK::CameraView* a_view, bool a_eased);
		bool SetSubjectYaw(FUCK::ICameraClient* a_client, float a_yaw, bool a_eased);
		bool EaseView(FUCK::ICameraClient* a_client, float a_seconds);
		void ForgetCamera(std::string_view a_context);   // clears what kRememberCamera saved for a context
		bool IsBodyFramed(const FUCK::ICameraClient* a_client) const;

		// Offset bases only
		bool GetOffsets(const FUCK::ICameraClient* a_client, FUCK::CameraOffsets* a_offsets) const;
		bool SetOffsets(FUCK::ICameraClient* a_client, const FUCK::CameraOffsets* a_offsets);
		bool SetStartView(FUCK::ICameraClient* a_client, const FUCK::CameraStartView* a_view);
		bool SetSubjectPose(FUCK::ICameraClient* a_client, const FUCK::CameraSubjectPose* a_pose);

		// kFree only
		bool GetPose(const FUCK::ICameraClient* a_client, FUCK::CameraPose* a_pose) const;
		bool SetPose(FUCK::ICameraClient* a_client, const FUCK::CameraPose* a_pose);

		// kFree: called from the free camera's update and pose queries
		void OnFreeCameraUpdate(RE::FreeCameraState* a_state);
		void OverrideFreeRotation(const RE::FreeCameraState* a_state, RE::NiQuaternion& a_rotation) const;
		void OverrideFreeTranslation(const RE::FreeCameraState* a_state, RE::NiPoint3& a_translation) const;

		// kThirdPerson: called after the third-person camera's update, which only runs while time does
		void OnThirdPersonUpdate(RE::ThirdPersonState* a_state);
		void OnCameraUpdating();
		void OnCameraUpdated();
		void OnActorAnimated(const RE::Actor* a_actor);  // after anyone's animation update
		void OnSubjectAnimated(RE::Actor* a_actor);      // after the player's animation update, so the pose is set before the scene updates
		void MatchMovementToView(RE::ThirdPersonState* a_state);
		void TurnPlayerToView(float a_interval);
		void RestoreMovement(Session& a_session);

		// Presets, kept per session context
		bool        SavePreset(FUCK::ICameraClient* a_client, const char* a_name, bool a_withSubject);
		bool        LoadPreset(FUCK::ICameraClient* a_client, const char* a_name);
		bool        DeletePreset(FUCK::ICameraClient* a_client, const char* a_name);
		int         GetPresetCount(const FUCK::ICameraClient* a_client) const;
		const char* GetPresetName(const FUCK::ICameraClient* a_client, int a_index) const;
		bool        DrawPresets(FUCK::ICameraClient* a_client, float a_width);

		// Each ImGui frame: collects the scroll wheel, and resumes a waiting session
		void OnFrame();

		// Used by FUCK's own input blocking. True with kBlockControls, or while the camera's controls are held
		bool IsBlockingInput() const;
		// Whether the mouse is dragging the camera or subject, which holds the cursor still
		bool IsDragging() const;
		// Whether a drag button (right, middle, RB) is down. Ignores one held since before the session until it's released
		bool ButtonDown(std::uint32_t a_key) const;
		// Whether a tap of RB should still reach the game. Never with kBlockControls
		bool PassesModifierTaps() const { return _current && _inputAllowed && !(_current->flags & FUCK::CameraSessionFlags::kBlockControls); }
		bool IsPausing() const { return _current && (_current->flags & FUCK::CameraSessionFlags::kFreezeTime); }
		bool RunsPhysics() const { return _current && (_current->flags & FUCK::CameraSessionFlags::kRunPhysics); }
		// Stops the idle vanity camera from taking over during a session
		bool BlocksVanity() const { return _current != nullptr; }

		// For CameraEventListener
		void AddListener(void* a_userdata, void (*a_callback)(int, const char*, void*));
		void RemoveListener(void* a_userdata);

		bool DrawSettings(FUCK::CameraSettingsFlags a_flags);
		void DrawHelpMarker(FUCK::CameraSessionFlags a_flags, const char* a_extraKBM, const char* a_extraGP);

	private:
		// Host
		bool                        GetBasePose(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate) override;
		std::optional<RE::NiPoint3> GetPivot() override;
		std::optional<RE::NiPoint3> GetAnchor() override;
		bool                        GetBodyPoints(Maths::BodyPoints& a_body) override;
		bool                        FramesPart() override { return _current && !_current->framedPart.empty(); }
		bool                        HasWeaponOut() override;
		bool                        IsPoseEasing() override;
		RE::NiMatrix3               Tilted(const RE::NiMatrix3& a_rotate) const;
		std::optional<float>        GetFacing() override { return GetSubjectYaw(); }
		std::optional<RE::NiPoint3> GetFocusPoint(FocusPoint a_point) override;
		float                       GetHeadRadius() override;
		bool                        GetBodyPointsOf(RE::Actor* a_actor, Maths::BodyPoints& a_body);
		bool                        GetWholeBodyPoints(RE::Actor* a_actor, Maths::BodyPoints& a_body);
		bool                        GetPartPoints(Maths::BodyPoints& a_part);

		void                MoveBaseToFront();
		void                MoveBaseBehind();
		static RE::NiPoint3 BodyMiddle(RE::Actor& a_subject);
		bool                IsScrollBlocked() override;
		void                RotateSubject(float a_amount) override;
		void                ResetSubject() override;

		Session*             Find(const FUCK::ICameraClient* a_client) const;
		RE::Actor*           GetSubject() const;
		std::optional<float> GetSubjectYaw() const;
		RE::FreeCameraState* GetFreeState() const;
		void                 ApplyFreePose(RE::FreeCameraState* a_state, const FUCK::CameraPose& a_pose);
		bool                 IsFreeState(const RE::FreeCameraState* a_state) const;
		bool                 IsFree() const { return _current && _current->base == FUCK::CameraBase::kFree; }
		bool                 IsThirdPerson() const { return _current && _current->base == FUCK::CameraBase::kThirdPerson; }

		// Whether to turn the subject's heading or just their 3D. With time running, the third-person base has to use the heading, as
		// the game resets the 3D to it. Otherwise it's the 3D, as the head aims relative to the heading, and would swing around to
		// keep looking at its target (e.g. a merchant)
		bool TurnsHeading() const { return _current && _current->turnsHeading; }

		float        EvenStep(float a_interval);
		void         RunControls(float a_interval);
		void         LandIfInstant();                       // kInstantMoves
		void         UpdateEffects(float a_interval);
		void         UpdateAnimation(float a_interval);
		void         UpdateObstructions(float a_interval);  // kHideObstructions
		void         HoldHead();                            // kHoldHeadStill
		void         ReleaseHead(Session& a_session);
		void         ApplySubjectPose(float a_interval, bool a_updateScene = true);
		void         UpdateSubjectPose(float a_interval);   // applies it if the animation hasn't
		void         RestoreSubjectPose(Session& a_session);
		void         ApplyNode(float a_interval = 0.0f);
		void         RevertNode();
		void         RevertNode(Session& a_session);
		bool         StartEaseOut(float a_seconds);         // with no session
		void         ApplyEaseOut(float a_interval);
		void         StopEaseOut();
		void         UpdatePresetHotkeys(bool a_allowed);
		bool         CapturePreset(bool a_withSubject, Preset& a_preset);
		bool         ApplyPreset(const Preset& a_preset);
		void         ApplyOffsets(const OffsetPreset& a_offset);
		void         SetSubjectYaw(float a_yaw);
		RE::NiPoint3 HeldTranslate() const;
		void         HoldSubjectYaw();
		void         TurnSubjectBack(float a_interval);     // after a session's handed back
		void         MoveSubject(const SubjectTransform& a_transform);
		void         SetUpStart(const FUCK::CameraSessionOptions& a_options);
		void         RememberCamera();

		void EnterBase(Session& a_session);
		void LeaveBase(Session& a_session);
		void PauseCurrent(bool a_handingOver = false);
		void EndCurrent(bool a_takenOver);
		void Remove(Session& a_session);
		void TryResume();
		bool IsBaseReady(const Session& a_session) const;

		void UpdateSmoothCam();
		void UpdateCinemacam();
		void UpdateTDM();
		void Notify(FUCK::CameraEvent a_event, const std::string& a_context) const;

		struct Listener
		{
			void* userdata;
			void (*callback)(int, const char*, void*);
		};
		std::vector<Listener> _listeners;

		Config _config;

		std::vector<std::unique_ptr<Session>> _sessions;           // oldest first. The last is current, unless it's waiting to resume
		Session*                              _current = nullptr;  // the running session, if any
		std::unique_ptr<Session>              _easeOut;            // easing to the game's camera, with no client
		RE::CameraState                       _easeOutState{};     // the game camera's state last frame

		bool  _isUpdating     = false;         // inside the client's OnCameraUpdate(), the only time MoveCamera() works
		float _updateInterval = 0.0f;
		float _step           = 1.0f / 60.0f;  // averaged frame time, in seconds (EvenStep)

		// For kRunAnimation: last frame's subject, and whether they've been animated since
		std::atomic<const RE::Actor*> _animatedSubject{ nullptr };
		std::atomic<bool>             _subjectAnimated{ false };

		// The client's last control state, for the input hook to read between frames
		bool _inputAllowed = true;
		bool _mouseLocked  = false;
		bool _cameraMoves  = true;

		std::vector<std::uint32_t> _heldAtBegin;  // drag buttons already held when the first session began, until released

		bool GetShownView(FUCK::CameraPose& a_view) const;

		// The last view drawn, for kStartFromView. Clients may move the camera before the session begins
		std::optional<FUCK::CameraPose>       _shownView;
		std::chrono::steady_clock::time_point _shownViewAt;
		const FUCK::ICameraClient*            _shownViewBy = nullptr;  // whose session that was, or nullptr for the game's camera

		// Shared, as only the current session draws the applet
		bool  _presetHovered = false;  // hovering a preset, so Ctrl+1-9 assigns instead of loads
		float _deleteButtonW = 0.0f;
		float _saveButtonW   = 0.0f;

		bool _holdsSmoothCam   = false;
		bool _holdsTDMYaw      = false;
		bool _smoothCamRefused = false;  // so it's only logged once
		bool _holdsCinemacam   = false;
	};
}
