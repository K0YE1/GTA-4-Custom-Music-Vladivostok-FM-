#include <windows.h>
#include <mmsystem.h>
#include <vector>
#include <string>
#include <filesystem>
#include <random>
#include <algorithm>
#include <cstdint>

namespace fs = std::filesystem;

std::vector<std::wstring> playlist;
size_t currentTrack = 0;
bool isPlaying = false;
bool isPaused = false;

// ID станции Vladivostok FM (в патче 1.0.7.0 это 12)
const int VLADIVOSTOK_ID = 12;

// 1. Сканирование папки "Music" в корне GTA IV
void LoadPlaylist() {
    playlist.clear();
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    fs::path musicDir = fs::path(exePath).parent_path() / L"Music";

    if (!fs::exists(musicDir)) {
        fs::create_directory(musicDir);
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

    if (!playlist.empty()) {
        std::random_device rd;
        std::mt19937 g(rd());
        std::shuffle(playlist.begin(), playlist.end(), g);
    }
}

// 2. Управление плеером (MCI)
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

    if (mciSendStringW(openCmd.c_str(), NULL, 0, NULL) == 0) {
        mciSendStringW(L"setaudio custom_vladivostok volume to 800", NULL, 0, NULL);
        mciSendStringW(L"play custom_vladivostok", NULL, 0, NULL);
        isPlaying = true;
        isPaused = false;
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
    wchar_t status[128] = { 0 };
    mciSendStringW(L"status custom_vladivostok mode", status, 128, NULL);
    return (std::wstring(status) == L"stopped");
}

// 3. Чтение ID радиостанции и громкости из памяти GTA IV (1.0.7.0)
int GetCurrentRadioStation(uintptr_t baseAddr) {
    int* pStation = reinterpret_cast<int*>(baseAddr + 0xB8A628);
    if (!IsBadReadPtr(pStation, sizeof(int))) {
        return *pStation;
    }
    return -1;
}

void SetGameRadioVolume(uintptr_t baseAddr, int volume) {
    int* pRadioVol = reinterpret_cast<int*>(baseAddr + 0xCF80B8);
    if (!IsBadWritePtr(pRadioVol, sizeof(int))) {
        *pRadioVol = volume;
    }
}

int GetGameRadioVolume(uintptr_t baseAddr) {
    int* pRadioVol = reinterpret_cast<int*>(baseAddr + 0xCF80B8);
    if (!IsBadReadPtr(pRadioVol, sizeof(int))) {
        return *pRadioVol;
    }
    return 7;
}

DWORD WINAPI MainThread(LPVOID lpParam) {
    Sleep(4000);
    LoadPlaylist();

    uintptr_t baseAddr = reinterpret_cast<uintptr_t>(GetModuleHandleW(NULL));
    int savedVolume = GetGameRadioVolume(baseAddr);
    bool wasVladivostokActive = false;

    while (true) {
        int currentStation = GetCurrentRadioStation(baseAddr);

        if (currentStation == VLADIVOSTOK_ID) {
            if (!wasVladivostokActive) {
                int vol = GetGameRadioVolume(baseAddr);
                if (vol > 0) savedVolume = vol;
                SetGameRadioVolume(baseAddr, 0);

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
                SetGameRadioVolume(baseAddr, savedVolume);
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
