// A league pak's player photos (Pick Your Crew, crew.cpp): packs/<id>/headshots.json, a file older apps never open (they
// refuse unknown keys in pack.json, so the ids can't go there). Header only, so tests/crew_league_test.cpp checks it
// without the app (make test-crew).
//
//   {"format": "blitz-headshots/1", "source": "espn-college-football",
//    "players": {"lg-<team>-<number>-<name>": "<ESPN athlete id>", ...}}
//
// The keys are crew_league.h's ids. Only ESPN's college-football headshots are a source so far; any other "source" (the
// CFL has none) is read as no photos. The photos are never inside the pak: crew.cpp fetches them as it does the NFL's.
// Whether they are shown at all is the pak's own pak.json "headshots": true and the server catalog's switch.
#pragma once
#include <algorithm>
#include <map>
#include <string>

#include "json/json.hpp"

namespace blitz::league_headshots {
    inline constexpr const char* source_espn_cfb = "espn-college-football";

    // An ESPN athlete id: digits, as many as ESPN has ever used (it goes into a file name and a URL).
    inline bool valid_athlete(const std::string& s) {
        return !s.empty() && s.size() <= 12 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
    }

    // crew id -> ESPN athlete id; empty for text that isn't a headshots file or names another source.
    inline std::map<std::string, std::string> parse(const std::string& text) {
        std::map<std::string, std::string> out;
        nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
        if (!j.is_object() || j.value("format", "") != "blitz-headshots/1" || j.value("source", "") != source_espn_cfb) return out;
        auto it = j.find("players");
        if (it == j.end() || !it->is_object()) return out;
        for (auto& [id, v] : it->items())
            if (v.is_string() && valid_athlete(v.get<std::string>())) out[id] = v.get<std::string>();
        return out;
    }

    // The face's name on disk and in the queues: college ids are kept apart from the NFL's ("cfb" + id), so the two
    // lists never share a cached photo.
    inline std::string face_key(const std::string& athlete) { return "cfb" + athlete; }
    // The college athlete id in a face key from face_key, or "" (an NFL key, or anything else).
    inline std::string athlete_of_key(const std::string& key) {
        return key.rfind("cfb", 0) == 0 && valid_athlete(key.substr(3)) ? key.substr(3) : std::string{};
    }
    inline std::string url_of_key(const std::string& key) {
        return "https://a.espncdn.com/combiner/i?img=/i/headshots/college-football/players/full/" + athlete_of_key(key) +
               ".png&w=96&h=70&format=jpg";
    }
}
