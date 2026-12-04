// NetworkAddress.h - an IPv4 address and UDP port, or a Steam ID (a peer reached over Steam).

#pragma once

#include <charconv>
#include <compare>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

struct NetworkAddress
{
    static constexpr std::string_view SteamPrefix = "steam:";

    std::uint32_t ipAddress = 0;  // host byte order, 127.0.0.1 = 0x7F000001
    std::uint16_t port = 0;
    std::uint64_t steamId = 0;    // nonzero: a Steam peer (ipAddress and port 0)

    auto operator<=>(const NetworkAddress&) const = default;

    bool IsSteam() const { return steamId != 0; }

    static NetworkAddress FromSteamId(std::uint64_t steamId)
    {
        NetworkAddress address;
        address.steamId = steamId;
        return address;
    }

    // "a.b.c.d:port", or "steam:<Steam ID>"
    std::string ToString() const
    {
        if (IsSteam())
        {
            return std::format("{}{}", SteamPrefix, steamId);
        }
        return std::format("{}.{}.{}.{}:{}", (ipAddress >> 24) & 0xFF, (ipAddress >> 16) & 0xFF,
                           (ipAddress >> 8) & 0xFF, ipAddress & 0xFF, port);
    }

    // Parses "a.b.c.d" (no host names).
    static std::optional<std::uint32_t> ParseIpAddress(std::string_view text)
    {
        std::uint32_t ipAddress = 0;
        const char* position = text.data();
        const char* const end = text.data() + text.size();
        for (int partIndex = 0; partIndex < 4; ++partIndex)
        {
            if (partIndex > 0)
            {
                if (position == end || *position != '.')
                {
                    return std::nullopt;
                }
                ++position;
            }
            unsigned part = 0;
            const auto [next, error] = std::from_chars(position, end, part);
            if (error != std::errc() || next == position || part > 255)
            {
                return std::nullopt;
            }
            ipAddress = (ipAddress << 8) | part;
            position = next;
        }
        if (position != end)
        {
            return std::nullopt;
        }
        return ipAddress;
    }

    // Parses "steam:<Steam ID>" ...
    static std::optional<NetworkAddress> ParseSteam(std::string_view text)
    {
        if (!text.starts_with(SteamPrefix))
        {
            return std::nullopt;
        }
        text.remove_prefix(SteamPrefix.size());
        std::uint64_t steamId = 0;
        const auto [next, error] = std::from_chars(text.data(), text.data() + text.size(), steamId);
        if (error != std::errc() || next != text.data() + text.size() || steamId == 0)
        {
            return std::nullopt;
        }
        return FromSteamId(steamId);
    }

    // ... and "a.b.c.d" or "a.b.c.d:port" (no host names).
    static std::optional<NetworkAddress> Parse(std::string_view text, std::uint16_t defaultPort)
    {
        if (text.starts_with(SteamPrefix))
        {
            return ParseSteam(text);
        }
        NetworkAddress address{0, defaultPort};
        const std::size_t colon = text.find(':');
        if (colon != std::string_view::npos)
        {
            const std::string_view portText = text.substr(colon + 1);
            unsigned port = 0;
            const auto [next, error] = std::from_chars(portText.data(), portText.data() + portText.size(), port);
            if (error != std::errc() || next != portText.data() + portText.size() || port == 0 || port > 65535)
            {
                return std::nullopt;
            }
            address.port = static_cast<std::uint16_t>(port);
            text = text.substr(0, colon);
        }
        const std::optional<std::uint32_t> ipAddress = ParseIpAddress(text);
        if (!ipAddress)
        {
            return std::nullopt;
        }
        address.ipAddress = *ipAddress;
        return address;
    }
};
