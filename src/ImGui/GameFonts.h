#pragma once

// Converts the fonts the game's menus use (from fontconfig.txt) to TrueType, so FUCK's text can match any UI mod or language
namespace GameFonts
{
	enum class Face
	{
		kLight,   // $EverywhereFont
		kMedium,  // $EverywhereMediumFont
		kBold     // $EverywhereBoldFont
	};

	struct Font
	{
		std::string                name;               // The font's name in its library
		std::vector<std::uint8_t>  ttf;                // Empty if the font couldn't be found
		std::vector<ImWchar>       ranges;             // Every character the font has, for ImGui to load
		float                      widthPerEm = 0.0f;  // How wide a to z is per em, for comparing fonts. 0 if any are missing
	};

	// Gives every game font the built-in typeface's line height, per em. ImGui sizes fonts by that and the game by the em, so without this
	// they'd be the wrong size. Call before the first Get()
	void SetLineHeight(float a_perEm);

	// Loads all three faces the first time any is needed
	const Font& Get(Face a_face);
}
