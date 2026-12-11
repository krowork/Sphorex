// Sphorex Viewer — the flight of the camera between the orbit and the surface.
// Free of any windowing dependency, like scene.hpp.
#pragma once

#include "scene.hpp"

namespace sphorex::viewer {

/// Where a camera is and how it looks.
struct CameraPose {
    Vec3 eye;
    Vec3 ahead;  ///< unit vector
    Vec3 up;     ///< unit vector, across `ahead`
    double fovy = 45.0;
};

/// The way from a camera in orbit down to one on the surface, or back. It goes
/// over the planet looking down at it, above all the ground, until it is over
/// the place to land on; from there it goes straight down, while it raises its eyes.
class FlightPath {
public:
    /// `eye_height`: that of the surface camera over the ground. `top`: radius
    /// that no ground rises over.
    FlightPath(const CameraPose& orbit, const CameraPose& surface, double eye_height, double top);

    /// False if the orbit camera is not over all the ground: it would go through it.
    [[nodiscard]] bool fits() const { return start_height_ >= clear_height_; }

    struct Point {
        CameraPose pose;
        double height = 0.0;     ///< over the ground of the landing place
        double clearance = 0.0;  ///< over the highest ground; 0 under it
        double descent = 0.0;    ///< from 0 = in orbit to 1 = on the surface, smoothly
    };
    /// After this share of its time, from 0 = in orbit to 1 = on the surface.
    [[nodiscard]] Point at(double share) const;

private:
    /// Way of looking, against the way it flies.
    struct Gaze {
        double turn = 0.0;   ///< from the course towards its left
        double pitch = 0.0;  ///< over the horizontal
    };

    Vec3 from_;  ///< unit direction of the orbit camera
    Vec3 axis_;  ///< the flight turns around it
    double angle_ = 0.0;
    Gaze start_gaze_, end_gaze_;
    double start_fovy_, end_fovy_;
    double ground_;  ///< radius of the ground of the landing place
    double start_height_, clear_height_, end_height_;
    double lift_ = 0.0;  ///< added to the logarithm of the height halfway
};

/// A flight under way.
struct Flight {
    static constexpr double kSeconds = 2.5;

    FlightPath path;
    bool landing = true;  ///< else, back to orbit
    double share = 0.0;   ///< see FlightPath::at()

    /// Lets some time pass; returns whether it has arrived.
    bool advance(double seconds);
};

}  // namespace sphorex::viewer
