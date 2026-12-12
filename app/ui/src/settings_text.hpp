// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The format the user's settings files share: lines of tab-separated fields,
// the first naming the file and its version, each later one starting with a
// key. A reader skips keys it does not know, which a newer version wrote.
// Internal; each settings file has its own keys in its own source.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// Which settings file it is.
struct SettingsFormat {
    std::string_view header; // the first field of the first line
    int version = 1;
    std::string_view name;   // in words, for messages: "audio settings"
};

using SettingsLine = std::vector<std::string_view>;

// Text as one field and back: a tab, a line end or a backslash in it is
// written as two characters.
[[nodiscard]] std::string escape(std::string_view text);
[[nodiscard]] std::string unescape(std::string_view text);

// The whole field as a number; false if it is anything else.
[[nodiscard]] bool whole_int(std::string_view text, int& value);

// The first line of the file, with its line end.
[[nodiscard]] std::string settings_header(const SettingsFormat& format);

// Puts `message` where the caller wants errors, if anywhere; always nullopt,
// for a reader to return.
std::nullopt_t settings_error(std::string* error, std::string message);

// The lines after the first, split into fields, which point into `text`; empty
// lines are left out. Nullopt, with the reason in `error`, if the first line
// is not this format's or is of another version.
[[nodiscard]] std::optional<std::vector<SettingsLine>>
read_settings_lines(std::string_view text, const SettingsFormat& format, std::string* error);

// Writes the file so a crash leaves the old settings or the new ones, making
// its folder if need be. Returns false, with the reason in `error`, if it
// cannot; `error` is emptied otherwise.
bool save_settings_text(const std::filesystem::path& file, std::string_view text,
                        std::string* error);

// The file's text. Nullopt if there is no file, which is no error and leaves
// `error` empty, or if it cannot be read.
[[nodiscard]] std::optional<std::string> load_settings_text(const std::filesystem::path& file,
                                                            std::string* error);

} // namespace evenflow::app
