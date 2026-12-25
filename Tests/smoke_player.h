#pragma once

#include <memory>
#include <string>

/** A player with nothing in it: tells Windows that this program is playing something, as a browser
    or Spotify does. For SamplerSmoke, and gone when it is destroyed. */
class SmokePlayer
{
public:
    explicit SmokePlayer(void* window);
    ~SmokePlayer();

    void play(const std::wstring& artist, const std::wstring& title);
    void pause();

private:
    struct Controls;
    std::unique_ptr<Controls> controls;
};
