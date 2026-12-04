// WholeFile.h - a file written whole: a crash while writing leaves the file as it was.

#pragma once

#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>

// Through a second file next to it, renamed over it once it is complete. False when it cannot be done.
inline bool WriteWholeFile(const std::filesystem::path& file, std::string_view text)
{
    std::filesystem::path written = file;
    written += ".tmp";
    {
        std::ofstream stream(written, std::ios::binary);
        stream.write(text.data(), static_cast<std::streamsize>(text.size()));
        stream.close();
        if (!stream)
        {
            return false;
        }
    }
    std::error_code error;
    std::filesystem::rename(written, file, error);
    return !error;
}
