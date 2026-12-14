// Sphorex Viewer — the interactive window: scene, time, input and drawing.
// What the status panel shows and how its mouse works is in panel.hpp.
#pragma once

#include "camera_rig.hpp"
#include "cell_picker.hpp"
#include "clock.hpp"
#include "display_options.hpp"
#include "music.hpp"
#include "options.hpp"
#include "overlay.hpp"
#include "panel.hpp"
#include "restart_state.hpp"
#include "renderer.hpp"
#include "scene.hpp"
#include "scene_pick.hpp"
#include "scene_updater.hpp"
#include "settings_changes.hpp"
#include "smooth_target.hpp"
#include "surface.hpp"

#include <raylib.h>

#include <any>
#include <cstddef>
#include <optional>
#include <random>
#include <string>

namespace sphorex::viewer {

inline constexpr Color kEdge = {24, 28, 40, 255};           ///< over the faces
inline constexpr Color kWireframe = {192, 197, 212, 255};  ///< without them

class ViewerApp {
public:
    explicit ViewerApp(const Options& options);

    int run();

    /// The viewer is to start again on another GPU, where it was.
    struct Restart {
        int gpu = 0;  ///< in Options::gpus
        RestartState state;
    };
    /// Set when run() ended for that.
    [[nodiscard]] const std::optional<Restart>& restart() const { return restart_; }
    /// Where it is, to start again there (read back by restore()).
    [[nodiscard]] RestartState restart_state() const;

private:
    // ------------------------------------------------------------------ scene
    [[nodiscard]] const Scene& scene() const { return updater_.scene(); }

    /// Asks for the scene of these settings: it is built on another thread,
    /// while the one before is still shown (see refresh_scene()).
    void request(const ViewSettings& next);
    /// The settings asked for: those of the scene being built, else of the one shown.
    [[nodiscard]] const ViewSettings& wanted() const;
    /// Shows the scene that was asked for, once it is done, or says why it
    /// could not be built. `keep`: the cell selected in the scene before.
    void show_rebuilt(Rebuilt& done, std::optional<CellId> keep);
    /// Builds the first scene, showing how far it has gone; false if the
    /// window was closed meanwhile.
    bool load_first_scene();
    /// How far the scene being built has gone, if one has been for a moment.
    void draw_rebuilding() const;

    void rebuild_edges();

    void apply(const SettingsChange& change);

    // ------------------------------------------------------------------- time
    /// The star lights the planet (planet shown and star light switched on).
    [[nodiscard]] bool starlit() const { return viewer::starlit(scene(), display_); }
    /// Where the moon is shown, in the scene (none without the star's
    /// instantaneous light, which it needs to be seen).
    [[nodiscard]] std::optional<Vec3> moon_in_scene() const;
    /// Scene units to the kilometre (the sea is at the planet's radius).
    [[nodiscard]] double scene_per_km() const { return viewer::scene_per_km(scene()); }

    /// The clouds are drawn (switched on, faces shown and the planet whole).
    [[nodiscard]] bool clouds_shown() const;
    /// The same for the rain and snow under them.
    [[nodiscard]] bool rain_shown() const;
    /// The planet's sky can be drawn: faces shown and the planet whole.
    [[nodiscard]] bool sky_fits() const;

    /// Lets a frame's time pass and uploads what it changes of the scene.
    void refresh_scene();

    // ------------------------------------------------------------------ input
    void handle_input();
    /// Moves the camera that flies between the orbit and the surface; Esc turns it back.
    void handle_flight();
    /// The mouse and the keys of the surface camera, which walks, falls and
    /// jumps as a frame's time passes.
    void handle_surface_input();
    /// Those of the panel and the orbit camera; false if the panel has the mouse.
    bool handle_orbit_input();
    /// The keys of both.
    void handle_keys();

    /// What the status panel shows.
    [[nodiscard]] PanelView panel_view() const;
    /// Where the calendar is read: under the surface camera, else at kReferencePlace.
    [[nodiscard]] Vec3 calendar_place() const;
    /// The season whose music is heard; none if it is switched off or there is no star.
    [[nodiscard]] std::optional<Season> music_season() const;

    /// Applies a switch of the panel.
    void toggle(Toggle id, int arg);

    /// Applies a slider of the panel.
    void apply_slider(const Slider& sl, double v);

    /// Selects the cell at that point of the window, or none.
    void select_at(Vector2 screen_pos);

    // ---------------------------------------------------------------- camera
    /// The camera in use.
    [[nodiscard]] Camera3D camera() const { return cameras_.camera(); }
    /// Changes the camera in use, at once. That of the surface takes the mouse
    /// and leaves out the panels and the marks of the cells.
    void use_surface(bool on);
    /// Flies down to the surface camera (`landing`) or back to orbit, with the
    /// time stopped; at once if there is no way over the ground.
    void fly(bool landing);
    /// From orbit to where the surface camera was last (the first time, a land
    /// cell at random), or back to orbit.
    void switch_camera();
    /// Puts the surface camera on a column of the planet.
    void stand_on(std::size_t column);
    /// Puts the camera on the surface at once, on land (for --surface).
    void start_on_surface();

    std::optional<PickResult> pick_at(Vector2 screen_pos) const;

    void update_hover();

    // ------------------------------------------------------------------ draw
    /// Draws a frame: the steps below, in their order.
    void draw();
    /// Sets the near and far planes for the camera in use, or for the flight
    /// (`flying`) between the orbit and the surface.
    void set_clip_planes(const std::optional<FlightPath::Point>& flying) const;
    /// How the frame is lit (viewer::frame_lighting()) from this camera,
    /// through how much air (`arrival`: 0 in orbit, 1 on the surface).
    [[nodiscard]] Lighting frame_lighting(const Camera3D& cam, double arrival) const;
    /// The 3D part: the sky, the cells, the marks, the moon and the clouds.
    void draw_world(const Camera3D& cam, const Lighting& lighting, double arrival);
    /// The 2D part over it: the names of the constellations and of the moon,
    /// the panels, the hints and the messages.
    void draw_ui(const Camera3D& cam, const Lighting& lighting);
    /// Draws the edges of the hovered and selected cells.
    void draw_highlights() const;
    /// The poles are drawn: switched on, and seen from orbit.
    [[nodiscard]] bool poles_shown() const { return display_.poles && !cameras_.on_surface(); }
    /// Draws the star and the axes, those that are shown.
    /// The star, its daily path and the subsolar point, behind all else.
    void draw_star_mark(const Lighting& lighting) const;
    /// How far around the camera what is beyond all else is drawn: the star
    /// and the figures of the constellations.
    [[nodiscard]] double sky_distance() const;
    /// The constellations are drawn: switched on, with the planet.
    [[nodiscard]] bool constellations_shown() const;
    /// The moon's orbit and the axes.
    void draw_marks() const;

    /// The settings shown are those of scene(): there is no copy of them.
    [[nodiscard]] const ViewSettings& settings() const { return scene().settings; }

    Options options_;
    ViewSettings saved_grid_;
    /// What the GPU needs of a new scene is worked out on the thread that builds it.
    SceneUpdater updater_{GetTime, [](const Scene& scene) { return std::any(SceneRenderer::prepare(scene)); }};
    double rebuild_since_ = 0.0;  ///< when the scene being built was asked for (GetTime())
    /// What needs the window: made in run() after InitWindow() and gone before CloseWindow().
    struct WindowResources {
        SceneRenderer renderer;
        SmoothTarget smooth;
        std::optional<SeasonMusic> music;  ///< none for a screenshot or a benchmark, or without any
    };
    std::optional<WindowResources> window_;
    [[nodiscard]] SceneRenderer& renderer() { return window_->renderer; }
    CameraRig cameras_;
    std::mt19937 random_{std::random_device{}()};
    bool edges_hidden_ = false;  ///< too many to draw (see rebuild_edges)

    CellPicker picker_;

    /// Where the left button went down; unset if it is up or it did on the panel.
    std::optional<Vector2> press_pos_;
    bool follow_moon_ = false;  ///< the orbit camera keeps the moon beside the planet (M)
    bool dragging_ = false;
    bool mouse_jumped_ = false;  ///< since the last frame, by itself
    DisplayOptions display_;
    StatusPanel panel_;
    SimClock clock_;
    double streak_seconds_ = 0.0;  ///< see SceneRenderer::draw_clouds()
    Notice message_;
    std::optional<Restart> restart_;
};

}  // namespace sphorex::viewer
