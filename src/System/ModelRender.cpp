#include "System/ModelRender.h"

#include <render/Async.h>
#include <render/Camera.h>
#include <render/Decode.h>
#include <render/Renderer.h>
#include <render/game/Capture.h>
#include <render/game/Game.h>

// The reading and drawing are skyrim-render-core's. What's here is FUCK's own: the queue, face tints, the .png writer, and the API's MeshDraw
namespace ModelRender
{
	namespace
	{
		// ---- a face's tint, built from its layers ------------------------

		constexpr std::uint32_t kTintSize = 512;

		// A mask's strength per texel at the tint's size, kept for the next face as most share them. Greyscale masks keep it in
		// their colour, others in their alpha, so it's the colour when that varies and the alpha when it doesn't. A byte a texel, and
		// let go of whole once it holds a few races' worth, as the masks a preset menu walks through would otherwise all stay
		constexpr std::size_t kTintMasksKept = 64;  // a quarter of a megabyte each

		const std::vector<std::uint8_t>* TintMask(const std::string& a_path)
		{
			static std::unordered_map<std::string, std::vector<std::uint8_t>> cache;

			std::string path = a_path;
			std::ranges::replace(path, '/', '\\');
			if (_strnicmp(path.c_str(), "textures\\", 9) != 0)
				path = "textures\\" + path;
			std::string key = path;
			std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (const auto it = cache.find(key); it != cache.end())
				return it->second.empty() ? nullptr : &it->second;

			if (cache.size() >= kTintMasksKept)
				cache.clear();
			auto&                        out = cache[key];
			RE::BSResourceNiBinaryStream stream(path);
			if (!stream.good() || !stream.stream) {
				logger::warn("RenderModel: no tint mask at {}", path);
				return nullptr;
			}
			std::vector<std::uint8_t> data(stream.stream->totalSize);
			stream.read(data.data(), static_cast<std::uint32_t>(data.size()));

			DirectX::ScratchImage loaded, plain, sized;
			if (FAILED(DirectX::LoadFromDDSMemory(data.data(), data.size(), DirectX::DDS_FLAGS_NONE, nullptr, loaded))) {
				logger::warn("RenderModel: couldn't read the tint mask {}", path);
				return nullptr;
			}
			// Without WIC, which needs COM, and the render thread hasn't started it
			constexpr auto filter = DirectX::TEX_FILTER_LINEAR | DirectX::TEX_FILTER_FORCE_NON_WIC;

			const DirectX::Image* image  = loaded.GetImage(0, 0, 0);
			const DXGI_FORMAT     format = loaded.GetMetadata().format;
			// Already in the layout read below, so only the others are converted, as converting to the same format is refused
			HRESULT hr = S_OK;
			if (DirectX::IsCompressed(format))
				hr = DirectX::Decompress(*image, DXGI_FORMAT_R8G8B8A8_UNORM, plain);
			else if (format != DXGI_FORMAT_R8G8B8A8_UNORM)
				hr = DirectX::Convert(*image, DXGI_FORMAT_R8G8B8A8_UNORM, filter, DirectX::TEX_THRESHOLD_DEFAULT, plain);
			if (SUCCEEDED(hr)) {
				if (plain.GetImageCount() > 0)
					image = plain.GetImage(0, 0, 0);
				if (image->width != kTintSize || image->height != kTintSize) {
					hr    = DirectX::Resize(*image, kTintSize, kTintSize, filter, sized);
					image = SUCCEEDED(hr) ? sized.GetImage(0, 0, 0) : nullptr;
				}
			}
			if (FAILED(hr) || !image) {
				logger::warn("RenderModel: couldn't convert the tint mask {} (format {}, error {:#010x})", path, static_cast<int>(format), static_cast<std::uint32_t>(hr));
				return nullptr;
			}

			// In its colour when that varies, as vanilla's greyscale masks have it: some carry an alpha too, a hard block round the
			// mask (MaleHeadDirt_03), which read as the mask drew a sharp-edged patch. In its alpha only when its colour is flat, as a
			// mask painted white and shaped by its alpha is
			std::uint8_t lowRed = 255, highRed = 0, lowestAlpha = 255;
			for (std::uint32_t y = 0; y < kTintSize; ++y) {
				const auto* row = image->pixels + y * image->rowPitch;
				for (std::uint32_t x = 0; x < kTintSize; ++x) {
					lowRed      = std::min(lowRed, row[x * 4]);
					highRed     = std::max(highRed, row[x * 4]);
					lowestAlpha = std::min(lowestAlpha, row[x * 4 + 3]);
				}
			}
			const bool inAlpha = highRed - lowRed < 8 && lowestAlpha < 250;

			out.resize(static_cast<std::size_t>(kTintSize) * kTintSize);
			for (std::uint32_t y = 0; y < kTintSize; ++y) {
				const auto* row = image->pixels + y * image->rowPitch;
				for (std::uint32_t x = 0; x < kTintSize; ++x)
					out[y * kTintSize + x] = row[x * 4 + (inAlpha ? 3 : 0)];
			}
			return &out;
		}

		// The layers laid in order over mid-grey, which FaceGen's tint leaves the face as it is, as the game's tint pass does
		render::Ref<ID3D11ShaderResourceView> BuildFaceTint(ID3D11Device* a_device, const std::vector<Request::TintLayer>& a_layers)
		{
			std::vector<std::array<float, 3>> texels(static_cast<std::size_t>(kTintSize) * kTintSize, { 0.5f, 0.5f, 0.5f });
			for (const auto& layer : a_layers) {
				const auto* mask = layer.colour[3] > 0.0f ? TintMask(layer.mask) : nullptr;
				if (!mask)
					continue;
				for (std::size_t i = 0; i < texels.size(); ++i) {
					const float a = (*mask)[i] * (1.0f / 255.0f) * layer.colour[3];
					for (int c = 0; c < 3; ++c)
						texels[i][c] += (layer.colour[c] - texels[i][c]) * a;
				}
			}

			std::vector<std::uint32_t> rgba(texels.size());
			for (std::size_t i = 0; i < texels.size(); ++i) {
				const auto byte = [&](int c) { return static_cast<std::uint32_t>(std::clamp(texels[i][c], 0.0f, 1.0f) * 255.0f + 0.5f); };
				rgba[i]         = byte(0) | (byte(1) << 8) | (byte(2) << 16) | 0xFF000000u;
			}

			D3D11_TEXTURE2D_DESC desc{};
			desc.Width            = kTintSize;
			desc.Height           = kTintSize;
			desc.MipLevels        = 1;
			desc.ArraySize        = 1;
			desc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.Usage            = D3D11_USAGE_IMMUTABLE;
			desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

			D3D11_SUBRESOURCE_DATA                init{ rgba.data(), kTintSize * 4, 0 };
			ComPtr<ID3D11Texture2D>               texture;
			render::Ref<ID3D11ShaderResourceView> srv;
			if (FAILED(a_device->CreateTexture2D(&desc, &init, texture.GetAddressOf())) || FAILED(a_device->CreateShaderResourceView(texture.Get(), nullptr, srv.Put())))
				return nullptr;
			return srv;
		}

		// ---- the drawing -------------------------------------------------

		// One set of targets a size, kept for the next picture that size, as portraits and cards each come in their own
		struct Target
		{
			render::Surface  surface;
			render::Readback readback;
			std::uint32_t    pixels;
			std::uint32_t    supersample;
		};

		// Never let go of, as the driver's threads are already gone when the game closes
		struct Gpu
		{
			std::expected<render::Renderer, std::string> renderer;
			std::vector<Target>                          targets;  // the most recently used last
		};

		Gpu& GetGpu(ID3D11Device* a_device)
		{
			static auto* gpu = [&] {
				auto* made = new Gpu{ render::Renderer::Create(a_device), {} };
				if (!made->renderer)
					logger::error("RenderModel: couldn't make the renderer: {}", made->renderer.error());
				return made;
			}();
			return *gpu;
		}

		Target* GetTarget(ID3D11Device* a_device, Gpu& a_gpu, std::uint32_t a_pixels, std::uint32_t a_supersample)
		{
			constexpr std::size_t kKept = 3;

			auto& targets = a_gpu.targets;
			if (const auto it = std::ranges::find_if(targets, [&](const Target& a_target) { return a_target.pixels == a_pixels && a_target.supersample == a_supersample; });
				it != targets.end()) {
				std::rotate(it, it + 1, targets.end());
				return &targets.back();
			}

			auto surface = render::Surface::Create(a_device, a_pixels, a_pixels, a_supersample);
			if (!surface) {
				logger::warn("RenderModel: no {} px target: {}", a_pixels, surface.error());
				return nullptr;
			}
			auto readback = render::Readback::Create(*surface);
			if (!readback) {
				logger::warn("RenderModel: couldn't read back a {} px target: {}", a_pixels, readback.error());
				return nullptr;
			}
			if (targets.size() >= kKept)
				targets.erase(targets.begin());
			targets.push_back({ std::move(*surface), std::move(*readback), a_pixels, a_supersample });
			return &targets.back();
		}

		// Read back at once, which waits on the GPU. Fine for the odd picture
		bool Draw(ID3D11Device* a_device, ID3D11DeviceContext* a_context, const render::Scene& a_scene, std::uint32_t a_pixels, std::uint32_t a_supersample, render::Image& a_out)
		{
			auto& gpu    = GetGpu(a_device);
			auto* target = gpu.renderer ? GetTarget(a_device, gpu, a_pixels, std::clamp(a_supersample, 1u, 4u)) : nullptr;
			if (!target)
				return false;
			{
				const render::StateGuard guard(a_context);
				if (!gpu.renderer->Draw(a_context, a_scene, target->surface) || !target->readback.Copy(a_context, target->surface))
					return false;
			}
			return target->readback.Read(a_context, a_out) == render::Progress::kDone;
		}

		void Finish(const Request& a_request, bool a_success)
		{
			if (!a_success)
				logger::warn("RenderModel: couldn't make {}", a_request.pathUtf8);
			if (a_request.callback)
				a_request.callback(a_request.pathUtf8.c_str(), a_success, a_request.userdata);
		}

		// Encoded off the render thread, as a .png takes a while, one after another on a thread of their own, so a menu's worth of
		// portraits doesn't start a thread each. Never let go of, as it may still be writing when the game closes
		struct Writer
		{
			struct Job
			{
				Request                   request;
				std::vector<std::uint8_t> rgba;
			};

			std::mutex              lock;
			std::condition_variable wake;
			std::deque<Job>         jobs;
			bool                    started = false;

			[[noreturn]] void Run()
			{
				// For WIC, which the .png is encoded by. Left started, as the thread runs till the game closes
				(void)::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
				for (;;) {
					Job job;
					{
						std::unique_lock held(lock);
						wake.wait(held, [&] { return !jobs.empty(); });
						job = std::move(jobs.front());
						jobs.pop_front();
					}
					const auto&    request = job.request;
					DirectX::Image image{ request.pixels, request.pixels, DXGI_FORMAT_R8G8B8A8_UNORM, request.pixels * 4u, request.pixels * request.pixels * 4u,
						job.rgba.data() };

					std::error_code             ec;
					const std::filesystem::path path{ request.path };
					std::filesystem::create_directories(path.parent_path(), ec);
					// Keep an existing portrait readable until its replacement has finished encoding.
					auto temporary = path;
					temporary += std::format(L".{}.tmp", ::GetCurrentProcessId());
					bool ok = SUCCEEDED(DirectX::SaveToWICFile(image, DirectX::WIC_FLAGS_NONE,
						DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), temporary.c_str()));
					if (ok)
						ok = ::MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
					if (!ok)
						std::filesystem::remove(temporary, ec);
					Finish(request, ok);
				}
			}
		};

		void Write(Request a_request, std::vector<std::uint8_t> a_rgba)
		{
			static auto* writer = new Writer;
			// Let go of here, as the game's objects aren't to be on the writer's thread
			a_request.model.reset();
			a_request.geometrySource.reset();
			{
				std::scoped_lock held(writer->lock);
				writer->jobs.push_back({ std::move(a_request), std::move(a_rgba) });
				if (!std::exchange(writer->started, true))
					std::thread([] { writer->Run(); }).detach();
			}
			writer->wake.notify_one();
		}

		std::mutex          g_lock;
		std::deque<Request> g_pending;

		// The thread FUCK draws on, which DrawMeshes is taken on alone, as it draws with the game's own context
		std::atomic<DWORD> g_renderThread{ 0 };

		// Pictures drawn a frame, taken one at a time until this long has gone, as each waits on the GPU
		constexpr auto kFrameBudget = std::chrono::milliseconds(4);

		// How much of the key light hair and the like take off the face under them
		constexpr float kPortraitShadow = 0.45f;

		// The one being read off its model, which can take a few frames
		struct Reading
		{
			Request                               request;
			render::game::Capture                 capture;
			std::chrono::steady_clock::time_point since;
		};
		std::optional<Reading> g_reading;

		// The next one asked for, if there is one
		bool StartReading()
		{
			Request request;
			{
				std::scoped_lock lock(g_lock);
				if (g_pending.empty())
					return false;
				request = std::move(g_pending.front());
				g_pending.pop_front();
			}

			render::game::CaptureOptions options;
			options.geometrySource        = request.geometrySource.get();
			options.geometrySourceNode    = request.geometrySourceNode;
			options.geometryReferenceBone = request.geometryReferenceBone;
			render::game::Capture capture(request.model.get(), options);
			g_reading.emplace(std::move(request), std::move(capture), std::chrono::steady_clock::now());
			return true;
		}

		// Said once a shape, as every portrait leaves out the same ones
		void LeftOut(const std::string& a_shape, std::string_view a_reason, const Request& a_request)
		{
			static std::set<std::string> said;
			if (said.insert(std::format("{}|{}", a_shape, a_reason)).second)
				logger::info("RenderModel: left out '{}' in {}: {}", a_shape, a_request.pathUtf8, a_reason);
		}

		void DrawRead(ID3D11Device* a_device, ID3D11DeviceContext* a_context, Request a_request, render::game::Capture& a_capture)
		{
			for (const auto& skipped : a_capture.Skipped())
				LeftOut(skipped.name, skipped.reason, a_request);

			std::vector<render::Mesh> meshes;
			std::size_t               replaced = 0;
			for (const auto& shape : a_capture.Take()) {
				const auto decoded = render::Decode(shape, { .look = render::Look::kPortrait });
				if (!decoded) {
					LeftOut(shape.name, decoded.error().text, a_request);
					continue;
				}
				if (auto mesh = render::Upload(a_device, *decoded)) {
					meshes.push_back(std::move(*mesh));
					replaced += decoded->usedSource;
				} else {
					LeftOut(shape.name, "its buffers couldn't be made", a_request);
				}
			}
			if (replaced)
				logger::debug("RenderModel: used source positions for {} shapes in {}", replaced, a_request.pathUtf8);
			else if (a_request.geometrySource)
				logger::warn("RenderModel: no compatible position source for {}, using the model's geometry", a_request.pathUtf8);

			// The face's tint from the layers asked for, in place of the game's
			if (!a_request.faceTint.empty()) {
				if (const auto tint = BuildFaceTint(a_device, a_request.faceTint)) {
					for (auto& mesh : meshes) {
						if (mesh.faceGen)
							mesh.faceTint = tint;
					}
				}
			}

			auto bounds = render::BoundsOf(meshes, a_request.frameFace);
			if (!bounds)
				bounds = render::BoundsOf(meshes);
			render::Image image;
			if (bounds) {
				const render::Camera camera{ .yaw = a_request.yaw, .pitch = a_request.pitch, .margin = a_request.margin };
				auto                 light = render::PortraitLight(camera);
				light.shadow = kPortraitShadow;
				const render::Scene scene{
					.meshes      = meshes,
					.view        = render::Frame(*bounds, camera),
					.light       = light,
					.grade       = render::PORTRAIT_GRADE,
					.transparent = a_request.transparent,
				};
				if (Draw(a_device, a_context, scene, a_request.pixels, a_request.supersample, image)) {
					Write(std::move(a_request), std::move(image.rgba));
					return;
				}
			}
			Finish(a_request, false);
		}
	}

	void Queue(Request a_request)
	{
		std::scoped_lock lock(g_lock);
		g_pending.push_back(std::move(a_request));
	}

	void OnFrame(ID3D11Device* a_device, ID3D11DeviceContext* a_context)
	{
		g_renderThread.store(::GetCurrentThreadId(), std::memory_order_relaxed);

		constexpr auto kGiveUpAfter = std::chrono::seconds(10);

		const auto start = std::chrono::steady_clock::now();
		while (std::chrono::steady_clock::now() - start < kFrameBudget) {
			if (!g_reading && !StartReading())
				return;

			auto progress = g_reading->capture.Step();
			if (progress == render::Progress::kBusy) {
				if (start - g_reading->since < kGiveUpAfter)
					continue;
				progress = render::Progress::kFailed;
			}
			// Out of the way first, as a callback can ask for another
			auto reading = std::move(*g_reading);
			g_reading.reset();
			if (progress == render::Progress::kDone)
				DrawRead(a_device, a_context, std::move(reading.request), reading.capture);
			else
				Finish(reading.request, false);
		}
	}

	namespace
	{
		// A MeshDraw's look back to as it comes, so nothing a shape read before it is left on it. What isn't its look kept: its size,
		// its buffers, and normalTurn, which only the caller knows
		void ResetLook(FUCK::MeshDraw& a_out)
		{
			FUCK::MeshDraw fresh;
			fresh.size          = a_out.size;
			fresh.vertexBuffer  = a_out.vertexBuffer;
			fresh.vertexColours = a_out.vertexColours;
			fresh.indexBuffer   = a_out.indexBuffer;
			fresh.indexCount    = a_out.indexCount;
			std::ranges::copy(a_out.normalTurn, fresh.normalTurn);
			a_out = fresh;
		}

		template <class T, std::size_t N>
		void Copy(const std::array<T, N>& a_from, T (&a_to)[N])
		{
			std::ranges::copy(a_from, a_to);
		}

		template <class T>
		render::Ref<T> Share(void* a_object)
		{
			return render::Ref<T>(static_cast<T*>(a_object));
		}
	}

	bool ReadMeshMaterial(RE::NiProperty* a_shader, RE::NiProperty* a_alpha, FUCK::MeshDraw& a_out)
	{
		const auto raw  = render::game::ReadMaterial(a_shader, a_alpha);
		const auto look = raw ? render::DecodeMaterial(*raw, render::Look::kItem) : std::nullopt;
		if (!look)
			return false;

		// The textures are the game's, valid while the model's loaded, so they're handed over without a reference
		ResetLook(a_out);
		a_out.diffuse             = look->diffuse.Get();
		a_out.normalMap           = look->normalMap.Get();
		a_out.normalMapModelSpace = look->normalMap && !look->tangentNormals;
		a_out.uvOffset[0]         = look->uvTransform[0];
		a_out.uvOffset[1]         = look->uvTransform[1];
		a_out.uvScale[0]          = look->uvTransform[2];
		a_out.uvScale[1]          = look->uvTransform[3];
		a_out.useTint             = look->hasTint;
		a_out.skinTint            = look->skinTint;
		Copy(look->tint, a_out.tint);
		Copy(look->skinTintColour, a_out.skinTintColour);

		a_out.useAlpha    = look->useAlpha;
		a_out.blendAlpha  = look->blendAlpha;
		a_out.additive    = look->additive;
		a_out.vertexAlpha = look->vertexAlpha;
		a_out.alpha       = look->alpha;
		a_out.cutoff      = look->cutoff;
		a_out.twoSided    = look->twoSided;

		a_out.specularStrength = look->specularStrength;
		a_out.specularPower    = look->specularPower;
		a_out.glow             = look->glow.Get();
		a_out.emissiveStrength = look->emissiveStrength;
		Copy(look->emissive, a_out.emissive);
		a_out.surface        = look->surface.Get();
		a_out.roughnessScale = look->truePbr ? std::max(look->roughnessScale, 0.01f) : 0.0f;
		a_out.specularLevel  = look->specularLevel;
		a_out.envMap         = look->envMap.Get();
		a_out.envMask        = look->envMask.Get();
		a_out.envMaskInAlpha = look->envMaskInAlpha;
		a_out.envUntinted    = look->envUntinted;
		a_out.envScale       = look->envScale;

		a_out.effect       = look->effect;
		a_out.effectScale  = look->effectScale;
		a_out.palette      = look->palette.Get();
		a_out.paletteAlpha = look->paletteAlpha;
		a_out.falloff      = look->falloff;
		Copy(look->effectColour, a_out.effectColour);
		std::copy_n(look->falloffData.begin(), 2, a_out.falloffAngles);
		std::copy_n(look->falloffData.begin() + 2, 2, a_out.falloffOpacity);
		return true;
	}

	bool DrawMeshes(const FUCK::MeshDrawRequest& a_request)
	{
		// With the game's own context, so off the thread FUCK draws on it would race the game's drawing
		if (const auto thread = g_renderThread.load(std::memory_order_relaxed); thread != 0 && thread != ::GetCurrentThreadId()) {
			static std::once_flag said;
			std::call_once(said, [] { logger::warn("DrawMeshes: called off the render thread, so refused"); });
			return false;
		}

		auto* device  = render::game::Device();
		auto* context = render::game::Context();
		if (!device || !context || !a_request.meshes || a_request.meshCount == 0 || !a_request.rgba || a_request.pixels == 0 || a_request.pixels > 4096)
			return false;

		// Stepped through by the caller's own size, so a later MeshDraw's options don't throw an older caller's array out
		const std::uint32_t stride = a_request.meshes[0].size;
		if (!KnowsMeshDraw(stride)) {
			static std::once_flag said;
			std::call_once(said, [stride] { logger::warn("DrawMeshes: a MeshDraw of {} bytes isn't one this FUCK knows, so refused", stride); });
			return false;
		}
		const auto* bytes = reinterpret_cast<const std::uint8_t*>(a_request.meshes);

		std::vector<render::Mesh> meshes;
		meshes.reserve(a_request.meshCount);
		for (std::uint32_t i = 0; i < a_request.meshCount; ++i) {
			FUCK::MeshDraw in;
			std::memcpy(&in, bytes + static_cast<std::size_t>(i) * stride, std::min<std::size_t>(stride, sizeof(in)));
			if (!in.vertexBuffer || !in.indexBuffer || in.indexCount == 0)
				continue;

			using View          = ID3D11ShaderResourceView;
			auto& mesh          = meshes.emplace_back();
			mesh.vertexBuffer   = Share<ID3D11Buffer>(in.vertexBuffer);
			mesh.indexBuffer    = Share<ID3D11Buffer>(in.indexBuffer);
			mesh.indexCount     = in.indexCount;
			mesh.plain          = !in.vertexColours;
			mesh.diffuse        = Share<View>(in.diffuse);
			mesh.normalMap      = Share<View>(in.normalMap);
			mesh.tangentNormals = !in.normalMapModelSpace;
			std::ranges::copy(in.normalTurn, mesh.normalTurn.begin());
			mesh.uvTransform    = { in.uvOffset[0], in.uvOffset[1], in.uvScale[0], in.uvScale[1] };
			mesh.hasTint        = in.useTint;
			mesh.tint           = { in.tint[0], in.tint[1], in.tint[2] };
			mesh.skinTint       = in.skinTint;
			mesh.skinTintColour = { in.skinTintColour[0], in.skinTintColour[1], in.skinTintColour[2] };

			mesh.useAlpha    = in.useAlpha;
			mesh.blendAlpha  = in.blendAlpha;
			mesh.additive    = in.additive && in.blendAlpha;
			mesh.vertexAlpha = in.vertexColours && in.vertexAlpha;
			mesh.alpha       = in.alpha;
			mesh.cutoff      = in.cutoff;
			mesh.twoSided    = in.twoSided;

			mesh.specularStrength = in.specularStrength;
			mesh.specularPower    = in.specularPower;
			mesh.glow             = Share<View>(in.glow);
			mesh.emissive         = { in.emissive[0], in.emissive[1], in.emissive[2] };
			mesh.emissiveStrength = in.emissiveStrength;
			mesh.surface          = Share<View>(in.surface);
			mesh.truePbr          = in.roughnessScale > 0.0f;
			mesh.roughnessScale   = in.roughnessScale;
			mesh.specularLevel    = in.specularLevel;
			mesh.envMap           = Share<View>(in.envMap);
			mesh.envMask          = Share<View>(in.envMask);
			mesh.envMaskInAlpha   = in.envMaskInAlpha;
			mesh.envUntinted      = in.envUntinted;
			mesh.envScale         = in.envScale;

			mesh.effect       = in.effect;
			mesh.effectColour = { in.effectColour[0], in.effectColour[1], in.effectColour[2], in.effectColour[3] };
			mesh.effectScale  = in.effectScale;
			mesh.palette      = Share<View>(in.palette);
			mesh.paletteAlpha = in.paletteAlpha;
			mesh.falloff      = in.falloff;
			mesh.falloffData  = { in.falloffAngles[0], in.falloffAngles[1], in.falloffOpacity[0], in.falloffOpacity[1] };
		}
		if (meshes.empty())
			return false;

		// The shadow is fitted to the meshes' bounds. All the same, so blended ones keep the order given
		if (a_request.shadow > 0.0f && a_request.boundsMin[2] < a_request.boundsMax[2]) {
			for (auto& mesh : meshes) {
				std::ranges::copy(a_request.boundsMin, mesh.min.begin());
				std::ranges::copy(a_request.boundsMax, mesh.max.begin());
				mesh.hasBounds = true;
			}
		}

		render::Scene scene{ .meshes = meshes };
		std::memcpy(&scene.view.viewProj, a_request.viewProj, sizeof(scene.view.viewProj));
		scene.view.eye        = { a_request.eye[0], a_request.eye[1], a_request.eye[2] };
		scene.light.direction = { a_request.lightDir[0], a_request.lightDir[1], a_request.lightDir[2] };
		scene.light.shadow    = a_request.shadow;
		scene.grade           = { .exposure = a_request.exposure, .saturation = a_request.saturation, .contrast = a_request.contrast };
		scene.transparent     = a_request.transparent;
		scene.backdropLift    = a_request.backdropLift;

		render::Image image;
		if (!Draw(device, context, scene, a_request.pixels, a_request.supersample, image))
			return false;
		std::ranges::copy(image.rgba, a_request.rgba);
		return true;
	}
}
