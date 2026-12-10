// SPDX-License-Identifier: AGPL-3.0-or-later

// Smoke test: the VST3 SDK headers compile, and the SDK's base library and a
// slice of public.sdk link and run (ADR 0005).

#include <base/source/fobject.h>
#include <pluginterfaces/base/funknown.h>
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/base/ustring.h>
#include <pluginterfaces/vst/vsttypes.h>
#include <public.sdk/source/vst/vstparameters.h>

#include <catch2/catch_test_macros.hpp>

#include <string_view>

TEST_CASE("The VST3 SDK headers compile and its base library links", "[third_party][ADR-0005]")
{
    using namespace Steinberg;

    CHECK(kResultOk == 0);
    CHECK(kResultTrue == kResultOk);

    // FUID lives in the SDK's base library, so this needs a real link.
    const FUID id(0x01234567, 0x89ABCDEF, 0xFEDCBA98, 0x76543210);
    char8 text[33] = {};
    id.toString(text);
    CHECK(std::string_view{text} == "0123456789ABCDEFFEDCBA9876543210");

    FUID parsed;
    REQUIRE(parsed.fromString(text));
    CHECK(parsed == id);
}

TEST_CASE("The VST3 public SDK parameter container works", "[third_party][ADR-0005]")
{
    using namespace Steinberg;

    Vst::ParameterContainer parameters;
    parameters.addParameter(USTRING("Gain"), USTRING("dB"), 0, 0.5,
                            Vst::ParameterInfo::kCanAutomate, 7);

    REQUIRE(parameters.getParameterCount() == 1);
    Vst::Parameter* gain = parameters.getParameter(7);
    REQUIRE(gain != nullptr);
    CHECK(gain->getNormalized() == 0.5);
}
