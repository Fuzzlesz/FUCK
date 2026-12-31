#pragma once

// ==================================================
// Sidebar
// ==================================================
// The main window's tool list: how tools are grouped, sorted, and drawn.
// FUCKMan owns the user's overrides, so the functions that change them are its own, defined in FUCK-Sidebar.cpp

namespace Sidebar
{
	// The gap between orders, so a moved entry can usually fit between its neighbours without renumbering
	inline constexpr int kOrderStep = 10000;

	// Max levels of nested groups. Deeper paths are folded into the last one
	inline constexpr int kMaxGroupDepth = 4;

	// One entry in a group: a tool, or a nested group
	struct Entry
	{
		FUCK::ITool* tool = nullptr;  // null for a group
		std::string  group;           // the nested group's full path

		bool IsGroup() const { return tool == nullptr; }
		bool operator==(const Entry&) const = default;
	};

	// A group's contents. Groups and tools share one order, so they can be mixed
	struct GroupNode
	{
		std::vector<Entry>        entries;  // groups and tools together, in display order
		std::vector<std::string>  groups;   // just the groups, in the same order
		std::vector<FUCK::ITool*> tools;    // just the tools, in the same order
	};

	// Keyed by group path, e.g. "Camera::Presets". "" is the top level
	using GroupTree = StringMap<GroupNode>;

	// Every sidebar tool sorted into its groups. Includes hidden tools, but not ones whose ShowInSidebar() is false. Shared by the
	// sidebar and Settings table, and only rebuilt when something changes.
	//
	// Each level is sorted by the user's order, or its default if they haven't moved it. The default is alphabetical at the
	// top level, and registration order inside groups. Nested groups go by their first registered tool
	struct ToolLayout
	{
		GroupTree                      tree;
		Map<FUCK::ITool*, std::string> keys;    // "Plugin|Name", the override key
		Map<FUCK::ITool*, std::string> labels;  // the user's name, or the tool's own
		Map<FUCK::ITool*, std::string> groups;  // the group it's in
		Map<FUCK::ITool*, int>         toolBaseline;
		Map<std::string, int>          groupBaseline;
		Map<FUCK::ITool*, std::size_t> registration;       // index in the registered tools
		Map<std::string, std::size_t>  groupRegistration;  // its earliest tool's, including nested ones
		std::uint32_t                  version = 0;        // goes up with every rebuild
	};

	// Where each entry in a level sits by default
	struct LevelBaselines
	{
		Map<FUCK::ITool*, int> tools;
		Map<std::string, int>  groups;

		int Of(const Entry& a_entry) const;
	};

	// --- Group paths ---
	// A path is its levels joined by "::", e.g. "Camera::Presets". Kept normalised, so they can be compared as strings
	inline constexpr std::string_view kGroupSeparator = "::";

	std::string              NormaliseGroupPath(std::string_view a_path);                   // trims levels, drops empty ones, and folds extra depth
	std::string              GetGroupParent(std::string_view a_path);                       // "" for a top-level group
	std::string              GetGroupLeaf(std::string_view a_path);                         // the last level's name
	int                      GetGroupDepth(std::string_view a_path);                        // 0 for a top-level group
	std::vector<std::string> GetGroupPrefixes(std::string_view a_path);                     // "A", "A::B", "A::B::C" for "A::B::C"
	bool                     IsInGroup(std::string_view a_path, std::string_view a_group);  // the group itself, or nested in it
	std::vector<std::string> SplitGroupPath(std::string_view a_path);                       // each level's name
	std::string              JoinGroupPath(const std::vector<std::string>& a_levels);

	// Adds a tool to its group, creating any missing levels
	void AddToGroupTree(GroupTree& a_tree, const std::string& a_path, FUCK::ITool* a_tool);
}

// The main window's measurements for the sidebar, at resolution scale
struct SidebarMetrics
{
	float uiScale;
	float iconAspect;
	float chromeIconBaseH;
	float sidebarWidth;
	float sidebarItemH;
	float sidebarFontSize;
	float sidebarIndent;
};
