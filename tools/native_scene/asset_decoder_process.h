#pragma once

#include "windows_channel.h"

#include <filesystem>
#include <stop_token>

namespace native_scene {

inline void run_asset_decoder(const std::filesystem::path& python, std::wstring command, std::stop_token stop) {
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(python.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &process))
        throw std::runtime_error("could not launch the asset decoder");
    win32_channel::Handle child(process.hProcess), thread(process.hThread);
    const auto deadline = GetTickCount64() + 45000;
    DWORD status = WAIT_TIMEOUT;
    while (!stop.stop_requested() && GetTickCount64() < deadline && status == WAIT_TIMEOUT)
        status = WaitForSingleObject(child.get(), 100);
    if (status != WAIT_OBJECT_0) {
        TerminateProcess(child.get(), 1);
        WaitForSingleObject(child.get(), 5000);
        throw std::runtime_error("asset decode cancelled or timed out");
    }
    DWORD exit_code{};
    if (!GetExitCodeProcess(child.get(), &exit_code) || exit_code)
        throw std::runtime_error("asset decoder rejected the asset");
}

}  // namespace native_scene
