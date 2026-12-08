// Sphorex Viewer — interactive raylib window to inspect and debug the Sphorex
// spherical grid: 8 octants → 48 right spherical triangles → n bisections →
// M radial shells.
//
// Usage: sphorex_viewer [--depth n] [--shells m] [--linear] [--rmin r]
//                       [--explode e] [--shrink s] [--cut x|y|z] [--color 0-6]
//                       [--screenshot file.png]
//
// --screenshot renders a few frames, selects the cell under the screen centre,
// saves the image and exits (useful for automated smoke tests).
#include "renderer.hpp"
#include "scene.hpp"

#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr int kFontSize = 18;
constexpr int kLineHeight = 21;
constexpr std::size_t kEdgeSegmentBudget = 300'000;
constexpr Color kPanel = {12, 14, 20, 200};
constexpr Color kText = {225, 230, 240, 255};
constexpr Color kDim = {150, 158, 175, 255};
constexpr Color kAccent = {255, 205, 70, 255};
constexpr Color kEdge = {20, 22, 30, 150};
constexpr Color kHover = {255, 255, 255, 255};
constexpr Color kSelected = {255, 205, 40, 255};

Vec3 from_rl(const Vector3& v) { return {v.x, v.y, v.z}; }

/// Orbit camera around the origin with z up (Sphorex's natural frame).
struct OrbitCamera {
    float yaw = 0.85f;
    float pitch = 0.42f;
    float distance = 3.4f;

    void reset() { *this = OrbitCamera{}; }

    void rotate(float d_yaw, float d_pitch) {
        yaw += d_yaw;
        pitch = std::clamp(pitch + d_pitch, -1.55f, 1.55f);
    }

    void zoom(float factor) { distance = std::clamp(distance * factor, 0.3f, 40.0f); }

    [[nodiscard]] Camera3D camera() const {
        Camera3D cam{};
        cam.position = {distance * std::cos(pitch) * std::cos(yaw), distance * std::cos(pitch) * std::sin(yaw),
                        distance * std::sin(pitch)};
        cam.target = {0.0f, 0.0f, 0.0f};
        cam.up = {0.0f, 0.0f, 1.0f};
        cam.fovy = 45.0f;
        cam.projection = CAMERA_PERSPECTIVE;
        return cam;
    }
};

struct Options {
    ViewSettings settings;
    std::string screenshot;
};

Options parse_args(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (arg == "--depth") opt.settings.depth = std::atoi(next());
        else if (arg == "--shells") opt.settings.num_shells = static_cast<std::uint32_t>(std::max(1, std::atoi(next())));
        else if (arg == "--linear") opt.settings.radial_mode = RadialMode::Linear;
        else if (arg == "--rmin") opt.settings.r_min = std::atof(next());
        else if (arg == "--explode") opt.settings.explode = std::atof(next());
        else if (arg == "--shrink") opt.settings.shrink = std::atof(next());
        else if (arg == "--color") opt.settings.color_mode = static_cast<ColorMode>(std::clamp(std::atoi(next()), 0, kColorModeCount - 1));
        else if (arg == "--cut") {
            const std::string axis = next();
            opt.settings.cut = axis == "x" ? HemisphereCut::PositiveX
                             : axis == "y" ? HemisphereCut::PositiveY
                             : axis == "z" ? HemisphereCut::PositiveZ
                                           : HemisphereCut::None;
        }
        else if (arg == "--screenshot") opt.screenshot = next();
        else std::fprintf(stderr, "ignoring unknown argument: %s\n", arg.c_str());
    }
    return opt;
}

class ViewerApp {
public:
    explicit ViewerApp(const Options& options) : options_(options), settings_(options.settings) {}

    int run() {
        SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
        InitWindow(1360, 860, "Sphorex Viewer");
        SetTargetFPS(60);
        {
            SceneRenderer renderer;
            renderer_ = &renderer;
            if (!rebuild(settings_)) {
                settings_ = ViewSettings{};
                rebuild(settings_);
            }
            int frame = 0;
            while (!WindowShouldClose()) {
                if (!options_.screenshot.empty()) {
                    if (frame == 2) select_at({static_cast<float>(GetScreenWidth()) * 0.5f, static_cast<float>(GetScreenHeight()) * 0.5f});
                    if (frame == 4) {
                        TakeScreenshot(options_.screenshot.c_str());
                        break;
                    }
                } else {
                    handle_input();
                }
                update_hover();
                draw();
                ++frame;
            }
            renderer_ = nullptr;
        }
        CloseWindow();
        return EXIT_SUCCESS;
    }

private:
    // ------------------------------------------------------------------ scene
    bool rebuild(const ViewSettings& next) {
        const std::optional<CellId> keep = selected_ ? std::optional<CellId>(scene_.cells[*selected_].cell.id)
                                                     : std::nullopt;
        try {
            Scene scene = build_scene(next);
            scene_ = std::move(scene);
        } catch (const std::exception& e) {
            notify(std::string("not applied: ") + e.what());
            return false;
        }
        settings_ = scene_.settings;
        renderer_->upload(scene_);
        rebuild_edges();
        hovered_.reset();
        selected_.reset();
        if (keep) {
            for (std::size_t i = 0; i < scene_.cells.size(); ++i) {
                if (scene_.cells[i].cell.id == *keep) selected_ = i;
            }
        }
        force_pick_ = true;
        return true;
    }

    void rebuild_edges() {
        edges_.clear();
        const int k = scene_.tessellation_used;
        const std::size_t per_cell = static_cast<std::size_t>(6 * k + 3);
        edges_hidden_ = scene_.cells.size() * per_cell > kEdgeSegmentBudget;
        if (edges_hidden_) return;
        edges_.reserve(scene_.cells.size() * per_cell * 2);
        for (const SceneCell& c : scene_.cells) append_cell_edges(c, k, edges_);
    }

    void apply(const ViewSettings& next, const std::string& message) {
        if (rebuild(next)) notify(message);
    }

    void notify(std::string message) {
        message_ = std::move(message);
        message_time_ = GetTime();
    }

    // ------------------------------------------------------------------ input
    void handle_input() {
        const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        ViewSettings next = settings_;
        char text[128];

        // Camera: mouse drag, arrows, wheel, PageUp/PageDown.
        const Vector2 mouse = GetMousePosition();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            press_pos_ = mouse;
            dragging_ = false;
        }
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            const Vector2 delta = GetMouseDelta();
            if (Vector2Distance(mouse, press_pos_) > 4.0f || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
                dragging_ = true;
            }
            if (dragging_) camera_.rotate(-delta.x * 0.006f, delta.y * 0.006f);
        }
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && !dragging_) select_at(mouse);
        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) camera_.zoom(std::pow(0.88f, wheel));
        const float dt = GetFrameTime();
        if (IsKeyDown(KEY_LEFT)) camera_.rotate(-1.6f * dt, 0.0f);
        if (IsKeyDown(KEY_RIGHT)) camera_.rotate(1.6f * dt, 0.0f);
        if (IsKeyDown(KEY_UP)) camera_.rotate(0.0f, 1.2f * dt);
        if (IsKeyDown(KEY_DOWN)) camera_.rotate(0.0f, -1.2f * dt);
        if (IsKeyDown(KEY_PAGE_UP)) camera_.zoom(1.0f - 1.5f * dt);
        if (IsKeyDown(KEY_PAGE_DOWN)) camera_.zoom(1.0f + 1.5f * dt);
        if (IsKeyPressed(KEY_SPACE)) camera_.reset();

        // Grid parameters.
        if (IsKeyPressed(KEY_Q) && next.depth < kMaxDepth) {
            ++next.depth;
            std::snprintf(text, sizeof text, "depth n = %d", next.depth);
            apply(next, text);
        }
        if (IsKeyPressed(KEY_A) && next.depth > 0) {
            --next.depth;
            std::snprintf(text, sizeof text, "depth n = %d", next.depth);
            apply(next, text);
        }
        if (IsKeyPressed(KEY_W) && next.num_shells < kMaxShells) {
            ++next.num_shells;
            std::snprintf(text, sizeof text, "shells M = %u", next.num_shells);
            apply(next, text);
        }
        if (IsKeyPressed(KEY_S) && next.num_shells > 1) {
            --next.num_shells;
            std::snprintf(text, sizeof text, "shells M = %u", next.num_shells);
            apply(next, text);
        }
        if (IsKeyPressed(KEY_R)) {
            next.radial_mode = next.radial_mode == RadialMode::Linear ? RadialMode::ConstantVolume
                                                                      : RadialMode::Linear;
            apply(next, std::string("radial mode: ") + to_string(next.radial_mode));
        }
        if (IsKeyPressed(KEY_I)) {
            next.r_min = next.r_min < 0.1 ? 0.25 : (next.r_min < 0.4 ? 0.5 : 0.0);
            std::snprintf(text, sizeof text, "r_min = %.2f", next.r_min);
            apply(next, text);
        }

        // Presentation.
        if (IsKeyPressed(KEY_E) || IsKeyPressedRepeat(KEY_E)) {
            next.explode = std::min(3.0, next.explode + 0.1);
            apply(next, "explode +");
        }
        if (IsKeyPressed(KEY_D) || IsKeyPressedRepeat(KEY_D)) {
            next.explode = std::max(0.0, next.explode - 0.1);
            apply(next, "explode -");
        }
        if (IsKeyPressed(KEY_Z) || IsKeyPressedRepeat(KEY_Z)) {
            next.shrink = std::max(0.05, next.shrink - 0.05);
            apply(next, "shrink +");
        }
        if (IsKeyPressed(KEY_X) || IsKeyPressedRepeat(KEY_X)) {
            next.shrink = std::min(1.0, next.shrink + 0.05);
            apply(next, "shrink -");
        }
        if (IsKeyPressed(KEY_T)) {
            next.tessellation = next.tessellation >= 8 ? 1 : next.tessellation * 2;
            std::snprintf(text, sizeof text, "tessellation = %d", next.tessellation);
            apply(next, text);
        }
        if (IsKeyPressed(KEY_C)) {
            const int step = shift ? kColorModeCount - 1 : 1;
            next.color_mode = static_cast<ColorMode>((static_cast<int>(next.color_mode) + step) % kColorModeCount);
            apply(next, std::string("colour: ") + to_string(next.color_mode));
        }
        if (IsKeyPressed(KEY_K)) {
            next.color_mode = next.color_mode == ColorMode::Kite ? ColorMode::BaseTriangle : ColorMode::Kite;
            apply(next, std::string("colour: ") + to_string(next.color_mode));
        }
        if (IsKeyPressed(KEY_P)) {
            next.color_mode = next.color_mode == ColorMode::Pair ? ColorMode::BaseTriangle : ColorMode::Pair;
            apply(next, std::string("colour: ") + to_string(next.color_mode));
        }

        // Filters.
        for (int o = 0; o < 8; ++o) {
            if (IsKeyPressed(static_cast<KeyboardKey>(KEY_ONE + o)) ||
                IsKeyPressed(static_cast<KeyboardKey>(KEY_KP_1 + o))) {
                next.octant_mask = static_cast<std::uint8_t>(next.octant_mask ^ (1u << o));
                std::snprintf(text, sizeof text, "octant %d %s", o, ((next.octant_mask >> o) & 1u) ? "shown" : "hidden");
                apply(next, text);
            }
        }
        if (IsKeyPressed(KEY_ZERO) || IsKeyPressed(KEY_KP_0)) {
            next.octant_mask = 0xFF;
            apply(next, "all octants shown");
        }
        if (IsKeyPressed(KEY_H)) {
            next.cut = static_cast<HemisphereCut>((static_cast<int>(next.cut) + 1) % kHemisphereCutCount);
            apply(next, std::string("cut: ") + to_string(next.cut));
        }
        if (IsKeyPressed(KEY_L)) {
            next.shell_filter = next.shell_filter + 1 >= static_cast<int>(next.num_shells) ? -1 : next.shell_filter + 1;
            if (next.shell_filter < 0) {
                apply(next, "all shells shown");
            } else {
                std::snprintf(text, sizeof text, "only shell %d", next.shell_filter);
                apply(next, text);
            }
        }

        // Toggles.
        if (IsKeyPressed(KEY_B)) show_edges_ = !show_edges_;
        if (IsKeyPressed(KEY_F)) show_faces_ = !show_faces_;
        if (IsKeyPressed(KEY_G)) show_axes_ = !show_axes_;
        if (IsKeyPressed(KEY_TAB) || IsKeyPressed(KEY_F1)) show_help_ = !show_help_;
        if (IsKeyPressed(KEY_BACKSPACE)) selected_.reset();
        if (IsKeyPressed(KEY_F12)) {
            TakeScreenshot("sphorex_viewer.png");
            notify("screenshot saved: sphorex_viewer.png");
        }
    }

    void select_at(Vector2 screen_pos) {
        const auto hit = pick_at(screen_pos);
        if (hit) {
            selected_ = hit->cell_index;
            selected_ok_ = verify_pick(scene_, *hit);
        } else {
            selected_.reset();
        }
    }

    std::optional<PickResult> pick_at(Vector2 screen_pos) const {
        const Ray ray = GetScreenToWorldRay(screen_pos, camera_.camera());
        return pick(scene_, from_rl(ray.position), from_rl(ray.direction));
    }

    void update_hover() {
        const Vector2 mouse = GetMousePosition();
        const Camera3D cam = camera_.camera();
        const bool moved = mouse.x != last_mouse_.x || mouse.y != last_mouse_.y ||
                           cam.position.x != last_cam_.x || cam.position.y != last_cam_.y ||
                           cam.position.z != last_cam_.z;
        if (!moved && !force_pick_) return;
        last_mouse_ = mouse;
        last_cam_ = cam.position;
        force_pick_ = false;
        if (dragging_ && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;  // skip while rotating
        const auto hit = pick_at(mouse);
        if (hit) {
            hovered_ = hit->cell_index;
            hover_ok_ = verify_pick(scene_, *hit);
            hover_point_ = hit->point;
        } else {
            hovered_.reset();
        }
    }

    // ------------------------------------------------------------------ draw
    void draw() {
        const Camera3D cam = camera_.camera();
        BeginDrawing();
        ClearBackground({32, 36, 46, 255});
        BeginMode3D(cam);
        if (show_faces_) renderer_->draw_faces(cam);
        if (show_edges_ && !edges_hidden_) draw_segments(edges_, show_faces_ ? kEdge : Color{200, 205, 220, 200});
        if (show_axes_) draw_axes_3d();
        // Highlights are drawn on top of everything.
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        std::vector<Vec3> lines;
        if (hovered_ && hovered_ != selected_) {
            append_cell_edges(scene_.cells[*hovered_], scene_.tessellation_used, lines);
            draw_segments(lines, kHover);
            lines.clear();
        }
        if (selected_) {
            append_cell_edges(scene_.cells[*selected_], scene_.tessellation_used, lines);
            draw_segments(lines, kSelected);
        }
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
        EndMode3D();

        if (show_axes_) draw_axis_labels(cam);
        draw_status_panel();
        draw_cell_panel();
        draw_message();
        EndDrawing();
    }

    void draw_axes_3d() const {
        const float l = static_cast<float>(settings_.radius * 1.45 + settings_.explode * settings_.radius);
        DrawLine3D({0, 0, 0}, {l, 0, 0}, {230, 80, 80, 255});
        DrawLine3D({0, 0, 0}, {0, l, 0}, {90, 210, 110, 255});
        DrawLine3D({0, 0, 0}, {0, 0, l}, {90, 140, 255, 255});
    }

    void draw_axis_labels(const Camera3D& cam) const {
        const float l = static_cast<float>(settings_.radius * 1.5 + settings_.explode * settings_.radius);
        const struct { Vector3 p; const char* name; Color c; } axes[] = {
            {{l, 0, 0}, "X", {230, 80, 80, 255}},
            {{0, l, 0}, "Y", {90, 210, 110, 255}},
            {{0, 0, l}, "Z", {90, 140, 255, 255}},
        };
        for (const auto& a : axes) {
            const Vector2 s = GetWorldToScreen(a.p, cam);
            DrawText(a.name, static_cast<int>(s.x) - 5, static_cast<int>(s.y) - 9, 20, a.c);
        }
    }

    static void panel(int x, int y, int w, int h) {
        DrawRectangle(x, y, w, h, kPanel);
        DrawRectangleLines(x, y, w, h, {70, 78, 98, 255});
    }

    static void text_line(const std::string& s, int x, int& y, Color c = kText) {
        DrawText(s.c_str(), x, y, kFontSize, c);
        y += kLineHeight;
    }

    void draw_status_panel() const {
        char b[160];
        std::vector<std::pair<std::string, Color>> lines;
        auto add = [&](Color c, const char* fmt, auto... args) {
            if constexpr (sizeof...(args) == 0) {
                lines.emplace_back(fmt, c);
            } else {
                std::snprintf(b, sizeof b, fmt, args...);
                lines.emplace_back(b, c);
            }
        };
        const ViewSettings& s = settings_;
        add(kAccent, "SPHOREX VIEWER                      %d fps", GetFPS());
        add(kText, "depth n        %d                 [Q/A]", s.depth);
        add(kText, "shells M       %u                 [W/S]", s.num_shells);
        add(kText, "radial mode    %s  [R]", to_string(s.radial_mode));
        add(kText, "r_min          %.2f  (R = %.2f)   [I]", s.r_min, s.radius);
        add(kText, "cells/shell    48 x 2^%d = %zu", s.depth, scene_.cells_per_shell);
        add(kText, "cells volume   %zu x %u = %zu", scene_.cells_per_shell, s.num_shells, scene_.total_cells);
        add(kDim, "visible        %zu cells, %zu tris", scene_.cells.size(), scene_.triangle_count());
        add(kText, "tessellation   %d%s                 [T]", scene_.tessellation_used,
            scene_.tessellation_used < s.tessellation ? " (auto-reduced)" : "");
        add(kText, "explode        %.2f              [E/D]", s.explode);
        add(kText, "shrink         %.2f              [Z/X]", s.shrink);
        add(kText, "colour         %s  [C K P]", to_string(s.color_mode));
        std::string mask;
        for (int o = 0; o < 8; ++o) mask += ((s.octant_mask >> o) & 1u) ? static_cast<char>('1' + o) : '.';
        add(kText, "octants        %s          [1-8 0]", mask.c_str());
        add(kText, "cut            %s              [H]", to_string(s.cut));
        if (s.shell_filter < 0) add(kText, "shell filter   all               [L]");
        else add(kText, "shell filter   only %d            [L]", s.shell_filter);
        add(kText, "edges %s  faces %s  axes %s    [B F G]", show_edges_ ? "on" : "off",
            show_faces_ ? "on" : "off", show_axes_ ? "on" : "off");
        if (edges_hidden_ && show_edges_) add(kAccent, "edges hidden: too many segments");
        if (show_help_) {
            add(kDim, " ");
            add(kDim, "mouse: L-drag/R-drag rotate, wheel zoom");
            add(kDim, "click: select cell (empty = clear)");
            add(kDim, "arrows rotate, PgUp/PgDn zoom");
            add(kDim, "Space reset camera, Backspace unselect");
            add(kDim, "F12 screenshot, Tab hide help, Esc quit");
        }
        const int w = 430;
        const int h = static_cast<int>(lines.size()) * kLineHeight + 16;
        panel(10, 10, w, h);
        int y = 18;
        for (const auto& [line, color] : lines) text_line(line, 20, y, color);
    }

    void draw_cell_panel() const {
        std::optional<std::size_t> shown = hovered_ ? hovered_ : selected_;
        if (selected_ && !hovered_) shown = selected_;
        if (!shown) return;
        const bool is_selected = shown == selected_;
        const SceneCell& c = scene_.cells[*shown];
        std::vector<std::string> lines = describe_cell(c, scene_);
        const bool ok = is_selected ? selected_ok_ : hover_ok_;
        const int w = 560;
        const int h = static_cast<int>(lines.size() + 2) * kLineHeight + 16;
        const int x = GetScreenWidth() - w - 10;
        panel(x, 10, w, h);
        int y = 18;
        text_line(is_selected ? "SELECTED CELL" : "HOVERED CELL  (click to select)", x + 10, y,
                  is_selected ? kSelected : kHover);
        for (const std::string& line : lines) text_line(line, x + 10, y);
        text_line(ok ? "core check   point_to_cell(hit) == id  OK" : "core check   point_to_cell(hit) MISMATCH",
                  x + 10, y, ok ? Color{120, 220, 130, 255} : Color{255, 90, 90, 255});
    }

    void draw_message() const {
        if (message_.empty() || GetTime() - message_time_ > 2.5) return;
        const int w = MeasureText(message_.c_str(), 20) + 24;
        const int x = (GetScreenWidth() - w) / 2;
        const int y = GetScreenHeight() - 50;
        panel(x, y, w, 34);
        DrawText(message_.c_str(), x + 12, y + 7, 20, kAccent);
    }

    Options options_;
    ViewSettings settings_;
    Scene scene_;
    SceneRenderer* renderer_ = nullptr;
    OrbitCamera camera_;
    std::vector<Vec3> edges_;
    bool edges_hidden_ = false;

    std::optional<std::size_t> hovered_;
    std::optional<std::size_t> selected_;
    bool hover_ok_ = false;
    bool selected_ok_ = false;
    Vec3 hover_point_;
    bool force_pick_ = true;
    Vector2 last_mouse_{-1, -1};
    Vector3 last_cam_{};

    Vector2 press_pos_{};
    bool dragging_ = false;
    bool show_edges_ = true;
    bool show_faces_ = true;
    bool show_axes_ = true;
    bool show_help_ = true;
    std::string message_;
    double message_time_ = -10.0;
};

}  // namespace

int main(int argc, char** argv) {
    SetTraceLogLevel(LOG_WARNING);
    ViewerApp app(parse_args(argc, argv));
    return app.run();
}
