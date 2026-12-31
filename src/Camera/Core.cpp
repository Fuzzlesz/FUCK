#include "Camera/Core.h"
#include "Camera/Manager.h"

#include "System/InputMap.h"

using namespace Camera::Maths;
namespace Keys = Input::Keymap;

namespace
{
	// clang-format off
	// Tuned against the speed sliders' defaults. Changing these affects every plugin's camera
	constexpr float MOUSE_WHEEL_MULT          =  0.1f;
	constexpr float MOUSE_MOVE_MULT           =  0.002f;

	constexpr float PITCH_CLAMP_LIMIT         =  1.55f;
	constexpr float SCROLL_SMOOTH_SPEED       = 15.0f;
	constexpr float FRAMING_DURATION          =  0.8f;
	constexpr float FRAMING_HELD_TURN_TIME    =  0.4f;   // seconds to turn back to the base's view once held framing is let go
	constexpr int   FRAMING_SETTLE_FRAMES     =  5;      // updates spent recalculating instant framing while the subject's pose settles
	constexpr float FRAMING_POSE_CHANGE       =  0.05f;  // kFollowPose: how much the body's height must change to reframe, as a share of it. Ignores idle sway
	constexpr float FRAMING_POSE_SHIFT        =  0.2f;   // kFollowPose: or how far its middle must move sideways, as a share of its height. Catches a smith turning to the bellows
	constexpr float FRAMING_POSE_RISE         =  0.1f;   // kFollowPose: or up and down, e.g. the upper body standing out of a crouch
	constexpr float FRAMING_POSE_RESTING      =  0.1f;   // kFollowPose: below this speed it's at rest, in heights a second
	constexpr float FRAMING_POSE_SETTLE       =  0.3f;   // kFollowPose: and for this long before it stops following
	constexpr float FRAMING_FOLLOW_SPEED      =  4.0f;
	constexpr float FRAMING_POSE_STILL        =  0.02f;  // kFollowPose: the most the body's height can change in a frame and still count as still, as a share
	constexpr float FRAMING_POSE_HOLD         =  0.25f;  // kFollowPose, armed: seconds a new pose must hold before it's framed, so a draw or sheathe can finish. Unarmed poses are followed as they play
	constexpr float FRAMING_POSE_HOLD_SMALLER =  0.9f;   // and before framing smaller while armed, as swapping weapons sheathes the old one first
	constexpr float FRAMING_PART_HOLD         =  0.15f;  // kFollowPose, framed parts: how soon a swapped or drawn item is framed after it stops
	constexpr float FRAMING_PART_SETTLE       = 15.0f;   // how far a framed part must move before it's framed again, so idle sway can't drag a close-up
	constexpr float FRAMING_PART_STILL        =  1.0f;   // the most a framed part can move in a frame and still count as at rest
	constexpr float FRAMING_PAIR_CHANGE       =  0.1f;   // how much the gap between two subjects must change to reframe, as a share
	constexpr float FRAMING_KEEP_VIEW_MAX     = 60.0f;   // KeepView(): the furthest the view can be from the framing and still be kept
	constexpr float FRAMING_PART_MOVE         =  5.0f;   // how far a framed part must swing around the subject before the framing follows
	constexpr float FRAMING_PART_TURN         =  0.02f;  // radians the subject must turn before a framed part is followed
	constexpr float FRAMING_PART_AXIS         = 15.0f;   // how far a framed part can be from the subject's axis and still count as on it
	constexpr float ACCEL_RATE                =  1.5f;   // per second held, for pan and zoom
	constexpr float ACCEL_MAX                 = 15.0f;
	constexpr float CINEMATIC_SPEED           = 10.0f;
	constexpr float REFERENCE_DISTANCE        = 43.0f;   // the camera distance where speeds match the settings, from RaceMenu's face view
	constexpr float EPSILON                   =  0.001f;
	constexpr float DOUBLE_CLICK_TIME         =  0.35f;  // seconds between middle clicks that reset the camera
	constexpr float DOUBLE_CLICK_TRAVEL       =  8.0f;   // pixels the mouse can move between them, so a drag doesn't count
	constexpr float SIDE_VIEW_MIN_REACH       =  3.0f;   // how far off the subject's axis a framed part must be to orbit to its side
	constexpr float FOCUS_HOLD                =  0.5f;   // zoomToFocus: seconds without zooming in before a new point is picked
	constexpr float FOCUS_MIN_DEPTH           =  5.0f;   // zoomToFocus: how far ahead a point must be to zoom to it
	constexpr float FOCUS_NEAR                =  0.25f;  // zoomToFocus: how close to the aim a point must be, as a share of half the view's height. Otherwise it's the head
	constexpr float FOCUS_BLEND_SPEED         =  4.0f;
	constexpr float TURN_SPEED_RATE           = 20.0f;   // turnCoast: uses about the last 50 ms of a drag
	constexpr float TURN_COAST_TIME           =  0.05f;  // turnCoast: how fast it slows, mostly gone in 150 ms
	constexpr float TURN_COAST_MIN            =  0.05f;  // turnCoast: radians a second, below which it stops
	// clang-format on

	// Turns an offset into the subject's own space (across, ahead, up), so turning on the spot doesn't change it
	RE::NiPoint3 ToFacing(const RE::NiPoint3& a_offset, std::optional<float> a_facing)
	{
		if (!a_facing)
			return a_offset;
		const float c = std::cos(*a_facing);
		const float s = std::sin(*a_facing);
		return { a_offset.x * c - a_offset.y * s, a_offset.x * s + a_offset.y * c, a_offset.z };
	}

	float InputAxis(std::uint32_t a_positive, std::uint32_t a_negative)
	{
		return (FUCK::IsInputDown(a_positive) ? 1.0f : 0.0f) - (FUCK::IsInputDown(a_negative) ? 1.0f : 0.0f);
	}
}

bool Camera::Config::HasCustomSpeeds() const
{
	const Config def;
	auto         differs = [](float a, float b) { return std::abs(a - b) > EPSILON; };

	// clang-format off
	return differs(kbmPanSpeed,     def.kbmPanSpeed)     ||
	       differs(kbmRotSpeed,     def.kbmRotSpeed)     ||
	       differs(kbmRollSpeed,    def.kbmRollSpeed)    ||
	       differs(kbmZoomFovSpeed, def.kbmZoomFovSpeed) ||
	       differs(gpPanSpeed,      def.gpPanSpeed)      ||
	       differs(gpZoomSpeed,     def.gpZoomSpeed)     ||
	       differs(gpRotSpeed,      def.gpRotSpeed)      ||
	       differs(gpRollSpeed,     def.gpRollSpeed)     ||
	       differs(gpFovSpeed,      def.gpFovSpeed)      ||
	       differs(gpDeadzone,      def.gpDeadzone);
	// clang-format on
}

namespace
{
	// The game adds this to worldFOV, e.g. for sprinting and bow zoom. FUCK uses it too, so the player's worldFOV isn't touched
	float& WorldFovModifier()
	{
		static REL::Relocation<float*> modifier{ RELOCATION_ID(527997, 414942) };
		return *modifier;
	}

	// The first or third-person camera's FOV control. The game copies its z to the modifier each frame (and Improved Camera adds its
	// zoom there), so FUCK's has to go there too. nullptr for other cameras
	float* FovControlZ()
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		if (!camera || !camera->currentState)
			return nullptr;

		const bool isVR     = REL::Module::IsVR();
		auto       getState = [&](RE::CameraState a_id) -> RE::TESCameraState* {
			return isVR ? camera->GetVRRuntimeData()->cameraStates[a_id].get() : camera->GetRuntimeData().cameraStates[a_id].get();
		};

		const auto id            = camera->currentState->id;
		const auto thirdPersonID = isVR ? RE::CameraState::kVRThirdPerson : RE::CameraState::kThirdPerson;
		const auto mountID       = isVR ? RE::CameraState::kVRMount : RE::CameraState::kMount;
		const auto dragonID      = isVR ? RE::CameraState::kVRDragon : RE::CameraState::kDragon;

		if (id == RE::CameraState::kFirstPerson) {
			if (auto state = static_cast<RE::FirstPersonState*>(getState(RE::CameraState::kFirstPerson))) {
				if (auto node = state->firstPersonFOVControl)
					return &node->local.translate.z;
			}
		} else if (id == thirdPersonID || id == mountID || id == dragonID) {
			if (auto state = static_cast<RE::ThirdPersonState*>(getState(thirdPersonID))) {
				if (auto node = state->thirdPersonFOVControl)
					return &node->local.translate.z;
			}
		}
		return nullptr;
	}
}

namespace Camera
{
	bool Core::IsModified(bool a_userChangesOnly) const
	{
		// clang-format off
		return std::abs(_camOffset.x) > 0.01f || std::abs(_camOffset.y) > 0.01f || std::abs(_camOffset.z) > 0.01f ||
		       std::abs(_camRotZ) > 0.001f    || std::abs(_camRotX) > 0.001f    || std::abs(_camRoll) > 0.001f    ||
		       std::abs(_fovOffset - _startFovOffset) > 0.01f || (a_userChangesOnly && _keepView ? _framedBeforeKeep : _isFramed) != _startedFramed;  // only a change from how it began counts
		// clang-format on
	}

	bool Core::GetCurrentFov(float& a_horizontal, float& a_vertical)
	{
		auto worldCam = RE::Main::WorldRootCamera();
		if (!worldCam)
			return false;

		const auto& frustum = worldCam->GetRuntimeData2().viewFrustum;
		if (frustum.fTop <= 0.0f || frustum.fRight <= 0.0f)
			return false;

		a_vertical   = FovFromTanHalf(frustum.fTop);
		a_horizontal = FovFromTanHalf(frustum.fRight);
		return true;
	}

	float Core::GetScreenFov()
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		return camera ? camera->GetRuntimeData2().worldFOV + WorldFovModifier() : 0.0f;
	}

	float Core::GetFovScale() const
	{
		if (_baseFov <= 0.0f)
			return 1.0f;

		// Visible width grows with tan(fov / 2), so scale by that
		return FovScale(_baseFov, _baseFov + _fovOffset);
	}

	float Core::GetDistanceScale()
	{
		// Scales with the distance to the pivot, so speeds feel the same at any range. Without a pivot, they stay as set
		if (_cameraDistance <= 0.0f)
			return 1.0f;

		return std::clamp(_cameraDistance / REFERENCE_DISTANCE, 0.1f, 25.0f);
	}

	Core::SpeedScales Core::GetSpeedScales()
	{
		SpeedScales scales;

		// Pan faster when zoomed out / wide FOV so the subject crosses the screen at a consistent rate
		scales.pan = std::clamp(GetDistanceScale() * GetFovScale(), 0.1f, 25.0f);

		// Zoom by distance only, so each step feels the same at any range
		scales.zoom = GetDistanceScale();

		// Orbit & pitch only follow FOV, as the same angle swings much further across the screen when it's narrow
		scales.rot = GetFovScale();

		return scales;
	}

	void Core::UpdateKbmAcceleration(bool a_isTranslating, float a_interval)
	{
		// Panning speeds up the longer it's held
		if (a_isTranslating) {
			_kbmAcceleration = std::min(_kbmAcceleration + ACCEL_RATE * a_interval, ACCEL_MAX);
		} else {
			_kbmAcceleration = 1.0f;
		}
	}

	void Core::UpdateZoomAcceleration(float a_interval)
	{
		// So does zooming, if the session asks for it
		if (_zoomAccelEnabled && _isZooming) {
			_zoomAcceleration = std::min(_zoomAcceleration + ACCEL_RATE * a_interval, ACCEL_MAX);
		} else {
			_zoomAcceleration = 1.0f;
		}
		_isZooming = false;
	}

	// Only for the player's own controls. A client's moves already go the way it wants
	float Core::Tilt(const Config& a_settings) { return a_settings.invertTilt ? -1.0f : 1.0f; }
	float Core::Orbit(const Config& a_settings) { return a_settings.invertOrbit ? -1.0f : 1.0f; }

	void Core::Move(const FUCK::CameraMoveEx& a_move, const Config& a_settings, bool a_isGamepad, float a_mult, float a_interval)
	{
		a_interval = std::min(a_interval, 0.1f);

		if (!a_isGamepad) {
			UpdateKbmAcceleration(a_move.panX != 0.0f || a_move.panZ != 0.0f, a_interval);
		}

		SpeedScales scale = GetSpeedScales();
		float       step  = a_mult * a_interval;

		float panSpeed   = (a_isGamepad ? a_settings.gpPanSpeed : a_settings.kbmPanSpeed * _kbmAcceleration) * scale.pan * step;
		float zoomSpeed  = (a_isGamepad ? a_settings.gpZoomSpeed : a_settings.kbmZoomFovSpeed) * scale.zoom * _zoomAcceleration * step;
		float orbitSpeed = (a_isGamepad ? a_settings.gpRotSpeed : a_settings.kbmRotSpeed) * scale.rot * step;
		float rollSpeed  = (a_isGamepad ? a_settings.gpRollSpeed : a_settings.kbmRollSpeed) * step;
		float fovSpeed   = (a_isGamepad ? a_settings.gpFovSpeed : a_settings.kbmZoomFovSpeed) * step;

		// clang-format off
		_targetCamOffset.x += a_move.panX  * panSpeed;
		_targetCamOffset.z += a_move.panZ  * panSpeed;
		_targetCamRotZ     += a_move.orbit * orbitSpeed;
		_targetCamRotX     += a_move.pitch * orbitSpeed;
		_targetCamRoll     += a_move.roll  * rollSpeed;
		_targetFovOffset   += a_move.fov   * fovSpeed;
		// clang-format on

		Zoom(a_move.zoom * zoomSpeed, false);

		_isZooming |= a_move.zoom != 0.0f;
		if (a_move.pitch != 0.0f)
			ClampPitch();
	}

	void Core::Update(const FUCK::CameraControlState& a_state, const Config& a_settings, float a_interval)
	{
		a_interval = std::min(a_interval, 0.1f);

		if (_framingSettleFrames > 0) {
			--_framingSettleFrames;
			_hasFraming = false;
		}

		UpdateFramingBlend(a_interval);
		FollowFramedPose(a_interval);
		{
			constexpr float HEAD_FOLLOW_SPEED = 6.0f;
			const auto      followTo          = _hasFraming ? HeadFollow(_host.GetAnchor().value_or(_originalTranslate)) : RE::NiPoint3{};
			_headFollow                       = _headFollow + (followTo - _headFollow) * SmoothFactor(HEAD_FOLLOW_SPEED, a_interval);
		}
		if (!_framingHeld && !_keepView && _heldRotateEase < 1.0f)
			_heldRotateEase = std::min(1.0f, _heldRotateEase + a_interval / FRAMING_HELD_TURN_TIME);

		_sinceZoomIn += a_interval;
		_focusBlend = std::lerp(_focusBlend, _focusDepth > 0.0f ? 1.0f : 0.0f, SmoothFactor(FOCUS_BLEND_SPEED, a_interval));
		if (_focusBlend < EPSILON)
			_focusBlend = 0.0f;

		if (!a_state.inputAllowed) {
			ClearInputState();
		} else {
			HandleControls(a_state, a_settings, a_interval);
		}

		UpdateZoomAcceleration(a_interval);
		UpdateCinematic(a_settings.cinematic, a_interval);
		UpdatePartEase(a_interval);
		FollowHandover();
		ApplyFov();
	}

	// Fades out the starting view as the framing comes in. Eased separately, the offsets finish first and the camera stops partway
	void Core::FollowHandover()
	{
		if (!_handover)
			return;

		const float keep = 1.0f - _framingBlend;
		_camOffset       = _handover->offset * keep;
		_camRotZ         = _handover->rotZ * keep;
		_camRotX         = _handover->rotX * keep;
		_camRoll         = _handover->roll * keep;
		_fovOffset       = std::lerp(_handover->fov, _targetFovOffset, _framingBlend);

		if (!_isFramed || _framingProgress >= 1.0f)
			_handover.reset();
	}

	Core::FrameInput Core::GatherInput(const FUCK::CameraControlState& a_state) const
	{
		FrameInput in;

		// clang-format off
		in.isGamepad       = FUCK::GetInputDevice() == FUCK::InputDevice::kGamepad;
		in.mouseLocked     = a_state.mouseLocked;

		in.ctrlDown        = FUCK::IsModifierPressed(FUCK::Modifier::kCtrl);
		in.shiftDown       = FUCK::IsModifierPressed(FUCK::Modifier::kShift);
		in.altDown         = FUCK::IsModifierPressed(FUCK::Modifier::kAlt);

		in.lbDown          = FUCK::IsInputDown(Keys::kGP_LB);
		in.rbDown          = Manager::GetSingleton()->ButtonDown(Keys::kGP_RB);

		in.mmbDown         = Manager::GetSingleton()->ButtonDown(Keys::kMouse_Middle);
		in.rmbDown         = Manager::GetSingleton()->ButtonDown(Keys::kMouse_Right);

		in.isPopupOpen     = FUCK::IsPopupOpen(nullptr, FUCK::PopupFlags::kAnyPopup);

		in.isUIHovered     = a_state.uiShown && (FUCK::IsWindowHovered(1) || FUCK::IsAnyItemHovered());
		in.isItemActive    = a_state.uiShown && FUCK::IsAnyItemActive();

		bool disableGP     = in.isGamepad && a_state.gamepadBlocked;
		bool isGlobalMouse = in.mmbDown && !in.isItemActive && !in.mouseLocked && !in.isUIHovered;

		in.isGlobalKBM     = (in.ctrlDown || _noModifier) && !in.isItemActive;
		in.isGlobalGP      = in.rbDown && !in.isItemActive && !disableGP;
		in.isCameraMode    = in.isGlobalKBM || in.isGlobalGP || isGlobalMouse;
		// clang-format on

		return in;
	}

	void Core::HandleControls(const FUCK::CameraControlState& a_state, const Config& a_settings, float a_interval)
	{
		FrameInput in = GatherInput(a_state);
		in.mouseDelta = std::exchange(_pendingDrag, ImVec2(0.0f, 0.0f));

		// Drags the input hook holds the cursor still for
		const bool mouseFree = !in.isUIHovered && !in.isPopupOpen && !in.mouseLocked;
		_isDragging          = mouseFree && ((in.mmbDown && a_state.cameraMoves && in.isCameraMode) || (in.rmbDown && _turningEnabled));

		if (HandleResetGesture(in, a_interval))
			return;

		// Drop scrolls outside camera mode, so they don't zoom later once Ctrl is pressed
		if (!a_state.cameraMoves || !in.isCameraMode) {
			_pendingScroll = 0.0f;
		} else {
			in.scale = GetSpeedScales();

			HandleMouse(in, a_settings, a_interval);
			if (_keyboardEnabled)
				HandleKeyboard(in, a_settings, a_interval);
			HandleGamepad(in, a_settings, a_interval);

			ClampPitch();
		}

		HandleSubjectRotation(in, a_settings, a_interval);
	}

	bool Core::HandleResetGesture(const FrameInput& a_in, float a_interval)
	{
		// Double middle click to reset. Not over UI, and not if the mouse moved too far
		const ImVec2 delta = a_in.mouseDelta;
		_sinceMiddleClick += a_interval;
		_middleClickTravel += std::abs(delta.x) + std::abs(delta.y);

		const bool middlePressed = a_in.mmbDown && !_wasMiddleDown;
		_wasMiddleDown           = a_in.mmbDown;

		bool reset = false;
		if (middlePressed && !a_in.isUIHovered && !a_in.isPopupOpen && !a_in.mouseLocked) {
			reset              = _sinceMiddleClick < DOUBLE_CLICK_TIME && _middleClickTravel < DOUBLE_CLICK_TRAVEL;
			_sinceMiddleClick  = reset ? DOUBLE_CLICK_TIME : 0.0f;  // so a third click doesn't reset again
			_middleClickTravel = 0.0f;
		}

		// RB + R3. RB already blocks the game's input, so the menu won't see the click
		const bool r3Down = FUCK::IsInputDown(Keys::kGP_R3);
		if (r3Down && !_wasR3Down && a_in.isGlobalGP)
			reset = true;
		_wasR3Down = r3Down;

		if (reset)
			ResetMoves();
		return reset;
	}

	void Core::ResetMoves()
	{
		_handover.reset();

		// Back to how the session began
		if (_isFramed != _startedFramed)
			SetBodyFraming(_startedFramed, _framingRect, _framingMargin);

		_targetCamOffset  = { 0.0f, 0.0f, 0.0f };
		_targetCamRotZ    = 0.0f;
		_targetCamRotX    = 0.0f;
		_targetCamRoll    = 0.0f;
		_targetFovOffset  = _startFovOffset;
		_pendingScroll    = 0.0f;
		_smoothScrollZoom = 0.0f;
		_smoothScrollFov  = 0.0f;
		ClearFocus();

		_host.ResetSubject();
	}

	void Core::ClampPitch()
	{
		// Pitch offsets add to the base camera's pitch, so limit the total. Stops short of straight up or down to prevent gimbal flips
		float basePitch = 0.0f;

		RE::NiPoint3  baseTranslate;
		RE::NiMatrix3 baseRotate;
		if (_host.GetBasePose(baseTranslate, baseRotate)) {
			basePitch = std::asin(std::clamp(-ForwardAxis(baseRotate).z, -1.0f, 1.0f));
		}

		_targetCamRotX = std::clamp(_targetCamRotX, basePitch - PITCH_CLAMP_LIMIT, basePitch + PITCH_CLAMP_LIMIT);
	}

	void Core::UpdateFramingBlend(float a_interval)
	{
		// Ends on exactly 0 or 1, so a leftover fraction can't keep the camera updating
		float step       = a_interval / FRAMING_DURATION;
		_framingProgress = std::clamp(_framingProgress + (_isFramed ? step : -step), 0.0f, 1.0f);
		_framingBlend    = _framingProgress * _framingProgress * (3.0f - 2.0f * _framingProgress);
	}

	void Core::ClearInputState()
	{
		// Drop anything queued up so it doesn't fire the moment the lock lifts
		_pendingScroll    = 0.0f;
		_smoothScrollZoom = 0.0f;
		_smoothScrollFov  = 0.0f;
		_kbmAcceleration  = 1.0f;
		_zoomAcceleration = 1.0f;
		_isZooming        = false;
		_wasMouseSubjRot  = false;
		_turnSpeed        = 0.0f;
		_turnCoast        = 0.0f;
		_pendingDrag      = ImVec2(0.0f, 0.0f);
		_isDragging       = false;

		// Wait for X/Y to be released, so buttons pressed while locked don't turn the subject afterwards
		_lockoutGPSubjRot = true;
	}

	void Core::HandleMouse(const FrameInput& a_in, const Config& a_settings, float a_interval)
	{
		if ((a_in.ctrlDown || _noModifier) && !a_in.isUIHovered && !a_in.isPopupOpen) {
			if (_pendingScroll != 0.0f && !_host.IsScrollBlocked()) {
				float amount = _pendingScroll * (a_settings.kbmZoomFovSpeed * MOUSE_WHEEL_MULT);
				if (a_in.shiftDown) {
					// FOV (Ctrl + Shift + Scroll)
					_smoothScrollFov += amount;
				} else {
					// Zoom (Ctrl + Scroll)
					_smoothScrollZoom += amount * a_in.scale.zoom;
				}
			}
		}
		_pendingScroll = 0.0f;

		float scrollFactor = SmoothFactor(SCROLL_SMOOTH_SPEED, a_interval);
		Zoom(DrainSmoothed(_smoothScrollZoom, scrollFactor, EPSILON), true);
		_targetFovOffset -= DrainSmoothed(_smoothScrollFov, scrollFactor, EPSILON);

		if (!a_in.mmbDown || a_in.isUIHovered || a_in.isPopupOpen || a_in.mouseLocked)
			return;

		ImVec2 mouseDelta = a_in.mouseDelta;
		float  mult       = MOUSE_MOVE_MULT;

		if (a_in.ctrlDown && a_in.shiftDown) {
			// Roll (Middle + Ctrl + Shift)
			_targetCamRoll += mouseDelta.x * a_settings.kbmRollSpeed * mult;
		} else if (a_in.ctrlDown) {
			// Pitch (Middle + Ctrl)
			_targetCamRotX += Tilt(a_settings) * mouseDelta.y * a_settings.kbmRotSpeed * mult * a_in.scale.rot;
		} else if (a_in.rmbDown) {
			// Orbit (Middle + Right)
			_targetCamRotZ += Orbit(a_settings) * mouseDelta.x * a_settings.kbmRotSpeed * mult * a_in.scale.rot;
		} else {
			// Pan (Middle)
			_targetCamOffset.x -= mouseDelta.x * a_settings.kbmPanSpeed * mult * a_in.scale.pan;
			_targetCamOffset.z += mouseDelta.y * a_settings.kbmPanSpeed * mult * a_in.scale.pan;
		}
	}

	void Core::HandleKeyboard(const FrameInput& a_in, const Config& a_settings, float a_interval)
	{
		if (!a_in.isGlobalKBM)
			return;

		UpdateKbmAcceleration(FUCK::IsInputDown(Keys::kKB_W) || FUCK::IsInputDown(Keys::kKB_S) ||
								  FUCK::IsInputDown(Keys::kKB_A) || FUCK::IsInputDown(Keys::kKB_D),
			a_interval);

		// clang-format off
		float speed     = a_settings.kbmPanSpeed     * _kbmAcceleration * a_in.scale.pan * a_interval;
		float rotSpeed  = a_settings.kbmRotSpeed     * a_in.scale.rot * a_interval;
		float rollSpeed = a_settings.kbmRollSpeed    * a_interval;
		float fovSpeed  = a_settings.kbmZoomFovSpeed * a_interval;
		// clang-format on
		float zoomSpeed = fovSpeed * a_in.scale.zoom * _zoomAcceleration;

		float ws = InputAxis(Keys::kKB_W, Keys::kKB_S);
		float da = InputAxis(Keys::kKB_D, Keys::kKB_A);
		float eq = InputAxis(Keys::kKB_E, Keys::kKB_Q);
		float rf = InputAxis(Keys::kKB_R, Keys::kKB_F);

		if (a_in.shiftDown) {
			// Secondary (Ctrl + Shift): Zoom, FOV, Roll & Pitch
			Zoom(ws * zoomSpeed, false);
			_isZooming |= ws != 0.0f;
			_targetFovOffset += da * fovSpeed;
			_targetCamRoll += eq * rollSpeed;
			_targetCamRotX += Tilt(a_settings) * rf * rotSpeed;
		} else {
			// Primary (Ctrl): Pan, Orbit & Pitch
			_targetCamOffset.z += ws * speed;
			_targetCamOffset.x += da * speed;
			_targetCamRotZ += Orbit(a_settings) * eq * rotSpeed;
			_targetCamRotX += Tilt(a_settings) * rf * rotSpeed;
		}
	}

	void Core::HandleGamepad(const FrameInput& a_in, const Config& a_settings, float a_interval)
	{
		if (!a_in.isGlobalGP)
			return;

		// clang-format off
		float panSpeed  = a_settings.gpPanSpeed  * a_in.scale.pan * a_interval;
		float zoomSpeed = a_settings.gpZoomSpeed * a_in.scale.zoom * _zoomAcceleration * a_interval;
		float rotSpeed  = a_settings.gpRotSpeed  * a_in.scale.rot * a_interval;
		float rollSpeed = a_settings.gpRollSpeed * a_interval;
		float fovSpeed  = a_settings.gpFovSpeed  * a_interval;
		// clang-format on

		// Thumbsticks & triggers (RB held)
		auto axis = [&](std::uint32_t a_key) {
			return ApplyDeadzone(FUCK::GetAnalogInput(a_key), a_settings.gpDeadzone);
		};

		float leftX  = axis(Keys::kGP_LSX);
		float leftY  = axis(Keys::kGP_LSY);
		float rightX = axis(Keys::kGP_RSX);
		float rightY = axis(Keys::kGP_RSY);
		float lt     = axis(Keys::kGP_LT);
		float rt     = axis(Keys::kGP_RT);

		_targetCamOffset.z += leftY * panSpeed;
		_targetCamOffset.x += leftX * panSpeed;
		_targetFovOffset += (rt - lt) * fovSpeed;

		if (a_in.lbDown) {
			// LB + RB: Roll & Pitch
			_targetCamRoll += rightX * rollSpeed;
			_targetCamRotX -= Tilt(a_settings) * rightY * rotSpeed;
		} else {
			// RB: Orbit & Zoom
			_targetCamRotZ -= Orbit(a_settings) * rightX * rotSpeed;
			Zoom(rightY * zoomSpeed, false);
			_isZooming |= rightY != 0.0f;
		}
	}

	void Core::HandleSubjectRotation(const FrameInput& a_in, const Config& a_settings, float a_interval)
	{
		if (!_turningEnabled) {
			_wasMouseSubjRot = false;
			_turnSpeed       = 0.0f;
			_turnCoast       = 0.0f;
			return;
		}

		// Right-drag, or RB + X/Y on gamepad
		bool gpY = FUCK::IsInputDown(Keys::kGP_Y);
		bool gpX = FUCK::IsInputDown(Keys::kGP_X);

		// Prevent input "bleed" when selecting UI items with the gamepad.
		if (a_in.isPopupOpen || a_in.isItemActive) {
			_lockoutGPSubjRot = true;
		} else if (!gpY && !gpX) {
			_lockoutGPSubjRot = false;
		}

		// Block mouse rotation over ImGui windows or client UI that owns the mouse
		bool allowMouseRot = a_in.rmbDown && !a_in.mmbDown && !a_in.isUIHovered && !a_in.isPopupOpen && !a_in.mouseLocked;
		bool allowGPRot    = a_in.rbDown && (gpY || gpX) && !_lockoutGPSubjRot;

		float rotAmount = 0.0f;

		// Any other input ends a coast
		const bool released = _wasMouseSubjRot && !allowMouseRot && !a_in.rmbDown;
		if (allowMouseRot || allowGPRot || a_in.mmbDown || FUCK::IsInputDown(Keys::kMouse_Left))
			_turnCoast = 0.0f;

		if (allowMouseRot) {
			if (_wasMouseSubjRot) {  // Ignore the very first frame to prevent delta spikes
				constexpr float MOUSE_TURN_SPEED = 0.005f;  // radians per pixel
				rotAmount                        = a_in.mouseDelta.x * MOUSE_TURN_SPEED;
			}
			// Tracks the last moments of the drag, so slowing to a stop before release doesn't coast
			if (a_interval > 0.0f)
				_turnSpeed = std::lerp(_turnSpeed, rotAmount / a_interval, SmoothFactor(TURN_SPEED_RATE, a_interval));
		} else if (allowGPRot) {
			constexpr float GAMEPAD_TURN_SPEED = 3.0f;  // radians per second
			if (gpY)
				rotAmount -= GAMEPAD_TURN_SPEED * a_interval;
			if (gpX)
				rotAmount += GAMEPAD_TURN_SPEED * a_interval;
		}

		if (released)
			_turnCoast = _turnSpeed;
		if (!allowMouseRot)
			_turnSpeed = 0.0f;

		// Only eases after release, the drag itself stays 1:1
		if (_turnCoast != 0.0f) {
			rotAmount = _turnCoast * a_interval;
			_turnCoast *= std::exp(-a_interval / TURN_COAST_TIME);
			if (std::abs(_turnCoast) < TURN_COAST_MIN)
				_turnCoast = 0.0f;
		}

		_wasMouseSubjRot = allowMouseRot;

		if (rotAmount != 0.0f) {
			_host.RotateSubject(a_settings.invertTurn ? -rotAmount : rotAmount);
			FollowTurnedPart();
		}
	}

	// Moves the camera with a framed part as the subject turns, so it stays framed
	void Core::FollowTurnedPart()
	{
		if (!_hasFraming || _framingHeld || !_host.FramesPart())
			return;

		BodyPoints body;
		if (!_host.GetBodyPoints(body))
			return;

		// Ignore height, as that's only breathing and would jump when a turn starts
		const auto   anchor  = _host.GetAnchor().value_or(_originalTranslate);
		RE::NiPoint3 moved   = body.centre - anchor - _framingPivotDeltaTo;
		moved.z              = 0.0f;
		_framingPivotDeltaTo = _framingPivotDeltaTo + moved;
		_framingPivotDelta   = _framingPivotDelta + moved;
		_framingCamDeltaTo   = _framingCamDeltaTo + moved;
		_framingCamDelta     = _framingCamDelta + moved;
		_easeFromPivot       = _easeFromPivot + moved;
		_easeFromCam         = _easeFromCam + moved;
	}

	void Core::UpdateCinematic(bool a_enabled, float a_interval)
	{
		if (!a_enabled) {
			_camOffset = _targetCamOffset;
			_camRotZ   = _targetCamRotZ;
			_camRotX   = _targetCamRotX;
			_camRoll   = _targetCamRoll;
			_fovOffset = _targetFovOffset;
			return;
		}

		float t = SmoothFactor(CINEMATIC_SPEED, a_interval);
		// clang-format off
		_camOffset.x = std::lerp(_camOffset.x, _targetCamOffset.x, t);
		_camOffset.y = std::lerp(_camOffset.y, _targetCamOffset.y, t);
		_camOffset.z = std::lerp(_camOffset.z, _targetCamOffset.z, t);
		_camRotZ     = std::lerp(_camRotZ,     _targetCamRotZ,     t);
		_camRotX     = std::lerp(_camRotX,     _targetCamRotX,     t);
		_camRoll     = std::lerp(_camRoll,     _targetCamRoll,     t);
		_fovOffset   = std::lerp(_fovOffset,   _targetFovOffset,   t);
		// clang-format on
	}

	void Core::ApplyFov(float a_change)
	{
		auto camera = RE::PlayerCamera::GetSingleton();
		if (!camera)
			return;

		CaptureBaseFov();

		// Wait for the framing to be measured, which can take a few frames as a menu opens. Narrowing the FOV before then would flash a
		// close-up of whatever's in front of the camera
		if (_isFramed && !_hasFraming && !(_keepViewPending && _hasLastOut))
			return;

		// Cancels out other mods changing worldFOV mid-session, e.g. a conversation camera's zoom
		if (_baseFov != 0.0f) {
			const float drift = (_baseFov - _baseModifier) - camera->GetRuntimeData2().worldFOV;
			SetFovModifier(_fovOffset + a_change + drift);
			_appliedFovOffset = _fovOffset + a_change;
		}
	}

	void Core::SetFovModifier(float a_offset)
	{
		WorldFovModifier() = _baseModifier + a_offset;
		// The camera changed mid-session (e.g. a script going to first person), so use the new one's control and restore the old one
		const auto z = FovControlZ();
		if (z != _fovControl) {
			if (_fovControl)
				*_fovControl = _baseControlZ;
			_fovControl   = z;
			_baseControlZ = z ? *z : 0.0f;
		}
		if (z)
			*z = _baseControlZ + a_offset;
	}

	void Core::CaptureBaseFov()
	{
		// Grab the player's FOV on the first frame (restored on reset), so the view matches vanilla until it's adjusted
		if (_baseFov != 0.0f)
			return;

		if (auto camera = RE::PlayerCamera::GetSingleton()) {
			const auto z  = FovControlZ();
			_fovControl   = z;
			_baseControlZ = z ? *z : 0.0f;
			_baseModifier = WorldFovModifier();
			_baseFov      = camera->GetRuntimeData2().worldFOV + _baseModifier;
		}
	}

	// kFollowPose: reframes a body that stands up, sits, or kneels, easing over
	void Core::FollowFramedPose(float a_interval)
	{
		if (!_isFramed || !_hasFraming)
			return;

		// While held, an ease that's already begun still finishes. A subject pose easing isn't a change of the body's own, so skip it
		const bool easing = _host.IsPoseEasing();
		if (std::exchange(_poseEasing, easing) && !easing)
			_poseLanded = true;
		BodyPoints body;
		bool       measured = !_framingHeld && !easing && _host.GetBodyPoints(body);

		// A kept view only moves when told to (Reframe)
		if (_keepView)
			measured = false;

		// Wait for a changed pose to hold still, so an equip or draw is framed where it ends
		if (_followPose && measured) {
			const float height = body.top.GetDistance(body.bottom);
			const bool  still  = std::abs(height - _poseHeight) <= _poseHeight * FRAMING_POSE_STILL;
			_poseHeight        = height;
			_poseStillFor      = still ? _poseStillFor + a_interval : 0.0f;

			// How fast the body's middle is moving, to tell when to stop following. Relative to their facing, so turning doesn't count
			const auto  centre = ToFacing(body.centre - _host.GetAnchor().value_or(_originalTranslate), _host.GetFacing());
			const float speed  = a_interval > 0.0f ? centre.GetDistance(_poseCentreLast) / a_interval : 0.0f;
			_poseCentreLast    = centre;

			// The framing was already set for this pose when it began, so take it as is
			if (std::exchange(_poseLanded, false)) {
				_framingHeight = height;
				_framingCentre = centre;
			}

			// Unarmed poses are framed as they play, e.g. kneeling at a chest
			const bool  armed = _framingArmed || _host.HasWeaponOut();
			const bool  swap  = _framingArmed && height < _framingHeight;
			const float hold  = _host.FramesPart() ? FRAMING_PART_HOLD : !armed ? 0.0f :
			                                                         swap       ? FRAMING_POSE_HOLD_SMALLER :
			                                                                      FRAMING_POSE_HOLD;

			// Changed height, or moved away from where they stand. Relative to their facing, so turning on the spot doesn't count
			const bool resized = std::abs(height - _framingHeight) > _framingHeight * FRAMING_POSE_CHANGE;
			const auto drift   = centre - _framingCentre;
			const bool shifted = !_host.FramesPart() && std::hypot(drift.x, drift.y) > _framingHeight * FRAMING_POSE_SHIFT;
			// The middle rose or sank, e.g. standing out of a weapon's crouch to hold a spell in both hands. Rising reframes right away, as the
			// head's leaving the frame. Sinking while armed waits longer, as equipping makes them stand for a moment
			const bool  risen    = !_host.FramesPart() && std::abs(drift.z) > _framingHeight * FRAMING_POSE_RISE;
			const float riseHold = armed && drift.z < 0.0f ? FRAMING_POSE_HOLD_SMALLER : hold;
			if (!_poseFollowing && ((_poseStillFor >= hold && (resized || shifted)) || (_poseStillFor >= riseHold && risen))) {
				_poseFollowing = true;
				_poseRestFor   = 0.0f;
			}

			// Once started, reframe every frame until they're at rest, so the camera moves smoothly instead of in steps
			if (_poseFollowing) {
				UpdateFraming(_host.GetPivot().value_or(_originalTranslate), true);
				const bool resting = still && speed <= _framingHeight * FRAMING_POSE_RESTING;
				_poseRestFor       = resting ? _poseRestFor + a_interval : 0.0f;
				if (_poseRestFor >= FRAMING_POSE_SETTLE)
					_poseFollowing = false;
			}
		}

		// Reframe a part that settled somewhere else (a weapon drawn to the hand), so the orbit pivots around the right spot
		if (measured && _host.FramesPart()) {
			const auto offset = body.centre - _host.GetAnchor().value_or(_originalTranslate);
			const bool still  = offset.GetDistance(_partLast) <= FRAMING_PART_STILL;
			_partLast         = offset;
			_partStillFor     = still ? _partStillFor + a_interval : 0.0f;
			if (_followPose && _partStillFor >= FRAMING_PART_HOLD && offset.GetDistance(_framingPivotDeltaTo) > FRAMING_PART_SETTLE)
				UpdateFraming(_host.GetPivot().value_or(_originalTranslate), true);
		}

		// Follow a framed part as it moves around a turning subject, e.g. a hand. Parts near their axis, like the head, only follow up
		// and down. Waits until they've turned, so idle sway doesn't drag a close-up
		const auto facing = _host.GetFacing();
		const bool turned = facing && _framingFacing &&
		                    std::abs(std::remainder(*facing - *_framingFacing, 2.0f * std::numbers::pi_v<float>)) > FRAMING_PART_TURN;
		// Only at rest, as swapping an item shows the real one for a frame
		if (measured && turned && _host.FramesPart() && _partStillFor >= FRAMING_PART_HOLD) {
			const auto   anchor = _host.GetAnchor().value_or(_originalTranslate);
			const auto   offset = body.centre - anchor;
			RE::NiPoint3 moved  = offset - _framingPivotDeltaTo;
			if (std::hypot(offset.x, offset.y) < FRAMING_PART_AXIS)
				moved.x = moved.y = 0.0f;
			if (moved.Length() > FRAMING_PART_MOVE) {
				UpdateFraming(_host.GetPivot().value_or(_originalTranslate), true);
			}
		}

		// Reframe a pair as they move closer or apart
		if (measured && body.pair && std::abs(body.sideA.GetDistance(body.sideB) - _framingSpread) > _framingSpread * FRAMING_PAIR_CHANGE) {
			UpdateFraming(_host.GetPivot().value_or(_originalTranslate), true);
		}

		const float t      = SmoothFactor(FRAMING_FOLLOW_SPEED, a_interval);
		_framingCamDelta   = _framingCamDelta + (_framingCamDeltaTo - _framingCamDelta) * t;
		_framingPivotDelta = _framingPivotDelta + (_framingPivotDeltaTo - _framingPivotDelta) * t;
		_framingDistance   = std::lerp(_framingDistance, _framingDistanceTo, t);
	}

	// Eases the framing and moves together. At their own speeds, the orbit lands before the camera does
	void Core::EasePartChange()
	{
		if (!_hasFraming || _framingProgress < 1.0f)
			return;

		// Take the orbit the short way round
		_camRotZ = _targetCamRotZ - std::remainder(_targetCamRotZ - _camRotZ, 6.2831853f);

		_partEase         = 0.0f;
		_easeFromCam      = _framingCamDelta;
		_easeFromPivot    = _framingPivotDelta;
		_easeFromDistance = _framingDistance;
		_easeFromOffset   = _camOffset;
		_easeFromRotZ     = _camRotZ;
		_easeFromRotX     = _camRotX;
		_easeFromRoll     = _camRoll;
	}

	void Core::UpdatePartEase(float a_interval)
	{
		if (_partEase >= 1.0f)
			return;

		_partEase          = std::min(_partEase + a_interval / FRAMING_DURATION, 1.0f);
		const float s      = _partEase * _partEase * (3.0f - 2.0f * _partEase);
		_framingCamDelta   = _easeFromCam + (_framingCamDeltaTo - _easeFromCam) * s;
		_framingPivotDelta = _easeFromPivot + (_framingPivotDeltaTo - _easeFromPivot) * s;
		_framingDistance   = std::lerp(_easeFromDistance, _framingDistanceTo, s);
		_camOffset         = _easeFromOffset + (_targetCamOffset - _easeFromOffset) * s;
		_camRotZ           = std::lerp(_easeFromRotZ, _targetCamRotZ, s);
		_camRotX           = std::lerp(_easeFromRotX, _targetCamRotX, s);
		_camRoll           = std::lerp(_easeFromRoll, _targetCamRoll, s);
	}

	// What a framed body orbits and zooms on: the head, or the middle of a framed part or pair
	RE::NiPoint3 Core::FramedPivot(const BodyPoints& a_body)
	{
		if (PivotsOnHead(a_body.pair)) {
			if (const auto head = _host.GetFocusPoint(FocusPoint::kHead))
				return *head;
		}
		return a_body.centre;
	}

	bool Core::PivotsOnHead(bool a_pair) const
	{
		return !a_pair && !_host.FramesPart();
	}

	// Framing holds the head where it was measured, so a wide shot doesn't sway. Up close it would drift out of frame, so follow the
	// live head more as the camera zooms in. Undoes any turning first, so only the head's own movement is followed
	RE::NiPoint3 Core::HeadFollow(const RE::NiPoint3& a_anchor) const
	{
		constexpr float HEAD_FOLLOW_FULL = 0.5f;  // how zoomed in before the head's fully followed, as a share

		if (!PivotsOnHead(_framingSpread > 0.0f) || _framingDistance <= EPSILON)
			return {};
		const auto head = _host.GetFocusPoint(FocusPoint::kHead);
		if (!head)
			return {};

		const float in = std::clamp(_camOffset.y / (_framingDistance * HEAD_FOLLOW_FULL), 0.0f, 1.0f);
		const float w  = in * in * (3.0f - 2.0f * in);
		auto        at = *head - a_anchor;
		if (const auto facing = _host.GetFacing(); facing && _framingFacing)
			at = ToFacing(ToFacing(at, *facing), -*_framingFacing);
		return (at - _framingPivotDelta) * w;
	}

	void Core::UpdateFraming(const RE::NiPoint3& a_pivot, bool a_ease)
	{
		// Bail if anything isn't ready yet. It's tried again next frame
		auto worldCam = RE::Main::WorldRootCamera();
		if (!worldCam)
			return;

		const auto& frustum = worldCam->GetRuntimeData2().viewFrustum;
		if (frustum.fTop <= 0.01f || frustum.fRight <= 0.01f)
			return;

		BodyPoints body;
		if (!_host.GetBodyPoints(body))
			return;

		// Measured at the starting FOV, so changing the FOV zooms instead of moving the camera to compensate, which could push it through
		// walls. The frustum still has the last drawn FOV, so correct for that
		const float drawnFov = s_drawnFov > 0.0f ? s_drawnFov : _baseFov + _appliedFovOffset;
		const float lens     = _baseFov > 0.0f ? FovScale(drawnFov, _baseFov + _startFovOffset) : 1.0f;

		auto framing = FrameFullBody(body, _originalRotate, frustum.fTop * lens, frustum.fRight * lens, _framingMargin, _framingRect);
		if (!framing)
			return;

		float pivotDepth = (a_pivot - _originalTranslate).Dot(ForwardAxis(_originalRotate));

		// Relative to where the subject stands, so idles and the game's camera can't drag it around
		const auto anchor      = _host.GetAnchor().value_or(_originalTranslate);
		const auto framedPivot = FramedPivot(body);
		_framingCamDeltaTo     = framing->camPos - anchor;
		// Start from the current view, so turning framing on doesn't move the camera
		if (_keepView) {
			if (std::exchange(_keepViewPending, false) && _hasLastOut) {
				// Changing the orbit pivot mustn't move the camera
				const auto adjust = [&](const RE::NiPoint3& a_pivotWas, const RE::NiPoint3& a_cameraWas) {
					const auto orbited = OrbitAroundZ(a_pivotWas, a_cameraWas, _camRotZ);
					const auto base    = OrbitAroundZ(framedPivot + _headFollow, orbited, -_camRotZ);
					return base - (anchor + _framingCamDeltaTo + _headFollow);
				};
				_framingAdjust = adjust(_lastOutPivot, _lastOutTranslate);
				if (_framingAdjust.Length() > FRAMING_KEEP_VIEW_MAX) {
					// Keep the base camera's view if it's close enough. The moves still ease away, or a zoom would carry on past the subject
					_framingAdjust = adjust(a_pivot, _originalTranslate);
					if (_framingAdjust.Length() > FRAMING_KEEP_VIEW_MAX)
						_framingAdjust = {};
					_targetCamOffset = { 0.0f, 0.0f, 0.0f };
					_targetCamRotX   = 0.0f;
					if (a_ease)
						EasePartChange();
				} else {
					// Already on the old view. Blending in from the base would show its tab reset
					_framingProgress = _framingBlend = 1.0f;
					_framedOver                      = false;
					a_ease                           = false;
				}
			}
			_framingCamDeltaTo = _framingCamDeltaTo + _framingAdjust;
		}
		_framingPivotDeltaTo = framedPivot - anchor;
		_framingCentre       = ToFacing(body.centre - anchor, _host.GetFacing());
		_framingFacing       = _host.GetFacing();
		_framingDistanceTo   = std::max(framing->depth - pivotDepth, 0.0f);
		_framingHeight       = body.top.GetDistance(body.bottom);  // along the body, so it works lying down too
		_framingArmed        = _host.HasWeaponOut();
		_framingSpread       = body.pair ? body.sideA.GetDistance(body.sideB) : 0.0f;

		// A hand, foot, or held item is thin seen from the front, so orbit once to its side. Skipped if it's too close to their axis to have one
		if (_sideViewPending && _host.FramesPart()) {
			_sideViewPending = false;
			const float latX = _framingPivotDeltaTo.x;
			const float latY = _framingPivotDeltaTo.y;
			const float camX = _framingCamDeltaTo.x - _framingPivotDeltaTo.x;
			const float camY = _framingCamDeltaTo.y - _framingPivotDeltaTo.y;
			if (latX * latX + latY * latY > SIDE_VIEW_MIN_REACH * SIDE_VIEW_MIN_REACH && camX * camX + camY * camY > 1.0f) {
				_targetCamRotZ = std::remainder(std::atan2(latY, latX) - std::atan2(camY, camX), 6.2831853f);
			}
		}

		// Framed something else (a face, then the body) before the last framing eased out, so move over from the current view instead of jumping
		if (std::exchange(_framedOver, false) && _framingCamDelta.GetDistance(_framingCamDeltaTo) > FRAMING_PART_MOVE) {
			const auto shown = [&](const RE::NiPoint3& a_unframed, const RE::NiPoint3& a_framed) {
				return a_unframed + (a_framed - a_unframed) * _framingBlend;
			};
			_framingCamDelta   = shown(_originalTranslate - anchor, _framingCamDelta);
			_framingPivotDelta = shown(a_pivot - anchor, _framingPivotDelta);
			_framingProgress = _framingBlend = 1.0f;
			_hasFraming                      = true;
			a_ease                           = true;
			EasePartChange();
		}

		if (!a_ease || !_hasFraming) {
			_framingCamDelta   = _framingCamDeltaTo;
			_framingPivotDelta = _framingPivotDeltaTo;
			_framingDistance   = _framingDistanceTo;
		}
		_hasFraming = true;
	}

	bool Core::Compose(const RE::NiPoint3& a_baseTranslate, const RE::NiMatrix3& a_baseRotate, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate)
	{
		a_outTranslate = a_baseTranslate;
		a_outRotate    = a_baseRotate;

		if (!HasAnyCamera()) {
			_originalRotate   = a_baseRotate;
			_lastOutTranslate = a_baseTranslate;
			_lastOutPivot     = a_baseTranslate;
			_hasLastOut       = true;
			return false;
		}

		_originalTranslate = a_baseTranslate;
		_originalRotate    = HeldRotate(a_baseRotate);

		const auto   hostPivot = _host.GetPivot();
		RE::NiPoint3 pivot     = hostPivot.value_or(_originalTranslate);

		if (_isFramed && !_hasFraming) {
			UpdateFraming(pivot);
		}

		RE::NiPoint3 camBase;
		GetFramedBase(_originalTranslate, hostPivot, pivot, camBase);
		// Before the orbit and moves, so a kept view starts from here
		_lastOutTranslate = camBase;
		_lastOutPivot     = pivot;
		_hasLastOut       = true;

		RE::NiPoint3  orbitedTranslate = OrbitAroundZ(pivot, camBase, _camRotZ);
		RE::NiMatrix3 orbitedRotate    = MakeYaw(_camRotZ) * _originalRotate;
		RE::NiMatrix3 pitchMat         = MakePitch(_camRotX);
		RE::NiMatrix3 rollMat          = MakeRoll(_camRoll);

		RE::NiPoint3 finalOffset = orbitedRotate * (pitchMat * _camOffset);
		a_outTranslate           = orbitedTranslate + finalOffset;
		a_outRotate              = orbitedRotate * pitchMat * rollMat;
		KeepOutOfHead(a_outTranslate, a_outRotate);
		_cameraDistance = hostPivot ? a_outTranslate.GetDistance(pivot) : 0.0f;

		// zoomToFocus: speeds go by the distance to the focus point while zoomed in on it
		if (hostPivot && _focus && _focusBlend > 0.0f) {
			if (const auto focus = _host.GetFocusPoint(*_focus))
				_cameraDistance = std::lerp(_cameraDistance, a_outTranslate.GetDistance(*focus), _focusBlend);
		}
		return true;
	}

	// The pivot and camera before the offsets, with framing blended in
	void Core::GetFramedBase(const RE::NiPoint3& a_baseTranslate, const std::optional<RE::NiPoint3>& a_hostPivot, RE::NiPoint3& a_pivot, RE::NiPoint3& a_camBase) const
	{
		a_pivot   = a_hostPivot.value_or(a_baseTranslate);
		a_camBase = a_baseTranslate;
		if (_isFramed && _keepViewPending && _hasLastOut) {
			a_pivot   = _lastOutPivot;
			a_camBase = _lastOutTranslate;
		} else if (_hasFraming && _framingBlend > 0.0f) {
			const auto   anchor    = _host.GetAnchor().value_or(a_baseTranslate);
			const auto&  follow    = _headFollow;
			RE::NiPoint3 bodyPivot = anchor + _framingPivotDelta + follow;
			a_pivot                = a_pivot + (bodyPivot - a_pivot) * _framingBlend;
			a_camBase              = a_baseTranslate + (anchor + _framingCamDelta + follow - a_baseTranslate) * _framingBlend;
		}
	}

	// Where the camera is heading: what Compose() gives once the offsets land
	bool Core::GetTargetView(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate, RE::NiPoint3* a_subject)
	{
		RE::NiPoint3  baseTranslate;
		RE::NiMatrix3 baseRotate;
		if (!_host.GetBasePose(baseTranslate, baseRotate))
			return false;

		RE::NiPoint3 pivot;
		RE::NiPoint3 camBase;
		GetFramedBase(baseTranslate, _host.GetPivot(), pivot, camBase);

		a_rotate    = MakeYaw(_targetCamRotZ) * baseRotate * MakePitch(_targetCamRotX);
		a_translate = OrbitAroundZ(pivot, camBase, _targetCamRotZ) + a_rotate * _targetCamOffset;
		if (a_subject)
			*a_subject = pivot;
		return true;
	}

	// zoomToFocus: the point on the subject closest to the cursor, or to the middle of the screen
	std::optional<FocusPoint> Core::PickFocus(const RE::NiPoint3& a_translate, const RE::NiMatrix3& a_rotate, bool a_atCursor)
	{
		// The aim as a slope: how far across and up for each unit ahead
		float aimX = 0.0f;
		float aimZ = 0.0f;
		if (a_atCursor) {
			const auto   worldCam = RE::Main::WorldRootCamera();
			const ImVec2 size     = FUCK::GetDisplaySize();
			const ImVec2 mouse    = FUCK::GetMousePos();
			if (worldCam && size.x > 0.0f && size.y > 0.0f && mouse.x >= 0.0f && mouse.y >= 0.0f && mouse.x <= size.x && mouse.y <= size.y) {
				const auto& frustum = worldCam->GetRuntimeData2().viewFrustum;
				aimX                = (mouse.x / size.x * 2.0f - 1.0f) * frustum.fRight;
				aimZ                = (1.0f - mouse.y / size.y * 2.0f) * frustum.fTop;
			}
		}

		const RE::NiMatrix3       toView = Transposed(a_rotate);
		std::optional<FocusPoint> best;
		float                     bestMiss = 0.0f;
		for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(FocusPoint::kTotal); ++i) {
			const auto point    = static_cast<FocusPoint>(i);
			const auto position = _host.GetFocusPoint(point);
			if (!position)
				continue;

			const RE::NiPoint3 local = toView * (*position - a_translate);
			if (local.y < FOCUS_MIN_DEPTH)
				continue;

			const float missX = local.x / local.y - aimX;
			const float missZ = local.z / local.y - aimZ;
			const float miss  = missX * missX + missZ * missZ;
			if (!best || miss < bestMiss) {
				best     = point;
				bestMiss = miss;
			}
		}

		// Not aimed near them, e.g. over a menu's list, so use the head
		const auto  worldCam = RE::Main::WorldRootCamera();
		const float within   = worldCam ? FOCUS_NEAR * worldCam->GetRuntimeData2().viewFrustum.fTop : 0.0f;
		if (best && within > 0.0f && bestMiss > within * within) {
			if (const auto head = _host.GetFocusPoint(FocusPoint::kHead); head && (toView * (*head - a_translate)).y >= FOCUS_MIN_DEPTH)
				best = FocusPoint::kHead;
		}
		return best;
	}

	// Positive zooms in, towards the subject, as framing can put them off centre. With zoomToFocus, zooming in also shifts the
	// camera to centre the focus point, and zooming out undoes that
	void Core::Zoom(float a_amount, bool a_atCursor)
	{
		if (a_amount == 0.0f)
			return;

		// From where the camera's heading, not where it is
		RE::NiPoint3  translate;
		RE::NiMatrix3 rotate;
		RE::NiPoint3  subject;
		const bool    hasView = GetTargetView(translate, rotate, &subject);

		// Stop at the head, so scrolling against it doesn't bank up zoom to scroll back out of
		if (a_amount > 0.0f && hasView) {
			const auto head = _host.GetFocusPoint(FocusPoint::kHead);
			if (const float clearance = HeadClearance(); head && clearance > 0.0f) {
				a_amount = std::min(a_amount, translate.GetDistance(*head) - clearance);
				if (a_amount <= 0.0f)
					return;
			}
		}

		// Where the subject is on screen, as a slope
		float aimX = 0.0f;
		float aimZ = 0.0f;
		if (hasView) {
			const RE::NiPoint3 local = Transposed(rotate) * (subject - translate);
			if (local.y >= FOCUS_MIN_DEPTH) {
				aimX = local.x / local.y;
				aimZ = local.z / local.y;
			}
		}
		const auto alongAim = [&](float a_step) {
			_targetCamOffset.x += aimX * a_step;
			_targetCamOffset.y += a_step;
			_targetCamOffset.z += aimZ * a_step;
		};

		// Framed, zooming in centres the pivot in the framing area. Otherwise a whole body's head would stay near the top
		float      goalX    = aimX;
		float      goalZ    = aimZ;
		const auto worldCam = RE::Main::WorldRootCamera();
		const bool toGoal   = _host.FramesPart() && hasView && _isFramed && _hasFraming && !_keepView && worldCam;
		if (toGoal) {
			const auto& frustum = worldCam->GetRuntimeData2().viewFrustum;
			goalX               = _framingRect.centreX * frustum.fRight;
			goalZ               = _framingRect.centreY * frustum.fTop;
		}

		if (_host.FramesPart() && !toGoal) {
			ClearFocus();
			alongAim(a_amount);
			return;
		}

		if (a_amount < 0.0f) {
			if (_focusDepth <= 0.0f) {
				alongAim(a_amount);
				return;
			}

			_targetCamOffset.y += a_amount;
			const float share = std::min(-a_amount / _focusDepth, 1.0f);
			const float backX = _focusShiftX * share;
			const float backZ = _focusShiftZ * share;
			_targetCamOffset.x -= backX;
			_targetCamOffset.z -= backZ;
			_focusShiftX -= backX;
			_focusShiftZ -= backZ;
			_focusDepth = share >= 1.0f ? 0.0f : _focusDepth + a_amount;
			return;
		}

		if (!hasView) {
			_targetCamOffset.y += a_amount;
			return;
		}

		std::optional<RE::NiPoint3> position = subject;
		if (!toGoal) {
			if (!_focus || _sinceZoomIn > FOCUS_HOLD)
				_focus = PickFocus(translate, rotate * MakeRoll(_targetCamRoll), a_atCursor);
			_sinceZoomIn = 0.0f;
			position     = _focus ? _host.GetFocusPoint(*_focus) : std::nullopt;
			goalX        = aimX;
			goalZ        = aimZ;
		}
		const RE::NiPoint3 local = position ? Transposed(rotate) * (*position - translate) : RE::NiPoint3{};
		if (!position || local.y < FOCUS_MIN_DEPTH) {
			alongAim(a_amount);
			return;
		}

		// After this step, the point is at the subject's spot on screen, plus whatever's left of its offset
		const float depth  = local.y - a_amount;
		const float left   = std::max(depth / local.y, 0.0f);
		const float keep   = left * left;
		const float shiftX = local.x - (goalX * depth + (local.x - goalX * local.y) * keep);
		const float shiftZ = local.z - (goalZ * depth + (local.z - goalZ * local.y) * keep);
		_targetCamOffset.y += a_amount;
		_targetCamOffset.x += shiftX;
		_targetCamOffset.z += shiftZ;
		_focusShiftX += shiftX;
		_focusShiftZ += shiftZ;
		_focusDepth += a_amount;
	}

	// How close the camera can get before the near plane cuts into the head
	float Core::HeadClearance()
	{
		constexpr float HEAD_CLEARANCE_MARGIN = 2.0f;

		const float radius   = _host.GetHeadRadius();
		const auto  worldCam = RE::Main::WorldRootCamera();
		if (radius <= 0.0f || !worldCam)
			return 0.0f;
		return radius + worldCam->GetRuntimeData2().viewFrustum.fNear + HEAD_CLEARANCE_MARGIN;
	}

	// Pushed straight out from the head, whichever move got it there
	void Core::KeepOutOfHead(RE::NiPoint3& a_translate, const RE::NiMatrix3& a_rotate)
	{
		const auto  head      = _host.GetFocusPoint(FocusPoint::kHead);
		const float clearance = HeadClearance();
		if (!head || clearance <= 0.0f)
			return;

		RE::NiPoint3 away = a_translate - *head;
		float        dist = away.Length();
		if (dist >= clearance)
			return;
		if (dist < EPSILON) {
			away = ForwardAxis(a_rotate) * -1.0f;
			dist = 1.0f;
		}
		a_translate = *head + away * (clearance / dist);
	}

	void Core::ClearFocus()
	{
		_focus.reset();
		_focusDepth  = 0.0f;
		_focusShiftX = 0.0f;
		_focusShiftZ = 0.0f;
		_focusBlend  = 0.0f;
	}

	void Core::SetBodyFraming(bool a_framed, const FUCK::CameraScreenRect& a_rect, float a_margin)
	{
		if (a_margin <= 0.0f) {
			a_margin = FRAMING_MARGIN;
		}

		if (a_framed == _isFramed) {
			// Already framed, so ease to the new area and keep the offsets, e.g. when a menu's layout changes
			bool changed = a_rect.centreX != _framingRect.centreX || a_rect.centreY != _framingRect.centreY ||
			               a_rect.halfHeight != _framingRect.halfHeight || a_margin != _framingMargin;
			if (_isFramed && changed) {
				_framingRect   = a_rect;
				_framingMargin = a_margin;
				// While held, it's picked up on release
				if (_hasFraming && !_framingHeld)
					UpdateFraming(_host.GetPivot().value_or(_originalTranslate), true);
			}
			return;
		}

		_isFramed         = a_framed;
		_smoothScrollZoom = 0.0f;
		ClearFocus();

		// Framing eases out the player's moves, and turning it off eases back to them. The orbit stays, so the camera doesn't swing around
		if (_isFramed) {
			_framingRect   = a_rect;
			_framingMargin = a_margin;
			_framedOver    = _hasFraming && _framingBlend > 0.0f;
			_hasFraming    = false;

			_unframedOffset = _targetCamOffset;
			_unframedRotX   = _targetCamRotX;
			// Easing the moves away would move a kept view
			if (!_keepView) {
				_targetCamOffset = { 0.0f, 0.0f, 0.0f };
				_targetCamRotX   = 0.0f;
			}
		} else {
			_targetCamOffset = _unframedOffset;
			_targetCamRotX   = _unframedRotX;
		}
	}

	bool Core::GetBodyFraming(FUCK::CameraScreenRect& a_rect, float& a_margin) const
	{
		if (!_isFramed)
			return false;

		a_rect   = _framingRect;
		a_margin = _framingMargin;
		return true;
	}

	Offsets Core::GetTargetOffsets() const
	{
		Offsets offsets;
		offsets.translate = _targetCamOffset;
		offsets.orbit     = _targetCamRotZ;
		offsets.pitch     = _targetCamRotX;
		offsets.roll      = _targetCamRoll;
		offsets.fov       = _baseFov != 0.0f ? _baseFov + _targetFovOffset : 0.0f;
		return offsets;
	}

	void Core::SetStartFov(float a_fov)
	{
		CaptureBaseFov();
		if (_baseFov != 0.0f) {
			_startFovOffset  = a_fov > 0.0f ? a_fov - _baseFov : 0.0f;  // 0 for the player's
			_targetFovOffset = _startFovOffset;
		}
	}

	void Core::SetTargetOffsets(const Offsets& a_offsets)
	{
		_targetCamOffset = a_offsets.translate;
		_targetCamRotZ   = a_offsets.orbit;
		_targetCamRotX   = a_offsets.pitch;
		_targetCamRoll   = a_offsets.roll;

		CaptureBaseFov();
		if (a_offsets.fov > 0.0f && _baseFov != 0.0f) {
			_targetFovOffset = a_offsets.fov - _baseFov;
		}

		// Drop scroll still easing in, so it can't push past the preset
		_smoothScrollZoom = 0.0f;
		_smoothScrollFov  = 0.0f;
		ClearFocus();
	}

	void Core::Reset()
	{
		if (_baseFov != 0.0f)
			SetFovModifier(0.0f);

		ClearMotion();
		_baseFov = 0.0f;
	}

	void Core::SnapTo(float a_roll, float a_fov)
	{
		float fovOffset = _fovOffset;
		ClearMotion();

		_camRoll       = a_roll;
		_targetCamRoll = a_roll;

		// No FOV given, so keep the current one
		CaptureBaseFov();
		if (a_fov > 0.0f && _baseFov != 0.0f) {
			fovOffset = a_fov - _baseFov;
		}
		_fovOffset       = fovOffset;
		_targetFovOffset = fovOffset;
	}

	void Core::SolvePose(const RE::NiPoint3& a_baseTranslate, const RE::NiMatrix3& a_baseRotate, const RE::NiPoint3& a_translate, const RE::NiMatrix3& a_rotate, float a_fov, bool a_easeToStart)
	{
		// Reset() should still go back to how the session began, not to this pose
		const float startFovOffset = _startFovOffset;
		const bool  startedFramed  = _startedFramed;
		ClearMotion();
		_startFovOffset = startFovOffset;
		_startedFramed  = startedFramed;
		_isFramed       = false;
		_hasFraming     = false;

		// Orbit the base until its right axis is square to the pose's forward. Two angles work, so use the one facing the pose's way
		const RE::NiPoint3 right   = RightAxis(a_baseRotate);
		const RE::NiPoint3 forward = ForwardAxis(a_rotate);
		const float        along   = right.x * forward.x + right.y * forward.y;
		const float        across  = right.x * forward.y - right.y * forward.x;
		const float        length  = std::sqrt(along * along + across * across);

		float orbit = _camRotZ;
		if (length > EPSILON) {
			const float turn   = std::atan2(across, along);
			const float spread = std::acos(std::clamp(-right.z * forward.z / length, -1.0f, 1.0f));
			const auto  facing = [&](float a_orbit) {
				const auto ahead = ForwardAxis(MakeYaw(a_orbit) * a_baseRotate);
				return ahead.x * forward.x + ahead.y * forward.y;
			};
			orbit = facing(turn + spread) >= facing(turn - spread) ? turn + spread : turn - spread;
		}

		const RE::NiMatrix3 turned = MakeYaw(orbit) * a_baseRotate;
		const RE::NiMatrix3 local  = Transposed(turned) * a_rotate;
		const float         pitch  = std::atan2(local.entry[2][1], local.entry[1][1]);
		const float         roll   = std::atan2(-local.entry[0][2], local.entry[0][0]);

		const RE::NiPoint3 pivot   = _host.GetPivot().value_or(a_baseTranslate);
		const RE::NiPoint3 orbited = OrbitAroundZ(pivot, a_baseTranslate, orbit);

		_targetCamRotZ   = orbit;
		_targetCamRotX   = pitch;
		_targetCamRoll   = roll;
		_targetCamOffset = Transposed(MakePitch(pitch)) * (Transposed(turned) * (a_translate - orbited));

		// No FOV given, so keep the current one
		CaptureBaseFov();
		if (a_fov > 0.0f && _baseFov != 0.0f)
			_targetFovOffset = a_fov - _baseFov;

		Land();

		if (!a_easeToStart)
			return;

		// Starts at the pose, then eases to the session's starting FOV and framing (FollowHandover). Without framing, it stays at the
		// pose. The framing comes from the base camera, so turning it off goes back there and not to the pose
		_targetFovOffset = _startFovOffset;
		if (_startedFramed) {
			_handover        = Handover{ _camOffset, _camRotZ, _camRotX, _camRoll, _fovOffset };
			_targetCamOffset = { 0.0f, 0.0f, 0.0f };
			_targetCamRotZ   = 0.0f;
			_targetCamRotX   = 0.0f;
			_targetCamRoll   = 0.0f;
			SetBodyFraming(true, _framingRect, _framingMargin);
			// Settle() and Land() finished the framing, so start it over from the pose
			_framingProgress = _framingBlend = 0.0f;
		}
	}

	void Core::Settle()
	{
		Land();
		_startedFramed = _isFramed;

		// Recalculated over the next few frames while the subject's pose catches up, e.g. after turning to face the camera
		_framingSettleFrames = _isFramed ? FRAMING_SETTLE_FRAMES : 0;
	}

	void Core::Land()
	{
		_camOffset = _targetCamOffset;
		_camRotZ   = _targetCamRotZ;
		_camRotX   = _targetCamRotX;
		_camRoll   = _targetCamRoll;
		_fovOffset = _targetFovOffset;

		_framingProgress = _isFramed ? 1.0f : 0.0f;
		_framingBlend    = _framingProgress;
		_framedOver      = false;
	}

	// Like ResetMoves(), but keeps the framing and the subject. Framing is measured from the session's own view, so a new part
	// only lands in place once the moves are gone
	void Core::ClearMovesForFraming()
	{
		_targetCamOffset  = { 0.0f, 0.0f, 0.0f };
		_targetCamRotZ    = 0.0f;
		_targetCamRotX    = 0.0f;
		_targetCamRoll    = 0.0f;
		_targetFovOffset  = _startFovOffset;
		_pendingScroll    = 0.0f;
		_smoothScrollZoom = 0.0f;
		_smoothScrollFov  = 0.0f;
	}

	void Core::Reframe(bool a_instant)
	{
		if (!_isFramed)
			return;

		// Instant is measured next update, eased is measured now. While held, it waits, so several changes become one move
		if (a_instant) {
			_hasFraming = false;
		} else if (!_framingHeld) {
			UpdateFraming(_host.GetPivot().value_or(_originalTranslate), true);
		}
	}

	void Core::KeepView(bool a_keep)
	{
		if (a_keep == _keepView)
			return;
		if (a_keep)
			_framedBeforeKeep = _isFramed;
		_keepView        = a_keep;
		_keepViewPending = a_keep;
		_framingAdjust   = {};
		// Hold the base camera's turn while the view's kept
		if (a_keep && !_framingHeld) {
			_hasHeldRotate = _hasLastOut;
			_headFollow    = {};
			if (_hasHeldRotate)
				_heldRotate = _originalRotate;
		} else if (!a_keep && !_framingHeld) {
			_heldRotateEase = 0.0f;
			// Still framed, so ease to the new framing
			if (_isFramed)
				EasePartChange();
		}
	}

	void Core::HoldFraming(bool a_held)
	{
		if (a_held == _framingHeld)
			return;
		_framingHeld = a_held;
		// A kept view already holds its turn
		if (a_held) {
			if (!_keepView)
				_hasHeldRotate = false;
		} else {
			if (!_keepView)
				_heldRotateEase = 0.0f;
			Reframe(false);
		}
	}

	// Holds the base camera's turn while the framing or view is held, as RaceMenu re-aims its camera when it rebuilds the subject
	RE::NiMatrix3 Core::HeldRotate(const RE::NiMatrix3& a_baseRotate)
	{
		if (_framingHeld || _keepView) {
			if (!_hasHeldRotate) {
				_heldRotate    = a_baseRotate;
				_hasHeldRotate = true;
			}
			return _heldRotate;
		}
		if (!_hasHeldRotate || _heldRotateEase >= 1.0f) {
			_hasHeldRotate = false;
			return a_baseRotate;
		}

		// Blends the axes and squares them up again, which is fine for small turns
		const float  t       = _heldRotateEase * _heldRotateEase * (3.0f - 2.0f * _heldRotateEase);
		const auto   blend   = [&](const RE::NiPoint3& a_from, const RE::NiPoint3& a_to) { return a_from + (a_to - a_from) * t; };
		RE::NiPoint3 forward = blend(ForwardAxis(_heldRotate), ForwardAxis(a_baseRotate));
		RE::NiPoint3 right   = blend(RightAxis(_heldRotate), RightAxis(a_baseRotate));
		forward.Unitize();
		right = right - forward * right.Dot(forward);
		right.Unitize();
		const RE::NiPoint3 up = right.Cross(forward);

		RE::NiMatrix3 out;
		const auto    set = [&](int a_column, const RE::NiPoint3& a_axis) {
			out.entry[0][a_column] = a_axis.x;
			out.entry[1][a_column] = a_axis.y;
			out.entry[2][a_column] = a_axis.z;
		};
		set(0, right);
		set(1, forward);
		set(2, up);
		return out;
	}

	void Core::Pause()
	{
		if (_baseFov != 0.0f)
			SetFovModifier(0.0f);

		ClearInputState();
	}

	void Core::ClearMotion()
	{
		// clang-format off
		_camOffset           = { 0.0f, 0.0f, 0.0f };
		_camRotZ             = 0.0f;
		_camRotX             = 0.0f;
		_camRoll             = 0.0f;
		_fovOffset           = 0.0f;
		_targetCamOffset     = { 0.0f, 0.0f, 0.0f };
		_targetCamRotZ       = 0.0f;
		_targetCamRotX       = 0.0f;
		_targetCamRoll       = 0.0f;
		_targetFovOffset     = 0.0f;
		_startFovOffset      = 0.0f;
		_appliedFovOffset    = 0.0f;
		_unframedOffset      = { 0.0f, 0.0f, 0.0f };
		_unframedRotX        = 0.0f;
		_isFramed            = false;
		_startedFramed       = false;
		_framingProgress     = 0.0f;
		_framingBlend        = 0.0f;
		_framingDistance     = 0.0f;
		_partEase            = 1.0f;
		_handover.reset();
		_hasFraming          = false;
		_framedOver          = false;
		_smoothScrollZoom    = 0.0f;
		_smoothScrollFov     = 0.0f;
		// clang-format on
		ClearFocus();
	}
}
