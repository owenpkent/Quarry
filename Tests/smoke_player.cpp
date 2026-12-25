#define WIN32_LEAN_AND_MEAN 1
#define NOMINMAX 1
#define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS

#include <windows.h>

#include <systemmediatransportcontrolsinterop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>

#include "smoke_player.h"

namespace wm = winrt::Windows::Media;

struct SmokePlayer::Controls
{
    wm::SystemMediaTransportControls smtc { nullptr };
};

SmokePlayer::SmokePlayer(void* window) : controls(std::make_unique<Controls>())
{
    const auto factory = winrt::get_activation_factory<wm::SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
    winrt::check_hresult(factory->GetForWindow((HWND) window, winrt::guid_of<wm::SystemMediaTransportControls>(),
                                               winrt::put_abi(controls->smtc)));
    controls->smtc.IsEnabled(true);
    controls->smtc.IsPlayEnabled(true);
    controls->smtc.IsPauseEnabled(true);
}

SmokePlayer::~SmokePlayer()
{
    controls->smtc.DisplayUpdater().ClearAll();
    controls->smtc.IsEnabled(false);
}

void SmokePlayer::play(const std::wstring& artist, const std::wstring& title)
{
    const auto shown = controls->smtc.DisplayUpdater();
    shown.Type(wm::MediaPlaybackType::Music);
    shown.MusicProperties().Artist(artist);
    shown.MusicProperties().Title(title);
    shown.Update();
    controls->smtc.PlaybackStatus(wm::MediaPlaybackStatus::Playing);
}

void SmokePlayer::pause()
{
    controls->smtc.PlaybackStatus(wm::MediaPlaybackStatus::Paused);
}
