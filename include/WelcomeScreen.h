#pragma once
#include <functional>

// Welcome screen.
// Left half: welcome message and a carousel of the app's features, each shown
// for 3 seconds with a short entrance animation. Right half: the login screens
// (release 2.1), or, from View > Welcome Screen, "Start fresh" and "Restore a backup".
class WelcomeScreen {
public:
    enum class Action { None, FreshStart, RestoreBackup, Close };

    // hasExistingData: opened from the menu with data already loaded; shows a
    // way back and warns that a fresh start replaces the current data.
    Action Render(bool hasExistingData);
    // Same left half; the right half is drawn by `rightPane(width, height)` (the login screens).
    void Render(const std::function<void(float, float)>& rightPane);

    // The large clickable card used on the right half. Icons: 0 plus, 1 box with arrow, 2 padlock.
    static bool Card(const char* id, int icon, const char* title, const char* body, float width);

    static constexpr float kSlideSeconds = 3.0f;

private:
    void RenderShowcase(float width, float height);
    Action RenderChoices(float width, float height, bool hasExistingData);

    double clock = 0.0;   // advances with frame time; paused while hovering a slide
};
