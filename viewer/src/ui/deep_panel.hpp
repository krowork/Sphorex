// Sphorex Viewer — the panel of a deep planet's window (deep_app.hpp): an
// icon near the top right corner opens and closes it. It has sliders on how
// the planet is seen and on the time, applied while they are dragged; others,
// of its detail and its ground, which wait until its Apply button makes them
// again; and a Save button that saves them all. Right of the icon, in the
// corner, is a cross that leaves; left of it, a question mark that shows the
// keys instead of the panel.
// It knows nothing of the window: what the mouse asks for comes back in a
// DeepPanelInput, for the app to apply.
#pragma once

#include "scene/deep_camera.hpp"
#include "scene/deep_params.hpp"
#include "ui/ui.hpp"

#include <raylib.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

/// The mouse in one frame.
struct PanelMouse {
    Vector2 position{};
    bool pressed = false;  ///< the left button went down in this frame
    bool down = false;     ///< the left button is down
    float wheel = 0.0f;
};

/// What the panel changes.
struct DeepSettings {
    DeepParams params;
    /// Simulated seconds a second (0: the time stands still).
    double time_rate = 1.0;
    /// The music of the season under the eye (music.hpp): off at the start.
    bool music = false;
    /// The sounds of the planet (scene/soundscape.hpp): the wind, the rain,
    /// the waters and the steps.
    bool sounds = true;
};

/// What a slider changes.
enum class DeepTarget {
    View,        ///< params.view, how the water, the air and the textures are drawn: at once
    Time,        ///< time_rate: at once
    Theme,       ///< params.view.theme: at once
    Music,       ///< music: at once
    Sounds,      ///< sounds: at once
    Frames,      ///< params.max_fps: at once
    Regenerate,  ///< the detail, the ground: with Apply
};

/// A numeric setting edited with a horizontal slider.
struct DeepSlider {
    std::string label;
    double min = 0.0;
    double max = 1.0;
    double step = 0.0;
    DeepTarget target = DeepTarget::View;
    /// The slider's position from the settings, and the settings from it
    /// (a position may be the log of the value).
    std::function<double(const DeepSettings&)> get;
    std::function<void(DeepSettings&, double)> set;
    std::function<std::string(double)> format;
    /// A switch instead, between min (off) and max (on): a click on its row
    /// turns it over, the wheel turns it on (up) or off (down).
    bool toggle = false;

    /// Applied while dragging (cheap), or with Apply.
    [[nodiscard]] bool live() const { return target != DeepTarget::Regenerate; }
    [[nodiscard]] double snap(double v) const;
};

/// The radius of the Earth's ball, with its 20 km of air (m).
inline constexpr double kEarthBallM = 6'391'000.0;

/// The panel's sliders, in sections: those of each section after its title.
struct DeepPanelSection {
    std::string title;
    std::string note;  ///< under the title, dim (may be empty)
    std::vector<DeepSlider> sliders;
};
/// `screen_hz`: how often the screen is refreshed (0: unknown), for the
/// frames a second as they are kept in step with it (frame_pace.hpp).
/// `ball_radius_m`: that of the planet's ball, its air within, for the size of
/// its cells at each depth. `themes`: the names of those to choose from, but
/// the default one, which goes first.
[[nodiscard]] std::vector<DeepPanelSection> deep_panel_sections(int screen_hz = 0, double ball_radius_m = kEarthBallM,
                                                                const std::vector<std::string>& themes = {});

/// A line of the keys' help: a key, and what it does.
struct DeepHelpLine {
    std::string keys;
    std::string what;
};
[[nodiscard]] const std::vector<DeepHelpLine>& deep_help_lines();

/// What the mouse asked of the panel in one frame.
struct DeepPanelInput {
    bool toggled = false;  ///< the icon opened or closed it
    bool apply = false;    ///< the apply button was clicked with changes waiting
    bool save = false;     ///< the save button was clicked
    bool quit = false;     ///< the exit icon was clicked
    bool help = false;     ///< the help icon opened or closed the keys' help
    /// What changed at once (all but Regenerate), in order; those of Regenerate
    /// wait for Apply, to be read from applied() and settings().
    std::vector<DeepTarget> changed;
    /// The mouse is on an icon, the open panel or help, or holds a press that
    /// started there: the world ignores its buttons and wheel.
    bool captures = false;
};

class DeepPanel {
public:
    /// `ball_radius_m`, `themes`: as deep_panel_sections(). The theme of the
    /// settings, if it is another (a folder elsewhere), is one more of them.
    explicit DeepPanel(DeepSettings settings, double ball_radius_m = kEarthBallM, std::vector<std::string> themes = {});
    DeepPanel(const DeepPanel&) = delete;  // it points into its own sections
    DeepPanel& operator=(const DeepPanel&) = delete;

    /// Acts on the mouse in a window `screen_width` wide.
    [[nodiscard]] DeepPanelInput handle(const PanelMouse& mouse, int screen_width);
    void draw(Vector2 mouse, int screen_width) const;

    [[nodiscard]] bool is_open() const noexcept { return open_; }
    void set_open(bool open) noexcept;
    /// The keys' help, shown where the panel is (the one closes the other).
    [[nodiscard]] bool is_help_open() const noexcept { return help_open_; }
    void set_help_open(bool open) noexcept;
    /// Turns the music on or off, as its switch does (N in the window).
    void set_music(bool on) noexcept { settings_.music = applied_.music = on; }
    /// The same of the sounds (B in the window).
    void set_sounds(bool on) noexcept { settings_.sounds = applied_.sounds = on; }
    /// The same of how what falls is drawn, in cells so thick (F in the window).
    void set_fall_fades(double cell_m, bool on) noexcept {
        settings_.params.view.fades_in(cell_m) = applied_.params.view.fades_in(cell_m) = on;
    }
    /// Back to a theme, when the one asked for cannot be read.
    void set_theme(const std::string& name) { settings_.params.view.theme = applied_.params.view.theme = name; }
    /// As the sliders have them.
    [[nodiscard]] const DeepSettings& settings() const noexcept { return settings_; }
    /// As they were last applied: those of Regenerate may differ.
    [[nodiscard]] const DeepSettings& applied() const noexcept { return applied_; }
    /// Do some of Regenerate wait for Apply?
    [[nodiscard]] bool pending() const;
    /// The app made them again: settings() are applied().
    void mark_applied();
    /// The app made them again as they were in `params` (settings() may have
    /// changed since, and wait for Apply again).
    void mark_applied(const DeepParams& params);
    /// How often the screen is refreshed (0: unknown), which the frames
    /// keep in step with: the panel shows how many a second they are.
    void set_screen_hz(int screen_hz);
    /// A line under the save button: what saving did.
    void set_status(std::string status) { status_ = std::move(status); }

    // Where things are, in a window `screen_width` wide.
    /// The exit icon, in the top right corner.
    [[nodiscard]] static Rectangle exit_rect(int screen_width);
    /// The panel's icon, just left of the exit's.
    [[nodiscard]] static Rectangle icon_rect(int screen_width);
    /// The help icon, just left of the panel's.
    [[nodiscard]] static Rectangle help_rect(int screen_width);
    /// The keys' help, under the icons.
    [[nodiscard]] static Rectangle help_box_rect(int screen_width);
    [[nodiscard]] Rectangle panel_rect(int screen_width) const;
    [[nodiscard]] Rectangle apply_rect(int screen_width) const;
    [[nodiscard]] Rectangle save_rect(int screen_width) const;
    /// The track of a slider (its label's row), if there is one.
    [[nodiscard]] std::optional<Rectangle> track_rect(const std::string& label, int screen_width) const;

private:
    struct Row {
        int section = -1;  ///< a title, a note
        const DeepSlider* slider = nullptr;
        bool note = false;
    };
    [[nodiscard]] std::vector<Row> rows() const;
    [[nodiscard]] float row_y(std::size_t row) const;
    [[nodiscard]] double track_value(const DeepSlider& slider, float x, int screen_width) const;
    void draw_button(const Rectangle& rect, const char* label, bool enabled, Vector2 mouse) const;
    static void draw_help(Vector2 mouse, int screen_width, bool open);

    DeepSettings settings_;
    DeepSettings applied_;
    double ball_radius_m_;
    std::vector<std::string> themes_;
    std::vector<DeepPanelSection> sections_;
    int screen_hz_ = 0;
    bool open_ = false;
    bool help_open_ = false;
    bool captured_ = false;
    const DeepSlider* active_ = nullptr;  ///< the slider being dragged
    double drag_value_ = 0.0;
    double drag_applied_ = 0.0;
    std::string status_;
};

/// The camera's controls in the top left corner: a switch between the three
/// cameras, and under it a slider of the zoom, on a log scale, nearer or
/// bigger to the right: in orbit, the orbit's height over the sea; isometric,
/// how far the eye is from the ground it looks at; on the surface, the
/// binoculars' (DeepCamera::zoom()).
struct DeepCameraView {
    DeepCameraMode mode = DeepCameraMode::Surface;
    double height_m = 1.0;  ///< but on the surface, the height or distance asked for
    double least_m = 1.0;   ///< the nearest it goes
    double most_m = 10.0;   ///< and the farthest
    double zoom = 1.0;       ///< on the surface, how many times bigger
    double most_zoom = 60.0;  ///< and at most
};

/// What the mouse asked of them in one frame.
struct DeepCameraInput {
    std::optional<DeepCameraMode> mode;  ///< to this camera
    std::optional<double> height_m;  ///< but on the surface, to this height or distance
    std::optional<double> zoom;      ///< on the surface, to this zoom
    bool captures = false;           ///< as DeepPanelInput::captures
};

class DeepCameraControls {
public:
    [[nodiscard]] DeepCameraInput handle(const PanelMouse& mouse, const DeepCameraView& view);
    void draw(Vector2 mouse, const DeepCameraView& view) const;

    // Where things are.
    [[nodiscard]] static Rectangle box_rect(const DeepCameraView& view);
    /// The part of the switch that goes to a camera.
    [[nodiscard]] static Rectangle mode_rect(DeepCameraMode mode);
    [[nodiscard]] static Rectangle zoom_track();
    /// The slider's position (0 farthest, 1 nearest) of a height, and back.
    [[nodiscard]] static double zoom_of(double height_m, const DeepCameraView& view);
    [[nodiscard]] static double height_of(double zoom, const DeepCameraView& view);
    /// The same of the binoculars' zoom (0 none, 1 the most), and back.
    [[nodiscard]] static double binoculars_of(double zoom, const DeepCameraView& view);
    [[nodiscard]] static double zoom_at(double position, const DeepCameraView& view);
    /// The slider's position, as the camera in use has it.
    [[nodiscard]] static double position(const DeepCameraView& view);

private:
    /// Asks for the height or the zoom at a position of the slider.
    static void set_position(double position, const DeepCameraView& view, DeepCameraInput& input);

    bool captured_ = false;
    bool dragging_ = false;
};

}  // namespace sphorex::viewer
