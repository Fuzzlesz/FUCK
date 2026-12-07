#include "System/ItemPreview.h"

namespace
{
	using Plugins = Set<std::string>;

	Plugins previewHiders;
	Plugins cardHiders;

	void SetAsk(Plugins& a_plugins, const char* a_plugin, bool a_hidden)
	{
		if (a_hidden)
			a_plugins.emplace(a_plugin);
		else
			a_plugins.erase(a_plugin);
	}

	bool IsItemLoaded()
	{
		auto models = RE::Inventory3DManager::GetSingleton();
		return models && !models->GetRuntimeData().loadedModels.empty();
	}

	// Replaces the menus' item load, so nothing loads while hidden. Installed on first use, leaving the game's own load till then.
	// Thank you myztikrice, from Show Player in Menus
	struct LoadItem
	{
		static void thunk(RE::Inventory3DManager* a_this, RE::InventoryEntryData* a_entry)
		{
			auto object = a_entry ? a_entry->object : nullptr;  // Not GetObject(), which windows.h renames
			if (!object || !previewHiders.empty()) {
				a_this->UnloadInventoryItem();
				return;
			}

			auto extra = a_entry->extraLists && !a_entry->extraLists->empty() ? a_entry->extraLists->front() : nullptr;
			a_this->LoadInventoryItem(object, extra);
		}

		static void Install()
		{
			static bool installed = false;
			if (std::exchange(installed, true))
				return;

			REL::Relocation<std::uintptr_t> target{ RELOCATION_ID(50884, 51757) };
			SKSE::GetTrampoline().write_branch<5>(target.address(), thunk);
			logger::info("Installed item preview hook");
		}
	};

	// SkyUI's card or the game's, and moreHUD's beside it. Hidden by their visibility, which the menus leave alone, and faded out too, so
	// the next row highlighted fades it back in as it would
	struct Cards
	{
		RE::GFxMovieView* view          = nullptr;
		bool              cardHidden    = false;
		bool              moreHUDHidden = false;

		// shown again once the next item's loaded, so it comes back with it. a spell has no item to wait for, as its 3D may be hidden still
		void Hold(RE::GFxMovieView* a_view, bool a_magic)
		{
			if (a_view != view) {
				view          = a_view;
				cardHidden    = false;
				moreHUDHidden = false;
			}

			const bool hide = !cardHiders.empty();
			if (!view || (!hide && ((!cardHidden && !moreHUDHidden) || (!a_magic && !IsItemLoaded()))))
				return;

			const auto setVisible = [hide](RE::GFxValue& a_clip, bool& a_hidden) {
				RE::GFxValue::DisplayInfo info;
				a_clip.GetDisplayInfo(&info);
				if (hide && info.GetVisible()) {
					info.SetVisible(false);
					a_clip.SetDisplayInfo(info);
					a_hidden = true;
				} else if (!hide && a_hidden) {
					info.SetVisible(true);
					a_clip.SetDisplayInfo(info);
					a_hidden = false;
				}
			};

			RE::GFxValue card;
			RE::GFxValue holder;
			if (view->GetVariable(&card, "_root.Menu_mc.itemCard") && card.IsDisplayObject() && card.GetMember("_parent", &holder) && holder.IsDisplayObject()) {
				setVisible(holder, cardHidden);
			} else if (view->GetVariable(&card, "_root.Menu_mc.ItemCard_mc") && card.IsDisplayObject()) {
				setVisible(card, cardHidden);
			}
			if (hide && card.IsDisplayObject()) {
				card.Invoke("FadeOutCard");
				RE::GFxValue faded{ false };
				view->SetVariable("_root.Menu_mc._bItemCardFadedIn", faded, RE::GFxMovie::SetVarType::kNormal);
			}

			RE::GFxValue moreHUD;
			if (view->GetVariable(&moreHUD, "_root.AHZItemCardContainer") && moreHUD.IsDisplayObject())
				setVisible(moreHUD, moreHUDHidden);
		}
	};
	Cards cards;

	// The magic menu loads a spell's 3D apart from the item load, when its list asks for it on a hover. That ask is let go while hidden,
	// so nothing loads to show for a frame. Registered as the menu's made, which this passes through, taking the menu's own in its place
	struct MagicAccept
	{
		using Processor = RE::FxDelegateHandler::CallbackProcessor;
		using Callback  = RE::FxDelegateHandler::CallbackFn;

		static inline Callback* original = nullptr;

		static void UpdateItem3D(const RE::FxDelegateArgs& a_params)
		{
			if (!previewHiders.empty()) {
				if (IsItemLoaded())
					RE::Inventory3DManager::GetSingleton()->UnloadInventoryItem();
				return;
			}
			if (original)
				original(a_params);
		}

		struct Through : Processor
		{
			Processor* processor = nullptr;

			void Process(const RE::GString& a_name, Callback* a_method) override
			{
				if (std::string_view(a_name.c_str()) == "UpdateItem3D") {
					original = a_method;
					a_method = UpdateItem3D;
				}
				processor->Process(a_name, a_method);
			}
		};

		static void thunk(RE::MagicMenu* a_this, Processor* a_processor)
		{
			Through through;
			through.processor = a_processor;
			func(a_this, &through);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline constexpr std::size_t            idx{ 0x01 };
	};

	// After the menu's own update, as it fades the card back in as the selection changes
	template <class T>
	struct AdvanceMovie
	{
		static void thunk(T* a_this, float a_interval, std::uint32_t a_currentTime)
		{
			func(a_this, a_interval, a_currentTime);
			// a spell loaded before it was hidden
			if constexpr (std::is_same_v<T, RE::MagicMenu>) {
				if (!previewHiders.empty() && IsItemLoaded())
					RE::Inventory3DManager::GetSingleton()->UnloadInventoryItem();
			}
			cards.Hold(a_this->uiMovie.get(), std::is_same_v<T, RE::MagicMenu>);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline constexpr std::size_t            idx{ 0x05 };
	};

	void InstallMenuHooks()
	{
		static bool installed = false;
		if (std::exchange(installed, true))
			return;

		stl::write_vfunc<RE::InventoryMenu, AdvanceMovie<RE::InventoryMenu>>();
		stl::write_vfunc<RE::BarterMenu, AdvanceMovie<RE::BarterMenu>>();
		stl::write_vfunc<RE::ContainerMenu, AdvanceMovie<RE::ContainerMenu>>();
		stl::write_vfunc<RE::GiftMenu, AdvanceMovie<RE::GiftMenu>>();
		stl::write_vfunc<RE::MagicMenu, AdvanceMovie<RE::MagicMenu>>();
		stl::write_vfunc<RE::MagicMenu, MagicAccept>();
		logger::info("Installed item menu hooks");
	}
}

namespace ItemPreview
{
	void SetHidden(const char* a_plugin, bool a_preview, bool a_card)
	{
		if (!a_plugin)
			return;

		if (a_preview) {
			LoadItem::Install();
			if (previewHiders.empty()) {
				if (auto models = RE::Inventory3DManager::GetSingleton())
					models->UnloadInventoryItem();
			}
		}
		if (a_preview || a_card)
			InstallMenuHooks();

		SetAsk(previewHiders, a_plugin, a_preview);
		SetAsk(cardHiders, a_plugin, a_card);
	}
}
