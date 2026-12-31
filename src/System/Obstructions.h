#pragma once

// Hides anything between the camera and an actor, and brings it back after. It only sets the app cull flag, so nothing changes in the world or
// save. Only one owner can hide things at a time, a camera session's client or a plugin. A new one brings the last one's back
namespace Obstructions
{
	// Called each frame after the camera's placed, but only checks a few times a second. The subject, their horse, and anyone framed with or held by
	// them always stay. upperBody: they're framed from the chest up, so only check in front of that
	void Update(const void* a_owner, float a_interval, RE::Actor* a_subject, RE::Actor* a_alsoFramed, bool a_upperBody);

	// Brings back what the owner hid. Safe to call any time
	void Restore(const void* a_owner);

	// Passes hidden things to another owner, for a camera session carrying on another's view
	void Hand(const void* a_from, const void* a_to);

	// The owner for a plugin using the API. Always the same for the same name
	const void* OwnerOf(const char* a_plugin);

	// Whether there's nothing blocking sight between two points, other than what's given
	bool IsLineClear(RE::TESObjectREFR* a_around, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, std::span<const RE::TESObjectREFR* const> a_ignore);
}
