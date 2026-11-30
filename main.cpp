#include <windows.h>
#include <mmsystem.h>
#include <psapi.h>
#include <vector>
#include <string>
#include <filesystem>
#include <fstream>
#include <random>
#include <algorithm>
#include <cstdint>

namespace fs = std::filesystem;

std::vector<std::wstring> playlist;
size_t currentTrack = 0;
bool isPlaying = false;
bool isPaused = false;
bool manualMode = false;

// Индекс VLADIVOSTOK FM (обычно 11 в 1.0.8.0)
int VLADIVOSTOK_ID = 11;

fs::path GetGameDir() {
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    return fs::path(exePath).parent_path();
}

void WriteLog(const std::string& text) {
    std::ofstream logFile(GetGameDir() / "VladivostokLog.txt", std::ios::app);
    if (logFile.is_open()) {
        logFile << text << "\n";
    }
}

void LoadPlaylist() {
    playlist.clear();
    fs::path musicDir = GetGameDir() / L"Music";

    if (!fs::exists(musicDir)) {
        fs::create_directory(musicDir);
        WriteLog("Created Music folder.");
        return;
    }

    for (const auto& entry : fs::directory_iterator(musicDir)) {
        if (entry.is_regular_file()) {
            std::wstring ext = entry.path().extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            if (ext == L".mp3" || ext == L".mp4") {
                playlist.push_back(entry.path().wstring());
            }
        }
    }

    WriteLog("Tracks found in Music: " + std::to_string(playlist.size()));

    if (!playlist.empty()) {
        std::random_device rd;
        std::mt19937 g(rd());
        std::shuffle(playlist.begin(), playlist.end(), g);
    }
}

void StopTrack() {
    mciSendStringW(L"close custom_vladivostok", NULL, 0, NULL);
    isPlaying = false;
    isPaused = false;
}

void PlayTrack(size_t index) {
    if (playlist.empty()) return;
    StopTrack();

    std::wstring filePath = playlist[index];
    std::wstring openCmd = L"open \"" + filePath + L"\" type mpegvideo alias custom_vladivostok";

    MCIERROR err = mciSendStringW(openCmd.c_str(), NULL, 0, NULL);
    if (err == 0) {
        mciSendStringW(L"setaudio custom_vladivostok volume to 800", NULL, 0, NULL);
        mciSendStringW(L"play custom_vladivostok", NULL, 0, NULL);
        isPlaying = true;
        isPaused = false;
        WriteLog("Playing track index: " + std::to_string(index));
    } else {
        WriteLog("MCI Error code: " + std::to_string(err));
    }
}

void PauseTrack() {
    if (isPlaying && !isPaused) {
        mciSendStringW(L"pause custom_vladivostok", NULL, 0, NULL);
        isPaused = true;
    }
}

void ResumeTrack() {
    if (isPlaying && isPaused) {
        mciSendStringW(L"resume custom_vladivostok", NULL, 0, NULL);
        isPaused = false;
    }
}

bool IsTrackFinished() {
    if (!isPlaying || isPaused) return false;
    wchar_t status = { 0 };
    mciSendStringW(L"status custom_vladivostok mode", status, 128, NULL);
    return (std::wstring(status) == L"stopped");
}

uintptr_t FindPattern(const uint8_t* pattern, const char* mask) {
    MODULEINFO modInfo = { 0 };
    HMODULE hModule = GetModuleHandleW(NULL);
    if (!GetModuleInformation(GetCurrentProcess(), hModule, &modInfo, sizeof(MODULEINFO))) {
        return 0;
    }

    uintptr_t base = reinterpret_cast<uintptr_t>(modInfo.lpBaseOfDll);
    size_t size = modInfo.SizeOfImage;
    size_t patternLen = strlen(mask);

    for (size_t i = 0; i < size - patternLen; i++) {
        bool found = true;
        for (size_t j = 0; j < patternLen; j++) {
            if (mask[j] != '?' && pattern[j] != *reinterpret_cast<uint8_t*>(base + i + j)) {
                found = false;
                break;
            }
        }
        if (found) {
            return base + i;
        }
    }
    return 0;
}

DWORD WINAPI MainThread(LPVOID lpParam) {
    // Очищаем старый лог
    std::ofstream clearLog(GetGameDir() / "VladivostokLog.txt", std::ios::trunc);
    clearLog.close();

    WriteLog("ASI Plugin loaded successfully!");
    Sleep(4000);
    LoadPlaylist();

    uintptr_t baseAddr = reinterpret_cast<uintptr_t>(GetModuleHandleW(NULL));

    // Пробуем найти адрес текущей радиостанции в 1.0.8.0 (сигнатура GET_PLAYER_RADIO_STATION_INDEX)
    // В 1.0.8.0: A1 ?? ?? ?? ?? 83 F8 FF 74 06 ... или B8 FF FF FF FF C3
    const uint8_t sig1080[] = { 0x83, 0x3D, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x75, 0x06, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF };
    const char* mask1080 = "xx????xxxxxxxx";

    uintptr_t sigAddr = FindPattern(sig1080, mask1080);
    int* pCurrentStation = nullptr;

    if (sigAddr != 0) {
        pCurrentStation = *reinterpret_cast<int**>(sigAddr + 2);
        WriteLog("Radio signature found!");
    } else {
        WriteLog("Radio signature NOT found! Use F6 to toggle manually.");
    }

    int lastLoggedStation = -999;
    bool wasVladivostokActive = false;

    while (true) {
        // F6 — принудительно включить/выключить радио в любой момент
        if (GetAsyncKeyState(VK_F6) & 1) {
            manualMode = !manualMode;
            WriteLog("Manual mode toggled: " + std::to_string(manualMode));
            if (manualMode) {
                if (playlist.empty()) LoadPlaylist();
                PlayTrack(currentTrack);
            } else {
                StopTrack();
            }
        }

        int currentStation = -1;
        if (pCurrentStation && !IsBadReadPtr(pCurrentStation, sizeof(int))) {
            currentStation = *pCurrentStation;
            if (currentStation != lastLoggedStation) {
                WriteLog("Station changed to ID: " + std::to_string(currentStation));
                lastLoggedStation = currentStation;
            }
        }

        bool shouldPlay = manualMode || (currentStation == VLADIVOSTOK_ID);

        if (shouldPlay) {
            if (!wasVladivostokActive) {
                if (!isPlaying) {
                    if (playlist.empty()) LoadPlaylist();
                    PlayTrack(currentTrack);
                } else if (isPaused) {
                    ResumeTrack();
                }
                wasVladivostokActive = true;
            }

            // F7 — следующий трек
            if (GetAsyncKeyState(VK_F7) & 1) {
                if (!playlist.empty()) {
                    currentTrack = (currentTrack + 1) % playlist.size();
                    PlayTrack(currentTrack);
                }
            }

            // Автопереключение трека
            if (IsTrackFinished()) {
                currentTrack = (currentTrack + 1) % playlist.size();
                PlayTrack(currentTrack);
            }
        } else {
            if (wasVladivostokActive) {
                PauseTrack();
                wasVladivostokActive = false;
            }
        }

        Sleep(100);
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, MainThread, hModule, 0, nullptr);
    }
    return TRUE;
}
