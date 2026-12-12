#pragma once

#include "runtime/menu/RuntimeMainMenuController.h"

namespace concord::main_menu {
struct MainMenuTestHost final : RuntimeMainMenuServices {
    mutable std::vector<std::string> events;
    mutable unsigned textReads=0;
    bool ready=true,save=true,played=true,changed=false,shift=false,captured=false;
    unsigned warnings=3;int volume=-1;RuntimeConfig saved;
    std::wstring text(const char* key,const wchar_t* fallback) const override { (void)key;++textReads;return fallback; }
    std::wstring widen(const std::string& value) const override { return std::wstring(value.begin(),value.end()); }
    void playSound(const std::string& e) override {events.push_back("sound:"+e);}
    void stopVideo() override {events.push_back("stop-video");}
    void stopMusic() override {events.push_back("stop-music");}
    void setMusicVolumePercent(int v) override {volume=v;events.push_back("volume");}
    void destroyWindow() override {events.push_back("destroy");}
    void repaintValidWindow() override {events.push_back("repaint-valid");}
    void repaintPresentWindow() override {events.push_back("repaint-present");}
    void repaintEventWindow() override {events.push_back("repaint-event");}
    void prewarmSkirmish() override {events.push_back("prewarm");}
    bool skirmishReady() const override {events.push_back("ready");return ready;}
    bool savePreferences(const RuntimeConfig& c,std::string& error) override {saved=c;events.push_back("save");error=save?"":"owned save failure";return save;}
    void resizeHost() override {events.push_back("resize");}
    void startPageMusic() override {events.push_back("start-music");}
    bool playMovie(const std::filesystem::path& p,std::string& error) override {events.push_back("movie:"+p.generic_string());error=played?"":"owned decode failure";return played;}
    void prepareMoviePlayback() override {events.push_back("prepare-movie");}
    void restartMainVideo() override {events.push_back("restart-video");}
    void focusAndRepaint() override {events.push_back("focus-repaint");}
    bool pollVideo() override {events.push_back("poll");return changed;}
    std::size_t warningFrames() const override {return warnings;}
    void trackMouseLeave() override {events.push_back("track");}
    void capture() override {captured=true;events.push_back("capture");}
    void releaseCaptureIfOwned() override {captured=false;events.push_back("release-owned");}
    bool shiftDown() const override {events.push_back("shift");return shift;}
};
} // namespace concord::main_menu
