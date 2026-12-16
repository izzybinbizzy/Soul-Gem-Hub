// Soul Gem Hub - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE.txt and the notice at the top of main.cpp.
//
// What the files share. Each block names the file that defines it.

#pragma once

#include "GemMath.h"

namespace Plugin
{
	using Gems::Lower;

	// Runs a_work and lets no exception out: inside a hook or per-frame code one would end the game. The first failure at
	// each place is logged, later ones there are skipped quietly (Illuminated's LightKit::Guarded).
	template <class F>
	inline void Guarded(const char* a_where, F&& a_work) noexcept
	{
		static std::atomic<bool> told{ false };
		try {
			std::forward<F>(a_work)();
		} catch (const std::exception& e) {
			if (!told.exchange(true)) {
				try {  // the log line itself may throw (low memory) - never out of a noexcept function
					SKSE::log::error("{}: stopped by an error ({}); later ones here are skipped quietly", a_where, e.what());
				} catch (...) {
				}
			}
		} catch (...) {
			if (!told.exchange(true)) {
				try {
					SKSE::log::error("{}: stopped by an unknown error; later ones here are skipped quietly", a_where);
				} catch (...) {
				}
			}
		}
	}

	// a_job on the game's main thread at the next chance (SKSE's task interface); false when it could not be queued
	template <class F>
	[[nodiscard]] bool Later(const char* a_where, F&& a_job) noexcept
	{
		try {
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddTask([a_where, job = std::forward<F>(a_job)]() { Guarded(a_where, job); });
				return true;
			}
		} catch (...) {
		}
		return false;
	}

	// ------------------------------------------------------------------ Lighting.cpp: which lighting the game draws with
	enum class Lighting : int
	{
		kShaders = 0,  // Community Shaders: inverse square lights
		kEnb = 1,      // an ENB: the game's own lighting, every light drawn plain
		kVanilla = 2,  // the game's own lighting, every light drawn plain
	};
	void                      ReadLighting();   // data load, before any light is made
	[[nodiscard]] Lighting    LightingFound();  // never picked by the player (Illuminated's rule)
	[[nodiscard]] const char* LightingName(Lighting a_lighting);
	[[nodiscard]] bool        InverseSquare();            // the lights are written in Community Shaders' inverse-square words
	[[nodiscard]] bool        LightLimitFix();            // CommunityShaders.dll is loaded: a light of ours carries Light Limit Fix's words, inverse square or not
	bool                      ReadShadowSystemAgain();    // after a loading screen, on the main thread: true when the shader mod's local shadows were switched off
	[[nodiscard]] bool        ShadowSystemSwitchedOff();  // a menu closed, on the main thread: the same, once the shader mod's settings were saved
	[[nodiscard]] bool        ShadowSystem();             // Open Shaders, or Bottled Shaders with Local Light Shadows on: a shadow light of ours past the game's four slots stays lit
	[[nodiscard]] std::string LightingReport();

	// ------------------------------------------------------------------ Settings.cpp: SoulGemHub\Settings.ini, written by the menu
	void                         LoadSettings();
	void                         LoadAdvanced();                 // the Advanced Settings file, once at game start, before any light (Gems::gTuning)
	bool                         SaveSettings();                 // any thread; false when the file could not be written (logged)
	[[nodiscard]] bool           SettingsUnread() noexcept;      // the file is there and was not read whole: nothing saved this session
	const char*                  MarkSettingsUnread() noexcept;  // LoadSettings threw: a file there whose values were not taken is held
	const char*                  MarkAdvancedUnread() noexcept;  // LoadAdvanced threw: values not yet taken keep their defaults, the menu says so
	[[nodiscard]] bool           SettingsDamaged() noexcept;     // held unread only for a few letters that are not UTF-8: its values are used
	[[nodiscard]] std::string    AdvancedUnread();               // the Advanced Settings files not read whole, by name, or empty: their values are not used
	[[nodiscard]] bool           AdvancedDamaged() noexcept;     // an Advanced Settings file read with a few letters that are not UTF-8: its readable values used
	[[nodiscard]] Gems::Settings SettingsNow();
	void                         SetSettings(const Gems::Settings& a_settings);  // clamped; the caller saves and applies
	// one change made under the lock, so a menu change and a DevBench change at the same moment both land; clamped
	void UpdateSettings(const std::function<void(Gems::Settings&)>& a_change);

	// ------------------------------------------------------------------ GemLights.cpp: the gems and their lights
	void                      FindGems();                         // data load: which forms are soul gems we light, and how each looks
	void                      WatchGems();                        // data load: the game's events that make a look
	void                      LookAfterLoad();                    // a game has loaded: one look, walking the loaded references
	void                      DropGemLights(bool a_saveLoading);  // a game loads (true: other mods' put-out lights given back), a new one starts, the main menu
	void                      SaveLoadEnded(bool a_loaded);       // SKSE's post-load: a failed load gives back what waited on a queued removal
	void                      ApplyNow();                         // main thread: the settings onto every light now (the menu, DevBench)
	void                      RefreshLights();                    // main thread: the settings onto the lights already hung, even while the game is paused
	[[nodiscard]] std::size_t GemLightCount();
	// what the load order dresses its filled gems in, for the menu: family name -> count of filled gem records
	[[nodiscard]] std::vector<std::pair<std::string, std::size_t>> GemFamilies();
	[[nodiscard]] std::vector<std::pair<std::string, std::size_t>> GemsBlocked();            // mod -> gem records unlit until its author allows it
	[[nodiscard]] std::string                                      RusticFound();            // "Sorted", "Unsorted", "both", or "" when none of its gems is lit
	[[nodiscard]] std::array<std::size_t, 4>                       GemsOtherLighters();      // gem records another light mod lights too, by Gems::Owner
	[[nodiscard]] std::size_t                                      GemsOtherLightsPutOut();  // placed gems near the player whose other light is put out for ours
	// the mods whose Light Placer files light our gems (named by their folder) -> the gem records each lights; the gems near her
	// left to another mod's light at the last look, by that mod or by the look whose model carries its own light
	struct GemsLeft
	{
		std::vector<std::pair<std::string, std::size_t>> byMod, byModel;
	};
	[[nodiscard]] std::vector<std::pair<std::string, std::size_t>> GemsLitBy();
	[[nodiscard]] GemsLeft                                         GemsLeftNear();
	[[nodiscard]] bool                                             GemsUnnamedLightSeen();                        // a gem has worn a light no Light Placer file names
	[[nodiscard]] bool                                             GemsModelLightSeen();                          // a gem has worn only its own model's light
	[[nodiscard]] bool                                             LightColorMatters();                           // "Light color" changes a lit gem
	[[nodiscard]] bool                                             ColorChoiceFound(Gems::ColorChoice a_choice);  // its gem mod is loaded: the menu offers it
	[[nodiscard]] bool                                             PinkFound();                                   // New Filled Soul Gems is loaded: the menu offers where its pink goes
	[[nodiscard]] bool                                             PinkOnEmptyNow();                              // its pink is on the empty gems now, else on the filled ones
	[[nodiscard]] std::string                                      GemsReport();                                  // for DevBench (JSON)
	[[nodiscard]] std::string                                      GlowNow(RE::FormID a_ref);                     // main thread: the glow each lit shape of a placed gem shows now (JSON)

	// ------------------------------------------------------------------ Menu.cpp / DevBench.cpp
	void RegisterMenu();
	bool ShowTestPage(bool a_open);  // devbench only, never saved: the settings page in a window of its own
	void OfferToDevBench();
}
