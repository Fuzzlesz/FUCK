#pragma once

#include "API/FUCK_ModelRender.h"

// Draws a loaded model off screen and saves it as a .png, for FUCK::RenderModel(). Drawn at the start of FUCK's own draw, as buffers have to
// be read on the render thread, and saved in the background
namespace ModelRender
{
	struct Request
	{
		RE::NiPointer<RE::NiAVObject> model;
		std::wstring                  path;
		std::string                   pathUtf8;  // handed back to the callback
		std::uint32_t                 pixels       = 256;
		float                         yaw          = 0.0f;  // degrees, turning the model around its up axis
		float                         pitch        = 0.0f;  // degrees, positive looks down
		float                         margin       = 1.05f;
		bool                          transparent  = false;
		void*                         userdata     = nullptr;
		void (*callback)(const char*, bool, void*) = nullptr;

		struct TintLayer
		{
			std::string          mask;
			std::array<float, 4> colour{};
		};
		std::vector<TintLayer>    faceTint;
		bool                      frameFace   = false;  // only frame the face, so hair and beards don't change its size
		std::uint32_t             supersample = 2;    // drawn this many times larger, then scaled down
		RE::NiPointer<RE::NiNode> geometrySource;
		std::string               geometrySourceNode;
		std::string               geometryReferenceBone;
	};

	void Queue(Request a_request);

	// Whether this version supports a caller's MeshDraw
	constexpr bool KnowsMeshDraw(std::uint32_t a_size) { return a_size >= offsetof(FUCK::MeshDraw, surface) && a_size <= sizeof(FUCK::MeshDraw); }

	void OnFrame(ID3D11Device* a_device, ID3D11DeviceContext* a_context);

	// Draws a caller's own meshes right away, for FUCK::DrawMeshes(). Render thread only. Steps through the meshes by the first one's size
	bool DrawMeshes(const FUCK::MeshDrawRequest& a_request);

	// Reads a shape's material into a MeshDraw, for FUCK::ReadMeshMaterial(). Keeps its size, buffers, and normalTurn. Returns false and
	// changes nothing if there's no lighting or effect shader
	bool ReadMeshMaterial(RE::NiProperty* a_shader, RE::NiProperty* a_alpha, FUCK::MeshDraw& a_out);
}
