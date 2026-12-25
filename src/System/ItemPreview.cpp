#include "System/ItemPreview.h"

namespace
{
	using FUCK::ItemMenus;

	// each plugin's ask, and every plugin's together
	struct Asks
	{
		Map<std::string, ItemMenus> plugins;
		ItemMenus                   menus = ItemMenus::kNone;

		void Set(const char* a_plugin, ItemMenus a_menus)
		{
			if (a_menus == ItemMenus::kNone)
				plugins.erase(a_plugin);
			else
				plugins.insert_or_assign(a_plugin, a_menus);

			menus = ItemMenus::kNone;
			for (const auto& [plugin, asked] : plugins)
				menus |= asked;
		}
	};

	Asks previewAsks;
	Asks cardAsks;

	// a 3D hide let go of with nothing loaded, in these menus, so the card's held hidden with it till the next item's asked for (LoadItem,
	// UpdateItem3D), as the two would come back together
	ItemMenus awaiting = ItemMenus::kNone;

	// the item menu open, as the magic menu can be open over the inventory's own load. none at a bench, whose 3D is its own
	ItemMenus OpenMenu()
	{
		auto ui = RE::UI::GetSingleton();
		if (ui && ui->IsMenuOpen(RE::CraftingMenu::MENU_NAME))
			return ItemMenus::kNone;
		if (ui && ui->IsMenuOpen(RE::MagicMenu::MENU_NAME))
			return ItemMenus::kMagic;
		return ItemMenus::kItems;
	}

	bool IsItemLoaded()
	{
		auto models = RE::Inventory3DManager::GetSingleton();
		if (!models)
			return false;

		return REL::Module::IsVR() ? !models->GetVRRuntimeData().loadedModels.empty() : !models->GetRuntimeData().loadedModels.empty();
	}

	// one still loading too, which finishes as the menu draws, so it showed for that frame
	void UnloadItem()
	{
		auto models = RE::Inventory3DManager::GetSingleton();
		if (!models)
			return;

		const auto& task = REL::Module::IsVR() ? models->GetVRRuntimeData().loadTask : models->GetRuntimeData().loadTask;
		if (IsItemLoaded() || task)
			models->UnloadInventoryItem();
	}

	// Replaces the menus' item load, so nothing loads while hidden. Installed on first use, leaving the game's own load till then.
	// Thank you myztikrice, from Show Player in Menus
	struct LoadItem
	{
		static void thunk(RE::Inventory3DManager* a_this, RE::InventoryEntryData* a_entry)
		{
			auto object = a_entry ? a_entry->object : nullptr;  // Not GetObject(), which windows.h renames
			awaiting    = ItemMenus::kNone;
			// the item menus' own, as the magic menu loads its spells its own way (MagicAccept)
			if (!object || previewAsks.menus & ItemMenus::kItems) {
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
		bool              cardFaded     = false;  // faded out here, so faded back in for SkyUI's prompts

		// shown again once the next item's loaded, so it comes back with it, unless its 3D is hidden still. a spell's loads apart, so
		// there's nothing to wait for
		void Hold(RE::GFxMovieView* a_view, ItemMenus a_menu)
		{
			if (a_view != view) {
				view          = a_view;
				cardHidden    = false;
				moreHUDHidden = false;
				cardFaded     = false;
			}

			const bool hide = (cardAsks.menus & a_menu) || (awaiting & a_menu);
			const bool wait = a_menu == ItemMenus::kItems && !(previewAsks.menus & a_menu);
			if (!view || (!hide && ((!cardHidden && !moreHUDHidden) || (wait && !IsItemLoaded()))))
				return;

			const auto setVisible = [](RE::GFxValue& a_clip, bool& a_hidden, bool hide) {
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

			// SkyUI's card holds the quantity slider, confirm messages, a list and renaming, which take the menu's input while up (its
			// InputHandler set), so it's shown for them, or the menu waits on one that can't be seen
			RE::GFxValue card;
			RE::GFxValue holder;
			bool         hideCard = hide;
			if (view->GetVariable(&card, "_root.Menu_mc.itemCard") && card.IsDisplayObject() && card.GetMember("_parent", &holder) && holder.IsDisplayObject()) {
				RE::GFxValue handler;
				hideCard = hide && !(card.GetMember("InputHandler", &handler) && !handler.IsUndefined() && !handler.IsNull());
				setVisible(holder, cardHidden, hideCard);
			} else if (view->GetVariable(&card, "_root.Menu_mc.ItemCard_mc") && card.IsDisplayObject()) {
				setVisible(card, cardHidden, hideCard);
			}
			if (hideCard && card.IsDisplayObject()) {
				card.Invoke("FadeOutCard");
				RE::GFxValue faded{ false };
				view->SetVariable("_root.Menu_mc._bItemCardFadedIn", faded, RE::GFxMovie::SetVarType::kNormal);
				cardFaded = true;
			} else if (hide && cardFaded && card.IsDisplayObject()) {
				card.Invoke("FadeInCard");
				RE::GFxValue faded{ true };
				view->SetVariable("_root.Menu_mc._bItemCardFadedIn", faded, RE::GFxMovie::SetVarType::kNormal);
				cardFaded = false;
			}

			RE::GFxValue moreHUD;
			if (view->GetVariable(&moreHUD, "_root.AHZItemCardContainer") && moreHUD.IsDisplayObject())
				setVisible(moreHUD, moreHUDHidden, hide);
		}
	};
	Cards cards;

	// The magic menu loads a spell's 3D apart from the item load, when its list asks for it on a hover. Its own handling runs even while
	// hidden, as plugins can follow the hover through it, with the spell let go after it and again as the menus draw (PostDisplay),
	// as it can finish loading in between. Registered as the menu's made, which this passes through, taking the menu's own in its place
	struct MagicAccept
	{
		using Processor = RE::FxDelegateHandler::CallbackProcessor;
		using Callback  = RE::FxDelegateHandler::CallbackFn;

		static inline Callback* original = nullptr;

		static void UpdateItem3D(const RE::FxDelegateArgs& a_params)
		{
			awaiting &= static_cast<ItemMenus>(~static_cast<int>(ItemMenus::kMagic));
			if (original)
				original(a_params);
			if (previewAsks.menus & ItemMenus::kMagic)
				UnloadItem();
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

			constexpr auto menu = std::is_same_v<T, RE::MagicMenu> ? ItemMenus::kMagic : ItemMenus::kItems;
			// one loaded before it was hidden
			if (previewAsks.menus & menu)
				UnloadItem();
			cards.Hold(a_this->uiMovie.get(), menu);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline constexpr std::size_t            idx{ 0x05 };
	};

	// Before a menu draws its 3D, so a spell that finished loading since its update isn't shown for a frame. The inventory too, which
	// still draws as it switches over to the magic menu, which loads the spell hovered as it's made
	template <class T>
	struct PostDisplay
	{
		static void thunk(T* a_this)
		{
			if (previewAsks.menus & OpenMenu())
				UnloadItem();
			func(a_this);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline constexpr std::size_t            idx{ 0x06 };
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
		stl::write_vfunc<RE::InventoryMenu, PostDisplay<RE::InventoryMenu>>();
		stl::write_vfunc<RE::MagicMenu, PostDisplay<RE::MagicMenu>>();
		logger::info("Installed item menu hooks");
	}
}

namespace ItemPreview
{
	void SetHidden(const char* a_plugin, ItemMenus a_preview, ItemMenus a_card)
	{
		if (!a_plugin)
			return;

		if (a_preview != ItemMenus::kNone)
			LoadItem::Install();
		if (a_preview != ItemMenus::kNone || a_card != ItemMenus::kNone)
			InstallMenuHooks();

		const auto open      = OpenMenu();
		const bool wasHidden = previewAsks.menus & open;
		previewAsks.Set(a_plugin, a_preview);
		cardAsks.Set(a_plugin, a_card);
		if (previewAsks.menus & open)
			UnloadItem();
		else if (wasHidden && !IsItemLoaded())
			awaiting |= open;
	}
}
