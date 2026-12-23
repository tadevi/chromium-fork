// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/profile_dialog/profile_dialog_data.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/fork/profile_dialog/profile_dialog_user_agents.h"
#include "chrome/common/chrome_version.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace profile_dialog {
namespace {

TEST(ProfileDialogTimeZones, CanonicalLocationLabelsAndOrder) {
  const auto choices = BuildTimeZoneChoices();
  ASSERT_GT(choices.size(), 350u);
  EXPECT_EQ(choices.front().label, u"System (default)");
  EXPECT_TRUE(choices.front().id.empty());
  std::set<std::string> ids;
  for (size_t i = 1; i < choices.size(); ++i) {
    const auto& choice = choices[i];
    EXPECT_FALSE(choice.id.starts_with("Etc/")) << choice.id;
    EXPECT_NE(choice.id.find('/'), std::string::npos);
    EXPECT_EQ(choice.id, CanonicalTimeZone(choice.id));
    EXPECT_TRUE(ids.insert(choice.id).second);
    EXPECT_TRUE(choice.label.starts_with(u"(UTC"));
    EXPECT_NE(choice.label.find(u", "), std::u16string::npos);
    EXPECT_NE(choice.label.find(base::UTF8ToUTF16(choice.id)),
              std::u16string::npos);
    if (i > 1) {
      const auto& previous = choices[i - 1];
      EXPECT_LT(std::tie(previous.offset_minutes, previous.name, previous.id),
                std::tie(choice.offset_minutes, choice.name, choice.id));
    }
  }
  EXPECT_FALSE(ids.contains("Asia/Saigon"));
  EXPECT_TRUE(ids.contains("Asia/Ho_Chi_Minh"));
}

TEST(ProfileDialogTimeZones, MapsLegacyIDs) {
  EXPECT_EQ("Asia/Ho_Chi_Minh", CanonicalTimeZone("Asia/Saigon"));
  EXPECT_EQ("Asia/Kolkata", CanonicalTimeZone("Asia/Calcutta"));
  EXPECT_EQ("America/New_York", CanonicalTimeZone("US/Eastern"));
  EXPECT_EQ("Europe/Kyiv", CanonicalTimeZone("Europe/Kiev"));
  EXPECT_TRUE(CanonicalTimeZone("Not/A_Zone").empty());
  EXPECT_TRUE(CanonicalTimeZone("").empty());
}

TEST(ProfileDialogTimeZones, SearchCityIdCountryAndCompactOffset) {
  const auto choices = BuildTimeZoneChoices();
  const auto it =
      std::ranges::find(choices, "Asia/Ho_Chi_Minh", &TimeZoneChoice::id);
  ASSERT_NE(it, choices.end());
  for (const auto* query : {u"ho chi", u"HO CHI", u"Asia/Ho_Chi_Minh",
                            u"vietnam", u"+7", u"+07:00", u"vietnam +7"}) {
    EXPECT_TRUE(MatchesPickerSearch(it->label, query))
        << base::UTF16ToUTF8(query);
  }
  EXPECT_FALSE(MatchesPickerSearch(it->label, u"-7"));
  EXPECT_FALSE(MatchesPickerSearch(it->label, u"vietnam +8"));
  EXPECT_TRUE(MatchesPickerSearch(it->label, u""));
  EXPECT_TRUE(MatchesPickerSearch(it->label, u"  \t"));
}

TEST(ProfileDialogTimeZones, OnlyFullSelectedLabelsCommit) {
  const auto choices = BuildTimeZoneChoices();
  EXPECT_EQ(FindPickerChoice(choices, u"System (default)"), 0u);
  EXPECT_FALSE(FindPickerChoice(choices, u"ho chi"));
  EXPECT_FALSE(FindPickerChoice(choices, u"unknown"));
  EXPECT_FALSE(FindPickerChoice(choices, u""));
  for (size_t i = 0; i < choices.size(); ++i) {
    EXPECT_EQ(FindPickerChoice(choices, choices[i].label), i);
  }
}

TEST(ProfileDialogPlaces, EveryEntryHasValidCoordinatesAndZone) {
  const auto places = ProfileDialogPlaces();
  ASSERT_GT(places.size(), 350u);
  ASSERT_LT(places.size(), 500u);
  std::set<std::string> ids;
  bool found_vietnam = false;
  for (const auto& place : places) {
    SCOPED_TRACE(place.zone);
    EXPECT_TRUE(ids.insert(place.zone).second);
    EXPECT_TRUE(std::isfinite(place.latitude));
    EXPECT_TRUE(std::isfinite(place.longitude));
    EXPECT_LE(std::abs(place.latitude), 90);
    EXPECT_LE(std::abs(place.longitude), 180);
    EXPECT_EQ(std::string_view(place.country).size(), 2u);
    EXPECT_FALSE(CanonicalTimeZone(place.zone).empty());
    if (CanonicalTimeZone(place.zone) == "Asia/Ho_Chi_Minh") {
      found_vietnam = true;
      EXPECT_NEAR(place.latitude, 10.75, 0.1);
      EXPECT_NEAR(place.longitude, 106.6667, 0.1);
    }
  }
  EXPECT_TRUE(found_vietnam);
}

TEST(ProfileDialogUserAgents, PrintableDesktopStringsMatchMilestone) {
  const auto agents = ProfileDialogUserAgents();
  EXPECT_GE(agents.size(), 24u);
  EXPECT_LE(agents.size(), 30u);
  std::set<std::string> unique;
  for (const auto& agent : agents) {
    EXPECT_TRUE(unique.insert(agent).second);
    EXPECT_TRUE(agent.starts_with("Mozilla/5.0"));
    EXPECT_LT(agent.size(), 512u);
    EXPECT_TRUE(std::ranges::all_of(
        agent, [](unsigned char c) { return c >= 0x20 && c <= 0x7e; }));
    EXPECT_NE(agent.find("Chrome/" +
                         base::NumberToString(CHROME_VERSION_MAJOR) + ".0."),
              std::string::npos);
    EXPECT_NE(agent.find("Macintosh; Intel Mac OS X 10_15_7"),
              std::string::npos);
    EXPECT_TRUE(agent.ends_with("Safari/537.36"));
  }
}

constexpr char kReply[] = R"({"country":"VN","region":"Ho Chi Minh",
  "city":"Ho Chi Minh City","timezone":"Asia/Saigon","loc":"10.75,106.6667"})";

TEST(ProfileDialogProxyParser, ParsesAndCanonicalizes) {
  const auto location = ParseProxyLocation(kReply);
  ASSERT_TRUE(location);
  EXPECT_EQ(location->country, "VN");
  EXPECT_EQ(location->region, "Ho Chi Minh");
  EXPECT_EQ(location->city, "Ho Chi Minh City");
  EXPECT_EQ(location->timezone, "Asia/Ho_Chi_Minh");
  EXPECT_DOUBLE_EQ(location->latitude, 10.75);
  EXPECT_DOUBLE_EQ(location->longitude, 106.6667);
  EXPECT_NE(DescribeProxyLocation(*location).find(u"50000 m"),
            std::u16string::npos);
}

TEST(ProfileDialogProxyParser, RejectsMissingMalformedAndOversizedReplies) {
  for (const auto* reply :
       {"", "[]", "{}", "null", "<html>oops</html>",
        "{\"error\":{\"message\":\"rate limited\"}}", "{\"bogon\":true}"}) {
    EXPECT_FALSE(ParseProxyLocation(reply)) << reply;
  }
  const std::string good(kReply);
  for (const auto* bad : {"91,1", "1,181", "nan,0", "inf,0", "0,-inf", "1",
                          "1,2,3", "north,east", ",", "1e309,0"}) {
    auto reply = good;
    reply.replace(reply.find("10.75,106.6667"), 14, bad);
    EXPECT_FALSE(ParseProxyLocation(reply)) << bad;
  }
  auto invalid_zone = good;
  invalid_zone.replace(invalid_zone.find("Asia/Saigon"), 11, "Not/A_Zone");
  EXPECT_FALSE(ParseProxyLocation(invalid_zone));
  EXPECT_FALSE(
      ParseProxyLocation(std::string(kMaxProxyGeolocationBytes + 1, ' ')));
  EXPECT_FALSE(ParseProxyLocation(R"({"country":"VN","region":"r","city":"c\n",
    "timezone":"Asia/Ho_Chi_Minh","loc":"1,2"})"));
}

}  // namespace
}  // namespace profile_dialog
