#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// The connection to the hub (server/hub). Messages go in and out whole; ChronicleTwoHub.java holds the socket on a thread of
// its own and connects again when it breaks, saying hello each time.
namespace hub_link {

// The hub this build was made for (build.gradle's hubUrl); empty when there is none.
std::string Address();

void Start(const std::string &address, std::span<const uint8_t> hello);
void Stop();
// The game is running. Without this for half a minute, as when the device sleeps, the connection closes until it is.
void Beat();
void Send(std::span<const uint8_t> message);
// What has come since the last call. lost: the connection broke; messages after it are of the next one.
std::vector<std::vector<uint8_t>> Receive(bool &lost);

} // namespace hub_link
