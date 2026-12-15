// Soul Gem Hub - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE.txt and the notice at the top of main.cpp.
//
// SoulGemHub\Settings.ini, written by the menu (settings live in the SKSE menu only): the live table (GemMath.h's
// Settings, read and written by the game-free reader and writer the off-game tests run) under one lock.

#include "Plugin.h"
#include "SettingsFile.h"

namespace Plugin
{
	namespace
	{
		constexpr const char* kPath = "Data/SKSE/Plugins/SoulGemHub/Settings.ini";

		std::mutex       gLock;
		Gems::Settings   gS;                         // under gLock
		std::atomic_bool gUnread{ false };           // the file is there and was not read whole: never written over this session
		std::atomic_bool gDamaged{ false };          // held unread only for a few letters that are not UTF-8: its values are used
		std::atomic_bool gAdvancedUnread{ false };   // set once, after gUnreadFiles: an Advanced Settings file was not read whole
		std::atomic_bool gAdvancedDamaged{ false };  // set once: an Advanced Settings file was read with a few letters that are not UTF-8
		std::string      gUnreadFiles;               // the files not read whole, by name, written once before gAdvancedUnread
		std::atomic_bool gSettingsAbsent{ false };   // the load itself saw no Settings.ini (a first start)
		std::atomic_bool gSettingsTaken{ false };    // gS took the file's values (a failure after that leaves them read, not held)
		std::atomic_bool gAdvancedTaken{ false };    // gTuning took the Advanced Settings' values (likewise)
	}

	// the Advanced Settings file (AdvancedSettings.h): the fine values the menu does not show, read once here before any light is made - the
	// shipped file, then the player's Custom file over it (no download carries that one, so an update never replaces a player's values)
	void LoadAdvanced()
	{
		bool       wrote = false;
		const auto folder = std::filesystem::path(kPath).parent_path();
		const auto r = AdvancedSettings::Load(folder, Gems::kAdvancedTitle, Gems::kAdvancedKnobs, wrote);
		// the flags and the values first, so a failure in a name or a log line below loses only that: the names are written before
		// the flag that publishes them (a name that cannot be made leaves none, and the menu names the Advanced Settings itself)
		if (r.failed) {
			try {
				for (const auto& file : r.unread) {
					gUnreadFiles += (gUnreadFiles.empty() ? "" : ", ") + file;
				}
			} catch (...) {
				gUnreadFiles.clear();
			}
			gAdvancedUnread.store(true, std::memory_order_release);
		}
		if (r.damaged) {
			gAdvancedDamaged.store(true, std::memory_order_release);
		}
		Gems::gTuning = Gems::TuningOf(r.values);
		gAdvancedTaken.store(true, std::memory_order_release);
		for (const auto& warning : r.warnings) {
			SKSE::log::warn("advanced settings: {}", warning);
		}
		SKSE::log::info("advanced settings: {} value(s) of {} read in {}{}", r.read, Gems::kAdvancedKnobs.size(), folder.string(),
			wrote ? "; there was no file, so one was written at the defaults" : "");
		SKSE::log::info("advanced settings: {}", AdvancedSettings::Changed(Gems::kAdvancedKnobs, r.values));
	}

	void LoadSettings()
	{
		// a file that is there and could not be read whole keeps the defaults for this session (a damaged one its own values) and is
		// never written over
		const auto file = SettingsFile::Whole(kPath);
		gSettingsAbsent = file.state == SettingsFile::State::kAbsent;
		if (file.Unreadable()) {
			gUnread = true;
			gDamaged = file.Damaged();
			SKSE::log::warn("settings: {} is there but {}: {} this session and the file is left as it is", kPath, file.why,
				file.Damaged() ? "its values are used" : "the defaults are used");
		}
		std::istringstream in(file.text);
		Gems::Settings     read;
		bool               whoMoved = false;
		const auto         lines = Gems::ReadSettings(in, read, &whoMoved);
		if (whoMoved) {
			SKSE::log::info("settings: the file held the old default of whose light (another mod's lights) with no pick of the player's - it moves to our lights");
		}
		SetSettings(read);  // in the menu's steps of 5, as every other way in
		gSettingsTaken = true;
		const auto  s = SettingsNow();
		std::string off;
		for (std::size_t i = 0; i < Gems::kGemSwitches; ++i) {
			if (!s.gems[i]) {
				off += (off.empty() ? "" : ", ") + std::string(Gems::kGemSwitchKeys[i]);
			}
		}
		std::string moved;
		for (std::size_t i = 0; i < Gems::kColorChoices; ++i) {
			if (s.side[i]) {
				moved += (moved.empty() ? "" : ", ") + std::string(Gems::kColorChoiceTexts[i].key) + " " + std::string(Gems::SideWords(Gems::kColorChoiceTexts[i], s.side[i]));
			}
		}
		std::string back;
		for (const auto& mod : s.handBack) {
			back += (back.empty() ? "" : ", ") + mod;
		}
		const char* who = s.who == Gems::WhoLights::kOurs ? "ours" : s.who == Gems::WhoLights::kGame ? "the game's own" :
		                                                                                               "another mod's";
		SKSE::log::info("settings: lights {}, brightness {}%, reach {}%, same reach {}, stars {}%, soft pulse {}, light color {}, star light {}, whose light {}, handed back: {}, model lights {}, color choices moved: {}, gems switched off: {} ({} line(s) read)",
			s.on ? "on" : "off", s.brightness, s.reach, s.sameReach ? "on" : "off", s.stars, s.pulse ? "on" : "off", s.authorPick ? "Author pick" : "the gem's own glow",
			s.starGem ? "the gem" : "the metal", who, back.empty() ? "none" : back, s.modelLights ? "kept" : "put out", moved.empty() ? "none" : moved, off.empty() ? "none" : off, lines);
	}

	bool SettingsUnread() noexcept { return gUnread.load(std::memory_order_relaxed); }

	// LoadSettings threw: a file that is there and whose values were not taken is held as unread, so no save this session writes the
	// defaults over it; one the load itself found not there (a first start) holds nothing to keep.
	// Returns what happened, for the log line
	const char* MarkSettingsUnread() noexcept
	{
		if (gSettingsTaken.load(std::memory_order_relaxed)) {
			return "the values it had taken stay in use (only the log lines after failed)";
		}
		// the load's own look, never a new one: a file an editor moved aside for a moment would read as gone and be saved over
		if (gSettingsAbsent.load(std::memory_order_relaxed) && !gUnread.load(std::memory_order_relaxed)) {
			return "every setting keeps its default this session (there is no file yet, so a save writes one)";
		}
		// the defaults are in use, so the menu must not say a damaged file's values are
		gDamaged.store(false, std::memory_order_relaxed);
		gUnread.store(true, std::memory_order_relaxed);
		return "every setting keeps its default this session and the file is not saved over";
	}

	// LoadAdvanced threw: before its values were taken they keep their defaults and the menu names the Advanced Settings (AdvancedUnread);
	// after, only a log line was lost. Returns what happened, for the log line
	const char* MarkAdvancedUnread() noexcept
	{
		if (gAdvancedTaken.load(std::memory_order_acquire)) {
			return "the values it had taken stay in use (only the log lines after failed)";
		}
		gAdvancedUnread.store(true, std::memory_order_release);
		return "every value keeps its default this session";
	}

	bool SettingsDamaged() noexcept { return gDamaged.load(std::memory_order_relaxed); }

	std::string AdvancedUnread()
	{
		if (!gAdvancedUnread.load(std::memory_order_acquire)) {
			return {};
		}
		// a failed read that could store no file name (no memory then) still names the Advanced Settings, so the menu keeps its warning
		return gUnreadFiles.empty() ? std::string(Gems::kAdvancedTitle) + " - Advanced Settings" : gUnreadFiles;
	}
	bool AdvancedDamaged() noexcept { return gAdvancedDamaged.load(std::memory_order_acquire); }

	// written beside the file and moved over it (as Dynamic Wards and Illuminated save theirs): a crash or a full disk mid-write
	// leaves the old file, never half of one. One save at a time, each with its own snapshot
	bool SaveSettings()
	{
		if (gUnread) {
			static std::atomic_bool told{ false };
			if (!told.exchange(true)) {
				SKSE::log::warn("settings: not saved this session - {} was not read whole", kPath);
			}
			return false;
		}
		static std::mutex  writing;
		std::scoped_lock   w{ writing };
		std::ostringstream out;
		{
			std::scoped_lock l{ gLock };
			Gems::WriteSettings(gS, out);
		}
		const std::string tmp = std::string(kPath) + ".tmp";
		std::error_code   ec;
		std::filesystem::create_directories(std::filesystem::path(kPath).parent_path(), ec);
		if (const int cause = SettingsFile::WriteText(tmp, out.str(), true); cause != 0) {
			SKSE::log::warn("settings: {} could not be written ({})", kPath, SettingsFile::Cause(cause));
			std::filesystem::remove(tmp, ec);
			return false;
		}
		if (std::filesystem::rename(tmp, kPath, ec); ec) {
			SKSE::log::warn("settings: {} could not be replaced ({})", kPath, ec.message());
			std::filesystem::remove(tmp, ec);
			return false;
		}
		return true;
	}

	Gems::Settings SettingsNow()
	{
		std::scoped_lock l{ gLock };
		return gS;
	}

	namespace
	{
		// clamped, in steps of 5 (the menu's steps), whoever set it - the menu, DevBench or the file
		void Clamp(Gems::Settings& a_s)
		{
			a_s.brightness = std::clamp((std::clamp(a_s.brightness, Gems::kBrightnessMin, Gems::kBrightnessMax) + 2) / 5 * 5, Gems::kBrightnessMin, Gems::kBrightnessMax);
			a_s.reach = std::clamp((std::clamp(a_s.reach, Gems::kReachMin, Gems::kReachMax) + 2) / 5 * 5, Gems::kReachMin, Gems::kReachMax);
			a_s.who = static_cast<Gems::WhoLights>(std::clamp(static_cast<int>(a_s.who), 0, 2));
			a_s.stars = std::clamp((std::clamp(a_s.stars, Gems::kStarsMin, Gems::kStarsMax) + 2) / 5 * 5, Gems::kStarsMin, Gems::kStarsMax);
		}
	}

	// both build the new settings in a copy and move it in whole: a copy or change that throws halfway leaves gS as it was
	void SetSettings(const Gems::Settings& a_settings)
	{
		Gems::Settings next = a_settings;
		Clamp(next);
		std::scoped_lock l{ gLock };
		gS = std::move(next);
	}

	void UpdateSettings(const std::function<void(Gems::Settings&)>& a_change)
	{
		std::scoped_lock l{ gLock };
		Gems::Settings   next = gS;
		a_change(next);
		Clamp(next);
		gS = std::move(next);
	}
}
