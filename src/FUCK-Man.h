#pragma once

#include "FUCK-Settings.h"
#include "FUCK-Sidebar.h"
#include "FUCK-Styles.h"

struct WindowState;

class FUCKMan :
	public REX::Singleton<FUCKMan>,
	public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
	enum class PauseType : int
	{
		kNone = 0,
		kSoft = 1,
		kHard = 2
	};

	enum class JournalMenuType : int
	{
		kUnknown = 0,
		kSkyUIv5 = 1, // covers SkyUI v5 and Vanilla
		kSafe    = 2  // covers SkyUI v6
	};

	enum class InjectSystemMenuType : int
	{
		kYes            = 0,
		kControllerOnly = 1,
		kNo             = 2
	};

	struct FUCKConfig
	{
		ImVec2               windowPos{ 130.0f, 75.0f };
		ImVec2               windowSize{ 1120.0f, 880.0f };
		PauseType            globalPauseType{ PauseType::kNone };
		float                userScale{ 1.0f };
		bool                 sidebarOnRight{ false };
		InjectSystemMenuType injectSystemMenu{ InjectSystemMenuType::kControllerOnly };
		bool                 replaceHelpMenu{ false };
		bool                 injectSettingsSubmenu{ false };
		bool                 showSidebarFilter{ true };
		bool                 showSidebarFavourites{ true };
		bool                 groupFavourites{ true };
		std::string          currentFont{ "Default" };
		std::string          customSystemMenuName{ "$FUCK_Title" };
	};

	struct ToolOverrideState
	{
		bool        isFavourited = false;
		bool        isHidden     = false;
		std::string customName   = "";
		std::string customGroup  = "";
		int         sortOrder    = 0;
	};

	// Keyed by full path, so each nested group has its own
	struct GroupOverrideState
	{
		bool        isFavourited = false;
		std::string customName   = "";
		int         sortOrder    = 0;
	};

	// --- Sidebar (FUCK-Sidebar.cpp) ---
	std::string GetToolGroup(FUCK::ITool* a_tool);              // with the user's override, normalised
	std::string GetGroupDisplayName(const std::string& a_path);  // the user's name for it, or its last level

	// clang-format off
	const Sidebar::ToolLayout& GetToolLayout();  // rebuilds first, if anything changed
	void                       MarkLayoutDirty() { _layoutDirty = true; }
	void                       OnOverridesChanged() { MarkLayoutDirty(); SaveWorkspace(); }  // call after changing any overrides
	const std::string&         GetToolKey(FUCK::ITool* a_tool);
	const std::string&         GetToolLabel(FUCK::ITool* a_tool);
	int                        GetEntryOrder(const Sidebar::Entry& a_entry);  // the user's order, or its default
	// clang-format on

	// Moves a tool into a group, at a_index among the groups and tools at that level (not counting itself, past the end = last).
	// Only writes the orders that need to change
	void MoveTool(FUCK::ITool* a_tool, const std::string& a_group, std::size_t a_index);
	// The same, for a group among its own level
	void MoveGroup(const std::string& a_path, std::size_t a_index);
	// Moves a group and everything in it into another ("" for the top level), at a_index.
	// Names, favourites, and orders go with it. Returns false if it can't go there
	bool MoveGroupInto(const std::string& a_path, const std::string& a_parent, std::size_t a_index);
	// False if it's going into itself or its own subgroups, it's already there, or something would end up nested too deep
	bool CanMoveGroupInto(const std::string& a_path, const std::string& a_parent);
	// Sets a tool's group, relative to its own group after any group moves. It goes in its default place, and nothing's renumbered.
	// For moves the user makes, use MoveTool
	void SetToolGroup(FUCK::ITool* a_tool, const std::string& a_group);

	friend class SettingsTool;
	friend class ThemeEditorWindow;

	FUCKMan();

	// --- Tool & Window Registration ---
	void RegisterTool(FUCK::ITool* tool);
	void RegisterWindow(FUCK::IWindow* window);
	void UnregisterWindow(FUCK::IWindow* window);
	void RefreshTools();  // a plugin's tools changed name, group, or visibility. Safe from any thread

	// --- Rendering & Input ---
	bool ShouldRender() const;
	// Whether anything needs the VR helper's exclusive-focus panel: the main menu, or any open window without kPassInputToGame
	bool ShouldRenderExclusive() const;
	// Whether any kPassInputToGame window is open. These have their own always-on HUD panel in VR, separate from the exclusive one
	bool ShouldRenderPassthrough() const;
	// a_passthroughOnly draws just the kPassInputToGame windows, for the VR HUD panel. Everything else goes on the exclusive panel
	void Draw(bool a_passthroughOnly = false);
	void DrawClosingWindows(ImDrawData* a_drawData);  // kFadeIn windows fading out, after Render()
	bool ProcessAsyncInput(const RE::InputEvent* const* a_event);

	// --- State Queries ---
	bool IsInputBlocked(bool a_includeCamera = true) const;
	// The same, but ignores kPassKeyboardToGame windows
	bool IsKeyboardBlocked() const;

	// Applies pause, HUD, and blur requests now, in case nothing FUCK draws is open to do it
	void RefreshGameState() { UpdateGameState(); }
	bool IsCursorForced() const;
	bool IsIgnoringUserScale() const { return _isIgnoringUserScale; }
	bool HasWindowWithFlag(FUCK::WindowFlags a_flag) const;
	bool IsOpen() const { return _isOpen; }
	// Opened with the console already up, so the menu gets the input until the console closes or reopens
	bool IsOverConsole() const { return _isOpen && _overConsole; }
	// Whether a key press belongs to the open menu, not the plugin window being drawn
	bool IsMenuKey(ImGuiKey a_key) const;
	bool IsGameHUDHidden() const { return _isGameHUDHidden.load(); }  // the game's own HUD, see RefreshGameHUDState()

	// --- HUD widgets (kHideWithHUD), for HUD managers. Safe from any thread ---
	void  EnumerateHUDWidgets(void* a_userdata, void (*a_callback)(const char*, const char*, const char*, void*));
	void  SetWindowAlphaOverride(const char* a_pluginName, const char* a_windowId, float a_alpha);  // < 0 clears it
	float GetHUDWidgetAlpha(const FUCK::IWindow* a_win, FUCK::WindowFlags a_flags) const;        // the override, or 1

	// --- Menu Controls ---
	void Open();
	void Close();
	void Toggle();
	bool OpenTool(const char* a_pluginName, const char* a_toolName);  // Opens on a tool, or switches to it if already open

	// --- Settings & State ---
	void LoadSettings(const CSimpleIniA& a_ini);
	void SaveSettings(CSimpleIniA& a_ini);
	void ResetSettings();

	void LoadWorkspace();
	void ApplyDefaultWindow();  // The main window's default position and size, for the screen and font
	// Asks for the workspace to be saved, after half a second without changes or when the menu closes. Only writes changed files
	void SaveWorkspace();
	void FlushWorkspace(bool a_force = false);

	void Save();
	void SaveKeybinds();

	float GetActiveScale() const { return _activeScale; }

	// kEditable: scale and rotation of the window being drawn
	float GetCurrentWindowScale() const;
	float GetCurrentWindowRotation() const;
	float GetUserScale() const { return _cfg.userScale; }

	// UI scale: Ctrl + Scroll over the main window, or Ctrl and +, -, or 0. Taken on the input thread, so ImGui never sees them
	bool TakeScaleWheel(float a_wheel);
	bool TakeScaleKey(KEY a_key);
	void SetCurrentFont(const std::string& a_font);

	InjectSystemMenuType GetInjectSystemMenu() const { return _cfg.injectSystemMenu; }
	bool                 GetReplaceHelpMenu() const { return _cfg.replaceHelpMenu; }
	bool                 GetInjectSettingsSubmenu() const { return _cfg.injectSettingsSubmenu; }
	const char*          GetSystemMenuName() const { return _cfg.customSystemMenuName.c_str(); }
	JournalMenuType      GetJournalMenuType() const { return _journalMenuType; }
	void                 SetJournalMenuType(JournalMenuType type) { _journalMenuType = type; }

	// --- API Overrides ---
	void SetVanityBlocked(bool blocked);
	void SuspendRendering(bool suspend);
	void SetManualHardPause(bool paused);
	void SetManualSoftPause(bool paused);
	void SetVanityBlockedBy(const char* plugin, bool blocked);  // Counted per plugin (API v8+)
	void SetHardPauseBy(const char* plugin, bool paused);
	void SetSoftPauseBy(const char* plugin, bool paused);
	void SetForceCursor(bool force);

	// --- Menu Event Listeners ---
	void AddMenuListener(void* userdata, void (*callback)(const char*, bool, void*))
	{
		_menuListeners.push_back({ userdata, callback });
	}

	void RemoveMenuListener(void* userdata)
	{
		std::erase_if(_menuListeners, [userdata](const MenuListenerEntry& e) {
			return e.userdata == userdata;
		});
	}

	void DispatchMenuEvent(const char* menuName, bool opening)
	{
		// Copy so listeners can safely remove themselves during the callback
		auto listenersCopy = _menuListeners;
		for (auto& e : listenersCopy) {
			e.callback(menuName, opening, e.userdata);
		}
	}

	// --- Settings Listeners ---
	using SettingsCallback = void (*)(const char*, const char*, bool, void*);

	void AddSettingsListener(void* userdata, SettingsCallback callback) { _settingsListeners.push_back({ userdata, callback }); }

	void RemoveSettingsListener(void* userdata)
	{
		std::erase_if(_settingsListeners, [userdata](const SettingsListenerEntry& e) { return e.userdata == userdata; });
	}

	// After a plugin's INI or keybinds are saved. savedBy is nullptr when unknown
	void DispatchSettingsSaved(const char* pluginName, const char* savedBy, bool keybinds)
	{
		// Copy so listeners can safely remove themselves during the callback
		auto listenersCopy = _settingsListeners;
		for (auto& e : listenersCopy) {
			e.callback(pluginName, savedBy, keybinds, e.userdata);
		}
	}

	// --- Window Event Listeners ---
	struct WindowListenerEntry
	{
		void* userdata;
		void (*callback)(const char*, const char*, bool, void*);
	};
	std::vector<WindowListenerEntry> _windowListeners;

	void AddWindowListener(void* userdata, void (*callback)(const char*, const char*, bool, void*))
	{
		_windowListeners.push_back({ userdata, callback });
	}

	void RemoveWindowListener(void* userdata)
	{
		std::erase_if(_windowListeners, [userdata](const WindowListenerEntry& e) {
			return e.userdata == userdata;
		});
	}

	void DispatchWindowEvent(const char* pluginName, const char* windowId, bool opening)
	{
		auto listenersCopy = _windowListeners;
		for (auto& e : listenersCopy) {
			e.callback(pluginName, windowId, opening, e.userdata);
		}
	}

	bool IsPluginWindowOpen(const char* pluginName, const char* windowId) const
	{
		for (auto* win : _windows) {
			if (strcmp(win->PluginName(), pluginName) == 0 && strcmp(win->Id(), windowId) == 0) {
				return win->IsOpen();
			}
		}
		return false;
	}

	const char* GetCurrentRenderingPlugin() const { return _currentRenderingPlugin.c_str(); }

protected:
	EventResult ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;

private:
	// Chrome and content sizes, recalculated each Draw()
	struct LayoutMetrics
	{
		float  uiScale;
		float  textH;
		ImVec2 pad;  // the theme's window padding, at resolution scale

		float iconAspect;
		float chromeIconBaseH;  // = 20.0f * uiScale  (userScale intentionally excluded for chrome)
		float headerPadding;

		// Titlebar
		float titleH;
		float titleFontSize;
		float titleIconPadX;
		float titleIconNudgeY;
		float titleTextOffsetY;

		// Sidebar
		float sidebarWidth;
		float sidebarItemH;
		float sidebarFontSize;
		float sidebarIndent;
	};

	// --- Drawing (FUCK-Man.cpp) ---
	LayoutMetrics CalcLayoutMetrics() const;
	void          PushContentScale(const LayoutMetrics& a_m, bool a_ignoreUserScale = false);
	void          PopContentScale();
	void          DrawOverlays(const LayoutMetrics& a_m, bool a_menusHidden);
	void          DrawMainWindow(const LayoutMetrics& a_m);

	// --- Plugin windows (FUCK-Windows.cpp) ---
	void DrawPluginWindows(const LayoutMetrics& a_m, bool a_passthroughOnly, bool a_globalMouseClick);
	void UpdateEditableWindow(WindowState& a_state, const ImVec2& a_pos, const ImVec2& a_size, const ImVec2& a_margin, bool a_scalable, bool a_rotatable);
	void ResetEditableLayout(WindowState& a_state);
	bool DrawResetIcon(float a_rowHeight);

	struct PendingCommand
	{
		enum class Type
		{
			kAddTool,
			kAddWindow,
			kRemoveWindow,
			kRefreshTools
		} type;
		FUCK::ITool*   tool   = nullptr;
		FUCK::IWindow* window = nullptr;
	};

	std::mutex                  _pendingLock;
	std::vector<PendingCommand> _pendingCommands;

	// From OpenTool(). Applied as the menu opens or before its next frame, as the current tool may be the one asking
	std::atomic<FUCK::ITool*> _requestedTool = nullptr;
	FUCK::ITool*              _revealedTool  = nullptr;  // The tool it opened on, for the sidebar to scroll to

	// A copy of _windows for EnumerateHUDWidgets(), which other threads call
	std::mutex                  _snapshotLock;
	std::vector<FUCK::IWindow*> _windowSnapshot;

	// HUD managers' alpha overrides, keyed "PluginName|WindowId"
	mutable std::mutex _alphaLock;
	StringMap<float>   _alphaOverrides;

	void FlushPendingRegistrations();
	void WriteWorkspace();

	// --- Sidebar (FUCK-Sidebar.cpp) ---
	ImGuiID                 DrawSidebar(const SidebarMetrics& a_metrics, float a_height);
	void                    RebuildToolLayout();
	Sidebar::LevelBaselines ComputeLevelBaselines(const std::string& a_level, const std::vector<Sidebar::Entry>& a_entries);
	void                    RenumberLevel(const std::vector<Sidebar::Entry>& a_entries, const Sidebar::LevelBaselines& a_baselines);
	void                    SetEntryOrder(const Sidebar::Entry& a_entry, int a_order);
	void                    PlaceInLevel(const std::string& a_level, const Sidebar::Entry& a_entry, std::size_t a_index);
	void                    KeepShownOrder(const StringMap<std::vector<Sidebar::Entry>>& a_shown);
	std::string             GetNativeGroup(FUCK::ITool* a_tool);  // the tool's own group, after the user's group moves
	std::string             ApplyGroupMoves(const std::string& a_path) const;
	void                    UpdateGameState();
	bool                    IsWindowSuppressed(const FUCK::IWindow* win) const;
	bool                    IsBlocked(bool a_includeCamera, bool a_keyboard) const;
	void                    RefreshGameHUDState();

	struct MenuListenerEntry
	{
		void* userdata;
		void (*callback)(const char*, bool, void*);
	};

	std::vector<MenuListenerEntry> _menuListeners;

	struct SettingsListenerEntry
	{
		void*            userdata;
		SettingsCallback callback;
	};
	std::vector<SettingsListenerEntry> _settingsListeners;

	// clang-format off
	std::vector<FUCK::ITool*>      _tools;
	std::vector<FUCK::IWindow*>    _windows;
	std::set<std::string>          _pausedMenus;    // Under _gameStateLock
	std::mutex                     _gameStateLock;  // What UpdateGameState() has applied to the game
	// clang-format on

	StringMap<ToolOverrideState>  _toolOverrides;
	StringMap<GroupOverrideState> _groupOverrides;

	void SelectTool(FUCK::ITool* a_tool);

	FUCK::ITool* _activeTool      = nullptr;
	bool         _isOpen          = false;
	bool         _overConsole     = false;
	bool         _wasOpenLastDraw = false;
	bool         _menuTakesKeys   = false;  // only while plugin windows are drawn
	bool         _workspaceLoaded = false;

	Sidebar::ToolLayout _layout;
	bool                _layoutDirty = true;

	// Groups moved into others (old path, new path), so the sidebar can keep them open
	std::vector<std::pair<std::string, std::string>> _movedGroups;

	// Saved: where the user has moved groups, by the path plugins give them. Tools added later follow their group too
	StringMap<std::string> _groupMoves;

	bool                                  _workspaceDirty = false;
	std::chrono::steady_clock::time_point _workspaceDirtyAt{};

	JournalMenuType _journalMenuType{ JournalMenuType::kUnknown };

	// Game State
	bool _isGameHardPaused = false;
	bool _isGameSoftPaused = false;
	bool _isGameBlurred    = false;
	bool _isHudHidden      = false;
	bool _isVanityBlocked  = false;

	// Read from the HUD's mode on the UI thread, see RefreshGameHUDState()
	std::atomic<bool> _isGameHUDHidden{ false };
	std::atomic<bool> _hudReadQueued{ false };

	// clang-format off
	// API Driven Overrides
	bool _apiHardPause     = false;
	bool _apiSoftPause     = false;
	Set<std::string> _apiVanityBlockers;  // API v8's, on top of v7's single switches
	Set<std::string> _apiHardPausers;
	Set<std::string> _apiSoftPausers;
	bool _forceCursor      = false;
	bool _suspendRendering = false;
	// clang-format on

	// Config / Settings State
	FUCKConfig _cfg;
	FUCKConfig _def;

	float _activeScale         = 1.0f;
	bool  _isIgnoringUserScale = false;

	// clang-format off
	// Window Metrics
	bool   _pendingWindowRestore = false;
	bool   _windowIsDefault      = false;  // not moved or resized since the default was applied, so it adjusts if the font changes
	float  _defaultWidthScale    = 0.0f;   // the font's width scale at the time
	// clang-format on

	std::atomic<bool> _mainHovered{ false };  // as last drawn
	std::atomic<int>  _scaleSteps{ 0 };       // not yet applied
	std::atomic<bool> _scaleReset{ false };   // Ctrl + 0

	ImVec2 _lastSavedPos{ 0.0f, 0.0f };
	ImVec2 _lastSavedSize{ 0.0f, 0.0f };
	bool   _isCollapsed  = false;
	bool   _wasCollapsed = false;

	// Built-in Tools
	SettingsTool      _settingsTool;
	ThemeEditorWindow _themeEditorWindow;

	std::string _currentRenderingPlugin = "";
};
