#include "System/ItemPreview.h"

namespace
{
	using FUCK::ItemMenus;

	// what each plugin asked for, and the total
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

	// menus where the 3D was let go of with nothing loaded. The card stays hidden until the next item's requested, so they come back together
	ItemMenus awaiting = ItemMenus::kNone;

	// the item menu that's open. checks magic first, as it can be open over the inventory. none at a bench, as its 3D is its own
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

	// also cancels one that's still loading, or it'd show for a frame
	void UnloadItem()
	{
		auto models = RE::Inventory3DManager::GetSingleton();
		if (!models)
			return;

		const auto& task = REL::Module::IsVR() ? models->GetVRRuntimeData().loadTask : models->GetRuntimeData().loadTask;
		if (IsItemLoaded() || task)
			models->UnloadInventoryItem();
	}

	// Replaces the menus' item load, so nothing loads while hidden. Only installed on first use.
	// Thank you myztikrice, from Show Player in Menus
	struct LoadItem
	{
		static void thunk(RE::Inventory3DManager* a_this, RE::InventoryEntryData* a_entry)
		{
			auto object = a_entry ? a_entry->object : nullptr;  // Not GetObject(), as windows.h renames it
			awaiting    = ItemMenus::kNone;
			// only for the item menus, as the magic menu loads its spells separately (MagicAccept)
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

	// SkyUI's card or the game's, plus moreHUD's. Hidden by visibility, and faded out so the next row fades it back in
	struct Cards
	{
		RE::GFxMovieView* view          = nullptr;
		bool              cardHidden    = false;
		bool              moreHUDHidden = false;
		bool              cardFaded     = false;  // faded out by us, so it can be faded back in for SkyUI's prompts

		// waits for the next item to load before showing it again, so they come back together. spells load separately, so there's no wait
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

			// SkyUI's card also has the quantity slider, confirm messages, lists, and renaming. Show it for those (InputHandler's set), or the
			// menu would wait on something you can't see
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

	// The magic menu loads a spell's 3D separately, when it's hovered. Let its handler run even while hidden, as plugins can follow the hover
	// through it, then unload the spell. Also unloaded in PostDisplay, as it can finish loading in between.
	// Replaces the menu's own callback as it registers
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

	// After the menu's own update, as that fades the card back in when the selection changes
	template <class T>
	struct AdvanceMovie
	{
		static void thunk(T* a_this, float a_interval, std::uint32_t a_currentTime)
		{
			func(a_this, a_interval, a_currentTime);

			constexpr auto menu = std::is_same_v<T, RE::MagicMenu> ? ItemMenus::kMagic : ItemMenus::kItems;
			// in case it loaded before being hidden
			if (previewAsks.menus & menu)
				UnloadItem();
			cards.Hold(a_this->uiMovie.get(), menu);
		}
		static inline REL::Relocation<decltype(thunk)> func;
		static inline constexpr std::size_t            idx{ 0x05 };
	};

	// Unload before a menu draws, in case a spell just finished loading. The inventory too, as it still draws while switching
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
