#include "System/Obstructions.h"

// Hiding and finding references are based on Menu Studio's declutter, thank you to its author
namespace
{
	// clang-format off
	// Timing
	constexpr float CHECK_INTERVAL =  0.1f;   // seconds between checks
	constexpr float HOLD_MARGIN    = 20.0f;   // how much further out of the way something has to be to come back, so it doesn't flicker
	constexpr float LINGER         =  0.25f;  // seconds it has to be out of the way first
	constexpr float SETTLE         =  2.0f;   // seconds after the camera or subject last moved that things can still come back
	constexpr int   OPENING_CHECKS =  6;      // checks on consecutive updates when a session starts, while the framing settles

	// The sight lines, from the camera to points across the body
	constexpr float CORRIDOR       =  25.0f;   // how close to a sight line counts as in the way
	constexpr float STOP_GAP       =  40.0f;   // how far in front of the body sight lines stop, so things beside or touching it stay
	constexpr float BODY_WIDTH     =  50.0f;   // how far sight lines spread to either side of the body
	constexpr float FRONT_GAP      =  60.0f;   // how much nearer than the body small things must be to count as in front
	constexpr float AT_BODY        =  30.0f;   // anything this close to the head, chest, pelvis, knees, or hands, and not in front of them, is something they're using (a chest, a bed), so it stays
	constexpr float REACH_PAD      = 128.0f;   // how far to search past the body

	// Sizes, by the largest extent in the world
	constexpr float FLOOR_ROOM     =  15.0f;   // anything that doesn't reach higher than this above the feet is floor, and stays
	constexpr float CLUTTER        =  40.0f;   // anything smaller is clutter: it goes with what it's on, but takes nothing with it
	constexpr float LARGEST        = 250.0f;   // boxes any bigger aren't accurate, so sight lines have to hit their collision instead
	constexpr float GROUP_LARGEST  = 600.0f;   // the biggest a group can get, so a whole run of walls doesn't disappear
	constexpr float TOUCH          =   4.0f;   // how close two boxes must be to count as touching
	constexpr float EFFECT_RADIUS  =  16.0f;   // effects without a size (e.g. a candle's flame) count as a sphere this big

	// Raycasts against collision, for anything bigger than LARGEST
	constexpr RE::COL_LAYER RAY_LAYER = RE::COL_LAYER::kLOS;  // walls, posts, beams, and anything else that blocks sight
	constexpr int           RAY_HITS  = 6;                    // the most things a sight line can go through
	constexpr float         RAY_STEP  = 1.0f;                 // how far to continue past each hit, so it doesn't hit the same face again

	// Anyone this close to the subject or their mount is being carried or riding with them, so they're never hidden
	constexpr float HELD_REACH  =  50.0f;
	constexpr float HELD_HEIGHT = 250.0f;
	// clang-format on

	constexpr float BIG = std::numeric_limits<float>::max();

	// ----- What's hidden -----

	const void* owner = nullptr;  // who's hiding things, a camera session's client or a plugin

	struct Hidden
	{
		RE::ObjectRefHandle           ref;
		RE::NiPointer<RE::NiAVObject> node;             // the hidden node, as a reference's 3D can be replaced in the meantime
		float                         clearFor = 0.0f;  // seconds it's been out of the way
	};
	std::vector<Hidden> hidden;

	// Candle flames are add-on nodes. One particle system draws every flame of the same kind, so hiding one hides them all
	struct HiddenFlame
	{
		RE::NiPointer<RE::NiAVObject> drawn;
		float                         clearFor = 0.0f;
	};
	std::vector<HiddenFlame> hiddenFlames;

	struct FlameCache
	{
		RE::NiPointer<RE::NiAVObject>               root;
		std::vector<RE::NiPointer<RE::BSValueNode>> spots;
	};
	std::unordered_map<RE::FormID, FlameCache> flameSpots;  // by FormID, updated if the 3D changes

	float sinceCheck = CHECK_INTERVAL;

	// Check every update at first, as the camera's still settling (see Core::Settle), and waiting would briefly show what's in the way
	int openingChecks = OPENING_CHECKS;

	// Once things settle, only the subject's animation changes what's in the way (an equip, a bend), which would keep hiding and showing the same
	// things. So nothing comes back until the camera or subject moves again
	struct LastSeen
	{
		RE::NiPoint3 eye;
		RE::NiPoint3 forward;
		RE::NiPoint3 feet;
		bool         known = false;
	};
	LastSeen lastSeen;
	float    sinceMoved = 0.0f;

	// Whether something's been out of the way long enough to come back
	bool Settled(float& clearFor, bool inTheWay, float elapsed)
	{
		clearFor = inTheWay ? 0.0f : clearFor + elapsed;
		return clearFor >= LINGER;
	}

	// ----- The camera and the body -----

	// The camera's position, axes, and how wide it sees (tangents of half the view)
	struct View
	{
		RE::NiPoint3 eye;
		RE::NiPoint3 forward;
		RE::NiPoint3 right;
		RE::NiPoint3 up;
		float        tanRight = 1.0f;
		float        tanTop   = 1.0f;

		float Depth(const RE::NiPoint3& p) const { return (p - eye).Dot(forward); }
	};

	std::optional<View> GetView()
	{
		auto* camera      = RE::PlayerCamera::GetSingleton();
		auto* root        = camera ? camera->cameraRoot.get() : nullptr;
		auto* worldCamera = RE::Main::WorldRootCamera();
		if (!root || !worldCamera) {
			return std::nullopt;
		}

		const auto& frustum = worldCamera->GetRuntimeData2().viewFrustum;
		if (frustum.fRight <= 0.0f || frustum.fTop <= 0.0f) {
			return std::nullopt;
		}

		// The camera looks down its own Y axis, with X to its right and Z up
		const auto& rotate = root->world.rotate;
		View        view;
		view.eye      = root->world.translate;
		view.right    = { rotate.entry[0][0], rotate.entry[1][0], rotate.entry[2][0] };
		view.forward  = { rotate.entry[0][1], rotate.entry[1][1], rotate.entry[2][1] };
		view.up       = { rotate.entry[0][2], rotate.entry[1][2], rotate.entry[2][2] };
		view.tanRight = frustum.fRight;
		view.tanTop   = frustum.fTop;
		return view;
	}

	// Where the body is, and where to aim the sight lines
	struct Body
	{
		std::vector<RE::NiPoint3> bones;    // head, chest, and pelvis, plus a horse's back
		std::vector<RE::NiPoint3> targets;  // where the sight lines go: across the body, and either side of it
		std::vector<RE::NiPoint3> reach;    // the bones, knees, and hands, for checking what they're using
		float                     nearDepth = 0.0f;
		float                     feetZ     = 0.0f;
	};

	std::optional<Body> GetBody(RE::Actor* subject, const View& view, bool upperBody)
	{
		auto* model  = subject ? subject->Get3D(false) : nullptr;
		auto* head   = model ? model->GetObjectByName("NPC Head [Head]") : nullptr;
		auto* chest  = model ? model->GetObjectByName("NPC Spine2 [Spn2]") : nullptr;
		auto* pelvis = model ? model->GetObjectByName("NPC Pelvis [Pelv]") : nullptr;
		if (!head || !chest || !pelvis) {
			return std::nullopt;
		}

		Body body;
		body.feetZ = subject->GetPosition().z;
		for (const auto* bone : { head, chest, pelvis }) {
			body.bones.push_back(bone->world.translate);
		}

		// Sight lines go from above the head down to the knees (or the chest, if framed from there), through the middle and either side
		const RE::NiPoint3 up{ 0.0f, 0.0f, 1.0f };
		const RE::NiPoint3 knees = pelvis->world.translate - up * ((pelvis->world.translate.z - body.feetZ) * 0.5f);
		const RE::NiPoint3 side  = view.right * BODY_WIDTH;
		body.reach               = body.bones;
		body.reach.push_back(knees);
		for (const char* hand : { "NPC L Hand [LHnd]", "NPC R Hand [RHnd]" }) {
			if (auto* node = model->GetObjectByName(hand)) {
				body.reach.push_back(node->world.translate);
			}
		}

		std::vector<RE::NiPoint3> points{ head->world.translate + up * 20.0f, head->world.translate, chest->world.translate };
		if (!upperBody) {
			points.push_back(pelvis->world.translate);
			points.push_back(knees);
		}
		for (const auto& point : points) {
			body.targets.push_back(point);
			body.targets.push_back(point + side);
			body.targets.push_back(point - side);
		}

		// A rider's horse is shown too, so use its feet as the floor, and add sight lines along its body unless it isn't framed. Not for dragons, as
		// they're far too big. headings run from +Y towards +X
		RE::NiPointer<RE::Actor> mount;
		const auto*              mountRace = subject->IsOnMount() && subject->GetMount(mount) && mount ? mount->GetRace() : nullptr;
		if (mountRace && mountRace->data.flags.none(RE::RACE_DATA::Flag::kFlies)) {
			const RE::NiPoint3 base = mount->GetPosition();
			body.feetZ              = base.z;
			if (!upperBody) {
				constexpr float    HORSE_REACH = 90.0f;
				const float        heading     = mount->GetAngleZ();
				const RE::NiPoint3 along{ std::sin(heading), std::cos(heading), 0.0f };
				for (const float reach : { -HORSE_REACH, 0.0f, HORSE_REACH }) {
					body.bones.push_back(base + along * reach + up * 110.0f);
					for (const float height : { 60.0f, 130.0f }) {
						body.targets.push_back(base + along * reach + up * height);
					}
				}
			}
		}

		body.nearDepth = BIG;
		for (const auto& bone : body.bones) {
			body.nearDepth = std::min(body.nearDepth, view.Depth(bone));
		}
		return body;
	}

	// A point on the sight line that stops before the body, so nothing level with it gets hit
	RE::NiPoint3 StopBefore(const View& view, const Body& body, const RE::NiPoint3& target)
	{
		const float depth = view.Depth(target);
		const float stop  = body.nearDepth - STOP_GAP;
		if (depth <= 0.0f || stop <= 0.0f) {
			return view.eye;
		}
		return view.eye + (target - view.eye) * std::min(1.0f, stop / depth);
	}

	// ----- The references round the body -----

	RE::TESObjectREFR* ToPointer(RE::TESObjectREFR* ref) { return ref; }
	RE::TESObjectREFR* ToPointer(RE::TESObjectREFR& ref) { return &ref; }

	// Every reference within radius of the origin, in the interior or any loaded exterior cells
	template <class Fn>
	void ForEachRefInRange(RE::TESObjectREFR& origin, float radius, Fn fn)
	{
		auto* tes = RE::TES::GetSingleton();
		if (!tes) {
			return;
		}

		tes->ForEachReferenceInRange(&origin, radius, [&](auto&& entry) {
			if (auto* ref = ToPointer(entry)) {
				fn(*ref);
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
	}

	// ----- Geometry -----

	bool Inside(const RE::NiPoint3& p, const RE::NiPoint3& min, const RE::NiPoint3& max)
	{
		return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z;
	}

	// Whether the line from a to b passes through the box, in the box's own space (a slab test)
	bool SegmentHitsBox(const RE::NiPoint3& a, const RE::NiPoint3& b, const RE::NiPoint3& min, const RE::NiPoint3& max)
	{
		float       enter = 0.0f;
		float       leave = 1.0f;
		const float from[3]{ a.x, a.y, a.z };
		const float delta[3]{ b.x - a.x, b.y - a.y, b.z - a.z };
		const float lo[3]{ min.x, min.y, min.z };
		const float hi[3]{ max.x, max.y, max.z };

		for (int axis = 0; axis < 3; ++axis) {
			if (std::abs(delta[axis]) < 1e-6f) {
				if (from[axis] < lo[axis] || from[axis] > hi[axis]) {
					return false;
				}
				continue;
			}

			float t0 = (lo[axis] - from[axis]) / delta[axis];
			float t1 = (hi[axis] - from[axis]) / delta[axis];
			if (t0 > t1) {
				std::swap(t0, t1);
			}
			enter = std::max(enter, t0);
			leave = std::min(leave, t1);
			if (enter > leave) {
				return false;
			}
		}

		return true;
	}

	// How far a point is from the line between a and b
	float DistanceToSegment(const RE::NiPoint3& p, const RE::NiPoint3& a, const RE::NiPoint3& b)
	{
		const RE::NiPoint3 ab       = b - a;
		const float        lengthSq = ab.Dot(ab);
		const float        t        = lengthSq > 0.0f ? std::clamp((p - a).Dot(ab) / lengthSq, 0.0f, 1.0f) : 0.0f;
		return p.GetDistance(a + ab * t);
	}

	// Whether any part of a box is on screen, from its corners (each bit of the index picks a side). Anything behind the camera only counts from
	// where it passes it, so overhead beams don't count
	bool OnScreen(const View& view, const std::array<RE::NiPoint3, 8>& corners)
	{
		constexpr float NEAR_PLANE = 1.0f;
		constexpr float EDGE       = 1.1f;  // go slightly past the edge, so things just off screen don't pop in as the camera moves

		std::array<float, 8> depths{};
		for (int i = 0; i < 8; ++i) {
			depths[i] = view.Depth(corners[i]);
		}

		bool       ahead   = false;
		float      left    = BIG;
		float      right   = -BIG;
		float      bottom  = BIG;
		float      top     = -BIG;
		const auto project = [&](const RE::NiPoint3& point, float depth) {
			const RE::NiPoint3 offset = point - view.eye;
			const float        x      = offset.Dot(view.right) / (depth * view.tanRight);
			const float        y      = offset.Dot(view.up) / (depth * view.tanTop);
			left                      = std::min(left, x);
			right                     = std::max(right, x);
			bottom                    = std::min(bottom, y);
			top                       = std::max(top, y);
			ahead                     = true;
		};

		for (int i = 0; i < 8; ++i) {
			if (depths[i] > NEAR_PLANE) {
				project(corners[i], depths[i]);
			}

			// Each edge once, cut off where it crosses in front of the camera
			for (int axis = 1; axis < 8; axis <<= 1) {
				const int j = i | axis;
				if ((i & axis) || (depths[i] > NEAR_PLANE) == (depths[j] > NEAR_PLANE)) {
					continue;
				}
				const float t = (NEAR_PLANE - depths[i]) / (depths[j] - depths[i]);
				project(corners[i] + (corners[j] - corners[i]) * t, NEAR_PLANE);
			}
		}

		return ahead && left < EDGE && right > -EDGE && bottom < EDGE && top > -EDGE;
	}

	// ----- A reference as a check sees it -----

	// A reference's bounds and test results for a check. Uses a box, or a sphere if it has no bounds (people, some paused effects)
	struct Measured
	{
		bool            isBox = false;
		RE::NiPoint3    min;  // the box
		RE::NiPoint3    max;
		RE::NiTransform toLocal;
		float           scale = 1.0f;
		RE::NiPoint3    center;  // the sphere
		float           radius = 0.0f;

		std::array<RE::NiPoint3, 8> corners{};  // the box's corners in the world, or the sphere's extremes
		float                       size       = 0.0f;                      // the largest extent in the world
		float                       nearDepth  = BIG;
		float                       farDepth   = -BIG;
		bool                        aboveFloor = false;
		bool                        onScreen   = false;
		bool                        holdsBody  = false;  // the body's inside it (a room, their seat), so it's never hidden
		bool                        atBody     = false;     // the body's using it (AT_BODY), so it stays
	};

	Measured Measure(const Measured& shape, const View& view, const Body& body)
	{
		Measured measured = shape;
		float    topZ     = -BIG;
		for (const auto& corner : measured.corners) {
			topZ               = std::max(topZ, corner.z);
			measured.nearDepth = std::min(measured.nearDepth, view.Depth(corner));
			measured.farDepth  = std::max(measured.farDepth, view.Depth(corner));
		}

		measured.aboveFloor = topZ >= body.feetZ + FLOOR_ROOM;
		measured.onScreen   = measured.aboveFloor && OnScreen(view, measured.corners);
		measured.holdsBody  = std::ranges::any_of(body.bones, [&](const RE::NiPoint3& bone) {
			return measured.isBox ? Inside(measured.toLocal * bone, measured.min, measured.max) : measured.center.GetDistance(bone) < measured.radius;
		});
		// distance from a point to the shape, in the world
		const auto distance = [&](const RE::NiPoint3& point) {
			if (!measured.isBox) {
				return point.GetDistance(measured.center) - measured.radius;
			}
			const RE::NiPoint3 local = measured.toLocal * point;
			const RE::NiPoint3 nearest{ std::clamp(local.x, measured.min.x, measured.max.x), std::clamp(local.y, measured.min.y, measured.max.y),
				std::clamp(local.z, measured.min.z, measured.max.z) };
			return local.GetDistance(nearest) * measured.scale;
		};
		measured.atBody = measured.farDepth >= body.nearDepth &&
		                  std::ranges::any_of(body.reach, [&](const RE::NiPoint3& point) { return distance(point) < AT_BODY; });
		return measured;
	}

	Measured SphereAt(const RE::NiPoint3& center, float radius)
	{
		Measured shape;
		shape.center = center;
		shape.radius = radius;
		for (int i = 0; i < 8; ++i) {
			shape.corners[i] = center + RE::NiPoint3{ (i & 1) ? radius : -radius, (i & 2) ? radius : -radius, (i & 4) ? radius : -radius };
		}
		shape.size = radius * 2.0f;
		return shape;
	}

	Measured ShapeOf(RE::TESObjectREFR& ref, RE::NiAVObject& root)
	{
		Measured shape;
		shape.min   = ref.GetBoundMin();
		shape.max   = ref.GetBoundMax();
		shape.isBox = shape.max.x - shape.min.x >= 1.0f || shape.max.y - shape.min.y >= 1.0f || shape.max.z - shape.min.z >= 1.0f;
		if (!shape.isBox) {
			const auto& sphere = root.worldBound;
			return sphere.radius > 0.0f ? SphereAt(sphere.center, sphere.radius) : SphereAt(root.world.translate, EFFECT_RADIUS);
		}

		// The bounds are in the reference's own space, so convert them to the world
		for (int i = 0; i < 8; ++i) {
			const RE::NiPoint3 corner{ (i & 1) ? shape.max.x : shape.min.x, (i & 2) ? shape.max.y : shape.min.y, (i & 4) ? shape.max.z : shape.min.z };
			shape.corners[i] = root.world * corner;
		}
		shape.toLocal             = root.world.Invert();
		shape.scale               = root.world.scale > 0.0f ? root.world.scale : 1.0f;
		const RE::NiPoint3 extent = (shape.max - shape.min) * shape.scale;
		shape.size                = std::max({ extent.x, extent.y, extent.z });
		return shape;
	}

	// Too big for its box to be accurate, so check its collision instead
	bool IsBig(const RE::TESObjectREFR& ref, const Measured& measured)
	{
		return measured.isBox && measured.size > LARGEST && ref.GetFormType() != RE::FormType::ActorCharacter;
	}

	// Whether something that isn't big should be hidden. It has to be on screen, above the floor, and either small and in front of the body, or
	// crossing a sight line. margin makes both easier for things already hidden, so they don't flicker
	bool IsInTheWay(const Measured& measured, const View& view, const Body& body, float margin)
	{
		if (!measured.onScreen) {
			return false;
		}
		if (measured.size <= LARGEST && measured.farDepth < body.nearDepth - FRONT_GAP + margin) {
			return true;
		}
		if (measured.holdsBody || measured.atBody) {
			return false;
		}

		const float corridor = CORRIDOR + margin;
		if (!measured.isBox) {
			return std::ranges::any_of(body.targets, [&](const RE::NiPoint3& target) {
				return DistanceToSegment(measured.center, view.eye, StopBefore(view, body, target)) < measured.radius + corridor;
			});
		}

		const RE::NiPoint3 widened  = RE::NiPoint3{ corridor, corridor, corridor } / measured.scale;
		const RE::NiPoint3 eyeLocal = measured.toLocal * view.eye;
		return std::ranges::any_of(body.targets, [&](const RE::NiPoint3& target) {
			return SegmentHitsBox(eyeLocal, measured.toLocal * StopBefore(view, body, target), measured.min - widened, measured.max + widened);
		});
	}

	// ----- The sight lines cast against collision -----

	// Every collision hit from a to b, nearest first, as references (nullptr for the ground)
	template <class Fn>
	void CastRay(RE::bhkWorld& world, RE::CFilter filter, const RE::NiPoint3& from, const RE::NiPoint3& to, Fn onHit)
	{
		auto* havok = world.GetWorld1();
		if (!havok) {
			return;
		}

		const float  scale = RE::bhkWorld::GetWorldScale();
		RE::NiPoint3 start = from;
		for (int i = 0; i < RAY_HITS; ++i) {
			const RE::NiPoint3 left   = to - start;
			const float        length = left.Length();
			if (length <= RAY_STEP) {
				return;
			}

			RE::hkpWorldRayCastInput input;
			input.from       = RE::hkVector4(start * scale);
			input.to         = RE::hkVector4(to * scale);
			input.filterInfo = filter;

			RE::hkpWorldRayCastOutput output;
			{
				RE::BSReadLockGuard lock(world.worldLock);
				havok->CastRay(input, output);
			}
			if (!output.HasHit()) {
				return;
			}

			onHit(output.rootCollidable ? RE::TESHavokUtilities::FindCollidableRef(*output.rootCollidable) : nullptr);
			start = start + left * output.hitFraction + left * (RAY_STEP / length);
		}
	}

	// What the sight lines hit in front of the body. wide goes HOLD_MARGIN further out, for things that are already hidden
	struct SightHits
	{
		Set<const RE::TESObjectREFR*>   hits;
		Set<const RE::TESObjectREFR*>   wide;
		std::vector<RE::TESObjectREFR*> all;  // both, without duplicates, for anything beyond the search radius
	};

	SightHits CastSightLines(RE::Actor* subject, const View& view, const Body& body)
	{
		SightHits sight;
		auto*     cell  = subject->GetParentCell();
		auto*     world = cell ? cell->GetbhkWorld() : nullptr;
		if (!world) {
			return sight;
		}

		RE::NiPoint3 center;
		for (const auto& target : body.targets) {
			center = center + target;
		}
		center = center / static_cast<float>(body.targets.size());

		// Use our own system group, so the rays aren't filtered out
		RE::CFilter filter{};
		filter.SetSystemGroup(RE::bhkCollisionFilter::GetSingleton()->GetNewSystemGroup());
		filter.SetCollisionLayer(RAY_LAYER);

		Set<const RE::TESObjectREFR*> either;
		const auto                    add = [&](Set<const RE::TESObjectREFR*>& found, RE::TESObjectREFR* ref) {
			if (ref && found.insert(ref).second && either.insert(ref).second) {
				sight.all.push_back(ref);
			}
		};

		for (const auto& target : body.targets) {
			CastRay(*world, filter, view.eye, StopBefore(view, body, target), [&](RE::TESObjectREFR* ref) { add(sight.hits, ref); });

			// Outwards from the body's middle, across the view
			RE::NiPoint3 out   = target - center;
			out                = out - view.forward * out.Dot(view.forward);
			const float length = out.Length();
			out                = length > 1.0f ? out / length : view.up;
			CastRay(*world, filter, view.eye, StopBefore(view, body, target + out * HOLD_MARGIN), [&](RE::TESObjectREFR* ref) { add(sight.wide, ref); });
		}
		return sight;
	}

	// ----- What goes with what's in the way -----

	// Counters and bars are often several pieces placed end to end, so hiding one would show its neighbours' open ends. Uses a box in the
	// piece's own space, widened by TOUCH
	struct Piece
	{
		RE::TESObjectREFR*          ref = nullptr;
		RE::NiTransform             toLocal;
		RE::NiPoint3                min;
		RE::NiPoint3                max;
		std::array<RE::NiPoint3, 8> corners{};
		float                       size         = 0.0f;
		bool                        inTheWay     = false;
		bool                        reachesFront = false;  // some of it's nearer the camera than the body
	};

	// Skips people, the floor, anything off screen or too big, and whatever the body's in
	std::optional<Piece> MakePiece(RE::TESObjectREFR& ref, const Measured& measured, bool inTheWay, const Body& body)
	{
		if (!measured.isBox || ref.GetFormType() == RE::FormType::ActorCharacter) {
			return std::nullopt;
		}
		if (!inTheWay && (measured.size > LARGEST || !measured.onScreen || measured.holdsBody || measured.atBody)) {
			return std::nullopt;
		}

		const RE::NiPoint3 widened = RE::NiPoint3{ TOUCH, TOUCH, TOUCH } / measured.scale;
		return Piece{ &ref, measured.toLocal, measured.min - widened, measured.max + widened, measured.corners, measured.size, inTheWay,
			measured.nearDepth < body.nearDepth };
	}

	// Whether either piece has a corner in the other's box
	bool Touches(const Piece& a, const Piece& b)
	{
		const auto reaches = [](const Piece& box, const Piece& other) {
			return std::ranges::any_of(other.corners, [&](const RE::NiPoint3& corner) { return Inside(box.toLocal * corner, box.min, box.max); });
		};
		return reaches(a, b) || reaches(b, a);
	}

	// A group's bounds in the world, to limit its size
	struct Bounds
	{
		RE::NiPoint3 low{ BIG, BIG, BIG };
		RE::NiPoint3 high{ -BIG, -BIG, -BIG };

		void Add(const std::array<RE::NiPoint3, 8>& corners)
		{
			for (const auto& corner : corners) {
				low  = { std::min(low.x, corner.x), std::min(low.y, corner.y), std::min(low.z, corner.z) };
				high = { std::max(high.x, corner.x), std::max(high.y, corner.y), std::max(high.z, corner.z) };
			}
		}

		float Size() const { return std::max({ high.x - low.x, high.y - low.y, high.z - low.z }); }
	};

	// Adds anything touching what's in the way to blocking: pieces that reach in front of the body, up to GROUP_LARGEST, and clutter on any of
	// them. Anything bigger than LARGEST only takes its clutter. They come back together too
	void JoinTouching(const std::vector<Piece>& pieces, std::vector<RE::TESObjectREFR*>& blocking)
	{
		std::vector<bool>        taken(pieces.size(), false);
		std::vector<std::size_t> group;
		for (std::size_t first = 0; first < pieces.size(); ++first) {
			if (!pieces[first].inTheWay || taken[first]) {
				continue;
			}

			taken[first] = true;
			group.assign(1, first);
			Bounds bounds;  // not counting clutter
			if (pieces[first].size >= CLUTTER && pieces[first].size <= LARGEST) {
				bounds.Add(pieces[first].corners);
			}

			for (std::size_t i = 0; i < group.size(); ++i) {
				const Piece& from = pieces[group[i]];
				if (from.size < CLUTTER) {
					continue;
				}

				for (std::size_t j = 0; j < pieces.size(); ++j) {
					const Piece& next = pieces[j];
					if (taken[j] || next.size > LARGEST || !Touches(from, next)) {
						continue;
					}

					if (next.size >= CLUTTER) {
						if (from.size > LARGEST || !next.reachesFront) {
							continue;
						}
						Bounds grown = bounds;
						grown.Add(next.corners);
						if (grown.Size() > GROUP_LARGEST) {
							continue;
						}
						bounds = grown;
					}

					taken[j] = true;
					group.push_back(j);
					if (!next.inTheWay) {
						blocking.push_back(next.ref);
					}
				}
			}
		}
	}

	// ----- Hiding -----

	RE::NiAVObject* RootOf(RE::TESObjectREFR& ref)
	{
		// The player's third-person 3D, as they can be in the way when a follower's shown
		return &ref == RE::PlayerCharacter::GetSingleton() ? ref.Get3D(false) : ref.Get3D();
	}

	// The particle system that draws a flame. Read by offset, as CommonLib's cross-version layout doesn't have it
	RE::NiAVObject* FlameOf(RE::BSValueNode& a_spot)
	{
		const std::uintptr_t offset = REL::Module::IsVR() ? 0x158 : 0x130;
		return reinterpret_cast<RE::NiPointer<RE::NiAVObject>*>(reinterpret_cast<std::uintptr_t>(&a_spot) + offset)->get();
	}

	void FindFlameSpots(RE::NiAVObject* object, std::vector<RE::NiPointer<RE::BSValueNode>>& spots)
	{
		if (!object) {
			return;
		}
		if (auto* spot = netimmerse_cast<RE::BSValueNode*>(object); spot && FlameOf(*spot)) {
			spots.emplace_back(spot);
		}
		if (auto* node = object->AsNode()) {
			for (const auto& child : node->GetChildren()) {
				FindFlameSpots(child.get(), spots);
			}
		}
	}

	const std::vector<RE::NiPointer<RE::BSValueNode>>& FlameSpotsOf(RE::TESObjectREFR& ref, RE::NiAVObject& root)
	{
		auto& entry = flameSpots[ref.GetFormID()];
		if (entry.root.get() != &root) {
			entry.root = RE::NiPointer<RE::NiAVObject>(&root);  // releases the old root
			entry.spots.clear();
			FindFlameSpots(&root, entry.spots);
		}
		return entry.spots;
	}

	bool HasLight(RE::NiAVObject* object)
	{
		if (!object) {
			return false;
		}
		if (netimmerse_cast<RE::NiLight*>(object)) {
			return true;
		}

		auto* node = object->AsNode();
		return node && std::ranges::any_of(node->GetChildren(), [](const auto& child) { return HasLight(child.get()); });
	}

	// Skip anything already culled, as another mod may have hidden it
	void Cull(RE::TESObjectREFR& ref, RE::NiAVObject* node)
	{
		if (node && !node->GetAppCulled()) {
			node->SetAppCulled(true);
			hidden.push_back({ ref.GetHandle(), RE::NiPointer<RE::NiAVObject>(node) });
		}
	}

	// Hides a reference's 3D. For lights, only hide the model, as culling the whole thing would turn the light off
	void Hide(RE::TESObjectREFR& ref, RE::NiAVObject& root)
	{
		auto* node = root.AsNode();
		if (!node || !HasLight(&root)) {
			Cull(ref, &root);
			return;
		}

		for (const auto& child : node->GetChildren()) {
			if (child && !HasLight(child.get())) {
				Cull(ref, child.get());
			}
		}
	}

	// Whether the subject or their mount is holding someone. Goes by their 3D, as mods can leave a held animal's actor somewhere else
	bool IsHeld(RE::TESObjectREFR& a_ref, const RE::NiPoint3& a_feet, const RE::Actor* a_mount)
	{
		auto* model = a_ref.GetFormType() == RE::FormType::ActorCharacter ? a_ref.Get3D(false) : nullptr;
		if (!model) {
			return false;
		}

		const RE::NiPoint3& at     = model->world.translate;
		const auto          nearTo = [&](const RE::NiPoint3& a_to) {
			return std::hypot(at.x - a_to.x, at.y - a_to.y) < HELD_REACH && std::abs(at.z - a_to.z) < HELD_HEIGHT;
		};
		return nearTo(a_feet) || (a_mount && nearTo(a_mount->GetPosition()));
	}

	void Check(RE::Actor* subject, RE::Actor* alsoFramed, bool upperBody, float elapsed)
	{
		const auto view = GetView();
		const auto body = view ? GetBody(subject, *view, upperBody) : std::nullopt;
		if (!body) {
			return;
		}

		const RE::NiPoint3 feet  = subject->GetPosition();
		const bool         moved = !lastSeen.known || view->eye.GetDistance(lastSeen.eye) > 1.0f || view->forward.Dot(lastSeen.forward) < 0.9999f ||
		                           feet.GetDistance(lastSeen.feet) > 1.0f;
		lastSeen                 = { view->eye, view->forward, feet, true };
		sinceMoved               = moved ? 0.0f : sinceMoved + elapsed;
		const bool settling      = sinceMoved < SETTLE;

		RE::NiPointer<RE::Actor> mount;
		if (subject->IsOnMount() && !subject->GetMount(mount)) {
			mount.reset();
		}

		Set<const RE::TESObjectREFR*> wasHidden;
		for (const auto& entry : hidden) {
			if (const auto ref = entry.ref.get()) {
				wasHidden.insert(ref.get());
			}
		}
		Set<const RE::NiAVObject*> wasHiddenFlame;
		for (const auto& entry : hiddenFlames) {
			wasHiddenFlame.insert(entry.drawn.get());
		}

		const SightHits sight = CastSightLines(subject, *view, *body);

		std::vector<RE::TESObjectREFR*> blocking;
		std::vector<Piece>              pieces;
		std::vector<RE::NiAVObject*>    flames;
		Set<const RE::TESObjectREFR*>   visited;
		const auto                      visit = [&](RE::TESObjectREFR& ref) {
			// Never hide the subject, their horse, anyone framed with them, or anyone they're holding
			if (!visited.insert(&ref).second || &ref == subject || &ref == mount.get() || &ref == alsoFramed || ref.IsDisabled() ||
				ref.IsDeleted() || IsHeld(ref, feet, mount.get())) {
				return;
			}

			auto* root = RootOf(ref);
			if (!root) {
				return;
			}

			const Measured measured      = Measure(ShapeOf(ref, *root), *view, *body);
			const bool     hiddenAlready = wasHidden.contains(&ref);
			bool           inTheWay      = false;
			if (IsBig(ref, measured)) {
				const bool hit = sight.hits.contains(&ref) || (hiddenAlready && sight.wide.contains(&ref));
				inTheWay       = hit && measured.onScreen && !measured.holdsBody;
			} else {
				inTheWay = IsInTheWay(measured, *view, *body, hiddenAlready ? HOLD_MARGIN : 0.0f);
			}

			if (inTheWay) {
				blocking.push_back(&ref);
			}
			if (auto piece = MakePiece(ref, measured, inTheWay, *body)) {
				pieces.push_back(std::move(*piece));
			}

			for (const auto& spot : FlameSpotsOf(ref, *root)) {
				RE::NiAVObject* drawn  = FlameOf(*spot);
				const float     margin = wasHiddenFlame.contains(drawn) ? HOLD_MARGIN : 0.0f;
				if (std::ranges::find(flames, drawn) == flames.end() &&
					IsInTheWay(Measure(SphereAt(spot->world.translate, EFFECT_RADIUS), *view, *body), *view, *body, margin)) {
					flames.push_back(drawn);
				}
			}
		};

		// Everything nearby, plus anything the sight lines hit, as big meshes can be further away
		ForEachRefInRange(*subject, view->eye.GetDistance(feet) + REACH_PAD, visit);
		for (auto* ref : sight.all) {
			visit(*ref);
		}

		// Also hide anything touching what's in the way, and any flames on it
		const std::size_t ownBlocking = blocking.size();
		JoinTouching(pieces, blocking);
		for (std::size_t i = ownBlocking; i < blocking.size(); ++i) {
			auto* root = RootOf(*blocking[i]);
			if (!root) {
				continue;
			}
			for (const auto& spot : FlameSpotsOf(*blocking[i], *root)) {
				if (RE::NiAVObject* drawn = FlameOf(*spot); std::ranges::find(flames, drawn) == flames.end()) {
					flames.push_back(drawn);
				}
			}
		}

		// Hide what's in the way, and bring back what's been clear for long enough
		for (auto* ref : blocking) {
			if (auto* root = RootOf(*ref); root && !wasHidden.contains(ref)) {
				Hide(*ref, *root);
			}
		}
		for (auto* drawn : flames) {
			if (!drawn->GetAppCulled()) {
				drawn->SetAppCulled(true);
				hiddenFlames.push_back({ RE::NiPointer<RE::NiAVObject>(drawn) });
			}
		}

		const Set<const RE::TESObjectREFR*> blockingSet(blocking.begin(), blocking.end());
		std::erase_if(hidden, [&](Hidden& entry) {
			const auto ref = entry.ref.get();
			if (ref && (!Settled(entry.clearFor, blockingSet.contains(ref.get()), elapsed) || !settling)) {
				return false;
			}
			if (entry.node) {
				entry.node->SetAppCulled(false);
			}
			return true;
		});

		std::erase_if(hiddenFlames, [&](HiddenFlame& entry) {
			if (!Settled(entry.clearFor, std::ranges::find(flames, entry.drawn.get()) != flames.end(), elapsed) || !settling) {
				return false;
			}
			entry.drawn->SetAppCulled(false);
			return true;
		});
	}

	void RestoreAll()
	{
		for (const auto& entry : hidden) {
			if (entry.node) {
				entry.node->SetAppCulled(false);
			}
		}
		hidden.clear();

		for (const auto& entry : hiddenFlames) {
			entry.drawn->SetAppCulled(false);
		}
		hiddenFlames.clear();

		flameSpots.clear();
		lastSeen.known = false;
		sinceCheck     = CHECK_INTERVAL;  // so the next session checks right away
		openingChecks  = OPENING_CHECKS;
	}
}

namespace Obstructions
{
	void Update(const void* a_owner, float a_interval, RE::Actor* a_subject, RE::Actor* a_alsoFramed, bool a_upperBody)
	{
		if (!a_owner || !a_subject) {
			return;
		}

		// Bring everything back for a new owner
		if (a_owner != owner) {
			RestoreAll();
			owner = a_owner;
		}

		sinceCheck += a_interval;
		if (openingChecks > 0) {
			--openingChecks;
		} else if (sinceCheck < CHECK_INTERVAL) {
			return;
		}

		Check(a_subject, a_alsoFramed, a_upperBody, sinceCheck);
		sinceCheck = 0.0f;
	}

	void Restore(const void* a_owner)
	{
		if (a_owner && a_owner == owner) {
			RestoreAll();
			owner = nullptr;
		}
	}

	void Hand(const void* a_from, const void* a_to)
	{
		if (a_from && a_from == owner)
			owner = a_to;
	}

	const void* OwnerOf(const char* a_plugin)
	{
		static std::set<std::string, std::less<>> names;
		return a_plugin ? &*names.emplace(a_plugin).first : nullptr;
	}

	bool IsLineClear(RE::TESObjectREFR* a_around, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, std::span<const RE::TESObjectREFR* const> a_ignore)
	{
		auto* cell  = a_around ? a_around->GetParentCell() : nullptr;
		auto* world = cell ? cell->GetbhkWorld() : nullptr;
		if (!world) {
			return true;
		}

		RE::CFilter filter{};
		filter.SetSystemGroup(RE::bhkCollisionFilter::GetSingleton()->GetNewSystemGroup());
		filter.SetCollisionLayer(RAY_LAYER);

		bool clear = true;
		CastRay(*world, filter, a_from, a_to, [&](RE::TESObjectREFR* a_ref) {
			if (std::ranges::find(a_ignore, a_ref) == a_ignore.end()) {
				clear = false;
			}
		});
		return clear;
	}
}
