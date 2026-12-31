#pragma once

#include "Camera/Maths.h"

namespace Camera
{
	struct Config
	{
		// clang-format off
		float kbmPanSpeed     =  8.0f;
		float kbmRotSpeed     =  1.5f;
		float kbmRollSpeed    =  1.5f;
		float kbmZoomFovSpeed = 30.0f;

		float gpPanSpeed      = 100.0f;
		float gpZoomSpeed     = 100.0f;
		float gpRotSpeed      =   2.0f;
		float gpRollSpeed     =   2.0f;
		float gpFovSpeed      =  30.0f;
		float gpDeadzone      =   0.25f;

		bool cinematic        = true;
		bool invertTilt       = false;  // flips tilt, on every device
		bool invertTurn       = false;  // flips turning the subject, on every device
		bool invertOrbit      = false;  // flips the orbit, on every device
		// clang-format on

		bool HasCustomSpeeds() const;
	};

	// Points on the subject zoomToFocus can zoom in on
	enum class FocusPoint : std::uint32_t
	{
		kHead,
		kChest,
		kPelvis,
		kFeet,
		kTotal
	};

	// What the core needs to know about the camera and its subject
	class Host
	{
	public:
		virtual ~Host() = default;

		// The game's camera this frame, before any offsets
		virtual bool GetBasePose(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate) = 0;

		// Orbit centre. Zoom speed goes by the distance to it
		virtual std::optional<RE::NiPoint3> GetPivot() = 0;

		// The body's top, bottom, and centre, for body framing
		virtual bool GetBodyPoints(Maths::BodyPoints& a_body) = 0;

		// A point on the subject for zoomToFocus, or nullopt to zoom straight ahead
		virtual std::optional<RE::NiPoint3> GetFocusPoint(FocusPoint a_point) = 0;

		// Where the subject stands. Body framing is relative to this
		virtual std::optional<RE::NiPoint3> GetAnchor() = 0;

		// The head mesh's radius around the head node, or 0 if there's no head
		virtual float GetHeadRadius() = 0;

		// Whether the body points are for a single part (SetPartFraming), which swings around the subject as they turn
		virtual bool FramesPart() = 0;

		// Whether a weapon or spell is out, or being drawn or sheathed
		virtual bool HasWeaponOut() = 0;

		// Which way the subject faces. Lets a framed part follow their turns, but not their idle sway
		virtual std::optional<float> GetFacing() = 0;

		// Only asked when a scroll is about to zoom, as the check can be costly
		virtual bool IsScrollBlocked() = 0;

		virtual void RotateSubject(float a_amount) = 0;

		// Turns the subject back to how they faced when the session began
		virtual void ResetSubject() = 0;

		// Whether a SetCameraSubjectPose() pose is easing on or off, so the body's still moving
		virtual bool IsPoseEasing() = 0;
	};

	// Where the offsets are heading, for presets
	struct Offsets
	{
		RE::NiPoint3 translate{ 0.0f, 0.0f, 0.0f };
		float        orbit = 0.0f;
		float        pitch = 0.0f;
		float        roll  = 0.0f;
		float        fov   = 0.0f;  // absolute, 0 until it's known
	};

	class Core
	{
	public:
		explicit Core(Host& a_host) :
			_host(a_host)
		{}

		void Update(const FUCK::CameraControlState& a_state, const Config& a_settings, float a_interval);

		// Moves the camera at the device's speed settings, scaled like the built-in controls.
		// Call before Update(), which applies it this frame
		void Move(const FUCK::CameraMoveEx& a_move, const Config& a_settings, bool a_isGamepad, float a_mult, float a_interval);

		// Applies the current offsets and framing to the base camera. Returns false and leaves it alone if there are none
		bool Compose(const RE::NiPoint3& a_baseTranslate, const RE::NiMatrix3& a_baseRotate, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate);

		// Restores the FOV and clears everything
		void Reset();

		// The reset gesture: back to the starting view and framing, easing there if cinematic
		void ResetMoves();

		// Clears offsets and framing at once, keeping only roll and FOV. For when the base camera itself was moved
		void SnapTo(float a_roll, float a_fov);

		// Offset bases: solves the offsets that put the camera at a pose (in the base's space), unframed and landed at once.
		// With a_easeToStart, it then eases into the session's starting FOV and framing
		void SolvePose(const RE::NiPoint3& a_baseTranslate, const RE::NiMatrix3& a_baseRotate, const RE::NiPoint3& a_translate, const RE::NiMatrix3& a_rotate, float a_fov, bool a_easeToStart = false);

		// Lands on the target offsets and framing at once, e.g. when a session reopens where it left off
		void Settle();

		// The same, but keeps where the session began, for Reset() to go back to
		void Land();

		// Frames the body again, e.g. for a new subject. Instant or eased
		void Reframe(bool a_instant);

		// Eases away the player's moves, which would throw a newly framed part off centre
		void ClearMovesForFraming();

		void RequestSideView(bool a_side) { _sideViewPending = a_side; }

		// Holds the framing still, ignoring changes to the part, pose, and base camera's turn. Letting go eases to the new framing
		void HoldFraming(bool a_held);
		void KeepView(bool a_keep);
		bool KeepsView() const { return _keepView; }
		// Eases the framing and moves together, so changing part is a single motion
		void EasePartChange();

		// The FOV the session opens at and resets to, instead of the player's
		void  SetStartFov(float a_fov);
		float GetStartFov() const { return _startFovOffset != 0.0f ? _baseFov + _startFovOffset : 0.0f; }
		float GetFov() const { return _baseFov > 0.0f ? _baseFov + _fovOffset : 0.0f; }  // 0 until it's known
		float GetAppliedFov() const { return _baseFov > 0.0f ? _baseFov + _appliedFovOffset : 0.0f; }  // the FOV last given to the game, or 0

		// Gives the next session the player's FOV back, and keeps the offsets for when this one resumes
		void Pause();

		// Sets the FOV again after the game's update, in case another mod changed it
		void ApplyFov(float a_change = 0.0f);  // a_change is added on top, for a view easing in
		void SetFovModifier(float a_offset);

		void SetZoomAcceleration(bool a_enabled) { _zoomAccelEnabled = a_enabled; }
		void SetKeyboardEnabled(bool a_enabled) { _keyboardEnabled = a_enabled; }
		void SetNoModifier(bool a_enabled) { _noModifier = a_enabled; }
		void SetFollowPose(bool a_enabled) { _followPose = a_enabled; }
		void SetTurningEnabled(bool a_enabled) { _turningEnabled = a_enabled; }

		void SetBodyFraming(bool a_framed, const FUCK::CameraScreenRect& a_rect, float a_margin);
		bool IsBodyFramed() const { return _isFramed; }
		bool GetBodyFraming(FUCK::CameraScreenRect& a_rect, float& a_margin) const;

		// Eases to the offsets if cinematic, like the controls do
		Offsets GetTargetOffsets() const;
		void    SetTargetOffsets(const Offsets& a_offsets);

		void AccumulateScroll(float a_delta) { _pendingScroll += a_delta; }
		void AccumulateDrag(const ImVec2& a_delta)
		{
			_pendingDrag.x += a_delta.x;
			_pendingDrag.y += a_delta.y;
		}
		bool IsDragging() const { return _isDragging; }

		bool  HasAnyCamera() const { return IsModified() || _framingBlend > 0.001f; }
		bool  IsModified(bool a_userChangesOnly = false) const;
		bool  IsFovChanged() const { return std::abs(_targetFovOffset - _startFovOffset) > 0.01f; }  // the player changed the FOV from its start
		float GetFovChange() const { return _targetFovOffset - _startFovOffset; }                   // and by how much
		void  SetFovChange(float a_change) { _targetFovOffset = _startFovOffset + a_change; }

		static bool  GetCurrentFov(float& a_horizontal, float& a_vertical);
		static float GetScreenFov();  // the FOV on screen: worldFOV plus the game's modifier
		static float Tilt(const Config& a_settings);
		static float Orbit(const Config& a_settings);

		// The FOV the last frame was drawn at. The view frustum still uses it until the next camera update,
		// so a session starting before then needs it to measure its framing
		static void NoteDrawnFov() { s_drawnFov = GetScreenFov(); }

	private:
		static inline float s_drawnFov = 0.0f;

		struct SpeedScales
		{
			float pan  = 1.0f;
			float zoom = 1.0f;
			float rot  = 1.0f;
		};

		struct FrameInput
		{
			bool isGamepad    = false;
			bool isGlobalKBM  = false;
			bool isGlobalGP   = false;
			bool isCameraMode = false;

			bool ctrlDown  = false;
			bool shiftDown = false;
			bool altDown   = false;
			bool lbDown    = false;
			bool rbDown    = false;
			bool mmbDown   = false;
			bool rmbDown   = false;

			bool isPopupOpen  = false;
			bool isUIHovered  = false;
			bool isItemActive = false;
			bool mouseLocked  = false;

			ImVec2 mouseDelta{ 0.0f, 0.0f };  // raw mouse movement, so it doesn't stop at the screen's edge

			SpeedScales scale;
		};

		FrameInput GatherInput(const FUCK::CameraControlState& a_state) const;

		void         UpdateFramingBlend(float a_interval);
		void         UpdatePartEase(float a_interval);
		void         FollowTurnedPart();
		RE::NiPoint3 FramedPivot(const Maths::BodyPoints& a_body);
		void         ClearInputState();
		void         HandleControls(const FUCK::CameraControlState& a_state, const Config& a_settings, float a_interval);
		void         HandleMouse(const FrameInput& a_in, const Config& a_settings, float a_interval);
		void         HandleKeyboard(const FrameInput& a_in, const Config& a_settings, float a_interval);
		void         HandleGamepad(const FrameInput& a_in, const Config& a_settings, float a_interval);
		void         HandleSubjectRotation(const FrameInput& a_in, const Config& a_settings, float a_interval);
		bool         HandleResetGesture(const FrameInput& a_in, float a_interval);
		void         UpdateCinematic(bool a_enabled, float a_interval);
		void         FollowHandover();
		void         CaptureBaseFov();
		void         ClearMotion();
		void         ClampPitch();

		float         GetFovScale() const;
		float         GetDistanceScale();
		SpeedScales   GetSpeedScales();
		void          UpdateKbmAcceleration(bool a_isTranslating, float a_interval);
		void          UpdateZoomAcceleration(float a_interval);
		void          UpdateFraming(const RE::NiPoint3& a_pivot, bool a_ease = false);
		void          FollowFramedPose(float a_interval);
		RE::NiMatrix3 HeldRotate(const RE::NiMatrix3& a_baseRotate);
		void          GetFramedBase(const RE::NiPoint3& a_baseTranslate, const std::optional<RE::NiPoint3>& a_hostPivot, RE::NiPoint3& a_pivot, RE::NiPoint3& a_camBase) const;
		bool          GetTargetView(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate, RE::NiPoint3* a_subject = nullptr);
		void          Zoom(float a_amount, bool a_atCursor);
		void          ClearFocus();
		float         HeadClearance();
		bool          PivotsOnHead(bool a_pair) const;
		RE::NiPoint3  HeadFollow(const RE::NiPoint3& a_anchor) const;
		void          KeepOutOfHead(RE::NiPoint3& a_translate, const RE::NiMatrix3& a_rotate);

		std::optional<FocusPoint> PickFocus(const RE::NiPoint3& a_translate, const RE::NiMatrix3& a_rotate, bool a_atCursor);

		Host& _host;

		RE::NiPoint3 _camOffset{ 0.0f, 0.0f, 0.0f };
		float        _camRotZ   = 0.0f;
		float        _camRotX   = 0.0f;
		float        _camRoll   = 0.0f;
		float        _fovOffset = 0.0f;

		RE::NiPoint3 _targetCamOffset{ 0.0f, 0.0f, 0.0f };
		float        _targetCamRotZ   = 0.0f;
		float        _targetCamRotX   = 0.0f;
		float        _targetCamRoll   = 0.0f;
		float        _targetFovOffset = 0.0f;

		float  _baseFov      = 0.0f;     // the FOV on screen when the session began
		float  _baseModifier = 0.0f;     // the game's FOV modifier then, restored on reset
		float  _baseControlZ = 0.0f;     // and the camera's FOV control
		float* _fovControl   = nullptr;  // which camera's control that is (first or third-person), so a switch between them can restore the old one

		float _startFovOffset   = 0.0f;  // the starting FOV (SetStartFov), relative to the player's
		float _appliedFovOffset = 0.0f;  // the FOV offset last given to the game

		// SolvePose() with a_easeToStart: the offsets and FOV it began at, which fade out as the framing comes in
		struct Handover
		{
			RE::NiPoint3 offset;
			float        rotZ = 0.0f;
			float        rotX = 0.0f;
			float        roll = 0.0f;
			float        fov  = 0.0f;
		};
		std::optional<Handover> _handover;

		// clang-format off
		float                  _framingProgress   = 0.0f;  // linear progress, eased into _framingBlend
		float                  _framingBlend      = 0.0f;  // 0 = base view, 1 = body
		float                  _framingDistance   = 0.0f;
		bool                   _isFramed          = false;
		bool                   _framingHeld       = false;  // HoldFraming()
		bool                   _poseEasing        = false;  // a subject pose is easing on or off, as of the last update
		bool                   _poseLanded        = false;  // and has just landed, so kFollowPose doesn't treat it as a change
		bool                   _framedBeforeKeep  = false;
		bool                   _keepView          = false;  // KeepView(): framing starts from the current view, and ignores the base's turn
		bool                   _keepViewPending   = false;  // KeepView(): the next framing measures its distance from the view
		RE::NiPoint3           _framingAdjust;              // KeepView(): added to every framing, so the first one doesn't move the camera
		RE::NiPoint3           _lastOutTranslate;           // where Compose() last put the camera, before the orbit and moves
		RE::NiPoint3           _lastOutPivot;               // and its orbit pivot
		bool                   _hasLastOut        = false;
		bool                   _hasHeldRotate     = false;
		float                  _heldRotateEase    = 1.0f;   // 0 to 1, turning back once let go
		RE::NiMatrix3          _heldRotate;
		bool                   _sideViewPending   = false;  // orbit once when an off-axis part is framed
		bool                   _hasFraming        = false;
		bool                   _framedOver        = false;  // framed again before the last framing had eased out
		FUCK::CameraScreenRect _framingRect;
		float                  _framingMargin     = 1.0f;
		int                    _framingSettleFrames = 0;
		RE::NiPoint3           _framingCamDelta  { 0.0f, 0.0f, 0.0f };
		RE::NiPoint3           _framingPivotDelta{ 0.0f, 0.0f, 0.0f };
		// clang-format on

		// kFollowPose: where the framing's easing to (see FollowFramedPose)
		bool                 _followPose = false;
		RE::NiPoint3         _framingCamDeltaTo{ 0.0f, 0.0f, 0.0f };
		RE::NiPoint3         _framingPivotDeltaTo{ 0.0f, 0.0f, 0.0f };
		std::optional<float> _framingFacing;  // the subject's facing when framed, so a part follows only once it changes
		float                _framingDistanceTo = 0.0f;

		// clang-format off
		// EasePartChange(): progress, and where the framing and moves started from
		float        _partEase = 1.0f;
		RE::NiPoint3 _easeFromCam{ 0.0f, 0.0f, 0.0f };
		RE::NiPoint3 _easeFromPivot{ 0.0f, 0.0f, 0.0f };
		RE::NiPoint3 _easeFromOffset{ 0.0f, 0.0f, 0.0f };
		float        _easeFromDistance = 0.0f;
		float        _easeFromRotZ     = 0.0f;
		float        _easeFromRotX     = 0.0f;
		float        _easeFromRoll     = 0.0f;
		float        _framingHeight    = 0.0f;
		RE::NiPoint3 _framingCentre{};           // kFollowPose: the body's middle when framed, relative to where they stand and face
		bool         _framingArmed     = false;  // whether the subject had a weapon out when last framed
		float        _poseHeight       = 0.0f;   // kFollowPose: the body's height last frame
		float        _poseStillFor     = 0.0f;   // kFollowPose: seconds it's held still
		RE::NiPoint3 _poseCentreLast{};          // kFollowPose: the body's middle last frame
		bool         _poseFollowing    = false;  // kFollowPose: reframing every frame until the body comes to rest
		float        _poseRestFor      = 0.0f;   // kFollowPose: seconds it's been at rest while followed
		RE::NiPoint3 _partLast{};                // kFollowPose: a framed part's position last frame, from the anchor
		float        _partStillFor   = 0.0f;     // kFollowPose: seconds it's been at rest
		float        _framingSpread  = 0.0f;     // the gap between two subjects when framed together
		float        _cameraDistance = 0.0f;     // last camera to pivot distance, which speeds scale by
		bool         _startedFramed  = false;    // the session opened framed, so the reset gesture frames it again
		// clang-format on

		// The player's moves from before framing the body, restored when it's turned off. The orbit isn't touched
		RE::NiPoint3 _unframedOffset{ 0.0f, 0.0f, 0.0f };
		float        _unframedRotX     = 0.0f;
		float        _pendingScroll    = 0.0f;
		float        _smoothScrollZoom = 0.0f;
		float        _smoothScrollFov  = 0.0f;

		ImVec2 _pendingDrag{ 0.0f, 0.0f };
		bool   _isDragging = false;
		// zoomToFocus: the point being zoomed in on, how far in it is, and the sideways shift that centred it
		std::optional<FocusPoint> _focus;
		float                     _focusDepth  = 0.0f;
		float                     _focusShiftX = 0.0f;
		float                     _focusShiftZ = 0.0f;
		float                     _sinceZoomIn = 0.0f;
		float                     _focusBlend  = 0.0f;  // 0 = speeds go by the pivot's distance, 1 = the focus point's

		float        _kbmAcceleration  = 1.0f;
		bool         _lockoutGPSubjRot = false;
		bool         _wasMouseSubjRot  = false;
		RE::NiPoint3 _headFollow{ 0.0f, 0.0f, 0.0f };  // followHead: eased, so a snapping pose (a weapon swap) doesn't jerk the camera

		float _turnSpeed = 0.0f;         // turnCoast: how fast the drag was turning, in radians a second
		float _turnCoast = 0.0f;         // turnCoast: what's left of that after release

		// The reset gesture: a double middle click, or RB + R3
		float _sinceMiddleClick  = 0.0f;  // since the last middle click
		float _middleClickTravel = 0.0f;  // how far the mouse has moved since
		bool  _wasMiddleDown     = false;
		bool  _wasR3Down         = false;

		bool  _zoomAccelEnabled = false;
		bool  _keyboardEnabled  = true;
		bool  _noModifier       = false;  // kNoModifier: the keys and wheel work without Ctrl
		bool  _turningEnabled   = true;
		float _zoomAcceleration = 1.0f;
		bool  _isZooming        = false;  // whether any input zoomed this frame

		RE::NiPoint3  _originalTranslate;
		RE::NiMatrix3 _originalRotate;
	};
}
