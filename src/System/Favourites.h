#pragma once

#include "FUCK-Man.h"

namespace FUCK
{
	class FavouritesManager : public REX::Singleton<FavouritesManager>
	{
	public:
		void LoadFavourites(const std::string& a_pluginName);
		void SaveFavourites(const std::string& a_pluginName) const;

		const Set<std::string>& GetFavourites(const std::string& a_pluginName, const std::string& a_comboLabel);
		bool                    IsFavourited(const std::string& a_pluginName, const std::string& a_comboLabel, const std::string& a_edid);
		void                    ToggleFavourite(const std::string& a_pluginName, const std::string& a_comboLabel, const std::string& a_edid);
		void                    SetFavourite(const std::string& a_pluginName, const std::string& a_list, const std::string& a_name, bool a_favourite);

	private:
		std::string GetPath(const std::string& a_pluginName) const;

		// Map of Plugin Name -> Combo Label, or a plugin's own list name -> Set of EditorIDs, or the list's names
		StringMap<StringMap<Set<std::string>>> _favourites;
		Set<std::string>                       _loadedPlugins;
	};
}
