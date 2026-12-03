#include "Rig.h"

using namespace dtest;

TEST_CASE("engine.app.mode.set: status reports appMode, command switches it on the platform hook", "[appmode]")
{
    Rig rig;
    CHECK(rig.send(R"({"id":1,"cmd":"engine.status"})")["appMode"].toString() == "accessory");

    auto r = rig.send(R"({"id":2,"cmd":"engine.app.mode.set","mode":"regular"})");
    REQUIRE(isOk(r));
    CHECK(r["appMode"].toString() == "regular");
    CHECK(r.hasProperty("native"));
    CHECK(rig.send(R"({"id":3,"cmd":"engine.status"})")["appMode"].toString() == "regular");

    REQUIRE(isOk(rig.send(R"({"id":4,"cmd":"engine.app.mode.set","mode":"accessory"})")));
    CHECK(rig.send(R"({"id":5,"cmd":"engine.status"})")["appMode"].toString() == "accessory");
    REQUIRE(rig.appModeCalls.size() == 2);
    CHECK(rig.appModeCalls[0] == true);
    CHECK(rig.appModeCalls[1] == false);
}

TEST_CASE("engine.app.mode.set: bad input is rejected and changes nothing", "[appmode]")
{
    Rig rig;
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.app.mode.set"})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":2,"cmd":"engine.app.mode.set","mode":"Regular"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":3,"cmd":"engine.app.mode.set","mode":"hidden"})")) == "invalid_field");
    CHECK(rig.appModeCalls.empty());
    CHECK(rig.send(R"({"id":4,"cmd":"engine.status"})")["appMode"].toString() == "accessory");
}

TEST_CASE("AppModeService::setFromString (launch flag path)", "[appmode]")
{
    Rig rig;
    CHECK(rig.appMode.setFromString("regular"));
    CHECK(rig.appMode.mode() == "regular");
    CHECK_FALSE(rig.appMode.setFromString("nonsense"));
    CHECK(rig.appMode.mode() == "regular");
}
