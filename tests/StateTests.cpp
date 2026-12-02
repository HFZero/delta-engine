#include "Rig.h"
#include "core/TestSineProcessor.h"

using namespace dtest;

static float gainOf(Rig& rig, const juce::String& token)
{
    float g = -1.0f;
    rig.controller.withProcessor(token, [&](juce::AudioProcessor& p) { g = static_cast<delta::TestSineProcessor&>(p).getGain(); });
    return g;
}

static void setGain(Rig& rig, const juce::String& token, float g)
{
    rig.controller.withProcessor(token, [&](juce::AudioProcessor& p) { static_cast<delta::TestSineProcessor&>(p).setGain(g); });
}

static juce::var save(Rig& rig, const juce::String& token)
{
    return rig.send(R"({"id":1,"cmd":"instrument.state.save","token":")" + token + R"("})");
}

static juce::var restore(Rig& rig, const juce::String& token)
{
    return rig.send(R"({"id":1,"cmd":"instrument.state.restore","token":")" + token + R"("})");
}

static juce::Array<juce::File> backupsOf(Rig& rig, const juce::String& token)
{
    juce::Array<juce::File> files;
    rig.store.directory().findChildFiles(files, juce::File::findFiles, false, token + ".state.2*.json");
    return files;
}

TEST_CASE("state save / restore round trip compares equal by sha256", "[state]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("V_Vc1")));
    setGain(rig, "V_Vc1", 0.123f);

    auto saved = save(rig, "V_Vc1");
    REQUIRE(isOk(saved));
    const auto sha = saved["sha256"].toString();
    CHECK(sha.length() == 64);

    // independent check of the hash: state is magic "DTS1" + float gain
    juce::MemoryBlock expected;
    rig.controller.withProcessor("V_Vc1", [&](juce::AudioProcessor& p) { p.getStateInformation(expected); });
    CHECK(sha == juce::SHA256(expected).toHexString());

    setGain(rig, "V_Vc1", 0.9f); // diverge
    auto restored = restore(rig, "V_Vc1");
    REQUIRE(isOk(restored));
    CHECK(restored["sha256"].toString() == sha);
    CHECK(restored["savedSha256"].toString() == sha);
    CHECK(restored["match"] == juce::var(true));
    CHECK(restored["loaded"] == juce::var(false));
    CHECK(gainOf(rig, "V_Vc1") == 0.123f);

    // the file has the documented shape
    const auto doc = juce::JSON::parse(rig.store.fileFor("V_Vc1"));
    CHECK(doc["token"].toString() == "V_Vc1");
    CHECK(doc["plugin"]["fileOrIdentifier"].toString() == "delta.test.sine");
    CHECK(doc["plugin"]["format"].toString() == "internal");
    CHECK(doc["stateBase64"].toString().isNotEmpty());
    CHECK(doc["sha256"].toString() == sha);
    CHECK(doc["savedAt"].toString().endsWith("Z"));
}

TEST_CASE("restore loads the plugin when the token is not loaded", "[state]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    setGain(rig, "A", 0.77f);
    const auto sha = save(rig, "A")["sha256"].toString();
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"A"})")));

    auto restored = restore(rig, "A");
    REQUIRE(isOk(restored));
    CHECK(restored["loaded"] == juce::var(true));
    CHECK(restored["sha256"].toString() == sha);
    CHECK(gainOf(rig, "A") == 0.77f);
}

TEST_CASE("saving never overwrites silently: previous state is kept as a timestamped file", "[state]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));

    setGain(rig, "T", 0.1f);
    auto first = save(rig, "T");
    REQUIRE(isOk(first));
    CHECK(first["previousBackup"].isVoid());
    const auto firstText = rig.store.fileFor("T").loadFileAsString();
    CHECK(backupsOf(rig, "T").isEmpty());

    setGain(rig, "T", 0.2f);
    auto second = save(rig, "T");
    REQUIRE(isOk(second));
    CHECK(second["sha256"].toString() != first["sha256"].toString());
    auto backups = backupsOf(rig, "T");
    REQUIRE(backups.size() == 1);
    CHECK(backups[0].loadFileAsString() == firstText); // byte-identical previous version
    CHECK(second["previousBackup"].toString() == backups[0].getFullPathName());
    CHECK(juce::JSON::parse(rig.store.fileFor("T"))["sha256"].toString() == second["sha256"].toString());

    // saving again immediately (same millisecond is possible) must not clobber a backup
    setGain(rig, "T", 0.3f);
    REQUIRE(isOk(save(rig, "T")));
    setGain(rig, "T", 0.4f);
    REQUIRE(isOk(save(rig, "T")));
    CHECK(backupsOf(rig, "T").size() == 3);

    // no temp file left behind
    juce::Array<juce::File> tmp;
    rig.store.directory().findChildFiles(tmp, juce::File::findFiles, false, "*.tmp");
    CHECK(tmp.isEmpty());
}

TEST_CASE("restore errors are reported, not crashed on", "[state]")
{
    Rig rig;
    CHECK(errCode(restore(rig, "NoFile")) == "state_error");
    CHECK(errCode(save(rig, "NotLoaded")) == "not_loaded");

    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(save(rig, "A")));

    // corrupt the payload: checksum must catch it
    auto file = rig.store.fileFor("A");
    auto text = file.loadFileAsString();
    auto doc = juce::JSON::parse(text);
    doc.getDynamicObject()->setProperty("stateBase64", juce::Base64::toBase64("tampered!"));
    file.replaceWithText(juce::JSON::toString(doc, false));
    auto r = restore(rig, "A");
    CHECK(errCode(r) == "state_error");
    CHECK(r["error"]["message"].toString().containsIgnoreCase("checksum"));

    file.replaceWithText("not json at all");
    CHECK(errCode(restore(rig, "A")) == "state_error");
}

TEST_CASE("state files are per token and token cannot escape the state directory", "[state]")
{
    Rig rig;
    CHECK(errCode(restore(rig, "..")) == "invalid_token");
    CHECK(rig.store.fileFor("A").getParentDirectory() == rig.store.directory());
}
