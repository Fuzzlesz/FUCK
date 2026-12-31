#pragma once

// Keeps body and cloth physics moving while the game is paused, for camera sessions with kRunPhysics.
//
// FSMP steps from a hook in the game's frame update, and stops while the game is paused. FUCK hooks the same call on both
// sides of it: the inner hook makes the game look unpaused for FSMP, and the outer hook puts everything back.
//
// CBPC only runs in a paused game if it thinks RaceMenu is open, going by menu open and close events. FUCK sends those
// to CBPC's event sink, and nothing else sees them.
namespace Physics
{
	// Finds FSMP and CBPC, and hooks inside FSMP's hook. FSMP adds that at kPostPostLoad
	void OnPostLoad();
	// Hooks outside FSMP's hook
	void OnDataLoaded();
	// Starts or stops CBPC each frame, depending on the session
	void OnFrame();
}
