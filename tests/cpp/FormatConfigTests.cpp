// SPDX-FileCopyrightText: Hudson River Trading
// SPDX-License-Identifier: MIT

#include "format/FormatConfig.h"
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "slang/util/OS.h"

namespace fs = std::filesystem;

TEST_CASE("formatter config loading and discovery are shared") {
    auto root = fs::temp_directory_path() /
                ("slang_format_config_test_" + std::to_string(slang::OS::getpid()));
    fs::remove_all(root);
    fs::create_directories(root / ".slang");
    fs::create_directories(root / "src" / "nested");

    auto configPath = root / ".slang" / "format.json";
    std::ofstream(configPath) << R"({"columnLimit": 72})";

    auto found = format::findConfigFile(root / "src" / "nested");
    REQUIRE(found);
    CHECK(fs::equivalent(*found, configPath));

    std::string error = "stale error";
    auto config = format::loadConfigFile(*found, error);
    REQUIRE(config);
    CHECK(config->columnLimit.value() == 72);
    CHECK(error.empty());

    fs::remove_all(root);
}

TEST_CASE("formatter config loading reports parse failures") {
    auto path = fs::temp_directory_path() /
                ("slang_format_config_invalid_" + std::to_string(slang::OS::getpid()) + ".json");
    std::ofstream(path) << "{";

    std::string error;
    CHECK_FALSE(format::loadConfigFile(path, error));
    CHECK(error.find("failed to parse config file") != std::string::npos);

    fs::remove(path);
}

TEST_CASE("numeric configuration cannot wrap or request excessive padding") {
    std::string error;
    for (auto json :
         {R"({"indentWidth":4294967296})", R"({"columnLimit":4294967296})",
          R"({"spacesBeforeTrailingComment":4294967296})", R"({"indentWidth":2147483647})",
          R"({"spacesBeforeTrailingComment":4294967295})",
          R"({"alignment":{"paddingLimit":4294967296}})",
          R"({"alignment":{"statementGapLines":18446744073709551615}})",
          R"({"alignment":{"listGapLines":18446744073709551615}})", R"({"indentWidth":-1})",
          R"({"columnLimit":1.5})", R"({"maxSyntaxDepth":0})", R"({"maxSyntaxDepth":-1})",
          R"({"maxSyntaxDepth":4294967296})", R"({"maxSyntaxDepth":1.5})"}) {
        INFO(json);
        CHECK_FALSE(format::parseConfig(json, error));
        CHECK_FALSE(error.empty());
    }
    CHECK(
        format::parseConfig(
            R"({"indentWidth":0,"columnLimit":0,"spacesBeforeTrailingComment":0})", error
        )
    );
    CHECK(
        format::parseConfig(
            R"({"indentWidth":64,"columnLimit":1000000,"spacesBeforeTrailingComment":256})", error
        )
    );
    format::Config config;
    config.indentWidth = 2147483647;
    CHECK_THROWS_AS(format::validateConfig(config), std::invalid_argument);
    config = {};
    config.maxSyntaxDepth = 0;
    CHECK_THROWS_AS(format::validateConfig(config), std::invalid_argument);
}

TEST_CASE("syntax depth configuration defaults to 512 and accepts overrides") {
    std::string error;
    auto config = format::parseConfig("{}", error);
    REQUIRE(config);
    CHECK(config->maxSyntaxDepth.get() == 512);
    for (auto limit : {1, 128, 512, 768}) {
        config = format::parseConfig("{\"maxSyntaxDepth\":" + std::to_string(limit) + "}", error);
        REQUIRE(config);
        CHECK(config->maxSyntaxDepth.get() == limit);
    }
}

TEST_CASE("unknown config keys report actionable errors without parser advice") {
    std::string error;
    CHECK_FALSE(format::parseConfig(R"({"unknown": true})", error));
    CHECK(error == "Unknown configuration key 'unknown'.");

    CHECK_FALSE(
        format::parseConfig(
            R"({"excludeDirs": [], "dirs": [], "alignment": {"paddingLmit": 4, "groupLines": 2}, "indentWidth": "bad"})",
            error
        )
    );
    for (auto key : {"excludeDirs", "dirs", "paddingLmit", "groupLines"})
        CHECK(
            error.find("Unknown configuration key '" + std::string(key) + "'.") != std::string::npos
        );
    CHECK(error.find("field 'alignment'") != std::string::npos);
    CHECK(error.find("field 'indentWidth'") != std::string::npos);
    CHECK(error.find("rfl::") == std::string::npos);
    CHECK(error.find("not used") == std::string::npos);

    CHECK_FALSE(format::parseConfig(R"({"it's unknown": 1})", error));
    CHECK(error == "Unknown configuration key 'it's unknown'.");
    CHECK(format::parseConfig("{}", error));
    CHECK(error.empty());
}

TEST_CASE("empty line limit is optional and range checked") {
    std::string error;
    auto config = format::parseConfig("{}", error);
    REQUIRE(config);
    CHECK_FALSE(config->maxEmptyLines.value());
    for (auto json :
         {R"({"maxEmptyLines":null})", R"({"maxEmptyLines":1})", R"({"maxEmptyLines":1000000})"}) {
        INFO(json);
        CHECK(format::parseConfig(json, error));
    }
    for (auto json :
         {R"({"maxEmptyLines":0})", R"({"maxEmptyLines":-1})", R"({"maxEmptyLines":1000001})",
          R"({"maxEmptyLines":4294967296})", R"({"maxEmptyLines":1.5})"}) {
        INFO(json);
        CHECK_FALSE(format::parseConfig(json, error));
        CHECK_FALSE(error.empty());
    }
}

TEST_CASE("directiveIndent accepts code and column0") {
    std::string error;
    auto config = format::parseConfig("{}", error);
    REQUIRE(config);
    CHECK(config->directiveIndent.get() == format::DirectiveIndent::code);
    config = format::parseConfig(R"({"directiveIndent":"column0"})", error);
    REQUIRE(config);
    CHECK(config->directiveIndent.get() == format::DirectiveIndent::column0);
    config = format::parseConfig(R"({"directiveIndent":"code"})", error);
    REQUIRE(config);
    CHECK(config->directiveIndent.get() == format::DirectiveIndent::code);
    for (auto json :
         {R"({"directiveIndent":"none"})", R"({"directiveIndent":0})",
          R"({"directiveIndent":null})"}) {
        INFO(json);
        CHECK_FALSE(format::parseConfig(json, error));
        CHECK_FALSE(error.empty());
    }
}
