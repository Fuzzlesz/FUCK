#pragma once

#include "Camera/Core.h"
#include "Camera/Presets.h"

namespace Camera
{
	// kOffset and kThirdPerson both move the game's camera root by offsets, so most code treats them alike
	inline bool            IsOffsetBase(FUCK::CameraBase a_base) { return a_base != FUCK::CameraBase::kFree; }
	inline RE::CameraState ThirdPersonStateID() { return REL::Module::IsVR() ? RE::CameraState::kVRThirdPerson : RE::CameraState::kThirdPerson; }

	// One client's session, kept intact while it's paused beneath a newer one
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
		RE::ActorHandle          alsoFramed;  // framed beside the subject (CameraSessionOptions::alsoFramed)
		bool                     partSideView = false;
		std::string              framedPart;  // SetPartFraming(): the node body framing aims at, empty for the whole body
		float                    partSize = 0.0f;
		// Where the part was last found, from the subject, held while a held item's 3D is swapped so the framing doesn't drop to the body
		std::optional<RE::NiPoint3> partHeldOffset;
		float                       partHeldHalf = 0.0f;

		bool            paused        = false;
		Session*        continued     = nullptr;               // kContinueView: the paused session whose view it carried on, to hand back to
		bool            carriedBack   = false;                 // its camera was handed back by the session that carried it on, to ease on from
		RE::CameraState startingState = ThirdPersonStateID();  // the camera it began over, which must be back before it resumes

		// Offset bases: the node's transform before and after this frame's offsets, so it can be put back
		RE::NiPoint3  nodeOriginalTranslate;
		RE::NiMatrix3 nodeOriginalRotate;
		RE::NiPoint3  nodeAppliedTranslate;
		RE::NiMatrix3 nodeAppliedRotate;
		RE::NiNode*   nodeModifiedRoot = nullptr;

		// kFree: this frame's pose before and after FUCK's moves, worked out once per update
		struct FreePose
		{
			RE::NiPoint3     translate;
			RE::NiMatrix3    rotate;
			RE::NiQuaternion quat;
			bool             valid = false;
		};
		FreePose freeBase;
		FreePose freeFinal;

		// kThirdPerson: the camera as the session began, used as the base rather than wherever the game puts it, as that follows the subject's heading
		RE::NiPoint3  fixedTranslate;
		RE::NiMatrix3 fixedRotate;
		RE::NiPoint3  fixedSubjectPos;  // where the subject stood then, so the held camera moves with it (see HeldTranslate)
		bool          hasFixedBase = false;
		// The last displayed pose, eased from to wherever the camera is now, as a subject turns after stopping or the client asks (EaseView)
		struct ViewEase
		{
			FUCK::CameraPose from;
			float            seconds = 0.4f;
			float            elapsed = 0.0f;
		};
		std::optional<ViewEase> viewEase;
		bool          turnsHeading = false;  // see TurnsHeading()

		// The game camera's own look round the player before it was turned to the view, put back after (see MatchMovementToView)
		std::optional<float> gameFreeRotation;

		// kThirdPerson: the facing FUCK turned the subject to, put back on resume in case another session turned it, and held while paused
		std::optional<float> subjectYaw;
		// Where the subject faced as the session began, which Reset turns it back to
		std::optional<float> startSubjectYaw;
		// Handed back by a session carrying it on: the subject eases back to how this one had them, from wherever they face as it resumes
		struct TurnBack
		{
			float                to = 0.0f;
			std::optional<float> from;
			std::optional<float> written;  // where it last turned them, so a turn by anything else lets it go
			float                elapsed = 0.0f;
		};
		std::optional<TurnBack> turnBack;
		float                tilt = 0.0f;  // offset bases: radians the base camera's tilted down, startTilt or SetCameraStartView()

		// A pose to land on at the next update: SetCameraPose() on the offset bases, or kStartFromView, which eases on into the session's start
		std::optional<FUCK::CameraPose> pendingPose;
		bool                            pendingPoseEases = false;

		// kHoldHeadStill: whose head is held, and whether it tracked before
		RE::ActorHandle heldHead;
		bool            heldHeadTracked = false;

		// SetCameraSubjectPose(): bones held over the subject's animation. Each eases on its own from where it was as the pose took it,
		// to the pose or, dropped, back to the animation. Each keeps what the animation had, to put back, and what was last written, as a
		// bone the animation has set since no longer matches it
		struct PosedBone
		{
			RE::BSFixedString node;
			RE::NiMatrix3     target;
			RE::NiMatrix3     from;                   // where it eases from, unless that's the animation
			RE::NiMatrix3     base;
			RE::NiMatrix3     written;
			float             progress      = 0.0f;   // 0 to 1 over the blend time
			bool              fromAnimation = true;
			bool              leaving       = false;  // dropped, easing back to the animation
			bool              wrote         = false;
		};
		std::vector<PosedBone> posedBones;
		RE::ActorHandle        posed;  // whose bones they are
		float                  poseWeight    = 1.0f;
		float                  poseBlendTime = 0.25f;

		Presets              presets;
		std::string          selectedPreset;
		char                 presetName[64] = {};
		bool                 saveSubject    = true;
		std::array<bool, 10> presetKeysDown{};

		RE::CameraState previousCameraState = ThirdPersonStateID();
		bool            enteredFreeCamera   = false;
		bool            disabledSaving      = false;
	};

	// Owns the camera sessions, the offset and free-camera bases, the camera's settings and its applets.
	// Sessions stack: a kResumable session taken over waits beneath the newer one, and only the top one runs
	class Manager final :
		public REX::Singleton<Manager>,
		public Host
	{
	public:
		static void InstallHooks();
		static void InstallLateHooks();

		// SmoothCam's API arrives through SKSE messages, so ask for it as plugins load
		static void RegisterSmoothCam();
		static void RequestSmoothCam();

		void LoadSettings();
		void SaveSettings() const;

		bool BeginSession(const FUCK::CameraSessionOptions* a_options);
		void EndSession(FUCK::ICameraClient* a_client);
		bool IsActive(const FUCK::ICameraClient* a_client) const { return a_client && _current && _current->client == a_client; }
		bool IsPaused(const FUCK::ICameraClient* a_client) const;

		// Offset bases: driven by the client around the game's camera update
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
		bool IsSubject(const RE::Actor* a_actor) const;  // the active session's subject, or framed beside them
		bool FaceSubject(FUCK::ICameraClient* a_client, bool a_afresh);
		bool GetView(const FUCK::ICameraClient* a_client, FUCK::CameraView* a_view);
		bool SetView(FUCK::ICameraClient* a_client, const FUCK::CameraView* a_view, bool a_eased);
		bool SetSubjectYaw(FUCK::ICameraClient* a_client, float a_yaw, bool a_eased);
		bool EaseView(FUCK::ICameraClient* a_client, float a_seconds);
		void ForgetCamera(std::string_view a_context);  // what kRememberCamera kept in a context
		bool IsBodyFramed(const FUCK::ICameraClient* a_client) const;

		// Offset bases only
		bool GetOffsets(const FUCK::ICameraClient* a_client, FUCK::CameraOffsets* a_offsets) const;
		bool SetOffsets(FUCK::ICameraClient* a_client, const FUCK::CameraOffsets* a_offsets);
		bool SetStartView(FUCK::ICameraClient* a_client, const FUCK::CameraStartView* a_view);
		bool SetSubjectPose(FUCK::ICameraClient* a_client, const FUCK::CameraSubjectPose* a_pose);

		// kFree only
		bool GetPose(const FUCK::ICameraClient* a_client, FUCK::CameraPose* a_pose) const;
		bool SetPose(FUCK::ICameraClient* a_client, const FUCK::CameraPose* a_pose);

		// kFree: called from the free camera's own update and pose queries
		void OnFreeCameraUpdate(RE::FreeCameraState* a_state);
		void OverrideFreeRotation(const RE::FreeCameraState* a_state, RE::NiQuaternion& a_rotation) const;
		void OverrideFreeTranslation(const RE::FreeCameraState* a_state, RE::NiPoint3& a_translation) const;

		// kThirdPerson: called after the third-person camera's own update, which only runs while time does
		void OnThirdPersonUpdate(RE::ThirdPersonState* a_state);
		void OnCameraUpdating();                     // before the player camera's update
		void OnCameraUpdated();                      // after it
		void OnSubjectAnimated(RE::Actor* a_actor);  // after the player's animation update, to pose them before the scene's placed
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

		// Each ImGui frame: collects the scroll wheel for zoom to read in the game's frame, and resumes a waiting session
		void OnFrame();

		// Folded into FUCK's own input blocking and pausing. Input is blocked with kBlockControls, or while the camera's controls are held
		bool IsBlockingInput() const;
		// A mouse drag of the camera or the subject is under way, which holds the cursor still
		bool IsDragging() const;
		// A drag button (right, middle, RB) is down. One already held as the first session began, such as a held cast's, counts only once it's
		// let go and pressed again
		bool ButtonDown(std::uint32_t a_key) const;
		// Whether a tap of RB, the camera's gamepad modifier, should reach the game. Not with kBlockControls, as the game then gets nothing
		bool PassesModifierTaps() const { return _current && _inputAllowed && !(_current->flags & FUCK::CameraSessionFlags::kBlockControls); }
		bool IsPausing() const { return _current && (_current->flags & FUCK::CameraSessionFlags::kFreezeTime); }
		bool RunsPhysics() const { return _current && (_current->flags & FUCK::CameraSessionFlags::kRunPhysics); }
		// Any session holds off the idle vanity camera, which would take the camera from it
		bool BlocksVanity() const { return _current != nullptr; }

		// CameraEventListener: told as a session begins, ends or changes its subject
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
		
		void                        MoveBaseToFront();
		void                        MoveBaseBehind();
		static RE::NiPoint3         BodyMiddle(RE::Actor& a_subject);
		bool                        IsScrollBlocked() override;
		void                        RotateSubject(float a_amount) override;
		void                        ResetSubject() override;

		Session*             Find(const FUCK::ICameraClient* a_client) const;
		RE::Actor*           GetSubject() const;
		std::optional<float> GetSubjectYaw() const;
		RE::FreeCameraState* GetFreeState() const;
		void                 ApplyFreePose(RE::FreeCameraState* a_state, const FUCK::CameraPose& a_pose);
		bool                 IsFreeState(const RE::FreeCameraState* a_state) const;
		bool                 IsFree() const { return _current && _current->base == FUCK::CameraBase::kFree; }
		bool                 IsThirdPerson() const { return _current && _current->base == FUCK::CameraBase::kThirdPerson; }

		// The third-person base turns the subject's heading while time runs, as the game moves the 3D back to it then. Paused, and on the
		// other bases, the 3D turns instead, as the head's aim is solved against the heading: it stays put against the body as it turns,
		// rather than swinging round to whatever it was looking at (a merchant, held through the barter menu). Decided as the session begins
		bool TurnsHeading() const { return _current && _current->turnsHeading; }

		float EvenStep(float a_interval);
		void RunControls(float a_interval);
		void LandIfInstant();  // kInstantMoves, after a move the client asked for
		void UpdateEffects(float a_interval);
		void UpdateObstructions(float a_interval);  // kHideObstructions, once the camera's placed
		void HoldHead();  // kHoldHeadStill, each update
		void ReleaseHead(Session& a_session);
		void ApplySubjectPose(float a_interval);  // each update, after the player's animation, and after the game's camera update
		void RestoreSubjectPose(Session& a_session);
		void ApplyNode(float a_interval = 0.0f);
		void RevertNode();
		void RevertNode(Session& a_session);
		bool StartEaseOut(float a_seconds);  // ease to the game's camera
		void ApplyEaseOut(float a_interval);
		void StopEaseOut();
		void UpdatePresetHotkeys(bool a_allowed);
		bool CapturePreset(bool a_withSubject, Preset& a_preset);
		bool ApplyPreset(const Preset& a_preset);
		void ApplyOffsets(const OffsetPreset& a_offset);
		void SetSubjectYaw(float a_yaw);
		RE::NiPoint3 HeldTranslate() const;
		void HoldSubjectYaw();
		void TurnSubjectBack(float a_interval);  // a handed-back session's turnBack, each update
		void MoveSubject(const SubjectTransform& a_transform);
		void SetUpStart(const FUCK::CameraSessionOptions& a_options);
		void RememberCamera();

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

		std::vector<std::unique_ptr<Session>> _sessions;            // oldest first. The last is current unless it's waiting to resume
		Session*                              _current = nullptr;   // the running session, if any
		std::unique_ptr<Session>              _easeOut;             // easing to the game's camera, with no client
		RE::CameraState                       _easeOutState{};      // the game camera's state last frame

		bool  _isUpdating     = false;  // inside the client's OnCameraUpdate(), the only time MoveCamera() applies
		float _updateInterval = 0.0f;
		float _step           = 1.0f / 60.0f;  // seconds a frame, averaged (EvenStep)

		// The client's last control state, read by the input hook between frames
		bool _inputAllowed  = true;
		bool _mouseLocked   = false;
		bool _cameraMoves   = true;

		std::vector<std::uint32_t> _heldAtBegin;  // drag buttons held as the first session began, until released

		bool GetShownView(FUCK::CameraPose& a_view) const;

		// The view on screen as the last frame was drawn, for kStartFromView, so a client moving the camera before it begins doesn't change it
		std::optional<FUCK::CameraPose>       _shownView;
		std::chrono::steady_clock::time_point _shownViewAt;
		const FUCK::ICameraClient*            _shownViewBy = nullptr;  // whose session showed it, none for the game's own

		// The applet's frame state, shared as only the current session draws it
		bool  _presetHovered = false;  // the list is open over an entry, so Ctrl+1-9 assigns rather than loads
		float _deleteButtonW = 0.0f;
		float _saveButtonW   = 0.0f;

		bool _holdsSmoothCam   = false;
		bool _holdsTDMYaw      = false;
		bool _smoothCamRefused = false;  // refused since last asked, so the refusal's logged once
		bool _holdsCinemacam   = false;
	};
}
