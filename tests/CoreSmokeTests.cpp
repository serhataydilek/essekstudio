#include <essekstudio/core/Version.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("core reports the bootstrap application identity")
{
    REQUIRE(essekstudio::core::applicationName == "essekstudio");
    REQUIRE(essekstudio::core::version() == "0.1.0");
    REQUIRE(essekstudio::core::version() == essekstudio::core::bootstrapVersion);
}

TEST_CASE("core version is a non-empty linked identifier")
{
    REQUIRE_FALSE(essekstudio::core::version().empty());
    REQUIRE(essekstudio::core::version().find('.') != std::string_view::npos);
}
