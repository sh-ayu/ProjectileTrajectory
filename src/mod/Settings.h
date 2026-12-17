#pragma once

#include <rapidjson/document.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace pearlmod {

struct Settings {
    bool enabled   = true;
    bool pearl     = true;
    bool pearlTime = true;
    bool bow       = true;
    bool trident   = true;
};

// Use one instance per config file, on the game tick thread. A null result
// means the caller should keep its current settings.
class SettingsFile {
public:
    // ModMenuBE edits existing keys only. Add absent switches once at
    // startup, keeping even unknown nested values byte-for-byte intact.
    static bool migrate(std::filesystem::path const& file) noexcept {
        namespace fs = std::filesystem;
        try {
            auto status = fs::symlink_status(file);
            if (!fs::exists(status)) return true;
            if (!fs::is_regular_file(status)) return false;
            auto old = read(file);
            if (!old || !parse(*old)) return false;
            rapidjson::Document doc;
            doc.Parse<rapidjson::kParseIterativeFlag>(old->data(), old->size());
            if (!doc.IsObject()) return false;
            std::string extra;
            for (auto key : {"enabled", "pearl", "pearlTime", "bow", "trident"}) {
                if (doc.HasMember(key)) continue;
                if (!extra.empty() || !doc.ObjectEmpty()) extra += ",";
                extra += std::string("\n  \"") + key + "\": true";
            }
            if (extra.empty()) return true;
            auto updated = *old;
            updated.insert(updated.find_last_of('}'), extra + "\n");
            if (updated.size() > kMaxBytes || !parse(updated)) return false;
            auto backup = file;
            backup += ".pre-v1.bak";
            if (!fs::exists(backup)) fs::copy_file(file, backup);
            auto tmp = file;
            tmp += ".migrating";
#ifdef _WIN32
            std::FILE* out = nullptr;
            if (::_wfopen_s(&out, tmp.c_str(), L"wbx") != 0) return false;
#else
            auto* out = std::fopen(tmp.c_str(), "wbx");
            if (!out) return false;
#endif
            auto written = std::fwrite(updated.data(), 1, updated.size(), out);
            std::error_code ec;
            if (std::fclose(out) == 0 && written == updated.size() && read(file) == old) {
                fs::rename(tmp, file, ec);
                if (!ec) return true;
            }
            fs::remove(tmp, ec);
        } catch (...) {}
        return false;
    }

    std::optional<Settings> poll(std::filesystem::path const& file) noexcept {
        try {
            auto const now = Clock::now();
            if (now < nextCheck_) return std::nullopt;
            nextCheck_ = now + std::chrono::milliseconds(500);

            if (!started_) {
                started_ = true;
                createIfMissing(file);
            }

            auto text = read(file);
            if (!text) {
                lastRead_.reset();
                return std::nullopt;
            }
            // Compare bytes, not timestamps: a replacement can retain the
            // previous timestamp and size.
            if (text == lastRead_) return std::nullopt;
            auto const settings = parse(*text);
            lastRead_ = std::move(text);
            return settings;
        } catch (...) {
            return std::nullopt;
        }
    }

private:
    using Clock = std::chrono::steady_clock;

    static constexpr std::size_t kMaxBytes = 64 * 1024;
    static constexpr std::string_view kDefaultJson =
        "{\n"
        "  \"enabled\": true,\n"
        "  \"pearl\": true,\n"
        "  \"pearlTime\": true,\n"
        "  \"bow\": true,\n"
        "  \"trident\": true\n"
        "}\n";

    static void createIfMissing(std::filesystem::path const& file) {
        if (file.empty()) return;
        std::error_code ec;
        // Treat even dangling symlinks as existing entries.
        if (std::filesystem::symlink_status(file, ec).type() != std::filesystem::file_type::not_found) return;

        auto const parent = file.parent_path();
        if (!parent.empty()) {
            ec.clear();
            std::filesystem::create_directories(parent, ec);
            if (ec) return;
        }

        // Exclusive creation avoids truncating a file that appeared since
        // the check above.
#ifdef _WIN32
        std::FILE* out = nullptr;
        if (::_wfopen_s(&out, file.c_str(), L"wbx") != 0) return;
#else
        std::FILE* out = std::fopen(file.c_str(), "wbx");
        if (!out) return;
#endif
        std::fwrite(kDefaultJson.data(), 1, kDefaultJson.size(), out);
        std::fclose(out);
    }

    static std::optional<std::string> read(std::filesystem::path const& file) {
        std::ifstream in(file, std::ios::binary);
        if (!in) return std::nullopt;

        std::string text;
        char buffer[4096];
        do {
            in.read(buffer, sizeof buffer);
            auto const bytes = static_cast<std::size_t>(in.gcount());
            if (bytes > kMaxBytes - text.size()) return std::nullopt;
            text.append(buffer, bytes);
        } while (in);
        if (!in.eof() || in.bad()) return std::nullopt;
        return text;
    }

    static std::optional<Settings> parse(std::string const& text) {
        // RapidJSON treats an embedded NUL as end-of-input.
        if (text.find('\0') != std::string::npos) return std::nullopt;
        rapidjson::Document doc;
        doc.Parse<rapidjson::kParseValidateEncodingFlag | rapidjson::kParseIterativeFlag>(text.data(), text.size());
        if (doc.HasParseError() || !doc.IsObject()) return std::nullopt;

        Settings settings;
        auto const readBool = [&doc](char const* key, bool& value) {
            auto const field = doc.FindMember(key);
            if (field == doc.MemberEnd()) return true; // Legacy config.
            if (!field->value.IsBool()) return false;
            value = field->value.GetBool();
            return true;
        };
        if (!readBool("enabled", settings.enabled) || !readBool("pearl", settings.pearl)
            || !readBool("pearlTime", settings.pearlTime) || !readBool("bow", settings.bow)
            || !readBool("trident", settings.trident)) {
            return std::nullopt;
        }
        return settings;
    }

    Clock::time_point nextCheck_ = Clock::time_point::min();
    std::optional<std::string> lastRead_;
    bool started_ = false;
};

} // namespace pearlmod
