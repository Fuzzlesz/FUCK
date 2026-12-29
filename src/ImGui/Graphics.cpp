#include "Graphics.h"
#include "Renderer.h"

namespace ImGui
{
	Texture::Texture(std::wstring_view a_path) :
		path(a_path)
	{}

	Texture::Texture(std::wstring_view a_folder, std::wstring_view a_textureName)
	{
		path.append(a_folder).append(a_textureName).append(L".png");
	}

	Texture::~Texture()
	{
		if (srView) {
			srView.Reset();
		}
		if (image) {
			image.reset();
		}
	}

	bool Texture::Load(bool a_resizeToScreenRes)
	{
		return LoadFile(path, a_resizeToScreenRes, {}) && CreateView();
	}

	bool Texture::LoadWith(const ImageOptions& a_options)
	{
		std::error_code ec;
		const std::filesystem::path cache{ a_options.cachePath };

		// A copy saved earlier is already at its scale. One that won't load is removed and made again
		if (!cache.empty() && std::filesystem::exists(cache, ec)) {
			if (LoadFile(cache.wstring(), false, {}) && CreateView()) {
				image.reset();
				return true;
			}
			std::filesystem::remove(cache, ec);
		}

		if (!LoadFile(path, false, a_options)) {
			return false;
		}

		if (!cache.empty()) {
			std::filesystem::create_directories(cache.parent_path(), ec);
			if (FAILED(DirectX::SaveToWICFile(*image->GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE, DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), cache.c_str()))) {
				std::filesystem::remove(cache, ec);
			}
		}

		// The pixels are only needed until the texture is made, and a full-size photo's are large
		const bool result = CreateView();
		image.reset();
		return result;
	}

	// One of the game's textures, loose or in a .bsa, or any other .dds by its path. Loaded no larger than it needs to be
	bool Texture::LoadDDS(const std::wstring& a_file, const ImageOptions& a_options)
	{
		const auto                name = SKSE::stl::utf16_to_utf8(a_file).value_or("");
		std::vector<std::uint8_t> data;
		std::error_code           ec;
		if (const auto bytes = std::filesystem::file_size(a_file, ec); !ec) {
			data.resize(bytes);
			std::ifstream(std::filesystem::path(a_file), std::ios::binary).read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(bytes));
		} else if (RE::BSResourceNiBinaryStream stream(name); stream.good() && stream.stream) {
			data.resize(stream.stream->totalSize);
			stream.read(data.data(), static_cast<std::uint32_t>(data.size()));
		}

		constexpr std::size_t kMipCountAt = 28;   // in a .dds file's header
		constexpr std::size_t kHeaderSize = 128;
		if (data.size() <= kHeaderSize) {
			logger::warn("Image: couldn't find {}", name);
			return false;
		}

		const auto            flags = DirectX::DDS_FLAGS_FORCE_RGB | DirectX::DDS_FLAGS_EXPAND_LUMINANCE;
		DirectX::ScratchImage loaded;
		HRESULT               read  = DirectX::LoadFromDDSMemory(data.data(), data.size(), flags, nullptr, loaded);
		if (FAILED(read)) {
			// It may claim more mips than it has, which the game doesn't mind, so only the first is read
			const std::uint32_t one = 1;
			std::memcpy(data.data() + kMipCountAt, &one, sizeof(one));
			read = DirectX::LoadFromDDSMemory(data.data(), data.size(), flags, nullptr, loaded);
		}
		if (FAILED(read)) {
			logger::warn("Image: couldn't read {} ({:08X})", name, static_cast<std::uint32_t>(read));
			return false;
		}

		// The smallest mip that's large enough, with more to spare where it's cut down
		const auto&       meta = loaded.GetMetadata();
		const std::size_t need = static_cast<std::size_t>(a_options.maxSize) * (a_options.crop ? 4 : 1);
		std::size_t       mip  = 0;
		while (need && mip + 1 < meta.mipLevels && std::max(meta.width >> (mip + 1), meta.height >> (mip + 1)) >= need)
			++mip;
		const auto* source = loaded.GetImage(mip, 0, 0);
		if (!source)
			return false;

		// The bytes as they are, sRGB or not, as other images are loaded
		auto level   = *source;
		level.format = DirectX::MakeLinear(level.format);
		image        = std::make_shared<DirectX::ScratchImage>();
		HRESULT result;
		if (DirectX::IsCompressed(level.format))
			result = DirectX::Decompress(level, DXGI_FORMAT_R8G8B8A8_UNORM, *image);
		else if (level.format != DXGI_FORMAT_R8G8B8A8_UNORM)
			result = DirectX::Convert(level, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, *image);
		else
			result = image->InitializeFromImage(level);
		if (FAILED(result))
			logger::warn("Image: couldn't convert {} ({:08X})", name, static_cast<std::uint32_t>(result));
		return SUCCEEDED(result);
	}

	// The mask, crop and backdrop an image was asked for with
	bool Texture::Arrange(const ImageOptions& a_options)
	{
		constexpr int kOpaque = 250;  // alpha that counts as solid, as compression can leave it a little under
		constexpr int kSeen   = 8;    // and as anything at all
		constexpr int kGrey   = 24;   // the most its channels differ by where there's no colour
		constexpr int kVaries = 8;    // the least they do across it where there's something drawn

		if (image->GetMetadata().format != DXGI_FORMAT_R8G8B8A8_UNORM) {
			auto converted = std::make_shared<DirectX::ScratchImage>();
			if (FAILED(DirectX::Convert(*image->GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, *converted)))
				return false;
			image = std::move(converted);
		}

		const auto forEach = [this](auto&& a_do) {
			const auto* pixels = image->GetImage(0, 0, 0);
			for (std::size_t y = 0; y < pixels->height; ++y) {
				auto* row = pixels->pixels + y * pixels->rowPitch;
				for (std::size_t x = 0; x < pixels->width; ++x)
					a_do(x, y, row + x * 4);
			}
		};

		if (a_options.mask != FUCK::ImageMask::kNone) {
			int  lowRed = 255, highRed = 0, lowAlpha = 255, highAlpha = 0;
			bool grey = true;
			forEach([&](std::size_t, std::size_t, const std::uint8_t* a_pixel) {
				lowRed    = std::min<int>(lowRed, a_pixel[0]);
				highRed   = std::max<int>(highRed, a_pixel[0]);
				lowAlpha  = std::min<int>(lowAlpha, a_pixel[3]);
				highAlpha = std::max<int>(highAlpha, a_pixel[3]);
				grey &= std::max({ a_pixel[0], a_pixel[1], a_pixel[2] }) - std::min({ a_pixel[0], a_pixel[1], a_pixel[2] }) <= kGrey;
			});
			const bool varies  = highRed - lowRed >= kVaries;
			const bool tint    = a_options.mask == FUCK::ImageMask::kTint;
			const bool byAlpha = tint && !varies && lowAlpha < kOpaque;
			if (tint || (grey && varies && (lowAlpha >= kOpaque || highAlpha <= kSeen))) {
				forEach([&](std::size_t, std::size_t, std::uint8_t* a_pixel) {
					if (!byAlpha)
						a_pixel[3] = a_pixel[0];
					a_pixel[0] = a_pixel[1] = a_pixel[2] = 0xFF;
				});
			}
		}

		if (a_options.crop) {
			std::ptrdiff_t left = PTRDIFF_MAX, top = PTRDIFF_MAX, right = -1, bottom = -1;
			forEach([&](std::size_t a_x, std::size_t a_y, const std::uint8_t* a_pixel) {
				if (a_pixel[3] <= kSeen)
					return;
				left   = std::min(left, static_cast<std::ptrdiff_t>(a_x));
				right  = std::max(right, static_cast<std::ptrdiff_t>(a_x));
				top    = std::min(top, static_cast<std::ptrdiff_t>(a_y));
				bottom = std::max(bottom, static_cast<std::ptrdiff_t>(a_y));
			});
			if (right >= left && bottom >= top) {
				const auto across = std::max(right - left, bottom - top) + 1;
				const auto side   = across + std::max<std::ptrdiff_t>(2, across / 6);  // a margin around it
				const auto startX = (left + right + 1 - side) / 2;
				const auto startY = (top + bottom + 1 - side) / 2;

				auto cut = std::make_shared<DirectX::ScratchImage>();
				if (FAILED(cut->Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, side, side, 1, 1)))
					return false;
				std::memset(cut->GetPixels(), 0, cut->GetPixelsSize());
				const auto* from = image->GetImage(0, 0, 0);
				const auto* to   = cut->GetImage(0, 0, 0);
				for (auto y = top; y <= bottom; ++y) {
					std::memcpy(to->pixels + (y - startY) * to->rowPitch + (left - startX) * 4, from->pixels + y * from->rowPitch + left * 4,
						static_cast<std::size_t>(right - left + 1) * 4);
				}
				image = std::move(cut);
			}
		}

		if (const auto& back = a_options.backdrop; back.w > 0.0f) {
			const float behind[]{ back.x * 255.0f, back.y * 255.0f, back.z * 255.0f };
			forEach([&](std::size_t, std::size_t, std::uint8_t* a_pixel) {
				const float alpha = a_pixel[3] / 255.0f;
				const float under = back.w * (1.0f - alpha);
				const float total = alpha + under;
				for (int i = 0; i < 3 && total > 0.0f; ++i)
					a_pixel[i] = static_cast<std::uint8_t>(std::clamp((a_pixel[i] * alpha + behind[i] * under) / total + 0.5f, 0.0f, 255.0f));
				a_pixel[3] = static_cast<std::uint8_t>(std::clamp(total * 255.0f + 0.5f, 0.0f, 255.0f));
			});
		}
		return true;
	}

	bool Texture::LoadFile(const std::wstring& a_file, bool a_resizeToScreenRes, const ImageOptions& a_options)
	{
		// RGB byte order, as Photo Mode loads, so pixels match what its screenshot code works with
		image = std::make_shared<DirectX::ScratchImage>();
		if (_wcsicmp(std::filesystem::path(a_file).extension().c_str(), L".dds") == 0) {
			if (!LoadDDS(a_file, a_options)) {
				image.reset();
				return false;
			}
		} else if (FAILED(DirectX::LoadFromWICFile(a_file.c_str(), DirectX::WIC_FLAGS_FORCE_RGB | DirectX::WIC_FLAGS_IGNORE_SRGB, nullptr, *image))) {
			image.reset();
			return false;
		}

		if ((a_options.mask != FUCK::ImageMask::kNone || a_options.crop || a_options.backdrop.w > 0.0f) && !Arrange(a_options)) {
			image.reset();
			return false;
		}

		const auto& meta = image->GetMetadata();
		std::size_t width  = 0;
		std::size_t height = 0;

		if (a_resizeToScreenRes) {
			// The helper panel is a fixed logical canvas, unrelated to the
			// HMD's native per-eye render resolution (see GetResolutionScale).
			auto screenSize = RE::BSGraphics::Renderer::GetScreenSize();
			if (ImGui::Renderer::IsVRHelperConnected()) {
				const auto& displaySize = ImGui::GetIO().DisplaySize;
				screenSize.width         = static_cast<std::uint32_t>(displaySize.x);
				screenSize.height        = static_cast<std::uint32_t>(displaySize.y);
			}
			if (screenSize.height != meta.height && screenSize.width != meta.width) {
				width  = screenSize.width;
				height = screenSize.height;
			}
		} else {
			const auto longest = static_cast<float>(std::max(meta.width, meta.height));
			float      scale   = a_options.scale > 0.0f ? a_options.scale : 1.0f;
			if (a_options.maxSize && longest * scale > static_cast<float>(a_options.maxSize))
				scale = static_cast<float>(a_options.maxSize) / longest;
			if (scale != 1.0f) {
				width  = std::max<std::size_t>(1, static_cast<std::size_t>(meta.width * scale));
				height = std::max<std::size_t>(1, static_cast<std::size_t>(meta.height * scale));
			}
		}

		if (width > 0 && height > 0) {
			// Fant for shrinking, as it averages every pixel rather than skipping some
			const auto filter = a_resizeToScreenRes ? DirectX::TEX_FILTER_CUBIC : DirectX::TEX_FILTER_FANT;
			auto       resized = std::make_shared<DirectX::ScratchImage>();
			if (SUCCEEDED(DirectX::Resize(*image->GetImage(0, 0, 0), width, height, filter, *resized))) {
				image = std::move(resized);
			}
		}

		return true;
	}

	bool Texture::CreateView()
	{
		auto renderer = RE::BSGraphics::Renderer::GetSingleton();
		if (!renderer || !image) {
			return false;
		}

		// The texture and its view in one call, as Photo Mode makes them
		const auto device = reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder);
		const bool result = SUCCEEDED(DirectX::CreateShaderResourceView(device, image->GetImages(), 1, image->GetMetadata(), srView.ReleaseAndGetAddressOf()));

		size.x = static_cast<float>(image->GetMetadata().width);
		size.y = static_cast<float>(image->GetMetadata().height);
		return result;
	}

	namespace ImageLoader
	{
		namespace
		{
			// Started with the first request and kept for the session, waiting while there's nothing to load
			class Workers
			{
			public:
				static Workers& Get()
				{
					static Workers workers;
					return workers;
				}

				void Queue(Request&& a_request)
				{
					Start();
					{
						std::scoped_lock lock(_lock);
						// What's being looked at goes ahead of what's being fetched in advance
						if (a_request.urgent) {
							_queue.push_front(std::move(a_request));
						} else {
							_queue.push_back(std::move(a_request));
						}
					}
					_wake.notify_one();
				}

				void Cancel(const Texture* a_texture)
				{
					std::scoped_lock lock(_lock);
					std::erase_if(_queue, [&](const Request& a_request) { return a_request.texture.get() == a_texture; });
				}

			private:
				void Start()
				{
					std::call_once(_started, [this] {
						// Below normal priority and a few at most, so loading never competes with the game
						const auto count = std::max(2u, std::thread::hardware_concurrency() / 4);
						for (std::uint32_t i = 0; i < count; ++i) {
							_threads.emplace_back([this](std::stop_token a_stop) { Run(a_stop); });
						}
					});
				}

				void Run(std::stop_token a_stop)
				{
					::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

					// WIC decodes the files, and needs COM on every thread that uses it
					const bool com = SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED));

					while (!a_stop.stop_requested()) {
						Request request;
						{
							std::unique_lock lock(_lock);
							if (!_wake.wait(lock, a_stop, [this] { return !_queue.empty(); })) {
								break;
							}
							request = std::move(_queue.front());
							_queue.pop_front();
						}

						auto& texture = *request.texture;
						const bool loaded = texture.LoadWith(request.options);
						texture.state.store(loaded ? Texture::State::kReady : Texture::State::kFailed);
					}

					if (com) {
						::CoUninitialize();
					}
				}

				std::mutex                  _lock;
				std::condition_variable_any _wake;
				std::deque<Request>         _queue;
				std::once_flag              _started;
				std::vector<std::jthread>   _threads;
			};
		}

		void Queue(Request a_request)
		{
			if (!a_request.texture) {
				return;
			}

			a_request.texture->state.store(Texture::State::kLoading);
			Workers::Get().Queue(std::move(a_request));
		}

		void Cancel(const Texture* a_texture)
		{
			Workers::Get().Cancel(a_texture);
		}
	}

	namespace Capture
	{
		namespace
		{
			std::mutex           g_lock;
			std::vector<Request> g_pending;

			void Finish(const Request& a_request, bool a_success)
			{
				if (!a_success)
					logger::warn("CaptureFrame: couldn't save {}", a_request.pathUtf8);
				if (a_request.callback)
					a_request.callback(a_request.pathUtf8.c_str(), a_success, a_request.userdata);
			}

			// Scaled, made opaque and saved off the render thread, as encoding a .png takes a while
			void Write(Request a_request, std::shared_ptr<DirectX::ScratchImage> a_pixels)
			{
				std::thread([request = std::move(a_request), pixels = std::move(a_pixels)]() mutable {
					const bool com = SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED));

					bool ok = true;
					if (pixels->GetMetadata().format != DXGI_FORMAT_R8G8B8A8_UNORM) {
						auto converted = std::make_shared<DirectX::ScratchImage>();
						ok             = SUCCEEDED(DirectX::Convert(*pixels->GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, *converted));
						pixels         = std::move(converted);
					}

					// The frame's alpha is whatever the game left in it, so it's dropped
					if (ok) {
						const auto* image = pixels->GetImage(0, 0, 0);
						for (std::size_t y = 0; y < image->height; ++y) {
							auto* row = image->pixels + y * image->rowPitch;
							for (std::size_t x = 0; x < image->width; ++x)
								row[x * 4 + 3] = 0xFF;
						}
					}

					const auto outW = static_cast<std::size_t>(request.outSize.x);
					const auto outH = static_cast<std::size_t>(request.outSize.y);
					if (ok && outW > 0 && outH > 0 && (outW != pixels->GetMetadata().width || outH != pixels->GetMetadata().height)) {
						auto resized = std::make_shared<DirectX::ScratchImage>();
						ok           = SUCCEEDED(DirectX::Resize(*pixels->GetImage(0, 0, 0), outW, outH, DirectX::TEX_FILTER_FANT, *resized));
						pixels       = std::move(resized);
					}

					if (ok) {
						std::error_code             ec;
						const std::filesystem::path path{ request.path };
						std::filesystem::create_directories(path.parent_path(), ec);
						ok = SUCCEEDED(DirectX::SaveToWICFile(*pixels->GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE, DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), path.c_str()));
					}

					Finish(request, ok);
					if (com)
						::CoUninitialize();
				}).detach();
			}
		}

		void Queue(Request a_request)
		{
			std::scoped_lock lock(g_lock);
			g_pending.push_back(std::move(a_request));
		}

		void OnFrame(ID3D11Device* a_device, ID3D11DeviceContext* a_context)
		{
			std::vector<Request> requests;
			{
				std::scoped_lock lock(g_lock);
				if (g_pending.empty())
					return;
				requests.swap(g_pending);
			}

			// What FUCK's UI is about to be drawn onto, so it's the frame as shown, less the UI
			ComPtr<ID3D11Texture2D> target;
			{
				ID3D11RenderTargetView* rtv = nullptr;
				a_context->OMGetRenderTargets(1, &rtv, nullptr);
				if (rtv) {
					ComPtr<ID3D11Resource> resource;
					rtv->GetResource(resource.GetAddressOf());
					resource.As(&target);
					rtv->Release();
				}
			}

			D3D11_TEXTURE2D_DESC desc{};
			if (target)
				target->GetDesc(&desc);
			if (!target || desc.SampleDesc.Count > 1) {
				for (const auto& request : requests)
					Finish(request, false);
				return;
			}

			// The display's pixels to the target's, as the UI can be drawn at another size than the frame
			const ImVec2 display = GetIO().DisplaySize;
			const float  sx      = display.x > 0.0f ? static_cast<float>(desc.Width) / display.x : 1.0f;
			const float  sy      = display.y > 0.0f ? static_cast<float>(desc.Height) / display.y : 1.0f;

			// A typeless or sRGB target is read as its plain format, as the bytes are what's shown. Anything wider is converted later
			DXGI_FORMAT format = desc.Format;
			if (DirectX::IsTypeless(format))
				format = DirectX::MakeTypelessUNORM(format);
			else if (DirectX::IsSRGB(format))
				format = DirectX::MakeLinear(format);

			for (auto& request : requests) {
				const bool whole = request.max.x <= request.min.x || request.max.y <= request.min.y;
				const auto x0    = whole ? 0u : static_cast<UINT>(std::clamp(request.min.x * sx, 0.0f, static_cast<float>(desc.Width)));
				const auto y0    = whole ? 0u : static_cast<UINT>(std::clamp(request.min.y * sy, 0.0f, static_cast<float>(desc.Height)));
				const auto x1    = whole ? desc.Width : static_cast<UINT>(std::clamp(request.max.x * sx, 0.0f, static_cast<float>(desc.Width)));
				const auto y1    = whole ? desc.Height : static_cast<UINT>(std::clamp(request.max.y * sy, 0.0f, static_cast<float>(desc.Height)));
				if (x1 <= x0 || y1 <= y0) {
					Finish(request, false);
					continue;
				}

				D3D11_TEXTURE2D_DESC stagingDesc{};
				stagingDesc.Width            = x1 - x0;
				stagingDesc.Height           = y1 - y0;
				stagingDesc.MipLevels        = 1;
				stagingDesc.ArraySize        = 1;
				stagingDesc.Format           = desc.Format;
				stagingDesc.SampleDesc.Count = 1;
				stagingDesc.Usage            = D3D11_USAGE_STAGING;
				stagingDesc.CPUAccessFlags   = D3D11_CPU_ACCESS_READ;

				ComPtr<ID3D11Texture2D> staging;
				if (FAILED(a_device->CreateTexture2D(&stagingDesc, nullptr, staging.GetAddressOf()))) {
					Finish(request, false);
					continue;
				}

				const D3D11_BOX box{ x0, y0, 0, x1, y1, 1 };
				a_context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, target.Get(), 0, &box);

				// Read back at once, which waits on the GPU. Fine for the odd capture
				auto                     pixels = std::make_shared<DirectX::ScratchImage>();
				D3D11_MAPPED_SUBRESOURCE mapped{};
				bool                     ok     = SUCCEEDED(pixels->Initialize2D(format, stagingDesc.Width, stagingDesc.Height, 1, 1)) &&
				                                  SUCCEEDED(a_context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
				if (ok) {
					const auto* image = pixels->GetImage(0, 0, 0);
					const auto  bytes = std::min<std::size_t>(image->rowPitch, mapped.RowPitch);
					for (UINT y = 0; y < stagingDesc.Height; ++y)
						std::memcpy(image->pixels + y * image->rowPitch, static_cast<const std::uint8_t*>(mapped.pData) + y * mapped.RowPitch, bytes);
					a_context->Unmap(staging.Get(), 0);
				}

				if (!ok) {
					Finish(request, false);
					continue;
				}
				Write(std::move(request), std::move(pixels));
			}
		}
	}
}
