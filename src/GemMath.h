// Soul Gem Hub - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE.txt and the notice at the top of main.cpp.
//
// The game-free part, so tests/testgems.cpp checks it off the game (PC Runner\plugin build.py builds and runs it):
//   text      Lower, SameText, Trim, BareName - a model path as the plugin compares it
//   light     CutoffFor, IslReach, PlainAt - Illuminated's LightMath.h, the same numbers; KeyAt - Truman's KeyframeSequence maths
//   gems      which gem a model is, its color (ColorSum: off its texture pixels) and its strength
//   settings  SoulGemHub\Settings.ini as one table, its reader and its writer; ColorAt - the menu's color choices and "Light color"
//   permits   Fingerprint, BlockedModOf - the gem mods not lit until their authors allow it (GemPermissions.h)

#pragma once

#include "GemGlowColors.h"
#include "GemMeasuredColors.h"
#include "GemPermissions.h"
#include "GemSeenColors.h"
#include "AdvancedSettings.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <istream>
#include <iterator>
#include <ranges>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Gems
{
	// ------------------------------------------------------------------ text
	[[nodiscard]] inline std::string Lower(std::string_view a_text)
	{
		std::string out(a_text);
		std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return out;
	}

	[[nodiscard]] inline bool SameText(std::string_view a, std::string_view b) noexcept
	{
		return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) {
			return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
		});
	}

	[[nodiscard]] inline std::string_view Trim(std::string_view a_text) noexcept
	{
		constexpr std::string_view kSpace = " \t\r\n";
		const auto                 first = a_text.find_first_not_of(kSpace);
		if (first == std::string_view::npos) {
			return {};
		}
		return a_text.substr(first, a_text.find_last_not_of(kSpace) - first + 1);
	}

	// a model path as the game or a record writes it ("Clutter\SoulGem\SoulGemGrand01Full.nif", "meshes/...") -> its file
	// name in lower case ("soulgemgrand01full.nif")
	[[nodiscard]] inline std::string BareName(std::string_view a_model)
	{
		const auto cut = a_model.find_last_of("\\/");
		return Lower(cut == std::string_view::npos ? a_model : a_model.substr(cut + 1));
	}

	// does a Light Placer formIDs token ("0x2e4ff~skyrim.esm", "0002e4ff~skyrim.esm" - lower case) name the form a_local of a_plugin
	// (lower case)? An editor ID token is matched apart. Only the low 24 bits count.
	[[nodiscard]] inline bool TokenNamesForm(std::string_view a_token, std::string_view a_plugin, std::uint32_t a_local) noexcept
	{
		const auto tilde = a_token.find('~');
		if (tilde == std::string_view::npos || a_token.substr(tilde + 1) != a_plugin) {
			return false;
		}
		auto hex = a_token.substr(0, tilde);
		if (hex.starts_with("0x")) {
			hex.remove_prefix(2);
		}
		std::uint32_t v = 0;
		const auto [end, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), v, 16);
		return !hex.empty() && ec == std::errc{} && end == hex.data() + hex.size() && (v & 0x00FFFFFF) == (a_local & 0x00FFFFFF);
	}

	// a whole model path as the plugin compares one: lower case, backslashes, no leading backslash or "meshes\"
	// ("Meshes/DLC01/Clutter/X.nif" -> "dlc01\clutter\x.nif")
	[[nodiscard]] inline std::string NormalPath(std::string_view a_model)
	{
		std::string out = Lower(a_model);
		std::ranges::replace(out, '/', '\\');
		while (out.starts_with('\\')) {
			out.erase(0, 1);
		}
		if (out.starts_with("meshes\\")) {
			out.erase(0, 7);
		}
		return out;
	}

	// ------------------------------------------------------------------ light (Illuminated's LightMath.h, the same numbers)
	inline constexpr float kK = 3918.88f;  // the cutoff constant every config of ours is written with (0.8 * 69.99²)
	inline constexpr float kGemSize = 1.0f;
	// never 1: Community Shaders reads a cutoff of exactly 1 as "use the default" (0.05) and draws the light ~8x farther
	inline constexpr float kLowestCutoff = 0.01f, kHighestCutoff = 0.99f;

	// cutoff = K * fade / (reach² + size²)
	[[nodiscard]] inline float CutoffFor(float a_fade, float a_reach, float a_size = kGemSize) noexcept
	{
		return std::clamp(kK * a_fade / (a_reach * a_reach + a_size * a_size), kLowestCutoff, kHighestCutoff);
	}

	// how far an inverse-square light reaches: reach² = K * fade / cutoff - size²
	[[nodiscard]] inline float IslReach(float a_fade, float a_cutoff, float a_size = kGemSize) noexcept
	{
		if (a_cutoff <= 0.0f || a_fade <= 0.0f) {
			return 0.0f;
		}
		return std::sqrt((std::max)(kK * a_fade / a_cutoff - a_size * a_size, 0.0f));
	}

	// the same light drawn by the game's own lighting (ENB, Vanilla): Dynamic Wards' house light - a reach of 133 drawn at
	// radius 178 with fade 1.14 - never shorter than the radius already stated
	struct Plain
	{
		float fade{ 0.0f }, radius{ 0.0f };
	};
	[[nodiscard]] inline Plain PlainAt(float a_fade, float a_radius, float a_reach) noexcept
	{
		constexpr float kPlainReach = 178.0f / 133.0f, kPlainFade = 1.14f;
		return { a_fade * kPlainFade, (std::max)(a_radius, a_reach * kPlainReach) };
	}

	// A fade controller's value at a_time: Truman's KeyframeSequence::Interpolate (RE::Light, controller.h, GPL-3.0; his
	// permission, credited) - step (0), linear (1) or cubic Hermite with no tangents (2). a_keys sorted by time; empty gives 0.
	[[nodiscard]] inline float KeyAt(std::span<const std::pair<float, float>> a_keys, int a_interpolation, float a_time) noexcept
	{
		if (a_keys.empty()) {
			return 0.0f;
		}
		const auto next = std::ranges::upper_bound(a_keys, a_time, {}, &std::pair<float, float>::first);
		if (next == a_keys.begin()) {
			return a_keys.front().second;
		}
		if (next == a_keys.end()) {
			return a_keys.back().second;
		}
		const auto& [t0, v0] = *std::prev(next);
		const auto& [t1, v1] = *next;
		const float dt = t1 - t0;
		if (dt <= 0.0f || a_interpolation == 0) {
			return v0;
		}
		const float u = (a_time - t0) / dt;
		if (a_interpolation == 1) {
			return (1.0f - u) * v0 + u * v1;
		}
		const float u2 = u * u, u3 = u2 * u;
		return (2.0f * u3 - 3.0f * u2 + 1.0f) * v0 + (-2.0f * u3 + 3.0f * u2) * v1;
	}

	// the soft pulse: the light breathes 10% either side of its strength over 4.5 s, as Illuminated's soul gem rows did. These and the values
	// below are the Advanced Settings file's defaults
	inline constexpr float       kPulseSeconds = 4.5f;
	inline constexpr float       kPulseSwing = 0.1f;
	inline constexpr std::size_t kMaxLitGems = 24;  // the most gem lights at once - the nearest gems
	// on Vanilla lighting a gem's light read too dark at the default, so it is drawn this much brighter there
	inline constexpr float kVanillaBoost = 1.25f;

	// the Advanced Settings file's values (AdvancedSettings.h), read once when the game starts (Settings.cpp LoadAdvanced) before any light
	// is made, and only read after; strength is a brightness per gem kind (Kind order) on top of the menu's Brightness
	struct Tuning
	{
		std::size_t          maxLit{ kMaxLitGems };
		float                pulseSwing{ kPulseSwing };
		float                pulseSeconds{ kPulseSeconds };
		float                vanillaBoost{ kVanillaBoost };
		std::array<float, 9> strength{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
	};
	inline Tuning gTuning{};

	// "<title> - Advanced Settings.ini" (shipped) and "... - Custom.ini" (the player's) in the mod's SKSE folder
	inline constexpr std::string_view kAdvancedTitle = "Illuminated - Soul Gem Hub";

	// in Tuning's order
	inline constexpr std::array<AdvancedSettings::Knob, 13> kAdvancedKnobs{ {
		{ "Performance", "MaxLitGems", "How many soul gems nearest the player get a light at once.", 24.0f, 1.0f, 64.0f, true, true },
		{ "Flicker", "PulseSwing", "How much a gem's light breathes either side of its strength: 0.1 is 10 percent, 0 steady.", 0.1f, 0.0f,
			0.5f, false, true },
		{ "Flicker", "PulseSeconds", "How many seconds one breath of the soft pulse takes.", 4.5f, 1.0f, 20.0f, false, false },
		{ "Vanilla and ENB", "VanillaBoost", "How much brighter every gem's light is drawn on Vanilla lighting, where it reads darker.", 1.25f, 0.5f, 3.0f,
			false, false },
		{ "Brightness and Reach", "PettyBrightness", "Brightness of petty soul gems' lights, on top of the menu's Brightness: 1 as made.", 1.0f, 0.25f, 4.0f,
			false, false },
		{ "Brightness and Reach", "LesserBrightness", "Brightness of lesser soul gems' lights: 1 as made.", 1.0f, 0.25f, 4.0f, false, false },
		{ "Brightness and Reach", "CommonBrightness", "Brightness of common soul gems' lights: 1 as made.", 1.0f, 0.25f, 4.0f, false, false },
		{ "Brightness and Reach", "GreaterBrightness", "Brightness of greater soul gems' lights: 1 as made.", 1.0f, 0.25f, 4.0f, false, false },
		{ "Brightness and Reach", "GrandBrightness", "Brightness of grand soul gems' lights: 1 as made.", 1.0f, 0.25f, 4.0f, false, false },
		{ "Brightness and Reach", "BlackBrightness", "Brightness of black soul gems' lights: 1 as made.", 1.0f, 0.25f, 4.0f, false, false },
		{ "Brightness and Reach", "NamedGemBrightness", "Brightness of the named quest gems' and the Paragons' lights: 1 as made.", 1.0f, 0.25f, 4.0f, false, false },
		{ "Brightness and Reach", "StarBrightness", "Brightness of Azura's Star and the Black Star, on top of the menu's Stars slider: 1 as made.", 1.0f, 0.25f,
			4.0f, false, true },
		{ "Brightness and Reach", "SoulCairnBrightness", "Brightness of the Soul Cairn's gem bowl and chunks: 1 as made.", 1.0f, 0.25f, 4.0f, false, false },
	} };

	// the file's values (one per knob, in its order) as the tuning they set
	[[nodiscard]] inline Tuning TuningOf(std::span<const float> a_values) noexcept
	{
		const auto at = [&](std::size_t a_i) { return a_i < a_values.size() ? a_values[a_i] : kAdvancedKnobs[a_i].def; };
		Tuning     t{ static_cast<std::size_t>(std::lround((std::max)(at(0), 1.0f))), at(1), at(2), at(3), {} };
		for (std::size_t i = 0; i < t.strength.size(); ++i) {
			t.strength[i] = at(4 + i);
		}
		return t;
	}

	[[nodiscard]] inline float PulseAt(float a_seconds) noexcept
	{
		const float                                  seconds = gTuning.pulseSeconds, swing = gTuning.pulseSwing;
		const std::array<std::pair<float, float>, 3> keys{ { { 0.0f, 1.0f - swing }, { seconds / 2.0f, 1.0f + swing }, { seconds, 1.0f - swing } } };
		const float                                  t = std::fmod(std::fabs(a_seconds), seconds);
		return KeyAt(keys, 2, t);
	}

	// ------------------------------------------------------------------ gems
	// how strong a gem's light is: the petty to grand gems step up, the named quest gems shine as a grand one, the two stars and
	// the Soul Cairn's bowl and chunks the most
	enum class Kind : std::uint8_t
	{
		kPetty,
		kLesser,
		kCommon,
		kGreater,
		kGrand,
		kBlack,
		kNamed,
		kStar,
		kCairn,
	};
	inline constexpr std::size_t kKinds = 9;
	static_assert(std::tuple_size_v<decltype(Tuning::strength)> == kKinds, "a brightness for every gem kind");

	struct Strength
	{
		float fade{ 0.0f }, cutoff{ 0.0f };
	};
	// the sizes still step up, but half as far apart as Illuminated's rows were (his look: small gems lit too little, big ones too
	// much): on Community Shaders a petty gem reaches about 56 units, a grand one about 81
	inline constexpr std::array<Strength, kKinds> kStrength{ {
		{ 0.382f, 0.4752f },  // petty
		{ 0.466f, 0.4751f },  // lesser
		{ 0.551f, 0.475f },   // common
		{ 0.678f, 0.475f },   // greater
		{ 0.805f, 0.475f },   // grand
		{ 0.805f, 0.475f },   // black
		{ 0.805f, 0.475f },   // a named quest gem
		{ 1.285f, 0.475f },   // Azura's Star, the Black Star
		{ 1.285f, 0.475f },   // the Soul Cairn's gem bowl and chunks
	} };

	// whose gem it is: what decides its color
	enum class Family : std::uint8_t
	{
		kGame,       // the game's own gem models (or one this mod does not know)
		kPraedys,    // Praedy's Soul Gems' filled gems (and Subtle Soul Gems' copies of them)
		kRustic,     // Rustic Soul Gems (both downloads)
		kNamed,      // a quest gem with a model of its own
		kStar,       // Azura's Star, the Black Star
		kSoulCairn,  // the Soul Cairn's gem bowl, chunks and portal bowl
		kParagon,    // Dawnguard's five Paragons, the Forgotten Vale's portal gems
	};

	using Rgb = std::array<std::uint8_t, 3>;

	// a color choice the menu offers for one gem mod's gems (kHisColors), in Settings::side order
	enum class ColorChoice : std::uint8_t
	{
		kNone,
		kNeVP,    // NeV-P Extreme Crystals: the gem's color or its flare glow
		kRemRem,  // Remastered Remastered's black gem: blue or pink
		kRustic,  // Rustic Soul Gems' black gem: purple, green or blue
		kCount,
	};
	inline constexpr std::size_t kColorChoices = static_cast<std::size_t>(ColorChoice::kCount) - 1;

	struct Look
	{
		Family             family{ Family::kGame };
		Kind               kind{ Kind::kGrand };
		Rgb                rgb{ 255, 255, 255 };
		ColorChoice        choice{ ColorChoice::kNone };  // its mod's color choice: rgb is the first side, second and third the others
		Rgb                second{ 255, 255, 255 };
		std::optional<Rgb> glow{};               // its own glow where that is not rgb (GemGlowColors.h): the "Light color" default
		bool               glowAlways{ false };  // that glow on "Author pick" too
		bool               blackStar{ false };   // a star: the Black Star (its own light switch), else Azura's Star
		bool               named{ false };       // a named quest gem, on its own model or a plain gem's (its own light switch)
		std::optional<Rgb> gemRgb{};             // a star: the color of the gem it holds, the "Star light" Gem choice
		bool               exact{ false };       // a color taken as given (an author's picture): never made richer
		std::optional<Rgb> third{};              // a color choice's third side
	};

	// the six sizes as a gem model names them, in Kind order
	inline constexpr std::array<std::string_view, 6> kSizeWords{ "petty", "lesser", "common", "greater", "grand", "black" };

	// Each family's color per size (petty, lesser, common, greater, grand, black): the color the gem shows is the light's color.
	// Praedy's gems show their own textures' sky blue (the black gem purple); their glow's animated pink lights only where the gems
	// light themselves (ENB, Community Shaders' particle lights), never under our light. Rustic's gems each wear their own
	// texture color (the 1K and 2K downloads within 15° of each other). The game's own gems: their textures as the model read gives
	// them (soulgemcommon pale -> pale blue, soulgemgrand teal, soulgemblack purple); in game the game's family, Rustic and the stars
	// read theirs off the model (ColorFromModel) and these rows stand only when nothing reads
	inline constexpr std::array<Rgb, 6> kGameRgb{ { { 152, 210, 255 }, { 152, 210, 255 }, { 152, 210, 255 }, { 83, 255, 234 },
		{ 83, 255, 234 }, { 184, 132, 255 } } };
	inline constexpr std::array<Rgb, 6> kPraedysRgb{ { { 42, 196, 255 }, { 50, 190, 255 }, { 44, 189, 255 }, { 40, 183, 255 },
		{ 42, 183, 255 }, { 154, 44, 255 } } };
	inline constexpr std::array<Rgb, 6> kRusticRgb{ { { 128, 179, 255 }, { 76, 193, 255 }, { 127, 93, 255 }, { 26, 181, 255 },
		{ 25, 239, 255 }, { 155, 119, 255 } } };

	struct NamedModel
	{
		std::string_view path;  // the model as NormalPath writes it (a copy under another folder - a mod's decor - is not it)
		Family           family{};
		Kind             kind{};
		Rgb              rgb;
	};
	// the game's own gems by size, worn as given: MultiLayer Parallax's Vanilla Colors file with the changes below - only the greater
	// is blue, the grand the pink-purple of CS Lights for Vayura's greater and grand
	inline constexpr std::array<Rgb, 6> kGameSetRgb{ { { 215, 176, 255 }, { 194, 137, 255 }, { 165, 81, 255 }, { 114, 125, 255 },
		{ 220, 130, 255 }, { 156, 103, 255 } } };
	// on ENB and Vanilla the game's greater and grand show baby blue
	inline constexpr Rgb kGameBabyBlue{ 137, 207, 240 };
	// the game's Soul Cairn bowl and chunks, worn as given: the bright pink of CS Lights for Vayura
	inline constexpr Rgb kGameCairnRgb{ 255, 135, 210 };

	// the gems and pieces known by their own model, each in its own textures' color: the named gems' models are Praedy's Soul Gems'
	// files (soulgemdb = the full Soul Essence Gem), sky blue like its filled gems; the Soul Cairn's bowl and chunk his pink
	// The Paragons' colors are CS Light's set made by eye for these models until a still of each is read: their effect shells' own colors
	// (red, yellow, teal) sit over a body glowing blue, so neither part alone is what the gem shows
	inline constexpr std::array<NamedModel, 12> kNamedModels{ {
		{ "clutter\\soulgem\\soulgemarniel.nif", Family::kNamed, Kind::kNamed, { 133, 194, 255 } },      // Arniel's warped gems
		{ "clutter\\soulgem\\soulgemmalyn.nif", Family::kNamed, Kind::kNamed, { 131, 200, 255 } },       // Malyn's Black Soul Gem
		{ "clutter\\soulgem\\soulgemwylandriah.nif", Family::kNamed, Kind::kNamed, { 134, 201, 255 } },  // Wylandriah's Soul Gem
		{ "clutter\\soulgem\\soulgemdb.nif", Family::kNamed, Kind::kNamed, { 136, 136, 255 } },
		{ "dlc01\\clutter\\dlc01soulgembowlfull.nif", Family::kSoulCairn, Kind::kCairn, { 255, 135, 210 } },
		{ "dlc01\\clutter\\dlc01soulgemchunk01.nif", Family::kSoulCairn, Kind::kCairn, { 255, 135, 210 } },
		{ "dlc01\\dungeons\\castle\\animated\\scportalbowl\\casscportalbowl01.nif", Family::kSoulCairn, Kind::kNamed, { 170, 90, 255 } },  // the portal's bowl
		{ "dlc01\\clutter\\animated\\portalgem01\\portalgemwhite01.nif", Family::kParagon, Kind::kNamed, { 211, 209, 234 } },              // Diamond
		{ "dlc01\\clutter\\animated\\portalgem01\\portalgempurple01.nif", Family::kParagon, Kind::kNamed, { 126, 0, 150 } },               // Amethyst
		{ "dlc01\\clutter\\animated\\portalgem01\\portalgemorange01.nif", Family::kParagon, Kind::kNamed, { 216, 96, 70 } },               // Ruby
		{ "dlc01\\clutter\\animated\\portalgem01\\portalgemgreen01.nif", Family::kParagon, Kind::kNamed, { 217, 224, 45 } },               // Emerald
		{ "dlc01\\clutter\\animated\\portalgem01\\portalgemblue01.nif", Family::kParagon, Kind::kNamed, { 70, 125, 216 } },                // Sapphire
	} };

	// each star wears its body's color, not its glowing stripes' (his 393 answer): the game's own textures read as a whole
	// (azurastarlite.dds a pale aqua, the dark azurastar.dds a cool white); in game a star is read off the model that wins it
	inline constexpr Rgb kAzurasStarRgb{ 215, 255, 253 };
	inline constexpr Rgb kBlackStarRgb{ 222, 228, 255 };
	// the gem a star holds ("Star light" on Gem): the colored part of its texture; the game's Black Star's dark gem reads pale
	// there, so it wears his own call for it, purple
	inline constexpr Rgb kAzurasStarGemRgb{ 157, 255, 252 };
	inline constexpr Rgb kBlackStarGemRgb{ 170, 90, 255 };

	// which star a model is: Azura's Star wears azurastarlite.nif, the Black Star azurastar.nif - so a gem mod's own star records
	// (Andrealletius Soul Gem Overhaul's Drained ... Flawless stars) are stars too, not only the game's two records
	enum class StarModel : std::uint8_t
	{
		kNone,
		kAzura,
		kBlack,
	};
	[[nodiscard]] inline StarModel StarOf(std::string_view a_model)
	{
		const auto path = NormalPath(a_model);
		return path == "clutter\\daedric\\azurastarlite.nif" ? StarModel::kAzura :
		       path == "clutter\\daedric\\azurastar.nif"     ? StarModel::kBlack :
		                                                       StarModel::kNone;
	}

	[[nodiscard]] inline const Rgb& SizeRgb(const std::array<Rgb, 6>& a_family, Kind a_kind) noexcept
	{
		return a_family[std::min<std::size_t>(static_cast<std::size_t>(a_kind), 5)];
	}

	// the size a gem model's name carries ("soulgemgrand01full.nif", "soulgemblack_full.nif" -> grand, black), or none
	[[nodiscard]] inline std::optional<Kind> SizeOfName(std::string_view a_bare) noexcept
	{
		constexpr std::string_view kStem = "soulgem";
		if (!a_bare.starts_with(kStem)) {
			return std::nullopt;
		}
		const auto rest = a_bare.substr(kStem.size());
		for (std::size_t i = 0; i < kSizeWords.size(); ++i) {
			if (rest.starts_with(kSizeWords[i])) {
				return static_cast<Kind>(i);
			}
		}
		return std::nullopt;
	}

	// the look a model gives its gem; none = not a model of ours to judge (the caller uses the game's look for the gem's size).
	// a_rusticLoaded: Rustic Soul Gems' plugin is in the load order (its "_full" models; another mod may ship the same names)
	[[nodiscard]] inline std::optional<Look> LookOfModel(std::string_view a_model, bool a_rusticLoaded)
	{
		const auto path = NormalPath(a_model);
		for (const auto& n : kNamedModels) {
			if (path == n.path) {
				return Look{ n.family, n.kind, n.rgb };
			}
		}
		const auto bare = BareName(path);
		const auto size = SizeOfName(bare);
		if (!size) {
			return std::nullopt;
		}
		if (bare.find("01full") != std::string::npos) {  // Praedy's filled gems (CS Light's part-filled ones too: "...01fullcommon.nif")
			return Look{ Family::kPraedys, *size, SizeRgb(kPraedysRgb, *size) };
		}
		// Rustic's own models only ("clutter\soulgem\soulgemgrand_full.nif"): another replacer's "..01_full.nif" or a copy in another folder is not
		if (a_rusticLoaded && path == std::string("clutter\\soulgem\\soulgem").append(kSizeWords[static_cast<std::size_t>(*size)]).append("_full.nif")) {
			return Look{ Family::kRustic, *size, SizeRgb(kRusticRgb, *size) };
		}
		return std::nullopt;
	}

	// RE::Light lights a placed reference whose model's bare name holds a config's key, so a decor copy under another folder wears
	// this mod's RE::Light light too: true for a model holding one of the keys (the known models' bare names, Praedy's "01full")
	[[nodiscard]] inline bool ReLightKeyed(std::string_view a_model)
	{
		const auto bare = BareName(a_model);
		for (const auto& n : kNamedModels) {
			if (n.path == "clutter\\soulgem\\soulgemdb.nif") {
				continue;  // the Soul Essence Gem's config is keyed by its record, never by this model (build soul gems.py)
			}
			auto key = BareName(n.path);
			key.resize(key.size() - std::string_view(".nif").size());
			if (bare.find(key) != std::string::npos) {
				return true;
			}
		}
		return SizeOfName(bare) && bare.find("01full") != std::string::npos;
	}

	// A gem model's color off its texture pixels, so a replacer at the game's own paths shows its own colors: each pixel weighs by
	// its chroma (top channel minus bottom one) times its alpha - grey, white, see-through and nearly black pixels count for
	// nothing - and the mean is scaled so its top channel is 255. No colored pixel = no color.
	class ColorSum
	{
	public:
		void Add(std::uint8_t a_r, std::uint8_t a_g, std::uint8_t a_b, std::uint8_t a_a = 255) noexcept
		{
			if (a_a == 0) {
				return;
			}
			pixels += a_a / 255.0;
			plain[0] += a_r * (a_a / 255.0);
			plain[1] += a_g * (a_a / 255.0);
			plain[2] += a_b * (a_a / 255.0);
			const int top = (std::max)({ a_r, a_g, a_b }), bottom = (std::min)({ a_r, a_g, a_b });
			if (top < kDarkTop || top == bottom) {
				return;
			}
			const double w = static_cast<double>(top - bottom) * (a_a / 255.0);
			sum[0] += a_r * w;
			sum[1] += a_g * w;
			sum[2] += a_b * w;
			weight += w;
		}

		void Add(const ColorSum& a_other) noexcept
		{
			for (std::size_t i = 0; i < 3; ++i) {
				sum[i] += a_other.sum[i];
				plain[i] += a_other.plain[i];
			}
			weight += a_other.weight;
			pixels += a_other.pixels;
		}

		// a shader's color (0..1, or above when over-bright) as one pixel scaled to a top channel of 255: its multiple only makes
		// it brighter. A grey, black or broken one carries no color
		void AddShaderColor(float a_r, float a_g, float a_b) noexcept
		{
			if (!std::isfinite(a_r) || !std::isfinite(a_g) || !std::isfinite(a_b)) {
				return;
			}
			const float top = (std::max)({ a_r, a_g, a_b });
			if (top <= 0.0f) {
				return;
			}
			const auto byte = [top](float a_c) { return static_cast<std::uint8_t>(std::clamp(std::round(a_c / top * 255.0f), 0.0f, 255.0f)); };
			Add(byte(a_r), byte(a_g), byte(a_b));
		}

		// pixels that carry almost no color (a grey cloud tile, clear glass): what such a texture's shape shows comes from its
		// shader's color. The game's own gem textures carry 17-128, a cloud tile 0.3
		[[nodiscard]] bool Colorless() const noexcept { return weight < kColorlessChroma * pixels || weight <= 0.0; }

		[[nodiscard]] std::optional<Rgb> Result() const noexcept
		{
			if (weight <= 0.0) {
				return std::nullopt;
			}
			const double top = (std::max)({ sum[0], sum[1], sum[2] }) / weight;  // > 0: a colored pixel has a channel above 0
			Rgb          out{};
			for (std::size_t i = 0; i < 3; ++i) {
				out[i] = static_cast<std::uint8_t>((std::min)(255.0, std::round(sum[i] / weight * 255.0 / top)));
			}
			return out;
		}

		// every pixel counted the same, grey and dark ones too: the color the texture shows as a whole (a star's body, not its
		// glowing stripes - his 393 answer), scaled to a top channel of 255; none for a texture that is all black or see-through
		[[nodiscard]] std::optional<Rgb> Body() const noexcept
		{
			const double top = (std::max)({ plain[0], plain[1], plain[2] });
			if (pixels <= 0.0 || top <= 0.0) {
				return std::nullopt;
			}
			Rgb out{};
			for (std::size_t i = 0; i < 3; ++i) {
				out[i] = static_cast<std::uint8_t>((std::min)(255.0, std::round(plain[i] * 255.0 / top)));
			}
			return out;
		}

	private:
		static constexpr int    kDarkTop = 16;
		static constexpr double kColorlessChroma = 1.0;  // mean chroma per pixel below which a texture is grey
		std::array<double, 3>   sum{};
		std::array<double, 3>   plain{};  // every pixel's color weighed by its alpha alone (Body)
		double                  weight{ 0.0 };
		double                  pixels{ 0.0 };  // every pixel, colored or not, weighed by its alpha as the color is
	};

	// the color a gem model shows from what it holds: the textures of its shapes that glow, else of all its lit shapes, so a gem mod with
	// no gem texture of its own follows the texture it wears; only where no texture carries a color, a grey texture's emissive, then a
	// light shape of its own
	[[nodiscard]] inline std::optional<Rgb> ModelColorOf(const ColorSum& a_glowing, const ColorSum& a_all, const ColorSum& a_greyGlow, const ColorSum& a_ownLight) noexcept
	{
		if (!a_glowing.Colorless()) {
			return a_glowing.Result();
		}
		if (!a_all.Colorless()) {
			return a_all.Result();
		}
		if (const auto grey = a_greyGlow.Result()) {
			return grey;
		}
		const auto own = a_ownLight.Result();
		return own ? own : a_all.Result();
	}

	// the families whose color is read off the gem's own model in game; Praedy's (read off its textures into the table), the named
	// gems and the Soul Cairn keep their own rows
	[[nodiscard]] inline bool ColorFromModel(Family a_family) noexcept
	{
		return a_family == Family::kGame || a_family == Family::kRustic || a_family == Family::kStar;
	}

	// A texture that is a normal map, not a color (its file name ends _n, _msn or _normal, any case, before the extension). The
	// game's own soul gem models and every replacer at their paths carry an inner shape whose color slot names one
	// (soulgemcommon0_n.dds); read as a color it is a strong lavender blue that outweighed the gem's own texture.
	[[nodiscard]] inline bool IsNormalMap(std::string_view a_path)
	{
		std::string name = Lower(a_path.substr(a_path.find_last_of("/\\") == std::string_view::npos ? 0 : a_path.find_last_of("/\\") + 1));
		if (const auto dot = name.rfind('.'); dot != std::string::npos) {
			name.erase(dot);
		}
		return name.ends_with("_n") || name.ends_with("_msn") || name.ends_with("_normal");
	}

	// The light a gem read off its model wears: its textures' color (ColorSum), steady - never its glow's animated tint. Pale = its
	// weakest channel at least kPaleShare of its strongest (the Black Star's gem reading only)
	inline constexpr double kPaleShare = 0.5;

	[[nodiscard]] inline bool IsPale(const Rgb& a_rgb) noexcept
	{
		const int top = (std::max)({ a_rgb[0], a_rgb[1], a_rgb[2] }), bottom = (std::min)({ a_rgb[0], a_rgb[1], a_rgb[2] });
		return top > 0 && bottom >= kPaleShare * top;
	}

	// a star's gem color off its texture's colored part (none read = the game's star's); a Black Star whose reading is a pale
	// blue-white holds the game's dark gem, which the texture average cannot show, so it wears kBlackStarGemRgb - a replacer's
	// pale gem of another hue keeps its own
	[[nodiscard]] inline Rgb StarGemColor(const std::optional<Rgb>& a_read, bool a_black) noexcept
	{
		const Rgb own = a_black ? kBlackStarGemRgb : kAzurasStarGemRgb;
		if (!a_read) {
			return own;
		}
		const auto& c = *a_read;
		return a_black && IsPale(c) && c[2] >= (std::max)(c[0], c[1]) ? own : c;
	}

	// the game's own look for a gem of this size (a_black: it holds black souls)
	[[nodiscard]] inline Look GameLook(Kind a_size, bool a_black) noexcept
	{
		const Kind kind = a_black ? Kind::kBlack : a_size;
		return Look{ Family::kGame, kind, SizeRgb(kGameRgb, kind) };
	}

	// Emissive Soul Gems (iamzachhunter, Nexus 191137): the models its Light Placer file lights - our RE::Light files never name
	// one (build soul gems.py reads this table). Whole paths, as Light Placer matches them: a replacer's copy in another folder
	// (MLP's and Vayura's "full\", Spherical's "Filled\") is not his
	inline constexpr std::array<std::string_view, 14> kEmissiveModels{ "clutter\\soulgem\\soulgempetty01.nif",
		"clutter\\soulgem\\soulgempetty_full.nif", "clutter\\soulgem\\soulgemlesser01.nif", "clutter\\soulgem\\soulgemlesser_full.nif",
		"clutter\\soulgem\\soulgemcommon01.nif", "clutter\\soulgem\\soulgemcommon_full.nif", "clutter\\soulgem\\soulgemgreater01.nif",
		"clutter\\soulgem\\soulgemgreater_full.nif", "clutter\\soulgem\\soulgemgrand01.nif", "clutter\\soulgem\\soulgemgrand_full.nif",
		"clutter\\soulgem\\soulgemblack01.nif", "clutter\\soulgem\\soulgemblack_full.nif", "clutter\\daedric\\azurastar.nif",
		"clutter\\daedric\\azurastarlite.nif" };

	[[nodiscard]] inline bool EmissiveModel(std::string_view a_model)
	{
		return std::ranges::find(kEmissiveModels, NormalPath(a_model)) != kEmissiveModels.end();
	}

	// the gems this mod's RE::Light configs light (SKSE\Plugins\ReLight\Configs\Illuminated - Soul Gem Hub\): Praedy's
	// filled gems, the named quest gems and the Soul Cairn's pieces - each keyed by its own model (the Soul Essence Gem by its record).
	// With RE::Light loaded the plugin leaves these to it; the gems that share the game's model (or are Emissive Soul Gems' models) have
	// no config, so the plugin lights them itself. The Paragons have no config: their own switch must reach their light, and RE::Light
	// reads its configs once at game start, so the plugin lights them on every setup
	[[nodiscard]] inline bool ReLightCovers(Family a_family) noexcept
	{
		return a_family == Family::kPraedys || a_family == Family::kNamed || a_family == Family::kSoulCairn;
	}

	// a script that puts an item on show (Legacy of the Dragonborn's dbm_dynamicdisplayscript, a museum's DisplayCase...): the
	// gem it is attached to is a display, never lit
	[[nodiscard]] inline bool IsDisplayScript(std::string_view a_script)
	{
		return Lower(a_script).find("display") != std::string::npos;
	}

	// the real gems Legacy of the Dragonborn puts on show (its display references, read off LegacyoftheDragonborn.esm): known by
	// their own place too, so they stay unlit where the script check cannot run (Skyrim VR)
	[[nodiscard]] inline bool KnownDisplay(std::string_view a_plugin, std::uint32_t a_localId) noexcept
	{
		constexpr std::array<std::uint32_t, 3> kLegacyDisplays{ 0x01C59B, 0x9212C6, 0x9212C7 };  // a petty soul gem, Azura's Star, the Black Star
		return SameText(a_plugin, "LegacyoftheDragonborn.esm") && std::ranges::find(kLegacyDisplays, a_localId) != kLegacyDisplays.end();
	}

	// whose other light a gem would wear: none; Emissive Soul Gems' own Light Placer file's, or another Light Placer file's
	// (Subtle Soul Gems', CS Light's ...) - the menu's choice of whose light decides; or this
	// mod's own RE::Light files' (RE::Light loaded) - left to RE::Light
	enum class Owner : std::uint8_t
	{
		kThisMod,
		kEmissive,
		kLightPlacer,
		kReLight,
	};

	// which loaded Light Placer file claims a gem: none (also when Light Placer is not loaded), Emissive Soul Gems' own, another
	enum class Claim : std::uint8_t
	{
		kNone,
		kEmissive,
		kOther,
	};

	[[nodiscard]] inline Owner OwnerOf(std::string_view a_model, Family a_family, Claim a_claim, bool a_reLight)
	{
		if (a_claim == Claim::kEmissive) {
			return Owner::kEmissive;
		}
		if (a_claim == Claim::kOther) {
			return Owner::kLightPlacer;
		}
		if (a_reLight && ReLightCovers(a_family) && !EmissiveModel(a_model)) {
			return Owner::kReLight;
		}
		return Owner::kThisMod;
	}

	// ------------------------------------------------------------------ permits
	// a file's fingerprint: FNV-1a 64 over its first 64 KB, then its size folded in (perm signatures.py hashes the same way)
	inline constexpr std::size_t kFingerprintHead = 65536;

	// fed a file in pieces, so a large texture never has to sit in memory whole
	class FingerprintSum
	{
	public:
		void Add(std::span<const std::uint8_t> a_bytes) noexcept
		{
			for (const auto b : a_bytes.first(std::min(a_bytes.size(), kFingerprintHead - std::min(_size, kFingerprintHead)))) {
				_hash = (_hash ^ b) * kPrime;
			}
			_size += a_bytes.size();
		}
		[[nodiscard]] std::uint64_t Result() const noexcept { return (_hash ^ _size) * kPrime; }
		[[nodiscard]] std::size_t   Size() const noexcept { return _size; }

	private:
		static constexpr std::uint64_t kPrime = 0x100000001B3ULL;
		std::uint64_t                  _hash{ 0xCBF29CE484222325ULL };
		std::size_t                    _size{ 0 };
	};

	[[nodiscard]] inline std::uint64_t Fingerprint(std::span<const std::uint8_t> a_bytes) noexcept
	{
		FingerprintSum sum;
		sum.Add(a_bytes);
		return sum.Result();
	}

	// a texture path as GemPermissions.h writes it: lower case, below textures\ (a material may name it either way)
	[[nodiscard]] inline std::string TexturePath(std::string_view a_texture)
	{
		std::string out = Lower(a_texture);
		std::ranges::replace(out, '/', '\\');
		for (const std::string_view top : { "\\", "data\\", "textures\\" }) {
			if (out.starts_with(top)) {
				out.erase(0, top.size());
			}
		}
		return out;
	}

	// every texture a model file names, read off its bytes, in the order it stores them, as TexturePath writes it - no model
	// loader needed, so it works on VR too. A NIF keeps each path as a 4-byte length, then the text: each ".dds" end is taken with
	// the length that reaches it (a run of printable bytes is not enough - the next path's length byte is often printable too)
	[[nodiscard]] inline std::vector<std::string> TexturesNamed(std::span<const std::uint8_t> a_nif)
	{
		constexpr std::size_t    kLongestPath = 300;
		const char*              text = reinterpret_cast<const char*>(a_nif.data());
		std::vector<std::string> out;
		for (std::size_t end = 9; end <= a_nif.size(); ++end) {
			if (!SameText(std::string_view(text + end - 4, 4), ".dds")) {
				continue;
			}
			for (std::size_t start = end - 5; start >= 4 && end - start <= kLongestPath; --start) {
				std::uint32_t length = 0;
				std::memcpy(&length, a_nif.data() + start - 4, sizeof(length));  // little-endian, as the file and the PC
				if (length == end - start) {
					if (auto path = TexturePath(std::string_view(text + start, end - start)); std::ranges::find(out, path) == out.end()) {
						out.push_back(std::move(path));
					}
					break;
				}
			}
		}
		return out;
	}

	// a texture that gives a model its colors - not a cubemap, normal, specular, glow or other map, which mods share widely
	// (a shared cubemap must never mark someone else's gem as a blocked mod's); the engine's plain black filler carries no color
	[[nodiscard]] inline bool ColorTexture(std::string_view a_texture)
	{
		const auto path = TexturePath(a_texture);
		if (path.starts_with("cubemaps\\") || !path.ends_with(".dds") || path == "black.dds") {
			return false;
		}
		const std::string_view stem(path.data(), path.size() - 4);
		return std::ranges::none_of(std::array<std::string_view, 9>{ "_n", "_m", "_e", "_g", "_s", "_p", "_em", "_msn", "_normal" },
			[&](std::string_view a_suffix) { return stem.ends_with(a_suffix); });
	}

	// a blocked mod's name by its index; the table may hold none (every gem mod lit)
	[[nodiscard]] inline std::optional<std::string_view> BlockedModAt(std::size_t a_index) noexcept
	{
		if constexpr (kBlockedMods.empty()) {
			return std::nullopt;
		} else {
			return a_index < kBlockedMods.size() ? std::optional(kBlockedMods[a_index]) : std::nullopt;
		}
	}

	// the gem mod a file belongs to while its author has asked this mod not to light it: by its bytes ...
	[[nodiscard]] inline std::optional<std::string_view> BlockedModOf(std::uint64_t a_fingerprint) noexcept
	{
		const auto it = std::ranges::lower_bound(kBlockedFiles, a_fingerprint, {}, &BlockedFile::hash);
		if (it == kBlockedFiles.end() || it->hash != a_fingerprint) {
			return std::nullopt;
		}
		return BlockedModAt(it->mod);
	}

	// ... or by a name only such a mod ships (a model as NormalPath writes it, a texture as TexturePath does), which still
	// holds after an update of the mod or in another texture size
	[[nodiscard]] inline std::optional<std::string_view> BlockedModOfPath(std::string_view a_path) noexcept
	{
		const auto it = std::ranges::lower_bound(kBlockedPaths, a_path, {}, &BlockedPath::path);
		if (it == kBlockedPaths.end() || it->path != a_path) {
			return std::nullopt;
		}
		return BlockedModAt(it->mod);
	}

	// the color a known gem file's picture shows (a color texture's or a model's fingerprint), or none
	[[nodiscard]] inline std::optional<Rgb> SeenColorOf(std::uint64_t a_fingerprint) noexcept
	{
		const auto it = std::ranges::lower_bound(kSeenColors, a_fingerprint, {}, &SeenColor::hash);
		if (it == kSeenColors.end() || it->hash != a_fingerprint) {
			return std::nullopt;
		}
		return Rgb{ it->r, it->g, it->b };
	}

	// a color set by eye in a small table keyed by a file's fingerprint, or none
	[[nodiscard]] inline std::optional<Rgb> EyeColorIn(std::span<const SeenColor> a_table, std::uint64_t a_fingerprint) noexcept
	{
		const auto it = std::ranges::find(a_table, a_fingerprint, &SeenColor::hash);
		return it == a_table.end() ? std::nullopt : std::optional(Rgb{ it->r, it->g, it->b });
	}

	// a Soul Cairn piece's color set by eye, by a file its model reads, where the gem sharing that texture wears another: Morrowind-
	// Style Soulgems' bowl and chunks pink-lavender, Better Soul Gems' keep the blue its common gem wore before that gem went teal;
	// the game's own bowl file his pink, over its picture row
	inline constexpr std::array<SeenColor, 3> kCairnEyeColors{ { { 0x2B8D94EE2E85315DULL, 252, 168, 255 },
		{ 0x40F7CB51AF04EE0CULL, 98, 169, 255 }, { 0xACA08866A6FF488CULL, kGameCairnRgb[0], kGameCairnRgb[1], kGameCairnRgb[2] } } };

	[[nodiscard]] inline std::optional<Rgb> CairnEyeColorOf(std::uint64_t a_fingerprint) noexcept
	{
		return EyeColorIn(kCairnEyeColors, a_fingerprint);
	}

	// a star's metal color set by eye, by its own color texture: the game's own Azura's Star a little more teal than its texture
	// reads; Azura's Star Electrified's metal the silver it shows in game (its texture reads a warm grey the richer rule turned
	// yellow); ElSopa's Black Star the blue-grey it shows (its texture read pink, lit magenta) - a star in another mod's texture
	// keeps its own reading
	inline constexpr std::array<SeenColor, 3> kStarEyeColors{ { { 0x3F25E706DF4BF1D9ULL, 184, 255, 253 },
		{ 0x1A45769125A0CA09ULL, 249, 255, 251 }, { 0xE27812D9AE3242A1ULL, 234, 240, 255 } } };

	// His color calls on gem mods no close picture had read, keyed by the gem's own MODEL fingerprint. A row with a choice gives
	// the menu two colors for that mod; an empty side keeps the color found for the gem. Each color is that gem's lit-room color,
	// its own glow alone in the dark, or one hue cluster of that glow.
	struct HisColor
	{
		std::uint64_t      model{ 0 };
		ColorChoice        choice{ ColorChoice::kNone };
		std::optional<Rgb> first{};         // the default
		std::optional<Rgb> second{};        // the menu's other side (with a choice only)
		bool               exact{ false };  // worn as given, the richer rule left out
		std::optional<Rgb> third{};         // the menu's third side
	};
	inline constexpr std::array<HisColor, 13> kHisColors{ {
		// Morrowind-Style Soulgems' grand gem bright orange
		{ 0x8F64473DB36CF862ULL, ColorChoice::kNone, Rgb{ 255, 128, 0 }, std::nullopt, true },
		// MultiLayer Parallax: the yellow common gem in its own yellow glow, the purple black gem in its lit-room purple
		{ 0x0FA73CA86BC804F3ULL, ColorChoice::kNone, Rgb{ 255, 224, 109 }, std::nullopt },
		{ 0x5F778791314ED928ULL, ColorChoice::kNone, Rgb{ 179, 149, 255 }, std::nullopt },
		// Remastered Remastered's black gem (and its non-ENB patch's): its own blue glow by default, or the pink found for it
		{ 0x83B296B357133540ULL, ColorChoice::kRemRem, Rgb{ 69, 83, 255 }, std::nullopt },
		{ 0x6EF0B85853AE79FAULL, ColorChoice::kRemRem, Rgb{ 69, 83, 255 }, std::nullopt },
		// Rustic's black gem (and Rudy HQ's Rustic patch's): the purple of its pictures by default, or the green or the blue of its glow
		{ 0xEF44C3E71611A925ULL, ColorChoice::kRustic, Rgb{ 164, 113, 255 }, Rgb{ 119, 255, 176 }, false, Rgb{ 90, 158, 255 } },
		{ 0xD2F7DD7556D48362ULL, ColorChoice::kRustic, Rgb{ 164, 113, 255 }, Rgb{ 119, 255, 176 }, false, Rgb{ 90, 158, 255 } },
		// NeV-P Extreme Crystals as its author's own pictures show each filled gem: the crystal by default, or the glow on it
		{ 0x45DB22C948A5CD42ULL, ColorChoice::kNeVP, Rgb{ 255, 217, 101 }, Rgb{ 255, 217, 101 }, true },  // petty
		{ 0xD10837D75B463783ULL, ColorChoice::kNeVP, Rgb{ 170, 255, 150 }, Rgb{ 219, 255, 131 }, true },  // lesser
		{ 0x3E42F44E140870B7ULL, ColorChoice::kNeVP, Rgb{ 138, 209, 255 }, Rgb{ 255, 119, 123 }, true },  // common
		{ 0x5D4ADD91C377A27EULL, ColorChoice::kNeVP, Rgb{ 140, 148, 255 }, Rgb{ 158, 137, 255 }, true },  // greater
		{ 0xAD06DD431D6CAE34ULL, ColorChoice::kNeVP, Rgb{ 255, 225, 160 }, Rgb{ 148, 176, 255 }, true },  // grand
		{ 0x8B71C96E1B769D60ULL, ColorChoice::kNeVP, Rgb{ 119, 64, 255 }, Rgb{ 198, 113, 255 }, true },   // black
	} };

	// the color the game shows for a gem, measured off its own pictures (GemMeasuredColors.h), by one of its files' fingerprints
	[[nodiscard]] inline std::optional<Rgb> MeasuredColorOf(std::uint64_t a_fingerprint) noexcept
	{
		const auto it = std::ranges::lower_bound(kMeasuredColors, a_fingerprint, {}, &MeasuredColor::hash);
		return it == kMeasuredColors.end() || it->hash != a_fingerprint ? std::nullopt : std::optional(Rgb{ it->r, it->g, it->b });
	}

	// the measured color of the first of a gem's files the table lists (its textures, then its model); GemLights.cpp readColor
	// takes it before the seen table, which stays the named quest gems' and the fallback's
	[[nodiscard]] inline std::optional<Rgb> MeasuredColorIn(std::span<const std::uint64_t> a_prints) noexcept
	{
		for (const auto print : a_prints) {
			if (const auto measured = MeasuredColorOf(print)) {
				return measured;
			}
		}
		return std::nullopt;
	}

	// a row for one model wearing one texture (gem color measure.py makes the same key)
	[[nodiscard]] constexpr std::uint64_t WornPairPrint(std::uint64_t a_model, std::uint64_t a_texture) noexcept
	{
		return (a_model ^ (a_texture * 0x100000001B3ULL)) * 0x100000001B3ULL;
	}

	// a_named: the files a model names, its color textures then its own; a_worn: the color textures its loaded model wears. False once a
	// runtime patcher or a pack has pointed it elsewhere. Nothing read of the loaded model (VR): it counts as wearing what it names
	[[nodiscard]] inline bool WearsNamed(std::span<const std::uint64_t> a_named, std::span<const std::uint64_t> a_worn) noexcept
	{
		return std::ranges::all_of(a_worn, [a_named](std::uint64_t a_print) { return std::ranges::find(a_named, a_print) != a_named.end(); });
	}

	// the row a take measured for this model (the last of a_named) in a texture it wears
	[[nodiscard]] inline std::optional<Rgb> MeasuredPairColor(std::span<const std::uint64_t> a_named, std::span<const std::uint64_t> a_worn) noexcept
	{
		if (!a_named.empty()) {
			for (const auto print : a_worn) {
				if (const auto measured = MeasuredColorOf(WornPairPrint(a_named.back(), print))) {
					return measured;
				}
			}
		}
		return std::nullopt;
	}

	// a gem's measured color by what it wears: its own files' rows while it wears them, else this model in that texture, then that texture
	[[nodiscard]] inline std::optional<Rgb> MeasuredColorWorn(std::span<const std::uint64_t> a_named, std::span<const std::uint64_t> a_worn) noexcept
	{
		if (WearsNamed(a_named, a_worn)) {
			return MeasuredColorIn(a_named);
		}
		if (const auto pair = MeasuredPairColor(a_named, a_worn)) {
			return pair;
		}
		return MeasuredColorIn(a_worn);
	}

	[[nodiscard]] inline const HisColor* HisColorOf(std::uint64_t a_model) noexcept
	{
		const auto it = std::ranges::find(kHisColors, a_model, &HisColor::model);
		return it == kHisColors.end() ? nullptr : &*it;
	}

	// a look takes the set call: its first color now, the other kept for the menu's choice; its own glow no longer applies
	// a color that stands over the gem's own glow: its light wears it on every Light color choice
	inline void WearFixedColor(Look& a_look, const Rgb& a_rgb) noexcept
	{
		a_look.rgb = a_rgb;
		a_look.glow.reset();
		a_look.glowAlways = false;
	}

	// a plain gem's picture color: its measured row first (the two tables share files) and over its own glow, else its seen row,
	// which only colors it. False when neither read
	inline bool WearPictureColor(Look& a_look, const std::optional<Rgb>& a_measured, const std::optional<Rgb>& a_seen) noexcept
	{
		if (a_measured) {
			WearFixedColor(a_look, *a_measured);
			return true;
		}
		if (a_seen) {
			a_look.rgb = *a_seen;
			return true;
		}
		return false;
	}

	// a game gem wears its size's set color, as given, whatever the texture pack dressing it; a_communityShaders: its DLL is loaded,
	// inverse square or not (his greater and grand baby blue are ENB's and Vanilla's)
	inline void WearGameSetColor(Look& a_look, bool a_communityShaders) noexcept
	{
		const bool baby = !a_communityShaders && (a_look.kind == Kind::kGreater || a_look.kind == Kind::kGrand);
		WearFixedColor(a_look, baby ? kGameBabyBlue : SizeRgb(kGameSetRgb, a_look.kind));
		a_look.exact = true;
	}

	inline void ApplyHisColor(Look& a_look, const HisColor& a_his) noexcept
	{
		const Rgb found = a_look.rgb;
		WearFixedColor(a_look, a_his.first.value_or(found));
		a_look.second = a_his.second.value_or(found);
		a_look.third = a_his.third;
		a_look.choice = a_his.choice;
		a_look.exact = a_his.exact;
	}

	[[nodiscard]] inline std::optional<Rgb> StarEyeColorOf(std::uint64_t a_fingerprint) noexcept
	{
		return EyeColorIn(kStarEyeColors, a_fingerprint);
	}

	// a known gem file's own glow, listed where it is not the color its light wears, or none
	[[nodiscard]] inline const GlowColor* GlowColorOf(std::uint64_t a_fingerprint) noexcept
	{
		const auto it = std::ranges::lower_bound(kGlowColors, a_fingerprint, {}, &GlowColor::hash);
		return it == kGlowColors.end() || it->hash != a_fingerprint ? nullptr : &*it;
	}

	// the game's own six gem models glow these colors alone in the dark (our light off), in the game's textures and in the
	// retextures filmed (Vanilla Remastered, Skyland, Vanilla PBR with Faultier's PBR meshes) - the default of the menu's "Light
	// color": their lit-room colors lit pale blue and teal pools under violet gems
	inline constexpr std::array<std::uint64_t, 9>    kGameGemFiles{ 0x3CE5F8F2CB137059ULL, 0x40E64FA415FA17CFULL, 0x6CF55016FDB5D7A9ULL,
		0x72BA88B6D473B38FULL, 0x7946C9087AC9C2C3ULL, 0x7F3555FAF7E28371ULL, 0x9DCF4B6BA39D84BFULL, 0xB8F31CDE569730CDULL,
		0xD0BA24B919394013ULL };
	inline constexpr std::array<std::string_view, 3> kGameGemDiffuses{ "clutter\\soulgem\\soulgemcommon.dds",
		"clutter\\soulgem\\soulgemgrand.dds", "clutter\\soulgem\\soulgemblack.dds" };

	// the game's own gem files among a model's: a pack over them changes nothing of his set
	[[nodiscard]] inline bool GameFilesIn(std::span<const std::uint64_t> a_prints) noexcept
	{
		return std::ranges::any_of(a_prints, [](std::uint64_t a_print) { return std::ranges::find(kGameGemFiles, a_print) != kGameGemFiles.end(); });
	}

	struct GameGlow
	{
		std::string_view model;
		Rgb              rgb{};
	};
	inline constexpr std::array<GameGlow, 6> kGameGlows{ { { "soulgempetty01.nif", { 159, 110, 255 } },
		{ "soulgemlesser01.nif", { 176, 116, 255 } }, { "soulgemcommon01.nif", { 206, 145, 255 } },
		{ "soulgemgreater01.nif", { 95, 106, 255 } }, { "soulgemgrand01.nif", { 86, 116, 255 } },
		{ "soulgemblack01.nif", { 197, 74, 255 } } } };

	// the own glow of a game gem model laid out as the game's (its color textures at the game's gem paths with the game's chitin
	// reflection, or all at the PBR gem paths), or none. Texture BYTES cannot tell it: every texture pack differs, and Animated
	// Soul Gems ships meshes of its own over a byte copy of the game's texture (another reflection map). A file a gem mod's
	// picture row knows (the game's own files aside) means that mod's look: its rows answer.
	// a_textures: every texture path the model names (TexturePath form); a_prints: its color textures' and its own fingerprints
	[[nodiscard]] inline std::optional<Rgb> GameGlowOf(std::string_view a_model, std::span<const std::string> a_textures,
		std::span<const std::uint64_t> a_prints)
	{
		const auto gameDiffuse = [](const std::string& a_path) { return std::ranges::find(kGameGemDiffuses, a_path) != kGameGemDiffuses.end(); };
		const auto pbr = [](const std::string& a_path) { return a_path.starts_with("pbr\\clutter\\soulgem\\soulgem"); };
		const auto modFile = [](std::uint64_t a_print) {
			return std::ranges::find(kGameGemFiles, a_print) == kGameGemFiles.end() && SeenColorOf(a_print).has_value();
		};
		auto       colors = a_textures | std::views::filter([](const std::string& a_path) { return ColorTexture(a_path); });
		const bool classic = std::ranges::all_of(colors, gameDiffuse) && std::ranges::find(a_textures, "cubemaps\\chitin_e.dds") != a_textures.end();
		if (std::ranges::empty(colors) || !(classic || std::ranges::all_of(colors, pbr)) || std::ranges::any_of(a_prints, modFile)) {
			return std::nullopt;
		}
		const auto bare = BareName(a_model);
		const auto it = std::ranges::find(kGameGlows, std::string_view(bare), &GameGlow::model);
		return it == kGameGlows.end() ? std::nullopt : std::optional(it->rgb);
	}

	struct NamedGem
	{
		std::uint32_t    id{ 0 };  // the record's id in its own plugin
		std::string_view plugin;
		Kind             kind{};  // the plain gem it wears when no mod gives it a model of its own
	};
	// Malyn's Black Soul Gem, Arniel's gem, Wylandriah's gem (an empty record), the Soul Essence Gem
	inline constexpr std::array<NamedGem, 4> kNamedGems{ { { 0x028AD9, "Skyrim.esm", Kind::kBlack },
		{ 0x06A106, "Skyrim.esm", Kind::kGrand }, { 0x043E26, "Skyrim.esm", Kind::kGrand }, { 0x00EA6A, "Dawnguard.esm", Kind::kBlack } } };

	// the color a named quest gem's picture shows on a look that gives it no model of its own (a_form: its record's id in its
	// own plugin), by the same fingerprints as SeenColorOf, or none
	[[nodiscard]] inline std::optional<Rgb> NamedSeenColorOf(std::uint32_t a_form, std::uint64_t a_fingerprint) noexcept
	{
		const auto key = [](const NamedSeenColor& a_row) { return std::pair{ a_row.form, a_row.hash }; };
		const auto it = std::ranges::lower_bound(kNamedSeenColors, std::pair{ a_form, a_fingerprint }, {}, key);
		if (it == kNamedSeenColors.end() || key(*it) != std::pair{ a_form, a_fingerprint }) {
			return std::nullopt;
		}
		return Rgb{ it->r, it->g, it->b };
	}

	[[nodiscard]] inline std::string_view FamilyName(Family a_family) noexcept
	{
		switch (a_family) {
		case Family::kPraedys:
			return "Praedy's Soul Gems";
		case Family::kRustic:
			return "Rustic Soul Gems";
		case Family::kNamed:
			return "named gems";
		case Family::kStar:
			return "stars";
		case Family::kSoulCairn:
			return "Soul Cairn";
		case Family::kParagon:
			return "Paragons";
		default:
			return "the game's own gems";
		}
	}

	// what a gem's light is drawn with now. a_brightness, a_reach: 1 = as built. Community Shaders (inverse square): the cutoff
	// goes with Brightness / Reach² (Illuminated's sliders), so Brightness changes how bright and Reach how far; the radius is the
	// reach (what the scene culls by). The game's own lighting (ENB, Vanilla): the same light drawn plain. a_pulse (the soft
	// pulse, 0.9-1.1) moves only the fade: the cutoff and the radius come from the settings alone, so they stay put while the
	// light breathes (a pulsed cutoff pinned at the clamp would move the radius every frame)
	struct Shown
	{
		float fade{ 0.0f }, radius{ 0.0f }, cutoff{ 0.0f };
	};
	// a_dim (0-1, the Stars slider) dims the light after the clamp, its fade and cutoff alike: the reach stays, only the light drops
	[[nodiscard]] inline Shown ShownFor(const Strength& a_s, bool a_inverseSquare, float a_brightness, float a_reach,
		float a_pulse = 1.0f, float a_dim = 1.0f) noexcept
	{
		const float b = (std::max)(a_brightness, 0.0f), r = (std::max)(a_reach, 0.05f), p = (std::max)(a_pulse, 0.0f);
		const float d = std::clamp(a_dim, 0.0f, 1.0f);
		if (a_inverseSquare) {
			const float wanted = a_s.cutoff * b / (r * r);
			const float cutoff = std::clamp(std::clamp(wanted, kLowestCutoff, kHighestCutoff) * d, kLowestCutoff, kHighestCutoff);
			// past the highest cutoff a shorter reach is kept by a dimmer fade (reach² goes with fade / cutoff)
			const float fade = a_s.fade * b * (wanted > kHighestCutoff ? kHighestCutoff / wanted : 1.0f) * d;
			return { fade * p, (std::max)(IslReach(fade, cutoff), 1.0f), cutoff };
		}
		const auto plain = PlainAt(a_s.fade * b * d * p, 0.0f, IslReach(a_s.fade, a_s.cutoff) * r);
		return { plain.fade, (std::max)(plain.radius, 1.0f), 0.0f };
	}

	// ------------------------------------------------------------------ settings (SoulGemHub\Settings.ini, written by the menu)
	inline constexpr int kBrightnessMin = 25, kBrightnessMax = 200, kReachMin = 50, kReachMax = 150;
	// "Stars": Azura's Star and the Black Star on top of Brightness and Reach - their big pools can drown every gem near them
	inline constexpr int kStarsMin = 10, kStarsMax = 100;

	// the Brightness slider's percent as the factor a light is drawn with
	[[nodiscard]] inline float BrightnessFor(int a_percent, bool a_vanilla) noexcept
	{
		return static_cast<float>(a_percent) / 100.0f * (a_vanilla ? gTuning.vanillaBoost : 1.0f);
	}

	// the menu's light switch per gem, in menu order: the six sizes and the named quest gems in Kind order
	enum class GemSwitch : std::uint8_t
	{
		kPetty,
		kLesser,
		kCommon,
		kGreater,
		kGrand,
		kBlack,
		kNamed,
		kAzurasStar,
		kBlackStar,
		kSoulCairn,
		kParagon,
	};
	inline constexpr std::size_t kGemSwitches = 11;

	// each switch's key in Settings.ini and DevBench (the menu's labels are in Menu.cpp, for its translation)
	inline constexpr std::array<std::string_view, kGemSwitches> kGemSwitchKeys{ "LightPetty", "LightLesser", "LightCommon", "LightGreater",
		"LightGrand", "LightBlack", "LightNamed", "LightAzurasStar", "LightBlackStar", "LightSoulCairn", "LightParagons" };

	[[nodiscard]] inline GemSwitch SwitchOf(const Look& a_look) noexcept
	{
		if (a_look.family == Family::kParagon) {
			return GemSwitch::kParagon;
		}
		if (a_look.family == Family::kSoulCairn || a_look.kind == Kind::kCairn) {
			return GemSwitch::kSoulCairn;  // the portal's bowl is a named kind of the Soul Cairn's family
		}
		if (a_look.kind == Kind::kStar) {
			return a_look.blackStar ? GemSwitch::kBlackStar : GemSwitch::kAzurasStar;
		}
		return a_look.named ? GemSwitch::kNamed : static_cast<GemSwitch>(a_look.kind);  // petty .. named: the same order
	}

	// whose light a gem wears, the menu's one choice: ours on every gem and any other light on it out (the default; a mod handed its
	// gems back keeps them); the game's own look, none of ours and other mods' gem lights out; another mod's where one lights the gem,
	// ours only where none does
	enum class WhoLights : std::uint8_t
	{
		kOurs,
		kGame,
		kOthers,
	};

	// a light on a gem that no Light Placer file names goes by this name, in the menu and in the settings file
	inline constexpr std::string_view kUnnamedMod = "another mod";
	// the most mods handed their gems back, and the longest name one goes by (a folder's name)
	inline constexpr std::size_t kMostHandedBack = 64, kLongestModName = 260;
	// the mark SettingsFile writes for each byte that was no UTF-8 (U+FFFD): a text value holding it is damaged and skipped
	inline constexpr std::string_view kDamageMark = "\xEF\xBF\xBD";

	struct Settings
	{
		bool                                    on{ true };                                                                // every soul gem light
		int                                     brightness{ 100 };                                                         // percent
		int                                     reach{ 100 };                                                              // percent
		bool                                    sameReach{ false };                                                        // every gem's light carries as far as a common gem's, the two stars aside
		int                                     stars{ 50 };                                                               // percent of Brightness and of Reach for the two stars, so every gem reads about as bright
		bool                                    pulse{ true };                                                             // the soft pulse
		WhoLights                               who{ WhoLights::kOurs };                                                   // whose light a gem wears
		std::vector<std::string>                handBack{};                                                                // on our lights: the mods whose gems keep their own light, ours off them (each as the menu names it)
		bool                                    modelLights{ false };                                                      // on our lights: a gem model's own particle or ENB light stays, ours off that gem
		std::array<std::uint8_t, kColorChoices> side{};                                                                    // each color choice's side: 0 the first, 1 the second, 2 the third (ColorChoice order, kNone left out)
		bool                                    authorPick{ false };                                                       // "Light color": false = a gem's own glow where it differs from its light, true = Author pick
		bool                                    starGem{ true };                                                           // "Star light": true = the gem it holds, false = a star's metal (its body)
		std::uint8_t                            pink{ 0 };                                                                 // New Filled Soul Gems' pink look: 0 where its installed file puts it, 1 on the filled gems, 2 on the empty gems
		std::array<bool, kGemSwitches>          gems{ true, true, true, true, true, true, true, true, true, true, true };  // GemSwitch order
	};

	// whether this gem gets our light: the gems switch and its own (a gem switched off keeps any other mod's light on it)
	[[nodiscard]] inline bool GemLit(const Look& a_look, const Settings& a_s) noexcept
	{
		return a_s.on && a_s.gems[static_cast<std::size_t>(SwitchOf(a_look))];
	}

	// where New Filled Soul Gems' pink look goes: the menu's pick, else where its installed file puts it
	[[nodiscard]] constexpr bool PinkOnEmpty(std::uint8_t a_pick, bool a_installedOnEmpty) noexcept
	{
		return a_pick == 0 ? a_installedOnEmpty : a_pick == 2;
	}

	// each color choice's key in Settings.ini and DevBench, and the menu's words for it and its sides (Menu.cpp translates them)
	struct ColorChoiceText
	{
		std::string_view key, first, second, third{};
	};
	inline constexpr std::array<ColorChoiceText, kColorChoices> kColorChoiceTexts{ {
		{ "ColorNeVP", "Gem color", "Flare glow" },
		{ "ColorRemasteredBlack", "Blue", "Pink" },
		{ "ColorRusticBlack", "Purple", "Green", "Blue" },
	} };

	[[nodiscard]] inline int ChoiceSides(const ColorChoiceText& a_text) noexcept
	{
		return a_text.third.empty() ? 2 : 3;
	}

	[[nodiscard]] inline std::string_view SideWords(const ColorChoiceText& a_text, int a_side) noexcept
	{
		return a_side == 2 ? a_text.third : a_side == 1 ? a_text.second :
		                                                  a_text.first;
	}

	// A light keeps its hue and its brightest channel, its saturation lifted to 1 - (1 - s)^3: at s (2 - s) the floor pools still
	// read paler than the gems (his eye, the 1.2 gem GIFs). A grey light has no hue to keep
	[[nodiscard]] inline Rgb Richer(const Rgb& a_rgb) noexcept
	{
		const int top = (std::max)({ a_rgb[0], a_rgb[1], a_rgb[2] }), bottom = (std::min)({ a_rgb[0], a_rgb[1], a_rgb[2] });
		if (top <= 0 || top == bottom) {
			return a_rgb;
		}
		// each channel's distance below the top grows by the new saturation over the old one
		const double s = static_cast<double>(top - bottom) / top;
		const double grow = (1.0 - (1.0 - s) * (1.0 - s) * (1.0 - s)) / s;
		Rgb          out{};
		for (std::size_t i = 0; i < 3; ++i) {
			out[i] = static_cast<std::uint8_t>(std::clamp(std::round(top - (top - a_rgb[i]) * grow), 0.0, 255.0));
		}
		return out;
	}

	// the color found for a gem's light at data load; its mod's color choice on another side wears that side's color. "Light
	// color": by default a gem's own glow where it differs from that color, on Author pick the color as found
	[[nodiscard]] inline Rgb FoundColor(const Look& a_look, const Settings& a_s) noexcept
	{
		if (a_look.kind == Kind::kStar) {
			return a_s.starGem && a_look.gemRgb ? *a_look.gemRgb : a_look.rgb;
		}
		if (a_look.choice != ColorChoice::kNone) {
			const auto side = a_s.side[static_cast<std::size_t>(a_look.choice) - 1];
			return side == 2 && a_look.third ? *a_look.third : side == 0 ? a_look.rgb :
			                                                               a_look.second;
		}
		return a_look.glow && (a_look.glowAlways || !a_s.authorPick) ? *a_look.glow : a_look.rgb;
	}

	// the color a gem's light wears: the color found for it, richer - a color taken as given stays as it is
	[[nodiscard]] inline Rgb ColorAt(const Look& a_look, const Settings& a_s) noexcept
	{
		return a_look.exact ? FoundColor(a_look, a_s) : Richer(FoundColor(a_look, a_s));
	}

	// whether a mod's gems are handed back to its own light (the menu's switch for it, on our lights)
	[[nodiscard]] inline bool HandedBack(const Settings& a_s, std::string_view a_mod) noexcept
	{
		return std::ranges::any_of(a_s.handBack, [a_mod](const std::string& a_name) { return SameText(a_name, a_mod); });
	}

	// a mod's gems handed back to its light (a_back), or taken again; false when nothing changed - the name is empty, too long,
	// not plain text or damaged, or the list is full
	inline bool HandBack(Settings& a_s, std::string_view a_mod, bool a_back)
	{
		const auto mod = Trim(a_mod);
		const auto it = std::ranges::find_if(a_s.handBack, [mod](const std::string& a_name) { return SameText(a_name, mod); });
		if (!a_back) {
			if (it == a_s.handBack.end()) {
				return false;
			}
			a_s.handBack.erase(it);
			return true;
		}
		const bool plain = std::ranges::none_of(mod, [](unsigned char a_c) { return a_c < 0x20; });
		const bool damaged = mod.find(kDamageMark) != std::string_view::npos;
		if (it != a_s.handBack.end() || mod.empty() || mod.size() > kLongestModName || !plain || damaged || a_s.handBack.size() >= kMostHandedBack) {
			return false;
		}
		a_s.handBack.emplace_back(mod);
		return true;
	}

	// whether another light on a gem is left to its mod, ours off that gem: always on another mod's lights; on ours only where that
	// mod's gems are handed back. a_otherLight: another light really hangs on the gem or its model carries one that shines in this
	// game (GemLights.cpp OtherLights) - a claim alone is no light: a file may claim a gem it does not light here
	[[nodiscard]] inline bool LeftToTheirs(WhoLights a_who, bool a_otherLight, bool a_handedBack) noexcept
	{
		return a_otherLight && (a_who == WhoLights::kOthers || (a_who == WhoLights::kOurs && a_handedBack));
	}

	// whether ours goes on a gem: never on the game's own lights, else wherever its other light is not left to its mod
	[[nodiscard]] inline bool OursOn(WhoLights a_who, bool a_otherLight, bool a_handedBack) noexcept
	{
		return a_who != WhoLights::kGame && !LeftToTheirs(a_who, a_otherLight, a_handedBack);
	}

	// a gem's strength; a_same ("Same reach"): its own brightness at a common gem's reach - a light's reach goes with its fade over its
	// cutoff, so that ratio is the common gem's (past Community Shaders' highest cutoff ShownFor dims the fade instead). The two stars keep
	// their own, under the Stars slider
	[[nodiscard]] inline Strength StrengthAt(Kind a_kind, bool a_same) noexcept
	{
		const auto& own = kStrength[static_cast<std::size_t>(a_kind)];
		if (!a_same || a_kind == Kind::kStar) {
			return own;
		}
		const auto& common = kStrength[static_cast<std::size_t>(Kind::kCommon)];
		return { own.fade, own.fade * common.cutoff / common.fade };
	}

	// what a gem of this kind is drawn with for the menu's settings on the lighting found (GemLights.cpp Follow): a_inverseSquare =
	// Community Shaders' lights, a_vanilla = the game's own lighting without an ENB
	[[nodiscard]] inline Shown ShownAt(Kind a_kind, bool a_inverseSquare, bool a_vanilla, const Settings& a_s, float a_pulse = 1.0f) noexcept
	{
		const float stars = a_kind == Kind::kStar ? static_cast<float>(a_s.stars) / 100.0f : 1.0f;
		const float kind = gTuning.strength[static_cast<std::size_t>(a_kind)];
		return ShownFor(StrengthAt(a_kind, a_s.sameReach), a_inverseSquare, BrightnessFor(a_s.brightness, a_vanilla) * kind,
			static_cast<float>(a_s.reach) / 100.0f * stars, a_pulse, stars);
	}

	// a setting's value as a number: digits, or true / false, on / off, yes / no, as a hand-edited file may hold it
	[[nodiscard]] inline std::optional<int> SettingNumber(std::string_view a_value) noexcept
	{
		constexpr std::array<std::pair<std::string_view, int>, 6> kWords{ { { "true", 1 }, { "on", 1 }, { "yes", 1 }, { "false", 0 },
			{ "off", 0 }, { "no", 0 } } };
		for (const auto& [word, n] : kWords) {
			if (SameText(a_value, word)) {
				return n;
			}
		}
		int v = 0;
		const auto [end, ec] = std::from_chars(a_value.data(), a_value.data() + a_value.size(), v);
		return ec == std::errc{} && end == a_value.data() + a_value.size() ? std::optional(v) : std::nullopt;
	}

	// the file's text over a_out's values (the defaults, for a fresh table); keys in any case; a note after a value (; or #) is
	// left out; a value that does not read keeps the one it had; every number clamped to its slider. Returns the key lines read.
	// a_whoMoved: set when the file held only the old default of whose light, which is not taken
	inline std::size_t ReadSettings(std::istream& a_in, Settings& a_out, bool* a_whoMoved = nullptr)
	{
		std::size_t lines = 0;
		std::string line;
		// "Star light" stood on the metal by default before: a file that only holds that default moves to the gem once, a player's own
		// pick carries StarPicked
		std::optional<bool> starGem;
		bool                starPicked = false;
		// "Whose light" stood on another mod's lights by default before: a file that only holds that default moves to ours once;
		// another choice, or one made since (WhoPicked), is the player's own
		std::optional<WhoLights> who;
		bool                     whoPicked = false;
		while (a_in && std::getline(a_in, line)) {
			auto text = Trim(line);
			if (text.starts_with("\xEF\xBB\xBF")) {
				text = Trim(text.substr(3));  // the UTF-8 mark an editor may put before the first line
			}
			if (text.empty() || text.front() == ';' || text.front() == '#' || text.front() == '[') {
				continue;
			}
			const auto eq = text.find('=');
			if (eq == std::string_view::npos) {
				continue;
			}
			const auto key = Trim(text.substr(0, eq));
			// a mod's name is taken whole: a folder's name may hold ; or #
			if (SameText(key, "HandBack")) {
				lines += HandBack(a_out, text.substr(eq + 1), true) ? 1 : 0;
				continue;
			}
			auto val = Trim(text.substr(eq + 1));
			val = Trim(val.substr(0, val.find_first_of(";#")));
			const auto read = SettingNumber(val);
			if (!read) {
				continue;
			}
			const int v = *read;
			++lines;
			if (SameText(key, "Lights")) {
				a_out.on = v != 0;
			} else if (SameText(key, "Brightness")) {
				a_out.brightness = std::clamp(v, kBrightnessMin, kBrightnessMax);
			} else if (SameText(key, "Reach")) {
				a_out.reach = std::clamp(v, kReachMin, kReachMax);
			} else if (SameText(key, "SameReach")) {
				a_out.sameReach = v != 0;
			} else if (SameText(key, "Stars")) {
				a_out.stars = std::clamp(v, kStarsMin, kStarsMax);
			} else if (SameText(key, "Pulse")) {
				a_out.pulse = v != 0;
			} else if (SameText(key, "WhoLights")) {
				who = static_cast<WhoLights>(std::clamp(v, 0, 2));
			} else if (SameText(key, "WhoPicked")) {
				whoPicked = v != 0;
			} else if (SameText(key, "HandBackModelLights")) {
				a_out.modelLights = v != 0;
			} else if (SameText(key, "AuthorPick")) {
				a_out.authorPick = v != 0;
			} else if (SameText(key, "StarGem")) {
				starGem = v != 0;
			} else if (SameText(key, "StarPicked")) {
				starPicked = v != 0;
			} else if (SameText(key, "NewFilledPink")) {
				a_out.pink = static_cast<std::uint8_t>(std::clamp(v, 0, 2));
			} else if (const auto it = std::ranges::find_if(kGemSwitchKeys, [&](std::string_view a_k) { return SameText(key, a_k); });
				it != kGemSwitchKeys.end()) {
				a_out.gems[static_cast<std::size_t>(it - kGemSwitchKeys.begin())] = v != 0;
			} else if (const auto c = std::ranges::find_if(kColorChoiceTexts, [&](const ColorChoiceText& a_c) { return SameText(key, a_c.key); });
				c != kColorChoiceTexts.end()) {
				a_out.side[static_cast<std::size_t>(c - kColorChoiceTexts.begin())] = static_cast<std::uint8_t>(std::clamp(v, 0, ChoiceSides(*c) - 1));
			} else {
				--lines;  // a key this version does not know
			}
		}
		if (starGem && starPicked) {
			a_out.starGem = *starGem;
		}
		if (who && (whoPicked || *who != WhoLights::kOthers)) {
			a_out.who = *who;
		} else if (who && a_whoMoved) {
			*a_whoMoved = true;
		}
		return lines;
	}

	inline void WriteSettings(const Settings& a_s, std::ostream& a_out)
	{
		a_out << "; Illuminated - Soul Gem Hub - written by its menu (SKSE Menu Framework). Change these in game, not here.\n"
			  << "[Settings]\nLights=" << (a_s.on ? 1 : 0) << "\nBrightness=" << a_s.brightness << "\nReach=" << a_s.reach << "\nSameReach=" << (a_s.sameReach ? 1 : 0) << "\nStars=" << a_s.stars
			  << "\nPulse=" << (a_s.pulse ? 1 : 0) << "\nWhoLights=" << static_cast<int>(a_s.who) << "\nWhoPicked=1\nHandBackModelLights="
			  << (a_s.modelLights ? 1 : 0) << "\nAuthorPick=" << (a_s.authorPick ? 1 : 0) << "\nStarGem=" << (a_s.starGem ? 1 : 0) << "\nStarPicked=1\nNewFilledPink=" << static_cast<int>(a_s.pink) << '\n';
		for (std::size_t i = 0; i < kGemSwitches; ++i) {
			a_out << kGemSwitchKeys[i] << '=' << (a_s.gems[i] ? 1 : 0) << '\n';
		}
		for (std::size_t i = 0; i < kColorChoices; ++i) {
			a_out << kColorChoiceTexts[i].key << '=' << static_cast<int>(a_s.side[i]) << '\n';
		}
		for (const auto& mod : a_s.handBack) {
			a_out << "HandBack=" << mod << '\n';
		}
	}

	// the bytes of a file read piece by piece that lie in one window (a_from, for a_size): a texture's one mip, so the rest of the file
	// is never kept. Pieces come in file order; one that leaves a gap stops the window filling, and a window not full is no read
	class ByteWindow
	{
	public:
		void Open(std::size_t a_from, std::size_t a_size)
		{
			from = a_from;
			size = a_size;
			bytes.clear();
			bytes.reserve(a_size);
		}

		void Take(std::span<const std::uint8_t> a_piece, std::size_t a_at)
		{
			const auto lo = (std::max)(a_at, from);
			const auto hi = (std::min)(a_at + a_piece.size(), from + size);
			if (lo >= hi || lo != from + bytes.size()) {
				return;
			}
			bytes.insert(bytes.end(), a_piece.begin() + static_cast<std::ptrdiff_t>(lo - a_at), a_piece.begin() + static_cast<std::ptrdiff_t>(hi - a_at));
		}

		[[nodiscard]] bool                             Full() const noexcept { return size > 0 && bytes.size() == size; }
		[[nodiscard]] const std::vector<std::uint8_t>& Bytes() const noexcept { return bytes; }

	private:
		std::size_t               from{ 0 };
		std::size_t               size{ 0 };
		std::vector<std::uint8_t> bytes;
	};

	// a DDS header with its DX10 part: the pixel format's flags (at 80) name a four-letter code and the code (at 84) is "DX10", as
	// DirectXTex judges it - the letters alone can stand in an unused field of a plain header
	[[nodiscard]] inline bool HasDx10Part(std::span<const std::uint8_t> a_head) noexcept
	{
		constexpr std::uint8_t kFourCC = 0x4;
		return a_head.size() >= 88 && (a_head[80] & kFourCC) != 0 && a_head[84] == 'D' && a_head[85] == 'X' && a_head[86] == '1' &&
		       a_head[87] == '0';
	}

	// one mip of a texture as a DDS file of its own: the texture's own header (its DX10 part too when it has one), now saying one 2D image
	// a_width x a_height with one mip, then a_mip's bytes. DirectXTex decodes it as it decodes the whole file, so a legacy layout's fixups
	// (an unused alpha made opaque, channels put in order, luminance made grey) are its own and the one mip looks as the texture does.
	// Empty for a header too short for a DDS one or a size no DDS header holds
	[[nodiscard]] inline std::vector<std::uint8_t> OneMipDds(std::span<const std::uint8_t> a_head, std::size_t a_width, std::size_t a_height,
		std::span<const std::uint8_t> a_mip)
	{
		// "DDS ", then the 124-byte header: flags at 8, height 12, width 16, pitch or linear size 20, depth 24, mip count 28, the pixel
		// format's four letters at 84, caps2 at 112; the DX10 part's misc flags at 136 and array size at 140
		constexpr std::size_t   kHead = 128, kDx10Head = 148;
		constexpr std::uint32_t kPitch = 0x8, kMipCount = 0x20000, kLinearSize = 0x80000, kDepth = 0x800000, kCube = 0x4;
		if (a_head.size() < kHead || a_head[0] != 'D' || a_head[1] != 'D' || a_head[2] != 'S' || a_head[3] != ' ' || a_width == 0 ||
			a_height == 0 || a_width > 0xFFFFFFFFu || a_height > 0xFFFFFFFFu) {
			return {};
		}
		const bool dx10 = HasDx10Part(a_head);
		if (dx10 && a_head.size() < kDx10Head) {
			return {};
		}
		std::vector<std::uint8_t> out(a_head.begin(), a_head.begin() + static_cast<std::ptrdiff_t>(dx10 ? kDx10Head : kHead));
		out.insert(out.end(), a_mip.begin(), a_mip.end());
		const auto get = [&out](std::size_t a_at) {
			return static_cast<std::uint32_t>(out[a_at]) | static_cast<std::uint32_t>(out[a_at + 1]) << 8 |
			       static_cast<std::uint32_t>(out[a_at + 2]) << 16 | static_cast<std::uint32_t>(out[a_at + 3]) << 24;
		};
		const auto put = [&out](std::size_t a_at, std::uint32_t a_value) {
			for (std::size_t i = 0; i < 4; ++i) {
				out[a_at + i] = static_cast<std::uint8_t>(a_value >> (8 * i));
			}
		};
		put(8, (get(8) | kMipCount) & ~(kPitch | kLinearSize | kDepth));
		put(12, static_cast<std::uint32_t>(a_height));
		put(16, static_cast<std::uint32_t>(a_width));
		put(20, 0);
		put(24, 0);
		put(28, 1);
		put(112, 0);  // no cube map faces, no volume
		if (dx10) {
			put(136, get(136) & ~kCube);
			put(140, 1);
		}
		return out;
	}
}
