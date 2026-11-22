#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>

/// USB devices that speak the inMusic "remote screen" protocol (a main
/// touchscreen exposed in Computer Mode). They are handled by
/// InMusicScreenController, not BulkController.
struct InMusicScreenDevice {
    std::uint16_t vendorId;
    std::uint16_t productId;
    std::uint8_t interfaceNumber;
    std::uint8_t outEndpoint;          // bulk OUT: every block we send
    std::uint8_t bulkInEndpoint;       // bulk IN: SMEX replies
    std::uint8_t interruptInEndpoint;  // interrupt IN: PingPong replies, touch
    int width;                         // native canvas size
    int height;
};

constexpr InMusicScreenDevice kInMusicScreenDevices[] = {
        {0x15e4, 0xa008, 0, 0x02, 0x81, 0x83, 1280, 800}, // Denon DJ PRIME 4 Remote Screen
};

inline const InMusicScreenDevice* findInMusicScreenDevice(
        std::uint16_t vendorId, std::uint16_t productId) {
    const auto* pDevice = std::find_if(std::cbegin(kInMusicScreenDevices),
            std::cend(kInMusicScreenDevices),
            [&](const InMusicScreenDevice& device) {
                return device.vendorId == vendorId && device.productId == productId;
            });
    return pDevice == std::cend(kInMusicScreenDevices) ? nullptr : pDevice;
}
