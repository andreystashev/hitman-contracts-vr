#pragma once

namespace NativeWeather {
// Install after the executable fingerprint and MinHook have been initialized.
bool Install(bool densePreset, void (*log)(const char*));
}
