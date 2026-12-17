#include "mod/Settings.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using pearlmod::Settings;
using pearlmod::SettingsFile;

void require(bool condition, char const* message) {
    if (!condition) throw std::runtime_error(message);
}

struct TempDir {
    fs::path path;

    TempDir() {
        auto const prefix = fs::temp_directory_path()
                          / ("pearl-settings-" + std::to_string(
                                 std::chrono::steady_clock::now().time_since_epoch().count()));
        for (int i = 0; i < 100; ++i) {
            auto candidate = prefix;
            candidate += "-" + std::to_string(i);
            if (fs::create_directory(candidate)) {
                path = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("could not create an isolated test directory");
    }

    ~TempDir() {
        std::error_code ec;
        if (!path.empty()) fs::remove_all(path, ec);
    }
};

void write(fs::path const& file, std::string_view text) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
}

std::string read(fs::path const& file) {
    std::ifstream in(file, std::ios::binary);
    require(in.is_open(), "could not read fixture");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void requireDefaults(std::optional<Settings> const& settings) {
    require(settings && settings->enabled && settings->pearl && settings->pearlTime && settings->bow
                && settings->trident,
            "expected all defaults enabled");
}

std::optional<Settings> nextCheck(SettingsFile& settings, fs::path const& file) {
    std::this_thread::sleep_for(550ms);
    return settings.poll(file);
}

void testCreation(fs::path const& root) {
    auto const file = root / L"\u8a2d\u5b9a" / "config.json";
    SettingsFile settings;
    requireDefaults(settings.poll(file));
    require(fs::is_regular_file(file), "first poll did not create config.json");
    auto const saved = read(file);
    rapidjson::Document doc;
    doc.Parse(saved.data(), saved.size());
    require(!doc.HasParseError() && doc.IsObject(), "generated config is not a JSON object");
    for (char const* key : {"enabled", "pearl", "pearlTime", "bow", "trident"}) {
        auto const field = doc.FindMember(key);
        require(field != doc.MemberEnd() && field->value.IsTrue(), "generated toggle is missing or not true");
    }
    SettingsFile reopened;
    requireDefaults(reopened.poll(file));

    require(fs::remove(file), "could not remove the generated fixture");
    require(!nextCheck(settings, file), "missing file returned settings after first poll");
    require(!fs::exists(file), "config was recreated after first poll");
}

void testLegacyAndReload(fs::path const& root) {
    auto const file = root / "legacy.json";
    std::string const original = R"({"openKey":"F12","future":{"flag":[1,true]},"enabled":false})";
    write(file, original);

    SettingsFile settings;
    auto const initial = settings.poll(file);
    require(initial && !initial->enabled && initial->pearl && initial->pearlTime && initial->bow
                && initial->trident,
            "legacy and partial configs must use defaults for missing keys");
    require(read(file) == original, "legacy or unknown keys were changed");

    require(!nextCheck(settings, file), "unchanged file returned a new snapshot");
    auto const timestamp = fs::last_write_time(file);
    auto edited = original;
    edited.replace(edited.find("false"), 5, "true ");
    write(file, edited);
    fs::last_write_time(file, timestamp);
    require(!settings.poll(file), "poll did not throttle the immediate reload");
    requireDefaults(nextCheck(settings, file));
    require(read(file) == edited, "reload changed the saved file");

    write(file, R"({"enabled":true,"pearl":false,"pearlTime":false,"bow":false,"trident":false})");
    auto const reloaded = nextCheck(settings, file);
    require(reloaded && reloaded->enabled && !reloaded->pearl && !reloaded->pearlTime && !reloaded->bow
                && !reloaded->trident,
            "toggle values did not reload");
}

void testInvalidAndRecovery(fs::path const& root) {
    auto const file = root / "invalid.json";
    SettingsFile settings;
    write(file, R"({"enabled":)");
    require(!settings.poll(file), "malformed first config returned settings");
    require(read(file) == R"({"enabled":)", "malformed first config was overwritten");

    for (std::string const& invalid : {
             std::string{"[]"}, std::string{R"({"bow":"false"})"}, std::string{"{}\0{}", 5},
             std::string(64 * 1024 + 1, ' '),
         }) {
        write(file, invalid);
        SettingsFile reader;
        require(!reader.poll(file), "invalid config returned settings");
        require(read(file) == invalid, "invalid config was overwritten");
    }

    write(file, R"({"bow":false})");
    auto const repaired = nextCheck(settings, file);
    require(repaired && !repaired->bow, "repaired config was not loaded");

    write(file, "{");
    require(!nextCheck(settings, file), "malformed replacement returned settings");
    require(read(file) == "{", "malformed replacement was overwritten");
    write(file, R"({"bow":false})");
    auto const restored = nextCheck(settings, file);
    require(restored && !restored->bow, "restored config was not loaded");
}

} // namespace

int main() {
    try {
        TempDir const temp;
        testCreation(temp.path);
        testLegacyAndReload(temp.path);
        auto file = temp.path / "migration.json";
        std::string const legacy = R"({"openKey":"F6","unknown":{"n":7},"bow":false})";
        write(file, legacy);
        require(SettingsFile::migrate(file), "legacy migration failed");
        auto migrated = read(file);
        require(read(temp.path / "migration.json.pre-v1.bak") == legacy, "missing original backup");
        require(migrated.starts_with(legacy.substr(0, legacy.size()-1)), "unknown keys changed");
        rapidjson::Document doc;
        doc.Parse(migrated.c_str());
        require(doc.IsObject() && doc.MemberCount() == 7 && doc["enabled"].IsTrue()
                && doc["pearl"].IsTrue() && doc["pearlTime"].IsTrue() && doc["bow"].IsFalse()
                && doc["trident"].IsTrue(),
                "migration changed preferences or omitted controls");
        require(SettingsFile::migrate(file) && read(file) == migrated, "migration not idempotent");
        write(file, "{");
        require(!SettingsFile::migrate(file) && read(file) == "{", "damaged config overwritten");
        testInvalidAndRecovery(temp.path);
        std::cout << "Settings tests passed\n";
        return 0;
    } catch (std::exception const& e) {
        std::cerr << "Settings test failed: " << e.what() << '\n';
        return 1;
    }
}
