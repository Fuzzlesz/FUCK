#pragma once

namespace ImGui
{
	// How an image is loaded, as FUCK::ImageRequest has it. With a cache path, a copy saved there earlier is loaded instead, and a
	// new one is saved after loading
	struct ImageOptions
	{
		float           scale   = 1.0f;
		std::uint32_t   maxSize = 0;
		bool            crop    = false;
		FUCK::ImageMask mask    = FUCK::ImageMask::kNone;
		ImVec4          backdrop{};
		std::wstring    cachePath;
	};

	struct Texture
	{
		// Background loads report their progress here. Anything else is drawn once loaded
		enum class State : std::uint8_t
		{
			kLoading,
			kReady,
			kFailed
		};

		// Atomic, as a background thread sets it while the frame reads it. Copyable, as icon textures are copied into their maps
		struct AtomicState
		{
			AtomicState() = default;
			AtomicState(const AtomicState& a_other) :
				value(a_other.load()) {}
			AtomicState& operator=(const AtomicState& a_other)
			{
				store(a_other.load());
				return *this;
			}

			State load() const { return value.load(std::memory_order_acquire); }
			void  store(State a_state) { value.store(a_state, std::memory_order_release); }

			std::atomic<State> value{ State::kReady };
		};

		Texture() = delete;
		Texture(std::wstring_view a_folder, std::wstring_view a_textureName);
		Texture(std::wstring_view a_path);

		virtual ~Texture();

		virtual bool Load(bool a_resizeToScreenRes = false);

		bool LoadWith(const ImageOptions& a_options);

		// Getters
		[[nodiscard]] const std::wstring&       GetPath() const { return path; }
		[[nodiscard]] ID3D11ShaderResourceView* GetSRView() const { return state.load() == State::kReady ? srView.Get() : nullptr; }
		[[nodiscard]] const ImVec2&             GetSize() const { return size; }
		[[nodiscard]] bool                      IsLoaded() const { return srView != nullptr; }

		// members
		std::wstring                           path{};
		ComPtr<ID3D11ShaderResourceView>       srView{ nullptr };
		std::shared_ptr<DirectX::ScratchImage> image{ nullptr };
		ImVec2                                 size{};
		AtomicState                            state{};

	private:
		bool LoadFile(const std::wstring& a_file, bool a_resizeToScreenRes, const ImageOptions& a_options);
		bool LoadDDS(const std::wstring& a_file, const ImageOptions& a_options);
		bool Arrange(const ImageOptions& a_options);
		bool CreateView();
	};

	// Loads textures on background threads, so a gallery can fill in without stalling the frame
	namespace ImageLoader
	{
		struct Request
		{
			std::shared_ptr<Texture> texture;
			ImageOptions             options;
			bool                     urgent = false;
		};

		// Queues the load and returns at once. The texture's state is kLoading until it's ready or has failed
		void Queue(Request a_request);

		// Drops a load that hasn't started. One already loading finishes and is freed with its last owner
		void Cancel(const Texture* a_texture);
	}

	// Saves parts of a frame to .png files, for FUCK::CaptureFrame()
	namespace Capture
	{
		struct Request
		{
			ImVec2       min{};
			ImVec2       max{};
			ImVec2       outSize{};
			std::wstring path;
			std::string  pathUtf8;  // handed back to the callback
			void*        userdata = nullptr;
			void (*callback)(const char*, bool, void*) = nullptr;
		};

		void Queue(Request a_request);

		// Takes what's queued from the render target being drawn to, before FUCK's UI is. Written out on a background thread
		void OnFrame(ID3D11Device* a_device, ID3D11DeviceContext* a_context);
	}
}
